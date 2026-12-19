#include "doctest.h"

#include "game/foundation/components/ModifierContext.hpp"
#include "game/systems/modifier/ModifierRuntimeTypes.hpp"

#include <cstddef>
#include <span>
#include <type_traits>

TEST_CASE("[Unit] ModifierRuntimeTypes - Header layout is stable") {
  CHECK(sizeof(NoMoreDay::ModifierRuntimeHeader) == 64);
  CHECK(NoMoreDay::ModifierRuntimeHeader::kMagic == 0x4D444D4Eu);
  CHECK(NoMoreDay::ModifierRuntimeHeader::kFormatVersion == 3);
  CHECK(NoMoreDay::ModifierRuntimeHeader{}.format_version == 3);
  CHECK(sizeof(NoMoreDay::ModifierRuntimeRecord) == 24);
  CHECK(sizeof(NoMoreDay::ModifierRuntimeFilter) == 64);
  CHECK(sizeof(NoMoreDay::ModifierRuntimeOp) == 16);
  CHECK(std::is_trivially_copyable_v<NoMoreDay::ModifierRuntimeHeader>);
  CHECK(std::is_trivially_copyable_v<NoMoreDay::ModifierRuntimeRecord>);
  CHECK(std::is_trivially_copyable_v<NoMoreDay::ModifierRuntimeFilter>);
  CHECK(std::is_trivially_copyable_v<NoMoreDay::ModifierRuntimeOp>);
}

TEST_CASE("[Unit] ModifierRuntimeTypes - Filter v3 fields are appended") {
  const NoMoreDay::ModifierRuntimeFilter filter;
  CHECK(offsetof(NoMoreDay::ModifierRuntimeFilter, required_status_skill_id) == 48);
  CHECK(offsetof(NoMoreDay::ModifierRuntimeFilter, condition_flags) == 52);
  CHECK(offsetof(NoMoreDay::ModifierRuntimeFilter, condition_threshold) == 56);
  CHECK(offsetof(NoMoreDay::ModifierRuntimeFilter, reserved_filter) == 60);
  CHECK(filter.required_status_skill_id == 0u);
  CHECK(filter.condition_flags == 0u);
  CHECK(filter.condition_threshold == 0.0f);
  CHECK(filter.reserved_filter == 0u);

  NoMoreDay::ModifierRuntimeFilter configured;
  configured.required_status_skill_id = 3003u;
  configured.condition_flags = static_cast<uint32_t>(
      NoMoreDay::ModifierConditionFlags::LowHealth);
  configured.condition_threshold = 0.35f;
  CHECK(configured.required_status_skill_id == 3003u);
  CHECK(configured.condition_flags == 1u);
  CHECK(configured.condition_threshold == 0.35f);
}

TEST_CASE("[Unit] ModifierRuntimeTypes - Op v3 target and source fields") {
  CHECK(offsetof(NoMoreDay::ModifierRuntimeOp, opcode) == 0);
  CHECK(offsetof(NoMoreDay::ModifierRuntimeOp, flags) == 2);
  CHECK(offsetof(NoMoreDay::ModifierRuntimeOp, target_u32) == 4);
  CHECK(offsetof(NoMoreDay::ModifierRuntimeOp, source_u32) == 8);
  CHECK(offsetof(NoMoreDay::ModifierRuntimeOp, param_f32) == 12);

  NoMoreDay::ModifierRuntimeOp op;
  op.opcode = static_cast<uint16_t>(NoMoreDay::ModifierOpCode::STAT_CONVERT_TO_FLAT);
  op.flags = static_cast<uint16_t>(NoMoreDay::ModifierOpFlags::ScaleByNodePoints);
  op.target_u32 = 11u;
  op.source_u32 = 7u;
  op.param_f32 = 0.5f;
  CHECK(op.opcode == 50u);
  CHECK(op.flags == 1u);
  CHECK(op.target_u32 == 11u);
  CHECK(op.source_u32 == 7u);
  CHECK(op.param_f32 == 0.5f);
}

