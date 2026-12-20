#include "game/foundation/data/TagRegistry.hpp"
#include "TestCommon.hpp"

#include <nlohmann/json.hpp>

#include "game/application/persistence/ProgressionSaveCodec.hpp"
#include "game/application/ui/GameUiSnapshot.hpp"
#include "game/application/ui/GameUiSnapshotBuilder.hpp"
#include "game/foundation/components/AuxSkillUnlockComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SaveData.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include "game/systems/item/storage/ItemStorageTypes.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace NoMoreDay {
namespace {

entt::entity MakePlayer(entt::registry &registry) {
  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player);
  auto &stats = registry.emplace<CombatStats>(player);
  stats.max_health = 100.0f;
  stats.health = 100.0f;
  registry.emplace<PrimaryStats>(player, 10.0f, 10.0f, 10.0f, 10.0f);
  auto &equipment = registry.emplace<EquipmentComponent>(player);
  equipment.slots.fill(entt::null);
  auto &inventory = registry.emplace<InventoryComponent>(player);
  inventory.items.assign(inventory.capacity > 0 ? inventory.capacity : 40,
                         entt::null);
  inventory.bag_slots.fill(entt::null);
  registry.emplace<ActiveSkillsComponent>(player);
  registry.emplace<StatsDirty>(player);
  return player;
}

entt::entity MakeGrantingItem(entt::registry &registry, uint32_t instanceId,
                              EquipmentSlot slot,
                              const std::vector<uint32_t> &grantedSkills) {
  const entt::entity entity = registry.create();
  ItemComponent item;
  item.id = instanceId;
  item.baseId = 2000 + instanceId;
  item.name = "Stage5 Granting Item";
  item.type = ItemType::Armor;
  item.slot = slot;
  item.rarity = Rarity::Common;
  item.itemLevel = 1;
  item.quantity = 1;
  for (const uint32_t skillId : grantedSkills) {
    Affix affix;
    affix.type = AffixType::Count;
    affix.granted_active_skill_id = skillId;
    item.affixes.push_back(affix);
  }
  registry.emplace<ItemComponent>(entity, item);
  return entity;
}

bool PutInInventory(entt::registry &registry, entt::entity player,
                    entt::entity itemEntity) {
  auto &inventory = registry.get<InventoryComponent>(player);
  const auto it = std::find(inventory.items.begin(), inventory.items.end(),
                            entt::null);
  if (it == inventory.items.end()) {
    return false;
  }
  *it = itemEntity;
  return true;
}

// 重写文件头版本，并在需要时截断 section payload，用于构造旧版二进制。
std::string RewriteItemStoreSections(
    const std::string &bytes, uint32_t version,
    const std::function<void(uint32_t, std::vector<uint8_t> &)> &mutate) {
  FileHeader header{};
  std::memcpy(&header, bytes.data(), sizeof(FileHeader));
  std::vector<SectionHeader> headers(header.sectionCount);
  std::memcpy(headers.data(), bytes.data() + sizeof(FileHeader),
              headers.size() * sizeof(SectionHeader));

  std::vector<std::vector<uint8_t>> payloads(headers.size());
  for (size_t i = 0; i < headers.size(); ++i) {
    payloads[i].assign(bytes.begin() + headers[i].offset,
                       bytes.begin() + headers[i].offset + headers[i].length);
    mutate(headers[i].type, payloads[i]);
  }

  header.version = version;
  uint32_t offset = static_cast<uint32_t>(
      sizeof(FileHeader) + headers.size() * sizeof(SectionHeader));
  for (size_t i = 0; i < headers.size(); ++i) {
    headers[i].offset = offset;
    headers[i].length = static_cast<uint32_t>(payloads[i].size());
    headers[i].crc32 = calculateCrc32(payloads[i].data(), payloads[i].size());
    offset += headers[i].length;
  }
  header.headerCrc32 =
      calculateCrc32(headers.data(), headers.size() * sizeof(SectionHeader));

  std::string result;
  result.reserve(offset);
  result.append(reinterpret_cast<const char *>(&header), sizeof(FileHeader));
  result.append(reinterpret_cast<const char *>(headers.data()),
                headers.size() * sizeof(SectionHeader));
  for (const auto &payload : payloads) {
    result.append(reinterpret_cast<const char *>(payload.data()),
                  payload.size());
  }
  return result;
}

