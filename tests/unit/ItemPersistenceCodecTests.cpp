#include "game/foundation/data/TagRegistry.hpp"
#include "TestCommon.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <functional>
#include <sstream>
#include <string>
#include <vector>
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"

using namespace NoMoreDay;

// 物品二进制 v6：在 v5 基础上新增传家宝模板快照与运行时词缀，同时保持读取 v2-v5 旧档。
static_assert(ITEM_STORE_BINARY_VERSION == 6, "Item store binary version must be 6.");
static_assert(ITEM_STORE_MIN_READABLE_VERSION == 2,
              "Item store must keep reading v2 saves.");

TEST_CASE("[Unit] ItemPersistenceCodec - CRC32 Calculation") {
  SUBCASE("Null and empty data") {
    CHECK(calculateCrc32(nullptr, 0) == 0);
    const char empty[] = "";
    CHECK(calculateCrc32(empty, 0) == 0);
  }

  SUBCASE("Standard IEEE 802.3 test vectors") {
    // "123456789" -> 0xCBF43926 (标准测试向量)
    const char testStr[] = "123456789";
    const uint32_t crc = calculateCrc32(testStr, 9);
    CHECK(crc == 0xCBF43926u);
  }

  SUBCASE("Deterministic consistency") {
    const std::string text = "NoMoreDay Storage Persistence Engine";
    const uint32_t crc1 = calculateCrc32(text.data(), text.size());
    const uint32_t crc2 = calculateCrc32(text.data(), text.size());
    CHECK(crc1 == crc2);
    CHECK(crc1 != 0);
  }
}

