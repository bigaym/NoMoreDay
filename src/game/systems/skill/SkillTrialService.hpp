#pragma once

#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/SkillTrialComponent.hpp"
#include <entt/entt.hpp>

namespace NoMoreDay {

// 训练场试用：在不写持久解锁、不触发存档的前提下，临时授予全部学习卷轴技能。
// 试用范围当前以训练木桩为中心（默认半径 250px）。
class SkillTrialService {
public:
  static constexpr float kDefaultRadius = 250.0f;

  // 显式指定玩家与木桩，返回是否成功进入（或已处于）试用。
  static bool StartTrial(entt::registry &registry, entt::entity player,
                         entt::entity dummy,
                         float radius = kDefaultRadius);

  // E 交互木桩时调用：找到试用半径内最近的玩家并开启试用。
  static bool StartTrialForDummy(entt::registry &registry, entt::entity dummy);

  // 还原进入试用前的解锁快照并移除试用组件。
  static void ExitTrial(entt::registry &registry, entt::entity player);

  // 切图/回城等批量还原入口。
  static void ExitAll(entt::registry &registry);

  // 每帧检查：离开半径、死亡、木桩失效时自动还原。
  static void Update(entt::registry &registry);

  [[nodiscard]] static bool IsTrialActive(const entt::registry &registry,
                                          entt::entity player);

  [[nodiscard]] static const SkillTrialComponent *
  GetTrial(const entt::registry &registry, entt::entity player);

  [[nodiscard]] static bool IsInsideTrialZone(const ::Position &position,
                                              const SkillTrialComponent &trial);
};

} // namespace NoMoreDay
