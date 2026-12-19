#include "doctest.h"

#include "TestCommon.hpp"
#include "game/application/scene/SceneManager.hpp"
#include "game/application/states/SceneRequestProcessor.hpp"
#include "game/foundation/components/SceneContext.hpp"
#include "game/foundation/data/BiomeRegistry.hpp"
#include "game/systems/world/LevelManager.hpp"

#include <entt/entt.hpp>

namespace NoMoreDay {

namespace {

void LoadBiomesForSceneRequestTest() {
  BiomeRegistry::Get().LoadFromJSON("assets/data/biomes.json");
}

} // namespace

TEST_CASE("[Unit] SceneRequestProcessor 消费场景切换并保留来源信息") {
  ::TestSetupScope scope;
  LoadBiomesForSceneRequestTest();

  entt::registry registry;
  LevelManager levelManager;
  SceneManager sceneManager(levelManager, registry);
  sceneManager.SetOriginInfo(BiomeID::Cave, 1, 10.0f, 20.0f);

  const entt::entity requester = registry.create();
  PendingSceneTransition request;
  request.targetBiome = BiomeID::Town;
  request.targetLevel = 2;
  request.targetEntranceId = EntranceId::Start;
  request.clearOrigin = true;
  request.hasOrigin = true;
  request.originBiome = BiomeID::Cave;
  request.originLevel = 5;
  request.originX = 12.5f;
  request.originY = -7.5f;
  registry.emplace<PendingSceneTransition>(requester, request);

  const SceneRequestProcessResult result =
      ProcessPendingSceneRequests(registry, &sceneManager, nullptr);
  CHECK(result.processedSaves == 0);
  CHECK(result.processedTransitions == 1);
  CHECK_FALSE(registry.all_of<PendingSceneTransition>(requester));
  CHECK(sceneManager.IsTransitioning());
  CHECK(sceneManager.GetOriginBiome() == BiomeID::Cave);
  CHECK(sceneManager.GetOriginLevel() == 5);
  CHECK(sceneManager.GetOriginX() == doctest::Approx(12.5f));
  CHECK(sceneManager.GetOriginY() == doctest::Approx(-7.5f));

  REQUIRE(registry.ctx().contains<ActiveSceneContext>());
  const auto &active = registry.ctx().get<ActiveSceneContext>();
  CHECK(active.isTransitioning);
  CHECK(active.currentBiome == BiomeID::Cave);
  CHECK(active.currentLevel == 1);
}

TEST_CASE("[Unit] SceneRequestProcessor 支持清空来源信息的场景切换") {
  ::TestSetupScope scope;
  LoadBiomesForSceneRequestTest();

  entt::registry registry;
  LevelManager levelManager;
  SceneManager sceneManager(levelManager, registry);
  sceneManager.SetOriginInfo(BiomeID::Cave, 2, 3.0f, 4.0f);

  const entt::entity requester = registry.create();
  PendingSceneTransition request;
  request.targetBiome = BiomeID::Town;
  request.targetLevel = 1;
  request.clearOrigin = true;
  registry.emplace<PendingSceneTransition>(requester, request);

  const SceneRequestProcessResult result =
      ProcessPendingSceneRequests(registry, &sceneManager, nullptr);
  CHECK(result.processedTransitions == 1);
  CHECK_FALSE(registry.all_of<PendingSceneTransition>(requester));
  CHECK(sceneManager.GetOriginBiome() == BiomeID::None);
  CHECK(sceneManager.GetOriginBiomeKey().empty());
  CHECK(sceneManager.GetOriginLevel() == 0);
}

TEST_CASE("[Unit] SceneRequestProcessor 缺少应用服务时保留请求") {
  ::TestSetupScope scope;

  entt::registry registry;
  const entt::entity player = registry.create();
  registry.emplace<PendingSaveRequest>(player, PendingSaveRequest{0});
  registry.emplace<PendingSceneTransition>(
      player, PendingSceneTransition{BiomeID::Town, 1, EntranceId::Start});

  const SceneRequestProcessResult result =
      ProcessPendingSceneRequests(registry, nullptr, nullptr);
  CHECK(result.processedSaves == 0);
  CHECK(result.processedTransitions == 0);
  CHECK(registry.all_of<PendingSaveRequest, PendingSceneTransition>(player));
}

} // namespace NoMoreDay
