#pragma once

#include <cstdint>

// 玩法基础组件
// 存储实体的原始输入状态
struct InputComponent
{
  float moveX = 0.0f; // -1.0 到 1.0
  float moveY = 0.0f; // -1.0 到 1.0
  bool attack = false;
  bool dash = false;
};

// 战斗属性
struct HealthComponent
{
  float current = 0.0f;
  float max = 0.0f;
};

// 生命值阈值事件的迟滞状态：记录当前是否已处于低血/满血区间，
// 组件级持久化可避免每帧重建导致的边沿重复发射。
struct HealthEdgeStateComponent
{
  bool low_health_active = false;  // 已触发低血且尚未回到复位线
  bool full_health_active = false; // 已触发满血且尚未跌回复位线
};

struct MovementAccumulator
{
  float distance = 0.0f;
  float threshold = 100.0f; // Default trigger every 100 distance (approx 1
                            // meter if scale 1:100)
};

// 视野组件
struct VisionComponent
{
  float radius = 0.0f;
};

// 简单的近战武器定义
struct WeaponComponent
{
  float damage = 0.0f;
  float range = 0.0f;     // 攻击半径
  float cooldown = 0.0f;  // 两次攻击之间的秒数
  float knockback = 0.0f; // 施加到目标的击退力

  // 内部状态
  float cooldownTimer = 0.0f; // 0.0f 表示就绪
};

// 掉落组件

struct GoldComponent
{
  uint32_t amount = 0;
};

enum class ColliderType : uint8_t
{
  Dynamic,
  Static,
  Trigger
};
struct ColliderComponent
{
  float width = 0.0f;
  float height = 0.0f;
  ColliderType type = ColliderType::Dynamic;
  uint8_t layer = 1;
  uint8_t mask = 1;
};

// 护盾运行时状态组件 (Hybrid Barrier: ES + Ward)
// 护盾值存储在 CombatStats.barrier 中，此组件仅存储运行时状态
struct BarrierComponent
{
  float last_damage_time = 0.0f; // 上次受击时间戳（用于判断回复延迟）
  float timed_remaining = 0.0f;  // 限时护盾剩余时间（秒，0 表示无时限）
  float timed_amount = 0.0f;     // 限时护盾剩余可到期扣除的总量
};
