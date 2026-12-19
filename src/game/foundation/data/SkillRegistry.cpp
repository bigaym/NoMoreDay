#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/contracts/AilmentContractTypes.hpp"
#include "game/foundation/data/BladeMasteryRegistry.hpp"
#include "game/foundation/data/StatusSkillIdsJson.hpp"
#include "game/foundation/serialization/SkillTreeSerialization.hpp"
#include "core/logging/Logger.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillTreeDefs.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"


namespace NoMoreDay {

using json = nlohmann::json;

struct SkillRegistry::SkillTreeStorage {
  std::unordered_map<uint32_t, SkillTreeDefinition> trees;
};

SkillRegistry::SkillRegistry()
    : skill_tree_storage_(std::make_unique<SkillTreeStorage>()) {}

SkillRegistry::~SkillRegistry() = default;

void SkillRegistry::RegisterSkillTree(const SkillTreeDefinition &tree) {
  skill_tree_storage_->trees[tree.skill_id] = tree;
}

namespace {

float RoundCoord(float value) {
  return std::round(value * 1000.0f) / 1000.0f;
}

bool UpdateTreeLayoutInFile(const std::filesystem::path &path, uint32_t skill_id,
                            const SkillTreeDefinition &tree) {
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    return false;
  }

  json doc;
  try {
    in >> doc;
  } catch (const std::exception &e) {
    LOG_ERROR("Failed to parse skill tree layout JSON {}: {}", path.string(),
              e.what());
    return false;
  }

  if (!doc.contains("skills") || !doc.at("skills").is_array()) {
    return false;
  }

  bool updated = false;
  for (auto &entry : doc.at("skills")) {
    const uint32_t entrySkillId =
        entry.value("skill_id", entry.value("id", 0u));
    if (entrySkillId != skill_id || !entry.contains("talent_tree") ||
        !entry.at("talent_tree").is_array()) {
      continue;
    }

    for (auto &nodeJson : entry.at("talent_tree")) {
      const uint32_t node_id = nodeJson.value("id", 0u);
      const auto nodeIt = tree.nodes.find(node_id);
      if (nodeIt == tree.nodes.end()) {
        continue;
      }

      const TalentNode &node = nodeIt->second;
      float relX = node.x;
      float relY = node.y;
      if (!node.prerequisites.empty()) {
        const uint32_t parentId = node.prerequisites.front().node_id;
        const auto parentIt = tree.nodes.find(parentId);
        if (parentIt != tree.nodes.end()) {
          relX -= parentIt->second.x;
          relY -= parentIt->second.y;
        }
      }

      nodeJson["x"] = RoundCoord(relX);
      nodeJson["y"] = RoundCoord(relY);
      updated = true;
    }
    break;
  }

  if (!updated) {
    return false;
  }

  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    LOG_ERROR("Failed to write skill tree layout JSON: {}", path.string());
    return false;
  }
  out << doc.dump(2);
  return true;
}

void ParseSkillContract(const json &contract_json,
                        SkillContractDefinition &def);

template <typename EnumT>
std::optional<EnumT> ParseEnumFromJson(const json &value,
                                       const std::unordered_map<std::string, EnumT> &map) {
  if (value.is_number_integer()) {
    const int raw = value.get<int>();
    if (raw >= 0 && raw <= std::numeric_limits<uint8_t>::max()) {
      return static_cast<EnumT>(raw);
    }
    return std::nullopt;
  }
  if (!value.is_string()) {
    return std::nullopt;
  }
  auto it = map.find(value.get<std::string>());
  if (it == map.end()) {
    return std::nullopt;
  }
  return it->second;
}

std::optional<SpecNodeRole> ParseSpecNodeRole(const json &value) {
  static const std::unordered_map<std::string, SpecNodeRole> kMap = {
      {"Passive", SpecNodeRole::Passive},
      {"Keystone", SpecNodeRole::Keystone},
      {"Trigger", SpecNodeRole::Trigger},
      {"Synergy", SpecNodeRole::Synergy},
      {"Transmuter", SpecNodeRole::Transmuter},
  };
  return ParseEnumFromJson(value, kMap);
}

std::optional<ResistModel> ParseResistModel(const json &value) {
  static const std::unordered_map<std::string, ResistModel> kMap = {
      {"None", ResistModel::None},
      {"TypeA_Penetration", ResistModel::TypeA_Penetration},
      {"TypeB_Shred", ResistModel::TypeB_Shred},
      {"TypeC_Exposure", ResistModel::TypeC_Exposure},
      {"TypeD_StatToPenetration", ResistModel::TypeD_StatToPenetration},
      {"TypeE_CapSuppression", ResistModel::TypeE_CapSuppression},
  };
  return ParseEnumFromJson(value, kMap);
}

std::optional<ScopePolicy> ParseScopePolicy(const json &value) {
  static const std::unordered_map<std::string, ScopePolicy> kMap = {
      {"SkillOnly", ScopePolicy::SkillOnly},
      {"GlobalWhileBuffActive", ScopePolicy::GlobalWhileBuffActive},
      {"GlobalAlways", ScopePolicy::GlobalAlways},
  };
  return ParseEnumFromJson(value, kMap);
}

std::optional<CostAffixPreset> ParseCostAffixPreset(const json &value) {
  static const std::unordered_map<std::string, CostAffixPreset> kMap = {
      {"None", CostAffixPreset::None},
      {"GlassCannonCrit", CostAffixPreset::GlassCannonCrit},
      {"HeavyMomentum", CostAffixPreset::HeavyMomentum},
  };
  return ParseEnumFromJson(value, kMap);
}

std::optional<TriggerWindow> ParseTriggerWindow(const json &value) {
  static const std::unordered_map<std::string, TriggerWindow> kMap = {
      {"None", TriggerWindow::None},
      {"PhantomTrance", TriggerWindow::PhantomTrance},
      {"DeathSeal", TriggerWindow::DeathSeal},
  };
  return ParseEnumFromJson(value, kMap);
}

