#include "game/application/persistence/SaveManager.hpp"

#include <nlohmann/json.hpp>
#include <taskflow/taskflow.hpp>

#include "core/logging/Logger.hpp"
#include "core/math/UUID.hpp"
#include "engine/resource/AssetRegistry.hpp"
#include "game/foundation/SharedContext.hpp"
#include "game/foundation/components/Combat.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/HeirloomComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/MaterialBankComponent.hpp"
#include "game/foundation/components/PersistentCooldownComponent.hpp"
#include "game/foundation/components/PlayerProfile.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StashComponent.hpp"
#include "game/foundation/serialization/BuffSerialization.hpp"
#include "game/foundation/serialization/CommonSerialization.hpp"
#include "game/foundation/serialization/ItemSerialization.hpp"
#include "game/foundation/serialization/MapSerialization.hpp"
#include "game/foundation/serialization/PlayerSerialization.hpp"
#include "game/foundation/serialization/ProgressionSerialization.hpp"
#include "game/foundation/serialization/SkillProfileSerialization.hpp"
#include "game/foundation/serialization/BladeMasterySerialization.hpp"
#include "game/foundation/serialization/StatsSerialization.hpp"
#include "game/foundation/serialization/WorldSerialization.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "game/foundation/data/StatusSkillIdsJson.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/HeirloomVault.hpp"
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
#include <array>
#include <cmath>
#include <condition_variable>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"

namespace fs = std::filesystem;

namespace NoMoreDay {

struct GlobalSaveState {
  std::mutex mutex;
  std::condition_variable cv;
  bool workerActive = false;
  uint64_t generation = 0;
  uint64_t completedGeneration = 0;
  ItemStorageService latestSnapshot;
  std::vector<std::shared_ptr<std::promise<bool>>> waiters;
};

namespace {

bool PlaceInventoryEntity(InventoryComponent &inventory, entt::entity item) {
  if (item == entt::null) {
    return false;
  }
  if (inventory.items.size() < static_cast<size_t>(inventory.capacity)) {
    inventory.items.resize(static_cast<size_t>(inventory.capacity), entt::null);
  }
  for (auto &slot : inventory.items) {
    if (slot == entt::null) {
      slot = item;
      return true;
    }
  }
  return false;
}

bool HasInventorySpace(const InventoryComponent &inventory) {
  for (const entt::entity slot : inventory.items) {
    if (slot == entt::null) {
      return true;
    }
  }
  return inventory.items.size() < static_cast<size_t>(inventory.capacity);
}

bool IsHandleBoundToAnySlot(const ItemStorageService &storage,
                            ItemHandle handle) {
  const auto contains = [handle](const std::vector<ItemHandle> &slots) {
    return std::find(slots.begin(), slots.end(), handle) != slots.end();
  };
  if (contains(storage.getInventorySlots()) ||
      contains(storage.getEquipmentSlots()) ||
      contains(storage.getBagSlots()) ||
      contains(storage.getHeirloomVaultSlots())) {
    return true;
  }
  for (const auto &page : storage.getPersonalStashPages()) {
    if (contains(page)) {
      return true;
    }
  }
  for (const auto &page : storage.getSharedStashPages()) {
    if (contains(page)) {
      return true;
    }
  }
  return false;
}

void DestroyStorageItemSubtree(ItemStore &store, ItemHandle handle,
                               std::unordered_set<uint32_t> &activePath,
                               size_t depth) {
  if (!handle || !store.isValid(handle)) {
    return;
  }
  if (depth > 32 || !activePath.insert(handle.index).second) {
    LOG_ERROR("SaveManager: Storage socket cycle/depth detected while releasing handle {}.",
              handle.index);
    return;
  }
  const ItemInstance snapshot = *store.get(handle);
  for (const ItemHandle child : snapshot.sockets) {
    if (child) {
      DestroyStorageItemSubtree(store, child, activePath, depth + 1);
    }
  }
  activePath.erase(handle.index);
  store.destroy(handle);
}

// 清除槽位；若旧句柄已无任何槽位引用，则递归销毁子树，避免孤儿物品继续落盘。
void ReleaseSlotStorageHandle(ItemStorageService &storage, const SlotRef &slot) {
  const ItemHandle oldHandle = storage.getSlotHandle(slot);
  if (!oldHandle) {
    return;
  }
  storage.setSlotHandle(slot, ItemHandle{});
  if (!storage.getStore().isValid(oldHandle) ||
      IsHandleBoundToAnySlot(storage, oldHandle)) {
    return;
  }
  std::unordered_set<uint32_t> activePath;
  DestroyStorageItemSubtree(storage.getStoreMutable(), oldHandle, activePath, 0);
}

bool WriteGlobalSnapshot(const ItemStorageService &snapshot,
                         const std::string &targetPath,
                         const std::string &tempPath) {
  try {
    std::stringstream ss;
    const uint32_t mask = ContainerDirtyFlags::TemplateFingerprint |
                          ContainerDirtyFlags::ItemInstances |
                          ContainerDirtyFlags::ItemSideTables |
                          ContainerDirtyFlags::ItemSkillModifiers |
                          ContainerDirtyFlags::SharedStash |
                          ContainerDirtyFlags::HeirloomVault;
    if (!ItemPersistenceCodec::encode(snapshot, ss, nullptr, mask, "")) {
      LOG_ERROR("SaveManager: Failed to encode global binary save");
      return false;
    }

    std::string str = ss.str();
    std::vector<uint8_t> binaryData(str.begin(), str.end());
    if (!ItemPersistenceCodec::SaveFileAtomic(targetPath, tempPath,
                                               binaryData, true)) {
      LOG_ERROR("SaveManager: Atomic save failed for global save");
      return false;
    }
    LOG_INFO("SaveManager: Global save success (binary).");
    return true;
  } catch (const std::exception &e) {
    LOG_ERROR("SaveManager: Global save failed: {}", e.what());
    return false;
  }
}
} // namespace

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
  item.persistentInstanceId = inst->instanceId;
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

