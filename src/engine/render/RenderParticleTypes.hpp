#pragma once
#include <raylib.h>
#include "core/render/RenderTypes.hpp"
#include <cstdint>
#include <cstddef>
#include <type_traits>
#include <cmath>

namespace NoMoreDay::components {

// /**
//  * @brief CPU component to store previous position for interpolation.
//  */
// struct PrevPosition {
//   float x = 0.0f;
//   float y = 0.0f;
// };
// NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PrevPosition, x, y)

/**
 * @brief Structure for GPU particles matching SSBO layout.
 * STRICTLY 64 BYTES (16 * 4) to ensure cross-driver std430 compatibility.
 */
struct GPUParticle {
  Vector2 position = {0.0f, 0.0f};             // 8
  Vector2 velocity = {0.0f, 0.0f};             // 8
  Vector2 acceleration = {0.0f, 0.0f};         // 8
  Color color = {0, 0, 0, 0};                  // 4
  float lifetime = 0.0f;                       // 4
  float maxLifetime = 0.0f;                    // 4
  float scale = 0.0f;                          // 4
  uint32_t flags = 0;                          // 4
  float growthRate = 0.0f;                     // 4
  float rotation = 0.0f;                       // 4
  int16_t textureIndex = -1;                   // 2
  uint16_t subUV = 0;                          // 2 (rows << 8) | cols
  uint16_t animFrameCount = 0;                 // 2
  uint8_t blendMode = 0;                       // 1 (0=Alpha, 1=Additive)
  uint8_t subEmitterType = 0;                  // 1 (0=None)
  float subEmitterParam = 0.0f;                // 4

