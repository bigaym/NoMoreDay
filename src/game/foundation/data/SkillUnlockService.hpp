#pragma once
#include "game/foundation/components/AuxSkillUnlockComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace NoMoreDay {

// 拓展主动技能（1000..1999）解锁服务。
// 解锁有两个来源：持久解锁（训练师购买/卷轴/读档，写存档）与装备临时授予
// （穿脱装备后按当前装备重算）。对外查询与 UI 快照读二者并集。
class SkillUnlockService {
public:
  [[nodiscard]] static bool IsValidAuxSkillId(uint32_t skill_id) {
    return IsAuxActiveSkillId(skill_id);
  }

  // 过滤非法 ID、排序并去重；返回值可直接写入组件或存档。
  [[nodiscard]] static std::vector<uint32_t>
  NormalizeUnlockedAuxSkillIds(const std::vector<uint32_t> &skill_ids) {
    std::vector<uint32_t> normalized;
    normalized.reserve(skill_ids.size());
    for (const uint32_t skill_id : skill_ids) {
      if (IsValidAuxSkillId(skill_id)) {
        normalized.push_back(skill_id);
      }
    }
    std::sort(normalized.begin(), normalized.end());
    normalized.erase(std::unique(normalized.begin(), normalized.end()),
                     normalized.end());
    return normalized;
  }

  // 装备侧临时授予（等价于“该技能当前被装备提供”）；返回集合是否发生变化。
  // 持久解锁不受影响：购买/卷轴解锁只能用 GrantPersistentAuxSkill。
  static bool GrantAuxSkill(entt::registry &registry, entt::entity entity,
                            uint32_t skill_id) {
    if (!registry.valid(entity) || !IsValidAuxSkillId(skill_id)) {
      return false;
    }
    auto &unlocks = registry.get_or_emplace<AuxSkillUnlockComponent>(entity);
    if (!InsertSorted(unlocks.equipment_granted, skill_id)) {
      return false;
    }
    RefreshUnion(unlocks);
    return true;
  }

  // 回收装备侧临时授予；返回集合是否发生变化。
  static bool RevokeAuxSkill(entt::registry &registry, entt::entity entity,
                             uint32_t skill_id) {
    if (!registry.valid(entity)) {
      return false;
    }
    auto *unlocks = registry.try_get<AuxSkillUnlockComponent>(entity);
    if (unlocks == nullptr) {
      return false;
    }
    if (!EraseSorted(unlocks->equipment_granted, skill_id)) {
      return false;
    }
    RefreshUnion(*unlocks);
    return true;
  }

  // 持久解锁（训练师购买、卷轴使用）；返回集合是否发生变化。
  static bool GrantPersistentAuxSkill(entt::registry &registry,
                                      entt::entity entity, uint32_t skill_id) {
    if (!registry.valid(entity) || !IsValidAuxSkillId(skill_id)) {
      return false;
    }
    auto &unlocks = registry.get_or_emplace<AuxSkillUnlockComponent>(entity);
    if (!InsertSorted(unlocks.persistent_unlocked, skill_id)) {
      return false;
    }
    RefreshUnion(unlocks);
    unlocks.persistent_dirty = true;
    return true;
  }

  // 撤销持久解锁（调试/重置用）；返回集合是否发生变化。
  static bool RevokePersistentAuxSkill(entt::registry &registry,
                                       entt::entity entity, uint32_t skill_id) {
    if (!registry.valid(entity)) {
      return false;
    }
    auto *unlocks = registry.try_get<AuxSkillUnlockComponent>(entity);
    if (unlocks == nullptr) {
      return false;
    }
    if (!EraseSorted(unlocks->persistent_unlocked, skill_id)) {
      return false;
    }
    RefreshUnion(*unlocks);
    unlocks->persistent_dirty = true;
    return true;
  }

  // 玩家可用技能 = 持久解锁 ∪ 装备授予。
  [[nodiscard]] static bool HasAuxSkill(const entt::registry &registry,
                                        entt::entity entity,
                                        uint32_t skill_id) {
    const auto *unlocks =
        registry.try_get<AuxSkillUnlockComponent>(entity);
    if (unlocks == nullptr) {
      return false;
    }
    const auto &ids = unlocks->unlocked_skill_ids;
    return std::binary_search(ids.begin(), ids.end(), skill_id);
  }

