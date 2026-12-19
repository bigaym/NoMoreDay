#include "game/systems/item/SkillScrollItem.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"

namespace NoMoreDay {

bool IsSkillScrollItem(const ItemComponent &item) noexcept {
  return item.type == ItemType::Consumable &&
         item.granted_active_skill_id != INVALID_SKILL_ID;
}

const data::SkillScrollData *
ResolveSkillScrollData(const ItemComponent &item) noexcept {
  if (!IsSkillScrollItem(item)) {
    return nullptr;
  }
  return data::SkillScrollRegistry::Get().GetScrollBySkillId(
      item.granted_active_skill_id);
}

ItemComponent MakeSkillScrollItemComponent(const data::SkillScrollData &scroll) {
  ItemComponent item;
  item.id = scroll.id;
  item.baseId = scroll.id;
  item.name = scroll.name_key;
  item.description = scroll.desc_key;
  item.type = ItemType::Consumable;
  item.slot = EquipmentSlot::None;
  item.rarity = Rarity::Magic;
  item.quantity = 1;
  item.maxStack = 1;
  item.value = static_cast<float>(scroll.price);
  item.itemLevel = 1;
  item.textureId = scroll.icon_id;
  item.granted_active_skill_id = scroll.skill_id;
  return item;
}

void ApplySkillScrollToInstance(const data::SkillScrollData &scroll,
                                ItemInstance &instance,
                                ItemSideTableData &side_table) {
  instance.baseId = scroll.id;
  side_table.setGrantedActiveSkillId(scroll.skill_id);
}

} // namespace NoMoreDay