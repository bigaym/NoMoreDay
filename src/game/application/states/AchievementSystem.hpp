// src/game/application/states/AchievementSystem.hpp
// 成就系统框架
#pragma once

#include "core/logging/Logger.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace NoMoreDay {

/// @brief 成就条目
struct Achievement {
  std::string id;          // 唯一标识
  std::string name;        // 显示名称
  std::string description; // 描述文本
  std::string icon;        // 图标路径
  bool unlocked{false};    // 是否已解锁
  int64_t unlock_time{0};  // 解锁时间戳

  // 进度类成就
  int current_progress{0};
  int target_progress{1}; // 目标值 (1 = 无进度成就)

  /// 检查是否完成
  [[nodiscard]] bool isComplete() const noexcept {
    return current_progress >= target_progress;
  }

  /// 获取进度百分比
  [[nodiscard]] float getProgressPercent() const noexcept {
    if (target_progress <= 0)
      return 0.0f;
    return std::min(1.0f,
                    static_cast<float>(current_progress) / target_progress);
  }
};

// JSON 序列化
inline void to_json(nlohmann::json &j, const Achievement &a) {
  j = {{"id", a.id},
       {"name", a.name},
       {"desc", a.description},
       {"icon", a.icon},
       {"unlocked", a.unlocked},
       {"unlock_time", a.unlock_time},
       {"progress", a.current_progress},
       {"target", a.target_progress}};
}

inline void from_json(const nlohmann::json &j, Achievement &a) {
  a.id = j.value("id", "");
  a.name = j.value("name", "");
  a.description = j.value("desc", "");
  a.icon = j.value("icon", "");
  a.unlocked = j.value("unlocked", false);
  a.unlock_time = j.value("unlock_time", int64_t{0});
  a.current_progress = j.value("progress", 0);
  a.target_progress = j.value("target", 1);
}

/// @brief 整型成就句柄，可在热路径中直接传递而无需构造字符串
using AchievementHandle = uint8_t;
inline constexpr AchievementHandle kInvalidAchievementHandle = 0xFF;

/// @brief 预定义成就逻辑标识（与注册顺序解耦）
enum class AchievementId : uint8_t {
  FirstBlood = 0,
  Kill100Enemies,
  Kill1000Enemies,
  NemesisSlayer,
  EnterRift,
  ClearRift,
  ReachFloor10,
  ReachFloor50,
  ReachFloor100,
  FirstHeirloom,
  FirstBoss,
  Count,
};

/// @brief 成就系统
class AchievementSystem {
public:
  /// 获取单例
  [[nodiscard]] static AchievementSystem &Get() {
    static AchievementSystem instance;
    return instance;
  }

  static constexpr std::string_view kSavePath = "saves/achievements.json";
  static constexpr size_t kMaxAchievements = 64;

  using UnlockCallback = std::function<void(const Achievement &)>;

  /// 注册成就定义，返回整型句柄；重复注册同 ID 时更新定义并保留进度。
  AchievementHandle RegisterAchievement(Achievement achievement) {
    if (achievement.id.empty()) {
      return kInvalidAchievementHandle;
    }
    auto existing = m_idToHandle.find(achievement.id);
    if (existing != m_idToHandle.end()) {
      Achievement &slot = m_slots[existing->second];
      achievement.unlocked = slot.unlocked;
      achievement.unlock_time = slot.unlock_time;
      achievement.current_progress = slot.current_progress;
      slot = std::move(achievement);
      return existing->second;
    }
    if (m_usedCount >= kMaxAchievements) {
      LOG_WARN("[Achievement] Capacity exceeded, ignoring: {}",
               achievement.id);
      return kInvalidAchievementHandle;
    }
    AchievementHandle handle = static_cast<AchievementHandle>(m_usedCount++);
    m_slots[handle] = std::move(achievement);
    m_idToHandle.emplace(m_slots[handle].id, handle);
    return handle;
  }

  /// 幂等注册默认成就；重复调用不会覆盖已有进度或重复创建。
  void RegisterDefaultAchievements() {
    for (size_t i = 0; i < static_cast<size_t>(AchievementId::Count); ++i) {
      Achievement def = MakeDefaultAchievement(static_cast<AchievementId>(i));
      auto existing = m_idToHandle.find(def.id);
      if (existing != m_idToHandle.end()) {
        m_defaultHandles[i] = existing->second;
        continue;
      }
      m_defaultHandles[i] =
          RegisterAchievement(std::move(def));
    }
  }

