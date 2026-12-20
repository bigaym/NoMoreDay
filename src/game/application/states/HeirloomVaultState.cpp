// src/game/application/states/HeirloomVaultState.cpp
// 传家宝宝库界面实现
#include "game/application/states/HeirloomVaultState.hpp"

#include "core/logging/Logger.hpp"
#include "core/utils/FmtBuffer.hpp"
#include "game/application/persistence/SaveManager.hpp"
#include "game/application/scene/StateManager.hpp"
#include "game/application/states/AchievementSystem.hpp"
#include "game/application/ui/UIRenderer.hpp"
#include "game/application/ui/UISystem.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/HeirloomComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <raylib.h>
#include <unordered_set>

namespace NoMoreDay {

namespace {

constexpr float kPanelPadding = 24.0f;
constexpr float kHeaderHeight = 92.0f;
constexpr float kFooterHeight = 68.0f;

void DrawUiText(Font font, const char *text, float x, float y, float fontSize,
                Color color, float alpha) {
  if (text == nullptr || text[0] == '\0') {
    return;
  }
  const float scale = std::max(0.01f, UIRenderer::GetScale());
  UIRenderer::DrawTextUI(font, text, x / scale, y / scale, fontSize / scale,
                         color, alpha);
}

float MeasureUiText(Font font, const char *text, float fontSize) {
  if (text == nullptr || text[0] == '\0') {
    return 0.0f;
  }
  if (IsFontValid(font)) {
    return MeasureTextEx(font, text, fontSize, 1.0f).x;
  }
  return static_cast<float>(MeasureText(text, static_cast<int>(fontSize)));
}

void DrawCenteredText(Font font, const char *text, const Rectangle &rect,
                      float fontSize, Color color, float alpha) {
  const float width = MeasureUiText(font, text, fontSize);
  const float x = rect.x + (rect.width - width) * 0.5f;
  const float y = rect.y + (rect.height - fontSize) * 0.5f;
  DrawUiText(font, text, x, y, fontSize, color, alpha);
}

bool PointInRect(const Vector2 &point, const Rectangle &rect) {
  return point.x >= rect.x && point.x <= rect.x + rect.width &&
         point.y >= rect.y && point.y <= rect.y + rect.height;
}

bool IsEligibleBackpackItemKind(ItemKind kind) {
  switch (kind) {
  case ItemKind::Weapon:
  case ItemKind::Armor:
  case ItemKind::Shield:
  case ItemKind::Jewelry:
    return true;
  default:
    return false;
  }
}

uint8_t DeriveHeirloomTier(Rarity rarity) {
  switch (rarity) {
  case Rarity::Mythic:
    return 3;
  case Rarity::Legendary:
    return 2;
  default:
    return 1;
  }
}

HeirloomVault *GetVaultFromContext(SharedContext *ctx) {
  if (ctx != nullptr && ctx->heirloomVault != nullptr) {
    return ctx->heirloomVault;
  }
  LOG_ERROR("[HeirloomVaultState] SharedContext::heirloomVault is null!");
  return nullptr;
}

// 递归销毁 ECS 物品子树；存储侧权威句柄已完成同步，ECS 仅清理展示实体。
void DestroyEcsItemSubtree(entt::registry &registry, entt::entity entity,
                           std::unordered_set<uint32_t> &activePath,
                           uint32_t depth) {
  if (entity == entt::null || !registry.valid(entity) || depth > 32) {
    return;
  }
  const uint32_t key = static_cast<uint32_t>(entity);
  if (!activePath.insert(key).second) {
    return;
  }
  if (const ItemComponent *item = registry.try_get<ItemComponent>(entity)) {
    const auto sockets = item->sockets;
    for (const entt::entity socket : sockets) {
      DestroyEcsItemSubtree(registry, socket, activePath, depth + 1);
    }
  }
  registry.destroy(entity);
  activePath.erase(key);
}

} // namespace

HeirloomVaultState::HeirloomVaultState(StateManager &stateManager,
                                       SharedContext &context, Mode mode,
                                       SelectionCallback onComplete)
    : IState(stateManager, context), m_mode(mode),
      m_onComplete(std::move(onComplete)) {}

void HeirloomVaultState::OnEnter() {
  LOG_INFO("[HeirloomVaultState] Entering Heirloom Vault (mode={}).",
           m_mode == Mode::Selection ? "Selection" : "Altar");
  m_hoveredIndex = -1;
  m_selectedIndex = -1;
  m_confirmedSlot = std::nullopt;
  m_pendingRemovalSlot = std::nullopt;
  m_selectedBagIndex = -1;
  m_hoveredBagIndex = -1;
  m_vaultScroll = 0.0f;
  m_bagScroll = 0.0f;
  m_fadeAlpha = 0.0f;
  m_globalSaveRetries = 0;
  m_globalSaveRetryTimer = 0.0f;
  m_hasPendingGlobalSave = false;
  RefreshBagCandidates();
  RefreshLayout();
  m_lastScreenWidth = GetScreenWidth();
  m_lastScreenHeight = GetScreenHeight();
}

void HeirloomVaultState::OnExit() {
  // 模态退出前完成已提交的异步全局保存；若在途保存失败则由同步安全点重试。
  if (m_hasPendingGlobalSave && m_context != nullptr &&
      m_context->saveManager != nullptr && m_context->registry != nullptr) {
    if (!m_context->saveManager->flushGlobalSaveSync(*m_context->registry)) {
      LOG_ERROR("[HeirloomVaultState] Global save flush failed on exit; "
                "mutation remains in memory.");
    }
    m_hasPendingGlobalSave = false;
  }
  LOG_INFO("[HeirloomVaultState] Exiting Heirloom Vault.");
}

bool HeirloomVaultState::OnUpdate(float dt) {
  m_fadeAlpha = std::min(m_fadeAlpha + dt * 4.0f, 1.0f);
  // 异步全局保存不阻塞模态交互；完成后在本帧安全点回收结果并处理短暂失败重试。
  PollGlobalSaveAsync(dt);
  // 仅窗口尺寸变化时重建布局矩形，模态输入热路径不每帧分配。
  const int screenWidth = GetScreenWidth();
  const int screenHeight = GetScreenHeight();
  if (screenWidth != m_lastScreenWidth || screenHeight != m_lastScreenHeight) {
    m_lastScreenWidth = screenWidth;
    m_lastScreenHeight = screenHeight;
    RefreshLayout();
  }
  handleInput();
  // 模态界面阻止底层状态更新
  return false;
}

HeirloomVault *HeirloomVaultState::GetVault() const {
  return GetVaultFromContext(m_context);
}

ItemStorageService *HeirloomVaultState::GetStorage() const {
  return (m_context != nullptr) ? m_context->itemStorage : nullptr;
}

void HeirloomVaultState::RefreshBagCandidates() {
  m_bagCandidates.clear();
  if (m_mode != Mode::Altar) {
    return;
  }
  ItemStorageService *storage = GetStorage();
  if (storage == nullptr) {
    return;
  }

  // 正式 gameplay 的角色背包位于 ECS；仅当不存在玩家实体时才回退 storage 背包轨。
  entt::registry *registry =
      (m_context != nullptr) ? m_context->registry : nullptr;
  if (registry != nullptr) {
    auto playerView = registry->view<InventoryComponent, PlayerTag>();
    if (playerView.begin() != playerView.end()) {
      const entt::entity player = *playerView.begin();
      const InventoryComponent &inv = playerView.get<InventoryComponent>(player);
      for (size_t i = 0; i < inv.items.size(); ++i) {
        const entt::entity itemEntity = inv.items[i];
        if (itemEntity == entt::null || !registry->valid(itemEntity)) {
          continue;
        }
        const ItemComponent *item = registry->try_get<ItemComponent>(itemEntity);
        if (item == nullptr ||
            static_cast<uint8_t>(item->rarity) <
                static_cast<uint8_t>(Rarity::Rare)) {
          continue;
        }
        const ItemTemplate *tmpl =
            ItemTemplateRegistry::Get().find(item->baseId);
        if (tmpl == nullptr || !IsEligibleBackpackItemKind(tmpl->kind)) {
          continue;
        }
        if (const HeirloomComponent *hc =
                registry->try_get<HeirloomComponent>(itemEntity);
            hc != nullptr && hc->is_active_this_run) {
          continue;
        }
        BagCandidate cand;
        cand.inventorySlot = static_cast<uint16_t>(i);
        cand.name = item->name.empty() ? tmpl->name : item->name;
        cand.rarity = item->rarity;
        cand.itemLevel = item->itemLevel;
        cand.tier = DeriveHeirloomTier(cand.rarity);
        m_bagCandidates.push_back(std::move(cand));
      }
      return;
    }
  }

  const auto &slots = storage->getInventorySlots();
  const auto &store = storage->getStore();
  for (size_t i = 0; i < slots.size(); ++i) {
    const ItemHandle handle = slots[i];
    if (!handle || !store.isValid(handle)) {
      continue;
    }
    const ItemInstance *inst = store.get(handle);
    if (inst == nullptr ||
        inst->rarity < static_cast<uint8_t>(Rarity::Rare)) {
      continue;
    }
    const ItemTemplate *tmpl = ItemTemplateRegistry::Get().find(inst->baseId);
    if (tmpl == nullptr || !IsEligibleBackpackItemKind(tmpl->kind)) {
      continue;
    }
    if (const ItemSideTableData *side = store.getSideTable(handle);
        side != nullptr && side->heirloom_active_this_run != 0) {
      continue;
    }
    BagCandidate cand;
    cand.inventorySlot = static_cast<uint16_t>(i);
    cand.name = tmpl->name;
    cand.rarity = static_cast<Rarity>(inst->rarity);
    cand.itemLevel = inst->itemLevel;
    cand.tier = DeriveHeirloomTier(cand.rarity);
    m_bagCandidates.push_back(std::move(cand));
  }
}

void HeirloomVaultState::RefreshLayout() {
  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());
  const float panelW =
      m_mode == Mode::Selection
          ? std::min(760.0f, std::max(360.0f, screenW - kPanelMargin * 2.0f))
          : std::min(1040.0f, std::max(520.0f, screenW - kPanelMargin * 2.0f));
  const float panelH =
      std::min(std::max(360.0f, screenH - kPanelMargin * 2.0f),
               m_mode == Mode::Selection ? 720.0f : 760.0f);

