#pragma once

#include <array>
#include <cstdint>
#include <type_traits>
#include <entt/entity/entity.hpp>
#include "core/logging/Logger.hpp"
#include "game/foundation/contracts/CombatEventTypes.hpp"
#include "game/foundation/components/TriggerSourceKind.hpp"
#include "game/foundation/data/SkillContract.hpp"
#include "game/foundation/data/TagRegistry.hpp"

namespace NoMoreDay {

/**
 * @brief 目标选择策略枚举
 */
enum class TriggerTargetPolicy : uint8_t {
    Self = 0,
    Victim,
    Attacker,
    GroundTarget
};

/**
 * @brief 触发动作类型（8 选 1）
 */
enum class TriggerActionKind : uint8_t {
    CastSkill = 0,
    ApplyStatusSkill,
    RemoveStatusSkill,
    ModifyStatusStacks,
    ApplyAilment,
    RestoreResourceOrShield,
    RefundCooldown,
    InterceptLethal,
    // 获得剑意资源：供 3026 幻影锋刃等“非剑意技能施放换剑意”的规则使用
    GainBladeIntent,
    // 3050 影分身：以监听者当前属性为快照，在原地召唤模仿分身体
    SpawnShadowClone,
    // 3052 回响：免费回放触发本次派发的技能（不耗资源、不进入冷却）
    ReplaySkill
};

/**
 * @brief 纯 POD 触发规则定义
 */
struct TriggerRule {
    uint32_t rule_id = 0;
    NoMoreDay::CombatEventType listen_event = NoMoreDay::CombatEventType::OnSkillHit;
    Tag event_tag_filter = Tag::None;
    // 事件标签排除掩码：命中任一标签即拒绝触发（3026 幻影锋刃需排除剑意技能自激）。
    Tag event_tag_forbidden = Tag::None;
    float base_chance = 1.0f;
    bool use_proc_scaling = true;
    float internal_cooldown = 0.0f;
    float current_cooldown = 0.0f;
    uint32_t cast_skill_id = 0;
    float effectiveness = 1.0f;
    TriggerTargetPolicy target_mode = TriggerTargetPolicy::Victim;
    uint32_t cooldown_refund_skill_id = 0;
    float cooldown_refund_amount = 0.0f;
    bool requires_crit = false; // 仅暴击命中事件触发 (如 335 巨剑裂空)
    // 仅近战命中事件触发 (如技能9 935 逆命反噬)
    bool requires_melee_hit = false;
    // 触发前置窗口: 施法者需处于对应形态/子窗口 (如技能9 绝影/逆脉)
    TriggerWindow required_window = TriggerWindow::None;
    // OnKill 事件的击杀来源技能过滤: 0=任意来源，非0 时仅接受 evt.skill_id 匹配的击杀。
    // 用于 714 寂灭等"指定技能击杀才触发"的规则，避免其他技能/召唤物/持续伤害误触发。
    uint32_t required_skill_id = 0;
    // 触发前置: 施法者必须在 0(来源技能自身) 或 required_source_skill_id 上点出该节点。
    // 技能8 855 巨剑共鸣要求技能3(灵剑决)点出 330 巨剑降临后才允许触发。
    uint32_t required_source_node_id = 0;
    uint32_t required_source_skill_id = 0;

    // --- 来源去重 key: (source_kind, source_id, rule_id) ---
    // 默认 SkillSpec 以兼容既有专精/行为规则；非专精来源可覆盖此字段。
    TriggerSourceKind source_kind = TriggerSourceKind::SkillSpec;
    uint32_t source_id = 0;

    // --- 动作类型与状态前置条件 ---
    TriggerActionKind action_kind = TriggerActionKind::CastSkill;
    uint32_t required_status_skill_id = 0;
    int16_t required_min_stacks = 0;
    bool consume_status_stacks = false;

    // --- 通用动作字段 ---
    uint32_t target_status_skill_id = 0;
    int16_t status_stack_delta = 0;
    float status_duration_override = 0.0f;
    uint8_t ailment_type = 0;
    uint8_t ailment_stacks = 0;
    float restore_hp_pct = 0.0f;
    float restore_mana_flat = 0.0f;
    float restore_mana_pct = 0.0f;
    float restore_barrier_flat = 0.0f;
    // 按触发事件数值的百分比转化护盾（3020 金肤：拾取金币量的 1%）
    float restore_barrier_pct_of_event = 0.0f;
    // 按最大剑意百分比回复（3032 生命之石：30% 最大剑意）
    float restore_blade_pct = 0.0f;
    // 护盾存在时限（秒），0 表示沿用既有永久护盾行为（3020 金肤：5s）
    float barrier_duration = 0.0f;
    // 直接获得剑意层数（3026 幻影锋刃）
    int16_t gain_blade_stacks = 0;

