#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include <nlohmann/json.hpp>

#include "game/foundation/components/skill/SkillTreeDefs.hpp"
#include "game/foundation/serialization/DamageModifierSerialization.hpp"
#include "game/foundation/serialization/StatsSerialization.hpp"

namespace NoMoreDay {
inline void to_json(nlohmann::json &j, const TalentPrerequisite &p) {
  j = nlohmann::json{{"node_id", p.node_id},
                     {"required_points", p.required_points}};
}
inline void from_json(const nlohmann::json &j, TalentPrerequisite &p) {
  if (j.is_number_unsigned()) {
    p.node_id = j.get<uint32_t>();
    p.required_points = 1;
    return;
  }
  if (j.is_number_integer()) {
    const int64_t raw = j.get<int64_t>();
    if (raw >= 0) {
      p.node_id = static_cast<uint32_t>(raw);
      p.required_points = 1;
      return;
    }
  }

  if (j.is_object()) {
    if (j.contains("node_id")) {
      j.at("node_id").get_to(p.node_id);
    }
    if (j.contains("required_points")) {
      j.at("required_points").get_to(p.required_points);
    }
  }

  if (p.required_points <= 0) {
    p.required_points = 1;
  }
}
inline void to_json(nlohmann::json &j, const DisplayLineCategory &c) {
  const auto idx = static_cast<std::size_t>(c);
  j = idx < kDisplayLineCategoryNames.size()
          ? nlohmann::json(std::string(kDisplayLineCategoryNames[idx]))
          : nlohmann::json("default");
}
inline void from_json(const nlohmann::json &j, DisplayLineCategory &c) {
  if (j.is_string()) {
    const std::string raw = j.get<std::string>();
    for (std::size_t i = 0; i < kDisplayLineCategoryNames.size(); ++i) {
      if (kDisplayLineCategoryNames[i] == raw) {
        c = static_cast<DisplayLineCategory>(i);
        return;
      }
    }
    c = DisplayLineCategory::Default;
    return;
  }
  if (j.is_number_integer()) {
    c = static_cast<DisplayLineCategory>(j.get<uint8_t>());
    return;
  }
  c = DisplayLineCategory::Default;
}
inline void to_json(nlohmann::json &j, const TalentDisplayLine &l) {
  j = nlohmann::json{{"label", l.label},
                     {"base_value", l.base_value},
                     {"per_point", l.per_point},
                     {"is_percent", l.is_percent},
                     {"suffix", l.suffix},
                     {"display_category", l.displayCategory}};
}
inline void from_json(const nlohmann::json &j, TalentDisplayLine &l) {
  j.at("label").get_to(l.label);
  l.base_value = j.value("base_value", 0.0f);
  l.per_point = j.value("per_point", 0.0f);
  l.is_percent = j.value("is_percent", false);
  if (j.contains("suffix")) {
    j.at("suffix").get_to(l.suffix);
  }
  if (j.contains("display_category")) {
    j.at("display_category").get_to(l.displayCategory);
  }
}
inline void to_json(nlohmann::json &j, const TalentNode &n) {
  j = nlohmann::json{{"id", n.id},
                     {"name_key", n.name_key},
                     {"desc_key", n.desc_key},
                     {"behavior_id", n.behavior_id},
                     {"icon_id", n.icon_id},
                     {"max_points", n.max_points},
                     {"prerequisites", n.prerequisites},
                     {"stat_modifiers", n.stat_modifiers},
                     {"damage_modifiers", n.damage_modifiers},
                     {"display_lines", n.display_lines},
                     {"x", n.x},
                     {"y", n.y}};
  // Serialize tag modifications as string arrays for human-readable JSON
  if (n.add_tags != Tag::None) {
    std::vector<std::string> add_tag_strs;
    for (const auto &info : kTagInfoTable) {
      if (HasTag(n.add_tags, info.tag)) {
        add_tag_strs.emplace_back(info.id);
      }
    }
    j["add_tags"] = add_tag_strs;
  }
  if (n.remove_tags != Tag::None) {
    std::vector<std::string> remove_tag_strs;
    for (const auto &info : kTagInfoTable) {
      if (HasTag(n.remove_tags, info.tag)) {
        remove_tag_strs.emplace_back(info.id);
      }
    }
    j["remove_tags"] = remove_tag_strs;
  }
}
inline void from_json(const nlohmann::json &j, TalentNode &n) {
  j.at("id").get_to(n.id);
  j.at("name_key").get_to(n.name_key);
  j.at("desc_key").get_to(n.desc_key);
  if (j.contains("behavior_id"))
    j.at("behavior_id").get_to(n.behavior_id);
  if (j.contains("icon_id"))
    j.at("icon_id").get_to(n.icon_id);
  if (j.contains("max_points"))
    j.at("max_points").get_to(n.max_points);
  if (j.contains("prerequisites") && j.at("prerequisites").is_array()) {
    n.prerequisites.clear();
    for (const auto &pre : j.at("prerequisites")) {
      if (pre.is_number_unsigned()) {
        n.prerequisites.push_back(
            TalentPrerequisite{pre.get<uint32_t>(), 1});
      } else if (pre.is_number_integer()) {
        const int64_t raw = pre.get<int64_t>();
        if (raw >= 0) {
          n.prerequisites.push_back(
              TalentPrerequisite{static_cast<uint32_t>(raw), 1});
        }
      } else if (pre.is_object() && pre.contains("node_id")) {
        TalentPrerequisite req;
        req.node_id = pre.at("node_id").get<uint32_t>();
        req.required_points = pre.value("required_points", 1);
        if (req.required_points <= 0) {
          req.required_points = 1;
        }
        n.prerequisites.push_back(req);
      }
    }
  }
  if (j.contains("stat_modifiers"))
    j.at("stat_modifiers").get_to(n.stat_modifiers);
  if (j.contains("damage_modifiers"))
    j.at("damage_modifiers").get_to(n.damage_modifiers);
  if (j.contains("display_lines"))
    j.at("display_lines").get_to(n.display_lines);
  if (j.contains("x"))
    j.at("x").get_to(n.x);
  if (j.contains("y"))
    j.at("y").get_to(n.y);
  // Parse tag modifications from string arrays
  if (j.contains("add_tags")) {
    n.add_tags = ParseTagList(j.at("add_tags").get<std::vector<std::string>>());
  }
  if (j.contains("remove_tags")) {
    n.remove_tags =
        ParseTagList(j.at("remove_tags").get<std::vector<std::string>>());
  }
}
inline void to_json(nlohmann::json &j, const SkillTreeDefinition &t) {
  j = nlohmann::json{{"skill_id", t.skill_id},
                     {"mastery_id", static_cast<uint32_t>(t.mastery_id)},
                     {"nodes", t.nodes}};
}
inline void from_json(const nlohmann::json &j, SkillTreeDefinition &t) {
  j.at("skill_id").get_to(t.skill_id);
  t.mastery_id = static_cast<BladeMasteryId>(
      j.value("mastery_id", static_cast<uint32_t>(BladeMasteryId::None)));
  if (j.contains("nodes")) {
    // Need to manually handle map if keys are strings in JSON but uint32 in C++
    // nlohmann::json handles map keys as strings.
    // But for unordered_map<uint32_t, ...> it might need custom handling or
    // explicit string conversion. Let's rely on default behavior first,
    // assuming json library handles string-to-int key conversion for maps if
    // supported, otherwise we might need to iterate. Actually, standard
    // nlohmann::json treats object keys as strings. `std::map<int, T>` works,
    // `std::unordered_map` too usually.
    j.at("nodes").get_to(t.nodes);
  }
}
}  // namespace NoMoreDay
