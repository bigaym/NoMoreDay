#pragma once
#include "game/foundation/components/StatModifiers.hpp"
#include "core/utils/HashUtils.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <entt/entt.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace NoMoreDay {

enum class ItemType {
  Weapon,
  Armor,
  Shield,
  Jewelry,
  Consumable,
  Material,
  Quest,
  Bag
};

// 为枚举提供简单的序列化支持 (转为底层整数)

enum class WeaponSubtype : uint8_t {
  None = 0,
  Sword,
  Axe,
  Mace,
  Staff,
  Dagger,
  Bow,
  Wand,
  Greatsword // 追加在末尾以保持既有序列化值稳定（旧存档兼容）
};

// 催化剂种类 (用于锻造消耗品身份判断，取代名称字符串比较)
enum class CatalystKind : uint8_t { None = 0, LegendaryCore };

// 装备槽位枚举
enum class EquipmentSlot {
  None = 0,
  MainHand,
  OffHand,
  Head,
  Shoulder,
  Chest,
  Hands,
  Legs,
  Feet,
  Neck,
  Ring1,
  Ring2,
  Ring, // 通用戒指槽位 (用于物品属性，不用于装备栏索引)
  Count // 用于数组大小计数
};

// 为枚举提供简单的序列化支持 (转为底层整数)

// 物品稀有度枚举
enum class Rarity {
  Common,
  Magic,
  Rare,
  Uncommon,
  Set,
  Epic,
  Legendary,
  Mythic,
  Ancient
};

// 为枚举提供简单的序列化支持 (转为底层整数)

// --- 稀有度字符串解析/格式化的单一来源 (大小写不敏感) ---
// 取代 LootFilter 与 MaterialRegistry 各自维护的 Rarity 字符串表。
// 解析接受任意大小写 ("Common"/"COMMON"/"common")；格式化为首字母大写
// 形式 ("Common")，与既有 materials.json 数据格式一致。
inline Rarity RarityFromString(std::string_view str) {
  static const std::unordered_map<std::string, Rarity> kStringToRarity = {
      {"COMMON", Rarity::Common},     {"MAGIC", Rarity::Magic},
      {"RARE", Rarity::Rare},         {"UNCOMMON", Rarity::Uncommon},
      {"SET", Rarity::Set},           {"EPIC", Rarity::Epic},
      {"LEGENDARY", Rarity::Legendary},
      {"MYTHIC", Rarity::Mythic},     {"ANCIENT", Rarity::Ancient}};

  std::string s(str);
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  auto it = kStringToRarity.find(s);
  if (it != kStringToRarity.end())
    return it->second;
  return Rarity::Common;
}

inline std::string RarityToString(Rarity rarity) {
  switch (rarity) {
  case Rarity::Common:
    return "Common";
  case Rarity::Magic:
    return "Magic";
  case Rarity::Rare:
    return "Rare";
  case Rarity::Uncommon:
    return "Uncommon";
  case Rarity::Set:
    return "Set";
  case Rarity::Epic:
    return "Epic";
  case Rarity::Legendary:
    return "Legendary";
  case Rarity::Mythic:
    return "Mythic";
  case Rarity::Ancient:
    return "Ancient";
  }
  return "Common";
}

// 套装奖励定义
struct SetBonus {
  int requiredCount = 0;                 // 激活此奖励所需的套装件数
  std::vector<NoMoreDay::Affix> bonuses; // 奖励的词缀列表
  std::vector<uint32_t> status_skill_ids; // 可选：套装激活时授予的状态技能 ID 列表
};

// 标记实体为物品的组件
struct ItemComponent {
  uint32_t id = 0;                          // 物品的数据库/配置ID
  uint64_t persistentInstanceId = 0;        // 完整持久化实例身份（避免 32 位截断碰撞）
  uint32_t baseId = 0;                      // 基底定义ID (BaseItemDef, 用于按ID查基础属性)
  std::string name;                         // 物品名称
  ItemType type = ItemType::Material;       // 物品类型
  EquipmentSlot slot = EquipmentSlot::None; // 装备槽位 (如果可装备)
  Rarity rarity = Rarity::Common;           // 物品稀有度

