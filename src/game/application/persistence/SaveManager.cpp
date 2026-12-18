#include "game/application/persistence/SaveManager.hpp"
#include "core/logging/Logger.hpp"
#include "core/math/UUID.hpp"
#include "engine/resource/AssetRegistry.hpp"
#include "game/foundation/SharedContext.hpp"
#include "game/foundation/components/Combat.hpp"
#include "game/foundation/components/Common.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/MaterialBankComponent.hpp"
#include "game/foundation/components/PersistentCooldownComponent.hpp"
#include "game/foundation/components/PlayerProfile.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StashComponent.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "game/foundation/data/StatusSkillIdsJson.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/SharedStash.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"
#include "game/systems/item/storage/ItemStorageTypes.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"
#include "game/systems/skill/BladeMasteryService.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "raylib.h"
#include <tracy/Tracy.hpp>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace NoMoreDay {

ItemStorageService *SaveManager::GetItemStorageService(entt::registry *registry) noexcept {
  if (m_itemStorage) {
    return m_itemStorage;
  }
  if (registry) {
    if (auto *ctx = GetSharedContext(*registry)) {
      if (ctx->itemStorage) {
        return ctx->itemStorage;
      }
    }
    if (registry->ctx().contains<ItemStorageService *>()) {
      return registry->ctx().get<ItemStorageService *>();
    }
  }
  return nullptr;
}

namespace {

bool IsValidPersistentCooldownSourceKind(const TriggerSourceKind kind) {
  const auto raw = static_cast<uint8_t>(kind);
  return raw >= static_cast<uint8_t>(TriggerSourceKind::SkillSpec) &&
         raw <= static_cast<uint8_t>(TriggerSourceKind::Capability);
}

bool IsValidPersistentCooldown(const PersistentCooldownSaveData &entry) {
  return IsValidPersistentCooldownSourceKind(entry.source_kind) &&
         std::isfinite(entry.remaining) && entry.remaining > 0.0f;
}

bool IsValidTimedStatus(const TimedSkillStatusSaveData &entry) {
  // 限时状态与持久冷却共用合法来源判定，拒绝 None/未知枚举值。
  return IsValidPersistentCooldownSourceKind(entry.source_kind) &&
         entry.status_skill_id >= SkillStatusComponent::kMinStatusSkillId &&
         entry.status_skill_id <= SkillStatusComponent::kMaxStatusSkillId &&
         std::isfinite(entry.duration) && entry.duration > 0.0f &&
         std::isfinite(entry.remaining) && entry.remaining > 0.0f;
}

bool AreCapabilityRegistriesLoadedForSave(const CharacterSaveData &data) {
  const bool hasNewFields =
      !data.persistent_cooldowns.empty() || !data.timed_skill_statuses.empty() ||
      !data.unlocked_aux_skills.empty();
  if (!hasNewFields) {
    // 旧版 v4 存档不含新增字段，不强制要求注册表已加载，保持兼容。
    return true;
  }
  if (SkillRegistry::Get().GetAllSkills().empty()) {
    LOG_ERROR("SaveManager: Capability save requires SkillRegistry loaded.");
    return false;
  }
  if (StatusSkillRegistry::Get().Empty()) {
    LOG_ERROR("SaveManager: Capability save requires StatusSkillRegistry loaded.");
    return false;
  }
  return true;
}

Affix MakeSideDataAffix(const ItemSideTableData *side) {
  Affix affix;
  affix.type = AffixType::Count;
  if (side != nullptr) {
    affix.modifier_record_ids = side->modifier_record_ids;
    affix.status_skill_ids = side->status_skill_ids;
    // 存储轨与 ECS 轨统一使用 INVALID_SKILL_ID 表示未授予，直接透传。
    affix.granted_active_skill_id = side->granted_active_skill_id;
  }
  return affix;
}

entt::entity ProjectStoredEquipmentItem(entt::registry &registry,
                                        const ItemStorageService &storage,
                                        ItemHandle handle,
                                        EquipmentSlot parentSlot) {
  const ItemStore &store = storage.getStore();
  if (!handle || !store.isValid(handle)) {
    return entt::null;
  }
  const ItemInstance *inst = store.get(handle);
  if (inst == nullptr) {
    return entt::null;
  }
  const ItemSideTableData *side = store.getSideTable(handle);
  const ItemTemplate *tmpl =
      ItemTemplateRegistry::Get().find(inst->baseId);

  auto itemEntity = registry.create();
  ItemComponent item;
  item.id = static_cast<uint32_t>(inst->instanceId);
  item.baseId = inst->baseId;
  item.name = tmpl != nullptr ? tmpl->name : std::string();
  item.description = tmpl != nullptr ? tmpl->description : std::string();
  item.type = tmpl != nullptr ? tmpl->type : ItemType::Material;
  item.slot = (tmpl != nullptr && tmpl->slot != EquipmentSlot::None)
                  ? tmpl->slot
                  : parentSlot;
  item.rarity = static_cast<Rarity>(inst->rarity);
  item.itemLevel = inst->itemLevel;
  item.quantity = inst->quantity;
  item.maxStack = tmpl != nullptr ? tmpl->maxStack : 1;
  item.attack = inst->attack;
  item.defense = inst->defense;
  item.value = inst->value;
  item.forgingPotential = inst->forgingPotential;
  item.legendaryPotential = inst->legendaryPotential;
  item.isTwoHanded = inst->isTwoHanded();
  item.isLocked = inst->isLocked();
  item.activeRunewordId = inst->activeRunewordId;
  item.bagCapacity = tmpl != nullptr ? tmpl->bagCapacity : 0;
  item.weaponSubtype =
      tmpl != nullptr ? tmpl->weaponSubtype : WeaponSubtype::None;
  item.catalystKind =
      tmpl != nullptr ? tmpl->catalystKind : CatalystKind::None;
  item.textureId = tmpl != nullptr ? tmpl->textureId : 0;
  if (tmpl != nullptr) {
    item.setName = tmpl->setName;
    item.setNameHash = tmpl->setNameHash;
    item.setBonuses = tmpl->setBonuses;
  }

  const size_t affixCount =
      (std::min)(static_cast<size_t>(inst->affixCount), inst->affixes.size());
  for (size_t i = 0; i < affixCount; ++i) {
    const CompactAffix &compact = inst->affixes[i];
    Affix affix;
    affix.type = compact.type;
    affix.value = compact.value;
    affix.tier = compact.tier;
    affix.isPrefix = compact.isPrefix;
    item.affixes.push_back(affix);
  }
  if (side != nullptr && (!side->modifier_record_ids.empty() ||
                          !side->status_skill_ids.empty() ||
                          side->hasGrantedActiveSkill())) {
    item.affixes.push_back(MakeSideDataAffix(side));
  }
  if (side != nullptr) {
    item.conversions = side->conversions;
    item.damage_modifiers = side->damage_modifiers;
    item.skill_modifiers = side->skill_modifiers;
  }

  // 符文插槽：按父装备类别把侧表能力写入对应符文效果列表。
  const size_t socketCount =
      (std::min)(static_cast<size_t>(inst->socketCount), inst->sockets.size());
  for (size_t i = 0; i < socketCount; ++i) {
    const ItemHandle runeHandle = inst->sockets[i];
    if (!runeHandle || !store.isValid(runeHandle)) {
      continue;
    }
    const ItemInstance *runeInst = store.get(runeHandle);
    if (runeInst == nullptr) {
      continue;
    }
    const ItemSideTableData *runeSide = store.getSideTable(runeHandle);
    auto runeEntity = registry.create();
    ItemComponent runeItem;
    runeItem.id = static_cast<uint32_t>(runeInst->instanceId);
    runeItem.baseId = runeInst->baseId;
    runeItem.type = ItemType::Material;
    runeItem.slot = EquipmentSlot::None;
    runeItem.quantity = runeInst->quantity;
    runeItem.maxStack = 99;
    registry.emplace<ItemComponent>(runeEntity, std::move(runeItem));
    auto &rune = registry.emplace<RuneComponent>(runeEntity);
    if (runeSide != nullptr && (!runeSide->modifier_record_ids.empty() ||
                                !runeSide->status_skill_ids.empty())) {
      Affix runeAffix = MakeSideDataAffix(runeSide);
      if (item.type == ItemType::Weapon) {
        rune.weaponEffects.push_back(std::move(runeAffix));
      } else if (item.slot == EquipmentSlot::Neck ||
                 item.slot == EquipmentSlot::Ring ||
                 item.slot == EquipmentSlot::Ring1 ||
                 item.slot == EquipmentSlot::Ring2) {
        rune.jewelryEffects.push_back(std::move(runeAffix));
      } else {
        rune.armorEffects.push_back(std::move(runeAffix));
      }
    }
    item.sockets.push_back(runeEntity);
  }
  item.socketCount = static_cast<int>(item.sockets.size());

  registry.emplace<ItemComponent>(itemEntity, std::move(item));
  return itemEntity;
}

void ProjectEquippedItemsToEcs(entt::registry &registry,
                               const ItemStorageService &storage,
                               EquipmentComponent &equipment) {
  const auto &equipmentSlots = storage.getEquipmentSlots();
  // 仅投影真实装备槽（MainHand..Ring2）；Ring(12) 为通用/非装备栏索引，不重复投影。
  for (size_t i = 1;
       i < equipmentSlots.size() &&
       i < static_cast<size_t>(EquipmentSlot::Ring);
       ++i) {
    const EquipmentSlot slot = static_cast<EquipmentSlot>(i);
    const entt::entity itemEntity = ProjectStoredEquipmentItem(
        registry, storage, equipmentSlots[i], slot);
    if (itemEntity != entt::null) {
      equipment.Set(slot, itemEntity);
    }
  }
}

} // namespace

