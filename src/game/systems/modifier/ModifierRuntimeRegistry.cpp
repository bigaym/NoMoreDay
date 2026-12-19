#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"

#include "core/logging/Logger.hpp"
#include "game/contracts/ModifierWatchHooks.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace NoMoreDay {

struct ModifierRuntimeRegistry::Snapshot {
  ModifierRuntimeHeader header{};
  std::vector<ModifierRuntimeRecord> records;
  std::vector<ModifierRuntimeFilter> filters;
  std::vector<ModifierRuntimeOp> ops;
  std::vector<uint32_t> index;
  std::unordered_map<uint32_t, uint32_t> recordIndexById;
  // 稠密记录 ID 的直接索引（值 = records 下标 + 1，0 表示不存在）。
  std::vector<uint32_t> recordLookupById;
  // 稀疏 ID 使用开放寻址紧凑哈希表（值 = records 下标 + 1，0 表示空槽），
  // 避免属性热路径上每条记录做多次二分比较。
  std::vector<uint32_t> recordLookupHash;
  uint32_t recordLookupHashMask = 0u;
};

namespace {

// 记录 ID 在资产中常呈分段稀疏分布，乘性扰动后取低位以减少聚集冲突。
uint32_t HashRecordId(const uint32_t id) {
  uint32_t hash = id * 0x9E3779B1u;
  hash ^= hash >> 16;
  hash *= 0x85EBCA6Bu;
  hash ^= hash >> 13;
  return hash;
}

uint32_t ComputeCrc32(std::span<const uint8_t> bytes) {
  uint32_t crc = 0xFFFFFFFFu;
  for (const auto value : bytes) {
    crc ^= value;
    for (int bit = 0; bit < 8; ++bit) {
      const bool lsb = (crc & 1u) != 0u;
      crc >>= 1u;
      if (lsb) {
        crc ^= 0xEDB88320u;
      }
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

bool ValidateCrc32(std::span<const uint8_t> bytes,
                   const ModifierRuntimeHeader &header) {
  if (bytes.size() < sizeof(ModifierRuntimeHeader)) {
    return false;
  }
  // 始终按负载计算并比对，不再把 crc32==0 当作跳过校验的约定。
  const auto payload = bytes.subspan(sizeof(ModifierRuntimeHeader));
  return ComputeCrc32(payload) == header.crc32;
}

bool ValidateReserved(const ModifierRuntimeHeader &header,
                      std::span<const ModifierRuntimeRecord> records,
                      std::span<const ModifierRuntimeFilter> filters) {
  for (const auto byte : header.reserved) {
    if (byte != 0u) {
      return false;
    }
  }
  for (const auto &record : records) {
    if (record.reserved != 0u) {
      return false;
    }
  }
  for (const auto &filter : filters) {
    if (filter.reserved_filter != 0u) {
      return false;
    }
  }
  return true;
}

bool ValidateOffsets(std::span<const uint8_t> bytes,
                     const ModifierRuntimeHeader &header) {
  const size_t totalSize = bytes.size();
  const size_t recordsOffset = static_cast<size_t>(header.records_offset);
  const size_t filtersOffset = static_cast<size_t>(header.filters_offset);
  const size_t opsOffset = static_cast<size_t>(header.ops_offset);
  const size_t indexOffset = static_cast<size_t>(header.index_offset);

  const size_t recordsSize =
      static_cast<size_t>(header.record_count) * sizeof(ModifierRuntimeRecord);
  const size_t filtersSize =
      static_cast<size_t>(header.filter_count) * sizeof(ModifierRuntimeFilter);
  const size_t opsSize =
      static_cast<size_t>(header.op_count) * sizeof(ModifierRuntimeOp);
  const size_t indexSize =
      static_cast<size_t>(header.index_count) * sizeof(uint32_t);

  if (recordsOffset < sizeof(ModifierRuntimeHeader) || recordsOffset > totalSize) {
    return false;
  }

  if (!(recordsOffset <= filtersOffset && filtersOffset <= opsOffset &&
        opsOffset <= indexOffset && indexOffset <= totalSize)) {
    return false;
  }

  if (recordsOffset + recordsSize != filtersOffset) {
    return false;
  }
  if (filtersOffset + filtersSize != opsOffset) {
    return false;
  }
  if (opsOffset + opsSize != indexOffset) {
    return false;
  }
  if (indexOffset + indexSize > totalSize) {
    return false;
  }

  return true;
}

bool ValidateRanges(const std::span<const ModifierRuntimeRecord> records,
                    const std::span<const ModifierRuntimeFilter> filters,
                    const std::span<const ModifierRuntimeOp> ops,
                    const std::span<const uint32_t> index) {
  for (const auto &record : records) {
    if (record.filter_index >= filters.size()) {
      return false;
    }

    const size_t opOffset = static_cast<size_t>(record.op_offset);
    const size_t opCount = static_cast<size_t>(record.op_count);
    if (opOffset > ops.size() || opCount > (ops.size() - opOffset)) {
      return false;
    }
  }

  for (const auto &filter : filters) {
    const size_t skillOffset = static_cast<size_t>(filter.skill_whitelist_offset);
    const size_t skillCount = static_cast<size_t>(filter.skill_whitelist_count);
    if (skillOffset > index.size() || skillCount > (index.size() - skillOffset)) {
      return false;
    }

    const size_t nodeOffset = static_cast<size_t>(filter.node_whitelist_offset);
    const size_t nodeCount = static_cast<size_t>(filter.node_whitelist_count);
    if (nodeOffset > index.size() || nodeCount > (index.size() - nodeOffset)) {
      return false;
    }
  }

  return true;
}

} // namespace

uint32_t ModifierRuntimeRegistry::ComputeBlobCrc32(
    const std::span<const uint8_t> bytes) {
  if (bytes.size() < sizeof(ModifierRuntimeHeader)) {
    return 0u;
  }
  return ComputeCrc32(bytes.subspan(sizeof(ModifierRuntimeHeader)));
}

void ModifierRuntimeRegistry::StampBlobCrc32(std::span<uint8_t> bytes) {
  if (bytes.size() < sizeof(ModifierRuntimeHeader)) {
    return;
  }
  const uint32_t crc = ComputeBlobCrc32(bytes);
  std::memcpy(bytes.data() + offsetof(ModifierRuntimeHeader, crc32), &crc,
              sizeof(crc));
}

ModifierRuntimeRegistry &ModifierRuntimeRegistry::Get() {
  static ModifierRuntimeRegistry instance;
  return instance;
}

bool ModifierRuntimeRegistry::EnsureLoaded(const std::string_view path) {
  // 已加载且请求路径与当前数据来源一致时直接返回；路径不同则重新加载，
  // 避免调用方拿到与请求路径不符的旧数据。
  // 经 LoadFromBytes 注入的合成数据没有关联文件路径（m_loadedPath 为空），
  // 视为通配来源，保持既有测试注入语义。
  {
    std::shared_lock<std::shared_mutex> lock(m_mutex);
    if (m_loaded.load(std::memory_order_acquire) &&
        (m_loadedPath.empty() || m_loadedPath == path)) {
      return true;
    }
    // 同一路径的失败只尝试一次：本函数处于每帧技能烘焙热路径上，
    // 缺失或损坏的资产不应被反复打开并解析。
    if (!m_failedPath.empty() && m_failedPath == path) {
      return false;
    }
  }

  const bool loaded = Reload(path);
  if (loaded) {
    return true;
  }
  std::unique_lock<std::shared_mutex> lock(m_mutex);
  if (!m_failedPath.empty() && m_failedPath == path) {
    return false;
  }
  m_failedPath.assign(path);
  return false;
}

bool ModifierRuntimeRegistry::EnsureLoadedDefaultOnce() {
  if (m_loaded.load(std::memory_order_acquire)) {
    return true;
  }
  if (m_defaultEnsureSettled.load(std::memory_order_acquire)) {
    return false;
  }
  const bool loaded = EnsureLoaded();
  m_defaultEnsureSettled.store(true, std::memory_order_release);
  return loaded;
}

bool ModifierRuntimeRegistry::Reload(const std::string_view path) {
  std::ifstream file(std::string(path), std::ios::binary);
  if (!file.is_open()) {
    LOG_ERROR("ModifierRuntimeRegistry: failed to open '{}' (missing asset?)",
              std::string(path));
    return false;
  }

  std::vector<uint8_t> bytes;
  const auto begin = std::istreambuf_iterator<char>(file);
  const auto end = std::istreambuf_iterator<char>();
  bytes.assign(begin, end);

  std::unique_lock<std::shared_mutex> lock(m_mutex);
  if (!LoadFromBytesLocked(bytes, path)) {
    LOG_ERROR("ModifierRuntimeRegistry: failed to parse '{}' ({} bytes read)",
              std::string(path), bytes.size());
    return false;
  }
  m_failedPath.clear();
  return true;
}

bool ModifierRuntimeRegistry::LoadFromBytes(const std::span<const uint8_t> bytes) {
  std::unique_lock<std::shared_mutex> lock(m_mutex);
  return LoadFromBytesLocked(bytes, {});
}

bool ModifierRuntimeRegistry::LoadFromBytesLocked(
    const std::span<const uint8_t> bytes, const std::string_view source_path) {
  // 事务式加载：全部校验与新快照构建成功后才替换当前数据，失败不破坏旧状态。
  if (bytes.size() < sizeof(ModifierRuntimeHeader)) {
    return false;
  }

  ModifierRuntimeHeader header = {};
  std::memcpy(&header, bytes.data(), sizeof(ModifierRuntimeHeader));

  if (header.magic != ModifierRuntimeHeader::kMagic) {
    return false;
  }
  if (header.format_version != ModifierRuntimeHeader::kFormatVersion) {
    // 严格只接受 v3；旧 v2 二进制须在构建期重新生成，不做运行时兼容分支。
    return false;
  }
  if (header.endian != 1u) {
    return false;
  }
  if (!ValidateOffsets(bytes, header)) {
    return false;
  }
  if (!ValidateCrc32(bytes, header)) {
    return false;
  }

  const auto recordCount = static_cast<size_t>(header.record_count);
  const auto filterCount = static_cast<size_t>(header.filter_count);
  const auto opCount = static_cast<size_t>(header.op_count);
  const auto indexCount = static_cast<size_t>(header.index_count);

  std::vector<ModifierRuntimeRecord> records(recordCount);
  std::vector<ModifierRuntimeFilter> filters(filterCount);
  std::vector<ModifierRuntimeOp> ops(opCount);
  std::vector<uint32_t> index(indexCount);

  if (!records.empty()) {
    std::memcpy(records.data(), bytes.data() + header.records_offset,
                records.size() * sizeof(ModifierRuntimeRecord));
  }
  if (!filters.empty()) {
    std::memcpy(filters.data(), bytes.data() + header.filters_offset,
                filters.size() * sizeof(ModifierRuntimeFilter));
  }
  if (!ops.empty()) {
    std::memcpy(ops.data(), bytes.data() + header.ops_offset,
                ops.size() * sizeof(ModifierRuntimeOp));
  }
  if (!index.empty()) {
    std::memcpy(index.data(), bytes.data() + header.index_offset,
                index.size() * sizeof(uint32_t));
  }

  if (!ValidateReserved(header, records, filters) ||
      !ValidateRanges(records, filters, ops, index)) {
    return false;
  }

  auto snapshot = std::make_shared<Snapshot>();
  snapshot->header = header;
  snapshot->records = std::move(records);
  snapshot->filters = std::move(filters);
  snapshot->ops = std::move(ops);
  snapshot->index = std::move(index);
  snapshot->recordIndexById.reserve(snapshot->records.size());
  uint32_t maxId = 0;
  for (size_t i = 0; i < snapshot->records.size(); ++i) {
    // schema 要求 record ID 唯一，重复 ID 会导致查找结果依赖记录顺序。
    if (!snapshot->recordIndexById
             .emplace(snapshot->records[i].id, static_cast<uint32_t>(i))
             .second) {
      return false;
    }
    maxId = std::max(maxId, snapshot->records[i].id);
  }
  // 稠密 ID 使用直接索引：上限 2^20 防止稀疏合成数据浪费内存。
  constexpr uint32_t kMaxDirectLookupId = 1u << 20;
  if (!snapshot->records.empty() && maxId <= kMaxDirectLookupId) {
    snapshot->recordLookupById.assign(static_cast<size_t>(maxId) + 1u, 0u);
    for (size_t i = 0; i < snapshot->records.size(); ++i) {
      snapshot->recordLookupById[snapshot->records[i].id] =
          static_cast<uint32_t>(i) + 1u;
    }
  } else if (!snapshot->records.empty()) {
    // 留 50% 空槽保证平均探测长度接近 1，查找不依赖记录原始顺序。
    size_t bucketCount = 16;
    while (bucketCount < snapshot->records.size() * 2u) {
      bucketCount <<= 1;
    }
    snapshot->recordLookupHash.assign(bucketCount, 0u);
    snapshot->recordLookupHashMask =
        static_cast<uint32_t>(bucketCount - 1u);
    for (size_t i = 0; i < snapshot->records.size(); ++i) {
      size_t slot = static_cast<size_t>(
                        HashRecordId(snapshot->records[i].id)) &
                    snapshot->recordLookupHashMask;
      while (snapshot->recordLookupHash[slot] != 0u) {
        slot = (slot + 1u) & snapshot->recordLookupHashMask;
      }
      snapshot->recordLookupHash[slot] = static_cast<uint32_t>(i) + 1u;
    }
  }

  // 全部校验与构建成功后再原子替换快照；旧快照进入退役列表保证读端裸指针
  // 与 span 在并发 Reload 后仍然有效。
  auto old = m_snapshot.load(std::memory_order_relaxed);
  if (old) {
    m_retiredSnapshots.push_back(std::move(old));
  }
  std::shared_ptr<const Snapshot> published(std::move(snapshot));
  const Snapshot *rawPublished = published.get();
  m_snapshot.store(std::move(published), std::memory_order_release);
  m_snapshotRaw.store(rawPublished, std::memory_order_release);
  m_loadedPath.assign(source_path);
  m_failedPath.clear();
  m_defaultEnsureSettled.store(false, std::memory_order_release);
  m_loaded.store(true, std::memory_order_release);
  return true;
}

uint32_t ModifierRuntimeRegistry::RecordCount() const {
  const Snapshot *snapshot = LoadRawSnapshot();
  return snapshot ? snapshot->header.record_count : 0u;
}

std::span<const ModifierRuntimeRecord> ModifierRuntimeRegistry::GetRecords() const {
  const Snapshot *snapshot = LoadRawSnapshot();
  if (!snapshot) {
    return {};
  }
  return std::span<const ModifierRuntimeRecord>(snapshot->records);
}

const ModifierRuntimeRecord *ModifierRuntimeRegistry::FindRecordById(
    const uint32_t id) const {
  const Snapshot *snapshot = LoadRawSnapshot();
  if (!snapshot) {
    return nullptr;
  }
  if (!snapshot->recordLookupById.empty()) {
    if (id >= snapshot->recordLookupById.size()) {
      return nullptr;
    }
    const uint32_t stored = snapshot->recordLookupById[id];
    if (stored == 0u) {
      return nullptr;
    }
    const size_t directIndex = static_cast<size_t>(stored - 1u);
    if (directIndex >= snapshot->records.size()) {
      return nullptr;
    }
    return &snapshot->records[directIndex];
  }
  if (snapshot->recordLookupHash.empty()) {
    return nullptr;
  }
  size_t slot = static_cast<size_t>(HashRecordId(id)) &
                snapshot->recordLookupHashMask;
  while (true) {
    const uint32_t stored = snapshot->recordLookupHash[slot];
    if (stored == 0u) {
      return nullptr;
    }
    const size_t index = static_cast<size_t>(stored - 1u);
    if (index < snapshot->records.size() &&
        snapshot->records[index].id == id) {
      return &snapshot->records[index];
    }
    slot = (slot + 1u) & snapshot->recordLookupHashMask;
  }
}

const ModifierRuntimeFilter *ModifierRuntimeRegistry::GetFilter(
    const ModifierRuntimeRecord &record) const {
  const Snapshot *snapshot = LoadRawSnapshot();
  if (!snapshot) {
    return nullptr;
  }
  const size_t filterIndex = static_cast<size_t>(record.filter_index);
  if (filterIndex >= snapshot->filters.size()) {
    return nullptr;
  }
  return &snapshot->filters[filterIndex];
}

std::span<const ModifierRuntimeOp>
ModifierRuntimeRegistry::GetOps(const ModifierRuntimeRecord &record) const {
  const Snapshot *snapshot = LoadRawSnapshot();
  if (!snapshot) {
    return {};
  }
  const size_t opOffset = static_cast<size_t>(record.op_offset);
  const size_t opCount = static_cast<size_t>(record.op_count);
  if (opOffset > snapshot->ops.size() ||
      opCount > (snapshot->ops.size() - opOffset)) {
    return {};
  }
  return std::span<const ModifierRuntimeOp>(snapshot->ops)
      .subspan(opOffset, opCount);
}

std::span<const uint32_t>
ModifierRuntimeRegistry::GetSkillWhitelist(const ModifierRuntimeFilter &filter) const {
  const Snapshot *snapshot = LoadRawSnapshot();
  if (!snapshot) {
    return {};
  }
  const size_t offset = static_cast<size_t>(filter.skill_whitelist_offset);
  const size_t count = static_cast<size_t>(filter.skill_whitelist_count);
  if (offset > snapshot->index.size() ||
      count > (snapshot->index.size() - offset)) {
    return {};
  }
  return std::span<const uint32_t>(snapshot->index).subspan(offset, count);
}

std::span<const uint32_t>
ModifierRuntimeRegistry::GetNodeWhitelist(const ModifierRuntimeFilter &filter) const {
  const Snapshot *snapshot = LoadRawSnapshot();
  if (!snapshot) {
    return {};
  }
  const size_t offset = static_cast<size_t>(filter.node_whitelist_offset);
  const size_t count = static_cast<size_t>(filter.node_whitelist_count);
  if (offset > snapshot->index.size() ||
      count > (snapshot->index.size() - offset)) {
    return {};
  }
  return std::span<const uint32_t>(snapshot->index).subspan(offset, count);
}

namespace {

// 在 Modifier 层内直接读取运行时二进制记录，供底层属性管道通过 Hook
// 查询低血/满血条件的真实阈值。
bool QueryModifierWatchDataFromRuntime(const uint32_t recordId,
                                       ModifierWatchData &out) {
  const ModifierRuntimeRegistry &registry = ModifierRuntimeRegistry::Get();
  if (!registry.IsLoaded()) {
    return false;
  }
  const ModifierRuntimeRecord *record = registry.FindRecordById(recordId);
  if (record == nullptr) {
    return false;
  }
  const ModifierRuntimeFilter *filter = registry.GetFilter(*record);
  if (filter == nullptr) {
    return false;
  }
  out.condition_flags = filter->condition_flags;
  out.condition_threshold = filter->condition_threshold;
  return true;
}

} // namespace

void RegisterModifierRuntimeWatchHooks() {
  if (!RegisterModifierWatchProvider(&QueryModifierWatchDataFromRuntime)) {
    LOG_ERROR("[ModifierWatchHooks] Failed to register modifier runtime watch "
              "provider.");
  }
}

} // namespace NoMoreDay
