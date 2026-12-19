#include "TestCommon.hpp"

#include <nlohmann/json.hpp>

#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/ActiveMechanismComponent.hpp"
#include "game/foundation/components/CapabilityDirtyComponent.hpp"
#include "game/foundation/components/DynamicStatWatchComponent.hpp"
#include "game/foundation/components/EntityModifierRuntimeComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/ItemStats.hpp"
#include "game/foundation/components/PersistentCooldownComponent.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillIdsJson.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/data/TalentData.hpp"
#include "game/foundation/components/ModifierContext.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"
#include "game/systems/modifier/ModifierRuntimeTypes.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace NoMoreDay;

namespace {

std::string WriteTempStatusJson(const std::string &name,
                                const std::string &content) {
  static int counter = 0;
  const auto path = std::filesystem::temp_directory_path() /
                    ("nmd_capability_status_" + name + "_" +
                     std::to_string(++counter) + ".json");
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
  out.close();
  return path.string();
}

const char *kCapabilityStatusFixture = R"JSON({
  "schema_version": 1,
  "status_skills": [
    {
      "id": 3100,
      "key": "cap_aura",
      "default_duration": -1.0,
      "max_stacks": 3,
      "stack_policy": "RefreshOnly",
      "on_expire_skill_id": 2202,
      "triggers": [
        {
          "rule_id": 5001,
          "listen_event": "OnSkillCast",
          "action": "CastSkill",
          "cast_skill_id": 2201,
          "internal_cooldown": 15.0,
          "base_chance": 1.0
        },
        {
          "rule_id": 5002,
          "listen_event": "none",
          "action": "InterceptLethal",
          "restore_hp_pct": 0.2,
          "base_chance": 1.0
        }
      ],
      "mechanisms": [
        {
          "mechanism_id": 1,
          "kind": "aura_emitter",
          "require_stationary": true,
          "interval": 2.0,
          "decay_delay": 1.0,
          "max_stacks": 3,
          "target_status_skill_id": 3107,
          "radius": 250.0,
          "target_mode": "self_and_allies",
          "faction": "player"
        }
      ]
    },
    {
      "id": 3101,
      "key": "cap_second",
      "default_duration": -1.0,
      "max_stacks": 1,
      "stack_policy": "RefreshOnly",
      "triggers": [
        {
          "rule_id": 5003,
          "listen_event": "OnSkillHit",
          "action": "ApplyStatusSkill",
          "target_status_skill_id": 3200,
          "base_chance": 1.0
        }
      ],
      "mechanisms": [
        {
          "mechanism_id": 2,
          "kind": "stance_accumulator",
          "interval": 0.5,
          "max_stacks": 5
        }
      ]
    },
    {
      "id": 3102,
      "key": "cap_rune",
      "default_duration": -1.0,
      "max_stacks": 1
    },
    {
      "id": 3103,
      "key": "cap_rune_other_slot",
      "default_duration": -1.0,
      "max_stacks": 1
    },
    {
      "id": 3104,
      "key": "cap_set_one",
      "default_duration": -1.0,
      "max_stacks": 1
    },
    {
      "id": 3105,
      "key": "cap_set_two",
      "default_duration": -1.0,
      "max_stacks": 1
    },
    {
      "id": 3106,
      "key": "cap_astrolabe",
      "default_duration": -1.0,
      "max_stacks": 1
    },
    {
      "id": 3107,
      "key": "cap_aura_child",
      "default_duration": 5.0,
      "max_stacks": 1,
      "stack_policy": "RefreshOnly",
      "status_flags": ["is_aura_child"]
    },
    {
      "id": 3200,
      "key": "external_status",
      "default_duration": -1.0,
      "max_stacks": 1
    }
  ]
})JSON";

bool LoadCapabilityStatusFixture() {
  const std::string path =
      WriteTempStatusJson("fixture", kCapabilityStatusFixture);
  return StatusSkillRegistry::Get().LoadFromJson(path);
}

class AstrolabeGraphGuard {
public:
  AstrolabeGraphGuard() : m_previous(AstrolabeRegistry::Get().GetGraph()) {
    TalentGraph empty;
    AstrolabeRegistry::Get().SetGraph(empty);
  }
  ~AstrolabeGraphGuard() {
    AstrolabeRegistry::Get().SetGraph(m_previous);
  }
  AstrolabeGraphGuard(const AstrolabeGraphGuard &) = delete;
  AstrolabeGraphGuard &operator=(const AstrolabeGraphGuard &) = delete;

private:
  TalentGraph m_previous;
};

class CapabilityEnabledGuard {
public:
  explicit CapabilityEnabledGuard(const bool enabled)
      : m_previous(SkillFrameworkConfig::IsCapabilitySystemEnabled()) {
    SkillFrameworkConfig::SetCapabilitySystemEnabled(enabled);
  }
  ~CapabilityEnabledGuard() {
    SkillFrameworkConfig::SetCapabilitySystemEnabled(m_previous);
  }
  CapabilityEnabledGuard(const CapabilityEnabledGuard &) = delete;
  CapabilityEnabledGuard &operator=(const CapabilityEnabledGuard &) = delete;

private:
  bool m_previous;
};

entt::entity MakeItem(entt::registry &registry, const ItemType type,
                      const EquipmentSlot slot,
                      const Rarity rarity = Rarity::Common) {
  const entt::entity item_entity = registry.create();
  auto &item = registry.emplace<ItemComponent>(item_entity);
  item.id = 100 + static_cast<uint32_t>(item_entity);
  item.type = type;
  item.slot = slot;
  item.rarity = rarity;
  return item_entity;
}

