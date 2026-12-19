#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "game/foundation/components/skill/SkillTreeDefs.hpp"
#include "game/foundation/components/skill/ShadowCastTag.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "core/logging/Logger.hpp"
#include "engine/render/GPUSkillEffectSystem.hpp"
#include "engine/render/core/QualityTierManager.hpp"

namespace NoMoreDay {

using SkillSystemDetail::kBladeFormationSkillId;
using SkillSystemDetail::kInfiniteFormationManaPerSecond;
using SkillSystemDetail::kMaxTriggerDepth;
using SkillSystemDetail::ResolveManaUpkeepPerSecond;
using SkillSystemDetail::FindSkillSlotById;
using SkillSystemDetail::FindSpecializedSkill;
using SkillSystemDetail::FindSpecializedSkillContext;
using SkillSystemDetail::LogGuardBlocked;
using SkillSystemDetail::PopulateActiveNodesFromSpecialized;
using SkillSystemDetail::ResolveActiveKeystoneByGroup;
using SkillSystemDetail::ResolveEntityWorldPosition;
using SkillSystemDetail::TickTriggerCooldowns;
using SkillSystemDetail::CloseContinuousBladeFormation;
using SkillSystemDetail::HasSwordWeaponEquipped;

// Static scratch buffers to avoid per-frame allocations in hot paths
// (Replaced by local/thread_local buffers for safety and performance)

namespace {

constexpr size_t kCastDepthRetention = 4096;

uint8_t ResolveCurrentQualityTier() {
  auto &qualityManager = render::core::QualityTierManager::Get();
  if (!qualityManager.IsInitialized()) {
    return static_cast<uint8_t>(render::core::QualityTier::Medium);
  }
  return static_cast<uint8_t>(qualityManager.GetTier());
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
                                                    Tag tags) {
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
                       const float intensity,
                       const uint32_t nodeRoleMask) {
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



} // namespace

namespace SkillSystemDetail {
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




Vector2 ResolveEntityWorldPosition(const entt::registry &registry,
                                   entt::entity entity,
                                   Vector2 fallback) {
  if (!registry.valid(entity) || !registry.all_of<Position>(entity)) {
    return fallback;
  }
  const auto &position = registry.get<Position>(entity);
  return {position.x, position.y};
}

int FindSkillSlotById(const ActiveSkillsComponent &active, uint32_t skill_id) {
  for (int i = 0; i < static_cast<int>(active.slots.size()); ++i) {
    if (active.slots[i].id == skill_id) {
      return i;
    }
  }
  return -1;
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

} // namespace SkillSystemDetail

namespace {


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

namespace {
// 技能 3 灵剑决的施法/维持标识
// 1114 数据缺失时兜底的每秒法力消耗（数据源 status 3058 params.mana_per_second）

// 1114 持续形态的每秒法力维持由 DoCast 烘焙进 BladeFormationComponent，热路径不再
// 每帧查状态参数表（避免字符串查表与堆分配）；组件字段尚未提供时按状态默认值兜底。

// 1114 万剑归宗：关闭灵剑决持续形态（主动关闭与法力耗尽共用），
// 同时回收该主人名下的灵剑召唤物并移除形态组件。

// 1120 旋风：斩击周期下限（防止攻速异常时同帧连续结算）。

// 1120 旋风：剑类武器判定（含双手剑）。
} // namespace

// 1120 旋风：状态 3061 激活期间维护 WhirlwindAuraComponent，
// 仅"持剑 + 移动"时累积攻速周期，到点后对半径内敌人施加一次斩击。


void SkillSystem::AddPreCastHook(SkillHook hook) {
  s_pre_cast_hooks.push_back(hook);
}

void SkillSystem::ClearHooks() {
  s_pre_cast_hooks.clear();
}

float SkillSystem::GetTriggerEffectivenessForCast(uint64_t cast_id) {
  return SkillSystem::QueryTriggerEffectiveness(cast_id);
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


} // namespace NoMoreDay
