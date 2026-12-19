#include "TestCommon.hpp"

#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/PersistentCooldownComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/contracts/CombatEvents.hpp"
#include "game/systems/combat/CombatSystem.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/SkillSystem.hpp"

#include <vector>

namespace NoMoreDay {
namespace {

entt::entity CreateTarget(entt::registry &registry, float max_hp,
                          float hp = -1.0f) {
  const auto entity = registry.create();
  const float current = hp >= 0.0f ? hp : max_hp;
  registry.emplace<HealthComponent>(entity, current, max_hp);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.health = current;
  stats.max_health = max_hp;
  stats.mana = 0.0f;
  stats.max_mana = 0.0f;
  stats.barrier = 0.0f;
  stats.max_barrier = 0.0f;
  return entity;
}

entt::entity CreateAttacker(entt::registry &registry) {
  const auto attacker = registry.create();
  registry.emplace<Position>(attacker, 120.0f, 30.0f);
  return attacker;
}

TriggerRule MakeInterceptRule(uint32_t rule_id,
                              TriggerSourceKind source_kind = TriggerSourceKind::StatusSkill,
                              uint32_t source_id = 3004) {
  TriggerRule rule;
  rule.rule_id = rule_id;
  rule.listen_event = CombatEventType::OnTakeDamage; // AddRule 归一化为 Count 哨值
  rule.action_kind = TriggerActionKind::InterceptLethal;
  rule.source_kind = source_kind;
  rule.source_id = source_id;
  rule.base_chance = 1.0f;
  rule.use_proc_scaling = false;
  rule.internal_cooldown = 120.0f;
  rule.restore_hp_pct = 0.5f;
  rule.restore_barrier_flat = 30.0f;
  return rule;
}

entt::entity CreateSword(entt::registry &registry, entt::entity owner) {
  const auto sword = registry.create();
  registry.emplace<SpiritSwordTag>(sword);
  auto &summon = registry.emplace<SummonComponent>(sword);
  summon.owner = owner;
  return sword;
}

void AddImmortality(entt::registry &registry, entt::entity target,
                    bool ready = true, float cooldown = 0.0f) {
  auto &formation = registry.emplace<BladeFormationComponent>(target);
  formation.has_immortality = true;
  formation.immortality_ready = ready;
  formation.immortality_cooldown = cooldown;
  formation.current_swords = 3;
}

} // namespace

TEST_CASE("[Unit] LethalProtection - PhantomTrance cheat death behavior") {
  TestSetupScope scope;

  SUBCASE("cheat_death_hold=false ends trance and keeps 1 HP") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 50.0f);
    registry.emplace<PlayerTag>(target);
    registry.emplace<PlayerStats>(target);
    auto &pt = registry.emplace<PhantomTranceComponent>(target);
    pt.remaining = 2.0f;
    pt.params.cheat_death_hold = false;

    CombatSystem::DamageApplyResult result;
    const bool died = CombatSystem::ApplyDamage(
        registry, target, 80.0f, entt::null, false, false, &result);

    CHECK_FALSE(died);
    CHECK_FALSE(registry.all_of<KilledTag>(target));
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(1.0f));
    CHECK(pt.lethal_triggered);
    CHECK(pt.remaining == doctest::Approx(0.0f));
    CHECK(result.was_prevented);
    CHECK(result.requested_damage == doctest::Approx(80.0f));
    CHECK(result.health_applied == doctest::Approx(50.0f));
  }

  SUBCASE("cheat_death_hold=true keeps trance window after lethal") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 50.0f);
    registry.emplace<PlayerTag>(target);
    registry.emplace<PlayerStats>(target);
    auto &pt = registry.emplace<PhantomTranceComponent>(target);
    pt.remaining = 2.0f;
    pt.params.cheat_death_hold = true;

    const bool died = CombatSystem::ApplyDamage(registry, target, 80.0f);

    CHECK_FALSE(died);
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(1.0f));
    CHECK(pt.lethal_triggered);
    CHECK(pt.remaining == doctest::Approx(2.0f));
  }

  SUBCASE("already consumed trance falls through to death flow") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 50.0f);
    registry.emplace<PlayerTag>(target);
    auto &playerStats = registry.emplace<PlayerStats>(target);
    auto &pt = registry.emplace<PhantomTranceComponent>(target);
    pt.remaining = 2.0f;
    pt.lethal_triggered = true;

    CombatSystem::DamageApplyResult result;
    const bool died = CombatSystem::ApplyDamage(
        registry, target, 80.0f, entt::null, false, false, &result);

    CHECK(died);
    CHECK(playerStats.deathCount == 1);
    CHECK_FALSE(result.was_prevented);
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(50.0f));
  }
}