uint8_t ClampToU8(int value, int fallback) {
  if (value < 0 || value > std::numeric_limits<uint8_t>::max()) {
    return static_cast<uint8_t>(fallback);
  }
  return static_cast<uint8_t>(value);
}

void ApplyPrerequisiteAnchoredLayout(SkillTreeDefinition &tree) {
  if (tree.nodes.empty()) {
    return;
  }

  std::unordered_map<uint32_t, std::pair<float, float>> local_offset;
  std::unordered_map<uint32_t, std::pair<float, float>> resolved_pos;
  std::unordered_map<uint32_t, uint8_t> state;

  for (const auto &[id, node] : tree.nodes) {
    local_offset[id] = {node.x, node.y};
    state[id] = 0;
  }

  std::function<std::pair<float, float>(uint32_t)> resolve_node =
      [&](uint32_t node_id) -> std::pair<float, float> {
    auto node_it = tree.nodes.find(node_id);
    if (node_it == tree.nodes.end()) {
      return {0.0f, 0.0f};
    }

    if (state[node_id] == 2) {
      return resolved_pos[node_id];
    }
    if (state[node_id] == 1) {
      // Cycle fallback: keep local offset to avoid deadlock.
      return local_offset[node_id];
    }

    state[node_id] = 1;
    const auto &node = node_it->second;
    const auto offset = local_offset[node_id];

    std::pair<float, float> anchor = {0.0f, 0.0f};
    if (!node.prerequisites.empty()) {
      const uint32_t first_pre = node.prerequisites.front().node_id;
      if (first_pre != 0 && tree.nodes.contains(first_pre)) {
        anchor = resolve_node(first_pre);
      }
    }

    const std::pair<float, float> absolute = {anchor.first + offset.first,
                                              anchor.second + offset.second};
    resolved_pos[node_id] = absolute;
    state[node_id] = 2;
    return absolute;
  };

  for (const auto &[id, node] : tree.nodes) {
    (void)node;
    resolve_node(id);
  }

  for (auto &[id, node] : tree.nodes) {
    const auto it = resolved_pos.find(id);
    if (it == resolved_pos.end()) {
      continue;
    }
    node.x = it->second.first;
    node.y = it->second.second;
  }
}

SkillContractDefinition BuildDefaultContract(
    const SkillData &data, const SkillTreeDefinition *tree) {
  SkillContractDefinition def;
  def.contract.skill_id = data.id;

  const size_t count = tree ? tree->nodes.size() : 0;
  const auto safe_count =
      static_cast<uint8_t>(std::min<size_t>(count, std::numeric_limits<uint8_t>::max()));
  def.contract.min_nodes = safe_count;
  def.contract.max_nodes = safe_count;
  def.contract.max_transmuters = 2;
  def.contract.max_triggers = 1;
  def.contract.has_sword_intent_node = false;
  def.contract.has_synergy_node = false;
  def.contract.transmuter_node_ids = {0u, 0u};

  if (!tree) {
    return def;
  }
  for (const auto &[node_id, node] : tree->nodes) {
    NodeContractData node_contract;
    node_contract.node_id = node_id;
    node_contract.role =
        (node.max_points == 1) ? SpecNodeRole::Keystone : SpecNodeRole::Passive;
    def.nodes[node_id] = node_contract;
  }
  return def;
}

void RegisterSkillTreeAndContract(
    const json &item, const std::unordered_map<uint32_t, SkillData> &skills,
    std::unordered_map<uint32_t, SkillTreeDefinition> &skill_trees,
    std::unordered_map<uint32_t, SkillContractDefinition> &skill_contracts) {
  const uint32_t skill_id = item.value("skill_id", item.value("id", 0u));
  auto skill_it = skills.find(skill_id);
  if (skill_it == skills.end()) {
    LOG_ERROR("Specialization entry references unknown skill_id {}", skill_id);
    return;
  }

  if (item.contains("talent_tree") && item.at("talent_tree").is_array()) {
    SkillTreeDefinition tree;
    tree.skill_id = skill_id;
    tree.mastery_id = data::ParseMasteryId(item.value("mastery_id", ""));
    for (const auto &node_item : item.at("talent_tree")) {
      TalentNode node = node_item.get<TalentNode>();
      tree.nodes[node.id] = std::move(node);
    }
    ApplyPrerequisiteAnchoredLayout(tree);
    skill_trees[skill_id] = std::move(tree);
  }

  const SkillTreeDefinition *tree_ptr = nullptr;
  if (auto tree_it = skill_trees.find(skill_id); tree_it != skill_trees.end()) {
    tree_ptr = &tree_it->second;
  }

  SkillContractDefinition contract_def =
      BuildDefaultContract(skill_it->second, tree_ptr);
  if (item.contains("skill_contract") && item.at("skill_contract").is_object()) {
    ParseSkillContract(item.at("skill_contract"), contract_def);
  }
  skill_contracts[skill_id] = std::move(contract_def);
}

std::optional<std::filesystem::path>
ResolveMasterySkillTreePath(const std::string &skills_path) {
  const std::filesystem::path base_path(skills_path);
  if (!base_path.has_parent_path()) {
    return std::nullopt;
  }

  const std::filesystem::path overlay_path =
      base_path.parent_path() / "mastery_skill_trees.json";
  if (!std::filesystem::exists(overlay_path)) {
    return std::nullopt;
  }
  return overlay_path;
}

