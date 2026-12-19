#include "TestCommon.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/PersistentCooldownComponent.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include <type_traits>

namespace NoMoreDay {

namespace {

TriggerRule MakeSkillRule(uint32_t rule_id, CombatEventType event_type,
                          uint32_t skill_id, float icd = 1.0f) {
  TriggerRule rule;
  rule.rule_id = rule_id;
  rule.listen_event = event_type;
  rule.cast_skill_id = skill_id;
  rule.base_chance = 1.0f;
  rule.use_proc_scaling = false;
  rule.internal_cooldown = icd;
  return rule;
}

void ApplyTestStatus(entt::registry &registry, entt::entity target,
                     uint32_t status_id, int16_t stacks, int16_t max_stacks) {
  SkillStatusApplyParams params;
  params.status_skill_id = status_id;
  params.source_kind = TriggerSourceKind::SkillSpec;
  params.source_id = 1;
  params.caster = target;
  params.stacks = stacks;
  params.max_stacks = max_stacks;
  params.duration = 10.0f;
  params.remaining = 10.0f;
  params.stack_policy = StatusStackPolicy::AddStackAndRefresh;
  REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
}

struct CombatTestActors {
  entt::registry registry;
  entt::entity player = entt::null;
  entt::entity enemy = entt::null;

  CombatTestActors() {
    player = registry.create();
    registry.emplace<Position>(player, 0.0f, 0.0f);
    registry.emplace<HealthComponent>(player);
    registry.get<HealthComponent>(player).current = 50.0f;
    registry.get<HealthComponent>(player).max = 100.0f;
    registry.emplace<CombatStats>(player);
    registry.get<CombatStats>(player).mana = 50.0f;
    registry.get<CombatStats>(player).max_mana = 100.0f;
    registry.get<CombatStats>(player).barrier = 0.0f;
    registry.get<CombatStats>(player).max_barrier = 100.0f;
    auto &active = registry.emplace<ActiveSkillsComponent>(player);
    active.slots[0] = SkillSlot{.id = 1, .cooldown = 0.0f, .current_charges = 1};
    active.slots[1] = SkillSlot{.id = 2, .cooldown = 10.0f, .current_charges = 1};
    registry.emplace<TriggerRuleComponent>(player);

    enemy = registry.create();
    registry.emplace<Position>(enemy, 100.0f, 0.0f);
  }

