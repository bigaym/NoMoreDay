#include "TestCommon.hpp"

#include "game/application/persistence/SaveManager.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/PersistentCooldownComponent.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/combat/CombatSystem.hpp"
#include "game/systems/item/CraftingSystem.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/RunewordSystem.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/PassiveMechanismSystem.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
#include "game/foundation/components/skill/SkillProfileDefs.hpp"

namespace NoMoreDay {
namespace {

constexpr float kDt = 1.0f / 60.0f;

// 每个用例都重新加载内容表，确保进程级单例在用例之间无残留。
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
  CapabilityAssembler::ResetOverflowDropCountForTests();
}

// 只加载传奇词缀相关数据；词缀定义先清空，避免 initialize() 重复追加。
void LoadAffixData() {
  ItemFactory::ClearAffixDefinitionsForTests();
  ItemFactory::initialize();
  ItemTemplateRegistry::Instance().initializeDefaults();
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
  auto &inventory = registry.emplace<InventoryComponent>(entity);
  inventory.items.assign(inventory.capacity > 0 ? inventory.capacity : 40,
                         entt::null);
  inventory.bag_slots.fill(entt::null);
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

bool ContainsStatusId(const std::vector<uint32_t> &ids, uint32_t status_id) {
  return std::find(ids.begin(), ids.end(), status_id) != ids.end();
}

// 从装备物品上收集全部状态技能 ID，用于验证授予集合。
std::vector<uint32_t> CollectAffixStatusIds(const ItemComponent &item) {
  std::vector<uint32_t> ids;
  for (const auto &affix : item.affixes) {
    ids.insert(ids.end(), affix.status_skill_ids.begin(),
               affix.status_skill_ids.end());
  }
  return ids;
}

entt::entity CreateAffixItem(entt::registry &registry, uint32_t item_id,
                             AffixType type, int tier,
                             EquipmentSlot slot = EquipmentSlot::MainHand) {
  const entt::entity entity = registry.create();
  ItemComponent item;
  item.id = item_id;
  item.baseId = 1001;
  item.name = "E2E Legendary";
  item.type = slot == EquipmentSlot::Chest ? ItemType::Armor
                                           : ItemType::Weapon;
  item.slot = slot;
  item.rarity = Rarity::Legendary;
  item.itemLevel = 60;
  item.quantity = 1;
  item.affixes.push_back(ItemFactory::createAffix(type, tier));
  registry.emplace<ItemComponent>(entity, std::move(item));
  return entity;
}

entt::entity FindPlayer(const entt::registry &registry) {
  auto view = registry.view<PlayerTag>();
  for (const entt::entity entity : view) {
    return entity;
  }
  return entt::null;
}

void CleanupSaveFiles(const std::string &directory, int slot) {
  std::error_code ec;
  const std::string base = directory + "/slot_" + std::to_string(slot);
  std::filesystem::remove(base + ".nmd", ec);
  std::filesystem::remove(base + ".nmd.bak", ec);
  std::filesystem::remove(base + ".nmd.tmp", ec);
}

} // namespace

TEST_CASE("[Integration] Stage4A E2E - legendary equipment grants and reclaims "
          "capability statuses") {
  LoadStage4AData();
  LoadAffixData();
  ItemFactory::SetRandomSeedForTests(20261218);

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);

  // 通过掉落出口使用的同一随机追加路径生成传奇词缀。
  const entt::entity rolled = registry.create();
  ItemComponent rolledItem;
  rolledItem.id = 7001;
  rolledItem.baseId = 1001;
  rolledItem.name = "E2E Rolled Legendary";
  rolledItem.type = ItemType::Weapon;
  rolledItem.slot = EquipmentSlot::MainHand;
  rolledItem.rarity = Rarity::Legendary;
  rolledItem.itemLevel = 60;
  rolledItem.quantity = 1;
  REQUIRE(ItemFactory::rollLegendaryAffix(rolledItem, 0));
  registry.emplace<ItemComponent>(rolled, rolledItem);

  const std::vector<uint32_t> rolledStatusIds =
      CollectAffixStatusIds(registry.get<ItemComponent>(rolled));
  REQUIRE_FALSE(rolledStatusIds.empty());
  CHECK_FALSE(ContainsStatusId(rolledStatusIds, 3008u));

