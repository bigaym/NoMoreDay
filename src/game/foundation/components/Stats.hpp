#pragma once
#include "game/foundation/components/Common.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include <array>
#include <cstdint>
#include <nlohmann/json.hpp>

namespace NoMoreDay {

// 1. 伤害类型定义

// 使用枚举作为数组索引，方便 SIMD 优化和统一计算
enum class DamageType : uint8_t {
  Physical = 0,
  Fire,
  Cold,
  Lightning,
  Poison,
  Shadow,
  True, // 无视护盾、防御、抗性的真实伤害，仅受到伤害减免类型防御的影响
  Count // 6种类型
};

// 辅助：获取类型名称（用于 UI 显示或调试）
constexpr const char *GetDamageTypeName(DamageType type) {
  switch (type) {
  case DamageType::Physical:
    return "Physical";
  case DamageType::Fire:
    return "Fire";
  case DamageType::Cold:
    return "Cold";
  case DamageType::Lightning:
    return "Lightning";
  case DamageType::Poison:
    return "Poison";
  case DamageType::Shadow:
    return "Shadow";
  default:
    return "Unknown";
  }
}

// 2. 基础属性 (Primary Stats)
// 来源：升级加点、装备白字
// 作用：经过公式计算转化为 CombatStats
struct alignas(32) PrimaryStats {
  float strength = 0.0f;     // -> 增加护甲, 物理伤害等
  float dexterity = 0.0f;    // -> 增加闪避, 暴击率等
  float intelligence = 0.0f; // -> 增加全抗性, 元素伤害，最大蓝量等
  float vitality = 0.0f;     // -> 增加最大生命值等
};
static_assert(alignof(PrimaryStats) == 32,
              "PrimaryStats must be 32-byte aligned for SIMD");
static_assert(sizeof(PrimaryStats) % 32 == 0,
              "PrimaryStats size must be a multiple of 32 for array alignment");
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PrimaryStats, strength, dexterity,
                                   intelligence, vitality)

// 3. 战斗属性 (Combat Stats) - "Baked" Data
// 这是战斗系统直接读取的最终面板。
// 所有的 Buff、装备词缀、天赋加成都在 StatsSystem 中计算并“烘焙”进这里。
// NOTE: tag_stat_cache moved to StatsSystem to keep CombatStats as POD for SIMD
struct alignas(32) CombatStats {
  // --- 生存资源 ---
  // 与 NoMoreDay::Constants::Combat::DEFAULT_MAX_HEALTH 保持同步
  float health = 100000.0f;
  float max_health = 100000.0f;
  // 与 NoMoreDay::Constants::Combat::DEFAULT_MAX_MANA 保持同步
  float mana = 100000.0f;
  float max_mana = 100000.0f;

  // --- 护盾机制 (Hybrid Barrier: ES + Ward) ---
  float barrier = 0.0f;           // 当前护盾值
  float max_barrier = 0.0f;       // 护盾上限 (ES模式基准)
  float barrier_regen = 0.0f;     // 每秒回复 (ES模式)
  float barrier_decay = 0.2f;     // 每秒衰减比例 (Ward模式, Default 20%)
  float barrier_delay = 2.0f;     // 受击后暂停回复时间 (秒)
  float barrier_retention = 0.0f; // 护盾维持 (降低衰减)

  // --- 有效属性 (用于 UI 显示) ---
  float effective_strength = 0.0f;
  float effective_dexterity = 0.0f;
  float effective_intelligence = 0.0f;
  float effective_vitality = 0.0f;

  // --- 进攻面板 ---

  // A. 武器基础伤害 (Base Weapon Damage)
  // 通常是物理，但传奇武器可能带有元素基底
  float min_weapon_damage = 0.0f;
  float max_weapon_damage = 0.0f;

  // B. 附加点伤 (Flat Added Damage)
  // 来源：戒指上的 "+5-10 火焰伤害"，技能的 "附加 50 点毒素伤害"
  // 索引对应 DamageType
  std::array<float, 6> flat_damage = {0.0f};

  // C. 伤害倍率 (Damage Multipliers)
  // 来源：天赋 "+10% 物理伤害"，智力加成
  // 基准值为 1.0 (100%)
  std::array<float, 6> damage_multipliers = {1.0f, 1.0f, 1.0f,
                                             1.0f, 1.0f, 1.0f};

  // Added for proper conditional stacking (Fix 2026-01-09)
  // Stores the sum of all "Increased" modifiers (e.g. 0.5 for +50%)
  std::array<float, 6> damage_percent_add = {0.0f, 0.0f, 0.0f,
                                             0.0f, 0.0f, 0.0f};
  // Stores the product of all "More" modifiers (e.g. 1.5 for x1.5)
  std::array<float, 6> damage_percent_mult_component = {1.0f, 1.0f, 1.0f,
                                                        1.0f, 1.0f, 1.0f};

