// src/game/foundation/components/HeirloomAltarComponent.hpp
// 城镇传家宝祭坛交互标记
#pragma once

#include <cstdint>
#include "raylib.h"

namespace NoMoreDay {

/// @brief 城镇传家宝祭坛：靠近按 E 打开宝库管理面板
struct HeirloomAltarComponent {};

/// @brief 祭坛占位渲染（与仓库/训练师占位同一模式）
struct HeirloomAltarPlaceholderRender {
  static constexpr float WIDTH = 64.0f;
  static constexpr float HEIGHT = 64.0f;
  Color color = GOLD;
};

} // namespace NoMoreDay
