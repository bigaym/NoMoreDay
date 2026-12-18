#include "game/systems/skill/SkillSystem.hpp"
#include "core/logging/Logger.hpp"
#include "core/math/ThreadSafeRandom.hpp"
#include "core/utils/FrameRateUtils.hpp" // Frame-rate independent utilities
#include "game/systems/physics/SpatialGrid.hpp"
#include "engine/render/GPUData.hpp"
#include "engine/render/GPUParticleSystem.hpp"
#include "engine/render/GPUSkillEffectSystem.hpp"
#include "engine/render/RenderSystem.hpp"
#include "engine/render/core/QualityTierManager.hpp"
#include "game/foundation/components/AIComponent.hpp" // For EnemyTag
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/Common.hpp" // For Position
#include "game/foundation/stats/EntityModifierState.hpp" // For kMovingSpeedThresholdSq
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/WhirlwindAura.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/SkillDefs.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/SkillPointAccess.hpp"
#include "engine/render/SkillVfxEvent.hpp"
#include "game/foundation/components/PlayerState.hpp" // For DashComponent
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/Stats.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/SkillMechanicsRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/stats/EntityModifierState.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/CombatTelemetry.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/systems/combat/CombatSystem.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/systems/modifier/EquipmentModifierAdapter.hpp"
#include "game/systems/modifier/SkillSpecModifierAdapter.hpp"
#include "game/systems/skill/AreaFieldDeliverySystem.hpp"
#include "game/systems/skill/BeamChannelDeliverySystem.hpp"
#include "game/systems/skill/ChainBranchDeliverySystem.hpp"
#include "game/systems/skill/MobilityDeliverySystem.hpp"
#include "game/systems/skill/BoomerangDeliverySystem.hpp"
#include "game/systems/skill/OrbitingSentinelDeliverySystem.hpp"
#include "game/systems/skill/BladeMasteryService.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillManaSpend.hpp"
#include "game/systems/skill/BehaviorInjectionRegistry.hpp"
#include "game/systems/skill/SkillCastConstraintService.hpp"
#include "game/systems/skill/behaviors/SkillBehaviorBase.hpp"
#include "game/systems/skill/behaviors/BloodSea.hpp"
#include "game/systems/skill/SummonCombatBridge.hpp"
#include "game/systems/skill/behaviors/FlowingThrust.hpp"
#include "game/systems/skill/behaviors/SevenStarSlashShared.hpp"
#include "game/systems/skill/behaviors/HeavenlySwordDescent.hpp"
#include "game/systems/skill/PersistentFieldSystem.hpp"
#include "game/systems/skill/behaviors/MindBlade.hpp"
#include "game/systems/skill/behaviors/BladeWardRuntime.hpp"
#include "game/systems/skill/behaviors/PhantomTrance.hpp"
#include "game/systems/skill/behaviors/SkillBehaviorRegistry.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/systems/skill/DataDrivenSkillExecutor.hpp"
#include "game/systems/skill/behaviors/SwordArray.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/ShadowDuplicationHook.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/SkillSpecializationBaker.hpp"
#include "raymath.h"
#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>


