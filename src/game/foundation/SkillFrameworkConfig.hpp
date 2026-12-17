#pragma once

#include <atomic>

namespace NoMoreDay {

/**
 * @brief 技能框架运行时能力开关（P2-3 引入，后续 Phase 3 复用）。
 *
 * capability_system_enabled 为 true 时启用数据驱动技能执行器路由；
 * 关闭时 UpdateStates 不调用执行器，保持既有硬编码行为与告警路径。
 */
struct SkillFrameworkConfig {
    inline static std::atomic<bool> capability_system_enabled{true};

    static bool IsCapabilitySystemEnabled() noexcept {
        return capability_system_enabled.load(std::memory_order_relaxed);
    }

    static void SetCapabilitySystemEnabled(const bool enabled) noexcept {
        capability_system_enabled.store(enabled, std::memory_order_relaxed);
    }
};

} // namespace NoMoreDay
