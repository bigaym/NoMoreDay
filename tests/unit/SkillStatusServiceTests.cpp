#include "game/foundation/data/TagRegistry.hpp"
#include "TestCommon.hpp"

#include "game/foundation/components/AdvancedAffixComponents.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/components/TriggerSourceKind.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/systems/combat/EffectSystem.hpp"
#include "game/systems/combat/damage/DamageInterceptors.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <type_traits>

namespace {

SkillStatusApplyParams MakeStatusParams(
    const uint32_t status_skill_id,
    const StatusStackPolicy policy = StatusStackPolicy::RefreshOnly) {
  SkillStatusApplyParams params;
  params.status_skill_id = status_skill_id;
  params.source_kind = TriggerSourceKind::SkillSpec;
  params.source_id = 100u;
  params.caster = entt::null;
  params.stacks = 1;
  params.max_stacks = 5;
  params.duration = 10.0f;
  params.remaining = 10.0f;
  params.status_flags = ToStatusFlagsMask(StatusFlags::IsDebuff);
  params.stack_policy = policy;
  return params;
}

std::string WriteTempStatusJson(const std::string &name,
                                const std::string &content) {
  static int counter = 0;
  const auto path = std::filesystem::temp_directory_path() /
                    ("nmd_status_skill_" + name + "_" +
                     std::to_string(++counter) + ".json");
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
  out.close();
  return path.string();
}

const char *kValidStatusSkillsJson = R"JSON({
  "schema_version": 1,
  "status_skills": [
    {
      "id": 3003,
      "key": "holy_aegis",
      "name_key": "status.holy_aegis.name",
      "category": "defense",
      "is_debuff": false,
      "default_duration": 8.0,
      "max_stacks": 1,
      "stack_policy": "IndependentBySource",
      "status_flags": ["invulnerable", "cannot_crit"],
      "modifier_record_ids": [501, 502],
      "mechanisms": [
        {
          "mechanism_id": 1,
          "kind": "aura_emitter",
          "require_stationary": true,
          "interval": 1.5,
          "decay_delay": 2.0,
          "max_stacks": 3,
          "target_status_skill_id": 3004,
          "target_skill_id": 0,
          "radius": 250.0,
          "target_mode": "self_and_allies",
          "faction": "player"
        }
      ]
    },
    {
      "id": 3004,
      "key": "last_stand",
      "is_debuff": false,
      "default_duration": 5.0,
      "max_stacks": 1,
      "stack_policy": "RefreshOnly",
      "status_flags": ["is_aura_child"],
      "on_expire_skill_id": 91012,
      "triggers": [
        {
          "rule_id": 4001,
          "listen_event": "none",
          "action": "InterceptLethal",
          "internal_cooldown": 10.0,
          "restore_hp_pct": 0.25,
          "required_status_skill_id": 3004,
          "base_chance": 1.0
        }
      ]
    },
    {
      "id": 3010,
      "key": "debuff_fixture",
      "is_debuff": true,
      "status_flags": ["root"]
    }
  ]
})JSON";

entt::entity CreateCombatant(entt::registry &registry) {
  const auto entity = registry.create();
  registry.emplace<Position>(entity, 0.0f, 0.0f);
  registry.emplace<HealthComponent>(entity, 100.0f, 100.0f);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.health = 100.0f;
  stats.max_health = 100.0f;
  stats.crit_chance = 0.0f;
  stats.crit_damage = 1.5f;
  stats.cached_area_level = 1;
  stats.damage_multipliers[0] = 1.0f;
  return entity;
}

entt::entity CreateCastablePlayer(entt::registry &registry) {
  const auto player = registry.create();
  registry.emplace<Position>(player, 0.0f, 0.0f);
  auto &active = registry.emplace<ActiveSkillsComponent>(player);
  active.slots[0].id = 1;
  active.slots[0].current_charges = 1;
  active.specialized_slots[0].skill_id = 1;
  registry.emplace<CombatStats>(player).mana = 100.0f;
  SkillSystem::RebakeSkillProfiles(registry, player);
  return player;
}

TriggerRule MakeRule(const uint32_t rule_id, const TriggerSourceKind source_kind,
                     const uint32_t source_id) {
  TriggerRule rule;
  rule.rule_id = rule_id;
  rule.source_kind = source_kind;
  rule.source_id = source_id;
  return rule;
}

} // namespace

TEST_CASE("[Unit] SkillStatus - POD layout and flag helpers") {
  static_assert(std::is_trivially_copyable_v<SkillStatusInstance>);
  static_assert(std::is_standard_layout_v<SkillStatusInstance>);
  static_assert(std::is_trivially_copyable_v<SkillStatusComponent>);
  static_assert(std::is_standard_layout_v<SkillStatusComponent>);
  static_assert(std::is_same_v<std::underlying_type_t<StatusFlags>, uint32_t>);
  static_assert(SkillStatusComponent::kMaxStatuses == 32);
  static_assert(SkillStatusComponent::kMinStatusSkillId == 3000);
  static_assert(SkillStatusComponent::kMaxStatusSkillId == 3999);

  SkillStatusInstance instance;
  CHECK(instance.status_skill_id == 0u);
  CHECK(instance.source_kind == TriggerSourceKind::None);
  CHECK(instance.caster == entt::null);
  CHECK(instance.duration < 0.0f);
  CHECK(instance.remaining < 0.0f);
  CHECK(instance.IsPermanent());

  const StatusFlags combined =
      StatusFlags::IsDebuff | StatusFlags::Root | StatusFlags::Silence;
  const uint32_t mask = ToStatusFlagsMask(combined);
  CHECK(mask == ((1u << 0) | (1u << 2) | (1u << 3)));
  CHECK(HasStatusFlag(mask, StatusFlags::IsDebuff));
  CHECK(HasStatusFlag(mask, StatusFlags::Root));
  CHECK_FALSE(HasStatusFlag(mask, StatusFlags::Invulnerable));
  CHECK((ToStatusFlagsMask(StatusFlags::IsAuraChild) & (1u << 1)) != 0u);
  CHECK((ToStatusFlagsMask(StatusFlags::CannotCrit) & (1u << 5)) != 0u);

  SkillStatusComponent component;
  CHECK(component.ClampedCount() == 0);
  component.instances[0].status_skill_id = 3001;
  component.count = 1;
  REQUIRE(component.FindById(3001) != nullptr);
  CHECK(component.FindById(3999) == nullptr);
  CHECK(component.RemoveAt(0));
  CHECK(component.count == 0);
  CHECK_FALSE(component.RemoveAt(0));
  CHECK(SkillStatusService::IsValidStatusSkillId(3000));
  CHECK(SkillStatusService::IsValidStatusSkillId(3999));
  CHECK_FALSE(SkillStatusService::IsValidStatusSkillId(2999));
  CHECK_FALSE(SkillStatusService::IsValidStatusSkillId(4000));
}