    // 剑意满层门控: 监听者当前剑意必须 >= 上限才允许触发。
    // 用于 1106 天外飞仙 / 1109 剑域等"满层才生效"的规则；读组件而非事件字段，
    // 以便 OnResourceGained 与 OnKill 共用同一判定。
    bool requires_resource_full = false;
};
static_assert(std::is_standard_layout_v<TriggerRule>);
static_assert(std::is_trivially_destructible_v<TriggerRule>);
static_assert(std::is_trivially_copyable_v<TriggerRule>);

/**
 * @brief 规则归一化：InterceptLethal 强制哨值隔离，永不进入通用事件派发。
 */
inline void NormalizeTriggerRule(TriggerRule &rule) {
    if (rule.action_kind == TriggerActionKind::InterceptLethal) {
        rule.listen_event = CombatEventType::Count;
    }
}

/**
 * @brief 纯 POD 触发规则组件 (零堆分配)
 */
struct TriggerRuleComponent {
    static constexpr uint8_t kMaxRules = 32;
    std::array<TriggerRule, kMaxRules> rules{};
    uint8_t rule_count = 0;
    // 仅统计成功写入且 listen_event < Count 的规则监听位。
    uint32_t active_event_mask = 0;

    void RebuildEventMask() {
        uint32_t mask = 0;
        for (uint8_t i = 0; i < rule_count; ++i) {
            const auto event_index =
                static_cast<uint8_t>(rules[i].listen_event);
            if (event_index < static_cast<uint8_t>(CombatEventType::Count)) {
                mask |= (1u << event_index);
            }
        }
        active_event_mask = mask;
    }

    bool AddRule(const TriggerRule &rule) {
        TriggerRule normalized = rule;
        NormalizeTriggerRule(normalized);
        for (uint8_t i = 0; i < rule_count; ++i) {
            if (rules[i].source_kind == normalized.source_kind &&
                rules[i].source_id == normalized.source_id &&
                rules[i].rule_id == normalized.rule_id) {
                rules[i] = normalized;
                RebuildEventMask();
                return true;
            }
        }
        if (rule_count >= kMaxRules) {
            LOG_WARN("TriggerRuleComponent: rule slot full ({}), reject rule {} "
                     "source ({}, {})",
                     kMaxRules, normalized.rule_id,
                     static_cast<uint32_t>(normalized.source_kind),
                     normalized.source_id);
            return false;
        }
        rules[rule_count++] = normalized;
        RebuildEventMask();
        return true;
    }

    // 旧调用兼容：移除所有 rule_id 匹配项（跨来源），返回是否移除。
    bool RemoveRule(uint32_t rule_id) {
        bool removed = false;
        uint8_t write = 0;
        for (uint8_t i = 0; i < rule_count; ++i) {
            if (rules[i].rule_id == rule_id) {
                removed = true;
                continue;
            }
            if (write != i) {
                rules[write] = rules[i];
            }
            ++write;
        }
        if (removed) {
            rule_count = write;
            RebuildEventMask();
        }
        return removed;
    }

    // 按来源移除：匹配 (source_kind, source_id) 的全部规则。
    bool RemoveBySource(TriggerSourceKind source_kind, uint32_t source_id) {
        bool removed = false;
        uint8_t write = 0;
        for (uint8_t i = 0; i < rule_count; ++i) {
            if (rules[i].source_kind == source_kind &&
                rules[i].source_id == source_id) {
                removed = true;
                continue;
            }
            if (write != i) {
                rules[write] = rules[i];
            }
            ++write;
        }
        if (removed) {
            rule_count = write;
            RebuildEventMask();
        }
        return removed;
    }

    // 清除非 SkillSpec 来源的规则（保留专精规则）。
    bool ClearByNonSpecSources() {
        bool removed = false;
        uint8_t write = 0;
        for (uint8_t i = 0; i < rule_count; ++i) {
            if (rules[i].source_kind != TriggerSourceKind::SkillSpec) {
                removed = true;
                continue;
            }
            if (write != i) {
                rules[write] = rules[i];
            }
            ++write;
        }
        if (removed) {
            rule_count = write;
            RebuildEventMask();
        }
        return removed;
    }

    bool HasRule(uint32_t rule_id) const {
        for (uint8_t i = 0; i < rule_count; ++i) {
            if (rules[i].rule_id == rule_id) return true;
        }
        return false;
    }

    void Clear() {
        rule_count = 0;
        active_event_mask = 0;
    }
};
static_assert(std::is_standard_layout_v<TriggerRuleComponent>);
static_assert(std::is_trivially_destructible_v<TriggerRuleComponent>);
static_assert(std::is_trivially_copyable_v<TriggerRuleComponent>);

} // namespace NoMoreDay
