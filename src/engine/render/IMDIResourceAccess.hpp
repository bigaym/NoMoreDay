#pragma once

#include <cstdint>
#include <string>
#include "raylib.h"

namespace NoMoreDay::render {

// MDI 渲染器所需的最小资源访问接口。
// RenderCore 只依赖此接口，ResourceManager 在上层提供具体实现，
// 从而消除 RenderCore 对 Resource 子模块的反向依赖。
class IMDIResourceAccess {
public:
  virtual ~IMDIResourceAccess() = default;
  virtual Shader loadShader(std::uint32_t id, const std::string &vsPath,
                            const std::string &fsPath) = 0;
  virtual Shader loadComputeShader(std::uint32_t id,
                                   const std::string &path) = 0;
  virtual unsigned int getEntityTextureArray() const = 0;
};

} // namespace NoMoreDay::render