namespace NoMoreDay {

// Static scratch buffers to avoid per-frame allocations in hot paths
// (Replaced by local/thread_local buffers for safety and performance)

namespace {

static std::vector<std::pair<CombatEventType, uint32_t>> s_procHandlerIds;

constexpr uint8_t kMaxTriggerDepth = 2;
constexpr size_t kCastDepthRetention = 4096;
constexpr const char *kDiagTriggerCooldown = "SKILL_GUARD_TRIGGER_CD";
constexpr const char *kDiagTriggerDepth = "SKILL_GUARD_TRIGGER_DEPTH";
constexpr const char *kDiagScopePolicy = "SKILL_GUARD_SCOPE_POLICY";
constexpr const char *kDiagTriggerSkillUnavailable =
    "SKILL_GUARD_TRIGGER_SKILL_UNAVAILABLE";
constexpr const char *kDiagTriggerManaBlocked = "SKILL_GUARD_TRIGGER_MANA";
// 973 过载护盾 on-hit 连锁闪电的内置冷却标记 Buff id。
constexpr const char *kOverloadIcdBuffId = "phantom_trance_overload_icd";

uint8_t ResolveCurrentQualityTier() {
  auto &qualityManager = render::core::QualityTierManager::Get();
  if (!qualityManager.IsInitialized()) {
    return static_cast<uint8_t>(render::core::QualityTier::Medium);
  }
  return static_cast<uint8_t>(qualityManager.GetTier());
}

Vector2 ResolveEntityWorldPosition(const entt::registry &registry,
                                   entt::entity entity,
                                   Vector2 fallback = {0.0f, 0.0f}) {
  if (!registry.valid(entity) || !registry.all_of<Position>(entity)) {
    return fallback;
  }
  const auto &position = registry.get<Position>(entity);
  return {position.x, position.y};
}

const SpecializedSkill *FindSpecializedSkillContext(
    const ActiveSkillsComponent *active, const uint32_t skill_id) {
  if (!active) {
    return nullptr;
  }
  for (const auto &spec : active->specialized_slots) {
    if (spec.skill_id == skill_id) {
      return &spec;
    }
  }
  return nullptr;
}

uint8_t EncodeResistDebuffType(const ResistModel model) {
  switch (model) {
  case ResistModel::TypeA_Penetration:
    return static_cast<uint8_t>(SkillVfxResistDebuffType::TypeA);
  case ResistModel::TypeB_Shred:
    return static_cast<uint8_t>(SkillVfxResistDebuffType::TypeB);
  case ResistModel::TypeC_Exposure:
    return static_cast<uint8_t>(SkillVfxResistDebuffType::TypeC);
  case ResistModel::TypeD_StatToPenetration:
    return static_cast<uint8_t>(SkillVfxResistDebuffType::TypeD);
  case ResistModel::TypeE_CapSuppression:
    return static_cast<uint8_t>(SkillVfxResistDebuffType::TypeE);
  case ResistModel::None:
  default:
    return static_cast<uint8_t>(SkillVfxResistDebuffType::None);
  }
}

uint32_t BuildSkillVfxNodeRoleMask(const entt::registry &registry,
                                   entt::entity caster,
                                   const uint32_t skill_id) {
  if (!registry.valid(caster)) {
    return SkillVfxNodeRoleMask::None;
  }
  const auto *active = registry.try_get<ActiveSkillsComponent>(caster);
  const SpecializedSkill *specialized =
      FindSpecializedSkillContext(active, skill_id);
  if (!specialized) {
    return SkillVfxNodeRoleMask::None;
  }

  const uint32_t activeTransmuter =
      SkillSystem::GetActiveTransmuterNode(registry, caster, skill_id);
  uint32_t mask = SkillVfxNodeRoleMask::None;
  for (const auto &[node_id, points] : specialized->allocated_points) {
    if (points <= 0) {
      continue;
    }
    const auto *node_contract = SkillRegistry::Get().GetNodeContract(skill_id, node_id);
    if (!node_contract) {
      continue;
    }
    switch (node_contract->role) {
    case SpecNodeRole::Keystone:
      mask |= SkillVfxNodeRoleMask::Keystone;
      break;
    case SpecNodeRole::Trigger:
      mask |= SkillVfxNodeRoleMask::Trigger;
      break;
    case SpecNodeRole::Synergy:
      mask |= SkillVfxNodeRoleMask::Synergy;
      break;
    case SpecNodeRole::Transmuter:
      if (activeTransmuter == 0 || node_id == activeTransmuter) {
        mask |= SkillVfxNodeRoleMask::Transmuter;
      }
      break;
    case SpecNodeRole::Passive:
    default:
      break;
    }
  }
  return mask;
}

uint8_t ResolveSkillVfxElementType(const entt::registry &registry,
                                   entt::entity caster,
                                   const uint32_t skill_id,
                                   const Tag effective_tags) {
  if (!registry.valid(caster)) {
    return SkillSystem::EncodeSkillVfxElementType(effective_tags);
  }

  const uint32_t activeTransmuter =
      SkillSystem::GetActiveTransmuterNode(registry, caster, skill_id);
  if (activeTransmuter != 0) {
    const auto *tree = SkillRegistry::Get().GetSkillTree(skill_id);
    if (tree) {
      if (auto it = tree->nodes.find(activeTransmuter); it != tree->nodes.end()) {
        const uint8_t nodeElement =
            SkillSystem::ResolveSkillVfxElementTypeFromTags(
                effective_tags, it->second.add_tags);
        if (nodeElement != static_cast<uint8_t>(SkillVfxElementType::Physical)) {
          return nodeElement;
        }
      }
    }
  }
  return SkillSystem::EncodeSkillVfxElementType(effective_tags);
}

uint8_t ResolveSkillVfxResistDebuffType(const entt::registry &registry,
                                        entt::entity caster,
                                        const uint32_t skill_id) {
  if (!registry.valid(caster)) {
    return static_cast<uint8_t>(SkillVfxResistDebuffType::None);
  }
  const auto *active = registry.try_get<ActiveSkillsComponent>(caster);
  const SpecializedSkill *specialized =
      FindSpecializedSkillContext(active, skill_id);
  if (!specialized) {
    return static_cast<uint8_t>(SkillVfxResistDebuffType::None);
  }

  const uint32_t activeTransmuter =
      SkillSystem::GetActiveTransmuterNode(registry, caster, skill_id);
  if (activeTransmuter != 0) {
    const auto *node_contract =
        SkillRegistry::Get().GetNodeContract(skill_id, activeTransmuter);
    if (node_contract) {
      const uint8_t encoded = EncodeResistDebuffType(node_contract->resist_model);
      if (encoded != static_cast<uint8_t>(SkillVfxResistDebuffType::None)) {
        return encoded;
      }
    }
  }

  for (const auto &[node_id, points] : specialized->allocated_points) {
    if (points <= 0) {
      continue;
    }
    const auto *node_contract = SkillRegistry::Get().GetNodeContract(skill_id, node_id);
    if (!node_contract) {
      continue;
    }
    const uint8_t encoded = EncodeResistDebuffType(node_contract->resist_model);
    if (encoded != static_cast<uint8_t>(SkillVfxResistDebuffType::None)) {
      return encoded;
    }
  }

  return static_cast<uint8_t>(SkillVfxResistDebuffType::None);
}

} // namespace

SkillExecutionContext BuildSkillVfxContext(entt::registry &registry,
                                           const SkillExecution &exec) {
  SkillExecutionContext context = {};
  context.skill_id = exec.skill_id;
  context.cast_id = exec.cast_id;
  context.is_empowered = exec.is_empowered;
  context.is_shadow_cast =
      registry.valid(exec.owner) && registry.any_of<ShadowCastTag>(exec.owner);
  context.caster = exec.owner;
  context.origin = ResolveEntityWorldPosition(registry, exec.owner, exec.target_pos);
  context.target = exec.target_pos;
  if (context.target.x == 0.0f && context.target.y == 0.0f) {
    context.target = context.origin;
  }
  context.effective_tags =
      (registry.valid(exec.owner))
          ? SkillSystem::GetEffectiveSkillTags(registry, exec.owner, exec.skill_id)
          : Tag::None;
  context.node_role_mask =
      BuildSkillVfxNodeRoleMask(registry, exec.owner, exec.skill_id);
  context.element_type = ResolveSkillVfxElementType(
      registry, exec.owner, exec.skill_id, context.effective_tags);
  context.resist_debuff_type =
      ResolveSkillVfxResistDebuffType(registry, exec.owner, exec.skill_id);
  return context;
}

SkillExecutionContext BuildSkillVfxContextFromEvent(entt::registry &registry,
                                                    entt::entity caster,
                                                    uint32_t skill_id,
                                                    uint64_t cast_id,
                                                    Vector2 target,
                                                    Tag tags = Tag::None) {
  SkillExecutionContext context = {};
  context.skill_id = skill_id;
  context.cast_id = cast_id;
  context.caster = caster;
  context.origin = ResolveEntityWorldPosition(registry, caster, target);
  context.target = target;
  context.effective_tags = (tags != Tag::None)
                               ? tags
                               : (registry.valid(caster)
                                      ? SkillSystem::GetEffectiveSkillTags(
                                            registry, caster, skill_id)
                                      : Tag::None);
  context.node_role_mask = BuildSkillVfxNodeRoleMask(registry, caster, skill_id);
  context.element_type =
      ResolveSkillVfxElementType(registry, caster, skill_id, context.effective_tags);
  context.resist_debuff_type =
      ResolveSkillVfxResistDebuffType(registry, caster, skill_id);
  return context;
}

void EmitSkillVfxEvent(const SkillExecutionContext &context,
                       const SkillVfxEventType type,
                       const float intensity = 1.0f,
                       const uint32_t nodeRoleMask = 0u) {
  if (context.skill_id == 0) {
    return;
  }

  SkillVfxEvent event = {};
  event.skillId = context.skill_id;
  event.castId = context.cast_id;
  event.type = type;
  event.origin = context.origin;
  event.target = context.target;
  event.nodeRoleMask = context.node_role_mask | nodeRoleMask;
  event.qualityTier = ResolveCurrentQualityTier();
  event.intensity = std::clamp(intensity, 0.25f, 3.0f);
  event.elementType = context.element_type;
  event.resistDebuffType = context.resist_debuff_type;
  event.vfxIdHash = context.vfx_id_hash;
  systems::GPUSkillEffectSystem::Get().SubmitSkillEvent(event);

  if (type == SkillVfxEventType::CastStart) {
    if (HasSkillVfxNodeRole(event.nodeRoleMask, SkillVfxNodeRoleMask::Transmuter)) {
      SkillVfxEvent transmuterEvent = event;
      transmuterEvent.type = SkillVfxEventType::TransmuterSwitch;
      systems::GPUSkillEffectSystem::Get().SubmitSkillEvent(transmuterEvent);
    }
    if (HasSkillVfxNodeRole(event.nodeRoleMask, SkillVfxNodeRoleMask::Keystone)) {
      SkillVfxEvent keystoneEvent = event;
      keystoneEvent.type = SkillVfxEventType::KeystoneActivate;
      systems::GPUSkillEffectSystem::Get().SubmitSkillEvent(keystoneEvent);
    }
  }
}

namespace {

const SpecializedSkill *FindSpecializedSkill(const ActiveSkillsComponent &active,
                                             uint32_t skill_id,
                                             int preferred_slot) {
  if (preferred_slot >= 0 &&
      preferred_slot < static_cast<int>(active.specialized_slots.size())) {
    const auto &spec = active.specialized_slots[preferred_slot];
    if (spec.skill_id == skill_id) {
      return &spec;
    }
  }
  for (const auto &spec : active.specialized_slots) {
    if (spec.skill_id == skill_id) {
      return &spec;
    }
  }
  return nullptr;
}

int FindSkillSlotById(const ActiveSkillsComponent &active, uint32_t skill_id) {
  for (int i = 0; i < static_cast<int>(active.slots.size()); ++i) {
    if (active.slots[i].id == skill_id) {
      return i;
    }
  }
  return -1;
}

uint32_t ResolveActiveKeystoneByGroup(const SpecializedSkill &specialized,
                                      uint32_t skill_id,
                                      uint8_t exclusion_group) {
  if (exclusion_group == 0) {
    return 0;
  }

  uint32_t selected_node = 0;
  for (const auto &[candidate_node_id, points] : specialized.allocated_points) {
    if (points <= 0) {
      continue;
    }
    const auto *candidate_contract =
        SkillRegistry::Get().GetNodeContract(skill_id, candidate_node_id);
    if (!candidate_contract) {
      continue;
    }
    if (candidate_contract->keystone_exclusion_group != exclusion_group) {
      continue;
    }
    if (selected_node == 0 || candidate_node_id < selected_node) {
      selected_node = candidate_node_id;
    }
  }
  return selected_node;
}

void PopulateActiveNodesFromSpecialized(const SpecializedSkill *specialized,
                                        SkillExecution &exec) {
  if (!specialized) {
    return;
  }
  for (auto const &[node_id, points] : specialized->allocated_points) {
    if (points <= 0) {
      continue;
    }
    const uint32_t bit_idx = node_id % 100;
    if (bit_idx < 128) {
      exec.active_nodes.set(bit_idx);
    }
  }
}

void LogGuardBlocked(const char *code, uint32_t skill_id, uint32_t node_id,
                     entt::entity caster, const char *reason) {
  LOG_WARN("[{}] skill={} node={} caster={} reason={}", code, skill_id, node_id,
           static_cast<uint32_t>(caster), reason ? reason : "");
}

void TickTriggerCooldowns(SkillContractRuntimeComponent &runtime, float dt) {
  for (auto it = runtime.trigger_cooldowns.begin();
       it != runtime.trigger_cooldowns.end();) {
    it->second -= dt;
    if (it->second <= 0.0f) {
      it = runtime.trigger_cooldowns.erase(it);
    } else {
      ++it;
    }
  }
}

} // namespace

uint8_t SkillSystem::EncodeSkillVfxElementType(const Tag tags) {
  if (HasTag(tags, Tag::Void)) {
    return static_cast<uint8_t>(SkillVfxElementType::Void);
  }
  if (HasTag(tags, Tag::Lightning)) {
    return static_cast<uint8_t>(SkillVfxElementType::Lightning);
  }
  if (HasTag(tags, Tag::Cold)) {
    return static_cast<uint8_t>(SkillVfxElementType::Cold);
  }
  if (HasTag(tags, Tag::Fire)) {
    return static_cast<uint8_t>(SkillVfxElementType::Fire);
  }
  return static_cast<uint8_t>(SkillVfxElementType::Physical);
}

uint8_t SkillSystem::ResolveSkillVfxElementTypeFromTags(
    const Tag effectiveTags, const Tag transmuterTags) {
  const uint8_t transmuterElement = EncodeSkillVfxElementType(transmuterTags);
  if (transmuterElement !=
      static_cast<uint8_t>(SkillVfxElementType::Physical)) {
    return transmuterElement;
  }
  return EncodeSkillVfxElementType(effectiveTags);
}

struct SkillSystem::CastTrackingContext {
  mutable std::shared_mutex mutex;
  std::unordered_map<uint64_t, uint8_t> cast_depth;
  std::unordered_map<uint64_t, float> cast_trigger_effectiveness;
  std::deque<uint64_t> cast_depth_order;
  std::atomic<uint64_t> next_cast_id{1};
};

SkillSystem::CastTrackingContext &SkillSystem::GetCastTrackingContext() {
  static CastTrackingContext context;
  return context;
}

void SkillSystem::RememberCastDepth(uint64_t cast_id, uint8_t depth,
                                    float trigger_effectiveness) {
  if (cast_id == 0) {
    return;
  }

  auto &tracking = GetCastTrackingContext();
  std::unique_lock<std::shared_mutex> lock(tracking.mutex);
  tracking.cast_depth[cast_id] = depth;
  if (trigger_effectiveness >= 0.0f) {
    tracking.cast_trigger_effectiveness[cast_id] =
        (std::max)(0.0f, trigger_effectiveness);
  } else if (!tracking.cast_trigger_effectiveness.contains(cast_id)) {
    tracking.cast_trigger_effectiveness[cast_id] = 1.0f;
  }

  if (auto existing = std::find(tracking.cast_depth_order.begin(),
                                tracking.cast_depth_order.end(), cast_id);
      existing != tracking.cast_depth_order.end()) {
    tracking.cast_depth_order.erase(existing);
  }
  tracking.cast_depth_order.push_back(cast_id);
  while (tracking.cast_depth_order.size() > kCastDepthRetention) {
    const uint64_t stale = tracking.cast_depth_order.front();
    tracking.cast_depth_order.pop_front();
    tracking.cast_depth.erase(stale);
    tracking.cast_trigger_effectiveness.erase(stale);
  }
}

uint8_t SkillSystem::QueryCastDepth(uint64_t cast_id) {
  if (cast_id == 0) {
    return 0;
  }

  const auto &tracking = GetCastTrackingContext();
  std::shared_lock<std::shared_mutex> lock(tracking.mutex);
  if (auto it = tracking.cast_depth.find(cast_id);
      it != tracking.cast_depth.end()) {
    return it->second;
  }
  return 0;
}

float SkillSystem::QueryTriggerEffectiveness(uint64_t cast_id) {
  if (cast_id == 0) {
    return 1.0f;
  }

  const auto &tracking = GetCastTrackingContext();
  std::shared_lock<std::shared_mutex> lock(tracking.mutex);
  if (auto it = tracking.cast_trigger_effectiveness.find(cast_id);
      it != tracking.cast_trigger_effectiveness.end()) {
    return it->second;
  }
  return 1.0f;
}

uint64_t SkillSystem::NextCastId() {
  return GetCastTrackingContext().next_cast_id.fetch_add(
      1, std::memory_order_relaxed);
}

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
  s_onSkillHitHandlerId = CombatEventDispatcher::Register(
      CombatEventType::OnSkillHit,
      [](entt::registry &registry, const CombatEvent &evt) {
        // evt.source is the actual caster (fixed in DamagePipeline)
        entt::entity caster = evt.source;

        if (!registry.valid(caster)) {
          return;
        }

        // 集中号令 (Node 314)：记录最近一次命中目标 (排除灵剑自身的命中)
        if (evt.skill_id != 3 && evt.summon_source_skill != 3 && registry.valid(evt.target)) {
          if (auto *bf = registry.try_get<BladeFormationComponent>(caster)) {
            if (bf->has_concentrate) {
              bf->last_skill_hit_target = evt.target;
            }
          }
        }

        // ProcEngine unified trigger dispatch on skill hit
        ProcEngine::DispatchEvent(registry, caster, evt);

        if (evt.skill_id != 0) {
          Vector2 impact = ResolveEntityWorldPosition(
              registry, evt.target, ResolveEntityWorldPosition(registry, caster));
          SkillExecutionContext hitContext = BuildSkillVfxContextFromEvent(
              registry, caster, evt.skill_id, evt.castId, impact, evt.tags);
          EmitSkillVfxEvent(hitContext, SkillVfxEventType::TriggerProc,
                            evt.isCrit ? 1.15f : 1.0f);
        }

        BladeResourceComponent *resource = registry.try_get<BladeResourceComponent>(caster);
        SwordIntentComponent *intent = registry.try_get<SwordIntentComponent>(caster);
        // 二次命中（冰爆/连锁等衍生伤害，带 SecondaryHit 标记）不参与命中回资源，
        // 防止单次施放的衍生伤害重复累积剑意/剑流层数。
        if ((resource || intent) && HasTag(evt.tags, Tag::Hit) &&
            !HasTag(evt.tags, Tag::SecondaryHit)) {
          bool gain_stack = false;
          const float current_time = static_cast<float>(GetTime());
          const bool is_continuous =
              HasTag(evt.tags, Tag::Channeled) || HasTag(evt.tags, Tag::Aura);

          // Use cast_id if available, otherwise fallback to skill_id.
          const uint64_t tracking_key =
              (evt.castId != 0) ? evt.castId : static_cast<uint64_t>(evt.skill_id);
          auto &tracking = resource != nullptr ? resource->hit_tracking[tracking_key]
                                              : intent->hit_tracking[tracking_key];

          if (is_continuous) {
            // Continuous Skills: Max 1 stack per second per cast.
            const float time_since_last_gain =
                current_time - tracking.last_gain_time;
            if (time_since_last_gain >= 1.0f) {
              gain_stack = true;
              tracking.last_gain_time = current_time;
              tracking.stacks_gained++;
            }
          } else if (tracking.stacks_gained == 0) {
            // Instant/Hit Skills: One stack per cast.
            gain_stack = true;
            tracking.last_gain_time = current_time;
            tracking.stacks_gained++;
          }

          if (resource != nullptr &&
              resource->kind == BladeResourceKind::SwordFlow &&
              evt.skill_id == 10) {
            gain_stack = false;
          }

          if (gain_stack) {
            SkillSystem::GainSwordIntent(registry, caster, 1, evt.skill_id);
          }

          skills::HeavenlySwordDescent::HandleLinkedHit(registry, evt);
          skills::BloodSea::HandleLinkedHit(registry, evt);

          if (resource != nullptr && resource->kind == BladeResourceKind::Bloodthirst &&
              HasTag(evt.tags, Tag::Melee)) {
            const uint64_t tracking_key =
                (evt.castId != 0) ? evt.castId : static_cast<uint64_t>(evt.skill_id);
            (void)systems::BladeResourceService::TryGainBloodthirstOnLowLifeMeleeHit(
                registry, caster, tracking_key, current_time, evt.skill_id);
          }

          if (evt.isCrit && resource != nullptr &&
              resource->kind == BladeResourceKind::SwordFlow) {
            const float proc_roll =
                static_cast<float>(GetRandomValue(0, 1000)) / 1000.0f;
            if (systems::BladeResourceService::TryGrantSwordFlowCritBonus(
                    registry, caster, evt.skill_id, current_time, proc_roll)) {
              SkillExecutionContext procContext = BuildSkillVfxContextFromEvent(
                  registry, caster, evt.skill_id, evt.castId,
                  ResolveEntityWorldPosition(registry, caster), evt.tags);
              EmitSkillVfxEvent(procContext, SkillVfxEventType::TriggerProc,
                               1.25f);
            }
          }
        }

        // Unified Sword Step linkage: on-hit mana return and crit extension.
        // 二次命中（SecondaryHit）不触发御剑步回蓝，与主命中资源口径保持一致。
        if (HasTag(evt.tags, Tag::Hit) && !HasTag(evt.tags, Tag::SecondaryHit) &&
            registry.any_of<PhaseTag>(caster)) {
          auto *effects = registry.try_get<ActiveEffectsComponent>(caster);
          BuffEffect *swift =
              effects ? effects->Get(BuffId::SwordStep) : nullptr;
          if (swift != nullptr && swift->remaining > 0.0f) {
            if (auto *stats = registry.try_get<CombatStats>(caster)) {
              stats->mana = std::min(stats->max_mana, stats->mana + 1.0f);
              (void)registry.get_or_emplace<StatsDirty>(caster);
            }
            if (evt.isCrit) {
              swift->remaining =
                  std::min(swift->duration + 0.5f, swift->remaining + 0.2f);
            }
          }
        }

        // 附魔窗口：绝影绝剑形态结束后，近战命中按附魔元素概率施加控制。
        // 0.3 为当前策划近似值，后续可改为数据驱动。
        if (HasTag(evt.tags, Tag::Melee) && registry.valid(evt.target)) {
          const auto *pt = registry.try_get<PhantomTranceComponent>(caster);
          if (pt != nullptr && pt->enchant_remaining > 0.0f &&
              pt->enchant_tag != Tag::None) {
            systems::AilmentApplyRequest enchantAilment{};
            enchantAilment.source = caster;
            enchantAilment.stacks = 1;
            if (pt->enchant_tag == Tag::Cold) {
              enchantAilment.ailment = AilmentType::Freeze;
              enchantAilment.magnitude = 1.0f;
              enchantAilment.duration = 1.5f;
            } else if (pt->enchant_tag == Tag::Lightning) {
              enchantAilment.ailment = AilmentType::Shock;
              enchantAilment.magnitude = 15.0f;
              enchantAilment.duration = 4.0f;
            }
            if (enchantAilment.ailment != AilmentType::None) {
              enchantAilment.trigger_depth = evt.trigger_depth;
              const float enchantRoll =
                  static_cast<float>(GetRandomValue(0, 1000)) / 1000.0f;
              if (enchantRoll < 0.3f) {
                (void)systems::AilmentApplier::Apply(registry, evt.target,
                                                     enchantAilment);
              }
            }
          }
        }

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
              float trigger_mana_spent = 0.0f;
              if (node_contract->trigger.consumes_mana) {
                // 统一结算：优先取烘焙档案（已含专精与装备降耗）；未入槽而
                // 未烘焙的触发技能回退静态法耗，再叠加装备降耗乘算。
                const EffectiveSkillProfile trigger_profile =
                    GetEffectiveSkillProfile(registry, caster, trigger_skill_id);
                float trigger_mana_cost =
                    trigger_profile.valid
                        ? trigger_profile.effective_mana_cost
                        : trigger_skill->mana_cost *
                              EquipmentModifierAdapter::GetEquippedManaCostMultiplier(
                                  registry, caster, trigger_skill_id,
                                  trigger_skill->tags);
                if (auto *stats = registry.try_get<CombatStats>(caster)) {
                  if (stats->mana < trigger_mana_cost) {
#if COMBAT_TELEMETRY_ENABLED
                    recordTriggerBlocked(parent_depth);
#endif
                    LogGuardBlocked(kDiagTriggerManaBlocked, evt.skill_id,
                                    node_id, caster, "insufficient mana");
                    continue;
                  }
                  trigger_mana_spent = systems::SpendManaAndEmit(
                      registry, caster, stats->mana, trigger_mana_cost,
                      trigger_skill_id, parent_depth);
                }
              }

              auto trigger_exec_entity = registry.create();
              registry.emplace<LocalLevelTag>(trigger_exec_entity);
              auto &trigger_exec =
                  registry.emplace<SkillExecution>(trigger_exec_entity);
              trigger_exec.skill_id = trigger_skill_id;
              trigger_exec.owner = caster;
              trigger_exec.slot_index =
                  active ? FindSkillSlotById(*active, trigger_skill_id) : -1;
              trigger_exec.target_pos = trigger_target;
              trigger_exec.cast_id = SkillSystem::NextCastId();
              trigger_exec.state = SkillState::Preparing;
              trigger_exec.timer = 0.0f;
              trigger_exec.trigger_depth = static_cast<uint8_t>(parent_depth + 1);
              trigger_exec.trigger_effectiveness =
                  (std::max)(0.0f, node_contract->trigger.effectiveness);
              trigger_exec.target_entity = evt.target;
              {
                const EffectiveSkillProfile trigger_eff =
                    GetEffectiveSkillProfile(registry, caster, trigger_skill_id);
                trigger_exec.cast_tags = trigger_eff.valid
                                             ? trigger_eff.effective_tags
                                             : trigger_skill->tags;
              }
              trigger_exec.cast_mana_cost = trigger_mana_spent;
              SkillSystem::RememberCastDepth(trigger_exec.cast_id,
                                             trigger_exec.trigger_depth,
                                             trigger_exec.trigger_effectiveness);
#if COMBAT_TELEMETRY_ENABLED
              recordTriggerDispatched(trigger_exec.trigger_depth);
#endif

              if (active) {
                const SpecializedSkill *trigger_specialized =
                    FindSpecializedSkill(*active, trigger_skill_id, -1);
                PopulateActiveNodesFromSpecialized(trigger_specialized,
                                                   trigger_exec);
              }

              if (node_contract->trigger.internal_cooldown > 0.0f) {
                runtime.trigger_cooldowns[node_id] =
                    node_contract->trigger.internal_cooldown;
              }

              LOG_INFO(
                  "Trigger dispatched: caster={} source_skill={} node={} "
                  "trigger_skill={} depth={}",
                  static_cast<uint32_t>(caster), evt.skill_id, node_id,
                  trigger_skill_id, trigger_exec.trigger_depth);

              const SkillExecutionContext triggerContext =
                  BuildSkillVfxContextFromEvent(registry, caster, evt.skill_id,
                                                evt.castId, trigger_target,
                                                evt.tags);
              EmitSkillVfxEvent(triggerContext, SkillVfxEventType::TriggerProc,
                                1.05f, SkillVfxNodeRoleMask::Trigger);

              const SkillExecutionContext triggeredSkillContext =
                  BuildSkillVfxContextFromEvent(
                      registry, caster, trigger_skill_id, trigger_exec.cast_id,
                      trigger_target);
              EmitSkillVfxEvent(triggeredSkillContext,
                                SkillVfxEventType::CastStart, 0.9f);
            }
          }
        }

        // 触发链防护：仅主命中（trigger_depth==0 且非 SecondaryHit 标记）允许进入
        // 行为层 per-hit 副作用。两类衍生命中均被排除：
        // 1) 触发施法（TriggerCast，depth>=1，如反击/未来触发规则）派生的命中；
        // 2) 冰爆(271)/连锁(273)等直连 ResolveDamage 的二次伤害（depth 恒 0，
        //    由生产侧 additional_tags 携带 SecondaryHit 标记识别）。
        // 目的：阻断烙印/回剑意/传染/引爆等节点的触发链自我放大。
        // ProcEngine 经 OnDealDamage/OnCrit 等独立事件监听（上方仅显式转发），不受影响。
        if (evt.skill_id != 0 && evt.trigger_depth == 0 &&
            !HasTag(evt.tags, Tag::SecondaryHit)) {
          if (auto hitFunc = SkillBehaviorRegistry::GetHit(evt.skill_id)) {
            hitFunc(registry, evt.source, evt.target, evt.tags, evt.isCrit);
          }
        }
        if (evt.summon_source_skill != 0 && evt.summon_source_skill != evt.skill_id &&
            evt.trigger_depth == 0 && !HasTag(evt.tags, Tag::SecondaryHit)) {
          if (auto summonHitFunc = SkillBehaviorRegistry::GetHit(evt.summon_source_skill)) {
            summonHitFunc(registry, evt.source, evt.target, evt.tags, evt.isCrit);
          }
        }
      },
      50);

  // 3. Unified Proc Engine (Defensive / OnTakeDamage)
  s_onTakeDamageHandlerId = CombatEventDispatcher::Register(
      CombatEventType::OnTakeDamage,
      [](entt::registry &registry, const CombatEvent &evt) {
        if (!registry.valid(evt.source))
          return;
        ProcEngine::DispatchEvent(registry, evt.source, evt);

        // 973 过载护盾：疾空惊雷形态内「受击」概率反击连锁闪电并施加感电。
        // 设计语义为受击触发；以受击者身上的无属性标记 Buff 作为内置冷却
        // (默认 0.5s，可从 skill_mechanics 读取)，随通用 Buff 生命周期自然过期。
        //
        // 此处刻意保持同步 ResolveDamage，不改为 P1 延迟队列：OnTakeDamage 的派发
        // 位于 Execute 结算尾段（SettlementFrame 深度 1），连锁反伤自身也是一次
        // SecondaryProc；同步执行保证 ICD 标记在本次受击返回前即生效，避免同帧
        // 多次受击重复触发 973。改为延迟入队虽已具备 P2/P3 快照与结算帧（技术上
        // 可行），但会因 FIFO 与重入深度上限语义改变反伤/反击的因果顺序，属后续
        // 架构统一项而非本次必须。
        const auto *pt = registry.try_get<PhantomTranceComponent>(evt.source);
        if (pt == nullptr || pt->remaining <= 0.0f ||
            pt->params.overload_speed_pct <= 0.0f || !registry.valid(evt.target) ||
            evt.source == evt.target) {
          return;
        }
        auto *victim_effects = registry.try_get<ActiveEffectsComponent>(evt.source);
        if (victim_effects != nullptr) {
          for (const auto &effect : victim_effects->effects) {
            if (effect.id == kOverloadIcdBuffId && effect.remaining > 0.0f) {
              return;
            }
          }
        }
        const auto &mechanics = data::SkillMechanicsRegistry::Get();
        const float chain_chance =
            mechanics.GetFloat(9, 973, "on_hit_chain_chance", 0.3f);
        const float chain_pct = mechanics.GetFloat(9, 973, "on_hit_chain_pct", 0.4f);
        const float chain_icd = mechanics.GetFloat(9, 973, "on_hit_chain_icd", 0.5f);
        const float chain_roll =
            static_cast<float>(GetRandomValue(0, 1000)) / 1000.0f;
        if (chain_roll >= chain_chance) {
          return;
        }
        const auto *stats = registry.try_get<CombatStats>(evt.source);
        const float base_damage =
            stats ? (stats->min_weapon_damage + stats->max_weapon_damage) * 0.5f
                  : 0.0f;
        if (base_damage > 0.0f) {
          DamagePool pool;
          pool.Add(Tag::Lightning, base_damage * chain_pct);
          DamageRequest chain_request;
          chain_request.origin = DamageOrigin::SecondaryProc;
          chain_request.attacker = evt.source;
          chain_request.defender = evt.target;
          chain_request.skill_id = skills::PhantomTrance::kSkillId;
          chain_request.base_pool = pool;
          // 二次命中标记：避免连锁伤害再次驱动近战附魔/过载/剑步回蓝。
          chain_request.additional_tags = Tag::Hit | Tag::SecondaryHit;
          (void)ResolveDamage(registry, chain_request, evt.source);
        }
        systems::AilmentApplyRequest chain_shock{};
        chain_shock.ailment = AilmentType::Shock;
        chain_shock.source = evt.source;
        chain_shock.magnitude = 15.0f;
        chain_shock.duration = 4.0f;
        chain_shock.stacks = 1;
        chain_shock.trigger_depth = evt.trigger_depth;
        (void)systems::AilmentApplier::Apply(registry, evt.target, chain_shock);

        BuffEffect icd_marker;
        icd_marker.id = kOverloadIcdBuffId;
        icd_marker.name = "Overload";
        icd_marker.type = BuffType::None;
        icd_marker.duration = chain_icd;
        icd_marker.remaining = chain_icd;
        icd_marker.source = evt.source;
        auto &effects_ref =
            (victim_effects != nullptr)
                ? *victim_effects
                : registry.get_or_emplace<ActiveEffectsComponent>(evt.source);
        effects_ref.AddOrRefresh(icd_marker);
      },
      50);

  // 4. Register generic ProcEngine event listeners for other combat hooks
  // OnSkillHit/OnTakeDamage 由上方专用监听处理；其余 27 种非 Count 事件统一接入路由。
  constexpr CombatEventType kProcEvents[] = {
      CombatEventType::OnSkillCast,
      CombatEventType::OnDealDamage,
      CombatEventType::OnDodge,
      CombatEventType::OnBlock,
      CombatEventType::OnCrit,
      CombatEventType::OnKill,
      CombatEventType::OnHeal,
      CombatEventType::OnOverkill,
      CombatEventType::OnMeleeHit,
      CombatEventType::OnProjectileHit,
      CombatEventType::OnAreaHit,
      CombatEventType::OnApplyAilment,
      CombatEventType::OnReceiveAilment,
      CombatEventType::OnStun,
      CombatEventType::OnLowHealth,
      CombatEventType::OnFullHealth,
      CombatEventType::OnManaSpent,
      CombatEventType::OnUsePotion,
      CombatEventType::OnResourceConsumed,
      CombatEventType::OnResourceGained,
      CombatEventType::OnChannelTick,
      CombatEventType::OnChannelEnd,
      CombatEventType::OnDash,
      CombatEventType::OnMoveDistance,
      CombatEventType::OnGoldPickup,
      CombatEventType::OnSummon,
      CombatEventType::OnMinionDeath,
      CombatEventType::OnMinionHit,
  };
  for (const auto evType : kProcEvents) {
    const uint32_t hid = CombatEventDispatcher::Register(
        evType,
        [evType](entt::registry &registry, const CombatEvent &evt) {
          // 触发者映射：优先事件 source，缺失时回退到召唤归属者/源实体
          entt::entity listener = evt.source;
          if (!registry.valid(listener)) {
            listener = evt.summon_owner;
          }
          if (!registry.valid(listener)) {
            listener = evt.source_entity;
          }
          if (!registry.valid(listener)) {
            return;
          }
          if (evType == CombatEventType::OnSkillCast) {
            SkillStatusService::RecordElementalHarmonyCast(registry, listener,
                                                           evt.tags);
          }
          ProcEngine::DispatchEvent(registry, listener, evt);

          if (evType == CombatEventType::OnDodge) {
            float speedPoints = 0.0f;
            bool powerBoost = false;
            float aftermathHealPct = 0.0f;
            float swordStepDodgeRating = 0.0f;
            if (const auto *ward = registry.try_get<BladeWardComponent>(evt.source)) {
              speedPoints = ward->dodge_speed_points;
              powerBoost = ward->dodge_power_boost;
              aftermathHealPct = ward->aftermath_heal_pct;
              swordStepDodgeRating = ward->sword_step_dodge_rating;
            }
            if (const auto *active = registry.try_get<ActiveSkillsComponent>(evt.source)) {
              for (const auto &spec : active->specialized_slots) {
                if (spec.skill_id == 4u) {
                  // 451 提速点数以 spec 分配记录为真源，BladeWardComponent::
                  // dodge_speed_points 为烘焙快照兜底；两者皆与分配点数一致。
                  const int speedPts = skills::ReadPoints(spec, 451u);
                  if (speedPts > 0) {
                    speedPoints = std::max(speedPoints, static_cast<float>(speedPts));
                  }
                  // 455 攻以代守为布尔节点：点亮即生效。
                  if (skills::HasNode(spec, 455u)) {
                    powerBoost = true;
                  }
                  break;
                }
              }
            }

            // Talent 451: 借力打力 闪避后移速/攻速加成（系数与时长由机制表 451 段驱动）
            if (speedPoints > 0.0f) {
              const float speedBonus =
                  skills::GetMech(4u, 451u, "dodge_speed_bonus_per_point", 5.0f) *
                  speedPoints;
              const float speedDuration =
                  skills::GetMech(4u, 451u, "dodge_speed_duration", 2.0f);
              BuffEffect speedBuff{
                  .id = "blade_ward_dodge_speed",
                  .name = "Counter Speed",
                  .type = BuffType::SpeedUp,
                  .duration = speedDuration,
                  .remaining = speedDuration,
              };
              speedBuff.modifiers.push_back({.value = speedBonus,
                                            .type = StatType::MoveSpeed,
                                            .mode = ModifierMode::PercentAdd});
              speedBuff.modifiers.push_back({.value = speedBonus,
                                            .type = StatType::AttackSpeed,
                                            .mode = ModifierMode::PercentAdd});
              registry.get_or_emplace<ActiveEffectsComponent>(evt.source)
                  .AddOrRefresh(speedBuff);
              (void)registry.get_or_emplace<StatsDirty>(evt.source);
            }
            // Talent 455: 以攻代守 闪避后挂「下一次攻击」待消费标记（2s 窗口）。
            // 标记不带属性 modifier：+20% 全局 More 由伤害结算在消费标记时一次性施加，
            // 从而只作用于下一次攻击（命中与否都消耗），而非整个窗口的持续属性 buff。
            if (powerBoost) {
              const float powerDuration =
                  skills::GetMech(4u, 455u, "duration", 2.0f);
              // 常量 Buff 模板：std::string 成员只构造一次，避免每个闪避事件重复分配；
              // AddOrRefresh 只读该模板并复制入组件，不会改写模板状态。
              static const BuffEffect kBladeWardPowerMarker{
                  .id = "blade_ward_dodge_power",
                  .name = "Offensive Guard",
                  .type = BuffType::PowerBoost,
                  .duration = 2.0f,
                  .remaining = 2.0f,
              };
              BuffEffect marker = kBladeWardPowerMarker;
              marker.duration = powerDuration;
              marker.remaining = powerDuration;
              registry.get_or_emplace<ActiveEffectsComponent>(evt.source)
                  .AddOrRefresh(marker);
              SkillSystem::GainSwordIntent(registry, evt.source, 1, 4);
            }
            // Talent 453: 流风余韵 瞬身反打触发后按已损生命回复。
            if (aftermathHealPct > 0.0f) {
              if (auto *health = registry.try_get<HealthComponent>(evt.source);
                  health != nullptr && health->current < health->max) {
                const float missing = health->max - health->current;
                health->current = std::min(health->max, health->current + missing * aftermathHealPct);
              }
            }
            // Talent 454: 御剑闪步 闪避后获得闪避等级。
            if (swordStepDodgeRating > 0.0f) {
              BuffEffect stepBuff{
                  .id = "blade_ward_sword_step",
                  .name = "Sword Step",
                  .type = BuffType::DefenseUp,
                  .duration = 3.0f,
                  .remaining = 3.0f,
              };
              stepBuff.modifiers.push_back({.value = swordStepDodgeRating,
                                            .type = StatType::DodgeRating,
                                            .mode = ModifierMode::Flat});
              registry.get_or_emplace<ActiveEffectsComponent>(evt.source)
                  .AddOrRefresh(stepBuff);
              (void)registry.get_or_emplace<StatsDirty>(evt.source);
            }
          } else if (evType == CombatEventType::OnBlock) {
            float blockWard = 0.0f;
            float intentChance = 0.0f;
            float intentCritBonus = 0.0f;
            if (const auto *ward = registry.try_get<BladeWardComponent>(evt.source)) {
              blockWard = ward->block_ward_amount;
              intentChance = ward->block_intent_chance;
              intentCritBonus = ward->block_intent_crit;
            }
            if (const auto *active = registry.try_get<ActiveSkillsComponent>(evt.source)) {
              for (const auto &spec : active->specialized_slots) {
                if (spec.skill_id == 4u) {
                  // 节点点数统一经 helper 读取；每点护盾量与剑意几率由机制表驱动。
                  const int wardPts = skills::ReadPoints(spec, 432u);
                  if (wardPts > 0) {
                    blockWard = std::max(
                        blockWard,
                        skills::GetMech(4u, 432u, "ward_per_block_per_point", 10.0f) *
                            static_cast<float>(wardPts));
                  }
                  const int intentPts = skills::ReadPoints(spec, 435u);
                  if (intentPts > 0) {
                    intentChance = std::max(
                        intentChance,
                        skills::GetMech(4u, 435u, "intent_chance_per_point", 0.15f) *
                            static_cast<float>(intentPts));
                  }
                  break;
                }
              }
            }

            // Talent 432: 剑盾屏障 每次格挡获 10..30 Ward
            if (blockWard > 0.0f) {
              if (auto *stats = registry.try_get<CombatStats>(evt.source)) {
                stats->barrier += blockWard;
                (void)registry.get_or_emplace<BarrierComponent>(evt.source);
                (void)registry.get_or_emplace<StatsDirty>(evt.source);
              }
            }
            // Talent 435: 剑意格御 15%..45% 几率回 1 层剑意
            if (intentChance > 0.0f) {
              if (utils::ThreadSafeRandom::GetFloat01() < intentChance) {
                SkillSystem::GainSwordIntent(registry, evt.source, 1, 4);
                // 435 crit_bonus: 回剑意时同步赋予下一击暴击加成。
                if (intentCritBonus > 0.0f) {
                  BuffEffect critBuff{
                      .id = "blade_ward_intent_crit",
                      .name = "Intent Edge",
                      .type = BuffType::CritRateUp,
                      .duration = 3.0f,
                      .remaining = 3.0f,
                  };
                  critBuff.modifiers.push_back({.value = intentCritBonus * 100.0f,
                                                .type = StatType::CritChance,
                                                .mode = ModifierMode::Flat});
                  registry.get_or_emplace<ActiveEffectsComponent>(evt.source)
                      .AddOrRefresh(critBuff);
                  (void)registry.get_or_emplace<StatsDirty>(evt.source);
                }
              }
            }
          }
        },
        50);
    s_procHandlerIds.emplace_back(evType, hid);
  }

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