nlohmann::json SaveManager::BuildProgressionJson(const CharacterSaveData &charData) {
  nlohmann::json progJson = {
      {"header", charData.header},
      {"primaryStats", charData.primaryStats},
      {"position", charData.position},
      {"mapId", charData.mapId},
      {"skills", charData.skills},
      {"skill_contract_runtime", charData.skill_contract_runtime},
      {"astrolabe", charData.astrolabe},
      {"combatHistory", charData.combatHistory},
      {"persistent_cooldowns", charData.persistent_cooldowns},
      {"timed_skill_statuses", charData.timed_skill_statuses},
      {"unlocked_aux_skills",
       SortedUniqueUnlockedAuxSkillIds(charData.unlocked_aux_skills)}
  };
  if (charData.blade_mastery.has_value()) {
    progJson["blade_mastery"] = charData.blade_mastery.value();
  }
  if (charData.blade_resource.has_value()) {
    progJson["blade_resource"] = charData.blade_resource.value();
  }
  if (charData.blade_signature_skill.has_value()) {
    progJson["blade_signature_skill"] = charData.blade_signature_skill.value();
  }
  return progJson;
}

CharacterSaveData SaveManager::ParseProgressionJson(const nlohmann::json &progJson) {
  CharacterSaveData charData;
  charData.header = progJson.value("header", SaveHeader{});
  charData.primaryStats = progJson.value("primaryStats", PrimaryStats{});
  charData.position = progJson.value("position", Position{});
  charData.mapId = progJson.value("mapId", std::string("Town_01"));
  charData.skills = progJson.value("skills", ActiveSkillsComponent{});
  charData.skill_contract_runtime = progJson.value("skill_contract_runtime", SkillContractRuntimeSaveData{});
  charData.astrolabe = progJson.value("astrolabe", AstrolabeComponent{});
  charData.combatHistory = progJson.value("combatHistory", PlayerCombatHistory{});
  if (progJson.contains("persistent_cooldowns")) {
    charData.persistent_cooldowns =
        progJson["persistent_cooldowns"].get<std::vector<PersistentCooldownSaveData>>();
  }
  if (progJson.contains("timed_skill_statuses")) {
    charData.timed_skill_statuses =
        progJson["timed_skill_statuses"].get<std::vector<TimedSkillStatusSaveData>>();
  }
  if (progJson.contains("unlocked_aux_skills")) {
    charData.unlocked_aux_skills = SortedUniqueUnlockedAuxSkillIds(
        progJson["unlocked_aux_skills"].get<std::vector<uint32_t>>());
  } else {
    charData.unlocked_aux_skills.clear();
  }
  if (progJson.contains("blade_mastery")) {
    charData.blade_mastery = progJson["blade_mastery"].get<BladeMasteryComponent>();
  }
  if (progJson.contains("blade_resource")) {
    charData.blade_resource = progJson["blade_resource"].get<BladeResourceComponent>();
  }
  if (progJson.contains("blade_signature_skill")) {
    charData.blade_signature_skill = progJson["blade_signature_skill"].get<BladeSignatureSkillComponent>();
  }
  return charData;
}

