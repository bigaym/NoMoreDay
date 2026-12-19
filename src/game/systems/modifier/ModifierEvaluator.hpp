#pragma once

#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/ModifierContext.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <unordered_set>

#include <entt/entity/registry.hpp>

namespace NoMoreDay {

struct ModifierDelta {
  void AddFlat(uint32_t statType, float value);
  void AddPercentAdd(uint32_t statType, float value);
  void AddPercentMult(uint32_t statType, float value);
  void AddSkillLevel(uint32_t skillId, float value);
  void AddManaCostMultiplier(uint32_t skillId, float mult);
  void AddSkillMoreDamageMult(uint32_t skillId, float mult);
  void AddSkillCooldownFlat(uint32_t skillId, float value);
  void AddSkillCooldownMult(uint32_t skillId, float mult);
  void AddSkillCharges(uint32_t skillId, int value);
  void AddSkillBonusCrit(uint32_t skillId, float value);
  void AddSkillAreaMult(uint32_t skillId, float mult);
  void AddSkillProjectiles(uint32_t skillId, int value);
  void AddSkillManaCostFlat(uint32_t skillId, float value);
  void AddSkillBonusCritDamage(uint32_t skillId, float value);
  void AddSkillRangeMult(uint32_t skillId, float mult);
  void AddSkillDurationFlat(uint32_t skillId, float delta);
  void AddSkillSpeedMult(uint32_t skillId, float mult);
  void AddMonsterEventOnUpdate(uint32_t affixId);
  void AddMonsterEventOnHit(uint32_t affixId);
  void AddMonsterEventOnDeath(uint32_t affixId);
  void AddMonsterBehaviorOnUpdate(uint16_t opcode);
  void AddMonsterBehaviorOnHit(uint16_t opcode);
  void AddMonsterBehaviorOnDeath(uint16_t opcode);

  [[nodiscard]] float GetSkillLevelBonus(uint32_t skillId) const;
  [[nodiscard]] float GetManaCostMultiplier(uint32_t skillId) const;
  [[nodiscard]] float GetSkillMoreDamageMult(uint32_t skillId) const;
  [[nodiscard]] float GetSkillCooldownFlat(uint32_t skillId) const;
  [[nodiscard]] float GetSkillCooldownMult(uint32_t skillId) const;
  [[nodiscard]] int GetSkillCharges(uint32_t skillId) const;
  [[nodiscard]] float GetSkillBonusCrit(uint32_t skillId) const;
  [[nodiscard]] float GetSkillAreaMult(uint32_t skillId) const;
  [[nodiscard]] int GetSkillProjectiles(uint32_t skillId) const;
  [[nodiscard]] float GetSkillManaCostFlat(uint32_t skillId) const;
  [[nodiscard]] float GetSkillBonusCritDamage(uint32_t skillId) const;
  [[nodiscard]] float GetSkillRangeMult(uint32_t skillId) const;
  [[nodiscard]] float GetSkillDurationFlat(uint32_t skillId) const;
  [[nodiscard]] float GetSkillSpeedMult(uint32_t skillId) const;

  // 全容器合并：加性容器累加、乘性容器累乘、怪物集合取并集。
  // 供按槽分组多次求值后合并结果使用。
  void MergeFrom(const ModifierDelta &other);

