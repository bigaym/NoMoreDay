#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/SkillPointAccess.hpp"
#include "game/foundation/components/skill/SkillTreeDefs.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/SkillSpecializationBaker.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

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