CharacterSaveData SaveManager::createSnapshot(entt::registry &registry) {
  ZoneScopedN("SaveManager::createSnapshot");
  CharacterSaveData data;
  data.header.version = CURRENT_CHARACTER_SAVE_VERSION;

  auto view = registry.view<PlayerTag>();
  if (view.begin() == view.end()) {
    LOG_WARN("SaveManager: No player entity found for snapshot.");
    return data;
  }

  auto playerEntity = *view.begin();

  // Core data
  if (registry.all_of<Position>(playerEntity))
    data.position = registry.get<Position>(playerEntity);
  if (registry.all_of<PrimaryStats>(playerEntity))
    data.primaryStats = registry.get<PrimaryStats>(playerEntity);

  // Progression
  if (registry.all_of<ActiveSkillsComponent>(playerEntity))
    data.skills = registry.get<ActiveSkillsComponent>(playerEntity);
  if (registry.all_of<SkillContractRuntimeComponent>(playerEntity)) {
    const auto &runtime =
        registry.get<SkillContractRuntimeComponent>(playerEntity);
    data.skill_contract_runtime.version = runtime.version;

    std::unordered_map<uint32_t, SkillContractRuntimeSkillSaveData> by_skill;
    for (const auto &[skill_id, transmuter_node] :
         runtime.active_transmuter_node_by_skill) {
      by_skill[skill_id].skill_id = skill_id;
      by_skill[skill_id].active_transmuter_node = transmuter_node;
    }
    for (const auto &[node_id, remaining] : runtime.trigger_cooldowns) {
      const uint32_t skill_id = node_id / 100;
      auto &entry = by_skill[skill_id];
      entry.skill_id = skill_id;
      entry.trigger_cooldowns.push_back({.node_id = node_id, .remaining = remaining});
    }
    data.skill_contract_runtime.skills.reserve(by_skill.size());
    for (auto &[_, entry] : by_skill) {
      data.skill_contract_runtime.skills.push_back(std::move(entry));
    }
  }
  if (registry.all_of<AstrolabeComponent>(playerEntity))
    data.astrolabe = registry.get<AstrolabeComponent>(playerEntity);
  if (registry.all_of<BladeMasteryComponent>(playerEntity)) {
    data.blade_mastery = registry.get<BladeMasteryComponent>(playerEntity);
  }
  if (registry.all_of<BladeResourceComponent>(playerEntity)) {
    data.blade_resource = registry.get<BladeResourceComponent>(playerEntity);
  }
  if (registry.all_of<BladeSignatureSkillComponent>(playerEntity)) {
    data.blade_signature_skill =
        registry.get<BladeSignatureSkillComponent>(playerEntity);
  }

  // Combat History
  if (registry.all_of<PlayerCombatHistory>(playerEntity)) {
    data.combatHistory = registry.get<PlayerCombatHistory>(playerEntity);
  }

  // 持久化冷却与限时状态
  if (const auto *cooldowns =
          registry.try_get<PersistentCooldownComponent>(playerEntity)) {
    for (uint8_t i = 0; i < cooldowns->ClampedCount(); ++i) {
      const auto &slot = cooldowns->slots[i];
      PersistentCooldownSaveData entry;
      entry.source_kind = slot.source_kind;
      entry.source_id = slot.source_id;
      entry.entry_id = slot.entry_id;
      entry.remaining = slot.remaining;
      if (IsValidPersistentCooldown(entry)) {
        data.persistent_cooldowns.push_back(entry);
      }
    }
  }
  if (const auto *statuses =
          registry.try_get<SkillStatusComponent>(playerEntity)) {
    const auto &statusRegistry = StatusSkillRegistry::Get();
    for (uint8_t i = 0; i < statuses->ClampedCount(); ++i) {
      const auto &inst = statuses->instances[i];
      if (inst.status_skill_id == 0 || !std::isfinite(inst.duration) ||
          inst.duration <= 0.0f || !std::isfinite(inst.remaining) ||
          inst.remaining <= 0.0f) {
        continue;
      }
      if (inst.HasFlag(StatusFlags::IsAuraChild)) {
        continue;
      }
      if (const auto *def = statusRegistry.Get(inst.status_skill_id);
          def != nullptr && def->HasFlag(StatusFlags::IsAuraChild)) {
        continue;
      }
      TimedSkillStatusSaveData entry;
      entry.status_skill_id = inst.status_skill_id;
      entry.source_kind = inst.source_kind;
      entry.source_id = inst.source_id;
      entry.stacks = inst.stacks;
      entry.duration = inst.duration;
      entry.remaining = inst.remaining;
      if (IsValidTimedStatus(entry)) {
        data.timed_skill_statuses.push_back(entry);
      }
    }
  }

  // 已解锁拓展主动技能：只写持久集合（购买/卷轴/读档），装备授予由装备重建，
  // 不进入存档，避免穿脱装备把临时授予固化。
  if (const auto *unlocked =
          SkillUnlockService::GetPersistentUnlockedAuxSkills(registry,
                                                             playerEntity)) {
    data.unlocked_aux_skills = *unlocked;
  }
  SkillUnlockService::MarkPersistentClean(registry, playerEntity);

  // Header
  data.header.name = "玩家0";
  if (const auto *playerName = registry.try_get<PlayerName>(playerEntity);
      playerName && !playerName->value.empty()) {
    data.header.name = playerName->value;
  }
  data.header.characterClass = "SwordCultivator";
  if (const auto *stats = registry.try_get<PlayerStats>(playerEntity)) {
    data.header.level = stats->level;
  } else if (const auto *level = registry.try_get<PlayerLevel>(playerEntity)) {
    data.header.level = level->value;
  }
  data.header.playtime = 0;
  if (const auto *playtime = registry.try_get<PlayerPlaytime>(playerEntity)) {
    const double now = static_cast<double>(GetTime());
    const double elapsed = (std::max)(0.0, now - playtime->session_start_time);
    data.header.playtime = playtime->NonNegativeAccumulated() +
                           static_cast<int64_t>(std::floor(elapsed));
  }
  data.header.timestamp = std::time(nullptr);
  return data;
}

