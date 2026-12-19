#include "game/foundation/data/TagRegistry.hpp"
#include "TestCommon.hpp"

#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/combat/CombatSystem.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/item/ItemEquipValidationService.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

#include <cmath>
#include <cstdint>

namespace NoMoreDay {
namespace {

constexpr float kDt = 1.0f / 60.0f;

void LoadStage4BData() {
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE(SkillRegistry::Get().LoadAuxSkillsFromJson(
      "assets/data/aux_skills.json"));
  REQUIRE(StatusSkillRegistry::Get().LoadFromJson(
      "assets/data/status_skills.json"));
  SkillBehaviorRegistry::Initialize();
  CombatEventDispatcher::Init();
  SkillSystem::InitHooks();
  REQUIRE(ReloadModifierRuntimeFromAsset());
  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().BeginFrame(kDt);
}

// 传奇词缀定义表为进程级单例；先清空再初始化，避免重复追加。
void LoadAffixData() {
  ItemFactory::ClearAffixDefinitionsForTests();
  ItemFactory::initialize();
}

entt::entity MakePlayer(entt::registry &registry, float x = 0.0f,
                        float y = 0.0f, float hp = 1000.0f) {
  const entt::entity entity = registry.create();
  registry.emplace<PlayerTag>(entity);
  registry.emplace<Position>(entity, x, y);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.max_health = hp;
  stats.health = hp;
  stats.max_mana = 500.0f;
  stats.mana = 500.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.max = hp;
  health.current = hp;
  registry.emplace<PrimaryStats>(entity, 20.0f, 20.0f, 20.0f, 20.0f);
  auto &equipment = registry.emplace<EquipmentComponent>(entity);
  equipment.slots.fill(entt::null);
  auto &inventory = registry.emplace<InventoryComponent>(entity);
  inventory.items.assign(inventory.capacity > 0 ? inventory.capacity : 40,
                         entt::null);
  inventory.bag_slots.fill(entt::null);
  registry.emplace<AstrolabeComponent>(entity);
  registry.emplace<ActiveSkillsComponent>(entity);
  registry.emplace<GlobalModifierComponent>(entity);
  registry.emplace<StatsDirty>(entity);
  return entity;
}

// 按状态定义字段（含 status_flags）施加状态，等价于装备装配器的写入。
bool ApplyStatusFromDef(entt::registry &registry, entt::entity target,
                        uint32_t status_id) {
  const auto *def = StatusSkillRegistry::Get().Get(status_id);
  if (def == nullptr) {
    return false;
  }
  SkillStatusApplyParams params;
  params.status_skill_id = status_id;
  params.source_kind = TriggerSourceKind::StatusSkill;
  params.source_id = status_id;
  params.caster = target;
  params.stacks = 1;
  params.max_stacks = 1;
  params.duration = -1.0f;
  params.remaining = -1.0f;
  params.status_flags = def->status_flags;
  return SkillStatusService::ApplyStatus(registry, target, params);
}

void AddTempRule(entt::registry &registry, entt::entity entity,
                 const TriggerRule &rule) {
  auto &component = registry.get_or_emplace<TriggerRuleComponent>(entity);
  REQUIRE(component.AddRule(rule));
}

TriggerRule MakeRule(CombatEventType listen_event, TriggerActionKind action,
                     uint32_t source_id, float chance, float cooldown,
                     float effectiveness = 1.0f) {
  TriggerRule rule;
  rule.rule_id = source_id * 3u + 1u;
  rule.listen_event = listen_event;
  rule.action_kind = action;
  rule.source_kind = TriggerSourceKind::StatusSkill;
  rule.source_id = source_id;
  rule.base_chance = chance;
  rule.use_proc_scaling = false;
  rule.internal_cooldown = cooldown;
  rule.effectiveness = effectiveness;
  rule.target_mode = TriggerTargetPolicy::Self;
  return rule;
}

std::size_t CountExecutions(const entt::registry &registry,
                            uint32_t skill_id) {
  std::size_t count = 0;
  auto view = registry.view<SkillExecution>();
  for (const entt::entity entity : view) {
    if (registry.get<SkillExecution>(entity).skill_id == skill_id) {
      ++count;
    }
  }
  return count;
}

const SkillExecution *FindExecution(const entt::registry &registry,
                                    uint32_t skill_id) {
  auto view = registry.view<SkillExecution>();
  for (const entt::entity entity : view) {
    const auto &exec = registry.get<SkillExecution>(entity);
    if (exec.skill_id == skill_id) {
      return &exec;
    }
  }
  return nullptr;
}

entt::entity MakeTwoHandedWeapon(entt::registry &registry, uint32_t item_id) {
  const entt::entity entity = registry.create();
  ItemComponent item;
  item.id = item_id;
  item.name = "Two Handed Test Weapon";
  item.type = ItemType::Weapon;
  item.slot = EquipmentSlot::MainHand;
  item.isTwoHanded = true;
  item.rarity = Rarity::Common;
  item.itemLevel = 1;
  item.quantity = 1;
  registry.emplace<ItemComponent>(entity, std::move(item));
  return entity;
}

entt::entity MakeOffHandWeapon(entt::registry &registry, uint32_t item_id) {
  const entt::entity entity = registry.create();
  ItemComponent item;
  item.id = item_id;
  item.name = "Off Hand Test Weapon";
  item.type = ItemType::Weapon;
  item.slot = EquipmentSlot::OffHand;
  item.rarity = Rarity::Common;
  item.itemLevel = 1;
  item.quantity = 1;
  registry.emplace<ItemComponent>(entity, std::move(item));
  return entity;
}

entt::entity MakeLegendaryRing(entt::registry &registry, uint32_t item_id,
                               uint32_t base_id) {
  const entt::entity entity = registry.create();
  ItemComponent item;
  item.id = item_id;
  item.baseId = base_id;
  item.name = "Legendary Test Ring";
  item.type = ItemType::Jewelry;
  item.slot = EquipmentSlot::Ring;
  item.rarity = Rarity::Legendary;
  item.itemLevel = 1;
  item.quantity = 1;
  registry.emplace<ItemComponent>(entity, std::move(item));
  return entity;
}

} // namespace

TEST_CASE("[Integration] Stage4B Batch3 - content wiring maps affixes to "
          "status skills 3050..3055") {
  LoadStage4BData();
  LoadAffixData();

  const struct {
    uint32_t affix_type;
    uint32_t status_id;
  } kExpected[] = {{1008, 3050}, {1014, 3051}, {1017, 3052},
                   {1019, 3053}, {1020, 3054}, {1030, 3055}};
  for (const auto &entry : kExpected) {
    INFO("affix " << entry.affix_type << " -> " << entry.status_id);
    const Affix affix =
        ItemFactory::createAffix(static_cast<AffixType>(entry.affix_type), 7);
    REQUIRE(affix.status_skill_ids.size() == 1u);
    CHECK(affix.status_skill_ids[0] == entry.status_id);

    const auto *def = StatusSkillRegistry::Get().Get(entry.status_id);
    REQUIRE(def != nullptr);
    CHECK(def->max_stacks == 1);
    CHECK(def->default_duration < 0.0f);
  }

  const auto *shadow = StatusSkillRegistry::Get().Get(3050);
  REQUIRE(shadow->triggers.size() == 1u);
  CHECK(shadow->triggers[0].listen_event == CombatEventType::OnDash);
  CHECK(shadow->triggers[0].action_kind == TriggerActionKind::SpawnShadowClone);
  CHECK(shadow->triggers[0].internal_cooldown == doctest::Approx(3.0f));
  CHECK(shadow->triggers[0].effectiveness == doctest::Approx(0.3f));
  CHECK(shadow->triggers[0].status_duration_override == doctest::Approx(3.0f));

  CHECK(StatusSkillRegistry::Get().Get(3051)->HasFlag(StatusFlags::TitanGrip));
  CHECK(StatusSkillRegistry::Get().Get(3053)->HasFlag(StatusFlags::BloodMagic));
  CHECK(StatusSkillRegistry::Get().Get(3054)->HasFlag(StatusFlags::ManaShield));
  CHECK(StatusSkillRegistry::Get().Get(3055)->HasFlag(StatusFlags::Grandmaster));

  const auto *echo = StatusSkillRegistry::Get().Get(3052);
  REQUIRE(echo->triggers.size() == 1u);
  CHECK(echo->triggers[0].listen_event == CombatEventType::OnSkillCast);
  CHECK(echo->triggers[0].action_kind == TriggerActionKind::ReplaySkill);
  CHECK(echo->triggers[0].base_chance == doctest::Approx(0.15f));
  CHECK(echo->triggers[0].internal_cooldown == doctest::Approx(0.2f));
}

TEST_CASE("[Integration] Stage4B Batch3 - 3051 泰坦之握攻速 -20% 且放行双手武器进单手槽") {
  LoadStage4BData();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  auto &equipment = registry.get<EquipmentComponent>(player);

  const entt::entity two_handed = MakeTwoHandedWeapon(registry, 9101);
  const auto &two_handed_comp = registry.get<ItemComponent>(two_handed);

  // 校验层：无泰坦之握时双手武器只能占主手；有钩子时副手槽放行。
  CHECK_FALSE(ItemEquipValidationService::ValidateAndResolveSlot(
                  equipment, two_handed_comp, EquipmentSlot::OffHand, false)
                  .canEquip);
  CHECK(ItemEquipValidationService::ValidateAndResolveSlot(
            equipment, two_handed_comp, EquipmentSlot::OffHand, true)
            .canEquip);

  // 无泰坦之握：副手已有物品时，主手双手武器装备被拒且不隐式卸下副手。
  const entt::entity off_hand = MakeOffHandWeapon(registry, 9102);
  REQUIRE(InventorySystem::equipItem(registry, player, off_hand,
                                     EquipmentSlot::OffHand));
  CHECK_FALSE(InventorySystem::equipItem(registry, player, two_handed,
                                         EquipmentSlot::MainHand));
  CHECK(registry.valid(equipment.get(EquipmentSlot::OffHand)));
  CHECK_FALSE(registry.valid(equipment.get(EquipmentSlot::MainHand)));

  // 泰坦之握激活：双手武器按单手处理，可与副手共存，也可进入副手槽。
  entt::registry registry_status;
  const entt::entity player_status = MakePlayer(registry_status);
  auto &equipment_status = registry_status.get<EquipmentComponent>(player_status);
  REQUIRE(ApplyStatusFromDef(registry_status, player_status, 3051));
  const entt::entity off_hand2 = MakeOffHandWeapon(registry_status, 9201);
  REQUIRE(InventorySystem::equipItem(registry_status, player_status, off_hand2,
                                     EquipmentSlot::OffHand));
  const entt::entity two_handed2 = MakeTwoHandedWeapon(registry_status, 9202);
  CHECK(InventorySystem::equipItem(registry_status, player_status,
                                   two_handed2, EquipmentSlot::MainHand));
  CHECK(registry_status.valid(equipment_status.get(EquipmentSlot::MainHand)));
  CHECK(registry_status.valid(equipment_status.get(EquipmentSlot::OffHand)));

  // 副手槽同样接受双手武器，形成泰坦之握的双持形态。
  const entt::entity two_handed3 = MakeTwoHandedWeapon(registry_status, 9203);
  CHECK(InventorySystem::equipItem(registry_status, player_status,
                                   two_handed3, EquipmentSlot::OffHand));

  // 攻速：先移除状态取得基线，再验证状态激活 -20%、移除后还原。
  REQUIRE(SkillStatusService::RemoveById(registry_status, player_status, 3051u));
  CapabilityAssembler::Rebuild(registry_status, player_status);
  StatsSystem::Recalculate(registry_status, player_status);
  const float baseline = StatsSystem::GetStatWithTags(
      registry_status, player_status, StatType::AttackSpeed, Tag::None, 0);
  REQUIRE(baseline > 0.0f);

  REQUIRE(ApplyStatusFromDef(registry_status, player_status, 3051));
  CapabilityAssembler::Rebuild(registry_status, player_status);
  StatsSystem::Recalculate(registry_status, player_status);
  const float with_status = StatsSystem::GetStatWithTags(
      registry_status, player_status, StatType::AttackSpeed, Tag::None, 0);

  REQUIRE(SkillStatusService::RemoveById(registry_status, player_status, 3051u));
  CapabilityAssembler::Rebuild(registry_status, player_status);
  StatsSystem::Recalculate(registry_status, player_status);
  const float without_status = StatsSystem::GetStatWithTags(
      registry_status, player_status, StatType::AttackSpeed, Tag::None, 0);

  CHECK(with_status == doctest::Approx(baseline * 0.8f).epsilon(0.001));
  CHECK(without_status == doctest::Approx(baseline));
}

TEST_CASE("[Integration] Stage4B Batch3 - 3052 回响免费回放一次且不递归") {
  LoadStage4BData();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  AddTempRule(registry, player,
              MakeRule(CombatEventType::OnSkillCast, TriggerActionKind::ReplaySkill,
                       3052u, 1.0f, 0.2f));

  constexpr uint32_t kSkillId = 9;
  const float mana_before = registry.get<CombatStats>(player).mana;

  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateSkillCast(player, kSkillId, Tag::None,
                                                    30.0f));
  CHECK(CountExecutions(registry, kSkillId) == 1u);
  const SkillExecution *exec = FindExecution(registry, kSkillId);
  REQUIRE(exec != nullptr);
  CHECK(exec->trigger_depth == 1u);
  CHECK(exec->cast_mana_cost == doctest::Approx(0.0f));
  CHECK(exec->owner == player);
  // 回放不消耗资源，也不写入技能槽冷却。
  CHECK(registry.get<CombatStats>(player).mana == doctest::Approx(mana_before));
  CHECK(registry.get<ActiveSkillsComponent>(player).slots[0].cooldown ==
        doctest::Approx(0.0f));

