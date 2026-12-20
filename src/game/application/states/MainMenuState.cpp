#include "game/application/states/MainMenuState.hpp"
#include "game/foundation/data/BiomeTypes.hpp"
#include "game/application/persistence/SaveManager.hpp"
#include "game/application/scene/StateManager.hpp"
#include "game/application/states/GameplayState.hpp"
#include "game/application/states/LoadingState.hpp"
#include "game/application/states/NightmareFloorState.hpp"
#include "game/application/states/HeirloomVaultState.hpp"
#include "game/application/ui/UISystem.hpp"
#include "game/foundation/components/MapComponent.hpp"
#include "game/foundation/components/SceneContext.hpp"
#include "game/foundation/components/WorldLayoutConstants.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/systems/item/DropSystem.hpp"
#include "game/systems/world/CorruptionSystem.hpp"
#include "game/systems/world/LevelManager.hpp"
#include "game/systems/world/PortalSystem.hpp"
#include "engine/render/GPUParticleSystem.hpp"
#include "game/application/ui/UIRenderer.hpp"
#include "engine/resource/UIAssetRegistry.hpp"
#include "engine/resource/ResourceManager.hpp"
#include "core/utils/FmtBuffer.hpp"
#include <algorithm>
#include <filesystem>
#include <memory>
#include <raylib.h>

