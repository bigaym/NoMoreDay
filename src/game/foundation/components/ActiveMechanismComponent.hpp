#pragma once

#include "core/logging/Logger.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/TriggerSourceKind.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"

#include <array>
#include <cstdint>
#include <entt/entity/entity.hpp>
#include <type_traits>

namespace NoMoreDay {

// 单个被动机制运行时实例（纯 POD）。
// 唯一键与 TriggerRuleComponent 保持一致： (source_kind, source_id, mechanism_id)。
// 运行时计时器由 PassiveMechanismSystem 推进，定义字段由 P3-3 装配器写入。
struct MechanismInstance {
    // --- 定义与身份 ---
    uint32_t mechanism_id = 0;
    StatusMechanismKind kind = StatusMechanismKind::Unknown;
    TriggerSourceKind source_kind = TriggerSourceKind::None;
    uint32_t source_id = 0;
    // 父状态技能 ID（来自 status_skills.json 的静态机制）；0 表示非状态附带机制。
    uint32_t status_skill_id = 0;
    entt::entity owner = entt::null;
    entt::entity caster = entt::null;

    // --- 机制行为参数 ---
    uint32_t target_skill_id = 0;
    uint32_t target_status_skill_id = 0;
    bool require_stationary = false;
    bool require_blade_ward = false;
    float interval = 0.0f;
    float decay_delay = 0.0f;
    int16_t max_stacks = 0;
    int16_t current_stacks = 0;
    float radius = 0.0f;
    StatusMechanismTargetMode target_mode = StatusMechanismTargetMode::Unknown;
    StatusMechanismFaction faction = StatusMechanismFaction::Unknown;

    // --- 运行时状态（由 PassiveMechanismSystem 维护）---
    float tick_timer = 0.0f;  // PeriodicPulse 累计计时
    float aura_timer = 0.0f;  // AuraEmitter 累计计时（固定 4Hz）
    float stack_timer = 0.0f; // StanceAccumulator 叠加计时
    float decay_timer = 0.0f; // StanceAccumulator 移动衰减计时
};

static_assert(std::is_trivially_copyable_v<MechanismInstance>,
              "MechanismInstance must be trivially copyable");
static_assert(std::is_standard_layout_v<MechanismInstance>,
              "MechanismInstance must be standard layout");

// 纯 POD 被动机制组件：固定 16 槽，零堆分配。
struct ActiveMechanismComponent {
    static constexpr uint8_t kMaxMechanisms = 16;

    std::array<MechanismInstance, kMaxMechanisms> mechanisms{};
    uint8_t count = 0;

    [[nodiscard]] uint8_t ClampedCount() const {
        return count > kMaxMechanisms ? kMaxMechanisms : count;
    }

    void Clear() { count = 0; }

    // 按唯一键 (source_kind, source_id, mechanism_id) 查找。
    [[nodiscard]] MechanismInstance *
    FindByKey(const TriggerSourceKind source_kind, const uint32_t source_id,
              const uint32_t mechanism_id) {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            const auto &inst = mechanisms[i];
            if (inst.source_kind == source_kind &&
                inst.source_id == source_id &&
                inst.mechanism_id == mechanism_id) {
                return &mechanisms[i];
            }
        }
        return nullptr;
    }

    [[nodiscard]] const MechanismInstance *
    FindByKey(const TriggerSourceKind source_kind, const uint32_t source_id,
              const uint32_t mechanism_id) const {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            const auto &inst = mechanisms[i];
            if (inst.source_kind == source_kind &&
                inst.source_id == source_id &&
                inst.mechanism_id == mechanism_id) {
                return &mechanisms[i];
            }
        }
        return nullptr;
    }

    // 仅按 mechanism_id 查找首个匹配项。
    [[nodiscard]] MechanismInstance *FindById(const uint32_t mechanism_id) {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            if (mechanisms[i].mechanism_id == mechanism_id) {
                return &mechanisms[i];
            }
        }
        return nullptr;
    }

    [[nodiscard]] const MechanismInstance *
    FindById(const uint32_t mechanism_id) const {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            if (mechanisms[i].mechanism_id == mechanism_id) {
                return &mechanisms[i];
            }
        }
        return nullptr;
    }

    // 按来源 (source_kind, source_id) 查找首个匹配项。
    [[nodiscard]] MechanismInstance *
    FindBySource(const TriggerSourceKind source_kind, const uint32_t source_id) {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            if (mechanisms[i].source_kind == source_kind &&
                mechanisms[i].source_id == source_id) {
                return &mechanisms[i];
            }
        }
        return nullptr;
    }

    [[nodiscard]] const MechanismInstance *
    FindBySource(const TriggerSourceKind source_kind,
                 const uint32_t source_id) const {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            if (mechanisms[i].source_kind == source_kind &&
                mechanisms[i].source_id == source_id) {
                return &mechanisms[i];
            }
        }
        return nullptr;
    }

    // 新增或按唯一键更新。更新同类型机制时保留运行时计时与层数，避免重装配重置进度。
    bool AddOrUpdate(const MechanismInstance &instance) {
        if (auto *existing = FindByKey(instance.source_kind, instance.source_id,
                                       instance.mechanism_id)) {
            const bool same_kind = existing->kind == instance.kind;
            const float tick_timer = existing->tick_timer;
            const float aura_timer = existing->aura_timer;
            const float stack_timer = existing->stack_timer;
            const float decay_timer = existing->decay_timer;
            const int16_t current_stacks = existing->current_stacks;
            *existing = instance;
            if (same_kind) {
                existing->tick_timer = tick_timer;
                existing->aura_timer = aura_timer;
                existing->stack_timer = stack_timer;
                existing->decay_timer = decay_timer;
                existing->current_stacks = current_stacks;
            }
            return true;
        }
        const uint8_t n = ClampedCount();
        if (n >= kMaxMechanisms) {
            LOG_WARN("ActiveMechanismComponent: mechanism slot full ({}), reject "
                     "mechanism {} source ({}, {})",
                     kMaxMechanisms, instance.mechanism_id,
                     static_cast<uint32_t>(instance.source_kind),
                     instance.source_id);
            return false;
        }
        mechanisms[n] = instance;
        count = static_cast<uint8_t>(n + 1);
        return true;
    }

    // 稳定移除指定槽位并保持其余条目顺序。
    bool RemoveAt(const uint8_t index) {
        const uint8_t n = ClampedCount();
        if (index >= n) {
            return false;
        }
        for (uint8_t i = index; i + 1 < n; ++i) {
            mechanisms[i] = mechanisms[i + 1];
        }
        --count;
        return true;
    }

    // 移除来源 (source_kind, source_id) 的全部机制。
    bool RemoveBySource(const TriggerSourceKind source_kind,
                        const uint32_t source_id) {
        bool removed = false;
        uint8_t i = 0;
        uint8_t n = ClampedCount();
        while (i < n) {
            const auto &inst = mechanisms[i];
            if (inst.source_kind == source_kind && inst.source_id == source_id) {
                RemoveAt(i);
                --n;
                removed = true;
                continue;
            }
            ++i;
        }
        return removed;
    }
};

static_assert(std::is_trivially_copyable_v<ActiveMechanismComponent>,
              "ActiveMechanismComponent must be trivially copyable");
static_assert(std::is_standard_layout_v<ActiveMechanismComponent>,
              "ActiveMechanismComponent must be standard layout");
static_assert(std::is_trivially_destructible_v<ActiveMechanismComponent>,
              "ActiveMechanismComponent must be trivially destructible");

} // namespace NoMoreDay
