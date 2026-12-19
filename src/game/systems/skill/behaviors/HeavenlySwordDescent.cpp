#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/skill/HeavenlySwordDescent.hpp"

#include "game/systems/skill/SkillBehaviorRegistry.hpp"

#include "core/logging/Logger.hpp"
#include "core/math/ThreadSafeRandom.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/components/skill/PersistentFieldComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/PersistentFieldSystem.hpp"
#include "game/systems/skill/SkillProfileResolve.hpp"

#include <algorithm>

namespace NoMoreDay::skills {

namespace {

constexpr float kCenterRadiusRatio = 0.3f;
constexpr float kSkyPiercingCenterRadiusRatio = 0.45f;
constexpr float kScarDelaySeconds = 0.25f;

SkillBehaviorRegistry::CastFunc s_originalBladeFormationCast = nullptr;
SkillBehaviorRegistry::CastFunc s_originalInfiniteBladesCast = nullptr;

bool IsEliteOrBoss(const entt::registry &registry, entt::entity target);
bool RefreshMatchingAffliction(entt::registry &registry, entt::entity target,
                               BladeAttunement attunement);
void ApplySingleHit(entt::registry &registry, entt::entity attacker,
                    entt::entity target, entt::entity source_entity,
                    BladeAttunement attunement, float damage);

Color ResolveAttunementColor(const BladeAttunement attunement) {
  switch (attunement) {
  case BladeAttunement::Lightning:
    return Color{210, 185, 255, 255};
  case BladeAttunement::Frost:
    return Color{140, 215, 255, 255};
  case BladeAttunement::Fire:
    return Color{255, 120, 70, 255};
  case BladeAttunement::None:
  default:
    return Color{170, 210, 255, 255};
  }
}

Tag ResolveAttunementTag(const BladeAttunement attunement) {
  switch (attunement) {
  case BladeAttunement::Lightning:
    return Tag::Lightning;
  case BladeAttunement::Frost:
    return Tag::Cold;
  case BladeAttunement::Fire:
    return Tag::Fire;
  case BladeAttunement::None:
  default:
    return Tag::None;
  }
}

StatType ResolveAttunementResistStat(const BladeAttunement attunement) {
  switch (attunement) {
  case BladeAttunement::Lightning:
    return StatType::ResistLightning;
  case BladeAttunement::Frost:
    return StatType::ResistCold;
  case BladeAttunement::Fire:
    return StatType::ResistFire;
  case BladeAttunement::None:
  default:
    return StatType::ResistAll;
  }
}

DamagePool BuildHeavenlyDamagePool(const BladeAttunement attunement,
                                   const float total_damage) {
  DamagePool pool;
  const Tag element = ResolveAttunementTag(attunement);
  if (element == Tag::None) {
    pool.Add(Tag::Physical, total_damage);
    return pool;
  }

  pool.Add(Tag::Physical, total_damage * 0.5f);
  pool.Add(element, total_damage * 0.5f);
  return pool;
}

Tag BuildDamageTags(const BladeAttunement attunement) {
  Tag tags = Tag::Spell | Tag::Area | Tag::SwordSkill | Tag::Hit;
  const Tag element = ResolveAttunementTag(attunement);
  if (element != Tag::None) {
    tags = tags | element;
  }
  return tags;
}

std::vector<entt::entity> CollectTargetsInRadius(entt::registry &registry,
                                                 const Vector2 center,
                                                 const float radius) {
  std::vector<entt::entity> targets;
  const float radius_sq = radius * radius;
  auto view = registry.view<EnemyTag, Position>();
  for (const entt::entity entity : view) {
    if (registry.any_of<KilledTag>(entity)) {
      continue;
    }
    const auto &pos = view.get<Position>(entity);
    const float dx = pos.x - center.x;
    const float dy = pos.y - center.y;
    if ((dx * dx + dy * dy) <= radius_sq) {
      targets.push_back(entity);
    }
  }
  return targets;
}

void ApplyResistShred(entt::registry &registry, const entt::entity target,
                      const HeavenlySwordFieldComponent &field) {
  auto &effects = registry.get_or_emplace<ActiveEffectsComponent>(target);
  BuffEffect debuff;
  debuff.id =
      std::string(BuffIdToString(BuffId::HeavenlySwordFieldResist));
  debuff.name = "Heavenly Sword Resist Shred";
  debuff.type = BuffType::DefenseDown;
  debuff.duration = GetMech(kHeavenlySwordSkillId, 0u, "resist_shred_duration", 1.25f);
  debuff.remaining = debuff.duration;
  debuff.is_debuff = true;

  StatModifier modifier;
  modifier.type = ResolveAttunementResistStat(field.attunement);
  modifier.mode = ModifierMode::Flat;
  modifier.value = -(field.resist_reduction + field.extra_resist_reduction);
  modifier.required_tags = Tag::None;
  modifier.source = ModifierSource::Skill;
  debuff.modifiers.push_back(modifier);
  if (field.frozen_dominion) {
    StatModifier slow;
    slow.type = StatType::MoveSpeed;
    slow.mode = ModifierMode::PercentAdd;
    slow.value = -GetMech(kHeavenlySwordSkillId,
                          HeavenlySwordNodes::FrozenDominion, "slow_percent", 12.0f);
    slow.required_tags = Tag::None;
    slow.source = ModifierSource::Skill;
    debuff.modifiers.push_back(slow);
  }

  effects.AddOrRefresh(debuff);
}

void ApplyFieldDamage(entt::registry &registry, const entt::entity field_entity,
                      HeavenlySwordFieldComponent &field,
                      const std::vector<entt::entity> &targets,
                      const float base_damage) {
  if (targets.empty()) {
    return;
  }

  for (const entt::entity target : targets) {
    float damage_mult = field.field_damage_mult;
    if (field.elite_first_second_timer > 0.0f && IsEliteOrBoss(registry, target)) {
      damage_mult *= 1.0f + field.elite_field_bonus_mult;
    }
    if (field.afflicted_pressure_bonus_mult > 0.0f &&
        RefreshMatchingAffliction(registry, target, field.attunement)) {
      damage_mult *= 1.0f + field.afflicted_pressure_bonus_mult;
    }

    ApplySingleHit(registry, field.header.owner, target, field_entity, field.attunement,
                   base_damage * damage_mult);
    ApplyResistShred(registry, target, field);

    // Node closure: element-specific secondary effects
    if (field.solar_incineration) {
      // 炽阳焚城 (1123): apply or strengthen ignite
      AilmentApplyRequest req;
      req.ailment = AilmentType::Ignite;
      req.source = field.header.owner;
      req.magnitude = base_damage * GetMech(kHeavenlySwordSkillId,
                                           HeavenlySwordNodes::SolarIncineration,
                                           "ignite_magnitude_ratio", 0.25f);
      (void)ResolveAilmentApply(registry, target, req);
    }

    if (field.frozen_dominion) {
      // 霜星封界 (1122): chance to freeze (stagnation)
      if (utils::ThreadSafeRandom::GetFloat01() <
          GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::FrozenDominion,
                  "freeze_chance", 0.15f)) {
        AilmentApplyRequest req;
        req.ailment = AilmentType::Freeze;
        req.source = field.header.owner;
        req.duration = GetMech(kHeavenlySwordSkillId,
                               HeavenlySwordNodes::FrozenDominion,
                               "freeze_duration", 1.0f);
        (void)ResolveAilmentApply(registry, target, req);
      }
    }

    if (field.lightning_tribunal) {
      // 雷池天罚 (1121): apply shock
      AilmentApplyRequest req;
      req.ailment = AilmentType::Shock;
      req.source = field.header.owner;
      (void)ResolveAilmentApply(registry, target, req);
    }
  }
}

bool IsLinkableSkill(const uint32_t skill_id) {
  return skill_id == 2 || skill_id == 3 || skill_id == 5 || skill_id == 6 ||
         skill_id == 7;
}

bool IsInsideField(const Position &target_pos, const Position &field_pos,
                   const float radius) {
  const float dx = target_pos.x - field_pos.x;
  const float dy = target_pos.y - field_pos.y;
  return (dx * dx + dy * dy) <= (radius * radius);
}

bool IsEliteOrBoss(const entt::registry &registry, const entt::entity target) {
  const auto *rarity = registry.try_get<EnemyRarityComponent>(target);
  if (rarity == nullptr) {
    return false;
  }
  return rarity->rarity == EnemyRarityComponent::ELITE ||
         rarity->rarity == EnemyRarityComponent::BOSS ||
         rarity->rarity == EnemyRarityComponent::NEMESIS;
}

float ComputeCenterRadius(const float impact_radius, const bool has_sky_piercing) {
  return impact_radius *
         (has_sky_piercing ? kSkyPiercingCenterRadiusRatio : kCenterRadiusRatio);
}

bool IsInsideImpactCenter(const Position &target_pos, const Vector2 center,
                         const float center_radius) {
  const float dx = target_pos.x - center.x;
  const float dy = target_pos.y - center.y;
  return (dx * dx + dy * dy) <= (center_radius * center_radius);
}

void ApplySingleHit(entt::registry &registry, const entt::entity attacker,
                    const entt::entity target, const entt::entity source_entity,
                    const BladeAttunement attunement, const float damage) {
  DamageRequest request;
  request.attacker = attacker;
  request.defender = target;
  request.skill_id = HeavenlySwordDescent::kSkillId;
  request.base_pool = BuildHeavenlyDamagePool(attunement, damage);
  request.additional_tags = BuildDamageTags(attunement);
  request.source_entity = source_entity;
  (void)ResolveDamage(registry, request, attacker);
}

void ApplyMeteorCoreSlow(entt::registry &registry, const entt::entity target,
                         const int points) {
  if (points <= 0) {
    return;
  }

  auto &effects = registry.get_or_emplace<ActiveEffectsComponent>(target);
  BuffEffect debuff;
  debuff.id =
      std::string(BuffIdToString(BuffId::HeavenlySwordMeteorCore));
  debuff.name = "Heavenly Sword Meteor Core";
  debuff.type = BuffType::SpeedDown;
  debuff.kind = BuffKind::Slow;
  debuff.duration = GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::MeteorCore,
                            "slow_duration", 2.0f);
  debuff.remaining = debuff.duration;
  debuff.is_debuff = true;

