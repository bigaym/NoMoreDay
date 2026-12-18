#pragma once
#include "game/foundation/components/SkillDefs.hpp"
#include "game/foundation/components/Stats.hpp"
#include "game/foundation/data/StatusSkillIdsJson.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "raylib.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>


namespace NoMoreDay {

enum class AffixType : uint16_t {
  // --- Range Markers ---
  Normal_Start = 0,

  // Primary Stats
  Strength = Normal_Start,
  Dexterity, // 敏捷
  Intelligence,
  Vitality,      // 体质
  AllAttributes, // 所有属性

  // Offensive
  FlatPhysicalDamage,  // 基础物理伤害
  FlatFireDamage,      // 基础火焰伤害
  FlatColdDamage,      // 基础冰霜伤害
  FlatLightningDamage, // 基础闪电伤害
  FlatPoisonDamage,    // 基础毒素伤害
  FlatShadowDamage,    // 基础暗影伤害

  PercentPhysicalDamage,  // 百分比物理伤害
  PercentFireDamage,      // 百分比火焰伤害
  PercentColdDamage,      // 百分比冰霜伤害
  PercentLightningDamage, // 百分比闪电伤害
  PercentPoisonDamage,    // 百分比毒素伤害
  PercentShadowDamage,    // 百分比暗影伤害

  CritChance,  // 暴击几率
  CritDamage,  // 暴击伤害
  AttackSpeed, // 攻击速度
  CastSpeed,   // 施法速度
  Accuracy,    // 命中率

  // Defensive
  FlatArmor,     // 基础护甲
  PercentArmor,  // 百分比护甲
  FlatHealth,    // 基础生命值
  PercentHealth, // 百分比生命值
  FlatMana,
  ResistAll,
  ResistFire,
  ResistCold,
  ResistLightning,
  ResistPoison,
  ResistShadow,
  Thorns,          // 荆棘
  DamageReduction, // 伤害减免

  // Recovery
  HealthRegen,        // 生命回复 (Flat)
  ManaRegen,          // 法力回复 (Flat)
  PercentHealthRegen, // 生命回复加成 %
  PercentManaRegen,   // 法力回复加成 %

  // Utility
  MoveSpeed,         // 移动速度
  CooldownReduction, // 冷却缩减
  LifeSteal,         // 生命偷取
  LifeOnHit,         // 42
  ManaOnHit,         // 43

  PlusAllSkills = 44,
  Deprecated_PlusFlowingThrust = 45, // 占位符：保持旧值稳定，防 NMDS v1 存档错位
  Deprecated_PlusRendingWave = 46,   // 占位符：保持旧值稳定
  PlusFlowingThrust = Deprecated_PlusFlowingThrust, // 向后兼容别名
  PlusRendingWave = Deprecated_PlusRendingWave,     // 向后兼容别名
  TitanGrip = 47,                    // 保持原有定义不变

  // NEW: Rating Types
  FlatDodgeRating = 48,
  PercentDodgeRating = 49,
  FlatBlockRating = 50,
  PercentBlockRating = 51,

  // NEW: Modern Generic Skill Affixes
  PlusSkillLevelGeneric = 52,        // 泛型技能加级 (安全空闲数值)

  Normal_End = 999,

  // --- Legendary Markers ---
  Legendary_Start = 1000,
  Legendary_Regular_Start = 1001, // 通用传奇 (1001-1099)
  Legendary_Class_Start = 1101,   // 职业传奇 (1101-1299)
  Legendary_End = 1999,

