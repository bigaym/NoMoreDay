#include "game/foundation/data/TagRegistry.hpp"
// Stage 4B-B 第三批传奇词缀（1112-1116、1120）行为集成测试。
// 断言行为结果而非内部实现：波次覆盖、剑意消耗、灵力维持、分裂数量、
// 法力扣减与拒绝、旋风斩伤害与移速修正。
#include "TestCommon.hpp"

#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/CombatHooks.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/WhirlwindAura.hpp"
#include "game/foundation/data/SkillMechanicsRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/BoomerangDeliverySystem.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace NoMoreDay {
namespace {

constexpr float kDt = 1.0f / 60.0f;

// 1112-1116、1120 使用的状态技能 id。
constexpr uint32_t kStatusRendingStorm = 3056;
constexpr uint32_t kStatusFlowingRiver = 3057;
constexpr uint32_t kStatusInfiniteFormation = 3058;
constexpr uint32_t kStatusBoomerangGalaxy = 3059;
constexpr uint32_t kStatusShadowDash = 3060;
constexpr uint32_t kStatusWhirlwind = 3061;

// 技能 id：1 流云刺 / 2 裂空斩 / 3 灵剑决 / 8 飞刃回旋 / 9 幻影闪。
constexpr uint32_t kSkillFlowingThrust = 1;
constexpr uint32_t kSkillRendingWave = 2;
constexpr uint32_t kSkillBladeFormation = 3;
constexpr uint32_t kSkillBladeBoomerang = 8;
constexpr uint32_t kSkillPhantomFlash = 9;

// 1112/1115 设计参数（与 status_skills.json 一致）。
constexpr float kStormDamageScale = 0.75f;
constexpr float kBoomerangSplitDamageScale = 0.35f;
constexpr std::size_t kBoomerangSplitCount = 3;

// 1113/1116 资源参数。
constexpr int kFlowingIntentCost = 1;
constexpr float kShadowDashManaPct = 0.20f;

// 1120 旋风斩设计参数。
constexpr float kWhirlwindAttackInterval = 1.0f;
constexpr float kMoveSpeedWithStatus = 70.0f;
constexpr float kMoveSpeedWithoutStatus = 100.0f;

void LoadStage4BBData() {
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE(SkillRegistry::Get().LoadAuxSkillsFromJson(
      "assets/data/aux_skills.json"));
  REQUIRE(StatusSkillRegistry::Get().LoadFromJson(
      "assets/data/status_skills.json"));
  REQUIRE(data::SkillMechanicsRegistry::Get().LoadFromFile(
      "assets/data/skill_mechanics.json"));
  SkillBehaviorRegistry::Initialize();
  CombatEventDispatcher::Init();
  SkillSystem::InitHooks();
  REQUIRE(ReloadModifierRuntimeFromAsset());
  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().BeginFrame(kDt);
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

// 按状态定义字段（含 status_flags、params、modifier 绑定）施加状态。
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

// 直接调用技能行为，绕过冷却/法力/输入闸门，用于隔离被测机制。
bool CastBehavior(entt::registry &registry, entt::entity caster,
                  uint32_t skill_id, Vector2 target) {
  const auto cast_func = SkillBehaviorRegistry::GetCast(skill_id);
  if (cast_func == nullptr) {
    return false;
  }
  SkillExecution exec{};
  exec.skill_id = skill_id;
  exec.owner = caster;
  exec.target_pos = target;
  cast_func(registry, caster, exec);
  return true;
}

void ConfigureSlot(entt::registry &registry, entt::entity player,
                   std::size_t slot, uint32_t skill_id, float cooldown) {
  auto &active = registry.get<ActiveSkillsComponent>(player);
  active.slots[slot].id = skill_id;
  active.slots[slot].cooldown = cooldown;
  active.slots[slot].current_charges = 1;
  active.specialized_slots[slot].skill_id = skill_id;
  SkillSystem::RebakeSkillProfiles(registry, player);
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

entt::entity MakeWeapon(entt::registry &registry, uint32_t item_id,
                        WeaponSubtype subtype) {
  const entt::entity entity = registry.create();
  ItemComponent item;
  item.id = item_id;
  item.name = "Whirlwind Test Weapon";
  item.type = ItemType::Weapon;
  item.slot = EquipmentSlot::MainHand;
  item.weaponSubtype = subtype;
  item.rarity = Rarity::Common;
  item.itemLevel = 1;
  item.quantity = 1;
  registry.emplace<ItemComponent>(entity, std::move(item));
  return entity;
}

// 剑气波次采样：方向单位向量 + 单发 extra 伤害系数。
struct WaveSample {
  float dir_x = 0.0f;
  float dir_y = 0.0f;
  float more_damage = 0.0f;
};

std::vector<WaveSample> CollectPlayerWaves(entt::registry &registry,
                                           entt::entity owner) {
  std::vector<WaveSample> waves;
  auto view = registry.view<Projectile, Velocity>();
  for (const entt::entity entity : view) {
    const auto &projectile = registry.get<Projectile>(entity);
    if (projectile.owner != owner) {
      continue;
    }
    const auto &velocity = registry.get<Velocity>(entity);
    const float length = std::sqrt(velocity.vx * velocity.vx +
                                   velocity.vy * velocity.vy);
    if (length <= 0.0f) {
      continue;
    }
    WaveSample sample;
    sample.dir_x = velocity.vx / length;
    sample.dir_y = velocity.vy / length;
    if (projectile.payload_context.has_value()) {
      sample.more_damage = projectile.payload_context->more_damage;
    }
    waves.push_back(sample);
  }
  return waves;
}

} // namespace

// 1112 leg_rending_storm：裂空斩变为 360° 全向剑气，单发伤害系数 0.75。
TEST_CASE("[Integration] Stage4BB - 1112 裂空斩 360 度全向剑气与 0.75 伤害") {
  LoadStage4BBData();

  // 基线：未装备词缀时为前向扇形。
  entt::registry baseline_registry;
  const entt::entity baseline_player = MakePlayer(baseline_registry);
  REQUIRE(CastBehavior(baseline_registry, baseline_player, kSkillRendingWave,
                       Vector2{300.0f, 0.0f}));
  const auto baseline_waves =
      CollectPlayerWaves(baseline_registry, baseline_player);
  REQUIRE(!baseline_waves.empty());
  const float baseline_damage = baseline_waves.front().more_damage;
  REQUIRE(baseline_damage > 0.0f);
  float baseline_total = 0.0f;
  for (const WaveSample &wave : baseline_waves) {
    CHECK(wave.dir_x > 0.8f);
    baseline_total += wave.more_damage;
  }
  REQUIRE(baseline_total > 0.0f);

  // 词缀：全向覆盖（含身后），总倍率降低为 0.75，按波数均摊到每道剑气。
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  REQUIRE(ApplyStatusFromDef(registry, player, kStatusRendingStorm));
  REQUIRE(CastBehavior(registry, player, kSkillRendingWave,
                       Vector2{300.0f, 0.0f}));
  const auto waves = CollectPlayerWaves(registry, player);
  REQUIRE(waves.size() >= 8);

  std::size_t backward = 0;
  float status_damage = 0.0f;
  float status_total = 0.0f;
  for (const WaveSample &wave : waves) {
    if (wave.dir_x < -0.5f) {
      ++backward;
    }
    status_damage = std::max(status_damage, wave.more_damage);
    status_total += wave.more_damage;
  }
  CHECK(backward >= 2);
  REQUIRE(status_damage > 0.0f);
  // 单发不再等于 0.75 基线，避免 8 波叠加超模；总伤害守恒为基线总量 × 0.75。
  CHECK(status_damage < baseline_damage);
  CHECK(status_total ==
        doctest::Approx(baseline_total * kStormDamageScale).epsilon(0.001f));
}

// 1113 leg_flowing_river：流云刺冷却归零，每次施放消耗 1 层剑意。
TEST_CASE("[Integration] Stage4BB - 1113 流云刺冷却归零并消耗剑意") {
  LoadStage4BBData();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  REQUIRE(ApplyStatusFromDef(registry, player, kStatusFlowingRiver));
  constexpr std::size_t kSlot = 0;
  ConfigureSlot(registry, player, kSlot, kSkillFlowingThrust, 4.0f);
  auto &intent = registry.emplace<SwordIntentComponent>(player);
  intent.max_stacks = 5;
  REQUIRE(SkillSystem::GainSwordIntent(registry, player, 1,
                                       kSkillFlowingThrust));
  CHECK(intent.stacks == 1);

  auto &active = registry.get<ActiveSkillsComponent>(player);
  auto &stats = registry.get<CombatStats>(player);
  const float mana_before = stats.mana;

  CHECK(SkillSystem::TryCast(registry, player, kSlot, Vector2{100.0f, 0.0f}));
  CHECK(CountExecutions(registry, kSkillFlowingThrust) == 1);
  // 冷却归零：未重新开始计时，也不受冷却闸门拦截。
  CHECK(active.slots[kSlot].cooldown == doctest::Approx(0.0f).epsilon(0.0001f));
  CHECK(stats.mana < mana_before);

  // 剑意已耗尽：第二次施放被拒绝且不产生消耗。
  const float mana_after_first = stats.mana;
  CHECK_FALSE(
      SkillSystem::TryCast(registry, player, kSlot, Vector2{100.0f, 0.0f}));
  CHECK(CountExecutions(registry, kSkillFlowingThrust) == 1);
  CHECK(stats.mana == doctest::Approx(mana_after_first).epsilon(0.0001f));
}

// 1114 leg_infinite_formation：灵剑决持续开启，每秒消耗 10 点法力。
TEST_CASE("[Integration] Stage4BB - 1114 灵剑决每秒法力维持") {
  LoadStage4BBData();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  REQUIRE(ApplyStatusFromDef(registry, player, kStatusInfiniteFormation));
  REQUIRE(CastBehavior(registry, player, kSkillBladeFormation,
                       Vector2{100.0f, 100.0f}));
  auto *formation = registry.try_get<BladeFormationComponent>(player);
  REQUIRE(formation != nullptr);
  CHECK(formation->continuous);
  // 隔离灵力网络回蓝，只观察维持消耗。
  formation->mana_regen_per_sword = 0.0f;
  formation->mana_upkeep_accum = 0.0f;

  auto &stats = registry.get<CombatStats>(player);
  stats.mana = 100.0f;
  systems::SpatialHashGrid grid(200, 200, 50.0f);
  SkillSystem::Update(registry, grid, 1.0f);
  CHECK(stats.mana == doctest::Approx(90.0f).epsilon(0.01f));
  CHECK(registry.all_of<BladeFormationComponent>(player));

  // 法力不足一次维持量：扣空并自动关闭。
  stats.mana = 5.0f;
  SkillSystem::Update(registry, grid, 1.0f);
  CHECK(stats.mana == doctest::Approx(0.0f).epsilon(0.01f));
  CHECK_FALSE(registry.all_of<BladeFormationComponent>(player));
}

// 1114 续：主动施放关闭，解除状态后自动关闭。
TEST_CASE("[Integration] Stage4BB - 1114 灵剑决主动关闭与状态解除") {
  LoadStage4BBData();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  REQUIRE(ApplyStatusFromDef(registry, player, kStatusInfiniteFormation));
  REQUIRE(CastBehavior(registry, player, kSkillBladeFormation,
                       Vector2{100.0f, 100.0f}));
  REQUIRE(registry.all_of<BladeFormationComponent>(player));

  constexpr std::size_t kSlot = 0;
  ConfigureSlot(registry, player, kSlot, kSkillBladeFormation, 5.0f);
  SkillSystem::HandleSkillInput(registry, player, kSlot,
                                Vector2{100.0f, 100.0f});
  CHECK_FALSE(registry.all_of<BladeFormationComponent>(player));

  // 重新开启后解除状态，下一帧自动关闭。
  REQUIRE(CastBehavior(registry, player, kSkillBladeFormation,
                       Vector2{100.0f, 100.0f}));
  REQUIRE(registry.all_of<BladeFormationComponent>(player));
  SkillStatusService::RemoveById(registry, player, kStatusInfiniteFormation);
  systems::SpatialHashGrid grid(200, 200, 50.0f);
  SkillSystem::Update(registry, grid, 1.0f);
  CHECK_FALSE(registry.all_of<BladeFormationComponent>(player));
}

// 1115 leg_boomerang_galaxy：折返阶段分裂为 3 枚小型飞刃。
TEST_CASE("[Integration] Stage4BB - 1115 飞刃回旋折返分裂三枚小型飞刃") {
  LoadStage4BBData();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  REQUIRE(ApplyStatusFromDef(registry, player, kStatusBoomerangGalaxy));
  REQUIRE(CastBehavior(registry, player, kSkillBladeBoomerang,
                       Vector2{200.0f, 0.0f}));

  entt::entity source = entt::null;
  auto view = registry.view<BoomerangComponent>();
  for (const entt::entity entity : view) {
    const auto &boomerang = registry.get<BoomerangComponent>(entity);
    if (boomerang.owner == player &&
        boomerang.skill_id == kSkillBladeBoomerang && boomerang.catch_by_owner) {
      REQUIRE(source == entt::null);
      source = entity;
    }
  }
  REQUIRE(source != entt::null);
  const auto &source_proj = registry.get<Projectile>(source);
  REQUIRE(!source_proj.snapshot.damage_multipliers.empty());
  const float source_multiplier = source_proj.snapshot.damage_multipliers.front();
  const float source_radius = source_proj.radius;

  // 把飞刃推到最大距离之外，下一帧折返触发分裂。
  registry.get<BoomerangComponent>(source).max_distance = 100.0f;
  auto &source_pos = registry.get<Position>(source);
  source_pos.x = 500.0f;
  source_pos.y = 0.0f;
  registry.get<BoomerangComponent>(source).hover_duration = 0.0f;
  systems::SpatialHashGrid grid(800, 800, 50.0f);
  // 第一次推进到顶点；顶点停驻结束（hover_duration=0）后再次推进进入折返并分裂。
  BoomerangDeliverySystem::Update(registry, grid, kDt);
  BoomerangDeliverySystem::Update(registry, grid, kDt);

  std::size_t minis = 0;
  bool radius_scaled = false;
  bool damage_scaled = false;
  auto mini_view = registry.view<BoomerangComponent, Projectile>();
  for (const entt::entity entity : mini_view) {
    if (entity == source) {
      continue;
    }
    const auto &boomerang = registry.get<BoomerangComponent>(entity);
    if (boomerang.owner != player || boomerang.catch_by_owner ||
        boomerang.skill_id != kSkillBladeBoomerang) {
      continue;
    }
    ++minis;
    const auto &projectile = registry.get<Projectile>(entity);
    if (projectile.radius < source_radius) {
      radius_scaled = true;
    }
    if (!projectile.snapshot.damage_multipliers.empty() &&
        std::abs(projectile.snapshot.damage_multipliers.front() -
                 source_multiplier * kBoomerangSplitDamageScale) < 0.01f) {
      damage_scaled = true;
    }
  }
  CHECK(minis == kBoomerangSplitCount);
  CHECK(radius_scaled);
  CHECK(damage_scaled);
  CHECK(registry.get<BoomerangComponent>(source).phase ==
        BoomerangPhase::Returning);
}

// 1116 leg_shadow_dash：幻影闪取消冷却，改为消耗 20% 最大法力。
TEST_CASE("[Integration] Stage4BB - 1116 幻影闪消耗 20% 最大法力") {
  LoadStage4BBData();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  REQUIRE(ApplyStatusFromDef(registry, player, kStatusShadowDash));
  constexpr std::size_t kSlot = 0;
  ConfigureSlot(registry, player, kSlot, kSkillPhantomFlash, 15.0f);

  auto &stats = registry.get<CombatStats>(player);
  auto &active = registry.get<ActiveSkillsComponent>(player);
  stats.max_mana = 500.0f;
  stats.mana = 500.0f;

  CHECK(SkillSystem::TryCast(registry, player, kSlot, Vector2{100.0f, 0.0f}));
  CHECK(CountExecutions(registry, kSkillPhantomFlash) == 1);
  CHECK(stats.mana ==
        doctest::Approx(500.0f * (1.0f - kShadowDashManaPct)).epsilon(0.01f));
  // 冷却被绕开：施放后旧冷却清零，未重新进入计时。
  CHECK(active.slots[kSlot].cooldown == doctest::Approx(0.0f).epsilon(0.0001f));

  // 蓝量低于 20% 上限：拒绝施放并保留蓝量。
  entt::registry low_registry;
  const entt::entity low_player = MakePlayer(low_registry);
  REQUIRE(ApplyStatusFromDef(low_registry, low_player, kStatusShadowDash));
  ConfigureSlot(low_registry, low_player, kSlot, kSkillPhantomFlash, 15.0f);
  auto &low_stats = low_registry.get<CombatStats>(low_player);
  low_stats.max_mana = 500.0f;
  low_stats.mana = 90.0f;
  CHECK_FALSE(
      SkillSystem::TryCast(low_registry, low_player, kSlot, Vector2{100.0f, 0.0f}));
  CHECK(CountExecutions(low_registry, kSkillPhantomFlash) == 0);
  CHECK(low_stats.mana == doctest::Approx(90.0f).epsilon(0.0001f));
}

// 1120 leg_whirlwind：剑类武器且移动时自动斩击，移速 -30%。
TEST_CASE("[Integration] Stage4BB - 1120 旋风斩移动触发与移速修正") {
  LoadStage4BBData();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  REQUIRE(ApplyStatusFromDef(registry, player, kStatusWhirlwind));

  const entt::entity sword = MakeWeapon(registry, 9001, WeaponSubtype::Sword);
  REQUIRE(InventorySystem::equipItem(registry, player, sword,
                                     EquipmentSlot::MainHand));

  auto &stats = registry.get<CombatStats>(player);
  stats.min_weapon_damage = 10.0f;
  stats.max_weapon_damage = 20.0f;
  stats.attack_speed = 1.0f;

  registry.emplace<Velocity>(player, 100.0f, 0.0f);

  const entt::entity enemy = registry.create();
  registry.emplace<EnemyTag>(enemy);
  registry.emplace<Position>(enemy, 50.0f, 0.0f);
  auto &enemy_stats = registry.emplace<CombatStats>(enemy);
  enemy_stats.max_health = 1000.0f;
  enemy_stats.health = 1000.0f;
  auto &enemy_health = registry.emplace<HealthComponent>(enemy);
  enemy_health.max = 1000.0f;
  enemy_health.current = 1000.0f;

  systems::SpatialHashGrid grid(400, 400, 50.0f);
  grid.rebuild(registry.view<Position>(), registry);

  // 测试关闭伤害特效，同时保留 Combat 域完整的快照/反击/击杀 Hook。
  RegisterDamageResolutionHooks(MakeCombatDamageResolutionHooks(false));

  // 不足一个攻速周期：挂载组件但不造成伤害。
  SkillSystem::UpdateWhirlwindAuras(registry, grid, 0.5f);
  REQUIRE(registry.all_of<WhirlwindAuraComponent>(player));
  CHECK(enemy_health.current == doctest::Approx(1000.0f).epsilon(0.001f));

  // 达到周期：对半径内敌人造成斩击伤害。
  SkillSystem::UpdateWhirlwindAuras(registry, grid, 0.6f);
  CHECK(kWhirlwindAttackInterval <= 1.0f);
  CHECK(enemy_health.current < 1000.0f);
  CHECK(enemy_health.current > 0.0f);

  // 静止：不再斩击。
  auto &velocity = registry.get<Velocity>(player);
  velocity.vx = 0.0f;
  velocity.vy = 0.0f;
  registry.get<WhirlwindAuraComponent>(player).timer = 0.0f;
  const float health_when_stopped = enemy_health.current;
  SkillSystem::UpdateWhirlwindAuras(registry, grid, 0.6f);
  SkillSystem::UpdateWhirlwindAuras(registry, grid, 0.6f);
  CHECK(enemy_health.current == doctest::Approx(health_when_stopped).epsilon(0.001f));

  // 非剑类武器：移动也不触发。
  REQUIRE(InventorySystem::unequipItem(registry, player,
                                       EquipmentSlot::MainHand));
  const entt::entity axe = MakeWeapon(registry, 9002, WeaponSubtype::Axe);
  REQUIRE(
      InventorySystem::equipItem(registry, player, axe, EquipmentSlot::MainHand));
  velocity.vx = 100.0f;
  velocity.vy = 0.0f;
  registry.get<WhirlwindAuraComponent>(player).timer = 0.0f;
  const float health_before_axe = enemy_health.current;
  SkillSystem::UpdateWhirlwindAuras(registry, grid, 0.6f);
  SkillSystem::UpdateWhirlwindAuras(registry, grid, 0.6f);
  CHECK(enemy_health.current == doctest::Approx(health_before_axe).epsilon(0.001f));

  // 移速修正：状态 modifier 只在移动时生效。
  REQUIRE(InventorySystem::unequipItem(registry, player,
                                       EquipmentSlot::MainHand));
  REQUIRE(InventorySystem::equipItem(registry, player, sword,
                                     EquipmentSlot::MainHand));
  velocity.vx = 100.0f;
  velocity.vy = 0.0f;
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  const float moving_speed = StatsSystem::GetStatWithTags(
      registry, player, StatType::MoveSpeed, Tag::None, 0);
  CHECK(moving_speed == doctest::Approx(kMoveSpeedWithStatus).epsilon(0.5f));

  velocity.vx = 0.0f;
  velocity.vy = 0.0f;
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  const float idle_speed = StatsSystem::GetStatWithTags(
      registry, player, StatType::MoveSpeed, Tag::None, 0);
  CHECK(idle_speed == doctest::Approx(kMoveSpeedWithoutStatus).epsilon(0.5f));
}

} // namespace NoMoreDay
