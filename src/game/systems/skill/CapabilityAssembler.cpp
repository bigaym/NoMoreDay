#include "game/systems/skill/CapabilityAssembler.hpp"

#include "core/logging/Logger.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/ActiveMechanismComponent.hpp"
#include "game/foundation/components/CapabilityDirtyComponent.hpp"
#include "game/foundation/components/Common.hpp"
#include "game/foundation/components/DynamicStatWatchComponent.hpp"
#include "game/foundation/components/EntityModifierRuntimeComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/Stats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/modifier/ModifierContext.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"
#include "game/systems/modifier/TalentModifierAdapter.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace NoMoreDay {
namespace {

// 状态关联技能既可能是 2000..2999 派生子技能，也可能是 1000..1999 主动辅助技能。
constexpr uint32_t kAuxSkillMinId = 1000;
constexpr uint32_t kAuxSkillMaxId = 2999;
// 热路径定容上限：覆盖装备/星盘常见组合，溢出时记录告警并截断，避免堆分配。
constexpr uint32_t kMaxStatusIds = 64;
constexpr uint32_t kMaxCooldownSnapshots = TriggerRuleComponent::kMaxRules;
constexpr uint32_t kMaxRemovedStatusIds = SkillStatusComponent::kMaxStatuses;
constexpr uint32_t kMaxSetTracks = 32;
constexpr uint32_t kMaxAstrolabeNodes = 128;
constexpr uint32_t kMaxMechanismKeys = ActiveMechanismComponent::kMaxMechanisms;
constexpr uint32_t kMaxAuxSkillIds = 32;
constexpr uint32_t kMaxDirtyEntities = 512;

// 热路径容量告警限流时间戳（毫秒），避免同帧/连续帧刷屏。
std::atomic<int64_t> g_mechanismOverflowLog{0};
std::atomic<int64_t> g_modifierOverflowLog{0};

void MarkStatsDirty(entt::registry &registry, const entt::entity entity) {
    if (registry.valid(entity)) {
        registry.get_or_emplace<StatsDirty>(entity);
    }
}

bool ShouldLogRateLimited(std::atomic<int64_t> &last_log_ms,
                          const int64_t interval_ms = 5000) {
    const int64_t now_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count();
    int64_t previous = last_log_ms.load(std::memory_order_relaxed);
    if (now_ms - previous < interval_ms) {
        return false;
    }
    return last_log_ms.compare_exchange_strong(previous, now_ms,
                                               std::memory_order_relaxed);
}

// 定容状态技能 ID 列表（保持插入顺序、按值去重）。
struct StatusIdList {
    std::array<uint32_t, kMaxStatusIds> ids{};
    uint32_t count = 0;
    bool overflowed = false;

    [[nodiscard]] bool Contains(const uint32_t id) const {
        for (uint32_t i = 0; i < count; ++i) {
            if (ids[i] == id) {
                return true;
            }
        }
        return false;
    }

    bool AppendUnique(const uint32_t id) {
        if (id == 0 || Contains(id)) {
            return true;
        }
        if (count >= ids.size()) {
            overflowed = true;
            return false;
        }
        ids[count++] = id;
        return true;
    }

    void AppendUnique(const std::vector<uint32_t> &source) {
        for (const uint32_t id : source) {
            (void)AppendUnique(id);
        }
    }

