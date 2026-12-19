#include "TestCommon.hpp"

#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/systems/item/CraftingSystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/RunewordSystem.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/PassiveMechanismSystem.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace NoMoreDay {
namespace {

constexpr float kDt = 1.0f / 60.0f;

void LoadStage4AData() {
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE(SkillRegistry::Get().LoadAuxSkillsFromJson(
      "assets/data/aux_skills.json"));
  REQUIRE(StatusSkillRegistry::Get().LoadFromJson(
      "assets/data/status_skills.json"));
  SkillBehaviorRegistry::Initialize();
  CombatEventDispatcher::Init();
  SkillSystem::InitHooks();
  REQUIRE(ReloadModifierRuntimeFromAsset());
  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().BeginFrame(kDt);
}

// 星盘注册表是进程级单例，测试结束后恢复原图，避免污染其他用例。
struct AstrolabeGraphGuard {
  TalentGraph saved;
  AstrolabeGraphGuard() : saved(AstrolabeRegistry::Get().GetGraph()) {}
  ~AstrolabeGraphGuard() { AstrolabeRegistry::Get().SetGraph(saved); }
};

entt::entity MakePlayer(entt::registry &registry, float x = 0.0f,
                        float y = 0.0f, float hp = 1000.0f) {
  const entt::entity entity = registry.create();
  registry.emplace<PlayerTag>(entity);
  registry.emplace<Position>(entity, x, y);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.max_health = hp;
  stats.health = hp;
  stats.max_mana = 500.0f;
  stats.mana = 500.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.max = hp;
  health.current = hp;
  registry.emplace<PrimaryStats>(entity, 20.0f, 20.0f, 20.0f, 20.0f);
  auto &equipment = registry.emplace<EquipmentComponent>(entity);
  equipment.slots.fill(entt::null);
  registry.emplace<AstrolabeComponent>(entity);
  registry.emplace<ActiveSkillsComponent>(entity);
  registry.emplace<GlobalModifierComponent>(entity);
  registry.emplace<StatsDirty>(entity);
  return entity;
}

entt::entity MakeEnemy(entt::registry &registry, float x, float y) {
  const entt::entity entity = registry.create();
  registry.emplace<EnemyTag>(entity);
  registry.emplace<Position>(entity, x, y);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.max_health = 5000.0f;
  stats.health = 5000.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.max = 5000.0f;
  health.current = 5000.0f;
  return entity;
}

const SkillStatusInstance *FindStatus(const entt::registry &registry,
                                      entt::entity entity,
                                      uint32_t status_id) {
  const auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return nullptr;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    const auto &instance = component->instances[i];
    if (instance.status_skill_id == status_id && instance.stacks > 0) {
      return &instance;
    }
  }
  return nullptr;
}

bool HasCapabilityStatus(const entt::registry &registry, entt::entity entity,
                         uint32_t status_id) {
  const auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return false;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    const auto &instance = component->instances[i];
    if (instance.status_skill_id == status_id &&
        instance.source_kind == TriggerSourceKind::Capability &&
        instance.stacks > 0) {
      return true;
    }
  }
  return false;
}

uint32_t CountCapabilityStatuses(const entt::registry &registry,
                                 entt::entity entity) {
  const auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return 0;
  }
  uint32_t count = 0;
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    const auto &instance = component->instances[i];
    if (instance.source_kind == TriggerSourceKind::Capability &&
        instance.stacks > 0) {
      ++count;
    }
  }
  return count;
}

} // namespace

TEST_CASE("[Integration] Stage4A - astrolabe core status bindings grant and reclaim") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  LoadStage4AData();
  REQUIRE(AstrolabeRegistry::Get().Load());

  // 数据映射：1011 剑心通明→3027，1032 御剑御风→3006；
  // 1010/1030/1031 无匹配状态技能，保持空数组且保留原生 effects。
  const auto *node1011 = AstrolabeRegistry::Get().GetNode(1011);
  const auto *node1032 = AstrolabeRegistry::Get().GetNode(1032);
  REQUIRE(node1011 != nullptr);
  REQUIRE(node1032 != nullptr);
  CHECK(node1011->status_skill_ids == std::vector<uint32_t>{3027u});
  CHECK(node1032->status_skill_ids == std::vector<uint32_t>{3006u});
  for (const uint32_t empty_node_id : {1010u, 1030u, 1031u}) {
    const auto *node = AstrolabeRegistry::Get().GetNode(empty_node_id);
    REQUIRE(node != nullptr);
    CHECK(node->status_skill_ids.empty());
  }

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);
  const entt::entity owner = MakePlayer(registry, 0.0f, 0.0f);
  const entt::entity ally = MakePlayer(registry, 100.0f, 0.0f);
  const entt::entity far_ally = MakePlayer(registry, 600.0f, 0.0f);
  const entt::entity enemy = MakeEnemy(registry, 50.0f, 0.0f);
  auto &astrolabe = registry.get<AstrolabeComponent>(owner);
  astrolabe.mainProfession = static_cast<int>(ProfessionID::BladeAscendant);

  // 点亮 1032：经 CapabilityAssembler 授予 3006 闪避光环。
  astrolabe.nodePoints[1032] = 1;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, owner, 3006u));

  // 光环真实分发 3008 到范围内友方，不传递给远处友方或敌人。
  grid.rebuild(registry.view<Position>(), registry);
  systems::PassiveMechanismSystem::Update(registry, 0.25f, &grid);
  CHECK(FindStatus(registry, ally, 3008u) != nullptr);
  CHECK(FindStatus(registry, owner, 3008u) != nullptr);
  CHECK(FindStatus(registry, far_ally, 3008u) == nullptr);
  CHECK(FindStatus(registry, enemy, 3008u) == nullptr);

  // 取消点亮 1032：回收 3006，3008 随光环停止自然过期。
  astrolabe.nodePoints.erase(1032);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, owner, 3006u));
  for (int i = 0; i < 10; ++i) {
    SkillStatusService::Tick(registry, 0.1f);
  }
  CHECK(FindStatus(registry, ally, 3008u) == nullptr);

  // 点亮 1011（剑心通明）：授予 3027（status_sword_heart），取消后回收。
  astrolabe.nodePoints[1011] = 1;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, owner, 3027u));
  astrolabe.nodePoints.erase(1011);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, owner, 3027u));

  // 点亮空 status_skill_ids 节点安全，不授予任何状态。
  astrolabe.nodePoints[1010] = 1;
  astrolabe.nodePoints[1030] = 1;
  astrolabe.nodePoints[1031] = 1;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(CountCapabilityStatuses(registry, owner) == 0u);
}

