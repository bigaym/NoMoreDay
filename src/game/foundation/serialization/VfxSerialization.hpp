#pragma once

#include <nlohmann/json.hpp>

#include "game/foundation/components/vfx/HoloBladeComponent.hpp"
#include "game/foundation/components/vfx/MotionTrailComponent.hpp"
#include "game/foundation/components/vfx/SwordIntentVisualComponent.hpp"

namespace NoMoreDay::components {

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(HoloBlade, holoColor, rimStrength,
                                   noiseSpeed, scale, isVisible)
inline void to_json(nlohmann::json &j, const MotionTrail &t) {
  j = nlohmann::json{{"maxWidth", t.maxWidth},
                     {"lifetime", t.lifetime},
                     {"minDistance", t.minDistance}};
}
inline void from_json(const nlohmann::json &j, MotionTrail &t) {
  j.at("maxWidth").get_to(t.maxWidth);
  j.at("lifetime").get_to(t.lifetime);
  j.at("minDistance").get_to(t.minDistance);
}
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(SwordIntentVisual, currentLevel, thresholdTier,
                                   intensity, pulseSpeed, critFeedbackPulse,
                                   showAura)
}