  StatModifier modifier;
  modifier.type = StatType::MoveSpeed;
  modifier.mode = ModifierMode::PercentAdd;
  modifier.value = -GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::MeteorCore,
                            "slow_percent_per_point", 10.0f) *
                   static_cast<float>(points);
  modifier.required_tags = Tag::None;
  modifier.source = ModifierSource::Skill;
  debuff.modifiers.push_back(modifier);
  effects.AddOrRefresh(debuff);
}

BuffType ResolveAttunementAilmentType(const BladeAttunement attunement) {
  switch (attunement) {
  case BladeAttunement::Fire:
    return BuffType::Burn;
  case BladeAttunement::Frost:
    return BuffType::Freeze;
  case BladeAttunement::Lightning:
    return BuffType::Shock;
  case BladeAttunement::None:
  default:
    return BuffType::None;
  }
}

bool RefreshMatchingAffliction(entt::registry &registry, const entt::entity target,
                               const BladeAttunement attunement) {
  auto *effects = registry.try_get<ActiveEffectsComponent>(target);
  if (effects == nullptr) {
    return false;
  }

  const BuffType ailment_type = ResolveAttunementAilmentType(attunement);
  if (ailment_type == BuffType::None) {
    return false;
  }

  bool refreshed = false;
  for (auto &effect : effects->effects) {
    if (effect.type != ailment_type || effect.duration <= 0.0f) {
      continue;
    }
    effect.remaining = effect.duration;
    refreshed = true;
  }
  return refreshed;
}

