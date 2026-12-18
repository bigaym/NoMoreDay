#include "game/application/ui/UISkillShopController.hpp"

#include "core/logging/Logger.hpp"
#include "game/application/ui/GameUiHost.hpp"
#include "game/application/ui/UICommon.hpp"
#include "game/application/ui/UIRenderer.hpp"
#include "game/application/ui/UISystem.hpp"
#include "game/application/ui/UiResourceIds.hpp"

#include "raylib.h"

#include <algorithm>
#include <cstdio>

namespace NoMoreDay::ui {

namespace {

constexpr UiId kSkillShopRootNode =
    static_cast<UiId>(entt::hashed_string("ui_skill_shop_panel").value());

// 面板几何：2 列 × 5 行展示 10 个卷轴条目。
inline constexpr float kPanelW = 640.0f;
inline constexpr float kPanelH = 560.0f;
inline constexpr float kHeaderHeight = 60.0f;
inline constexpr float kCloseSize = 28.0f;
inline constexpr float kGridGapX = 10.0f;
inline constexpr float kGridGapY = 8.0f;
inline constexpr int kColumns = 2;
inline constexpr float kCellW = 290.0f;
inline constexpr float kCellH = 86.0f;

constexpr UiColor kWhiteTint{255, 255, 255, 255};
constexpr UiColor kAffordableColor{120, 220, 120, 255};
constexpr UiColor kUnaffordableColor{230, 100, 100, 255};
constexpr UiColor kOwnedColor{170, 170, 170, 255};

[[nodiscard]] UiColor Faded(const UiColor& color, float alpha) noexcept {
  const std::uint8_t a = static_cast<std::uint8_t>(
      static_cast<float>(color.a) * std::clamp(alpha, 0.0f, 1.0f));
  return {color.r, color.g, color.b, a};
}

[[nodiscard]] UiColor ToUiColor(const Color& color) noexcept {
  return {color.r, color.g, color.b, color.a};
}

} // namespace

UISkillShopController::UISkillShopController(UiRuntime& runtime,
                                             GameUiHost* uiHost)
    : m_runtime(runtime), m_uiHost(uiHost) {
  UiNodeDesc desc;
  desc.id = kSkillShopRootNode;
  desc.parent = kRootUiId;
  desc.layout.kind = UiLayoutKind::Overlay;
  desc.layout.width = UiLength::Fraction(1.0f);
  desc.layout.height = UiLength::Fraction(1.0f);
  desc.layout.horizontalAlignment = UiAlignment::Start;
  desc.layout.verticalAlignment = UiAlignment::Start;
  desc.visible = true;
  // 交互由控制器 Update 阶段显式命中测试，声明式节点不拦截指针。
  desc.hitTestVisible = false;
  desc.capturePointer = false;
  desc.focusable = false;
  desc.captureKeyboard = false;
  desc.acceptsText = false;
  desc.modal = false;
  desc.zIndex = static_cast<std::int32_t>(UiDrawLayer::Panels);
  desc.customPainter = kInvalidUiResourceId;

  if (m_runtime.CreateNode(desc)) {
    m_rootNodeId = desc.id;
  }
}

void UISkillShopController::EnterGameplay() {
  m_visible = false;
  m_alpha = 0.0f;
  m_hoveredEntry = -1;
  m_closeHovered = false;
  m_inGameplay = true;
  SetNodeVisible(true);
}

void UISkillShopController::LeaveGameplay() {
  m_visible = false;
  m_alpha = 0.0f;
  m_hoveredEntry = -1;
  m_closeHovered = false;
  m_inGameplay = false;
  SetNodeVisible(false);
}

void UISkillShopController::Open() {
  m_visible = true;
  m_hoveredEntry = -1;
  m_closeHovered = false;
  SetNodeVisible(true);
}

void UISkillShopController::Close() {
  m_visible = false;
  m_hoveredEntry = -1;
  m_closeHovered = false;
}

void UISkillShopController::Toggle() {
  if (m_visible) {
    Close();
  } else {
    Open();
  }
}

UISkillShopController::Layout
UISkillShopController::ComputeLayout() const noexcept {
  Layout layout;
  layout.panelX = (UI_REF_WIDTH - kPanelW) * 0.5f;
  layout.panelY = (UI_REF_HEIGHT - kPanelH) * 0.5f;
  layout.panelW = kPanelW;
  layout.panelH = kPanelH;
  layout.gridX = layout.panelX + 20.0f;
  layout.gridY = layout.panelY + kHeaderHeight + 12.0f;
  return layout;
}

UiRect UISkillShopController::EntryRect(const Layout& layout,
                                        int index) noexcept {
  const int column = index % kColumns;
  const int row = index / kColumns;
  const float x =
      layout.gridX + static_cast<float>(column) * (kCellW + kGridGapX);
  const float y =
      layout.gridY + static_cast<float>(row) * (kCellH + kGridGapY);
  return {{x, y}, {kCellW, kCellH}};
}

void UISkillShopController::Update(const GameUiSnapshot& snapshot,
                                   const UiInputFrame& input) {
  const float target = m_visible ? 1.0f : 0.0f;
  if (m_alpha < target) {
    m_alpha = std::min(target, m_alpha + 6.0f * input.deltaSeconds);
  } else if (m_alpha > target) {
    m_alpha = std::max(target, m_alpha - 6.0f * input.deltaSeconds);
  }

  // 交互提示在面板关闭时淡入，与面板互斥。
  const float hintTarget =
      (m_showInteractHint && !m_visible) ? 1.0f : 0.0f;
  if (m_hintAlpha < hintTarget) {
    m_hintAlpha = std::min(hintTarget, m_hintAlpha + 6.0f * input.deltaSeconds);
  } else if (m_hintAlpha > hintTarget) {
    m_hintAlpha = std::max(hintTarget, m_hintAlpha - 6.0f * input.deltaSeconds);
  }

  if (!m_visible) {
    if (m_rootNodeId != kInvalidUiId) {
      (void)m_runtime.SetNodeVisible(m_rootNodeId, false);
    }
    return;
  }
  if (m_rootNodeId != kInvalidUiId) {
    (void)m_runtime.SetNodeVisible(m_rootNodeId, true);
  }
  if (!m_inGameplay) {
    return;
  }
  const bool allowInput =
      m_uiHost == nullptr || !m_uiHost->IsModalInputCaptured();
  if (!allowInput) {
    return;
  }

  const Layout layout = ComputeLayout();
  const UiVec2 mouse = input.pointer.logicalPosition;
  const UiRect panelRect{{layout.panelX, layout.panelY},
                         {layout.panelW, layout.panelH}};
  if (panelRect.Contains(mouse) && m_uiHost != nullptr) {
    m_uiHost->SetMouseOverUI(true);
  }

  // 关闭按钮。
  const UiRect closeRect{{layout.panelX + layout.panelW - kCloseSize - 14.0f,
                          layout.panelY + 14.0f},
                         {kCloseSize, kCloseSize}};
  m_closeHovered = closeRect.Contains(mouse);
  if (m_closeHovered && input.pointer.pressed) {
    Close();
    GameUiIntent intent;
    intent.sourceNode = m_rootNodeId;
    intent.kind = GameUiIntentKind::CloseSkillShop;
    EnqueueIntent(std::move(intent));
    return;
  }

  // 卷轴条目：点击未拥有条目发起购买意图（金币不足由处理器复核并回报提示）。
  m_hoveredEntry = -1;
  const auto& entries = snapshot.skillShop.entries;
  for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
    const UiRect cell = EntryRect(layout, i);
    if (!cell.Contains(mouse)) {
      continue;
    }
    m_hoveredEntry = i;
    const GameUiSkillShopEntryView& entry =
        entries[static_cast<std::size_t>(i)];
    if (input.pointer.pressed && !entry.owned) {
      GameUiIntent intent;
      intent.sourceNode = m_rootNodeId;
      intent.kind = GameUiIntentKind::PurchaseSkillScroll;
      intent.payload.skillId = entry.skillId;
      EnqueueIntent(std::move(intent));
    }
    break;
  }
}

