#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/WhirlwindAura.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/physics/SpatialGrid.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

constexpr float kWhirlwindMinAttackSpeed = 0.1f;

void SkillSystem::UpdateWhirlwindAuras(entt::registry &registry,
                                       systems::SpatialHashGrid &grid,
                                       float dt) {
  // 状态存在但缺少运行时组件时，按状态参数补挂（数据驱动）。
  for (auto entity : registry.view<SkillStatusComponent>()) {
    const auto &statuses = registry.get<SkillStatusComponent>(entity);
    if (!HasActiveStatusFlag(statuses, StatusFlags::Whirlwind) ||
        registry.all_of<WhirlwindAuraComponent>(entity)) {
      continue;
    }
    auto &aura = registry.emplace<WhirlwindAuraComponent>(entity);
    aura.radius = GetActiveStatusParam(statuses, StatusFlags::Whirlwind,
                                       "radius", aura.radius);
    aura.damage_pct = GetActiveStatusParam(statuses, StatusFlags::Whirlwind,
                                           "damage_pct", aura.damage_pct);
    aura.interval_mult = GetActiveStatusParam(
        statuses, StatusFlags::Whirlwind, "interval_mult", aura.interval_mult);
  }

  for (auto entity : registry.view<WhirlwindAuraComponent>()) {
    auto &aura = registry.get<WhirlwindAuraComponent>(entity);
    const auto *statuses = registry.try_get<SkillStatusComponent>(entity);
    if (statuses == nullptr ||
        !HasActiveStatusFlag(*statuses, StatusFlags::Whirlwind)) {
      registry.remove<WhirlwindAuraComponent>(entity);
      continue;
    }
    const auto *velocity = registry.try_get<Velocity>(entity);
    const bool moving =
        velocity != nullptr &&
        (velocity->vx * velocity->vx + velocity->vy * velocity->vy) > 1.0f;
    if (!HasSwordWeaponEquipped(registry, entity) || !moving) {
      // 静止或非剑类武器：周期不累积，也不斩击。
      aura.timer = 0.0f;
      continue;
    }
    const auto *stats = registry.try_get<CombatStats>(entity);
    const auto *pos = registry.try_get<Position>(entity);
    if (stats == nullptr || pos == nullptr) {
      continue;
    }
    const float attackSpeed =
        std::max(kWhirlwindMinAttackSpeed, stats->attack_speed) *
        std::max(kWhirlwindMinAttackSpeed, aura.interval_mult);
    aura.attack_interval = 1.0f / attackSpeed;
    aura.timer += dt;
    if (aura.timer < aura.attack_interval) {
      continue;
    }
    aura.timer = 0.0f;
    const float baseDamage =
        0.5f * (stats->min_weapon_damage + stats->max_weapon_damage) *
        aura.damage_pct;
    if (baseDamage <= 0.0f) {
      continue;
    }
    const Position origin = *pos;
    const float radius = std::max(0.0f, aura.radius);
    grid.query(origin, radius, [&](entt::entity neighbor, const Position &) {
      if (!registry.valid(neighbor) || neighbor == entity ||
          !registry.all_of<EnemyTag>(neighbor)) {
        return;
      }
      const auto *targetStats = registry.try_get<CombatStats>(neighbor);
      if (targetStats != nullptr && targetStats->health <= 0.0f) {
        return;
      }
      DamageRequest request;
      request.origin = DamageOrigin::ItemAffixProc;
      request.attacker = entity;
      request.defender = neighbor;
      request.skill_id = 0;
      request.base_pool.Add(Tag::Physical, baseDamage);
      request.additional_tags = Tag::Physical | Tag::Melee;
      (void)ResolveDamage(registry, request, entity);
    });
  }
}

} // namespace NoMoreDay
