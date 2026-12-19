#pragma once
#include "game/foundation/components/skill/ExecutedTag.hpp"
#include "game/foundation/components/skill/ShadowComponents.hpp"
#include "game/foundation/components/skill/PhantomTranceComponents.hpp"
#include "game/foundation/components/skill/SwordArrayComponents.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/data/BladeMasteryData.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "raylib.h"
#include "game/foundation/components/skill/ShadowCastTag.hpp"
#include <cstdint>
#include <entt/entt.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace NoMoreDay {

/**
 * @brief Marker for skills cast by shadow/afterimage instead of player.
 */
/**
 * @brief Marker for the Shadow Kill Array (ID 124) clone.
 */
struct BladeResourceHitTracking {
  float last_gain_time = -999.0f;
  int stacks_gained = 0;
};

struct BladeMasteryComponent {
  ProfessionID profession = static_cast<ProfessionID>(0);
  BladeMasteryId selected = BladeMasteryId::None;
  bool debug_unlock_active = false;
  BladeAttunement heavenly_attunement = BladeAttunement::None;
  bool blood_oath_active = false;
};

struct BladeResourceComponent {
  BladeResourceKind kind = BladeResourceKind::None;
  int current = 0;
  int max = SkillConstants::DEFAULT_MAX_SWORD_INTENT;
  float time_since_last_gain = 0.0f;
  float last_crit_bonus_time = -999.0f;
  float crit_bonus_feedback_timer = 0.0f;
  float restart_window_timer = 0.0f;
  bool restart_window_ready = false;
  float grace_period = SkillConstants::SWORD_INTENT_GRACE_PERIOD;
  float decay_tick_timer = 0.0f;
  float decay_interval = SkillConstants::SWORD_INTENT_DECAY_INTERVAL;
  std::unordered_map<uint64_t, BladeResourceHitTracking> hit_tracking;
};

struct BladeSignatureSkillComponent {
  uint32_t skill_id = INVALID_SKILL_ID;
  bool unlocked = false;
};

/**
 * @brief Blade Ascendant specific resource.
 */
struct SwordIntentComponent {
  int stacks = 0;
  int max_stacks = SkillConstants::DEFAULT_MAX_SWORD_INTENT;
  float time_since_last_gain = 0.0f; // Track time since last stack gain
  float grace_period =
      SkillConstants::SWORD_INTENT_GRACE_PERIOD; // How long before decay starts
  float decay_tick_timer = 0.0f; // Timer for individual decay ticks
  float decay_interval =
      SkillConstants::SWORD_INTENT_DECAY_INTERVAL; // How fast it decays (1
                                                   // stack per 0.5s)

  // NEW: Passive gain & Hit tracking
  float passive_timer = 0.0f;
  float gain_rate = 1.0f; // Stacks per second

  // Hit tracking for skills
  // Map cast_id -> Tracking Data
  // We use cast_id instead of skill_id to differentiate multiple casts of the
  // same skill (e.g. quick spam) For channeled skills, the cast_id remains the
  // same during the channel.
  std::unordered_map<uint64_t, BladeResourceHitTracking> hit_tracking;
};

struct BladeFormationComponent {
  int max_swords = 1;
  int current_swords = 0;
  float damage_penalty = 1.0f; // Talent 311: 无尽剑匣
  float attack_interval = 1.0f;
  float attack_timer = 0.0f;
  float search_radius = 200.0f;
  bool is_empowered = false;
  // 1114 万剑归宗：持续开启形态（无持续时间，改由每秒法力消耗维持）
  bool continuous = false;
  float mana_upkeep_accum = 0.0f; // 持续形态的法力累计，满 1 秒结算一次
  // 1114 万剑归宗：持续形态每秒法力消耗（DoCast 按施放时状态烘焙，tick 只读缓存）
  float mana_upkeep_per_second = 10.0f;

  SpiritSwordMode mode = SpiritSwordMode::Guardian;