    [[nodiscard]] std::span<const uint32_t> Span() const {
        return {ids.data(), count};
    }
};

// 按 AttributePipeline 的同一口径选择符文效果列表。
const std::vector<Affix> &SelectRuneEffects(const ItemComponent &item,
                                            const RuneComponent &rune) {
    if (item.type == ItemType::Weapon) {
        return rune.weaponEffects;
    }
    if (item.slot == EquipmentSlot::Neck ||
        item.slot == EquipmentSlot::Ring1 ||
        item.slot == EquipmentSlot::Ring2 ||
        item.slot == EquipmentSlot::Ring) {
        return rune.jewelryEffects;
    }
    return rune.armorEffects;
}

struct SetCountTrack {
    uint32_t setNameHash = 0;
    int count = 0;
    const std::vector<SetBonus> *bonuses = nullptr;
};

// 收集装备、词缀、符文与套装授予的候选状态技能 ID（未校验注册表）。
void CollectEquipmentStatusIds(const entt::registry &registry,
                               const entt::entity entity,
                               StatusIdList &out) {
    const auto *equipment = registry.try_get<EquipmentComponent>(entity);
    if (equipment == nullptr) {
        return;
    }

    std::array<SetCountTrack, kMaxSetTracks> sets{};
    uint32_t set_count = 0;
    for (const entt::entity item_entity : equipment->slots) {
        if (!registry.valid(item_entity) ||
            !registry.all_of<ItemComponent>(item_entity)) {
            continue;
        }
        const auto &item = registry.get<ItemComponent>(item_entity);
        for (const auto &affix : item.implicits) {
            out.AppendUnique(affix.status_skill_ids);
        }
        for (const auto &affix : item.affixes) {
            out.AppendUnique(affix.status_skill_ids);
        }
        for (const entt::entity rune_entity : item.sockets) {
            if (!registry.valid(rune_entity) ||
                !registry.all_of<RuneComponent>(rune_entity)) {
                continue;
            }
            const auto &rune = registry.get<RuneComponent>(rune_entity);
            for (const auto &affix : SelectRuneEffects(item, rune)) {
                out.AppendUnique(affix.status_skill_ids);
            }
        }
        if (item.rarity == Rarity::Set && item.setNameHash != 0) {
            SetCountTrack *matched = nullptr;
            for (uint32_t i = 0; i < set_count; ++i) {
                if (sets[i].setNameHash == item.setNameHash) {
                    matched = &sets[i];
                    break;
                }
            }
            if (matched != nullptr) {
                ++matched->count;
            } else if (set_count < sets.size()) {
                SetCountTrack &track = sets[set_count++];
                track.setNameHash = item.setNameHash;
                track.count = 1;
                track.bonuses = &item.setBonuses;
            }
        }
    }

    for (uint32_t i = 0; i < set_count; ++i) {
        const auto &track = sets[i];
        if (track.bonuses == nullptr) {
            continue;
        }
        for (const auto &bonus : *track.bonuses) {
            if (track.count < bonus.requiredCount) {
                continue;
            }
            out.AppendUnique(bonus.status_skill_ids);
            for (const auto &affix : bonus.bonuses) {
                out.AppendUnique(affix.status_skill_ids);
            }
        }
    }
}

// 收集星盘活跃职业天赋节点授予的候选状态技能 ID，遵循 Core 封印过滤。
void CollectAstrolabeStatusIds(const entt::registry &registry,
                               const entt::entity entity,
                               StatusIdList &out) {
    const auto *astrolabe = registry.try_get<AstrolabeComponent>(entity);
    if (astrolabe == nullptr) {
        return;
    }
    // 直接遍历 nodePoints，排序后按原口径确定性处理，避免中间 vector 分配。
    std::array<uint32_t, kMaxAstrolabeNodes> node_ids{};
    uint32_t node_count = 0;
    bool node_overflow = false;
    for (const auto &[node_id, points] : astrolabe->nodePoints) {
        if (points == 0) {
            continue;
        }
        if (node_count >= node_ids.size()) {
            node_overflow = true;
            continue;
        }
        node_ids[node_count++] = node_id;
    }
    if (node_overflow) {
        LOG_WARN("CapabilityAssembler: astrolabe active nodes exceed capacity "
                 "({}) on entity {}, extra nodes ignored",
                 kMaxAstrolabeNodes, static_cast<uint32_t>(entity));
    }
    std::sort(node_ids.begin(), node_ids.begin() + node_count);
    for (uint32_t i = 0; i < node_count; ++i) {
        const uint32_t node_id = node_ids[i];
        const auto *node = AstrolabeRegistry::Get().GetNode(node_id);
        if (node == nullptr) {
            continue;
        }
        if (node->type == TalentNodeType::Core && astrolabe->hasVow() &&
            !astrolabe->isMainProfession(node->profession)) {
            continue;
        }
        out.AppendUnique(node->status_skill_ids);
    }
}

// 收集并校验授予列表，按首次出现顺序保持确定性。
StatusIdList CollectDesiredStatusIds(const entt::registry &registry,
                                     const entt::entity entity) {
    StatusIdList candidates;
    CollectEquipmentStatusIds(registry, entity, candidates);
    CollectAstrolabeStatusIds(registry, entity, candidates);
    if (candidates.overflowed) {
        LOG_WARN("CapabilityAssembler: candidate status skill ids exceed "
                 "capacity ({}) on entity {}, extra ids ignored",
                 kMaxStatusIds, static_cast<uint32_t>(entity));
    }

    StatusIdList desired;
    const auto &status_registry = StatusSkillRegistry::Get();
    for (uint32_t i = 0; i < candidates.count; ++i) {
        const uint32_t id = candidates.ids[i];
        if (status_registry.Get(id) == nullptr) {
            LOG_WARN("CapabilityAssembler: ignore invalid or unregistered "
                     "status skill id {} on entity {}",
                     id, static_cast<uint32_t>(entity));
            continue;
        }
        (void)desired.AppendUnique(id);
    }
    if (desired.overflowed) {
        LOG_WARN("CapabilityAssembler: desired status skill ids exceed "
                 "capacity ({}) on entity {}, extra ids ignored",
                 kMaxStatusIds, static_cast<uint32_t>(entity));
    }
    return desired;
}

// 收集实体当前所有活跃状态技能 ID（升序去重）。
StatusIdList CollectActiveStatusIds(const entt::registry &registry,
                                    const entt::entity entity) {
    StatusIdList ids;
    const auto *status_component =
        registry.try_get<SkillStatusComponent>(entity);
    if (status_component == nullptr) {
        return ids;
    }
    const auto &status_registry = StatusSkillRegistry::Get();
    for (uint8_t i = 0; i < status_component->ClampedCount(); ++i) {
        const auto &inst = status_component->instances[i];
        if (inst.stacks <= 0) {
            continue;
        }
        if (status_registry.Get(inst.status_skill_id) == nullptr) {
            continue;
        }
        (void)ids.AppendUnique(inst.status_skill_id);
    }
    std::sort(ids.ids.begin(), ids.ids.begin() + ids.count);
    return ids;
}

bool HasActiveInstanceOfStatus(const SkillStatusComponent &component,
                               const uint32_t status_skill_id) {
    for (uint8_t i = 0; i < component.ClampedCount(); ++i) {
        const auto &inst = component.instances[i];
        if (inst.status_skill_id == status_skill_id && inst.stacks > 0) {
            return true;
        }
    }
    return false;
}

struct CooldownSnapshot {
    TriggerSourceKind source_kind = TriggerSourceKind::None;
    uint32_t source_id = 0;
    uint32_t rule_id = 0;
    float remaining = 0.0f;
};

float SanitizeRemaining(const float value) {
    return (std::isfinite(value) && value > 0.0f) ? value : 0.0f;
}

struct CooldownSnapshotList {
    std::array<CooldownSnapshot, kMaxCooldownSnapshots> items{};
    uint32_t count = 0;
};

// 步骤 1：快照非 SkillSpec 规则冷却，并与持久化长冷却取最大值。
CooldownSnapshotList SnapshotCooldowns(const entt::registry &registry,
                                       const entt::entity entity) {
    CooldownSnapshotList snapshots;
    const auto *rules = registry.try_get<TriggerRuleComponent>(entity);
    if (rules == nullptr) {
        return snapshots;
    }
    const uint8_t count = rules->rule_count;
    for (uint8_t i = 0; i < count; ++i) {
        const auto &rule = rules->rules[i];
        if (rule.source_kind == TriggerSourceKind::SkillSpec) {
            continue;
        }
        float remaining = SanitizeRemaining(rule.current_cooldown);
        float persisted = 0.0f;
        if (PersistentCooldownService::GetRemaining(
                registry, entity, rule.source_kind, rule.source_id,
                rule.rule_id, persisted)) {
            remaining = std::max(remaining, SanitizeRemaining(persisted));
        }
        if (remaining <= 0.0f) {
            continue;
        }
        bool merged = false;
        for (uint32_t j = 0; j < snapshots.count; ++j) {
            const auto &snapshot = snapshots.items[j];
            if (snapshot.source_kind == rule.source_kind &&
                snapshot.source_id == rule.source_id &&
                snapshot.rule_id == rule.rule_id) {
                merged = true;
                break;
            }
        }
        if (!merged && snapshots.count < snapshots.items.size()) {
            snapshots.items[snapshots.count++] = {
                rule.source_kind, rule.source_id, rule.rule_id, remaining};
        }
    }
    return snapshots;
}

float ResolveCooldown(const entt::registry &registry,
                      const entt::entity entity,
                      const CooldownSnapshotList &snapshots,
                      const TriggerSourceKind source_kind,
                      const uint32_t source_id, const uint32_t rule_id) {
    float remaining = 0.0f;
    for (uint32_t i = 0; i < snapshots.count; ++i) {
        const auto &snapshot = snapshots.items[i];
        if (snapshot.source_kind == source_kind &&
            snapshot.source_id == source_id &&
            snapshot.rule_id == rule_id) {
            remaining = std::max(remaining, snapshot.remaining);
        }
    }
    float persisted = 0.0f;
    if (PersistentCooldownService::GetRemaining(
            registry, entity, source_kind, source_id, rule_id, persisted)) {
        remaining = std::max(remaining, SanitizeRemaining(persisted));
    }
    return remaining;
}

// 按能力授予口径施加常驻状态（独立来源，避免覆盖外部同 ID 状态）。
void ApplyCapabilityStatus(entt::registry &registry, const entt::entity entity,
                           const uint32_t status_id) {
    const auto *def = StatusSkillRegistry::Get().Get(status_id);
    if (def == nullptr) {
        return;
    }
    SkillStatusApplyParams params;
    params.status_skill_id = status_id;
    params.source_kind = TriggerSourceKind::Capability;
    params.source_id = 0;
    params.caster = entity;
    params.stacks = 1;
    params.max_stacks = def->max_stacks > 0 ? def->max_stacks : 1;
    params.duration = -1.0f;
    params.remaining = -1.0f;
    params.status_flags = def->status_flags;
    // 独立来源策略避免覆盖或合并外部施加的同 ID 状态。
    params.stack_policy = StatusStackPolicy::IndependentBySource;
    (void)SkillStatusService::ApplyStatus(registry, entity, params);
}

// 步骤 3：同步能力装配的常驻状态，保留既有实例与层数。
void SyncCapabilityStatuses(entt::registry &registry,
                            const entt::entity entity,
                            const StatusIdList &desired_ids) {
    if (auto *component = registry.try_get<SkillStatusComponent>(entity)) {
        std::array<uint32_t, kMaxRemovedStatusIds> removed_ids{};
        uint32_t removed_count = 0;
        auto record_removed = [&](const uint32_t removed_id) {
            for (uint32_t j = 0; j < removed_count; ++j) {
                if (removed_ids[j] == removed_id) {
                    return;
                }
            }
            if (removed_count < removed_ids.size()) {
                removed_ids[removed_count++] = removed_id;
            }
        };
        uint8_t i = 0;
        while (i < component->ClampedCount()) {
            const auto &inst = component->instances[i];
            const bool is_capability =
                inst.source_kind == TriggerSourceKind::Capability;
            if (!is_capability) {
                ++i;
                continue;
            }
            const uint32_t current_id = inst.status_skill_id;
            const bool still_granted =
                inst.stacks > 0 && desired_ids.Contains(current_id);
            if (still_granted) {
                ++i;
                continue;
            }
            component->RemoveAt(i);
            record_removed(current_id);
            // 仍需保留其它来源实例时，只移除能力实例并保留状态规则/机制。
            if (HasActiveInstanceOfStatus(*component, current_id)) {
                MarkStatsDirty(registry, entity);
            }
        }
        for (uint32_t j = 0; j < removed_count; ++j) {
            const uint32_t removed_id = removed_ids[j];
            if (!HasActiveInstanceOfStatus(*component, removed_id)) {
                SkillStatusService::AtomicCleanupStatus(registry, entity,
                                                        removed_id);
            }
        }

        for (uint32_t j = 0; j < desired_ids.count; ++j) {
            const uint32_t status_id = desired_ids.ids[j];
            const bool already_granted = [&]() {
                for (uint8_t k = 0; k < component->ClampedCount(); ++k) {
                    const auto &inst = component->instances[k];
                    if (inst.status_skill_id == status_id &&
                        inst.source_kind == TriggerSourceKind::Capability &&
                        inst.source_id == 0 && inst.stacks > 0) {
                        return true;
                    }
                }
                return false;
            }();
            if (already_granted) {
                continue;
            }
            ApplyCapabilityStatus(registry, entity, status_id);
        }
    } else {
        for (uint32_t j = 0; j < desired_ids.count; ++j) {
            ApplyCapabilityStatus(registry, entity, desired_ids.ids[j]);
        }
    }
}

// 步骤 4：重建非 SkillSpec 触发规则。
void RebuildTriggerRules(entt::registry &registry,
                         const entt::entity entity,
                         const StatusIdList &active_status_ids,
                         const CooldownSnapshotList &snapshots) {
    if (auto *rules = registry.try_get<TriggerRuleComponent>(entity)) {
        rules->ClearByNonSpecSources();
    }

    const auto &status_registry = StatusSkillRegistry::Get();
    for (uint32_t status_index = 0; status_index < active_status_ids.count;
         ++status_index) {
        const uint32_t status_id = active_status_ids.ids[status_index];
        const auto *def = status_registry.Get(status_id);
        if (def == nullptr) {
            continue;
        }
        for (const auto &trigger_def : def->triggers) {
            TriggerRule rule = trigger_def;
            rule.source_kind = TriggerSourceKind::StatusSkill;
            rule.source_id = status_id;
            NormalizeTriggerRule(rule);
            rule.current_cooldown = ResolveCooldown(
                registry, entity, snapshots, rule.source_kind, rule.source_id,
                rule.rule_id);

            auto *rules = registry.try_get<TriggerRuleComponent>(entity);
            if (rules == nullptr) {
                rules = &registry.emplace<TriggerRuleComponent>(entity);
            }
            if (!rules->AddRule(rule)) {
                continue;
            }
            if (rule.internal_cooldown > kPersistentCooldownThreshold &&
                rule.current_cooldown > 0.0f) {
                (void)PersistentCooldownService::SetCooldown(
                    registry, entity, rule.source_kind, rule.source_id,
                    rule.rule_id, rule.current_cooldown);
            }
        }
    }
    if (auto *rules = registry.try_get<TriggerRuleComponent>(entity)) {
        rules->RebuildEventMask();
    }
}

// 步骤 5：差量同步活跃状态对应的被动机制。
void SyncMechanisms(entt::registry &registry, const entt::entity entity,
                    const StatusIdList &active_status_ids) {
    const auto &status_registry = StatusSkillRegistry::Get();
    struct MechanismKey {
        uint32_t source_id = 0;
        uint32_t mechanism_id = 0;
    };
    std::array<MechanismKey, kMaxMechanismKeys> desired_keys{};
    uint32_t desired_key_count = 0;
    bool key_overflow = false;
    for (uint32_t status_index = 0; status_index < active_status_ids.count;
         ++status_index) {
        const uint32_t status_id = active_status_ids.ids[status_index];
        const auto *def = status_registry.Get(status_id);
        if (def == nullptr) {
            continue;
        }
        for (const auto &mechanism_def : def->mechanisms) {
            if (desired_key_count < desired_keys.size()) {
                desired_keys[desired_key_count++] = {
                    status_id, mechanism_def.mechanism_id};
            } else {
                key_overflow = true;
            }
            MechanismInstance instance;
            instance.mechanism_id = mechanism_def.mechanism_id;
            instance.kind = mechanism_def.kind;
            instance.source_kind = TriggerSourceKind::StatusSkill;
            instance.source_id = status_id;
            instance.status_skill_id = status_id;
            instance.owner = entity;
            instance.caster = entity;
            instance.target_skill_id = mechanism_def.target_skill_id;
            instance.target_status_skill_id =
                mechanism_def.target_status_skill_id;
            instance.require_stationary = mechanism_def.require_stationary;
            instance.interval = mechanism_def.interval;
            instance.decay_delay = mechanism_def.decay_delay;
            instance.max_stacks = mechanism_def.max_stacks;
            instance.radius = mechanism_def.radius;
            instance.target_mode = mechanism_def.target_mode;
            instance.faction = mechanism_def.faction;

            auto *mechanisms =
                registry.try_get<ActiveMechanismComponent>(entity);
            if (mechanisms == nullptr) {
                mechanisms =
                    &registry.emplace<ActiveMechanismComponent>(entity);
            }
            if (!mechanisms->AddOrUpdate(instance)) {
                if (ShouldLogRateLimited(g_mechanismOverflowLog)) {
                    LOG_WARN("CapabilityAssembler: active mechanism capacity "
                             "exceeded ({}) on entity {}, source status {}, "
                             "mechanism {} dropped",
                             ActiveMechanismComponent::kMaxMechanisms,
                             static_cast<uint32_t>(entity), status_id,
                             mechanism_def.mechanism_id);
                }
            }
        }
    }
    if (key_overflow && ShouldLogRateLimited(g_mechanismOverflowLog)) {
        LOG_WARN("CapabilityAssembler: desired mechanism key capacity "
                 "exceeded ({}) on entity {}, extra keys tracked as stale",
                 kMaxMechanismKeys, static_cast<uint32_t>(entity));
    }

    auto *mechanisms = registry.try_get<ActiveMechanismComponent>(entity);
    if (mechanisms != nullptr) {
        for (int index = static_cast<int>(mechanisms->ClampedCount()) - 1;
             index >= 0; --index) {
            const auto &inst = mechanisms->mechanisms[index];
            if (inst.source_kind != TriggerSourceKind::StatusSkill) {
                continue;
            }
            bool desired = false;
            for (uint32_t key_index = 0; key_index < desired_key_count;
                 ++key_index) {
                const auto &key = desired_keys[key_index];
                if (key.source_id == inst.source_id &&
                    key.mechanism_id == inst.mechanism_id) {
                    desired = true;
                    break;
                }
            }
            if (!desired) {
                mechanisms->RemoveAt(static_cast<uint8_t>(index));
            }
        }
        if (mechanisms->ClampedCount() == 0) {
            registry.remove<ActiveMechanismComponent>(entity);
        }
    }
}

// 步骤 6：收集活跃状态关联的 1000..2999 辅助/子技能并重烘焙辅助缓存。
void RebakeStatusAuxProfiles(entt::registry &registry,
                             const entt::entity entity,
                             const StatusIdList &active_status_ids) {
    struct AuxIdList {
        std::array<uint32_t, kMaxAuxSkillIds> ids{};
        uint32_t count = 0;
        bool overflow = false;

        void AppendUnique(const uint32_t id) {
            for (uint32_t i = 0; i < count; ++i) {
                if (ids[i] == id) {
                    return;
                }
            }
            if (count < ids.size()) {
                ids[count++] = id;
            } else {
                overflow = true;
            }
        }
    };
    AuxIdList extra_aux;
    auto add_aux = [&](const uint32_t id) {
        if (id >= kAuxSkillMinId && id <= kAuxSkillMaxId) {
            extra_aux.AppendUnique(id);
        }
    };
    const auto &status_registry = StatusSkillRegistry::Get();
    for (uint32_t status_index = 0; status_index < active_status_ids.count;
         ++status_index) {
        const uint32_t status_id = active_status_ids.ids[status_index];
        const auto *def = status_registry.Get(status_id);
        if (def == nullptr) {
            continue;
        }
        add_aux(def->on_expire_skill_id);
        for (const auto &trigger : def->triggers) {
            add_aux(trigger.cast_skill_id);
            add_aux(trigger.cooldown_refund_skill_id);
            add_aux(trigger.required_skill_id);
        }
        for (const auto &mechanism : def->mechanisms) {
            add_aux(mechanism.target_skill_id);
        }
    }
    if (extra_aux.overflow) {
        LOG_WARN("CapabilityAssembler: aux skill id capacity exceeded ({}) "
                 "on entity {}, extra ids ignored",
                 kMaxAuxSkillIds, static_cast<uint32_t>(entity));
    }
    std::sort(extra_aux.ids.begin(), extra_aux.ids.begin() + extra_aux.count);
    // SkillSystem::RebakeAuxProfiles 接收 const std::vector<uint32_t>&（非本组
    // 可改文件），此处用线程局部复用缓冲承接定容结果，避免每实体分配。
    thread_local std::vector<uint32_t> rebake_scratch;
    rebake_scratch.assign(extra_aux.ids.begin(),
                          extra_aux.ids.begin() + extra_aux.count);
    SkillSystem::RebakeAuxProfiles(registry, entity, rebake_scratch);
}

// 判断记录是否属于任一状态技能携带的修正记录，用于区分状态同步与外部注入。
bool IsStatusModifierRecordId(const uint32_t record_id) {
    if (record_id == 0) {
        return false;
    }
    const auto &status_registry = StatusSkillRegistry::Get();
    for (const auto &entry : status_registry.GetAll()) {
        const auto &records = entry.second.modifier_record_ids;
        if (std::find(records.begin(), records.end(), record_id) !=
            records.end()) {
            return true;
        }
    }
    return false;
}

// 步骤 6.5：把活跃状态携带的 UMR v3 记录同步进实体运行时请求表，
// 同时保留外部（非状态域）注入的记录，避免逐帧重建时丢失。
void SyncStatusModifiers(entt::registry &registry,
                         const entt::entity entity,
                         const StatusIdList &active_status_ids) {
    EntityModifierRuntimeComponent rebuilt{};
    if (const auto *existing =
            registry.try_get<EntityModifierRuntimeComponent>(entity)) {
        for (const ModifierRecordRequest &request : existing->Requests()) {
            if (!IsStatusModifierRecordId(request.record_id)) {
                if (!rebuilt.Add(request) &&
                    ShouldLogRateLimited(g_modifierOverflowLog)) {
                    LOG_WARN("CapabilityAssembler: UMR record capacity exceeded "
                             "({}) on entity {}, drop external request {}",
                             EntityModifierRuntimeComponent::kMaxRecords,
                             static_cast<uint32_t>(entity),
                             request.record_id);
                }
            }
        }
    }

    const auto &status_registry = StatusSkillRegistry::Get();
    for (uint32_t status_index = 0; status_index < active_status_ids.count;
         ++status_index) {
        const uint32_t status_id = active_status_ids.ids[status_index];
        const auto *def = status_registry.Get(status_id);
        if (def == nullptr) {
            continue;
        }
        for (const uint32_t record_id : def->modifier_record_ids) {
            if (record_id == 0) {
                continue;
            }
            bool exists = false;
            for (const ModifierRecordRequest &request : rebuilt.Requests()) {
                if (request.record_id == record_id) {
                    exists = true;
                    break;
                }
            }
            if (exists) {
                continue;
            }
            ModifierRecordRequest request{};
            request.record_id = record_id;
            if (!rebuilt.Add(request)) {
                if (ShouldLogRateLimited(g_modifierOverflowLog)) {
                    LOG_WARN("CapabilityAssembler: UMR record capacity exceeded "
                             "({}) on entity {}, drop status modifier record {}",
                             EntityModifierRuntimeComponent::kMaxRecords,
                             static_cast<uint32_t>(entity), record_id);
                }
                break;
            }
        }
    }

    if (rebuilt.count == 0) {
        if (registry.try_get<EntityModifierRuntimeComponent>(entity) !=
            nullptr) {
            registry.remove<EntityModifierRuntimeComponent>(entity);
        }
        return;
    }
    registry.get_or_emplace<EntityModifierRuntimeComponent>(entity) = rebuilt;
}

// 步骤 7：根据实体激活的 UMR v3 记录汇总动态监听掩码。
void RefreshDynamicStatWatch(entt::registry &registry,
                             const entt::entity entity) {
    uint32_t watch_mask = 0;
    const auto *umr =
        registry.try_get<EntityModifierRuntimeComponent>(entity);
    if (umr != nullptr && umr->count > 0) {
        auto &modifier_registry = ModifierRuntimeRegistry::Get();
        if (modifier_registry.EnsureLoaded()) {
            for (const ModifierRecordRequest &request : umr->Requests()) {
                const auto *record =
                    modifier_registry.FindRecordById(request.record_id);
                if (record == nullptr) {
                    continue;
                }
                if (const auto *filter = modifier_registry.GetFilter(*record);
                    filter != nullptr) {
                    static constexpr ModifierConditionFlags kConditionFlags[] = {
                        ModifierConditionFlags::LowHealth,
                        ModifierConditionFlags::FullHealth,
                        ModifierConditionFlags::Stationary,
                        ModifierConditionFlags::Moving,
                        ModifierConditionFlags::SwordRiding,
                        ModifierConditionFlags::HasBarrier,
                    };
                    for (const ModifierConditionFlags flag : kConditionFlags) {
                        if ((filter->condition_flags &
                             static_cast<uint32_t>(flag)) == 0u) {
                            continue;
                        }
                        watch_mask |=
                            DynamicStatWatch::WatchBitForConditionFlag(flag);
                    }
                }
                for (const ModifierRuntimeOp &op :
                     modifier_registry.GetOps(*record)) {
                    const bool uses_dynamic_source =
                        HasOpFlag(op.flags,
                                  ModifierOpFlags::ScaleByDynamicSource) ||
                        op.opcode == static_cast<uint16_t>(
                                          ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT) ||
                        op.opcode == static_cast<uint16_t>(
                                          ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_ADD) ||
                        op.opcode == static_cast<uint16_t>(
                                          ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_MULT);
                    if (uses_dynamic_source) {
                        watch_mask |=
                            DynamicStatWatch::WatchBitForDynamicSource(
                                static_cast<DynamicSourceKind>(op.source_u32));
                    }
                }
            }
        }
    }

    if (watch_mask == 0u) {
        registry.remove<DynamicStatWatchComponent>(entity);
        return;
    }
    auto &watch = registry.get_or_emplace<DynamicStatWatchComponent>(entity);
    watch.watch_mask = watch_mask;
}

uint64_t HashCombine(const uint64_t seed, const uint64_t value) {
    return seed ^ (value + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2));
}

