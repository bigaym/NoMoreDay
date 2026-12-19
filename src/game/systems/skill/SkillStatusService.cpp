#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/skill/SkillStatusService.hpp"

#include "core/logging/Logger.hpp"
#include "game/foundation/components/ActiveMechanismComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/ElementalHarmonyComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/foundation/components/CapabilityDirtyComponent.hpp"

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <array>

namespace NoMoreDay {
namespace {

void MarkStatsDirty(entt::registry &registry, const entt::entity target) {
    if (registry.valid(target)) {
        registry.get_or_emplace<StatsDirty>(target);
    }
}

// 状态增减会改变实体能力装配结果（UMR 状态修正记录），需触发能力重建。
void MarkCapabilityDirty(entt::registry &registry, const entt::entity target) {
    if (registry.valid(target)) {
        registry.get_or_emplace<CapabilityDirtyComponent>(target);
    }
}

// 判断实体是否仍持有指定状态的活跃实例（用于同 ID 多实例的过期去重）。
bool HasActiveInstance(const SkillStatusComponent *component,
                       const uint32_t status_skill_id) {
    if (component == nullptr) {
        return false;
    }
    for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
        const auto &inst = component->instances[i];
        if (inst.status_skill_id == status_skill_id && inst.stacks > 0) {
            return true;
        }
    }
    return false;
}

int16_t NormalizeMaxStacks(const int16_t max_stacks) {
    return max_stacks > 0 ? max_stacks : static_cast<int16_t>(1);
}

int16_t NormalizeInitialStacks(const int16_t stacks, const int16_t max_stacks) {
    const int16_t clamped = stacks > 0 ? stacks : static_cast<int16_t>(1);
    return std::min(clamped, max_stacks);
}

SkillStatusInstance BuildIncomingInstance(const SkillStatusApplyParams &params) {
    SkillStatusInstance inst;
    inst.status_skill_id = params.status_skill_id;
    inst.source_kind = params.source_kind;
    inst.source_id = params.source_id;
    inst.caster = params.caster;
    inst.max_stacks = NormalizeMaxStacks(params.max_stacks);
    inst.stacks = NormalizeInitialStacks(params.stacks, inst.max_stacks);
    inst.duration = params.duration;
    if (params.duration < 0.0f) {
        // 常驻状态 remaining 与 duration 同步为负哨兵值。
        inst.remaining = params.duration;
    } else {
        inst.remaining = params.remaining >= 0.0f ? params.remaining : params.duration;
    }
    inst.status_flags = params.status_flags;
    inst.stack_policy = params.stack_policy;
    return inst;
}

void CopyRefreshMetadata(SkillStatusInstance &existing,
                         const SkillStatusInstance &incoming) {
    existing.source_kind = incoming.source_kind;
    existing.source_id = incoming.source_id;
    existing.caster = incoming.caster;
    existing.status_flags = incoming.status_flags;
    existing.stack_policy = incoming.stack_policy;
}

bool IsStronger(const SkillStatusInstance &incoming,
                const SkillStatusInstance &existing) {
    if (incoming.stacks != existing.stacks) {
        return incoming.stacks > existing.stacks;
    }
    if (incoming.max_stacks != existing.max_stacks) {
        return incoming.max_stacks > existing.max_stacks;
    }
    const bool incoming_permanent = incoming.duration < 0.0f;
    const bool existing_permanent = existing.duration < 0.0f;
    if (incoming_permanent != existing_permanent) {
        return incoming_permanent;
    }
    if (!incoming_permanent) {
        return incoming.duration > existing.duration;
    }
    return false;
}

SkillStatusInstance *FindApplyMatch(SkillStatusComponent &component,
                                    const SkillStatusInstance &incoming) {
    if (incoming.stack_policy == StatusStackPolicy::IndependentBySource) {
        return component.FindBySource(incoming.status_skill_id,
                                      incoming.source_kind, incoming.source_id,
                                      incoming.caster);
    }
    return component.FindById(incoming.status_skill_id);
}

void ApplyToExisting(SkillStatusInstance &existing,
                     const SkillStatusInstance &incoming,
                     const StatusStackPolicy policy) {
    switch (policy) {
    case StatusStackPolicy::RefreshOnly:
        CopyRefreshMetadata(existing, incoming);
        existing.max_stacks = incoming.max_stacks;
        existing.stacks =
            std::min(existing.stacks, existing.max_stacks);
        existing.duration = incoming.duration;
        existing.remaining = incoming.remaining;
        break;
    case StatusStackPolicy::AddStackAndRefresh: {
        CopyRefreshMetadata(existing, incoming);
        existing.max_stacks = incoming.max_stacks;
        const int32_t combined =
            static_cast<int32_t>(existing.stacks) +
            static_cast<int32_t>(incoming.stacks);
        existing.stacks = static_cast<int16_t>(
            std::min<int32_t>(combined, existing.max_stacks));
        existing.duration = incoming.duration;
        existing.remaining = incoming.remaining;
        break;
    }
    case StatusStackPolicy::IndependentBySource: {
        CopyRefreshMetadata(existing, incoming);
        existing.max_stacks = incoming.max_stacks;
        existing.stacks = static_cast<int16_t>(std::min<int16_t>(
            std::max<int16_t>(existing.stacks, incoming.stacks),
            existing.max_stacks));
        existing.duration = incoming.duration;
        existing.remaining = incoming.remaining;
        break;
    }
    case StatusStackPolicy::ReplaceIfStronger:
        // 仅在调用方确认更强后整体替换。
        existing = incoming;
        break;
    }
}

uint32_t RemoveMatching(SkillStatusComponent &component,
                        const uint32_t status_skill_id,
                        const bool filter_by_source,
                        const TriggerSourceKind source_kind,
                        const uint32_t source_id) {
    uint32_t removed = 0;
    uint8_t i = 0;
    uint8_t n = component.ClampedCount();
    while (i < n) {
        const auto &inst = component.instances[i];
        const bool id_matches = inst.status_skill_id == status_skill_id;
        const bool source_matches =
            !filter_by_source ||
            (inst.source_kind == source_kind && inst.source_id == source_id);
        if (id_matches && source_matches) {
            component.RemoveAt(i);
            --n;
            ++removed;
            continue;
        }
        ++i;
    }
    return removed;
}

} // namespace