  [[nodiscard]] AchievementHandle
  GetDefaultHandle(AchievementId id) const noexcept {
    const size_t index = static_cast<size_t>(id);
    if (index >= m_defaultHandles.size()) {
      return kInvalidAchievementHandle;
    }
    return m_defaultHandles[index];
  }

  /// 设置解锁回调 (用于 UI 通知)
  void SetUnlockCallback(UnlockCallback callback) {
    m_unlockCallback = std::move(callback);
  }

  /// 清空解锁回调（关闭阶段避免悬空引用）
  void ClearUnlockCallback() { m_unlockCallback = nullptr; }

  /// 按 ID 查找句柄（string_view 透明查找，不构造临时字符串）
  [[nodiscard]] AchievementHandle
  FindHandle(std::string_view id) const noexcept {
    auto it = m_idToHandle.find(id);
    return it != m_idToHandle.end() ? it->second : kInvalidAchievementHandle;
  }

  /// 解锁成就（字符串接口，非热路径使用）
  bool Unlock(std::string_view id) { return Unlock(FindHandle(id)); }

  /// 解锁成就（整型句柄）
  bool Unlock(AchievementHandle handle) {
    Achievement *achievement = MutableByHandle(handle);
    if (achievement == nullptr) {
      return false;
    }
    return UnlockInternal(*achievement);
  }

  bool Unlock(AchievementId id) { return Unlock(GetDefaultHandle(id)); }

  /// 更新成就进度（字符串接口）
  bool UpdateProgress(std::string_view id, int amount = 1) {
    return UpdateProgress(FindHandle(id), amount);
  }

  /// 更新成就进度（整型句柄，热路径无字符串分配）
  bool UpdateProgress(AchievementHandle handle, int amount = 1) {
    Achievement *achievement = MutableByHandle(handle);
    if (achievement == nullptr || achievement->unlocked) {
      return false;
    }
    achievement->current_progress =
        std::min(achievement->current_progress + amount,
                 achievement->target_progress);
    if (achievement->isComplete()) {
      return UnlockInternal(*achievement);
    }
    return false;
  }

  bool UpdateProgress(AchievementId id, int amount = 1) {
    return UpdateProgress(GetDefaultHandle(id), amount);
  }

  /// 设置成就进度 (绝对值)
  void SetProgress(std::string_view id, int value) {
    SetProgress(FindHandle(id), value);
  }

  void SetProgress(AchievementHandle handle, int value) {
    Achievement *achievement = MutableByHandle(handle);
    if (achievement == nullptr || achievement->unlocked) {
      return;
    }
    achievement->current_progress =
        std::min(std::max(value, 0), achievement->target_progress);
    if (achievement->isComplete()) {
      UnlockInternal(*achievement);
    }
  }

  void SetProgress(AchievementId id, int value) {
    SetProgress(GetDefaultHandle(id), value);
  }

  /// 获取成就
  [[nodiscard]] const Achievement *GetAchievement(std::string_view id) const {
    return GetAchievement(FindHandle(id));
  }

  [[nodiscard]] const Achievement *
  GetAchievement(AchievementHandle handle) const {
    if (handle >= m_usedCount) {
      return nullptr;
    }
    return &m_slots[handle];
  }

  [[nodiscard]] const Achievement *GetAchievement(AchievementId id) const {
    return GetAchievement(GetDefaultHandle(id));
  }

  /// 获取所有成就
  [[nodiscard]] std::vector<const Achievement *> GetAllAchievements() const {
    std::vector<const Achievement *> result;
    result.reserve(m_usedCount);
    for (size_t i = 0; i < m_usedCount; ++i) {
      result.push_back(&m_slots[i]);
    }
    return result;
  }

  /// 获取已解锁成就
  [[nodiscard]] std::vector<const Achievement *>
  GetUnlockedAchievements() const {
    std::vector<const Achievement *> result;
    for (size_t i = 0; i < m_usedCount; ++i) {
      if (m_slots[i].unlocked) {
        result.push_back(&m_slots[i]);
      }
    }
    return result;
  }

  /// 获取解锁进度
  [[nodiscard]] float GetCompletionPercent() const {
    if (m_usedCount == 0)
      return 0.0f;

    size_t unlocked = 0;
    for (size_t i = 0; i < m_usedCount; ++i) {
      if (m_slots[i].unlocked)
        unlocked++;
    }
    return static_cast<float>(unlocked) / m_usedCount;
  }