size_t LoadMasterySkillTrees(
    const std::filesystem::path &path,
    const std::unordered_map<uint32_t, SkillData> &skills,
    std::unordered_map<uint32_t, SkillTreeDefinition> &skill_trees,
    std::unordered_map<uint32_t, SkillContractDefinition> &skill_contracts) {
  std::ifstream file(path);
  if (!file.is_open()) {
    LOG_ERROR("Failed to open mastery skill tree JSON: {}", path.string());
    return 0;
  }

  json j;
  try {
    file >> j;
  } catch (const std::exception &e) {
    LOG_ERROR("Failed to parse mastery skill tree JSON: {}", e.what());
    return 0;
  }

  if (!j.contains("skills") || !j.at("skills").is_array()) {
    LOG_ERROR("Mastery skill tree JSON missing skills array: {}", path.string());
    return 0;
  }

  size_t loaded_entries = 0;
  for (const auto &item : j.at("skills")) {
    RegisterSkillTreeAndContract(item, skills, skill_trees, skill_contracts);
    ++loaded_entries;
  }
  return loaded_entries;
}

void ParseContractNode(const json &node_json, SkillContractDefinition &def) {
  if (!node_json.contains("node_id")) {
    return;
  }
  const uint32_t node_id = node_json.at("node_id").get<uint32_t>();

  NodeContractData node = {};
  if (auto it = def.nodes.find(node_id); it != def.nodes.end()) {
    node = it->second;
  }
  node.node_id = node_id;

  if (node_json.contains("role")) {
    if (auto role = ParseSpecNodeRole(node_json.at("role"))) {
      node.role = *role;
    }
  }
  if (node_json.contains("resist_model")) {
    if (auto model = ParseResistModel(node_json.at("resist_model"))) {
      node.resist_model = *model;
    }
  }
  if (node_json.contains("scope_policy")) {
    if (auto scope = ParseScopePolicy(node_json.at("scope_policy"))) {
      node.scope_policy = *scope;
    }
  }
  node.affects_sword_intent =
      node_json.value("affects_sword_intent", node.affects_sword_intent);
  node.affects_sword_step =
      node_json.value("affects_sword_step", node.affects_sword_step);
  node.keystone_exclusion_group = ClampToU8(
      node_json.value("keystone_exclusion_group",
                      static_cast<int>(node.keystone_exclusion_group)),
      node.keystone_exclusion_group);
  if (node_json.contains("cost_affix")) {
    if (auto cost_affix = ParseCostAffixPreset(node_json.at("cost_affix"))) {
      node.cost_affix = *cost_affix;
    }
  }

  if (node_json.contains("trigger")) {
    const auto &trigger = node_json.at("trigger");
    node.trigger.trigger_skill_id =
        trigger.value("trigger_skill_id", node.trigger.trigger_skill_id);
    node.trigger.effectiveness =
        trigger.value("effectiveness", node.trigger.effectiveness);
    node.trigger.range_mult =
        trigger.value("range_mult", node.trigger.range_mult);
    node.trigger.internal_cooldown =
        trigger.value("internal_cooldown", node.trigger.internal_cooldown);
    node.trigger.base_chance =
        trigger.value("base_chance", node.trigger.base_chance);
    node.trigger.consumes_mana =
        trigger.value("consumes_mana", node.trigger.consumes_mana);
    node.trigger.requires_crit =
        trigger.value("requires_crit", node.trigger.requires_crit);
    node.trigger.requires_melee_hit =
        trigger.value("requires_melee_hit", node.trigger.requires_melee_hit);
    if (trigger.contains("required_window")) {
      if (auto window = ParseTriggerWindow(trigger.at("required_window"))) {
        node.trigger.required_window = *window;
      }
    }
  }

  def.nodes[node_id] = node;
}

void ParseSkillContract(const json &contract_json, SkillContractDefinition &def) {
  def.contract.skill_id = contract_json.value("skill_id", def.contract.skill_id);
  def.contract.min_nodes = ClampToU8(
      contract_json.value("min_nodes", static_cast<int>(def.contract.min_nodes)),
      def.contract.min_nodes);
  def.contract.max_nodes = ClampToU8(
      contract_json.value("max_nodes", static_cast<int>(def.contract.max_nodes)),
      def.contract.max_nodes);
  def.contract.max_transmuters = ClampToU8(
      contract_json.value("max_transmuters",
                          static_cast<int>(def.contract.max_transmuters)),
      def.contract.max_transmuters);
  def.contract.max_triggers = ClampToU8(
      contract_json.value("max_triggers",
                          static_cast<int>(def.contract.max_triggers)),
      def.contract.max_triggers);
  def.contract.has_sword_intent_node = contract_json.value(
      "has_sword_intent_node", def.contract.has_sword_intent_node);
  def.contract.has_synergy_node =
      contract_json.value("has_synergy_node", def.contract.has_synergy_node);

  if (contract_json.contains("transmuter_node_ids") &&
      contract_json.at("transmuter_node_ids").is_array()) {
    std::array<uint32_t, 2> ids = {0u, 0u};
    size_t idx = 0;
    for (const auto &id_json : contract_json.at("transmuter_node_ids")) {
      if (idx >= ids.size()) {
        break;
      }
      ids[idx++] = id_json.get<uint32_t>();
    }
    def.contract.transmuter_node_ids = ids;
  }

  if (contract_json.contains("nodes") && contract_json.at("nodes").is_array()) {
    for (const auto &node_json : contract_json.at("nodes")) {
      if (!node_json.is_object()) {
        continue;
      }
      ParseContractNode(node_json, def);
    }
  }
}

