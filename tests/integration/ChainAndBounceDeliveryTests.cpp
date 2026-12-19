#include "TestCommon.hpp"
#include "game/foundation/contracts/DamagePipelineTypes.hpp"
#include "game/contracts/CombatHooks.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/AreaFieldDeliverySystem.hpp"
#include "game/systems/skill/ChainBranchDeliverySystem.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "engine/render/GPUSkillEffectSystem.hpp"
#include <cstdint>
#include <type_traits>
#include <vector>
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"

namespace NoMoreDay {

namespace {

constexpr uint32_t kChainTestSkillId = 11;
constexpr float kEnemyStartHealth = 1000.0f;

struct ChainDamageProbe {
  std::vector<entt::entity> targets;
  std::vector<float> effectiveness;
};

ChainDamageProbe g_chainProbe;

void InstallChainProbeHooks() {
  g_chainProbe.targets.clear();
  g_chainProbe.effectiveness.clear();
  DamageResolutionHooks hooks = MakeCombatDamageResolutionHooks(false);
  hooks.execute = [](entt::registry &reg, const DamageRequest &req,
                     entt::entity target) {
    if (req.skill_id == kChainTestSkillId) {
      g_chainProbe.targets.push_back(target);
      g_chainProbe.effectiveness.push_back(req.added_effectiveness);
    }
    return DamagePipeline::Execute(reg, req, target, false);
  };
  RegisterDamageResolutionHooks(hooks);
}

entt::entity MakePlayer(entt::registry &registry, float x, float y) {
  const auto entity = registry.create();
  registry.emplace<Position>(entity, x, y);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.health = kEnemyStartHealth;
  stats.max_health = kEnemyStartHealth;
  stats.min_weapon_damage = 10.0f;
  stats.max_weapon_damage = 10.0f;
  return entity;
}

entt::entity MakeEnemy(entt::registry &registry, float x, float y,
                       float health = kEnemyStartHealth) {
  const auto entity = registry.create();
  registry.emplace<Position>(entity, x, y);
  registry.emplace<EnemyTag>(entity);
  registry.emplace<HealthComponent>(entity, health, health);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.health = health;
  stats.max_health = health;
  return entity;
}

entt::entity MakeChainCarrier(entt::registry &registry, float x, float y,
                              entt::entity owner, entt::entity currentTarget,
                              uint8_t remainingChains, float searchRadius,
                              float damageFalloff) {
  const auto carrier = registry.create();
  registry.emplace<Position>(carrier, x, y);
  auto &chain = registry.emplace<ChainBranchComponent>(carrier);
  chain.owner = owner;
  chain.skill_id = kChainTestSkillId;
  chain.remaining_chains = remainingChains;
  chain.search_radius = searchRadius;
  chain.damage_falloff = damageFalloff;
  chain.current_target = currentTarget;
  return carrier;
}

const BuffEffect *FindAilment(const entt::registry &registry, entt::entity entity,
                              AilmentType type) {
  const auto *effects = registry.try_get<ActiveEffectsComponent>(entity);
  if (effects == nullptr) {
    return nullptr;
  }
  for (const auto &buff : effects->effects) {
    if (buff.managed_ailment &&
        buff.ailment_type == static_cast<uint8_t>(type)) {
      return &buff;
    }
  }
  return nullptr;
}

} // namespace

TEST_CASE("[Integration] ChainAndBounce - ChainBranch Jumps Nearest Unvisited Enemy") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  InstallChainProbeHooks();

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = MakePlayer(registry, 10.0f, 10.0f);
  const auto start = MakeEnemy(registry, 100.0f, 100.0f);
  const auto nearEnemy = MakeEnemy(registry, 120.0f, 100.0f);
  const auto nearEnemy2 = MakeEnemy(registry, 140.0f, 100.0f);
  const auto farEnemy = MakeEnemy(registry, 100.0f, 150.0f);

  const auto carrier = MakeChainCarrier(registry, 100.0f, 100.0f, player, start,
                                        3, 50.0f, 0.3f);
  // 使用唯一施法 ID 过滤本用例提交的视觉事件，避免与其他用例的暂存事件混淆。
  constexpr uint64_t kChainContractCastId = 0xC4A1'0001ull;
  registry.get<ChainBranchComponent>(carrier).cast_id = kChainContractCastId;
  grid.rebuild(registry.view<Position>(), registry);

