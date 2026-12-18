#pragma once
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/Stats.hpp"
#include <entt/entt.hpp>
#include <map>
#include <string>
#include <vector>

namespace NoMoreDay {

class ItemFactory {
public:
  // 初始化随机种子，加载配置（如果有）
  static void initialize();

  static void loadAffixDefinitions(const std::string &path);
  static void loadLootPools(const std::string &path);

  // 根据等级创建一个完全随机的物品
  static entt::entity createRandomLoot(entt::registry &registry, int level,
                                       float magicFind = 0.0f);

  // 创建一个具有随机属性的特定物品类型
  static entt::entity createWeapon(entt::registry &registry, int level,
                                   Rarity rarity);
  static entt::entity createArmor(entt::registry &registry, int level,
                                  Rarity rarity, EquipmentSlot slot);

  // 创建背包容器
  static entt::entity createBag(entt::registry &registry, int level,
                                Rarity rarity);

  // 创建药水 (0: 生命药水, 1: 法力药水)
  static entt::entity createPotion(entt::registry &registry, int type,
                                   int quantity = 1);

  // 创建材料
  static entt::entity createMaterial(entt::registry &registry,
                                     uint32_t materialId, int quantity = 1);

  static Affix generateRandomAffix(int level, bool isPrefix,
                                   EquipmentSlot slot);

  // 用于打造的确定性生成
  static Affix createAffix(AffixType type, int tier);

  // 获取词缀在其等级下的数值范围 (minValue, maxValue)
  static std::pair<float, float> getAffixRange(AffixType type, int tier);

  // 获取物品基础属性的范围 (attack 或 defense)
  static std::pair<float, float> getBaseStatRange(const ItemComponent &item);

  // --- 掉落池管理 ---
  static void addLootPool(uint32_t id, const LootPool &pool);
  static const LootPool *getLootPool(uint32_t id);

  // 为稀有/传奇装备掷出技能修饰器 (ItemSkillModifier)
  static void rollSkillModifiers(ItemComponent &item, int level);

  // 传奇专用词缀抽取：从 legendary_affixes.json 按槽位/等级/职业过滤后，
  // 追加一条 isLegendary 词缀并把 status_skill_ids 与 modifierRecordIds 一并拷贝到物品上。
  // classMask 为职业位掩码（1 << ProfessionID），仅用于 requiredSkillTags 为职业限定词缀的过滤。
  // 返回是否成功追加（已存在同类型传奇词缀、无候选或词缀已满时返回 false）。
  static bool rollLegendaryAffix(ItemComponent &item, uint64_t classMask);

  // 传奇词缀类型判定（1001..1030 / 1101..1120），普通随机踏池必须排除。
  static bool IsLegendaryAffixType(AffixType type);

  // 仅测试使用：清空已加载词缀定义，避免多次 initialize() 追加导致随机池膨胀。
  static void ClearAffixDefinitionsForTests();
  // 仅测试使用：固定随机种子，保证随机词缀滚动物路径可复现。
  static void SetRandomSeedForTests(uint32_t seed);

private:
  static Rarity rollRarity(float magicFind);
  static void rollAffixes(ItemComponent &item, int level);

  static std::map<uint32_t, LootPool> s_lootPools;
  static std::vector<AffixDefinition> s_affixDefinitions;
};

} // namespace NoMoreDay
