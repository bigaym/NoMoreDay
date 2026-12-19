#pragma once

#include <cstdint>

namespace NoMoreDay {

// 1. 伤害类型定义

// 使用枚举作为数组索引，方便 SIMD 优化和统一计算
enum class DamageType : uint8_t {
  Physical = 0,
  Fire,
  Cold,
  Lightning,
  Poison,
  Shadow,
  True, // 无视护盾、防御、抗性的真实伤害，仅受到伤害减免类型防御的影响
  Count // 6种类型
};

// 辅助：获取类型名称（用于 UI 显示或调试）
constexpr const char *GetDamageTypeName(DamageType type) {
  switch (type) {
  case DamageType::Physical:
    return "Physical";
  case DamageType::Fire:
    return "Fire";
  case DamageType::Cold:
    return "Cold";
  case DamageType::Lightning:
    return "Lightning";
  case DamageType::Poison:
    return "Poison";
  case DamageType::Shadow:
    return "Shadow";
  default:
    return "Unknown";
  }
}

} // namespace NoMoreDay
