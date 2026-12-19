#pragma once

#include <cstdint>

namespace NoMoreDay {

// 动态修正运行时查询结果，供底层属性管道读取而无需直接依赖 Modifier 系统。
struct ModifierWatchData {
  uint32_t condition_flags = 0;
  float condition_threshold = 0.0f;
};

// 上层系统提供的只读查询函数；返回 false 表示记录不存在或查询不可用。
using ModifierWatchProviderFn = bool (*)(uint32_t record_id,
                                         ModifierWatchData &out);

// 注册/清空运行时查询提供者；仅允许在初始化阶段显式调用。
bool RegisterModifierWatchProvider(ModifierWatchProviderFn provider);
void ClearModifierWatchProvider();

// 未注册或查询失败时返回 false，由调用方回落至默认阈值。
bool QueryModifierWatchData(uint32_t record_id, ModifierWatchData &out);

// 由 Modifier 系统实现并注册的显式入口。
void RegisterModifierRuntimeWatchHooks();

} // namespace NoMoreDay
