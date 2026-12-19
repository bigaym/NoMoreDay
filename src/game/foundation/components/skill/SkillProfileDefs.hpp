#pragma once
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/skill/SkillSnapshot.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/data/SkillContract.hpp"
#include "raylib.h"
#include <array>
#include <bitset>
#include <cstdint>
#include <entt/entt.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace NoMoreDay {

/**
 * @brief Component for skills to store their specific modifiers.
 */
struct SkillModifierComponent {
  std::vector<StatModifier> stat_modifiers;
  std::vector<DamageModifier> damage_modifiers;
};

/**
 * @brief Global modifiers from gear, passives, etc.
 * 用于存储来自装备、被动天赋等的全局修饰符。
 * - modifiers: 伤害类型转换/增伤 (用于 DamagePipeline)
 * - stat_modifiers: 条件属性修饰符 (用于 StatsSystem::GetStatWithTags)
 */
struct GlobalModifierComponent {
  std::vector<DamageModifier> modifiers;
  std::vector<StatModifier>
      stat_modifiers; // NEW: Conditional stat modifiers from affixes
};

/**
 * @brief Represents a specialized skill slot with its talent allocation.
 */
struct SpecializedSkill {
  uint32_t skill_id = INVALID_SKILL_ID;
  int bonus_levels = 0; // Extra points from equipment
  std::unordered_map<uint32_t, int>
      allocated_points; // node_id -> points invested

  int GetPointsSpent() const {
    int total = 0;
    for (auto const &[id, pts] : allocated_points) {
      total += pts;
    }
    return total;
  }

  int GetMaxPoints() const {
    return SkillConstants::DEFAULT_MAX_TALENT_POINTS + bonus_levels;
  }
};

/**
 * @brief Represents an active skill slot.
 */
struct SkillSlot {
  uint32_t id = 0;
  float cooldown = 0.0f;
  int current_charges = 0;
};

// 基础载荷定义 (纯 POD / Standard Layout)
enum class PayloadType : uint8_t {
  Damage = 0,
  Ailment,
  Buff,
  Impulse
};

struct PayloadDefinition {
  PayloadType type = PayloadType::Damage;
  uint32_t ailment_id = 0;
  float value_mult = 1.0f;
  Tag damage_tags = Tag::None;
  float duration = 3.0f; // 参数化异常/持续时长
  // 异常载荷叠加层数；0 表示沿用旧默认 1 层。
  int ailment_stacks = 0;

  bool operator==(const PayloadDefinition &) const = default;
};

static_assert(std::is_standard_layout_v<PayloadDefinition>);