bool SkillStatusService::ApplyStatus(entt::registry &registry,
                                     const entt::entity target,
                                     const SkillStatusApplyParams &params) {
    if (!registry.valid(target)) {
        return false;
    }
    if (!IsValidStatusSkillId(params.status_skill_id)) {
        LOG_WARN("SkillStatusService: invalid status_skill_id {} for entity {}",
                 params.status_skill_id, static_cast<uint32_t>(target));
        return false;
    }

    SkillStatusInstance incoming = BuildIncomingInstance(params);
    auto *component = registry.try_get<SkillStatusComponent>(target);
    if (component == nullptr) {
        component = &registry.emplace<SkillStatusComponent>(target);
    }

    SkillStatusInstance *existing = FindApplyMatch(*component, incoming);
    if (existing != nullptr) {
        if (incoming.stack_policy == StatusStackPolicy::ReplaceIfStronger &&
            !IsStronger(incoming, *existing)) {
            return false;
        }
        const int16_t old_stacks = existing->stacks;
        const TriggerSourceKind old_source_kind = existing->source_kind;
        const uint32_t old_source_id = existing->source_id;
        ApplyToExisting(*existing, incoming, incoming.stack_policy);
        if (existing->stacks != old_stacks ||
            existing->source_kind != old_source_kind ||
            existing->source_id != old_source_id) {
            MarkCapabilityDirty(registry, target);
        }
        MarkStatsDirty(registry, target);
        return true;
    }

    const uint8_t current_count = component->ClampedCount();
    if (current_count >= SkillStatusComponent::kMaxStatuses) {
        LOG_WARN("SkillStatusService: status slot full ({}), reject entity {} "
                 "status_skill_id {}",
                 current_count, static_cast<uint32_t>(target),
                 params.status_skill_id);
        return false;
    }

    component->instances[current_count] = incoming;
    component->count = static_cast<uint8_t>(current_count + 1);
    MarkCapabilityDirty(registry, target);
    MarkStatsDirty(registry, target);
    return true;
}

