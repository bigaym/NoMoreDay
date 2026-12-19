#include "game/foundation/data/TagRegistry.hpp"
#include "TestCommon.hpp"
#include "game/contracts/impl/StatsSystem.hpp"

#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/Combat.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/DamageType.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SkillMechanicsRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/systems/combat/HazardSystem.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/BoomerangDeliverySystem.hpp"
#include "game/systems/skill/OrbitingSentinelDeliverySystem.hpp"
#include "game/systems/skill/ProjectileSystem.hpp"
#include "game/systems/skill/SkillSpecializationBaker.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include "game/contracts/CombatHooks.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"

#include <cmath>

namespace NoMoreDay {
namespace {

constexpr uint32_t kSkillId = 2;

void RegisterTestResolutionHooks() {
  // 测试关闭伤害特效，同时保留 Combat 域完整的快照/反击/击杀 Hook。
  RegisterDamageResolutionHooks(MakeCombatDamageResolutionHooks(false));
}

void LoadSkillData() {
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE(data::SkillMechanicsRegistry::Get().LoadFromFile("assets/data/skill_mechanics.json"));
  // 200/201/202/210 的专精数值已迁入 UMR canonical 记录，烘焙结果依赖真实运行时数据。
  // 该 registry 是进程级单例，会被其它用例注入的合成 blob 覆盖，故显式重载以消除顺序依赖。
  REQUIRE(ReloadModifierRuntimeFromAsset());
  SkillBehaviorRegistry::Initialize();
  ProcBudgetManager::Get().ResetForTests();
  CombatEventDispatcher::Init();
  RegisterTestResolutionHooks();
  auto &ailments = systems::AilmentRegistry::Get();
  ailments.ResetForTests();
  REQUIRE(ailments.EnsureLoaded());
}

void MakeDeterministic(CombatStats &stats) {
  stats.crit_chance = 0.0f;
  stats.crit_damage = 1.5f;
  stats.cached_area_level = 1;
}

entt::entity MakePlayer(entt::registry &registry, float x, float y,
                        const std::unordered_map<uint32_t, int> &nodes) {
  auto player = registry.create();
  registry.emplace<Position>(player, x, y);
  auto &stats = registry.emplace<CombatStats>(player);
  stats.max_health = 100.0f;
  stats.health = 100.0f;
  stats.max_mana = 100.0f;
  stats.mana = 100.0f;
  stats.min_weapon_damage = 50.0f;
  stats.max_weapon_damage = 50.0f;
  stats.effective_dexterity = 50.0f;
  MakeDeterministic(stats);
  registry.emplace<HealthComponent>(player, 100.0f, 100.0f);

  auto &active = registry.emplace<ActiveSkillsComponent>(player);
  active.slots[0].id = kSkillId;
  active.slots[0].current_charges = 1;
  active.specialized_slots[0].skill_id = kSkillId;
  active.specialized_slots[0].allocated_points = nodes;
  return player;
}

entt::entity MakeEnemy(entt::registry &registry, float x, float y, float health = 1000.0f) {
  auto enemy = registry.create();
  registry.emplace<Position>(enemy, x, y);
  registry.emplace<EnemyTag>(enemy);
  auto &stats = registry.emplace<CombatStats>(enemy);
  stats.max_health = health;
  stats.health = health;
  MakeDeterministic(stats);
  registry.emplace<HealthComponent>(enemy, health, health);
  return enemy;
}

void CastRendingWave(entt::registry &registry, entt::entity player, Vector2 target_pos) {
  SkillExecution exec;
  exec.skill_id = kSkillId;
  exec.owner = player;
  exec.target_pos = target_pos;
  exec.cast_id = 1;

  auto castFunc = SkillBehaviorRegistry::GetCast(kSkillId);
  REQUIRE(castFunc != nullptr);
  castFunc(registry, player, exec);
}

// 手动施加 3056 裂空风暴状态实例：只写旗标与层数，参数在数据缺失时
// 走 kStormDefaultDamageScale 回退 (0.75)，避免依赖进程级状态数据加载顺序。
void ApplyRendingStorm(entt::registry &registry, entt::entity target) {
  auto &statuses = registry.emplace_or_replace<SkillStatusComponent>(target);
  statuses.Clear();
  auto &inst = statuses.instances[0];
  inst.status_skill_id = 3056;
  inst.source_kind = TriggerSourceKind::StatusSkill;
  inst.source_id = 3056;
  inst.caster = target;
  inst.stacks = 1;
  inst.max_stacks = 1;
  inst.duration = -1.0f;
  inst.remaining = -1.0f;
  inst.status_flags = static_cast<uint32_t>(StatusFlags::RendingStorm);
  statuses.count = 1;
}

// 汇总玩家本次施放所有主波的 more_damage：即总伤害倍率预算，
// 用于验证风暴补足波数后的总伤害守恒。
float SumWaveDamageScale(entt::registry &registry, entt::entity owner,
                         int *outCount = nullptr) {
  float total = 0.0f;
  int count = 0;
  for (const entt::entity entity : registry.view<Projectile>()) {
    const auto &proj = registry.get<Projectile>(entity);
    if (proj.owner != owner || !proj.payload_context.has_value()) {
      continue;
    }
    total += proj.payload_context->more_damage;
    ++count;
  }
  if (outCount != nullptr) {
    *outCount = count;
  }
  return total;
}

} // namespace

// ============================================================================
// Base Tier Tests (200 - 203)
// ============================================================================

TEST_CASE("[Unit] RendingWave - 200 WaveExpansion scales area radius and range") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{200, 4}}); // max 4 points

  BakedSkillProfile profile{};
  SkillSpecializationBaker::Bake(registry, player, kSkillId,
                                &registry.get<ActiveSkillsComponent>(player).specialized_slots[0],
                                profile, nullptr);

  // Base area_radius = 35.0f * (1 + 0.1 * 4) = 49.0f
  CHECK(profile.area_radius == doctest::Approx(49.0f));
  // Range = 100 * (1 + 0.1 * 4) = 140.0f
  CHECK(profile.delivery.range == doctest::Approx(140.0f));

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  const auto &proj = projView.get<Projectile>(*projView.begin());
  CHECK(proj.radius == doctest::Approx(49.0f));
  CHECK(proj.lifeTime == doctest::Approx(140.0f / 300.0f));
}