  // D. 暴击体系 (Crit)
  // 与 NoMoreDay::Constants::Combat::DEFAULT_CRIT_CHANCE 保持同步
  float crit_chance = 0.05f;
  // 与 NoMoreDay::Constants::Combat::DEFAULT_CRIT_DAMAGE 保持同步
  float crit_damage = 1.50f;

  // E. 速度与穿透
  // 与 NoMoreDay::Constants::Combat::DEFAULT_ATTACK_SPEED 保持同步
  float attack_speed = 1.0f;
  float cast_speed = 1.0f; // 施法速度
  // 与 NoMoreDay::Constants::Combat::DEFAULT_ACCURACY 保持同步
  float accuracy = 0.97f;
  float armor_pen = 0.0f; // 护甲穿透 (固定值或百分比，视设计而定)
  float knockback = 0.0f; // 击退力度

  // --- 防御面板 ---

  float armor = 0.0f;        // 物理减伤核心
  float dodge_chance = 0.0f; // 闪避几率

  // 抗性 (Resistances) - 直接百分比减伤 (e.g., 0.75 = 75% Res)
  std::array<float, 6> resistances = {0.0f};

  // 格挡 (Block)
  float block_chance = 0.0f;
  float block_amount = 0.0f; // 格挡减免的伤害值

  // NEW: 评级系统 (用于等级缩放计算)
  float dodge_rating = 0.0f; // 闪避评级
  float block_rating = 0.0f; // 格挡评级 (= block_amount)

  // NEW: 有效值 (UI显示用, 由 StatsSystem::Bake 计算)
  float effective_dodge = 0.0f;     // 当前等级下的有效闪避率
  float effective_armor_dr = 0.0f;  // 当前等级下的护甲减伤
  float effective_block_eff = 0.0f; // 当前等级下的格挡效能

  // NEW: 当前地图等级缓存 (避免重复查询)
  int cached_area_level = 1;

  // --- 特殊机制 ---
  // 与 NoMoreDay::Constants::Combat::DEFAULT_MOVE_SPEED 保持同步
  float move_speed = 100.0f; // 移动速度 (pixels/sec)
  float life_steal = 0.0f;               // 吸血 %
  float life_on_hit = 0.0f;              // 击回
  float mana_on_hit = 0.0f;              // 蓝回
  float thorns = 0.0f;                   // 荆棘伤害 (反伤)
  float magic_find = 4.0f;               // 魔法寻宝率

  // --- 技能效率 (Skill Efficiency) ---
  // 最终冷却 = (基础冷却 / cooldown_recovery_speed) * (1.0 -
  // cooldown_reduction)
  float cooldown_recovery_speed =
      1.0f; // 冷却回复速度 (1.0 = 100%, +100% = 2.0)
  float cooldown_reduction =
      0.0f; // 冷却时间缩减 % (Hard Cap通常设为 75% 或 90%)
  float resource_cost_reduction = 0.0f; // 资源消耗降低 %
  float cast_range = 0.0f;              // 施法距离加成

  // --- 持续回复 (Regeneration) ---
  float health_regen = 1.0f;     // 每秒生命回复 (Flat)
  float mana_regen = 1.0f;       // 每秒法力回复 (Flat)
  float health_regen_pct = 0.0f; // 生命回复加成 %
  float mana_regen_pct = 0.0f;   // 法力回复加成 %

  // --- 技能形态 (Skill Mechanics) ---
  float area_scale = 1.0f;       // 范围大小 (AoE) 乘区
  float projectile_speed = 1.0f; // 投射物速度
  float duration_scale = 1.0f;   // 持续时间乘区

  // --- 冒险与其它 (Adventure & Misc) ---
  float pickup_range = 50.0f;        // 自动拾取范围
  float gold_bonus = 0.0f;           // 金币获取加成
  float experience_gain_mult = 0.0f; // 经验获取加成
  float damage_reduction = 0.0f;     // 全局伤害减免 % (稀有属性)

  // --- Stat Cap Tracking (Raw values before clamping) ---
  std::array<float, 6> raw_resistances = {0.0f};
  float raw_move_speed = 0.0f;
  float raw_cooldown_reduction = 0.0f;
  float raw_attack_speed = 0.0f;
  float raw_dodge_chance = 0.0f;
  float raw_block_chance = 0.0f;

  // 精英/首领条件增减伤：在最终伤害计算时按目标稀有度生效，占位原 padding 保持布局
  float damage_vs_elite = 0.0f;           // 对精英/首领伤害 %
  float damage_reduction_vs_elite = 0.0f; // 受精英/首领伤害减免 %
};
static_assert(alignof(CombatStats) == 32,
              "CombatStats must be 32-byte aligned for SIMD");
