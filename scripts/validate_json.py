import json
import os
import re
import sys
from pathlib import Path
from typing import Any

import gen_modifier_runtime as modifier_runtime
import validate_canonical_schema


_MODIFIER_TOP_LEVEL_REQUIRED = {"schema_version", "domain", "records"}
# 第四个字段为该表要求的 schema_version，None 表示该表不带版本字段。
_SKILL_TABLE_SPECS: dict[str, tuple[str, int, int, int | None]] = {
    "skills.json": ("skills", 1, 99, None),
    "aux_skills.json": ("skills", 1000, 2999, 1),
    "status_skills.json": ("status_skills", 3000, 3999, 1),
    "skill_scrolls.json": ("scrolls", 1001, 1010, 1),
}
_FORBIDDEN_TOKEN = "todo_manual_map"
_U32_MAX = 0xFFFFFFFF
_U64_MAX = 0xFFFFFFFFFFFFFFFF


def _load_json_file(path: Path) -> Any:
    """统一按 UTF-8/UTF-8-SIG 读取 JSON，拒绝 UTF-16 与其他编码。"""
    raw = path.read_bytes()
    if raw.startswith((b"\xff\xfe", b"\xfe\xff")):
        raise ValueError("unsupported UTF-16 BOM; JSON files must be UTF-8")
    return json.loads(raw.decode("utf-8-sig"))


def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_number(value: Any) -> bool:
    return (isinstance(value, int) or isinstance(value, float)) and not isinstance(
        value, bool
    )


def _validate_u32_array(value: Any, path: str) -> list[str]:
    errors: list[str] = []
    if not isinstance(value, list):
        return [f"{path} must be an array"]
    for index, entry in enumerate(value):
        if not _is_int(entry):
            errors.append(f"{path}[{index}] must be an integer")
        elif entry < 0 or entry > _U32_MAX:
            errors.append(
                f"{path}[{index}]={entry} out of u32 range 0..{_U32_MAX}"
            )
    return errors


def _validate_int_range(
    value: Any, path: str, min_value: int, max_value: int
) -> list[str]:
    if not _is_int(value):
        return [f"{path} must be an integer"]
    if value < min_value or value > max_value:
        return [
            f"{path}={value} out of range {min_value}..{max_value}"
        ]
    return []


def _validate_modifier_record(
    index: int, record: Any, domain: str, schema_version: int = 2
) -> list[str]:
    if schema_version == 3:
        return _validate_modifier_record_v3(index, record, domain)

    prefix = f"records[{index}]"
    errors: list[str] = []
    if not isinstance(record, dict):
        return [f"{prefix} must be an object"]

    if not _is_int(record.get("id")):
        errors.append(f"{prefix}.id must be an integer")
    elif record["id"] < 0 or record["id"] > _U32_MAX:
        errors.append(
            f"{prefix}.id={record['id']} out of u32 range 0..{_U32_MAX}"
        )

    record_domain = record.get("domain")
    if not isinstance(record_domain, str):
        errors.append(f"{prefix}.domain must be a string")
    elif record_domain != domain:
        errors.append(f"{prefix}.domain must match top-level domain")

    if not _is_int(record.get("priority")):
        errors.append(f"{prefix}.priority must be an integer")

    filters = record.get("filters")
    if not isinstance(filters, dict):
        errors.append(f"{prefix}.filters must be an object")
    else:
        filter_start = len(errors)
        for key in (
            "profession_mask",
            "required_skill_tags_all",
            "forbidden_skill_tags_any",
        ):
            errors.extend(
                _validate_int_range(
                    filters.get(key),
                    f"{prefix}.filters.{key}",
                    0,
                    _U64_MAX,
                )
            )
        for key in ("weapon_class_mask", "equip_slot_mask"):
            errors.extend(
                _validate_int_range(
                    filters.get(key),
                    f"{prefix}.filters.{key}",
                    0,
                    _U32_MAX,
                )
            )
        if "required_status_skill_id" in filters:
            errors.extend(
                _validate_int_range(
                    filters.get("required_status_skill_id"),
                    f"{prefix}.filters.required_status_skill_id",
                    0,
                    _U32_MAX,
                )
            )
        errors.extend(
            _validate_u32_array(
                filters.get("skill_id_whitelist"),
                f"{prefix}.filters.skill_id_whitelist",
            )
        )
        errors.extend(
            _validate_u32_array(
                filters.get("node_id_whitelist"),
                f"{prefix}.filters.node_id_whitelist",
            )
        )
        if len(errors) == filter_start:
            try:
                modifier_runtime.validate_filters_for_runtime(filters)
            except (TypeError, ValueError) as exc:
                errors.append(f"{prefix}.filters: {exc}")

    constraints = record.get("constraints")
    if not isinstance(constraints, dict):
        errors.append(f"{prefix}.constraints must be an object")
    else:
        if not _is_int(constraints.get("exclusive_group")):
            errors.append(f"{prefix}.constraints.exclusive_group must be an integer")
        if not _is_int(constraints.get("max_active")):
            errors.append(f"{prefix}.constraints.max_active must be an integer")

    ops = record.get("ops")
    if not isinstance(ops, list):
        errors.append(f"{prefix}.ops must be an array")
    else:
        for op_index, op in enumerate(ops):
            op_prefix = f"{prefix}.ops[{op_index}]"
            if not isinstance(op, dict):
                errors.append(f"{op_prefix} must be an object")
                continue
            op_start = len(errors)
            if not isinstance(op.get("opcode"), str):
                errors.append(f"{op_prefix}.opcode must be a string")
            if not isinstance(op.get("target"), str):
                errors.append(f"{op_prefix}.target must be a string")
            if not _is_int(op.get("param_u32")):
                errors.append(f"{op_prefix}.param_u32 must be an integer")
            elif op["param_u32"] < 0 or op["param_u32"] > _U32_MAX:
                errors.append(
                    f"{op_prefix}.param_u32={op['param_u32']} out of u32 range"
                )
            if not _is_number(op.get("param_f32")):
                errors.append(f"{op_prefix}.param_f32 must be a number")
            if len(errors) == op_start:
                try:
                    modifier_runtime.parse_op_for_runtime(op, 2)
                except (TypeError, ValueError) as exc:
                    errors.append(f"{op_prefix}: {exc}")

    return errors


