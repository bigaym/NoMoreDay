#pragma once
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/data/TagRegistry.hpp"

namespace NoMoreDay {

// 技能 9 绝影绝剑运行时形态状态 (由 PhantomTrance 行为维护)
struct PhantomTranceComponent {
  entt::entity owner = entt::null;
  uint64_t cast_id = 0;
  PhantomTranceParams params{};
  float duration = 3.0f;
  float remaining = 3.0f;
  float elapsed = 0.0f;
  bool lethal_triggered = false;      // 免死已消耗
  float damage_dealt_accum = 0.0f;    // 984 期间造成伤害统计
  float intent_tick = 0.0f;           // 987 剑意累计
  float mana_tick = 0.0f;             // 914 回蓝累计
  float spiral_tick = 0.0f;           // 983 死亡螺旋节拍
  float pulse_tick = 0.0f;            // 989/972 元素脉冲节拍
  float weaken_tick = 0.0f;           // 913 穿行检测节拍
  float last_stand_buff_value = 0.0f; // 982 最近一次写入的暴伤值
  float enchant_remaining = 0.0f;     // 附魔窗口剩余
  Tag enchant_tag = Tag::None;        // 附魔元素
  bool ending = false;                // 正在执行结束结算
};

// 逆脉禁疗/锁血窗口判定 (治疗点与上限同步统一走此判定)
inline bool IsDeathSealActive(const PhantomTranceComponent &pt) {
  return pt.params.death_seal && pt.remaining > 0.0f && !pt.ending;
}

} // namespace NoMoreDay
