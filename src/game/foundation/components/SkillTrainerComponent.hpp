#pragma once

#include <cstdint>
#include <entt/entt.hpp>
#include "raylib.h"

namespace NoMoreDay {

// 城镇技能训练师：靠近后按 E 打开拓展主动技能卷轴商店。
struct SkillTrainerComponent {
    // 预留的商店标识，便于后续按 NPC 拆分不同货架。
    std::uint32_t shop_id = 1;
};

// 临时占位渲染（与仓库占位体一致，后续替换为 Sprite）。
struct SkillTrainerPlaceholderRender {
    static constexpr float WIDTH = 64.0f;
    static constexpr float HEIGHT = 64.0f;
    Color color = DARKPURPLE;
};

// 玩家身上的商店会话：记录由哪个训练师打开，购买时据此校验距离。
// 会话只存在于运行时，不进入存档。
struct SkillShopSessionComponent {
    entt::entity trainer = entt::null;
    bool open = false;
};

} // namespace NoMoreDay