void SaveManager::restoreFromSnapshot(entt::registry &registry,
                                      const CharacterSaveData &data) {
  ZoneScopedN("SaveManager::restoreFromSnapshot");

  // 重置世界状态
  registry.clear();

  auto player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<IDComponent>(player, Utils::UUID::from("Player"));
  registry.emplace<Radius>(player, 5.0f);
  registry.emplace<GPUIndex>(player, -1);
  registry.emplace<Velocity>(player, 0.0f, 0.0f);
  registry.emplace<InputComponent>(player);
  auto &pStats = registry.emplace<PlayerStats>(player);
  pStats.level = data.header.level;
  registry.emplace<CombatStats>(player);
  registry.emplace<VisionComponent>(player, 600.0f);
  registry.emplace<StatsDirty>(player);
  registry.emplace<DashComponent>(player);
  registry.emplace<MovementStanceComponent>(player);
  registry.emplace<MovementAccumulator>(player);
  registry.emplace<AttackState>(player);
  registry.emplace<TextureIDComponent>(player, assets::textures::Player_Warrior.id);
  registry.emplace<PlayerName>(player, data.header.name.empty()
                                           ? std::string("玩家0")
                                           : data.header.name);
  registry.emplace<PlayerPlaytime>(
      player, (std::max)(int64_t{0}, data.header.playtime),
      static_cast<double>(GetTime()));
  registry.emplace<PlayerLevel>(player, data.header.level);
  registry.emplace<Position>(player, data.position);
  registry.emplace<PrimaryStats>(player, data.primaryStats);

  ItemStorageService *storage = GetItemStorageService(&registry);

  // 单轨模式：物品数据已由 ItemPersistenceCodec 直接解码灌入 ItemStorageService
  // 玩家实体挂载轻量 ECS 容器组件镜像标量，无需创建任何重复的 ECS Item 实体
  auto &inv = registry.emplace<InventoryComponent>(player);
  if (storage) {
    inv.gold = storage->getGold();
    inv.capacity = static_cast<int32_t>(storage->getInventorySlots().size());
  } else {
    inv.gold = 0;
    inv.capacity = InventoryComponent::BASE_CAPACITY;
  }
  inv.items.assign(inv.capacity, entt::null);
  inv.bag_slots.fill(entt::null);

  registry.emplace<MaterialBankComponent>(player);
  auto &equipment = registry.emplace<EquipmentComponent>(player);
  if (storage) {
    // 单轨存储恢复后把已穿戴装备投影回 ECS，供能力装配器重建授予状态/规则。
    ProjectEquippedItemsToEcs(registry, *storage, equipment);
  }
  auto &stash = registry.emplace<PersonalStashComponent>(player);
  if (storage) {
    stash.unlockedTabs = storage->getUnlockedPages(ContainerKind::PersonalStash);
    stash.tabs.resize(stash.unlockedTabs);
    const auto &metas = storage->getPersonalStashMeta();
    for (size_t i = 0; i < stash.tabs.size() && i < metas.size(); ++i) {
      stash.tabs[i].name = metas[i].name;
      stash.tabs[i].type = static_cast<StashTabType>(metas[i].type);
      stash.tabs[i].iconId = metas[i].iconId;
      stash.tabs[i].color = metas[i].color;
    }
  }

  // Skills & Astrolabe
  registry.emplace<ActiveSkillsComponent>(player, data.skills);
  // 先注入存档的持久解锁集合，随后按恢复后的装备重算并集，保证购买/卷轴解锁
  // 不会因穿脱装备或读档丢失。
  SkillUnlockService::SetPersistentUnlockedAuxSkills(
      registry, player, data.unlocked_aux_skills);

  auto &runtime = registry.emplace<SkillContractRuntimeComponent>(player);
  runtime.version = data.skill_contract_runtime.version;
  runtime.active_transmuter_node_by_skill.clear();
  runtime.trigger_cooldowns.clear();
  for (const auto &entry : data.skill_contract_runtime.skills) {
    if (entry.active_transmuter_node != 0) {
      runtime.active_transmuter_node_by_skill[entry.skill_id] =
          entry.active_transmuter_node;
    }
    for (const auto &cd : entry.trigger_cooldowns) {
      if (cd.remaining > 0.0f) {
        runtime.trigger_cooldowns[cd.node_id] = cd.remaining;
      }
    }
  }
  registry.emplace<AstrolabeComponent>(player, data.astrolabe);
  registry.emplace<PlayerCombatHistory>(player, data.combatHistory);
  if (data.blade_mastery.has_value()) {
    registry.emplace<BladeMasteryComponent>(player, data.blade_mastery.value());
  }
  if (data.blade_resource.has_value()) {
    auto resource = data.blade_resource.value();
    resource.time_since_last_gain = 0.0f;
    resource.last_crit_bonus_time = -999.0f;
    resource.crit_bonus_feedback_timer = 0.0f;
    resource.restart_window_timer = 0.0f;
    resource.restart_window_ready = false;
    resource.decay_tick_timer = 0.0f;
    resource.hit_tracking.clear();
    registry.emplace<BladeResourceComponent>(player, resource);
    systems::BladeResourceService::SyncLegacySwordIntent(registry, player);
  }
  if (data.blade_signature_skill.has_value()) {
    registry.emplace<BladeSignatureSkillComponent>(
        player, data.blade_signature_skill.value());
  }
  systems::BladeMasteryService::RefreshPlayerState(registry, player);

  // 恢复持久化冷却：过滤非正剩余时间与无效来源类型。
  for (const auto &entry : data.persistent_cooldowns) {
    if (!IsValidPersistentCooldown(entry)) {
      LOG_WARN("SaveManager: Skip invalid persistent cooldown entry.");
      continue;
    }
    PersistentCooldownService::SetCooldown(
        registry, player, entry.source_kind, entry.source_id, entry.entry_id,
        entry.remaining);
  }

  // 恢复限时状态：常驻/aura child/未注册状态不恢复，caster 运行时引用清空。
  const auto &statusRegistry = StatusSkillRegistry::Get();
  for (const auto &entry : data.timed_skill_statuses) {
    if (!IsValidTimedStatus(entry)) {
      LOG_WARN("SaveManager: Skip invalid timed status entry {}.", entry.status_skill_id);
      continue;
    }
    const StatusSkillDef *def = statusRegistry.Get(entry.status_skill_id);
    if (def == nullptr) {
      LOG_WARN("SaveManager: Skip unknown timed status {}.",
               entry.status_skill_id);
      continue;
    }
    if (def->HasFlag(StatusFlags::IsAuraChild)) {
      LOG_WARN("SaveManager: Skip aura child status {}.",
               entry.status_skill_id);
      continue;
    }
    SkillStatusApplyParams params;
    params.status_skill_id = entry.status_skill_id;
    params.source_kind = entry.source_kind;
    params.source_id = entry.source_id;
    params.caster = entt::null;
    params.max_stacks = def->max_stacks > 0 ? def->max_stacks : static_cast<int16_t>(1);
    const int16_t rawStacks = entry.stacks > 0 ? entry.stacks : static_cast<int16_t>(1);
    params.stacks = static_cast<int16_t>(
        (std::min)(static_cast<int32_t>(rawStacks),
                   static_cast<int32_t>(params.max_stacks)));
    params.duration = entry.duration;
    params.remaining = (std::min)(entry.remaining, entry.duration);
    params.status_flags = def->status_flags;
    params.stack_policy = def->stack_policy;
    if (!SkillStatusService::ApplyStatus(registry, player, params)) {
      LOG_WARN("SaveManager: Failed to restore timed status {}.",
               entry.status_skill_id);
    }
  }

  // 基础数据、冷却与限时状态恢复完毕后重建能力装配，并标记属性重算。
  // 旧版存档未加载能力注册表且无能力数据时跳过重建，避免空注册表触发不可用路径。
  if (!StatusSkillRegistry::Get().Empty() &&
      !SkillRegistry::Get().GetAllSkills().empty()) {
    CapabilityAssembler::Rebuild(registry, player);
  } else if (!data.persistent_cooldowns.empty() ||
             !data.timed_skill_statuses.empty()) {
    LOG_WARN("SaveManager: Capability registries unavailable, skip capability rebuild.");
  } else {
    LOG_INFO("SaveManager: save without capability data, skip capability rebuild.");
  }
  // 恢复后的装备是解锁集合的唯一来源；未穿戴装备时清空，避免旧档残留临时授予。
  (void)SkillUnlockService::RebuildFromEquipment(registry, player);
  registry.get_or_emplace<StatsDirty>(player);

  LOG_INFO("SaveManager: Character restored from snapshot.");
}

