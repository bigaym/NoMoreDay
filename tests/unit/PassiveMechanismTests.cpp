#include "TestCommon.hpp"

#include <nlohmann/json.hpp>

#include "game/foundation/SharedContext.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/ActiveMechanismComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/serialization/PlayerSerialization.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/combat/MovementStanceSystem.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/PassiveMechanismSystem.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <type_traits>

using NoMoreDay::systems::PassiveMechanismSystem;

namespace {

std::string WriteTempMechanismJson(const std::string &name,
                                   const std::string &content) {
    static int counter = 0;
    const auto path = std::filesystem::temp_directory_path() /
                      ("nmd_passive_mechanism_" + name + "_" +
                       std::to_string(++counter) + ".json");
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
    out.close();
    return path.string();
}

const char *kMechanismStatusFixture = R"JSON({
  "schema_version": 1,
  "status_skills": [
    {
      "id": 3100,
      "key": "pulse_fixture",
      "default_duration": 3.0,
      "max_stacks": 1,
      "stack_policy": "RefreshOnly"
    },
    {
      "id": 3101,
      "key": "stance_stack_fixture",
      "default_duration": -1.0,
      "max_stacks": 5,
      "stack_policy": "RefreshOnly"
    },
    {
      "id": 3200,
      "key": "aura_child_fixture",
      "default_duration": 1.0,
      "max_stacks": 1,
      "stack_policy": "RefreshOnly",
      "status_flags": ["is_aura_child"]
    }
  ]
})JSON";

MechanismInstance MakeMechanism(
    uint32_t mechanism_id, StatusMechanismKind kind,
    TriggerSourceKind source_kind = TriggerSourceKind::StatusSkill,
    uint32_t source_id = 3003) {
    MechanismInstance inst;
    inst.mechanism_id = mechanism_id;
    inst.kind = kind;
    inst.source_kind = source_kind;
    inst.source_id = source_id;
    inst.status_skill_id = 3003;
    return inst;
}

entt::entity CreateOwnerWithMechanism(entt::registry &registry,
                                      const MechanismInstance &inst) {
    const auto owner = registry.create();
    registry.emplace<Position>(owner, 0.0f, 0.0f);
    registry.emplace<MovementStanceComponent>(owner);
    auto &comp = registry.emplace<ActiveMechanismComponent>(owner);
    (void)comp.AddOrUpdate(inst);
    return owner;
}

int CountExecutions(const entt::registry &registry, entt::entity owner,
                    uint32_t skill_id) {
    int count = 0;
    for (const auto exec_entity : registry.view<SkillExecution>()) {
        const auto &exec = registry.get<SkillExecution>(exec_entity);
        if (exec.owner == owner && exec.skill_id == skill_id) {
            ++count;
        }
    }
    return count;
}

class CapabilitySwitchGuard {
public:
    CapabilitySwitchGuard()
        : m_previous(SkillFrameworkConfig::IsCapabilitySystemEnabled()) {}
    ~CapabilitySwitchGuard() {
        SkillFrameworkConfig::SetCapabilitySystemEnabled(m_previous);
    }
    CapabilitySwitchGuard(const CapabilitySwitchGuard &) = delete;
    CapabilitySwitchGuard &operator=(const CapabilitySwitchGuard &) = delete;

private:
    bool m_previous;
};

} // namespace