  Count
};

// Callback for looking up dynamic names (e.g. from JSON definitions)
using AffixNameLookupFunc = const char *(*)(AffixType);
inline AffixNameLookupFunc &GetAffixNameLookup() {
  static AffixNameLookupFunc lookup = nullptr;
  return lookup;
}

// Callback for looking up dynamic tooltip templates (legendary affixes only).
using AffixDescriptionLookupFunc = const char *(*)(AffixType);
inline AffixDescriptionLookupFunc &GetAffixDescriptionLookup() {
  static AffixDescriptionLookupFunc lookup = nullptr;
  return lookup;
}

// 词缀 Tooltip 模板占位符：${value} 与 ${tier}；%% 输出字面量 %。
// 输出写入定容缓冲区，避免 UI 热路径上的堆分配。
inline void FormatAffixDescriptionTemplate(const char *tpl, float value,
                                           int tier, char *out,
                                           size_t out_size) {
  if (out == nullptr || out_size == 0) {
    return;
  }
  size_t written = 0;
  auto append = [&](const char *text) {
    while (*text != '\0' && written + 1 < out_size) {
      out[written++] = *text++;
    }
  };
  char number[32];
  for (size_t i = 0; tpl[i] != '\0'; ++i) {
    if (tpl[i] == '$' && tpl[i + 1] == '{') {
      const char *rest = tpl + i + 2;
      if (std::strncmp(rest, "value}", 6) == 0) {
        // %g 同时覆盖整数与浮点词缀值（如 1、2.5、0.05），不引入多余尾零。
        std::snprintf(number, sizeof(number), "%g", static_cast<double>(value));
        append(number);
        i += 7; // 跳过 "${value}"
        continue;
      }
      if (std::strncmp(rest, "tier}", 5) == 0) {
        std::snprintf(number, sizeof(number), "%d", tier);
        append(number);
        i += 6; // 跳过 "${tier}"
        continue;
      }
    }
    if (tpl[i] == '%' && tpl[i + 1] == '%') {
      append("%");
      ++i;
      continue;
    }
    const char single[2] = {tpl[i], '\0'};
    append(single);
  }
  out[written] = '\0';
}

// 辅助判断函数
inline bool IsLegendaryAffix(AffixType type) {
  return type >= AffixType::Legendary_Start && type <= AffixType::Legendary_End;
}

/**
 * @brief 泛型技能等级加成定义
 */
struct SkillLevelBonus {
  uint32_t target_skill_id = 0;      // 0 表示按标签匹配
  Tag target_tag_filter = Tag::None; // 例如 Tag::Melee, Tag::Spell
  int level_delta = 1;
};
static_assert(std::is_standard_layout_v<SkillLevelBonus>);

/**
 * @brief 装备技能修饰器 (Item Skill Modifier - 恐怖黎明式)
 */
struct ItemSkillModifier {
  uint32_t target_skill_id = 0;      // 目标技能 ID
  float flat_cooldown_delta = 0.0f;  // 冷却时间减免
  float mana_cost_delta = 0.0f;      // 蓝耗增减
  int extra_projectiles = 0;         // 投射物增加
  float area_radius_mult = 1.0f;     // 范围倍率
  Tag convert_from = Tag::None;      // 来源属性
  Tag convert_to = Tag::None;        // 目标属性
  float conversion_ratio = 0.0f;     // 转化比例
  uint32_t inject_ailment_id = 0;    // 附加异常状态
  float inject_ailment_chance = 0.0f;

