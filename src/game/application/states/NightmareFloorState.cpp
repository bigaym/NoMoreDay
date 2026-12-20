// src/game/application/states/NightmareFloorState.cpp
// 无尽梦魇层间过渡界面与状态层闭环辅助实现
#include "game/application/states/AchievementSystem.hpp"
#include "game/application/states/NightmareFloorState.hpp"
#include "core/logging/Logger.hpp"
#include "core/utils/FmtBuffer.hpp"
#include "game/application/scene/SceneManager.hpp"
#include "game/application/scene/StateManager.hpp"
#include "game/application/ui/UIRenderer.hpp"
#include "game/application/ui/UISystem.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/MapComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/SceneContext.hpp"
#include "game/foundation/components/WorldState.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <raylib.h>

namespace NoMoreDay {
namespace {

constexpr std::array<BiomeID, 8> kNightmareBiomePool = {
    BiomeID::Cave,       BiomeID::SunPrairie, BiomeID::IceTundra,
    BiomeID::CrimsonWaste, BiomeID::DustSea,  BiomeID::VoidFlats,
    BiomeID::EmeraldWet, BiomeID::AshPlain};

entt::entity FindPlayerEntity(entt::registry &registry) {
  auto players = registry.view<PlayerTag>();
  return players.begin() != players.end() ? players.front() : entt::null;
}

void DrawPanelText(Font font, const char *text, float x, float y,
                   float fontSize, Color color, float alpha) {
  const float scale = std::max(0.01f, UIRenderer::GetScale());
  UIRenderer::DrawTextUI(font, text, x / scale, y / scale, fontSize / scale,
                         color, alpha);
}

float MeasurePanelTextWidth(Font font, const char *text, float fontSize) {
  if (!text || text[0] == '\0') {
    return 0.0f;
  }
  if (IsFontValid(font)) {
    return MeasureTextEx(font, text, fontSize, 1.0f).x;
  }
  return static_cast<float>(MeasureText(text, static_cast<int>(fontSize)));
}

} // namespace

// 梦魇层使用「玩家等级 + 梦魇层数」作为场景目标等级，避免目标等级恒为 1 导致层间循环或强度塌缩。
uint32_t ResolveNightmareTargetLevel(entt::registry &registry,
                                     uint32_t nightmareFloor) noexcept {
  uint32_t playerLevel = 1u;
  auto players = registry.view<PlayerTag, PlayerStats>();
  if (players.begin() != players.end()) {
    playerLevel = static_cast<uint32_t>(
        std::max(1, players.get<PlayerStats>(players.front()).level));
  }
  return playerLevel + std::max(nightmareFloor, 1u);
}

NightmareFloorPreview BuildNightmareFloorPreview(uint32_t nextFloor) noexcept {
  NightmareFloorPreview preview;
  preview.floor = nextFloor;
  preview.corruption =
      nextFloor > 0u
          ? (nextFloor - 1u) * CorruptionSystem::kCorruptionPerFloor
          : 0u;
  preview.statMultiplier =
      CorruptionSystem::calculateStatMultiplierAt(nextFloor, preview.corruption);
  preview.healthMultiplier = CorruptionSystem::calculateHealthMultiplierAt(
      nextFloor, preview.corruption);
  preview.dropRateBonus =
      CorruptionSystem::calculateDropRateBonusAt(preview.corruption);
  preview.xpMultiplier =
      CorruptionSystem::calculateXPMultiplierAt(nextFloor, preview.corruption);
  preview.doubleT7Chance =
      CorruptionSystem::calculateDoubleT7ChanceAt(preview.corruption);
  preview.isBossFloor = nextFloor > 0u && nextFloor % 10u == 0u;
  return preview;
}

BiomeID SelectNightmareBiome(uint32_t floor) noexcept {
  const uint32_t index = (floor > 0u ? (floor - 1u) : 0u) %
                         static_cast<uint32_t>(kNightmareBiomePool.size());
  return kNightmareBiomePool[index];
}

void SyncNightmareContext(entt::registry &registry) {
  const auto &corruption = CorruptionSystem::Get();
  NightmareRuntimeSnapshot snapshot;
  snapshot.isActive = corruption.isActive();
  snapshot.currentFloor = corruption.getCurrentFloor();
  snapshot.corruption = corruption.getCorruption();
  if (snapshot.isActive) {
    snapshot.statMultiplier = corruption.calculateStatMultiplier();
    snapshot.healthMultiplier = corruption.calculateHealthMultiplier();
    snapshot.dropRateBonus = corruption.calculateDropRateBonus();
    snapshot.xpMultiplier = corruption.calculateXPMultiplier();
    snapshot.doubleT7Chance = corruption.calculateDoubleT7Chance();
    snapshot.isBossFloor = corruption.isBossFloor();
    snapshot.peakDps = corruption.getPeakDPS();
    // 到达梦魇里程碑层时解锁对应成就（幂等）。
    auto &achievements = AchievementSystem::Get();
    if (snapshot.currentFloor >= 10u) {
      achievements.Unlock(AchievementId::ReachFloor10);
    }
    if (snapshot.currentFloor >= 50u) {
      achievements.Unlock(AchievementId::ReachFloor50);
    }
    if (snapshot.currentFloor >= 100u) {
      achievements.Unlock(AchievementId::ReachFloor100);
    }
  }
  if (auto *existing = registry.ctx().find<NightmareRuntimeSnapshot>()) {
    *existing = snapshot;
  } else {
    registry.ctx().emplace<NightmareRuntimeSnapshot>(snapshot);
  }
}

bool StartNightmareRun(entt::registry &registry, SceneManager *sceneManager,
                       uint32_t startFloor) {
  auto &corruption = CorruptionSystem::Get();
  if (corruption.isActive()) {
    LOG_WARN("[Nightmare] StartNightmareRun ignored because run is already active.");
    return false;
  }
  // 进入梦魇前清理残留裂隙实例，避免传送门/维度状态把玩家带回旧裂隙。
  if (auto *rift = registry.ctx().find<ActiveDimensionalState>(); rift) {
    ClearRiftInstanceData(*rift);
    rift->selectedBaseLevel = 1;
  }
  corruption.startRun(startFloor);
  SyncNightmareContext(registry);

  if (sceneManager) {
    const uint32_t floor = corruption.getCurrentFloor();
    sceneManager->ClearOriginInfo();
    sceneManager->RequestTransition(
        SelectNightmareBiome(floor),
        static_cast<int>(ResolveNightmareTargetLevel(registry, floor)),
        EntranceId::Start);
  }
  return true;
}

void SettleNightmareRunToLeaderboard(entt::registry &registry,
                                     uint32_t floorReached,
                                     uint32_t corruptionReached, float peakDps,
                                     const std::string &playerName) {
  if (floorReached > 0u) {
    LeaderboardEntry entry;
    entry.player_name = playerName;
    entry.highest_floor = floorReached;
    entry.corruption_reached = corruptionReached;
    entry.peak_dps = peakDps;
    entry.timestamp =
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count();

    auto &leaderboard = LeaderboardSystem::Get();
    leaderboard.addEntry(entry);
    leaderboard.save();

    GameplayNoticeState notice;
    char noticeText[160];
    utils::FormatToBuffer(noticeText, "梦魇结算：抵达第 {} 层 · 峰值 DPS {:.1f} · 已记录排行榜",
                          floorReached, peakDps);
    notice.text = noticeText;
    notice.remaining = 5.0f;
    if (auto *existing = registry.ctx().find<GameplayNoticeState>()) {
      *existing = notice;
    } else {
      registry.ctx().emplace<GameplayNoticeState>(notice);
    }
  }

  CorruptionSystem::Get().resetRun();
  SyncNightmareContext(registry);
  registry.clear<PendingNightmareFloorTag>();
  registry.clear<PendingDimensionalGateTag>();
}

bool ConsumePendingDeathSettlement(entt::registry &registry) {
  auto *settlement = registry.ctx().find<PendingDeathSettlement>();
  if (!settlement) {
    return false;
  }
  const PendingDeathSettlement copy = *settlement;
  registry.ctx().erase<PendingDeathSettlement>();

  if (copy.wasNightmare) {
    SettleNightmareRunToLeaderboard(registry, copy.floorReached,
                                    copy.corruption, copy.peakDps);
    LOG_INFO("[Nightmare] Death settled at floor {}, corruption {}, peakDPS {:.1f}",
             copy.floorReached, copy.corruption, copy.peakDps);
  }
  return true;
}

void NightmareFloorState::OnEnter() {
  LOG_INFO("[NightmareFloorState] Entering floor transition...");
  m_fadeAlpha = 0.0f;
  m_displayTimer = 0.0f;
  m_isAdvancing = false;
}

void NightmareFloorState::OnExit() {
  LOG_INFO("[NightmareFloorState] Exiting floor transition.");
}

bool NightmareFloorState::OnUpdate(float dt) {
  m_fadeAlpha = std::min(m_fadeAlpha + dt * 3.0f, 1.0f);
  m_displayTimer += dt;
  handleInput();
  // 模态层间界面：阻塞底层 GameplayState 更新。
  return false;
}

void NightmareFloorState::proceedToNextFloor() {
  if (m_isAdvancing) {
    return;
  }
  m_isAdvancing = true;

  auto &corruption = CorruptionSystem::Get();
  corruption.advanceFloor();

  if (m_context && m_context->registry) {
    auto &registry = *m_context->registry;
    SyncNightmareContext(registry);

    const uint32_t nextFloor = corruption.getCurrentFloor();
    PendingSceneTransition request;
    request.targetBiome = SelectNightmareBiome(nextFloor);
    request.targetLevel =
        static_cast<int>(ResolveNightmareTargetLevel(registry, nextFloor));
    request.targetEntranceId = EntranceId::Start;
    request.clearOrigin = true;

    const entt::entity player = FindPlayerEntity(registry);
    if (player != entt::null) {
      registry.emplace_or_replace<PendingSceneTransition>(player, request);
    } else if (m_context->sceneManager) {
      m_context->sceneManager->ClearOriginInfo();
      m_context->sceneManager->RequestTransition(
          request.targetBiome, request.targetLevel, request.targetEntranceId);
    }
  }

  m_stateManager->PopState();
}

void NightmareFloorState::endRunAndReturnToTown() {
  if (m_isAdvancing) {
    return;
  }
  m_isAdvancing = true;

  const auto &corruption = CorruptionSystem::Get();
  if (m_context && m_context->registry) {
    auto &registry = *m_context->registry;
    SettleNightmareRunToLeaderboard(registry, corruption.getCurrentFloor(),
                                    corruption.getCorruption(),
                                    corruption.getPeakDPS());

    PendingSceneTransition request;
    request.targetBiome = BiomeID::Town;
    request.targetLevel = 1;
    request.targetEntranceId = EntranceId::Start;
    request.clearOrigin = true;

    const entt::entity player = FindPlayerEntity(registry);
    if (player != entt::null) {
      registry.emplace_or_replace<PendingSceneTransition>(player, request);
    } else if (m_context->sceneManager) {
      m_context->sceneManager->ClearOriginInfo();
      m_context->sceneManager->RequestTransition(
          request.targetBiome, request.targetLevel, request.targetEntranceId);
    }
  }

  m_stateManager->PopState();
}

void NightmareFloorState::handleInput() {
  if (m_isAdvancing) {
    return;
  }

  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());
  const float panelX = (screenW - kPanelWidth) / 2.0f;
  const float panelY = (screenH - kPanelHeight) / 2.0f;
  const float btnY = panelY + kPanelHeight - 86.0f;
  const Rectangle continueRect{panelX + 44.0f, btnY, 200.0f, 40.0f};
  const Rectangle endRect{panelX + kPanelWidth - 244.0f, btnY, 200.0f, 40.0f};