// 技能 9 绝影绝剑专精参数: 唯一写入方为 SkillSpecializationBaker case9,
// 唯一读取方为 PhantomTrance 行为, 避免数值双源。
struct PhantomTranceParams {
  float duration_sec = 3.0f;               // 975 延命后的形态时长
  float move_speed_pct = 20.0f;            // 基础 20 + 902 身轻如燕追加
  float dodge_pct = 0.0f;                  // 902 形态内闪避
  float recovery_pct = 0.0f;               // 974 空明心境: 形态内冷却缩减
  float burst_damage_mult = 1.0f;          // 976 气旋爆发: 结束爆发伤害/半径倍率
  bool cheat_death_hold = false;           // 977 向死而生: 免死不提前结束
  float rebirth_lost_pct = 0.0f;           // 978 浴血重生: 免死触发时按损失生命回复
  float rebirth_flat_pct = 0.0f;           // 978 浴血重生: 未触发时按上限回复
  float ward_pct = 0.0f;                   // 979 绝影护甲: 施放时获得上限比例护盾
  bool void_body = false;                  // 980 虚灵之躯: 潜行/穿行/不可选中
  float void_body_hp_cost_pct = 0.15f;     // 980 施放时消耗当前生命比例
  float weaken_on_pass_pct = 0.0f;         // 913 灵流穿透: 穿行敌人获虚弱比例
  float void_gift_mana_per_sec = 0.0f;     // 914 虚境馈赠: 形态内每秒回蓝
  float void_gift_dr_pct = 0.0f;           // 914 虚境馈赠: 形态内全局减伤
  bool death_seal = false;                 // 981 逆脉: 锁血禁疗增伤
  float death_seal_hp_cap_pct = 0.33f;     // 981 锁血上限比例
  float death_seal_damage_more_pct = 33.0f;// 981 形态内全局增伤
  float last_stand_crit_pct = 0.0f;        // 982 孤注一掷: 每缺失 1% 生命的暴伤加成
  int death_spiral_count = 0;              // 983 死亡螺旋: 每轮飞剑数
  float death_spiral_damage_pct = 0.0f;    // 983 每柄伤害=临时损失上限*该值
  float bloodthirst_pct = 0.0f;            // 984 嗜血本能: 结束时按期间伤害回复
  float atk_cast_speed_pct = 0.0f;         // 934 剑随心动: 攻速/施法速度
  bool blink = false;                      // 985 破空一闪: 瞬移至光标再入形态
  bool echo_synergy = false;               // 993 影剑回响: 回旋命中追加影子回响
  int intent_per_sec = 0;                  // 987 意随神行: 每秒剑意
  float sword_step_dodge_pct = 0.0f;       // 988 御剑化影: 御剑步时形态闪避
  float sword_step_drain_mult = 1.0f;      // 988 御剑步连击点流失倍率
  float time_reversal_sec = 0.0f;          // 954 时光逆流: 结束返还其他技能冷却
  float focus_mana_reduce_pct = 0.0f;      // 955 全神贯注: 形态内其他技能法耗降低
  Tag transmuter_tag = Tag::None;          // 989 天山雪隐(Cold) / 972 疾空惊雷(Lightning)
  float frost_amp_pct = 0.0f;              // 990 凛冬附魔: 对冰冻/冰缓目标增伤
  float overload_speed_pct = 0.0f;         // 973 过载护盾: 雷盾期间移速/攻速
  float enchant_pen_per_intent_pct = 0.0f; // 991 意念穿透: 每层剑意元素穿透
  float enchant_pen_cap_pct = 40.0f;       // 991 穿透上限
  bool enchant_refresh_on_kill = false;    // 992 灵气反哺: 对应异常击杀刷新附魔

  bool operator==(const PhantomTranceParams &) const = default;
};

static_assert(std::is_standard_layout_v<PhantomTranceParams>);

// 数据驱动技能模板参数（纯 POD，零堆分配，供 aux_skills.json 加载与运行期拷贝）。
struct DataDrivenSkillProfile {
  DataDrivenDeliveryKind delivery_kind = DataDrivenDeliveryKind::Nova;

  float damage_mult = 1.0f;
  float flat_damage = 0.0f;
  float per_level_damage_mult = 0.0f;
  float per_level_flat_damage = 0.0f;

  float radius = 0.0f;
  float range = 0.0f;
  int count = 1;
  float spread_deg = 0.0f;
  float speed = 0.0f;
  float duration = 0.0f;
  float tick_interval = 0.0f;
  float delay = 0.0f;
  float hover_duration = 0.0f;
  float return_damage_mult = 1.0f;
  int pierce_count = 0;
  int wall_bounce_count = 0;
  int enemy_chain_bounce_count = 0;
  int chain_jumps = 0;
  float chain_range = 0.0f;
  float chain_falloff = 0.0f;
  int wave_count = 0;
  float wave_interval = 0.0f;
  float spread_radius = 0.0f;
  float orbit_radius = 0.0f;
  float angular_velocity = 0.0f;
  float turn_rate = 0.0f;

