#include "game/application/states/SceneRequestProcessor.hpp"

#include "game/application/persistence/SaveManager.hpp"
#include "game/application/scene/SceneManager.hpp"
#include "game/foundation/components/SceneContext.hpp"
#include "game/foundation/data/BiomeTypes.hpp"
#include "game/foundation/data/NemesisDataStore.hpp"

#include <vector>

namespace NoMoreDay {

SceneRequestProcessResult ProcessPendingSceneRequests(
    entt::registry &registry, SceneManager *sceneManager,
    SaveManager *saveManager) {
  SceneRequestProcessResult result;

  // 先生成存档快照，确保随后的场景清理和切换不会影响存档内容。
  std::vector<entt::entity> saveRequests;
  auto saveView = registry.view<PendingSaveRequest>();
  saveRequests.reserve(saveView.size());
  for (auto entity : saveView) {
    saveRequests.push_back(entity);
  }

  for (auto entity : saveRequests) {
    if (!registry.valid(entity)) {
      continue;
    }
    const auto *request = registry.try_get<PendingSaveRequest>(entity);
    if (request == nullptr) {
      continue;
    }
    if (saveManager == nullptr) {
      // 服务尚未就绪时保留请求，待后续帧继续处理，避免丢失存档。
      continue;
    }
    saveManager->saveCharacterAsync(registry, request->slot);
    registry.remove<PendingSaveRequest>(entity);
    ++result.processedSaves;
  }

  std::vector<entt::entity> transitions;
  auto transitionView = registry.view<PendingSceneTransition>();
  transitions.reserve(transitionView.size());
  for (auto entity : transitionView) {
    transitions.push_back(entity);
  }

  for (auto entity : transitions) {
    if (!registry.valid(entity)) {
      continue;
    }
    const auto *request = registry.try_get<PendingSceneTransition>(entity);
    if (request == nullptr) {
      continue;
    }
    if (sceneManager == nullptr) {
      // 场景服务缺失时保留请求，避免静默吞掉切换。
      continue;
    }
    if (request->clearOrigin) {
      sceneManager->ClearOriginInfo();
    }
    if (request->hasOrigin) {
      sceneManager->SetOriginInfo(request->originBiome, request->originLevel,
                                  request->originX, request->originY);
    }
    if (request->targetBiome == BiomeID::Town) {
      // 回城时强制落盘宿敌数据，确保进度不丢失。
      NemesisDataStore::Get().FlushPendingSave();
    }
    sceneManager->RequestTransition(request->targetBiome, request->targetLevel,
                                    request->targetEntranceId);
    registry.remove<PendingSceneTransition>(entity);
    ++result.processedTransitions;
  }

  return result;
}

} // namespace NoMoreDay