namespace {

void CollectStatusSkillIdsFromAffixes(const std::vector<Affix> &affixes,
                                      std::vector<uint32_t> &out) {
  for (const auto &affix : affixes) {
    out.insert(out.end(), affix.status_skill_ids.begin(),
               affix.status_skill_ids.end());
  }
}

// 汇总词缀上的主动技能授予 ID；同一装备应只授予一个主动技能，多值仅保留首个并告警。
void CollectGrantedActiveSkillIdsFromAffixes(const std::vector<Affix> &affixes,
                                             std::vector<uint32_t> &out) {
  for (const auto &affix : affixes) {
    if (affix.HasGrantedActiveSkill() &&
        IsAuxActiveSkillId(affix.granted_active_skill_id)) {
      out.push_back(affix.granted_active_skill_id);
    }
  }
}

// 把 ECS 装备附件上的状态技能同步回单轨存储侧表，确保生成→装备→存档→重载全链路保真。
void SyncEquippedStatusSkillIdsToStorage(entt::registry &registry,
                                         ItemStorageService &storage) {
  const auto &equipmentSlots = storage.getEquipmentSlots();
  ItemStore &store = storage.getStoreMutable();
  auto view = registry.view<EquipmentComponent>();
  for (const entt::entity equipmentEntity : view) {
    if (equipmentEntity == entt::null) {
      continue;
    }
    const auto &equipment =
        registry.get<EquipmentComponent>(equipmentEntity);
    const size_t limit = (std::min)(
        equipmentSlots.size(), static_cast<size_t>(EquipmentSlot::Ring));
    for (size_t i = 1; i < limit; ++i) {
      const ItemHandle handle = equipmentSlots[i];
      if (!handle || !store.isValid(handle) ||
          i >= equipment.slots.size()) {
        continue;
      }
      const entt::entity itemEntity = equipment.slots[i];
      if (itemEntity == entt::null) {
        continue;
      }
      const ItemComponent *item = registry.try_get<ItemComponent>(itemEntity);
      if (item == nullptr) {
        continue;
      }
      std::vector<uint32_t> statusIds;
      CollectStatusSkillIdsFromAffixes(item->affixes, statusIds);
      std::vector<uint32_t> grantedIds;
      CollectGrantedActiveSkillIdsFromAffixes(item->implicits, grantedIds);
      CollectGrantedActiveSkillIdsFromAffixes(item->affixes, grantedIds);
      for (const entt::entity runeEntity : item->sockets) {
        if (runeEntity == entt::null) {
          continue;
        }
        const RuneComponent *rune = registry.try_get<RuneComponent>(runeEntity);
        if (rune == nullptr) {
          continue;
        }
        CollectStatusSkillIdsFromAffixes(rune->weaponEffects, statusIds);
        CollectStatusSkillIdsFromAffixes(rune->jewelryEffects, statusIds);
        CollectStatusSkillIdsFromAffixes(rune->armorEffects, statusIds);
        CollectGrantedActiveSkillIdsFromAffixes(rune->weaponEffects, grantedIds);
        CollectGrantedActiveSkillIdsFromAffixes(rune->jewelryEffects, grantedIds);
        CollectGrantedActiveSkillIdsFromAffixes(rune->armorEffects, grantedIds);
      }
      if (statusIds.empty() && grantedIds.empty()) {
        continue;
      }
      ItemSideTableData side;
      if (const ItemSideTableData *existing = store.getSideTable(handle)) {
        side = *existing;
      }
      bool changed = false;
      if (!statusIds.empty()) {
        std::vector<uint32_t> merged = side.status_skill_ids;
        merged.insert(merged.end(), statusIds.begin(), statusIds.end());
        std::vector<uint32_t> normalized =
            NormalizeStatusSkillIds(merged, "SaveManager.Equipment");
        if (!normalized.empty() && side.status_skill_ids != normalized) {
          side.status_skill_ids = std::move(normalized);
          changed = true;
        }
      }
      if (!grantedIds.empty()) {
        if (grantedIds.size() > 1) {
          LOG_WARN("SaveManager: item handle {} has multiple granted active "
                   "skills, keeping first id {}",
                   handle.index, grantedIds.front());
        }
        if (side.granted_active_skill_id != grantedIds.front()) {
          side.granted_active_skill_id = grantedIds.front();
          changed = true;
        }
      }
      if (changed) {
        store.setSideTable(handle, std::move(side));
      }
    }
  }
}

ItemHandle CloneItemDeep(const ItemStore &srcStore, ItemHandle srcHandle, ItemStore &dstStore, bool &outSuccess) {
  if (!srcHandle || !srcStore.isValid(srcHandle)) {
    return ItemHandle{0, 0};
  }
  const ItemInstance *srcInst = srcStore.get(srcHandle);
  if (!srcInst) {
    outSuccess = false;
    LOG_ERROR("CloneItemDeep: Source handle is valid but instance is null");
    return ItemHandle{0, 0};
  }
  ItemInstance cloned = *srcInst;
  for (size_t i = 0; i < cloned.sockets.size(); ++i) {
    if (cloned.sockets[i]) {
      cloned.sockets[i] = CloneItemDeep(srcStore, cloned.sockets[i], dstStore, outSuccess);
      if (!cloned.sockets[i]) {
        LOG_WARN("CloneItemDeep: Failed to clone nested socket item at index {}", i);
      }
    }
  }
  ItemHandle dstHandle = dstStore.create(cloned);
  if (!dstHandle) {
    outSuccess = false;
    LOG_ERROR("CloneItemDeep: Failed to create cloned item in dstStore (pool full)");
    return ItemHandle{0, 0};
  }
  if (const auto *side = srcStore.getSideTable(srcHandle)) {
    if (!side->empty()) {
      dstStore.setSideTable(dstHandle, *side);
    }
  }
  return dstHandle;
}
} // namespace