  uint8_t ailment_type = 0;
  int ailment_stacks = 0;
  float ailment_duration = 0.0f;
  uint32_t apply_status_skill_id = 0;
  int status_stacks = 0;
  float restore_hp_pct = 0.0f;
  float restore_mana_flat = 0.0f;
  float restore_barrier_flat = 0.0f;

  uint32_t vfx_id_hash = 0;
  uint32_t on_hit_skill_id = 0;
  uint32_t on_arrive_skill_id = 0;
  uint32_t on_expire_skill_id = 0;

  bool operator==(const DataDrivenSkillProfile &) const = default;
};

static_assert(std::is_standard_layout_v<DataDrivenSkillProfile>);

static_assert(std::is_trivially_copyable_v<DataDrivenSkillProfile>);

static_assert(std::is_trivially_destructible_v<DataDrivenSkillProfile>);

// 纯 POD 交付参数结构
struct BakedDeliveryParams {
  uint32_t feature_flags = 0;      // 位掩码: 如 IsBoomerang, HasApexVortex, HasSplit

  // 通用参数包 (无需堆分配的定长紧凑结构)
  // 单一事实源说明: 数量与尺寸的唯一事实源为 BakedSkillProfile 顶层既有字段 projectile_count 与 area_radius
  float speed = 300.0f;
  float range = 200.0f;
  float duration = 1.0f;
  uint8_t sub_count = 0;           // 分裂数 / 连跳数
  float sub_interval = 0.0f;       // 脉冲间隔 / 弹幕发射间隔

  // 扩展显式语义字段 (避免重载 range/speed)
  float pull_radius = 0.0f;        // 顶点牵引/引力陷阱半径 (如 232/830)
  float armor_pen = 0.0f;          // 护甲/元素穿透 (如 571)
  float bonus_crit = 0.0f;         // 额外暴击率加成 (如 552)
  float bonus_crit_damage = 0.0f;  // 额外暴击伤害加成 (如 332)

  // 技能 8 御剑·回旋专项参数: 唯一写入方为 SkillSpecializationBaker case8,
  // 唯一读取方为 BladeBoomerang 行为与 BoomerangDeliverySystem, 避免参数双源。
  float return_damage_mult = 1.0f;     // 803 回力感应: 折返阶段伤害倍率
  float bleed_chance = 0.0f;           // 811 放血: 命中施加 1 层流血的概率 [0,1]
  float crit_mult_vs_bleeding = 0.0f;  // 812 撕裂伤口: 对流血目标额外暴击伤害
  float side_angle_mult = 1.0f;        // 831 无尽刃舞: 侧刃扇形角缩放 (可降至 0.3)
  float catch_mana = 0.0f;             // 832 接剑: 接刃回蓝
  float combo_attack_speed = 0.0f;     // 833 连环劲: 接刃后下次施放攻速加成比例
  float step_extend_sec = 0.0f;        // 834 御剑接踵: 御剑步延长秒数
  float pull_radius_mult = 1.0f;       // 851 重力网: 牵引半径与刀刃命中盒缩放
  float intent_gain_chance = 0.0f;     // 852 意随剑舞: 折返命中获得剑意的概率 [0,1]
  float intent_scaling = 0.0f;         // 853 心剑合一: 每层剑意的速度/命中盒加成比例
  float giant_armor_scale = 0.0f;      // 854 巨阙: 总护甲转化基础物理伤害比例 [0,1]
  float heal_bleed_pct = 0.0f;         // 815 风眼: 该次飞行流血总伤转化治疗比例 [0,1]
  float path_width_mult = 1.0f;        // 874 元素尾迹: 元素路径宽度倍率
  float path_duration_mult = 1.0f;     // 874 元素尾迹: 元素路径持续时间倍率
  float path_pen = 0.0f;               // 875 灵根破壁: 本技能元素穿透 [0,1]
  float path_amp = 0.0f;               // 871 燎原之势: 燃烧路径受击增伤 [0,1]
  float arc_freq_mult = 1.0f;          // 873 高压电弧: 电弧触发频率倍率
  float element_shield_pct = 0.0f;     // 876 元素护体: 元素路径内绝对减伤 [0,1]