  ChainBranchDeliverySystem::Update(registry, grid, 0.016f);

  // 按最近未命中顺序命中 start -> nearEnemy -> nearEnemy2，farEnemy 未成为最近目标。
  REQUIRE(g_chainProbe.targets.size() == 3);
  CHECK(g_chainProbe.targets[0] == start);
  CHECK(g_chainProbe.targets[1] == nearEnemy);
  CHECK(g_chainProbe.targets[2] == nearEnemy2);
  REQUIRE(g_chainProbe.effectiveness.size() == 3);
  CHECK(g_chainProbe.effectiveness[0] == doctest::Approx(1.0f));
  CHECK(g_chainProbe.effectiveness[1] == doctest::Approx(0.7f));
  CHECK(g_chainProbe.effectiveness[2] == doctest::Approx(0.49f));

  CHECK(registry.get<HealthComponent>(start).current < kEnemyStartHealth);
  CHECK(registry.get<HealthComponent>(nearEnemy).current < kEnemyStartHealth);
  CHECK(registry.get<HealthComponent>(nearEnemy2).current < kEnemyStartHealth);
  CHECK(registry.get<HealthComponent>(farEnemy).current ==
        doctest::Approx(kEnemyStartHealth));

  // 命中后存活目标均获得感电。
  CHECK(FindAilment(registry, start, AilmentType::Shock) != nullptr);
  CHECK(FindAilment(registry, nearEnemy, AilmentType::Shock) != nullptr);
  CHECK(FindAilment(registry, nearEnemy2, AilmentType::Shock) != nullptr);
  CHECK(FindAilment(registry, farEnemy, AilmentType::Shock) == nullptr);

  // 契约：每一跳都提交一条可观测的视觉事件，半径取实际搜索半径，
  // 持续时间取命中异常的真实生命周期，供渲染层按真实数值驱动图层。
  size_t chainEventCount = 0;
  for (const auto &vfx :
       systems::GPUSkillEffectSystem::Get().GetStagedSkillEventsForTesting()) {
    if (vfx.castId != kChainContractCastId) {
      continue;
    }
    ++chainEventCount;
    CHECK(vfx.skillId == kChainTestSkillId);
    CHECK(vfx.radius == doctest::Approx(50.0f));
    CHECK(vfx.duration > 0.0f);
  }
  CHECK(chainEventCount == 3);

  // 整条连锁完成后销毁载体实体，避免链结束后残留空壳实体。
  CHECK_FALSE(registry.valid(carrier));
  CHECK(registry.valid(start));
  CHECK(registry.valid(nearEnemy));
  CHECK(registry.valid(nearEnemy2));
}

TEST_CASE("[Integration] ChainAndBounce - ChainBranch Stops Outside Radius") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  InstallChainProbeHooks();

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = MakePlayer(registry, 10.0f, 10.0f);
  const auto start = MakeEnemy(registry, 100.0f, 100.0f);
  const auto outOfRadius = MakeEnemy(registry, 200.0f, 100.0f);

  const auto carrier = MakeChainCarrier(registry, 100.0f, 100.0f, player, start,
                                        3, 30.0f, 0.2f);
  grid.rebuild(registry.view<Position>(), registry);

  ChainBranchDeliverySystem::Update(registry, grid, 0.016f);

  // 无后续敌对目标时仅命中起始目标并提前停止。
  REQUIRE(g_chainProbe.targets.size() == 1);
  CHECK(g_chainProbe.targets[0] == start);
  CHECK(registry.get<HealthComponent>(start).current < kEnemyStartHealth);
  CHECK(registry.get<HealthComponent>(outOfRadius).current ==
        doctest::Approx(kEnemyStartHealth));
  CHECK_FALSE(registry.valid(carrier));
}