  if (IsMouseButtonReleased(MOUSE_LEFT_BUTTON)) {
    const Vector2 mouse = GetMousePosition();
    if (CheckCollisionPointRec(mouse, continueRect)) {
      proceedToNextFloor();
      return;
    }
    if (CheckCollisionPointRec(mouse, endRect)) {
      endRunAndReturnToTown();
      return;
    }
  }

  if (IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_ENTER)) {
    proceedToNextFloor();
    return;
  }

  if (IsKeyPressed(KEY_ESCAPE)) {
    endRunAndReturnToTown();
    return;
  }

  if (m_displayTimer >= kDisplayDuration) {
    proceedToNextFloor();
  }
}

void NightmareFloorState::OnRender() {
  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());

  DrawRectangle(0, 0, static_cast<int>(screenW), static_cast<int>(screenH),
                ColorAlpha(BLACK, 0.8f * m_fadeAlpha));

  const float panelX = (screenW - kPanelWidth) / 2.0f;
  const float panelY = (screenH - kPanelHeight) / 2.0f;

  DrawRectangleRounded({panelX, panelY, kPanelWidth, kPanelHeight}, 0.03f, 8,
                       ColorAlpha(Color{20, 15, 30, 255}, m_fadeAlpha));
  DrawRectangleRoundedLines({panelX, panelY, kPanelWidth, kPanelHeight}, 0.03f,
                            8,
                            ColorAlpha(Color{150, 50, 200, 255}, m_fadeAlpha));

  renderFloorInfo();
  renderCorruptionInfo();
  renderDifficultyPreview();
  renderButtons();
}