  // Talent Flags
  bool has_giant_sword = false;   // Talent 330: 巨剑降临
  bool mana_on_hit = false;       // Legacy
  bool immortality_ready = false; // Talent 353: 不灭剑魂就绪标记
  bool has_immortality = false;   // Talent 353: 是否拥有不灭剑魂专精
  float immortality_cooldown = 0.0f; // Talent 353: 90s 冷却计时
  bool melee_orbit = false;       // Talent 351: 剑影环身 (Melee Orbit)
  float ward_dr_per_sword = 0.0f; // Talent 350: 灵剑护体全局减伤/柄
  float block_chance_per_sword = 0.0f; // Talent 352: 反击剑网格挡率/柄
  entt::entity last_skill_hit_target = entt::null; // Talent 314: 集中号令
  bool has_concentrate = false;      // Talent 314: 是否启用集中号令索敌
  float mana_regen_per_sword = 0.0f; // Talent 312: 灵力网络回蓝/柄/秒
  float sword_step_haste = 0.0f;     // Talent 315: 御剑共振攻击频率提升
  float sword_step_intent_chance = 0.0f; // Talent 315: 御剑共振剑意获取几率
  bool has_godspeed = false;      // Talent 313: 神速
  bool has_spell_echo = false;    // Talent 354: 法术共鸣
  int charge_attack_counter = 0;  // Talent 375: 灵剑充能

  // Additional node parameters
  int pts303 = 0;                 // Talent 303: 五行归元 (转换效率 +10%..40%)
  int pts333 = 0;                 // Talent 333: 剑压 (物伤易伤 +5%..15%)
  int pts334 = 0;                 // Talent 334: 碎岩 (击晕 33%..100% & 破甲)
  bool has_array_resonance = false; // Talent 355: 剑阵共鸣 (剑阵内攻速 +50%)
  bool has_fire = false;          // Talent 370: 地火明夷 (火转质 & 必点燃)
  int pts371 = 0;                 // Talent 371: 灼魂剑舞 (点燃持续+持续伤)
  bool has_lightning = false;     // Talent 372: 紫电紫雷 (雷转质 & 感电)
  int pts373 = 0;                 // Talent 373: 雷弧连锁 (感电闪电弧跳跃 1..3)
  int pts374 = 0;                 // Talent 374: 灵剑蚀甲 (降抗 2..8, max 8)
  int pts375 = 0;                 // Talent 375: 灵剑充能 (每 4/3/2 次攻击双倍引爆)

  // DoHit 热路径预烘焙缓存：DoCast 一次性读取 mechanics 写入，DoHit 零 GetFloat、零 std::string 构造
  float taken_phys_pct = 0.0f;    // Talent 333: 剑压 物伤易伤比例 (5%..15%)
  float crush_stun_chance = 0.0f; // Talent 334: 碎岩 击晕几率 (33.33%..100%)
  float crush_stun_duration = 0.0f; // Talent 334: 碎岩 击晕时长
  float ignite_base_duration = 0.0f; // Talent 370: 地火明夷 点燃基础时长
  float ignite_duration_mult = 1.0f; // Talent 371: 灼魂剑舞 点燃时长倍率
  float ignite_dot_per_sword = 0.0f; // Talent 371: 灼魂剑舞 每柄剑持续伤害加成
  float ignite_base_magnitude = 0.0f; // Talent 370: 点燃基础强度
  float chain_damage_pct = 0.0f;  // Talent 373: 雷弧连锁 每跳伤害比例 (15%..45%)
  float chain_radius = 200.0f;    // Talent 373: 雷弧连锁 跳跃半径
  float shred_per_stack = 0.0f;   // Talent 374: 灵剑蚀甲 每层降抗
  float shred_max_stacks = 0.0f;  // Talent 374: 灵剑蚀甲 最大层数
  float shred_duration = 0.0f;    // Talent 374: 灵剑蚀甲 持续时间
  float burst_mult = 0.0f;        // Talent 375: 灵剑充能 爆发倍率
  float final_damage_scale = 1.0f; // 灵剑单发攻击等效伤害缩放 (373/375 伤害基数用)

  // 372 DoCast→DoHit 交接：瞬移落点与静电场参数在命中时消费（未命中不放场）
  bool static_field_pending = false;       // 372: 本次施法待命中释放静电场
  Vector2 static_field_center{0.0f, 0.0f}; // 372: 瞬移落点（静电场落点）
  float static_field_radius = 60.0f;       // 372: 静电场半径（DoCast 缓存）
  float static_field_duration = 2.0f;      // 372: 静电场持续（DoCast 缓存）
};

} // namespace NoMoreDay