Affix MakeSkillAffix(const uint32_t status_id) {
  Affix affix;
  affix.status_skill_ids = {status_id};
  return affix;
}

SetBonus MakeSetBonus(const int required_count,
                      const std::initializer_list<uint32_t> status_ids) {
  SetBonus bonus;
  bonus.requiredCount = required_count;
  bonus.status_skill_ids.assign(status_ids.begin(), status_ids.end());
  return bonus;
}

entt::entity CreateCapabilityPlayer(entt::registry &registry) {
  const entt::entity player = registry.create();
  auto &equipment = registry.emplace<EquipmentComponent>(player);
  equipment.slots.fill(entt::null);
  registry.emplace<AstrolabeComponent>(player);
  registry.emplace<StatsDirty>(player);
  return player;
}

bool HasCapabilityStatus(const entt::registry &registry,
                         const entt::entity entity, const uint32_t status_id) {
  const auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return false;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    const auto &inst = component->instances[i];
    if (inst.status_skill_id == status_id && inst.stacks > 0 &&
        inst.source_kind == TriggerSourceKind::Capability) {
      return true;
    }
  }
  return false;
}

SkillStatusInstance *FindCapabilityInstance(entt::registry &registry,
                                            const entt::entity entity,
                                            const uint32_t status_id) {
  auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return nullptr;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    auto &inst = component->instances[i];
    if (inst.status_skill_id == status_id &&
        inst.source_kind == TriggerSourceKind::Capability) {
      return &inst;
    }
  }
  return nullptr;
}

const TriggerRule *FindRule(const TriggerRuleComponent &component,
                            const TriggerSourceKind source_kind,
                            const uint32_t source_id, const uint32_t rule_id) {
  for (uint8_t i = 0; i < component.rule_count; ++i) {
    const auto &rule = component.rules[i];
    if (rule.source_kind == source_kind && rule.source_id == source_id &&
        rule.rule_id == rule_id) {
      return &rule;
    }
  }
  return nullptr;
}

int CountNonSpecRules(const TriggerRuleComponent &component) {
  int count = 0;
  for (uint8_t i = 0; i < component.rule_count; ++i) {
    if (component.rules[i].source_kind != TriggerSourceKind::SkillSpec) {
      ++count;
    }
  }
  return count;
}

int CountStatusRules(const TriggerRuleComponent &component,
                     const uint32_t source_id) {
  int count = 0;
  for (uint8_t i = 0; i < component.rule_count; ++i) {
    const auto &rule = component.rules[i];
    if (rule.source_kind == TriggerSourceKind::StatusSkill &&
        rule.source_id == source_id) {
      ++count;
    }
  }
  return count;
}

MechanismInstance *FindMechanism(entt::registry &registry,
                                 const entt::entity entity,
                                 const uint32_t mechanism_id) {
  auto *component = registry.try_get<ActiveMechanismComponent>(entity);
  if (component == nullptr) {
    return nullptr;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    auto &inst = component->mechanisms[i];
    if (inst.mechanism_id == mechanism_id) {
      return &inst;
    }
  }
  return nullptr;
}

template <typename T>
void AppendBytes(std::vector<uint8_t> &out, const T &value) {
  const auto *bytes = reinterpret_cast<const uint8_t *>(&value);
  out.insert(out.end(), bytes, bytes + sizeof(T));
}

std::vector<uint8_t> BuildWatchBlob(const uint32_t record_id,
                                    const uint16_t opcode,
                                    const uint32_t source_u32,
                                    const uint16_t op_flags,
                                    const uint32_t condition_flags) {
  ModifierRuntimeFilter filter;
  filter.condition_flags = condition_flags;

  ModifierRuntimeRecord record;
  record.id = record_id;
  record.filter_index = 0;
  record.op_offset = 0;
  record.op_count = 1;

  ModifierRuntimeOp op;
  op.opcode = opcode;
  op.flags = op_flags;
  op.target_u32 = 0;
  op.source_u32 = source_u32;
  op.param_f32 = 0.5f;

  ModifierRuntimeHeader header;
  header.record_count = 1;
  header.filter_count = 1;
  header.op_count = 1;
  header.index_count = 0;
  header.records_offset = sizeof(ModifierRuntimeHeader);
  header.filters_offset =
      header.records_offset + static_cast<uint32_t>(sizeof(ModifierRuntimeRecord));
  header.ops_offset =
      header.filters_offset + static_cast<uint32_t>(sizeof(ModifierRuntimeFilter));
  header.index_offset =
      header.ops_offset + static_cast<uint32_t>(sizeof(ModifierRuntimeOp));
  header.crc32 = 0;

  std::vector<uint8_t> blob;
  AppendBytes(blob, header);
  AppendBytes(blob, record);
  AppendBytes(blob, filter);
  AppendBytes(blob, op);
  NoMoreDay::ModifierRuntimeRegistry::StampBlobCrc32(blob);
  return blob;
}

class TempAuxJson {
public:
  TempAuxJson(const std::string &tag, const std::string &content) {
    static int counter = 0;
    m_path = std::filesystem::temp_directory_path() /
             ("nmd_capability_aux_" + tag + "_" + std::to_string(++counter) +
              ".json");
    std::ofstream out(m_path, std::ios::binary | std::ios::trunc);
    out << content;
    out.close();
  }
  ~TempAuxJson() {
    std::error_code ec;
    std::filesystem::remove(m_path, ec);
  }
  TempAuxJson(const TempAuxJson &) = delete;
  TempAuxJson &operator=(const TempAuxJson &) = delete;
  std::string Path() const { return m_path.string(); }

private:
  std::filesystem::path m_path;
};