  bool operator==(const ItemSkillModifier &) const = default;
};
static_assert(std::is_standard_layout_v<ItemSkillModifier>);

inline void to_json(nlohmann::json &j, const ItemSkillModifier &m) {
  j = nlohmann::json{
      {"target_skill_id", m.target_skill_id},
      {"flat_cooldown_delta", m.flat_cooldown_delta},
      {"mana_cost_delta", m.mana_cost_delta},
      {"extra_projectiles", m.extra_projectiles},
      {"area_radius_mult", m.area_radius_mult},
      {"convert_from", static_cast<uint64_t>(m.convert_from)},
      {"convert_to", static_cast<uint64_t>(m.convert_to)},
      {"conversion_ratio", m.conversion_ratio},
      {"inject_ailment_id", m.inject_ailment_id},
      {"inject_ailment_chance", m.inject_ailment_chance}};
}

inline void from_json(const nlohmann::json &j, ItemSkillModifier &m) {
  if (j.contains("target_skill_id")) j.at("target_skill_id").get_to(m.target_skill_id);
  if (j.contains("flat_cooldown_delta")) j.at("flat_cooldown_delta").get_to(m.flat_cooldown_delta);
  if (j.contains("mana_cost_delta")) j.at("mana_cost_delta").get_to(m.mana_cost_delta);
  if (j.contains("extra_projectiles")) j.at("extra_projectiles").get_to(m.extra_projectiles);
  if (j.contains("area_radius_mult")) j.at("area_radius_mult").get_to(m.area_radius_mult);
  if (j.contains("convert_from")) m.convert_from = static_cast<Tag>(j.at("convert_from").get<uint64_t>());
  if (j.contains("convert_to")) m.convert_to = static_cast<Tag>(j.at("convert_to").get<uint64_t>());
  if (j.contains("conversion_ratio")) j.at("conversion_ratio").get_to(m.conversion_ratio);
  if (j.contains("inject_ailment_id")) j.at("inject_ailment_id").get_to(m.inject_ailment_id);
  if (j.contains("inject_ailment_chance")) j.at("inject_ailment_chance").get_to(m.inject_ailment_chance);
}

inline bool IsRandomRollableAffix(AffixType type) {
  // 只有 Normal 区间的词缀才允许随机掉落
  return type >= AffixType::Normal_Start && type <= AffixType::Normal_End;
}

// 为枚举提供简单的序列化支持 (转为底层整数)
inline void to_json(nlohmann::json &j, const AffixType &e) {
  j = static_cast<uint16_t>(e);
}
inline void from_json(const nlohmann::json &j, AffixType &e) {
  e = static_cast<AffixType>(j.get<uint16_t>());
}

struct Affix;
inline const char *GetAffixDescriptionRef(const Affix &affix,
                                          bool showTier = true);

struct Affix {
  AffixType type = AffixType::Count;
  float value = 0.0f;            // 词缀值
  int tier = 0;                  // 词缀等级 (1到7，通常T1最低，T7最高/神级)
  bool isPrefix = true;          // true = 前缀, false = 后缀
  Tag required_tags = Tag::None; // 条件标签，只有技能携带这些标签时该词缀才生效
  std::vector<uint32_t>
      modifier_record_ids;   // Optional runtime modifier record ids
  bool isLegendary = false;      // 是否为传奇融合词缀
  // 能力数据所有权：追加在末尾以保持既有聚合初始化顺序兼容。
  std::vector<uint32_t>
      status_skill_ids;      // Optional status skill ids granted by capability
  // 装备授予的主动技能 ID（INVALID_SKILL_ID 表示未授予），供 tooltip/UI 与解锁服务读取。
  uint32_t granted_active_skill_id = INVALID_SKILL_ID;

