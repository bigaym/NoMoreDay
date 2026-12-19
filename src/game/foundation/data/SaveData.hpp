#pragma once
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/serialization/CommonSerialization.hpp"
#include "game/foundation/serialization/ProgressionSerialization.hpp"
#include "game/foundation/serialization/SkillProfileSerialization.hpp"
#include "game/foundation/serialization/BladeMasterySerialization.hpp"
#include "game/foundation/serialization/StatsSerialization.hpp"
#include "game/foundation/components/TriggerSourceKind.hpp"
#include "game/foundation/data/SkillContract.hpp"
#include "game/foundation/data/PlayerCombatHistory.hpp"
#include <algorithm>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>
#include <optional>

namespace NoMoreDay {

// 当前角色存档结构版本：保持 4；新字段以可选 JSON 键扩展，不升级版本。
inline constexpr uint32_t CURRENT_CHARACTER_SAVE_VERSION = 4;

/**
 * @brief Metadata for the save file, used for the Load Game menu.
 */
struct SaveHeader {
  std::string name;
  std::string characterClass;
  int level = 1;
  int64_t playtime = 0;
  int64_t timestamp = 0;
  uint32_t version = CURRENT_CHARACTER_SAVE_VERSION;

  NLOHMANN_DEFINE_TYPE_INTRUSIVE(SaveHeader, name, characterClass, level,
                                 playtime, timestamp, version)
};

struct TriggerCooldownSaveData {
  uint32_t node_id = 0;
  float remaining = 0.0f;
  NLOHMANN_DEFINE_TYPE_INTRUSIVE(TriggerCooldownSaveData, node_id, remaining)
};

// 持久化长冷却条目；key 为 (source_kind, source_id, entry_id)。
struct PersistentCooldownSaveData {
  TriggerSourceKind source_kind = TriggerSourceKind::None;
  uint32_t source_id = 0;
  uint32_t entry_id = 0;
  float remaining = 0.0f;
  NLOHMANN_DEFINE_TYPE_INTRUSIVE(PersistentCooldownSaveData, source_kind,
                                 source_id, entry_id, remaining)
};

// 限时状态技能条目；常驻状态不进入该 DTO。
struct TimedSkillStatusSaveData {
  uint32_t status_skill_id = 0;
  TriggerSourceKind source_kind = TriggerSourceKind::None;
  uint32_t source_id = 0;
  int16_t stacks = 0;
  float duration = 0.0f;
  float remaining = 0.0f;
  NLOHMANN_DEFINE_TYPE_INTRUSIVE(TimedSkillStatusSaveData, status_skill_id,
                                 source_kind, source_id, stacks, duration,
                                 remaining)
};

struct SkillContractRuntimeSkillSaveData {
  uint32_t skill_id = 0;
  uint32_t active_transmuter_node = 0;
  std::vector<TriggerCooldownSaveData> trigger_cooldowns;
  NLOHMANN_DEFINE_TYPE_INTRUSIVE(SkillContractRuntimeSkillSaveData, skill_id,
                                 active_transmuter_node, trigger_cooldowns)
};

struct SkillContractRuntimeSaveData {
  uint32_t version = kSkillContractRuntimeVersion;
  std::vector<SkillContractRuntimeSkillSaveData> skills;
  NLOHMANN_DEFINE_TYPE_INTRUSIVE(SkillContractRuntimeSaveData, version, skills)
};

/**
 * @brief Root DTO for character persistence (progression data).
 */
struct CharacterSaveData {
  SaveHeader header;

  // Core Components
  PrimaryStats primaryStats;
  Position position;
  std::string mapId = "Town_01";