bool ConsumeReturnToSheathBonus(entt::registry &registry, const entt::entity owner,
                                 float &bonus_mult) {
  auto view = registry.view<HeavenlySwordFieldComponent>();
  for (const entt::entity field_entity : view) {
    auto &field = view.get<HeavenlySwordFieldComponent>(field_entity);
    if (field.header.owner != owner || field.return_to_sheath_timer <= 0.0f ||
        field.return_to_sheath_bonus_mult <= 0.0f ||
        !field.return_to_sheath_ready) {
      continue;
    }
    bonus_mult = field.return_to_sheath_bonus_mult;
    field.return_to_sheath_timer = 0.0f;
    field.return_to_sheath_ready = false;
    return true;
  }
  return false;
}

float GetHeavenlySwordSpinningBonus(const entt::registry &registry,
                                    const entt::entity owner,
                                    const entt::entity exclude = entt::null) {
  float bonus = 0.0f;
  const auto view = registry.view<HeavenlySwordFieldComponent>();
  for (const entt::entity field_entity : view) {
    if (field_entity == exclude) {
      continue;
    }
    const auto &field = view.get<HeavenlySwordFieldComponent>(field_entity);
    if (field.header.owner != owner || field.spinning_heavens_bonus <= 0.0f) {
      continue;
    }
    bonus = std::max(bonus, field.spinning_heavens_bonus);
  }
  return bonus;
}

struct SpinningCadenceBaselines {
  float formation_attack_interval = 1.0f;
  float channel_tick_interval = 0.5f;
};

SpinningCadenceBaselines ResolveSpinningCadenceBaselines(
    const entt::registry &registry, const entt::entity owner,
    const entt::entity exclude = entt::null,
    const float fallback_formation_interval = 1.0f,
    const float fallback_channel_tick_interval = 0.5f) {
  SpinningCadenceBaselines baselines{fallback_formation_interval,
                                     fallback_channel_tick_interval};

  const auto view = registry.view<HeavenlySwordFieldComponent>();
  for (const entt::entity field_entity : view) {
    if (field_entity == exclude) {
      continue;
    }
    const auto &field = view.get<HeavenlySwordFieldComponent>(field_entity);
    if (field.header.owner != owner) {
      continue;
    }
    if (field.original_formation_attack_interval > 0.0f) {
      baselines.formation_attack_interval = field.original_formation_attack_interval;
    }
    if (field.original_channel_tick_interval > 0.0f) {
      baselines.channel_tick_interval = field.original_channel_tick_interval;
    }
    break;
  }

  return baselines;
}

void ApplyHeavenlySwordSpinningBonus(entt::registry &registry,
                                     const entt::entity owner,
                                     const float bonus,
                                     const float base_formation_attack_interval,
                                     const float base_channel_tick_interval) {
  const float interval_mult = 1.0f + std::max(0.0f, bonus);
  if (auto *formation = registry.try_get<BladeFormationComponent>(owner)) {
    formation->attack_interval = base_formation_attack_interval / interval_mult;

    auto sword_view = registry.view<SpiritSwordTag, SummonComponent, SpiritSwordAI>();
    for (const entt::entity sword : sword_view) {
      const auto &summon = sword_view.get<SummonComponent>(sword);
      if (summon.owner != owner || summon.skill_id != 3u) {
        continue;
      }
      auto &ai = sword_view.get<SpiritSwordAI>(sword);
      ai.attack_interval = formation->attack_interval;
    }
  }

  // A1-3 迁移修复：此前写已拆除的旧引导组件字段 tick_interval（静默 no-op），
  // 现改写真源 BeamChannelComponent::tick_interval；技能5 引导中的剑刃风暴频率由此生效。
  // 注意：若同时点出 501 剑意共鸣，交付系统会按 Baker 的 sub_interval 每 tick 重算该值。
  if (auto *beam = registry.try_get<BeamChannelComponent>(owner);
      beam != nullptr && beam->skill_id == 5u) {
    beam->tick_interval = base_channel_tick_interval / interval_mult;
    beam->tick_timer = std::min(beam->tick_timer, beam->tick_interval);
  }
}

void CastBladeFormationWithHeavenlyFollowUp(entt::registry &registry,
                                            entt::entity owner,
                                            SkillExecution &exec) {
  if (s_originalBladeFormationCast != nullptr) {
    s_originalBladeFormationCast(registry, owner, exec);
  }

  float bonus_mult = 0.0f;
  if (!ConsumeReturnToSheathBonus(registry, owner, bonus_mult)) {
    return;
  }

  auto sword_view = registry.view<SpiritSwordTag, SummonComponent, SummonCombatProfile>();
  for (const entt::entity sword : sword_view) {
    const auto &summon = sword_view.get<SummonComponent>(sword);
    if (summon.owner != owner || summon.skill_id != 3u) {
      continue;
    }
    auto &combat = sword_view.get<SummonCombatProfile>(sword);
    combat.damage_scale *= 1.0f + bonus_mult;
  }

  if (auto *formation = registry.try_get<BladeFormationComponent>(owner)) {
    formation->is_empowered = true;
  }
}

