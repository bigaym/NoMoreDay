#pragma once
#include "game/foundation/components/CombatStats.hpp"
#include "raylib.h"
#include <bitset>
#include <cstdint>

namespace NoMoreDay {

// 技能施放瞬间的只读快照，供影子施法与延迟效果复用。
struct SkillSnapshot {
  uint32_t skill_id = 0;
  Vector2 position = {0, 0};
  Vector2 target_pos = {0, 0};
  CombatStats stats;
  bool is_empowered = false;
  uint64_t cast_id = 0;
  std::bitset<128> active_nodes;
};

} // namespace NoMoreDay
