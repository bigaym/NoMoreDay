#pragma once

#include "raylib.h"

#include <cstdint>

// 渲染相关基础组件
// 视觉组件
struct ColorComponent
{
  Color color = WHITE;
};

struct SpriteComponent
{
  Texture2D texture = {0};
  float scale = 1.0f;
  int textureLayerIndex = -1; // Index in GL_TEXTURE_2D_ARRAY (-1 for none)
  // float rotation = 0.0f; // 未来扩展
  // Rectangle sourceRect = { 0 }; // 未来用于精灵图
};

// GPU 索引组件
struct GPUIndex
{
  int index = -1;
};

// 资源 ID 组件 (用于持久化纹理引用)
struct TextureIDComponent
{
  uint32_t id = 0;
};
