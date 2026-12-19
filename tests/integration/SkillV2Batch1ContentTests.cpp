#include "game/foundation/data/TagRegistry.hpp"
#include "TestCommon.hpp"
#include "game/foundation/components/skill/BladeWardComponent.hpp"

#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/BladeMasteryData.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/systems/combat/DamageMitigationService.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/systems/combat/MovementStanceSystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/PassiveMechanismSystem.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <utility>
#include <vector>

namespace NoMoreDay {
namespace {

constexpr float kDt = 1.0f / 60.0f;

// Batch1 权威绑定：词缀 type -> 授予的状态技 ID（设计文档 §2.1/§2.2）。
const std::pair<uint32_t, uint32_t> kBatch1AffixStatus[] = {
    {1001, 3001}, {1007, 3002}, {1029, 3003}, {1009, 3004}, {1012, 3005},
    {1002, 3010}, {1003, 3011}, {1004, 3012}, {1005, 3013}, {1006, 3014},
    {1011, 3015}, {1013, 3016}, {1016, 3017}, {1021, 3018}, {1022, 3019},
    {1023, 3020}, {1025, 3021}, {1026, 3022}, {1028, 3023}, {1101, 3024},
    {1102, 3025}, {1103, 3026}, {1104, 3027}, {1105, 3028}, {1106, 3029},
    {1107, 3030}, {1109, 3031}, {1111, 3032}, {1117, 3033}, {1119, 3034},
};

void LoadBatch1Data() {
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE(SkillRegistry::Get().LoadAuxSkillsFromJson("assets/data/aux_skills.json"));
  REQUIRE(StatusSkillRegistry::Get().LoadFromJson("assets/data/status_skills.json"));
  SkillBehaviorRegistry::Initialize();
  SkillSystem::InitHooks();
  REQUIRE(systems::AilmentRegistry::Get().EnsureLoaded());
}

// 每次派发事件前重置预算，避免测试间共享每秒次数上限。
void ResetProcBudget() {
  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().BeginFrame(kDt);
}

entt::entity MakePlayer(entt::registry &registry, float x = 0.0f,
                        float y = 0.0f, float hp = 1000.0f,
                        float mana = 500.0f) {
  const entt::entity entity = registry.create();
  registry.emplace<PlayerTag>(entity);
  registry.emplace<Position>(entity, x, y);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.max_health = hp;
  stats.health = hp;
  stats.max_mana = mana;
  stats.mana = mana;
  stats.crit_chance = 0.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.max = hp;
  health.current = hp;
  registry.emplace<PrimaryStats>(entity, 20.0f, 20.0f, 20.0f, 20.0f);
  auto &equipment = registry.emplace<EquipmentComponent>(entity);
  equipment.slots.fill(entt::null);
  // Batch1 词缀均面向剑修，星盘主职业设为剑修以匹配真实角色，避免属性重算时
  // 剑意组件被非剑修清理逻辑移除。
  auto &astrolabe = registry.emplace<AstrolabeComponent>(entity);
  astrolabe.mainProfession =
      static_cast<int>(ProfessionID::BladeAscendant);
  registry.emplace<ActiveSkillsComponent>(entity);
  registry.emplace<GlobalModifierComponent>(entity);
  registry.emplace<StatsDirty>(entity);
  return entity;
}

entt::entity MakeEnemy(entt::registry &registry, float x, float y,
                       float hp = 5000.0f) {
  const entt::entity entity = registry.create();
  registry.emplace<EnemyTag>(entity);
  registry.emplace<Position>(entity, x, y);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.max_health = hp;
  stats.health = hp;
  stats.max_mana = 0.0f;
  stats.mana = 0.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.max = hp;
  health.current = hp;
  return entity;
}

void ApplyStatus(entt::registry &registry, entt::entity target,
                 uint32_t status_id, int16_t stacks = 1) {
  const auto *def = StatusSkillRegistry::Get().Get(status_id);
  REQUIRE(def != nullptr);
  SkillStatusApplyParams params;
  params.status_skill_id = status_id;
  params.source_kind = TriggerSourceKind::StatusSkill;
  params.source_id = status_id;
  params.caster = target;
  params.stacks = stacks;
  params.max_stacks = def->max_stacks > 0 ? def->max_stacks : stacks;
  params.duration = def->default_duration;
  params.remaining = def->default_duration;
  params.status_flags = def->status_flags;
  params.stack_policy = def->stack_policy;
  REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
}

const SkillStatusInstance *FindStatus(const entt::registry &registry,
                                      entt::entity entity, uint32_t status_id) {
  const auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return nullptr;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    if (component->instances[i].status_skill_id == status_id) {
      return &component->instances[i];
    }
  }
  return nullptr;
}

int CountExecutions(const entt::registry &registry, uint32_t skill_id) {
  int count = 0;
  for (auto e : registry.view<SkillExecution>()) {
    if (registry.get<SkillExecution>(e).skill_id == skill_id) {
      ++count;
    }
  }
  return count;
}

int CountAilmentStacks(const entt::registry &registry, entt::entity entity,
                       AilmentType type) {
  const auto *effects = registry.try_get<ActiveEffectsComponent>(entity);
  if (effects == nullptr) {
    return 0;
  }
  int stacks = 0;
  for (const auto &buff : effects->effects) {
    if (buff.managed_ailment &&
        buff.ailment_type == static_cast<uint8_t>(type)) {
      stacks += buff.stacks;
    }
  }
  return stacks;
}

DamageRequest MakeDamageRequest(entt::entity attacker, entt::entity defender,
                                uint32_t skill_id, float damage = 50.0f) {
  DamageRequest request;
  request.attacker = attacker;
  request.defender = defender;
  request.skill_id = skill_id;
  request.base_pool = DamagePool{};
  request.base_pool.Add(Tag::Physical, damage);
  request.additional_tags = Tag::Hit;
  return request;
}

const TriggerRule *FindRule(const entt::registry &registry, entt::entity entity,
                            uint32_t rule_id) {
  const auto *component = registry.try_get<TriggerRuleComponent>(entity);
  if (component == nullptr) {
    return nullptr;
  }
  for (uint8_t i = 0; i < component->rule_count; ++i) {
    if (component->rules[i].rule_id == rule_id) {
      return &component->rules[i];
    }
  }
  return nullptr;
}

} // namespace

