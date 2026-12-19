#pragma once
#include "TestCommon.hpp"
#include "doctest.h"

#include "game/application/ui/GameUiSnapshot.hpp"
#include "game/application/ui/GameUiSnapshotBuilder.hpp"

#include "game/foundation/SharedContext.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/MaterialBankComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StashComponent.hpp"
#include "game/foundation/components/TriggerSourceKind.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"

#include <entt/entt.hpp>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

using namespace NoMoreDay;

namespace {

entt::entity CreateWorldItem(entt::registry& registry, float x, float y,
                             std::uint32_t itemId) {
  const entt::entity item = registry.create();
  auto& itemComp = registry.emplace<ItemComponent>(item);
  itemComp.id = itemId;
  itemComp.name = "Test Item";
  registry.emplace<Position>(item, x, y);
  return item;
}

std::string WriteTempStatusJson(const std::string& name,
                                const std::string& content) {
  static int counter = 0;
  const auto path = std::filesystem::temp_directory_path() /
                    ("nmd_ui_status_skill_" + name + "_" +
                     std::to_string(++counter) + ".json");
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
  out.close();
  return path.string();
}

SkillStatusInstance MakeUiStatusInstance(std::uint32_t id, std::int16_t stacks,
                                         float duration, float remaining,
                                         std::uint32_t flags,
                                         std::uint32_t sourceId) {
  SkillStatusInstance inst;
  inst.status_skill_id = id;
  inst.source_kind = TriggerSourceKind::SkillSpec;
  inst.source_id = sourceId;
  inst.caster = entt::null;
  inst.stacks = stacks;
  inst.max_stacks = 5;
  inst.duration = duration;
  inst.remaining = remaining;
  inst.status_flags = flags;
  inst.stack_policy = StatusStackPolicy::IndependentBySource;
  return inst;
}

} // namespace

TEST_CASE("[Unit] GameUiSnapshot - player fields are extracted from components") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 100.0f, 200.0f);
  registry.emplace<HealthComponent>(player, 75.0f, 100.0f);
  auto& stats = registry.emplace<PlayerStats>(player);
  stats.level = 7;
  auto& inventory = registry.emplace<InventoryComponent>(player);
  inventory.gold = 42;

  const entt::entity bagItem = registry.create();
  inventory.items[0] = bagItem;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  CHECK(snapshot.player.hasPlayer);
  CHECK(snapshot.player.health == doctest::Approx(75.0f));
  CHECK(snapshot.player.maxHealth == doctest::Approx(100.0f));
  CHECK(snapshot.player.level == 7);
  CHECK(snapshot.player.inventoryUsed == 1);
  CHECK(snapshot.player.inventoryCapacity == InventoryComponent::BASE_CAPACITY);
  CHECK(snapshot.player.gold == 42);
  CHECK(snapshot.pickups.empty());
  CHECK(snapshot.notifications.empty());
}

TEST_CASE("[Unit] GameUiSnapshot - pickups include in-range items and skip far ones") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 100.0f, 200.0f);
  registry.emplace<HealthComponent>(player, 100.0f, 100.0f);

  // 150 units away: in range.
  const entt::entity nearItem = CreateWorldItem(registry, 100.0f, 350.0f, 1);
  // Exactly 180 units away: boundary, still in range (<=).
  const entt::entity boundaryItem = CreateWorldItem(registry, 100.0f, 380.0f, 2);
  // 300 units away: out of range.
  CreateWorldItem(registry, 100.0f, 500.0f, 3);

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  REQUIRE(snapshot.pickups.size() == 2);
  CHECK(snapshot.pickups[0].domainId == entt::to_integral(nearItem));
  CHECK(snapshot.pickups[0].distance == doctest::Approx(150.0f));
  CHECK(snapshot.pickups[0].source ==
        NoMoreDay::ui::GameUiPickupSource::World);
  CHECK(snapshot.pickups[1].domainId == entt::to_integral(boundaryItem));
  CHECK(snapshot.pickups[1].distance == doctest::Approx(180.0f));
}

