#include "TestCommon.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/serialization/ItemSerialization.hpp"
#include "game/foundation/data/TalentData.hpp"
#include "game/systems/item/ItemFactory.hpp"

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using namespace NoMoreDay;

namespace {

nlohmann::json MakeAffixJson() {
  return nlohmann::json{{"type", static_cast<uint16_t>(AffixType::Strength)},
                        {"value", 12.5f},
                        {"tier", 2},
                        {"isPrefix", true}};
}

nlohmann::json MakeAffixDefinitionJson(uint16_t type, bool isPrefix) {
  return nlohmann::json{
      {"id", "test_status_skill_affix"},
      {"type", type},
      {"nameTemplate", "Test Affix"},
      {"isPrefix", isPrefix},
      {"allowedTags", nlohmann::json::array({"weapon"})},
      {"tiers",
       nlohmann::json::array({{{"tier", 1},
                               {"minLevel", 1},
                               {"minValue", 1.0f},
                               {"maxValue", 2.0f}}})}};
}

bool ContainsIds(const std::vector<uint32_t> &actual,
                 const std::vector<uint32_t> &expected) {
  return actual == expected;
}

} // namespace

TEST_CASE("[Unit] ItemPersistence - StatusSkillIds Affix JSON") {
  SUBCASE("Round-trip preserves all ids") {
    auto j = MakeAffixJson();
    j["status_skill_ids"] = {3001, 3002, 3003};
    Affix affix = j.get<Affix>();
    CHECK(ContainsIds(affix.status_skill_ids, {3001, 3002, 3003}));

    nlohmann::json out = affix;
    CHECK(out.contains("status_skill_ids"));
    CHECK(ContainsIds(out.at("status_skill_ids").get<std::vector<uint32_t>>(),
                      {3001, 3002, 3003}));
    CHECK(out.get<Affix>().status_skill_ids == affix.status_skill_ids);
  }

  SUBCASE("Missing field defaults to empty and old JSON stays compatible") {
    auto j = MakeAffixJson();
    Affix affix;
    affix.status_skill_ids = {9999};
    REQUIRE_NOTHROW(affix = j.get<Affix>());
    CHECK(affix.status_skill_ids.empty());

    nlohmann::json out = affix;
    CHECK_FALSE(out.contains("status_skill_ids"));
  }

  SUBCASE("Empty array parses as empty") {
    auto j = MakeAffixJson();
    j["status_skill_ids"] = nlohmann::json::array();
    CHECK(j.get<Affix>().status_skill_ids.empty());
  }

  SUBCASE("Invalid types, negatives and out-of-range values are ignored") {
    auto j = MakeAffixJson();
    j["status_skill_ids"] = {3001, "bad", -5, 4294967296LL, 2.5, true, 3002};
    Affix affix;
    REQUIRE_NOTHROW(affix = j.get<Affix>());
    CHECK(ContainsIds(affix.status_skill_ids, {3001, 3002}));

    auto nonArray = MakeAffixJson();
    nonArray["status_skill_ids"] = "not-an-array";
    Affix nonArrayAffix;
    nonArrayAffix.status_skill_ids = {1234};
    REQUIRE_NOTHROW(nonArrayAffix = nonArray.get<Affix>());
    CHECK(nonArrayAffix.status_skill_ids.empty());
  }
}

TEST_CASE("[Unit] ItemPersistence - StatusSkillIds AffixDefinition JSON") {
  SUBCASE("Round-trip preserves ids") {
    auto j = MakeAffixDefinitionJson(18, true);
    j["status_skill_ids"] = {3101, 3102};
    AffixDefinition def = j.get<AffixDefinition>();
    CHECK(ContainsIds(def.status_skill_ids, {3101, 3102}));

    nlohmann::json out = def;
    CHECK(out.contains("status_skill_ids"));
    CHECK(out.get<AffixDefinition>().status_skill_ids == def.status_skill_ids);
  }

  SUBCASE("Missing field defaults to empty and is omitted on write") {
    auto j = MakeAffixDefinitionJson(18, true);
    AffixDefinition def;
    def.status_skill_ids = {1};
    REQUIRE_NOTHROW(def = j.get<AffixDefinition>());
    CHECK(def.status_skill_ids.empty());
    nlohmann::json out = def;
    CHECK_FALSE(out.contains("status_skill_ids"));
  }

  SUBCASE("Tolerates malformed entries") {
    auto j = MakeAffixDefinitionJson(18, true);
    j["status_skill_ids"] = {3101, nullptr, -1, 3102, {}};
    AffixDefinition def;
    REQUIRE_NOTHROW(def = j.get<AffixDefinition>());
    CHECK(ContainsIds(def.status_skill_ids, {3101, 3102}));
  }
}