TEST_CASE("[Integration] Batch1 - legendary affix to status skill bindings") {
  TestSetupScope scope;
  LoadBatch1Data();

  std::ifstream file("assets/data/legendary_affixes.json");
  REQUIRE(file.is_open());
  nlohmann::json affixes;
  file >> affixes;
  REQUIRE(affixes.is_array());

  int checked = 0;
  for (const auto &expected : kBatch1AffixStatus) {
    const nlohmann::json *entry = nullptr;
    for (const auto &candidate : affixes) {
      if (candidate.at("type").get<uint32_t>() == expected.first) {
        entry = &candidate;
        break;
      }
    }
    REQUIRE_MESSAGE(entry != nullptr,
                    "affix " << expected.first << " missing");
    REQUIRE(entry->contains("status_skill_ids"));
    const auto &ids = entry->at("status_skill_ids");
    REQUIRE(ids.is_array());
    REQUIRE(ids.size() == 1);
    CHECK(ids.at(0).get<uint32_t>() == expected.second);
    CHECK(StatusSkillRegistry::Get().Get(expected.second) != nullptr);
    ++checked;
  }
  CHECK(checked == 30);

  // 剑修核心词缀必须保留权威 UMR 记录。
  for (const auto &candidate : affixes) {
    if (candidate.at("type").get<uint32_t>() == 1101) {
      REQUIRE(candidate.contains("modifierRecordIds"));
      CHECK(candidate.at("modifierRecordIds").at(0).get<uint32_t>() == 1001001);
    }
  }

  // 3007 保留空槽；3006/3008 属星盘，不得被词缀占用。
  CHECK(StatusSkillRegistry::Get().Get(3007) == nullptr);
  const auto *aura = StatusSkillRegistry::Get().Get(3008);
  REQUIRE(aura != nullptr);
  CHECK(aura->HasFlag(StatusFlags::IsAuraChild));
}

TEST_CASE("[Integration] Batch1 - derived skills 2004..2010 exist") {
  TestSetupScope scope;
  LoadBatch1Data();
  // 派生技标签按设计 §2.2 的元素归属校验（2004 为链式闪电，无 Area）。
  const std::pair<uint32_t, Tag> expectations[] = {
      {2004, Tag::Lightning}, {2005, Tag::Fire},   {2006, Tag::Cold},
      {2007, Tag::Physical},  {2008, Tag::Lightning}, {2009, Tag::Physical},
      {2010, Tag::Physical}};
  for (const auto &[id, element] : expectations) {
    const auto *skill = SkillRegistry::Get().GetSkill(id);
    REQUIRE_MESSAGE(skill != nullptr, "derived skill " << id << " missing");
    CHECK_MESSAGE((skill->tags & element) != Tag::None,
                  "derived skill " << id << " lost element tag");
  }
}