TEST_CASE("[Unit] SkillStatus - ApplyStatus stack policies") {
  entt::registry registry;
  const auto target = registry.create();

  SUBCASE("RefreshOnly keeps existing stacks and refreshes metadata") {
    auto params = MakeStatusParams(3001, StatusStackPolicy::RefreshOnly);
    params.stacks = 2;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    CHECK(registry.any_of<StatsDirty>(target));
    registry.clear<StatsDirty>();

    auto refreshed = MakeStatusParams(3001, StatusStackPolicy::RefreshOnly);
    refreshed.stacks = 4;
    refreshed.max_stacks = 5;
    refreshed.duration = 20.0f;
    refreshed.remaining = 7.0f;
    refreshed.source_id = 101u;
    refreshed.status_flags = ToStatusFlagsMask(StatusFlags::Root);
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, refreshed));
    CHECK(registry.any_of<StatsDirty>(target));

    const auto &component = registry.get<SkillStatusComponent>(target);
    REQUIRE(component.count == 1);
    const auto &inst = component.instances[0];
    CHECK(inst.stacks == 2);
    CHECK(inst.duration == doctest::Approx(20.0f));
    CHECK(inst.remaining == doctest::Approx(7.0f));
    CHECK(inst.source_id == 101u);
    CHECK(inst.HasFlag(StatusFlags::Root));
    CHECK_FALSE(inst.HasFlag(StatusFlags::IsDebuff));
  }

  SUBCASE("AddStackAndRefresh stacks up to max_stacks and refreshes") {
    auto params =
        MakeStatusParams(3002, StatusStackPolicy::AddStackAndRefresh);
    params.stacks = 2;
    params.max_stacks = 5;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));

    params.stacks = 2;
    params.duration = 30.0f;
    params.remaining = 30.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    CHECK(SkillStatusService::GetStacks(registry, target, 3002) == 4);
    const auto *inst = registry.get<SkillStatusComponent>(target).FindById(3002);
    REQUIRE(inst != nullptr);
    CHECK(inst->remaining == doctest::Approx(30.0f));

    params.stacks = 2;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    CHECK(SkillStatusService::GetStacks(registry, target, 3002) == 5);
    CHECK(registry.get<SkillStatusComponent>(target).count == 1);
  }

  SUBCASE("ReplaceIfStronger rejects weaker and replaces stronger") {
    auto params =
        MakeStatusParams(3003, StatusStackPolicy::ReplaceIfStronger);
    params.stacks = 3;
    params.max_stacks = 5;
    params.duration = 10.0f;
    params.remaining = 10.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    registry.clear<StatsDirty>();

    auto weaker = params;
    weaker.stacks = 2;
    weaker.remaining = 100.0f;
    CHECK_FALSE(SkillStatusService::ApplyStatus(registry, target, weaker));
    CHECK_FALSE(registry.any_of<StatsDirty>(target));
    CHECK(SkillStatusService::GetStacks(registry, target, 3003) == 3);
    CHECK(registry.get<SkillStatusComponent>(target).FindById(3003)->remaining ==
          doctest::Approx(10.0f));

    auto stronger = params;
    stronger.stacks = 4;
    stronger.duration = 20.0f;
    stronger.remaining = 20.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, stronger));
    CHECK(registry.any_of<StatsDirty>(target));
    const auto *inst =
        registry.get<SkillStatusComponent>(target).FindById(3003);
    REQUIRE(inst != nullptr);
    CHECK(inst->stacks == 4);
    CHECK(inst->duration == doctest::Approx(20.0f));
  }

  SUBCASE("IndependentBySource matches the four-field key") {
    const auto caster_a = registry.create();
    const auto caster_b = registry.create();

    auto base =
        MakeStatusParams(3004, StatusStackPolicy::IndependentBySource);
    base.stacks = 2;
    base.max_stacks = 3;
    base.caster = caster_a;
    base.source_kind = TriggerSourceKind::SkillSpec;
    base.source_id = 100u;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, base));

    // 四元组中 source_id 不同：新增。
    auto other_source_id = base;
    other_source_id.source_id = 101u;
    other_source_id.stacks = 1;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, other_source_id));
    CHECK(registry.get<SkillStatusComponent>(target).count == 2);

    // source_kind 不同：新增。
    auto other_source_kind = base;
    other_source_kind.source_kind = TriggerSourceKind::Equipment;
    other_source_kind.stacks = 1;
    REQUIRE(
        SkillStatusService::ApplyStatus(registry, target, other_source_kind));
    CHECK(registry.get<SkillStatusComponent>(target).count == 3);

    // caster 不同：新增。
    auto other_caster = base;
    other_caster.caster = caster_b;
    other_caster.stacks = 1;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, other_caster));
    CHECK(registry.get<SkillStatusComponent>(target).count == 4);

    // 相同四元组：复用并刷新，不新增槽位。
    registry.clear<StatsDirty>();
    auto same_key = base;
    same_key.stacks = 3;
    same_key.remaining = 25.0f;
    same_key.duration = 25.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, same_key));
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK(registry.get<SkillStatusComponent>(target).count == 4);
    CHECK(SkillStatusService::GetStacks(registry, target, 3004) == 1 + 1 + 1 + 3);
    const auto *inst = registry.get<SkillStatusComponent>(target).FindBySource(
        3004, TriggerSourceKind::SkillSpec, 100u, caster_a);
    REQUIRE(inst != nullptr);
    CHECK(inst->remaining == doctest::Approx(25.0f));
    CHECK(inst->stacks == 3);
  }

  SUBCASE("Invalid target or invalid status ID is rejected") {
    auto invalid_id = MakeStatusParams(2999);
    CHECK_FALSE(SkillStatusService::ApplyStatus(registry, target, invalid_id));
    CHECK_FALSE(registry.any_of<SkillStatusComponent>(target));
    CHECK_FALSE(
        SkillStatusService::ApplyStatus(registry, entt::null, MakeStatusParams(3005)));
    CHECK_FALSE(registry.any_of<StatsDirty>(target));
  }
}

