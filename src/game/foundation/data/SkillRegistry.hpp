#pragma once
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/data/SkillContract.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace NoMoreDay {

struct SkillTreeDefinition;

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
  SkillRegistry();
  ~SkillRegistry();

  static SkillRegistry &Get();

  void LoadFromJson(const std::string &path);
  // 合并加载辅助技能（仅接受 1000..2999），失败时不做部分写入。
  bool LoadAuxSkillsFromJson(const std::string &path);
  // 确定性 FNV-1a 字符串哈希，用于加载期预计算 vfx_id_hash。
  [[nodiscard]] static uint32_t ComputeVfxIdHash(std::string_view vfx_id);

  // 技能域权威谓词（Stage 1）。UI 过滤、槽位装配与命令层校验必须共用同一口径，
  // 禁止各自重复手写 ID 区间判断而导致规则漂移。
  // 派生技能（由主技能拆分出的子技）区间为 2000..2999，不独立占用任何槽位。
  [[nodiscard]] static bool IsDerivedSubSkill(uint32_t skill_id) noexcept;
  // 可装备主动技：1..99 剑修专精技与 1000..1999 通用主动技。
  [[nodiscard]] static bool
  IsEquipableActiveSkill(const SkillData &skill) noexcept;
  // 专精槽允许 1..99 与 1000..1999（保留 BakeDataDriven 的 bonus_levels 加成），
  // 显式拦截 2000..2999 派生子技。
  [[nodiscard]] static bool
  CanAssignToSpecializationSlot(const SkillData &skill) noexcept;
  // 是否拥有专属天赋树：硬编码行为技能且注册了对应技能树。数据驱动技能
  // （1000..1999）只享受专精槽等级加成，没有可渲染的天赋树。
  [[nodiscard]] static bool HasSpecializationTree(uint32_t skill_id) noexcept;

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
  void RegisterSkillTree(const SkillTreeDefinition &tree);

private:
  struct SkillTreeStorage;
  std::unique_ptr<SkillTreeStorage> skill_tree_storage_;
  std::unordered_map<uint32_t, SkillData> skills_;
  std::unordered_map<uint32_t, SkillContractDefinition> skill_contracts_;
  std::filesystem::path loaded_skills_path_;
  std::string last_error_;
};

} // namespace NoMoreDay