// 构建包含装备词缀、符文、套装与星盘节点的玩家，供多个用例复用。
struct CapabilityFixtureEntities {
  entt::entity player = entt::null;
  entt::entity weapon = entt::null;
  entt::entity rune = entt::null;
  entt::entity armor_one = entt::null;
  entt::entity armor_two = entt::null;
};

CapabilityFixtureEntities BuildEquipmentAndAstrolabeFixture(
    entt::registry &registry, AstrolabeGraphGuard &) {
  CapabilityFixtureEntities result;
  result.player = CreateCapabilityPlayer(registry);

  // 星盘节点授予 3100（与装备重复）与 3106。
  TalentGraph graph;
  AstrolabeTalentNode node;
  node.id = 501;
  node.type = TalentNodeType::Major;
  node.status_skill_ids = {3100, 3106};
  graph.nodes.emplace(node.id, node);
  AstrolabeRegistry::Get().SetGraph(graph);
  auto &astrolabe = registry.get<AstrolabeComponent>(result.player);
  astrolabe.nodePoints[501] = 1;
  astrolabe.activated_nodes.insert(501);

  // 武器：implicit 3100、affix 3101、武器符文 3102（护甲符文 3103 不应生效）。
  result.weapon = MakeItem(registry, ItemType::Weapon,
                           EquipmentSlot::MainHand);
  auto &weapon = registry.get<ItemComponent>(result.weapon);
  weapon.implicits.push_back(MakeSkillAffix(3100));
  weapon.affixes.push_back(MakeSkillAffix(3101));
  result.rune = registry.create();
  auto &rune = registry.emplace<RuneComponent>(result.rune);
  rune.weaponEffects.push_back(MakeSkillAffix(3102));
  rune.armorEffects.push_back(MakeSkillAffix(3103));
  weapon.sockets.push_back(result.rune);
  weapon.socketCount = 1;

  // 两件同名套装：1 件授予 3104，2 件额外授予 3105。
  result.armor_one = MakeItem(registry, ItemType::Armor, EquipmentSlot::Chest,
                              Rarity::Set);
  auto &armor_one = registry.get<ItemComponent>(result.armor_one);
  armor_one.setNameHash = 77;
  armor_one.setBonuses.push_back(MakeSetBonus(1, {3104}));
  armor_one.setBonuses.push_back(MakeSetBonus(2, {3105}));

  result.armor_two = MakeItem(registry, ItemType::Armor, EquipmentSlot::Legs,
                              Rarity::Set);
  auto &armor_two = registry.get<ItemComponent>(result.armor_two);
  armor_two.setNameHash = 77;
  armor_two.setBonuses.push_back(MakeSetBonus(1, {3104}));
  armor_two.setBonuses.push_back(MakeSetBonus(2, {3105}));

  auto &equipment = registry.get<EquipmentComponent>(result.player);
  equipment.slots[static_cast<size_t>(EquipmentSlot::MainHand)] = result.weapon;
  equipment.slots[static_cast<size_t>(EquipmentSlot::Chest)] =
      result.armor_one;
  equipment.slots[static_cast<size_t>(EquipmentSlot::Legs)] = result.armor_two;
  return result;
}

// 生成 32/64 边界与优先级测试共用的临时状态表。
// 3298 光环子状态、3299 限时状态、3335 免死保护，其余为永久普通状态。
std::string BuildOverflowStatusFixture() {
  std::ostringstream out;
  out << R"({"schema_version":1,"status_skills":[)";
  bool first = true;
  const auto append_entry = [&](const uint32_t id, const char *extra) {
    if (!first) {
      out << ',';
    }
    first = false;
    out << R"({"id":)" << id << R"(,"key":"cap_overflow_)" << id
        << R"(","max_stacks":1,"stack_policy":"RefreshOnly",)"
        << extra << '}';
  };
  for (uint32_t id = 3290; id <= 3469; ++id) {
    if (id == 3335u) {
      append_entry(
          id,
          R"("default_duration":-1.0,"triggers":[{"rule_id":7001,"listen_event":"none","action":"InterceptLethal","restore_hp_pct":0.2,"base_chance":1.0}])");
    } else if (id == 3299u) {
      append_entry(id, R"("default_duration":5.0)");
    } else if (id == 3298u) {
      append_entry(id,
                   R"("default_duration":-1.0,"status_flags":["is_aura_child"])");
    } else {
      append_entry(id, R"("default_duration":-1.0)");
    }
  }
  out << "]}";
  return out.str();
}

bool LoadCapabilityOverflowFixture() {
  const std::string path =
      WriteTempStatusJson("overflow_fixture", BuildOverflowStatusFixture());
  return StatusSkillRegistry::Get().LoadFromJson(path);
}

uint32_t CountCapabilityStatuses(const entt::registry &registry,
                                 const entt::entity entity) {
  const auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return 0;
  }
  uint32_t count = 0;
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    const auto &inst = component->instances[i];
    if (inst.source_kind == TriggerSourceKind::Capability && inst.stacks > 0) {
      ++count;
    }
  }
  return count;
}

std::vector<uint32_t> CollectCapabilityStatusOrder(
    const entt::registry &registry, const entt::entity entity) {
  std::vector<uint32_t> ids;
  const auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return ids;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    const auto &inst = component->instances[i];
    if (inst.source_kind == TriggerSourceKind::Capability && inst.stacks > 0) {
      ids.push_back(inst.status_skill_id);
    }
  }
  return ids;
}

} // namespace

