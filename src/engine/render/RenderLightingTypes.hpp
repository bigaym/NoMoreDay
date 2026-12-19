#pragma once
#include <raylib.h>
#include "core/render/RenderTypes.hpp"
#include <cstdint>
#include <cstddef>
#include <type_traits>
#include <cmath>

namespace NoMoreDay::components {

struct GPULight {
  float posX = 0.0f;
  float posY = 0.0f;
  float radius = 100.0f;
  float intensity = 1.0f;
  float colorR = 1.0f;
  float colorG = 1.0f;
  float colorB = 1.0f;
  float colorA = 1.0f;
  float dirX = 1.0f;
  float dirY = 0.0f;
  float spotCosHalfAngle = -1.0f;
  float spotOuterCos = -1.0f;
  uint32_t lightType = static_cast<uint32_t>(LightType::PointLight);
  uint32_t shadowMapIndex = 0u;
  uint32_t priority = 0u;
  uint32_t flags = 0u;
};

static_assert(std::is_standard_layout_v<GPULight>, "GPULight must be standard layout");
static_assert(sizeof(GPULight) == 64,
              "GPULight struct must be exactly 64 bytes for SSBO alignment");
static_assert(offsetof(GPULight, posX) == 0, "GPULight::posX offset mismatch");
static_assert(offsetof(GPULight, posY) == 4, "GPULight::posY offset mismatch");
static_assert(offsetof(GPULight, radius) == 8, "GPULight::radius offset mismatch");
static_assert(offsetof(GPULight, intensity) == 12, "GPULight::intensity offset mismatch");
static_assert(offsetof(GPULight, colorR) == 16, "GPULight::colorR offset mismatch");
static_assert(offsetof(GPULight, colorG) == 20, "GPULight::colorG offset mismatch");
static_assert(offsetof(GPULight, colorB) == 24, "GPULight::colorB offset mismatch");
static_assert(offsetof(GPULight, colorA) == 28, "GPULight::colorA offset mismatch");
static_assert(offsetof(GPULight, dirX) == 32, "GPULight::dirX offset mismatch");
static_assert(offsetof(GPULight, dirY) == 36, "GPULight::dirY offset mismatch");
static_assert(offsetof(GPULight, spotCosHalfAngle) == 40, "GPULight::spotCosHalfAngle offset mismatch");
static_assert(offsetof(GPULight, spotOuterCos) == 44, "GPULight::spotOuterCos offset mismatch");
static_assert(offsetof(GPULight, lightType) == 48, "GPULight::lightType offset mismatch");
static_assert(offsetof(GPULight, shadowMapIndex) == 52, "GPULight::shadowMapIndex offset mismatch");
static_assert(offsetof(GPULight, priority) == 56, "GPULight::priority offset mismatch");
static_assert(offsetof(GPULight, flags) == 60, "GPULight::flags offset mismatch");

// V3 Baseline ABI placeholders (Step A)
struct GPUShadowCaster {
  float posX = 0.0f;
  float posY = 0.0f;
  float radius = 0.0f;
  float occluderHeight = 0.0f;
  uint32_t shapeIndex = 0;
  uint32_t dynamicFlag = 0;
  uint32_t reserved0 = 0;
  uint32_t reserved1 = 0;
};
static_assert(std::is_standard_layout_v<GPUShadowCaster>,
              "GPUShadowCaster must be standard layout");
static_assert(sizeof(GPUShadowCaster) == 32,
              "GPUShadowCaster struct must be exactly 32 bytes");
static_assert(alignof(GPUShadowCaster) == alignof(float),
              "GPUShadowCaster alignment mismatch");
static_assert(offsetof(GPUShadowCaster, posX) == 0, "GPUShadowCaster::posX offset mismatch");
static_assert(offsetof(GPUShadowCaster, posY) == 4, "GPUShadowCaster::posY offset mismatch");
static_assert(offsetof(GPUShadowCaster, radius) == 8, "GPUShadowCaster::radius offset mismatch");
static_assert(offsetof(GPUShadowCaster, occluderHeight) == 12, "GPUShadowCaster::occluderHeight offset mismatch");
static_assert(offsetof(GPUShadowCaster, shapeIndex) == 16, "GPUShadowCaster::shapeIndex offset mismatch");
static_assert(offsetof(GPUShadowCaster, dynamicFlag) == 20, "GPUShadowCaster::dynamicFlag offset mismatch");
static_assert(offsetof(GPUShadowCaster, reserved0) == 24, "GPUShadowCaster::reserved0 offset mismatch");
static_assert(offsetof(GPUShadowCaster, reserved1) == 28, "GPUShadowCaster::reserved1 offset mismatch");

struct GPUShadowLight {
  uint32_t lightId = 0;
  uint32_t shadowType = 0;
  uint32_t reserved0 = 0;
  uint32_t reserved1 = 0;
  float atlasRect[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  float penumbraParams[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(std::is_standard_layout_v<GPUShadowLight>,
              "GPUShadowLight must be standard layout");
static_assert(sizeof(GPUShadowLight) == 48,
              "GPUShadowLight struct must be exactly 48 bytes");
static_assert(alignof(GPUShadowLight) == alignof(float),
              "GPUShadowLight alignment mismatch");
static_assert(offsetof(GPUShadowLight, lightId) == 0, "GPUShadowLight::lightId offset mismatch");
static_assert(offsetof(GPUShadowLight, shadowType) == 4, "GPUShadowLight::shadowType offset mismatch");
static_assert(offsetof(GPUShadowLight, reserved0) == 8, "GPUShadowLight::reserved0 offset mismatch");
static_assert(offsetof(GPUShadowLight, reserved1) == 12, "GPUShadowLight::reserved1 offset mismatch");
static_assert(offsetof(GPUShadowLight, atlasRect) == 16, "GPUShadowLight::atlasRect offset mismatch");
static_assert(offsetof(GPUShadowLight, penumbraParams) == 32, "GPUShadowLight::penumbraParams offset mismatch");

struct GPUShadowAtlasMeta {
  uint32_t tileIndex = 0;
  uint32_t lastUsedFrame = 0;
  float priorityScore = 0.0f;
  float occupancy = 0.0f;
};
static_assert(std::is_standard_layout_v<GPUShadowAtlasMeta>,
              "GPUShadowAtlasMeta must be standard layout");
static_assert(sizeof(GPUShadowAtlasMeta) == 16,
              "GPUShadowAtlasMeta struct must be exactly 16 bytes");
static_assert(alignof(GPUShadowAtlasMeta) == alignof(float),
              "GPUShadowAtlasMeta alignment mismatch");
static_assert(offsetof(GPUShadowAtlasMeta, tileIndex) == 0, "GPUShadowAtlasMeta::tileIndex offset mismatch");
static_assert(offsetof(GPUShadowAtlasMeta, lastUsedFrame) == 4, "GPUShadowAtlasMeta::lastUsedFrame offset mismatch");
static_assert(offsetof(GPUShadowAtlasMeta, priorityScore) == 8, "GPUShadowAtlasMeta::priorityScore offset mismatch");
static_assert(offsetof(GPUShadowAtlasMeta, occupancy) == 12, "GPUShadowAtlasMeta::occupancy offset mismatch");

struct GPUClusterHeader {
  uint32_t offset = 0;
  uint32_t pointCount = 0;
  uint32_t spotCount = 0;
  uint32_t areaCount = 0;
};
static_assert(std::is_standard_layout_v<GPUClusterHeader>,
              "GPUClusterHeader must be standard layout");
static_assert(sizeof(GPUClusterHeader) == 16,
              "GPUClusterHeader struct must be exactly 16 bytes");
static_assert(alignof(GPUClusterHeader) == alignof(uint32_t),
              "GPUClusterHeader alignment mismatch");
static_assert(offsetof(GPUClusterHeader, offset) == 0, "GPUClusterHeader::offset offset mismatch");
static_assert(offsetof(GPUClusterHeader, pointCount) == 4, "GPUClusterHeader::pointCount offset mismatch");
static_assert(offsetof(GPUClusterHeader, spotCount) == 8, "GPUClusterHeader::spotCount offset mismatch");
static_assert(offsetof(GPUClusterHeader, areaCount) == 12, "GPUClusterHeader::areaCount offset mismatch");

struct GPUClusterCounters {
  uint32_t writeCursor = 0;
  uint32_t overflowPoint = 0;
  uint32_t overflowSpot = 0;
  uint32_t overflowArea = 0;
  uint32_t overflowLine = 0;
  uint32_t reserved0 = 0;
  uint32_t reserved1 = 0;
  uint32_t reserved2 = 0;
};
static_assert(std::is_standard_layout_v<GPUClusterCounters>,
              "GPUClusterCounters must be standard layout");
static_assert(sizeof(GPUClusterCounters) == 32,
              "GPUClusterCounters struct must be exactly 32 bytes");
static_assert(alignof(GPUClusterCounters) == alignof(uint32_t),
              "GPUClusterCounters alignment mismatch");
static_assert(offsetof(GPUClusterCounters, writeCursor) == 0, "GPUClusterCounters::writeCursor offset mismatch");
static_assert(offsetof(GPUClusterCounters, overflowPoint) == 4, "GPUClusterCounters::overflowPoint offset mismatch");
static_assert(offsetof(GPUClusterCounters, overflowSpot) == 8, "GPUClusterCounters::overflowSpot offset mismatch");
static_assert(offsetof(GPUClusterCounters, overflowArea) == 12, "GPUClusterCounters::overflowArea offset mismatch");
static_assert(offsetof(GPUClusterCounters, overflowLine) == 16, "GPUClusterCounters::overflowLine offset mismatch");
static_assert(offsetof(GPUClusterCounters, reserved0) == 20, "GPUClusterCounters::reserved0 offset mismatch");
static_assert(offsetof(GPUClusterCounters, reserved1) == 24, "GPUClusterCounters::reserved1 offset mismatch");
static_assert(offsetof(GPUClusterCounters, reserved2) == 28, "GPUClusterCounters::reserved2 offset mismatch");

struct GPUClusterLightIndex {
  uint32_t lightIndex = 0;
};
static_assert(std::is_standard_layout_v<GPUClusterLightIndex>,
              "GPUClusterLightIndex must be standard layout");
static_assert(sizeof(GPUClusterLightIndex) == 4,
              "GPUClusterLightIndex struct must be exactly 4 bytes");
static_assert(alignof(GPUClusterLightIndex) == alignof(uint32_t),
              "GPUClusterLightIndex alignment mismatch");
static_assert(offsetof(GPUClusterLightIndex, lightIndex) == 0, "GPUClusterLightIndex::lightIndex offset mismatch");

struct GPUClusterPackedLight {
  float posX = 0.0f;
  float posY = 0.0f;
  float radius = 0.0f;
  float invRadiusSq = 0.0f;
  float colorTimesIntensityR = 0.0f;
  float colorTimesIntensityG = 0.0f;
  float colorTimesIntensityB = 0.0f;
  float spotCosHalfAngle = -1.0f;
  float spotOuterCos = -1.0f;
  float dirX = 1.0f;
  float dirY = 0.0f;
  uint32_t lightType = 0;
  uint32_t shadowMapIndex = 0u;
  uint32_t flags = 0u;
  uint32_t reserved0 = 0u;
  uint32_t reserved1 = 0u;
};
static_assert(std::is_standard_layout_v<GPUClusterPackedLight>,
              "GPUClusterPackedLight must be standard layout");
static_assert(sizeof(GPUClusterPackedLight) == 64,
              "GPUClusterPackedLight struct must be exactly 64 bytes");
static_assert(alignof(GPUClusterPackedLight) == alignof(float),
              "GPUClusterPackedLight alignment mismatch");
static_assert(offsetof(GPUClusterPackedLight, posX) == 0, "GPUClusterPackedLight::posX offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, posY) == 4, "GPUClusterPackedLight::posY offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, radius) == 8, "GPUClusterPackedLight::radius offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, invRadiusSq) == 12, "GPUClusterPackedLight::invRadiusSq offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, colorTimesIntensityR) == 16, "GPUClusterPackedLight::colorTimesIntensityR offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, colorTimesIntensityG) == 20, "GPUClusterPackedLight::colorTimesIntensityG offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, colorTimesIntensityB) == 24, "GPUClusterPackedLight::colorTimesIntensityB offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, spotCosHalfAngle) == 28, "GPUClusterPackedLight::spotCosHalfAngle offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, spotOuterCos) == 32, "GPUClusterPackedLight::spotOuterCos offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, dirX) == 36, "GPUClusterPackedLight::dirX offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, dirY) == 40, "GPUClusterPackedLight::dirY offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, lightType) == 44, "GPUClusterPackedLight::lightType offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, shadowMapIndex) == 48, "GPUClusterPackedLight::shadowMapIndex offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, flags) == 52, "GPUClusterPackedLight::flags offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, reserved0) == 56, "GPUClusterPackedLight::reserved0 offset mismatch");
static_assert(offsetof(GPUClusterPackedLight, reserved1) == 60, "GPUClusterPackedLight::reserved1 offset mismatch");