namespace NoMoreDay {

// 新局/继续读档前复位跨会话的瞬态玩法状态，防止上一局梦魇、裂隙或结算标记泄漏。
void ResetTransientRunState(SharedContext &ctx, bool freshGame) {
  if (!ctx.registry) {
    return;
  }
  auto &registry = *ctx.registry;

  if (freshGame) {
    CorruptionSystem::Get().reset();
  } else {
    CorruptionSystem::Get().resetRun();
  }

  auto &rift = registry.ctx().contains<ActiveDimensionalState>()
                   ? registry.ctx().get<ActiveDimensionalState>()
                   : registry.ctx().emplace<ActiveDimensionalState>();
  const int selectedBaseLevel = freshGame ? 1 : rift.selectedBaseLevel;
  ClearRiftInstanceData(rift);
  rift.selectedBaseLevel = selectedBaseLevel;

  if (!registry.ctx().contains<RiftCompletionPromptState>()) {
    registry.ctx().emplace<RiftCompletionPromptState>();
  }
  registry.ctx().get<RiftCompletionPromptState>().isPending = false;

  registry.ctx().erase<PendingDeathSettlement>();
  registry.ctx().erase<GameplayNoticeState>();
  registry.clear<PendingNightmareFloorTag>();
  registry.clear<PendingDimensionalGateTag>();
  registry.clear<PendingSceneTransition>();

  SyncNightmareContext(registry);
  DropSystem::ResetPendingDrops();
}

MainMenuState::MainMenuState(StateManager &manager, SharedContext &context)
    : IState(manager, context) {
  float screenWidth = (float)GetScreenWidth();
  float screenHeight = (float)GetScreenHeight();

  float btnWidth = 260;
  float btnHeight = 75;
  float centerX = (screenWidth - btnWidth) / 2.0f;

  m_startButton = {
      {centerX, screenHeight * 0.45f, btnWidth, btnHeight}, "NEW GAME", false};
  m_continueButton = {{centerX, screenHeight * 0.45f + 95, btnWidth, btnHeight},
                      "CONTINUE",
                      false};
  m_leaderboardButton = {
      {centerX, screenHeight * 0.45f + 190, btnWidth, btnHeight},
      "排行榜",
      false};
  m_exitButton = {{centerX, screenHeight * 0.45f + 285, btnWidth, btnHeight},
                  "EXIT",
                  false};

  m_hasSave = std::filesystem::exists("saves/slot_0.nmd");
}

void MainMenuState::OnEnter() {
  m_hasSave = std::filesystem::exists("saves/slot_0.nmd");
  // Load main menu background
  m_context->resources->loadTexture(assets::ui::textures::Home_Page.id,
                                    std::string(assets::ui::textures::Home_Page.path));
  m_titleOpacity = 0.0f;
  m_showLeaderboard = false;
  m_loadFailed = false;
  m_loadErrorMessage.clear();
}

void MainMenuState::OnExit() {
  // Cleanup
  systems::GPUParticleSystem::Get().Clear();
}

void MainMenuState::BeginNewGame(std::optional<uint16_t> selectedSlot) {
  SharedContext *ctx = m_context;
  if (ctx != nullptr) {
    ctx->pendingHeirloomGrant = selectedSlot.has_value();
    ctx->pendingHeirloomSlot = selectedSlot.value_or(0);
  }
  auto levelData = std::make_shared<LevelManager::LevelData>();
  auto *levelMgr = m_context->levelManager;

  m_isGameStarting = true;
  m_loadFailed = false;
  m_loadErrorMessage.clear();
  systems::GPUParticleSystem::Get().Clear();

  m_stateManager->ChangeState<LoadingState>(
      [levelMgr, levelData]() {
        *levelData = levelMgr->prepareLevel(NoMoreDay::BiomeID::Town,
                                           LevelManager::DEFAULT_MAP_WIDTH,
                                           LevelManager::DEFAULT_MAP_HEIGHT, 1);
      },
      [levelMgr, levelData, ctx](StateManager &mgr) {
        ctx->registry->clear();
        // 新局必须清空旧角色私有容器，避免上一局背包/装备残留被同步写回。
        if (ctx->itemStorage != nullptr) {
          ctx->itemStorage->clearContainer(ContainerKind::Inventory);
          ctx->itemStorage->clearContainer(ContainerKind::Equipment);
        }
        ResetTransientRunState(*ctx, true);
        levelMgr->activateLevel(std::move(*levelData));
        mgr.ChangeState<GameplayState>(*ctx->renderContext);
      });
}

bool MainMenuState::OnUpdate(float dt) {
  m_titleOpacity = std::min(1.0f, m_titleOpacity + dt * 2.0f);
  m_timer += dt;
  if (!m_isGameStarting) {
    SpawnGPUParticles();
  }

  Vector2 mousePos = GetMousePosition();

  if (m_showLeaderboard) {
    const Rectangle closeBounds = LeaderboardCloseBounds();
    if (IsKeyPressed(KEY_ESCAPE) ||
        (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
         CheckCollisionPointRec(mousePos, closeBounds))) {
      m_showLeaderboard = false;
    }
    return true;
  }

  m_startButton.hovered =
      CheckCollisionPointRec(mousePos, m_startButton.bounds);
  m_continueButton.hovered =
      m_hasSave && !m_loadFailed &&
      CheckCollisionPointRec(mousePos, m_continueButton.bounds);
  m_leaderboardButton.hovered =
      CheckCollisionPointRec(mousePos, m_leaderboardButton.bounds);
  m_exitButton.hovered = CheckCollisionPointRec(mousePos, m_exitButton.bounds);

  if (IsButtonClicked(m_startButton)) {
    // 宝库非空时先进入模态选择界面；选择/跳过完成后再启动新局。
    if (m_context != nullptr && m_context->heirloomVault != nullptr &&
        m_context->heirloomVault->size() > 0) {
      m_stateManager->PushState<HeirloomVaultState>(
          HeirloomVaultState::Mode::Selection,
          [this](std::optional<uint16_t> selectedSlot) {
            BeginNewGame(selectedSlot);
          });
    } else {
      BeginNewGame(std::nullopt);
    }
  } else if (m_hasSave && !m_loadFailed && IsButtonClicked(m_continueButton)) {
    auto levelData = std::make_shared<LevelManager::LevelData>();
    auto *levelMgr = m_context->levelManager;

    SharedContext* ctx = m_context;
    if (ctx != nullptr) {
      // 读档流程不使用新局传家宝发放，清除可能残留的待发放选择。
      ctx->pendingHeirloomGrant = false;
      ctx->pendingHeirloomSlot = 0;
    }
    // Clear menu particles before loading gameplay
    m_isGameStarting = true;
    m_loadFailed = false;
    m_loadErrorMessage.clear();
    systems::GPUParticleSystem::Get().Clear();
    
    // 保留主菜单在下层，读取失败时可直接 Pop 回菜单并显示告警。
    m_stateManager->PushState<LoadingState>(
        [levelMgr, levelData]() {
          *levelData = levelMgr->prepareLevel(
              NoMoreDay::BiomeID::Town,
              LevelManager::DEFAULT_MAP_WIDTH,
              LevelManager::DEFAULT_MAP_HEIGHT, 1);
        },
        [this, ctx, levelMgr, levelData](StateManager &mgr) {
          // 读档失败不得修改任何游戏状态，先校验并加载，成功后再复位瞬态状态。
          if (ctx == nullptr || ctx->saveManager == nullptr ||
              !ctx->saveManager->loadCharacter(*ctx->registry, 0)) {
            LOG_ERROR("MainMenuState: Continue failed; staying on main menu and disabling continue.");
            m_loadFailed = true;
            m_loadErrorMessage =
                "读取存档失败：存档可能已损坏，已禁用继续游戏以防覆盖。";
            m_isGameStarting = false;
            mgr.PopState();
            return;
          }
          m_loadFailed = false;
          m_loadErrorMessage.clear();
          ResetTransientRunState(*ctx, false);
          // 2. Activate level (spawns level entities like portals and stashes into the registry)
          levelMgr->activateLevel(std::move(*levelData));
          mgr.ClearStates();
          mgr.PushState<GameplayState>(*ctx->renderContext);
        });
  } else if (IsButtonClicked(m_leaderboardButton)) {
    m_leaderboardEntries = LeaderboardSystem::Get().getTopByFloor(10);
    m_showLeaderboard = true;
  } else if (IsButtonClicked(m_exitButton)) {
    m_stateManager
        ->PopState(); // Popping the last state will exit the game loop
  }

  return true;
}

void MainMenuState::OnRender() {
  ClearBackground(BLACK);

  // Draw Background
  Texture2D bg = m_context->resources->getTexture(assets::ui::textures::Home_Page.id);
  if (bg.id > 0) {
      Rectangle source = {0.0f, 0.0f, (float)bg.width, (float)bg.height};
      Rectangle dest = {0.0f, 0.0f, (float)GetScreenWidth(), (float)GetScreenHeight()};
      DrawTexturePro(bg, source, dest, {0.0f, 0.0f}, 0.0f, WHITE);
      
      // Localized masks are now handled inside DrawButton
      // particles are rendered at the end of OnRender
  }

  Font font = UISystem::GetFont();

  // Draw Buttons
  DrawButton(m_startButton);
  DrawButton(m_continueButton, m_hasSave && !m_loadFailed);
  DrawButton(m_leaderboardButton);
  DrawButton(m_exitButton);

  if (m_loadFailed && !m_loadErrorMessage.empty()) {
    const float scale = std::max(0.01f, UIRenderer::GetScale());
    const float errorFontSize = 20.0f;
    const Vector2 errorSize =
        MeasureTextEx(font, m_loadErrorMessage.c_str(), errorFontSize, 1.0f);
    const float errorX =
        (GetScreenWidth() - errorSize.x) * 0.5f;
    const float errorY = m_startButton.bounds.y - 48.0f;
    UIRenderer::DrawTextUI(font, m_loadErrorMessage.c_str(), errorX / scale,
                           errorY / scale, errorFontSize / scale,
                           Color{255, 110, 110, 255}, 1.0f);
  }

  // 1. Dynamic GPU Particles (Ink/Ash)
  // Correct camera for 1:1 Screen Space rendering
  Camera2D menuCamera = { 0 };
  menuCamera.target = { 0, 0 };
  menuCamera.offset = { 0, 0 };
  menuCamera.rotation = 0.0f;
  menuCamera.zoom = 1.0f; 
  
  auto& ps = systems::GPUParticleSystem::Get();
  if (!m_isGameStarting && ps.IsInitialized()) {
      ps.Render(menuCamera);
  } else if (!ps.IsInitialized()) {
      LOG_LIMITED_WARN(5.0f, "MainMenuState: GPUParticleSystem NOT initialized during render!");
  }

  // Draw Title -- 跳过，因为背景图有文字显示
  // const char *title = "NOMOREDAY";
  // float fontSize = 80.0f;
  // float titleWidth = IsFontValid(font)
  //                        ? MeasureTextEx(font, title, fontSize, 1.0f).x
  //                        : (float)MeasureText(title, (int)fontSize);

  // if (IsFontValid(font)) {
  //   DrawTextEx(
  //       font, title,
  //       {(GetScreenWidth() - titleWidth) / 2.0f, GetScreenHeight() * 0.2f},
  //       fontSize, 1.0f, Fade(RED, m_titleOpacity));
  // } else {
  //   DrawText(title, (int)(GetScreenWidth() - titleWidth) / 2,
  //            (int)(GetScreenHeight() * 0.2f), (int)fontSize,
  //            Fade(RED, m_titleOpacity));
  // }

  // Draw Buttons
  // Buttons already drawn above now
  // 按钮已在上方提前绘制，确保它们在粒子下方层级
  // DrawButton(m_startButton);
  // DrawButton(m_continueButton, m_hasSave);
  // DrawButton(m_exitButton);

  // Version Info
  const char *ver = "v0.1 Alpha - State Manager Demo";
  float verSize = 20.0f;
  if (IsFontValid(font)) {
    DrawTextEx(font, ver, {10.0f, GetScreenHeight() - 25.0f}, verSize, 1.0f,
               DARKGRAY);
  } else {
    DrawText(ver, 10, GetScreenHeight() - 25, (int)verSize, DARKGRAY);
  }

  if (m_showLeaderboard) {
    RenderLeaderboard();
  }
}

Rectangle MainMenuState::LeaderboardCloseBounds() const {
  return {GetScreenWidth() * 0.5f - 70.0f,
          GetScreenHeight() * 0.5f + 210.0f, 140.0f, 42.0f};
}

void MainMenuState::RenderLeaderboard() const {
  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());
  const float panelW = 720.0f;
  const float panelH = 520.0f;
  const float panelX = (screenW - panelW) * 0.5f;
  const float panelY = (screenH - panelH) * 0.5f;
  const float scale = std::max(0.01f, UIRenderer::GetScale());
  const Font font = UISystem::GetFont();

