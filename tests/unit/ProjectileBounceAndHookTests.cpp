#include "TestCommon.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Common.hpp"
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/SkillDefs.hpp"
#include "game/foundation/components/Stats.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/ProjectileSystem.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/world/MapSystem.hpp"

namespace NoMoreDay {

namespace {

constexpr float kEnemyStartHealth = 1000.0f;
constexpr uint32_t kTestOnHitSkillId = 9911;
constexpr uint32_t kTestOnArriveSkillId = 9912;

struct TestBlockingMap : public MapSystem {
  bool isWalkable(int x, int y) const override {
    if (x < 0 || y < 0 || x >= 16 || y >= 16)
      return false;
    // 10 号瓦片及右侧为墙，左侧保持可走。
    return x < 10;
  }
};

void InstallDefaultDamageHooks() {
  DamageResolutionHooks hooks;
  hooks.execute = [](entt::registry &reg, const DamageRequest &req,
                     entt::entity target) {
    return DamagePipeline::Execute(reg, req, target, false);
  };
  hooks.calculateBatch = [](entt::registry &reg, const DamageRequest &req) {
    return DamagePipeline::CalculateBatchResults(reg, req);
  };
  RegisterDamageResolutionHooks(hooks);
}

void RegisterTestSkill(uint32_t skill_id) {
  SkillData data{};
  data.id = skill_id;
  data.name_key = "test_skill";
  data.desc_key = "test_skill";
  SkillRegistry::Get().RegisterSkill(data);
}

entt::entity MakePlayer(entt::registry &registry, float x, float y) {
  const auto entity = registry.create();
  registry.emplace<PlayerTag>(entity);
  registry.emplace<Position>(entity, x, y);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.health = kEnemyStartHealth;
  stats.max_health = kEnemyStartHealth;
  stats.min_weapon_damage = 10.0f;
  stats.max_weapon_damage = 10.0f;
  return entity;
}

entt::entity MakeEnemy(entt::registry &registry, float x, float y) {
  const auto entity = registry.create();
  registry.emplace<EnemyTag>(entity);
  registry.emplace<Position>(entity, x, y);
  auto &hp = registry.emplace<HealthComponent>(entity);
  hp.max = kEnemyStartHealth;
  hp.current = kEnemyStartHealth;
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.health = kEnemyStartHealth;
  stats.max_health = kEnemyStartHealth;
  stats.min_weapon_damage = 10.0f;
  stats.max_weapon_damage = 10.0f;
  return entity;
}

entt::entity MakeProjectile(entt::registry &registry, float x, float y,
                            float vx, float vy, entt::entity owner) {
  const auto entity = registry.create();
  registry.emplace<Position>(entity, x, y);
  registry.emplace<Velocity>(entity, vx, vy);
  auto &proj = registry.emplace<Projectile>(entity);
  proj.owner = owner;
  proj.speed = std::sqrt(vx * vx + vy * vy);
  proj.radius = 10.0f;
  proj.lifeTime = 5.0f;
  // 单元测试不经过渲染系统，手动标记已渲染以触发命中上限后的即时销毁路径。
  proj.hasRendered = true;
  return entity;
}

int CountSkillExecutions(entt::registry &registry, uint32_t skill_id,
                         uint8_t trigger_depth) {
  int count = 0;
  for (auto entity : registry.view<SkillExecution>()) {
    const auto &exec = registry.get<SkillExecution>(entity);
    if (exec.skill_id == skill_id && exec.trigger_depth == trigger_depth)
      ++count;
  }
  return count;
}

} // namespace

TEST_CASE("[Unit] Projectile - Wall Bounce Reflection, Decrement and Exhaustion") {
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);
  TestBlockingMap map;

  auto projEnt = MakeProjectile(registry, 107.0f, 25.0f, 1000.0f, 0.0f,
                                entt::null);
  auto &proj = registry.get<Projectile>(projEnt);
  proj.wall_bounce_remaining = 2;
  proj.lifeTime = 5.0f;

