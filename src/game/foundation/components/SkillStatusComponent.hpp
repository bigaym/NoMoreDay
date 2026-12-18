#pragma once

#include "game/foundation/components/TriggerSourceKind.hpp"

#include <array>
#include <cstdint>
#include <entt/entity/entity.hpp>
#include <type_traits>

namespace NoMoreDay {

// 状态叠加策略：控制同一状态技能再次施加时的处理方式。
enum class StatusStackPolicy : uint8_t {
    RefreshOnly = 0,       // 刷新持续时间，层数保持既有值
    AddStackAndRefresh = 1, // 叠加层数（封顶 max_stacks）并刷新持续时间
    ReplaceIfStronger = 2,  // 仅当新状态更强时整体替换
    IndependentBySource = 3 // 按 (status_skill_id, source_kind, source_id, caster) 独立共存
};

// status_flags 位定义，字段以 uint32_t 存储，便于与 ModifierEvalContext 条件掩码直接互通。
enum class StatusFlags : uint32_t {
    None = 0u,
    IsDebuff = 1u << 0,
    IsAuraChild = 1u << 1,
    Root = 1u << 2,
    Silence = 1u << 3,
    Invulnerable = 1u << 4,
    CannotCrit = 1u << 5,
    MoveSpeedCap120 = 1u << 6, // 移速最终值钳制到基础值的 120%
    NoBladeDecay = 1u << 7,    // 剑意不随时间衰减（3024 无尽剑流）
    ElementalHarmony = 1u << 8, // 3040 元素谐振：异元素伤害提高 50%
    SureStrike = 1u << 9,       // 3041 必中之刃：攻击必中且暴击率锁定为 0
    Executioner = 1u << 10,     // 3042 处决者：目标生命低于 20% 时必定暴击
    Scavenger = 1u << 11,       // 3043 拾荒者：自动吸附 10m 内材料与金币
    Greed = 1u << 12,           // 3044 贪婪：按库存金币对数提高伤害
    SpiritSword = 1u << 13,     // 3045 元神御剑：剑意技能以智力替代力量缩放
    FormlessBlade = 1u << 14,   // 3046 无形之刃：施放剑意技能有概率免除消耗
    MindPierce = 1u << 15,      // 3047 心剑穿刺：心剑技能无视 50% 护甲与抗性
    TitanGrip = 1u << 16,       // 3051 泰坦之握：主手可装备双手武器，攻击速度降低 20%
    BloodMagic = 1u << 17,      // 3053 鲜血魔法：50% 法力消耗转由生命支付
    ManaShield = 1u << 18,      // 3054 法力护盾：30% 受到伤害转由法力承担
    Grandmaster = 1u << 19,     // 3055 一代宗师：传奇唯一装备位 +1
    RendingStorm = 1u << 20,    // 3056 裂空风暴：裂空斩改为 360° 全向剑气，单发伤害 75%
    FlowingRiver = 1u << 21,    // 3057 川流不息：流云刺冷却归零，改为消耗 1 层剑意
    InfiniteFormation = 1u << 22, // 3058 万剑归宗：灵剑决持续开启，每秒消耗法力
    BoomerangGalaxy = 1u << 23,  // 3059 星河回旋：飞刃回旋折返时分裂为 3 枚小飞刃
    ShadowDash = 1u << 24,       // 3060 幽影闪：幻影闪移除冷却，改为消耗 20% 最大法力
    Whirlwind = 1u << 25,         // 3061 旋风斩：持剑移动时按攻速周期自动斩击
};

[[nodiscard]] constexpr StatusFlags operator|(const StatusFlags lhs,
                                              const StatusFlags rhs) {
    return static_cast<StatusFlags>(static_cast<uint32_t>(lhs) |
                                    static_cast<uint32_t>(rhs));
}

[[nodiscard]] constexpr StatusFlags operator&(const StatusFlags lhs,
                                              const StatusFlags rhs) {
    return static_cast<StatusFlags>(static_cast<uint32_t>(lhs) &
                                    static_cast<uint32_t>(rhs));
}

[[nodiscard]] constexpr uint32_t ToStatusFlagsMask(const StatusFlags flags) {
    return static_cast<uint32_t>(flags);
}

[[nodiscard]] constexpr bool HasStatusFlag(const uint32_t flags,
                                           const StatusFlags flag) {
    return (flags & static_cast<uint32_t>(flag)) != 0u;
}

// 纯 POD 状态实例（零堆分配）。
// duration < 0 表示常驻状态，remaining 不参与倒计时。
struct SkillStatusInstance {
    uint32_t status_skill_id = 0;
    TriggerSourceKind source_kind = TriggerSourceKind::None;
    uint32_t source_id = 0;
    entt::entity caster = entt::null;
    int16_t stacks = 0;
    int16_t max_stacks = 0;
    float duration = -1.0f;
    float remaining = -1.0f;
    uint32_t status_flags = 0;
    StatusStackPolicy stack_policy = StatusStackPolicy::RefreshOnly;

