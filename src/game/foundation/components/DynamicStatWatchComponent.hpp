#pragma once

#include "game/foundation/components/ModifierContext.hpp"

#include <cstdint>
#include <type_traits>

namespace NoMoreDay {

// 动态属性监听组件的脏检查快照（POD，零堆）。
// P3 的 CapabilityAssembler 只对包含 DynamicStats 类记录的实体挂载，
// 并在 watch_mask 中声明需要监听的动态来源与条件位；P0 测试夹具可直接写入。
struct DynamicStatWatchComponent {
  uint32_t watch_mask = 0;
  float check_timer = 0.0f;
  // 精确生命百分比快照（负数或非有限值表示尚未初始化）。
  // 保留旧字段名作为同存储别名，避免既有调用方/测试按字段名访问时破坏布局。
  union {
    int32_t last_hp_pct_bucket = -1;
    float last_hp_pct;
  };
  uint32_t last_condition_flags = 0xFFFFFFFFu;
  int32_t last_mana_bucket = -1;
  int32_t last_barrier_bucket = -1;
  // 激活状态栈签名与光环计数快照；0xFFFFFFFF 表示尚未初始化。
  uint32_t last_status_signature = 0xFFFFFFFFu;
  uint32_t last_aura_count = 0xFFFFFFFFu;
};

static_assert(std::is_trivially_copyable_v<DynamicStatWatchComponent>,
              "DynamicStatWatchComponent must be trivially copyable");
static_assert(std::is_standard_layout_v<DynamicStatWatchComponent>,
              "DynamicStatWatchComponent must be standard layout");
static_assert(sizeof(DynamicStatWatchComponent) ==
                  sizeof(uint32_t) * 8,
              "DynamicStatWatchComponent must stay a compact POD");

// watch_mask 位映射：低 8 位对应 DynamicSourceKind 1..6，高位对应条件位。
namespace DynamicStatWatch {
inline constexpr uint32_t kWatchMissingHpPercent = 1u << 0;
inline constexpr uint32_t kWatchCurrentHpPercent = 1u << 1;
inline constexpr uint32_t kWatchCurrentMana = 1u << 2;
inline constexpr uint32_t kWatchCurrentBarrier = 1u << 3;
inline constexpr uint32_t kWatchActiveStatusStacks = 1u << 4;
inline constexpr uint32_t kWatchActiveAuraCount = 1u << 5;

// 条件位映射到 watch_mask 高 8 位，与 ModifierConditionFlags 位序保持一致。
inline constexpr uint32_t kWatchConditionShift = 8;
inline constexpr uint32_t kWatchLowHealth =
    1u << (kWatchConditionShift + 0);
inline constexpr uint32_t kWatchFullHealth =
    1u << (kWatchConditionShift + 1);
inline constexpr uint32_t kWatchStationary =
    1u << (kWatchConditionShift + 2);
inline constexpr uint32_t kWatchMoving =
    1u << (kWatchConditionShift + 3);
inline constexpr uint32_t kWatchSwordRiding =
    1u << (kWatchConditionShift + 4);
inline constexpr uint32_t kWatchHasBarrier =
    1u << (kWatchConditionShift + 5);

inline constexpr uint32_t kWatchDynamicSourceMask = 0x3Fu;
inline constexpr uint32_t kWatchConditionMask =
    kWatchLowHealth | kWatchFullHealth | kWatchStationary | kWatchMoving |
    kWatchSwordRiding | kWatchHasBarrier;

// 将 DynamicSourceKind 1..6 映射到对应监听位；非法值返回 0。
[[nodiscard]] constexpr uint32_t
WatchBitForDynamicSource(const DynamicSourceKind kind) {
  switch (kind) {
  case DynamicSourceKind::MissingHpPercent:
    return kWatchMissingHpPercent;
  case DynamicSourceKind::CurrentHpPercent:
    return kWatchCurrentHpPercent;
  case DynamicSourceKind::CurrentMana:
    return kWatchCurrentMana;
  case DynamicSourceKind::CurrentBarrier:
    return kWatchCurrentBarrier;
  case DynamicSourceKind::ActiveStatusStacks:
    return kWatchActiveStatusStacks;
  case DynamicSourceKind::ActiveAuraCount:
    return kWatchActiveAuraCount;
  }
  return 0u;
}

// 将 ModifierConditionFlags 单个位映射到对应监听位；非法值返回 0。
[[nodiscard]] constexpr uint32_t
WatchBitForConditionFlag(const ModifierConditionFlags flag) {
  const auto raw = static_cast<uint32_t>(flag);
  if (raw == 0u || (raw & (raw - 1u)) != 0u ||
      raw > static_cast<uint32_t>(ModifierConditionFlags::HasBarrier)) {
    return 0u;
  }
  return raw << kWatchConditionShift;
}
} // namespace DynamicStatWatch

} // namespace NoMoreDay