  Layout &layout = m_layout;
  layout.panel = {(screenW - panelW) * 0.5f, (screenH - panelH) * 0.5f,
                  panelW, panelH};

  const float contentTop = layout.panel.y + kHeaderHeight;
  const float contentHeight =
      std::max(120.0f, panelH - kHeaderHeight - kFooterHeight);
  const float innerWidth = panelW - kPanelPadding * 2.0f;

  if (m_mode == Mode::Selection) {
    layout.contentLeft = {layout.panel.x + kPanelPadding, contentTop,
                          innerWidth, contentHeight};
    layout.contentRight = {0, 0, 0, 0};
  } else {
    const float columnWidth = (innerWidth - kPanelPadding) * 0.5f;
    layout.contentLeft = {layout.panel.x + kPanelPadding, contentTop,
                          columnWidth, contentHeight};
    layout.contentRight = {layout.contentLeft.x + columnWidth + kPanelPadding,
                           contentTop, columnWidth, contentHeight};
  }

  const HeirloomVault *vault = GetVault();
  const size_t vaultCount = vault != nullptr ? vault->size() : 0u;
  const size_t bagCount =
      m_mode == Mode::Altar ? m_bagCandidates.size() : 0u;

  const float maxVaultScroll = std::max(
      0.0f, static_cast<float>(vaultCount) * (kRowHeight + kRowGap) -
                kRowGap - layout.contentLeft.height);
  m_vaultScroll = std::clamp(m_vaultScroll, 0.0f, maxVaultScroll);

  const float maxBagScroll = std::max(
      0.0f, static_cast<float>(bagCount) * (kRowHeight + kRowGap) -
                kRowGap - layout.contentRight.height);
  m_bagScroll = std::clamp(m_bagScroll, 0.0f, maxBagScroll);

  layout.vaultRows.clear();
  if (layout.vaultRows.capacity() < vaultCount) {
    layout.vaultRows.reserve(vaultCount);
  }
  for (size_t i = 0; i < vaultCount; ++i) {
    const float y = layout.contentLeft.y - m_vaultScroll +
                    static_cast<float>(i) * (kRowHeight + kRowGap);
    layout.vaultRows.push_back({layout.contentLeft.x, y,
                                layout.contentLeft.width, kRowHeight});
  }
  layout.bagRows.clear();
  if (layout.bagRows.capacity() < bagCount) {
    layout.bagRows.reserve(bagCount);
  }
  for (size_t i = 0; i < bagCount; ++i) {
    const float y = layout.contentRight.y - m_bagScroll +
                    static_cast<float>(i) * (kRowHeight + kRowGap);
    layout.bagRows.push_back({layout.contentRight.x, y,
                              layout.contentRight.width, kRowHeight});
  }