struct GPULightBounds {
  Vector2 minXY = {0.0f, 0.0f};
  Vector2 maxXY = {0.0f, 0.0f};
  float minLayer = 0.0f;
  float maxLayer = 0.0f;
  uint32_t lightIndex = 0;
  uint32_t reserved = 0;
};
static_assert(std::is_standard_layout_v<GPULightBounds>,
              "GPULightBounds must be standard layout");
static_assert(sizeof(GPULightBounds) == 32,
              "GPULightBounds struct must be exactly 32 bytes");
static_assert(alignof(GPULightBounds) == alignof(float),
              "GPULightBounds alignment mismatch");
static_assert(offsetof(GPULightBounds, minXY) == 0, "GPULightBounds::minXY offset mismatch");
static_assert(offsetof(GPULightBounds, maxXY) == 8, "GPULightBounds::maxXY offset mismatch");
static_assert(offsetof(GPULightBounds, minLayer) == 16, "GPULightBounds::minLayer offset mismatch");
static_assert(offsetof(GPULightBounds, maxLayer) == 20, "GPULightBounds::maxLayer offset mismatch");
static_assert(offsetof(GPULightBounds, lightIndex) == 24, "GPULightBounds::lightIndex offset mismatch");
static_assert(offsetof(GPULightBounds, reserved) == 28, "GPULightBounds::reserved offset mismatch");

} // namespace NoMoreDay::components
