#pragma once

#include <nlohmann/json.hpp>

#include "game/foundation/components/PlayerState.hpp"

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PlayerLevel, value)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PlayerStats, killCount, current_map_kills, deathCount, level, current_xp, required_xp, available_attribute_points, available_skill_points, base_strength, base_dexterity, base_intelligence, base_vitality, last_shadow_trigger_time, isRooted, isSilenced)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(DashComponent, cooldownTimer, cooldownDuration, charges, maxCharges, isDashing, dashTimer, dashDuration, dashSpeed, dirX, dirY, uiFlash, uiFlashTimer)

    inline void to_json(nlohmann::json& j, const MovementStanceComponent& c) {
        j = nlohmann::json{{"stance", static_cast<uint8_t>(c.stance)},
                           {"movingTimer", c.movingTimer},
                           {"requiredMoveTime", c.requiredMoveTime},
                           {"stationaryTimer", c.stationaryTimer}};
    }

    inline void from_json(const nlohmann::json& j, MovementStanceComponent& c) {
        if (j.contains("stance")) {
            c.stance = static_cast<MovementStance>(j.at("stance").get<uint8_t>());
        }
        if (j.contains("movingTimer")) {
            j.at("movingTimer").get_to(c.movingTimer);
        }
        if (j.contains("requiredMoveTime")) {
            j.at("requiredMoveTime").get_to(c.requiredMoveTime);
        }
        c.stationaryTimer = j.value("stationaryTimer", 0.0f);
    }

