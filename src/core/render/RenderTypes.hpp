#pragma once
#include <cstdint>
#include <raylib.h>

namespace NoMoreDay::render::core {

// 渲染质量档位，供 Foundation 与 Engine 共享。
enum class QualityTier : uint8_t {
  Low = 0,
  Medium = 1,
  High = 2,
  Ultra = 3,
};

} // namespace NoMoreDay::render::core

namespace NoMoreDay::components {

// 光源类型与字形模板在该公共头中定义，避免 Foundation 反向包含渲染模块。
enum class LightType : uint8_t {
  PointLight = 0,
  SpotLight = 1,
  AmbientZone = 2,
  AreaLight = 3,
  LineLight = 4,
};

struct GlyphTemplate {
  Vector2 size = {0.0f, 0.0f};    // Space::World (origin-relative, scaled)
  Vector2 uvMin = {0.0f, 0.0f};   // Space::FboTexel (Top-left UV)
  Vector2 uvMax = {0.0f, 0.0f};   // Space::FboTexel (Bottom-right UV)
  Vector2 offset = {0.0f, 0.0f};  // Space::World, origin-relative (scaled)
  float advanceX = 0.0f;          // Space::World, origin-relative (scaled + spacing)
};

namespace Colors {
// Defines a color in 0xRRGGBBAA format for easy hex usage
// 使用 0xRRGGBBAA 格式定义的颜色辅助函数
constexpr Color FromHex(uint32_t hex) {
  return Color{static_cast<unsigned char>((hex >> 24) & 0xFF),
               static_cast<unsigned char>((hex >> 16) & 0xFF),
               static_cast<unsigned char>((hex >> 8) & 0xFF),
               static_cast<unsigned char>((hex) & 0xFF)};
}

// --- Rarity Colors (物品稀有度) ---

constexpr Color RARITY_COMMON = {180, 180, 180, 255}; // Common / 普通
constexpr Color RARITY_UNCOMMON = {100, 255, 100,
                                   255}; // Uncommon / 优秀 (Lime/Green)
constexpr Color RARITY_MAGIC = {60, 130, 255, 255};    // Magic / 魔法
constexpr Color RARITY_RARE = {255, 220, 0, 255};      // Rare / 稀有
constexpr Color RARITY_SET = {0, 255, 0, 255};         // Set / 套装 (Green)
constexpr Color RARITY_EPIC = {190, 60, 255, 255};     // Epic / 史诗
constexpr Color RARITY_LEGENDARY = {255, 140, 0, 255}; // Legendary / 传说
constexpr Color RARITY_MYTHIC = {255, 40, 40, 255};    // Mythic / 神话
constexpr Color RARITY_ANCIENT = {230, 0, 0, 255};     // Ancient / 远古

// --- Elemental Colors (元素属性) ---

// Fire / 火焰
constexpr Color ELEM_FIRE = {255, 80, 30, 255};
// Cold / 冰霜
constexpr Color ELEM_COLD = {80, 180, 255, 255};
// Lightning / 闪电
constexpr Color ELEM_LIGHTNING = {255, 255, 100, 255};
// Poison / 毒素
constexpr Color ELEM_POISON = {100, 255, 60, 255};
// Shadow / 暗影
constexpr Color ELEM_SHADOW = {130, 50, 200, 255};
// Void / 虚空
constexpr Color ELEM_VOID = {40, 10, 60, 255};

// --- UI & Status Colors (UI 与 状态) ---

// Health Bar / 生命值
constexpr Color UI_HEALTH = {230, 40, 40, 255};
// Mana Bar / 法力值
constexpr Color UI_MANA = {40, 100, 230, 255};
// Gold / 金币
constexpr Color UI_GOLD = {255, 215, 0, 255};
// Experience / 经验值
constexpr Color UI_XP = {100, 200, 255, 255};

// --- UI Control & Edge Colors (UI 控件与边缘) ---

// Default Border / 默认边框
constexpr Color UI_BORDER_DEFAULT = {80, 80, 90, 255};
// Hovered Border / 悬停边框
constexpr Color UI_BORDER_HOVER = {120, 120, 140, 255};
// Active or Selected Border / 激活或选中边框
constexpr Color UI_BORDER_ACTIVE = {255, 215, 0, 255};
// Disabled Border / 禁用边框
constexpr Color UI_BORDER_DISABLED = {50, 50, 55, 255};
// Danger or Error Border / 危险或错误边框
constexpr Color UI_BORDER_DANGER = {220, 60, 60, 255};
// Success Border / 成功边框
constexpr Color UI_BORDER_SUCCESS = {60, 220, 60, 255};
// Info or Hint Border / 信息或提示边框
constexpr Color UI_BORDER_INFO = {60, 160, 255, 255};
// Color for socket info in tooltips
// Color for socket info in tooltips
constexpr Color COLOR_SOCKET_INFO = {208, 239, 232, 255};

// --- Modern UI Theme Colors (Standardized) ---
// Panels
constexpr Color UI_BACKGROUND = {35, 35, 45, 180};         // Panel Background
constexpr Color UI_BORDER = {70, 70, 85, 255};             // Panel Border
constexpr Color UI_BORDER_HIGHLIGHT = {200, 170, 50, 255}; // Gold Highlight
constexpr Color UI_SLOT_BG = {25, 25, 35, 200};            // Slot Background

// Text Resources
constexpr Color TEXT_PRIMARY = {245, 245, 245, 255};
constexpr Color TEXT_SECONDARY = {180, 180, 180, 255};
constexpr Color TEXT_HIGHLIGHT = {255, 215, 0, 255};

// Buttons
constexpr Color BUTTON_NORMAL = {50, 50, 65, 255};
constexpr Color BUTTON_HOVER = {70, 70, 95, 255};
constexpr Color BUTTON_PRESS = {40, 40, 55, 255};

// Status / Feedback
constexpr Color STATUS_DANGER = {200, 50, 50, 255};  // Red/Danger
constexpr Color STATUS_SUCCESS = {50, 200, 50, 255}; // Green/Success
constexpr Color STATUS_INFO = {60, 160, 255, 255};   // Blue/Info

// --- Main Menu / Pause Menu Colors ---
constexpr Color MENU_BTN_TEXT_NORMAL = {220, 230, 225, 255};      // Silk White (帛白) - High contrast on dark background
constexpr Color MENU_BTN_TEXT_HOVER = {255, 100, 80, 255};       // Bright Cinnabar (鲜朱砂) - Interact feedback
constexpr Color MENU_BTN_TEXT_PRESS = {160, 40, 30, 255};       // Deep Cinnabar (暗朱砂) - Strong feedback

// --- Blade Ascendant Theme (剑修主题) ---

// Low opacity trail color (Very faint water/ink)
// 极淡的水墨色拖尾 (高透明度)
constexpr Color INK_TRAIL_PALE = {180, 220, 235, 40};

// Deep ink for impact/core visuals
// 深色水墨，用于打击核心或强调
constexpr Color INK_DEEP = {20, 25, 35, 220};

// Standard Blade Cyan (The energy color)
// 标准剑气天青色
constexpr Color BLADE_CYAN = {195, 248, 245, 255};

// Speed Line / Particle bright accent
// 速度线/粒子的高亮色
constexpr Color SPEED_ACCENT = {200, 255, 255, 200};

// Ink Black (#1A1A1A)
// 水墨黑 (设计规范色)
constexpr Color INK_BLACK = {26, 26, 26, 255};

// Pure White Highlight
// 纯白高光
constexpr Color BLADE_WHITE = {255, 255, 255, 255};

// Spirit Blade (Translucent blue-white for Blade Formation)
// 灵体飞剑 (半透明蓝白 - 灵剑决)
constexpr Color SPIRIT_BLADE = {200, 230, 255, 160};

// Mind Blade Core (High-bright line)
// 心剑核心 (高亮核心线 - 心剑·无影)
constexpr Color MIND_BLADE_CORE = {240, 255, 255, 255};

// Ink Silhouette (Pure black for Phantom Flash)
// 水墨残影 (纯黑墨迹 - 绝影闪)
constexpr Color INK_SILHOUETTE = {10, 10, 10, 230};

// --- Map Affix Colors (地图词缀颜色) ---


// Correcting typos for easier use
constexpr Color MAP_AFFIX_POSITIVE = {100, 255, 100, 255};
constexpr Color MAP_AFFIX_NEGATIVE = {255, 100, 100, 255};
} // namespace Colors

} // namespace NoMoreDay::components
