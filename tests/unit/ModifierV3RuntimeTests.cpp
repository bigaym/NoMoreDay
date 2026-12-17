#include "doctest.h"

#include "game/foundation/components/Stats.hpp"
#include "game/systems/modifier/ModifierContext.hpp"
#include "game/systems/modifier/ModifierEvaluator.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"
#include "game/systems/modifier/ModifierRuntimeTypes.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

namespace {

using NoMoreDay::ModifierEvalContext;
using NoMoreDay::ModifierOpCode;
using NoMoreDay::ModifierOpFlags;
using NoMoreDay::ModifierRecordRequest;
using NoMoreDay::ModifierRuntimeFilter;
using NoMoreDay::ModifierRuntimeHeader;
using NoMoreDay::ModifierRuntimeOp;
using NoMoreDay::ModifierRuntimeRecord;
using NoMoreDay::ModifierRuntimeRegistry;
using NoMoreDay::ModifierDelta;
using NoMoreDay::StatAccumBuffer;

template <typename T>
void AppendStructV3(std::vector<uint8_t> &out, const T &value) {
  const auto *bytes = reinterpret_cast<const uint8_t *>(&value);
  out.insert(out.end(), bytes, bytes + sizeof(T));
}

std::vector<uint8_t> BuildV3Blob(const std::vector<ModifierRuntimeRecord> &records,
                                 const std::vector<ModifierRuntimeFilter> &filters,
                                 const std::vector<ModifierRuntimeOp> &ops,
                                 const std::vector<uint32_t> &index) {
  ModifierRuntimeHeader header;
  header.record_count = static_cast<uint32_t>(records.size());
  header.filter_count = static_cast<uint32_t>(filters.size());
  header.op_count = static_cast<uint32_t>(ops.size());
  header.index_count = static_cast<uint32_t>(index.size());
  header.records_offset = sizeof(ModifierRuntimeHeader);
  header.filters_offset =
      header.records_offset +
      static_cast<uint32_t>(records.size() * sizeof(ModifierRuntimeRecord));
  header.ops_offset =
      header.filters_offset +
      static_cast<uint32_t>(filters.size() * sizeof(ModifierRuntimeFilter));
  header.index_offset =
      header.ops_offset +
      static_cast<uint32_t>(ops.size() * sizeof(ModifierRuntimeOp));
  header.crc32 = 0;

  std::vector<uint8_t> blob;
  blob.reserve(header.index_offset + index.size() * sizeof(uint32_t));
  AppendStructV3(blob, header);
  for (const auto &record : records) {
    AppendStructV3(blob, record);
  }
  for (const auto &filter : filters) {
    AppendStructV3(blob, filter);
  }
  for (const auto &op : ops) {
    AppendStructV3(blob, op);
  }
  for (const uint32_t value : index) {
    AppendStructV3(blob, value);
  }
  NoMoreDay::ModifierRuntimeRegistry::StampBlobCrc32(blob);
  return blob;
}

ModifierRuntimeOp MakeOp(const ModifierOpCode opcode, const uint32_t target,
                         const uint32_t source = 0u,
                         const float param = 0.0f,
                         const uint16_t flags = 0u) {
  ModifierRuntimeOp op;
  op.opcode = static_cast<uint16_t>(opcode);
  op.flags = flags;
  op.target_u32 = target;
  op.source_u32 = source;
  op.param_f32 = param;
  return op;
}

std::vector<uint8_t> BuildSingleRecordBlob(
    const uint32_t recordId, const ModifierRuntimeFilter &filter,
    const std::vector<ModifierRuntimeOp> &ops,
    const std::vector<uint32_t> &index = {}) {
  ModifierRuntimeRecord record;
  record.id = recordId;
  record.filter_index = 0;
  record.op_offset = 0;
  record.op_count = static_cast<uint32_t>(ops.size());
  return BuildV3Blob({record}, {filter}, ops, index);
}

ModifierEvalContext MakeBaseContext() {
  ModifierEvalContext ctx;
  ctx.profession_id = 0u;
  return ctx;
}

} // namespace

