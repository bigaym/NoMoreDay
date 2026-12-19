#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "core/math/ThreadSafeRandom.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/SkillPointAccess.hpp"
#include "game/foundation/data/SkillMechanicsRegistry.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "core/render/RenderTypes.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/BladeWardComponent.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/components/skill/SkillTreeDefs.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/CombatTelemetry.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/systems/modifier/EquipmentModifierAdapter.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/BehaviorInjectionRegistry.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/SkillManaSpend.hpp"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace NoMoreDay {

namespace {

static std::vector<std::pair<CombatEventType, uint32_t>> s_procHandlerIds;

constexpr uint8_t kMaxTriggerDepth = SkillSystemDetail::kMaxTriggerDepth;
constexpr const char *kDiagTriggerCooldown = "SKILL_GUARD_TRIGGER_CD";
constexpr const char *kDiagTriggerDepth = "SKILL_GUARD_TRIGGER_DEPTH";
constexpr const char *kDiagScopePolicy = "SKILL_GUARD_SCOPE_POLICY";
constexpr const char *kDiagTriggerSkillUnavailable =
    "SKILL_GUARD_TRIGGER_SKILL_UNAVAILABLE";
constexpr const char *kDiagTriggerManaBlocked = "SKILL_GUARD_TRIGGER_MANA";
// 973 过载护盾 on-hit 连锁闪电的内置冷却标记 Buff id。
constexpr const char *kOverloadIcdBuffId = "phantom_trance_overload_icd";

} // namespace

using SkillSystemDetail::FindSkillSlotById;
using SkillSystemDetail::LogGuardBlocked;
using SkillSystemDetail::PopulateActiveNodesFromSpecialized;
using SkillSystemDetail::ResolveEntityWorldPosition;

void SkillSystem::InitHooks() {
  if (s_hooksInitialized) {
    if (s_onSkillHitHandlerId != 0) {
      CombatEventDispatcher::Unregister(CombatEventType::OnSkillHit,
                                        s_onSkillHitHandlerId);
      s_onSkillHitHandlerId = 0;
    }
    if (s_onTakeDamageHandlerId != 0) {
      CombatEventDispatcher::Unregister(CombatEventType::OnTakeDamage,
                                        s_onTakeDamageHandlerId);
      s_onTakeDamageHandlerId = 0;
    }
    // 清空上一轮注册的通用 Proc 事件监听，避免重复注册导致单事件多次派发
    for (const auto &[evType, hid] : s_procHandlerIds) {
      CombatEventDispatcher::Unregister(evType, hid);
    }
    s_procHandlerIds.clear();
  }

  LOG_INFO("Initializing Skill Hooks...");
  SkillBehaviorRegistry::Initialize();
  ClearHooks();

  BehaviorInjectionRegistry::Init();

  // 0. Generic Behavior Injection
  AddPreCastHook([](entt::registry &registry, entt::entity execution_ent,
                    SkillExecution &exec) {
    if (exec.active_nodes.none())
      return;
    if (!registry.valid(exec.owner))
      return;

    const auto *tree = SkillRegistry::Get().GetSkillTree(exec.skill_id);
    if (!tree) {
      // Log warning only if strictly needed, otherwise silent return helps
      // robustness for dummy skills
      return;
    }

    for (size_t i = 0; i < exec.active_nodes.size(); ++i) {
      if (exec.active_nodes.test(i)) {
        uint32_t node_id = (exec.skill_id * 100) + (uint32_t)i;
        auto it = tree->nodes.find(node_id);
        if (it != tree->nodes.end()) {
          const auto &node = it->second;
          if (const auto behavior = SkillBehaviorIdFromString(node.behavior_id);
              behavior.has_value() && *behavior != SkillBehaviorId::None) {
            BehaviorInjectionRegistry::Apply(*behavior, registry, exec.owner);
          }
        }
      }
    }
  });

  // 1. Sword Intent & Empowered Logic
  AddPreCastHook([](entt::registry &registry, entt::entity execution_ent,
                    SkillExecution &exec) {
    entt::entity caster = exec.owner;
    if (!registry.valid(caster))
      return;

    if (registry.any_of<ShadowCastTag>(execution_ent))
      return;

    if (systems::BladeResourceService::ShouldAutoEmpowerOnCast(registry, caster) &&
        SkillSystem::ConsumeSwordIntent(
            registry, caster, SkillConstants::DEFAULT_MAX_SWORD_INTENT,
            exec.skill_id)) {
      exec.is_empowered = true;
      LOG_INFO("Skill {} empowered by Sword Intent for entity {}", exec.skill_id,
               static_cast<uint32_t>(caster));

      // Spawn Sword Intent Burst Visual Effect
      if (auto *pos = registry.try_get<Position>(caster)) {
        auto vfxEntity = registry.create();
        registry.emplace<Position>(vfxEntity, *pos);
        registry.emplace<VisualEffect>(
            vfxEntity,
            VisualEffect{
                .type = VisualEffectType::SwordIntentBurst,
                .timer = 0.0f,
                .lifeTime = 0.4f,
                .startScale = 0.2f,
                .endScale = 1.8f,
                .color = NoMoreDay::components::Colors::BLADE_CYAN});
      }
    }
  });

  // 2. Sword Intent Gain on Hit
  RegisterSkillHitHookInternal(s_onSkillHitHandlerId);
  SkillSystemDetail::RegisterSkillProcHooks(s_onTakeDamageHandlerId,
                                           s_procHandlerIds);

  s_hooksInitialized = true;
  LOG_INFO("Skill Hooks initialized. Skills are now loaded from "
           "SkillBehaviorRegistry.");
}

void SkillSystem::ShutdownHooks() {
  if (s_onSkillHitHandlerId != 0) {
    CombatEventDispatcher::Unregister(CombatEventType::OnSkillHit,
                                      s_onSkillHitHandlerId);
    s_onSkillHitHandlerId = 0;
  }
  if (s_onTakeDamageHandlerId != 0) {
    CombatEventDispatcher::Unregister(CombatEventType::OnTakeDamage,
                                      s_onTakeDamageHandlerId);
    s_onTakeDamageHandlerId = 0;
  }
  for (const auto &[evType, hid] : s_procHandlerIds) {
    CombatEventDispatcher::Unregister(evType, hid);
  }
  s_procHandlerIds.clear();

  ClearHooks();
  s_hooksInitialized = false;
}

} // namespace NoMoreDay