TEST_CASE("[Unit] CapabilityAssembler - equipment rune set astrolabe grants and removal") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  REQUIRE(LoadCapabilityStatusFixture());
  entt::registry registry;
  const auto fixture = BuildEquipmentAndAstrolabeFixture(registry, graph_guard);

  // 预置外部状态与 SkillSpec 规则，验证能力装配不会误删。
  SkillStatusApplyParams external_params;
  external_params.status_skill_id = 3200;
  external_params.source_kind = TriggerSourceKind::SkillSpec;
  external_params.source_id = 100;
  external_params.caster = fixture.player;
  external_params.stacks = 1;
  external_params.max_stacks = 1;
  external_params.duration = -1.0f;
  external_params.remaining = -1.0f;
  external_params.status_flags = 0;
  external_params.stack_policy = StatusStackPolicy::RefreshOnly;
  REQUIRE(SkillStatusService::ApplyStatus(registry, fixture.player,
                                          external_params));

  auto &rules = registry.emplace<TriggerRuleComponent>(fixture.player);
  TriggerRule spec_rule;
  spec_rule.rule_id = 100000;
  spec_rule.listen_event = CombatEventType::OnKill;
  spec_rule.source_kind = TriggerSourceKind::SkillSpec;
  spec_rule.source_id = 1;
  REQUIRE(rules.AddRule(spec_rule));
  TriggerRule stale_non_spec;
  stale_non_spec.rule_id = 777;
  stale_non_spec.listen_event = CombatEventType::OnDodge;
  stale_non_spec.source_kind = TriggerSourceKind::Equipment;
  stale_non_spec.source_id = 999;
  REQUIRE(rules.AddRule(stale_non_spec));

  registry.get_or_emplace<CapabilityDirtyComponent>(fixture.player);
  CapabilityAssembler::ProcessDirtyEntities(registry);

  // 显式置脏被消费并置 StatsDirty。
  CHECK_FALSE(registry.any_of<CapabilityDirtyComponent>(fixture.player));
  CHECK(registry.any_of<StatsDirty>(fixture.player));

  // 装备+符文+套装+星盘去重后的 6 个能力永久状态，3103 属护甲符文不应生效。
  for (const uint32_t status_id : {3100u, 3101u, 3102u, 3104u, 3105u, 3106u}) {
    const auto *inst = FindCapabilityInstance(registry, fixture.player, status_id);
    REQUIRE(inst != nullptr);
    CHECK(inst->duration < 0.0f);
    CHECK(inst->remaining < 0.0f);
    CHECK(inst->source_id == 0u);
    CHECK(HasCapabilityStatus(registry, fixture.player, status_id));
  }
  CHECK_FALSE(HasCapabilityStatus(registry, fixture.player, 3103));
  // 外部施加的状态保留。
  CHECK(HasCapabilityStatus(registry, fixture.player, 3200) == false);
  const auto &status_component =
      registry.get<SkillStatusComponent>(fixture.player);
  bool external_preserved = false;
  for (uint8_t i = 0; i < status_component.ClampedCount(); ++i) {
    const auto &inst = status_component.instances[i];
    if (inst.status_skill_id == 3200 &&
        inst.source_kind == TriggerSourceKind::SkillSpec) {
      external_preserved = true;
    }
  }
  CHECK(external_preserved);

  // 规则：旧非专精规则清除，专精规则保留；3100 两条、3101 一条。
  const auto &rule_component = registry.get<TriggerRuleComponent>(fixture.player);
  CHECK(FindRule(rule_component, TriggerSourceKind::Equipment, 999, 777) ==
        nullptr);
  CHECK(FindRule(rule_component, TriggerSourceKind::SkillSpec, 1, 100000) !=
        nullptr);
  CHECK(CountNonSpecRules(rule_component) == 3);
  CHECK(rule_component.rule_count == 4);
  const auto *cast_rule =
      FindRule(rule_component, TriggerSourceKind::StatusSkill, 3100, 5001);
  REQUIRE(cast_rule != nullptr);
  CHECK(cast_rule->action_kind == TriggerActionKind::CastSkill);
  CHECK(cast_rule->cast_skill_id == 2201u);
  const auto *intercept_rule =
      FindRule(rule_component, TriggerSourceKind::StatusSkill, 3100, 5002);
  REQUIRE(intercept_rule != nullptr);
  CHECK(intercept_rule->action_kind == TriggerActionKind::InterceptLethal);
  // InterceptLethal 必须归一化为哨值事件，不进入通用事件掩码。
  CHECK(intercept_rule->listen_event == CombatEventType::Count);
  CHECK(FindRule(rule_component, TriggerSourceKind::StatusSkill, 3101, 5003) !=
        nullptr);
  const uint32_t expected_mask =
      (1u << static_cast<uint32_t>(CombatEventType::OnSkillCast)) |
      (1u << static_cast<uint32_t>(CombatEventType::OnSkillHit)) |
      (1u << static_cast<uint32_t>(CombatEventType::OnKill));
  CHECK(rule_component.active_event_mask == expected_mask);

  // 机制：3100 与 3101 各一个，参数来自状态定义。
  auto *mech_component =
      registry.try_get<ActiveMechanismComponent>(fixture.player);
  REQUIRE(mech_component != nullptr);
  CHECK(mech_component->ClampedCount() == 2);
  auto *aura = FindMechanism(registry, fixture.player, 1);
  REQUIRE(aura != nullptr);
  CHECK(aura->kind == StatusMechanismKind::AuraEmitter);
  CHECK(aura->source_kind == TriggerSourceKind::StatusSkill);
  CHECK(aura->source_id == 3100u);
  CHECK(aura->status_skill_id == 3100u);
  CHECK(aura->owner == fixture.player);
  CHECK(aura->caster == fixture.player);
  CHECK(aura->interval == doctest::Approx(2.0f));
  CHECK(aura->decay_delay == doctest::Approx(1.0f));
  CHECK(aura->max_stacks == 3);
  CHECK(aura->radius == doctest::Approx(250.0f));
  CHECK(aura->target_mode == StatusMechanismTargetMode::SelfAndAllies);
  CHECK(aura->faction == StatusMechanismFaction::Player);
  CHECK(aura->status_skill_id == 3100u);
  auto *stance = FindMechanism(registry, fixture.player, 2);
  REQUIRE(stance != nullptr);
  CHECK(stance->source_id == 3101u);
  CHECK(stance->kind == StatusMechanismKind::StanceAccumulator);

  // 重复 ProcessDirtyEntities（无变化）不重建：清掉 StatsDirty 后保持清除。
  registry.remove<StatsDirty>(fixture.player);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(registry.any_of<StatsDirty>(fixture.player));

  // 幂等 Rebuild 保留状态层数、机制计时/层数与规则冷却快照。
  auto *aura_status =
      FindCapabilityInstance(registry, fixture.player, 3100);
  REQUIRE(aura_status != nullptr);
  aura_status->stacks = 3;
  aura->tick_timer = 0.75f;
  aura->aura_timer = 0.5f;
  aura->stack_timer = 0.25f;
  aura->decay_timer = 1.25f;
  aura->current_stacks = 2;
  auto &mutable_rules = registry.get<TriggerRuleComponent>(fixture.player);
  for (uint8_t i = 0; i < mutable_rules.rule_count; ++i) {
    auto &rule = mutable_rules.rules[i];
    if (rule.source_kind == TriggerSourceKind::StatusSkill &&
        rule.source_id == 3100 && rule.rule_id == 5001) {
      rule.current_cooldown = 7.0f;
    }
  }
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, fixture.player, TriggerSourceKind::StatusSkill, 3100, 5001,
      12.0f));
  CapabilityAssembler::Rebuild(registry, fixture.player);
  aura_status = FindCapabilityInstance(registry, fixture.player, 3100);
  REQUIRE(aura_status != nullptr);
  CHECK(aura_status->stacks == 3);
  aura = FindMechanism(registry, fixture.player, 1);
  REQUIRE(aura != nullptr);
  CHECK(aura->tick_timer == doctest::Approx(0.75f));
  CHECK(aura->aura_timer == doctest::Approx(0.5f));
  CHECK(aura->stack_timer == doctest::Approx(0.25f));
  CHECK(aura->decay_timer == doctest::Approx(1.25f));
  CHECK(aura->current_stacks == 2);
  const auto &rebuilt_rules = registry.get<TriggerRuleComponent>(fixture.player);
  const auto *rebuilt_cast =
      FindRule(rebuilt_rules, TriggerSourceKind::StatusSkill, 3100, 5001);
  REQUIRE(rebuilt_cast != nullptr);
  // 持久化长冷却 12s 大于规则快照 7s，不得被缩短。
  CHECK(rebuilt_cast->current_cooldown == doctest::Approx(12.0f));
  CHECK(rebuilt_rules.rule_count == 4);
  CHECK(CountStatusRules(rebuilt_rules, 3100) == 2);
  CHECK(rebuilt_rules.active_event_mask == expected_mask);

  // 快照冷却更大时同样保留（持久化写入较小值，规则保留较大快照）。
  REQUIRE(PersistentCooldownService::SetCooldown(
      registry, fixture.player, TriggerSourceKind::StatusSkill, 3100, 5001,
      4.0f));
  for (uint8_t i = 0; i < mutable_rules.rule_count; ++i) {
    auto &rule = mutable_rules.rules[i];
    if (rule.source_kind == TriggerSourceKind::StatusSkill &&
        rule.source_id == 3100 && rule.rule_id == 5001) {
      rule.current_cooldown = 9.0f;
    }
  }
  CapabilityAssembler::Rebuild(registry, fixture.player);
  rebuilt_cast = FindRule(registry.get<TriggerRuleComponent>(fixture.player),
                          TriggerSourceKind::StatusSkill, 3100, 5001);
  REQUIRE(rebuilt_cast != nullptr);
  CHECK(rebuilt_cast->current_cooldown == doctest::Approx(9.0f));

  // 卸下武器与第二件套装、撤销星盘节点：签名变化自动触发重建。
  auto &equipment = registry.get<EquipmentComponent>(fixture.player);
  equipment.slots[static_cast<size_t>(EquipmentSlot::MainHand)] = entt::null;
  equipment.slots[static_cast<size_t>(EquipmentSlot::Legs)] = entt::null;
  registry.get<AstrolabeComponent>(fixture.player).nodePoints.clear();
  registry.remove<StatsDirty>(fixture.player);
  CapabilityAssembler::ProcessDirtyEntities(registry);

  CHECK(registry.any_of<StatsDirty>(fixture.player));
  // 仅剩单件套装 3104；3100/3101/3102/3105/3106 移除，3200 外部状态保留。
  CHECK(HasCapabilityStatus(registry, fixture.player, 3104));
  CHECK_FALSE(HasCapabilityStatus(registry, fixture.player, 3100));
  CHECK_FALSE(HasCapabilityStatus(registry, fixture.player, 3101));
  CHECK_FALSE(HasCapabilityStatus(registry, fixture.player, 3102));
  CHECK_FALSE(HasCapabilityStatus(registry, fixture.player, 3105));
  CHECK_FALSE(HasCapabilityStatus(registry, fixture.player, 3106));
  const auto &remaining_status =
      registry.get<SkillStatusComponent>(fixture.player);
  bool external_still_here = false;
  for (uint8_t i = 0; i < remaining_status.ClampedCount(); ++i) {
    if (remaining_status.instances[i].status_skill_id == 3200) {
      external_still_here = true;
    }
  }
  CHECK(external_still_here);

  // 失效状态的规则与机制被清理，专精规则仍在。
  const auto &cleaned_rules = registry.get<TriggerRuleComponent>(fixture.player);
  CHECK(CountNonSpecRules(cleaned_rules) == 0);
  CHECK(CountStatusRules(cleaned_rules, 3100) == 0);
  CHECK(CountStatusRules(cleaned_rules, 3101) == 0);
  CHECK(FindRule(cleaned_rules, TriggerSourceKind::SkillSpec, 1, 100000) !=
        nullptr);
  CHECK(registry.try_get<ActiveMechanismComponent>(fixture.player) == nullptr);
}

