#pragma once

#include <cstdint>
#include <entt/entt.hpp>

namespace NoMoreDay {

// 重复卷轴折金返还比例。
constexpr std::int32_t kDuplicateSkillScrollRefundPercent = 50;

// 调整玩家金币并夹在 [0, INT_MAX]，同时同步镜像到 ItemStorageService。
void AddInventoryGold(entt::registry &registry, entt::entity player,
                      std::int64_t delta);

// 已持久解锁技能再次获得卷轴时按 50% 售价返还金币；返回实际返还金币。
std::int32_t RefundDuplicateSkillScroll(entt::registry &registry,
                                        entt::entity player,
                                        std::uint32_t skill_id);

} // namespace NoMoreDay
