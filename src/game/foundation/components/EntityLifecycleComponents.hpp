#pragma once

#include <cstdint>
#include <entt/entt.hpp>

// 实体生命周期与标签组件
// 用于标识玩家实体的标签
struct PlayerTag{};

// 穿透/相位标签：临时忽略体积碰撞与地图碰撞
struct PhaseTag {};

// 刚被击杀实体的标签组件

struct KilledTag
{
  entt::entity killer = entt::null;
};

struct XPProcessedTag{}; // Marks that XP has been awarded for this entity

// 持久化标签：跨关卡保留 (如：玩家、核心UI)
struct PersistentTag{};

// 本地关卡标签：切换关卡时销毁 (如：敌人、掉落物、投射物)
struct LocalLevelTag{};

// 定义 IDComponent (用于持久化唯一标识)
struct IDComponent
{
  uint64_t uuid = 0;
};

// 延迟销毁组件
struct DelayedDestroyComponent
{
  float timer = 0.0f;
};

// 休眠标签：标记实体处于休眠状态，跳过 AI 和 Physics 更新
struct DormantTag{};

// LootTag: 用于标记掉落物（物品或金币），优化空间查询
struct LootTag {};