TEST_CASE("[Unit] LethalProtection - BladeFormation immortality behavior") {
  TestSetupScope scope;

  SUBCASE("at least 3 owned swords trigger immortality") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    AddImmortality(registry, target, true, 0.0f);
    std::vector<entt::entity> owned;
    for (int i = 0; i < 4; ++i) {
      owned.push_back(CreateSword(registry, target));
    }
    const auto otherOwner = registry.create();
    const auto foreignSword = CreateSword(registry, otherOwner);

    CombatSystem::DamageApplyResult result;
    const bool died = CombatSystem::ApplyDamage(
        registry, target, 60.0f, entt::null, false, false, &result);

    CHECK_FALSE(died);
    CHECK_FALSE(registry.all_of<KilledTag>(target));
    CHECK(result.was_prevented);
    // 4 把剑 * 4% 最大生命 = 16 点
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(16.0f));
    const auto &formation = registry.get<BladeFormationComponent>(target);
    CHECK_FALSE(formation.immortality_ready);
    CHECK(formation.immortality_cooldown == doctest::Approx(90.0f));
    CHECK(formation.current_swords == 0);
    for (const auto sword : owned) {
      CHECK_FALSE(registry.valid(sword));
    }
    CHECK(registry.valid(foreignSword));
  }

  SUBCASE("less than 3 swords falls through to InterceptLethal rule") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    AddImmortality(registry, target, true, 0.0f);
    const auto swordA = CreateSword(registry, target);
    const auto swordB = CreateSword(registry, target);
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    REQUIRE(triggers.AddRule(MakeInterceptRule(7)));

    const bool died = CombatSystem::ApplyDamage(registry, target, 60.0f);

    CHECK_FALSE(died);
    CHECK(registry.valid(swordA));
    CHECK(registry.valid(swordB));
    const auto &formation = registry.get<BladeFormationComponent>(target);
    CHECK(formation.immortality_ready);
    CHECK(formation.immortality_cooldown == doctest::Approx(0.0f));
    CHECK(triggers.rules[0].current_cooldown == doctest::Approx(120.0f));
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(50.0f));
  }

  SUBCASE("cooldown active disables immortality") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    AddImmortality(registry, target, true, 5.0f);
    for (int i = 0; i < 3; ++i) {
      (void)CreateSword(registry, target);
    }

    const bool died = CombatSystem::ApplyDamage(registry, target, 60.0f);

    CHECK(died);
    CHECK(registry.all_of<KilledTag>(target));
    const auto &formation = registry.get<BladeFormationComponent>(target);
    CHECK(formation.immortality_ready);
    CHECK(formation.immortality_cooldown == doctest::Approx(5.0f));
  }
}

