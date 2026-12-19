#pragma once

#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/data/TagRegistry.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace NoMoreDay {

enum class ModifierOpCode : uint16_t {
  ADD_STAT_FLAT = 0,
  ADD_STAT_PERCENT_ADD = 1,
  ADD_STAT_PERCENT_MULT = 2,
  ADD_SKILL_LEVEL = 3,
  MANA_COST_MULT = 4,
  MONSTER_EVENT_ON_UPDATE = 5,
  MONSTER_EVENT_ON_HIT = 6,
  MONSTER_EVENT_ON_DEATH = 7,
  MONSTER_BEHAVIOR_MOLTEN_UPDATE = 8,
  MONSTER_BEHAVIOR_VAMPIRIC_ON_HIT = 9,
  MONSTER_BEHAVIOR_TELEPORTER_UPDATE = 10,
  MONSTER_BEHAVIOR_FROZEN_UPDATE = 11,
  MONSTER_BEHAVIOR_MANA_SIPHON_UPDATE = 12,
  MONSTER_BEHAVIOR_SHIELDING_UPDATE = 13,
  MONSTER_BEHAVIOR_VORTEX_UPDATE = 14,
  MONSTER_BEHAVIOR_WALLER_UPDATE = 15,
  MONSTER_BEHAVIOR_NULLIFIER_ON_HIT = 16,
  MONSTER_BEHAVIOR_ENTANGLER_ON_HIT = 17,
  MONSTER_BEHAVIOR_TOXIC_ON_DEATH = 18,
  MONSTER_BEHAVIOR_MIRROR_IMAGE_ON_TAKE_DAMAGE = 19,
  MONSTER_BEHAVIOR_STORM_STRIDER_ON_TAKE_DAMAGE = 20,
  MONSTER_BEHAVIOR_SOUL_EATER_ON_ENEMY_DEATH = 21,
  MONSTER_BEHAVIOR_BERSERKER_UPDATE = 22,
  MONSTER_BEHAVIOR_VOIDZONE_UPDATE = 23,
  MONSTER_BEHAVIOR_SUPPRESSOR_UPDATE = 24,
  MONSTER_BEHAVIOR_AVENGER_ON_NEARBY_DEATH = 25,
  MONSTER_BEHAVIOR_SOUL_LINK_UPDATE = 26,
  MONSTER_BEHAVIOR_STORM_UPDATE = 27,
  MONSTER_BEHAVIOR_VOID_ON_HIT = 28,

  // 技能交付参数算子 (30..42)：param_u32 恒为技能 ID（delta 容器键），
  // param_f32 为每点幅度；应用时按节点分配点数 N 线性缩放（见设计 §3.2.1）。
  SKILL_MORE_DAMAGE_MULT = 30, // 每点 More 加成（0.10 = 每点 +10%，负值合法）
  SKILL_COOLDOWN_FLAT = 31,    // 每点绝对秒数（负值 = 减冷却）
  SKILL_COOLDOWN_MULT = 32,    // 每点乘算偏移（0.15 = 每点 +15% CD）
  SKILL_CHARGES_ADD = 33,      // 每点平加充能数（1.0 = 每点 +1 充能）
  SKILL_BONUS_CRIT = 34,       // 每点平加暴击率（0.02 = 每点 +2%）
  SKILL_AREA_MULT = 35,        // 每点范围乘算偏移（0.20 = 每点 +20%）
  SKILL_MANA_COST_MULT = 36,   // 每点法耗折扣（0.15 = 每点 −15%，下限 0）
  // param_f32 为每点投射物数量，1.0 = 每点 +1；求值后向零取整为整数增量。
  SKILL_PROJECTILES_ADD = 37,
  // 每点绝对法耗增减，负值 = 减免；加性累加，法耗下限 0 由消费端负责。
  SKILL_MANA_COST_FLAT = 38,
  // 每点额外暴击伤害（百分点），加性累加。
  SKILL_BONUS_CRIT_DAMAGE = 39,
  // 每点射程乘算偏移（0.10 = 每点 +10%），乘性累乘。
  SKILL_RANGE_MULT = 40,
  // Batch 2 新增：每点持续时间绝对秒数增减（0.5 = 每点 +0.5s），加性累加。
  SKILL_DURATION_FLAT = 41,
  // Batch 2 新增：每点弹速/下落速度相对乘算偏移（0.25 = 每点 +25%），乘性累乘。
  SKILL_SPEED_MULT = 42,

