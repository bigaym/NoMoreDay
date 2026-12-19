#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;
using SkillSystemDetail::FindSpecializedSkill;
using SkillSystemDetail::FindSkillSlotById;
using SkillSystemDetail::LogGuardBlocked;
using SkillSystemDetail::PopulateActiveNodesFromSpecialized;
using SkillSystemDetail::ResolveEntityWorldPosition;

namespace {
constexpr const char *kDiagTriggerCooldown = "SKILL_GUARD_TRIGGER_CD";
constexpr const char *kDiagTriggerDepth = "SKILL_GUARD_TRIGGER_DEPTH";
constexpr const char *kDiagScopePolicy = "SKILL_GUARD_SCOPE_POLICY";
constexpr const char *kDiagTriggerSkillUnavailable =
    "SKILL_GUARD_TRIGGER_SKILL_UNAVAILABLE";
constexpr const char *kDiagTriggerManaBlocked = "SKILL_GUARD_TRIGGER_MANA";
} // namespace

void SkillSystem::RegisterSkillHitHookInternal(uint32_t &handler_id) {
  handler_id = CombatEventDispatcher::Register(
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

          SkillBehaviorRegistry::DispatchLinkedHit(registry, evt);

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
            AilmentApplyRequest enchantAilment{};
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
                (void)ResolveAilmentApply(registry, evt.target,
                                                     enchantAilment);
              }
            }
          }
        }

        SkillSystem::HandleContractTriggerOnHit(registry, evt, caster);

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

}
} // namespace NoMoreDay
