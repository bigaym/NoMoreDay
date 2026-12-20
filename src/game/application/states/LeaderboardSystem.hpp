// src/game/application/states/LeaderboardSystem.hpp
// 本地排行榜系统 - 记录无尽梦魇模式的最佳成绩
#pragma once

#include "core/logging/Logger.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <vector>


namespace NoMoreDay {

/// @brief 排行榜条目
struct LeaderboardEntry {
  std::string player_name{"玩家"};
  uint32_t highest_floor{0};
  float peak_dps{0.0f};
  uint32_t corruption_reached{0};
  int64_t timestamp{0}; // Unix timestamp

  // 用于排序
  [[nodiscard]] bool operator<(const LeaderboardEntry &other) const noexcept {
    // 先按层数，再按DPS
    if (highest_floor != other.highest_floor) {
      return highest_floor > other.highest_floor; // 降序
    }
    return peak_dps > other.peak_dps;
  }
};

// JSON 序列化
inline void to_json(nlohmann::json &j, const LeaderboardEntry &e) {
  j = {{"name", e.player_name},
       {"floor", e.highest_floor},
       {"dps", e.peak_dps},
       {"corruption", e.corruption_reached},
       {"time", e.timestamp}};
}

inline void from_json(const nlohmann::json &j, LeaderboardEntry &e) {
  e.player_name = j.value("name", std::string{"玩家"});
  e.highest_floor = j.value("floor", 0u);
  e.peak_dps = j.value("dps", 0.0f);
  e.corruption_reached = j.value("corruption", 0u);
  e.timestamp = j.value("time", int64_t{0});
}

/// @brief 本地排行榜系统
class LeaderboardSystem {
public:
  /// 获取单例
  [[nodiscard]] static LeaderboardSystem &Get() {
    static LeaderboardSystem instance;
    return instance;
  }

  static constexpr size_t kMaxEntries = 100;
  static constexpr std::string_view kDefaultPath = "saves/leaderboard.json";

  /// 添加新条目
  void addEntry(LeaderboardEntry entry) {
    // 设置时间戳
    if (entry.timestamp == 0) {
      entry.timestamp = std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    }

    const uint32_t addedFloor = entry.highest_floor;
    const float addedDps = entry.peak_dps;
    m_entries.push_back(std::move(entry));

    // 排序并保持最大数量
    std::sort(m_entries.begin(), m_entries.end());
    if (m_entries.size() > kMaxEntries) {
      m_entries.resize(kMaxEntries);
    }

    // 记录实际加入的条目，而非排序截断后的末位。
    LOG_INFO("[Leaderboard] Added entry: Floor {}, DPS {:.0f}",
             addedFloor, addedDps);
  }

  /// 获取按层数排序的前N名
  [[nodiscard]] std::vector<LeaderboardEntry> getTopByFloor(size_t n) const {
    auto sorted = m_entries; // Copy for different sort
    std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) {
      return a.highest_floor > b.highest_floor;
    });