TEST_CASE("[Unit] GameUiSnapshot - pickups are sorted by distance ascending") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);

  // Far first on purpose: the builder must sort them.
  CreateWorldItem(registry, 0.0f, 160.0f, 1);
  const entt::entity closest = CreateWorldItem(registry, 0.0f, 40.0f, 2);

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  REQUIRE(snapshot.pickups.size() == 2);
  CHECK(snapshot.pickups[0].domainId == entt::to_integral(closest));
  CHECK(snapshot.pickups[0].distance == doctest::Approx(40.0f));
  CHECK(snapshot.pickups[1].distance == doctest::Approx(160.0f));
}

TEST_CASE("[Unit] GameUiSnapshot - non-pickable entities are skipped") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);

  // Entity with Position but no ItemComponent: not pickable.
  const entt::entity noItem = registry.create();
  registry.emplace<Position>(noItem, 0.0f, 50.0f);

  // Entity with ItemComponent but no Position: not a ground item.
  const entt::entity noPosition = registry.create();
  registry.emplace<ItemComponent>(noPosition);

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  CHECK(snapshot.pickups.empty());
}

TEST_CASE("[Unit] GameUiSnapshot - destroyed entities do not crash the builder") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);

  const entt::entity item = CreateWorldItem(registry, 0.0f, 50.0f, 1);
  registry.destroy(item);

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  CHECK(snapshot.player.hasPlayer);
  CHECK(snapshot.pickups.empty());
}

TEST_CASE("[Unit] GameUiSnapshot - empty registry yields a safe default snapshot") {
  entt::registry registry;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  CHECK_FALSE(snapshot.player.hasPlayer);
  CHECK(snapshot.player.health == doctest::Approx(0.0f));
  CHECK(snapshot.player.maxHealth == doctest::Approx(0.0f));
  CHECK(snapshot.player.level == 1);
  CHECK(snapshot.pickups.empty());
  CHECK(snapshot.notifications.empty());
}

TEST_CASE("[Unit] GameUiSnapshot - player without optional components keeps defaults") {
  entt::registry registry;

  // PlayerTag and Position only; no Health/PlayerStats/Inventory components.
  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  CHECK(snapshot.player.hasPlayer);
  CHECK(snapshot.player.health == doctest::Approx(0.0f));
  CHECK(snapshot.player.maxHealth == doctest::Approx(0.0f));
  CHECK(snapshot.player.level == 1);
  CHECK(snapshot.player.inventoryUsed == 0);
  CHECK(snapshot.player.inventoryCapacity == 0);
  CHECK(snapshot.pickups.empty());
}

TEST_CASE("[Unit] GameUiSnapshot - all-empty skill slots yield empty skill bar views") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);
  // Default-constructed ActiveSkillsComponent: every slot has id == 0 and every
  // specialized slot has skill_id == INVALID_SKILL_ID (the empty sentinels).
  registry.emplace<ActiveSkillsComponent>(player);

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  REQUIRE(snapshot.player.hasPlayer);
  // No non-empty skill slot: the bar view must not expose any slot.
  CHECK(snapshot.skillBar.slots.empty());
  CHECK(snapshot.skillBar.availableTalentPoints == 0);
  // No learned skills are reported for all-empty slots.
  CHECK(snapshot.skillTree.skills.empty());
  CHECK(snapshot.skillTree.availableTalentPoints == 0);
  // Every specialized slot view stays at its default value.
  for (const auto& specialized : snapshot.skillTree.specializedSlots) {
    CHECK(specialized.skillId == NoMoreDay::ui::kInvalidSkillId);
    CHECK(specialized.level == 0);
    CHECK(specialized.iconAssetId == 0);
    CHECK(specialized.allocatedPoints.empty());
  }
}