TEST_CASE("[Unit] LethalProtection - protection path re-reads HealthComponent") {
  TestSetupScope scope;

  SUBCASE("BladeFormation heal survives HealthComponent pool reallocation") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    AddImmortality(registry, target, true, 0.0f);
    for (int i = 0; i < 3; ++i) {
      (void)CreateSword(registry, target);
    }

    int fullHealthEvents = 0;
    bool handlerSawTarget = false;
    // 在致死保护内部的低血事件里制造 HealthComponent 池扩容：扩容会移动元素，
    // 使 ApplyDamage 调用前取得的 hp 引用悬垂，复现 B-06 的悬垂读取前提。
    const uint32_t lowHealthHandler = CombatEventDispatcher::Register(
        CombatEventType::OnLowHealth,
        [&](entt::registry &reg, const CombatEvent &evt) {
          if (evt.source != target) {
            return;
          }
          handlerSawTarget = true;
          const auto extra = reg.create();
          (void)reg.emplace<HealthComponent>(extra, 1.0f, 1.0f);
          if (auto *hp = reg.try_get<HealthComponent>(target)) {
            // 扩容后重新取回并回满，调用方必须按最新值结算边沿。
            hp->current = hp->max;
          }
        });
    const uint32_t fullHealthHandler = CombatEventDispatcher::Register(
        CombatEventType::OnFullHealth,
        [&](entt::registry &, const CombatEvent &evt) {
          if (evt.source == target) {
            ++fullHealthEvents;
          }
        });

    CombatSystem::DamageApplyResult result;
    const bool died = CombatSystem::ApplyDamage(
        registry, target, 60.0f, entt::null, false, false, &result);

    CombatEventDispatcher::Unregister(CombatEventType::OnLowHealth,
                                     lowHealthHandler);
    CombatEventDispatcher::Unregister(CombatEventType::OnFullHealth,
                                     fullHealthHandler);

    CHECK_FALSE(died);
    CHECK(result.was_prevented);
    CHECK(handlerSawTarget);
    CHECK_FALSE(registry.all_of<KilledTag>(target));
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(100.0f));
    // 三把剑 * 4% = 12 点触发低血事件，随后处理器回满；
    // 只有重新取回组件才会按 100/100 结算满血边沿。
    CHECK(fullHealthEvents == 1);
  }

  SUBCASE("target losing HealthComponent during protection is handled safely") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    AddImmortality(registry, target, true, 0.0f);
    for (int i = 0; i < 3; ++i) {
      (void)CreateSword(registry, target);
    }

    const uint32_t lowHealthHandler = CombatEventDispatcher::Register(
        CombatEventType::OnLowHealth,
        [&](entt::registry &reg, const CombatEvent &evt) {
          if (evt.source == target) {
            reg.remove<HealthComponent>(target);
          }
        });

    CombatSystem::DamageApplyResult result;
    const bool died = CombatSystem::ApplyDamage(
        registry, target, 60.0f, entt::null, false, false, &result);

    CombatEventDispatcher::Unregister(CombatEventType::OnLowHealth,
                                     lowHealthHandler);

    // 保护返回后实体仍有效但已无 HealthComponent：只提交结果，不触碰旧引用。
    CHECK_FALSE(died);
    CHECK(result.was_prevented);
    CHECK(registry.valid(target));
    CHECK_FALSE(registry.all_of<HealthComponent>(target));
    CHECK_FALSE(registry.all_of<KilledTag>(target));
  }
}

TEST_CASE("[Unit] LethalProtection - priority order PhantomTrance > BladeFormation > InterceptLethal") {
  TestSetupScope scope;

  SUBCASE("PhantomTrance wins and other protections stay untouched") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    registry.emplace<PlayerTag>(target);
    registry.emplace<PlayerStats>(target);
    auto &pt = registry.emplace<PhantomTranceComponent>(target);
    pt.remaining = 1.0f;
    pt.params.cheat_death_hold = true;
    AddImmortality(registry, target, true, 0.0f);
    std::vector<entt::entity> swords;
    for (int i = 0; i < 3; ++i) {
      swords.push_back(CreateSword(registry, target));
    }
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    REQUIRE(triggers.AddRule(MakeInterceptRule(11)));

    const bool died = CombatSystem::ApplyDamage(registry, target, 200.0f);

    CHECK_FALSE(died);
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(1.0f));
    CHECK(pt.lethal_triggered);
    const auto &formation = registry.get<BladeFormationComponent>(target);
    CHECK(formation.immortality_ready);
    CHECK(formation.immortality_cooldown == doctest::Approx(0.0f));
    for (const auto sword : swords) {
      CHECK(registry.valid(sword));
    }
    CHECK(triggers.rules[0].current_cooldown == doctest::Approx(0.0f));
    float remaining = -1.0f;
    CHECK_FALSE(PersistentCooldownService::GetRemaining(
        registry, target, TriggerSourceKind::StatusSkill, 3004u, 11u,
        remaining));
  }

  SUBCASE("BladeFormation wins over InterceptLethal rule") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    AddImmortality(registry, target, true, 0.0f);
    std::vector<entt::entity> swords;
    for (int i = 0; i < 3; ++i) {
      swords.push_back(CreateSword(registry, target));
    }
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    REQUIRE(triggers.AddRule(MakeInterceptRule(12)));

    const bool died = CombatSystem::ApplyDamage(registry, target, 200.0f);

    CHECK_FALSE(died);
    const auto &formation = registry.get<BladeFormationComponent>(target);
    CHECK_FALSE(formation.immortality_ready);
    CHECK(formation.immortality_cooldown == doctest::Approx(90.0f));
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(12.0f));
    for (const auto sword : swords) {
      CHECK_FALSE(registry.valid(sword));
    }
    CHECK(triggers.rules[0].current_cooldown == doctest::Approx(0.0f));
    float remaining = -1.0f;
    CHECK_FALSE(PersistentCooldownService::GetRemaining(
        registry, target, TriggerSourceKind::StatusSkill, 3004u, 12u,
        remaining));
  }

  SUBCASE("InterceptLethal triggers when higher priorities unavailable") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    REQUIRE(triggers.AddRule(MakeInterceptRule(13)));

    const bool died = CombatSystem::ApplyDamage(registry, target, 200.0f);

    CHECK_FALSE(died);
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(50.0f));
    CHECK(triggers.rules[0].current_cooldown == doctest::Approx(120.0f));
  }
}