def _validate_modifier_flags(value: Any) -> bool:
    if _is_int(value):
        return True
    if isinstance(value, list):
        return all(isinstance(entry, str) for entry in value)
    return False


def _validate_modifier_filters_v3(
    filters: dict[str, Any], prefix: str, errors: list[str]
) -> None:
    filter_start = len(errors)
    for key in (
        "profession_mask",
        "required_skill_tags_all",
        "forbidden_skill_tags_any",
        "weapon_class_mask",
        "equip_slot_mask",
        "required_status_skill_id",
        "reserved_filter",
    ):
        if key in filters and not _is_int(filters.get(key)):
            errors.append(f"{prefix}.filters.{key} must be an integer")
    for key in ("skill_id_whitelist", "node_id_whitelist"):
        if key in filters:
            errors.extend(
                _validate_u32_array(
                    filters.get(key), f"{prefix}.filters.{key}"
                )
            )
    if "condition_flags" in filters and not _validate_modifier_flags(
        filters.get("condition_flags")
    ):
        errors.append(
            f"{prefix}.filters.condition_flags must be an integer "
            "or string array"
        )
    if "condition_threshold" in filters and not _is_number(
        filters.get("condition_threshold")
    ):
        errors.append(
            f"{prefix}.filters.condition_threshold must be a number"
        )
    if len(errors) == filter_start:
        try:
            modifier_runtime.validate_filters_for_runtime(filters)
        except (TypeError, ValueError) as exc:
            errors.append(f"{prefix}.filters: {exc}")


def _validate_modifier_op_v3(
    op: Any, op_prefix: str, errors: list[str]
) -> None:
    if not isinstance(op, dict):
        errors.append(f"{op_prefix} must be an object")
        return
    op_start = len(errors)
    if not isinstance(op.get("opcode"), str):
        errors.append(f"{op_prefix}.opcode must be a string")
    if "target" in op:
        target = op.get("target")
        if not isinstance(target, (str, int)) or isinstance(target, bool):
            errors.append(
                f"{op_prefix}.target must be a string or integer"
            )
    if "param_u32" in op:
        if not _is_int(op.get("param_u32")):
            errors.append(f"{op_prefix}.param_u32 must be an integer")
        elif op["param_u32"] < 0 or op["param_u32"] > _U32_MAX:
            errors.append(
                f"{op_prefix}.param_u32={op['param_u32']} out of u32 range"
            )
    if "target" not in op and "param_u32" not in op:
        errors.append(f"{op_prefix} requires 'target' or 'param_u32'")
    if "flags" in op and not _validate_modifier_flags(op.get("flags")):
        errors.append(
            f"{op_prefix}.flags must be an integer or string array"
        )
    if "source" in op:
        source = op.get("source")
        if not isinstance(source, (str, int)) or isinstance(source, bool):
            errors.append(
                f"{op_prefix}.source must be a string or integer"
            )
    if "source_u32" in op:
        if not _is_int(op.get("source_u32")):
            errors.append(f"{op_prefix}.source_u32 must be an integer")
        elif op["source_u32"] < 0 or op["source_u32"] > _U32_MAX:
            errors.append(
                f"{op_prefix}.source_u32={op['source_u32']} out of u32 range"
            )
    if not _is_number(op.get("param_f32")):
        errors.append(f"{op_prefix}.param_f32 must be a number")
    elif op["param_f32"] != op["param_f32"] or op["param_f32"] in (
        float("inf"),
        float("-inf"),
    ):
        errors.append(f"{op_prefix}.param_f32 must be finite")
    if len(errors) == op_start:
        try:
            modifier_runtime.parse_op_for_runtime(op, 3)
        except (TypeError, ValueError) as exc:
            errors.append(f"{op_prefix}: {exc}")