  const float buttonY = layout.panel.y + panelH - kFooterHeight + 14.0f;
  const float buttonW = 170.0f;
  const float buttonGap = 28.0f;
  const float centerX = layout.panel.x + panelW * 0.5f;
  layout.primaryButton = {centerX - buttonW - buttonGap * 0.5f, buttonY,
                          buttonW, kButtonHeight};
  layout.secondaryButton = {centerX + buttonGap * 0.5f, buttonY, buttonW,
                            kButtonHeight};

  const float modalW = 440.0f;
  const float modalH = 220.0f;
  const float modalX = (screenW - modalW) * 0.5f;
  const float modalY = (screenH - modalH) * 0.5f;
  layout.confirmYesButton = {modalX + 36.0f, modalY + modalH - 64.0f, 170.0f,
                             kButtonHeight};
  layout.confirmNoButton = {modalX + modalW - 36.0f - 170.0f,
                            modalY + modalH - 64.0f, 170.0f, kButtonHeight};

  if (m_selectedIndex >= static_cast<int>(vaultCount)) {
    m_selectedIndex = -1;
  }
  if (m_selectedBagIndex >= static_cast<int>(bagCount)) {
    m_selectedBagIndex = -1;
  }
}

void HeirloomVaultState::UpdateRowRects() {
  Layout &layout = m_layout;
  const float step = kRowHeight + kRowGap;
  const size_t vaultCount = layout.vaultRows.size();
  const size_t bagCount = layout.bagRows.size();
  const float maxVaultScroll =
      std::max(0.0f, static_cast<float>(vaultCount) * step - kRowGap -
                         layout.contentLeft.height);
  const float maxBagScroll =
      std::max(0.0f, static_cast<float>(bagCount) * step - kRowGap -
                         layout.contentRight.height);
  m_vaultScroll = std::clamp(m_vaultScroll, 0.0f, maxVaultScroll);
  m_bagScroll = std::clamp(m_bagScroll, 0.0f, maxBagScroll);

  for (size_t i = 0; i < vaultCount; ++i) {
    Rectangle &row = layout.vaultRows[i];
    row.x = layout.contentLeft.x;
    row.y = layout.contentLeft.y - m_vaultScroll +
            static_cast<float>(i) * step;
    row.width = layout.contentLeft.width;
    row.height = kRowHeight;
  }
  for (size_t i = 0; i < bagCount; ++i) {
    Rectangle &row = layout.bagRows[i];
    row.x = layout.contentRight.x;
    row.y = layout.contentRight.y - m_bagScroll +
            static_cast<float>(i) * step;
    row.width = layout.contentRight.width;
    row.height = kRowHeight;
  }
}

void HeirloomVaultState::EnsureVaultIndexVisible(int index) {
  if (index < 0 ||
      static_cast<size_t>(index) >= m_layout.vaultRows.size()) {
    return;
  }
  const Rectangle &row = m_layout.vaultRows[static_cast<size_t>(index)];
  const float viewTop = m_layout.contentLeft.y;
  const float viewBottom = viewTop + m_layout.contentLeft.height;
  if (row.y < viewTop) {
    m_vaultScroll -= (viewTop - row.y);
  } else if (row.y + row.height > viewBottom) {
    m_vaultScroll += (row.y + row.height - viewBottom);
  }
  UpdateRowRects();
}

void HeirloomVaultState::EnsureBagIndexVisible(int index) {
  if (index < 0 || static_cast<size_t>(index) >= m_layout.bagRows.size()) {
    return;
  }
  const Rectangle &row = m_layout.bagRows[static_cast<size_t>(index)];
  const float viewTop = m_layout.contentRight.y;
  const float viewBottom = viewTop + m_layout.contentRight.height;
  if (row.y < viewTop) {
    m_bagScroll -= (viewTop - row.y);
  } else if (row.y + row.height > viewBottom) {
    m_bagScroll += (row.y + row.height - viewBottom);
  }
  UpdateRowRects();
}

void HeirloomVaultState::HandleMouseWheel() {
  const float wheel = GetMouseWheelMove();
  if (std::abs(wheel) < 0.01f) {
    return;
  }
  const Vector2 mouse = GetMousePosition();
  bool scrollChanged = false;
  if (m_mode == Mode::Selection) {
    if (PointInRect(mouse, m_layout.contentLeft)) {
      m_vaultScroll -= wheel * 44.0f;
      scrollChanged = true;
    }
  } else if (PointInRect(mouse, m_layout.contentLeft)) {
    m_vaultScroll -= wheel * 44.0f;
    scrollChanged = true;
  } else if (PointInRect(mouse, m_layout.contentRight)) {
    m_bagScroll -= wheel * 44.0f;
    scrollChanged = true;
  }
  if (scrollChanged) {
    UpdateRowRects();
  }
}

