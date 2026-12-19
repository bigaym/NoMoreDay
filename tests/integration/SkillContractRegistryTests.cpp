#include "game/foundation/components/skill/SkillTreeDefs.hpp"
#include "doctest.h"
#include <nlohmann/json.hpp>
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/data/SkillContract.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <utility>
#include <vector>

namespace NoMoreDay {

TEST_CASE("[Integration] SkillContract - Registry loading and validation") {
  auto &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");

  for (uint32_t skill_id = 1; skill_id <= 10; ++skill_id) {
    CAPTURE(skill_id);
    const auto *contract = registry.GetSkillContract(skill_id);
    REQUIRE(contract != nullptr);
    std::string error;
    const bool valid = registry.ValidateSkillContract(skill_id, &error);
    if (valid) {
      CHECK(error.empty());
    } else {
      CHECK_FALSE(error.empty());
    }
  }
}

TEST_CASE("[Integration] SkillContract - Compact mapping materialized") {
  auto &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");

  SUBCASE("Skill 1 trigger contract") {
    const auto *node = registry.GetNodeContract(1, 134);
    REQUIRE(node != nullptr);
    CHECK(node->role == SpecNodeRole::Trigger);
    CHECK(node->trigger.trigger_skill_id == 2);
    CHECK(node->scope_policy == ScopePolicy::SkillOnly);
  }

  SUBCASE("Skill 3 & 6 cross-skill trigger contracts target skill 2") {
    // 技能 3 的 335 与技能 6 的 635 均为 Trigger 节点并跨技能触发技能 2；
    // 此断言锁定既有数据契约（触发目标固定为技能 2）。
    const auto *skill3Trigger = registry.GetNodeContract(3, 335);
    REQUIRE(skill3Trigger != nullptr);
    CHECK(skill3Trigger->role == SpecNodeRole::Trigger);
    CHECK(skill3Trigger->trigger.trigger_skill_id == 2);
    CHECK(skill3Trigger->trigger.requires_crit == true);

    const auto *skill6Trigger = registry.GetNodeContract(6, 635);
    REQUIRE(skill6Trigger != nullptr);
    CHECK(skill6Trigger->role == SpecNodeRole::Trigger);
    CHECK(skill6Trigger->trigger.trigger_skill_id == 2);
  }

  SUBCASE("Skill 8 transmuter role") {
    const auto *node = registry.GetNodeContract(8, 870);
    REQUIRE(node != nullptr);
    CHECK(node->role == SpecNodeRole::Transmuter);
  }

  SUBCASE("Skill 9 global scope policy") {
    const auto *node = registry.GetNodeContract(9, 991);
    REQUIRE(node != nullptr);
    CHECK(node->role == SpecNodeRole::Passive);
    CHECK(node->scope_policy == ScopePolicy::GlobalWhileBuffActive);
    CHECK(node->resist_model == ResistModel::TypeD_StatToPenetration);
  }

  SUBCASE("Anti-meta node contract fields are materialized") {
    const auto *skill2NodeA = registry.GetNodeContract(2, 213);
    const auto *skill2NodeB = registry.GetNodeContract(2, 214);
    REQUIRE(skill2NodeA != nullptr);
    REQUIRE(skill2NodeB != nullptr);
    CHECK(skill2NodeA->keystone_exclusion_group == 1);
    CHECK(skill2NodeB->keystone_exclusion_group == 1);
    CHECK(skill2NodeA->cost_affix == CostAffixPreset::HeavyMomentum);

    const auto *skill3NodeA = registry.GetNodeContract(3, 370);
    const auto *skill3NodeB = registry.GetNodeContract(3, 372);
    REQUIRE(skill3NodeA != nullptr);
    REQUIRE(skill3NodeB != nullptr);
    CHECK(skill3NodeA->role == SpecNodeRole::Transmuter);
    CHECK(skill3NodeB->role == SpecNodeRole::Transmuter);
    // 组号在每棵树内自 1 起连续，转质互斥对取 keystone 组之后的组号（RD-01）
    CHECK(skill3NodeA->keystone_exclusion_group == 3);
    CHECK(skill3NodeB->keystone_exclusion_group == 3);

    const auto *skill9NodeA = registry.GetNodeContract(9, 989);
    const auto *skill9NodeB = registry.GetNodeContract(9, 972);
    REQUIRE(skill9NodeA != nullptr);
    REQUIRE(skill9NodeB != nullptr);
    CHECK(skill9NodeA->role == SpecNodeRole::Transmuter);
    CHECK(skill9NodeB->role == SpecNodeRole::Transmuter);
    // 972/989 为 skill9 的转质互斥对，组号位于 977/980/981/954 之后（RD-01）
    CHECK(skill9NodeA->keystone_exclusion_group == 4);
    CHECK(skill9NodeB->keystone_exclusion_group == 4);
  }

  SUBCASE("Skill 4 keystone/passive node contract is exact") {
    // 契约 keystone 精确集合 {412, 433, 434, 470}；413 破釜沉舟为被动。
    // 运行结构 SkillContract 无 keystone_node_ids 字段，故按树内角色集合断言：
    // 既校验成员角色，也校验 Keystone 总数，拒绝未来多出的 Keystone 蒙混过关。
    const auto *contract = registry.GetSkillContract(4);
    REQUIRE(contract != nullptr);

    const auto *tree = registry.GetSkillTree(4);
    REQUIRE(tree != nullptr);

    const std::array<uint32_t, 4> expected_keystones = {412, 433, 434, 470};
    int keystone_count = 0;
    for (const auto &[node_id, _] : tree->nodes) {
      const auto *node = registry.GetNodeContract(4, node_id);
      if (!node) {
        continue;
      }
      if (node->role == SpecNodeRole::Keystone) {
        ++keystone_count;
      }
    }
    CHECK(keystone_count == static_cast<int>(expected_keystones.size()));
    for (const uint32_t id : expected_keystones) {
      CAPTURE(id);
      const auto *node = registry.GetNodeContract(4, id);
      REQUIRE(node != nullptr);
      CHECK(node->role == SpecNodeRole::Keystone);
    }

    const auto *node413 = registry.GetNodeContract(4, 413);
    REQUIRE(node413 != nullptr);
    CHECK(node413->role == SpecNodeRole::Passive);
    CHECK(node413->scope_policy == ScopePolicy::SkillOnly);
    CHECK_FALSE(node413->affects_sword_intent);
    CHECK_FALSE(node413->affects_sword_step);

    // 472/474 为转质节点且互斥组一致（组号位于 keystone 组之后，RD-01）
    const auto *node472 = registry.GetNodeContract(4, 472);
    const auto *node474 = registry.GetNodeContract(4, 474);
    REQUIRE(node472 != nullptr);
    REQUIRE(node474 != nullptr);
    CHECK(node472->role == SpecNodeRole::Transmuter);
    CHECK(node474->role == SpecNodeRole::Transmuter);
    CHECK(node472->keystone_exclusion_group == 3);
    CHECK(node474->keystone_exclusion_group == 3);
  }

  SUBCASE("Skill 10 signature contract is materialized") {
    const auto *tree = registry.GetSkillTree(10);
    REQUIRE(tree != nullptr);
    CHECK(tree->nodes.size() == 26);

    const auto *contract = registry.GetSkillContract(10);
    REQUIRE(contract != nullptr);
    CHECK(contract->min_nodes == 26);
    CHECK(contract->max_nodes == 26);
    CHECK(contract->has_sword_intent_node);
    CHECK(contract->has_synergy_node);
    CHECK(contract->transmuter_node_ids[0] == 1021);
    CHECK(contract->transmuter_node_ids[1] == 1022);

    const auto *trigger = registry.GetNodeContract(10, 1011);
    REQUIRE(trigger != nullptr);
    CHECK(trigger->role == SpecNodeRole::Trigger);
    CHECK(trigger->trigger.trigger_skill_id == 10);
    CHECK(trigger->trigger.effectiveness == doctest::Approx(0.35f));

    const auto *synergy = registry.GetNodeContract(10, 1017);
    REQUIRE(synergy != nullptr);
    CHECK(synergy->role == SpecNodeRole::Synergy);
    CHECK(synergy->affects_sword_step);

    const auto *loop = registry.GetNodeContract(10, 1013);
    REQUIRE(loop != nullptr);
    CHECK(loop->role == SpecNodeRole::Keystone);
    CHECK(loop->affects_sword_intent);
    CHECK(loop->keystone_exclusion_group == 2);

    const auto *orbit = registry.GetNodeContract(10, 1021);
    const auto *starfall = registry.GetNodeContract(10, 1022);
    REQUIRE(orbit != nullptr);
    REQUIRE(starfall != nullptr);
    CHECK(orbit->role == SpecNodeRole::Transmuter);
    CHECK(starfall->role == SpecNodeRole::Transmuter);
    // skill10 例外：keystone 1007 与转质 1021/1022 并入组 1（RD-01）
    const auto *phase = registry.GetNodeContract(10, 1007);
    REQUIRE(phase != nullptr);
    CHECK(phase->keystone_exclusion_group == 1);
    CHECK(orbit->keystone_exclusion_group == 1);
    CHECK(starfall->keystone_exclusion_group == 1);
  }

  SUBCASE("Skill 9 Phantom Trance contract is materialized") {
    const auto *tree = registry.GetSkillTree(9);
    REQUIRE(tree != nullptr);
    CHECK(tree->nodes.size() == 29);

    const auto *contract = registry.GetSkillContract(9);
    REQUIRE(contract != nullptr);
    CHECK(contract->min_nodes == 29);
    CHECK(contract->max_nodes == 29);
    CHECK(contract->max_triggers == 1);
    CHECK(contract->max_transmuters == 1);
    CHECK(contract->has_sword_intent_node);
    CHECK(contract->has_synergy_node);
    CHECK(contract->transmuter_node_ids[0] == 989);
    CHECK(contract->transmuter_node_ids[1] == 972);
    const auto *synergy = registry.GetNodeContract(9, 993);
    REQUIRE(synergy != nullptr);
    CHECK(synergy->role == SpecNodeRole::Synergy);

    const auto *trigger = registry.GetNodeContract(9, 935);
    REQUIRE(trigger != nullptr);
    CHECK(trigger->role == SpecNodeRole::Trigger);
    CHECK(trigger->trigger.trigger_skill_id == 8);
    CHECK(trigger->trigger.base_chance == doctest::Approx(0.2f));
    CHECK(trigger->trigger.requires_melee_hit);
    CHECK(trigger->trigger.required_window == TriggerWindow::DeathSeal);
    CHECK(trigger->trigger.internal_cooldown == doctest::Approx(0.5f));

    int transmuter_count = 0;
    int keystone_count = 0;
    int synergy_count = 0;
    for (const auto &[node_id, _] : tree->nodes) {
      const auto *node = registry.GetNodeContract(9, node_id);
      if (!node) {
        continue;
      }
      if (node->role == SpecNodeRole::Transmuter) {
        ++transmuter_count;
      } else if (node->role == SpecNodeRole::Keystone) {
        ++keystone_count;
      } else if (node->role == SpecNodeRole::Synergy) {
        ++synergy_count;
      }
    }
    CHECK(transmuter_count == 2);
    CHECK(synergy_count == 1);
    CHECK(keystone_count == 4);
  }

  SUBCASE("Skill 11 Heavenly Sword mastery contract is materialized") {
    const auto *skill = registry.GetSkill(11);
    REQUIRE(skill != nullptr);
    CHECK(skill->name_key == "天剑降临");

    const auto *tree = registry.GetSkillTree(11);
    REQUIRE(tree != nullptr);
    CHECK(tree->nodes.size() == 25);
    CHECK(tree->nodes.contains(1124));

    const auto *contract = registry.GetSkillContract(11);
    REQUIRE(contract != nullptr);
    CHECK(contract->min_nodes == 25);
    CHECK(contract->max_nodes == 25);
    CHECK(contract->has_sword_intent_node);
    CHECK(contract->has_synergy_node);
    CHECK(contract->transmuter_node_ids[0] == 0);
    CHECK(contract->transmuter_node_ids[1] == 0);

    const auto *trigger = registry.GetNodeContract(11, 1111);
    REQUIRE(trigger != nullptr);
    CHECK(trigger->role == SpecNodeRole::Trigger);
    CHECK(trigger->trigger.trigger_skill_id == 11);
    CHECK(trigger->trigger.effectiveness == doctest::Approx(0.10f));

    const auto *synergy = registry.GetNodeContract(11, 1117);
    REQUIRE(synergy != nullptr);
    CHECK(synergy->role == SpecNodeRole::Synergy);

    const auto *impact = registry.GetNodeContract(11, 1107);
    const auto *loop = registry.GetNodeContract(11, 1113);
    const auto *attune = registry.GetNodeContract(11, 1120);
    REQUIRE(impact != nullptr);
    REQUIRE(loop != nullptr);
    REQUIRE(attune != nullptr);
    CHECK(impact->role == SpecNodeRole::Keystone);
    CHECK(loop->role == SpecNodeRole::Keystone);
    CHECK(attune->role == SpecNodeRole::Keystone);
  }

  SUBCASE("Skill 12 Blood Sea mastery contract is materialized") {
    const auto *skill = registry.GetSkill(12);
    REQUIRE(skill != nullptr);
    CHECK(skill->name_key == "血海");

    const auto *tree = registry.GetSkillTree(12);
    REQUIRE(tree != nullptr);
    CHECK(tree->nodes.size() == 25);
    CHECK(tree->nodes.contains(1224));

    const auto *contract = registry.GetSkillContract(12);
    REQUIRE(contract != nullptr);
    CHECK(contract->min_nodes == 25);
    CHECK(contract->max_nodes == 25);
    CHECK(contract->has_sword_intent_node);
    CHECK(contract->has_synergy_node);
    CHECK(contract->transmuter_node_ids[0] == 1221);
    CHECK(contract->transmuter_node_ids[1] == 1222);

    const auto *trigger = registry.GetNodeContract(12, 1211);
    REQUIRE(trigger != nullptr);
    CHECK(trigger->role == SpecNodeRole::Trigger);
    CHECK(trigger->trigger.trigger_skill_id == 12);
    CHECK(trigger->trigger.effectiveness == doctest::Approx(0.3f));

    const auto *synergy = registry.GetNodeContract(12, 1217);
    REQUIRE(synergy != nullptr);
    CHECK(synergy->role == SpecNodeRole::Synergy);

    const auto *keystoneA = registry.GetNodeContract(12, 1207);
    const auto *keystoneB = registry.GetNodeContract(12, 1213);
    const auto *keystoneC = registry.GetNodeContract(12, 1220);
    const auto *transmuterA = registry.GetNodeContract(12, 1221);
    const auto *transmuterB = registry.GetNodeContract(12, 1222);
    REQUIRE(keystoneA != nullptr);
    REQUIRE(keystoneB != nullptr);
    REQUIRE(keystoneC != nullptr);
    REQUIRE(transmuterA != nullptr);
    REQUIRE(transmuterB != nullptr);
    CHECK(keystoneA->role == SpecNodeRole::Keystone);
    CHECK(keystoneB->role == SpecNodeRole::Keystone);
    CHECK(keystoneC->role == SpecNodeRole::Keystone);
    CHECK(transmuterA->role == SpecNodeRole::Transmuter);
    CHECK(transmuterB->role == SpecNodeRole::Transmuter);
    // skill12 的 1207/1213/1220 同组 1，转质 1221/1222 为组 2（RD-01）
    CHECK(keystoneA->keystone_exclusion_group == 1);
    CHECK(keystoneB->keystone_exclusion_group == 1);
    CHECK(keystoneC->keystone_exclusion_group == 1);
    CHECK(transmuterA->keystone_exclusion_group == 2);
    CHECK(transmuterB->keystone_exclusion_group == 2);
  }
}

TEST_CASE("[Integration] SkillContract - Structural alignment matrix (skills 1..9)") {
  auto &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");

  const std::array<uint32_t, 9> expected_trigger_nodes = {
      134, 254, 335, 452, 513, 635, 714, 855, 935};

  for (uint32_t skill_id = 1; skill_id <= 9; ++skill_id) {
    CAPTURE(skill_id);

    const auto *tree = registry.GetSkillTree(skill_id);
    REQUIRE(tree != nullptr);

    const auto *contract = registry.GetSkillContract(skill_id);
    REQUIRE(contract != nullptr);
    CHECK(tree->nodes.size() >= contract->min_nodes);
    CHECK(tree->nodes.size() <= contract->max_nodes);
    CHECK(contract->min_nodes <= contract->max_nodes);
    CHECK(contract->max_triggers == 1);
    // 技能 3（灵剑决）~ 技能 9（绝影绝剑）互斥收束为 1
    CHECK(contract->max_transmuters ==
          ((skill_id >= 3 && skill_id <= 9) ? 1 : 2));

    int trigger_count = 0;
    int synergy_count = 0;
    int transmuter_count = 0;
    int keystone_count = 0;
    uint32_t trigger_node_id = 0;

    for (const auto &[node_id, _] : tree->nodes) {
      const auto *node = registry.GetNodeContract(skill_id, node_id);
      if (!node) {
        continue;
      }
      switch (node->role) {
      case SpecNodeRole::Trigger:
        ++trigger_count;
        trigger_node_id = node->node_id;
        break;
      case SpecNodeRole::Synergy:
        ++synergy_count;
        break;
      case SpecNodeRole::Transmuter:
        ++transmuter_count;
        break;
      case SpecNodeRole::Keystone:
        ++keystone_count;
        break;
      default:
        break;
      }
    }

    CHECK(trigger_count == 1);
    CHECK(trigger_node_id == expected_trigger_nodes[skill_id - 1]);
    CHECK(synergy_count >= (skill_id == 4 ? 0 : 1));
    CHECK(transmuter_count == 2);
    CHECK(keystone_count >= 2);
  }
}

TEST_CASE("[Integration] SkillContract - Node 213 does not get implicit cost_affix") {
  namespace fs = std::filesystem;

  const fs::path tempFile =
      fs::temp_directory_path() / "nmd_skill_contract_no_affix_213.json";
  {
    std::ofstream out(tempFile, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out << R"({
  "skills": [
    {
      "id": 42,
      "name_key": "TestSkill",
      "mana_cost": 0,
      "cooldown": 0,
      "talent_tree": [
        {
          "id": 213,
          "name_key": "Node213",
          "desc_key": "Node213Desc",
          "icon_id": 0,
          "x": 0,
          "y": 0,
          "max_points": 1,
          "current_points": 0,
          "is_key_node": true,
          "prerequisites": [],
          "stat_modifiers": [],
          "damage_modifiers": [],
          "tags_to_add": []
        }
      ],
      "skill_contract": {
        "skill_id": 42,
        "min_nodes": 1,
        "max_nodes": 1,
        "nodes": [
          {
            "node_id": 213,
            "role": "Keystone"
          }
        ]
      }
    }
  ]
})";
  }