namespace {
// 技能 3 灵剑决的施法/维持标识
constexpr uint32_t kBladeFormationSkillId = 3u;
// 1114 数据缺失时兜底的每秒法力消耗（数据源 status 3058 params.mana_per_second）
constexpr float kInfiniteFormationManaPerSecond = 10.0f;

// 1114 持续形态的每秒法力维持由 DoCast 烘焙进 BladeFormationComponent，热路径不再
// 每帧查状态参数表（避免字符串查表与堆分配）；组件字段尚未提供时按状态默认值兜底。
template <typename Formation>
float ResolveManaUpkeepPerSecond(const Formation &formation) {
  if constexpr (requires { formation.mana_upkeep_per_second; }) {
    return formation.mana_upkeep_per_second;
  } else {
    return kInfiniteFormationManaPerSecond;
  }
}

// 1114 万剑归宗：关闭灵剑决持续形态（主动关闭与法力耗尽共用），
// 同时回收该主人名下的灵剑召唤物并移除形态组件。
void CloseContinuousBladeFormation(entt::registry &registry,
                                   entt::entity owner) {
  std::vector<entt::entity> summons;
  auto view = registry.view<SpiritSwordTag, SummonComponent>();
  for (auto summonEntity : view) {
    if (view.get<SummonComponent>(summonEntity).owner == owner) {
      summons.push_back(summonEntity);
    }
  }
  for (auto summonEntity : summons) {
    if (registry.valid(summonEntity)) {
      registry.destroy(summonEntity);
    }
  }
  registry.remove<BladeFormationComponent>(owner);
}

// 1120 旋风：斩击周期下限（防止攻速异常时同帧连续结算）。
constexpr float kWhirlwindMinAttackSpeed = 0.1f;

// 1120 旋风：剑类武器判定（含双手剑）。
bool HasSwordWeaponEquipped(entt::registry &registry, entt::entity entity) {
  const auto *equipment = registry.try_get<EquipmentComponent>(entity);
  if (equipment == nullptr) {
    return false;
  }
  const entt::entity mainHand =
      equipment->get(EquipmentSlot::MainHand);
  if (!registry.valid(mainHand)) {
    return false;
  }
  const auto *item = registry.try_get<ItemComponent>(mainHand);
  if (item == nullptr) {
    return false;
  }
  return item->weaponSubtype == WeaponSubtype::Sword ||
         item->weaponSubtype == WeaponSubtype::Greatsword;
}
} // namespace

