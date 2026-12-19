#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include "core/logging/Logger.hpp"
#include "game/foundation/components/FactionComponent.hpp"
#include "game/foundation/components/NemesisComponent.hpp"
#include "game/foundation/data/MonsterAffixRegistry.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <taskflow/taskflow.hpp>
#include <vector>

namespace NoMoreDay {

/**
 * @brief Singleton data store for Nemesis system persistence.
 *
 * All mutable state is protected by m_mutex. Disk IO runs strictly outside
 * m_mutex via atomic temp-file write + rename, with optional Taskflow
 * single-flight 1s debounced async saves.
 */
class NemesisDataStore {
public:
  static constexpr const char *kDefaultSavePath = "saves/nemesis.json";
  static constexpr int64_t kDebounceMs = 1000;
  static constexpr size_t MAX_AFFIX_HISTORY = 50;

  static NemesisDataStore &Get() {
    static NemesisDataStore instance;
    return instance;
  }

  // Non-copyable
  NemesisDataStore(const NemesisDataStore &) = delete;
  NemesisDataStore &operator=(const NemesisDataStore &) = delete;

  void SetSavePath(std::filesystem::path path) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_savePath = std::move(path);
  }

  [[nodiscard]] std::filesystem::path GetSavePath() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_savePath;
  }

  void BindExecutor(tf::Executor *executor) {
    std::lock_guard<std::mutex> lock(m_saveMutex);
    m_executor = executor;
  }

  void MarkDirty() {
    m_generation.fetch_add(1, std::memory_order_acq_rel);
    m_lastDirtyMs.store(NowSteadyMs(), std::memory_order_release);
    m_dirty.store(true, std::memory_order_release);
  }

  // Single-flight 1s debounced async save; zero cost when clean.
  void MaybeFlushAsync() {
    if (!m_dirty.load(std::memory_order_acquire)) {
      return;
    }
    const int64_t nowMs = NowSteadyMs();
    const int64_t dirtyMs = m_lastDirtyMs.load(std::memory_order_acquire);
    if (nowMs - dirtyMs < kDebounceMs) {
      return;
    }

    std::string payload;
    std::filesystem::path targetPath;
    uint64_t snapshotGeneration = 0;
    tf::Executor *executor = nullptr;
    {
      std::lock_guard<std::mutex> saveLock(m_saveMutex);
      if (m_saveInFlight) {
        return;
      }
      {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_dirty.load(std::memory_order_acquire)) {
          return;
        }
        payload = BuildJsonLocked().dump(2);
        targetPath = m_savePath;
        snapshotGeneration = m_generation.load(std::memory_order_acquire);
        m_dirty.store(false, std::memory_order_release);
      }
      m_saveInFlight = true;
      executor = m_executor;
    }

    auto runSave = [this, payload = std::move(payload),
                    targetPath = std::move(targetPath),
                    snapshotGeneration]() {
      if (!WriteFileAtomic(targetPath, payload)) {
        // 写失败必须恢复 dirty，避免进程退出时静默丢失本次变更。
        MarkDirty();
      } else if (m_generation.load(std::memory_order_acquire) !=
                 snapshotGeneration) {
        m_dirty.store(true, std::memory_order_release);
      }
      FinishSaveTask();
    };

    if (executor != nullptr) {
      executor->silent_async(std::move(runSave));
    } else {
      runSave();
    }
  }

  // Wait for any in-flight save and synchronously flush remaining dirty state.
  void FlushPendingSave() {
    {
      std::unique_lock<std::mutex> saveLock(m_saveMutex);
      m_saveCv.wait(saveLock, [this]() { return !m_saveInFlight; });
    }
    if (!m_dirty.load(std::memory_order_acquire)) {
      return;
    }

    std::string payload;
    std::filesystem::path targetPath;
    uint64_t snapshotGeneration = 0;
    {
      std::unique_lock<std::mutex> saveLock(m_saveMutex);
      m_saveCv.wait(saveLock, [this]() { return !m_saveInFlight; });
      if (!m_dirty.load(std::memory_order_acquire)) {
        return;
      }
      {
        std::lock_guard<std::mutex> lock(m_mutex);
        payload = BuildJsonLocked().dump(2);
        targetPath = m_savePath;
        snapshotGeneration = m_generation.load(std::memory_order_acquire);
        m_dirty.store(false, std::memory_order_release);
      }
      m_saveInFlight = true;
    }

    if (!WriteFileAtomic(targetPath, payload)) {
      MarkDirty();
    } else if (m_generation.load(std::memory_order_acquire) !=
               snapshotGeneration) {
      m_dirty.store(true, std::memory_order_release);
    }
    FinishSaveTask();
  }

  /**
   * @brief Save Nemesis data atomically (snapshot under lock, IO outside lock).
   */
  void Save(const std::filesystem::path &path) {
    std::string payload;
    uint64_t snapshotGeneration = 0;
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      payload = BuildJsonLocked().dump(2);
      snapshotGeneration = m_generation.load(std::memory_order_acquire);
    }
    if (WriteFileAtomic(path, payload)) {
      if (m_generation.load(std::memory_order_acquire) == snapshotGeneration) {
        m_dirty.store(false, std::memory_order_release);
      } else {
        m_dirty.store(true, std::memory_order_release);
      }
    } else {
      // 同步写失败同样保留 dirty，等待后续重试或退出 Flush。
      MarkDirty();
    }
  }

  /**
   * @brief Load Nemesis data from default save path.
   */
  void Load() { Load(GetSavePath()); }

  /**
   * @brief Load Nemesis data from a JSON file.
   */
  void Load(const std::filesystem::path &path) {
    if (!std::filesystem::exists(path)) {
      LOG_INFO("NemesisDataStore: No save file found at {}", path.string());
      return;
    }

    nlohmann::json j;
    try {
      std::ifstream file(path);
      if (!file.is_open()) {
        LOG_ERROR("NemesisDataStore: Failed to open {}", path.string());
        return;
      }
      file >> j;
    } catch (const std::exception &e) {
      LOG_ERROR("NemesisDataStore: Failed to load: {}", e.what());
      return;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    try {
      if (j.contains("faction_aggro") && j["faction_aggro"].is_array()) {
        for (size_t i = 0;
             i < std::min(j["faction_aggro"].size(), faction_aggro.size());
             ++i) {
          faction_aggro[i] = j["faction_aggro"][i].get<float>();
        }
      }

      kill_affix_history.clear();
      if (j.contains("kill_affix_history") &&
          j["kill_affix_history"].is_array()) {
        for (const auto &affix_node : j["kill_affix_history"]) {
          std::string name = affix_node.get<std::string>();
          kill_affix_history.push_back(
              MonsterAffixRegistry::GetTypeFromName(name));
        }
      }

      active_nemesis.reset();
      if (j.contains("active_nemesis") && !j["active_nemesis"].is_null()) {
        const auto &nem_j = j["active_nemesis"];
        NemesisData nem;
        nem.nemesis_id = nem_j["nemesis_id"].get<uint64_t>();
        nem.faction = static_cast<FactionType>(nem_j["faction"].get<int>());

        if (nem_j.contains("affixes") && nem_j["affixes"].is_array()) {
          for (const auto &aff_node : nem_j["affixes"]) {
            nem.affixes.push_back(
                MonsterAffixRegistry::GetTypeFromName(aff_node.get<std::string>()));
          }
        }

        nem.resistances = static_cast<Tag>(nem_j["resistances"].get<uint64_t>());
        nem.evolution_tier = nem_j["evolution_tier"].get<int>();
        nem.display_name = nem_j["display_name"].get<std::string>();
        nem.is_active = nem_j["is_active"].get<bool>();
        active_nemesis = nem;
      }

      if (j.contains("next_nemesis_id")) {
        next_nemesis_id = j["next_nemesis_id"].get<uint64_t>();
      }

      m_dirty.store(false, std::memory_order_release);
      LOG_INFO("NemesisDataStore: Loaded from {}", path.string());
    } catch (const std::exception &e) {
      LOG_ERROR("NemesisDataStore: Failed to parse {}: {}", path.string(),
                e.what());
    }
  }

  [[nodiscard]] std::array<float, static_cast<size_t>(FactionType::Count)>
  GetFactionAggroSnapshot() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return faction_aggro;
  }

  [[nodiscard]] float GetFactionAggro(FactionType faction) const {
    const size_t idx = static_cast<size_t>(faction);
    if (idx >= faction_aggro.size()) {
      return 0.0f;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    return faction_aggro[idx];
  }

  void SetFactionAggro(FactionType faction, float value) {
    const size_t idx = static_cast<size_t>(faction);
    if (idx >= faction_aggro.size()) {
      return;
    }
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      faction_aggro[idx] = value;
    }
    MarkDirty();
  }

  [[nodiscard]] std::optional<NemesisData> GetActiveNemesisSnapshot() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return active_nemesis;
  }

  void SetActiveNemesis(const NemesisData &data) {
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      active_nemesis = data;
    }
    MarkDirty();
  }

  /**
   * @brief Record an elite affix from a kill (for Nemesis synthesis). No IO.
   */
  void RecordKillAffix(MonsterAffixType type) {
    if (type == MonsterAffixType::None) {
      return;
    }
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      kill_affix_history.push_back(type);
      while (kill_affix_history.size() > MAX_AFFIX_HISTORY) {
        kill_affix_history.pop_front();
      }
    }
    MarkDirty();
  }

  /**
   * @brief Thread-safe unique Nemesis ID generator.
   */
  uint64_t GenerateNemesisId() {
    uint64_t id = 0;
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      id = next_nemesis_id++;
    }
    MarkDirty();
    return id;
  }

  /**
   * @brief Get the most common affixes from kill history.
   */
  std::vector<MonsterAffixType> GetTopAffixes(size_t count) const {
    std::vector<MonsterAffixType> snapshot;
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      snapshot.assign(kill_affix_history.begin(), kill_affix_history.end());
    }

    if (snapshot.empty()) {
      return {};
    }

    std::array<int, static_cast<size_t>(MonsterAffixType::Count)> counts{};
    for (auto type : snapshot) {
      counts[static_cast<size_t>(type)]++;
    }

    std::vector<std::pair<MonsterAffixType, int>> sorted;
    sorted.reserve(static_cast<size_t>(MonsterAffixType::Count));
    for (size_t i = 1; i < static_cast<size_t>(MonsterAffixType::Count); ++i) {
      if (counts[i] > 0) {
        sorted.push_back({static_cast<MonsterAffixType>(i), counts[i]});
      }
    }

    std::sort(sorted.begin(), sorted.end(),
              [](const auto &a, const auto &b) { return a.second > b.second; });

    std::vector<MonsterAffixType> result;
    for (size_t i = 0; i < std::min(count, sorted.size()); ++i) {
      result.push_back(sorted[i].first);
    }
    return result;
  }

  /**
   * @brief Mark the active Nemesis as defeated and evolve it. No IO.
   */
  void EvolveActiveNemesis() {
    bool changed = false;
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      if (active_nemesis.has_value()) {
        active_nemesis->evolution_tier++;
        active_nemesis->is_active = false;
        changed = true;
        LOG_INFO("NemesisDataStore: Nemesis {} evolved to Tier {}",
                 active_nemesis->nemesis_id, active_nemesis->evolution_tier);
      }
    }
    if (changed) {
      MarkDirty();
    }
  }

  /**
   * @brief Reset the data store (for testing).
   */
  void Reset() {
    FlushPendingSave();
    std::lock_guard<std::mutex> lock(m_mutex);
    faction_aggro.fill(0.0f);
    kill_affix_history.clear();
    active_nemesis.reset();
    next_nemesis_id = 1;
    m_savePath = kDefaultSavePath;
    m_dirty.store(false, std::memory_order_release);
    m_lastDirtyMs.store(0, std::memory_order_release);
  }