TEST_CASE("[Integration] Batch1 - rollLegendaryAffix honors slot and class") {
  TestSetupScope scope;
  LoadBatch1Data();

  ItemComponent sword{};
  sword.type = ItemType::Weapon;
  sword.rarity = Rarity::Legendary;
  sword.itemLevel = 60;
  sword.slot = EquipmentSlot::MainHand;
  sword.name = "Legendary sword";

  // 剑修（职业位 0）可以抽到职业段 11xx。
  bool rolled_blade = false;
  for (int i = 0; i < 64 && !rolled_blade; ++i) {
    ItemComponent attempt = sword;
    attempt.affixes.clear();
    REQUIRE(ItemFactory::rollLegendaryAffix(attempt, 1ull << 0));
    REQUIRE(attempt.affixes.size() == 1);
    const auto &affix = attempt.affixes.front();
    CHECK(ItemFactory::IsLegendaryAffixType(affix.type));
    CHECK(affix.isLegendary);
    // 部分传奇词缀只带 UMR 记录（无状态技），带状态技时必须能解析。
    for (const uint32_t status_id : affix.status_skill_ids) {
      CHECK(StatusSkillRegistry::Get().Get(status_id) != nullptr);
    }
    if (static_cast<uint32_t>(affix.type) >= 1100u) {
      rolled_blade = true;
    }
  }
  CHECK(rolled_blade);

  // 无职业位时必须只落通用段。
  for (int i = 0; i < 16; ++i) {
    ItemComponent attempt = sword;
    attempt.affixes.clear();
    REQUIRE(ItemFactory::rollLegendaryAffix(attempt, 0ull));
    const auto &affix = attempt.affixes.front();
    CHECK(static_cast<uint32_t>(affix.type) < 1100u);
    for (const uint32_t status_id : affix.status_skill_ids) {
      CHECK(StatusSkillRegistry::Get().Get(status_id) != nullptr);
    }
  }

  // 同一件物品不允许叠加第二条传奇词缀。
  ItemComponent twice = sword;
  twice.affixes.clear();
  REQUIRE(ItemFactory::rollLegendaryAffix(twice, 1ull << 0));
  CHECK_FALSE(ItemFactory::rollLegendaryAffix(twice, 1ull << 0));

  // 死词缀过滤：Stage 4A 期间 Batch2/Batch3 词缀尚未接入任何载荷（无状态技也无 UMR
  // 记录），抽取结果必须至少带一种有效载荷，避免产出无效果传奇。
  int payload_hits = 0;
  for (int i = 0; i < 256; ++i) {
    ItemComponent attempt = sword;
    attempt.affixes.clear();
    REQUIRE(ItemFactory::rollLegendaryAffix(attempt, 0ull));
    const auto &rolled = attempt.affixes.front();
    const bool has_status_payload = !rolled.status_skill_ids.empty();
    const bool has_record_payload = !rolled.modifier_record_ids.empty();
    CHECK((has_status_payload || has_record_payload));
    if (!rolled.status_skill_ids.empty()) {
      ++payload_hits;
    }
  }
  CHECK(payload_hits > 0);
}

TEST_CASE("[Integration] Batch1 - equipped legendary affix grants status") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);

  ItemComponent item{};
  item.type = ItemType::Weapon;
  item.rarity = Rarity::Legendary;
  item.itemLevel = 60;
  item.slot = EquipmentSlot::MainHand;
  item.name = "Legendary weapon";

  // 直接构造权威绑定，验证词缀 -> 能力装配 -> 状态授予链路。
  Affix legendary{};
  legendary.type = static_cast<AffixType>(1018);
  legendary.tier = 7;
  legendary.isLegendary = true;
  legendary.value = 1.0f;
  legendary.status_skill_ids = {3018};
  item.affixes.push_back(legendary);

  const entt::entity item_entity = registry.create();
  registry.emplace<ItemComponent>(item_entity, std::move(item));
  registry.get<EquipmentComponent>(player).slots[0] = item_entity;

  CapabilityAssembler::Rebuild(registry, player);
  const auto *status = FindStatus(registry, player, 3018);
  REQUIRE(status != nullptr);
  CHECK(status->stacks >= 1);
}

TEST_CASE("[Integration] Batch1 - 3010 absolute zero freezes on cold damage") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3010);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9101) != nullptr);

  // 1007 携带 Cold 标签，走真实伤害事件出口。
  for (int i = 0;
       i < 64 && CountAilmentStacks(registry, enemy, AilmentType::Freeze) == 0;
       ++i) {
    ResetProcBudget();
    DamagePipeline::Execute(registry,
                            MakeDamageRequest(player, enemy, 1007, 5.0f));
  }
  CHECK(CountAilmentStacks(registry, enemy, AilmentType::Freeze) > 0);
}

TEST_CASE("[Integration] Batch1 - 3011 thunderlord casts chain lightning") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f);
  MakeEnemy(registry, 190.0f, 0.0f);
  ApplyStatus(registry, player, 3011);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9102) != nullptr);

  // 辅助技能 1004 携带 Lightning 标签，是 3011 的自然触发源；走真实伤害事件出口。
  REQUIRE(SkillRegistry::Get().GetSkill(1004) != nullptr);
  for (int i = 0; i < 64 && CountExecutions(registry, 2004) == 0; ++i) {
    ResetProcBudget();
    DamagePipeline::Execute(registry,
                            MakeDamageRequest(player, enemy, 1004, 5.0f));
    SkillSystem::UpdateStates(registry, 0.11f);
  }
  CHECK(CountExecutions(registry, 2004) >= 1);
}