void NightmareFloorState::renderFloorInfo() {
  const auto &corruption = CorruptionSystem::Get();
  const Font font = UISystem::GetFont();
  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());
  const float panelX = (screenW - kPanelWidth) / 2.0f;
  const float panelY = (screenH - kPanelHeight) / 2.0f;

  const char *title = "无尽梦魇";
  const float titleSize = 30.0f;
  const float titleWidth = MeasurePanelTextWidth(font, title, titleSize);
  DrawPanelText(font, title, panelX + (kPanelWidth - titleWidth) / 2.0f,
                panelY + 20.0f, titleSize, Color{200, 100, 255, 255},
                m_fadeAlpha);

  char floorText[64];
  utils::FormatToBuffer(floorText, "第 {} 层 -> 第 {} 层",
                        corruption.getCurrentFloor(),
                        corruption.getCurrentFloor() + 1u);
  const float floorSize = 36.0f;
  const float floorWidth = MeasurePanelTextWidth(font, floorText, floorSize);
  DrawPanelText(font, floorText, panelX + (kPanelWidth - floorWidth) / 2.0f,
                panelY + 62.0f, floorSize, WHITE, m_fadeAlpha);

  if (corruption.isBossFloor()) {
    const char *bossText = "首领层已通关";
    const float bossSize = 20.0f;
    const float bossWidth = MeasurePanelTextWidth(font, bossText, bossSize);
    DrawPanelText(font, bossText, panelX + (kPanelWidth - bossWidth) / 2.0f,
                  panelY + 108.0f, bossSize, GOLD, m_fadeAlpha);
  }
}