TEST_CASE("[Unit] CapabilityAssembler - core seal filters astrolabe status") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  REQUIRE(LoadCapabilityStatusFixture());
  entt::registry registry;

  TalentGraph graph;
  AstrolabeTalentNode core_node;
  core_node.id = 601;
  core_node.type = TalentNodeType::Core;
  core_node.profession = ProfessionID::BladeAscendant;
  core_node.status_skill_ids = {3106};
  graph.nodes.emplace(core_node.id, core_node);
  AstrolabeRegistry::Get().SetGraph(graph);

  const entt::entity player = CreateCapabilityPlayer(registry);
  auto &astrolabe = registry.get<AstrolabeComponent>(player);
  astrolabe.nodePoints[601] = 1;
  // 誓约选择了其他职业：该 Core 节点被封印，不应授予状态。
  astrolabe.mainProfession =
      static_cast<int>(ProfessionID::BladeAscendant) + 1;
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3106));

  astrolabe.mainProfession = static_cast<int>(ProfessionID::BladeAscendant);
  registry.remove<CapabilityDirtyComponent>(player);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, player, 3106));

  astrolabe.nodePoints.clear();
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3106));
}

TEST_CASE("[Unit] CapabilityAssembler - disabled switch skips assembly") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  REQUIRE(LoadCapabilityStatusFixture());
  CapabilityEnabledGuard enabled_guard(false);
  entt::registry registry;
  const auto fixture = BuildEquipmentAndAstrolabeFixture(registry, graph_guard);

  registry.get_or_emplace<CapabilityDirtyComponent>(fixture.player);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(registry.try_get<SkillStatusComponent>(fixture.player) == nullptr);
  CHECK(registry.try_get<TriggerRuleComponent>(fixture.player) == nullptr);
  CHECK(registry.try_get<ActiveMechanismComponent>(fixture.player) == nullptr);
  // 关闭期间不消费显式脏标记，启用后可被处理。
  CHECK(registry.any_of<CapabilityDirtyComponent>(fixture.player));

  registry.remove<StatsDirty>(fixture.player);
  CapabilityAssembler::Rebuild(registry, fixture.player);
  CHECK(registry.try_get<SkillStatusComponent>(fixture.player) == nullptr);
  CHECK_FALSE(registry.any_of<StatsDirty>(fixture.player));

  SkillFrameworkConfig::SetCapabilitySystemEnabled(true);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, fixture.player, 3100));
  CHECK_FALSE(registry.any_of<CapabilityDirtyComponent>(fixture.player));
}