void HashIds(uint64_t &hash, const std::vector<uint32_t> &ids) {
    hash = HashCombine(hash, ids.size());
    for (const uint32_t id : ids) {
        hash = HashCombine(hash, id);
    }
}

uint64_t ComputeEquipmentSignature(const entt::registry &registry,
                                   const entt::entity entity) {
    uint64_t hash = 0x45717569706d656eu; // "Equipmen" 域标识
    const auto *equipment = registry.try_get<EquipmentComponent>(entity);
    if (equipment == nullptr) {
        return HashCombine(hash, 0u);
    }
    hash = HashCombine(hash, 1u);
    hash = HashCombine(hash, equipment->slots.size());

    struct SignatureSetTrack {
        uint32_t setNameHash = 0;
        int count = 0;
        const std::vector<SetBonus> *bonuses = nullptr;
    };
    std::array<SignatureSetTrack, kMaxSetTracks> sets{};
    uint32_t set_count = 0;

    for (const entt::entity item_entity : equipment->slots) {
        if (!registry.valid(item_entity) ||
            !registry.all_of<ItemComponent>(item_entity)) {
            hash = HashCombine(hash, 0xFFFFFFFFu);
            continue;
        }
        const auto &item = registry.get<ItemComponent>(item_entity);
        hash = HashCombine(hash, static_cast<uint32_t>(item_entity));
        hash = HashCombine(hash, item.id);
        hash = HashCombine(hash, item.baseId);
        hash = HashCombine(hash, static_cast<uint32_t>(item.type));
        hash = HashCombine(hash, static_cast<uint32_t>(item.slot));
        hash = HashCombine(hash, static_cast<uint32_t>(item.rarity));
        hash = HashCombine(hash, item.setNameHash);

        hash = HashCombine(hash, item.implicits.size());
        for (const auto &affix : item.implicits) {
            HashIds(hash, affix.status_skill_ids);
        }
        hash = HashCombine(hash, item.affixes.size());
        for (const auto &affix : item.affixes) {
            HashIds(hash, affix.status_skill_ids);
        }
        hash = HashCombine(hash, item.sockets.size());
        for (const entt::entity rune_entity : item.sockets) {
            if (!registry.valid(rune_entity) ||
                !registry.all_of<RuneComponent>(rune_entity)) {
                hash = HashCombine(hash, 0xFFFFFFFFu);
                continue;
            }
            hash = HashCombine(hash, static_cast<uint32_t>(rune_entity));
            const auto &rune = registry.get<RuneComponent>(rune_entity);
            const auto &effects = SelectRuneEffects(item, rune);
            hash = HashCombine(hash, effects.size());
            for (const auto &affix : effects) {
                HashIds(hash, affix.status_skill_ids);
            }
        }
        if (item.rarity == Rarity::Set && item.setNameHash != 0) {
            SignatureSetTrack *matched = nullptr;
            for (uint32_t i = 0; i < set_count; ++i) {
                if (sets[i].setNameHash == item.setNameHash) {
                    matched = &sets[i];
                    break;
                }
            }
            if (matched != nullptr) {
                ++matched->count;
            } else if (set_count < sets.size()) {
                SignatureSetTrack &track = sets[set_count++];
                track.setNameHash = item.setNameHash;
                track.count = 1;
                track.bonuses = &item.setBonuses;
            }
        }
    }

    hash = HashCombine(hash, set_count);
    for (uint32_t set_index = 0; set_index < set_count; ++set_index) {
        const auto &track = sets[set_index];
        hash = HashCombine(hash, track.setNameHash);
        hash = HashCombine(hash, static_cast<uint64_t>(track.count));
        if (track.bonuses == nullptr) {
            continue;
        }
        for (const auto &bonus : *track.bonuses) {
            if (track.count < bonus.requiredCount) {
                continue;
            }
            hash = HashCombine(hash,
                               static_cast<uint64_t>(bonus.requiredCount));
            HashIds(hash, bonus.status_skill_ids);
            for (const auto &affix : bonus.bonuses) {
                HashIds(hash, affix.status_skill_ids);
            }
        }
    }
    return hash;
}