TEST_CASE("[Integration] ChainAndBounce - Invalid Friendly Dead Targets Skipped") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  InstallChainProbeHooks();

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto owner = MakePlayer(registry, 0.0f, 0.0f);
  const auto friendly = MakePlayer(registry, 10.0f, 10.0f);
  const auto deadEnemy = MakeEnemy(registry, 20.0f, 20.0f, 100.0f);
  registry.get<HealthComponent>(deadEnemy).current = 0.0f;
  registry.get<CombatStats>(deadEnemy).health = 0.0f;
  registry.emplace<KilledTag>(deadEnemy);
  const auto farEnemy = MakeEnemy(registry, 300.0f, 300.0f);

  // 情况 1: current_target 为友方 → 不造成任何伤害。
  const auto carrierFriendly = MakeChainCarrier(
      registry, 0.0f, 0.0f, owner, friendly, 3, 30.0f, 0.25f);
  grid.rebuild(registry.view<Position>(), registry);
  ChainBranchDeliverySystem::Update(registry, grid, 0.016f);
  CHECK(g_chainProbe.targets.empty());
  CHECK(registry.get<CombatStats>(friendly).health ==
        doctest::Approx(kEnemyStartHealth));
  CHECK(registry.get<CombatStats>(owner).health ==
        doctest::Approx(kEnemyStartHealth));
  CHECK_FALSE(registry.valid(carrierFriendly));

  // 情况 2: current_target 为已死亡敌人 → 跳过，不施加伤害与感电。
  const auto carrierDead = MakeChainCarrier(registry, 0.0f, 0.0f, owner,
                                            deadEnemy, 3, 30.0f, 0.25f);
  ChainBranchDeliverySystem::Update(registry, grid, 0.016f);
  CHECK(g_chainProbe.targets.empty());
  CHECK(registry.get<HealthComponent>(deadEnemy).current == doctest::Approx(0.0f));
  CHECK(FindAilment(registry, deadEnemy, AilmentType::Shock) == nullptr);
  CHECK_FALSE(registry.valid(carrierDead));

  // 情况 3: current_target 为 owner 自身 → 不误伤 owner。
  const auto carrierSelf = MakeChainCarrier(registry, 0.0f, 0.0f, owner, owner,
                                            3, 30.0f, 0.25f);
  ChainBranchDeliverySystem::Update(registry, grid, 0.016f);
  CHECK(g_chainProbe.targets.empty());
  CHECK(registry.get<CombatStats>(owner).health ==
        doctest::Approx(kEnemyStartHealth));
  CHECK_FALSE(registry.valid(carrierSelf));

  // 情况 4: current_target 无效但搜索半径内存在存活敌对目标 → 跳过无效目标并命中合法目标。
  const auto carrierSkip = MakeChainCarrier(registry, 290.0f, 290.0f, owner,
                                            friendly, 3, 30.0f, 0.25f);
  ChainBranchDeliverySystem::Update(registry, grid, 0.016f);
  REQUIRE(g_chainProbe.targets.size() == 1);
  CHECK(g_chainProbe.targets[0] == farEnemy);
  CHECK(registry.get<HealthComponent>(farEnemy).current < kEnemyStartHealth);
  CHECK(registry.get<CombatStats>(friendly).health ==
        doctest::Approx(kEnemyStartHealth));
  CHECK(registry.get<CombatStats>(owner).health ==
        doctest::Approx(kEnemyStartHealth));
  CHECK_FALSE(registry.valid(carrierSkip));
}