  auto drawText = [&](const char *text, float x, float y, float fontSize,
                      Color color) {
    UIRenderer::DrawTextUI(font, text, x / scale, y / scale, fontSize / scale,
                           color, 1.0f);
  };

  DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(),
                Color{0, 0, 0, 180});
  DrawRectangleRounded({panelX, panelY, panelW, panelH}, 0.04f, 8,
                       Color{24, 28, 38, 255});
  DrawRectangleRoundedLinesEx({panelX, panelY, panelW, panelH}, 0.04f, 8,
                              2.0f, Color{150, 140, 110, 255});

  char line[256];
  drawText("排行榜 · 最高层数 Top 10", panelX + 28.0f, panelY + 20.0f, 28.0f,
           GOLD);
  drawText("排名    玩家                 最高层数    峰值 DPS    腐化",
           panelX + 32.0f, panelY + 70.0f, 16.0f, LIGHTGRAY);

  if (m_leaderboardEntries.empty()) {
    drawText("暂无记录", panelX + 32.0f, panelY + 120.0f, 20.0f, GRAY);
  } else {
    float rowY = panelY + 110.0f;
    for (size_t i = 0; i < m_leaderboardEntries.size() && i < 10; ++i) {
      const auto &entry = m_leaderboardEntries[i];
      utils::FormatToBuffer(line, "#{:<2}    {:<20} {:>8}    {:>8.1f}    {}",
                            i + 1, entry.player_name, entry.highest_floor,
                            entry.peak_dps, entry.corruption_reached);
      drawText(line, panelX + 32.0f, rowY, 18.0f,
               i == 0 ? Color{255, 215, 0, 255} : RAYWHITE);
      rowY += 30.0f;
    }
  }

  const Rectangle closeBounds = LeaderboardCloseBounds();
  const bool hovered =
      CheckCollisionPointRec(GetMousePosition(), closeBounds);
  DrawRectangleRounded(closeBounds, 0.2f, 4,
                       hovered ? Color{95, 100, 115, 255}
                               : Color{65, 70, 85, 255});
  DrawRectangleRoundedLinesEx(closeBounds, 0.2f, 4, 2.0f, RAYWHITE);
  const char *closeLabel = "关闭";
  const float closeFontSize = 20.0f;
  const Vector2 closeSize =
      MeasureTextEx(font, closeLabel, closeFontSize, 1.0f);
  UIRenderer::DrawTextUI(
      font, closeLabel,
      (closeBounds.x + (closeBounds.width - closeSize.x) * 0.5f) / scale,
      (closeBounds.y + (closeBounds.height - closeSize.y) * 0.5f) / scale,
      closeFontSize / scale, WHITE, 1.0f);
}

