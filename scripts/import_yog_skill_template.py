#!/usr/bin/env python3
"""离线抽取 YOG 技能配置表记录、触发器与公共模板闭包。

脚本只读取外部导出的 `tables/` 与 `graphs/` 目录，输出结构化 JSON；
源根目录必须由 `--source-root` 或环境变量 `NMD_YOG_EXTRACT` 提供。
输出内容仅用于离线参考与结构分析，不直接作为正式资产或发布内容。
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Any, Mapping, Sequence


ENV_VAR_NAME = "NMD_YOG_EXTRACT"
TABLE_SUFFIXES = (".txt",)
GRAPH_SUFFIXES = (".bin", ".xml")
OFFLINE_REFERENCE_NOTICE = "仅离线参考，不入正式资产"
_ID_FIELD_NAMES = frozenset({"id", "key", "skillid", "skill_id"})
_MATCH_MODE_KEYWORD = "keyword"
_MATCH_MODE_SKILL_ID = "skill_id"
_TABLE_VERSION_PATTERN = re.compile(r"^(?P<base>.+)\.(?P<version>\d+)$")
_XML_BOM = b"\xef\xbb\xbf"

# 仅依据设计文档 12/10/8 映射表记录原型名到交付形态的参考建议，
# 不包含任何外部受版权保护的文案、数值或素材。
PROTOTYPE_DELIVERY_KIND_MAP: dict[str, str] = {
    "attacHurt": "Nova",
    "fireBallBounce": "Skyfall",
    "reflectArrow": "Projectile",
    "rougeRangedAttack": "Projectile",
    "survivorArrowStrike": "Projectile",
    "survivorChakramMissile": "Boomerang",
    "roguelightingFork": "Chain",
    "roguegodThunder": "Skyfall",
    "survivorBingYu": "GroundField",
    "survivorFirePillar": "Nova",
    "survivorBallLightning": "Orbit",
    "survivorLaser": "Beam",
    "survivorrollBlade": "Orbit",
    "rougeRoundAttack": "Nova",
}


class YogImportError(RuntimeError):
    """源目录结构或 XML 内容无效时抛出的错误。"""


def suggest_delivery_kind(name: str | None) -> str | None:
    """按原型名查询参考交付形态，未知名称返回 None。"""
    if not isinstance(name, str):
        return None
    return PROTOTYPE_DELIVERY_KIND_MAP.get(name.strip())


def resolve_source_root(
    cli_value: str | os.PathLike[str] | None,
    environ: Mapping[str, str] | None = None,
) -> Path:
    """解析源根目录，命令行参数优先于环境变量。"""
    env = os.environ if environ is None else environ
    if cli_value is not None:
        cli_text = str(cli_value).strip()
        if cli_text:
            return Path(cli_text).expanduser()

    env_value = env.get(ENV_VAR_NAME)
    if env_value is not None and env_value.strip():
        return Path(env_value.strip()).expanduser()

    raise ValueError(
        f"source root is not configured: pass --source-root PATH or set {ENV_VAR_NAME}"
    )


def _validate_source_tree(source_root: Path) -> None:
    """确认源根目录下同时存在 tables 与 graphs 子目录。"""
    missing = [
        name
        for name in ("tables", "graphs")
        if not (source_root / name).is_dir()
    ]
    if missing:
        joined = ", ".join(missing)
        raise YogImportError(
            f"source root is missing required director"
            f"{'y' if len(missing) == 1 else 'ies'}: {joined}"
        )


def _read_source_file(path: Path, relative_path: str) -> bytes:
    """读取源文件字节，错误消息只暴露相对路径。"""
    try:
        return path.read_bytes()
    except OSError as exc:
        raise YogImportError(
            f"failed to read {relative_path}: {exc.strerror or type(exc).__name__}"
        ) from exc


def _parse_xml_bytes(data: bytes, relative_path: str) -> ET.Element:
    """解析 XML 字节，兼容 UTF-8 BOM，错误消息只暴露相对路径。"""
    try:
        return ET.fromstring(data)
    except ET.ParseError as exc:
        raise YogImportError(f"malformed XML in {relative_path}: {exc}") from exc


def _parse_xml_file(path: Path, relative_path: str) -> ET.Element:
    """读取并解析单个 XML 文件，错误消息只暴露相对路径。"""
    return _parse_xml_bytes(_read_source_file(path, relative_path), relative_path)


def _list_source_files(directory: Path, suffixes: tuple[str, ...]) -> list[Path]:
    """按文件名排序收集指定后缀的直接子文件。"""
    try:
        entries = list(directory.iterdir())
    except OSError as exc:
        raise YogImportError(
            f"failed to list {directory.name}: {exc.strerror or type(exc).__name__}"
        ) from exc
    files = [
        path
        for path in entries
        if path.is_file() and path.suffix.lower() in suffixes
    ]
    return sorted(files, key=lambda path: path.name)


def _append_field(fields: dict[str, Any], tag: str, text: str) -> None:
    """记录行字段；同名字段重复时按出现顺序聚合为列表。"""
    if tag not in fields:
        fields[tag] = text
    elif isinstance(fields[tag], list):
        fields[tag].append(text)
    else:
        fields[tag] = [fields[tag], text]


def _field_values(value: Any) -> list[str]:
    """把单值或重复字段值统一展开为字符串列表。"""
    if isinstance(value, list):
        return [str(item) for item in value]
    return [str(value)]


def _resolve_row_id(fields: dict[str, Any], attributes: dict[str, str]) -> str | None:
    """从行字段或属性中提取用于输出的行标识。"""
    for source in (fields, attributes):
        for key, value in source.items():
            if key.lower() not in _ID_FIELD_NAMES:
                continue
            for candidate in _field_values(value):
                stripped = candidate.strip()
                if stripped:
                    return stripped
    return None


def _split_table_identity(name: str) -> tuple[str, int | None]:
    """把 `base.version.txt` 拆成逻辑表名与版本号，非版本后缀保持原名。"""
    stem = Path(name).stem
    matched = _TABLE_VERSION_PATTERN.match(stem)
    if matched is None:
        return stem, None
    return matched.group("base"), int(matched.group("version"))


def _select_table_files(
    tables_dir: Path,
) -> tuple[list[Path], list[dict[str, Any]]]:
    """按逻辑表分组，同名多版本时选择字节体积最大的全量版本。"""
    files = _list_source_files(tables_dir, TABLE_SUFFIXES)
    grouped: dict[str, list[tuple[Path, int | None]]] = {}
    for path in files:
        base, version = _split_table_identity(path.name)
        grouped.setdefault(base, []).append((path, version))

    selected_files: list[Path] = []
    selections: list[dict[str, Any]] = []
    for base in sorted(grouped):
        candidates = grouped[base]
        sizes: dict[Path, int] = {}
        for path, _version in candidates:
            try:
                sizes[path] = path.stat().st_size
            except OSError as exc:
                raise YogImportError(
                    f"failed to stat tables/{path.name}: "
                    f"{exc.strerror or type(exc).__name__}"
                ) from exc
        # 先取最大字节体积；体积相同则优先较大版本号，再按文件名稳定决胜。
        selected_path, selected_version = max(
            candidates,
            key=lambda item: (
                sizes[item[0]],
                -1 if item[1] is None else item[1],
                item[0].name,
            ),
        )
        selected_files.append(selected_path)
        if len(candidates) > 1:
            skipped = [
                {"table": path.name, "bytes": sizes[path]}
                for path, _version in sorted(candidates, key=lambda item: item[0].name)
                if path != selected_path
            ]
            selections.append(
                {
                    "base": base,
                    "selected": selected_path.name,
                    "selected_version": selected_version,
                    "selected_bytes": sizes[selected_path],
                    "skipped": skipped,
                }
            )
    selected_files.sort(key=lambda path: path.name)
    return selected_files, selections


def _load_table_records(
    source_root: Path,
) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    """解析 tables/*.txt 下所选版本表的直接子节点（行记录）。"""
    tables_dir = source_root / "tables"
    selected_files, selections = _select_table_files(tables_dir)
    records: list[dict[str, Any]] = []
    for path in selected_files:
        relative_path = f"tables/{path.name}"
        xml_root = _parse_xml_file(path, relative_path)
        for row_index, row in enumerate(list(xml_root)):
            if not isinstance(row.tag, str):
                continue
            fields: dict[str, Any] = {}
            for child in list(row):
                if not isinstance(child.tag, str):
                    continue
                text = "".join(child.itertext()).strip()
                _append_field(fields, child.tag, text)
            attributes = {
                str(key): str(value) for key, value in sorted(row.attrib.items())
            }
            search_parts: list[str] = []
            for value in fields.values():
                search_parts.extend(_field_values(value))
            search_parts.extend(attributes.values())
            identity_tokens: set[str] = set()
            for source in (fields, attributes):
                for key, value in source.items():
                    if key.lower() in _ID_FIELD_NAMES:
                        identity_tokens.update(
                            candidate.strip()
                            for candidate in _field_values(value)
                            if candidate.strip()
                        )
            records.append(
                {
                    "table": path.name,
                    "relative_path": relative_path,
                    "row_index": row_index,
                    "row_id": _resolve_row_id(fields, attributes),
                    "fields": fields,
                    "attributes": attributes,
                    "_search_text": " ".join(search_parts).casefold(),
                    "_identity_tokens": identity_tokens,
                }
            )
    return records, selections


def _extract_use_action_keys(element: ET.Element) -> list[str]:
    """提取元素内部所有非空 use-action key，去重后排序。"""
    keys = {
        (use_action.get("key") or "").strip()
        for use_action in element.iter("use-action")
    }
    keys.discard("")
    return sorted(keys)


def _serialize_definition(value: Any) -> str:
    """把 MessagePack 节点序列化为稳定的文本表示，供检索和输出。"""
    return json.dumps(
        value,
        ensure_ascii=False,
        sort_keys=True,
        separators=(",", ":"),
        default=str,
    )


def _extract_msgpack_use_action_keys(node: Any) -> list[str]:
    """提取 MessagePack 动作树中的 use-action 调用 key。

    真实导出的动作节点以 `[opcode, payload]` 编码，其中公共模板调用形如
    `{"key": "<common-key>", "values": ...}`，据此与普通字段区分。
    """
    keys: set[str] = set()

    def visit(value: Any) -> None:
        if isinstance(value, dict):
            key = value.get("key")
            if isinstance(key, str) and "values" in value:
                stripped = key.strip()
                if stripped:
                    keys.add(stripped)
            for child in value.values():
                visit(child)
        elif isinstance(value, list):
            for child in value:
                visit(child)

    visit(node)
    return sorted(keys)


def _msgpack_attributes(record: Mapping[str, Any], *, excluded: set[str]) -> dict[str, str]:
    """提取标量顶层字段作为输出属性，列表与动作树不放入属性表。"""
    attributes: dict[str, str] = {}
    for field in sorted(record):
        if field in excluded:
            continue
        value = record.get(field)
        if value is None:
            continue
        if isinstance(value, bool):
            attributes[field] = "true" if value else "false"
        elif isinstance(value, (str, int, float)):
            attributes[field] = str(value)
    return attributes


def _parse_msgpack_document(data: bytes, relative_path: str) -> Any:
    """按指南恢复 surrogateescape 编码的 MessagePack 字节并解析。"""
    try:
        import msgpack  # type: ignore[import-not-found]
    except ImportError as exc:
        raise YogImportError(
            f"cannot decode MessagePack in {relative_path}: "
            "install the 'msgpack' Python package"
        ) from exc

    candidates: list[bytes] = []
    try:
        recovered = data.decode("utf-8", errors="surrogatepass").encode(
            "utf-8", errors="surrogateescape"
        )
        candidates.append(recovered)
    except UnicodeError:
        pass
    candidates.append(data)

    last_error: Exception | None = None
    seen: set[bytes] = set()
    for candidate in candidates:
        if candidate in seen:
            continue
        seen.add(candidate)
        try:
            return msgpack.unpackb(
                candidate,
                raw=False,
                strict_map_key=False,
            )
        except Exception as exc:  # msgpack 多种解码异常统一转为导入错误
            last_error = exc
    raise YogImportError(
        f"malformed MessagePack in {relative_path}: "
        f"{type(last_error).__name__}: {last_error}"
    )


def _extract_xml_graph_records(
    xml_root: ET.Element,
    graph_name: str,
    relative_path: str,
) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    """从 XML 规则图中抽取触发器与公共模板记录。"""
    if xml_root.tag != "rule":
        raise YogImportError(
            f"unexpected XML root in {relative_path}: "
            f"expected <rule>, got <{xml_root.tag}>"
        )

    triggers: list[dict[str, Any]] = []
    commons: list[dict[str, Any]] = []
    for trigger_index, trigger in enumerate(xml_root.findall("./triggers/trigger")):
        definition_xml = ET.tostring(trigger, encoding="unicode")
        triggers.append(
            {
                "graph": graph_name,
                "relative_path": relative_path,
                "trigger_index": trigger_index,
                "key": trigger.get("key"),
                "name": trigger.get("name"),
                "attributes": {
                    str(key): str(value)
                    for key, value in sorted(trigger.attrib.items())
                },
                "use_action_keys": _extract_use_action_keys(trigger),
                "definition_xml": definition_xml,
                "_search_text": definition_xml.casefold(),
            }
        )

    for common_index, common in enumerate(xml_root.findall("./commons/common-action")):
        key = (common.get("key") or "").strip()
        name = common.get("name")
        definition_xml = ET.tostring(common, encoding="unicode")
        commons.append(
            {
                "graph": graph_name,
                "relative_path": relative_path,
                "common_index": common_index,
                "key": key,
                "name": name,
                "attributes": {
                    str(key_name): str(value)
                    for key_name, value in sorted(common.attrib.items())
                },
                "use_action_keys": _extract_use_action_keys(common),
                "suggested_delivery_kind": (
                    suggest_delivery_kind(key) or suggest_delivery_kind(name)
                ),
                "definition_xml": definition_xml,
                "_search_text": definition_xml.casefold(),
            }
        )
    return triggers, commons


def _extract_msgpack_graph_records(
    document: Any,
    graph_name: str,
    relative_path: str,
) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    """从真实 YOG MessagePack 规则图对象中抽取同构记录。"""
    if not isinstance(document, dict):
        raise YogImportError(
            f"invalid YOG MessagePack graph in {relative_path}: "
            "root must be a mapping"
        )
    triggers_section = document.get("triggers")
    if not isinstance(triggers_section, dict) or not isinstance(
        triggers_section.get("triggers"), list
    ):
        raise YogImportError(
            f"invalid YOG MessagePack graph in {relative_path}: "
            "missing triggers.triggers list"
        )
    commons_section = document.get("commons")
    if not isinstance(commons_section, dict) or not isinstance(
        commons_section.get("actions"), list
    ):
        raise YogImportError(
            f"invalid YOG MessagePack graph in {relative_path}: "
            "missing commons.actions list"
        )

    triggers: list[dict[str, Any]] = []
    for trigger_index, trigger in enumerate(triggers_section["triggers"]):
        if not isinstance(trigger, dict):
            raise YogImportError(
                f"invalid YOG MessagePack graph in {relative_path}: "
                f"triggers.triggers[{trigger_index}] must be a mapping"
            )
        definition = _serialize_definition(trigger)
        raw_key = trigger.get("key")
        raw_name = trigger.get("name")
        triggers.append(
            {
                "graph": graph_name,
                "relative_path": relative_path,
                "trigger_index": trigger_index,
                "key": None if raw_key is None else str(raw_key),
                "name": None if raw_name is None else str(raw_name),
                "attributes": _msgpack_attributes(trigger, excluded={"actions"}),
                "use_action_keys": _extract_msgpack_use_action_keys(
                    trigger.get("actions")
                ),
                "definition_xml": definition,
                "_search_text": definition.casefold(),
            }
        )

    commons: list[dict[str, Any]] = []
    for common_index, common in enumerate(commons_section["actions"]):
        if not isinstance(common, dict):
            raise YogImportError(
                f"invalid YOG MessagePack graph in {relative_path}: "
                f"commons.actions[{common_index}] must be a mapping"
            )
        definition = _serialize_definition(common)
        raw_key = common.get("key")
        key = "" if raw_key is None else str(raw_key).strip()
        raw_name = common.get("name")
        name = None if raw_name is None else str(raw_name)
        commons.append(
            {
                "graph": graph_name,
                "relative_path": relative_path,
                "common_index": common_index,
                "key": key,
                "name": name,
                "attributes": _msgpack_attributes(
                    common, excluded={"action", "args"}
                ),
                "use_action_keys": _extract_msgpack_use_action_keys(
                    common.get("action")
                ),
                "suggested_delivery_kind": (
                    suggest_delivery_kind(key) or suggest_delivery_kind(name)
                ),
                "definition_xml": definition,
                "_search_text": definition.casefold(),
            }
        )
    return triggers, commons


def _load_graph_records(
    source_root: Path,
) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    """解析 graphs 下的 XML 或 MessagePack 规则图。"""
    graphs_dir = source_root / "graphs"
    triggers: list[dict[str, Any]] = []
    commons: list[dict[str, Any]] = []
    for path in _list_source_files(graphs_dir, GRAPH_SUFFIXES):
        relative_path = f"graphs/{path.name}"
        raw = _read_source_file(path, relative_path)
        probe = raw.lstrip()
        if probe.startswith(_XML_BOM):
            probe = probe[len(_XML_BOM):].lstrip()
        if probe.startswith(b"<"):
            xml_root = _parse_xml_bytes(raw, relative_path)
            file_triggers, file_commons = _extract_xml_graph_records(
                xml_root, path.name, relative_path
            )
        else:
            document = _parse_msgpack_document(raw, relative_path)
            file_triggers, file_commons = _extract_msgpack_graph_records(
                document, path.name, relative_path
            )
        triggers.extend(file_triggers)
        commons.extend(file_commons)
    return triggers, commons


def _matches_element(
    record: dict[str, Any],
    query: str,
    match_mode: str,
    id_pattern: re.Pattern[str] | None,
) -> bool:
    """根据关键字或精确 ID 边界判断图元素是否命中。"""
    if match_mode == _MATCH_MODE_KEYWORD:
        return query.casefold() in record["_search_text"]
    if id_pattern is None:
        return False
    return id_pattern.search(record["definition_xml"]) is not None


def _public_record(record: dict[str, Any]) -> dict[str, Any]:
    """移除内部检索字段，生成可序列化输出记录。"""
    return {key: value for key, value in record.items() if not key.startswith("_")}


def _build_common_registry(
    commons: list[dict[str, Any]],
) -> tuple[dict[str, list[dict[str, Any]]], dict[str, list[str]]]:
    """建立公共模板 key 到定义列表及下游引用列表的索引。"""
    registry: dict[str, list[dict[str, Any]]] = {}
    seen_definitions: set[tuple[str, str]] = set()
    for record in commons:
        key = record["key"]
        if not key:
            continue
        identity = (key, record["relative_path"])
        if identity in seen_definitions:
            continue
        seen_definitions.add(identity)
        registry.setdefault(key, []).append(record)

    uses_by_key: dict[str, list[str]] = {}
    for key, definitions in registry.items():
        definitions.sort(key=lambda item: item["relative_path"])
        used: set[str] = set()
        for definition in definitions:
            used.update(definition["use_action_keys"])
        uses_by_key[key] = sorted(used)
    return registry, uses_by_key


def _canonical_cycle(nodes: list[str]) -> list[str]:
    """把环旋转到字典序最小的表示，保证跨运行输出一致。"""
    if len(nodes) <= 1:
        return list(nodes)
    rotations = [nodes[index:] + nodes[:index] for index in range(len(nodes))]
    return min(rotations)


def _resolve_common_closure(
    seed_keys: set[str],
    registry: dict[str, list[dict[str, Any]]],
    uses_by_key: dict[str, list[str]],
) -> tuple[list[str], list[dict[str, Any]], list[str], list[list[str]]]:
    """从入口 key 递归解析公共模板闭包，并做环检测与未解析记录。"""
    visited: set[str] = set()
    unresolved: set[str] = set()
    cycles: set[tuple[str, ...]] = set()
    stack: list[str] = []
    on_stack: set[str] = set()

    def visit(key: str) -> None:
        if key not in registry:
            unresolved.add(key)
            return
        if key in on_stack:
            start_index = stack.index(key)
            cycles.add(tuple(_canonical_cycle(stack[start_index:])))
            return
        if key in visited:
            return
        visited.add(key)
        stack.append(key)
        on_stack.add(key)
        for child_key in uses_by_key.get(key, []):
            visit(child_key)
        stack.pop()
        on_stack.remove(key)

    for seed in sorted(seed_keys):
        if not seed:
            continue
        visit(seed)

    closure_records: list[dict[str, Any]] = []
    for key in sorted(visited):
        for definition in registry[key]:
            closure_records.append(_public_record(definition))

    return (
        sorted(visited),
        closure_records,
        sorted(unresolved),
        [list(cycle) for cycle in sorted(cycles)],
    )


def extract_skill_closure(
    source_root: str | os.PathLike[str],
    query: str,
    *,
    match_mode: str = _MATCH_MODE_KEYWORD,
) -> dict[str, Any]:
    """抽取与查询匹配的配置表行、触发器与公共模板闭包。

    match_mode 为 "keyword" 时做不区分大小写的子串匹配；
    为 "skill_id" 时按标识字段或 XML 文本中的 ID 边界精确匹配。
    """
    if match_mode not in (_MATCH_MODE_KEYWORD, _MATCH_MODE_SKILL_ID):
        raise ValueError(
            f"unsupported match_mode: {match_mode!r} "
            f"(expected {_MATCH_MODE_KEYWORD!r} or {_MATCH_MODE_SKILL_ID!r})"
        )
    if not isinstance(query, str) or not query.strip():
        raise ValueError("query must be a non-empty string")
    if source_root is None:
        raise ValueError("source_root is required")

    normalized_query = query.strip()
    root_path = Path(source_root).expanduser()
    _validate_source_tree(root_path)

    id_pattern: re.Pattern[str] | None = None
    if match_mode == _MATCH_MODE_SKILL_ID:
        id_pattern = re.compile(
            r"(?<![0-9A-Za-z_])"
            + re.escape(normalized_query)
            + r"(?![0-9A-Za-z_])",
            re.IGNORECASE,
        )

    table_records, table_selections = _load_table_records(root_path)
    matched_tables: list[dict[str, Any]] = []
    for record in table_records:
        if match_mode == _MATCH_MODE_KEYWORD:
            matched = normalized_query.casefold() in record["_search_text"]
        else:
            matched = normalized_query in record["_identity_tokens"]
        if matched:
            matched_tables.append(_public_record(record))
    matched_tables.sort(key=lambda item: (item["relative_path"], item["row_index"]))

    all_triggers, all_commons = _load_graph_records(root_path)
    matched_triggers = [
        record
        for record in all_triggers
        if _matches_element(record, normalized_query, match_mode, id_pattern)
    ]
    matched_triggers.sort(
        key=lambda item: (item["relative_path"], item["trigger_index"])
    )

    registry, uses_by_key = _build_common_registry(all_commons)
    matched_commons = [
        record
        for record in all_commons
        if record["key"]
        and _matches_element(record, normalized_query, match_mode, id_pattern)
    ]
    deduped_matched_commons: list[dict[str, Any]] = []
    seen_matched_identities: set[tuple[str, str]] = set()
    for record in matched_commons:
        identity = (record["key"], record["relative_path"])
        if identity in seen_matched_identities:
            continue
        seen_matched_identities.add(identity)
        deduped_matched_commons.append(_public_record(record))
    deduped_matched_commons.sort(
        key=lambda item: (item["key"], item["relative_path"])
    )

    seed_keys: set[str] = set()
    for record in matched_triggers:
        seed_keys.update(record["use_action_keys"])
    for record in deduped_matched_commons:
        seed_keys.add(record["key"])

    (
        closure_keys,
        closure_records,
        unresolved_keys,
        cycles,
    ) = _resolve_common_closure(seed_keys, registry, uses_by_key)

    suggested_delivery_kinds: dict[str, str] = {}
    for record in deduped_matched_commons + closure_records:
        kind = record.get("suggested_delivery_kind")
        if isinstance(kind, str) and record["key"] not in suggested_delivery_kinds:
            suggested_delivery_kinds[record["key"]] = kind

    return {
        "notice": OFFLINE_REFERENCE_NOTICE,
        "query": {"mode": match_mode, "value": normalized_query},
        "tables": matched_tables,
        "table_selection": table_selections,
        "triggers": matched_triggers,
        "matched_common_actions": deduped_matched_commons,
        "common_action_closure": closure_records,
        "closure_common_action_keys": closure_keys,
        "unresolved_use_action_keys": unresolved_keys,
        "cycles": cycles,
        "suggested_delivery_kinds": suggested_delivery_kinds,
    }


def build_arg_parser() -> argparse.ArgumentParser:
    """构造命令行参数解析器。"""
    parser = argparse.ArgumentParser(
        description=(
            "Extract an offline YOG skill closure from exported tables and rule graphs. "
            "Output is for offline reference only and must not be used as release assets."
        )
    )
    parser.add_argument(
        "--source-root",
        default=None,
        help=f"Exported source directory (overrides {ENV_VAR_NAME}).",
    )
    query_group = parser.add_mutually_exclusive_group(required=True)
    query_group.add_argument(
        "--skill-id",
        default=None,
        help="Exact skill or table row ID to match.",
    )
    query_group.add_argument(
        "--keyword",
        default=None,
        help="Case-insensitive keyword to match.",
    )
    parser.add_argument(
        "--output",
        default=None,
        help="Write UTF-8 JSON to this path instead of stdout.",
    )
    return parser


def _write_stdout_utf8(text: str) -> None:
    """优先以 UTF-8 字节写标准输出，避免控制台代码页改变 JSON 编码。"""
    buffer = getattr(sys.stdout, "buffer", None)
    if buffer is not None:
        buffer.write(text.encode("utf-8"))
        buffer.flush()
    else:
        sys.stdout.write(text)
        sys.stdout.flush()


def main(argv: Sequence[str] | None = None) -> int:
    """命令行入口，返回进程退出码。"""
    parser = build_arg_parser()
    try:
        args = parser.parse_args(argv)
        if args.skill_id is not None:
            query = args.skill_id
            match_mode = _MATCH_MODE_SKILL_ID
        else:
            query = args.keyword
            match_mode = _MATCH_MODE_KEYWORD
        if query is None or not query.strip():
            parser.error("query value must not be empty")

        try:
            source_root = resolve_source_root(args.source_root, os.environ)
        except ValueError as exc:
            parser.error(str(exc))

        try:
            payload = extract_skill_closure(
                source_root, query, match_mode=match_mode
            )
        except (YogImportError, ValueError, OSError) as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 1

        output_text = (
            json.dumps(payload, ensure_ascii=False, indent=2, sort_keys=True) + "\n"
        )
        if args.output:
            output_path = Path(args.output)
            try:
                if not output_path.parent.exists():
                    output_path.parent.mkdir(parents=True, exist_ok=True)
                with output_path.open("w", encoding="utf-8", newline="\n") as handle:
                    handle.write(output_text)
            except OSError as exc:
                print(
                    "error: failed to write output file: "
                    f"{exc.strerror or type(exc).__name__}",
                    file=sys.stderr,
                )
                return 1
        else:
            _write_stdout_utf8(output_text)
        return 0
    except SystemExit as exc:
        return int(exc.code) if isinstance(exc.code, int) else 2


if __name__ == "__main__":
    raise SystemExit(main())