  // 技能 9 绝影绝剑专项参数（见 PhantomTranceParams）
  PhantomTranceParams trance;

  bool operator==(const BakedDeliveryParams &) const = default;
};

static_assert(std::is_standard_layout_v<BakedDeliveryParams>);

static_assert(std::is_trivially_destructible_v<BakedDeliveryParams>);

// 纯 POD 实体烘焙属性表
struct BakedSkillProfile {
  uint32_t skill_id = 0;

  // 显式烘焙成功标记：false 表示该档案不可消费（含 skillData 缺失时写入的哨兵档案）。
  // "未烘焙"判定必须以此字段为准，不得以 area_radius == 1.0f 推断——1.0f 是结构体
  // 默认值，合法烘焙结果同样可能等于该值。
  bool is_baked = false;

  int effective_level = 1;
  float effective_cooldown = 0.0f;
  float effective_mana_cost = 0.0f;
  Tag effective_tags = Tag::None;
  int projectile_count = 1;
  float area_radius = 1.0f;
  float proc_coefficient = 1.0f;
  float more_damage_mult = 1.0f;
  int effective_charges = 0;

  // 御风而行 (114): 仅当玩家处于"御剑步"状态时,近战交付获得 8%...24% 额外暴击率
  // 运行时由交付构造处检查剑步状态后才注入,不入 delivery.bonus_crit (避免无条件生效)
  float riding_wind_bonus_crit = 0.0f;

  // 烘焙后的交付参数
  BakedDeliveryParams delivery{};

  // 定长 POD 载荷数组 (Zero Heap Allocation)
  static constexpr uint8_t kMaxInjectedPayloads = 4;
  std::array<PayloadDefinition, kMaxInjectedPayloads> injected_payloads{};
  uint8_t injected_count = 0;

  bool operator==(const BakedSkillProfile &) const = default;
};

static_assert(std::is_standard_layout_v<BakedSkillProfile>);

static_assert(std::is_trivially_destructible_v<BakedSkillProfile>);

// 数据驱动交付的烘焙结果（纯 POD，字段镜像 DataDrivenSkillProfile，kind 为交付形态）。
struct BakedDataDrivenDelivery {
  DataDrivenDeliveryKind kind = DataDrivenDeliveryKind::Nova;

  float damage_mult = 1.0f;
  float flat_damage = 0.0f;
  float per_level_damage_mult = 0.0f;
  float per_level_flat_damage = 0.0f;

  float radius = 0.0f;
  float range = 0.0f;
  int count = 1;
  float spread_deg = 0.0f;
  float speed = 0.0f;
  float duration = 0.0f;
  float tick_interval = 0.0f;
  float delay = 0.0f;
  float hover_duration = 0.0f;
  float return_damage_mult = 1.0f;
  int pierce_count = 0;
  int wall_bounce_count = 0;
  int enemy_chain_bounce_count = 0;
  int chain_jumps = 0;
  float chain_range = 0.0f;
  float chain_falloff = 0.0f;
  int wave_count = 0;
  float wave_interval = 0.0f;
  float spread_radius = 0.0f;
  float orbit_radius = 0.0f;
  float angular_velocity = 0.0f;
  float turn_rate = 0.0f;

  uint8_t ailment_type = 0;
  int ailment_stacks = 0;
  float ailment_duration = 0.0f;
  uint32_t apply_status_skill_id = 0;
  int status_stacks = 0;
  float restore_hp_pct = 0.0f;
  float restore_mana_flat = 0.0f;
  float restore_barrier_flat = 0.0f;

  uint32_t vfx_id_hash = 0;
  uint32_t on_hit_skill_id = 0;
  uint32_t on_arrive_skill_id = 0;
  uint32_t on_expire_skill_id = 0;

