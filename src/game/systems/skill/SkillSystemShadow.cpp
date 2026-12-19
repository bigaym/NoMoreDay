#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/skill/ShadowCastTag.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

bool SkillSystem::ShadowCast(entt::registry &registry, entt::entity owner,
                             uint32_t skill_id, Vector2 position,
                             Vector2 target_pos,
                             float override_damage_scale) {
  const auto *data = SkillRegistry::Get().GetSkill(skill_id);
  if (!data) {
    return false;
  }

  const entt::entity shadow = SpawnShadowAvatar(registry, owner, position);

  const entt::entity exec_ent = registry.create();
  registry.emplace<LocalLevelTag>(exec_ent);
  auto &exec = registry.emplace<SkillExecution>(exec_ent);
  exec.skill_id = skill_id;
  exec.owner = shadow;
  exec.state = SkillState::Preparing;
  exec.timer = 0.05f;
  exec.target_pos = target_pos;
  exec.trigger_depth = 0;
  exec.cast_id = SkillSystem::NextCastId();
  SkillSystem::RememberCastDepth(exec.cast_id, exec.trigger_depth);

  PopulateShadowExecutionState(registry, owner, shadow, skill_id,
                               override_damage_scale, exec);

  EmitSkillVfxEvent(BuildSkillVfxContext(registry, exec),
                    SkillVfxEventType::CastStart, 0.85f);

  registry.emplace<ShadowCastTag>(exec_ent);
  LOG_INFO("Shadow casting skill: {}", data->name_key);
  return true;
}

} // namespace NoMoreDay