  // UMR v3 动态属性算子 (50..54)：读取 Pass 1 属性或动态源缩放目标属性。
  // target_u32 为目标 StatType；source_u32 为源 StatType 或 DynamicSourceKind。
  STAT_CONVERT_TO_FLAT = 50,         // pass1_stats[source] * param_f32 加到 Flat
  STAT_CONVERT_TO_PERCENT_ADD = 51,  // pass1_stats[source] * param_f32 加到 PercentAdd
  DYNAMIC_SCALE_STAT_FLAT = 52,      // 动态源值 * param_f32 加到 Flat
  DYNAMIC_SCALE_STAT_PERCENT_ADD = 53, // 动态源值 * param_f32 加到 PercentAdd
  DYNAMIC_SCALE_STAT_PERCENT_MULT = 54, // (1 + 动态源值 * param_f32) 叠乘 PercentMult
};

/**
 * @brief 求值算子类别位掩码。
 *
 * 供窄入口按需跳过无关算子组：例如怪物行为系统每帧只消费行为 opcode，
 * 传入 Behavior 后求值循环不会为属性/事件算子做无序容器插入，避免白算。
 */
enum class ModifierOpCategory : uint32_t {
  None = 0u,
  Stats = 1u << 0,
  Events = 1u << 1,
  Behavior = 1u << 2,
  SkillDelivery = 1u << 3,
  DynamicStats = 1u << 4,
  All = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4),
};

[[nodiscard]] constexpr ModifierOpCategory
operator|(const ModifierOpCategory lhs, const ModifierOpCategory rhs) {
  return static_cast<ModifierOpCategory>(static_cast<uint32_t>(lhs) |
                                         static_cast<uint32_t>(rhs));
}

[[nodiscard]] constexpr ModifierOpCategory
operator&(const ModifierOpCategory lhs, const ModifierOpCategory rhs) {
  return static_cast<ModifierOpCategory>(static_cast<uint32_t>(lhs) &
                                         static_cast<uint32_t>(rhs));
}

[[nodiscard]] constexpr bool HasOpCategory(const ModifierOpCategory set,
                                           const ModifierOpCategory flag) {
  return (static_cast<uint32_t>(set) & static_cast<uint32_t>(flag)) != 0u;
}

// target_stat 通配值：表示覆盖记录内全部乘算算子，而不限定目标属性。
inline constexpr uint32_t kAllStatTargets = 0xFFFFFFFFu;

// 运行时算子缩放标记：决定 param_f32 的幅度来源。
// 1 << 4 及更高位保留，不定义 ClampMax（钳位由 AttributePipeline 与状态层负责）。
enum class ModifierOpFlags : uint16_t {
  None = 0u,
  ScaleByNodePoints = 1u << 0,
  ScaleByStatusStacks = 1u << 1,
  ScaleByDynamicSource = 1u << 2,
  ScaleByBladeStacks = 1u << 3,
};

[[nodiscard]] constexpr ModifierOpFlags operator|(const ModifierOpFlags lhs,
                                                  const ModifierOpFlags rhs) {
  return static_cast<ModifierOpFlags>(static_cast<uint16_t>(lhs) |
                                      static_cast<uint16_t>(rhs));
}

[[nodiscard]] constexpr ModifierOpFlags operator&(const ModifierOpFlags lhs,
                                                  const ModifierOpFlags rhs) {
  return static_cast<ModifierOpFlags>(static_cast<uint16_t>(lhs) &
                                      static_cast<uint16_t>(rhs));
}

[[nodiscard]] constexpr bool HasOpFlag(const uint16_t flags,
                                       const ModifierOpFlags flag) {
  return (flags & static_cast<uint16_t>(flag)) != 0u;
}

// 动态缩放算子的数据源类型（source_u32 取值）。
enum class DynamicSourceKind : uint32_t {
  MissingHpPercent = 1,   // 已损生命百分比 0..100
  CurrentHpPercent = 2,   // 当前生命百分比 0..100
  CurrentMana = 3,        // 当前法力绝对值
  CurrentBarrier = 4,     // 当前屏障绝对值
  ActiveStatusStacks = 5, // 指定状态技能的当前层数
  ActiveAuraCount = 6,    // 当前激活光环状态数量
  Intelligence = 7,       // 主属性智力终值（Pass 1 快照）
};

