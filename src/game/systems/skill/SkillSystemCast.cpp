#include "game/systems/skill/SkillSystem.hpp"
#include <algorithm>
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/SkillPointAccess.hpp"
#include "game/foundation/components/skill/SwordArrayComponents.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/SkillCastConstraintService.hpp"
#include "game/systems/skill/ShadowDuplicationHook.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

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
      !IsSignatureSkillUnlockedForCast(registry, entity, slot.id)) {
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
  // 1116 数据缺失时兜底的法力消耗百分比（数据源 status 3060 params.mana_cost_pct）。
  const auto *castStatuses = registry.try_get<SkillStatusComponent>(entity);
  // 1113 川流不息：流云刺冷却归零，改为每次施放消耗 1 层剑意。
  const bool flowingRiver =
      slot.id == 1u &&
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
  const auto cost = ResolveCastResourceCost(
      registry, entity, *data, slot, specialized, effective, slot.id,
      effective_tags, isSwordArrayRelocate, flowingRiver, shadowDashCast,
      stats);
  if (!cost.allowed) {
    return false;
  }
  PreCastShadowDuplicationResult shadowHook;
  shadowHook.duplicate = cost.shadow_duplicate;
  shadowHook.extra_cost = cost.shadow_extra_cost;
  const float final_mana_cost = cost.final_mana_cost;

  const float raw_cooldown =
      effective.valid ? effective.effective_cooldown : data->cooldown;
  return SkillSystem::FinalizeTryCast(
      registry, entity, slot_index, slot, data, specialized,
      skill_contract != nullptr, effective_tags, raw_cooldown, final_mana_cost,
      shadowHook, isSwordArrayRelocate, flowingRiver, shadowDashCast,
      maxCharges, stats, target_pos, s_allocated_transmuters);
}




} // namespace NoMoreDay