TEST_CASE("[Unit] LethalProtection - InterceptLethal rule restore and persistent cooldown") {
  TestSetupScope scope;

  SUBCASE("lethal hit restores hp and barrier, writes persistent cooldown") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 100.0f);
    auto &stats = registry.get<CombatStats>(target);
    stats.barrier = 10.0f;
    stats.max_barrier = 100.0f;
    registry.emplace<BarrierComponent>(target);
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    TriggerRule rule = MakeInterceptRule(21);
    REQUIRE(triggers.AddRule(rule));
    CHECK(triggers.rules[0].listen_event == CombatEventType::Count);
    CHECK(triggers.active_event_mask == 0u);

    CombatSystem::DamageApplyResult result;
    const bool died = CombatSystem::ApplyDamage(
        registry, target, 500.0f, entt::null, false, false, &result);

    CHECK_FALSE(died);
    CHECK_FALSE(registry.all_of<KilledTag>(target));
    // 护盾先吸收 10 点，剩余伤害扣血后触发致死保护
    CHECK(result.barrier_absorbed == doctest::Approx(10.0f));
    CHECK(result.health_applied == doctest::Approx(100.0f));
    CHECK(result.was_prevented);
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(50.0f));
    CHECK(stats.health == doctest::Approx(50.0f));
    CHECK(stats.barrier == doctest::Approx(30.0f));
    CHECK(triggers.rules[0].current_cooldown == doctest::Approx(120.0f));

    float remaining = -1.0f;
    REQUIRE(PersistentCooldownService::GetRemaining(
        registry, target, TriggerSourceKind::StatusSkill, 3004u, 21u,
        remaining));
    CHECK(remaining == doctest::Approx(120.0f));
    CHECK(registry.all_of<StatsDirty>(target));
  }

  SUBCASE("restore_hp_pct=0 still keeps at least 1 HP and barrier clamps") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 100.0f);
    auto &stats = registry.get<CombatStats>(target);
    stats.barrier = 95.0f;
    stats.max_barrier = 100.0f;
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    TriggerRule rule = MakeInterceptRule(22);
    rule.restore_hp_pct = 0.0f;
    rule.restore_barrier_flat = 50.0f;
    REQUIRE(triggers.AddRule(rule));

    const bool died = CombatSystem::ApplyDamage(registry, target, 500.0f);

    CHECK_FALSE(died);
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(1.0f));
    CHECK(stats.barrier == doctest::Approx(100.0f));
  }

  SUBCASE("persistent cooldown blocks lethal protection") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    TriggerRule rule = MakeInterceptRule(23);
    rule.internal_cooldown = 60.0f;
    REQUIRE(triggers.AddRule(rule));
    REQUIRE(PersistentCooldownService::SetCooldown(
        registry, target, TriggerSourceKind::StatusSkill, 3004u, 23u, 200.0f));

    const bool died = CombatSystem::ApplyDamage(registry, target, 200.0f);

    CHECK(died);
    CHECK(registry.all_of<KilledTag>(target));
    CHECK(triggers.rules[0].current_cooldown == doctest::Approx(0.0f));
    float remaining = -1.0f;
    REQUIRE(PersistentCooldownService::GetRemaining(
        registry, target, TriggerSourceKind::StatusSkill, 3004u, 23u,
        remaining));
    CHECK(remaining == doctest::Approx(200.0f));
  }

  SUBCASE("active cooldown skips rule and lethal damage kills") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    TriggerRule rule = MakeInterceptRule(24);
    rule.current_cooldown = 30.0f;
    REQUIRE(triggers.AddRule(rule));

    CombatSystem::DamageApplyResult result;
    const bool died = CombatSystem::ApplyDamage(
        registry, target, 200.0f, entt::null, false, false, &result);

    CHECK(died);
    CHECK(registry.all_of<KilledTag>(target));
    CHECK_FALSE(result.was_prevented);
    // 冷却中的规则不被消耗/覆盖
    CHECK(triggers.rules[0].current_cooldown == doctest::Approx(30.0f));
    float remaining = -1.0f;
    CHECK_FALSE(PersistentCooldownService::GetRemaining(
        registry, target, TriggerSourceKind::StatusSkill, 3004u, 24u,
        remaining));
  }

  SUBCASE("unnormalized rule (non-Count sentinel) is skipped") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    REQUIRE(triggers.AddRule(MakeInterceptRule(25)));
    // 手工破坏哨值，模拟未归一化数据
    triggers.rules[0].listen_event = CombatEventType::OnTakeDamage;

    const bool died = CombatSystem::ApplyDamage(registry, target, 200.0f);

    CHECK(died);
    CHECK(registry.all_of<KilledTag>(target));
    CHECK(triggers.rules[0].current_cooldown == doctest::Approx(0.0f));
    float remaining = -1.0f;
    CHECK_FALSE(PersistentCooldownService::GetRemaining(
        registry, target, TriggerSourceKind::StatusSkill, 3004u, 25u,
        remaining));
  }
}

