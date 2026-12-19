#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/skill/ExecutedTag.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/contracts/CombatEventTypes.hpp"
#include "game/contracts/impl/CombatTelemetry.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

namespace {
constexpr const char *kDiagTriggerCooldown = "SKILL_GUARD_TRIGGER_CD";
constexpr const char *kDiagTriggerDepth = "SKILL_GUARD_TRIGGER_DEPTH";
constexpr const char *kDiagScopePolicy = "SKILL_GUARD_SCOPE_POLICY";
constexpr const char *kDiagTriggerSkillUnavailable =
    "SKILL_GUARD_TRIGGER_SKILL_UNAVAILABLE";
constexpr const char *kDiagTriggerManaBlocked = "SKILL_GUARD_TRIGGER_MANA";
} // namespace

void SkillSystem::HandleContractTriggerOnHit(entt::registry &registry,
                                             const CombatEvent &evt,
                                             entt::entity caster) {
        // Contract-driven trigger handling with guard rails.
        if (evt.skill_id != 0) {
          auto *active = registry.try_get<ActiveSkillsComponent>(caster);
          const SpecializedSkill *specialized =
              active ? FindSpecializedSkill(*active, evt.skill_id, -1) : nullptr;
          if (specialized) {
            auto &runtime =
                registry.get_or_emplace<SkillContractRuntimeComponent>(caster);
            runtime.version = kSkillContractRuntimeVersion;

            uint8_t parent_depth = SkillSystem::QueryCastDepth(evt.castId);
            if (evt.castId != 0 && parent_depth == 0) {
              auto exec_view = registry.view<SkillExecution>();
              for (auto exec_entity : exec_view) {
                const auto &exec = exec_view.get<SkillExecution>(exec_entity);
                if (exec.cast_id == evt.castId) {
                  parent_depth = exec.trigger_depth;
                  SkillSystem::RememberCastDepth(evt.castId, parent_depth);
                  break;
                }
              }
            }

            Vector2 trigger_target = {0.0f, 0.0f};
            if (registry.valid(evt.target) && registry.all_of<Position>(evt.target)) {
              const auto &pos = registry.get<Position>(evt.target);
              trigger_target = {pos.x, pos.y};
            } else if (registry.valid(caster) && registry.all_of<Position>(caster)) {
              const auto &pos = registry.get<Position>(caster);
              trigger_target = {pos.x, pos.y};
            }

#if COMBAT_TELEMETRY_ENABLED
            CombatTelemetry &telemetry = CombatTelemetry::Get();
            const bool telemetryEnabled = telemetry.IsRuntimeEnabled();
            auto recordTriggerAttempt = [&](uint8_t depth) {
              if (telemetryEnabled) {
                telemetry.RecordTriggerAttempt(depth);
              }
            };
            auto recordTriggerBlocked = [&](uint8_t depth) {
              if (telemetryEnabled) {
                telemetry.RecordTriggerBlocked(depth);
              }
            };
            auto recordTriggerDispatched = [&](uint8_t depth) {
              if (telemetryEnabled) {
                telemetry.RecordTriggerDispatched(depth);
              }
            };
#endif

            for (const auto &[node_id, points] : specialized->allocated_points) {
              if (points <= 0) {
                continue;
              }
              const auto *node_contract =
                  SkillRegistry::Get().GetNodeContract(evt.skill_id, node_id);
              if (!node_contract ||
                  node_contract->role != SpecNodeRole::Trigger) {
                continue;
              }
#if COMBAT_TELEMETRY_ENABLED
              recordTriggerAttempt(parent_depth);
#endif
              if (!SkillSystem::CanApplyScopePolicy(
                      registry, caster, evt.skill_id, evt.skill_id,
                      node_contract->scope_policy)) {
#if COMBAT_TELEMETRY_ENABLED
                recordTriggerBlocked(parent_depth);
#endif
                LogGuardBlocked(kDiagScopePolicy, evt.skill_id, node_id, caster,
                                "scope policy rejected");
                continue;
              }
              if (runtime.trigger_cooldowns.contains(node_id)) {
#if COMBAT_TELEMETRY_ENABLED
                recordTriggerBlocked(parent_depth);
#endif
                LogGuardBlocked(kDiagTriggerCooldown, evt.skill_id, node_id,
                                caster, "trigger cooldown active");
                continue;
              }
              if (parent_depth >= kMaxTriggerDepth) {
#if COMBAT_TELEMETRY_ENABLED
                recordTriggerBlocked(parent_depth);
#endif
                LogGuardBlocked(kDiagTriggerDepth, evt.skill_id, node_id, caster,
                                "max trigger depth reached");
                continue;
              }

              if (node_id == 513) {
                // 513 天诛 (Execution): 仅当目标拥有满层（5 层）命印时才触发——
                // 无命印或层数不足一律阻断，避免对无印目标无脑触发 300% 必爆主剑。
                bool hasFullFateMark = false;
                if (registry.valid(evt.target)) {
                  if (const auto *fx = registry.try_get<ActiveEffectsComponent>(evt.target)) {
                    if (const auto *fateMark = fx->GetByKind(BuffKind::FateMark)) {
                      hasFullFateMark = fateMark->stacks >= 5;
                    }
                  }
                }
                if (!hasFullFateMark) {
#if COMBAT_TELEMETRY_ENABLED
                  recordTriggerBlocked(parent_depth);
#endif
                  LogGuardBlocked(kDiagScopePolicy, evt.skill_id, node_id, caster,
                                  "target lacks full FateMark stacks");
                  continue;
                }
              }

              if (node_id == 635) {
                // 635 阵斩回响 (Array Echo): 仅当绝命法场处决敌人时触发
                const bool isExecuted = registry.valid(evt.target) &&
                    registry.all_of<ExecutedTag>(evt.target);
                if (!isExecuted) {
#if COMBAT_TELEMETRY_ENABLED
                  recordTriggerBlocked(parent_depth);
#endif
                  LogGuardBlocked(kDiagScopePolicy, evt.skill_id, node_id, caster,
                                  "target not executed");
                  continue;
                }
              }

              const uint32_t trigger_skill_id =
                  node_contract->trigger.trigger_skill_id;
              if (trigger_skill_id == 0) {
                continue;
              }
              const auto *trigger_skill =
                  SkillRegistry::Get().GetSkill(trigger_skill_id);
              if (!trigger_skill) {
#if COMBAT_TELEMETRY_ENABLED
                recordTriggerBlocked(parent_depth);
#endif
                LogGuardBlocked(kDiagTriggerSkillUnavailable, evt.skill_id,
                                node_id, caster, "trigger skill not found");
                continue;
              }
              if (!ProcBudgetManager::Get().RequestProc(
                      caster, ProcBudgetType::TriggerProc, 1.0f)) {
#if COMBAT_TELEMETRY_ENABLED
                recordTriggerBlocked(parent_depth);
#endif
                LogGuardBlocked(kDiagTriggerDepth, evt.skill_id, node_id, caster,
                                "proc budget denied");
                continue;
              }
              uint8_t trigger_depth = 0;
              const int spawn_result = SpawnTriggeredSkillExecution(
                  registry, caster, evt.skill_id, evt.castId, evt.tags,
                  evt.target, trigger_skill_id, trigger_skill,
                  node_contract->trigger.consumes_mana,
                  node_contract->trigger.effectiveness, node_id, parent_depth,
                  trigger_target, trigger_depth);
              if (spawn_result != 0) {
#if COMBAT_TELEMETRY_ENABLED
                recordTriggerBlocked(parent_depth);
#endif
                LogGuardBlocked(kDiagTriggerManaBlocked, evt.skill_id, node_id,
                                caster, "insufficient mana");
                continue;
              }
#if COMBAT_TELEMETRY_ENABLED
              recordTriggerDispatched(trigger_depth);
#endif
              if (node_contract->trigger.internal_cooldown > 0.0f) {
                runtime.trigger_cooldowns[node_id] =
                    node_contract->trigger.internal_cooldown;
              }
            }
          }
        }
}

} // namespace NoMoreDay