TEST_CASE("[Unit] ItemPersistenceCodec - Round-Trip Full Service") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService service;

  // 1. 构造符文子物品
  ItemInstance runeProto{};
  runeProto.instanceId = 10001;
  runeProto.baseId = 10001;
  runeProto.quantity = 1;
  runeProto.itemLevel = 10;
  runeProto.rarity = 3;
  const ItemHandle runeHandle = service.getStoreMutable().create(runeProto);
  REQUIRE(runeHandle);

  // 2. 构造带孔武器并镶嵌符文
  ItemInstance weaponProto{};
  weaponProto.instanceId = 20001;
  weaponProto.baseId = 1001; // 锈蚀铁剑
  weaponProto.quantity = 1;
  weaponProto.itemLevel = 25;
  weaponProto.rarity = 4; // Legendary
  weaponProto.setLocked(true);
  weaponProto.socketCount = 3;
  weaponProto.sockets[0] = runeHandle;
  weaponProto.activeRunewordId = 777;
  weaponProto.attack = 45.5f;
  weaponProto.defense = 0.0f;
  weaponProto.value = 120.0f;
  weaponProto.affixCount = 3;
  weaponProto.affixes[0] = CompactAffix{AffixType::Strength, 3, true, 20.0f};
  weaponProto.affixes[1] = CompactAffix{AffixType::CritChance, 2, false, 8.5f};
  weaponProto.affixes[2] = CompactAffix{AffixType::FlatPhysicalDamage, 4, true, 15.0f};
  const ItemHandle weaponHandle = service.getStoreMutable().create(weaponProto);
  REQUIRE(weaponHandle);

  // 附加旁表数据给武器
  ItemSideTableData sideData;
  StatConversion conv;
  conv.source = StatType::PhysicalDamage;
  conv.target = StatType::FireDamage;
  conv.ratio = 0.5f;
  conv.required_tags = Tag::Melee;
  sideData.conversions.push_back(conv);

  DamageModifier mod;
  mod.source_tag = Tag::Physical;
  mod.target_tag = Tag::Fire;
  mod.value = 10.0f;
  mod.type = ModifierType::Flat;
  sideData.damage_modifiers.push_back(mod);

  ItemSkillModifier skillMod;
  skillMod.target_skill_id = 8;
  skillMod.flat_cooldown_delta = 1.5f;
  skillMod.mana_cost_delta = -10.0f;
  skillMod.extra_projectiles = 2;
  skillMod.area_radius_mult = 1.25f;
  skillMod.convert_from = Tag::Physical;
  skillMod.convert_to = Tag::Lightning;
  skillMod.conversion_ratio = 0.5f;
  skillMod.inject_ailment_id = 1001;
  skillMod.inject_ailment_chance = 0.35f;
  sideData.skill_modifiers.push_back(skillMod);

  service.getStoreMutable().setSideTable(weaponHandle, sideData);

  // 3. 构造装备与背包物品
  ItemInstance armorProto{};
  armorProto.instanceId = 30001;
  armorProto.baseId = 2011; // 破旧法袍
  armorProto.quantity = 1;
  armorProto.itemLevel = 15;
  armorProto.rarity = 2;
  armorProto.defense = 30.0f;
  const ItemHandle armorHandle = service.getStoreMutable().create(armorProto);

  ItemInstance bagProto{};
  bagProto.instanceId = 40001;
  bagProto.baseId = 5001; // 粗布背包
  bagProto.quantity = 1;
  const ItemHandle bagHandle = service.getStoreMutable().create(bagProto);

  // 4. 将物品放入各个容器
  // Inventory 槽位 0 和 5
  CHECK(service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, weaponHandle));
  CHECK(service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 5}, armorHandle));

  // Equipment MainHand (0) 和 Chest (3)
  CHECK(service.setSlotHandle(SlotRef{ContainerKind::Equipment, static_cast<uint8_t>(EquipmentSlot::MainHand), 0, 0}, weaponHandle));
  CHECK(service.setSlotHandle(SlotRef{ContainerKind::Equipment, static_cast<uint8_t>(EquipmentSlot::Chest), 0, 0}, armorHandle));

  // BagSlots 槽位 0
  CHECK(service.setSlotHandle(SlotRef{ContainerKind::BagSlots, 0, 0, 0}, bagHandle));

  // PersonalStash: 解锁 3 页，在第 0 页槽 10 与第 2 页槽 20 放置物品
  service.setUnlockedPages(ContainerKind::PersonalStash, 3);
  service.setPersonalStashMeta({
      StashTabMeta{"Weapon Tab", 1, 101, 0xFF0000FF},
      StashTabMeta{"Armor Tab", 2, 102, 0x00FF00FF},
      StashTabMeta{"Misc Tab", 0, 103, 0x0000FFFF}
  });
  CHECK(service.setSlotHandle(SlotRef{ContainerKind::PersonalStash, 0, 0, 10}, weaponHandle));
  CHECK(service.setSlotHandle(SlotRef{ContainerKind::PersonalStash, 0, 2, 20}, armorHandle));

  // SharedStash: 解锁 2 页，在第 1 页槽 5 放置物品
  service.setUnlockedPages(ContainerKind::SharedStash, 2);
  service.setSharedStashMeta({
      StashTabMeta{"Shared General", 0, 201, 0xAA00AAFF},
      StashTabMeta{"Shared Rare", 1, 202, 0x00AAAAFF}
  });
  CHECK(service.setSlotHandle(SlotRef{ContainerKind::SharedStash, 0, 1, 5}, armorHandle));

  // HeirloomVault: 槽位 2
  CHECK(service.setSlotHandle(SlotRef{ContainerKind::HeirloomVault, 0, 0, 2}, weaponHandle));

  // 材料银行
  service.addMaterial(101, 50);
  service.addMaterial(102, 100);
  service.addMaterial(205, 5);

  // 金币与实例计数
  service.setGold(88888);
  service.setNextInstanceId(99999);

  // ProgressionData 字符串
  const std::string originalProgression = "{\"character_level\":50,\"astrolabe_nodes\":[1,2,7,12]}";

  // 5. 编码为二进制
  std::stringstream binaryStream(std::ios::in | std::ios::out | std::ios::binary);
  const bool encodeSuccess = ItemPersistenceCodec::encode(
      service, binaryStream, nullptr, ContainerDirtyFlags::All, originalProgression);
  REQUIRE(encodeSuccess);

  // 6. 解码到新的 ItemStorageService
  ItemStorageService restoredService;
  std::string restoredProgression;
  binaryStream.seekg(0, std::ios::beg);
  const bool decodeSuccess = ItemPersistenceCodec::decode(
      binaryStream, restoredService, &restoredProgression);
  REQUIRE(decodeSuccess);

  // 7. 深度断言
  CHECK(restoredProgression == originalProgression);
  CHECK(restoredService.getGold() == 88888);
  CHECK(restoredService.getNextInstanceId() == 99999);
  CHECK(restoredService.getUnlockedPages(ContainerKind::PersonalStash) == 3);
  // 仓库元数据断言
  const auto &pMetas = restoredService.getPersonalStashMeta();
  REQUIRE(pMetas.size() == 3);
  CHECK(pMetas[0].name == "Weapon Tab");
  CHECK(pMetas[0].type == 1);
  CHECK(pMetas[0].iconId == 101);
  CHECK(pMetas[0].color == 0xFF0000FF);
  CHECK(pMetas[1].name == "Armor Tab");
  CHECK(pMetas[2].name == "Misc Tab");

  const auto &sMetas = restoredService.getSharedStashMeta();
  REQUIRE(sMetas.size() == 2);
  CHECK(sMetas[0].name == "Shared General");
  CHECK(sMetas[0].iconId == 201);
  CHECK(sMetas[1].name == "Shared Rare");
  CHECK(sMetas[1].color == 0x00AAAAFF);

  // 材料断言
  CHECK(restoredService.getMaterialCount(101) == 50);
  CHECK(restoredService.getMaterialCount(102) == 100);
  CHECK(restoredService.getMaterialCount(205) == 5);

  // 槽位断言
  const ItemHandle restoredWeaponH =
      restoredService.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0});
  REQUIRE(restoredWeaponH);
  CHECK(restoredWeaponH.index == weaponHandle.index);
  CHECK(restoredWeaponH.gen == weaponHandle.gen);

  const ItemInstance *restoredWeapon =
      restoredService.getStore().get(restoredWeaponH);
  REQUIRE(restoredWeapon != nullptr);
  CHECK(restoredWeapon->instanceId == 20001);
  CHECK(restoredWeapon->baseId == 1001);
  CHECK(restoredWeapon->isLocked() == true);
  CHECK(restoredWeapon->socketCount == 3);
  CHECK(restoredWeapon->activeRunewordId == 777);
  CHECK(restoredWeapon->attack == doctest::Approx(45.5f));
  CHECK(restoredWeapon->affixCount == 3);
  CHECK(restoredWeapon->affixes[0].type == AffixType::Strength);
  CHECK(restoredWeapon->affixes[0].value == doctest::Approx(20.0f));
  CHECK(restoredWeapon->affixes[1].type == AffixType::CritChance);
  CHECK(restoredWeapon->affixes[2].type == AffixType::FlatPhysicalDamage);

  // 镶嵌符文断言
  const ItemHandle restoredRuneH = restoredWeapon->sockets[0];
  REQUIRE(restoredRuneH);
  CHECK(restoredRuneH.index == runeHandle.index);
  CHECK(restoredRuneH.gen == runeHandle.gen);
  const ItemInstance *restoredRune =
      restoredService.getStore().get(restoredRuneH);
  REQUIRE(restoredRune != nullptr);
  CHECK(restoredRune->instanceId == 10001);
  CHECK(restoredRune->baseId == 10001);

  // 旁表断言
  const auto *side = restoredService.getStore().getSideTable(restoredWeaponH);
  REQUIRE(side != nullptr);
  REQUIRE(side->conversions.size() == 1);
  CHECK(side->conversions[0].source == StatType::PhysicalDamage);
  CHECK(side->conversions[0].target == StatType::FireDamage);
  CHECK(side->conversions[0].ratio == doctest::Approx(0.5f));
  CHECK(side->conversions[0].required_tags == Tag::Melee);
  REQUIRE(side->damage_modifiers.size() == 1);
  CHECK(side->damage_modifiers[0].source_tag == Tag::Physical);
  CHECK(side->damage_modifiers[0].target_tag == Tag::Fire);
  CHECK(side->damage_modifiers[0].value == doctest::Approx(10.0f));
  CHECK(side->damage_modifiers[0].type == ModifierType::Flat);
  REQUIRE(side->skill_modifiers.size() == 1);
  CHECK(side->skill_modifiers[0].target_skill_id == 8);
  CHECK(side->skill_modifiers[0].flat_cooldown_delta == doctest::Approx(1.5f));
  CHECK(side->skill_modifiers[0].mana_cost_delta == doctest::Approx(-10.0f));
  CHECK(side->skill_modifiers[0].extra_projectiles == 2);
  CHECK(side->skill_modifiers[0].area_radius_mult == doctest::Approx(1.25f));
  CHECK(side->skill_modifiers[0].convert_from == Tag::Physical);
  CHECK(side->skill_modifiers[0].convert_to == Tag::Lightning);
  CHECK(side->skill_modifiers[0].conversion_ratio == doctest::Approx(0.5f));
  CHECK(side->skill_modifiers[0].inject_ailment_id == 1001);
  CHECK(side->skill_modifiers[0].inject_ailment_chance == doctest::Approx(0.35f));

  // 个人仓库各页断言
  const ItemHandle pStashH1 = restoredService.getSlotHandle(
      SlotRef{ContainerKind::PersonalStash, 0, 0, 10});
  CHECK(pStashH1 == weaponHandle);
  const ItemHandle pStashH2 = restoredService.getSlotHandle(
      SlotRef{ContainerKind::PersonalStash, 0, 2, 20});
  CHECK(pStashH2 == armorHandle);
  const ItemHandle pStashEmpty = restoredService.getSlotHandle(
      SlotRef{ContainerKind::PersonalStash, 0, 1, 0});
  CHECK(!pStashEmpty);

  // 共享仓库断言
  const ItemHandle sStashH = restoredService.getSlotHandle(
      SlotRef{ContainerKind::SharedStash, 0, 1, 5});
  CHECK(sStashH == armorHandle);

  // 扩展背包槽位断言
  const ItemHandle bagSlotH = restoredService.getSlotHandle(
      SlotRef{ContainerKind::BagSlots, 0, 0, 0});
  CHECK(bagSlotH == bagHandle);

  // 传家宝断言
  const ItemHandle vaultH = restoredService.getSlotHandle(
      SlotRef{ContainerKind::HeirloomVault, 0, 0, 2});
  CHECK(vaultH == weaponHandle);
}

