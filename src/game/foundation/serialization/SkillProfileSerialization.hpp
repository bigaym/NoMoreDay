#pragma once

#include <nlohmann/json.hpp>

#include "game/foundation/components/skill/SkillProfileDefs.hpp"

namespace NoMoreDay {
inline void to_json(nlohmann::json &j, const SpecializedSkill &s) {
  j = nlohmann::json{{"skill_id", s.skill_id},
                     {"bonus_levels", s.bonus_levels},
                     {"allocated_points", s.allocated_points}};
}
inline void from_json(const nlohmann::json &j, SpecializedSkill &s) {
  j.at("skill_id").get_to(s.skill_id);
  if (j.contains("bonus_levels"))
    j.at("bonus_levels").get_to(s.bonus_levels);
  if (j.contains("allocated_points")) {
    j.at("allocated_points").get_to(s.allocated_points);
    // 规范不变量：0/负点数条目等价于未分配，加载期剔除。这保证
    // skills::ReadPoints(spec,node) > 0 与实际存在性判定等价，避免旧存档中
    // 的 0 值条目被错误回退判定为节点点亮（见 SkillPointAccess.hpp）。
    for (auto it = s.allocated_points.begin(); it != s.allocated_points.end();) {
      if (it->second <= 0) {
        it = s.allocated_points.erase(it);
      } else {
        ++it;
      }
    }
  }
}
inline void to_json(nlohmann::json &j, const SkillSlot &s) {
  j = nlohmann::json{{"id", s.id},
                     {"cooldown", s.cooldown},
                     {"current_charges", s.current_charges}};
}
inline void from_json(const nlohmann::json &j, SkillSlot &s) {
  j.at("id").get_to(s.id);
  if (j.contains("cooldown"))
    j.at("cooldown").get_to(s.cooldown);
  if (j.contains("current_charges"))
    j.at("current_charges").get_to(s.current_charges);
}
inline void to_json(nlohmann::json &j, const ActiveSkillsComponent &c) {
  j = nlohmann::json{{"slots", c.slots},
                     {"specialized_slots", c.specialized_slots},
                     {"available_talent_points", c.available_talent_points}};
}
inline void from_json(const nlohmann::json &j, ActiveSkillsComponent &c) {
  j.at("slots").get_to(c.slots);
  if (j.contains("specialized_slots"))
    j.at("specialized_slots").get_to(c.specialized_slots);
  if (j.contains("available_talent_points"))
    j.at("available_talent_points").get_to(c.available_talent_points);
}
}  // namespace NoMoreDay
