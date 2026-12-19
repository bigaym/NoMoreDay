#pragma once

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

// 稳定高频 STL：容器、字符串、并发与基础元信息。
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// 高频第三方依赖；xsimd、taskflow 与 JSON 等重型或低频头由使用点显式包含。
#include <entt/entt.hpp>
#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>
#include <spdlog/spdlog.h>

// 核心稳定工具。
#include "core/logging/Logger.hpp"
#include "core/utils/FmtBuffer.hpp"
#include "core/utils/HashUtils.hpp"
#include "core/utils/ScopedTimer.hpp"

// 引擎易变头文件不进入 PCH，避免跨层连带重编译。
