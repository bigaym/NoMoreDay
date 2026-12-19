#include "game/systems/skill/PassiveMechanismSystem.hpp"
#include "game/foundation/components/skill/BladeWardComponent.hpp"

#include "core/logging/Logger.hpp"
#include "game/foundation/SharedContext.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/ActiveMechanismComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <tracy/Tracy.hpp>

namespace NoMoreDay::systems {
namespace {

constexpr float kAuraTickInterval = 0.25f;    // 光环固定 4Hz
constexpr float kAuraGraceDuration = 0.60f;   // 光环子状态宽限时长
constexpr int kMaxCatchupSteps = 16;          // 单帧最大补触发次数
constexpr int kMaxStanceDecaySteps = 16;      // 单帧最大衰减层数
constexpr float kMinInterval = 0.0001f;
constexpr uint32_t kMaxMechanismEntities = 512; // 单帧机制处理实体栈缓冲上限

bool SameMechanismIdentity(const MechanismInstance &a,
                           const MechanismInstance &b) {
    return a.mechanism_id == b.mechanism_id && a.kind == b.kind &&
           a.status_skill_id == b.status_skill_id &&
           a.target_status_skill_id == b.target_status_skill_id &&
           a.source_kind == b.source_kind && a.source_id == b.source_id;
}

// 回调可能增删/重排机制槽位，必须在回调结束后重新定位并仅回写运行期状态。
void CommitMechanismRuntimeState(entt::registry &registry,
                                 const entt::entity entity,
                                 const uint8_t preferred_slot,
                                 const MechanismInstance &identity,
                                 const MechanismInstance &updated) {
    if (!registry.valid(entity)) {
        return;
    }
    auto *component = registry.try_get<ActiveMechanismComponent>(entity);
    if (component == nullptr) {
        return;
    }
    const uint8_t count = component->ClampedCount();
    int16_t target = -1;
    if (preferred_slot < count &&
        SameMechanismIdentity(component->mechanisms[preferred_slot], identity)) {
        target = static_cast<int16_t>(preferred_slot);
    } else {
        for (uint8_t i = 0; i < count; ++i) {
            if (SameMechanismIdentity(component->mechanisms[i], identity)) {
                target = static_cast<int16_t>(i);
                break;
            }
        }
    }
    if (target < 0) {
        return;
    }
    auto &dst = component->mechanisms[static_cast<uint8_t>(target)];
    dst.owner = updated.owner;
    dst.caster = updated.caster;
    dst.tick_timer = updated.tick_timer;
    dst.aura_timer = updated.aura_timer;
    dst.stack_timer = updated.stack_timer;
    dst.decay_timer = updated.decay_timer;
    dst.current_stacks = updated.current_stacks;
}

// 将机制上的来源转换为写入状态的来源标识：
// 机制自身来源优先，缺失时退化为 Mechanism + mechanism_id，保证唯一可追踪。
TriggerSourceKind EffectiveMechanismSourceKind(const MechanismInstance &inst) {
    return inst.source_kind != TriggerSourceKind::None
               ? inst.source_kind
               : TriggerSourceKind::Mechanism;
}

uint32_t EffectiveMechanismSourceId(const MechanismInstance &inst) {
    return inst.source_id != 0 ? inst.source_id : inst.mechanism_id;
}

// 读取目标状态定义；缺失时返回 nullptr，由调用方使用安全默认值。
const StatusSkillDef *FindStatusDef(uint32_t status_skill_id) {
    if (status_skill_id == 0) {
        return nullptr;
    }
    return StatusSkillRegistry::Get().Get(status_skill_id);
}

float SanitizeInterval(float interval) {
    if (!std::isfinite(interval) || interval <= 0.0f) {
        return 0.0f;
    }
    return interval;
}

// 单步推进计时器：返回本帧应触发的次数，并保留余数。
// 超大 dt 时触发次数受 kMaxCatchupSteps 限制，剩余累计用 fmod 截断到周期内。
int ConsumeTicks(float &timer, float dt, float interval) {
    timer += dt;
    if (!std::isfinite(timer)) {
        timer = 0.0f;
        return 0;
    }
    int steps = 0;
    while (timer >= interval && steps < kMaxCatchupSteps) {
        timer -= interval;
        ++steps;
    }
    if (timer >= interval) {
        const double remainder =
            std::fmod(static_cast<double>(timer), static_cast<double>(interval));
        timer = static_cast<float>(remainder);
    }
    if (timer < 0.0f) {
        timer = 0.0f;
    }
    return steps;
}

SkillStatusApplyParams MakeMechanismStatusParams(const MechanismInstance &inst,
                                                 uint32_t status_skill_id) {
    SkillStatusApplyParams params;
    params.status_skill_id = status_skill_id;
    params.source_kind = EffectiveMechanismSourceKind(inst);
    params.source_id = EffectiveMechanismSourceId(inst);
    params.caster = inst.owner;
    params.stacks = 1;

    const StatusSkillDef *def = FindStatusDef(status_skill_id);
    const int16_t def_max_stacks =
        def != nullptr && def->max_stacks > 0 ? def->max_stacks : 1;
    // 机制显式配置的 max_stacks 优先于状态定义默认值
    params.max_stacks = inst.max_stacks > 0 ? inst.max_stacks : def_max_stacks;
    params.status_flags = def != nullptr ? def->status_flags : 0u;
    params.stack_policy =
        def != nullptr ? def->stack_policy : StatusStackPolicy::RefreshOnly;
    params.duration = def != nullptr ? def->default_duration : -1.0f;
    params.remaining = params.duration;
    return params;
}

// PeriodicPulse：按 interval 反复刷新/叠层目标状态并触发目标技能。
void TickPeriodicPulse(entt::registry &registry, entt::entity owner,
                       MechanismInstance &inst, float dt) {
    if (inst.require_blade_ward) {
        // 3034 剑刃风暴：仅剑气护体激活期间脉冲；结束立即停表并清空计时，
        // 下次重新激活从零开始累计，避免结束时残留计时导致立刻补一次脉冲。
        const auto *ward = registry.try_get<BladeWardComponent>(owner);
        if (ward == nullptr || ward->remaining <= 0.0f) {
            inst.tick_timer = 0.0f;
            return;
        }
    }
    const float interval = SanitizeInterval(inst.interval);
    if (interval <= 0.0f) {
        return;
    }
    const int steps = ConsumeTicks(inst.tick_timer, dt, interval);
    if (steps <= 0) {
        return;
    }
    if (!registry.valid(owner)) {
        return;
    }

    Vector2 owner_pos{0.0f, 0.0f};
    if (const auto *pos = registry.try_get<Position>(owner)) {
        owner_pos = Vector2{pos->x, pos->y};
    }

    for (int i = 0; i < steps; ++i) {
        if (inst.target_status_skill_id != 0) {
            const auto params =
                MakeMechanismStatusParams(inst, inst.target_status_skill_id);
            (void)SkillStatusService::ApplyStatus(registry, owner, params);
        }
        if (inst.target_skill_id != 0 && registry.valid(owner)) {
            (void)SkillSystem::TriggerCast(registry, owner, inst.target_skill_id,
                                           owner, owner_pos, 1);
        }
    }
}

// StanceAccumulator：静止叠层、移动超过 decay_delay 后逐层衰减，
// 并通过 SkillStatusService 保持目标状态层数与 current_stacks 一致。
void TickStanceAccumulator(entt::registry &registry, entt::entity owner,
                           MechanismInstance &inst, float dt) {
    if (!registry.valid(owner)) {
        return;
    }
    const auto *stance_comp =
        registry.try_get<MovementStanceComponent>(owner);
    if (stance_comp == nullptr) {
        return;
    }

    const StatusSkillDef *status_def = FindStatusDef(inst.target_status_skill_id);
    const int16_t def_max_stacks =
        status_def != nullptr && status_def->max_stacks > 0
            ? status_def->max_stacks
            : 1;
    const int16_t max_stacks =
        inst.max_stacks > 0 ? inst.max_stacks : def_max_stacks;
    const float interval =
        inst.interval > 0.0f && std::isfinite(inst.interval) ? inst.interval : 1.0f;
    const float decay_delay =
        inst.decay_delay > 0.0f && std::isfinite(inst.decay_delay)
            ? inst.decay_delay
            : 0.0f;

    if (inst.current_stacks < 0) {
        inst.current_stacks = 0;
    }
    if (inst.current_stacks > max_stacks) {
        inst.current_stacks = max_stacks;
    }

    const bool stationary = stance_comp->stationaryTimer > 0.0f;
    if (stationary || !inst.require_stationary) {
        // 静止（或不要求静止）：重置衰减计时，按 interval 叠加至上限
        inst.decay_timer = 0.0f;
        inst.stack_timer += dt;
        if (!std::isfinite(inst.stack_timer)) {
            inst.stack_timer = 0.0f;
        }
        int steps = 0;
        while (inst.stack_timer >= interval && steps < kMaxCatchupSteps) {
            inst.stack_timer -= interval;
            ++steps;
            if (inst.current_stacks < max_stacks) {
                ++inst.current_stacks;
            }
        }
        if (inst.stack_timer >= interval) {
            inst.stack_timer = 0.0f;
        }
        if (steps > 0 && inst.current_stacks >= max_stacks) {
            inst.stack_timer = 0.0f;
        }
    } else {
        // 移动中：叠层计时清零；超过 decay_delay 后每 interval 衰减一层
        inst.stack_timer = 0.0f;
        inst.decay_timer += dt;
        if (!std::isfinite(inst.decay_timer)) {
            inst.decay_timer = 0.0f;
        }
        const float decay_interval = std::max(interval, kMinInterval);
        int steps = 0;
        // decay_timer 表示距上次衰减阈值累计的移动时间：
        // 首次达到 decay_delay 时衰减一层，之后每累计 interval 再衰减一层。
        while (inst.current_stacks > 0 && inst.decay_timer >= decay_delay &&
               steps < kMaxStanceDecaySteps) {
            --inst.current_stacks;
            ++steps;
            inst.decay_timer -= decay_interval;
        }
        if (inst.current_stacks <= 0) {
            inst.current_stacks = 0;
            inst.decay_timer = 0.0f;
        }
    }

    // 同步到目标状态组件（经由服务，不直接写组件）
    const uint32_t status_id = inst.target_status_skill_id;
    if (status_id == 0) {
        return;
    }
    const bool has_status = SkillStatusService::HasStatus(registry, owner, status_id);
    if (has_status) {
        const int32_t existing = SkillStatusService::GetStacks(registry, owner, status_id);
        const int32_t delta = static_cast<int32_t>(inst.current_stacks) - existing;
        if (delta != 0) {
            (void)SkillStatusService::ModifyStacks(registry, owner, status_id,
                                                   static_cast<int16_t>(delta));
        }
        if (inst.current_stacks > 0) {
            // 刷新持续时间与元数据，同时保持叠加后的层数上限
            auto params = MakeMechanismStatusParams(inst, status_id);
            params.max_stacks =
                std::max<int16_t>(max_stacks, inst.current_stacks);
            params.stacks = inst.current_stacks;
            params.stack_policy = StatusStackPolicy::RefreshOnly;
            (void)SkillStatusService::ApplyStatus(registry, owner, params);
            // ApplyStatus RefreshOnly 可能保留旧层数，重新校准
            const int32_t after = SkillStatusService::GetStacks(registry, owner, status_id);
            if (after != inst.current_stacks) {
                (void)SkillStatusService::ModifyStacks(
                    registry, owner, status_id,
                    static_cast<int16_t>(inst.current_stacks - after));
            }
        }
    } else if (inst.current_stacks > 0) {
        auto params = MakeMechanismStatusParams(inst, status_id);
        params.max_stacks = std::max<int16_t>(max_stacks, inst.current_stacks);
        params.stacks = inst.current_stacks;
        params.stack_policy = StatusStackPolicy::RefreshOnly;
        (void)SkillStatusService::ApplyStatus(registry, owner, params);
    }
}

bool HasPlayerTag(const entt::registry &registry, entt::entity entity) {
    return registry.valid(entity) && registry.all_of<PlayerTag>(entity);
}

bool HasEnemyTag(const entt::registry &registry, entt::entity entity) {
    return registry.valid(entity) && registry.all_of<EnemyTag>(entity) &&
           !registry.all_of<PlayerTag>(entity);
}

// 明确基于 PlayerTag/EnemyTag 的阵营判定（回调内执行）。
bool IsAlly(const entt::registry &registry, entt::entity owner,
            entt::entity target) {
    if (target == owner) {
        return true;
    }
    if (HasPlayerTag(registry, owner)) {
        return HasPlayerTag(registry, target);
    }
    if (HasEnemyTag(registry, owner)) {
        return HasEnemyTag(registry, target);
    }
    return false;
}

bool PassesAuraFilter(const entt::registry &registry, entt::entity owner,
                      entt::entity target,
                      StatusMechanismTargetMode mode,
                      StatusMechanismFaction faction) {
    if (!registry.valid(target)) {
        return false;
    }
    // 先做阵营硬过滤
    switch (faction) {
    case StatusMechanismFaction::Player:
        if (!HasPlayerTag(registry, target)) {
            return false;
        }
        break;
    case StatusMechanismFaction::Enemy:
        if (!HasEnemyTag(registry, target)) {
            return false;
        }
        break;
    case StatusMechanismFaction::Any:
    case StatusMechanismFaction::Unknown:
    default:
        break;
    }

    // 再按 target_mode 判定与 owner 的关系
    switch (mode) {
    case StatusMechanismTargetMode::Self:
        return target == owner;
    case StatusMechanismTargetMode::AlliesOnly:
        return target != owner && IsAlly(registry, owner, target);
    case StatusMechanismTargetMode::EnemiesOnly:
        if (HasPlayerTag(registry, owner)) {
            return HasEnemyTag(registry, target);
        }
        if (HasEnemyTag(registry, owner)) {
            return HasPlayerTag(registry, target);
        }
        return HasEnemyTag(registry, target);
    case StatusMechanismTargetMode::SelfAndAllies:
        return target == owner || IsAlly(registry, owner, target);
    case StatusMechanismTargetMode::Unknown:
    default:
        return false;
    }
}

SkillStatusApplyParams MakeAuraChildParams(const MechanismInstance &inst) {
    SkillStatusApplyParams params;
    params.status_skill_id = inst.target_status_skill_id;
    // 光环子状态使用 StatusSkill 来源 + 父状态 ID，便于 P3-1 Tick 识别与清理
    params.source_kind = TriggerSourceKind::StatusSkill;
    params.source_id = inst.status_skill_id != 0
                           ? inst.status_skill_id
                           : EffectiveMechanismSourceId(inst);
    params.caster = inst.owner;
    params.stacks = 1;

    const StatusSkillDef *def = FindStatusDef(inst.target_status_skill_id);
    const int16_t def_max_stacks =
        def != nullptr && def->max_stacks > 0 ? def->max_stacks : 1;
    params.max_stacks = inst.max_stacks > 0 ? inst.max_stacks : def_max_stacks;
    const uint32_t def_flags = def != nullptr ? def->status_flags : 0u;
    params.status_flags = def_flags |
                          static_cast<uint32_t>(StatusFlags::IsAuraChild);
    params.stack_policy = StatusStackPolicy::RefreshOnly;
    params.duration = kAuraGraceDuration;
    params.remaining = kAuraGraceDuration;
    return params;
}

void ApplyAuraPulse(entt::registry &registry, entt::entity owner,
                    const MechanismInstance &inst, const SpatialHashGrid *grid) {
    if (!registry.valid(owner) || inst.radius <= 0.0f ||
        !std::isfinite(inst.radius) || inst.target_status_skill_id == 0) {
        return;
    }
    // 快照坐标：后续 ApplyStatus 回调期间组件池可能重排，不能持有 Position 指针。
    Position owner_pos{};
    {
        const auto *pos = registry.try_get<Position>(owner);
        if (pos == nullptr) {
            return;
        }
        owner_pos = *pos;
    }

    const auto params = MakeAuraChildParams(inst);
    const float radius_sq = inst.radius * inst.radius;
    const float owner_x = owner_pos.x;
    const float owner_y = owner_pos.y;

    auto handle_candidate = [&](entt::entity candidate, float cx, float cy) {
        if (!registry.valid(candidate)) {
            return;
        }
        const float dx = cx - owner_x;
        const float dy = cy - owner_y;
        if (dx * dx + dy * dy > radius_sq) {
            return;
        }
        if (!PassesAuraFilter(registry, owner, candidate, inst.target_mode,
                              inst.faction)) {
            return;
        }
        (void)SkillStatusService::ApplyStatus(registry, candidate, params);
    };

    if (grid != nullptr) {
        grid->query(owner_pos, inst.radius,
                    [&](entt::entity candidate, const Position &pos) {
                        handle_candidate(candidate, pos.x, pos.y);
                    });
        return;
    }

    // 网格缺失时退化为全量扫描，行为保持一致
    auto view = registry.view<Position>();
    for (const auto candidate : view) {
        const Position pos = view.get<Position>(candidate);
        handle_candidate(candidate, pos.x, pos.y);
    }
}

// AuraEmitter：固定 4Hz（0.25s）以 owner 为中心施加 0.60s 宽限光环子状态。
void TickAuraEmitter(entt::registry &registry, entt::entity owner,
                     MechanismInstance &inst, float dt,
                     const SpatialHashGrid *grid) {
    const int steps = ConsumeTicks(inst.aura_timer, dt, kAuraTickInterval);
    if (steps <= 0) {
        return;
    }
    for (int i = 0; i < steps; ++i) {
        ApplyAuraPulse(registry, owner, inst, grid);
    }
}

} // namespace

void PassiveMechanismSystem::Update(entt::registry &registry, float dt) {
    ZoneScopedN("PassiveMechanismSystem::Update");
    if (!SkillFrameworkConfig::IsCapabilitySystemEnabled()) {
        return;
    }
    if (!(dt > 0.0f) || !std::isfinite(dt)) {
        return;
    }
    const SpatialHashGrid *grid = nullptr;
    if (const auto *shared = GetSharedContext(registry)) {
        grid = shared->spatialGrid;
    }
    Update(registry, dt, grid);
}

void PassiveMechanismSystem::Update(entt::registry &registry, float dt,
                                    const SpatialHashGrid *grid) {
    ZoneScopedN("PassiveMechanismSystem::UpdateWithGrid");
    if (!SkillFrameworkConfig::IsCapabilitySystemEnabled()) {
        return;
    }
    if (!(dt > 0.0f) || !std::isfinite(dt)) {
        return;
    }

    // 固定容量收集实体，避免遍历期间 TriggerCast/ApplyStatus 创建新实体导致视图失效。
    std::array<entt::entity, kMaxMechanismEntities> entities{};
    uint32_t entity_count = 0;
    bool entity_overflow = false;
    for (const auto entity : registry.view<ActiveMechanismComponent>()) {
        if (entity_count < entities.size()) {
            entities[entity_count++] = entity;
        } else {
            entity_overflow = true;
        }
    }
    if (entity_overflow) {
        LOG_WARN("PassiveMechanismSystem::Update: entity buffer overflow ({}), "
                 "excess entities skipped this frame",
                 kMaxMechanismEntities);
    }

    for (uint32_t e = 0; e < entity_count; ++e) {
        const entt::entity entity = entities[e];
        if (!registry.valid(entity)) {
            continue;
        }
        const auto *initial_component =
            registry.try_get<ActiveMechanismComponent>(entity);
        if (initial_component == nullptr) {
            continue;
        }
        const uint8_t count = initial_component->ClampedCount();
        for (uint8_t i = 0; i < count; ++i) {
            // 每次迭代重新获取并快照机制；回调期间不持有组件引用或指针。
            if (!registry.valid(entity)) {
                break;
            }
            const auto *component =
                registry.try_get<ActiveMechanismComponent>(entity);
            if (component == nullptr || i >= component->ClampedCount()) {
                break;
            }
            const MechanismInstance identity = component->mechanisms[i];
            MechanismInstance inst = identity;
            // 规范 owner/caster：未显式指定时指向宿主实体；显式指定但已失效则跳过
            if (inst.owner == entt::null) {
                inst.owner = entity;
            }
            if (!registry.valid(inst.owner)) {
                continue;
            }
            if (inst.caster == entt::null) {
                inst.caster = inst.owner;
            }
            const entt::entity owner = inst.owner;
            switch (inst.kind) {
            case StatusMechanismKind::PeriodicPulse:
                TickPeriodicPulse(registry, owner, inst, dt);
                break;
            case StatusMechanismKind::StanceAccumulator:
                TickStanceAccumulator(registry, owner, inst, dt);
                break;
            case StatusMechanismKind::AuraEmitter:
                TickAuraEmitter(registry, owner, inst, dt, grid);
                break;
            case StatusMechanismKind::Unknown:
            default:
                // 未知机制安全跳过
                break;
            }
            CommitMechanismRuntimeState(registry, entity, i, identity, inst);
        }
    }
}

} // namespace NoMoreDay::systems