  /// 保存到文件（.tmp 全量写入后原子重命名）
  bool Save() const {
    const std::filesystem::path filepath{kSavePath};
    const std::filesystem::path tempPath{std::string(kSavePath) + ".tmp"};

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
          LOG_ERROR("[Achievement] Failed to backup corrupt file {}: {}",
                    std::string(kSavePath), backupEc.message());
          return false;
        }
      }
      nlohmann::json j;
      j["version"] = 1;

      nlohmann::json achievements = nlohmann::json::array();
      for (size_t i = 0; i < m_usedCount; ++i) {
        achievements.push_back(m_slots[i]);
      }
      j["achievements"] = achievements;
      const std::string payload = j.dump(2);
      const std::vector<uint8_t> bytes(payload.begin(), payload.end());
      if (!ItemPersistenceCodec::SaveFileAtomic(
              filepath.string(), tempPath.string(), bytes, false)) {
        LOG_ERROR("[Achievement] Atomic save failed for {}",
                  std::string(kSavePath));
        return false;
      }

      m_loadFailed = false;
      LOG_INFO("[Achievement] Saved {} achievements.", m_usedCount);
      return true;

    } catch (const std::exception &e) {
      LOG_ERROR("[Achievement] Save failed: {}", e.what());
      return false;
    }
  }

  /// 从文件加载；缺失文件按默认初始化为空进度，损坏文件不改动现有状态
  bool Load() {
    const std::filesystem::path filepath{kSavePath};

    if (!std::filesystem::exists(filepath)) {
      LOG_INFO("[Achievement] No save file found, using defaults.");
      m_loadFailed = false;
      return true;
    }

    try {
      std::ifstream file(filepath);
      if (!file.is_open()) {
        LOG_WARN("[Achievement] Failed to open {}, using defaults.",
                 std::string(kSavePath));
        m_loadFailed = true;
        return false;
      }

      nlohmann::json j;
      file >> j;

      if (!j.is_object() || !j.contains("version") ||
          !j["version"].is_number_integer() ||
          j["version"].get<int64_t>() != 1 || !j.contains("achievements") ||
          !j["achievements"].is_array()) {
        LOG_WARN("[Achievement] Invalid save format in {}, keeping defaults.",
                 std::string(kSavePath));
        m_loadFailed = true;
        return false;
      }

      // 先完整解析到临时列表，任何一项异常都不修改运行中状态
      std::vector<Achievement> loadedAchievements;
      loadedAchievements.reserve(j["achievements"].size());
      for (const auto &aj : j["achievements"]) {
        if (!aj.is_object()) {
          LOG_WARN("[Achievement] Invalid entry in {}, keeping defaults.",
                   std::string(kSavePath));
          m_loadFailed = true;
          return false;
        }
        Achievement loaded = aj.get<Achievement>();
        if (loaded.id.empty()) {
          continue;
        }
        loadedAchievements.push_back(std::move(loaded));
      }

      for (const Achievement &loaded : loadedAchievements) {
        AchievementHandle handle = FindHandle(loaded.id);
        if (handle == kInvalidAchievementHandle) {
          continue;
        }
        Achievement &current = m_slots[handle];
        current.unlocked = loaded.unlocked;
        current.unlock_time = loaded.unlock_time;
        current.current_progress = std::min(
            std::max(loaded.current_progress, 0), current.target_progress);
        if (current.unlocked) {
          current.current_progress = current.target_progress;
        }
      }

      LOG_INFO("[Achievement] Loaded save data.");
      m_loadFailed = false;
      return true;

    } catch (const std::exception &e) {
      LOG_WARN("[Achievement] Load failed ({}), keeping current state: {}",
               std::string(kSavePath), e.what());
      m_loadFailed = true;
      return false;
    }
  }

  /// 重置所有成就进度 (保留注册)
  void ResetAll() {
    for (size_t i = 0; i < m_usedCount; ++i) {
      Achievement &ach = m_slots[i];
      ach.unlocked = false;
      ach.unlock_time = 0;
      ach.current_progress = 0;
    }
    LOG_INFO("[Achievement] Reset all progress.");
  }

  /// 清空所有成就 (包括注册)
  void ClearAll() {
    m_usedCount = 0;
    m_idToHandle.clear();
    m_unlockCallback = nullptr;
    m_defaultHandles.fill(kInvalidAchievementHandle);
    m_slots = {};
  }