void HeirloomVaultState::handleInput() {
  const Vector2 mouse = GetMousePosition();
  const bool clicked = IsMouseButtonPressed(MOUSE_LEFT_BUTTON);

  if (m_pendingRemovalSlot.has_value()) {
    if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_N)) {
      CancelPendingRemoval();
      return;
    }
    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_Y)) {
      ConfirmPendingRemoval();
      return;
    }
    if (clicked) {
      if (PointInRect(mouse, m_layout.confirmYesButton)) {
        ConfirmPendingRemoval();
      } else if (PointInRect(mouse, m_layout.confirmNoButton)) {
        CancelPendingRemoval();
      }
    }
    return;
  }

  HandleMouseWheel();

  m_hoveredIndex = -1;
  m_hoveredBagIndex = -1;
  const bool mouseInLeft = PointInRect(mouse, m_layout.contentLeft);
  const bool mouseInRight =
      m_mode == Mode::Altar && PointInRect(mouse, m_layout.contentRight);

  for (size_t i = 0; i < m_layout.vaultRows.size(); ++i) {
    if (mouseInLeft && PointInRect(mouse, m_layout.vaultRows[i])) {
      m_hoveredIndex = static_cast<int>(i);
      break;
    }
  }
  if (m_mode == Mode::Altar) {
    for (size_t i = 0; i < m_layout.bagRows.size(); ++i) {
      if (mouseInRight && PointInRect(mouse, m_layout.bagRows[i])) {
        m_hoveredBagIndex = static_cast<int>(i);
        break;
      }
    }
  }

  if (m_mode == Mode::Selection) {
    const size_t vaultCount =
        GetVault() != nullptr ? GetVault()->size() : 0u;
    if (IsKeyPressed(KEY_ESCAPE)) {
      SkipSelection();
      return;
    }
    if (!vaultCount) {
      if (IsKeyPressed(KEY_ENTER)) {
        SkipSelection();
        return;
      }
      m_selectedIndex = -1;
    } else {
      if (IsKeyPressed(KEY_UP)) {
        m_selectedIndex = m_selectedIndex < 0
                              ? 0
                              : std::max(0, m_selectedIndex - 1);
        EnsureVaultIndexVisible(m_selectedIndex);
      }
      if (IsKeyPressed(KEY_DOWN)) {
        m_selectedIndex =
            m_selectedIndex < 0
                ? 0
                : std::min(static_cast<int>(vaultCount) - 1,
                           m_selectedIndex + 1);
        EnsureVaultIndexVisible(m_selectedIndex);
      }
      if (IsKeyPressed(KEY_ENTER) && m_selectedIndex >= 0) {
        ConfirmCurrentSelection();
        return;
      }
    }

    if (clicked) {
      if (PointInRect(mouse, m_layout.secondaryButton)) {
        SkipSelection();
        return;
      }
      if (PointInRect(mouse, m_layout.primaryButton)) {
        ConfirmCurrentSelection();
        return;
      }
      if (m_hoveredIndex >= 0) {
        m_selectedIndex = m_hoveredIndex;
      }
    }
    return;
  }

  // Altar 模式
  if (IsKeyPressed(KEY_ESCAPE)) {
    CloseState();
    return;
  }
  if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_DOWN)) {
    // 键盘在宝库列表中导航，方便无鼠标操作
    if (m_selectedBagIndex >= 0 &&
        static_cast<size_t>(m_selectedBagIndex) < m_bagCandidates.size()) {
      const int delta = IsKeyPressed(KEY_UP) ? -1 : 1;
      m_selectedBagIndex = std::clamp(
          m_selectedBagIndex + delta, 0,
          std::max(0, static_cast<int>(m_bagCandidates.size()) - 1));
      EnsureBagIndexVisible(m_selectedBagIndex);
    } else {
      const size_t vaultCount =
          GetVault() != nullptr ? GetVault()->size() : 0u;
      if (vaultCount > 0) {
        const int delta = IsKeyPressed(KEY_UP) ? -1 : 1;
        m_selectedIndex =
            m_selectedIndex < 0
                ? 0
                : std::clamp(m_selectedIndex + delta, 0,
                             static_cast<int>(vaultCount) - 1);
        m_selectedBagIndex = -1;
        EnsureVaultIndexVisible(m_selectedIndex);
      }
    }
  }
  if (IsKeyPressed(KEY_ENTER)) {
    if (m_selectedBagIndex >= 0 &&
        static_cast<size_t>(m_selectedBagIndex) < m_bagCandidates.size()) {
      SealBackpackSlot(m_bagCandidates[static_cast<size_t>(m_selectedBagIndex)]
                           .inventorySlot);
      return;
    }
    if (m_selectedIndex >= 0) {
      RequestRemoveSelected();
      return;
    }
  }

  if (!clicked) {
    return;
  }
  if (PointInRect(mouse, m_layout.secondaryButton)) {
    CloseState();
    return;
  }
  if (PointInRect(mouse, m_layout.primaryButton)) {
    if (m_selectedBagIndex >= 0 &&
        static_cast<size_t>(m_selectedBagIndex) < m_bagCandidates.size()) {
      SealBackpackSlot(m_bagCandidates[static_cast<size_t>(m_selectedBagIndex)]
                           .inventorySlot);
    } else if (m_selectedIndex >= 0) {
      RequestRemoveSelected();
    }
    return;
  }
  if (m_hoveredBagIndex >= 0) {
    m_selectedBagIndex = m_hoveredBagIndex;
    m_selectedIndex = -1;
    return;
  }
  if (m_hoveredIndex >= 0) {
    m_selectedIndex = m_hoveredIndex;
    m_selectedBagIndex = -1;
  }
}

void HeirloomVaultState::FinishSelection(std::optional<uint16_t> slot) {
  if (m_mode != Mode::Selection) {
    return;
  }
  m_confirmedSlot = slot;
  if (slot.has_value()) {
    LOG_INFO("[HeirloomVaultState] Confirmed heirloom slot {}.",
             static_cast<unsigned>(*slot));
  } else {
    LOG_INFO("[HeirloomVaultState] Skipped heirloom selection.");
  }
  auto callback = m_onComplete;
  if (m_stateManager != nullptr) {
    m_stateManager->PopState();
  }
  if (callback) {
    callback(slot);
  }
}

void HeirloomVaultState::CloseState() {
  if (m_stateManager != nullptr) {
    m_stateManager->PopState();
  }
}

bool HeirloomVaultState::SelectVaultIndex(size_t vaultIndex) {
  const HeirloomVault *vault = GetVault();
  if (vault == nullptr || vault->getHeirloom(vaultIndex) == nullptr) {
    return false;
  }
  m_selectedIndex = static_cast<int>(vaultIndex);
  if (m_mode == Mode::Altar) {
    m_selectedBagIndex = -1;
  }
  return true;
}

bool HeirloomVaultState::ConfirmSelectionAtVaultIndex(size_t vaultIndex) {
  if (m_mode != Mode::Selection || !SelectVaultIndex(vaultIndex)) {
    return false;
  }
  return ConfirmCurrentSelection();
}

bool HeirloomVaultState::ConfirmCurrentSelection() {
  if (m_mode != Mode::Selection || m_selectedIndex < 0) {
    return false;
  }
  const HeirloomVault *vault = GetVault();
  if (vault == nullptr) {
    return false;
  }
  const HeirloomData *data =
      vault->getHeirloom(static_cast<size_t>(m_selectedIndex));
  if (data == nullptr) {
    return false;
  }
  FinishSelection(data->slot_index);
  return true;
}

void HeirloomVaultState::SkipSelection() {
  if (m_mode != Mode::Selection) {
    return;
  }
  FinishSelection(std::nullopt);
}

