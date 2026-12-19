#include "TestCommon.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/MobilityDeliverySystem.hpp"
#include "game/systems/skill/BoomerangDeliverySystem.hpp"
#include "game/systems/skill/OrbitingSentinelDeliverySystem.hpp"
#include "game/systems/skill/AreaFieldDeliverySystem.hpp"
#include "game/systems/skill/BeamChannelDeliverySystem.hpp"
#include "game/systems/skill/ProjectileSystem.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/DataDrivenSkillExecutor.hpp"
#include "engine/render/GPUSkillEffectSystem.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"

namespace NoMoreDay {

TEST_CASE("[Integration] DeliveryArchetypes - Mobility Pipeline and PhantasmClone") {
  TestSetupScope scope;
  entt::registry registry;

  const auto player = registry.create();
  registry.emplace<Position>(player, 100.0f, 100.0f);
  registry.emplace<Velocity>(player, 0.0f, 0.0f);

  auto &mob = registry.emplace<MobilityComponent>(player);
  mob.target_entity = player;
  mob.direction = {1.0f, 0.0f};
  mob.speed = 400.0f;
  mob.duration = 0.2f;
  mob.timer = 0.0f;
  mob.spawn_clone_node = 130;
  mob.skill_id = 1u; // 流云刺（FlowingThrust）对应的冲刺技能
  constexpr uint64_t kMobilityContractCastId = 0xC4A1'0002ull;
  mob.cast_id = kMobilityContractCastId;

  // Step 1: Advance halfway
  MobilityDeliverySystem::Update(registry, 0.1f);
  const auto &pos = registry.get<Position>(player);
  CHECK(pos.x > 130.0f);
  CHECK(registry.all_of<MobilityComponent>(player));

  // 契约：冲刺起手提交的视觉事件必须携带真实位移半径与持续时长。
  bool foundDashVfx = false;
  for (const auto &vfx :
       systems::GPUSkillEffectSystem::Get().GetStagedSkillEventsForTesting()) {
    if (vfx.castId != kMobilityContractCastId) {
      continue;
    }
    foundDashVfx = true;
    CHECK(vfx.skillId == 1u);
    CHECK(vfx.radius == doctest::Approx(mob.speed * mob.duration));
    CHECK(vfx.duration == doctest::Approx(mob.duration));
    CHECK(vfx.duration > 0.0f);
  }
  CHECK(foundDashVfx);

  // 后续步骤覆盖的是无技能残影流程：恢复原始 skill_id，避免残影按技能 1 释放。
  mob.skill_id = 0u;

  // Step 2: Complete dash, verify clone spawned and MobilityComponent removed
  MobilityDeliverySystem::Update(registry, 0.15f);
  CHECK_FALSE(registry.all_of<MobilityComponent>(player));

  // Verify PhantasmClone entity was created
  auto clone_view = registry.view<PhantasmCloneComponent>();
  CHECK(clone_view.begin() != clone_view.end());

  entt::entity clone_ent = clone_view.front();
  auto &clone = clone_view.get<PhantasmCloneComponent>(clone_ent);
  CHECK(clone.creator == player);
  CHECK_FALSE(clone.has_cast);

  // Step 3: Advance past delay_before_cast
  MobilityDeliverySystem::Update(registry, 0.25f);
  CHECK(clone.has_cast);

  // Step 4: Advance past lifetime, verify clone is destroyed
  MobilityDeliverySystem::Update(registry, 2.0f);
  CHECK_FALSE(registry.valid(clone_ent));
}

TEST_CASE("[Integration] DeliveryArchetypes - Boomerang State Machine") {
  TestSetupScope scope;
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto owner = registry.create();
  registry.emplace<Position>(owner, 0.0f, 0.0f);
  auto &active = registry.emplace<ActiveSkillsComponent>(owner);
  active.slots[0] = SkillSlot{.id = 8, .cooldown = 2.0f, .current_charges = 0};

  const auto proj = registry.create();
  registry.emplace<Position>(proj, 50.0f, 0.0f);
  registry.emplace<Velocity>(proj, 500.0f, 0.0f);

  auto &bc = registry.emplace<BoomerangComponent>(proj);
  bc.owner = owner;
  bc.skill_id = 8;
  bc.phase = BoomerangPhase::Outward;
  bc.max_distance = 40.0f;
  bc.hover_duration = 0.2f;
  bc.catch_by_owner = true;

  // Step 1: Reaches apex（技能8 以 max_distance 判定折返）
  BoomerangDeliverySystem::Update(registry, grid, 0.15f);
  CHECK(bc.phase == BoomerangPhase::HoverApex);

  // Step 2: Finishes hover, transitions to Returning
  BoomerangDeliverySystem::Update(registry, grid, 0.25f);
  CHECK(bc.phase == BoomerangPhase::Returning);

  // Step 3: Close enough to owner, caught and destroyed
  registry.get<Position>(proj).x = 10.0f; // within catch threshold (32px)
  BoomerangDeliverySystem::Update(registry, grid, 0.01f);
  CHECK_FALSE(registry.valid(proj)); // destroyed on catch
}

TEST_CASE("[Integration] DeliveryArchetypes - Orbiting Sentinel Rotation") {
  TestSetupScope scope;
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto anchor = registry.create();
  registry.emplace<Position>(anchor, 100.0f, 100.0f);

  const auto sentinel = registry.create();
  registry.emplace<Position>(sentinel, 160.0f, 100.0f);

  auto &sc = registry.emplace<OrbitingSentinelComponent>(sentinel);
  sc.anchor_entity = anchor;
  sc.orbit_radius = 60.0f;
  sc.angular_velocity = 180.0f; // 180 deg/sec
  sc.current_angle = 0.0f;

  // Step: update 0.5s -> 90 degrees
  OrbitingSentinelDeliverySystem::Update(registry, grid, 0.5f);
  CHECK(sc.current_angle == doctest::Approx(90.0f));

  const auto &pos = registry.get<Position>(sentinel);
  CHECK(pos.x == doctest::Approx(100.0f).epsilon(1.0f));
  CHECK(pos.y == doctest::Approx(160.0f).epsilon(1.0f));
}

TEST_CASE("[Integration] DeliveryArchetypes - BeamChannel Barrage Emitter") {
  TestSetupScope scope;
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto caster = registry.create();
  registry.emplace<Position>(caster, 0.0f, 0.0f);

  auto &beam = registry.emplace<BeamChannelComponent>(caster);
  beam.mode = BeamChannelMode::BarrageEmitter;
  beam.target_pos = {200.0f, 0.0f};
  beam.tick_interval = 0.1f;
  beam.tick_timer = 0.0f;
  beam.max_channel_time = 1.0f;
  beam.skill_id = 5u;
  constexpr uint64_t kBeamContractCastId = 0xC4A1'0003ull;
  beam.cast_id = kBeamContractCastId;

  BeamChannelDeliverySystem::Update(registry, grid, 0.05f);

  // Should have spawned barrage projectiles
  auto proj_view = registry.view<Projectile>();
  CHECK(proj_view.begin() != proj_view.end());

  // 契约：齐射视觉事件半径取本波弹体碰撞半径，持续时间取弹体真实存活时长。
  bool foundBarrageVfx = false;
  for (const auto &vfx :
       systems::GPUSkillEffectSystem::Get().GetStagedSkillEventsForTesting()) {
    if (vfx.castId != kBeamContractCastId) {
      continue;
    }
    foundBarrageVfx = true;
    CHECK(vfx.skillId == 5u);
    CHECK(vfx.radius > 0.0f);
    CHECK(vfx.duration > 0.0f);
  }
  CHECK(foundBarrageVfx);
}

TEST_CASE("[Integration] DeliveryArchetypes - DirectStrike Hitbox and CompactEntitySet") {
  TestSetupScope scope;
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);
  registry.emplace<CombatStats>(player);