  bool operator==(const BakedDataDrivenDelivery &) const = default;
};

static_assert(std::is_standard_layout_v<BakedDataDrivenDelivery>);

static_assert(std::is_trivially_copyable_v<BakedDataDrivenDelivery>);

static_assert(std::is_trivially_destructible_v<BakedDataDrivenDelivery>);

// 非专精数据驱动技能的烘焙档案（纯 POD，不写入 BakedSkillProfile 槽位）。
struct BakedAuxProfile {
  uint32_t skill_id = 0;
  bool is_baked = false;
  int effective_level = 1;
  float effective_cooldown = 0.0f;
  float effective_mana_cost = 0.0f;
  Tag effective_tags = Tag::None;
  float more_damage_mult = 1.0f;
  int effective_charges = 0;
  float bonus_crit = 0.0f;
  float bonus_crit_damage = 0.0f;

  BakedDataDrivenDelivery delivery{};

  bool operator==(const BakedAuxProfile &) const = default;
};

static_assert(std::is_standard_layout_v<BakedAuxProfile>);

static_assert(std::is_trivially_copyable_v<BakedAuxProfile>);

static_assert(std::is_trivially_destructible_v<BakedAuxProfile>);

// 实体级辅助技能烘焙缓存（不参与存档序列化，由 RebakeAuxProfiles 整体替换）。
struct BakedAuxProfileCache {
  static constexpr uint8_t kMaxAuxProfiles = 16;
  std::array<BakedAuxProfile, kMaxAuxProfiles> profiles{};
  uint8_t count = 0;
};

static_assert(std::is_standard_layout_v<BakedAuxProfileCache>);

static_assert(std::is_trivially_copyable_v<BakedAuxProfileCache>);

static_assert(std::is_trivially_destructible_v<BakedAuxProfileCache>);

/**
 * @brief Attached to entities (players) that can use active skills.
 */
struct ActiveSkillsComponent {
  std::array<SkillSlot, SkillConstants::MAX_SKILL_SLOTS>
      slots; // Q, W, E, R, RMB

  // Skill Specialization System (Hotkey: S)
  std::array<SpecializedSkill, SkillConstants::MAX_SKILL_SLOTS>
      specialized_slots;
  int available_talent_points = 0;

  // 纯 POD 烘焙属性表缓存 (每个槽位对应一个)
  std::array<BakedSkillProfile, SkillConstants::MAX_SKILL_SLOTS> baked_profiles{};
};

struct SkillContractRuntimeComponent {
  uint32_t version = kSkillContractRuntimeVersion;
  std::unordered_map<uint32_t, uint32_t> active_transmuter_node_by_skill;
  std::unordered_map<uint32_t, float> trigger_cooldowns;
};

struct SkillComponent {
  uint32_t skill_id = 0;
  entt::entity owner = entt::null;
  std::bitset<128>
      active_nodes; // Tracks which talent nodes are active for this instance
};

/**
 * @brief 记录本体最近一次有效施放的技能，供影分身复刻“上一个技能”。
 */
struct LastCastSkillComponent {
  uint32_t skill_id = 0;
  Vector2 target_pos = {0.0f, 0.0f};
};

/**
 * @brief Component for projectiles/entities that seek targets.
 */
struct SeekerComponent {
  entt::entity target = entt::null;
  float turn_rate = 5.0f; // Radians per second
  float range = 1000.0f;  // Maximum seeking range
  bool stop_on_arrival = false;
  float arrival_threshold = 10.0f;
};

/**
 * @brief Simple animation state for entities (players/NPCs).
 */
enum class EntityAnimState : uint8_t {
  Idle,
  Move,
  SkillWindup,
  SkillCasting,
  SkillRecovery,
  Hurt,
  Dead
};

struct AnimationStateComponent {
  EntityAnimState state = EntityAnimState::Idle;
  float state_timer = 0.0f;
};

} // namespace NoMoreDay