bool HeirloomVaultState::RequestRemoveSlot(uint16_t slotIndex) {
  if (m_mode != Mode::Altar) {
    return false;
  }
  const HeirloomVault *vault = GetVault();
  if (vault == nullptr) {
    return false;
  }
  for (const HeirloomData &data : vault->getHeirlooms()) {
    if (data.slot_index == slotIndex) {
      m_pendingRemovalSlot = slotIndex;
      return true;
    }
  }
  return false;
}

bool HeirloomVaultState::RequestRemoveSelected() {
  if (m_selectedIndex < 0) {
    return false;
  }
  const HeirloomVault *vault = GetVault();
  if (vault == nullptr) {
    return false;
  }
  const HeirloomData *data =
      vault->getHeirloom(static_cast<size_t>(m_selectedIndex));
  if (data == nullptr) {
    return false;
  }
  m_pendingRemovalSlot = data->slot_index;
  return true;
}

void HeirloomVaultState::CancelPendingRemoval() {
  if (m_pendingRemovalSlot.has_value()) {
    LOG_INFO("[HeirloomVaultState] Removal cancelled for slot {}.",
             static_cast<unsigned>(*m_pendingRemovalSlot));
  }
  m_pendingRemovalSlot = std::nullopt;
}

void HeirloomVaultState::RebuildVaultCache() {
  if (m_context == nullptr || m_context->heirloomVault == nullptr ||
      m_context->itemStorage == nullptr) {
    return;
  }
  *m_context->heirloomVault =
      BuildHeirloomVaultView(*m_context->itemStorage);
}

void HeirloomVaultState::SubmitGlobalSaveAsync(bool resetRetry) {
  if (resetRetry) {
    m_globalSaveRetries = 0;
    m_globalSaveRetryTimer = 0.0f;
  }
  if (m_context == nullptr || m_context->saveManager == nullptr ||
      m_context->registry == nullptr) {
    return;
  }
  m_hasPendingGlobalSave = true;
  m_pendingGlobalSave =
      m_context->saveManager->saveGlobalAsync(*m_context->registry);
}

void HeirloomVaultState::PollGlobalSaveAsync(float dt) {
  if (m_pendingGlobalSave.valid() &&
      m_pendingGlobalSave.wait_for(std::chrono::seconds(0)) ==
          std::future_status::ready) {
    bool saved = false;
    try {
      saved = m_pendingGlobalSave.get();
    } catch (const std::exception &ex) {
      LOG_ERROR("[HeirloomVaultState] Async global save future failed: {}",
                ex.what());
    } catch (...) {
      LOG_ERROR("[HeirloomVaultState] Async global save future failed with "
                "unknown exception.");
    }
    // future::get 只能消费一次；立即释放失效状态，避免下一帧再次 get 抛错
    // 或成功路径提前返回后仍保留已消费的 future。
    m_pendingGlobalSave = std::future<bool>{};
    if (saved) {
      m_globalSaveRetries = 0;
      m_globalSaveRetryTimer = 0.0f;
      m_hasPendingGlobalSave = false;
      return;
    }
    ++m_globalSaveRetries;
    if (m_globalSaveRetries <= 3) {
      m_globalSaveRetryTimer = 0.25f;
      LOG_ERROR("[HeirloomVaultState] Async global save failed; scheduling "
                "retry {}/3 while mutation remains in memory.",
                m_globalSaveRetries);
    } else {
      LOG_ERROR("[HeirloomVaultState] Async global save failed after 3 "
                "retries; mutation remains in memory for final safe-point "
                "flush.");
    }
  }
  if (m_globalSaveRetryTimer > 0.0f) {
    m_globalSaveRetryTimer -= dt;
    if (m_globalSaveRetryTimer <= 0.0f) {
      m_globalSaveRetryTimer = 0.0f;
      SubmitGlobalSaveAsync(false);
    }
  }
}

void HeirloomVaultState::AfterVaultMutation() {
  RebuildVaultCache();
  RefreshBagCandidates();
  RefreshLayout();
  // 提交异步落盘，不在 UI 主线程等待磁盘 I/O；退出/安全点由 SaveManager 统一 flush。
  SubmitGlobalSaveAsync(true);
}

bool HeirloomVaultState::ConfirmPendingRemoval() {
  if (m_mode != Mode::Altar || !m_pendingRemovalSlot.has_value()) {
    return false;
  }
  ItemStorageService *storage = GetStorage();
  if (storage == nullptr) {
    m_pendingRemovalSlot = std::nullopt;
    return false;
  }
  const uint16_t slot = *m_pendingRemovalSlot;
  const StorageError err = storage->RemoveHeirloom(slot);
  m_pendingRemovalSlot = std::nullopt;
  if (err != StorageError::Ok) {
    LOG_WARN("[HeirloomVaultState] RemoveHeirloom failed at slot {} (err={}).",
             static_cast<unsigned>(slot), static_cast<int>(err));
    AfterVaultMutation();
    return false;
  }
  m_selectedIndex = -1;
  m_selectedBagIndex = -1;
  LOG_INFO("[HeirloomVaultState] Removed heirloom slot {} after confirmation.",
           static_cast<unsigned>(slot));
  AfterVaultMutation();
  return true;
}

