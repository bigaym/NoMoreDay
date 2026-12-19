#include "TestCommon.hpp"

#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/stats/AttributePipeline.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

#include <algorithm>
#include <cstdint>

namespace NoMoreDay {
namespace {

void LoadBatch3Data() {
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
  CapabilityAssembler::ResetOverflowDropCountForTests();
  ItemFactory::ClearAffixDefinitionsForTests();
  ItemFactory::initialize();
  ItemTemplateRegistry::Instance().initializeDefaults();
}

entt::entity MakePlayer(entt::registry &registry) {
  const entt::entity entity = registry.create();
  registry.emplace<PlayerTag>(entity);
  registry.emplace<Position>(entity, 0.0f, 0.0f);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.max_health = 1000.0f;
  stats.health = 1000.0f;
  stats.max_mana = 500.0f;
  stats.mana = 500.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.max = 1000.0f;
  health.current = 1000.0f;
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

void FillLegendaryItem(ItemComponent &item, uint32_t itemId, uint32_t baseId,
                       ItemType type, EquipmentSlot slot, AffixType affixType) {
  item.id = itemId;
  item.baseId = baseId;
  item.name = "Batch3 Legendary Test Item";
  item.type = type;
  item.slot = slot;
  item.rarity = Rarity::Legendary;
  item.itemLevel = 60;
  item.quantity = 1;
  item.affixes.push_back(ItemFactory::createAffix(affixType, 7));
}

entt::entity MakeLegendaryItem(entt::registry &registry, uint32_t itemId,
                               uint32_t baseId, ItemType type,
                               EquipmentSlot slot, AffixType affixType) {
  const entt::entity entity = registry.create();
  ItemComponent item;
  FillLegendaryItem(item, itemId, baseId, type, slot, affixType);
  registry.emplace<ItemComponent>(entity, std::move(item));
  return entity;
}

} // namespace

TEST_CASE("[Integration] Stage4B E2E - 1030 宗师放宽同基底传奇上限与全属性加成") {
  LoadBatch3Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);

  // 先验证 1030 词缀授予 3055 状态。
  const entt::entity first = MakeLegendaryItem(
      registry, 7101, 1001, ItemType::Weapon, EquipmentSlot::MainHand,
      AffixType::Strength);
  const entt::entity second = MakeLegendaryItem(
      registry, 7102, 1001, ItemType::Weapon, EquipmentSlot::OffHand,
      AffixType::Strength);
  const entt::entity grandmaster = MakeLegendaryItem(
      registry, 7103, 3021, ItemType::Jewelry, EquipmentSlot::Ring,
      static_cast<AffixType>(1030));
  const auto &grandmasterItem = registry.get<ItemComponent>(grandmaster);
  REQUIRE(grandmasterItem.affixes.size() == 1u);
  CHECK(std::find(grandmasterItem.affixes[0].status_skill_ids.begin(),
                  grandmasterItem.affixes[0].status_skill_ids.end(), 3055u) !=
        grandmasterItem.affixes[0].status_skill_ids.end());

  auto &inventory = registry.get<InventoryComponent>(player);
  inventory.items[0] = first;
  inventory.items[1] = second;
  inventory.items[2] = grandmaster;

  // 无 3055 时，同基底传奇第二件被拒绝（主手/副手同一单手剑基底）。
  REQUIRE(InventorySystem::equipItem(registry, player, first,
                                     EquipmentSlot::MainHand));
  CHECK_FALSE(InventorySystem::equipItem(registry, player, second,
                                         EquipmentSlot::OffHand));

  // 装备 1030 戒指并处理能力状态，获得 3055 宗师。
  REQUIRE(InventorySystem::equipItem(registry, player, grandmaster,
                                     EquipmentSlot::Ring1));
  CapabilityAssembler::ProcessDirtyEntities(registry);
  const auto *statuses = registry.try_get<SkillStatusComponent>(player);
  REQUIRE(statuses != nullptr);
  CHECK(HasActiveStatusFlag(*statuses, StatusFlags::Grandmaster));

  // 3055 生效后允许同基底传奇第二件。
  REQUIRE(InventorySystem::equipItem(registry, player, second,
                                     EquipmentSlot::OffHand));
  const auto &equipment = registry.get<EquipmentComponent>(player);
  CHECK(equipment.get(EquipmentSlot::MainHand) == first);
  CHECK(equipment.get(EquipmentSlot::OffHand) == second);

  // 验证全属性 +15%：使用仅装备 1030 戒指的独立角色，主属性从 20 提升到 23。
  entt::registry attrRegistry;
  const entt::entity attrPlayer = MakePlayer(attrRegistry);
  const entt::entity attrRing = MakeLegendaryItem(
      attrRegistry, 7104, 3021, ItemType::Jewelry, EquipmentSlot::Ring,
      static_cast<AffixType>(1030));
  auto &attrInventory = attrRegistry.get<InventoryComponent>(attrPlayer);
  attrInventory.items[0] = attrRing;
  REQUIRE(InventorySystem::equipItem(attrRegistry, attrPlayer, attrRing,
                                     EquipmentSlot::Ring1));
  CapabilityAssembler::ProcessDirtyEntities(attrRegistry);
  AttributePipeline::Calculate(attrRegistry, attrPlayer);
  const auto &combat = attrRegistry.get<CombatStats>(attrPlayer);
  CHECK(combat.effective_strength == doctest::Approx(23.0f));
  CHECK(combat.effective_dexterity == doctest::Approx(23.0f));
  CHECK(combat.effective_intelligence == doctest::Approx(23.0f));
  CHECK(combat.effective_vitality == doctest::Approx(23.0f));