  [[nodiscard]] bool HasGrantedActiveSkill() const noexcept {
    return granted_active_skill_id != INVALID_SKILL_ID;
  }
};

// Custom JSON serialization for Affix (backward compatible)
inline void to_json(nlohmann::json &j, const Affix &a) {
  j = nlohmann::json{{"type", a.type},
                     {"value", a.value},
                     {"tier", a.tier},
                     {"isPrefix", a.isPrefix},
                     {"isLegendary", a.isLegendary}};
  if (a.required_tags != Tag::None) {
    j["required_tags"] = static_cast<uint64_t>(a.required_tags);
  }
  if (!a.modifier_record_ids.empty()) {
    j["modifier_record_ids"] = a.modifier_record_ids;
  }
  WriteStatusSkillIdsField(j, a.status_skill_ids);
  if (a.granted_active_skill_id != INVALID_SKILL_ID) {
    j["granted_active_skill_id"] = a.granted_active_skill_id;
  }
}

inline void from_json(const nlohmann::json &j, Affix &a) {
  j.at("type").get_to(a.type);
  j.at("value").get_to(a.value);
  j.at("tier").get_to(a.tier);
  j.at("isPrefix").get_to(a.isPrefix);

  if (j.contains("isLegendary")) {
    j.at("isLegendary").get_to(a.isLegendary);
  } else {
    a.isLegendary = false;
  }
  if (j.contains("required_tags")) {
    a.required_tags = static_cast<Tag>(j.at("required_tags").get<uint64_t>());
  } else {
    a.required_tags = Tag::None;
  }
  if (j.contains("modifier_record_ids")) {
    j.at("modifier_record_ids").get_to(a.modifier_record_ids);
  } else {
    a.modifier_record_ids.clear();
  }
  a.status_skill_ids = ParseStatusSkillIdsField(j, "Affix");
  a.granted_active_skill_id = INVALID_SKILL_ID;
  if (j.contains("granted_active_skill_id") &&
      j.at("granted_active_skill_id").is_number_unsigned()) {
    a.granted_active_skill_id = j.at("granted_active_skill_id").get<uint32_t>();
  }
}

// --- NEW DEFINITIONS FOR DATA LOADING ---

struct AffixTier {
  int tier;     // 1 to 7
  int minLevel; // Required item level
  float minValue;
  float maxValue;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(AffixTier, tier, minLevel, minValue,
                                   maxValue)

// 物品槽位标签位掩码 (用于词缀 allowedTags 过滤, 取代字符串比较)
enum class ItemSlotTag : uint8_t {
  Weapon = 1 << 0,  // 0x01
  Armor = 1 << 1,   // 0x02
  Gloves = 1 << 2,  // 0x04
  Boots = 1 << 3,   // 0x08
  Jewelry = 1 << 4, // 0x10
  Misc = 1 << 5,    // 0x20
  Count = 6
};

// 将 allowedTags 字符串列表转换为位掩码 (JSON 数据兼容: 旧格式为字符串数组)
inline uint8_t ParseAllowedTags(const std::vector<std::string> &tags) {
  uint8_t mask = 0;
  for (const auto &t : tags) {
    if (t == "weapon")
      mask |= static_cast<uint8_t>(ItemSlotTag::Weapon);
    else if (t == "armor")
      mask |= static_cast<uint8_t>(ItemSlotTag::Armor);
    else if (t == "gloves")
      mask |= static_cast<uint8_t>(ItemSlotTag::Gloves);
    else if (t == "boots")
      mask |= static_cast<uint8_t>(ItemSlotTag::Boots);
    else if (t == "jewelry")
      mask |= static_cast<uint8_t>(ItemSlotTag::Jewelry);
    else if (t == "misc")
      mask |= static_cast<uint8_t>(ItemSlotTag::Misc);
  }
  return mask;
}

// 将位掩码转换为字符串列表 (JSON 写出兼容: 保持旧字符串数组格式)
inline std::vector<std::string> AllowedTagsToStrings(uint8_t mask) {
  std::vector<std::string> tags;
  if (mask & static_cast<uint8_t>(ItemSlotTag::Weapon))
    tags.push_back("weapon");
  if (mask & static_cast<uint8_t>(ItemSlotTag::Armor))
    tags.push_back("armor");
  if (mask & static_cast<uint8_t>(ItemSlotTag::Gloves))
    tags.push_back("gloves");
  if (mask & static_cast<uint8_t>(ItemSlotTag::Boots))
    tags.push_back("boots");
  if (mask & static_cast<uint8_t>(ItemSlotTag::Jewelry))
    tags.push_back("jewelry");
  if (mask & static_cast<uint8_t>(ItemSlotTag::Misc))
    tags.push_back("misc");
  return tags;
}

struct AffixDefinition {
  std::string id;
  AffixType type;
  std::string nameTemplate; // e.g. "of the Bear" or "Strong"
  std::string descriptionTemplate; // 可选：Tooltip 模板，占位符 ${value}/${tier}
  bool isPrefix;
  std::vector<AffixTier> tiers;
  uint8_t
      allowedTags; // Slot filtering bitmask: Weapon|Armor|Gloves|Boots|Jewelry|Misc
  std::vector<std::string>
      requiredSkillTags; // Skill tag conditions (parsed to Tag bitmask)
  std::vector<uint32_t>
      modifierRecordIds; // Optional runtime modifier record ids
  std::vector<uint32_t>
      status_skill_ids; // Optional status skill ids granted by capability
  // 装备授予的主动技能 ID（INVALID_SKILL_ID 表示未授予）。
  uint32_t granted_active_skill_id = INVALID_SKILL_ID;

