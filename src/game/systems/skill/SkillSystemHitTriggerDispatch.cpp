#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/contracts/CombatEventTypes.hpp"
#include "game/systems/modifier/EquipmentModifierAdapter.hpp"
#include "game/systems/skill/SkillManaSpend.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

int SkillSystem::SpawnTriggeredSkillExecution(
    entt::registry &registry, entt::entity caster, uint32_t source_skill_id,
    uint64_t source_cast_id, Tag source_tags, entt::entity target,
    uint32_t trigger_skill_id, const SkillData *trigger_skill,
    bool consumes_mana, float effectiveness, uint32_t node_id,
    uint8_t parent_depth, Vector2 trigger_target, uint8_t &out_trigger_depth) {
  auto *active = registry.try_get<ActiveSkillsComponent>(caster);
  float trigger_mana_spent = 0.0f;
  if (consumes_mana) {
    const EffectiveSkillProfile trigger_profile =
        GetEffectiveSkillProfile(registry, caster, trigger_skill_id);
    const float trigger_mana_cost =
        trigger_profile.valid
            ? trigger_profile.effective_mana_cost
            : trigger_skill->mana_cost *
                  EquipmentModifierAdapter::GetEquippedManaCostMultiplier(
                      registry, caster, trigger_skill_id, trigger_skill->tags);
    if (auto *stats = registry.try_get<CombatStats>(caster)) {
      if (stats->mana < trigger_mana_cost) {
        return 1;
      }
      trigger_mana_spent = systems::SpendManaAndEmit(
          registry, caster, stats->mana, trigger_mana_cost, trigger_skill_id,
          parent_depth);
    }
  }

  auto trigger_exec_entity = registry.create();
  registry.emplace<LocalLevelTag>(trigger_exec_entity);
  auto &trigger_exec = registry.emplace<SkillExecution>(trigger_exec_entity);
  trigger_exec.skill_id = trigger_skill_id;
  trigger_exec.owner = caster;
  trigger_exec.slot_index =
      active ? FindSkillSlotById(*active, trigger_skill_id) : -1;
  trigger_exec.target_pos = trigger_target;
  trigger_exec.cast_id = SkillSystem::NextCastId();
  trigger_exec.state = SkillState::Preparing;
  trigger_exec.timer = 0.0f;
  trigger_exec.trigger_depth = static_cast<uint8_t>(parent_depth + 1);
  trigger_exec.trigger_effectiveness = (std::max)(0.0f, effectiveness);
  trigger_exec.target_entity = target;
  {
    const EffectiveSkillProfile trigger_eff =
        GetEffectiveSkillProfile(registry, caster, trigger_skill_id);
    trigger_exec.cast_tags =
        trigger_eff.valid ? trigger_eff.effective_tags : trigger_skill->tags;
  }
  trigger_exec.cast_mana_cost = trigger_mana_spent;
  SkillSystem::RememberCastDepth(trigger_exec.cast_id,
                                 trigger_exec.trigger_depth,
                                 trigger_exec.trigger_effectiveness);

  if (active) {
    const SpecializedSkill *trigger_specialized =
        FindSpecializedSkill(*active, trigger_skill_id, -1);
    PopulateActiveNodesFromSpecialized(trigger_specialized, trigger_exec);
  }

  LOG_INFO("Trigger dispatched: caster={} source_skill={} node={} "
           "trigger_skill={} depth={}",
           static_cast<uint32_t>(caster), source_skill_id, node_id,
           trigger_skill_id, trigger_exec.trigger_depth);

  const SkillExecutionContext triggerContext = BuildSkillVfxContextFromEvent(
      registry, caster, source_skill_id, source_cast_id, trigger_target,
      source_tags);
  EmitSkillVfxEvent(triggerContext, SkillVfxEventType::TriggerProc, 1.05f,
                    SkillVfxNodeRoleMask::Trigger);

  const SkillExecutionContext triggeredSkillContext =
      BuildSkillVfxContextFromEvent(registry, caster, trigger_skill_id,
                                    trigger_exec.cast_id, trigger_target);
  EmitSkillVfxEvent(triggeredSkillContext, SkillVfxEventType::CastStart, 0.9f);
  out_trigger_depth = trigger_exec.trigger_depth;
  return 0;
}

} // namespace NoMoreDay
