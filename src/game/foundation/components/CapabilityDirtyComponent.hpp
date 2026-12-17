#pragma once

#include <cstdint>

namespace NoMoreDay {

// 显式置脏标记：装备/星盘以外的能力来源变化时由调用方添加，
// 主循环中 CapabilityAssembler::ProcessDirtyEntities 处理一次后移除。
struct CapabilityDirtyComponent {};

using CapabilityDirty = CapabilityDirtyComponent;

// 记录上一次能力装配时的装备/星盘签名，用于自动检测穿戴与星盘点亮变化。
struct CapabilitySignatureComponent {
    uint64_t signature = 0;
    bool initialized = false;
};

} // namespace NoMoreDay
