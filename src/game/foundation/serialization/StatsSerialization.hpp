#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include <nlohmann/json.hpp>

#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"

namespace NoMoreDay {

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PrimaryStats, strength, dexterity,
                                   intelligence, vitality)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(
    CombatStats, health, max_health, mana, max_mana, barrier, max_barrier,
    barrier_regen, barrier_decay, barrier_delay, barrier_retention,
    effective_strength, effective_dexterity, effective_intelligence,
    effective_vitality, min_weapon_damage, max_weapon_damage, flat_damage,
    damage_multipliers, damage_percent_add, damage_percent_mult_component,
    crit_chance, crit_damage, attack_speed, cast_speed, accuracy, armor_pen,
    knockback, armor, dodge_chance, resistances, block_chance, block_amount,
    move_speed, life_steal, life_on_hit, mana_on_hit, thorns, magic_find,
    cooldown_recovery_speed, cooldown_reduction, resource_cost_reduction,
    cast_range, health_regen, mana_regen, health_regen_pct, mana_regen_pct,
    area_scale, projectile_speed, duration_scale, pickup_range, gold_bonus,
    experience_gain_mult, damage_reduction)
inline void to_json(nlohmann::json &j, const StatType &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, StatType &e) {
  e = static_cast<StatType>(j.get<uint8_t>());
}
inline void to_json(nlohmann::json &j, const ModifierMode &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, ModifierMode &e) {
  e = static_cast<ModifierMode>(j.get<uint8_t>());
}
inline void to_json(nlohmann::json &j, const ModifierSource &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, ModifierSource &e) {
  e = static_cast<ModifierSource>(j.get<uint8_t>());
}
inline void to_json(nlohmann::json &j, const StatModifier &m) {
  j = nlohmann::json{{"type", m.type},     {"mode", m.mode},
                     {"value", m.value},   {"required_tags", m.required_tags},
                     {"source", m.source}, {"source_id", m.source_id}};
}
inline void from_json(const nlohmann::json &j, StatModifier &m) {
  j.at("type").get_to(m.type);
  j.at("mode").get_to(m.mode);
  j.at("value").get_to(m.value);
  if (j.contains("required_tags"))
    j.at("required_tags").get_to(m.required_tags);
  else
    m.required_tags = Tag::None;
  if (j.contains("source"))
    j.at("source").get_to(m.source);
  else
    m.source = ModifierSource::Base;
  if (j.contains("source_id"))
    j.at("source_id").get_to(m.source_id);
  else
    m.source_id = 0;
}
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ModifierList, modifiers)
inline void to_json(nlohmann::json &j, const StatConversion &m) {
  j = nlohmann::json{{"source", m.source},
                     {"target", m.target},
                     {"ratio", m.ratio},
                     {"required_tags", m.required_tags}};
}
inline void from_json(const nlohmann::json &j, StatConversion &m) {
  j.at("source").get_to(m.source);
  j.at("target").get_to(m.target);
  j.at("ratio").get_to(m.ratio);
  if (j.contains("required_tags"))
    j.at("required_tags").get_to(m.required_tags);
  else
    m.required_tags = Tag::None;
}
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(StatConversionComponent, conversions)
}
