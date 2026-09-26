#include "game/systems/skill/OrbitingSentinelDeliverySystem.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/Common.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/Stats.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "raymath.h"
#include <cmath>

namespace NoMoreDay {

void OrbitingSentinelDeliverySystem::Update(entt::registry &registry,
                                           systems::SpatialHashGrid &grid,
                                           float dt)
{
  auto view = registry.view<OrbitingSentinelComponent>();
  for (auto entity : view) {
    auto &sentinel = view.get<OrbitingSentinelComponent>(entity);

    // 1. 更新公转角速度
    sentinel.current_angle += sentinel.angular_velocity * dt;
    if (sentinel.current_angle >= 360.0f) {
      sentinel.current_angle -= 360.0f;
    } else if (sentinel.current_angle < 0.0f) {
      sentinel.current_angle += 360.0f;
    }

    // 2. 更新位置 (若锚定实体有效且具有 Position)
    if (registry.valid(sentinel.anchor_entity) && registry.all_of<Position>(sentinel.anchor_entity)) {
      const auto &anchorPos = registry.get<Position>(sentinel.anchor_entity);
      const float rad = sentinel.current_angle * DEG2RAD;
      const float targetX = anchorPos.x + cosf(rad) * sentinel.orbit_radius;
      const float targetY = anchorPos.y + sinf(rad) * sentinel.orbit_radius;

      // 仅当实体不是锚定实体自身时，更新其实体位置与切线速度（防止污染施法者自身的 Position/Velocity）
      if (entity != sentinel.anchor_entity) {
        if (auto *pos = registry.try_get<Position>(entity)) {
          pos->x = targetX;
          pos->y = targetY;
        }
        if (auto *vel = registry.try_get<Velocity>(entity)) {
          const float angVelRad = sentinel.angular_velocity * DEG2RAD;
          const float tangentSpeed = angVelRad * sentinel.orbit_radius;
          vel->vx = -sinf(rad) * tangentSpeed;
          vel->vy = cosf(rad) * tangentSpeed;
        }
      }

      const float checkX = (entity != sentinel.anchor_entity) ? targetX : anchorPos.x;
      const float checkY = (entity != sentinel.anchor_entity) ? targetY : anchorPos.y;

      // 3. 离体索敌射击 / 周期攻击 (消费 attack_scan_radius / attack_interval / damage_mult)
      if (sentinel.attack_scan_radius > 0.0f && sentinel.attack_interval > 0.0f) {
        sentinel.attack_timer -= dt;
        if (sentinel.attack_timer <= 0.0f) {
          sentinel.attack_timer = sentinel.attack_interval;
          const float scanRadiusSq = sentinel.attack_scan_radius * sentinel.attack_scan_radius;

          auto applyAttack = [&](entt::entity enemy_ent, float ex, float ey) {
            if (!registry.valid(enemy_ent) || registry.any_of<KilledTag>(enemy_ent)) return;
            if (!registry.any_of<EnemyTag>(enemy_ent)) return;
            if (Vector2DistanceSqr({checkX, checkY}, {ex, ey}) > scanRadiusSq) return;
            if (registry.valid(sentinel.anchor_entity) &&
                registry.all_of<CombatStats>(sentinel.anchor_entity) &&
                registry.all_of<CombatStats>(enemy_ent)) {
              const auto &attStats = registry.get<CombatStats>(sentinel.anchor_entity);
              float baseDmg = std::max(20.0f, (attStats.min_weapon_damage + attStats.max_weapon_damage) * 0.5f) * sentinel.damage_mult;
              DamagePool pool;
              pool.Add(Tag::Physical, baseDmg);
              DamageRequest req;
              req.origin = DamageOrigin::SecondaryProc;
              req.attacker = sentinel.anchor_entity;
              req.defender = enemy_ent;
              req.skill_id = sentinel.skill_id;
              req.base_pool = pool;
              req.additional_tags = Tag::Hit;
              req.source_entity = entity;
              if (const auto *proj = registry.try_get<Projectile>(entity)) {
                if (proj->payload_context.has_value()) {
                  auto ctx = *proj->payload_context;
                  // 清零 payload_context 中的武器点伤，防止 DamagePipeline 为 SecondaryProc 重复追加武器基础点伤
                  ctx.base_damage_min = 0.0f;
                  ctx.base_damage_max = 0.0f;
                  req.payload_context = ctx;
                }
              }
              (void)ResolveDamage(registry, req, sentinel.anchor_entity);
            }
          };

          // 优先通过空间网格查询；网格为空（如轻量级单元测试）时回退全表视图
          if (!grid.empty()) {
            grid.query({checkX, checkY}, sentinel.attack_scan_radius, [&](entt::entity enemy_ent, const Position &epos) {
              applyAttack(enemy_ent, epos.x, epos.y);
            });
          } else {
            auto enemy_view = registry.view<EnemyTag, Position>();
            for (auto enemy_ent : enemy_view) {
              const auto &epos = enemy_view.get<Position>(enemy_ent);
              applyAttack(enemy_ent, epos.x, epos.y);
            }
          }
        }
      }
    }
  }
}

} // namespace NoMoreDay
