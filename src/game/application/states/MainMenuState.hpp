#pragma once

#include "game/application/scene/State.hpp"
#include "game/application/states/LeaderboardSystem.hpp"
#include <raylib.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace NoMoreDay {

// 新局/继续读档前复位跨会话的瞬态玩法状态（腐化、裂隙、结算/提示标记与延迟掉落队列）。
void ResetTransientRunState(SharedContext &ctx, bool freshGame);

class MainMenuState : public IState {
public:
  MainMenuState(StateManager &manager, SharedContext &context);
  virtual ~MainMenuState() = default;

  void OnEnter() override;
  void OnExit() override;

  bool OnUpdate(float dt) override;
  void OnRender() override;

private:
  struct Button {
    Rectangle bounds;
    std::string text;
    bool hovered;
  };

  void DrawButton(const Button &btn, bool enabled = true);
  bool IsButtonClicked(const Button &btn);
  void RenderLeaderboard() const;
  Rectangle LeaderboardCloseBounds() const;

  Button m_startButton;
  Button m_continueButton;
  Button m_leaderboardButton;
  Button m_exitButton;

  bool m_hasSave = false;
  bool m_showLeaderboard = false;
  bool m_loadFailed = false;
  std::string m_loadErrorMessage;
  std::vector<LeaderboardEntry> m_leaderboardEntries;

  Font m_titleFont;
  float m_titleOpacity = 0.0f;
  float m_timer = 0.0f;

  bool m_isGameStarting = false; // Transitioning to gameplay
  void BeginNewGame(std::optional<uint16_t> selectedSlot);
  void SpawnGPUParticles();
};

} // namespace NoMoreDay