TEST_CASE("[Unit] MovementStance stationaryTimer tracking") {
    TestSetupScope scope;
    entt::registry registry;

    SUBCASE("initial value, stationary accumulation, movement reset") {
        const auto entity = registry.create();
        registry.emplace<Position>(entity, 0.0f, 0.0f);
        auto &stance = registry.emplace<MovementStanceComponent>(entity);
        registry.emplace<Velocity>(entity, 0.0f, 0.0f);

        CHECK(stance.stationaryTimer == doctest::Approx(0.0f));
        MovementStanceSystem::Update(registry, 0.5f);
        CHECK(stance.stationaryTimer == doctest::Approx(0.5f));
        CHECK(stance.movingTimer == doctest::Approx(0.0f));

        MovementStanceSystem::Update(registry, 0.25f);
        CHECK(stance.stationaryTimer == doctest::Approx(0.75f));

        registry.get<Velocity>(entity) = Velocity{100.0f, 0.0f};
        MovementStanceSystem::Update(registry, 0.25f);
        CHECK(stance.stationaryTimer == doctest::Approx(0.0f));
        CHECK(stance.movingTimer == doctest::Approx(0.25f));

        registry.get<Velocity>(entity) = Velocity{0.0f, 0.0f};
        MovementStanceSystem::Update(registry, 0.1f);
        CHECK(stance.stationaryTimer == doctest::Approx(0.1f));
        CHECK(stance.movingTimer == doctest::Approx(0.0f));
    }

    SUBCASE("velocity threshold boundary") {
        const auto entity = registry.create();
        auto &stance = registry.emplace<MovementStanceComponent>(entity);
        registry.emplace<Velocity>(entity, 50.0f, 0.0f); // speedSq == threshold

        MovementStanceSystem::Update(registry, 0.2f);
        CHECK(stance.stationaryTimer == doctest::Approx(0.2f));
        CHECK(stance.movingTimer == doctest::Approx(0.0f));

        registry.get<Velocity>(entity) = Velocity{50.1f, 0.0f};
        MovementStanceSystem::Update(registry, 0.2f);
        CHECK(stance.stationaryTimer == doctest::Approx(0.0f));
        CHECK(stance.movingTimer == doctest::Approx(0.2f));
    }

    SUBCASE("dt guard and OnTakeDamage reset") {
        const auto entity = registry.create();
        auto &stance = registry.emplace<MovementStanceComponent>(entity);
        stance.requiredMoveTime = 2.0f;
        registry.emplace<Velocity>(entity, 100.0f, 0.0f);

        MovementStanceSystem::Update(registry, 2.0f);
        CHECK(stance.stance == MovementStance::SwordRiding);
        CHECK(stance.stationaryTimer == doctest::Approx(0.0f));

        const float moving_before = stance.movingTimer;
        MovementStanceSystem::Update(registry, 0.0f);
        MovementStanceSystem::Update(registry, -1.0f);
        MovementStanceSystem::Update(registry, std::numeric_limits<float>::quiet_NaN());
        CHECK(stance.movingTimer == doctest::Approx(moving_before));
        CHECK(stance.stationaryTimer == doctest::Approx(0.0f));

        registry.get<Velocity>(entity) = Velocity{0.0f, 0.0f};
        MovementStanceSystem::Update(registry, 0.3f);
        CHECK(stance.stance == MovementStance::Walking);
        CHECK(stance.stationaryTimer == doctest::Approx(0.3f));

        stance.stance = MovementStance::SwordRiding;
        stance.movingTimer = 1.0f;
        stance.stationaryTimer = 0.5f;
        MovementStanceSystem::OnTakeDamage(registry, entity);
        CHECK(stance.stance == MovementStance::Walking);
        CHECK(stance.movingTimer == doctest::Approx(0.0f));
        CHECK(stance.stationaryTimer == doctest::Approx(0.0f));
    }

    SUBCASE("MovementAccumulator behavior is preserved and dt guarded") {
        const auto entity = registry.create();
        auto &acc = registry.emplace<MovementAccumulator>(entity);
        acc.distance = 0.0f;
        acc.threshold = 10.0f;
        registry.emplace<Velocity>(entity, 100.0f, 0.0f);

        MovementStanceSystem::Update(registry, std::numeric_limits<float>::quiet_NaN());
        CHECK(acc.distance == doctest::Approx(0.0f));

        MovementStanceSystem::Update(registry, 0.15f);
        // 15 >= 10 触发一次后保留溢出 5
        CHECK(acc.distance == doctest::Approx(5.0f));
    }

    SUBCASE("old save without stationaryTimer stays compatible") {
        nlohmann::json old = {{"stance", 0},
                              {"movingTimer", 0.5f},
                              {"requiredMoveTime", 2.0f}};
        const auto stance = old.get<MovementStanceComponent>();
        CHECK(stance.stance == MovementStance::Walking);
        CHECK(stance.movingTimer == doctest::Approx(0.5f));
        CHECK(stance.requiredMoveTime == doctest::Approx(2.0f));
        CHECK(stance.stationaryTimer == doctest::Approx(0.0f));

        MovementStanceComponent with_timer;
        with_timer.stationaryTimer = 1.25f;
        const nlohmann::json round = with_timer;
        CHECK(round.at("stationaryTimer").get<float>() == doctest::Approx(1.25f));
    }
}