TEST_CASE("[Unit] ModifierV3Runtime - ABI sizes and v2 binary rejection") {
  CHECK(sizeof(ModifierRuntimeHeader) == 64u);
  CHECK(sizeof(ModifierRuntimeRecord) == 24u);
  CHECK(sizeof(ModifierRuntimeFilter) == 64u);
  CHECK(sizeof(ModifierRuntimeOp) == 16u);
  CHECK(ModifierRuntimeHeader::kFormatVersion == 3u);
  static_assert(std::is_trivially_copyable_v<StatAccumBuffer>);

  ModifierRuntimeFilter filter;
  filter.profession_mask = 1ull;
  const std::vector<uint8_t> v3Blob = BuildSingleRecordBlob(
      900001u, filter, {MakeOp(ModifierOpCode::ADD_STAT_FLAT, 4u, 0u, 50.0f)});

  ModifierRuntimeRegistry registry;
  REQUIRE(registry.LoadFromBytes(v3Blob));
  CHECK(registry.RecordCount() == 1u);

  // 把同一份二进制头改成 v2，Registry 必须严格拒收，不能走 v2 兼容分支。
  std::vector<uint8_t> v2Blob = v3Blob;
  ModifierRuntimeHeader header;
  std::memcpy(&header, v2Blob.data(), sizeof(header));
  header.format_version = 2u;
  std::memcpy(v2Blob.data(), &header, sizeof(header));
  ModifierRuntimeRegistry rejecting;
  CHECK_FALSE(rejecting.LoadFromBytes(v2Blob));
  CHECK(rejecting.RecordCount() == 0u);
}

TEST_CASE("[Unit] ModifierV3Runtime - EvaluateStatsInto matches legacy ops") {
  ModifierRuntimeFilter filter;
  filter.profession_mask = 1ull;
  const uint32_t recordId = 900002u;
  const std::vector<uint8_t> blob = BuildSingleRecordBlob(
      recordId, filter,
      {
          MakeOp(ModifierOpCode::ADD_STAT_FLAT, 4u, 0u, 25.0f),
          MakeOp(ModifierOpCode::ADD_STAT_PERCENT_ADD, 7u, 0u, 0.2f),
          MakeOp(ModifierOpCode::ADD_STAT_PERCENT_MULT, 4u, 0u, 0.1f),
      });

  ModifierRuntimeRegistry registry;
  REQUIRE(registry.LoadFromBytes(blob));
  const ModifierEvalContext ctx = MakeBaseContext();

  const std::span<const uint32_t> recordIds(&recordId, 1);
  const ModifierDelta delta =
      NoMoreDay::ModifierEvaluator::Evaluate(registry, recordIds, ctx);

  StatAccumBuffer out;
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      registry, recordIds, ctx, NoMoreDay::ModifierOpCategory::Stats, out);

  CHECK(out.GetFlat(4u) == doctest::Approx(delta.flat.at(4u)));
  CHECK(out.GetPercentAdd(7u) == doctest::Approx(delta.percent_add.at(7u)));
  CHECK(out.GetPercentMult(4u) ==
        doctest::Approx(delta.percent_mult.at(4u)));

  // 请求重载与 override 语义与旧 API 保持一致。
  const ModifierRecordRequest request{recordId, true, 0.5f,
                                      NoMoreDay::kAllStatTargets};
  const std::span<const ModifierRecordRequest> requests(&request, 1);
  const ModifierDelta overrideDelta =
      NoMoreDay::ModifierEvaluator::Evaluate(registry, requests, ctx);
  StatAccumBuffer overrideOut;
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      registry, requests, ctx, NoMoreDay::ModifierOpCategory::Stats,
      overrideOut);
  CHECK(overrideOut.GetPercentMult(4u) ==
        doctest::Approx(overrideDelta.percent_mult.at(4u)));
  CHECK(overrideOut.GetPercentMult(4u) == doctest::Approx(1.5f));

  // 类别掩码不匹配时跳过所有算子，清空缓冲恢复单位状态。
  StatAccumBuffer eventsOut;
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      registry, requests, ctx, NoMoreDay::ModifierOpCategory::Events,
      eventsOut);
  CHECK(eventsOut.GetFlat(4u) == doctest::Approx(0.0f));
  CHECK(eventsOut.GetPercentMult(4u) == doctest::Approx(1.0f));
  overrideOut.Clear();
  CHECK(overrideOut.GetPercentMult(4u) == doctest::Approx(1.0f));
}