TEST_CASE("[Unit] SkillStatus - 32 slot capacity rejects 33rd entry") {
  LoggerScope logger;
  entt::registry registry;
  const auto target = registry.create();

  for (uint32_t id = 3000; id < 3000 + SkillStatusComponent::kMaxStatuses;
       ++id) {
    auto params = MakeStatusParams(id);
    params.duration = -1.0f;
    params.remaining = -1.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
  }
  REQUIRE(registry.get<SkillStatusComponent>(target).count == 32);
  registry.clear<StatsDirty>();

  auto overflow = MakeStatusParams(3032);
  CHECK_FALSE(SkillStatusService::ApplyStatus(registry, target, overflow));
  CHECK_FALSE(registry.any_of<StatsDirty>(target));
  CHECK(registry.get<SkillStatusComponent>(target).count == 32);
  CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3032));
  CHECK(SkillStatusService::GetStacks(registry, target, 3000) == 1);

  // 满槽仍允许刷新既有条目。
  auto existing = MakeStatusParams(3000);
  existing.remaining = 2.0f;
  REQUIRE(SkillStatusService::ApplyStatus(registry, target, existing));
  CHECK(registry.any_of<StatsDirty>(target));
  CHECK(registry.get<SkillStatusComponent>(target).count == 32);
  CHECK(registry.get<SkillStatusComponent>(target).FindById(3000)->remaining ==
        doctest::Approx(2.0f));
}

TEST_CASE("[Unit] SkillStatus - ModifyStacks ConsumeStacks RemoveById and RemoveBySource") {
  entt::registry registry;
  const auto target = registry.create();

  SUBCASE("ModifyStacks clamps to max and removes at zero") {
    auto params = MakeStatusParams(3100, StatusStackPolicy::RefreshOnly);
    params.stacks = 2;
    params.max_stacks = 5;
    params.duration = -1.0f;
    params.remaining = -1.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    registry.clear<StatsDirty>();

    REQUIRE(SkillStatusService::ModifyStacks(registry, target, 3100, 10));
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK(SkillStatusService::GetStacks(registry, target, 3100) == 5);
    registry.clear<StatsDirty>();
    CHECK_FALSE(SkillStatusService::ModifyStacks(registry, target, 3100, 1));
    CHECK_FALSE(registry.any_of<StatsDirty>(target));

    REQUIRE(SkillStatusService::ModifyStacks(registry, target, 3100, -10));
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK(SkillStatusService::GetStacks(registry, target, 3100) == 0);
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3100));
    CHECK(registry.get<SkillStatusComponent>(target).count == 0);
    registry.clear<StatsDirty>();
    CHECK_FALSE(SkillStatusService::ModifyStacks(registry, target, 3100, 1));
    CHECK_FALSE(registry.any_of<StatsDirty>(target));
  }

  SUBCASE("ConsumeStacks checks total, consumes across instances, removes at zero") {
    auto params =
        MakeStatusParams(3101, StatusStackPolicy::IndependentBySource);
    params.stacks = 2;
    params.max_stacks = 5;
    params.source_id = 1u;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    params.source_id = 2u;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    REQUIRE(SkillStatusService::GetStacks(registry, target, 3101) == 4);
    registry.clear<StatsDirty>();

    CHECK_FALSE(SkillStatusService::ConsumeStacks(registry, target, 3101, 5));
    CHECK_FALSE(registry.any_of<StatsDirty>(target));
    CHECK(SkillStatusService::GetStacks(registry, target, 3101) == 4);

    REQUIRE(SkillStatusService::ConsumeStacks(registry, target, 3101, 3));
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK(SkillStatusService::GetStacks(registry, target, 3101) == 1);
    CHECK(registry.get<SkillStatusComponent>(target).count == 1);
    registry.clear<StatsDirty>();

    REQUIRE(SkillStatusService::ConsumeStacks(registry, target, 3101, 1));
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK(SkillStatusService::GetStacks(registry, target, 3101) == 0);
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3101));
    registry.clear<StatsDirty>();
    CHECK_FALSE(SkillStatusService::ConsumeStacks(registry, target, 3101, 1));
    CHECK_FALSE(registry.any_of<StatsDirty>(target));
  }

  SUBCASE("RemoveById and RemoveBySource clear matching entries and mark dirty") {
    auto a = MakeStatusParams(3200, StatusStackPolicy::IndependentBySource);
    a.source_kind = TriggerSourceKind::SkillSpec;
    a.source_id = 77u;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, a));

    auto b = MakeStatusParams(3200, StatusStackPolicy::IndependentBySource);
    b.source_kind = TriggerSourceKind::Equipment;
    b.source_id = 77u;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, b));

    auto c = MakeStatusParams(3201, StatusStackPolicy::IndependentBySource);
    c.source_kind = TriggerSourceKind::SkillSpec;
    c.source_id = 77u;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, c));

    auto d = MakeStatusParams(3202, StatusStackPolicy::IndependentBySource);
    d.source_kind = TriggerSourceKind::SkillSpec;
    d.source_id = 88u;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, d));
    REQUIRE(registry.get<SkillStatusComponent>(target).count == 4);

    registry.clear<StatsDirty>();
    REQUIRE(
        SkillStatusService::RemoveBySource(registry, target,
                                           TriggerSourceKind::SkillSpec, 77u));
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK(registry.get<SkillStatusComponent>(target).count == 2);
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3201));
    CHECK_FALSE(registry.get<SkillStatusComponent>(target).FindBySource(
        3200, TriggerSourceKind::SkillSpec, 77u, entt::null));
    CHECK(registry.get<SkillStatusComponent>(target).FindBySource(
        3200, TriggerSourceKind::Equipment, 77u, entt::null) != nullptr);
    CHECK(SkillStatusService::HasStatus(registry, target, 3202));

    registry.clear<StatsDirty>();
    REQUIRE(SkillStatusService::RemoveById(registry, target, 3200));
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK(registry.get<SkillStatusComponent>(target).count == 1);
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3200));
    registry.clear<StatsDirty>();
    CHECK_FALSE(SkillStatusService::RemoveById(registry, target, 3200));
    CHECK_FALSE(SkillStatusService::RemoveBySource(
        registry, target, TriggerSourceKind::SkillSpec, 999u));
    CHECK_FALSE(registry.any_of<StatsDirty>(target));
  }

  SUBCASE("Tick counts down timed statuses and removes expired only") {
    auto timed = MakeStatusParams(3300);
    timed.duration = 2.0f;
    timed.remaining = 2.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, timed));
    auto permanent = MakeStatusParams(3301);
    permanent.duration = -1.0f;
    permanent.remaining = -1.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, permanent));
    registry.clear<StatsDirty>();

    SkillStatusService::Tick(registry, 0.5f);
    CHECK_FALSE(registry.any_of<StatsDirty>(target));
    const auto *timed_inst =
        registry.get<SkillStatusComponent>(target).FindById(3300);
    REQUIRE(timed_inst != nullptr);
    CHECK(timed_inst->remaining == doctest::Approx(1.5f));

    SkillStatusService::Tick(registry, 2.0f);
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3300));
    CHECK(SkillStatusService::HasStatus(registry, target, 3301));
  }
}

