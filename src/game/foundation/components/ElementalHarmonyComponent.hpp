#pragma once

#include "game/foundation/data/TagRegistry.hpp"

#include <cstdint>

namespace NoMoreDay {

// 元素谐振（3040）的施放元素记录与 5 秒增益窗口。
// 使用独立轻量组件而不是复制状态实例，避免把动态计时塞进固定容量状态槽。
struct ElementalHarmonyComponent {
    uint32_t element_bit = 0; // 按伤害池索引记录的元素位（1 << index）
    float remaining = 0.0f;
};

constexpr float kElementalHarmonyDuration = 5.0f;

// 施放技能可能同时带有多个标签（例如物理+虚空），按伤害池优先级提取本次施放元素。
[[nodiscard]] inline uint32_t
ElementalHarmonyElementBitFromTags(const Tag tags) {
    if (HasTag(tags, Tag::Fire)) {
        return 1u << 1;
    }
    if (HasTag(tags, Tag::Cold)) {
        return 1u << 2;
    }
    if (HasTag(tags, Tag::Lightning)) {
        return 1u << 3;
    }
    if (HasTag(tags, Tag::Shadow)) {
        return 1u << 4;
    }
    if (HasTag(tags, Tag::Poison)) {
        return 1u << 5;
    }
    if (HasTag(tags, Tag::Void)) {
        return 1u << 6;
    }
    if (HasTag(tags, Tag::Physical)) {
        return 1u << 0;
    }
    return 0u;
}

} // namespace NoMoreDay
