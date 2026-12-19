#pragma once

#include "raylib.h"

namespace NoMoreDay::render {

// 渲染通道读取粒子发射快照的只读视图。
// Passes 仅通过该接口请求快照，不直接依赖 Systems 中的 GPUParticleSystem。
class IParticleEmissionView {
public:
  virtual ~IParticleEmissionView() = default;
  virtual bool RenderEmissionSnapshot(const Camera2D &camera,
                                      unsigned int outputFramebuffer,
                                      unsigned int restoreFramebuffer, int width,
                                      int height) = 0;
};

} // namespace NoMoreDay::render
