#include "TestCommon.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/serialization/ItemSerialization.hpp"
#include "game/systems/item/ItemFactory.hpp"

#include <nlohmann/json.hpp>
#include <string>

using namespace NoMoreDay;

namespace {

Affix MakeAffix(AffixType type, float value, int tier) {
  Affix affix{};
  affix.type = type;
  affix.value = value;
  affix.tier = tier;
  affix.isLegendary = IsLegendaryAffix(type);
  return affix;
}

std::string FormatTemplate(const char *tpl, float value, int tier) {
  char buffer[256];
  FormatAffixDescriptionTemplate(tpl, value, tier, buffer, sizeof(buffer));
  return std::string(buffer);
}

} // namespace

TEST_CASE("[Unit] Affix Tooltip - Normal Affix Description Unchanged") {
  TestSetupScope scope;
  ItemFactory::initialize();

  const Affix crit = MakeAffix(AffixType::CritChance, 5.5f, 3);
  CHECK(std::string(GetAffixDescriptionRef(crit, true)) ==
        "[T3] +5.5% 暴击率");
  CHECK(std::string(GetAffixDescriptionRef(crit, false)) == "+5.5% 暴击率");

  // 普通词缀不应查询传奇描述模板。
  const auto lookup = GetAffixDescriptionLookup();
  REQUIRE(lookup != nullptr);
  CHECK(lookup(AffixType::CritChance) == nullptr);
}

TEST_CASE("[Unit] Affix Tooltip - Legendary Template Formatting") {
  TestSetupScope scope;
  ItemFactory::initialize();

  const Affix infernal = MakeAffix(static_cast<AffixType>(1001), 2.5f, 7);
  CHECK(std::string(GetAffixDescriptionRef(infernal, true)) ==
        "[T7] 暴击时引发火焰爆炸，造成 150% 火焰伤害并施加【点燃】（7 阶 · "
        "强度 2.5）");

  // 整数值不带小数点，${tier} 同步替换。
  const Affix integer_value = MakeAffix(static_cast<AffixType>(1001), 1.0f, 7);
  CHECK(std::string(GetAffixDescriptionRef(integer_value, false)) ==
        "暴击时引发火焰爆炸，造成 150% 火焰伤害并施加【点燃】（7 阶 · "
        "强度 1）");

  // 百分比字面量不被格式化吞掉，浮点占位符保留有效小数。
  const Affix frozen = MakeAffix(static_cast<AffixType>(1006), 0.05f, 7);
  CHECK(std::string(GetAffixDescriptionRef(frozen, true)) ==
        "[T7] 受到伤害时有 20% 几率释放冰霜新星，冻结周围敌人 1 秒（7 阶 · "
        "强度 0.05）");
}

TEST_CASE("[Unit] Affix Tooltip - Legendary Template Fallbacks") {
  TestSetupScope scope;
  ItemFactory::initialize();

  const auto lookup = GetAffixDescriptionLookup();
  REQUIRE(lookup != nullptr);
  // Batch3（1120）已补齐模板，不再回退 nameTemplate。
  const char *whirlwind_template = lookup(static_cast<AffixType>(1120));
  REQUIRE(whirlwind_template != nullptr);
  CHECK_FALSE(std::string(whirlwind_template).empty());

  const Affix whirlwind = MakeAffix(static_cast<AffixType>(1120), 1.0f, 7);
  CHECK(std::string(GetAffixDescriptionRef(whirlwind, true)) ==
        "[T7] 持剑移动时按攻速周期自动斩击周围敌人，移动速度 -30%（7 阶 · "
        "强度 1）");

  // 未注册的传奇 type（101 范围外的保留段）回退通用描述。
  const Affix unknown = MakeAffix(static_cast<AffixType>(1999), 1.0f, 4);
  CHECK(std::string(GetAffixDescriptionRef(unknown, true)) ==
        "[T4] 传奇词缀");
  CHECK(lookup(static_cast<AffixType>(1999)) == nullptr);
}

TEST_CASE("[Unit] Affix Tooltip - Template Literal Semantics") {
  // %% 输出字面量 %，未知占位符原样保留，超长模板安全截断。
  CHECK(FormatTemplate("暴击率 ${value}%% · 阶段 ${tier}", 1.0f, 7) ==
        "暴击率 1% · 阶段 7");
  CHECK(FormatTemplate("${unknown} ${value}", 3.5f, 2) ==
        "${unknown} 3.5");

  char small[8];
  FormatAffixDescriptionTemplate("1234567890", 1.0f, 1, small, sizeof(small));
  CHECK(std::string(small) == "1234567");
}

TEST_CASE("[Unit] Affix Tooltip - Description Template JSON Compatibility") {
  nlohmann::json without_template = nlohmann::json{
      {"id", "legacy_affix"},
      {"type", static_cast<uint16_t>(AffixType::Strength)},
      {"nameTemplate", "Test"},
      {"isPrefix", true},
      {"tiers", nlohmann::json::array()},
      {"allowedTags", nlohmann::json::array({"weapon"})}};
  const auto legacy = without_template.get<AffixDefinition>();
  CHECK(legacy.descriptionTemplate.empty());

  nlohmann::json with_template = without_template;
  with_template["descriptionTemplate"] = "强度 ${value}（${tier} 阶）";
  const auto parsed = with_template.get<AffixDefinition>();
  CHECK(parsed.descriptionTemplate == "强度 ${value}（${tier} 阶）");

  const nlohmann::json serialized = parsed;
  REQUIRE(serialized.contains("descriptionTemplate"));
  CHECK(serialized.at("descriptionTemplate").get<std::string>() ==
        parsed.descriptionTemplate);

  // 空模板不写回 JSON，保持旧存档/旧数据往返稳定。
  const nlohmann::json legacy_serialized = legacy;
  CHECK_FALSE(legacy_serialized.contains("descriptionTemplate"));
}