TEST_CASE("[Unit] GameUiSnapshot - skill bar keeps only non-empty slots in source order") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);
  auto& active = registry.emplace<ActiveSkillsComponent>(player);
  active.slots[0].id = 2001;
  active.slots[0].cooldown = 1.5f;
  active.slots[0].current_charges = 2;
  // slots[1] intentionally left as the default empty sentinel (id == 0).
  active.slots[3].id = 2003;
  active.slots[3].cooldown = 0.75f;
  active.slots[3].current_charges = 1;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  const NoMoreDay::ui::GameUiSnapshot snapshot = builder.Build(registry);

  // Only the two non-empty slots are exposed, in ascending source order.
  REQUIRE(snapshot.skillBar.slots.size() == 2);
  CHECK(snapshot.skillBar.slots[0].slotIndex == 0);
  CHECK(snapshot.skillBar.slots[0].skillId == 2001);
  CHECK(snapshot.skillBar.slots[0].cooldown == doctest::Approx(1.5f));
  CHECK(snapshot.skillBar.slots[0].currentCharges == 2);
  CHECK(snapshot.skillBar.slots[1].slotIndex == 3);
  CHECK(snapshot.skillBar.slots[1].skillId == 2003);
  CHECK(snapshot.skillBar.slots[1].cooldown == doctest::Approx(0.75f));
  CHECK(snapshot.skillBar.slots[1].currentCharges == 1);
  // Views must be ordered by ascending source slot index.
  CHECK(snapshot.skillBar.slots[0].slotIndex < snapshot.skillBar.slots[1].slotIndex);
  // Learned-skill views mirror the same non-empty slots only.
  REQUIRE(snapshot.skillTree.skills.size() == 2);
  CHECK(snapshot.skillTree.skills[0].skillId == 2001);
  CHECK(snapshot.skillTree.skills[1].skillId == 2003);
}

TEST_CASE("[Unit] GameUiSnapshot - gating skips stash and crafting when closed") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);

  // 添加 PersonalStashComponent
  auto& stash = registry.emplace<PersonalStashComponent>(player);
  stash.unlockedTabs = 2;
  stash.tabs.resize(2);
  stash.tabs[0].name = "Tab1";
  stash.tabs[0].type = StashTabType::Normal;
  const entt::entity stashItem = registry.create();
  auto& itemComp = registry.emplace<ItemComponent>(stashItem);
  itemComp.id = 5001;
  itemComp.name = "Stash Item";
  stash.tabs[0].items[0] = stashItem;

  // 添加 MaterialBankComponent
  auto& materialBank = registry.emplace<MaterialBankComponent>(player);
  materialBank.materials.push_back({4001, 10});

  NoMoreDay::ui::GameUiSnapshotBuilder builder;

  // 1. 默认门控关闭状态：isStashOpen = false, isCraftingOpen = false
  NoMoreDay::ui::GameUiSnapshotOptions closedOptions;
  closedOptions.isStashOpen = false;
  closedOptions.isCraftingOpen = false;

  const NoMoreDay::ui::GameUiSnapshot closedSnapshot =
      builder.Build(registry, closedOptions);
  CHECK(closedSnapshot.stash.tabs.empty());
  CHECK(closedSnapshot.crafting.materials.empty());

  // 2. 门控开启状态：isStashOpen = true, isCraftingOpen = true
  NoMoreDay::ui::GameUiSnapshotOptions openOptions;
  openOptions.isStashOpen = true;
  openOptions.isCraftingOpen = true;

  const NoMoreDay::ui::GameUiSnapshot openSnapshot =
      builder.Build(registry, openOptions);
  CHECK_FALSE(openSnapshot.stash.tabs.empty());
  CHECK(openSnapshot.stash.tabs.size() == 2);
  CHECK(openSnapshot.stash.tabs[0].slots.size() == 1);
  CHECK(openSnapshot.stash.tabs[0].slots[0].domainId == entt::to_integral(stashItem));
  CHECK(openSnapshot.crafting.materials.size() == 1);
  CHECK(openSnapshot.crafting.materials[0].materialId == 4001);
  CHECK(openSnapshot.crafting.materials[0].count == 10);
}

