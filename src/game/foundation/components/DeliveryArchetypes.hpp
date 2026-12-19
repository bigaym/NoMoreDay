#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include <entt/entt.hpp>
#include <raylib.h>
#include <type_traits>
#include <cstdint>
#include "game/foundation/components/CompactEntitySet.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"

namespace NoMoreDay {

// 12 大通用交付原型枚举
// 注：当前生产侧已无读取点（A1 死代码清理删除了 BakedDeliveryParams 中登记"组合第二原型"的
// uint8_t 字段），本枚举保留作为交付原型的分类与编号；其中 ReactiveWard = 11 为 RD-16
// 明确要求保留的编号，勿删枚举位或重排编号。
enum class DeliveryArchetype : uint8_t {
  None = 0,
  DirectStrike = 1,        // 近战定向挥砍/震击
  BallisticProjectile = 2, // 直线与散射弹道
  BoomerangProjectile = 3, // 折返与悬停飞刃
  ChainBranching = 4,      // 连锁传导与弹跳
  AreaField = 5,           // 地表领域脉冲
  SkyfallImpact = 6,       // 天降打击与轰炸
  BeamChannel = 7,         // 持续引导光束/弹幕
  Mobility = 8,            // 位移突进/后撤
  OrbitingSentinel = 9,    // 环绕与浮游守护
  PhantasmClone = 10,      // 伴随残影镜像
  ReactiveWard = 11,       // 响应式反制护盾
  StickyDetonation = 12    // 附着印记延迟殉爆
};

// ============================================================================
// 原型 1: 近战定向挥砍与震击 (DirectStrikeDelivery)
// ============================================================================
enum class StrikeShape : uint8_t {
  Sector = 0,
  Box = 1,
  Radial = 2
};

struct DirectStrikeComponent {
  entt::entity owner = entt::null;
  uint64_t cast_id = 0;
  uint32_t skill_id = 0;
  StrikeShape shape = StrikeShape::Sector;
  float radius = 40.0f;
  float sector_angle = 120.0f;
  Vector2 box_extents{20.0f, 60.0f};
  float lifetime = 0.1f;
  float timer = 0.0f;
  bool hit_once = true;
  CompactEntitySet<8> hit_entities{};
  // 伤害有效载荷（more 倍率 / 元素 tags / 暴击修正），由生成方填充并交由
  // ProjectileSystem 的 DirectStrike 处理直接消费，避免遗留未读取的战斗快照。
  bool has_payload = false;
  DamagePayloadContext payload_context{};
  // 数据驱动交付扩展：命中后施加异常与到期派生施法。
  uint8_t ailment_type = 0;
  int ailment_stacks = 0;
  float ailment_duration = 0.0f;
  float ailment_magnitude = 0.0f;
  uint32_t on_expire_skill_id = 0;
  // 数据驱动 Nova 到达目标点后派生施法（如熔岩火柱派生燃烧地表）。
  uint32_t on_arrive_skill_id = 0;
  // 命中每个敌对目标时派生的复合子技能（0 表示未配置）。
  uint32_t on_hit_skill_id = 0;
  uint8_t trigger_depth = 0;
};
static_assert(std::is_standard_layout_v<DirectStrikeComponent>);
static_assert(std::is_trivially_destructible_v<DirectStrikeComponent>);

// ============================================================================
// 原型 3: 折返与悬停回旋物 (BoomerangProjectileDelivery)
// ============================================================================
enum class BoomerangPhase : uint8_t {
  Outward = 0,
  HoverApex = 1,
  Returning = 2
};

struct BoomerangComponent {
  entt::entity owner = entt::null;
  uint64_t cast_id = 0;
  uint32_t skill_id = 0;
  BoomerangPhase phase = BoomerangPhase::Outward;
  float max_distance = 300.0f;
  float hover_duration = 0.3f;
  float hover_timer = 0.0f;
  float pull_radius = 0.0f;    // 顶点黑洞牵引半径
  float pull_strength = 0.0f;  // 顶点牵引力度
  bool catch_by_owner = true;  // 接剑回调触发
  Vector2 apex_position{0.0f, 0.0f};

