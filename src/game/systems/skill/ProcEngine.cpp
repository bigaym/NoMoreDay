#include "game/systems/skill/ProcEngine.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "core/logging/Logger.hpp"
#include "core/math/ThreadSafeRandom.hpp"
#include <tracy/Tracy.hpp>
#include <array>
#include <algorithm>
#include <cmath>

namespace NoMoreDay {

namespace {

constexpr size_t kMaxPendingActions = 8;

// 阶段二动作数据：不保存 TriggerRuleComponent/规则指针，避免回调期间组件重分配导致 UAF。
struct PendingAction {
    TriggerActionKind action_kind = TriggerActionKind::CastSkill;
    TriggerSourceKind source_kind = TriggerSourceKind::SkillSpec;
    uint32_t source_id = 0;
    uint32_t rule_id = 0;

    uint32_t skill_id = 0;
    TriggerTargetPolicy target_mode = TriggerTargetPolicy::Victim;
    entt::entity target_entity = entt::null;
    Vector2 target_pos{0.0f, 0.0f};
    uint8_t depth = 0;
    float effectiveness = 1.0f;
    float internal_cooldown = 0.0f;

    uint32_t required_status_skill_id = 0;
    int16_t required_min_stacks = 0;
    bool consume_status_stacks = false;

    uint32_t target_status_skill_id = 0;
    int16_t status_stack_delta = 0;
    float status_duration_override = 0.0f;
    uint8_t ailment_type = 0;
    uint8_t ailment_stacks = 0;
    float restore_hp_pct = 0.0f;
    float restore_mana_flat = 0.0f;
    float restore_mana_pct = 0.0f;
    float restore_barrier_flat = 0.0f;
    // 按触发事件数值（如拾取金币量）的百分比转化为护盾
    float restore_barrier_pct_of_event = 0.0f;
    // 护盾存在时限（秒），0 表示不设时限
    float barrier_duration = 0.0f;
    float restore_blade_pct = 0.0f;
    int16_t gain_blade_stacks = 0;
    float event_value = 0.0f;
    // 触发事件携带的技能 ID（3052 回响用于复刻同技能）
    uint32_t event_skill_id = 0;
    uint32_t cooldown_refund_skill_id = 0;
    float cooldown_refund_amount = 0.0f;
};

entt::entity ResolveStatusTarget(entt::registry& reg,
                                 const PendingAction& act,
                                 entt::entity listener) {
    return reg.valid(act.target_entity) ? act.target_entity : listener;
}

void ApplyCooldownRefund(entt::registry& reg, entt::entity listener,
                         const PendingAction& act) {
    const uint32_t refund_skill_id = act.cooldown_refund_skill_id;
    if (act.cooldown_refund_amount <= 0.0f) {
        return;
    }
    // refund_skill_id == 0 表示"全技能冷却返还"，供 1028 回光等词缀使用。
    if (auto* active = reg.try_get<ActiveSkillsComponent>(listener)) {
        for (auto& slot : active->slots) {
            if ((refund_skill_id == 0 || slot.id == refund_skill_id) &&
                slot.cooldown > 0.0f) {
                slot.cooldown = std::max(
                    0.0f, slot.cooldown - act.cooldown_refund_amount);
            }
        }
    }
}

// 仅在预算放行后提交规则 ICD；长冷却同时写入持久化组件。
// 持久化 key 与规则来源一致：(source_kind, source_id, entry_id = rule_id)。
void CommitRuleCooldown(entt::registry& reg, entt::entity listener,
                        const PendingAction& act) {
    auto* comp = reg.try_get<TriggerRuleComponent>(listener);
    if (comp == nullptr) {
        return;
    }
    for (uint8_t i = 0; i < comp->rule_count; ++i) {
        auto& rule = comp->rules[i];
        if (rule.source_kind == act.source_kind &&
            rule.source_id == act.source_id && rule.rule_id == act.rule_id) {
            rule.current_cooldown = act.internal_cooldown;
            if (act.internal_cooldown > kPersistentCooldownThreshold) {
                PersistentCooldownService::SetCooldown(
                    reg, listener, act.source_kind, act.source_id, act.rule_id,
                    act.internal_cooldown);
            }
            return;
        }
    }
}

bool ActionNeedsBudget(const PendingAction& act) {
    // 所有 CastSkill 都必须经过触发预算校验（含 skill_id==0 的纯冷却返还组合），
    // 防止低预算下通过零技能 CastSkill 绕过预算与后续连锁限制。
    if (act.action_kind == TriggerActionKind::CastSkill ||
        act.action_kind == TriggerActionKind::RefundCooldown) {
        return true;
    }
    return act.action_kind == TriggerActionKind::ApplyAilment;
}

ProcBudgetType BudgetTypeForAction(const PendingAction& act) {
    return act.action_kind == TriggerActionKind::ApplyAilment
               ? ProcBudgetType::AilmentProc
               : ProcBudgetType::TriggerProc;
}

bool ValidateAction(const PendingAction& act) {
    switch (act.action_kind) {
    case TriggerActionKind::CastSkill:
        if (act.skill_id == 0 &&
            (act.cooldown_refund_skill_id == 0 ||
             act.cooldown_refund_amount <= 0.0f)) {
            LOG_WARN("ProcEngine: CastSkill rule {} has no skill_id or refund",
                     act.rule_id);
            return false;
        }
        // 零技能 CastSkill 仅允许作为冷却返还的载体，且同样需要预算校验。
        return act.depth <= kMaxProcTriggerDepth;
    case TriggerActionKind::ApplyStatusSkill:
    case TriggerActionKind::RemoveStatusSkill:
        if (!SkillStatusService::IsValidStatusSkillId(act.target_status_skill_id)) {
            LOG_WARN("ProcEngine: invalid status_skill_id {} for rule {}",
                     act.target_status_skill_id, act.rule_id);
            return false;
        }
        return true;
    case TriggerActionKind::ModifyStatusStacks:
        if (!SkillStatusService::IsValidStatusSkillId(act.target_status_skill_id) ||
            act.status_stack_delta == 0) {
            LOG_WARN("ProcEngine: invalid ModifyStatusStacks for rule {}",
                     act.rule_id);
            return false;
        }
        return true;
    case TriggerActionKind::ApplyAilment: {
        const uint8_t ailment = act.ailment_type;
        if (ailment == static_cast<uint8_t>(AilmentType::None) ||
            ailment >= static_cast<uint8_t>(AilmentType::Count)) {
            LOG_WARN("ProcEngine: invalid ailment_type {} for rule {}",
                     act.ailment_type, act.rule_id);
            return false;
        }
        return true;
    }
    case TriggerActionKind::RestoreResourceOrShield:
        return act.restore_hp_pct > 0.0f || act.restore_mana_flat > 0.0f ||
               act.restore_mana_pct > 0.0f ||
               act.restore_barrier_flat > 0.0f ||
               act.restore_barrier_pct_of_event > 0.0f ||
               act.restore_blade_pct > 0.0f;
    case TriggerActionKind::GainBladeIntent:
        return act.gain_blade_stacks > 0;
    case TriggerActionKind::RefundCooldown:
        // 技能 id 为 0 表示全技能返还，仅要求返还量有效。
        return act.cooldown_refund_amount > 0.0f;
    case TriggerActionKind::InterceptLethal:
        // P1-3 消费致死拦截数据；通用事件派发不执行该动作。
        return false;
    case TriggerActionKind::SpawnShadowClone:
        // 3050 影分身：伤害系数与存活时长由规则的 effectiveness/时长字段提供。
        return act.effectiveness > 0.0f;
    case TriggerActionKind::ReplaySkill:
        // 3052 回响：必须携带可复刻的触发事件技能。
        if (act.event_skill_id == 0) {
            LOG_WARN("ProcEngine: ReplaySkill rule {} has no event skill",
                     act.rule_id);
            return false;
        }
        return true;
    default:
        LOG_WARN("ProcEngine: unknown TriggerActionKind {} on rule {}",
                 static_cast<uint32_t>(act.action_kind), act.rule_id);
        return false;
    }
}

void ExecuteAction(entt::registry& reg, entt::entity listener,
                   const PendingAction& act) {
    switch (act.action_kind) {
    case TriggerActionKind::CastSkill:
        // 旧规则可能同时配置冷却返还与派生施法，保持两段顺序。
        ApplyCooldownRefund(reg, listener, act);
        if (act.skill_id != 0) {
            SkillSystem::TriggerCast(reg, listener, act.skill_id,
                                     act.target_entity, act.target_pos,
                                     act.depth, act.effectiveness);
        }
        break;
    case TriggerActionKind::ApplyStatusSkill: {
        const entt::entity target = ResolveStatusTarget(reg, act, listener);
        SkillStatusApplyParams params;
        params.status_skill_id = act.target_status_skill_id;
        params.source_kind = act.source_kind;
        params.source_id = act.source_id;
        params.caster = listener;
        params.stacks = act.status_stack_delta > 0 ? act.status_stack_delta : 1;
        params.max_stacks = std::max<int16_t>(params.stacks, 1);
        if (act.status_duration_override > 0.0f) {
            params.duration = act.status_duration_override;
            params.remaining = act.status_duration_override;
        } else if (act.status_duration_override < 0.0f) {
            params.duration = -1.0f;
            params.remaining = -1.0f;
        }
        params.stack_policy = act.status_stack_delta > 0
                                  ? StatusStackPolicy::AddStackAndRefresh
                                  : StatusStackPolicy::RefreshOnly;
        if (const auto *def =
                StatusSkillRegistry::Get().Get(params.status_skill_id)) {
            params.status_flags = def->status_flags;
            if (def->max_stacks > params.max_stacks) {
                params.max_stacks = def->max_stacks;
            }
        }
        SkillStatusService::ApplyStatus(reg, target, params);
        break;
    }
    case TriggerActionKind::RemoveStatusSkill: {
        const entt::entity target = ResolveStatusTarget(reg, act, listener);
        SkillStatusService::RemoveById(reg, target, act.target_status_skill_id);
        break;
    }
    case TriggerActionKind::ModifyStatusStacks: {
        const entt::entity target = ResolveStatusTarget(reg, act, listener);
        SkillStatusService::ModifyStacks(reg, target, act.target_status_skill_id,
                                         act.status_stack_delta);
        break;
    }
    case TriggerActionKind::ApplyAilment: {
        const entt::entity target = ResolveStatusTarget(reg, act, listener);
        AilmentApplyRequest request;
        request.ailment = static_cast<AilmentType>(act.ailment_type);
        request.source = listener;
        request.duration = act.status_duration_override > 0.0f
                               ? act.status_duration_override
                               : 0.0f;
        request.stacks = act.ailment_stacks > 0 ? act.ailment_stacks : 1;
        request.source_skill_id = static_cast<int>(
            act.skill_id != 0 ? act.skill_id : act.source_id);
        // 透传触发链深度，供异常事件出口执行二次派生门禁。
        request.trigger_depth = act.depth;
        if (!ResolveAilmentApply(reg, target, request)) {
            LOG_WARN("ProcEngine: AilmentApplier rejected ailment {} on entity {}",
                     act.ailment_type, static_cast<uint32_t>(target));
        }
        break;
    }
    case TriggerActionKind::RestoreResourceOrShield: {
        const entt::entity target = ResolveStatusTarget(reg, act, listener);
        bool changed = false;
        if (act.restore_hp_pct > 0.0f) {
            if (auto* health = reg.try_get<HealthComponent>(target)) {
                if (health->max > 0.0f) {
                    const float restorable = health->max * act.restore_hp_pct;
                    const float next = std::min(health->max, health->current + restorable);
                    if (next != health->current) {
                        health->current = std::max(0.0f, next);
                        changed = true;
                    }
                }
            }
        }
        if (act.restore_mana_flat > 0.0f) {
            if (auto* stats = reg.try_get<CombatStats>(target)) {
                const float maxMana = stats->max_mana > 0.0f ? stats->max_mana : stats->mana + act.restore_mana_flat;
                const float next = std::min(maxMana, stats->mana + act.restore_mana_flat);
                if (next != stats->mana) {
                    stats->mana = std::max(0.0f, next);
                    changed = true;
                }
            }
        }
        // 按最大法力百分比回复，满值时不溢出；3032 生命之石药水联动使用。
        if (act.restore_mana_pct > 0.0f) {
            if (auto* stats = reg.try_get<CombatStats>(target)) {
                if (stats->max_mana > 0.0f) {
                    const float next = std::min(
                        stats->max_mana,
                        stats->mana + stats->max_mana * act.restore_mana_pct);
                    if (next != stats->mana) {
                        stats->mana = std::max(0.0f, next);
                        changed = true;
                    }
                }
            }
        }
        if (act.restore_blade_pct > 0.0f) {
            if (const auto* blade = reg.try_get<BladeResourceComponent>(target)) {
                if (blade->max > 0) {
                    const int gain = std::max(
                        1, static_cast<int>(std::lround(
                               static_cast<float>(blade->max) *
                               act.restore_blade_pct)));
                    if (systems::BladeResourceService::Gain(
                            reg, target, gain,
                            act.skill_id != 0 ? act.skill_id : act.source_id,
                            act.depth)) {
                        changed = true;
                    }
                }
            }
        }
        if (act.restore_barrier_flat > 0.0f ||
            (act.restore_barrier_pct_of_event > 0.0f && act.event_value > 0.0f)) {
            if (auto* stats = reg.try_get<CombatStats>(target)) {
                const float gain =
                    act.restore_barrier_flat +
                    act.event_value * act.restore_barrier_pct_of_event;
                if (gain > 0.0f) {
                    const float before = stats->barrier;
                    const float next = stats->barrier + gain;
                    stats->barrier = stats->max_barrier > 0.0f
                                         ? std::clamp(next, 0.0f, stats->max_barrier)
                                         : std::max(0.0f, next);
                    auto &barrier = reg.get_or_emplace<BarrierComponent>(target);
                    // 限时护盾：记录本次实际获得量与到期时间，到期由状态 Tick 扣除。
                    const float actual_gain = stats->barrier - before;
                    if (act.barrier_duration > 0.0f && actual_gain > 0.0f) {
                        barrier.timed_remaining =
                            std::max(barrier.timed_remaining, act.barrier_duration);
                        barrier.timed_amount += actual_gain;
                    }
                    changed = true;
                }
            }
        }
        if (changed) {
            (void)reg.get_or_emplace<StatsDirty>(target);
        }
        break;
    }
    case TriggerActionKind::RefundCooldown:
        ApplyCooldownRefund(reg, listener, act);
        break;
    case TriggerActionKind::InterceptLethal:
        break;
    case TriggerActionKind::GainBladeIntent: {
        if (act.gain_blade_stacks > 0) {
            const entt::entity target = ResolveStatusTarget(reg, act, listener);
            // 通过 BladeResourceService::Gain 统一处理上限钳制与 OnResourceGained 事件，
            // 确保 3026 的“获得剑意”不会绕开资源契约导致二次派生激增。
            (void)systems::BladeResourceService::Gain(
                reg, target, act.gain_blade_stacks,
                act.skill_id != 0 ? act.skill_id : act.source_id, act.depth);
        }
        break;
    }
    case TriggerActionKind::SpawnShadowClone: {
        // 3050 影分身：在监听者当前位置召唤复刻分身体，快照取其当前属性。
        Vector2 position{0.0f, 0.0f};
        if (const auto *pos = reg.try_get<Position>(listener)) {
            position = {pos->x, pos->y};
        }
        // 数据缺省时保底 3 秒，与状态定义保持一致。
        const float lifetime = act.status_duration_override > 0.0f
                                   ? act.status_duration_override
                                   : 3.0f;
        const entt::entity shadow = SkillSystem::SpawnShadowClone(
            reg, listener, position, act.effectiveness, lifetime);
        if (shadow == entt::null) {
            LOG_WARN("ProcEngine: SpawnShadowClone failed for rule {}",
                     act.rule_id);
        }
        break;
    }
    case TriggerActionKind::ReplaySkill:
        // 3052 回响：TriggerCast 不扣资源、不写技能槽冷却；
        // depth 由派发链 +1，配合收集阶段的深度门控阻止回响递归。
        (void)SkillSystem::TriggerCast(reg, listener, act.event_skill_id,
                                       act.target_entity, act.target_pos,
                                       act.depth, act.effectiveness);
        break;
    default:
        LOG_WARN("ProcEngine: unknown TriggerActionKind {} on rule {}",
                 static_cast<uint32_t>(act.action_kind), act.rule_id);
        break;
    }
}

} // namespace

void ProcEngine::DispatchEvent(entt::registry& reg, entt::entity listener, const CombatEvent& event) {
    ZoneScopedN("ProcEngine::DispatchEvent");
    if (!reg.valid(listener)) return;
    // 深度门禁：父层 trigger_depth >= 2 一律阻断派发，禁止继续派生。
    if (event.trigger_depth >= kMaxProcTriggerDepth) return;

    const uint8_t event_index = static_cast<uint8_t>(event.type);
    const uint8_t event_count = static_cast<uint8_t>(CombatEventType::Count);
    if (event_index >= event_count) return; // Count 哨值不作为普通事件派发

    std::array<PendingAction, kMaxPendingActions> pending_actions{};
    uint8_t action_count = 0;

    // 阶段一：在受控局部作用域内安全收集触发动作与目标信息
    {
        auto* triggerComp = reg.try_get<TriggerRuleComponent>(listener);
        if (!triggerComp || triggerComp->rule_count == 0) return;

        const uint32_t event_bit = 1u << event_index;
        // active_event_mask 仅统计 listen_event < Count 的规则位；
        // mask 为 0 或未置位该事件位都表示没有可响应规则，直接早退。
        if ((triggerComp->active_event_mask & event_bit) == 0u) {
            return;
        }

        for (uint8_t i = 0; i < triggerComp->rule_count; ++i) {
            auto& rule = triggerComp->rules[i];
            if (rule.listen_event != event.type || rule.current_cooldown > 0.0f) continue;
            // InterceptLethal 与 Count 哨值均不参与通用事件派发
            if (rule.action_kind == TriggerActionKind::InterceptLethal ||
                rule.listen_event == CombatEventType::Count) continue;
            // 3052 回响的深度门控：派生施放（depth>0）不再触发回响，避免递归。
            if (rule.action_kind == TriggerActionKind::ReplaySkill &&
                event.trigger_depth > 0) {
                continue;
            }
            // 需暴击的规则（如 335 巨剑裂空）仅接受暴击命中事件
            if (rule.requires_crit && !event.isCrit) continue;
            // 触发前置节点校验: 施法者必须在来源技能上点出指定节点才允许触发。
            // 来源技能默认取本次事件的技能（event.skill_id），可用
            // required_source_skill_id 显式指定。技能8 855 巨剑共鸣要求施法者
            // 已在技能3(灵剑决)点出 330 巨剑降临。
            if (rule.required_source_node_id != 0) {
                const uint32_t source_skill = (rule.required_source_skill_id != 0)
                                                  ? rule.required_source_skill_id
                                                  : event.skill_id;
                if (!SkillSystem::HasAllocatedNode(reg, listener, source_skill,
                                                   rule.required_source_node_id)) {
                    continue;
                }
            }
            // 击杀来源技能过滤: 0=任意来源 (如 714 寂灭仅接受 skill_id==7 的击杀)
            if (rule.required_skill_id != 0 && event.skill_id != rule.required_skill_id) continue;
            // 仅近战命中事件触发 (如技能9 935 逆命反噬)
            if (rule.requires_melee_hit && !HasTag(event.tags, Tag::Melee)) continue;
            // 触发前置窗口: 施法者需处于对应形态/子窗口 (如技能9 绝影形态/逆脉)
            if (rule.required_window != TriggerWindow::None) {
                const auto* pt = reg.try_get<PhantomTranceComponent>(listener);
                if (!pt || pt->remaining <= 0.0f) continue;
                // DeathSeal 窗口口径统一：与 BloodSea.cpp 的禁疗/窗口判定同源走
                // IsDeathSealActive，不再直接读 params.death_seal。按设计 §11.8
                // 确认的时序，该判定排除 ending 终结帧——终结帧不触发 DeathSeal 规则；
                // 此为预期时序，无行为变更。
                if (rule.required_window == TriggerWindow::DeathSeal &&
                    !IsDeathSealActive(*pt)) {
                    continue;
                }
            }
            if (rule.event_tag_filter != Tag::None && (event.tags & rule.event_tag_filter) != rule.event_tag_filter) continue;
            // 排除标签门控：事件携带任一禁止标签时跳过（如 3026 跳过剑意技能）。
            if (rule.event_tag_forbidden != Tag::None &&
                (event.tags & rule.event_tag_forbidden) != Tag::None) {
                continue;
            }

            // 状态前置条件: 施法者自身需持有指定状态且层数满足要求。
            if (rule.required_status_skill_id != 0) {
                if (rule.required_min_stacks > 0) {
                    if (SkillStatusService::GetStacks(reg, listener,
                                                      rule.required_status_skill_id) <
                        rule.required_min_stacks) {
                        continue;
                    }
                } else if (!SkillStatusService::HasStatus(
                               reg, listener, rule.required_status_skill_id)) {
                    continue;
                }
            }
            // 剑意满层门控：读监听者组件，避免依赖具体事件是否携带资源快照。
            if (rule.requires_resource_full) {
                const auto* blade = reg.try_get<BladeResourceComponent>(listener);
                if (blade == nullptr || blade->max <= 0 ||
                    blade->current < blade->max) {
                    continue;
                }
            }

            float real_chance = rule.base_chance;
            if (rule.use_proc_scaling && event.parent_skill_cd > 0.0f) {
                // 恐怖黎明自适应加权公式
                real_chance *= (1.0f + event.parent_skill_cd * 0.2f);
            }

            const float roll = (rule.base_chance >= 1.0f && !rule.use_proc_scaling)
                                   ? 0.0f
                                   : utils::ThreadSafeRandom::GetFloat01();
            if (roll <= real_chance) {
                if (action_count >= pending_actions.size()) {
                    // 满 8 条后告警并停止收集后续规则；未收集规则不写 ICD/冷却。
                    LOG_WARN("ProcEngine: pending_actions full ({}), stop collecting "
                             "for event {} on entity {}",
                             pending_actions.size(), event_index,
                             static_cast<uint32_t>(listener));
                    break;
                }

                const bool isDefensiveEvent =
                    (event.type == CombatEventType::OnTakeDamage ||
                     event.type == CombatEventType::OnDodge ||
                     event.type == CombatEventType::OnBlock ||
                     event.type == CombatEventType::OnReceiveAilment ||
                     event.type == CombatEventType::OnStun);

                const entt::entity attacker = isDefensiveEvent ? event.target : event.source;
                const entt::entity victim = isDefensiveEvent ? event.source : event.target;

                entt::entity resolved_target = entt::null;
                if (rule.target_mode == TriggerTargetPolicy::Self) {
                    resolved_target = listener;
                } else if (rule.target_mode == TriggerTargetPolicy::Attacker) {
                    resolved_target = attacker;
                } else { // Victim / GroundTarget
                    resolved_target = victim;
                }

                Vector2 resolved_pos{0.0f, 0.0f};
                if (reg.valid(resolved_target)) {
                    if (const auto* pos = reg.try_get<Position>(resolved_target)) {
                        resolved_pos = {pos->x, pos->y};
                    }
                } else if (const auto* listener_pos = reg.try_get<Position>(listener)) {
                    resolved_pos = {listener_pos->x, listener_pos->y};
                }

                PendingAction& act = pending_actions[action_count++];
                act.action_kind = rule.action_kind;
                act.source_kind = rule.source_kind;
                act.source_id = rule.source_id;
                act.rule_id = rule.rule_id;
                act.skill_id = rule.cast_skill_id;
                act.target_mode = rule.target_mode;
                act.target_entity = resolved_target;
                act.target_pos = resolved_pos;
                // 子事件/派生施法深度一律为父层深度 + 1。
                act.depth = static_cast<uint8_t>(event.trigger_depth + 1);
                act.effectiveness = rule.effectiveness;
                act.internal_cooldown = rule.internal_cooldown;
                act.required_status_skill_id = rule.required_status_skill_id;
                act.required_min_stacks = rule.required_min_stacks;
                act.consume_status_stacks = rule.consume_status_stacks;
                act.target_status_skill_id = rule.target_status_skill_id;
                act.status_stack_delta = rule.status_stack_delta;
                act.status_duration_override = rule.status_duration_override;
                act.ailment_type = rule.ailment_type;
                act.ailment_stacks = rule.ailment_stacks;
                act.restore_hp_pct = rule.restore_hp_pct;
                act.restore_mana_flat = rule.restore_mana_flat;
                act.restore_mana_pct = rule.restore_mana_pct;
                act.restore_barrier_flat = rule.restore_barrier_flat;
                act.restore_barrier_pct_of_event =
                    rule.restore_barrier_pct_of_event;
                act.barrier_duration = rule.barrier_duration;
                act.restore_blade_pct = rule.restore_blade_pct;
                act.gain_blade_stacks = rule.gain_blade_stacks;
                act.event_value = event.value;
                act.event_skill_id = event.skill_id;
                act.cooldown_refund_skill_id = rule.cooldown_refund_skill_id;
                act.cooldown_refund_amount = rule.cooldown_refund_amount;
            }
        }
    } // 此时 triggerComp 指针完全脱离生命周期，后续组件池重分配无任何 UAF 风险

    // 阶段二：预算校验 -> 写 ICD/持久化冷却 -> 消费状态层数 -> 执行动作
    for (uint8_t i = 0; i < action_count; ++i) {
        if (!reg.valid(listener)) break; // 施法者消亡立即中断
        const auto& act = pending_actions[i];

        // 派发深度门禁：超限动作不写冷却、不消耗状态、不触发返还或施法。
        if (act.depth > kMaxProcTriggerDepth) {
            continue;
        }
        if (!ValidateAction(act)) {
            continue;
        }

        if (ActionNeedsBudget(act)) {
            if (!ProcBudgetManager::Get().RequestProc(
                    listener, BudgetTypeForAction(act), 1.0f)) {
                // 预算拒绝: 不写 ICD、不消费状态层数、不执行动作。
                continue;
            }
        }

        CommitRuleCooldown(reg, listener, act);

        if (act.consume_status_stacks && act.required_status_skill_id != 0) {
            const int16_t amount =
                act.required_min_stacks > 0 ? act.required_min_stacks : 1;
            SkillStatusService::ConsumeStacks(reg, listener,
                                              act.required_status_skill_id,
                                              amount);
        }

        ExecuteAction(reg, listener, act);
    }
}

void ProcEngine::UpdateCooldowns(entt::registry& reg, float dt) {
    ZoneScopedN("ProcEngine::UpdateCooldowns");
    if (dt <= 0.0f) return;
    auto view = reg.view<TriggerRuleComponent>();
    for (auto entity : view) {
        auto& comp = view.get<TriggerRuleComponent>(entity);
        for (uint8_t i = 0; i < comp.rule_count; ++i) {
            if (comp.rules[i].current_cooldown > 0.0f) {
                comp.rules[i].current_cooldown = std::max(0.0f, comp.rules[i].current_cooldown - dt);
            }
        }
    }
}

} // namespace NoMoreDay