// 1120 旋风：状态 3061 激活期间维护 WhirlwindAuraComponent，
// 仅"持剑 + 移动"时累积攻速周期，到点后对半径内敌人施加一次斩击。
void SkillSystem::UpdateWhirlwindAuras(entt::registry &registry,
                                       systems::SpatialHashGrid &grid,
                                       float dt) {
  // 状态存在但缺少运行时组件时，按状态参数补挂（数据驱动）。
  for (auto entity : registry.view<SkillStatusComponent>()) {
    const auto &statuses = registry.get<SkillStatusComponent>(entity);
    if (!HasActiveStatusFlag(statuses, StatusFlags::Whirlwind) ||
        registry.all_of<WhirlwindAuraComponent>(entity)) {
      continue;
    }
    auto &aura = registry.emplace<WhirlwindAuraComponent>(entity);
    aura.radius = GetActiveStatusParam(statuses, StatusFlags::Whirlwind,
                                       "radius", aura.radius);
    aura.damage_pct = GetActiveStatusParam(statuses, StatusFlags::Whirlwind,
                                           "damage_pct", aura.damage_pct);
    aura.interval_mult = GetActiveStatusParam(
        statuses, StatusFlags::Whirlwind, "interval_mult", aura.interval_mult);
  }

  for (auto entity : registry.view<WhirlwindAuraComponent>()) {
    auto &aura = registry.get<WhirlwindAuraComponent>(entity);
    const auto *statuses = registry.try_get<SkillStatusComponent>(entity);
    if (statuses == nullptr ||
        !HasActiveStatusFlag(*statuses, StatusFlags::Whirlwind)) {
      registry.remove<WhirlwindAuraComponent>(entity);
      continue;
    }
    const auto *velocity = registry.try_get<Velocity>(entity);
    const bool moving =
        velocity != nullptr &&
        Vector2LengthSqr({velocity->vx, velocity->vy}) >
            ModifierRuntimeState::kMovingSpeedThresholdSq;
    if (!HasSwordWeaponEquipped(registry, entity) || !moving) {
      // 静止或非剑类武器：周期不累积，也不斩击。
      aura.timer = 0.0f;
      continue;
    }
    const auto *stats = registry.try_get<CombatStats>(entity);
    const auto *pos = registry.try_get<Position>(entity);
    if (stats == nullptr || pos == nullptr) {
      continue;
    }
    const float attackSpeed =
        std::max(kWhirlwindMinAttackSpeed, stats->attack_speed) *
        std::max(kWhirlwindMinAttackSpeed, aura.interval_mult);
    aura.attack_interval = 1.0f / attackSpeed;
    aura.timer += dt;
    if (aura.timer < aura.attack_interval) {
      continue;
    }
    aura.timer = 0.0f;
    const float baseDamage =
        0.5f * (stats->min_weapon_damage + stats->max_weapon_damage) *
        aura.damage_pct;
    if (baseDamage <= 0.0f) {
      continue;
    }
    const Position origin = *pos;
    const float radius = std::max(0.0f, aura.radius);
    grid.query(origin, radius, [&](entt::entity neighbor, const Position &) {
      if (!registry.valid(neighbor) || neighbor == entity ||
          !registry.all_of<EnemyTag>(neighbor)) {
        return;
      }
      const auto *targetStats = registry.try_get<CombatStats>(neighbor);
      if (targetStats != nullptr && targetStats->health <= 0.0f) {
        return;
      }
      DamageRequest request;
      request.origin = DamageOrigin::ItemAffixProc;
      request.attacker = entity;
      request.defender = neighbor;
      request.skill_id = 0;
      request.base_pool.Add(Tag::Physical, baseDamage);
      request.additional_tags = Tag::Physical | Tag::Melee;
      (void)DamagePipeline::Execute(registry, request, entity, true);
    });
  }
}

void SkillSystem::Update(entt::registry &registry,
                         systems::SpatialHashGrid &grid, float dt,
                         tf::Executor *executor) {
  // 持久化长冷却独立于装备生命周期逐帧递减。
  PersistentCooldownService::Update(registry, dt);
  UpdateCooldowns(registry, dt);
  UpdateStates(registry, dt);
  UpdateSwordIntent(registry, dt);

  // Emit Sword Step lifecycle VFX events from buff state edges.
  static thread_local std::unordered_set<entt::entity> s_prevSwordStepEntities;
  static thread_local std::unordered_set<entt::entity> s_currSwordStepEntities;
  s_currSwordStepEntities.clear();
  constexpr uint32_t kFlowingThrustSkillId = 1u;
  auto effects_view = registry.view<ActiveEffectsComponent>();
  for (auto entity : effects_view) {
    const auto &effects = effects_view.get<ActiveEffectsComponent>(entity);
    const auto *swift = effects.Get(BuffId::SwordStep);
    if (swift == nullptr || swift->remaining <= 0.0f) {
      continue;
    }
    s_currSwordStepEntities.insert(entity);
    if (s_prevSwordStepEntities.contains(entity)) {
      continue;
    }

    const SkillExecutionContext swordStepEnterContext = BuildSkillVfxContextFromEvent(
        registry, entity, kFlowingThrustSkillId, 0u,
        ResolveEntityWorldPosition(registry, entity));
    EmitSkillVfxEvent(swordStepEnterContext, SkillVfxEventType::BuffEnter, 0.85f);
  }
  for (auto entity : s_prevSwordStepEntities) {
    if (s_currSwordStepEntities.contains(entity) || !registry.valid(entity)) {
      continue;
    }
    const SkillExecutionContext swordStepExitContext = BuildSkillVfxContextFromEvent(
        registry, entity, kFlowingThrustSkillId, 0u,
        ResolveEntityWorldPosition(registry, entity));
    EmitSkillVfxEvent(swordStepExitContext, SkillVfxEventType::BuffExit, 0.8f);
  }
  s_prevSwordStepEntities.swap(s_currSwordStepEntities);

  // Keep Sword Step phase state aligned with its owning buff lifecycle.
  static thread_local std::vector<entt::entity> s_phase_to_remove;
  s_phase_to_remove.clear();
  auto phase_view = registry.view<PhaseTag>();
  for (auto entity : phase_view) {
    const auto *effects = registry.try_get<ActiveEffectsComponent>(entity);
    const auto *swift = effects ? effects->Get(BuffId::SwordStep) : nullptr;
    if (swift != nullptr && swift->remaining > 0.0f) {
      continue;
    }
    // 980 虚灵之躯：形态持续期间相位由形态承载，形态结束后由本清理收回。
    if (const auto *trance = registry.try_get<PhantomTranceComponent>(entity);
        trance != nullptr && trance->params.void_body && trance->remaining > 0.0f) {
      continue;
    }
    s_phase_to_remove.push_back(entity);
  }
  for (auto entity : s_phase_to_remove) {
    registry.remove<PhaseTag>(entity);
  }

  // 1114 万剑归宗：持续形态的法力不足/状态失效关闭请求延后到遍历结束，
  // 避免在视图迭代中销毁召唤物触发结构性变更。
  static thread_local std::vector<entt::entity> s_continuous_close;
  s_continuous_close.clear();

  // Update Blade Formation (ID 3)
  auto formation_view = registry.view<BladeFormationComponent, Position>();
  for (auto entity : formation_view) {
    auto &formation = formation_view.get<BladeFormationComponent>(entity);
    const auto &pos = formation_view.get<Position>(entity);

    // Update current_swords count from actual entities
    int count = 0;
    auto swordView = registry.view<SpiritSwordTag, SummonComponent>();
    for (auto swordEnt : swordView) {
      if (swordView.get<SummonComponent>(swordEnt).owner == entity) {
        count++;
      }
    }
    formation.current_swords = count;

    // 不灭剑魂 (Talent 353) 内置冷却计时
    if (formation.immortality_cooldown > 0.0f) {
      formation.immortality_cooldown -= dt;
      if (formation.immortality_cooldown <= 0.0f && formation.has_immortality) {
        formation.immortality_ready = true;
      }
    }

    // 灵力网络 (Talent 312) 每柄灵剑每秒回蓝
    // 仅由 BladeFormationComponent.mana_regen_per_sword 驱动：DoCast 已在施放时烘焙
    // （含 profile 兜底 3.0f），此处不再每帧 GetFloat 查表，避免热路径字符串堆分配
    if (formation.mana_regen_per_sword > 0.0f && formation.current_swords > 0) {
      if (auto *stats = registry.try_get<CombatStats>(entity)) {
        stats->mana = std::min(stats->max_mana, stats->mana + formation.mana_regen_per_sword * static_cast<float>(formation.current_swords) * dt);
      }
    }

    // 1114 万剑归宗：持续形态每秒消耗法力（DoCast 已把 status 3058 的
    // params.mana_per_second 烘焙进组件，热路径不再查表），按秒累计扣减并
    // 发射 OnManaSpent；法力不足时自动关闭整个形态。
    if (formation.continuous) {
      auto *stats = registry.try_get<CombatStats>(entity);
      const auto *statusComp = registry.try_get<SkillStatusComponent>(entity);
      if (stats == nullptr || statusComp == nullptr ||
          !HasActiveStatusFlag(*statusComp, StatusFlags::InfiniteFormation)) {
        // 状态被移除（卸下装备等）后持续形态失去支撑，立即关闭。
        s_continuous_close.push_back(entity);
        continue;
      }
      const float manaPerSecond = ResolveManaUpkeepPerSecond(formation);
      formation.mana_upkeep_accum += manaPerSecond * dt;
      if (formation.mana_upkeep_accum >= 1.0f) {
        const float cost = formation.mana_upkeep_accum;
        if (stats->mana < cost) {
          // 法力耗尽：扣除剩余法力后自动关闭持续形态
          (void)systems::SpendManaAndEmit(registry, entity, stats->mana,
                                          stats->mana,
                                          kBladeFormationSkillId, 0);
          s_continuous_close.push_back(entity);
          continue;
        }
        (void)systems::SpendManaAndEmit(registry, entity, stats->mana, cost,
                                        kBladeFormationSkillId, 0);
        formation.mana_upkeep_accum -= cost;
      }
    }
  }

  // 延迟关闭持续形态（视图遍历结束后统一释放召唤物）
  for (const auto owner : s_continuous_close) {
    if (registry.valid(owner) && registry.all_of<BladeFormationComponent>(owner)) {
      CloseContinuousBladeFormation(registry, owner);
    }
  }

  // 1120 旋风：维护持剑移动时的自动斩击（状态 3061）。
  UpdateWhirlwindAuras(registry, grid, dt);

  // Update Sword Array Owner Buff Cooldown (ID 6 multi-array deduplication)
  for (auto ownerEnt : registry.view<SwordArrayOwnerBuffState>()) {
    auto &st = registry.get<SwordArrayOwnerBuffState>(ownerEnt);
    if (st.tick_cooldown > 0.0f) {
      st.tick_cooldown = std::max(0.0f, st.tick_cooldown - dt);
    }
  }

  // Update Sword Array (ID 6)
  auto array_view = registry.view<SwordArrayComponent, Position>();
  for (auto entity : array_view) {
    auto &array = array_view.get<SwordArrayComponent>(entity);
    skills::SwordArray::Update(registry, entity, array, dt, grid);
  }

  // 持久场（技能 11/12）统一由 PersistentFieldSystem 调度更新。
  skills::PersistentFieldSystem::Update(registry, grid, dt);

  // Update Flowing Thrust Ember Trails (170 劫火余烬带 / 171 业火焚途站位加成)
  skills::UpdateFlowingThrustEmbers(registry, grid, dt);
  // Update Flowing Thrust Phantom Shield (135 虚实相生: 离开残影区触发临时护盾)
  skills::UpdateFlowingThrustPhantomShield(registry, dt);

  // 技能7 已由 BeamChannelDeliverySystem 的 Part1 现代管线独占更新，
  // 旧 MindBladeComponent / MindBladeAI 派发块随 WS3 一并移除。

  // Update Area Fields
  AreaFieldDeliverySystem::Update(registry, grid, dt);

  // Update Channeling (ID 5 & 7)
  BeamChannelDeliverySystem::Update(registry, grid, dt);

  // Update Universal Delivery Systems (Phase 2)
  MobilityDeliverySystem::Update(registry, dt);
  BoomerangDeliverySystem::Update(registry, grid, dt);
  OrbitingSentinelDeliverySystem::Update(registry, grid, dt);
  ChainBranchDeliverySystem::Update(registry, grid, dt);

  // Update Blade Ward
  auto ward_view = registry.view<BladeWardComponent>();
  for (auto entity : ward_view) {
    auto &ward = ward_view.get<BladeWardComponent>(entity);

    const auto *effects = registry.try_get<ActiveEffectsComponent>(entity);
    const BuffEffect *wardBuff =
        effects != nullptr ? effects->Get(BuffId::BladeWard) : nullptr;

    if (wardBuff != nullptr) {
      ward.duration = std::max(0.01f, wardBuff->duration);
      ward.remaining = wardBuff->remaining;
    } else {
      // Fallback path for missing buff entry: decay locally and exit.
      ward.remaining -= dt;
    }

    // 推进专精节点动态效果（410 厚积薄发 / 413 破釜沉舟 / 415 坚韧回生 /
    // 433 鲜血壁垒 / 434 无瑕之御 / 472 雷霆法环）。
    skills::UpdateBladeWardRuntime(registry, grid, entity, ward, dt);

    if (ward.remaining <= 0.0f) {
      SkillExecutionContext wardExitContext = BuildSkillVfxContextFromEvent(
          registry, entity, 4u, 0u, ResolveEntityWorldPosition(registry, entity));
      EmitSkillVfxEvent(wardExitContext, SkillVfxEventType::BuffExit, 0.9f);

      // 解 B2: 彻底清除 OrbitingSentinelComponent 驻留
      if (registry.all_of<OrbitingSentinelComponent>(entity)) {
        const auto &sent = registry.get<OrbitingSentinelComponent>(entity);
        if (sent.skill_id == 4u) {
          registry.remove<OrbitingSentinelComponent>(entity);
        }
      }
      registry.remove<BladeWardComponent>(entity);
      continue;
    }

    // Keep the buff refreshed if we want it to stay for the duration
    // Actually, the buff has its own duration in ActiveEffectsComponent.
    // We just need to sync them or let them be independent.
  }

  // Update Phantom Trance（绝影形态与附魔窗口）
  std::vector<entt::entity> pf_to_remove;
  auto pf_view = registry.view<PhantomTranceComponent>();
  pf_view.each([&](entt::entity entity, PhantomTranceComponent &pt) {
    if (skills::PhantomTrance::Update(registry, entity, pt, dt)) {
      pf_to_remove.push_back(entity);
    }
  });

  for (auto e : pf_to_remove) {
    SkillExecutionContext phantomExitContext = BuildSkillVfxContextFromEvent(
        registry, e, 9u, 0u, ResolveEntityWorldPosition(registry, e));
    EmitSkillVfxEvent(phantomExitContext, SkillVfxEventType::BuffExit, 1.0f);
    // 附魔尾附 GainExtra 由行为精确清理，此处不再全局清除。
    registry.remove<PhantomTranceComponent>(e);
  }
}

void SkillSystem::AddPreCastHook(SkillHook hook) {
  s_pre_cast_hooks.push_back(hook);
}

void SkillSystem::ClearHooks() {
  s_pre_cast_hooks.clear();
}

float SkillSystem::GetTriggerEffectivenessForCast(uint64_t cast_id) {
  return SkillSystem::QueryTriggerEffectiveness(cast_id);
}

bool SkillSystem::ShadowCast(entt::registry &registry, entt::entity owner,
                             uint32_t skill_id, Vector2 position,
                             Vector2 target_pos,
                             float override_damage_scale) {
  const auto *data = SkillRegistry::Get().GetSkill(skill_id);
  if (!data)
    return false;

  entt::entity shadow = owner;

  if (!registry.any_of<ShadowComponent>(owner) &&
      !registry.any_of<ShadowLifetime>(owner)) {
    shadow = registry.create();
    registry.emplace<LocalLevelTag>(shadow);
    registry.emplace<Position>(shadow, position.x, position.y);
    registry.emplace<Velocity>(shadow, 0.0f,
                               0.0f); // Ensure it has velocity for grid
    registry.emplace<AnimationStateComponent>(shadow);
    registry.emplace<ShadowLifetime>(shadow, 1.0f);

    if (registry.any_of<SpiritSwordTag>(owner)) {
      registry.emplace<SpiritSwordTag>(shadow);
    }

    if (const auto *summon = registry.try_get<SummonComponent>(owner)) {
      SummonAttributionContext context;
      context.owner = summon->owner;
      context.summon = owner;
      context.source_skill_id = summon->skill_id;
      registry.emplace_or_replace<SummonAttributionContext>(shadow, context);
    } else if (const auto *context =
                   registry.try_get<SummonAttributionContext>(owner)) {
      registry.emplace_or_replace<SummonAttributionContext>(shadow, *context);
    }
  }

  auto exec_ent = registry.create();
  registry.emplace<LocalLevelTag>(exec_ent);
  auto &exec = registry.emplace<SkillExecution>(exec_ent);
  exec.skill_id = skill_id;
  exec.owner = shadow;
  exec.state = SkillState::Preparing;
  exec.timer = 0.05f;
  exec.target_pos = target_pos;
  exec.trigger_depth = 0;

  exec.cast_id = SkillSystem::NextCastId();
  SkillSystem::RememberCastDepth(exec.cast_id, exec.trigger_depth);
  EmitSkillVfxEvent(BuildSkillVfxContext(registry, exec),
                    SkillVfxEventType::CastStart, 0.85f);

  // Check if the caller provided a snapshot (either via ShadowComponent or
  // manual call)
  if (auto *sc = registry.try_get<ShadowComponent>(owner)) {
    exec.has_snapshot = true;
    exec.snapshot = sc->snapshot;
    exec.is_empowered = sc->snapshot.is_empowered;
    exec.active_nodes = sc->snapshot.active_nodes;

    // Inherit damage scale from the shadow that cast this (if chaining shadows)
    // Or strictly use the component's value if we want to mutate it.
    // Actually, shadows don't usually cast shadows?
    // If owner is a shadow, 'shadow' variable is 'owner'.
  } else if (auto *stats = registry.try_get<CombatStats>(owner)) {
    // Fallback: Use current owner stats
    exec.has_snapshot = true;
    exec.snapshot.stats = *stats;
    exec.snapshot.skill_id = skill_id;
    // No empowerment by default for non-snapshot casts unless we want it?
  }

  // Ensure shadow components are initialized
  if (!registry.all_of<ShadowComponent>(shadow)) {
    auto &sc = registry.get_or_emplace<ShadowComponent>(shadow);
    if (override_damage_scale >= 0.0f) {
      sc.damage_scale = override_damage_scale;
    } else {
      sc.damage_scale = registry.any_of<SpiritSwordTag>(owner) ? 1.0f : 0.3f;
    }

    if (!registry.all_of<ShadowVisualComponent>(shadow)) {
      auto &visual = registry.emplace<ShadowVisualComponent>(shadow);
      visual.color_tint = {40, 0, 60, 180}; // Deep ink purple
    }
  }

  registry.emplace_or_replace<CombatStats>(
      shadow, exec.snapshot.stats); // Ensure stats are on the entity

  if (auto *mods = registry.try_get<SkillModifierComponent>(owner)) {
    registry.emplace_or_replace<SkillModifierComponent>(shadow, *mods);
  } else if (shadow != owner && registry.all_of<SkillModifierComponent>(shadow)) {
    registry.remove<SkillModifierComponent>(shadow);
  }

  registry.emplace<ShadowCastTag>(exec_ent);
  LOG_INFO("Shadow casting skill: {}", data->name_key);
  return true;
}