  int quantity = 1;   // 当前堆叠数量
  int maxStack = 1;   // 最大堆叠数量
  float value = 0.0f; // 物品金币价值

  // 基础属性
  float attack = 0.0f;                               // 基础武器伤害 (仅武器)
  float defense = 0.0f;                              // 基础护甲防御 (仅护甲)
  int bagCapacity = 0;                               // 背包扩容量 (仅背包)
  bool isTwoHanded = false;                          // 是否为双手武器
  WeaponSubtype weaponSubtype = WeaponSubtype::None; // 武器子类型 (仅武器)
  CatalystKind catalystKind = CatalystKind::None; // 催化剂种类 (仅消耗品, 默认非催化剂)

  // --- 套装属性 ---
  std::string setName;      // 套装名称 (例如 "Immortal King")
  uint32_t setNameHash = 0; // 套装名称哈希 (提高战斗属性计算性能)
  std::vector<SetBonus>
      setBonuses; // 套装奖励定义 (通常每件同名套装物品都携带一份相同的定义)

  // --- 打造与属性 ---
  int forgingPotential = 0;   // 打造潜力 (打造时消耗)
  int legendaryPotential = 0; // 传奇潜力 (用于独特物品)

  // 固有词缀 (物品基础类型自带的属性，例如板甲自带护甲，法杖自带法术伤害)
  std::vector<NoMoreDay::Affix> implicits;

  // 显性词缀 (随机生成或打造的属性)
  std::vector<NoMoreDay::Affix> affixes;

  // 传奇/特殊效果 (如属性转化)
  std::vector<NoMoreDay::StatConversion> conversions;
  std::vector<NoMoreDay::DamageModifier> damage_modifiers;
  std::vector<NoMoreDay::ItemSkillModifier> skill_modifiers;

  // 插槽
  int socketCount = 0;
  std::vector<entt::entity> sockets;

  // 资源ID (用于图标)
  entt::id_type textureId = 0;

  // 符文之语 ID (若激活)
  uint32_t activeRunewordId = 0;

  // 学习卷轴授予的拓展主动技能 id（仅卷轴物品使用，其余物品为 INVALID_SKILL_ID）
  uint32_t granted_active_skill_id = INVALID_SKILL_ID;

  std::string description;
  int itemLevel = 1; // 物品等级

  bool isLocked = false; // 防止意外分解/出售
};

// 避免在 JSON 中存储哈希值，反序列化时自动计算

/**
 * @brief 判定物品是否为传奇核心催化剂。
 * 新生成数据以 catalystKind 标记；旧存档仅含名称时按名称回退兼容。
 */
inline bool IsLegendaryCoreCatalyst(const ItemComponent& item) {
  if (item.catalystKind == CatalystKind::LegendaryCore) {
    return true;
  }
  return item.catalystKind == CatalystKind::None &&
         (item.name == "Legendary Core" || item.name == "传奇核心");
}

/**
 * @brief 附加到敌人实体上，定义其掉落物的组件。
 */
struct DropTableComponent {
  uint32_t poolId = 0;     // 特定掉落池的ID (0表示全局掉落池)
  float dropChance = 1.0f; // 掉落任何物品的总几率 (0.0到1.0)
  int minRolls = 1;        // 在掉落池中进行抽取的最小次数
  int maxRolls = 1;        // 在掉落池中进行抽取的最大次数

  DropTableComponent() = default;
  DropTableComponent(uint32_t id, float chance = 1.0f, int minR = 1,
                     int maxR = 1)
      : poolId(id), dropChance(chance), minRolls(minR), maxRolls(maxR) {}
};

} // namespace NoMoreDay
