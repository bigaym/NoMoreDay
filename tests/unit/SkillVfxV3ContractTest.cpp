#include "doctest.h"

#include "engine/render/GPUSkillEffectSystem.hpp"
#include "engine/render/SkillVfxBudgetPool.hpp"
#include "engine/render/SkillVfxEvent.hpp"
#include "game/foundation/data/SkillRegistry.hpp"

#include <fstream>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include <nlohmann/json.hpp>
#include "engine/render/RenderAbiAndConstants.hpp"

namespace {

nlohmann::json LoadJsonFile(const std::string &path) {
  std::ifstream input(path);
  REQUIRE_MESSAGE(input.good(), "missing JSON asset: ", path);
  return nlohmann::json::parse(input);
}

std::vector<std::string> CollectAuxVfxIds() {
  const nlohmann::json root = LoadJsonFile("assets/data/aux_skills.json");
  REQUIRE(root.contains("skills"));
  REQUIRE(root["skills"].is_array());
  std::vector<std::string> ids;
  for (const auto &entry : root["skills"]) {
    if (!entry.is_object() || !entry.contains("delivery")) {
      continue;
    }
    const nlohmann::json &delivery = entry["delivery"];
    if (delivery.is_object() && delivery.contains("vfx_id") &&
        delivery["vfx_id"].is_string()) {
      ids.push_back(delivery["vfx_id"].get<std::string>());
    }
  }
  return ids;
}

} // namespace

TEST_CASE("[Unit] SkillVfxV3 - aux recipes cover all 13 vfx ids via Tier2 hash") {
  const std::vector<std::string> vfxIds = CollectAuxVfxIds();
  // 多条技能可复用同一 VFX，契约对“去重后的配方 id 集合”生效。
  const std::set<std::string> distinctVfxIds(vfxIds.begin(), vfxIds.end());
  REQUIRE(distinctVfxIds.size() == 13u);

  const nlohmann::json recipes = LoadJsonFile("assets/data/vfx/aux_skills_v3.json");
  REQUIRE(recipes.contains("recipes"));
  REQUIRE(recipes["recipes"].is_array());

  std::set<std::string> selectedVfxIds;
  std::set<uint32_t> selectedHashes;
  for (const auto &recipe : recipes["recipes"]) {
    if (!recipe.is_object() || !recipe.contains("selector")) {
      continue;
    }
    const nlohmann::json &selector = recipe["selector"];
    if (selector.contains("vfxId") && selector["vfxId"].is_string()) {
      const std::string vfxId = selector["vfxId"].get<std::string>();
      selectedVfxIds.insert(vfxId);
      selectedHashes.insert(NoMoreDay::ComputeSkillVfxIdHash(vfxId));
    }
  }

  for (const std::string &vfxId : vfxIds) {
    // 引擎侧镜像哈希必须与游戏层 SkillRegistry 的加载期哈希位级一致。
    CHECK(NoMoreDay::ComputeSkillVfxIdHash(vfxId) ==
          NoMoreDay::SkillRegistry::ComputeVfxIdHash(vfxId));
    CHECK_MESSAGE(selectedVfxIds.count(vfxId) == 1u,
                  "aux recipe missing vfxId: ", vfxId);
    CHECK(selectedHashes.count(NoMoreDay::ComputeSkillVfxIdHash(vfxId)) == 1u);
  }
}

