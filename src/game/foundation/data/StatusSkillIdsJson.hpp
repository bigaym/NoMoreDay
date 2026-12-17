#pragma once
#include "core/logging/Logger.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include <cstdint>
#include <limits>
#include <nlohmann/json.hpp>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace NoMoreDay {

// 过滤并整理状态技能 ID 列表：仅保留 3000..3999 合法区间，去重且保持原有顺序。
inline std::vector<uint32_t>
NormalizeStatusSkillIds(const std::vector<uint32_t> &ids,
                        std::string_view context = {}) {
  std::vector<uint32_t> result;
  result.reserve(ids.size());
  std::unordered_set<uint32_t> seen;
  for (const uint32_t id : ids) {
    if (id < SkillStatusComponent::kMinStatusSkillId ||
        id > SkillStatusComponent::kMaxStatusSkillId) {
      if (!context.empty()) {
        LOG_WARN("{}: status_skill_id {} out of range [{}, {}], ignored",
                 context, id, SkillStatusComponent::kMinStatusSkillId,
                 SkillStatusComponent::kMaxStatusSkillId);
      }
      continue;
    }
    if (!seen.insert(id).second) {
      if (!context.empty()) {
        LOG_WARN("{}: duplicate status_skill_id {}, ignored", context, id);
      }
      continue;
    }
    result.push_back(id);
  }
  return result;
}

// 解析可选的 status_skill_ids 字段：缺省返回空数组，类型错误或元素越界时忽略并记录警告，
// 解析结果统一过滤到 3000..3999 并去重，避免非法配置数据导致加载崩溃。
inline std::vector<uint32_t>
ParseStatusSkillIdsField(const nlohmann::json &obj, std::string_view context) {
  std::vector<uint32_t> result;
  const char *kField = "status_skill_ids";
  if (!obj.is_object() || !obj.contains(kField)) {
    return result;
  }
  const auto &value = obj.at(kField);
  if (!value.is_array()) {
    LOG_WARN("{}: '{}' must be an array, ignored", context, kField);
    return result;
  }
  result.reserve(value.size());
  for (size_t i = 0; i < value.size(); ++i) {
    const auto &elem = value[i];
    if (elem.is_number_unsigned()) {
      const uint64_t raw = elem.get<uint64_t>();
      if (raw > std::numeric_limits<uint32_t>::max()) {
        LOG_WARN("{}: '{}'[{}] out of range, ignored", context, kField, i);
        continue;
      }
      result.push_back(static_cast<uint32_t>(raw));
    } else if (elem.is_number_integer()) {
      const int64_t raw = elem.get<int64_t>();
      if (raw < 0 ||
          raw > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) {
        LOG_WARN("{}: '{}'[{}] out of range, ignored", context, kField, i);
        continue;
      }
      result.push_back(static_cast<uint32_t>(raw));
    } else {
      LOG_WARN("{}: '{}'[{}] must be an integer, ignored", context, kField, i);
    }
  }
  return NormalizeStatusSkillIds(result, context);
}

inline void WriteStatusSkillIdsField(nlohmann::json &j,
                                     const std::vector<uint32_t> &ids,
                                     bool omitWhenEmpty = true) {
  const std::vector<uint32_t> normalized = NormalizeStatusSkillIds(ids);
  if (omitWhenEmpty && normalized.empty()) {
    return;
  }
  j["status_skill_ids"] = normalized;
}

} // namespace NoMoreDay
