#pragma once

#include <nlohmann/json.hpp>

#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"

namespace NoMoreDay {
inline void to_json(nlohmann::json &j, const BladeMasteryComponent &c) {
  j = nlohmann::json{{"profession", static_cast<uint32_t>(c.profession)},
                     {"selected", static_cast<uint32_t>(c.selected)},
                     {"debug_unlock_active", c.debug_unlock_active},
                     {"heavenly_attunement",
                      static_cast<uint32_t>(c.heavenly_attunement)},
                     {"blood_oath_active", c.blood_oath_active}};
}
inline void from_json(const nlohmann::json &j, BladeMasteryComponent &c) {
  c.profession = static_cast<ProfessionID>(j.value("profession", 0u));
  c.selected =
      static_cast<BladeMasteryId>(j.value("selected", static_cast<uint32_t>(BladeMasteryId::None)));
  c.debug_unlock_active = j.value("debug_unlock_active", false);
  c.heavenly_attunement = static_cast<BladeAttunement>(
      j.value("heavenly_attunement",
              static_cast<uint32_t>(BladeAttunement::None)));
  c.blood_oath_active = j.value("blood_oath_active", false);
}
inline void to_json(nlohmann::json &j, const BladeResourceComponent &c) {
  j = nlohmann::json{{"kind", static_cast<uint32_t>(c.kind)},
                     {"current", c.current},
                     {"max", c.max},
                     {"time_since_last_gain", c.time_since_last_gain},
                     {"last_crit_bonus_time", c.last_crit_bonus_time},
                     {"crit_bonus_feedback_timer", c.crit_bonus_feedback_timer},
                     {"restart_window_timer", c.restart_window_timer},
                     {"restart_window_ready", c.restart_window_ready},
                     {"grace_period", c.grace_period},
                     {"decay_tick_timer", c.decay_tick_timer},
                     {"decay_interval", c.decay_interval}};
}
inline void from_json(const nlohmann::json &j, BladeResourceComponent &c) {
  c.kind = static_cast<BladeResourceKind>(
      j.value("kind", static_cast<uint32_t>(BladeResourceKind::None)));
  c.current = j.value("current", 0);
  c.max = j.value("max", SkillConstants::DEFAULT_MAX_SWORD_INTENT);
  c.time_since_last_gain = j.value("time_since_last_gain", 0.0f);
  c.last_crit_bonus_time = j.value("last_crit_bonus_time", -999.0f);
  c.crit_bonus_feedback_timer = j.value("crit_bonus_feedback_timer", 0.0f);
  c.restart_window_timer = j.value("restart_window_timer", 0.0f);
  c.restart_window_ready = j.value("restart_window_ready", false);
  c.grace_period =
      j.value("grace_period", SkillConstants::SWORD_INTENT_GRACE_PERIOD);
  c.decay_tick_timer = j.value("decay_tick_timer", 0.0f);
  c.decay_interval =
      j.value("decay_interval", SkillConstants::SWORD_INTENT_DECAY_INTERVAL);
}
inline void to_json(nlohmann::json &j, const BladeSignatureSkillComponent &c) {
  j = nlohmann::json{{"skill_id", c.skill_id}, {"unlocked", c.unlocked}};
}
inline void from_json(const nlohmann::json &j, BladeSignatureSkillComponent &c) {
  c.skill_id = j.value("skill_id", INVALID_SKILL_ID);
  c.unlocked = j.value("unlocked", false);
}
}  // namespace NoMoreDay
