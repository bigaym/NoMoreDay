#pragma once
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/data/BladeMasteryData.hpp"
#include <array>
#include <cstdint>
#include <entt/entt.hpp>
#include <vector>

namespace NoMoreDay {

namespace SummonArchetype {
inline constexpr uint32_t SpiritSword =
    entt::hashed_string{"summon_spirit_sword"}.value();
inline constexpr uint32_t ShadowEcho =
    entt::hashed_string{"summon_shadow_echo"}.value();
inline constexpr uint32_t Unknown =
    entt::hashed_string{"summon_unknown"}.value();
} // namespace SummonArchetype

enum class SummonInheritMode : uint8_t { Snapshot, Dynamic, Mixed };

enum class SummonRole : uint8_t { Melee, Ranged, Support, Orbit };

enum class SummonCommandMode : uint8_t {
  Passive,
  Defend,
  Assist,
  Aggressive
};

enum class SpiritSwordMode : uint8_t {
  Guardian, // Attack nearest (Default)
  Elite     // Priority on high rarity
};

struct SummonComponent {
  entt::entity owner = entt::null;
  uint32_t skill_id = 0;
  uint32_t archetype_id = SummonArchetype::Unknown;
  float lifetime = 10.0f;
  float max_lifetime = 10.0f;
  uint32_t icon_id = 0;
};

struct SummonCombatProfile {
  float damage_scale = 1.0f;
  SummonInheritMode inherit_mode = SummonInheritMode::Dynamic;
  float proc_budget_per_second = 3.0f;
  float proc_budget_cap = 6.0f;
  float melee_orbit_hit_radius = 30.0f;
  float melee_orbit_base_damage = 25.0f;
  float bonus_crit = 0.0f;
  float bonus_crit_damage = 0.0f;
};

struct SummonAIProfile {
  SummonRole role = SummonRole::Orbit;
  SummonCommandMode command_mode = SummonCommandMode::Assist;
  float retarget_interval = 0.2f;
  float leash_radius = 300.0f;
};

struct SummonRuntimeState {
  entt::entity current_target = entt::null;
  float attack_cd = 0.0f;
  float retarget_timer = 0.0f;
  float proc_budget = 0.0f;
  CombatStats snapshot_stats = {};
  bool has_snapshot = false;
};

struct SummonAttributionContext {
  entt::entity owner = entt::null;
  entt::entity summon = entt::null;
  uint32_t source_skill_id = 0;
};

struct SpiritSwordTag {};

struct SpiritSwordAI {
  entt::entity target = entt::null;
  float attack_timer = 0.0f;
  float attack_interval = 1.0f;
  Vector2 orbit_offset = {0, 0};
  float orbit_angle = 0.0f;

  // State Machine
  enum class State : uint8_t {
    Idle,      // Orbiting
    Chasing,   // Flying to target (Sword Rain)
    Attacking, // Striking (Heavy Sword)
    Returning, // Returning to orbit
    MeleeOrbit // Orbiting and dealing contact damage (Talent 352)
  } state = State::Idle;

  float state_timer = 0.0f;
  Vector2 start_pos = {0, 0}; // For return lerp
};

/**
 * @brief 通用地表领域组件 (AreaFieldComponent - 纯 POD / Standard Layout)
 */
struct AreaFieldComponent {
  entt::entity owner = entt::null;     // 归属施法者 (实体消亡与属性伤害结算必须)
  uint64_t cast_id = 0;                // 战斗归因 ID
  uint32_t source_skill_id = 0;        // 技能标识 (兼容外部系统查询)
  float remaining_duration = 0.0f;
  float pulse_interval = 0.25f;
  float timer = 0.0f;
  float radius = 48.0f;
  uint8_t shape_type = 0;              // 0: 圆形, 1: 环形, 2: 旋转切割线

  // 定长 POD 载荷数组 (Zero heap allocation, Standard Layout)
  static constexpr uint8_t kMaxFieldPayloads = 4;
  std::array<PayloadDefinition, kMaxFieldPayloads> payloads{};
  uint8_t payload_count = 0;

  bool operator==(const AreaFieldComponent &) const = default;
};

static_assert(std::is_standard_layout_v<AreaFieldComponent>);

static_assert(std::is_trivially_destructible_v<AreaFieldComponent>);

// 持久场公共头：持久场交付组件共享的归属、归因与脉冲节拍元数据。
// POD / standard-layout / trivially destructible，仅作成员嵌套组合（禁止继承）。
struct PersistentFieldHeader {
  entt::entity owner = entt::null;   // 归属施法者
  float duration = 0.0f;             // 剩余时长（倒计时语义）
  float radius = 0.0f;               // 作用半径
  float tick_interval = 0.25f;       // 脉冲间隔（原 damage_interval）
  float tick_timer = 0.0f;           // 脉冲计时器（原 damage_timer）
  int linked_hit_count = 0;          // 联动命中观测计数，供测试/调试断言，无生产逻辑消费者
  bool has_linked_synergy = false;   // 通用「联动能力」标记
};

static_assert(std::is_standard_layout_v<PersistentFieldHeader>);

static_assert(std::is_trivially_destructible_v<PersistentFieldHeader>);

// 持久场标记：交付系统据此识别并跳过自管理脉冲的持久场，无需具体类型特判。
struct PersistentFieldTag {};

} // namespace NoMoreDay