bool ValidateSkillContractInternal(const SkillContractDefinition &def,
                                   const SkillTreeDefinition *tree,
                                   std::string *error) {
  auto set_error = [&](const std::string &msg) {
    if (error) {
      *error = msg;
    }
  };

  if (!tree) {
    set_error("missing SkillTreeDefinition");
    return false;
  }

  const size_t node_count = tree->nodes.size();
  if (node_count < def.contract.min_nodes || node_count > def.contract.max_nodes) {
    std::ostringstream oss;
    oss << "node count out of range, got=" << node_count
        << " expected=[" << static_cast<int>(def.contract.min_nodes) << ","
        << static_cast<int>(def.contract.max_nodes) << "]";
    set_error(oss.str());
    return false;
  }

  uint32_t transmuter_count = 0;
  uint32_t trigger_count = 0;
  uint32_t synergy_count = 0;
  uint32_t sword_intent_count = 0;

  for (const auto &[node_id, node] : def.nodes) {
    if (!tree->nodes.contains(node_id)) {
      std::ostringstream oss;
      oss << "contract node_id not found in tree: " << node_id;
      set_error(oss.str());
      return false;
    }

    if (node.affects_sword_intent) {
      ++sword_intent_count;
    }

    switch (node.role) {
    case SpecNodeRole::Transmuter:
      ++transmuter_count;
      break;
    case SpecNodeRole::Trigger:
      ++trigger_count;
      break;
    case SpecNodeRole::Synergy:
      ++synergy_count;
      break;
    default:
      break;
    }
  }

  const bool has_transmuter_exclusion =
      !def.contract.transmuter_node_ids.empty() &&
      [&]() {
        for (uint32_t tid : def.contract.transmuter_node_ids) {
          if (tid != 0) {
            auto it = def.nodes.find(tid);
            if (it != def.nodes.end() && it->second.keystone_exclusion_group != 0) {
              return true;
            }
          }
        }
        return false;
      }();

  if (transmuter_count > def.contract.transmuter_node_ids.size() ||
      (!has_transmuter_exclusion && transmuter_count > def.contract.max_transmuters)) {
    std::ostringstream oss;
    oss << "transmuter overflow, got=" << transmuter_count
        << " max=" << static_cast<int>(def.contract.max_transmuters);
    set_error(oss.str());
    return false;
  }
  if (trigger_count > def.contract.max_triggers) {
    std::ostringstream oss;
    oss << "trigger overflow, got=" << trigger_count
        << " max=" << static_cast<int>(def.contract.max_triggers);
    set_error(oss.str());
    return false;
  }
  if (def.contract.has_synergy_node && synergy_count == 0) {
    set_error("missing required synergy node");
    return false;
  }
  if (def.contract.has_sword_intent_node && sword_intent_count == 0) {
    set_error("missing required sword intent node");
    return false;
  }
  for (const uint32_t transmuter_id : def.contract.transmuter_node_ids) {
    if (transmuter_id == 0) {
      continue;
    }
    auto it = def.nodes.find(transmuter_id);
    if (it == def.nodes.end() || it->second.role != SpecNodeRole::Transmuter) {
      std::ostringstream oss;
      oss << "transmuter_node_ids contains non-transmuter node: " << transmuter_id;
      set_error(oss.str());
      return false;
    }
  }

  return true;
}

bool ValidateBladeAscendantResistCoverage(
    const std::unordered_map<uint32_t, SkillContractDefinition> &contracts,
    std::string *error) {
  bool has_blade_ascendant = false;
  for (uint32_t id = 1; id <= 9; ++id) {
    if (contracts.contains(id)) {
      has_blade_ascendant = true;
      break;
    }
  }
  if (!has_blade_ascendant) {
    return true;
  }

  std::array<bool, 5> present = {false, false, false, false, false};
  for (uint32_t skill_id = 1; skill_id <= 9; ++skill_id) {
    auto it = contracts.find(skill_id);
    if (it == contracts.end()) {
      continue;
    }
    for (const auto &[_, node] : it->second.nodes) {
      switch (node.resist_model) {
      case ResistModel::TypeA_Penetration:
        present[0] = true;
        break;
      case ResistModel::TypeB_Shred:
        present[1] = true;
        break;
      case ResistModel::TypeC_Exposure:
        present[2] = true;
        break;
      case ResistModel::TypeD_StatToPenetration:
        present[3] = true;
        break;
      case ResistModel::TypeE_CapSuppression:
        present[4] = true;
        break;
      default:
        break;
      }
    }
  }
  for (size_t i = 0; i < present.size(); ++i) {
    if (!present[i]) {
      if (error) {
        *error = "missing at least one resist model bucket in skills 1-9";
      }
      return false;
    }
  }
  return true;
}

} // namespace

static Tag StringToTag(const std::string &str) {
  // First try exact match with lowercase IDs
  if (auto tag = TagFromString(str)) {
    return *tag;
  }

  // Fallback: Try converting to lowercase for case-insensitive match
  std::string lower = str;
  for (char &c : lower) {
    if (c >= 'A' && c <= 'Z')
      c += 32;
  }
  if (auto tag = TagFromString(lower)) {
    return *tag;
  }

  // Legacy capitalized names not in kTagInfoTable
  static const std::unordered_map<std::string, Tag> kLegacyTags = {
      {"DamageOverTime", Tag::DamageOverTime},
      {"Duration", Tag::DamageOverTime},
      {"SwordRiding", Tag::SwordRiding},
      {"sword_skill", Tag::SwordSkill}};

  auto it = kLegacyTags.find(str);
  if (it != kLegacyTags.end())
    return it->second;

  LOG_WARN("Unknown tag string: {}", str);
  return Tag::None;
}

SkillRegistry &SkillRegistry::Get() {
  static SkillRegistry instance;
  return instance;
}