def _validate_modifier_record_v3(
    index: int, record: Any, domain: str
) -> list[str]:
    prefix = f"records[{index}]"
    errors: list[str] = []
    if not isinstance(record, dict):
        return [f"{prefix} must be an object"]

    if not _is_int(record.get("id")):
        errors.append(f"{prefix}.id must be an integer")
    elif record["id"] < 0 or record["id"] > _U32_MAX:
        errors.append(
            f"{prefix}.id={record['id']} out of u32 range 0..{_U32_MAX}"
        )
    if "domain" in record:
        record_domain = record.get("domain")
        if not isinstance(record_domain, str):
            errors.append(f"{prefix}.domain must be a string")
        elif record_domain != domain:
            errors.append(
                f"{prefix}.domain must match top-level domain"
            )
    if not _is_int(record.get("priority")):
        errors.append(f"{prefix}.priority must be an integer")

    filters = record.get("filters")
    if not isinstance(filters, dict):
        errors.append(f"{prefix}.filters must be an object")
    else:
        _validate_modifier_filters_v3(filters, prefix, errors)

    constraints = record.get("constraints")
    if constraints is not None:
        if not isinstance(constraints, dict):
            errors.append(f"{prefix}.constraints must be an object")
        else:
            if "exclusive_group" in constraints and not _is_int(
                constraints.get("exclusive_group")
            ):
                errors.append(
                    f"{prefix}.constraints.exclusive_group "
                    "must be an integer"
                )
            if "max_active" in constraints and not _is_int(
                constraints.get("max_active")
            ):
                errors.append(
                    f"{prefix}.constraints.max_active must be an integer"
                )

    ops = record.get("ops")
    if not isinstance(ops, list):
        errors.append(f"{prefix}.ops must be an array")
    else:
        for op_index, op in enumerate(ops):
            _validate_modifier_op_v3(
                op, f"{prefix}.ops[{op_index}]", errors
            )

    return errors


def _collect_stat_convert_records(
    records: Any, schema_version: int
) -> list[dict[str, Any]]:
    """筛选出 STAT_CONVERT_* 算子并附带文件级 schema_version 供共用校验器使用。"""
    if not isinstance(records, list):
        return []

    convert_records: list[dict[str, Any]] = []
    for record in records:
        if not isinstance(record, dict):
            continue
        ops = record.get("ops")
        if not isinstance(ops, list):
            continue
        convert_ops: list[dict[str, Any]] = []
        for op in ops:
            if not isinstance(op, dict):
                continue
            opcode = op.get("opcode")
            if isinstance(opcode, str) and opcode in (
                modifier_runtime.STAT_CONVERT_OPCODE_NAMES
            ):
                convert_ops.append(op)
            elif (
                _is_int(opcode)
                and opcode in modifier_runtime.STAT_CONVERT_OPCODE_VALUES
            ):
                convert_ops.append(op)
        if convert_ops:
            convert_records.append(
                {
                    modifier_runtime._SCHEMA_KEY: schema_version,
                    "ops": convert_ops,
                }
            )
    return convert_records


def _validate_stat_convert_graph_errors(
    records: Any, schema_version: int
) -> list[str]:
    """把 STAT_CONVERT_* 图校验异常转换为错误列表，避免门禁崩溃。"""
    convert_records = _collect_stat_convert_records(records, schema_version)
    if not convert_records:
        return []
    try:
        modifier_runtime._validate_stat_convert_graph(convert_records)
    except Exception as exc:  # pylint: disable=broad-except
        return [f"STAT_CONVERT graph: {exc}"]
    return []


def _validate_modifier_catalog(path: Path, payload: Any) -> list[str]:
    errors: list[str] = []
    if not isinstance(payload, dict):
        return ["catalog must be a JSON object"]

    schema_version = payload.get("schema_version")
    if not _is_int(schema_version):
        errors.append("catalog schema_version must be an integer")
    elif schema_version not in (2, 3):
        errors.append("catalog schema_version must be 2 or 3")

    entries = payload.get("entries")
    if not isinstance(entries, list):
        errors.append("catalog entries must be an array")
        return errors

    catalog_root = path.parent.resolve()
    seen_domains: dict[str, int] = {}
    seen_paths: dict[str, int] = {}
    for index, entry in enumerate(entries):
        if not isinstance(entry, dict):
            errors.append(f"entries[{index}] must be an object")
            continue
        for key in ("domain", "path"):
            if key not in entry:
                errors.append(f"entries[{index}] missing '{key}'")

        if "domain" in entry and not isinstance(entry.get("domain"), str):
            errors.append(f"entries[{index}].domain must be a string")
        if "path" in entry and not isinstance(entry.get("path"), str):
            errors.append(f"entries[{index}].path must be a string")

        domain_value = entry.get("domain")
        if isinstance(domain_value, str):
            if domain_value in seen_domains:
                errors.append(
                    f"entries[{index}].domain='{domain_value}' duplicate "
                    f"(first at entries[{seen_domains[domain_value]}])"
                )
            else:
                seen_domains[domain_value] = index

        relative_path = entry.get("path")
        if isinstance(relative_path, str):
            if not relative_path or Path(relative_path).is_absolute():
                errors.append(
                    f"entries[{index}].path must be a non-empty relative path"
                )
                continue
            target_path = (path.parent / relative_path).resolve()
            try:
                normalized = target_path.relative_to(catalog_root).as_posix()
            except ValueError:
                errors.append(
                    f"entries[{index}].path escapes catalog directory: "
                    f"{relative_path}"
                )
                continue
            if normalized in seen_paths:
                errors.append(
                    f"entries[{index}].path='{relative_path}' duplicate "
                    f"(first at entries[{seen_paths[normalized]}])"
                )
            else:
                seen_paths[normalized] = index
            if not target_path.exists():
                errors.append(f"entries[{index}] path does not exist: {relative_path}")

    return errors


