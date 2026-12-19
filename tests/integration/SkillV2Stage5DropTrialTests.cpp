#include "TestCommon.hpp"

#include "game/application/persistence/SaveManager.hpp"
#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/foundation/components/AuxSkillUnlockComponent.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SkillScrollRegistry.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "game/foundation/data/TalentData.hpp"
#include "game/systems/item/DropSystem.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/SkillScrollItem.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"
#include "game/systems/skill/SkillTrialService.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <vector>
#include "game/foundation/components/skill/SkillIds.hpp"

namespace NoMoreDay {
namespace {

entt::entity MakePlayer(entt::registry &registry, float x = 0.0f,
                        float y = 0.0f) {
  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, x, y);
  auto &stats = registry.emplace<CombatStats>(player);
  stats.max_health = 1000.0f;
  stats.health = 1000.0f;
  auto &health = registry.emplace<HealthComponent>(player);
  health.max = 1000.0f;
  health.current = 1000.0f;
  registry.emplace<InventoryComponent>(player);
  registry.emplace<EquipmentComponent>(player);
  registry.emplace<AuxSkillUnlockComponent>(player);
  return player;
}

entt::entity MakeEnemy(entt::registry &registry,
                       EnemyRarityComponent::Rarity rarity, float x = 40.0f,
                       float y = 0.0f) {
  const entt::entity enemy = registry.create();
  registry.emplace<Position>(enemy, x, y);
  registry.emplace<EnemyRarityComponent>(enemy, rarity);
  return enemy;
}

void InitDropTest() {
  REQUIRE(data::SkillScrollRegistry::Get().LoadFromJson(
      "assets/data/skill_scrolls.json"));
  DropSystem::Shutdown();
  DropSystem::ClearTestOverrides();
  DropSystem::ResetPityForTests();
  REQUIRE(DropSystem::LoadSkillScrollDropConfig(
      "assets/data/skill_scroll_drops.json"));
  DropSystem::Init();
}

void FinishDropTest() {
  DropSystem::Shutdown();
  DropSystem::ClearTestOverrides();
  DropSystem::ResetPityForTests();
}

void KillEnemy(entt::registry &registry, entt::entity player,
               entt::entity enemy) {
  CombatEvent evt;
  evt.type = CombatEventType::OnKill;
  evt.source = player;
  evt.target = enemy;
  CombatEventDispatcher::Dispatch(registry, evt);
  DropSystem::update(registry, 1);
}

int CountScrollDrops(entt::registry &registry) {
  int count = 0;
  for (const entt::entity item :
       registry.view<ItemComponent, LootTag>()) {
    if (IsSkillScrollItem(registry.get<ItemComponent>(item))) {
      ++count;
    }
  }
  return count;
}

} // namespace

TEST_CASE("[Integration] Stage5 - 精英卷轴概率 0 不掉、1 必掉且单次至多一张") {
  InitDropTest();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy =
      MakeEnemy(registry, EnemyRarityComponent::ELITE);

  DropSystem::SetRngForTests([] { return 0.42; });
  DropSystem::SetDropChancesForTests(0.0f, 0.0f);
  DropSystem::SetPityForTests(0, 0);
  KillEnemy(registry, player, enemy);
  CHECK(CountScrollDrops(registry) == 0);

  DropSystem::SetDropChancesForTests(1.0f, 1.0f);
  KillEnemy(registry, player, enemy);
  CHECK(CountScrollDrops(registry) == 1);
  CHECK(DropSystem::GetLastSpawnedScrollIdForTests() >= 1001);
  CHECK(DropSystem::GetLastSpawnedScrollIdForTests() <= 1010);

  FinishDropTest();
}

TEST_CASE("[Integration] Stage5 - 首领必掉卷轴并跳过非精英目标") {
  InitDropTest();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity boss = MakeEnemy(registry, EnemyRarityComponent::BOSS);
  const entt::entity champion =
      MakeEnemy(registry, EnemyRarityComponent::CHAMPION, 80.0f, 0.0f);

  DropSystem::SetDropChancesForTests(1.0f, 1.0f);
  DropSystem::SetPityForTests(0, 0);
  KillEnemy(registry, player, boss);
  CHECK(CountScrollDrops(registry) == 1);

  KillEnemy(registry, player, champion);
  CHECK(CountScrollDrops(registry) == 1);

  FinishDropTest();
}

