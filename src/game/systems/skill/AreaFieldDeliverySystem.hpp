#pragma once

#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include <entt/entt.hpp>

namespace NoMoreDay {

/**
 * @brief 区域场的 DataDriven 伤害/命中上下文（POD 组件）。
 *
 * 放在 AreaFieldComponent 实体上，用于把 BakedAuxProfile 推导出的基础伤害、
 * 额外倍率、技能标签、异常参数与 on_hit 技能传递到逐脉冲命中结算，
 * 避免为了兼容旧字段修改公共组件定义。
 */
struct AreaFieldPayloadContextComponent {
  DamagePayloadContext damage{};
  bool has_damage = false;
  uint32_t skill_id = 0;
  uint32_t on_hit_skill_id = 0;
  int trigger_depth = 0;
};

class AreaFieldDeliverySystem {
public:
  static void Update(entt::registry &registry, systems::SpatialHashGrid &grid, float dt);
};

} // namespace NoMoreDay