private:
  // 内部数据统一由 m_mutex 保护，禁止外部直接访问字段，避免绕过锁与 dirty 标记。
  std::array<float, static_cast<size_t>(FactionType::Count)> faction_aggro{};
  std::deque<MonsterAffixType> kill_affix_history;
  std::optional<NemesisData> active_nemesis;

  NemesisDataStore() = default;

  static int64_t NowSteadyMs() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
  }

  nlohmann::json BuildJsonLocked() const {
    nlohmann::json j;

    j["faction_aggro"] = nlohmann::json::array();
    for (size_t i = 0; i < faction_aggro.size(); ++i) {
      j["faction_aggro"].push_back(faction_aggro[i]);
    }

    j["kill_affix_history"] = nlohmann::json::array();
    for (auto type : kill_affix_history) {
      j["kill_affix_history"].push_back(
          std::string(MonsterAffixRegistry::GetAffixNameEn(type)));
    }

    if (active_nemesis.has_value()) {
      const auto &nem = active_nemesis.value();
      nlohmann::json affList = nlohmann::json::array();
      for (auto type : nem.affixes) {
        affList.push_back(
            std::string(MonsterAffixRegistry::GetAffixNameEn(type)));
      }

      j["active_nemesis"] = {
          {"nemesis_id", nem.nemesis_id},
          {"faction", static_cast<int>(nem.faction)},
          {"affixes", affList},
          {"resistances", static_cast<uint64_t>(nem.resistances)},
          {"evolution_tier", nem.evolution_tier},
          {"display_name", nem.display_name},
          {"is_active", nem.is_active}};
    }

    j["next_nemesis_id"] = next_nemesis_id;
    return j;
  }

  static bool WriteFileAtomic(const std::filesystem::path &path,
                              const std::string &payload) {
    try {
      const auto parent = path.parent_path();
      if (!parent.empty()) {
        std::filesystem::create_directories(parent);
      }

      std::filesystem::path tmpPath = path;
      tmpPath += ".tmp";

      {
        std::ofstream file(tmpPath, std::ios::out | std::ios::trunc |
                                        std::ios::binary);
        if (!file.is_open()) {
          LOG_ERROR("NemesisDataStore: Failed to open temp file {}",
                    tmpPath.string());
          return false;
        }
        file.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        file.flush();
        if (!file.good()) {
          LOG_ERROR("NemesisDataStore: Failed to write temp file {}",
                    tmpPath.string());
          return false;
        }
      }

      std::error_code ec;
      std::filesystem::rename(tmpPath, path, ec);
      if (ec) {
        std::error_code rmEc;
        std::filesystem::remove(path, rmEc);
        ec.clear();
        std::filesystem::rename(tmpPath, path, ec);
      }
      if (ec) {
        LOG_ERROR("NemesisDataStore: Atomic rename failed {} -> {}: {}",
                  tmpPath.string(), path.string(), ec.message());
        return false;
      }

      LOG_INFO("NemesisDataStore: Saved atomically to {}", path.string());
      return true;
    } catch (const std::exception &e) {
      LOG_ERROR("NemesisDataStore: Failed to save: {}", e.what());
      return false;
    }
  }

  void FinishSaveTask() {
    {
      std::lock_guard<std::mutex> saveLock(m_saveMutex);
      m_saveInFlight = false;
    }
    m_saveCv.notify_all();
  }

  uint64_t next_nemesis_id = 1;
  std::filesystem::path m_savePath{kDefaultSavePath};
  mutable std::mutex m_mutex;

  std::mutex m_saveMutex;
  std::condition_variable m_saveCv;
  tf::Executor *m_executor = nullptr;
  bool m_saveInFlight = false;
  std::atomic<bool> m_dirty{false};
  std::atomic<int64_t> m_lastDirtyMs{0};
  std::atomic<uint64_t> m_generation{0};
};

} // namespace NoMoreDay
