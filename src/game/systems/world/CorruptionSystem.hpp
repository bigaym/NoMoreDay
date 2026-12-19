// src/game/systems/world/CorruptionSystem.hpp
// 腐化系统 - 管理无尽梦魇模式的难度递增
#pragma once

#include "core/logging/Logger.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <nlohmann/json.hpp>


namespace NoMoreDay {

/// @brief 腐化系统 - 管理无尽梦魇的难度递增和掉落加成
/// @details 每过一层增加腐化值,怪物属性和掉落品质随之提升
class CorruptionSystem {
public:
  /// 获取单例实例
  [[nodiscard]] static CorruptionSystem &Get() {
    static CorruptionSystem instance;
    return instance;
  }

  // 基础配置
  static constexpr uint32_t kCorruptionPerFloor = 5; // 每层增加的腐化值
  static constexpr float kTierStatExponent = 1.08f;  // 每层属性倍率底数
  static constexpr float kDoubleT7ChancePerCorruption =
      0.001f; // 每点腐化的双T7几率
  static constexpr size_t kDpsBucketCount = 8;
  static constexpr float kDpsBucketSeconds = 0.25f;
  static constexpr float kDpsWindowSeconds =
      static_cast<float>(kDpsBucketCount) * kDpsBucketSeconds;

  /// 获取当前是否处于梦魇模式局内（以层数作为唯一权威，避免反序列化后与 active 字段不一致）
  [[nodiscard]] constexpr bool isActive() const noexcept {
    return m_currentFloor > 0u;
  }

  /// 获取当前腐化值
  [[nodiscard]] constexpr uint32_t getCorruption() const noexcept {
    return m_corruption;
  }

  /// 获取当前层数
  [[nodiscard]] constexpr uint32_t getCurrentFloor() const noexcept {
    return m_currentFloor;
  }

  /// 开启新一局梦魇挑战（若已激活则忽略，防止静默重置；保留历史最高层）
  void startRun(uint32_t startFloor = 1) noexcept {
    if (isActive()) {
      LOG_DEBUG("[CorruptionSystem] Run already active at floor {}, ignore startRun",
                m_currentFloor);
      return;
    }
    m_currentFloor = std::max(1u, startFloor);
    m_corruption = (m_currentFloor - 1u) * kCorruptionPerFloor;
    m_peakDPS = 0.0f;
    resetDpsWindow();
    LOG_INFO("[CorruptionSystem] Started run at floor {}, corruption: {}",
             m_currentFloor, m_corruption);
  }

  /// 结束本局梦魇挑战（保留历史最高层 highestFloor）
  void resetRun() noexcept {
    m_currentFloor = 0;
    m_corruption = 0;
    m_peakDPS = 0.0f;
    resetDpsWindow();
    LOG_INFO("[CorruptionSystem] Run reset (preserved highestFloor={})",
             m_highestFloorReached);
  }

  /// 推进到下一层（不更新 highestFloor，由实际进入下一层时记录）
  void advanceFloor() noexcept {
    m_currentFloor++;
    m_corruption = (m_currentFloor > 0u)
                       ? (m_currentFloor - 1u) * kCorruptionPerFloor
                       : 0u;
    LOG_DEBUG("[CorruptionSystem] Advanced to floor {}, corruption: {}",
              m_currentFloor, m_corruption);
  }

  /// 增加额外腐化值 (来自特殊事件)
  void addCorruption(uint32_t amount) noexcept { m_corruption += amount; }

  /// 计算怪物属性倍率
  /// @details Stats = Base × (tierExponent^floor) × (1 + Corruption/100)
  [[nodiscard]] static float calculateStatMultiplierAt(
      uint32_t floor, uint32_t corruption) noexcept {
    const float tier_mult =
        std::pow(kTierStatExponent, static_cast<float>(floor));
    const float corruption_mult =
        1.0f + (static_cast<float>(corruption) / 100.0f);
    return tier_mult * corruption_mult;
  }

  [[nodiscard]] float calculateStatMultiplier() const noexcept {
    return calculateStatMultiplierAt(m_currentFloor, m_corruption);
  }

  /// 计算怪物生命倍率 (比属性增长更快)
  /// @details HP = Base × (1.12^floor) × (1 + Corruption/50)
  [[nodiscard]] static float calculateHealthMultiplierAt(
      uint32_t floor, uint32_t corruption) noexcept {
    const float floor_mult = std::pow(1.12f, static_cast<float>(floor));
    const float corruption_mult =
        1.0f + (static_cast<float>(corruption) / 50.0f);
    return floor_mult * corruption_mult;
  }

  [[nodiscard]] float calculateHealthMultiplier() const noexcept {
    return calculateHealthMultiplierAt(m_currentFloor, m_corruption);
  }

  /// 计算 T7 双词缀几率
  /// @return 几率值 [0.0, 1.0]
  [[nodiscard]] static float calculateDoubleT7ChanceAt(
      uint32_t corruption) noexcept {
    return std::min(1.0f, static_cast<float>(corruption) *
                              kDoubleT7ChancePerCorruption);
  }

  [[nodiscard]] float calculateDoubleT7Chance() const noexcept {
    return calculateDoubleT7ChanceAt(m_corruption);
  }

