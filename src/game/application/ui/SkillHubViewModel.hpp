#pragma once

#include "game/foundation/data/SkillRegistry.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace NoMoreDay::ui {

// 依据条目总数计算页内可见下标区间 [begin, end)；越界页返回 {0, 0}。
// 纯函数：分页边界与内容无关，便于独立验证空列表、单元素与满页。
[[nodiscard]] std::pair<std::size_t, std::size_t>
SkillHubPageRange(std::size_t total, std::size_t page) noexcept;

// 技能中心视图模型（Stage 1）。构造时一次性过滤出可装备主动技并按 ID 升序固定
// 排序；技能中心网格、技能选择菜单与图标纹理注册的分页、坐标、悬停与点击索引
// 全部以本模型下标为准，禁止再混用 SkillRegistry 全量容器下标。
class SkillHubViewModel {
public:
  // 网格容量：10 列 × 4 行；当前内容（1..99 与 1000..1010）单页可容纳，分页
  // 接口为后续内容扩容预留。
  static constexpr std::size_t kColumns = 10;
  static constexpr std::size_t kRows = 4;
  static constexpr std::size_t kPageSize = kColumns * kRows;
  // 固定容量；重建时先收集全部候选项再截断，仅在上限内保留 ID 最小的稳定子集。
  static constexpr std::size_t kMaxEntries = 128;

  // 重建模型：遍历注册表一次，按 SkillRegistry::IsEquipableActiveSkill 过滤，
  // 再按 ID 升序排列。持有的是注册表内 SkillData 的只读指针，注册表重载后需
  // 重新调用。
  void Rebuild(const SkillRegistry &registry);
  void Clear() noexcept;

  [[nodiscard]] std::size_t Size() const noexcept { return size_; }
  [[nodiscard]] bool Empty() const noexcept { return size_ == 0; }

  // 越界返回 nullptr，调用方按空项处理。
  [[nodiscard]] const SkillData *At(std::size_t index) const noexcept;
  [[nodiscard]] std::size_t PageCount() const noexcept;
  // 全量下标所在页；越界返回 0。
  [[nodiscard]] std::size_t PageOf(std::size_t index) const noexcept;
  // 页内可见下标区间 [begin, end)；越界页返回空区间 {0, 0}。
  [[nodiscard]] std::pair<std::size_t, std::size_t>
  PageRange(std::size_t page) const noexcept;

private:
  std::array<const SkillData *, kMaxEntries> entries_{};
  std::size_t size_ = 0;
  bool overflow_reported_ = false;
};

} // namespace NoMoreDay::ui
