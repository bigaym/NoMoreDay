#include "TestCommon.hpp"

#include "game/foundation/components/PersistentCooldownComponent.hpp"
#include "game/foundation/components/Stats.hpp"
#include "game/foundation/components/TriggerSourceKind.hpp"
#include "game/foundation/data/SaveData.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/SkillSystem.hpp"

#include <cstdint>
#include <nlohmann/json.hpp>
#include <type_traits>

TEST_CASE("[Unit] PersistentCooldown - POD layout") {
  static_assert(std::is_trivially_copyable_v<PersistentCooldownSlot>);
  static_assert(std::is_standard_layout_v<PersistentCooldownSlot>);
  static_assert(std::is_trivially_copyable_v<PersistentCooldownComponent>);
  static_assert(std::is_standard_layout_v<PersistentCooldownComponent>);
  static_assert(PersistentCooldownComponent::kMaxEntries == 16);
  static_assert(PersistentCooldownComponent::kMaxSlots == 16);

  PersistentCooldownSlot slot;
  CHECK(slot.source_kind == TriggerSourceKind::None);
  CHECK(slot.source_id == 0u);
  CHECK(slot.entry_id == 0u);
  CHECK(slot.remaining == 0.0f);

  PersistentCooldownComponent component;
  CHECK(component.ClampedCount() == 0);
  component.slots[0] = PersistentCooldownSlot{
      .source_kind = TriggerSourceKind::SkillSpec,
      .source_id = 1u,
      .entry_id = 2u,
      .remaining = 3.0f,
  };
  component.count = 1;
  REQUIRE(component.Find(TriggerSourceKind::SkillSpec, 1u, 2u) != nullptr);
  CHECK(component.Find(TriggerSourceKind::Equipment, 1u, 2u) == nullptr);
}

TEST_CASE("[Unit] PersistentCooldown - 16 slot capacity rejects new and existing reset") {
  LoggerScope logger;
  entt::registry registry;
  const auto target = registry.create();

  for (uint32_t i = 0; i < PersistentCooldownComponent::kMaxEntries; ++i) {
    REQUIRE(PersistentCooldownService::SetCooldown(
        registry, target, TriggerSourceKind::SkillSpec, 1000u + i, 1u, 10.0f));
  }
  auto &component = registry.get<PersistentCooldownComponent>(target);
  REQUIRE(component.count == 16);

  // 满槽拒绝新增。
  CHECK_FALSE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 9999u, 1u, 5.0f));
  CHECK(component.count == 16);
  float missing = -1.0f;
  CHECK_FALSE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::SkillSpec, 9999u, 1u, missing));

  // 满槽同时拒绝重置既有长 CD，旧值保持不变。
  CHECK_FALSE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 1000u, 1u, 99.0f));
  float existing = -1.0f;
  REQUIRE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::SkillSpec, 1000u, 1u, existing));
  CHECK(existing == doctest::Approx(10.0f));
  CHECK(component.count == 16);

  // 到期后槽位在下次 Set 前被 PruneExpired 回收，不再阻塞新条目。
  PersistentCooldownService::Update(registry, 10.0f);
  CHECK(component.count == 16);
  CHECK_FALSE(PersistentCooldownService::HasCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 1000u, 1u));
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 9999u, 1u, 5.0f));
  CHECK(component.count == 1);
  float recreated = -1.0f;
  REQUIRE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::SkillSpec, 9999u, 1u, recreated));
  CHECK(recreated == doctest::Approx(5.0f));
}

TEST_CASE("[Unit] PersistentCooldown - key dedupe query update remove and tick") {
  entt::registry registry;
  const auto target = registry.create();
  auto &component = registry.get_or_emplace<PersistentCooldownComponent>(target);

  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u, 5.0f));
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u, 3.0f));
  CHECK(component.count == 1);

  // key 的任一字段不同均视为独立条目。
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 8u, 2.0f));
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 43u, 7u, 2.0f));
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::Equipment, 42u, 7u, 2.0f));
  CHECK(component.count == 4);

  float remaining = -1.0f;
  REQUIRE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u, remaining));
  CHECK(remaining == doctest::Approx(3.0f));
  CHECK(PersistentCooldownService::HasCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u));

  PersistentCooldownService::Update(registry, 1.0f);
  REQUIRE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u, remaining));
  CHECK(remaining == doctest::Approx(2.0f));

  // 大 dt 下限钳制为 0，条目保留至 PruneExpired 回收。
  PersistentCooldownService::Update(registry, 100.0f);
  REQUIRE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u, remaining));
  CHECK(remaining == doctest::Approx(0.0f));
  CHECK_FALSE(PersistentCooldownService::HasCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u));
  CHECK(component.count == 4);
  CHECK(PersistentCooldownService::PruneExpired(registry, target) == 4);
  CHECK(component.count == 0);
  CHECK(PersistentCooldownService::PruneExpired(registry, target) == 0);

  // 移除指定 key 只删除匹配条目。
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u, 4.0f));
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::Equipment, 42u, 7u, 4.0f));
  REQUIRE(PersistentCooldownService::RemoveCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u));
  CHECK(component.count == 1);
  CHECK_FALSE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u, remaining));
  CHECK(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::Equipment, 42u, 7u, remaining));
  CHECK_FALSE(PersistentCooldownService::RemoveCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 42u, 7u));

  // 无组件/非法实体安全处理。
  const auto plain = registry.create();
  CHECK_FALSE(PersistentCooldownService::SetCooldown(
      registry, entt::null, TriggerSourceKind::SkillSpec, 1u, 1u, 1.0f));
  CHECK_FALSE(PersistentCooldownService::GetRemaining(
      registry, plain, TriggerSourceKind::SkillSpec, 1u, 1u, remaining));
  CHECK_FALSE(PersistentCooldownService::RemoveCooldown(
      registry, plain, TriggerSourceKind::SkillSpec, 1u, 1u));
  CHECK_FALSE(PersistentCooldownService::HasCooldown(
      registry, plain, TriggerSourceKind::SkillSpec, 1u, 1u));
  CHECK(PersistentCooldownService::PruneExpired(registry, plain) == 0);
}