TEST_CASE("[Unit] RendingWave - 201 Focus reduces mana cost") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{201, 3}}); // 3 points -> -3 mana

  BakedSkillProfile profile{};
  SkillSpecializationBaker::Bake(registry, player, kSkillId,
                                &registry.get<ActiveSkillsComponent>(player).specialized_slots[0],
                                profile, nullptr);

  // Base mana = 10.0f - 3.0f = 7.0f
  CHECK(profile.effective_mana_cost == doctest::Approx(7.0f));
}

TEST_CASE("[Unit] RendingWave - 202 Edge grants more physical damage") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{202, 5}}); // max 5 points -> +50%

  BakedSkillProfile profile{};
  SkillSpecializationBaker::Bake(registry, player, kSkillId,
                                &registry.get<ActiveSkillsComponent>(player).specialized_slots[0],
                                profile, nullptr);

  CHECK(profile.more_damage_mult == doctest::Approx(1.50f));
}

// ============================================================================
// Branch A Tests: Multi-Wave, Split, Scatter, Orbit, Pursuit (210 - 215)
// ============================================================================

TEST_CASE("[Unit] RendingWave - 210 MultiWave increases projectile count and applies penalty") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{210, 3}}); // +3 projectiles, -15% penalty (0.85x)

  BakedSkillProfile profile{};
  SkillSpecializationBaker::Bake(registry, player, kSkillId,
                                &registry.get<ActiveSkillsComponent>(player).specialized_slots[0],
                                profile, nullptr);

  CHECK(profile.projectile_count == 4);
  CHECK(profile.more_damage_mult == doctest::Approx(0.85f));

  CastRendingWave(registry, player, {200.0f, 0.0f});

  int count = 0;
  for (auto ent : registry.view<Projectile>()) {
    (void)ent;
    count++;
  }
  CHECK(count == 4);
}

TEST_CASE("[Unit] RendingWave - 211 & 212 Fracture & ChainReaction set homing split") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{211, 1}, {212, 2}});

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  auto ent = *projView.begin();
  const auto &proj = projView.get<Projectile>(ent);

  // Fracture: pierce is false so it splits on first hit!
  CHECK_FALSE(proj.pierce);
  CHECK(proj.on_death == Projectile::OnDeathBehavior::Split);
  CHECK(proj.split_count == 3);
  CHECK(proj.split_homing);
  // 主剑气不应自身追踪敌人，而是直线飞行
  CHECK_FALSE(registry.any_of<HomingTag>(ent));
  CHECK_FALSE(registry.any_of<SeekerComponent>(ent));

  // 211 分裂参数自 skill_mechanics.json (节点211) 接线；
  // 212 追踪角度强化：5.0 * (1 + 0.15 * 2) = 6.5
  // 212 追踪速度提升：0.8 * (1 + 0.10 * 2) = 0.96
  CHECK(proj.split_damage_mult == doctest::Approx(0.5f));
  CHECK(proj.split_speed_mult == doctest::Approx(0.96f));
  CHECK(proj.split_turn_rate == doctest::Approx(5.0f * 1.30f));

  // 模拟主剑气死亡（命中敌人或寿命耗尽），触发分裂生成子剑气
  ProjectileSystem::OnProjectileDeath(registry, ent, proj, ProjectileSystem::DeathReason::Collision);

  // 验证分裂生成的 3 道较小剑气具备追踪属性
  int childCount = 0;
  for (auto childEnt : registry.view<Projectile>()) {
    if (childEnt == ent) continue;
    childCount++;
    CHECK(registry.any_of<HomingTag>(childEnt));
    REQUIRE(registry.any_of<SeekerComponent>(childEnt));
    const auto &childSeeker = registry.get<SeekerComponent>(childEnt);
    CHECK(childSeeker.turn_rate == doctest::Approx(5.0f * 1.30f));
    const auto &childProj = registry.get<Projectile>(childEnt);
    CHECK_FALSE(childProj.pierce);
    CHECK(childProj.on_death == Projectile::OnDeathBehavior::None);
    CHECK(childProj.lifeTime == doctest::Approx(1.2f));
  }
  CHECK(childCount == 3);
}

TEST_CASE("[Unit] RendingWave - 213 Scatter explodes into 8 piercing shards") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{213, 1}});

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  const auto &proj = projView.get<Projectile>(*projView.begin());

  CHECK_FALSE(proj.pierce);
  CHECK(proj.on_death == Projectile::OnDeathBehavior::Explode);
  CHECK(proj.explode_count == 8);
}

TEST_CASE("[Unit] RendingWave - 214 Orbit creates OrbitingSentinel with 3s lifetime") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{214, 1}});

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto sentinelView = registry.view<OrbitingSentinelComponent, Projectile, Velocity>();
  REQUIRE(sentinelView.begin() != sentinelView.end());

  const auto &sentinel = sentinelView.get<OrbitingSentinelComponent>(*sentinelView.begin());
  const auto &proj = sentinelView.get<Projectile>(*sentinelView.begin());
  const auto &vel = sentinelView.get<Velocity>(*sentinelView.begin());

  CHECK(sentinel.anchor_entity == player);
  CHECK(sentinel.orbit_radius == doctest::Approx(60.0f));
  CHECK(proj.lifeTime == doctest::Approx(3.0f));
  CHECK(proj.visualType == 3); // 新月剑弧形态
  // 切线速度不为零，用于驱动 Shader 朝向与粒子拖尾
  CHECK((vel.vx != 0.0f || vel.vy != 0.0f));
}

TEST_CASE("[Unit] RendingWave - 214 Orbit survives ProjectileSystem update and does not get destroyed on frame 1") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{214, 1}});

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto sentinelView = registry.view<OrbitingSentinelComponent, Projectile>();
  REQUIRE(sentinelView.begin() != sentinelView.end());
  auto ent = *sentinelView.begin();

  // 模拟运行 1 帧 ProjectileSystem 更新
  ProjectileSystem::Update(registry, grid, 0.016f);

  // 核心断言：首帧绝不可被当作静态瞬态 Hitbox 销毁
  REQUIRE(registry.valid(ent));
  const auto &proj = registry.get<Projectile>(ent);
  CHECK(proj.lifeTime > 2.0f);
  CHECK_FALSE(proj.hitLimitReached);
}