TEST_CASE("[Integration] Stage5 - 精英连续 5 次未出后第 6 次保底并清零") {
  InitDropTest();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy =
      MakeEnemy(registry, EnemyRarityComponent::ELITE);

  DropSystem::SetRngForTests([] { return 0.999; });
  DropSystem::SetDropChancesForTests(0.0f, 0.0f);
  DropSystem::SetPityForTests(5, 0);
  for (int i = 0; i < 5; ++i) {
    KillEnemy(registry, player, enemy);
    CHECK(CountScrollDrops(registry) == 0);
  }
  CHECK(DropSystem::GetPityMissesForTests(player, false) == 5);

  KillEnemy(registry, player, enemy);
  CHECK(CountScrollDrops(registry) == 1);
  CHECK(DropSystem::GetPityMissesForTests(player, false) == 0);

  FinishDropTest();
}

TEST_CASE("[Integration] Stage5 - 首领连续 3 次未出后第 4 次保底并清零") {
  InitDropTest();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity boss = MakeEnemy(registry, EnemyRarityComponent::BOSS);

  DropSystem::SetRngForTests([] { return 0.999; });
  DropSystem::SetDropChancesForTests(0.0f, 0.0f);
  DropSystem::SetPityForTests(0, 3);
  for (int i = 0; i < 3; ++i) {
    KillEnemy(registry, player, boss);
    CHECK(CountScrollDrops(registry) == 0);
  }
  CHECK(DropSystem::GetPityMissesForTests(player, true) == 3);

  KillEnemy(registry, player, boss);
  CHECK(CountScrollDrops(registry) == 1);
  CHECK(DropSystem::GetPityMissesForTests(player, true) == 0);

  FinishDropTest();
}

TEST_CASE("[Integration] Stage5 - 卷轴掉落可拾取且使用后持久解锁") {
  InitDropTest();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy =
      MakeEnemy(registry, EnemyRarityComponent::ELITE);

  DropSystem::SetRngForTests([] { return 0.3; });
  DropSystem::SetDropChancesForTests(1.0f, 1.0f);
  DropSystem::SetPityForTests(0, 0);
  KillEnemy(registry, player, enemy);
  REQUIRE(CountScrollDrops(registry) == 1);

  entt::entity scrollEntity = entt::null;
  for (const entt::entity item : registry.view<ItemComponent>()) {
    if (IsSkillScrollItem(registry.get<ItemComponent>(item))) {
      scrollEntity = item;
      break;
    }
  }
  REQUIRE(scrollEntity != entt::null);

  const auto &scroll = registry.get<ItemComponent>(scrollEntity);
  const uint32_t skillId = scroll.granted_active_skill_id;
  REQUIRE(SkillUnlockService::IsValidAuxSkillId(skillId));

  REQUIRE(InventorySystem::pickUpItem(registry, player, scrollEntity));
  REQUIRE(registry.valid(scrollEntity));
  CHECK_FALSE(SkillUnlockService::HasPersistentAuxSkill(registry, player,
                                                        skillId));

  REQUIRE(InventorySystem::useItem(registry, player, scrollEntity));
  CHECK(SkillUnlockService::HasPersistentAuxSkill(registry, player, skillId));
  CHECK_FALSE(registry.valid(scrollEntity));

  FinishDropTest();
}

