#include "game/foundation/data/TagRegistry.hpp"
#include "game/contracts/CombatHooks.hpp"
#include "game/foundation/components/skill/BladeWardComponent.hpp"

#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/systems/combat/CombatSystem.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/systems/combat/damage/DamageInterceptors.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"

namespace NoMoreDay {

DamageResolutionHooks MakeCombatDamageResolutionHooks(bool show_damage_vfx) {
  DamageResolutionHooks damageHooks;
  damageHooks.execute =
      [show_damage_vfx](entt::registry &registry,
                        const DamageRequest &request, entt::entity target) {
        return DamagePipeline::Execute(registry, request, target,
                                       show_damage_vfx);
      };
  damageHooks.calculateBatch = [](entt::registry &registry,
                                  const DamageRequest &request) {
    return DamagePipeline::CalculateBatchResults(registry, request);
  };
  damageHooks.attachSnapshot =
      [](entt::registry &registry, entt::entity holder, entt::entity attacker,
         uint32_t skill_id, const DamagePool &base_pool, Tag hit_tags,
         entt::entity source_entity, const DamagePayloadContext *payload,
         DamageOrigin origin) {
        DamagePipeline::AttachSnapshotComponent(
            registry, holder, attacker, skill_id, base_pool, hit_tags,
            source_entity, payload, origin);
      };
  damageHooks.resolveSkill4Counter = [](entt::registry &registry,
                                        entt::entity counterAttacker,
                                        entt::entity counterDefender,
                                        bool applyEffects) {
    // 剑气护体组件属于发动反击的守方，即 counterAttacker。
    const auto *ward = registry.try_get<BladeWardComponent>(counterAttacker);
    if (ward == nullptr) {
      return DamageRequest{};
    }
    return damage::ResolveSkill4CounterEffects(registry, counterAttacker,
                                               counterDefender, *ward,
                                               applyEffects);
  };
  damageHooks.killEnemy = [](entt::registry &registry, entt::entity target,
                             entt::entity attacker) {
    CombatSystem::KillEnemy(registry, target, attacker);
  };
  return damageHooks;
}

void RegisterCombatDomainHooks() {
  RegisterDamageResolutionHooks(MakeCombatDamageResolutionHooks(true));

  AilmentResolutionHooks ailmentHooks;
  ailmentHooks.apply = [](entt::registry &registry, entt::entity target,
                          const AilmentApplyRequest &request) {
    return systems::AilmentApplier::Apply(registry, target, request);
  };
  ailmentHooks.findContract = [](AilmentType ailment) {
    auto &registry = systems::AilmentRegistry::Get();
    if (!registry.EnsureLoaded()) {
      return static_cast<const AilmentContract *>(nullptr);
    }
    return registry.Find(ailment);
  };
  ailmentHooks.mapLegacyBuff = [](const BuffEffect &effect) {
    return systems::AilmentAdapter::TryMapLegacyBuff(effect);
  };
  ailmentHooks.toLegacyBuffType = [](AilmentType ailment) {
    return systems::AilmentAdapter::ToLegacyBuffType(ailment);
  };
  ailmentHooks.buildMoveSpeedDebuff =
      [](AilmentType identity, std::string id, std::string name,
         std::string description, BuffKind kind, float slowFraction,
         float duration) {
        return systems::AilmentAdapter::BuildMoveSpeedDebuff(
            identity, std::move(id), std::move(name), std::move(description),
            kind, slowFraction, duration);
      };
  ailmentHooks.resolveDamageTag = [](AilmentType ailment,
                                     const BuffEffect &effect) {
    return systems::AilmentAdapter::ResolveDamageTag(ailment, effect);
  };
  ailmentHooks.isManagedAilmentId = [](std::string_view id,
                                       AilmentType *parsed) {
    return systems::AilmentAdapter::IsManagedAilmentId(id, parsed);
  };
  RegisterAilmentResolutionHooks(ailmentHooks);
}

} // namespace NoMoreDay
