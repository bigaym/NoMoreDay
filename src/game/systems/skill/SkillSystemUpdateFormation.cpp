#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/PhantomTranceComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/SkillManaSpend.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

namespace SkillSystemDetail {

void UpdateFormationStatusSystems(entt::registry &registry,
                                  systems::SpatialHashGrid &grid, float dt) {
  // 持久化长冷却独立于装备生命周期逐帧递减。
  PersistentCooldownService::Update(registry, dt);
  SkillSystem::UpdateCooldowns(registry, dt);
  SkillSystem::UpdateStates(registry, dt);
  SkillSystem::UpdateSwordIntent(registry, dt);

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
  SkillSystem::UpdateWhirlwindAuras(registry, grid, dt);
}

} // namespace SkillSystemDetail
} // namespace NoMoreDay