  // 直接施加状态（未经 CapabilityAssembler 同步 UMR）也应结算全属性加成。
  entt::registry directRegistry;
  const entt::entity directPlayer = MakePlayer(directRegistry);
  SkillStatusApplyParams params;
  params.status_skill_id = 3055;
  params.source_kind = TriggerSourceKind::Capability;
  params.source_id = 3055;
  params.caster = directPlayer;
  params.stacks = 1;
  params.max_stacks = 1;
  params.duration = -1.0f;
  params.remaining = -1.0f;
  params.status_flags = ToStatusFlagsMask(StatusFlags::Grandmaster);
  REQUIRE(SkillStatusService::ApplyStatus(directRegistry, directPlayer,
                                          params));
  AttributePipeline::Calculate(directRegistry, directPlayer);
  const auto &directStats = directRegistry.get<CombatStats>(directPlayer);
  CHECK(directStats.effective_strength == doctest::Approx(23.0f));
  CHECK(directStats.effective_dexterity == doctest::Approx(23.0f));
  CHECK(directStats.effective_intelligence == doctest::Approx(23.0f));
  CHECK(directStats.effective_vitality == doctest::Approx(23.0f));
}

TEST_CASE("[Integration] Stage4B E2E - 1008 影分身复刻上一个技能并继承 0.3x 伤害") {
  LoadBatch3Data();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  auto &stats = registry.get<CombatStats>(player);
  stats.min_weapon_damage = 100.0f;
  stats.max_weapon_damage = 100.0f;

  const entt::entity shadowBoots = MakeLegendaryItem(
      registry, 7201, 2002, ItemType::Armor, EquipmentSlot::Feet,
      static_cast<AffixType>(1008));
  const auto &bootsItem = registry.get<ItemComponent>(shadowBoots);
  REQUIRE(bootsItem.affixes.size() == 1u);
  CHECK(std::find(bootsItem.affixes[0].status_skill_ids.begin(),
                  bootsItem.affixes[0].status_skill_ids.end(), 3050u) !=
        bootsItem.affixes[0].status_skill_ids.end());
  auto &inventory = registry.get<InventoryComponent>(player);
  inventory.items[0] = shadowBoots;

  REQUIRE(InventorySystem::equipItem(registry, player, shadowBoots,
                                     EquipmentSlot::Feet));
  CapabilityAssembler::ProcessDirtyEntities(registry);
  const auto *statuses = registry.try_get<SkillStatusComponent>(player);
  REQUIRE(statuses != nullptr);
  CHECK(statuses->FindById(3050) != nullptr);

  // 先施放一个非移动技能，记录为“上一个技能”。
  auto &active = registry.get<ActiveSkillsComponent>(player);
  active.slots[0].id = 1002;
  active.slots[0].cooldown = 0.0f;
  active.slots[0].current_charges = 1;
  REQUIRE(SkillSystem::TryCast(registry, player, 0, Vector2{300.0f, 0.0f}));
  SkillSystem::UpdateStates(registry, 0.11f);
  const auto *lastCast = registry.try_get<LastCastSkillComponent>(player);
  REQUIRE(lastCast != nullptr);
  CHECK(lastCast->skill_id == 1002u);

  // 冲刺事件触发 3050：生成 3 秒影分身并立即绑定上一技能。
  ProcBudgetManager::Get().ResetForTests();
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateOnDash(player, 1, 300.0f));

  std::vector<entt::entity> mimics;
  registry.view<ShadowCloneMimic>().each([&](entt::entity entity,
                                            const ShadowCloneMimic &) {
    mimics.push_back(entity);
  });
  REQUIRE(mimics.size() == 1u);
  const entt::entity mimicEntity = mimics.front();
  const auto &mimic = registry.get<ShadowCloneMimic>(mimicEntity);
  const auto &shadow = registry.get<ShadowComponent>(mimicEntity);
  CHECK(mimic.owner == player);
  CHECK_FALSE(mimic.awaiting_skill);
  CHECK(shadow.snapshot.skill_id == 1002u);
  CHECK(shadow.damage_scale == doctest::Approx(0.3f));
  CHECK(shadow.lifetime == doctest::Approx(3.0f));
  CHECK(shadow.delay == doctest::Approx(0.0f));
  CHECK_FALSE(shadow.triggered);
  CHECK(shadow.snapshot.stats.min_weapon_damage == doctest::Approx(30.0f));
  CHECK(shadow.snapshot.stats.max_weapon_damage == doctest::Approx(30.0f));

  // 同一本体最多保留 1 个模仿分身。
  const entt::entity extra = SkillSystem::SpawnShadowClone(
      registry, player, Vector2{0.0f, 0.0f}, 0.3f, 3.0f);
  REQUIRE(extra != entt::null);
  std::size_t mimicCount = 0;
  registry.view<ShadowCloneMimic>().each(
      [&](entt::entity, const ShadowCloneMimic &) { ++mimicCount; });
  CHECK(mimicCount == 1u);
}

} // namespace NoMoreDay
