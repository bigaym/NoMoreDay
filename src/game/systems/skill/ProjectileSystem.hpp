#pragma once
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/world/WorldConstants.hpp"
#include "engine/render/SIMDSpatialGrid.hpp"
#include <entt/entt.hpp>
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/Common.hpp"
#include <taskflow/taskflow.hpp>


class MapSystem;

namespace NoMoreDay {

class ProjectileSystem {
public:
  enum class DeathReason { Expired, Collision };

  // map 为空时尝试从 SharedContext 解析已初始化关卡地图；无地图上下文时保持旧逻辑。
  static void Update(entt::registry &registry, systems::SpatialHashGrid &grid,
                     float dt, tf::Executor *executor = nullptr,
                     const ::MapSystem *map = nullptr);

  // Lifecycle Callbacks (Phase 2)
  static void OnProjectileDeath(entt::registry &registry, entt::entity entity,
                                const struct Projectile &proj,
                                DeathReason reason);

  // Behavior Implementations
  static void SpawnSplitProjectiles(entt::registry &registry,
                                    entt::entity parent_ent,
                                    const struct Projectile &parent);
  static void SpawnExplosionProjectiles(entt::registry &registry,
                                        entt::entity parent_ent,
                                        const struct Projectile &parent);
  static void ConvertToHoveringHazard(entt::registry &registry,
                                      entt::entity proj_ent,
                                      const struct Projectile &proj);

private:
  static inline systems::SIMDSpatialGrid s_enemyGrid{Constants::World::GRID_COLS,
                                                     Constants::World::GRID_ROWS,
                                                     Constants::World::GRID_CELL_SIZE};
};

} // namespace NoMoreDay