TEST_CASE("[Unit] StatusSkillRegistry - valid fixture parses all fields") {
  TestSetupScope scope;
  StatusSkillRegistry &status_registry = StatusSkillRegistry::Get();
  status_registry.Clear();
  const std::string path =
      WriteTempStatusJson("valid", kValidStatusSkillsJson);
  REQUIRE(status_registry.LoadFromJson(path));
  CHECK(status_registry.Size() == 3);

  const StatusSkillDef *aegis = status_registry.Get(3003);
  REQUIRE(aegis != nullptr);
  CHECK(aegis->id == 3003u);
  CHECK(aegis->key == "holy_aegis");
  CHECK(aegis->name_key == "status.holy_aegis.name");
  CHECK(aegis->category == "defense");
  CHECK_FALSE(aegis->is_debuff);
  CHECK(aegis->default_duration == doctest::Approx(8.0f));
  CHECK(aegis->max_stacks == 1);
  CHECK(aegis->stack_policy == StatusStackPolicy::IndependentBySource);
  CHECK(aegis->HasFlag(StatusFlags::Invulnerable));
  CHECK(aegis->HasFlag(StatusFlags::CannotCrit));
  CHECK_FALSE(aegis->HasFlag(StatusFlags::IsDebuff));
  CHECK(aegis->modifier_record_ids == std::vector<uint32_t>{501u, 502u});
  REQUIRE(aegis->mechanisms.size() == 1);
  const StatusMechanismDef &mech = aegis->mechanisms[0];
  CHECK(mech.mechanism_id == 1u);
  CHECK(mech.kind == StatusMechanismKind::AuraEmitter);
  CHECK(mech.require_stationary);
  CHECK(mech.interval == doctest::Approx(1.5f));
  CHECK(mech.decay_delay == doctest::Approx(2.0f));
  CHECK(mech.max_stacks == 3);
  CHECK(mech.target_status_skill_id == 3004u);
  CHECK(mech.radius == doctest::Approx(250.0f));
  CHECK(mech.target_mode == StatusMechanismTargetMode::SelfAndAllies);
  CHECK(mech.faction == StatusMechanismFaction::Player);

  const StatusSkillDef *last_stand = status_registry.Get(3004);
  REQUIRE(last_stand != nullptr);
  CHECK(last_stand->on_expire_skill_id == 91012u);
  CHECK(last_stand->HasFlag(StatusFlags::IsAuraChild));
  REQUIRE(last_stand->triggers.size() == 1);
  const StatusTriggerDef &trigger = last_stand->triggers[0];
  CHECK(trigger.rule_id == 4001u);
  CHECK(trigger.action_kind == TriggerActionKind::InterceptLethal);
  CHECK(trigger.listen_event == CombatEventType::Count);
  CHECK(trigger.internal_cooldown == doctest::Approx(10.0f));
  CHECK(trigger.restore_hp_pct == doctest::Approx(0.25f));
  CHECK(trigger.required_status_skill_id == 3004u);
  CHECK(trigger.source_kind == TriggerSourceKind::StatusSkill);
  CHECK(trigger.source_id == 3004u);

  const StatusSkillDef *debuff = status_registry.Get(3010);
  REQUIRE(debuff != nullptr);
  CHECK(debuff->HasFlag(StatusFlags::IsDebuff));
  CHECK(debuff->HasFlag(StatusFlags::Root));
  CHECK(debuff->max_stacks == 1);

  CHECK(status_registry.Get(3011) == nullptr);
}

TEST_CASE("[Unit] StatusSkillRegistry - rejects invalid data transactionally") {
  TestSetupScope scope;
  StatusSkillRegistry &status_registry = StatusSkillRegistry::Get();
  status_registry.Clear();
  REQUIRE(status_registry.LoadFromJson(
      WriteTempStatusJson("base", kValidStatusSkillsJson)));
  REQUIRE(status_registry.Size() == 3);

  auto expect_rejected = [&](const std::string &name,
                             const std::string &content) {
    CHECK_FALSE(status_registry.LoadFromJson(WriteTempStatusJson(name, content)));
    // 事务语义：旧注册表完整保留。
    CHECK(status_registry.Size() == 3);
    CHECK(status_registry.Get(3003) != nullptr);
    CHECK(status_registry.Get(3004) != nullptr);
  };

  expect_rejected("out_of_range_low",
                  R"({"schema_version":1,"status_skills":[{"id":2999,"key":"x"}]})");
  expect_rejected("out_of_range_high",
                  R"({"schema_version":1,"status_skills":[{"id":4000,"key":"x"}]})");
  expect_rejected(
      "duplicate",
      R"({"schema_version":1,"status_skills":[{"id":3020,"key":"a"},{"id":3020,"key":"b"}]})");
  expect_rejected("invalid_json", "{ this is not json");
  expect_rejected("missing_key",
                  R"({"schema_version":1,"status_skills":[{"id":3021}]})");
  expect_rejected("missing_version",
                  R"({"status_skills":[{"id":3022,"key":"x"}]})");
  expect_rejected("missing_list", R"({"schema_version":1})");
  expect_rejected(
      "bad_modifier_ids",
      R"({"schema_version":1,"status_skills":[{"id":3023,"key":"x","modifier_record_ids":["bad"]}]})");

  CHECK_FALSE(status_registry.LoadFromJson(
      (std::filesystem::temp_directory_path() / "nmd_missing_status_file.json")
          .string()));
  CHECK(status_registry.Size() == 3);

  status_registry.Clear();
  CHECK(status_registry.Empty());
  CHECK(status_registry.Get(3003) == nullptr);
}

