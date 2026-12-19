#pragma once

#include "game/systems/physics/SpatialGrid.hpp"
#include <entt/entt.hpp>

namespace NoMoreDay {

class ChainBranchDeliverySystem {
public:
  static void Update(entt::registry &registry, systems::SpatialHashGrid &grid,
                     float dt);
};

} // namespace NoMoreDay