  // dt = 0.016 时上一帧位置为 91（9 号可走瓦片），当前 107 已进入 10 号墙瓦片。
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f, nullptr, &map);

  auto &pos = registry.get<Position>(projEnt);
  auto &vel = registry.get<Velocity>(projEnt);
  CHECK(vel.vx == doctest::Approx(-1000.0f));
  CHECK(vel.vy == doctest::Approx(0.0f));
  CHECK(proj.wall_bounce_remaining == 1);
  CHECK(pos.x == doctest::Approx(91.0f));
  CHECK(pos.y == doctest::Approx(25.0f));

  // 在可走位置更新一次以重置接触标记，然后再次撞墙消耗最后一次反弹。
  pos.x = 91.0f;
  vel.vx = 1000.0f;
  ProjectileSystem::Update(registry, grid, 0.016f, nullptr, &map);
  pos.x = 107.0f;
  vel.vx = 1000.0f;
  ProjectileSystem::Update(registry, grid, 0.016f, nullptr, &map);
  CHECK(proj.wall_bounce_remaining == 0);
  CHECK(vel.vx == doctest::Approx(-1000.0f));
  CHECK(pos.x == doctest::Approx(91.0f));

  // 次数耗尽后按原逻辑不再反射，也不因墙面改变运动状态。
  pos.x = 91.0f;
  vel.vx = 1000.0f;
  ProjectileSystem::Update(registry, grid, 0.016f, nullptr, &map);
  pos.x = 107.0f;
  vel.vx = 1000.0f;
  ProjectileSystem::Update(registry, grid, 0.016f, nullptr, &map);
  CHECK(proj.wall_bounce_remaining == 0);
  CHECK(vel.vx == doctest::Approx(1000.0f));
  CHECK(pos.x == doctest::Approx(107.0f));
}

TEST_CASE("[Unit] Projectile - Wall Bounce Boundary and No-Map Safety") {
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);
  TestBlockingMap map;

  // 越界到负坐标：从可走的 8 像素位置进入边界外，反射回地图内。
  auto boundaryProj = MakeProjectile(registry, -8.0f, 25.0f, -1000.0f, 0.0f,
                                     entt::null);
  registry.get<Projectile>(boundaryProj).wall_bounce_remaining = 1;
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f, nullptr, &map);
  auto &boundaryVel = registry.get<Velocity>(boundaryProj);
  CHECK(boundaryVel.vx == doctest::Approx(1000.0f));
  CHECK(registry.get<Projectile>(boundaryProj).wall_bounce_remaining == 0);
  CHECK(registry.get<Position>(boundaryProj).x == doctest::Approx(8.0f));

  // 无地图参数且无 SharedContext：位于“墙面”也不得崩溃或改变反弹状态。
  auto noMapProj = MakeProjectile(registry, 107.0f, 25.0f, 1000.0f, 0.0f,
                                  entt::null);
  registry.get<Projectile>(noMapProj).wall_bounce_remaining = 2;
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);
  CHECK(registry.get<Velocity>(noMapProj).vx == doctest::Approx(1000.0f));
  CHECK(registry.get<Projectile>(noMapProj).wall_bounce_remaining == 2);
}

TEST_CASE("[Unit] Projectile - Enemy Bounce Selects Nearest Legal Target") {
  TestSetupScope scope;
  InstallDefaultDamageHooks();
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = MakePlayer(registry, 0.0f, 0.0f);
  const auto firstEnemy = MakeEnemy(registry, 100.0f, 0.0f);
  // 以下近处实体均应被排除：友方、已死亡、已命中目标；它们置于碰撞半径外，
  // 仅参与弹射候选搜索，不干扰首次命中。
  const auto friendly = MakePlayer(registry, 120.0f, 5.0f);
  const auto deadEnemy = MakeEnemy(registry, 120.0f, 10.0f);
  registry.emplace<KilledTag>(deadEnemy);
  const auto alreadyHitEnemy = MakeEnemy(registry, 125.0f, 0.0f);
  const auto nearestEnemy = MakeEnemy(registry, 160.0f, 60.0f);
  const auto farEnemy = MakeEnemy(registry, 200.0f, 0.0f);
  (void)friendly;

  const auto projEnt =
      MakeProjectile(registry, 95.0f, 0.0f, 500.0f, 0.0f, player);
  auto &proj = registry.get<Projectile>(projEnt);
  proj.enemy_bounce_remaining = 2;
  bool limitReached = false;
  proj.TryRecordHit(alreadyHitEnemy, limitReached);

  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);

  CHECK(registry.valid(projEnt));
  CHECK(proj.enemy_bounce_remaining == 1);
  CHECK(proj.HasHit(firstEnemy));
  CHECK_FALSE(proj.HasHit(nearestEnemy));
  auto &vel = registry.get<Velocity>(projEnt);
  const auto &projPos = registry.get<Position>(projEnt);
  const auto &nearestPos = registry.get<Position>(nearestEnemy);
  const float dx = nearestPos.x - projPos.x;
  const float dy = nearestPos.y - projPos.y;
  const float len = std::sqrt(dx * dx + dy * dy);
  CHECK(vel.vx == doctest::Approx(dx / len * 500.0f));
  CHECK(vel.vy == doctest::Approx(dy / len * 500.0f));

  // 第二次命中最近敌人后再次弹射到剩余唯一合法目标，次数递减到 0。
  auto &pos = registry.get<Position>(projEnt);
  pos.x = nearestPos.x;
  pos.y = nearestPos.y;
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);
  CHECK(registry.valid(projEnt));
  CHECK(proj.enemy_bounce_remaining == 0);
  CHECK(proj.HasHit(nearestEnemy));
  const auto &farPos = registry.get<Position>(farEnemy);
  const float farDx = farPos.x - pos.x;
  const float farDy = farPos.y - pos.y;
  const float farLen = std::sqrt(farDx * farDx + farDy * farDy);
  CHECK(vel.vx == doctest::Approx(farDx / farLen * 500.0f));
  CHECK(vel.vy == doctest::Approx(farDy / farLen * 500.0f));

  // 次数耗尽后命中敌人按原非穿透规则结束并销毁投射物。
  pos.x = farPos.x;
  pos.y = farPos.y;
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);
  CHECK_FALSE(registry.valid(projEnt));
}

