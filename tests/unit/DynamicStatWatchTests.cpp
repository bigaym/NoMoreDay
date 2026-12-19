#include "TestCommon.hpp"

#include "doctest.h"

#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DynamicStatWatchComponent.hpp"
#include "game/foundation/components/EntityModifierRuntimeComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/stats/AttributePipeline.hpp"
#include "game/foundation/components/ModifierContext.hpp"
#include "game/systems/modifier/ModifierEvaluator.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"
#include "game/systems/modifier/ModifierRuntimeTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace {

using NoMoreDay::CombatStats;
using NoMoreDay::DynamicStatWatchComponent;
using NoMoreDay::EntityModifierRuntimeComponent;
using NoMoreDay::ModifierConditionFlags;
using NoMoreDay::ModifierOpCode;
using NoMoreDay::ModifierRecordRequest;
using NoMoreDay::ModifierRuntimeFilter;
using NoMoreDay::ModifierRuntimeHeader;
using NoMoreDay::ModifierRuntimeOp;
using NoMoreDay::ModifierRuntimeRecord;
using NoMoreDay::ModifierRuntimeRegistry;
using NoMoreDay::StatsDirty;

template <typename T>
void AppendBytes(std::vector<uint8_t> &out, const T &value) {
  const auto *bytes = reinterpret_cast<const uint8_t *>(&value);
  out.insert(out.end(), bytes, bytes + sizeof(T));
}

ModifierRuntimeOp MakeOp(const ModifierOpCode opcode, const uint32_t target,
                         const uint32_t source = 0u,
                         const float param = 0.0f) {
  ModifierRuntimeOp op;
  op.opcode = static_cast<uint16_t>(opcode);
  op.target_u32 = target;
  op.source_u32 = source;
  op.param_f32 = param;
  return op;
}

// 构造多记录合成注册表：每个记录各自持有独立 op 段，共享一个过滤器。
std::vector<uint8_t> BuildRecordsBlob(
    const std::vector<uint32_t> &recordIds,
    const std::vector<std::vector<ModifierRuntimeOp>> &recordOps) {
  REQUIRE(recordIds.size() == recordOps.size());
  ModifierRuntimeFilter filter;
  filter.profession_mask = 1ull;

  std::vector<ModifierRuntimeRecord> records;
  std::vector<ModifierRuntimeOp> ops;
  for (size_t i = 0; i < recordIds.size(); ++i) {
    ModifierRuntimeRecord record;
    record.id = recordIds[i];
    record.filter_index = 0;
    record.op_offset = static_cast<uint32_t>(ops.size());
    record.op_count = static_cast<uint32_t>(recordOps[i].size());
    records.push_back(record);
    ops.insert(ops.end(), recordOps[i].begin(), recordOps[i].end());
  }

  ModifierRuntimeHeader header;
  header.record_count = static_cast<uint32_t>(records.size());
  header.filter_count = 1;
  header.op_count = static_cast<uint32_t>(ops.size());
  header.index_count = 0;
  header.records_offset = sizeof(ModifierRuntimeHeader);
  header.filters_offset =
      header.records_offset +
      static_cast<uint32_t>(records.size() * sizeof(ModifierRuntimeRecord));
  header.ops_offset =
      header.filters_offset + static_cast<uint32_t>(sizeof(ModifierRuntimeFilter));
  header.index_offset =
      header.ops_offset +
      static_cast<uint32_t>(ops.size() * sizeof(ModifierRuntimeOp));
  header.crc32 = 0;

  std::vector<uint8_t> blob;
  AppendBytes(blob, header);
  for (const auto &record : records) {
    AppendBytes(blob, record);
  }
  AppendBytes(blob, filter);
  for (const auto &op : ops) {
    AppendBytes(blob, op);
  }
  NoMoreDay::ModifierRuntimeRegistry::StampBlobCrc32(blob);
  return blob;
}

std::vector<uint8_t> BuildSingleOpRecordBlob(
    const uint32_t recordId, const std::vector<ModifierRuntimeOp> &ops) {
  return BuildRecordsBlob({recordId}, {ops});
}

