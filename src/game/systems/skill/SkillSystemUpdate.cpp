#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

void SkillSystem::Update(entt::registry &registry,
                         systems::SpatialHashGrid &grid, float dt,
                         tf::Executor *executor) {
  (void)executor;
  UpdateFormationStatusSystems(registry, grid, dt);
  UpdateDeliveryBehaviorSystems(registry, grid, dt);
}

} // namespace NoMoreDay
