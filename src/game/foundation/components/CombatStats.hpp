#pragma once

#include "game/foundation/components/DamageType.hpp"

#include <array>
#include <cstdint>

namespace NoMoreDay {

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

// 请求重新计算属性的标签组件
// 请求重新计算属性的标签组件
struct StatsDirty {};


struct TitanGripTrait {};

} // namespace NoMoreDay