entt::entity SkillSystem::SpawnShadowEcho(
    entt::registry &registry, entt::entity owner, uint32_t skill_id,
    const Vector2 &startPos, const Vector2 &targetPos, const CombatStats *stats,
    float damageScale, float delay, float lifetime, Color tint,
    const std::bitset<128> &activeNodes)
{
  auto shadow_ent = registry.create();
  registry.emplace<LocalLevelTag>(shadow_ent);
  registry.emplace<Position>(shadow_ent, startPos.x, startPos.y);
  registry.emplace<ShadowVisualComponent>(
      shadow_ent, ShadowVisualComponent{.color_tint = tint, .use_shader = true});
  registry.emplace<DelayedDestroyComponent>(shadow_ent,
                                            DelayedDestroyComponent{lifetime + 0.5f});

  SkillSnapshot snapshot;
  snapshot.skill_id = skill_id;
  snapshot.position = startPos;
  snapshot.target_pos = targetPos;
  snapshot.active_nodes = activeNodes;

  if (stats) {
    snapshot.stats = *stats;
    snapshot.stats.min_weapon_damage *= damageScale;
    snapshot.stats.max_weapon_damage *= damageScale;
    for (auto &val : snapshot.stats.flat_damage) {
      val *= damageScale;
    }
  }

  ShadowComponent shadow_comp;
  shadow_comp.snapshot = snapshot;
  shadow_comp.delay = delay;
  shadow_comp.lifetime = lifetime;
  shadow_comp.damage_scale = damageScale;
  registry.emplace<ShadowComponent>(shadow_ent, shadow_comp);

  auto &summon = registry.emplace<SummonComponent>(shadow_ent);
  summon.owner = owner;
  summon.skill_id = skill_id;
  summon.archetype_id = SummonArchetype::ShadowEcho;
  summon.lifetime = lifetime;
  summon.max_lifetime = lifetime;

  // 影子实体组件就绪后发 OnSummon，供召唤流派监听。
  CombatEvent summonEvent =
      CombatEventFactory::CreateOnSummon(owner, shadow_ent, skill_id);
  CombatEventDispatcher::Dispatch(registry, summonEvent);

  return shadow_ent;
}

entt::entity SkillSystem::SpawnShadowClone(entt::registry &registry,
                                           entt::entity owner,
                                           const Vector2 &position,
                                           float damageScale,
                                           float lifetime) {
  if (!registry.valid(owner)) {
    return entt::null;
  }
  const auto *stats = registry.try_get<CombatStats>(owner);
  if (stats == nullptr) {
    return entt::null;
  }

  // 同一本体最多保留 1 个模仿分身：重复触发时销毁旧分身后重新召唤。
  std::array<entt::entity, 8> stale{};
  std::size_t stale_count = 0;
  auto mimic_view = registry.view<ShadowCloneMimic>();
  for (const auto ent : mimic_view) {
    if (mimic_view.get<ShadowCloneMimic>(ent).owner != owner) {
      continue;
    }
    if (stale_count < stale.size()) {
      stale[stale_count++] = ent;
    } else {
      registry.destroy(ent);
    }
  }
  for (std::size_t i = 0; i < stale_count; ++i) {
    registry.destroy(stale[i]);
  }

  // delay 置为 lifetime + 1，保证分身在绑定复刻技能前不会自行施放。
  const auto shadow = SpawnShadowEcho(
      registry, owner, 0, position, position, stats, damageScale,
      lifetime + 1.0f, lifetime, Color{40, 0, 60, 180}, {});
  if (shadow == entt::null) {
    return entt::null;
  }
  registry.emplace_or_replace<ShadowCloneMimic>(
      shadow, ShadowCloneMimic{.owner = owner, .awaiting_skill = true});
  // 优先复刻本体上一个有效技能；没有历史记录时保留等待下一次施放的回退语义。
  if (const auto *last = registry.try_get<LastCastSkillComponent>(owner)) {
    if (last->skill_id != 0) {
      (void)TryBindShadowCloneMimic(registry, owner, last->skill_id,
                                   last->target_pos);
    }
  }
  return shadow;
}

bool SkillSystem::TryBindShadowCloneMimic(entt::registry &registry,
                                          entt::entity owner, uint32_t skill_id,
                                          const Vector2 &targetPos) {
  if (!registry.valid(owner) || skill_id == 0) {
    return false;
  }
  auto view = registry.view<ShadowCloneMimic, ShadowComponent>();
  for (const auto ent : view) {
    auto &mimic = view.get<ShadowCloneMimic>(ent);
    if (mimic.owner != owner || !mimic.awaiting_skill) {
      continue;
    }
    auto &shadow = view.get<ShadowComponent>(ent);
    const auto *pos = registry.try_get<Position>(ent);
    const Vector2 cast_from =
        (pos != nullptr) ? Vector2{pos->x, pos->y} : shadow.snapshot.position;

    shadow.snapshot.skill_id = skill_id;
    shadow.snapshot.position = cast_from;
    shadow.snapshot.target_pos = targetPos;
    shadow.snapshot.active_nodes.reset();
    // 复刻本体的专精节点，保证分身的技能形态与本体一致。
    if (const auto *active = registry.try_get<ActiveSkillsComponent>(owner)) {
      if (const SpecializedSkill *specialized =
              FindSpecializedSkillContext(active, skill_id)) {
        for (const auto &[node_id, points] : specialized->allocated_points) {
          if (points <= 0) {
            continue;
          }
          const uint32_t bit_idx = node_id % 100;
          if (bit_idx < 128) {
            shadow.snapshot.active_nodes.set(bit_idx);
          }
        }
      }
    }
    shadow.delay = 0.0f;
    shadow.triggered = false;
    mimic.awaiting_skill = false;
    LOG_INFO("ShadowClone: bound skill {} from owner {}", skill_id,
             static_cast<uint32_t>(owner));
    return true;
  }
  return false;
}

bool SkillSystem::TriggerCast(entt::registry &registry, entt::entity caster,
                              uint32_t skill_id, entt::entity target_entity,
                              Vector2 target_pos, uint8_t depth,
                              float effectiveness) {
  // 统一深度门禁：父/当前执行层 trigger_depth >= 2 时阻断派生执行。
  if (depth >= kMaxTriggerDepth) {
    return false;
  }
  if (!registry.valid(caster)) {
    return false;
  }

  const auto *data = SkillRegistry::Get().GetSkill(skill_id);
  if (!data) {
    LOG_WARN("TriggerCast FAILED: Skill ID {} not found", skill_id);
    return false;
  }

  if (target_pos.x == 0.0f && target_pos.y == 0.0f) {
    if (registry.valid(target_entity) && registry.all_of<Position>(target_entity)) {
      const auto &pos = registry.get<Position>(target_entity);
      target_pos = {pos.x, pos.y};
    } else if (registry.all_of<Position>(caster)) {
      const auto &pos = registry.get<Position>(caster);
      target_pos = {pos.x, pos.y};
    }
  }

  auto exec_ent = registry.create();
  registry.emplace<LocalLevelTag>(exec_ent);
  auto &exec = registry.emplace<SkillExecution>(exec_ent);
  exec.skill_id = skill_id;
  exec.owner = caster;
  auto *active = registry.try_get<ActiveSkillsComponent>(caster);
  exec.slot_index = active ? FindSkillSlotById(*active, skill_id) : -1;
  exec.target_pos = target_pos;
  exec.cast_id = SkillSystem::NextCastId();
  exec.state = SkillState::Preparing;
  exec.timer = 0.0f;
  exec.trigger_depth = depth;
  exec.trigger_effectiveness = std::max(0.0f, effectiveness);
  exec.target_entity = target_entity;
  const EffectiveSkillProfile effective =
      GetEffectiveSkillProfile(registry, caster, skill_id);
  exec.cast_tags = effective.valid ? effective.effective_tags : data->tags;
  exec.cast_mana_cost = 0.0f;
  SkillSystem::RememberCastDepth(exec.cast_id, exec.trigger_depth,
                                 exec.trigger_effectiveness);

  if (active) {
    const SpecializedSkill *specialized =
        FindSpecializedSkillContext(active, skill_id);
    if (specialized) {
      for (const auto &[node_id, points] : specialized->allocated_points) {
        if (points <= 0) {
          continue;
        }
        // 与 PopulateActiveNodesFromSpecialized 一致：节点号对 100 取模得到位序号。
        const uint32_t bit_idx = node_id % 100;
        if (bit_idx < 128) {
          exec.active_nodes.set(bit_idx);
        }
      }
    }
  }

  LOG_INFO("TriggerCast dispatched: caster={} skill_id={} depth={} eff={:.2f}",
           static_cast<uint32_t>(caster), skill_id, depth, effectiveness);
  return true;
}

void SkillSystem::UpdateSwordIntent(entt::registry &registry, float dt) {
  systems::BladeResourceService::Update(registry, dt);

  auto view = registry.view<SwordIntentComponent>(entt::exclude<BladeResourceComponent>);
  for (auto entity : view) {
    auto &intent = view.get<SwordIntentComponent>(entity);

    // 1. Passive Gain - REMOVED per design change
    // Previously gained 1 stack/sec. Now only skill hits gain stacks.
    intent.passive_timer = 0.0f;

    // 2. Decay Logic
    if (intent.stacks > 0) {
      intent.time_since_last_gain += dt;

      if (intent.time_since_last_gain >= intent.grace_period) {
        // New Design: Clear ALL stacks after grace period (default 5s)
        intent.stacks = 0;
        intent.time_since_last_gain = 0.0f;
        (void)registry.get_or_emplace<StatsDirty>(entity); // NEW: Notify stats system
        LOG_INFO("Entity {} Sword Intent cleared (Inactive for {:.1f}s)",
                 (uint32_t)entity, intent.grace_period);
      }

      // Visuals
      if (IsWindowReady() && registry.all_of<Position>(entity)) {
        const auto &pos = registry.get<Position>(entity);
        if (utils::FrameRateUtils::ShouldTrigger(
                static_cast<float>(intent.stacks * 3), dt)) {
          components::GPUParticle p;
          p.position = {pos.x + GetRandomValue(-15, 15),
                        pos.y + GetRandomValue(-30, 0)};
          p.velocity = {0, -30.0f};
          p.acceleration = {0, 0};
          p.color = ColorAlpha(WHITE, 0.4f);
          p.lifetime = 0.5f;
          p.maxLifetime = 0.5f;
          p.scale = 1.0f + (intent.stacks * 0.1f);
          p.flags = 2; // Spark
          systems::GPUParticleSystem::Get().Emit(p);
        }
      }
    } else {
      intent.time_since_last_gain = 0.0f;
    }

    // Clean up old hit tracking entries to prevent memory leak
    for (auto it = intent.hit_tracking.begin();
         it != intent.hit_tracking.end();) {
      if (it->second.last_gain_time < (float)GetTime() - 10.0f) {
        it = intent.hit_tracking.erase(it);
      } else {
        ++it;
      }
    }
  }
}

void SkillSystem::UpdateCooldowns(entt::registry &registry, float dt) {
  ProcEngine::UpdateCooldowns(registry, dt);
  auto view = registry.view<ActiveSkillsComponent>();
  for (auto entity : view) {
    auto &active = view.get<ActiveSkillsComponent>(entity);
    if (auto *runtime = registry.try_get<SkillContractRuntimeComponent>(entity)) {
      TickTriggerCooldowns(*runtime, dt);
    }
    for (auto &slot : active.slots) {
      if (slot.id == 0)
        continue;

      const auto *data = SkillRegistry::Get().GetSkill(slot.id);
      if (!data)
        continue;

      const EffectiveSkillProfile effective =
          GetEffectiveSkillProfile(registry, entity, slot.id);
      const int maxCharges = (effective.valid && effective.effective_charges > 0)
                                 ? effective.effective_charges
                                 : data->max_charges;
      const Tag effective_tags =
          effective.valid ? effective.effective_tags : data->tags;

      if (maxCharges > 0 && slot.current_charges < maxCharges) {
        // Paused Cooldown Logic: If channeling THIS skill, do not reduce
        // cooldown. This ensures the cooldown effectively starts AFTER
        // channeling (or duration is added).
        bool isChannelingThis = false;
        if (auto *chan = registry.try_get<BeamChannelComponent>(entity)) {
          if (chan->skill_id == slot.id) {
            isChannelingThis = true;
          }
        }

        if (!isChannelingThis) {
          slot.cooldown -= dt;
          if (slot.cooldown <= 0.0f) {
            slot.current_charges++;
            if (slot.current_charges < maxCharges) {
              auto *stats = registry.try_get<CombatStats>(entity);
              float recovery = stats ? stats->cooldown_recovery_speed : 1.0f;
              float cdr = StatsSystem::GetStatWithTags(
                              registry, entity, StatType::CooldownReduction,
                              effective_tags, slot.id) /
                          100.0f;
              float raw_cooldown = effective.valid ? effective.effective_cooldown
                                                   : data->cooldown;
              slot.cooldown =
                  (raw_cooldown / recovery) * (1.0f - std::min(0.75f, cdr));
            } else {
              slot.cooldown = 0.0f;
            }
          }
        }
      } else if (maxCharges <= 0 && slot.cooldown > 0.0f) {
        slot.cooldown = std::max(0.0f, slot.cooldown - dt);
      }
    }
  }
}