  // 仅查询持久解锁，用于商店“已拥有”判定与重复卷轴折金。
  [[nodiscard]] static bool HasPersistentAuxSkill(const entt::registry &registry,
                                                 entt::entity entity,
                                                 uint32_t skill_id) {
    const auto *unlocks =
        registry.try_get<AuxSkillUnlockComponent>(entity);
    if (unlocks == nullptr) {
      return false;
    }
    const auto &ids = unlocks->persistent_unlocked;
    return std::binary_search(ids.begin(), ids.end(), skill_id);
  }

  [[nodiscard]] static const std::vector<uint32_t> *
  GetUnlockedAuxSkills(const entt::registry &registry, entt::entity entity) {
    const auto *unlocks =
        registry.try_get<AuxSkillUnlockComponent>(entity);
    return unlocks == nullptr ? nullptr : &unlocks->unlocked_skill_ids;
  }

  // 存档写出与读档注入使用；只暴露持久集合。
  [[nodiscard]] static const std::vector<uint32_t> *
  GetPersistentUnlockedAuxSkills(const entt::registry &registry,
                                 entt::entity entity) {
    const auto *unlocks =
        registry.try_get<AuxSkillUnlockComponent>(entity);
    return unlocks == nullptr ? nullptr : &unlocks->persistent_unlocked;
  }

  // 临时注入（等价于“这些技能由外部条件授予”）：只改装备授予部分，
  // 随下一次 RebuildFromEquipment 失效，符合旧版覆盖式注入的既有语义。
  static void SetUnlockedAuxSkills(entt::registry &registry,
                                   entt::entity entity,
                                   const std::vector<uint32_t> &skill_ids) {
    if (!registry.valid(entity)) {
      return;
    }
    auto &unlocks = registry.get_or_emplace<AuxSkillUnlockComponent>(entity);
    unlocks.equipment_granted = NormalizeUnlockedAuxSkillIds(skill_ids);
    RefreshUnion(unlocks);
  }

  // 读档注入持久集合：替换购买/卷轴解锁结果，装备授予保持不变。
  static void SetPersistentUnlockedAuxSkills(
      entt::registry &registry, entt::entity entity,
      const std::vector<uint32_t> &skill_ids) {
    if (!registry.valid(entity)) {
      return;
    }
    auto &unlocks = registry.get_or_emplace<AuxSkillUnlockComponent>(entity);
    unlocks.persistent_unlocked = NormalizeUnlockedAuxSkillIds(skill_ids);
    RefreshUnion(unlocks);
    unlocks.persistent_dirty = false;
  }

  // 训练木桩试用的临时授予：只改 trial_unlocked，不触碰持久集合与 dirty 标记。
  // 返回并集是否发生变化。
  static bool SetTrialAuxSkills(entt::registry &registry, entt::entity entity,
                                const std::vector<uint32_t> &skill_ids) {
    if (!registry.valid(entity)) {
      return false;
    }
    auto &unlocks = registry.get_or_emplace<AuxSkillUnlockComponent>(entity);
    std::vector<uint32_t> normalized = NormalizeUnlockedAuxSkillIds(skill_ids);
    if (unlocks.trial_unlocked == normalized) {
      return false;
    }
    unlocks.trial_unlocked = std::move(normalized);
    RefreshUnion(unlocks);
    return true;
  }

  // 清空试用授予（离开试用区、死亡、切图）。
  static void ClearTrialAuxSkills(entt::registry &registry,
                                  entt::entity entity) {
    auto *unlocks = registry.try_get<AuxSkillUnlockComponent>(entity);
    if (unlocks == nullptr || unlocks->trial_unlocked.empty()) {
      return;
    }
    unlocks->trial_unlocked.clear();
    RefreshUnion(*unlocks);
  }

  [[nodiscard]] static bool HasTrialAuxSkill(const entt::registry &registry,
                                             entt::entity entity,
                                             uint32_t skill_id) {
    const auto *unlocks =
        registry.try_get<AuxSkillUnlockComponent>(entity);
    if (unlocks == nullptr) {
      return false;
    }
    const auto &ids = unlocks->trial_unlocked;
    return std::binary_search(ids.begin(), ids.end(), skill_id);
  }