void SkillRegistry::LoadFromJson(const std::string &path) {
  loaded_skills_path_ = std::filesystem::path(path);
  std::ifstream file(path);
  if (!file.is_open()) {
    LOG_ERROR("Failed to open skills JSON: {}", path);
    return;
  }

  json j;
  try {
    file >> j;
  } catch (const std::exception &e) {
    LOG_ERROR("Failed to parse skills JSON: {}", e.what());
    return;
  }

  skills_.clear();
  skill_tree_storage_->trees.clear();
  skill_contracts_.clear();
  for (const auto &item : j["skills"]) {
    SkillData data;
    data.id = item["id"];
    data.name_key = item.value("name_key", "");
    data.desc_key = item.value("desc_key", "");
    data.mana_cost = item.value("mana_cost", 0.0f);
    data.cooldown = item.value("cooldown", 0.0f);

    data.tags = Tag::None;
    if (item.contains("tags")) {
      for (const auto &tagStr : item["tags"]) {
        data.tags = data.tags | StringToTag(tagStr.get<std::string>());
      }
    }

    data.base_damage = item.value("base_damage", 0.0f);
    data.weapon_damage_mult = item.value("weapon_damage_mult", 1.0f);
    data.added_damage_effectiveness =
        item.value("added_damage_effectiveness", 1.0f);
    data.max_charges = item.value("charge_count", 1);
    data.icon_id = item.value("icon_id", 0);

    if (item.contains("params")) {
      for (auto &[key, val] : item["params"].items()) {
        if (val.is_number()) {
          data.params[key] = val.get<float>();
        }
      }
    }

    skills_[data.id] = data;

    RegisterSkillTreeAndContract(item, skills_, skill_tree_storage_->trees, skill_contracts_);
  }
  if (const auto mastery_path = ResolveMasterySkillTreePath(path)) {
    const size_t mastery_count = LoadMasterySkillTrees(
        *mastery_path, skills_, skill_tree_storage_->trees, skill_contracts_);
    LOG_INFO("Loaded {} mastery specialization trees from {}", mastery_count,
             mastery_path->string());
  }

  for (const auto &[skill_id, _] : skill_contracts_) {
    std::string validation_error;
    if (!ValidateSkillContract(skill_id, &validation_error)) {
      LOG_ERROR("Skill {} contract validation failed: {}", skill_id,
                validation_error);
    }
  }

  LOG_INFO("Loaded {} skills, {} trees and {} contracts from {}", skills_.size(),
           skill_tree_storage_->trees.size(), skill_contracts_.size(), path);
  std::string resist_error;
  if (!ValidateBladeAscendantResistCoverage(skill_contracts_, &resist_error)) {
    LOG_ERROR("Blade Ascendant resist contract validation failed: {}",
              resist_error);
  }
}

uint32_t SkillRegistry::ComputeVfxIdHash(const std::string_view vfx_id) {
  // FNV-1a 32 位：加载期一次性预计算，运行期只比较/传递整数哈希。
  uint32_t hash = 2166136261u;
  for (const unsigned char byte : vfx_id) {
    hash ^= byte;
    hash *= 16777619u;
  }
  return hash;
}

