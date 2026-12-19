#include "game/foundation/data/TagRegistry.hpp"
#include "game/application/ui/SkillIconFallback.hpp"

namespace NoMoreDay::ui {

void CopyFirstUtf8Glyph(const char *name, std::array<char, 8> &out) {
  out.fill('\0');
  if (name == nullptr || name[0] == '\0') {
    return;
  }
  const auto lead = static_cast<unsigned char>(name[0]);
  std::size_t glyph_len = 1;
  if ((lead & 0xE0u) == 0xC0u) {
    glyph_len = 2;
  } else if ((lead & 0xF0u) == 0xE0u) {
    glyph_len = 3;
  } else if ((lead & 0xF8u) == 0xF0u) {
    glyph_len = 4;
  }
  for (std::size_t i = 0;
       i < glyph_len && name[i] != '\0' && i + 1 < out.size(); ++i) {
    out[i] = name[i];
  }
}

UiColor ElementPlateColor(Tag tags) noexcept {
  // 与渲染侧元素配色保持一致（GPUSkillEffectSystem 的 ResolveElementColor），
  // 底板统一降低不透明度，避免盖过图标层。
  if (HasTag(tags, Tag::Fire)) {
    return UiColor{255, 120, 40, 205};
  }
  if (HasTag(tags, Tag::Cold)) {
    return UiColor{120, 210, 255, 205};
  }
  if (HasTag(tags, Tag::Lightning)) {
    return UiColor{250, 245, 130, 205};
  }
  if (HasTag(tags, Tag::Void)) {
    return UiColor{175, 95, 255, 205};
  }
  if (HasTag(tags, Tag::Physical)) {
    return UiColor{200, 200, 200, 205};
  }
  return UiColor{120, 120, 130, 205};
}

SkillIconFallback MakeSkillIconFallback(const SkillData &skill) {
  SkillIconFallback iconPlate;
  CopyFirstUtf8Glyph(skill.name_key.c_str(), iconPlate.glyph);
  iconPlate.plate = ElementPlateColor(skill.tags);
  return iconPlate;
}

} // namespace NoMoreDay::ui
