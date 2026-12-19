#pragma once

#include "game/foundation/components/TransformComponents.hpp"
#include <cstdint>
#include <entt/entt.hpp>
#include <vector>

namespace NoMoreDay {

// 训练场试用状态：玩家在训练木桩试用区内临时可用 1001..1010 卷轴技能。
// 组件存在即表示试用进行中；saved_* 保存进入试用前的解锁组件内容，
// 离开试用区/死亡/切图时按快照还原，持久解锁集合与存档绝不写入试用结果。
struct SkillTrialComponent {
  entt::entity dummy = entt::null;
  ::Position center{};
  float radius = 250.0f;

  std::vector<uint32_t> trial_skill_ids;

  // 进入试用前的 AuxSkillUnlockComponent 快照。
  std::vector<uint32_t> saved_persistent_unlocked;
  std::vector<uint32_t> saved_equipment_granted;
  std::vector<uint32_t> saved_trial_unlocked;
  std::vector<uint32_t> saved_unlocked_skill_ids;
  bool saved_persistent_dirty = false;
};

} // namespace NoMoreDay
