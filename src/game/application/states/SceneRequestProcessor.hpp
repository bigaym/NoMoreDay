#pragma once

#include <entt/entt.hpp>

namespace NoMoreDay {

class SaveManager;
class SceneManager;

// 消费本帧实体级场景/存档请求的统计结果。
struct SceneRequestProcessResult {
  int processedSaves = 0;
  int processedTransitions = 0;
};

// 由应用层状态在场景更新前调用：先制作存档快照，再提交场景切换。
SceneRequestProcessResult ProcessPendingSceneRequests(
    entt::registry &registry, SceneManager *sceneManager,
    SaveManager *saveManager);

} // namespace NoMoreDay
