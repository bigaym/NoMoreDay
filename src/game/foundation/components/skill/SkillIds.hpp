#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace NoMoreDay {

inline constexpr uint32_t INVALID_SKILL_ID = 0xFFFFFFFFu;

// 通用辅助主动技能（可由装备授予）的合法 ID 区间。
inline constexpr uint32_t AUX_ACTIVE_SKILL_MIN_ID = 1000;

inline constexpr uint32_t AUX_ACTIVE_SKILL_MAX_ID = 1999;

[[nodiscard]] constexpr bool IsAuxActiveSkillId(uint32_t skill_id) {
  return skill_id >= AUX_ACTIVE_SKILL_MIN_ID &&
         skill_id <= AUX_ACTIVE_SKILL_MAX_ID;
}

/**
 * @brief Global skill system constants
 */
namespace SkillConstants {
static constexpr int DEFAULT_MAX_TALENT_POINTS = 20;
static constexpr int MAX_SKILL_SLOTS = 5;

// Sword Intent defaults
static constexpr int DEFAULT_MAX_SWORD_INTENT = 10;
static constexpr float SWORD_INTENT_GRACE_PERIOD = 5.0f;
static constexpr float SWORD_INTENT_DECAY_INTERVAL = 0.5f;

// Summon defaults
static constexpr float DEFAULT_SUMMON_LIFETIME = 10.0f;
} // namespace SkillConstants

/**
 * @brief Behavior injection identifiers for C++ logic hooks.
 *
 * TalentNode::behavior_id remains a std::string for JSON (de)serialization
 * compatibility; convert at the application boundary via
 * SkillBehaviorIdFromString/SkillBehaviorIdToString.
 */
enum class SkillBehaviorId : uint8_t {
  None = 0, // empty string == no behavior
  ShadowCaster,
  Count,
};

inline constexpr std::array<std::string_view,
                            static_cast<std::size_t>(SkillBehaviorId::Count)>
    kSkillBehaviorIdNames = {
        "",              // None
        "shadow_caster", // ShadowCaster
};

[[nodiscard]] constexpr std::string_view SkillBehaviorIdToString(
    SkillBehaviorId id) noexcept {
  const auto idx = static_cast<std::size_t>(id);
  return idx < kSkillBehaviorIdNames.size() ? kSkillBehaviorIdNames[idx]
                                            : std::string_view{};
}

[[nodiscard]] constexpr std::optional<SkillBehaviorId>
SkillBehaviorIdFromString(std::string_view name) noexcept {
  for (std::size_t i = 0; i < kSkillBehaviorIdNames.size(); ++i) {
    if (kSkillBehaviorIdNames[i] == name) {
      return static_cast<SkillBehaviorId>(i);
    }
  }
  return std::nullopt;
}

// 技能执行模式：硬编码行为与数据驱动行为的分流标记。
enum class SkillExecutionMode : uint8_t {
  HardcodedBehavior = 0,
  DataDriven = 1,
};

// 数据驱动交付形态，按设计文档固定顺序排列，Nova 为安全默认值。
enum class DataDrivenDeliveryKind : uint8_t {
  Nova = 0,
  Projectile = 1,
  Boomerang = 2,
  Chain = 3,
  Skyfall = 4,
  GroundField = 5,
  Orbit = 6,
  Beam = 7,
  SelfStatus = 8,
  Restore = 9,
};

} // namespace NoMoreDay