void AddBasePlayerComponents(entt::registry &registry, entt::entity entity,
                             const float strength, const float dexterity,
                             const float intelligence, const float vitality) {
  registry.emplace<PlayerTag>(entity);
  registry.emplace<CombatStats>(entity);
  registry.emplace<NoMoreDay::GlobalModifierComponent>(entity);
  registry.emplace<NoMoreDay::ActiveSkillsComponent>(entity);
  registry.emplace<NoMoreDay::EquipmentComponent>(entity);
  auto &primary = registry.emplace<NoMoreDay::PrimaryStats>(entity);
  primary.strength = strength;
  primary.dexterity = dexterity;
  primary.intelligence = intelligence;
  primary.vitality = vitality;
}

} // namespace

TEST_CASE("[Unit] DynamicStatWatch - POD layout and watch mask mapping") {
  static_assert(std::is_trivially_copyable_v<DynamicStatWatchComponent>);
  static_assert(std::is_standard_layout_v<DynamicStatWatchComponent>);
  static_assert(sizeof(DynamicStatWatchComponent) == 32u);
  CHECK(sizeof(DynamicStatWatchComponent) == 32u);
  CHECK(offsetof(DynamicStatWatchComponent, watch_mask) == 0u);
  CHECK(offsetof(DynamicStatWatchComponent, check_timer) == 4u);
  CHECK(offsetof(DynamicStatWatchComponent, last_hp_pct_bucket) == 8u);
  CHECK(offsetof(DynamicStatWatchComponent, last_condition_flags) == 12u);
  CHECK(offsetof(DynamicStatWatchComponent, last_mana_bucket) == 16u);
  CHECK(offsetof(DynamicStatWatchComponent, last_barrier_bucket) == 20u);
  CHECK(offsetof(DynamicStatWatchComponent, last_status_signature) == 24u);
  CHECK(offsetof(DynamicStatWatchComponent, last_aura_count) == 28u);

  using namespace NoMoreDay::DynamicStatWatch;
  CHECK(WatchBitForDynamicSource(NoMoreDay::DynamicSourceKind::MissingHpPercent) ==
        kWatchMissingHpPercent);
  CHECK(WatchBitForDynamicSource(NoMoreDay::DynamicSourceKind::CurrentHpPercent) ==
        kWatchCurrentHpPercent);
  CHECK(WatchBitForDynamicSource(NoMoreDay::DynamicSourceKind::CurrentMana) ==
        kWatchCurrentMana);
  CHECK(WatchBitForDynamicSource(NoMoreDay::DynamicSourceKind::CurrentBarrier) ==
        kWatchCurrentBarrier);
  CHECK(WatchBitForDynamicSource(
            NoMoreDay::DynamicSourceKind::ActiveStatusStacks) ==
        kWatchActiveStatusStacks);
  CHECK(WatchBitForDynamicSource(NoMoreDay::DynamicSourceKind::ActiveAuraCount) ==
        kWatchActiveAuraCount);
  CHECK(WatchBitForDynamicSource(static_cast<NoMoreDay::DynamicSourceKind>(0)) ==
        0u);
  CHECK(WatchBitForConditionFlag(ModifierConditionFlags::LowHealth) ==
        kWatchLowHealth);
  CHECK(WatchBitForConditionFlag(ModifierConditionFlags::FullHealth) ==
        kWatchFullHealth);
  CHECK(WatchBitForConditionFlag(ModifierConditionFlags::HasBarrier) ==
        kWatchHasBarrier);
  CHECK(WatchBitForConditionFlag(ModifierConditionFlags::None) == 0u);
}

TEST_CASE("[Unit] DynamicStatWatch - 5Hz throttle and initialization") {
  entt::registry registry;
  const auto entity = registry.create();
  registry.emplace<CombatStats>(entity);
  auto &health = registry.emplace<HealthComponent>(entity);
  health.current = 100.0f;
  health.max = 100.0f;
  auto &watch = registry.emplace<DynamicStatWatchComponent>(entity);
  watch.watch_mask =
      NoMoreDay::DynamicStatWatch::kWatchMissingHpPercent |
      NoMoreDay::DynamicStatWatch::kWatchLowHealth;

  // 首次检查初始化快照，不误置脏。
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK_FALSE(registry.any_of<StatsDirty>(entity));
  CHECK(watch.last_hp_pct == doctest::Approx(100.0f));

  // 修改生命，但节流窗口未到 0.2s，不检查也不置脏。
  health.current = 20.0f;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.1f);
  CHECK_FALSE(registry.any_of<StatsDirty>(entity));

  // 累计到 0.2s 后触发跨档位与 LowHealth 条件变化。
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.1f);
  CHECK(registry.any_of<StatsDirty>(entity));
  CHECK(watch.last_hp_pct == doctest::Approx(20.0f));
}