void MainMenuState::DrawButton(const Button &btn, bool enabled) {
  Texture2D tex = m_context->resources->getTexture(assets::ui::textures::Button_Menu.id);
  
  // Localized Pulsating Mask behind the button (Elliptical for better button coverage)
  // 按钮背后的局部脉动遮罩（强化阴影以应对亮色背景，并改为椭圆范围）
  float breathe = (sinf(m_timer * 1.5f) + 1.0f) * 0.5f;
  float shadowAlpha = 0.5f + breathe * 0.2f; // Increased from 0.35
  
  Vector2 center = {btn.bounds.x + btn.bounds.width / 2.0f, btn.bounds.y + btn.bounds.height / 2.0f};
  
  // Use multiple overlapping circles to approximate an ellipse for better coverage
  // 使用多个重叠圆来模拟椭圆阴影，确保完全覆盖按钮区域
  for (float offset : {-60.0f, 0.0f, 60.0f}) {
      DrawCircleGradient(Vector2{center.x + offset, center.y}, btn.bounds.height * 1.2f, Fade(BLACK, shadowAlpha * 0.6f), Fade(BLACK, 0.0f));
  }

  // Central core shadow
  DrawCircleGradient(center, btn.bounds.width * 0.6f, Fade(BLACK, shadowAlpha), Fade(BLACK, 0.0f));

  // Use a slightly darker tint for the button texture to make the light text pop
  Color tint = enabled ? Color{160, 160, 160, 255} : GRAY;
  bool isPressed = enabled && btn.hovered && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
  Color textColor = enabled ? (isPressed ? components::Colors::MENU_BTN_TEXT_PRESS : (btn.hovered ? components::Colors::MENU_BTN_TEXT_HOVER : components::Colors::MENU_BTN_TEXT_NORMAL)) : LIGHTGRAY;

  UIRenderer::DrawButton(
      UISystem::GetFont(),
      tex,
      btn.bounds,
      btn.text.c_str(),
      32.0f,
      textColor,
      tint,
      enabled && btn.hovered,
      isPressed
  );
}

