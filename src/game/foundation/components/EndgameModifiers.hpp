#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace NoMoreDay {

namespace EndgameModifierIds {
inline constexpr uint32_t ExtraDamage = 1001u;
inline constexpr uint32_t ResistanceRend = 1002u;
inline constexpr uint32_t AilmentAmplification = 1003u;
inline constexpr uint32_t ArmorBreaker = 1004u;
inline constexpr uint32_t EnduringWard = 1005u;
} // namespace EndgameModifierIds

// 固定容量运行时终局修饰器组件：避免热路径堆分配与跨实体指针失效。
struct EndgameModifierRuntimeComponent {
  static constexpr size_t kMaxModifiers = 8;

  std::array<uint32_t, kMaxModifiers> outgoing_ids{};
  std::array<uint32_t, kMaxModifiers> incoming_ids{};
  uint8_t outgoing_count = 0;
  uint8_t incoming_count = 0;

  bool AddOutgoing(uint32_t id) noexcept {
    if (id == 0u) {
      return false;
    }
    for (uint8_t i = 0; i < outgoing_count; ++i) {
      if (outgoing_ids[i] == id) {
        return false;
      }
    }
    if (outgoing_count >= kMaxModifiers) {
      return false;
    }
    outgoing_ids[outgoing_count++] = id;
    return true;
  }

  bool AddIncoming(uint32_t id) noexcept {
    if (id == 0u) {
      return false;
    }
    for (uint8_t i = 0; i < incoming_count; ++i) {
      if (incoming_ids[i] == id) {
        return false;
      }
    }
    if (incoming_count >= kMaxModifiers) {
      return false;
    }
    incoming_ids[incoming_count++] = id;
    return true;
  }

  void Clear() noexcept {
    outgoing_count = 0;
    incoming_count = 0;
  }

  [[nodiscard]] std::span<const uint32_t> Outgoing() const noexcept {
    return {outgoing_ids.data(), outgoing_count};
  }

  [[nodiscard]] std::span<const uint32_t> Incoming() const noexcept {
    return {incoming_ids.data(), incoming_count};
  }
};

} // namespace NoMoreDay
