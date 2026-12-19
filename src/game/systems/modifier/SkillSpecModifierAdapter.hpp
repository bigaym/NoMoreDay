#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/systems/modifier/ModifierEvaluator.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace NoMoreDay {

class SkillSpecModifierAdapter {
public:
  [[nodiscard]] static std::vector<uint32_t>
  CollectAllocatedNodeIds(const SpecializedSkill &activeSkillSlot);

  [[nodiscard]] static float
  EvaluateDamageMultiplier(uint32_t skillId, Tag skillTags,
                           std::span<const uint32_t> nodeIds);

  [[nodiscard]] static float ApplyHeavyMomentum(float baseline, uint32_t skillId,
                                                Tag skillTags,
                                                std::span<const uint32_t> nodeIds);

  static void ApplyHeavyMomentumToDamageMultipliers(
      std::array<float, 6> &damageMultipliers,
      uint32_t skillId,
      Tag skillTags,
      std::span<const uint32_t> nodeIds);

  // 技能交付参数算子 (opcode 30..40)：从专精加点求值交付 delta，
  // 调用方按设计 §3.4 的顺序合成进 BakedSkillProfile；无可采集记录返回默认 delta。
  [[nodiscard]] static ModifierDelta EvaluateSkillDeliveryDeltas(
      uint32_t skillId, Tag skillTags, const SpecializedSkill &activeSkillSlot);

  // 无专精槽位的辅助技能：只采集节点白名单为空的通配 SkillDelivery 记录，
  // 仍按技能 ID 与技能标签过滤。
  [[nodiscard]] static ModifierDelta
  EvaluateSkillDeliveryDeltas(uint32_t skillId, Tag skillTags);

  // 辅助技能 SkillDelivery 修正的定长栈上累积结果（无堆分配）。
  // 字段语义与 ModifierDelta 对应 getter 一致：乘区默认 1，加区默认 0。
  struct SkillDeliveryDeltaPOD {
    float more_damage_mult = 1.0f;
    float cooldown_flat = 0.0f;
    float cooldown_mult = 1.0f;
    int charges_add = 0;
    float bonus_crit = 0.0f;
    float bonus_crit_damage = 0.0f;
    float mana_cost_flat = 0.0f;
    float mana_cost_mult = 1.0f;
    float area_mult = 1.0f;
    int projectiles_add = 0;
    float range_mult = 1.0f;
    float duration_flat = 0.0f;
    float speed_mult = 1.0f;
  };

  // 无堆分配版本：直接遍历运行时记录并累积到栈上 POD。
  // 仅适用于无专精节点覆盖的辅助技能（节点白名单为空且含 SkillDelivery 算子）。
  static void EvaluateAuxSkillDeliveryDeltasInto(
      uint32_t skillId, Tag skillTags, SkillDeliveryDeltaPOD &out);
};

} // namespace NoMoreDay