bool SaveManager::restoreSharedStashFrom(ItemStorageService &target,
                                         const ItemStorageService &source) {
  target.clearContainer(ContainerKind::SharedStash);
  target.setUnlockedPages(ContainerKind::SharedStash,
                          source.getUnlockedPages(ContainerKind::SharedStash));
  const auto &pages = source.getSharedStashPages();
  bool allCloned = true;
  for (size_t p = 0; p < pages.size(); ++p) {
    for (size_t s = 0; s < pages[p].size(); ++s) {
      ItemHandle h = pages[p][s];
      if (h) {
        bool cloneOk = true;
        ItemHandle newH = CloneItemDeep(source.getStore(), h, target.getStoreMutable(), cloneOk);
        if (newH && cloneOk) {
          target.setSlotHandle(
              SlotRef{ContainerKind::SharedStash, 0, static_cast<uint16_t>(p),
                      static_cast<uint16_t>(s)},
              newH);
        } else {
          allCloned = false;
          LOG_ERROR("restoreSharedStashFrom: Failed to clone item at page {}, slot {}", p, s);
        }
      }
    }
  }
  target.setSharedStashMeta(source.getSharedStashMeta());
  return allCloned;
}

std::future<bool> SaveManager::saveCharacterAsync(entt::registry &registry,
                                                  int slotIndex) {
  if (!m_executor) {
    LOG_ERROR("SaveManager: No executor initialized.");
    std::promise<bool> p;
    p.set_value(false);
    return p.get_future();
  }

  // 0. 防并发重入守卫：若已有异步存档在执行，直接拒绝避免文件与状态写竞争
  if (m_isSaving.exchange(true, std::memory_order_acq_rel)) {
    LOG_WARN("SaveManager: Save operation is already in-flight, rejecting concurrent save request.");
    std::promise<bool> p;
    p.set_value(false);
    return p.get_future();
  }

  ItemStorageService *storage = GetItemStorageService(&registry);
  if (!storage) {
    LOG_ERROR("SaveManager: ItemStorageService missing, saveCharacterAsync rejected to prevent silent data loss.");
    m_isSaving.store(false, std::memory_order_release);
    std::promise<bool> p;
    p.set_value(false);
    return p.get_future();
  }
  // 装备 ECS 上由词缀/符文授予的状态技能回写单轨侧表，再制作异步存档快照。
  SyncEquippedStatusSkillIdsToStorage(registry, *storage);
  ItemStorageService storageSnapshot = *storage;

  // 1. 主线程快速构建非物品 Progression 数据与快照
  CharacterSaveData charData = createSnapshot(registry);
  nlohmann::json progJson = BuildProgressionJson(charData);
  std::string progressionPayload = progJson.dump();

  std::string savePath = getSavePath(slotIndex);
  std::string tempPath = getTempPath(slotIndex);

  return m_executor->async([storageSnapshot = std::move(storageSnapshot),
                            progressionPayload = std::move(progressionPayload),
                            savePath = std::move(savePath),
                            tempPath = std::move(tempPath),
                            &isSaving = m_isSaving]() {
    struct InFlightGuard {
      std::atomic<bool> &flag;
      ~InFlightGuard() { flag.store(false, std::memory_order_release); }
    } guard{isSaving};

    try {
      std::stringstream ss;
      // 角色档编码显式排除 SharedStash 容器段，角色与共享仓库持久化彻底解耦 (Blocker B1)
      uint32_t charDirtyMask = ContainerDirtyFlags::All & ~ContainerDirtyFlags::SharedStash;
      if (!ItemPersistenceCodec::encode(storageSnapshot, ss, nullptr,
                                        charDirtyMask, progressionPayload)) {
        LOG_ERROR("SaveManager: Failed to encode binary save for {}", savePath);
        return false;
      }

      std::string str = ss.str();
      std::vector<uint8_t> binaryData(str.begin(), str.end());

      if (!ItemPersistenceCodec::SaveFileAtomic(savePath, tempPath, binaryData, true)) {
        LOG_ERROR("SaveManager: Atomic save failed for {}", savePath);
        return false;
      }

      LOG_INFO("SaveManager: Successfully saved character binary to {}", savePath);
      return true;
    } catch (const std::exception &e) {
      LOG_ERROR("SaveManager: Exception during character save: {}", e.what());
      return false;
    }
  });
}