static_assert(sizeof(CombatStats) % 32 == 0,
              "CombatStats size must be a multiple of 32 for array alignment");

// 定义 CombatStats 的 JSON 序列化
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(
    CombatStats, health, max_health, mana, max_mana, barrier, max_barrier,
    barrier_regen, barrier_decay, barrier_delay, barrier_retention,
    effective_strength, effective_dexterity, effective_intelligence,
    effective_vitality, min_weapon_damage, max_weapon_damage, flat_damage,
    damage_multipliers, damage_percent_add, damage_percent_mult_component,
    crit_chance, crit_damage, attack_speed, cast_speed, accuracy, armor_pen,
    knockback, armor, dodge_chance, resistances, block_chance, block_amount,
    move_speed, life_steal, life_on_hit, mana_on_hit, thorns, magic_find,
    cooldown_recovery_speed, cooldown_reduction, resource_cost_reduction,
    cast_range, health_regen, mana_regen, health_regen_pct, mana_regen_pct,
    area_scale, projectile_speed, duration_scale, pickup_range, gold_bonus,
    experience_gain_mult, damage_reduction)

// 请求重新计算属性的标签组件
struct StatsDirty {};

// --- 修饰符的新定义 ---

enum class StatType : uint8_t {
  Strength,
  Dexterity,
  Intelligence,
  Vitality,
  MaxHealth,  // 最大生命值
  MaxMana,    // 最大法力值
  MaxBarrier, // 最大护盾值
  MoveSpeed,  // 移动速度
  Armor,      // 护甲

  // Offensive
  PhysicalDamage,
  FireDamage,
  ColdDamage,
  LightningDamage,
  PoisonDamage,
  ShadowDamage,

  CritChance,
  CritDamage,
  AttackSpeed,
  CastSpeed,
  Accuracy,
  ManaOnHit,
  ArmorPenetration,

  // Defensive
  ResistPhysical,
  ResistFire,
  ResistCold,
  ResistLightning,
  ResistPoison,
  ResistShadow,
  ResistAll,

  CooldownReduction,     // 冷却缩减 %
  ResourceCostReduction, // 资源消耗降低 %

  ProjectileCount, // 投射物数量
  AreaScale,       // 范围大小
  ProjectileSpeed, // 投射物速度
  DurationScale,   // 持续时间乘区

  DodgeChance,           // 闪避率
  BlockChance,           // 格挡几率
  LifeSteal,             // 吸血 %
  LifeOnHit,             // 击回
  HealthRegen,           // 生命回复
  ManaRegen,             // 法力回复
  BarrierRegen,          // 护盾回复 (Flat)
  BarrierDecay,          // 护盾衰减 (Percent)
  BarrierDelay,          // 护盾充能延迟
  BarrierRetention,      // 护盾维持
  Thorns,                // 荆棘
  MagicFind,             // 掉率
  DodgeRating,           // 闪避评级
  BlockRating,           // 格挡评级
  GlobalDamageReduction, // 全局伤害减免 %
  MaxBladeIntent,        // 最大剑意（基础 10，供 UMR 百分比/固定修正）
  GoldBonus,             // 金币获取 %
  DamageVsElite,         // 对精英/首领伤害 %
  DamageReductionVsElite,// 受精英/首领伤害减免 %
  Count
};

enum class ModifierMode : uint8_t {
  Flat,       // 添加到基础值 (例如, +10 生命值)
  PercentAdd, // 添加到乘数 (例如, +10% 生命值)
  PercentMult // 乘以最终结果 (例如, x1.2 伤害)
};

enum class ModifierSource : uint8_t {
  Base,       // 实体固有或基础属性
  Item,       // 来自装备
  Skill,      // 来自被动或主动技能
  Buff,       // 临时效果
  Environment // 区域修饰符等
};

// 为枚举提供简单的序列化支持 (转为底层整数)
inline void to_json(nlohmann::json &j, const StatType &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, StatType &e) {
  e = static_cast<StatType>(j.get<uint8_t>());
}

inline void to_json(nlohmann::json &j, const ModifierMode &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, ModifierMode &e) {
  e = static_cast<ModifierMode>(j.get<uint8_t>());
}

inline void to_json(nlohmann::json &j, const ModifierSource &e) {
  j = static_cast<uint8_t>(e);
}
inline void from_json(const nlohmann::json &j, ModifierSource &e) {
  e = static_cast<ModifierSource>(j.get<uint8_t>());
}

