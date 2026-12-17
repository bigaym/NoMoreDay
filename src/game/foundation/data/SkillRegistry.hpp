#pragma once
#include "game/foundation/components/SkillDefs.hpp"
#include "game/foundation/data/SkillContract.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace NoMoreDay {

struct SkillData {
  uint32_t id;
  std::string name_key;
  std::string desc_key;
  float mana_cost;
  float cooldown;
  Tag tags = Tag::None;
  float base_damage;
  float weapon_damage_mult;
  float added_damage_effectiveness = 1.0f;
  int max_charges = 1;
  uint32_t icon_id = 0;
  SkillExecutionMode execution_mode = SkillExecutionMode::HardcodedBehavior;
  DataDrivenSkillProfile data_driven_profile{};

  std::unordered_map<std::string, float> params;

  float GetParam(const std::string &key, float default_val = 0.0f) const {
    auto it = params.find(key);
    if (it != params.end())
      return it->second;
    return default_val;
  }
};

class SkillRegistry {
public:
  static SkillRegistry &Get();

  void LoadFromJson(const std::string &path);
  // 合并加载辅助技能（仅接受 1000..2999），失败时不做部分写入。
  bool LoadAuxSkillsFromJson(const std::string &path);
  // 确定性 FNV-1a 字符串哈希，用于加载期预计算 vfx_id_hash。
  [[nodiscard]] static uint32_t ComputeVfxIdHash(std::string_view vfx_id);
  const SkillData *GetSkill(uint32_t id) const;
  const SkillTreeDefinition *GetSkillTree(uint32_t skill_id) const;
  SkillTreeDefinition *GetMutableSkillTree(uint32_t skill_id);
  const SkillContractDefinition *GetSkillContractDefinition(
      uint32_t skill_id) const;
  const SkillContract *GetSkillContract(uint32_t skill_id) const;
  const NodeContractData *GetNodeContract(uint32_t skill_id,
                                          uint32_t node_id) const;
  bool ValidateSkillContract(uint32_t skill_id,
                             std::string *error = nullptr) const;
  bool SaveSkillTreeLayout(uint32_t skill_id);
  const std::unordered_map<uint32_t, SkillData> &GetAllSkills() const {
    return skills_;
  }
  // 最近一次 aux 技能表加载失败原因（成功时为空），供启动日志与诊断使用。
  [[nodiscard]] const std::string &LastError() const noexcept {
    return last_error_;
  }

  void RegisterSkill(const SkillData &data) { skills_[data.id] = data; }
  void RegisterSkillTree(const SkillTreeDefinition &tree) {
    skill_trees_[tree.skill_id] = tree;
  }

private:
  SkillRegistry() = default;
  std::unordered_map<uint32_t, SkillData> skills_;
  std::unordered_map<uint32_t, SkillTreeDefinition> skill_trees_;
  std::unordered_map<uint32_t, SkillContractDefinition> skill_contracts_;
  std::filesystem::path loaded_skills_path_;
  std::string last_error_;
};

} // namespace NoMoreDay