bool SkillRegistry::LoadAuxSkillsFromJson(const std::string &path) {
  last_error_.clear();
  std::ifstream file(path);
  if (!file.is_open()) {
    last_error_ = "failed to open aux skills JSON: " + path;
    LOG_ERROR("Failed to open aux skills JSON: {}", path);
    return false;
  }

  json root;
  try {
    file >> root;
  } catch (const std::exception &e) {
    last_error_ = std::string("failed to parse aux skills JSON: ") + e.what();
    LOG_ERROR("Failed to parse aux skills JSON {}: {}", path, e.what());
    return false;
  }

  try {
    if (!root.is_object()) {
      throw std::runtime_error("root must be an object");
    }
    const auto version_it = root.find("schema_version");
    if (version_it == root.end() ||
        !(version_it->is_number_integer() || version_it->is_number_unsigned())) {
      throw std::runtime_error("missing integer schema_version");
    }
    if (version_it->get<int64_t>() < 1) {
      throw std::runtime_error("schema_version must be >= 1");
    }
    if (!root.contains("skills") || !root["skills"].is_array()) {
      throw std::runtime_error("missing skills array");
    }

    auto normalize = [](std::string value) {
      std::string out;
      out.reserve(value.size());
      for (const char c : value) {
        if (c == '_' || c == '-' || c == ' ') {
          continue;
        }
        out.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(c))));
      }
      return out;
    };

    auto parse_execution_mode = [&](const json &item) {
      if (!item.contains("execution_mode") || item["execution_mode"].is_null()) {
        return SkillExecutionMode::HardcodedBehavior;
      }
      const json &value = item["execution_mode"];
      if (value.is_number_integer()) {
        const auto mode = value.get<int64_t>();
        if (mode == 0) {
          return SkillExecutionMode::HardcodedBehavior;
        }
        if (mode == 1) {
          return SkillExecutionMode::DataDriven;
        }
        throw std::runtime_error("invalid execution_mode value");
      }
      if (!value.is_string()) {
        throw std::runtime_error("execution_mode must be string or integer");
      }
      const std::string mode = normalize(value.get<std::string>());
      if (mode == "datadriven") {
        return SkillExecutionMode::DataDriven;
      }
      if (mode == "hardcodedbehavior" || mode == "hardcoded") {
        return SkillExecutionMode::HardcodedBehavior;
      }
      throw std::runtime_error("unknown execution_mode: " +
                               value.get<std::string>());
    };

    auto parse_delivery_kind = [&](const json &item, const json &delivery,
                                   const json &data_driven) {
      const json *value = nullptr;
      for (const json *object : {&delivery, &data_driven, &item}) {
        if (object->is_object() && object->contains("kind") &&
            !(*object)["kind"].is_null()) {
          value = &(*object)["kind"];
          break;
        }
      }
      if (value == nullptr) {
        return DataDrivenDeliveryKind::Nova;
      }
      if (value->is_number_integer()) {
        const auto kind = value->get<int64_t>();
        if (kind < 0 || kind > static_cast<int64_t>(DataDrivenDeliveryKind::Restore)) {
          throw std::runtime_error("delivery.kind out of range");
        }
        return static_cast<DataDrivenDeliveryKind>(kind);
      }
      if (!value->is_string()) {
        throw std::runtime_error("delivery.kind must be string or integer");
      }
      const std::string kind = normalize(value->get<std::string>());
      if (kind == "nova") {
        return DataDrivenDeliveryKind::Nova;
      }
      if (kind == "projectile") {
        return DataDrivenDeliveryKind::Projectile;
      }
      if (kind == "boomerang") {
        return DataDrivenDeliveryKind::Boomerang;
      }
      if (kind == "chain") {
        return DataDrivenDeliveryKind::Chain;
      }
      if (kind == "skyfall") {
        return DataDrivenDeliveryKind::Skyfall;
      }
      if (kind == "groundfield") {
        return DataDrivenDeliveryKind::GroundField;
      }
      if (kind == "orbit") {
        return DataDrivenDeliveryKind::Orbit;
      }
      if (kind == "beam") {
        return DataDrivenDeliveryKind::Beam;
      }
      if (kind == "selfstatus") {
        return DataDrivenDeliveryKind::SelfStatus;
      }
      if (kind == "restore") {
        return DataDrivenDeliveryKind::Restore;
      }
      throw std::runtime_error("unknown delivery.kind: " +
                               value->get<std::string>());
    };

    auto find_field = [](const json &item, const json &delivery,
                         const json &data_driven, const char *key) -> const json * {
      for (const json *object : {&delivery, &data_driven, &item}) {
        if (object->is_object() && object->contains(key) &&
            !(*object)[key].is_null()) {
          return &(*object)[key];
        }
      }
      return nullptr;
    };

    auto parse_ailment = [&](const json &item, const json &delivery,
                             const json &data_driven) {
      const json *value = find_field(item, delivery, data_driven, "ailment_type");
      if (value == nullptr) {
        value = find_field(item, delivery, data_driven, "ailment");
      }
      if (value == nullptr) {
        return uint8_t{0};
      }
      if (value->is_number_integer()) {
        const auto ailment = value->get<int64_t>();
        if (ailment < 0 ||
            ailment >= static_cast<int64_t>(AilmentType::Count)) {
          throw std::runtime_error("ailment out of range");
        }
        return static_cast<uint8_t>(ailment);
      }
      if (!value->is_string()) {
        throw std::runtime_error("ailment must be string or integer");
      }
      const std::string ailment = normalize(value->get<std::string>());
      static const std::unordered_map<std::string, AilmentType> kAilments = {
          {"none", AilmentType::None},     {"ignite", AilmentType::Ignite},
          {"chill", AilmentType::Chill},   {"freeze", AilmentType::Freeze},
          {"shock", AilmentType::Shock},   {"poison", AilmentType::Poison},
          {"bleed", AilmentType::Bleed},   {"stun", AilmentType::Stun},
          {"slow", AilmentType::Slow},     {"blind", AilmentType::Blind}};
      const auto it = kAilments.find(ailment);
      if (it == kAilments.end()) {
        throw std::runtime_error("unknown ailment: " +
                                 value->get<std::string>());
      }
      return static_cast<uint8_t>(it->second);
    };

    std::unordered_map<uint32_t, SkillData> parsed;
    for (const auto &item : root["skills"]) {
      if (!item.is_object()) {
        throw std::runtime_error("skill entry must be an object");
      }
      if (!item.contains("id") || !item["id"].is_number_integer()) {
        throw std::runtime_error("skill id missing or not integer");
      }
      const auto raw_id = item["id"].get<int64_t>();
      if (raw_id < 1000 || raw_id > 2999) {
        throw std::runtime_error("skill id out of aux range 1000..2999");
      }
      const uint32_t skill_id = static_cast<uint32_t>(raw_id);
      if (parsed.find(skill_id) != parsed.end() ||
          skills_.find(skill_id) != skills_.end()) {
        throw std::runtime_error("duplicate aux skill id " +
                                 std::to_string(skill_id));
      }

      json delivery = json::object();
      if (item.contains("delivery") && !item["delivery"].is_null()) {
        if (!item["delivery"].is_object()) {
          throw std::runtime_error("delivery must be an object");
        }
        delivery = item["delivery"];
      }
      json data_driven = json::object();
      if (item.contains("data_driven") && !item["data_driven"].is_null()) {
        if (!item["data_driven"].is_object()) {
          throw std::runtime_error("data_driven must be an object");
        }
        data_driven = item["data_driven"];
      }

      auto read_float = [&](const char *key, float default_value) {
        const json *value = find_field(item, delivery, data_driven, key);
        if (value == nullptr) {
          return default_value;
        }
        if (!value->is_number()) {
          throw std::runtime_error(std::string(key) + " must be number");
        }
        const float parsed = value->get<float>();
        if (!std::isfinite(parsed)) {
          throw std::runtime_error(std::string(key) + " must be finite");
        }
        return parsed;
      };
      auto read_int = [&](const char *key, int default_value,
                          int min_value = 0) {
        const json *value = find_field(item, delivery, data_driven, key);
        if (value == nullptr) {
          return default_value;
        }
        if (!(value->is_number_integer() || value->is_number_unsigned())) {
          throw std::runtime_error(std::string(key) + " must be integer");
        }
        const int64_t number = value->get<int64_t>();
        if (number < min_value ||
            number > static_cast<int64_t>(std::numeric_limits<int>::max())) {
          throw std::runtime_error(std::string(key) + " out of range");
        }
        return static_cast<int>(number);
      };
      auto read_u32 = [&](const char *key, uint32_t default_value) {
        const json *value = find_field(item, delivery, data_driven, key);
        if (value == nullptr) {
          return default_value;
        }
        if (!(value->is_number_integer() || value->is_number_unsigned())) {
          throw std::runtime_error(std::string(key) + " must be integer");
        }
        const auto number = value->get<int64_t>();
        if (number < 0 || number > static_cast<int64_t>(UINT32_MAX)) {
          throw std::runtime_error(std::string(key) + " out of range");
        }
        return static_cast<uint32_t>(number);
      };
      auto read_string = [&](const char *key, const std::string &default_value) {
        if (!item.contains(key) || item[key].is_null()) {
          return default_value;
        }
        if (!item[key].is_string()) {
          throw std::runtime_error(std::string(key) + " must be string");
        }
        return item[key].get<std::string>();
      };
      auto read_non_negative = [&](const char *key, float default_value) {
        const float parsed = read_float(key, default_value);
        if (parsed < 0.0f) {
          throw std::runtime_error(std::string(key) + " must be >= 0");
        }
        return parsed;
      };

      SkillData data;
      data.id = skill_id;
      data.name_key = read_string("name_key", "");
      data.desc_key = read_string("desc_key", "");
      data.mana_cost = read_non_negative("mana_cost", 0.0f);
      data.cooldown = read_non_negative("cooldown", 0.0f);
      data.tags = Tag::None;
      if (item.contains("tags")) {
        if (!item["tags"].is_array()) {
          throw std::runtime_error("tags must be an array");
        }
        for (const auto &tagStr : item["tags"]) {
          if (!tagStr.is_string()) {
            throw std::runtime_error("tag must be string");
          }
          data.tags = data.tags | StringToTag(tagStr.get<std::string>());
        }
      }
      data.base_damage = read_non_negative("base_damage", 0.0f);
      data.weapon_damage_mult = read_non_negative("weapon_damage_mult", 1.0f);
      data.added_damage_effectiveness =
          read_non_negative("added_damage_effectiveness", 1.0f);
      if (item.contains("max_charges") && !item["max_charges"].is_null()) {
        data.max_charges = read_int("max_charges", 1, 1);
      } else {
        data.max_charges = read_int("charge_count", 1, 1);
      }
      data.icon_id = read_u32("icon_id", 0u);
      data.execution_mode = parse_execution_mode(item);

      DataDrivenSkillProfile &profile = data.data_driven_profile;
      profile.delivery_kind = parse_delivery_kind(item, delivery, data_driven);
      profile.damage_mult = read_non_negative("damage_mult", profile.damage_mult);
      profile.flat_damage = read_non_negative("flat_damage", profile.flat_damage);
      profile.per_level_damage_mult = read_non_negative(
          "per_level_damage_mult", profile.per_level_damage_mult);
      profile.per_level_flat_damage = read_non_negative(
          "per_level_flat_damage", profile.per_level_flat_damage);
      profile.radius = read_non_negative("radius", profile.radius);
      profile.range = read_non_negative("range", profile.range);
      profile.count = read_int("count", profile.count);
      profile.spread_deg = read_non_negative("spread_deg", profile.spread_deg);
      profile.speed = read_non_negative("speed", profile.speed);
      profile.duration = read_non_negative("duration", profile.duration);
      profile.tick_interval =
          read_non_negative("tick_interval", profile.tick_interval);
      profile.delay = read_non_negative("delay", profile.delay);
      profile.hover_duration =
          read_non_negative("hover_duration", profile.hover_duration);
      profile.return_damage_mult =
          read_non_negative("return_damage_mult", profile.return_damage_mult);
      profile.pierce_count = read_int("pierce_count", profile.pierce_count);
      profile.wall_bounce_count =
          read_int("wall_bounce_count", profile.wall_bounce_count);
      profile.enemy_chain_bounce_count =
          read_int("enemy_chain_bounce_count", profile.enemy_chain_bounce_count);
      profile.chain_jumps = read_int("chain_jumps", profile.chain_jumps);
      profile.chain_range = read_non_negative("chain_range", profile.chain_range);
      profile.chain_falloff =
          read_non_negative("chain_falloff", profile.chain_falloff);
      profile.wave_count = read_int("wave_count", profile.wave_count);
      profile.wave_interval =
          read_non_negative("wave_interval", profile.wave_interval);
      profile.spread_radius =
          read_non_negative("spread_radius", profile.spread_radius);
      profile.orbit_radius =
          read_non_negative("orbit_radius", profile.orbit_radius);
      profile.angular_velocity =
          read_float("angular_velocity", profile.angular_velocity);
      profile.turn_rate = read_float("turn_rate", profile.turn_rate);

      profile.ailment_type = parse_ailment(item, delivery, data_driven);
      profile.ailment_stacks = read_int("ailment_stacks", profile.ailment_stacks);
      profile.ailment_duration =
          read_non_negative("ailment_duration", profile.ailment_duration);
      profile.apply_status_skill_id =
          read_u32("apply_status_skill_id", profile.apply_status_skill_id);
      if (profile.apply_status_skill_id != 0 &&
          (profile.apply_status_skill_id <
               SkillStatusComponent::kMinStatusSkillId ||
           profile.apply_status_skill_id >
               SkillStatusComponent::kMaxStatusSkillId)) {
        throw std::runtime_error("apply_status_skill_id out of [3000, 3999]");
      }
      profile.status_stacks = read_int("status_stacks", profile.status_stacks);
      profile.restore_hp_pct =
          read_non_negative("restore_hp_pct", profile.restore_hp_pct);
      if (profile.restore_hp_pct > 1.0f) {
        throw std::runtime_error("restore_hp_pct must be in [0, 1]");
      }
      profile.restore_mana_flat =
          read_non_negative("restore_mana_flat", profile.restore_mana_flat);
      profile.restore_barrier_flat =
          read_non_negative("restore_barrier_flat", profile.restore_barrier_flat);

      if (const json *vfx = find_field(item, delivery, data_driven, "vfx_id");
          vfx != nullptr) {
        if (!vfx->is_string()) {
          throw std::runtime_error("vfx_id must be string");
        }
        profile.vfx_id_hash = ComputeVfxIdHash(vfx->get<std::string>());
      } else {
        profile.vfx_id_hash =
            read_u32("vfx_id_hash", profile.vfx_id_hash);
      }
      profile.on_hit_skill_id =
          read_u32("on_hit_skill_id", profile.on_hit_skill_id);
      profile.on_arrive_skill_id =
          read_u32("on_arrive_skill_id", profile.on_arrive_skill_id);
      profile.on_expire_skill_id =
          read_u32("on_expire_skill_id", profile.on_expire_skill_id);

      if (item.contains("params")) {
        if (!item["params"].is_object()) {
          throw std::runtime_error("params must be an object");
        }
        for (auto &[key, val] : item["params"].items()) {
          if (!val.is_number()) {
            throw std::runtime_error("params['" + key + "'] must be number");
          }
          const float parsed = val.get<float>();
          if (!std::isfinite(parsed)) {
            throw std::runtime_error("params['" + key + "'] must be finite");
          }
          data.params[key] = parsed;
        }
      }

      parsed.emplace(skill_id, std::move(data));
    }

    // 全部条目通过校验后再提交，避免失败时留下部分写入。
    for (auto &[id, data] : parsed) {
      skills_.emplace(id, std::move(data));
    }
    LOG_INFO("Merged {} aux skills from {}", parsed.size(), path);
    return true;
  } catch (const std::exception &e) {
    last_error_ = e.what();
    LOG_ERROR("Rejected aux skills JSON {}: {}", path, e.what());
    return false;
  }
}