TEST_CASE("[Unit] ModifierV3Runtime - op 50/51 passthrough stat conversion") {
  ModifierRuntimeFilter filter;
  filter.profession_mask = 1ull;
  const uint32_t recordId = 900003u;
  const std::vector<uint8_t> blob = BuildSingleRecordBlob(
      recordId, filter,
      {
          MakeOp(ModifierOpCode::STAT_CONVERT_TO_FLAT, 4u, 1u, 0.5f),
          MakeOp(ModifierOpCode::STAT_CONVERT_TO_PERCENT_ADD, 7u, 2u, 0.2f),
      });

  ModifierRuntimeRegistry registry;
  REQUIRE(registry.LoadFromBytes(blob));

  std::array<float, NoMoreDay::Detail::kStatAccumCount> pass1{};
  pass1[1] = 100.0f;
  pass1[2] = 50.0f;

  ModifierEvalContext ctx = MakeBaseContext();
  ctx.pass1_stats = pass1.data();

  const std::span<const uint32_t> recordIds(&recordId, 1);
  StatAccumBuffer out;
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      registry, recordIds, ctx, NoMoreDay::ModifierOpCategory::DynamicStats,
      out);
  CHECK(out.GetFlat(4u) == doctest::Approx(50.0f));
  CHECK(out.GetPercentAdd(7u) == doctest::Approx(10.0f));
  // Pass 1 分类不包含 50..54。
  StatAccumBuffer statsOut;
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      registry, recordIds, ctx, NoMoreDay::ModifierOpCategory::Stats,
      statsOut);
  CHECK(statsOut.GetFlat(4u) == doctest::Approx(0.0f));
  CHECK(statsOut.GetPercentAdd(7u) == doctest::Approx(0.0f));

  // pass1_stats 为空时安全跳过，不产生贡献。
  ModifierEvalContext noSnapshotCtx = MakeBaseContext();
  StatAccumBuffer noSnapshotOut;
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      registry, recordIds, noSnapshotCtx,
      NoMoreDay::ModifierOpCategory::DynamicStats, noSnapshotOut);
  CHECK(noSnapshotOut.GetFlat(4u) == doctest::Approx(0.0f));
  CHECK(noSnapshotOut.GetPercentAdd(7u) == doctest::Approx(0.0f));
}

TEST_CASE("[Unit] ModifierV3Runtime - op 52/53/54 dynamic source scaling") {
  ModifierRuntimeFilter filter;
  filter.profession_mask = 1ull;
  filter.required_status_skill_id = 3001u;
  const uint32_t recordId = 900004u;
  const std::vector<uint8_t> blob = BuildSingleRecordBlob(
      recordId, filter,
      {
          MakeOp(ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT, 4u, 1u, 0.5f),
          MakeOp(ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_ADD, 7u, 3u,
                 0.1f),
          MakeOp(ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_MULT, 7u, 5u,
                 0.01f),
      });

  ModifierRuntimeRegistry registry;
  REQUIRE(registry.LoadFromBytes(blob));

  ModifierEvalContext ctx = MakeBaseContext();
  ctx.missing_hp_pct = 40.0f;
  ctx.current_mana = 300.0f;
  ctx.active_statuses[0] = {3001u, 5};
  ctx.active_status_count = 1;

  const std::span<const uint32_t> recordIds(&recordId, 1);
  StatAccumBuffer out;
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      registry, recordIds, ctx, NoMoreDay::ModifierOpCategory::DynamicStats,
      out);
  CHECK(out.GetFlat(4u) == doctest::Approx(20.0f));
  CHECK(out.GetPercentAdd(7u) == doctest::Approx(30.0f));
  CHECK(out.GetPercentMult(7u) == doctest::Approx(1.05f));
}