    [[nodiscard]] bool IsPermanent() const { return duration < 0.0f; }

    [[nodiscard]] bool HasFlag(const StatusFlags flag) const {
        return HasStatusFlag(status_flags, flag);
    }
};

static_assert(std::is_trivially_copyable_v<SkillStatusInstance>,
              "SkillStatusInstance must be trivially copyable");
static_assert(std::is_standard_layout_v<SkillStatusInstance>,
              "SkillStatusInstance must be standard layout");

// 纯 POD 状态实例组件：固定 32 槽，零堆分配。
struct SkillStatusComponent {
    static constexpr uint8_t kMaxStatuses = 32;
    static constexpr uint32_t kMinStatusSkillId = 3000;
    static constexpr uint32_t kMaxStatusSkillId = 3999;

    std::array<SkillStatusInstance, kMaxStatuses> instances{};
    uint8_t count = 0;

    void Clear() { count = 0; }

    [[nodiscard]] uint8_t ClampedCount() const {
        return count > kMaxStatuses ? kMaxStatuses : count;
    }

    [[nodiscard]] SkillStatusInstance *FindById(const uint32_t status_skill_id) {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            if (instances[i].status_skill_id == status_skill_id) {
                return &instances[i];
            }
        }
        return nullptr;
    }

    [[nodiscard]] const SkillStatusInstance *
    FindById(const uint32_t status_skill_id) const {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            if (instances[i].status_skill_id == status_skill_id) {
                return &instances[i];
            }
        }
        return nullptr;
    }

    [[nodiscard]] SkillStatusInstance *
    FindBySource(const uint32_t status_skill_id,
                 const TriggerSourceKind source_kind, const uint32_t source_id,
                 const entt::entity caster) {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            const auto &inst = instances[i];
            if (inst.status_skill_id == status_skill_id &&
                inst.source_kind == source_kind &&
                inst.source_id == source_id && inst.caster == caster) {
                return &instances[i];
            }
        }
        return nullptr;
    }

    [[nodiscard]] const SkillStatusInstance *
    FindBySource(const uint32_t status_skill_id,
                 const TriggerSourceKind source_kind, const uint32_t source_id,
                 const entt::entity caster) const {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            const auto &inst = instances[i];
            if (inst.status_skill_id == status_skill_id &&
                inst.source_kind == source_kind &&
                inst.source_id == source_id && inst.caster == caster) {
                return &inst;
            }
        }
        return nullptr;
    }

    // 稳定移除指定槽位并保持其余条目顺序。
    bool RemoveAt(const uint8_t index) {
        const uint8_t n = ClampedCount();
        if (index >= n) {
            return false;
        }
        for (uint8_t i = index; i + 1 < n; ++i) {
            instances[i] = instances[i + 1];
        }
        --count;
        return true;
    }
};

static_assert(std::is_trivially_copyable_v<SkillStatusComponent>,
              "SkillStatusComponent must be trivially copyable");
static_assert(std::is_standard_layout_v<SkillStatusComponent>,
              "SkillStatusComponent must be standard layout");

// 判断组件中是否存在层数大于 0 且携带指定标记的有效状态实例。
[[nodiscard]] inline bool
HasActiveStatusFlag(const SkillStatusComponent &component,
                    const StatusFlags flag) {
    const uint8_t n = component.ClampedCount();
    for (uint8_t i = 0; i < n; ++i) {
        const auto &inst = component.instances[i];
        if (inst.stacks > 0 && inst.HasFlag(flag)) {
            return true;
        }
    }
    return false;
}

} // namespace NoMoreDay