TEST_CASE("[Unit] LethalProtection - ordinary OnTakeDamage and non-lethal damage isolation") {
  TestSetupScope scope;
  entt::registry registry;
  const auto target = CreateTarget(registry, 100.0f, 100.0f);
  auto &triggers = registry.emplace<TriggerRuleComponent>(target);
  REQUIRE(triggers.AddRule(MakeInterceptRule(31)));

  // 普通 OnTakeDamage 事件派发不得触发 InterceptLethal 或写冷却
  CombatEvent evt;
  evt.type = CombatEventType::OnTakeDamage;
  evt.source = entt::null;
  evt.target = target;
  ProcEngine::DispatchEvent(registry, target, evt);
  CHECK(triggers.rules[0].current_cooldown == doctest::Approx(0.0f));
  float remaining = -1.0f;
  CHECK_FALSE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::StatusSkill, 3004u, 31u, remaining));

  // 非致命伤害不进入致死保护，正常扣血且不触发规则
  CombatSystem::DamageApplyResult result;
  const bool died = CombatSystem::ApplyDamage(
      registry, target, 10.0f, entt::null, false, false, &result);
  CHECK_FALSE(died);
  CHECK_FALSE(result.was_prevented);
  CHECK(registry.get<HealthComponent>(target).current ==
        doctest::Approx(90.0f));
  CHECK(triggers.rules[0].current_cooldown == doctest::Approx(0.0f));
  CHECK_FALSE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::StatusSkill, 3004u, 31u, remaining));
}

TEST_CASE("[Unit] LethalProtection - InterceptLethal cast_skill_id dispatches child skill") {
  TestSetupScope scope;

  SUBCASE("unregistered 2099 is safe and protection still applies") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    const auto attacker = CreateAttacker(registry);
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    TriggerRule rule = MakeInterceptRule(41);
    rule.cast_skill_id = 2099u;
    REQUIRE(triggers.AddRule(rule));

    const bool died =
        CombatSystem::ApplyDamage(registry, target, 200.0f, attacker);

    CHECK_FALSE(died);
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(50.0f));
    CHECK(triggers.rules[0].current_cooldown == doctest::Approx(120.0f));
    int execCount = 0;
    registry.view<SkillExecution>().each(
        [&](entt::entity, const SkillExecution &exec) {
          if (exec.skill_id == 2099u) {
            ++execCount;
          }
        });
    CHECK(execCount == 0);
  }

  SUBCASE("registered child skill creates SkillExecution with depth 1") {
    entt::registry registry;
    const auto target = CreateTarget(registry, 100.0f, 20.0f);
    const auto attacker = CreateAttacker(registry);
    auto &triggers = registry.emplace<TriggerRuleComponent>(target);
    TriggerRule rule = MakeInterceptRule(42);
    rule.cast_skill_id = 1u;
    REQUIRE(triggers.AddRule(rule));
    REQUIRE(SkillRegistry::Get().GetSkill(1u) != nullptr);

    CombatSystem::DamageApplyResult result;
    const bool died = CombatSystem::ApplyDamage(
        registry, target, 200.0f, attacker, false, false, &result);

    CHECK_FALSE(died);
    CHECK(result.was_prevented);
    CHECK(registry.get<HealthComponent>(target).current ==
          doctest::Approx(50.0f));
    int execCount = 0;
    registry.view<SkillExecution>().each(
        [&](entt::entity, const SkillExecution &exec) {
          if (exec.owner == target && exec.skill_id == 1u) {
            ++execCount;
            CHECK(exec.trigger_depth == 1u);
            CHECK(exec.trigger_effectiveness == doctest::Approx(1.0f));
            CHECK(exec.target_pos.x == doctest::Approx(120.0f));
            CHECK(exec.target_pos.y == doctest::Approx(30.0f));
          }
        });
    CHECK(execCount == 1);
  }
}

} // namespace NoMoreDay