TEST_CASE("[Unit] ItemPersistence - StatusSkillIds SetBonus JSON") {
  SUBCASE("Round-trip preserves ids and affix ids") {
    nlohmann::json j = {{"requiredCount", 2},
                        {"bonuses", nlohmann::json::array()},
                        {"status_skill_ids", {3201, 3202}}};
    j["bonuses"].push_back(MakeAffixJson());
    j["bonuses"][0]["status_skill_ids"] = {3301};
    SetBonus bonus = j.get<SetBonus>();
    REQUIRE(bonus.requiredCount == 2);
    REQUIRE(bonus.bonuses.size() == 1);
    CHECK(bonus.bonuses[0].status_skill_ids == std::vector<uint32_t>{3301});
    CHECK(ContainsIds(bonus.status_skill_ids, {3201, 3202}));

    nlohmann::json out = bonus;
    CHECK(out.contains("status_skill_ids"));
    SetBonus restored = out.get<SetBonus>();
    CHECK(restored.status_skill_ids == bonus.status_skill_ids);
    REQUIRE(restored.bonuses.size() == 1);
    CHECK(restored.bonuses[0].status_skill_ids ==
          std::vector<uint32_t>{3301});
  }

  SUBCASE("Legacy JSON without status_skill_ids parses as empty") {
    nlohmann::json j = {{"requiredCount", 3}, {"bonuses", nlohmann::json::array()}};
    SetBonus bonus;
    bonus.status_skill_ids = {42};
    REQUIRE_NOTHROW(bonus = j.get<SetBonus>());
    CHECK(bonus.requiredCount == 3);
    CHECK(bonus.status_skill_ids.empty());
    nlohmann::json out = bonus;
    CHECK_FALSE(out.contains("status_skill_ids"));
  }

  SUBCASE("Invalid entries ignored") {
    nlohmann::json j = {{"requiredCount", 1},
                        {"bonuses", nlohmann::json::array()},
                        {"status_skill_ids", {3201, -7, "x", 3202}}};
    SetBonus bonus;
    REQUIRE_NOTHROW(bonus = j.get<SetBonus>());
    CHECK(ContainsIds(bonus.status_skill_ids, {3201, 3202}));
  }
}

TEST_CASE("[Unit] ItemPersistence - StatusSkillIds StarNode JSON") {
  SUBCASE("Round-trip preserves ids") {
    nlohmann::json j = {{"id", 101},
                        {"name_key", "star_test"},
                        {"status_skill_ids", {3401, 3402, 3403}}};
    StarNode node = j.get<StarNode>();
    REQUIRE(node.id == 101);
    CHECK(ContainsIds(node.status_skill_ids, {3401, 3402, 3403}));

    nlohmann::json out = node;
    CHECK(out.contains("status_skill_ids"));
    StarNode restored = out.get<StarNode>();
    CHECK(restored.status_skill_ids == node.status_skill_ids);
  }

  SUBCASE("Legacy JSON without field parses as empty") {
    nlohmann::json j = {{"id", 102}, {"name_key", "legacy_star"}};
    StarNode node;
    node.status_skill_ids = {77};
    REQUIRE_NOTHROW(node = j.get<StarNode>());
    CHECK(node.id == 102);
    CHECK(node.status_skill_ids.empty());
  }

  SUBCASE("Malformed entries ignored safely") {
    nlohmann::json j = {{"id", 103},
                        {"status_skill_ids",
                         {3401, "bad", -1, 4294967296LL, 3402}}};
    StarNode node;
    REQUIRE_NOTHROW(node = j.get<StarNode>());
    CHECK(ContainsIds(node.status_skill_ids, {3401, 3402}));

    nlohmann::json wrongType = {{"id", 104}, {"status_skill_ids", 123}};
    StarNode node2;
    node2.status_skill_ids = {88};
    REQUIRE_NOTHROW(node2 = wrongType.get<StarNode>());
    CHECK(node2.status_skill_ids.empty());
  }
}