TEST_CASE("[Unit] ModifierContext - v3 opcodes, flags, and categories") {
  using NoMoreDay::ModifierConditionFlags;
  using NoMoreDay::ModifierOpCategory;
  using NoMoreDay::ModifierOpCode;
  using NoMoreDay::ModifierOpFlags;
  using NoMoreDay::DynamicSourceKind;

  CHECK(static_cast<uint16_t>(ModifierOpCode::STAT_CONVERT_TO_FLAT) == 50u);
  CHECK(static_cast<uint16_t>(ModifierOpCode::STAT_CONVERT_TO_PERCENT_ADD) == 51u);
  CHECK(static_cast<uint16_t>(ModifierOpCode::DYNAMIC_SCALE_STAT_FLAT) == 52u);
  CHECK(static_cast<uint16_t>(ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_ADD) == 53u);
  CHECK(static_cast<uint16_t>(ModifierOpCode::DYNAMIC_SCALE_STAT_PERCENT_MULT) == 54u);

  CHECK(static_cast<uint32_t>(ModifierOpCategory::DynamicStats) == (1u << 4));
  CHECK(NoMoreDay::HasOpCategory(ModifierOpCategory::All,
                                 ModifierOpCategory::DynamicStats));
  CHECK_FALSE(NoMoreDay::HasOpCategory(ModifierOpCategory::Stats,
                                       ModifierOpCategory::DynamicStats));

  CHECK(static_cast<uint16_t>(ModifierOpFlags::None) == 0u);
  CHECK(static_cast<uint16_t>(ModifierOpFlags::ScaleByNodePoints) == 1u);
  CHECK(static_cast<uint16_t>(ModifierOpFlags::ScaleByStatusStacks) == 2u);
  CHECK(static_cast<uint16_t>(ModifierOpFlags::ScaleByDynamicSource) == 4u);
  const uint16_t combinedFlags = static_cast<uint16_t>(
      ModifierOpFlags::ScaleByNodePoints | ModifierOpFlags::ScaleByDynamicSource);
  CHECK(combinedFlags == 5u);
  CHECK(NoMoreDay::HasOpFlag(combinedFlags, ModifierOpFlags::ScaleByNodePoints));
  CHECK_FALSE(NoMoreDay::HasOpFlag(combinedFlags, ModifierOpFlags::ScaleByStatusStacks));

  CHECK(static_cast<uint32_t>(DynamicSourceKind::MissingHpPercent) == 1u);
  CHECK(static_cast<uint32_t>(DynamicSourceKind::CurrentHpPercent) == 2u);
  CHECK(static_cast<uint32_t>(DynamicSourceKind::CurrentMana) == 3u);
  CHECK(static_cast<uint32_t>(DynamicSourceKind::CurrentBarrier) == 4u);
  CHECK(static_cast<uint32_t>(DynamicSourceKind::ActiveStatusStacks) == 5u);
  CHECK(static_cast<uint32_t>(DynamicSourceKind::ActiveAuraCount) == 6u);

  CHECK(static_cast<uint32_t>(ModifierConditionFlags::LowHealth) == (1u << 0));
  CHECK(static_cast<uint32_t>(ModifierConditionFlags::FullHealth) == (1u << 1));
  CHECK(static_cast<uint32_t>(ModifierConditionFlags::Stationary) == (1u << 2));
  CHECK(static_cast<uint32_t>(ModifierConditionFlags::Moving) == (1u << 3));
  CHECK(static_cast<uint32_t>(ModifierConditionFlags::SwordRiding) == (1u << 4));
  CHECK(static_cast<uint32_t>(ModifierConditionFlags::HasBarrier) == (1u << 5));
  CHECK(NoMoreDay::HasConditionFlag(3u, ModifierConditionFlags::LowHealth));
  CHECK(NoMoreDay::HasConditionFlag(3u, ModifierConditionFlags::FullHealth));
  CHECK_FALSE(NoMoreDay::HasConditionFlag(3u, ModifierConditionFlags::Moving));
}

TEST_CASE("[Unit] ModifierContext - EvalContext v3 dynamic fields and helpers") {
  NoMoreDay::ModifierEvalContext ctx;
  CHECK(ctx.active_status_count == 0u);
  CHECK(ctx.condition_flags == 0u);
  CHECK(ctx.current_hp_pct == 100.0f);
  CHECK(ctx.missing_hp_pct == 0.0f);
  CHECK(ctx.current_mana == 0.0f);
  CHECK(ctx.current_barrier == 0.0f);
  CHECK(ctx.active_aura_count == 0u);
  CHECK(ctx.pass1_stats == nullptr);
  for (const auto &status : ctx.active_statuses) {
    CHECK(status.status_skill_id == 0u);
    CHECK(status.stacks == 0);
  }

  ctx.active_statuses[0] = NoMoreDay::StatusStackView{3003u, 5};
  ctx.active_statuses[1] = NoMoreDay::StatusStackView{3005u, -2};
  ctx.active_status_count = 2u;
  CHECK(ctx.GetStatusStacks(3003u) == 5);
  CHECK(ctx.GetStatusStacks(3005u) == -2);
  CHECK(ctx.GetStatusStacks(9999u) == 0);
  CHECK(ctx.GetStatusStacks(0u) == 0);
  ctx.active_status_count = 1u;
  CHECK(ctx.GetStatusStacks(3005u) == 0);

  ctx.current_hp_pct = 65.0f;
  ctx.missing_hp_pct = 35.0f;
  ctx.current_mana = 120.0f;
  ctx.current_barrier = 40.0f;
  ctx.active_aura_count = 3u;
  CHECK(ctx.GetDynamicSourceValue(static_cast<uint32_t>(
            NoMoreDay::DynamicSourceKind::MissingHpPercent)) == 35.0f);
  CHECK(ctx.GetDynamicSourceValue(static_cast<uint32_t>(
            NoMoreDay::DynamicSourceKind::CurrentHpPercent)) == 65.0f);
  CHECK(ctx.GetDynamicSourceValue(static_cast<uint32_t>(
            NoMoreDay::DynamicSourceKind::CurrentMana)) == 120.0f);
  CHECK(ctx.GetDynamicSourceValue(static_cast<uint32_t>(
            NoMoreDay::DynamicSourceKind::CurrentBarrier)) == 40.0f);
  CHECK(ctx.GetDynamicSourceValue(
            static_cast<uint32_t>(NoMoreDay::DynamicSourceKind::ActiveStatusStacks),
            3003u) == 5.0f);
  CHECK(ctx.GetDynamicSourceValue(static_cast<uint32_t>(
            NoMoreDay::DynamicSourceKind::ActiveAuraCount)) == 3.0f);
  CHECK(ctx.GetDynamicSourceValue(999u) == 0.0f);

  CHECK(ctx.ResolveEffectivePoints(std::span<const uint32_t>{}) == 1u);
  const uint32_t whitelist[] = {100u, 300u};
  CHECK(ctx.ResolveEffectivePoints(std::span<const uint32_t>(whitelist)) == 1u);
  ctx.node_points = {{100u, 0u}, {300u, 4u}};
  CHECK(ctx.ResolveEffectivePoints(std::span<const uint32_t>(whitelist)) == 4u);
  const uint32_t onlyZeroWhitelist[] = {100u};
  CHECK(ctx.ResolveEffectivePoints(
            std::span<const uint32_t>(onlyZeroWhitelist)) == 0u);
}