TEST_CASE("[Integration] Stage5 - 重复卷轴返 50% 金币并消耗") {
  InitDropTest();
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  auto &inventory = registry.get<InventoryComponent>(player);
  inventory.gold = 100;

  const auto *scroll = data::SkillScrollRegistry::Get().GetScrollById(1001);
  REQUIRE(scroll != nullptr);
  REQUIRE(SkillUnlockService::GrantPersistentAuxSkill(registry, player,
                                                      scroll->skill_id));

  const entt::entity item = InventorySystem::createItem(
      registry, MakeSkillScrollItemComponent(*scroll), 10.0f, 10.0f);
  REQUIRE(item != entt::null);
  REQUIRE(InventorySystem::pickUpItem(registry, player, item));

  REQUIRE(InventorySystem::useItem(registry, player, item));
  CHECK(inventory.gold == 100 + scroll->RefundPrice());
  CHECK(inventory.gold == 100 + scroll->price / 2);
  CHECK_FALSE(registry.valid(item));
  CHECK(SkillUnlockService::HasPersistentAuxSkill(registry, player,
                                                  scroll->skill_id));

  FinishDropTest();
}

TEST_CASE("[Integration] Stage5 - 卷轴技能 id 经存储编解码往返保留") {
  REQUIRE(data::SkillScrollRegistry::Get().LoadFromJson(
      "assets/data/skill_scrolls.json"));
  const auto *scroll = data::SkillScrollRegistry::Get().GetScrollById(1001);
  REQUIRE(scroll != nullptr);

  ItemStorageService source;
  ItemInstance instance{};
  instance.baseId = scroll->id;
  instance.quantity = 1;
  instance.itemLevel = 1;
  const ItemHandle handle = source.getStoreMutable().create(instance);
  ItemSideTableData sideTable;
  sideTable.setGrantedActiveSkillId(scroll->skill_id);
  source.getStoreMutable().setSideTable(handle, sideTable);

  std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encodeStore(source.getStore(), stream));

  ItemStorageService restored;
  stream.seekg(0, std::ios::beg);
  REQUIRE(
      ItemPersistenceCodec::decodeStore(stream, restored.getStoreMutable()));
  const ItemInstance *decoded = restored.getStore().get(handle);
  REQUIRE(decoded != nullptr);
  const ItemSideTableData *decodedSide =
      restored.getStore().getSideTable(handle);
  REQUIRE(decodedSide != nullptr);
  CHECK(decoded->baseId == scroll->id);
  CHECK(decodedSide->granted_active_skill_id == scroll->skill_id);
}

TEST_CASE("[Integration] Stage5 - 训练木桩试用全解锁且不写持久集合") {
  REQUIRE(data::SkillScrollRegistry::Get().LoadFromJson(
      "assets/data/skill_scrolls.json"));

  entt::registry registry;
  const entt::entity player = MakePlayer(registry, 100.0f, 100.0f);
  const entt::entity dummy = registry.create();
  registry.emplace<Position>(dummy, 150.0f, 100.0f);
  registry.emplace<TrainingDummyTag>(dummy);

  REQUIRE(SkillTrialService::StartTrialForDummy(registry, dummy));
  REQUIRE(SkillTrialService::IsTrialActive(registry, player));

  for (const auto &scroll :
       data::SkillScrollRegistry::Get().GetAllScrolls()) {
    CHECK(SkillUnlockService::HasAuxSkill(registry, player, scroll.skill_id));
  }
  const auto &unlocks = registry.get<AuxSkillUnlockComponent>(player);
  CHECK(unlocks.persistent_unlocked.empty());
  CHECK(unlocks.equipment_granted.empty());
  CHECK_FALSE(unlocks.persistent_dirty);

  SaveManager saveManager;
  const CharacterSaveData snapshot = saveManager.createSnapshot(registry);
  CHECK(snapshot.unlocked_aux_skills.empty());

  registry.get<Position>(player).x = 1000.0f;
  SkillTrialService::Update(registry);
  CHECK_FALSE(SkillTrialService::IsTrialActive(registry, player));
  for (const auto &scroll :
       data::SkillScrollRegistry::Get().GetAllScrolls()) {
    CHECK_FALSE(
        SkillUnlockService::HasAuxSkill(registry, player, scroll.skill_id));
  }
  CHECK(registry.get<AuxSkillUnlockComponent>(player)
            .persistent_unlocked.empty());
}