TEST_CASE("[Unit] ItemPersistenceCodec - Corruption & Fault Injection") {
  TestSetupScope scope;
  ItemStorageService service;

  ItemInstance inst{};
  inst.instanceId = 999;
  inst.baseId = 1001;
  const ItemHandle h = service.getStoreMutable().create(inst);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, h);

  std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(service, ss));
  const std::string validBytes = ss.str();
  REQUIRE(validBytes.size() > sizeof(FileHeader));

  SUBCASE("Truncated stream below FileHeader size") {
    std::string truncated = validBytes.substr(0, 8);
    std::stringstream in(truncated, std::ios::in | std::ios::binary);
    ItemStorageService dst;
    CHECK(ItemPersistenceCodec::decode(in, dst) == false);
  }

  SUBCASE("Corrupted Magic Number") {
    std::string corrupted = validBytes;
    corrupted[0] = 'X';
    corrupted[1] = 'Y';
    std::stringstream in(corrupted, std::ios::in | std::ios::binary);
    ItemStorageService dst;
    CHECK(ItemPersistenceCodec::decode(in, dst) == false);
  }

  SUBCASE("Unsupported Version Number") {
    std::string corrupted = validBytes;
    // version 位于 offset 4..7
    corrupted[4] = 0x7F;
    std::stringstream in(corrupted, std::ios::in | std::ios::binary);
    ItemStorageService dst;
    CHECK(ItemPersistenceCodec::decode(in, dst) == false);
  }

  SUBCASE("Corrupted Header CRC32") {
    std::string corrupted = validBytes;
    // headerCrc32 位于 offset 12..15
    corrupted[12] ^= 0xFF;
    std::stringstream in(corrupted, std::ios::in | std::ios::binary);
    ItemStorageService dst;
    CHECK(ItemPersistenceCodec::decode(in, dst) == false);
  }

  SUBCASE("Legacy v1 Version Rejected") {
    // 显式构造 version 字段为 1 的旧档头部（小端），应被版本校验直接拒绝。
    std::string legacy = validBytes;
    legacy[4] = 0x01;
    legacy[5] = 0x00;
    legacy[6] = 0x00;
    legacy[7] = 0x00;
    std::stringstream in(legacy, std::ios::in | std::ios::binary);
    ItemStorageService dst;
    CHECK(ItemPersistenceCodec::decode(in, dst) == false);
  }

  SUBCASE("Flipped Payload Byte Triggers CRC32 Failure") {
    std::string corrupted = validBytes;
    // 翻转文件末尾某个字节
    corrupted.back() ^= 0xA5;
    std::stringstream in(corrupted, std::ios::in | std::ios::binary);
    ItemStorageService dst;
    CHECK(ItemPersistenceCodec::decode(in, dst) == false);
  }

  SUBCASE("Truncated Payload Length") {
    std::string truncated = validBytes.substr(0, validBytes.size() - 10);
    std::stringstream in(truncated, std::ios::in | std::ios::binary);
    ItemStorageService dst;
    CHECK(ItemPersistenceCodec::decode(in, dst) == false);
  }
}