TEST_CASE("[Unit] GameUiSnapshot - list items have scalars only, displayed items have full tooltip data") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 0.0f, 0.0f);

  auto& inventory = registry.emplace<InventoryComponent>(player);
  const entt::entity richItem = registry.create();
  auto& itemComp = registry.emplace<ItemComponent>(richItem);
  itemComp.id = 7001;
  itemComp.name = "Excalibur";
  itemComp.description = "Legendary sword";
  itemComp.attack = 120.0f;
  itemComp.defense = 0.0f;
  itemComp.rarity = Rarity::Legendary;
  itemComp.type = ItemType::Weapon;
  itemComp.slot = EquipmentSlot::MainHand;
  itemComp.socketCount = 1;
  Affix affix;
  affix.type = AffixType::Strength;
  affix.value = 30.0f;
  affix.tier = 5;
  affix.isPrefix = true;
  affix.isLegendary = true;
  itemComp.affixes.push_back(affix);

  Affix implicit;
  implicit.type = AffixType::CritChance;
  implicit.value = 10.0f;
  implicit.tier = 3;
  implicit.isPrefix = false;
  implicit.isLegendary = false;
  itemComp.implicits.push_back(implicit);

  inventory.items[0] = richItem;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  NoMoreDay::ui::GameUiSnapshotOptions options;
  options.hoveredItem = entt::to_integral(richItem);

  const NoMoreDay::ui::GameUiSnapshot snapshot =
      builder.Build(registry, options);

  // 1. 常规背包列表：只携带标量，affixes/implicits 和 name 保持为空
  REQUIRE(snapshot.inventory.items.size() == 1);
  const auto& invItem = snapshot.inventory.items[0];
  CHECK(invItem.domainId == entt::to_integral(richItem));
  CHECK(invItem.itemId == 7001);
  CHECK(invItem.rarity == static_cast<std::uint8_t>(Rarity::Legendary));
  CHECK(invItem.affixes.empty());
  CHECK(invItem.implicits.empty());
  CHECK(invItem.name.empty());

  // 2. displayedItems：填充完整 tooltip、name、description、affixes 和 implicits
  REQUIRE(snapshot.displayedItems.size() == 1);
  const auto& dispItem = snapshot.displayedItems[0];
  CHECK(dispItem.domainId == entt::to_integral(richItem));
  CHECK(dispItem.name == "Excalibur");
  CHECK(dispItem.description == "Legendary sword");
  CHECK(dispItem.attack == doctest::Approx(120.0f));
  REQUIRE(dispItem.affixes.size() == 1);
  CHECK(dispItem.affixes[0].type == static_cast<std::uint16_t>(AffixType::Strength));
  CHECK(dispItem.affixes[0].value == doctest::Approx(30.0f));
  REQUIRE(dispItem.implicits.size() == 1);
  CHECK(dispItem.implicits[0].type == static_cast<std::uint16_t>(AffixType::CritChance));
  CHECK(dispItem.implicits[0].value == doctest::Approx(10.0f));
}

TEST_CASE("[Unit] GameUiSnapshot - dynamic HUD fields update per-frame while container views are cached") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<Position>(player, 100.0f, 200.0f);
  registry.emplace<HealthComponent>(player, 80.0f, 100.0f);
  auto& inv = registry.emplace<InventoryComponent>(player);
  inv.gold = 500;
  const entt::entity item = registry.create();
  auto& comp = registry.emplace<ItemComponent>(item);
  comp.id = 1001;
  comp.name = "Steel Blade";
  inv.items[0] = item;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  NoMoreDay::ui::GameUiSnapshotOptions options;

  // 第一次构建
  const auto snap1 = builder.Build(registry, options);
  CHECK(snap1.player.health == doctest::Approx(80.0f));
  CHECK(snap1.inventory.items.size() == 1);
  CHECK(snap1.inventory.items[0].itemId == 1001);

  // 动态数据变化：生命值恢复，物品未变
  registry.get<HealthComponent>(player).current = 95.0f;

  // 第二次构建：生命值立即刷新，物品容器视图命中复用
  const auto snap2 = builder.Build(registry, options);
  CHECK(snap2.revision == snap1.revision + 1);
  CHECK(snap2.player.health == doctest::Approx(95.0f)); // 动态字段即时更新，不 stale
  CHECK(snap2.inventory.items.size() == 1);
  CHECK(snap2.inventory.items[0].itemId == 1001);
}