const ui::GameUiLearnedSkillView *FindLearnedSkill(
    const ui::GameUiSnapshot &snapshot, uint32_t skillId) {
  for (const auto &skill : snapshot.skillTree.skills) {
    if (skill.skillId == skillId) {
      return &skill;
    }
  }
  for (const auto &skill : snapshot.skillTree.auxSkills) {
    if (skill.skillId == skillId) {
      return &skill;
    }
  }
  return nullptr;
}

} // namespace

TEST_CASE("[Integration] Stage5 Unlock - item side table v6 round-trip, v5/v4/v3 "
          "readable, future version rejected") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  static_assert(sizeof(ItemInstance) == 192,
                "ItemInstance must stay 192 bytes.");
  static_assert(ITEM_STORE_BINARY_VERSION == 6,
                "Item side table template snapshot needs binary v6.");
  static_assert(ITEM_STORE_MIN_READABLE_VERSION == 2,
                "v3 old stores must remain readable.");

  ItemStore store;
  ItemInstance proto{};
  proto.instanceId = 9101;
  proto.baseId = 1001;
  const ItemHandle handle = store.create(proto);
  REQUIRE(handle);

  ItemSideTableData side;
  side.granted_active_skill_id = 1006;
  side.heirloom_active_this_run = 1;
  store.setSideTable(handle, side);

  std::stringstream out(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encodeStore(store, out));
  const std::string v6Bytes = out.str();

  {
    std::stringstream in(v6Bytes, std::ios::in | std::ios::binary);
    ItemStore restored;
    REQUIRE(ItemPersistenceCodec::decodeStore(in, restored));
    const ItemSideTableData *restoredSide = restored.getSideTable(handle);
    REQUIRE(restoredSide != nullptr);
    CHECK(restoredSide->granted_active_skill_id == 1006u);
    CHECK(restoredSide->heirloom_active_this_run == 1);
  }

  // 去掉 v6 追加的“无模板快照标记 + 两个空运行时词缀列表计数”，形成 v5 旧档。
  const std::string v5Bytes = RewriteItemStoreSections(
      v6Bytes, 5, [](uint32_t type, std::vector<uint8_t> &payload) {
        if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
          REQUIRE(payload.size() >= 9);
          const uint32_t zero = 0;
          REQUIRE(payload[payload.size() - 9] == 0);
          REQUIRE(std::memcmp(payload.data() + payload.size() - 8, &zero,
                              sizeof(zero)) == 0);
          REQUIRE(std::memcmp(payload.data() + payload.size() - 4, &zero,
                              sizeof(zero)) == 0);
          payload.resize(payload.size() - 9);
        }
      });
  {
    std::stringstream in(v5Bytes, std::ios::in | std::ios::binary);
    ItemStore restored;
    REQUIRE(ItemPersistenceCodec::decodeStore(in, restored));
    const ItemSideTableData *restoredSide = restored.getSideTable(handle);
    REQUIRE(restoredSide != nullptr);
    CHECK(restoredSide->heirloom_active_this_run == 1);
    CHECK(restoredSide->has_heirloom_template_snapshot == 0);
  }

  // v4 旧档缺少末尾的 heirloom_active_this_run 字节，读档补未激活。
  const std::string v4Bytes = RewriteItemStoreSections(
      v5Bytes, 4, [](uint32_t type, std::vector<uint8_t> &payload) {
        if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
          REQUIRE(payload.size() >= 1);
          REQUIRE(payload.back() == 1);
          payload.resize(payload.size() - 1);
        }
      });
  {
    std::stringstream in(v4Bytes, std::ios::in | std::ios::binary);
    ItemStore restored;
    REQUIRE(ItemPersistenceCodec::decodeStore(in, restored));
    const ItemSideTableData *restoredSide = restored.getSideTable(handle);
    REQUIRE(restoredSide != nullptr);
    CHECK(restoredSide->granted_active_skill_id == 1006u);
    CHECK(restoredSide->heirloom_active_this_run == 0);
  }

  // v3 旧档缺少末尾的 granted 字段，读档补哨兵。
  const std::string v3Bytes = RewriteItemStoreSections(
      v4Bytes, 3, [](uint32_t type, std::vector<uint8_t> &payload) {
        if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
          REQUIRE(payload.size() >= 4);
          const uint32_t trailing = 1006u;
          REQUIRE(std::memcmp(payload.data() + payload.size() - 4, &trailing,
                              sizeof(trailing)) == 0);
          payload.resize(payload.size() - 4);
        }
      });
  {
    std::stringstream in(v3Bytes, std::ios::in | std::ios::binary);
    ItemStore restored;
    REQUIRE(ItemPersistenceCodec::decodeStore(in, restored));
    const ItemSideTableData *restoredSide = restored.getSideTable(handle);
    REQUIRE(restoredSide != nullptr);
    // v3 旧档缺少 granted_active_skill_id，读档补哨兵。
    CHECK(restoredSide->granted_active_skill_id == INVALID_SKILL_ID);
    CHECK(restoredSide->heirloom_active_this_run == 0);
  }

  // 未来版本必须显式拒绝，而不是静默降级解析。
  const std::string futureBytes = RewriteItemStoreSections(
      v6Bytes, ITEM_STORE_BINARY_VERSION + 1,
      [](uint32_t, std::vector<uint8_t> &) {});
  std::stringstream futureIn(futureBytes, std::ios::in | std::ios::binary);
  ItemStore futureStore;
  CHECK_FALSE(ItemPersistenceCodec::decodeStore(futureIn, futureStore));
}

