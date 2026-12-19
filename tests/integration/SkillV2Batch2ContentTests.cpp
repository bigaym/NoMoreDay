#include "game/foundation/data/TagRegistry.hpp"
#include "TestCommon.hpp"

#include "core/math/ThreadSafeRandom.hpp"
#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/CombatFormula.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/MaterialBankComponent.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/data/TalentData.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

#include <nlohmann/json.hpp>

#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <utility>
#include <vector>

namespace NoMoreDay {
namespace {

constexpr float kDt = 1.0f / 60.0f;

// Batch2 传奇词缀与状态技能绑定关系（设计文档 §2.2 / §3.4）。
const std::pair<uint32_t, uint32_t> kBatch2AffixStatus[] = {
    {1010, 3040}, {1015, 3041}, {1018, 3042}, {1024, 3043},
    {1027, 3044}, {1108, 3045}, {1110, 3046}, {1118, 3047},
};

void LoadBatch2Data() {
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE(SkillRegistry::Get().LoadAuxSkillsFromJson("assets/data/aux_skills.json"));
  REQUIRE(StatusSkillRegistry::Get().LoadFromJson("assets/data/status_skills.json"));
  SkillBehaviorRegistry::Initialize();
  SkillSystem::InitHooks();
  REQUIRE(systems::AilmentRegistry::Get().EnsureLoaded());
}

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

DamageRequest MakeDamageRequest(entt::entity attacker, entt::entity defender,
                                uint32_t skill_id, float damage = 50.0f,
                                Tag element = Tag::Physical) {
  DamageRequest request;
  request.attacker = attacker;
  request.defender = defender;
  request.skill_id = skill_id;
  request.base_pool = DamagePool{};
  request.base_pool.Add(element, damage);
  request.additional_tags = Tag::Hit;
  return request;
}

// 重算会恢复默认暴击率，需要比较精确倍率的测试应显式压低暴击并清缓存。
void DisableCrit(entt::registry &registry, entt::entity entity) {
  if (auto *stats = registry.try_get<CombatStats>(entity); stats != nullptr) {
    stats->crit_chance = 0.0f;
  }
  StatsSystem::ClearCache(registry, entity);
}

float ElementDamage(const DamageResult &result, Tag element) {
  const int index = std::countr_zero(static_cast<uint64_t>(element));
  if (index < 0 || index >= 16) {
    return 0.0f;
  }
  return result.final_pool.values[static_cast<size_t>(index)];
}

} // namespace

TEST_CASE("[Integration] Batch2 - legendary affix to status skill bindings") {
  TestSetupScope scope;
  LoadBatch2Data();

  std::ifstream file("assets/data/legendary_affixes.json");
  REQUIRE(file.is_open());
  nlohmann::json affixes;
  file >> affixes;
  REQUIRE(affixes.is_array());

  int checked = 0;
  for (const auto &expected : kBatch2AffixStatus) {
    const nlohmann::json *entry = nullptr;
    for (const auto &candidate : affixes) {
      if (candidate.at("type").get<uint32_t>() == expected.first) {
        entry = &candidate;
        break;
      }
    }
    REQUIRE(entry != nullptr);
    REQUIRE(entry->contains("status_skill_ids"));
    const auto &ids = entry->at("status_skill_ids");
    REQUIRE(ids.is_array());
    bool found = false;
    for (const auto &id : ids) {
      if (id.get<uint32_t>() == expected.second) {
        found = true;
        break;
      }
    }
    CHECK(found);

    const auto *def = StatusSkillRegistry::Get().Get(expected.second);
    REQUIRE(def != nullptr);
    ++checked;
  }
  CHECK(checked == static_cast<int>(std::size(kBatch2AffixStatus)));

  const auto *harmony = StatusSkillRegistry::Get().Get(3040);
  REQUIRE(harmony != nullptr);
  CHECK(harmony->HasFlag(StatusFlags::ElementalHarmony));
  const auto *sure_strike = StatusSkillRegistry::Get().Get(3041);
  REQUIRE(sure_strike != nullptr);
  CHECK(sure_strike->HasFlag(StatusFlags::SureStrike));
  const auto *executioner = StatusSkillRegistry::Get().Get(3042);
  REQUIRE(executioner != nullptr);
  CHECK(executioner->HasFlag(StatusFlags::Executioner));
  const auto *scavenger = StatusSkillRegistry::Get().Get(3043);
  REQUIRE(scavenger != nullptr);
  CHECK(scavenger->HasFlag(StatusFlags::Scavenger));
  const auto *greed = StatusSkillRegistry::Get().Get(3044);
  REQUIRE(greed != nullptr);
  CHECK(greed->HasFlag(StatusFlags::Greed));
  const auto *spirit_sword = StatusSkillRegistry::Get().Get(3045);
  REQUIRE(spirit_sword != nullptr);
  CHECK(spirit_sword->HasFlag(StatusFlags::SpiritSword));
  const auto *formless_blade = StatusSkillRegistry::Get().Get(3046);
  REQUIRE(formless_blade != nullptr);
  CHECK(formless_blade->HasFlag(StatusFlags::FormlessBlade));
  const auto *mind_pierce = StatusSkillRegistry::Get().Get(3047);
  REQUIRE(mind_pierce != nullptr);
  CHECK(mind_pierce->HasFlag(StatusFlags::MindPierce));
  CHECK(mind_pierce->max_stacks == 1);
}

TEST_CASE("[Integration] Batch2 - rollLegendaryAffix can produce Batch2 affixes") {
  TestSetupScope scope;
  LoadBatch2Data();

  ItemFactory::SetRandomSeedForTests(0x5A17B200u);
  const uint64_t blade_mask =
      1ull << static_cast<uint64_t>(ProfessionID::BladeAscendant);

  struct SlotSpec {
    EquipmentSlot slot;
    ItemType type;
  };
  const SlotSpec slots[] = {
      {EquipmentSlot::MainHand, ItemType::Weapon},
      {EquipmentSlot::Head, ItemType::Armor},
      {EquipmentSlot::Ring1, ItemType::Jewelry},
      {EquipmentSlot::Neck, ItemType::Jewelry},
  };

  int batch2_seen = 0;
  for (int i = 0; i < 300; ++i) {
    for (const auto &spec : slots) {
      ItemComponent item;
      item.name = "Batch2RollTest";
      item.type = spec.type;
      item.slot = spec.slot;
      item.rarity = Rarity::Legendary;
      item.itemLevel = 100;
      if (!ItemFactory::rollLegendaryAffix(item, blade_mask)) {
        continue;
      }
      REQUIRE(item.affixes.size() == 1);
      const auto &affix = item.affixes.back();
      CHECK(affix.isLegendary);
      CHECK(!affix.status_skill_ids.empty());
      for (const uint32_t status_id : affix.status_skill_ids) {
        CHECK(StatusSkillRegistry::Get().Get(status_id) != nullptr);
      }
      for (const auto &binding : kBatch2AffixStatus) {
        if (static_cast<uint32_t>(affix.type) == binding.first) {
          CHECK(affix.status_skill_ids.size() >= 1);
          bool has_status = false;
          for (const uint32_t status_id : affix.status_skill_ids) {
            if (status_id == binding.second) {
              has_status = true;
              break;
            }
          }
          CHECK(has_status);
          ++batch2_seen;
        }
      }
    }
  }
  CHECK(batch2_seen > 0);
}

TEST_CASE("[Integration] Batch2 - 3040 elemental harmony buffs other elements for 5s") {
  TestSetupScope scope;
  LoadBatch2Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f);

