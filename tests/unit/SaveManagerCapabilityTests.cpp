#include "TestCommon.hpp"

#include <nlohmann/json.hpp>

#include "game/application/persistence/SaveManager.hpp"
#include "game/application/scene/SceneManager.hpp"
#include "game/application/states/SceneRequestProcessor.hpp"
#include "game/foundation/components/SceneContext.hpp"
#include "game/foundation/data/BiomeRegistry.hpp"
#include "game/systems/world/LevelManager.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/ActiveMechanismComponent.hpp"
#include "game/foundation/components/CapabilityDirtyComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/DynamicStatWatchComponent.hpp"
#include "game/foundation/components/EntityModifierRuntimeComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/PersistentCooldownComponent.hpp"
#include "game/foundation/components/PlayerProfile.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/SaveData.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/data/TalentData.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"
#include "game/foundation/components/ModifierContext.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"
#include "game/systems/modifier/ModifierRuntimeTypes.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

using namespace NoMoreDay;

// 角色存档保持 4：unlocked_aux_skills 为可选 JSON 键，旧档缺省为空。
static_assert(CURRENT_CHARACTER_SAVE_VERSION == 4,
              "Character save must stay v4; unlocked_aux_skills is optional.");

namespace {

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
          "target_status_skill_id": 3108,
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
    {"id": 3102, "key": "cap_rune", "default_duration": -1.0, "max_stacks": 1},
    {"id": 3103, "key": "cap_rune_other_slot", "default_duration": -1.0, "max_stacks": 1},
    {"id": 3104, "key": "cap_set_one", "default_duration": -1.0, "max_stacks": 1},
    {"id": 3105, "key": "cap_set_two", "default_duration": -1.0, "max_stacks": 1},
    {"id": 3106, "key": "cap_astrolabe", "default_duration": -1.0, "max_stacks": 1},
    {
      "id": 3107,
      "key": "timed_status",
      "default_duration": 10.0,
      "max_stacks": 3,
      "stack_policy": "AddStackAndRefresh"
    },
    {
      "id": 3108,
      "key": "aura_child_status",
      "default_duration": -1.0,
      "max_stacks": 1,
      "status_flags": 2
    },
    {"id": 3200, "key": "external_status", "default_duration": -1.0, "max_stacks": 1}
  ]
})JSON";

bool LoadCapabilityFixture() {
  static int counter = 0;
  const auto path = std::filesystem::temp_directory_path() /
                    ("nmd_save_capability_fixture_" +
                     std::to_string(++counter) + ".json");
  {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << kCapabilityStatusFixture;
  }
  const bool loaded =
      StatusSkillRegistry::Get().LoadFromJson(path.string());
  std::error_code ec;
  std::filesystem::remove(path, ec);
  return loaded;
}

class AstrolabeGraphGuard {
public:
  AstrolabeGraphGuard() : m_previous(AstrolabeRegistry::Get().GetGraph()) {}
  ~AstrolabeGraphGuard() {
    AstrolabeRegistry::Get().SetGraph(m_previous);
  }

private:
  TalentGraph m_previous;
};

SkillStatusInstance MakeStatusInstance(const uint32_t status_id,
                                       const TriggerSourceKind source_kind,
                                       const uint32_t source_id,
                                       const int16_t stacks,
                                       const int16_t max_stacks,
                                       const float duration,
                                       const float remaining,
                                       const uint32_t flags = 0) {
  SkillStatusInstance inst;
  inst.status_skill_id = status_id;
  inst.source_kind = source_kind;
  inst.source_id = source_id;
  inst.caster = entt::null;
  inst.stacks = stacks;
  inst.max_stacks = max_stacks;
  inst.duration = duration;
  inst.remaining = remaining;
  inst.status_flags = flags;
  inst.stack_policy = StatusStackPolicy::RefreshOnly;
  return inst;
}

entt::entity CreateMinimalPlayer(entt::registry &registry,
                                 const char *name = "CapabilityHero") {
  const entt::entity player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<PlayerName>(player, name);
  registry.emplace<PlayerLevel>(player, 12);
  registry.emplace<Position>(player, 10.0f, 20.0f);
  registry.emplace<PrimaryStats>(player, 20.0f, 15.0f, 10.0f, 25.0f);
  return player;
}

entt::entity FindPlayer(entt::registry &registry) {
  auto view = registry.view<PlayerTag>();
  if (view.begin() == view.end()) {
    return entt::null;
  }
  return *view.begin();
}

const SkillStatusInstance *FindStatusInstance(entt::registry &registry,
                                              const entt::entity entity,
                                              const uint32_t status_id) {
  const auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return nullptr;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    if (component->instances[i].status_skill_id == status_id) {
      return &component->instances[i];
    }
  }
  return nullptr;
}