TEST_CASE("[Unit] ItemPersistence - ItemFactory inherits StatusSkillIds") {
  TestSetupScope scope;

  // 18/20/21 暂未出现在正式 affixes.json 中，测试专用定义不会覆盖已加载定义。
  const int kTypeWithIds = 22;
  const int kTypeEmpty = 34;

  auto withIds = MakeAffixDefinitionJson(static_cast<uint16_t>(kTypeWithIds), true);
  withIds["id"] = "test_status_skill_affix_with_ids";
  withIds["status_skill_ids"] = {3501, 3502};
  auto emptyIds = MakeAffixDefinitionJson(static_cast<uint16_t>(kTypeEmpty), false);
  emptyIds["id"] = "test_status_skill_affix_empty";

  const std::string tempPath = "build/test_status_skill_ids_affixes.json";
  {
    nlohmann::json root = nlohmann::json::array({withIds, emptyIds});
    std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out << root.dump();
  }
  // TestSetupScope 每次都会追加加载默认词缀，这里清空后只保留本测试定义，
  // 保证随机 roll 路径稳定覆盖到带 status_skill_ids 的自定义词缀。
  ItemFactory::ClearAffixDefinitionsForTests();
  ItemFactory::loadAffixDefinitions(tempPath);
  std::error_code ec;
  std::filesystem::remove(tempPath, ec);

  const auto typeWithIds = static_cast<AffixType>(kTypeWithIds);
  const auto typeEmpty = static_cast<AffixType>(kTypeEmpty);

  SUBCASE("createAffix copies ids repeatedly") {
    for (int i = 0; i < 20; ++i) {
      const Affix affix = ItemFactory::createAffix(typeWithIds, 1);
      REQUIRE(affix.type == typeWithIds);
      CHECK(ContainsIds(affix.status_skill_ids, {3501, 3502}));

      const Affix emptyAffix = ItemFactory::createAffix(typeEmpty, 1);
      CHECK(emptyAffix.type == typeEmpty);
      CHECK(emptyAffix.status_skill_ids.empty());
    }
  }

  SUBCASE("generateRandomAffix copies ids when picking the definition") {
    // 固定种子，避免依赖前序用例的全局 RNG 状态。
    ItemFactory::SetRandomSeedForTests(0x5A17u);
    int seen = 0;
    int emptySeen = 0;
    for (int i = 0; i < 64; ++i) {
      const bool isPrefix = (i % 2) == 0;
      const Affix affix =
          ItemFactory::generateRandomAffix(30, isPrefix, EquipmentSlot::MainHand);
      if (affix.type == typeWithIds) {
        ++seen;
        CHECK(ContainsIds(affix.status_skill_ids, {3501, 3502}));
      } else if (affix.type == typeEmpty) {
        ++emptySeen;
        CHECK(affix.status_skill_ids.empty());
      }
    }
    CHECK(seen > 0);
    CHECK(emptySeen > 0);
  }

  SUBCASE("createWeapon rollAffixes path copies ids and survives repeated rolls") {
    ItemFactory::SetRandomSeedForTests(0xBEEFu);
    int seen = 0;
    int emptySeen = 0;
    entt::registry registry;
    for (int i = 0; i < 256; ++i) {
      const entt::entity entity =
          ItemFactory::createWeapon(registry, 30, Rarity::Ancient);
      const ItemComponent &item = registry.get<ItemComponent>(entity);
      for (const auto &affix : item.affixes) {
        if (affix.type == typeWithIds) {
          ++seen;
          CHECK(ContainsIds(affix.status_skill_ids, {3501, 3502}));
        } else if (affix.type == typeEmpty) {
          ++emptySeen;
          CHECK(affix.status_skill_ids.empty());
        }
      }
    }
    CHECK(seen > 0);
    CHECK(emptySeen > 0);
  }
}
