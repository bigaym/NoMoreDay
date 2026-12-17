#pragma once

#include "game/foundation/components/PersistentCooldownComponent.hpp"

#include <cstdint>
#include <entt/entity/registry.hpp>

namespace NoMoreDay {

// 持久化长冷却服务入口：集中处理满槽日志、查询与每帧递减。
class PersistentCooldownService {
public:
    static constexpr uint8_t kMaxEntries = PersistentCooldownComponent::kMaxEntries;

    // 写入或重置冷却。满 16 槽时记录 LOG_WARN 并拒绝新增与重置既有条目。
    static bool SetCooldown(entt::registry &registry, entt::entity target,
                            TriggerSourceKind source_kind, uint32_t source_id,
                            uint32_t entry_id, float remaining);

    static bool RemoveCooldown(entt::registry &registry, entt::entity target,
                               TriggerSourceKind source_kind,
                               uint32_t source_id, uint32_t entry_id);

    // 条目存在（含 remaining == 0 的已到期标记）时返回 true 并输出剩余时间。
    [[nodiscard]] static bool GetRemaining(const entt::registry &registry,
                                           entt::entity target,
                                           TriggerSourceKind source_kind,
                                           uint32_t source_id,
                                           uint32_t entry_id,
                                           float &out_remaining);

    // 仅当条目存在且 remaining > 0 时返回 true。
    [[nodiscard]] static bool HasCooldown(const entt::registry &registry,
                                          entt::entity target,
                                          TriggerSourceKind source_kind,
                                          uint32_t source_id,
                                          uint32_t entry_id);

    // 清理目标实体上 remaining <= 0 的到期条目，返回清理数量。
    static uint32_t PruneExpired(entt::registry &registry, entt::entity target);

    // 每帧递减所有实体的持久化长冷却（remaining 钳制在 0 以上，不删除条目）。
    static void Update(entt::registry &registry, float dt);
};

} // namespace NoMoreDay