bool HasCapabilityStatus(entt::registry &registry, const entt::entity entity,
                         const uint32_t status_id) {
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

const TriggerRule *FindRule(const TriggerRuleComponent &component,
                            const TriggerSourceKind source_kind,
                            const uint32_t source_id,
                            const uint32_t rule_id) {
  for (uint8_t i = 0; i < component.rule_count; ++i) {
    const auto &rule = component.rules[i];
    if (rule.source_kind == source_kind && rule.source_id == source_id &&
        rule.rule_id == rule_id) {
      return &rule;
    }
  }
  return nullptr;
}

MechanismInstance *FindMechanism(entt::registry &registry,
                                 const entt::entity entity,
                                 const uint32_t mechanism_id) {
  auto *component = registry.try_get<ActiveMechanismComponent>(entity);
  if (component == nullptr) {
    return nullptr;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    if (component->mechanisms[i].mechanism_id == mechanism_id) {
      return &component->mechanisms[i];
    }
  }
  return nullptr;
}

const PersistentCooldownSaveData *
FindCooldownData(const std::vector<PersistentCooldownSaveData> &entries,
                 const TriggerSourceKind kind, const uint32_t source_id,
                 const uint32_t entry_id) {
  for (const auto &entry : entries) {
    if (entry.source_kind == kind && entry.source_id == source_id &&
        entry.entry_id == entry_id) {
      return &entry;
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

void CleanupSaveFiles(const std::string &directory, const int slot) {
  std::error_code ec;
  const std::string base = directory + "/slot_" + std::to_string(slot);
  std::filesystem::remove(base + ".nmd", ec);
  std::filesystem::remove(base + ".nmd.bak", ec);
  std::filesystem::remove(base + ".nmd.tmp", ec);
}

void WriteRawBinarySave(const std::string &directory, const int slot,
                        const nlohmann::json &progressionJson,
                        const ItemStorageService &storage) {
  std::stringstream ss;
  const uint32_t mask = ContainerDirtyFlags::All & ~ContainerDirtyFlags::SharedStash;
  REQUIRE(ItemPersistenceCodec::encode(storage, ss, nullptr, mask,
                                       progressionJson.dump()));
  const std::string encoded = ss.str();
  const std::vector<uint8_t> bytes(encoded.begin(), encoded.end());
  const std::string path =
      directory + "/slot_" + std::to_string(slot) + ".nmd";
  const std::string temp =
      directory + "/slot_" + std::to_string(slot) + ".nmd.tmp";
  REQUIRE(ItemPersistenceCodec::SaveFileAtomic(path, temp, bytes, true));
}

} // namespace

TEST_CASE("[Unit] SaveManagerCapability - progression JSON roundtrip and legacy fields") {
  TestSetupScope scope;

  CharacterSaveData source;
  source.header.name = "JsonHero";
  source.header.level = 7;
  source.header.version = CURRENT_CHARACTER_SAVE_VERSION;
  source.persistent_cooldowns.push_back(
      {TriggerSourceKind::Equipment, 1001, 5001, 12.5f});
  source.persistent_cooldowns.push_back(
      {TriggerSourceKind::Capability, 3100, 0, 4.25f});
  source.timed_skill_statuses.push_back(
      {3107, TriggerSourceKind::SkillSpec, 88, 2, 10.0f, 6.5f});
  source.timed_skill_statuses.push_back(
      {3108, static_cast<TriggerSourceKind>(200), 99, 1, 3.0f, 2.0f});
  // v4 可选字段：落盘前排序去重，乱序与重复输入归一到稳定顺序。
  source.unlocked_aux_skills = {1200u, 1001u, 1200u, 1100u};

  const nlohmann::json encoded = SaveManager::BuildProgressionJson(source);
  REQUIRE(encoded.contains("persistent_cooldowns"));
  REQUIRE(encoded.contains("timed_skill_statuses"));
  REQUIRE(encoded.contains("unlocked_aux_skills"));
  CHECK(encoded.at("persistent_cooldowns").is_array());
  CHECK(encoded.at("timed_skill_statuses").is_array());
  CHECK(encoded.at("unlocked_aux_skills") ==
        nlohmann::json::array({1001u, 1100u, 1200u}));

  const CharacterSaveData decoded = SaveManager::ParseProgressionJson(encoded);
  CHECK(decoded.header.name == "JsonHero");
  CHECK(decoded.header.level == 7);
  REQUIRE(decoded.persistent_cooldowns.size() == 2u);
  CHECK(decoded.persistent_cooldowns[0].source_kind ==
        TriggerSourceKind::Equipment);
  CHECK(decoded.persistent_cooldowns[0].source_id == 1001u);
  CHECK(decoded.persistent_cooldowns[0].entry_id == 5001u);
  CHECK(decoded.persistent_cooldowns[0].remaining == doctest::Approx(12.5f));
  CHECK(decoded.persistent_cooldowns[1].source_kind ==
        TriggerSourceKind::Capability);
  CHECK(decoded.persistent_cooldowns[1].remaining == doctest::Approx(4.25f));
  REQUIRE(decoded.timed_skill_statuses.size() == 2u);
  CHECK(decoded.timed_skill_statuses[0].status_skill_id == 3107u);
  CHECK(decoded.timed_skill_statuses[0].source_kind ==
        TriggerSourceKind::SkillSpec);
  CHECK(decoded.timed_skill_statuses[0].source_id == 88u);
  CHECK(decoded.timed_skill_statuses[0].stacks == 2);
  CHECK(decoded.timed_skill_statuses[0].duration == doctest::Approx(10.0f));
  CHECK(decoded.timed_skill_statuses[0].remaining == doctest::Approx(6.5f));
  CHECK(decoded.timed_skill_statuses[1].status_skill_id == 3108u);
  CHECK(static_cast<uint8_t>(decoded.timed_skill_statuses[1].source_kind) ==
        200u);
  CHECK(decoded.unlocked_aux_skills ==
        std::vector<uint32_t>{1001u, 1100u, 1200u});

  // 旧 v4 存档缺少新字段时视为空向量。
  nlohmann::json legacy = encoded;
  legacy.erase("persistent_cooldowns");
  legacy.erase("timed_skill_statuses");
  legacy.erase("unlocked_aux_skills");
  const CharacterSaveData legacyDecoded =
      SaveManager::ParseProgressionJson(legacy);
  CHECK(legacyDecoded.persistent_cooldowns.empty());
  CHECK(legacyDecoded.timed_skill_statuses.empty());
  CHECK(legacyDecoded.unlocked_aux_skills.empty());
  CHECK(legacyDecoded.header.name == "JsonHero");
}

TEST_CASE("[Unit] SaveManagerCapability - unlocked_aux_skills v4 optional field golden fixture") {
  TestSetupScope scope;

  // 设计定案 B：角色存档版本保持 4，unlocked_aux_skills 仅作为可选键扩展。
  CHECK(CURRENT_CHARACTER_SAVE_VERSION == 4u);

  const std::string fixturePath =
      "tests/fixtures/saves/legacy_v4_missing_unlocked_aux_skills.json";
  std::ifstream fixtureStream(fixturePath);
  REQUIRE(fixtureStream.is_open());
  nlohmann::json legacyJson;
  fixtureStream >> legacyJson;
  REQUIRE_FALSE(legacyJson.contains("unlocked_aux_skills"));

  // 1) 读档：缺字段的旧 v4 黄金存档按空集合无损加载，版本保持 4。
  const CharacterSaveData legacy =
      SaveManager::ParseProgressionJson(legacyJson);
  CHECK(legacy.header.version == 4u);
  CHECK(legacy.header.name == "LegacyV4Hero");
  CHECK(legacy.header.level == 12);
  CHECK(legacy.unlocked_aux_skills.empty());

  // 2) 写回：新字段恒定写出（空集合为 []），版本保持 v5。
  const nlohmann::json rewritten = SaveManager::BuildProgressionJson(legacy);
  REQUIRE(rewritten.contains("unlocked_aux_skills"));
  CHECK(rewritten.at("unlocked_aux_skills").is_array());
  CHECK(rewritten.at("unlocked_aux_skills").empty());
  CHECK(rewritten.at("header").at("version") == 4);

  // 3) 再加载：写回后的 v5 存档仍可读取，集合仍为空。
  const CharacterSaveData reloaded =
      SaveManager::ParseProgressionJson(rewritten);
  CHECK(reloaded.header.version == 4u);
  CHECK(reloaded.unlocked_aux_skills.empty());
  CHECK(reloaded.header.name == legacy.header.name);

  // 4) CharacterSaveData::to_json/from_json 直达路径同样宽容缺键。
  nlohmann::json dtoJson;
  {
    CharacterSaveData dto;
    dto.header.name = "DtoHero";
    nlohmann::to_json(dtoJson, dto);
    REQUIRE(dtoJson.contains("unlocked_aux_skills"));
  }
  dtoJson.erase("unlocked_aux_skills");
  CharacterSaveData dtoDecoded;
  nlohmann::from_json(dtoJson, dtoDecoded);
  CHECK(dtoDecoded.header.name == "DtoHero");
  CHECK(dtoDecoded.unlocked_aux_skills.empty());
  nlohmann::json dtoRewrite;
  nlohmann::to_json(dtoRewrite, dtoDecoded);
  REQUIRE(dtoRewrite.contains("unlocked_aux_skills"));
  CHECK(dtoRewrite.at("unlocked_aux_skills").empty());

  // 5) 二进制真实路径：缺键旧档 -> 读档 -> 写回 -> 再加载。
  const std::string saveDirectory = "build/test_saves_aux_golden";
  constexpr int slot = 91;
  std::error_code ec;
  std::filesystem::create_directories(saveDirectory, ec);
  CleanupSaveFiles(saveDirectory, slot);

  ItemStorageService storage;
  WriteRawBinarySave(saveDirectory, slot, legacyJson, storage);

  tf::Executor executor;
  SaveManager saveManager;
  saveManager.Initialize(&executor);
  saveManager.SetSaveDirectory(saveDirectory);
  saveManager.SetItemStorageService(&storage);

  entt::registry firstRegistry;
  REQUIRE(saveManager.loadCharacter(firstRegistry, slot));
  const entt::entity firstPlayer = FindPlayer(firstRegistry);
  REQUIRE(firstPlayer != entt::null);
  CHECK(firstRegistry.get<PlayerName>(firstPlayer).value == "LegacyV4Hero");

  const CharacterSaveData snapshot = saveManager.createSnapshot(firstRegistry);
  CHECK(snapshot.header.version == 4u);
  CHECK(snapshot.unlocked_aux_skills.empty());

  auto future = saveManager.saveCharacterAsync(firstRegistry, slot);
  REQUIRE(future.valid());
  REQUIRE(future.get());

  // 写回文件的 progression JSON 必须包含 unlocked_aux_skills 键。
  {
    const std::string path =
        saveDirectory + "/slot_" + std::to_string(slot) + ".nmd";
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.is_open());
    std::stringstream buffer;
    buffer << in.rdbuf();
    std::stringstream stream(buffer.str(), std::ios::in | std::ios::binary);
    ItemStorageService decodedStorage;
    std::string payload;
    REQUIRE(ItemPersistenceCodec::decode(stream, decodedStorage, &payload));
    const nlohmann::json written = nlohmann::json::parse(payload);
    REQUIRE(written.contains("unlocked_aux_skills"));
    CHECK(written.at("unlocked_aux_skills").empty());
    CHECK(written.at("header").at("version") == 4);
  }

  entt::registry secondRegistry;
  SaveManager reloadManager;
  reloadManager.Initialize(&executor);
  reloadManager.SetSaveDirectory(saveDirectory);
  ItemStorageService reloadStorage;
  reloadManager.SetItemStorageService(&reloadStorage);
  REQUIRE(reloadManager.loadCharacter(secondRegistry, slot));
  REQUIRE(FindPlayer(secondRegistry) != entt::null);
  const CharacterSaveData second = reloadManager.createSnapshot(secondRegistry);
  CHECK(second.header.version == 4u);
  CHECK(second.unlocked_aux_skills.empty());

  CleanupSaveFiles(saveDirectory, slot);
}

TEST_CASE("[Unit] SaveManagerCapability - unlocked_aux_skills v4 optional field") {
  TestSetupScope scope;

  // 乱序且重复的输入在写出时排序去重，保证存档字节稳定。
  CharacterSaveData source;
  source.header.name = "AuxHero";
  source.header.version = CURRENT_CHARACTER_SAVE_VERSION;
  source.unlocked_aux_skills = {1005u, 1001u, 1005u, 1010u, 1001u};

  const nlohmann::json encoded = SaveManager::BuildProgressionJson(source);
  REQUIRE(encoded.contains("unlocked_aux_skills"));
  CHECK(encoded.at("unlocked_aux_skills").is_array());
  CHECK(encoded.at("unlocked_aux_skills").get<std::vector<uint32_t>>() ==
        std::vector<uint32_t>{1001u, 1005u, 1010u});

  const CharacterSaveData decoded = SaveManager::ParseProgressionJson(encoded);
  CHECK(decoded.unlocked_aux_skills ==
        std::vector<uint32_t>{1001u, 1005u, 1010u});

  // 黄金夹具：旧 v4 缺字段 -> 读档为空 -> 写回仍然 v4 -> 再加载仍为空。
  nlohmann::json legacy = encoded;
  legacy.erase("unlocked_aux_skills");
  const CharacterSaveData legacyDecoded =
      SaveManager::ParseProgressionJson(legacy);
  CHECK(legacyDecoded.unlocked_aux_skills.empty());
  const nlohmann::json rewritten =
      SaveManager::BuildProgressionJson(legacyDecoded);
  CHECK(rewritten.at("header").at("version").get<uint32_t>() ==
        CURRENT_CHARACTER_SAVE_VERSION);
  REQUIRE(rewritten.contains("unlocked_aux_skills"));
  CHECK(rewritten.at("unlocked_aux_skills").empty());
  const CharacterSaveData reloaded = SaveManager::ParseProgressionJson(rewritten);
  CHECK(reloaded.unlocked_aux_skills.empty());

  // CharacterSaveData 自身的 JSON 路径同步支持该可选字段。
  const nlohmann::json dtoJson = source;
  REQUIRE(dtoJson.contains("unlocked_aux_skills"));
  CHECK(dtoJson.at("unlocked_aux_skills").get<std::vector<uint32_t>>() ==
        std::vector<uint32_t>{1001u, 1005u, 1010u});
  const CharacterSaveData dtoDecoded = dtoJson.get<CharacterSaveData>();
  CHECK(dtoDecoded.unlocked_aux_skills ==
        std::vector<uint32_t>{1001u, 1005u, 1010u});

  nlohmann::json legacyDto = dtoJson;
  legacyDto.erase("unlocked_aux_skills");
  const CharacterSaveData legacyDtoDecoded =
      legacyDto.get<CharacterSaveData>();
  CHECK(legacyDtoDecoded.unlocked_aux_skills.empty());
}

TEST_CASE("[Unit] SaveManagerCapability - createSnapshot filters cooldowns and timed statuses") {
  TestSetupScope scope;
  REQUIRE(LoadCapabilityFixture());

  entt::registry registry;
  const entt::entity player = CreateMinimalPlayer(registry);

  auto &cooldowns =
      registry.emplace<PersistentCooldownComponent>(player);
  cooldowns.slots[0] = {TriggerSourceKind::Equipment, 1001, 5001, 12.5f};
  cooldowns.slots[1] = {TriggerSourceKind::Astrolabe, 501, 5002, 0.0f};
  cooldowns.slots[2] = {TriggerSourceKind::Equipment, 1002, 5003, -1.0f};
  cooldowns.slots[3] = {static_cast<TriggerSourceKind>(200), 1003, 5004, 3.0f};
  cooldowns.slots[4] = {TriggerSourceKind::Capability, 3100, 0, 4.5f};
  cooldowns.count = 5;

  auto &statuses = registry.emplace<SkillStatusComponent>(player);
  statuses.instances[0] = MakeStatusInstance(
      3107, TriggerSourceKind::SkillSpec, 100, 2, 3, 10.0f, 7.5f);
  statuses.instances[1] = MakeStatusInstance(
      3100, TriggerSourceKind::Capability, 0, 1, 3, -1.0f, -1.0f);
  // 定义标记为 aura child 的限时状态不写入。
  statuses.instances[2] = MakeStatusInstance(
      3108, TriggerSourceKind::SkillSpec, 101, 1, 1, 10.0f, 5.0f);
  // 实例标记为 aura child 的限时状态不写入。
  statuses.instances[3] = MakeStatusInstance(
      3107, TriggerSourceKind::SkillSpec, 102, 1, 3, 10.0f, 5.0f,
      ToStatusFlagsMask(StatusFlags::IsAuraChild));
  statuses.instances[4] = MakeStatusInstance(
      3107, TriggerSourceKind::SkillSpec, 103, 1, 3, 10.0f, 0.0f);
  statuses.instances[5] = MakeStatusInstance(
      3107, TriggerSourceKind::SkillSpec, 104, 1, 3, 0.0f, 0.0f);
  statuses.instances[6] =
      MakeStatusInstance(3107, static_cast<TriggerSourceKind>(200), 105, 1, 3,
                         10.0f, 5.0f);
  statuses.count = 7;

  SaveManager saveManager;
  const CharacterSaveData snapshot = saveManager.createSnapshot(registry);

  REQUIRE(snapshot.persistent_cooldowns.size() == 2u);
  const auto *valid_cooldown = FindCooldownData(
      snapshot.persistent_cooldowns, TriggerSourceKind::Equipment, 1001, 5001);
  REQUIRE(valid_cooldown != nullptr);
  CHECK(valid_cooldown->remaining == doctest::Approx(12.5f));
  const auto *capability_cooldown = FindCooldownData(
      snapshot.persistent_cooldowns, TriggerSourceKind::Capability, 3100, 0);
  REQUIRE(capability_cooldown != nullptr);
  CHECK(capability_cooldown->remaining == doctest::Approx(4.5f));
  CHECK(FindCooldownData(snapshot.persistent_cooldowns,
                         TriggerSourceKind::Astrolabe, 501, 5002) == nullptr);
  CHECK(FindCooldownData(snapshot.persistent_cooldowns,
                         TriggerSourceKind::Equipment, 1002, 5003) == nullptr);

  REQUIRE(snapshot.timed_skill_statuses.size() == 1u);
  const auto &timed = snapshot.timed_skill_statuses.front();
  CHECK(timed.status_skill_id == 3107u);
  CHECK(timed.source_kind == TriggerSourceKind::SkillSpec);
  CHECK(timed.source_id == 100u);
  CHECK(timed.stacks == 2);
  CHECK(timed.duration == doctest::Approx(10.0f));
  CHECK(timed.remaining == doctest::Approx(7.5f));
}

TEST_CASE("[Unit] SaveManagerCapability - restore filters invalid entries and clears caster") {
  TestSetupScope scope;
  REQUIRE(LoadCapabilityFixture());

  CharacterSaveData data;
  data.header.version = CURRENT_CHARACTER_SAVE_VERSION;
  data.persistent_cooldowns = {
      {TriggerSourceKind::Equipment, 1001, 5, 8.0f},
      {TriggerSourceKind::Equipment, 1001, 6, 0.0f},
      {TriggerSourceKind::Equipment, 1001, 7, -1.0f},
      {TriggerSourceKind::Equipment, 1001, 8,
       std::numeric_limits<float>::quiet_NaN()},
      {TriggerSourceKind::None, 1001, 9, 3.0f},
      {static_cast<TriggerSourceKind>(200), 1001, 10, 3.0f},
  };

  data.timed_skill_statuses = {
      // 合法条目：剩余时间超过时长时应被钳制，层数超过 max_stacks 时被钳制。
      {3107, TriggerSourceKind::SkillSpec, 9, 99, 10.0f, 20.0f},
      // aura child 定义状态跳过。
      {3108, TriggerSourceKind::SkillSpec, 10, 1, 10.0f, 5.0f},
      // 未注册状态跳过。
      {9999, TriggerSourceKind::SkillSpec, 11, 1, 10.0f, 5.0f},
      // 常驻/非正时长/非正剩余时间跳过。
      {3107, TriggerSourceKind::SkillSpec, 12, 1, -1.0f, -1.0f},
      {3107, TriggerSourceKind::SkillSpec, 13, 1, 10.0f, 0.0f},
      {3107, TriggerSourceKind::SkillSpec, 14, 1, 0.0f, 0.0f},
      // 非法来源类型跳过。
      {3107, static_cast<TriggerSourceKind>(200), 15, 1, 10.0f, 5.0f},
  };

  SaveManager saveManager;
  entt::registry registry;
  saveManager.restoreFromSnapshot(registry, data);

  const entt::entity player = FindPlayer(registry);
  REQUIRE(player != entt::null);

  const auto *cooldown =
      registry.try_get<PersistentCooldownComponent>(player);
  REQUIRE(cooldown != nullptr);
  CHECK(cooldown->ClampedCount() == 1u);
  float remaining = 0.0f;
  CHECK(PersistentCooldownService::GetRemaining(
      registry, player, TriggerSourceKind::Equipment, 1001, 5, remaining));
  CHECK(remaining == doctest::Approx(8.0f));
  CHECK_FALSE(PersistentCooldownService::GetRemaining(
      registry, player, TriggerSourceKind::Equipment, 1001, 6, remaining));
  CHECK_FALSE(PersistentCooldownService::GetRemaining(
      registry, player, TriggerSourceKind::Equipment, 1001, 9, remaining));

  const auto *statuses = registry.try_get<SkillStatusComponent>(player);
  REQUIRE(statuses != nullptr);
  CHECK(statuses->ClampedCount() == 1u);
  const SkillStatusInstance *restored = FindStatusInstance(registry, player, 3107);
  REQUIRE(restored != nullptr);
  CHECK(restored->source_kind == TriggerSourceKind::SkillSpec);
  CHECK(restored->source_id == 9u);
  CHECK(restored->caster == entt::null);
  CHECK(restored->stacks == 3);
  CHECK(restored->max_stacks == 3);
  CHECK(restored->duration == doctest::Approx(10.0f));
  CHECK(restored->remaining == doctest::Approx(10.0f));
  CHECK(FindStatusInstance(registry, player, 3108) == nullptr);
  CHECK(FindStatusInstance(registry, player, 9999) == nullptr);
  CHECK(registry.any_of<StatsDirty>(player));
}

TEST_CASE("[Unit] SaveManagerCapability - loadCharacter restores cooldowns timed statuses and rebuilds capabilities") {
  TestSetupScope scope;
  AstrolabeGraphGuard graph_guard;
  REQUIRE(LoadCapabilityFixture());
  ItemTemplateRegistry::Instance().initializeDefaults();

  const std::string save_directory = "build/test_saves_capability_b2";
  std::error_code ec;
  std::filesystem::create_directories(save_directory, ec);
  constexpr int slot = 81;
  CleanupSaveFiles(save_directory, slot);

  // 构造装备侧表：授予 3101/3102，并挂一个 UMR 记录。
  ItemStorageService sourceStorage;
  sourceStorage.setGold(4321);
  ItemInstance sword;
  sword.instanceId = 7001;
  sword.baseId = 1001;
  sword.quantity = 1;
  sword.rarity = 2;
  sword.itemLevel = 20;
  sword.attack = 66.0f;
  const ItemHandle swordHandle = sourceStorage.getStoreMutable().create(sword);
  REQUIRE(static_cast<bool>(swordHandle));
  ItemSideTableData side;
  side.status_skill_ids = {3101, 3102};
  side.modifier_record_ids = {920001};
  sourceStorage.getStoreMutable().setSideTable(swordHandle, side);
  sourceStorage.setSlotHandle(
      SlotRef{ContainerKind::Equipment,
              static_cast<uint8_t>(EquipmentSlot::MainHand), 0, 0},
      swordHandle);

  // 星盘节点授予 3100 与 3106。
  TalentGraph graph;
  AstrolabeTalentNode node;
  node.id = 501;
  node.type = TalentNodeType::Major;
  node.status_skill_ids = {3100, 3106};
  graph.nodes.emplace(node.id, node);
  AstrolabeRegistry::Get().SetGraph(graph);

  entt::registry sourceRegistry;
  const entt::entity sourcePlayer = CreateMinimalPlayer(sourceRegistry);
  auto &sourceEquipment =
      sourceRegistry.emplace<EquipmentComponent>(sourcePlayer);
  sourceEquipment.slots.fill(entt::null);
  auto &sourceAstrolabe =
      sourceRegistry.emplace<AstrolabeComponent>(sourcePlayer);
  sourceAstrolabe.nodePoints[501] = 1;
  sourceAstrolabe.activated_nodes.insert(501);

  SkillStatusApplyParams timedParams;
  timedParams.status_skill_id = 3107;
  timedParams.source_kind = TriggerSourceKind::SkillSpec;
  timedParams.source_id = 77;
  timedParams.caster = sourcePlayer;
  timedParams.stacks = 2;
  timedParams.max_stacks = 3;
  timedParams.duration = 10.0f;
  timedParams.remaining = 6.5f;
  timedParams.status_flags = 0;
  timedParams.stack_policy = StatusStackPolicy::AddStackAndRefresh;
  REQUIRE(SkillStatusService::ApplyStatus(sourceRegistry, sourcePlayer,
                                          timedParams));

  REQUIRE(PersistentCooldownService::SetCooldown(
      sourceRegistry, sourcePlayer, TriggerSourceKind::StatusSkill, 3100, 5001,
      7.5f));
  auto &sourceCooldowns =
      sourceRegistry.get<PersistentCooldownComponent>(sourcePlayer);
  REQUIRE(sourceCooldowns.ClampedCount() <
          PersistentCooldownComponent::kMaxEntries);
  sourceCooldowns.slots[sourceCooldowns.count++] = {
      TriggerSourceKind::Equipment, 1001, 999, 0.0f};

  tf::Executor executor;
  SaveManager saveManager;
  saveManager.Initialize(&executor);
  saveManager.SetSaveDirectory(save_directory);
  saveManager.SetItemStorageService(&sourceStorage);

  auto future = saveManager.saveCharacterAsync(sourceRegistry, slot);
  REQUIRE(future.valid());
  REQUIRE(future.get());

  entt::registry loadedRegistry;
  ItemStorageService loadedStorage;
  saveManager.SetItemStorageService(&loadedStorage);
  REQUIRE(saveManager.loadCharacter(loadedRegistry, slot));

  const entt::entity loadedPlayer = FindPlayer(loadedRegistry);
  REQUIRE(loadedPlayer != entt::null);

  // 装备单轨存储与 ECS 投影均应存在。
  const ItemHandle loadedSword = loadedStorage.getSlotHandle(
      SlotRef{ContainerKind::Equipment,
              static_cast<uint8_t>(EquipmentSlot::MainHand), 0, 0});
  REQUIRE(static_cast<bool>(loadedSword));
  const auto &loadedEquipment =
      loadedRegistry.get<EquipmentComponent>(loadedPlayer);
  const entt::entity projectedSword =
      loadedEquipment.slots[static_cast<size_t>(EquipmentSlot::MainHand)];
  REQUIRE(projectedSword != entt::null);
  REQUIRE(loadedRegistry.valid(projectedSword));
  const auto &item = loadedRegistry.get<ItemComponent>(projectedSword);
  CHECK(item.baseId == 1001u);
  bool hasSideAffix = false;
  for (const auto &affix : item.affixes) {
    if (std::find(affix.status_skill_ids.begin(),
                  affix.status_skill_ids.end(), 3101u) !=
            affix.status_skill_ids.end() &&
        std::find(affix.status_skill_ids.begin(),
                  affix.status_skill_ids.end(), 3102u) !=
            affix.status_skill_ids.end()) {
      hasSideAffix = true;
    }
  }
  CHECK(hasSideAffix);

  // 装备+星盘授予的常驻状态由 CapabilityAssembler 重建。
  CHECK(HasCapabilityStatus(loadedRegistry, loadedPlayer, 3100));
  CHECK(HasCapabilityStatus(loadedRegistry, loadedPlayer, 3101));
  CHECK(HasCapabilityStatus(loadedRegistry, loadedPlayer, 3102));
  CHECK(HasCapabilityStatus(loadedRegistry, loadedPlayer, 3106));
  CHECK_FALSE(HasCapabilityStatus(loadedRegistry, loadedPlayer, 3103));
  CHECK(HasCapabilityStatus(loadedRegistry, loadedPlayer, 3100));
  const SkillStatusInstance *auraStatus =
      FindStatusInstance(loadedRegistry, loadedPlayer, 3100);
  REQUIRE(auraStatus != nullptr);
  CHECK(auraStatus->source_kind == TriggerSourceKind::Capability);
  CHECK(auraStatus->duration < 0.0f);

  // 限时状态保留字段且 caster 不悬空。
  const SkillStatusInstance *timedRestored =
      FindStatusInstance(loadedRegistry, loadedPlayer, 3107);
  REQUIRE(timedRestored != nullptr);
  CHECK(timedRestored->source_kind == TriggerSourceKind::SkillSpec);
  CHECK(timedRestored->source_id == 77u);
  CHECK(timedRestored->stacks == 2);
  CHECK(timedRestored->duration == doctest::Approx(10.0f));
  CHECK(timedRestored->remaining == doctest::Approx(6.5f));
  CHECK(timedRestored->caster == entt::null);

  // 规则与机制重建。
  const auto *rules = loadedRegistry.try_get<TriggerRuleComponent>(loadedPlayer);
  REQUIRE(rules != nullptr);
  const TriggerRule *auraRule = FindRule(
      *rules, TriggerSourceKind::StatusSkill, 3100, 5001);
  REQUIRE(auraRule != nullptr);
  CHECK(auraRule->action_kind == TriggerActionKind::CastSkill);
  CHECK(auraRule->current_cooldown == doctest::Approx(7.5f));
  const TriggerRule *interceptRule = FindRule(
      *rules, TriggerSourceKind::StatusSkill, 3100, 5002);
  REQUIRE(interceptRule != nullptr);
  CHECK(interceptRule->action_kind == TriggerActionKind::InterceptLethal);
  CHECK(interceptRule->listen_event == CombatEventType::Count);
  const TriggerRule *secondRule = FindRule(
      *rules, TriggerSourceKind::StatusSkill, 3101, 5003);
  REQUIRE(secondRule != nullptr);
  CHECK(secondRule->action_kind == TriggerActionKind::ApplyStatusSkill);

  auto *auraMechanism = FindMechanism(loadedRegistry, loadedPlayer, 1);
  REQUIRE(auraMechanism != nullptr);
  CHECK(auraMechanism->source_kind == TriggerSourceKind::StatusSkill);
  CHECK(auraMechanism->source_id == 3100u);
  CHECK(auraMechanism->owner == loadedPlayer);
  CHECK(auraMechanism->kind == StatusMechanismKind::AuraEmitter);
  auto *stanceMechanism = FindMechanism(loadedRegistry, loadedPlayer, 2);
  REQUIRE(stanceMechanism != nullptr);
  CHECK(stanceMechanism->source_id == 3101u);
  CHECK(stanceMechanism->kind == StatusMechanismKind::StanceAccumulator);

  // 持久化冷却恢复并过滤非正条目。
  float restoredCooldown = 0.0f;
  CHECK(PersistentCooldownService::GetRemaining(
      loadedRegistry, loadedPlayer, TriggerSourceKind::StatusSkill, 3100, 5001,
      restoredCooldown));
  CHECK(restoredCooldown == doctest::Approx(7.5f));
  CHECK_FALSE(PersistentCooldownService::GetRemaining(
      loadedRegistry, loadedPlayer, TriggerSourceKind::Equipment, 1001, 999,
      restoredCooldown));

  // 加载最后应标记 StatsDirty。
  CHECK(loadedRegistry.any_of<StatsDirty>(loadedPlayer));

  // 下游补挂 UMR 记录后，能力重建应刷新 DynamicStatWatch。
  ModifierRuntimeRestoreGuard runtimeGuard;
  const uint32_t recordId = 920001u;
  REQUIRE(ModifierRuntimeRegistry::Get().LoadFromBytes(BuildWatchBlob(
      recordId,
      static_cast<uint16_t>(ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT),
      static_cast<uint32_t>(DynamicSourceKind::MissingHpPercent),
      static_cast<uint16_t>(ModifierOpFlags::ScaleByDynamicSource),
      static_cast<uint32_t>(ModifierConditionFlags::LowHealth))));
  auto &umr =
      loadedRegistry.get_or_emplace<EntityModifierRuntimeComponent>(loadedPlayer);
  REQUIRE(umr.Add({recordId, false, 0.0f, kAllStatTargets}));
  CapabilityAssembler::Rebuild(loadedRegistry, loadedPlayer);
  const auto *watch =
      loadedRegistry.try_get<DynamicStatWatchComponent>(loadedPlayer);
  REQUIRE(watch != nullptr);
  CHECK(watch->watch_mask == (DynamicStatWatch::kWatchMissingHpPercent |
                              DynamicStatWatch::kWatchLowHealth));

  CleanupSaveFiles(save_directory, slot);
}

TEST_CASE("[Unit] SaveManagerCapability - loadCharacter compatibility and error paths") {
  TestSetupScope scope;
  REQUIRE(LoadCapabilityFixture());

  const std::string save_directory = "build/test_saves_capability_b2";
  std::error_code ec;
  std::filesystem::create_directories(save_directory, ec);
  constexpr int legacySlot = 82;
  constexpr int registrySlot = 83;
  constexpr int corruptSlot = 84;
  CleanupSaveFiles(save_directory, legacySlot);
  CleanupSaveFiles(save_directory, registrySlot);
  CleanupSaveFiles(save_directory, corruptSlot);

  SaveManager saveManager;
  saveManager.SetSaveDirectory(save_directory);

  // 旧 v4 缺字段存档在未加载状态注册表时仍可加载。
  StatusSkillRegistry::Get().Clear();
  CharacterSaveData legacy;
  legacy.header.version = CURRENT_CHARACTER_SAVE_VERSION;
  legacy.header.name = "LegacyHero";
  legacy.header.level = 3;
  nlohmann::json legacyJson = SaveManager::BuildProgressionJson(legacy);
  legacyJson.erase("persistent_cooldowns");
  legacyJson.erase("timed_skill_statuses");
  ItemStorageService emptyStorage;
  WriteRawBinarySave(save_directory, legacySlot, legacyJson, emptyStorage);

  entt::registry legacyRegistry;
  ItemStorageService legacyLoadedStorage;
  saveManager.SetItemStorageService(&legacyLoadedStorage);
  REQUIRE(saveManager.loadCharacter(legacyRegistry, legacySlot));
  const entt::entity legacyPlayer = FindPlayer(legacyRegistry);
  REQUIRE(legacyPlayer != entt::null);
  CHECK(legacyRegistry.get<PlayerName>(legacyPlayer).value == "LegacyHero");

  // 新字段非空但注册表未加载时应拒绝，且不破坏现有状态。
  CharacterSaveData needsRegistry;
  needsRegistry.header.version = CURRENT_CHARACTER_SAVE_VERSION;
  needsRegistry.header.name = "RegistryHero";
  needsRegistry.timed_skill_statuses.push_back(
      {3107, TriggerSourceKind::SkillSpec, 1, 1, 10.0f, 5.0f});
  const nlohmann::json registryJson =
      SaveManager::BuildProgressionJson(needsRegistry);
  WriteRawBinarySave(save_directory, registrySlot, registryJson, emptyStorage);

  entt::registry rejectedRegistry;
  REQUIRE_FALSE(saveManager.loadCharacter(rejectedRegistry, registrySlot));
  CHECK(FindPlayer(rejectedRegistry) == entt::null);

  // 加载注册表后同一存档可正常读取。
  REQUIRE(LoadCapabilityFixture());
  entt::registry acceptedRegistry;
  REQUIRE(saveManager.loadCharacter(acceptedRegistry, registrySlot));
  const entt::entity acceptedPlayer = FindPlayer(acceptedRegistry);
  REQUIRE(acceptedPlayer != entt::null);
  CHECK(acceptedRegistry.get<PlayerName>(acceptedPlayer).value == "RegistryHero");

  // 损坏文件仍被拒绝。
  {
    const std::string corruptPath =
        save_directory + "/slot_" + std::to_string(corruptSlot) + ".nmd";
    std::ofstream out(corruptPath, std::ios::binary | std::ios::trunc);
    out << "not-a-valid-save-file";
  }
  entt::registry corruptRegistry;
  CHECK_FALSE(saveManager.loadCharacter(corruptRegistry, corruptSlot));
  CHECK(FindPlayer(corruptRegistry) == entt::null);

  CleanupSaveFiles(save_directory, legacySlot);
  CleanupSaveFiles(save_directory, registrySlot);
  CleanupSaveFiles(save_directory, corruptSlot);
}

namespace NoMoreDay {

TEST_CASE("[Unit] SceneRequestProcessor 依次消费存档与场景请求") {
  ::TestSetupScope scope;
  BiomeRegistry::Get().LoadFromJSON("assets/data/biomes.json");

  entt::registry registry;
  LevelManager levelManager;
  SceneManager sceneManager(levelManager, registry);
  SaveManager saveManager;

  const entt::entity player = registry.create();
  registry.emplace<PendingSaveRequest>(player, PendingSaveRequest{0});
  registry.emplace<PendingSceneTransition>(
      player, PendingSceneTransition{BiomeID::Town, 1, EntranceId::Start});

  const SceneRequestProcessResult result =
      ProcessPendingSceneRequests(registry, &sceneManager, &saveManager);
  CHECK(result.processedSaves == 1);
  CHECK(result.processedTransitions == 1);
  CHECK_FALSE(registry.all_of<PendingSaveRequest>(player));
  CHECK_FALSE(registry.all_of<PendingSceneTransition>(player));
  CHECK(sceneManager.IsTransitioning());
}

} // namespace NoMoreDay
