#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/stats/EntityModifierState.hpp"
#include "core/utils/FrameRateUtils.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/AdvancedAffixComponents.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/Combat.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/EliteModifierComponents.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/EntityModifierRuntimeComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/HeirloomComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/contracts/SkillStatSourceContributor.hpp"
#include "game/contracts/StatSourceContributor.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/DamageType.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/NemesisComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/MonsterAffixRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/contracts/CombatConstants.hpp"
#include "game/contracts/CombatFormula.hpp"
#include "game/systems/modifier/EquipmentModifierAdapter.hpp"
#include "game/foundation/components/HeirloomScaling.hpp"
#include "game/systems/modifier/MapModifierAdapter.hpp"
#include "game/systems/modifier/MonsterModifierAdapter.hpp"
#include "game/systems/modifier/ModifierEvaluator.hpp"
#include "game/systems/skill/BladeMasteryService.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/modifier/TalentModifierAdapter.hpp"
#include "game/foundation/utils/MonsterScaling.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <spdlog/spdlog.h>
#include <tracy/Tracy.hpp>
#include <vector>


namespace NoMoreDay {

// -----------------------------------------------------------------------------
// Helper: Reset Stats
// -----------------------------------------------------------------------------
static void ResetCombatStats(CombatStats &combat) {
  using namespace NoMoreDay::Constants::Combat;
  float current_health = combat.health;
  float current_mana = combat.mana;
  float current_barrier = combat.barrier;

  combat.max_health = DEFAULT_MAX_HEALTH;
  combat.max_mana = DEFAULT_MAX_MANA;
  combat.min_weapon_damage = 0.0f;
  combat.max_weapon_damage = 0.0f;
  combat.armor = 0.0f;
  combat.move_speed = DEFAULT_MOVE_SPEED;
  combat.crit_chance = DEFAULT_CRIT_CHANCE;
  combat.crit_damage = DEFAULT_CRIT_DAMAGE;
  combat.attack_speed = DEFAULT_ATTACK_SPEED;
  combat.cast_speed = 1.0f;
  combat.accuracy = DEFAULT_ACCURACY;
  combat.knockback = 0.0f;
  combat.resistances.fill(0.0f);
  combat.flat_damage.fill(0.0f);
  combat.damage_multipliers.fill(1.0f);
  combat.damage_percent_add.fill(0.0f);
  combat.damage_percent_mult_component.fill(1.0f);

  combat.damage_reduction = 0.0f;
  combat.thorns = 0.0f;
  combat.life_steal = 0.0f;
  combat.life_on_hit = 0.0f;
  combat.mana_on_hit = 0.0f;
  combat.cooldown_reduction = 0.0f;
  combat.resource_cost_reduction = 0.0f;
  combat.cast_range = 0.0f;
  combat.area_scale = 1.0f;
  combat.projectile_speed = 1.0f;
  combat.duration_scale = 1.0f;
  combat.block_chance = 0.0f;
  combat.block_amount = 0.0f;
  combat.dodge_chance = 0.0f;
  combat.gold_bonus = 0.0f;
  combat.damage_vs_elite = 0.0f;
  combat.damage_reduction_vs_elite = 0.0f;
  combat.experience_gain_mult = 0.0f;
  combat.pickup_range = BASE_PICKUP_RANGE;

  combat.raw_resistances.fill(0.0f);
  combat.raw_move_speed = 0.0f;
  combat.raw_cooldown_reduction = 0.0f;
  combat.raw_attack_speed = 0.0f;
  combat.raw_dodge_chance = 0.0f;
  combat.raw_block_chance = 0.0f;

  combat.health_regen = 1.0f;
  combat.mana_regen = 1.0f;
  combat.health_regen_pct = 0.0f;
  combat.mana_regen_pct = 0.0f;

  combat.max_barrier = 0.0f;
  combat.barrier_regen = 0.0f;
  combat.barrier_decay = 0.2f;
  combat.barrier_delay = 2.0f;
  combat.barrier_retention = 0.0f;

  combat.health = current_health;
  combat.mana = current_mana;
  combat.barrier = current_barrier;
}

struct StatCalculation {
  float base = 0.0f;
  float flat = 0.0f;
  float percent_add = 0.0f;
  float percent_mult = 1.0f;
  float Result() const {
    return (base + flat) * (1.0f + percent_add) * percent_mult;
  }
};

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

static void ApplyStatModifier(
    std::array<StatCalculation, static_cast<size_t>(StatType::Count)> &calcs,
    StatType type, ModifierMode mode, float value) {
  if (type < StatType::Count)
    ApplyStatCalculation(calcs[static_cast<size_t>(type)], mode, value);
}

static void ApplyModifierDeltaToCalcs(
    std::array<StatCalculation, static_cast<size_t>(StatType::Count)> &calcs,
    const ModifierDelta &delta) {
  for (const auto &[statType, value] : delta.flat) {
    if (statType < static_cast<uint32_t>(StatType::Count)) {
      calcs[statType].flat += value;
    }
  }
  for (const auto &[statType, value] : delta.percent_add) {
    if (statType < static_cast<uint32_t>(StatType::Count)) {
      calcs[statType].percent_add += value;
    }
  }
  for (const auto &[statType, value] : delta.percent_mult) {
    if (statType < static_cast<uint32_t>(StatType::Count)) {
      calcs[statType].percent_mult *= value;
    }
  }
}

// 将栈上属性累加缓冲合入属性计算表，保持与 ModifierDelta 路径一致的取值语义。

static void ApplyStatAccumBufferToCalcs(
    std::array<StatCalculation, static_cast<size_t>(StatType::Count)> &calcs,
    const StatAccumBuffer &buffer) {
  if (buffer.Empty()) {
    return;
  }
  buffer.ForEachTouched([&](const uint32_t i) {
    calcs[i].flat += buffer.GetFlat(i);
    calcs[i].percent_add += buffer.GetPercentAdd(i);
    calcs[i].percent_mult *= buffer.GetPercentMult(i);
  });
}

// ---------------------------------------------------------------------------
// UMR 属性求值结果缓存
// 状态类记录的求值结果只取决于三部分输入：注册表快照、请求列表与动态上下文
// 快照。三者完全一致时求值结果必然一致，因此可以复用上次的累加缓冲，省去
// 重复的记录查找与算子遍历。键比较逐字段精确进行，不使用哈希，命中判定
// 宁可失败也不误命中；键超出缓存容量时直接退化为每次求值。
// ---------------------------------------------------------------------------
struct AttrEvalCtxKey {
  float current_hp_pct = 0.0f;
  float missing_hp_pct = 0.0f;
  float current_mana = 0.0f;
  float current_barrier = 0.0f;
  uint32_t condition_flags = 0;
  uint32_t profession_id = 0;
  uint32_t skill_id = 0;
  uint32_t skill_tags = 0;
  uint32_t weapon_class_mask = 0;
  uint32_t equip_slot_mask = 0;
  int16_t blade_stacks = 0;
  uint8_t active_status_count = 0;
  uint8_t active_aura_count = 0;
  uint8_t node_count = 0;
  std::array<StatusStackView, 32> statuses{};
  std::array<NodePointEntry, 16> nodes{};
};

// 槽位少而固定：属性重算在同一实体上高频重复，命中率由最近若干次输入决定。
constexpr size_t kAttrEvalCacheSlotCount = 4;
constexpr size_t kAttrEvalCacheMaxRequests = 16;

struct AttrEvalCacheKey {
  const void *snapshot = nullptr;
  AttrEvalCtxKey ctx{};
  std::array<ModifierRecordRequest, kAttrEvalCacheMaxRequests> requests{};
  uint32_t request_count = 0;
  // 补算记录 ID 直接来自状态注册表，独立于修饰符注册表快照，
  // 因此单独进入键：状态注册表重载后 ID 变化必然导致缓存未命中。
  std::array<uint32_t, 32> pending_ids{};
  uint32_t pending_count = 0;
};

// 只保存被写入的属性增量：未写入项等价于 flat+=0 / percent_add+=0 /
// percent_mult*=1，回放这些条目与整体回放累加缓冲完全等价。
struct AttrEvalDelta {
  uint32_t stat = 0;
  float flat = 0.0f;
  float percent_add = 0.0f;
  float percent_mult = 1.0f;
};

constexpr size_t kAttrEvalCacheMaxDeltas = 16;

struct AttrEvalCacheEntry {
  AttrEvalCacheKey key{};
  std::array<AttrEvalDelta, kAttrEvalCacheMaxDeltas> deltas{};
  uint8_t delta_count = 0;
  // Pass 2（DynamicStats）增量：以 Pass 1 终值为输入，Pass 1 结果一致时同样可复用。
  std::array<AttrEvalDelta, kAttrEvalCacheMaxDeltas> dynamic_deltas{};
  uint8_t dynamic_delta_count = 0;
  bool dynamic_ready = false;
  bool valid = false;
};

// 从累加缓冲提取增量条目；超过容量说明该次求值涉及属性过多，放弃缓存。
static bool ExtractDeltas(const StatAccumBuffer &buffer,
                          std::array<AttrEvalDelta, kAttrEvalCacheMaxDeltas> &out,
                          uint8_t &outCount) {
  outCount = 0;
  bool overflow = false;
  buffer.ForEachTouched([&](const uint32_t index) {
    if (outCount >= kAttrEvalCacheMaxDeltas) {
      overflow = true;
      return;
    }
    AttrEvalDelta &delta = out[outCount++];
    delta.stat = index;
    delta.flat = buffer.GetFlat(index);
    delta.percent_add = buffer.GetPercentAdd(index);
    delta.percent_mult = buffer.GetPercentMult(index);
  });
  if (overflow) {
    outCount = 0;
    return false;
  }
  return true;
}

static bool ExtractAttrEvalDeltas(const StatAccumBuffer &buffer,
                                  AttrEvalCacheEntry &entry) {
  return ExtractDeltas(buffer, entry.deltas, entry.delta_count);
}

// 回放增量：未写入的属性等价于 flat+=0 / percent_add+=0 / percent_mult*=1。
static void ReplayDeltas(
    std::array<StatCalculation, static_cast<size_t>(StatType::Count)> &calcs,
    const std::array<AttrEvalDelta, kAttrEvalCacheMaxDeltas> &deltas,
    const uint8_t count) {
  for (uint8_t i = 0; i < count; ++i) {
    const AttrEvalDelta &delta = deltas[i];
    calcs[delta.stat].flat += delta.flat;
    calcs[delta.stat].percent_add += delta.percent_add;
    calcs[delta.stat].percent_mult *= delta.percent_mult;
  }
}

// 把热路径上下文压成可比较的键；星盘节点或请求数超出容量时返回 false。
static bool BuildAttrEvalCacheKey(
    const void *snapshot, const ModifierEvalContext &ctx,
    const std::span<const ModifierRecordRequest> requests,
    const std::span<const uint32_t> pendingIds, AttrEvalCacheKey &out) {
  if (ctx.node_points.size() > out.ctx.nodes.size() ||
      requests.size() > kAttrEvalCacheMaxRequests ||
      pendingIds.size() > out.pending_ids.size()) {
    return false;
  }
  out.pending_count = static_cast<uint32_t>(pendingIds.size());
  for (size_t i = 0; i < pendingIds.size(); ++i) {
    out.pending_ids[i] = pendingIds[i];
  }
  out.snapshot = snapshot;
  out.ctx.current_hp_pct = ctx.current_hp_pct;
  out.ctx.missing_hp_pct = ctx.missing_hp_pct;
  out.ctx.current_mana = ctx.current_mana;
  out.ctx.current_barrier = ctx.current_barrier;
  out.ctx.condition_flags = ctx.condition_flags;
  out.ctx.profession_id = ctx.profession_id;
  out.ctx.skill_id = ctx.skill_id;
  out.ctx.skill_tags = static_cast<uint32_t>(ctx.skill_tags);
  out.ctx.weapon_class_mask = ctx.weapon_class_mask;
  out.ctx.equip_slot_mask = ctx.equip_slot_mask;
  out.ctx.blade_stacks = ctx.blade_stacks;
  out.ctx.active_status_count = ctx.active_status_count;
  out.ctx.active_aura_count = ctx.active_aura_count;
  for (uint8_t i = 0; i < ctx.active_status_count; ++i) {
    out.ctx.statuses[i] = ctx.active_statuses[i];
  }
  out.ctx.node_count = static_cast<uint8_t>(ctx.node_points.size());
  for (size_t i = 0; i < ctx.node_points.size(); ++i) {
    out.ctx.nodes[i] = ctx.node_points[i];
  }
  out.request_count = static_cast<uint32_t>(requests.size());
  for (size_t i = 0; i < requests.size(); ++i) {
    out.requests[i] = requests[i];
  }
  return true;
}

// 命中判定直接比对当前上下文，省去每次调用把上下文/请求/补算 ID 拷成键副本，
// 只有未命中需要落槽时才构造键。比较规则与 BuildAttrEvalCacheKey 一一对应。
static bool SameAttrEvalInputs(const AttrEvalCacheKey &key,
                               const void *snapshot,
                               const ModifierEvalContext &ctx,
                               const std::span<const ModifierRecordRequest> requests,
                               const std::span<const uint32_t> pendingIds) {
  if (key.snapshot != snapshot ||
      key.request_count != requests.size() ||
      key.pending_count != pendingIds.size()) {
    return false;
  }
  const AttrEvalCtxKey &k = key.ctx;
  if (k.current_hp_pct != ctx.current_hp_pct ||
      k.missing_hp_pct != ctx.missing_hp_pct ||
      k.current_mana != ctx.current_mana ||
      k.current_barrier != ctx.current_barrier ||
      k.condition_flags != ctx.condition_flags ||
      k.profession_id != ctx.profession_id || k.skill_id != ctx.skill_id ||
      k.skill_tags != static_cast<uint32_t>(ctx.skill_tags) ||
      k.weapon_class_mask != ctx.weapon_class_mask ||
      k.equip_slot_mask != ctx.equip_slot_mask ||
      k.blade_stacks != ctx.blade_stacks ||
      k.active_status_count != ctx.active_status_count ||
      k.active_aura_count != ctx.active_aura_count ||
      k.node_count != static_cast<uint8_t>(ctx.node_points.size())) {
    return false;
  }
  for (uint8_t i = 0; i < ctx.active_status_count; ++i) {
    if (k.statuses[i].status_skill_id !=
            ctx.active_statuses[i].status_skill_id ||
        k.statuses[i].stacks != ctx.active_statuses[i].stacks) {
      return false;
    }
  }
  for (size_t i = 0; i < ctx.node_points.size(); ++i) {
    if (k.nodes[i].node_id != ctx.node_points[i].node_id ||
        k.nodes[i].points != ctx.node_points[i].points) {
      return false;
    }
  }
  for (size_t i = 0; i < pendingIds.size(); ++i) {
    if (key.pending_ids[i] != pendingIds[i]) {
      return false;
    }
  }
  for (size_t i = 0; i < requests.size(); ++i) {
    const ModifierRecordRequest &x = key.requests[i];
    const ModifierRecordRequest &y = requests[i];
    if (x.record_id != y.record_id ||
        x.override_percent_mult != y.override_percent_mult ||
        x.param_f32 != y.param_f32 || x.target_stat != y.target_stat) {
      return false;
    }
  }
  return true;
}

static bool SameAttrEvalCtx(const AttrEvalCtxKey &a, const AttrEvalCtxKey &b) {
  if (a.current_hp_pct != b.current_hp_pct ||
      a.missing_hp_pct != b.missing_hp_pct ||
      a.current_mana != b.current_mana ||
      a.current_barrier != b.current_barrier ||
      a.condition_flags != b.condition_flags ||
      a.profession_id != b.profession_id || a.skill_id != b.skill_id ||
      a.skill_tags != b.skill_tags ||
      a.weapon_class_mask != b.weapon_class_mask ||
      a.equip_slot_mask != b.equip_slot_mask ||
      a.blade_stacks != b.blade_stacks ||
      a.active_status_count != b.active_status_count ||
      a.active_aura_count != b.active_aura_count ||
      a.node_count != b.node_count) {
    return false;
  }
  for (uint8_t i = 0; i < a.active_status_count; ++i) {
    if (a.statuses[i].status_skill_id != b.statuses[i].status_skill_id ||
        a.statuses[i].stacks != b.statuses[i].stacks) {
      return false;
    }
  }
  for (uint8_t i = 0; i < a.node_count; ++i) {
    if (a.nodes[i].node_id != b.nodes[i].node_id ||
        a.nodes[i].points != b.nodes[i].points) {
      return false;
    }
  }
  return true;
}

static bool SameAttrEvalKey(const AttrEvalCacheKey &a,
                            const AttrEvalCacheKey &b) {
  if (a.snapshot != b.snapshot || a.request_count != b.request_count ||
      a.pending_count != b.pending_count) {
    return false;
  }
  for (uint32_t i = 0; i < a.pending_count; ++i) {
    if (a.pending_ids[i] != b.pending_ids[i]) {
      return false;
    }
  }
  if (!SameAttrEvalCtx(a.ctx, b.ctx)) {
    return false;
  }
  for (uint32_t i = 0; i < a.request_count; ++i) {
    const ModifierRecordRequest &x = a.requests[i];
    const ModifierRecordRequest &y = b.requests[i];
    if (x.record_id != y.record_id ||
        x.override_percent_mult != y.override_percent_mult ||
        x.param_f32 != y.param_f32 || x.target_stat != y.target_stat) {
      return false;
    }
  }
  return true;
}

struct AffixContext {
  std::array<StatCalculation, static_cast<size_t>(StatType::Count)> &calcs;
  CombatStats &combat;
  entt::registry &registry;
  entt::entity entity;
  bool &hasTitanGrip;
  GlobalModifierComponent &global_mods;
};

using AffixHandler = std::function<void(AffixContext &, const Affix &)>;

class AffixDispatcher {
public:
  static constexpr size_t TABLE_SIZE = 128;
  std::array<AffixHandler, TABLE_SIZE> handlers = {};
  AffixDispatcher() {
    handlers.fill([](AffixContext &, const Affix &) {});
    auto bind = [&](AffixType type, StatType stat, ModifierMode mode) {
      handlers[(int)type] = [stat, mode](AffixContext &ctx, const Affix &a) {
        ApplyStatModifier(ctx.calcs, stat, mode, a.value);
      };
    };
    bind(AffixType::Strength, StatType::Strength, ModifierMode::Flat);
    bind(AffixType::Dexterity, StatType::Dexterity, ModifierMode::Flat);
    bind(AffixType::Intelligence, StatType::Intelligence, ModifierMode::Flat);
    bind(AffixType::Vitality, StatType::Vitality, ModifierMode::Flat);
    handlers[(int)AffixType::AllAttributes] = [](AffixContext &ctx,
                                                 const Affix &a) {
      for (auto s : {StatType::Strength, StatType::Dexterity,
                     StatType::Intelligence, StatType::Vitality})
        ApplyStatModifier(ctx.calcs, s, ModifierMode::Flat, a.value);
    };
    auto bindDirect = [&](AffixType type, DamageType dt) {
      handlers[(int)type] = [dt](AffixContext &ctx, const Affix &a) {
        ctx.combat.flat_damage[(int)dt] += a.value;
      };
    };
    bindDirect(AffixType::FlatPhysicalDamage, DamageType::Physical);
    bindDirect(AffixType::FlatFireDamage, DamageType::Fire);
    bindDirect(AffixType::FlatColdDamage, DamageType::Cold);
    bindDirect(AffixType::FlatLightningDamage, DamageType::Lightning);
    bindDirect(AffixType::FlatPoisonDamage, DamageType::Poison);
    bindDirect(AffixType::FlatShadowDamage, DamageType::Shadow);
    bind(AffixType::PercentPhysicalDamage, StatType::PhysicalDamage,
         ModifierMode::PercentAdd);
    bind(AffixType::PercentFireDamage, StatType::FireDamage,
         ModifierMode::PercentAdd);
    bind(AffixType::PercentColdDamage, StatType::ColdDamage,
         ModifierMode::PercentAdd);
    bind(AffixType::PercentLightningDamage, StatType::LightningDamage,
         ModifierMode::PercentAdd);
    bind(AffixType::PercentPoisonDamage, StatType::PoisonDamage,
         ModifierMode::PercentAdd);
    bind(AffixType::PercentShadowDamage, StatType::ShadowDamage,
         ModifierMode::PercentAdd);
    bind(AffixType::CritChance, StatType::CritChance, ModifierMode::Flat);
    bind(AffixType::CritDamage, StatType::CritDamage, ModifierMode::Flat);
    bind(AffixType::AttackSpeed, StatType::AttackSpeed,
         ModifierMode::PercentAdd);
    bind(AffixType::CastSpeed, StatType::CastSpeed, ModifierMode::PercentAdd);
    bind(AffixType::Accuracy, StatType::Accuracy, ModifierMode::Flat);
    bind(AffixType::FlatArmor, StatType::Armor, ModifierMode::Flat);
    bind(AffixType::PercentArmor, StatType::Armor, ModifierMode::PercentAdd);
    bind(AffixType::FlatHealth, StatType::MaxHealth, ModifierMode::Flat);
    bind(AffixType::PercentHealth, StatType::MaxHealth,
         ModifierMode::PercentAdd);
    bind(AffixType::FlatMana, StatType::MaxMana, ModifierMode::Flat);
    bind(AffixType::ResistFire, StatType::ResistFire, ModifierMode::Flat);
    bind(AffixType::ResistCold, StatType::ResistCold, ModifierMode::Flat);
    bind(AffixType::ResistLightning, StatType::ResistLightning,
         ModifierMode::Flat);
    bind(AffixType::ResistPoison, StatType::ResistPoison, ModifierMode::Flat);
    bind(AffixType::ResistShadow, StatType::ResistShadow, ModifierMode::Flat);
    bind(AffixType::ResistAll, StatType::ResistAll, ModifierMode::Flat);
    bind(AffixType::MoveSpeed, StatType::MoveSpeed, ModifierMode::PercentAdd);
    bind(AffixType::CooldownReduction, StatType::CooldownReduction,
         ModifierMode::Flat);
    bind(AffixType::LifeOnHit, StatType::LifeOnHit, ModifierMode::Flat);
    bind(AffixType::ManaOnHit, StatType::ManaOnHit, ModifierMode::Flat);
    bind(AffixType::HealthRegen, StatType::HealthRegen, ModifierMode::Flat);
    bind(AffixType::ManaRegen, StatType::ManaRegen, ModifierMode::Flat);
    bind(AffixType::PercentHealthRegen, StatType::HealthRegen,
         ModifierMode::PercentAdd);
    bind(AffixType::PercentManaRegen, StatType::ManaRegen,
         ModifierMode::PercentAdd);
    bind(AffixType::Thorns, StatType::Thorns, ModifierMode::Flat);
    bind(AffixType::FlatDodgeRating, StatType::DodgeRating, ModifierMode::Flat);
    bind(AffixType::PercentDodgeRating, StatType::DodgeRating,
         ModifierMode::PercentAdd);
    bind(AffixType::FlatBlockRating, StatType::BlockRating, ModifierMode::Flat);
    bind(AffixType::PercentBlockRating, StatType::BlockRating,
         ModifierMode::PercentAdd);
    handlers[(int)AffixType::DamageReduction] = [](AffixContext &c,
                                                   const Affix &a) {
      ApplyStatModifier(c.calcs, StatType::GlobalDamageReduction,
                        ModifierMode::Flat, a.value);
    };
    handlers[(int)AffixType::LifeSteal] = [](AffixContext &c, const Affix &a) {
      ApplyStatModifier(c.calcs, StatType::LifeSteal, ModifierMode::Flat,
                        a.value);
    };
    handlers[(int)AffixType::TitanGrip] = [](AffixContext &ctx, const Affix &) {
      ctx.hasTitanGrip = true;
    };
    handlers[(int)AffixType::PlusAllSkills] = [](AffixContext &ctx,
                                                 const Affix &a) {
      if (auto *active =
              ctx.registry.try_get<ActiveSkillsComponent>(ctx.entity)) {
        for (auto &s : active->specialized_slots)
          if (s.skill_id != INVALID_SKILL_ID)
            s.bonus_levels += (int)a.value;
      }
    };
    handlers[(int)AffixType::PlusSkillLevelGeneric] = [](AffixContext &ctx,
                                                         const Affix &a) {
      if (auto *active =
              ctx.registry.try_get<ActiveSkillsComponent>(ctx.entity)) {
        for (auto &s : active->specialized_slots) {
          if (s.skill_id != INVALID_SKILL_ID) {
            if (a.required_tags == Tag::None ||
                HasTag(SkillSystem::GetEffectiveSkillTags(ctx.registry, ctx.entity, s.skill_id), a.required_tags)) {
              s.bonus_levels += (int)a.value;
            }
          }
        }
      }
    };
  }
  void Dispatch(AffixContext &ctx, const Affix &affix) const {
    if (static_cast<size_t>(affix.type) < TABLE_SIZE)
      handlers[static_cast<size_t>(affix.type)](ctx, affix);
  }
  static const AffixDispatcher &Get() {
    static AffixDispatcher instance;
    return instance;
  }
};

struct SetTrack {
  uint32_t hash;
  int count;
  const std::vector<SetBonus> *defs;
};

// 敌方地图词缀把百分比 delta 还原为 ×100 刻度的百分点增量：
// flat 原样计入、percent_add 放大 100、percent_mult 折算 (m - 1) * 100。
// 同一属性的多份滚值在此累加（而非连乘），对 ×100 刻度属性是刻意的归一化。
static float MapPercentPointsBonus(const ModifierDelta &delta, StatType stat) {
  const uint32_t key = static_cast<uint32_t>(stat);
  float points = 0.0f;
  if (auto it = delta.flat.find(key); it != delta.flat.end()) {
    points += it->second;
  }
  if (auto it = delta.percent_add.find(key); it != delta.percent_add.end()) {
    points += it->second * 100.0f;
  }
  if (auto it = delta.percent_mult.find(key); it != delta.percent_mult.end()) {
    points += (it->second - 1.0f) * 100.0f;
  }
  return points;
}

static void ContributeAttributeStats(entt::registry &registry,
                                     entt::entity entity) {
  ZoneScopedN("AttributePipeline::Calculate");
  auto components = registry.try_get<CombatStats, GlobalModifierComponent, ActiveSkillsComponent, EquipmentComponent, PrimaryStats, MovementStanceComponent>(entity);
  auto* statsPtr = std::get<0>(components);
  if (!statsPtr) return;
  auto& stats = *statsPtr;
  
  ResetCombatStats(stats);
  
  if (registry.all_of<TitanGripTrait>(entity))
    registry.remove<TitanGripTrait>(entity);

  auto* active = std::get<2>(components);
  if (active) {
    for (auto &s : active->specialized_slots)
      s.bonus_levels = 0;

    EquipmentModifierAdapter::ApplyEquippedSkillLevelBonuses(registry, entity);
  }

  auto* global_mods_ptr = std::get<1>(components);
  if (!global_mods_ptr) {
      global_mods_ptr = &registry.emplace<GlobalModifierComponent>(entity);
  }
  auto &global_mods = *global_mods_ptr;
  global_mods.modifiers.clear();
  global_mods.stat_modifiers.clear();

  std::array<StatCalculation, static_cast<size_t>(StatType::Count)> calcs;
  using namespace NoMoreDay::Constants::Combat;
  
  bool isPlayer = registry.all_of<PlayerTag>(entity);
  bool isEnemy = registry.all_of<EnemyTag>(entity);
  
  // Initialize base values
  calcs[static_cast<size_t>(StatType::MaxHealth)].base = isPlayer ? DEFAULT_MAX_HEALTH : 1.0f;
  calcs[static_cast<size_t>(StatType::MaxMana)].base = isPlayer ? DEFAULT_MAX_MANA : 1.0f;
  calcs[static_cast<size_t>(StatType::MoveSpeed)].base = DEFAULT_MOVE_SPEED;
  // 最大剑意以基础值进入属性管线，星盘固定加成与 UMR 百分比修正统一在此结算；
  // 无 PlayerTag 但挂有星盘/剑意组件的测试角色同样需要基准上限。
  const bool hasBladeBaseline =
      isPlayer || registry.all_of<AstrolabeComponent>(entity) ||
      registry.all_of<BladeResourceComponent>(entity);
  calcs[static_cast<size_t>(StatType::MaxBladeIntent)].base =
      hasBladeBaseline
          ? static_cast<float>(SkillConstants::DEFAULT_MAX_SWORD_INTENT)
          : 0.0f;
  calcs[static_cast<size_t>(StatType::CritChance)].base = DEFAULT_CRIT_CHANCE * 100.0f;
  calcs[static_cast<size_t>(StatType::CritDamage)].base = DEFAULT_CRIT_DAMAGE * 100.0f;
  calcs[static_cast<size_t>(StatType::AttackSpeed)].base = DEFAULT_ATTACK_SPEED * 100.0f;
  calcs[static_cast<size_t>(StatType::CastSpeed)].base = 100.0f;
  calcs[static_cast<size_t>(StatType::Accuracy)].base = DEFAULT_ACCURACY * 100.0f;
  calcs[static_cast<size_t>(StatType::ProjectileSpeed)].base = 100.0f;
  calcs[static_cast<size_t>(StatType::DurationScale)].base = 100.0f;
  calcs[static_cast<size_t>(StatType::AreaScale)].base = 100.0f;
  calcs[static_cast<size_t>(StatType::HealthRegen)].base = 1.0f;
  calcs[static_cast<size_t>(StatType::ManaRegen)].base = REGEN_BASE;
  calcs[static_cast<size_t>(StatType::MagicFind)].base = MAGIC_FIND_BASE;
  calcs[static_cast<size_t>(StatType::BarrierDecay)].base = 20.0f;
  calcs[static_cast<size_t>(StatType::BarrierDelay)].base = 2.0f;
  for (int i = 0; i < 6; ++i)
    calcs[static_cast<size_t>(StatType::PhysicalDamage) + i].base = 100.0f;

  // 按需构造地图词缀增量，避免无活跃裂隙时触发 ModifierDelta 内 23 个哈希容器的堆分配。
  std::optional<ModifierDelta> mapEnemyDelta;
  if (isEnemy) {
    if (const auto *ms = registry.ctx().find<ActiveDimensionalState>();
        ms != nullptr && ms->isActive) {
      mapEnemyDelta.emplace(MapModifierAdapter::EvaluateEnemyAffixDelta(*ms));
    }
  }
  const auto applyMapEnemyStat = [&](float base, StatType statType) -> float {
    return mapEnemyDelta.has_value()
               ? ModifierEvaluator::ApplyStat(
                     base, static_cast<uint32_t>(statType), *mapEnemyDelta)
               : base;
  };
  const auto mapEnemyPointsBonus = [&](StatType statType) -> float {
    return mapEnemyDelta.has_value()
               ? MapPercentPointsBonus(*mapEnemyDelta, statType)
               : 0.0f;
  };

  if (registry.all_of<TrainingDummyTag>(entity)) {
    // 训练木桩：跳过怪物成长与地图词缀，保留生成时指定的厚血量；
    // 护甲/抗性维持基础 0，保证技能测试的伤害数值真实可读。
    const auto *dummyHp = registry.try_get<HealthComponent>(entity);
    calcs[static_cast<size_t>(StatType::MaxHealth)].base =
        dummyHp != nullptr ? dummyHp->max : 1.0f;
  } else if (auto *enemy = registry.try_get<EnemyStateComponent>(entity)) {
    auto rarity = registry.all_of<EnemyRarityComponent>(entity)
                      ? registry.get<EnemyRarityComponent>(entity).rarity
                      : EnemyRarityComponent::NORMAL;
    auto scaled = MonsterScaling::Calculate(enemy->raceType, enemy->level, rarity);
    calcs[static_cast<size_t>(StatType::MaxHealth)].base =
        applyMapEnemyStat(scaled.maxHealth, StatType::MaxHealth);
    calcs[static_cast<size_t>(StatType::Armor)].base = scaled.armor;
    const auto &raceData = kRaceData[static_cast<size_t>(enemy->raceType)];
    constexpr float NATIVE_RES = 50.0f;
    float bonus = scaled.resistanceBonus * 100.0f;

    // 暴击率与全抗基础值为 0 或 ×100 刻度，乘算 delta 无法表达，
    // 故按百分点增量叠加到基础值上（仅敌方地图词缀路径）。
    // 注意：同一属性多次出现的 percent_mult 会被折算成单份 (m-1)*100 累加，
    // 与“多次滚值连乘”的 delta 语义不同；对 ×100 刻度属性这是刻意的归一化。
    calcs[static_cast<size_t>(StatType::CritChance)].base +=
        mapEnemyPointsBonus(StatType::CritChance);
    calcs[static_cast<size_t>(StatType::ResistAll)].base +=
        mapEnemyPointsBonus(StatType::ResistAll);

    auto applyRes = [&](Tag tag, StatType t) {
      float val = bonus + (HasTag(raceData.resistances, tag) ? NATIVE_RES : 0.0f) +
                  mapEnemyPointsBonus(t);
      if (val > 0.0f) ApplyStatModifier(calcs, t, ModifierMode::Flat, val);
    };
    applyRes(Tag::Physical, StatType::ResistPhysical);
    applyRes(Tag::Fire, StatType::ResistFire);
    applyRes(Tag::Cold, StatType::ResistCold);
    applyRes(Tag::Lightning, StatType::ResistLightning);
    applyRes(Tag::Poison, StatType::ResistPoison);
    applyRes(Tag::Shadow, StatType::ResistShadow);
    calcs[static_cast<size_t>(StatType::MoveSpeed)].base =
        applyMapEnemyStat(raceData.baseSpeed, StatType::MoveSpeed);
  }

  if (auto *primary = std::get<4>(components)) {
    calcs[static_cast<size_t>(StatType::Strength)].base = primary->strength;
    calcs[static_cast<size_t>(StatType::Dexterity)].base = primary->dexterity;
    calcs[static_cast<size_t>(StatType::Intelligence)].base = primary->intelligence;
    calcs[static_cast<size_t>(StatType::Vitality)].base = primary->vitality;
  }

  bool hasTitanGrip = false;
  AffixContext ctx{calcs, stats, registry, entity, hasTitanGrip, global_mods};
  auto procAff = [&](const std::vector<Affix> &affs, float scale = 1.0f) {
    for (const auto &a : affs) {
      // 传家宝缩放仅作用于数值型词缀；+技能等级与 TitanGrip 属于特殊语义，保持原值。
      const bool isSpecialAffix =
          a.type == AffixType::PlusSkillLevelGeneric ||
          a.type == AffixType::PlusAllSkills ||
          a.type == AffixType::TitanGrip;
      const bool applyScale = scale != 1.0f && !isSpecialAffix;
      const float effectiveValue = applyScale ? a.value * scale : a.value;
      if (isSpecialAffix || a.required_tags == Tag::None) {
        if (!applyScale) {
          AffixDispatcher::Get().Dispatch(ctx, a);
        } else {
          // 仅填充分发器会读取的标量字段，避免 Affix 全量拷贝触发堆分配。
          Affix scaledAffix;
          scaledAffix.type = a.type;
          scaledAffix.value = effectiveValue;
          scaledAffix.tier = a.tier;
          scaledAffix.isPrefix = a.isPrefix;
          scaledAffix.required_tags = a.required_tags;
          scaledAffix.isLegendary = a.isLegendary;
          AffixDispatcher::Get().Dispatch(ctx, scaledAffix);
        }
      } else {
        global_mods.stat_modifiers.push_back({
            .value = effectiveValue,
            .type = static_cast<StatType>(a.type),
            .mode = ModifierMode::PercentAdd,
            .required_tags = a.required_tags,
            .source = ModifierSource::Item
        });
      }
    }
  };

  Tag etags = Tag::None;
  if (auto *stance = std::get<5>(components)) {
    if (stance->stance == MovementStance::SwordRiding)
      etags = etags | Tag::SwordRiding;
  }
  static thread_local std::vector<SetTrack> s_set_scratch;
  s_set_scratch.clear();
  bool hasMain = false, hasOff = false, is2H = false;
  float mainAtk = 0, offAtk = 0;
  
  if (auto *eq = std::get<3>(components)) {
    const uint8_t playerLevel = [&]() -> uint8_t {
      if (const auto *ps = registry.try_get<PlayerStats>(entity)) {
        return static_cast<uint8_t>(
            std::clamp(ps->level, 1, 255));
      }
      return 1;
    }();
    for (const auto &eItem : eq->slots) {
      if (registry.valid(eItem) && registry.all_of<ItemComponent>(eItem)) {
        const auto &item = registry.get<ItemComponent>(eItem);
        float heirloomScale = 1.0f;
        if (const auto *hc = registry.try_get<HeirloomComponent>(eItem);
            hc != nullptr && hc->is_active_this_run) {
          heirloomScale = HeirloomScaling::calculateScalingFactor(
              playerLevel, hc->original_level_requirement);
        }
        const float itemAttack = item.attack * heirloomScale;
        const float itemDefense = item.defense * heirloomScale;
        if (item.type == ItemType::Weapon && itemAttack > 0) {
          if (item.slot == EquipmentSlot::MainHand) {
            mainAtk = itemAttack;
            hasMain = true;
            is2H = item.isTwoHanded;
          } else if (item.slot == EquipmentSlot::OffHand) {
            offAtk = itemAttack;
            hasOff = true;
          }
        }
        procAff(item.implicits, heirloomScale);
        procAff(item.affixes, heirloomScale);
        if (itemDefense > 0)
          ApplyStatModifier(calcs, StatType::Armor, ModifierMode::Flat,
                            itemDefense);
        for (auto r : item.sockets) {
          if (registry.valid(r) && registry.all_of<RuneComponent>(r)) {
            const auto &rune = registry.get<RuneComponent>(r);
            if (item.type == ItemType::Weapon)
              procAff(rune.weaponEffects);
            else if (item.slot == EquipmentSlot::Neck ||
                     item.slot == EquipmentSlot::Ring1 ||
                     item.slot == EquipmentSlot::Ring2)
              procAff(rune.jewelryEffects);
            else
              procAff(rune.armorEffects);
          }
        }
        if (item.rarity == Rarity::Set && item.setNameHash != 0) {
          bool found = false;
          for (auto &t : s_set_scratch) {
            if (t.hash == item.setNameHash) {
              t.count++;
              found = true;
              break;
            }
          }
          if (!found)
            s_set_scratch.push_back({item.setNameHash, 1, &item.setBonuses});
        }
      }
    }
  }
  for (const auto &t : s_set_scratch) {
    if (t.defs) {
      for (const auto &sb : *t.defs) {
        if (t.count >= sb.requiredCount)
          procAff(sb.bonuses);
      }
    }
  }

  if (hasMain) {
    if (hasOff) {
      float avg = (mainAtk + offAtk) * 0.5f;
      stats.min_weapon_damage = avg * 0.9f;
      stats.max_weapon_damage = avg * 1.1f;
      ApplyStatModifier(calcs, StatType::AttackSpeed, ModifierMode::PercentAdd,
                        System::DUAL_WIELD_AS_BONUS);
    } else {
      stats.min_weapon_damage = mainAtk * 0.9f;
      stats.max_weapon_damage = mainAtk * 1.1f;
      if (is2H) {
        stats.min_weapon_damage *= System::TWO_HANDED_DMG_BONUS;
        stats.max_weapon_damage *= System::TWO_HANDED_DMG_BONUS;
      }
    }
    if (stats.knockback < 0.1f)
      stats.knockback = 20.0f;
  } else if (std::get<3>(components)) {
    stats.min_weapon_damage = 2.0f;
    stats.max_weapon_damage = 3.0f;
    stats.knockback = 10.0f;
  } else if (auto *wc = registry.try_get<WeaponComponent>(entity)) {
    stats.min_weapon_damage = wc->damage;
    stats.max_weapon_damage = wc->damage;
  } else if (auto *en = registry.try_get<EnemyStateComponent>(entity)) {
    float bd = kRaceData[static_cast<size_t>(en->raceType)].baseDamage *
               (1.0f + en->level * 0.1f);
    stats.min_weapon_damage =
        applyMapEnemyStat(bd * 0.9f, StatType::PhysicalDamage);
    stats.max_weapon_damage =
        applyMapEnemyStat(bd * 1.1f, StatType::PhysicalDamage);
  }

  if (auto *se = registry.try_get<SoulEaterComponent>(entity)) {
    if (se->stacks > 0) {
      float db = se->stacks * se->damagePerStack;
      float ab = se->stacks * se->attackSpeedPerStack;
      for (int i = 0; i < 6; ++i)
        ApplyStatModifier(calcs,
                          static_cast<StatType>(
                              static_cast<int>(StatType::PhysicalDamage) + i),
                          ModifierMode::PercentAdd, db);
      ApplyStatModifier(calcs, StatType::AttackSpeed, ModifierMode::PercentAdd,
                        ab);
    }
  }
  if (auto *av = registry.try_get<AvengerComponent>(entity)) {
    if (av->avengerStacks > 0) {
      float db = av->avengerStacks * av->damagePerStack * 100.0f;
      for (int i = 0; i < 6; ++i)
        ApplyStatModifier(calcs,
                          static_cast<StatType>(
                              static_cast<int>(StatType::PhysicalDamage) + i),
                          ModifierMode::PercentAdd, db);
    }
  }
  if (auto *list = registry.try_get<ModifierList>(entity)) {
    for (const auto &m : list->modifiers) {
      if (m.required_tags == Tag::None || HasTag(etags, m.required_tags))
        ApplyStatModifier(calcs, m.type, m.mode, m.value);
    }
  }
  // Buff 修饰符聚合: BuffEffect::modifiers 随 buff 生命周期生效/失效。
  // 仅跳过 ResistFire/Cold/Lightning —— 三者已在 DamageMitigationService
  // ::ApplySkillScopedResistEffects 按伤害类型消费，避免双重计算。
  if (auto *buffs = registry.try_get<ActiveEffectsComponent>(entity)) {
    for (const auto &buff : buffs->effects) {
      for (const auto &m : buff.modifiers) {
        if (m.type == StatType::ResistFire || m.type == StatType::ResistCold ||
            m.type == StatType::ResistLightning)
          continue;
        if (m.required_tags == Tag::None || HasTag(etags, m.required_tags))
          ApplyStatModifier(calcs, m.type, m.mode, m.value);
      }
    }
  }
  if (auto *ac = registry.try_get<MonsterAffixComponent>(entity)) {
    const ModifierDelta monsterAffixDelta =
        MonsterModifierAdapter::EvaluateAffixDelta(*ac);
    ApplyModifierDeltaToCalcs(calcs, monsterAffixDelta);

    const float berserkDamageMultiplier =
        MonsterModifierAdapter::GetBerserkWeaponDamageMultiplier(*ac);
    stats.min_weapon_damage *= berserkDamageMultiplier;
    stats.max_weapon_damage *= berserkDamageMultiplier;
  }
  Tag player_tags = Tag::None;
  if (auto* stance = registry.try_get<MovementStanceComponent>(entity)) {
    if (stance->stance == MovementStance::SwordRiding)
      player_tags = player_tags | Tag::SwordRiding;
  }

  if (auto *as = registry.try_get<AstrolabeComponent>(entity)) {
    const auto activeTalentNodeIds =
        TalentModifierAdapter::CollectActiveNodeIds(*as);
    const float extraFlatHealthFromTalents =
        TalentModifierAdapter::EvaluateFlatHealthBonus(activeTalentNodeIds);
    if (extraFlatHealthFromTalents > 0.0f) {
      ApplyStatModifier(calcs, StatType::MaxHealth, ModifierMode::Flat,
                        extraFlatHealthFromTalents);
    }

    // V2 path: evaluate through nodePoints map only.
    if (!as->nodePoints.empty()) {
        for (const auto& [nid, points] : as->nodePoints) {
            if (points <= 0) continue;
            if (const auto *n = AstrolabeRegistry::Get().GetNode(nid)) {
                // FIX: Check Seal Status
                if (n->type == TalentNodeType::Core) {
                    if (as->hasVow() && !as->isMainProfession(n->profession)) {
                        continue; // Skip stats from sealed nodes
                    }
                }

                for (const auto &m : n->modifiers) {
                    if (m.IsActive(player_tags))
                        ApplyStatModifier(calcs, m.type, m.mode, m.value * static_cast<float>(points));
                }
            }
        }
    }
  }

  // UMR v3 Pass 1：实体生效的 Stats 类记录写入属性桶，再计算主属性与派生属性。
  // 动态来源快照只构建一次，Pass 2 复用同一上下文并填入 pass1 只读快照，
  // 避免热路径重复读取状态/生命/法力/护盾等组件。
  ModifierEvalContext umrEvalCtx;
  bool hasUmrEvalCtx = false;
  const EntityModifierRuntimeComponent *umrRecords =
      registry.try_get<EntityModifierRuntimeComponent>(entity);
  const SkillStatusComponent *statusComponent =
      registry.try_get<SkillStatusComponent>(entity);
  // 状态属性记录 ID 走注册表预解析索引：热路径按状态 ID 直接寻址，
  // 不再每次属性重算做哈希查找并访问定义对象内的 vector。
  const StatusSkillRegistry &statusRegistry = StatusSkillRegistry::Get();
  // 状态聚合遍历：一次扫描活跃状态即得到
  //   1) UMR 之外需要补算的状态属性记录 ID（去重并剔除 UMR 已收录者）；
  //   2) 移速 120% 上限与必中之刃暴击锁定旗标。
  // 补算预扫描、补算去重扫描与尾段旗标扫描合并为同一次遍历。
  bool hasStatusModifierRecords = false;
  bool moveSpeedCap120 = false;
  bool sureStrikeLocked = false;
  std::array<uint32_t, 64> pendingStatusRecordIds;
  size_t pendingStatusRecordCount = 0;
  ModifierRuntimeState::EvalContextPrefetch prefetch;
  prefetch.combat = statsPtr;
  prefetch.equipment = std::get<3>(components);
  prefetch.stance = std::get<5>(components);
  prefetch.statuses = statusComponent;
  // 状态视图与补算信息一次遍历完成：阶段一填充 active_statuses，同时收集
  // 状态引用的记录 ID 与移速/必中旗标；随后剔除 UMR 已收录的记录。
  ModifierRuntimeState::EvalContextScanOut statusScan;
  if (statusComponent != nullptr) {
    ModifierRuntimeState::FillEvalContextStatuses(registry, entity, umrEvalCtx,
                                                  &prefetch, &statusScan);
    hasStatusModifierRecords = statusScan.record_count > 0;
    moveSpeedCap120 = statusScan.move_speed_cap_120;
    sureStrikeLocked = statusScan.sure_strike_locked;
    // 状态词缀可能由非 CapabilityAssembler 路径直接施加，尚未同步进 UMR；
    // 这里收集需要补算的记录，并跳过 UMR 中已有记录避免重复计数。
    for (uint32_t i = 0; i < statusScan.record_count; ++i) {
      const uint32_t recordId = statusScan.record_ids[i];
      bool covered = false;
      if (umrRecords != nullptr) {
        for (const auto &request : umrRecords->Requests()) {
          if (request.record_id == recordId) {
            covered = true;
            break;
          }
        }
      }
      if (!covered) {
        pendingStatusRecordIds[pendingStatusRecordCount++] = recordId;
      }
    }
  }
  // 属性求值缓存（每线程）：命中时直接回放增量，Pass 2 增量同样复用。
  static thread_local std::array<AttrEvalCacheEntry, kAttrEvalCacheSlotCount>
      evalCache{};
  static thread_local size_t evalCacheNext = 0;
  int evalCacheSlot = -1;
  if (umrRecords != nullptr || hasStatusModifierRecords) {
    auto &modifierRegistry = ModifierRuntimeRegistry::Get();
    // UMR 数据由加载期或显式 Reload/LoadFromBytes 一次性发布；热路径只读
    // 无锁快照探针，不再每实体做路径比较或触发文件加载。
    if (modifierRegistry.IsLoaded()) {
      // 阶段二：状态之外的动态来源；状态视图已在上方阶段一完成。
      ModifierRuntimeState::FillEvalContextRest(registry, entity, umrEvalCtx,
                                                &prefetch);
      hasUmrEvalCtx = true;
      const std::span<const ModifierRecordRequest> umrRequests =
          umrRecords != nullptr
              ? umrRecords->Requests()
              : std::span<const ModifierRecordRequest>{};
      const std::span<const uint32_t> pendingIds(
          pendingStatusRecordIds.data(), pendingStatusRecordCount);
      // 输入完全一致时直接复用上次求值结果；覆盖范围见 SameAttrEvalInputs。
      const void *snapshotIdentity = modifierRegistry.SnapshotIdentity();
      const bool cacheable = umrEvalCtx.pass1_stats == nullptr &&
          umrRequests.size() <= kAttrEvalCacheMaxRequests &&
          pendingIds.size() <= 32u;
      const AttrEvalCacheEntry *cacheHit = nullptr;
      if (cacheable) {
        for (const auto &entry : evalCache) {
          if (entry.valid && SameAttrEvalInputs(entry.key, snapshotIdentity,
                                                umrEvalCtx, umrRequests,
                                                pendingIds)) {
            cacheHit = &entry;
            break;
          }
        }
      }
      if (cacheHit != nullptr) {
        ReplayDeltas(calcs, cacheHit->deltas, cacheHit->delta_count);
        evalCacheSlot = static_cast<int>(cacheHit - evalCache.data());
      } else {
        StatAccumBuffer statsBuffer;
        if (umrRecords != nullptr) {
          ModifierEvaluator::EvaluateStatsInto(
              modifierRegistry, umrRequests, umrEvalCtx,
              ModifierOpCategory::Stats, statsBuffer);
        }
        // 聚合遍历已剔除 UMR 覆盖与重复记录，补算记录按原顺序一次性求值，
        // 复用同一个累加缓冲，避免逐条调用产生的固定开销。
        if (pendingStatusRecordCount > 0) {
          ModifierEvaluator::EvaluateStatsInto(
              modifierRegistry, pendingIds, umrEvalCtx,
              ModifierOpCategory::Stats, statsBuffer);
        }
        ApplyStatAccumBufferToCalcs(calcs, statsBuffer);
        if (cacheable) {
          // 未命中才把本次输入写入槽位：命中路径不构造键副本。
          AttrEvalCacheEntry &slot = evalCache[evalCacheNext];
          if (BuildAttrEvalCacheKey(snapshotIdentity, umrEvalCtx, umrRequests,
                                    pendingIds, slot.key)) {
            evalCacheSlot = static_cast<int>(evalCacheNext);
            evalCacheNext = (evalCacheNext + 1) % kAttrEvalCacheSlotCount;
            slot.dynamic_delta_count = 0;
            slot.dynamic_ready = false;
            slot.valid = ExtractAttrEvalDeltas(statsBuffer, slot);
          }
        }
      }
    }
  }

  float str = calcs[static_cast<size_t>(StatType::Strength)].Result();
  float dex = calcs[static_cast<size_t>(StatType::Dexterity)].Result();
  float intel = calcs[static_cast<size_t>(StatType::Intelligence)].Result();
  float vit = calcs[static_cast<size_t>(StatType::Vitality)].Result();

  // --- Astrolabe Second Pass: Conversions & Special Effects ---
  if (auto *as = registry.try_get<AstrolabeComponent>(entity)) {
    if (const auto* nreg = &AstrolabeRegistry::Get()) {
      std::set<TraitID> active_traits;

      for (const auto& [nid, points] : as->nodePoints) {
        if (points <= 0) continue;
        if (const auto* n = nreg->GetNode(nid)) {
          // Apply Conversions
          for (const auto& cv : n->conversions) {
            float sourceVal = calcs[static_cast<size_t>(cv.source)].Result();
            ApplyStatModifier(calcs, cv.target, ModifierMode::Flat, sourceVal * cv.ratio * points);
          }
          
          // Process Effects
          for (const auto& eff : n->effects) {
            if (eff.type == AstrolabeEffectType::GrantComponent) {
               if (eff.trait_id != TraitID::None) active_traits.insert(eff.trait_id);
            } else if (eff.type == AstrolabeEffectType::ModifyIntent) {
               if (eff.trait_id == TraitID::MaxSwordIntent) {
                   // 星盘的固定剑意上限与其他固定修正同走 calcs，避免绕过 UMR 百分比
                   ApplyStatModifier(calcs, StatType::MaxBladeIntent,
                                     ModifierMode::Flat,
                                     eff.numeric_value * static_cast<float>(points));
               }
            } else if (eff.type == AstrolabeEffectType::SpecialBehavior) {
               if (eff.behavior_id == AstrolabeBehaviorId::IntToCritMult && eff.ratio > 0.0f) {
                   float intel = calcs[static_cast<size_t>(StatType::Intelligence)].Result();
                   ApplyStatModifier(calcs, StatType::CritDamage, ModifierMode::Flat, intel * eff.ratio * static_cast<float>(points));
               }
            }
          }
        }
      }

      systems::BladeMasteryService::RefreshPlayerState(registry, entity);
      if (registry.all_of<BladeResourceComponent>(entity)) {
          if (const auto* bladeResource = registry.try_get<BladeResourceComponent>(entity);
              bladeResource != nullptr &&
              bladeResource->kind == BladeResourceKind::SwordFlow) {
              const float flowStacks = static_cast<float>(bladeResource->current);
              ApplyStatModifier(calcs, StatType::CritChance, ModifierMode::Flat,
                                flowStacks * 3.0f);
              ApplyStatModifier(calcs, StatType::AttackSpeed,
                                ModifierMode::PercentAdd, flowStacks * 2.0f);
          } else if (bladeResource != nullptr &&
                     bladeResource->kind == BladeResourceKind::Bloodthirst) {
              const float bloodthirstMult =
                  systems::BladeResourceService::GetBloodthirstDamageMultiplier(
                      registry, entity);
              for (auto &mult : stats.damage_multipliers) {
                  mult *= bloodthirstMult;
              }
          }
       }

      if (active_traits.contains(TraitID::SwordHeart)) {
          if (!registry.all_of<SwordHeartComponent>(entity)) {
              registry.emplace<SwordHeartComponent>(entity);
          }
      } else {
          if (registry.all_of<SwordHeartComponent>(entity)) {
              registry.remove<SwordHeartComponent>(entity);
          }
      }
    }
  }

  stats.effective_strength = str;
  stats.effective_dexterity = dex;
  stats.effective_intelligence = intel;
  stats.effective_vitality = vit;
  calcs[static_cast<size_t>(StatType::Armor)].base +=
      str * Attribute::STR_TO_ARMOR;
  calcs[static_cast<size_t>(StatType::MaxHealth)].base +=
      vit * Attribute::VIT_TO_HEALTH;
  calcs[static_cast<size_t>(StatType::MaxMana)].base +=
      intel * Attribute::INT_TO_MANA;
  stats.health_regen += vit * Attribute::VIT_TO_HEALTH_REGEN;
  stats.mana_regen += intel * Attribute::INT_TO_MANA_REGEN;
  ApplyStatModifier(calcs, StatType::PhysicalDamage, ModifierMode::PercentAdd,
                    str * Attribute::STR_TO_PHYS_DAMAGE_INC);
  ApplyStatModifier(calcs, StatType::CritChance, ModifierMode::Flat,
                    dex * Attribute::DEX_TO_CRIT_CHANCE);
  ApplyStatModifier(calcs, StatType::Accuracy, ModifierMode::Flat,
                    dex * Attribute::DEX_TO_ACCURACY);

  // UMR v3 Pass 2：以 Pass 1 全量终值为只读快照，单跳求值 DynamicStats 记录。
  // 快照在 Pass 1 派生属性写入后生成；Pass 2 内部不再二次级联，记录顺序无关。
  std::array<float, static_cast<size_t>(StatType::Count)> pass1_stats{};
  for (uint32_t i = 0; i < static_cast<uint32_t>(StatType::Count); ++i) {
    pass1_stats[i] = calcs[i].Result();
  }
  if (hasUmrEvalCtx && umrRecords != nullptr) {
    auto &modifierRegistry = ModifierRuntimeRegistry::Get();
    umrEvalCtx.pass1_stats = pass1_stats.data();
    const bool replayDynamic = evalCacheSlot >= 0 &&
        evalCache[evalCacheSlot].valid && evalCache[evalCacheSlot].dynamic_ready;
    if (replayDynamic) {
      // Pass 1 终值一致时 Pass 2 输入同样一致，直接回放已记录的动态增量。
      const AttrEvalCacheEntry &dynamicSlot = evalCache[evalCacheSlot];
      ReplayDeltas(calcs, dynamicSlot.dynamic_deltas,
                   dynamicSlot.dynamic_delta_count);
    } else {
      StatAccumBuffer dynamicBuffer;
      ModifierEvaluator::EvaluateStatsInto(
          modifierRegistry, umrRecords->Requests(), umrEvalCtx,
          ModifierOpCategory::DynamicStats, dynamicBuffer);
      ApplyStatAccumBufferToCalcs(calcs, dynamicBuffer);
      if (evalCacheSlot >= 0 && evalCache[evalCacheSlot].valid) {
        AttrEvalCacheEntry &dynamicSlot = evalCache[evalCacheSlot];
        dynamicSlot.dynamic_ready = ExtractDeltas(
            dynamicBuffer, dynamicSlot.dynamic_deltas,
            dynamicSlot.dynamic_delta_count);
      }
    }
    // effective_* 的契约：导出 Pass 2 单跳后的主属性终值，供 UI/外部读取；
    // 派生属性（护甲、生命上限、暴击等）仍按 Pass 1 快照计算且不回写级联，
    // 因此不能把 effective_strength 当作派生属性的反推依据。
    stats.effective_strength =
        calcs[static_cast<size_t>(StatType::Strength)].Result();
    stats.effective_dexterity =
        calcs[static_cast<size_t>(StatType::Dexterity)].Result();
    stats.effective_intelligence =
        calcs[static_cast<size_t>(StatType::Intelligence)].Result();
    stats.effective_vitality =
        calcs[static_cast<size_t>(StatType::Vitality)].Result();
  } else if (evalCacheSlot >= 0 && evalCache[evalCacheSlot].valid) {
    // Pass 2 未执行：动态增量为空，标记就绪以免后续重复判定。
    evalCache[evalCacheSlot].dynamic_ready = true;
    evalCache[evalCacheSlot].dynamic_delta_count = 0;
  }

  // 剑意上限统一在 UMR 终值之后同步：星盘固定值、百分比削减与动态缩放都参与
  if (registry.all_of<BladeResourceComponent>(entity)) {
    const int new_max = std::clamp(
        static_cast<int>(std::lround(
            calcs[static_cast<size_t>(StatType::MaxBladeIntent)].Result())),
        1, 32767);
    systems::BladeResourceService::SetMaxResource(registry, entity, new_max);
  }

  int al = (registry.all_of<EnemyStateComponent>(entity))
               ? registry.get<EnemyStateComponent>(entity).level
               : 1;
  if (auto *p = registry.try_get<PlayerStats>(entity))
    al = std::max(1, p->level);
  stats.cached_area_level = al;
  stats.max_health = calcs[static_cast<size_t>(StatType::MaxHealth)].Result();
  stats.max_mana = calcs[static_cast<size_t>(StatType::MaxMana)].Result();
  stats.armor = calcs[static_cast<size_t>(StatType::Armor)].Result();
  // D-2 单点腐化倍率：仅梦魇模式激活且非木桩敌人时在终值写入前应用一次，防止重算累乘。
  float nightmareHealthMultiplier = 1.0f;
  float nightmareStatMultiplier = 1.0f;
  if (registry.all_of<EnemyTag>(entity) &&
      !registry.all_of<TrainingDummyTag>(entity)) {
    if (const auto *nm = registry.ctx().find<NightmareRuntimeSnapshot>();
        nm != nullptr && nm->isActive) {
      nightmareHealthMultiplier = nm->healthMultiplier;
      nightmareStatMultiplier = nm->statMultiplier;
      stats.max_health *= nightmareHealthMultiplier;
      stats.armor *= nightmareStatMultiplier;
      stats.min_weapon_damage *= nightmareStatMultiplier;
      stats.max_weapon_damage *= nightmareStatMultiplier;
    }
  }
  // 宿敌基准属性保护：保留生成时写入的生命与护甲，并仅叠加一次梦魇倍率。
  auto *nemesisBaseline = registry.try_get<NemesisComponent>(entity);
  const bool protectNemesisBaseline =
      nemesisBaseline != nullptr && nemesisBaseline->baseline_captured;
  if (protectNemesisBaseline) {
    stats.max_health =
        nemesisBaseline->base_max_health * nightmareHealthMultiplier;
    stats.armor = nemesisBaseline->base_armor * nightmareStatMultiplier;
  }
  stats.max_barrier +=
      calcs[static_cast<size_t>(StatType::MaxBarrier)].Result();
  stats.barrier_regen +=
      calcs[static_cast<size_t>(StatType::BarrierRegen)].Result();
  stats.barrier_decay =
      calcs[static_cast<size_t>(StatType::BarrierDecay)].Result() / 100.0f;
  stats.barrier_delay =
      calcs[static_cast<size_t>(StatType::BarrierDelay)].Result();
  stats.barrier_retention =
      calcs[static_cast<size_t>(StatType::BarrierRetention)].Result() / 100.0f +
      intel * Attribute::INT_TO_BARRIER_RETENTION / 100.0f;
  stats.dodge_rating =
      calcs[static_cast<size_t>(StatType::DodgeRating)].Result();
  stats.block_rating =
      calcs[static_cast<size_t>(StatType::BlockRating)].Result();
  stats.effective_dodge =
      CombatFormula::CalculateDodgeChance(stats.dodge_rating, al) +
      calcs[static_cast<size_t>(StatType::DodgeChance)].Result();
  stats.dodge_chance =
      std::min(stats.effective_dodge, Scaling::DODGE_MAX_CHANCE);
  stats.effective_dodge = stats.dodge_chance;
  stats.block_chance =
      std::min(calcs[static_cast<size_t>(StatType::BlockChance)].Result(),
               Scaling::BLOCK_MAX_CHANCE);
  stats.block_amount = stats.block_rating;
  stats.effective_block_eff =
      CombatFormula::CalculateBlockEffectiveness(stats.block_rating, al);
  stats.effective_armor_dr =
      1.0f - CombatFormula::CalculateArmorMultiplier(stats.armor, al);
  stats.damage_reduction =
      calcs[static_cast<size_t>(StatType::GlobalDamageReduction)].Result() /
      100.0f;
  // 条件增伤/减伤以百分点保存，供伤害管线按目标稀有度结算
  stats.damage_vs_elite =
      calcs[static_cast<size_t>(StatType::DamageVsElite)].Result();
  stats.damage_reduction_vs_elite =
      calcs[static_cast<size_t>(StatType::DamageReductionVsElite)].Result();
  // 掉落侧 gold_bonus 使用比例（0.0 = 无加成），与 UMR 的百分比单位换算
  stats.gold_bonus =
      calcs[static_cast<size_t>(StatType::GoldBonus)].Result() / 100.0f;
  // 吸血以百分点存储，CombatSystem 结算时直接乘最终伤害。
  stats.life_steal =
      calcs[static_cast<size_t>(StatType::LifeSteal)].Result() / 100.0f;
  if (hasTitanGrip)
    registry.emplace<TitanGripTrait>(entity);
  if (auto *hp = registry.try_get<HealthComponent>(entity)) {
    hp->max = stats.max_health;
    // 981 逆脉：锁血窗口内属性重算不得把被锁定的生命上限刷回满值，
    // 否则禁疗失效且 983 死亡螺旋的"临时上限损失"恒为零。
    if (const auto *trance = registry.try_get<PhantomTranceComponent>(entity);
        trance != nullptr && IsDeathSealActive(*trance)) {
      hp->max = stats.max_health * trance->params.death_seal_hp_cap_pct;
    }
    if (hp->current > hp->max)
      hp->current = hp->max;
    stats.health = hp->current;
  }
  if (stats.max_barrier > 0 || stats.barrier > 0)
    (void)registry.get_or_emplace<BarrierComponent>(entity);
  // 移速钳制（3019 势不可挡等）与必中之刃（3041）锁定复用状态聚合遍历
  // 得到的旗标，尾段不再重复扫描状态槽。
  const float move_speed_result =
      calcs[static_cast<size_t>(StatType::MoveSpeed)].Result();
  float move_speed_cap = MOVE_SPEED_CAP;
  if (moveSpeedCap120) {
    move_speed_cap = std::min(move_speed_cap, DEFAULT_MOVE_SPEED * 1.2f);
  }
  stats.move_speed = std::min(move_speed_result, move_speed_cap);
  stats.raw_move_speed = move_speed_result;
  stats.crit_chance = std::min(
      calcs[static_cast<size_t>(StatType::CritChance)].Result() / 100.0f,
      Cap::CRIT_CHANCE);
  // 必中之刃（3041）强制锁定暴击率为 0，避免后续链路读取到非零值。
  if (sureStrikeLocked) {
    stats.crit_chance = 0.0f;
  }
  stats.crit_damage =
      calcs[static_cast<size_t>(StatType::CritDamage)].Result() / 100.0f;
  stats.attack_speed = std::min(
      calcs[static_cast<size_t>(StatType::AttackSpeed)].Result() / 100.0f,
      Cap::ATTACK_SPEED);
  // 施法速度与攻速同源，均从属性计算表回写最终值（3028 真气灌注按剑意层数缩放）。
  stats.cast_speed = std::min(
      calcs[static_cast<size_t>(StatType::CastSpeed)].Result() / 100.0f,
      Cap::ATTACK_SPEED);
  for (int i = 0; i < 6; ++i) {
    auto &c = calcs[static_cast<size_t>(StatType::PhysicalDamage) + i];
    stats.damage_multipliers[i] = c.Result() / 100.0f;
    stats.damage_percent_add[i] = c.percent_add;
    stats.damage_percent_mult_component[i] = c.percent_mult;
  }
  if (const auto* bladeResource = registry.try_get<BladeResourceComponent>(entity);
      bladeResource != nullptr &&
      bladeResource->kind == BladeResourceKind::Bloodthirst) {
    const float bloodthirstMult =
        systems::BladeResourceService::GetBloodthirstDamageMultiplier(registry,
                                                                      entity);
    for (auto &mult : stats.damage_multipliers) {
      mult *= bloodthirstMult;
    }
  }
  float rall = calcs[static_cast<size_t>(StatType::ResistAll)].Result();
  for (int i = 0; i < 6; ++i) {
    float fr =
        (calcs[static_cast<size_t>(StatType::ResistPhysical) + i].Result() +
         rall) /
        100.0f;
    stats.raw_resistances[i] = fr;
    stats.resistances[i] = std::min(fr, Cap::RESISTANCE);
  }
  // 宿敌基准属性保护：攻速/移速/伤害倍率/抗性同样保留生成时的显式数值，防止重算丢失或重复叠乘。
  if (protectNemesisBaseline) {
    stats.attack_speed = nemesisBaseline->base_attack_speed;
    stats.move_speed = nemesisBaseline->base_move_speed;
    stats.raw_move_speed = nemesisBaseline->base_move_speed;
    stats.damage_multipliers = nemesisBaseline->base_damage_multipliers;
    stats.raw_resistances = nemesisBaseline->base_resistances;
    for (int i = 0; i < 6; ++i) {
      stats.resistances[i] =
          std::min(nemesisBaseline->base_resistances[i], Cap::RESISTANCE);
    }
  }

  if (registry.any_of<ActiveSkillsComponent>(entity)) {
    SkillSystem::RebakeSkillProfiles(registry, entity);
  }
}

void RegisterSkillStatSourceContributor() {
  if (!RegisterStatSourceContributor(&ContributeAttributeStats)) {
    LOG_ERROR("[StatSourceContributor] Failed to register skill attribute source.");
  }
}

} // namespace NoMoreDay