TEST_CASE("[Unit] GameUiSnapshot - stash search query changes invalidate cache and update matchesSearch") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  auto& stash = registry.emplace<PersonalStashComponent>(player);
  stash.unlockedTabs = 1;
  stash.tabs.resize(1);

  const entt::entity sword = registry.create();
  auto& swordComp = registry.emplace<ItemComponent>(sword);
  swordComp.id = 2001;
  swordComp.name = "Fire Sword";
  stash.tabs[0].items[0] = sword;

  const entt::entity shield = registry.create();
  auto& shieldComp = registry.emplace<ItemComponent>(shield);
  shieldComp.id = 2002;
  shieldComp.name = "Iron Shield";
  stash.tabs[0].items[1] = shield;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  NoMoreDay::ui::GameUiSnapshotOptions options;
  options.isStashOpen = true;
  options.SetStashSearchQuery("Fire");

  // 第一次构建：匹配 "Fire"
  const auto snap1 = builder.Build(registry, options);
  REQUIRE(snap1.stash.tabs.size() == 1);
  REQUIRE(snap1.stash.tabs[0].slots.size() >= 2);
  CHECK(snap1.stash.tabs[0].slots[0].matchesSearch == true);
  CHECK(snap1.stash.tabs[0].slots[1].matchesSearch == false);

  // 搜索词改变为 "Iron"
  options.SetStashSearchQuery("Iron");
  const auto snap2 = builder.Build(registry, options);
  REQUIRE(snap2.stash.tabs.size() == 1);
  REQUIRE(snap2.stash.tabs[0].slots.size() >= 2);
  CHECK(snap2.stash.tabs[0].slots[0].matchesSearch == false);
  CHECK(snap2.stash.tabs[0].slots[1].matchesSearch == true); // 搜索词改变立即生效
}

TEST_CASE("[Unit] GameUiSnapshot - item storage version mutation invalidates container cache") {
  entt::registry registry;
  SharedContext ctx;
  ItemStorageService storageService;
  ctx.itemStorage = &storageService;
  registry.ctx().emplace<SharedContext*>(&ctx);

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  auto& inv = registry.emplace<InventoryComponent>(player);

  const entt::entity itemA = registry.create();
  auto& compA = registry.emplace<ItemComponent>(itemA);
  compA.id = 3001;
  inv.items[0] = itemA;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  NoMoreDay::ui::GameUiSnapshotOptions options;

  const auto snap1 = builder.Build(registry, options);
  REQUIRE(snap1.inventory.items.size() == 1);
  CHECK(snap1.inventory.items[0].itemId == 3001);

  // 变更物品并递增 ItemStorageService 中的 ItemStore 版本
  const entt::entity itemB = registry.create();
  auto& compB = registry.emplace<ItemComponent>(itemB);
  compB.id = 3002;
  inv.items[0] = itemB;
  ItemInstance proto{};
  proto.baseId = 3002;
  storageService.getStoreMutable().create(proto); // 真实触发 store.version()++

  const auto snap2 = builder.Build(registry, options);
  REQUIRE(snap2.inventory.items.size() == 1);
  CHECK(snap2.inventory.items[0].itemId == 3002); // 成功使缓存失效并更新
}

TEST_CASE("[Unit] GameUiSnapshot - gold change invalidates container cache") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  auto& inv = registry.emplace<InventoryComponent>(player);
  inv.gold = 100;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  NoMoreDay::ui::GameUiSnapshotOptions options;

  const auto snap1 = builder.Build(registry, options);
  CHECK(snap1.inventory.gold == 100);

  // 金币变更
  inv.gold = 250;

  const auto snap2 = builder.Build(registry, options);
  CHECK(snap2.inventory.gold == 250); // 金币更新立即生效
}

TEST_CASE("[Unit] GameUiSnapshot - stash tab unlock invalidates container cache") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  auto& stash = registry.emplace<PersonalStashComponent>(player);
  stash.unlockedTabs = 1;
  stash.tabs.resize(2);

  const entt::entity sword = registry.create();
  auto& swordComp = registry.emplace<ItemComponent>(sword);
  swordComp.id = 5001;
  stash.tabs[0].items[0] = sword;

  const entt::entity shield = registry.create();
  auto& shieldComp = registry.emplace<ItemComponent>(shield);
  shieldComp.id = 5002;
  stash.tabs[1].items[0] = shield;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  NoMoreDay::ui::GameUiSnapshotOptions options;
  options.isStashOpen = true;

  const auto snap1 = builder.Build(registry, options);
  CHECK(snap1.stash.unlockedTabs == 1);
  CHECK(snap1.stash.tabs.size() == 1);

  // 解锁第 2 页
  stash.unlockedTabs = 2;

  const auto snap2 = builder.Build(registry, options);
  CHECK(snap2.stash.unlockedTabs == 2);
  CHECK(snap2.stash.tabs.size() == 2); // 新页即时生效
}