bool SkillStatusService::ModifyStacks(entt::registry &registry,
                                      const entt::entity target,
                                      const uint32_t status_skill_id,
                                      const int16_t delta) {
    if (!registry.valid(target) || delta == 0) {
        return false;
    }
    auto *component = registry.try_get<SkillStatusComponent>(target);
    if (component == nullptr) {
        return false;
    }

    // 非独立策略通常只有一个实例；独立策略按槽位顺序处理首个匹配项。
    for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
        auto &inst = component->instances[i];
        if (inst.status_skill_id != status_skill_id) {
            continue;
        }
        const int32_t max_stacks =
            inst.max_stacks > 0 ? inst.max_stacks : static_cast<int32_t>(1);
        const int32_t next =
            std::clamp<int32_t>(static_cast<int32_t>(inst.stacks) + delta, 0,
                                max_stacks);
        if (next == inst.stacks) {
            return false;
        }
        if (next <= 0) {
            component->RemoveAt(i);
        } else {
            inst.stacks = static_cast<int16_t>(next);
        }
        // 叠层/移除都会影响能力装配（状态触发规则与 UMR 状态记录）。
        MarkCapabilityDirty(registry, target);
        MarkStatsDirty(registry, target);
        return true;
    }
    return false;
}

bool SkillStatusService::ConsumeStacks(entt::registry &registry,
                                       const entt::entity target,
                                       const uint32_t status_skill_id,
                                       const int16_t amount) {
    if (amount <= 0) {
        return true;
    }
    if (!registry.valid(target)) {
        return false;
    }
    auto *component = registry.try_get<SkillStatusComponent>(target);
    if (component == nullptr) {
        return false;
    }

    int32_t total = 0;
    for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
        if (component->instances[i].status_skill_id == status_skill_id) {
            total += component->instances[i].stacks;
        }
    }
    if (total < amount) {
        return false;
    }

    int16_t remaining_to_consume = amount;
    bool removed_any = false;
    bool stacks_changed = false;
    uint8_t i = 0;
    uint8_t n = component->ClampedCount();
    while (i < n && remaining_to_consume > 0) {
        auto &inst = component->instances[i];
        if (inst.status_skill_id != status_skill_id) {
            ++i;
            continue;
        }
        const int16_t take =
            std::min<int16_t>(inst.stacks, remaining_to_consume);
        inst.stacks = static_cast<int16_t>(inst.stacks - take);
        remaining_to_consume = static_cast<int16_t>(remaining_to_consume - take);
        stacks_changed = stacks_changed || take > 0;
        if (inst.stacks <= 0) {
            component->RemoveAt(i);
            removed_any = true;
            --n;
            continue;
        }
        ++i;
    }
    if (removed_any || stacks_changed) {
        MarkCapabilityDirty(registry, target);
    }
    MarkStatsDirty(registry, target);
    return true;
}

bool SkillStatusService::RemoveById(entt::registry &registry,
                                    const entt::entity target,
                                    const uint32_t status_skill_id) {
    if (!registry.valid(target)) {
        return false;
    }
    auto *component = registry.try_get<SkillStatusComponent>(target);
    if (component == nullptr) {
        return false;
    }
    const uint32_t removed =
        RemoveMatching(*component, status_skill_id, false,
                       TriggerSourceKind::None, 0);
    if (removed == 0) {
        return false;
    }
    MarkCapabilityDirty(registry, target);
    MarkStatsDirty(registry, target);
    return true;
}

bool SkillStatusService::RemoveBySource(entt::registry &registry,
                                        const entt::entity target,
                                        const TriggerSourceKind source_kind,
                                        const uint32_t source_id) {
    if (!registry.valid(target)) {
        return false;
    }
    auto *component = registry.try_get<SkillStatusComponent>(target);
    if (component == nullptr) {
        return false;
    }
    uint32_t removed = 0;
    uint8_t i = 0;
    uint8_t n = component->ClampedCount();
    while (i < n) {
        const auto &inst = component->instances[i];
        if (inst.source_kind == source_kind && inst.source_id == source_id) {
            component->RemoveAt(i);
            --n;
            ++removed;
            continue;
        }
        ++i;
    }
    if (removed == 0) {
        return false;
    }
    MarkCapabilityDirty(registry, target);
    MarkStatsDirty(registry, target);
    return true;
}

