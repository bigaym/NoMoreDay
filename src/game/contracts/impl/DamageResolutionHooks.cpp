#include "game/foundation/data/TagRegistry.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"

#include "core/logging/Logger.hpp"

#include <mutex>
#include "game/foundation/components/skill/DamagePool.hpp"

namespace NoMoreDay {
namespace {

std::mutex &HooksMutex() {
  static std::mutex mutex;
  return mutex;
}

DamageResolutionHooks &ActiveHooks() {
  static DamageResolutionHooks hooks;
  return hooks;
}

DamageResolutionHooks SnapshotHooks() {
  std::lock_guard<std::mutex> lock(HooksMutex());
  return ActiveHooks();
}

} // namespace

void RegisterDamageResolutionHooks(const DamageResolutionHooks &hooks) {
  std::lock_guard<std::mutex> lock(HooksMutex());
  ActiveHooks() = hooks;
}

void ClearDamageResolutionHooks() {
  std::lock_guard<std::mutex> lock(HooksMutex());
  ActiveHooks() = DamageResolutionHooks{};
}

DamageExecutionResult ResolveDamage(entt::registry &registry,
                                    const DamageRequest &request,
                                    entt::entity target) {
  // 拷贝 Hook 后再解锁调用，允许嵌套伤害结算（事件→计数→追加伤害）不死锁。
  const DamageResolutionHooks hooks = SnapshotHooks();
  if (!hooks.execute) {
    LOG_WARN("[DamageResolution] ResolveDamage called but no damage resolution "
             "hooks are registered; returning no-op result.");
    return DamageExecutionResult{};
  }
  return hooks.execute(registry, request, target);
}

std::vector<DamageResult>
ResolveDamageBatch(entt::registry &registry, const DamageRequest &request) {
  const DamageResolutionHooks hooks = SnapshotHooks();
  if (!hooks.calculateBatch) {
    LOG_WARN("[DamageResolution] ResolveDamageBatch called but no damage "
             "resolution hooks are registered; returning empty results.");
    return {};
  }
  return hooks.calculateBatch(registry, request);
}

void ResolveAttachDamageSnapshot(
    entt::registry &registry, entt::entity holder, entt::entity attacker,
    uint32_t skill_id, const DamagePool &base_pool, Tag hit_tags,
    entt::entity source_entity, const DamagePayloadContext *payload,
    DamageOrigin origin) {
  const DamageResolutionHooks hooks = SnapshotHooks();
  if (!hooks.attachSnapshot) {
    LOG_WARN("[DamageResolution] AttachSnapshot called without registered "
             "hooks; skipping snapshot attachment.");
    return;
  }
  hooks.attachSnapshot(registry, holder, attacker, skill_id, base_pool,
                       hit_tags, source_entity, payload, origin);
}

DamageRequest ResolveSkill4CounterEffects(entt::registry &registry,
                                          entt::entity counterAttacker,
                                          entt::entity counterDefender,
                                          bool applyEffects) {
  const DamageResolutionHooks hooks = SnapshotHooks();
  if (!hooks.resolveSkill4Counter) {
    LOG_WARN("[DamageResolution] Skill4Counter called without registered "
             "hooks; returning empty request.");
    return DamageRequest{};
  }
  return hooks.resolveSkill4Counter(registry, counterAttacker, counterDefender,
                                    applyEffects);
}

void ResolveKillEnemy(entt::registry &registry, entt::entity target,
                      entt::entity attacker) {
  const DamageResolutionHooks hooks = SnapshotHooks();
  if (!hooks.killEnemy) {
    LOG_WARN("[DamageResolution] KillEnemy called without registered hooks; "
             "skipping death chain.");
    return;
  }
  hooks.killEnemy(registry, target, attacker);
}

} // namespace NoMoreDay