  if (side != nullptr) {
    item.implicits = side->runtime_implicits;
    item.conversions = side->conversions;
    item.damage_modifiers = side->damage_modifiers;
    item.skill_modifiers = side->skill_modifiers;
    // 技能卷轴以 ItemComponent::granted_active_skill_id 标识自身，需从侧表恢复身份。
    if (item.type == ItemType::Consumable &&
        IsAuxActiveSkillId(side->granted_active_skill_id)) {
      item.granted_active_skill_id = side->granted_active_skill_id;
    }
  }

  if (side != nullptr && !side->runtime_affixes.empty()) {
    item.affixes = side->runtime_affixes;
    bool hasSideDataAffix = false;
    for (const Affix &a : item.affixes) {
      if (a.type == AffixType::Count) {
        hasSideDataAffix = true;
        break;
      }
    }
    if (!hasSideDataAffix &&
        (!side->modifier_record_ids.empty() ||
         !side->status_skill_ids.empty() ||
         side->hasGrantedActiveSkill())) {
      item.affixes.push_back(MakeSideDataAffix(side));
    }
  } else {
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
    runeItem.persistentInstanceId = runeInst->instanceId;
    runeItem.baseId = runeInst->baseId;
    runeItem.type = ItemType::Material;
    runeItem.slot = EquipmentSlot::None;
    runeItem.quantity = runeInst->quantity;
    runeItem.maxStack = 99;
    runeItem.itemLevel = runeInst->itemLevel;
    runeItem.rarity = static_cast<Rarity>(runeInst->rarity);
    if (runeSide != nullptr) {
      runeItem.implicits = runeSide->runtime_implicits;
      if (!runeSide->runtime_affixes.empty()) {
        runeItem.affixes = runeSide->runtime_affixes;
      }
      runeItem.conversions = runeSide->conversions;
      runeItem.damage_modifiers = runeSide->damage_modifiers;
      runeItem.skill_modifiers = runeSide->skill_modifiers;
    }
    registry.emplace<ItemComponent>(runeEntity, std::move(runeItem));
    auto &rune = registry.emplace<RuneComponent>(runeEntity);
    if (runeSide != nullptr && (!runeSide->modifier_record_ids.empty() ||
                                !runeSide->status_skill_ids.empty() ||
                                runeSide->hasGrantedActiveSkill())) {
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

  bool hasActiveHeirloom = false;
  HeirloomComponent restoredHeirloom{};
  if (side != nullptr && side->heirloom_active_this_run != 0) {
    hasActiveHeirloom = true;
    restoredHeirloom.is_active_this_run = true;
    if (side->has_heirloom_template_snapshot != 0 &&
        side->heirloom_template_snapshot.original_level_requirement > 0) {
      // v6：角色实例持久化了完整模板快照，不依赖宝库原件是否存在。
      restoredHeirloom.tier = side->heirloom_template_snapshot.tier;
      restoredHeirloom.original_level_requirement =
          std::max<uint8_t>(1, side->heirloom_template_snapshot.original_level_requirement);
      restoredHeirloom.original_rarity =
          side->heirloom_template_snapshot.original_rarity;
      restoredHeirloom.created_timestamp =
          side->heirloom_template_snapshot.created_timestamp;
      restoredHeirloom.display_name =
          side->heirloom_template_snapshot.display_name;
    } else {
      // 旧档无快照兼容：只按当前实例字段推导，禁止按 baseId/rarity/level
      // 去宝库表做有歧义的首匹配；下次保存即写入完整 v6 模板快照。
      switch (static_cast<Rarity>(inst->rarity)) {
      case Rarity::Mythic:
        restoredHeirloom.tier = 3;
        break;
      case Rarity::Legendary:
        restoredHeirloom.tier = 2;
        break;
      default:
        restoredHeirloom.tier = 1;
        break;
      }
      restoredHeirloom.original_level_requirement =
          static_cast<uint8_t>(std::min<uint32_t>(inst->itemLevel, 255));
      restoredHeirloom.created_timestamp = 0;
      restoredHeirloom.display_name =
          tmpl != nullptr ? tmpl->name : std::string();
      restoredHeirloom.original_rarity = inst->rarity;
    }
  }
  if (hasActiveHeirloom && !restoredHeirloom.display_name.empty()) {
    item.name = restoredHeirloom.display_name;
  }

  registry.emplace<ItemComponent>(itemEntity, std::move(item));
  if (hasActiveHeirloom) {
    registry.emplace<HeirloomComponent>(itemEntity, std::move(restoredHeirloom));
  }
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

entt::entity ConsumePendingHeirloomGrant(entt::registry &registry,
                                         SharedContext &context,
                                         InventoryComponent &inventory) {
  if (!context.pendingHeirloomGrant) {
    return entt::null;
  }
  const uint16_t selectedSlot = context.pendingHeirloomSlot;
  ItemStorageService *storage = context.itemStorage;
  if (storage == nullptr) {
    LOG_WARN("[Heirloom] Pending grant skipped: item storage missing.");
    return entt::null;
  }
  // 先确认角色 ECS 背包有空槽，避免把授予物品写进不存在的 40 槽之外。
  if (!HasInventorySpace(inventory)) {
    LOG_WARN("[Heirloom] Pending grant skipped: inventory has no free slot.");
    return entt::null;
  }
  uint16_t grantedInventorySlot = 0xFFFF;
  const StorageError result =
      storage->GrantHeirloomCopy(selectedSlot, &grantedInventorySlot);
  entt::entity grantedEntity = entt::null;
  if (result == StorageError::Ok && grantedInventorySlot != 0xFFFF) {
    const auto &inventorySlots = storage->getInventorySlots();
    if (grantedInventorySlot < inventorySlots.size()) {
      grantedEntity = ProjectStoredItemToEcs(
          registry, *storage, inventorySlots[grantedInventorySlot]);
      if (grantedEntity != entt::null) {
        registry.emplace_or_replace<IDComponent>(
            grantedEntity, Utils::UUID::generate());
        registry.emplace<PersistentTag>(grantedEntity);
        if (!PlaceInventoryEntity(inventory, grantedEntity)) {
          LOG_WARN("[Heirloom] Failed to place granted entity into inventory; "
                   "restoring pending grant and releasing storage slot {}.",
                   selectedSlot);
          if (registry.valid(grantedEntity)) {
            registry.destroy(grantedEntity);
          }
          ReleaseSlotStorageHandle(
              *storage,
              SlotRef{ContainerKind::Inventory, 0, 0, grantedInventorySlot});
          grantedEntity = entt::null;
        }
      } else {
        LOG_WARN("[Heirloom] Failed to project granted slot {} to ECS; "
                 "restoring pending grant.", selectedSlot);
        ReleaseSlotStorageHandle(
            *storage,
            SlotRef{ContainerKind::Inventory, 0, 0, grantedInventorySlot});
      }
    } else {
      LOG_WARN("[Heirloom] Grant slot {} is outside inventory capacity; "
               "restoring pending grant.", grantedInventorySlot);
      ReleaseSlotStorageHandle(
          *storage,
          SlotRef{ContainerKind::Inventory, 0, 0, grantedInventorySlot});
    }
  } else {
    LOG_WARN("[Heirloom] Failed to grant selected slot {} (error={}).",
             selectedSlot, static_cast<int>(result));
  }

  if (grantedEntity != entt::null) {
    context.pendingHeirloomGrant = false;
    context.pendingHeirloomSlot = 0;
  }
  if (context.heirloomVault != nullptr) {
    *context.heirloomVault = BuildHeirloomVaultView(*storage);
  }
  return grantedEntity;
}

entt::entity ProjectStoredItemToEcs(entt::registry &registry,
                                    const ItemStorageService &storage,
                                    ItemHandle handle) {
  return ProjectStoredEquipmentItem(registry, storage, handle,
                                    EquipmentSlot::None);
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
  if (storage) {
    // 单轨存储中的背包物品投影回 ECS，确保读档后背包物品可交互/装备。
    const auto &inventorySlots = storage->getInventorySlots();
    const size_t count =
        std::min(inv.items.size(), inventorySlots.size());
    for (size_t i = 0; i < count; ++i) {
      ItemHandle handle = inventorySlots[i];
      if (!handle || !storage->getStore().isValid(handle)) {
        continue;
      }
      entt::entity itemEntity =
          ProjectStoredItemToEcs(registry, *storage, handle);
      if (itemEntity != entt::null) {
        if (!registry.all_of<IDComponent>(itemEntity)) {
          registry.emplace<IDComponent>(itemEntity, Utils::UUID::generate());
        }
        if (!registry.all_of<PersistentTag>(itemEntity)) {
          registry.emplace<PersistentTag>(itemEntity);
        }
        inv.items[i] = itemEntity;
      }
    }
  }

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
      const HeirloomComponent *heirloom =
          registry.try_get<HeirloomComponent>(itemEntity);
      const uint8_t activeFlag =
          (heirloom != nullptr && heirloom->is_active_this_run) ? 1 : 0;
      const bool hasStatusOrGranted = !statusIds.empty() || !grantedIds.empty();
      const ItemSideTableData *existingSide = store.getSideTable(handle);
      const uint8_t existingActive =
          existingSide != nullptr ? existingSide->heirloom_active_this_run : 0;
      if (!hasStatusOrGranted && activeFlag == existingActive) {
        continue;
      }
      ItemSideTableData side;
      if (existingSide != nullptr) {
        side = *existingSide;
      }
      side.heirloom_active_this_run = activeFlag;
      bool changed = activeFlag != existingActive;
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

ItemHandle CloneItemDeepImpl(const ItemStore &srcStore, ItemHandle srcHandle,
                              ItemStore &dstStore, bool &outSuccess,
                              std::unordered_set<uint32_t> &activePath,
                              size_t depth) {
  if (!srcHandle || !srcStore.isValid(srcHandle)) {
    return ItemHandle{0, 0};
  }
  if (depth > 32 || !activePath.insert(srcHandle.index).second) {
    outSuccess = false;
    LOG_ERROR("CloneItemDeep: Socket cycle or depth limit detected at handle {}", srcHandle.index);
    return ItemHandle{0, 0};
  }
  struct PathGuard {
    std::unordered_set<uint32_t> &path;
    uint32_t key;
    ~PathGuard() { path.erase(key); }
  } guard{activePath, srcHandle.index};

  const ItemInstance *srcInst = srcStore.get(srcHandle);
  if (!srcInst) {
    outSuccess = false;
    LOG_ERROR("CloneItemDeep: Source handle is valid but instance is null");
    return ItemHandle{0, 0};
  }
  ItemInstance cloned = *srcInst;
  for (size_t i = 0; i < cloned.sockets.size(); ++i) {
    if (cloned.sockets[i]) {
      cloned.sockets[i] = CloneItemDeepImpl(srcStore, cloned.sockets[i], dstStore,
                                            outSuccess, activePath, depth + 1);
      if (!cloned.sockets[i] || !outSuccess) {
        LOG_ERROR("CloneItemDeep: Failed to clone nested socket item at index {}", i);
        outSuccess = false;
        return ItemHandle{0, 0};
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

ItemHandle CloneItemDeep(const ItemStore &srcStore, ItemHandle srcHandle,
                         ItemStore &dstStore, bool &outSuccess) {
  std::unordered_set<uint32_t> activePath;
  return CloneItemDeepImpl(srcStore, srcHandle, dstStore, outSuccess,
                           activePath, 0);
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

bool SaveManager::restoreHeirloomVaultFrom(ItemStorageService &target,
                                            const ItemStorageService &source) {
  target.clearContainer(ContainerKind::HeirloomVault);
  const auto &slots = source.getHeirloomVaultSlots();
  bool allCloned = true;
  for (size_t s = 0; s < slots.size(); ++s) {
    ItemHandle h = slots[s];
    if (!h) {
      continue;
    }
    bool cloneOk = true;
    ItemHandle newH = CloneItemDeep(source.getStore(), h, target.getStoreMutable(), cloneOk);
    if (newH && cloneOk) {
      target.setSlotHandle(
          SlotRef{ContainerKind::HeirloomVault, 0, 0, static_cast<uint16_t>(s)}, newH);
    } else {
      allCloned = false;
      LOG_ERROR("restoreHeirloomVaultFrom: Failed to clone item at slot {}", s);
    }
  }
  target.setHeirloomTemplateMeta(source.getHeirloomTemplateMeta());
  return allCloned;
}

namespace {
void RebuildVaultCache(entt::registry &registry, ItemStorageService &storage) {
  if (auto *ctx = GetSharedContext(registry); ctx && ctx->heirloomVault) {
    *ctx->heirloomVault = BuildHeirloomVaultView(storage);
  }
}

// 角色读档时先在副本上合并活体共享容器，全部成功后再提交，保证失败不改动当前状态。
bool ApplyLoadedCharacter(entt::registry &registry,
                          ItemStorageService &storage,
                          const ItemStorageService &loadedStorage,
                          const CharacterSaveData &charData) {
  ItemStorageService candidate = loadedStorage;
  if (!SaveManager::restoreSharedStashFrom(candidate, storage) ||
      !SaveManager::restoreHeirloomVaultFrom(candidate, storage)) {
    return false;
  }
  storage = std::move(candidate);
  // restoreFromSnapshot 通过 GetItemStorageService 读取当前 ItemStorageService。
  if (auto *ctx = GetSharedContext(registry); ctx && ctx->itemStorage == nullptr) {
    ctx->itemStorage = &storage;
  }
  // 这里只恢复角色侧 ECS 投影，共享容器与宝库已保留在 storage 中。
  // NOLINTNEXTLINE(readability-qualified-auto)
  return true;
}

ItemInstance BuildRuntimeItemInstance(const ItemComponent &item) {
  ItemInstance inst;
  inst.instanceId = item.persistentInstanceId != 0
                        ? item.persistentInstanceId
                        : static_cast<uint64_t>(item.id);
  inst.baseId = item.baseId;
  inst.quantity = static_cast<uint32_t>((std::max)(1, item.quantity));
  inst.itemLevel = item.itemLevel;
  inst.rarity = static_cast<uint8_t>(item.rarity);
  inst.forgingPotential = static_cast<int16_t>(item.forgingPotential);
  inst.legendaryPotential = item.legendaryPotential;
  inst.attack = item.attack;
  inst.defense = item.defense;
  inst.value = item.value;
  inst.activeRunewordId = item.activeRunewordId;
  inst.setLocked(item.isLocked);
  inst.setTwoHanded(item.isTwoHanded);
  for (const Affix &affix : item.affixes) {
    if (inst.affixCount >= inst.affixes.size()) {
      break;
    }
    if (affix.type == AffixType::Count) {
      continue;
    }
    CompactAffix &compact = inst.affixes[inst.affixCount++];
    compact.type = affix.type;
    compact.value = affix.value;
    compact.tier = affix.tier;
    compact.isPrefix = affix.isPrefix;
  }
  return inst;
}

uint64_t ResolveEcsPersistentInstanceId(ItemComponent &item,
                                        ItemStorageService &storage) {
  if (item.persistentInstanceId == 0) {
    item.persistentInstanceId = storage.allocatePersistentInstanceId();
  }
  return item.persistentInstanceId;
}

ItemHandle FindStorageHandleByInstanceId(const ItemStorageService &storage,
                                         uint64_t instanceId) {
  ItemHandle found{};
  if (instanceId == 0) {
    return found;
  }
  storage.getStore().visit([&](ItemHandle handle, const ItemInstance &inst) {
    if (!found && inst.instanceId == instanceId) {
      found = handle;
    }
  });
  return found;
}

ItemSideTableData BuildEcsSideTableSnapshot(
    entt::registry &registry, entt::entity itemEntity,
    const ItemComponent &item, const HeirloomComponent *heirloom) {
  ItemSideTableData side;
  side.conversions = item.conversions;
  side.damage_modifiers = item.damage_modifiers;
  side.skill_modifiers = item.skill_modifiers;
  side.runtime_implicits = item.implicits;
  side.runtime_affixes = item.affixes;

  for (const Affix &affix : item.affixes) {
    if (affix.type == AffixType::Count) {
      side.modifier_record_ids.insert(side.modifier_record_ids.end(),
                                      affix.modifier_record_ids.begin(),
                                      affix.modifier_record_ids.end());
    }
  }

  std::vector<uint32_t> statusIds;
  CollectStatusSkillIdsFromAffixes(item.implicits, statusIds);
  CollectStatusSkillIdsFromAffixes(item.affixes, statusIds);
  std::vector<uint32_t> grantedIds;
  CollectGrantedActiveSkillIdsFromAffixes(item.implicits, grantedIds);
  CollectGrantedActiveSkillIdsFromAffixes(item.affixes, grantedIds);
  // 符文自身效果存放在 RuneComponent 而非 ItemComponent.affixes，需随子实例侧表一并保存。
  if (const RuneComponent *ownRune = registry.try_get<RuneComponent>(itemEntity);
      ownRune != nullptr) {
    const std::array<const std::vector<Affix> *, 3> effectLists = {
        &ownRune->weaponEffects, &ownRune->armorEffects,
        &ownRune->jewelryEffects};
    for (const auto *effects : effectLists) {
      for (const Affix &affix : *effects) {
        side.modifier_record_ids.insert(side.modifier_record_ids.end(),
                                        affix.modifier_record_ids.begin(),
                                        affix.modifier_record_ids.end());
      }
      CollectStatusSkillIdsFromAffixes(*effects, statusIds);
      CollectGrantedActiveSkillIdsFromAffixes(*effects, grantedIds);
    }
    std::sort(side.modifier_record_ids.begin(), side.modifier_record_ids.end());
    side.modifier_record_ids.erase(
        std::unique(side.modifier_record_ids.begin(),
                    side.modifier_record_ids.end()),
        side.modifier_record_ids.end());
  }
  // 每个子符文各自持久化侧表；父装备侧表只保存父自身词缀与符文自身能力，避免重复聚合。
  side.status_skill_ids =
      NormalizeStatusSkillIds(std::move(statusIds), "SaveManager.EcsSync");
  if (IsAuxActiveSkillId(item.granted_active_skill_id)) {
    side.granted_active_skill_id = item.granted_active_skill_id;
  } else if (!grantedIds.empty()) {
    side.granted_active_skill_id = grantedIds.front();
  } else {
    side.granted_active_skill_id = INVALID_SKILL_ID;
  }

  if (heirloom != nullptr && heirloom->is_active_this_run) {
    side.heirloom_active_this_run = 1;
    side.has_heirloom_template_snapshot = 1;
    side.heirloom_template_snapshot.tier = heirloom->tier;
    side.heirloom_template_snapshot.original_level_requirement =
        std::max<uint8_t>(1, heirloom->original_level_requirement);
    side.heirloom_template_snapshot.original_rarity =
        heirloom->original_rarity;
    side.heirloom_template_snapshot.created_timestamp =
        heirloom->created_timestamp;
    side.heirloom_template_snapshot.display_name = heirloom->display_name;
  }
  return side;
}

void ClearSlotReferencesForHandle(ItemStorageService &storage,
                                  ItemHandle handle, const SlotRef &except) {
  if (!handle) {
    return;
  }
  const auto &inventorySlots = storage.getInventorySlots();
  for (size_t i = 0; i < inventorySlots.size(); ++i) {
    const SlotRef ref{ContainerKind::Inventory, 0, 0,
                      static_cast<uint16_t>(i)};
    if (ref == except) {
      continue;
    }
    if (inventorySlots[i] == handle) {
      storage.setSlotHandle(ref, ItemHandle{});
    }
  }
  const auto &equipmentSlots = storage.getEquipmentSlots();
  for (size_t i = 1; i < equipmentSlots.size(); ++i) {
    const SlotRef ref{ContainerKind::Equipment, static_cast<uint8_t>(i), 0, 0};
    if (ref == except) {
      continue;
    }
    if (equipmentSlots[i] == handle) {
      storage.setSlotHandle(ref, ItemHandle{});
    }
  }
}

bool SyncEcsItemTreeToStorageInternal(entt::registry &registry,
                                      ItemStorageService &storage,
                                      entt::entity itemEntity,
                                      ItemHandle &outHandle,
                                      std::unordered_set<uint32_t> &activePath,
                                      uint32_t depth) {
  outHandle = ItemHandle{};
  if (depth > 32 || !activePath.insert(static_cast<uint32_t>(itemEntity)).second) {
    LOG_ERROR("SaveManager: ECS socket cycle or depth limit detected at entity {}.",
              static_cast<uint32_t>(itemEntity));
    return false;
  }
  struct PathGuard {
    std::unordered_set<uint32_t> &path;
    uint32_t key;
    ~PathGuard() { path.erase(key); }
  } guard{activePath, static_cast<uint32_t>(itemEntity)};

  ItemComponent *item = registry.try_get<ItemComponent>(itemEntity);
  if (item == nullptr) {
    return false;
  }
  const uint64_t instanceId = ResolveEcsPersistentInstanceId(*item, storage);

  std::array<ItemHandle, 6> childHandles{};
  size_t childCount = 0;
  for (const entt::entity socketEntity : item->sockets) {
    if (socketEntity == entt::null) {
      continue;
    }
    if (!registry.valid(socketEntity) || childCount >= childHandles.size()) {
      LOG_ERROR("SaveManager: Invalid or overflowing ECS socket reference on entity {}.",
                static_cast<uint32_t>(itemEntity));
      return false;
    }
    ItemHandle childHandle{};
    if (!SyncEcsItemTreeToStorageInternal(registry, storage, socketEntity,
                                          childHandle, activePath, depth + 1) ||
        !childHandle) {
      return false;
    }
    childHandles[childCount++] = childHandle;
  }

  ItemInstance proto = BuildRuntimeItemInstance(*item);
  proto.instanceId = instanceId;
  proto.sockets.fill(ItemHandle{0, 0});
  for (size_t i = 0; i < childCount; ++i) {
    proto.sockets[i] = childHandles[i];
  }
  proto.socketCount = static_cast<uint8_t>(childCount);

  ItemHandle handle = FindStorageHandleByInstanceId(storage, instanceId);
  if (!handle) {
    handle = storage.getStoreMutable().create(proto);
    if (!handle) {
      LOG_ERROR("SaveManager: Item store full while syncing ECS item entity {}.",
                static_cast<uint32_t>(itemEntity));
      return false;
    }
  } else {
    storage.getStoreMutable().mutate(handle,
                                     [&proto](ItemInstance &dst) { dst = proto; });
  }
  const HeirloomComponent *heirloom =
      registry.try_get<HeirloomComponent>(itemEntity);
  storage.getStoreMutable().setSideTable(
      handle, BuildEcsSideTableSnapshot(registry, itemEntity, *item, heirloom));
  outHandle = handle;
  return true;
}

bool SyncRuntimeInventoryAndEquipmentToStorageImpl(
    entt::registry &registry, ItemStorageService &storage) {
  auto playerView = registry.view<InventoryComponent, PlayerTag>();
  if (playerView.begin() == playerView.end()) {
    return true;
  }
  const entt::entity player = *playerView.begin();
  InventoryComponent &inventory =
      playerView.get<InventoryComponent>(player);
  EquipmentComponent *equipment =
      registry.try_get<EquipmentComponent>(player);

  std::unordered_set<uint32_t> activePath;
  // 背包槽位完全以 ECS 投影为准；空槽位必须显式清掉旧 storage handle。
  const size_t inventoryCapacity = storage.getInventorySlots().size();
  for (size_t i = inventoryCapacity; i < inventory.items.size(); ++i) {
    const entt::entity extra = inventory.items[i];
    if (extra != entt::null && registry.valid(extra) &&
        registry.try_get<ItemComponent>(extra) != nullptr) {
      LOG_ERROR("SaveManager: ECS inventory item at slot {} exceeds storage "
                "capacity {}.",
                i, inventoryCapacity);
      return false;
    }
  }
  for (size_t i = 0; i < inventoryCapacity; ++i) {
    const SlotRef invRef{ContainerKind::Inventory, 0, 0,
                         static_cast<uint16_t>(i)};
    const entt::entity itemEntity =
        i < inventory.items.size() ? inventory.items[i] : entt::null;
    if (itemEntity == entt::null || !registry.valid(itemEntity) ||
        registry.try_get<ItemComponent>(itemEntity) == nullptr) {
      if (storage.getSlotHandle(invRef)) {
        ReleaseSlotStorageHandle(storage, invRef);
      }
      continue;
    }
    ItemHandle handle{};
    if (!SyncEcsItemTreeToStorageInternal(registry, storage, itemEntity, handle,
                                          activePath, 0)) {
      return false;
    }
    const ItemHandle oldHandle = storage.getSlotHandle(invRef);
    if (oldHandle && oldHandle != handle) {
      ReleaseSlotStorageHandle(storage, invRef);
    }
    ClearSlotReferencesForHandle(storage, handle, invRef);
    if (!storage.setSlotHandle(invRef, handle)) {
      LOG_ERROR("SaveManager: Failed to set inventory slot {} handle.", i);
      return false;
    }
  }

  if (equipment == nullptr) {
    return true;
  }
  for (size_t slot = 1;
       slot < equipment->slots.size() &&
       slot < static_cast<size_t>(EquipmentSlot::Ring);
       ++slot) {
    const SlotRef eqRef{ContainerKind::Equipment,
                        static_cast<uint8_t>(slot), 0, 0};
    const entt::entity itemEntity = equipment->slots[slot];
    if (itemEntity == entt::null || !registry.valid(itemEntity) ||
        registry.try_get<ItemComponent>(itemEntity) == nullptr) {
      if (storage.getSlotHandle(eqRef)) {
        ReleaseSlotStorageHandle(storage, eqRef);
      }
      continue;
    }
    ItemHandle handle{};
    if (!SyncEcsItemTreeToStorageInternal(registry, storage, itemEntity, handle,
                                          activePath, 0)) {
      return false;
    }
    const ItemHandle oldHandle = storage.getSlotHandle(eqRef);
    if (oldHandle && oldHandle != handle) {
      ReleaseSlotStorageHandle(storage, eqRef);
    }
    ClearSlotReferencesForHandle(storage, handle, eqRef);
    if (!storage.setSlotHandle(eqRef, handle)) {
      LOG_ERROR("SaveManager: Failed to set equipment slot {} handle.", slot);
      return false;
    }
  }
  return true;
}
} // namespace

bool SyncEcsItemToStorage(entt::registry &registry,
                          ItemStorageService &storage,
                          entt::entity itemEntity,
                          ItemHandle &outHandle) {
  outHandle = ItemHandle{};
  if (itemEntity == entt::null || !registry.valid(itemEntity) ||
      registry.try_get<ItemComponent>(itemEntity) == nullptr) {
    return false;
  }
  std::unordered_set<uint32_t> activePath;
  return SyncEcsItemTreeToStorageInternal(registry, storage, itemEntity,
                                          outHandle, activePath, 0);
}

bool SyncRuntimeInventoryAndEquipmentToStorage(entt::registry &registry,
                                               ItemStorageService &storage) {
  if (!SyncRuntimeInventoryAndEquipmentToStorageImpl(registry, storage)) {
    return false;
  }
  SyncEquippedStatusSkillIdsToStorage(registry, storage);
  return true;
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
  if (!SyncRuntimeInventoryAndEquipmentToStorage(registry, *storage)) {
    LOG_ERROR("SaveManager: ECS 运行时物品与存储轨同步失败，中止存档以保护旧档。");
    m_isSaving.store(false, std::memory_order_release);
    std::promise<bool> p;
    p.set_value(false);
    return p.get_future();
  }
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
      // 角色档显式排除 SharedStash 与 HeirloomVault 容器段，宝库权威只属于全局档 (D-1)
      uint32_t charDirtyMask = ContainerDirtyFlags::All &
                               ~(ContainerDirtyFlags::SharedStash |
                                 ContainerDirtyFlags::HeirloomVault);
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
          if (!ApplyLoadedCharacter(registry, *storage, loadedStorage, charData)) {
            LOG_ERROR("SaveManager: Failed to preserve global containers while loading {}; rejecting.", binaryPath);
            return false;
          }
          restoreFromSnapshot(registry, charData);
          RebuildVaultCache(registry, *storage);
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
          if (!ApplyLoadedCharacter(registry, *storage, loadedStorage, charData)) {
            LOG_ERROR("SaveManager: Failed to preserve global containers while loading backup {}; rejecting.", backupPath);
            return false;
          }
          restoreFromSnapshot(registry, charData);
          RebuildVaultCache(registry, *storage);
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
  m_globalLoadFailed = false;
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
          ItemStorageService candidate = *storage;
          if (!restoreSharedStashFrom(candidate, loadedStorage) ||
              !restoreHeirloomVaultFrom(candidate, loadedStorage)) {
            LOG_ERROR("SaveManager: Failed to restore global containers from {}; rejecting.", binaryPath);
            m_globalLoadFailed = true;
            return false;
          }
          *storage = std::move(candidate);
          RebuildVaultCache(registry, *storage);
        }
        LOG_INFO("SaveManager: Global save loaded from binary {}", binaryPath);
        m_globalLoadFailed = false;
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
          ItemStorageService candidate = *storage;
          if (!restoreSharedStashFrom(candidate, loadedStorage) ||
              !restoreHeirloomVaultFrom(candidate, loadedStorage)) {
            LOG_ERROR("SaveManager: Failed to restore global containers from backup {}; rejecting.", backupPath);
            m_globalLoadFailed = true;
            return false;
          }
          *storage = std::move(candidate);
          RebuildVaultCache(registry, *storage);
        }
        LOG_INFO("SaveManager: Global save recovered from backup {}", backupPath);
        m_globalLoadFailed = false;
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
    m_globalLoadFailed = true;
    return false;
  }

  // 仅在首次游玩（文件不存在）时，正常初始化空仓库并返回 true
  if (storage) {
    storage->clearContainer(ContainerKind::SharedStash);
    storage->setUnlockedPages(ContainerKind::SharedStash, 1);
    storage->clearContainer(ContainerKind::HeirloomVault);
    RebuildVaultCache(registry, *storage);
  }
  if (sharedStash) {
    sharedStash->initialize();
  }
  LOG_INFO("SaveManager: No existing global save found, initialized empty shared stash.");
  return true;
}

std::future<bool> SaveManager::saveGlobalAsync(entt::registry &registry) {
  auto makeFailedFuture = []() {
    std::promise<bool> p;
    p.set_value(false);
    return p.get_future();
  };
  if (m_globalLoadFailed) {
    LOG_ERROR("SaveManager: Global save is in load-failure protection mode; refusing to overwrite original files.");
    std::promise<bool> p;
    p.set_value(false);
    return p.get_future();
  }
  if (!m_executor) {
    return makeFailedFuture();
  }

  ItemStorageService *storage = GetItemStorageService(&registry);
  if (!storage) {
    LOG_ERROR("SaveManager: ItemStorageService missing, saveGlobalAsync rejected to prevent silent data loss.");
    return makeFailedFuture();
  }

  // H4/D-1: 抽取 SharedStash 与 HeirloomVault 的槽位/元数据/引用物品到隔离干净快照，
  // 防止全池角色私有物品写入 global.nmd，同时保证宝库随全局档一起持久化。
  ItemStorageService snapshot;
  if (!restoreSharedStashFrom(snapshot, *storage) ||
      !restoreHeirloomVaultFrom(snapshot, *storage)) {
    LOG_ERROR("SaveManager: Failed to build global save snapshot; rejecting save.");
    return makeFailedFuture();
  }

  if (!m_globalSaveState) {
    m_globalSaveState = std::make_shared<GlobalSaveState>();
  }
  auto state = m_globalSaveState;
  auto promise = std::make_shared<std::promise<bool>>();
  std::future<bool> future = promise->get_future();

  bool startWorker = false;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    state->latestSnapshot = std::move(snapshot);
    ++state->generation;
    state->waiters.push_back(promise);
    startWorker = !state->workerActive;
    if (startWorker) {
      state->workerActive = true;
    }
  }
  if (!startWorker) {
    // 已有保存任务在途：最新快照已排队，等待当前 worker 连续写完后统一返回成功，
    // 不再丢弃并发请求。
    return future;
  }

  std::string targetPath = getGlobalSavePath();
  std::string tempPath = getGlobalTempPath();
  m_executor->async([state = std::move(state), targetPath = std::move(targetPath),
                     tempPath = std::move(tempPath)]() {
    for (;;) {
      ItemStorageService pending;
      uint64_t savedGen = 0;
      {
        std::unique_lock<std::mutex> lock(state->mutex);
        if (state->generation == state->completedGeneration) {
          state->workerActive = false;
          auto waiters = std::move(state->waiters);
          state->waiters.clear();
          lock.unlock();
          for (auto &p : waiters) {
            p->set_value(true);
          }
          state->cv.notify_all();
          return;
        }
        pending = state->latestSnapshot;
        savedGen = state->generation;
      }

      bool ok = WriteGlobalSnapshot(pending, targetPath, tempPath);

      {
        std::unique_lock<std::mutex> lock(state->mutex);
        state->completedGeneration = savedGen;
        if (state->generation == state->completedGeneration) {
          state->workerActive = false;
          auto waiters = std::move(state->waiters);
          state->waiters.clear();
          lock.unlock();
          for (auto &p : waiters) {
            p->set_value(ok);
          }
          state->cv.notify_all();
          return;
        }
      }
    }
  });
  return future;
}

bool SaveManager::flushGlobalSaveSync(entt::registry &registry) {
  if (m_globalLoadFailed) {
    LOG_ERROR("SaveManager: Global save is in load-failure protection mode; refusing final flush.");
    return false;
  }
  ItemStorageService *storage = GetItemStorageService(&registry);
  if (!storage) {
    LOG_ERROR("SaveManager: ItemStorageService missing, flushGlobalSaveSync rejected.");
    return false;
  }
  if (m_globalSaveState) {
    std::unique_lock<std::mutex> lock(m_globalSaveState->mutex);
    m_globalSaveState->cv.wait(lock, [&] {
      return !m_globalSaveState->workerActive;
    });
  }
  ItemStorageService snapshot;
  if (!restoreSharedStashFrom(snapshot, *storage) ||
      !restoreHeirloomVaultFrom(snapshot, *storage)) {
    LOG_ERROR("SaveManager: Failed to build final global save snapshot.");
    return false;
  }
  return WriteGlobalSnapshot(snapshot, getGlobalSavePath(),
                             getGlobalTempPath());
}

} // namespace NoMoreDay
