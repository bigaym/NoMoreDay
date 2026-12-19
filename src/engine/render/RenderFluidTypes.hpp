#pragma once
#include <raylib.h>
#include "core/render/RenderTypes.hpp"
#include <cstdint>
#include <cstddef>
#include <type_traits>

namespace NoMoreDay::components {

/**
 * @brief V5 SPH particle payload.
 * 48 bytes, 16-byte aligned (AD-2).
 */
struct alignas(16) GPUFluidParticle {
  Vector2 position = {0.0f, 0.0f};   // 8 (offset 0)
  Vector2 velocity = {0.0f, 0.0f};   // 8 (offset 8)
  Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f}; // 16 (offset 16)
  float density = 0.0f;              // 4 (offset 32)
  float pressure = 0.0f;             // 4 (offset 36)
  float lifetime = 0.0f;             // 4 (offset 40)
  uint32_t flags = 0;                // 4 (offset 44)
};

static_assert(std::is_standard_layout_v<GPUFluidParticle>,
              "GPUFluidParticle must be standard layout");
static_assert(offsetof(GPUFluidParticle, position) == 0);
static_assert(offsetof(GPUFluidParticle, velocity) == 8);
static_assert(offsetof(GPUFluidParticle, color) == 16);
static_assert(offsetof(GPUFluidParticle, density) == 32);
static_assert(offsetof(GPUFluidParticle, pressure) == 36);
static_assert(offsetof(GPUFluidParticle, lifetime) == 40);
static_assert(offsetof(GPUFluidParticle, flags) == 44);
static_assert(sizeof(GPUFluidParticle) == 48,
              "GPUFluidParticle struct must be exactly 48 bytes");
static_assert(alignof(GPUFluidParticle) == 16,
              "GPUFluidParticle must be 16-byte aligned");

/**
 * @brief V5 SPH runtime config payload.
 * 32 bytes.
 */
struct GPUFluidConfig {
  float smoothingRadius = 0.0f;  // 4
  float restDensity = 0.0f;      // 4
  float stiffness = 0.0f;        // 4
  float viscosity = 0.0f;        // 4
  Vector2 gravity = {0.0f, -9.8f}; // 8
  float surfaceTension = 0.0f;   // 4
  uint32_t maxParticles = 0;     // 4
};

static_assert(std::is_standard_layout_v<GPUFluidConfig>,
              "GPUFluidConfig must be standard layout");
static_assert(sizeof(GPUFluidConfig) == 32,
              "GPUFluidConfig struct must be exactly 32 bytes");
static_assert(alignof(GPUFluidConfig) == alignof(float),
              "GPUFluidConfig alignment mismatch");
static_assert(offsetof(GPUFluidConfig, smoothingRadius) == 0, "GPUFluidConfig::smoothingRadius offset mismatch");
static_assert(offsetof(GPUFluidConfig, restDensity) == 4, "GPUFluidConfig::restDensity offset mismatch");
static_assert(offsetof(GPUFluidConfig, stiffness) == 8, "GPUFluidConfig::stiffness offset mismatch");
static_assert(offsetof(GPUFluidConfig, viscosity) == 12, "GPUFluidConfig::viscosity offset mismatch");
static_assert(offsetof(GPUFluidConfig, gravity) == 16, "GPUFluidConfig::gravity offset mismatch");
static_assert(offsetof(GPUFluidConfig, surfaceTension) == 24, "GPUFluidConfig::surfaceTension offset mismatch");
static_assert(offsetof(GPUFluidConfig, maxParticles) == 28, "GPUFluidConfig::maxParticles offset mismatch");

} // namespace NoMoreDay::components
