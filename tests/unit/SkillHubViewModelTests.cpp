#include "TestCommon.hpp"

#include "game/application/ui/SkillHubViewModel.hpp"
#include "game/foundation/data/SkillRegistry.hpp"

namespace NoMoreDay {
namespace ui {
namespace {

constexpr std::size_t kPageSize = SkillHubViewModel::kPageSize;

std::pair<std::size_t, std::size_t> Range(std::size_t begin,
                                          std::size_t end) {
  return std::pair<std::size_t, std::size_t>{begin, end};
}

} // namespace

TEST_CASE("[Unit] SkillHubViewModel - page range handles empty, single and "
          "full-page counts") {
  // 空列表：任何页都返回空区间。
  CHECK(SkillHubPageRange(0, 0) == Range(0, 0));
  CHECK(SkillHubPageRange(0, 1) == Range(0, 0));

  // 单元素：仅第 0 页有一个条目。
  CHECK(SkillHubPageRange(1, 0) == Range(0, 1));
  CHECK(SkillHubPageRange(1, 1) == Range(0, 0));

  // 满页：第 0 页恰好覆盖整页，第 1 页为空。
  CHECK(SkillHubPageRange(kPageSize, 0) == Range(0, kPageSize));
  CHECK(SkillHubPageRange(kPageSize, 1) == Range(0, 0));

  // 满页 + 1：第二页只含最后一个条目。
  CHECK(SkillHubPageRange(kPageSize + 1, 1) == Range(kPageSize, kPageSize + 1));
}

TEST_CASE("[Unit] SkillHubViewModel - cleared model is empty and index safe") {
  SkillHubViewModel model;
  model.Clear();

  CHECK(model.Empty());
  CHECK(model.Size() == 0);
  CHECK(model.PageCount() == 0);
  CHECK(model.At(0) == nullptr);
  CHECK(model.PageRange(0) == Range(0, 0));
}

TEST_CASE("[Unit] SkillHubViewModel - rebuild filters derived skills and keeps "
          "indices ascending") {
  auto &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(registry.LoadAuxSkillsFromJson("assets/data/aux_skills.json") > 0);

  SkillHubViewModel model;
  model.Rebuild(registry);

  REQUIRE_FALSE(model.Empty());
  CHECK(model.Size() <= SkillHubViewModel::kMaxEntries);
  CHECK(model.PageCount() ==
        (model.Size() + kPageSize - 1) / kPageSize);
  CHECK(model.PageRange(0).first == 0);
  CHECK(model.PageRange(model.PageCount()).second == 0);

  std::uint32_t previousId = 0;
  for (std::size_t i = 0; i < model.Size(); ++i) {
    const SkillData *skill = model.At(i);
    REQUIRE(skill != nullptr);
    CHECK_FALSE(SkillRegistry::IsDerivedSubSkill(skill->id));
    CHECK(SkillRegistry::IsEquipableActiveSkill(*skill));
    if (i > 0) {
      CHECK(skill->id > previousId);
    }
    previousId = skill->id;
  }
  CHECK(model.At(model.Size()) == nullptr);
}

} // namespace ui
} // namespace NoMoreDay
