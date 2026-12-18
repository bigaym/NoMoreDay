#include "game/application/ui/SkillHubViewModel.hpp"

#include "core/logging/Logger.hpp"

#include <algorithm>
#include <vector>

namespace NoMoreDay::ui {

void SkillHubViewModel::Rebuild(const SkillRegistry &registry) {
  // 先把全部可装备条目收集到临时向量，再按 ID 升序排序，最后截断到 kMaxEntries。
  // 注册表是 unordered_map，遍历顺序不稳定；若先截断再排序，超限时保留哪 128
  // 条会随遍历顺序漂移。先排序后截断保证保留的是 ID 最小的固定子集。
  struct Entry {
    uint32_t id;
    const SkillData *skill;
  };
  std::vector<Entry> candidates;
  candidates.reserve(registry.GetAllSkills().size());

  for (const auto &[skill_id, skill] : registry.GetAllSkills()) {
    if (!SkillRegistry::IsEquipableActiveSkill(skill)) {
      continue;
    }
    candidates.push_back(Entry{skill_id, &skill});
  }

  std::sort(candidates.begin(), candidates.end(),
            [](const Entry &lhs, const Entry &rhs) { return lhs.id < rhs.id; });

  if (candidates.size() > kMaxEntries) {
    if (!overflow_reported_) {
      LOG_WARN("SkillHubViewModel capacity {} exceeded; larger skill ids dropped",
               kMaxEntries);
      overflow_reported_ = true;
    }
    candidates.resize(kMaxEntries);
  }

  size_ = candidates.size();
  entries_.fill(nullptr);
  for (std::size_t i = 0; i < size_; ++i) {
    entries_[i] = candidates[i].skill;
  }
}

void SkillHubViewModel::Clear() noexcept {
  entries_.fill(nullptr);
  size_ = 0;
}

const SkillData *SkillHubViewModel::At(std::size_t index) const noexcept {
  return index < size_ ? entries_[index] : nullptr;
}

std::size_t SkillHubViewModel::PageCount() const noexcept {
  if (size_ == 0) {
    return 0;
  }
  return (size_ + kPageSize - 1) / kPageSize;
}

std::size_t SkillHubViewModel::PageOf(std::size_t index) const noexcept {
  if (index >= size_) {
    return 0;
  }
  return index / kPageSize;
}

std::pair<std::size_t, std::size_t>
SkillHubPageRange(std::size_t total, std::size_t page) noexcept {
  if (total == 0 || page >= (total + SkillHubViewModel::kPageSize - 1) /
                                 SkillHubViewModel::kPageSize) {
    return {0, 0};
  }
  const std::size_t begin = page * SkillHubViewModel::kPageSize;
  const std::size_t end =
      std::min(begin + SkillHubViewModel::kPageSize, total);
  return {begin, end};
}

std::pair<std::size_t, std::size_t>
SkillHubViewModel::PageRange(std::size_t page) const noexcept {
  return SkillHubPageRange(size_, page);
}

} // namespace NoMoreDay::ui