TEST_CASE("[Unit] RendingWave - 214 Orbit rotates and deals continuous damage to multiple enemies over time") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  auto player = MakePlayer(registry, 0.0f, 0.0f, {{214, 1}});
  auto enemy1 = MakeEnemy(registry, 60.0f, 0.0f, 1000.0f);
  auto enemy2 = MakeEnemy(registry, 0.0f, 60.0f, 1000.0f);

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto sentinelView = registry.view<OrbitingSentinelComponent, Position, Velocity>();
  REQUIRE(sentinelView.begin() != sentinelView.end());
  auto ent = *sentinelView.begin();
  const auto &sentinel = sentinelView.get<OrbitingSentinelComponent>(ent);
  CHECK(sentinel.damage_mult == doctest::Approx(0.35f));

  const float initialHp1 = registry.get<HealthComponent>(enemy1).current;
  const float initialHp2 = registry.get<HealthComponent>(enemy2).current;

  // 运行多个 Tick（每次 0.2s，共 1.6s，完成一整圈 360° 旋转，覆盖全周向敌人）
  for (int i = 0; i < 8; ++i) {
    OrbitingSentinelDeliverySystem::Update(registry, grid, 0.2f);
    ProjectileSystem::Update(registry, grid, 0.2f);
  }

  // 实体仍然存活（总共经过 1.6s，总寿命 3.0s）
  REQUIRE(registry.valid(ent));

  // 两个处于环绕范围内的敌人都受到了持续打击伤害（证明移除了 break 截断）
  const float hp1 = registry.get<HealthComponent>(enemy1).current;
  const float hp2 = registry.get<HealthComponent>(enemy2).current;
  CHECK(hp1 < initialHp1);
  CHECK(hp2 < initialHp2);

  // 验证切线速度保持非零
  const auto &vel = registry.get<Velocity>(ent);
  CHECK((vel.vx != 0.0f || vel.vy != 0.0f));
}

TEST_CASE("[Unit] RendingWave - 214 Orbit multi-wave spawns multiple evenly spaced orbiting blades") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  // 点亮 214 星环护体 + 210 多重剑气 2 级 (共 3 发波刃)
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{214, 1}, {210, 2}});

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto sentinelView = registry.view<OrbitingSentinelComponent, Projectile>();
  int count = 0;
  std::vector<float> angles;
  for (auto ent : sentinelView) {
    count++;
    angles.push_back(sentinelView.get<OrbitingSentinelComponent>(ent).current_angle);
  }

  CHECK(count == 3);
  if (count == 3) {
    // 验证 3 把飞剑相位均匀分布（相隔约 120 度）
    float diff1 = std::abs(angles[1] - angles[0]);
    float diff2 = std::abs(angles[2] - angles[1]);
    CHECK(diff1 == doctest::Approx(120.0f));
    CHECK(diff2 == doctest::Approx(120.0f));
  }
}

TEST_CASE("[Unit] RendingWave - 215 SpiritPursuit spawns companion spirit blade") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{215, 1}});
  registry.emplace<BladeFormationComponent>(player); // Active Blade Formation

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto spiritView = registry.view<SpiritSwordTag, Projectile>();
  REQUIRE(spiritView.begin() != spiritView.end());
  const auto &spProj = spiritView.get<Projectile>(*spiritView.begin());
  CHECK(spProj.owner == player);
  CHECK(spProj.payload_context.has_value());
  CHECK(spProj.payload_context->more_damage == doctest::Approx(0.20f));
}

// ============================================================================
// Branch B Tests: Boomerang, DoubleHit, Gravity, TimeLock (230 - 235)
// ============================================================================

TEST_CASE("[Unit] RendingWave - 230 & 231 Boomerang has sufficient lifetime and DoubleHit More scaling") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{230, 1}, {231, 4}}); // max 4 points -> +60%

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto boomView = registry.view<BoomerangComponent, Projectile>();
  REQUIRE(boomView.begin() != boomView.end());

  const auto &bc = boomView.get<BoomerangComponent>(*boomView.begin());
  const auto &proj = boomView.get<Projectile>(*boomView.begin());

  // Lifetime must be >= 3.0s (not truncated at 1.2s!)
  CHECK(proj.lifeTime >= 3.0f);
  CHECK(bc.phase == BoomerangPhase::Outward);
  CHECK_FALSE(bc.catch_by_owner); // Skill 2 has no catch refund
  // Returning damage multiplier = 0.70 * (1 + 0.15 * 4) = 0.70 * 1.60 = 1.12
  CHECK(bc.returning_damage_mult == doctest::Approx(1.12f));
}