  // 先在 3040 生效但尚未记录元素的同一属性状态下采基线。
  ApplyStatus(registry, player, 3040);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  DisableCrit(registry, player);

  ResetProcBudget();
  const auto fire_before = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f, Tag::Fire));
  ResetProcBudget();
  const auto cold_before = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f, Tag::Cold));
  ResetProcBudget();
  const auto lightning_before = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f, Tag::Lightning));

  // 火技能施放后记录火元素，异元素伤害 +50%，火伤不受益。
  ResetProcBudget();
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateSkillCast(player, 7, Tag::Fire, 0.0f));

  ResetProcBudget();
  const auto cold_after = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f, Tag::Cold));
  ResetProcBudget();
  const auto lightning_after = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f, Tag::Lightning));
  ResetProcBudget();
  const auto fire_after = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f, Tag::Fire));

  const float cold_base_dmg = ElementDamage(cold_before, Tag::Cold);
  const float lightning_base_dmg = ElementDamage(lightning_before, Tag::Lightning);
  const float fire_base_dmg = ElementDamage(fire_before, Tag::Fire);
  CHECK(ElementDamage(cold_after, Tag::Cold) ==
        doctest::Approx(cold_base_dmg * 1.5f));
  CHECK(ElementDamage(lightning_after, Tag::Lightning) ==
        doctest::Approx(lightning_base_dmg * 1.5f));
  CHECK(ElementDamage(fire_after, Tag::Fire) ==
        doctest::Approx(fire_base_dmg));

  // 4 秒后再次施放火技能：固定刷新为 5 秒，不叠加延长。
  ResetProcBudget();
  SkillStatusService::Tick(registry, 4.0f);
  ResetProcBudget();
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateSkillCast(player, 7, Tag::Fire, 0.0f));
  ResetProcBudget();
  SkillStatusService::Tick(registry, 1.5f);

  ResetProcBudget();
  const auto still_active = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f, Tag::Cold));
  CHECK(ElementDamage(still_active, Tag::Cold) ==
        doctest::Approx(cold_base_dmg * 1.5f));

  // 再经过 4 秒（距最后一次施放 5.5 秒）窗口过期，异元素恢复基础伤害。
  ResetProcBudget();
  SkillStatusService::Tick(registry, 4.0f);
  ResetProcBudget();
  const auto expired = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f, Tag::Cold));
  CHECK(ElementDamage(expired, Tag::Cold) == doctest::Approx(cold_base_dmg));
}

