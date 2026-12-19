#pragma once
#include <raylib.h>
#include "core/render/RenderTypes.hpp"
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <type_traits>
#include <cmath>

namespace NoMoreDay::components {

struct alignas(16) GPUMaterialDataV3 {
  Vector4 baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
  Vector4 emissiveAndIntensity = {0.0f, 0.0f, 0.0f, 0.0f};
  Vector4 pbrParams = {0.6f, 0.0f, 1.0f, 0.0f};
  Vector4 textureSlots = {-1.0f, -1.0f, -1.0f, -1.0f};
  Vector4 fresnelControl = {0.04f, 0.3f, 0.1f, 0.0f};
  Vector4 uvParams = {1.0f, 1.0f, 0.0f, 0.0f};
  Vector4 reserved0 = {0.0f, 0.0f, 0.0f, 0.0f};
  Vector4 reserved1 = {0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(std::is_standard_layout_v<GPUMaterialDataV3>,
              "GPUMaterialDataV3 must be standard layout");
static_assert(sizeof(GPUMaterialDataV3) == 128,
              "GPUMaterialDataV3 struct must be exactly 128 bytes");
static_assert(alignof(GPUMaterialDataV3) == 16,
              "GPUMaterialDataV3 alignment must be 16 bytes");
static_assert(offsetof(GPUMaterialDataV3, baseColor) == 0, "GPUMaterialDataV3::baseColor offset mismatch");
static_assert(offsetof(GPUMaterialDataV3, emissiveAndIntensity) == 16, "GPUMaterialDataV3::emissiveAndIntensity offset mismatch");
static_assert(offsetof(GPUMaterialDataV3, pbrParams) == 32, "GPUMaterialDataV3::pbrParams offset mismatch");
static_assert(offsetof(GPUMaterialDataV3, textureSlots) == 48, "GPUMaterialDataV3::textureSlots offset mismatch");
static_assert(offsetof(GPUMaterialDataV3, fresnelControl) == 64, "GPUMaterialDataV3::fresnelControl offset mismatch");
static_assert(offsetof(GPUMaterialDataV3, uvParams) == 80, "GPUMaterialDataV3::uvParams offset mismatch");
static_assert(offsetof(GPUMaterialDataV3, reserved0) == 96, "GPUMaterialDataV3::reserved0 offset mismatch");
static_assert(offsetof(GPUMaterialDataV3, reserved1) == 112, "GPUMaterialDataV3::reserved1 offset mismatch");

/**
 * @brief Structure for GPU entities (Physics & Sorting).
 * STRICTLY 64 BYTES (16 * 4) to match physics.compute.
 * Includes prevPosition for render interpolation to smooth movement.
 */
struct GPUEntity {
  Vector2 position = {0.0f, 0.0f}; // 8  - Current physics position
  Vector2 prevPosition = {
      0.0f, 0.0f}; // 8  - Previous frame position (for interpolation)
  Vector2 velocity = {0.0f, 0.0f}; // 8  - Current velocity
  float radius = 0.0f;             // 4  - Collision/render radius
  int32_t type = 0;                // 4  - Entity type (0=player, 1=enemy, etc.)
  uint32_t flags = 0;              // 4  - Behavior flags
  uint32_t frameId = 0;            // 4  - Frame ID for stale data detection
  float padding[6] = {0.0f};       // 24 - Padding to 64 bytes

  GPUEntity() = default;
};

// Flags for GPUEntity
constexpr uint32_t GPU_ENTITY_FLAG_KINEMATIC =
    1 << 0; // Entity moved by CPU/Logic, GPU skips integration
constexpr uint32_t GPU_ENTITY_FLAG_NO_RENDER =
    1 << 1; // Entity not rendered by MDI (e.g. has Sprite)
constexpr uint32_t GPU_ENTITY_FLAG_CHASING =
    1 << 2; // Entity follows flow field steering in GPU physics
constexpr uint32_t GPU_ENTITY_FLAG_NO_ROTATION =
    1 << 3; // Entity maintains fixed rotation (ignores velocity alignment)

// Ensure Stride is exactly 64 bytes for SSBO alignment
static_assert(std::is_standard_layout_v<GPUEntity>,
              "GPUEntity must be standard layout");
static_assert(
    sizeof(GPUEntity) == 64,
    "GPUEntity struct must be exactly 64 bytes for physics SSBO compatibility");
static_assert(offsetof(GPUEntity, position) == 0, "GPUEntity::position offset mismatch");
static_assert(offsetof(GPUEntity, prevPosition) == 8, "GPUEntity::prevPosition offset mismatch");
static_assert(offsetof(GPUEntity, velocity) == 16, "GPUEntity::velocity offset mismatch");
static_assert(offsetof(GPUEntity, radius) == 24, "GPUEntity::radius offset mismatch");
static_assert(offsetof(GPUEntity, type) == 28, "GPUEntity::type offset mismatch");
static_assert(offsetof(GPUEntity, flags) == 32, "GPUEntity::flags offset mismatch");
static_assert(offsetof(GPUEntity, frameId) == 36, "GPUEntity::frameId offset mismatch");
static_assert(offsetof(GPUEntity, padding) == 40, "GPUEntity::padding offset mismatch");

namespace GPUFlags {
  constexpr uint32_t AI_STATE_SHIFT = 8;
  constexpr uint32_t AI_STATE_MASK = 0xFF << AI_STATE_SHIFT;
  constexpr uint32_t MATERIAL_ID_SHIFT = 16;
  constexpr uint32_t MATERIAL_ID_MASK = 0xFFFFu << MATERIAL_ID_SHIFT;
  
  inline constexpr uint32_t PackAIState(uint8_t state) {
    return static_cast<uint32_t>(state) << AI_STATE_SHIFT;
  }
  inline constexpr uint8_t UnpackAIState(uint32_t flags) {
    return static_cast<uint8_t>((flags & AI_STATE_MASK) >> AI_STATE_SHIFT);
  }

  inline constexpr void PackMaterialId(uint32_t &flags, int materialId) {
    uint32_t clamped = 0;
    if (materialId > 0) {
      clamped = static_cast<uint32_t>(materialId > 0xFFFF ? 0xFFFF : materialId);
    }
    flags = (flags & ~MATERIAL_ID_MASK) | (clamped << MATERIAL_ID_SHIFT);
  }

  inline constexpr int UnpackMaterialId(uint32_t flags) {
    return static_cast<int>((flags & MATERIAL_ID_MASK) >> MATERIAL_ID_SHIFT);
  }
}

/**
 * @brief Structure for 32-byte compact GPU entity instance (Entity-MDI pipeline).
 * STRICTLY 32 BYTES (16 * 2) std430 alignment.
 * Bandwidth optimization (75% bandwidth reduction from legacy 128B).
 */
struct alignas(16) GPUPackedEntityInstance {
  Vector2 position = {0.0f, 0.0f};     // 8B, float32 full precision (offset 0)
  Vector2 prevPosition = {0.0f, 0.0f}; // 8B, float32 full precision (offset 8)
  uint32_t words[4] = {0, 0, 0, 0};    // 16B, packed visual & transform data (offset 16)
  // words[0]: rotSin (SNorm16, low 16) | rotCos (SNorm16, high 16)
  // words[1]: radiusHalf (IEEE-754 binary16 / half-float, low 16) | textureId (uint16, high 16)
  // words[2]: materialId (uint16, low 16) | glow (UNORM8, bits 16..23) | statusMask (low 8, bits 24..31)
  // words[3]: flags (low 16 bits, behavior/render) | reserved (high 16 bits)

  GPUPackedEntityInstance() = default;
};

static_assert(std::is_standard_layout_v<GPUPackedEntityInstance>,
              "GPUPackedEntityInstance must be standard layout");
static_assert(sizeof(GPUPackedEntityInstance) == 32,
              "GPUPackedEntityInstance struct must be exactly 32 bytes");
static_assert(alignof(GPUPackedEntityInstance) == 16,
              "GPUPackedEntityInstance alignment must be 16 bytes");
static_assert(offsetof(GPUPackedEntityInstance, position) == 0,
              "GPUPackedEntityInstance::position offset mismatch");
static_assert(offsetof(GPUPackedEntityInstance, prevPosition) == 8,
              "GPUPackedEntityInstance::prevPosition offset mismatch");
static_assert(offsetof(GPUPackedEntityInstance, words) == 16,
              "GPUPackedEntityInstance::words offset mismatch");

namespace GPUPackedInstanceUtils {
  inline constexpr int16_t FloatToSNorm16(float v) {
    if (v > 1.0f) v = 1.0f;
    if (v < -1.0f) v = -1.0f;
    return static_cast<int16_t>(v >= 0.0f ? (v * 32767.0f + 0.5f) : (v * 32768.0f - 0.5f));
  }

  inline constexpr float SNorm16ToFloat(int16_t v) {
    if (v <= -32768) return -1.0f;
    return static_cast<float>(v) / 32767.0f;
  }

  inline uint16_t FloatToHalf(float f) {
    // Fail-closed: mirror instance_pack.compute radius clamp semantics exactly
    // (H8). NaN/inf/negative flush to +0; values above the half-float max are
    // clamped to 65504.0 — never emitted as an infinity half.
    if (std::isnan(f) || std::isinf(f) || f < 0.0f) return 0;
    if (f > 65504.0f) f = 65504.0f;
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(float));
    uint32_t sign = (x >> 31) & 0x1;
    int32_t exp = static_cast<int32_t>((x >> 23) & 0xFF) - 127 + 15;
    uint32_t mant = (x >> 13) & 0x3FF;
    if (exp <= 0) return static_cast<uint16_t>(sign << 15);
    if (exp >= 31) return static_cast<uint16_t>((sign << 15) | 0x7C00);
    return static_cast<uint16_t>((sign << 15) | (static_cast<uint32_t>(exp) << 10) | mant);
  }

  inline float HalfToFloat(uint16_t h) {
    uint32_t sign = (h >> 15) & 0x1;
    uint32_t exp = (h >> 10) & 0x1F;
    uint32_t mant = h & 0x3FF;
    if (exp == 0) {
      if (mant == 0) {
        return sign ? -0.0f : 0.0f;
      }
      return (sign ? -1.0f : 1.0f) * (static_cast<float>(mant) / 1024.0f) * (1.0f / 16384.0f);
    }
    if (exp == 31) {
      return mant ? 0.0f : (sign ? -65504.0f : 65504.0f);
    }
    int32_t exp32 = static_cast<int32_t>(exp) - 15 + 127;
    uint32_t x = (sign << 31) | (static_cast<uint32_t>(exp32) << 23) | (mant << 13);
    float f = 0.0f;
    std::memcpy(&f, &x, sizeof(float));
    return f;
  }
}

/**
 * @brief Structure for GPU Visual Stats (Attribute Sync).
 * STRICTLY 64 BYTES (16 * 4) for alignment.
 * Used for dynamic visual effects based on character stats (glow, speed, etc).
 */
struct GPUVisualStats {
  float weaponDamage = 0.0f;             // 4
  float attackSpeed = 1.0f;              // 4
  float critChance = 0.0f;               // 4
  float critDamage = 0.0f;               // 4
  float defenseRating = 0.0f;            // 4 (Armor/Evasion mix)
  float statusStrength = 0.0f;           // 4 (Elemental intensity)
  float glowIntensity = 0.0f;            // 4
  uint32_t glowColorPacked = 0xFFFFFFFF; // 4
  