TEST_CASE("[Unit] RendingWave - 230 Boomerang returning damage scales by returning_damage_mult (30% penalty)") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{230, 1}}); // 仅点 230，折返惩罚 30% -> returning_damage_mult = 0.70f
  systems::SpatialHashGrid grid(100, 100, 64.0f);

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto boomView = registry.view<BoomerangComponent, Projectile>();
  REQUIRE(boomView.begin() != boomView.end());
  auto projEnt = *boomView.begin();
  const auto &bc = boomView.get<BoomerangComponent>(projEnt);
  CHECK(bc.returning_damage_mult == doctest::Approx(0.70f));
  const auto *proj = registry.try_get<Projectile>(projEnt);

  // 1. 确保投射物实体挂载了 DamageSnapshotComponent (由 ProjectileSystem::Update 生成)
  ProjectileSystem::Update(registry, grid, 0.016f);
  auto *snap = registry.try_get<damage::DamageSnapshotComponent>(projEnt);
  REQUIRE(snap != nullptr);
  const float outwardPhysicalDmg = snap->snapshot.base_damage[0];
  CHECK(outwardPhysicalDmg > 0.0f);

  // 去程击中敌人1结算伤害
  auto enemy1 = MakeEnemy(registry, 50.0f, 0.0f);
  DamageRequest req1;
  req1.attacker = player;
  req1.defender = enemy1;
  req1.skill_id = kSkillId;
  req1.additional_tags = Tag::Projectile | Tag::Hit;
  req1.source_entity = projEnt;
  if (proj != nullptr && proj->payload_context.has_value()) {
    req1.payload_context = *proj->payload_context;
  }
  auto res1 = DamagePipeline::Execute(registry, req1);
  CHECK(res1.final_applied_damage > 0.0f);

  // 2. 模拟去程结束，进入折返阶段
  auto &mutBc = registry.get<BoomerangComponent>(projEnt);
  mutBc.returnTimer = 0.0f;
  BoomerangDeliverySystem::Update(registry, grid, 0.016f);

  CHECK(mutBc.phase == BoomerangPhase::Returning);

  // 3. 验证折返阶段 DamageSnapshotComponent 的 base_damage 精确衰减了 30%
  auto *returningSnap = registry.try_get<damage::DamageSnapshotComponent>(projEnt);
  REQUIRE(returningSnap != nullptr);
  CHECK(returningSnap->snapshot.base_damage[0] == doctest::Approx(outwardPhysicalDmg * 0.70f));

  // 4. 验证折返击中敌人2时，实际造成伤害精确衰减 30%（携带与生产环境一致的 payload_context）
  auto enemy2 = MakeEnemy(registry, 20.0f, 0.0f);
  DamageRequest req2;
  req2.attacker = player;
  req2.defender = enemy2;
  req2.skill_id = kSkillId;
  req2.additional_tags = Tag::Projectile | Tag::Hit;
  req2.source_entity = projEnt;
  if (proj != nullptr && proj->payload_context.has_value()) {
    req2.payload_context = *proj->payload_context;
  }
  auto res2 = DamagePipeline::Execute(registry, req2);
  CHECK(res2.final_applied_damage == doctest::Approx(res1.final_applied_damage * 0.70f));
}

TEST_CASE("[Unit] RendingWave - 232 & 233 GravityWell & AbyssEdge pull and stun on dissipate") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{230, 1}, {232, 1}, {233, 3}});

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto boomView = registry.view<BoomerangComponent>();
  REQUIRE(boomView.begin() != boomView.end());
  const auto &bc = boomView.get<BoomerangComponent>(*boomView.begin());

  // pull_radius = 120 * (1 + 0.20 * 3) = 192.0f
  CHECK(bc.pull_radius == doctest::Approx(192.0f));
  CHECK(bc.pull_strength == doctest::Approx(375.0f));
  CHECK(bc.apex_on_first_hit == true);
  CHECK(bc.stun_on_apex_end == true);
}

TEST_CASE("[Unit] RendingWave - 232 GravityWell triggers HoverApex on first enemy hit") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{230, 1}, {232, 1}});
  auto enemy = MakeEnemy(registry, 10.0f, 0.0f);

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto boomView = registry.view<BoomerangComponent, Projectile, Position, Velocity>();
  REQUIRE(boomView.begin() != boomView.end());
  auto projEnt = *boomView.begin();

  auto &bc = boomView.get<BoomerangComponent>(projEnt);
  auto &vel = boomView.get<Velocity>(projEnt);

  CHECK(bc.phase == BoomerangPhase::Outward);
  CHECK(bc.apex_on_first_hit == true);

  systems::SpatialHashGrid grid(256, 256, 32.0f);
  grid.rebuild(registry.view<const Position, const EnemyTag>(), registry);

  // 运行 ProjectileSystem::Update，投射物从 (0, 0) 向前飞行击中位于 (10, 0) 的敌人
  ProjectileSystem::Update(registry, grid, 0.05f);

  // 验证：首次碰撞后立即转入 HoverApex，速度归零，且实体未被直接销毁
  REQUIRE(registry.valid(projEnt));
  CHECK(bc.phase == BoomerangPhase::HoverApex);
  CHECK(vel.vx == 0.0f);
  CHECK(vel.vy == 0.0f);
}

TEST_CASE("[Unit] RendingWave - 234 TimeLock creates hovering storm and adds 5s cooldown") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{234, 1}});

  // 验证烘焙出技能冷却时间增加 5.0s
  BakedSkillProfile profile{};
  SkillSpecializationBaker::Bake(registry, player, kSkillId,
                                &registry.get<ActiveSkillsComponent>(player).specialized_slots[0],
                                profile, nullptr);
  CHECK(profile.effective_cooldown == doctest::Approx(5.0f));

  CastRendingWave(registry, player, {200.0f, 0.0f});

  // Must not have BoomerangComponent
  auto boomView = registry.view<BoomerangComponent>();
  CHECK(boomView.empty());

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  const auto &proj = projView.get<Projectile>(*projView.begin());

  CHECK(proj.pierce == false);
  CHECK(proj.on_death == Projectile::OnDeathBehavior::Hover);
  CHECK(proj.hover_duration == doctest::Approx(2.0f));
  CHECK(proj.hover_pull_radius == doctest::Approx(120.0f));
  CHECK(proj.hover_pull_strength == doctest::Approx(375.0f));

  auto projEnt = *projView.begin();
  // 模拟生命周期耗尽转化为悬停危区风暴
  Projectile copyProj = proj;
  ProjectileSystem::ConvertToHoveringHazard(registry, projEnt, copyProj);

  // 必须具备 Radius 组件以供 HazardSystem 查询
  REQUIRE(registry.any_of<Radius>(projEnt));
  CHECK(registry.get<Radius>(projEnt).value == doctest::Approx(copyProj.radius * 1.5f));
  REQUIRE(registry.any_of<HazardComponent>(projEnt));
  const auto &hazard = registry.get<HazardComponent>(projEnt);
  CHECK(hazard.pullRadius == doctest::Approx(120.0f));
  CHECK(hazard.pullStrength == doctest::Approx(375.0f));

  // 推进 2.1s 超过 2.0s 持续时间，确保实体被清理销毁，不存在残留泄漏
  systems::SpatialHashGrid grid(256, 256, 32.0f);
  grid.rebuild(registry.view<const Position, const EnemyTag>(), registry);
  HazardSystem::Update(registry, 2.1f, grid);
  CHECK_FALSE(registry.valid(projEnt));
}