  // 冷却 0.2s 内再次施放事件不再产生第二次回放。
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateSkillCast(player, kSkillId, Tag::None,
                                                    30.0f));
  CHECK(CountExecutions(registry, kSkillId) == 1u);

  // 深度门禁：来自派生层（depth > 0）的施放事件不再触发回放。
  entt::registry depth_registry;
  const entt::entity depth_player = MakePlayer(depth_registry);
  AddTempRule(depth_registry, depth_player,
              MakeRule(CombatEventType::OnSkillCast, TriggerActionKind::ReplaySkill,
                       3052u, 1.0f, 0.2f));
  CombatEvent replay_source;
  replay_source.type = CombatEventType::OnSkillCast;
  replay_source.source = depth_player;
  replay_source.skill_id = kSkillId;
  replay_source.trigger_depth = 1;
  CombatEventDispatcher::Dispatch(depth_registry, replay_source);
  CHECK(CountExecutions(depth_registry, kSkillId) == 0u);
}

TEST_CASE("[Integration] Stage4B Batch3 - 3053 鲜血魔法半蓝转血且不致死") {
  LoadStage4BData();

  // 技能 1（流光剑）法力消耗 5：鲜血魔法下只扣 2.5 生命，
  // 剩余 2.5 法力消耗被免除，法力不发生变化。
  constexpr int kSlot = 0;
  constexpr uint32_t kSkillId = 1;

  {
    entt::registry registry;
    const entt::entity player = MakePlayer(registry);
    REQUIRE(ApplyStatusFromDef(registry, player, 3053));
    auto &active = registry.get<ActiveSkillsComponent>(player);
    active.slots[kSlot].id = kSkillId;
    active.slots[kSlot].current_charges = 1;
    active.specialized_slots[kSlot].skill_id = kSkillId;
    SkillSystem::RebakeSkillProfiles(registry, player);
    REQUIRE(SkillSystem::TryCast(registry, player, kSlot));
    CHECK(registry.get<CombatStats>(player).mana ==
          doctest::Approx(500.0f).epsilon(0.001));
    CHECK(registry.get<HealthComponent>(player).current ==
          doctest::Approx(997.5f).epsilon(0.001));
  }

  // 法力为 0 时仍可施放：法力不足不构成拒绝条件，只结算生命部分。
  {
    entt::registry registry;
    const entt::entity player = MakePlayer(registry);
    REQUIRE(ApplyStatusFromDef(registry, player, 3053));
    auto &active = registry.get<ActiveSkillsComponent>(player);
    active.slots[kSlot].id = kSkillId;
    active.slots[kSlot].current_charges = 1;
    active.specialized_slots[kSlot].skill_id = kSkillId;
    SkillSystem::RebakeSkillProfiles(registry, player);
    registry.get<CombatStats>(player).mana = 0.0f;
    REQUIRE(SkillSystem::TryCast(registry, player, kSlot));
    CHECK(registry.get<CombatStats>(player).mana == doctest::Approx(0.0f));
    CHECK(registry.get<HealthComponent>(player).current ==
          doctest::Approx(997.5f).epsilon(0.001));
    CHECK(registry.any_of<SkillExecution>(player));
  }

  // 生命不足以支付时拒绝施放，资源与生命都不变化（扣血永不致死）。
  const float hp_cases[] = {0.0f, 2.0f};
  for (const float hp : hp_cases) {
    INFO("hp case " << hp);
    entt::registry registry;
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f, 1000.0f);
    REQUIRE(ApplyStatusFromDef(registry, player, 3053));
    auto &active = registry.get<ActiveSkillsComponent>(player);
    active.slots[kSlot].id = kSkillId;
    active.slots[kSlot].current_charges = 1;
    active.specialized_slots[kSlot].skill_id = kSkillId;
    SkillSystem::RebakeSkillProfiles(registry, player);
    auto &health = registry.get<HealthComponent>(player);
    health.current = hp;
    const float mana_before = registry.get<CombatStats>(player).mana;

    CHECK_FALSE(SkillSystem::TryCast(registry, player, kSlot));
    CHECK(registry.get<CombatStats>(player).mana == doctest::Approx(mana_before));
    CHECK(registry.get<HealthComponent>(player).current == doctest::Approx(hp));
    CHECK_FALSE(registry.any_of<SkillExecution>(player));
  }
}