    n = std::min(n, sorted.size());
    return std::vector<LeaderboardEntry>(sorted.begin(), sorted.begin() + n);
  }

  /// 获取按DPS排序的前N名
  [[nodiscard]] std::vector<LeaderboardEntry> getTopByDPS(size_t n) const {
    auto sorted = m_entries;
    std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) {
      return a.peak_dps > b.peak_dps;
    });

    n = std::min(n, sorted.size());
    return std::vector<LeaderboardEntry>(sorted.begin(), sorted.begin() + n);
  }

  /// 获取所有条目 (只读)
  [[nodiscard]] std::span<const LeaderboardEntry>
  getAllEntries() const noexcept {
    return m_entries;
  }

  /// 获取条目数量
  [[nodiscard]] size_t size() const noexcept { return m_entries.size(); }

  /// 获取最高层数记录
  [[nodiscard]] uint32_t getHighestFloorRecord() const noexcept {
    if (m_entries.empty())
      return 0;
    return std::max_element(m_entries.begin(), m_entries.end(),
                            [](const auto &a, const auto &b) {
                              return a.highest_floor < b.highest_floor;
                            })
        ->highest_floor;
  }

  /// 获取最高DPS记录
  [[nodiscard]] float getHighestDPSRecord() const noexcept {
    if (m_entries.empty())
      return 0.0f;
    return std::max_element(m_entries.begin(), m_entries.end(),
                            [](const auto &a, const auto &b) {
                              return a.peak_dps < b.peak_dps;
                            })
        ->peak_dps;
  }

  /// 保存到文件
  bool save(std::string_view path = kDefaultPath) const {
    const std::filesystem::path filepath{path};
    const std::filesystem::path tmpPath = filepath.string() + ".tmp";
    try {
      // 损坏原档在首次成功保存前备份，避免直接覆盖丢失人工恢复可能。
      if (m_loadFailed && std::filesystem::exists(filepath)) {
        std::error_code backupEc;
        const std::filesystem::path backupPath =
            filepath.string() + ".corrupt.bak";
        std::filesystem::copy_file(
            filepath, backupPath,
            std::filesystem::copy_options::overwrite_existing, backupEc);
        if (backupEc) {
          LOG_ERROR("[Leaderboard] Failed to backup corrupt file {}: {}",
                    filepath.string(), backupEc.message());
          return false;
        }
      }

      nlohmann::json j;
      j["version"] = 1;
      j["entries"] = m_entries;
      const std::string payload = j.dump(2);
      const std::vector<uint8_t> bytes(payload.begin(), payload.end());
      if (!ItemPersistenceCodec::SaveFileAtomic(
              filepath.string(), tmpPath.string(), bytes, false)) {
        LOG_ERROR("[Leaderboard] Atomic save failed for '{}'",
                  filepath.string());
        return false;
      }

      m_loadFailed = false;
      LOG_INFO("[Leaderboard] Saved {} entries atomically to '{}'",
               m_entries.size(), path);
      return true;

    } catch (const std::exception &e) {
      LOG_ERROR("[Leaderboard] Save failed: {}", e.what());
      return false;
    }
  }

  /// 从文件加载
  bool load(std::string_view path = kDefaultPath) {
    const std::filesystem::path filepath{path};

    if (!std::filesystem::exists(filepath)) {
      LOG_INFO("[Leaderboard] No file found at '{}', starting fresh.", path);
      m_entries.clear();
      m_loadFailed = false;
      return true;
    }

    try {
      std::ifstream file(filepath);
      if (!file.is_open()) {
        LOG_ERROR("[Leaderboard] Failed to open file: {}", path);
        m_entries.clear();
        m_loadFailed = true;
        return false;
      }

      nlohmann::json j;
      file >> j;
      const auto invalid = [this, path]() {
        m_entries.clear();
        m_loadFailed = true;
        LOG_ERROR("[Leaderboard] Invalid or corrupt save file '{}'", path);
        return false;
      };
      if (!j.is_object()) {
        return invalid();
      }
      const auto versionIt = j.find("version");
      if (versionIt == j.end() || !versionIt->is_number_integer() ||
          versionIt->get<int64_t>() != 1) {
        return invalid();
      }
      const auto entriesIt = j.find("entries");
      if (entriesIt == j.end() || !entriesIt->is_array()) {
        return invalid();
      }

      std::vector<LeaderboardEntry> loaded;
      loaded.reserve(entriesIt->size());
      for (const auto &ej : *entriesIt) {
        if (!ej.is_object()) {
          return invalid();
        }
        const auto nameIt = ej.find("name");
        const auto floorIt = ej.find("floor");
        const auto dpsIt = ej.find("dps");
        const auto corruptionIt = ej.find("corruption");
        const auto timeIt = ej.find("time");
        if (nameIt == ej.end() || !nameIt->is_string() ||
            floorIt == ej.end() || !floorIt->is_number_unsigned() ||
            dpsIt == ej.end() || !dpsIt->is_number() ||
            corruptionIt == ej.end() ||
            !corruptionIt->is_number_unsigned() ||
            timeIt == ej.end() || !timeIt->is_number_integer()) {
          return invalid();
        }
        const double dps = dpsIt->get<double>();
        const int64_t timestamp = timeIt->get<int64_t>();
        const uint64_t floor = floorIt->get<uint64_t>();
        const uint64_t corruption = corruptionIt->get<uint64_t>();
        if (!std::isfinite(dps) || dps < 0.0 ||
            floor > std::numeric_limits<uint32_t>::max() ||
            corruption > std::numeric_limits<uint32_t>::max() ||
            timestamp < 0) {
          return invalid();
        }
        LeaderboardEntry entry;
        entry.player_name = nameIt->get<std::string>();
        entry.highest_floor = static_cast<uint32_t>(floor);
        entry.peak_dps = static_cast<float>(dps);
        entry.corruption_reached = static_cast<uint32_t>(corruption);
        entry.timestamp = timestamp;
        if (!std::isfinite(entry.peak_dps)) {
          return invalid();
        }
        loaded.push_back(std::move(entry));
      }

      std::sort(loaded.begin(), loaded.end());
      if (loaded.size() > kMaxEntries) {
        loaded.resize(kMaxEntries);
      }
      m_entries = std::move(loaded);
      m_loadFailed = false;

      LOG_INFO("[Leaderboard] Loaded {} entries from '{}'", m_entries.size(),
               path);
      return true;

    } catch (const std::exception &e) {
      // 损坏文件不阻塞启动，内存回退为空且保留原文件等待后续成功保存。
      m_entries.clear();
      m_loadFailed = true;
      LOG_ERROR("[Leaderboard] Load failed: {}", e.what());
      return false;
    }
  }

  /// 清空排行榜
  void clear() {
    m_entries.clear();
    LOG_INFO("[Leaderboard] Cleared all entries");
  }

private:
  LeaderboardSystem() = default;

  std::vector<LeaderboardEntry> m_entries;
  mutable bool m_loadFailed = false;
};

} // namespace NoMoreDay