TEST_CASE("[Unit] PassiveMechanism ActiveMechanismComponent slots and POD") {
    static_assert(std::is_trivially_copyable_v<MechanismInstance>);
    static_assert(std::is_standard_layout_v<MechanismInstance>);
    static_assert(std::is_trivially_copyable_v<ActiveMechanismComponent>);
    static_assert(std::is_standard_layout_v<ActiveMechanismComponent>);
    static_assert(std::is_trivially_destructible_v<ActiveMechanismComponent>);
    CHECK(ActiveMechanismComponent::kMaxMechanisms == 16);

    ActiveMechanismComponent comp;
    comp.Clear();
    CHECK(comp.count == 0);
    CHECK(comp.FindById(1) == nullptr);

    auto inst = MakeMechanism(1, StatusMechanismKind::PeriodicPulse);
    inst.interval = 1.0f;
    inst.tick_timer = 0.4f;
    REQUIRE(comp.AddOrUpdate(inst));
    CHECK(comp.count == 1);

    // 同唯一键更新：同类型保留运行时计时
    auto updated = inst;
    updated.interval = 2.0f;
    REQUIRE(comp.AddOrUpdate(updated));
    CHECK(comp.count == 1);
    REQUIRE(comp.FindById(1) != nullptr);
    CHECK(comp.FindById(1)->interval == doctest::Approx(2.0f));
    CHECK(comp.FindById(1)->tick_timer == doctest::Approx(0.4f));

    // 同唯一键但类型变化：运行时状态重置
    auto changed = MakeMechanism(1, StatusMechanismKind::AuraEmitter);
    changed.interval = 2.0f;
    REQUIRE(comp.AddOrUpdate(changed));
    CHECK(comp.count == 1);
    CHECK(comp.FindById(1)->kind == StatusMechanismKind::AuraEmitter);
    CHECK(comp.FindById(1)->tick_timer == doctest::Approx(0.0f));

    // 同 mechanism_id 但不同 source 属于不同条目
    auto other_source = MakeMechanism(1, StatusMechanismKind::AuraEmitter,
                                      TriggerSourceKind::Equipment, 77u);
    REQUIRE(comp.AddOrUpdate(other_source));
    CHECK(comp.count == 2);
    CHECK(comp.FindByKey(TriggerSourceKind::StatusSkill, 3003, 1) != nullptr);
    CHECK(comp.FindByKey(TriggerSourceKind::Equipment, 77u, 1) != nullptr);
    CHECK(comp.FindBySource(TriggerSourceKind::Equipment, 77u) != nullptr);

    // RemoveAt 保持其余条目稳定
    REQUIRE(comp.RemoveAt(0));
    CHECK(comp.count == 1);
    CHECK(comp.FindByKey(TriggerSourceKind::StatusSkill, 3003, 1) == nullptr);
    CHECK(comp.FindByKey(TriggerSourceKind::Equipment, 77u, 1) != nullptr);
    CHECK_FALSE(comp.RemoveAt(5));

    // 同来源多条目一次移除
    auto same_source = MakeMechanism(2, StatusMechanismKind::StanceAccumulator,
                                     TriggerSourceKind::Equipment, 77u);
    REQUIRE(comp.AddOrUpdate(same_source));
    CHECK(comp.count == 2);
    CHECK(comp.RemoveBySource(TriggerSourceKind::Equipment, 77u));
    CHECK(comp.count == 0);

    // 填满 16 槽后安全拒绝
    for (uint32_t i = 1; i <= 16; ++i) {
        REQUIRE(comp.AddOrUpdate(MakeMechanism(i, StatusMechanismKind::PeriodicPulse)));
    }
    CHECK(comp.count == 16);
    CHECK_FALSE(comp.AddOrUpdate(
        MakeMechanism(17, StatusMechanismKind::PeriodicPulse)));
    CHECK(comp.count == 16);
    CHECK(comp.FindById(17) == nullptr);

    // 满槽时更新已有条目仍然成功
    REQUIRE(comp.AddOrUpdate(MakeMechanism(16, StatusMechanismKind::AuraEmitter)));
    CHECK(comp.count == 16);
    CHECK(comp.FindById(16)->kind == StatusMechanismKind::AuraEmitter);

    comp.Clear();
    CHECK(comp.count == 0);
}

