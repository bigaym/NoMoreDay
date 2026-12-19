#pragma once
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/components/DamageSnapshot.hpp"
#include "game/foundation/contracts/DamagePipelineTypes.hpp"
#include <entt/entt.hpp>
#include <functional>
#include <vector>
#include "game/foundation/components/skill/DamagePool.hpp"

namespace NoMoreDay {

/**
 * @brief Registration contract for damage resolution hooks.
 *
 * The combat domain registers itself explicitly during application setup so
 * gameplay domains can resolve damage through this L1 contract without a
 * compile-time dependency on the combat domain.
 */
struct DamageResolutionHooks {
  std::function<DamageExecutionResult(entt::registry &, const DamageRequest &,
                                      entt::entity)>
      execute;
  std::function<std::vector<DamageResult>(entt::registry &,
                                          const DamageRequest &)>
      calculateBatch;
  std::function<void(entt::registry &, entt::entity, entt::entity, uint32_t,
                     const DamagePool &, Tag, entt::entity,
                     const DamagePayloadContext *, DamageOrigin)>
      attachSnapshot;
  std::function<DamageRequest(entt::registry &, entt::entity, entt::entity,
                              bool)>
      resolveSkill4Counter;
  std::function<void(entt::registry &, entt::entity, entt::entity)> killEnemy;
};

void RegisterDamageResolutionHooks(const DamageResolutionHooks &hooks);
void ClearDamageResolutionHooks();

/**
 * @brief Resolves a single damage request through the registered hooks.
 *
 * When no hooks are registered the call is a no-op that returns a default
 * DamageExecutionResult and logs a warning.
 */
DamageExecutionResult ResolveDamage(entt::registry &registry,
                                    const DamageRequest &request,
                                    entt::entity target);

/**
 * @brief Resolves a single damage request through the registered batch hook.
 *
 * Returns the per-target damage results for the request's defender. When no
 * hooks are registered the call is a no-op that returns an empty vector and
 * logs a warning.
 */
std::vector<DamageResult>
ResolveDamageBatch(entt::registry &registry, const DamageRequest &request);

// 显式战斗原子操作 Hook：附加伤害快照、技能4反制与统一死亡链。
void ResolveAttachDamageSnapshot(
    entt::registry &registry, entt::entity holder, entt::entity attacker,
    uint32_t skill_id, const DamagePool &base_pool, Tag hit_tags,
    entt::entity source_entity, const DamagePayloadContext *payload = nullptr,
    DamageOrigin origin = DamageOrigin::DirectSkillCast);
DamageRequest ResolveSkill4CounterEffects(entt::registry &registry,
                                          entt::entity counterAttacker,
                                          entt::entity counterDefender,
                                          bool applyEffects);
void ResolveKillEnemy(entt::registry &registry, entt::entity target,
                      entt::entity attacker);

} // namespace NoMoreDay