  auto &registry = SkillRegistry::Get();
  registry.LoadFromJson(tempFile.string());
  const auto *node = registry.GetNodeContract(42, 213);
  REQUIRE(node != nullptr);
  CHECK(node->cost_affix == CostAffixPreset::None);

  std::error_code ec;
  fs::remove(tempFile, ec);
}

TEST_CASE("[Integration] SkillContract - SaveSkillTreeLayout persists relative coordinates") {
  namespace fs = std::filesystem;

  const fs::path tempDir =
      fs::temp_directory_path() / "nmd_skill_tree_layout_save_test";
  const fs::path skillsFile = tempDir / "skills.json";
  const fs::path masteryFile = tempDir / "mastery_skill_trees.json";
  std::error_code ec;
  fs::remove_all(tempDir, ec);
  fs::create_directories(tempDir, ec);
  REQUIRE(!ec);

  {
    std::ofstream out(skillsFile, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out << R"({
  "skills": [
    {
      "id": 10,
      "name_key": "SevenStarSlash",
      "desc_key": "Test",
      "mana_cost": 40,
      "cooldown": 12,
      "icon_id": 10,
      "tags": ["Physical"],
      "params": {}
    }
  ]
})";
  }

  {
    std::ofstream out(masteryFile, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out << R"({
  "skills": [
    {
      "skill_id": 10,
      "talent_tree": [
        {
          "id": 1000,
          "name_key": "RootA",
          "desc_key": "",
          "icon_id": 1000,
          "max_points": 1,
          "x": 1.0,
          "y": 2.0,
          "prerequisites": [],
          "stat_modifiers": []
        },
        {
          "id": 1001,
          "name_key": "Child",
          "desc_key": "",
          "icon_id": 1001,
          "max_points": 1,
          "x": 3.0,
          "y": 4.0,
          "prerequisites": [{"node_id": 1000, "required_points": 1}],
          "stat_modifiers": []
        },
        {
          "id": 1002,
          "name_key": "Fork",
          "desc_key": "",
          "icon_id": 1002,
          "max_points": 1,
          "x": 1.0,
          "y": -1.0,
          "prerequisites": [
            {"node_id": 1001, "required_points": 1},
            {"node_id": 1000, "required_points": 1}
          ],
          "stat_modifiers": []
        }
      ]
    }
  ]
})";
  }

  auto &registry = SkillRegistry::Get();
  registry.LoadFromJson(skillsFile.string());

  auto *tree = registry.GetMutableSkillTree(10);
  REQUIRE(tree != nullptr);
  tree->nodes[1000].x = 4.0f;
  tree->nodes[1000].y = 5.0f;
  tree->nodes[1001].x = 7.0f;
  tree->nodes[1001].y = 11.0f;
  tree->nodes[1002].x = 8.5f;
  tree->nodes[1002].y = 9.5f;

  REQUIRE(registry.SaveSkillTreeLayout(10));

  std::ifstream in(masteryFile, std::ios::binary);
  REQUIRE(in.is_open());
  nlohmann::json saved;
  in >> saved;
  const auto &nodes = saved.at("skills").at(0).at("talent_tree");
  REQUIRE(nodes.size() == 3);

  CHECK(nodes.at(0).at("x").get<float>() == doctest::Approx(4.0f));
  CHECK(nodes.at(0).at("y").get<float>() == doctest::Approx(5.0f));
  CHECK(nodes.at(1).at("x").get<float>() == doctest::Approx(3.0f));
  CHECK(nodes.at(1).at("y").get<float>() == doctest::Approx(6.0f));
  CHECK(nodes.at(2).at("x").get<float>() == doctest::Approx(1.5f));
  CHECK(nodes.at(2).at("y").get<float>() == doctest::Approx(-1.5f));

  fs::remove_all(tempDir, ec);
}

