#pragma once

namespace NoMoreDay {

// 1120 旋风（传奇词缀 leg_whirlwind）：
// 持剑移动时按攻速周期自动斩击周围敌人的运行时状态。
// 组件只在状态 3061（status_whirlwind）激活期间存在，由 SkillSystem 维护。
struct WhirlwindAuraComponent {
  float radius = 110.0f;        // 斩击半径（像素）
  float damage_pct = 1.0f;      // 单次斩击伤害 / 武器均伤
  float interval_mult = 1.0f;   // 攻速周期倍率（<1 更快）
  float attack_interval = 0.0f; // 最近一次计算出的斩击周期（秒）
  float timer = 0.0f;           // 距离下次斩击的累积时间
};

} // namespace NoMoreDay