TEST_CASE("[Unit] Projectile - Enemy Bounce Without Target Ends Normally") {
  TestSetupScope scope;
  InstallDefaultDamageHooks();
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = MakePlayer(registry, 0.0f, 0.0f);
  const auto enemy = MakeEnemy(registry, 100.0f, 0.0f);
  const auto projEnt =
      MakeProjectile(registry, 95.0f, 0.0f, 500.0f, 0.0f, player);
  auto &proj = registry.get<Projectile>(projEnt);
  proj.enemy_bounce_remaining = 1;
  proj.pierce = false;

  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);

  CHECK(proj.HasHit(enemy));
  CHECK(proj.enemy_bounce_remaining == 1);
  CHECK_FALSE(registry.valid(projEnt));
}

TEST_CASE("[Unit] Projectile - Enemy Bounce Deterministic Tie Break") {
  TestSetupScope scope;
  InstallDefaultDamageHooks();
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = MakePlayer(registry, 0.0f, 0.0f);
  const auto firstEnemy = MakeEnemy(registry, 100.0f, 0.0f);
  const auto tieLowerId = MakeEnemy(registry, 200.0f, 50.0f);
  const auto tieHigherId = MakeEnemy(registry, 200.0f, -50.0f);
  CHECK(entt::to_integral(tieLowerId) < entt::to_integral(tieHigherId));

  const auto projEnt =
      MakeProjectile(registry, 95.0f, 0.0f, 500.0f, 0.0f, player);
  auto &proj = registry.get<Projectile>(projEnt);
  proj.enemy_bounce_remaining = 1;
  proj.pierce = true;
  proj.pierceCount = 5;

  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);

  CHECK(proj.HasHit(firstEnemy));
  auto &vel = registry.get<Velocity>(projEnt);
  // 两个候选等距时固定选择实体编号较小者。
  CHECK(vel.vy > 0.0f);
  CHECK(vel.vx > 0.0f);
}

TEST_CASE("[Unit] Projectile - On Hit Skill Hook Depth and Trigger") {
  TestSetupScope scope;
  InstallDefaultDamageHooks();
  RegisterTestSkill(kTestOnHitSkillId);
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = MakePlayer(registry, 0.0f, 0.0f);
  const auto enemy = MakeEnemy(registry, 100.0f, 0.0f);
  const auto projEnt =
      MakeProjectile(registry, 95.0f, 0.0f, 500.0f, 0.0f, player);
  auto &proj = registry.get<Projectile>(projEnt);
  proj.pierce = true;
  proj.pierceCount = 5;
  proj.on_hit_skill_id = kTestOnHitSkillId;
  proj.trigger_depth = 0;

  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);

  CHECK(CountSkillExecutions(registry, kTestOnHitSkillId, 1) == 1);
  for (auto entity : registry.view<SkillExecution>()) {
    const auto &exec = registry.get<SkillExecution>(entity);
    if (exec.skill_id == kTestOnHitSkillId) {
      CHECK(exec.owner == player);
      CHECK(exec.trigger_depth == 1);
      CHECK(exec.target_pos.x == doctest::Approx(100.0f));
      CHECK(exec.target_pos.y == doctest::Approx(0.0f));
    }
  }

  // 派生 depth 2 被统一深度门禁阻断。
  const auto enemy2 = MakeEnemy(registry, 300.0f, 0.0f);
  const auto proj2Ent =
      MakeProjectile(registry, 295.0f, 0.0f, 500.0f, 0.0f, player);
  auto &proj2 = registry.get<Projectile>(proj2Ent);
  proj2.pierce = true;
  proj2.pierceCount = 5;
  proj2.on_hit_skill_id = kTestOnHitSkillId;
  proj2.trigger_depth = 1;

  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);
  CHECK(registry.valid(enemy2));
  CHECK(CountSkillExecutions(registry, kTestOnHitSkillId, 2) == 0);

  // 父深度达到 2 时阻断 on_hit 派发，不得产生 depth 3 子施法。
  const auto enemy3 = MakeEnemy(registry, 500.0f, 0.0f);
  const auto proj3Ent =
      MakeProjectile(registry, 495.0f, 0.0f, 500.0f, 0.0f, player);
  auto &proj3 = registry.get<Projectile>(proj3Ent);
  proj3.pierce = true;
  proj3.pierceCount = 5;
  proj3.on_hit_skill_id = kTestOnHitSkillId;
  proj3.trigger_depth = 2;

  const int beforeCount = CountSkillExecutions(registry, kTestOnHitSkillId, 2);
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);
  CHECK(registry.valid(enemy3));
  CHECK(CountSkillExecutions(registry, kTestOnHitSkillId, 2) == beforeCount);
  CHECK(CountSkillExecutions(registry, kTestOnHitSkillId, 3) == 0);
}