  // 供试用服务还原组件快照后重算并集。
  static void RefreshUnionForEntity(entt::registry &registry,
                                    entt::entity entity) {
    auto *unlocks = registry.try_get<AuxSkillUnlockComponent>(entity);
    if (unlocks != nullptr) {
      RefreshUnion(*unlocks);
    }
  }

  // 存档写出后清除 dirty 标记（持久集合已落盘）。
  static void MarkPersistentClean(entt::registry &registry,
                                  entt::entity entity) {
    auto *unlocks = registry.try_get<AuxSkillUnlockComponent>(entity);
    if (unlocks != nullptr) {
      unlocks->persistent_dirty = false;
    }
  }

  [[nodiscard]] static bool IsPersistentDirty(const entt::registry &registry,
                                              entt::entity entity) {
    const auto *unlocks = registry.try_get<AuxSkillUnlockComponent>(entity);
    return unlocks != nullptr && unlocks->persistent_dirty;
  }

  // 按当前装备重算临时授予，再与持久解锁取并集（穿戴、卸下、读档后调用）。
  // 返回并集或装备授予是否发生变化；绝不清除购买/卷轴解锁。
  static bool RebuildFromEquipment(entt::registry &registry,
                                   entt::entity entity) {
    if (!registry.valid(entity)) {
      return false;
    }
    std::vector<uint32_t> granted = CollectEquippedGrantedSkills(registry, entity);
    auto *unlocks = registry.try_get<AuxSkillUnlockComponent>(entity);
    if (unlocks != nullptr) {
      const std::vector<uint32_t> merged = MergeUnion(
          unlocks->persistent_unlocked, granted);
      if (unlocks->equipment_granted == granted &&
          unlocks->unlocked_skill_ids == merged) {
        return false;
      }
    }
    auto &target = registry.get_or_emplace<AuxSkillUnlockComponent>(entity);
    target.equipment_granted = std::move(granted);
    RefreshUnion(target);
    return true;
  }

  // 汇总装备固有词缀、显性词缀、符文效果与已激活套装词缀上的授予技能。
  [[nodiscard]] static std::vector<uint32_t>
  CollectEquippedGrantedSkills(const entt::registry &registry,
                               entt::entity entity) {
    std::vector<uint32_t> granted;
    const auto *equipment = registry.try_get<EquipmentComponent>(entity);
    if (equipment == nullptr) {
      return granted;
    }

    struct SetCountTrack {
      uint32_t setNameHash = 0;
      int count = 0;
      const std::vector<SetBonus> *bonuses = nullptr;
    };
    std::array<SetCountTrack, 16> sets{};
    uint32_t setCount = 0;

    for (const entt::entity itemEntity : equipment->slots) {
      if (!registry.valid(itemEntity) ||
          !registry.all_of<ItemComponent>(itemEntity)) {
        continue;
      }
      const auto &item = registry.get<ItemComponent>(itemEntity);
      for (const auto &affix : item.implicits) {
        AppendAffixGrantedSkill(affix, granted);
      }
      for (const auto &affix : item.affixes) {
        AppendAffixGrantedSkill(affix, granted);
      }
      for (const entt::entity runeEntity : item.sockets) {
        if (!registry.valid(runeEntity) ||
            !registry.all_of<RuneComponent>(runeEntity)) {
          continue;
        }
        const auto &rune = registry.get<RuneComponent>(runeEntity);
        for (const auto &affix : SelectRuneEffects(item, rune)) {
          AppendAffixGrantedSkill(affix, granted);
        }
      }

      if (item.rarity == Rarity::Set && item.setNameHash != 0) {
        SetCountTrack *matched = nullptr;
        for (uint32_t i = 0; i < setCount; ++i) {
          if (sets[i].setNameHash == item.setNameHash) {
            matched = &sets[i];
            break;
          }
        }
        if (matched != nullptr) {
          ++matched->count;
        } else if (setCount < sets.size()) {
          SetCountTrack &track = sets[setCount++];
          track.setNameHash = item.setNameHash;
          track.count = 1;
          track.bonuses = &item.setBonuses;
        }
      }
    }

    for (uint32_t i = 0; i < setCount; ++i) {
      const auto &track = sets[i];
      if (track.bonuses == nullptr) {
        continue;
      }
      for (const auto &bonus : *track.bonuses) {
        if (track.count < bonus.requiredCount) {
          continue;
        }
        for (const auto &affix : bonus.bonuses) {
          AppendAffixGrantedSkill(affix, granted);
        }
      }
    }

    return NormalizeUnlockedAuxSkillIds(granted);
  }