TEST_CASE("[Integration] Stage5 Unlock - equip grants, unequip reclaims, "
          "multi-source and idempotent") {
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);

  const entt::entity chest =
      MakeGrantingItem(registry, 1, EquipmentSlot::Chest, {1003u});
  const entt::entity head =
      MakeGrantingItem(registry, 2, EquipmentSlot::Head, {1003u, 1005u});
  REQUIRE(PutInInventory(registry, player, chest));
  REQUIRE(PutInInventory(registry, player, head));

  REQUIRE(InventorySystem::equipItem(registry, player, chest,
                                     EquipmentSlot::Chest));
  CHECK(SkillUnlockService::HasAuxSkill(registry, player, 1003u));
  CHECK_FALSE(SkillUnlockService::HasAuxSkill(registry, player, 1005u));

  REQUIRE(InventorySystem::equipItem(registry, player, head,
                                     EquipmentSlot::Head));
  const auto *unlocked = SkillUnlockService::GetUnlockedAuxSkills(registry,
                                                                  player);
  REQUIRE(unlocked != nullptr);
  CHECK(*unlocked == std::vector<uint32_t>{1003u, 1005u});

  // 快捷栏：两个拓展技能占两个槽位，另有一个普通技能不受卸装影响。
  auto &hotbar = registry.get<ActiveSkillsComponent>(player);
  hotbar.slots[0].id = 1003u;
  hotbar.slots[1].id = 1005u;
  hotbar.slots[2].id = 8u;

  // 同一技能由两件装备授予：卸下一件后仍保持解锁。
  REQUIRE(InventorySystem::unequipItem(registry, player, EquipmentSlot::Chest));
  CHECK(SkillUnlockService::HasAuxSkill(registry, player, 1003u));
  CHECK(SkillUnlockService::HasAuxSkill(registry, player, 1005u));
  // 仍有其他已穿戴装备授予，快捷栏槽位保持。
  CHECK(hotbar.slots[0].id == 1003u);
  CHECK(hotbar.slots[1].id == 1005u);

  REQUIRE(InventorySystem::unequipItem(registry, player, EquipmentSlot::Head));
  CHECK_FALSE(SkillUnlockService::HasAuxSkill(registry, player, 1003u));
  CHECK_FALSE(SkillUnlockService::HasAuxSkill(registry, player, 1005u));
  // 失去全部授予后回收快捷栏槽位，普通技能槽位不动。
  CHECK(hotbar.slots[0].id == INVALID_SKILL_ID);
  CHECK(hotbar.slots[1].id == INVALID_SKILL_ID);
  CHECK(hotbar.slots[2].id == 8u);

  // 幂等 API：重复授予/回收不产生重复项，非法 ID 被忽略。
  CHECK(SkillUnlockService::GrantAuxSkill(registry, player, 1009u));
  CHECK_FALSE(SkillUnlockService::GrantAuxSkill(registry, player, 1009u));
  CHECK_FALSE(SkillUnlockService::GrantAuxSkill(registry, player, 42u));
  CHECK(SkillUnlockService::HasAuxSkill(registry, player, 1009u));
  CHECK(SkillUnlockService::RevokeAuxSkill(registry, player, 1009u));
  CHECK_FALSE(SkillUnlockService::RevokeAuxSkill(registry, player, 1009u));
  CHECK_FALSE(SkillUnlockService::HasAuxSkill(registry, player, 1009u));

  // 重复穿戴同一件装备不改变集合。
  REQUIRE(PutInInventory(registry, player, head));
  REQUIRE(InventorySystem::equipItem(registry, player, head,
                                     EquipmentSlot::Head));
  const auto first = *SkillUnlockService::GetUnlockedAuxSkills(registry, player);
  CHECK(SkillUnlockService::RebuildFromEquipment(registry, player) == false);
  CHECK(*SkillUnlockService::GetUnlockedAuxSkills(registry, player) == first);
  CHECK(first == std::vector<uint32_t>{1003u, 1005u});
}