def _validate_modifier_record_file(path: Path, payload: Any) -> list[str]:
    errors: list[str] = []
    if not isinstance(payload, dict):
        return ["modifier runtime file must be a JSON object"]

    missing = _MODIFIER_TOP_LEVEL_REQUIRED.difference(payload.keys())
    for key in sorted(missing):
        errors.append(f"missing '{key}'")

    schema_version = payload.get("schema_version")
    if not _is_int(schema_version):
        errors.append("schema_version must be an integer")
    elif schema_version not in (2, 3):
        errors.append("schema_version must be 2 or 3")

    domain = payload.get("domain")
    if not isinstance(domain, str):
        errors.append("domain must be a string")

    records = payload.get("records")
    if "records" in payload and not isinstance(records, list):
        errors.append("records must be an array")
        return errors

    if isinstance(records, list):
        first_seen_ids: dict[int, int] = {}
        for index, record in enumerate(records):
            if not isinstance(record, dict):
                continue
            record_id = record.get("id")
            if not _is_int(record_id):
                continue
            if record_id in first_seen_ids:
                errors.append(
                    f"records[{index}].id={record_id} duplicate record id "
                    f"(first declared at records[{first_seen_ids[record_id]}])"
                )
            else:
                first_seen_ids[record_id] = index

    if (
        isinstance(records, list)
        and isinstance(domain, str)
        and schema_version in (2, 3)
    ):
        for index, record in enumerate(records):
            errors.extend(
                _validate_modifier_record(
                    index, record, domain, schema_version
                )
            )
        errors.extend(
            _validate_stat_convert_graph_errors(records, schema_version)
        )

    return errors


def _validate_modifier_canonical_file(path: Path, payload: Any) -> list[str]:
    if not path.name.endswith(".canonical.json"):
        return []

    errors: list[str] = []
    if not isinstance(payload, dict):
        return ["canonical modifier file must be a JSON object"]

    records = payload.get("records")
    if not isinstance(records, list):
        return ["canonical file 'records' must be an array"]

    schema_path = path.parent / "skill_spec_modifier_record.schema.json"
    if not schema_path.exists():
        return [f"canonical schema not found: {schema_path}"]

    try:
        schema = _load_json_file(schema_path)
    except (OSError, ValueError) as exc:
        return [f"failed to load canonical schema '{schema_path}': {exc}"]

    for index, entry in enumerate(records):
        if not isinstance(entry, dict):
            errors.append(f"records[{index}] must be an object")
            continue

        record = entry.get("record")
        if not isinstance(record, dict):
            errors.append(f"records[{index}].record must be an object")
            continue

        schema_errors = validate_canonical_schema.validate_instance(
            schema=schema,
            instance=record,
        )
        for schema_error in schema_errors:
            errors.append(f"records[{index}].record {schema_error}")

    return errors


def _validate_modifier_v2(path: Path, payload: Any) -> list[str]:
    if "modifier_v2" not in path.parts and "modifier_v3" not in path.parts:
        return []
    if "canonical" in path.parts:
        if path.name.endswith(".schema.json"):
            return []
        return _validate_modifier_canonical_file(path, payload)
    if path.name.endswith(".schema.json"):
        return []
    if path.name == "modifier_catalog.json":
        return _validate_modifier_catalog(path, payload)
    return _validate_modifier_record_file(path, payload)


def _join_json_path(parent: str, key: str) -> str:
    if key.isidentifier():
        return f"{parent}.{key}"
    return f"{parent}[{json.dumps(key, ensure_ascii=False)}]"