TEST_CASE("[Unit] SkillStatusService Ticks - invalid caster and permanent safety") {
  TestSetupScope scope;
  entt::registry registry;

  SUBCASE("invalid caster clears caster and keeps independent status alive") {
    const auto caster = registry.create();
    const auto target = registry.create();
    auto params = MakeStatusParams(3300);
    params.caster = caster;
    params.duration = 5.0f;
    params.remaining = 5.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    registry.destroy(caster);
    registry.clear<StatsDirty>();

    SkillStatusService::Tick(registry, 0.5f);
    CHECK(registry.any_of<StatsDirty>(target));
    const auto *inst =
        registry.get<SkillStatusComponent>(target).FindById(3300);
    REQUIRE(inst != nullptr);
    CHECK(inst->caster == entt::null);
    CHECK(inst->remaining == doctest::Approx(4.5f));
  }

  SUBCASE("invalid caster removes aura child and cleans status-sourced rules") {
    const auto caster = registry.create();
    const auto target = registry.create();
    auto params = MakeStatusParams(3004);
    params.caster = caster;
    params.status_flags =
        ToStatusFlagsMask(StatusFlags::IsAuraChild) |
        ToStatusFlagsMask(StatusFlags::IsDebuff);
    params.duration = 10.0f;
    params.remaining = 10.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    auto &rules = registry.emplace<TriggerRuleComponent>(target);
    rules.AddRule(MakeRule(5001, TriggerSourceKind::StatusSkill, 3004));
    rules.AddRule(MakeRule(5002, TriggerSourceKind::SkillSpec, 3004));
    rules.AddRule(MakeRule(5003, TriggerSourceKind::StatusSkill, 3999));
    registry.destroy(caster);
    registry.clear<StatsDirty>();

    SkillStatusService::Tick(registry, 0.1f);
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3004));
    CHECK_FALSE(rules.HasRule(5001));
    CHECK(rules.HasRule(5002));
    CHECK(rules.HasRule(5003));
    CHECK(rules.rule_count == 2);
  }

  SUBCASE("permanent status never decays and non-positive dt is safe") {
    const auto target = registry.create();
    auto params = MakeStatusParams(3301);
    params.duration = -1.0f;
    params.remaining = -1.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    registry.clear<StatsDirty>();

    SkillStatusService::Tick(registry, 0.0f);
    SkillStatusService::Tick(registry, -5.0f);
    SkillStatusService::Tick(registry, std::numeric_limits<float>::quiet_NaN());
    CHECK_FALSE(registry.any_of<StatsDirty>(target));
    const auto *inst =
        registry.get<SkillStatusComponent>(target).FindById(3301);
    REQUIRE(inst != nullptr);
    CHECK(inst->remaining < 0.0f);
    CHECK(inst->IsPermanent());
  }

  SUBCASE("destroyed caster does not affect an unrelated target's status") {
    const auto caster = registry.create();
    const auto target = registry.create();
    auto params = MakeStatusParams(3302);
    params.caster = entt::null;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    registry.destroy(caster);
    SkillStatusService::Tick(registry, 0.25f);
    CHECK(SkillStatusService::HasStatus(registry, target, 3302));
  }
}

TEST_CASE("[Unit] SkillStatusService Ticks - Phase B trigger and atomic cleanup") {
  TestSetupScope scope;
  entt::registry registry;

  SUBCASE("on_expire_skill_id triggers TriggerCast outside the view at depth 1") {
    SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
    REQUIRE_FALSE(SkillRegistry::Get().GetAllSkills().empty());
    const uint32_t expire_skill = SkillRegistry::Get().GetAllSkills().begin()->first;

    StatusSkillRegistry::Get().Clear();
    const std::string json =
        R"({"schema_version":1,"status_skills":[{"id":3004,"key":"expire_fixture","default_duration":1.0,"on_expire_skill_id":)" +
        std::to_string(expire_skill) + R"(}]})";
    REQUIRE(StatusSkillRegistry::Get().LoadFromJson(
        WriteTempStatusJson("expire", json)));

    const auto target = registry.create();
    registry.emplace<Position>(target, 42.0f, 24.0f);
    auto params = MakeStatusParams(3004);
    params.duration = 1.0f;
    params.remaining = 1.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    registry.clear<StatsDirty>();

    SkillStatusService::Tick(registry, 2.0f);
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3004));
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK_FALSE(registry.any_of<SkillExecution>(target));

    int exec_count = 0;
    for (const auto exec_entity : registry.view<SkillExecution>()) {
      const auto &exec = registry.get<SkillExecution>(exec_entity);
      if (exec.owner == target) {
        ++exec_count;
        CHECK(exec.skill_id == expire_skill);
        CHECK(exec.trigger_depth == 1);
        CHECK(exec.target_pos.x == doctest::Approx(42.0f));
        CHECK(exec.target_pos.y == doctest::Approx(24.0f));
      }
    }
    CHECK(exec_count == 1);
  }

  SUBCASE("AtomicCleanupStatus removes all matching instances and status rules") {
    const auto target = registry.create();
    auto first = MakeStatusParams(3004);
    first.caster = entt::null;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, first));
    auto second = MakeStatusParams(3004);
    second.source_kind = TriggerSourceKind::Equipment;
    second.source_id = 88u;
    second.caster = entt::null;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, second));
    auto other = MakeStatusParams(3005);
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, other));

    auto &rules = registry.emplace<TriggerRuleComponent>(target);
    rules.AddRule(MakeRule(6001, TriggerSourceKind::StatusSkill, 3004));
    rules.AddRule(MakeRule(6002, TriggerSourceKind::StatusSkill, 3005));
    rules.AddRule(MakeRule(6003, TriggerSourceKind::SkillSpec, 3004));
    registry.clear<StatsDirty>();

    SkillStatusService::AtomicCleanupStatus(registry, target, 3004);
    CHECK(registry.any_of<StatsDirty>(target));
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3004));
    CHECK(SkillStatusService::HasStatus(registry, target, 3005));
    CHECK(registry.get<SkillStatusComponent>(target).count == 1);
    CHECK_FALSE(rules.HasRule(6001));
    CHECK(rules.HasRule(6002));
    CHECK(rules.HasRule(6003));
    CHECK(rules.rule_count == 2);
  }
}

