#pragma once
#include <algorithm>
#include <cmath>
#include <entt/entt.hpp>
#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"

namespace NoMoreDay::systems {

// 低血/满血边沿阈值：进入线触发、复位线解除，形成迟滞带避免临界抖动。
inline constexpr float kLowHealthEnterPct = 0.35f;
inline constexpr float kLowHealthExitPct = 0.40f;
inline constexpr float kFullHealthEnterPct = 0.999f;
inline constexpr float kFullHealthExitPct = 0.95f;

// 统一的生命值阈值事件出口：伤害、治疗、击杀回复等真实 HP 变化点都调用这里，
// 迟滞状态存放在 HealthEdgeStateComponent 上，因此重复调用不会重复发射。
inline void EmitHealthEdgeEvents(entt::registry &registry,
                                 const entt::entity entity,
                                 const float current, const float max,
                                 const uint8_t trigger_depth = 0) {
  if (!registry.valid(entity) || !(max > 0.0f) || !std::isfinite(current)) {
    return;
  }
  const float pct = std::clamp(current / max, 0.0f, 1.0f);
  auto &state = registry.get_or_emplace<HealthEdgeStateComponent>(entity);

  if (!state.low_health_active) {
    if (pct <= kLowHealthEnterPct) {
      state.low_health_active = true;
      CombatEvent evt = CombatEventFactory::CreateOnLowHealth(entity, current, max);
      evt.trigger_depth = trigger_depth;
      CombatEventDispatcher::Dispatch(registry, evt);
    }
  } else if (pct >= kLowHealthExitPct) {
    state.low_health_active = false;
  }

  if (!state.full_health_active) {
    if (pct >= kFullHealthEnterPct) {
      state.full_health_active = true;
      CombatEvent evt = CombatEventFactory::CreateOnFullHealth(entity, max);
      evt.trigger_depth = trigger_depth;
      CombatEventDispatcher::Dispatch(registry, evt);
    }
  } else if (pct <= kFullHealthExitPct) {
    state.full_health_active = false;
  }
}

// 从实体当前生命值组件读取并结算，供不持有 HP 快照的调用点使用。
inline void EmitHealthEdgeEvents(entt::registry &registry,
                                 const entt::entity entity) {
  if (const auto *hp = registry.try_get<HealthComponent>(entity);
      hp != nullptr) {
    EmitHealthEdgeEvents(registry, entity, hp->current, hp->max);
    return;
  }
  if (const auto *stats = registry.try_get<CombatStats>(entity);
      stats != nullptr) {
    EmitHealthEdgeEvents(registry, entity, stats->health, stats->max_health);
  }
}

} // namespace NoMoreDay::systems
