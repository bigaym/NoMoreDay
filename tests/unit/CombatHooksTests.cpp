#include "game/foundation/data/TagRegistry.hpp"
#include "doctest.h"

#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/contracts/CombatHooks.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "TestCommon.hpp"

#include <entt/entt.hpp>
#include <string>
#include <string_view>
#include "game/foundation/components/skill/DamagePool.hpp"

namespace NoMoreDay {

TEST_CASE("[Unit] CombatHooks 未注册时安全降级且可显式注册") {
    ::TestSetupScope scope;
    NoMoreDay::ClearDamageResolutionHooks();
    NoMoreDay::ClearAilmentResolutionHooks();

    entt::registry registry;
    const entt::entity caster = registry.create();
    const entt::entity target = registry.create();

    NoMoreDay::DamageRequest request;
    request.attacker = caster;
    request.defender = target;
    request.skill_id = 1001;

    // 未注册时不访问空实现函数，返回可判定的空结果。
    const auto execution = NoMoreDay::ResolveDamage(registry, request, target);
    CHECK(execution.damage.total_damage == 0.0f);
    CHECK_FALSE(execution.target_killed);
    CHECK(NoMoreDay::ResolveDamageBatch(registry, request).empty());

    NoMoreDay::ResolveAttachDamageSnapshot(
        registry, target, caster, 1001, NoMoreDay::DamagePool{},
        NoMoreDay::Tag::None, caster);
    const auto counter = NoMoreDay::ResolveSkill4CounterEffects(
        registry, caster, target, false);
    CHECK(counter.skill_id == 0);
    NoMoreDay::ResolveKillEnemy(registry, target, caster);

    NoMoreDay::AilmentApplyRequest ailmentRequest;
    ailmentRequest.ailment = NoMoreDay::AilmentType::Ignite;
    CHECK_FALSE(
        NoMoreDay::ResolveAilmentApply(registry, target, ailmentRequest));
    CHECK(NoMoreDay::FindAilmentContract(NoMoreDay::AilmentType::Ignite) ==
          nullptr);
    CHECK_FALSE(NoMoreDay::MapLegacyBuffToAilment(NoMoreDay::BuffEffect{})
                    .has_value());
    const NoMoreDay::BuffEffect fallbackBuff =
        NoMoreDay::BuildAilmentMoveSpeedDebuff(
            NoMoreDay::AilmentType::Ignite, "", "", "",
            NoMoreDay::BuffKind::Slow, 0.1f, 1.0f);
    CHECK(fallbackBuff.id.empty());
    CHECK(NoMoreDay::ResolveAilmentDamageTag(NoMoreDay::AilmentType::Ignite,
                                             NoMoreDay::BuffEffect{}) ==
          NoMoreDay::Tag::None);
    CHECK_FALSE(NoMoreDay::IsManagedAilmentId("ailment:Ignite"));

    // 显式注册后恢复真实领域实现。
    NoMoreDay::RegisterCombatDomainHooks();
    CHECK(NoMoreDay::FindAilmentContract(NoMoreDay::AilmentType::Ignite) !=
          nullptr);
    CHECK(NoMoreDay::IsManagedAilmentId("ailment:Ignite"));
}

} // namespace NoMoreDay