bool HeirloomVaultState::SealBackpackSlot(uint16_t inventorySlot) {
  if (m_mode != Mode::Altar) {
    return false;
  }
  ItemStorageService *storage = GetStorage();
  if (storage == nullptr) {
    return false;
  }

  entt::registry *registry =
      (m_context != nullptr) ? m_context->registry : nullptr;
  if (registry != nullptr) {
    auto playerView = registry->view<InventoryComponent, PlayerTag>();
    if (playerView.begin() != playerView.end()) {
      const entt::entity player = *playerView.begin();
      InventoryComponent &inv = playerView.get<InventoryComponent>(player);
      if (inventorySlot >= inv.items.size()) {
        return false;
      }
      const entt::entity itemEntity = inv.items[inventorySlot];
      if (itemEntity == entt::null || !registry->valid(itemEntity)) {
        return false;
      }
      const ItemComponent *item = registry->try_get<ItemComponent>(itemEntity);
      if (item == nullptr) {
        return false;
      }
      if (static_cast<uint8_t>(item->rarity) <
          static_cast<uint8_t>(Rarity::Rare)) {
        LOG_WARN("[HeirloomVaultState] Seal rejected: item below Rare.");
        return false;
      }
      if (const HeirloomComponent *hc =
              registry->try_get<HeirloomComponent>(itemEntity);
          hc != nullptr && hc->is_active_this_run) {
        LOG_WARN("[HeirloomVaultState] Seal rejected: active heirloom copy.");
        return false;
      }
      const ItemTemplate *tmpl =
          ItemTemplateRegistry::Get().find(item->baseId);
      if (tmpl == nullptr || !IsEligibleBackpackItemKind(tmpl->kind)) {
        LOG_WARN("[HeirloomVaultState] Seal rejected: non-equipment item.");
        return false;
      }

      const SlotRef invRef{ContainerKind::Inventory, 0, 0, inventorySlot};
      // 先检查镜像侧表，避免 ECS 缺少激活组件时覆盖掉遗留的激活标记。
      if (const ItemHandle mirrored = storage->getSlotHandle(invRef);
          mirrored) {
        if (const ItemSideTableData *side =
                storage->getStore().getSideTable(mirrored);
            side != nullptr && side->heirloom_active_this_run != 0) {
          LOG_WARN("[HeirloomVaultState] Seal rejected: storage side table "
                   "marks heirloom copy active.");
          return false;
        }
      }
      // 统一从 ECS 投影完整物品树（含 socket/符文与侧表）到 storage 权威槽位。
      if (!SyncRuntimeInventoryAndEquipmentToStorage(*registry, *storage)) {
        LOG_WARN("[HeirloomVaultState] Seal rejected: failed to sync runtime "
                 "inventory/equipment to storage.");
        return false;
      }
      if (!storage->getSlotHandle(invRef)) {
        LOG_WARN("[HeirloomVaultState] Seal rejected: inventory mirror slot is "
                 "empty after sync.");
        return false;
      }

      const Rarity rarity = item->rarity;
      HeirloomTemplateMeta meta;
      meta.tier = DeriveHeirloomTier(rarity);
      meta.original_level_requirement = static_cast<uint8_t>(
          std::clamp<int>(item->itemLevel, 1, 255));
      meta.original_rarity = static_cast<uint8_t>(rarity);
      meta.created_timestamp =
          std::chrono::duration_cast<std::chrono::seconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count();
      meta.display_name = item->name.empty() ? tmpl->name : item->name;

      uint16_t sealedSlot = 0;
      const StorageError err = storage->SealHeirloom(invRef, meta, &sealedSlot);
      if (err != StorageError::Ok) {
        LOG_WARN("[HeirloomVaultState] SealHeirloom failed for ECS backpack "
                 "slot {} (err={}).",
                 static_cast<unsigned>(inventorySlot),
                 static_cast<int>(err));
        return false;
      }

      inv.items[inventorySlot] = entt::null;
      std::unordered_set<uint32_t> destroyedPath;
      DestroyEcsItemSubtree(*registry, itemEntity, destroyedPath, 0);

      m_selectedBagIndex = -1;
      m_selectedIndex = -1;
      LOG_INFO("[HeirloomVaultState] Sealed ECS inventory slot {} into heirloom "
               "vault slot {}.",
               static_cast<unsigned>(inventorySlot),
               static_cast<unsigned>(sealedSlot));
      AfterVaultMutation();
      AchievementSystem::Get().Unlock(AchievementId::FirstHeirloom);
      return true;
    }
  }

  const auto &slots = storage->getInventorySlots();
  if (inventorySlot >= slots.size()) {
    return false;
  }
  const ItemHandle handle = slots[inventorySlot];
  if (!handle || !storage->getStore().isValid(handle)) {
    return false;
  }
  const ItemInstance *inst = storage->getStore().get(handle);
  if (inst == nullptr ||
      inst->rarity < static_cast<uint8_t>(Rarity::Rare)) {
    LOG_WARN("[HeirloomVaultState] Seal rejected: item below Rare.");
    return false;
  }
  if (const ItemSideTableData *side =
          storage->getStore().getSideTable(handle);
      side != nullptr && side->heirloom_active_this_run != 0) {
    LOG_WARN("[HeirloomVaultState] Seal rejected: active heirloom copy.");
    return false;
  }
  const ItemTemplate *tmpl = ItemTemplateRegistry::Get().find(inst->baseId);
  if (tmpl == nullptr || !IsEligibleBackpackItemKind(tmpl->kind)) {
    LOG_WARN("[HeirloomVaultState] Seal rejected: non-equipment item.");
    return false;
  }
  const Rarity rarity = static_cast<Rarity>(inst->rarity);
  HeirloomTemplateMeta meta;
  meta.tier = DeriveHeirloomTier(rarity);
  meta.original_level_requirement = static_cast<uint8_t>(
      std::clamp<int>(inst->itemLevel, 1, 255));
  meta.original_rarity = inst->rarity;
  meta.created_timestamp =
      std::chrono::duration_cast<std::chrono::seconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count();
  meta.display_name = tmpl->name;

  uint16_t sealedSlot = 0;
  const StorageError err = storage->SealHeirloom(
      SlotRef{ContainerKind::Inventory, 0, 0, inventorySlot}, meta,
      &sealedSlot);
  if (err != StorageError::Ok) {
    LOG_WARN("[HeirloomVaultState] SealHeirloom failed at inventory slot {} "
             "(err={}).",
             static_cast<unsigned>(inventorySlot),
             static_cast<int>(err));
    return false;
  }

  m_selectedBagIndex = -1;
  m_selectedIndex = -1;
  LOG_INFO("[HeirloomVaultState] Sealed inventory slot {} into heirloom vault "
           "slot {}.",
           static_cast<unsigned>(inventorySlot),
           static_cast<unsigned>(sealedSlot));
  AfterVaultMutation();
  AchievementSystem::Get().Unlock(AchievementId::FirstHeirloom);
  return true;
}

void HeirloomVaultState::OnRender() {
  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());
  const float alpha = m_fadeAlpha;

  DrawRectangle(0, 0, static_cast<int>(screenW), static_cast<int>(screenH),
                Fade(BLACK, 0.72f * alpha));

  const Rectangle &panel = m_layout.panel;
  DrawRectangleRounded({panel.x - 8, panel.y - 8, panel.width + 16,
                        panel.height + 16},
                       0.02f, 8, Fade(Color{24, 26, 34, 255}, alpha));
  DrawRectangleRoundedLines({panel.x - 8, panel.y - 8, panel.width + 16,
                             panel.height + 16},
                            0.02f, 8, Fade(Color{180, 150, 100, 255}, alpha));

  if (m_mode == Mode::Selection) {
    RenderSelection();
  } else {
    RenderAltar();
  }

  if (m_pendingRemovalSlot.has_value()) {
    RenderRemoveConfirm();
  }
}

