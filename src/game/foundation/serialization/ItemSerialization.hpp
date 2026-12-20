#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include <nlohmann/json.hpp>

#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/HeirloomComponent.hpp"
#include "game/foundation/components/MaterialBankComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/serialization/StatsSerialization.hpp"
#include "game/foundation/serialization/DamageModifierSerialization.hpp"
#include "game/foundation/data/StatusSkillIdsJson.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"

namespace NoMoreDay {

inline void to_json(nlohmann::json &j, const ItemSkillModifier &m) {
  j = nlohmann::json{
      {"target_skill_id", m.target_skill_id},
      {"flat_cooldown_delta", m.flat_cooldown_delta},
      {"mana_cost_delta", m.mana_cost_delta},
      {"extra_projectiles", m.extra_projectiles},
      {"area_radius_mult", m.area_radius_mult},
      {"convert_from", static_cast<uint64_t>(m.convert_from)},
      {"convert_to", static_cast<uint64_t>(m.convert_to)},
      {"conversion_ratio", m.conversion_ratio},
      {"inject_ailment_id", m.inject_ailment_id},
      {"inject_ailment_chance", m.inject_ailment_chance}};
}
inline void from_json(const nlohmann::json &j, ItemSkillModifier &m) {
  if (j.contains("target_skill_id")) j.at("target_skill_id").get_to(m.target_skill_id);
  if (j.contains("flat_cooldown_delta")) j.at("flat_cooldown_delta").get_to(m.flat_cooldown_delta);
  if (j.contains("mana_cost_delta")) j.at("mana_cost_delta").get_to(m.mana_cost_delta);
  if (j.contains("extra_projectiles")) j.at("extra_projectiles").get_to(m.extra_projectiles);
  if (j.contains("area_radius_mult")) j.at("area_radius_mult").get_to(m.area_radius_mult);
  if (j.contains("convert_from")) m.convert_from = static_cast<Tag>(j.at("convert_from").get<uint64_t>());
  if (j.contains("convert_to")) m.convert_to = static_cast<Tag>(j.at("convert_to").get<uint64_t>());
  if (j.contains("conversion_ratio")) j.at("conversion_ratio").get_to(m.conversion_ratio);
  if (j.contains("inject_ailment_id")) j.at("inject_ailment_id").get_to(m.inject_ailment_id);
  if (j.contains("inject_ailment_chance")) j.at("inject_ailment_chance").get_to(m.inject_ailment_chance);
}
inline void to_json(nlohmann::json &j, const AffixType &e) {
  j = static_cast<uint16_t>(e);
}
inline void from_json(const nlohmann::json &j, AffixType &e) {
  e = static_cast<AffixType>(j.get<uint16_t>());
}
inline void to_json(nlohmann::json &j, const Affix &a) {
  j = nlohmann::json{{"type", a.type},
                     {"value", a.value},
                     {"tier", a.tier},
                     {"isPrefix", a.isPrefix},
                     {"isLegendary", a.isLegendary}};
  if (a.required_tags != Tag::None) {
    j["required_tags"] = static_cast<uint64_t>(a.required_tags);
  }
  if (!a.modifier_record_ids.empty()) {
    j["modifier_record_ids"] = a.modifier_record_ids;
  }
  WriteStatusSkillIdsField(j, a.status_skill_ids);
  if (a.granted_active_skill_id != INVALID_SKILL_ID) {
    j["granted_active_skill_id"] = a.granted_active_skill_id;
  }
}
inline void from_json(const nlohmann::json &j, Affix &a) {
  j.at("type").get_to(a.type);
  j.at("value").get_to(a.value);
  j.at("tier").get_to(a.tier);
  j.at("isPrefix").get_to(a.isPrefix);

  if (j.contains("isLegendary")) {
    j.at("isLegendary").get_to(a.isLegendary);
  } else {
    a.isLegendary = false;
  }
  if (j.contains("required_tags")) {
    a.required_tags = static_cast<Tag>(j.at("required_tags").get<uint64_t>());
  } else {
    a.required_tags = Tag::None;
  }
  if (j.contains("modifier_record_ids")) {
    j.at("modifier_record_ids").get_to(a.modifier_record_ids);
  } else {
    a.modifier_record_ids.clear();
  }
  a.status_skill_ids = ParseStatusSkillIdsField(j, "Affix");
  a.granted_active_skill_id = INVALID_SKILL_ID;
  if (j.contains("granted_active_skill_id") &&
      j.at("granted_active_skill_id").is_number_unsigned()) {
    a.granted_active_skill_id = j.at("granted_active_skill_id").get<uint32_t>();
  }
}
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(AffixTier, tier, minLevel, minValue,
                                   maxValue)
inline void to_json(nlohmann::json &j, const AffixDefinition &d) {
  j = nlohmann::json{{"id", d.id},
                     {"type", d.type},
                     {"nameTemplate", d.nameTemplate},
                     {"isPrefix", d.isPrefix},
                     {"tiers", d.tiers},
                     {"allowedTags", AllowedTagsToStrings(d.allowedTags)}};
  if (!d.requiredSkillTags.empty()) {
    j["requiredSkillTags"] = d.requiredSkillTags;
  }
  if (!d.descriptionTemplate.empty()) {
    j["descriptionTemplate"] = d.descriptionTemplate;
  }
  if (!d.modifierRecordIds.empty()) {
    j["modifierRecordIds"] = d.modifierRecordIds;
  }
  WriteStatusSkillIdsField(j, d.status_skill_ids);
  if (d.granted_active_skill_id != INVALID_SKILL_ID) {
    j["granted_active_skill_id"] = d.granted_active_skill_id;
  }
}
inline void from_json(const nlohmann::json &j, AffixDefinition &d) {
  j.at("id").get_to(d.id);
  j.at("type").get_to(d.type);
  j.at("nameTemplate").get_to(d.nameTemplate);
  j.at("isPrefix").get_to(d.isPrefix);
  j.at("tiers").get_to(d.tiers);
  if (j.contains("allowedTags")) {
    const auto &v = j.at("allowedTags");
    if (v.is_array()) {
      // 旧格式: 字符串数组
      d.allowedTags = ParseAllowedTags(v.get<std::vector<std::string>>());
    } else if (v.is_number_integer()) {
      // 新格式: 位掩码整数
      d.allowedTags = v.get<uint8_t>();
    }
  }
  if (j.contains("requiredSkillTags")) {
    j.at("requiredSkillTags").get_to(d.requiredSkillTags);
  }
  if (j.contains("descriptionTemplate") &&
      j.at("descriptionTemplate").is_string()) {
    j.at("descriptionTemplate").get_to(d.descriptionTemplate);
  }
  if (j.contains("modifierRecordIds")) {
    j.at("modifierRecordIds").get_to(d.modifierRecordIds);
  }
  d.status_skill_ids = ParseStatusSkillIdsField(j, "AffixDefinition");
  d.granted_active_skill_id = INVALID_SKILL_ID;
  if (j.contains("granted_active_skill_id") &&
      j.at("granted_active_skill_id").is_number_unsigned()) {
    d.granted_active_skill_id = j.at("granted_active_skill_id").get<uint32_t>();
  }
}
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(RuneComponent, weaponEffects, armorEffects,
                                   jewelryEffects)
inline void to_json(nlohmann::json& j, const MaterialEntry& e) {
    j = nlohmann::json{{"id", e.id}, {"count", e.count}};
}
inline void from_json(const nlohmann::json& j, MaterialEntry& e) {
    j.at("id").get_to(e.id);
    j.at("count").get_to(e.count);
}
inline void to_json(nlohmann::json& j, const MaterialBankComponent& c) {
    j = nlohmann::json{{"materials", c.materials}};
}
inline void from_json(const nlohmann::json& j, MaterialBankComponent& c) {
    if (j.contains("materials")) {
        j.at("materials").get_to(c.materials);
        // Ensure sorted after loading just in case the JSON was manually edited or corrupted
        std::sort(c.materials.begin(), c.materials.end());
    }
}
inline void to_json(nlohmann::json &j, const ItemType &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, ItemType &e) {
  e = static_cast<ItemType>(j.get<uint8_t>());
}
inline void to_json(nlohmann::json &j, const EquipmentSlot &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, EquipmentSlot &e) {
  e = static_cast<EquipmentSlot>(j.get<uint8_t>());
}
inline void to_json(nlohmann::json &j, const Rarity &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, Rarity &e) {
  e = static_cast<Rarity>(j.get<uint8_t>());
}
inline void to_json(nlohmann::json &j, const SetBonus &s) {
  j = nlohmann::json{{"requiredCount", s.requiredCount}, {"bonuses", s.bonuses}};
  WriteStatusSkillIdsField(j, s.status_skill_ids);
}
inline void from_json(const nlohmann::json &j, SetBonus &s) {
  j.at("requiredCount").get_to(s.requiredCount);
  if (j.contains("bonuses")) {
    j.at("bonuses").get_to(s.bonuses);
  } else {
    s.bonuses.clear();
  }
  s.status_skill_ids = ParseStatusSkillIdsField(j, "SetBonus");
}
inline void to_json(nlohmann::json &j, const HeirloomComponent &h) {
  j = nlohmann::json{{"tier", h.tier},
                     {"original_level_requirement",
                      h.original_level_requirement},
                     {"created_timestamp", h.created_timestamp},
                     {"is_active_this_run", h.is_active_this_run},
                     {"display_name", h.display_name},
                     {"original_rarity", h.original_rarity}};
}
inline void from_json(const nlohmann::json &j, HeirloomComponent &h) {
  h.tier = j.value("tier", static_cast<uint8_t>(1));
  h.original_level_requirement =
      j.value("original_level_requirement", static_cast<uint8_t>(1));
  h.created_timestamp = j.value("created_timestamp", int64_t{0});
  h.is_active_this_run = j.value("is_active_this_run", false);
  h.display_name = j.value("display_name", std::string{});
  h.original_rarity = j.value("original_rarity", static_cast<uint8_t>(0));
}
inline void to_json(nlohmann::json &j, const ItemComponent &i) {
  j = nlohmann::json{{"id", i.id},
                     {"baseId", i.baseId},
                     {"name", i.name},
                     {"type", i.type},
                     {"slot", i.slot},
                     {"rarity", i.rarity},
                     {"itemLevel", i.itemLevel}, // 物品等级
                     {"quantity", i.quantity},
                     {"maxStack", i.maxStack},
                     {"value", i.value},
                     {"attack", i.attack},
                     {"defense", i.defense},
                     {"bagCapacity", i.bagCapacity},
                     {"isTwoHanded", i.isTwoHanded},
                     {"weaponSubtype", static_cast<uint8_t>(i.weaponSubtype)},
                     {"catalystKind", static_cast<uint8_t>(i.catalystKind)},
                     {"setName", i.setName},
                     {"setBonuses", i.setBonuses},
                     {"forgingPotential", i.forgingPotential},
                     {"legendaryPotential", i.legendaryPotential},
                     {"implicits", i.implicits},
                     {"affixes", i.affixes},
                     {"conversions", i.conversions},
                     {"damage_modifiers", i.damage_modifiers},
                     {"skill_modifiers", i.skill_modifiers},
                     {"socketCount", i.socketCount},
                     {"sockets", i.sockets},
                     {"textureId", i.textureId},
                     {"activeRunewordId", i.activeRunewordId},
                     {"granted_active_skill_id", i.granted_active_skill_id},
                     {"description", i.description},
                     {"isLocked", i.isLocked}};
}
inline void from_json(const nlohmann::json &j, ItemComponent &i) {
  j.at("id").get_to(i.id);
  if (j.contains("baseId")) {
    j.at("baseId").get_to(i.baseId);
  } else {
    i.baseId = 0; // 旧存档无 baseId 字段
  }
  j.at("name").get_to(i.name);
  j.at("type").get_to(i.type);
  j.at("slot").get_to(i.slot);
  j.at("rarity").get_to(i.rarity);
  if (j.contains("itemLevel")) {
    j.at("itemLevel").get_to(i.itemLevel);
  } else {
    i.itemLevel = 1;
  }
  j.at("quantity").get_to(i.quantity);
  j.at("maxStack").get_to(i.maxStack);
  j.at("value").get_to(i.value);
  j.at("attack").get_to(i.attack);
  j.at("defense").get_to(i.defense);
  j.at("bagCapacity").get_to(i.bagCapacity);
  j.at("isTwoHanded").get_to(i.isTwoHanded);
  if (j.contains("weaponSubtype")) {
    i.weaponSubtype =
        static_cast<WeaponSubtype>(j.at("weaponSubtype").get<uint8_t>());
  }
  if (j.contains("catalystKind")) {
    i.catalystKind =
        static_cast<CatalystKind>(j.at("catalystKind").get<uint8_t>());
  } else {
    i.catalystKind = CatalystKind::None; // 旧存档无催化剂字段
  }
  j.at("setName").get_to(i.setName);
  j.at("setBonuses").get_to(i.setBonuses);
  j.at("forgingPotential").get_to(i.forgingPotential);
  j.at("legendaryPotential").get_to(i.legendaryPotential);
  j.at("implicits").get_to(i.implicits);
  j.at("affixes").get_to(i.affixes);
  j.at("conversions").get_to(i.conversions);
  j.at("damage_modifiers").get_to(i.damage_modifiers);
  if (j.contains("skill_modifiers")) {
    j.at("skill_modifiers").get_to(i.skill_modifiers);
  }
  j.at("socketCount").get_to(i.socketCount);
  j.at("sockets").get_to(i.sockets);
  j.at("textureId").get_to(i.textureId);
  j.at("activeRunewordId").get_to(i.activeRunewordId);
  i.granted_active_skill_id =
      j.value("granted_active_skill_id", INVALID_SKILL_ID);
  j.at("description").get_to(i.description);
  if (j.contains("isLocked"))
    j.at("isLocked").get_to(i.isLocked);

  // 自动计算哈希
  if (!i.setName.empty()) {
    i.setNameHash = NoMoreDay::utils::Hash(i.setName);
  }
}
}