TEST_CASE("[Unit] CapabilityAssembler - invalid status id ignored") {
  TestSetupScope scope;
  REQUIRE(LoadCapabilityStatusFixture());
  entt::registry registry;
  const entt::entity player = CreateCapabilityPlayer(registry);
  const entt::entity weapon =
      MakeItem(registry, ItemType::Weapon, EquipmentSlot::MainHand);
  auto &weapon_item = registry.get<ItemComponent>(weapon);
  weapon_item.affixes.push_back(MakeSkillAffix(3999)); // 未注册
  weapon_item.affixes.push_back(MakeSkillAffix(3106));
  registry.get<EquipmentComponent>(player)
      .slots[static_cast<size_t>(EquipmentSlot::MainHand)] = weapon;

  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(HasCapabilityStatus(registry, player, 3106));
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3999));
  const auto &component = registry.get<SkillStatusComponent>(player);
  CHECK(component.ClampedCount() == 1);
}

TEST_CASE("[Unit] CapabilityAssembler - astrolabe talent node status_skill_ids JSON round trip") {
  // 旧 JSON 缺省字段得到空数组。
  const auto legacy = nlohmann::json::parse(R"({"id": 701, "name_key": "legacy"})");
  const auto legacy_node = legacy.get<AstrolabeTalentNode>();
  CHECK(legacy_node.status_skill_ids.empty());

  // 新字段完整往返。
  AstrolabeTalentNode node;
  node.id = 702;
  node.name_key = "with_status";
  node.status_skill_ids = {3100, 3106};
  const nlohmann::json encoded = node;
  REQUIRE(encoded.contains("status_skill_ids"));
  CHECK(encoded.at("status_skill_ids").size() == 2u);
  const auto decoded = encoded.get<AstrolabeTalentNode>();
  CHECK(decoded.status_skill_ids == std::vector<uint32_t>{3100, 3106});

  // 非法元素被安全忽略，合法元素保留；缺省不写出空字段。
  const auto tolerant = nlohmann::json::parse(
      R"({"id": 703, "status_skill_ids": ["bad", 3100, null, 3106, -1]})");
  const auto tolerant_node = tolerant.get<AstrolabeTalentNode>();
  CHECK(tolerant_node.status_skill_ids ==
        std::vector<uint32_t>{3100, 3106});
  const auto not_array = nlohmann::json::parse(
      R"({"id": 704, "status_skill_ids": 3100})");
  CHECK(not_array.get<AstrolabeTalentNode>().status_skill_ids.empty());
  AstrolabeTalentNode empty_node;
  const nlohmann::json empty_encoded = empty_node;
  CHECK_FALSE(empty_encoded.contains("status_skill_ids"));
}