// H-04 1113/1116：词缀绕开冷却闸门时，施放成立后清除槽位残留冷却，
// 避免形态结束或效果移除后旧冷却继续拦截；施放被拒绝时不得清除。
TEST_CASE("[Integration] Stage4B Batch3 - 1113/1116 冷却绕开时清除残留冷却") {
  LoadStage4BData();

  const auto configureSlot = [](entt::registry &registry,
                                entt::entity player, std::size_t slot,
                                uint32_t skill_id, float cooldown) {
    auto &active = registry.get<ActiveSkillsComponent>(player);
    active.slots[slot].id = skill_id;
    active.slots[slot].cooldown = cooldown;
    active.slots[slot].current_charges = 1;
    active.specialized_slots[slot].skill_id = skill_id;
    SkillSystem::RebakeSkillProfiles(registry, player);
  };

  // 1113 川流不息：携带旧冷却仍可施放，施放后冷却清零且不再设置新冷却。
  {
    entt::registry registry;
    const entt::entity player = MakePlayer(registry);
    REQUIRE(ApplyStatusFromDef(registry, player, 3057));
    configureSlot(registry, player, 0, 1, 4.0f);
    auto &intent = registry.emplace<SwordIntentComponent>(player);
    intent.max_stacks = 5;
    REQUIRE(SkillSystem::GainSwordIntent(registry, player, 1, 1));

    CHECK(SkillSystem::TryCast(registry, player, 0, Vector2{100.0f, 0.0f}));
    CHECK(CountExecutions(registry, 1) == 1u);
    CHECK(registry.get<ActiveSkillsComponent>(player).slots[0].cooldown ==
          doctest::Approx(0.0f));
  }

  // 1116 幻影闪：施放成功清掉旧冷却。
  {
    entt::registry registry;
    const entt::entity player = MakePlayer(registry);
    REQUIRE(ApplyStatusFromDef(registry, player, 3060));
    configureSlot(registry, player, 0, 9, 15.0f);
    auto &stats = registry.get<CombatStats>(player);
    stats.max_mana = 500.0f;
    stats.mana = 500.0f;

    CHECK(SkillSystem::TryCast(registry, player, 0, Vector2{100.0f, 0.0f}));
    CHECK(CountExecutions(registry, 9) == 1u);
    CHECK(registry.get<ActiveSkillsComponent>(player).slots[0].cooldown ==
          doctest::Approx(0.0f));
  }

  // 1116 法力不足被拒绝：旧冷却保持原值，不因拒绝而被清除。
  {
    entt::registry registry;
    const entt::entity player = MakePlayer(registry);
    REQUIRE(ApplyStatusFromDef(registry, player, 3060));
    configureSlot(registry, player, 0, 9, 15.0f);
    auto &stats = registry.get<CombatStats>(player);
    stats.max_mana = 500.0f;
    stats.mana = 90.0f;

    CHECK_FALSE(
        SkillSystem::TryCast(registry, player, 0, Vector2{100.0f, 0.0f}));
    CHECK(registry.get<ActiveSkillsComponent>(player).slots[0].cooldown ==
          doctest::Approx(15.0f));
  }
}