def _validate_skill_table(
    path: Path,
    payload: Any,
    expected_key: str,
    min_id: int,
    max_id: int,
    required_schema_version: int | None = None,
) -> tuple[list[str], set[int]]:
    """校验技能表域的顶层结构、ID 范围与表内唯一性，返回合法 ID 集合。"""
    errors: list[str] = []
    ids: set[int] = set()
    if not isinstance(payload, dict):
        return [f"{path}: skill table must be a JSON object"], ids

    if required_schema_version is not None:
        schema_version = payload.get("schema_version")
        if not _is_int(schema_version):
            errors.append(
                f"{path}: schema_version must be an integer "
                f"({required_schema_version})"
            )
        elif schema_version != required_schema_version:
            errors.append(
                f"{path}: schema_version={schema_version} unsupported "
                f"(expected {required_schema_version})"
            )

    entries = payload.get(expected_key)
    if not isinstance(entries, list):
        return [f"{path}: '{expected_key}' must be an array"], ids

    first_seen: dict[int, str] = {}
    for index, entry in enumerate(entries):
        location = f"$.{expected_key}[{index}]"
        if not isinstance(entry, dict):
            errors.append(f"{path}:{location} must be an object")
            continue
        entry_id = entry.get("id")
        if not _is_int(entry_id):
            errors.append(f"{path}:{location}.id must be an integer")
            continue
        if entry_id < min_id or entry_id > max_id:
            errors.append(
                f"{path}:{location}.id={entry_id} out of range "
                f"{min_id}..{max_id} for {path.name}"
            )
            continue
        if entry_id in first_seen:
            errors.append(
                f"{path}:{location}.id={entry_id} duplicate id within "
                f"{path.name} (first declared at {first_seen[entry_id]})"
            )
            continue
        first_seen[entry_id] = f"{location}.id"
        ids.add(entry_id)

    return errors, ids


_SKILL_SCROLL_TIERS = {"basic_projectile", "chain_area", "channel_skyfall"}


def _validate_skill_scrolls(path: Path, payload: Any) -> list[str]:
    """校验学习卷轴表条目字段（价格由数据给出，这里只校验正数与文案非空）。"""
    errors: list[str] = []
    if not isinstance(payload, dict):
        return errors
    entries = payload.get("scrolls")
    if not isinstance(entries, list):
        return errors
    seen_skill_ids: dict[int, str] = {}
    for index, entry in enumerate(entries):
        location = f"$.scrolls[{index}]"
        if not isinstance(entry, dict):
            continue
        skill_id = entry.get("skill_id")
        if not _is_int(skill_id) or not 1000 <= skill_id <= 1999:
            errors.append(
                f"{path}:{location}.skill_id must be an aux skill id (1000..1999)"
            )
        elif skill_id in seen_skill_ids:
            errors.append(
                f"{path}:{location}.skill_id={skill_id} duplicate "
                f"(first declared at {seen_skill_ids[skill_id]})"
            )
        else:
            seen_skill_ids[skill_id] = f"{location}.skill_id"
        tier = entry.get("tier")
        if tier not in _SKILL_SCROLL_TIERS:
            errors.append(
                f"{path}:{location}.tier must be one of "
                f"{sorted(_SKILL_SCROLL_TIERS)}"
            )
        price = entry.get("price")
        if not _is_int(price) or price <= 0:
            errors.append(f"{path}:{location}.price must be a positive integer")
        for field in ("name_key", "desc_key"):
            text = entry.get(field)
            if not isinstance(text, str) or not text.strip():
                errors.append(f"{path}:{location}.{field} must be a non-empty string")
        icon_id = entry.get("icon_id")
        if icon_id is not None and (not _is_int(icon_id) or icon_id < 0):
            errors.append(f"{path}:{location}.icon_id must be a non-negative integer")
    return errors


def _validate_skill_scroll_drops(path: Path, payload: Any) -> list[str]:
    """校验精英/首领学习卷轴掉落表的概率、保底与档位权重。"""
    errors: list[str] = []
    if not isinstance(payload, dict):
        return [f"{path}: root must be an object"]
    if payload.get("schema_version") != 1:
        errors.append(f"{path}:$.schema_version must be 1")
    for field in ("elite_chance", "boss_chance"):
        value = payload.get(field)
        if not _is_number(value) or value < 0.0 or value > 1.0:
            errors.append(f"{path}:$.{field} must be within [0, 1]")
    for field in ("pity_elite", "pity_boss"):
        value = payload.get(field)
        if not _is_int(value) or value < 0:
            errors.append(f"{path}:$.{field} must be a non-negative integer")
    tier_weights = payload.get("tier_weights")
    if not isinstance(tier_weights, list) or not tier_weights:
        return errors + [f"{path}:$.tier_weights must be a non-empty array"]
    seen_tiers: set[str] = set()
    for index, entry in enumerate(tier_weights):
        location = f"$.tier_weights[{index}]"
        if not isinstance(entry, dict):
            errors.append(f"{path}:{location} must be an object")
            continue
        tier = entry.get("tier")
        if tier not in _SKILL_SCROLL_TIERS:
            errors.append(
                f"{path}:{location}.tier must be one of "
                f"{sorted(_SKILL_SCROLL_TIERS)}"
            )
        elif tier in seen_tiers:
            errors.append(f"{path}:{location}.tier={tier} duplicate")
        else:
            seen_tiers.add(tier)
        weight = entry.get("weight")
        if not _is_int(weight) or weight <= 0:
            errors.append(f"{path}:{location}.weight must be a positive integer")
    return errors