void HeirloomVaultState::RenderSelection() {
  const Font font = UISystem::GetFont();
  const float alpha = m_fadeAlpha;
  const Rectangle &panel = m_layout.panel;
  const HeirloomVault *vault = GetVault();

  const char *title = "传家宝宝库";
  DrawCenteredText(font, title, {panel.x, panel.y + 14, panel.width, 36}, 28,
                   GOLD, alpha);
  const char *subtitle = "选择一件传家宝带入新游戏（确认按钮/回车确认，可跳过）";
  DrawCenteredText(font, subtitle,
                   {panel.x, panel.y + 52, panel.width, 24}, 17,
                   LIGHTGRAY, alpha * 0.9f);

  BeginScissorMode(static_cast<int>(m_layout.contentLeft.x),
                   static_cast<int>(m_layout.contentLeft.y),
                   static_cast<int>(m_layout.contentLeft.width),
                   static_cast<int>(m_layout.contentLeft.height));
  const size_t count = vault != nullptr ? vault->size() : 0u;
  for (size_t i = 0; i < count && i < m_layout.vaultRows.size(); ++i) {
    const HeirloomData *data = vault->getHeirloom(i);
    if (data == nullptr) {
      continue;
    }
    const Rectangle &row = m_layout.vaultRows[i];
    if (row.y + row.height < m_layout.contentLeft.y ||
        row.y > m_layout.contentLeft.y + m_layout.contentLeft.height) {
      continue;
    }
    const bool selected = static_cast<int>(i) == m_selectedIndex;
    const bool hovered = static_cast<int>(i) == m_hoveredIndex;
    const Color rarityColor = UIRenderer::GetRarityColor(data->item.rarity);
    const Color bg = selected ? Color{66, 78, 62, 255}
                              : (hovered ? Color{48, 52, 66, 255}
                                         : Color{36, 38, 50, 255});
    DrawRectangleRounded(row, 0.15f, 4, Fade(bg, alpha));
    DrawRectangleRoundedLines(row, 0.15f, 4,
                              Fade(selected ? GOLD : rarityColor, alpha));

    char line[192];
    utils::FormatToBuffer(
        line, "{}   Tier {}   Lv.{}",
        data->heirloom.display_name.empty() ? data->item.name.c_str()
                                            : data->heirloom.display_name.c_str(),
        static_cast<unsigned>(data->heirloom.tier),
        static_cast<unsigned>(data->heirloom.original_level_requirement));
    DrawUiText(font, line, row.x + 14, row.y + 8, 18,
               selected ? WHITE : rarityColor, alpha);

    char sub[128];
    utils::FormatToBuffer(sub, "Lv1 战力 {:.0f}%   Lv50 战力 {:.0f}%",
                          data->effective_power_at_level_1,
                          data->effective_power_at_level_50);
    DrawUiText(font, sub, row.x + 14, row.y + 31, 14, LIGHTGRAY,
               alpha * 0.85f);
  }
  EndScissorMode();

  if (count == 0) {
    const char *empty = "宝库是空的，可直接跳过";
    DrawCenteredText(font, empty, m_layout.contentLeft, 20, GRAY, alpha);
  }

  const bool canConfirm = m_selectedIndex >= 0 &&
                          m_selectedIndex < static_cast<int>(count);
  const Color primaryBorder = canConfirm ? GREEN : GRAY;
  DrawRectangleRounded(m_layout.primaryButton, 0.2f, 4,
                       Fade(Color{40, 60, 44, 255}, alpha));
  DrawRectangleRoundedLines(m_layout.primaryButton, 0.2f, 4,
                            Fade(primaryBorder, alpha));
  DrawCenteredText(font, "确认带入", m_layout.primaryButton, 18,
                   canConfirm ? WHITE : GRAY, alpha);

  DrawRectangleRounded(m_layout.secondaryButton, 0.2f, 4,
                       Fade(Color{60, 44, 44, 255}, alpha));
  DrawRectangleRoundedLines(m_layout.secondaryButton, 0.2f, 4,
                            Fade(RED, alpha));
  DrawCenteredText(font, "跳过", m_layout.secondaryButton, 18, WHITE, alpha);
}

