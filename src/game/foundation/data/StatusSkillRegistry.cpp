#include "game/foundation/data/StatusSkillRegistry.hpp"

#include "core/logging/Logger.hpp"
#include "game/foundation/data/TagRegistry.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace NoMoreDay {
namespace {

using json = nlohmann::json;

std::string NormalizeToken(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (const char c : value) {
        if (c == '_' || c == '-' || c == ' ' || c == '\t') {
            continue;
        }
        out.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool IsIntegerValue(const json &value) {
    return value.is_number_integer() || value.is_number_unsigned();
}

bool GetBoolField(const json &item, const char *key, bool default_value) {
    const auto it = item.find(key);
    if (it == item.end() || it->is_null()) {
        return default_value;
    }
    if (!it->is_boolean()) {
        throw std::runtime_error(std::string(key) + " must be boolean");
    }
    return it->get<bool>();
}

float GetFloatField(const json &item, const char *key, float default_value) {
    const auto it = item.find(key);
    if (it == item.end() || it->is_null()) {
        return default_value;
    }
    if (!it->is_number()) {
        throw std::runtime_error(std::string(key) + " must be number");
    }
    const float value = it->get<float>();
    if (!std::isfinite(value)) {
        throw std::runtime_error(std::string(key) + " must be finite");
    }
    return value;
}

int64_t GetIntField(const json &item, const char *key, int64_t default_value) {
    const auto it = item.find(key);
    if (it == item.end() || it->is_null()) {
        return default_value;
    }
    if (!IsIntegerValue(*it)) {
        throw std::runtime_error(std::string(key) + " must be integer");
    }
    return it->get<int64_t>();
}

uint32_t GetUint32Field(const json &item, const char *key,
                        uint32_t default_value, uint32_t min_value = 0,
                        uint32_t max_value = std::numeric_limits<uint32_t>::max()) {
    const int64_t raw = GetIntField(item, key, static_cast<int64_t>(default_value));
    if (raw < static_cast<int64_t>(min_value) ||
        raw > static_cast<int64_t>(max_value)) {
        throw std::runtime_error(std::string(key) + " out of range [" +
                                 std::to_string(min_value) + ", " +
                                 std::to_string(max_value) + "]: " +
                                 std::to_string(raw));
    }
    return static_cast<uint32_t>(raw);
}

int64_t GetInt64RangeField(const json &item, const char *key,
                           int64_t default_value, int64_t min_value,
                           int64_t max_value) {
    const int64_t raw = GetIntField(item, key, default_value);
    if (raw < min_value || raw > max_value) {
        throw std::runtime_error(std::string(key) + " out of range [" +
                                 std::to_string(min_value) + ", " +
                                 std::to_string(max_value) + "]: " +
                                 std::to_string(raw));
    }
    return raw;
}

std::string GetStringField(const json &item, const char *key,
                           const std::string &default_value) {
    const auto it = item.find(key);
    if (it == item.end() || it->is_null()) {
        return default_value;
    }
    if (!it->is_string()) {
        throw std::runtime_error(std::string(key) + " must be string");
    }
    return it->get<std::string>();
}

bool TryParseStatusFlagName(const std::string &raw, StatusFlags &out_flag) {
    const std::string token = NormalizeToken(raw);
    if (token == "isdebuff" || token == "debuff") {
        out_flag = StatusFlags::IsDebuff;
        return true;
    }
    if (token == "isaurachild" || token == "aurachild" || token == "aura") {
        out_flag = StatusFlags::IsAuraChild;
        return true;
    }
    if (token == "root" || token == "rooted") {
        out_flag = StatusFlags::Root;
        return true;
    }
    if (token == "silence" || token == "silenced") {
        out_flag = StatusFlags::Silence;
        return true;
    }
    if (token == "invulnerable" || token == "invincible") {
        out_flag = StatusFlags::Invulnerable;
        return true;
    }
    if (token == "cannotcrit" || token == "nocrit") {
        out_flag = StatusFlags::CannotCrit;
        return true;
    }
    if (token == "movespeedcap120" || token == "speed_cap_120") {
        out_flag = StatusFlags::MoveSpeedCap120;
        return true;
    }
    if (token == "nobladedecay" || token == "no_blade_decay") {
        out_flag = StatusFlags::NoBladeDecay;
        return true;
    }
    if (token == "elementalharmony" || token == "elemental_harmony") {
        out_flag = StatusFlags::ElementalHarmony;
        return true;
    }
    if (token == "surestrike" || token == "sure_strike") {
        out_flag = StatusFlags::SureStrike;
        return true;
    }
    if (token == "executioner") {
        out_flag = StatusFlags::Executioner;
        return true;
    }
    if (token == "scavenger") {
        out_flag = StatusFlags::Scavenger;
        return true;
    }
    if (token == "greed") {
        out_flag = StatusFlags::Greed;
        return true;
    }
    if (token == "spiritsword" || token == "spirit_sword") {
        out_flag = StatusFlags::SpiritSword;
        return true;
    }
    if (token == "formlessblade" || token == "formless_blade") {
        out_flag = StatusFlags::FormlessBlade;
        return true;
    }
    if (token == "mindpierce" || token == "mind_pierce") {
        out_flag = StatusFlags::MindPierce;
        return true;
    }
    if (token == "titangrip" || token == "titan_grip") {
        out_flag = StatusFlags::TitanGrip;
        return true;
    }
    if (token == "bloodmagic" || token == "blood_magic") {
        out_flag = StatusFlags::BloodMagic;
        return true;
    }
    if (token == "manashield" || token == "mana_shield") {
        out_flag = StatusFlags::ManaShield;
        return true;
    }
    if (token == "grandmaster") {
        out_flag = StatusFlags::Grandmaster;
        return true;
    }
    if (token == "rendingstorm" || token == "rending_storm") {
        out_flag = StatusFlags::RendingStorm;
        return true;
    }
    if (token == "flowingriver" || token == "flowing_river") {
        out_flag = StatusFlags::FlowingRiver;
        return true;
    }
    if (token == "infiniteformation" || token == "infinite_formation") {
        out_flag = StatusFlags::InfiniteFormation;
        return true;
    }
    if (token == "boomeranggalaxy" || token == "boomerang_galaxy") {
        out_flag = StatusFlags::BoomerangGalaxy;
        return true;
    }
    if (token == "shadowdash" || token == "shadow_dash") {
        out_flag = StatusFlags::ShadowDash;
        return true;
    }
    if (token == "whirlwind") {
        out_flag = StatusFlags::Whirlwind;
        return true;
    }
    return false;
}

void AddFlagToken(const std::string &raw, uint32_t &mask, const uint32_t id) {
    StatusFlags flag = StatusFlags::None;
    if (TryParseStatusFlagName(raw, flag)) {
        mask |= ToStatusFlagsMask(flag);
        return;
    }
    // 兼容数字/十六进制字符串（如 "1"、"0x4"）。
    try {
        std::size_t consumed = 0;
        const unsigned long parsed = std::stoul(raw, &consumed, 0);
        if (consumed == raw.size() &&
            parsed <= std::numeric_limits<uint32_t>::max()) {
            mask |= static_cast<uint32_t>(parsed);
            return;
        }
    } catch (...) {
    }
    throw std::runtime_error("status " + std::to_string(id) +
                             " has unknown flag '" + raw + "'");
}

void ParseFlagsValue(const json &value, const uint32_t id, uint32_t &mask) {
    if (value.is_null()) {
        return;
    }
    if (IsIntegerValue(value)) {
        const int64_t bits = value.get<int64_t>();
        if (bits < 0) {
            throw std::runtime_error("status_flags integer must be non-negative");
        }
        mask |= static_cast<uint32_t>(bits);
        return;
    }
    if (value.is_string()) {
        const std::string raw = value.get<std::string>();
        std::string token;
        for (const char c : raw) {
            if (c == ',' || c == '|' || c == ' ' || c == '\t' ||
                c == '\n' || c == '\r') {
                if (!token.empty()) {
                    AddFlagToken(token, mask, id);
                    token.clear();
                }
                continue;
            }
            token.push_back(c);
        }
        if (!token.empty()) {
            AddFlagToken(token, mask, id);
        }
        return;
    }
    if (value.is_array()) {
        for (const auto &entry : value) {
            if (entry.is_string()) {
                AddFlagToken(entry.get<std::string>(), mask, id);
            } else if (IsIntegerValue(entry)) {
                const int64_t bits = entry.get<int64_t>();
                if (bits < 0 ||
                    bits > static_cast<int64_t>(
                               std::numeric_limits<uint32_t>::max())) {
                    throw std::runtime_error(
                        "status status_flags entry out of range");
                }
                mask |= static_cast<uint32_t>(bits);
            } else {
                throw std::runtime_error("status_flags entries must be string or integer");
            }
        }
        return;
    }
    if (value.is_object()) {
        for (auto it = value.begin(); it != value.end(); ++it) {
            if (!it.value().is_boolean()) {
                throw std::runtime_error(
                    "status_flags object values must be boolean");
            }
            if (it.value().get<bool>()) {
                AddFlagToken(it.key(), mask, id);
            }
        }
        return;
    }
    throw std::runtime_error("status_flags must be string, array, object or integer");
}

// 解析 ailment_immunity：字符串或字符串数组，支持 Stun/Freeze/Slow 名称。
uint32_t ParseAilmentImmunity(const json &item, const uint32_t id) {
    const auto it = item.find("ailment_immunity");
    if (it == item.end() || it->is_null()) {
        return 0;
    }
    uint32_t mask = 0;
    const auto addToken = [&](const std::string &raw) {
        const std::string token = NormalizeToken(raw);
        if (token == "stun") {
            mask |= static_cast<uint32_t>(AilmentImmunityBit::Stun);
        } else if (token == "freeze") {
            mask |= static_cast<uint32_t>(AilmentImmunityBit::Freeze);
        } else if (token == "slow") {
            mask |= static_cast<uint32_t>(AilmentImmunityBit::Slow);
        } else {
            throw std::runtime_error("status " + std::to_string(id) +
                                     " has unknown ailment_immunity '" + raw +
                                     "'");
        }
    };
    if (it->is_string()) {
        addToken(it->get<std::string>());
        return mask;
    }
    if (!it->is_array()) {
        throw std::runtime_error(
            "ailment_immunity must be string or string array");
    }
    for (const auto &entry : *it) {
        if (!entry.is_string()) {
            throw std::runtime_error(
                "ailment_immunity entries must be strings");
        }
        addToken(entry.get<std::string>());
    }
    return mask;
}

StatusStackPolicy ParseStackPolicy(const json &item, const uint32_t id) {
    const auto it = item.find("stack_policy");
    if (it == item.end() || it->is_null()) {
        return StatusStackPolicy::RefreshOnly;
    }
    if (IsIntegerValue(*it)) {
        const int64_t raw = it->get<int64_t>();
        if (raw >= 0 && raw <= 3) {
            return static_cast<StatusStackPolicy>(raw);
        }
        throw std::runtime_error("status " + std::to_string(id) +
                                 " has out-of-range stack_policy " +
                                 std::to_string(raw));
    }
    if (!it->is_string()) {
        throw std::runtime_error("stack_policy must be string or integer");
    }
    const std::string raw = it->get<std::string>();
    const std::string token = NormalizeToken(raw);
    if (token == "refreshonly") {
        return StatusStackPolicy::RefreshOnly;
    }
    if (token == "addstackandrefresh") {
        return StatusStackPolicy::AddStackAndRefresh;
    }
    if (token == "replaceifstronger") {
        return StatusStackPolicy::ReplaceIfStronger;
    }
    if (token == "independentbysource") {
        return StatusStackPolicy::IndependentBySource;
    }
    throw std::runtime_error("status " + std::to_string(id) +
                             " has unknown stack_policy '" + raw + "'");
}

CombatEventType ParseListenEvent(const json &item, const uint32_t rule_id) {
    const auto it = item.find("listen_event");
    if (it == item.end() || it->is_null()) {
        return CombatEventType::OnSkillHit;
    }
    if (IsIntegerValue(*it)) {
        const int64_t raw = it->get<int64_t>();
        if (raw >= 0 && raw < static_cast<int64_t>(CombatEventType::Count)) {
            return static_cast<CombatEventType>(raw);
        }
        throw std::runtime_error("trigger " + std::to_string(rule_id) +
                                 " has out-of-range listen_event " +
                                 std::to_string(raw));
    }
    if (!it->is_string()) {
        throw std::runtime_error("listen_event must be string or integer");
    }
    const std::string raw = it->get<std::string>();
    const std::string token = NormalizeToken(raw);
    if (token == "none" || token == "never") {
        return CombatEventType::Count;
    }
    static constexpr std::pair<const char *, CombatEventType> kEvents[] = {
        {"onskillcast", CombatEventType::OnSkillCast},
        {"onskillhit", CombatEventType::OnSkillHit},
        {"oncrit", CombatEventType::OnCrit},
        {"ondodge", CombatEventType::OnDodge},
        {"onblock", CombatEventType::OnBlock},
        {"ontakedamage", CombatEventType::OnTakeDamage},
        {"ondealdamage", CombatEventType::OnDealDamage},
        {"onkill", CombatEventType::OnKill},
        {"onheal", CombatEventType::OnHeal},
        {"onoverkill", CombatEventType::OnOverkill},
        {"onmeleehit", CombatEventType::OnMeleeHit},
        {"onprojectilehit", CombatEventType::OnProjectileHit},
        {"onareahit", CombatEventType::OnAreaHit},
        {"onapplyailment", CombatEventType::OnApplyAilment},
        {"onreceiveailment", CombatEventType::OnReceiveAilment},
        {"onstun", CombatEventType::OnStun},
        {"onlowhealth", CombatEventType::OnLowHealth},
        {"onfullhealth", CombatEventType::OnFullHealth},
        {"onmanaspent", CombatEventType::OnManaSpent},
        {"onusepotion", CombatEventType::OnUsePotion},
        {"onresourceconsumed", CombatEventType::OnResourceConsumed},
        {"onresourcegained", CombatEventType::OnResourceGained},
        {"onchanneltick", CombatEventType::OnChannelTick},
        {"onchannelend", CombatEventType::OnChannelEnd},
        {"ondash", CombatEventType::OnDash},
        {"onmovedistance", CombatEventType::OnMoveDistance},
        {"ongoldpickup", CombatEventType::OnGoldPickup},
        {"onsummon", CombatEventType::OnSummon},
        {"onminiondeath", CombatEventType::OnMinionDeath},
        {"onminionhit", CombatEventType::OnMinionHit},
    };
    for (const auto &[name, event] : kEvents) {
        if (token == name) {
            return event;
        }
    }
    throw std::runtime_error("trigger " + std::to_string(rule_id) +
                             " has unknown listen_event '" + raw + "'");
}

TriggerActionKind ParseTriggerAction(const json &item, const uint32_t rule_id) {
    const json *value = nullptr;
    if (const auto it = item.find("action"); it != item.end()) {
        value = &*it;
    } else if (const auto it = item.find("action_kind"); it != item.end()) {
        value = &*it;
    }
    if (value == nullptr || value->is_null()) {
        throw std::runtime_error("trigger " + std::to_string(rule_id) +
                                 " missing action");
    }
    if (IsIntegerValue(*value)) {
        const int64_t raw = value->get<int64_t>();
        if (raw >= 0 && raw <= 10) {
            return static_cast<TriggerActionKind>(raw);
        }
        throw std::runtime_error("trigger " + std::to_string(rule_id) +
                                 " has out-of-range action " +
                                 std::to_string(raw));
    }
    if (!value->is_string()) {
        throw std::runtime_error("trigger action must be string or integer");
    }
    const std::string raw = value->get<std::string>();
    const std::string token = NormalizeToken(raw);
    if (token == "castskill") {
        return TriggerActionKind::CastSkill;
    }
    if (token == "applystatusskill") {
        return TriggerActionKind::ApplyStatusSkill;
    }
    if (token == "removestatusskill") {
        return TriggerActionKind::RemoveStatusSkill;
    }
    if (token == "modifystatusstacks") {
        return TriggerActionKind::ModifyStatusStacks;
    }
    if (token == "applyailment") {
        return TriggerActionKind::ApplyAilment;
    }
    if (token == "restoreresourceorshield") {
        return TriggerActionKind::RestoreResourceOrShield;
    }
    if (token == "refundcooldown") {
        return TriggerActionKind::RefundCooldown;
    }
    if (token == "interceptlethal") {
        return TriggerActionKind::InterceptLethal;
    }
    if (token == "gainbladeintent" || token == "gainblade") {
        return TriggerActionKind::GainBladeIntent;
    }
    if (token == "spawnshadowclone" || token == "spawn_shadow_clone") {
        return TriggerActionKind::SpawnShadowClone;
    }
    if (token == "replayskill" || token == "replay_skill") {
        return TriggerActionKind::ReplaySkill;
    }
    throw std::runtime_error("trigger " + std::to_string(rule_id) +
                             " has unknown action '" + raw + "'");
}

TriggerTargetPolicy ParseTargetPolicy(const json &item, const uint32_t rule_id) {
    const auto it = item.find("target_mode");
    if (it == item.end() || it->is_null()) {
        return TriggerTargetPolicy::Victim;
    }
    if (IsIntegerValue(*it)) {
        const int64_t raw = it->get<int64_t>();
        if (raw >= 0 && raw <= 3) {
            return static_cast<TriggerTargetPolicy>(raw);
        }
        throw std::runtime_error("trigger " + std::to_string(rule_id) +
                                 " has out-of-range target_mode " +
                                 std::to_string(raw));
    }
    if (!it->is_string()) {
        throw std::runtime_error("target_mode must be string or integer");
    }
    const std::string raw = it->get<std::string>();
    const std::string token = NormalizeToken(raw);
    if (token == "self") {
        return TriggerTargetPolicy::Self;
    }
    if (token == "victim") {
        return TriggerTargetPolicy::Victim;
    }
    if (token == "attacker") {
        return TriggerTargetPolicy::Attacker;
    }
    if (token == "groundtarget") {
        return TriggerTargetPolicy::GroundTarget;
    }
    throw std::runtime_error("trigger " + std::to_string(rule_id) +
                             " has unknown target_mode '" + raw + "'");
}

TriggerSourceKind ParseSourceKind(const json &item, uint32_t &source_id,
                                  const uint32_t status_id) {
    const auto it = item.find("source_kind");
    if (it == item.end() || it->is_null()) {
        source_id = GetUint32Field(item, "source_id", status_id);
        return TriggerSourceKind::StatusSkill;
    }
    if (IsIntegerValue(*it)) {
        const int64_t raw = it->get<int64_t>();
        if (raw < 0 || raw > static_cast<int64_t>(TriggerSourceKind::Capability)) {
            throw std::runtime_error("status " + std::to_string(status_id) +
                                     " trigger has out-of-range source_kind " +
                                     std::to_string(raw));
        }
        source_id = GetUint32Field(item, "source_id", status_id);
        return static_cast<TriggerSourceKind>(raw);
    }
    if (!it->is_string()) {
        throw std::runtime_error("source_kind must be string or integer");
    }
    const std::string token = NormalizeToken(it->get<std::string>());
    source_id = GetUint32Field(item, "source_id", status_id);
    if (token == "statusskill") {
        return TriggerSourceKind::StatusSkill;
    }
    if (token == "skillspec") {
        return TriggerSourceKind::SkillSpec;
    }
    if (token == "equipment" || token == "equipmentaffix") {
        return TriggerSourceKind::Equipment;
    }
    if (token == "setbonus") {
        return TriggerSourceKind::SetBonus;
    }
    if (token == "astrolabe") {
        return TriggerSourceKind::Astrolabe;
    }
    if (token == "mechanism") {
        return TriggerSourceKind::Mechanism;
    }
    if (token == "aura") {
        return TriggerSourceKind::Aura;
    }
    if (token == "runtime") {
        return TriggerSourceKind::Runtime;
    }
    if (token == "capability") {
        return TriggerSourceKind::Capability;
    }
    if (token == "none") {
        return TriggerSourceKind::None;
    }
    throw std::runtime_error("status " + std::to_string(status_id) +
                             " trigger has unknown source_kind '" +
                             it->get<std::string>() + "'");
}

StatusTriggerDef ParseTrigger(const json &item, const uint32_t status_id) {
    if (!item.is_object()) {
        throw std::runtime_error("trigger entry must be object");
    }
    StatusTriggerDef rule;
    const auto rule_id_it = item.find("rule_id");
    if (rule_id_it == item.end() || !IsIntegerValue(*rule_id_it)) {
        throw std::runtime_error("status " + std::to_string(status_id) +
                                 " trigger missing integer rule_id");
    }
    rule.rule_id = GetUint32Field(item, "rule_id", 0, 1);
    rule.action_kind = ParseTriggerAction(item, rule.rule_id);
    rule.listen_event = ParseListenEvent(item, rule.rule_id);
    if (const auto tag_it = item.find("event_tag_filter");
        tag_it != item.end() && !tag_it->is_null()) {
        if (!tag_it->is_string()) {
            throw std::runtime_error(
                "trigger event_tag_filter must be string or null");
        }
        if (const auto parsed = TagFromString(tag_it->get<std::string>())) {
            rule.event_tag_filter = *parsed;
        } else {
            throw std::runtime_error("trigger " +
                                     std::to_string(rule.rule_id) +
                                     " has unknown event_tag_filter '" +
                                     tag_it->get<std::string>() + "'");
        }
    }
    if (const auto forbid_it = item.find("event_tag_forbidden");
        forbid_it != item.end() && !forbid_it->is_null()) {
        if (!forbid_it->is_string()) {
            throw std::runtime_error(
                "trigger event_tag_forbidden must be string or null");
        }
        if (const auto parsed = TagFromString(forbid_it->get<std::string>())) {
            rule.event_tag_forbidden = *parsed;
        } else {
            throw std::runtime_error("trigger " +
                                     std::to_string(rule.rule_id) +
                                     " has unknown event_tag_forbidden '" +
                                     forbid_it->get<std::string>() + "'");
        }
    }
    rule.base_chance = GetFloatField(item, "base_chance", rule.base_chance);
    if (rule.base_chance < 0.0f || rule.base_chance > 1.0f) {
        throw std::runtime_error("trigger base_chance must be in [0, 1]");
    }
    rule.use_proc_scaling =
        GetBoolField(item, "use_proc_scaling", rule.use_proc_scaling);
    rule.internal_cooldown =
        GetFloatField(item, "internal_cooldown", rule.internal_cooldown);
    if (rule.internal_cooldown < 0.0f) {
        throw std::runtime_error("trigger internal_cooldown must be >= 0");
    }
    rule.current_cooldown = 0.0f;
    rule.cast_skill_id =
        GetUint32Field(item, "cast_skill_id", rule.cast_skill_id, 0, 2999);
    if (rule.action_kind == TriggerActionKind::CastSkill &&
        rule.cast_skill_id < 1000) {
        throw std::runtime_error(
            "trigger CastSkill requires cast_skill_id in [1000, 2999]");
    }
    rule.effectiveness = GetFloatField(item, "effectiveness", rule.effectiveness);
    if (rule.effectiveness < 0.0f) {
        throw std::runtime_error("trigger effectiveness must be >= 0");
    }
    rule.target_mode = ParseTargetPolicy(item, rule.rule_id);
    rule.cooldown_refund_skill_id = GetUint32Field(
        item, "cooldown_refund_skill_id", rule.cooldown_refund_skill_id, 0, 2999);
    rule.cooldown_refund_amount =
        GetFloatField(item, "cooldown_refund_amount", rule.cooldown_refund_amount);
    if (rule.cooldown_refund_amount < 0.0f) {
        throw std::runtime_error("trigger cooldown_refund_amount must be >= 0");
    }
    rule.requires_crit =
        GetBoolField(item, "requires_crit", rule.requires_crit);
    rule.requires_melee_hit =
        GetBoolField(item, "requires_melee_hit", rule.requires_melee_hit);
    const std::string window =
        NormalizeToken(GetStringField(item, "required_window", ""));
    if (window.empty()) {
        rule.required_window = TriggerWindow::None;
    } else if (window == "phantomtrance") {
        rule.required_window = TriggerWindow::PhantomTrance;
    } else if (window == "deathseal") {
        rule.required_window = TriggerWindow::DeathSeal;
    } else {
        throw std::runtime_error("trigger has unknown required_window '" +
                                 window + "'");
    }
    rule.required_skill_id =
        GetUint32Field(item, "required_skill_id", rule.required_skill_id, 0, 2999);
    rule.required_source_node_id = GetUint32Field(
        item, "required_source_node_id", rule.required_source_node_id);
    rule.required_source_skill_id = GetUint32Field(
        item, "required_source_skill_id", rule.required_source_skill_id, 0, 2999);
    rule.source_kind = ParseSourceKind(item, rule.source_id, status_id);
    rule.required_status_skill_id = GetUint32Field(
        item, "required_status_skill_id", rule.required_status_skill_id, 0, 3999);
    if (rule.required_status_skill_id != 0 &&
        rule.required_status_skill_id <
            SkillStatusComponent::kMinStatusSkillId) {
        throw std::runtime_error(
            "trigger required_status_skill_id out of [3000, 3999]");
    }
    rule.required_min_stacks = static_cast<int16_t>(GetInt64RangeField(
        item, "required_min_stacks", rule.required_min_stacks, 0, 32767));
    rule.consume_status_stacks =
        GetBoolField(item, "consume_status_stacks", rule.consume_status_stacks);
    rule.target_status_skill_id = GetUint32Field(
        item, "target_status_skill_id", rule.target_status_skill_id, 0, 3999);
    if (rule.target_status_skill_id != 0 &&
        rule.target_status_skill_id < SkillStatusComponent::kMinStatusSkillId) {
        throw std::runtime_error(
            "trigger target_status_skill_id out of [3000, 3999]");
    }
    rule.status_stack_delta = static_cast<int16_t>(GetInt64RangeField(
        item, "status_stack_delta", rule.status_stack_delta, -32767, 32767));
    rule.status_duration_override =
        GetFloatField(item, "status_duration_override",
                      rule.status_duration_override);
    if (rule.status_duration_override < 0.0f) {
        throw std::runtime_error("trigger status_duration_override must be >= 0");
    }
    rule.ailment_type = static_cast<uint8_t>(GetInt64RangeField(
        item, "ailment_type", rule.ailment_type, 0,
        static_cast<int64_t>(AilmentType::Count) - 1));
    rule.ailment_stacks = static_cast<uint8_t>(
        GetInt64RangeField(item, "ailment_stacks", rule.ailment_stacks, 0, 255));
    rule.restore_hp_pct =
        GetFloatField(item, "restore_hp_pct", rule.restore_hp_pct);
    if (rule.restore_hp_pct < 0.0f || rule.restore_hp_pct > 1.0f) {
        throw std::runtime_error("trigger restore_hp_pct must be in [0, 1]");
    }
    rule.restore_mana_flat =
        GetFloatField(item, "restore_mana_flat", rule.restore_mana_flat);
    if (rule.restore_mana_flat < 0.0f) {
        throw std::runtime_error("trigger restore_mana_flat must be >= 0");
    }
    rule.restore_barrier_flat =
        GetFloatField(item, "restore_barrier_flat", rule.restore_barrier_flat);
    if (rule.restore_barrier_flat < 0.0f) {
        throw std::runtime_error("trigger restore_barrier_flat must be >= 0");
    }
    rule.restore_mana_pct =
        GetFloatField(item, "restore_mana_pct", rule.restore_mana_pct);
    if (rule.restore_mana_pct < 0.0f) {
        throw std::runtime_error("trigger restore_mana_pct must be >= 0");
    }
    rule.restore_barrier_pct_of_event = GetFloatField(
        item, "restore_barrier_pct_of_event", rule.restore_barrier_pct_of_event);
    if (rule.restore_barrier_pct_of_event < 0.0f) {
        throw std::runtime_error(
            "trigger restore_barrier_pct_of_event must be >= 0");
    }
    rule.restore_blade_pct =
        GetFloatField(item, "restore_blade_pct", rule.restore_blade_pct);
    if (rule.restore_blade_pct < 0.0f) {
        throw std::runtime_error("trigger restore_blade_pct must be >= 0");
    }
    rule.barrier_duration =
        GetFloatField(item, "barrier_duration", rule.barrier_duration);
    if (rule.barrier_duration < 0.0f) {
        throw std::runtime_error("trigger barrier_duration must be >= 0");
    }
    const int64_t gain_blade = GetIntField(
        item, "gain_blade_stacks", rule.gain_blade_stacks);
    if (gain_blade < 0 || gain_blade > 32767) {
        throw std::runtime_error("trigger gain_blade_stacks out of range");
    }
    rule.gain_blade_stacks = static_cast<int16_t>(gain_blade);
    // 剑意满层门控，仅对资源类事件有意义，但允许任意事件配置（读组件判定）。
    rule.requires_resource_full = GetBoolField(
        item, "requires_resource_full", rule.requires_resource_full);
    // InterceptLethal 仅允许显式 None/缺省事件；显式OnTakeDamage属非法配置，拒绝而非静默归一化。
    if (rule.action_kind == TriggerActionKind::InterceptLethal &&
        rule.listen_event == CombatEventType::OnTakeDamage) {
        throw std::runtime_error(
            "trigger InterceptLethal must not listen OnTakeDamage");
    }
    NormalizeTriggerRule(rule);
    return rule;
}

StatusMechanismKind ParseMechanismKind(const std::string &raw,
                                       const uint32_t mechanism_id) {
    const std::string token = NormalizeToken(raw);
    if (token == "periodicpulse") {
        return StatusMechanismKind::PeriodicPulse;
    }
    if (token == "stanceaccumulator") {
        return StatusMechanismKind::StanceAccumulator;
    }
    if (token == "auraemitter") {
        return StatusMechanismKind::AuraEmitter;
    }
    throw std::runtime_error("mechanism " + std::to_string(mechanism_id) +
                             " has unknown kind '" + raw + "'");
}

StatusMechanismTargetMode ParseMechanismTargetMode(const json &item,
                                                   const uint32_t mechanism_id) {
    const auto it = item.find("target_mode");
    if (it == item.end() || it->is_null()) {
        return StatusMechanismTargetMode::Unknown;
    }
    if (!it->is_string()) {
        throw std::runtime_error("mechanism target_mode must be string");
    }
    const std::string raw = it->get<std::string>();
    const std::string token = NormalizeToken(raw);
    if (token == "self" || token == "selfonly") {
        return StatusMechanismTargetMode::Self;
    }
    if (token == "alliesonly" || token == "allies") {
        return StatusMechanismTargetMode::AlliesOnly;
    }
    if (token == "enemiesonly" || token == "enemies") {
        return StatusMechanismTargetMode::EnemiesOnly;
    }
    if (token == "selfandallies") {
        return StatusMechanismTargetMode::SelfAndAllies;
    }
    throw std::runtime_error("mechanism " + std::to_string(mechanism_id) +
                             " has unknown target_mode '" + raw + "'");
}

StatusMechanismFaction ParseMechanismFaction(const json &item,
                                             const uint32_t mechanism_id) {
    const auto it = item.find("faction");
    if (it == item.end() || it->is_null()) {
        return StatusMechanismFaction::Unknown;
    }
    if (!it->is_string()) {
        throw std::runtime_error("mechanism faction must be string");
    }
    const std::string raw = it->get<std::string>();
    const std::string token = NormalizeToken(raw);
    if (token == "any" || token == "all") {
        return StatusMechanismFaction::Any;
    }
    if (token == "player" || token == "ally" || token == "allies") {
        return StatusMechanismFaction::Player;
    }
    if (token == "enemy" || token == "enemies" || token == "monster") {
        return StatusMechanismFaction::Enemy;
    }
    throw std::runtime_error("mechanism " + std::to_string(mechanism_id) +
                             " has unknown faction '" + raw + "'");
}

StatusMechanismDef ParseMechanism(const json &item) {
    if (!item.is_object()) {
        throw std::runtime_error("mechanism entry must be object");
    }
    StatusMechanismDef def;
    const auto id_it = item.find("mechanism_id");
    if (id_it == item.end() || !IsIntegerValue(*id_it)) {
        throw std::runtime_error("mechanism missing integer mechanism_id");
    }
    def.mechanism_id = GetUint32Field(item, "mechanism_id", 0, 1);
    def.kind_raw = GetStringField(item, "kind", "");
    if (def.kind_raw.empty()) {
        throw std::runtime_error("mechanism " +
                                 std::to_string(def.mechanism_id) +
                                 " missing kind");
    }
    def.kind = ParseMechanismKind(def.kind_raw, def.mechanism_id);
    def.require_stationary =
        GetBoolField(item, "require_stationary", def.require_stationary);
    def.require_blade_ward =
        GetBoolField(item, "require_blade_ward", def.require_blade_ward);
    def.interval = GetFloatField(item, "interval", def.interval);
    if (def.interval < 0.0f) {
        throw std::runtime_error("mechanism interval must be >= 0");
    }
    def.decay_delay = GetFloatField(item, "decay_delay", def.decay_delay);
    if (def.decay_delay < 0.0f) {
        throw std::runtime_error("mechanism decay_delay must be >= 0");
    }
    def.max_stacks = static_cast<int16_t>(GetInt64RangeField(
        item, "max_stacks", def.max_stacks, 1, 32767));
    def.target_status_skill_id = GetUint32Field(
        item, "target_status_skill_id", def.target_status_skill_id, 0, 3999);
    if (def.target_status_skill_id != 0 &&
        def.target_status_skill_id < SkillStatusComponent::kMinStatusSkillId) {
        throw std::runtime_error(
            "mechanism target_status_skill_id out of [3000, 3999]");
    }
    def.target_skill_id =
        GetUint32Field(item, "target_skill_id", def.target_skill_id, 0, 2999);
    def.radius = GetFloatField(item, "radius", def.radius);
    if (def.radius < 0.0f) {
        throw std::runtime_error("mechanism radius must be >= 0");
    }
    def.target_mode =
        ParseMechanismTargetMode(item, def.mechanism_id);
    def.faction = ParseMechanismFaction(item, def.mechanism_id);
    if (def.kind == StatusMechanismKind::AuraEmitter &&
        def.interval <= 0.0f) {
        throw std::runtime_error(
            "AuraEmitter mechanism requires interval > 0");
    }
    return def;
}

StatusSkillDef ParseStatusSkill(const json &item) {
    if (!item.is_object()) {
        throw std::runtime_error("status_skills entry must be object");
    }
    StatusSkillDef def;
    const auto id_it = item.find("id");
    if (id_it == item.end() || !IsIntegerValue(*id_it)) {
        throw std::runtime_error("status skill missing integer id");
    }
    const int64_t raw_id = id_it->get<int64_t>();
    if (raw_id < static_cast<int64_t>(SkillStatusComponent::kMinStatusSkillId) ||
        raw_id > static_cast<int64_t>(SkillStatusComponent::kMaxStatusSkillId)) {
        throw std::runtime_error("status skill id out of range: " +
                                 std::to_string(raw_id));
    }
    def.id = static_cast<uint32_t>(raw_id);

    const auto key_it = item.find("key");
    if (key_it == item.end() || !key_it->is_string() ||
        key_it->get<std::string>().empty()) {
        throw std::runtime_error("status skill missing non-empty key");
    }
    def.key = key_it->get<std::string>();
    def.name_key = GetStringField(item, "name_key", def.key);
    def.category = GetStringField(item, "category", "");
    def.is_debuff = GetBoolField(item, "is_debuff", false);

    def.default_duration = GetFloatField(item, "default_duration", -1.0f);
    if (def.default_duration == 0.0f) {
        throw std::runtime_error("status skill default_duration must not be 0");
    }
    const int64_t max_stacks =
        GetIntField(item, "max_stacks", def.max_stacks);
    if (max_stacks < 1 || max_stacks > 32767) {
        throw std::runtime_error("status skill max_stacks must be in [1, 32767]");
    }
    def.max_stacks = static_cast<int16_t>(max_stacks);
    def.stack_policy = ParseStackPolicy(item, def.id);

    uint32_t mask = def.is_debuff ? ToStatusFlagsMask(StatusFlags::IsDebuff) : 0u;
    if (const auto flags_it = item.find("status_flags"); flags_it != item.end()) {
        ParseFlagsValue(*flags_it, def.id, mask);
    }
    if (const auto flags_it = item.find("flags"); flags_it != item.end()) {
        ParseFlagsValue(*flags_it, def.id, mask);
    }
    struct BoolFlagAlias {
        const char *key;
        StatusFlags flag;
    };
    static constexpr BoolFlagAlias kBoolAliases[] = {
        {"root", StatusFlags::Root},
        {"silence", StatusFlags::Silence},
        {"invulnerable", StatusFlags::Invulnerable},
        {"cannot_crit", StatusFlags::CannotCrit},
        {"is_aura_child", StatusFlags::IsAuraChild},
        {"move_speed_cap_120", StatusFlags::MoveSpeedCap120},
    };
    for (const auto &alias : kBoolAliases) {
        if (GetBoolField(item, alias.key, false)) {
            mask |= ToStatusFlagsMask(alias.flag);
        }
    }
    def.status_flags = mask;
    def.ailment_immunity_mask = ParseAilmentImmunity(item, def.id);

    // 光环子状态必须是单层且具有非零有限时长（正数为限时，-1 为永久），
    // 拒绝 0/NaN/Inf 等非法时长，避免配置歧义。
    if (def.HasFlag(StatusFlags::IsAuraChild)) {
        if (!std::isfinite(def.default_duration) ||
            def.default_duration == 0.0f) {
            throw std::runtime_error(
                "aura child status requires non-zero finite default_duration");
        }
        if (def.max_stacks != 1) {
            throw std::runtime_error("aura child status requires max_stacks == 1");
        }
    }

    if (const auto mods_it = item.find("modifier_record_ids");
        mods_it != item.end() && !mods_it->is_null()) {
        if (!mods_it->is_array()) {
            throw std::runtime_error("modifier_record_ids must be array");
        }
        for (const auto &entry : *mods_it) {
            if (!IsIntegerValue(entry)) {
                throw std::runtime_error("modifier_record_ids entries must be integers");
            }
            const int64_t value = entry.get<int64_t>();
            if (value < 0 ||
                value > static_cast<int64_t>(
                            std::numeric_limits<uint32_t>::max())) {
                throw std::runtime_error("modifier_record_ids entries out of range");
            }
            def.modifier_record_ids.push_back(static_cast<uint32_t>(value));
        }
    }

    if (const auto expire_it = item.find("on_expire_skill_id");
        expire_it != item.end() && !expire_it->is_null()) {
        def.on_expire_skill_id = GetUint32Field(item, "on_expire_skill_id", 0);
    } else {
        def.on_expire_skill_id = GetUint32Field(item, "expire_skill_id", 0);
    }

    // 数据化数值参数：可选对象，值必须为数字，供词缀变形逻辑读取。
    if (const auto params_it = item.find("params");
        params_it != item.end() && !params_it->is_null()) {
        if (!params_it->is_object()) {
            throw std::runtime_error("params must be object");
        }
        for (const auto &[key, value] : params_it->items()) {
            if (!value.is_number()) {
                throw std::runtime_error("params values must be numbers");
            }
            def.params.emplace(key, value.get<float>());
        }
    }

    if (const auto triggers_it = item.find("triggers");
        triggers_it != item.end() && !triggers_it->is_null()) {
        if (!triggers_it->is_array()) {
            throw std::runtime_error("triggers must be array");
        }
        for (const auto &trigger : *triggers_it) {
            def.triggers.push_back(ParseTrigger(trigger, def.id));
        }
        std::unordered_map<uint32_t, bool> rule_ids;
        for (const auto &rule : def.triggers) {
            if (!rule_ids.emplace(rule.rule_id, true).second) {
                throw std::runtime_error(
                    "duplicate rule_id " + std::to_string(rule.rule_id) +
                    " in status " + std::to_string(def.id));
            }
        }
    }
    if (const auto mechanisms_it = item.find("mechanisms");
        mechanisms_it != item.end() && !mechanisms_it->is_null()) {
        if (!mechanisms_it->is_array()) {
            throw std::runtime_error("mechanisms must be array");
        }
        for (const auto &mechanism : *mechanisms_it) {
            def.mechanisms.push_back(ParseMechanism(mechanism));
        }
    }
    return def;
}

} // namespace

StatusSkillRegistry &StatusSkillRegistry::Get() {
    static StatusSkillRegistry instance;
    return instance;
}

bool StatusSkillRegistry::LoadFromJson(const std::string &path) {
    last_error_.clear();
    std::ifstream file(path);
    if (!file.is_open()) {
        last_error_ = "failed to open JSON: " + path;
        LOG_ERROR("StatusSkillRegistry: failed to open JSON: {}", path);
        return false;
    }

    json root;
    try {
        file >> root;
    } catch (const std::exception &e) {
        last_error_ = std::string("failed to parse JSON: ") + e.what();
        LOG_ERROR("StatusSkillRegistry: failed to parse JSON {}: {}", path,
                  e.what());
        return false;
    }

    try {
        if (!root.is_object()) {
            throw std::runtime_error("root must be an object");
        }
        const auto version_it = root.find("schema_version");
        if (version_it == root.end() || !IsIntegerValue(*version_it)) {
            throw std::runtime_error("missing integer schema_version");
        }
        if (version_it->get<int64_t>() < 1) {
            throw std::runtime_error("schema_version must be >= 1");
        }
        const auto list_it = root.find("status_skills");
        if (list_it == root.end() || !list_it->is_array()) {
            throw std::runtime_error("missing status_skills array");
        }

        std::unordered_map<uint32_t, StatusSkillDef> parsed;
        parsed.reserve(list_it->size());
        for (const auto &item : *list_it) {
            StatusSkillDef def = ParseStatusSkill(item);
            if (!parsed.emplace(def.id, std::move(def)).second) {
                throw std::runtime_error("duplicate status skill id: " +
                                         std::to_string(item.at("id").get<int64_t>()));
            }
        }
        // 跨条目校验：AuraEmitter 必须指向已声明的光环子状态，且目标为有限时限单层。
        for (const auto &[id, def] : parsed) {
            std::unordered_map<uint32_t, bool> mechanism_ids;
            for (const auto &mechanism : def.mechanisms) {
                if (!mechanism_ids.emplace(mechanism.mechanism_id, true).second) {
                    throw std::runtime_error(
                        "duplicate mechanism_id " +
                        std::to_string(mechanism.mechanism_id) + " in status " +
                        std::to_string(id));
                }
                if (mechanism.kind != StatusMechanismKind::AuraEmitter) {
                    continue;
                }
                const uint32_t target_id = mechanism.target_status_skill_id;
                if (target_id == 0) {
                    throw std::runtime_error(
                        "AuraEmitter mechanism in status " + std::to_string(id) +
                        " missing target_status_skill_id");
                }
                const auto target_it = parsed.find(target_id);
                if (target_it == parsed.end()) {
                    throw std::runtime_error(
                        "AuraEmitter mechanism in status " + std::to_string(id) +
                        " references unknown target status " +
                        std::to_string(target_id));
                }
                if (!target_it->second.HasFlag(StatusFlags::IsAuraChild)) {
                    throw std::runtime_error(
                        "AuraEmitter mechanism in status " + std::to_string(id) +
                        " target status " + std::to_string(target_id) +
                        " is not an aura child");
                }
            }
        }
        // 事务提交：全部校验通过后一次性替换。
        defs_ = std::move(parsed);
        RebuildHotPathIndex();
        LOG_INFO("StatusSkillRegistry: loaded {} status skills from {}",
                 defs_.size(), path);
        return true;
    } catch (const std::exception &e) {
        last_error_ = e.what();
        LOG_ERROR("StatusSkillRegistry: rejected {}: {} (keeping {} existing "
                  "entries)", path, e.what(), defs_.size());
        return false;
    }
}

void StatusSkillRegistry::Clear() {
    defs_.clear();
    RebuildHotPathIndex();
}

// 预解析窗口与旗标表按状态 ID 升序重建：扁平表顺序稳定，热路径只做数组索引。
void StatusSkillRegistry::RebuildHotPathIndex() {
    modifier_record_windows_.fill({});
    status_flags_.fill(0u);
    modifier_record_ids_flat_.clear();
    for (uint32_t id = kDenseStatusIdMin; id <= kDenseStatusIdMax; ++id) {
        const auto it = defs_.find(id);
        if (it == defs_.end()) {
            continue;
        }
        status_flags_[id - kDenseStatusIdMin] = it->second.status_flags;
        const auto &recordIds = it->second.modifier_record_ids;
        if (recordIds.empty()) {
            continue;
        }
        ModifierRecordWindow window;
        window.offset = static_cast<uint32_t>(modifier_record_ids_flat_.size());
        window.count = static_cast<uint32_t>(recordIds.size());
        modifier_record_ids_flat_.insert(modifier_record_ids_flat_.end(),
                                         recordIds.begin(), recordIds.end());
        modifier_record_windows_[id - kDenseStatusIdMin] = window;
    }
}

uint32_t StatusSkillRegistry::GetStatusFlags(const uint32_t status_id) const {
    if (status_id < kDenseStatusIdMin || status_id > kDenseStatusIdMax) {
        return 0u;
    }
    return status_flags_[status_id - kDenseStatusIdMin];
}

std::span<const uint32_t>
StatusSkillRegistry::GetModifierRecordIds(const uint32_t status_id) const {
    if (status_id < kDenseStatusIdMin || status_id > kDenseStatusIdMax) {
        return {};
    }
    const ModifierRecordWindow window =
        modifier_record_windows_[status_id - kDenseStatusIdMin];
    if (window.count == 0u) {
        return {};
    }
    return {modifier_record_ids_flat_.data() + window.offset,
            static_cast<size_t>(window.count)};
}

const StatusSkillDef *StatusSkillRegistry::Get(const uint32_t id) const {
    const auto it = defs_.find(id);
    return it == defs_.end() ? nullptr : &it->second;
}

bool StatusSkillRegistry::Contains(const uint32_t id) const {
    return defs_.find(id) != defs_.end();
}

float GetActiveStatusParam(const SkillStatusComponent &component,
                           const StatusFlags flag, const std::string &key,
                           const float defaultValue) {
    const uint8_t count = component.ClampedCount();
    for (uint8_t i = 0; i < count; ++i) {
        const auto &inst = component.instances[i];
        if (inst.stacks <= 0 || !inst.HasFlag(flag)) {
            continue;
        }
        const auto *def = StatusSkillRegistry::Get().Get(inst.status_skill_id);
        if (def == nullptr) {
            continue;
        }
        return def->GetParam(key, defaultValue);
    }
    return defaultValue;
}

} // namespace NoMoreDay