def _is_modifier_record_path(path: Path) -> bool:
    if "modifier_v2" not in path.parts and "modifier_v3" not in path.parts:
        return False
    if path.name.endswith(".schema.json") or path.name.endswith(".canonical.json"):
        return False
    return path.name != "modifier_catalog.json"


def _lookup_payload(path: Path, payloads: dict[Path, Any]) -> Any:
    resolved = path.resolve()
    if resolved in payloads:
        return payloads[resolved]
    if not path.is_file():
        return None
    try:
        return _load_json_file(path)
    except (OSError, ValueError):
        return None


def _collect_modifier_record_ids(payloads: dict[Path, Any]) -> set[int]:
    """从 modifier catalog 及 modifier_v2/v3 记录文件收集全局 modifier record ID。"""
    candidate_paths = {
        path for path in payloads if _is_modifier_record_path(path)
    }
    for catalog_path, catalog_payload in payloads.items():
        if catalog_path.name != "modifier_catalog.json":
            continue
        if (
            "modifier_v2" not in catalog_path.parts
            and "modifier_v3" not in catalog_path.parts
        ):
            continue
        if not isinstance(catalog_payload, dict):
            continue
        entries = catalog_payload.get("entries")
        if not isinstance(entries, list):
            continue
        for entry in entries:
            if isinstance(entry, dict) and isinstance(entry.get("path"), str):
                candidate_paths.add(catalog_path.parent / entry["path"])

    record_ids: set[int] = set()
    for candidate_path in sorted(
        candidate_paths, key=lambda item: item.as_posix()
    ):
        payload = _lookup_payload(candidate_path, payloads)
        if not isinstance(payload, dict):
            continue
        records = payload.get("records")
        if not isinstance(records, list):
            continue
        for record in records:
            if isinstance(record, dict) and _is_int(record.get("id")):
                record_ids.add(record["id"])
    return record_ids


def _validate_skill_id_reference(
    field: str,
    value: Any,
    location: str,
    file_path: Path,
    known_skill_ids: set[int],
    errors: list[str],
    target_name: str = "skill",
) -> None:
    if not _is_int(value):
        errors.append(f"{file_path}:{location}: {field} must be an integer")
    elif value != 0 and value not in known_skill_ids:
        errors.append(
            f"{file_path}:{location}: {field} references unknown "
            f"{target_name} id {value}"
        )


def _normalize_token(value: Any) -> str:
    if not isinstance(value, str):
        return ""
    return re.sub(r"[^a-z0-9]", "", value.lower())


def _is_intercept_lethal_action(value: Any) -> bool:
    if _is_int(value):
        return value == 7
    return _normalize_token(value) == "interceptlethal"


def _validate_id_array_reference(
    field: str,
    value: Any,
    location: str,
    file_path: Path,
    known_ids: set[int],
    target_name: str,
    errors: list[str],
) -> None:
    if not isinstance(value, list):
        errors.append(f"{file_path}:{location}: {field} must be an array")
        return
    for index, item in enumerate(value):
        item_location = f"{location}[{index}]"
        if not _is_int(item):
            errors.append(
                f"{file_path}:{item_location}: {field} entry must be an integer"
            )
        elif item not in known_ids:
            errors.append(
                f"{file_path}:{item_location}: {field} references unknown "
                f"{target_name} {item}"
            )