TEST_CASE("[Unit] DynamicStatWatch - threshold changes dirty for each source") {
  entt::registry registry;
  const auto entity = registry.create();
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.mana = 100.0f;
  stats.barrier = 0.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.current = 100.0f;
  health.max = 100.0f;
  registry.emplace<Velocity>(entity);
  auto &watch = registry.emplace<DynamicStatWatchComponent>(entity);
  using namespace NoMoreDay::DynamicStatWatch;
  watch.watch_mask = kWatchCurrentHpPercent | kWatchMissingHpPercent |
                     kWatchCurrentMana | kWatchCurrentBarrier |
                     kWatchStationary | kWatchMoving | kWatchHasBarrier;

  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK_FALSE(registry.any_of<StatsDirty>(entity));

  // 精确生命百分比变化置脏，不再使用 1% 整数桶。
  health.current = 80.5f;
  registry.clear<StatsDirty>();
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK(registry.any_of<StatsDirty>(entity));
  registry.clear<StatsDirty>();
  health.current = 80.9f;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK(registry.any_of<StatsDirty>(entity));
  registry.clear<StatsDirty>();

  health.current = 79.5f;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK(registry.any_of<StatsDirty>(entity));
  registry.clear<StatsDirty>();

  // 法力按千分之一刻度比较：小于刻度的变化不置脏，跨刻度置脏。
  stats.mana = 100.0004f;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK_FALSE(registry.any_of<StatsDirty>(entity));
  stats.mana = 100.9f;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK(registry.any_of<StatsDirty>(entity));
  registry.clear<StatsDirty>();
  stats.mana = 101.0f;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK(registry.any_of<StatsDirty>(entity));
  registry.clear<StatsDirty>();

  // 护盾从 0 到正值：跨桶且 HasBarrier 条件变化。
  stats.barrier = 5.0f;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK(registry.any_of<StatsDirty>(entity));
  registry.clear<StatsDirty>();

  // 移动条件变化。
  registry.get<Velocity>(entity).vx = 100.0f;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK(registry.any_of<StatsDirty>(entity));
}

TEST_CASE("[Unit] DynamicStatWatch - zero mask and no component are no-op") {
  entt::registry registry;
  const auto entity = registry.create();
  registry.emplace<CombatStats>(entity);
  const auto health = registry.emplace<HealthComponent>(entity);
  registry.get<HealthComponent>(entity).current = 50.0f;
  registry.get<HealthComponent>(entity).max = 100.0f;
  auto &watch = registry.emplace<DynamicStatWatchComponent>(entity);
  watch.watch_mask = 0u;

  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK_FALSE(registry.any_of<StatsDirty>(entity));
  CHECK(watch.check_timer == doctest::Approx(0.0f));

  // 只有 P3 状态/光环监听位、当前无数据源时不得误置脏。
  watch.watch_mask = NoMoreDay::DynamicStatWatch::kWatchActiveStatusStacks |
                     NoMoreDay::DynamicStatWatch::kWatchActiveAuraCount;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK_FALSE(registry.any_of<StatsDirty>(entity));

  // 无任何监听组件的路径不产生开销也不报错。
  entt::registry plainRegistry;
  const auto plainEntity = plainRegistry.create();
  plainRegistry.emplace<CombatStats>(plainEntity);
  NoMoreDay::StatsSystem::UpdateDynamicWatches(plainRegistry, 0.2f);
  CHECK_FALSE(plainRegistry.any_of<StatsDirty>(plainEntity));
}