  /// 计算额外装备掉落率加成
  /// @return 加成百分比 (例如 0.5 = +50% 掉落率)
  [[nodiscard]] static float calculateDropRateBonusAt(
      uint32_t corruption) noexcept {
    // 每 20 腐化 +10% 掉落率
    return static_cast<float>(corruption) / 20.0f * 0.1f;
  }

  [[nodiscard]] float calculateDropRateBonus() const noexcept {
    return calculateDropRateBonusAt(m_corruption);
  }

  /// 计算经验值加成
  [[nodiscard]] static float calculateXPMultiplierAt(
      uint32_t floor, uint32_t corruption) noexcept {
    // 每层 +5% 经验, 腐化每 10 点 +1%
    return 1.0f + (floor * 0.05f) + (corruption * 0.001f);
  }

  [[nodiscard]] float calculateXPMultiplier() const noexcept {
    return calculateXPMultiplierAt(m_currentFloor, m_corruption);
  }

  /// 判断当前层是否为Boss层 (每10层一个Boss)
  [[nodiscard]] bool isBossFloor() const noexcept {
    return m_currentFloor > 0 && (m_currentFloor % 10 == 0);
  }

  /// 重置系统 (新游戏)
  void reset() noexcept {
    m_corruption = 0;
    m_currentFloor = 0;
    m_highestFloorReached = 0;
    m_peakDPS = 0.0f;
    resetDpsWindow();
    LOG_INFO("[CorruptionSystem] Reset to initial state");
  }

  /// 清空峰值 DPS 滑动窗口（零堆分配）
  void resetDpsWindow() noexcept {
    m_dpsBuckets.fill(0.0f);
    m_dpsBucketIndex = 0;
    m_dpsBucketTimer = 0.0f;
    m_dpsWindowSum = 0.0f;
  }

  /// 记录一次玩家实际造成的伤害样本并累加到当前桶（峰值在桶完成时结算，避免半桶虚高）
  void recordDamageSample(float damage) noexcept {
    if (!isActive() || !(damage > 0.0f) || !std::isfinite(damage)) {
      return;
    }
    m_dpsBuckets[m_dpsBucketIndex] += damage;
    m_dpsWindowSum += damage;
  }

  /// 推进 8x0.25s 固定环形桶时间窗口（零堆分配，有界循环）
  /// @return 是否刷新了峰值 DPS，供调用方按需同步 NightmareRuntimeSnapshot
  bool advanceDpsWindow(float dt) noexcept {
    if (!isActive() || !(dt > 0.0f)) {
      return false;
    }
    bool peakChanged = false;
    if (dt >= kDpsWindowSeconds) {
      resetDpsWindow();
      return false;
    }
    m_dpsBucketTimer += dt;
    while (m_dpsBucketTimer >= kDpsBucketSeconds) {
      m_dpsBucketTimer -= kDpsBucketSeconds;
      // 当前桶刚刚完整结束：以完整窗口总和计算峰值，再滚动淘汰最旧桶。
      const float completedDps = m_dpsWindowSum / kDpsWindowSeconds;
      if (completedDps > m_peakDPS) {
        m_peakDPS = completedDps;
        peakChanged = true;
      }
      m_dpsBucketIndex = (m_dpsBucketIndex + 1u) % kDpsBucketCount;
      m_dpsWindowSum =
          std::max(0.0f, m_dpsWindowSum - m_dpsBuckets[m_dpsBucketIndex]);
      m_dpsBuckets[m_dpsBucketIndex] = 0.0f;
    }
    return peakChanged;
  }

  /// 记录最高层数
  void recordHighestFloor() noexcept {
    if (m_currentFloor > m_highestFloorReached) {
      m_highestFloorReached = m_currentFloor;
    }
  }

  /// 记录峰值DPS
  void recordPeakDPS(float dps) noexcept {
    if (dps > m_peakDPS) {
      m_peakDPS = dps;
    }
  }

  [[nodiscard]] uint32_t getHighestFloor() const noexcept {
    return m_highestFloorReached;
  }
  [[nodiscard]] float getPeakDPS() const noexcept { return m_peakDPS; }

  // JSON 序列化
  [[nodiscard]] nlohmann::json toJson() const {
    return {{"active", isActive()},
            {"corruption", m_corruption},
            {"currentFloor", m_currentFloor},
            {"highestFloor", m_highestFloorReached},
            {"peakDPS", m_peakDPS}};
  }

  void fromJson(const nlohmann::json &j) {
    m_currentFloor = j.value("currentFloor", 0u);
    const bool active = m_currentFloor > 0u;
    m_corruption = active ? j.value("corruption", 0u) : 0u;
    m_highestFloorReached = j.value("highestFloor", 0u);
    m_peakDPS = active ? j.value("peakDPS", 0.0f) : 0.0f;
    resetDpsWindow();
  }

private:
  CorruptionSystem() = default;

  uint32_t m_corruption{0};
  uint32_t m_currentFloor{0};
  uint32_t m_highestFloorReached{0};
  float m_peakDPS{0.0f};
  std::array<float, kDpsBucketCount> m_dpsBuckets{};
  size_t m_dpsBucketIndex{0};
  float m_dpsBucketTimer{0.0f};
  float m_dpsWindowSum{0.0f};
};

} // namespace NoMoreDay