void HeirloomVaultState::RenderAltar() {
  const Font font = UISystem::GetFont();
  const float alpha = m_fadeAlpha;
  const Rectangle &panel = m_layout.panel;
  const HeirloomVault *vault = GetVault();

  DrawCenteredText(font, "传家宝祭坛",
                   {panel.x, panel.y + 14, panel.width, 36}, 28, GOLD, alpha);
  const char *subtitle = "封存稀有及以上装备（消耗原件），或二次确认移除已有传家宝";
  DrawCenteredText(font, subtitle, {panel.x, panel.y + 52, panel.width, 24},
                   17, LIGHTGRAY, alpha * 0.9f);

  DrawUiText(font, "宝库", m_layout.contentLeft.x,
             m_layout.contentLeft.y - 24, 18, GOLD, alpha);
  DrawUiText(font, "背包装备（Rare+）", m_layout.contentRight.x,
             m_layout.contentRight.y - 24, 18, GOLD, alpha);

  const size_t vaultCount = vault != nullptr ? vault->size() : 0u;
  BeginScissorMode(static_cast<int>(m_layout.contentLeft.x),
                   static_cast<int>(m_layout.contentLeft.y),
                   static_cast<int>(m_layout.contentLeft.width),
                   static_cast<int>(m_layout.contentLeft.height));
  for (size_t i = 0; i < vaultCount && i < m_layout.vaultRows.size(); ++i) {
    const HeirloomData *data = vault->getHeirloom(i);
    if (data == nullptr) {
      continue;
    }
    const Rectangle &row = m_layout.vaultRows[i];
    if (row.y + row.height < m_layout.contentLeft.y ||
        row.y > m_layout.contentLeft.y + m_layout.contentLeft.height) {
      continue;
    }
    const bool selected = static_cast<int>(i) == m_selectedIndex;
    const bool hovered = static_cast<int>(i) == m_hoveredIndex;
    const Color rarityColor = UIRenderer::GetRarityColor(data->item.rarity);
    const Color bg = selected ? Color{72, 60, 54, 255}
                              : (hovered ? Color{48, 52, 66, 255}
                                         : Color{36, 38, 50, 255});
    DrawRectangleRounded(row, 0.15f, 4, Fade(bg, alpha));
    DrawRectangleRoundedLines(row, 0.15f, 4,
                              Fade(selected ? GOLD : rarityColor, alpha));
    char line[192];
    utils::FormatToBuffer(
        line, "{}   Tier {}",
        data->heirloom.display_name.empty() ? data->item.name.c_str()
                                            : data->heirloom.display_name.c_str(),
        static_cast<unsigned>(data->heirloom.tier));
    DrawUiText(font, line, row.x + 12, row.y + 7, 17,
               selected ? WHITE : rarityColor, alpha);
    char sub[128];
    utils::FormatToBuffer(
        sub, "原始需求 Lv.{}  槽位 {}",
        static_cast<unsigned>(data->heirloom.original_level_requirement),
        static_cast<unsigned>(data->slot_index));
    DrawUiText(font, sub, row.x + 12, row.y + 30, 14, LIGHTGRAY,
               alpha * 0.85f);
  }
  EndScissorMode();
  if (vaultCount == 0) {
    DrawCenteredText(font, "宝库为空", m_layout.contentLeft, 18, GRAY, alpha);
  }

  BeginScissorMode(static_cast<int>(m_layout.contentRight.x),
                   static_cast<int>(m_layout.contentRight.y),
                   static_cast<int>(m_layout.contentRight.width),
                   static_cast<int>(m_layout.contentRight.height));
  for (size_t i = 0;
       i < m_bagCandidates.size() && i < m_layout.bagRows.size(); ++i) {
    const BagCandidate &cand = m_bagCandidates[i];
    const Rectangle &row = m_layout.bagRows[i];
    if (row.y + row.height < m_layout.contentRight.y ||
        row.y > m_layout.contentRight.y + m_layout.contentRight.height) {
      continue;
    }
    const bool selected = static_cast<int>(i) == m_selectedBagIndex;
    const bool hovered = static_cast<int>(i) == m_hoveredBagIndex;
    const Color rarityColor = UIRenderer::GetRarityColor(cand.rarity);
    const Color bg = selected ? Color{58, 72, 58, 255}
                              : (hovered ? Color{48, 52, 66, 255}
                                         : Color{36, 38, 50, 255});
    DrawRectangleRounded(row, 0.15f, 4, Fade(bg, alpha));
    DrawRectangleRoundedLines(row, 0.15f, 4,
                              Fade(selected ? GOLD : rarityColor, alpha));
    char line[192];
    utils::FormatToBuffer(line, "{}   Lv.{}   Tier {}", cand.name.c_str(),
                          static_cast<unsigned>(cand.itemLevel),
                          static_cast<unsigned>(cand.tier));
    DrawUiText(font, line, row.x + 12, row.y + 12, 17,
               selected ? WHITE : rarityColor, alpha);
  }
  EndScissorMode();
  if (m_bagCandidates.empty()) {
    DrawCenteredText(font, "背包中没有可封存的装备", m_layout.contentRight, 18,
                     GRAY, alpha);
  }

  const bool sealing = m_selectedBagIndex >= 0 &&
                       static_cast<size_t>(m_selectedBagIndex) <
                           m_bagCandidates.size();
  const bool removing = m_selectedIndex >= 0 && !sealing;
  const char *primaryLabel = sealing ? "封存选中装备"
                                     : (removing ? "移除选中传家宝"
                                                 : "请选择物品");
  const bool primaryEnabled = sealing || removing;
  DrawRectangleRounded(m_layout.primaryButton, 0.2f, 4,
                       Fade(sealing ? Color{40, 62, 44, 255}
                                    : Color{64, 44, 44, 255},
                            alpha));
  DrawRectangleRoundedLines(m_layout.primaryButton, 0.2f, 4,
                            Fade(primaryEnabled ? (sealing ? GREEN : RED) : GRAY,
                                 alpha));
  DrawCenteredText(font, primaryLabel, m_layout.primaryButton, 17,
                   primaryEnabled ? WHITE : GRAY, alpha);

  DrawRectangleRounded(m_layout.secondaryButton, 0.2f, 4,
                       Fade(Color{46, 48, 60, 255}, alpha));
  DrawRectangleRoundedLines(m_layout.secondaryButton, 0.2f, 4,
                            Fade(GRAY, alpha));
  DrawCenteredText(font, "关闭", m_layout.secondaryButton, 18, WHITE, alpha);
}

void HeirloomVaultState::RenderRemoveConfirm() {
  const Font font = UISystem::GetFont();
  const float alpha = m_fadeAlpha;
  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());
  const float modalW = 440.0f;
  const float modalH = 220.0f;
  const Rectangle modal = {(screenW - modalW) * 0.5f,
                           (screenH - modalH) * 0.5f, modalW, modalH};

  DrawRectangle(0, 0, static_cast<int>(screenW), static_cast<int>(screenH),
                Fade(BLACK, 0.55f * alpha));
  DrawRectangleRounded(modal, 0.04f, 8, Fade(Color{30, 26, 30, 255}, alpha));
  DrawRectangleRoundedLines(modal, 0.04f, 8, Fade(RED, alpha));

  DrawCenteredText(font, "确认移除传家宝？",
                   {modal.x, modal.y + 22, modal.width, 34}, 24, GOLD, alpha);
  const char *warning = "该操作会永久销毁此传家宝，且不会退回背包。";
  DrawCenteredText(font, warning, {modal.x, modal.y + 70, modal.width, 28},
                   16, LIGHTGRAY, alpha);
  if (m_pendingRemovalSlot.has_value()) {
    char slotLine[96];
    utils::FormatToBuffer(slotLine, "宝库槽位：{}",
                          static_cast<unsigned>(*m_pendingRemovalSlot));
    DrawCenteredText(font, slotLine, {modal.x, modal.y + 102, modal.width, 24},
                     14, GRAY, alpha);
  }

  DrawRectangleRounded(m_layout.confirmYesButton, 0.2f, 4,
                       Fade(Color{80, 40, 40, 255}, alpha));
  DrawRectangleRoundedLines(m_layout.confirmYesButton, 0.2f, 4,
                            Fade(RED, alpha));
  DrawCenteredText(font, "确认销毁", m_layout.confirmYesButton, 17, WHITE,
                   alpha);

  DrawRectangleRounded(m_layout.confirmNoButton, 0.2f, 4,
                       Fade(Color{44, 48, 58, 255}, alpha));
  DrawRectangleRoundedLines(m_layout.confirmNoButton, 0.2f, 4,
                            Fade(GRAY, alpha));
  DrawCenteredText(font, "取消", m_layout.confirmNoButton, 17, WHITE, alpha);
}

} // namespace NoMoreDay