TEST_CASE("[Unit] PassiveMechanism PeriodicPulse") {
    TestSetupScope scope;
    entt::registry registry;

    SUBCASE("interval cadence triggers cast and refreshes status") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "pulse", kMechanismStatusFixture)));
        REQUIRE_FALSE(SkillRegistry::Get().GetAllSkills().empty());
        const uint32_t skill_id = SkillRegistry::Get().GetAllSkills().begin()->first;

        auto inst = MakeMechanism(10, StatusMechanismKind::PeriodicPulse);
        inst.interval = 0.25f;
        inst.target_skill_id = skill_id;
        inst.target_status_skill_id = 3100;
        const auto owner = CreateOwnerWithMechanism(registry, inst);

        PassiveMechanismSystem::Update(registry, 0.24f);
        CHECK(CountExecutions(registry, owner, skill_id) == 0);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3100));

        PassiveMechanismSystem::Update(registry, 0.01f);
        CHECK(CountExecutions(registry, owner, skill_id) == 1);
        CHECK(SkillStatusService::HasStatus(registry, owner, 3100));
        const auto &status_comp = registry.get<SkillStatusComponent>(owner);
        REQUIRE(status_comp.count == 1);
        CHECK(status_comp.instances[0].remaining == doctest::Approx(3.0f));
        CHECK(status_comp.instances[0].source_kind == TriggerSourceKind::StatusSkill);
        CHECK(status_comp.instances[0].source_id == 3003u);
        CHECK(status_comp.instances[0].caster == owner);

        for (const auto exec_entity : registry.view<SkillExecution>()) {
            const auto &exec = registry.get<SkillExecution>(exec_entity);
            if (exec.owner == owner) {
                CHECK(exec.trigger_depth == 1);
                CHECK(exec.skill_id == skill_id);
            }
        }

        PassiveMechanismSystem::Update(registry, 0.5f);
        CHECK(CountExecutions(registry, owner, skill_id) == 3);
        CHECK(registry.get<SkillStatusComponent>(owner).count == 1);

        // 非法 dt 不推进
        PassiveMechanismSystem::Update(registry, 0.0f);
        PassiveMechanismSystem::Update(registry, -1.0f);
        PassiveMechanismSystem::Update(registry,
                                       std::numeric_limits<float>::quiet_NaN());
        CHECK(CountExecutions(registry, owner, skill_id) == 3);
    }

    SUBCASE("interval <= 0 does not loop or fire") {
        const auto owner = CreateOwnerWithMechanism(
            registry, [] {
                auto inst = MakeMechanism(11, StatusMechanismKind::PeriodicPulse);
                inst.interval = 0.0f;
                inst.target_status_skill_id = 3100;
                return inst;
            }());
        PassiveMechanismSystem::Update(registry, 100.0f);
        CHECK(registry.get<ActiveMechanismComponent>(owner).mechanisms[0].tick_timer ==
              doctest::Approx(0.0f));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3100));

        auto &inst = registry.get<ActiveMechanismComponent>(owner).mechanisms[0];
        inst.interval = -1.0f;
        PassiveMechanismSystem::Update(registry, 100.0f);
        CHECK(inst.tick_timer == doctest::Approx(0.0f));
    }

    SUBCASE("disabled switch skips update") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "pulse_disabled", kMechanismStatusFixture)));
        REQUIRE_FALSE(SkillRegistry::Get().GetAllSkills().empty());
        const uint32_t skill_id =
            SkillRegistry::Get().GetAllSkills().begin()->first;
        auto inst = MakeMechanism(13, StatusMechanismKind::PeriodicPulse);
        inst.interval = 0.25f;
        inst.target_skill_id = skill_id;
        inst.target_status_skill_id = 3100;
        const auto owner = CreateOwnerWithMechanism(registry, inst);

        CapabilitySwitchGuard guard;
        SkillFrameworkConfig::SetCapabilitySystemEnabled(false);
        PassiveMechanismSystem::Update(registry, 1.0f);
        CHECK(registry.get<ActiveMechanismComponent>(owner)
                  .mechanisms[0]
                  .tick_timer == doctest::Approx(0.0f));
        CHECK(CountExecutions(registry, owner, skill_id) == 0);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3100));

        PassiveMechanismSystem::Update(registry, 1.0f, nullptr);
        CHECK(registry.get<ActiveMechanismComponent>(owner)
                  .mechanisms[0]
                  .tick_timer == doctest::Approx(0.0f));
        CHECK(CountExecutions(registry, owner, skill_id) == 0);
    }

    SUBCASE("invalid owner is skipped safely") {
        const auto holder = registry.create();
        const auto dead_owner = registry.create();
        registry.destroy(dead_owner);
        auto &comp = registry.emplace<ActiveMechanismComponent>(holder);
        auto inst = MakeMechanism(12, StatusMechanismKind::PeriodicPulse);
        inst.owner = dead_owner;
        inst.interval = 0.25f;
        inst.target_status_skill_id = 3100;
        REQUIRE(comp.AddOrUpdate(inst));

        PassiveMechanismSystem::Update(registry, 1.0f);
        CHECK(comp.mechanisms[0].tick_timer == doctest::Approx(0.0f));
        CHECK(registry.view<SkillExecution>().empty());
        CHECK_FALSE(SkillStatusService::HasStatus(registry, holder, 3100));
    }
}