TEST_CASE("[Unit] PersistentCooldown - SkillSystem::Update decrements and clamps") {
  TestSetupScope setup;
  SkillSystem::InitHooks();
  entt::registry registry;
  const auto target = registry.create();
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::SkillSpec, 11u, 101u, 5.0f));
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, target, TriggerSourceKind::Equipment, 22u, 202u, 0.5f));

  systems::SpatialHashGrid grid(16, 16, 32.0f);
  SkillSystem::Update(registry, grid, 1.0f);
  float remaining = -1.0f;
  REQUIRE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::SkillSpec, 11u, 101u, remaining));
  CHECK(remaining == doctest::Approx(4.0f));
  REQUIRE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::Equipment, 22u, 202u, remaining));
  CHECK(remaining == doctest::Approx(0.0f));

  SkillSystem::Update(registry, grid, 100.0f);
  REQUIRE(PersistentCooldownService::GetRemaining(
      registry, target, TriggerSourceKind::SkillSpec, 11u, 101u, remaining));
  CHECK(remaining == doctest::Approx(0.0f));
  CHECK(registry.get<PersistentCooldownComponent>(target).count == 2);
}

TEST_CASE("[Unit] PersistentCooldown - SaveData DTO roundtrip and legacy JSON compatibility") {
  PersistentCooldownSaveData cooldown;
  cooldown.source_kind = TriggerSourceKind::Equipment;
  cooldown.source_id = 123u;
  cooldown.entry_id = 45u;
  cooldown.remaining = 6.5f;
  const nlohmann::json cooldown_json = cooldown;
  const auto cooldown_back = cooldown_json.get<PersistentCooldownSaveData>();
  CHECK(cooldown_back.source_kind == TriggerSourceKind::Equipment);
  CHECK(cooldown_back.source_id == 123u);
  CHECK(cooldown_back.entry_id == 45u);
  CHECK(cooldown_back.remaining == doctest::Approx(6.5f));

  TimedSkillStatusSaveData status;
  status.status_skill_id = 3100u;
  status.source_kind = TriggerSourceKind::SkillSpec;
  status.source_id = 77u;
  status.stacks = 3;
  status.duration = 8.0f;
  status.remaining = 4.5f;
  const nlohmann::json status_json = status;
  const auto status_back = status_json.get<TimedSkillStatusSaveData>();
  CHECK(status_back.status_skill_id == 3100u);
  CHECK(status_back.source_kind == TriggerSourceKind::SkillSpec);
  CHECK(status_back.source_id == 77u);
  CHECK(status_back.stacks == 3);
  CHECK(status_back.duration == doctest::Approx(8.0f));
  CHECK(status_back.remaining == doctest::Approx(4.5f));

  CharacterSaveData data;
  data.header.name = "tester";
  data.header.characterClass = "warrior";
  data.persistent_cooldowns.push_back(cooldown);
  data.timed_skill_statuses.push_back(status);
  const nlohmann::json encoded = data;
  REQUIRE(encoded.contains("persistent_cooldowns"));
  REQUIRE(encoded.contains("timed_skill_statuses"));
  CHECK(encoded.at("persistent_cooldowns").is_array());
  CHECK(encoded.at("timed_skill_statuses").is_array());

  const CharacterSaveData decoded = encoded.get<CharacterSaveData>();
  REQUIRE(decoded.persistent_cooldowns.size() == 1);
  CHECK(decoded.persistent_cooldowns[0].source_kind ==
        TriggerSourceKind::Equipment);
  CHECK(decoded.persistent_cooldowns[0].entry_id == 45u);
  CHECK(decoded.persistent_cooldowns[0].remaining == doctest::Approx(6.5f));
  REQUIRE(decoded.timed_skill_statuses.size() == 1);
  CHECK(decoded.timed_skill_statuses[0].status_skill_id == 3100u);
  CHECK(decoded.timed_skill_statuses[0].stacks == 3);
  CHECK(decoded.timed_skill_statuses[0].remaining == doctest::Approx(4.5f));

  // 旧 v4 JSON 缺少新字段时按空向量解析，不抛异常且不破坏旧字段。
  nlohmann::json legacy = encoded;
  legacy.erase("persistent_cooldowns");
  legacy.erase("timed_skill_statuses");
  CharacterSaveData legacy_parsed;
  legacy_parsed.persistent_cooldowns.push_back(cooldown);
  legacy_parsed.timed_skill_statuses.push_back(status);
  REQUIRE_NOTHROW(NoMoreDay::from_json(legacy, legacy_parsed));
  CHECK(legacy_parsed.persistent_cooldowns.empty());
  CHECK(legacy_parsed.timed_skill_statuses.empty());
  CHECK(legacy_parsed.header.name == "tester");
  CHECK(legacy_parsed.header.characterClass == "warrior");
}