TEST_CASE("[Unit] GameUiSnapshot - item swap/move in inventory invalidates container cache via fingerprint") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  auto& inv = registry.emplace<InventoryComponent>(player);

  const entt::entity itemA = registry.create();
  auto& compA = registry.emplace<ItemComponent>(itemA);
  compA.id = 7001;
  inv.items[0] = itemA;

  const entt::entity itemB = registry.create();
  auto& compB = registry.emplace<ItemComponent>(itemB);
  compB.id = 7002;
  inv.items[1] = itemB;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  NoMoreDay::ui::GameUiSnapshotOptions options;

  const auto snap1 = builder.Build(registry, options);
  REQUIRE(snap1.inventory.items.size() == 2);
  CHECK(snap1.inventory.items[0].inventoryIndex == 0);
  CHECK(snap1.inventory.items[0].itemId == 7001);
  CHECK(snap1.inventory.items[1].inventoryIndex == 1);
  CHECK(snap1.inventory.items[1].itemId == 7002);

  // Swap item positions: slot 0 <-> slot 1 (item count / used capacity remains 2)
  std::swap(inv.items[0], inv.items[1]);

  const auto snap2 = builder.Build(registry, options);
  REQUIRE(snap2.inventory.items.size() == 2);
  CHECK(snap2.inventory.items[0].inventoryIndex == 0);
  CHECK(snap2.inventory.items[0].itemId == 7002);
  CHECK(snap2.inventory.items[1].inventoryIndex == 1);
  CHECK(snap2.inventory.items[1].itemId == 7001);
}

TEST_CASE("[Unit] GameUiSnapshot - sortCooldown is reflected in snapshot") {
  entt::registry registry;

  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  auto& inv = registry.emplace<InventoryComponent>(player);
  inv.sortCooldown = 0.5f;

  NoMoreDay::ui::GameUiSnapshotBuilder builder;
  NoMoreDay::ui::GameUiSnapshotOptions options;

  const auto snap1 = builder.Build(registry, options);
  CHECK(snap1.inventory.sortCooldown == doctest::Approx(0.5f));

  // When cooling down, cached snapshot also gets sortCooldown updated
  inv.sortCooldown = 0.2f;
  const auto snap2 = builder.Build(registry, options);
  CHECK(snap2.inventory.sortCooldown == doctest::Approx(0.2f));
}