TEST_CASE("[Unit] RendingWave - 234 TimeLock converts to Hazard on first enemy collision") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{234, 1}});
  auto enemy = MakeEnemy(registry, 10.0f, 0.0f);

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  auto projEnt = *projView.begin();

  systems::SpatialHashGrid grid(256, 256, 32.0f);
  grid.rebuild(registry.view<const Position, const EnemyTag>(), registry);

  // 运行一次更新，投射物向前飞行命中位于 (10, 0) 的敌人
  ProjectileSystem::Update(registry, grid, 0.05f);

  // 验证：碰撞后立即转化为 HazardComponent，不再拥有 Projectile 组件，且未被销毁
  REQUIRE(registry.valid(projEnt));
  CHECK_FALSE(registry.any_of<Projectile>(projEnt));
  REQUIRE(registry.any_of<HazardComponent>(projEnt));
  const auto &hazard = registry.get<HazardComponent>(projEnt);
  CHECK(hazard.pullRadius == doctest::Approx(120.0f));
  CHECK(hazard.pullStrength == doctest::Approx(375.0f));
}

TEST_CASE("[Unit] RendingWave - 234 TimeLock Hazard exerts continuous pull on enemies") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{234, 1}});
  auto enemy = MakeEnemy(registry, 50.0f, 0.0f);
  registry.emplace<Velocity>(enemy, 0.0f, 0.0f);

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  auto projEnt = *projView.begin();
  Projectile copyProj = projView.get<Projectile>(projEnt);

  // 转化为危区
  ProjectileSystem::ConvertToHoveringHazard(registry, projEnt, copyProj);

  // 危区位于 (0, 0)，敌人位于 (50, 0)
  systems::SpatialHashGrid grid(256, 256, 32.0f);
  grid.rebuild(registry.view<const Position, const EnemyTag>(), registry);

  HazardSystem::Update(registry, 0.1f, grid);

  // 敌人的 velocity 应该被向负 X 方向拉拽（向 (0, 0)）
  const auto &evel = registry.get<Velocity>(enemy);
  CHECK(evel.vx < 0.0f);
}

TEST_CASE("[Unit] RendingWave - 234 TimeLock + 211 Fracture Synergy spawns black hole and split child projectiles") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  // 同时激活 211 (碎裂之刃) 与 234 (时空停滞)
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{211, 1}, {234, 1}});
  auto enemy = MakeEnemy(registry, 10.0f, 0.0f);

  CastRendingWave(registry, player, {200.0f, 0.0f});

  // 主剑气必须具有 HoverAndSplit 行为，且不折返
  auto boomView = registry.view<BoomerangComponent>();
  CHECK(boomView.empty());

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  auto projEnt = *projView.begin();
  const auto &mainProj = projView.get<Projectile>(projEnt);
  CHECK(mainProj.on_death == Projectile::OnDeathBehavior::HoverAndSplit);
  CHECK(mainProj.split_count == 3);
  CHECK(mainProj.hover_pull_strength == doctest::Approx(375.0f));

  systems::SpatialHashGrid grid(256, 256, 32.0f);
  grid.rebuild(registry.view<const Position, const EnemyTag>(), registry);

  // 模拟向前飞行命中敌人
  ProjectileSystem::Update(registry, grid, 0.05f);

  // 1. 验证主实体：在碰撞位置立即转化为黑洞危区，不再是 Projectile，且未被销毁
  REQUIRE(registry.valid(projEnt));
  CHECK_FALSE(registry.any_of<Projectile>(projEnt));
  REQUIRE(registry.any_of<HazardComponent>(projEnt));
  const auto &hazard = registry.get<HazardComponent>(projEnt);
  CHECK(hazard.pullRadius == doctest::Approx(120.0f));
  CHECK(hazard.pullStrength == doctest::Approx(375.0f));

  // 2. 验证生成了 3 道追踪子剑气
  int childCount = 0;
  for (auto childEnt : registry.view<Projectile>()) {
    if (childEnt == projEnt) continue;
    childCount++;
    const auto &childProj = registry.get<Projectile>(childEnt);
    // 子剑气绝不再触发黑洞与分裂
    CHECK(childProj.on_death == Projectile::OnDeathBehavior::None);
    CHECK(childProj.hover_pull_radius == 0.0f);
    CHECK(childProj.hover_duration == 0.0f);
    // 子剑气具备追踪属性
    CHECK(registry.any_of<HomingTag>(childEnt));
  }
  CHECK(childCount == 3);
}

// ============================================================================
// Branch C Tests: QiBrand, IntentBurst, Obliteration, Echo, Recovery (250 - 255)
// ============================================================================

TEST_CASE("[Unit] RendingWave - 250 QiBrand applies debuff on hit") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{250, 4}}); // 100% chance
  auto enemy = MakeEnemy(registry, 50.0f, 0.0f);

  auto hitFunc = SkillBehaviorRegistry::GetHit(kSkillId);
  REQUIRE(hitFunc != nullptr);
  hitFunc(registry, player, enemy, Tag::Physical, false);

  auto *vicEffects = registry.try_get<ActiveEffectsComponent>(enemy);
  REQUIRE(vicEffects != nullptr);
  // 热路径契约：烙印按数值类别查找 (GetByKind)，kind 与 id 同步写入
  const auto *brand = vicEffects->GetByKind(BuffKind::QiBrand);
  REQUIRE(brand != nullptr);
  CHECK(brand->kind == BuffKind::QiBrand);
  CHECK(brand->type == BuffType::DefenseDown);
  CHECK(brand->stacks == 1);
}

TEST_CASE("[Unit] RendingWave - 251 IntentBurst consumes intent when >= 5") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{251, 1}});
  auto &intent = registry.emplace<SwordIntentComponent>(player);
  intent.stacks = 6;
  intent.max_stacks = 10;

  CastRendingWave(registry, player, {200.0f, 0.0f});

  // Intent consumed to 0
  CHECK(intent.stacks == 0);

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  const auto &proj = projView.get<Projectile>(*projView.begin());
  // Base radius 35.0 * (1 + 0.08 * 6) = 35.0 * 1.48 = 51.8f
  CHECK(proj.radius == doctest::Approx(51.8f));
}

TEST_CASE("[Unit] RendingWave - 251 IntentBurst does NOT consume intent when < 5") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{251, 1}});
  auto &intent = registry.emplace<SwordIntentComponent>(player);
  intent.stacks = 4;
  intent.max_stacks = 10;

  CastRendingWave(registry, player, {200.0f, 0.0f});

  // Intent preserved
  CHECK(intent.stacks == 4);
}

