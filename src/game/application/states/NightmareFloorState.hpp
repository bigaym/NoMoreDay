// src/game/application/states/NightmareFloorState.hpp
// 无尽梦魇模式 - 层间过渡界面与状态层闭环辅助接口
#pragma once

#include "game/application/scene/State.hpp"
#include "game/application/states/LeaderboardSystem.hpp"
#include "game/foundation/data/BiomeTypes.hpp"
#include "game/systems/world/CorruptionSystem.hpp"
#include <cstdint>
#include <entt/entt.hpp>
#include <string>

namespace NoMoreDay {

class SceneManager;

// 梦魇层数轮换的 8 个既有开放生态。
[[nodiscard]] BiomeID SelectNightmareBiome(uint32_t floor) noexcept;

// 将 CorruptionSystem 当前状态同步至 registry.ctx() 的只读快照。
void SyncNightmareContext(entt::registry &registry);

// 计算梦魇第 nightmareFloor 层的场景目标等级（玩家等级 + 层数）。
[[nodiscard]] uint32_t ResolveNightmareTargetLevel(entt::registry &registry,
                                                   uint32_t nightmareFloor) noexcept;

// 下一层难度与奖励预览数据（纯函数结果，用于 UI 与单测）。
struct NightmareFloorPreview {
  uint32_t floor = 1u;
  uint32_t corruption = 0u;
  float statMultiplier = 1.0f;
  float healthMultiplier = 1.0f;
  float dropRateBonus = 0.0f;
  float xpMultiplier = 1.0f;
  float doubleT7Chance = 0.0f;
  bool isBossFloor = false;
};

[[nodiscard]] NightmareFloorPreview
BuildNightmareFloorPreview(uint32_t nextFloor) noexcept;

// 启动新一局梦魇挑战（若已在梦魇中则不静默重置并返回 false）。
bool StartNightmareRun(entt::registry &registry, SceneManager *sceneManager,
                       uint32_t startFloor = 1);

// 结算梦魇成绩到排行榜、重置本局状态并同步快照（保留 highestFloor）。
void SettleNightmareRunToLeaderboard(entt::registry &registry,
                                     uint32_t floorReached,
                                     uint32_t corruptionReached, float peakDps,
                                     const std::string &playerName = "玩家");

// 消费 CombatSystem 写入的 PendingDeathSettlement（须先于 PendingSceneTransition 执行）。
bool ConsumePendingDeathSettlement(entt::registry &registry);

/// @brief 无尽梦魇层间过渡模态界面
/// @details 显示当前层数、腐化值、下一层难度预览；阻塞下层 GameplayState 更新
class NightmareFloorState : public IState {
public:
  using IState::IState;

  void OnEnter() override;
  void OnExit() override;
  bool OnUpdate(float dt) override;
  void OnRender() override;

  /// 半透明覆盖
  [[nodiscard]] bool IsTransparent() const override { return true; }

private:
  float m_fadeAlpha{0.0f};
  float m_displayTimer{0.0f};
  bool m_isAdvancing{false};

  // UI 常量
  static constexpr float kDisplayDuration = 3.0f; // 自动推进前的展示时间
  static constexpr float kPanelWidth = 520.0f;
  static constexpr float kPanelHeight = 430.0f;

  void proceedToNextFloor();
  void endRunAndReturnToTown();

  void renderFloorInfo();
  void renderCorruptionInfo();
  void renderDifficultyPreview();
  void renderButtons();
  void handleInput();
};

} // namespace NoMoreDay