TEST_CASE("[Integration] SkillContract - Keystone exclusion groups (RD-01)") {
  auto &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");

  // RD-01：互斥组语义由「组内至少 2 个节点」放宽为「每组至少 1 个」，
  // 组号 0 表示不参与互斥；以下用例锁定这三条语义不被回退。
  SUBCASE("单节点组合法加载") {
    namespace fs = std::filesystem;
    const fs::path tempFile =
        fs::temp_directory_path() / "nmd_skill_contract_singleton_group.json";
    {
      std::ofstream out(tempFile, std::ios::binary | std::ios::trunc);
      REQUIRE(out.is_open());
      out << R"({
  "skills": [
    {
      "id": 42,
      "name_key": "TestSkill",
      "mana_cost": 0,
      "cooldown": 0,
      "talent_tree": [
        {
          "id": 213,
          "name_key": "Node213",
          "desc_key": "Node213Desc",
          "icon_id": 0,
          "x": 0,
          "y": 0,
          "max_points": 1,
          "current_points": 0,
          "is_key_node": true,
          "prerequisites": [],
          "stat_modifiers": [],
          "damage_modifiers": [],
          "tags_to_add": []
        }
      ],
      "skill_contract": {
        "skill_id": 42,
        "min_nodes": 1,
        "max_nodes": 1,
        "nodes": [
          {
            "node_id": 213,
            "role": "Keystone",
            "keystone_exclusion_group": 2
          }
        ]
      }
    }
  ]
})";
    }

    registry.LoadFromJson(tempFile.string());
    std::string error;
    // RD-01：单节点独占一组时校验必须通过，不得再报「fewer than 2 nodes」。
    CHECK(registry.ValidateSkillContract(42, &error));
    CHECK(error.empty());
    const auto *node = registry.GetNodeContract(42, 213);
    REQUIRE(node != nullptr);
    CHECK(node->keystone_exclusion_group == 2);

    std::error_code ec;
    fs::remove(tempFile, ec);
  }

  SUBCASE("同组互斥、跨组不互斥、组号 0 不参与") {
    // 技能 4：412/433/434 为组 1，470 为组 2，413 为组号 0 的被动节点。
    entt::registry ecs;
    const entt::entity caster = ecs.create();
    auto &active = ecs.emplace<ActiveSkillsComponent>(caster);
    active.specialized_slots[0].skill_id = 4;
    active.specialized_slots[0].allocated_points[412] = 1;

    const auto excluded = [&](uint32_t node_id) {
      return SkillSystem::IsNodeExcludedByMutualKeystone(ecs, caster, 4,
                                                         node_id);
    };
    CHECK_FALSE(excluded(412)); // 已选中的组 1 节点不排斥自身
    CHECK(excluded(433));       // 同组 1 的其余 keystone 仍互斥
    CHECK(excluded(434));
    CHECK_FALSE(excluded(470)); // 组 2 与组 1 跨组，不互斥
    CHECK_FALSE(excluded(413)); // 组号 0 不参与互斥
  }

  SUBCASE("每树分组集合与权威映射一致") {
    using GroupMap = std::map<uint32_t, uint8_t>;
    const std::map<uint32_t, GroupMap> expected = {
        {1, {{113, 1}, {154, 2}, {170, 3}, {172, 3}}},
        {2, {{213, 1}, {214, 1}, {234, 1}, {253, 2}, {270, 3}, {272, 3}}},
        {3, {{313, 2}, {330, 1}, {351, 1}, {370, 3}, {372, 3}}},
        {4, {{412, 1}, {433, 1}, {434, 1}, {470, 2}, {472, 3}, {474, 3}}},
        {5, {{533, 1}, {534, 2}, {550, 1}, {570, 3}, {572, 3}}},
        {6, {{613, 2}, {633, 1}, {634, 1}, {653, 3}, {670, 4}, {672, 4}}},
        {7, {{711, 1}, {732, 1}, {770, 2}, {772, 2}}},
        {8, {{810, 1}, {815, 2}, {854, 1}, {870, 3}, {872, 3}}},
        {9, {{954, 3}, {972, 4}, {977, 1}, {980, 1}, {981, 2}, {989, 4}}},
        {10, {{1007, 1}, {1013, 2}, {1021, 1}, {1022, 1}, {1025, 3}}},
        {11, {{1107, 1}, {1113, 1}, {1120, 2}}},
        {12, {{1207, 1}, {1213, 1}, {1220, 1}, {1221, 2}, {1222, 2}}},
    };

    for (const auto &[skill_id, want] : expected) {
      CAPTURE(skill_id);
      const auto *tree = registry.GetSkillTree(skill_id);
      REQUIRE(tree != nullptr);
      for (const auto &[node_id, _] : tree->nodes) {
        const auto *node = registry.GetNodeContract(skill_id, node_id);
        if (node == nullptr) {
          continue;
        }
        CAPTURE(node_id);
        const auto it = want.find(node_id);
        if (it == want.end()) {
          // 未列入权威映射的节点必须不携带组号。
          CHECK(node->keystone_exclusion_group == 0);
        } else {
          CHECK(node->keystone_exclusion_group == it->second);
        }
        // 每个 keystone 角色节点都必须落在某个非 0 组内。
        if (node->role == SpecNodeRole::Keystone) {
          CHECK(node->keystone_exclusion_group != 0);
        }
      }
    }
  }
}

} // namespace NoMoreDay
