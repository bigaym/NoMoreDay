#pragma once

#include <nlohmann/json.hpp>

#include "game/foundation/components/Progression.hpp"
#include "game/foundation/serialization/StatsSerialization.hpp"

namespace NoMoreDay {
    inline void to_json(nlohmann::json& j, const AstrolabeComponent& c) {
        j = nlohmann::json{
            {"activated_nodes", c.activated_nodes},
            {"available_points", c.available_points},
            {"profession_affinity", c.professionAffinity},
            {"main_profession", c.mainProfession},
            {"node_points", c.nodePoints}
        };
    }
    inline void from_json(const nlohmann::json& j, AstrolabeComponent& c) {
        j.at("activated_nodes").get_to(c.activated_nodes);
        j.at("available_points").get_to(c.available_points);
        // 兼容旧存档：新字段可能不存在
        if (j.contains("profession_affinity")) {
            j.at("profession_affinity").get_to(c.professionAffinity);
        }
        if (j.contains("main_profession")) {
            j.at("main_profession").get_to(c.mainProfession);
        }
        if (j.contains("node_points")) {
            j.at("node_points").get_to(c.nodePoints);
        }
    }
    inline void to_json(nlohmann::json& j, const SwordHeartComponent& c) { j = nlohmann::json::object(); }
    inline void from_json(const nlohmann::json& j, SwordHeartComponent& c) { }
}
