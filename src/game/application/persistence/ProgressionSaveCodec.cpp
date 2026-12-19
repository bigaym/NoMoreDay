#include "game/application/persistence/ProgressionSaveCodec.hpp"

namespace NoMoreDay {

nlohmann::json ProgressionSaveCodec::BuildProgressionJson(const CharacterSaveData &charData) {
  nlohmann::json progJson = {
      {"header", charData.header},
      {"primaryStats", charData.primaryStats},
      {"position", charData.position},
      {"mapId", charData.mapId},
      {"skills", charData.skills},
      {"skill_contract_runtime", charData.skill_contract_runtime},
      {"astrolabe", charData.astrolabe},
      {"combatHistory", charData.combatHistory},
      {"persistent_cooldowns", charData.persistent_cooldowns},
      {"timed_skill_statuses", charData.timed_skill_statuses},
      {"unlocked_aux_skills",
       SortedUniqueUnlockedAuxSkillIds(charData.unlocked_aux_skills)}
  };
  if (charData.blade_mastery.has_value()) {
    progJson["blade_mastery"] = charData.blade_mastery.value();
  }
  if (charData.blade_resource.has_value()) {
    progJson["blade_resource"] = charData.blade_resource.value();
  }
  if (charData.blade_signature_skill.has_value()) {
    progJson["blade_signature_skill"] = charData.blade_signature_skill.value();
  }
  return progJson;
}

CharacterSaveData ProgressionSaveCodec::ParseProgressionJson(const nlohmann::json &progJson) {
  CharacterSaveData charData;
  charData.header = progJson.value("header", SaveHeader{});
  charData.primaryStats = progJson.value("primaryStats", PrimaryStats{});
  charData.position = progJson.value("position", Position{});
  charData.mapId = progJson.value("mapId", std::string("Town_01"));
  charData.skills = progJson.value("skills", ActiveSkillsComponent{});
  charData.skill_contract_runtime = progJson.value("skill_contract_runtime", SkillContractRuntimeSaveData{});
  charData.astrolabe = progJson.value("astrolabe", AstrolabeComponent{});
  charData.combatHistory = progJson.value("combatHistory", PlayerCombatHistory{});
  if (progJson.contains("persistent_cooldowns")) {
    charData.persistent_cooldowns =
        progJson["persistent_cooldowns"].get<std::vector<PersistentCooldownSaveData>>();
  }
  if (progJson.contains("timed_skill_statuses")) {
    charData.timed_skill_statuses =
        progJson["timed_skill_statuses"].get<std::vector<TimedSkillStatusSaveData>>();
  }
  if (progJson.contains("unlocked_aux_skills")) {
    charData.unlocked_aux_skills = SortedUniqueUnlockedAuxSkillIds(
        progJson["unlocked_aux_skills"].get<std::vector<uint32_t>>());
  } else {
    charData.unlocked_aux_skills.clear();
  }
  if (progJson.contains("blade_mastery")) {
    charData.blade_mastery = progJson["blade_mastery"].get<BladeMasteryComponent>();
  }
  if (progJson.contains("blade_resource")) {
    charData.blade_resource = progJson["blade_resource"].get<BladeResourceComponent>();
  }
  if (progJson.contains("blade_signature_skill")) {
    charData.blade_signature_skill = progJson["blade_signature_skill"].get<BladeSignatureSkillComponent>();
  }
  return charData;
}

} // namespace NoMoreDay
