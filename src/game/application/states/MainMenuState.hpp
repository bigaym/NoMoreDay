#pragma once

#include "game/application/scene/State.hpp"
#include <raylib.h>
#include <string>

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

  Button m_startButton;
  Button m_continueButton;
  Button m_exitButton;

  bool m_hasSave = false;

  Font m_titleFont;
  float m_titleOpacity = 0.0f;
  float m_timer = 0.0f;

  bool m_isGameStarting = false; // Transitioning to gameplay
  void SpawnGPUParticles();
};

} // namespace NoMoreDay
