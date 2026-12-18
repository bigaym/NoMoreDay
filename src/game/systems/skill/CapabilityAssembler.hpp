#pragma once

#include <cstdint>
#include <entt/entity/fwd.hpp>

namespace NoMoreDay {

// 运行时能力装配器：把装备/符文/套装/星盘授予的 status_skill_ids
// 幂等地转换为常驻状态、触发规则、被动机制、子技能缓存与动态监听需求。
class CapabilityAssembler {
public:
    // 处理显式置脏实体以及装备/星盘签名发生变化的实体。
    static void ProcessDirtyEntities(entt::registry &registry);

    // 对单个实体执行幂等重建（读档恢复时可直接调用）。
    static void Rebuild(entt::registry &registry, entt::entity entity);

    // 计算装备与星盘的能力相关签名；仅受相关字段影响。
    [[nodiscard]] static uint64_t ComputeSignature(const entt::registry &registry,
                                                   entt::entity entity);

    // 状态容量裁剪累计丢弃数诊断查询与测试重置。
    [[nodiscard]] static uint32_t GetOverflowDropCount();
    static void ResetOverflowDropCountForTests();
};

} // namespace NoMoreDay
