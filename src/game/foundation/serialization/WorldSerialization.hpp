#pragma once

#include <nlohmann/json.hpp>

#include "game/foundation/components/WorldState.hpp"

namespace nlohmann {
template <>
struct adl_serializer<::Vector2> {
    static void to_json(json& j, const ::Vector2& p) {
        j = json{{"x", p.x}, {"y", p.y}};
    }

    static void from_json(const json& j, ::Vector2& p) {
        j.at("x").get_to(p.x);
        j.at("y").get_to(p.y);
    }
};
} // namespace nlohmann

namespace NoMoreDay {

inline void to_json(nlohmann::json& j, const BiomeID& p) {
    j = static_cast<uint8_t>(p);
}
inline void from_json(const nlohmann::json& j, BiomeID& p) {
    p = static_cast<BiomeID>(j.get<uint8_t>());
}
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ResonanceResult, 
    totalEnemyDensity, totalDropRate, totalLevelMod, resonanceChainCount,
    dominantElement, primaryBiome, hasBoss, hasMerchant, hasTreasure, isPerfectResonance
)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ActiveDimensionalState, 
    isActive, seed, biome, depthLevel, selectedBaseLevel, 
    resonance, 
    explicitAffixes, aggregatedAffixes,
    difficultyScore, calculatedRarity, calculatedQuantity,
    maxDepth, currentDepth,
    killCounter, isBossKilled, isCompleted, lastExitPosition,
    gridSnapshots
)
}
