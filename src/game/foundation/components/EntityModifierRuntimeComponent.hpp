#pragma once

#include "core/logging/Logger.hpp"
#include "game/foundation/components/ModifierContext.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <span>
#include <type_traits>

namespace NoMoreDay {

// 槽位满限流告警：首次与每累计 1024 次拒绝记录一条警告。
inline void ReportModifierRuntimeSlotOverflow() {
  static std::atomic<uint32_t> s_reject_total{0};
  const uint32_t rejected =
      s_reject_total.fetch_add(1u, std::memory_order_relaxed) + 1u;
  if (rejected == 1u || (rejected % 1024u) == 0u) {
    LOG_WARN("EntityModifierRuntimeComponent: record slot full (64), reject "
             "modifier request (total rejected {})",
             rejected);
  }
}

// 实体生效 UMR v3 记录的定长载体组件（P0 最小实现，零堆分配）。
// 与 ActiveEffectsComponent / ModifierList 的旧版静态修正语义无关：
// 该组件只保存交给 ModifierEvaluator 求值的记录请求序列。
// P3 的 CapabilityAssembler 负责按能力装配并写入 requests；P0 测试夹具可直接写入。
struct EntityModifierRuntimeComponent {
  static constexpr uint32_t kMaxRecords = 64;

  std::array<ModifierRecordRequest, kMaxRecords> requests{};
  uint32_t count = 0;

  void Clear() { count = 0; }

  // 返回是否写入成功；容量满时忽略新请求并限流告警，保持定长零堆约束。
  bool Add(const ModifierRecordRequest &request) {
    if (count >= kMaxRecords) {
      ReportModifierRuntimeSlotOverflow();
      return false;
    }
    requests[count++] = request;
    return true;
  }

  [[nodiscard]] std::span<const ModifierRecordRequest> Requests() const {
    return {requests.data(), std::min<uint32_t>(count, kMaxRecords)};
  }
};

static_assert(std::is_trivially_copyable_v<EntityModifierRuntimeComponent>,
              "EntityModifierRuntimeComponent must be trivially copyable");
static_assert(std::is_standard_layout_v<EntityModifierRuntimeComponent>,
              "EntityModifierRuntimeComponent must be standard layout");

} // namespace NoMoreDay