TEST_CASE("[Unit] CapabilityAssembler - dynamic stat watch mask from status UMR records") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  REQUIRE(LoadCapabilityStatusFixture());
  const uint32_t record_id = 920001u;
  auto &runtime_registry = ModifierRuntimeRegistry::Get();
  const uint16_t dynamic_flags =
      static_cast<uint16_t>(ModifierOpFlags::ScaleByDynamicSource);
  const uint32_t condition_flags =
      static_cast<uint32_t>(ModifierConditionFlags::LowHealth);
  REQUIRE(runtime_registry.LoadFromBytes(BuildWatchBlob(
      record_id,
      static_cast<uint16_t>(ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT),
      static_cast<uint32_t>(DynamicSourceKind::MissingHpPercent),
      dynamic_flags, condition_flags)));

  entt::registry registry;
  const auto fixture = BuildEquipmentAndAstrolabeFixture(registry, graph_guard);
  auto &umr = registry.emplace<EntityModifierRuntimeComponent>(fixture.player);
  REQUIRE(umr.Add({record_id, false, 0.0f, kAllStatTargets}));
  // 保留既有动态监听组件的其它运行时字段。
  auto &existing_watch =
      registry.emplace<DynamicStatWatchComponent>(fixture.player);
  existing_watch.check_timer = 0.125f;
  existing_watch.last_hp_pct_bucket = 42;
  existing_watch.last_condition_flags = 7;

  CapabilityAssembler::ProcessDirtyEntities(registry);
  auto *watch = registry.try_get<DynamicStatWatchComponent>(fixture.player);
  REQUIRE(watch != nullptr);
  CHECK(watch->watch_mask == (DynamicStatWatch::kWatchMissingHpPercent |
                              DynamicStatWatch::kWatchLowHealth));
  CHECK(watch->check_timer == doctest::Approx(0.125f));
  CHECK(watch->last_hp_pct_bucket == 42);
  CHECK(watch->last_condition_flags == 7u);

  // 状态移除并撤销对应 UMR 记录后不再有监听需求，组件移除。
  registry.get<AstrolabeComponent>(fixture.player).nodePoints.clear();
  registry.get<EquipmentComponent>(fixture.player).slots.fill(entt::null);
  registry.remove<EntityModifierRuntimeComponent>(fixture.player);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(registry.try_get<DynamicStatWatchComponent>(fixture.player) == nullptr);
}

TEST_CASE("[Unit] CapabilityAssembler - status linked aux skills enter RebakeAuxProfiles") {
  TestSetupScope scope;
  REQUIRE(LoadCapabilityStatusFixture());
  SkillRegistry &skill_registry = SkillRegistry::Get();
  skill_registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(skill_registry.GetSkill(1) != nullptr);
  TempAuxJson aux_file("status_hooks", R"JSON({
    "schema_version": 1,
    "skills": [
      {"id": 2201, "name_key": "status_cast_aux", "execution_mode": "DataDriven",
       "delivery": {"kind": "Nova"}},
      {"id": 2202, "name_key": "status_expire_aux", "execution_mode": "DataDriven",
       "delivery": {"kind": "Restore"}}
    ]
  })JSON");
  REQUIRE(skill_registry.LoadAuxSkillsFromJson(aux_file.Path()));

  entt::registry registry;
  const entt::entity player = CreateCapabilityPlayer(registry);
  registry.emplace<ActiveSkillsComponent>(player);
  const entt::entity weapon =
      MakeItem(registry, ItemType::Weapon, EquipmentSlot::MainHand);
  registry.get<ItemComponent>(weapon).affixes.push_back(MakeSkillAffix(3100));
  registry.get<EquipmentComponent>(player)
      .slots[static_cast<size_t>(EquipmentSlot::MainHand)] = weapon;

  CapabilityAssembler::ProcessDirtyEntities(registry);
  REQUIRE(HasCapabilityStatus(registry, player, 3100));
  // 3100 的 cast_skill_id=2201 与 on_expire_skill_id=2202 均来自活跃状态引用。
  const BakedAuxProfile *cast_aux =
      SkillSystem::GetValidBakedAuxProfile(registry, player, 2201);
  const BakedAuxProfile *expire_aux =
      SkillSystem::GetValidBakedAuxProfile(registry, player, 2202);
  REQUIRE(cast_aux != nullptr);
  REQUIRE(expire_aux != nullptr);
  CHECK(cast_aux->skill_id == 2201u);
  CHECK(cast_aux->is_baked);
  CHECK(expire_aux->skill_id == 2202u);

  // 卸下装备后状态移除，子技能缓存随之清空。
  registry.get<EquipmentComponent>(player).slots.fill(entt::null);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(SkillSystem::GetValidBakedAuxProfile(registry, player, 2201) ==
        nullptr);
  CHECK(SkillSystem::GetValidBakedAuxProfile(registry, player, 2202) ==
        nullptr);
}