  GPUParticle() = default;
};

// Ensure Stride is exactly 64 bytes and layout assertions
static_assert(std::is_standard_layout_v<GPUParticle>, "GPUParticle must be standard layout");
static_assert(sizeof(GPUParticle) == 64,
              "GPUParticle struct must be exactly 64 bytes for SSBO alignment");
static_assert(offsetof(GPUParticle, position) == 0, "GPUParticle::position offset mismatch");
static_assert(offsetof(GPUParticle, velocity) == 8, "GPUParticle::velocity offset mismatch");
static_assert(offsetof(GPUParticle, acceleration) == 16, "GPUParticle::acceleration offset mismatch");
static_assert(offsetof(GPUParticle, color) == 24, "GPUParticle::color offset mismatch");
static_assert(offsetof(GPUParticle, lifetime) == 28, "GPUParticle::lifetime offset mismatch");
static_assert(offsetof(GPUParticle, maxLifetime) == 32, "GPUParticle::maxLifetime offset mismatch");
static_assert(offsetof(GPUParticle, scale) == 36, "GPUParticle::scale offset mismatch");
static_assert(offsetof(GPUParticle, flags) == 40, "GPUParticle::flags offset mismatch");
static_assert(offsetof(GPUParticle, growthRate) == 44, "GPUParticle::growthRate offset mismatch");
static_assert(offsetof(GPUParticle, rotation) == 48, "GPUParticle::rotation offset mismatch");
static_assert(offsetof(GPUParticle, textureIndex) == 52, "GPUParticle::textureIndex offset mismatch");
static_assert(offsetof(GPUParticle, subUV) == 54, "GPUParticle::subUV offset mismatch");
static_assert(offsetof(GPUParticle, animFrameCount) == 56, "GPUParticle::animFrameCount offset mismatch");
static_assert(offsetof(GPUParticle, blendMode) == 58, "GPUParticle::blendMode offset mismatch");
static_assert(offsetof(GPUParticle, subEmitterType) == 59, "GPUParticle::subEmitterType offset mismatch");
static_assert(offsetof(GPUParticle, subEmitterParam) == 60, "GPUParticle::subEmitterParam offset mismatch");

/**
 * @brief Structure for GPU distortion sources (screen-space shockwaves).
 * STRICTLY 16 BYTES for std430 alignment.
 */
struct GPUDistortionSource {
  float posX = 0.0f;
  float posY = 0.0f;
  float radius = 0.0f;
  float strength = 0.0f;
};

static_assert(std::is_standard_layout_v<GPUDistortionSource>, "GPUDistortionSource must be standard layout");
static_assert(sizeof(GPUDistortionSource) == 16,
              "GPUDistortionSource must be 16 bytes for SSBO alignment");
static_assert(offsetof(GPUDistortionSource, posX) == 0, "GPUDistortionSource::posX offset mismatch");
static_assert(offsetof(GPUDistortionSource, posY) == 4, "GPUDistortionSource::posY offset mismatch");
static_assert(offsetof(GPUDistortionSource, radius) == 8, "GPUDistortionSource::radius offset mismatch");
static_assert(offsetof(GPUDistortionSource, strength) == 12, "GPUDistortionSource::strength offset mismatch");

struct GPUTrailPoint {
  float posX = 0.0f;
  float posY = 0.0f;
  float dirX = 0.0f;
  float dirY = 0.0f;
  float width = 0.0f;
  float lifetime = 0.0f;
  uint32_t colorPacked = 0;
  uint32_t flags = 0;
};

static_assert(std::is_standard_layout_v<GPUTrailPoint>, "GPUTrailPoint must be standard layout");
static_assert(sizeof(GPUTrailPoint) == 32,
              "GPUTrailPoint struct must be exactly 32 bytes for SSBO alignment");
static_assert(offsetof(GPUTrailPoint, posX) == 0, "GPUTrailPoint::posX offset mismatch");
static_assert(offsetof(GPUTrailPoint, posY) == 4, "GPUTrailPoint::posY offset mismatch");
static_assert(offsetof(GPUTrailPoint, dirX) == 8, "GPUTrailPoint::dirX offset mismatch");
static_assert(offsetof(GPUTrailPoint, dirY) == 12, "GPUTrailPoint::dirY offset mismatch");
static_assert(offsetof(GPUTrailPoint, width) == 16, "GPUTrailPoint::width offset mismatch");
static_assert(offsetof(GPUTrailPoint, lifetime) == 20, "GPUTrailPoint::lifetime offset mismatch");
static_assert(offsetof(GPUTrailPoint, colorPacked) == 24, "GPUTrailPoint::colorPacked offset mismatch");
static_assert(offsetof(GPUTrailPoint, flags) == 28, "GPUTrailPoint::flags offset mismatch");

struct GPUTrailHeader {
  int32_t headIndex = 0;
  int32_t pointCount = 0;
  int32_t maxPoints = 64;
  float maxLifetime = 0.5f;
  float widthStart = 8.0f;
  float widthEnd = 1.0f;
  uint32_t colorStart = 0xFFFFFFFF;
  uint32_t colorEnd = 0x00000000;
};

static_assert(std::is_standard_layout_v<GPUTrailHeader>, "GPUTrailHeader must be standard layout");
static_assert(sizeof(GPUTrailHeader) == 32,
              "GPUTrailHeader struct must be exactly 32 bytes");
static_assert(offsetof(GPUTrailHeader, headIndex) == 0, "GPUTrailHeader::headIndex offset mismatch");
static_assert(offsetof(GPUTrailHeader, pointCount) == 4, "GPUTrailHeader::pointCount offset mismatch");
static_assert(offsetof(GPUTrailHeader, maxPoints) == 8, "GPUTrailHeader::maxPoints offset mismatch");
static_assert(offsetof(GPUTrailHeader, maxLifetime) == 12, "GPUTrailHeader::maxLifetime offset mismatch");
static_assert(offsetof(GPUTrailHeader, widthStart) == 16, "GPUTrailHeader::widthStart offset mismatch");
static_assert(offsetof(GPUTrailHeader, widthEnd) == 20, "GPUTrailHeader::widthEnd offset mismatch");
static_assert(offsetof(GPUTrailHeader, colorStart) == 24, "GPUTrailHeader::colorStart offset mismatch");
static_assert(offsetof(GPUTrailHeader, colorEnd) == 28, "GPUTrailHeader::colorEnd offset mismatch");

enum class ForceFieldType : uint32_t {
  Radial = 0,
  Vortex = 1,
  Noise = 2,
};

struct GPUForceField {
  float posX = 0.0f;
  float posY = 0.0f;
  float radius = 100.0f;
  float strength = 50.0f;
  uint32_t type = 0;
  float falloff = 1.0f;
  float noiseFrequency = 1.0f;
  float padding = 0.0f;
};

static_assert(std::is_standard_layout_v<GPUForceField>, "GPUForceField must be standard layout");
static_assert(sizeof(GPUForceField) == 32,
              "GPUForceField struct must be exactly 32 bytes");
static_assert(offsetof(GPUForceField, posX) == 0, "GPUForceField::posX offset mismatch");
static_assert(offsetof(GPUForceField, posY) == 4, "GPUForceField::posY offset mismatch");
static_assert(offsetof(GPUForceField, radius) == 8, "GPUForceField::radius offset mismatch");
static_assert(offsetof(GPUForceField, strength) == 12, "GPUForceField::strength offset mismatch");
static_assert(offsetof(GPUForceField, type) == 16, "GPUForceField::type offset mismatch");
static_assert(offsetof(GPUForceField, falloff) == 20, "GPUForceField::falloff offset mismatch");
static_assert(offsetof(GPUForceField, noiseFrequency) == 24, "GPUForceField::noiseFrequency offset mismatch");
static_assert(offsetof(GPUForceField, padding) == 28, "GPUForceField::padding offset mismatch");

} // namespace NoMoreDay::components