TEST_CASE("[Unit] ModifierV3Runtime - op flags scale by points stacks and source") {
  ModifierRuntimeFilter filter;
  filter.profession_mask = 1ull;
  filter.node_whitelist_offset = 0u;
  filter.node_whitelist_count = 1u;
  const uint32_t nodeId = 501u;
  const uint32_t recordId = 900005u;
  const std::vector<uint8_t> blob = BuildSingleRecordBlob(
      recordId, filter,
      {
          MakeOp(ModifierOpCode::ADD_STAT_FLAT, 4u, 0u, 10.0f,
                 static_cast<uint16_t>(ModifierOpFlags::ScaleByNodePoints)),
          MakeOp(ModifierOpCode::ADD_STAT_PERCENT_ADD, 7u, 3001u, 2.5f,
                 static_cast<uint16_t>(ModifierOpFlags::ScaleByStatusStacks)),
          MakeOp(ModifierOpCode::ADD_STAT_FLAT, 4u, 1u, 2.0f,
                 static_cast<uint16_t>(ModifierOpFlags::ScaleByDynamicSource)),
          MakeOp(ModifierOpCode::ADD_STAT_FLAT, 4u, 3001u, 1.0f,
                 static_cast<uint16_t>(
                     ModifierOpFlags::ScaleByNodePoints |
                     ModifierOpFlags::ScaleByStatusStacks)),
      },
      {nodeId});

  ModifierRuntimeRegistry registry;
  REQUIRE(registry.LoadFromBytes(blob));

  ModifierEvalContext ctx = MakeBaseContext();
  ctx.active_node_ids = {nodeId};
  ctx.node_points = {{nodeId, 3u}};
  ctx.active_statuses[0] = {3001u, 4};
  ctx.active_status_count = 1;
  ctx.missing_hp_pct = 25.0f;

  const std::span<const uint32_t> recordIds(&recordId, 1);
  StatAccumBuffer out;
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      registry, recordIds, ctx, NoMoreDay::ModifierOpCategory::Stats, out);
  // flat: 10*3 (NodePoints) + 2*25 (DynamicSource) + 1*4 (组合 flag 后者覆盖) = 84
  CHECK(out.GetFlat(4u) == doctest::Approx(84.0f));
  // percent_add: 2.5*4 (StatusStacks) = 10
  CHECK(out.GetPercentAdd(7u) == doctest::Approx(10.0f));

  // ScaleByStatusStacks 层数为 0 时该 op 被跳过。
  ModifierEvalContext noStacksCtx = MakeBaseContext();
  noStacksCtx.active_node_ids = {nodeId};
  noStacksCtx.node_points = {{nodeId, 3u}};
  noStacksCtx.missing_hp_pct = 25.0f;
  StatAccumBuffer noStacksOut;
  NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
      registry, recordIds, noStacksCtx,
      NoMoreDay::ModifierOpCategory::Stats, noStacksOut);
  CHECK(noStacksOut.GetPercentAdd(7u) == doctest::Approx(0.0f));
}

