#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/NemesisComponent.hpp"
#include "game/application/states/GameplayStateInternal.hpp"
#include "game/application/states/NightmareFloorState.hpp"

namespace NoMoreDay {

void GameplayState::EnsurePlayerHasDimensionalFragment(entt::registry& registry,
                                                       entt::entity player) {
  if (!registry.valid(player)) {
    return;
  }
  auto* inv = registry.try_get<InventoryComponent>(player);
  if (!inv) {
    return;
  }

  for (auto itemEntity : inv->items) {
    if (registry.valid(itemEntity) &&
        registry.all_of<NoMoreDay::MapFragmentComponent>(itemEntity)) {
      return;
    }
  }

  auto frag = registry.create();
  auto& item = registry.emplace<NoMoreDay::ItemComponent>(frag);
  item.name = "Empty Dimensional Fragment";
  item.rarity = NoMoreDay::Rarity::Common;
  item.type = NoMoreDay::ItemType::Material;

  registry.emplace<NoMoreDay::MapFragmentComponent>(frag);
  registry.emplace<NoMoreDay::MapFragmentTag>(frag);
  registry.emplace<PersistentTag>(frag);
  registry.emplace<LootTag>(frag);

  if (InventorySystem::pickUpItem(registry, player, frag)) {
    LOG_INFO("Granted default Dimensional Fragment to player.");
  } else {
    LOG_WARN("Inventory full! Could not grant default fragment.");
    registry.destroy(frag);
  }
}

void GameplayState::OpenDimensionalLevelSelect(entt::registry& registry,
                                               entt::entity player) {
  if (!registry.valid(player)) {
    auto players = registry.view<PlayerTag>();
    if (players.begin() != players.end()) {
      player = players.front();
    }
  }
  EnsurePlayerHasDimensionalFragment(registry, player);
  m_stateManager->PushState<DimensionalLevelSelectState>();
  LOG_INFO("Pushed DimensionalLevelSelectState");
}

void GameplayState::ClearActiveRiftForNewRun(entt::registry& registry) {
  if (!registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
    return;
  }
  auto& state = registry.ctx().get<NoMoreDay::ActiveDimensionalState>();
  const int preservedBaseLevel = state.selectedBaseLevel;
  NoMoreDay::ClearRiftInstanceData(state);
  state.selectedBaseLevel = preservedBaseLevel;
}

bool GameplayState::HandleRiftDialogs(entt::registry& registry) {
  const Vector2 mouse = GetMousePosition();
  const bool mouseReleased = IsMouseButtonReleased(MOUSE_LEFT_BUTTON);
  const bool escapePressed = IsKeyPressed(KEY_ESCAPE);

  auto startNightmareFromGate = [&](const char* source) {
    LOG_INFO("Starting Endless Nightmare from {} dialog.", source);
    m_showGateStartNewConfirmDialog = false;
    m_showGateResumeOrNewDialog = false;
    m_showRiftCompletedDialog = false;
    m_gateDialogPlayer = entt::null;
    if (!StartNightmareRun(registry, m_context->sceneManager, 1u)) {
      LOG_WARN("Failed to start Endless Nightmare from {}.", source);
    }
  };

  if (m_showGateStartNewConfirmDialog) {
    Rectangle confirmRect{GetScreenWidth() * 0.5f - 260.0f,
                          GetScreenHeight() * 0.5f + 30.0f, 160.0f, 44.0f};
    Rectangle nightmareRect{GetScreenWidth() * 0.5f - 80.0f,
                            GetScreenHeight() * 0.5f + 30.0f, 160.0f, 44.0f};
    Rectangle cancelRect{GetScreenWidth() * 0.5f + 100.0f,
                         GetScreenHeight() * 0.5f + 30.0f, 160.0f, 44.0f};

    if (escapePressed) {
      LOG_INFO("Start New confirmation cancelled.");
      m_showGateStartNewConfirmDialog = false;
      m_showGateResumeOrNewDialog = true;
      return true;
    }
    if (mouseReleased && CheckCollisionPointRec(mouse, confirmRect)) {
      LOG_WARN("Player confirmed starting a new rift. Existing run will be destroyed.");
      ClearActiveRiftForNewRun(registry);
      OpenDimensionalLevelSelect(registry, m_gateDialogPlayer);
      m_showGateStartNewConfirmDialog = false;
      m_showGateResumeOrNewDialog = false;
      m_gateDialogPlayer = entt::null;
    } else if (mouseReleased && CheckCollisionPointRec(mouse, nightmareRect)) {
      // 进入无尽梦魇无需先确认销毁当前裂隙，直接重置裂隙实例并启动梦魇。
      startNightmareFromGate("start-new confirm");
    } else if (mouseReleased && CheckCollisionPointRec(mouse, cancelRect)) {
      LOG_INFO("Start New confirmation cancelled.");
      m_showGateStartNewConfirmDialog = false;
      m_showGateResumeOrNewDialog = true;
    }
    return true;
  }

  if (m_showGateResumeOrNewDialog) {
    Rectangle resumeRect{GetScreenWidth() * 0.5f - 280.0f,
                         GetScreenHeight() * 0.5f + 30.0f, 128.0f, 44.0f};
    Rectangle startNewRect{GetScreenWidth() * 0.5f - 136.0f,
                           GetScreenHeight() * 0.5f + 30.0f, 128.0f, 44.0f};
    Rectangle nightmareRect{GetScreenWidth() * 0.5f + 8.0f,
                            GetScreenHeight() * 0.5f + 30.0f, 152.0f, 44.0f};
    Rectangle cancelRect{GetScreenWidth() * 0.5f + 176.0f,
                         GetScreenHeight() * 0.5f + 30.0f, 104.0f, 44.0f};

    if (escapePressed) {
      LOG_INFO("Dimensional Gate action cancelled.");
      m_showGateResumeOrNewDialog = false;
      m_gateDialogPlayer = entt::null;
      return true;
    }
    if (mouseReleased && CheckCollisionPointRec(mouse, resumeRect)) {
      if (registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
        const auto& state = registry.ctx().get<NoMoreDay::ActiveDimensionalState>();
        if (NoMoreDay::HasInProgressRift(state)) {
          LOG_INFO("Resuming active rift: biome={}, depth={}", static_cast<int>(state.biome),
                   state.currentDepth);
          if (m_context->sceneManager) {
            m_context->sceneManager->RequestTransition(state.biome, state.currentDepth, EntranceId::RiftResume);
          }
        } else {
          LOG_WARN("Resume clicked but no in-progress rift found. Falling back to new run.");
          OpenDimensionalLevelSelect(registry, m_gateDialogPlayer);
        }
      } else {
        OpenDimensionalLevelSelect(registry, m_gateDialogPlayer);
      }
      m_showGateResumeOrNewDialog = false;
      m_gateDialogPlayer = entt::null;
    } else if (mouseReleased && CheckCollisionPointRec(mouse, startNewRect)) {
      m_showGateResumeOrNewDialog = false;
      m_showGateStartNewConfirmDialog = true;
    } else if (mouseReleased && CheckCollisionPointRec(mouse, nightmareRect)) {
      startNightmareFromGate("resume/new");
    } else if (mouseReleased && CheckCollisionPointRec(mouse, cancelRect)) {
      LOG_INFO("Dimensional Gate action cancelled.");
      m_showGateResumeOrNewDialog = false;
      m_gateDialogPlayer = entt::null;
    }
    return true;
  }

  if (m_showRiftCompletedDialog) {
    const Rectangle panel{GetScreenWidth() * 0.5f - 240.0f,
                          GetScreenHeight() * 0.5f - 105.0f, 480.0f, 200.0f};
    const Rectangle continueRect{panel.x + 24.0f, panel.y + 130.0f, 140.0f,
                                 44.0f};
    const Rectangle nightmareRect{panel.x + 180.0f, panel.y + 130.0f, 152.0f,
                                  44.0f};
    const Rectangle townRect{panel.x + 348.0f, panel.y + 130.0f, 108.0f, 44.0f};

    auto clearRiftPrompt = [&]() {
      if (registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
        auto& state = registry.ctx().get<NoMoreDay::ActiveDimensionalState>();
        const int preservedBaseLevel = state.selectedBaseLevel;
        NoMoreDay::ClearRiftInstanceData(state);
        state.selectedBaseLevel = preservedBaseLevel;
      }
      if (!registry.ctx().contains<RiftCompletionPromptState>()) {
        registry.ctx().emplace<RiftCompletionPromptState>();
      }
      registry.ctx().get<RiftCompletionPromptState>().isPending = false;
      m_showRiftCompletedDialog = false;
    };

    auto returnToTownFromCompletedDialog = [&]() {
      clearRiftPrompt();
      if (m_context->sceneManager) {
        m_context->sceneManager->ClearOriginInfo();
        m_context->sceneManager->RequestTransition(BiomeID::Town, 1, EntranceId::RiftCompleteReturn);
      }
      LOG_INFO("Rift cycle completed and player chose return to town.");
    };

    if (escapePressed) {
      returnToTownFromCompletedDialog();
      return true;
    }
    if (mouseReleased && CheckCollisionPointRec(mouse, continueRect)) {
      clearRiftPrompt();
      LOG_INFO("Rift cycle completed. Entering MosaicEditorState for a new cycle.");
      m_stateManager->PushState<MosaicEditorState>();
    } else if (mouseReleased && CheckCollisionPointRec(mouse, nightmareRect)) {
      clearRiftPrompt();
      LOG_INFO("Rift cycle completed. Starting Endless Nightmare from floor 1.");
      if (!StartNightmareRun(registry, m_context->sceneManager, 1u)) {
        LOG_WARN("Failed to start Endless Nightmare from rift completion dialog.");
      }
    } else if (mouseReleased && CheckCollisionPointRec(mouse, townRect)) {
      returnToTownFromCompletedDialog();
    }
    return true;
  }

  return false;
}

void GameplayState::RenderRiftDialogs() {
  Font uiFont = UISystem::GetFont();

  auto drawSimpleButton = [&uiFont](const Rectangle& rect, const char* label, Color fill) {
    const Vector2 mouse = GetMousePosition();
    const bool hovered = CheckCollisionPointRec(mouse, rect);
    const Color tint = hovered ? ColorAlpha(fill, 0.85f) : fill;
    DrawRectangleRounded(rect, 0.2f, 4, tint);
    DrawRectangleRoundedLinesEx(rect, 0.2f, 4, 2.0f, RAYWHITE);
    const Vector2 textSize = MeasureTextEx(uiFont, label, 20.0f, 1.0f);
    DrawTextEx(uiFont, label,
               {rect.x + (rect.width - textSize.x) * 0.5f, rect.y + (rect.height - textSize.y) * 0.5f},
               20.0f, 1.0f, WHITE);
  };

  if (m_showGateResumeOrNewDialog) {
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Color{0, 0, 0, 170});
    const Rectangle panel{GetScreenWidth() * 0.5f - 280.0f, GetScreenHeight() * 0.5f - 110.0f,
                          560.0f, 200.0f};
    DrawRectangleRounded(panel, 0.08f, 8, Color{28, 32, 44, 250});
    DrawRectangleRoundedLinesEx(panel, 0.08f, 8, 2.0f, SKYBLUE);
    const char* title = "发现进行中的维度裂隙";
    const Vector2 titleSize = MeasureTextEx(uiFont, title, 24.0f, 1.0f);
    DrawTextEx(uiFont, title, {panel.x + (panel.width - titleSize.x) * 0.5f, panel.y + 30.0f},
               24.0f, 1.0f, WHITE);
    const char* subtitle = "请选择继续当前裂隙、开始新裂隙或直接进入无尽梦魇";
    const Vector2 subtitleSize = MeasureTextEx(uiFont, subtitle, 18.0f, 1.0f);
    DrawTextEx(uiFont, subtitle,
               {panel.x + (panel.width - subtitleSize.x) * 0.5f, panel.y + 72.0f},
               18.0f, 1.0f, LIGHTGRAY);
    drawSimpleButton(Rectangle{panel.x + 0.0f, panel.y + 140.0f, 128.0f, 44.0f}, "继续", DARKGREEN);
    drawSimpleButton(Rectangle{panel.x + 144.0f, panel.y + 140.0f, 128.0f, 44.0f}, "新开", MAROON);
    drawSimpleButton(Rectangle{panel.x + 288.0f, panel.y + 140.0f, 152.0f, 44.0f}, "进入无尽梦魇",
                     Color{110, 45, 150, 255});
    drawSimpleButton(Rectangle{panel.x + 456.0f, panel.y + 140.0f, 104.0f, 44.0f}, "取消", DARKGRAY);
  }

