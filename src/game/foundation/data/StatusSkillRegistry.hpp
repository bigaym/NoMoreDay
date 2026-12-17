#pragma once

#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace NoMoreDay {

// 状态技能机制类型。未知字符串映射到 Unknown，保证数据扩展时旧版本可安全忽略。
enum class StatusMechanismKind : uint8_t {
    Unknown = 0,
    PeriodicPulse,
    StanceAccumulator,
    AuraEmitter,
};

// 状态技能机制的目标筛选方式。
enum class StatusMechanismTargetMode : uint8_t {
    Unknown = 0,
    Self,
    AlliesOnly,
    EnemiesOnly,
    SelfAndAllies,
};

// 状态技能机制的阵营筛选方式。
enum class StatusMechanismFaction : uint8_t {
    Unknown = 0,
    Any,
    Player,
    Enemy,
};

// 状态技能的触发定义直接复用 TriggerRule，便于 P3-3 装配器零转换写入组件。
using StatusTriggerDef = TriggerRule;

// 状态技能机制定义（供 P3-2/P3-3 的机制装配器消费）。
struct StatusMechanismDef {
    uint32_t mechanism_id = 0;
    StatusMechanismKind kind = StatusMechanismKind::Unknown;
    std::string kind_raw;
    bool require_stationary = false;
    float interval = 0.0f;
    float decay_delay = 0.0f;
    int16_t max_stacks = 0;
    uint32_t target_status_skill_id = 0;
    uint32_t target_skill_id = 0;
    float radius = 0.0f;
    StatusMechanismTargetMode target_mode = StatusMechanismTargetMode::Unknown;
    StatusMechanismFaction faction = StatusMechanismFaction::Unknown;
};

// 状态技能数据定义，对应 status_skills.json 中 status_skills[] 的单个条目。
struct StatusSkillDef {
    uint32_t id = 0;
    std::string key;
    std::string name_key;
    std::string category;
    bool is_debuff = false;
    float default_duration = -1.0f;
    int16_t max_stacks = 1;
    StatusStackPolicy stack_policy = StatusStackPolicy::RefreshOnly;
    uint32_t status_flags = 0;
    std::vector<uint32_t> modifier_record_ids;
    uint32_t on_expire_skill_id = 0;
    std::vector<StatusTriggerDef> triggers;
    std::vector<StatusMechanismDef> mechanisms;

    [[nodiscard]] bool HasFlag(const StatusFlags flag) const {
        return HasStatusFlag(status_flags, flag);
    }
};

// 状态技能注册表（进程级单例）。LoadFromJson 采用事务语义：
// 解析失败时保留旧注册表，不产生部分写入。
class StatusSkillRegistry {
public:
    static StatusSkillRegistry &Get();

    // 从 status_skills.json 加载；仅接受 ID 3000..3999。
    bool LoadFromJson(const std::string &path);

    // 清空注册表（测试与热重载使用）。
    void Clear();

    [[nodiscard]] const StatusSkillDef *Get(uint32_t id) const;
    [[nodiscard]] bool Contains(uint32_t id) const;
    [[nodiscard]] std::size_t Size() const { return defs_.size(); }
    [[nodiscard]] bool Empty() const { return defs_.empty(); }
    [[nodiscard]] const std::unordered_map<uint32_t, StatusSkillDef> &
    GetAll() const {
        return defs_;
    }

    // 最近一次加载失败的原因（成功时为空），供启动定位与测试诊断。
    [[nodiscard]] const std::string &LastError() const noexcept {
        return last_error_;
    }

private:
    StatusSkillRegistry() = default;
    std::unordered_map<uint32_t, StatusSkillDef> defs_;
    std::string last_error_;
};

} // namespace NoMoreDay
