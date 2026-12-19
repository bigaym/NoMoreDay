#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "entt/entt.hpp"
#include "raylib.h"

namespace NoMoreDay {
enum class Tag : uint64_t;
enum class CombatEventType : uint8_t;
enum class StatusFlags : uint32_t;
enum class StatType : uint8_t;
struct SkillStatusComponent;
struct SkillSlot;
struct SkillData;
struct CombatStats;
struct PreCastShadowDuplicationResult;
struct ActiveSkillsComponent;
struct SkillContractRuntimeComponent;
struct SkillExecutionContext;
struct SkillExecution;
struct SpecializedSkill;
struct EffectiveSkillProfile;
namespace systems { class SpatialHashGrid; }

SkillExecutionContext BuildSkillVfxContextFromEvent(
    entt::registry &registry, entt::entity caster, uint32_t skill_id,
    uint64_t cast_id, Vector2 target, Tag tags = Tag::None);

namespace SkillSystemDetail {
constexpr uint8_t kMaxTriggerDepth = 2;
inline constexpr uint32_t kBladeFormationSkillId = 3u;
inline constexpr float kInfiniteFormationManaPerSecond = 10.0f;

template <typename Formation>
inline float ResolveManaUpkeepPerSecond(const Formation &formation) {
  if constexpr (requires { formation.mana_upkeep_per_second; }) {
    return formation.mana_upkeep_per_second;
  } else {
    return kInfiniteFormationManaPerSecond;
  }
}

Vector2 ResolveEntityWorldPosition(const entt::registry &registry,
                                   entt::entity entity,
                                   Vector2 = {0.0f, 0.0f});
const SpecializedSkill *
FindSpecializedSkillContext(const ActiveSkillsComponent *active,
                            uint32_t skill_id);
const SpecializedSkill *FindSpecializedSkill(const ActiveSkillsComponent &active,
                                             uint32_t skill_id,
                                             int preferred_slot);
int FindSkillSlotById(const ActiveSkillsComponent &active, uint32_t skill_id);
void PopulateActiveNodesFromSpecialized(const SpecializedSkill *specialized,
                                        SkillExecution &exec);
void LogGuardBlocked(const char *code, uint32_t skill_id, uint32_t node_id,
                     entt::entity caster, const char *reason);
uint32_t ResolveActiveKeystoneByGroup(const SpecializedSkill &specialized,
                                      uint32_t skill_id,
                                      uint8_t exclusion_group);
void TickTriggerCooldowns(SkillContractRuntimeComponent &runtime, float dt);
bool IsSignatureSkillUnlockedForCast(entt::registry &registry, entt::entity entity,
                                         uint32_t skill_id);
float GetActiveStatusParamForCast(const SkillStatusComponent &component,
                                  StatusFlags flag, const char *key,
                                  float default_value);
float GetStatWithTagsForCast(entt::registry &registry, entt::entity entity,
                             StatType type, Tag tags, uint32_t skill_id);
void CloseContinuousBladeFormation(entt::registry &registry, entt::entity owner);
bool HasSwordWeaponEquipped(entt::registry &registry, entt::entity entity);
struct CastResourceCostResult {
  bool allowed = false;
  float final_mana_cost = 0.0f;
  bool shadow_duplicate = false;
  float shadow_extra_cost = 0.0f;
};

CastResourceCostResult ResolveCastResourceCost(
    entt::registry &registry, entt::entity entity, const SkillData &data,
    const SkillSlot &slot, const SpecializedSkill *specialized,
    const EffectiveSkillProfile &effective, uint32_t slot_id,
    Tag effective_tags, bool isSwordArrayRelocate, bool flowingRiver,
    bool shadowDashCast, CombatStats *stats);
void UpdateFormationStatusSystems(entt::registry &registry,
                                  systems::SpatialHashGrid &grid, float dt);
void UpdateDeliveryBehaviorSystems(entt::registry &registry,
                                   systems::SpatialHashGrid &grid, float dt);
entt::entity SpawnShadowAvatar(entt::registry &registry, entt::entity owner,
                               Vector2 position);
void PopulateShadowExecutionState(entt::registry &registry, entt::entity owner,
                                  entt::entity shadow, uint32_t skill_id,
                                  float override_damage_scale,
                                  SkillExecution &exec);
void RegisterSkillProcHooks(
    uint32_t &take_damage_id,
    std::vector<std::pair<CombatEventType, uint32_t>> &proc_handler_ids);
} // namespace SkillSystemDetail
} // namespace NoMoreDay