TEST_CASE("[Integration] Batch1 - 3012 void gaze applies void mark") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3012);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9103) != nullptr);

  // 12 号技能（血海）携带 Void 标签，是 3012 的自然触发源；3036 为敌方易伤标记，
  // 最多 3 层。走真实伤害事件出口，不注入额外标签。
  for (int i = 0; i < 64 && FindStatus(registry, enemy, 3036) == nullptr; ++i) {
    ResetProcBudget();
    DamagePipeline::Execute(registry,
                            MakeDamageRequest(player, enemy, 12, 5.0f));
  }
  const auto *mark = FindStatus(registry, enemy, 3036);
  REQUIRE(mark != nullptr);
  CHECK(mark->stacks >= 1);
  CHECK(mark->stacks <= 3);
}

TEST_CASE("[Integration] Batch1 - 3013 burning steps spawns fire field") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3013);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9104) != nullptr);

  registry.emplace<Velocity>(player, 400.0f, 0.0f);
  registry.emplace<MovementAccumulator>(player);
  ResetProcBudget();
  MovementStanceSystem::Update(registry, 1.0f);
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(CountExecutions(registry, 2005) >= 1);
}

TEST_CASE("[Integration] Batch1 - 3014 frozen heart novas on damage taken") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3014);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9105) != nullptr);

  for (int i = 0; i < 40 && CountExecutions(registry, 2006) == 0; ++i) {
    ResetProcBudget();
    DamagePipeline::Execute(registry, MakeDamageRequest(enemy, player, 1, 10.0f));
    SkillSystem::UpdateStates(registry, 0.11f);
  }
  CHECK(CountExecutions(registry, 2006) >= 1);
}

TEST_CASE("[Integration] Batch1 - 3015/3016 UMR stat wiring") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  // LifeSteal / damage_reduction 由 AttributePipeline 汇总进 CombatStats，
  // GetStatWithTags 不含 UMR 增量，直接读组件字段。
  const auto &before = registry.get<CombatStats>(player);
  const float base_life_steal = before.life_steal;
  const float base_reduction = before.damage_reduction;
  const float base_physical =
      StatsSystem::GetStatWithTags(registry, player, StatType::PhysicalDamage,
                                   Tag::None);

  ApplyStatus(registry, player, 3015);
  ApplyStatus(registry, player, 3016);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  const auto &after = registry.get<CombatStats>(player);
  // 5003015：生命回复 -100%，吸血 +10%。
  CHECK(after.life_steal > base_life_steal);
  CHECK(doctest::Approx(after.life_steal).epsilon(0.001) ==
        base_life_steal + 0.10f);
  // 5003016：五元素增伤 +50%，受伤减免 -25%（负减免表示受伤增加）。
  CHECK(StatsSystem::GetStatWithTags(registry, player, StatType::PhysicalDamage,
                                     Tag::None) > base_physical);
  CHECK(after.damage_reduction < base_reduction);
  CHECK(doctest::Approx(after.damage_reduction).epsilon(0.001) ==
        base_reduction - 0.25f);
}

TEST_CASE("[Integration] Batch1 - 3017 momentum stacks on move, spends on hit") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 60.0f, 0.0f, 5000.0f);
  ApplyStatus(registry, player, 3017);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9106) != nullptr);
  REQUIRE(FindRule(registry, player, 9107) != nullptr);

  registry.emplace<Velocity>(player, 100.0f, 0.0f);
  registry.emplace<MovementAccumulator>(player);
  // 每移动 1m 叠 1 层，50 秒 × 100m/s 远超上限，层数应钳制在 40。
  for (int i = 0; i < 50; ++i) {
    ResetProcBudget();
    MovementStanceSystem::Update(registry, 1.0f);
  }
  const auto *charged = FindStatus(registry, player, 3017);
  REQUIRE(charged != nullptr);
  CHECK(charged->stacks == 40);

  // 叠层后重算属性，让 PhysicalDamage 的层数缩放进入缓存。
  StatsSystem::update(registry);
  auto &stats = registry.get<CombatStats>(player);
  stats.crit_chance = 0.0f;

  ResetProcBudget();
  const auto boosted = DamagePipeline::Execute(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f));
  // 命中一次性消耗全部层数。
  const auto *spent = FindStatus(registry, player, 3017);
  CHECK((spent == nullptr || spent->stacks == 0));

  StatsSystem::update(registry);
  ResetProcBudget();
  const auto plain = DamagePipeline::Execute(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f));
  // 额外伤害仅作用于下一次命中：首击更高，次击回到基础值。
  CHECK(boosted.damage.total_damage > plain.damage.total_damage * 1.5f);
  const auto *after_second = FindStatus(registry, player, 3017);
  CHECK((after_second == nullptr || after_second->stacks == 0));
}