  if (m_showGateStartNewConfirmDialog) {
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Color{0, 0, 0, 180});
    const Rectangle panel{GetScreenWidth() * 0.5f - 260.0f, GetScreenHeight() * 0.5f - 115.0f,
                          520.0f, 210.0f};
    DrawRectangleRounded(panel, 0.08f, 8, Color{45, 28, 28, 250});
    DrawRectangleRoundedLinesEx(panel, 0.08f, 8, 2.0f, ORANGE);
    const char* title = "确认开始新裂隙?";
    const Vector2 titleSize = MeasureTextEx(uiFont, title, 28.0f, 1.0f);
    DrawTextEx(uiFont, title, {panel.x + (panel.width - titleSize.x) * 0.5f, panel.y + 30.0f},
               28.0f, 1.0f, WHITE);
    const char* subtitle = "当前裂隙进度将被销毁；进入无尽梦魇无需先确认销毁";
    const Vector2 subtitleSize = MeasureTextEx(uiFont, subtitle, 19.0f, 1.0f);
    DrawTextEx(uiFont, subtitle,
               {panel.x + (panel.width - subtitleSize.x) * 0.5f, panel.y + 78.0f},
               19.0f, 1.0f, GOLD);
    drawSimpleButton(Rectangle{panel.x + 0.0f, panel.y + 145.0f, 160.0f, 44.0f}, "确认新开", MAROON);
    drawSimpleButton(Rectangle{panel.x + 180.0f, panel.y + 145.0f, 160.0f, 44.0f}, "进入无尽梦魇",
                     Color{110, 45, 150, 255});
    drawSimpleButton(Rectangle{panel.x + 360.0f, panel.y + 145.0f, 160.0f, 44.0f}, "返回", DARKGRAY);
  }

  if (m_showRiftCompletedDialog) {
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Color{0, 0, 0, 170});
    const Rectangle panel{GetScreenWidth() * 0.5f - 240.0f, GetScreenHeight() * 0.5f - 105.0f,
                          480.0f, 200.0f};
    DrawRectangleRounded(panel, 0.08f, 8, Color{25, 40, 35, 245});
    DrawRectangleRoundedLinesEx(panel, 0.08f, 8, 2.0f, GREEN);
    DrawTextEx(uiFont, "本轮维度挑战已完成", {panel.x + 125.0f, panel.y + 34.0f},
               28.0f, 1.0f, WHITE);
    DrawTextEx(uiFont, "可继续重拼接、挑战无尽梦魇或回城", {panel.x + 76.0f, panel.y + 74.0f},
               20.0f, 1.0f, LIGHTGRAY);
    drawSimpleButton(Rectangle{panel.x + 24.0f, panel.y + 130.0f, 140.0f, 44.0f}, "继续重拼接", DARKGREEN);
    drawSimpleButton(Rectangle{panel.x + 180.0f, panel.y + 130.0f, 152.0f, 44.0f}, "进入无尽梦魇", Color{110, 45, 150, 255});
    drawSimpleButton(Rectangle{panel.x + 348.0f, panel.y + 130.0f, 108.0f, 44.0f}, "回城", DARKBLUE);
  }
}

