#pragma once

#include "game/systems/modifier/ModifierRuntimeTypes.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace NoMoreDay {

class ModifierRuntimeRegistry {
public:
  [[nodiscard]] static ModifierRuntimeRegistry &Get();

  // 计算/写入 blob 的 CRC32（覆盖 header 之后的全部负载），供资产工具与测试构造
  // 合法二进制；生产加载始终强制校验 CRC，不保留 crc32==0 跳过校验的后门。
  [[nodiscard]] static uint32_t ComputeBlobCrc32(std::span<const uint8_t> bytes);
  static void StampBlobCrc32(std::span<uint8_t> bytes);

  // 已加载且路径一致时直接返回 true；路径不同则重新加载，避免返回与请求
  // 路径不符的旧数据。经 LoadFromBytes 注入的合成数据视为通配来源。
  // 同一路径的失败结果会被记忆：缺失或损坏的资产不会被每次调用反复打开解析。
  [[nodiscard]] bool EnsureLoaded(
      std::string_view path = "assets/generated/modifier_runtime_v3.bin");
  // 无条件重新读取：用于测试在同一进程内覆盖单例状态。
  // 打开或解析失败会打印 LOG_ERROR（含路径与失败类别），不再静默返回。
  [[nodiscard]] bool Reload(std::string_view path);
  [[nodiscard]] bool LoadFromBytes(std::span<const uint8_t> bytes);
  // 无锁快速探针：仅表示最近一次提交是否成功，读取内容仍需配合以下查询接口
  // 在其各自加锁范围内完成。热路径应使用此接口避免串行化读锁。
  [[nodiscard]] bool IsLoaded() const noexcept {
    return m_loaded.load(std::memory_order_acquire);
  }
  // 属性管线热路径无锁快路径：已加载直接返回；默认路径首次解析失败后
  // 记住结果，不再每实体重复加锁并比较路径字符串。显式 Reload/LoadFromBytes
  // 或清空后会重置该状态。
  [[nodiscard]] bool EnsureLoadedDefaultOnce();
  // 快照身份标识：每次成功 Reload/LoadFromBytes 都会替换快照并改变该指针。
  // 属性管线用它判定"记录内容是否仍是同一份"，只作缓存键使用，不参与计算。
  [[nodiscard]] const void *SnapshotIdentity() const noexcept {
    return static_cast<const void *>(LoadRawSnapshot());
  }
  [[nodiscard]] uint32_t RecordCount() const;
  [[nodiscard]] std::span<const ModifierRuntimeRecord> GetRecords() const;
  [[nodiscard]] const ModifierRuntimeRecord *FindRecordById(uint32_t id) const;
  [[nodiscard]] const ModifierRuntimeFilter *GetFilter(const ModifierRuntimeRecord &record) const;
  [[nodiscard]] std::span<const ModifierRuntimeOp> GetOps(const ModifierRuntimeRecord &record) const;
  [[nodiscard]] std::span<const uint32_t>
  GetSkillWhitelist(const ModifierRuntimeFilter &filter) const;
  [[nodiscard]] std::span<const uint32_t>
  GetNodeWhitelist(const ModifierRuntimeFilter &filter) const;

private:
  // 一次成功加载的不可变数据快照。读端通过原子读写 shared_ptr 获取后即可
  // 无锁访问全部记录/过滤器/操作数；Reload 只替换快照，不修改旧数据。
  struct Snapshot;

  bool LoadFromBytesLocked(std::span<const uint8_t> bytes,
                           std::string_view source_path);
  [[nodiscard]] const Snapshot *LoadRawSnapshot() const noexcept {
    return m_snapshotRaw.load(std::memory_order_acquire);
  }

  mutable std::shared_mutex m_mutex;
  // 原子发布的数据快照；仅在 m_mutex 独占锁内替换。
  std::atomic<std::shared_ptr<const Snapshot>> m_snapshot;
  // 热路径无引用计数探针：快照由 m_snapshot 与 m_retiredSnapshots 保活，
  // 读端原子读取裸指针即可避免每次查询拷贝 shared_ptr 的开销。
  std::atomic<const Snapshot *> m_snapshotRaw{nullptr};
  // 已退役快照：查询接口返回裸指针/span，保留旧快照使并发 Reload 后已返回
  // 的视图仍然有效；重载极少发生，内存代价远小于每查询持锁/引用计数。
  std::vector<std::shared_ptr<const Snapshot>> m_retiredSnapshots;
  // 热路径快速探针与跨线程可见性：仅在独占锁内发布，读端以 acquire 读取。
  std::atomic<bool> m_loaded{false};
  // 默认路径一次性加载结果；避免资产缺失时属性管线每实体重复 TryLoad。
  std::atomic<bool> m_defaultEnsureSettled{false};
  // 当前数据来源路径；Reload 成功后写入。经 LoadFromBytes 注入的合成数据
  // 不携带路径，此处保持为空，EnsureLoaded 将其视为通配来源。
  std::string m_loadedPath;
  // 最近一次 EnsureLoaded 失败的路径。热路径（每帧技能烘焙）不应因资产缺失
  // 或损坏而反复打开解析同一文件，故失败结果按路径记忆，直到显式 Reload
  // 或 LoadFromBytes 重置。
  std::string m_failedPath;
};

} // namespace NoMoreDay
