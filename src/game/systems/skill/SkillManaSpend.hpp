#pragma once

#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"

#include <algorithm>

namespace NoMoreDay::systems {

/**
 * @brief 统一法力扣除与 OnManaSpent 发射。
 *
 * 所有引导/施法扣蓝点共用此入口，保证「实际扣除量 > 0 才触发」的口径一致：
 * 免费施法、减耗到 0 或法力已空时不会产生空洞的 OnManaSpent。
 *
 * @param mana 施法者的法力值引用，函数内部直接扣除。
 * @param requested 期望扣除量（已含减耗/增耗修正）。
 * @param trigger_depth 当前触发链深度，供监听方做二次派生门禁。
 * @return 实际扣除的法力值，0 表示未扣除。
 */
inline float SpendManaAndEmit(entt::registry &registry, entt::entity caster,
                              float &mana, float requested, uint32_t skill_id,
                              uint8_t trigger_depth = 0) {
  if (requested <= 0.0f) {
    return 0.0f;
  }
  const float actual = std::min(std::max(mana, 0.0f), requested);
  if (actual <= 0.0f) {
    return 0.0f;
  }
  mana -= actual;

  CombatEvent evt =
      CombatEventFactory::CreateOnManaSpent(caster, skill_id, actual);
  evt.trigger_depth = trigger_depth;
  CombatEventDispatcher::Dispatch(registry, evt);
  return actual;
}

} // namespace NoMoreDay::systems