TEST_CASE("[Integration] Stage4A - runeword Stealth grants 3006 and unsocket reclaims") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  LoadStage4AData();
  RunewordSystem::initialize();
  REQUIRE(RunewordSystem::getRune(3007) != nullptr);
  REQUIRE(RunewordSystem::getRune(3005) != nullptr);
  CHECK(RunewordSystem::getRune(3007)->status_skill_ids.empty());
  CHECK(RunewordSystem::getRune(3005)->status_skill_ids.empty());

  entt::registry registry;
  const entt::entity owner = MakePlayer(registry, 0.0f, 0.0f);

  // 构造一件两孔护甲并镶嵌 Stealth 所需符文 3007 + 3005。
  const entt::entity armor = registry.create();
  auto &armor_item = registry.emplace<ItemComponent>(armor);
  armor_item.id = 9001;
  armor_item.name = "Test Armor";
  armor_item.type = ItemType::Armor;
  armor_item.slot = EquipmentSlot::Chest;
  armor_item.socketCount = 2;
  armor_item.sockets.assign(2, entt::null);

  const entt::entity rune1 = ItemFactory::createMaterial(registry, 3007);
  const entt::entity rune2 = ItemFactory::createMaterial(registry, 3005);
  REQUIRE(registry.valid(rune1));
  REQUIRE(registry.valid(rune2));
  REQUIRE(registry.try_get<RuneComponent>(rune1) != nullptr);
  REQUIRE(registry.try_get<RuneComponent>(rune2) != nullptr);

  REQUIRE(CraftingSystem::socketRune(registry, armor, rune1, 0) ==
          CraftingResult::Success);
  REQUIRE(CraftingSystem::socketRune(registry, armor, rune2, 1) ==
          CraftingResult::Success);
  CHECK(armor_item.activeRunewordId == 1u);
  bool has_runeword_status = false;
  for (const auto &affix : armor_item.affixes) {
    if (affix.tier == 10 &&
        std::find(affix.status_skill_ids.begin(),
                  affix.status_skill_ids.end(),
                  3006u) != affix.status_skill_ids.end()) {
      has_runeword_status = true;
    }
  }
  CHECK(has_runeword_status);

  registry.get<EquipmentComponent>(owner)
      .slots[static_cast<size_t>(EquipmentSlot::Chest)] = armor;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, owner, 3006u));

  // 拆除首颗符文：符文之语失效，tier=10 词缀与授予状态被回收。
  REQUIRE(CraftingSystem::unsocketRune(registry, armor, 0) ==
          CraftingResult::Success);
  CHECK(armor_item.activeRunewordId == 0u);
  for (const auto &affix : armor_item.affixes) {
    CHECK(affix.tier != 10);
  }
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, owner, 3006u));
}

TEST_CASE("[Unit] Stage4A - RuneDefinition status_skill_ids JSON parsing") {
  const nlohmann::json with_field = {
      {"id", 3999},          {"name", "Test Rune"}, {"tier", 1},
      {"level_req", 1},      {"status_skill_ids", {3006, 3027}}};
  const RuneDefinition parsed = with_field.get<RuneDefinition>();
  CHECK(parsed.status_skill_ids == std::vector<uint32_t>{3006u, 3027u});

  const nlohmann::json legacy = {
      {"id", 3998}, {"name", "Legacy Rune"}, {"tier", 1}, {"level_req", 1}};
  const RuneDefinition legacy_parsed = legacy.get<RuneDefinition>();
  CHECK(legacy_parsed.status_skill_ids.empty());
}

TEST_CASE("[Integration] Stage4A - runeword without status_skill_ids is safe") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  LoadStage4AData();
  RunewordSystem::initialize();

  ItemComponent item;
  item.id = 9002;
  item.type = ItemType::Armor;
  item.slot = EquipmentSlot::Chest;
  // Steel（id=2）未配置状态技能：应用后不应生成 tier=10 状态词缀。
  RunewordSystem::applyRuneword(item, 2);
  CHECK(item.activeRunewordId == 2u);
  for (const auto &affix : item.affixes) {
    CHECK(affix.status_skill_ids.empty());
  }
  RunewordSystem::removeRuneword(item);
  CHECK(item.activeRunewordId == 0u);
}

} // namespace NoMoreDay