TEST_CASE("[Unit] SkillStatusService Ticks - pending event queue overflow is safe") {
  TestSetupScope scope;
  entt::registry registry;
  // 129 个同时到期状态超出 128 栈缓冲，验证溢出路径不越界且槽位全部移除。
  for (int i = 0; i < 129; ++i) {
    const auto target = registry.create();
    auto params = MakeStatusParams(3400);
    params.duration = 0.5f;
    params.remaining = 0.5f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
  }
  SkillStatusService::Tick(registry, 1.0f);
  std::size_t remaining = 0;
  for (const auto entity : registry.view<SkillStatusComponent>()) {
    remaining += registry.get<SkillStatusComponent>(entity).count;
  }
  CHECK(remaining == 0u);
}

TEST_CASE("[Unit] SkillStatus Root - EffectSystem aggregates legacy and status") {
  TestSetupScope scope;
  entt::registry registry;
  const auto player = registry.create();
  registry.emplace<PlayerTag>(player);
  auto &stats = registry.emplace<PlayerStats>(player);
  auto &effects = registry.emplace<ActiveEffectsComponent>(player);

  BuffEffect legacy_root;
  legacy_root.id = "legacy_root";
  legacy_root.name = "legacy_root";
  legacy_root.type = BuffType::Root;
  legacy_root.duration = 10.0f;
  legacy_root.remaining = 10.0f;

  auto status_root = MakeStatusParams(3500);
  status_root.status_flags = ToStatusFlagsMask(StatusFlags::Root);
  status_root.duration = 10.0f;
  status_root.remaining = 10.0f;

  // 均无。
  systems::EffectSystem::update(registry, 0.1f);
  CHECK_FALSE(stats.isRooted);

  // 仅 legacy。
  effects.AddOrRefresh(legacy_root);
  systems::EffectSystem::update(registry, 0.1f);
  CHECK(stats.isRooted);

  // 叠加 SkillStatus 后移除 legacy 仍保持。
  REQUIRE(SkillStatusService::ApplyStatus(registry, player, status_root));
  effects.Remove("legacy_root");
  systems::EffectSystem::update(registry, 0.1f);
  CHECK(stats.isRooted);

  // 仅 legacy。
  REQUIRE(SkillStatusService::RemoveById(registry, player, 3500));
  effects.AddOrRefresh(legacy_root);
  systems::EffectSystem::update(registry, 0.1f);
  CHECK(stats.isRooted);

  // Smoke: 仅 SkillStatus 且无 ActiveEffectsComponent 时也能同步。
  const auto player2 = registry.create();
  registry.emplace<PlayerTag>(player2);
  auto &stats2 = registry.emplace<PlayerStats>(player2);
  REQUIRE(SkillStatusService::ApplyStatus(registry, player2, status_root));
  systems::EffectSystem::update(registry, 0.1f);
  CHECK(stats2.isRooted);

  // 到期移除后恢复。
  effects.Remove("legacy_root");
  REQUIRE(SkillStatusService::RemoveById(registry, player2, 3500));
  systems::EffectSystem::update(registry, 0.1f);
  CHECK_FALSE(stats.isRooted);
  CHECK_FALSE(stats2.isRooted);
}

TEST_CASE("[Unit] SkillStatus Silence - TryCast is rejected without side effects") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE(SkillRegistry::Get().GetSkill(1) != nullptr);
  SkillBehaviorRegistry::Initialize();
  REQUIRE(ReloadModifierRuntimeFromAsset());
  entt::registry registry;

  auto silence = MakeStatusParams(3600);
  silence.status_flags = ToStatusFlagsMask(StatusFlags::Silence);
  silence.duration = 10.0f;
  silence.remaining = 10.0f;

  SUBCASE("silenced entity cannot cast and loses no resources") {
    const auto player = CreateCastablePlayer(registry);
    REQUIRE(SkillStatusService::ApplyStatus(registry, player, silence));
    auto &stats = registry.get<CombatStats>(player);
    const float mana_before = stats.mana;
    const int charges_before =
        registry.get<ActiveSkillsComponent>(player).slots[0].current_charges;
    registry.clear<StatsDirty>();

    CHECK_FALSE(SkillSystem::TryCast(registry, player, 0));
    CHECK(stats.mana == doctest::Approx(mana_before));
    CHECK(registry.get<ActiveSkillsComponent>(player).slots[0].current_charges ==
          charges_before);
    CHECK_FALSE(registry.any_of<SkillExecution>(player));
    CHECK_FALSE(registry.any_of<StatsDirty>(player));

    // 移除沉默后恢复施法。
    REQUIRE(SkillStatusService::RemoveById(registry, player, 3600));
    REQUIRE(SkillSystem::TryCast(registry, player, 0));
    CHECK(stats.mana < mana_before);
    CHECK(registry.any_of<SkillExecution>(player));
  }

  SUBCASE("another entity is not affected and non-silenced path works") {
    const auto player = CreateCastablePlayer(registry);
    const auto other = CreateCastablePlayer(registry);
    REQUIRE(SkillStatusService::ApplyStatus(registry, player, silence));
    CHECK_FALSE(SkillSystem::TryCast(registry, player, 0));
    CHECK(SkillSystem::TryCast(registry, other, 0));
    CHECK(registry.any_of<SkillExecution>(other));
    CHECK_FALSE(registry.any_of<SkillExecution>(player));
  }
}

