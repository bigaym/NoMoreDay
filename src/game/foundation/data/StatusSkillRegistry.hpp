#pragma once

#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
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
    // 仅在剑气护体（BladeWardComponent）激活期间运行 PeriodicPulse（3034 剑刃风暴）
    bool require_blade_ward = false;
    float interval = 0.0f;
    float decay_delay = 0.0f;
    int16_t max_stacks = 0;
    uint32_t target_status_skill_id = 0;
    uint32_t target_skill_id = 0;
    float radius = 0.0f;
    StatusMechanismTargetMode target_mode = StatusMechanismTargetMode::Unknown;
    StatusMechanismFaction faction = StatusMechanismFaction::Unknown;
};

// 异常免疫掩码位。只覆盖可被状态完全免疫的控制类异常，
// 与 AilmentApplier::Apply 的施加入口一一对应。
enum class AilmentImmunityBit : uint32_t {
    None = 0,
    Stun = 1u << 0,
    Freeze = 1u << 1,
    Slow = 1u << 2,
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
    // 眩晕/冰冻/减速等控制异常的免疫掩码（AilmentImmunityBit 位组合）
    uint32_t ailment_immunity_mask = 0;
    uint32_t on_expire_skill_id = 0;
    std::vector<StatusTriggerDef> triggers;
    std::vector<StatusMechanismDef> mechanisms;
    // 数据化数值参数：键名由消费方约定（如 damage_scale / mana_per_second），
    // 避免机制细节散落为代码魔法数。
    std::unordered_map<std::string, float> params;

    [[nodiscard]] float GetParam(const std::string &key,
                                 const float defaultValue) const {
        const auto it = params.find(key);
        return it != params.end() ? it->second : defaultValue;
    }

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

    // 状态 ID 的合法区间（与 SkillStatusComponent 的 3000..3999 约束一致）。
    static constexpr uint32_t kDenseStatusIdMin = 3000;
    static constexpr uint32_t kDenseStatusIdMax = 3999;
    static constexpr size_t kDenseStatusIdCount =
        kDenseStatusIdMax - kDenseStatusIdMin + 1;

    // 预解析的状态 → 属性记录 ID 视图：热路径按状态 ID 直接寻址，
    // 免去每次属性重算对注册表的哈希查找与定义对象内的容器访问。
    // 状态未注册或没有关联记录时返回空视图。
    [[nodiscard]] std::span<const uint32_t>
    GetModifierRecordIds(uint32_t status_id) const;

    // 预解析状态旗标：按状态 ID 直接寻址，供热路径做旗标判定，
    // 避免每次属性重算对注册表做哈希查找。未注册状态返回 0。
    [[nodiscard]] uint32_t GetStatusFlags(uint32_t status_id) const;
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

    // 由 defs_ 重建预解析窗口、扁平记录 ID 表与旗标表；LoadFromJson 成功
    // 提交、Clear 清空时同步调用，保证索引与注册表始终一致。
    void RebuildHotPathIndex();

    std::unordered_map<uint32_t, StatusSkillDef> defs_;
    // 预解析窗口按 [id - kDenseStatusIdMin] 直接索引，offset/count 指向扁平表。
    struct ModifierRecordWindow {
        uint32_t offset = 0;
        uint32_t count = 0;
    };
    std::array<ModifierRecordWindow, kDenseStatusIdCount> modifier_record_windows_{};
    std::array<uint32_t, kDenseStatusIdCount> status_flags_{};
    std::vector<uint32_t> modifier_record_ids_flat_;
    std::string last_error_;
};

// 在状态组件中按旗标定位激活状态定义并读取数据化参数；
// 未找到匹配状态时返回 fallback。
float GetActiveStatusParam(const SkillStatusComponent &component,
                           StatusFlags flag, const std::string &key,
                           float defaultValue);

} // namespace NoMoreDay
