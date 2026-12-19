#include "game/foundation/data/TagRegistry.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "core/utils/FrameRateUtils.hpp" // Frame-rate independent utilities
#include "engine/render/GPUParticleSystem.hpp"
#include "game/foundation/components/AdvancedAffixComponents.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/EliteModifierComponents.hpp"
#include "game/foundation/components/DynamicStatWatchComponent.hpp"
#include "game/foundation/components/EntityModifierRuntimeComponent.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/SkillTreeDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/MonsterAffixRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/contracts/CombatConstants.hpp"
#include "game/foundation/registry/GroupRegistry.hpp"       // Added
#include "game/contracts/CombatFormula.hpp" // Added for Formula Refactor
#include "game/contracts/impl/CombatTelemetry.hpp"
#include "game/contracts/impl/CombatAntiMeta.hpp"
#include "game/contracts/impl/HealthEdgeEvents.hpp"
#include "game/foundation/stats/AttributePipeline.hpp"
#include "game/foundation/stats/EntityModifierState.hpp"
#include "game/foundation/utils/MonsterScaling.hpp"
#include "game/contracts/ModifierWatchHooks.hpp"
#include <Taskflow/algorithm/for_each.hpp>
#include <Taskflow/taskflow.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <unordered_map>
#include <vector>


namespace NoMoreDay {

// -----------------------------------------------------------------------------
struct StatCalculation {
  float base = 0.0f;
  float flat = 0.0f;
  float percent_add = 0.0f;
  float percent_mult = 1.0f;