TEST_CASE("[Unit] ItemPersistenceCodec - Incremental Section Caching") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService service;

  ItemInstance sword{};
  sword.instanceId = 111;
  sword.baseId = 1001;
  const ItemHandle hSword = service.getStoreMutable().create(sword);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, hSword);

  ItemInstance armor{};
  armor.instanceId = 222;
  armor.baseId = 2011;
  const ItemHandle hArmor = service.getStoreMutable().create(armor);
  service.setSlotHandle(
      SlotRef{ContainerKind::Equipment, static_cast<uint8_t>(EquipmentSlot::Chest), 0, 0},
      hArmor);

  InMemorySectionCache cache;

  // 1. 首次全量编码
  std::stringstream ss1(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(service, ss1, &cache, ContainerDirtyFlags::All));
  CHECK(cache.contains(SectionType::Inventory));
  CHECK(cache.contains(SectionType::Equipment));
  CHECK(cache.contains(SectionType::ItemInstances));

  const auto *cachedEquipBefore = cache.get(SectionType::Equipment);
  REQUIRE(cachedEquipBefore != nullptr);
  const uint32_t equipCrcBefore = cachedEquipBefore->crc32;

  // 2. 仅修改 Inventory 槽位（移动物品）
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 1}, hSword);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, ItemHandle{0, 0});

  // 增量编码，只标记 Inventory 为脏
  std::stringstream ss2(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(service, ss2, &cache, ContainerDirtyFlags::Inventory));

  // 验证 Equipment 缓存未改变
  const auto *cachedEquipAfter = cache.get(SectionType::Equipment);
  REQUIRE(cachedEquipAfter != nullptr);
  CHECK(cachedEquipAfter->crc32 == equipCrcBefore);

  // 3. 解码验证增量编码生成的文件是否完全合法
  ItemStorageService restored;
  ss2.seekg(0, std::ios::beg);
  REQUIRE(ItemPersistenceCodec::decode(ss2, restored));

  CHECK(restored.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}) == ItemHandle{0, 0});
  CHECK(restored.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 1}) == hSword);
  CHECK(restored.getSlotHandle(
            SlotRef{ContainerKind::Equipment, static_cast<uint8_t>(EquipmentSlot::Chest), 0, 0}) ==
        hArmor);
}

TEST_CASE("[Unit] ItemPersistenceCodec - Pure ItemStore Fast Codec") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStore store;

  ItemInstance p1{};
  p1.instanceId = 501;
  p1.baseId = 1001;
  p1.attack = 33.0f;
  const ItemHandle h1 = store.create(p1);

  ItemInstance p2{};
  p2.instanceId = 502;
  p2.baseId = 2011;
  p2.defense = 44.0f;
  const ItemHandle h2 = store.create(p2);

  ItemSideTableData side;
  side.conversions.push_back(StatConversion{StatType::Strength, StatType::Vitality, 1.5f, Tag::None});
  store.setSideTable(h1, side);

  std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encodeStore(store, ss));

  ItemStore restoredStore;
  ss.seekg(0, std::ios::beg);
  REQUIRE(ItemPersistenceCodec::decodeStore(ss, restoredStore));

  CHECK(restoredStore.activeCount() == 2);
  const ItemInstance *r1 = restoredStore.get(h1);
  REQUIRE(r1 != nullptr);
  CHECK(r1->instanceId == 501);
  CHECK(r1->attack == doctest::Approx(33.0f));

  const ItemInstance *r2 = restoredStore.get(h2);
  REQUIRE(r2 != nullptr);
  CHECK(r2->instanceId == 502);
  CHECK(r2->defense == doctest::Approx(44.0f));

  const auto *rSide = restoredStore.getSideTable(h1);
  REQUIRE(rSide != nullptr);
  REQUIRE(rSide->conversions.size() == 1);
  CHECK(rSide->conversions[0].source == StatType::Strength);
  CHECK(rSide->conversions[0].target == StatType::Vitality);
}

// 说明：本用例只覆盖 codec 层的编解码闭环（手工构造 side table 并往返），
// 不代表 ECS（Affix.modifier_record_ids）到存储轨的桥接已实现——该桥接属
// 双轨统一工作（T-P3-3），当前字段为前向兼容预留。
TEST_CASE("[Unit] ItemPersistenceCodec - Round-Trip Modifier Record Ids") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStore store;

  ItemInstance item{};
  item.instanceId = 7001;
  item.baseId = 1001;
  const ItemHandle handle = store.create(item);

  ItemSideTableData side;
  CHECK(side.empty());
  side.modifier_record_ids = {1000001u, 3000001u, 6000001u};
  CHECK_FALSE(side.empty());
  store.setSideTable(handle, side);

  std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encodeStore(store, ss));

  ItemStore restored;
  ss.seekg(0, std::ios::beg);
  REQUIRE(ItemPersistenceCodec::decodeStore(ss, restored));

  auto *restoredSide = restored.getSideTableMutable(handle);
  REQUIRE(restoredSide != nullptr);
  REQUIRE(restoredSide->modifier_record_ids.size() == 3);
  CHECK(restoredSide->modifier_record_ids[0] == 1000001u);
  CHECK(restoredSide->modifier_record_ids[1] == 3000001u);
  CHECK(restoredSide->modifier_record_ids[2] == 6000001u);

  // operator== 必须把 modifier_record_ids 纳入比较
  ItemSideTableData equalSide;
  equalSide.modifier_record_ids = {1000001u, 3000001u, 6000001u};
  CHECK(equalSide == *restoredSide);
  ItemSideTableData differingSide;
  differingSide.modifier_record_ids = {1000001u, 3000001u, 6000002u};
  CHECK(differingSide != *restoredSide);

  // clear() 需同步清空 UMR 记录 ID
  restoredSide->clear();
  CHECK(restoredSide->modifier_record_ids.empty());
}