TEST_CASE("[Integration] ChainAndBounce - ChainBranch RemainingChains Truncates Hits") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  InstallChainProbeHooks();

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = MakePlayer(registry, 10.0f, 10.0f);
  const auto start = MakeEnemy(registry, 100.0f, 100.0f);
  const auto enemy1 = MakeEnemy(registry, 120.0f, 100.0f);
  const auto enemy2 = MakeEnemy(registry, 140.0f, 100.0f);
  const auto enemy3 = MakeEnemy(registry, 160.0f, 100.0f);

  const auto carrier = MakeChainCarrier(registry, 100.0f, 100.0f, player, start,
                                        2, 50.0f, 0.1f);
  grid.rebuild(registry.view<Position>(), registry);

  ChainBranchDeliverySystem::Update(registry, grid, 0.016f);

  // remaining_chains=2 只允许命中 2 个目标，其余敌人不受影响。
  REQUIRE(g_chainProbe.targets.size() == 2);
  CHECK(g_chainProbe.targets[0] == start);
  CHECK(g_chainProbe.targets[1] == enemy1);
  REQUIRE(g_chainProbe.effectiveness.size() == 2);
  CHECK(g_chainProbe.effectiveness[0] == doctest::Approx(1.0f));
  CHECK(g_chainProbe.effectiveness[1] == doctest::Approx(0.9f));
  CHECK(registry.get<HealthComponent>(start).current < kEnemyStartHealth);
  CHECK(registry.get<HealthComponent>(enemy1).current < kEnemyStartHealth);
  CHECK(registry.get<HealthComponent>(enemy2).current ==
        doctest::Approx(kEnemyStartHealth));
  CHECK(registry.get<HealthComponent>(enemy3).current ==
        doctest::Approx(kEnemyStartHealth));
  CHECK_FALSE(registry.valid(carrier));
}

