#include "TestCommon.hpp"

#include "app/GameAchievementBridge.hpp"
#include "game/application/persistence/SaveManager.hpp"
#include "game/application/scene/StateManager.hpp"
#include "game/application/states/AchievementSystem.hpp"
#include "game/application/states/HeirloomVaultState.hpp"
#include "game/application/states/LeaderboardSystem.hpp"
#include "game/application/ui/GameUiHost.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/SharedContext.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/EndgameModifiers.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/HeirloomComponent.hpp"
#include "game/foundation/components/HeirloomScaling.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/PlayerProfile.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/systems/item/HeirloomVault.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/StashSystem.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"

#include <taskflow/taskflow.hpp>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

using namespace NoMoreDay;

namespace {

constexpr const char *kTestSaveDir = "build/test_saves_isolation/wave2";

struct ScopedWorkingDirectory {
  std::filesystem::path previous;
  explicit ScopedWorkingDirectory(const std::filesystem::path &next)
      : previous(std::filesystem::current_path()) {
    std::filesystem::create_directories(next);
    std::filesystem::current_path(next);
  }
  ~ScopedWorkingDirectory() {
    std::error_code ec;
    std::filesystem::current_path(previous, ec);
  }
};

std::string ReadBinaryFile(const std::filesystem::path &path) {
  std::ifstream file(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(file)),
                     std::istreambuf_iterator<char>());
}

void WriteBinaryFile(const std::filesystem::path &path,
                     const std::string &bytes) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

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

std::string RemoveItemStoreSection(const std::string &bytes, uint32_t version,
                                   uint32_t removeType) {
  FileHeader header{};
  std::memcpy(&header, bytes.data(), sizeof(FileHeader));
  std::vector<SectionHeader> headers(header.sectionCount);
  std::memcpy(headers.data(), bytes.data() + sizeof(FileHeader),
              headers.size() * sizeof(SectionHeader));

  std::vector<SectionHeader> keptHeaders;
  std::vector<std::vector<uint8_t>> payloads;
  for (const SectionHeader &section : headers) {
    if (section.type == removeType) {
      continue;
    }
    keptHeaders.push_back(section);
    payloads.emplace_back(bytes.begin() + section.offset,
                          bytes.begin() + section.offset + section.length);
  }

  header.version = version;
  header.sectionCount = static_cast<uint32_t>(keptHeaders.size());
  uint32_t offset = static_cast<uint32_t>(sizeof(FileHeader) +
                                          keptHeaders.size() *
                                              sizeof(SectionHeader));
  for (size_t i = 0; i < keptHeaders.size(); ++i) {
    keptHeaders[i].offset = offset;
    keptHeaders[i].length = static_cast<uint32_t>(payloads[i].size());
    keptHeaders[i].crc32 =
        calculateCrc32(payloads[i].data(), payloads[i].size());
    offset += keptHeaders[i].length;
  }
  header.headerCrc32 = calculateCrc32(
      keptHeaders.data(), keptHeaders.size() * sizeof(SectionHeader));

  std::string result;
  result.reserve(offset);
  result.append(reinterpret_cast<const char *>(&header), sizeof(FileHeader));
  result.append(reinterpret_cast<const char *>(keptHeaders.data()),
                keptHeaders.size() * sizeof(SectionHeader));
  for (const auto &payload : payloads) {
    result.append(reinterpret_cast<const char *>(payload.data()),
                  payload.size());
  }
  return result;
}

ItemHandle CreateItemInSlot(ItemStorageService &storage, ContainerKind kind,
                            uint16_t index, uint64_t instanceId,
                            uint32_t baseId, uint16_t itemLevel, Rarity rarity,
                            uint8_t container = 0, uint16_t page = 0) {
  ItemInstance inst{};
  inst.instanceId = instanceId;
  inst.baseId = baseId;
  inst.quantity = 1;
  inst.itemLevel = itemLevel;
  inst.rarity = static_cast<uint8_t>(rarity);
  ItemHandle handle = storage.getStoreMutable().create(inst);
  storage.setSlotHandle(
      SlotRef{kind, container, page, index}, handle);
  return handle;
}

HeirloomTemplateMeta MakeMeta(uint8_t tier, uint8_t level, Rarity rarity,
                              int64_t timestamp, std::string name) {
  HeirloomTemplateMeta meta;
  meta.tier = tier;
  meta.original_level_requirement = level;
  meta.original_rarity = static_cast<uint8_t>(rarity);
  meta.created_timestamp = timestamp;
  meta.display_name = std::move(name);
  return meta;
}

entt::entity CreateSaveablePlayer(entt::registry &registry,
                                  const char *name) {
  entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<PlayerName>(player, name);
  registry.emplace<PlayerLevel>(player, 20);
  registry.emplace<Position>(player, 10.0f, 10.0f);
  registry.emplace<PrimaryStats>(player);
  return player;
}

} // namespace

