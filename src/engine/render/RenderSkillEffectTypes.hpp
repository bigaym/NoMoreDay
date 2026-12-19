#pragma once
#include <raylib.h>
#include "core/render/RenderTypes.hpp"
#include <cstdint>
#include <cstddef>
#include <type_traits>

namespace NoMoreDay::components {

/**
 * @brief Structure for GPU skill effects (SDF Rendering).
 * STRICTLY 64 BYTES (16 * 4) for alignment.
 */
struct GPUSkillEffect {
  Vector2 position = {0.0f, 0.0f};              // 8
  Vector2 velocity = {0.0f, 0.0f};              // 8
  Vector4 coreColor = {1.0f, 1.0f, 1.0f, 1.0f}; // 16
  Vector4 glowColor = {1.0f, 1.0f, 1.0f, 1.0f}; // 16
  float radius = 0.0f;                          // 4
  float sectorAngle = 0.0f;                     // 4 (Degrees)
  uint32_t flags = 0u; // 4 (low 4 bits: elementType, next 8 bits: skillId)
  float type = 0.0f; // 4 (0=Fan,1=Disc,2=Blade,3=Crescent,4=Ring,5=EllipseRing)

  GPUSkillEffect() = default;
};

// Ensure Stride is exactly 64 bytes
static_assert(std::is_standard_layout_v<GPUSkillEffect>,
              "GPUSkillEffect must be standard layout");
static_assert(
    sizeof(GPUSkillEffect) == 64,
    "GPUSkillEffect struct must be exactly 64 bytes for SSBO alignment");
static_assert(offsetof(GPUSkillEffect, position) == 0, "GPUSkillEffect::position offset mismatch");
static_assert(offsetof(GPUSkillEffect, velocity) == 8, "GPUSkillEffect::velocity offset mismatch");
static_assert(offsetof(GPUSkillEffect, coreColor) == 16, "GPUSkillEffect::coreColor offset mismatch");
static_assert(offsetof(GPUSkillEffect, glowColor) == 32, "GPUSkillEffect::glowColor offset mismatch");
static_assert(offsetof(GPUSkillEffect, radius) == 48, "GPUSkillEffect::radius offset mismatch");
static_assert(offsetof(GPUSkillEffect, sectorAngle) == 52, "GPUSkillEffect::sectorAngle offset mismatch");
static_assert(offsetof(GPUSkillEffect, flags) == 56, "GPUSkillEffect::flags offset mismatch");
static_assert(offsetof(GPUSkillEffect, type) == 60, "GPUSkillEffect::type offset mismatch");

/**
 * @brief Structure for GPU HoloBlade instances.
 * 48 Bytes (16 * 3) for alignment.
 */
struct HoloBladeInstance {
  Vector2 position = {0.0f, 0.0f};              // 8
  float rotation = 0.0f;                        // 4
  float scale = 1.0f;                           // 4
  Vector4 holoColor = {1.0f, 1.0f, 1.0f, 1.0f}; // 16
  float rimStrength = 0.0f;                     // 4
  float noiseSpeed = 0.0f;                      // 4
  float padding[2] = {0.0f, 0.0f};              // 8

  HoloBladeInstance() = default;
};

static_assert(std::is_standard_layout_v<HoloBladeInstance>,
              "HoloBladeInstance must be standard layout");
static_assert(sizeof(HoloBladeInstance) == 48,
              "HoloBladeInstance struct must be 48 bytes for SSBO alignment");
static_assert(offsetof(HoloBladeInstance, position) == 0, "HoloBladeInstance::position offset mismatch");
static_assert(offsetof(HoloBladeInstance, rotation) == 8, "HoloBladeInstance::rotation offset mismatch");
static_assert(offsetof(HoloBladeInstance, scale) == 12, "HoloBladeInstance::scale offset mismatch");
static_assert(offsetof(HoloBladeInstance, holoColor) == 16, "HoloBladeInstance::holoColor offset mismatch");
static_assert(offsetof(HoloBladeInstance, rimStrength) == 32, "HoloBladeInstance::rimStrength offset mismatch");
static_assert(offsetof(HoloBladeInstance, noiseSpeed) == 36, "HoloBladeInstance::noiseSpeed offset mismatch");
static_assert(offsetof(HoloBladeInstance, padding) == 40, "HoloBladeInstance::padding offset mismatch");

} // namespace NoMoreDay::components
