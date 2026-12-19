#include "game/foundation/data/TagRegistry.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"

#include "core/logging/Logger.hpp"

#include <mutex>
#include <utility>

namespace NoMoreDay {
namespace {

std::mutex &HooksMutex() {
  static std::mutex mutex;
  return mutex;
}

AilmentResolutionHooks &ActiveHooks() {
  static AilmentResolutionHooks hooks;
  return hooks;
}

AilmentResolutionHooks SnapshotHooks() {
  std::lock_guard<std::mutex> lock(HooksMutex());
  return ActiveHooks();
}

} // namespace

void RegisterAilmentResolutionHooks(const AilmentResolutionHooks &hooks) {
  std::lock_guard<std::mutex> lock(HooksMutex());
  ActiveHooks() = hooks;
}

void ClearAilmentResolutionHooks() {
  std::lock_guard<std::mutex> lock(HooksMutex());
  ActiveHooks() = AilmentResolutionHooks{};
}

bool ResolveAilmentApply(entt::registry &registry, entt::entity target,
                         const AilmentApplyRequest &request) {
  const AilmentResolutionHooks hooks = SnapshotHooks();
  if (!hooks.apply) {
    LOG_WARN("[AilmentResolution] Apply called without registered hooks; "
             "failing the application deterministically.");
    return false;
  }
  return hooks.apply(registry, target, request);
}

const AilmentContract *FindAilmentContract(AilmentType ailment) {
  const AilmentResolutionHooks hooks = SnapshotHooks();
  if (!hooks.findContract) {
    LOG_WARN("[AilmentResolution] FindContract called without registered "
             "hooks; returning null.");
    return nullptr;
  }
  return hooks.findContract(ailment);
}

std::optional<AilmentType> MapLegacyBuffToAilment(const BuffEffect &effect) {
  const AilmentResolutionHooks hooks = SnapshotHooks();
  if (!hooks.mapLegacyBuff) {
    LOG_WARN("[AilmentResolution] MapLegacyBuff called without registered "
             "hooks; returning empty mapping.");
    return std::nullopt;
  }
  return hooks.mapLegacyBuff(effect);
}

BuffType ToLegacyAilmentBuffType(AilmentType ailment) {
  const AilmentResolutionHooks hooks = SnapshotHooks();
  if (!hooks.toLegacyBuffType) {
    LOG_WARN("[AilmentResolution] ToLegacyBuffType called without registered "
             "hooks; returning DamageOverTime.");
    return BuffType::DamageOverTime;
  }
  return hooks.toLegacyBuffType(ailment);
}

BuffEffect BuildAilmentMoveSpeedDebuff(AilmentType identity, std::string id,
                                       std::string name,
                                       std::string description, BuffKind kind,
                                       float slowFraction, float duration) {
  const AilmentResolutionHooks hooks = SnapshotHooks();
  if (!hooks.buildMoveSpeedDebuff) {
    LOG_WARN("[AilmentResolution] BuildMoveSpeedDebuff called without "
             "registered hooks; returning an empty debuff.");
    return BuffEffect{};
  }
  return hooks.buildMoveSpeedDebuff(identity, std::move(id), std::move(name),
                                    std::move(description), kind, slowFraction,
                                    duration);
}

Tag ResolveAilmentDamageTag(AilmentType ailment, const BuffEffect &effect) {
  const AilmentResolutionHooks hooks = SnapshotHooks();
  if (!hooks.resolveDamageTag) {
    LOG_WARN("[AilmentResolution] ResolveDamageTag called without registered "
             "hooks; returning Tag::None.");
    return Tag::None;
  }
  return hooks.resolveDamageTag(ailment, effect);
}

bool IsManagedAilmentId(std::string_view id, AilmentType *parsed) {
  const AilmentResolutionHooks hooks = SnapshotHooks();
  if (!hooks.isManagedAilmentId) {
    LOG_WARN("[AilmentResolution] IsManagedAilmentId called without registered "
             "hooks; returning false.");
    if (parsed != nullptr) {
      *parsed = AilmentType::None;
    }
    return false;
  }
  return hooks.isManagedAilmentId(id, parsed);
}

} // namespace NoMoreDay