def _scan_json_references(
    value: Any,
    location: str,
    file_path: Path,
    known_skill_ids: set[int],
    known_modifier_ids: set[int],
    known_status_skill_ids: set[int],
    errors: list[str],
) -> None:
    """递归检查跨表引用闭合性与禁止出现的 todo_manual_map 标记。"""
    if isinstance(value, dict):
        action = value.get("action")
        if action is None:
            action = value.get("action_kind")
        if _is_intercept_lethal_action(action) and "listen_event" in value:
            listen_event = value.get("listen_event")
            if listen_event is not None and _normalize_token(
                listen_event
            ) not in ("none", "never"):
                errors.append(
                    f"{file_path}:{location}: InterceptLethal trigger "
                    f"listen_event must be 'None' or omitted "
                    f"(got {listen_event!r})"
                )
        for key, child in value.items():
            key_location = _join_json_path(location, key)
            if _FORBIDDEN_TOKEN in key:
                errors.append(
                    f"{file_path}:{key_location}: forbidden key "
                    f"'{_FORBIDDEN_TOKEN}'"
                )
            if key == "cast_skill_id" or key == "apply_skill_id" or (
                key.startswith("on_") and key.endswith("_skill_id")
            ):
                _validate_skill_id_reference(
                    key,
                    child,
                    key_location,
                    file_path,
                    known_skill_ids,
                    errors,
                )
            elif key.endswith("_status_skill_id") or key in (
                "apply_status_id",
                "target_status_id",
            ):
                _validate_skill_id_reference(
                    key,
                    child,
                    key_location,
                    file_path,
                    known_status_skill_ids,
                    errors,
                    target_name="status skill",
                )
            elif key in ("apply_status", "target_status") and _is_int(child):
                _validate_skill_id_reference(
                    key,
                    child,
                    key_location,
                    file_path,
                    known_status_skill_ids,
                    errors,
                    target_name="status skill",
                )
            elif key == "modifier_record_ids":
                _validate_id_array_reference(
                    key,
                    child,
                    key_location,
                    file_path,
                    known_modifier_ids,
                    "modifier record id",
                    errors,
                )
            elif key == "status_skill_ids":
                _validate_id_array_reference(
                    key,
                    child,
                    key_location,
                    file_path,
                    known_status_skill_ids,
                    "status skill id",
                    errors,
                )
            _scan_json_references(
                child,
                key_location,
                file_path,
                known_skill_ids,
                known_modifier_ids,
                known_status_skill_ids,
                errors,
            )
    elif isinstance(value, list):
        for index, child in enumerate(value):
            _scan_json_references(
                child,
                f"{location}[{index}]",
                file_path,
                known_skill_ids,
                known_modifier_ids,
                known_status_skill_ids,
                errors,
            )
    elif isinstance(value, str) and _FORBIDDEN_TOKEN in value:
        errors.append(
            f"{file_path}:{location}: forbidden string value containing "
            f"'{_FORBIDDEN_TOKEN}'"
        )