  TriggerRuleComponent &Triggers() {
    return registry.get<TriggerRuleComponent>(player);
  }
};

} // namespace

TEST_CASE("[Unit] TriggerRuleV2 - POD and 32 slot boundary") {
  static_assert(std::is_standard_layout_v<TriggerRule>);
  static_assert(std::is_trivially_destructible_v<TriggerRule>);
  static_assert(std::is_trivially_copyable_v<TriggerRule>);
  static_assert(std::is_standard_layout_v<TriggerRuleComponent>);
  static_assert(std::is_trivially_destructible_v<TriggerRuleComponent>);
  static_assert(std::is_trivially_copyable_v<TriggerRuleComponent>);
  static_assert(TriggerRuleComponent::kMaxRules == 32);

  TriggerRuleComponent comp;
  CHECK(comp.rule_count == 0);
  CHECK(comp.active_event_mask == 0u);
  CHECK(comp.rules.size() == 32);

  for (uint32_t i = 0; i < 32; ++i) {
    TriggerRule rule = MakeSkillRule(i + 1, CombatEventType::OnSkillHit, 1);
    CHECK(comp.AddRule(rule));
  }
  CHECK(comp.rule_count == 32);
  CHECK(comp.active_event_mask == (1u << static_cast<uint8_t>(CombatEventType::OnSkillHit)));
  CHECK(comp.rules[0].rule_id == 1);
  CHECK(comp.rules[31].rule_id == 32);

  // 第 33 条满槽失败且不破坏既有槽位
  TriggerRule extra = MakeSkillRule(33, CombatEventType::OnCrit, 1);
  CHECK_FALSE(comp.AddRule(extra));
  CHECK(comp.rule_count == 32);
  CHECK(comp.rules[31].rule_id == 32);
  CHECK((comp.active_event_mask &
         (1u << static_cast<uint8_t>(CombatEventType::OnCrit))) == 0u);
}

TEST_CASE("[Unit] TriggerRuleV2 - composite key, mask and source filters") {
  TriggerRuleComponent comp;
  TriggerRule spec = MakeSkillRule(10, CombatEventType::OnKill, 1);
  spec.source_kind = TriggerSourceKind::SkillSpec;
  spec.source_id = 3;
  CHECK(comp.AddRule(spec));
  CHECK(comp.active_event_mask == (1u << static_cast<uint8_t>(CombatEventType::OnKill)));

  // 相同复合键替换而非新增
  TriggerRule spec_replace = MakeSkillRule(10, CombatEventType::OnSkillCast, 2);
  spec_replace.source_kind = TriggerSourceKind::SkillSpec;
  spec_replace.source_id = 3;
  comp.AddRule(spec_replace);
  CHECK(comp.rule_count == 1);
  CHECK(comp.rules[0].cast_skill_id == 2);
  CHECK(comp.active_event_mask ==
        (1u << static_cast<uint8_t>(CombatEventType::OnSkillCast)));

  // 同 rule_id 不同来源可共存
  TriggerRule mech = MakeSkillRule(10, CombatEventType::OnDodge, 3);
  mech.source_kind = TriggerSourceKind::Mechanism;
  mech.source_id = 124;
  CHECK(comp.AddRule(mech));
  CHECK(comp.rule_count == 2);
  CHECK(comp.active_event_mask ==
        ((1u << static_cast<uint8_t>(CombatEventType::OnSkillCast)) |
         (1u << static_cast<uint8_t>(CombatEventType::OnDodge))));

  // RemoveRule 兼容旧调用：移除所有同 rule_id 的规则
  CHECK(comp.HasRule(10));
  comp.RemoveRule(10);
  CHECK(comp.rule_count == 0);
  CHECK(comp.active_event_mask == 0u);
  CHECK_FALSE(comp.HasRule(10));

  TriggerRule e1 = MakeSkillRule(20, CombatEventType::OnCrit, 1);
  e1.source_kind = TriggerSourceKind::Equipment;
  e1.source_id = 9;
  TriggerRule m1 = MakeSkillRule(21, CombatEventType::OnSkillCast, 1);
  m1.source_kind = TriggerSourceKind::Mechanism;
  m1.source_id = 124;
  TriggerRule s1 = MakeSkillRule(22, CombatEventType::OnSkillHit, 1);
  s1.source_kind = TriggerSourceKind::SkillSpec;
  s1.source_id = 2;
  CHECK(comp.AddRule(e1));
  CHECK(comp.AddRule(m1));
  CHECK(comp.AddRule(s1));

  comp.RemoveBySource(TriggerSourceKind::Mechanism, 124);
  CHECK(comp.rule_count == 2);
  CHECK(comp.HasRule(20));
  CHECK_FALSE(comp.HasRule(21));
  CHECK(comp.HasRule(22));

  comp.ClearByNonSpecSources();
  CHECK(comp.rule_count == 1);
  CHECK(comp.rules[0].rule_id == 22);
  CHECK(comp.active_event_mask ==
        (1u << static_cast<uint8_t>(CombatEventType::OnSkillHit)));

  // Count 哨值不计入掩码
  TriggerRule sentinel = MakeSkillRule(30, CombatEventType::Count, 1);
  CHECK(comp.AddRule(sentinel));
  CHECK(comp.rule_count == 2);
  CHECK(comp.active_event_mask ==
        (1u << static_cast<uint8_t>(CombatEventType::OnSkillHit)));

  comp.Clear();
  CHECK(comp.rule_count == 0);
  CHECK(comp.active_event_mask == 0u);
}

TEST_CASE("[Unit] TriggerRuleV2 - InterceptLethal sentinel isolation") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");

  TriggerRule raw = MakeSkillRule(501, CombatEventType::OnTakeDamage, 1);
  raw.action_kind = TriggerActionKind::InterceptLethal;
  NormalizeTriggerRule(raw);
  CHECK(raw.listen_event == CombatEventType::Count);

  CombatTestActors actors;
  TriggerRule intercept = MakeSkillRule(501, CombatEventType::OnTakeDamage, 1);
  intercept.action_kind = TriggerActionKind::InterceptLethal;
  intercept.internal_cooldown = 5.0f;
  CHECK(actors.Triggers().AddRule(intercept));
  REQUIRE(actors.Triggers().rule_count == 1);
  CHECK(actors.Triggers().rules[0].listen_event == CombatEventType::Count);
  CHECK(actors.Triggers().active_event_mask == 0u);

  CombatEvent evt;
  evt.type = CombatEventType::OnTakeDamage;
  evt.source = actors.enemy;
  evt.target = actors.player;
  ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
  CHECK(actors.Triggers().rules[0].current_cooldown == 0.0f);
}