TEST_CASE("[Integration] Stage4B Batch3 - 3054 法力护盾 30% 承伤按 1:2 折算") {
  LoadStage4BData();

  {
    entt::registry registry;
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f, 1000.0f);
    registry.get<CombatStats>(player).max_mana = 100.0f;
    registry.get<CombatStats>(player).mana = 100.0f;
    REQUIRE(ApplyStatusFromDef(registry, player, 3054));

    REQUIRE_FALSE(CombatSystem::ApplyDamage(registry, player, 100.0f, entt::null,
                                      false, false));
    // 100 伤害：30 转由法力承担，消耗 15 法力，剩余 70 扣生命。
    CHECK(registry.get<CombatStats>(player).mana == doctest::Approx(85.0f));
    CHECK(registry.get<HealthComponent>(player).current ==
          doctest::Approx(930.0f));
  }

  // 法力不足：仅吸收可支付部分，余量回落生命。
  {
    entt::registry registry;
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f, 1000.0f);
    registry.get<CombatStats>(player).max_mana = 100.0f;
    registry.get<CombatStats>(player).mana = 5.0f;
    REQUIRE(ApplyStatusFromDef(registry, player, 3054));

    REQUIRE_FALSE(CombatSystem::ApplyDamage(registry, player, 100.0f, entt::null,
                                      false, false));
    CHECK(registry.get<CombatStats>(player).mana == doctest::Approx(0.0f));
    CHECK(registry.get<HealthComponent>(player).current ==
          doctest::Approx(910.0f));
  }

  // 无状态对照：100 伤害全部扣生命。
  {
    entt::registry registry;
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f, 1000.0f);
    registry.get<CombatStats>(player).max_mana = 100.0f;
    registry.get<CombatStats>(player).mana = 100.0f;
    REQUIRE_FALSE(CombatSystem::ApplyDamage(registry, player, 100.0f, entt::null,
                                      false, false));
    CHECK(registry.get<CombatStats>(player).mana == doctest::Approx(100.0f));
    CHECK(registry.get<HealthComponent>(player).current ==
          doctest::Approx(900.0f));
  }
}