const SkillData *SkillRegistry::GetSkill(uint32_t id) const {
  auto it = skills_.find(id);
  if (it != skills_.end()) {
    return &it->second;
  }

  // Fallback: If ID 0 (Basic Attack) is requested but not mapped, return a
  // default
  if (id == 0) {
    static const SkillData kDefaultBasicAttack = []() {
      SkillData d;
      d.id = 0;
      d.name_key = "Basic Attack";
      d.weapon_damage_mult = 1.0f;
      d.base_damage = 0.0f;
      d.tags = Tag::Physical | Tag::Attack | Tag::Melee; // Reasonable defaults
      return d;
    }();
    return &kDefaultBasicAttack;
  }

  return nullptr;
}

const SkillTreeDefinition *
SkillRegistry::GetSkillTree(uint32_t skill_id) const {
  auto it = skill_tree_storage_->trees.find(skill_id);
  if (it != skill_tree_storage_->trees.end()) {
    return &it->second;
  }
  return nullptr;
}

SkillTreeDefinition *SkillRegistry::GetMutableSkillTree(uint32_t skill_id) {
  auto it = skill_tree_storage_->trees.find(skill_id);
  if (it != skill_tree_storage_->trees.end()) {
    return &it->second;
  }
  return nullptr;
}

bool SkillRegistry::IsDerivedSubSkill(uint32_t skill_id) noexcept {
  return skill_id >= 2000 && skill_id < 3000;
}