TEST_CASE("[Unit] PassiveMechanism StanceAccumulator") {
    TestSetupScope scope;
    entt::registry registry;

    SUBCASE("stationary stacks up to cap and decays after decay_delay") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "stance", kMechanismStatusFixture)));

        auto inst = MakeMechanism(20, StatusMechanismKind::StanceAccumulator);
        inst.status_skill_id = 3003;
        inst.require_stationary = true;
        inst.interval = 1.0f;
        inst.decay_delay = 2.0f;
        inst.max_stacks = 5;
        inst.target_status_skill_id = 3101;
        const auto owner = CreateOwnerWithMechanism(registry, inst);
        auto &mechanism =
            registry.get<ActiveMechanismComponent>(owner).mechanisms[0];
        auto &stance = registry.get<MovementStanceComponent>(owner);

        // 静止计时 > 0 视为静止
        stance.stationaryTimer = 1.0f;
        PassiveMechanismSystem::Update(registry, 0.99f);
        CHECK(mechanism.current_stacks == 0);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3101));

        PassiveMechanismSystem::Update(registry, 0.01f);
        CHECK(mechanism.current_stacks == 1);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3101) == 1);

        for (int i = 0; i < 4; ++i) {
            PassiveMechanismSystem::Update(registry, 1.0f);
        }
        CHECK(mechanism.current_stacks == 5);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3101) == 5);
        CHECK(registry.get<SkillStatusComponent>(owner).count == 1);

        // 封顶后继续静止不会继续叠加
        PassiveMechanismSystem::Update(registry, 3.0f);
        CHECK(mechanism.current_stacks == 5);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3101) == 5);

        // 移动未超过 decay_delay 不衰减
        stance.stationaryTimer = 0.0f;
        PassiveMechanismSystem::Update(registry, 1.9f);
        CHECK(mechanism.current_stacks == 5);
        CHECK(mechanism.stack_timer == doctest::Approx(0.0f));

        // 达到 decay_delay 衰减一层
        PassiveMechanismSystem::Update(registry, 0.1f);
        CHECK(mechanism.current_stacks == 4);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3101) == 4);

        // 之后每 interval 再衰减一层
        PassiveMechanismSystem::Update(registry, 1.0f);
        CHECK(mechanism.current_stacks == 3);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3101) == 3);

        PassiveMechanismSystem::Update(registry, 2.0f);
        CHECK(mechanism.current_stacks == 1);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3101) == 1);

        PassiveMechanismSystem::Update(registry, 1.0f);
        CHECK(mechanism.current_stacks == 0);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3101));
        CHECK(mechanism.decay_timer == doctest::Approx(0.0f));

        // 重新静止后再次叠加（计时器已重置）
        stance.stationaryTimer = 0.5f;
        PassiveMechanismSystem::Update(registry, 1.0f);
        CHECK(mechanism.current_stacks == 1);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3101) == 1);
    }

    SUBCASE("require_stationary false accumulates while moving without decay") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "stance_move", kMechanismStatusFixture)));
        auto inst = MakeMechanism(21, StatusMechanismKind::StanceAccumulator);
        inst.require_stationary = false;
        inst.interval = 1.0f;
        inst.decay_delay = 2.0f;
        inst.max_stacks = 3;
        inst.target_status_skill_id = 3101;
        const auto owner = CreateOwnerWithMechanism(registry, inst);
        auto &mechanism =
            registry.get<ActiveMechanismComponent>(owner).mechanisms[0];
        auto &stance = registry.get<MovementStanceComponent>(owner);
        stance.stationaryTimer = 0.0f;

        PassiveMechanismSystem::Update(registry, 1.0f);
        PassiveMechanismSystem::Update(registry, 1.0f);
        CHECK(mechanism.current_stacks == 2);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3101) == 2);
        PassiveMechanismSystem::Update(registry, 5.0f);
        CHECK(mechanism.current_stacks == 3);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3101) == 3);
    }

    SUBCASE("owner without MovementStanceComponent is skipped safely") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "stance_missing", kMechanismStatusFixture)));
        const auto owner = registry.create();
        registry.emplace<Position>(owner, 0.0f, 0.0f);
        auto inst = MakeMechanism(22, StatusMechanismKind::StanceAccumulator);
        inst.owner = owner;
        inst.interval = 1.0f;
        inst.max_stacks = 3;
        inst.target_status_skill_id = 3101;
        auto &comp = registry.emplace<ActiveMechanismComponent>(owner);
        REQUIRE(comp.AddOrUpdate(inst));

        PassiveMechanismSystem::Update(registry, 5.0f);
        CHECK(comp.mechanisms[0].current_stacks == 0);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3101));
    }

    SUBCASE("missing registry definition still follows mechanism params") {
        StatusSkillRegistry::Get().Clear();
        auto inst = MakeMechanism(23, StatusMechanismKind::StanceAccumulator);
        inst.require_stationary = true;
        inst.interval = 0.5f;
        inst.decay_delay = 1.0f;
        inst.max_stacks = 2;
        inst.target_status_skill_id = 3199;
        const auto owner = CreateOwnerWithMechanism(registry, inst);
        auto &mechanism =
            registry.get<ActiveMechanismComponent>(owner).mechanisms[0];
        registry.get<MovementStanceComponent>(owner).stationaryTimer = 1.0f;

        PassiveMechanismSystem::Update(registry, 1.0f);
        CHECK(mechanism.current_stacks == 2);
        CHECK(SkillStatusService::GetStacks(registry, owner, 3199) == 2);
    }
}