TEST_CASE("[Integration] Batch2 - 3041 sure strike guarantees hit and locks crit to zero") {
  TestSetupScope scope;
  LoadBatch2Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  auto &player_stats = registry.get<CombatStats>(player);
  player_stats.crit_chance = 1.0f;
  player_stats.accuracy = 1.0f;
  const entt::entity normal_enemy = MakeEnemy(registry, 100.0f, 0.0f);
  const entt::entity dodger = MakeEnemy(registry, 120.0f, 0.0f);
  registry.get<CombatStats>(dodger).dodge_chance = 1.0f;

  // 必中状态施加前：正常目标按 100% 暴击率暴击。
  ResetProcBudget();
  const auto baseline = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, normal_enemy, 1, 10.0f));
  CHECK(baseline.is_crit);

  ApplyStatus(registry, player, 3041);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);

  CHECK(StatsSystem::GetStatWithTags(registry, player, StatType::CritChance,
                                     Tag::None, 1) ==
        doctest::Approx(0.0f));

  for (int i = 0; i < 100; ++i) {
    ResetProcBudget();
    const auto hit = DamagePipeline::Calculate(
        registry, MakeDamageRequest(player, dodger, 1, 10.0f));
    CHECK_FALSE(hit.was_dodged);
    CHECK_FALSE(hit.is_crit);
    CHECK(hit.total_damage > 0.0f);
  }
}

TEST_CASE("[Integration] Batch2 - 3042 executioner guarantees crit below 20% health") {
  TestSetupScope scope;
  LoadBatch2Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  auto &player_stats = registry.get<CombatStats>(player);
  player_stats.crit_chance = 0.0f;

  const entt::entity low = MakeEnemy(registry, 100.0f, 0.0f, 1000.0f);
  registry.get<HealthComponent>(low).current = 190.0f;
  registry.get<CombatStats>(low).health = 190.0f;
  const entt::entity high = MakeEnemy(registry, 120.0f, 0.0f, 1000.0f);
  registry.get<HealthComponent>(high).current = 250.0f;
  registry.get<CombatStats>(high).health = 250.0f;

  // 未施加 3042 时 19% 目标不会暴击。
  ResetProcBudget();
  const auto base_low = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, low, 1, 10.0f));
  CHECK_FALSE(base_low.is_crit);

  ApplyStatus(registry, player, 3042);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  DisableCrit(registry, player);

  ResetProcBudget();
  const auto below = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, low, 1, 10.0f));
  CHECK(below.is_crit);

  ResetProcBudget();
  const auto above = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, high, 1, 10.0f));
  CHECK_FALSE(above.is_crit);
}