TEST_CASE("[Unit] ItemPersistenceCodec - Modifier Record Ids over limit fail-closed") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  // 与 kMaxModifierRecordIdsPerItem 保持一致：合法上限 64。
  constexpr size_t kLimit = 64;
  ItemStorageService service;

  ItemInstance item{};
  item.instanceId = 7002;
  item.baseId = 1001;
  const ItemHandle handle = service.getStoreMutable().create(item);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, handle);

  // 恰好 64 条：编码成功且可完整往返。
  ItemSideTableData side;
  side.modifier_record_ids.assign(kLimit, 1000001u);
  service.getStoreMutable().setSideTable(handle, side);

  std::stringstream okStream(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(service, okStream, nullptr,
                                       ContainerDirtyFlags::All));

  ItemStorageService restored;
  okStream.seekg(0, std::ios::beg);
  REQUIRE(ItemPersistenceCodec::decode(okStream, restored));
  const auto *restoredSide = restored.getStore().getSideTable(handle);
  REQUIRE(restoredSide != nullptr);
  CHECK(restoredSide->modifier_record_ids.size() == kLimit);

  // 65 条：超限 fail-closed，且流中不得留下任何分段。
  side.modifier_record_ids.push_back(1000002u);
  service.getStoreMutable().setSideTable(handle, side);

  std::stringstream badStream(std::ios::in | std::ios::out | std::ios::binary);
  CHECK_FALSE(ItemPersistenceCodec::encode(service, badStream, nullptr,
                                           ContainerDirtyFlags::All));
  CHECK(badStream.str().empty());
}

TEST_CASE("[Unit] ItemPersistenceCodec - Conversions/DamageModifiers over limit "
          "fail-closed") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  // 与解码侧 convCount/dmgCount 的固定上限保持一致：合法上限 100。
  constexpr size_t kLimit = 100;
  ItemStorageService service;

  ItemInstance item{};
  item.instanceId = 7003;
  item.baseId = 1001;
  const ItemHandle handle = service.getStoreMutable().create(item);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, handle);

  // 恰好 100 条转换：编码成功且可完整往返。
  ItemSideTableData side;
  side.conversions.assign(kLimit, StatConversion{});
  service.getStoreMutable().setSideTable(handle, side);

  std::stringstream okStream(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(service, okStream, nullptr,
                                       ContainerDirtyFlags::All));

  ItemStorageService restored;
  okStream.seekg(0, std::ios::beg);
  REQUIRE(ItemPersistenceCodec::decode(okStream, restored));
  const auto *restoredSide = restored.getStore().getSideTable(handle);
  REQUIRE(restoredSide != nullptr);
  CHECK(restoredSide->conversions.size() == kLimit);

  // 101 条转换：超限 fail-closed，且流中不得留下任何分段。
  side.conversions.push_back(StatConversion{});
  service.getStoreMutable().setSideTable(handle, side);

  std::stringstream badConvStream(std::ios::in | std::ios::out | std::ios::binary);
  CHECK_FALSE(ItemPersistenceCodec::encode(service, badConvStream, nullptr,
                                           ContainerDirtyFlags::All));
  CHECK(badConvStream.str().empty());

  // 转换回到上限内、伤害修正 101 条：同样超限 fail-closed。
  side.conversions.assign(kLimit, StatConversion{});
  side.damage_modifiers.assign(kLimit + 1, DamageModifier{});
  service.getStoreMutable().setSideTable(handle, side);

  std::stringstream badDmgStream(std::ios::in | std::ios::out | std::ios::binary);
  CHECK_FALSE(ItemPersistenceCodec::encode(service, badDmgStream, nullptr,
                                           ContainerDirtyFlags::All));
  CHECK(badDmgStream.str().empty());
}

TEST_CASE("[Unit] ItemPersistenceCodec - SkillModifiers over limit fail-closed") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  // 与解码侧 modCount 的固定上限保持一致：合法上限 100。
  constexpr size_t kLimit = 100;
  ItemStorageService service;

  ItemInstance item{};
  item.instanceId = 7004;
  item.baseId = 1001;
  const ItemHandle handle = service.getStoreMutable().create(item);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, handle);

  ItemSideTableData side;
  side.skill_modifiers.assign(kLimit, ItemSkillModifier{});
  service.getStoreMutable().setSideTable(handle, side);

  std::stringstream okStream(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(service, okStream, nullptr,
                                       ContainerDirtyFlags::All));

  ItemStorageService restored;
  okStream.seekg(0, std::ios::beg);
  REQUIRE(ItemPersistenceCodec::decode(okStream, restored));
  const auto *restoredSide = restored.getStore().getSideTable(handle);
  REQUIRE(restoredSide != nullptr);
  CHECK(restoredSide->skill_modifiers.size() == kLimit);

  // 101 条：超限 fail-closed，且流中不得留下任何分段。
  side.skill_modifiers.push_back(ItemSkillModifier{});
  service.getStoreMutable().setSideTable(handle, side);

  std::stringstream badStream(std::ios::in | std::ios::out | std::ios::binary);
  CHECK_FALSE(ItemPersistenceCodec::encode(service, badStream, nullptr,
                                           ContainerDirtyFlags::All));
  CHECK(badStream.str().empty());

  // 未脏写 ItemSkillModifiers 的轻量存盘不得被这张超限旁表卡死：
  // 上限校验按各自分段的脏标记独立门控。
  std::stringstream lightStream(std::ios::in | std::ios::out | std::ios::binary);
  CHECK(ItemPersistenceCodec::encode(service, lightStream, nullptr,
                                     ContainerDirtyFlags::Inventory));
  CHECK_FALSE(lightStream.str().empty());
}

namespace {

// 重写文件头版本与分段载荷，并重建偏移/段 CRC/头 CRC，用于构造跨版本样本。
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
  uint32_t offset = static_cast<uint32_t>(sizeof(FileHeader) +
                                          headers.size() * sizeof(SectionHeader));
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

} // namespace

