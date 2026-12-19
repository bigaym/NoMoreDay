#pragma once
#include "game/foundation/data/TagRegistry.hpp"
#include <array>
#include <bit>
#include <cstdint>

namespace NoMoreDay {

/**
 * @brief DamagePool stores flat damage values for multiple types.
 * Indexed by the bit position of the DamageType tag (0-15).
 */
struct alignas(64) DamagePool {
  std::array<float, 16> values = {0.0f};

  void Clear() { values.fill(0.0f); }

  void Add(Tag type, float amount) {
    // Find bit index
    uint64_t val = static_cast<uint64_t>(type);
    if (val == 0)
      return;

    // __builtin_ctzll finds the number of trailing zeros, which is the bit
    // index for single bit tags
    int index = std::countr_zero(val);
    if (index < 16) {
      values[index] += amount;
    }
  }

  float Get(Tag type) const {
    uint64_t val = static_cast<uint64_t>(type);
    if (val == 0)
      return 0.0f;
    int index = std::countr_zero(val);
    if (index < 16) {
      return values[index];
    }
    return 0.0f;
  }

  void Merge(const DamagePool &other) {
    for (size_t i = 0; i < 16; ++i) {
      values[i] += other.values[i];
    }
  }
};

static_assert(alignof(DamagePool) == 64, "DamagePool must be 64-byte aligned");

static_assert(sizeof(DamagePool) == 64, "DamagePool size must be 64 bytes");

enum class ModifierType : uint8_t {
  Flat,      // Added to base damage
  Increased, // Summed together (1 + inc1 + inc2 + ...)
  More,      // Multiplied independently (* more1 * more2 * ...)
  Convert,   // Convert X% of A to B
  GainExtra, // Gain X% of A as extra B
};

/**
 * @brief DamageModifier defines how a damage value is modified.
 */
struct DamageModifier {
  Tag source_tag =
      Tag::None; // Tag this modifier applies to (e.g., Physical, Melee)
  Tag target_tag = Tag::None; // Tag the output has (used for Convert/GainExtra)
  float value = 0.0f;
  ModifierType type = ModifierType::Flat;

  bool operator==(const DamageModifier &) const = default;
};

// 64 字节缓存行对齐的轻量伤害上下文 (Zero Heap Allocation, Standard Layout)
struct alignas(64) DamagePayloadContext {
  float base_damage_min = 0.0f;
  float base_damage_max = 0.0f;
  float crit_chance = 0.0f;      // 归一化暴击率 [0.0, 1.0] (例如 0.05f 为 5%，1.0f 为 100%)
  float crit_multiplier = 1.5f;
  float increased_damage = 0.0f; // 增伤小数加成 (例如 0.5f 为 +50% 增伤；基准无加成为 0.0f)
  float more_damage = 1.0f;      // More 乘算倍率 (默认 1.0f)
  Tag effective_tags = Tag::None;
  uint32_t source_skill_id = 0;
  uint8_t trigger_depth = 0;

  bool operator==(const DamagePayloadContext &) const = default;
};

static_assert(std::is_standard_layout_v<DamagePayloadContext>);

} // namespace NoMoreDay
