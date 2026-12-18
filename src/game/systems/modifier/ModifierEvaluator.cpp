#include "game/systems/modifier/ModifierEvaluator.hpp"

#include "game/foundation/stats/EntityModifierState.hpp"

#include <algorithm>

namespace NoMoreDay {
namespace {

bool ContainsSkill(const std::vector<uint32_t> &whitelist, const uint32_t skillId) {
  if (whitelist.empty()) {
    return true;
  }
  return std::find(whitelist.begin(), whitelist.end(), skillId) != whitelist.end();
}

bool ContainsSkill(const std::span<const uint32_t> whitelist,
                   const uint32_t skillId) {
  if (whitelist.empty()) {
    return true;
  }
  return std::find(whitelist.begin(), whitelist.end(), skillId) != whitelist.end();
}

bool ContainsAnyNode(const std::vector<uint32_t> &requiredNodes,
                     const std::vector<uint32_t> &activeNodes) {
  if (requiredNodes.empty()) {
    return true;
  }
  for (const uint32_t nodeId : requiredNodes) {
    if (std::find(activeNodes.begin(), activeNodes.end(), nodeId) !=
        activeNodes.end()) {
      return true;
    }
  }
  return false;
}

bool ContainsAnyNode(const std::span<const uint32_t> requiredNodes,
                     const std::vector<uint32_t> &activeNodes) {
  if (requiredNodes.empty()) {
    return true;
  }
  for (const uint32_t nodeId : requiredNodes) {
    if (std::find(activeNodes.begin(), activeNodes.end(), nodeId) !=
        activeNodes.end()) {
      return true;
    }
  }
  return false;
}

// 武器类别掩码通配判定：0 / 0xFFFFFFFF / 0xFFFF 均视为"不过滤"。
// 既有数据用 65535 与 4294967295 表示全部武器类别；徒手上下文置
// WeaponSubtype::None（bit 0），仍能匹配这些通配掩码。
bool IsWeaponMaskWildcard(const uint32_t weaponMask) {
  return weaponMask == 0u || weaponMask == 0xFFFFFFFFu ||
         weaponMask == 0xFFFFu;
}

bool MatchesFilters(const ModifierFilter &filter, const ModifierEvalContext &ctx) {
  if (filter.profession_mask != 0ull) {
    if (ctx.profession_id >= 64u) {
      return false;
    }
    const uint64_t professionBit = 1ull << ctx.profession_id;
    if ((filter.profession_mask & professionBit) == 0ull) {
      return false;
    }
  }

  if (!ContainsSkill(filter.skill_id_whitelist, ctx.skill_id)) {
    return false;
  }

  const uint64_t skillTags = static_cast<uint64_t>(ctx.skill_tags);
  if ((skillTags & filter.required_skill_tags_all) !=
      filter.required_skill_tags_all) {
    return false;
  }
  if ((skillTags & filter.forbidden_skill_tags_any) != 0ull) {
    return false;
  }

  const uint32_t weaponMask = filter.weapon_class_mask;
  if (!IsWeaponMaskWildcard(weaponMask) &&
      (weaponMask & ctx.weapon_class_mask) == 0u) {
    return false;
  }

  if (filter.equip_slot_mask != 0u &&
      (filter.equip_slot_mask & ctx.equip_slot_mask) == 0u) {
    return false;
  }

  return ContainsAnyNode(filter.node_id_whitelist, ctx.active_node_ids);
}

// v3 过滤器条件判定：required_status_skill_id、condition_flags 与 condition_threshold。
// 条件语义（AND 组合，全部满足才通过）：
// - required_status_skill_id != 0：实体必须激活该状态技能（层数 > 0）。
// - LowHealth：current_hp_pct/100 <= 阈值（阈值 <= 0 时回退设计默认低血线 0.35f），
//   或 ctx.condition_flags 已置 LowHealth。
// - FullHealth：current_hp_pct/100 >= 阈值（阈值 <= 0 时视为 1.0 即满血），
//   或 ctx.condition_flags 已置 FullHealth。
// - Stationary / Moving / SwordRiding：直接检查 ctx.condition_flags 对应位。
// - HasBarrier：ctx.condition_flags 置位或 ctx.current_barrier > 0。
bool MatchesFilterV3Conditions(const ModifierRuntimeFilter &filter,
                               const ModifierEvalContext &ctx) {
  if (filter.required_status_skill_id != 0u &&
      ctx.GetStatusStacks(filter.required_status_skill_id) <= 0) {
    return false;
  }

  const uint32_t flags = filter.condition_flags;
  if (flags == 0u) {
    return true;
  }

  const float hpFraction = ctx.current_hp_pct / 100.0f;
  const float threshold = filter.condition_threshold;

  if (HasConditionFlag(flags, ModifierConditionFlags::LowHealth)) {
    const bool byThreshold =
        hpFraction <= (threshold > 0.0f ? threshold : 0.35f);
    const bool byFlag =
        HasConditionFlag(ctx.condition_flags, ModifierConditionFlags::LowHealth);
    if (!byThreshold && !byFlag) {
      return false;
    }
  }
  if (HasConditionFlag(flags, ModifierConditionFlags::FullHealth)) {
    const bool byThreshold =
        hpFraction >= (threshold > 0.0f ? threshold : 1.0f);
    const bool byFlag =
        HasConditionFlag(ctx.condition_flags, ModifierConditionFlags::FullHealth);
    if (!byThreshold && !byFlag) {
      return false;
    }
  }
  if (HasConditionFlag(flags, ModifierConditionFlags::Stationary) &&
      !HasConditionFlag(ctx.condition_flags,
                        ModifierConditionFlags::Stationary)) {
    return false;
  }
  if (HasConditionFlag(flags, ModifierConditionFlags::Moving) &&
      !HasConditionFlag(ctx.condition_flags, ModifierConditionFlags::Moving)) {
    return false;
  }
  if (HasConditionFlag(flags, ModifierConditionFlags::SwordRiding) &&
      !HasConditionFlag(ctx.condition_flags,
                        ModifierConditionFlags::SwordRiding)) {
    return false;
  }
  if (HasConditionFlag(flags, ModifierConditionFlags::HasBarrier) &&
      !HasConditionFlag(ctx.condition_flags,
                        ModifierConditionFlags::HasBarrier) &&
      !(ctx.current_barrier > 0.0f)) {
    return false;
  }
  return true;
}

bool MatchesFilters(const ModifierRuntimeFilter &filter,
                    const std::span<const uint32_t> skillWhitelist,
                    const std::span<const uint32_t> nodeWhitelist,
                    const ModifierEvalContext &ctx) {
  if (filter.profession_mask != 0ull) {
    if (ctx.profession_id >= 64u) {
      return false;
    }
    const uint64_t professionBit = 1ull << ctx.profession_id;
    if ((filter.profession_mask & professionBit) == 0ull) {
      return false;
    }
  }

  if (!ContainsSkill(skillWhitelist, ctx.skill_id)) {
    return false;
  }

  const uint64_t skillTags = static_cast<uint64_t>(ctx.skill_tags);
  if ((skillTags & filter.required_skill_tags_all) !=
      filter.required_skill_tags_all) {
    return false;
  }
  if ((skillTags & filter.forbidden_skill_tags_any) != 0ull) {
    return false;
  }

  const uint32_t weaponMask = filter.weapon_class_mask;
  if (!IsWeaponMaskWildcard(weaponMask) &&
      (weaponMask & ctx.weapon_class_mask) == 0u) {
    return false;
  }

  if (filter.equip_slot_mask != 0u &&
      (filter.equip_slot_mask & ctx.equip_slot_mask) == 0u) {
    return false;
  }

  if (!ContainsAnyNode(nodeWhitelist, ctx.active_node_ids)) {
    return false;
  }

  return MatchesFilterV3Conditions(filter, ctx);
}

float ReadOr(const std::unordered_map<uint32_t, float> &map,
             const uint32_t key, const float defaultValue) {
  const auto it = map.find(key);
  if (it == map.end()) {
    return defaultValue;
  }
  return it->second;
}

// 解析记录级有效点数：
// 1. 白名单为空 -> 1（非专精域记录单次生效）；
// 2. 未填 node_points -> 1（兼容回退：只填 active_node_ids 的既有调用点行为不变）；
// 3. 否则取白名单中第一个已加点（points > 0）的节点，全部为 0 点返回 0（跳过记录）。
// 不做上限截断：节点最大点数的校验归加点/存档校验层。
uint16_t ResolveEffectivePoints(const std::span<const uint32_t> nodeWhitelist,
                                const ModifierEvalContext &ctx) {
  if (nodeWhitelist.empty()) {
    return 1;
  }
  if (ctx.node_points.empty()) {
    return 1;
  }
  for (const uint32_t nodeId : nodeWhitelist) {
    const uint16_t points = ctx.GetPointsForNode(nodeId);
    if (points > 0) {
      return points;
    }
  }
  return 0;
}

// 算子类别归属：用于窄入口按类别掩码跳过无关算子组。
ModifierOpCategory CategoryOfOp(const ModifierOpCode opcode) {
  switch (opcode) {
  case ModifierOpCode::ADD_STAT_FLAT:
  case ModifierOpCode::ADD_STAT_PERCENT_ADD:
  case ModifierOpCode::ADD_STAT_PERCENT_MULT:
  case ModifierOpCode::ADD_SKILL_LEVEL:
  case ModifierOpCode::MANA_COST_MULT:
    return ModifierOpCategory::Stats;
  case ModifierOpCode::MONSTER_EVENT_ON_UPDATE:
  case ModifierOpCode::MONSTER_EVENT_ON_HIT:
  case ModifierOpCode::MONSTER_EVENT_ON_DEATH:
    return ModifierOpCategory::Events;
  case ModifierOpCode::MONSTER_BEHAVIOR_MOLTEN_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_VAMPIRIC_ON_HIT:
  case ModifierOpCode::MONSTER_BEHAVIOR_TELEPORTER_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_FROZEN_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_MANA_SIPHON_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_SHIELDING_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_VORTEX_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_WALLER_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_NULLIFIER_ON_HIT:
  case ModifierOpCode::MONSTER_BEHAVIOR_ENTANGLER_ON_HIT:
  case ModifierOpCode::MONSTER_BEHAVIOR_TOXIC_ON_DEATH:
  case ModifierOpCode::MONSTER_BEHAVIOR_MIRROR_IMAGE_ON_TAKE_DAMAGE:
  case ModifierOpCode::MONSTER_BEHAVIOR_STORM_STRIDER_ON_TAKE_DAMAGE:
  case ModifierOpCode::MONSTER_BEHAVIOR_SOUL_EATER_ON_ENEMY_DEATH:
  case ModifierOpCode::MONSTER_BEHAVIOR_BERSERKER_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_VOIDZONE_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_SUPPRESSOR_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_AVENGER_ON_NEARBY_DEATH:
  case ModifierOpCode::MONSTER_BEHAVIOR_SOUL_LINK_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_STORM_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_VOID_ON_HIT:
    return ModifierOpCategory::Behavior;
  case ModifierOpCode::SKILL_MORE_DAMAGE_MULT:
  case ModifierOpCode::SKILL_COOLDOWN_FLAT:
  case ModifierOpCode::SKILL_COOLDOWN_MULT:
  case ModifierOpCode::SKILL_CHARGES_ADD:
  case ModifierOpCode::SKILL_BONUS_CRIT:
  case ModifierOpCode::SKILL_AREA_MULT:
  case ModifierOpCode::SKILL_MANA_COST_MULT:
  case ModifierOpCode::SKILL_PROJECTILES_ADD:
  case ModifierOpCode::SKILL_MANA_COST_FLAT:
  case ModifierOpCode::SKILL_BONUS_CRIT_DAMAGE:
  case ModifierOpCode::SKILL_RANGE_MULT:
  case ModifierOpCode::SKILL_DURATION_FLAT:
  case ModifierOpCode::SKILL_SPEED_MULT:
    return ModifierOpCategory::SkillDelivery;
  case ModifierOpCode::STAT_CONVERT_TO_FLAT:
  case ModifierOpCode::STAT_CONVERT_TO_PERCENT_ADD:
  case ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT:
  case ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_ADD:
  case ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_MULT:
    return ModifierOpCategory::DynamicStats;
  }
  return ModifierOpCategory::None;
}

// 属性桶算子判定：仅这些算子可写入 StatAccumBuffer 的 flat/percent_add/percent_mult。
bool IsStatAccumOpCode(const ModifierOpCode opcode) {
  switch (opcode) {
  case ModifierOpCode::ADD_STAT_FLAT:
  case ModifierOpCode::ADD_STAT_PERCENT_ADD:
  case ModifierOpCode::ADD_STAT_PERCENT_MULT:
  case ModifierOpCode::STAT_CONVERT_TO_FLAT:
  case ModifierOpCode::STAT_CONVERT_TO_PERCENT_ADD:
  case ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT:
  case ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_ADD:
  case ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_MULT:
    return true;
  default:
    return false;
  }
}

// 施加单条非属性桶算子：effectivePercentMult 替代 ADD_STAT_PERCENT_MULT 数值
// （命中运行时覆盖时为滚值，否则为离线模板值）；scale 为该算子的幅度缩放因子
// （旧路径技能交付算子传节点点数，v3 flags 路径传按 flags 解析的缩放值）。
void ApplyOp(const ModifierOpCode opcode, const uint32_t paramU32,
             const float paramF32, const float scale,
             const float effectivePercentMult, ModifierDelta &out) {
  switch (opcode) {
  case ModifierOpCode::ADD_STAT_FLAT:
    out.AddFlat(paramU32, paramF32);
    break;
  case ModifierOpCode::ADD_STAT_PERCENT_ADD:
    out.AddPercentAdd(paramU32, paramF32);
    break;
  case ModifierOpCode::ADD_STAT_PERCENT_MULT:
    out.AddPercentMult(paramU32, effectivePercentMult);
    break;
  case ModifierOpCode::ADD_SKILL_LEVEL:
    out.AddSkillLevel(paramU32, paramF32);
    break;
  case ModifierOpCode::MANA_COST_MULT:
    out.AddManaCostMultiplier(paramU32, paramF32);
    break;
  case ModifierOpCode::MONSTER_EVENT_ON_UPDATE:
    out.AddMonsterEventOnUpdate(paramU32);
    break;
  case ModifierOpCode::MONSTER_EVENT_ON_HIT:
    out.AddMonsterEventOnHit(paramU32);
    break;
  case ModifierOpCode::MONSTER_EVENT_ON_DEATH:
    out.AddMonsterEventOnDeath(paramU32);
    break;
  case ModifierOpCode::MONSTER_BEHAVIOR_MOLTEN_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_TELEPORTER_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_FROZEN_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_MANA_SIPHON_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_SHIELDING_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_VORTEX_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_WALLER_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_BERSERKER_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_VOIDZONE_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_SUPPRESSOR_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_SOUL_LINK_UPDATE:
  case ModifierOpCode::MONSTER_BEHAVIOR_STORM_UPDATE:
    out.AddMonsterBehaviorOnUpdate(static_cast<uint16_t>(opcode));
    break;
  case ModifierOpCode::MONSTER_BEHAVIOR_VAMPIRIC_ON_HIT:
  case ModifierOpCode::MONSTER_BEHAVIOR_NULLIFIER_ON_HIT:
  case ModifierOpCode::MONSTER_BEHAVIOR_ENTANGLER_ON_HIT:
  case ModifierOpCode::MONSTER_BEHAVIOR_MIRROR_IMAGE_ON_TAKE_DAMAGE:
  case ModifierOpCode::MONSTER_BEHAVIOR_STORM_STRIDER_ON_TAKE_DAMAGE:
  case ModifierOpCode::MONSTER_BEHAVIOR_VOID_ON_HIT:
    out.AddMonsterBehaviorOnHit(static_cast<uint16_t>(opcode));
    break;
  case ModifierOpCode::MONSTER_BEHAVIOR_TOXIC_ON_DEATH:
  case ModifierOpCode::MONSTER_BEHAVIOR_SOUL_EATER_ON_ENEMY_DEATH:
  case ModifierOpCode::MONSTER_BEHAVIOR_AVENGER_ON_NEARBY_DEATH:
    out.AddMonsterBehaviorOnDeath(static_cast<uint16_t>(opcode));
    break;
  // 交付乘法算子（More / 冷却 / 范围）刻意不做上限截断：设计 §3.1 明确求值层
  // 不截断，每点幅度按线性外推，节点点数上限由加点/存档校验层保证；此处截断
  // 反而会掩盖加点越界错误。三个算子共用此语义。
  case ModifierOpCode::SKILL_MORE_DAMAGE_MULT:
    out.AddSkillMoreDamageMult(paramU32, 1.0f + paramF32 * scale);
    break;
  case ModifierOpCode::SKILL_COOLDOWN_FLAT:
    out.AddSkillCooldownFlat(paramU32, paramF32 * scale);
    break;
  case ModifierOpCode::SKILL_COOLDOWN_MULT:
    out.AddSkillCooldownMult(paramU32, 1.0f + paramF32 * scale);
    break;
  case ModifierOpCode::SKILL_CHARGES_ADD:
    out.AddSkillCharges(paramU32, static_cast<int>(paramF32 * scale));
    break;
  case ModifierOpCode::SKILL_BONUS_CRIT:
    out.AddSkillBonusCrit(paramU32, paramF32 * scale);
    break;
  case ModifierOpCode::SKILL_AREA_MULT:
    out.AddSkillAreaMult(paramU32, 1.0f + paramF32 * scale);
    break;
  case ModifierOpCode::SKILL_MANA_COST_MULT:
    // 仅法耗下限 0：负数法力消耗物理上无意义；该下限不构成对其余交付算子的截断。
    out.AddManaCostMultiplier(paramU32, std::max(0.0f, 1.0f - paramF32 * scale));
    break;
  case ModifierOpCode::SKILL_PROJECTILES_ADD:
    out.AddSkillProjectiles(paramU32, static_cast<int>(paramF32 * scale));
    break;
  case ModifierOpCode::SKILL_MANA_COST_FLAT:
    out.AddSkillManaCostFlat(paramU32, paramF32 * scale);
    break;
  case ModifierOpCode::SKILL_BONUS_CRIT_DAMAGE:
    out.AddSkillBonusCritDamage(paramU32, paramF32 * scale);
    break;
  case ModifierOpCode::SKILL_RANGE_MULT:
    out.AddSkillRangeMult(paramU32, 1.0f + paramF32 * scale);
    break;
  // Batch 2 交付算子：持续时间每点秒数按加性缩放，弹速每点相对偏移按
  // 1 + param_f32 * pts 线性外推为乘性系数；同样不做上限截断，
  // 数值下限（如持续时间/弹速不为负）由消费端负责。
  case ModifierOpCode::SKILL_DURATION_FLAT:
    out.AddSkillDurationFlat(paramU32, paramF32 * scale);
    break;
  case ModifierOpCode::SKILL_SPEED_MULT:
    out.AddSkillSpeedMult(paramU32, 1.0f + paramF32 * scale);
    break;
  default:
    break;
  }
}

// 按 op.flags 解析运行时缩放因子（零堆、零分配）。
// 语义按计划 §2.1 伪代码：多个 flag 同时存在时按 NodePoints -> StatusStacks ->
// DynamicSource 顺序依次覆盖（后置 flag 优先）；无 flag 返回 1.0f。
float ResolveOpScale(const ModifierRuntimeOp &op,
                     const ModifierRuntimeFilter &filter,
                     const ModifierEvalContext &ctx,
                     const std::span<const uint32_t> nodeWhitelist) {
  float scale = 1.0f;
  if (HasOpFlag(op.flags, ModifierOpFlags::ScaleByNodePoints)) {
    scale = static_cast<float>(ctx.ResolveEffectivePoints(nodeWhitelist));
  }
  if (HasOpFlag(op.flags, ModifierOpFlags::ScaleByStatusStacks)) {
    scale = static_cast<float>(ctx.GetStatusStacks(op.source_u32));
  }
  // 剑意不是状态，按独立层数源缩放；实时读取快照，层数变化后重算即生效。
  if (HasOpFlag(op.flags, ModifierOpFlags::ScaleByBladeStacks)) {
    scale = static_cast<float>(ctx.blade_stacks);
  }
  if (HasOpFlag(op.flags, ModifierOpFlags::ScaleByDynamicSource)) {
    // 52..54 号动态源 OpCode 在 ApplyStatOpCore 内已按动态源缩放一次，
    // 此处跳过以避免同一动态源被重复乘算；仅普通 Op 通过该 Flag 缩放。
    const auto opcode = static_cast<ModifierOpCode>(op.opcode);
    const bool dynamic_source_opcode =
        opcode == ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT ||
        opcode == ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_ADD ||
        opcode == ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_MULT;
    if (!dynamic_source_opcode) {
      // ActiveStatusStacks 源按 filter.required_status_skill_id 取层数，其余源忽略该参数。
      scale = ctx.GetDynamicSourceValue(op.source_u32,
                                        filter.required_status_skill_id);
    }
  }
  return scale;
}

// 属性桶算子核心实现（模板复用：同时供零堆 StatAccumBuffer 与 ModifierDelta 兼容路径使用）。
// Out 需提供 AddFlatRaw / AddPercentAddRaw / MultiplyPercentMultRaw。
template <typename Out>
void ApplyStatOpCore(const ModifierRuntimeOp &op, const float scale,
                     const ModifierRecordRequest *request,
                     const uint32_t statusSkillId, const ModifierEvalContext &ctx,
                     Out &out) {
  const ModifierOpCode opcode = static_cast<ModifierOpCode>(op.opcode);
  switch (opcode) {
  case ModifierOpCode::ADD_STAT_FLAT:
    out.AddFlatRaw(op.target_u32, op.param_f32 * scale);
    break;
  case ModifierOpCode::ADD_STAT_PERCENT_ADD:
    out.AddPercentAddRaw(op.target_u32, op.param_f32 * scale);
    break;
  case ModifierOpCode::ADD_STAT_PERCENT_MULT: {
    // request override 只替换乘算算子数值，且不参与 flags 缩放（与既有 API 一致）。
    bool overridden = false;
    float value = op.param_f32;
    if (request != nullptr && request->override_percent_mult &&
        (request->target_stat == kAllStatTargets ||
         request->target_stat == op.target_u32)) {
      value = request->param_f32;
      overridden = true;
    }
    if (!overridden) {
      value *= scale;
    }
    out.MultiplyPercentMultRaw(op.target_u32, 1.0f + value);
    break;
  }
  case ModifierOpCode::STAT_CONVERT_TO_FLAT:
  case ModifierOpCode::STAT_CONVERT_TO_PERCENT_ADD: {
    // 读取 Pass 1 只读快照；空指针或源越界时安全跳过（视为 0 贡献）。
    if (ctx.pass1_stats == nullptr ||
        op.source_u32 >= Detail::kStatAccumCount) {
      break;
    }
    const float delta = ctx.pass1_stats[op.source_u32] * op.param_f32 * scale;
    if (opcode == ModifierOpCode::STAT_CONVERT_TO_FLAT) {
      out.AddFlatRaw(op.target_u32, delta);
    } else {
      out.AddPercentAddRaw(op.target_u32, delta);
    }
    break;
  }
  case ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT:
  case ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_ADD:
  case ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_MULT: {
    const float sourceValue =
        ctx.GetDynamicSourceValue(op.source_u32, statusSkillId);
    const float delta = sourceValue * op.param_f32 * scale;
    if (opcode == ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT) {
      out.AddFlatRaw(op.target_u32, delta);
    } else if (opcode == ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_ADD) {
      out.AddPercentAddRaw(op.target_u32, delta);
    } else {
      // 54：按 (1 + delta) 叠乘进 percent_mult 桶。
      out.MultiplyPercentMultRaw(op.target_u32, 1.0f + delta);
    }
    break;
  }
  default:
    break;
  }
}

// ModifierDelta 属性桶适配器：让旧 API 与新零堆入口共享同一算子核心逻辑。
struct DeltaStatAccum {
  ModifierDelta &delta;

