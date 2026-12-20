#include "game/systems/item/HeirloomVault.hpp"

#include "game/systems/item/storage/ItemStorageService.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"

namespace NoMoreDay {

namespace {

uint8_t DeriveTier(Rarity rarity) {
  switch (rarity) {
  case Rarity::Mythic:
    return 3;
  case Rarity::Legendary:
    return 2;
  default:
    return 1;
  }
}

ItemComponent ProjectVaultItem(const ItemInstance &inst,
                               const ItemTemplate *tmpl) {
  ItemComponent item;
  item.id = static_cast<uint32_t>(inst.instanceId);
  item.baseId = inst.baseId;
  item.name = tmpl != nullptr ? tmpl->name : std::string();
  item.description = tmpl != nullptr ? tmpl->description : std::string();
  item.type = tmpl != nullptr ? tmpl->type : ItemType::Material;
  item.slot = tmpl != nullptr ? tmpl->slot : EquipmentSlot::None;
  item.rarity = static_cast<Rarity>(inst.rarity);
  item.itemLevel = inst.itemLevel;
  item.quantity = inst.quantity;
  item.maxStack = tmpl != nullptr ? tmpl->maxStack : 1;
  item.attack = inst.attack;
  item.defense = inst.defense;
  item.value = inst.value;
  item.forgingPotential = inst.forgingPotential;
  item.legendaryPotential = inst.legendaryPotential;
  item.isTwoHanded = inst.isTwoHanded();
  item.isLocked = inst.isLocked();
  item.activeRunewordId = inst.activeRunewordId;
  item.bagCapacity = tmpl != nullptr ? tmpl->bagCapacity : 0;
  item.weaponSubtype =
      tmpl != nullptr ? tmpl->weaponSubtype : WeaponSubtype::None;
  item.catalystKind =
      tmpl != nullptr ? tmpl->catalystKind : CatalystKind::None;
  item.textureId = tmpl != nullptr ? tmpl->textureId : 0;
  return item;
}

} // namespace

HeirloomVault BuildHeirloomVaultView(const ItemStorageService &storage) {
  HeirloomVault view;
  const auto &slots = storage.getHeirloomVaultSlots();
  const auto &metas = storage.getHeirloomTemplateMeta();
  const ItemStore &store = storage.getStore();
  std::vector<HeirloomData> heirlooms;
  heirlooms.reserve(storage.kHeirloomVaultCapacity);

  for (size_t i = 0; i < slots.size() && i < storage.kHeirloomVaultCapacity; ++i) {
    const ItemHandle handle = slots[i];
    if (!handle || !store.isValid(handle)) {
      continue;
    }
    const ItemInstance *inst = store.get(handle);
    if (inst == nullptr) {
      continue;
    }
    const ItemTemplate *tmpl = ItemTemplateRegistry::Get().find(inst->baseId);
    HeirloomData data;
    data.slot_index = static_cast<uint16_t>(i);
    data.item = ProjectVaultItem(*inst, tmpl);
    if (i < metas.size()) {
      const HeirloomTemplateMeta &meta = metas[i];
      data.heirloom.tier = meta.tier;
      data.heirloom.original_level_requirement =
          meta.original_level_requirement;
      data.heirloom.created_timestamp = meta.created_timestamp;
      data.heirloom.display_name =
          meta.display_name.empty() ? data.item.name : meta.display_name;
      data.heirloom.original_rarity = meta.original_rarity;
    } else {
      data.heirloom.tier = DeriveTier(data.item.rarity);
      data.heirloom.original_level_requirement =
          static_cast<uint8_t>(std::min<uint32_t>(inst->itemLevel, 255));
      data.heirloom.created_timestamp = 0;
      data.heirloom.display_name = data.item.name;
      data.heirloom.original_rarity = static_cast<uint8_t>(data.item.rarity);
    }
    if (const ItemSideTableData *side = store.getSideTable(handle)) {
      data.heirloom.is_active_this_run = side->heirloom_active_this_run != 0;
    }
    data.effective_power_at_level_1 =
        HeirloomScaling::calculateEffectivePowerPercent(
            1, data.heirloom.original_level_requirement);
    data.effective_power_at_level_50 =
        HeirloomScaling::calculateEffectivePowerPercent(
            50, data.heirloom.original_level_requirement);
    heirlooms.push_back(std::move(data));
  }
  view.replaceAll(std::move(heirlooms));
  return view;
}

} // namespace NoMoreDay