TEST_CASE("[Integration] Batch2 - 3043 scavenger magnetizes only gold and materials in 10m") {
  TestSetupScope scope;
  LoadBatch2Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry, 0.0f, 0.0f);
  registry.emplace<InventoryComponent>(player);
  auto &bank = registry.emplace<MaterialBankComponent>(player);

  auto make_gold = [&](float x) {
    const entt::entity entity = registry.create();
    registry.emplace<Position>(entity, x, 0.0f);
    registry.emplace<GoldComponent>(entity, 25u);
    return entity;
  };
  auto make_material = [&](float x, uint32_t id, int quantity) {
    const entt::entity entity = registry.create();
    registry.emplace<Position>(entity, x, 0.0f);
    ItemComponent item;
    item.id = id;
    item.name = "Batch2TestMaterial";
    item.type = ItemType::Material;
    item.quantity = quantity;
    item.maxStack = 99;
    registry.emplace<ItemComponent>(entity, item);
    return entity;
  };

  const entt::entity gold_in = make_gold(900.0f);
  const entt::entity gold_far = make_gold(1500.0f);
  const entt::entity material_in = make_material(900.0f, 99001u, 2);
  const entt::entity material_far = make_material(1500.0f, 99002u, 3);
  const entt::entity equipment_in = make_material(900.0f, 99003u, 1);
  registry.get<ItemComponent>(equipment_in).type = ItemType::Weapon;

  ApplyStatus(registry, player, 3043);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);

  InventorySystem::update(registry, 0.1f);

  // 10m 内的金币与材料进入吸附流程。
  CHECK(registry.get<Position>(gold_in).x < 900.0f);
  CHECK(registry.get<Position>(material_in).x < 900.0f);
  // 10m 外不动。
  CHECK(registry.get<Position>(gold_far).x == doctest::Approx(1500.0f));
  CHECK(registry.get<Position>(material_far).x == doctest::Approx(1500.0f));
  // 装备不是材料，不进入材料吸附。
  CHECK(registry.get<Position>(equipment_in).x == doctest::Approx(900.0f));

  // 近处材料进入拾取与材料仓库流程。
  const entt::entity material_near = make_material(5.0f, 99004u, 4);
  InventorySystem::update(registry, 0.016f);
  CHECK_FALSE(registry.valid(material_near));
  CHECK(bank.GetCount(99004u) == 4);
}

TEST_CASE("[Integration] Batch2 - 3044 greed scales damage by log gold with cap") {
  TestSetupScope scope;
  LoadBatch2Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f);
  auto &inventory = registry.emplace<InventoryComponent>(player);

  ApplyStatus(registry, player, 3044);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  DisableCrit(registry, player);

  inventory.gold = 0;
  ResetProcBudget();
  const auto base = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f));

  inventory.gold = 1000;
  ResetProcBudget();
  const auto gold_1k = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f));
  const float expected_1k = 1.0f + std::log1p(1000.0f) * 0.0001f;
  CHECK(gold_1k.total_damage ==
        doctest::Approx(base.total_damage * expected_1k).epsilon(0.001));

  inventory.gold = 100000;
  ResetProcBudget();
  const auto gold_100k = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f));
  CHECK(gold_100k.total_damage > gold_1k.total_damage);

  // 库存金币 int 上限内严格不超过 +50% 上限。
  inventory.gold = std::numeric_limits<int>::max();
  ResetProcBudget();
  const auto gold_max = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 1, 100.0f));
  CHECK(gold_max.total_damage <= base.total_damage * 1.5f + 1e-4f);
  CHECK(gold_max.total_damage > base.total_damage);
}

TEST_CASE("[Integration] Batch2 - 3045 spirit sword scales sword skills with intelligence") {
  TestSetupScope scope;
  LoadBatch2Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  auto &primary = registry.get<PrimaryStats>(player);
  primary.strength = 20.0f;
  primary.intelligence = 80.0f;

  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);

  const float sword_before = StatsSystem::GetStatWithTags(
      registry, player, StatType::PhysicalDamage, Tag::SwordSkill, 7);
  const float non_sword_before = StatsSystem::GetStatWithTags(
      registry, player, StatType::PhysicalDamage, Tag::None, 4);

  ApplyStatus(registry, player, 3045);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);

  const float sword_after = StatsSystem::GetStatWithTags(
      registry, player, StatType::PhysicalDamage, Tag::SwordSkill, 7);
  const float non_sword_after = StatsSystem::GetStatWithTags(
      registry, player, StatType::PhysicalDamage, Tag::None, 4);

  CHECK(sword_after == doctest::Approx(sword_before + 60.0f));
  CHECK(non_sword_after == doctest::Approx(non_sword_before));
}