TEST_CASE("[Unit] RendingWave - 253 ObliterationWave triggers at 10 intent") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{251, 1}, {253, 1}});
  auto &intent = registry.emplace<SwordIntentComponent>(player);
  intent.stacks = 10;

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  const auto &proj = projView.get<Projectile>(*projView.begin());

  // More damage 1.8x (全局乘区默认 1.0 不改变数值)；253 湮灭波以显式布尔
  // ignore_resist 标志替代旧 armor_pen+=500 哨兵值
  CHECK(proj.payload_context->more_damage == doctest::Approx(1.80f));
  CHECK(proj.ignore_resist);
}

TEST_CASE("[Unit] RendingWave - 254 EchoedSlash triggers backward wave") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{251, 1}, {254, 1}});
  auto &intent = registry.emplace<SwordIntentComponent>(player);
  intent.stacks = 5;

  CastRendingWave(registry, player, {200.0f, 0.0f});

  int count = 0;
  bool foundBackward = false;
  for (auto ent : registry.view<Projectile, Velocity>()) {
    const auto &vel = registry.get<Velocity>(ent);
    if (vel.vx < 0.0f) {
      foundBackward = true;
    }
    count++;
  }
  // 1 forward wave + 1 backward echoed slash
  CHECK(count == 2);
  CHECK(foundBackward);
}

TEST_CASE("[Unit] RendingWave - 255 IntentRecovery only applies to intent-consumed casts") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{251, 1}, {254, 1}, {255, 3}});
  auto &intent = registry.emplace<SwordIntentComponent>(player);
  intent.stacks = 6;

  CastRendingWave(registry, player, {200.0f, 0.0f});

  // 消耗剑意施放：主波携带 IntentConsumedCastTag (255 roll 前提)，
  // 254 回响斩衍生波 (向后) 不带标记，命中不触发回剑意
  int taggedForward = 0;
  int untaggedBackward = 0;
  for (auto ent : registry.view<Projectile, Velocity>()) {
    const auto &vel = registry.get<Velocity>(ent);
    if (vel.vx < 0.0f) {
      CHECK_FALSE(registry.any_of<IntentConsumedCastTag>(ent));
      ++untaggedBackward;
    } else {
      CHECK(registry.any_of<IntentConsumedCastTag>(ent));
      ++taggedForward;
    }
  }
  CHECK(taggedForward == 1);
  CHECK(untaggedBackward == 1);

  // 普通施放 (剑意低于 251 门槛，未消耗)：主波同样不带标记
  entt::registry registry2;
  auto player2 = MakePlayer(registry2, 0.0f, 0.0f, {{251, 1}, {255, 3}});
  auto &intent2 = registry2.emplace<SwordIntentComponent>(player2);
  intent2.stacks = 4;

  CastRendingWave(registry2, player2, {200.0f, 0.0f});
  CHECK(intent2.stacks == 4);
  for (auto ent : registry2.view<Projectile>()) {
    CHECK_FALSE(registry2.any_of<IntentConsumedCastTag>(ent));
  }
}

// ============================================================================
// Branch D Tests: FrostForm, Shatter, LightningForm, Conduction (270 - 275)
// ============================================================================

TEST_CASE("[Unit] RendingWave - 270 FrostForm converts to Cold, chills and freezes full health") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{270, 1}});
  auto enemy = MakeEnemy(registry, 50.0f, 0.0f, 100.0f); // 100% full health

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  const auto &proj = projView.get<Projectile>(*projView.begin());
  CHECK(proj.payload_context->effective_tags == Tag::Cold);

  auto *mod = registry.try_get<SkillModifierComponent>(*projView.begin());
  REQUIRE(mod != nullptr);
  REQUIRE_FALSE(mod->damage_modifiers.empty());
  CHECK(mod->damage_modifiers.front().target_tag == Tag::Cold);

  // Trigger hit
  auto hitFunc = SkillBehaviorRegistry::GetHit(kSkillId);
  REQUIRE(hitFunc != nullptr);
  hitFunc(registry, player, enemy, Tag::Cold, false);

  auto *vicEffects = registry.try_get<ActiveEffectsComponent>(enemy);
  REQUIRE(vicEffects != nullptr);
  bool hasChill = false;
  bool hasFreeze = false;
  for (const auto &fx : vicEffects->effects) {
    if (fx.type == BuffType::SpeedDown || fx.id.find("Chill") != std::string::npos) hasChill = true;
    if (fx.type == BuffType::Freeze || fx.id.find("Freeze") != std::string::npos) hasFreeze = true;
  }
  CHECK(hasChill);
  CHECK(hasFreeze);
}

TEST_CASE("[Unit] RendingWave - 272 LightningForm doubles speed and converts to Lightning") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{272, 1}});

  CastRendingWave(registry, player, {200.0f, 0.0f});

  auto projView = registry.view<Projectile>();
  REQUIRE(projView.begin() != projView.end());
  const auto &proj = projView.get<Projectile>(*projView.begin());
  CHECK(proj.speed == doctest::Approx(600.0f)); // 300 * 2
  CHECK(proj.payload_context->effective_tags == Tag::Lightning);

  auto *mod = registry.try_get<SkillModifierComponent>(*projView.begin());
  REQUIRE(mod != nullptr);
  REQUIRE_FALSE(mod->damage_modifiers.empty());
  CHECK(mod->damage_modifiers.front().target_tag == Tag::Lightning);
}

TEST_CASE("[Unit] RendingWave - 274 ElementalAffinity bakes penetration") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{270, 1}, {274, 4}}); // max 4 points -> 20% pen

  BakedSkillProfile profile{};
  SkillSpecializationBaker::Bake(registry, player, kSkillId,
                                &registry.get<ActiveSkillsComponent>(player).specialized_slots[0],
                                profile, nullptr);

  CHECK(profile.delivery.armor_pen == doctest::Approx(20.0f));
  CHECK((profile.delivery.feature_flags & (1 << 22)) != 0);
}