TEST_CASE("[Unit] GameUiSnapshot - buff strip merges legacy and SkillStatus read-only") {
  TestSetupScope scope;
  StatusSkillRegistry::Get().Clear();
  const std::string longName(80, 'N');
  const std::string longCategory(160, 'D');
  const std::string json =
      R"({"schema_version":1,"status_skills":[)"
      R"({"id":3700,"key":"burn","name_key":"Test Burn","category":"DamageOverTime","is_debuff":true,"default_duration":8.0,"max_stacks":5,"stack_policy":"IndependentBySource"},)"
      R"({"id":3701,"key":"guard","name_key":"Guard","category":"Defense","is_debuff":false,"default_duration":-1.0},)"
      R"({"id":3702,"key":"aura","name_key":"Aura Child","category":"Aura","is_debuff":false,"status_flags":["is_aura_child"]},)"
      R"({"id":3703,"key":"long","name_key":")" +
      longName + R"(","category":")" + longCategory +
      R"(","is_debuff":false}]})";
  REQUIRE(StatusSkillRegistry::Get().LoadFromJson(
      WriteTempStatusJson("buff_merge", json)));

  entt::registry registry;
  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<PlayerStats>(player);

  auto& effects = registry.emplace<ActiveEffectsComponent>(player);
  BuffEffect legacy;
  legacy.id = "legacy_haste";
  legacy.name = "Legacy Haste";
  legacy.description = "Legacy desc";
  legacy.type = BuffType::AttackUp;
  legacy.duration = 12.0f;
  legacy.remaining = 7.5f;
  legacy.stacks = 2;
  legacy.is_debuff = false;
  effects.AddOrRefresh(legacy);

  auto& status = registry.emplace<SkillStatusComponent>(player);
  status.count = 7;
  status.instances[0] =
      MakeUiStatusInstance(3700, 2, 8.0f, 6.5f, 0, 1);
  status.instances[1] =
      MakeUiStatusInstance(3700, 3, 4.0f, 2.0f, 0, 2);
  status.instances[2] = MakeUiStatusInstance(
      3700, 7, 9.0f, 9.0f, ToStatusFlagsMask(StatusFlags::IsAuraChild), 3);
  status.instances[3] =
      MakeUiStatusInstance(3701, 1, -1.0f, -1.0f, 0, 4);
  status.instances[4] = MakeUiStatusInstance(
      3703, 2, 5.0f, 3.25f, ToStatusFlagsMask(StatusFlags::IsDebuff), 5);
  status.instances[5] = MakeUiStatusInstance(
      3702, 1, 4.0f, 3.0f, ToStatusFlagsMask(StatusFlags::IsAuraChild), 6);
  status.instances[6] =
      MakeUiStatusInstance(3700, 0, 8.0f, 8.0f, 0, 7);

  const SkillStatusComponent statusBefore = status;
  const ActiveEffectsComponent effectsBefore = effects;
  ui::GameUiSnapshotBuilder builder;
  const ui::GameUiSnapshot snapshot = builder.Build(registry);

  REQUIRE(snapshot.buffs.size() == 4u);
  // legacy 保持原样。
  CHECK(snapshot.buffs[0].buffType ==
        static_cast<std::uint8_t>(BuffType::AttackUp));
  CHECK(snapshot.buffs[0].remaining == doctest::Approx(7.5f));
  CHECK(snapshot.buffs[0].duration == doctest::Approx(12.0f));
  CHECK(snapshot.buffs[0].stacks == 2);
  CHECK_FALSE(snapshot.buffs[0].isDebuff);
  CHECK(std::string(snapshot.buffs[0].name.data()) == "Legacy Haste");
  CHECK(std::string(snapshot.buffs[0].description.data()) == "Legacy desc");

  // 3700 两份独立实例合并：层数累加，取剩余时间最长者；aura child 与 0 层跳过。
  CHECK(snapshot.buffs[1].buffType == 0);
  CHECK(snapshot.buffs[1].isDebuff); // 定义 is_debuff=true
  CHECK(snapshot.buffs[1].stacks == 5);
  CHECK(snapshot.buffs[1].remaining == doctest::Approx(6.5f));
  CHECK(snapshot.buffs[1].duration == doctest::Approx(8.0f));
  CHECK(snapshot.buffs[1].iconAssetId == 0u);
  CHECK(std::string(snapshot.buffs[1].name.data()) == "Test Burn");
  CHECK(std::string(snapshot.buffs[1].description.data()) ==
        "DamageOverTime");

  // 3701 常驻：不显示倒计时/进度条。
  CHECK(snapshot.buffs[2].duration == 0.0f);
  CHECK(snapshot.buffs[2].remaining == 0.0f);
  CHECK(snapshot.buffs[2].stacks == 1);
  CHECK_FALSE(snapshot.buffs[2].isDebuff);
  CHECK(std::string(snapshot.buffs[2].name.data()) == "Guard");
  CHECK(std::string(snapshot.buffs[2].description.data()) == "Defense");

  // 3703 超长文案有界截断且 NUL 终止；实例 IsDebuff 生效。
  CHECK(snapshot.buffs[3].isDebuff);
  CHECK(snapshot.buffs[3].stacks == 2);
  CHECK(snapshot.buffs[3].remaining == doctest::Approx(3.25f));
  CHECK(snapshot.buffs[3].duration == doctest::Approx(5.0f));
  CHECK(std::strlen(snapshot.buffs[3].name.data()) == 63u);
  CHECK(snapshot.buffs[3].name[63] == '\0');
  CHECK(std::strlen(snapshot.buffs[3].description.data()) == 127u);
  CHECK(snapshot.buffs[3].description[127] == '\0');

  int burnRows = 0;
  for (const auto& view : snapshot.buffs) {
    if (std::string(view.name.data()) == "Test Burn") {
      ++burnRows;
    }
    CHECK(std::string(view.name.data()) != "Aura Child");
  }
  CHECK(burnRows == 1);

  // 只读性：Build 前后组件实例与 legacy 效果保持不变。
  const auto& statusAfter = registry.get<SkillStatusComponent>(player);
  CHECK(statusAfter.count == statusBefore.count);
  for (std::size_t i = 0; i < statusBefore.count; ++i) {
    CHECK(statusAfter.instances[i].status_skill_id ==
          statusBefore.instances[i].status_skill_id);
    CHECK(statusAfter.instances[i].stacks == statusBefore.instances[i].stacks);
    CHECK(statusAfter.instances[i].duration ==
          statusBefore.instances[i].duration);
    CHECK(statusAfter.instances[i].remaining ==
          statusBefore.instances[i].remaining);
    CHECK(statusAfter.instances[i].status_flags ==
          statusBefore.instances[i].status_flags);
    CHECK(statusAfter.instances[i].caster ==
          statusBefore.instances[i].caster);
  }
  const auto& effectsAfter = registry.get<ActiveEffectsComponent>(player);
  REQUIRE(effectsAfter.effects.size() == effectsBefore.effects.size());
  REQUIRE(effectsAfter.effects.size() == 1u);
  CHECK(effectsAfter.effects[0].name == effectsBefore.effects[0].name);
  CHECK(effectsAfter.effects[0].remaining ==
        effectsBefore.effects[0].remaining);
  CHECK(effectsAfter.effects[0].duration == effectsBefore.effects[0].duration);
  CHECK(effectsAfter.effects[0].stacks == effectsBefore.effects[0].stacks);
}