// 过滤器条件位掩码（ModifierRuntimeFilter::condition_flags 取值）。
enum class ModifierConditionFlags : uint32_t {
  None = 0u,
  LowHealth = 1u << 0,
  FullHealth = 1u << 1,
  Stationary = 1u << 2,
  Moving = 1u << 3,
  SwordRiding = 1u << 4,
  HasBarrier = 1u << 5,
};

[[nodiscard]] constexpr ModifierConditionFlags
operator|(const ModifierConditionFlags lhs, const ModifierConditionFlags rhs) {
  return static_cast<ModifierConditionFlags>(static_cast<uint32_t>(lhs) |
                                             static_cast<uint32_t>(rhs));
}

[[nodiscard]] constexpr ModifierConditionFlags
operator&(const ModifierConditionFlags lhs, const ModifierConditionFlags rhs) {
  return static_cast<ModifierConditionFlags>(static_cast<uint32_t>(lhs) &
                                             static_cast<uint32_t>(rhs));
}

[[nodiscard]] constexpr bool
HasConditionFlag(const uint32_t flags, const ModifierConditionFlags flag) {
  return (flags & static_cast<uint32_t>(flag)) != 0u;
}

struct ModifierFilter {
  uint64_t profession_mask = 0;
  std::vector<uint32_t> skill_id_whitelist;
  uint64_t required_skill_tags_all = 0;
  uint64_t forbidden_skill_tags_any = 0;
  uint32_t weapon_class_mask = 0xFFFFFFFFu;
  uint32_t equip_slot_mask = 0;
  std::vector<uint32_t> node_id_whitelist;
};

struct ModifierOp {
  ModifierOpCode opcode = ModifierOpCode::ADD_STAT_FLAT;
  uint32_t param_u32 = 0;
  float param_f32 = 0.0f;
};

struct ModifierRecord {
  ModifierFilter filter;
  std::vector<ModifierOp> ops;
};

// 单个专精节点的已分配点数，供求值层按点数线性缩放算子数值。
struct NodePointEntry {
  uint32_t node_id = 0;
  uint16_t points = 0;
};

// 运行时求值上下文中单个激活状态快照。
struct StatusStackView {
  uint32_t status_skill_id = 0;
  int16_t stacks = 0;
};

struct ModifierEvalContext {
  uint32_t profession_id = 0;
  uint32_t skill_id = 0;
  Tag skill_tags = Tag::None;
  uint32_t weapon_class_mask = 0xFFFFFFFFu;
  uint32_t equip_slot_mask = 0xFFFFFFFFu;
  std::vector<uint32_t> active_node_ids;
  // 按 node_id 升序排列（调用方保证排序），与 active_node_ids 由同一份加点数据填充。
  std::vector<NodePointEntry> node_points;
  // 当前激活状态快照，最多 32 项，按 active_status_count 截断。
  // 仅 [0, active_status_count) 区间有效，避免热路径上整表清零/拷贝。
  std::array<StatusStackView, 32> active_statuses;
  uint8_t active_status_count = 0;
  // 条件位掩码，取值见 ModifierConditionFlags。
  uint32_t condition_flags = 0;
  float current_hp_pct = 100.0f;
  float missing_hp_pct = 0.0f;
  float current_mana = 0.0f;
  float current_barrier = 0.0f;
  uint8_t active_aura_count = 0;
  // 当前剑意层数（BladeResourceComponent.current）；非剑意资源实体保持 0，
  // 供 ScaleByBladeStacks 与剑意层动态缩放实时读取，无需每帧重建组件。
  int16_t blade_stacks = 0;
  // 超出 32 槽状态快照而未写入 active_statuses 的条目数（饱和计数）。
  uint32_t overflow_status_count = 0;
  // Pass 1 栈上只读属性数组（长度 StatType::Count），供 Pass 2 转换/动态算子读取。
  const float* pass1_stats = nullptr;