TEST_CASE("[Unit] AuraEmitter 4Hz cadence and grace refresh") {
    TestSetupScope scope;
    entt::registry registry;

    SUBCASE("0.249 does not fire, 0.25 fires, refresh resets to 0.60 without duplicates") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "aura", kMechanismStatusFixture)));
        systems::SpatialHashGrid grid(512, 512, 64.0f);

        const auto owner = registry.create();
        registry.emplace<Position>(owner, 100.0f, 100.0f);
        registry.emplace<PlayerTag>(owner);
        const auto ally = registry.create();
        registry.emplace<Position>(ally, 110.0f, 100.0f);
        registry.emplace<PlayerTag>(ally);
        const auto enemy = registry.create();
        registry.emplace<Position>(enemy, 120.0f, 100.0f);
        registry.emplace<EnemyTag>(enemy);
        const auto untagged = registry.create();
        registry.emplace<Position>(untagged, 105.0f, 100.0f);
        const auto far = registry.create();
        registry.emplace<Position>(far, 300.0f, 100.0f);
        registry.emplace<PlayerTag>(far);

        auto inst = MakeMechanism(30, StatusMechanismKind::AuraEmitter);
        inst.status_skill_id = 3003;
        inst.mechanism_id = 1;
        inst.interval = 99.0f; // 不得覆盖光环固定 4Hz
        inst.radius = 50.0f;
        inst.target_status_skill_id = 3200;
        inst.target_mode = StatusMechanismTargetMode::SelfAndAllies;
        inst.faction = StatusMechanismFaction::Player;
        auto &comp = registry.emplace<ActiveMechanismComponent>(owner);
        REQUIRE(comp.AddOrUpdate(inst));

        grid.rebuild(registry.view<Position>(), registry);

        // 0.25s 脉冲间隔两侧留出明显余量，避免浮点贴边断言。
        PassiveMechanismSystem::Update(registry, 0.20f, &grid);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, ally, 3200));
        CHECK(comp.mechanisms[0].aura_timer == doctest::Approx(0.20f));

        PassiveMechanismSystem::Update(registry, 0.07f, &grid);
        CHECK(SkillStatusService::HasStatus(registry, owner, 3200));
        CHECK(SkillStatusService::HasStatus(registry, ally, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, enemy, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, untagged, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, far, 3200));
        CHECK(comp.mechanisms[0].aura_timer == doctest::Approx(0.02f));

        const auto &ally_comp = registry.get<SkillStatusComponent>(ally);
        REQUIRE(ally_comp.count == 1);
        const auto &child = ally_comp.instances[0];
        CHECK(child.status_skill_id == 3200u);
        CHECK(child.duration == doctest::Approx(0.60f));
        CHECK(child.remaining == doctest::Approx(0.60f));
        CHECK(child.stacks == 1);
        CHECK(child.caster == owner);
        CHECK(child.source_kind == TriggerSourceKind::StatusSkill);
        CHECK(child.source_id == 3003u);
        CHECK(child.HasFlag(StatusFlags::IsAuraChild));

        // 持续在范围内：刷新 remaining 且不产生重复实例/叠层
        SkillStatusService::Tick(registry, 0.30f);
        CHECK(registry.get<SkillStatusComponent>(ally).instances[0].remaining ==
              doctest::Approx(0.30f));
        grid.rebuild(registry.view<Position>(), registry);
        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        CHECK(registry.get<SkillStatusComponent>(ally).count == 1);
        CHECK(registry.get<SkillStatusComponent>(ally).instances[0].remaining ==
              doctest::Approx(0.60f));
        CHECK(registry.get<SkillStatusComponent>(ally).instances[0].stacks == 1);
        CHECK(registry.get<SkillStatusComponent>(owner).count == 1);

        // 1.0s 内共 4 次脉冲：由计时器余数与刷新结果验证无节拍漂移
        SkillStatusService::Tick(registry, 0.30f);
        PassiveMechanismSystem::Update(registry, 1.0f, &grid);
        CHECK(comp.mechanisms[0].aura_timer == doctest::Approx(0.02f));
        CHECK(registry.get<SkillStatusComponent>(ally).count == 1);
        CHECK(registry.get<SkillStatusComponent>(ally).instances[0].remaining ==
              doctest::Approx(0.60f));

        // 离开范围：不再刷新，0.60s 到期由 SkillStatusService::Tick 清理
        registry.get<Position>(ally) = Position{300.0f, 100.0f};
        grid.rebuild(registry.view<Position>(), registry);
        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        SkillStatusService::Tick(registry, 0.59f);
        CHECK(SkillStatusService::HasStatus(registry, ally, 3200));
        SkillStatusService::Tick(registry, 0.02f);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, ally, 3200));
    }

    SUBCASE("AlliesOnly excludes owner") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "aura_allies", kMechanismStatusFixture)));
        systems::SpatialHashGrid grid(512, 512, 64.0f);
        const auto owner = registry.create();
        registry.emplace<Position>(owner, 100.0f, 100.0f);
        registry.emplace<PlayerTag>(owner);
        const auto ally = registry.create();
        registry.emplace<Position>(ally, 110.0f, 100.0f);
        registry.emplace<PlayerTag>(ally);
        const auto enemy = registry.create();
        registry.emplace<Position>(enemy, 120.0f, 100.0f);
        registry.emplace<EnemyTag>(enemy);
        const auto untagged = registry.create();
        registry.emplace<Position>(untagged, 105.0f, 100.0f);
        grid.rebuild(registry.view<Position>(), registry);

        auto inst = MakeMechanism(31, StatusMechanismKind::AuraEmitter);
        inst.radius = 50.0f;
        inst.target_status_skill_id = 3200;
        inst.target_mode = StatusMechanismTargetMode::AlliesOnly;
        inst.faction = StatusMechanismFaction::Player;
        auto &comp = registry.emplace<ActiveMechanismComponent>(owner);
        REQUIRE(comp.AddOrUpdate(inst));

        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3200));
        CHECK(SkillStatusService::HasStatus(registry, ally, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, enemy, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, untagged, 3200));
    }

    SUBCASE("EnemiesOnly for both owner factions") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "aura_enemies", kMechanismStatusFixture)));
        systems::SpatialHashGrid grid(512, 512, 64.0f);

        const auto owner = registry.create();
        registry.emplace<Position>(owner, 100.0f, 100.0f);
        registry.emplace<PlayerTag>(owner);
        const auto ally = registry.create();
        registry.emplace<Position>(ally, 110.0f, 100.0f);
        registry.emplace<PlayerTag>(ally);
        const auto enemy = registry.create();
        registry.emplace<Position>(enemy, 120.0f, 100.0f);
        registry.emplace<EnemyTag>(enemy);
        grid.rebuild(registry.view<Position>(), registry);

        auto inst = MakeMechanism(32, StatusMechanismKind::AuraEmitter);
        inst.radius = 50.0f;
        inst.target_status_skill_id = 3200;
        inst.target_mode = StatusMechanismTargetMode::EnemiesOnly;
        inst.faction = StatusMechanismFaction::Unknown;
        auto &comp = registry.emplace<ActiveMechanismComponent>(owner);
        REQUIRE(comp.AddOrUpdate(inst));

        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, ally, 3200));
        CHECK(SkillStatusService::HasStatus(registry, enemy, 3200));

        // 敌人 owner 的 EnemiesOnly 命中玩家（移除前一场景的机制避免干扰）
        comp.Clear();
        registry.clear<SkillStatusComponent>();
        const auto enemy_owner = registry.create();
        registry.emplace<Position>(enemy_owner, 100.0f, 100.0f);
        registry.emplace<EnemyTag>(enemy_owner);
        auto enemy_inst = inst;
        enemy_inst.owner = enemy_owner;
        enemy_inst.faction = StatusMechanismFaction::Player;
        auto &enemy_comp = registry.emplace<ActiveMechanismComponent>(enemy_owner);
        REQUIRE(enemy_comp.AddOrUpdate(enemy_inst));
        grid.rebuild(registry.view<Position>(), registry);

        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        CHECK(SkillStatusService::HasStatus(registry, owner, 3200));
        CHECK(SkillStatusService::HasStatus(registry, ally, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, enemy, 3200));
    }

    SUBCASE("Self mode and faction hard filter") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "aura_self", kMechanismStatusFixture)));
        systems::SpatialHashGrid grid(512, 512, 64.0f);
        const auto owner = registry.create();
        registry.emplace<Position>(owner, 100.0f, 100.0f);
        registry.emplace<PlayerTag>(owner);
        const auto enemy = registry.create();
        registry.emplace<Position>(enemy, 120.0f, 100.0f);
        registry.emplace<EnemyTag>(enemy);
        grid.rebuild(registry.view<Position>(), registry);

        auto inst = MakeMechanism(33, StatusMechanismKind::AuraEmitter);
        inst.radius = 50.0f;
        inst.target_status_skill_id = 3200;
        inst.target_mode = StatusMechanismTargetMode::Self;
        inst.faction = StatusMechanismFaction::Any;
        auto &comp = registry.emplace<ActiveMechanismComponent>(owner);
        REQUIRE(comp.AddOrUpdate(inst));

        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        CHECK(SkillStatusService::HasStatus(registry, owner, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, enemy, 3200));

        // SelfAndAllies 但 faction=Enemy：玩家 owner 自身被阵营硬过滤排除
        registry.clear<SkillStatusComponent>();
        inst.mechanism_id = 34;
        inst.target_mode = StatusMechanismTargetMode::SelfAndAllies;
        inst.faction = StatusMechanismFaction::Enemy;
        REQUIRE(comp.AddOrUpdate(inst));
        // 让该实例成为唯一机制
        REQUIRE(comp.RemoveBySource(TriggerSourceKind::StatusSkill, 3003));
        REQUIRE(comp.AddOrUpdate(inst));
        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3200));
        CHECK_FALSE(SkillStatusService::HasStatus(registry, enemy, 3200));
    }

    SUBCASE("missing registry definition still applies 0.60s IsAuraChild") {
        StatusSkillRegistry::Get().Clear();
        const auto owner = registry.create();
        registry.emplace<Position>(owner, 100.0f, 100.0f);
        registry.emplace<PlayerTag>(owner);
        auto inst = MakeMechanism(35, StatusMechanismKind::AuraEmitter);
        inst.radius = 50.0f;
        inst.target_status_skill_id = 3299;
        inst.target_mode = StatusMechanismTargetMode::Self;
        inst.faction = StatusMechanismFaction::Player;
        auto &comp = registry.emplace<ActiveMechanismComponent>(owner);
        REQUIRE(comp.AddOrUpdate(inst));

        PassiveMechanismSystem::Update(registry, 0.25f, nullptr);
        REQUIRE(SkillStatusService::HasStatus(registry, owner, 3299));
        const auto &child = registry.get<SkillStatusComponent>(owner).instances[0];
        CHECK(child.duration == doctest::Approx(0.60f));
        CHECK(child.remaining == doctest::Approx(0.60f));
        CHECK(child.HasFlag(StatusFlags::IsAuraChild));
        CHECK(child.max_stacks == 1);
    }

    SUBCASE("radius <= 0, no targets, unknown mode and 2-arg SharedContext path") {
        REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
            "aura_edge", kMechanismStatusFixture)));
        const auto owner = registry.create();
        registry.emplace<Position>(owner, 100.0f, 100.0f);
        registry.emplace<PlayerTag>(owner);
        auto inst = MakeMechanism(36, StatusMechanismKind::AuraEmitter);
        inst.radius = 0.0f;
        inst.target_status_skill_id = 3200;
        inst.target_mode = StatusMechanismTargetMode::Self;
        auto &comp = registry.emplace<ActiveMechanismComponent>(owner);
        REQUIRE(comp.AddOrUpdate(inst));

        systems::SpatialHashGrid grid(512, 512, 64.0f);
        grid.rebuild(registry.view<Position>(), registry);
        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3200));

        // radius > 0 但 target_mode 未知：安全跳过
        comp.mechanisms[0].radius = 50.0f;
        comp.mechanisms[0].target_mode = StatusMechanismTargetMode::Unknown;
        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3200));

        // radius > 0、target_status 为 0：安全
        comp.mechanisms[0].target_mode = StatusMechanismTargetMode::Self;
        comp.mechanisms[0].target_status_skill_id = 0;
        PassiveMechanismSystem::Update(registry, 0.25f, &grid);
        CHECK_FALSE(SkillStatusService::HasStatus(registry, owner, 3200));

        // SharedContext 注入网格，2 参数入口生效
        comp.mechanisms[0].target_status_skill_id = 3200;
        SharedContext ctx;
        ctx.spatialGrid = &grid;
        registry.ctx().emplace<SharedContext *>(&ctx);
        PassiveMechanismSystem::Update(registry, 0.25f);
        CHECK(SkillStatusService::HasStatus(registry, owner, 3200));

        // 无 SharedContext 时退化为全量扫描也安全生效
        registry.clear<SkillStatusComponent>();
        registry.ctx().erase<SharedContext *>();
        PassiveMechanismSystem::Update(registry, 0.25f);
        CHECK(SkillStatusService::HasStatus(registry, owner, 3200));
    }
}