  // Helper to get parsed required tags
  Tag GetRequiredTags() const { return ParseTagList(requiredSkillTags); }
};

// Custom JSON for AffixDefinition (backward compatible)
inline void to_json(nlohmann::json &j, const AffixDefinition &d) {
  j = nlohmann::json{{"id", d.id},
                     {"type", d.type},
                     {"nameTemplate", d.nameTemplate},
                     {"isPrefix", d.isPrefix},
                     {"tiers", d.tiers},
                     {"allowedTags", AllowedTagsToStrings(d.allowedTags)}};
  if (!d.requiredSkillTags.empty()) {
    j["requiredSkillTags"] = d.requiredSkillTags;
  }
  if (!d.descriptionTemplate.empty()) {
    j["descriptionTemplate"] = d.descriptionTemplate;
  }
  if (!d.modifierRecordIds.empty()) {
    j["modifierRecordIds"] = d.modifierRecordIds;
  }
  WriteStatusSkillIdsField(j, d.status_skill_ids);
  if (d.granted_active_skill_id != INVALID_SKILL_ID) {
    j["granted_active_skill_id"] = d.granted_active_skill_id;
  }
}

inline void from_json(const nlohmann::json &j, AffixDefinition &d) {
  j.at("id").get_to(d.id);
  j.at("type").get_to(d.type);
  j.at("nameTemplate").get_to(d.nameTemplate);
  j.at("isPrefix").get_to(d.isPrefix);
  j.at("tiers").get_to(d.tiers);
  if (j.contains("allowedTags")) {
    const auto &v = j.at("allowedTags");
    if (v.is_array()) {
      // 旧格式: 字符串数组
      d.allowedTags = ParseAllowedTags(v.get<std::vector<std::string>>());
    } else if (v.is_number_integer()) {
      // 新格式: 位掩码整数
      d.allowedTags = v.get<uint8_t>();
    }
  }
  if (j.contains("requiredSkillTags")) {
    j.at("requiredSkillTags").get_to(d.requiredSkillTags);
  }
  if (j.contains("descriptionTemplate") &&
      j.at("descriptionTemplate").is_string()) {
    j.at("descriptionTemplate").get_to(d.descriptionTemplate);
  }
  if (j.contains("modifierRecordIds")) {
    j.at("modifierRecordIds").get_to(d.modifierRecordIds);
  }
  d.status_skill_ids = ParseStatusSkillIdsField(j, "AffixDefinition");
  d.granted_active_skill_id = INVALID_SKILL_ID;
  if (j.contains("granted_active_skill_id") &&
      j.at("granted_active_skill_id").is_number_unsigned()) {
    d.granted_active_skill_id = j.at("granted_active_skill_id").get<uint32_t>();
  }
}

// Helper to determine if an affix is a primary stat
inline bool IsPrimaryStat(AffixType type) {
  return type == AffixType::Strength || type == AffixType::Dexterity ||
         type == AffixType::Intelligence || type == AffixType::Vitality ||
         type == AffixType::AllAttributes;
}

// Get color for affix tier
inline Color GetAffixTierColor(int tier) {
  switch (tier) {
  case 1:
    return GRAY;
  case 2:
    return WHITE;
  case 3:
    return GREEN;
  case 4:
    return BLUE;
  case 5:
    return YELLOW;
  case 6:
    return PURPLE;
  case 7:
    return RED;
  default:
    return WHITE;
  }
}

// Returns a human readable string for the affix, e.g. "[T1] +10 Strength"
inline std::string GetAffixDescription(const Affix &affix,
                                       bool showTier = true) {
  if (IsLegendaryAffix(affix.type)) {
    return GetAffixDescriptionRef(affix, showTier);
  }

  std::string text = "";
  if (showTier) {
    text += "[T" + std::to_string(affix.tier) + "] ";
  }
  text += "+";
  text += std::to_string((int)affix.value); // Simplify for now

  switch (affix.type) {
  case AffixType::Strength:
    text += " 力量";
    break;
  case AffixType::Dexterity:
    text += " 敏捷";
    break;
  case AffixType::Intelligence:
    text += " 智力";
    break;
  case AffixType::Vitality:
    text += " 体质";
    break;
  case AffixType::AllAttributes:
    text += " 所有属性";
    break;

  case AffixType::FlatPhysicalDamage:
    text += " 物理伤害";
    break;
  case AffixType::FlatFireDamage:
    text += " 火焰伤害";
    break;
  case AffixType::FlatColdDamage:
    text += " 冰霜伤害";
    break;
  case AffixType::FlatLightningDamage:
    text += " 闪电伤害";
    break;
  case AffixType::FlatPoisonDamage:
    text += " 毒素伤害";
    break;
  case AffixType::FlatShadowDamage:
    text += " 暗影伤害";
    break;

  case AffixType::PercentPhysicalDamage:
    text += "% 物理伤害";
    break;
  case AffixType::PercentFireDamage:
    text += "% 火焰伤害";
    break;
  case AffixType::PercentColdDamage:
    text += "% 冰霜伤害";
    break;
  case AffixType::PercentLightningDamage:
    text += "% 闪电伤害";
    break;
  case AffixType::PercentPoisonDamage:
    text += "% 毒素伤害";
    break;
  case AffixType::PercentShadowDamage:
    text += "% 暗影伤害";
    break;

  case AffixType::CritChance:
    text += "% 暴击率";
    break;
  case AffixType::CritDamage:
    text += "% 暴击伤害";
    break;
  case AffixType::AttackSpeed:
    text += "% 攻击速度";
    break;
  case AffixType::CastSpeed:
    text += "% 施法速度";
    break;
  case AffixType::Accuracy:
    text += "% 命中率";
    break;

  case AffixType::FlatArmor:
    text += " 护甲";
    break;
  case AffixType::PercentArmor:
    text += "% 护甲";
    break;
  case AffixType::FlatHealth:
    text += " 生命";
    break;
  case AffixType::PercentHealth:
    text += "% 生命";
    break;
  case AffixType::FlatMana:
    text += " 法力";
    break;

  case AffixType::ResistAll:
    text += "% 全抗性";
    break;
  case AffixType::ResistFire:
    text += "% 火焰抗性";
    break;
  case AffixType::ResistCold:
    text += "% 冰霜抗性";
    break;
  case AffixType::ResistLightning:
    text += "% 闪电抗性";
    break;
  case AffixType::ResistPoison:
    text += "% 毒素抗性";
    break;
  case AffixType::ResistShadow:
    text += "% 暗影抗性";
    break;

  case AffixType::Thorns:
    text += " 荆棘伤害";
    break;
  case AffixType::DamageReduction:
    text += "% 伤害减免";
    break;

  case AffixType::HealthRegen:
    text += " 生命回复";
    break;
  case AffixType::ManaRegen:
    text += " 法力回复";
    break;
  case AffixType::PercentHealthRegen:
    text += "% 生命回复";
    break;
  case AffixType::PercentManaRegen:
    text += "% 法力回复";
    break;

  case AffixType::MoveSpeed:
    text += "% 移动速度";
    break;
  case AffixType::CooldownReduction:
    text += "% 冷却缩减";
    break;

  case AffixType::LifeSteal:
    text += "% 生命偷取";
    break;
  case AffixType::LifeOnHit:
    text += " 击中回复";
    break;
  case AffixType::ManaOnHit:
    text += " 击中回蓝";
    break;

  case AffixType::PlusAllSkills:
    text += " 所有技能等级";
    break;
  case AffixType::PlusFlowingThrust:
    text += " 流云刺等级";
    break;
  case AffixType::PlusRendingWave:
    text += " 裂空斩等级";
    break;
  case AffixType::TitanGrip:
    return "泰坦之握 (可单手持双手武器)";
  case AffixType::PlusSkillLevelGeneric:
    text += " 技能等级";
    break;

  default:
    text += " 属性";
    break;
  }
  return text;
}

// Zero-allocation version using Raylib's TextFormat (Internal pool of buffers)
inline const char *GetAffixDescriptionRef(const Affix &affix, bool showTier) {
  float val = affix.value;
  int tier = affix.tier;

  const char *prefix = showTier ? TextFormat("[T%d] ", tier) : "";

  switch (affix.type) {
  case AffixType::Strength:
    return TextFormat("%s+%.0f 力量", prefix, val);
  case AffixType::Dexterity:
    return TextFormat("%s+%.0f 敏捷", prefix, val);
  case AffixType::Intelligence:
    return TextFormat("%s+%.0f 智力", prefix, val);
  case AffixType::Vitality:
    return TextFormat("%s+%.0f 体质", prefix, val);
  case AffixType::AllAttributes:
    return TextFormat("%s+%.0f 所有属性", prefix, val);

  case AffixType::FlatHealth:
    return TextFormat("%s+%.0f 生命", prefix, val);
  case AffixType::PercentHealth:
    return TextFormat("%s+%.0f%% 生命", prefix, val);
  case AffixType::FlatMana:
    return TextFormat("%s+%.0f 法力", prefix, val);

  case AffixType::FlatPhysicalDamage:
    return TextFormat("%s+%.0f 物理伤害", prefix, val);
  case AffixType::FlatFireDamage:
    return TextFormat("%s+%.0f 火焰伤害", prefix, val);
  case AffixType::FlatColdDamage:
    return TextFormat("%s+%.0f 冰霜伤害", prefix, val);
  case AffixType::FlatLightningDamage:
    return TextFormat("%s+%.0f 闪电伤害", prefix, val);
  case AffixType::FlatPoisonDamage:
    return TextFormat("%s+%.0f 毒素伤害", prefix, val);
  case AffixType::FlatShadowDamage:
    return TextFormat("%s+%.0f 暗影伤害", prefix, val);

  case AffixType::PercentPhysicalDamage:
    return TextFormat("%s+%.0f%% 物理伤害", prefix, val);
  case AffixType::PercentFireDamage:
    return TextFormat("%s+%.0f%% 火焰伤害", prefix, val);
  case AffixType::PercentColdDamage:
    return TextFormat("%s+%.0f%% 冰霜伤害", prefix, val);
  case AffixType::PercentLightningDamage:
    return TextFormat("%s+%.0f%% 闪电伤害", prefix, val);
  case AffixType::PercentPoisonDamage:
    return TextFormat("%s+%.0f%% 毒素伤害", prefix, val);
  case AffixType::PercentShadowDamage:
    return TextFormat("%s+%.0f%% 暗影伤害", prefix, val);

  case AffixType::CritChance:
    return TextFormat("%s+%.1f%% 暴击率", prefix, val);
  case AffixType::CritDamage:
    return TextFormat("%s+%.1f%% 暴击伤害", prefix, val);
  case AffixType::AttackSpeed:
    return TextFormat("%s+%.0f%% 攻击速度", prefix, val);
  case AffixType::CastSpeed:
    return TextFormat("%s+%.0f%% 施法速度", prefix, val);
  case AffixType::Accuracy:
    return TextFormat("%s+%.0f%% 命中率", prefix, val);

  case AffixType::FlatArmor:
    return TextFormat("%s+%.0f 护甲", prefix, val);
  case AffixType::PercentArmor:
    return TextFormat("%s+%.0f%% 护甲", prefix, val);
  case AffixType::ResistAll:
    return TextFormat("%s+%.0f%% 全抗性", prefix, val);
  case AffixType::ResistFire:
    return TextFormat("%s+%.0f%% 火焰抗性", prefix, val);
  case AffixType::ResistCold:
    return TextFormat("%s+%.0f%% 冰霜抗性", prefix, val);
  case AffixType::ResistLightning:
    return TextFormat("%s+%.0f%% 闪电抗性", prefix, val);
  case AffixType::ResistPoison:
    return TextFormat("%s+%.0f%% 毒素抗性", prefix, val);
  case AffixType::ResistShadow:
    return TextFormat("%s+%.0f%% 暗影抗性", prefix, val);

  case AffixType::Thorns:
    return TextFormat("%s+%.0f 荆棘伤害", prefix, val);
  case AffixType::DamageReduction:
    return TextFormat("%s+%.0f%% 伤害减免", prefix, val);

  case AffixType::HealthRegen:
    return TextFormat("%s+%.1f 生命回复", prefix, val);
  case AffixType::ManaRegen:
    return TextFormat("%s+%.1f 法力回复", prefix, val);
  case AffixType::PercentHealthRegen:
    return TextFormat("%s+%.0f%% 生命回复", prefix, val);
  case AffixType::PercentManaRegen:
    return TextFormat("%s+%.0f%% 法力回复", prefix, val);

  case AffixType::MoveSpeed:
    return TextFormat("%s+%.0f%% 移动速度", prefix, val);
  case AffixType::CooldownReduction:
    return TextFormat("%s+%.0f%% 冷却缩减", prefix, val);

  case AffixType::LifeSteal:
    return TextFormat("%s+%.1f%% 生命偷取", prefix, val);
  case AffixType::LifeOnHit:
    return TextFormat("%s+%.1f 击中回复", prefix, val);
  case AffixType::ManaOnHit:
    return TextFormat("%s+%.1f 击中回蓝", prefix, val);

  case AffixType::PlusAllSkills:
    return TextFormat("%s+%.0f 所有技能等级", prefix, val);
  case AffixType::PlusFlowingThrust:
    return TextFormat("%s+%.0f 流云刺等级", prefix, val);
  case AffixType::PlusRendingWave:
    return TextFormat("%s+%.0f 裂空斩等级", prefix, val);
  case AffixType::TitanGrip:
    return "泰坦之握 (可单手持双手武器)";

  case AffixType::FlatDodgeRating:
    return TextFormat("%s+%.0f 闪避评级", prefix, val);
  case AffixType::PercentDodgeRating:
    return TextFormat("%s+%.0f%% 闪避评级", prefix, val);
  case AffixType::FlatBlockRating:
    return TextFormat("%s+%.0f 格挡评级", prefix, val);
  case AffixType::PercentBlockRating:
    return TextFormat("%s+%.0f%% 格挡评级", prefix, val);
  case AffixType::PlusSkillLevelGeneric:
    return TextFormat("%s+%.0f 技能等级", prefix, val);

  default: {
    if (IsLegendaryAffix(affix.type)) {
      // 传奇词缀优先使用 descriptionTemplate 生成机制化描述。
      auto desc_lookup = GetAffixDescriptionLookup();
      if (desc_lookup) {
        const char *desc_tpl = desc_lookup(affix.type);
        if (desc_tpl != nullptr && desc_tpl[0] != '\0') {
          static thread_local char desc_buffer[256];
          FormatAffixDescriptionTemplate(desc_tpl, val, tier, desc_buffer,
                                         sizeof(desc_buffer));
          return TextFormat("%s%s", prefix, desc_buffer);
        }
      }
      auto lookup = GetAffixNameLookup();
      if (lookup) {
        const char *name = lookup(affix.type);
        if (name)
          return TextFormat("%s%s", prefix, name);
      }
      return TextFormat("%s传奇词缀", prefix);
    }
    return TextFormat("%s+%.1f 属性", prefix, val);
  }
  }
}

struct RuneComponent {
  std::vector<Affix> weaponEffects;
  std::vector<Affix> armorEffects;
  std::vector<Affix> jewelryEffects;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(RuneComponent, weaponEffects, armorEffects,
                                   jewelryEffects)

} // namespace NoMoreDay
