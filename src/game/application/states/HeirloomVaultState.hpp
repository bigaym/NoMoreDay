// src/game/application/states/HeirloomVaultState.hpp
// 传家宝宝库界面 - 新局选择与城镇祭坛管理
#pragma once

#include "game/application/scene/State.hpp"
#include "game/systems/item/HeirloomVault.hpp"
#include <cstdint>
#include <functional>
#include <future>
#include <optional>
#include <raylib.h>
#include <string>
#include <vector>

namespace NoMoreDay {

/// @brief 传家宝宝库界面
/// @details Selection 模式用于新局开局前选择一件传家宝；Altar 模式用于城镇
///          祭坛封存背包装备或二次确认移除已有传家宝。
class HeirloomVaultState : public IState {
public:
  enum class Mode { Selection, Altar };

  /// 选择完成回调：传入选中的权威宝库槽位索引；跳过或取消传入 nullopt。
  using SelectionCallback = std::function<void(std::optional<uint16_t>)>;

  HeirloomVaultState(StateManager &stateManager, SharedContext &context,
                     Mode mode = Mode::Selection,
                     SelectionCallback onComplete = {});

  void OnEnter() override;
  void OnExit() override;
  bool OnUpdate(float dt) override;
  void OnRender() override;

  /// 模态界面：返回 false 阻止底层状态继续更新
  [[nodiscard]] bool OnUpdateBlocksBelow() const noexcept { return true; }

  /// 宝库界面是半透明覆盖层
  [[nodiscard]] bool IsTransparent() const override { return true; }

  [[nodiscard]] Mode GetMode() const noexcept { return m_mode; }

  /// 获取已确认选择的权威宝库槽位索引 (如果有)
  [[nodiscard]] std::optional<size_t> getSelectedIndex() const noexcept {
    if (!m_confirmedSlot.has_value()) {
      return std::nullopt;
    }
    return static_cast<size_t>(*m_confirmedSlot);
  }

  // --- 可单测的纯逻辑入口（不依赖真实窗口渲染） ---
  bool SelectVaultIndex(size_t vaultIndex);
  bool ConfirmCurrentSelection();
  bool ConfirmSelectionAtVaultIndex(size_t vaultIndex);
  void SkipSelection();

  bool RequestRemoveSelected();
  bool RequestRemoveSlot(uint16_t slotIndex);
  bool ConfirmPendingRemoval();
  void CancelPendingRemoval();

  bool SealBackpackSlot(uint16_t inventorySlot);

  [[nodiscard]] bool HasPendingRemoval() const noexcept {
    return m_pendingRemovalSlot.has_value();
  }
  [[nodiscard]] std::optional<uint16_t> PendingRemovalSlot() const noexcept {
    return m_pendingRemovalSlot;
  }

  struct BagCandidate {
    uint16_t inventorySlot{0};
    std::string name;
    Rarity rarity{Rarity::Common};
    uint16_t itemLevel{1};
    uint8_t tier{1};
  };

private:
  struct Layout {
    Rectangle panel{0, 0, 0, 0};
    Rectangle contentLeft{0, 0, 0, 0};
    Rectangle contentRight{0, 0, 0, 0};
    std::vector<Rectangle> vaultRows;
    std::vector<Rectangle> bagRows;
    Rectangle primaryButton{0, 0, 0, 0};
    Rectangle secondaryButton{0, 0, 0, 0};
    Rectangle confirmYesButton{0, 0, 0, 0};
    Rectangle confirmNoButton{0, 0, 0, 0};
  };

  void RefreshLayout();
  void UpdateRowRects();
  void EnsureVaultIndexVisible(int index);
  void EnsureBagIndexVisible(int index);
  void RefreshBagCandidates();
  void handleInput();
  void HandleMouseWheel();
  void FinishSelection(std::optional<uint16_t> slot);
  void CloseState();
  void RebuildVaultCache();
  void AfterVaultMutation();
  void SubmitGlobalSaveAsync(bool resetRetry);
  void PollGlobalSaveAsync(float dt);

  [[nodiscard]] HeirloomVault *GetVault() const;
  [[nodiscard]] ItemStorageService *GetStorage() const;

  void RenderSelection();
  void RenderAltar();
  void RenderRemoveConfirm();

  Mode m_mode{Mode::Selection};
  SelectionCallback m_onComplete;

  int m_hoveredIndex{-1};
  int m_selectedIndex{-1};
  std::optional<uint16_t> m_confirmedSlot;
  std::optional<uint16_t> m_pendingRemovalSlot;

  int m_selectedBagIndex{-1};
  int m_hoveredBagIndex{-1};
  float m_vaultScroll{0.0f};
  float m_bagScroll{0.0f};
  float m_fadeAlpha{0.0f};
  int m_lastScreenWidth{0};
  int m_lastScreenHeight{0};

  Layout m_layout;
  std::vector<BagCandidate> m_bagCandidates;

  bool m_isSaving{false};
  bool m_hasPendingGlobalSave{false};
  std::future<bool> m_pendingGlobalSave;
  int m_globalSaveRetries{0};
  float m_globalSaveRetryTimer{0.0f};

  // UI 常量
  static constexpr float kPanelMargin = 40.0f;
  static constexpr float kRowHeight = 54.0f;
  static constexpr float kRowGap = 8.0f;
  static constexpr float kButtonHeight = 40.0f;
};

} // namespace NoMoreDay