TEST_CASE("[Unit] RendingWave - 274 ElementalAffinity applies penetration in DamageMitigationService") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{270, 1}, {274, 4}}); // 20% pen
  auto enemy = MakeEnemy(registry, 50.0f, 0.0f, 1000.0f);
  auto &defender_stats = registry.get<CombatStats>(enemy);
  defender_stats.resistances[static_cast<int>(DamageType::Cold)] = 0.50f; // 50% cold resist

  DamageRequest req;
  req.attacker = player;
  req.defender = enemy;
  req.skill_id = kSkillId;
  req.base_pool.Add(Tag::Cold, 100.0f);
  req.additional_tags = Tag::Hit | Tag::Cold;
  req.is_simulation = true;

  auto res = DamagePipeline::Calculate(registry, req);
  // Base 100 dmg with Dexterity scaling (200 raw). Without pen: 50% resist -> 100 dmg. With 20% pen: 30% resist -> 140 dmg.
  CHECK(res.total_damage == doctest::Approx(140.0f));
}

// 235 御剑引力回归：护甲击碎与流云刺 152 (FlowingThrust) 共用运行时 id
// "ArmorShred"，语义为 DefenseDown + 每层 -10 护甲 Flat；RendingWave 侧额外把
// 投掷层数写入 .stacks 用于展示。
TEST_CASE("[Unit] RendingWave - 235 ArmorShred shares id and DefenseDown semantics") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{235, 2}}); // 100% 触发，1 层
  registry.emplace<PhaseTag>(player);                          // 御剑步状态
  auto enemy = MakeEnemy(registry, 50.0f, 0.0f);

  auto hitFunc = SkillBehaviorRegistry::GetHit(kSkillId);
  REQUIRE(hitFunc != nullptr);
  hitFunc(registry, player, enemy, Tag::Physical, false);

  auto *fx = registry.try_get<ActiveEffectsComponent>(enemy);
  REQUIRE(fx != nullptr);
  const auto *shred = fx->Get("ArmorShred");
  REQUIRE(shred != nullptr);
  CHECK(shred->type == BuffType::DefenseDown);
  CHECK(shred->stacks == 1);
  REQUIRE(!shred->modifiers.empty());
  CHECK(shred->modifiers[0].type == StatType::Armor);
  CHECK(shred->modifiers[0].value == doctest::Approx(-10.0f));
}

// 235 御剑引力多层：4 点 = 200% 触发率 → 固定 2 层。modifier 承载 -10×层数
// 的完整降甲量，.stacks/.max_stacks 同步展示；再次命中仅刷新同强度，不叠层。
TEST_CASE("[Unit] RendingWave - 235 ArmorShred scales with stacks and refreshes") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = MakePlayer(registry, 0.0f, 0.0f, {{235, 4}}); // 200% → 固定 2 层
  registry.emplace<PhaseTag>(player);
  auto enemy = MakeEnemy(registry, 50.0f, 0.0f);

  auto hitFunc = SkillBehaviorRegistry::GetHit(kSkillId);
  REQUIRE(hitFunc != nullptr);
  hitFunc(registry, player, enemy, Tag::Physical, false);

  auto *fx = registry.try_get<ActiveEffectsComponent>(enemy);
  REQUIRE(fx != nullptr);
  const auto *shred = fx->Get("ArmorShred");
  REQUIRE(shred != nullptr);
  CHECK(shred->type == BuffType::DefenseDown);
  CHECK(shred->is_debuff);
  CHECK(shred->stacks == 2);
  CHECK(shred->max_stacks == 2);
  REQUIRE(!shred->modifiers.empty());
  CHECK(shred->modifiers[0].type == StatType::Armor);
  CHECK(shred->modifiers[0].value == doctest::Approx(-20.0f));

  // 再次命中：AddOrRefresh 刷新同一条护甲击碎，不产生重复效果、不叠加层数。
  hitFunc(registry, player, enemy, Tag::Physical, false);

  int shredCount = 0;
  for (const auto &effect : fx->effects) {
    if (effect.id == "ArmorShred") {
      ++shredCount;
    }
  }
  CHECK(shredCount == 1);
  const auto *refreshed = fx->Get("ArmorShred");
  REQUIRE(refreshed != nullptr);
  CHECK(refreshed->stacks == 2);
  CHECK(refreshed->modifiers[0].value == doctest::Approx(-20.0f));
}

// ============================================================================
// Legendary Affix 1112: RendingStorm (3056) total damage conservation
// ============================================================================

// 1112 裂空风暴以 360° 环向释放，波数不足时补足 8 波。旧实现每波仍取满
// 0.75 倍率，总伤害约 8×0.75 ≈ 6 倍。修复后单发按 原始波数/补足后波数 摊薄：
// waveDamageScale = damage_scale × originalCount / totalCount。
TEST_CASE("[Unit] RendingWave - 1112 RendingStorm conserves total damage across 8 padded waves") {
  TestSetupScope scope;
  LoadSkillData();

  // 基线：无风暴为单发前向波，总倍率即单波倍率。
  entt::registry baseline;
  const auto baselinePlayer = MakePlayer(baseline, 0.0f, 0.0f, {});
  CastRendingWave(baseline, baselinePlayer, {200.0f, 0.0f});
  int baselineWaves = 0;
  const float baselineTotal =
      SumWaveDamageScale(baseline, baselinePlayer, &baselineWaves);
  CHECK(baselineWaves == 1);
  REQUIRE(baselineTotal > 0.0f);

  // 风暴：补足到 8 波，单发 = 0.75 × 1/8。
  entt::registry storm;
  const auto stormPlayer = MakePlayer(storm, 0.0f, 0.0f, {});
  ApplyRendingStorm(storm, stormPlayer);
  CastRendingWave(storm, stormPlayer, {200.0f, 0.0f});
  int stormWaves = 0;
  const float stormTotal =
      SumWaveDamageScale(storm, stormPlayer, &stormWaves);
  CHECK(stormWaves == 8);

  auto stormView = storm.view<Projectile, Velocity>();
  for (const entt::entity entity : stormView) {
    const auto &proj = stormView.get<Projectile>(entity);
    if (proj.owner != stormPlayer) {
      continue;
    }
    REQUIRE(proj.payload_context.has_value());
    CHECK(proj.payload_context->more_damage ==
          doctest::Approx(baselineTotal * 0.75f / 8.0f).epsilon(1e-5));
  }

  // 总倍率守恒：0.75 × 原始单波；明确否定旧的 8 × 0.75 ≈ 6 倍超模。
  CHECK(stormTotal == doctest::Approx(baselineTotal * 0.75f).epsilon(1e-5));
  CHECK(stormTotal < baselineTotal);

  // 360° 覆盖不应因摊薄改动：仍存在向后飞行的波刃。
  bool hasBackward = false;
  for (const entt::entity entity : stormView) {
    if (stormView.get<Projectile>(entity).owner != stormPlayer) {
      continue;
    }
    if (stormView.get<Velocity>(entity).vx < 0.0f) {
      hasBackward = true;
    }
  }
  CHECK(hasBackward);
}