  uint32_t activeStatusMask = 0;         // 4 bytes - Bitmask of active status effects
  float statusTimer = 0.0f;              // 4 bytes - Animation phase [0, 1]
  float padding[6] = {0.0f};             // 24 bytes padding to reach 64

  GPUVisualStats() = default;
};

// Ensure Stride is exactly 64 bytes
static_assert(std::is_standard_layout_v<GPUVisualStats>,
              "GPUVisualStats must be standard layout");
static_assert(
    sizeof(GPUVisualStats) == 64,
    "GPUVisualStats struct must be exactly 64 bytes for SSBO alignment");
static_assert(offsetof(GPUVisualStats, weaponDamage) == 0, "GPUVisualStats::weaponDamage offset mismatch");
static_assert(offsetof(GPUVisualStats, attackSpeed) == 4, "GPUVisualStats::attackSpeed offset mismatch");
static_assert(offsetof(GPUVisualStats, critChance) == 8, "GPUVisualStats::critChance offset mismatch");
static_assert(offsetof(GPUVisualStats, critDamage) == 12, "GPUVisualStats::critDamage offset mismatch");
static_assert(offsetof(GPUVisualStats, defenseRating) == 16, "GPUVisualStats::defenseRating offset mismatch");
static_assert(offsetof(GPUVisualStats, statusStrength) == 20, "GPUVisualStats::statusStrength offset mismatch");
static_assert(offsetof(GPUVisualStats, glowIntensity) == 24, "GPUVisualStats::glowIntensity offset mismatch");
static_assert(offsetof(GPUVisualStats, glowColorPacked) == 28, "GPUVisualStats::glowColorPacked offset mismatch");
static_assert(offsetof(GPUVisualStats, activeStatusMask) == 32, "GPUVisualStats::activeStatusMask offset mismatch");
static_assert(offsetof(GPUVisualStats, statusTimer) == 36, "GPUVisualStats::statusTimer offset mismatch");
static_assert(offsetof(GPUVisualStats, padding) == 40, "GPUVisualStats::padding offset mismatch");

} // namespace NoMoreDay::components