  float Result() const { // 计算最终结果
    return (base + flat) * (1.0f + percent_add) * percent_mult;
  }
};

// 辅助函数：将通用 StatModifier 应用到计算结构
static void ApplyStatCalculation(StatCalculation &c, ModifierMode mode,
                                 float value) {
  switch (mode) {
  case ModifierMode::Flat:
    c.flat += value;
    break;
  case ModifierMode::PercentAdd:
    c.percent_add += value / 100.0f;
    break;
  case ModifierMode::PercentMult:
    c.percent_mult *= (1.0f + value / 100.0f);
    break;
  }
}

// 辅助函数：将通用 StatModifier 应用到计算数组
static void ApplyStatModifier(
    std::array<StatCalculation, static_cast<size_t>(StatType::Count)> &calcs,
    StatType type, ModifierMode mode, float value) {
  ApplyStatCalculation(calcs[static_cast<size_t>(type)], mode, value);
}

// Helper Context for Affix Dispatch

// Helper: Check if StatType is a damage scaling stat
static bool IsDamageStat(StatType type) {
  return type >= StatType::PhysicalDamage && type <= StatType::ShadowDamage;
}

// Helper: Get Tag for Damage Stat
static Tag GetTagFromDamageStat(StatType type) {
  switch (type) {
  case StatType::PhysicalDamage:
    return Tag::Physical;
  case StatType::FireDamage:
    return Tag::Fire;
  case StatType::ColdDamage:
    return Tag::Cold;
  case StatType::LightningDamage:
    return Tag::Lightning;
  case StatType::PoisonDamage:
    return Tag::Poison;
  case StatType::ShadowDamage:
    return Tag::Shadow;
  default:
    return Tag::None;
  }
}

void StatsSystem::Recalculate(entt::registry &registry, entt::entity entity) {
  ClearCache(registry, entity);
  AttributePipeline::Calculate(registry, entity);
}
float StatsSystem::GetStatWithTags(entt::registry &registry,
                                   entt::entity entity, StatType type, Tag tags,
                                   uint32_t skill_id,
                                   entt::entity source_entity) {
  auto *combat = registry.try_get<CombatStats>(entity);
  if (!combat)
    return 0.0f;

#if COMBAT_TELEMETRY_ENABLED
  CombatTelemetry &telemetry = CombatTelemetry::Get();
  const bool telemetryEnabled = telemetry.IsRuntimeEnabled();
  uint64_t readLockWaitNs = 0;
  uint64_t writeLockWaitNs = 0;
#endif

  // --- Cache Lookup ---
  // Key hash: type | tags | skill_id | source_entity
  uint64_t key = 14695981039346656037ULL;
  auto hash_combine = [&](uint64_t val) {
    key ^= val;
    key *= 1099511628211ULL;
  };
  hash_combine(static_cast<uint64_t>(type));
  hash_combine(static_cast<uint64_t>(tags));
  hash_combine(static_cast<uint64_t>(skill_id));
  hash_combine(static_cast<uint64_t>(source_entity));

  uint32_t entity_id = static_cast<uint32_t>(entity);
  
  // --- Thread-Safe Cache Read ---
  {
#if COMBAT_TELEMETRY_ENABLED
    const auto readLockStart = std::chrono::steady_clock::now();
#endif
    std::shared_lock lock(s_cacheMutex);
#if COMBAT_TELEMETRY_ENABLED
    if (telemetryEnabled) {
      readLockWaitNs =
          static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
              std::chrono::steady_clock::now() - readLockStart)
                                    .count());
    }
#endif
    auto it_entity = s_tagStatCache.find(entity_id);
    if (it_entity != s_tagStatCache.end()) {
      auto it_stat = it_entity->second.find(key);
      if (it_stat != it_entity->second.end()) {
#if COMBAT_TELEMETRY_ENABLED
        if (telemetryEnabled) {
          telemetry.RecordStatsQuery(true, readLockWaitNs, 0);
        }
#endif
        return it_stat->second;
      }
    }
  }

  StatCalculation dynamic_calc;

  Tag player_tags = Tag::None;
  if (auto *stanceComp = registry.try_get<MovementStanceComponent>(entity)) {
    if (stanceComp->stance == MovementStance::SwordRiding) {
      player_tags = Tag::SwordRiding;
    }
  }
  Tag combined_query_tags = tags | player_tags;

  // 1. 获取 CombatStats 中已烘焙的基础值或百分比值
  switch (type) {
  case StatType::Strength:
    dynamic_calc.base = combat->effective_strength;
    break;
  case StatType::Dexterity:
    dynamic_calc.base = combat->effective_dexterity;
    break;
  case StatType::Intelligence:
    dynamic_calc.base = combat->effective_intelligence;
    break;
  case StatType::Vitality:
    dynamic_calc.base = combat->effective_vitality;
    break;
  case StatType::PhysicalDamage:
    dynamic_calc.base = 100.0f;
    dynamic_calc.percent_add = combat->damage_percent_add[0];
    dynamic_calc.percent_mult = combat->damage_percent_mult_component[0];
    break;
  case StatType::FireDamage:
    dynamic_calc.base = 100.0f;
    dynamic_calc.percent_add = combat->damage_percent_add[1];
    dynamic_calc.percent_mult = combat->damage_percent_mult_component[1];
    break;
  case StatType::ColdDamage:
    dynamic_calc.base = 100.0f;
    dynamic_calc.percent_add = combat->damage_percent_add[2];
    dynamic_calc.percent_mult = combat->damage_percent_mult_component[2];
    break;
  case StatType::LightningDamage:
    dynamic_calc.base = 100.0f;
    dynamic_calc.percent_add = combat->damage_percent_add[3];
    dynamic_calc.percent_mult = combat->damage_percent_mult_component[3];
    break;
  case StatType::PoisonDamage:
    dynamic_calc.base = 100.0f;
    dynamic_calc.percent_add = combat->damage_percent_add[4];
    dynamic_calc.percent_mult = combat->damage_percent_mult_component[4];
    break;
  case StatType::ShadowDamage:
    dynamic_calc.base = 100.0f;
    dynamic_calc.percent_add = combat->damage_percent_add[5];
    dynamic_calc.percent_mult = combat->damage_percent_mult_component[5];
    break;

  case StatType::CritChance:
    dynamic_calc.base = combat->crit_chance * 100.0f;
    break;
  case StatType::CritDamage:
    dynamic_calc.base = combat->crit_damage * 100.0f;
    break;
  case StatType::AttackSpeed:
    dynamic_calc.base = combat->attack_speed * 100.0f;
    break;
  case StatType::CastSpeed:
    dynamic_calc.base = combat->cast_speed * 100.0f;
    break;
  case StatType::Accuracy:
    dynamic_calc.base = combat->accuracy * 100.0f;
    break;
  case StatType::ManaOnHit:
    dynamic_calc.base = combat->mana_on_hit;
    break;
  case StatType::ArmorPenetration:
    dynamic_calc.base = combat->armor_pen;
    break;
  case StatType::MoveSpeed:
    dynamic_calc.base = combat->move_speed;
    break;
  case StatType::Armor:
    dynamic_calc.base = combat->armor;
    break;
  case StatType::MaxHealth:
    dynamic_calc.base = combat->max_health;
    break;
  case StatType::MaxMana:
    dynamic_calc.base = combat->max_mana;
    break;
  case StatType::CooldownReduction:
    dynamic_calc.base = combat->cooldown_reduction * 100.0f;
    break;
  case StatType::ResourceCostReduction:
    dynamic_calc.base = combat->resource_cost_reduction * 100.0f;
    break;
  case StatType::ProjectileCount:
    // If skill_id is provided, use the base count for that specific skill
    if (skill_id == 2)
      dynamic_calc.base = 1.0f; // Rending Wave base
    else
      dynamic_calc.base = 0.0f;
    break;
  case StatType::AreaScale:
    dynamic_calc.base = combat->area_scale * 100.0f;
    break;
  case StatType::ProjectileSpeed:
    dynamic_calc.base = combat->projectile_speed * 100.0f;
    break;
  case StatType::DurationScale:
    dynamic_calc.base = combat->duration_scale * 100.0f;
    break;
  case StatType::DodgeChance:
    dynamic_calc.base = combat->dodge_chance * 100.0f;
    break;
  case StatType::BlockChance:
    dynamic_calc.base = combat->block_chance * 100.0f;
    break;
  case StatType::LifeSteal:
    dynamic_calc.base = combat->life_steal * 100.0f;
    break;
  case StatType::LifeOnHit:
    dynamic_calc.base = combat->life_on_hit;
    break;
  case StatType::HealthRegen:
    dynamic_calc.base = combat->health_regen;
    break;
  case StatType::ManaRegen:
    dynamic_calc.base = combat->mana_regen;
    break;
  case StatType::Thorns:
    dynamic_calc.base = combat->thorns;
    break;
  case StatType::MagicFind:
    dynamic_calc.base = combat->magic_find;
    break;

  default:
    break;
  }

  // 2. 累加动态标签修饰符
  // source_prebaked：该来源是否已被 AttributePipeline 折叠进基础属性。无默认值，
  // 必须由调用点显式声明，避免漏传后沿用旧启发式造成静默回归。
  auto apply_if_tags_match = [&](const std::vector<StatModifier> &modifiers,
                                 bool source_prebaked,
                                 float scale = 1.0f) {
    for (const auto &mod : modifiers) {
      bool type_match = (mod.type == type);

      // Conversion Inheritance: If querying a Damage Stat, also apply modifiers
      // for other Damage Types if the source tags contain that type.
      if (!type_match && IsDamageStat(type) && IsDamageStat(mod.type)) {
        Tag mod_tag = GetTagFromDamageStat(mod.type);
        if (mod_tag != Tag::None && HasTag(combined_query_tags, mod_tag)) {
          type_match = true;
        }
      }

      if (!type_match) {
        continue;
      }

      // 仅预烘焙来源需跳过已计入 AttributePipeline 的部分；运行时来源从不被
      // 管道遍历，required_tags == Tag::None 表示无条件生效。
      bool is_baked = false;
      if (source_prebaked) {
        is_baked = (mod.required_tags == Tag::None);
        if (!is_baked && player_tags != Tag::None) {
          is_baked = HasTag(player_tags, mod.required_tags);
        }
      }
      if (is_baked) {
        continue;
      }

      // HasTag(x, Tag::None) 恒为 true，保留显式 None 分支用于表意。
      const bool tags_match = (mod.required_tags == Tag::None) ||
                              HasTag(combined_query_tags, mod.required_tags);
      if (tags_match) {
        ApplyStatCalculation(dynamic_calc, mod.mode, mod.value * scale);
      }
    }
  };

  if (auto *list = registry.try_get<ModifierList>(entity)) {
    apply_if_tags_match(list->modifiers, true);
  }

  if (auto *astrolabe = registry.try_get<AstrolabeComponent>(entity)) {
    const auto &reg = AstrolabeRegistry::Get();
    for (const auto& [node_id, points] : astrolabe->nodePoints) {
      if (points > 0) {
        if (const auto *node = reg.GetNode(node_id)) {
          apply_if_tags_match(node->modifiers, true,
                              static_cast<float>(points));
        }
      }
    }
  }

  // 2.2 处理源实体修饰符 (SkillModifierComponent on source_entity)
  if (registry.valid(source_entity)) {
    if (auto *skillMods =
            registry.try_get<SkillModifierComponent>(source_entity)) {
      apply_if_tags_match(skillMods->stat_modifiers, false);
    }
  }

  // 2.3 NEW: 处理条件装备词缀 (GlobalModifierComponent.stat_modifiers)
  if (auto *global = registry.try_get<GlobalModifierComponent>(entity)) {
    apply_if_tags_match(global->stat_modifiers, false);
  }

  // 2.4 NEW: 处理 Avenger (复仇者) 词缀加成
  if (IsDamageStat(type)) {
    if (auto *avenger = registry.try_get<AvengerComponent>(entity)) {
      // 将加成应用到 percent_add，确保是加法叠加
      dynamic_calc.percent_add += (avenger->GetDamageMultiplier() - 1.0f);
    }
  }

  // 2.5 处理 Soul Eater (噬魂) 动态加成
  if (auto *soulEater = registry.try_get<SoulEaterComponent>(entity)) {
    if (soulEater->stacks > 0) {
      if (IsDamageStat(type)) {
        dynamic_calc.percent_add +=
            (soulEater->stacks * soulEater->damagePerStack / 100.0f);
      } else if (type == StatType::AttackSpeed) {
        dynamic_calc.percent_add +=
            (soulEater->stacks * soulEater->attackSpeedPerStack / 100.0f);
      }
    }
  }

  // 3. 处理技能专精天赋 (Skill Specialization Talents)
  if (auto *active = registry.try_get<ActiveSkillsComponent>(entity)) {
    auto can_apply_scope = [&](ScopePolicy scope, uint32_t source_skill_id) {
      switch (scope) {
      case ScopePolicy::SkillOnly:
        return (skill_id != 0 && source_skill_id == skill_id);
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
    };
    auto is_keystone_excluded =
        [&](const SpecializedSkill &specialized, uint32_t source_skill_id,
            uint32_t node_id,
            const NodeContractData *node_contract) -> bool {
      if (!node_contract || node_contract->keystone_exclusion_group == 0) {
        return false;
      }
      uint32_t selected_node = 0;
      for (const auto &[candidate_node_id, points] :
           specialized.allocated_points) {
        if (points <= 0) {
          continue;
        }
        const auto *candidate_contract = SkillRegistry::Get().GetNodeContract(
            source_skill_id, candidate_node_id);
        if (!candidate_contract ||
            candidate_contract->keystone_exclusion_group !=
                node_contract->keystone_exclusion_group) {
          continue;
        }
        if (selected_node == 0 || candidate_node_id < selected_node) {
          selected_node = candidate_node_id;
        }
      }
      return selected_node != 0 && selected_node != node_id;
    };
    auto apply_cost_affix_stat = [&](const CostAffixRuntimeConfig &cfg,
                                     float scale) {
      if (cfg.reward_stat == type && cfg.reward_stat != StatType::Count) {
        ApplyStatCalculation(dynamic_calc, cfg.reward_mode,
                             cfg.reward_value * scale);
      }
      if (cfg.penalty_stat == type && cfg.penalty_stat != StatType::Count) {
        ApplyStatCalculation(dynamic_calc, cfg.penalty_mode,
                             cfg.penalty_value * scale);
      }
    };

    for (const auto &specialized : active->specialized_slots) {
      if (specialized.skill_id == INVALID_SKILL_ID) {
        continue;
      }
      const auto source_skill_id = specialized.skill_id;
      const auto *tree = SkillRegistry::Get().GetSkillTree(source_skill_id);
      if (!tree) {
        continue;
      }
      for (auto [node_id, pts] : specialized.allocated_points) {
        if (pts <= 0) {
          continue;
        }
        auto node_it = tree->nodes.find(node_id);
        if (node_it == tree->nodes.end()) {
          continue;
        }
        const NodeContractData *node_contract =
            SkillRegistry::Get().GetNodeContract(source_skill_id, node_id);
        ScopePolicy scope = ScopePolicy::SkillOnly;
        if (node_contract) {
          scope = node_contract->scope_policy;
        }
        if (!can_apply_scope(scope, source_skill_id)) {
          continue;
        }
        if (node_contract && node_contract->role == SpecNodeRole::Transmuter) {
          if (const auto *runtime =
                  registry.try_get<SkillContractRuntimeComponent>(entity)) {
            auto it =
                runtime->active_transmuter_node_by_skill.find(source_skill_id);
            if (it != runtime->active_transmuter_node_by_skill.end() &&
                it->second != 0 && it->second != node_id) {
              continue;
            }
          }
        }
        if (is_keystone_excluded(specialized, source_skill_id, node_id,
                                 node_contract)) {
          continue;
        }
        apply_if_tags_match(node_it->second.stat_modifiers, false,
                            static_cast<float>(pts));
        if (node_contract && node_contract->cost_affix != CostAffixPreset::None) {
          const auto &cost_affix =
              CombatAntiMeta::GetCostAffixConfig(node_contract->cost_affix);
          apply_cost_affix_stat(cost_affix, static_cast<float>(pts));
        }
      }
    }
  }

  // 元神御剑（3045）：剑意技能以精神/智力替代力量进行物理伤害缩放。
  // 力量加成已在 AttributePipeline 写入 damage_percent_add，此处仅替换差值。
  if (type == StatType::PhysicalDamage && skill_id != 0) {
    const auto *statuses = registry.try_get<SkillStatusComponent>(entity);
    bool spirit_sword = false;
    if (statuses != nullptr) {
      for (uint8_t i = 0; i < statuses->ClampedCount(); ++i) {
        const auto &inst = statuses->instances[i];
        if (inst.stacks <= 0) {
          continue;
        }
        const auto *def = StatusSkillRegistry::Get().Get(inst.status_skill_id);
        if (inst.HasFlag(StatusFlags::SpiritSword) ||
            (def != nullptr &&
             HasStatusFlag(def->status_flags, StatusFlags::SpiritSword))) {
          spirit_sword = true;
          break;
        }
      }
    }
    if (spirit_sword) {
      const auto *skill = SkillRegistry::Get().GetSkill(skill_id);
      if (skill != nullptr && HasTag(skill->tags, Tag::SwordSkill)) {
        const float attribute_delta =
            (combat->effective_intelligence - combat->effective_strength) *
            Constants::Combat::Attribute::STR_TO_PHYS_DAMAGE_INC / 100.0f;
        dynamic_calc.percent_add += attribute_delta;
      }
    }
  }

  float result = dynamic_calc.Result();

  // 必中之刃（3041）覆盖所有动态暴击率加成，确保实际判定锁定为 0。
  if (type == StatType::CritChance) {
    if (const auto *statuses = registry.try_get<SkillStatusComponent>(entity);
        statuses != nullptr) {
      for (uint8_t i = 0; i < statuses->ClampedCount(); ++i) {
        const auto &inst = statuses->instances[i];
        if (inst.stacks <= 0) {
          continue;
        }
        const auto *def = StatusSkillRegistry::Get().Get(inst.status_skill_id);
        if (inst.HasFlag(StatusFlags::SureStrike) ||
            (def != nullptr &&
             HasStatusFlag(def->status_flags, StatusFlags::SureStrike))) {
          result = 0.0f;
          break;
        }
      }
    }
  }

  // 暴击率对外统一为分数制 [0,1]：内部仍以百分点空间叠加（基础值 ×100、修饰符为
  // 百分点），在此边界换算，保证 GetStatWithTags 与 CombatStats / payload_context
  // 的 crit_chance 单位一致，消除单/批路径百倍混用。
  if (type == StatType::CritChance) {
    result *= 0.01f;
  }

  // --- Thread-Safe Cache Write ---
  {
#if COMBAT_TELEMETRY_ENABLED
    const auto writeLockStart = std::chrono::steady_clock::now();
#endif
    std::unique_lock lock(s_cacheMutex);
#if COMBAT_TELEMETRY_ENABLED
    if (telemetryEnabled) {
      writeLockWaitNs =
          static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
              std::chrono::steady_clock::now() - writeLockStart)
                                    .count());
    }