private:
  AchievementSystem() { m_defaultHandles.fill(kInvalidAchievementHandle); }

  struct TransparentStringHash {
    using is_transparent = void;
    size_t operator()(std::string_view sv) const noexcept {
      return std::hash<std::string_view>{}(sv);
    }
  };

  struct TransparentStringEqual {
    using is_transparent = void;
    bool operator()(std::string_view lhs, std::string_view rhs) const noexcept {
      return lhs == rhs;
    }
  };

  static Achievement MakeDefaultAchievement(AchievementId id) {
    Achievement a;
    switch (id) {
    case AchievementId::FirstBlood:
      a.id = "first_blood";
      a.name = "初尝鲜血";
      a.description = "首次击败敌人";
      a.target_progress = 1;
      break;
    case AchievementId::Kill100Enemies:
      a.id = "kill_100_enemies";
      a.name = "百人斩";
      a.description = "累计击败 100 个敌人";
      a.target_progress = 100;
      break;
    case AchievementId::Kill1000Enemies:
      a.id = "kill_1000_enemies";
      a.name = "千人斩";
      a.description = "累计击败 1000 个敌人";
      a.target_progress = 1000;
      break;
    case AchievementId::NemesisSlayer:
      a.id = "nemesis_slayer";
      a.name = "宿敌终结者";
      a.description = "击败一名宿敌";
      a.target_progress = 1;
      break;
    case AchievementId::EnterRift:
      a.id = "enter_rift";
      a.name = "裂隙初探";
      a.description = "首次进入裂隙";
      a.target_progress = 1;
      break;
    case AchievementId::ClearRift:
      a.id = "clear_rift";
      a.name = "裂隙征服者";
      a.description = "首次通关裂隙";
      a.target_progress = 1;
      break;
    case AchievementId::ReachFloor10:
      a.id = "reach_floor_10";
      a.name = "梦魇十层";
      a.description = "在梦魇中抵达第 10 层";
      a.target_progress = 10;
      break;
    case AchievementId::ReachFloor50:
      a.id = "reach_floor_50";
      a.name = "梦魇五十层";
      a.description = "在梦魇中抵达第 50 层";
      a.target_progress = 50;
      break;
    case AchievementId::ReachFloor100:
      a.id = "reach_floor_100";
      a.name = "梦魇百层";
      a.description = "在梦魇中抵达第 100 层";
      a.target_progress = 100;
      break;
    case AchievementId::FirstHeirloom:
      a.id = "first_heirloom";
      a.name = "传家宝传承";
      a.description = "首次封存一件传家宝";
      a.target_progress = 1;
      break;
    case AchievementId::FirstBoss:
      a.id = "first_boss";
      a.name = "首领克星";
      a.description = "首次击败首领";
      a.target_progress = 1;
      break;
    case AchievementId::Count:
    default:
      break;
    }
    return a;
  }

  Achievement *MutableByHandle(AchievementHandle handle) {
    if (handle >= m_usedCount) {
      return nullptr;
    }
    return &m_slots[handle];
  }

  bool UnlockInternal(Achievement &achievement) {
    if (achievement.unlocked) {
      return false;
    }
    achievement.unlocked = true;
    achievement.unlock_time =
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count();
    achievement.current_progress = achievement.target_progress;

    LOG_INFO("[Achievement] Unlocked: {} - {}", achievement.name,
             achievement.description);

    if (m_unlockCallback) {
      m_unlockCallback(achievement);
    }

    return true;
  }

  std::array<Achievement, kMaxAchievements> m_slots{};
  size_t m_usedCount = 0;
  std::array<AchievementHandle, static_cast<size_t>(AchievementId::Count)>
      m_defaultHandles{};
  std::unordered_map<std::string, AchievementHandle, TransparentStringHash,
                     TransparentStringEqual>
      m_idToHandle;
  UnlockCallback m_unlockCallback;
  mutable bool m_loadFailed = false;
};

/// @brief 预定义成就 ID
namespace Achievements {
// 进度类
constexpr std::string_view kKill100Enemies = "kill_100_enemies";
constexpr std::string_view kKill1000Enemies = "kill_1000_enemies";
constexpr std::string_view kReachFloor10 = "reach_floor_10";
constexpr std::string_view kReachFloor50 = "reach_floor_50";
constexpr std::string_view kReachFloor100 = "reach_floor_100";

// 单次事件
constexpr std::string_view kFirstBlood = "first_blood";
constexpr std::string_view kFirstBoss = "first_boss";
constexpr std::string_view kFirstHeirloom = "first_heirloom";
constexpr std::string_view kNemesisSlayer = "nemesis_slayer";
constexpr std::string_view kEnterRift = "enter_rift";
constexpr std::string_view kClearRift = "clear_rift";
} // namespace Achievements

} // namespace NoMoreDay
