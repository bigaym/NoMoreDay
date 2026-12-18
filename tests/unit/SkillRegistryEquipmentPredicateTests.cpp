#include "TestCommon.hpp"

#include "game/foundation/data/SkillRegistry.hpp"

#include <array>

namespace NoMoreDay {
namespace {

// 载入主技能表与辅助技能表：2001..2003 只存在于 aux_skills.json。
void LoadEquipmentSkillData(SkillRegistry &registry) {
  registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(registry.LoadAuxSkillsFromJson("assets/data/aux_skills.json") > 0);
}

} // namespace

TEST_CASE("[Unit] Skill Registry - derived sub-skills are rejected by hotbar and "
          "specialization predicates") {
  auto &registry = SkillRegistry::Get();
  LoadEquipmentSkillData(registry);

  for (const std::uint32_t id : {2001u, 2002u, 2003u}) {
    const SkillData *skill = registry.GetSkill(id);
    REQUIRE(skill != nullptr);
    CHECK(SkillRegistry::IsDerivedSubSkill(id));
    CHECK_FALSE(SkillRegistry::IsEquipableActiveSkill(*skill));
    CHECK_FALSE(SkillRegistry::CanAssignToSpecializationSlot(*skill));
    CHECK_FALSE(SkillRegistry::HasSpecializationTree(id));
  }
}

TEST_CASE("[Unit] Skill Registry - base active skills are equipable and own "
          "specialization trees") {
  auto &registry = SkillRegistry::Get();
  LoadEquipmentSkillData(registry);

  for (const std::uint32_t id : {1u, 2u, 10u}) {
    const SkillData *skill = registry.GetSkill(id);
    REQUIRE(skill != nullptr);
    CHECK_FALSE(SkillRegistry::IsDerivedSubSkill(id));
    CHECK(SkillRegistry::IsEquipableActiveSkill(*skill));
    CHECK(SkillRegistry::CanAssignToSpecializationSlot(*skill));
  }

  // 1 与 10 在 skills.json 中带专属天赋树；无树技能由数据驱动分支覆盖。
  CHECK(SkillRegistry::HasSpecializationTree(1));
  CHECK(SkillRegistry::HasSpecializationTree(10));
}

TEST_CASE("[Unit] Skill Registry - data-driven aux skills join specialization "
          "slots but have no talent tree") {
  auto &registry = SkillRegistry::Get();
  LoadEquipmentSkillData(registry);

  for (const std::uint32_t id : {1001u, 1005u, 1010u}) {
    const SkillData *skill = registry.GetSkill(id);
    REQUIRE(skill != nullptr);
    CHECK_FALSE(SkillRegistry::IsDerivedSubSkill(id));
    CHECK(SkillRegistry::IsEquipableActiveSkill(*skill));
    CHECK(SkillRegistry::CanAssignToSpecializationSlot(*skill));
    CHECK_FALSE(SkillRegistry::HasSpecializationTree(id));
  }
}

} // namespace NoMoreDay