#endif
    s_tagStatCache[entity_id][key] = result;
  }

#if COMBAT_TELEMETRY_ENABLED
  if (telemetryEnabled) {
    telemetry.RecordStatsQuery(false, readLockWaitNs, writeLockWaitNs);
  }
#endif
  
  return result;
}

void StatsSystem::update(entt::registry &registry) {
  // Phase 2 Optimization: Use Owning Group traversal
  // This iterates only entities with BOTH StatsDirty and CombatStats.
  // Since they are grouped, CombatStats are accessed linearly in memory.
  const auto *nm = registry.ctx().find<NightmareRuntimeSnapshot>();
  const bool syncNightmareEnemyHp = (nm != nullptr && nm->isActive);
  auto group = registry.group<StatsDirty, CombatStats>();
  for (auto entity : group) {
    const bool isNightmareEnemy =
        syncNightmareEnemyHp && registry.all_of<EnemyTag>(entity) &&
        !registry.all_of<TrainingDummyTag>(entity) &&
        registry.all_of<HealthComponent>(entity);
    float oldMax = 0.0f;
    float oldCurrent = 0.0f;
    if (isNightmareEnemy) {
      const auto &hp = registry.get<HealthComponent>(entity);
      oldMax = hp.max;
      oldCurrent = hp.current;
    }
    Recalculate(registry, entity);
    if (isNightmareEnemy && registry.all_of<HealthComponent>(entity)) {
      const auto &stats = registry.get<CombatStats>(entity);
      auto &hp = registry.get<HealthComponent>(entity);
      const float newMax = stats.max_health;
      if (oldMax > 0.0f && newMax > 0.0f) {
        const float ratio = std::clamp(oldCurrent / oldMax, 0.0f, 1.0f);
        hp.max = newMax;
        hp.current = std::clamp(newMax * ratio, 0.0f, newMax);
      } else {
        hp.max = newMax;
        hp.current = std::clamp(oldCurrent, 0.0f, std::max(0.0f, newMax));
      }
    }
  }
  registry.clear<StatsDirty>();
}