void CastInfiniteBladesWithHeavenlyFollowUp(entt::registry &registry,
                                            entt::entity owner,
                                            SkillExecution &exec) {
  if (s_originalInfiniteBladesCast != nullptr) {
    s_originalInfiniteBladesCast(registry, owner, exec);
  }

  float bonus_mult = 0.0f;
  if (!ConsumeReturnToSheathBonus(registry, owner, bonus_mult)) {
    return;
  }

  if (auto *beam = registry.try_get<BeamChannelComponent>(owner); beam && beam->skill_id == 5u) {
    beam->bonus_damage_mult *= 1.0f + bonus_mult;
    beam->is_empowered = true;
  }
}

} // namespace

void HeavenlySwordDescent::DoCast(entt::registry &registry, entt::entity owner,
                                  SkillExecution &exec) {
  const HeavenlySwordCastSpec spec =
      ResolveHeavenlySwordCastSpec(registry, owner);

  // 交付档案单源解析：命中缓存时直接消费，未命中且无同 ID 专精槽时为 nullptr，
  // 各消费点按技能级 params 回退（R-01）。
  BakedSkillProfile localProfile;
  const auto *profile = ResolveBakedProfile(registry, owner, kSkillId, localProfile);

  // 机制系数在消费点按需读取（设计 §2.3）：default 与迁移前 MechBinding 表字面量一致。
  const float sword_core_calibration_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::SwordCoreCalibration,
              "impact_stability_per_point", 0.10f);
  const float worldsplit_core_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::WorldsplitCore,
              "center_damage_per_point", 0.10f);
  const float kingslayer_elite_impact_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::KingslayerIntent,
              "elite_impact_damage_per_point", 0.08f);
  const float kingslayer_elite_field_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::KingslayerIntent,
              "elite_field_damage_per_point", 0.04f);
  const float sky_edge_infusion_per_point_per_tier =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::SkyEdgeInfusion,
              "impact_damage_per_point_per_tier", 0.04f);
  const float cycle_of_all_forms_damage_mult =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::CycleOfAllForms,
              "impact_damage_mult", 0.8f);
  const float sky_piercing_damage_mult =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::SkyPiercingFall,
              "impact_damage_bonus", 0.35f);
  const float edge_offering_per_point_per_tier =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::EdgeOffering,
              "field_damage_per_point_per_tier", 0.04f);
  const float residual_pressure_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::ResidualPressure,
              "tick_interval_reduction_per_point", 0.05f);
  const float field_resonance_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::FieldResonance,
              "tick_interval_reduction_per_point", 0.08f);
  const float sky_rend_scar_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::SkyRendAftershock,
              "scar_damage_per_point", 0.18f);
  const float spinning_heavens_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::SpinningHeavens,
              "cadence_bonus_per_point", 0.15f);
  const float return_to_sheath_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::ReturnToTheSheath,
              "empower_bonus_per_point", 0.08f);
  const float tide_spread_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::TideSpread,
              "afflicted_damage_per_point", 0.10f);
  const float elemental_razing_per_point =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::ElementalRazing,
              "resist_shred_per_point", 2.0f);
  const float elemental_razing_cap =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::ElementalRazing,
              "resist_shred_cap", 12.0f);
  const float sword_rain_echo_per_tier =
      GetMech(kHeavenlySwordSkillId, HeavenlySwordNodes::SwordRainEcho,
              "echo_damage_per_tier", 0.10f);

  const int extra_spend_cap = std::min(2, spec.overflowingTiersPoints);
  const int spend_cap = 5 + extra_spend_cap;
  const int spent_tiers = systems::BladeResourceService::ConsumeUpTo(
      registry, owner, spend_cap, kSkillId);

  const BladeAttunement attunement =
      systems::BladeResourceService::GetHeavenlyAttunement(registry, owner);
  const auto *skill = SkillRegistry::Get().GetSkill(kSkillId);
  const float base_impact_radius =
      skill ? skill->GetParam("impact_radius", kImpactRadiusFallback)
            : kImpactRadiusFallback;
  const float base_field_radius =
      skill ? skill->GetParam("field_radius", kFieldRadiusFallback)
            : kFieldRadiusFallback;
  const float tier_damage_bonus =
      skill ? skill->GetParam("tier_damage_bonus", kTierDamageBonusFallback)
            : kTierDamageBonusFallback;
  const float tier_radius_bonus =
      skill ? skill->GetParam("tier_radius_bonus", kTierRadiusBonusFallback)
            : kTierRadiusBonusFallback;
  const float base_damage_fallback =
      GetMech(kSkillId, 0u, "base_damage_fallback", 120.0f);

  float impact_damage_mult = 1.0f + static_cast<float>(spent_tiers) *
                                         tier_damage_bonus;
  impact_damage_mult += sky_edge_infusion_per_point_per_tier *
                        static_cast<float>(spec.skyEdgeInfusionPoints) *
                        static_cast<float>(spent_tiers);
  if (spec.cycleOfAllForms) {
    impact_damage_mult *= cycle_of_all_forms_damage_mult;
  }

  const float impact_stability_mult =
      1.0f + sword_core_calibration_per_point *
                 static_cast<float>(spec.swordCoreCalibrationPoints);
  const float center_bonus_mult =
      worldsplit_core_per_point * static_cast<float>(spec.worldsplitCorePoints);
  const float elite_impact_bonus_mult =
      kingslayer_elite_impact_per_point *
      static_cast<float>(spec.kingslayerIntentPoints);
  const float elite_field_bonus_mult =
      kingslayer_elite_field_per_point *
      static_cast<float>(spec.kingslayerIntentPoints);
  const int meteor_core_points = spec.meteorCorePoints;
  const int scar_points = spec.skyRendAftershockPoints;
  const float spinning_heavens_bonus =
      spinning_heavens_per_point * static_cast<float>(spec.spinningHeavensPoints);
  const float return_to_sheath_bonus_mult =
      return_to_sheath_per_point *
      static_cast<float>(spec.returnToTheSheathPoints);
  const float afflicted_pressure_bonus_mult =
      tide_spread_per_point * static_cast<float>(spec.tideSpreadPoints);

  // 领域半径单源消费：profile->area_radius 已含 1101(+8%/点) 与 1107(-30%) 的 UMR
  // 合成结果，同时折叠装备 area_radius_mult（SkillSpecializationBaker.cpp:299-301），
  // 以相对基准的缩放比施加到「基准 + 消耗阶数加成」上。
  // ResolveBakedProfile 已保证只返回 is_baked 档案，哨兵档案不会越过该边界；
  // base_field_radius 除零守卫保留。
  float field_radius =
      base_field_radius + static_cast<float>(spent_tiers) * tier_radius_bonus;
  const float areaMult =
      (profile && base_field_radius > 0.0f)
          ? profile->area_radius / base_field_radius
          : 1.0f;
  field_radius *= areaMult;
  if (spec.skyPiercingFall) {
    // 1107 的初击增伤仍由机制层承载；半径惩罚已迁入 UMR 2011070 的 AREA_MULT。
    impact_damage_mult *= 1.0f + sky_piercing_damage_mult;
  }

  const float impact_radius = (base_impact_radius + field_radius * 0.25f) *
                              impact_stability_mult;
  const float center_radius =
      ComputeCenterRadius(impact_radius, spec.skyPiercingFall);
  const std::vector<entt::entity> targets =
      CollectTargetsInRadius(registry, exec.target_pos, impact_radius);
  if (!targets.empty()) {
    const float impact_base_damage =
        (skill ? skill->base_damage : base_damage_fallback) * impact_damage_mult;
    for (const entt::entity target : targets) {
      const auto *target_pos = registry.try_get<Position>(target);
      const bool is_center_hit =
          target_pos != nullptr &&
          IsInsideImpactCenter(*target_pos, exec.target_pos, center_radius);

      float total_mult = 1.0f;
      if (is_center_hit) {
        total_mult += center_bonus_mult;
        ApplyMeteorCoreSlow(registry, target, meteor_core_points);
      }
      if (IsEliteOrBoss(registry, target)) {
        total_mult += elite_impact_bonus_mult;
      }

      ApplySingleHit(registry, owner, target, owner, attunement,
                     impact_base_damage * total_mult);
    }
  }

  const entt::entity field_entity = registry.create();
  registry.emplace<LocalLevelTag>(field_entity);
  registry.emplace<Position>(field_entity, exec.target_pos.x, exec.target_pos.y);
  registry.emplace<ColorComponent>(field_entity, ResolveAttunementColor(attunement));
  registry.emplace<SkillComponent>(field_entity, kSkillId, owner);

  auto &field = registry.emplace<HeavenlySwordFieldComponent>(field_entity);
  registry.emplace<PersistentFieldTag>(field_entity); // 持久场原型标记：交付系统据此跳过自管理脉冲
  field.header.owner = owner;
  // 领域时长单源消费：1119 的 DURATION_FLAT 已由 Bake 合成（基准 5.0s）；
  // ResolveBakedProfile 已保证只返回 is_baked 档案，skill 为空时回退技能级/常量基准。
  field.header.duration =
      profile ? profile->delivery.duration
              : (skill ? skill->GetParam("field_duration", kFieldDurationFallback)
                       : kFieldDurationFallback);
  field.header.radius = field_radius;
  field.spent_tiers = spent_tiers;
  field.attunement = attunement;
  field.impact_damage_mult = impact_damage_mult;
  field.field_damage_mult =
      1.0f + GetMech(kSkillId, 0u, "field_damage_per_tier", 0.08f) *
                 static_cast<float>(spent_tiers) +
      edge_offering_per_point_per_tier *
          static_cast<float>(spec.edgeOfferingPoints) *
          static_cast<float>(spent_tiers);
  field.header.tick_interval *=
      1.0f - residual_pressure_per_point *
                 static_cast<float>(spec.residualPressurePoints);
  field.header.tick_interval *=
      1.0f -
      field_resonance_per_point * static_cast<float>(spec.fieldResonancePoints);
  field.header.tick_interval = std::clamp(field.header.tick_interval, 0.18f, 0.75f);
  field.resist_reduction = GetMech(kSkillId, 0u, "base_resist_reduction", 6.0f);
  field.extra_resist_reduction =
      std::min(elemental_razing_cap,
               elemental_razing_per_point *
                   static_cast<float>(spec.elementalRazingPoints));
  field.elite_first_second_timer = elite_field_bonus_mult > 0.0f ? 1.0f : 0.0f;
  field.elite_impact_bonus_mult = elite_impact_bonus_mult;
  field.elite_field_bonus_mult = elite_field_bonus_mult;
  field.pending_scar_strikes = scar_points;
  field.scar_delay_timer =
      scar_points > 0
          ? GetMech(kSkillId, HeavenlySwordNodes::SkyRendAftershock,
                    "scar_delay", kScarDelaySeconds)
          : 0.0f;
  field.scar_interval =
      scar_points > 0
          ? GetMech(kSkillId, HeavenlySwordNodes::SkyRendAftershock,
                    "scar_interval", 0.15f)
          : 0.0f;
  field.scar_damage_mult =
      sky_rend_scar_per_point * static_cast<float>(scar_points);
  field.spinning_heavens_bonus = spinning_heavens_bonus;
  const float current_formation_attack_interval =
      registry.all_of<BladeFormationComponent>(owner)
          ? registry.get<BladeFormationComponent>(owner).attack_interval
          : 1.0f;
  const float current_channel_tick_interval =
      registry.all_of<BeamChannelComponent>(owner) &&
              registry.get<BeamChannelComponent>(owner).skill_id == 5u
          ? registry.get<BeamChannelComponent>(owner).tick_interval
          : 0.5f;
  const auto baselines = ResolveSpinningCadenceBaselines(
      registry, owner, entt::null, current_formation_attack_interval,
      current_channel_tick_interval);
  field.original_formation_attack_interval = baselines.formation_attack_interval;
  field.original_channel_tick_interval = baselines.channel_tick_interval;
  field.return_to_sheath_bonus_mult = return_to_sheath_bonus_mult;
  field.return_to_sheath_ready = false;
  field.afflicted_pressure_bonus_mult = afflicted_pressure_bonus_mult;
  field.has_trigger_echo = spec.swordRainEcho;
  field.has_cycle = spec.cycleOfAllForms;
  field.has_domain_lock = spec.domainLock;
  field.header.has_linked_synergy = spec.arraySynchrony;
  field.has_polarization = spec.attunementPolarization;
  field.lightning_tribunal =
      field.has_polarization && attunement == BladeAttunement::Lightning &&
      spec.lightningTribunal;
  field.frozen_dominion =
      field.has_polarization && attunement == BladeAttunement::Frost &&
      spec.frozenDominion;
  field.solar_incineration =
      field.has_polarization && attunement == BladeAttunement::Fire &&
      spec.solarIncineration;

  if (field.lightning_tribunal) {
    field.header.tick_interval = std::min(
        0.75f, field.header.tick_interval *
                   GetMech(kSkillId, HeavenlySwordNodes::LightningTribunal,
                           "tick_interval_mult", 1.2f));
    field.field_damage_mult *=
        GetMech(kSkillId, HeavenlySwordNodes::LightningTribunal,
                "field_damage_mult", 1.3f);
    field.header.radius *=
        GetMech(kSkillId, HeavenlySwordNodes::LightningTribunal, "radius_mult",
                1.2f); // Low frequency but wider area
  }
  if (field.frozen_dominion) {
    field.field_damage_mult *=
        GetMech(kSkillId, HeavenlySwordNodes::FrozenDominion, "field_damage_mult",
                1.12f);
  }
  if (field.solar_incineration) {
    field.field_damage_mult *=
        GetMech(kSkillId, HeavenlySwordNodes::SolarIncineration,
                "field_damage_mult", 1.18f);
  }

  if (field.has_trigger_echo && spent_tiers > 0) {
    field.echo_strikes_triggered += spent_tiers;
    if (!targets.empty()) {
      for (const entt::entity target : targets) {
        ApplySingleHit(registry, owner, target, field_entity, attunement,
                       (skill ? skill->base_damage : base_damage_fallback) *
                           sword_rain_echo_per_tier *
                           static_cast<float>(spent_tiers));
      }
    }
  }

  auto &area_field = registry.emplace<AreaFieldComponent>(field_entity);
  area_field.owner = owner;
  area_field.cast_id = exec.cast_id;
  area_field.source_skill_id = kSkillId;
  area_field.remaining_duration = field.header.duration;
  area_field.pulse_interval = field.header.tick_interval;
  area_field.timer = 0.0f;
  area_field.radius = field.header.radius;
  area_field.shape_type = 0;
  PayloadDefinition pdef{};
  pdef.type = PayloadType::Damage;
  pdef.value_mult = field.field_damage_mult;
  pdef.damage_tags = Tag::Physical | Tag::Area;
  area_field.payloads[0] = pdef;
  area_field.payload_count = 1;

  LOG_INFO("Heavenly Sword Descent cast: spent={} radius={:.1f}", spent_tiers,
           field.header.radius);
}