TEST_CASE("[Integration] Stage5 - 训练假人销毁/死亡时试用还原") {
  REQUIRE(data::SkillScrollRegistry::Get().LoadFromJson(
      "assets/data/skill_scrolls.json"));

  entt::registry registry;
  const entt::entity player = MakePlayer(registry, 100.0f, 100.0f);
  const entt::entity dummy = registry.create();
  registry.emplace<Position>(dummy, 150.0f, 100.0f);
  registry.emplace<TrainingDummyTag>(dummy);
  REQUIRE(SkillTrialService::StartTrialForDummy(registry, dummy));
  REQUIRE(SkillTrialService::IsTrialActive(registry, player));

  // 切图/重置销毁木桩：下一次更新立即还原。
  registry.destroy(dummy);
  SkillTrialService::Update(registry);
  CHECK_FALSE(SkillTrialService::IsTrialActive(registry, player));
  CHECK_FALSE(SkillUnlockService::HasAuxSkill(registry, player, 1001));

  const entt::entity dummy2 = registry.create();
  registry.emplace<Position>(dummy2, 150.0f, 100.0f);
  registry.emplace<TrainingDummyTag>(dummy2);
  REQUIRE(SkillTrialService::StartTrialForDummy(registry, dummy2));
  registry.get<CombatStats>(player).health = 0.0f;
  SkillTrialService::Update(registry);
  CHECK_FALSE(SkillTrialService::IsTrialActive(registry, player));
  CHECK(registry.get<AuxSkillUnlockComponent>(player)
            .persistent_unlocked.empty());
}

namespace {

// B-01 测试用掉落池：只掉单件装备，避免金币/材料混入断言。
constexpr uint32_t kLegendaryAffixTestPoolId = 9101;

void EnsureLegendaryAffixTestPool() {
  LootPool pool;
  pool.id = kLegendaryAffixTestPoolId;
  pool.name = "LegendaryAffixTestPool";
  LootEntry entry{};
  entry.type = LootEntryType::Item;
  entry.id = 0;
  entry.minAmount = 1;
  entry.maxAmount = 1;
  entry.weight = 1.0f;
  pool.entries.push_back(entry);
  ItemFactory::addLootPool(kLegendaryAffixTestPoolId, pool);
}

// 清理此前用例可能残留在待处理队列中的掉落请求，避免污染本用例统计。
void DrainStalePendingDropsForTest() {
  entt::registry scratch;
  for (int i = 0; i < 8; ++i) {
    DropSystem::update(scratch, 1);
    scratch.clear();
  }
}

// 击杀一个指定稀有度敌人并推进掉落系统，返回本次新生成的装备实体。
// BOSS 会增加掉落表投掷次数，因此一次击杀可能产出多件装备。
std::vector<entt::entity>
KillForEquipmentDrops(entt::registry &registry, entt::entity killer,
                      EnemyRarityComponent::Rarity rarity, int areaLevel) {
  std::vector<entt::entity> before;
  for (const entt::entity entity : registry.view<ItemComponent>()) {
    before.push_back(entity);
  }

  const entt::entity victim = registry.create();
  registry.emplace<Position>(victim, 40.0f, 0.0f);
  registry.emplace<EnemyRarityComponent>(victim, rarity);
  registry.emplace<DropTableComponent>(victim, kLegendaryAffixTestPoolId, 1.0f,
                                       1, 1);
  registry.emplace<KilledTag>(victim, killer);
  DropSystem::update(registry, areaLevel);

  std::vector<entt::entity> dropped;
  for (const entt::entity entity : registry.view<ItemComponent>()) {
    if (std::find(before.begin(), before.end(), entity) == before.end()) {
      dropped.push_back(entity);
    }
  }
  return dropped;
}

// 统计一件物品上的传奇词缀数量，并校验词缀确实携带效果载荷。
int CountLegendaryAffixesWithEffect(const ItemComponent &item) {
  int count = 0;
  for (const auto &affix : item.affixes) {
    if (!ItemFactory::IsLegendaryAffixType(affix.type)) {
      continue;
    }
    ++count;
    CHECK(affix.isLegendary);
    const bool hasPayload = !affix.modifier_record_ids.empty() ||
                            !affix.status_skill_ids.empty() ||
                            affix.granted_active_skill_id != INVALID_SKILL_ID;
    CHECK(hasPayload);
  }
  return count;
}

} // namespace