int32_t SkillStatusService::GetStacks(const entt::registry &registry,
                                      const entt::entity target,
                                      const uint32_t status_skill_id) {
    if (!registry.valid(target)) {
        return 0;
    }
    const auto *component = registry.try_get<SkillStatusComponent>(target);
    if (component == nullptr) {
        return 0;
    }
    int32_t total = 0;
    for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
        const auto &inst = component->instances[i];
        if (inst.status_skill_id == status_skill_id) {
            total += inst.stacks;
        }
    }
    return total;
}

bool SkillStatusService::HasStatus(const entt::registry &registry,
                                   const entt::entity target,
                                   const uint32_t status_skill_id) {
    if (!registry.valid(target)) {
        return false;
    }
    const auto *component = registry.try_get<SkillStatusComponent>(target);
    if (component == nullptr) {
        return false;
    }
    for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
        const auto &inst = component->instances[i];
        if (inst.status_skill_id == status_skill_id && inst.stacks > 0) {
            return true;
        }
    }
    return false;
}

void SkillStatusService::AtomicCleanupStatus(entt::registry &registry,
                                            const entt::entity target,
                                            const uint32_t status_skill_id) {
    if (!registry.valid(target)) {
        return;
    }
    if (auto *component = registry.try_get<SkillStatusComponent>(target)) {
        // 按设计语义清除该状态的残留实例（任意来源）。
        const uint32_t removed =
            RemoveMatching(*component, status_skill_id, false,
                           TriggerSourceKind::None, 0);
        if (removed > 0) {
            MarkCapabilityDirty(registry, target);
            LOG_DEBUG("SkillStatusService: cleanup removed {} status instance(s) "
                      "id {} from entity {}",
                      removed, status_skill_id,
                      static_cast<uint32_t>(target));
        }
    }
    if (auto *rules = registry.try_get<TriggerRuleComponent>(target)) {
        if (rules->RemoveBySource(TriggerSourceKind::StatusSkill,
                                  status_skill_id)) {
            LOG_DEBUG("SkillStatusService: cleanup removed status-sourced "
                      "trigger rules for id {} on entity {}",
                      status_skill_id, static_cast<uint32_t>(target));
        }
    }
    // 状态失效时同步清理该状态携带的被动机制，避免孤儿机制继续计时。
    if (auto *mechanisms = registry.try_get<ActiveMechanismComponent>(target)) {
        if (mechanisms->RemoveBySource(TriggerSourceKind::StatusSkill,
                                       status_skill_id)) {
            LOG_DEBUG("SkillStatusService: cleanup removed status-sourced "
                      "mechanisms for id {} on entity {}",
                      status_skill_id, static_cast<uint32_t>(target));
        }
    }
    MarkStatsDirty(registry, target);
}

void SkillStatusService::RecordElementalHarmonyCast(entt::registry &registry,
                                                    const entt::entity caster,
                                                    const Tag tags) {
    if (!registry.valid(caster)) {
        return;
    }
    const auto *statuses = registry.try_get<SkillStatusComponent>(caster);
    if (statuses == nullptr) {
        return;
    }

    // 只有持有 3040 时才记录本次施放元素；状态到期后旧记录不会再提供增益。
    bool harmony_active = false;
    for (uint8_t i = 0; i < statuses->ClampedCount(); ++i) {
        const auto &inst = statuses->instances[i];
        if (inst.stacks <= 0) {
            continue;
        }
        const auto *def = StatusSkillRegistry::Get().Get(inst.status_skill_id);
        if (inst.HasFlag(StatusFlags::ElementalHarmony) ||
            (def != nullptr &&
             HasStatusFlag(def->status_flags, StatusFlags::ElementalHarmony))) {
            harmony_active = true;
            break;
        }
    }
    if (!harmony_active) {
        return;
    }

    const uint32_t element_bit = ElementalHarmonyElementBitFromTags(tags);
    if (element_bit == 0) {
        return;
    }
    auto &harmony = registry.get_or_emplace<ElementalHarmonyComponent>(caster);
    harmony.element_bit = element_bit;
    // 每次施放固定刷新为 5 秒，不累加持续时间。
    harmony.remaining = kElementalHarmonyDuration;
}