  // 查找节点已分配点数；未分配返回 0。
  // 约定 node_points 按 node_id 升序（调用方排序），故先用 lower_bound 命中；
  // 未命中时再线性精确扫描兜底，保证表未排序时结果依然正确，
  // 且避免每次调用都做 O(n) 的 std::is_sorted 校验而抵消二分收益。
  [[nodiscard]] uint16_t GetPointsForNode(const uint32_t nodeId) const {
    const auto it = std::lower_bound(
        node_points.begin(), node_points.end(), nodeId,
        [](const NodePointEntry &entry, const uint32_t id) {
          return entry.node_id < id;
        });
    if (it != node_points.end() && it->node_id == nodeId) {
      return it->points;
    }
    for (const NodePointEntry &entry : node_points) {
      if (entry.node_id == nodeId) {
        return entry.points;
      }
    }
    return 0;
  }

  // 查询指定状态技能当前层数；未激活返回 0。
  [[nodiscard]] int32_t GetStatusStacks(const uint32_t statusSkillId) const {
    if (statusSkillId == 0u) {
      return 0;
    }
    const uint32_t count = std::min<uint32_t>(
        active_status_count, static_cast<uint32_t>(active_statuses.size()));
    for (uint32_t i = 0; i < count; ++i) {
      if (active_statuses[i].status_skill_id == statusSkillId) {
        return active_statuses[i].stacks;
      }
    }
    return 0;
  }

  // 解析记录级有效点数（零堆查询）：
  // 1. 白名单为空或未填 node_points -> 1（非专精域记录单次生效）；
  // 2. 否则取白名单中第一个已加点（points > 0）的节点，全为 0 点返回 0。
  [[nodiscard]] uint16_t
  ResolveEffectivePoints(const std::span<const uint32_t> nodeWhitelist) const {
    if (nodeWhitelist.empty() || node_points.empty()) {
      return 1;
    }
    for (const uint32_t nodeId : nodeWhitelist) {
      const uint16_t points = GetPointsForNode(nodeId);
      if (points > 0) {
        return points;
      }
    }
    return 0;
  }

  // 按 DynamicSourceKind 读取动态源数值；状态层数源需传入对应 status_skill_id。
  [[nodiscard]] float
  GetDynamicSourceValue(const uint32_t sourceKind,
                        const uint32_t statusSkillId = 0u) const {
    switch (static_cast<DynamicSourceKind>(sourceKind)) {
    case DynamicSourceKind::MissingHpPercent:
      return missing_hp_pct;
    case DynamicSourceKind::CurrentHpPercent:
      return current_hp_pct;
    case DynamicSourceKind::CurrentMana:
      return current_mana;
    case DynamicSourceKind::CurrentBarrier:
      return current_barrier;
    case DynamicSourceKind::ActiveStatusStacks:
      return static_cast<float>(GetStatusStacks(statusSkillId));
    case DynamicSourceKind::ActiveAuraCount:
      return static_cast<float>(active_aura_count);
    case DynamicSourceKind::Intelligence:
      if (pass1_stats != nullptr) {
        return pass1_stats[static_cast<size_t>(StatType::Intelligence)];
      }
      return 0.0f;
    default:
      return 0.0f;
    }
  }
};

/**
 * @brief 单条运行时求值请求。
 *
 * 与 registry 记录一一对应：同一 record_id 在请求序列中出现 N 次，即按顺序施加 N 次，
 * 每次携带各自的 param_f32，使叠加语义正确表达为 (1+v1)*(1+v2)*...。
 * 这解决了"按 record_id 只查首条 override"导致同类型词缀重复出现时
 * 后续滚值被静默丢弃的缺陷。
 *
 * override_percent_mult 为 true 时，param_f32 替代该记录乘算类算子
 * （ADD_STAT_PERCENT_MULT）的离线模板值；target_stat 进一步限定被覆盖的
 * 目标属性（对应运行时 op.target_u32），仅该属性的乘算算子被替换，
 * kAllStatTargets 表示覆盖该记录全部乘算算子。
 * 记录形状（filter/ops）始终只读自 registry。
 */
struct ModifierRecordRequest {
  uint32_t record_id = 0;
  bool override_percent_mult = false;
  float param_f32 = 0.0f;
  uint32_t target_stat = kAllStatTargets;
};

} // namespace NoMoreDay
