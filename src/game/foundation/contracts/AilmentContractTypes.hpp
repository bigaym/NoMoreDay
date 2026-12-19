#pragma once

#include "game/foundation/components/Buff.hpp"

#include <entt/entity/entity.hpp>
#include <cstddef>
#include <cstdint>

namespace NoMoreDay {

// 异常状态类型只保留枚举语义，不携带任何 Combat 实现依赖。
enum class AilmentType : uint8_t {
  None = 0,
  Ignite,
  Chill,
  Freeze,
  Shock,
  Poison,
  Bleed,
  Stun,
  Slow,
  Blind,
  Count
};

struct AilmentTypeHash {
  size_t operator()(AilmentType value) const noexcept {
    return static_cast<size_t>(value);
  }
};

enum class RefreshPolicy : uint8_t {
  Refresh = 0,
  Extend,
  Independent
};

enum class OverwritePolicy : uint8_t {
  Strongest = 0,
  Newest,
  Additive
};

enum class DamagePoolPolicy : uint8_t {
  PerStack = 0,
  Consolidated
};

// L0 配置数据契约：字段保持 POD，供 Combat 与跨域 Hook 共享。
struct AilmentContract {
  AilmentType ailment = AilmentType::None;
  uint8_t max_stacks = 1;
  RefreshPolicy refresh_policy = RefreshPolicy::Refresh;
  OverwritePolicy overwrite_policy = OverwritePolicy::Strongest;
  float immunity_and_resistance = 1.0f;
  float tick_interval = 1.0f;
  DamagePoolPolicy damage_pool_policy = DamagePoolPolicy::PerStack;
  float base_duration = 1.0f;
  Tag damage_tag = Tag::Poison;
  BuffType legacy_buff_type = BuffType::DamageOverTime;
};

struct AilmentApplyRequest {
  AilmentType ailment = AilmentType::None;
  entt::entity source = entt::null;
  float magnitude = 0.0f;
  float duration = 0.0f;
  uint8_t stacks = 1;
  // 施加来源技能 id；0 表示无技能上下文，供多段伤害与后续结算读取。
  int source_skill_id = 0;
  // 触发深度，由 ProcEngine/事件处理器透传，用于异常事件递归保护。
  uint8_t trigger_depth = 0;
};

} // namespace NoMoreDay