void SkillStatusService::Tick(entt::registry &registry, const float dt) {
    ZoneScopedN("SkillStatus::Tick");
    // 非正时间步（含 NaN）不推进生命周期，避免无意义写入。
    if (!(dt > 0.0f)) {
        return;
    }

    // 固定容量缓冲：状态 Tick 热路径零堆分配；极端超限时记录告警并防御性丢弃。
    constexpr uint32_t kMaxPendingEvents = 256;
    constexpr uint32_t kMaxOverflowEvents = 128;
    constexpr uint32_t kMaxDirtyEntities = 256;

    struct PendingStatusEvent {
        entt::entity entity = entt::null;
        uint32_t status_id = 0;
        uint32_t expire_skill_id = 0;
    };
    std::array<PendingStatusEvent, kMaxPendingEvents> pending{};
    uint32_t pending_count = 0;
    std::array<PendingStatusEvent, kMaxOverflowEvents> overflow_pending{};
    uint32_t overflow_count = 0;
    std::array<entt::entity, kMaxDirtyEntities> dirty_entities{};
    uint32_t dirty_count = 0;
    bool dirty_overflow = false;
    bool event_dropped = false;

    // 同 (实体, 状态 ID) 在单帧内只应产生一次到期事件，避免多实例重复/提前触发。
    auto has_pending_event = [&](const entt::entity entity,
                                 const uint32_t status_id) {
        for (uint32_t i = 0; i < pending_count; ++i) {
            if (pending[i].entity == entity &&
                pending[i].status_id == status_id) {
                return true;
            }
        }
        for (uint32_t i = 0; i < overflow_count; ++i) {
            if (overflow_pending[i].entity == entity &&
                overflow_pending[i].status_id == status_id) {
                return true;
            }
        }
        return false;
    };

    auto enqueue_event = [&](const entt::entity entity,
                             const uint32_t status_id) {
        if (has_pending_event(entity, status_id)) {
            return;
        }
        PendingStatusEvent evt;
        evt.entity = entity;
        evt.status_id = status_id;
        const auto *def = StatusSkillRegistry::Get().Get(status_id);
        evt.expire_skill_id = def != nullptr ? def->on_expire_skill_id : 0u;
        if (pending_count < pending.size()) {
            pending[pending_count++] = evt;
        } else if (overflow_count < overflow_pending.size()) {
            overflow_pending[overflow_count++] = evt;
        } else {
            event_dropped = true;
        }
    };

    // Phase A 附加：元素谐振 5 秒窗口独立倒计时，过期后不再提供异元素增伤。
    {
        auto harmony_view = registry.view<ElementalHarmonyComponent>();
        for (const auto entity : harmony_view) {
            auto &harmony = harmony_view.get<ElementalHarmonyComponent>(entity);
            if (harmony.remaining <= 0.0f) {
                continue;
            }
            harmony.remaining = std::max(0.0f, harmony.remaining - dt);
        }
    }

    // Phase A 附加：限时护盾倒计时，到期后扣除剩余发放量（3020 金肤 5s）。
    {
        auto barrier_view = registry.view<BarrierComponent>();
        for (const auto entity : barrier_view) {
            auto &barrier = barrier_view.get<BarrierComponent>(entity);
            if (barrier.timed_remaining <= 0.0f) {
                continue;
            }
            barrier.timed_remaining = std::max(0.0f, barrier.timed_remaining - dt);
            if (barrier.timed_remaining > 0.0f) {
                continue;
            }
            if (auto *stats = registry.try_get<CombatStats>(entity)) {
                stats->barrier = std::max(0.0f, stats->barrier - barrier.timed_amount);
            }
            barrier.timed_amount = 0.0f;
        }
    }

    // Phase A：仅在 ECS 视图内做校验、倒计时与槽位移除，不触发施法、销毁实体或增删组件。
    {
        auto view = registry.view<SkillStatusComponent>();
        for (const auto entity : view) {
            auto &component = view.get<SkillStatusComponent>(entity);
            bool changed = false;
            uint8_t i = 0;
            uint8_t n = component.ClampedCount();
            while (i < n) {
                auto &inst = component.instances[i];
                bool remove_instance = false;

                // 失效 caster：光环子状态立即移除；独立状态仅清空 caster 引用。
                if (inst.caster != entt::null && !registry.valid(inst.caster)) {
                    if (inst.HasFlag(StatusFlags::IsAuraChild)) {
                        remove_instance = true;
                    } else if (inst.caster != entt::null) {
                        inst.caster = entt::null;
                        changed = true;
                    }
                }

                if (!remove_instance && !inst.IsPermanent()) {
                    inst.remaining = std::max(0.0f, inst.remaining - dt);
                    if (inst.remaining <= 0.0f) {
                        remove_instance = true;
                    }
                }

                if (remove_instance) {
                    enqueue_event(entity, inst.status_skill_id);
                    component.RemoveAt(i);
                    --n;
                    changed = true;
                    continue;
                }
                ++i;
            }
            if (changed) {
                if (dirty_count < dirty_entities.size()) {
                    dirty_entities[dirty_count++] = entity;
                } else {
                    dirty_overflow = true;
                }
            }
        }
    }

    if (overflow_count > 0 || event_dropped) {
        LOG_WARN("SkillStatusService::Tick: pending event queue overflow "
                 "({} primary + {} overflow), {} event(s) queued, dropped={}",
                 pending.size(), overflow_pending.size(), pending_count + overflow_count,
                 event_dropped ? 1 : 0);
    }
    if (dirty_overflow) {
        LOG_WARN("SkillStatusService::Tick: dirty entity buffer overflow ({}), "
                 "marking all status-bearing entities dirty",
                 dirty_entities.size());
    }

    // Phase A 已结束，脱离视图后统一标记能力重建与属性脏位（M9）。
    if (dirty_overflow) {
        auto statusView = registry.view<SkillStatusComponent>();
        for (const auto entity : statusView) {
            MarkCapabilityDirty(registry, entity);
            MarkStatsDirty(registry, entity);
        }
    } else {
        for (uint32_t i = 0; i < dirty_count; ++i) {
            const entt::entity entity = dirty_entities[i];
            MarkCapabilityDirty(registry, entity);
            MarkStatsDirty(registry, entity);
        }
    }

    // Phase B：脱离视图后执行原子清理与到期派生施法。
    auto process_event = [&](const PendingStatusEvent &evt) {
        if (!registry.valid(evt.entity)) {
            return;
        }
        // 同 ID 仍有其他活跃实例时仅移除到期实例，不得清理状态数据或触发过期效果。
        if (HasActiveInstance(
                registry.try_get<SkillStatusComponent>(evt.entity),
                evt.status_id)) {
            return;
        }
        AtomicCleanupStatus(registry, evt.entity, evt.status_id);
        if (evt.expire_skill_id == 0 || !registry.valid(evt.entity)) {
            return;
        }
        Vector2 target_pos{0.0f, 0.0f};
        if (const auto *pos = registry.try_get<Position>(evt.entity)) {
            target_pos = {pos->x, pos->y};
        }
        if (!SkillSystem::TriggerCast(registry, evt.entity, evt.expire_skill_id,
                                      evt.entity, target_pos, 1)) {
            LOG_WARN("SkillStatusService::Tick: on-expire TriggerCast failed: "
                     "entity {} skill {} status {}",
                     static_cast<uint32_t>(evt.entity), evt.expire_skill_id,
                     evt.status_id);
        }
    };

    for (uint32_t i = 0; i < pending_count; ++i) {
        process_event(pending[i]);
    }
    for (uint32_t i = 0; i < overflow_count; ++i) {
        process_event(overflow_pending[i]);
    }
}

} // namespace NoMoreDay