TEST_CASE("[Unit] SkillVfxV3 - 64-slot budget pool never rejects data-driven skills") {
  NoMoreDay::render::skillfx::SkillVfxBudgetPool pool;

  // 0..9 快速路保持原值。
  CHECK(pool.ResolveSlot(1u) == 1u);
  CHECK(pool.ResolveSlot(9u) == 9u);

  // 数据驱动技能落入固定 64 槽映射池，且同一技能稳定复用同一槽。
  const uint32_t firstSlot = pool.ResolveSlot(1001u);
  CHECK(firstSlot >= NoMoreDay::render::skillfx::kLegacyBudgetSlots);
  CHECK(firstSlot < NoMoreDay::render::skillfx::kOverflowBudgetSlot);
  CHECK(pool.ResolveSlot(1001u) == firstSlot);

  std::set<uint32_t> distinctSlots;
  for (uint32_t skillId = 1000u; skillId < 1064u; ++skillId) {
    const uint32_t slot = pool.ResolveSlot(skillId);
    CHECK(slot >= NoMoreDay::render::skillfx::kLegacyBudgetSlots);
    CHECK(slot < NoMoreDay::render::skillfx::kOverflowBudgetSlot);
    distinctSlots.insert(slot);
  }
  CHECK(distinctSlots.size() == NoMoreDay::render::skillfx::kMappedBudgetSlots);
  CHECK(pool.MappedSkillCount() ==
        NoMoreDay::render::skillfx::kMappedBudgetSlots);

  // 池满后共享独立溢出兜底槽，仍然返回合法槽位，不产生“拒绝提交”的哨兵值。
  CHECK(pool.ResolveSlot(2999u) ==
        NoMoreDay::render::skillfx::kOverflowBudgetSlot);
  CHECK(pool.ResolveSlot(2999u) ==
        NoMoreDay::render::skillfx::kOverflowBudgetSlot);
  CHECK(pool.TakeOverflowNotice());
  CHECK_FALSE(pool.TakeOverflowNotice());
}

TEST_CASE("[Unit] SkillVfxV3 - selector tier routing is skill/vfxId/generic") {
  using Selector = NoMoreDay::systems::GPUSkillEffectSystem::SkillVfxRecipeSelector;

  Selector skillExact;
  skillExact.skillId = 5;
  CHECK(NoMoreDay::systems::GPUSkillEffectSystem::ResolveSelectorTier(skillExact) ==
        1);

  Selector vfxExact;
  vfxExact.vfxIdHash = 0x1234u;
  CHECK(NoMoreDay::systems::GPUSkillEffectSystem::ResolveSelectorTier(vfxExact) ==
        2);

  Selector generic;
  generic.matchAnySkill = true;
  generic.skillId = -1;
  CHECK(NoMoreDay::systems::GPUSkillEffectSystem::ResolveSelectorTier(generic) ==
        3);

  Selector wildcard;
  CHECK(NoMoreDay::systems::GPUSkillEffectSystem::ResolveSelectorTier(wildcard) ==
        3);

  // 不可达规则已删除：skillId == 0 的 selector 不会伪装成 vfxIdHash 回退规则；
  // 该事件在 SubmitSkillEvent 边界已被拦截，不会进入匹配阶段。
  Selector zeroSkill;
  zeroSkill.skillId = 0;
  CHECK(NoMoreDay::systems::GPUSkillEffectSystem::ResolveSelectorTier(zeroSkill) ==
        1);

  // 通用回退规则必须显式存在，保证 Tier1/Tier2 未命中仍有 Tier3。
  const nlohmann::json recipes = LoadJsonFile("assets/data/vfx/aux_skills_v3.json");
  int matchAnyCount = 0;
  for (const auto &recipe : recipes["recipes"]) {
    if (recipe.contains("selector") &&
        recipe["selector"].value("matchAnySkill", false)) {
      ++matchAnyCount;
    }
  }
  CHECK(matchAnyCount >= 2);
}

TEST_CASE("[Unit] SkillVfxV3 - event stays POD and carries radius/duration") {
  static_assert(std::is_trivially_copyable_v<NoMoreDay::SkillVfxEvent>);
  static_assert(std::is_standard_layout_v<NoMoreDay::SkillVfxEvent>);

  NoMoreDay::SkillVfxEvent event{};
  CHECK(event.radius == 0.0f);
  CHECK(event.duration == 0.0f);

  event.skillId = 1007u;
  event.radius = 150.0f;
  event.duration = 4.0f;
  const NoMoreDay::SkillVfxEvent copy = event;
  CHECK(copy.radius == 150.0f);
  CHECK(copy.duration == 4.0f);
  CHECK(copy.skillId == 1007u);
}