void HeavenlySwordDescent::UpdateField(entt::registry &registry,
                                       entt::entity entity,
                                       HeavenlySwordFieldComponent &field,
                                       float dt,
                                       const systems::SpatialHashGrid &grid) {
  auto *pos = registry.try_get<Position>(entity);
  if (pos == nullptr || !registry.valid(field.header.owner)) {
    if (registry.valid(entity)) {
      registry.destroy(entity);
    }
    return;
  }

  field.header.duration -= dt;
  if (auto *af = registry.try_get<AreaFieldComponent>(entity)) {
    af->remaining_duration = field.header.duration;
  }
  field.header.tick_timer -= dt;
  field.linked_cut_cooldown = std::max(0.0f, field.linked_cut_cooldown - dt);
  field.cycle_refund_timer -= dt;
  field.elite_first_second_timer =
      std::max(0.0f, field.elite_first_second_timer - dt);
  field.scar_delay_timer -= dt;
  field.return_to_sheath_timer =
      std::max(0.0f, field.return_to_sheath_timer - dt);
  if (field.header.duration <= 0.0f) {
    if (registry.valid(field.header.owner)) {
      const auto baselines = ResolveSpinningCadenceBaselines(
          registry, field.header.owner, entity, field.original_formation_attack_interval,
          field.original_channel_tick_interval);
      ApplyHeavenlySwordSpinningBonus(
          registry, field.header.owner,
          GetHeavenlySwordSpinningBonus(registry, field.header.owner, entity),
          baselines.formation_attack_interval, baselines.channel_tick_interval);
    }
    registry.destroy(entity);
    return;
  }

  if (field.spinning_heavens_bonus > 0.0f && registry.valid(field.header.owner)) {
    const auto baselines = ResolveSpinningCadenceBaselines(
        registry, field.header.owner, entt::null, field.original_formation_attack_interval,
        field.original_channel_tick_interval);
    ApplyHeavenlySwordSpinningBonus(
        registry, field.header.owner,
        GetHeavenlySwordSpinningBonus(registry, field.header.owner),
        baselines.formation_attack_interval, baselines.channel_tick_interval);
  }

  std::vector<entt::entity> targets;
  grid.query(*pos, field.header.radius, [&](entt::entity target, const Position &) {
    if (target == field.header.owner || target == entity || registry.any_of<KilledTag>(target) ||
        !registry.any_of<EnemyTag>(target)) {
      return;
    }
    targets.push_back(target);
  });

  if (field.has_domain_lock) {
    for (const entt::entity target : targets) {
      auto *target_pos = registry.try_get<Position>(target);
      if (target_pos == nullptr) {
        continue;
      }
      target_pos->x = Lerp(target_pos->x, pos->x, dt * 0.6f);
      target_pos->y = Lerp(target_pos->y, pos->y, dt * 0.6f);
    }
  }

  if (field.has_cycle && field.cycle_refund_timer <= 0.0f && !targets.empty() &&
      field.cycle_refunds_granted < 2) {
    field.cycle_refund_timer = 1.0f;
    if (systems::BladeResourceService::Gain(registry, field.header.owner, 1, kSkillId)) {
      ++field.cycle_refunds_granted;
      if (field.return_to_sheath_bonus_mult > 0.0f) {
        field.return_to_sheath_timer = 3.0f;
        field.return_to_sheath_ready = true;
      }
    }
  }

  if (field.pending_scar_strikes > 0 && field.scar_delay_timer <= 0.0f) {
    const float scar_radius = std::max(24.0f, field.header.radius * 0.25f);
    auto scar_targets = CollectTargetsInRadius(registry, {pos->x, pos->y}, scar_radius);
    if (!scar_targets.empty()) {
      ++field.echo_strikes_triggered;
      const float base_scar_damage =
          GetMech(kSkillId, HeavenlySwordNodes::SkyRendAftershock,
                  "scar_base_damage", 32.0f) *
          (1.0f + static_cast<float>(field.spent_tiers) *
                      GetMech(kSkillId, HeavenlySwordNodes::SkyRendAftershock,
                              "scar_damage_per_tier", 0.08f)) *
          (1.0f + field.scar_damage_mult);
      for (const entt::entity target : scar_targets) {
        float scar_damage = base_scar_damage;
        if (IsEliteOrBoss(registry, target)) {
          scar_damage *=
              1.0f +
              GetMech(kSkillId, HeavenlySwordNodes::SkyRendAftershock,
                      "scar_elite_damage_per_strike", 0.20f) *
                  static_cast<float>(field.pending_scar_strikes);
        }
        ApplySingleHit(registry, field.header.owner, target, entity, field.attunement,
                       scar_damage);
      }
    }
    --field.pending_scar_strikes;
    field.scar_delay_timer =
        field.pending_scar_strikes > 0 ? field.scar_interval : 1.0f;
  }

  if (field.header.tick_timer > 0.0f || targets.empty()) {
    return;
  }
  field.header.tick_timer = field.header.tick_interval;

  float base_damage =
      GetMech(kSkillId, 0u, "field_pulse_base_damage", 28.0f) +
      GetMech(kSkillId, 0u, "field_pulse_damage_per_tier", 6.0f) *
          static_cast<float>(field.spent_tiers);
  if (field.frozen_dominion) {
    base_damage *= GetMech(kSkillId, HeavenlySwordNodes::FrozenDominion,
                           "pulse_damage_mult", 1.08f);
  }
  if (field.solar_incineration) {
    base_damage *= GetMech(kSkillId, HeavenlySwordNodes::SolarIncineration,
                           "pulse_damage_mult", 1.10f);
  }
  ApplyFieldDamage(registry, entity, field, targets, base_damage);
}