TEST_CASE("[Unit] ItemPersistence - StatusSkillIds Round-Trip") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService service;
  constexpr uint32_t kBaseId = 1001;

  ItemInstance proto{};
  proto.baseId = kBaseId;

  proto.instanceId = 8101;
  const ItemHandle hMulti = service.getStoreMutable().create(proto);
  proto.instanceId = 8102;
  const ItemHandle hEmpty = service.getStoreMutable().create(proto);
  proto.instanceId = 8103;
  const ItemHandle hNoSide = service.getStoreMutable().create(proto);
  REQUIRE(hMulti);
  REQUIRE(hEmpty);
  REQUIRE(hNoSide);

  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, hMulti);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 1}, hEmpty);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 2}, hNoSide);

  ItemSideTableData multiSide;
  CHECK(multiSide.empty());
  multiSide.status_skill_ids = {3601u, 3602u, 3603u};
  multiSide.modifier_record_ids = {1000001u, 3000001u};
  CHECK_FALSE(multiSide.empty());
  service.getStoreMutable().setSideTable(hMulti, multiSide);

  ItemSideTableData emptyStatusSide;
  emptyStatusSide.modifier_record_ids = {2000001u};
  service.getStoreMutable().setSideTable(hEmpty, emptyStatusSide);

  std::stringstream out(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(service, out, nullptr,
                                       ContainerDirtyFlags::All));

  ItemStorageService restored;
  out.seekg(0, std::ios::beg);
  REQUIRE(ItemPersistenceCodec::decode(out, restored));

  const auto *restoredMulti = restored.getStore().getSideTable(hMulti);
  REQUIRE(restoredMulti != nullptr);
  CHECK(restoredMulti->status_skill_ids ==
        std::vector<uint32_t>{3601u, 3602u, 3603u});
  CHECK(restoredMulti->modifier_record_ids ==
        std::vector<uint32_t>{1000001u, 3000001u});

  const auto *restoredEmpty = restored.getStore().getSideTable(hEmpty);
  REQUIRE(restoredEmpty != nullptr);
  CHECK(restoredEmpty->status_skill_ids.empty());
  CHECK(restoredEmpty->modifier_record_ids ==
        std::vector<uint32_t>{2000001u});

  CHECK(restored.getStore().getSideTable(hNoSide) == nullptr);

  // operator== 需纳入 status_skill_ids，clear() 需同步清空。
  ItemSideTableData equalSide;
  equalSide.status_skill_ids = {3601u, 3602u, 3603u};
  equalSide.modifier_record_ids = {1000001u, 3000001u};
  CHECK(equalSide == *restoredMulti);
  ItemSideTableData differingSide = equalSide;
  differingSide.status_skill_ids = {3601u, 3602u, 3604u};
  CHECK(differingSide != *restoredMulti);

  auto *restoredMultiMutable =
      restored.getStoreMutable().getSideTableMutable(hMulti);
  REQUIRE(restoredMultiMutable != nullptr);
  restoredMultiMutable->clear();
  CHECK(restoredMultiMutable->status_skill_ids.empty());
}

TEST_CASE("[Unit] ItemPersistence - StatusSkillIds Legacy v2 Compatibility") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStore store;
  ItemInstance item{};
  item.instanceId = 8201;
  item.baseId = 1001;
  const ItemHandle handle = store.create(item);

  ItemSideTableData side;
  side.modifier_record_ids = {1000001u, 3000001u};
  store.setSideTable(handle, side);

  std::stringstream out(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encodeStore(store, out));
  const std::string v6Bytes = out.str();

  // 去掉 v6 追加的“无模板快照标记 + 两个空运行时词缀列表计数”。
  auto stripV6SideTail = [](uint32_t type, std::vector<uint8_t> &payload) {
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
  };
  const std::string v5Bytes =
      RewriteItemStoreSections(v6Bytes, 5, stripV6SideTail);

  auto stripHeirloomActiveField = [](uint32_t type, std::vector<uint8_t> &payload) {
    if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
      REQUIRE(payload.size() >= 1);
      // v5 在 granted_active_skill_id 后追加 1 字节 heirloom_active_this_run。
      REQUIRE(payload.back() == 0);
      payload.pop_back();
    }
  };
  auto stripGrantedField = [](uint32_t type, std::vector<uint8_t> &payload) {
    if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
      REQUIRE(payload.size() >= 4);
      // v4 在 status_skill_ids 后追加 4 字节 granted_active_skill_id（未授予为哨兵）。
      const uint32_t trailing = INVALID_SKILL_ID;
      REQUIRE(std::memcmp(payload.data() + payload.size() - 4, &trailing,
                          sizeof(trailing)) == 0);
      payload.resize(payload.size() - 4);
    }
  };
  auto stripStatusField = [](uint32_t type, std::vector<uint8_t> &payload) {
    if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
      REQUIRE(payload.size() >= 4);
      // v3 在 modifier_record_ids 后追加 4 字节 status_skill_ids 计数（此处为 0）。
      const uint32_t trailing = 0;
      REQUIRE(std::memcmp(payload.data() + payload.size() - 4, &trailing,
                          sizeof(trailing)) == 0);
      payload.resize(payload.size() - 4);
    }
  };

  // v4 旧档：缺少 heirloom_active_this_run，读档补 0。
  const std::string v4Bytes = RewriteItemStoreSections(
      v5Bytes, 4, [&](uint32_t type, std::vector<uint8_t> &payload) {
        stripHeirloomActiveField(type, payload);
      });

  // v3 旧档：缺少 granted_active_skill_id，读档补 INVALID_SKILL_ID。
  const std::string v3Bytes = RewriteItemStoreSections(
      v4Bytes, 3, [&](uint32_t type, std::vector<uint8_t> &payload) {
        stripGrantedField(type, payload);
      });
  {
    std::stringstream in(v3Bytes, std::ios::in | std::ios::binary);
    ItemStore restored;
    REQUIRE(ItemPersistenceCodec::decodeStore(in, restored));
    auto *restoredSide = restored.getSideTableMutable(handle);
    REQUIRE(restoredSide != nullptr);
    CHECK(restoredSide->modifier_record_ids ==
          std::vector<uint32_t>{1000001u, 3000001u});
    CHECK(restoredSide->status_skill_ids.empty());
    CHECK(restoredSide->granted_active_skill_id == INVALID_SKILL_ID);
  }

  // v2 旧档：同时缺少 status_skill_ids 与 granted_active_skill_id。
  const std::string v2Bytes = RewriteItemStoreSections(
      v3Bytes, 2, [&](uint32_t type, std::vector<uint8_t> &payload) {
        stripStatusField(type, payload);
      });

  std::stringstream in(v2Bytes, std::ios::in | std::ios::binary);
  ItemStore restored;
  REQUIRE(ItemPersistenceCodec::decodeStore(in, restored));
  auto *restoredSide = restored.getSideTableMutable(handle);
  REQUIRE(restoredSide != nullptr);
  CHECK(restoredSide->modifier_record_ids ==
        std::vector<uint32_t>{1000001u, 3000001u});
  CHECK(restoredSide->status_skill_ids.empty());
  CHECK(restoredSide->granted_active_skill_id == INVALID_SKILL_ID);
}