  auto &equipment = registry.get<EquipmentComponent>(player);
  auto &inventory = registry.get<InventoryComponent>(player);
  inventory.items[0] = rolled;
  REQUIRE(InventorySystem::equipItem(registry, player, rolled,
                                     EquipmentSlot::MainHand));
  CapabilityAssembler::ProcessDirtyEntities(registry);

  for (const uint32_t status_id : rolledStatusIds) {
    INFO("expected capability status " << status_id);
    CHECK(HasCapabilityStatus(registry, player, status_id));
  }
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3008u));

  REQUIRE(InventorySystem::unequipItem(registry, player,
                                       EquipmentSlot::MainHand));
  CapabilityAssembler::ProcessDirtyEntities(registry);
  for (const uint32_t status_id : rolledStatusIds) {
    INFO("expected reclaimed capability status " << status_id);
    CHECK_FALSE(HasCapabilityStatus(registry, player, status_id));
  }
  CHECK(CountCapabilityStatuses(registry, player) == 0u);

  // 1009 → 3004 的确定性路径：createAffix 直接取 JSON 定义。
  const entt::entity intercept =
      CreateAffixItem(registry, 7002, static_cast<AffixType>(1009), 7);
  CHECK(ContainsStatusId(
      CollectAffixStatusIds(registry.get<ItemComponent>(intercept)), 3004u));
  inventory.items[0] = intercept;
  REQUIRE(InventorySystem::equipItem(registry, player, intercept,
                                     EquipmentSlot::MainHand));
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, player, 3004u));

  REQUIRE(InventorySystem::unequipItem(registry, player,
                                       EquipmentSlot::MainHand));
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3004u));

  // 3008 是 aura child，只允许由 3006 分发；任何传奇词缀都不得直配。
  uint32_t statusAffixCount = 0;
  for (uint32_t type = 1001; type <= 1030; ++type) {
    const Affix affix = ItemFactory::createAffix(
        static_cast<AffixType>(type), 7);
    if (!affix.status_skill_ids.empty()) {
      ++statusAffixCount;
    }
    CHECK_FALSE(ContainsStatusId(affix.status_skill_ids, 3008u));
  }
  for (uint32_t type = 1101; type <= 1120; ++type) {
    const Affix affix = ItemFactory::createAffix(
        static_cast<AffixType>(type), 7);
    if (!affix.status_skill_ids.empty()) {
      ++statusAffixCount;
    }
    CHECK_FALSE(ContainsStatusId(affix.status_skill_ids, 3008u));
  }
  CHECK(statusAffixCount == 50u);
}

TEST_CASE("[Integration] Stage4A E2E - astrolabe core 1011 grants and reclaims "
          "3027") {
  AstrolabeGraphGuard graph_guard;
  LoadStage4AData();
  REQUIRE(AstrolabeRegistry::Get().Load());

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  auto &astrolabe = registry.get<AstrolabeComponent>(player);
  astrolabe.nodePoints[1011] = 1;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, player, 3027u));

  astrolabe.nodePoints[1011] = 0;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3027u));
  CHECK(CountCapabilityStatuses(registry, player) == 0u);
}