TEST_CASE("[Integration] Batch1 - 3021 phase walk grants invulnerable veil") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3021);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9109) != nullptr);

  ResetProcBudget();
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateOnDash(player, 1, 300.0f));
  REQUIRE(FindStatus(registry, player, 3035) != nullptr);
  const auto &def = *StatusSkillRegistry::Get().Get(3035);
  CHECK(def.HasFlag(StatusFlags::Invulnerable));
}

TEST_CASE("[Integration] Batch1 - 3023 second wind refunds all cooldowns") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3023);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9110) != nullptr);

  auto &active = registry.get<ActiveSkillsComponent>(player);
  for (size_t i = 0; i < active.slots.size(); ++i) {
    active.slots[i].id = static_cast<uint32_t>(i + 1);
    active.slots[i].cooldown = 10.0f;
  }

  ResetProcBudget();
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateOnUsePotion(player, 1, 100.0f));
  for (const auto &slot : active.slots) {
    CHECK(slot.cooldown == doctest::Approx(5.0f));
  }
}

TEST_CASE("[Integration] Batch1 - 3032 lifestone restores mana on potion") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3032);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9114) != nullptr);

  systems::BladeResourceService::EnsureBladeResource(
      registry, player, BladeResourceKind::SwordIntent, 10, 2.0f, 0.5f);
  StatsSystem::Recalculate(registry, player);
  auto &stats = registry.get<CombatStats>(player);
  const float max_mana = stats.max_mana;
  stats.mana = 100.0f;
  {
    const auto *pre = registry.try_get<BladeResourceComponent>(player);
    REQUIRE(pre != nullptr);
    CHECK(pre->max == 10);
    CHECK(pre->current == 0);
  }
  REQUIRE(systems::BladeResourceService::Gain(registry, player, 2, 1));
  ResetProcBudget();
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateOnUsePotion(player, 1, 100.0f));
  // 药水按最大法力 30% 与最大剑意 30% 恢复，而非固定点数。
  CHECK(stats.mana == doctest::Approx(100.0f + max_mana * 0.3f));
  const auto *resource = registry.try_get<BladeResourceComponent>(player);
  REQUIRE(resource != nullptr);
  CHECK(resource->current == doctest::Approx(2.0f + resource->max * 0.3f));

  // 满值不溢出：法力与剑意均按上限钳制。
  stats.mana = max_mana;
  REQUIRE(systems::BladeResourceService::Gain(
      registry, player, resource->max - resource->current, 1));
  ResetProcBudget();
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateOnUsePotion(player, 1, 100.0f));
  CHECK(stats.mana == doctest::Approx(max_mana));
  CHECK(resource->current == doctest::Approx(resource->max));
}

TEST_CASE("[Integration] Batch1 - 3025 blade resonance casts shockwave") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3025);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9111) != nullptr);

  systems::BladeResourceService::EnsureBladeResource(
      registry, player, BladeResourceKind::SwordIntent, 6, 2.0f, 0.5f);
  ResetProcBudget();
  REQUIRE(systems::BladeResourceService::Gain(registry, player, 3, 1));
  ResetProcBudget();
  REQUIRE(systems::BladeResourceService::ConsumeUpTo(registry, player, 1, 1) == 1);
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(CountExecutions(registry, 2007) >= 1);
  CHECK(enemy != entt::null);
}

TEST_CASE("[Integration] Batch1 - 3029 heavenly strike needs full sword intent") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3029);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9112) != nullptr);

  systems::BladeResourceService::EnsureBladeResource(
      registry, player, BladeResourceKind::SwordIntent, 3, 2.0f, 0.5f);
  ResetProcBudget();
  REQUIRE(systems::BladeResourceService::Gain(registry, player, 1, 1));
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(CountExecutions(registry, 2008) == 0); // 未满层不触发

  ResetProcBudget();
  REQUIRE(systems::BladeResourceService::Gain(registry, player, 2, 1));
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(CountExecutions(registry, 2008) >= 1); // 满层触发
}

TEST_CASE("[Integration] Batch1 - 3031 sword domain triggers at full intent kill") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 40.0f);
  ApplyStatus(registry, player, 3031);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindRule(registry, player, 9113) != nullptr);

  systems::BladeResourceService::EnsureBladeResource(
      registry, player, BladeResourceKind::SwordIntent, 3, 2.0f, 0.5f);
  ResetProcBudget();
  REQUIRE(systems::BladeResourceService::Gain(registry, player, 3, 1));

  ResetProcBudget();
  DamagePipeline::Execute(registry, MakeDamageRequest(player, enemy, 1, 500.0f));
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(CountExecutions(registry, 2009) >= 1);
}

