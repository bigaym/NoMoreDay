#pragma once
#include <raylib.h>
#include "core/render/RenderTypes.hpp"
#include <cstdint>
#include <cstddef>
#include <type_traits>

namespace NoMoreDay::components {

/**
 * @brief Emissive material stamp projection payload (CPU-side span DTO).
 *
 * Produced by the Game-side EmissiveStampAdapter from the ECS
 * (Position + ActiveMaterialSwap, KilledTag-excluded, resolved via
 * MaterialManager) and consumed by RadianceCascadesPass::RunMaterialEmissive,
 * which keeps the world->pixel conversion and per-stamp compute dispatch.
 */
struct EmissiveStampInput {
  Vector2 worldPos = {0.0f, 0.0f};    // world-space center
  float worldHalfExtent = 0.0f;       // max(Radius, sprite half-extent, 24)
  int maskLayer = 0;                  // material mask texture-array layer
  Vector4 emissionRGBA = {0.0f, 0.0f, 0.0f, 0.0f}; // RGB + intensity
};

/**
 * @brief V5 radiance cascade runtime configuration payload.
 * 32 bytes.
 */
struct RadianceCascadeConfig {
  uint32_t numLevels = 0;
  uint32_t raysPerProbe = 0;
  float baseInterval = 0.0f;
  float temporalWeight = 0.9f;
  uint32_t halfResolution = 0;
  uint32_t sdfUpdateInterval = 1;
  float giIntensity = 1.0f;
  uint32_t reserved = 0;
};

static_assert(std::is_standard_layout_v<RadianceCascadeConfig>,
              "RadianceCascadeConfig must be standard layout");
static_assert(sizeof(RadianceCascadeConfig) == 32,
              "RadianceCascadeConfig struct must be exactly 32 bytes");
static_assert(alignof(RadianceCascadeConfig) == alignof(uint32_t),
              "RadianceCascadeConfig alignment mismatch");
static_assert(offsetof(RadianceCascadeConfig, numLevels) == 0, "RadianceCascadeConfig::numLevels offset mismatch");
static_assert(offsetof(RadianceCascadeConfig, raysPerProbe) == 4, "RadianceCascadeConfig::raysPerProbe offset mismatch");
static_assert(offsetof(RadianceCascadeConfig, baseInterval) == 8, "RadianceCascadeConfig::baseInterval offset mismatch");
static_assert(offsetof(RadianceCascadeConfig, temporalWeight) == 12, "RadianceCascadeConfig::temporalWeight offset mismatch");
static_assert(offsetof(RadianceCascadeConfig, halfResolution) == 16, "RadianceCascadeConfig::halfResolution offset mismatch");
static_assert(offsetof(RadianceCascadeConfig, sdfUpdateInterval) == 20, "RadianceCascadeConfig::sdfUpdateInterval offset mismatch");
static_assert(offsetof(RadianceCascadeConfig, giIntensity) == 24, "RadianceCascadeConfig::giIntensity offset mismatch");
static_assert(offsetof(RadianceCascadeConfig, reserved) == 28, "RadianceCascadeConfig::reserved offset mismatch");

} // namespace NoMoreDay::components
