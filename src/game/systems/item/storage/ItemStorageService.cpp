#include "game/systems/item/storage/ItemStorageService.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "core/logging/Logger.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <unordered_set>

namespace NoMoreDay {

namespace {
// 缺少 maxStack 模板的物品的回退堆叠上限；镜像旧版 MaterialRegistry JSON 默认值 ("max_stack")。
constexpr uint32_t kDefaultMaxStack = 9999;

bool IsHeirloomSealableKind(ItemKind kind) {
  switch (kind) {
  case ItemKind::Weapon:
  case ItemKind::Armor:
  case ItemKind::Shield:
  case ItemKind::Jewelry:
    return true;
  default:
    return false;
  }
}

void DestroyItemSubtree(ItemStore &store, ItemHandle handle,
                        std::unordered_set<uint32_t> &activePath,
                        size_t depth) {
  if (!handle || !store.isValid(handle)) {
    return;
  }
  if (depth > 32 || !activePath.insert(handle.index).second) {
    LOG_ERROR("[ItemStorage] DestroyItemSubtree: socket cycle/depth detected, refusing traversal at handle {}.",
              handle.index);
    return;
  }
  ItemInstance snapshot = *store.get(handle);
  for (size_t i = 0; i < snapshot.sockets.size(); ++i) {
    if (snapshot.sockets[i]) {
      DestroyItemSubtree(store, snapshot.sockets[i], activePath, depth + 1);
    }
  }
  activePath.erase(handle.index);
  store.destroy(handle);
}
} // namespace

ItemStorageService::ItemStorageService() {
  m_inventorySlots.assign(kInventoryCapacity, ItemHandle{0, 0});
  m_equipmentSlots.assign(kEquipmentCapacity, ItemHandle{0, 0});
  m_bagSlots.assign(kBagSlotsCapacity, ItemHandle{0, 0});

  m_personalStash.resize(kPersonalStashMaxPages);
  for (auto &page : m_personalStash) {
    page.assign(kStashPageCapacity, ItemHandle{0, 0});
  }
  m_personalStashMeta.resize(kPersonalStashMaxPages);
  for (size_t i = 0; i < kPersonalStashMaxPages; ++i) {
    m_personalStashMeta[i].name = "Stash " + std::to_string(i + 1);
  }

  m_sharedStash.resize(kSharedStashMaxPages);
  for (auto &page : m_sharedStash) {
    page.assign(kStashPageCapacity, ItemHandle{0, 0});
  }
  m_sharedStashMeta.resize(kSharedStashMaxPages);
  for (size_t i = 0; i < kSharedStashMaxPages; ++i) {
    m_sharedStashMeta[i].name = "Shared " + std::to_string(i + 1);
  }

  m_heirloomVault.assign(kHeirloomVaultCapacity, ItemHandle{0, 0});
  m_heirloomVaultMeta.assign(kHeirloomVaultCapacity, HeirloomTemplateMeta{});
}

uint64_t ItemStorageService::generateInstanceId() noexcept {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  const auto micros =
      std::chrono::duration_cast<std::chrono::microseconds>(now).count();
  return static_cast<uint64_t>(micros) + (m_nextInstanceId++);
}

uint64_t ItemStorageService::allocatePersistentInstanceId() {
  for (int attempt = 0; attempt < 256; ++attempt) {
    const uint64_t candidate = generateInstanceId();
    if (candidate == 0) {
      continue;
    }
    bool exists = false;
    m_store.visit([&exists, candidate](ItemHandle, const ItemInstance &inst) {
      if (inst.instanceId == candidate) {
        exists = true;
      }
    });
    if (!exists) {
      return candidate;
    }
  }
  // 极端冲突下继续推进单调计数，保证返回非零且不重复的 ID。
  return generateInstanceId();
}

ItemHandle *ItemStorageService::getSlotPointer(const SlotRef &slot) {
  switch (slot.kind) {
  case ContainerKind::Inventory:
    if (slot.index < m_inventorySlots.size()) {
      return &m_inventorySlots[slot.index];
    }
    return nullptr;
  case ContainerKind::Equipment: {
    // 约定: Equipment 通过 SlotRef::container (EquipmentSlot 值) 寻址；index 必须为 0。参见 SlotRef::isWellFormed()。
    assert(slot.isWellFormed() &&
           "Equipment slots are addressed via SlotRef::container; index must be 0");
    const size_t idx = static_cast<size_t>(slot.container);
    if (idx < m_equipmentSlots.size()) {
      return &m_equipmentSlots[idx];
    }
    return nullptr;
  }
  case ContainerKind::BagSlots: {
    // 约定: BagSlots 通过 SlotRef::container (背包索引) 寻址。
    assert(slot.isWellFormed() &&
           "BagSlots are addressed via SlotRef::container; index must be 0");
    const size_t idx = static_cast<size_t>(slot.container);
    if (idx < m_bagSlots.size()) {
      return &m_bagSlots[idx];
    }
    return nullptr;
  }
  case ContainerKind::PersonalStash:
    if (slot.page < m_personalStash.size() &&
        slot.index < m_personalStash[slot.page].size()) {
      return &m_personalStash[slot.page][slot.index];
    }
    return nullptr;
  case ContainerKind::SharedStash:
    if (slot.page < m_sharedStash.size() &&
        slot.index < m_sharedStash[slot.page].size()) {
      return &m_sharedStash[slot.page][slot.index];
    }
    return nullptr;
  case ContainerKind::HeirloomVault:
    if (slot.index < m_heirloomVault.size()) {
      return &m_heirloomVault[slot.index];
    }
    return nullptr;
  case ContainerKind::MaterialBank:
    return nullptr;
  }
  return nullptr;
}

const ItemHandle *ItemStorageService::getSlotPointer(const SlotRef &slot) const {
  switch (slot.kind) {
  case ContainerKind::Inventory:
    if (slot.index < m_inventorySlots.size()) {
      return &m_inventorySlots[slot.index];
    }
    return nullptr;
  case ContainerKind::Equipment: {
    // 约定: Equipment 通过 SlotRef::container (EquipmentSlot 值) 寻址；index 必须为 0。参见 SlotRef::isWellFormed()。
    assert(slot.isWellFormed() &&
           "Equipment slots are addressed via SlotRef::container; index must be 0");
    const size_t idx = static_cast<size_t>(slot.container);
    if (idx < m_equipmentSlots.size()) {
      return &m_equipmentSlots[idx];
    }
    return nullptr;
  }
  case ContainerKind::BagSlots: {
    // 约定: BagSlots 通过 SlotRef::container (背包索引) 寻址。
    assert(slot.isWellFormed() &&
           "BagSlots are addressed via SlotRef::container; index must be 0");
    const size_t idx = static_cast<size_t>(slot.container);
    if (idx < m_bagSlots.size()) {
      return &m_bagSlots[idx];
    }
    return nullptr;
  }
  case ContainerKind::PersonalStash:
    if (slot.page < m_personalStash.size() &&
        slot.index < m_personalStash[slot.page].size()) {
      return &m_personalStash[slot.page][slot.index];
    }
    return nullptr;
  case ContainerKind::SharedStash:
    if (slot.page < m_sharedStash.size() &&
        slot.index < m_sharedStash[slot.page].size()) {
      return &m_sharedStash[slot.page][slot.index];
    }
    return nullptr;
  case ContainerKind::HeirloomVault:
    if (slot.index < m_heirloomVault.size()) {
      return &m_heirloomVault[slot.index];
    }
    return nullptr;
  case ContainerKind::MaterialBank:
    return nullptr;
  }
  return nullptr;
}

bool ItemStorageService::canStoreItem(ContainerKind kind, uint8_t container,
                                      uint16_t page, ItemHandle handle) const {
  // 防御性契约: 调用者在询问是否能放入之前必须先解析出有效句柄；
  // 对无效句柄返回 "true" 会掩盖 bug。
  if (!handle || !m_store.isValid(handle)) {
    return false;
  }

  const ItemInstance *inst = m_store.get(handle);
  if (!inst) {
    return false;
  }

  const ItemTemplate *tpl = ItemTemplateRegistry::Instance().find(inst->baseId);

  // 激活传家宝副本只允许留在角色背包/装备栏，统一拒绝所有仓库/转移入口。
  if (const auto *side = m_store.getSideTable(handle);
      side != nullptr && side->heirloom_active_this_run != 0 &&
      kind != ContainerKind::Inventory && kind != ContainerKind::Equipment) {
    LOG_WARN("[ItemStorage] Active heirloom copy cannot enter container kind {}.",
             static_cast<int>(kind));
    return false;
  }

  switch (kind) {
  case ContainerKind::Inventory:
    return true;

  case ContainerKind::Equipment: {
    const size_t slotIdx = static_cast<size_t>(container);
    if (slotIdx >= kEquipmentCapacity) {
      return false;
    }
    if (!tpl) {
      return true;
    }
    const EquipmentSlot reqSlot = static_cast<EquipmentSlot>(slotIdx);
    if (reqSlot == EquipmentSlot::MainHand) {
      return tpl->slot == EquipmentSlot::MainHand ||
             tpl->slot == EquipmentSlot::None ||
             tpl->type == ItemType::Weapon;
    }
    if (reqSlot == EquipmentSlot::OffHand) {
      return tpl->slot == EquipmentSlot::OffHand ||
             tpl->type == ItemType::Shield ||
             tpl->type == ItemType::Weapon;
    }
    if (reqSlot == EquipmentSlot::Ring1 || reqSlot == EquipmentSlot::Ring2) {
      return tpl->slot == EquipmentSlot::Ring ||
             tpl->slot == EquipmentSlot::Ring1 ||
             tpl->slot == EquipmentSlot::Ring2 ||
             tpl->type == ItemType::Jewelry;
    }
    return tpl->slot == reqSlot || tpl->slot == EquipmentSlot::None;
  }

  case ContainerKind::BagSlots:
    if (tpl) {
      return tpl->type == ItemType::Bag;
    }
    return true;

  case ContainerKind::PersonalStash:
    return page < m_personalStashUnlockedPages;

  case ContainerKind::SharedStash: {
    // 激活传家宝副本禁止进入共享仓库，防跨角色多穿。
    if (const auto *side = m_store.getSideTable(handle);
        side && side->heirloom_active_this_run != 0) {
      return false;
    }
    return page < m_sharedStashUnlockedPages;
  }

  case ContainerKind::HeirloomVault:
    if (tpl && (tpl->type == ItemType::Quest ||
                tpl->type == ItemType::Material)) {
      return false;
    }
    return true;

  case ContainerKind::MaterialBank:
    if (tpl) {
      return tpl->type == ItemType::Material;
    }
    return true;
  }

  return true;
}

StorageError ItemStorageService::moveItem(const SlotRef &from,
                                          const SlotRef &to) {
  ItemHandle *pFrom = getSlotPointer(from);
  ItemHandle *pTo = getSlotPointer(to);
  if (!pFrom || !pTo) {
    return StorageError::InvalidSlot;
  }
  if (from == to) {
    return StorageError::Ok;
  }

  const ItemHandle hFrom = *pFrom;
  if (!m_store.isValid(hFrom)) {
    return StorageError::NotFound;
  }
  if (from.kind == ContainerKind::HeirloomVault ||
      to.kind == ContainerKind::HeirloomVault) {
    LOG_WARN("[ItemStorage] Direct move involving HeirloomVault rejected; use SealHeirloom.");
    return StorageError::TypeMismatch;
  }

  const ItemHandle hTo = *pTo;
  if (m_store.isValid(hTo)) {
    return StorageError::ContainerFull;
  }

  if (!canStoreItem(to.kind, to.container, to.page, hFrom)) {
    if (const auto *side = m_store.getSideTable(hFrom);
        to.kind == ContainerKind::SharedStash && side &&
        side->heirloom_active_this_run != 0) {
      LOG_WARN("[ItemStorage] Active heirloom copy rejected from shared stash.");
    }
    return StorageError::TypeMismatch;
  }

  *pTo = hFrom;
  *pFrom = ItemHandle{0, 0};

  m_store.mutate(hFrom, [](ItemInstance &) {});
  return StorageError::Ok;
}

StorageError ItemStorageService::swapItem(const SlotRef &a, const SlotRef &b) {
  ItemHandle *pA = getSlotPointer(a);
  ItemHandle *pB = getSlotPointer(b);
  if (!pA || !pB) {
    return StorageError::InvalidSlot;
  }
  if (a == b) {
    return StorageError::Ok;
  }

  const ItemHandle hA = *pA;
  const ItemHandle hB = *pB;
  if (a.kind == ContainerKind::HeirloomVault ||
      b.kind == ContainerKind::HeirloomVault) {
    LOG_WARN("[ItemStorage] Direct swap involving HeirloomVault rejected.");
    return StorageError::TypeMismatch;
  }

  if (m_store.isValid(hA) &&
      !canStoreItem(b.kind, b.container, b.page, hA)) {
    return StorageError::TypeMismatch;
  }
  if (m_store.isValid(hB) &&
      !canStoreItem(a.kind, a.container, a.page, hB)) {
    return StorageError::TypeMismatch;
  }

  *pA = hB;
  *pB = hA;

  if (m_store.isValid(hA)) {
    m_store.mutate(hA, [](ItemInstance &) {});
  }
  if (m_store.isValid(hB)) {
    m_store.mutate(hB, [](ItemInstance &) {});
  }
  return StorageError::Ok;
}

StorageError ItemStorageService::splitStack(const SlotRef &from,
                                            const SlotRef &to,
                                            uint32_t splitCount) {
  ItemHandle *pFrom = getSlotPointer(from);
  ItemHandle *pTo = getSlotPointer(to);
  if (!pFrom || !pTo || from == to || splitCount == 0) {
    return StorageError::InvalidSlot;
  }

  const ItemHandle hFrom = *pFrom;
  const ItemInstance *instFrom = m_store.get(hFrom);
  if (!instFrom) {
    return StorageError::NotFound;
  }

  // 锁定的堆叠无法拆分 (镜像 destroyItem)。
  if (instFrom->isLocked()) {
    return StorageError::Locked;
  }

  if (instFrom->quantity <= splitCount) {
    return StorageError::CapacityExceeded;
  }

  const ItemHandle hTo = *pTo;
  if (m_store.isValid(hTo)) {
    return StorageError::ContainerFull;
  }

  if (!canStoreItem(to.kind, to.container, to.page, hFrom)) {
    return StorageError::TypeMismatch;
  }

  ItemInstance proto = *instFrom;
  proto.instanceId = generateInstanceId();
  proto.quantity = splitCount;
  proto.sockets.fill(ItemHandle{0, 0});
  proto.socketCount = 0;

  const ItemHandle hNew = m_store.create(proto);
  if (const auto *side = m_store.getSideTable(hFrom)) {
    m_store.setSideTable(hNew, *side);
  }

  m_store.mutate(hFrom, [splitCount](ItemInstance &i) {
    i.quantity -= splitCount;
  });

  *pTo = hNew;
  return StorageError::Ok;
}

StorageError ItemStorageService::mergeStack(const SlotRef &from,
                                            const SlotRef &to) {
  ItemHandle *pFrom = getSlotPointer(from);
  ItemHandle *pTo = getSlotPointer(to);
  if (!pFrom || !pTo || from == to) {
    return StorageError::InvalidSlot;
  }

  const ItemHandle hFrom = *pFrom;
  const ItemHandle hTo = *pTo;
  const ItemInstance *instFrom = m_store.get(hFrom);
  const ItemInstance *instTo = m_store.get(hTo);
  if (!instFrom || !instTo) {
    return StorageError::NotFound;
  }

  // M2: 全字段与词缀/旁表差异比对，防止实例差异被静默丢弃
  if (instFrom->baseId != instTo->baseId ||
      instFrom->rarity != instTo->rarity ||
      instFrom->itemLevel != instTo->itemLevel ||
      instFrom->flags != instTo->flags ||
      instFrom->affixCount != instTo->affixCount ||
      instFrom->affixes != instTo->affixes ||
      instFrom->socketCount != instTo->socketCount ||
      instFrom->sockets != instTo->sockets ||
      instFrom->activeRunewordId != instTo->activeRunewordId) {
    return StorageError::TypeMismatch;
  }

  const auto *sideFrom = m_store.getSideTable(hFrom);
  const auto *sideTo = m_store.getSideTable(hTo);
  const bool sideFromEmpty = !sideFrom || sideFrom->empty();
  const bool sideToEmpty = !sideTo || sideTo->empty();
  if (!sideFromEmpty || !sideToEmpty) {
    if (sideFromEmpty != sideToEmpty) return StorageError::TypeMismatch;
    // 统一走 ItemSideTableData::operator!=，确保全部旁表字段
    // (含 modifier_record_ids) 参与比较，未来新增字段不会被遗漏。
    if (*sideFrom != *sideTo) {
      return StorageError::TypeMismatch;
    }
  }

  // 保持锁定物品规则与 destroyItem/splitStack 的对称性。
  if (instFrom->isLocked() || instTo->isLocked()) {
    return StorageError::Locked;
  }

  uint32_t maxStack = kDefaultMaxStack;
  if (const auto *tpl = ItemTemplateRegistry::Instance().find(instTo->baseId)) {
    if (tpl->maxStack > 0) {
      maxStack = tpl->maxStack;
    }
  }

  if (instTo->quantity >= maxStack) {
    return StorageError::CapacityExceeded;
  }

  const uint32_t space = maxStack - instTo->quantity;
  const uint32_t amount = std::min(instFrom->quantity, space);

  m_store.mutate(hTo, [amount](ItemInstance &i) { i.quantity += amount; });
  m_store.mutate(hFrom, [amount](ItemInstance &i) { i.quantity -= amount; });

  if (m_store.get(hFrom)->quantity == 0) {
    m_store.destroy(hFrom);
    *pFrom = ItemHandle{0, 0};
  }

  return StorageError::Ok;
}

StorageError ItemStorageService::transferItem(const SlotRef &from,
                                              const SlotRef &to) {
  ItemHandle *pFrom = getSlotPointer(from);
  ItemHandle *pTo = getSlotPointer(to);
  if (!pFrom || !pTo) {
    return StorageError::InvalidSlot;
  }

  const ItemHandle hFrom = *pFrom;
  if (!m_store.isValid(hFrom)) {
    return StorageError::NotFound;
  }
  if (from.kind == ContainerKind::HeirloomVault ||
      to.kind == ContainerKind::HeirloomVault) {
    LOG_WARN("[ItemStorage] Transfer involving HeirloomVault rejected; use SealHeirloom/RemoveHeirloom.");
    return StorageError::TypeMismatch;
  }

  const ItemHandle hTo = *pTo;
  if (!m_store.isValid(hTo)) {
    return moveItem(from, to);
  }

  const ItemInstance *instFrom = m_store.get(hFrom);
  const ItemInstance *instTo = m_store.get(hTo);
  if (instFrom && instTo && instFrom->baseId == instTo->baseId &&
      instFrom->rarity == instTo->rarity) {
    const StorageError err = mergeStack(from, to);
    if (err == StorageError::Ok) {
      return StorageError::Ok;
    }
  }

  return swapItem(from, to);
}

StorageError ItemStorageService::autoDeposit(const SlotRef &from,
                                             ContainerKind targetKind,
                                             uint8_t targetContainer) {
  // L1: 显式拒绝不支持槽位寻址的 targetKind
  if (targetKind != ContainerKind::Inventory &&
      targetKind != ContainerKind::PersonalStash &&
      targetKind != ContainerKind::SharedStash) {
    return StorageError::TypeMismatch;
  }

  ItemHandle *pFrom = getSlotPointer(from);
  if (!pFrom) {
    return StorageError::InvalidSlot;
  }
  const ItemHandle hFrom = *pFrom;
  const ItemInstance *inst = m_store.get(hFrom);
  if (!inst) {
    return StorageError::NotFound;
  }

  if (const auto *side = m_store.getSideTable(hFrom);
      targetKind != ContainerKind::Inventory && side &&
      side->heirloom_active_this_run != 0) {
    LOG_WARN("[ItemStorage] autoDeposit rejected: active heirloom copy cannot "
             "enter stash containers.");
    return StorageError::TypeMismatch;
  }

  // 1. 尝试堆叠合并
  const uint16_t pages = getUnlockedPages(targetKind);
  for (uint16_t p = 0; p < pages; ++p) {
    const size_t cap =
        (targetKind == ContainerKind::PersonalStash ||
         targetKind == ContainerKind::SharedStash)
            ? kStashPageCapacity
            : kInventoryCapacity;
    for (uint16_t i = 0; i < cap; ++i) {
      const SlotRef targetSlot{targetKind, targetContainer, p, i};
      const ItemHandle hTarget = getSlotHandle(targetSlot);
      if (hTarget) {
        const ItemInstance *instTarget = m_store.get(hTarget);
        if (instTarget && instTarget->baseId == inst->baseId &&
            instTarget->rarity == inst->rarity) {
          mergeStack(from, targetSlot);
          if (!m_store.isValid(*pFrom)) {
            return StorageError::Ok;
          }
        }
      }
    }
  }

  // 2. 寻找空槽位
  for (uint16_t p = 0; p < pages; ++p) {
    const size_t cap =
        (targetKind == ContainerKind::PersonalStash ||
         targetKind == ContainerKind::SharedStash)
            ? kStashPageCapacity
            : kInventoryCapacity;
    for (uint16_t i = 0; i < cap; ++i) {
      const SlotRef targetSlot{targetKind, targetContainer, p, i};
      const ItemHandle hTarget = getSlotHandle(targetSlot);
      if (!hTarget &&
          canStoreItem(targetKind, targetContainer, p, *pFrom)) {
        return moveItem(from, targetSlot);
      }
    }
  }

  return StorageError::ContainerFull;
}

void ItemStorageService::sortContainer(ContainerKind kind, uint8_t container,
                                       uint16_t page,
                                       SlotFilterPredicate filter) {
  if (kind == ContainerKind::HeirloomVault) {
    // 宝库槽位与模板元数据一一对应，不允许独立重排。
    return;
  }
  std::vector<ItemHandle> *slotArray = nullptr;
  if (kind == ContainerKind::Inventory) {
    slotArray = &m_inventorySlots;
  } else if (kind == ContainerKind::PersonalStash &&
             page < m_personalStash.size()) {
    slotArray = &m_personalStash[page];
  } else if (kind == ContainerKind::SharedStash &&
             page < m_sharedStash.size()) {
    slotArray = &m_sharedStash[page];
  }

  if (!slotArray || slotArray->empty()) {
    return;
  }

  std::vector<ItemHandle> validHandles;
  std::vector<size_t> participatingIndices;
  validHandles.reserve(slotArray->size());
  participatingIndices.reserve(slotArray->size());

  for (size_t i = 0; i < slotArray->size(); ++i) {
    ItemHandle h = (*slotArray)[i];
    SlotRef sRef{kind, container, page, static_cast<uint16_t>(i)};
    if (filter && !filter(sRef, h)) {
      continue;
    }
    participatingIndices.push_back(i);
    if (m_store.isValid(h)) {
      validHandles.push_back(h);
    }
  }

  std::sort(validHandles.begin(), validHandles.end(),
            [this](ItemHandle hA, ItemHandle hB) {
              const ItemInstance *a = m_store.get(hA);
              const ItemInstance *b = m_store.get(hB);
              if (!a && !b)
                return false;
              if (!a)
                return false;
              if (!b)
                return true;

              if (a->rarity != b->rarity) {
                return a->rarity > b->rarity;
              }

              const auto *tA =
                  ItemTemplateRegistry::Instance().find(a->baseId);
              const auto *tB =
                  ItemTemplateRegistry::Instance().find(b->baseId);
              const uint8_t typeA =
                  tA ? static_cast<uint8_t>(tA->type) : 0;
              const uint8_t typeB =
                  tB ? static_cast<uint8_t>(tB->type) : 0;
              if (typeA != typeB) {
                return typeA < typeB;
              }
              if (a->itemLevel != b->itemLevel) {
                return a->itemLevel > b->itemLevel;
              }
              if (a->baseId != b->baseId) {
                return a->baseId < b->baseId;
              }
              return a->quantity > b->quantity;
            });

  for (size_t k = 0; k < participatingIndices.size(); ++k) {
    size_t slotIdx = participatingIndices[k];
    if (k < validHandles.size()) {
      (*slotArray)[slotIdx] = validHandles[k];
    } else {
      (*slotArray)[slotIdx] = ItemHandle{0, 0};
    }
  }

  if (!validHandles.empty()) {
    m_store.mutate(validHandles[0], [](ItemInstance &) {});
  }
}

StorageError ItemStorageService::destroyItem(const SlotRef &slot,
                                             int quantity) {
  ItemHandle *pSlot = getSlotPointer(slot);
  if (!pSlot) {
    return StorageError::InvalidSlot;
  }
  if (slot.kind == ContainerKind::HeirloomVault) {
    LOG_WARN("[ItemStorage] destroyItem rejected on HeirloomVault; use RemoveHeirloom.");
    return StorageError::TypeMismatch;
  }
  const ItemHandle h = *pSlot;
  const ItemInstance *inst = m_store.get(h);
  if (!inst) {
    return StorageError::NotFound;
  }

  if (inst->isLocked()) {
    return StorageError::Locked;
  }

  if (quantity <= 0 ||
      quantity >= static_cast<int>(inst->quantity)) {
    m_store.destroy(h);
    *pSlot = ItemHandle{0, 0};
  } else {
    m_store.mutate(h, [quantity](ItemInstance &i) {
      i.quantity -= static_cast<uint32_t>(quantity);
    });
  }
  return StorageError::Ok;
}

ItemHandle ItemStorageService::getSlotHandle(const SlotRef &slot) const {
  const ItemHandle *p = getSlotPointer(slot);
  return p ? *p : ItemHandle{0, 0};
}

bool ItemStorageService::setSlotHandle(const SlotRef &slot, ItemHandle handle) {
  ItemHandle *p = getSlotPointer(slot);
  if (!p) {
    return false;
  }
  *p = handle;
  return true;
}

std::vector<ItemHandle>
ItemStorageService::getContainerSlots(ContainerKind kind, uint8_t container,
                                      uint16_t page) const {
  (void)container;
  switch (kind) {
  case ContainerKind::Inventory:
    return m_inventorySlots;
  case ContainerKind::Equipment:
    return m_equipmentSlots;
  case ContainerKind::BagSlots:
    return m_bagSlots;
  case ContainerKind::PersonalStash:
    if (page < m_personalStash.size()) {
      return m_personalStash[page];
    }
    break;
  case ContainerKind::SharedStash:
    if (page < m_sharedStash.size()) {
      return m_sharedStash[page];
    }
    break;
  case ContainerKind::HeirloomVault:
    return m_heirloomVault;
  case ContainerKind::MaterialBank:
    break;
  }
  return {};
}

int32_t ItemStorageService::addMaterial(uint32_t id, int32_t amount) {
  if (amount <= 0) {
    return getMaterialCount(id);
  }
  auto it = std::lower_bound(
      m_materialBank.begin(), m_materialBank.end(),
      std::make_pair(id, 0),
      [](const auto &a, const auto &b) { return a.first < b.first; });

  if (it != m_materialBank.end() && it->first == id) {
    it->second += amount;
    return it->second;
  }
  m_materialBank.insert(it, std::make_pair(id, amount));
  return amount;
}

bool ItemStorageService::removeMaterial(uint32_t id, int32_t amount) {
  if (amount <= 0) {
    return true;
  }
  auto it = std::lower_bound(
      m_materialBank.begin(), m_materialBank.end(),
      std::make_pair(id, 0),
      [](const auto &a, const auto &b) { return a.first < b.first; });

  if (it != m_materialBank.end() && it->first == id) {
    if (it->second >= amount) {
      it->second -= amount;
      if (it->second == 0) {
        m_materialBank.erase(it);
      }
      return true;
    }
  }
  return false;
}

int32_t ItemStorageService::getMaterialCount(uint32_t id) const {
  auto it = std::lower_bound(
      m_materialBank.begin(), m_materialBank.end(),
      std::make_pair(id, 0),
      [](const auto &a, const auto &b) { return a.first < b.first; });

  if (it != m_materialBank.end() && it->first == id) {
    return it->second;
  }
  return 0;
}

bool ItemStorageService::hasMaterial(uint32_t id, int32_t amount) const {
  return getMaterialCount(id) >= amount;
}

void ItemStorageService::setMaterials(
    std::vector<std::pair<uint32_t, int32_t>> materials) {
  m_materialBank = std::move(materials);
  std::sort(m_materialBank.begin(), m_materialBank.end(),
            [](const auto &a, const auto &b) { return a.first < b.first; });
}

uint16_t ItemStorageService::getUnlockedPages(ContainerKind kind) const noexcept {
  if (kind == ContainerKind::PersonalStash) {
    return m_personalStashUnlockedPages;
  }
  if (kind == ContainerKind::SharedStash) {
    return m_sharedStashUnlockedPages;
  }
  return 1;
}

bool ItemStorageService::unlockPage(ContainerKind kind) {
  if (kind == ContainerKind::PersonalStash) {
    if (m_personalStashUnlockedPages < kPersonalStashMaxPages) {
      m_personalStashUnlockedPages++;
      return true;
    }
  } else if (kind == ContainerKind::SharedStash) {
    if (m_sharedStashUnlockedPages < kSharedStashMaxPages) {
      m_sharedStashUnlockedPages++;
      return true;
    }
  }
  return false;
}

void ItemStorageService::setUnlockedPages(ContainerKind kind,
                                          uint16_t pages) noexcept {
  if (kind == ContainerKind::PersonalStash) {
    m_personalStashUnlockedPages =
        std::clamp<uint16_t>(pages, 1, kPersonalStashMaxPages);
  } else if (kind == ContainerKind::SharedStash) {
    m_sharedStashUnlockedPages =
        std::clamp<uint16_t>(pages, 1, kSharedStashMaxPages);
  }
}

void ItemStorageService::clearContainer(ContainerKind kind, uint8_t container,
                                        uint16_t page) {
  (void)container;
  // 清空前同步销毁本容器槽位持有的存储实例树，避免 New Game/读档恢复时
  // 仅清槽位而把旧物品与侧表泄漏在 ItemStore 中。
  auto destroySlots = [this](std::vector<ItemHandle> &slots) {
    std::unordered_set<uint32_t> activePath;
    for (ItemHandle &slot : slots) {
      const ItemHandle h = slot;
      slot = ItemHandle{0, 0};
      if (h && m_store.isValid(h)) {
        DestroyItemSubtree(m_store, h, activePath, 0);
      }
    }
  };
  switch (kind) {
  case ContainerKind::Inventory:
    destroySlots(m_inventorySlots);
    m_inventorySlots.assign(kInventoryCapacity, ItemHandle{0, 0});
    break;
  case ContainerKind::Equipment:
    destroySlots(m_equipmentSlots);
    m_equipmentSlots.assign(kEquipmentCapacity, ItemHandle{0, 0});
    break;
  case ContainerKind::BagSlots:
    destroySlots(m_bagSlots);
    m_bagSlots.assign(kBagSlotsCapacity, ItemHandle{0, 0});
    break;
  case ContainerKind::PersonalStash:
    if (page < m_personalStash.size()) {
      destroySlots(m_personalStash[page]);
      m_personalStash[page].assign(kStashPageCapacity, ItemHandle{0, 0});
    }
    break;
  case ContainerKind::SharedStash:
    if (page < m_sharedStash.size()) {
      destroySlots(m_sharedStash[page]);
      m_sharedStash[page].assign(kStashPageCapacity, ItemHandle{0, 0});
    }
    break;
  case ContainerKind::HeirloomVault:
    destroySlots(m_heirloomVault);
    m_heirloomVault.assign(kHeirloomVaultCapacity, ItemHandle{0, 0});
    m_heirloomVaultMeta.assign(kHeirloomVaultCapacity, HeirloomTemplateMeta{});
    break;
  case ContainerKind::MaterialBank:
    m_materialBank.clear();
    break;
  }
}

void ItemStorageService::clearAll() {
  m_inventorySlots.assign(kInventoryCapacity, ItemHandle{0, 0});
  m_equipmentSlots.assign(kEquipmentCapacity, ItemHandle{0, 0});
  m_bagSlots.assign(kBagSlotsCapacity, ItemHandle{0, 0});

  for (auto &page : m_personalStash) {
    page.assign(kStashPageCapacity, ItemHandle{0, 0});
  }
  for (auto &page : m_sharedStash) {
    page.assign(kStashPageCapacity, ItemHandle{0, 0});
  }
  m_heirloomVault.assign(kHeirloomVaultCapacity, ItemHandle{0, 0});
  m_heirloomVaultMeta.assign(kHeirloomVaultCapacity, HeirloomTemplateMeta{});
  m_materialBank.clear();
  m_store.clear();
}

StorageError ItemStorageService::SealHeirloom(const SlotRef &from,
                                              const HeirloomTemplateMeta &meta,
                                              uint16_t *outSlotIndex) {
  if (from.kind != ContainerKind::Inventory) {
    LOG_WARN("[ItemStorage] SealHeirloom rejected: source must be backpack inventory.");
    return StorageError::InvalidSlot;
  }
  ItemHandle *pFrom = getSlotPointer(from);
  if (!pFrom) {
    return StorageError::InvalidSlot;
  }
  const ItemHandle hFrom = *pFrom;
  const ItemInstance *inst = m_store.get(hFrom);
  if (!inst) {
    return StorageError::NotFound;
  }
  if (const auto *side = m_store.getSideTable(hFrom);
      side && side->heirloom_active_this_run != 0) {
    LOG_WARN("[ItemStorage] SealHeirloom rejected: active heirloom copy cannot be sealed again.");
    return StorageError::TypeMismatch;
  }
  if (inst->rarity < static_cast<uint8_t>(Rarity::Rare)) {
    LOG_WARN("[ItemStorage] SealHeirloom rejected: rarity below Rare.");
    return StorageError::TypeMismatch;
  }
  const ItemTemplate *tpl = ItemTemplateRegistry::Instance().find(inst->baseId);
  if (tpl == nullptr || !IsHeirloomSealableKind(tpl->kind)) {
    LOG_WARN("[ItemStorage] SealHeirloom rejected: item kind is not sealable equipment.");
    return StorageError::TypeMismatch;
  }
  if (meta.tier > 3 || meta.original_level_requirement == 0) {
    LOG_WARN("[ItemStorage] SealHeirloom rejected: invalid heirloom template metadata.");
    return StorageError::TypeMismatch;
  }
  if (m_heirloomVault.size() != kHeirloomVaultCapacity) {
    m_heirloomVault.assign(kHeirloomVaultCapacity, ItemHandle{0, 0});
    m_heirloomVaultMeta.assign(kHeirloomVaultCapacity, HeirloomTemplateMeta{});
  }
  if (m_heirloomVaultMeta.size() != kHeirloomVaultCapacity) {
    m_heirloomVaultMeta.resize(kHeirloomVaultCapacity);
  }
  uint16_t freeSlot = static_cast<uint16_t>(kHeirloomVaultCapacity);
  for (size_t i = 0; i < m_heirloomVault.size(); ++i) {
    if (!m_heirloomVault[i]) {
      freeSlot = static_cast<uint16_t>(i);
      break;
    }
  }
  if (freeSlot >= kHeirloomVaultCapacity) {
    return StorageError::ContainerFull;
  }
  m_heirloomVault[freeSlot] = hFrom;
  *pFrom = ItemHandle{0, 0};
  m_heirloomVaultMeta[freeSlot] = meta;
  ItemSideTableData sealedSide;
  if (const ItemSideTableData *oldSide = m_store.getSideTable(hFrom)) {
    sealedSide = *oldSide;
  }
  sealedSide.heirloom_active_this_run = 0;
  sealedSide.has_heirloom_template_snapshot = 0;
  sealedSide.heirloom_template_snapshot = HeirloomTemplateMeta{};
  m_store.setSideTable(hFrom, std::move(sealedSide));
  m_store.mutate(hFrom, [](ItemInstance &) {});
  if (outSlotIndex) {
    *outSlotIndex = freeSlot;
  }
  return StorageError::Ok;
}

StorageError ItemStorageService::RemoveHeirloom(uint16_t slotIndex) {
  if (slotIndex >= m_heirloomVault.size()) {
    return StorageError::InvalidSlot;
  }
  const ItemHandle h = m_heirloomVault[slotIndex];
  if (!h) {
    return StorageError::NotFound;
  }
  if (m_store.isValid(h)) {
    std::unordered_set<uint32_t> activePath;
    DestroyItemSubtree(m_store, h, activePath, 0);
  }
  m_heirloomVault[slotIndex] = ItemHandle{0, 0};
  if (slotIndex < m_heirloomVaultMeta.size()) {
    m_heirloomVaultMeta[slotIndex] = HeirloomTemplateMeta{};
  }
  return StorageError::Ok;
}

StorageError ItemStorageService::GrantHeirloomCopy(
    uint16_t slotIndex, uint16_t *outInventorySlot) {
  if (slotIndex >= m_heirloomVault.size()) {
    return StorageError::InvalidSlot;
  }
  const ItemHandle sourceHandle = m_heirloomVault[slotIndex];
  const ItemInstance *source = m_store.get(sourceHandle);
  if (!source) {
    return StorageError::NotFound;
  }
  if (const ItemSideTableData *sourceSide = m_store.getSideTable(sourceHandle);
      sourceSide != nullptr && sourceSide->heirloom_active_this_run != 0) {
    LOG_ERROR("[ItemStorage] GrantHeirloomCopy rejected: vault original is marked active.");
    return StorageError::TypeMismatch;
  }
  // 克隆过程中 m_store.create 可能导致底层存储扩容，提前缓存标量，避免 source 悬空。
  const uint32_t sourceBaseId = source->baseId;
  const uint32_t sourceItemLevel = source->itemLevel;
  const uint8_t sourceRarity = source->rarity;

  uint16_t freeSlot = static_cast<uint16_t>(m_inventorySlots.size());
  for (size_t i = 0; i < m_inventorySlots.size(); ++i) {
    if (!m_inventorySlots[i]) {
      freeSlot = static_cast<uint16_t>(i);
      break;
    }
  }
  if (freeSlot >= m_inventorySlots.size()) {
    return StorageError::ContainerFull;
  }

  std::unordered_set<uint32_t> activePath;
  std::vector<ItemHandle> created;
  std::function<ItemHandle(ItemHandle, size_t)> cloneSubtree =
      [&](ItemHandle srcHandle, size_t depth) -> ItemHandle {
    if (!srcHandle || !m_store.isValid(srcHandle)) {
      return ItemHandle{};
    }
    if (depth > 32 || !activePath.insert(srcHandle.index).second) {
      LOG_ERROR("[ItemStorage] GrantHeirloomCopy: socket cycle/depth detected at handle {}.",
                srcHandle.index);
      return ItemHandle{};
    }
    const ItemInstance *srcInst = m_store.get(srcHandle);
    if (srcInst == nullptr) {
      activePath.erase(srcHandle.index);
      return ItemHandle{};
    }
    // 先完整快照原件（含 sockets），后续 create 可能让 srcInst 失效。
    ItemInstance proto = *srcInst;
    ItemSideTableData sourceSide;
    const bool hasSourceSide = m_store.getSideTable(srcHandle) != nullptr;
    if (hasSourceSide) {
      sourceSide = *m_store.getSideTable(srcHandle);
    }
    const std::array<ItemHandle, 6> sourceSockets = proto.sockets;
    proto.instanceId = allocatePersistentInstanceId();
    proto.sockets.fill(ItemHandle{0, 0});
    proto.socketCount = 0;
    const ItemHandle newHandle = m_store.create(proto);
    if (!newHandle) {
      activePath.erase(srcHandle.index);
      return ItemHandle{};
    }
    created.push_back(newHandle);
    if (hasSourceSide) {
      m_store.setSideTable(newHandle, sourceSide);
    }
    for (size_t i = 0; i < sourceSockets.size(); ++i) {
      if (!sourceSockets[i]) {
        continue;
      }
      const ItemHandle child = cloneSubtree(sourceSockets[i], depth + 1);
      if (!child) {
        activePath.erase(srcHandle.index);
        return ItemHandle{};
      }
      proto.sockets[i] = child;
      proto.socketCount = static_cast<uint8_t>(
          (std::max)(static_cast<size_t>(proto.socketCount), i + 1));
    }
    m_store.mutate(newHandle, [&proto](ItemInstance &dst) { dst = proto; });
    activePath.erase(srcHandle.index);
    return newHandle;
  };

  const ItemHandle copy = cloneSubtree(sourceHandle, 0);
  if (!copy) {
    for (auto it = created.rbegin(); it != created.rend(); ++it) {
      m_store.destroy(*it);
    }
    return StorageError::Unknown;
  }

  ItemSideTableData copySide;
  if (const ItemSideTableData *side = m_store.getSideTable(copy)) {
    copySide = *side;
  }
  copySide.heirloom_active_this_run = 1;
  copySide.has_heirloom_template_snapshot = 1;
  HeirloomTemplateMeta templateMeta;
  if (slotIndex < m_heirloomVaultMeta.size()) {
    templateMeta = m_heirloomVaultMeta[slotIndex];
  }
  if (templateMeta.original_level_requirement == 0) {
    templateMeta.original_level_requirement =
        static_cast<uint8_t>(std::min<uint32_t>(sourceItemLevel, 255));
  }
  if (templateMeta.original_rarity == 0) {
    templateMeta.original_rarity = sourceRarity;
  }
  if (templateMeta.display_name.empty()) {
    if (const ItemTemplate *tpl =
            ItemTemplateRegistry::Instance().find(sourceBaseId)) {
      templateMeta.display_name = tpl->name;
    }
  }
  if (templateMeta.tier == 0) {
    if (sourceRarity >= static_cast<uint8_t>(Rarity::Mythic)) {
      templateMeta.tier = 3;
    } else if (sourceRarity >= static_cast<uint8_t>(Rarity::Legendary)) {
      templateMeta.tier = 2;
    } else {
      templateMeta.tier = 1;
    }
  }
  copySide.heirloom_template_snapshot = templateMeta;
  m_store.setSideTable(copy, std::move(copySide));

  m_inventorySlots[freeSlot] = copy;
  if (outInventorySlot) {
    *outInventorySlot = freeSlot;
  }
  return StorageError::Ok;
}

} // namespace NoMoreDay