TEST_CASE("[Integration] Batch2 - 3046 formless blade waives blade consumption at 35%") {
  TestSetupScope scope;
  LoadBatch2Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  systems::BladeResourceService::EnsureBladeResource(
      registry, player, BladeResourceKind::SwordIntent, 100000, 2.0f, 0.5f);
  REQUIRE(systems::BladeResourceService::Gain(registry, player, 10000, 1));
  ApplyStatus(registry, player, 3046);
  CapabilityAssembler::Rebuild(registry, player);

  auto &resource = registry.get<BladeResourceComponent>(player);
  const int start = resource.current;
  REQUIRE(start == 10000);

  utils::ThreadSafeRandom::SetSeedForTests(20261218u);
  int consumed = 0;
  int waived = 0;
  for (int i = 0; i < 1000; ++i) {
    ResetProcBudget();
    const int before = resource.current;
    const bool ok = systems::BladeResourceService::Consume(registry, player, 1, 1);
    REQUIRE(ok);
    if (resource.current == before) {
      ++waived;
    } else {
      ++consumed;
    }
  }
  CHECK(waived >= 280);
  CHECK(waived <= 420);
  CHECK(consumed + waived == 1000);
  CHECK(resource.current == start - consumed);
  CHECK(resource.current >= 0);

  // 资源不足时直接拒绝，不会产生负消耗。
  const int guard_before = resource.current;
  CHECK_FALSE(
      systems::BladeResourceService::Consume(registry, player, guard_before + 1, 1));
  CHECK(resource.current == guard_before);

  // 没有 3046 时不产生免除。
  const entt::entity control = MakePlayer(registry);
  systems::BladeResourceService::EnsureBladeResource(
      registry, control, BladeResourceKind::SwordIntent, 1000, 2.0f, 0.5f);
  REQUIRE(systems::BladeResourceService::Gain(registry, control, 100, 1));
  auto &control_resource = registry.get<BladeResourceComponent>(control);
  for (int i = 0; i < 100; ++i) {
    ResetProcBudget();
    const bool ok = systems::BladeResourceService::Consume(registry, control, 1, 1);
    REQUIRE(ok);
  }
  CHECK(control_resource.current == 0);
}

TEST_CASE("[Integration] Batch2 - 3047 mind pierce halves armor and resistance for mind sword") {
  TestSetupScope scope;
  LoadBatch2Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  registry.get<CombatStats>(player).crit_chance = 0.0f;
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f);
  auto &enemy_stats = registry.get<CombatStats>(enemy);
  enemy_stats.armor = 2000.0f;
  enemy_stats.resistances[2] = 0.6f; // Cold
  enemy_stats.cached_area_level = 0;

  // 固定基础属性后再采基线，确保前后对比只体现 50% 穿透。
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  DisableCrit(registry, player);

  ResetProcBudget();
  const auto cold_base = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 7, 1000.0f, Tag::Cold));
  ResetProcBudget();
  const auto phys_base = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 7, 1000.0f, Tag::Physical));
  ResetProcBudget();
  const auto non_sword_cold_base = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 4, 1000.0f, Tag::Cold));
  ResetProcBudget();
  const auto non_sword_phys_base = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 4, 1000.0f, Tag::Physical));

  ApplyStatus(registry, player, 3047);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  DisableCrit(registry, player);

  ResetProcBudget();
  const auto cold_pierce = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 7, 1000.0f, Tag::Cold));
  ResetProcBudget();
  const auto phys_pierce = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 7, 1000.0f, Tag::Physical));
  ResetProcBudget();
  const auto non_sword_cold_after = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 4, 1000.0f, Tag::Cold));
  ResetProcBudget();
  const auto non_sword_phys_after = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 4, 1000.0f, Tag::Physical));

  // 抗性 0.6 -> 0.3，伤害系数由 0.4 变为 0.7（1.75 倍）。
  const float expected_cold_mult = (1.0f - 0.6f * 0.5f) / (1.0f - 0.6f);
  CHECK(cold_pierce.total_damage ==
        doctest::Approx(cold_base.total_damage * expected_cold_mult).epsilon(0.01));
  // 护甲 2000 -> 1000，按护甲减伤公式严格比较。
  const float armor_mult =
      CombatFormula::CalculateArmorMultiplier(1000.0f, 0) /
      CombatFormula::CalculateArmorMultiplier(2000.0f, 0);
  CHECK(phys_pierce.total_damage ==
        doctest::Approx(phys_base.total_damage * armor_mult).epsilon(0.01));
  CHECK(phys_pierce.total_damage > phys_base.total_damage);

  // 非心剑技能不受 3047 影响。
  CHECK(non_sword_cold_after.total_damage ==
        doctest::Approx(non_sword_cold_base.total_damage));
  CHECK(non_sword_phys_after.total_damage ==
        doctest::Approx(non_sword_phys_base.total_damage));

  // 重复施加状态不会二次穿透。
  ApplyStatus(registry, player, 3047);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  DisableCrit(registry, player);
  ResetProcBudget();
  const auto cold_pierce_again = DamagePipeline::Calculate(
      registry, MakeDamageRequest(player, enemy, 7, 1000.0f, Tag::Cold));
  CHECK(cold_pierce_again.total_damage ==
        doctest::Approx(cold_pierce.total_damage));
}

} // namespace NoMoreDay