TEST_CASE("[Integration] Stage4B Batch3 - 3050 影子分身复刻一次技能 0.3x") {
  LoadStage4BData();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  AddTempRule(registry, player,
              MakeRule(CombatEventType::OnDash,
                       TriggerActionKind::SpawnShadowClone, 3050u, 1.0f, 3.0f,
                       0.3f));

  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateOnDash(player, 7, 4.0f));

  entt::entity clone = entt::null;
  auto view = registry.view<ShadowCloneMimic, ShadowComponent>();
  for (const entt::entity entity : view) {
    clone = entity;
    break;
  }
  REQUIRE(clone != entt::null);
  const auto &mimic = registry.get<ShadowCloneMimic>(clone);
  const auto &shadow = registry.get<ShadowComponent>(clone);
  CHECK(mimic.owner == player);
  CHECK(mimic.awaiting_skill);
  CHECK(shadow.damage_scale == doctest::Approx(0.3f));
  CHECK(shadow.lifetime == doctest::Approx(3.0f));
  // 复制体自身不携带触发规则，不会递归触发新的分身。
  CHECK_FALSE(registry.all_of<TriggerRuleComponent>(clone));

  // 下一次施放把技能绑定到复制体，快照位置/目标/伤害系数同步。
  constexpr uint32_t kSkillId = 9;
  REQUIRE(SkillSystem::TryBindShadowCloneMimic(registry, player, kSkillId,
                                               {12.0f, 8.0f}));
  CHECK_FALSE(registry.get<ShadowCloneMimic>(clone).awaiting_skill);
  const auto &bound = registry.get<ShadowComponent>(clone).snapshot;
  CHECK(bound.skill_id == kSkillId);
  CHECK(registry.get<ShadowComponent>(clone).delay == doctest::Approx(0.0f));
  CHECK(registry.get<ShadowComponent>(clone).triggered == false);
  CHECK(bound.target_pos.x == doctest::Approx(12.0f));
  CHECK(bound.target_pos.y == doctest::Approx(8.0f));

  // 同一复制体不会重复绑定。
  CHECK_FALSE(SkillSystem::TryBindShadowCloneMimic(
      registry, player, kSkillId, {1.0f, 1.0f}));
}