// 210 多重剑气已发射 4 波时，风暴补足到 8 波后单发 = 0.75 × 4/8 = 0.375，
// 总倍率 = 0.75 × 4 波基线，验证摊薄使用原始波数而非硬编码 1。
TEST_CASE("[Unit] RendingWave - 1112 RendingStorm uses original wave count when padding") {
  TestSetupScope scope;
  LoadSkillData();

  const std::unordered_map<uint32_t, int> nodes = {{210, 3}}; // 4 发波刃

  entt::registry baseline;
  const auto baselinePlayer = MakePlayer(baseline, 0.0f, 0.0f, nodes);
  CastRendingWave(baseline, baselinePlayer, {200.0f, 0.0f});
  int baselineWaves = 0;
  const float baselineTotal =
      SumWaveDamageScale(baseline, baselinePlayer, &baselineWaves);
  CHECK(baselineWaves == 4);
  REQUIRE(baselineTotal > 0.0f);
  const float baselinePerWave = baselineTotal / 4.0f;

  entt::registry storm;
  const auto stormPlayer = MakePlayer(storm, 0.0f, 0.0f, nodes);
  ApplyRendingStorm(storm, stormPlayer);
  CastRendingWave(storm, stormPlayer, {200.0f, 0.0f});
  int stormWaves = 0;
  const float stormTotal =
      SumWaveDamageScale(storm, stormPlayer, &stormWaves);
  CHECK(stormWaves == 8);

  // 单发 = 每波基线 × 0.75 × 4 / 8。
  auto stormView = storm.view<Projectile, Velocity>();
  for (const entt::entity entity : stormView) {
    const auto &proj = stormView.get<Projectile>(entity);
    if (proj.owner != stormPlayer) {
      continue;
    }
    REQUIRE(proj.payload_context.has_value());
    CHECK(proj.payload_context->more_damage ==
          doctest::Approx(baselinePerWave * 0.75f * 4.0f / 8.0f).epsilon(1e-5));
  }

  // 总倍率守恒：0.75 × 未补足 4 波的总倍率。
  CHECK(stormTotal == doctest::Approx(baselineTotal * 0.75f).epsilon(1e-5));
}

TEST_CASE("[Integration] RendingWave - TryCast succeeds with current_charges == 0 (zero-charge zero-CD skill)") {
  TestSetupScope scope;
  LoadSkillData();

  entt::registry registry;
  auto player = registry.create();
  registry.emplace<Position>(player, 0.0f, 0.0f);
  auto &stats = registry.emplace<CombatStats>(player);
  stats.max_health = 100.0f;
  stats.health = 100.0f;
  stats.max_mana = 100.0f;
  stats.mana = 100.0f;
  stats.min_weapon_damage = 50.0f;
  stats.max_weapon_damage = 50.0f;
  MakeDeterministic(stats);
  registry.emplace<HealthComponent>(player, 100.0f, 100.0f);

  auto &active = registry.emplace<ActiveSkillsComponent>(player);
  active.slots[0].id = kSkillId;
  const auto *skillData = SkillRegistry::Get().GetSkill(kSkillId);
  REQUIRE(skillData != nullptr);
  // 模拟真实游戏启动初始化：从 skills.json 赋值 max_charges (0)
  active.slots[0].current_charges = skillData->max_charges;
  CHECK(active.slots[0].current_charges == 0);

  systems::SpatialHashGrid grid(100, 100, 64.0f);

  // 1. 验证基础裂空斩 (未点天赋，0充能) 可以成功施放
  bool castSuccess = SkillSystem::TryCast(registry, player, 0, {100.0f, 0.0f});
  CHECK(castSuccess);
  CHECK(registry.any_of<SkillExecution>(player));
  CHECK(stats.mana < 100.0f); // 成功扣蓝
  CHECK(active.slots[0].current_charges == 0); // 不会被扣到负数

  // 驱动 SkillExecution 到施法完成
  SkillSystem::Update(registry, grid, 0.11f); // Preparing -> Casting
  SkillSystem::Update(registry, grid, 0.06f); // Casting -> Settle
  SkillSystem::Update(registry, grid, 0.11f); // Settle -> Complete
  CHECK_FALSE(registry.any_of<SkillExecution>(player));

  // 场景中生成了普通裂空斩投射物
  int projCount = 0;
  for (auto ent : registry.view<Projectile>()) {
    projCount++;
  }
  CHECK(projCount >= 1);

  // 2. 验证点亮 214 星环护体后，在 0 充能下亦能成功施法并生成环绕护体飞剑
  registry.clear<Projectile>();
  active.specialized_slots[0].skill_id = kSkillId;
  active.specialized_slots[0].allocated_points = {{200, 4}, {214, 1}};
  registry.emplace_or_replace<StatsDirty>(player);
  StatsSystem::update(registry); // 触发烘焙

  bool orbitCastSuccess = SkillSystem::TryCast(registry, player, 0, {100.0f, 0.0f});
  CHECK(orbitCastSuccess);
  SkillSystem::Update(registry, grid, 0.11f);
  SkillSystem::Update(registry, grid, 0.06f);
  SkillSystem::Update(registry, grid, 0.11f);

  int sentinelCount = 0;
  for (auto ent : registry.view<OrbitingSentinelComponent, Projectile>()) {
    sentinelCount++;
    const auto &proj = registry.get<Projectile>(ent);
    CHECK(proj.visualType == 3); // 新月剑弧形态
    CHECK(proj.lifeTime > 0.0f);
  }
  CHECK(sentinelCount >= 1);
}

} // namespace NoMoreDay