TEST_CASE("[Unit] GameUiSnapshot - SkillStatus fallback name and permanent merge") {
  TestSetupScope scope;
  StatusSkillRegistry::Get().Clear();
  entt::registry registry;
  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);

  auto& status = registry.emplace<SkillStatusComponent>(player);
  status.count = 5;
  status.instances[0] =
      MakeUiStatusInstance(3999, 1, 5.0f, 4.0f, 0, 1);
  status.instances[1] =
      MakeUiStatusInstance(3999, 2, -1.0f, -1.0f, 0, 2);
  status.instances[2] =
      MakeUiStatusInstance(3997, 1, -1.0f, -1.0f, 0, 3);
  status.instances[3] =
      MakeUiStatusInstance(3997, 3, 9.0f, 9.0f, 0, 4);
  status.instances[4] = MakeUiStatusInstance(
      3998, 1, 6.0f, 6.0f, ToStatusFlagsMask(StatusFlags::IsAuraChild), 5);

  ui::GameUiSnapshotBuilder builder;
  const ui::GameUiSnapshot snapshot = builder.Build(registry);
  REQUIRE(snapshot.buffs.size() == 2u);
  // 未注册状态回退 status_<id>，无类别描述。
  CHECK(std::string(snapshot.buffs[0].name.data()) == "status_3999");
  CHECK(snapshot.buffs[0].description[0] == '\0');
  CHECK(snapshot.buffs[0].stacks == 3);
  CHECK(snapshot.buffs[0].duration == 0.0f);
  CHECK(snapshot.buffs[0].remaining == 0.0f);
  CHECK_FALSE(snapshot.buffs[0].isDebuff);
  // 常驻先出现、限时后出现仍按常驻展示，层数累加。
  CHECK(std::string(snapshot.buffs[1].name.data()) == "status_3997");
  CHECK(snapshot.buffs[1].stacks == 4);
  CHECK(snapshot.buffs[1].duration == 0.0f);
  CHECK(snapshot.buffs[1].remaining == 0.0f);
}