void HeavenlySwordDescent::HandleLinkedHit(entt::registry &registry,
                                           const CombatEvent &evt) {
  if (!IsLinkableSkill(evt.skill_id) || !registry.valid(evt.source) ||
      !registry.valid(evt.target)) {
    return;
  }

  const auto *target_pos = registry.try_get<Position>(evt.target);
  if (target_pos == nullptr) {
    return;
  }

  auto view = registry.view<HeavenlySwordFieldComponent, Position>();
  for (const entt::entity field_entity : view) {
    auto &field = view.get<HeavenlySwordFieldComponent>(field_entity);
    const auto &field_pos = view.get<Position>(field_entity);
    if (field.header.owner != evt.source ||
        !IsInsideField(*target_pos, field_pos, field.header.radius)) {
      continue;
    }

    ++field.header.linked_hit_count;
    ApplyResistShred(registry, evt.target, field);

    if (!field.header.has_linked_synergy || field.linked_cut_cooldown > 0.0f) {
      continue;
    }

    field.linked_cut_cooldown =
        GetMech(kSkillId, HeavenlySwordNodes::ArraySynchrony,
                "linked_cut_cooldown", 0.15f);
    ++field.echo_strikes_triggered;

    DamageRequest request;
    request.origin = DamageOrigin::SecondaryProc;
    request.attacker = field.header.owner;
    request.defender = evt.target;
    request.skill_id = kSkillId;
    request.base_pool = BuildHeavenlyDamagePool(
        field.attunement,
        GetMech(kSkillId, HeavenlySwordNodes::ArraySynchrony,
                "linked_cut_damage", 18.0f));
    request.additional_tags = BuildDamageTags(field.attunement);
    request.source_entity = field_entity;
    (void)ResolveDamage(registry, request, field.header.owner);
  }
}

