#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/systems/modifier/SkillSpecModifierAdapter.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/systems/skill/ShadowDuplicationHook.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

bool SkillSystem::FinalizeTryCast(
    entt::registry &registry, entt::entity entity, int slot_index,
    SkillSlot &slot, const SkillData *data, const SpecializedSkill *specialized,
    bool has_contract, Tag effective_tags, float raw_cooldown,
    float final_mana_cost, const PreCastShadowDuplicationResult &shadowHook,
    bool isSwordArrayRelocate, bool flowingRiver, bool shadowDashCast,
    int maxCharges, CombatStats *stats, Vector2 target_pos,
    const std::vector<uint32_t> &allocated_transmuters) {
  // 1113/1116：词缀效果让技能绕开冷却闸门，施放成立后清除槽位残留冷却，
  // 避免形态结束或效果移除后旧冷却继续拦截；充能次数仍按原规则扣减。
  if (flowingRiver || shadowDashCast) {
    slot.cooldown = 0.0f;
  }

  if (shadowHook.duplicate) {
    ExecutePreCastShadowDuplication(registry, entity, slot.id, target_pos, stats);
  }

  if (!isSwordArrayRelocate && !flowingRiver && !shadowDashCast) {
    if (maxCharges > 0) {
      if (slot.current_charges >= maxCharges) {
        float cdr = GetStatWithTagsForCast(registry, entity,
                                                StatType::CooldownReduction,
                                                effective_tags, slot.id) /
                    100.0f;
        float recovery = stats ? stats->cooldown_recovery_speed : 1.0f;
        // Optimization: For Channeled skills with very long cooldowns (like 60s),
        // we might NOT want to start cooldown here but when channeling ends?
        // But preventing abuse is safer.
        (void)raw_cooldown;
        slot.cooldown = (raw_cooldown / recovery) * (1.0f - std::min(0.75f, cdr));
      }
      slot.current_charges--;
    } else {
      (void)raw_cooldown;
      if (raw_cooldown > 0.0f) {
        float cdr = GetStatWithTagsForCast(registry, entity,
                                                StatType::CooldownReduction,
                                                effective_tags, slot.id) /
                    100.0f;
        float recovery = stats ? stats->cooldown_recovery_speed : 1.0f;
        slot.cooldown = (raw_cooldown / recovery) * (1.0f - std::min(0.75f, cdr));
      }
    }
  }

  const uint64_t cast_id = SkillSystem::NextCastId();

  auto &exec = registry.emplace<SkillExecution>(entity);
  exec.skill_id = slot.id;
  exec.owner = entity;
  exec.cast_id = cast_id;
  exec.slot_index = slot_index;
  exec.state = SkillState::Preparing;
  exec.timer = 0.1f;
  exec.target_pos = target_pos;
  exec.trigger_depth = 0;
  exec.cast_tags = effective_tags;
  exec.cast_mana_cost = final_mana_cost;
  exec.target_entity = entt::null;
  SkillSystem::RememberCastDepth(exec.cast_id, exec.trigger_depth);

  // Populate active_nodes from Specialization
  PopulateActiveNodesFromSpecialized(specialized, exec);

  if (specialized != nullptr) {
    const auto nodeIds =
        SkillSpecModifierAdapter::CollectAllocatedNodeIds(*specialized);
    const Tag skillTags = (data != nullptr) ? data->tags : Tag::None;
    if (SkillSpecModifierAdapter::EvaluateDamageMultiplier(slot.id, skillTags,
                                                           nodeIds) >
            1.0f &&
        stats != nullptr) {
      exec.has_snapshot = true;
      exec.snapshot.stats = *stats;
      SkillSpecModifierAdapter::ApplyHeavyMomentumToDamageMultipliers(
          exec.snapshot.stats.damage_multipliers, slot.id, skillTags, nodeIds);
    }
  }

  if (specialized && has_contract) {
    auto &runtime = registry.get_or_emplace<SkillContractRuntimeComponent>(entity);
    runtime.version = kSkillContractRuntimeVersion;
    if (!allocated_transmuters.empty()) {
      runtime.active_transmuter_node_by_skill[slot.id] =
          allocated_transmuters.front();
    } else {
      runtime.active_transmuter_node_by_skill.erase(slot.id);
    }
  }

  const SkillExecutionContext castStartContext = BuildSkillVfxContext(registry, exec);
  EmitSkillVfxEvent(castStartContext, SkillVfxEventType::CastStart,
                    exec.is_empowered ? 1.15f : 1.0f);

  LOG_INFO("TryCast SUCCESS: Entity {} casting skill ID {} ({})",
           (uint32_t)entity, slot.id, data->name_key);
  return true;
}
} // namespace NoMoreDay
