#pragma once

// 基础变换组件（零 raylib / entt / json 依赖）
// 基础变换组件
struct Position
{
  float x = 0.0f;
  float y = 0.0f;
};

struct PrevPosition
{
  float x = 0.0f;
  float y = 0.0f;
};

struct Rotation
{
  float angle = 0.0f; // In degrees
};

struct Velocity
{
  float vx = 0.0f;
  float vy = 0.0f;
};

// 半径组件
struct Radius
{
  float value = 0.0f;
};

// 脏标记组件：标记实体的变换（位置/旋转）是否发生改变，用于加速 GPU 同步
struct DirtyTransform
{
  bool isDirty = true;
};
