#pragma once

#include <nlohmann/json.hpp>

#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Position, x, y)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PrevPosition, x, y) 

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Rotation, angle)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Velocity, vx, vy)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(HealthComponent, current, max)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(HealthEdgeStateComponent, low_health_active,
                                   full_health_active)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(MovementAccumulator, distance, threshold)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(VisionComponent, radius)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(WeaponComponent, damage, range, cooldown,
                                   knockback, cooldownTimer)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(GoldComponent, amount)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Radius, value)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ColliderComponent, width, height, layer,
                                   mask)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(TextureIDComponent, id)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(IDComponent, uuid)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(DelayedDestroyComponent, timer)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(BarrierComponent, last_damage_time)

