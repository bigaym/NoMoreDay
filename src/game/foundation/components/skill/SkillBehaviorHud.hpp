#pragma once

namespace NoMoreDay::skills {

// 血海 HUD 只读快照：表现层只取所需时序值，不接触 40+ 字段的底层组件定义。
struct BloodSeaHudSnapshot {
  float remaining_duration = 0.0f;
  bool has_void_keystone = false;
  float miasma_duration_bonus = 0.0f;
};

// 天剑 HUD 只读快照：表现层只取所需时序值。
struct HeavenlyFieldHudSnapshot {
  float remaining_duration = 0.0f;
};

} // namespace NoMoreDay::skills