  void AddFlatRaw(const uint32_t statType, const float value) {
    delta.flat[statType] += value;
  }
  void AddPercentAddRaw(const uint32_t statType, const float value) {
    delta.percent_add[statType] += value;
  }
  void MultiplyPercentMultRaw(const uint32_t statType, const float factor) {
    const auto it = delta.percent_mult.find(statType);
    if (it == delta.percent_mult.end()) {
      delta.percent_mult.emplace(statType, factor);
      return;
    }
    it->second *= factor;
  }
};

// 对单条 registry 记录做 v3 filter 匹配并按类别掩码累积到 ModifierDelta。
// request 非空时，其 overrides 仅作用于 op.target_u32 == target_stat 的乘算算子。
void EvaluateRuntimeRecord(const ModifierRuntimeRegistry &registry,
                           const ModifierRuntimeRecord &record,
                           const ModifierEvalContext &ctx,
                           const ModifierRecordRequest *request,
                           const ModifierOpCategory categories,
                           ModifierDelta &out) {
  const ModifierRuntimeFilter *filter = registry.GetFilter(record);
  if (filter == nullptr) {
    return;
  }

  const auto skillWhitelist = registry.GetSkillWhitelist(*filter);
  const auto nodeWhitelist = registry.GetNodeWhitelist(*filter);
  if (!MatchesFilters(*filter, skillWhitelist, nodeWhitelist, ctx)) {
    return;
  }

  const uint16_t effectivePoints = ResolveEffectivePoints(nodeWhitelist, ctx);
  if (effectivePoints == 0) {
    return;
  }

  const float pointsScale = static_cast<float>(effectivePoints);
  DeltaStatAccum statOut{out};
  for (const auto &op : registry.GetOps(record)) {
    const ModifierOpCode opcode = static_cast<ModifierOpCode>(op.opcode);
    if (!HasOpCategory(categories, CategoryOfOp(opcode))) {
      continue;
    }

    const float flagsScale = ResolveOpScale(op, *filter, ctx, nodeWhitelist);
    if (IsStatAccumOpCode(opcode)) {
      if (flagsScale == 0.0f) {
        continue;
      }
      const float statScale = op.flags != 0u ? flagsScale : 1.0f;
      ApplyStatOpCore(op, statScale, request, filter->required_status_skill_id,
                      ctx, statOut);
      continue;
    }

    if (op.flags != 0u && flagsScale == 0.0f) {
      continue;
    }
    const float nonStatScale =
        op.flags != 0u
            ? flagsScale
            : (IsSkillDeliveryOpCode(opcode) ? pointsScale : 1.0f);
    ApplyOp(opcode, op.target_u32, op.param_f32, nonStatScale, op.param_f32,
            out);
  }
}

// 单条记录的零堆属性桶求值：不分配任何堆内存，只写入 StatAccumBuffer。
void EvaluateRuntimeRecordStats(const ModifierRuntimeRegistry &registry,
                                const ModifierRuntimeRecord &record,
                                const ModifierEvalContext &ctx,
                                const ModifierRecordRequest *request,
                                const ModifierOpCategory categories,
                                StatAccumBuffer &out) {
  // 记录若不含本次请求类别（Stats / DynamicStats）的算子，直接跳过，
  // 避免两阶段求值中为无关记录重复做过滤器与状态层数判定。
  const auto ops = registry.GetOps(record);
  bool hasCategoryOp = false;
  for (const auto &op : ops) {
    if (HasOpCategory(categories,
                      CategoryOfOp(static_cast<ModifierOpCode>(op.opcode)))) {
      hasCategoryOp = true;
      break;
    }
  }
  if (!hasCategoryOp) {
    return;
  }
  const ModifierRuntimeFilter *filter = registry.GetFilter(record);
  if (filter == nullptr) {
    return;
  }
  const auto skillWhitelist = registry.GetSkillWhitelist(*filter);
  const auto nodeWhitelist = registry.GetNodeWhitelist(*filter);
  if (!MatchesFilters(*filter, skillWhitelist, nodeWhitelist, ctx)) {
    return;
  }
  // 与 ModifierDelta 路径保持一致：记录级有效点数为 0（白名单节点全未加点）
  // 时整条记录跳过，避免两条入口对同一 ctx 给出不同结果。
  if (ResolveEffectivePoints(nodeWhitelist, ctx) == 0) {
    return;
  }
  // 复用首轮取得的算子 span，避免同一记录重复查找快照。
  for (const auto &op : ops) {
    const ModifierOpCode opcode = static_cast<ModifierOpCode>(op.opcode);
    if (!HasOpCategory(categories, CategoryOfOp(opcode))) {
      continue;
    }
    if (!IsStatAccumOpCode(opcode)) {
      continue;
    }
    float statScale = 1.0f;
    if (op.flags != 0u) {
      statScale = ResolveOpScale(op, *filter, ctx, nodeWhitelist);
      if (statScale == 0.0f) {
        continue;
      }
    }
    ApplyStatOpCore(op, statScale, request, filter->required_status_skill_id,
                    ctx, out);
  }
}

} // namespace

bool IsSkillDeliveryOpCode(const ModifierOpCode opcode) {
  return CategoryOfOp(opcode) == ModifierOpCategory::SkillDelivery;
}

void ModifierDelta::AddFlat(const uint32_t statType, const float value) {
  flat[statType] += value;
}

void ModifierDelta::AddPercentAdd(const uint32_t statType, const float value) {
  percent_add[statType] += value;
}

void ModifierDelta::AddPercentMult(const uint32_t statType, const float value) {
  const auto it = percent_mult.find(statType);
  if (it == percent_mult.end()) {
    percent_mult.emplace(statType, 1.0f + value);
    return;
  }
  it->second *= (1.0f + value);
}

void ModifierDelta::AddSkillLevel(const uint32_t skillId, const float value) {
  skill_levels[skillId] += value;
}

void ModifierDelta::AddManaCostMultiplier(const uint32_t skillId,
                                          const float mult) {
  const auto it = mana_cost_mult.find(skillId);
  if (it == mana_cost_mult.end()) {
    mana_cost_mult.emplace(skillId, mult);
    return;
  }
  it->second *= mult;
}

void ModifierDelta::AddSkillMoreDamageMult(const uint32_t skillId,
                                           const float mult) {
  const auto it = skill_more_damage_mult.find(skillId);
  if (it == skill_more_damage_mult.end()) {
    skill_more_damage_mult.emplace(skillId, mult);
    return;
  }
  it->second *= mult;
}

void ModifierDelta::AddSkillCooldownFlat(const uint32_t skillId,
                                         const float value) {
  skill_cooldown_flat[skillId] += value;
}

void ModifierDelta::AddSkillCooldownMult(const uint32_t skillId,
                                         const float mult) {
  const auto it = skill_cooldown_mult.find(skillId);
  if (it == skill_cooldown_mult.end()) {
    skill_cooldown_mult.emplace(skillId, mult);
    return;
  }
  it->second *= mult;
}

void ModifierDelta::AddSkillCharges(const uint32_t skillId, const int value) {
  skill_charges_add[skillId] += value;
}

void ModifierDelta::AddSkillBonusCrit(const uint32_t skillId,
                                      const float value) {
  skill_bonus_crit[skillId] += value;
}

void ModifierDelta::AddSkillAreaMult(const uint32_t skillId,
                                     const float mult) {
  const auto it = skill_area_mult.find(skillId);
  if (it == skill_area_mult.end()) {
    skill_area_mult.emplace(skillId, mult);
    return;
  }
  it->second *= mult;
}

void ModifierDelta::AddSkillProjectiles(const uint32_t skillId,
                                        const int value) {
  skill_projectiles_add[skillId] += value;
}

void ModifierDelta::AddSkillManaCostFlat(const uint32_t skillId,
                                         const float value) {
  skill_mana_cost_flat[skillId] += value;
}

void ModifierDelta::AddSkillBonusCritDamage(const uint32_t skillId,
                                            const float value) {
  skill_bonus_crit_damage[skillId] += value;
}

void ModifierDelta::AddSkillRangeMult(const uint32_t skillId,
                                      const float mult) {
  const auto it = skill_range_mult.find(skillId);
  if (it == skill_range_mult.end()) {
    skill_range_mult.emplace(skillId, mult);
    return;
  }
  it->second *= mult;
}

void ModifierDelta::AddSkillDurationFlat(const uint32_t skillId,
                                         const float delta) {
  skill_duration_flat[skillId] += delta;
}

void ModifierDelta::AddSkillSpeedMult(const uint32_t skillId,
                                      const float mult) {
  const auto it = skill_speed_mult.find(skillId);
  if (it == skill_speed_mult.end()) {
    skill_speed_mult.emplace(skillId, mult);
    return;
  }
  it->second *= mult;
}

void ModifierDelta::AddMonsterEventOnUpdate(const uint32_t affixId) {
  monster_event_on_update_affix_ids.insert(affixId);
}

void ModifierDelta::AddMonsterEventOnHit(const uint32_t affixId) {
  monster_event_on_hit_affix_ids.insert(affixId);
}

void ModifierDelta::AddMonsterEventOnDeath(const uint32_t affixId) {
  monster_event_on_death_affix_ids.insert(affixId);
}

void ModifierDelta::AddMonsterBehaviorOnUpdate(const uint16_t opcode) {
  monster_behavior_on_update_opcodes.insert(opcode);
}

void ModifierDelta::AddMonsterBehaviorOnHit(const uint16_t opcode) {
  monster_behavior_on_hit_opcodes.insert(opcode);
}

void ModifierDelta::AddMonsterBehaviorOnDeath(const uint16_t opcode) {
  monster_behavior_on_death_opcodes.insert(opcode);
}

float ModifierDelta::GetSkillLevelBonus(const uint32_t skillId) const {
  const float wildcard = ReadOr(skill_levels, 0u, 0.0f);
  return wildcard + ReadOr(skill_levels, skillId, 0.0f);
}

float ModifierDelta::GetManaCostMultiplier(const uint32_t skillId) const {
  // key 0 为全局通配，对任意技能生效；skillId == 0 时只返回全局系数
  const float globalMult = ReadOr(mana_cost_mult, 0u, 1.0f);
  const float skillMult =
      (skillId != 0u) ? ReadOr(mana_cost_mult, skillId, 1.0f) : 1.0f;
  return globalMult * skillMult;
}

float ModifierDelta::GetSkillMoreDamageMult(const uint32_t skillId) const {
  return ReadOr(skill_more_damage_mult, skillId, 1.0f);
}

float ModifierDelta::GetSkillCooldownFlat(const uint32_t skillId) const {
  return ReadOr(skill_cooldown_flat, skillId, 0.0f);
}

float ModifierDelta::GetSkillCooldownMult(const uint32_t skillId) const {
  return ReadOr(skill_cooldown_mult, skillId, 1.0f);
}

int ModifierDelta::GetSkillCharges(const uint32_t skillId) const {
  const auto it = skill_charges_add.find(skillId);
  return it != skill_charges_add.end() ? it->second : 0;
}

float ModifierDelta::GetSkillBonusCrit(const uint32_t skillId) const {
  return ReadOr(skill_bonus_crit, skillId, 0.0f);
}

float ModifierDelta::GetSkillAreaMult(const uint32_t skillId) const {
  return ReadOr(skill_area_mult, skillId, 1.0f);
}

int ModifierDelta::GetSkillProjectiles(const uint32_t skillId) const {
  const auto it = skill_projectiles_add.find(skillId);
  return it != skill_projectiles_add.end() ? it->second : 0;
}

float ModifierDelta::GetSkillManaCostFlat(const uint32_t skillId) const {
  return ReadOr(skill_mana_cost_flat, skillId, 0.0f);
}

float ModifierDelta::GetSkillBonusCritDamage(const uint32_t skillId) const {
  return ReadOr(skill_bonus_crit_damage, skillId, 0.0f);
}

float ModifierDelta::GetSkillRangeMult(const uint32_t skillId) const {
  return ReadOr(skill_range_mult, skillId, 1.0f);
}

float ModifierDelta::GetSkillDurationFlat(const uint32_t skillId) const {
  return ReadOr(skill_duration_flat, skillId, 0.0f);
}

float ModifierDelta::GetSkillSpeedMult(const uint32_t skillId) const {
  return ReadOr(skill_speed_mult, skillId, 1.0f);
}

void ModifierDelta::MergeFrom(const ModifierDelta &other) {
  if (this == &other) {
    return;
  }

  // 加性容器累加；乘性容器以缺省单位元为基准累乘（首次出现直接落值）。
  const auto mergeAdditive = [](auto &dst, const auto &src) {
    for (const auto &[key, value] : src) {
      dst[key] += value;
    }
  };
  const auto mergeMultiplicative = [](auto &dst, const auto &src) {
    for (const auto &[key, value] : src) {
      const auto it = dst.find(key);
      if (it == dst.end()) {
        dst.emplace(key, value);
      } else {
        it->second *= value;
      }
    }
  };
  const auto mergeSet = [](auto &dst, const auto &src) {
    dst.insert(src.begin(), src.end());
  };

  mergeAdditive(flat, other.flat);
  mergeAdditive(percent_add, other.percent_add);
  mergeMultiplicative(percent_mult, other.percent_mult);
  mergeAdditive(skill_levels, other.skill_levels);
  mergeMultiplicative(mana_cost_mult, other.mana_cost_mult);
  mergeAdditive(skill_cooldown_flat, other.skill_cooldown_flat);
  mergeAdditive(skill_charges_add, other.skill_charges_add);
  mergeAdditive(skill_bonus_crit, other.skill_bonus_crit);
  mergeMultiplicative(skill_more_damage_mult, other.skill_more_damage_mult);
  mergeMultiplicative(skill_cooldown_mult, other.skill_cooldown_mult);
  mergeMultiplicative(skill_area_mult, other.skill_area_mult);
  mergeAdditive(skill_projectiles_add, other.skill_projectiles_add);
  mergeAdditive(skill_mana_cost_flat, other.skill_mana_cost_flat);
  mergeAdditive(skill_bonus_crit_damage, other.skill_bonus_crit_damage);
  mergeMultiplicative(skill_range_mult, other.skill_range_mult);
  mergeAdditive(skill_duration_flat, other.skill_duration_flat);
  mergeMultiplicative(skill_speed_mult, other.skill_speed_mult);
  mergeSet(monster_event_on_update_affix_ids,
           other.monster_event_on_update_affix_ids);
  mergeSet(monster_event_on_hit_affix_ids, other.monster_event_on_hit_affix_ids);
  mergeSet(monster_event_on_death_affix_ids,
           other.monster_event_on_death_affix_ids);
  mergeSet(monster_behavior_on_update_opcodes,
           other.monster_behavior_on_update_opcodes);
  mergeSet(monster_behavior_on_hit_opcodes, other.monster_behavior_on_hit_opcodes);
  mergeSet(monster_behavior_on_death_opcodes,
           other.monster_behavior_on_death_opcodes);
}

ModifierDelta ModifierEvaluator::Evaluate(
    const std::span<const ModifierRecord> records, const ModifierEvalContext &ctx) {
  ModifierDelta out;
  for (const auto &record : records) {
    if (!MatchesFilters(record.filter, ctx)) {
      continue;
    }
    const uint16_t effectivePoints =
        ResolveEffectivePoints(record.filter.node_id_whitelist, ctx);
    if (effectivePoints == 0) {
      continue;
    }
    for (const auto &op : record.ops) {
      const float opScale = IsSkillDeliveryOpCode(op.opcode)
                                ? static_cast<float>(effectivePoints)
                                : 1.0f;
      ApplyOp(op.opcode, op.param_u32, op.param_f32, opScale, op.param_f32,
              out);
    }
  }
  return out;
}

ModifierDelta ModifierEvaluator::Evaluate(
    const ModifierRuntimeRegistry &registry,
    const std::span<const ModifierRecordRequest> requests,
    const ModifierEvalContext &ctx, const ModifierOpCategory categories) {
  ModifierDelta out;
  for (const auto &request : requests) {
    const ModifierRuntimeRecord *record =
        registry.FindRecordById(request.record_id);
    if (record == nullptr) {
      continue;
    }
    EvaluateRuntimeRecord(registry, *record, ctx, &request, categories, out);
  }
  return out;
}

ModifierDelta ModifierEvaluator::Evaluate(
    const ModifierRuntimeRegistry &registry,
    const std::span<const uint32_t> recordIds, const ModifierEvalContext &ctx,
    const ModifierOpCategory categories) {
  ModifierDelta out;
  for (const uint32_t recordId : recordIds) {
    const ModifierRuntimeRecord *record = registry.FindRecordById(recordId);
    if (record == nullptr) {
      continue;
    }
    EvaluateRuntimeRecord(registry, *record, ctx, nullptr, categories, out);
  }
  return out;
}

void ModifierEvaluator::EvaluateStatsInto(
    const ModifierRuntimeRegistry &registry,
    const std::span<const ModifierRecordRequest> requests,
    const ModifierEvalContext &ctx, const ModifierOpCategory categories,
    StatAccumBuffer &out) {
  for (const auto &request : requests) {
    const ModifierRuntimeRecord *record =
        registry.FindRecordById(request.record_id);
    if (record == nullptr) {
      continue;
    }
    EvaluateRuntimeRecordStats(registry, *record, ctx, &request, categories,
                               out);
  }
}

void ModifierEvaluator::EvaluateStatsInto(
    const ModifierRuntimeRegistry &registry,
    const std::span<const uint32_t> recordIds, const ModifierEvalContext &ctx,
    const ModifierOpCategory categories, StatAccumBuffer &out) {
  for (const uint32_t recordId : recordIds) {
    const ModifierRuntimeRecord *record =
        registry.FindRecordById(recordId);
    if (record == nullptr) {
      continue;
    }
    EvaluateRuntimeRecordStats(registry, *record, ctx, nullptr, categories,
                               out);
  }
}

ModifierDelta ModifierEvaluator::EvaluateForEntity(
    const ModifierRuntimeRegistry &registry, entt::registry &entityRegistry,
    const entt::entity target,
    const std::span<const ModifierRecordRequest> requests,
    const ModifierOpCategory categories) {
  // 线程局部上下文复用容器容量；每次调用由 FillEvalContext 完整覆盖当前状态。
  static thread_local ModifierEvalContext ctx;
  ModifierRuntimeState::FillEvalContext(entityRegistry, target, ctx, nullptr);
  return Evaluate(registry, requests, ctx, categories);
}

ModifierDelta ModifierEvaluator::EvaluateForEntity(
    const ModifierRuntimeRegistry &registry, entt::registry &entityRegistry,
    const entt::entity target, const std::span<const uint32_t> recordIds,
    const ModifierOpCategory categories) {
  static thread_local ModifierEvalContext ctx;
  ModifierRuntimeState::FillEvalContext(entityRegistry, target, ctx, nullptr);
  return Evaluate(registry, recordIds, ctx, categories);
}

void ModifierEvaluator::EvaluateStatsIntoForEntity(
    const ModifierRuntimeRegistry &registry, entt::registry &entityRegistry,
    const entt::entity target,
    const std::span<const ModifierRecordRequest> requests,
    const ModifierOpCategory categories, StatAccumBuffer &out) {
  static thread_local ModifierEvalContext ctx;
  ModifierRuntimeState::FillEvalContext(entityRegistry, target, ctx, nullptr);
  EvaluateStatsInto(registry, requests, ctx, categories, out);
}

void ModifierEvaluator::EvaluateStatsIntoForEntity(
    const ModifierRuntimeRegistry &registry, entt::registry &entityRegistry,
    const entt::entity target, const std::span<const uint32_t> recordIds,
    const ModifierOpCategory categories, StatAccumBuffer &out) {
  static thread_local ModifierEvalContext ctx;
  ModifierRuntimeState::FillEvalContext(entityRegistry, target, ctx, nullptr);
  EvaluateStatsInto(registry, recordIds, ctx, categories, out);
}

float ModifierEvaluator::ApplyStat(const float baseValue, const uint32_t statType,
                                   const ModifierDelta &delta) {
  const float flat = ReadOr(delta.flat, statType, 0.0f);
  const float percentAdd = ReadOr(delta.percent_add, statType, 0.0f);
  const float percentMult = ReadOr(delta.percent_mult, statType, 1.0f);
  return (baseValue + flat) * (1.0f + percentAdd) * percentMult;
}

} // namespace NoMoreDay