def validate_json_files(data_dir: str) -> bool:
    failed = False
    print(f"[JSON Validator] Scanning directory: {data_dir}")

    json_paths: list[Path] = []
    for root, _, files in os.walk(data_dir):
        for file_name in files:
            if file_name.endswith(".json"):
                json_paths.append(Path(root) / file_name)
    json_paths.sort(key=lambda item: item.as_posix())

    payloads: dict[Path, Any] = {}
    file_errors: dict[Path, list[str]] = {}
    for file_path in json_paths:
        resolved_path = file_path.resolve()
        try:
            payloads[resolved_path] = _load_json_file(file_path)
        except ValueError as err:
            print(f"FAILED: {file_path}")
            print(f"  Error: {err}")
            failed = True
        except OSError as err:
            print(f"ERROR reading {file_path}: {err}")
            failed = True

    table_ids_by_name: dict[str, set[int]] = {}
    for file_path in json_paths:
        resolved_path = file_path.resolve()
        if resolved_path not in payloads:
            continue
        payload = payloads[resolved_path]
        errors: list[str] = []

        table_spec = _SKILL_TABLE_SPECS.get(file_path.name)
        if table_spec is not None:
            expected_key, min_id, max_id, required_schema_version = table_spec
            table_errors, table_ids = _validate_skill_table(
                file_path,
                payload,
                expected_key,
                min_id,
                max_id,
                required_schema_version,
            )
            errors.extend(table_errors)
            table_ids_by_name.setdefault(file_path.name, set()).update(
                table_ids
            )

        errors.extend(_validate_modifier_v2(file_path, payload))
        if file_path.name == "skill_scrolls.json":
            errors.extend(_validate_skill_scrolls(file_path, payload))
        if file_path.name == "skill_scroll_drops.json":
            errors.extend(_validate_skill_scroll_drops(file_path, payload))
        if errors:
            file_errors[file_path] = errors

    # 全局检测跨文件重复 modifier record ID。
    modifier_id_owners: dict[int, tuple[Path, int]] = {}
    for file_path in json_paths:
        if not _is_modifier_record_path(file_path):
            continue
        resolved_path = file_path.resolve()
        payload = payloads.get(resolved_path)
        if not isinstance(payload, dict):
            continue
        records = payload.get("records")
        if not isinstance(records, list):
            continue
        for index, record in enumerate(records):
            if not isinstance(record, dict):
                continue
            record_id = record.get("id")
            if not _is_int(record_id):
                continue
            owner = modifier_id_owners.get(record_id)
            if owner is None:
                modifier_id_owners[record_id] = (file_path, index)
            elif owner[0].resolve() != resolved_path:
                file_errors.setdefault(file_path, []).append(
                    f"{file_path}: records[{index}].id={record_id} duplicate "
                    f"modifier record id across files (first declared at "
                    f"{owner[0]}:records[{owner[1]}])"
                )

    # 检测 modifier_catalog domain 覆盖：条目 domain 与目标文件一致，
    # 且 catalog 目录下不存在未被 catalog 收录的 modifier record 文件。
    for catalog_path in json_paths:
        if catalog_path.name != "modifier_catalog.json":
            continue
        if (
            "modifier_v2" not in catalog_path.parts
            and "modifier_v3" not in catalog_path.parts
        ):
            continue
        catalog_payload = payloads.get(catalog_path.resolve())
        if not isinstance(catalog_payload, dict):
            continue
        entries = catalog_payload.get("entries")
        if not isinstance(entries, list):
            continue
        catalog_root = catalog_path.parent.resolve()
        listed_targets: set[Path] = set()
        for index, entry in enumerate(entries):
            if not isinstance(entry, dict):
                continue
            relative_path = entry.get("path")
            if not isinstance(relative_path, str) or not relative_path:
                continue
            if Path(relative_path).is_absolute():
                continue
            target = (catalog_path.parent / relative_path).resolve()
            try:
                target.relative_to(catalog_root)
            except ValueError:
                continue
            listed_targets.add(target)
            target_payload = payloads.get(target)
            if not isinstance(target_payload, dict):
                continue
            entry_domain = entry.get("domain")
            file_domain = target_payload.get("domain")
            if (
                isinstance(entry_domain, str)
                and isinstance(file_domain, str)
                and entry_domain != file_domain
            ):
                file_errors.setdefault(catalog_path, []).append(
                    f"{catalog_path}: entries[{index}].domain='{entry_domain}' "
                    f"does not match {target} domain='{file_domain}'"
                )
        for candidate_path in json_paths:
            if not _is_modifier_record_path(candidate_path):
                continue
            resolved_candidate = candidate_path.resolve()
            try:
                resolved_candidate.relative_to(catalog_root)
            except ValueError:
                continue
            if resolved_candidate not in listed_targets:
                file_errors.setdefault(candidate_path, []).append(
                    f"{candidate_path}: modifier record file is not covered "
                    f"by catalog {catalog_path}"
                )

    known_skill_ids: set[int] = set()
    known_skill_ids.update(table_ids_by_name.get("skills.json", set()))
    known_skill_ids.update(table_ids_by_name.get("aux_skills.json", set()))
    known_status_skill_ids = set(
        table_ids_by_name.get("status_skills.json", set())
    )
    known_modifier_ids = _collect_modifier_record_ids(payloads)

    for file_path in json_paths:
        resolved_path = file_path.resolve()
        if resolved_path not in payloads:
            continue
        errors = file_errors.setdefault(file_path, [])
        _scan_json_references(
            payloads[resolved_path],
            "$",
            file_path,
            known_skill_ids,
            known_modifier_ids,
            known_status_skill_ids,
            errors,
        )

    try:
        content_errors = validate_canonical_schema.validate_content_files(
            data_dir, payloads
        )
    except Exception as exc:  # pylint: disable=broad-except
        content_errors = {
            Path(data_dir).resolve() / "content_validation": [
                f"content validation failed: {exc}"
            ]
        }
    resolved_to_path = {
        file_path.resolve(): file_path for file_path in json_paths
    }
    for resolved_path, extra_errors in content_errors.items():
        target_path = resolved_to_path.get(resolved_path)
        if target_path is None:
            target_path = resolved_path
            resolved_to_path[resolved_path] = target_path
            json_paths.append(target_path)
        existing_errors = file_errors.setdefault(target_path, [])
        for extra_error in extra_errors:
            if extra_error not in existing_errors:
                existing_errors.append(extra_error)

    aggregate_convert_records: list[dict[str, Any]] = []
    convert_sources: set[Path] = set()
    for file_path in json_paths:
        if not _is_modifier_record_path(file_path):
            continue
        resolved_path = file_path.resolve()
        payload = payloads.get(resolved_path)
        if not isinstance(payload, dict):
            continue
        schema_version = payload.get("schema_version")
        if not _is_int(schema_version) or schema_version not in (2, 3):
            continue
        convert_records = _collect_stat_convert_records(
            payload.get("records"), schema_version
        )
        if convert_records:
            convert_sources.add(file_path)
            aggregate_convert_records.extend(convert_records)

    if len(convert_sources) > 1:
        try:
            modifier_runtime._validate_stat_convert_graph(
                aggregate_convert_records
            )
        except Exception as exc:  # pylint: disable=broad-except
            message = f"STAT_CONVERT graph: {exc}"
            existing_messages = {
                err
                for errors in file_errors.values()
                for err in errors
            }
            if message not in existing_messages:
                anchor_path = sorted(
                    convert_sources, key=lambda item: item.as_posix()
                )[0]
                file_errors.setdefault(anchor_path, []).append(
                    f"{anchor_path}: {message}"
                )

    for file_path in json_paths:
        errors = file_errors.get(file_path)
        if not errors:
            continue
        print(f"FAILED: {file_path}")
        for err in errors:
            print(f"  Error: {err}")
        failed = True

    return not failed


if __name__ == "__main__":
    target_dir = "assets/data"
    if len(sys.argv) > 1:
        target_dir = sys.argv[1]

    if validate_json_files(target_dir):
        print("[JSON Validator] All JSON files are valid.")
        sys.exit(0)

    print("[JSON Validator] Some JSON files failed validation.")
    sys.exit(1)
