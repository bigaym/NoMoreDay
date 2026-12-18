"""UMR v3 修饰器运行时二进制主编译器。

读取 modifier_v2 目录下的 schema_version 2/3 JSON，输出 v3 ABI 二进制，
并校验 STAT_CONVERT_* 有向依赖图无环。
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import sys
import zlib
from collections import Counter
from pathlib import Path
from typing import Any


HEADER_STRUCT = struct.Struct("<IHHIIIIIIIII20s")
RECORD_STRUCT = struct.Struct("<IIIIII")
FILTER_STRUCT = struct.Struct("<QQQIIIIIIIIfI")
OP_STRUCT = struct.Struct("<HHIIf")
RUNTIME_MAGIC = 0x4D444D4E
FORMAT_VERSION = 3
SUPPORTED_SCHEMA_VERSIONS = (2, 3)
_SCHEMA_KEY = "_schema_version"

OPCODE_VALUES: dict[str, int] = {
    "ADD_STAT_FLAT": 0,
    "ADD_STAT_PERCENT_ADD": 1,
    "ADD_STAT_PERCENT_MULT": 2,
    "ADD_SKILL_LEVEL": 3,
    "MANA_COST_MULT": 4,
    "MONSTER_EVENT_ON_UPDATE": 5,
    "MONSTER_EVENT_ON_HIT": 6,
    "MONSTER_EVENT_ON_DEATH": 7,
    "MONSTER_BEHAVIOR_MOLTEN_UPDATE": 8,
    "MONSTER_BEHAVIOR_VAMPIRIC_ON_HIT": 9,
    "MONSTER_BEHAVIOR_TELEPORTER_UPDATE": 10,
    "MONSTER_BEHAVIOR_FROZEN_UPDATE": 11,
    "MONSTER_BEHAVIOR_MANA_SIPHON_UPDATE": 12,
    "MONSTER_BEHAVIOR_SHIELDING_UPDATE": 13,
    "MONSTER_BEHAVIOR_VORTEX_UPDATE": 14,
    "MONSTER_BEHAVIOR_WALLER_UPDATE": 15,
    "MONSTER_BEHAVIOR_NULLIFIER_ON_HIT": 16,
    "MONSTER_BEHAVIOR_ENTANGLER_ON_HIT": 17,
    "MONSTER_BEHAVIOR_TOXIC_ON_DEATH": 18,
    "MONSTER_BEHAVIOR_MIRROR_IMAGE_ON_TAKE_DAMAGE": 19,
    "MONSTER_BEHAVIOR_STORM_STRIDER_ON_TAKE_DAMAGE": 20,
    "MONSTER_BEHAVIOR_SOUL_EATER_ON_ENEMY_DEATH": 21,
    "MONSTER_BEHAVIOR_BERSERKER_UPDATE": 22,
    "MONSTER_BEHAVIOR_VOIDZONE_UPDATE": 23,
    "MONSTER_BEHAVIOR_SUPPRESSOR_UPDATE": 24,
    "MONSTER_BEHAVIOR_AVENGER_ON_NEARBY_DEATH": 25,
    "MONSTER_BEHAVIOR_SOUL_LINK_UPDATE": 26,
    "MONSTER_BEHAVIOR_STORM_UPDATE": 27,
    "MONSTER_BEHAVIOR_VOID_ON_HIT": 28,
    "SKILL_MORE_DAMAGE_MULT": 30,
    "SKILL_COOLDOWN_FLAT": 31,
    "SKILL_COOLDOWN_MULT": 32,
    "SKILL_CHARGES_ADD": 33,
    "SKILL_BONUS_CRIT": 34,
    "SKILL_AREA_MULT": 35,
    "SKILL_MANA_COST_MULT": 36,
    "SKILL_PROJECTILES_ADD": 37,
    "SKILL_MANA_COST_FLAT": 38,
    "SKILL_BONUS_CRIT_DAMAGE": 39,
    "SKILL_RANGE_MULT": 40,
    "SKILL_DURATION_FLAT": 41,
    "SKILL_SPEED_MULT": 42,
    "STAT_CONVERT_TO_FLAT": 50,
    "STAT_CONVERT_TO_PERCENT_ADD": 51,
    "DYNAMIC_SCALE_STAT_FLAT": 52,
    "DYNAMIC_SCALE_STAT_PERCENT_ADD": 53,
    "DYNAMIC_SCALE_STAT_PERCENT_MULT": 54,
}

STAT_CONVERT_OPCODE_NAMES = frozenset(
    {"STAT_CONVERT_TO_FLAT", "STAT_CONVERT_TO_PERCENT_ADD"}
)
STAT_CONVERT_OPCODE_VALUES = frozenset(
    OPCODE_VALUES[name] for name in STAT_CONVERT_OPCODE_NAMES
)
DYNAMIC_SCALE_OPCODE_NAMES = frozenset(
    {
        "DYNAMIC_SCALE_STAT_FLAT",
        "DYNAMIC_SCALE_STAT_PERCENT_ADD",
        "DYNAMIC_SCALE_STAT_PERCENT_MULT",
    }
)
DYNAMIC_SCALE_OPCODE_VALUES = frozenset(
    OPCODE_VALUES[name] for name in DYNAMIC_SCALE_OPCODE_NAMES
)
UINT32_MAX = 0xFFFFFFFF
UINT64_MAX = 0xFFFFFFFFFFFFFFFF

STAT_TYPE_NAMES = (
    "Strength",
    "Dexterity",
    "Intelligence",
    "Vitality",
    "MaxHealth",
    "MaxMana",
    "MaxBarrier",
    "MoveSpeed",
    "Armor",
    "PhysicalDamage",
    "FireDamage",
    "ColdDamage",
    "LightningDamage",
    "PoisonDamage",
    "ShadowDamage",
    "CritChance",
    "CritDamage",
    "AttackSpeed",
    "CastSpeed",
    "Accuracy",
    "ManaOnHit",
    "ArmorPenetration",
    "ResistPhysical",
    "ResistFire",
    "ResistCold",
    "ResistLightning",
    "ResistPoison",
    "ResistShadow",
    "ResistAll",
    "CooldownReduction",
    "ResourceCostReduction",
    "ProjectileCount",
    "AreaScale",
    "ProjectileSpeed",
    "DurationScale",
    "DodgeChance",
    "BlockChance",
    "LifeSteal",
    "LifeOnHit",
    "HealthRegen",
    "ManaRegen",
    "BarrierRegen",
    "BarrierDecay",
    "BarrierDelay",
    "BarrierRetention",
    "Thorns",
    "MagicFind",
    "DodgeRating",
    "BlockRating",
    "GlobalDamageReduction",
    "MaxBladeIntent",
    "GoldBonus",
    "DamageVsElite",
    "DamageReductionVsElite",
)
STAT_TYPE_VALUES: dict[str, int] = {
    name: index for index, name in enumerate(STAT_TYPE_NAMES)
}
STAT_TYPE_NAMES_BY_VALUE: dict[int, str] = {
    value: name for name, value in STAT_TYPE_VALUES.items()
}
STAT_TYPE_COUNT = len(STAT_TYPE_NAMES)

OP_FLAG_VALUES: dict[str, int] = {
    "None": 0,
    "ScaleByNodePoints": 1 << 0,
    "ScaleByStatusStacks": 1 << 1,
    "ScaleByDynamicSource": 1 << 2,
    "ScaleByBladeStacks": 1 << 3,
}

DYNAMIC_SOURCE_VALUES: dict[str, int] = {
    "MissingHpPercent": 1,
    "CurrentHpPercent": 2,
    "CurrentMana": 3,
    "CurrentBarrier": 4,
    "ActiveStatusStacks": 5,
    "ActiveAuraCount": 6,
    "Intelligence": 7,
}

CONDITION_FLAG_VALUES: dict[str, int] = {
    "None": 0,
    "LowHealth": 1 << 0,
    "FullHealth": 1 << 1,
    "Stationary": 1 << 2,
    "Moving": 1 << 3,
    "SwordRiding": 1 << 4,
    "HasBarrier": 1 << 5,
}


def _is_int_value(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def read_json(path: Path) -> Any:
    # 与 validate_json.py 统一使用 utf-8-sig，兼容仓库中合法的 UTF-8 BOM JSON。
    with path.open("r", encoding="utf-8-sig") as file_stream:
        return json.load(file_stream)


def load_records(input_dir: Path) -> list[dict[str, Any]]:
    """读取 catalog 指向的所有 modifier JSON，并记录各自 schema_version。"""
    catalog_path = input_dir / "modifier_catalog.json"
    catalog = read_json(catalog_path)
    entries = catalog.get("entries", [])
    if not isinstance(entries, list):
        raise ValueError("modifier catalog entries must be an array")

    records: list[dict[str, Any]] = []
    seen_ids: dict[int, str] = {}
    for entry in entries:
        if not isinstance(entry, dict):
            raise ValueError("modifier catalog entry must be an object")
        relative_path = entry.get("path")
        if not isinstance(relative_path, str):
            raise ValueError("modifier catalog entry missing string path")

        payload = read_json(input_dir / relative_path)
        schema_version = payload.get("schema_version", 2)
        if not _is_int_value(schema_version):
            raise ValueError(
                f"schema_version must be an integer: {relative_path}"
            )
        if schema_version not in SUPPORTED_SCHEMA_VERSIONS:
            raise ValueError(
                f"unsupported schema_version {schema_version}: "
                f"{relative_path}"
            )
        payload_records = payload.get("records", [])
        if not isinstance(payload_records, list):
            raise ValueError(f"records must be an array: {relative_path}")

        for record in payload_records:
            if not isinstance(record, dict):
                raise ValueError(
                    f"record must be an object: {relative_path}"
                )
            record_id = record.get("id")
            if not _is_int_value(record_id):
                raise ValueError(
                    f"record id must be an integer: {relative_path}"
                )
            if record_id < 0 or record_id > UINT32_MAX:
                raise ValueError(
                    f"record id out of uint32 range: {record_id} "
                    f"({relative_path})"
                )
            if record_id in seen_ids:
                raise ValueError(
                    f"duplicate modifier record id {record_id}: "
                    f"{seen_ids[record_id]} and {relative_path}"
                )
            seen_ids[record_id] = relative_path
            internal = dict(record)
            internal[_SCHEMA_KEY] = schema_version
            records.append(internal)

    return records


def _record_schema_version(record: dict[str, Any]) -> int:
    schema_version = record.get(_SCHEMA_KEY, 3)
    if not _is_int_value(schema_version):
        raise ValueError("record schema_version must be an integer")
    if schema_version not in SUPPORTED_SCHEMA_VERSIONS:
        raise ValueError(
            f"unsupported record schema_version {schema_version}"
        )
    return schema_version


def _parse_opcode(opcode_name: Any) -> int:
    if _is_int_value(opcode_name):
        if opcode_name in OPCODE_VALUES.values():
            return opcode_name
        raise ValueError(f"unsupported opcode '{opcode_name}'")
    if not isinstance(opcode_name, str):
        raise ValueError("op 'opcode' must be a string")
    if opcode_name not in OPCODE_VALUES:
        raise ValueError(f"unsupported opcode '{opcode_name}'")
    return OPCODE_VALUES[opcode_name]


def validate_single_stat_percent_mult(
    records: list[dict[str, Any]],
) -> None:
    """校验同一 record 同一 target_stat 只能有 1 条 ADD_STAT_PERCENT_MULT。"""
    failures: list[str] = []
    for record in records:
        schema_version = _record_schema_version(record)
        ops = record.get("ops", [])
        if not isinstance(ops, list):
            raise ValueError("record ops must be a list")
        targets: list[int] = []
        for op in ops:
            if not isinstance(op, dict):
                continue
            if _parse_opcode(op.get("opcode")) == OPCODE_VALUES[
                "ADD_STAT_PERCENT_MULT"
            ]:
                targets.append(_parse_target(op, schema_version))
        counts = Counter(targets)
        duplicated = sorted(
            target for target, count in counts.items() if count > 1
        )
        if duplicated:
            failures.append(
                f"record {record.get('id')}: duplicate "
                f"ADD_STAT_PERCENT_MULT for target_stat(s) {duplicated}"
            )

    if failures:
        raise RuntimeError(
            "single-record ADD_STAT_PERCENT_MULT invariant violated:\n  - "
            + "\n  - ".join(failures)
        )


def _int_field(record: dict[str, Any], key: str, default: int = 0) -> int:
    value = record.get(key, default)
    if not _is_int_value(value):
        raise ValueError(f"record field '{key}' must be an int")
    return value


def _uint_field(
    mapping: dict[str, Any],
    key: str,
    default: int = 0,
    label: str = "record",
) -> int:
    value = mapping.get(key, default)
    if not _is_int_value(value):
        raise ValueError(f"{label} field '{key}' must be an int")
    if value < 0 or value > UINT32_MAX:
        raise ValueError(f"{label} field '{key}' must fit in uint32")
    return value


def _uint64_field(
    mapping: dict[str, Any],
    key: str,
    default: int = 0,
    label: str = "record",
) -> int:
    value = mapping.get(key, default)
    if not _is_int_value(value):
        raise ValueError(f"{label} field '{key}' must be an int")
    if value < 0 or value > UINT64_MAX:
        raise ValueError(f"{label} field '{key}' must fit in uint64")
    return value


def _list_int(values: Any, key: str) -> list[int]:
    if values is None:
        return []
    if not isinstance(values, list):
        raise ValueError(f"field '{key}' must be a list")
    parsed: list[int] = []
    for value in values:
        if not _is_int_value(value):
            raise ValueError(f"field '{key}' must contain ints")
        if value < 0 or value > UINT32_MAX:
            raise ValueError(f"field '{key}' entries must fit in uint32")
        parsed.append(value)
    return parsed


def _float_field(
    mapping: dict[str, Any],
    key: str,
    default: float = 0.0,
    label: str = "op",
) -> float:
    value = mapping.get(key, default)
    if not isinstance(value, (int, float)) or isinstance(value, bool):
        raise ValueError(f"{label} field '{key}' must be numeric")
    result = float(value)
    if not math.isfinite(result):
        raise ValueError(f"{label} field '{key}' must be finite")
    return result


def _parse_named_flags(
    value: Any, table: dict[str, int], field: str
) -> int:
    if value is None:
        return 0
    allowed_mask = 0
    for flag_value in table.values():
        allowed_mask |= flag_value
    if _is_int_value(value):
        if value < 0 or value > UINT32_MAX:
            raise ValueError(f"'{field}' must fit in uint32")
        if value & ~allowed_mask:
            raise ValueError(f"unsupported {field} bits: {value}")
        return value
    if isinstance(value, str):
        if value not in table:
            raise ValueError(f"unsupported {field} '{value}'")
        return table[value]
    if isinstance(value, list):
        result = 0
        for entry in value:
            if not isinstance(entry, str):
                raise ValueError(f"{field} entries must be strings")
            if entry not in table:
                raise ValueError(f"unsupported {field} '{entry}'")
            result |= table[entry]
        return result
    raise ValueError(f"op '{field}' must be an int or string array")


def _opcode_name(opcode_value: int) -> str:
    for name, value in OPCODE_VALUES.items():
        if value == opcode_value:
            return name
    return str(opcode_value)


def _parse_stat_type_operand(
    value: Any, field: str, opcode_name: str
) -> int:
    if _is_int_value(value):
        if 0 <= value < STAT_TYPE_COUNT:
            return value
        raise ValueError(
            f"op '{field}' StatType out of range for {opcode_name}: {value}"
        )
    if isinstance(value, str):
        if value in STAT_TYPE_VALUES:
            return STAT_TYPE_VALUES[value]
        raise ValueError(
            f"unsupported {field} StatType '{value}' for {opcode_name}"
        )
    raise ValueError(
        f"op '{field}' must be a StatType name or int for {opcode_name}"
    )


def _parse_dynamic_source_operand(
    value: Any, field: str, opcode_name: str
) -> int:
    valid_sources = frozenset(DYNAMIC_SOURCE_VALUES.values())
    if _is_int_value(value):
        if value in valid_sources:
            return value
        raise ValueError(
            f"op '{field}' DynamicSourceKind out of range for "
            f"{opcode_name}: {value}"
        )
    if isinstance(value, str):
        if value in DYNAMIC_SOURCE_VALUES:
            return DYNAMIC_SOURCE_VALUES[value]
        raise ValueError(
            f"unsupported {field} DynamicSourceKind '{value}' for "
            f"{opcode_name}"
        )
    raise ValueError(
        f"op '{field}' must be a DynamicSourceKind name or int for "
        f"{opcode_name}"
    )


def _parse_target(
    op: dict[str, Any],
    schema_version: int,
    opcode_value: int | None = None,
) -> int:
    if opcode_value is None:
        opcode_value = _parse_opcode(op.get("opcode"))
    opcode_name = _opcode_name(opcode_value)
    if (
        opcode_value in STAT_CONVERT_OPCODE_VALUES
        or opcode_value in DYNAMIC_SCALE_OPCODE_VALUES
    ):
        if "target" in op:
            return _parse_stat_type_operand(
                op["target"], "target", opcode_name
            )
        if "param_u32" in op:
            value = _uint_field(
                op, "param_u32", label=f"op '{opcode_name}'"
            )
            if value < STAT_TYPE_COUNT:
                return value
            raise ValueError(
                f"op 'param_u32' StatType out of range for "
                f"{opcode_name}: {value}"
            )
        raise ValueError(
            f"op '{opcode_name}' requires 'target' or 'param_u32'"
        )

    if "target" in op:
        target = op["target"]
        if _is_int_value(target):
            if 0 <= target <= UINT32_MAX:
                return target
            raise ValueError("op 'target' must fit in uint32")
        if isinstance(target, str):
            if target in STAT_TYPE_VALUES:
                return STAT_TYPE_VALUES[target]
            if "param_u32" in op:
                return _uint_field(op, "param_u32", label="op")
            raise ValueError(
                f"unsupported target '{target}' for opcode {opcode_name}"
            )
        raise ValueError("op 'target' must be a string or int")
    return _uint_field(op, "param_u32", 0, label="op")


def _parse_source(
    op: dict[str, Any], opcode_value: int | None = None
) -> int:
    if opcode_value is None:
        opcode_value = _parse_opcode(op.get("opcode"))
    opcode_name = _opcode_name(opcode_value)
    if opcode_value in STAT_CONVERT_OPCODE_VALUES:
        if "source" in op:
            return _parse_stat_type_operand(
                op["source"], "source", opcode_name
            )
        if "source_u32" in op:
            value = _uint_field(
                op, "source_u32", label=f"op '{opcode_name}'"
            )
            if value < STAT_TYPE_COUNT:
                return value
            raise ValueError(
                f"op 'source_u32' StatType out of range for "
                f"{opcode_name}: {value}"
            )
        raise ValueError(
            f"op '{opcode_name}' requires 'source' or 'source_u32'"
        )
    if opcode_value in DYNAMIC_SCALE_OPCODE_VALUES:
        if "source" in op:
            return _parse_dynamic_source_operand(
                op["source"], "source", opcode_name
            )
        if "source_u32" in op:
            value = _uint_field(
                op, "source_u32", label=f"op '{opcode_name}'"
            )
            if value in DYNAMIC_SOURCE_VALUES.values():
                return value
            raise ValueError(
                f"op 'source_u32' DynamicSourceKind out of range for "
                f"{opcode_name}: {value}"
            )
        raise ValueError(
            f"op '{opcode_name}' requires 'source' or 'source_u32'"
        )

    if "source" in op:
        source = op["source"]
        if _is_int_value(source):
            if 0 <= source <= UINT32_MAX:
                return source
            raise ValueError("op 'source' must fit in uint32")
        if isinstance(source, str):
            if source in DYNAMIC_SOURCE_VALUES:
                return DYNAMIC_SOURCE_VALUES[source]
            if source in STAT_TYPE_VALUES:
                return STAT_TYPE_VALUES[source]
            raise ValueError(f"unsupported op source '{source}'")
        raise ValueError("op 'source' must be a string or int")
    if "source_u32" in op:
        return _uint_field(op, "source_u32", label="op")
    return 0


def validate_filters_for_runtime(filters: dict[str, Any]) -> None:
    """校验 v3 过滤器字段类型、位掩码与保留字段约束。"""
    if not isinstance(filters, dict):
        raise ValueError("record filters must be an object")
    _list_int(filters.get("skill_id_whitelist", []), "skill_id_whitelist")
    _list_int(filters.get("node_id_whitelist", []), "node_id_whitelist")
    for key in (
        "profession_mask",
        "required_skill_tags_all",
        "forbidden_skill_tags_any",
    ):
        _uint64_field(filters, key, 0, label="filters")
    for key in ("equip_slot_mask", "required_status_skill_id"):
        _uint_field(filters, key, 0, label="filters")
    _uint_field(
        filters, "weapon_class_mask", 0xFFFFFFFF, label="filters"
    )
    reservation = _uint_field(
        filters, "reserved_filter", 0, label="filters"
    )
    if reservation != 0:
        raise ValueError("filters.reserved_filter must be 0")
    _parse_named_flags(
        filters.get("condition_flags", 0),
        CONDITION_FLAG_VALUES,
        "condition_flags",
    )
    _float_field(
        filters,
        "condition_threshold",
        0.0,
        label="filters",
    )


def parse_op_for_runtime(
    op: Any, schema_version: int
) -> tuple[int, int, int, int, float]:
    """统一解析并校验单个 op；生成器与 validate_json 共用此契约。"""
    if not isinstance(op, dict):
        raise ValueError("op must be an object")
    opcode_value = _parse_opcode(op.get("opcode"))
    flags_value = _parse_named_flags(
        op.get("flags", 0), OP_FLAG_VALUES, "flags"
    )
    if flags_value > 0xFFFF:
        raise ValueError("op 'flags' must fit in uint16")
    target_value = _parse_target(op, schema_version, opcode_value)
    source_value = _parse_source(op, opcode_value)
    param_f32 = _float_field(op, "param_f32", 0.0, label="op")
    return opcode_value, flags_value, target_value, source_value, param_f32


def _stat_name(value: int) -> str:
    return STAT_TYPE_NAMES_BY_VALUE.get(value, f"<invalid:{value}>")


def _longest_convert_chain(
    edges_by_source: dict[int, set[int]],
) -> list[int]:
    memo: dict[int, list[int]] = {}

    def longest_from(node: int) -> list[int]:
        if node in memo:
            return memo[node]
        best = [node]
        for neighbor in sorted(edges_by_source.get(node, ())):
            candidate = [node] + longest_from(neighbor)
            if len(candidate) > len(best):
                best = candidate
        memo[node] = best
        return best

    all_nodes = sorted(
        set(edges_by_source)
        | {
            target
            for targets in edges_by_source.values()
            for target in targets
        }
    )
    best_path: list[int] = []
    for node in all_nodes:
        candidate = longest_from(node)
        if len(candidate) > len(best_path):
            best_path = candidate
    return best_path


def _validate_stat_convert_graph(records: list[dict[str, Any]]) -> None:
    """校验 STAT_CONVERT_* 有向依赖图无环，并对 2+ 跳链告警。"""
    edges_by_source: dict[int, set[int]] = {}
    for record in records:
        schema_version = _record_schema_version(record)
        ops = record.get("ops", [])
        if not isinstance(ops, list):
            raise ValueError("record ops must be a list")
        for op in ops:
            if not isinstance(op, dict):
                raise ValueError("op must be an object")
            opcode_value = _parse_opcode(op.get("opcode"))
            if opcode_value not in STAT_CONVERT_OPCODE_VALUES:
                continue
            if "source" not in op and "source_u32" not in op:
                raise ValueError(
                    "STAT_CONVERT op requires 'source' or 'source_u32'"
                )
            if "target" not in op and "param_u32" not in op:
                raise ValueError(
                    "STAT_CONVERT op requires 'target' or 'param_u32'"
                )
            source = _parse_source(op, opcode_value)
            target = _parse_target(op, schema_version, opcode_value)
            if source >= STAT_TYPE_COUNT or target >= STAT_TYPE_COUNT:
                raise ValueError(
                    "STAT_CONVERT invalid StatType: "
                    f"{_stat_name(source)} -> {_stat_name(target)}"
                )
            edges_by_source.setdefault(source, set()).add(target)

    all_nodes = sorted(
        set(edges_by_source)
        | {
            target
            for targets in edges_by_source.values()
            for target in targets
        }
    )
    for node in sorted(edges_by_source):
        if node in edges_by_source[node]:
            path = f"{_stat_name(node)} -> {_stat_name(node)}"
            raise RuntimeError(
                f"STAT_CONVERT self-loop detected: {path}"
            )

    state: dict[int, int] = {}
    stack: list[int] = []

    def visit(node: int) -> None:
        state[node] = 1
        stack.append(node)
        for neighbor in sorted(edges_by_source.get(node, ())):
            neighbor_state = state.get(neighbor, 0)
            if neighbor_state == 0:
                visit(neighbor)
            elif neighbor_state == 1:
                start = stack.index(neighbor)
                cycle = stack[start:] + [neighbor]
                path = " -> ".join(_stat_name(v) for v in cycle)
                raise RuntimeError(
                    f"STAT_CONVERT directed cycle detected: {path}"
                )
        stack.pop()
        state[node] = 2

    for node in all_nodes:
        if state.get(node, 0) == 0:
            visit(node)

    longest_path = _longest_convert_chain(edges_by_source)
    if len(longest_path) - 1 >= 2:
        path = " -> ".join(_stat_name(v) for v in longest_path)
        print(
            "[modifier-runtime] WARNING: STAT_CONVERT chain "
            f"'{path}' has {len(longest_path) - 1} hops; "
            "Pass 2 为单跳快照语义 "
            "(Pass 2 is single-hop snapshot semantics).",
            file=sys.stderr,
        )


def compile_runtime_blob(
    records: list[dict[str, Any]],
) -> tuple[bytes, list[dict[str, Any]]]:
    _validate_stat_convert_graph(records)
    sorted_records = sorted(
        records,
        key=lambda record: (
            record.get("priority", 0),
            record.get("id", 0),
        ),
    )

    record_rows: list[bytes] = []
    filter_rows: list[bytes] = []
    op_rows: list[bytes] = []
    index_rows: list[int] = []

    for record in sorted_records:
        schema_version = _record_schema_version(record)
        record_id = _uint_field(record, "id")
        priority = _uint_field(record, "priority", 0)

        filters = record.get("filters", {})
        if not isinstance(filters, dict):
            raise ValueError("record filters must be an object")
        validate_filters_for_runtime(filters)

        skill_whitelist = _list_int(
            filters.get("skill_id_whitelist", []), "skill_id_whitelist"
        )
        node_whitelist = _list_int(
            filters.get("node_id_whitelist", []), "node_id_whitelist"
        )

        skill_offset = len(index_rows)
        index_rows.extend(skill_whitelist)
        node_offset = len(index_rows)
        index_rows.extend(node_whitelist)

        condition_flags = _parse_named_flags(
            filters.get("condition_flags", 0),
            CONDITION_FLAG_VALUES,
            "condition_flags",
        )
        condition_threshold = _float_field(
            filters,
            "condition_threshold",
            0.0,
            label="filters",
        )

        filter_index = len(filter_rows)
        filter_rows.append(
            FILTER_STRUCT.pack(
                _uint64_field(
                    filters, "profession_mask", 0, label="filters"
                ),
                _uint64_field(
                    filters, "required_skill_tags_all", 0, label="filters"
                ),
                _uint64_field(
                    filters, "forbidden_skill_tags_any", 0, label="filters"
                ),
                _uint_field(
                    filters,
                    "weapon_class_mask",
                    0xFFFFFFFF,
                    label="filters",
                ),
                _uint_field(filters, "equip_slot_mask", 0, label="filters"),
                skill_offset,
                len(skill_whitelist),
                node_offset,
                len(node_whitelist),
                _uint_field(
                    filters, "required_status_skill_id", 0, label="filters"
                ),
                condition_flags,
                condition_threshold,
                0,
            )
        )

        ops = record.get("ops", [])
        if not isinstance(ops, list):
            raise ValueError("record ops must be a list")
        op_offset = len(op_rows)
        for op in ops:
            opcode_value, flags_value, target_value, source_value, param_f32 = (
                parse_op_for_runtime(op, schema_version)
            )
            op_rows.append(
                OP_STRUCT.pack(
                    opcode_value,
                    flags_value,
                    target_value,
                    source_value,
                    param_f32,
                )
            )

        record_rows.append(
            RECORD_STRUCT.pack(
                record_id,
                priority,
                filter_index,
                op_offset,
                len(ops),
                0,
            )
        )

    records_bytes = b"".join(record_rows)
    filters_bytes = b"".join(filter_rows)
    ops_bytes = b"".join(op_rows)
    index_bytes = b"".join(
        struct.pack("<I", value) for value in index_rows
    )

    records_offset = HEADER_STRUCT.size
    filters_offset = records_offset + len(records_bytes)
    ops_offset = filters_offset + len(filters_bytes)
    index_offset = ops_offset + len(ops_bytes)
    payload = records_bytes + filters_bytes + ops_bytes + index_bytes
    crc32 = zlib.crc32(payload) & 0xFFFFFFFF

    header = HEADER_STRUCT.pack(
        RUNTIME_MAGIC,
        FORMAT_VERSION,
        1,
        len(sorted_records),
        len(filter_rows),
        len(op_rows),
        len(index_rows),
        records_offset,
        filters_offset,
        ops_offset,
        index_offset,
        crc32,
        b"\x00" * 20,
    )

    public_records = [
        {
            key: value
            for key, value in record.items()
            if key != _SCHEMA_KEY
        }
        for record in sorted_records
    ]
    return header + payload, public_records


def compile_from_input(
    input_dir: Path,
) -> tuple[bytes, list[dict[str, Any]]]:
    records = load_records(input_dir)
    validate_single_stat_percent_mult(records)
    return compile_runtime_blob(records)


def write_outputs(
    blob: bytes,
    sorted_records: list[dict[str, Any]],
    output_bin: Path,
    output_debug: Path,
) -> None:
    output_bin.parent.mkdir(parents=True, exist_ok=True)
    output_debug.parent.mkdir(parents=True, exist_ok=True)

    output_bin.write_bytes(blob)
    debug_payload = {
        "schema_version": FORMAT_VERSION,
        "record_count": len(sorted_records),
        "records": sorted_records,
    }
    output_debug.write_text(
        json.dumps(debug_payload, indent=2, ensure_ascii=True),
        encoding="utf-8",
    )


def check_binary_matches(input_dir: Path, output_bin: Path) -> bool:
    """只读校验：内存编译并与目标 .bin 比对，不写盘。"""
    new_blob, _ = compile_from_input(input_dir)
    if not output_bin.exists():
        print(
            f"[modifier-runtime] Check failed: '{output_bin}' "
            "does not exist."
        )
        return False
    current_blob = output_bin.read_bytes()
    crc_mismatch = (zlib.crc32(new_blob) & 0xFFFFFFFF) != (
        zlib.crc32(current_blob) & 0xFFFFFFFF
    )
    if crc_mismatch or new_blob != current_blob:
        print(
            "[modifier-runtime] Check failed: binary out of sync "
            "with modifier json"
        )
        return False
    print(
        "[modifier-runtime] Check passed: binary is in sync "
        "with modifier json."
    )
    return True


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Compile Modifier Runtime V3 binary."
    )
    parser.add_argument("--input-dir", default="assets/data/modifier_v2")
    parser.add_argument(
        "--output-bin", default="assets/generated/modifier_runtime_v3.bin"
    )
    parser.add_argument(
        "--output-debug",
        default="assets/generated/modifier_runtime_v3.debug.json",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="只读校验：内存编译并与目标 .bin 比对，不写盘",
    )
    parser.add_argument(
        "--ensure",
        action="store_true",
        help=(
            "首次准备产物：缺失时生成；已存在时仅只读校验，"
            "不覆盖漂移产物"
        ),
    )
    parser.add_argument(
        "--build",
        action="store_true",
        help="正式写出产物（与默认模式等价）",
    )
    parser.add_argument("--check-determinism", action="store_true")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    input_dir = Path(args.input_dir)
    output_bin = Path(args.output_bin)
    output_debug = Path(args.output_debug)

    try:
        # --check 为只读漂移比对，任何情况下都不写盘。
        if args.check:
            return 0 if check_binary_matches(input_dir, output_bin) else 1

        # --ensure 仅用于干净检出在门禁前补齐缺失产物；产物已存在时
        # 走只读 --check 语义，不静默覆盖漂移或脏产物。
        if args.ensure:
            if output_bin.exists():
                return 0 if check_binary_matches(input_dir, output_bin) else 1
            blob, sorted_records = compile_from_input(input_dir)
            write_outputs(blob, sorted_records, output_bin, output_debug)
            print(
                "[modifier-runtime] Generated missing artifact "
                f"'{output_bin}' and '{output_debug}'"
            )
            return 0

        if args.check_determinism:
            blob_a, _ = compile_from_input(input_dir)
            blob_b, _ = compile_from_input(input_dir)
            if blob_a != blob_b:
                print("determinism: failed")
                return 1
            print("determinism: ok")
            return 0

        blob, sorted_records = compile_from_input(input_dir)
        write_outputs(blob, sorted_records, output_bin, output_debug)
    except (ValueError, RuntimeError, OSError, struct.error) as exc:
        print(f"[modifier-runtime] ERROR: {exc}", file=sys.stderr)
        return 1

    print(f"compiled records: {len(sorted_records)}")
    print(
        f"[modifier-runtime] wrote '{output_bin}' and '{output_debug}'"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