void HeavenlySwordDescent::OnMasterySwitchCleanup(entt::registry &registry,
                                                  const entt::entity owner) {
  float formation_attack_interval = 1.0f;
  float channel_tick_interval = 0.5f;
  const auto heavenly_view = registry.view<HeavenlySwordFieldComponent>();
  for (const entt::entity field_entity : heavenly_view) {
    const auto &field = heavenly_view.get<HeavenlySwordFieldComponent>(field_entity);
    if (field.header.owner != owner) {
      continue;
    }
    if (field.original_formation_attack_interval > 0.0f) {
      formation_attack_interval = field.original_formation_attack_interval;
    }
    if (field.original_channel_tick_interval > 0.0f) {
      channel_tick_interval = field.original_channel_tick_interval;
    }
    break;
  }
  if (auto *formation = registry.try_get<BladeFormationComponent>(owner)) {
    formation->attack_interval = formation_attack_interval;
  }
  auto sword_view = registry.view<SpiritSwordTag, SummonComponent, SpiritSwordAI>();
  for (const entt::entity sword : sword_view) {
    const auto &summon = sword_view.get<SummonComponent>(sword);
    if (summon.owner != owner || summon.skill_id != 3u) {
      continue;
    }
    auto &ai = sword_view.get<SpiritSwordAI>(sword);
    ai.attack_interval = formation_attack_interval;
  }
  // A1-3 迁移修复：此前写已拆除的旧引导组件字段 tick_interval（静默 no-op），
  // 现改写真源 BeamChannelComponent::tick_interval；切换专精时技能5 引导频率由此还原。
  // 覆盖限制：501 构筑下交付系统每 tick 按烘焙 profile 重算 tick_interval，
  // 本写点仅非 501 构筑生效。
  if (auto *beam = registry.try_get<BeamChannelComponent>(owner);
      beam != nullptr && beam->skill_id == 5u) {
    beam->tick_interval = channel_tick_interval;
    beam->tick_timer = std::min(beam->tick_timer, beam->tick_interval);
  }
  DestroyOwnedPersistentFields(registry, owner, kHeavenlySwordSkillId);
}