TEST_CASE("[Unit] TriggerRuleV2 - eight actions") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");

  // CastSkill
  {
    CombatTestActors actors;
    CHECK(actors.Triggers().AddRule(
        MakeSkillRule(1, CombatEventType::OnSkillHit, 1, 1.5f)));
    CombatEvent evt;
    evt.type = CombatEventType::OnSkillHit;
    evt.source = actors.player;
    evt.target = actors.enemy;
    evt.skill_id = 1;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(actors.Triggers().rules[0].current_cooldown == doctest::Approx(1.5f));
    int exec_count = 0;
    actors.registry.view<SkillExecution>().each(
        [&](entt::entity, const SkillExecution &exec) {
          if (exec.owner == actors.player && exec.skill_id == 1) {
            ++exec_count;
          }
        });
    CHECK(exec_count == 1);
  }

  // ApplyStatusSkill
  {
    CombatTestActors actors;
    TriggerRule rule = MakeSkillRule(2, CombatEventType::OnKill, 1);
    rule.action_kind = TriggerActionKind::ApplyStatusSkill;
    rule.target_mode = TriggerTargetPolicy::Self;
    rule.target_status_skill_id = 3001;
    rule.status_stack_delta = 2;
    rule.status_duration_override = 5.0f;
    CHECK(actors.Triggers().AddRule(rule));
    CombatEvent evt;
    evt.type = CombatEventType::OnKill;
    evt.source = actors.player;
    evt.target = actors.enemy;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(SkillStatusService::GetStacks(actors.registry, actors.player, 3001) == 2);
  }

  // RemoveStatusSkill
  {
    CombatTestActors actors;
    ApplyTestStatus(actors.registry, actors.player, 3002, 1, 3);
    TriggerRule rule = MakeSkillRule(3, CombatEventType::OnKill, 1);
    rule.action_kind = TriggerActionKind::RemoveStatusSkill;
    rule.target_mode = TriggerTargetPolicy::Self;
    rule.target_status_skill_id = 3002;
    CHECK(actors.Triggers().AddRule(rule));
    CombatEvent evt;
    evt.type = CombatEventType::OnKill;
    evt.source = actors.player;
    evt.target = actors.enemy;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK_FALSE(SkillStatusService::HasStatus(actors.registry, actors.player, 3002));
  }

  // ModifyStatusStacks
  {
    CombatTestActors actors;
    ApplyTestStatus(actors.registry, actors.player, 3003, 1, 5);
    TriggerRule rule = MakeSkillRule(4, CombatEventType::OnKill, 1);
    rule.action_kind = TriggerActionKind::ModifyStatusStacks;
    rule.target_mode = TriggerTargetPolicy::Self;
    rule.target_status_skill_id = 3003;
    rule.status_stack_delta = 2;
    CHECK(actors.Triggers().AddRule(rule));
    CombatEvent evt;
    evt.type = CombatEventType::OnKill;
    evt.source = actors.player;
    evt.target = actors.enemy;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(SkillStatusService::GetStacks(actors.registry, actors.player, 3003) == 3);
  }

  // ApplyAilment（无异常合约数据时也需安全降级并提交 ICD）
  {
    CombatTestActors actors;
    TriggerRule rule = MakeSkillRule(5, CombatEventType::OnCrit, 1, 0.5f);
    rule.action_kind = TriggerActionKind::ApplyAilment;
    rule.ailment_type = static_cast<uint8_t>(AilmentType::Poison);
    rule.ailment_stacks = 1;
    CHECK(actors.Triggers().AddRule(rule));
    CombatEvent evt;
    evt.type = CombatEventType::OnCrit;
    evt.source = actors.player;
    evt.target = actors.enemy;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(actors.Triggers().rules[0].current_cooldown == doctest::Approx(0.5f));
  }

  // RestoreResourceOrShield
  {
    CombatTestActors actors;
    TriggerRule rule = MakeSkillRule(6, CombatEventType::OnTakeDamage, 1);
    rule.action_kind = TriggerActionKind::RestoreResourceOrShield;
    rule.target_mode = TriggerTargetPolicy::Self;
    rule.restore_hp_pct = 0.2f;
    rule.restore_mana_flat = 20.0f;
    rule.restore_barrier_flat = 30.0f;
    CHECK(actors.Triggers().AddRule(rule));
    CombatEvent evt;
    evt.type = CombatEventType::OnTakeDamage;
    evt.source = actors.enemy;
    evt.target = actors.player;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(actors.registry.get<HealthComponent>(actors.player).current ==
          doctest::Approx(70.0f));
    CHECK(actors.registry.get<CombatStats>(actors.player).mana ==
          doctest::Approx(70.0f));
    CHECK(actors.registry.get<CombatStats>(actors.player).barrier ==
          doctest::Approx(30.0f));
  }

  // RefundCooldown
  {
    CombatTestActors actors;
    TriggerRule rule = MakeSkillRule(7, CombatEventType::OnDodge, 1);
    rule.action_kind = TriggerActionKind::RefundCooldown;
    rule.cooldown_refund_skill_id = 2;
    rule.cooldown_refund_amount = 3.0f;
    CHECK(actors.Triggers().AddRule(rule));
    CombatEvent evt;
    evt.type = CombatEventType::OnDodge;
    evt.source = actors.player;
    evt.target = actors.enemy;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(actors.registry.get<ActiveSkillsComponent>(actors.player)
              .slots[1]
              .cooldown == doctest::Approx(7.0f));
  }
}