TEST_CASE("[Integration] Stage4A E2E - astrolabe core 1032 dispatches aura child "
          "3008 every 0.6s") {
  AstrolabeGraphGuard graph_guard;
  LoadStage4AData();
  REQUIRE(AstrolabeRegistry::Get().Load());

  entt::registry registry;
  const entt::entity owner = MakePlayer(registry, 0.0f, 0.0f);
  const entt::entity ally = MakePlayer(registry, 100.0f, 0.0f);
  const entt::entity far_ally = MakePlayer(registry, 600.0f, 0.0f);
  const entt::entity enemy = MakeEnemy(registry, 80.0f, 0.0f);

  auto &astrolabe = registry.get<AstrolabeComponent>(owner);
  astrolabe.nodePoints[1032] = 1;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, owner, 3006u));

  systems::SpatialHashGrid grid(128, 128, 32.0f);
  grid.rebuild(registry.view<Position>(), registry);

  // 0.5s 内每 tick 同时推进机制与状态计时：3008 应以 0.6s 时长持续刷新。
  for (int i = 0; i < 30; ++i) {
    systems::PassiveMechanismSystem::Update(registry, kDt, &grid);
    SkillStatusService::Tick(registry, kDt);
  }

  const SkillStatusInstance *ownerAura = FindStatus(registry, owner, 3008u);
  const SkillStatusInstance *allyAura = FindStatus(registry, ally, 3008u);
  REQUIRE(ownerAura != nullptr);
  REQUIRE(allyAura != nullptr);
  CHECK(ownerAura->duration == doctest::Approx(0.6f));
  CHECK(allyAura->duration == doctest::Approx(0.6f));
  CHECK(allyAura->remaining > 0.0f);
  CHECK(FindStatus(registry, far_ally, 3008u) == nullptr);
  CHECK(FindStatus(registry, enemy, 3008u) == nullptr);
  CHECK_FALSE(HasCapabilityStatus(registry, owner, 3008u));

  // 取消节点后不再刷新，3008 在 0.6s 内自然过期。
  astrolabe.nodePoints[1032] = 0;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, owner, 3006u));

  for (int i = 0; i < 18; ++i) {
    SkillStatusService::Tick(registry, kDt);
  }
  CHECK(FindStatus(registry, ally, 3008u) != nullptr);
  for (int i = 0; i < 21; ++i) {
    SkillStatusService::Tick(registry, kDt);
  }
  CHECK(FindStatus(registry, ally, 3008u) == nullptr);
  CHECK(FindStatus(registry, owner, 3008u) == nullptr);
}

TEST_CASE("[Integration] Stage4A E2E - runeword Stealth grants 3006 and "
          "unsocket reclaims") {
  LoadStage4AData();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);

  const entt::entity armor = registry.create();
  ItemComponent armorItem;
  armorItem.id = 9001;
  armorItem.baseId = 1001;
  armorItem.type = ItemType::Armor;
  armorItem.slot = EquipmentSlot::Chest;
  armorItem.rarity = Rarity::Rare;
  armorItem.itemLevel = 60;
  armorItem.socketCount = 2;
  registry.emplace<ItemComponent>(armor, armorItem);

  const entt::entity rune_a = ItemFactory::createMaterial(registry, 3007);
  const entt::entity rune_b = ItemFactory::createMaterial(registry, 3005);
  REQUIRE(rune_a != entt::null);
  REQUIRE(rune_b != entt::null);
  REQUIRE(CraftingSystem::socketRune(registry, armor, rune_a, 0) ==
          CraftingResult::Success);
  REQUIRE(CraftingSystem::socketRune(registry, armor, rune_b, 1) ==
          CraftingResult::Success);

  auto &item = registry.get<ItemComponent>(armor);
  CHECK(item.activeRunewordId == 1u);
  bool hasStealthStatus = false;
  for (const auto &affix : item.affixes) {
    if (affix.tier == 10 && ContainsStatusId(affix.status_skill_ids, 3006u)) {
      hasStealthStatus = true;
    }
  }
  REQUIRE(hasStealthStatus);

  auto &equipment = registry.get<EquipmentComponent>(player);
  equipment.slots[static_cast<size_t>(EquipmentSlot::Chest)] = armor;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, player, 3006u));

  REQUIRE(CraftingSystem::unsocketRune(registry, armor, 0) ==
          CraftingResult::Success);
  CHECK(registry.get<ItemComponent>(armor).activeRunewordId == 0u);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3006u));

  // 空 status_skill_ids 的符文之语（Steel）不得授予任何状态。
  const entt::entity steel_armor = registry.create();
  ItemComponent steelItem;
  steelItem.id = 9002;
  steelItem.baseId = 1001;
  steelItem.type = ItemType::Armor;
  steelItem.slot = EquipmentSlot::Chest;
  steelItem.rarity = Rarity::Rare;
  steelItem.itemLevel = 60;
  RunewordSystem::applyRuneword(steelItem, 2);
  // Steel 只有普通属性词缀，不含 status_skill_ids，因此不授予任何状态。
  for (const auto &affix : steelItem.affixes) {
    CHECK(affix.status_skill_ids.empty());
  }
  CHECK(steelItem.activeRunewordId == 2u);
  registry.emplace<ItemComponent>(steel_armor, std::move(steelItem));
  equipment.slots[static_cast<size_t>(EquipmentSlot::Chest)] = steel_armor;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3006u));
  CHECK(CountCapabilityStatuses(registry, player) == 0u);
}