bool SkillRegistry::IsEquipableActiveSkill(const SkillData &skill) noexcept {
  if (IsDerivedSubSkill(skill.id)) {
    return false;
  }
  return skill.id < 100 || (skill.id >= 1000 && skill.id < 2000);
}

bool SkillRegistry::CanAssignToSpecializationSlot(
    const SkillData &skill) noexcept {
  return !IsDerivedSubSkill(skill.id) && IsEquipableActiveSkill(skill);
}

bool SkillRegistry::HasSpecializationTree(uint32_t skill_id) noexcept {
  // 注册表为全局单例（本类无公开构造），谓词以该单例为权威来源；技能树只在
  // 硬编码行为技能上存在，数据驱动通用主动技没有可渲染的天赋树。
  const SkillRegistry &registry = Get();
  const SkillData *skill = registry.GetSkill(skill_id);
  if (skill == nullptr ||
      skill->execution_mode != SkillExecutionMode::HardcodedBehavior) {
    return false;
  }
  return registry.GetSkillTree(skill_id) != nullptr;
}

const SkillContractDefinition *
SkillRegistry::GetSkillContractDefinition(uint32_t skill_id) const {
  auto it = skill_contracts_.find(skill_id);
  if (it == skill_contracts_.end()) {
    return nullptr;
  }
  return &it->second;
}

const SkillContract *SkillRegistry::GetSkillContract(uint32_t skill_id) const {
  const auto *def = GetSkillContractDefinition(skill_id);
  return def ? &def->contract : nullptr;
}

const NodeContractData *SkillRegistry::GetNodeContract(uint32_t skill_id,
                                                       uint32_t node_id) const {
  const auto *def = GetSkillContractDefinition(skill_id);
  if (!def) {
    return nullptr;
  }
  auto it = def->nodes.find(node_id);
  if (it == def->nodes.end()) {
    return nullptr;
  }
  return &it->second;
}

bool SkillRegistry::ValidateSkillContract(uint32_t skill_id,
                                          std::string *error) const {
  const auto *def = GetSkillContractDefinition(skill_id);
  const auto *tree = GetSkillTree(skill_id);
  if (!def) {
    if (error) {
      *error = "missing SkillContractDefinition";
    }
    return false;
  }
  return ValidateSkillContractInternal(*def, tree, error);
}

bool SkillRegistry::SaveSkillTreeLayout(uint32_t skill_id) {
  auto treeIt = skill_tree_storage_->trees.find(skill_id);
  if (treeIt == skill_tree_storage_->trees.end() || loaded_skills_path_.empty()) {
    return false;
  }

  if (const auto masteryPath = ResolveMasterySkillTreePath(loaded_skills_path_.string())) {
    if (UpdateTreeLayoutInFile(*masteryPath, skill_id, treeIt->second)) {
      LOG_INFO("Saved skill tree layout for skill {} to {}", skill_id,
               masteryPath->string());
      return true;
    }
  }

  if (UpdateTreeLayoutInFile(loaded_skills_path_, skill_id, treeIt->second)) {
    LOG_INFO("Saved skill tree layout for skill {} to {}", skill_id,
             loaded_skills_path_.string());
    return true;
  }
  return false;
}

} // namespace NoMoreDay