  // 飞行与回程参数
  float returnTimer = 0.5f;
  float returnSpeed = 0.0f;
  entt::entity returnTarget = entt::null;
  float returning_damage_mult = 1.0f; // 折返阶段伤害系数 (技能2 Node 230/231; 技能8 Node 803)
  bool stun_on_apex_end = false;      // 顶点黑洞消散时击晕 (技能2 Node 233)
  bool apex_on_first_hit = false;     // 首次碰撞目标时立即就地产生黑洞并停驻 (技能2 Node 232)

  // 技能 8 御剑·回旋运行时状态
  float bleed_damage_pool = 0.0f;        // 815 风眼: 该次飞行施加的流血伤害累计
  bool returning_kill_occurred = false;  // 835 回旋游步: 折返阶段是否击杀过目标
  float path_spawn_timer = 0.0f;         // 元素路径生成节流计时 (870/872)

  // 元素路径运行时参数: Tag::None 表示不生成路径; 由 Baker/行为层写入, 交付系统按段生成
  Tag element_path_tag = Tag::None;   // 870 火 / 872 雷
  float path_width_mult = 1.0f;       // 874 元素尾迹
  float path_duration_mult = 1.0f;    // 874 元素尾迹
  float path_amp = 0.0f;              // 871 燎原之势
  float path_pen = 0.0f;              // 875 灵根破壁
  float arc_freq_mult = 1.0f;         // 873 高压电弧

  // 接刃系参数 (832/833/834/815/835/851/853), 由行为层 Spawn 时写入, 交付系统接刃时消费
  float catch_mana = 0.0f;            // 832 接剑
  float combo_attack_speed = 0.0f;    // 833 连环劲
  float step_extend_sec = 0.0f;       // 834 御剑接踵
  float heal_bleed_pct = 0.0f;        // 815 风眼
  float pull_radius_mult = 1.0f;      // 851 重力网
  float side_angle_mult = 1.0f;       // 831 无尽刃舞
};
static_assert(std::is_standard_layout_v<BoomerangComponent>);
static_assert(std::is_trivially_destructible_v<BoomerangComponent>);

// ============================================================================
// 原型 4: 连锁与传导跳跃 (ChainBranchingDelivery)
// ============================================================================
struct ChainBranchComponent {
  entt::entity owner = entt::null;
  uint64_t cast_id = 0;
  uint32_t skill_id = 0;
  uint8_t remaining_chains = 3;
  float search_radius = 200.0f;
  float damage_falloff = 0.1f;
  entt::entity current_target = entt::null;
  CompactEntitySet<8> visited_targets{};
  // 数据驱动交付扩展：未烘焙旧档案时的伤害倍率/元素标签/异常参数。
  float more_damage_mult = 1.0f;
  Tag effective_tags = Tag::None;
  uint8_t ailment_type = 0;
  int ailment_stacks = 0;
  float ailment_duration = 0.0f;
  float ailment_magnitude = 0.0f;
  // 命中每跳目标时派生的复合子技能（0 表示未配置）。
  uint32_t on_hit_skill_id = 0;
  // 引发本次连锁的父层触发深度；派发钩子时传 trigger_depth + 1。
  uint8_t trigger_depth = 0;
  // 独立链式载体（无角色/战斗身份）在连锁结束或打断时由系统延迟销毁，防止实体泄漏；
  // 若该组件附着在实体本体上，生成方可置 false 仅移除组件。
  bool destroy_carrier_on_finish = true;
};
static_assert(std::is_standard_layout_v<ChainBranchComponent>);
static_assert(std::is_trivially_destructible_v<ChainBranchComponent>);

// ============================================================================
// 原型 6: 天降打击与流星轰击 (SkyfallImpactDelivery)
// ============================================================================
struct SkyfallImpactComponent {
  entt::entity owner = entt::null;
  uint64_t cast_id = 0;
  uint32_t skill_id = 0;
  Vector2 target_center{0.0f, 0.0f};
  float delay_before_impact = 0.4f;
  float impact_radius = 80.0f;
  uint8_t wave_count = 1;
  float wave_interval = 0.1f;
  float spread_radius = 0.0f;
  uint32_t leave_field_skill_id = 0;
  uint8_t trigger_depth = 0;
  float timer = 0.0f;
  uint8_t waves_spawned = 0;
  // 数据驱动交付扩展：命中后施加异常与落地派生施法。
  uint8_t ailment_type = 0;
  int ailment_stacks = 0;
  float ailment_duration = 0.0f;
  float ailment_magnitude = 0.0f;
  uint32_t on_arrive_skill_id = 0;
  // 命中每波目标时派生的复合子技能（0 表示未配置）。
  uint32_t on_hit_skill_id = 0;
};
static_assert(std::is_standard_layout_v<SkyfallImpactComponent>);
static_assert(std::is_trivially_destructible_v<SkyfallImpactComponent>);

// ============================================================================
// 原型 7: 持续引导光束与弹幕流 (BeamChannelDelivery)
// ============================================================================
enum class BeamChannelMode : uint8_t {
  ContinuousLaser = 0,
  BarrageEmitter = 1
};

struct BeamChannelComponent {
  entt::entity owner = entt::null;
  uint64_t cast_id = 0;
  uint32_t skill_id = 0;
  BeamChannelMode mode = BeamChannelMode::ContinuousLaser;
  float max_channel_time = 5.0f;
  float current_channel_time = 0.0f;
  float tick_interval = 0.2f;
  float tick_timer = 0.0f;
  float turn_rate = 360.0f;               // 转向角速度限制
  bool aim_assist = false;                // 索敌吸附锁定
  uint32_t finisher_trigger_skill_id = 0; // 引导结束衍生技 (如天剑降世)
  Vector2 target_pos{0.0f, 0.0f};
  bool is_empowered = false;
  float bonus_damage_mult = 1.0f;
  float channel_timer = 0.0f;     // 技能7 输入保活窗口（按住时刷新，松手归零即结束；技能5 不使用，仅由 max_channel_time 收尾）
  Tag conversion_tag = Tag::None; // 元素转质标签（原引导组件字段，交付层唯一权威）
  float bonus_crit_chance = 0.0f; // 引导附加暴击率（原引导组件字段）
  float bonus_armor_pen = 0.0f;   // 引导附加护甲穿透（原引导组件字段）

