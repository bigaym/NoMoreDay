#pragma once

#include <nlohmann/json.hpp>

#include "game/foundation/components/MapComponent.hpp"
#include "game/foundation/components/MapFragmentComponent.hpp"

inline void to_json(nlohmann::json &j, const EntranceId &id) {
  j = ToString(id);
}

inline void from_json(const nlohmann::json &j, EntranceId &id) {
  id = FromString(j.get<std::string>());
}

NLOHMANN_JSON_SERIALIZE_ENUM(PortalType, {
    {PortalType::Dungeon, "Dungeon"},
    {PortalType::Town, "Town"},
    {PortalType::Boss, "Boss"},
    {PortalType::Return, "Return"},
    {PortalType::NextLevel, "NextLevel"},
    {PortalType::DimensionalGate, "DimensionalGate"}
})

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PortalComponent, 
    type, targetBiome, targetLevel, targetEntranceId, isOneWay, isActive,
    originBiome, originLevel, originX, originY,
    radius)

namespace NoMoreDay {

inline void to_json(nlohmann::json &j, const FragmentType &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, FragmentType &e) {
  e = static_cast<FragmentType>(j.get<uint8_t>());
}
inline void to_json(nlohmann::json &j, const FragmentElement &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, FragmentElement &e) {
  e = static_cast<FragmentElement>(j.get<uint8_t>());
}
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(MapFragmentComponent, type, element,
                                   biomeOverride, enemyDensityMod, dropRateMod,
                                   monsterLevelMod, hasBoss, hasMerchant,
                                   hasTreasure, iconId, rarity, remainingLayers)
}
