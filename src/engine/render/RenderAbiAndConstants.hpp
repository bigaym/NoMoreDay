#pragma once
#include <cstdint>

namespace NoMoreDay::render::abi {
inline constexpr uint32_t GPU_ABI_VERSION = 5;
inline constexpr uint32_t GPU_ABI_COMPAT_MIN_VERSION =
    (GPU_ABI_VERSION > 0) ? (GPU_ABI_VERSION - 1) : 0;
}

namespace NoMoreDay::Constants::GPU {
  // Texture Array Constraints
  constexpr int TEXTURE_LAYER_SIZE = 128; // Standardized sprite size (px)
  constexpr int SDF_CIRCLE_TYPE = -1;     // Special type for SDF rendering
  constexpr int MAX_FORCE_FIELDS = 16;
  constexpr int MAX_TRAILS = 512;
  constexpr int MAX_TRAIL_POINTS_PER_TRAIL = 64;
  
  // Status Visual Indices (packed into activeStatusMask bits)
  constexpr uint32_t STATUS_NONE = 0;
  constexpr uint32_t STATUS_FROZEN = 1 << 0;
  constexpr uint32_t STATUS_BURNING = 1 << 1;
  constexpr uint32_t STATUS_POISONED = 1 << 2;
  constexpr uint32_t STATUS_SHOCKED = 1 << 3;
}

namespace NoMoreDay::Constants::Lighting {
constexpr float FIRE_RADIUS = 120.0f;
constexpr float FIRE_INTENSITY = 1.5f;
constexpr float FIRE_COLOR_R = 1.0f;
constexpr float FIRE_COLOR_G = 0.7f;
constexpr float FIRE_COLOR_B = 0.3f;

constexpr float SKILL_ICE_RADIUS = 80.0f;
constexpr float SKILL_ICE_INTENSITY = 2.0f;
constexpr float SKILL_ICE_COLOR_R = 0.5f;
constexpr float SKILL_ICE_COLOR_G = 0.8f;
constexpr float SKILL_ICE_COLOR_B = 1.0f;

constexpr float EXPLOSION_RADIUS = 300.0f;
constexpr float EXPLOSION_INTENSITY = 5.0f;

constexpr float AMBIENT_FIREFLY_RADIUS = 40.0f;
constexpr float AMBIENT_FIREFLY_INTENSITY = 0.5f;

constexpr int MAX_LIGHTS = 4096;
}

namespace NoMoreDay::render::skillfx {
inline constexpr uint32_t kElementBits = 4u;
inline constexpr uint32_t kElementMask = (1u << kElementBits) - 1u; // low 4 bits
inline constexpr uint32_t kSkillIdShift = kElementBits;
inline constexpr uint32_t kSkillIdBits = 8u;
inline constexpr uint32_t kSkillIdMask = ((1u << kSkillIdBits) - 1u) << kSkillIdShift;

inline constexpr uint32_t PackSkillEffectFlags(const uint8_t elementType,
                                               const uint32_t skillId) {
  const uint32_t e = static_cast<uint32_t>(elementType) & kElementMask;
  const uint32_t s = (skillId << kSkillIdShift) & kSkillIdMask;
  return e | s;
}

inline constexpr uint8_t UnpackSkillEffectElementType(const uint32_t flags) {
  return static_cast<uint8_t>(flags & kElementMask);
}

inline constexpr uint32_t UnpackSkillEffectSkillId(const uint32_t flags) {
  return (flags & kSkillIdMask) >> kSkillIdShift;
}
} // namespace NoMoreDay::render::skillfx