void GameplayState::RenderNightmareHud() {
  auto& registry = *m_context->registry;
  Font uiFont = UISystem::GetFont();
  char buf[160];

  if (const auto* snapshot = registry.ctx().find<NightmareRuntimeSnapshot>();
      snapshot && snapshot->isActive) {
    const Rectangle panel{24.0f, 120.0f, 296.0f, 98.0f};
    DrawRectangleRounded(panel, 0.12f, 8, Color{20, 24, 36, 205});
    DrawRectangleRoundedLinesEx(panel, 0.12f, 8, 2.0f, Color{170, 110, 230, 220});
    utils::FormatToBuffer(buf, "无尽梦魇  ·  第 {} 层", snapshot->currentFloor);
    DrawTextEx(uiFont, buf, {panel.x + 14.0f, panel.y + 10.0f}, 20.0f, 1.0f, GOLD);
    utils::FormatToBuffer(buf, "腐化 {}  ·  峰值 DPS {:.1f}", snapshot->corruption,
                          snapshot->peakDps);
    DrawTextEx(uiFont, buf, {panel.x + 14.0f, panel.y + 42.0f}, 17.0f, 1.0f, SKYBLUE);
    utils::FormatToBuffer(buf, "属性 ×{:.2f}  ·  生命 ×{:.2f}",
                          snapshot->statMultiplier, snapshot->healthMultiplier);
    DrawTextEx(uiFont, buf, {panel.x + 14.0f, panel.y + 68.0f}, 15.0f, 1.0f, LIGHTGRAY);
  }

  // 存活宿敌面板：仅展示当前场景中真实存在的梦魇宿敌及其血量。
  float nemesisY = 120.0f;
  int displayedNemesis = 0;
  auto nemesisView = registry.view<NemesisTag, HealthComponent>();
  for (auto entity : nemesisView) {
    if (displayedNemesis >= 4) {
      break;
    }
    const auto &health = nemesisView.get<HealthComponent>(entity);
    const Rectangle panel{static_cast<float>(GetScreenWidth()) - 324.0f, nemesisY,
                          300.0f, 62.0f};
    DrawRectangleRounded(panel, 0.14f, 8, Color{34, 16, 22, 205});
    DrawRectangleRoundedLinesEx(panel, 0.14f, 8, 2.0f, Color{220, 80, 90, 220});

    static const std::string kNemesisFallbackName = "宿敌";
    const auto *nemesisComp = registry.try_get<NemesisComponent>(entity);
    const std::string &displayName =
        (nemesisComp && !nemesisComp->display_name.empty())
            ? nemesisComp->display_name
            : kNemesisFallbackName;
    DrawTextEx(uiFont, displayName.c_str(),
               {panel.x + 12.0f, panel.y + 7.0f}, 17.0f, 1.0f, Color{255, 170, 170, 255});
    utils::FormatToBuffer(buf, "{:.0f} / {:.0f}", health.current, health.max);
    DrawTextEx(uiFont, buf, {panel.x + 190.0f, panel.y + 7.0f}, 16.0f, 1.0f, WHITE);
    const float ratio =
        health.max > 0.0f ? std::min(1.0f, std::max(0.0f, health.current / health.max))
                          : 0.0f;
    const Rectangle barBg{panel.x + 12.0f, panel.y + 36.0f, panel.width - 24.0f, 14.0f};
    DrawRectangleRounded(barBg, 0.4f, 6, Color{60, 24, 30, 230});
    if (ratio > 0.0f) {
      DrawRectangleRounded(Rectangle{barBg.x, barBg.y, barBg.width * ratio, barBg.height},
                           0.4f, 6, Color{210, 60, 70, 255});
    }
    nemesisY += 72.0f;
    ++displayedNemesis;
  }

  if (const auto* notice = registry.ctx().find<GameplayNoticeState>();
      notice && notice->remaining > 0.0f && !notice->text.empty()) {
    const float alpha = std::min(1.0f, notice->remaining * 2.0f);
    const Vector2 textSize = MeasureTextEx(uiFont, notice->text.c_str(), 22.0f, 1.0f);
    const Rectangle panel{(GetScreenWidth() - (textSize.x + 64.0f)) * 0.5f,
                          GetScreenHeight() - 190.0f, textSize.x + 64.0f, 52.0f};
    DrawRectangleRounded(panel, 0.25f, 8, ColorAlpha(Color{14, 16, 24, 230}, alpha));
    DrawRectangleRoundedLinesEx(panel, 0.25f, 8, 2.0f, ColorAlpha(GOLD, alpha));
    DrawTextEx(uiFont, notice->text.c_str(),
               {panel.x + 32.0f, panel.y + (panel.height - textSize.y) * 0.5f}, 22.0f, 1.0f,
               ColorAlpha(WHITE, alpha));
  }
}