  // 汇总单个物品（固有/显性词缀、符文效果、套装词缀定义）可能授予的主动技能，
  // 供卸装时判断哪些快捷栏槽位需要回收；是否仍被授予由 RebuildFromEquipment 复核。
  [[nodiscard]] static std::vector<uint32_t>
  CollectItemGrantedSkills(const entt::registry &registry,
                           entt::entity item_entity) {
    std::vector<uint32_t> granted;
    if (!registry.valid(item_entity) ||
        !registry.all_of<ItemComponent>(item_entity)) {
      return granted;
    }
    const auto &item = registry.get<ItemComponent>(item_entity);
    for (const auto &affix : item.implicits) {
      AppendAffixGrantedSkill(affix, granted);
    }
    for (const auto &affix : item.affixes) {
      AppendAffixGrantedSkill(affix, granted);
    }
    for (const entt::entity runeEntity : item.sockets) {
      if (!registry.valid(runeEntity) ||
          !registry.all_of<RuneComponent>(runeEntity)) {
        continue;
      }
      const auto &rune = registry.get<RuneComponent>(runeEntity);
      for (const auto &affix : SelectRuneEffects(item, rune)) {
        AppendAffixGrantedSkill(affix, granted);
      }
    }
    // 套装词缀是否真正生效取决于穿戴件数，这里先收集候选，最终由解锁集合过滤。
    for (const auto &setBonus : item.setBonuses) {
      for (const auto &affix : setBonus.bonuses) {
        AppendAffixGrantedSkill(affix, granted);
      }
    }
    return NormalizeUnlockedAuxSkillIds(granted);
  }

private:
  // 升序插入；已存在返回 false。
  static bool InsertSorted(std::vector<uint32_t> &ids, uint32_t id) {
    const auto it = std::lower_bound(ids.begin(), ids.end(), id);
    if (it != ids.end() && *it == id) {
      return false;
    }
    ids.insert(it, id);
    return true;
  }

  // 升序删除；不存在返回 false。
  static bool EraseSorted(std::vector<uint32_t> &ids, uint32_t id) {
    const auto it = std::lower_bound(ids.begin(), ids.end(), id);
    if (it == ids.end() || *it != id) {
      return false;
    }
    ids.erase(it);
    return true;
  }

  // 两个升序集合的并集（去重、升序）；输入允许未排序的持久集合。
  [[nodiscard]] static std::vector<uint32_t>
  MergeUnion(const std::vector<uint32_t> &persistent,
             const std::vector<uint32_t> &granted) {
    std::vector<uint32_t> merged;
    merged.reserve(persistent.size() + granted.size());
    merged.insert(merged.end(), persistent.begin(), persistent.end());
    merged.insert(merged.end(), granted.begin(), granted.end());
    return NormalizeUnlockedAuxSkillIds(merged);
  }

  // 重算并集缓存（三个向量都保持升序去重）。
  static void RefreshUnion(AuxSkillUnlockComponent &unlocks) {
    std::vector<uint32_t> merged = MergeUnion(
        unlocks.persistent_unlocked, unlocks.equipment_granted);
    unlocks.unlocked_skill_ids = MergeUnion(merged, unlocks.trial_unlocked);
  }

  static void AppendAffixGrantedSkill(const Affix &affix,
                                      std::vector<uint32_t> &out) {
    if (IsValidAuxSkillId(affix.granted_active_skill_id)) {
      out.push_back(affix.granted_active_skill_id);
    }
  }

  // 与 AttributePipeline 的同一口径选择符文效果列表。
  [[nodiscard]] static const std::vector<Affix> &
  SelectRuneEffects(const ItemComponent &item, const RuneComponent &rune) {
    if (item.type == ItemType::Weapon) {
      return rune.weaponEffects;
    }
    if (item.slot == EquipmentSlot::Neck ||
        item.slot == EquipmentSlot::Ring1 ||
        item.slot == EquipmentSlot::Ring2 ||
        item.slot == EquipmentSlot::Ring) {
      return rune.jewelryEffects;
    }
    return rune.armorEffects;
  }
};

} // namespace NoMoreDay