  const auto enemy = registry.create();
  registry.emplace<EnemyTag>(enemy);
  registry.emplace<Position>(enemy, 30.0f, 0.0f);
  auto &enemyStats = registry.emplace<CombatStats>(enemy);
  enemyStats.health = 100.0f;
  enemyStats.max_health = 100.0f;

  const auto strikeEnt = registry.create();
  registry.emplace<Position>(strikeEnt, 0.0f, 0.0f);
  auto &ds = registry.emplace<DirectStrikeComponent>(strikeEnt);
  ds.owner = player;
  ds.skill_id = 1;
  ds.radius = 50.0f;
  ds.lifetime = 0.2f;

  ProjectileSystem::Update(registry, grid, 0.05f);

  // Verify enemy was hit and recorded in hit_entities
  CHECK(ds.hit_entities.contains(enemy));
  CHECK(ds.hit_entities.size() == 1);
}

TEST_CASE("[Integration] DeliveryArchetypes - SkyfallImpact Spawns AreaField") {
  TestSetupScope scope;
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);

  const auto skyfallEnt = registry.create();
  registry.emplace<Position>(skyfallEnt, 100.0f, 100.0f);
  auto &skyfall = registry.emplace<SkyfallImpactComponent>(skyfallEnt);
  skyfall.owner = player;
  // 使用正式衍生技能：2001 天降、2002 燃烧地表，验证落地后派生独立区域场实体。
  skyfall.skill_id = 2001u;
  skyfall.delay_before_impact = 0.1f;
  skyfall.impact_radius = 80.0f;
  skyfall.leave_field_skill_id = 2002u;

  // 延迟未到：天降实体保留，不产生派生施法。
  AreaFieldDeliverySystem::Update(registry, grid, 0.05f);
  CHECK(registry.all_of<SkyfallImpactComponent>(skyfallEnt));
  CHECK_FALSE(registry.all_of<AreaFieldComponent>(skyfallEnt));
  CHECK(registry.view<SkillExecution>().size() == 0u);

  // 延迟到达：天降实体销毁并派发 2002 派生施法，不再原地 morph。
  AreaFieldDeliverySystem::Update(registry, grid, 0.1f);
  CHECK_FALSE(registry.valid(skyfallEnt));
  auto exec_view = registry.view<SkillExecution>();
  REQUIRE(exec_view.size() == 1u);
  const entt::entity exec_entity = *exec_view.begin();
  SkillExecution exec = registry.get<SkillExecution>(exec_entity);
  CHECK(exec.skill_id == 2002u);
  CHECK(exec.trigger_depth == 1);
  CHECK(registry.view<AreaFieldComponent>().size() == 0u);

  // 执行派生的 2002 后生成独立 GroundField 实体并透传技能与半径。
  REQUIRE(DataDrivenSkillExecutor::Execute(registry, exec));
  auto field_view = registry.view<AreaFieldComponent>();
  REQUIRE(field_view.size() == 1u);
  const entt::entity field_entity = *field_view.begin();
  CHECK(field_entity != skyfallEnt);
  const auto &field = registry.get<AreaFieldComponent>(field_entity);
  CHECK(field.source_skill_id == 2002u);
  CHECK(field.radius == doctest::Approx(120.0f));
}

TEST_CASE("[Integration] DeliveryArchetypes - StickyDetonation Lifecycle") {
  TestSetupScope scope;
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  // StickyDetonation explosion
  const auto attacker = registry.create();
  registry.emplace<PlayerTag>(attacker);
  registry.emplace<Position>(attacker, 0.0f, 0.0f);

  const auto markedEnemy = registry.create();
  registry.emplace<EnemyTag>(markedEnemy);
  registry.emplace<Position>(markedEnemy, 10.0f, 0.0f);
  registry.emplace<CombatStats>(markedEnemy);
  auto &sd = registry.emplace<StickyDetonationComponent>(markedEnemy);
  sd.attacker = attacker;
  sd.source_skill_id = 2;
  sd.timer = 0.1f;
  sd.explode_radius = 50.0f;

  ProjectileSystem::Update(registry, grid, 0.15f);
  CHECK_FALSE(registry.all_of<StickyDetonationComponent>(markedEnemy));
}

} // namespace NoMoreDay