void SkillSystem::UpdateStates(entt::registry &registry, float dt) {
  static thread_local std::vector<entt::entity> s_to_remove;
  static thread_local std::vector<entt::entity> s_entities;
  s_to_remove.clear();
  s_entities.clear();

  auto view = registry.view<SkillExecution>();
  s_entities.assign(view.begin(), view.end());

  for (const entt::entity entity : s_entities) {
    if (!registry.valid(entity) || !registry.all_of<SkillExecution>(entity)) {
      continue;
    }

    SkillState snap_state = SkillState::Ready;
    float snap_timer = 0.0f;
    {
      auto &exec = registry.get<SkillExecution>(entity);
      exec.timer -= dt;
      snap_state = exec.state;
      snap_timer = exec.timer;
    }

    if (snap_timer <= 0.0f) {
      switch (snap_state) {
      case SkillState::Preparing: {
        const uint8_t initial_depth =
            registry.get<SkillExecution>(entity).trigger_depth;
        // 统一深度门禁：当前执行层 trigger_depth >= 2 时阻断技能执行。
        if (initial_depth >= kMaxTriggerDepth) {
          LOG_WARN("UpdateStates: blocked skill execution at trigger depth {}",
                   initial_depth);
          auto &blocked = registry.get<SkillExecution>(entity);
          blocked.state = SkillState::Settle;
          blocked.timer = 0.05f;
          break;
        }

        for (auto &hook : s_pre_cast_hooks) {
          if (!registry.valid(entity) ||
              !registry.all_of<SkillExecution>(entity)) {
            break;
          }
          // 每次回调前重新定位组件，防止钩子增删执行体导致引用失效。
          hook(registry, entity, registry.get<SkillExecution>(entity));
        }
        if (!registry.valid(entity) ||
            !registry.all_of<SkillExecution>(entity)) {
          break;
        }

        uint32_t cast_skill_id = 0;
        entt::entity cast_owner = entt::null;
        uint64_t cast_event_id = 0;
        uint8_t cast_trigger_depth = 0;
        Tag cast_tags = Tag::None;
        float cast_mana_cost = 0.0f;
        entt::entity cast_target = entt::null;
        Vector2 cast_target_pos{0.0f, 0.0f};
        bool cast_empowered = false;
        bool is_data_driven = false;
        SkillExecutionContext vfxContext{};
        {
          auto &current_exec = registry.get<SkillExecution>(entity);
          current_exec.state = SkillState::Casting;
          current_exec.timer = 0.05f;

          vfxContext = BuildSkillVfxContext(registry, current_exec);
          cast_skill_id = current_exec.skill_id;
          cast_owner = current_exec.owner;
          cast_event_id = current_exec.cast_id;
          cast_trigger_depth = current_exec.trigger_depth;
          cast_tags = current_exec.cast_tags;
          cast_mana_cost = current_exec.cast_mana_cost;
          cast_target = current_exec.target_entity;
          cast_target_pos = current_exec.target_pos;
          cast_empowered = current_exec.is_empowered;
          if (const SkillData *skillData =
                  SkillRegistry::Get().GetSkill(cast_skill_id)) {
            is_data_driven =
                skillData->execution_mode == SkillExecutionMode::DataDriven &&
                SkillFrameworkConfig::IsCapabilitySystemEnabled();
          }
        }

        // DataDriven 的 CastImpact/VFX 由执行器统一携带 bake 后的 vfx_id_hash 发出，
        // 此处跳过以免与 Execute 双发。
        if (!is_data_driven) {
          EmitSkillVfxEvent(vfxContext, SkillVfxEventType::CastImpact,
                            cast_empowered ? 1.2f : 1.0f);
        }
        if (cast_skill_id == 3 || cast_skill_id == 4 ||
            cast_skill_id == 6 || cast_skill_id == 9) {
          EmitSkillVfxEvent(vfxContext, SkillVfxEventType::BuffEnter, 1.0f);
        }

        LOG_INFO("UpdateStates: Executing skill ID {} for entity {}",
                 cast_skill_id, (uint32_t)cast_owner);

        if (registry.valid(cast_owner)) {
          CombatEvent cast_evt = CombatEventFactory::CreateSkillCast(
              cast_owner, cast_skill_id, cast_tags, cast_mana_cost);
          cast_evt.castId = cast_event_id;
          cast_evt.trigger_depth = cast_trigger_depth;
          if (registry.valid(cast_target)) {
            cast_evt.target = cast_target;
          }
          CombatEventDispatcher::Dispatch(registry, cast_evt);
        }

        // 3050 影分身：本体真实施放（深度 0）时把技能绑定到存活的模仿分身体，
        // 并记录最近一次有效技能供后续生成的分身立即复刻。
        if (cast_trigger_depth == 0 && registry.valid(cast_owner)) {
          (void)SkillSystem::TryBindShadowCloneMimic(registry, cast_owner,
                                                     cast_skill_id,
                                                     cast_target_pos);
          constexpr Tag kExcludedMimicTags =
              Tag::Movement | Tag::Buff | Tag::Aura | Tag::Channeled;
          if ((cast_tags & kExcludedMimicTags) == Tag::None) {
            registry.emplace_or_replace<LastCastSkillComponent>(
                cast_owner,
                LastCastSkillComponent{.skill_id = cast_skill_id,
                                       .target_pos = cast_target_pos});
          }
        }

        if (!registry.valid(entity) ||
            !registry.all_of<SkillExecution>(entity)) {
          break;
        }

        // 使用本地副本调用行为/执行器，避免回调内新增/移除执行体使组件引用悬垂；
        // 回调完成后仅在实体仍持有执行组件时回收其可变字段。
        SkillExecution exec_copy = registry.get<SkillExecution>(entity);
        bool castHandled = false;
        if (auto castFunc = SkillBehaviorRegistry::GetCast(exec_copy.skill_id)) {
          castFunc(registry, exec_copy.owner, exec_copy);
          castHandled = true;
        } else if (is_data_driven) {
          castHandled = DataDrivenSkillExecutor::Execute(registry, exec_copy);
        }
        if (registry.valid(entity) &&
            registry.all_of<SkillExecution>(entity)) {
          registry.get<SkillExecution>(entity) = exec_copy;
        }
        if (!castHandled) {
          LOG_WARN("UpdateStates: No callback found for skill ID {} on entity {}",
                   exec_copy.skill_id, (uint32_t)entity);
        }

        if (!registry.valid(entity) ||
            !registry.all_of<SkillExecution>(entity)) {
          break;
        }

        // 执行后重新快照施法者信息，避免在遍历/回调期间持有组件引用。
        entt::entity echo_owner = entt::null;
        Vector2 echo_target_pos{0, 0};
        uint32_t echo_skill_id = 0;
        {
          const auto &echo_exec = registry.get<SkillExecution>(entity);
          echo_owner = echo_exec.owner;
          echo_target_pos = echo_exec.target_pos;
          echo_skill_id = echo_exec.skill_id;
        }

        if (echo_skill_id != 3 && registry.valid(echo_owner) &&
            !registry.any_of<ShadowComponent>(echo_owner)) {
          if (const auto *bf =
                  registry.try_get<BladeFormationComponent>(echo_owner)) {
            if (bf->has_spell_echo) {
              auto swordView =
                  registry.view<SpiritSwordTag, SummonComponent, Position>();
              for (auto sEnt : swordView) {
                if (swordView.get<SummonComponent>(sEnt).owner == echo_owner) {
                  const auto &sPos = swordView.get<Position>(sEnt);
                  const Vector2 sword_pos{sPos.x, sPos.y};
                  systems::SummonCombatBridge::CastSpiritSwordEcho(
                      registry, sEnt, echo_target_pos, sword_pos);
                }
              }
            }
          }
        }
        break;
      }

      case SkillState::Casting: {
        auto &exec = registry.get<SkillExecution>(entity);
        exec.state = SkillState::Settle;
        exec.timer = 0.1f;
        break;
      }

      case SkillState::Settle:
        if (auto *anim = registry.try_get<AnimationStateComponent>(entity)) {
          anim->state = EntityAnimState::Idle;
        }
        s_to_remove.push_back(entity);
        continue;

      default:
        s_to_remove.push_back(entity);
        continue;
      }
    }

    if (!registry.valid(entity) || !registry.all_of<SkillExecution>(entity)) {
      continue;
    }
    auto &anim_exec = registry.get<SkillExecution>(entity);
    const SkillState final_state = anim_exec.state;
    const float final_timer = anim_exec.timer;
    if (auto *anim = registry.try_get<AnimationStateComponent>(entity)) {
      switch (final_state) {
      case SkillState::Preparing:
        anim->state = EntityAnimState::SkillWindup;
        break;
      case SkillState::Casting:
        anim->state = EntityAnimState::SkillCasting;
        break;
      case SkillState::Settle:
        anim->state = EntityAnimState::SkillRecovery;
        break;
      default:
        break;
      }
      anim->state_timer = final_timer;
    }
  }

  if (!s_to_remove.empty()) {
    for (const auto ent : s_to_remove) {
      if (registry.valid(ent)) {
        if (const auto *ex = registry.try_get<SkillExecution>(ent)) {
          if (ex->owner != ent) {
            registry.destroy(ent);
            continue;
          }
        }
        registry.remove<SkillExecution>(ent);
      }
    }
  }
}

bool SkillSystem::TryCast(entt::registry &registry, entt::entity entity,
                          int slot_index, Vector2 target_pos) {
  auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active || slot_index < 0 || slot_index >= (int)active->slots.size())
    return false;

  auto &slot = active->slots[slot_index];
  if (slot.id == 0) {
    LOG_WARN("TryCast FAILED: No skill in slot {}", slot_index);
    return false;
  }

  // 沉默状态直接拒绝施放，不消耗资源/充能/冷却，也不创建 SkillExecution。
  if (const auto *status = registry.try_get<SkillStatusComponent>(entity);
      status != nullptr && HasActiveStatusFlag(*status, StatusFlags::Silence)) {
    LOG_TRACE("TryCast FAILED: Entity {} is silenced", (uint32_t)entity);
    return false;
  }

  if (registry.any_of<SkillExecution>(entity)) {
    LOG_TRACE("TryCast: Entity {} is already executing a skill",
              (uint32_t)entity);
    return false;
  }

  const auto *data = SkillRegistry::Get().GetSkill(slot.id);
  if (!data) {
    LOG_ERROR("TryCast FAILED: Skill ID {} data not found", slot.id);
    return false;
  }
  if ((slot.id == 10 || slot.id == 11 || slot.id == 12) &&
      !systems::BladeMasteryService::IsSignatureSkillUnlocked(registry, entity,
                                                              slot.id)) {
    LOG_WARN("TryCast FAILED: Signature skill {} is locked", slot.id);
    return false;
  }

  const SpecializedSkill *specialized =
      FindSpecializedSkill(*active, slot.id, slot_index);
  const auto *skill_contract = SkillRegistry::Get().GetSkillContract(slot.id);
  static thread_local std::vector<uint32_t> s_allocated_transmuters;
  static thread_local std::vector<uint32_t> s_allocated_triggers;
  if (!skill::ValidateContractCastConstraints(
          SkillRegistry::Get(), skill_contract, specialized, slot.id,
          &s_allocated_transmuters, &s_allocated_triggers)) {
    return false;
  }

  const auto *bakedProfile = GetValidBakedSkillProfile(registry, entity, slot.id);
  const EffectiveSkillProfile effective =
      GetEffectiveSkillProfile(registry, entity, slot.id);
  const int maxCharges = (effective.valid && effective.effective_charges > 0)
                             ? effective.effective_charges
                             : data->max_charges;
  const Tag effective_tags =
      effective.valid ? effective.effective_tags : data->tags;

  bool isSwordArrayRelocate = false;
  if (slot.id == 6) {
    // 节点判定双源：优先读 Baker 烘焙出的 feature_flags（生产常态——StatsSystem::update
    // 会先经 RebakeSkillProfiles 烘焙）；profile 尚未烘焙时回退到 skills::HasNode 读
    // allocated_points。该回退不是纯兼容死路：UI 的 SkillAssign 只改槽位、不保证置
    // StatsDirty，单测也会未经 Rebake 直接调用 TryCast，故保留以避免空指针解引用。
    // 收敛为单源的前提是「设槽/加专精即触发烘焙」，详见 A1 第二轮报告。
    const bool has675 = bakedProfile ? ((bakedProfile->delivery.feature_flags & 8388608) != 0)
                                     : skills::HasNode(specialized, 675);
    if (has675) {
      size_t activeCount = 0;
      int maxArrays = 1;
      if (bakedProfile ? ((bakedProfile->delivery.feature_flags & 16) != 0) : skills::HasNode(specialized, 610)) maxArrays = 2;
      if (bakedProfile ? ((bakedProfile->delivery.feature_flags & 32) != 0) : skills::HasNode(specialized, 611)) maxArrays = 3;

      for (auto arrEnt : registry.view<SwordArrayComponent>()) {
        if (registry.get<SwordArrayComponent>(arrEnt).owner == entity) {
          activeCount++;
        }
      }
      if (activeCount > 0 && (slot.current_charges <= 0 || activeCount >= static_cast<size_t>(maxArrays))) {
        isSwordArrayRelocate = true;
      }
    }
  }

  // 专精变形状态：本函数后续多个分支需要复用，集中读取一次。
  constexpr uint32_t kPhantomFlashSkillId = 9u;
  constexpr uint32_t kFlowingIntentCost = 1;
  // 1116 数据缺失时兜底的法力消耗百分比（数据源 status 3060 params.mana_cost_pct）。
  constexpr float kShadowDashManaPctDefault = 20.0f;
  const auto *castStatuses = registry.try_get<SkillStatusComponent>(entity);
  // 1113 川流不息：流云刺冷却归零，改为每次施放消耗 1 层剑意。
  const bool flowingRiver =
      slot.id == skills::seven_star_shared::kFlowingThrustSkillId &&
      castStatuses != nullptr &&
      HasActiveStatusFlag(*castStatuses, StatusFlags::FlowingRiver);
  // 1116 幽影闪：幻影闪移除冷却，改为消耗 20% 最大法力。
  const bool shadowDashCast =
      slot.id == kPhantomFlashSkillId && castStatuses != nullptr &&
      HasActiveStatusFlag(*castStatuses, StatusFlags::ShadowDash);

  if (maxCharges > 0 && slot.current_charges <= 0 && !isSwordArrayRelocate) {
    LOG_TRACE("TryCast: Skill {} has no charges ({} / {})", data->name_key,
              slot.current_charges, maxCharges);
    return false;
  }
  if (maxCharges <= 0 && slot.cooldown > 0.0f && !isSwordArrayRelocate &&
      !flowingRiver && !shadowDashCast) {
    LOG_TRACE("TryCast: Skill {} is on cooldown ({:.2f}s)", data->name_key,
              slot.cooldown);
    return false;
  }

  auto *stats = registry.try_get<CombatStats>(entity);
  float rcr = stats ? StatsSystem::GetStatWithTags(
                          registry, entity, StatType::ResourceCostReduction,
                          effective_tags, slot.id) /
                          100.0f
                    : 0.0f;
  float raw_mana_cost = 0.0f;
  if (effective.valid) {
    raw_mana_cost = effective.effective_mana_cost;
  } else {
    // 未烘焙（技能尚未重烘焙入档）时在此补上装备降耗，与触发路径和已结算的
    // 显示值保持同一口径；已烘焙档案内已折叠该乘算，此处不得重复应用。
    raw_mana_cost = data->mana_cost *
                    EquipmentModifierAdapter::GetEquippedManaCostMultiplier(
                        registry, entity, slot.id, data->tags);
  }
  // 834 御剑接踵: 接刃后获得的 FreeCast 使来源技能的下次施放免蓝，施放即消耗。
  // 移除按来源技能过滤 (N4-2)：仅清 skill8 自身与无归属通配的 FreeCast，
  // 不误清其它来源的同类别效果。
  if (auto *effects = registry.try_get<ActiveEffectsComponent>(entity)) {
    if (const auto *freeCast = effects->GetByKind(BuffKind::FreeCast);
        freeCast != nullptr &&
        (freeCast->source_skill_id == 0 || freeCast->source_skill_id == slot.id)) {
      raw_mana_cost = 0.0f;
      effects->RemoveByKind(BuffKind::FreeCast, 8u);
    }
  }
  if (isSwordArrayRelocate) {
    raw_mana_cost *= 0.5f; // 675: 消耗一半法力
  }
  float base_cost = raw_mana_cost * (1.0f - std::min(0.9f, rcr));

  // 955 绝影：形态期间，释放其他技能的法力消耗降低。
  if (slot.id != 9) {
    const auto *pt = registry.try_get<PhantomTranceComponent>(entity);
    if (pt != nullptr && pt->remaining > 0.0f && !pt->ending &&
        pt->params.focus_mana_reduce_pct > 0.0f) {
      base_cost *= std::max(0.0f, 1.0f - pt->params.focus_mana_reduce_pct);
    }
  }

  const auto shadowHook = CheckPreCastShadowDuplication(registry, entity, data, base_cost, stats);
  float final_mana_cost = std::max(0.0f, base_cost + shadowHook.extra_cost);

  // 1116 幽影闪：以 20% 最大法力替代原法力消耗；法力不足时拒绝施放。
  if (shadowDashCast && stats != nullptr) {
    const float manaPct =
        GetActiveStatusParam(*castStatuses, StatusFlags::ShadowDash,
                             "mana_cost_pct", kShadowDashManaPctDefault) /
        100.0f;
    base_cost = stats->max_mana * std::max(0.0f, manaPct);
    final_mana_cost = std::max(0.0f, base_cost + shadowHook.extra_cost);
    if (stats->mana < base_cost) {
      LOG_INFO("ShadowDash: reject cast {} (mana {:.1f} < {:.1f})", slot.id,
               stats->mana, base_cost);
      return false;
    }
  }

  // 1113 川流不息：无剑意或法力不足时拒绝施放；剑意先于法力扣除结算，
  // 避免出现扣蓝但未施放（或未扣剑意）的资源错配。
  if (flowingRiver) {
    if (stats != nullptr && stats->mana < final_mana_cost) {
      LOG_INFO("FlowingRiver: reject cast {} (mana insufficient)", slot.id);
      return false;
    }
    if (!SkillSystem::ConsumeSwordIntent(registry, entity,
                                         static_cast<int>(kFlowingIntentCost),
                                         skills::seven_star_shared::kFlowingThrustSkillId)) {
      LOG_INFO("FlowingRiver: reject cast {} (no sword intent)", slot.id);
      return false;
    }
  }

  if (stats) {
    float total_cost = final_mana_cost;

    const bool demonBladeLifeSpend =
        total_cost > 0.0f &&
        systems::BladeResourceService::IsDemonBladeActive(registry, entity);
    bool bloodMagic = false;
    if (total_cost > 0.0f) {
      if (const auto *statuses =
              registry.try_get<SkillStatusComponent>(entity)) {
        bloodMagic =
            HasActiveStatusFlag(*statuses, StatusFlags::BloodMagic);
      }
    }
    if (bloodMagic) {
      // 3053 鲜血魔法：技能法力消耗的 50% 转由生命支付，剩余法力部分被免除。
      // 法力不足（含 0 蓝）不拒绝施放，因此这里只校验并扣生命，不再扣蓝。
      // 生命不足以支付时拒绝施放，保证扣血永不致死（0 生命无法施放）。
      const float life_cost = total_cost * 0.5f;
      auto *health = registry.try_get<HealthComponent>(entity);
      if (life_cost > 0.0f &&
          (health == nullptr || health->current <= life_cost)) {
        LOG_INFO("BloodMagic: reject cast {} (hp {} <= life cost {})", slot.id,
                 health != nullptr ? health->current : 0.0f, life_cost);
        return false;
      }
      if (life_cost > 0.0f) {
        health->current -= life_cost;
        (void)registry.get_or_emplace<StatsDirty>(entity);
      }
    } else if (demonBladeLifeSpend) {
      if (!systems::BladeResourceService::TrySpendLifeForDemonBladeCast(
              registry, entity, total_cost, slot.id)) {
        return false;
      }
    } else {
      if (stats->mana < total_cost)
        return false;
      (void)systems::SpendManaAndEmit(registry, entity, stats->mana, total_cost,
                                     slot.id, 0);
    }
  }

  // 1113/1116：词缀效果让技能绕开冷却闸门，施放成立后清除槽位残留冷却，
  // 避免形态结束或效果移除后旧冷却继续拦截；充能次数仍按原规则扣减。
  if (flowingRiver || shadowDashCast) {
    slot.cooldown = 0.0f;
  }

  if (shadowHook.duplicate) {
    ExecutePreCastShadowDuplication(registry, entity, slot.id, target_pos, stats);
  }

  if (!isSwordArrayRelocate && !flowingRiver && !shadowDashCast) {
    if (maxCharges > 0) {
      if (slot.current_charges >= maxCharges) {
        float cdr = StatsSystem::GetStatWithTags(registry, entity,
                                                 StatType::CooldownReduction,
                                                 effective_tags, slot.id) /
                    100.0f;
        float recovery = stats ? stats->cooldown_recovery_speed : 1.0f;
        // Optimization: For Channeled skills with very long cooldowns (like 60s),
        // we might NOT want to start cooldown here but when channeling ends?
        // But preventing abuse is safer.
        float raw_cooldown = effective.valid ? effective.effective_cooldown : data->cooldown;
        slot.cooldown = (raw_cooldown / recovery) * (1.0f - std::min(0.75f, cdr));
      }
      slot.current_charges--;
    } else {
      float raw_cooldown = effective.valid ? effective.effective_cooldown : data->cooldown;
      if (raw_cooldown > 0.0f) {
        float cdr = StatsSystem::GetStatWithTags(registry, entity,
                                                 StatType::CooldownReduction,
                                                 effective_tags, slot.id) /
                    100.0f;
        float recovery = stats ? stats->cooldown_recovery_speed : 1.0f;
        slot.cooldown = (raw_cooldown / recovery) * (1.0f - std::min(0.75f, cdr));
      }
    }
  }

  const uint64_t cast_id = SkillSystem::NextCastId();

  auto &exec = registry.emplace<SkillExecution>(entity);
  exec.skill_id = slot.id;
  exec.owner = entity;
  exec.cast_id = cast_id;
  exec.slot_index = slot_index;
  exec.state = SkillState::Preparing;
  exec.timer = 0.1f;
  exec.target_pos = target_pos;
  exec.trigger_depth = 0;
  exec.cast_tags = effective_tags;
  exec.cast_mana_cost = final_mana_cost;
  exec.target_entity = entt::null;
  SkillSystem::RememberCastDepth(exec.cast_id, exec.trigger_depth);

  // Populate active_nodes from Specialization
  PopulateActiveNodesFromSpecialized(specialized, exec);

  if (specialized != nullptr) {
    const auto nodeIds =
        SkillSpecModifierAdapter::CollectAllocatedNodeIds(*specialized);
    const Tag skillTags = (data != nullptr) ? data->tags : Tag::None;
    if (SkillSpecModifierAdapter::EvaluateDamageMultiplier(slot.id, skillTags,
                                                           nodeIds) >
            1.0f &&
        stats != nullptr) {
      exec.has_snapshot = true;
      exec.snapshot.stats = *stats;
      SkillSpecModifierAdapter::ApplyHeavyMomentumToDamageMultipliers(
          exec.snapshot.stats.damage_multipliers, slot.id, skillTags, nodeIds);
    }
  }

  if (specialized && skill_contract) {
    auto &runtime = registry.get_or_emplace<SkillContractRuntimeComponent>(entity);
    runtime.version = kSkillContractRuntimeVersion;
    if (!s_allocated_transmuters.empty()) {
      runtime.active_transmuter_node_by_skill[slot.id] =
          s_allocated_transmuters.front();
    } else {
      runtime.active_transmuter_node_by_skill.erase(slot.id);
    }
  }

  const SkillExecutionContext castStartContext = BuildSkillVfxContext(registry, exec);
  EmitSkillVfxEvent(castStartContext, SkillVfxEventType::CastStart,
                    exec.is_empowered ? 1.15f : 1.0f);

  LOG_INFO("TryCast SUCCESS: Entity {} casting skill ID {} ({})",
           (uint32_t)entity, slot.id, data->name_key);
  return true;
}