void StatsSystem::UpdateDynamicWatches(entt::registry &registry, float dt) {
  constexpr float kCheckIntervalSeconds = 0.2f;
  auto view = registry.view<DynamicStatWatchComponent>();
  for (auto entity : view) {
    auto &watch = view.get<DynamicStatWatchComponent>(entity);
    if (watch.watch_mask == 0) {
      continue;
    }

    watch.check_timer -= dt;
    if (watch.check_timer > 0.0f) {
      continue;
    }
    watch.check_timer = kCheckIntervalSeconds;

    const auto snapshot =
        ModifierRuntimeState::ReadEntityDynamicSnapshot(registry, entity);
    const uint32_t mask = watch.watch_mask;
    const bool watchesHp =
        (mask & (DynamicStatWatch::kWatchMissingHpPercent |
                 DynamicStatWatch::kWatchCurrentHpPercent)) != 0u;
    const bool watchesCondition =
        (mask & DynamicStatWatch::kWatchConditionMask) != 0u;
    const bool watchesMana =
        (mask & DynamicStatWatch::kWatchCurrentMana) != 0u;
    const bool watchesBarrier =
        (mask & (DynamicStatWatch::kWatchCurrentBarrier |
                 DynamicStatWatch::kWatchHasBarrier)) != 0u;
    const bool watchesStatus =
        (mask & DynamicStatWatch::kWatchActiveStatusStacks) != 0u;
    const bool watchesAura =
        (mask & DynamicStatWatch::kWatchActiveAuraCount) != 0u;

    // 千分之一刻度定点值：避免 1% floor 档位漏检，同时保持 POD 紧凑。
    const auto quantizeMilli = [](const float value) -> int32_t {
      if (!std::isfinite(value)) {
        return 0;
      }
      const double scaled = std::llround(
          static_cast<double>(std::clamp(value, -2000000.0f, 2000000.0f)) *
          1000.0);
      return static_cast<int32_t>(scaled);
    };

    bool changed = false;

    const float hpPct = snapshot.hp_pct;
    const float prevHpPct = watch.last_hp_pct;
    // 负值/非有限值/次正规位模式（兼容旧 int32 哨兵别名）均视为未初始化。
    const bool hasPrevHp = std::isfinite(prevHpPct) &&
                           (prevHpPct == 0.0f || prevHpPct >= 1e-30f) &&
                           prevHpPct <= 100.0f;
    const bool watchesHpThreshold =
        watchesCondition &&
        (mask & (DynamicStatWatch::kWatchLowHealth |
                 DynamicStatWatch::kWatchFullHealth)) != 0u;
    if (watchesHp) {
      if (!hasPrevHp) {
        watch.last_hp_pct = hpPct;
      } else if (prevHpPct != hpPct) {
        watch.last_hp_pct = hpPct;
        changed = true;
      }
    } else if (!hasPrevHp) {
      // 即使只监听条件位，也需要上一次生命值用于精确阈值跨越判定。
      watch.last_hp_pct = hpPct;
    }

    if (watchesHpThreshold) {
      // 兜底结算：自然回复等未经过伤害/治疗统一出口的变化，在此补发边沿；
      // HealthEdgeStateComponent 的迟滞状态保证不会与统一出口重复发射。
      NoMoreDay::systems::EmitHealthEdgeEvents(registry, entity);
    }

    if (watchesMana) {
      const int32_t value = quantizeMilli(snapshot.mana);
      if (watch.last_mana_bucket < 0) {
        watch.last_mana_bucket = value;
      } else if (watch.last_mana_bucket != value) {
        watch.last_mana_bucket = value;
        changed = true;
      }
    }

    if (watchesBarrier) {
      const int32_t value = quantizeMilli(snapshot.barrier);
      if (watch.last_barrier_bucket < 0) {
        watch.last_barrier_bucket = value;
      } else if (watch.last_barrier_bucket != value) {
        watch.last_barrier_bucket = value;
        changed = true;
      }
    }

    if (watchesCondition) {
      // 仅比较 watch_mask 声明的条件位；Low/Full 位按默认血线（35%/99.999%）
      // 精确比较，自定义 condition_threshold 的跨越另行精确判定并合并置脏。
      const uint32_t conditionMask =
          (mask & DynamicStatWatch::kWatchConditionMask) >>
          DynamicStatWatch::kWatchConditionShift;
      const uint32_t currentFlags = snapshot.condition_flags & conditionMask;
      const uint32_t previousFlags =
          watch.last_condition_flags == 0xFFFFFFFFu
              ? 0xFFFFFFFFu
              : (watch.last_condition_flags & conditionMask);
      if (previousFlags == 0xFFFFFFFFu) {
        watch.last_condition_flags = snapshot.condition_flags;
      } else if (previousFlags != currentFlags) {
        watch.last_condition_flags = snapshot.condition_flags;
        changed = true;
      }
    }

    // 精确阈值跨越：按 UMR 记录 filter 中的 condition_threshold（HP 百分比若
    // 未配置则回退默认 35% / 99.999%）与上一次生命值浮点值直接比较，
    // 只有真实跨越边界才置脏；多个不同阈值记录分别判定，避免合并 OR 后
    // 错过中间阈值。即使 watch_mask 未声明条件位，只要监听 Low/Full 阈值位
    // 或条件位对比未置脏，也在这里兜底判定。
    if (watchesHpThreshold && hasPrevHp && !changed) {
      auto crossedLow = [&](const float thresholdPct) {
        return (prevHpPct <= thresholdPct) != (hpPct <= thresholdPct);
      };
      auto crossedFull = [&](const float thresholdPct) {
        return (prevHpPct >= thresholdPct) != (hpPct >= thresholdPct);
      };
      const bool watchLow =
          (mask & DynamicStatWatch::kWatchLowHealth) != 0u;
      const bool watchFull =
          (mask & DynamicStatWatch::kWatchFullHealth) != 0u;

      bool crossed = false;
      bool sawLowRecord = false;
      bool sawFullRecord = false;
      if (const auto *umr =
              registry.try_get<EntityModifierRuntimeComponent>(entity);
          umr != nullptr) {
        for (const auto &request : umr->Requests()) {
          ModifierWatchData watchData{};
          if (!QueryModifierWatchData(request.record_id, watchData)) {
            continue;
          }
          const uint32_t conditionFlags = watchData.condition_flags;
          if (watchLow &&
              (conditionFlags &
               static_cast<uint32_t>(ModifierConditionFlags::LowHealth)) !=
                  0u) {
            sawLowRecord = true;
            const float thresholdPct =
                watchData.condition_threshold > 0.0f
                    ? watchData.condition_threshold * 100.0f
                    : ModifierRuntimeState::kLowHealthThresholdPct;
            crossed = crossed || crossedLow(thresholdPct);
          }
          if (watchFull &&
              (conditionFlags &
               static_cast<uint32_t>(ModifierConditionFlags::FullHealth)) !=
                  0u) {
            sawFullRecord = true;
            const float thresholdPct =
                watchData.condition_threshold > 0.0f
                    ? watchData.condition_threshold * 100.0f
                    : ModifierRuntimeState::kFullHealthThresholdPct;
            crossed = crossed || crossedFull(thresholdPct);
          }
        }
      }
      // 无 UMR 记录时回退默认阈值，保证独立监听组件仍能精确跨越。
      if (watchLow && !sawLowRecord) {
        crossed = crossed ||
                  crossedLow(ModifierRuntimeState::kLowHealthThresholdPct);
      }
      if (watchFull && !sawFullRecord) {
        crossed = crossed ||
                  crossedFull(ModifierRuntimeState::kFullHealthThresholdPct);
      }
      if (crossed) {
        changed = true;
      }
    }
    if (!watchesHp) {
      watch.last_hp_pct = hpPct;
    }

    if (watchesStatus || watchesAura) {
      // 状态栈签名：覆盖 active_statuses 有效项 + 溢出计数，顺序稳定。
      uint32_t signature = 2166136261u;
      const auto mix = [&signature](const uint32_t v) {
        signature ^= v;
        signature *= 16777619u;
      };
      mix(snapshot.active_status_count);
      for (uint8_t i = 0; i < snapshot.active_status_count; ++i) {
        mix(snapshot.active_statuses[i].status_skill_id);
        mix(static_cast<uint32_t>(
            static_cast<int32_t>(snapshot.active_statuses[i].stacks)));
      }
      mix(snapshot.overflow_status_count);
      mix(static_cast<uint32_t>(snapshot.active_aura_count));

      if (watchesStatus) {
        if (watch.last_status_signature == 0xFFFFFFFFu) {
          watch.last_status_signature = signature;
        } else if (watch.last_status_signature != signature) {
          watch.last_status_signature = signature;
          changed = true;
        }
      }
      if (watchesAura) {
        const uint32_t aura = snapshot.active_aura_count;
        if (watch.last_aura_count == 0xFFFFFFFFu) {
          watch.last_aura_count = aura;
        } else if (watch.last_aura_count != aura) {
          watch.last_aura_count = aura;
          changed = true;
        }
      }
    }

    if (changed) {
      registry.get_or_emplace<StatsDirty>(entity);
    }
  }
}