TEST_CASE("[Unit] CapabilityAssembler - status capacity 32 instances and 64 ids") {
  TestSetupScope scope;
  REQUIRE(LoadCapabilityOverflowFixture());

  struct CapacityCase {
    uint32_t input;
    uint32_t expected_active;
    uint32_t expected_dropped;
  };
  const CapacityCase cases[] = {
      {31u, 31u, 0u},  {32u, 32u, 0u},  {33u, 32u, 1u},
      {63u, 32u, 31u}, {64u, 32u, 32u}, {65u, 32u, 33u},
  };

  for (const auto &test_case : cases) {
    CapabilityAssembler::ResetOverflowDropCountForTests();
    entt::registry registry;
    const entt::entity player = CreateCapabilityPlayer(registry);
    const entt::entity weapon =
        MakeItem(registry, ItemType::Weapon, EquipmentSlot::MainHand);
    Affix affix;
    for (uint32_t i = 0; i < test_case.input; ++i) {
      affix.status_skill_ids.push_back(3400u + i);
    }
    registry.get<ItemComponent>(weapon).affixes.push_back(std::move(affix));
    registry.get<EquipmentComponent>(player)
        .slots[static_cast<size_t>(EquipmentSlot::MainHand)] = weapon;

    CapabilityAssembler::ProcessDirtyEntities(registry);
    CHECK(CountCapabilityStatuses(registry, player) ==
          test_case.expected_active);
    CHECK(CapabilityAssembler::GetOverflowDropCount() ==
          test_case.expected_dropped);
    const auto order = CollectCapabilityStatusOrder(registry, player);
    REQUIRE(order.size() == test_case.expected_active);
    for (uint32_t i = 0; i < test_case.expected_active; ++i) {
      CHECK(order[i] == 3400u + i);
    }
  }
}

TEST_CASE("[Unit] CapabilityAssembler - overflow deterministic priority and id order") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  REQUIRE(LoadCapabilityOverflowFixture());
  CapabilityAssembler::ResetOverflowDropCountForTests();

  entt::registry registry;
  const entt::entity player = CreateCapabilityPlayer(registry);
  const entt::entity weapon =
      MakeItem(registry, ItemType::Weapon, EquipmentSlot::MainHand);
  auto &weapon_item = registry.get<ItemComponent>(weapon);

  // 装备普通词缀 3300..3328 + 限时状态 3299 + 符文之语 tier=10 状态 3329。
  Affix equipment_affix;
  for (uint32_t id = 3300u; id <= 3328u; ++id) {
    equipment_affix.status_skill_ids.push_back(id);
  }
  weapon_item.affixes.push_back(std::move(equipment_affix));
  Affix timed_affix;
  timed_affix.status_skill_ids = {3299u};
  weapon_item.affixes.push_back(std::move(timed_affix));
  Affix runeword_affix;
  runeword_affix.tier = 10;
  runeword_affix.status_skill_ids = {3329u};
  weapon_item.affixes.push_back(std::move(runeword_affix));
  registry.get<EquipmentComponent>(player)
      .slots[static_cast<size_t>(EquipmentSlot::MainHand)] = weapon;

  // 星盘：高 ID 免死保护 3335、普通 3331、光环子状态 3298。
  TalentGraph graph;
  AstrolabeTalentNode node;
  node.id = 501;
  node.type = TalentNodeType::Major;
  node.status_skill_ids = {3335u, 3331u, 3298u};
  graph.nodes.emplace(node.id, node);
  AstrolabeRegistry::Get().SetGraph(graph);
  registry.get<AstrolabeComponent>(player).nodePoints[501] = 1;

  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK(CapabilityAssembler::GetOverflowDropCount() == 2u);

  // 优先级：LethalProtection(0) > Equipment/Runeword(1) > Astrolabe(2)
  // > TimedBuff/AuraChild(3)；同优先级按 status_skill_id 升序。
  std::vector<uint32_t> expected;
  expected.push_back(3335u);
  for (uint32_t id = 3300u; id <= 3329u; ++id) {
    expected.push_back(id);
  }
  expected.push_back(3331u);
  const auto order = CollectCapabilityStatusOrder(registry, player);
  REQUIRE(order.size() == expected.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    CHECK(order[i] == expected[i]);
  }

  CHECK(HasCapabilityStatus(registry, player, 3335u));
  CHECK(HasCapabilityStatus(registry, player, 3329u));
  CHECK(HasCapabilityStatus(registry, player, 3331u));
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3299u));
  CHECK_FALSE(HasCapabilityStatus(registry, player, 3298u));
}

TEST_CASE("[Unit] CapabilityAssembler - zero status_skill_ids arrays are safe") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  REQUIRE(LoadCapabilityStatusFixture());
  CapabilityAssembler::ResetOverflowDropCountForTests();
  entt::registry registry;

  TalentGraph graph;
  AstrolabeTalentNode node;
  node.id = 601;
  node.type = TalentNodeType::Core;
  node.status_skill_ids.clear();
  graph.nodes.emplace(node.id, node);
  AstrolabeRegistry::Get().SetGraph(graph);
  const entt::entity player = CreateCapabilityPlayer(registry);
  registry.get<AstrolabeComponent>(player).nodePoints[601] = 1;

  const entt::entity weapon =
      MakeItem(registry, ItemType::Weapon, EquipmentSlot::MainHand);
  Affix empty_affix;
  empty_affix.tier = 10;
  registry.get<ItemComponent>(weapon).affixes.push_back(empty_affix);
  registry.get<EquipmentComponent>(player)
      .slots[static_cast<size_t>(EquipmentSlot::MainHand)] = weapon;

  CapabilityAssembler::ProcessDirtyEntities(registry);
  CHECK_FALSE(registry.any_of<SkillStatusComponent>(player));
  CHECK(CapabilityAssembler::GetOverflowDropCount() == 0u);
}
