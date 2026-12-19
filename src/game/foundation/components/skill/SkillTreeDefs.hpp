#pragma once
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/data/BladeMasteryData.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace NoMoreDay {

struct TalentPrerequisite {
  uint32_t node_id = 0;
  int required_points = 1;
};

/**
 * @brief Category of a talent tooltip quantitative line.
 *
 * Drives display priority at render time without parsing display text
 * (display labels are data). Serialized as the optional "display_category"
 * key; old data without the key falls back to Default.
 */
enum class DisplayLineCategory : uint8_t {
  Label,
  Damage,
  Duration,
  Frequency,
  Speed,
  Range,
  Cost,
  Cooldown,
  Default
};

inline constexpr std::array<std::string_view,
                            static_cast<std::size_t>(
                                DisplayLineCategory::Default) +
                                1>
    kDisplayLineCategoryNames = {
        "label",     // Label
        "damage",    // Damage
        "duration",  // Duration
        "frequency", // Frequency
        "speed",     // Speed
        "range",     // Range
        "cost",      // Cost
        "cooldown",  // Cooldown
        "default",   // Default
};

/**
 * @brief Metadata for a single quantitative line in a talent tooltip.
 */
struct TalentDisplayLine {
  std::string label;
  float base_value = 0.0f;
  float per_point = 0.0f;
  bool is_percent = false;
  std::string suffix;
  DisplayLineCategory displayCategory = DisplayLineCategory::Default;
};

/**
 * @brief Represents a node in a skill's specialization talent tree.
 */
struct TalentNode {
  uint32_t id = 0;
  std::string name_key;
  std::string desc_key;
  std::string behavior_id; // ID for C++ logic injection (e.g., "shadow_caster")
  uint32_t icon_id = 0;    // Added for UI Polish
  int max_points = 1;

  std::vector<TalentPrerequisite> prerequisites;
  std::vector<StatModifier> stat_modifiers;
  std::vector<DamageModifier> damage_modifiers;
  std::vector<TalentDisplayLine> display_lines;

  // Tag modification (e.g., add "spell" tag to a melee skill)
  Tag add_tags =
      Tag::None; // Tags to add to skill when this talent is allocated
  Tag remove_tags =
      Tag::None; // Tags to remove from skill when this talent is allocated

  // UI Layout
  float x = 0.0f;
  float y = 0.0f;
};

/**
 * @brief Definition of a full talent tree for a specific skill.
 */
struct SkillTreeDefinition {
  uint32_t skill_id = 0;
  BladeMasteryId mastery_id = BladeMasteryId::None;
  std::unordered_map<uint32_t, TalentNode> nodes;
};

} // namespace NoMoreDay