uint64_t ComputeAstrolabeSignature(const entt::registry &registry,
                                   const entt::entity entity) {
    uint64_t hash = 0x417374726f6c6162ull; // "Astrolab" 域标识
    const auto *astrolabe = registry.try_get<AstrolabeComponent>(entity);
    if (astrolabe == nullptr) {
        return HashCombine(hash, 0u);
    }
    hash = HashCombine(hash, 1u);
    hash = HashCombine(hash, static_cast<uint64_t>(astrolabe->mainProfession));
    hash = HashCombine(hash, astrolabe->activated_nodes.size());
    for (const uint32_t node_id : astrolabe->activated_nodes) {
        hash = HashCombine(hash, node_id);
    }
    // 节点点数表为 unordered_map；为避免热路径排序/拷贝/堆分配，
    // 使用与遍历顺序无关的交换律聚合（求和+异或混合），跨次运行稳定。
    uint64_t points_count_hash = 0;
    uint64_t points_sum_hash = 0;
    uint64_t points_xor_hash = 0;
    for (const auto &[node_id, value] : astrolabe->nodePoints) {
        const uint64_t entry =
            HashCombine(static_cast<uint64_t>(node_id) * 0x9e3779b97f4a7c15ull,
                        static_cast<uint64_t>(value));
        points_count_hash += 1;
        points_sum_hash += entry;
        points_xor_hash ^= entry;
    }
    hash = HashCombine(hash, points_count_hash);
    hash = HashCombine(hash, points_sum_hash);
    hash = HashCombine(hash, points_xor_hash);
    return hash;
}

} // namespace