TEST_CASE("[Integration] Batch1 - 3034 blade storm periodic pulse") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3034);
  CapabilityAssembler::Rebuild(registry, player);

  // 剑气护体未激活时不脉冲。
  ResetProcBudget();
  systems::PassiveMechanismSystem::Update(registry, 1.0f);
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(CountExecutions(registry, 2010) == 0);

  // 剑气护体激活期间才脉冲。
  auto &ward = registry.emplace<BladeWardComponent>(player);
  ward.remaining = 5.0f;
  ResetProcBudget();
  systems::PassiveMechanismSystem::Update(registry, 1.0f);
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(CountExecutions(registry, 2010) >= 1);
  const int executions_while_active = CountExecutions(registry, 2010);

  // 护体结束后立即停止脉冲。
  ward.remaining = 0.0f;
  ResetProcBudget();
  systems::PassiveMechanismSystem::Update(registry, 1.0f);
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(CountExecutions(registry, 2010) == executions_while_active);
}

TEST_CASE("[Integration] Batch1 - 3019 unstoppable immunity and move speed cap") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity control = MakePlayer(registry, 10.0f, 0.0f);
  const entt::entity runner = MakePlayer(registry, 0.0f, 30.0f);
  registry.emplace<ActiveEffectsComponent>(player);
  registry.emplace<ActiveEffectsComponent>(control);
  ApplyStatus(registry, player, 3019);
  CapabilityAssembler::Rebuild(registry, player);

  auto try_apply = [&](entt::entity target, AilmentType type) {
    systems::AilmentApplyRequest request{};
    request.ailment = type;
    request.source = entt::null;
    request.magnitude = 10.0f;
    request.duration = 4.0f;
    request.stacks = 1;
    return systems::AilmentApplier::Apply(registry, target, request);
  };
  const AilmentType blocked[] = {AilmentType::Stun, AilmentType::Freeze,
                                 AilmentType::Slow};
  for (const AilmentType type : blocked) {
    ResetProcBudget();
    CHECK_FALSE(try_apply(player, type));
    CHECK(CountAilmentStacks(registry, player, type) == 0);
    ResetProcBudget();
    CHECK(try_apply(control, type));
    CHECK(CountAilmentStacks(registry, control, type) >= 1);
  }

  // 通过星盘节点叠加 +100% 移速，验证 3019 只钳制最终值，不砍掉原始结果。
  AstrolabeTalentNode node;
  node.id = 99019u;
  node.profession = ProfessionID::BladeAscendant;
  node.tier = 1;
  StatModifier speed_bonus{};
  speed_bonus.value = 100.0f;
  speed_bonus.type = StatType::MoveSpeed;
  speed_bonus.mode = ModifierMode::PercentAdd;
  speed_bonus.required_tags = Tag::None;
  node.modifiers.push_back(speed_bonus);
  TalentGraph graph;
  graph.nodes[node.id] = node;
  AstrolabeRegistry::Get().SetGraph(graph);
  registry.get<AstrolabeComponent>(player).nodePoints[node.id] = 1;
  registry.get<AstrolabeComponent>(runner).nodePoints[node.id] = 1;
  StatsSystem::Recalculate(registry, player);
  StatsSystem::Recalculate(registry, runner);
  const auto &pstats = registry.get<CombatStats>(player);
  const auto &rstats = registry.get<CombatStats>(runner);
  CHECK(rstats.raw_move_speed == doctest::Approx(200.0f));
  CHECK(rstats.move_speed == doctest::Approx(200.0f));
  CHECK(pstats.raw_move_speed == doctest::Approx(200.0f));
  CHECK(pstats.move_speed == doctest::Approx(120.0f));
  AstrolabeRegistry::Get().SetGraph(TalentGraph{});
}

TEST_CASE("[Integration] Batch1 - 3016 glass cannon raises damage taken") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity control = MakePlayer(registry, 10.0f, 0.0f);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f);
  ApplyStatus(registry, player, 3016);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  StatsSystem::Recalculate(registry, control);

  auto &pstats = registry.get<CombatStats>(player);
  auto &cstats = registry.get<CombatStats>(control);
  auto &estats = registry.get<CombatStats>(enemy);
  pstats.cached_area_level = 1;
  cstats.cached_area_level = 1;
  estats.cached_area_level = 1;
  CHECK(pstats.damage_reduction ==
        doctest::Approx(cstats.damage_reduction - 0.25f));

  auto physical_damage = [&](entt::entity defender, const CombatStats &def_stats) {
    systems::EndgameModifierAggregate endgame{};
    return DamageMitigationService::Apply(
        registry, enemy, defender, 0u, Tag::Hit | Tag::Physical, Tag::Physical,
        100.0f, &def_stats, endgame, false, false, 1.0f, entt::null);
  };
  const float baseline = physical_damage(control, cstats);
  const float taken = physical_damage(player, pstats);
  CHECK(taken == doctest::Approx(baseline * 1.25f));

  // 负减免有下限：-500% 钳制到 -80%，受伤乘区 1.8。
  CombatStats capped = pstats;
  capped.damage_reduction = -5.0f;
  CHECK(physical_damage(player, capped) == doctest::Approx(baseline * 1.8f));
}

