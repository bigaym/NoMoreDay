#pragma once

#include "engine/vfx/VFXPlayerComponent.hpp"
#include "engine/vfx/VFXTypes.hpp"

#include <entt/entt.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace NoMoreDay::vfx {

class VFXSequenceManager {
public:
  static VFXSequenceManager &Get();

  void Initialize();
  void Shutdown();

  int LoadFromJson(const std::string &path);
  void TryHotReload();

  [[nodiscard]] const VFXSequenceAsset *GetSequence(int id) const;
  [[nodiscard]] const VFXSequenceAsset *GetSequence(const std::string &name) const;
  [[nodiscard]] int GetSequenceId(const std::string &name) const;
  [[nodiscard]] int GetSequenceCount() const {
    return static_cast<int>(m_sequences.size());
  }

  void Play(entt::registry &registry, entt::entity entity,
            const std::string &sequenceName, entt::entity target = entt::null,
            bool loop = false, float targetWorldX = 0.0f,
            float targetWorldY = 0.0f, bool hasTargetWorld = false);
  void Stop(entt::registry &registry, entt::entity entity);

  static constexpr int MAX_SEQUENCES = 256;
  // Schema compatibility policy:
  // - current writer/reader version is VFX_SCHEMA_VERSION (v3).
  // - supports loading v1/v2/v3 with compatibility defaults for missing v3 fields.
  static constexpr int VFX_SCHEMA_MIN_COMPAT_VERSION = 1;
  static constexpr int VFX_SCHEMA_VERSION = 3;

private:
  VFXSequenceManager() = default;

  // 文件指纹：时间戳用于低成本跳变检测，size+contentHash 消除文件系统时间
  // 粒度抖动导致的同秒改写漏检。
  struct FileStamp {
    std::filesystem::file_time_type timestamp{};
    std::uint64_t size = 0;
    std::uint64_t contentHash = 0;
  };

  std::vector<VFXSequenceAsset> m_sequences;
  std::unordered_map<std::string, int> m_nameToId;
  std::string m_assetDir;
  std::unordered_map<std::string, FileStamp> m_fileStamps;
  // 内容哈希采样节流：元数据每轮都查，内容哈希最多每 2 秒重算一次。
  std::uint64_t m_lastContentHashScanMs = 0;
  bool m_initialized = false;
};

} // namespace NoMoreDay::vfx
