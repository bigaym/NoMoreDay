#pragma once

#include "game/systems/physics/SpatialGrid.hpp"
#include <entt/entt.hpp>

namespace NoMoreDay {

class BeamChannelDeliverySystem {
public:
  static void Update(entt::registry &registry, systems::SpatialHashGrid &grid, float dt);
};

} // namespace NoMoreDay