HeavenlyFieldHudSnapshot QueryHeavenlyFieldHud(const entt::registry &registry,
                                               const entt::entity player) {
  HeavenlyFieldHudSnapshot snapshot;
  const auto field_view = registry.view<HeavenlySwordFieldComponent>();
  for (const entt::entity entity : field_view) {
    const auto &field = field_view.get<HeavenlySwordFieldComponent>(entity);
    if (field.header.owner == player &&
        field.header.duration > snapshot.remaining_duration) {
      snapshot.remaining_duration = field.header.duration;
    }
  }
  const auto area_view = registry.view<AreaFieldComponent>();
  for (const entt::entity entity : area_view) {
    const auto &field = area_view.get<AreaFieldComponent>(entity);
    if (field.owner == player &&
        field.source_skill_id == kHeavenlySwordSkillId &&
        field.remaining_duration > snapshot.remaining_duration) {
      snapshot.remaining_duration = field.remaining_duration;
    }
  }
  return snapshot;
}

REGISTER_SKILL_BEHAVIOR(HeavenlySwordDescent)

void RegisterHeavenlySwordDescent() {
  SkillBehaviorRegistry::RegisterHeavenlySwordHooks(
      &HeavenlySwordDescent::HandleLinkedHit,
      &HeavenlySwordDescent::UpdateField,
      &HeavenlySwordDescent::OnMasterySwitchCleanup, &QueryHeavenlyFieldHud);

  if (const auto current = SkillBehaviorRegistry::GetCast(3);
      current != &CastBladeFormationWithHeavenlyFollowUp) {
    s_originalBladeFormationCast = current;
  }
  if (s_originalBladeFormationCast != nullptr) {
    SkillBehaviorRegistry::RegisterCast(3, &CastBladeFormationWithHeavenlyFollowUp);
  }

  if (const auto current = SkillBehaviorRegistry::GetCast(5);
      current != &CastInfiniteBladesWithHeavenlyFollowUp) {
    s_originalInfiniteBladesCast = current;
  }
  if (s_originalInfiniteBladesCast != nullptr) {
    SkillBehaviorRegistry::RegisterCast(5, &CastInfiniteBladesWithHeavenlyFollowUp);
  }
}

namespace {
struct HeavenlySwordRuntimeRegistrar {
  HeavenlySwordRuntimeRegistrar() {
    SkillBehaviorRegistry::RegisterHeavenlySwordHooks(
        &HeavenlySwordDescent::HandleLinkedHit,
        &HeavenlySwordDescent::UpdateField,
        &HeavenlySwordDescent::OnMasterySwitchCleanup, &QueryHeavenlyFieldHud);
    // 天剑的施法包装依赖剑阵/无限剑已由静态初始化完成注册，
    // 因此包装阶段延后到注册表 Initialize 时执行。
    SkillBehaviorRegistry::RegisterInitializeCallback(
        &RegisterHeavenlySwordDescent);
  }
};
const HeavenlySwordRuntimeRegistrar s_heavenly_sword_runtime_registrar;
} // namespace

} // namespace NoMoreDay::skills