void GameplayState::RenderMapAffixOverlay() {
  auto &registry = *m_context->registry;
  if (!registry.ctx().contains<NoMoreDay::ActiveDimensionalState>())
    return;

  const auto &state = registry.ctx().get<NoMoreDay::ActiveDimensionalState>();
  if (!state.isActive)
    return;

  // Draw Background
  float width = 350.0f;
  float height = 450.0f;
  float x = (GetScreenWidth() - width) / 2.0f;
  float y = (GetScreenHeight() - height) / 2.0f;

  DrawRectangleRounded(Rectangle{x, y, width, height}, 0.05f, 8,
                       ColorAlpha(BLACK, 0.85f));
  DrawRectangleRoundedLinesEx(Rectangle{x, y, width, height}, 0.05f, 8, 2.0f,
                              DARKGRAY);

  Font font = UISystem::GetFont();
  UIRenderer::DrawTextUI(font, "当前维度概览 (Map Modifiers)", x + 20, y + 20,
                         20, GOLD, 1.0f);

  float ly = y + 60;
  char buf[128];

  // 0. Depth Info
  utils::FormatToBuffer(buf, "当前深度 (Layer): {} / {}", state.currentDepth,
                        state.maxDepth);
  UIRenderer::DrawTextUI(font, buf, x + 25, ly, 18, SKYBLUE, 1.0f);
  ly += 25;

  // 1. Difficulty
  utils::FormatToBuffer(buf, "难度系数 (DS): {}", state.difficultyScore);
  UIRenderer::DrawTextUI(font, buf, x + 25, ly, 18, RED, 1.0f);
  ly += 25;

  // 1.1 Kill Counter
  utils::FormatToBuffer(buf, "击杀计数 (Kills): {}", state.killCounter);
  UIRenderer::DrawTextUI(font, buf, x + 25, ly, 16, WHITE, 1.0f);
  ly += 25;

  // 2. Rewards
  utils::FormatToBuffer(buf, "物品寻宝率 (Rarity): +{:.0f}%",
                        state.calculatedRarity * 100.0f);
  UIRenderer::DrawTextUI(font, buf, x + 25, ly, 16,
                         components::Colors::RARITY_LEGENDARY, 1.0f);
  ly += 20;

  utils::FormatToBuffer(buf, "物品数量 (Quantity): +{:.0f}%",
                        state.calculatedQuantity * 100.0f);
  UIRenderer::DrawTextUI(font, buf, x + 25, ly, 16,
                         components::Colors::RARITY_EPIC, 1.0f);
  ly += 25;

  DrawLine(x + 20, ly, x + width - 20, ly, GRAY);
  ly += 15;

  UIRenderer::DrawTextUI(font, "挑战词缀 (Active Challenges):", x + 25, ly,
                         16, LIGHTGRAY, 1.0f);
  ly += 25;

  // 3. Cached Aggregated Affixes
  for (const auto &agg : state.aggregatedAffixes) {
    std::string desc =
        MapAffixRegistry::FormatDescription(agg.type, agg.totalValue);

    Color color = WHITE;
    if (agg.category == MapAffixCategory::Debuff)
      color = RED;
    else if (agg.category == MapAffixCategory::Buff)
      color = GREEN;

    UIRenderer::DrawTextUI(font, desc.c_str(), x + 30, ly, 14, color, 1.0f);
    ly += 18;

    if (ly > y + height - 30) {
      UIRenderer::DrawTextUI(font, "...", x + 30, ly, 14, GRAY, 1.0f);
      break;
    }
  }
}

} // namespace NoMoreDay
