#include "game/foundation/data/TagRegistry.hpp"
#include "BenchmarkUtils.hpp"
#include "TestCommon.hpp"

#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/SharedContext.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/ActiveMechanismComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DynamicStatWatchComponent.hpp"
#include "game/foundation/components/EntityModifierRuntimeComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/stats/AttributePipeline.hpp"
#include "game/foundation/stats/EntityModifierState.hpp"
#include "game/systems/modifier/ModifierEvaluator.hpp"
#include "game/systems/combat/EffectSystem.hpp"
#include "game/systems/combat/MovementStanceSystem.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/PassiveMechanismSystem.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include "game/systems/skill/ProjectileSystem.hpp"
#include "game/systems/combat/VisualFXSystem.hpp"
#include "game/systems/vfx/GhostSystem.hpp"
#include "game/systems/vfx/VFXSequencerSystem.hpp"

#include "engine/vfx/VFXPlayerComponent.hpp"
#include "engine/vfx/VFXSequenceManager.hpp"
#include "engine/render/MaterialManager.hpp"

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace NoMoreDay::tests {
namespace skill_framework_v2_benchmark_detail {

constexpr float kDt = 1.0f / 60.0f;
constexpr int kWarmupFrames = 10;
constexpr int kSampleFrames = 300;
constexpr int kSampleRounds = 5;
constexpr int kMonsterCount = 1000;
constexpr size_t kAuraEmitterCount = 1;
constexpr int kFormalStatusCount = 7;
constexpr int kSyntheticStatusCount = 20;
constexpr int kExpectedStatusCount = kFormalStatusCount + kSyntheticStatusCount;
constexpr int kExpectedRuleCount = 24;
constexpr int kExpectedMechanismCount = 16;
constexpr int kExpectedUmrRecordCount = 3;

static_assert(kSampleFrames % kSampleRounds == 0);

const std::array<uint32_t, kFormalStatusCount> kFormalStatusIds = {
    3001u, 3002u, 3003u, 3004u, 3005u, 3006u, 3008u};

// 合成状态与触发规则使用正式数据尚未占用的高段 ID，避免与资源文件冲突。
constexpr uint32_t kSyntheticStatusIdBase = 3900u;
constexpr uint32_t kSyntheticRuleIdBase = 9501u;

const std::array<uint32_t, 13> kFormalAuxSkillIds = {
    1001u, 1002u, 1003u, 1004u, 1005u, 1006u, 1007u,
    1008u, 1009u, 1010u, 2001u, 2002u, 2003u};

std::vector<uint32_t> AllFixtureStatusIds() {
  std::vector<uint32_t> ids(kFormalStatusIds.begin(), kFormalStatusIds.end());
  for (int i = 0; i < kSyntheticStatusCount; ++i) {
    ids.push_back(kSyntheticStatusIdBase + static_cast<uint32_t>(i));
  }
  return ids;
}

// 生成满配夹具所需的状态定义：20 个基准专用状态补齐 24-28 条触发规则与 16 个
// 活跃机制槽位，同时复用正式光环子状态 3008 与正式状态 3003，保持正式数据链路不变。
std::string BuildSyntheticStatusesJson() {
  std::ostringstream out;
  for (int i = 0; i < kSyntheticStatusCount; ++i) {
    const uint32_t id = kSyntheticStatusIdBase + static_cast<uint32_t>(i);
    const uint32_t rule_id =
        kSyntheticRuleIdBase + static_cast<uint32_t>(i);
    if (i > 0) {
      out << ",";
    }
    out << "{\"id\":" << id << ",\"key\":\"status_benchmark_synthetic_"
        << id << "\",\"name_key\":\"Benchmark Synthetic Status "
        << id << "\",\"category\":\"EquipmentAffix\",\"is_debuff\":false,"
        << "\"default_duration\":-1.0,\"max_stacks\":1,"
        << "\"stack_policy\":\"RefreshOnly\",\"modifier_record_ids\":[],"
        << "\"triggers\":[{\"rule_id\":" << rule_id
        << ",\"listen_event\":\"OnSkillHit\",\"action\":\"ModifyStatusStacks\","
        << "\"base_chance\":1.0,\"internal_cooldown\":0.0,"
        << "\"target_status_skill_id\":" << id
        << ",\"status_stack_delta\":1,\"target_mode\":\"Self\"}],"
        << "\"mechanisms\":[";
    if (i < 14) {
      // 周期脉冲回刷状态自身来源，避免新增独立状态实例撑爆 32 槽状态容量。
      const uint32_t mechanism_id = id * 100u + 1u;
      out << "{\"mechanism_id\":" << mechanism_id
          << ",\"kind\":\"PeriodicPulse\",\"interval\":1.0,"
          << "\"decay_delay\":0.0,\"max_stacks\":1,"
          << "\"target_status_skill_id\":" << id << ","
          << "\"target_mode\":\"Self\",\"faction\":\"Any\"}";
    }
    out << "]}";
  }
  return out.str();
}

void LoadCombinedStatusRegistry() {
  std::ifstream in("assets/data/status_skills.json", std::ios::binary);
  REQUIRE_MESSAGE(in.is_open(), "failed to open assets/data/status_skills.json");
  std::string jsonText((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
  REQUIRE_MESSAGE(!jsonText.empty(), "status_skills.json is empty");
  const size_t arrayEnd = jsonText.rfind(']');
  REQUIRE_MESSAGE(arrayEnd != std::string::npos,
                  "status_skills.json missing status array terminator");
  jsonText.insert(arrayEnd, "," + BuildSyntheticStatusesJson());

  const std::filesystem::path combinedPath =
      std::filesystem::temp_directory_path() /
      "nmd_skill_framework_v2_benchmark_statuses.json";
  {
    std::ofstream out(combinedPath, std::ios::binary | std::ios::trunc);
    REQUIRE_MESSAGE(out.is_open(), "failed to create combined benchmark status file");
    out.write(jsonText.data(), static_cast<std::streamsize>(jsonText.size()));
    REQUIRE_MESSAGE(out.good(), "failed to write combined benchmark status file");
  }
  const bool loaded =
      StatusSkillRegistry::Get().LoadFromJson(combinedPath.string());
  std::error_code ec;
  std::filesystem::remove(combinedPath, ec);
  REQUIRE_MESSAGE(loaded, "failed to load combined benchmark status registry");
}

void LoadFormalData() {
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE_MESSAGE(SkillRegistry::Get().GetSkill(1u) != nullptr,
                  "formal skill data failed to load (missing skill 1)");
  REQUIRE_MESSAGE(SkillRegistry::Get().LoadAuxSkillsFromJson(
                      "assets/data/aux_skills.json"),
                  "failed to load assets/data/aux_skills.json");
  for (const uint32_t auxId : kFormalAuxSkillIds) {
    REQUIRE_MESSAGE(SkillRegistry::Get().GetSkill(auxId) != nullptr,
                    "formal aux skill missing after load");
  }
  LoadCombinedStatusRegistry();
  for (const uint32_t statusId : AllFixtureStatusIds()) {
    REQUIRE_MESSAGE(StatusSkillRegistry::Get().Get(statusId) != nullptr,
                    "status definition missing after combined load");
  }
  SkillBehaviorRegistry::Initialize();
  CombatEventDispatcher::Init();
  SkillSystem::InitHooks();
  REQUIRE_MESSAGE(ReloadModifierRuntimeFromAsset(),
                  "failed to reload modifier runtime asset");
}

void ApplyStatus(entt::registry &registry, entt::entity target,
                 uint32_t status_id) {
  const auto *def = StatusSkillRegistry::Get().Get(status_id);
  REQUIRE_MESSAGE(def != nullptr,
                  "benchmark status definition missing before apply");
  SkillStatusApplyParams params;
  params.status_skill_id = status_id;
  params.source_kind = TriggerSourceKind::StatusSkill;
  // 3008 为 3006 光环子状态，手动施加以 3006 为来源，与机制刷新复用同一实例。
  params.source_id = status_id == 3008u ? 3006u : status_id;
  params.caster = target;
  params.stacks = 1;
  params.max_stacks = def->max_stacks > 0 ? def->max_stacks : 1;
  params.duration = def->default_duration;
  params.remaining = -1.0f;
  params.status_flags = def->status_flags;
  params.stack_policy = def->stack_policy;
  REQUIRE_MESSAGE(SkillStatusService::ApplyStatus(registry, target, params),
                  "failed to apply benchmark status");
}

// 校验满配运行时计数，避免夹具退化为“空跑”却仍通过性能阈值。
void AssertFullLoad(const entt::registry &registry, entt::entity entity,
                    const char *label) {
  const auto *statuses = registry.try_get<SkillStatusComponent>(entity);
  REQUIRE_MESSAGE(statuses != nullptr, label);
  CHECK_MESSAGE(static_cast<int>(statuses->ClampedCount()) ==
                    kExpectedStatusCount,
                label);
  for (const uint32_t statusId : AllFixtureStatusIds()) {
    CHECK_MESSAGE(statuses->FindById(statusId) != nullptr, label);
  }
  for (const uint32_t statusId : kFormalStatusIds) {
    CHECK_MESSAGE(SkillStatusService::HasStatus(registry, entity, statusId),
                  label);
  }

  const auto *rules = registry.try_get<TriggerRuleComponent>(entity);
  REQUIRE_MESSAGE(rules != nullptr, label);
  CHECK_MESSAGE(static_cast<int>(rules->rule_count) == kExpectedRuleCount,
                label);
  CHECK_MESSAGE(rules->active_event_mask != 0u, label);

  const auto *mechanisms = registry.try_get<ActiveMechanismComponent>(entity);
  REQUIRE_MESSAGE(mechanisms != nullptr, label);
  CHECK_MESSAGE(static_cast<int>(mechanisms->ClampedCount()) ==
                    kExpectedMechanismCount,
                label);
  size_t auraCount = 0;
  for (uint8_t i = 0; i < mechanisms->ClampedCount(); ++i) {
    const MechanismInstance &inst = mechanisms->mechanisms[i];
    if (inst.kind == StatusMechanismKind::AuraEmitter) {
      ++auraCount;
    }
  }
  CHECK_MESSAGE(auraCount == kAuraEmitterCount, label);

  const auto *umr = registry.try_get<EntityModifierRuntimeComponent>(entity);
  REQUIRE_MESSAGE(umr != nullptr, label);
  CHECK_MESSAGE(static_cast<int>(umr->count) == kExpectedUmrRecordCount, label);
  const std::span<const ModifierRecordRequest> requests = umr->Requests();
  REQUIRE_MESSAGE(requests.size() == kExpectedUmrRecordCount, label);
  bool has3003 = false;
  bool has3005 = false;
  bool has3006 = false;
  for (const ModifierRecordRequest &request : requests) {
    has3003 = has3003 || request.record_id == 5003003u;
    has3005 = has3005 || request.record_id == 5003005u;
    has3006 = has3006 || request.record_id == 5003006u;
  }
  CHECK_MESSAGE(has3003, label);
  CHECK_MESSAGE(has3005, label);
  CHECK_MESSAGE(has3006, label);

  const auto *equipment = registry.try_get<EquipmentComponent>(entity);
  REQUIRE_MESSAGE(equipment != nullptr, label);
  constexpr std::array<EquipmentSlot, 10> kAllSlots = {
      EquipmentSlot::MainHand, EquipmentSlot::OffHand, EquipmentSlot::Head,
      EquipmentSlot::Chest,    EquipmentSlot::Hands,   EquipmentSlot::Legs,
      EquipmentSlot::Feet,     EquipmentSlot::Neck,    EquipmentSlot::Ring1,
      EquipmentSlot::Ring2};
  for (const EquipmentSlot slot : kAllSlots) {
    const entt::entity itemEntity = equipment->Get(slot);
    REQUIRE_MESSAGE(itemEntity != entt::null, label);
    REQUIRE_MESSAGE(registry.valid(itemEntity), label);
    REQUIRE_MESSAGE(registry.try_get<ItemComponent>(itemEntity) != nullptr,
                    label);
    const auto &item = registry.get<ItemComponent>(itemEntity);
    REQUIRE_MESSAGE(item.implicits.size() == 2, label);
    REQUIRE_MESSAGE(item.affixes.size() == 6, label);
    REQUIRE_MESSAGE(item.sockets.size() == 3, label);
    for (const entt::entity runeEntity : item.sockets) {
      REQUIRE_MESSAGE(registry.valid(runeEntity), label);
      REQUIRE_MESSAGE(registry.try_get<RuneComponent>(runeEntity) != nullptr,
                      label);
    }
  }
}

// 构造固定夹具：玩家激活正式 3001..3006 + 3008 以及补齐满配数量的基准状态，
// 覆盖 24 条触发规则、16 个活跃机制（含 4 个光环发射器）与 3 条 UMR 记录。
void AddLegendaryGear(entt::registry &registry, entt::entity entity);
void AddLegacyBuffs(entt::registry &registry, entt::entity entity);

void PreparePlayer(entt::registry &registry, entt::entity player) {
  registry.emplace<Position>(player, 0.0f, 0.0f);
  registry.emplace<PlayerTag>(player);
  registry.emplace<CombatStats>(player);
  registry.emplace<HealthComponent>(player, 1000.0f, 1000.0f);
  registry.emplace<PlayerStats>(player);
  AddLegendaryGear(registry, player);
  AddLegacyBuffs(registry, player);
  REQUIRE_MESSAGE(registry.try_get<EquipmentComponent>(player) != nullptr,
                  "player equipment fixture missing");
  REQUIRE_MESSAGE(registry.try_get<ActiveEffectsComponent>(player) != nullptr,
                  "player legacy buff fixture missing");
  for (const uint32_t id : AllFixtureStatusIds()) {
    ApplyStatus(registry, player, id);
  }
  CapabilityAssembler::Rebuild(registry, player);
  AssertFullLoad(registry, player, "player full capability load assertion failed");
}

entt::entity PrepareFrameworkFixture(entt::registry &registry,
                                     systems::SpatialHashGrid &grid,
                                     SharedContext &sharedContext) {
  sharedContext.registry = &registry;
  sharedContext.spatialGrid = &grid;
  registry.ctx().emplace<SharedContext *>(&sharedContext);

  const entt::entity player = registry.create();
  PreparePlayer(registry, player);

  // 1000 个同屏怪物按确定性网格分布在 1280x720 视野内。
  for (int i = 0; i < kMonsterCount; ++i) {
    const entt::entity monster = registry.create();
    const float x = static_cast<float>((i % 40) * 30) - 580.0f;
    const float y = static_cast<float>((i / 40) * 28) - 320.0f;
    registry.emplace<Position>(monster, x, y);
    registry.emplace<EnemyTag>(monster);
    registry.emplace<HealthComponent>(monster, 100.0f, 100.0f);
    auto &stats = registry.emplace<CombatStats>(monster);
    stats.health = 100.0f;
    stats.max_health = 100.0f;
  }

  grid.rebuild(registry.view<Position>(), registry);
  const auto *mechanisms = registry.try_get<ActiveMechanismComponent>(player);
  REQUIRE_MESSAGE(mechanisms != nullptr, "player mechanism component missing");
  const MechanismInstance *aura = mechanisms->FindById(300601u);
  REQUIRE_MESSAGE(aura != nullptr, "formal 3006 AuraEmitter mechanism missing");
  REQUIRE_MESSAGE(aura->interval > 0.0f, "formal AuraEmitter interval must be > 0");
  return player;
}

// 与 GameplayState.cpp 生产帧序列保持一致：EffectSystem 内部完成状态 Tick，
// 只调用两参数 PassiveMechanismSystem::Update，避免重复推进机制计时。
void RunFrameworkFrame(entt::registry &registry, entt::entity player,
                       entt::entity monster) {
  ProcBudgetManager::Get().BeginFrame(kDt);
  MovementStanceSystem::Update(registry, kDt);
  StatsSystem::UpdateBuffs(registry, kDt);
  systems::EffectSystem::update(registry, kDt);
  systems::PassiveMechanismSystem::Update(registry, kDt);
  CapabilityAssembler::ProcessDirtyEntities(registry);
  StatsSystem::UpdateDynamicWatches(registry, kDt);
  StatsSystem::update(registry);
  ProcEngine::UpdateCooldowns(registry, kDt);
  const CombatEvent hit = CombatEventFactory::CreateSkillHit(
      player, monster, 1u, Tag::Hit | Tag::Melee, false);
  CombatEventDispatcher::Dispatch(registry, hit);
}

// 校验正式辅助技能表与状态触发闭环：触发目标均能从正式数据烘焙且可进入施法执行。
void VerifyAuxSkillClosedLoop(entt::registry &registry, entt::entity player) {
  for (const uint32_t auxId : kFormalAuxSkillIds) {
    CHECK_MESSAGE(SkillRegistry::Get().GetSkill(auxId) != nullptr,
                  "formal aux skill definition missing");
  }
  for (const uint32_t triggeredAuxId : {1004u, 2001u, 2003u}) {
    CHECK_MESSAGE(
        SkillSystem::GetValidBakedAuxProfile(registry, player, triggeredAuxId) !=
            nullptr,
        "status-triggered aux profile was not baked");
  }

  entt::registry triggerRegistry;
  const entt::entity caster = triggerRegistry.create();
  triggerRegistry.emplace<Position>(caster, 0.0f, 0.0f);
  triggerRegistry.emplace<PlayerTag>(caster);
  triggerRegistry.emplace<CombatStats>(caster);
  triggerRegistry.emplace<HealthComponent>(caster, 1000.0f, 1000.0f);
  triggerRegistry.emplace<PlayerStats>(caster);
  for (const uint32_t auxId : kFormalAuxSkillIds) {
    CHECK_MESSAGE(SkillSystem::TriggerCast(triggerRegistry, caster, auxId,
                                           entt::null, Vector2{0.0f, 0.0f},
                                           1, 1.0f),
                  "aux skill trigger closure failed");
  }
  CHECK_MESSAGE(triggerRegistry.view<SkillExecution>().size() ==
                    kFormalAuxSkillIds.size(),
                "aux skill closure did not create expected execution entities");
}

// 为玩家穿戴整套传奇词缀装备：两组属性评估路径使用完全相同的装备与词缀，
// 使属性管线负载贴近“满配传奇词缀玩家”，差异只来自 UMR 与旧 ModifierList 的求值方式。
void AddLegendaryGear(entt::registry &registry, entt::entity entity) {
  auto &equipment = registry.emplace<EquipmentComponent>(entity);
  struct SlotDef {
    EquipmentSlot slot;
    ItemType type;
    float attack;
    float defense;
  };
  const std::array<SlotDef, 10> slots = {{
      {EquipmentSlot::MainHand, ItemType::Weapon, 120.0f, 0.0f},
      {EquipmentSlot::OffHand, ItemType::Shield, 0.0f, 30.0f},
      {EquipmentSlot::Head, ItemType::Armor, 0.0f, 24.0f},
      {EquipmentSlot::Chest, ItemType::Armor, 0.0f, 40.0f},
      {EquipmentSlot::Hands, ItemType::Armor, 0.0f, 18.0f},
      {EquipmentSlot::Legs, ItemType::Armor, 0.0f, 28.0f},
      {EquipmentSlot::Feet, ItemType::Armor, 0.0f, 16.0f},
      {EquipmentSlot::Neck, ItemType::Jewelry, 0.0f, 0.0f},
      {EquipmentSlot::Ring1, ItemType::Jewelry, 0.0f, 0.0f},
      {EquipmentSlot::Ring2, ItemType::Jewelry, 0.0f, 0.0f},
  }};
  const std::array<std::pair<AffixType, float>, 20> affixPool = {{
      {AffixType::Strength, 12.0f},
      {AffixType::ResistCold, 8.0f},
      {AffixType::Vitality, 12.0f},
      {AffixType::FlatPhysicalDamage, 8.0f},
      {AffixType::PercentPhysicalDamage, 6.0f},
      {AffixType::CritChance, 2.0f},
      {AffixType::CritDamage, 10.0f},
      {AffixType::AttackSpeed, 4.0f},
      {AffixType::CastSpeed, 4.0f},
      {AffixType::FlatArmor, 40.0f},
      {AffixType::PercentArmor, 5.0f},
      {AffixType::FlatHealth, 60.0f},
      {AffixType::PercentHealth, 4.0f},
      {AffixType::ResistAll, 6.0f},
      {AffixType::ResistFire, 8.0f},
      {AffixType::MoveSpeed, 3.0f},
      {AffixType::CooldownReduction, 3.0f},
      {AffixType::LifeSteal, 1.0f},
      {AffixType::ManaRegen, 1.0f},
      {AffixType::HealthRegen, 3.0f},
  }};
  size_t affixCursor = 0;
  for (const SlotDef &def : slots) {
    const entt::entity itemEntity = registry.create();
    auto &item = registry.emplace<ItemComponent>(itemEntity);
    item.name = "Benchmark Legendary";
    item.type = def.type;
    item.slot = def.slot;
    item.rarity = Rarity::Legendary;
    item.attack = def.attack;
    item.defense = def.defense;
    item.itemLevel = 80;
    for (int i = 0; i < 2; ++i) {
      const auto &[type, value] = affixPool[affixCursor % affixPool.size()];
      ++affixCursor;
      Affix implicit;
      implicit.type = type;
      implicit.value = value;
      implicit.tier = 5;
      implicit.isPrefix = false;
      item.implicits.push_back(implicit);
    }
    for (int i = 0; i < 6; ++i) {
      const auto &[type, value] = affixPool[affixCursor % affixPool.size()];
      ++affixCursor;
      Affix affix;
      affix.type = type;
      affix.value = value;
      affix.tier = 5;
      affix.isPrefix = (i < 2);
      item.affixes.push_back(affix);
    }
    // 满配镶嵌：每件 3 个符文，每个符文 2 条对应部位效果。
    for (int s = 0; s < 3; ++s) {
      const entt::entity runeEntity = registry.create();
      auto &rune = registry.emplace<RuneComponent>(runeEntity);
      auto &effects = def.type == ItemType::Weapon
                           ? rune.weaponEffects
                           : (def.slot == EquipmentSlot::Neck ||
                                      def.slot == EquipmentSlot::Ring1 ||
                                      def.slot == EquipmentSlot::Ring2
                                  ? rune.jewelryEffects
                                  : rune.armorEffects);
      for (int k = 0; k < 2; ++k) {
        const auto &[type, value] = affixPool[affixCursor % affixPool.size()];
        ++affixCursor;
        Affix affix;
        affix.type = type;
        affix.value = value;
        affix.tier = 5;
        affix.isPrefix = false;
        effects.push_back(affix);
      }
      item.sockets.push_back(runeEntity);
    }
    REQUIRE_MESSAGE(item.implicits.size() == 2,
                    "benchmark legendary item implicits load incomplete");
    REQUIRE_MESSAGE(item.affixes.size() == 6,
                    "benchmark legendary item affixes load incomplete");
    REQUIRE_MESSAGE(item.sockets.size() == 3,
                    "benchmark legendary item sockets load incomplete");
    for (const entt::entity runeEntity : item.sockets) {
      REQUIRE_MESSAGE(registry.valid(runeEntity),
                      "benchmark legendary socket rune invalid");
      REQUIRE_MESSAGE(registry.try_get<RuneComponent>(runeEntity) != nullptr,
                      "benchmark legendary socket rune missing");
      const auto &rune = registry.get<RuneComponent>(runeEntity);
      const auto &effects = def.type == ItemType::Weapon
                                ? rune.weaponEffects
                                : (def.slot == EquipmentSlot::Neck ||
                                           def.slot == EquipmentSlot::Ring1 ||
                                           def.slot == EquipmentSlot::Ring2
                                       ? rune.jewelryEffects
                                       : rune.armorEffects);
      REQUIRE_MESSAGE(effects.size() == 2,
                      "benchmark legendary rune effect load incomplete");
    }
    equipment.Set(def.slot, itemEntity);
  }
  for (const SlotDef &def : slots) {
    REQUIRE_MESSAGE(equipment.Get(def.slot) != entt::null,
                    "benchmark legendary equipment slot missing");
  }
  REQUIRE_MESSAGE(equipment.Get(EquipmentSlot::MainHand) != entt::null,
                  "benchmark legendary main hand missing");
}

// 满配玩家通常同时维持多条旧式 Buff；两组评估路径都走同一段 ActiveEffects 聚合逻辑，
// 用于让属性管线负载覆盖真实的防御/增伤/回复类增益。
void AddLegacyBuffs(entt::registry &registry, entt::entity entity) {
  auto &active = registry.emplace<ActiveEffectsComponent>(entity);
  struct BuffDef {
    StatType stat;
    ModifierMode mode;
    float value;
  };
  const std::array<std::array<BuffDef, 6>, 6> buffDefs = {{
      {{{StatType::AttackSpeed, ModifierMode::PercentAdd, 5.0f},
        {StatType::CastSpeed, ModifierMode::PercentAdd, 5.0f},
        {StatType::CritChance, ModifierMode::Flat, 3.0f},
        {StatType::CritDamage, ModifierMode::Flat, 10.0f},
        {StatType::PhysicalDamage, ModifierMode::PercentAdd, 7.0f},
        {StatType::MoveSpeed, ModifierMode::PercentAdd, 4.0f}}},
      {{{StatType::Armor, ModifierMode::PercentAdd, 8.0f},
        {StatType::ResistAll, ModifierMode::Flat, 5.0f},
        {StatType::MaxHealth, ModifierMode::PercentAdd, 6.0f},
        {StatType::HealthRegen, ModifierMode::Flat, 2.0f},
        {StatType::ManaRegen, ModifierMode::Flat, 2.0f},
        {StatType::MaxMana, ModifierMode::PercentAdd, 5.0f}}},
      {{{StatType::PhysicalDamage, ModifierMode::PercentAdd, 6.0f},
        {StatType::FireDamage, ModifierMode::PercentAdd, 6.0f},
        {StatType::ColdDamage, ModifierMode::PercentAdd, 6.0f},
        {StatType::LightningDamage, ModifierMode::PercentAdd, 6.0f},
        {StatType::PoisonDamage, ModifierMode::PercentAdd, 6.0f},
        {StatType::ShadowDamage, ModifierMode::PercentAdd, 6.0f}}},
      {{{StatType::Armor, ModifierMode::Flat, 80.0f},
        {StatType::ResistFire, ModifierMode::Flat, 8.0f},
        {StatType::ResistCold, ModifierMode::Flat, 8.0f},
        {StatType::ResistLightning, ModifierMode::Flat, 8.0f},
        {StatType::ResistPoison, ModifierMode::Flat, 8.0f},
        {StatType::ResistShadow, ModifierMode::Flat, 8.0f}}},
      {{{StatType::AttackSpeed, ModifierMode::PercentAdd, 4.0f},
        {StatType::CritChance, ModifierMode::Flat, 2.0f},
        {StatType::CritDamage, ModifierMode::Flat, 8.0f},
        {StatType::PhysicalDamage, ModifierMode::PercentAdd, 5.0f},
        {StatType::MoveSpeed, ModifierMode::PercentAdd, 3.0f},
        {StatType::CooldownReduction, ModifierMode::PercentAdd, 3.0f}}},
      {{{StatType::MaxHealth, ModifierMode::Flat, 120.0f},
        {StatType::MaxMana, ModifierMode::Flat, 60.0f},
        {StatType::Armor, ModifierMode::Flat, 60.0f},
        {StatType::ResistAll, ModifierMode::Flat, 4.0f},
        {StatType::HealthRegen, ModifierMode::Flat, 3.0f},
        {StatType::ManaRegen, ModifierMode::Flat, 3.0f}}},
  }};
  for (size_t i = 0; i < buffDefs.size(); ++i) {
    BuffEffect buff;
    buff.id = "benchmark_buff_" + std::to_string(i);
    buff.name = "Benchmark Buff";
    buff.duration = -1.0f;
    buff.remaining = -1.0f;
    buff.stacks = 1;
    buff.max_stacks = 1;
    for (const BuffDef &def : buffDefs[i]) {
      buff.modifiers.push_back(StatModifier{
          .value = def.value,
          .type = def.stat,
          .mode = def.mode,
      });
    }
    active.effects.push_back(std::move(buff));
  }
}

entt::entity CreateAttrEntity(entt::registry &registry, bool with_umr) {
  const entt::entity entity = registry.create();
  registry.emplace<Position>(entity, 0.0f, 0.0f);
  auto &playerStats = registry.emplace<PlayerStats>(entity);
  playerStats.base_strength = 50;
  playerStats.base_dexterity = 80;
  playerStats.base_intelligence = 40;
  playerStats.base_vitality = 60;
  registry.emplace<PrimaryStats>(entity, 50.0f, 80.0f, 40.0f, 60.0f);
  AddLegendaryGear(registry, entity);
  AddLegacyBuffs(registry, entity);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.health = 1000.0f;
  stats.max_health = 1000.0f;
  registry.emplace<HealthComponent>(entity, 1000.0f, 1000.0f);
  // 先归一化生命上限并补满，保证 UMR 缺失生命动态源为 0，与基线组条件一致。
  AttributePipeline::Calculate(registry, entity);
  auto &health = registry.get<HealthComponent>(entity);
  health.current = health.max;
  registry.get<CombatStats>(entity).health = health.max;
  if (with_umr) {
    for (const uint32_t id : AllFixtureStatusIds()) {
      ApplyStatus(registry, entity, id);
    }
    CapabilityAssembler::Rebuild(registry, entity);
    AssertFullLoad(registry, entity,
                   "attribute UMR fixture full capability load failed");
    return entity;
  }
  // 基线组：与 3003/3005/3008(经 3006 光环) 等价的旧 ModifierList 评估路径，
  // 同样施加护甲 +10%、全抗 +10、Dex 80 转物理扁平伤害、闪避 +0.1。
  auto &list = registry.emplace<ModifierList>(entity);
  list.modifiers.push_back(StatModifier{
      .value = 10.0f,
      .type = StatType::Armor,
      .mode = ModifierMode::PercentAdd,
  });
  list.modifiers.push_back(StatModifier{
      .value = 10.0f,
      .type = StatType::ResistAll,
      .mode = ModifierMode::Flat,
  });
  list.modifiers.push_back(StatModifier{
      .value = 80.0f,
      .type = StatType::PhysicalDamage,
      .mode = ModifierMode::Flat,
  });
  list.modifiers.push_back(StatModifier{
      .value = 0.1f,
      .type = StatType::DodgeChance,
      .mode = ModifierMode::Flat,
  });
  return entity;
}

double PercentileOfSorted(const std::vector<double> &sorted, double p) {
  if (sorted.empty()) {
    return 0.0;
  }
  const double pos = (static_cast<double>(sorted.size()) - 1.0) * p;
  const size_t lower = static_cast<size_t>(std::floor(pos));
  const size_t upper = static_cast<size_t>(std::ceil(pos));
  const double weight = pos - static_cast<double>(lower);
  if (lower == upper) {
    return sorted[lower];
  }
  return sorted[lower] * (1.0 - weight) + sorted[upper] * weight;
}

struct ExtendedStats {
  double min_ms = 0.0;
  double max_ms = 0.0;
  double mean_ms = 0.0;
  double median_ms = 0.0;
  double p95_ms = 0.0;
  double p99_ms = 0.0;
  double stddev_ms = 0.0;
};

ExtendedStats ComputeExtendedStats(const std::vector<double> &samples) {
  REQUIRE_MESSAGE(!samples.empty(), "benchmark sample set must not be empty");
  ExtendedStats stats;
  double sum = 0.0;
  for (const double value : samples) {
    REQUIRE_MESSAGE(std::isfinite(value),
                    "benchmark sample must be finite");
    REQUIRE_MESSAGE(value >= 0.0,
                    "benchmark sample must be non-negative");
    sum += value;
  }
  std::vector<double> sorted = samples;
  std::sort(sorted.begin(), sorted.end());
  stats.min_ms = sorted.front();
  stats.max_ms = sorted.back();
  stats.mean_ms = sum / static_cast<double>(samples.size());
  stats.median_ms = PercentileOfSorted(sorted, 0.50);
  stats.p95_ms = PercentileOfSorted(sorted, 0.95);
  stats.p99_ms = PercentileOfSorted(sorted, 0.99);
  if (samples.size() > 1) {
    double squared = 0.0;
    for (const double value : samples) {
      const double delta = value - stats.mean_ms;
      squared += delta * delta;
    }
    stats.stddev_ms =
        std::sqrt(squared / static_cast<double>(samples.size() - 1));
  }
  return stats;
}

void CheckCombatStatsEquivalent(const CombatStats &umr, const CombatStats &base) {
  auto checkFloat = [](const char *field, float a, float b) {
    CHECK_MESSAGE(a == doctest::Approx(b).epsilon(0.001), field);
  };
  auto checkArray = [&checkFloat](const char *field,
                                  const std::array<float, 6> &a,
                                  const std::array<float, 6> &b) {
    for (size_t i = 0; i < a.size(); ++i) {
      const std::string name = std::string(field) + "[" + std::to_string(i) + "]";
      checkFloat(name.c_str(), a[i], b[i]);
    }
  };

  checkFloat("health", umr.health, base.health);
  checkFloat("max_health", umr.max_health, base.max_health);
  checkFloat("mana", umr.mana, base.mana);
  checkFloat("max_mana", umr.max_mana, base.max_mana);
  checkFloat("barrier", umr.barrier, base.barrier);
  checkFloat("max_barrier", umr.max_barrier, base.max_barrier);
  checkFloat("barrier_regen", umr.barrier_regen, base.barrier_regen);
  checkFloat("barrier_decay", umr.barrier_decay, base.barrier_decay);
  checkFloat("barrier_delay", umr.barrier_delay, base.barrier_delay);
  checkFloat("barrier_retention", umr.barrier_retention, base.barrier_retention);
  checkFloat("effective_strength", umr.effective_strength, base.effective_strength);
  checkFloat("effective_dexterity", umr.effective_dexterity,
             base.effective_dexterity);
  checkFloat("effective_intelligence", umr.effective_intelligence,
             base.effective_intelligence);
  checkFloat("effective_vitality", umr.effective_vitality,
             base.effective_vitality);
  checkFloat("min_weapon_damage", umr.min_weapon_damage, base.min_weapon_damage);
  checkFloat("max_weapon_damage", umr.max_weapon_damage, base.max_weapon_damage);
  checkArray("flat_damage", umr.flat_damage, base.flat_damage);
  checkArray("damage_multipliers", umr.damage_multipliers,
             base.damage_multipliers);
  checkArray("damage_percent_add", umr.damage_percent_add,
             base.damage_percent_add);
  checkArray("damage_percent_mult_component", umr.damage_percent_mult_component,
             base.damage_percent_mult_component);
  checkFloat("crit_chance", umr.crit_chance, base.crit_chance);
  checkFloat("crit_damage", umr.crit_damage, base.crit_damage);
  checkFloat("attack_speed", umr.attack_speed, base.attack_speed);
  checkFloat("cast_speed", umr.cast_speed, base.cast_speed);
  checkFloat("accuracy", umr.accuracy, base.accuracy);
  checkFloat("armor_pen", umr.armor_pen, base.armor_pen);
  checkFloat("knockback", umr.knockback, base.knockback);
  checkFloat("armor", umr.armor, base.armor);
  checkFloat("dodge_chance", umr.dodge_chance, base.dodge_chance);
  checkArray("resistances", umr.resistances, base.resistances);
  checkFloat("block_chance", umr.block_chance, base.block_chance);
  checkFloat("block_amount", umr.block_amount, base.block_amount);
  checkFloat("dodge_rating", umr.dodge_rating, base.dodge_rating);
  checkFloat("block_rating", umr.block_rating, base.block_rating);
  checkFloat("effective_dodge", umr.effective_dodge, base.effective_dodge);
  checkFloat("effective_armor_dr", umr.effective_armor_dr,
             base.effective_armor_dr);
  checkFloat("effective_block_eff", umr.effective_block_eff,
             base.effective_block_eff);
  CHECK_MESSAGE(umr.cached_area_level == base.cached_area_level,
                "cached_area_level");
  checkFloat("move_speed", umr.move_speed, base.move_speed);
  checkFloat("life_steal", umr.life_steal, base.life_steal);
  checkFloat("life_on_hit", umr.life_on_hit, base.life_on_hit);
  checkFloat("mana_on_hit", umr.mana_on_hit, base.mana_on_hit);
  checkFloat("thorns", umr.thorns, base.thorns);
  checkFloat("magic_find", umr.magic_find, base.magic_find);
  checkFloat("cooldown_recovery_speed", umr.cooldown_recovery_speed,
             base.cooldown_recovery_speed);
  checkFloat("cooldown_reduction", umr.cooldown_reduction,
             base.cooldown_reduction);
  checkFloat("resource_cost_reduction", umr.resource_cost_reduction,
             base.resource_cost_reduction);
  checkFloat("cast_range", umr.cast_range, base.cast_range);
  checkFloat("health_regen", umr.health_regen, base.health_regen);
  checkFloat("mana_regen", umr.mana_regen, base.mana_regen);
  checkFloat("health_regen_pct", umr.health_regen_pct, base.health_regen_pct);
  checkFloat("mana_regen_pct", umr.mana_regen_pct, base.mana_regen_pct);
  checkFloat("area_scale", umr.area_scale, base.area_scale);
  checkFloat("projectile_speed", umr.projectile_speed, base.projectile_speed);
  checkFloat("duration_scale", umr.duration_scale, base.duration_scale);
  checkFloat("pickup_range", umr.pickup_range, base.pickup_range);
  checkFloat("gold_bonus", umr.gold_bonus, base.gold_bonus);
  checkFloat("experience_gain_mult", umr.experience_gain_mult,
             base.experience_gain_mult);
  checkFloat("damage_reduction", umr.damage_reduction, base.damage_reduction);
  checkArray("raw_resistances", umr.raw_resistances, base.raw_resistances);
  checkFloat("raw_move_speed", umr.raw_move_speed, base.raw_move_speed);
  checkFloat("raw_cooldown_reduction", umr.raw_cooldown_reduction,
             base.raw_cooldown_reduction);
  checkFloat("raw_attack_speed", umr.raw_attack_speed, base.raw_attack_speed);
  checkFloat("raw_dodge_chance", umr.raw_dodge_chance, base.raw_dodge_chance);
  checkFloat("raw_block_chance", umr.raw_block_chance, base.raw_block_chance);
}

} // namespace skill_framework_v2_benchmark_detail

TEST_CASE("[Performance] SkillFrameworkV2Benchmark - Framework frame mean under budget") {
  TestSetupScope scope;
  using namespace skill_framework_v2_benchmark_detail;
  LoadFormalData();

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);
  SharedContext sharedContext;
  const entt::entity player =
      PrepareFrameworkFixture(registry, grid, sharedContext);
  const auto enemyView = registry.view<EnemyTag>();
  REQUIRE_MESSAGE(!enemyView.empty(), "benchmark enemy fixture is empty");
  const entt::entity monster = *enemyView.begin();
  VerifyAuxSkillClosedLoop(registry, player);

  for (int i = 0; i < kWarmupFrames; ++i) {
    RunFrameworkFrame(registry, player, monster);
  }
  // 预热后仍保持满配运行时，且光环子状态 3008 仍处于激活状态。
  AssertFullLoad(registry, player,
                 "framework runtime load degraded after warmup");
  REQUIRE_MESSAGE(SkillStatusService::HasStatus(registry, player, 3008u),
                  "formal aura child status 3008 not active after warmup");

  constexpr int kFramesPerRound = kSampleFrames / kSampleRounds;
  std::vector<double> samples;
  samples.reserve(kSampleFrames);
  std::vector<double> roundMeans;
  roundMeans.reserve(kSampleRounds);
  for (int round = 0; round < kSampleRounds; ++round) {
    std::vector<double> roundSamples;
    roundSamples.reserve(kFramesPerRound);
    for (int i = 0; i < kFramesPerRound; ++i) {
      ScopedTimer timer(roundSamples);
      RunFrameworkFrame(registry, player, monster);
    }
    const ExtendedStats roundStats = ComputeExtendedStats(roundSamples);
    roundMeans.push_back(roundStats.mean_ms);
    samples.insert(samples.end(), roundSamples.begin(), roundSamples.end());
  }

  const ExtendedStats stats = ComputeExtendedStats(samples);
  const ExtendedStats roundStats = ComputeExtendedStats(roundMeans);
  LOG_WARN("SkillFrameworkV2Benchmark framework: warmup={} sample={} rounds={} "
           "mean={:.4f}ms median={:.4f}ms p95={:.4f}ms p99={:.4f}ms "
           "min={:.4f}ms max={:.4f}ms std={:.4f}ms round_ci95=[{:.4f},{:.4f}]ms "
           "(hard budget < 0.15ms)",
           kWarmupFrames, kSampleFrames, kSampleRounds, stats.mean_ms,
           stats.median_ms, stats.p95_ms, stats.p99_ms, stats.min_ms,
           stats.max_ms, stats.stddev_ms,
           roundStats.mean_ms - 1.96 * roundStats.stddev_ms /
                                    std::sqrt(static_cast<double>(kSampleRounds)),
           roundStats.mean_ms + 1.96 * roundStats.stddev_ms /
                                    std::sqrt(static_cast<double>(kSampleRounds)));
  CHECK(!samples.empty());
  CHECK(stats.mean_ms < 0.15);
  CHECK(stats.median_ms < 0.15);
}

TEST_CASE("[Performance] SkillFrameworkV2Benchmark - Attribute pipeline UMR v3 ratio") {
  TestSetupScope scope;
  using namespace skill_framework_v2_benchmark_detail;
  LoadFormalData();

  entt::registry umrRegistry;
  const entt::entity umrEntity = CreateAttrEntity(umrRegistry, true);
  entt::registry baseRegistry;
  const entt::entity baseEntity = CreateAttrEntity(baseRegistry, false);

  // 校验 UMR 记录确实进入实体，避免空跑。
  const auto *umrComponent =
      umrRegistry.try_get<EntityModifierRuntimeComponent>(umrEntity);
  REQUIRE(umrComponent != nullptr);
  CHECK(umrComponent->count == kExpectedUmrRecordCount);

  // 初始化全血量动态 watch 基线，并验证动态源位被登记。
  StatsSystem::UpdateDynamicWatches(umrRegistry, 0.2f);
  for (int i = 0; i < kWarmupFrames; ++i) {
    AttributePipeline::Calculate(umrRegistry, umrEntity);
    AttributePipeline::Calculate(baseRegistry, baseEntity);
  }
  // 公平性校验：两组最终完整 CombatStats 等价，差异只来自评估路径开销。
  const auto &umrCombat = umrRegistry.get<CombatStats>(umrEntity);
  const auto &baseCombat = baseRegistry.get<CombatStats>(baseEntity);
  CheckCombatStatsEquivalent(umrCombat, baseCombat);
  // 清除初始化阶段 watch 首次登记产生的脏标记，确保后续断言只验证动态变化本身。
  umrRegistry.remove<StatsDirty>(umrEntity);

  // 单次 Calculate 仅 1~2µs，逐帧计时易被时钟粒度与调度噪声淹没；
  // 每帧采样执行固定批次的属性计算并折算为单次耗时，保持 300 帧样本口径。
  constexpr int kAttrIterationsPerSample = 200;
  using Clock = std::chrono::steady_clock;
  auto measureBatch = [&](auto &&calculate) {
    const auto begin = Clock::now();
    for (int j = 0; j < kAttrIterationsPerSample; ++j) {
      calculate();
    }
    const auto end = Clock::now();
    return std::chrono::duration<double, std::milli>(end - begin).count() /
           static_cast<double>(kAttrIterationsPerSample);
  };
  // 两组样本逐帧交替采集并轮换先后顺序：CPU 频率/调度漂移对两组影响一致，
  // 避免整块先测一组再测另一组引入系统性偏差。
  constexpr int kSamplesPerRound = kSampleFrames / kSampleRounds;
  std::vector<double> umrSamples;
  umrSamples.reserve(kSampleFrames);
  std::vector<double> baseSamples;
  baseSamples.reserve(kSampleFrames);
  std::vector<double> roundRatios;
  roundRatios.reserve(kSampleRounds);
  for (int round = 0; round < kSampleRounds; ++round) {
    std::vector<double> roundUmrSamples;
    roundUmrSamples.reserve(kSamplesPerRound);
    std::vector<double> roundBaseSamples;
    roundBaseSamples.reserve(kSamplesPerRound);
    for (int i = 0; i < kSamplesPerRound; ++i) {
      const int globalIndex = round * kSamplesPerRound + i;
      const auto measureUmr = [&]() {
        return measureBatch(
            [&]() { AttributePipeline::Calculate(umrRegistry, umrEntity); });
      };
      const auto measureBase = [&]() {
        return measureBatch(
            [&]() { AttributePipeline::Calculate(baseRegistry, baseEntity); });
      };
      if ((globalIndex & 1) == 0) {
        roundUmrSamples.push_back(measureUmr());
        roundBaseSamples.push_back(measureBase());
      } else {
        roundBaseSamples.push_back(measureBase());
        roundUmrSamples.push_back(measureUmr());
      }
    }
    const ExtendedStats roundUmrStats =
        ComputeExtendedStats(roundUmrSamples);
    const ExtendedStats roundBaseStats =
        ComputeExtendedStats(roundBaseSamples);
    REQUIRE_MESSAGE(roundBaseStats.mean_ms > 0.0,
                    "baseline round mean must be positive");
    roundRatios.push_back(roundUmrStats.mean_ms / roundBaseStats.mean_ms);
    umrSamples.insert(umrSamples.end(), roundUmrSamples.begin(),
                      roundUmrSamples.end());
    baseSamples.insert(baseSamples.end(), roundBaseSamples.begin(),
                       roundBaseSamples.end());
  }

  const ExtendedStats umrStats = ComputeExtendedStats(umrSamples);
  const ExtendedStats baseStats = ComputeExtendedStats(baseSamples);
  REQUIRE(baseStats.mean_ms > 0.0);
  REQUIRE(baseStats.median_ms > 0.0);
  const double overallMeanRatio = umrStats.mean_ms / baseStats.mean_ms;
  const ExtendedStats roundRatioStats = ComputeExtendedStats(roundRatios);
  const double robustRatio = roundRatioStats.median_ms;
  const double ratioCiHalfWidth =
      1.96 * roundRatioStats.stddev_ms /
      std::sqrt(static_cast<double>(kSampleRounds));

  LOG_WARN("SkillFrameworkV2Benchmark attr: warmup={} sample={} rounds={} "
           "batch={} umr_mean={:.4f}ms umr_median={:.4f}ms umr_p95={:.4f}ms "
           "umr_p99={:.4f}ms base_mean={:.4f}ms base_median={:.4f}ms "
           "base_p95={:.4f}ms base_p99={:.4f}ms overall_ratio={:.3f} "
           "round_median_ratio={:.3f} round_ratio_ci95=[{:.3f},{:.3f}] "
           "round_ratio_std={:.4f} (hard <= 1.15)",
           kWarmupFrames, kSampleFrames, kSampleRounds,
           kAttrIterationsPerSample, umrStats.mean_ms, umrStats.median_ms,
           umrStats.p95_ms, umrStats.p99_ms, baseStats.mean_ms,
           baseStats.median_ms, baseStats.p95_ms, baseStats.p99_ms,
           overallMeanRatio, robustRatio, robustRatio - ratioCiHalfWidth,
           robustRatio + ratioCiHalfWidth, roundRatioStats.stddev_ms);
  CHECK(umrStats.mean_ms > 0.0);
  CHECK(baseStats.mean_ms > 0.0);
  CHECK(robustRatio <= 1.15);

  // 状态与动态 watch 生效校验：半血后 MissingHpPercent 动态增伤应进入 UMR 结果。
  const auto *watch =
      umrRegistry.try_get<DynamicStatWatchComponent>(umrEntity);
  REQUIRE_MESSAGE(watch != nullptr, "UMR fixture missing dynamic stat watch");
  CHECK_MESSAGE((watch->watch_mask & DynamicStatWatch::kWatchMissingHpPercent) != 0u,
                "MissingHpPercent dynamic watch bit not registered");
  const float fullDamagePercentAdd = umrCombat.damage_percent_add[0];
  const float fullDamageMultiplier = umrCombat.damage_multipliers[0];
  auto &health = umrRegistry.get<HealthComponent>(umrEntity);
  health.current = health.max * 0.5f;
  umrRegistry.get<CombatStats>(umrEntity).health = health.current;
  StatsSystem::UpdateDynamicWatches(umrRegistry, 0.2f);
  CHECK_MESSAGE(umrRegistry.all_of<StatsDirty>(umrEntity),
                "MissingHpPercent change did not mark StatsDirty");
  AttributePipeline::Calculate(umrRegistry, umrEntity);
  const auto &afterCombat = umrRegistry.get<CombatStats>(umrEntity);
  CHECK_MESSAGE(
      (afterCombat.damage_percent_add[0] - fullDamagePercentAdd) ==
          doctest::Approx(0.5f).epsilon(0.01),
      "MissingHpPercent dynamic damage percent did not increase as expected");
  CHECK_MESSAGE(afterCombat.damage_multipliers[0] > fullDamageMultiplier,
                "dynamic MissingHpPercent did not increase damage multiplier");
}

namespace skill_framework_v2_benchmark_detail {

// Stage 5.4 压力场景：32 槽状态容量 + 持续技能施放 + 高频事件与 VFX 提交。
// 持续 kStressFrames 帧（30 秒 @60Hz 的等效帧数），断言实体/组件容量稳定、
// 工作集无持续增长、状态容量未溢出且 VFX 播放器全部回收。
constexpr int kStressSyntheticCount = 25;
constexpr int kStressFrames = 1800;
constexpr int kStressCastInterval = 2;
constexpr size_t kStressMaxVfxPlayers = 64;

// 与夹具共用正式光环链路，仅把基准专用状态扩到 25 条，使 7 条正式状态 + 25 条
// 基准状态恰好占满 SkillStatusComponent 的 32 个槽位。
std::string BuildStressStatusesJson() {
  std::ostringstream out;
  for (int i = 0; i < kStressSyntheticCount; ++i) {
    const uint32_t id = kSyntheticStatusIdBase + static_cast<uint32_t>(i);
    const uint32_t rule_id = kSyntheticRuleIdBase + static_cast<uint32_t>(i);
    if (i > 0) {
      out << ",";
    }
    out << "{\"id\":" << id << ",\"key\":\"status_benchmark_stress_"
        << id << "\",\"name_key\":\"Benchmark Stress Status " << id
        << "\",\"category\":\"EquipmentAffix\",\"is_debuff\":false,"
        << "\"default_duration\":-1.0,\"max_stacks\":1,"
        << "\"stack_policy\":\"RefreshOnly\",\"modifier_record_ids\":[],"
        << "\"triggers\":[{\"rule_id\":" << rule_id
        << ",\"listen_event\":\"OnSkillHit\",\"action\":\"ModifyStatusStacks\","
        << "\"base_chance\":1.0,\"internal_cooldown\":0.0,"
        << "\"target_status_skill_id\":" << id
        << ",\"status_stack_delta\":1,\"target_mode\":\"Self\"}],"
        << "\"mechanisms\":[";
    if (i < 14) {
      const uint32_t mechanism_id = id * 100u + 1u;
      out << "{\"mechanism_id\":" << mechanism_id
          << ",\"kind\":\"PeriodicPulse\",\"interval\":1.0,"
          << "\"decay_delay\":0.0,\"max_stacks\":1,"
          << "\"target_status_skill_id\":" << id << ","
          << "\"target_mode\":\"Self\",\"faction\":\"Any\"}";
    }
    out << "]}";
  }
  return out.str();
}

void LoadStressStatusRegistry() {
  std::ifstream in("assets/data/status_skills.json", std::ios::binary);
  REQUIRE_MESSAGE(in.is_open(), "failed to open assets/data/status_skills.json");
  std::string jsonText((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
  const size_t arrayEnd = jsonText.rfind(']');
  REQUIRE_MESSAGE(arrayEnd != std::string::npos,
                  "status_skills.json missing status array terminator");
  jsonText.insert(arrayEnd, "," + BuildStressStatusesJson());
  const std::filesystem::path combinedPath =
      std::filesystem::temp_directory_path() /
      "nmd_skill_v2_stress_statuses.json";
  {
    std::ofstream out(combinedPath, std::ios::binary | std::ios::trunc);
    REQUIRE_MESSAGE(out.is_open(), "failed to create stress status file");
    out.write(jsonText.data(), static_cast<std::streamsize>(jsonText.size()));
    REQUIRE_MESSAGE(out.good(), "failed to write stress status file");
  }
  const bool loaded =
      StatusSkillRegistry::Get().LoadFromJson(combinedPath.string());
  std::error_code ec;
  std::filesystem::remove(combinedPath, ec);
  REQUIRE_MESSAGE(loaded, "failed to load stress status registry");
}

std::vector<uint32_t> StressStatusIds() {
  std::vector<uint32_t> ids(kFormalStatusIds.begin(), kFormalStatusIds.end());
  for (int i = 0; i < kStressSyntheticCount; ++i) {
    ids.push_back(kSyntheticStatusIdBase + static_cast<uint32_t>(i));
  }
  return ids;
}

// 读取进程工作集（字节），用于判断长时间运行是否存在持续内存增长。
size_t CurrentWorkingSetBytes() {
  PROCESS_MEMORY_COUNTERS_EX counters{};
  if (K32GetProcessMemoryInfo(GetCurrentProcess(),
                              reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(
                                  &counters),
                              sizeof(counters)) == 0) {
    return 0;
  }
  return static_cast<size_t>(counters.WorkingSetSize);
}

} // namespace skill_framework_v2_benchmark_detail

TEST_CASE("SkillFrameworkV2 Benchmark - status 32 slot stress [Performance]") {
  using namespace skill_framework_v2_benchmark_detail;
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE_MESSAGE(
      SkillRegistry::Get().LoadAuxSkillsFromJson("assets/data/aux_skills.json"),
      "failed to load auxiliary skills for stress scenario");
  LoadStressStatusRegistry();
  for (const uint32_t statusId : StressStatusIds()) {
    REQUIRE_MESSAGE(StatusSkillRegistry::Get().Get(statusId) != nullptr,
                    "stress status definition missing after load");
  }
  SkillBehaviorRegistry::Initialize();
  CombatEventDispatcher::Init();
  SkillSystem::InitHooks();
  REQUIRE_MESSAGE(ReloadModifierRuntimeFromAsset(),
                  "failed to reload modifier runtime asset");

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);
  SharedContext sharedContext;
  sharedContext.registry = &registry;
  sharedContext.spatialGrid = &grid;
  registry.ctx().emplace<SharedContext *>(&sharedContext);

  const entt::entity player = registry.create();
  registry.emplace<Position>(player, 0.0f, 0.0f);
  registry.emplace<PlayerTag>(player);
  registry.emplace<CombatStats>(player);
  registry.emplace<HealthComponent>(player, 1000.0f, 1000.0f);
  registry.emplace<PlayerStats>(player);
  AddLegendaryGear(registry, player);
  AddLegacyBuffs(registry, player);
  for (const uint32_t statusId : StressStatusIds()) {
    ApplyStatus(registry, player, statusId);
  }
  CapabilityAssembler::Rebuild(registry, player);
  const auto *statuses = registry.try_get<SkillStatusComponent>(player);
  REQUIRE_MESSAGE(statuses != nullptr, "stress player status component missing");
  REQUIRE_MESSAGE(static_cast<int>(statuses->ClampedCount()) ==
                      static_cast<int>(StressStatusIds().size()),
                  "stress fixture did not fill all status slots");

  constexpr int kStressMonsterCount = 500;
  std::array<entt::entity, kStressMonsterCount> monsters{};
  for (int i = 0; i < kStressMonsterCount; ++i) {
    const entt::entity monster = registry.create();
    monsters[static_cast<size_t>(i)] = monster;
    registry.emplace<Position>(monster, static_cast<float>((i % 20) * 40) - 380.0f,
                               static_cast<float>((i / 20) * 36) - 180.0f);
    registry.emplace<EnemyTag>(monster);
    registry.emplace<HealthComponent>(monster, 100000.0f, 100000.0f);
    auto &stats = registry.emplace<CombatStats>(monster);
    stats.health = 100000.0f;
    stats.max_health = 100000.0f;
  }
  grid.rebuild(registry.view<Position>(), registry);

  auto &sequenceManager = NoMoreDay::vfx::VFXSequenceManager::Get();
  sequenceManager.Shutdown();
  sequenceManager.Initialize();
  sequenceManager.LoadFromJson("assets/vfx");

  const size_t baselineEntities = registry.storage<entt::entity>().size();
  const size_t baselineStatusStorage =
      registry.storage<SkillStatusComponent>().size();
  const size_t baselineExecutionStorage =
      registry.storage<SkillExecution>().size();
  const size_t baselineVfxStorage =
      registry.storage<NoMoreDay::vfx::VFXPlayerComponent>().size();
  const size_t baselineWorkingSet = CurrentWorkingSetBytes();
  // 记录基准实体集合，压力结束后据此回收施法临时实体并验证无残留。
  std::vector<entt::entity> baselineEntitySet;
  baselineEntitySet.reserve(baselineEntities);
  for (const auto [entity] : registry.storage<entt::entity>().each()) {
    baselineEntitySet.push_back(entity);
  }
  const int sequenceCount = sequenceManager.GetSequenceCount();

  int castCount = 0;
  int vfxSubmitCount = 0;
  size_t steadyMaxEntities = 0;
  size_t steadyMinEntities = static_cast<size_t>(-1);
  std::vector<entt::entity> pendingVfxEntities;
  int eventCount = 0;
  size_t peakVfxPlayers = 0;
  size_t peakWorkingSet = baselineWorkingSet;
  const auto castIds = kFormalAuxSkillIds;
  for (int frame = 0; frame < kStressFrames; ++frame) {
    ProcBudgetManager::Get().BeginFrame(kDt);
    MovementStanceSystem::Update(registry, kDt);
    StatsSystem::UpdateBuffs(registry, kDt);
    systems::EffectSystem::update(registry, kDt);
    systems::PassiveMechanismSystem::Update(registry, kDt);
    CapabilityAssembler::ProcessDirtyEntities(registry);
    StatsSystem::UpdateDynamicWatches(registry, kDt);
    StatsSystem::update(registry);
    ProcEngine::UpdateCooldowns(registry, kDt);
    SkillSystem::Update(registry, grid, kDt);
    // 生产帧序列中的弹道/残影/视觉特效寿命系统，负责回收施法产生的临时实体。
    ProjectileSystem::Update(registry, grid, kDt);
    NoMoreDay::systems::GhostSystem::Update(registry, kDt);
    systems::VisualFXSystem::Update(registry, kDt);
    NoMoreDay::vfx::VFXSequencerSystem::Update(registry, kDt);

    // 高频 VFX 提交：按 13 条技能对应的序列轮转，模拟命中特效的播放与回收。
    if (frame % 5 == 0 && sequenceCount > 0) {
      const int sequenceId =
          (vfxSubmitCount * 7) % sequenceCount; // 与 1001..1010/2001..2003 轮转对齐
      const auto *sequence = sequenceManager.GetSequence(sequenceId);
      if (sequence != nullptr) {
        const entt::entity vfxEntity = registry.create();
        NoMoreDay::vfx::VFXPlayerComponent vfxPlayer = {};
        vfxPlayer.sequenceId = sequenceId;
        vfxPlayer.elapsed = 0.0f;
        vfxPlayer.nextEventIdx = 0;
        vfxPlayer.target = player;
        vfxPlayer.loop = false;
        vfxPlayer.active = true;
        registry.emplace<NoMoreDay::vfx::VFXPlayerComponent>(vfxEntity, vfxPlayer);
        pendingVfxEntities.push_back(vfxEntity);
        ++vfxSubmitCount;
      }
    }
    // 播放结束的 VFX 播放器由序列系统摘除组件，这里回收其宿主实体。
    for (size_t i = 0; i < pendingVfxEntities.size();) {
      const entt::entity vfxEntity = pendingVfxEntities[i];
      if (!registry.valid(vfxEntity) ||
          !registry.all_of<NoMoreDay::vfx::VFXPlayerComponent>(vfxEntity)) {
        if (registry.valid(vfxEntity)) {
          registry.destroy(vfxEntity);
        }
        pendingVfxEntities[i] = pendingVfxEntities.back();
        pendingVfxEntities.pop_back();
        continue;
      }
      ++i;
    }

    // 高频技能施放：13 条正式辅助技能轮转，覆盖 1001..1010 / 2001..2003 的
    // vfx_id 发射链路；目标为存活的压力怪物，避免无效施放被丢弃。
    if (frame % kStressCastInterval == 0) {
      const uint32_t skillId =
          castIds[static_cast<size_t>(castCount) % castIds.size()];
      entt::entity target = monsters[static_cast<size_t>(castCount) %
                                     kStressMonsterCount];
      if (!registry.valid(target)) {
        target = monsters[0];
      }
      if (SkillSystem::TriggerCast(registry, player, skillId, target,
                                   Vector2{0.0f, 0.0f}, 1, 1.0f)) {
        ++castCount;
      }
    }

    const CombatEvent hit = CombatEventFactory::CreateSkillHit(
        player, monsters[static_cast<size_t>(frame) % kStressMonsterCount],
        1u, Tag::Hit | Tag::Melee, false);
    CombatEventDispatcher::Dispatch(registry, hit);
    ++eventCount;

    peakVfxPlayers = std::max(
        peakVfxPlayers, registry.view<NoMoreDay::vfx::VFXPlayerComponent>().size());
    if (frame % 60 == 0) {
      peakWorkingSet = std::max(peakWorkingSet, CurrentWorkingSetBytes());
      // 预热 300 帧后开始采样实体规模，用稳态波动幅度判断是否持续增长。
      if (frame >= 300) {
        const size_t alive = registry.storage<entt::entity>().size();
        steadyMaxEntities = std::max(steadyMaxEntities, alive);
        steadyMinEntities = std::min(steadyMinEntities, alive);
      }
    }
  }

  const size_t rawFinalEntities = registry.storage<entt::entity>().size();
  // 统计压力窗口内尚未到期的临时实体（弹道/场地/特效），其规模应有界。
  size_t transientAlive = 0;
  for (const auto [entity] : registry.storage<entt::entity>().each()) {
    if (std::find(baselineEntitySet.begin(), baselineEntitySet.end(), entity) ==
        baselineEntitySet.end()) {
      ++transientAlive;
    }
  }
  const size_t finalEntities = registry.storage<entt::entity>().size();
  const size_t finalStatusStorage = registry.storage<SkillStatusComponent>().size();
  const size_t finalExecutionStorage = registry.storage<SkillExecution>().size();
  const size_t finalVfxStorage =
      registry.storage<NoMoreDay::vfx::VFXPlayerComponent>().size();
  const size_t finalWorkingSet = CurrentWorkingSetBytes();
  const auto *finalStatuses = registry.try_get<SkillStatusComponent>(player);
  REQUIRE_MESSAGE(finalStatuses != nullptr,
                  "stress player lost status component after run");

  std::stringstream summary;
  summary << "stress frames=" << kStressFrames << " casts=" << castCount
          << " vfx_submits=" << vfxSubmitCount << " events=" << eventCount
          << " peak_vfx=" << peakVfxPlayers
          << " peak_vfx_budget=" << kStressMaxVfxPlayers
          << " steady_entities=["
          << (steadyMinEntities == static_cast<size_t>(-1) ? 0 : steadyMinEntities)
          << "," << steadyMaxEntities << "]"
          << " raw_final_entities=" << rawFinalEntities
          << " transient_alive=" << transientAlive
          << " entities=" << finalEntities
          << " status_storage=" << finalStatusStorage
          << " execution_storage=" << finalExecutionStorage
          << " vfx_storage=" << finalVfxStorage
          << " working_set_delta_kb="
          << ((finalWorkingSet > baselineWorkingSet)
                  ? (finalWorkingSet - baselineWorkingSet) / 1024
                  : 0)
          << " peak_working_set_delta_kb="
          << ((peakWorkingSet > baselineWorkingSet)
                  ? (peakWorkingSet - baselineWorkingSet) / 1024
                  : 0);
  LOG_WARN("Stage5.4 32-slot status stress: {} "
           "(>=500 casts, 1800 frames, stable capacity)",
           summary.str());

  CHECK_MESSAGE(castCount >= 500, "stress scenario produced too few casts");
  CHECK_MESSAGE(eventCount == kStressFrames,
                "stress scenario lost combat events");
  CHECK_MESSAGE(static_cast<int>(finalStatuses->ClampedCount()) ==
                    static_cast<int>(StressStatusIds().size()),
                "status capacity changed during stress run");
  CHECK_MESSAGE(steadyMaxEntities - steadyMinEntities <= 16,
                "entity count kept growing during steady state");
  CHECK_MESSAGE(vfxSubmitCount >= 300,
                "stress scenario produced too few vfx submissions");
  CHECK_MESSAGE(finalEntities <= steadyMaxEntities + 16,
                "entity count grew after the steady state window");
  CHECK_MESSAGE(transientAlive <= 128,
                "transient entity population exceeded the documented bound");
  CHECK_MESSAGE(finalStatusStorage == baselineStatusStorage,
                "status component storage grew during stress run");
  // 结束瞬间仍在推进的技能执行与特效播放器数量有界，不属于泄漏。
  CHECK_MESSAGE(finalExecutionStorage <= 8,
                "skill execution storage leaked during stress run");
  CHECK_MESSAGE(finalVfxStorage <= kStressMaxVfxPlayers,
                "vfx player storage leaked during stress run");
  CHECK_MESSAGE(peakVfxPlayers <= kStressMaxVfxPlayers,
                "vfx player count exceeded the 64 slot budget");
  CHECK_MESSAGE(finalWorkingSet <= baselineWorkingSet + (64u * 1024u * 1024u),
                "working set grew beyond the 64MB tolerance");

  // 显式清空注册表，避免残留的演出实体在注册表析构时访问已销毁的服务。
  registry.clear();
  // 与 GameplayState::Shutdown 对齐，先于进程静态析构释放渲染侧单例资源。
  NoMoreDay::vfx::VFXSequenceManager::Get().Shutdown();
  render::MaterialManager::Get().Shutdown();
}
} // namespace NoMoreDay::tests
