#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/systems/skill/SkillTrialService.hpp"

#include "game/foundation/components/AuxSkillUnlockComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SkillScrollRegistry.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "core/logging/Logger.hpp"

#include <cmath>
#include <vector>

namespace NoMoreDay {
namespace {

[[nodiscard]] float DistanceSquared(const ::Position &a,
                                    const ::Position &b) {
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  return dx * dx + dy * dy;
}

void RestoreUnlockSnapshot(entt::registry &registry, entt::entity player,
                           const SkillTrialComponent &trial) {
  auto &unlocks =
      registry.get_or_emplace<AuxSkillUnlockComponent>(player);
  unlocks.persistent_unlocked = trial.saved_persistent_unlocked;
  unlocks.equipment_granted = trial.saved_equipment_granted;
  unlocks.trial_unlocked = trial.saved_trial_unlocked;
  unlocks.persistent_dirty = trial.saved_persistent_dirty;
  SkillUnlockService::RefreshUnionForEntity(registry, player);
}

} // namespace

bool SkillTrialService::IsInsideTrialZone(const ::Position &position,
                                          const SkillTrialComponent &trial) {
  const float radius = trial.radius > 0.0f ? trial.radius : kDefaultRadius;
  return DistanceSquared(position, trial.center) <= radius * radius;
}

bool SkillTrialService::IsTrialActive(const entt::registry &registry,
                                      entt::entity player) {
  return registry.valid(player) &&
         registry.all_of<SkillTrialComponent>(player);
}

const SkillTrialComponent *
SkillTrialService::GetTrial(const entt::registry &registry,
                            entt::entity player) {
  return registry.try_get<SkillTrialComponent>(player);
}

bool SkillTrialService::StartTrial(entt::registry &registry,
                                   entt::entity player, entt::entity dummy,
                                   float radius) {
  if (!registry.valid(player) || !registry.all_of<PlayerTag>(player) ||
      !registry.all_of<::Position>(player)) {
    return false;
  }

  // 已在试用中：只刷新木桩/中心，不重复快照（否则会把试用集合写进快照）。
  if (auto *existing = registry.try_get<SkillTrialComponent>(player)) {
    existing->dummy = dummy;
    if (registry.all_of<::Position>(dummy)) {
      existing->center = registry.get<::Position>(dummy);
    }
    existing->radius = radius;
    return true;
  }

  std::vector<uint32_t> trial_skill_ids;
  for (const auto &scroll :
       data::SkillScrollRegistry::Get().GetAllScrolls()) {
    trial_skill_ids.push_back(scroll.skill_id);
  }
  trial_skill_ids =
      SkillUnlockService::NormalizeUnlockedAuxSkillIds(trial_skill_ids);
  if (trial_skill_ids.empty()) {
    LOG_WARN("SkillTrialService: scroll registry empty, trial unavailable.");
    return false;
  }

  const auto *unlocks =
      registry.try_get<AuxSkillUnlockComponent>(player);
  SkillTrialComponent trial;
  trial.dummy = dummy;
  if (registry.all_of<::Position>(dummy)) {
    trial.center = registry.get<::Position>(dummy);
  }
  trial.radius = radius;
  trial.trial_skill_ids = trial_skill_ids;
  if (unlocks != nullptr) {
    trial.saved_persistent_unlocked = unlocks->persistent_unlocked;
    trial.saved_equipment_granted = unlocks->equipment_granted;
    trial.saved_trial_unlocked = unlocks->trial_unlocked;
    trial.saved_unlocked_skill_ids = unlocks->unlocked_skill_ids;
    trial.saved_persistent_dirty = unlocks->persistent_dirty;
  }

  SkillUnlockService::SetTrialAuxSkills(registry, player, trial_skill_ids);
  registry.emplace<SkillTrialComponent>(player, std::move(trial));
  return true;
}

bool SkillTrialService::StartTrialForDummy(entt::registry &registry,
                                           entt::entity dummy) {
  if (!registry.valid(dummy) || !registry.all_of<::Position>(dummy)) {
    return false;
  }
  const ::Position center = registry.get<::Position>(dummy);

  entt::entity nearest = entt::null;
  float nearest_distance = kDefaultRadius * kDefaultRadius;
  for (const entt::entity player : registry.view<PlayerTag, ::Position>()) {
    const float distance =
        DistanceSquared(registry.get<::Position>(player), center);
    if (distance <= nearest_distance) {
      nearest_distance = distance;
      nearest = player;
    }
  }
  if (nearest == entt::null) {
    return false;
  }
  return StartTrial(registry, nearest, dummy, kDefaultRadius);
}

void SkillTrialService::ExitTrial(entt::registry &registry,
                                  entt::entity player) {
  if (!registry.valid(player)) {
    return;
  }
  const auto *trial = registry.try_get<SkillTrialComponent>(player);
  if (trial == nullptr) {
    return;
  }
  RestoreUnlockSnapshot(registry, player, *trial);
  registry.remove<SkillTrialComponent>(player);
}

void SkillTrialService::ExitAll(entt::registry &registry) {
  std::vector<entt::entity> players;
  for (const entt::entity player : registry.view<SkillTrialComponent>()) {
    players.push_back(player);
  }
  for (const entt::entity player : players) {
    ExitTrial(registry, player);
  }
}

void SkillTrialService::Update(entt::registry &registry) {
  std::vector<entt::entity> expired;
  for (const entt::entity player : registry.view<SkillTrialComponent>()) {
    const auto &trial = registry.get<SkillTrialComponent>(player);
    const auto *position = registry.try_get<::Position>(player);
    const auto *stats = registry.try_get<CombatStats>(player);

    const bool dead = registry.all_of<KilledTag>(player) ||
                      (stats != nullptr && stats->health <= 0.0f);
    // 训练假人被切图/重置销毁时，试用立即退出，避免跨场景残留。
    const bool dummy_gone = trial.dummy == entt::null ||
                            !registry.valid(trial.dummy);
    const bool outside = position == nullptr ||
                         !IsInsideTrialZone(*position, trial);
    if (dead || dummy_gone || outside) {
      expired.push_back(player);
    }
  }

  for (const entt::entity player : expired) {
    ExitTrial(registry, player);
  }
}

} // namespace NoMoreDay