  // Progression Systems
  ActiveSkillsComponent skills;
  SkillContractRuntimeSaveData skill_contract_runtime;
  // 旧 v4 存档缺少以下字段时默认解析为空向量。
  std::vector<PersistentCooldownSaveData> persistent_cooldowns;
  std::vector<TimedSkillStatusSaveData> timed_skill_statuses;
  // 已解锁的拓展主动技能（1000..1999）；v4 可选 JSON 字段，旧档缺省为空。
  std::vector<uint32_t> unlocked_aux_skills;
  AstrolabeComponent astrolabe;
  PlayerCombatHistory combatHistory;
  std::optional<BladeMasteryComponent> blade_mastery;
  std::optional<BladeResourceComponent> blade_resource;
  std::optional<BladeSignatureSkillComponent> blade_signature_skill;

  // Note: QuestState and other world variables should be added here in the
  // future.
};

// JSON serialization for the root DTO
// 写出前过滤非法 ID、排序去重，避免等价集合产生不同存档字节。
inline std::vector<uint32_t>
SortedUniqueUnlockedAuxSkillIds(const std::vector<uint32_t> &ids) {
  std::vector<uint32_t> normalized;
  normalized.reserve(ids.size());
  for (const uint32_t id : ids) {
    if (IsAuxActiveSkillId(id)) {
      normalized.push_back(id);
    }
  }
  std::sort(normalized.begin(), normalized.end());
  normalized.erase(std::unique(normalized.begin(), normalized.end()),
                   normalized.end());
  return normalized;
}

inline void to_json(nlohmann::json& j, const CharacterSaveData& p) {
    j = nlohmann::json{
        {"header", p.header},
        {"primaryStats", p.primaryStats},
        {"position", p.position},
        {"mapId", p.mapId},
        {"skills", p.skills},
        {"skill_contract_runtime", p.skill_contract_runtime},
        {"persistent_cooldowns", p.persistent_cooldowns},
        {"timed_skill_statuses", p.timed_skill_statuses},
        {"unlocked_aux_skills", SortedUniqueUnlockedAuxSkillIds(p.unlocked_aux_skills)},
        {"astrolabe", p.astrolabe},
        {"combatHistory", p.combatHistory}
    };
    if (p.blade_mastery.has_value()) {
        j["blade_mastery"] = p.blade_mastery.value();
    }
    if (p.blade_resource.has_value()) {
        j["blade_resource"] = p.blade_resource.value();
    }
    if (p.blade_signature_skill.has_value()) {
        j["blade_signature_skill"] = p.blade_signature_skill.value();
    }
}

inline void from_json(const nlohmann::json& j, CharacterSaveData& p) {
    j.at("header").get_to(p.header);
    j.at("primaryStats").get_to(p.primaryStats);
    j.at("position").get_to(p.position);
    j.at("mapId").get_to(p.mapId);

    j.at("skills").get_to(p.skills);
    if (j.contains("skill_contract_runtime")) {
        j.at("skill_contract_runtime").get_to(p.skill_contract_runtime);
    }
    if (j.contains("persistent_cooldowns")) {
        j.at("persistent_cooldowns").get_to(p.persistent_cooldowns);
    } else {
        p.persistent_cooldowns.clear();
    }
    if (j.contains("timed_skill_statuses")) {
        j.at("timed_skill_statuses").get_to(p.timed_skill_statuses);
    } else {
        p.timed_skill_statuses.clear();
    }
    if (j.contains("unlocked_aux_skills")) {
        p.unlocked_aux_skills = SortedUniqueUnlockedAuxSkillIds(
            j.at("unlocked_aux_skills").get<std::vector<uint32_t>>());
    } else {
        p.unlocked_aux_skills.clear();
    }
    j.at("astrolabe").get_to(p.astrolabe);
    j.at("combatHistory").get_to(p.combatHistory);
    if (j.contains("blade_mastery")) {
        p.blade_mastery = j.at("blade_mastery").get<BladeMasteryComponent>();
    }
    if (j.contains("blade_resource")) {
        p.blade_resource = j.at("blade_resource").get<BladeResourceComponent>();
    }
    if (j.contains("blade_signature_skill")) {
        p.blade_signature_skill =
            j.at("blade_signature_skill").get<BladeSignatureSkillComponent>();
    }
}

} // namespace NoMoreDay