void StatsSystem::UpdateBuffs(entt::registry &registry, float dt) {
  // 本函数只负责状态特效的视觉表现；ActiveEffectsComponent 的生命周期衰减
  // （含 988 绝影形态御剑步减半与到期删除后的 StatsDirty 标记）统一由
  // EffectSystem::update 承担，避免同一帧内对同一效果重复扣减 dt。
  auto view = registry.view<ActiveEffectsComponent>();
  for (auto entity : view) {
    auto &effects = view.get<ActiveEffectsComponent>(entity);

    // Visuals for Status Effects
    if (registry.all_of<Position>(entity)) {
      const auto &pos = registry.get<Position>(entity);
      for (const auto &buff : effects.effects) {
        if (buff.type == BuffType::Freeze) {
          // Time-based: ~30% at 60 FPS
          if (utils::FrameRateUtils::ShouldTrigger(30.0f, dt)) {
            components::GPUParticle p;
            p.position = {pos.x + GetRandomValue(-10, 10),
                          pos.y + GetRandomValue(-10, 10)};
            p.velocity = {0, -10.0f};
            p.acceleration = {0, 0};
            p.color = SKYBLUE;
            p.lifetime = 0.5f;
            p.maxLifetime = 0.5f;
            p.scale = 1.2f;
            p.flags = 0; // Soft
            systems::GPUParticleSystem::Get().Emit(p);
          }
        } else if (buff.type == BuffType::Burn) {
          // Time-based: ~30% at 60 FPS
          if (utils::FrameRateUtils::ShouldTrigger(30.0f, dt)) {
            components::GPUParticle p;
            p.position = {pos.x + GetRandomValue(-8, 8),
                          pos.y + GetRandomValue(-5, 5)};
            p.velocity = {0, -30.0f}; // Rise fast
            p.acceleration = {0, 0};
            p.color = ORANGE;
            p.lifetime = 0.4f;
            p.maxLifetime = 0.4f;
            p.scale = 1.5f;
            p.flags = 0; // Soft
            systems::GPUParticleSystem::Get().Emit(p);
          }
        } else if (buff.type == BuffType::Stun ||
                   buff.type == BuffType::Shock) {
          // Time-based: ~20% at 60 FPS
          if (utils::FrameRateUtils::ShouldTrigger(20.0f, dt)) {
            components::GPUParticle p;
            p.position = {pos.x + GetRandomValue(-10, 10),
                          pos.y + GetRandomValue(-20, 0)};
            p.velocity = {0, 0};
            p.acceleration = {0, 0};
            p.color = YELLOW;
            p.lifetime = 0.2f;
            p.maxLifetime = 0.2f;
            p.scale = 1.0f;
            p.flags = 2; // Spark
            systems::GPUParticleSystem::Get().Emit(p);
          }
        }
      }
    }
  }
}