uint64_t CapabilityAssembler::ComputeSignature(
    const entt::registry &registry, const entt::entity entity) {
    if (!registry.valid(entity)) {
        return 0;
    }
    uint64_t hash = 0x4361706162696c69ull; // "Capabili" 域标识
    hash = HashCombine(hash, ComputeEquipmentSignature(registry, entity));
    hash = HashCombine(hash, ComputeAstrolabeSignature(registry, entity));
    return hash;
}

void CapabilityAssembler::ProcessDirtyEntities(entt::registry &registry) {
    ZoneScopedN("CapabilityAssembler::ProcessDirtyEntities");
    if (!SkillFrameworkConfig::IsCapabilitySystemEnabled()) {
        return;
    }

    std::array<entt::entity, kMaxDirtyEntities> candidates{};
    uint32_t candidate_count = 0;
    bool candidate_overflow = false;
    auto push_candidate = [&](const entt::entity entity) {
        if (!registry.valid(entity)) {
            return;
        }
        for (uint32_t i = 0; i < candidate_count; ++i) {
            if (candidates[i] == entity) {
                return;
            }
        }
        if (candidate_count < candidates.size()) {
            candidates[candidate_count++] = entity;
        } else {
            candidate_overflow = true;
        }
    };

    for (const entt::entity entity :
         registry.view<CapabilityDirtyComponent>()) {
        push_candidate(entity);
    }
    for (const entt::entity entity : registry.view<EquipmentComponent>()) {
        const uint64_t signature = ComputeSignature(registry, entity);
        const auto *stored =
            registry.try_get<CapabilitySignatureComponent>(entity);
        if (stored == nullptr || !stored->initialized ||
            stored->signature != signature) {
            push_candidate(entity);
        }
    }
    for (const entt::entity entity : registry.view<AstrolabeComponent>()) {
        const uint64_t signature = ComputeSignature(registry, entity);
        const auto *stored =
            registry.try_get<CapabilitySignatureComponent>(entity);
        if (stored == nullptr || !stored->initialized ||
            stored->signature != signature) {
            push_candidate(entity);
        }
    }
    // 装备/星盘组件被整体移除时也需要重建一次以撤销授予。
    for (const entt::entity entity :
         registry.view<CapabilitySignatureComponent>()) {
        const auto &stored =
            registry.get<CapabilitySignatureComponent>(entity);
        if (!stored.initialized) {
            push_candidate(entity);
            continue;
        }
        if (stored.signature != ComputeSignature(registry, entity)) {
            push_candidate(entity);
        }
    }
    if (candidate_overflow) {
        LOG_WARN("CapabilityAssembler: dirty entity capacity exceeded ({}), "
                 "extra entities deferred to next frame",
                 kMaxDirtyEntities);
    }
    std::sort(candidates.begin(), candidates.begin() + candidate_count,
              [](const entt::entity lhs, const entt::entity rhs) {
                  return static_cast<uint32_t>(lhs) <
                         static_cast<uint32_t>(rhs);
              });

    for (uint32_t i = 0; i < candidate_count; ++i) {
        const entt::entity entity = candidates[i];
        if (!registry.valid(entity)) {
            continue;
        }
        Rebuild(registry, entity);
        registry.remove<CapabilityDirtyComponent>(entity);
    }
}