TEST_CASE("[Unit] TriggerRuleV2 - status precondition, consume and budget ordering") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");

  // 条件不足跳过
  {
    CombatTestActors actors;
    TriggerRule rule = MakeSkillRule(10, CombatEventType::OnSkillHit, 1, 2.0f);
    rule.required_status_skill_id = 3011;
    rule.required_min_stacks = 1;
    CHECK(actors.Triggers().AddRule(rule));
    CombatEvent evt;
    evt.type = CombatEventType::OnSkillHit;
    evt.source = actors.player;
    evt.target = actors.enemy;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(actors.Triggers().rules[0].current_cooldown == 0.0f);
  }

  // 预算拒绝：不写 ICD、不消费层数、不执行动作
  {
    CombatTestActors actors;
    ApplyTestStatus(actors.registry, actors.player, 3010, 2, 3);
    TriggerRule rule = MakeSkillRule(11, CombatEventType::OnSkillHit, 1, 2.0f);
    rule.required_status_skill_id = 3010;
    rule.required_min_stacks = 2;
    rule.consume_status_stacks = true;
    CHECK(actors.Triggers().AddRule(rule));

    ProcBudgetConfig config;
    config.trigger_proc_per_sec = 0.0f;
    config.ailment_proc_per_sec = 0.0f;
    ProcBudgetManager::Get().SetConfigForTests(config);
    ProcBudgetManager::Get().BeginFrame(0.016f);

    CombatEvent evt;
    evt.type = CombatEventType::OnSkillHit;
    evt.source = actors.player;
    evt.target = actors.enemy;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(actors.Triggers().rules[0].current_cooldown == 0.0f);
    CHECK(SkillStatusService::GetStacks(actors.registry, actors.player, 3010) == 2);
    int exec_count = 0;
    actors.registry.view<SkillExecution>().each(
        [&](entt::entity, const SkillExecution &) { ++exec_count; });
    CHECK(exec_count == 0);
  }

  // 预算放行：写 ICD 并按 required_status 消费层数，再执行施法
  {
    ProcBudgetManager::Get().ResetForTests();
    CombatTestActors actors;
    ApplyTestStatus(actors.registry, actors.player, 3010, 2, 3);
    TriggerRule rule = MakeSkillRule(12, CombatEventType::OnSkillHit, 1, 2.0f);
    rule.required_status_skill_id = 3010;
    rule.required_min_stacks = 2;
    rule.consume_status_stacks = true;
    CHECK(actors.Triggers().AddRule(rule));
    CombatEvent evt;
    evt.type = CombatEventType::OnSkillHit;
    evt.source = actors.player;
    evt.target = actors.enemy;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(actors.Triggers().rules[0].current_cooldown == doctest::Approx(2.0f));
    CHECK(SkillStatusService::GetStacks(actors.registry, actors.player, 3010) == 0);
    int exec_count = 0;
    actors.registry.view<SkillExecution>().each(
        [&](entt::entity, const SkillExecution &) { ++exec_count; });
    CHECK(exec_count == 1);
  }
}