  // 技能7 (心剑·无影) 交付层运行时状态：POD，由本系统独占读写
  bool interrupt_requested = false;        // 734 神游脱战：输入层登记打断请求
  Vector2 interrupt_target{0.0f, 0.0f};    // 734 瞬移方向目标点
  float charge_timer = 0.0f;               // 710/711 叠层计时
  uint8_t charge_stacks = 0;               // 710/711 当前蓄积层数
  float pillar_timer = 0.0f;               // 772 落雷计时
  float intent_timer = 0.0f;               // 753 剑意消耗计时
  int intent_stacks = 0;                   // 753 本次引导已消耗剑意层数
  float shard_timer = 0.0f;                // 770 冰片生成计时
  // 数据驱动交付扩展：通用激光命中标签/异常参数/作用半径。
  Tag damage_tags = Tag::None;
  uint8_t ailment_type = 0;
  int ailment_stacks = 0;
  float ailment_duration = 0.0f;
  float ailment_magnitude = 0.0f;
  float damage_radius = 60.0f;
  // 命中目标时派生的复合子技能（0 表示未配置）与父层触发深度。
  uint32_t on_hit_skill_id = 0;
  uint8_t trigger_depth = 0;
  // 引导周期计数：每次固定 tick 结算自增，用作 OnChannelTick 的跳数。
  uint32_t tick_index = 0;
};
static_assert(std::is_standard_layout_v<BeamChannelComponent>);
static_assert(std::is_trivially_destructible_v<BeamChannelComponent>);

// ============================================================================
// 技能7 神雷天罡 (772): 落雷遗留的感电区域，由交付层自管理脉冲
// ============================================================================
struct ShockFieldComponent {
  entt::entity owner = entt::null;
  uint32_t skill_id = 7;
  Vector2 center{0.0f, 0.0f};
  float radius = 60.0f;
  float remaining = 2.0f;
  float tick_interval = 0.5f;
  float tick_timer = 0.0f;
  float damage = 0.0f;
};
static_assert(std::is_standard_layout_v<ShockFieldComponent>);
static_assert(std::is_trivially_destructible_v<ShockFieldComponent>);

// ============================================================================
// 原型 8: 位移冲刺与机动闪避 (MobilityDelivery)
// ============================================================================
enum class MobilityType : uint8_t {
  Dash = 0,
  Blink = 1,
  Leap = 2
};

struct MobilityComponent {
  entt::entity target_entity = entt::null;
  MobilityType type = MobilityType::Dash;
  Vector2 direction{0.0f, 0.0f};
  float speed = 500.0f;
  float duration = 0.3f;
  float timer = 0.0f;
  bool has_invulnerability = false;
  bool leaves_motion_trail = true;
  uint32_t spawn_clone_node = 0;
  entt::entity owner = entt::null;
  uint32_t skill_id = 0;
  uint64_t cast_id = 0;
};
static_assert(std::is_standard_layout_v<MobilityComponent>);
static_assert(std::is_trivially_destructible_v<MobilityComponent>);

// ============================================================================
// 原型 9: 环绕守护与浮游伴身物 (OrbitingSentinelDelivery)
// ============================================================================
struct OrbitingSentinelComponent {
  entt::entity anchor_entity = entt::null;
  uint32_t skill_id = 0;
  uint8_t count = 3;
  float orbit_radius = 60.0f;
  float current_angle = 0.0f;
  float angular_velocity = 180.0f;
  float attack_scan_radius = 0.0f;
  float attack_interval = 1.0f;
  float attack_timer = 0.0f;
  uint64_t cast_id = 0;
  float damage_mult = 1.0f;
  // 数据驱动交付扩展：哨兵命中标签/异常参数。
  Tag damage_tags = Tag::None;
  uint8_t ailment_type = 0;
  int ailment_stacks = 0;
  float ailment_duration = 0.0f;
  float ailment_magnitude = 0.0f;
  // 数据驱动交付扩展：哨兵群组持续时间（<=0 表示不限期，兼容旧行为）。
  float duration = 0.0f;
  // 运行时倒计时；<0 表示尚未按 duration 初始化。
  float remaining_duration = -1.0f;
  // 命中目标时派生的复合子技能（0 表示未配置）与父层触发深度。
  uint32_t on_hit_skill_id = 0;
  uint8_t trigger_depth = 0;
};
static_assert(std::is_standard_layout_v<OrbitingSentinelComponent>);
static_assert(std::is_trivially_destructible_v<OrbitingSentinelComponent>);

// ============================================================================
// 原型 10: 伴随残影与幻象动作镜像 (PhantasmCloneDelivery)
// ============================================================================
struct PhantasmCloneComponent {
  entt::entity creator = entt::null;
  uint32_t skill_id = 0;
  float delay_before_cast = 0.2f;
  float lifetime = 1.5f;
  float damage_scale = 0.5f;
  float timer = 0.0f;
  bool has_cast = false;
  SkillSnapshot snapshot{};
};
static_assert(std::is_standard_layout_v<PhantasmCloneComponent>);
static_assert(std::is_trivially_destructible_v<PhantasmCloneComponent>);

// ============================================================================
// 原型 12: 附着印记与延迟殉爆 (StickyDetonationDelivery)
// ============================================================================
struct StickyDetonationComponent {
  entt::entity attacker = entt::null;
  uint32_t source_skill_id = 0;
  uint8_t current_stacks = 1;
  uint8_t max_stacks = 5;
  float timer = 4.0f;
  float explode_radius = 80.0f;
  bool explode_on_death = true;
  bool explode_on_max_stacks = false;
};
static_assert(std::is_standard_layout_v<StickyDetonationComponent>);
static_assert(std::is_trivially_destructible_v<StickyDetonationComponent>);

// ============================================================================
// 消耗剑意施放标记 (技能2 节点251/255 联动)
// ============================================================================
// 标识投射物源自「消耗剑意的裂空斩」施放 (251 剑意爆发达到门槛并实际消耗时打标)。
// DoHit 命中处理仅对带此标记的投射物执行 255 意念回流 roll；
// 普通施放 (未消耗剑意) 与 254 回响斩衍生波不带标记，避免凭空回剑意。
// 注：253 湮灭波的无视抗性标志已收敛为 Projectile::ignore_resist 布尔字段，
// 旧的 ProjectileIgnoreResist 独立组件随之移除，避免双份事实来源。
struct IntentConsumedCastTag {};
static_assert(std::is_standard_layout_v<IntentConsumedCastTag>);
static_assert(std::is_trivially_destructible_v<IntentConsumedCastTag>);

} // namespace NoMoreDay