void CapabilityAssembler::Rebuild(entt::registry &registry,
                                  const entt::entity entity) {
    ZoneScopedN("CapabilityAssembler::Rebuild");
    if (!registry.valid(entity)) {
        return;
    }
    if (!SkillFrameworkConfig::IsCapabilitySystemEnabled()) {
        return;
    }

    // 1) 快照非专精规则冷却并与持久化长冷却合并。
    const CooldownSnapshotList snapshots = SnapshotCooldowns(registry, entity);

    // 2) 收集去重并校验授予列表。
    const StatusIdList desired_ids = CollectDesiredStatusIds(registry, entity);

    // 3) 差量同步能力授予的永久状态。
    SyncCapabilityStatuses(registry, entity, desired_ids);

    // 以同步后的全部活跃状态为后续规则/机制/子技能装配依据。
    const StatusIdList active_status_ids =
        CollectActiveStatusIds(registry, entity);

    // 4) 重建非 SkillSpec 触发规则。
    RebuildTriggerRules(registry, entity, active_status_ids, snapshots);

    // 5) 差量同步状态机制。
    SyncMechanisms(registry, entity, active_status_ids);

    // 6) 重烘焙状态关联的子技能缓存。
    RebakeStatusAuxProfiles(registry, entity, active_status_ids);

    // 6.5) 同步活跃状态携带的 UMR v3 修正记录。
    SyncStatusModifiers(registry, entity, active_status_ids);

    // 7) 刷新动态监听掩码。
    RefreshDynamicStatWatch(registry, entity);

    // 记录本次签名，避免未变化时重复重建。
    const uint64_t signature = ComputeSignature(registry, entity);
    auto &stored = registry.get_or_emplace<CapabilitySignatureComponent>(entity);
    stored.signature = signature;
    stored.initialized = true;

    // 8) 保证属性系统在下一帧重算。
    MarkStatsDirty(registry, entity);
    // 本次重建已完成装配，清除重建过程中状态同步产生的脏标记。
    registry.remove<CapabilityDirtyComponent>(entity);
}

} // namespace NoMoreDay
