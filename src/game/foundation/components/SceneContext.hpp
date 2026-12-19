#pragma once

#include "game/foundation/components/MapComponent.hpp"
#include "game/foundation/data/BiomeTypes.hpp"

#include <string>

namespace NoMoreDay {

// 当前场景的只读快照，由 SceneManager 在场景切换各阶段同步，供 L0 系统读取。
struct ActiveSceneContext {
  BiomeID currentBiome = BiomeID::Cave;
  std::string currentBiomeKey = "cave";
  int currentLevel = 1;
  bool isTransitioning = false;
};

// 实体级场景切换请求，由应用层的场景请求处理器消费。
struct PendingSceneTransition {
  BiomeID targetBiome = BiomeID::None;
  int targetLevel = 1;
  EntranceId targetEntranceId = EntranceId::Start;
  // 请求要求清除当前返回点（如死亡回城）。
  bool clearOrigin = false;
  // 请求附带新的返回点信息（如玩家踩入传送门）。
  bool hasOrigin = false;
  BiomeID originBiome = BiomeID::None;
  int originLevel = 0;
  float originX = 0.0f;
  float originY = 0.0f;
};

// 实体级存档请求，由应用层在场景切换前同步制作快照后异步写盘。
struct PendingSaveRequest {
  int slot = 0;
};

} // namespace NoMoreDay