bool MainMenuState::IsButtonClicked(const Button &btn) {
  return btn.hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

void MainMenuState::SpawnGPUParticles() {
    static float spawnTimer = 0.0f;
    spawnTimer += GetFrameTime();
    
    // Physics Flags (Subtle drift only)
    const uint32_t FLAG_NO_DRAG = 1 << 8;
    const uint32_t FLAG_WANDER  = 1 << 9;
    const uint32_t FLAG_SINE_X  = 1 << 10;
    
    if (spawnTimer > 0.08f) { // Faster spawn to fill space
        spawnTimer = 0.0f;
        auto& ps = systems::GPUParticleSystem::Get();
        if (!ps.IsInitialized()) return;

        int count = GetRandomValue(2, 4); 
        
        for (int i = 0; i < count; ++i) {
            components::GPUParticle p;
            
            // Spawn across the whole screen width, mostly from edges
            p.position = { 
                (float)GetRandomValue(-100, GetScreenWidth() + 100), 
                (float)GetRandomValue(-100, GetScreenHeight() + 100) 
            };
            
            // Very slow drift
            p.velocity = { (float)GetRandomValue(-25, 25), (float)GetRandomValue(-20, 10) };
            p.acceleration = { 0, 0 };
            
            int typeRoll = GetRandomValue(0, 100);
            if (typeRoll < 50) {
                // Faint Ink Dust (Darker, slightly larger)
                p.color = {30, 30, 40, (unsigned char)GetRandomValue(120, 180)}; 
                p.flags = 0 | FLAG_NO_DRAG | FLAG_WANDER; 
                p.scale = (float)GetRandomValue(6, 12); 
            } else {
                // Faint Spirit Dust (Pale Cyan, smaller glow)
                p.color = {180, 245, 255, (unsigned char)GetRandomValue(100, 160)}; 
                p.flags = 1 | FLAG_NO_DRAG | FLAG_SINE_X;
                p.scale = (float)GetRandomValue(4, 8); 
            }
            
            p.lifetime = (float)GetRandomValue(12, 25);
            p.maxLifetime = p.lifetime;
            p.growthRate = 0.02f; // Slight growth instead of shrinking to keep visible
            ps.Emit(p);
        }
    }
}

} // namespace NoMoreDay