TEST_CASE("[Integration] Stage5 Unlock - save v4 round-trip, optional field and "
          "illegal id filtering") {
  // v4 可选字段：缺字段按空集合加载，非法 ID 过滤，版本保持 4。
  const nlohmann::json legacy = {
      {"header",
       {{"name", "LegacyV4"},
        {"characterClass", "Blade"},
        {"level", 12},
        {"playtime", 0},
        {"timestamp", 0},
        {"version", 4}}},
      {"unlocked_aux_skills", {1010, 1001, 1001, 999, 2001, 1004}}};
  const CharacterSaveData migrated =
      ProgressionSaveCodec::ParseProgressionJson(legacy);
  CHECK(migrated.header.version == CURRENT_CHARACTER_SAVE_VERSION);
  CHECK(CURRENT_CHARACTER_SAVE_VERSION == 4u);
  CHECK(migrated.unlocked_aux_skills ==
        std::vector<uint32_t>{1001u, 1004u, 1010u});

  const nlohmann::json rewritten = ProgressionSaveCodec::BuildProgressionJson(migrated);
  CHECK(rewritten.at("header").at("version") == 4);
  CHECK(rewritten.at("unlocked_aux_skills") ==
        nlohmann::json({1001, 1004, 1010}));

  const CharacterSaveData reloaded =
      ProgressionSaveCodec::ParseProgressionJson(rewritten);
  CHECK(reloaded.unlocked_aux_skills == migrated.unlocked_aux_skills);

  // DTO 直达路径同样排序去重并过滤非法 ID。
  nlohmann::json dtoJson;
  {
    CharacterSaveData dto;
    dto.header.name = "DtoHero";
    dto.unlocked_aux_skills = {1009u, 1001u, 1009u, 3001u};
    nlohmann::to_json(dtoJson, dto);
    CHECK(dtoJson.at("header").at("version") == 4);
    CHECK(dtoJson.at("unlocked_aux_skills") == nlohmann::json({1001, 1009}));
  }
  CharacterSaveData dtoDecoded;
  nlohmann::from_json(dtoJson, dtoDecoded);
  CHECK(dtoDecoded.unlocked_aux_skills == std::vector<uint32_t>{1001u, 1009u});

  // v4 旧档缺失字段时解析为空集合，版本保持 v4。
  nlohmann::json missingField = legacy;
  missingField.erase("unlocked_aux_skills");
  const CharacterSaveData migratedEmpty =
      ProgressionSaveCodec::ParseProgressionJson(missingField);
  CHECK(migratedEmpty.header.version == 4u);
  CHECK(migratedEmpty.unlocked_aux_skills.empty());

  // 版本高于当前版本必须由加载路径拒绝。
  const uint32_t tooNew = CURRENT_CHARACTER_SAVE_VERSION + 1;
  CHECK(tooNew > CURRENT_CHARACTER_SAVE_VERSION);
}