TEST_CASE("[Unit] ItemPersistence - GrantedActiveSkillId v4 Round-Trip") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService service;
  constexpr uint32_t kBaseId = 1001;

  ItemInstance proto{};
  proto.baseId = kBaseId;
  proto.instanceId = 8301;
  const ItemHandle hValid = service.getStoreMutable().create(proto);
  proto.instanceId = 8302;
  const ItemHandle hZero = service.getStoreMutable().create(proto);
  proto.instanceId = 8303;
  const ItemHandle hOutOfRange = service.getStoreMutable().create(proto);
  REQUIRE(hValid);
  REQUIRE(hZero);
  REQUIRE(hOutOfRange);

  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, hValid);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 1}, hZero);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 2},
                         hOutOfRange);

  ItemSideTableData validSide;
  validSide.granted_active_skill_id = 1305u;
  CHECK_FALSE(validSide.empty());
  service.getStoreMutable().setSideTable(hValid, validSide);

  // 未授予（INVALID_SKILL_ID）与超出 1000..1999 的非法值均非有效授予；写盘统一落哨兵。
  ItemSideTableData unsetSide;
  unsetSide.status_skill_ids = {3001u};
  unsetSide.granted_active_skill_id = INVALID_SKILL_ID;
  CHECK_FALSE(unsetSide.empty());
  service.getStoreMutable().setSideTable(hZero, unsetSide);

  ItemSideTableData outOfRangeSide;
  outOfRangeSide.status_skill_ids = {3001u};
  outOfRangeSide.granted_active_skill_id = 2600u;
  CHECK_FALSE(outOfRangeSide.empty());
  service.getStoreMutable().setSideTable(hOutOfRange, outOfRangeSide);

  std::stringstream out(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(service, out, nullptr,
                                       ContainerDirtyFlags::All));

  ItemStorageService restored;
  out.seekg(0, std::ios::beg);
  REQUIRE(ItemPersistenceCodec::decode(out, restored));

  const auto *restoredValid = restored.getStore().getSideTable(hValid);
  REQUIRE(restoredValid != nullptr);
  CHECK(restoredValid->granted_active_skill_id == 1305u);

  const auto *restoredUnset = restored.getStore().getSideTable(hZero);
  REQUIRE(restoredUnset != nullptr);
  CHECK(restoredUnset->granted_active_skill_id == INVALID_SKILL_ID);
  CHECK_FALSE(restoredUnset->empty());

  const auto *restoredOutOfRange =
      restored.getStore().getSideTable(hOutOfRange);
  REQUIRE(restoredOutOfRange != nullptr);
  CHECK(restoredOutOfRange->granted_active_skill_id == INVALID_SKILL_ID);
  CHECK_FALSE(restoredOutOfRange->empty());

  // operator== 纳入该字段，clear() 复位为 INVALID_SKILL_ID 哨兵。
  ItemSideTableData equalSide;
  equalSide.granted_active_skill_id = 1305u;
  CHECK(equalSide == *restoredValid);
  ItemSideTableData differingSide = equalSide;
  differingSide.granted_active_skill_id = 1306u;
  CHECK(differingSide != *restoredValid);

  auto *restoredValidMutable =
      restored.getStoreMutable().getSideTableMutable(hValid);
  REQUIRE(restoredValidMutable != nullptr);
  restoredValidMutable->clear();
  CHECK(restoredValidMutable->granted_active_skill_id == INVALID_SKILL_ID);
  CHECK(restoredValidMutable->empty());
}

TEST_CASE("[Unit] ItemPersistence - StatusSkillIds Corrupted v3 Rejected") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStore store;
  ItemInstance item{};
  item.instanceId = 8301;
  item.baseId = 1001;
  const ItemHandle handle = store.create(item);

  ItemSideTableData side;
  side.status_skill_ids = {3701u, 3702u};
  store.setSideTable(handle, side);

  std::stringstream out(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encodeStore(store, out));
  const std::string validBytes = out.str();

  SUBCASE("Truncated status ids with valid checksums") {
    const std::string truncated = RewriteItemStoreSections(
        validBytes, ITEM_STORE_BINARY_VERSION,
        [](uint32_t type, std::vector<uint8_t> &payload) {
          if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
            // 在 v6 段负载中按内容定位状态列表，避免依赖后续新增字段的尾部偏移。
            const uint32_t count = 2u;
            const uint32_t status0 = 3701u;
            const uint32_t status1 = 3702u;
            std::vector<uint8_t> needle(sizeof(count) + sizeof(status0) +
                                        sizeof(status1));
            std::memcpy(needle.data(), &count, sizeof(count));
            std::memcpy(needle.data() + sizeof(count), &status0,
                        sizeof(status0));
            std::memcpy(needle.data() + sizeof(count) + sizeof(status0),
                        &status1, sizeof(status1));
            const auto it = std::search(payload.begin(), payload.end(),
                                        needle.begin(), needle.end());
            REQUIRE(it != payload.end());
            const size_t offset =
                static_cast<size_t>(it - payload.begin());
            // 删除最后一个 status id，保留计数 2，模拟段内截断。
            payload.erase(payload.begin() + offset + sizeof(count) +
                              sizeof(status0),
                          payload.begin() + offset + sizeof(count) +
                              sizeof(status0) + sizeof(status1));
          }
        });
    std::stringstream in(truncated, std::ios::in | std::ios::binary);
    ItemStore restored;
    CHECK_FALSE(ItemPersistenceCodec::decodeStore(in, restored));
  }

  SUBCASE("Declared status id count over limit with valid checksums") {
    const std::string overLimit = RewriteItemStoreSections(
        validBytes, ITEM_STORE_BINARY_VERSION,
        [](uint32_t type, std::vector<uint8_t> &payload) {
          if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
            // 在 v6 段负载中按内容定位状态列表，避免依赖后续新增字段的尾部偏移。
            const uint32_t count = 2u;
            const uint32_t status0 = 3701u;
            const uint32_t status1 = 3702u;
            std::vector<uint8_t> needle(sizeof(count) + sizeof(status0) +
                                        sizeof(status1));
            std::memcpy(needle.data(), &count, sizeof(count));
            std::memcpy(needle.data() + sizeof(count), &status0,
                        sizeof(status0));
            std::memcpy(needle.data() + sizeof(count) + sizeof(status0),
                        &status1, sizeof(status1));
            const auto it = std::search(payload.begin(), payload.end(),
                                        needle.begin(), needle.end());
            REQUIRE(it != payload.end());
            const size_t offset =
                static_cast<size_t>(it - payload.begin());
            const uint32_t tooMany = 65;
            std::memcpy(payload.data() + offset, &tooMany, sizeof(tooMany));
          }
        });
    std::stringstream in(overLimit, std::ios::in | std::ios::binary);
    ItemStore restored;
    CHECK_FALSE(ItemPersistenceCodec::decodeStore(in, restored));
  }
}

