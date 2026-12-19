#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include "game/application/ui/UiRuntimeTypes.hpp"
#include "game/foundation/data/SkillRegistry.hpp"

#include <array>
#include <cstddef>

namespace NoMoreDay::ui {

// 技能图标缺失时的统一兜底表现：名称首个 UTF-8 字符 + 元素主色底板。
// 技能中心、技能选择菜单与热键栏（buff 图标缺省）共用同一实现，避免各端
// 重复维护字符截断与配色。
struct SkillIconFallback {
  // UTF-8 首字，最多 3 字节 + 结束符；空串表示名称不可用。
  std::array<char, 8> glyph{};
  // 元素主色底板（半透明），由技能标签推导。
  UiColor plate{0, 0, 0, 0};
};

// 有界拷贝名称首个 UTF-8 字符；不持有名称指针，可安全缓存到下一帧。
void CopyFirstUtf8Glyph(const char *name, std::array<char, 8> &out);

// 元素主色（与渲染侧元素配色一致）；无元素标签时返回中性灰。
[[nodiscard]] UiColor ElementPlateColor(Tag tags) noexcept;

// 依据技能数据生成兜底描述；glyph 为空时调用方只画底板。
[[nodiscard]] SkillIconFallback MakeSkillIconFallback(const SkillData &skill);

} // namespace NoMoreDay::ui
