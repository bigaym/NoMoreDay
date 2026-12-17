#pragma once

#include <entt/entity/fwd.hpp>

namespace NoMoreDay {

struct SkillExecution;

/**
 * @brief 数据驱动技能执行器（P2-3）。
 *
 * 消费 SkillRegistry 中 `execution_mode == DataDriven` 的技能（1000..2999），
 * 依据其烘焙档案 BakedAuxProfile 生成对应的交付实体/组件。执行器不直接触发
 * 伤害结算，而是交由既有交付系统（ProjectileSystem / ChainBranchDeliverySystem /
 * SkyfallImpactDeliverySystem / AreaFieldDeliverySystem / OrbitingSentinelDeliverySystem /
 * BeamChannelDeliverySystem 等）在 Tick 中消费，避免绕过 DamagePipeline。
 */
class DataDrivenSkillExecutor {
public:
    /**
     * @return true 表示已成功处理该次施放并生成了交付实体/组件；
     *         false 表示拒绝处理（能力开关关闭、触发深度阻断、非法输入或烘焙失败），
     *         调用方（UpdateStates）应回退到原有告警路径。
     */
    static bool Execute(entt::registry& registry, SkillExecution& exec);
};

} // namespace NoMoreDay
