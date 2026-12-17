#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace NoMoreDay {

struct ModifierRuntimeHeader {
  static constexpr uint32_t kMagic = 0x4D444D4Eu;
  static constexpr uint16_t kFormatVersion = 3;

  uint32_t magic = kMagic;
  uint16_t format_version = kFormatVersion;
  uint16_t endian = 1;
  uint32_t record_count = 0;
  uint32_t filter_count = 0;
  uint32_t op_count = 0;
  uint32_t index_count = 0;
  uint32_t records_offset = 0;
  uint32_t filters_offset = 0;
  uint32_t ops_offset = 0;
  uint32_t index_offset = 0;
  uint32_t crc32 = 0;
  uint8_t reserved[20] = {};
};

static_assert(sizeof(ModifierRuntimeHeader) == 64,
              "ModifierRuntimeHeader must remain 64 bytes");

struct ModifierRuntimeRecord {
  uint32_t id = 0;
  uint32_t priority = 0;
  uint32_t filter_index = 0;
  uint32_t op_offset = 0;
  uint32_t op_count = 0;
  uint32_t reserved = 0;
};

struct ModifierRuntimeFilter {
  // v2 原有 48B 字段保持偏移不变
  uint64_t profession_mask = 0;
  uint64_t required_skill_tags_all = 0;
  uint64_t forbidden_skill_tags_any = 0;
  uint32_t weapon_class_mask = 0xFFFFFFFFu;
  uint32_t equip_slot_mask = 0;
  uint32_t skill_whitelist_offset = 0;
  uint32_t skill_whitelist_count = 0;
  uint32_t node_whitelist_offset = 0;
  uint32_t node_whitelist_count = 0;
  // v3 新增 16B：追加在末尾，保证原字段偏移不变
  // 0 表示不限制；非 0 时要求实体激活对应 status_skill_id 的状态
  uint32_t required_status_skill_id = 0;
  // 条件位掩码，取值见 ModifierConditionFlags
  uint32_t condition_flags = 0;
  // 条件阈值，例如低血阈值 0.35f
  float condition_threshold = 0.0f;
  // 对齐填充到 64B，保留字段恒为 0
  uint32_t reserved_filter = 0;
};

struct ModifierRuntimeOp {
  uint16_t opcode = 0;
  // 幅度缩放来源标记，取值见 ModifierOpFlags
  uint16_t flags = 0;
  // 目标 StatType 或 skill_id，承接原 param_u32 语义
  uint32_t target_u32 = 0;
  // 源 StatType / 源 status_skill_id / DynamicSourceKind
  uint32_t source_u32 = 0;
  // 系数 / 阈值 / 每点幅度
  float param_f32 = 0.0f;
};

static_assert(sizeof(ModifierRuntimeRecord) == 24,
              "ModifierRuntimeRecord layout must remain 24 bytes");
static_assert(sizeof(ModifierRuntimeFilter) == 64,
              "ModifierRuntimeFilter layout must remain 64 bytes");
static_assert(sizeof(ModifierRuntimeOp) == 16,
              "ModifierRuntimeOp layout must remain 16 bytes");

static_assert(sizeof(ModifierRuntimeFilter) == 4 * sizeof(ModifierRuntimeOp),
              "ModifierRuntimeFilter must align with 4 ops of 16 bytes");
static_assert(offsetof(ModifierRuntimeFilter, required_status_skill_id) == 48,
              "required_status_skill_id must follow original filter fields");
static_assert(offsetof(ModifierRuntimeFilter, condition_flags) == 52,
              "condition_flags offset must be stable");
static_assert(offsetof(ModifierRuntimeFilter, condition_threshold) == 56,
              "condition_threshold offset must be stable");
static_assert(offsetof(ModifierRuntimeFilter, reserved_filter) == 60,
              "reserved_filter offset must be stable");

static_assert(offsetof(ModifierRuntimeOp, opcode) == 0,
              "opcode offset must be stable");
static_assert(offsetof(ModifierRuntimeOp, flags) == 2,
              "flags offset must be stable");
static_assert(offsetof(ModifierRuntimeOp, target_u32) == 4,
              "target_u32 offset must be stable");
static_assert(offsetof(ModifierRuntimeOp, source_u32) == 8,
              "source_u32 offset must be stable");
static_assert(offsetof(ModifierRuntimeOp, param_f32) == 12,
              "param_f32 offset must be stable");

static_assert(std::is_trivially_copyable_v<ModifierRuntimeHeader>,
              "ModifierRuntimeHeader must be trivially copyable");
static_assert(std::is_trivially_copyable_v<ModifierRuntimeRecord>,
              "ModifierRuntimeRecord must be trivially copyable");
static_assert(std::is_trivially_copyable_v<ModifierRuntimeFilter>,
              "ModifierRuntimeFilter must be trivially copyable");
static_assert(std::is_trivially_copyable_v<ModifierRuntimeOp>,
              "ModifierRuntimeOp must be trivially copyable");
static_assert(std::is_standard_layout_v<ModifierRuntimeHeader>,
              "ModifierRuntimeHeader must be standard layout");
static_assert(std::is_standard_layout_v<ModifierRuntimeRecord>,
              "ModifierRuntimeRecord must be standard layout");
static_assert(std::is_standard_layout_v<ModifierRuntimeFilter>,
              "ModifierRuntimeFilter must be standard layout");
static_assert(std::is_standard_layout_v<ModifierRuntimeOp>,
              "ModifierRuntimeOp must be standard layout");

} // namespace NoMoreDay