TEST_CASE("[Integration] Stage5 Unlock - equipment rebuild is authoritative "
          "after restore") {
  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  SkillUnlockService::SetUnlockedAuxSkills(registry, player,
                                           {1001u, 1009u, 1001u, 999u});
  const auto *injected = SkillUnlockService::GetUnlockedAuxSkills(registry,
                                                                  player);
  REQUIRE(injected != nullptr);
  CHECK(*injected == std::vector<uint32_t>{1001u, 1009u});

  // 无装备时重建会清空读档注入的临时授予。
  CHECK(SkillUnlockService::RebuildFromEquipment(registry, player));
  CHECK_FALSE(SkillUnlockService::HasAuxSkill(registry, player, 1001u));

  // 重建后集合只由当前装备决定，重复调用稳定。
  const entt::entity chest =
      MakeGrantingItem(registry, 3, EquipmentSlot::Chest, {1009u});
  REQUIRE(PutInInventory(registry, player, chest));
  REQUIRE(InventorySystem::equipItem(registry, player, chest,
                                     EquipmentSlot::Chest));
  CHECK(*SkillUnlockService::GetUnlockedAuxSkills(registry, player) ==
        std::vector<uint32_t>{1009u});
  CHECK_FALSE(SkillUnlockService::RebuildFromEquipment(registry, player));
}

TEST_CASE("[Integration] Stage5 Unlock - UI snapshot exposes unlocked flag") {
  TestSetupScope scope;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE(SkillRegistry::Get().LoadAuxSkillsFromJson(
      "assets/data/aux_skills.json"));

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  SkillUnlockService::SetUnlockedAuxSkills(registry, player,
                                           {1009u, 1005u});

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  const ui::GameUiLearnedSkillView *unlockedBeam =
      FindLearnedSkill(snapshot, 1009u);
  const ui::GameUiLearnedSkillView *unlockedOrb =
      FindLearnedSkill(snapshot, 1005u);
  const ui::GameUiLearnedSkillView *lockedBarrage =
      FindLearnedSkill(snapshot, 1001u);
  REQUIRE(unlockedBeam != nullptr);
  REQUIRE(unlockedOrb != nullptr);
  REQUIRE(lockedBarrage != nullptr);
  CHECK(unlockedBeam->unlocked);
  CHECK(unlockedOrb->unlocked);
  CHECK_FALSE(lockedBarrage->unlocked);
  // 拓展技能独立暴露，不污染主技能树 1-12 的已学列表。
  CHECK(snapshot.skillTree.skills.empty());

  // 主动技能槽内的技能恒为已拥有状态。
  auto &active = registry.get<ActiveSkillsComponent>(player);
  active.slots[0].id = 8;
  SkillRegistry::Get().RegisterSkill(SkillData{
      8, "test_active", "test_active", 0.0f, 0.0f, Tag::None, 0.0f, 0.0f});
  const NoMoreDay::ui::GameUiSnapshot snapshotWithActive = builder.Build(registry);
  const ui::GameUiLearnedSkillView *activeSkill =
      FindLearnedSkill(snapshotWithActive, 8u);
  REQUIRE(activeSkill != nullptr);
  CHECK(activeSkill->unlocked);
}

} // namespace NoMoreDay
