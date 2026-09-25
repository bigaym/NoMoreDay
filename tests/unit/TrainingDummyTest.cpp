#include "doctest.h"

#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/Combat.hpp"
#include "game/foundation/components/Common.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/systems/world/EnemySpawnSystem.hpp"

TEST_CASE("[Unit] World - Training Dummy Properties") {
    entt::registry registry;
    EnemySpawnSystem spawnSystem;

    constexpr float kExpectedHp = 123456.0f;
    const Position spawnPos{640.0f, 640.0f};

    const entt::entity dummy =
        spawnSystem.spawnTrainingDummy(registry, spawnPos, kExpectedHp);

    REQUIRE(registry.valid(dummy));

    // 具有敌对身份（技能可命中），并被标记为训练木桩。
    CHECK(registry.all_of<EnemyTag>(dummy));
    CHECK(registry.all_of<TrainingDummyTag>(dummy));
    CHECK(registry.all_of<HealthComponent>(dummy));
    CHECK(registry.all_of<EnemyStateComponent>(dummy));
    CHECK(registry.all_of<AIComponent>(dummy));
    CHECK(registry.all_of<SpriteComponent>(dummy));

    // 厚血量按生成参数保留。
    const auto &hp = registry.get<HealthComponent>(dummy);
    CHECK(hp.max == doctest::Approx(kExpectedHp));
    CHECK(hp.current == doctest::Approx(kExpectedHp));

    // 位置即指定点。
    const auto &pos = registry.get<Position>(dummy);
    CHECK(pos.x == doctest::Approx(spawnPos.x));
    CHECK(pos.y == doctest::Approx(spawnPos.y));

    // 不攻击：IDLE 且无仇恨/攻击范围，非侵略性。
    const auto &ai = registry.get<AIComponent>(dummy);
    CHECK(ai.aiType == AIType::IDLE);
    CHECK(ai.isAggressive == false);
    CHECK(ai.speed == doctest::Approx(0.0f));
    CHECK(ai.detectionRange == doctest::Approx(0.0f));

    // 不移动：状态组件速度/侦测/脱战范围归零，避免 AI 索敌与休眠重排。
    const auto &esc = registry.get<EnemyStateComponent>(dummy);
    CHECK(esc.speed == doctest::Approx(0.0f));
    CHECK(esc.detectionRange == doctest::Approx(0.0f));
    CHECK(esc.attackRange == doctest::Approx(0.0f));
    CHECK(esc.activationRange == doctest::Approx(0.0f));
}