TEST_CASE("[Unit] TriggerRuleV2 - pending_actions full at 8 stops collection") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");

  CombatTestActors actors;
  for (uint32_t i = 0; i < 9; ++i) {
    CHECK(actors.Triggers().AddRule(
        MakeSkillRule(20 + i, CombatEventType::OnSkillHit, 1, 1.0f)));
  }
  CombatEvent evt;
  evt.type = CombatEventType::OnSkillHit;
  evt.source = actors.player;
  evt.target = actors.enemy;
  ProcEngine::DispatchEvent(actors.registry, actors.player, evt);

  int exec_count = 0;
  actors.registry.view<SkillExecution>().each(
      [&](entt::entity, const SkillExecution &exec) {
        if (exec.owner == actors.player && exec.skill_id == 1) {
          ++exec_count;
        }
      });
  CHECK(exec_count == 8);
  for (uint32_t i = 0; i < 8; ++i) {
    CHECK(actors.Triggers().rules[i].current_cooldown == doctest::Approx(1.0f));
  }
  // 第 9 条未收集，不得写 ICD
  CHECK(actors.Triggers().rules[8].current_cooldown == 0.0f);
}

TEST_CASE("[Unit] TriggerRuleV2 - long ICD dual writes persistent cooldown") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");

  CombatTestActors actors;
  TriggerRule rule = MakeSkillRule(30, CombatEventType::OnSkillHit, 1, 12.0f);
  rule.source_kind = TriggerSourceKind::Mechanism;
  rule.source_id = 77;
  CHECK(actors.Triggers().AddRule(rule));

  CombatEvent evt;
  evt.type = CombatEventType::OnSkillHit;
  evt.source = actors.player;
  evt.target = actors.enemy;
  ProcEngine::DispatchEvent(actors.registry, actors.player, evt);

  CHECK(actors.Triggers().rules[0].current_cooldown == doctest::Approx(12.0f));
  float remaining = 0.0f;
  CHECK(PersistentCooldownService::GetRemaining(
      actors.registry, actors.player, TriggerSourceKind::Mechanism, 77, 30,
      remaining));
  CHECK(remaining == doctest::Approx(12.0f));
}

TEST_CASE("[Unit] TriggerRuleV2 - all 29 events direct dispatch") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");

  const uint8_t event_count = static_cast<uint8_t>(CombatEventType::Count);
  for (uint8_t i = 0; i < event_count; ++i) {
    const auto type = static_cast<CombatEventType>(i);
    CombatTestActors actors;
    CHECK(actors.Triggers().AddRule(MakeSkillRule(100 + i, type, 1, 1.0f)));
    CombatEvent evt;
    evt.type = type;
    evt.source = actors.player;
    evt.target = actors.enemy;
    ProcEngine::DispatchEvent(actors.registry, actors.player, evt);
    CHECK(actors.Triggers().rules[0].current_cooldown == doctest::Approx(1.0f));
  }
}

TEST_CASE("[Unit] TriggerRuleV2 - real routing for new events and OnSkillCast emission") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  SkillSystem::InitHooks();

  const CombatEventType new_events[] = {
      CombatEventType::OnSkillCast,       CombatEventType::OnOverkill,
      CombatEventType::OnMeleeHit,       CombatEventType::OnProjectileHit,
      CombatEventType::OnAreaHit,        CombatEventType::OnHeal,
      CombatEventType::OnUsePotion,      CombatEventType::OnResourceConsumed,
      CombatEventType::OnChannelEnd,     CombatEventType::OnMoveDistance,
      CombatEventType::OnMinionDeath,    CombatEventType::OnMinionHit,
  };
  for (const auto type : new_events) {
    CombatTestActors actors;
    CHECK(actors.Triggers().AddRule(
        MakeSkillRule(200 + static_cast<uint32_t>(type), type, 1, 1.0f)));
    CombatEvent evt;
    evt.type = type;
    evt.source = actors.player;
    evt.target = actors.enemy;
    CombatEventDispatcher::Dispatch(actors.registry, evt);
    CHECK(actors.Triggers().rules[0].current_cooldown == doctest::Approx(1.0f));
  }

  // UpdateStates 释放阶段真实发射 OnSkillCast
  {
    CombatTestActors actors;
    CHECK(actors.Triggers().AddRule(
        MakeSkillRule(300, CombatEventType::OnSkillCast, 1, 1.25f)));

    const entt::entity execution = actors.registry.create();
    SkillExecution exec;
    exec.owner = actors.player;
    exec.skill_id = 9999; // 无行为回调，仅验证释放前发射
    exec.state = SkillState::Preparing;
    exec.timer = 0.0f;
    actors.registry.emplace<SkillExecution>(execution, exec);

    SkillSystem::UpdateStates(actors.registry, 0.1f);
    CHECK(actors.Triggers().rules[0].current_cooldown == doctest::Approx(1.25f));
  }

  SkillSystem::ShutdownHooks();
}

} // namespace NoMoreDay