  std::unordered_map<uint32_t, float> flat;
  std::unordered_map<uint32_t, float> percent_add;
  std::unordered_map<uint32_t, float> percent_mult;
  std::unordered_map<uint32_t, float> skill_levels;
  // 技能魔耗连乘系数：key 为技能 ID，key 0 为全局通配
  std::unordered_map<uint32_t, float> mana_cost_mult;
  // 技能交付参数容器：key 均为技能 ID，缺省值按容器语义（乘性 1.0f / 加性 0.0f / 0）
  std::unordered_map<uint32_t, float> skill_more_damage_mult;
  std::unordered_map<uint32_t, float> skill_cooldown_flat;
  std::unordered_map<uint32_t, float> skill_cooldown_mult;
  std::unordered_map<uint32_t, int> skill_charges_add;
  std::unordered_map<uint32_t, float> skill_bonus_crit;
  std::unordered_map<uint32_t, float> skill_area_mult;
  std::unordered_map<uint32_t, int> skill_projectiles_add;
  std::unordered_map<uint32_t, float> skill_mana_cost_flat;
  std::unordered_map<uint32_t, float> skill_bonus_crit_damage;
  std::unordered_map<uint32_t, float> skill_range_mult;
  // Batch 2：持续时间加性（缺省 0.0f），弹速乘性连乘（缺省 1.0f）。
  std::unordered_map<uint32_t, float> skill_duration_flat;
  std::unordered_map<uint32_t, float> skill_speed_mult;
  std::unordered_set<uint32_t> monster_event_on_update_affix_ids;
  std::unordered_set<uint32_t> monster_event_on_hit_affix_ids;
  std::unordered_set<uint32_t> monster_event_on_death_affix_ids;
  std::unordered_set<uint16_t> monster_behavior_on_update_opcodes;
  std::unordered_set<uint16_t> monster_behavior_on_hit_opcodes;
  std::unordered_set<uint16_t> monster_behavior_on_death_opcodes;
};

// 技能交付参数算子判定（opcode 30..42）。
// 技能路径借此筛选交付记录，避免在适配器内维护会随枚举重编号而失效的区间常量。
[[nodiscard]] bool IsSkillDeliveryOpCode(ModifierOpCode opcode);

// 零堆属性累加缓冲区：按 StatType 下标定长存储三类属性桶。
// flat / percent_add 为 0 初始化；percent_mult 为乘性桶，默认单位元 1.0f。
// 结构体保持聚合 POD（无用户自定义构造、无堆分配），可安全置于栈上。
namespace Detail {
inline constexpr std::size_t kStatAccumCount =
    static_cast<std::size_t>(StatType::Count);

[[nodiscard]] constexpr std::array<float, kStatAccumCount>
MakeIdentityPercentMult() {
  std::array<float, kStatAccumCount> values{};
  for (float &value : values) {
    value = 1.0f;
  }
  return values;
}
} // namespace Detail

struct StatAccumBuffer {
  // 数值数组采用首次写入惰性初始化：默认构造不清零/不填单位元，
  // 未写入的属性通过 seen 位图返回 0 / 1.0f，降低每次属性计算的固定开销。
  std::array<float, Detail::kStatAccumCount> flat;
  std::array<float, Detail::kStatAccumCount> percent_add;
  std::array<float, Detail::kStatAccumCount> percent_mult;
  // 已写入属性的位图：AttributePipeline 回写时只遍历被写过的属性，
  // 避免对全量 StatType 做无意义的乘 1/加 0 运算。
  static constexpr size_t kTouchedWordCount =
      (Detail::kStatAccumCount + 63) / 64;
  std::array<uint64_t, kTouchedWordCount> touched{};
  std::array<uint64_t, kTouchedWordCount> flat_seen{};
  std::array<uint64_t, kTouchedWordCount> percent_add_seen{};
  std::array<uint64_t, kTouchedWordCount> percent_mult_seen{};

  // 清零/复位为单位元状态：flat/percent_add=0，percent_mult=1。
  void Clear() {
    touched.fill(0);
    flat_seen.fill(0);
    percent_add_seen.fill(0);
    percent_mult_seen.fill(0);
  }

  void AddFlatRaw(const uint32_t statType, const float value) {
    if (statType < Detail::kStatAccumCount) {
      const uint64_t bit = uint64_t{1} << (statType & 63);
      const size_t word = statType >> 6;
      if ((flat_seen[word] & bit) != 0) {
        flat[statType] += value;
      } else {
        flat[statType] = value;
        flat_seen[word] |= bit;
      }
      touched[word] |= bit;
    }
  }

  void AddPercentAddRaw(const uint32_t statType, const float value) {
    if (statType < Detail::kStatAccumCount) {
      const uint64_t bit = uint64_t{1} << (statType & 63);
      const size_t word = statType >> 6;
      if ((percent_add_seen[word] & bit) != 0) {
        percent_add[statType] += value;
      } else {
        percent_add[statType] = value;
        percent_add_seen[word] |= bit;
      }
      touched[word] |= bit;
    }
  }

  // 乘性桶按原始因子叠乘（缺省因子 1.0f）。
  void MultiplyPercentMultRaw(const uint32_t statType, const float factor) {
    if (statType < Detail::kStatAccumCount) {
      const uint64_t bit = uint64_t{1} << (statType & 63);
      const size_t word = statType >> 6;
      if ((percent_mult_seen[word] & bit) != 0) {
        percent_mult[statType] *= factor;
      } else {
        percent_mult[statType] = factor;
        percent_mult_seen[word] |= bit;
      }
      touched[word] |= bit;
    }
  }

  [[nodiscard]] bool Empty() const {
    for (const uint64_t word : touched) {
      if (word != 0) {
        return false;
      }
    }
    return true;
  }

  template <typename Fn> void ForEachTouched(Fn &&fn) const {
    for (size_t wordIndex = 0; wordIndex < kTouchedWordCount; ++wordIndex) {
      uint64_t word = touched[wordIndex];
      while (word != 0) {
        const uint32_t bit = static_cast<uint32_t>(std::countr_zero(word));
        fn(static_cast<uint32_t>(wordIndex * 64 + bit));
        word &= word - 1;
      }
    }
  }

  [[nodiscard]] float GetFlat(const uint32_t statType) const {
    if (statType >= Detail::kStatAccumCount ||
        (flat_seen[statType >> 6] & (uint64_t{1} << (statType & 63))) == 0) {
      return 0.0f;
    }
    return flat[statType];
  }

