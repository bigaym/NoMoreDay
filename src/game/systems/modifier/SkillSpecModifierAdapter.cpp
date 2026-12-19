#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/modifier/SkillSpecModifierAdapter.hpp"

#include "game/foundation/components/DamageType.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/systems/modifier/ModifierEvaluator.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <vector>
#include "game/foundation/components/skill/SkillProfileDefs.hpp"

namespace NoMoreDay {
namespace {

constexpr uint32_t kPhysicalDamageStat =
    static_cast<uint32_t>(StatType::PhysicalDamage);
constexpr uint16_t kPercentMultOpcode =
    static_cast<uint16_t>(ModifierOpCode::ADD_STAT_PERCENT_MULT);

bool HasIntersection(const std::span<const uint32_t> lhs,
                     const std::span<const uint32_t> rhs) {
  for (const uint32_t value : lhs) {
    if (std::find(rhs.begin(), rhs.end(), value) != rhs.end()) {
      return true;
    }
  }
  return false;
}

bool HasTargetedOp(const ModifierRuntimeRegistry &registry,
                   const ModifierRuntimeRecord &record) {
  for (const auto &op : registry.GetOps(record)) {
    if (op.opcode == kPercentMultOpcode && op.target_u32 == kPhysicalDamageStat) {
      return true;
    }
  }
  return false;
}

bool HasSkillDeliveryOp(const ModifierRuntimeRegistry &registry,
                        const ModifierRuntimeRecord &record) {
  for (const auto &op : registry.GetOps(record)) {
    if (IsSkillDeliveryOpCode(static_cast<ModifierOpCode>(op.opcode))) {
      return true;
    }
  }
  return false;
}

std::vector<uint32_t>
ResolveDamageRecordIds(const ModifierRuntimeRegistry &registry,
                       const std::span<const uint32_t> nodeIds) {
  std::vector<uint32_t> recordIds;
  if (nodeIds.empty()) {
    return recordIds;
  }

  for (const auto &record : registry.GetRecords()) {
    const ModifierRuntimeFilter *filter = registry.GetFilter(record);
    if (filter == nullptr) {
      continue;
    }

    const auto nodeWhitelist = registry.GetNodeWhitelist(*filter);
    if (nodeWhitelist.empty() || !HasIntersection(nodeWhitelist, nodeIds)) {
      continue;
    }
    if (!HasTargetedOp(registry, record)) {
      continue;
    }

    recordIds.push_back(record.id);
  }

  std::sort(recordIds.begin(), recordIds.end());
  recordIds.erase(std::unique(recordIds.begin(), recordIds.end()),
                  recordIds.end());
  return recordIds;
}

// 交付记录采集：节点白名单为空视为通配，否则需与已加点节点相交；且算子组含技能交付算子。
// 与 ResolveDamageRecordIds 的目标（ADD_STAT_PERCENT_MULT + 物理伤害）无关，两者独立。
std::vector<uint32_t>
ResolveSkillDeliveryRecordIds(const ModifierRuntimeRegistry &registry,
                              const std::span<const uint32_t> activeNodeIds) {
  std::vector<uint32_t> recordIds;
  if (activeNodeIds.empty()) {
    return recordIds;
  }

  for (const auto &record : registry.GetRecords()) {
    const ModifierRuntimeFilter *filter = registry.GetFilter(record);
    if (filter == nullptr) {
      continue;
    }

    // 空白名单与求值层一致，视为通配（ResolveEffectivePoints 返回 1 点）：
    // 仅当白名单非空且与已加点节点无交集时才跳过。
    const auto nodeWhitelist = registry.GetNodeWhitelist(*filter);
    if (!nodeWhitelist.empty() &&
        !HasIntersection(nodeWhitelist, activeNodeIds)) {
      continue;
    }
    if (!HasSkillDeliveryOp(registry, record)) {
      continue;
    }

    recordIds.push_back(record.id);
  }

  std::sort(recordIds.begin(), recordIds.end());
  recordIds.erase(std::unique(recordIds.begin(), recordIds.end()),
                  recordIds.end());
  return recordIds;
}

// 辅助技能没有专精节点：仅采集节点白名单为空的 SkillDelivery 记录，
// 由技能白名单与标签过滤决定作用范围。
std::vector<uint32_t>
ResolveAuxSkillDeliveryRecordIds(const ModifierRuntimeRegistry &registry) {
  std::vector<uint32_t> recordIds;
  for (const auto &record : registry.GetRecords()) {
    const ModifierRuntimeFilter *filter = registry.GetFilter(record);
    if (filter == nullptr) {
      continue;
    }
    if (!registry.GetNodeWhitelist(*filter).empty()) {
      continue;
    }
    if (!HasSkillDeliveryOp(registry, record)) {
      continue;
    }
    recordIds.push_back(record.id);
  }

  std::sort(recordIds.begin(), recordIds.end());
  recordIds.erase(std::unique(recordIds.begin(), recordIds.end()),
                  recordIds.end());
  return recordIds;
}

// 从同一份加点数据同时产出升序 node_points 与 active_node_ids：
// 求值层 GetPointsForNode 依赖升序前提（否则退化线性扫描），此处显式排序保证。
struct NodePointSnapshot {
  std::vector<NodePointEntry> nodePoints;
  std::vector<uint32_t> activeNodeIds;
};

NodePointSnapshot BuildNodePointSnapshot(const SpecializedSkill &slot) {
  NodePointSnapshot snapshot;
  snapshot.nodePoints.reserve(slot.allocated_points.size());

  for (const auto &[nodeId, points] : slot.allocated_points) {
    if (points > 0) {
      snapshot.nodePoints.push_back(
          NodePointEntry{nodeId, static_cast<uint16_t>(points)});
    }
  }

  std::sort(snapshot.nodePoints.begin(), snapshot.nodePoints.end(),
            [](const NodePointEntry &lhs, const NodePointEntry &rhs) {
              return lhs.node_id < rhs.node_id;
            });

  snapshot.activeNodeIds.reserve(snapshot.nodePoints.size());
  for (const NodePointEntry &entry : snapshot.nodePoints) {
    snapshot.activeNodeIds.push_back(entry.node_id);
  }

#ifndef NDEBUG
  // active_node_ids 与 node_points 必须始终同源（同一份加点），否则求值的过滤层
  // 与点数层会分叉；仅调试期校验，发布期零开销。
  assert(snapshot.activeNodeIds.size() == snapshot.nodePoints.size());
  for (size_t i = 0; i < snapshot.nodePoints.size(); ++i) {
    assert(snapshot.activeNodeIds[i] == snapshot.nodePoints[i].node_id);
  }
#endif
  return snapshot;
}

bool IsWeaponMaskWildcard(const uint32_t weaponMask) {
  return weaponMask == 0u || weaponMask == 0xFFFFFFFFu ||
         weaponMask == 0xFFFFu;
}

// 复刻 ModifierEvaluator 的过滤器匹配（节点白名单已由调用方保证为空）。
bool MatchesAuxFilter(const ModifierRuntimeRegistry &registry,
                      const ModifierRuntimeFilter &filter,
                      const ModifierEvalContext &ctx) {
  if (filter.profession_mask != 0ull) {
    if (ctx.profession_id >= 64u) {
      return false;
    }
    if ((filter.profession_mask & (1ull << ctx.profession_id)) == 0ull) {
      return false;
    }
  }

  const auto skillWhitelist = registry.GetSkillWhitelist(filter);
  if (!skillWhitelist.empty() &&
      std::find(skillWhitelist.begin(), skillWhitelist.end(), ctx.skill_id) ==
          skillWhitelist.end()) {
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
  if (!IsWeaponMaskWildcard(filter.weapon_class_mask) &&
      (filter.weapon_class_mask & ctx.weapon_class_mask) == 0u) {
    return false;
  }
  if (filter.equip_slot_mask != 0u &&
      (filter.equip_slot_mask & ctx.equip_slot_mask) == 0u) {
    return false;
  }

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
      !HasConditionFlag(ctx.condition_flags, ModifierConditionFlags::HasBarrier) &&
      !(ctx.current_barrier > 0.0f)) {
    return false;
  }
  return true;
}

float ResolveAuxOpScale(const ModifierRuntimeOp &op,
                        const ModifierRuntimeFilter &filter,
                        const ModifierEvalContext &ctx) {
  if ((op.flags & static_cast<uint16_t>(ModifierOpFlags::ScaleByNodePoints)) !=
      0u) {
    // 辅助技能无节点白名单，有效点数恒为 1。
    return 1.0f;
  }
  if ((op.flags & static_cast<uint16_t>(ModifierOpFlags::ScaleByStatusStacks)) !=
      0u) {
    return static_cast<float>(ctx.GetStatusStacks(op.source_u32));
  }
  if ((op.flags & static_cast<uint16_t>(ModifierOpFlags::ScaleByDynamicSource)) !=
      0u) {
    return ctx.GetDynamicSourceValue(op.source_u32,
                                     filter.required_status_skill_id);
  }
  return 1.0f;
}

} // namespace

std::vector<uint32_t> SkillSpecModifierAdapter::CollectAllocatedNodeIds(
    const SpecializedSkill &activeSkillSlot) {
  std::vector<uint32_t> ids;
  ids.reserve(activeSkillSlot.allocated_points.size());

  for (const auto &[nodeId, points] : activeSkillSlot.allocated_points) {
    if (points > 0) {
      ids.push_back(nodeId);
    }
  }

  std::sort(ids.begin(), ids.end());
  return ids;
}

ModifierDelta SkillSpecModifierAdapter::EvaluateSkillDeliveryDeltas(
    const uint32_t skillId, const Tag skillTags,
    const SpecializedSkill &activeSkillSlot) {
  auto &runtimeRegistry = ModifierRuntimeRegistry::Get();
  if (!runtimeRegistry.EnsureLoaded()) {
    return ModifierDelta{};
  }

  const NodePointSnapshot snapshot = BuildNodePointSnapshot(activeSkillSlot);
  const auto recordIds =
      ResolveSkillDeliveryRecordIds(runtimeRegistry, snapshot.activeNodeIds);
  if (recordIds.empty()) {
    return ModifierDelta{};
  }

  ModifierEvalContext ctx;
  ctx.skill_id = skillId;
  ctx.skill_tags = skillTags;
  ctx.active_node_ids = snapshot.activeNodeIds;
  ctx.node_points = snapshot.nodePoints;

  // 仅应用 SkillDelivery 类别（opcode 30..42）：采集记录若同时携带 Stats 类别算子
  // （如 MANA_COST_MULT），不得被折叠进交付 delta 而误改法耗等参数。
  return ModifierEvaluator::Evaluate(
      runtimeRegistry,
      std::span<const uint32_t>(recordIds.data(), recordIds.size()), ctx,
      ModifierOpCategory::SkillDelivery);
}

ModifierDelta SkillSpecModifierAdapter::EvaluateSkillDeliveryDeltas(
    const uint32_t skillId, const Tag skillTags) {
  auto &runtimeRegistry = ModifierRuntimeRegistry::Get();
  if (!runtimeRegistry.EnsureLoaded()) {
    return ModifierDelta{};
  }

  const auto recordIds = ResolveAuxSkillDeliveryRecordIds(runtimeRegistry);
  if (recordIds.empty()) {
    return ModifierDelta{};
  }

  ModifierEvalContext ctx;
  ctx.skill_id = skillId;
  ctx.skill_tags = skillTags;

  return ModifierEvaluator::Evaluate(
      runtimeRegistry,
      std::span<const uint32_t>(recordIds.data(), recordIds.size()), ctx,
      ModifierOpCategory::SkillDelivery);
}

void SkillSpecModifierAdapter::EvaluateAuxSkillDeliveryDeltasInto(
    const uint32_t skillId, const Tag skillTags,
    SkillDeliveryDeltaPOD &out) {
  out = SkillDeliveryDeltaPOD{};
  auto &runtimeRegistry = ModifierRuntimeRegistry::Get();
  if (!runtimeRegistry.EnsureLoaded()) {
    return;
  }

  ModifierEvalContext ctx;
  ctx.skill_id = skillId;
  ctx.skill_tags = skillTags;

  for (const auto &record : runtimeRegistry.GetRecords()) {
    const ModifierRuntimeFilter *filter = runtimeRegistry.GetFilter(record);
    if (filter == nullptr) {
      continue;
    }
    if (!runtimeRegistry.GetNodeWhitelist(*filter).empty()) {
      continue;
    }
    if (!HasSkillDeliveryOp(runtimeRegistry, record)) {
      continue;
    }
    if (!MatchesAuxFilter(runtimeRegistry, *filter, ctx)) {
      continue;
    }

    // 记录可能含多个同类技能交付算子，按序累积，语义与 ModifierDelta 一致。
    for (const auto &op : runtimeRegistry.GetOps(record)) {
      const ModifierOpCode opcode = static_cast<ModifierOpCode>(op.opcode);
      if (!IsSkillDeliveryOpCode(opcode)) {
        continue;
      }
      const float flagsScale = ResolveAuxOpScale(op, *filter, ctx);
      if (op.flags != 0u && flagsScale == 0.0f) {
        continue;
      }
      const float scale =
          op.flags != 0u ? flagsScale : 1.0f; // 辅助技能有效点数恒为 1
      const uint32_t key = op.target_u32;
      const float scaled = op.param_f32 * scale;
      switch (opcode) {
      case ModifierOpCode::SKILL_MORE_DAMAGE_MULT:
        if (key == skillId) {
          out.more_damage_mult *= (1.0f + scaled);
        }
        break;
      case ModifierOpCode::SKILL_COOLDOWN_FLAT:
        if (key == skillId) {
          out.cooldown_flat += scaled;
        }
        break;
      case ModifierOpCode::SKILL_COOLDOWN_MULT:
        if (key == skillId) {
          out.cooldown_mult *= (1.0f + scaled);
        }
        break;
      case ModifierOpCode::SKILL_CHARGES_ADD:
        if (key == skillId) {
          out.charges_add += static_cast<int>(scaled);
        }
        break;
      case ModifierOpCode::SKILL_BONUS_CRIT:
        if (key == skillId) {
          out.bonus_crit += scaled;
        }
        break;
      case ModifierOpCode::SKILL_BONUS_CRIT_DAMAGE:
        if (key == skillId) {
          out.bonus_crit_damage += scaled;
        }
        break;
      case ModifierOpCode::SKILL_MANA_COST_MULT:
        // 与 GetManaCostMultiplier 一致：key 0 为全局通配。
        if (key == 0u || key == skillId) {
          out.mana_cost_mult *= std::max(0.0f, 1.0f - scaled);
        }
        break;
      case ModifierOpCode::SKILL_MANA_COST_FLAT:
        if (key == skillId) {
          out.mana_cost_flat += scaled;
        }
        break;
      case ModifierOpCode::SKILL_AREA_MULT:
        if (key == skillId) {
          out.area_mult *= (1.0f + scaled);
        }
        break;
      case ModifierOpCode::SKILL_PROJECTILES_ADD:
        if (key == skillId) {
          out.projectiles_add += static_cast<int>(scaled);
        }
        break;
      case ModifierOpCode::SKILL_RANGE_MULT:
        if (key == skillId) {
          out.range_mult *= (1.0f + scaled);
        }
        break;
      case ModifierOpCode::SKILL_DURATION_FLAT:
        if (key == skillId) {
          out.duration_flat += scaled;
        }
        break;
      case ModifierOpCode::SKILL_SPEED_MULT:
        if (key == skillId) {
          out.speed_mult *= (1.0f + scaled);
        }
        break;
      default:
        break;
      }
    }
  }
}

float SkillSpecModifierAdapter::EvaluateDamageMultiplier(
    const uint32_t skillId, const Tag skillTags,
    const std::span<const uint32_t> nodeIds) {
  auto &runtimeRegistry = ModifierRuntimeRegistry::Get();
  if (!runtimeRegistry.EnsureLoaded()) {
    return 1.0f;
  }

  const auto recordIds = ResolveDamageRecordIds(runtimeRegistry, nodeIds);
  if (recordIds.empty()) {
    return 1.0f;
  }

  ModifierEvalContext ctx;
  ctx.skill_id = skillId;
  ctx.skill_tags = skillTags;
  ctx.active_node_ids.assign(nodeIds.begin(), nodeIds.end());

  // 仅取属性乘算贡献，显式排除 SkillDelivery：交付算子由
  // EvaluateSkillDeliveryDeltas 单独消费，不得混入伤害乘算路径。
  const auto delta = ModifierEvaluator::Evaluate(
      runtimeRegistry,
      std::span<const uint32_t>(recordIds.data(), recordIds.size()), ctx,
      ModifierOpCategory::Stats | ModifierOpCategory::Events |
          ModifierOpCategory::Behavior);
  return ModifierEvaluator::ApplyStat(1.0f, kPhysicalDamageStat, delta);
}

float SkillSpecModifierAdapter::ApplyHeavyMomentum(
    const float baseline, const uint32_t skillId, const Tag skillTags,
    const std::span<const uint32_t> nodeIds) {
  return baseline * EvaluateDamageMultiplier(skillId, skillTags, nodeIds);
}

void SkillSpecModifierAdapter::ApplyHeavyMomentumToDamageMultipliers(
    std::array<float, 6> &damageMultipliers,
    const uint32_t skillId,
    const Tag skillTags,
    const std::span<const uint32_t> nodeIds) {
  const float heavyMomentumMultiplier =
      EvaluateDamageMultiplier(skillId, skillTags, nodeIds);
  if (heavyMomentumMultiplier == 1.0f) {
    return;
  }

  damageMultipliers[static_cast<uint8_t>(DamageType::Physical)] *=
      heavyMomentumMultiplier;
}

} // namespace NoMoreDay