TEST_CASE("[Unit] Projectile - On Arrive Skill Hook Depth and No Duplicate") {
  TestSetupScope scope;
  InstallDefaultDamageHooks();
  RegisterTestSkill(kTestOnArriveSkillId);
  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = MakePlayer(registry, 0.0f, 0.0f);
  const auto projEnt =
      MakeProjectile(registry, 50.0f, 20.0f, 0.0f, 0.0f, player);
  auto &proj = registry.get<Projectile>(projEnt);
  proj.lifeTime = 0.01f;
  proj.on_arrive_skill_id = kTestOnArriveSkillId;
  proj.trigger_depth = 0;

  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);
  CHECK(CountSkillExecutions(registry, kTestOnArriveSkillId, 1) == 1);
  for (auto entity : registry.view<SkillExecution>()) {
    const auto &exec = registry.get<SkillExecution>(entity);
    if (exec.skill_id == kTestOnArriveSkillId) {
      CHECK(exec.owner == player);
      CHECK(exec.trigger_depth == 1);
      CHECK(exec.target_pos.x == doctest::Approx(50.0f));
      CHECK(exec.target_pos.y == doctest::Approx(20.0f));
    }
  }
  CHECK_FALSE(registry.valid(projEnt));

  // 再次 Update 不会重复触达到期钩子。
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);
  CHECK(CountSkillExecutions(registry, kTestOnArriveSkillId, 1) == 1);

  // 派生 depth 2 被统一深度门禁阻断。
  const auto proj2Ent =
      MakeProjectile(registry, 80.0f, 20.0f, 0.0f, 0.0f, player);
  auto &proj2 = registry.get<Projectile>(proj2Ent);
  proj2.lifeTime = 0.01f;
  proj2.on_arrive_skill_id = kTestOnArriveSkillId;
  proj2.trigger_depth = 1;
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);
  CHECK(CountSkillExecutions(registry, kTestOnArriveSkillId, 2) == 0);

  // 父深度 2 阻断 on_arrive。
  const auto proj3Ent =
      MakeProjectile(registry, 120.0f, 20.0f, 0.0f, 0.0f, player);
  auto &proj3 = registry.get<Projectile>(proj3Ent);
  proj3.lifeTime = 0.01f;
  proj3.on_arrive_skill_id = kTestOnArriveSkillId;
  proj3.trigger_depth = 2;
  const int beforeCount = CountSkillExecutions(registry, kTestOnArriveSkillId, 2);
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.016f);
  CHECK(CountSkillExecutions(registry, kTestOnArriveSkillId, 2) == beforeCount);
  CHECK(CountSkillExecutions(registry, kTestOnArriveSkillId, 3) == 0);
}

TEST_CASE("[Unit] Projectile - Split/Explosion Children Reset Wall Contact") {
  entt::registry registry;
  auto parent = registry.create();
  registry.emplace<Position>(parent, 10.0f, 10.0f);
  registry.emplace<Velocity>(parent, 100.0f, 0.0f);
  auto &parentProj = registry.emplace<Projectile>(parent);
  parentProj.split_count = 2;
  parentProj.explode_count = 2;
  parentProj.trigger_depth = 1;
  parentProj.on_hit_skill_id = 123;
  parentProj.on_arrive_skill_id = 456;
  parentProj.wall_bounce_remaining = 1;
  parentProj.enemy_bounce_remaining = 2;
  parentProj.wall_bounce_contact = true;

  ProjectileSystem::SpawnSplitProjectiles(registry, parent, parentProj);
  ProjectileSystem::SpawnExplosionProjectiles(registry, parent, parentProj);

  int childCount = 0;
  for (auto entity : registry.view<Projectile>()) {
    if (entity == parent)
      continue;
    const auto &child = registry.get<Projectile>(entity);
    CHECK(child.trigger_depth == 1);
    CHECK(child.on_hit_skill_id == 123);
    CHECK(child.on_arrive_skill_id == 456);
    CHECK(child.wall_bounce_remaining == 1);
    CHECK(child.enemy_bounce_remaining == 2);
    CHECK_FALSE(child.wall_bounce_contact);
    ++childCount;
  }
  CHECK(childCount == 4);
}

} // namespace NoMoreDay