TEST_CASE("[Unit] AuraEmitter owner destruction cleans children") {
    TestSetupScope scope;
    entt::registry registry;
    REQUIRE(StatusSkillRegistry::Get().LoadFromJson(WriteTempMechanismJson(
        "aura_owner_destroy", kMechanismStatusFixture)));

    systems::SpatialHashGrid grid(512, 512, 64.0f);
    const auto owner = registry.create();
    registry.emplace<Position>(owner, 100.0f, 100.0f);
    registry.emplace<PlayerTag>(owner);
    const auto ally = registry.create();
    registry.emplace<Position>(ally, 110.0f, 100.0f);
    registry.emplace<PlayerTag>(ally);

    auto inst = MakeMechanism(40, StatusMechanismKind::AuraEmitter);
    inst.radius = 50.0f;
    inst.target_status_skill_id = 3200;
    inst.target_mode = StatusMechanismTargetMode::SelfAndAllies;
    inst.faction = StatusMechanismFaction::Player;
    auto &comp = registry.emplace<ActiveMechanismComponent>(owner);
    REQUIRE(comp.AddOrUpdate(inst));

    grid.rebuild(registry.view<Position>(), registry);
    PassiveMechanismSystem::Update(registry, 0.25f, &grid);
    REQUIRE(SkillStatusService::HasStatus(registry, ally, 3200));

    registry.destroy(owner);
    // P3-1 Tick 对失效 caster 的 IsAuraChild 立即移除
    SkillStatusService::Tick(registry, 0.01f);
    CHECK_FALSE(SkillStatusService::HasStatus(registry, ally, 3200));
    // 残留网格条目在系统更新时安全跳过
    PassiveMechanismSystem::Update(registry, 0.25f, &grid);
    CHECK_FALSE(SkillStatusService::HasStatus(registry, ally, 3200));
}