TEST_CASE("[Unit] ModifierV3Runtime - v3 filter conditions") {
  // required_status_skill_id
  {
    ModifierRuntimeFilter filter;
    filter.profession_mask = 1ull;
    filter.required_status_skill_id = 3001u;
    const uint32_t recordId = 900006u;
    const std::vector<uint8_t> blob = BuildSingleRecordBlob(
        recordId, filter,
        {MakeOp(ModifierOpCode::ADD_STAT_FLAT, 4u, 0u, 12.0f)});
    ModifierRuntimeRegistry registry;
    REQUIRE(registry.LoadFromBytes(blob));
    const std::span<const uint32_t> recordIds(&recordId, 1);

    ModifierEvalContext inactive = MakeBaseContext();
    StatAccumBuffer inactiveOut;
    NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
        registry, recordIds, inactive, NoMoreDay::ModifierOpCategory::Stats,
        inactiveOut);
    CHECK(inactiveOut.GetFlat(4u) == doctest::Approx(0.0f));

    ModifierEvalContext active = MakeBaseContext();
    active.active_statuses[0] = {3001u, 1};
    active.active_status_count = 1;
    StatAccumBuffer activeOut;
    NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
        registry, recordIds, active, NoMoreDay::ModifierOpCategory::Stats,
        activeOut);
    CHECK(activeOut.GetFlat(4u) == doctest::Approx(12.0f));
  }

  // condition_flags: LowHealth + threshold
  {
    ModifierRuntimeFilter filter;
    filter.profession_mask = 1ull;
    filter.condition_flags =
        static_cast<uint32_t>(NoMoreDay::ModifierConditionFlags::LowHealth);
    filter.condition_threshold = 0.35f;
    const uint32_t recordId = 900007u;
    const std::vector<uint8_t> blob = BuildSingleRecordBlob(
        recordId, filter,
        {MakeOp(ModifierOpCode::ADD_STAT_FLAT, 4u, 0u, 7.0f)});
    ModifierRuntimeRegistry registry;
    REQUIRE(registry.LoadFromBytes(blob));
    const std::span<const uint32_t> recordIds(&recordId, 1);

    ModifierEvalContext low = MakeBaseContext();
    low.current_hp_pct = 30.0f;
    StatAccumBuffer lowOut;
    NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
        registry, recordIds, low, NoMoreDay::ModifierOpCategory::Stats,
        lowOut);
    CHECK(lowOut.GetFlat(4u) == doctest::Approx(7.0f));

    ModifierEvalContext healthy = MakeBaseContext();
    healthy.current_hp_pct = 80.0f;
    StatAccumBuffer healthyOut;
    NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
        registry, recordIds, healthy, NoMoreDay::ModifierOpCategory::Stats,
        healthyOut);
    CHECK(healthyOut.GetFlat(4u) == doctest::Approx(0.0f));
  }

  // HasBarrier 可按 current_barrier > 0 通过。
  {
    ModifierRuntimeFilter filter;
    filter.profession_mask = 1ull;
    filter.condition_flags = static_cast<uint32_t>(
        NoMoreDay::ModifierConditionFlags::HasBarrier);
    const uint32_t recordId = 900008u;
    const std::vector<uint8_t> blob = BuildSingleRecordBlob(
        recordId, filter,
        {MakeOp(ModifierOpCode::ADD_STAT_FLAT, 4u, 0u, 3.0f)});
    ModifierRuntimeRegistry registry;
    REQUIRE(registry.LoadFromBytes(blob));
    const std::span<const uint32_t> recordIds(&recordId, 1);

    ModifierEvalContext withBarrier = MakeBaseContext();
    withBarrier.current_barrier = 10.0f;
    StatAccumBuffer withBarrierOut;
    NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
        registry, recordIds, withBarrier,
        NoMoreDay::ModifierOpCategory::Stats, withBarrierOut);
    CHECK(withBarrierOut.GetFlat(4u) == doctest::Approx(3.0f));

    ModifierEvalContext noBarrier = MakeBaseContext();
    StatAccumBuffer noBarrierOut;
    NoMoreDay::ModifierEvaluator::EvaluateStatsInto(
        registry, recordIds, noBarrier, NoMoreDay::ModifierOpCategory::Stats,
        noBarrierOut);
    CHECK(noBarrierOut.GetFlat(4u) == doctest::Approx(0.0f));
  }
}