TEST_CASE("[Unit] SkillStatus Invulnerable - blocks damage and restores on removal") {
  TestSetupScope scope;
  entt::registry registry;
  const auto attacker = CreateCombatant(registry);
  const auto defender = CreateCombatant(registry);

  DamageRequest request;
  request.attacker = attacker;
  request.defender = defender;
  request.skill_id = 0;
  request.base_pool.Add(Tag::Physical, 50.0f);
  request.additional_tags = Tag::Melee | Tag::Hit;
  request.dispatch_damage_events = false;

  auto invuln = MakeStatusParams(3700);
  invuln.status_flags = ToStatusFlagsMask(StatusFlags::Invulnerable);
  invuln.duration = 10.0f;
  invuln.remaining = 10.0f;

  CHECK_FALSE(damage::EvaluateInvulnerability(registry, defender, false).blocked);
  CHECK(DamagePipeline::Calculate(registry, request).total_damage > 0.0f);

  REQUIRE(SkillStatusService::ApplyStatus(registry, defender, invuln));
  CHECK(damage::EvaluateInvulnerability(registry, defender, false).blocked);
  // 模拟路径保持“不拦截”契约。
  CHECK_FALSE(damage::EvaluateInvulnerability(registry, defender, true).blocked);
  const DamageResult blocked = DamagePipeline::Calculate(registry, request);
  CHECK(blocked.total_damage == doctest::Approx(0.0f));

  DamageRequest sim_request = request;
  sim_request.is_simulation = true;
  CHECK(DamagePipeline::Calculate(registry, sim_request).total_damage > 0.0f);

  REQUIRE(SkillStatusService::RemoveById(registry, defender, 3700));
  CHECK_FALSE(damage::EvaluateInvulnerability(registry, defender, false).blocked);
  CHECK(DamagePipeline::Calculate(registry, request).total_damage > 0.0f);

  // 保留 InvulnerableComponent 兼容：无状态组件时仍拦截。
  registry.emplace<InvulnerableComponent>(defender);
  CHECK(damage::EvaluateInvulnerability(registry, defender, false).blocked);
  CHECK(DamagePipeline::Calculate(registry, request).total_damage ==
        doctest::Approx(0.0f));
}

TEST_CASE("[Unit] SkillStatus CannotCrit - 100 percent and forced crit are suppressed") {
  TestSetupScope scope;
  entt::registry registry;
  const auto attacker = CreateCombatant(registry);
  const auto defender = CreateCombatant(registry);

  auto no_crit = MakeStatusParams(3800);
  no_crit.status_flags = ToStatusFlagsMask(StatusFlags::CannotCrit);
  no_crit.duration = 10.0f;
  no_crit.remaining = 10.0f;

  SUBCASE("100 percent crit chance from payload") {
    DamageRequest request;
    request.attacker = attacker;
    request.defender = defender;
    request.skill_id = 0;
    request.base_pool.Add(Tag::Physical, 50.0f);
    request.additional_tags = Tag::Melee | Tag::Hit;
    request.dispatch_damage_events = false;
    DamagePayloadContext ctx;
    ctx.crit_chance = 1.0f;
    ctx.crit_multiplier = 2.0f;
    ctx.effective_tags = Tag::Melee | Tag::Hit;
    request.payload_context = ctx;

    const DamageResult normal = DamagePipeline::Calculate(registry, request);
    CHECK(normal.is_crit);
    const float crit_damage = normal.total_damage;
    CHECK(crit_damage > 50.0f);

    REQUIRE(SkillStatusService::ApplyStatus(registry, defender, no_crit));
    const DamageResult suppressed = DamagePipeline::Calculate(registry, request);
    CHECK_FALSE(suppressed.is_crit);
    CHECK(suppressed.total_damage < crit_damage);
    CHECK(suppressed.total_damage == doctest::Approx(50.0f).epsilon(0.001f));

    // 模拟路径期望暴击同样被压制（is_crit 不置位）。
    DamageRequest sim = request;
    sim.is_simulation = true;
    const DamageResult sim_result = DamagePipeline::Calculate(registry, sim);
    CHECK_FALSE(sim_result.is_crit);
    CHECK(sim_result.total_damage == doctest::Approx(50.0f).epsilon(0.001f));

    REQUIRE(SkillStatusService::RemoveById(registry, defender, 3800));
    const DamageResult restored = DamagePipeline::Calculate(registry, request);
    CHECK(restored.is_crit);
    CHECK(restored.total_damage == doctest::Approx(crit_damage));
  }

  SUBCASE("forced Critical tag is also suppressed") {
    DamageRequest request;
    request.attacker = attacker;
    request.defender = defender;
    request.skill_id = 0;
    request.base_pool.Add(Tag::Physical, 50.0f);
    request.additional_tags = Tag::Melee | Tag::Hit | Tag::Critical;
    request.dispatch_damage_events = false;
    const DamagePayloadContext ctx{};
    request.payload_context = ctx;

    const DamageResult normal = DamagePipeline::Calculate(registry, request);
    CHECK(normal.is_crit);

    REQUIRE(SkillStatusService::ApplyStatus(registry, defender, no_crit));
    const DamageResult suppressed = DamagePipeline::Calculate(registry, request);
    CHECK_FALSE(suppressed.is_crit);
    CHECK(suppressed.total_damage == doctest::Approx(50.0f).epsilon(0.001f));
  }
}

