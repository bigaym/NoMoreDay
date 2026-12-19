#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/skill/BladeMasteryService.hpp"
#include "game/contracts/impl/StatsSystem.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

namespace SkillSystemDetail {

float GetActiveStatusParamForCast(const SkillStatusComponent &component,
                                  StatusFlags flag, const char *key,
                                  float default_value) {
  return GetActiveStatusParam(component, flag, key, default_value);
}

bool IsSignatureSkillUnlockedForCast(entt::registry &registry, entt::entity entity,
                                     uint32_t skill_id) {
  return systems::BladeMasteryService::IsSignatureSkillUnlocked(registry, entity,
                                                                skill_id);
}

float GetStatWithTagsForCast(entt::registry &registry, entt::entity entity,
                             StatType type, Tag tags, uint32_t skill_id) {
  return StatsSystem::GetStatWithTags(registry, entity, type, tags, skill_id);
}
} // namespace SkillSystemDetail
} // namespace NoMoreDay
