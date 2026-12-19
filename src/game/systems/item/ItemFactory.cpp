#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"
#include "core/logging/Logger.hpp"
#include "core/utils/HashUtils.hpp"
#include "engine/resource/AssetLoadingSystem.hpp"
#include "engine/resource/AssetRegistry.hpp"
#include "engine/resource/EquipmentAssetRegistry.hpp"
#include "engine/resource/RuneAssetRegistry.hpp"
#include "engine/resource/UIAssetRegistry.hpp"
#include "game/systems/item/ItemConstants.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/systems/item/LootFilter.hpp"
#include "game/systems/item/MaterialRegistry.hpp"
#include "game/systems/item/RunewordSystem.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/foundation/data/StatusSkillIdsJson.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/data/TalentData.hpp"
#include "game/foundation/serialization/ItemSerialization.hpp"
#include "game/foundation/serialization/StatsSerialization.hpp"
#include "game/foundation/serialization/WorldSerialization.hpp"
#include <tracy/Tracy.hpp>
#include <algorithm>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <random>
#include <vector>

namespace NoMoreDay {

// Thread-local RNG for item generation
static thread_local std::mt19937 t_rng(std::random_device{}());

// Helper to pick a random texture ID from a compile-time array
template <typename T, size_t N>
static entt::id_type pickRandomAsset(const std::array<T, N> &assets) {
  if (N == 0)
    return 0;
  std::uniform_int_distribution<size_t> dist(0, N - 1);
  return assets[dist(t_rng)]->id;
}

static entt::id_type
getRandomTextureForType(ItemType type, EquipmentSlot slot,
                        WeaponSubtype subtype = WeaponSubtype::None) {
  using namespace assets::equipment;

  if (type == ItemType::Armor) {
    switch (slot) {
    case EquipmentSlot::Head:
      return pickRandomAsset(helmet::All);
    case EquipmentSlot::Chest:
      return pickRandomAsset(chest::All);
    case EquipmentSlot::Shoulder:
      return pickRandomAsset(pauldrons::All);
    case EquipmentSlot::Hands:
      return pickRandomAsset(gauntlets::All);
    case EquipmentSlot::Legs:
      return pickRandomAsset(leggings::All);
    case EquipmentSlot::Feet:
      return pickRandomAsset(boots::All);
    case EquipmentSlot::OffHand:
      return pickRandomAsset(shield::All);
    default:
      break;
    }
  } else if (type == ItemType::Weapon) {
    switch (subtype) {
    case WeaponSubtype::Sword:
      return pickRandomAsset(sword::All);
    case WeaponSubtype::Axe:
      return pickRandomAsset(axe::All);
    case WeaponSubtype::Dagger:
      return pickRandomAsset(dagger::All);
    case WeaponSubtype::Mace:
      return pickRandomAsset(hammer::All);
    case WeaponSubtype::Staff:
      return pickRandomAsset(staff::All);
    case WeaponSubtype::Wand:
      return pickRandomAsset(wand::All);
    case WeaponSubtype::Greatsword:
      return pickRandomAsset(greatsword::All);
    case WeaponSubtype::None:
    default:
      return pickRandomAsset(sword::All);
    }
  } else if (type == ItemType::Shield) {
    return pickRandomAsset(shield::All);
  } else if (type == ItemType::Jewelry) {
    if (slot == EquipmentSlot::Neck)
      return pickRandomAsset(amulet::All);
    if (slot == EquipmentSlot::Ring || slot == EquipmentSlot::Ring1 ||
        slot == EquipmentSlot::Ring2)
      return pickRandomAsset(ring::All);
  }

  return 0;
}

// 槽位 -> 词缀标签位掩码 (单一来源, 取代两处重复的字符串 switch)
static uint8_t slotTagsFor(EquipmentSlot slot) {
  switch (slot) {
  case EquipmentSlot::MainHand:
    return static_cast<uint8_t>(ItemSlotTag::Weapon);
  case EquipmentSlot::OffHand:
    return static_cast<uint8_t>(ItemSlotTag::Weapon) |
           static_cast<uint8_t>(ItemSlotTag::Armor);
  case EquipmentSlot::Head:
  case EquipmentSlot::Shoulder:
  case EquipmentSlot::Chest:
  case EquipmentSlot::Legs:
    return static_cast<uint8_t>(ItemSlotTag::Armor);
  case EquipmentSlot::Hands:
    return static_cast<uint8_t>(ItemSlotTag::Armor) |
           static_cast<uint8_t>(ItemSlotTag::Gloves);
  case EquipmentSlot::Feet:
    return static_cast<uint8_t>(ItemSlotTag::Armor) |
           static_cast<uint8_t>(ItemSlotTag::Boots);
  case EquipmentSlot::Neck:
  case EquipmentSlot::Ring1:
  case EquipmentSlot::Ring2:
  // 掉落生成的戒指使用通用槽位 Ring, 必须与 Ring1/Ring2 一样视为珠宝,
  // 否则饰品位无法匹配任何 legendary_affixes 条目 (B-01 戒指无传奇词缀)。
  case EquipmentSlot::Ring:
    return static_cast<uint8_t>(ItemSlotTag::Jewelry);
  default:
    return static_cast<uint8_t>(ItemSlotTag::Misc);
  }
}

static bool TryAttachWorldSprite(entt::registry &registry, entt::entity entity,
                                 entt::id_type textureId) {
  if (textureId == 0) {
    return false;
  }

  Texture2D tex = AssetLoadingSystem::GetTexture(textureId);
  if (tex.id <= 0) {
    return false;
  }

  float dropScale = 32.0f / (float)std::max(tex.width, tex.height);
  registry.emplace<SpriteComponent>(entity, tex, dropScale);
  return true;
}

std::map<uint32_t, LootPool> ItemFactory::s_lootPools;
std::vector<AffixDefinition> ItemFactory::s_affixDefinitions;

static uint64_t BuildRequiredSkillTagsAllMask(const AffixDefinition &definition) {
  return static_cast<uint64_t>(definition.GetRequiredTags());
}

void ItemFactory::initialize() {
  // 初始化物品模板注册表
  ItemTemplateRegistry::Instance().initializeDefaults();

  // 加载词缀定义
  loadAffixDefinitions("assets/data/affixes.json");
  loadAffixDefinitions("assets/data/legendary_affixes.json");

  // 加载掉落池定义
  loadLootPools("assets/data/loot_tables.json");

  // 加载掉落过滤器
  LootFilter::load("assets/data/loot_filters/default.json");

  // Initialize Runeword System
  RunewordSystem::initialize();

  // Setup UI Lookup for Affix Names
  GetAffixNameLookup() = [](AffixType type) -> const char * {
    for (const auto &def : s_affixDefinitions) {
      if (def.type == type)
        return def.nameTemplate.c_str();
    }
    return nullptr;
  };

  // Setup UI Lookup for Legendary Affix Description Templates
  GetAffixDescriptionLookup() = [](AffixType type) -> const char * {
    if (!IsLegendaryAffix(type)) {
      return nullptr;
    }
    for (const auto &def : s_affixDefinitions) {
      if (def.type == type)
        return def.descriptionTemplate.c_str();
    }
    return nullptr;
  };
}

void ItemFactory::ClearAffixDefinitionsForTests() {
  s_affixDefinitions.clear();
}

void ItemFactory::loadAffixDefinitions(const std::string &path) {
  std::ifstream file(path);
  if (!file.is_open()) {
    LOG_ERROR("ItemFactory: 无法打开词缀定义文件: {}", path);
    return;
  }

  try {
    nlohmann::json j;
    file >> j;
    auto newDefs = j.get<std::vector<AffixDefinition>>();
    s_affixDefinitions.insert(s_affixDefinitions.end(), newDefs.begin(),
                              newDefs.end());
    LOG_INFO("ItemFactory: 从 {} 成功加载了 {} 个词缀定义 (总计: {})。", path,
             newDefs.size(), s_affixDefinitions.size());
  } catch (const std::exception &e) {
    LOG_ERROR("ItemFactory: 解析词缀定义文件 {} 时出错: {}", path, e.what());
  }
}

void ItemFactory::loadLootPools(const std::string &path) {
  std::ifstream file(path);
  if (!file.is_open()) {
    LOG_ERROR("ItemFactory: 无法打开掉落池定义文件: {}", path);
    return;
  }

  try {
    nlohmann::json j;
    file >> j;
    std::vector<LootPool> pools = j.get<std::vector<LootPool>>();
    for (auto &pool : pools) {
      pool.calculateTotalWeight();
      s_lootPools[pool.id] = pool;
    }
    LOG_INFO("ItemFactory: 成功加载了 {} 个掉落池定义。", pools.size());
  } catch (const std::exception &e) {
    LOG_ERROR("ItemFactory: 解析掉落池定义文件时出错: {}", e.what());
  }
}

// ... existing code ...

void ItemFactory::addLootPool(uint32_t id, const LootPool &pool) {
  s_lootPools[id] = pool;
  float total = 0.0f;
  for (const auto &entry : pool.entries)
    total += entry.weight;
  s_lootPools[id].totalWeight = total;
}

const LootPool *ItemFactory::getLootPool(uint32_t id) {
  auto it = s_lootPools.find(id);
  if (it != s_lootPools.end())
    return &it->second;
  return nullptr;
}

// -----------------------------------------------------------------------------
// 基础物品选择辅助函数 (通过 ItemTemplateRegistry 统一管理)
// -----------------------------------------------------------------------------
static const ItemTemplate *
selectBaseTemplate(const std::vector<const ItemTemplate *> &list, int level) {
  if (list.empty())
    return nullptr;
  int bestIndex = 0;
  for (size_t i = 0; i < list.size(); ++i) {
    if (level >= list[i]->minLevel)
      bestIndex = static_cast<int>(i);
    else
      break;
  }
  if (bestIndex > 0 && std::uniform_int_distribution<>(0, 100)(t_rng) < 20)
    bestIndex--;
  return list[bestIndex];
}

Rarity ItemFactory::rollRarity(float magicFind) {
  int roll = std::uniform_int_distribution<>(0, 10000)(t_rng);
  int mfBoost = (int)(magicFind * 10);
  LOG_TRACE("根据魔法寻宝率 {} 掷骰稀有度，骰子结果: {}，魔法寻宝加成: {}",
            magicFind, roll, mfBoost);
  if (roll > 9500 - mfBoost) {
    LOG_DEBUG("掷出传奇稀有度");
    return Rarity::Legendary;
  }
  if (roll > 8000 - mfBoost) {
    LOG_DEBUG("掷出稀有稀有度");
    return Rarity::Rare;
  }
  if (roll > 5000 - mfBoost) {
    LOG_DEBUG("掷出魔法稀有度");
    return Rarity::Magic;
  }
  LOG_DEBUG("掷出普通稀有度");
  return Rarity::Common;
}

// -----------------------------------------------------------------------------
// Shared Value Logic
// -----------------------------------------------------------------------------
static void fillAffixDetails(Affix &affix, AffixType type, int tier) {
  affix.type = type;
  affix.tier = tier;
  float scale = (float)tier;

  auto rollVal = [&](float base, float variance) {
    return (base * scale) +
           std::uniform_real_distribution<>(0.0f, variance)(t_rng);
  };

  switch (type) {
  case AffixType::Strength:
  case AffixType::Dexterity:
  case AffixType::Intelligence:
  case AffixType::Vitality:
    affix.value = rollVal(3.0f, 2.0f);
    affix.isPrefix = false; // 后缀
    break;
  case AffixType::FlatHealth:
    affix.value = rollVal(10.0f, 5.0f);
    affix.isPrefix = true; // 前缀
    break;
  case AffixType::FlatMana:
    affix.value = rollVal(8.0f, 4.0f);
    affix.isPrefix = true;
    break;
  case AffixType::PercentPhysicalDamage:
  case AffixType::PercentFireDamage:
  case AffixType::PercentLightningDamage:
    affix.value = rollVal(5.0f, 3.0f);
    affix.isPrefix = true;
    break;
  case AffixType::FlatPhysicalDamage:
  case AffixType::FlatFireDamage:
    affix.value = rollVal(2.0f, 2.0f);
    affix.isPrefix = true;
    break;
  case AffixType::CritChance:
    affix.value = 1.0f + (scale * 0.8f);
    affix.isPrefix = false; // 通常是后缀
    break;
  case AffixType::MoveSpeed:
    affix.value = 5.0f + (scale * 2.0f);
    affix.isPrefix = false;
    break;
  case AffixType::AttackSpeed:
    affix.value = 5.0f + (scale * 1.5f);
    affix.isPrefix = false;
    break;
  case AffixType::FlatArmor:
  case AffixType::PercentArmor:
    affix.value = rollVal(10.0f, 5.0f);
    affix.isPrefix = true;
    break;
  case AffixType::ResistAll:
  case AffixType::ResistFire:
  case AffixType::ResistCold:
  case AffixType::ResistLightning:
    affix.value = rollVal(5.0f, 3.0f);
    affix.isPrefix = false;
    break;
  case AffixType::PlusSkillLevelGeneric:
    affix.value = static_cast<float>(std::max(1, tier / 2));
    affix.isPrefix = true;
    break;
  default:
    affix.value = rollVal(5.0f, 0.0f);
    break;
  }
}

Affix ItemFactory::createAffix(AffixType type, int tier) {
  Affix affix;
  affix.type = type;
  affix.tier = tier;

  // Try to find in definitions first (for JSON-driven values)
  for (const auto &def : s_affixDefinitions) {
    if (def.type == type) {
      affix.isPrefix = def.isPrefix;
      affix.required_tags =
          static_cast<Tag>(BuildRequiredSkillTagsAllMask(def));
      affix.modifier_record_ids = def.modifierRecordIds;
      affix.status_skill_ids =
          NormalizeStatusSkillIds(def.status_skill_ids, "ItemFactory");
      affix.granted_active_skill_id =
          IsAuxActiveSkillId(def.granted_active_skill_id)
              ? def.granted_active_skill_id
              : INVALID_SKILL_ID;
      // Find tier
      for (const auto &t : def.tiers) {
        if (t.tier == tier) {
          affix.value = (t.maxValue > t.minValue)
                            ? std::uniform_real_distribution<float>(
                                  t.minValue, t.maxValue)(t_rng)
                            : t.minValue;
          return affix;
        }
      }
      // Default to first tier if requested tier not found
      if (!def.tiers.empty()) {
        affix.value = def.tiers[0].minValue;
        return affix;
      }
    }
  }

  // Fallback to hardcoded logic
  fillAffixDetails(affix, type, tier);
  return affix;
}

std::pair<float, float> ItemFactory::getAffixRange(AffixType type, int tier) {
  for (const auto &def : s_affixDefinitions) {
    if (def.type == type) {
      for (const auto &t : def.tiers) {
        if (t.tier == tier) {
          return {t.minValue, t.maxValue};
        }
      }
    }
  }

  // Fallback if not found in definitions (maybe it was from fillAffixDetails)
  return {0.0f, 0.0f};
}

std::pair<float, float>
ItemFactory::getBaseStatRange(const ItemComponent &item) {
  // 主路径: 按 baseId 在 ItemTemplateRegistry 中查找
  if (item.baseId > 0) {
    if (const auto *tmpl = ItemTemplateRegistry::Instance().find(item.baseId)) {
      return {tmpl->baseStatMin, tmpl->baseStatMax};
    }
  }
  // 兼容旧存档: baseId 缺失时按名字在 ItemTemplateRegistry 中查找
  if (const auto *tmpl = ItemTemplateRegistry::Instance().findByName(item.name)) {
    return {tmpl->baseStatMin, tmpl->baseStatMax};
  }
  return {0.0f, 0.0f};
}

void ItemFactory::SetRandomSeedForTests(uint32_t seed) { t_rng.seed(seed); }

Affix ItemFactory::generateRandomAffix(int level, bool isPrefix,
                                       EquipmentSlot slot) {
  // 1. 获取所有候选词缀定义
  std::vector<const AffixDefinition *> candidates;
  if (!s_affixDefinitions.empty()) {
    // 确定槽位标签位掩码 (单一来源)
    uint8_t slotMask = slotTagsFor(slot);

    for (const auto &def : s_affixDefinitions) {
      if (def.isPrefix != isPrefix)
        continue;
      if (!IsRandomRollableAffix(def.type))
        continue; // 排除传奇/独特词缀

      // 位掩码匹配: 词缀允许的标签与槽位标签有交集即可
      if ((def.allowedTags & slotMask) == 0)
        continue;

      if (def.tiers.empty() || def.tiers[0].minLevel > level)
        continue;

      candidates.push_back(&def);
    }
  }

  if (candidates.empty()) {
    // 回退到基础属性
    std::vector<AffixType> fallbacks = {
        AffixType::Strength, AffixType::Dexterity, AffixType::Intelligence,
        AffixType::Vitality};
    std::uniform_int_distribution<> fDist(0, (int)fallbacks.size() - 1);
    AffixType selectedType = fallbacks[fDist(t_rng)];
    Affix aff = createAffix(selectedType, 1);
    aff.isPrefix = isPrefix;
    return aff;
  }

  // 从候选池随机选择一个
  std::uniform_int_distribution<> dist(0, (int)candidates.size() - 1);
  const AffixDefinition *selectedDef = candidates[dist(t_rng)];

  // 选择最高可用 Tier
  int bestTierIdx = 0;
  for (int i = 0; i < (int)selectedDef->tiers.size(); ++i) {
    if (selectedDef->tiers[i].minLevel <= level)
      bestTierIdx = i;
    else
      break;
  }

  const auto &tier = selectedDef->tiers[bestTierIdx];
  Affix result;
  result.type = selectedDef->type;
  result.tier = tier.tier;
  result.isPrefix = selectedDef->isPrefix;
  result.required_tags =
      static_cast<Tag>(BuildRequiredSkillTagsAllMask(*selectedDef));
  result.modifier_record_ids = selectedDef->modifierRecordIds;
  result.status_skill_ids =
      NormalizeStatusSkillIds(selectedDef->status_skill_ids, "ItemFactory");
  result.granted_active_skill_id =
      IsAuxActiveSkillId(selectedDef->granted_active_skill_id)
          ? selectedDef->granted_active_skill_id
          : INVALID_SKILL_ID;
  // result.name = selectedDef->nameTemplate; // REMOVED
  result.value = (tier.maxValue > tier.minValue)
                     ? std::uniform_real_distribution<float>(
                           tier.minValue, tier.maxValue)(t_rng)
                     : tier.minValue;

  return result;
}

void ItemFactory::rollAffixes(ItemComponent &item, int level) {
  int maxPrefix = 0, maxSuffix = 0;

  switch (item.rarity) {
  case Rarity::Magic:
    maxPrefix = 1;
    maxSuffix = 1;
    break;
  case Rarity::Rare:
  case Rarity::Epic:
    maxPrefix = 2;
    maxSuffix = 2;
    break;
  case Rarity::Legendary:
    maxPrefix = 2;
    maxSuffix = 2;
    break;
  case Rarity::Ancient:
  case Rarity::Mythic:
    maxPrefix = 3;
    maxSuffix = 3;
    break;
  default:
    break;
  }

  int prefixCount = 0, suffixCount = 0;
  if (item.rarity != Rarity::Common) {
    if (std::uniform_int_distribution<>(0, 1)(t_rng)) {
      prefixCount = (maxPrefix > 0) ? std::uniform_int_distribution<>(1, maxPrefix)(t_rng) : 0;
      suffixCount = (maxSuffix >= 0) ? std::uniform_int_distribution<>(0, maxSuffix)(t_rng) : 0;
    } else {
      prefixCount = (maxPrefix >= 0) ? std::uniform_int_distribution<>(0, maxPrefix)(t_rng) : 0;
      suffixCount = (maxSuffix > 0) ? std::uniform_int_distribution<>(1, maxSuffix)(t_rng) : 0;
    }
  }

  // 记录已有的词缀类型以避免重复
  std::vector<AffixType> existingTypes;
  for (const auto &aff : item.implicits)
    existingTypes.push_back(aff.type);

  auto pickAffixes = [&](bool isPrefix, int count) {
    if (count <= 0)
      return;

    // 1. 获取所有符合条件的候选词缀定义
    std::vector<const AffixDefinition *> candidates;

    // 确定槽位标签位掩码 (单一来源)
    uint8_t slotMask = slotTagsFor(item.slot);

    // 从数据库筛选
    for (const auto &def : s_affixDefinitions) {
      if (def.isPrefix != isPrefix)
        continue;
      if (!IsRandomRollableAffix(def.type))
        continue; // 排除传奇/独特词缀

      // 位掩码匹配: 词缀允许的标签与槽位标签有交集即可
      if ((def.allowedTags & slotMask) == 0)
        continue;
      if (def.tiers.empty() || def.tiers[0].minLevel > level)
        continue;

      // 检查是否重复
      bool isDuplicate = false;
      for (auto et : existingTypes) {
        if (et == def.type) {
          isDuplicate = true;
          break;
        }
      }
      if (isDuplicate)
        continue;

      candidates.push_back(&def);
    }

    // 如果数据库候选不足，使用基础属性回退
    if (candidates.empty()) {
      std::vector<AffixType> fallbacks = {
          AffixType::Strength, AffixType::Dexterity, AffixType::Intelligence,
          AffixType::Vitality};
      for (auto fType : fallbacks) {
        bool isDuplicate = false;
        for (auto et : existingTypes)
          if (et == fType) {
            isDuplicate = true;
            break;
          }
        if (isDuplicate)
          continue;

        // 创建临时定义（或者直接生成词缀）
        Affix aff = createAffix(fType, 1);
        aff.isPrefix = isPrefix;
        item.affixes.push_back(aff);
        existingTypes.push_back(fType);
        if (--count <= 0)
          break;
      }
      return;
    }

    // 打乱候选池并按需挑选
    std::shuffle(candidates.begin(), candidates.end(), t_rng);
    int toAdd = std::min(count, (int)candidates.size());

    for (int i = 0; i < toAdd; ++i) {
      const auto *def = candidates[i];

      // 选择 Tier
      int bestTierIdx = 0;
      for (int j = 0; j < (int)def->tiers.size(); ++j) {
        if (def->tiers[j].minLevel <= level)
          bestTierIdx = j;
        else
          break;
      }
      const auto &tier = def->tiers[bestTierIdx];

      Affix result;
      result.type = def->type;
      result.tier = tier.tier;
      result.isPrefix = def->isPrefix;
      result.required_tags =
          static_cast<Tag>(BuildRequiredSkillTagsAllMask(*def));
      result.modifier_record_ids = def->modifierRecordIds;
      result.status_skill_ids =
          NormalizeStatusSkillIds(def->status_skill_ids, "ItemFactory");
      result.granted_active_skill_id =
          IsAuxActiveSkillId(def->granted_active_skill_id)
              ? def->granted_active_skill_id
              : INVALID_SKILL_ID;
      // result.name = def->nameTemplate; // REMOVED
      result.value = (tier.maxValue > tier.minValue)
                         ? std::uniform_real_distribution<float>(
                               tier.minValue, tier.maxValue)(t_rng)
                         : tier.minValue;

      item.affixes.push_back(result);
      existingTypes.push_back(result.type);
    }
  };

  pickAffixes(true, prefixCount);
  pickAffixes(false, suffixCount);

  rollSkillModifiers(item, level);

  LOG_DEBUG("ItemFactory: Generated {} affixes for {}", item.affixes.size(),
            item.name);
}

bool ItemFactory::IsLegendaryAffixType(AffixType type) {
  // 传奇词缀占用两个独立号段：通用 1001..1030、职业限定 1101..1120
  const uint32_t raw = static_cast<uint32_t>(type);
  return (raw >= 1001u && raw <= 1030u) || (raw >= 1101u && raw <= 1120u);
}

namespace {
// 由 requiredSkillTags 推导职业位掩码；返回 0 表示通用词缀（任何职业都可掉落）
uint64_t RequiredClassMaskForAffix(const AffixDefinition &def) {
  uint64_t mask = 0;
  for (const auto &tag : def.requiredSkillTags) {
    if (tag == "blade_ascendant") {
      mask |= 1ull << static_cast<uint8_t>(ProfessionID::BladeAscendant);
    } else {
      // 未知职业标签按通用处理，避免数据误配把词缀彻底锁死
      LOG_WARN("ItemFactory: Unknown class tag '{}' in legendary affix '{}'",
               tag, def.id);
    }
  }
  return mask;
}
} // namespace

bool ItemFactory::rollLegendaryAffix(ItemComponent &item, uint64_t classMask) {
  const int level = std::max(1, item.itemLevel);

  // 同一件物品只允许一条传奇词缀，避免状态技与 UMR 记录重复授予
  for (const auto &affix : item.affixes) {
    if (IsLegendaryAffixType(affix.type)) {
      return false;
    }
  }

  // 槽位标签与 required_tags 同样参与过滤，保证词缀落在合法装备部位
  const uint8_t slotMask = slotTagsFor(item.slot);

  std::vector<const AffixDefinition *> candidates;
  for (const auto &def : s_affixDefinitions) {
    if (!IsLegendaryAffixType(def.type))
      continue;
    if ((def.allowedTags & slotMask) == 0)
      continue;
    if (def.tiers.empty() || def.tiers[0].minLevel > level)
      continue;

    // 死词缀防护：候选必须至少携带一个有效状态技或 UMR 记录。
    // Batch2/Batch3 在 4B 补齐数据前为空效果条目，暂不进入掉落池，避免产出无效果传奇。
    bool hasEffect = !def.modifierRecordIds.empty();
    if (!hasEffect) {
      for (const uint32_t id : def.status_skill_ids) {
        if (id >= SkillStatusComponent::kMinStatusSkillId &&
            id <= SkillStatusComponent::kMaxStatusSkillId) {
          hasEffect = true;
          break;
        }
      }
    }
    if (!hasEffect && IsAuxActiveSkillId(def.granted_active_skill_id)) {
      hasEffect = true;
    }
    if (!hasEffect)
      continue;

    const uint64_t requiredClass = RequiredClassMaskForAffix(def);
    if (requiredClass != 0 && (classMask & requiredClass) == 0)
      continue;

    candidates.push_back(&def);
  }

  if (candidates.empty()) {
    return false;
  }

  const AffixDefinition *selected =
      candidates[std::uniform_int_distribution<size_t>(0, candidates.size() - 1)(
          t_rng)];

  // 取不超过物品等级的最后一档，低等级掉落得到低档数值
  const AffixTier *bestTier = &selected->tiers.front();
  for (const auto &tier : selected->tiers) {
    if (tier.minLevel <= level) {
      bestTier = &tier;
    }
  }

  Affix result;
  result.type = selected->type;
  result.tier = bestTier->tier;
  result.isPrefix = selected->isPrefix;
  result.isLegendary = true;
  result.required_tags =
      static_cast<Tag>(BuildRequiredSkillTagsAllMask(*selected));
  result.modifier_record_ids = selected->modifierRecordIds;
  result.status_skill_ids =
      NormalizeStatusSkillIds(selected->status_skill_ids, "ItemFactory");
  result.granted_active_skill_id =
      IsAuxActiveSkillId(selected->granted_active_skill_id)
          ? selected->granted_active_skill_id
          : INVALID_SKILL_ID;
  result.value = (bestTier->maxValue > bestTier->minValue)
                     ? std::uniform_real_distribution<float>(bestTier->minValue,
                                                             bestTier->maxValue)(
                           t_rng)
                     : bestTier->minValue;

  item.affixes.push_back(std::move(result));
  LOG_DEBUG("ItemFactory: Rolled legendary affix '{}' on '{}'",
            selected->nameTemplate, item.name);
  return true;
}

void ItemFactory::rollSkillModifiers(ItemComponent &item, int level) {
  if (item.type != ItemType::Weapon && item.type != ItemType::Armor &&
      item.type != ItemType::Jewelry && item.type != ItemType::Shield) {
    return;
  }
  if (item.rarity != Rarity::Rare && item.rarity != Rarity::Epic &&
      item.rarity != Rarity::Legendary && item.rarity != Rarity::Ancient &&
      item.rarity != Rarity::Mythic) {
    return;
  }

  // Determine roll chance: 30% for Rare, 60% for Legendary+
  int chance = (item.rarity >= Rarity::Legendary) ? 60 : 30;
  if (std::uniform_int_distribution<>(0, 99)(t_rng) >= chance) {
    return;
  }

  static const std::vector<uint32_t> kCandidateSkills = {1, 2, 3, 4, 5, 7, 8, 9};
  int skillIdx = std::uniform_int_distribution<>(0, (int)kCandidateSkills.size() - 1)(t_rng);
  uint32_t skillId = kCandidateSkills[skillIdx];

  ItemSkillModifier mod{};
  mod.target_skill_id = skillId;

  int modKind = std::uniform_int_distribution<>(0, 3)(t_rng);
  switch (modKind) {
  case 0:
    mod.flat_cooldown_delta = -0.5f - (level * 0.01f);
    break;
  case 1:
    mod.mana_cost_delta = -2.0f - (level * 0.05f);
    break;
  case 2:
    mod.extra_projectiles = 1 + (level >= 50 ? 1 : 0);
    break;
  case 3:
    mod.area_radius_mult = 1.15f + (level * 0.002f);
    break;
  }

  item.skill_modifiers.push_back(mod);
}

// -----------------------------------------------------------------------------
// 创建方法 (与之前相同)
// -----------------------------------------------------------------------------
entt::entity ItemFactory::createRandomLoot(entt::registry &registry, int level,
                                           float magicFind) {
  float effectiveMF = magicFind;
  if(registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
      effectiveMF += registry.ctx().get<NoMoreDay::ActiveDimensionalState>().calculatedRarity * 100.0f;
  }
  
  LOG_DEBUG("创建随机掉落物，地图等级: {}，物品等级: {}，魔法寻宝率: {}", level, level, effectiveMF);
  Rarity rarity = rollRarity(effectiveMF);
  entt::entity result;
  if (std::uniform_int_distribution<>(0, 2)(t_rng) == 0) {
    LOG_DEBUG("正在生成武器");
    result = createWeapon(registry, level, rarity);
  } else {
    LOG_DEBUG("正在生成护甲/首饰");

    // 定义有效的随机槽位列表 (使用通用 Ring，排除 Ring1/Ring2)
    static const std::vector<EquipmentSlot> validSlots = {
        EquipmentSlot::OffHand, EquipmentSlot::Head,  EquipmentSlot::Shoulder,
        EquipmentSlot::Chest,   EquipmentSlot::Hands, EquipmentSlot::Legs,
        EquipmentSlot::Feet,    EquipmentSlot::Neck,  EquipmentSlot::Ring};

    int idx =
        std::uniform_int_distribution<>(0, (int)validSlots.size() - 1)(t_rng);
    EquipmentSlot slot = validSlots[idx];
    result = createArmor(registry, level, rarity, slot);
  }
  LOG_DEBUG("Created random loot entity: {}", (uint32_t)result);
  return result;
}

entt::entity ItemFactory::createWeapon(entt::registry &registry, int level,
                                       Rarity rarity) {
  LOG_DEBUG("Creating weapon with level: {}, rarity: {}", level,
            static_cast<int>(rarity));
  auto entity = registry.create();
  ItemComponent item;
  item.itemLevel = level; // [NEW] Set Item Level
  item.type = ItemType::Weapon;
  item.slot = EquipmentSlot::MainHand;
  item.rarity = rarity;
  item.id = std::uniform_int_distribution<>(1000, 9999)(t_rng);

  // 随机选择武器子类型
  WeaponSubtype chosenSubtype = WeaponSubtype::Sword;
  int typeRoll = std::uniform_int_distribution<>(0, 6)(t_rng);
  switch (typeRoll) {
  case 0:
    chosenSubtype = WeaponSubtype::Sword;
    break;
  case 1:
    chosenSubtype = WeaponSubtype::Axe;
    break;
  case 2:
    chosenSubtype = WeaponSubtype::Dagger;
    break;
  case 3:
    chosenSubtype = WeaponSubtype::Mace;
    break;
  case 4:
    chosenSubtype = WeaponSubtype::Greatsword;
    break;
  case 5:
    chosenSubtype = WeaponSubtype::Staff;
    break;
  case 6:
    chosenSubtype = WeaponSubtype::Wand;
    break;
  }

  auto candidates =
      ItemTemplateRegistry::Instance().getTemplatesByWeaponSubtype(chosenSubtype);
  const ItemTemplate *tmpl = selectBaseTemplate(candidates, level);
  if (!tmpl) {
    tmpl = ItemTemplateRegistry::Instance().find(1001);
    if (tmpl) {
      LOG_WARN("createWeapon: no candidate template for weapon subtype {} at "
               "level {}; falling back to baseId 1001",
               static_cast<int>(chosenSubtype), level);
    } else {
      LOG_WARN("createWeapon: default baseId 1001 missing; producing weapon "
               "without base stats (subtype {}, level {})",
               static_cast<int>(chosenSubtype), level);
    }
  }

  if (tmpl) {
    item.baseId = tmpl->baseId;
    item.name = tmpl->name;
    item.type = tmpl->type;
    item.slot = tmpl->slot;
    item.weaponSubtype = tmpl->weaponSubtype;
    item.isTwoHanded = tmpl->isTwoHanded;
    item.maxStack = tmpl->maxStack;
    item.description = tmpl->description;

    LOG_DEBUG("Selected base weapon: {}", tmpl->name);

    float baseVal = std::uniform_real_distribution<>(tmpl->baseStatMin,
                                                     tmpl->baseStatMax)(t_rng);
    float multiplier = Constants::Items::GetLevelMultiplier(level);
    item.attack = baseVal * multiplier;
    item.value = item.attack * 5.0f; // Basic value estimation

    // Implicit
    item.implicits.push_back(
        createAffix(tmpl->implicitType, 1));
    item.implicits.back().value =
        std::uniform_real_distribution<>(5.0f, 15.0f)(t_rng) + (level * 0.5f);
    item.implicits.back().tier = 0;
  }

  item.forgingPotential = std::uniform_int_distribution<>(20, 50)(t_rng);

  // IMPORTANT: Legendary items (Uniques) roll LP (0-4). Sockets are independent.
  if (rarity == Rarity::Legendary) {
    item.name = "远古 " + item.name;
    float lpBoost = 0.0f;
    if (registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
         lpBoost = registry.ctx().get<NoMoreDay::ActiveDimensionalState>().calculatedRarity;
    }

    int lpRoll = std::uniform_int_distribution<>(0, 100)(t_rng);
    int flatBonus = static_cast<int>(lpBoost * 15.0f);
    lpRoll = std::min(100, lpRoll + flatBonus);

    if (lpRoll < 60)
      item.legendaryPotential = 0;
    else if (lpRoll < 85)
      item.legendaryPotential = 1;
    else if (lpRoll < 95)
      item.legendaryPotential = 2;
    else if (lpRoll < 99)
      item.legendaryPotential = 3;
    else
      item.legendaryPotential = 4;

    LOG_DEBUG("Created legendary weapon: {} with LP {}", item.name,
              item.legendaryPotential);
  } else if (rarity == Rarity::Rare) {
    item.name = "稀有 " + item.name;
    LOG_DEBUG("Created rare weapon: {}", item.name);
  } else {
    LOG_DEBUG("Created common/magic weapon: {}", item.name);
  }

  // Assign random texture
  item.textureId =
      getRandomTextureForType(item.type, item.slot, item.weaponSubtype);

  rollAffixes(item, level);

  // Sockets for Weapons (Independent of Rarity/LP)
  int socketChance = 40;
  if (registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
      socketChance = static_cast<int>(40 * (1.0f + registry.ctx().get<NoMoreDay::ActiveDimensionalState>().calculatedRarity * 0.5f));
  }
  if (std::uniform_int_distribution<>(0, 100)(t_rng) < socketChance) {
    item.socketCount = std::uniform_int_distribution<>(1, 3)(t_rng);
    LOG_DEBUG("Weapon '{}' rolled with {} sockets", item.name,
              item.socketCount);
  }

  registry.emplace<ItemComponent>(entity, item);

  // Assign Sprite based on item type/name (Legacy/World)
  if (item.textureId != 0) {
    Texture2D tex = AssetLoadingSystem::GetTexture(item.textureId);
    if (tex.id > 0) {
      float dropScale = 32.0f / (float)std::max(tex.width, tex.height);
      registry.emplace<SpriteComponent>(entity, tex, dropScale);
      LOG_DEBUG("Assigned weapon sprite (ID: {}) to entity: {}", item.textureId,
                (uint32_t)entity);
    }
  } else if (item.type == ItemType::Weapon) {
    // Fallback
    Texture2D tex =
        AssetLoadingSystem::GetTexture(assets::textures::Weapon_Sword.id);
    if (tex.id > 0) {
      float dropScale = 32.0f / (float)std::max(tex.width, tex.height);
      registry.emplace<SpriteComponent>(entity, tex, dropScale);
    }
  }

  LOG_DEBUG("Weapon created with entity ID: {}", (uint32_t)entity);
  return entity;
}

entt::entity ItemFactory::createArmor(entt::registry &registry, int level,
                                      Rarity rarity, EquipmentSlot slot) {
  LOG_DEBUG("Creating armor with level: {}, rarity: {}, slot: {}", level,
            static_cast<int>(rarity), static_cast<int>(slot));
  auto entity = registry.create();
  ItemComponent item;
  item.itemLevel = level; // [NEW] Set Item Level
  if (slot == EquipmentSlot::Neck || slot == EquipmentSlot::Ring ||
      slot == EquipmentSlot::Ring1 || slot == EquipmentSlot::Ring2) {
    item.type = ItemType::Jewelry;
  } else if (slot == EquipmentSlot::OffHand) {
    item.type = ItemType::Shield;
  } else {
    item.type = ItemType::Armor;
  }

  item.slot = slot;
  item.rarity = rarity;
  item.id = std::uniform_int_distribution<>(1000, 9999)(t_rng);

  EquipmentSlot querySlot = slot;
  if (slot == EquipmentSlot::Ring1 || slot == EquipmentSlot::Ring2) {
    querySlot = EquipmentSlot::Ring;
  }

  auto candidates = ItemTemplateRegistry::Instance().getTemplatesBySlot(querySlot);
  if (candidates.empty()) {
    candidates = ItemTemplateRegistry::Instance().getTemplatesBySlot(EquipmentSlot::Chest);
  }
  const ItemTemplate *tmpl = selectBaseTemplate(candidates, level);
  if (!tmpl) {
    tmpl = ItemTemplateRegistry::Instance().find(2011);
    if (tmpl) {
      LOG_WARN("createArmor: no candidate template for slot {} at level {}; "
               "falling back to baseId 2011",
               static_cast<int>(querySlot), level);
    } else {
      LOG_WARN("createArmor: default baseId 2011 missing; producing armor "
               "without base stats (slot {}, level {})",
               static_cast<int>(querySlot), level);
    }
  }

  if (tmpl) {
    item.baseId = tmpl->baseId;
    item.name = tmpl->name;
    item.type = tmpl->type;
    item.maxStack = tmpl->maxStack;
    item.description = tmpl->description;

    LOG_DEBUG("Selected base armor: {}", tmpl->name);

    float baseVal = std::uniform_real_distribution<>(tmpl->baseStatMin,
                                                     tmpl->baseStatMax)(t_rng);
    float multiplier = Constants::Items::GetLevelMultiplier(level);
    item.defense = baseVal * multiplier;
    item.value = item.defense * 5.0f; // Basic value estimation

    item.implicits.push_back(createAffix(tmpl->implicitType, 1));
    item.implicits.back().tier = 0;
  }

  if (item.type == ItemType::Armor || item.type == ItemType::Shield) {
    int socketChance = 40;
    if (registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
      socketChance = static_cast<int>(40 * (1.0f + registry.ctx().get<NoMoreDay::ActiveDimensionalState>().calculatedRarity * 0.5f));
    }
    if (std::uniform_int_distribution<>(0, 100)(t_rng) < socketChance) {
      int maxS = 1;
      if (slot == EquipmentSlot::Chest || slot == EquipmentSlot::OffHand)
        maxS = 3;
      else if (slot == EquipmentSlot::Head || slot == EquipmentSlot::Legs)
        maxS = 2;

      item.socketCount = std::uniform_int_distribution<>(1, maxS)(t_rng);
      LOG_DEBUG("Armor/Jewelry '{}' rolled with {} sockets", item.name,
                item.socketCount);
    }
  }

  item.forgingPotential = std::uniform_int_distribution<>(20, 50)(t_rng);

  if (rarity == Rarity::Legendary) {
    item.name = "远古 " + item.name;
    float lpBoost = 0.0f;
    if (registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
         lpBoost = registry.ctx().get<NoMoreDay::ActiveDimensionalState>().calculatedRarity;
    }

    int lpRoll = std::uniform_int_distribution<>(0, 100)(t_rng);
    int flatBonus = static_cast<int>(lpBoost * 15.0f);
    lpRoll = std::min(100, lpRoll + flatBonus);

    if (lpRoll < 70)
      item.legendaryPotential = 0;
    else if (lpRoll < 90)
      item.legendaryPotential = 1;
    else if (lpRoll < 97)
      item.legendaryPotential = 2;
    else
      item.legendaryPotential = 3;

    LOG_DEBUG("Created legendary armor/jewelry: {} with LP {}", item.name,
              item.legendaryPotential);
  } else {
    LOG_DEBUG("Created common/magic/rare armor/jewelry: {}", item.name);
  }

  // Assign random texture
  item.textureId =
      getRandomTextureForType(item.type, item.slot, item.weaponSubtype);

  rollAffixes(item, level);
  registry.emplace<ItemComponent>(entity, item);

  // Assign Sprite for World (Dropped Item)
  if (item.textureId != 0) {
    Texture2D tex = AssetLoadingSystem::GetTexture(item.textureId);
    if (tex.id > 0) {
      float dropScale = 32.0f / (float)std::max(tex.width, tex.height);
      registry.emplace<SpriteComponent>(entity, tex, dropScale);
    }
  }

  LOG_DEBUG("Armor created with entity ID: {}", (uint32_t)entity);
  return entity;
}

entt::entity ItemFactory::createBag(entt::registry &registry, int level,
                                    Rarity rarity) {
  auto entity = registry.create();
  ItemComponent item;
  item.type = ItemType::Bag;
  item.rarity = rarity;
  item.slot = EquipmentSlot::None;
  item.id = std::uniform_int_distribution<>(5000, 5999)(t_rng);
  item.itemLevel = level;

  uint32_t bagBaseId = (rarity == Rarity::Common ? 5001 : 5002);
  const ItemTemplate *tmpl = ItemTemplateRegistry::Instance().find(bagBaseId);
  if (tmpl) {
    item.baseId = tmpl->baseId;
    item.name = tmpl->name;
    item.bagCapacity = tmpl->bagCapacity;
    item.description = tmpl->description;
    item.maxStack = tmpl->maxStack;
  } else {
    int baseCap = 56;
    item.name = (rarity == Rarity::Common ? "亚麻背包" : "魔法背包");
    item.bagCapacity = baseCap;
    item.description = "增加一个背包页面 (" + std::to_string(baseCap) + " 格)。";
  }

  const std::array<entt::id_type, 2> iconCandidates = {
      "item_bag_default"_hs,
      assets::ui::textures::Inventory_Slot.id,
  };

  item.textureId = iconCandidates.back();

  for (entt::id_type candidate : iconCandidates) {
    Texture2D tex = AssetLoadingSystem::GetTexture(candidate);
    if (tex.id > 0) {
      item.textureId = candidate;
      break;
    }
  }

  registry.emplace<ItemComponent>(entity, item);

  if (!TryAttachWorldSprite(registry, entity, item.textureId)) {
    registry.emplace<ColorComponent>(entity, BROWN);
  }

  return entity;
}

entt::entity ItemFactory::createMaterial(entt::registry &registry,
                                         uint32_t materialId, int quantity) {
  // Check if template exists for catalyst/special material
  const ItemTemplate *tmpl = ItemTemplateRegistry::Instance().find(materialId);
  if (materialId == 10001 || (tmpl && tmpl->catalystKind == CatalystKind::LegendaryCore)) {
    auto entity = registry.create();
    ItemComponent item;
    item.baseId = 10001;
    item.id = 10001;
    item.type = ItemType::Consumable;
    item.catalystKind = CatalystKind::LegendaryCore;
    item.rarity = Rarity::Legendary;
    item.quantity = quantity;
    item.maxStack = tmpl ? tmpl->maxStack : 99;
    item.slot = EquipmentSlot::None;
    item.name = tmpl ? tmpl->name : "Legendary Core";
    item.description = tmpl ? tmpl->description : "Used in forging to influence outcomes.";

    registry.emplace<ItemComponent>(entity, item);
    registry.emplace<ColorComponent>(entity, ORANGE);
    return entity;
  }

  // 1. Try Material Registry
  if (const auto *def = MaterialRegistry::Get().GetMaterial(materialId)) {
    auto entity = registry.create();
    ItemComponent item;
    item.baseId = materialId;
    item.type = ItemType::Material;
    item.id = materialId;
    item.name = def->name;
    item.description = def->description;
    item.rarity = def->rarity;
    item.maxStack = def->maxStack;
    item.quantity = quantity;
    item.slot = EquipmentSlot::None;

    registry.emplace<ItemComponent>(entity, item);

    // Visuals: Use ColorComponent based on rarity for now
    Color color = WHITE;
    switch (def->rarity) {
    case Rarity::Common:
      color = LIGHTGRAY;
      break;
    case Rarity::Uncommon:
      color = GREEN;
      break;
    case Rarity::Rare:
      color = BLUE;
      break;
    case Rarity::Epic:
      color = PURPLE;
      break;
    case Rarity::Legendary:
      color = ORANGE;
      break;
    case Rarity::Ancient:
      color = RED;
      break;
    default:
      break;
    }
    registry.emplace<ColorComponent>(entity, color);

    LOG_DEBUG("Created material '{}' (ID: {}) x{} with entity ID: {}",
              def->name, materialId, quantity, (uint32_t)entity);
    return entity;
  }

  // 2. Try Runeword System (Runes)
  if (const auto *runeDef = RunewordSystem::getRune(materialId)) {
    auto entity = registry.create();
    ItemComponent item;
    item.baseId = materialId;
    item.type = ItemType::Material; // Runes are materials
    item.id = materialId;
    item.name = "符文·" + runeDef->name;
    item.description = "Can be socketed into items.";
    // Determine rarity based on Tier
    if (runeDef->tier >= 3)
      item.rarity = Rarity::Legendary;
    else if (runeDef->tier == 2)
      item.rarity = Rarity::Rare;
    else
      item.rarity = Rarity::Uncommon;

    item.maxStack = 99;
    item.quantity = quantity;
    item.slot = EquipmentSlot::None;

    // Assign Texture from RuneAssetRegistry
    int idx = (int)materialId - 3001;
    if (idx >= 0 && idx < (int)assets::runes::general::All.size()) {
      item.textureId = assets::runes::general::All[idx]->id;
    }

    registry.emplace<ItemComponent>(entity, item);
    auto &runeComp = registry.emplace<RuneComponent>(entity);
    if (!runeDef->status_skill_ids.empty()) {
      // 符文状态与镶嵌槽位无关：三组效果保存同一状态词缀，换槽位/装备类型不乱
      Affix statusAffix;
      statusAffix.type = AffixType::Count;
      statusAffix.value = 0.0f;
      statusAffix.tier = 0;
      statusAffix.isPrefix = true;
      statusAffix.status_skill_ids = runeDef->status_skill_ids;
      runeComp.weaponEffects.push_back(statusAffix);
      runeComp.armorEffects.push_back(statusAffix);
      runeComp.jewelryEffects.push_back(statusAffix);
    }
    registry.emplace<ColorComponent>(entity, ORANGE); // Runes distinct color

    // Visuals: Sprite
    if (item.textureId != 0) {
      Texture2D tex = AssetLoadingSystem::GetTexture(item.textureId);
      if (tex.id > 0) {
        float dropScale = 32.0f / (float)std::max(tex.width, tex.height);
        registry.emplace<SpriteComponent>(entity, tex, dropScale);
      }
    }

    LOG_DEBUG("Created Rune '{}' (ID: {}) x{}", runeDef->name, materialId,
              quantity);
    return entity;
  }

  LOG_ERROR("ItemFactory: Failed to create material with ID {}", materialId);
  return entt::null;
}

entt::entity ItemFactory::createPotion(entt::registry &registry, int type,
                                       int quantity) {
  auto entity = registry.create();
  ItemComponent item;
  item.type = ItemType::Consumable;
  item.rarity = Rarity::Common;
  item.quantity = quantity;
  item.slot = EquipmentSlot::None;

  uint32_t potBaseId = (type == 0) ? 101 : 102;
  const ItemTemplate *tmpl = ItemTemplateRegistry::Instance().find(potBaseId);
  if (tmpl) {
    item.baseId = tmpl->baseId;
    item.id = tmpl->baseId;
    item.name = tmpl->name;
    item.description = tmpl->description;
    item.maxStack = tmpl->maxStack;
  } else {
    item.baseId = potBaseId;
    item.id = potBaseId;
    item.maxStack = 99;
    item.name = (type == 0) ? "生命药水" : "法力药水";
    item.description = (type == 0) ? "使用: 恢复 50 点生命值" : "使用: 恢复 50 点法力值";
  }
  item.value = 10.0f;

  if (type == 0) {
    registry.emplace<ColorComponent>(entity, RED); // 地面显示红色

    const std::array<entt::id_type, 2> iconCandidates = {
        "item_potion_health"_hs,
        assets::ui::textures::Slot_Ring_1.id,
    };
    item.textureId = iconCandidates.back();
    for (entt::id_type candidate : iconCandidates) {
      Texture2D tex = AssetLoadingSystem::GetTexture(candidate);
      if (tex.id > 0) {
        item.textureId = candidate;
        break;
      }
    }
  } else {
    registry.emplace<ColorComponent>(entity, BLUE); // 地面显示蓝色

    const std::array<entt::id_type, 2> iconCandidates = {
        "item_potion_mana"_hs,
        assets::ui::textures::Slot_Ring_2.id,
    };
    item.textureId = iconCandidates.back();
    for (entt::id_type candidate : iconCandidates) {
      Texture2D tex = AssetLoadingSystem::GetTexture(candidate);
      if (tex.id > 0) {
        item.textureId = candidate;
        break;
      }
    }
  }

  registry.emplace<ItemComponent>(entity, item);

  TryAttachWorldSprite(registry, entity, item.textureId);

  return entity;
}

} // namespace NoMoreDay