bool SaveManager::loadCharacter(entt::registry &registry, int slotIndex) {
  ItemStorageService *storage = GetItemStorageService(&registry);
  if (!storage) {
    LOG_ERROR("SaveManager: ItemStorageService missing, loadCharacter rejected");
    return false;
  }

  std::string binaryPath = getSavePath(slotIndex);
  std::string backupPath = getBackupPath(slotIndex);

  // 1. 优先读取主档 saves/slot_N.nmd
  if (fs::exists(binaryPath)) {
    try {
      std::ifstream file(binaryPath, std::ios::binary);
      std::string progressionPayload;
      ItemStorageService loadedStorage;
      if (file.is_open() && ItemPersistenceCodec::decode(file, loadedStorage, &progressionPayload)) {
        nlohmann::json progJson = nlohmann::json::parse(progressionPayload);
        CharacterSaveData charData = ParseProgressionJson(progJson);
        if (charData.header.version != CURRENT_CHARACTER_SAVE_VERSION) {
          LOG_ERROR("SaveManager: Save version {} does not match current version {}, rejecting save.",
                    charData.header.version, CURRENT_CHARACTER_SAVE_VERSION);
        } else if (!AreCapabilityRegistriesLoadedForSave(charData)) {
          LOG_ERROR("SaveManager: Capability registries not loaded, rejecting save.");
        } else {
          // 保护并保留当前活体中的共享仓库状态，防止角色档快照覆盖 global.nmd (Blocker B1)
          ItemStorageService preservedSharedStash;
          restoreSharedStashFrom(preservedSharedStash, *storage);

          *storage = std::move(loadedStorage);

          // 重新灌入共享仓库数据
          restoreSharedStashFrom(*storage, preservedSharedStash);

          restoreFromSnapshot(registry, charData);
          LOG_INFO("SaveManager: Successfully loaded character from binary {}", binaryPath);
          return true;
        }
      } else {
        LOG_WARN("SaveManager: Failed to decode binary save {}, attempting backup...", binaryPath);
      }
    } catch (const std::exception &e) {
      LOG_ERROR("SaveManager: Exception during loading character save {}: {}", binaryPath, e.what());
    }
  }

  // 1b. 若主档损坏或读取失败，尝试读取备份档 saves/slot_N.nmd.bak
  if (fs::exists(backupPath)) {
    try {
      std::ifstream file(backupPath, std::ios::binary);
      std::string progressionPayload;
      ItemStorageService loadedStorage;
      if (file.is_open() && ItemPersistenceCodec::decode(file, loadedStorage, &progressionPayload)) {
        nlohmann::json progJson = nlohmann::json::parse(progressionPayload);
        CharacterSaveData charData = ParseProgressionJson(progJson);
        if (charData.header.version != CURRENT_CHARACTER_SAVE_VERSION) {
          LOG_ERROR("SaveManager: Backup save version {} does not match current version {}, rejecting save.",
                    charData.header.version, CURRENT_CHARACTER_SAVE_VERSION);
        } else if (!AreCapabilityRegistriesLoadedForSave(charData)) {
          LOG_ERROR("SaveManager: Capability registries not loaded, rejecting backup save.");
        } else {
          ItemStorageService preservedSharedStash;
          restoreSharedStashFrom(preservedSharedStash, *storage);

          *storage = std::move(loadedStorage);

          restoreSharedStashFrom(*storage, preservedSharedStash);

          restoreFromSnapshot(registry, charData);
          LOG_INFO("SaveManager: Successfully recovered character from backup {}", backupPath);
          return true;
        }
      }
    } catch (const std::exception &e) {
      LOG_ERROR("SaveManager: Exception during loading backup save {}: {}", backupPath, e.what());
    }
  }

  // 2. 检测旧版 JSON 存档并提示，不再执行兼容导入
  std::string oldJsonPath = (slotIndex == -1) ? m_saveDirectory + "/quicksave.json" : m_saveDirectory + "/slot_" + std::to_string(slotIndex) + ".json";
  if (fs::exists(oldJsonPath)) {
    LOG_WARN("SaveManager: Detected old JSON save {}, JSON import is removed. Starting new game.", oldJsonPath);
  }

  LOG_WARN("SaveManager: Save file {} (and backups) does not exist or failed to load.", binaryPath);
  return false;
}

std::string SaveManager::getSavePath(int slotIndex) const {
  if (slotIndex == -1) {
    return m_saveDirectory + "/quicksave.nmd";
  }
  return m_saveDirectory + "/slot_" + std::to_string(slotIndex) + ".nmd";
}

std::string SaveManager::getTempPath(int slotIndex) const {
  if (slotIndex == -1) {
    return m_saveDirectory + "/temp/quicksave.tmp";
  }
  return m_saveDirectory + "/temp/slot_" + std::to_string(slotIndex) + ".tmp";
}