TEST_CASE("[Integration] ChainAndBounce - SkyfallImpact Uint32 Field Id and Trigger Depth") {
  static_assert(std::is_same_v<decltype(SkyfallImpactComponent::leave_field_skill_id),
                               uint32_t>);
  static_assert(std::is_same_v<decltype(SkyfallImpactComponent::trigger_depth),
                               uint8_t>);
  static_assert(std::is_standard_layout_v<SkyfallImpactComponent>);
  static_assert(std::is_trivially_destructible_v<SkyfallImpactComponent>);

  SkyfallImpactComponent component{};
  CHECK(component.leave_field_skill_id == 0u);
  CHECK(component.trigger_depth == 0);

  component.leave_field_skill_id = 70000u; // 超过 uint8_t 上限，验证 uint32 保存
  component.trigger_depth = 3;
  CHECK(component.leave_field_skill_id == 70000u);
  CHECK(component.trigger_depth == 3);

  TestSetupScope scope;
  REQUIRE(SkillRegistry::Get().GetSkill(1005u) != nullptr);
  REQUIRE(SkillRegistry::Get().GetSkill(2001u) != nullptr);
  REQUIRE(SkillRegistry::Get().GetSkill(2002u) != nullptr);
  const auto *skill1005 = SkillRegistry::Get().GetSkill(1005u);
  const auto *skill2001 = SkillRegistry::Get().GetSkill(2001u);
  const auto *skill2002 = SkillRegistry::Get().GetSkill(2002u);
  const auto *skill2003 = SkillRegistry::Get().GetSkill(2003u);
  REQUIRE(skill1005 != nullptr);
  REQUIRE(skill2001 != nullptr);
  REQUIRE(skill2002 != nullptr);
  REQUIRE(skill2003 != nullptr);

  // 2002 的倍率与异常持续时间属于内容调优值；测试使用独立固定期望，
  // 不读取被测数据源，避免解析器漏读时测试与数据一同通过。
  constexpr float kExpected2002DamageMult = 0.4f;
  constexpr float kExpected2002AilmentDuration = 1.6f;

  // 真实 1005 -> 2001 -> 2002/2003 数据参数
  const auto &p1005 = skill1005->data_driven_profile;
  CHECK(p1005.delivery_kind == DataDrivenDeliveryKind::Skyfall);
  CHECK(p1005.radius == doctest::Approx(110.0f));
  CHECK(p1005.delay == doctest::Approx(0.45f));
  CHECK(p1005.wave_count == 1);
  CHECK(p1005.damage_mult == doctest::Approx(2.2f));
  CHECK(p1005.on_arrive_skill_id == 2001u);

  const auto &p2001 = skill2001->data_driven_profile;
  CHECK(p2001.delivery_kind == DataDrivenDeliveryKind::Nova);
  CHECK(p2001.radius == doctest::Approx(180.0f));
  CHECK(p2001.damage_mult == doctest::Approx(1.5f));
  CHECK(p2001.ailment_type == static_cast<uint8_t>(AilmentType::Ignite));
  CHECK(p2001.ailment_stacks == 1);
  CHECK(p2001.ailment_duration == doctest::Approx(2.0f));
  CHECK(p2001.on_expire_skill_id == 2002u);

  const auto &p2002 = skill2002->data_driven_profile;
  CHECK(p2002.delivery_kind == DataDrivenDeliveryKind::GroundField);
  CHECK(p2002.radius == doctest::Approx(120.0f));
  CHECK(p2002.duration == doctest::Approx(3.0f));
  CHECK(p2002.tick_interval == doctest::Approx(0.5f));
  CHECK(p2002.damage_mult == doctest::Approx(kExpected2002DamageMult));
  CHECK(p2002.ailment_type == static_cast<uint8_t>(AilmentType::Ignite));
  CHECK(p2002.ailment_stacks == 1);
  CHECK(p2002.ailment_duration == doctest::Approx(kExpected2002AilmentDuration));

  const auto &p2003 = skill2003->data_driven_profile;
  CHECK(p2003.delivery_kind == DataDrivenDeliveryKind::Nova);
  CHECK(p2003.radius == doctest::Approx(240.0f));

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);

  const auto player = MakePlayer(registry, 0.0f, 0.0f);
  const auto skyfallEnt = registry.create();
  registry.emplace<Position>(skyfallEnt, 100.0f, 100.0f);
  auto &skyfall = registry.emplace<SkyfallImpactComponent>(skyfallEnt);
  skyfall.owner = player;
  skyfall.skill_id = 2001u;
  skyfall.on_arrive_skill_id = 2001u;
  skyfall.delay_before_impact = 0.05f;
  skyfall.impact_radius = 20.0f;
  skyfall.leave_field_skill_id = 2002u;
  skyfall.trigger_depth = 2;

  // 深度 >= 2 时 on_arrive / 离场回调均被统一门禁拒绝，天降实体正常销毁。
  AreaFieldDeliverySystem::Update(registry, grid, 0.1f);

  CHECK_FALSE(registry.valid(skyfallEnt));
  CHECK_FALSE(registry.all_of<AreaFieldComponent>(skyfallEnt));
  CHECK(registry.view<SkillExecution>().size() == 0u);

  // depth>=2 统一拒绝派发：skyfall on_arrive/离场字段与显式 TriggerCast 均不得执行。
  CHECK_FALSE(SkillSystem::TriggerCast(registry, player, 2001u, entt::null,
                                       Vector2{100.0f, 100.0f}, 2, 1.0f));
  CHECK_FALSE(SkillSystem::TriggerCast(registry, player, 2002u, entt::null,
                                       Vector2{100.0f, 100.0f}, 2, 1.0f));
  CHECK(registry.view<SkillExecution>().size() == 0u);

  // depth=1 的 2002 可由真实 DataDriven 执行器落地为参数一致的燃烧地表。
  CHECK(SkillSystem::TriggerCast(registry, player, 2002u, entt::null,
                                 Vector2{100.0f, 100.0f}, 1, 1.0f));
  CHECK(registry.view<SkillExecution>().size() == 1u);
  SkillSystem::UpdateStates(registry, 0.11f);
  int fields = 0;
  for (auto entity : registry.view<AreaFieldComponent>()) {
    const auto &field = registry.get<AreaFieldComponent>(entity);
    if (field.source_skill_id == 2002u) {
      ++fields;
      CHECK(field.radius == doctest::Approx(120.0f));
      CHECK(field.remaining_duration == doctest::Approx(3.0f));
      CHECK(field.pulse_interval == doctest::Approx(0.5f));
    }
  }
  CHECK(fields == 1);
  // 完成 2002 执行体生命周期，避免上一段执行残留干扰队列计数。
  SkillSystem::UpdateStates(registry, 0.11f);
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(registry.view<SkillExecution>().size() == 0u);

  // depth=1 的 2001 正常入队执行，证明仅 depth>=2 被拒绝。
  CHECK(SkillSystem::TriggerCast(registry, player, 2001u, entt::null,
                                 Vector2{100.0f, 100.0f}, 1, 1.0f));
  CHECK(registry.view<SkillExecution>().size() == 1u);
}

} // namespace NoMoreDay
