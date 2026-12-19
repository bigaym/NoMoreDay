#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/skill/PhantomTranceComponents.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/systems/modifier/EquipmentModifierAdapter.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/ShadowDuplicationHook.hpp"
#include "game/systems/skill/SkillManaSpend.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

namespace SkillSystemDetail {
CastResourceCostResult ResolveCastResourceCost(
    entt::registry &registry, entt::entity entity, const SkillData &data,
    const SkillSlot &slot, const SpecializedSkill *specialized,
    const EffectiveSkillProfile &effective, uint32_t slot_id,
    Tag effective_tags, bool isSwordArrayRelocate, bool flowingRiver,
    bool shadowDashCast, CombatStats *stats) {
  constexpr uint32_t kFlowingIntentCost = 1;
  constexpr float kShadowDashManaPctDefault = 20.0f;
  CastResourceCostResult result;
  const auto *castStatuses = registry.try_get<SkillStatusComponent>(entity);
  float rcr = stats ? GetStatWithTagsForCast(registry, entity,
                                                       StatType::ResourceCostReduction,
                                                       effective_tags, slot_id) /
                          100.0f
                    : 0.0f;
  float raw_mana_cost = 0.0f;
  if (effective.valid) {
    raw_mana_cost = effective.effective_mana_cost;
  } else {
    // 未烘焙（技能尚未重烘焙入档）时在此补上装备降耗，与触发路径和已结算的
    // 显示值保持同一口径；已烘焙档案内已折叠该乘算，此处不得重复应用。
    raw_mana_cost = data.mana_cost *
                    EquipmentModifierAdapter::GetEquippedManaCostMultiplier(
                        registry, entity, slot_id, data.tags);
  }
  // 834 御剑接踵: 接刃后获得的 FreeCast 使来源技能的下次施放免蓝，施放即消耗。
  // 移除按来源技能过滤 (N4-2)：仅清 skill8 自身与无归属通配的 FreeCast，
  // 不误清其它来源的同类别效果。
  if (auto *effects = registry.try_get<ActiveEffectsComponent>(entity)) {
    if (const auto *freeCast = effects->GetByKind(BuffKind::FreeCast);
        freeCast != nullptr &&
        (freeCast->source_skill_id == 0 || freeCast->source_skill_id == slot_id)) {
      raw_mana_cost = 0.0f;
      effects->RemoveByKind(BuffKind::FreeCast, 8u);
    }
  }
  if (isSwordArrayRelocate) {
    raw_mana_cost *= 0.5f; // 675: 消耗一半法力
  }
  float base_cost = raw_mana_cost * (1.0f - std::min(0.9f, rcr));

  // 955 绝影：形态期间，释放其他技能的法力消耗降低。
  if (slot_id != 9) {
    const auto *pt = registry.try_get<PhantomTranceComponent>(entity);
    if (pt != nullptr && pt->remaining > 0.0f && !pt->ending &&
        pt->params.focus_mana_reduce_pct > 0.0f) {
      base_cost *= std::max(0.0f, 1.0f - pt->params.focus_mana_reduce_pct);
    }
  }

  const auto shadowHook = CheckPreCastShadowDuplication(registry, entity, &data, base_cost, stats);
  float final_mana_cost = std::max(0.0f, base_cost + shadowHook.extra_cost);

  // 1116 幽影闪：以 20% 最大法力替代原法力消耗；法力不足时拒绝施放。
  if (shadowDashCast && stats != nullptr) {
    const float manaPct =
        GetActiveStatusParamForCast(*castStatuses, StatusFlags::ShadowDash,
                                     "mana_cost_pct", kShadowDashManaPctDefault) /
        100.0f;
    base_cost = stats->max_mana * std::max(0.0f, manaPct);
    final_mana_cost = std::max(0.0f, base_cost + shadowHook.extra_cost);
    if (stats->mana < base_cost) {
      LOG_INFO("ShadowDash: reject cast {} (mana {:.1f} < {:.1f})", slot_id,
               stats->mana, base_cost);
      return result;
    }
  }

  // 1113 川流不息：无剑意或法力不足时拒绝施放；剑意先于法力扣除结算，
  // 避免出现扣蓝但未施放（或未扣剑意）的资源错配。
  if (flowingRiver) {
    if (stats != nullptr && stats->mana < final_mana_cost) {
      LOG_INFO("FlowingRiver: reject cast {} (mana insufficient)", slot_id);
      return result;
    }
    if (!SkillSystem::ConsumeSwordIntent(registry, entity,
                                         static_cast<int>(kFlowingIntentCost),
                                         1u)) {
      LOG_INFO("FlowingRiver: reject cast {} (no sword intent)", slot_id);
      return result;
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
        LOG_INFO("BloodMagic: reject cast {} (hp {} <= life cost {})", slot_id,
                 health != nullptr ? health->current : 0.0f, life_cost);
        return result;
      }
      if (life_cost > 0.0f) {
        health->current -= life_cost;
        (void)registry.get_or_emplace<StatsDirty>(entity);
      }
    } else if (demonBladeLifeSpend) {
      if (!systems::BladeResourceService::TrySpendLifeForDemonBladeCast(
              registry, entity, total_cost, slot_id)) {
        return result;
      }
    } else {
      if (stats->mana < total_cost)
        return result;
      (void)systems::SpendManaAndEmit(registry, entity, stats->mana, total_cost,
                                     slot_id, 0);
    }
  }

  result.allowed = true;
  result.final_mana_cost = final_mana_cost;
  result.shadow_duplicate = shadowHook.duplicate;
  result.shadow_extra_cost = shadowHook.extra_cost;
  return result;
}

} // namespace SkillSystemDetail
} // namespace NoMoreDay