void StatsSystem::ClearCache(entt::registry &, entt::entity entity) {
  std::unique_lock lock(s_cacheMutex);
  uint32_t entity_id = static_cast<uint32_t>(entity);
  s_tagStatCache.erase(entity_id);
}

void StatsSystem::Initialize(entt::registry &registry) {
  registry.on_destroy<CombatStats>().connect<&StatsSystem::ClearCache>();
}

void StatsSystem::Shutdown(entt::registry &registry) {
  registry.on_destroy<CombatStats>().disconnect<&StatsSystem::ClearCache>();
}

void StatsSystem::Reset() { 
  std::unique_lock lock(s_cacheMutex);
  s_tagStatCache.clear(); 
}

bool StatsSystem::AllocateAttributePoints(entt::registry &registry,
                                          entt::entity player, int strength,
                                          int dexterity, int intelligence,
                                          int vitality) {
  auto *stats = registry.try_get<PlayerStats>(player);
  auto *prim = registry.try_get<PrimaryStats>(player);
  if (!stats || !prim) {
    return false;
  }
  if (strength < 0 || dexterity < 0 || intelligence < 0 || vitality < 0) {
    return false; // Negative allocation is invalid.
  }
  const int total = strength + dexterity + intelligence + vitality;
  if (total <= 0) {
    return false; // No-op allocation.
  }
  if (stats->available_attribute_points < total) {
    return false; // Not enough points.
  }

  prim->strength += static_cast<float>(strength);
  prim->dexterity += static_cast<float>(dexterity);
  prim->intelligence += static_cast<float>(intelligence);
  prim->vitality += static_cast<float>(vitality);
  stats->available_attribute_points -= total;

  // Request a full stat recalculation on the next StatsSystem::update.
  (void)registry.get_or_emplace<StatsDirty>(player);
  return true;
}

} // namespace NoMoreDay