TEST_CASE("[Unit] GameLoopClosure Wave2 - Heirloom Section 9 v6 codec and "
          "v2-v5 compatibility") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService source;
  ItemInstance proto{};
  proto.instanceId = 5001;
  proto.baseId = 1001;
  proto.quantity = 1;
  proto.itemLevel = 40;
  proto.rarity = static_cast<uint8_t>(Rarity::Legendary);
  proto.attack = 88.0f;
  const ItemHandle hOriginal = source.getStoreMutable().create(proto);
  REQUIRE(hOriginal);
  source.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}, hOriginal);

  const HeirloomTemplateMeta meta =
      MakeMeta(2, 40, Rarity::Legendary, 777777, "Wave2 Heirloom");
  uint16_t sealedSlot = 0xFFFF;
  REQUIRE(source.SealHeirloom(SlotRef{ContainerKind::Inventory, 0, 0, 0}, meta,
                              &sealedSlot) == StorageError::Ok);
  CHECK(sealedSlot == 0);
  CHECK(source.getHeirloomVaultSlots()[0]);
  CHECK(source.getHeirloomTemplateMeta()[0] == meta);

  uint16_t grantedInventorySlot = 0xFFFF;
  REQUIRE(source.GrantHeirloomCopy(sealedSlot, &grantedInventorySlot) ==
          StorageError::Ok);
  const ItemHandle hGranted =
      source.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0,
                                   grantedInventorySlot});
  REQUIRE(hGranted);
  const ItemSideTableData *grantedSide = source.getStore().getSideTable(hGranted);
  REQUIRE(grantedSide != nullptr);
  CHECK(grantedSide->heirloom_active_this_run == 1);
  CHECK(source.getHeirloomVaultSlots()[0]);
  const ItemInstance *vaultInst =
      source.getStore().get(source.getHeirloomVaultSlots()[0]);
  REQUIRE(vaultInst != nullptr);
  CHECK(vaultInst->rarity == static_cast<uint8_t>(Rarity::Legendary));

  std::stringstream stream;
  REQUIRE(ItemPersistenceCodec::encode(source, stream, nullptr,
                                       ContainerDirtyFlags::All, ""));
  const std::string v6Bytes = stream.str();

  // v6 往返：Section 9 保留槽位与模板元数据，Section 3 保留 active 标志与模板快照。
  ItemStorageService decodedV6;
  std::stringstream v6In(v6Bytes);
  REQUIRE(ItemPersistenceCodec::decode(v6In, decodedV6, nullptr));
  REQUIRE(decodedV6.getHeirloomVaultSlots()[0]);
  CHECK(decodedV6.getHeirloomTemplateMeta()[0] == meta);
  const ItemHandle decodedGranted =
      decodedV6.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0,
                                      grantedInventorySlot});
  REQUIRE(decodedGranted);
  const ItemSideTableData *decodedSide =
      decodedV6.getStore().getSideTable(decodedGranted);
  REQUIRE(decodedSide != nullptr);
  CHECK(decodedSide->heirloom_active_this_run == 1);

  // 去掉 v6 追加的模板快照与运行时词缀列表，生成符合 v5 布局的旧档。
  REQUIRE(grantedSide->runtime_implicits.empty());
  REQUIRE(grantedSide->runtime_affixes.empty());
  const size_t v6SideSuffix =
      1u + (grantedSide->has_heirloom_template_snapshot
                ? (1u + 1u + 1u + 8u + 4u +
                   grantedSide->heirloom_template_snapshot.display_name.size())
                : 0u) +
      4u + 4u;
  const std::string v5Bytes = RewriteItemStoreSections(
      v6Bytes, 5, [&](uint32_t type, std::vector<uint8_t> &payload) {
        if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
          REQUIRE(payload.size() > v6SideSuffix);
          payload.resize(payload.size() - v6SideSuffix);
        }
      });
  ItemStorageService decodedV5;
  std::stringstream v5In(v5Bytes);
  REQUIRE(ItemPersistenceCodec::decode(v5In, decodedV5, nullptr));
  REQUIRE(decodedV5.getHeirloomVaultSlots()[0]);
  CHECK(decodedV5.getHeirloomTemplateMeta()[0] == meta);

  // v4 缺少 Section 3 的 active 字节与 Section 9 的元数据段，需补默认值。
  const size_t metaSuffixSize = 4 + 2 + 1 + 1 + 1 + 8 + 2 + meta.display_name.size();
  const std::string v4Bytes = RewriteItemStoreSections(
      v5Bytes, 4, [&](uint32_t type, std::vector<uint8_t> &payload) {
        if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
          REQUIRE(!payload.empty());
          payload.pop_back();
        } else if (type == static_cast<uint32_t>(SectionType::HeirloomVault)) {
          REQUIRE(payload.size() > metaSuffixSize);
          payload.resize(payload.size() - metaSuffixSize);
        }
      });
  ItemStorageService decodedV4;
  std::stringstream v4In(v4Bytes);
  REQUIRE(ItemPersistenceCodec::decode(v4In, decodedV4, nullptr));
  REQUIRE(decodedV4.getHeirloomVaultSlots()[0]);
  const HeirloomTemplateMeta &fallbackMeta =
      decodedV4.getHeirloomTemplateMeta()[0];
  CHECK(fallbackMeta.tier == 0);
  CHECK(fallbackMeta.original_level_requirement == 40);
  CHECK(fallbackMeta.original_rarity ==
        static_cast<uint8_t>(Rarity::Legendary));
  CHECK(fallbackMeta.created_timestamp == 0);
  CHECK_FALSE(fallbackMeta.display_name.empty());
  const ItemHandle v4Granted =
      decodedV4.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0,
                                      grantedInventorySlot});
  REQUIRE(v4Granted);
  const ItemSideTableData *v4Side =
      decodedV4.getStore().getSideTable(v4Granted);
  REQUIRE(v4Side != nullptr);
  CHECK(v4Side->heirloom_active_this_run == 0);

  // v2/v3 进一步缺少 Section 3 的状态技能与授予技能字段。
  for (uint32_t version : {2u, 3u}) {
    const std::string oldBytes = RewriteItemStoreSections(
        v5Bytes, version,
        [&](uint32_t type, std::vector<uint8_t> &payload) {
          if (type == static_cast<uint32_t>(SectionType::ItemSideTables)) {
            const size_t strip = (version == 2) ? 9u : 5u;
            REQUIRE(payload.size() > strip);
            payload.resize(payload.size() - strip);
          } else if (type ==
                     static_cast<uint32_t>(SectionType::HeirloomVault)) {
            REQUIRE(payload.size() > metaSuffixSize);
            payload.resize(payload.size() - metaSuffixSize);
          }
        });
    ItemStorageService decodedOld;
    std::stringstream oldIn(oldBytes);
    REQUIRE(ItemPersistenceCodec::decode(oldIn, decodedOld, nullptr));
    REQUIRE(decodedOld.getHeirloomVaultSlots()[0]);
    CHECK(decodedOld.getHeirloomTemplateMeta()[0].tier == 0);
    CHECK(decodedOld.getHeirloomTemplateMeta()[0].original_rarity ==
          static_cast<uint8_t>(Rarity::Legendary));
  }

  // 旧 v4 档完全缺少 Section 9 时仍可加载，宝库保持空且不影响既有背包。
  const std::string noVaultSection = RemoveItemStoreSection(
      v4Bytes, 4, static_cast<uint32_t>(SectionType::HeirloomVault));
  ItemStorageService decodedNoVault;
  std::stringstream noVaultIn(noVaultSection);
  REQUIRE(ItemPersistenceCodec::decode(noVaultIn, decodedNoVault, nullptr));
  for (const ItemHandle handle : decodedNoVault.getHeirloomVaultSlots()) {
    CHECK_FALSE(static_cast<bool>(handle));
  }

  // 不支持的版本必须整份拒绝，目标服务数据保持不变；截断数据同样 fail-closed。
  ItemStorageService untouched;
  CreateItemInSlot(untouched, ContainerKind::Inventory, 0, 9001, 1001, 5,
                   Rarity::Common);
  const std::string badVersionBytes =
      RewriteItemStoreSections(v6Bytes, 99, [](uint32_t, std::vector<uint8_t> &) {});
  std::stringstream badVersionIn(badVersionBytes);
  CHECK_FALSE(ItemPersistenceCodec::decode(badVersionIn, untouched, nullptr));
  std::string truncated = v6Bytes;
  truncated.pop_back();
  std::stringstream badIn(truncated);
  CHECK_FALSE(ItemPersistenceCodec::decode(badIn, untouched, nullptr));
  CHECK(untouched.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}));
  CHECK(untouched.getStore()
            .get(untouched.getSlotHandle(
                SlotRef{ContainerKind::Inventory, 0, 0, 0}))
            ->instanceId == 9001);

  // 自环 socket 数据必须在解码阶段整份拒绝，且目标服务保持原样。
  const std::string selfCycleBytes = RewriteItemStoreSections(
      v6Bytes, 6, [](uint32_t type, std::vector<uint8_t> &payload) {
        if (type != static_cast<uint32_t>(SectionType::ItemInstances)) {
          return;
        }
        REQUIRE(payload.size() >= 12 + sizeof(ItemInstance));
        ItemInstance first{};
        std::memcpy(&first, payload.data() + 12, sizeof(first));
        uint32_t itemIndex = 0;
        uint32_t itemGen = 0;
        std::memcpy(&itemIndex, payload.data() + 4, sizeof(itemIndex));
        std::memcpy(&itemGen, payload.data() + 8, sizeof(itemGen));
        first.socketCount = 1;
        first.sockets[0] = ItemHandle{itemIndex, itemGen};
        std::memcpy(payload.data() + 12, &first, sizeof(first));
      });
  ItemStorageService cycleTarget;
  CreateItemInSlot(cycleTarget, ContainerKind::Inventory, 0, 9011, 1001, 5,
                   Rarity::Common);
  std::stringstream cycleIn(selfCycleBytes);
  CHECK_FALSE(ItemPersistenceCodec::decode(cycleIn, cycleTarget, nullptr));
  const ItemHandle sentinel =
      cycleTarget.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0});
  REQUIRE(sentinel);
  CHECK(cycleTarget.getStore().get(sentinel)->instanceId == 9011);
  CHECK(cycleTarget.getStore().activeCount() == 1);

  // 极深但无环的 socket 链也应因深度上限被解码器拒绝。
  ItemStorageService deepSource;
  std::vector<ItemHandle> chain;
  for (uint32_t i = 0; i < 34; ++i) {
    ItemInstance protoChain{};
    protoChain.instanceId = 9200 + i;
    protoChain.baseId = 1001;
    protoChain.quantity = 1;
    protoChain.itemLevel = 10;
    protoChain.rarity = static_cast<uint8_t>(Rarity::Common);
    const ItemHandle handle = deepSource.getStoreMutable().create(protoChain);
    REQUIRE(handle);
    chain.push_back(handle);
  }
  for (size_t i = 0; i + 1 < chain.size(); ++i) {
    REQUIRE(deepSource.getStoreMutable().getMutable(chain[i]) != nullptr);
    ItemInstance *inst =
        deepSource.getStoreMutable().getMutable(chain[i]);
    inst->socketCount = 1;
    inst->sockets[0] = chain[i + 1];
  }
  std::stringstream deepOut;
  REQUIRE(ItemPersistenceCodec::encode(
      deepSource, deepOut, nullptr,
      ContainerDirtyFlags::ItemInstances | ContainerDirtyFlags::ItemSideTables,
      ""));
  std::string deepBytes = deepOut.str();
  std::stringstream deepIn(deepBytes);
  CHECK_FALSE(ItemPersistenceCodec::decode(deepIn, cycleTarget, nullptr));
  CHECK(cycleTarget.getStore().get(sentinel)->instanceId == 9011);
  CHECK(cycleTarget.getStore().activeCount() == 1);

  // 模板视图只从权威存储重建。
  const HeirloomVault view = BuildHeirloomVaultView(source);
  REQUIRE(view.size() == 1);
  CHECK(view.getHeirloom(0)->slot_index == 0);
  CHECK(view.getHeirloom(0)->heirloom.display_name == "Wave2 Heirloom");
  CHECK(view.getHeirloom(0)->heirloom.tier == 2);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - SaveManager global vault roundtrip "
          "and character isolation") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  std::error_code ec;
  std::filesystem::remove_all(kTestSaveDir, ec);
  std::filesystem::create_directories(kTestSaveDir, ec);

  tf::Executor executor;
  SaveManager sm;
  sm.Initialize(&executor);
  sm.SetSaveDirectory(kTestSaveDir);

  // 1. 全局档写出非空宝库、模板元数据与共享仓并完整恢复。
  ItemStorageService globalSource;
  CreateItemInSlot(globalSource, ContainerKind::Inventory, 0, 4101, 1001, 40,
                   Rarity::Legendary);
  const HeirloomTemplateMeta globalMeta =
      MakeMeta(2, 40, Rarity::Legendary, 123456, "Global Vault Blade");
  REQUIRE(globalSource.SealHeirloom(
              SlotRef{ContainerKind::Inventory, 0, 0, 0}, globalMeta) ==
          StorageError::Ok);
  CreateItemInSlot(globalSource, ContainerKind::SharedStash, 0, 4102, 3011,
                   10, Rarity::Common);

  entt::registry globalRegA;
  CreateSaveablePlayer(globalRegA, "GlobalA");
  sm.SetItemStorageService(&globalSource);
  REQUIRE(sm.saveGlobalAsync(globalRegA).get());

  ItemStorageService globalTarget;
  sm.SetItemStorageService(&globalTarget);
  entt::registry globalRegB;
  REQUIRE(sm.loadGlobal(globalRegB));
  REQUIRE(globalTarget.getHeirloomVaultSlots()[0]);
  CHECK(globalTarget.getHeirloomTemplateMeta()[0] == globalMeta);
  const ItemHandle restoredVault =
      globalTarget.getHeirloomVaultSlots()[0];
  CHECK(globalTarget.getStore().get(restoredVault)->baseId == 1001);
  const ItemHandle restoredShared =
      globalTarget.getSlotHandle(SlotRef{ContainerKind::SharedStash, 0, 0, 0});
  REQUIRE(restoredShared);
  CHECK(globalTarget.getStore().get(restoredShared)->instanceId == 4102);

  // 2. 角色档不包含宝库与共享仓区段，读档后活体宝库/共享仓保留。
  ItemStorageService charSource;
  CreateItemInSlot(charSource, ContainerKind::Inventory, 0, 5101, 1001, 50,
                   Rarity::Legendary);
  const HeirloomTemplateMeta charMeta =
      MakeMeta(2, 50, Rarity::Legendary, 222333, "Character Vault Blade");
  uint16_t charSealedSlot = 0;
  REQUIRE(charSource.SealHeirloom(
              SlotRef{ContainerKind::Inventory, 0, 0, 0}, charMeta,
              &charSealedSlot) == StorageError::Ok);
  uint16_t copySlot = 0;
  REQUIRE(charSource.GrantHeirloomCopy(charSealedSlot, &copySlot) ==
          StorageError::Ok);
  const ItemHandle copyHandle =
      charSource.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, copySlot});
  REQUIRE(copyHandle);
  charSource.setSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, copySlot},
                           ItemHandle{});
  charSource.setSlotHandle(
      SlotRef{ContainerKind::Equipment,
              static_cast<uint8_t>(EquipmentSlot::MainHand), 0, 0},
      copyHandle);
  CreateItemInSlot(charSource, ContainerKind::SharedStash, 0, 5102, 3011, 10,
                   Rarity::Common);

  entt::registry charRegA;
  CreateSaveablePlayer(charRegA, "CharA");
  sm.SetItemStorageService(&charSource);
  REQUIRE(sm.saveCharacterAsync(charRegA, 94).get());

  const std::string charBytes =
      ReadBinaryFile(std::filesystem::path(kTestSaveDir) / "slot_94.nmd");
  REQUIRE(charBytes.size() >= sizeof(FileHeader));
  FileHeader charHeader{};
  std::memcpy(&charHeader, charBytes.data(), sizeof(FileHeader));
  REQUIRE(charHeader.sectionCount > 0);
  std::vector<SectionHeader> charSections(charHeader.sectionCount);
  std::memcpy(charSections.data(), charBytes.data() + sizeof(FileHeader),
              charSections.size() * sizeof(SectionHeader));
  bool hasSharedSection = false;
  bool hasVaultSection = false;
  for (const auto &section : charSections) {
    hasSharedSection |=
        section.type == static_cast<uint32_t>(SectionType::SharedStash);
    hasVaultSection |=
        section.type == static_cast<uint32_t>(SectionType::HeirloomVault);
  }
  CHECK_FALSE(hasSharedSection);
  CHECK_FALSE(hasVaultSection);

  ItemStorageService liveStorage;
  CreateItemInSlot(liveStorage, ContainerKind::HeirloomVault, 0, 6101, 3011,
                   25, Rarity::Legendary);
  liveStorage.setHeirloomTemplateMeta(
      {MakeMeta(2, 25, Rarity::Legendary, 444555, "Live Vault")});
  CreateItemInSlot(liveStorage, ContainerKind::SharedStash, 0, 6102, 3011,
                   10, Rarity::Common);

  sm.SetItemStorageService(&liveStorage);
  entt::registry charRegB;
  REQUIRE(sm.loadCharacter(charRegB, 94));

  // 活体宝库与共享仓不被角色档覆盖。
  const ItemHandle liveVaultHandle = liveStorage.getHeirloomVaultSlots()[0];
  REQUIRE(liveVaultHandle);
  CHECK(liveStorage.getStore().get(liveVaultHandle)->instanceId == 6101);
  CHECK(liveStorage.getHeirloomTemplateMeta()[0].display_name == "Live Vault");
  const ItemHandle liveShared =
      liveStorage.getSlotHandle(SlotRef{ContainerKind::SharedStash, 0, 0, 0});
  REQUIRE(liveShared);
  CHECK(liveStorage.getStore().get(liveShared)->instanceId == 6102);

  // 角色穿戴的激活传家宝重载后投影出 active 组件并保持角色档独立。
  auto playerView = charRegB.view<PlayerTag>();
  REQUIRE(playerView.begin() != playerView.end());
  const entt::entity reloadedPlayer = *playerView.begin();
  auto *eq = charRegB.try_get<EquipmentComponent>(reloadedPlayer);
  REQUIRE(eq != nullptr);
  const entt::entity equipped = eq->Get(EquipmentSlot::MainHand);
  REQUIRE(charRegB.valid(equipped));
  const auto *hc = charRegB.try_get<HeirloomComponent>(equipped);
  REQUIRE(hc != nullptr);
  CHECK(hc->is_active_this_run);
  CHECK(hc->original_level_requirement == 50);
  auto *reloadedItem = charRegB.try_get<ItemComponent>(equipped);
  REQUIRE(reloadedItem != nullptr);
  CHECK(reloadedItem->itemLevel == 50);

  // 3. 损坏的全局档 fail-closed，不覆盖原文件。
  const std::filesystem::path globalPath =
      std::filesystem::path(kTestSaveDir) / "global.nmd";
  std::filesystem::remove(std::filesystem::path(kTestSaveDir) / "global.nmd.bak",
                          ec);
  const std::string originalGlobal = ReadBinaryFile(globalPath);
  REQUIRE(!originalGlobal.empty());
  std::string corrupt = originalGlobal;
  corrupt[sizeof(FileHeader) / 2] ^= 0xFF;
  WriteBinaryFile(globalPath, corrupt);

  ItemStorageService corruptTarget;
  sm.SetItemStorageService(&corruptTarget);
  entt::registry corruptReg;
  CHECK_FALSE(sm.loadGlobal(corruptReg));
  CHECK(ReadBinaryFile(globalPath) == corrupt);

  // 4. 恢复原全局档后，共享仓与宝库仍能正确加载。
  WriteBinaryFile(globalPath, originalGlobal);
  ItemStorageService reloadTarget;
  sm.SetItemStorageService(&reloadTarget);
  entt::registry reloadReg;
  REQUIRE(sm.loadGlobal(reloadReg));
  CHECK_FALSE(static_cast<bool>(corruptTarget.getHeirloomVaultSlots()[0]));
  CHECK(static_cast<bool>(reloadTarget.getHeirloomVaultSlots()[0]));
  CHECK(static_cast<bool>(
      reloadTarget.getSlotHandle(SlotRef{ContainerKind::SharedStash, 0, 0, 0})));

  std::filesystem::remove_all(kTestSaveDir, ec);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - HeirloomVaultState selection, seal "
          "and removal confirmation") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService storage;
  CreateItemInSlot(storage, ContainerKind::Inventory, 0, 7001, 1001, 30,
                   Rarity::Legendary);
  const HeirloomTemplateMeta meta =
      MakeMeta(2, 30, Rarity::Legendary, 1111, "Vault Entry");
  REQUIRE(storage.SealHeirloom(
              SlotRef{ContainerKind::Inventory, 0, 0, 0}, meta) ==
          StorageError::Ok);
  // 新局发放的激活副本位于背包 0 格；可再次封存的稀有装备位于 1 格。
  uint16_t copySlot = 0;
  REQUIRE(storage.GrantHeirloomCopy(0, &copySlot) == StorageError::Ok);
  const uint16_t activeCopySlot = copySlot;
  CreateItemInSlot(storage, ContainerKind::Inventory, 1, 7002, 1001, 28,
                   Rarity::Rare);

  const ItemTemplate *sealedTemplate = ItemTemplateRegistry::Get().find(1001);
  REQUIRE(sealedTemplate != nullptr);
  const std::string expectedSealName = sealedTemplate->name;
  HeirloomVault vaultView = BuildHeirloomVaultView(storage);
  SharedContext ctx;
  ctx.itemStorage = &storage;
  ctx.heirloomVault = &vaultView;

  StateManager stateManager(ctx);
  std::optional<uint16_t> selectionResult = 999;
  HeirloomVaultState selection(stateManager, ctx,
                               HeirloomVaultState::Mode::Selection,
                               [&](std::optional<uint16_t> value) {
                                 selectionResult = value;
                               });
  CHECK(selection.OnUpdateBlocksBelow());
  CHECK(selection.IsTransparent());
  selection.OnEnter();
  CHECK_FALSE(selection.OnUpdate(0.016f));
  CHECK(selection.ConfirmSelectionAtVaultIndex(0));
  REQUIRE(selectionResult.has_value());
  CHECK(*selectionResult == 0);

  selectionResult = 999;
  HeirloomVaultState selectionSkip(
      stateManager, ctx, HeirloomVaultState::Mode::Selection,
      [&](std::optional<uint16_t> value) { selectionResult = value; });
  selectionSkip.OnEnter();
  selectionSkip.SkipSelection();
  CHECK_FALSE(selectionResult.has_value());

  HeirloomVaultState altar(stateManager, ctx, HeirloomVaultState::Mode::Altar);
  altar.OnEnter();
  CHECK_FALSE(altar.OnUpdate(0.016f));
  CHECK_FALSE(altar.ConfirmSelectionAtVaultIndex(0));

  // 激活副本不能再次封存；普通 Rare 装备可封存并重建只读缓存。
  CHECK_FALSE(altar.SealBackpackSlot(activeCopySlot));
  CHECK(altar.SealBackpackSlot(1));
  CHECK(vaultView.size() == 2);
  CHECK(storage.getHeirloomVaultSlots()[1]);
  CHECK(storage.getHeirloomTemplateMeta()[1].display_name ==
        expectedSealName);

  // 移除需要二次确认，确认后销毁原件并刷新缓存。
  CHECK(altar.RequestRemoveSlot(0));
  CHECK(altar.HasPendingRemoval());
  CHECK(altar.PendingRemovalSlot() == 0);
  CHECK(altar.ConfirmPendingRemoval());
  CHECK_FALSE(altar.HasPendingRemoval());
  CHECK(vaultView.size() == 1);
  CHECK_FALSE(storage.getHeirloomVaultSlots()[0]);

  // Selection 模式不执行祭坛修改操作。
  CHECK_FALSE(selection.SealBackpackSlot(1));
  CHECK_FALSE(selection.RequestRemoveSlot(0));

  // 已失效槽位安全拒绝。
  CHECK_FALSE(altar.RequestRemoveSlot(5));
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - HeirloomVaultState full capacity "
          "selection and twentieth backpack entry") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService storage;
  // 填满 20 个宝库槽位，验证滚动列表末尾条目可被正确选择与移除。
  for (uint16_t i = 0; i < ItemStorageService::kHeirloomVaultCapacity; ++i) {
    REQUIRE(CreateItemInSlot(storage, ContainerKind::Inventory, i, 7500 + i,
                             1001, 30, Rarity::Legendary) != ItemHandle{});
    REQUIRE(storage.SealHeirloom(
                SlotRef{ContainerKind::Inventory, 0, 0, i},
                MakeMeta(1, 30, Rarity::Legendary, 2000 + i,
                         "Vault " + std::to_string(i))) == StorageError::Ok);
  }
  REQUIRE(storage.getHeirloomVaultSlots()[19]);

  // 背包填满 20 件可封存稀有装备，覆盖候选列表末尾条目。
  for (uint16_t i = 0; i < ItemStorageService::kInventoryCapacity; ++i) {
    REQUIRE(CreateItemInSlot(storage, ContainerKind::Inventory, i,
                             7700 + i, 1001, 28, Rarity::Rare) !=
            ItemHandle{});
  }

  HeirloomVault vaultView = BuildHeirloomVaultView(storage);
  SharedContext ctx;
  ctx.itemStorage = &storage;
  ctx.heirloomVault = &vaultView;
  StateManager stateManager(ctx);

  std::optional<uint16_t> selectionResult = 999;
  HeirloomVaultState selection(stateManager, ctx,
                               HeirloomVaultState::Mode::Selection,
                               [&](std::optional<uint16_t> value) {
                                 selectionResult = value;
                               });
  selection.OnEnter();
  REQUIRE(selection.SelectVaultIndex(19));
  REQUIRE(selection.ConfirmCurrentSelection());
  REQUIRE(selectionResult.has_value());
  CHECK(*selectionResult == 19);

  HeirloomVaultState altar(stateManager, ctx, HeirloomVaultState::Mode::Altar);
  altar.OnEnter();
  // 宝库已满时拒绝封存，即使操作的是背包第 20 条候选。
  CHECK_FALSE(altar.SealBackpackSlot(19));
  CHECK(vaultView.size() == 20);
  CHECK(storage.getSlotHandle(
      SlotRef{ContainerKind::Inventory, 0, 0, 19}));

  // 移除第 20 个宝库槽位后，背包第 20 条候选可封存入该空槽。
  REQUIRE(altar.SelectVaultIndex(19));
  REQUIRE(altar.RequestRemoveSelected());
  REQUIRE(altar.PendingRemovalSlot() == 19);
  REQUIRE(altar.ConfirmPendingRemoval());
  CHECK(vaultView.size() == 19);
  CHECK_FALSE(storage.getHeirloomVaultSlots()[19]);

  REQUIRE(altar.SealBackpackSlot(19));
  CHECK(vaultView.size() == 20);
  CHECK(storage.getHeirloomVaultSlots()[19]);
  CHECK_FALSE(storage.getSlotHandle(
      SlotRef{ContainerKind::Inventory, 0, 0, 19}));
  const ItemTemplate *weaponTemplate = ItemTemplateRegistry::Get().find(1001);
  REQUIRE(weaponTemplate != nullptr);
  CHECK(storage.getHeirloomTemplateMeta()[19].display_name ==
        weaponTemplate->name);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - active heirloom equip rules and "
          "dynamic stat scaling") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  entt::registry registry;
  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  auto &playerStats = registry.emplace<PlayerStats>(player);
  playerStats.level = 10;
  registry.emplace<PlayerLevel>(player, 10);
  registry.emplace<CombatStats>(player);
  registry.emplace<PrimaryStats>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);
  registry.emplace<InventoryComponent>(player);
  registry.emplace<EquipmentComponent>(player);
  registry.emplace<EndgameModifierRuntimeComponent>(player);
  StatsSystem::Initialize(registry);

  const entt::entity heirloomWeapon =
      ItemFactory::createWeapon(registry, 50, Rarity::Legendary);
  auto &weaponComp = registry.get<ItemComponent>(heirloomWeapon);
  auto &weaponHeirloom = registry.emplace<HeirloomComponent>(heirloomWeapon);
  weaponHeirloom.tier = 2;
  weaponHeirloom.original_level_requirement = 50;
  weaponHeirloom.is_active_this_run = true;
  weaponHeirloom.display_name = weaponComp.name;
  weaponHeirloom.original_rarity = static_cast<uint8_t>(Rarity::Legendary);
  const float baseAttack = weaponComp.attack;
  REQUIRE(baseAttack > 0.0f);

  // 低等级角色仍可穿戴激活传家宝（豁免等级限制）。
  REQUIRE(InventorySystem::equipItem(registry, player, heirloomWeapon,
                                     EquipmentSlot::MainHand));

  // 同时最多一件激活传家宝。
  const entt::entity secondActive =
      ItemFactory::createArmor(registry, 50, Rarity::Rare,
                               EquipmentSlot::Head);
  auto &headHeirloom = registry.emplace<HeirloomComponent>(secondActive);
  headHeirloom.tier = 1;
  headHeirloom.original_level_requirement = 50;
  headHeirloom.is_active_this_run = true;
  CHECK_FALSE(InventorySystem::equipItem(registry, player, secondActive,
                                         EquipmentSlot::Head));

  // 非激活高等级装备仍受等级限制。
  const entt::entity highLevelNormal =
      ItemFactory::createArmor(registry, 50, Rarity::Rare,
                               EquipmentSlot::Chest);
  CHECK_FALSE(InventorySystem::equipItem(registry, player, highLevelNormal,
                                         EquipmentSlot::Chest));

  // 属性缩放随等级重算：低等级压缩，满级恢复全量。
  StatsSystem::Recalculate(registry, player);
  const float lowAttack = registry.get<CombatStats>(player).max_weapon_damage;
  REQUIRE(lowAttack > 0.0f);
  const float expectedFactor =
      HeirloomScaling::calculateScalingFactor(10, 50);
  CHECK(expectedFactor < 1.0f);
  CHECK(expectedFactor >= HeirloomScaling::kMinScale);

  playerStats.level = 50;
  registry.get<PlayerLevel>(player).value = 50;
  StatsSystem::Recalculate(registry, player);
  const float highAttack = registry.get<CombatStats>(player).max_weapon_damage;
  REQUIRE(highAttack > 0.0f);
  CHECK(highAttack > lowAttack);
  CHECK(lowAttack == doctest::Approx(highAttack * expectedFactor).epsilon(0.01));

  // 激活副本禁止二次封存及自动进入共享仓。
  ItemStorageService storage;
  const ItemHandle h = CreateItemInSlot(storage, ContainerKind::Inventory, 0,
                                        8101, 1001, 50, Rarity::Legendary);
  ItemSideTableData side;
  side.heirloom_active_this_run = 1;
  storage.getStoreMutable().setSideTable(h, side);
  CHECK(storage.SealHeirloom(SlotRef{ContainerKind::Inventory, 0, 0, 0},
                             MakeMeta(2, 50, Rarity::Legendary, 0, "Dup")) !=
        StorageError::Ok);
  CHECK(storage.autoDeposit(SlotRef{ContainerKind::Inventory, 0, 0, 0},
                            ContainerKind::SharedStash) != StorageError::Ok);
  CHECK(storage.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}) == h);
  CHECK_FALSE(storage.getSlotHandle(SlotRef{ContainerKind::SharedStash, 0, 0, 0}));

  // M-1：激活副本只允许存在于角色背包/装备，所有非角色容器入口统一拒绝。
  CHECK(storage.canStoreItem(ContainerKind::Inventory, 0, 0, h));
  CHECK(storage.canStoreItem(ContainerKind::Equipment,
                             static_cast<uint8_t>(EquipmentSlot::MainHand), 0,
                             h));
  for (const ContainerKind kind :
       {ContainerKind::PersonalStash, ContainerKind::SharedStash,
        ContainerKind::MaterialBank, ContainerKind::HeirloomVault,
        ContainerKind::BagSlots}) {
    CHECK_FALSE(storage.canStoreItem(kind, 0, 0, h));
    CHECK(storage.moveItem(SlotRef{ContainerKind::Inventory, 0, 0, 0},
                           SlotRef{kind, 0, 0, 0}) != StorageError::Ok);
    CHECK(storage.autoDeposit(SlotRef{ContainerKind::Inventory, 0, 0, 0}, kind) !=
          StorageError::Ok);
    CHECK(storage.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}) ==
          h);
    CHECK_FALSE(storage.getSlotHandle(SlotRef{kind, 0, 0, 0}));
  }

  // 与非角色容器中的普通物品交换同样必须拒绝，双方句柄保持不变。
  ItemStorageService swapStorage;
  const ItemHandle activeSwap = CreateItemInSlot(
      swapStorage, ContainerKind::Inventory, 0, 8201, 1001, 50,
      Rarity::Legendary);
  swapStorage.getStoreMutable().setSideTable(activeSwap, side);
  const ItemHandle normalStash = CreateItemInSlot(
      swapStorage, ContainerKind::PersonalStash, 0, 8202, 1002, 10,
      Rarity::Common, 0, 0);
  CHECK(swapStorage.swapItem(SlotRef{ContainerKind::Inventory, 0, 0, 0},
                             SlotRef{ContainerKind::PersonalStash, 0, 0, 0}) !=
        StorageError::Ok);
  CHECK(swapStorage.getSlotHandle(
            SlotRef{ContainerKind::Inventory, 0, 0, 0}) == activeSwap);
  CHECK(swapStorage.getSlotHandle(
            SlotRef{ContainerKind::PersonalStash, 0, 0, 0}) == normalStash);
  StatsSystem::Shutdown(registry);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - achievements, leaderboard and toast "
          "queue") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  std::error_code ec;
  std::filesystem::remove_all(kTestSaveDir, ec);
  std::filesystem::create_directories(kTestSaveDir, ec);

  // 成就默认注册幂等、按句柄更新进度并只触发一次解锁回调。
  auto &achievements = AchievementSystem::Get();
  achievements.ClearAll();
  achievements.RegisterDefaultAchievements();
  const size_t firstCount = achievements.GetAllAchievements().size();
  CHECK(firstCount == static_cast<size_t>(AchievementId::Count));
  achievements.RegisterDefaultAchievements();
  CHECK(achievements.GetAllAchievements().size() == firstCount);

  int unlockCallbacks = 0;
  std::string lastUnlocked;
  achievements.SetUnlockCallback([&](const Achievement &a) {
    ++unlockCallbacks;
    lastUnlocked = a.id;
  });
  const AchievementHandle kill100 =
      achievements.GetDefaultHandle(AchievementId::Kill100Enemies);
  REQUIRE(kill100 != kInvalidAchievementHandle);
  CHECK_FALSE(achievements.UpdateProgress(kill100, 99));
  CHECK(unlockCallbacks == 0);
  CHECK(achievements.UpdateProgress(kill100, 1));
  CHECK(unlockCallbacks == 1);
  CHECK(lastUnlocked == "kill_100_enemies");
  CHECK_FALSE(achievements.UpdateProgress(kill100, 5));
  CHECK(unlockCallbacks == 1);

  // 成就持久化与损坏档初始化（在隔离工作目录中验证固定保存路径）。
  achievements.ClearAll();
  achievements.RegisterDefaultAchievements();
  CHECK(achievements.UpdateProgress(AchievementId::FirstBlood, 1));
  CHECK_FALSE(achievements.UpdateProgress(
      achievements.GetDefaultHandle(AchievementId::Kill100Enemies), 7));
  {
    ScopedWorkingDirectory cwd(
        std::filesystem::path(kTestSaveDir) / "achievement_cwd");
    achievements.ClearAll();
    achievements.RegisterDefaultAchievements();
    achievements.UpdateProgress(AchievementId::FirstBlood, 1);
    achievements.UpdateProgress(
        achievements.GetDefaultHandle(AchievementId::Kill100Enemies), 7);
    REQUIRE(achievements.Save());

    achievements.ClearAll();
    achievements.RegisterDefaultAchievements();
    REQUIRE(achievements.Load());
    const Achievement *firstBlood =
        achievements.GetAchievement("first_blood");
    REQUIRE(firstBlood != nullptr);
    CHECK(firstBlood->unlocked);
    const Achievement *killProgress =
        achievements.GetAchievement("kill_100_enemies");
    REQUIRE(killProgress != nullptr);
    CHECK(killProgress->current_progress == 7);
    CHECK_FALSE(killProgress->unlocked);

    // 损坏档保留当前状态；首次保存前备份原档再覆盖。
    WriteBinaryFile("saves/achievements.json", "{ broken json");
    CHECK_FALSE(achievements.Load());
    CHECK(achievements.GetAchievement("first_blood")->unlocked);
    REQUIRE(achievements.Save());
    CHECK(ReadBinaryFile("saves/achievements.json.corrupt.bak") ==
          "{ broken json");
    CHECK(ReadBinaryFile("saves/achievements.json").find("broken") ==
          std::string::npos);

    // 结构损坏/非法字段均整份拒绝，保留当前状态与原文件；成功保存才清失败状态并备份。
    for (const char *bad :
         {"[]", "{\"version\":1,\"achievements\":{}}",
          "{\"version\":1,\"achievements\":[1]}",
          "{\"version\":2,\"achievements\":[]}"}) {
      std::filesystem::remove_all("saves/achievements.json.corrupt.bak", ec);
      WriteBinaryFile("saves/achievements.json", bad);
      CHECK_FALSE(achievements.Load());
      CHECK(achievements.GetAchievement("first_blood")->unlocked);
      CHECK(ReadBinaryFile("saves/achievements.json") == bad);
      REQUIRE(achievements.Save());
      CHECK(ReadBinaryFile("saves/achievements.json.corrupt.bak") == bad);
    }

    // 备份失败时保存返回 false，失败状态不清除；下一次成功保存仍备份损坏原档。
    WriteBinaryFile("saves/achievements.json", "corrupt-before-save-failure");
    CHECK_FALSE(achievements.Load());
    std::filesystem::remove_all("saves/achievements.json.corrupt.bak", ec);
    std::filesystem::create_directories("saves/achievements.json.corrupt.bak");
    CHECK_FALSE(achievements.Save());
    CHECK(ReadBinaryFile("saves/achievements.json") ==
          "corrupt-before-save-failure");
    std::filesystem::remove_all("saves/achievements.json.corrupt.bak");
    REQUIRE(achievements.Save());
    CHECK(ReadBinaryFile("saves/achievements.json.corrupt.bak") ==
          "corrupt-before-save-failure");

    // 缺失文件按默认空进度初始化。
    std::filesystem::remove("saves/achievements.json", ec);
    achievements.ClearAll();
    achievements.RegisterDefaultAchievements();
    CHECK(achievements.Load());
    CHECK_FALSE(achievements.GetAchievement("first_blood")->unlocked);
  }

  // 排行榜排序、原子持久化与缺失/损坏文件初始化。
  auto &leaderboard = LeaderboardSystem::Get();
  const std::filesystem::path lbPath =
      std::filesystem::path(kTestSaveDir) / "leaderboard.json";
  std::filesystem::remove(lbPath, ec);
  leaderboard.clear();
  CHECK(leaderboard.load(lbPath.string()));
  CHECK(leaderboard.size() == 0);
  leaderboard.addEntry({"Veteran", 50, 900.0f, 25, 100});
  leaderboard.addEntry({"Rookie", 30, 1200.0f, 10, 200});
  leaderboard.addEntry({"Elite", 50, 1400.0f, 30, 300});
  REQUIRE(leaderboard.save(lbPath.string()));
  REQUIRE(leaderboard.load(lbPath.string()));
  REQUIRE(leaderboard.size() == 3);
  const auto top = leaderboard.getTopByFloor(10);
  REQUIRE(top.size() == 3);
  CHECK(top[0].highest_floor == 50);
  CHECK(top[1].highest_floor == 50);
  CHECK(top[2].highest_floor == 30);
  const auto topDps = leaderboard.getTopByDPS(1);
  REQUIRE(topDps.size() == 1);
  CHECK(topDps[0].player_name == "Elite");

  WriteBinaryFile(lbPath, "{ invalid json");
  CHECK_FALSE(leaderboard.load(lbPath.string()));
  CHECK(leaderboard.size() == 0);
  REQUIRE(leaderboard.save(lbPath.string()));
  CHECK(std::filesystem::exists(lbPath.string() + ".corrupt.bak"));
  CHECK(ReadBinaryFile(lbPath.string() + ".corrupt.bak") == "{ invalid json");
  CHECK(leaderboard.load(lbPath.string()));
  CHECK(leaderboard.size() == 0);

  // M-8：结构损坏与字段越界均拒绝，缺失/非数组/错误类型不得静默成功。
  for (const char *bad :
       {"[]", "{\"version\":1}", "{\"version\":1,\"entries\":{}}",
        "{\"version\":1,\"entries\":[{\"name\":5}]}",
        "{\"version\":1,\"entries\":[{\"name\":\"x\",\"floor\":-1,"
        "\"dps\":1,\"corruption\":0,\"time\":0}]}",
        "{\"version\":2,\"entries\":[]}"}) {
    std::filesystem::remove_all(lbPath.string() + ".corrupt.bak", ec);
    WriteBinaryFile(lbPath, bad);
    leaderboard.clear();
    CHECK_FALSE(leaderboard.load(lbPath.string()));
    CHECK(leaderboard.size() == 0);
    CHECK(ReadBinaryFile(lbPath) == bad);
    REQUIRE(leaderboard.save(lbPath.string()));
    CHECK(ReadBinaryFile(lbPath.string() + ".corrupt.bak") == bad);
  }

  // 失败保存不得清 loadFailed；修复备份目标后再次成功保存才完成覆盖。
  WriteBinaryFile(lbPath, "leaderboard-corrupt-marker");
  CHECK_FALSE(leaderboard.load(lbPath.string()));
  std::filesystem::remove_all(lbPath.string() + ".corrupt.bak", ec);
  std::filesystem::create_directories(lbPath.string() + ".corrupt.bak");
  CHECK_FALSE(leaderboard.save(lbPath.string()));
  CHECK(ReadBinaryFile(lbPath) == "leaderboard-corrupt-marker");
  std::filesystem::remove_all(lbPath.string() + ".corrupt.bak");
  REQUIRE(leaderboard.save(lbPath.string()));
  CHECK(ReadBinaryFile(lbPath.string() + ".corrupt.bak") ==
        "leaderboard-corrupt-marker");
  CHECK(leaderboard.load(lbPath.string()));

  // Toast 固定容量队列。
  ui::GameUiHost host;
  host.ClearToasts();
  CHECK(host.ActiveToastCount() == 0);
  for (int i = 0; i < 10; ++i) {
    host.PushToast("toast-" + std::to_string(i));
  }
  CHECK(host.ActiveToastCount() == 8);
  CHECK_FALSE(host.HasToast("toast-0"));
  CHECK(host.HasToast("toast-9"));
  host.ClearToasts();
  CHECK(host.ActiveToastCount() == 0);

  achievements.ClearUnlockCallback();
  achievements.ClearAll();
  leaderboard.clear();
  std::filesystem::remove_all(kTestSaveDir, ec);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - heirloom full snapshot roundtrip and "
          "64-bit instance identity") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();
  std::error_code ec;
  const std::filesystem::path dir =
      std::filesystem::path(kTestSaveDir) / "snapshot_identity";
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);

  tf::Executor executor;
  SaveManager sm;
  sm.Initialize(&executor);
  sm.SetSaveDirectory(dir.string());
  ItemStorageService storage;
  sm.SetItemStorageService(&storage);

  entt::registry reg;
  const entt::entity player = CreateSaveablePlayer(reg, "SnapshotHero");
  auto &inv = reg.emplace<InventoryComponent>(player);
  auto &equip = reg.emplace<EquipmentComponent>(player);
  const entt::entity item =
      ItemFactory::createWeapon(reg, 40, Rarity::Legendary);
  auto &itemComp = reg.get<ItemComponent>(item);
  itemComp.itemLevel = 55; // 升级后的实例等级不得改写模板原始需求。
  auto &hc = reg.emplace<HeirloomComponent>(item);
  hc.tier = 3;
  hc.original_level_requirement = 45;
  hc.original_rarity = static_cast<uint8_t>(Rarity::Mythic);
  hc.created_timestamp = 54321;
  hc.display_name = "星陨·传家宝";
  hc.is_active_this_run = true;
  inv.items[0] = item;
  REQUIRE(sm.saveCharacterAsync(reg, 77).get());

  const ItemHandle savedHandle =
      storage.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0});
  REQUIRE(savedHandle);
  const ItemSideTableData *savedSide =
      storage.getStore().getSideTable(savedHandle);
  REQUIRE(savedSide != nullptr);
  REQUIRE(savedSide->has_heirloom_template_snapshot != 0);
  CHECK(savedSide->heirloom_template_snapshot.tier == 3);
  CHECK(savedSide->heirloom_template_snapshot.original_level_requirement == 45);
  CHECK(savedSide->heirloom_template_snapshot.original_rarity ==
        static_cast<uint8_t>(Rarity::Mythic));
  CHECK(savedSide->heirloom_template_snapshot.created_timestamp == 54321);
  CHECK(savedSide->heirloom_template_snapshot.display_name == "星陨·传家宝");

  // 读档环境没有任何宝库原件，仍应从实例完整快照恢复，不能按 baseId/等级匹配。
  ItemStorageService loadedStorage;
  sm.SetItemStorageService(&loadedStorage);
  entt::registry loadedReg;
  REQUIRE(sm.loadCharacter(loadedReg, 77));
  auto playerView = loadedReg.view<PlayerTag>();
  REQUIRE(playerView.begin() != playerView.end());
  auto &loadedInv =
      loadedReg.get<InventoryComponent>(*playerView.begin());
  const entt::entity loadedItem = loadedInv.items[0];
  REQUIRE(loadedItem != entt::null);
  const auto &loadedItemComp = loadedReg.get<ItemComponent>(loadedItem);
  CHECK(loadedItemComp.itemLevel == 55);
  CHECK(loadedItemComp.name == "星陨·传家宝");
  const auto &loadedHc = loadedReg.get<HeirloomComponent>(loadedItem);
  CHECK(loadedHc.tier == 3);
  CHECK(loadedHc.original_level_requirement == 45);
  CHECK(loadedHc.original_rarity == static_cast<uint8_t>(Rarity::Mythic));
  CHECK(loadedHc.created_timestamp == 54321);
  CHECK(loadedHc.display_name == "星陨·传家宝");
  CHECK(loadedHc.is_active_this_run);

  // M-6：低 32 位相同、完整 64 位不同的实例不能互相覆盖/重复创建。
  ItemStorageService identityStorage;
  constexpr uint64_t kLowId = 7;
  constexpr uint64_t kHighId = (uint64_t{1} << 32) | kLowId;
  const ItemHandle lowHandle = CreateItemInSlot(
      identityStorage, ContainerKind::Inventory, 1, kLowId, 1001, 10,
      Rarity::Common);
  const ItemHandle highHandle = CreateItemInSlot(
      identityStorage, ContainerKind::Inventory, 0, kHighId, 1002, 20,
      Rarity::Rare);
  entt::registry identityReg;
  const entt::entity identityPlayer =
      CreateSaveablePlayer(identityReg, "IdentityHero");
  auto &identityInv = identityReg.emplace<InventoryComponent>(identityPlayer);
  const entt::entity lowEntity =
      ItemFactory::createWeapon(identityReg, 10, Rarity::Common);
  const entt::entity highEntity =
      ItemFactory::createWeapon(identityReg, 20, Rarity::Rare);
  identityInv.items[0] = highEntity;
  identityInv.items[1] = lowEntity;
  identityReg.get<ItemComponent>(highEntity).persistentInstanceId = kHighId;
  identityReg.get<ItemComponent>(lowEntity).persistentInstanceId = kLowId;
  REQUIRE(SyncRuntimeInventoryAndEquipmentToStorage(identityReg,
                                                    identityStorage));
  CHECK(identityStorage.getSlotHandle(
            SlotRef{ContainerKind::Inventory, 0, 0, 0}) == highHandle);
  CHECK(identityStorage.getSlotHandle(
            SlotRef{ContainerKind::Inventory, 0, 0, 1}) == lowHandle);
  CHECK(identityStorage.getStore().activeCount() == 2);
  CHECK(identityStorage.getStore().get(highHandle)->instanceId == kHighId);
  CHECK(identityStorage.getStore().get(lowHandle)->instanceId == kLowId);
  CHECK(identityReg.get<ItemComponent>(highEntity).persistentInstanceId ==
        kHighId);
  CHECK(identityReg.get<ItemComponent>(lowEntity).persistentInstanceId ==
        kLowId);

  std::filesystem::remove_all(kTestSaveDir, ec);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - real combat dispatcher unlocks "
          "achievements and toasts") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();
  auto &achievements = AchievementSystem::Get();
  achievements.ClearAll();
  achievements.RegisterDefaultAchievements();
  CombatEventDispatcher::Clear();

  ui::GameUiHost host;
  host.ClearToasts();
  InstallGameplayAchievementToastCallback(host);
  const uint32_t handlerId = CombatEventDispatcher::Register(
      CombatEventType::OnKill,
      [](entt::registry &registry, const CombatEvent &event) {
        HandleGameplayAchievementKillEvent(registry, event);
      },
      10);

  entt::registry registry;
  const entt::entity player = CreateSaveablePlayer(registry, "DispatcherHero");
  const entt::entity boss = registry.create();
  registry.emplace<EnemyRarityComponent>(boss, EnemyRarityComponent::BOSS);
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateOnKill(player, boss));
  CHECK(achievements.GetAchievement("first_blood") != nullptr);
  CHECK(achievements.GetAchievement("first_blood")->unlocked);
  CHECK(achievements.GetAchievement("first_boss") != nullptr);
  CHECK(achievements.GetAchievement("first_boss")->unlocked);
  CHECK(host.ActiveToastCount() == 2);
  CHECK(host.HasToast("成就解锁：初尝鲜血"));
  CHECK(host.HasToast("成就解锁：首领克星"));

  // 已解锁成就不再重复推送 Toast，Toast 生命周期独立于状态 Update 调用。
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateOnKill(player, boss));
  CHECK(host.ActiveToastCount() == 2);
  host.TickToasts(4.0f);
  CHECK(host.ActiveToastCount() == 0);

  CombatEventDispatcher::Unregister(CombatEventType::OnKill, handlerId);
  CombatEventDispatcher::Clear();
  achievements.ClearUnlockCallback();
  achievements.ClearAll();
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - SharedContext vault cache rebuild "
          "and pending new-game grant") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  std::error_code ec;
  const std::filesystem::path ctxDir =
      std::filesystem::path(kTestSaveDir) / "ctx";
  std::filesystem::remove_all(ctxDir, ec);
  std::filesystem::create_directories(ctxDir, ec);

  tf::Executor executor;
  SaveManager sm;
  sm.Initialize(&executor);
  sm.SetSaveDirectory(ctxDir.string());

  ItemStorageService source;
  CreateItemInSlot(source, ContainerKind::Inventory, 0, 9201, 1001, 40,
                   Rarity::Legendary);
  REQUIRE(source.SealHeirloom(
              SlotRef{ContainerKind::Inventory, 0, 0, 0},
              MakeMeta(2, 40, Rarity::Legendary, 445566, "Ctx Cache")) ==
          StorageError::Ok);
  sm.SetItemStorageService(&source);
  entt::registry sourceReg;
  REQUIRE(sm.saveGlobalAsync(sourceReg).get());

  ItemStorageService target;
  entt::registry targetReg;
  HeirloomVault vaultCache;
  SharedContext ctx;
  ctx.registry = &targetReg;
  ctx.itemStorage = &target;
  ctx.heirloomVault = &vaultCache;
  targetReg.ctx().emplace<SharedContext *>(&ctx);
  sm.SetItemStorageService(&target);
  REQUIRE(sm.loadGlobal(targetReg));
  REQUIRE(vaultCache.size() == 1);
  REQUIRE(vaultCache.getHeirloom(0) != nullptr);
  CHECK(vaultCache.getHeirloom(0)->slot_index == 0);
  CHECK(vaultCache.getHeirloom(0)->heirloom.display_name == "Ctx Cache");

  // 新局待发放选择消费一次：投影激活副本、保留宝库原件并刷新缓存。
  ctx.pendingHeirloomGrant = true;
  ctx.pendingHeirloomSlot = 0;
  InventoryComponent inventory;
  const size_t initialItemSlots = inventory.items.size();
  const entt::entity granted =
      ConsumePendingHeirloomGrant(targetReg, ctx, inventory);
  REQUIRE(granted != entt::null);
  CHECK_FALSE(ctx.pendingHeirloomGrant);
  CHECK(ctx.pendingHeirloomSlot == 0);
  REQUIRE(inventory.items.size() == initialItemSlots);
  CHECK(inventory.items[0] == granted);
  CHECK(inventory.items.back() == entt::null);
  REQUIRE(targetReg.all_of<HeirloomComponent>(granted));
  const auto &grantedHeirloom = targetReg.get<HeirloomComponent>(granted);
  CHECK(grantedHeirloom.is_active_this_run);
  CHECK(grantedHeirloom.original_level_requirement == 40);
  CHECK(vaultCache.size() == 1);
  CHECK(static_cast<bool>(target.getHeirloomVaultSlots()[0]));
  const ItemHandle grantedStorageHandle =
      target.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0});
  REQUIRE(grantedStorageHandle);
  const ItemSideTableData *grantedSide =
      target.getStore().getSideTable(grantedStorageHandle);
  REQUIRE(grantedSide != nullptr);
  CHECK(grantedSide->heirloom_active_this_run == 1);
  CHECK(ConsumePendingHeirloomGrant(targetReg, ctx, inventory) == entt::null);
  CHECK(inventory.items.size() == initialItemSlots);

  // 无全局档时清空宝库槽位与派生缓存。
  SaveManager emptySm;
  emptySm.Initialize(&executor);
  emptySm.SetSaveDirectory(
      (std::filesystem::path(kTestSaveDir) / "ctx_empty").string());
  ItemStorageService staleStorage;
  CreateItemInSlot(staleStorage, ContainerKind::Inventory, 0, 9301, 1001, 20,
                   Rarity::Rare);
  REQUIRE(staleStorage.SealHeirloom(
              SlotRef{ContainerKind::Inventory, 0, 0, 0},
              MakeMeta(1, 20, Rarity::Rare, 1, "Stale")) == StorageError::Ok);
  HeirloomVault staleCache = BuildHeirloomVaultView(staleStorage);
  REQUIRE(staleCache.size() == 1);
  entt::registry emptyReg;
  SharedContext emptyCtx;
  emptyCtx.registry = &emptyReg;
  emptyCtx.itemStorage = &staleStorage;
  emptyCtx.heirloomVault = &staleCache;
  emptyReg.ctx().emplace<SharedContext *>(&emptyCtx);
  emptySm.SetItemStorageService(&staleStorage);
  REQUIRE(emptySm.loadGlobal(emptyReg));
  CHECK(staleCache.size() == 0);
  CHECK_FALSE(static_cast<bool>(staleStorage.getHeirloomVaultSlots()[0]));

  std::filesystem::remove_all(kTestSaveDir, ec);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - real ECS altar seal, stash guard and "
          "backpack persistence") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  std::error_code ec;
  const std::filesystem::path dir =
      std::filesystem::path(kTestSaveDir) / "real_paths";
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);

  // 1. 正式 StashSystem 入口拒绝激活传家宝副本。
  {
    entt::registry stashReg;
    const entt::entity active =
        ItemFactory::createWeapon(stashReg, 30, Rarity::Legendary);
    auto &hc = stashReg.emplace<HeirloomComponent>(active);
    hc.is_active_this_run = true;
    hc.original_level_requirement = 30;
    CHECK_FALSE(StashSystem::canStoreItem(stashReg, active));
    const entt::entity normal =
        ItemFactory::createWeapon(stashReg, 30, Rarity::Rare);
    CHECK(StashSystem::canStoreItem(stashReg, normal));
  }

  // 2. 真实 ECS 背包物品经祭坛封存进存储轨，消耗原件并刷新只读缓存。
  {
    entt::registry registry;
    const entt::entity player = CreateSaveablePlayer(registry, "AltarHero");
    auto &inv = registry.emplace<InventoryComponent>(player);
    const entt::entity rareItem =
        ItemFactory::createWeapon(registry, 31, Rarity::Rare);
    inv.items[0] = rareItem;
    const ItemComponent &itemComp = registry.get<ItemComponent>(rareItem);
    const std::string expectedName = itemComp.name;
    const float expectedAttack = itemComp.attack;

    ItemStorageService storage;
    HeirloomVault vaultView = BuildHeirloomVaultView(storage);
    SharedContext ctx;
    ctx.registry = &registry;
    ctx.itemStorage = &storage;
    ctx.heirloomVault = &vaultView;
    registry.ctx().emplace<SharedContext *>(&ctx);
    StateManager stateManager(ctx);
    HeirloomVaultState altar(stateManager, ctx,
                             HeirloomVaultState::Mode::Altar);
    altar.OnEnter();
    REQUIRE(altar.SealBackpackSlot(0));
    CHECK(vaultView.size() == 1);
    CHECK(inv.items[0] == entt::null);
    CHECK_FALSE(registry.valid(rareItem));
    REQUIRE(storage.getHeirloomVaultSlots()[0]);
    CHECK(storage.getHeirloomTemplateMeta()[0].display_name == expectedName);
    const ItemInstance *vaultInst =
        storage.getStore().get(storage.getHeirloomVaultSlots()[0]);
    REQUIRE(vaultInst != nullptr);
    CHECK(vaultInst->attack == doctest::Approx(expectedAttack));
  }

  // 3. 背包内激活传家宝副本经角色档保存/重载后仍回到 ECS 背包并可识别。
  {
    tf::Executor executor;
    SaveManager sm;
    sm.Initialize(&executor);
    sm.SetSaveDirectory(dir.string());

    ItemStorageService storage;
    sm.SetItemStorageService(&storage);
    entt::registry reg;
    const entt::entity player = CreateSaveablePlayer(reg, "BagHero");
    auto &inv = reg.emplace<InventoryComponent>(player);
    const entt::entity item =
        ItemFactory::createWeapon(reg, 50, Rarity::Legendary);
    auto &hc = reg.emplace<HeirloomComponent>(item);
    hc.tier = 2;
    hc.original_level_requirement = 50;
    hc.is_active_this_run = true;
    hc.created_timestamp = 123456;
    hc.display_name = "Bag Heirloom";
    hc.original_rarity = static_cast<uint8_t>(Rarity::Legendary);
    inv.items[3] = item;
    const ItemComponent savedItem = reg.get<ItemComponent>(item);
    const HeirloomTemplateMeta templateMeta = MakeMeta(
        2, static_cast<uint8_t>(savedItem.itemLevel),
        Rarity::Legendary, 123456, "Bag Heirloom");
    CreateItemInSlot(storage, ContainerKind::HeirloomVault, 0, 9901,
                     savedItem.baseId, savedItem.itemLevel, Rarity::Legendary);
    storage.setHeirloomTemplateMeta({templateMeta});
    REQUIRE(sm.saveCharacterAsync(reg, 93).get());

    ItemStorageService loadedStorage;
    CreateItemInSlot(loadedStorage, ContainerKind::HeirloomVault, 0, 9901,
                     savedItem.baseId, savedItem.itemLevel, Rarity::Legendary);
    loadedStorage.setHeirloomTemplateMeta({templateMeta});
    sm.SetItemStorageService(&loadedStorage);
    entt::registry loadedReg;
    REQUIRE(sm.loadCharacter(loadedReg, 93));
    auto playerView = loadedReg.view<PlayerTag>();
    REQUIRE(playerView.begin() != playerView.end());
    auto &loadedInv = loadedReg.get<InventoryComponent>(*playerView.begin());
    const entt::entity loadedItem = loadedInv.items[3];
    REQUIRE(loadedItem != entt::null);
    REQUIRE(loadedReg.valid(loadedItem));
    const auto *loadedItemComp = loadedReg.try_get<ItemComponent>(loadedItem);
    REQUIRE(loadedItemComp != nullptr);
    CHECK(loadedItemComp->itemLevel == savedItem.itemLevel);
    const auto *loadedHc = loadedReg.try_get<HeirloomComponent>(loadedItem);
    REQUIRE(loadedHc != nullptr);
    CHECK(loadedHc->is_active_this_run);
    CHECK(loadedHc->created_timestamp == 123456);
    CHECK(loadedHc->display_name == "Bag Heirloom");
    const ItemHandle loadedHandle = loadedStorage.getSlotHandle(
        SlotRef{ContainerKind::Inventory, 0, 0, 3});
    REQUIRE(loadedHandle);
    const ItemSideTableData *loadedSide =
        loadedStorage.getStore().getSideTable(loadedHandle);
    REQUIRE(loadedSide != nullptr);
    CHECK(loadedSide->heirloom_active_this_run == 1);
  }

  std::filesystem::remove_all(kTestSaveDir, ec);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - ECS item side data, socketed rune and "
          "64-bit instance ids survive character save") {
  TestSetupScope scope;
  std::error_code ec;
  const std::filesystem::path dir =
      std::filesystem::path(kTestSaveDir) / "ecs_item_side_data";
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);

  tf::Executor executor(1);
  SaveManager sm;
  sm.Initialize(&executor);
  sm.SetSaveDirectory(dir.string());
  ItemStorageService storage;
  sm.SetItemStorageService(&storage);

  entt::registry reg;
  const entt::entity player = CreateSaveablePlayer(reg, "SideDataHero");
  auto &inv = reg.emplace<InventoryComponent>(player);
  const entt::entity weapon =
      ItemFactory::createWeapon(reg, 40, Rarity::Rare);
  auto &item = reg.get<ItemComponent>(weapon);

  constexpr uint64_t kLowId = 0x23456789ULL;
  constexpr uint64_t kWeaponInstanceId = 0x1111222200000000ULL | kLowId;
  constexpr uint64_t kRuneInstanceId = 0x9999888800000000ULL | kLowId;
  item.id = static_cast<uint32_t>(kLowId);
  item.persistentInstanceId = kWeaponInstanceId;
  // 清空工厂随机生成的词缀/插槽，构造确定性的侧表往返载荷。
  item.implicits.clear();
  item.affixes.clear();
  item.conversions.clear();
  item.damage_modifiers.clear();
  item.skill_modifiers.clear();
  item.sockets.clear();
  item.socketCount = 0;

  Affix implicit;
  implicit.type = AffixType::Strength;
  implicit.value = 4.0f;
  implicit.tier = 1;
  item.implicits.push_back(implicit);

  Affix sideAffix;
  sideAffix.type = AffixType::Count;
  sideAffix.modifier_record_ids = {700001u, 700002u};
  sideAffix.status_skill_ids = {3001u};
  sideAffix.granted_active_skill_id = 1001u;
  item.affixes.push_back(sideAffix);

  StatConversion conversion;
  conversion.source = StatType::FireDamage;
  conversion.target = StatType::ColdDamage;
  conversion.ratio = 0.25f;
  item.conversions.push_back(conversion);

  DamageModifier damageModifier;
  damageModifier.value = 5.0f;
  item.damage_modifiers.push_back(damageModifier);

  ItemSkillModifier skillModifier;
  skillModifier.target_skill_id = 1002u;
  skillModifier.flat_cooldown_delta = -0.2f;
  item.skill_modifiers.push_back(skillModifier);

  const entt::entity rune = reg.create();
  ItemComponent runeItem;
  runeItem.id = static_cast<uint32_t>(kLowId);
  runeItem.persistentInstanceId = kRuneInstanceId;
  runeItem.baseId = 990001;
  runeItem.type = ItemType::Material;
  runeItem.slot = EquipmentSlot::None;
  runeItem.quantity = 1;
  runeItem.maxStack = 99;
  runeItem.itemLevel = 10;
  runeItem.rarity = Rarity::Rare;
  runeItem.name = "Test Rune";
  reg.emplace<ItemComponent>(rune, std::move(runeItem));
  auto &runeComp = reg.emplace<RuneComponent>(rune);
  Affix runeEffect;
  runeEffect.type = AffixType::Count;
  runeEffect.modifier_record_ids = {710001u, 710002u};
  runeEffect.status_skill_ids = {3002u};
  runeEffect.granted_active_skill_id = 1002u;
  runeComp.weaponEffects.push_back(runeEffect);

  item.sockets.push_back(rune);
  item.socketCount = 1;
  inv.items[0] = weapon;

  REQUIRE(sm.saveCharacterAsync(reg, 94).get());

  ItemStorageService loadedStorage;
  sm.SetItemStorageService(&loadedStorage);
  entt::registry loadedReg;
  REQUIRE(sm.loadCharacter(loadedReg, 94));

  const ItemHandle weaponHandle = loadedStorage.getSlotHandle(
      SlotRef{ContainerKind::Inventory, 0, 0, 0});
  REQUIRE(weaponHandle);
  const ItemInstance *weaponInst =
      loadedStorage.getStore().get(weaponHandle);
  REQUIRE(weaponInst != nullptr);
  CHECK(weaponInst->instanceId == kWeaponInstanceId);
  REQUIRE(weaponInst->socketCount == 1);
  const ItemHandle runeHandle = weaponInst->sockets[0];
  REQUIRE(runeHandle);
  const ItemInstance *runeInst = loadedStorage.getStore().get(runeHandle);
  REQUIRE(runeInst != nullptr);
  CHECK(runeInst->instanceId == kRuneInstanceId);

  const ItemSideTableData *weaponSide =
      loadedStorage.getStore().getSideTable(weaponHandle);
  REQUIRE(weaponSide != nullptr);
  REQUIRE(weaponSide->runtime_implicits.size() == 1);
  CHECK(weaponSide->runtime_implicits[0].type == AffixType::Strength);
  CHECK(weaponSide->runtime_implicits[0].value == 4.0f);
  CHECK(weaponSide->modifier_record_ids ==
        std::vector<uint32_t>({700001u, 700002u}));
  CHECK(weaponSide->status_skill_ids == std::vector<uint32_t>({3001u}));
  CHECK(weaponSide->granted_active_skill_id == 1001u);
  REQUIRE(weaponSide->conversions.size() == 1);
  CHECK(weaponSide->conversions[0].ratio == 0.25f);
  REQUIRE(weaponSide->damage_modifiers.size() == 1);
  CHECK(weaponSide->damage_modifiers[0].value == 5.0f);
  REQUIRE(weaponSide->skill_modifiers.size() == 1);
  CHECK(weaponSide->skill_modifiers[0].target_skill_id == 1002u);

  const ItemSideTableData *runeSide =
      loadedStorage.getStore().getSideTable(runeHandle);
  REQUIRE(runeSide != nullptr);
  CHECK(runeSide->modifier_record_ids ==
        std::vector<uint32_t>({710001u, 710002u}));
  CHECK(runeSide->status_skill_ids == std::vector<uint32_t>({3002u}));
  CHECK(runeSide->granted_active_skill_id == 1002u);

  auto playerView = loadedReg.view<PlayerTag>();
  REQUIRE(playerView.begin() != playerView.end());
  auto &loadedInv = loadedReg.get<InventoryComponent>(*playerView.begin());
  const entt::entity loadedWeapon = loadedInv.items[0];
  REQUIRE(loadedWeapon != entt::null);
  REQUIRE(loadedReg.valid(loadedWeapon));
  const auto *loadedItem = loadedReg.try_get<ItemComponent>(loadedWeapon);
  REQUIRE(loadedItem != nullptr);
  CHECK(loadedItem->persistentInstanceId == kWeaponInstanceId);
  REQUIRE(loadedItem->implicits.size() == 1);
  CHECK(loadedItem->implicits[0].type == AffixType::Strength);
  CHECK(loadedItem->implicits[0].value == 4.0f);
  bool foundCountAffix = false;
  for (const Affix &affix : loadedItem->affixes) {
    if (affix.type == AffixType::Count) {
      foundCountAffix = true;
      CHECK(affix.modifier_record_ids ==
            std::vector<uint32_t>({700001u, 700002u}));
      CHECK(affix.status_skill_ids == std::vector<uint32_t>({3001u}));
      CHECK(affix.granted_active_skill_id == 1001u);
    }
  }
  CHECK(foundCountAffix);
  CHECK(loadedItem->conversions.size() == 1);
  CHECK(loadedItem->damage_modifiers.size() == 1);
  CHECK(loadedItem->skill_modifiers.size() == 1);
  REQUIRE(loadedItem->sockets.size() == 1);
  const entt::entity loadedRune = loadedItem->sockets[0];
  REQUIRE(loadedRune != entt::null);
  REQUIRE(loadedReg.valid(loadedRune));
  const auto *loadedRuneItem = loadedReg.try_get<ItemComponent>(loadedRune);
  REQUIRE(loadedRuneItem != nullptr);
  CHECK(loadedRuneItem->persistentInstanceId == kRuneInstanceId);
  const auto *loadedRuneComp = loadedReg.try_get<RuneComponent>(loadedRune);
  REQUIRE(loadedRuneComp != nullptr);
  REQUIRE(loadedRuneComp->weaponEffects.size() == 1);
  CHECK(loadedRuneComp->weaponEffects[0].modifier_record_ids ==
        std::vector<uint32_t>({710001u, 710002u}));
  CHECK(loadedRuneComp->weaponEffects[0].status_skill_ids ==
        std::vector<uint32_t>({3002u}));
  CHECK(loadedRuneComp->weaponEffects[0].granted_active_skill_id == 1002u);

  std::filesystem::remove_all(kTestSaveDir, ec);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - queued global save requests persist "
          "latest snapshot") {
  TestSetupScope scope;
  std::error_code ec;
  const std::filesystem::path dir =
      std::filesystem::path(kTestSaveDir) / "queued_global";
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);

  tf::Executor executor(1);
  SaveManager sm;
  sm.Initialize(&executor);
  sm.SetSaveDirectory(dir.string());

  ItemStorageService storage;
  sm.SetItemStorageService(&storage);
  entt::registry reg;
  CreateItemInSlot(storage, ContainerKind::SharedStash, 0, 8001, 3011, 10,
                   Rarity::Common);
  auto first = sm.saveGlobalAsync(reg);
  CreateItemInSlot(storage, ContainerKind::SharedStash, 1, 8002, 3011, 10,
                   Rarity::Rare);
  auto second = sm.saveGlobalAsync(reg);
  CHECK(first.get());
  CHECK(second.get());
  CHECK(sm.flushGlobalSaveSync(reg));

  ItemStorageService loaded;
  sm.SetItemStorageService(&loaded);
  entt::registry loadedReg;
  REQUIRE(sm.loadGlobal(loadedReg));
  CHECK(loaded.getSlotHandle(SlotRef{ContainerKind::SharedStash, 0, 0, 0}));
  CHECK(loaded.getSlotHandle(SlotRef{ContainerKind::SharedStash, 0, 0, 1}));

  std::filesystem::remove_all(kTestSaveDir, ec);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - pending grant stays atomic on full "
          "inventory or storage failure") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService storage;
  CreateItemInSlot(storage, ContainerKind::Inventory, 0, 5501, 1001, 40,
                   Rarity::Legendary);
  REQUIRE(storage.SealHeirloom(
              SlotRef{ContainerKind::Inventory, 0, 0, 0},
              MakeMeta(2, 40, Rarity::Legendary, 123456, "Atomic Grant")) ==
          StorageError::Ok);

  // ʹ�ô洢��������Ŀ������ʱ Grant ���ܳɹ���pending ������Ա�������һ����ʧ��
  for (uint16_t i = 0; i < 40; ++i) {
    REQUIRE(CreateItemInSlot(storage, ContainerKind::Inventory, i,
                             5600u + i, 1001, 5, Rarity::Common));
  }
  entt::registry registry;
  InventoryComponent inventory;
  const size_t initialSlots = inventory.items.size();
  SharedContext ctx;
  ctx.itemStorage = &storage;
  HeirloomVault cache = BuildHeirloomVaultView(storage);
  ctx.heirloomVault = &cache;
  ctx.pendingHeirloomGrant = true;
  ctx.pendingHeirloomSlot = 0;

  CHECK(ConsumePendingHeirloomGrant(registry, ctx, inventory) == entt::null);
  CHECK(ctx.pendingHeirloomGrant);
  CHECK(ctx.pendingHeirloomSlot == 0);

  // Grant ���ڴ洢��λ״̬���⣬���� ECS ���Ѿ�û�пղ�λʱ��Keep pending��
  REQUIRE(storage.destroyItem(
              SlotRef{ContainerKind::Inventory, 0, 0, 0}) == StorageError::Ok);
  REQUIRE(inventory.items.size() == initialSlots);
  std::vector<entt::entity> dummySlots;
  dummySlots.reserve(initialSlots);
  for (size_t i = 0; i < initialSlots; ++i) {
    dummySlots.push_back(registry.create());
    inventory.items[i] = dummySlots.back();
  }
  CHECK(ConsumePendingHeirloomGrant(registry, ctx, inventory) == entt::null);
  CHECK(ctx.pendingHeirloomGrant);
  CHECK(ctx.pendingHeirloomSlot == 0);
  CHECK_FALSE(storage.getSlotHandle(
      SlotRef{ContainerKind::Inventory, 0, 0, 0}));

  // ���ECS��λ����ɹ����ſ�����Ŀ��ζ��ͬһ�����ɱ�����Ĵ���
  inventory.items[0] = entt::null;
  const entt::entity granted =
      ConsumePendingHeirloomGrant(registry, ctx, inventory);
  REQUIRE(granted != entt::null);
  CHECK_FALSE(ctx.pendingHeirloomGrant);
  CHECK(ctx.pendingHeirloomSlot == 0);
  CHECK(inventory.items[0] == granted);
  CHECK(registry.all_of<HeirloomComponent>(granted));
  CHECK(storage.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}));
  REQUIRE(storage.getHeirloomVaultSlots()[0]);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - grant clones rune sockets and side "
          "data with fresh persistent ids") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService storage;
  ItemStore &store = storage.getStoreMutable();
  ItemInstance root{};
  root.instanceId = 0xAAAABBBB00000001ULL;
  root.baseId = 1001;
  root.quantity = 1;
  root.itemLevel = 40;
  root.rarity = static_cast<uint8_t>(Rarity::Legendary);
  const ItemHandle rootHandle = store.create(root);
  REQUIRE(rootHandle);

  ItemInstance rune{};
  rune.instanceId = 0xCCCCDDDD00000001ULL;
  rune.baseId = 990001;
  rune.quantity = 1;
  rune.itemLevel = 10;
  rune.rarity = static_cast<uint8_t>(Rarity::Common);
  const ItemHandle runeHandle = store.create(rune);
  REQUIRE(runeHandle);

  store.mutate(rootHandle, [&](ItemInstance &inst) {
    inst.sockets[0] = runeHandle;
    inst.socketCount = 1;
  });
  ItemSideTableData runeSide;
  runeSide.modifier_record_ids = {710001u};
  runeSide.status_skill_ids = {3002u};
  runeSide.granted_active_skill_id = 1002u;
  store.setSideTable(runeHandle, runeSide);
  REQUIRE(storage.setSlotHandle(
      SlotRef{ContainerKind::Inventory, 0, 0, 0}, rootHandle));

  REQUIRE(storage.SealHeirloom(
              SlotRef{ContainerKind::Inventory, 0, 0, 0},
              MakeMeta(2, 40, Rarity::Legendary, 654321, "Rune Copy")) ==
          StorageError::Ok);
  uint16_t copySlot = 0xFFFF;
  REQUIRE(storage.GrantHeirloomCopy(0, &copySlot) == StorageError::Ok);
  const ItemHandle copyHandle = storage.getSlotHandle(
      SlotRef{ContainerKind::Inventory, 0, 0, copySlot});
  REQUIRE(copyHandle);
  const ItemInstance *copy = store.get(copyHandle);
  REQUIRE(copy != nullptr);
  CHECK(copy->instanceId != root.instanceId);
  REQUIRE(copy->socketCount == 1);
  const ItemHandle copiedRuneHandle = copy->sockets[0];
  REQUIRE(copiedRuneHandle);
  CHECK(copiedRuneHandle != runeHandle);
  const ItemInstance *copiedRune = store.get(copiedRuneHandle);
  REQUIRE(copiedRune != nullptr);
  CHECK(copiedRune->instanceId != rune.instanceId);
  CHECK(copiedRune->instanceId != 0);
  const ItemSideTableData *copiedRuneSide =
      store.getSideTable(copiedRuneHandle);
  REQUIRE(copiedRuneSide != nullptr);
  CHECK(copiedRuneSide->modifier_record_ids == std::vector<uint32_t>{710001u});
  CHECK(copiedRuneSide->status_skill_ids == std::vector<uint32_t>{3002u});
  CHECK(copiedRuneSide->granted_active_skill_id == 1002u);

  const ItemSideTableData *copySide = store.getSideTable(copyHandle);
  REQUIRE(copySide != nullptr);
  CHECK(copySide->heirloom_active_this_run == 1);
  CHECK(copySide->has_heirloom_template_snapshot == 1);
  CHECK(copySide->heirloom_template_snapshot.display_name == "Rune Copy");
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - codec rejects invalid affix types and "
          "malformed socket declarations without mutating target") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  ItemStorageService badAffixSource;
  const ItemHandle badAffixHandle = CreateItemInSlot(
      badAffixSource, ContainerKind::Inventory, 0, 9101, 1001, 10, Rarity::Rare);
  REQUIRE(badAffixHandle);
  ItemSideTableData badSide;
  Affix badAffix;
  badAffix.type = static_cast<AffixType>(9999);
  badSide.runtime_affixes.push_back(badAffix);
  badAffixSource.getStoreMutable().setSideTable(badAffixHandle, badSide);
  std::stringstream badAffixOut;
  REQUIRE(ItemPersistenceCodec::encode(badAffixSource, badAffixOut, nullptr,
                                       ContainerDirtyFlags::All, ""));
  const std::string badAffixBytes = badAffixOut.str();

  ItemStorageService target;
  const ItemHandle sentinel = CreateItemInSlot(
      target, ContainerKind::Inventory, 0, 777, 1001, 1, Rarity::Common);
  REQUIRE(sentinel);
  std::stringstream badAffixIn(badAffixBytes);
  CHECK_FALSE(ItemPersistenceCodec::decode(badAffixIn, target, nullptr));
  CHECK(target.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}) ==
        sentinel);
  CHECK(target.getStore().isValid(sentinel));

  // ���ɺϷ��ֽڣ��ٷֱ�д socketCount ��Խ���Լ� δ��������β���ǿ� socket��
  ItemStorageService cleanSource;
  REQUIRE(CreateItemInSlot(cleanSource, ContainerKind::Inventory, 0, 9201,
                           1001, 10, Rarity::Common));
  std::stringstream cleanOut;
  REQUIRE(ItemPersistenceCodec::encode(cleanSource, cleanOut, nullptr,
                                       ContainerDirtyFlags::All, ""));
  const std::string cleanBytes = cleanOut.str();

  const std::string badCountBytes = RewriteItemStoreSections(
      cleanBytes, 6, [](uint32_t type, std::vector<uint8_t> &payload) {
        if (type != static_cast<uint32_t>(SectionType::ItemInstances)) {
          return;
        }
        REQUIRE(payload.size() >= 12 + sizeof(ItemInstance));
        ItemInstance inst{};
        std::memcpy(&inst, payload.data() + 12, sizeof(ItemInstance));
        inst.socketCount = 7;
        std::memcpy(payload.data() + 12, &inst, sizeof(ItemInstance));
      });
  std::stringstream badCountIn(badCountBytes);
  CHECK_FALSE(ItemPersistenceCodec::decode(badCountIn, target, nullptr));
  CHECK(target.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}) ==
        sentinel);

  const std::string hiddenSocketBytes = RewriteItemStoreSections(
      cleanBytes, 6, [](uint32_t type, std::vector<uint8_t> &payload) {
        if (type != static_cast<uint32_t>(SectionType::ItemInstances)) {
          return;
        }
        REQUIRE(payload.size() >= 12 + sizeof(ItemInstance));
        ItemInstance inst{};
        std::memcpy(&inst, payload.data() + 12, sizeof(ItemInstance));
        inst.socketCount = 0;
        inst.sockets.fill(ItemHandle{0, 0});
        inst.sockets[0] = ItemHandle{1, 1};
        std::memcpy(payload.data() + 12, &inst, sizeof(ItemInstance));
      });
  std::stringstream hiddenSocketIn(hiddenSocketBytes);
  CHECK_FALSE(ItemPersistenceCodec::decode(hiddenSocketIn, target, nullptr));
  CHECK(target.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}) ==
        sentinel);
}