TEST_CASE("[Unit] SkillStatus EffectSystem Tick - counts down once and runs expiry phase") {
  TestSetupScope scope;
  entt::registry registry;

  SUBCASE("EffectSystem::update decrements remaining exactly once per frame") {
    const auto target = registry.create();
    auto permanent = MakeStatusParams(3301);
    permanent.source_kind = TriggerSourceKind::Equipment;
    permanent.source_id = 7u;
    permanent.duration = -1.0f;
    permanent.remaining = -1.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, permanent));
    auto timed = MakeStatusParams(3300);
    timed.source_kind = TriggerSourceKind::Equipment;
    timed.source_id = 8u;
    timed.duration = 1.0f;
    timed.remaining = 1.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, timed));
    registry.clear<StatsDirty>();

    systems::EffectSystem::update(registry, 0.25f);
    const SkillStatusInstance *inst =
        registry.get<SkillStatusComponent>(target).FindById(3300);
    REQUIRE(inst != nullptr);
    CHECK(inst->remaining == doctest::Approx(0.75f));
    CHECK_FALSE(registry.any_of<StatsDirty>(target));
    const SkillStatusInstance *perm =
        registry.get<SkillStatusComponent>(target).FindById(3301);
    REQUIRE(perm != nullptr);
    CHECK(perm->IsPermanent());
    CHECK(perm->remaining < 0.0f);
  }

  SUBCASE("expiry through EffectSystem sets StatsDirty and triggers on_expire cast") {
    SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
    REQUIRE_FALSE(SkillRegistry::Get().GetAllSkills().empty());
    const uint32_t expire_skill =
        SkillRegistry::Get().GetAllSkills().begin()->first;

    StatusSkillRegistry::Get().Clear();
    const std::string json =
        R"({"schema_version":1,"status_skills":[{"id":3004,"key":"expire_fixture","default_duration":1.0,"on_expire_skill_id":)" +
        std::to_string(expire_skill) + R"(}]})";
    REQUIRE(StatusSkillRegistry::Get().LoadFromJson(
        WriteTempStatusJson("effect_expire", json)));

    const auto target = registry.create();
    registry.emplace<Position>(target, 42.0f, 24.0f);
    auto params = MakeStatusParams(3004);
    params.duration = 1.0f;
    params.remaining = 1.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
    registry.clear<StatsDirty>();

    systems::EffectSystem::update(registry, 0.5f);
    REQUIRE(SkillStatusService::HasStatus(registry, target, 3004));
    CHECK_FALSE(registry.any_of<StatsDirty>(target));

    systems::EffectSystem::update(registry, 0.5f);
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3004));
    CHECK(registry.any_of<StatsDirty>(target));

    int exec_count = 0;
    for (const auto exec_entity : registry.view<SkillExecution>()) {
      const auto &exec = registry.get<SkillExecution>(exec_entity);
      if (exec.owner == target) {
        ++exec_count;
        CHECK(exec.skill_id == expire_skill);
        CHECK(exec.trigger_depth == 1);
      }
    }
    CHECK(exec_count == 1);
  }
}

TEST_CASE("[Unit] SkillStatus EffectSystem Tick - invalid caster cleanup and Root same-frame sync") {
  TestSetupScope scope;
  entt::registry registry;

  SUBCASE("EffectSystem::update applies invalid-caster cleanup") {
    const auto caster = registry.create();
    const auto target = registry.create();
    auto independent = MakeStatusParams(3300);
    independent.caster = caster;
    independent.duration = 5.0f;
    independent.remaining = 5.0f;
    independent.source_kind = TriggerSourceKind::Equipment;
    independent.source_id = 21u;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, independent));

    auto aura = MakeStatusParams(3004);
    aura.caster = caster;
    aura.source_kind = TriggerSourceKind::Equipment;
    aura.source_id = 22u;
    aura.status_flags = ToStatusFlagsMask(StatusFlags::IsAuraChild) |
                        ToStatusFlagsMask(StatusFlags::IsDebuff);
    aura.duration = 10.0f;
    aura.remaining = 10.0f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, target, aura));
    auto &rules = registry.emplace<TriggerRuleComponent>(target);
    rules.AddRule(MakeRule(5101, TriggerSourceKind::StatusSkill, 3004));
    rules.AddRule(MakeRule(5102, TriggerSourceKind::StatusSkill, 3300));
    registry.destroy(caster);
    registry.clear<StatsDirty>();

    systems::EffectSystem::update(registry, 0.25f);
    CHECK(registry.any_of<StatsDirty>(target));
    const auto *independent_inst =
        registry.get<SkillStatusComponent>(target).FindById(3300);
    REQUIRE(independent_inst != nullptr);
    CHECK(independent_inst->caster == entt::null);
    CHECK(independent_inst->remaining == doctest::Approx(4.75f));
    CHECK_FALSE(SkillStatusService::HasStatus(registry, target, 3004));
    CHECK_FALSE(rules.HasRule(5101));
    CHECK(rules.HasRule(5102));
    CHECK(rules.rule_count == 1);
  }

  SUBCASE("timed SkillStatus Root expires and clears isRooted in the same update") {
    const auto player = registry.create();
    registry.emplace<PlayerTag>(player);
    auto &stats = registry.emplace<PlayerStats>(player);

    auto root = MakeStatusParams(3500);
    root.status_flags = ToStatusFlagsMask(StatusFlags::Root);
    root.duration = 0.5f;
    root.remaining = 0.5f;
    REQUIRE(SkillStatusService::ApplyStatus(registry, player, root));

    systems::EffectSystem::update(registry, 0.1f);
    CHECK(stats.isRooted);
    CHECK(SkillStatusService::HasStatus(registry, player, 3500));
    registry.clear<StatsDirty>();

    systems::EffectSystem::update(registry, 0.5f);
    CHECK(registry.any_of<StatsDirty>(player));
    CHECK_FALSE(SkillStatusService::HasStatus(registry, player, 3500));
    CHECK_FALSE(stats.isRooted);

    // legacy ActiveEffects Root 独立生效并在到期同帧恢复。
    auto &effects = registry.emplace<ActiveEffectsComponent>(player);
    BuffEffect legacy_root;
    legacy_root.id = "legacy_root";
    legacy_root.name = "legacy_root";
    legacy_root.type = BuffType::Root;
    legacy_root.duration = 1.0f;
    legacy_root.remaining = 1.0f;
    effects.AddOrRefresh(legacy_root);
    systems::EffectSystem::update(registry, 0.25f);
    CHECK(stats.isRooted);
    systems::EffectSystem::update(registry, 1.0f);
    CHECK_FALSE(stats.isRooted);
  }
}
