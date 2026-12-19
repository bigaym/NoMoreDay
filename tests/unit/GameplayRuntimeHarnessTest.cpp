#include "doctest.h"

#include "integration/GameplayRuntimeHarness.hpp"

#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/LightComponent.hpp"
#include "game/foundation/components/ShadowCasterComponent.hpp"

namespace {

NoMoreDay::render::validation::FixtureConfig MakeFixture(const std::string &name,
                                                          uint32_t seed) {
  NoMoreDay::render::validation::FixtureConfig cfg;
  cfg.name = name;
  cfg.sceneSeed = seed;
  cfg.width = 1280;
  cfg.height = 720;
  return cfg;
}

} // namespace

TEST_CASE("[Unit] S6 GameplayRuntimeHarness - cave recipe builds real components") {
  using namespace NoMoreDay::render::validation;

  GameplayRuntimeHarness harness;
  REQUIRE(harness.BuildSceneOnly(GpuFixtureType::CaveColorBleed, 0xCA000001));

  auto &registry = harness.RegistryForTesting();
  CHECK(registry.storage<::Position>().size() > 0);
  CHECK(registry.storage<::ColorComponent>().size() > 0);
  CHECK(registry.storage<NoMoreDay::LightComponent>().size() > 0);
  CHECK(registry.storage<NoMoreDay::ShadowCasterComponent>().size() > 0);
  CHECK(registry.storage<::MapTileComponent>().size() > 0);

  CHECK(harness.InputHashForTesting() != 0);
}

TEST_CASE("[Unit] S6 GameplayRuntimeHarness - combat recipe builds player/enemy/VFX") {
  using namespace NoMoreDay::render::validation;

  GameplayRuntimeHarness harness;
  REQUIRE(harness.BuildSceneOnly(GpuFixtureType::DynamicCombatEmissive,
                                 0xC0CB0002));

  auto &registry = harness.RegistryForTesting();
  CHECK(registry.storage<::PlayerTag>().size() == 1);
  CHECK(registry.storage<::EnemyTag>().size() >= 8);
  CHECK(registry.storage<::VisualEffect>().size() > 0);
  CHECK(registry.storage<::AttackEffect>().size() > 0);
  CHECK(registry.storage<::VisionComponent>().size() > 0);
}

TEST_CASE("[Unit] S6 GameplayRuntimeHarness - outdoor recipe builds light pressure") {
  using namespace NoMoreDay::render::validation;

  GameplayRuntimeHarness harness;
  REQUIRE(harness.BuildSceneOnly(GpuFixtureType::OutdoorLightPressure,
                                 0x00000003));

  auto &registry = harness.RegistryForTesting();
  CHECK(registry.storage<NoMoreDay::LightComponent>().size() >= 200);
  CHECK(registry.storage<::MapTileComponent>().size() > 0);
  CHECK(registry.storage<NoMoreDay::ShadowCasterComponent>().size() > 0);
}

TEST_CASE("[Unit] S6 GameplayRuntimeHarness - input hash is deterministic") {
  using namespace NoMoreDay::render::validation;

  GameplayRuntimeHarness a;
  GameplayRuntimeHarness b;
  REQUIRE(a.BuildSceneOnly(GpuFixtureType::CaveColorBleed, 0xCA000001));
  REQUIRE(b.BuildSceneOnly(GpuFixtureType::CaveColorBleed, 0xCA000001));
  CHECK(a.InputHashForTesting() == b.InputHashForTesting());
  CHECK(a.InputHashForTesting() != 0);

  GameplayRuntimeHarness c;
  REQUIRE(c.BuildSceneOnly(GpuFixtureType::CaveColorBleed, 0xCA000002));
  CHECK(c.InputHashForTesting() != a.InputHashForTesting());
}

TEST_CASE("[Unit] S6 GameplayRuntimeHarness - unknown recipe is rejected") {
  using namespace NoMoreDay::render::validation;

  GameplayRuntimeHarness harness;
  CHECK_FALSE(harness.BuildSceneOnly(GpuFixtureType::None, 0x1234));
}