TEST_CASE("[Unit] StatsSystem - UpdateDynamicWatches dirty consumed same frame") {
  entt::registry registry;
  const auto entity = registry.create();
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.effective_strength = 0.0f;
  auto &primary = registry.emplace<NoMoreDay::PrimaryStats>(entity);
  primary.strength = 25.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.current = 100.0f;
  health.max = 100.0f;
  auto &watch = registry.emplace<DynamicStatWatchComponent>(entity);
  watch.watch_mask = NoMoreDay::DynamicStatWatch::kWatchCurrentHpPercent;

  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  CHECK_FALSE(registry.any_of<StatsDirty>(entity));
  health.current = 40.0f;
  NoMoreDay::StatsSystem::UpdateDynamicWatches(registry, 0.2f);
  REQUIRE(registry.any_of<StatsDirty>(entity));

  NoMoreDay::StatsSystem::update(registry);
  CHECK_FALSE(registry.any_of<StatsDirty>(entity));
  CHECK(stats.effective_strength == doctest::Approx(25.0f));
}

TEST_CASE("[Unit] AttributePipeline - UMR v3 Stats and DynamicStats integration") {
  ModifierRuntimeRestoreGuard runtimeGuard;
  auto &runtimeRegistry = ModifierRuntimeRegistry::Get();
  const uint32_t statsRecordId = 910101u;
  const uint32_t dynamicRecordId = 910102u;
  REQUIRE(runtimeRegistry.LoadFromBytes(BuildRecordsBlob(
      {statsRecordId, dynamicRecordId},
      {
          {MakeOp(ModifierOpCode::ADD_STAT_FLAT, 0u, 0u, 15.0f)},
          {
              MakeOp(ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT, 0u, 1u, 0.5f),
          },
      })));

  // 无 UMR 载体组件：既有行为基线。
  entt::registry baseRegistry;
  const auto baseEntity = baseRegistry.create();
  AddBasePlayerComponents(baseRegistry, baseEntity, 10.0f, 20.0f, 0.0f, 0.0f);
  NoMoreDay::AttributePipeline::Calculate(baseRegistry, baseEntity);
  const auto &baseStats = baseRegistry.get<CombatStats>(baseEntity);
  CHECK(baseStats.effective_strength == doctest::Approx(10.0f));
  CHECK(baseStats.armor == doctest::Approx(20.0f));

  // Stats 路径 + DynamicStats 路径影响最终 CombatStats。
  entt::registry registry;
  const auto entity = registry.create();
  AddBasePlayerComponents(registry, entity, 10.0f, 20.0f, 0.0f, 0.0f);
  auto &health = registry.emplace<HealthComponent>(entity);
  health.current = 25.0f;
  health.max = 100.0f; // missing_hp_pct = 75 -> +37.5 Strength
  auto &umr = registry.emplace<EntityModifierRuntimeComponent>(entity);
  REQUIRE(umr.Add({statsRecordId, false, 0.0f, NoMoreDay::kAllStatTargets}));
  REQUIRE(umr.Add({dynamicRecordId, false, 0.0f, NoMoreDay::kAllStatTargets}));
  NoMoreDay::AttributePipeline::Calculate(registry, entity);
  const auto &stats = registry.get<CombatStats>(entity);
  // Stats +15，DynamicStats 追加 75 * 0.5 = 37.5，总计 62.5。
  CHECK(stats.effective_strength == doctest::Approx(62.5f));
  // 派生护甲按 Pass 1 终值计算：Pass 1 Strength=25 -> Armor=50；
  // Pass 2 的 Strength 增量不回写级联到 Armor。
  CHECK(stats.armor == doctest::Approx(50.0f));
}

