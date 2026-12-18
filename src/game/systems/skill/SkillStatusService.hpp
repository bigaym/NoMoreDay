#pragma once

#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/data/TagRegistry.hpp"

#include <cstdint>
#include <entt/entity/registry.hpp>

namespace NoMoreDay {

// 状态技能施加参数。duration < 0 表示常驻状态；
// remaining < 0 时默认取 duration 作为初始剩余时间。
struct SkillStatusApplyParams {
    uint32_t status_skill_id = 0;
    TriggerSourceKind source_kind = TriggerSourceKind::None;
    uint32_t source_id = 0;
    entt::entity caster = entt::null;
    int16_t stacks = 1;
    int16_t max_stacks = 1;
    float duration = -1.0f;
    float remaining = -1.0f;
    uint32_t status_flags = 0;
    StatusStackPolicy stack_policy = StatusStackPolicy::RefreshOnly;
};

// 状态技能运行时统一入口。
// 所有增删、改层、消费与到期移除都会在成功变更后设置 StatsDirty。
// P1-1 只落地核心增删改查；完整两阶段 Tick（失效 caster 清理、原子清理附属规则与
// 到期派生施法）由 P3-1 在此扩展。
class SkillStatusService {
public:
    static constexpr uint8_t kMaxStatuses = SkillStatusComponent::kMaxStatuses;

    // 施加状态。返回是否被接受并产生写入；非法目标/非法 ID/满槽时返回 false。
    static bool ApplyStatus(entt::registry &registry, entt::entity target,
                            const SkillStatusApplyParams &params);

    // 调整指定状态层数，钳制在 [0, max_stacks]；降到 0 时移除该状态实例。
    static bool ModifyStacks(entt::registry &registry, entt::entity target,
                             uint32_t status_skill_id, int16_t delta);

    // 消费指定状态层数：层数不足时返回 false 且不修改；成功时扣除并返回 true。
    static bool ConsumeStacks(entt::registry &registry, entt::entity target,
                              uint32_t status_skill_id, int16_t amount);

    // 移除指定状态 ID 的全部实例。
    static bool RemoveById(entt::registry &registry, entt::entity target,
                           uint32_t status_skill_id);

    // 移除来自指定来源的全部状态实例。
    static bool RemoveBySource(entt::registry &registry, entt::entity target,
                               TriggerSourceKind source_kind,
                               uint32_t source_id);

    // 查询指定状态当前总层数；不存在返回 0。
    [[nodiscard]] static int32_t GetStacks(const entt::registry &registry,
                                           entt::entity target,
                                           uint32_t status_skill_id);

    // 查询目标是否存在生效中的指定状态。
    [[nodiscard]] static bool HasStatus(const entt::registry &registry,
                                        entt::entity target,
                                        uint32_t status_skill_id);

    // 原子清理状态的附属产物：移除该状态实例、按 (StatusSkill, status_id)
    // 清理 TriggerRule 并置 StatsDirty（供 Tick Phase B 与外部显式清理复用）。
    static void AtomicCleanupStatus(entt::registry &registry, entt::entity target,
                                    uint32_t status_skill_id);

    // 两阶段安全生命周期：Phase A 仅在视图内更新/收集事件并移除到期槽位；
    // Phase B 脱离视图后执行原子清理与 on_expire_skill_id 派生施法。
    // 记录元素谐振（3040）最近一次施放的伤害元素并刷新 5 秒窗口。
    static void RecordElementalHarmonyCast(entt::registry &registry,
                                           entt::entity caster, Tag tags);

    static void Tick(entt::registry &registry, float dt);

    [[nodiscard]] static bool IsValidStatusSkillId(uint32_t status_skill_id) {
        return status_skill_id >= SkillStatusComponent::kMinStatusSkillId &&
               status_skill_id <= SkillStatusComponent::kMaxStatusSkillId;
    }

    [[nodiscard]] static bool
    IsIndependentKeyEqual(const SkillStatusInstance &inst,
                          uint32_t status_skill_id,
                          TriggerSourceKind source_kind, uint32_t source_id,
                          entt::entity caster) {
        return inst.status_skill_id == status_skill_id &&
               inst.source_kind == source_kind && inst.source_id == source_id &&
               inst.caster == caster;
    }
};

} // namespace NoMoreDay
