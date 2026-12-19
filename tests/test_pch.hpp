#pragma once

// 测试稳定高频依赖：STL 基础容器、doctest、EnTT、raylib 与日志；JSON 由使用点显式包含。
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

#include <doctest.h>
#include <entt/entt.hpp>
#include <raylib.h>

#include "core/logging/Logger.hpp"
