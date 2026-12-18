#pragma once

#include "game/application/ui/GameUiIntent.hpp"
#include "game/application/ui/GameUiSnapshot.hpp"
#include "game/application/ui/UiDrawList.hpp"
#include "game/application/ui/UiRuntime.hpp"
#include "game/application/ui/UiRuntimeTypes.hpp"
#include "game/application/ui/UiViewport.hpp"

#include <cstdint>

namespace NoMoreDay::ui {

class GameUiHost;

// Instance controller for the town skill-trainer scroll shop (Stage 5.2).
//
// Same frame contract as UIStashController:
//   - Update (host Update phase): reads only the frame snapshot + injected
//     input; click on an entry enqueues PurchaseSkillScroll (payload.skillId =
//     entry skill id), click on the close button hides the panel and enqueues
//     CloseSkillShop. Never touches the ECS.
//   - Paint (host PrepareRender phase): registry-free, input-free draw-list
//     emission; all rows/prices/owned/affordable state come from the frame
//     snapshot (GameUiSkillShopView).
//
// Visibility is opened by the host E-interaction (Open) and closed by E/ESC or
// the panel close button (Close). While visible the panel captures pointer
// input through GameUiHost::InputCapture so clicks do not reach combat.
class UISkillShopController {
public:
  explicit UISkillShopController(UiRuntime& runtime, GameUiHost* uiHost);
  ~UISkillShopController() = default;

  UISkillShopController(const UISkillShopController&) = delete;
  UISkillShopController& operator=(const UISkillShopController&) = delete;

  void EnterGameplay();
  void LeaveGameplay();

  void Update(const GameUiSnapshot& snapshot, const UiInputFrame& input);

  void Paint(UiDrawList& drawList, const UiViewport& viewport,
             const GameUiSnapshot& snapshot) const;

  // Opens the shop view. The gameplay-side session is opened by the
  // OpenSkillShop intent the host enqueues alongside this call.
  void Open();
  void Close();
  void Toggle();

  [[nodiscard]] bool IsVisible() const noexcept { return m_visible; }
  [[nodiscard]] float Alpha() const noexcept { return m_alpha; }
  [[nodiscard]] UiId NodeId() const noexcept { return m_rootNodeId; }
  [[nodiscard]] bool IsInGameplay() const noexcept { return m_inGameplay; }

  // 世界交互提示：host 每帧在训练师为最近交互对象时置 true，面板本身
  // 隐藏时在 HUD 层显示「按 E 与技能训练师对话」。
  void SetInteractHint(bool show) noexcept { m_showInteractHint = show; }

private:
  struct Layout {
    float panelX = 0.0f;
    float panelY = 0.0f;
    float panelW = 0.0f;
    float panelH = 0.0f;
    float gridX = 0.0f;
    float gridY = 0.0f;
  };

  [[nodiscard]] Layout ComputeLayout() const noexcept;
  [[nodiscard]] static UiRect EntryRect(const Layout& layout, int index) noexcept;
  void EnqueueIntent(GameUiIntent intent);
  void SetNodeVisible(bool visible);

  UiRuntime& m_runtime;
  GameUiHost* m_uiHost = nullptr;
  UiId m_rootNodeId = kInvalidUiId;
  bool m_inGameplay = false;
  bool m_visible = false;
  float m_alpha = 0.0f;
  int m_hoveredEntry = -1;
  bool m_closeHovered = false;
  bool m_showInteractHint = false;
  float m_hintAlpha = 0.0f;
};

} // namespace NoMoreDay::ui