TEST_CASE("[Integration] Stage4A E2E - InterceptLethal long cooldown survives "
          "save and load") {
  LoadStage4AData();
  LoadAffixData();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 50.0f, 0.0f);

  const entt::entity intercept =
      CreateAffixItem(registry, 7003, static_cast<AffixType>(1009), 7);
  auto &equipment = registry.get<EquipmentComponent>(player);
  equipment.slots[static_cast<size_t>(EquipmentSlot::MainHand)] = intercept;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  REQUIRE(HasCapabilityStatus(registry, player, 3004u));

  REQUIRE(CombatSystem::EvaluateLethalProtection(registry, player, enemy));
  const auto &health = registry.get<HealthComponent>(player);
  CHECK(health.current >= 1.0f);
  CHECK(health.current < health.max); // 只保底回复，不是满血

  float remaining = 0.0f;
  REQUIRE(PersistentCooldownService::GetRemaining(
      registry, player, TriggerSourceKind::StatusSkill, 3004, 9004, remaining));
  CHECK(remaining > 119.0f);
  CHECK(remaining <= 120.0f);

  // 真实存档链路：装备侧表携带 3004，读档由能力装配重建状态与规则。
  ItemStorageService sourceStorage;
  sourceStorage.setGold(321);
  ItemInstance instance;
  instance.instanceId = 9003;
  instance.baseId = 1001;
  instance.quantity = 1;
  instance.rarity = static_cast<uint8_t>(Rarity::Legendary);
  instance.itemLevel = 60;
  const ItemHandle handle = sourceStorage.getStoreMutable().create(instance);
  REQUIRE(static_cast<bool>(handle));
  ItemSideTableData side;
  side.status_skill_ids = {3004};
  sourceStorage.getStoreMutable().setSideTable(handle, side);
  sourceStorage.setSlotHandle(
      SlotRef{ContainerKind::Equipment,
              static_cast<uint8_t>(EquipmentSlot::MainHand), 0, 0},
      handle);

  const std::string save_directory = "build/test_saves_stage4a_e2e";
  std::error_code ec;
  std::filesystem::create_directories(save_directory, ec);
  constexpr int slot = 91;
  CleanupSaveFiles(save_directory, slot);

  tf::Executor executor;
  SaveManager saveManager;
  saveManager.Initialize(&executor);
  saveManager.SetSaveDirectory(save_directory);
  saveManager.SetItemStorageService(&sourceStorage);
  auto future = saveManager.saveCharacterAsync(registry, slot);
  REQUIRE(future.valid());
  REQUIRE(future.get());

  entt::registry loadedRegistry;
  ItemStorageService loadedStorage;
  saveManager.SetItemStorageService(&loadedStorage);
  REQUIRE(saveManager.loadCharacter(loadedRegistry, slot));
  const entt::entity loadedPlayer = FindPlayer(loadedRegistry);
  REQUIRE(loadedPlayer != entt::null);

  CHECK(HasCapabilityStatus(loadedRegistry, loadedPlayer, 3004u));
  float loadedRemaining = 0.0f;
  REQUIRE(PersistentCooldownService::GetRemaining(
      loadedRegistry, loadedPlayer, TriggerSourceKind::StatusSkill, 3004, 9004,
      loadedRemaining));
  CHECK(loadedRemaining > 119.0f);
  CHECK(loadedRemaining <= 120.0f);
  CHECK(loadedRemaining <= remaining + 0.1f);

  const auto *rules =
      loadedRegistry.try_get<TriggerRuleComponent>(loadedPlayer);
  REQUIRE(rules != nullptr);
  bool foundInterceptRule = false;
  for (uint8_t i = 0; i < rules->rule_count; ++i) {
    if (rules->rules[i].rule_id == 9004 &&
        rules->rules[i].action_kind == TriggerActionKind::InterceptLethal) {
      foundInterceptRule = true;
      CHECK(rules->rules[i].current_cooldown > 0.0f);
    }
  }
  CHECK(foundInterceptRule);

  // 长冷却未走完时再次致死不得触发免死。
  const entt::entity loadedEnemy = MakeEnemy(loadedRegistry, 50.0f, 0.0f);
  CHECK_FALSE(
      CombatSystem::EvaluateLethalProtection(loadedRegistry, loadedPlayer,
                                             loadedEnemy));

  CleanupSaveFiles(save_directory, slot);
}

} // namespace NoMoreDay