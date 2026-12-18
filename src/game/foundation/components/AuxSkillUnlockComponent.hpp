#pragma once
#include <cstdint>
#include <vector>

namespace NoMoreDay {

// 玩家拓展主动技能（1000..1999）解锁状态。
//
// 解锁有两个来源：一是训练师购买/卷轴使用/读档得到的持久解锁，二是当前装备
// （固有词缀、显性词缀、符文、套装词缀）临时授予。持久部分必须跨穿脱装备与
// 读档保留，临时部分每次按当前装备重算，二者并集才是玩家可用的技能集合。
//
// 三个向量都由 SkillUnlockService 维护为升序去重：
//   - persistent_unlocked：存档唯一写入的集合；
//   - equipment_granted：装备派生状态，绝不写入存档；
//   - trial_unlocked：训练木桩试用区的临时授予，离开/死亡/切图即清空；
//   - unlocked_skill_ids：并集缓存，只读消费方（HasAuxSkill、UI 快照）读它。
struct AuxSkillUnlockComponent {
  std::vector<uint32_t> persistent_unlocked;
  std::vector<uint32_t> equipment_granted;
  std::vector<uint32_t> trial_unlocked;
  std::vector<uint32_t> unlocked_skill_ids;
  // 购买/卷轴解锁后置位；存档写出持久集合后清除，供上层判断是否需要保存。
  bool persistent_dirty = false;
};

} // namespace NoMoreDay