void SkillSystem::HandleSkillInput(entt::registry &registry,
                                   entt::entity entity, int slot_index,
                                   Vector2 target_pos) {
  auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active || slot_index < 0 || slot_index >= (int)active->slots.size())
    return;

  auto &slot = active->slots[slot_index];
  if (slot.id == 0)
    return;

  // 1114 万剑归宗：灵剑决持续形态再次按下即主动关闭。
  if (slot.id == kBladeFormationSkillId) {
    const auto *formation = registry.try_get<BladeFormationComponent>(entity);
    if (formation != nullptr && formation->continuous &&
        !registry.any_of<SkillExecution>(entity)) {
      CloseContinuousBladeFormation(registry, entity);
      return;
    }
  }

  // 1. Maintain Channeling
  if (auto *beam = registry.try_get<BeamChannelComponent>(entity)) {
    if (beam->skill_id == slot.id) {
      // channel_timer 是技能7 专用的输入保活窗口：按住时刷新、松手归零即结束。
      // 技能5（InfiniteBlades）不读取该字段，收尾只由 max_channel_time 决定，
      // 因此仅对技能7 写入，避免技能5 产生无消费点的死写。
      constexpr uint32_t kMindBladeSkillId = 7u;
      if (beam->skill_id == kMindBladeSkillId) {
        beam->channel_timer = 0.25f;
      }
      // 使光束目标跟随输入
      beam->target_pos = target_pos;
      return;
    }
    // 引导其他技能时忽略该输入（或可在此打断）
    return;
  }

  // 2. Start New Cast
  TryCast(registry, entity, slot_index, target_pos);
}

bool SkillSystem::AddTalentPoint(entt::registry &registry, entt::entity entity,
                                 uint32_t skill_id, uint32_t node_id) {
  auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active)
    return false;

  SpecializedSkill *specialized = nullptr;
  for (auto &slot : active->specialized_slots) {
    if (slot.skill_id == skill_id) {
      specialized = &slot;
      break;
    }
  }
  if (!specialized) {
    LOG_WARN(
        "Cannot add talent point: Skill {} is not specialized for entity {}",
        skill_id, (uint32_t)entity);
    return false;
  }

  const auto *tree = SkillRegistry::Get().GetSkillTree(skill_id);
  if (!tree)
    return false;

  auto node_it = tree->nodes.find(node_id);
  if (node_it == tree->nodes.end())
    return false;
  const auto &node = node_it->second;

  // 读点 helper：不存在返回 0（已分配节点点数恒 ≥1）。
  int current_pts = skills::ReadPoints(specialized, node_id);
  if (current_pts >= node.max_points) {
    LOG_WARN("Cannot add talent point: Node {} already at max ({}/{})", node_id,
             current_pts, node.max_points);
    return false;
  }

  bool has_valid_prereq = false;
  bool has_reachable_prereq = false;
  bool prereq_satisfied = node.prerequisites.empty();
  for (const auto &pre_req : node.prerequisites) {
    const uint32_t pre_id = pre_req.node_id;
    if (pre_id == 0) {
      continue;
    }
    const auto pre_it = tree->nodes.find(pre_id);
    if (pre_it == tree->nodes.end()) {
      continue;
    }
    has_valid_prereq = true;
    // 读点 helper：不存在返回 0（已分配节点点数恒 ≥1）。
    int pre_pts = skills::ReadPoints(specialized, pre_id);
    const int required_points =
        (pre_req.required_points > 0) ? pre_req.required_points : 1;
    // 前置节点自身 max_points 必须能覆盖门槛，否则该前置结构上永不可满足
    if (pre_it->second.max_points >= required_points) {
      has_reachable_prereq = true;
    }
    if (pre_pts >= required_points) {
      prereq_satisfied = true;
      break;
    }
  }
  if (!prereq_satisfied && has_valid_prereq) {
    if (!has_reachable_prereq) {
      // 所有有效前置的门槛均超过其 max_points，节点因数据缺陷永久不可达
      LOG_WARN(
          "Cannot add talent point: node {} is unreachable - every prerequisite "
          "requires more points than its max_points allows",
          node_id);
    } else {
      LOG_WARN("Cannot add talent point: no prerequisite met for node {}",
               node_id);
    }
    return false;
  }

  const NodeContractData *node_contract =
      SkillRegistry::Get().GetNodeContract(skill_id, node_id);
  const uint8_t exclusion_group =
      node_contract ? node_contract->keystone_exclusion_group : 0u;

  static thread_local std::vector<uint32_t> s_excluded_nodes;
  s_excluded_nodes.clear();
  int refunded_points_from_exclusion = 0;
  if (exclusion_group != 0) {
    for (const auto &[other_node_id, other_points] :
         specialized->allocated_points) {
      if (other_node_id == node_id || other_points <= 0) {
        continue;
      }
      const auto *other_contract =
          SkillRegistry::Get().GetNodeContract(skill_id, other_node_id);
      if (!other_contract) {
        continue;
      }
      if (other_contract->keystone_exclusion_group != exclusion_group) {
        continue;
      }
      refunded_points_from_exclusion += other_points;
      s_excluded_nodes.push_back(other_node_id);
    }
  }

  if (active->available_talent_points + refunded_points_from_exclusion <= 0) {
    LOG_WARN("Cannot add talent point: No points available for entity {}",
             (uint32_t)entity);
    return false;
  }

  const int projected_spent = specialized->GetPointsSpent() -
                              refunded_points_from_exclusion + 1;
  if (projected_spent > specialized->GetMaxPoints()) {
    LOG_WARN("Cannot add talent point: Skill {} has reached max points ({}/{})",
             skill_id, specialized->GetPointsSpent(),
             specialized->GetMaxPoints());
    return false;
  }

  if (!s_excluded_nodes.empty()) {
    for (const uint32_t excluded_node_id : s_excluded_nodes) {
      // 读点 helper：不存在返回 0；已分配节点点数恒 ≥1，故非正即未分配。
      const int excluded_points =
          skills::ReadPoints(specialized, excluded_node_id);
      if (excluded_points <= 0) {
        continue;
      }
      active->available_talent_points += excluded_points;
      specialized->allocated_points.erase(excluded_node_id);
      if (auto *runtime =
              registry.try_get<SkillContractRuntimeComponent>(entity)) {
        runtime->trigger_cooldowns.erase(excluded_node_id);
      }
    }
    LOG_INFO(
        "Entity {} anti-meta exclusion applied for skill {} group {} replacing "
        "node {}",
        static_cast<uint32_t>(entity), skill_id,
        static_cast<uint32_t>(exclusion_group), node_id);
  }

  active->available_talent_points--;
  specialized->allocated_points[node_id] = current_pts + 1;
  (void)registry.get_or_emplace<StatsDirty>(entity);

  LOG_INFO("Entity {} spent talent point on Skill {} -> Node {} ({}/{})",
           (uint32_t)entity, skill_id, node_id,
           specialized->allocated_points[node_id], node.max_points);

  return true;
}

bool SkillSystem::ResetTalents(entt::registry &registry, entt::entity entity,
                               uint32_t skill_id) {
  auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active)
    return false;

  SpecializedSkill *specialized = nullptr;
  for (auto &slot : active->specialized_slots) {
    if (slot.skill_id == skill_id) {
      specialized = &slot;
      break;
    }
  }
  if (!specialized)
    return false;

  int points_to_refund = 0;
  static thread_local std::vector<uint32_t> s_reset_node_ids;
  s_reset_node_ids.clear();
  for (auto [node_id, pts] : specialized->allocated_points) {
    points_to_refund += pts;
    if (pts > 0) {
      s_reset_node_ids.push_back(node_id);
    }
  }

  active->available_talent_points += points_to_refund;
  specialized->allocated_points.clear();
  if (auto *runtime = registry.try_get<SkillContractRuntimeComponent>(entity)) {
    runtime->active_transmuter_node_by_skill.erase(skill_id);
    for (const uint32_t node_id : s_reset_node_ids) {
      runtime->trigger_cooldowns.erase(node_id);
    }
  }

  (void)registry.get_or_emplace<StatsDirty>(entity);
  LOG_INFO("Entity {} reset talents for Skill {}. Refunded {} points.",
           (uint32_t)entity, skill_id, points_to_refund);

  return true;
}

bool SkillSystem::ClearAllTalents(entt::registry &registry,
                                  entt::entity entity) {
  auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active)
    return false;

  int total_refunded = 0;
  for (auto &slot : active->specialized_slots) {
    if (slot.skill_id == INVALID_SKILL_ID)
      continue;

    for (auto [node_id, pts] : slot.allocated_points) {
      total_refunded += pts;
    }
    slot.allocated_points.clear();
  }

  active->available_talent_points += total_refunded;
  if (auto *runtime = registry.try_get<SkillContractRuntimeComponent>(entity)) {
    runtime->active_transmuter_node_by_skill.clear();
    runtime->trigger_cooldowns.clear();
  }
  (void)registry.get_or_emplace<StatsDirty>(entity);
  LOG_INFO("Entity {} cleared all talents. Refunded {} points.",
           (uint32_t)entity, total_refunded);

  return true;
}

Tag SkillSystem::GetEffectiveSkillTags(entt::registry &registry,
                                       entt::entity entity, uint32_t skill_id) {
  // Start with base tags from skill definition
  const auto *skill = SkillRegistry::Get().GetSkill(skill_id);
  if (!skill)
    return Tag::None;

  Tag tags = skill->tags;

  // Apply talent modifications
  auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active)
    return tags;

  // Find the specialized slot for this skill
  for (const auto &spec : active->specialized_slots) {
    if (spec.skill_id != skill_id)
      continue;

    const auto *tree = SkillRegistry::Get().GetSkillTree(skill_id);
    if (!tree)
      break;

    const auto *contract = SkillRegistry::Get().GetSkillContract(skill_id);
    const auto *runtime =
        registry.try_get<SkillContractRuntimeComponent>(entity);

    uint32_t selected_transmuter = 0;
    if (runtime) {
      const auto it = runtime->active_transmuter_node_by_skill.find(skill_id);
      if (it != runtime->active_transmuter_node_by_skill.end()) {
        selected_transmuter = it->second;
      }
    }
    if (selected_transmuter == 0 && contract) {
      for (const uint32_t preferred : contract->transmuter_node_ids) {
        if (preferred == 0) {
          continue;
        }
        if (skills::HasNode(spec, preferred)) {
          selected_transmuter = preferred;
          break;
        }
      }
    }
    if (selected_transmuter == 0) {
      for (const auto &[node_id, points] : spec.allocated_points) {
        if (points <= 0) {
          continue;
        }
        const auto *node_contract =
            SkillRegistry::Get().GetNodeContract(skill_id, node_id);
        if (!node_contract || node_contract->role != SpecNodeRole::Transmuter) {
          continue;
        }
        if (selected_transmuter == 0 || node_id < selected_transmuter) {
          selected_transmuter = node_id;
        }
      }
    }

    for (const auto &[node_id, points] : spec.allocated_points) {
      if (points <= 0)
        continue;

      const auto *node_contract =
          SkillRegistry::Get().GetNodeContract(skill_id, node_id);
      if (node_contract && node_contract->role == SpecNodeRole::Transmuter &&
          selected_transmuter != 0 && node_id != selected_transmuter) {
        continue;
      }
      // 透变节点已由 selected_transmuter 过滤，互斥组过滤只作用于密钥节点
      if (node_contract && node_contract->keystone_exclusion_group != 0 &&
          node_contract->role != SpecNodeRole::Transmuter) {
        const uint32_t selected_keystone = ResolveActiveKeystoneByGroup(
            spec, skill_id, node_contract->keystone_exclusion_group);
        if (selected_keystone != 0 && selected_keystone != node_id) {
          continue;
        }
      }

      auto it = tree->nodes.find(node_id);
      if (it == tree->nodes.end())
        continue;

      const auto &node = it->second;

      // Add tags from this talent
      tags = tags | node.add_tags;

      // Remove tags from this talent (using bitwise AND with NOT)
      tags = tags & ~node.remove_tags;
    }
    break;
  }

  return tags;
}