TEST_CASE("[Unit] GameLoopClosure Wave2 - runtime sync rejects overflow and "
          "clears stale empty storage slots") {
  TestSetupScope scope;
  ItemTemplateRegistry::Instance().initializeDefaults();

  entt::registry registry;
  const entt::entity player =
      CreateSaveablePlayer(registry, "SyncGuardHero");
  auto &inventory = registry.emplace<InventoryComponent>(player);
  inventory.items.resize(inventory.capacity > 0 ? inventory.capacity : 40,
                         entt::null);
  REQUIRE(inventory.items.size() == 40);

  ItemStorageService storage;
  REQUIRE(CreateItemInSlot(storage, ContainerKind::Inventory, 0, 9301, 1001, 10,
                           Rarity::Rare));
  REQUIRE(CreateItemInSlot(storage, ContainerKind::Equipment, 0, 9302, 1001, 10,
                           Rarity::Common, 1));

  // ʵ�� ECS �������� 40 ��ʱͬ��������ʧ��ǰ�� storage ���ɱ��ġ�
  const entt::entity overflow = ItemFactory::createWeapon(registry, 1, Rarity::Common);
  inventory.items.resize(41, entt::null);
  inventory.items[40] = overflow;
  CHECK_FALSE(SyncRuntimeInventoryAndEquipmentToStorage(registry, storage));
  CHECK(storage.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}));

  // 40 �� ECS ��λ��Ϊ��ʱ��storage ���Ű��Ŀղ�λ���衰�øɾ���
  inventory.items.resize(40, entt::null);
  registry.emplace<EquipmentComponent>(player);
  CHECK(SyncRuntimeInventoryAndEquipmentToStorage(registry, storage));
  CHECK_FALSE(storage.getSlotHandle(SlotRef{ContainerKind::Inventory, 0, 0, 0}));
  CHECK_FALSE(storage.getSlotHandle(SlotRef{ContainerKind::Equipment, 1, 0, 0}));
}

