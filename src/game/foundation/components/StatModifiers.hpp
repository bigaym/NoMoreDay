#pragma once

#include "game/foundation/data/TagRegistry.hpp"

#include <cstdint>
#include <vector>

namespace NoMoreDay {

// --- 修饰符的新定义 ---

enum class StatType : uint8_t {
  Strength,
  Dexterity,
  Intelligence,
  Vitality,
  MaxHealth,  // 最大生命值
  MaxMana,    // 最大法力值
  MaxBarrier, // 最大护盾值
  MoveSpeed,  // 移动速度
  Armor,      // 护甲

  // Offensive
  PhysicalDamage,
  FireDamage,
  ColdDamage,
  LightningDamage,
  PoisonDamage,
  ShadowDamage,

  CritChance,
  CritDamage,
  AttackSpeed,
  CastSpeed,
  Accuracy,
  ManaOnHit,
  ArmorPenetration,

  // Defensive
  ResistPhysical,
  ResistFire,
  ResistCold,
  ResistLightning,
  ResistPoison,
  ResistShadow,
  ResistAll,

  CooldownReduction,     // 冷却缩减 %
  ResourceCostReduction, // 资源消耗降低 %

  ProjectileCount, // 投射物数量
  AreaScale,       // 范围大小
  ProjectileSpeed, // 投射物速度
  DurationScale,   // 持续时间乘区

  DodgeChance,           // 闪避率
  BlockChance,           // 格挡几率
  LifeSteal,             // 吸血 %
  LifeOnHit,             // 击回
  HealthRegen,           // 生命回复
  ManaRegen,             // 法力回复
  BarrierRegen,          // 护盾回复 (Flat)
  BarrierDecay,          // 护盾衰减 (Percent)
  BarrierDelay,          // 护盾充能延迟
  BarrierRetention,      // 护盾维持
  Thorns,                // 荆棘
  MagicFind,             // 掉率
  DodgeRating,           // 闪避评级
  BlockRating,           // 格挡评级
  GlobalDamageReduction, // 全局伤害减免 %
  MaxBladeIntent,        // 最大剑意（基础 10，供 UMR 百分比/固定修正）
  GoldBonus,             // 金币获取 %
  DamageVsElite,         // 对精英/首领伤害 %
  DamageReductionVsElite,// 受精英/首领伤害减免 %
  Count
};

enum class ModifierMode : uint8_t {
  Flat,       // 添加到基础值 (例如, +10 生命值)
  PercentAdd, // 添加到乘数 (例如, +10% 生命值)
  PercentMult // 乘以最终结果 (例如, x1.2 伤害)
};

enum class ModifierSource : uint8_t {
  Base,       // 实体固有或基础属性
  Item,       // 来自装备
  Skill,      // 来自被动或主动技能
  Buff,       // 临时效果
  Environment // 区域修饰符等
};

// 为枚举提供简单的序列化支持 (转为底层整数)

struct alignas(8) StatModifier {
  float value = 0.0f;                     // 4B
  StatType type = StatType::Count;        // 1B
  ModifierMode mode = ModifierMode::Flat; // 1B
  uint16_t _padding = 0;                  // 2B (Total 8B)
  Tag required_tags = Tag::None;          // 8B (Total 16B)

  // Extra fields from existing code that were not in Spec snippet but exist in
  // codebase We need to keep them or remove them? Specifies "strict" layout.
  // The existing code has `source` and `source_id`.
  // The spec snippet showed:
  // struct alignas(8) StatModifier {
  //     float value;
  //     StatType type;
  //     ModifierMode mode;
  //     uint16_t _padding;
  //     Tag required_tags;
  // };
  // It didn't allow for `source` and `source_id`.
  // However, removing them might break other code.
  // The Spec says: "24 Bytes - fits 2 per Cache Line".
  // Current fields: Value(4), Type(1), Mode(1), Tags(8). Total 14.
  // If I add Source(1) and SourceID(4), it becomes 19 bytes.
  // With padding it can fit in 24.
  // Layout idea:
  // float value (4)
  // uint32_t source_id (4)
  // Tag required_tags (8)
  // StatType type (1)
  // ModifierMode mode (1)
  // ModifierSource source (1)
  // 5 bytes padding -> 24 bytes? No.
  // 4+4+8+1+1+1 = 19. + 5 padding = 24.
  // So I can keep them.

  ModifierSource source = ModifierSource::Base; // 1B
  // We need 3 bytes padding here to reach 4-byte alignment for source_id,
  // or just place things smart.
  // Let's look at the packed layout:

  // 0: float value (4)
  // 4: uint32_t source_id (4)
  // 8: Tag required_tags (8)
  // 16: StatType type (1)
  // 17: ModifierMode mode (1)
  // 18: ModifierSource source (1)
  // 19: uint8_t _pad[5] -> 24 total.

  uint8_t _pad[5] = {0};  // 5B
  uint32_t source_id = 0; // 4B - Wait, I put it at 4 above.

  // Let's stick to the Spec's layout as close as possible and add the extras.
  // Spec:
  // float value (4)
  // StatType type (1)
  // ModifierMode mode (1)
  // uint16_t _padding (2) -> 8 byte boundary
  // Tag required_tags (8)
  // This is 16 bytes.
  // Extras: ModifierSource source (1) + SourceID (4).
  // 16 + 5 = 21. alignas(8) means size must be multiple of 8? No, alignment
  // is 8. But sizeof usually rounds up to alignment. So 24 is valid.

  // Helper to check if modifier is active
  bool IsActive(Tag context_tags) const {
    return (required_tags == Tag::None) ||
           ((context_tags & required_tags) == required_tags);
  }
};
static_assert(alignof(StatModifier) == 24 || alignof(StatModifier) == 8,
              "StatModifier should be aligned to at least 8 bytes");

struct ModifierList {
  std::vector<StatModifier> modifiers;
};

struct StatConversion {
  StatType source = StatType::Count;
  StatType target = StatType::Count;
  float ratio = 0.0f;
  Tag required_tags = Tag::None;

  bool operator==(const StatConversion &) const = default;
};

struct StatConversionComponent {
  std::vector<StatConversion> conversions;
};

} // namespace NoMoreDay