  [[nodiscard]] float GetPercentAdd(const uint32_t statType) const {
    if (statType >= Detail::kStatAccumCount ||
        (percent_add_seen[statType >> 6] & (uint64_t{1} << (statType & 63))) ==
            0) {
      return 0.0f;
    }
    return percent_add[statType];
  }

  [[nodiscard]] float GetPercentMult(const uint32_t statType) const {
    if (statType >= Detail::kStatAccumCount ||
        (percent_mult_seen[statType >> 6] &
         (uint64_t{1} << (statType & 63))) == 0) {
      return 1.0f;
    }
    return percent_mult[statType];
  }
};

class ModifierEvaluator {
public:
  [[nodiscard]] static ModifierDelta
  Evaluate(std::span<const ModifierRecord> records, const ModifierEvalContext &ctx);

  /**
   * @brief 按 record_id 序列求值（每条记录施加一次，不做滚值覆盖）。
   *
   * categories 用于跳过无关算子组：非技能消费者可传入不含 SkillDelivery 的掩码，
   * 避免装备/天赋等记录意外施加 30..42 的技能交付算子；缺省 All 保持既有行为。
   */
  [[nodiscard]] static ModifierDelta
  Evaluate(const ModifierRuntimeRegistry &registry,
           std::span<const uint32_t> recordIds,
           const ModifierEvalContext &ctx,
           ModifierOpCategory categories = ModifierOpCategory::All);

  /**
   * @brief 按“每次出现一条求值请求”求值。
   *
   * 请求顺序即施加顺序；同一 record_id 出现多次会施加多次，各自使用其滚值。
   * categories 用于跳过无关算子组（窄入口性能优化）。
   */
  [[nodiscard]] static ModifierDelta
  Evaluate(const ModifierRuntimeRegistry &registry,
           std::span<const ModifierRecordRequest> requests,
           const ModifierEvalContext &ctx,
           ModifierOpCategory categories = ModifierOpCategory::All);

  [[nodiscard]] static float ApplyStat(float baseValue, uint32_t statType,
                                       const ModifierDelta &delta);

  /**
   * @brief 零堆窄入口：按求值请求序列把属性算子直接累加到栈上 StatAccumBuffer。
   *
   * 支持 v3 filter 条件（required_status_skill_id / condition_flags /
   * condition_threshold）、op flags 缩放与 50..54 动态属性算子；不分配任何堆内存，
   * 不记录技能交付/事件/行为等非属性桶算子（由 ModifierDelta 兼容路径承载）。
   * 只写属性桶，调用方负责先 Clear 或提供已初始化的缓冲区（默认单位元）。
   */
  static void EvaluateStatsInto(const ModifierRuntimeRegistry &registry,
                                std::span<const ModifierRecordRequest> requests,
                                const ModifierEvalContext &ctx,
                                ModifierOpCategory categories,
                                StatAccumBuffer &out);

  // 按 record_id 序列求值的零堆重载（无 request override）。
  static void EvaluateStatsInto(const ModifierRuntimeRegistry &registry,
                                std::span<const uint32_t> recordIds,
                                const ModifierEvalContext &ctx,
                                ModifierOpCategory categories,
                                StatAccumBuffer &out);

  /**
   * @brief 目标实体求值入口：内部用 FillEvalContext 读取目标实体当前属性、
   * 状态栈、光环与条件位，避免调用方传入过期 stats 快照造成条件/动态源误判。
   *
   * 线程局部上下文复用容器容量（预热后热路径无堆分配）；返回的 ModifierDelta
   * 仍由调用方持有。与 Evaluate(registry, ..., ctx) 保持相同类别语义。
   */
  [[nodiscard]] static ModifierDelta EvaluateForEntity(
      const ModifierRuntimeRegistry &registry, entt::registry &entityRegistry,
      entt::entity target, std::span<const ModifierRecordRequest> requests,
      ModifierOpCategory categories = ModifierOpCategory::All);

  [[nodiscard]] static ModifierDelta EvaluateForEntity(
      const ModifierRuntimeRegistry &registry, entt::registry &entityRegistry,
      entt::entity target, std::span<const uint32_t> recordIds,
      ModifierOpCategory categories = ModifierOpCategory::All);

  // 目标实体零堆属性桶求值入口；动态来源与条件阈值读取目标当前状态。
  static void EvaluateStatsIntoForEntity(
      const ModifierRuntimeRegistry &registry, entt::registry &entityRegistry,
      entt::entity target, std::span<const ModifierRecordRequest> requests,
      ModifierOpCategory categories, StatAccumBuffer &out);

  static void EvaluateStatsIntoForEntity(
      const ModifierRuntimeRegistry &registry, entt::registry &entityRegistry,
      entt::entity target, std::span<const uint32_t> recordIds,
      ModifierOpCategory categories, StatAccumBuffer &out);
};

} // namespace NoMoreDay