TEST_CASE("[Integration] Batch1 - 3022 giant slayer elite offense and defense") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity normal = MakeEnemy(registry, 100.0f, 0.0f);
  const entt::entity elite = MakeEnemy(registry, 120.0f, 0.0f);
  registry.emplace<EnemyRarityComponent>(elite, EnemyRarityComponent::ELITE);
  ApplyStatus(registry, player, 3022);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);

  auto &pstats = registry.get<CombatStats>(player);
  auto &normal_stats = registry.get<CombatStats>(normal);
  auto &elite_stats = registry.get<CombatStats>(elite);
  pstats.cached_area_level = 1;
  normal_stats.cached_area_level = 1;
  elite_stats.cached_area_level = 1;
  CHECK(pstats.damage_vs_elite == doctest::Approx(25.0f));
  CHECK(pstats.damage_reduction_vs_elite == doctest::Approx(15.0f));

  auto physical_damage = [&](entt::entity attacker, entt::entity defender,
                             const CombatStats &def_stats) {
    systems::EndgameModifierAggregate endgame{};
    return DamageMitigationService::Apply(
        registry, attacker, defender, 0u, Tag::Hit | Tag::Physical,
        Tag::Physical, 100.0f, &def_stats, endgame, false, false, 1.0f,
        entt::null);
  };
  const float to_normal = physical_damage(player, normal, normal_stats);
  const float to_elite = physical_damage(player, elite, elite_stats);
  CHECK(to_elite == doctest::Approx(to_normal * 1.25f));

  // 防守端：精英/首领攻击者造成 100 - 15 = 85% 伤害。
  const float from_normal = physical_damage(normal, player, pstats);
  const float from_elite = physical_damage(elite, player, pstats);
  CHECK(from_elite == doctest::Approx(from_normal * 0.85f));
}

TEST_CASE("[Integration] Batch1 - 3024 endless flow blade cap and decay") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity control = MakePlayer(registry, 10.0f, 0.0f);
  ApplyStatus(registry, player, 3024);
  CapabilityAssembler::Rebuild(registry, player);
  for (const entt::entity entity : {player, control}) {
    systems::BladeResourceService::EnsureBladeResource(
        registry, entity, BladeResourceKind::SwordIntent, 10, 2.0f, 0.5f);
    StatsSystem::Recalculate(registry, entity);
  }
  StatsSystem::update(registry);
  auto &resource = registry.get<BladeResourceComponent>(player);
  CHECK(resource.max == 7); // 10 * (1 - 0.3)
  REQUIRE(systems::BladeResourceService::Gain(registry, player, 5, 1));
  REQUIRE(systems::BladeResourceService::Gain(registry, control, 5, 1));

  // 控制组脱离战斗 10 秒后剑意清空，3024 持有者保持不衰减。
  systems::BladeResourceService::Update(registry, 10.0f);
  CHECK(registry.get<BladeResourceComponent>(player).current == 5);
  CHECK(registry.get<BladeResourceComponent>(control).current == 0);
}

TEST_CASE("[Integration] Batch1 - 3027/3028/3030 blade stack scaling updates live") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  registry.get<PrimaryStats>(player).intelligence = 200.0f;
  systems::BladeResourceService::EnsureBladeResource(
      registry, player, BladeResourceKind::SwordIntent, 10, 2.0f, 0.5f);
  ApplyStatus(registry, player, 3027);
  ApplyStatus(registry, player, 3028);
  ApplyStatus(registry, player, 3030);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);

  auto &stats = registry.get<CombatStats>(player);
  auto &resource = registry.get<BladeResourceComponent>(player);
  // 3027：每 100 智力 +1 最大剑意，200 智力 => 10 + 2。
  CHECK(resource.max == 12);
  const float base_attack_speed = stats.attack_speed;
  const float base_cast_speed = stats.cast_speed;
  const float base_reduction = stats.damage_reduction;

  // 0 层时三个层缩放效果都不生效。
  CHECK(base_attack_speed == doctest::Approx(1.0f));
  CHECK(base_reduction == doctest::Approx(0.0f));

  REQUIRE(systems::BladeResourceService::Gain(registry, player, 4, 1));
  StatsSystem::update(registry);
  CHECK(stats.attack_speed ==
        doctest::Approx(base_attack_speed * (1.0f + 0.03f * 4)));
  CHECK(stats.cast_speed ==
        doctest::Approx(base_cast_speed * (1.0f + 0.03f * 4)));
  CHECK(stats.damage_reduction ==
        doctest::Approx(base_reduction + 0.015f * 4));

  // 层数增加与消耗后实时双向更新，无需每帧重建组件。
  REQUIRE(systems::BladeResourceService::Gain(registry, player, 1, 1));
  StatsSystem::update(registry);
  CHECK(stats.attack_speed ==
        doctest::Approx(base_attack_speed * (1.0f + 0.03f * 5)));
  CHECK(systems::BladeResourceService::ConsumeUpTo(registry, player, 2, 1) == 2);
  StatsSystem::update(registry);
  CHECK(stats.attack_speed ==
        doctest::Approx(base_attack_speed * (1.0f + 0.03f * 3)));
  CHECK(stats.cast_speed ==
        doctest::Approx(base_cast_speed * (1.0f + 0.03f * 3)));
  CHECK(stats.damage_reduction ==
        doctest::Approx(base_reduction + 0.015f * 3));
}