void NightmareFloorState::renderCorruptionInfo() {
  const auto &corruption = CorruptionSystem::Get();
  const Font font = UISystem::GetFont();
  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());
  const float panelX = (screenW - kPanelWidth) / 2.0f;
  const float panelY = (screenH - kPanelHeight) / 2.0f;
  const float infoY = panelY + 142.0f;

  char corruptText[96];
  utils::FormatToBuffer(corruptText, "当前腐化值: {}   峰值 DPS: {:.1f}",
                        corruption.getCorruption(), corruption.getPeakDPS());
  DrawPanelText(font, corruptText, panelX + 30.0f, infoY, 18.0f,
                Color{180, 100, 220, 255}, m_fadeAlpha);

  const float barX = panelX + 30.0f;
  const float barY = infoY + 28.0f;
  const float barW = kPanelWidth - 60.0f;
  const float barH = 12.0f;
  DrawRectangleRounded({barX, barY, barW, barH}, 0.5f, 4,
                       ColorAlpha(Color{40, 30, 50, 255}, m_fadeAlpha));
  const float fillRatio =
      std::min(1.0f, static_cast<float>(corruption.getCorruption()) / 1000.0f);
  DrawRectangleRounded({barX, barY, barW * fillRatio, barH}, 0.5f, 4,
                       ColorAlpha(Color{150, 50, 200, 255}, m_fadeAlpha));
}