void UISkillShopController::Paint(UiDrawList& drawList,
                                  const UiViewport& viewport,
                                  const GameUiSnapshot& snapshot) const {
  (void)viewport;
  if (!m_inGameplay || m_rootNodeId == kInvalidUiId) {
    return;
  }
  if (m_hintAlpha > 0.001f && !m_visible) {
    const UiColor hintColor =
        ToUiColor(UIRenderer::GetTheme().textHighlight);
    drawList.Text(UiDrawLayer::Hud, m_rootNodeId,
                  "按 E 与技能训练师对话",
                  {UI_REF_WIDTH * 0.5f - 96.0f, UI_REF_HEIGHT - 148.0f},
                  18.0f, Faded(hintColor, m_hintAlpha),
                  kGlobalFontResourceId);
  }
  if (!m_visible || m_alpha <= 0.001f) {
    return;
  }
  const float alpha = m_alpha;
  const Layout layout = ComputeLayout();
  const UiDrawLayer layer = UiDrawLayer::Panels;
  const UiId node = m_rootNodeId;

  const UiColor themeBg = ToUiColor(UIRenderer::GetTheme().panelBackground);
  const UiColor themeBorder = ToUiColor(UIRenderer::GetTheme().panelBorder);
  const UiColor themeText = ToUiColor(UIRenderer::GetTheme().textPrimary);
  const UiColor themeTextSecondary =
      ToUiColor(UIRenderer::GetTheme().textSecondary);
  const UiColor themeHighlight =
      ToUiColor(UIRenderer::GetTheme().textHighlight);
  const UiColor themeSlot = ToUiColor(UIRenderer::GetTheme().slotBackground);
  const UiColor themeBtn = ToUiColor(UIRenderer::GetTheme().buttonNormal);
  const UiColor themeBtnHover = ToUiColor(UIRenderer::GetTheme().buttonHover);
  const UiColor themeBorderHighlight =
      ToUiColor(UIRenderer::GetTheme().panelBorderHighlight);

  // 背景与边框。
  drawList.FillRect(layer, node,
                    {{layout.panelX, layout.panelY},
                     {layout.panelW, layout.panelH}},
                    Faded(themeBg, alpha));
  drawList.StrokeRect(layer, node,
                      {{layout.panelX, layout.panelY},
                       {layout.panelW, layout.panelH}},
                      Faded(themeBorder, alpha), 1.0f);

  // 标题与金币。
  drawList.Text(layer, node, "技能训练师 · 卷轴商店",
                {layout.panelX + 20.0f, layout.panelY + 16.0f}, 26.0f,
                Faded(themeHighlight, alpha), kGlobalFontResourceId);
  char goldText[64];
  std::snprintf(goldText, sizeof(goldText), "金币: %d",
                snapshot.skillShop.gold);
  drawList.Text(layer, node, goldText,
                {layout.panelX + layout.panelW - 220.0f,
                 layout.panelY + 22.0f},
                20.0f, Faded(themeHighlight, alpha), kGlobalFontResourceId);

  // 关闭按钮。
  const UiRect closeRect{{layout.panelX + layout.panelW - kCloseSize - 14.0f,
                          layout.panelY + 14.0f},
                         {kCloseSize, kCloseSize}};
  drawList.FillRect(layer, node, closeRect,
                    Faded(m_closeHovered ? themeBtnHover : themeBtn, alpha));
  drawList.StrokeRect(layer, node, closeRect, Faded(themeBorder, alpha), 1.0f);
  drawList.Text(layer, node, "x",
                {closeRect.origin.x + 7.0f, closeRect.origin.y + 4.0f}, 20.0f,
                Faded(themeTextSecondary, alpha), kGlobalFontResourceId);

  // 卷轴条目。
  const auto& entries = snapshot.skillShop.entries;
  for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
    const GameUiSkillShopEntryView& entry =
        entries[static_cast<std::size_t>(i)];
    const UiRect cell = EntryRect(layout, i);
    const bool hovered = (m_hoveredEntry == i);
    UiColor bg = themeSlot;
    if (entry.owned) {
      bg = themeBtn;
    } else if (hovered) {
      bg = themeBtnHover;
    }
    const float entryAlpha = entry.owned ? alpha * 0.75f : alpha;
    drawList.FillRect(layer, node, cell, Faded(bg, entryAlpha));
    drawList.StrokeRect(layer, node, cell,
                        Faded(hovered && !entry.owned ? themeBorderHighlight
                                                      : themeBorder,
                              entryAlpha),
                        hovered ? 2.0f : 1.0f);

    drawList.Text(layer, node, entry.name.data(),
                  {cell.origin.x + 10.0f, cell.origin.y + 8.0f}, 20.0f,
                  Faded(themeText, entryAlpha), kGlobalFontResourceId);

    char priceText[64];
    std::snprintf(priceText, sizeof(priceText), "价格: %d 金币", entry.price);
    drawList.Text(layer, node, priceText,
                  {cell.origin.x + 10.0f, cell.origin.y + 34.0f}, 16.0f,
                  Faded(themeTextSecondary, entryAlpha),
                  kGlobalFontResourceId);

    const char* stateText = "可购买";
    UiColor stateColor = kAffordableColor;
    if (entry.owned) {
      stateText = "已拥有";
      stateColor = kOwnedColor;
    } else if (!entry.affordable) {
      stateText = "金币不足";
      stateColor = kUnaffordableColor;
    }
    drawList.Text(layer, node, stateText,
                  {cell.origin.x + 10.0f, cell.origin.y + 56.0f}, 16.0f,
                  Faded(stateColor, alpha), kGlobalFontResourceId);

    drawList.Text(layer, node, entry.description.data(),
                  {cell.origin.x + 96.0f, cell.origin.y + 56.0f}, 14.0f,
                  Faded(themeTextSecondary, entryAlpha),
                  kGlobalFontResourceId);
  }

  // 底部提示。
  drawList.Text(layer, node, "点击卷轴条目购买 · 按 E 或 ESC 关闭",
                {layout.panelX + 20.0f,
                 layout.panelY + layout.panelH - 28.0f},
                16.0f, Faded(themeTextSecondary, alpha),
                kGlobalFontResourceId);
}

void UISkillShopController::EnqueueIntent(GameUiIntent intent) {
  if (m_uiHost != nullptr) {
    m_uiHost->EnqueueIntent(std::move(intent));
  }
}

void UISkillShopController::SetNodeVisible(bool visible) {
  if (m_rootNodeId != kInvalidUiId) {
    (void)m_runtime.SetNodeVisible(m_rootNodeId, visible);
  }
}

} // namespace NoMoreDay::ui