TEST_CASE("[Integration] Batch1 - 3026 phantom edge procs blade intent off non-sword casts") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  systems::BladeResourceService::EnsureBladeResource(
      registry, player, BladeResourceKind::SwordIntent, 10, 2.0f, 0.5f);
  ApplyStatus(registry, player, 3026);
  CapabilityAssembler::Rebuild(registry, player);
  const TriggerRule *rule = FindRule(registry, player, 9115);
  REQUIRE(rule != nullptr);
  CHECK(rule->internal_cooldown == doctest::Approx(0.1f));

  int resource_events = 0;
  const uint32_t handler_id = CombatEventDispatcher::Register(
      CombatEventType::OnResourceGained,
      [&](entt::registry &, const CombatEvent &evt) {
        if (evt.source == player && (evt.tags & Tag::SwordSkill) != Tag::None) {
          ++resource_events;
        }
      },
      0);
  auto &resource = registry.get<BladeResourceComponent>(player);
  // 非剑意技能（6 号法术）20% 概率获得 1 层剑意并发出 OnResourceGained。
  for (int i = 0; i < 64 && resource.current == 0; ++i) {
    ResetProcBudget();
    CombatEventDispatcher::Dispatch(
        registry, CombatEventFactory::CreateSkillCast(player, 6, Tag::Spell, 0.0f));
    SkillSystem::UpdateStates(registry, 0.11f);
  }
  const int gained_after_non_sword = resource_events;
  CombatEventDispatcher::Unregister(CombatEventType::OnResourceGained,
                                    handler_id);
  CHECK(resource.current >= 1);
  CHECK(gained_after_non_sword >= 1);

  // 剑意技能不自激：清空后连续施放 1 号剑技，剑意始终为 0。
  REQUIRE(systems::BladeResourceService::ConsumeUpTo(
      registry, player, resource.current, 1) >= 1);
  for (int i = 0; i < 64; ++i) {
    ResetProcBudget();
    CombatEventDispatcher::Dispatch(
        registry, CombatEventFactory::CreateSkillCast(
                      player, 1, Tag::SwordSkill | Tag::Attack | Tag::Hit, 0.0f));
    SkillSystem::UpdateStates(registry, 0.11f);
  }
  CHECK(resource.current == 0);
}

TEST_CASE("[Integration] Batch1 - 3020 gold skin scales shield and gold bonus") {
  TestSetupScope scope;
  LoadBatch1Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  ApplyStatus(registry, player, 3020);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  auto &stats = registry.get<CombatStats>(player);
  // 金币掉率 +100%：比例字段 1.0 表示翻倍。
  CHECK(stats.gold_bonus == doctest::Approx(1.0f));
  stats.barrier = 0.0f;

  ResetProcBudget();
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateGoldPickup(player, 1000.0f));
  CHECK(stats.barrier == doctest::Approx(10.0f)); // 1000 * 1%
  const auto *barrier = registry.try_get<BarrierComponent>(player);
  REQUIRE(barrier != nullptr);
  CHECK(barrier->timed_amount == doctest::Approx(10.0f));
  CHECK(barrier->timed_remaining == doctest::Approx(5.0f));

  // 5 秒限时护盾到期后收回，金币为 0 的拾取不产生护盾。
  SkillStatusService::Tick(registry, 5.01f);
  CHECK(stats.barrier == doctest::Approx(0.0f));
  ResetProcBudget();
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateGoldPickup(player, 0.0f));
  CHECK(stats.barrier == doctest::Approx(0.0f));
  const auto *after = registry.try_get<BarrierComponent>(player);
  CHECK((after == nullptr || after->timed_remaining == 0.0f));
}

} // namespace NoMoreDay