std::string SaveManager::getBackupPath(int slotIndex) const {
  return getSavePath(slotIndex) + ".bak";
}

std::string SaveManager::getGlobalSavePath() const {
  return m_saveDirectory + "/global.nmd";
}

std::string SaveManager::getGlobalBackupPath() const {
  return m_saveDirectory + "/global.nmd.bak";
}

std::string SaveManager::getGlobalTempPath() const {
  return m_saveDirectory + "/temp/global.tmp";
}

bool SaveManager::loadGlobal(entt::registry &registry) {
  std::string binaryPath = getGlobalSavePath();
  std::string backupPath = getGlobalBackupPath();

  ItemStorageService *storage = GetItemStorageService(&registry);

  bool primaryExists = fs::exists(binaryPath);
  bool backupExists = fs::exists(backupPath);

  // 1. 优先读取 global.nmd
  if (primaryExists) {
    try {
      std::ifstream file(binaryPath, std::ios::binary);
      ItemStorageService loadedStorage;
      if (file.is_open() && ItemPersistenceCodec::decode(file, loadedStorage)) {
        if (storage) {
          restoreSharedStashFrom(*storage, loadedStorage);
        }
        LOG_INFO("SaveManager: Global save loaded from binary {}", binaryPath);
        return true;
      }
      LOG_WARN("SaveManager: Failed to decode binary global save {}, attempting backup...", binaryPath);
    } catch (const std::exception &e) {
      LOG_WARN("SaveManager: Exception reading global save {}: {}, attempting backup...", binaryPath, e.what());
    }
  }

  // 1b. 备份档回退
  if (backupExists) {
    try {
      std::ifstream file(backupPath, std::ios::binary);
      ItemStorageService loadedStorage;
      if (file.is_open() && ItemPersistenceCodec::decode(file, loadedStorage)) {
        if (storage) {
          restoreSharedStashFrom(*storage, loadedStorage);
        }
        LOG_INFO("SaveManager: Global save recovered from backup {}", backupPath);
        return true;
      }
      LOG_ERROR("SaveManager: Failed to decode backup global save {}", backupPath);
    } catch (const std::exception &e) {
      LOG_ERROR("SaveManager: Exception reading backup global save {}: {}", backupPath, e.what());
    }
  }

  auto *ctx = GetSharedContext(registry);
  SharedStash *sharedStash = ctx ? ctx->sharedStash : nullptr;

  // 2. 检测旧版 global.json 并提示，不再执行兼容导入
  std::string oldGlobalJson = m_saveDirectory + "/global.json";
  if (fs::exists(oldGlobalJson)) {
    LOG_WARN("SaveManager: Detected old global.json, JSON import is removed.");
  }

  // 若存档文件存在但全部损坏，记录错误并返回 false（H3：不得静默假装成功）
  if (primaryExists || backupExists) {
    LOG_ERROR("SaveManager: Both global save and backup are corrupted or failed to load. Rejecting silent reset.");
    return false;
  }

  // 仅在首次游玩（文件不存在）时，正常初始化空仓库并返回 true
  if (storage) {
    storage->clearContainer(ContainerKind::SharedStash);
    storage->setUnlockedPages(ContainerKind::SharedStash, 1);
  }
  if (sharedStash) {
    sharedStash->initialize();
  }
  LOG_INFO("SaveManager: No existing global save found, initialized empty shared stash.");
  return true;
}

std::future<bool> SaveManager::saveGlobalAsync(entt::registry &registry) {
  if (!m_executor) {
    std::promise<bool> p;
    p.set_value(false);
    return p.get_future();
  }

  // 0. 防并发重入守卫 (L10)
  if (m_isSavingGlobal.exchange(true, std::memory_order_acq_rel)) {
    LOG_WARN("SaveManager: Global save operation is already in-flight, rejecting concurrent save request.");
    std::promise<bool> p;
    p.set_value(false);
    return p.get_future();
  }

  ItemStorageService *storage = GetItemStorageService(&registry);
  if (!storage) {
    LOG_ERROR("SaveManager: ItemStorageService missing, saveGlobalAsync rejected to prevent silent data loss.");
    m_isSavingGlobal.store(false, std::memory_order_release);
    std::promise<bool> p;
    p.set_value(false);
    return p.get_future();
  }

  // H4: 仅抽取 SharedStash 槽位物品到隔离干净快照，防止全池角色私有物品写入 global.nmd
  ItemStorageService snapshot;
  restoreSharedStashFrom(snapshot, *storage);

  std::string targetPath = getGlobalSavePath();
  std::string tempPath = getGlobalTempPath();

  return m_executor->async([snapshot = std::move(snapshot),
                            targetPath = std::move(targetPath),
                            tempPath = std::move(tempPath),
                            &isSavingGlobal = m_isSavingGlobal]() {
    struct InFlightGuard {
      std::atomic<bool> &flag;
      ~InFlightGuard() { flag.store(false, std::memory_order_release); }
    } guard{isSavingGlobal};

    try {
      std::stringstream ss;
      uint32_t mask = ContainerDirtyFlags::TemplateFingerprint |
                      ContainerDirtyFlags::ItemInstances |
                      ContainerDirtyFlags::ItemSideTables |
                      ContainerDirtyFlags::ItemSkillModifiers |
                      ContainerDirtyFlags::SharedStash;
      if (!ItemPersistenceCodec::encode(snapshot, ss, nullptr, mask, "")) {
        LOG_ERROR("SaveManager: Failed to encode global binary save");
        return false;
      }

      std::string str = ss.str();
      std::vector<uint8_t> binaryData(str.begin(), str.end());

      if (!ItemPersistenceCodec::SaveFileAtomic(targetPath, tempPath, binaryData, true)) {
        LOG_ERROR("SaveManager: Atomic save failed for global save");
        return false;
      }

      LOG_INFO("SaveManager: Global save success (binary).");
      return true;
    } catch (const std::exception &e) {
      LOG_ERROR("SaveManager: Global save failed: {}", e.what());
      return false;
    }
  });
}

} // namespace NoMoreDay