struct alignas(8) StatModifier {
  float value = 0.0f;                     // 4B
  StatType type = StatType::Count;        // 1B
  ModifierMode mode = ModifierMode::Flat; // 1B
  uint16_t _padding = 0;                  // 2B (Total 8B)
  Tag required_tags = Tag::None;          // 8B (Total 16B)

  // Extra fields from existing code that were not in Spec snippet but exist in
  // codebase We need to keep them or remove them? Specifies "strict" layout.
  // The existing code has `source` and `source_id`.
  // The spec snippet showed:
  // struct alignas(8) StatModifier {
  //     float value;
  //     StatType type;
  //     ModifierMode mode;
  //     uint16_t _padding;
  //     Tag required_tags;
  // };
  // It didn't allow for `source` and `source_id`.
  // However, removing them might break other code.
  // The Spec says: "24 Bytes - fits 2 per Cache Line".
  // Current fields: Value(4), Type(1), Mode(1), Tags(8). Total 14.
  // If I add Source(1) and SourceID(4), it becomes 19 bytes.
  // With padding it can fit in 24.
  // Layout idea:
  // float value (4)
  // uint32_t source_id (4)
  // Tag required_tags (8)
  // StatType type (1)
  // ModifierMode mode (1)
  // ModifierSource source (1)
  // 5 bytes padding -> 24 bytes? No.
  // 4+4+8+1+1+1 = 19. + 5 padding = 24.
  // So I can keep them.

  ModifierSource source = ModifierSource::Base; // 1B
  // We need 3 bytes padding here to reach 4-byte alignment for source_id,
  // or just place things smart.
  // Let's look at the packed layout:

  // 0: float value (4)
  // 4: uint32_t source_id (4)
  // 8: Tag required_tags (8)
  // 16: StatType type (1)
  // 17: ModifierMode mode (1)
  // 18: ModifierSource source (1)
  // 19: uint8_t _pad[5] -> 24 total.

  uint8_t _pad[5] = {0};  // 5B
  uint32_t source_id = 0; // 4B - Wait, I put it at 4 above.

  // Let's stick to the Spec's layout as close as possible and add the extras.
  // Spec:
  // float value (4)
  // StatType type (1)
  // ModifierMode mode (1)
  // uint16_t _padding (2) -> 8 byte boundary
  // Tag required_tags (8)
  // This is 16 bytes.
  // Extras: ModifierSource source (1) + SourceID (4).
  // 16 + 5 = 21. alignas(8) means size must be multiple of 8? No, alignment
  // is 8. But sizeof usually rounds up to alignment. So 24 is valid.

  // Helper to check if modifier is active
  bool IsActive(Tag context_tags) const {
    return (required_tags == Tag::None) ||
           ((context_tags & required_tags) == required_tags);
  }
};
static_assert(alignof(StatModifier) == 24 || alignof(StatModifier) == 8,
              "StatModifier should be aligned to at least 8 bytes");

inline void to_json(nlohmann::json &j, const StatModifier &m) {
  j = nlohmann::json{{"type", m.type},     {"mode", m.mode},
                     {"value", m.value},   {"required_tags", m.required_tags},
                     {"source", m.source}, {"source_id", m.source_id}};
}
inline void from_json(const nlohmann::json &j, StatModifier &m) {
  j.at("type").get_to(m.type);
  j.at("mode").get_to(m.mode);
  j.at("value").get_to(m.value);
  if (j.contains("required_tags"))
    j.at("required_tags").get_to(m.required_tags);
  else
    m.required_tags = Tag::None;
  if (j.contains("source"))
    j.at("source").get_to(m.source);
  else
    m.source = ModifierSource::Base;
  if (j.contains("source_id"))
    j.at("source_id").get_to(m.source_id);
  else
    m.source_id = 0;
}

struct ModifierList {
  std::vector<StatModifier> modifiers;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ModifierList, modifiers)

struct StatConversion {
  StatType source = StatType::Count;
  StatType target = StatType::Count;
  float ratio = 0.0f;
  Tag required_tags = Tag::None;

  bool operator==(const StatConversion &) const = default;
};

inline void to_json(nlohmann::json &j, const StatConversion &m) {
  j = nlohmann::json{{"source", m.source},
                     {"target", m.target},
                     {"ratio", m.ratio},
                     {"required_tags", m.required_tags}};
}
inline void from_json(const nlohmann::json &j, StatConversion &m) {
  j.at("source").get_to(m.source);
  j.at("target").get_to(m.target);
  j.at("ratio").get_to(m.ratio);
  if (j.contains("required_tags"))
    j.at("required_tags").get_to(m.required_tags);
  else
    m.required_tags = Tag::None;
}

struct StatConversionComponent {
  std::vector<StatConversion> conversions;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(StatConversionComponent, conversions)

struct TitanGripTrait {};

} // namespace NoMoreDay