TEST_CASE("[Integration] B-01 Boss 传奇掉落生成传奇词缀并按主修职业过滤") {
  TestSetupScope scope;
  InitDropTest();
  EnsureLegendaryAffixTestPool();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  // 极高 MF 使品质判定必定落在传奇，测试关注词缀出口而非运气。
  registry.get<CombatStats>(player).magic_find = 10000.0f;
  auto &astrolabe = registry.emplace<AstrolabeComponent>(player);
  astrolabe.mainProfession = static_cast<int>(ProfessionID::BladeAscendant);

  constexpr int kKills = 64;
  std::vector<entt::entity> drops;
  for (int i = 0; i < kKills; ++i) {
    for (const entt::entity item : KillForEquipmentDrops(
             registry, player, EnemyRarityComponent::BOSS, 60)) {
      drops.push_back(item);
    }
  }
  REQUIRE(drops.size() >= static_cast<size_t>(kKills));

  int classAffixHits = 0;
  for (const entt::entity entity : drops) {
    const auto &item = registry.get<ItemComponent>(entity);
    REQUIRE(item.rarity == Rarity::Legendary);
    CHECK(CountLegendaryAffixesWithEffect(item) == 1);
    for (const auto &affix : item.affixes) {
      if (ItemFactory::IsLegendaryAffixType(affix.type) &&
          static_cast<uint32_t>(affix.type) >= 1100u) {
        ++classAffixHits;
      }
    }
  }
  // 职业掩码生效：应出现职业限定（1101..1120）词缀
  CHECK(classAffixHits > 0);

  FinishDropTest();
}

TEST_CASE("[Integration] B-01 无星盘时传奇掉落只生成通用词缀") {
  TestSetupScope scope;
  InitDropTest();
  EnsureLegendaryAffixTestPool();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  registry.get<CombatStats>(player).magic_find = 10000.0f;

  constexpr int kKills = 32;
  std::vector<entt::entity> drops;
  for (int i = 0; i < kKills; ++i) {
    for (const entt::entity item : KillForEquipmentDrops(
             registry, player, EnemyRarityComponent::BOSS, 60)) {
      drops.push_back(item);
    }
  }
  REQUIRE(drops.size() >= static_cast<size_t>(kKills));

  for (const entt::entity entity : drops) {
    const auto &item = registry.get<ItemComponent>(entity);
    REQUIRE(item.rarity == Rarity::Legendary);
    CHECK(CountLegendaryAffixesWithEffect(item) == 1);
    for (const auto &affix : item.affixes) {
      if (ItemFactory::IsLegendaryAffixType(affix.type)) {
        // 掩码为 0 时不允许掉落职业限定词缀
        CHECK(static_cast<uint32_t>(affix.type) < 1100u);
      }
    }
  }

  FinishDropTest();
}

TEST_CASE("[Integration] B-01 普通品质掉落不附加传奇词缀") {
  TestSetupScope scope;
  InitDropTest();
  EnsureLegendaryAffixTestPool();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  registry.get<CombatStats>(player).magic_find = -10000.0f;

  constexpr int kKills = 16;
  int itemCount = 0;
  for (int i = 0; i < kKills; ++i) {
    for (const entt::entity entity : KillForEquipmentDrops(
             registry, player, EnemyRarityComponent::BOSS, 10)) {
      const auto &item = registry.get<ItemComponent>(entity);
      CHECK(item.rarity == Rarity::Common);
      CHECK(CountLegendaryAffixesWithEffect(item) == 0);
      ++itemCount;
    }
  }
  CHECK(itemCount >= kKills);

  FinishDropTest();
}

} // namespace NoMoreDay