void NightmareFloorState::renderDifficultyPreview() {
  const auto &corruption = CorruptionSystem::Get();
  const Font font = UISystem::GetFont();
  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());
  const float panelX = (screenW - kPanelWidth) / 2.0f;
  const float panelY = (screenH - kPanelHeight) / 2.0f;
  const float infoY = panelY + 194.0f;

  const NightmareFloorPreview preview =
      BuildNightmareFloorPreview(corruption.getCurrentFloor() + 1u);

  DrawPanelText(font, "下一层难度与奖励预览:", panelX + 30.0f, infoY, 18.0f,
                LIGHTGRAY, m_fadeAlpha);

  char statText[64];
  utils::FormatToBuffer(statText, "  怪物属性: x{:.2f}",
                        preview.statMultiplier);
  DrawPanelText(font, statText, panelX + 30.0f, infoY + 24.0f, 16.0f,
                Color{255, 150, 150, 255}, m_fadeAlpha);

  char hpText[64];
  utils::FormatToBuffer(hpText, "  怪物生命: x{:.2f}",
                        preview.healthMultiplier);
  DrawPanelText(font, hpText, panelX + 30.0f, infoY + 46.0f, 16.0f,
                Color{255, 150, 150, 255}, m_fadeAlpha);

  char dropText[64];
  utils::FormatToBuffer(dropText, "  掉落加成: +{:.0f}%   经验倍率: x{:.2f}",
                        preview.dropRateBonus * 100.0f,
                        preview.xpMultiplier);
  DrawPanelText(font, dropText, panelX + 30.0f, infoY + 68.0f, 16.0f,
                Color{150, 255, 150, 255}, m_fadeAlpha);

  char t7Text[64];
  utils::FormatToBuffer(t7Text, "  双T7几率: {:.1f}%",
                        preview.doubleT7Chance * 100.0f);
  DrawPanelText(font, t7Text, panelX + 30.0f, infoY + 90.0f, 16.0f, GOLD,
                m_fadeAlpha);

  if (preview.isBossFloor) {
    const char *bossNotice = "  下一层为首领层：首位敌人将强化为 Boss！";
    DrawPanelText(font, bossNotice, panelX + 30.0f, infoY + 112.0f, 16.0f,
                  Color{255, 120, 90, 255}, m_fadeAlpha);
  }
}

void NightmareFloorState::renderButtons() {
  const Font font = UISystem::GetFont();
  const float screenW = static_cast<float>(GetScreenWidth());
  const float screenH = static_cast<float>(GetScreenHeight());
  const float panelX = (screenW - kPanelWidth) / 2.0f;
  const float panelY = (screenH - kPanelHeight) / 2.0f;
  const float btnY = panelY + kPanelHeight - 86.0f;
  const Vector2 mouse = GetMousePosition();

  auto drawBtn = [&](const Rectangle &rect, const char *label, Color base) {
    const bool hovered = CheckCollisionPointRec(mouse, rect);
    const Color fill = hovered ? ColorAlpha(base, 0.9f) : ColorAlpha(base, 0.7f);
    DrawRectangleRounded(rect, 0.2f, 4, ColorAlpha(fill, m_fadeAlpha));
    DrawRectangleRoundedLinesEx(rect, 0.2f, 4, 2.0f,
                                ColorAlpha(RAYWHITE, m_fadeAlpha));
    const float w = MeasurePanelTextWidth(font, label, 18.0f);
    DrawPanelText(font, label, rect.x + (rect.width - w) * 0.5f, rect.y + 10.0f,
                  18.0f, WHITE, m_fadeAlpha);
  };

  drawBtn({panelX + 44.0f, btnY, 200.0f, 40.0f}, "继续下一层 (空格)",
          DARKGREEN);
  drawBtn({panelX + kPanelWidth - 244.0f, btnY, 200.0f, 40.0f},
          "结束并回城 (ESC)", MAROON);

  const float countdownY = panelY + kPanelHeight - 28.0f;
  const float barW = kPanelWidth - 100.0f;
  const float barX = panelX + 50.0f;
  DrawRectangleRounded({barX, countdownY, barW, 8.0f}, 0.5f, 4,
                       ColorAlpha(Color{40, 40, 50, 255}, m_fadeAlpha));
  const float progress = std::min(1.0f, m_displayTimer / kDisplayDuration);
  DrawRectangleRounded({barX, countdownY, barW * progress, 8.0f}, 0.5f, 4,
                       ColorAlpha(Color{100, 200, 100, 255}, m_fadeAlpha));
}

} // namespace NoMoreDay