TEST_CASE("[Unit] AttributePipeline - Pass 2 single hop is order independent") {
  ModifierRuntimeRestoreGuard runtimeGuard;
  auto &runtimeRegistry = ModifierRuntimeRegistry::Get();
  const uint32_t convertToPhysId = 910201u;
  const uint32_t convertToStrId = 910202u;
  REQUIRE(runtimeRegistry.LoadFromBytes(BuildRecordsBlob(
      {convertToPhysId, convertToStrId},
      {
          {MakeOp(ModifierOpCode::STAT_CONVERT_TO_FLAT, 9u, 1u, 1.0f)},
          {MakeOp(ModifierOpCode::STAT_CONVERT_TO_FLAT, 0u, 9u, 0.1f)},
      })));

  // 基线：同主属性、无 UMR 记录时 Pass 1 的物理伤害原始值。
  entt::registry baseRegistry;
  const auto baseEntity = baseRegistry.create();
  AddBasePlayerComponents(baseRegistry, baseEntity, 10.0f, 20.0f, 0.0f, 0.0f);
  NoMoreDay::AttributePipeline::Calculate(baseRegistry, baseEntity);
  const auto &baseStats = baseRegistry.get<CombatStats>(baseEntity);
  const float baseStrength = baseStats.effective_strength;
  const float pass1PhysicalRaw = baseStats.damage_multipliers[0] * 100.0f;

  const auto calculateWithOrder =
      [&](const bool reversOrder) -> CombatStats {
    entt::registry registry;
    const auto entity = registry.create();
    AddBasePlayerComponents(registry, entity, 10.0f, 20.0f, 0.0f, 0.0f);
    auto &umr = registry.emplace<EntityModifierRuntimeComponent>(entity);
    if (reversOrder) {
      REQUIRE(umr.Add({convertToStrId, false, 0.0f,
                       NoMoreDay::kAllStatTargets}));
      REQUIRE(umr.Add({convertToPhysId, false, 0.0f,
                       NoMoreDay::kAllStatTargets}));
    } else {
      REQUIRE(umr.Add({convertToPhysId, false, 0.0f,
                       NoMoreDay::kAllStatTargets}));
      REQUIRE(umr.Add({convertToStrId, false, 0.0f,
                       NoMoreDay::kAllStatTargets}));
    }
    NoMoreDay::AttributePipeline::Calculate(registry, entity);
    return registry.get<CombatStats>(entity);
  };

  const CombatStats forward = calculateWithOrder(false);
  const CombatStats reverse = calculateWithOrder(true);

  // Phys->Str 读取 Pass 1 物理伤害快照，不吞掉同帧 Dex->Phys 的二次增量。
  const float expectedStrength = baseStrength + 0.1f * pass1PhysicalRaw;
  CHECK(forward.effective_strength == doctest::Approx(expectedStrength));
  CHECK(reverse.effective_strength == doctest::Approx(expectedStrength));
  CHECK(forward.effective_strength == doctest::Approx(reverse.effective_strength));
  CHECK(forward.damage_multipliers[0] ==
        doctest::Approx(reverse.damage_multipliers[0]));
  // Dex->Phys 的增量仍应体现在最终物理伤害倍率中。
  CHECK(forward.damage_multipliers[0] > baseStats.damage_multipliers[0]);

  // EvaluateStatsInto 与旧 ModifierDelta 路径等价性补充校验。
  const std::vector<uint32_t> ids = {convertToPhysId, convertToStrId};
  const std::vector<ModifierRecordRequest> requests = {
      {convertToPhysId, false, 0.0f, NoMoreDay::kAllStatTargets},
      {convertToStrId, false, 0.0f, NoMoreDay::kAllStatTargets},
  };
  float pass1[NoMoreDay::Detail::kStatAccumCount]{};
  pass1[1] = 20.0f;
  pass1[9] = pass1PhysicalRaw;
  NoMoreDay::ModifierEvalContext ctx;
  ctx.profession_id = 0u;
  ctx.pass1_stats = pass1;

  const NoMoreDay::ModifierDelta delta =
      NoMoreDay::ModifierEvaluator::Evaluate(runtimeRegistry, requests, ctx);
  NoMoreDay::StatAccumBuffer out;
  out.Clear();
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      runtimeRegistry, requests, ctx, NoMoreDay::ModifierOpCategory::DynamicStats,
      out);
  CHECK(out.GetFlat(9u) == doctest::Approx(delta.flat.at(9u)));
  CHECK(out.GetFlat(0u) == doctest::Approx(delta.flat.at(0u)));
  CHECK(out.GetFlat(9u) == doctest::Approx(20.0f));
  CHECK(out.GetFlat(0u) == doctest::Approx(0.1f * pass1PhysicalRaw));
}