uint32_t SkillSystem::GetActiveTransmuterNode(const entt::registry &registry,
                                              entt::entity entity,
                                              uint32_t skill_id) {
  const auto *runtime = registry.try_get<SkillContractRuntimeComponent>(entity);
  if (!runtime) {
    return 0;
  }
  auto it = runtime->active_transmuter_node_by_skill.find(skill_id);
  if (it == runtime->active_transmuter_node_by_skill.end()) {
    return 0;
  }
  return it->second;
}

bool SkillSystem::NodeAffectsSwordIntent(const entt::registry &,
                                         uint32_t skill_id, uint32_t node_id) {
  const auto *node_contract =
      SkillRegistry::Get().GetNodeContract(skill_id, node_id);
  return node_contract ? node_contract->affects_sword_intent : false;
}

bool SkillSystem::NodeAffectsSwordStep(const entt::registry &, uint32_t skill_id,
                                       uint32_t node_id) {
  const auto *node_contract =
      SkillRegistry::Get().GetNodeContract(skill_id, node_id);
  return node_contract ? node_contract->affects_sword_step : false;
}

bool SkillSystem::CanApplyScopePolicy(const entt::registry &registry,
                                      entt::entity entity,
                                      uint32_t context_skill_id,
                                      uint32_t source_skill_id,
                                      ScopePolicy scope) {
  switch (scope) {
  case ScopePolicy::SkillOnly:
    return context_skill_id != 0 && context_skill_id == source_skill_id;
  case ScopePolicy::GlobalAlways:
    return true;
  case ScopePolicy::GlobalWhileBuffActive:
    if (const auto *beam = registry.try_get<BeamChannelComponent>(entity)) {
      if (beam->skill_id == source_skill_id) {
        return true;
      }
    }
    // 技能9 绝影形态/附魔窗口同样视为 buff 激活（991 意念穿透等节点）。
    if (const auto *trance = registry.try_get<PhantomTranceComponent>(entity)) {
      if (source_skill_id == 9 &&
          (trance->remaining > 0.0f || trance->enchant_remaining > 0.0f)) {
        return true;
      }
    }
    return false;
  default:
    return false;
  }
}

bool SkillSystem::IsNodeExcludedByMutualKeystone(
    const entt::registry &registry, entt::entity entity, uint32_t skill_id,
    uint32_t node_id) {
  if (!registry.valid(entity)) {
    return false;
  }
  const auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active) {
    return false;
  }

  const SpecializedSkill *specialized = nullptr;
  for (const auto &slot : active->specialized_slots) {
    if (slot.skill_id == skill_id) {
      specialized = &slot;
      break;
    }
  }
  if (!specialized) {
    return false;
  }

  const auto *node_contract =
      SkillRegistry::Get().GetNodeContract(skill_id, node_id);
  if (!node_contract || node_contract->keystone_exclusion_group == 0) {
    return false;
  }

  const uint32_t selected_node =
      ResolveActiveKeystoneByGroup(*specialized, skill_id,
                                   node_contract->keystone_exclusion_group);
  return selected_node != 0 && selected_node != node_id;
}

bool SkillSystem::HasAllocatedNode(const entt::registry &registry,
                                   entt::entity entity, uint32_t skill_id,
                                   uint32_t node_id) {
  if (!registry.valid(entity)) {
    return false;
  }
  const auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active) {
    return false;
  }
  for (const auto &slot : active->specialized_slots) {
    if (slot.skill_id != skill_id) {
      continue;
    }
    // 找到对应技能的专精槽即返回，避免同名节点在其他技能上被误判命中。
    return skills::HasNode(slot, node_id);
  }
  return false;
}

bool SkillSystem::GainSwordIntent(entt::registry &registry, entt::entity entity,
                                  int amount, uint32_t source_skill_id) {
  if (amount <= 0) {
    return false;
  }
  if (registry.all_of<BladeResourceComponent>(entity)) {
    return systems::BladeResourceService::Gain(registry, entity, amount,
                                               source_skill_id);
  }
  auto *intent = registry.try_get<SwordIntentComponent>(entity);
  if (!intent) {
    return false;
  }
  const int before = intent->stacks;
  intent->stacks = std::min(intent->max_stacks, intent->stacks + amount);
  if (intent->stacks == before) {
    return false;
  }
  intent->time_since_last_gain = 0.0f;
  intent->decay_tick_timer = 0.0f;
  (void)registry.get_or_emplace<StatsDirty>(entity);
  // 无 BladeResourceComponent 的旧路径也要发获得事件，保持两条资源通道语义一致。
  // 该路径不在触发链内（生命周期/外部直接获得），派发深度按 0 处理。
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateResourceGained(
                    entity, Tag::SwordSkill,
                    static_cast<float>(intent->stacks - before),
                    static_cast<float>(intent->stacks),
                    static_cast<float>(intent->max_stacks), 0));
  LOG_INFO("SwordIntent gain: entity={} skill={} delta={} stacks={}/{}",
           static_cast<uint32_t>(entity), source_skill_id, intent->stacks - before,
           intent->stacks, intent->max_stacks);
  return true;
}

bool SkillSystem::ConsumeSwordIntent(entt::registry &registry,
                                     entt::entity entity, int amount,
                                     uint32_t source_skill_id) {
  if (amount <= 0) {
    return false;
  }
  if (registry.all_of<BladeResourceComponent>(entity)) {
    const bool consumed = systems::BladeResourceService::Consume(
        registry, entity, amount, source_skill_id);
    if (consumed && source_skill_id != 0) {
      SkillExecutionContext consumeContext = BuildSkillVfxContextFromEvent(
          registry, entity, source_skill_id, 0u,
          ResolveEntityWorldPosition(registry, entity));
      EmitSkillVfxEvent(consumeContext, SkillVfxEventType::EmpoweredConsume,
                       1.1f);
    }
    return consumed;
  }
  auto *intent = registry.try_get<SwordIntentComponent>(entity);
  if (!intent || intent->stacks < amount) {
    return false;
  }
  if (systems::BladeResourceService::ShouldWaiveBladeConsumption(registry,
                                                                 entity)) {
    return true;
  }
  intent->stacks -= amount;
  intent->time_since_last_gain = 0.0f;
  intent->decay_tick_timer = 0.0f;
  (void)registry.get_or_emplace<StatsDirty>(entity);
  CombatEventDispatcher::Dispatch(
      registry, CombatEventFactory::CreateResourceConsumed(
                    entity, Tag::SwordSkill, static_cast<float>(amount),
                    source_skill_id));
  if (source_skill_id != 0) {
    SkillExecutionContext consumeContext = BuildSkillVfxContextFromEvent(
        registry, entity, source_skill_id, 0u,
        ResolveEntityWorldPosition(registry, entity));
    EmitSkillVfxEvent(consumeContext, SkillVfxEventType::EmpoweredConsume, 1.1f);
  }
  LOG_INFO("SwordIntent consume: entity={} skill={} delta={} stacks={}/{}",
           static_cast<uint32_t>(entity), source_skill_id, amount, intent->stacks,
           intent->max_stacks);
  return true;
}

void SkillSystem::RebakeSkillProfiles(entt::registry &registry, entt::entity entity) {
  auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active)
    return;

  for (size_t i = 0; i < SkillConstants::MAX_SKILL_SLOTS; ++i) {
    const uint32_t skill_id = active->slots[i].id;
    if (skill_id == 0 || skill_id == INVALID_SKILL_ID) {
      const uint32_t old_skill_id = active->baked_profiles[i].skill_id;
      if (old_skill_id != 0 && old_skill_id != INVALID_SKILL_ID) {
        bool still_equipped = false;
        for (size_t k = 0; k < SkillConstants::MAX_SKILL_SLOTS; ++k) {
          if (k != i && active->slots[k].id == old_skill_id) {
            still_equipped = true;
            break;
          }
        }
        if (!still_equipped) {
          SkillSpecializationBaker::SyncTriggerRules(registry, entity, old_skill_id, nullptr);
        }
      }
      if (!(active->baked_profiles[i] == BakedSkillProfile{})) {
        active->baked_profiles[i] = BakedSkillProfile{};
      }
      continue;
    }

    const auto *skillData = SkillRegistry::Get().GetSkill(skill_id);
    if (!skillData) {
      BakedSkillProfile p{};
      p.skill_id = skill_id;
      if (!(active->baked_profiles[i] == p)) {
        active->baked_profiles[i] = p;
      }
      continue;
    }

    const SpecializedSkill *specPtr = nullptr;
    for (const auto &spec : active->specialized_slots) {
      if (spec.skill_id == skill_id) {
        specPtr = &spec;
        break;
      }
    }

    SkillSpecializationBaker::SyncTriggerRules(registry, entity, skill_id, specPtr);

    BakedSkillProfile new_profile{};
    SkillSpecializationBaker::Bake(registry, entity, skill_id, specPtr, new_profile, nullptr);

    // 幂等判断：先比较后写入，未变化时跳过写回
    if (active->baked_profiles[i] == new_profile) {
      continue;
    }
    active->baked_profiles[i] = new_profile;
  }
}

const BakedSkillProfile *SkillSystem::GetBakedSkillProfile(const entt::registry &registry,
                                                          entt::entity entity,
                                                          uint32_t skill_id) {
  const auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active)
    return nullptr;

  for (size_t i = 0; i < SkillConstants::MAX_SKILL_SLOTS; ++i) {
    if (active->baked_profiles[i].skill_id == skill_id) {
      return &active->baked_profiles[i];
    }
  }
  return nullptr;
}

const BakedSkillProfile *
SkillSystem::GetValidBakedSkillProfile(const entt::registry &registry,
                                      entt::entity entity, uint32_t skill_id) {
  const BakedSkillProfile *profile = GetBakedSkillProfile(registry, entity, skill_id);
  return (profile != nullptr && profile->is_baked) ? profile : nullptr;
}

void SkillSystem::RebakeAuxProfiles(
    entt::registry &registry, entt::entity entity,
    const std::vector<uint32_t> &extra_aux_ids) {
  if (!registry.valid(entity)) {
    return;
  }

  auto is_aux_active = [](uint32_t id) { return id >= 1000 && id <= 1999; };
  auto is_aux_derived = [](uint32_t id) { return id >= 2000 && id <= 2999; };
  auto is_aux_any = [&](uint32_t id) {
    return is_aux_active(id) || is_aux_derived(id);
  };

  std::vector<uint32_t> candidates;
  auto push_candidate = [&](uint32_t id) {
    if (id == 0 || id == INVALID_SKILL_ID) {
      return;
    }
    if (std::find(candidates.begin(), candidates.end(), id) ==
        candidates.end()) {
      candidates.push_back(id);
    }
  };

  // 1) 实体已装配的 1000..1999 DataDriven 主动技能；同时收集其直接派生钩子。
  if (const auto *active = registry.try_get<ActiveSkillsComponent>(entity)) {
    std::vector<uint32_t> equipped_active;
    for (const auto &slot : active->slots) {
      if (!is_aux_active(slot.id)) {
        continue;
      }
      const SkillData *skillData = SkillRegistry::Get().GetSkill(slot.id);
      if (!skillData ||
          skillData->execution_mode != SkillExecutionMode::DataDriven) {
        LOG_WARN("RebakeAuxProfiles skipped non-DataDriven active aux skill {}",
                 slot.id);
        continue;
      }
      push_candidate(slot.id);
      equipped_active.push_back(slot.id);
    }

    for (const uint32_t active_id : equipped_active) {
      const SkillData *active_data = SkillRegistry::Get().GetSkill(active_id);
      if (!active_data) {
        continue;
      }
      const DataDrivenSkillProfile &profile =
          active_data->data_driven_profile;
      const uint32_t derived_ids[] = {
          profile.on_hit_skill_id,
          profile.on_arrive_skill_id,
          profile.on_expire_skill_id,
          profile.apply_status_skill_id,
      };
      for (const uint32_t derived_id : derived_ids) {
        if (is_aux_derived(derived_id)) {
          push_candidate(derived_id);
        }
      }
    }
  }

  // 2) 调用方追加的辅助技能 ID（如状态机扩展能力）。
  for (const uint32_t extra_id : extra_aux_ids) {
    if (!is_aux_any(extra_id)) {
      LOG_WARN("RebakeAuxProfiles ignored out-of-range aux id {}", extra_id);
      continue;
    }
    push_candidate(extra_id);
  }

  // 3) 升序去重，保证缓存布局确定性稳定。
  std::sort(candidates.begin(), candidates.end());

  BakedAuxProfileCache new_cache{};
  for (const uint32_t skill_id : candidates) {
    const SkillData *skillData = SkillRegistry::Get().GetSkill(skill_id);
    if (!skillData ||
        skillData->execution_mode != SkillExecutionMode::DataDriven) {
      LOG_WARN("RebakeAuxProfiles skipped non-DataDriven or unknown aux id {}",
               skill_id);
      continue;
    }
    if (new_cache.count >= BakedAuxProfileCache::kMaxAuxProfiles) {
      LOG_WARN("RebakeAuxProfiles cache full ({} slots), stopping insertions",
               BakedAuxProfileCache::kMaxAuxProfiles);
      break;
    }

    BakedAuxProfile profile{};
    if (!SkillSpecializationBaker::BakeDataDriven(registry, entity, skill_id,
                                                 profile)) {
      LOG_WARN("RebakeAuxProfiles failed to bake aux skill {}", skill_id);
      continue;
    }
    new_cache.profiles[new_cache.count++] = profile;
  }

  registry.emplace_or_replace<BakedAuxProfileCache>(entity, new_cache);
}

const BakedAuxProfile *SkillSystem::GetValidBakedAuxProfile(
    const entt::registry &registry, entt::entity entity, uint32_t skill_id) {
  const auto *cache = registry.try_get<BakedAuxProfileCache>(entity);
  if (!cache) {
    return nullptr;
  }
  const size_t count =
      std::min<size_t>(cache->count, BakedAuxProfileCache::kMaxAuxProfiles);
  for (size_t i = 0; i < count; ++i) {
    if (cache->profiles[i].skill_id == skill_id) {
      return cache->profiles[i].is_baked ? &cache->profiles[i] : nullptr;
    }
  }
  return nullptr;
}

EffectiveSkillProfile SkillSystem::GetEffectiveSkillProfile(
    const entt::registry &registry, entt::entity entity, uint32_t skill_id) {
  EffectiveSkillProfile out{};
  const auto *data = SkillRegistry::Get().GetSkill(skill_id);
  if (!data) {
    return out;
  }
  out.data_driven = data->execution_mode == SkillExecutionMode::DataDriven;
  out.effective_level = 1;
  out.effective_cooldown = data->cooldown;
  out.effective_mana_cost = data->mana_cost;
  out.effective_charges = data->max_charges;
  out.effective_tags = data->tags;
  out.more_damage_mult = 1.0f;

  if (out.data_driven) {
    const BakedAuxProfile *aux = GetValidBakedAuxProfile(registry, entity, skill_id);
    BakedAuxProfile stack_profile{};
    if (aux == nullptr && registry.valid(entity) && skill_id >= 1000) {
      // 缓存失效或缺失时以栈上烘焙兜底，仅读取实体状态，不修改世界。
      if (SkillSpecializationBaker::BakeDataDriven(
              const_cast<entt::registry &>(registry), entity, skill_id,
              stack_profile) &&
          stack_profile.is_baked) {
        aux = &stack_profile;
      }
    }
    if (aux == nullptr || !aux->is_baked) {
      return out;
    }
    out.valid = true;
    out.effective_level = std::max(1, aux->effective_level);
    out.effective_cooldown = aux->effective_cooldown;
    out.effective_mana_cost = aux->effective_mana_cost;
    out.effective_charges = aux->effective_charges > 0
                                ? aux->effective_charges
                                : data->max_charges;
    out.effective_tags = aux->effective_tags;
    out.more_damage_mult = aux->more_damage_mult * aux->delivery.damage_mult;
    return out;
  }

  const BakedSkillProfile *profile = GetValidBakedSkillProfile(registry, entity, skill_id);
  if (profile == nullptr) {
    return out;
  }
  out.valid = true;
  out.effective_level = std::max(1, profile->effective_level);
  out.effective_cooldown = profile->effective_cooldown;
  out.effective_mana_cost = profile->effective_mana_cost;
  out.effective_charges = profile->effective_charges > 0
                              ? profile->effective_charges
                              : data->max_charges;
  out.effective_tags = profile->effective_tags;
  out.more_damage_mult = profile->more_damage_mult;
  return out;
}

} // namespace NoMoreDay
