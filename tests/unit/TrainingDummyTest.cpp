#include "doctest.h"

#include "game/application/ui/GameUiCommandHandler.hpp"
#include "game/application/ui/GameUiIntent.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/Combat.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/UntargetableComponent.hpp"
#include "game/foundation/utils/EntityUtils.hpp"
#include "game/systems/world/EnemySpawnSystem.hpp"

TEST_CASE("[Unit] World - Training Dummy Properties") {
    entt::registry registry;
    EnemySpawnSystem spawnSystem;

    constexpr float kExpectedHp = 123456.0f;
    const Position spawnPos{640.0f, 640.0f};

    const entt::entity dummy =
        spawnSystem.spawnTrainingDummy(registry, spawnPos, kExpectedHp);

    REQUIRE(registry.valid(dummy));

    // 默认关闭：不具敌对身份 (EnemyTag)，因此不会被任何技能命中；但仍被标记
    // 为训练木桩，保持渲染与交互。关闭状态由“无法选中”组件承载。
    CHECK_FALSE(registry.all_of<EnemyTag>(dummy));
    CHECK(registry.all_of<UntargetableComponent>(dummy));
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

TEST_CASE("[Unit] World - Training Dummy Toggle") {
    entt::registry registry;
    EnemySpawnSystem spawnSystem;
    NoMoreDay::ui::GameUiCommandHandler handler;

    constexpr float kExpectedHp = 50000.0f;
    const entt::entity dummy = spawnSystem.spawnTrainingDummy(
        registry, Position{640.0f, 640.0f}, kExpectedHp);

    auto makeIntent = [&]() {
        NoMoreDay::ui::GameUiIntent intent;
        intent.kind = NoMoreDay::ui::GameUiIntentKind::ToggleTrainingDummy;
        intent.payload.sourceDomainId = entt::to_integral(dummy);
        return intent;
    };

    // 默认关闭。
    CHECK_FALSE(registry.all_of<EnemyTag>(dummy));
    CHECK(registry.all_of<UntargetableComponent>(dummy));

    // 第一次交互：启用（解除无法选中、恢复敌对身份），血量回满。
    CHECK(handler.Execute(registry, makeIntent()).success);
    CHECK(registry.all_of<EnemyTag>(dummy));
    CHECK_FALSE(registry.all_of<UntargetableComponent>(dummy));

    // 受伤后关闭：失去敌对身份，血量保持不变。
    registry.get<HealthComponent>(dummy).current = 1.0f;
    CHECK(handler.Execute(registry, makeIntent()).success);
    CHECK_FALSE(registry.all_of<EnemyTag>(dummy));
    CHECK(registry.all_of<UntargetableComponent>(dummy));
    CHECK(registry.get<HealthComponent>(dummy).current == doctest::Approx(1.0f));

    // 再次启用：血量回满。
    CHECK(handler.Execute(registry, makeIntent()).success);
    CHECK(registry.all_of<EnemyTag>(dummy));
    CHECK_FALSE(registry.all_of<UntargetableComponent>(dummy));
    CHECK(registry.get<HealthComponent>(dummy).current ==
          doctest::Approx(kExpectedHp));

    // 非木桩实体被拒绝。
    NoMoreDay::ui::GameUiIntent invalid;
    invalid.kind = NoMoreDay::ui::GameUiIntentKind::ToggleTrainingDummy;
    invalid.payload.sourceDomainId = entt::to_integral(entt::entity{9999});
    CHECK_FALSE(handler.Execute(registry, invalid).success);
}

TEST_CASE("[Unit] World - Untargetable Component") {
    entt::registry registry;

    // 限时无法选中：施加时抑制 EnemyTag 并记录恢复意图。
    const entt::entity enemy = registry.create();
    registry.emplace<EnemyTag>(enemy);

    NoMoreDay::EntityUtils::ApplyUntargetable(registry, enemy, 2.0f);
    CHECK_FALSE(registry.all_of<EnemyTag>(enemy));
    REQUIRE(registry.all_of<UntargetableComponent>(enemy));
    CHECK(registry.get<UntargetableComponent>(enemy).restoreEnemyTag);

    // 未到期：不恢复。
    NoMoreDay::EntityUtils::UpdateUntargetable(registry, 1.0f);
    CHECK_FALSE(registry.all_of<EnemyTag>(enemy));
    CHECK(registry.all_of<UntargetableComponent>(enemy));

    // 到期：移除状态并恢复敌对身份。
    NoMoreDay::EntityUtils::UpdateUntargetable(registry, 1.5f);
    CHECK_FALSE(registry.all_of<UntargetableComponent>(enemy));
    CHECK(registry.all_of<EnemyTag>(enemy));

    // 永久无法选中：不受时间影响。
    const entt::entity permanent = registry.create();
    registry.emplace<EnemyTag>(permanent);
    NoMoreDay::EntityUtils::ApplyUntargetable(registry, permanent, 0.0f);
    NoMoreDay::EntityUtils::UpdateUntargetable(registry, 100.0f);
    CHECK(registry.all_of<UntargetableComponent>(permanent));
    CHECK_FALSE(registry.all_of<EnemyTag>(permanent));

    // 非敌对实体：施加无副作用，到期也不会获得 EnemyTag。
    const entt::entity neutral = registry.create();
    NoMoreDay::EntityUtils::ApplyUntargetable(registry, neutral, 1.0f);
    CHECK_FALSE(registry.get<UntargetableComponent>(neutral).restoreEnemyTag);
    NoMoreDay::EntityUtils::UpdateUntargetable(registry, 2.0f);
    CHECK_FALSE(registry.all_of<EnemyTag>(neutral));

    // 已死亡实体：到期不恢复敌对身份。
    const entt::entity dead = registry.create();
    registry.emplace<EnemyTag>(dead);
    NoMoreDay::EntityUtils::ApplyUntargetable(registry, dead, 1.0f);
    registry.emplace<KilledTag>(dead);
    NoMoreDay::EntityUtils::UpdateUntargetable(registry, 2.0f);
    CHECK_FALSE(registry.all_of<EnemyTag>(dead));
}