TEST_CASE("[Unit] ItemPersistence - StatusSkillIds over limit fail-closed") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  constexpr size_t kLimit = 64;
  ItemStorageService service;
  ItemInstance item{};
  item.instanceId = 8401;
  item.baseId = 1001;
  const ItemHandle handle = service.getStoreMutable().create(item);
  service.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, handle);

  ItemSideTableData side;
  for (size_t i = 0; i < kLimit; ++i) {
    side.status_skill_ids.push_back(static_cast<uint32_t>(3000 + i));
  }
  service.getStoreMutable().setSideTable(handle, side);

  std::stringstream okStream(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(service, okStream, nullptr,
                                       ContainerDirtyFlags::All));
  ItemStorageService restored;
  okStream.seekg(0, std::ios::beg);
  REQUIRE(ItemPersistenceCodec::decode(okStream, restored));
  const auto *restoredSide = restored.getStore().getSideTable(handle);
  REQUIRE(restoredSide != nullptr);
  CHECK(restoredSide->status_skill_ids.size() == kLimit);

  side.status_skill_ids.push_back(3702u);
  service.getStoreMutable().setSideTable(handle, side);
  std::stringstream badStream(std::ios::in | std::ios::out | std::ios::binary);
  CHECK_FALSE(ItemPersistenceCodec::encode(service, badStream, nullptr,
                                           ContainerDirtyFlags::All));
  CHECK(badStream.str().empty());
}

TEST_CASE("[Unit] ItemPersistenceCodec - SaveFileAtomic") {
  namespace fs = std::filesystem;
  const std::string testDir = "build/test_save_atomic";
  const std::string targetPath = testDir + "/test_slot.nmd";
  const std::string tempPath = testDir + "/temp_slot.nmd";
  const std::string backupPath = targetPath + ".bak";

  std::error_code ec;
  fs::create_directories(testDir, ec);

  // 1. 首次写入
  const std::vector<uint8_t> data1 = {'N', 'M', 'D', 'S', 0x01, 0x02, 0x03};
  CHECK(ItemPersistenceCodec::SaveFileAtomic(targetPath, tempPath, data1, true) == true);
  CHECK(fs::exists(targetPath));
  CHECK(fs::file_size(targetPath) == data1.size());

  // 2. 第二次覆盖写入并创建备份
  const std::vector<uint8_t> data2 = {'N', 'M', 'D', 'S', 0x0A, 0x0B, 0x0C, 0x0D};
  CHECK(ItemPersistenceCodec::SaveFileAtomic(targetPath, tempPath, data2, true) == true);
  CHECK(fs::exists(targetPath));
  CHECK(fs::file_size(targetPath) == data2.size());
  CHECK(fs::exists(backupPath));
  CHECK(fs::file_size(backupPath) == data1.size());

  // 3. 备份提交失败：旧 .bak 被目录占用时保留原目标并拒绝覆盖
  fs::remove(backupPath, ec);
  REQUIRE(fs::create_directories(backupPath, ec));
  const std::vector<uint8_t> data3 = {'N', 'M', 'D', 'S', 0x11, 0x12, 0x13, 0x14, 0x15};
  CHECK_FALSE(ItemPersistenceCodec::SaveFileAtomic(targetPath, tempPath, data3, true));
  CHECK(fs::exists(targetPath));
  CHECK(fs::file_size(targetPath) == data2.size());
  CHECK_FALSE(fs::exists(tempPath));
  CHECK_FALSE(fs::exists(backupPath + ".tmp"));

  // 4. 清除故障后成功覆盖，.bak 应保存覆盖前原目标内容
  fs::remove_all(backupPath, ec);
  CHECK(ItemPersistenceCodec::SaveFileAtomic(targetPath, tempPath, data3, true) == true);
  CHECK(fs::file_size(targetPath) == data3.size());
  CHECK(fs::exists(backupPath));
  CHECK(fs::file_size(backupPath) == data2.size());

  // 清理测试产物
  fs::remove_all(testDir, ec);
}

TEST_CASE("[Unit] ItemPersistenceCodec - MaterialBank Dedicated Round-Trip (H5)") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService srcService;
  srcService.addMaterial(1, 999);
  srcService.addMaterial(101, 50);
  srcService.addMaterial(5002, 10);
  srcService.addMaterial(99999, 1);

  std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
  REQUIRE(ItemPersistenceCodec::encode(srcService, ss, nullptr, ContainerDirtyFlags::MaterialBank));

  ItemStorageService dstService;
  REQUIRE(ItemPersistenceCodec::decode(ss, dstService));

  CHECK(dstService.getMaterialCount(1) == 999);
  CHECK(dstService.getMaterialCount(101) == 50);
  CHECK(dstService.getMaterialCount(5002) == 10);
  CHECK(dstService.getMaterialCount(99999) == 1);
  CHECK(dstService.getMaterialCount(999) == 0);
}
