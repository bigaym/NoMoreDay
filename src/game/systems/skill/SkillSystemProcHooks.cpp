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
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/BladeWardComponent.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/components/skill/SkillTreeDefs.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace NoMoreDay {
namespace SkillSystemDetail {
using namespace NoMoreDay;
using SkillSystemDetail::FindSpecializedSkill;
using SkillSystemDetail::FindSkillSlotById;
using SkillSystemDetail::LogGuardBlocked;
using SkillSystemDetail::PopulateActiveNodesFromSpecialized;
using SkillSystemDetail::ResolveEntityWorldPosition;

namespace {
constexpr const char *kOverloadIcdBuffId = "phantom_trance_overload_icd";
} // namespace

void RegisterSkillProcHooks(uint32_t &take_damage_id,
                            std::vector<std::pair<CombatEventType, uint32_t>> &proc_handler_ids) {
  // 3. Unified Proc Engine (Defensive / OnTakeDamage)
  take_damage_id = CombatEventDispatcher::Register(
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
          chain_request.skill_id = SkillBehaviorRegistry::kPhantomTranceSkillId;
          chain_request.base_pool = pool;
          // 二次命中标记：避免连锁伤害再次驱动近战附魔/过载/剑步回蓝。
          chain_request.additional_tags = Tag::Hit | Tag::SecondaryHit;
          (void)ResolveDamage(registry, chain_request, evt.source);
        }
        AilmentApplyRequest chain_shock{};
        chain_shock.ailment = AilmentType::Shock;
        chain_shock.source = evt.source;
        chain_shock.magnitude = 15.0f;
        chain_shock.duration = 4.0f;
        chain_shock.stacks = 1;
        chain_shock.trigger_depth = evt.trigger_depth;
        (void)ResolveAilmentApply(registry, evt.target, chain_shock);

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
    proc_handler_ids.emplace_back(evType, hid);
  }

}
} // namespace SkillSystemDetail
} // namespace NoMoreDay
