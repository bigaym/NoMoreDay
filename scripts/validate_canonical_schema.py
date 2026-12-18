from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any


def _is_integer(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_number(value: Any) -> bool:
    return (isinstance(value, int) or isinstance(value, float)) and not isinstance(
        value, bool
    )


def _format_path(path: str, key: str) -> str:
    if not path:
        return key
    if key.startswith("["):
        return f"{path}{key}"
    return f"{path}.{key}"


def _validate_type(expected_type: str, value: Any, path: str) -> str | None:
    if expected_type == "object" and not isinstance(value, dict):
        return f"{path} must be an object"
    if expected_type == "array" and not isinstance(value, list):
        return f"{path} must be an array"
    if expected_type == "string" and not isinstance(value, str):
        return f"{path} must be a string"
    if expected_type == "integer" and not _is_integer(value):
        return f"{path} must be an integer"
    if expected_type == "number" and not _is_number(value):
        return f"{path} must be a number"
    if expected_type == "boolean" and not isinstance(value, bool):
        return f"{path} must be a boolean"
    return None


def validate_instance(
    schema: dict[str, Any], instance: Any, path: str = "$"
) -> list[str]:
    errors: list[str] = []

    expected_type = schema.get("type")
    if isinstance(expected_type, str):
        type_error = _validate_type(expected_type, instance, path)
        if type_error is not None:
            return [type_error]

    if "const" in schema and instance != schema["const"]:
        errors.append(f"{path} must equal {schema['const']!r}")

    enum_values = schema.get("enum")
    if isinstance(enum_values, list) and instance not in enum_values:
        errors.append(f"{path} must be one of {enum_values}")

    if isinstance(instance, dict):
        required = schema.get("required", [])
        if isinstance(required, list):
            for key in required:
                if key not in instance:
                    errors.append(f"{path} missing required property '{key}'")

        if schema.get("additionalProperties") is False:
            allowed = schema.get("properties", {})
            if isinstance(allowed, dict):
                for key in instance:
                    if key not in allowed:
                        errors.append(f"{path} has unexpected property '{key}'")

        properties = schema.get("properties")
        if isinstance(properties, dict):
            for key, property_schema in properties.items():
                if key not in instance:
                    continue
                if not isinstance(property_schema, dict):
                    continue
                child_path = _format_path(path, key)
                errors.extend(
                    validate_instance(
                        schema=property_schema,
                        instance=instance[key],
                        path=child_path,
                    )
                )

    if isinstance(instance, list):
        min_items = schema.get("minItems")
        if _is_integer(min_items) and len(instance) < min_items:
            errors.append(f"{path} must contain at least {min_items} item(s)")

        max_items = schema.get("maxItems")
        if _is_integer(max_items) and len(instance) > max_items:
            errors.append(f"{path} must contain at most {max_items} item(s)")

        if schema.get("uniqueItems"):
            seen: set[str] = set()
            duplicates = False
            for item in instance:
                marker = json.dumps(item, sort_keys=True)
                if marker in seen:
                    duplicates = True
                    break
                seen.add(marker)
            if duplicates:
                errors.append(f"{path} must contain unique items")

        item_schema = schema.get("items")
        if isinstance(item_schema, dict):
            for index, item in enumerate(instance):
                child_path = _format_path(path, f"[{index}]")
                errors.extend(
                    validate_instance(
                        schema=item_schema,
                        instance=item,
                        path=child_path,
                    )
                )

    if isinstance(instance, str):
        min_length = schema.get("minLength")
        if _is_integer(min_length) and len(instance) < min_length:
            errors.append(f"{path} must have length >= {min_length}")

        max_length = schema.get("maxLength")
        if _is_integer(max_length) and len(instance) > max_length:
            errors.append(f"{path} must have length <= {max_length}")

        pattern = schema.get("pattern")
        if isinstance(pattern, str):
            if re.fullmatch(pattern, instance) is None:
                errors.append(f"{path} must match pattern {pattern!r}")

    if _is_integer(instance) or _is_number(instance):
        minimum = schema.get("minimum")
        if _is_number(minimum) and instance < minimum:
            errors.append(f"{path} must be >= {minimum}")

        maximum = schema.get("maximum")
        if _is_number(maximum) and instance > maximum:
            errors.append(f"{path} must be <= {maximum}")

    return errors


def _load_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8-sig"))


# 内容表校验常量：与 CapabilityAssembler 的 ID 表/实例槽位上限保持一致。
MAX_STATUS_INSTANCES = 32
MAX_STATUS_TABLE_IDS = 64
MAX_TABLE_STATUS_REFS = 64
MAX_LEGENDARY_ENTRIES = 50
MAX_CORE_LEGENDARY_STATUS_ENTRIES = 38
# Tooltip 模板只允许 ${value} 与 ${tier} 两个数值占位符。
ALLOWED_DESCRIPTION_PLACEHOLDERS = ("${value}", "${tier}")
DESCRIPTION_PLACEHOLDER_PATTERN = re.compile(r"\$\{([^}]*)\}")
# Core 节点能力契约：有状态效果的 Core 必须显式绑定状态技能；
# 1010/1030/1031 为被动型 Core（剑意解锁/剑意上限/智力转暴伤），由 effects 实现，
# 因此 status_skill_ids 允许为空，但必须由非空 effects 承载被动效果。
CORE_TALENT_REQUIRED_STATUS = {
    1011: 3027,
    1032: 3006,
}
LEGENDARY_CORE_BATCHES = {
    "fast_track": (
        {
            1001,
            1007,
            1009,
            1012,
            1029,
        },
        5,
    ),
    "batch1": (
        {
            1002,
            1003,
            1004,
            1005,
            1006,
            1011,
            1013,
            1016,
            1021,
            1022,
            1023,
            1025,
            1026,
            1028,
            1101,
            1102,
            1103,
            1104,
            1105,
            1106,
            1107,
            1109,
            1111,
            1117,
            1119,
        },
        25,
    ),
    "batch2": (
        {
            1010,
            1015,
            1018,
            1024,
            1027,
            1108,
            1110,
            1118,
        },
        8,
    ),
}
LEGENDARY_BATCH3_TYPES = {
    1008,
    1014,
    1017,
    1019,
    1020,
    1030,
    1112,
    1113,
    1114,
    1115,
    1116,
    1120,
}


def _normalize_flag_token(value: Any) -> str:
    if not isinstance(value, str):
        return ""
    return re.sub(r"[^a-z0-9]", "", value.lower())


def _is_aura_child_entry(entry: dict[str, Any]) -> bool:
    if entry.get("is_aura_child") is True:
        return True
    for key in ("status_flags", "flags"):
        flags = entry.get(key)
        if isinstance(flags, list) and any(
            _normalize_flag_token(flag) in ("isaurachild", "auracchild")
            for flag in flags
        ):
            return True
    return False


def _iter_key_values(
    value: Any, target_key: str, location: str = "$"
) -> list[tuple[str, Any]]:
    found: list[tuple[str, Any]] = []
    if isinstance(value, dict):
        for key, child in value.items():
            child_location = _format_path(location, key)
            if key == target_key:
                found.append((child_location, child))
            else:
                found.extend(
                    _iter_key_values(child, target_key, child_location)
                )
    elif isinstance(value, list):
        for index, child in enumerate(value):
            found.extend(
                _iter_key_values(child, target_key, f"{location}[{index}]")
            )
    return found


def _iter_status_skill_arrays(
    value: Any, location: str = "$"
) -> list[tuple[str, Any]]:
    found: list[tuple[str, Any]] = []
    if isinstance(value, dict):
        for key, child in value.items():
            child_location = _format_path(location, key)
            if key == "status_skill_ids":
                found.append((child_location, child))
            else:
                found.extend(
                    _iter_status_skill_arrays(child, child_location)
                )
    elif isinstance(value, list):
        for index, child in enumerate(value):
            found.extend(
                _iter_status_skill_arrays(child, f"{location}[{index}]")
            )
    return found


def _load_payloads_if_needed(
    data_root: Path,
    payloads: dict[Path, Any] | None,
    errors: dict[Path, list[str]],
) -> dict[Path, Any]:
    if payloads is not None:
        return {Path(path).resolve(): payload for path, payload in payloads.items()}
    loaded: dict[Path, Any] = {}
    for path in sorted(data_root.rglob("*.json"), key=lambda item: item.as_posix()):
        try:
            loaded[path.resolve()] = _load_json(path)
        except (OSError, ValueError) as err:
            errors.setdefault(path.resolve(), []).append(
                f"{path.resolve()}: failed to parse JSON: {err}"
            )
    return loaded


def validate_content_files(
    data_dir: str | Path,
    payloads: dict[Path, Any] | None = None,
) -> dict[Path, list[str]]:
    """校验状态技能跨表引用、传奇覆盖批次、星盘/符文配置与容量预算。"""
    data_root = Path(data_dir).resolve()
    errors: dict[Path, list[str]] = {}

    def add_error(path: Path, message: str) -> None:
        errors.setdefault(path.resolve(), []).append(
            f"{path.resolve()}: {message}"
        )

    normalized_payloads = _load_payloads_if_needed(data_root, payloads, errors)
    payload_by_name: dict[str, tuple[Path, Any]] = {}
    for path, payload in normalized_payloads.items():
        if path.parent == data_root or path.name not in payload_by_name:
            payload_by_name[path.name] = (path, payload)

    aux_path, aux_payload = payload_by_name.get(
        "aux_skills.json", (data_root / "aux_skills.json", None)
    )
    aux_skill_ids: set[int] = set()
    if aux_payload is not None:
        raw_aux_entries = (
            aux_payload.get("skills") if isinstance(aux_payload, dict) else aux_payload
        )
        if isinstance(raw_aux_entries, list):
            for index, entry in enumerate(raw_aux_entries):
                if not isinstance(entry, dict) or not _is_integer(entry.get("id")):
                    add_error(
                        aux_path, f"aux skill entry [{index}] must have an integer id"
                    )
                    continue
                aux_skill_ids.add(entry["id"])

    status_path, status_payload = payload_by_name.get(
        "status_skills.json", (data_root / "status_skills.json", None)
    )
    status_ids: set[int] = set()
    aura_child_ids: set[int] = {3008}
    status_entries: list[Any] = []
    if status_payload is not None:
        if isinstance(status_payload, dict):
            raw_entries = status_payload.get("status_skills")
        else:
            raw_entries = None
        if not isinstance(raw_entries, list):
            add_error(status_path, "status_skills table must contain a 'status_skills' array")
        else:
            status_entries = raw_entries
            for index, entry in enumerate(raw_entries):
                if not isinstance(entry, dict):
                    add_error(status_path, f"status_skills[{index}] must be an object")
                    continue
                status_id = entry.get("id")
                if not _is_integer(status_id):
                    add_error(status_path, f"status_skills[{index}].id must be an integer")
                    continue
                status_ids.add(status_id)
                if _is_aura_child_entry(entry):
                    aura_child_ids.add(status_id)
            if len(raw_entries) > MAX_STATUS_TABLE_IDS:
                add_error(
                    status_path,
                    f"status table budget exceeded: {len(raw_entries)} entries > {MAX_STATUS_TABLE_IDS}",
                )

    def validate_status_array(
        path: Path, location: str, value: Any
    ) -> set[int]:
        referenced: set[int] = set()
        if not isinstance(value, list):
            add_error(path, f"{location}: status_skill_ids must be an array")
            return referenced
        if len(value) > MAX_STATUS_INSTANCES:
            add_error(
                path,
                f"{location}: per-source status budget exceeded: "
                f"{len(value)} ids > {MAX_STATUS_INSTANCES}",
            )
        for index, item in enumerate(value):
            item_location = f"{location}[{index}]"
            if not _is_integer(item):
                add_error(path, f"{item_location}: status skill id must be an integer")
                continue
            referenced.add(item)
            if item in aura_child_ids:
                add_error(
                    path,
                    f"{item_location}: direct reference to aura child status skill id {item} is forbidden",
                )
            if item not in status_ids:
                add_error(
                    path,
                    f"{item_location}: status_skill_ids references unknown status skill id {item}",
                )
        return referenced

    # 所有 JSON 表中的 status_skill_ids 都按状态表外键校验，并禁止直接引用光环子状态。
    for path in sorted(normalized_payloads, key=lambda item: item.as_posix()):
        table_references: set[int] = set()
        for location, value in _iter_status_skill_arrays(
            normalized_payloads[path]
        ):
            table_references.update(validate_status_array(path, location, value))
        if len(table_references) > MAX_TABLE_STATUS_REFS:
            add_error(
                path,
                f"table status budget exceeded: {len(table_references)} unique referenced ids > {MAX_TABLE_STATUS_REFS}",
            )

    # 可选的物品授予技能字段：必须是合法拓展主动技能 ID（1000-1999 且存在于技能表）。
    for path in sorted(normalized_payloads, key=lambda item: item.as_posix()):
        for location, value in _iter_key_values(
            normalized_payloads[path], "granted_active_skill_id"
        ):
            if not _is_integer(value):
                add_error(
                    path,
                    f"{location}: granted_active_skill_id must be an integer",
                )
                continue
            if value < 1000 or value > 1999:
                add_error(
                    path,
                    f"{location}: granted_active_skill_id {value} is outside aux skill range 1000-1999",
                )
            elif aux_skill_ids and value not in aux_skill_ids:
                add_error(
                    path,
                    f"{location}: granted_active_skill_id references unknown aux skill id {value}",
                )

    legendary_path, legendary_payload = payload_by_name.get(
        "legendary_affixes.json", (data_root / "legendary_affixes.json", None)
    )
    if legendary_payload is not None:
        if isinstance(legendary_payload, list):
            legendary_entries = legendary_payload
        elif isinstance(legendary_payload, dict):
            legendary_entries = legendary_payload.get("affixes")
        else:
            legendary_entries = None
        if not isinstance(legendary_entries, list):
            add_error(legendary_path, "legendary_affixes table must be an array")
        else:
            if len(legendary_entries) != MAX_LEGENDARY_ENTRIES:
                add_error(
                    legendary_path,
                    f"legendary coverage error: expected {MAX_LEGENDARY_ENTRIES} entries, got {len(legendary_entries)}",
                )
            type_to_entry: dict[int, dict[str, Any]] = {}
            for index, entry in enumerate(legendary_entries):
                if not isinstance(entry, dict):
                    add_error(legendary_path, f"legendary[{index}] must be an object")
                    continue
                legendary_type = entry.get("type")
                if not _is_integer(legendary_type):
                    add_error(legendary_path, f"legendary[{index}].type must be an integer")
                    continue
                if legendary_type in type_to_entry:
                    add_error(
                        legendary_path,
                        f"legendary coverage error: duplicate type {legendary_type}",
                    )
                    continue
                type_to_entry[legendary_type] = entry

                # descriptionTemplate 为可选字段；类型为字符串，占位符白名单受限。
                description = entry.get("descriptionTemplate")
                if description is not None:
                    description_location = (
                        f"legendary[{index}].descriptionTemplate"
                    )
                    if not isinstance(description, str):
                        add_error(
                            legendary_path,
                            f"{description_location} must be a string",
                        )
                    elif not description.strip():
                        add_error(
                            legendary_path,
                            f"{description_location} must not be empty",
                        )
                    else:
                        placeholders = DESCRIPTION_PLACEHOLDER_PATTERN.findall(
                            description
                        )
                        for placeholder in placeholders:
                            if (
                                "${" + placeholder + "}"
                                not in ALLOWED_DESCRIPTION_PLACEHOLDERS
                            ):
                                add_error(
                                    legendary_path,
                                    f"{description_location} contains "
                                    f"unsupported placeholder "
                                    f"${{{placeholder}}}; allowed: "
                                    "${value}, ${tier}",
                                )
                        if description.count("${") != len(placeholders):
                            add_error(
                                legendary_path,
                                f"{description_location} contains an "
                                "unterminated placeholder",
                            )
            expected_types = set(range(1001, 1031)) | set(range(1101, 1121))
            missing_types = sorted(expected_types - set(type_to_entry))
            extra_types = sorted(set(type_to_entry) - expected_types)
            if missing_types:
                add_error(
                    legendary_path,
                    f"legendary coverage error: missing types {missing_types}",
                )
            if extra_types:
                add_error(
                    legendary_path,
                    f"legendary coverage error: unexpected types {extra_types}",
                )

            core_types: set[int] = set()
            for batch_name, (batch_types, expected_count) in LEGENDARY_CORE_BATCHES.items():
                core_types.update(batch_types)
                covered = 0
                for legendary_type in sorted(batch_types):
                    entry = type_to_entry.get(legendary_type)
                    if entry is None:
                        continue
                    ids = entry.get("status_skill_ids")
                    if isinstance(ids, list) and len(ids) > 0:
                        covered += 1
                if covered != expected_count:
                    add_error(
                        legendary_path,
                        f"legendary batch '{batch_name}' total error: "
                        f"expected {expected_count} entries with status_skill_ids, got {covered}",
                    )
            total_with_status = 0
            for legendary_type in expected_types:
                entry = type_to_entry.get(legendary_type)
                if entry is None:
                    continue
                ids = entry.get("status_skill_ids")
                if isinstance(ids, list) and ids:
                    total_with_status += 1
            if total_with_status < MAX_CORE_LEGENDARY_STATUS_ENTRIES:
                add_error(
                    legendary_path,
                    f"legendary core batch coverage error: expected at least "
                    f"{MAX_CORE_LEGENDARY_STATUS_ENTRIES} entries with status_skill_ids "
                    f"(fast 5 + batch1 25 + batch2 8), got {total_with_status}",
                )
            # Batch3 允许暂缺，但仍计入 50 条覆盖；若存在必须仍在合法类型集合内。
            if not LEGENDARY_BATCH3_TYPES.issubset(expected_types):
                add_error(legendary_path, "legendary batch3 type set is invalid")

    talents_path, talents_payload = payload_by_name.get(
        "profession_talents.json", (data_root / "profession_talents.json", None)
    )
    if talents_payload is not None:
        talent_nodes = (
            talents_payload.get("nodes")
            if isinstance(talents_payload, dict)
            else None
        )
        if not isinstance(talent_nodes, list):
            add_error(talents_path, "profession_talents must contain a 'nodes' array")
        else:
            node_by_id: dict[int, dict[str, Any]] = {}
            for index, node in enumerate(talent_nodes):
                if not isinstance(node, dict):
                    add_error(talents_path, f"nodes[{index}] must be an object")
                    continue
                node_id = node.get("id")
                if _is_integer(node_id):
                    node_by_id[node_id] = node
            # Core 节点必须由非空 status_skill_ids 或非空 effects 之一承载能力：
            # 有状态效果者绑定状态技能，被动型 Core 由 effects 实现，允许 status 为空。
            for node_id, node in sorted(node_by_id.items()):
                if node.get("type") != "Core":
                    continue
                ids = node.get("status_skill_ids")
                if ids is not None and not isinstance(ids, list):
                    add_error(
                        talents_path,
                        f"Core node {node_id} status_skill_ids must be an array",
                    )
                    continue
                effects = node.get("effects")
                has_effects = isinstance(effects, list) and len(effects) > 0
                if not ids and not has_effects:
                    add_error(
                        talents_path,
                        f"Core node {node_id} must declare non-empty status_skill_ids "
                        f"or non-empty effects",
                    )
            # 有状态效果的 Core 保留显式状态映射校验。
            for core_id, required_status in CORE_TALENT_REQUIRED_STATUS.items():
                node = node_by_id.get(core_id)
                if node is None:
                    add_error(talents_path, f"Core node {core_id} is missing")
                    continue
                ids = node.get("status_skill_ids")
                if ids is None:
                    add_error(
                        talents_path,
                        f"Core node {core_id} must declare status_skill_ids",
                    )
                    continue
                if not isinstance(ids, list):
                    add_error(
                        talents_path,
                        f"Core node {core_id} status_skill_ids must be an array",
                    )
                    continue
                if required_status not in ids:
                    add_error(
                        talents_path,
                        f"Core node {core_id} status_skill_ids must include {required_status}",
                    )

    for file_name, root_key in (
        ("runes.json", "runes"),
        ("runewords.json", "runewords"),
    ):
        table_path, table_payload = payload_by_name.get(
            file_name, (data_root / file_name, None)
        )
        if table_payload is None:
            continue
        if not isinstance(table_payload, dict) or not isinstance(
            table_payload.get(root_key), list
        ):
            add_error(table_path, f"{file_name} must contain a '{root_key}' array")
            continue
        for index, entry in enumerate(table_payload.get(root_key, [])):
            if not isinstance(entry, dict):
                add_error(table_path, f"{root_key}[{index}] must be an object")
                continue
            if "status_skill_ids" in entry and not isinstance(
                entry.get("status_skill_ids"), list
            ):
                add_error(
                    table_path,
                    f"{root_key}[{index}].status_skill_ids must be an array",
                )

    return errors


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Validate JSON against canonical schema"
    )
    parser.add_argument("--schema", type=Path)
    parser.add_argument("--input", type=Path)
    parser.add_argument(
        "--data-dir",
        type=Path,
        help="Validate skill/content data tables cross-references instead of a schema instance",
    )
    args = parser.parse_args()

    if args.data_dir is not None:
        if args.schema is not None or args.input is not None:
            parser.error("--data-dir cannot be combined with --schema/--input")
        content_errors = validate_content_files(args.data_dir)
        if content_errors:
            print(f"[FAIL] {args.data_dir} skill/content data tables are invalid")
            for file_path in sorted(content_errors, key=lambda item: item.as_posix()):
                for error in content_errors[file_path]:
                    print(f"  - {error}")
            return 1
        print(f"[OK] {args.data_dir} skill/content data tables are valid")
        return 0

    if args.schema is None or args.input is None:
        parser.error("--schema and --input are required unless --data-dir is provided")

    schema = _load_json(args.schema)
    instance = _load_json(args.input)
    if not isinstance(schema, dict):
        print("[FAIL] schema root must be a JSON object")
        return 1

    errors = validate_instance(schema=schema, instance=instance)
    if errors:
        print(f"[FAIL] {args.input} is invalid against {args.schema}")
        for error in errors:
            print(f"  - {error}")
        return 1

    print(f"[OK] {args.input} matches canonical schema {args.schema}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
