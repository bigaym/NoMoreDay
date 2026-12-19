#pragma once

#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "raylib.h"
#include <cstdint>
#include <entt/entt.hpp>

namespace NoMoreDay {

struct ShadowCloneComponent {};

/**
 * @brief Marker indicating the next valid skill should be duplicated by Shadow
 * Kill Array.
 */
struct ShadowKillArrayReady {};

/**
 * @brief Component for the shadow entity itself.
 */
struct ShadowComponent {
  SkillSnapshot snapshot;
  float delay = 0.0f;     // Time before skill is triggered
  float lifetime = 1.0f;  // Total time before entity is destroyed
  bool triggered = false; // Whether the skill effect has been fired
  float damage_scale =
      0.3f; // Damage multiplier for skills cast by this shadow (Default 30%)
};

/**
 * @brief 3050 影分身标记：分身体在存活期内绑定并复刻本体的技能。
 */
struct ShadowCloneMimic {
  entt::entity owner = entt::null; // 分身体归属的本体
  bool awaiting_skill = true;      // 尚未绑定复刻技能
};

/**
 * @brief Component to mark an entity for specific "Ink/Shadow" visual
 * rendering.
 */
struct ShadowVisualComponent {
  Color color_tint = {50, 0, 50, 150}; // Dark purple/black tint
  bool use_shader = false;             // Whether to use the ink shader
};

struct ShadowLifetime {
  float remaining = 1.0f;
};

} // namespace NoMoreDay
