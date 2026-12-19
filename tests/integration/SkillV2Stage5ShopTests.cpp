#include "TestCommon.hpp"

#include <nlohmann/json.hpp>

#include "game/application/persistence/SaveManager.hpp"
#include "game/application/ui/GameUiCommandHandler.hpp"
#include "game/application/ui/GameUiIntent.hpp"
#include "game/application/ui/GameUiSnapshot.hpp"
#include "game/application/ui/GameUiSnapshotBuilder.hpp"
#include "game/foundation/components/AuxSkillUnlockComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/SkillTrainerComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SaveData.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/SkillScrollRegistry.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "game/systems/item/ItemCurrencyHelper.hpp"
#include "game/systems/item/InventorySystem.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace NoMoreDay {
namespace {

using namespace NoMoreDay::ui;

entt::entity MakePlayer(entt::registry &registry, int gold = 0) {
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
  inventory.gold = gold;
  registry.emplace<ActiveSkillsComponent>(player);
  registry.emplace<StatsDirty>(player);
  return player;
}

entt::entity MakeTrainer(entt::registry &registry, float x = 10.0f,
                         float y = 0.0f) {
  const entt::entity trainer = registry.create();
  registry.emplace<Position>(trainer, x, y);
  registry.emplace<SkillTrainerComponent>(trainer);
  return trainer;
}

entt::entity MakeGrantingItem(entt::registry &registry, uint32_t instanceId,
                              EquipmentSlot slot,
                              const std::vector<uint32_t> &grantedSkills) {
  const entt::entity entity = registry.create();
  ItemComponent item;
  item.id = instanceId;
  item.baseId = 2000 + instanceId;
  item.name = "Stage5 Shop Granting Item";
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

GameUiIntent MakeIntent(GameUiIntentKind kind) {
  GameUiIntent intent;
  intent.sourceNode = kInvalidUiId;
  intent.kind = kind;
  return intent;
}

struct ShopFixture {
  TestSetupScope scope;
  entt::registry registry;
  entt::entity player = entt::null;
  entt::entity trainer = entt::null;
  GameUiCommandHandler handler;

  explicit ShopFixture(int gold = 5000) {
    REQUIRE(data::SkillScrollRegistry::Get().LoadFromJson(
        "assets/data/skill_scrolls.json"));
    player = MakePlayer(registry, gold);
    trainer = MakeTrainer(registry);
  }

  GameUiResult Dispatch(GameUiIntent intent) {
    return handler.Execute(registry, intent);
  }

  GameUiResult Open() {
    GameUiIntent intent = MakeIntent(GameUiIntentKind::OpenSkillShop);
    intent.payload.sourceDomainId = entt::to_integral(trainer);
    return Dispatch(intent);
  }

  GameUiResult Purchase(uint32_t skillId) {
    GameUiIntent intent = MakeIntent(GameUiIntentKind::PurchaseSkillScroll);
    intent.payload.skillId = skillId;
    return Dispatch(intent);
  }

  GameUiResult Close() {
    return Dispatch(MakeIntent(GameUiIntentKind::CloseSkillShop));
  }

  int Gold() const { return registry.get<InventoryComponent>(player).gold; }
};

} // namespace

TEST_CASE("[Integration] Stage5 Shop - open/close session and distance gate") {
  ShopFixture fx;
  const auto *session =
      fx.registry.try_get<SkillShopSessionComponent>(fx.player);
  CHECK(session == nullptr);

  // 未打开时购买被拒绝，不扣钱。
  const GameUiResult notOpen = fx.Purchase(1001u);
  CHECK_FALSE(notOpen.success);
  CHECK(notOpen.code == ui::GameUiResultCode::DomainPrecondition);
  CHECK(fx.Gold() == 5000);
  CHECK_FALSE(SkillUnlockService::HasPersistentAuxSkill(fx.registry,
                                                        fx.player, 1001u));

  // 训练师在范围外不能开启商店。
  fx.registry.get<Position>(fx.trainer).x = 500.0f;
  const GameUiResult tooFarOpen = fx.Open();
  CHECK_FALSE(tooFarOpen.success);
  CHECK(tooFarOpen.code == ui::GameUiResultCode::TooFarAway);
  session = fx.registry.try_get<SkillShopSessionComponent>(fx.player);
  CHECK((session == nullptr || !session->open));

  // 拉回范围内可以开启；再次开启幂等，会话指向训练师。
  fx.registry.get<Position>(fx.trainer).x = 10.0f;
  CHECK(fx.Open().success);
  session = fx.registry.try_get<SkillShopSessionComponent>(fx.player);
  REQUIRE(session != nullptr);
  CHECK(session->open);
  CHECK(session->trainer == fx.trainer);

  // 关闭后会话关闭，购买再次被拒绝。
  CHECK(fx.Close().success);
  session = fx.registry.try_get<SkillShopSessionComponent>(fx.player);
  REQUIRE(session != nullptr);
  CHECK_FALSE(session->open);
  const GameUiResult afterClose = fx.Purchase(1001u);
  CHECK_FALSE(afterClose.success);
  CHECK(afterClose.code == ui::GameUiResultCode::DomainPrecondition);
  CHECK(fx.Gold() == 5000);

  // 打开后训练师离开范围（距离复核）拒绝购买且不扣钱。
  REQUIRE(fx.Open().success);
  fx.registry.get<Position>(fx.trainer).x = 500.0f;
  const GameUiResult farPurchase = fx.Purchase(1001u);
  CHECK_FALSE(farPurchase.success);
  CHECK(farPurchase.code == ui::GameUiResultCode::TooFarAway);
  CHECK(fx.Gold() == 5000);
  CHECK_FALSE(SkillUnlockService::HasPersistentAuxSkill(fx.registry,
                                                        fx.player, 1001u));
}

TEST_CASE("[Integration] Stage5 Shop - purchase deducts gold and unlocks "
          "persistent skill") {
  ShopFixture fx(3000);
  REQUIRE(fx.Open().success);

  const GameUiResult bought = fx.Purchase(1001u);
  CHECK(bought.success);
  CHECK(fx.Gold() == 2500); // 1001 基础投射 500G
  CHECK(SkillUnlockService::HasPersistentAuxSkill(fx.registry, fx.player,
                                                  1001u));
  CHECK(SkillUnlockService::HasAuxSkill(fx.registry, fx.player, 1001u));

  // 不同阶梯价格：1004 连锁 1200G，1009 引导 2500G；3000-500=2500 只够 1004。
  CHECK(fx.Purchase(1004u).success);
  CHECK(fx.Gold() == 1300);
  CHECK(SkillUnlockService::HasPersistentAuxSkill(fx.registry, fx.player,
                                                  1004u));

  // 金币不足：1009 需要 2500G，当前 1300G。
  const GameUiResult poor = fx.Purchase(1009u);
  CHECK_FALSE(poor.success);
  CHECK(poor.code == ui::GameUiResultCode::NotEnoughGold);
  CHECK(fx.Gold() == 1300);
  CHECK_FALSE(SkillUnlockService::HasPersistentAuxSkill(fx.registry,
                                                        fx.player, 1009u));

  // 已拥有不可重复购买：1001 再次购买失败且不扣钱。
  const GameUiResult dup = fx.Purchase(1001u);
  CHECK_FALSE(dup.success);
  CHECK(dup.code == ui::GameUiResultCode::AlreadyOwned);
  CHECK(fx.Gold() == 1300);

  // 非法技能 id 返回明确失败码。
  const GameUiResult unknown = fx.Purchase(8u);
  CHECK_FALSE(unknown.success);
  CHECK(unknown.code == ui::GameUiResultCode::InvalidTarget);
  CHECK(fx.Gold() == 1300);
}

TEST_CASE("[Integration] Stage5 Shop - purchases survive save/reload and "
          "equip/unequip rebuild") {
  TestSetupScope scope;
  REQUIRE(data::SkillScrollRegistry::Get().LoadFromJson(
      "assets/data/skill_scrolls.json"));
  entt::registry registry;
  const entt::entity player = MakePlayer(registry, 2000);
  const entt::entity trainer = MakeTrainer(registry);
  GameUiCommandHandler handler;
  {
    GameUiIntent intent = MakeIntent(GameUiIntentKind::OpenSkillShop);
    intent.payload.sourceDomainId = entt::to_integral(trainer);
    CHECK(handler.Execute(registry, intent).success);
    GameUiIntent buy = MakeIntent(GameUiIntentKind::PurchaseSkillScroll);
    buy.payload.skillId = 1001u;
    CHECK(handler.Execute(registry, buy).success);
  }
  CHECK(registry.get<InventoryComponent>(player).gold == 1500);

  // 穿脱装备不影响已购买的持久解锁；装备授予只是临时并集。
  const entt::entity chest =
      MakeGrantingItem(registry, 11, EquipmentSlot::Chest, {1009u});
  REQUIRE(PutInInventory(registry, player, chest));
  REQUIRE(InventorySystem::equipItem(registry, player, chest,
                                     EquipmentSlot::Chest));
  CHECK(SkillUnlockService::HasAuxSkill(registry, player, 1009u));
  CHECK(SkillUnlockService::HasAuxSkill(registry, player, 1001u));
  CHECK(InventorySystem::unequipItem(registry, player, EquipmentSlot::Chest));
  CHECK_FALSE(SkillUnlockService::HasAuxSkill(registry, player, 1009u));
  CHECK(SkillUnlockService::HasPersistentAuxSkill(registry, player, 1001u));
  CHECK(SkillUnlockService::HasAuxSkill(registry, player, 1001u));

  // 持久化：只写持久集合；装备授予由读档后的装备重建补回。
  SaveManager saveManager;
  const CharacterSaveData snapshot = saveManager.createSnapshot(registry);
  CHECK(snapshot.unlocked_aux_skills == std::vector<uint32_t>{1001u});
  const nlohmann::json json = SaveManager::BuildProgressionJson(snapshot);
  CHECK(json.at("header").at("version") == 4);
  CHECK(json.at("unlocked_aux_skills") == nlohmann::json({1001}));

  const CharacterSaveData parsed = SaveManager::ParseProgressionJson(json);
  entt::registry loaded;
  saveManager.restoreFromSnapshot(loaded, parsed);
  const auto playerView = loaded.view<PlayerTag>();
  REQUIRE(playerView.begin() != playerView.end());
  const entt::entity loadedPlayer = playerView.front();
  CHECK(SkillUnlockService::HasPersistentAuxSkill(loaded, loadedPlayer, 1001u));
  CHECK(SkillUnlockService::HasAuxSkill(loaded, loadedPlayer, 1001u));
  CHECK_FALSE(SkillUnlockService::HasAuxSkill(loaded, loadedPlayer, 1004u));
  // 重建不会清除购买的持久解锁。
  (void)SkillUnlockService::RebuildFromEquipment(loaded, loadedPlayer);
  CHECK(SkillUnlockService::HasAuxSkill(loaded, loadedPlayer, 1001u));
}

TEST_CASE("[Integration] Stage5 Shop - duplicate scroll refunds 50% price") {
  ShopFixture fx(500);
  REQUIRE(fx.Open().success);
  CHECK(fx.Purchase(1001u).success);
  CHECK(fx.Gold() == 0);

  // 已拥有时重复获取（卷轴使用/掉落）按 50% 售价返还金币。
  const int32_t refund =
      RefundDuplicateSkillScroll(fx.registry, fx.player, 1001u);
  CHECK(refund == 250);
  CHECK(fx.Gold() == 250);

  // 未拥有的技能不产生返金。
  const int32_t none =
      RefundDuplicateSkillScroll(fx.registry, fx.player, 1002u);
  CHECK(none == 0);
  CHECK(fx.Gold() == 250);

  // 未知技能/非法 id 同样不返金。
  CHECK(RefundDuplicateSkillScroll(fx.registry, fx.player, 8u) == 0);
  CHECK(fx.Gold() == 250);
}

TEST_CASE("[Integration] Stage5 Shop - snapshot exposes entries, prices and "
          "owned/affordable flags") {
  TestSetupScope scope;
  REQUIRE(data::SkillScrollRegistry::Get().LoadFromJson(
      "assets/data/skill_scrolls.json"));

  entt::registry registry;
  const entt::entity player = MakePlayer(registry, 1200);
  const entt::entity trainer = MakeTrainer(registry);
  GameUiCommandHandler handler;
  GameUiIntent openIntent = MakeIntent(GameUiIntentKind::OpenSkillShop);
  openIntent.payload.sourceDomainId = entt::to_integral(trainer);
  REQUIRE(handler.Execute(registry, openIntent).success);
  GameUiIntent buyIntent = MakeIntent(GameUiIntentKind::PurchaseSkillScroll);
  buyIntent.payload.skillId = 1001u;
  REQUIRE(handler.Execute(registry, buyIntent).success); // gold 700

  ui::GameUiSnapshotBuilder builder;
  const ui::GameUiSnapshot snapshot = builder.Build(registry);
  CHECK(snapshot.skillShop.open);
  CHECK(snapshot.skillShop.gold == 700);
  CHECK(snapshot.skillShop.entries.size() == 10);
  CHECK(snapshot.skillShop.trainerDomainId ==
        static_cast<std::uint64_t>(entt::to_integral(trainer)));

  const auto findEntry = [&](uint32_t skillId) -> const ui::GameUiSkillShopEntryView * {
    for (const auto &entry : snapshot.skillShop.entries) {
      if (entry.skillId == skillId) {
        return &entry;
      }
    }
    return nullptr;
  };

  for (uint32_t skillId = 1001u; skillId <= 1010u; ++skillId) {
    const ui::GameUiSkillShopEntryView *entry = findEntry(skillId);
    REQUIRE(entry != nullptr);
    CHECK(std::strlen(entry->name.data()) > 0);
    CHECK(std::strlen(entry->description.data()) > 0);
    CHECK(entry->price > 0);
    // 阶梯价格映射：1001-1003 基础 500G；1004/1007/1008/1010 连锁·区域
    // 1200G；1005/1006/1009 天降·引导 2500G。
    const bool basic = (skillId >= 1001u && skillId <= 1003u);
    const bool mid = (skillId == 1004u || skillId == 1007u ||
                      skillId == 1008u || skillId == 1010u);
    CHECK(entry->price == (basic ? 500 : (mid ? 1200 : 2500)));
  }

  // 已购买条目：owned=true, affordable=false。
  const auto *owned = findEntry(1001u);
  REQUIRE(owned != nullptr);
  CHECK(owned->owned);
  CHECK_FALSE(owned->affordable);

  // 1002 价格 500 <= 700：未拥有且买得起。
  const auto *affordable = findEntry(1002u);
  REQUIRE(affordable != nullptr);
  CHECK_FALSE(affordable->owned);
  CHECK(affordable->affordable);

  // 1004 价格 1200 > 700：未拥有且买不起。
  const auto *tooExpensive = findEntry(1004u);
  REQUIRE(tooExpensive != nullptr);
  CHECK_FALSE(tooExpensive->owned);
  CHECK_FALSE(tooExpensive->affordable);

  // 关闭会话后快照 open=false，条目仍可展示。
  GameUiIntent closeIntent = MakeIntent(GameUiIntentKind::CloseSkillShop);
  REQUIRE(handler.Execute(registry, closeIntent).success);
  const ui::GameUiSnapshot closedSnapshot = builder.Build(registry);
  CHECK_FALSE(closedSnapshot.skillShop.open);
  CHECK(closedSnapshot.skillShop.entries.size() == 10);
}

} // namespace NoMoreDay