#pragma once
#include "game/foundation/components/TransformComponents.hpp"

#include <entt/entity/fwd.hpp>

namespace NoMoreDay::systems {

class SpatialHashGrid;

// 被动机制系统：驱动 ActiveMechanismComponent 中的三类机制
// (PeriodicPulse / StanceAccumulator / AuraEmitter)。
// 只负责运行时推进与通过 SkillStatusService / SkillSystem 施加效果，
// 不直接改写状态组件内部结构。
class PassiveMechanismSystem {
public:
    // 使用 SharedContext 中的空间网格（缺失时退化为全量 Position 扫描）。
    static void Update(entt::registry &registry, float dt);

    // 显式指定空间网格，供测试与调用方注入。
    static void Update(entt::registry &registry, float dt,
                       const SpatialHashGrid *grid);
};

} // namespace NoMoreDay::systems