TEST_CASE("[Integration] Stage4B Batch3 - 3055 一代宗师追加传奇位且全属性 +15%") {
  LoadStage4BData();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  auto &equipment = registry.get<EquipmentComponent>(player);

  // 同一传奇基底默认仅允许 1 件。
  const entt::entity ring_a = MakeLegendaryRing(registry, 9301, 5000);
  REQUIRE(InventorySystem::equipItem(registry, player, ring_a,
                                     EquipmentSlot::None));

  // 同一传奇基底默认仅允许 1 件：第二件进 Ring2 被拒绝。
  const entt::entity ring_b = MakeLegendaryRing(registry, 9302, 5000);
  CHECK_FALSE(InventorySystem::equipItem(registry, player, ring_b,
                                         EquipmentSlot::Ring2));

  // 3055 激活后额外开放 1 个同基底传奇位，第二件可进 Ring2。
  REQUIRE(ApplyStatusFromDef(registry, player, 3055));
  REQUIRE(InventorySystem::equipItem(registry, player, ring_b,
                                     EquipmentSlot::Ring2));
  CHECK(registry.get<EquipmentComponent>(player).get(EquipmentSlot::Ring2) ==
        ring_b);

  // 全属性 +15%：基础 20 → 23。
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  const auto &stats = registry.get<CombatStats>(player);
  CHECK(stats.effective_strength == doctest::Approx(23.0f));
  CHECK(stats.effective_dexterity == doctest::Approx(23.0f));
  CHECK(stats.effective_intelligence == doctest::Approx(23.0f));
  CHECK(stats.effective_vitality == doctest::Approx(23.0f));

  // 状态失效后恢复基础值。
  REQUIRE(SkillStatusService::RemoveById(registry, player, 3055u));
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  CHECK(registry.get<CombatStats>(player).effective_strength ==
        doctest::Approx(20.0f));
}

} // namespace NoMoreDay
