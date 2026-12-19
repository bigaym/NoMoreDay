#pragma once
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/contracts/CombatEventTypes.hpp"

namespace NoMoreDay {

/**
 * @brief Helper to create common event types.
 */
namespace CombatEventFactory {

inline void SetDamagePayload(CombatEvent &evt, float reported_damage,
                             float final_applied_damage) {
    evt.value = reported_damage;
    evt.reported_damage = reported_damage;
    evt.final_applied_damage = final_applied_damage;
}

inline void SetDamagePayload(CombatEvent &evt, float damage) {
    SetDamagePayload(evt, damage, damage);
}

inline void SetFinalAppliedDamage(CombatEvent &evt, float final_applied_damage) {
    evt.final_applied_damage = final_applied_damage;
}

inline bool HasExplicitDamagePayload(const CombatEvent &evt) {
    return evt.reported_damage != 0.0f || evt.final_applied_damage != 0.0f;
}

inline float GetReportedDamage(const CombatEvent &evt) {
    if (HasExplicitDamagePayload(evt)) {
        return evt.reported_damage;
    }
    return evt.value;
}

inline float GetFinalAppliedDamage(const CombatEvent &evt) {
    if (HasExplicitDamagePayload(evt)) {
        return evt.final_applied_damage;
    }
    return evt.value;
}

inline void AttachSummonAttribution(CombatEvent &evt, entt::entity owner,
                                    entt::entity summon,
                                    uint32_t source_skill_id) {
    evt.summon_owner = owner;
    evt.summon_entity = summon;
    evt.summon_source_skill = source_skill_id;
}

// === Combat Core ===

inline CombatEvent CreateDealDamage(
    entt::entity attacker, entt::entity defender,
    uint32_t skill_id, Tag tags, float damage, bool is_crit,
    entt::entity source_entity = entt::null
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnDealDamage;
    evt.source = attacker;
    evt.target = defender;
    evt.skill_id = skill_id;
    evt.tags = tags;
    SetDamagePayload(evt, damage);
    evt.isCrit = is_crit;
    evt.source_entity = source_entity;
    return evt;
}

inline CombatEvent CreateTakeDamage(
    entt::entity defender, entt::entity attacker,
    uint32_t skill_id, Tag tags, float damage, bool is_crit
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnTakeDamage;
    evt.source = defender;
    evt.target = attacker;
    evt.skill_id = skill_id;
    evt.tags = tags;
    SetDamagePayload(evt, damage);
    evt.isCrit = is_crit;
    return evt;
}

inline CombatEvent CreateOnKill(
    entt::entity killer, entt::entity victim, float overkill = 0.0f,
    uint32_t skill_id = 0
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnKill;
    evt.source = killer;
    evt.target = victim;
    evt.value = overkill;
    evt.skill_id = skill_id; // 击杀来源技能ID (0=非技能/未知)，供 OnKill 规则按来源过滤
    return evt;
}

inline CombatEvent CreateOnCrit(
    entt::entity attacker, entt::entity defender,
    uint32_t skill_id, Tag tags, float damage
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnCrit;
    evt.source = attacker;
    evt.target = defender;
    evt.skill_id = skill_id;
    evt.tags = tags;
    SetDamagePayload(evt, damage);
    evt.isCrit = true;
    return evt;
}

inline CombatEvent CreateOnDodge(
    entt::entity dodger, entt::entity attacker, uint32_t skill_id = 0
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnDodge;
    evt.source = dodger;
    evt.target = attacker;
    evt.skill_id = skill_id;
    evt.isDodged = true;
    return evt;
}

inline CombatEvent CreateOnBlock(
    entt::entity blocker, entt::entity attacker,
    float blocked_damage, uint32_t skill_id = 0
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnBlock;
    evt.source = blocker;
    evt.target = attacker;
    evt.skill_id = skill_id;
    SetDamagePayload(evt, blocked_damage);
    evt.isBlocked = true;
    return evt;
}

inline CombatEvent CreateSkillHit(
    entt::entity attacker, entt::entity target,
    uint32_t skill_id, Tag tags, bool is_crit = false,
    uint64_t cast_id = 0
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnSkillHit;
    evt.source = attacker;
    evt.target = target;
    evt.skill_id = skill_id;
    evt.tags = tags;
    evt.isCrit = is_crit;
    evt.castId = cast_id;
    return evt;
}

inline CombatEvent CreateSkillCast(
    entt::entity caster, uint32_t skill_id, Tag tags, float mana_cost = 0.0f
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnSkillCast;
    evt.source = caster;
    evt.skill_id = skill_id;
    evt.tags = tags;
    evt.value = mana_cost;
    return evt;
}

inline CombatEvent CreateOnHeal(
    entt::entity target, entt::entity healer, float amount
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnHeal;
    evt.source = target;
    evt.target = healer;
    evt.value = amount;
    return evt;
}

// === Combat Extended ===

inline CombatEvent CreateOnOverkill(
    entt::entity killer, entt::entity victim,
    float overkill_damage, float total_damage
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnOverkill;
    evt.source = killer;
    evt.target = victim;
    evt.value = overkill_damage;
    evt.value2 = total_damage;
    return evt;
}

inline CombatEvent CreateMeleeHit(
    entt::entity attacker, entt::entity target,
    uint32_t skill_id, Tag tags, float damage, bool is_crit
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnMeleeHit;
    evt.source = attacker;
    evt.target = target;
    evt.skill_id = skill_id;
    evt.tags = tags;
    SetDamagePayload(evt, damage);
    evt.isCrit = is_crit;
    return evt;
}

inline CombatEvent CreateProjectileHit(
    entt::entity attacker, entt::entity target,
    uint32_t skill_id, Tag tags, float damage, bool is_crit,
    entt::entity projectile = entt::null
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnProjectileHit;
    evt.source = attacker;
    evt.target = target;
    evt.skill_id = skill_id;
    evt.tags = tags;
    SetDamagePayload(evt, damage);
    evt.isCrit = is_crit;
    evt.source_entity = projectile;
    return evt;
}

inline CombatEvent CreateAreaHit(
    entt::entity attacker, entt::entity target,
    uint32_t skill_id, Tag tags, float damage, bool is_crit
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnAreaHit;
    evt.source = attacker;
    evt.target = target;
    evt.skill_id = skill_id;
    evt.tags = tags;
    SetDamagePayload(evt, damage);
    evt.isCrit = is_crit;
    return evt;
}

// === Status Effects ===

inline CombatEvent CreateApplyAilment(
    entt::entity source, entt::entity target,
    AilmentType ailment, float duration = 0.0f
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnApplyAilment;
    evt.source = source;
    evt.target = target;
    evt.ailment = ailment;
    evt.value = duration;
    return evt;
}

inline CombatEvent CreateReceiveAilment(
    entt::entity target, entt::entity source, AilmentType ailment
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnReceiveAilment;
    evt.source = target;
    evt.target = source;
    evt.ailment = ailment;
    return evt;
}

inline CombatEvent CreateOnStun(
    entt::entity target, entt::entity stunner, float duration
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnStun;
    evt.source = target;
    evt.target = stunner;
    evt.ailment = AilmentType::Stun;
    evt.value = duration;
    return evt;
}

// === Resources ===

inline CombatEvent CreateOnLowHealth(
    entt::entity entity, float current_hp, float max_hp
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnLowHealth;
    evt.source = entity;
    evt.value = current_hp;
    evt.value2 = current_hp / max_hp; // percentage
    return evt;
}

inline CombatEvent CreateOnFullHealth(entt::entity entity, float max_hp) {
    CombatEvent evt;
    evt.type = CombatEventType::OnFullHealth;
    evt.source = entity;
    evt.value = max_hp;
    evt.value2 = 1.0f;
    return evt;
}

inline CombatEvent CreateOnManaSpent(
    entt::entity entity, uint32_t skill_id, float amount
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnManaSpent;
    evt.source = entity;
    evt.skill_id = skill_id;
    evt.value = amount;
    return evt;
}

inline CombatEvent CreateOnUsePotion(
    entt::entity entity, uint32_t potion_type, float amount
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnUsePotion;
    evt.source = entity;
    evt.skill_id = potion_type; // reuse skill_id for potion type
    evt.value = amount;
    return evt;
}

// === Skills ===

inline CombatEvent CreateChannelTick(
    entt::entity caster, uint32_t skill_id, Tag tags, int tick_count
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnChannelTick;
    evt.source = caster;
    evt.skill_id = skill_id;
    evt.tags = tags;
    evt.value = (float)tick_count;
    return evt;
}

inline CombatEvent CreateChannelEnd(
    entt::entity caster, uint32_t skill_id, Tag tags, float total_duration
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnChannelEnd;
    evt.source = caster;
    evt.skill_id = skill_id;
    evt.tags = tags;
    evt.value = total_duration;
    return evt;
}

inline CombatEvent CreateOnDash(
    entt::entity entity, uint32_t skill_id, float distance
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnDash;
    evt.source = entity;
    evt.skill_id = skill_id;
    evt.value = distance;
    return evt;
}

inline CombatEvent CreateResourceConsumed(
    entt::entity entity, Tag resource_tag, float amount, uint32_t skill_id = 0
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnResourceConsumed;
    evt.source = entity;
    evt.tags = resource_tag;
    evt.value = amount;
    evt.skill_id = skill_id;
    return evt;
}

// 资源获得：value=本次实际增量，value2=当前值；为免扩大热路径事件结构，
// 上限复用 reported_damage 字段承载（该字段仅在伤害事件 handler 中解读）。
inline CombatEvent CreateResourceGained(
    entt::entity entity, Tag resource_tag, float amount, float current_value,
    float max_value, uint8_t trigger_depth = 0
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnResourceGained;
    evt.source = entity;
    evt.tags = resource_tag;
    evt.value = amount;
    evt.value2 = current_value;
    evt.reported_damage = max_value;
    // 获得事件同样携带派发深度，供后续触发链累加；默认 0 保持既有调用语义。
    evt.trigger_depth = trigger_depth;
    return evt;
}

inline CombatEvent CreateMoveDistance(
    entt::entity entity, float distance
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnMoveDistance;
    evt.source = entity;
    evt.value = distance;
    return evt;
}

inline CombatEvent CreateGoldPickup(
    entt::entity entity, float amount
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnGoldPickup;
    evt.source = entity;
    evt.value = amount;
    return evt;
}

// === Minions ===

inline CombatEvent CreateOnSummon(
    entt::entity owner, entt::entity minion, uint32_t skill_id
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnSummon;
    evt.source = owner;
    evt.minion = minion;
    evt.skill_id = skill_id;
    return evt;
}

inline CombatEvent CreateMinionDeath(
    entt::entity owner, entt::entity minion, entt::entity killer = entt::null
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnMinionDeath;
    evt.source = owner;
    evt.target = killer;
    evt.minion = minion;
    return evt;
}

inline CombatEvent CreateMinionHit(
    entt::entity owner, entt::entity minion,
    entt::entity target, float damage, bool is_crit
) {
    CombatEvent evt;
    evt.type = CombatEventType::OnMinionHit;
    evt.source = owner;
    evt.target = target;
    evt.minion = minion;
    SetDamagePayload(evt, damage);
    evt.isCrit = is_crit;
    return evt;
}

} // namespace CombatEventFactory

} // namespace NoMoreDay
