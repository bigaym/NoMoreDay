#!/usr/bin/env python3
"""检查模块边界账本与 Schema 3.0 的代码/CMake 架构约束。

旧的四类候选根反向依赖策略继续按账本校验；Schema 3.0 另外解析
src 下的 CMake 目标归属与 target_link_libraries 传递闭包，检查未声明
的跨目标 include，并硬性检查五层模块、Engine DAG 与叶节点规则。
"""

from __future__ import annotations

import argparse
import glob
import json
import posixpath
import re
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Iterator


SCHEMA_VERSION = "3.0"


@dataclass(frozen=True)
class CandidatePolicy:
    """One declarative scanning policy for a candidate root or the PCH."""

    path: str
    candidate_target: str
    candidate_layer: str
    current_owner: str
    forbidden_include_prefixes: tuple[str, ...]

    def scope_dict(self) -> dict[str, object]:
        """Return the ledger scope representation of this policy."""
        return {
            "path": self.path,
            "candidate_target": self.candidate_target,
            "candidate_layer": self.candidate_layer,
            "forbidden_include_prefixes": list(self.forbidden_include_prefixes),
        }


EXPECTED_CANDIDATE_ROOTS = (
    CandidatePolicy(
        "src/core", "NoMoreDayCore", "Core", "core_layer",
        ("engine/", "game/", "app/"),
    ),
    CandidatePolicy(
        "src/engine", "NoMoreDayEngine", "Engine", "engine_layer",
        ("game/", "app/"),
    ),
    CandidatePolicy(
        "src/game/systems/world", "NoMoreDayGameWorld", "World", "world_subsystem",
        ("app/", "game/application/persistence/", "application/persistence/"),
    ),
    CandidatePolicy(
        "src/game", "NoMoreDayGame", "Game", "game_layer",
        ("app/",),
    ),
)
EXPECTED_PCH_FILES = (
    CandidatePolicy(
        "src/pch.hpp", "EngineOwnedPch", "Engine-owned PCH",
        "engine_owned_pch", ("game/", "app/"),
    ),
)
# First-party header prefixes; anything else is treated as an external header.
PROJECT_INCLUDE_PREFIXES = ("app/", "core/", "engine/", "game/")
FUTURE_OWNER_LAYERS = {"Game", "App"}
ENTRY_FIELDS = {
    "id",
    "source",
    "line",
    "include_path",
    "candidate_target",
    "candidate_layer",
    "current_owner",
    "forbidden_include_prefixes",
    "future_owner_layer",
    "disposition",
    "milestone",
}
DISPOSITIONS = {
    "move_to_game",
    "move_to_app",
    "split_engine_primitive_and_game_adapter",
    "complete_dto_contract",
    "remove_from_lower_pch",
    "remove_dead_code",
}
MILESTONES = {f"MS-{index}" for index in range(9)}
SOURCE_EXTENSIONS = {
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx",
    ".inl", ".ipp",
}
# The C preprocessor permits whitespace between '#' and the directive name and
# between the directive name and the header token (e.g. `# include <app/x.hpp>`
# or `#\tinclude\t"app/x.hpp"`), so both are matched.
INCLUDE_PATTERN = re.compile(r'^\s*#\s*include\s+(?:"([^"]+)"|<([^>]+)>)')

# Schema 3.0 的 Game 五层目标编号；编号越大越靠上层，低层不得链接高层。
GAME_TARGET_LAYERS: dict[str, int] = {
    "NoMoreDayGameContractsCore": 0,
    "NoMoreDayGameData": 0,
    "NoMoreDayGameUtils": 0,
    "NoMoreDayGamePhysics": 0,
    "NoMoreDayGameUiShared": 0,
    "NoMoreDayGameStats": 0,
    "NoMoreDayGameContracts": 1,
    "NoMoreDayGameModifier": 2,
    "NoMoreDayGameItem": 2,
    "NoMoreDayGameWorld": 2,
    "NoMoreDayGameAi": 2,
    "NoMoreDayGameVfx": 2,
    "NoMoreDayGameSkill": 2,
    "SkillBehaviors": 2,
    "NoMoreDayGameCombat": 2,
    "NoMoreDayGameNemesis": 2,
    "NoMoreDayGamePersistence": 3,
    "NoMoreDayGameScene": 3,
    "NoMoreDayGameRender": 3,
    "NoMoreDayGameUi": 3,
    "NoMoreDayGameInput": 3,
    "NoMoreDayGameServices": 3,
    "NoMoreDayGameStates": 4,
}

ENGINE_TARGET_LAYERS: dict[str, str] = {
    "NoMoreDayEngineRenderCore": "render_core",
    "NoMoreDayEngineResource": "resource",
    "NoMoreDayEnginePasses": "passes",
    "NoMoreDayEngineSystems": "systems",
    "NoMoreDayEngineVfx": "vfx",
}
ENGINE_RANK = {"render_core": 0, "resource": 1, "passes": 2, "systems": 3}
# 聚合目标不拥有具体源文件；它们只是 CMake 可见性入口。
AGGREGATE_OWNERS = {"NoMoreDayGame", "NoMoreDayEngine"}
# foundation/contracts 没有独立 CMakeLists，手工映射到 L0 契约接口目标。
MANUAL_DIRECTORY_OWNERS = {
    "src/game/foundation/contracts": "NoMoreDayGameContractsCore",
    # validation 头文件由 Systems 的 validation 源使用，避免回退到 RenderCore。
    "src/engine/render/validation": "NoMoreDayEngineSystems",
}


def _casefolded_startswith(value: str, prefixes: tuple[str, ...]) -> bool:
    """Return whether value starts with any prefix, compared case-insensitively.

    Windows include paths are case-insensitive, so the project-prefix policy
    judgment is made on the casefolded spelling.  Callers preserve the
    original include_path spelling for ledger evidence.
    """
    folded = value.casefold()
    return any(folded.startswith(prefix.casefold()) for prefix in prefixes)


class BoundaryInputError(ValueError):
    """Raised when the ledger or its scan configuration is malformed."""


@dataclass(frozen=True)
class ObservedInclude:
    """One directly observed project include that violates a candidate policy."""

    source: str
    line: int
    include_path: str
    candidate_target: str
    candidate_layer: str
    current_owner: str
    forbidden_include_prefixes: tuple[str, ...]

    @property
    def evidence_key(self) -> tuple[str, int, str]:
        """Return the mechanically stable source/line/include key."""
        return self.source, self.line, self.include_path


@dataclass
class CmakeTarget:
    """CMake 目标及其声明可见性所需的链接闭包。"""

    name: str
    directory: str
    kind: str = ""
    defined: bool = False
    sources: set[str] = field(default_factory=set)
    all_links: set[str] = field(default_factory=set)
    public_links: set[str] = field(default_factory=set)


@dataclass
class CmakeModel:
    """仓库 CMake 的源文件归属与目标链接模型。"""

    targets: dict[str, CmakeTarget]
    explicit_owners: dict[str, str]
    directory_owners: list[tuple[str, str]]

    def owner_for(self, source_rel: str) -> str | None:
        """返回源文件归属目标；未归属到具体目标时返回 None。"""
        if source_rel in self.explicit_owners:
            return self.explicit_owners[source_rel]
        folded = source_rel.casefold()
        best_prefix = ""
        best_owner: str | None = None
        for prefix, owner in self.directory_owners:
            prefix_folded = prefix.casefold()
            if (
                folded == prefix_folded
                or folded.startswith(f"{prefix_folded}/")
            ) and len(prefix) > len(best_prefix):
                best_prefix = prefix
                best_owner = owner
        return best_owner

    def visible_targets(self, target_name: str) -> set[str]:
        """返回目标编译/链接可见的其他目标集合。"""
        target = self.targets.get(target_name)
        if target is None:
            return set()
        visible: set[str] = set()
        for dependency in target.all_links:
            if dependency not in self.targets:
                continue
            if dependency not in visible:
                visible.add(dependency)
                visible.update(self._public_closure(dependency, set()))
        return visible

    def _public_closure(self, name: str, seen: set[str]) -> set[str]:
        target = self.targets.get(name)
        if target is None:
            return set()
        result: set[str] = set()
        for dependency in target.public_links:
            if dependency not in self.targets or dependency in seen:
                continue
            seen.add(dependency)
            result.add(dependency)
            result.update(self._public_closure(dependency, seen))
        return result


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    """Parse command-line options.

    Returns:
        Parsed command-line arguments.
    """
    parser = argparse.ArgumentParser(
        description=(
            "Check direct project includes against the per-root "
            "module-boundary ledger and Schema 3.0 architecture rules"
        )
    )
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parents[1],
        help="Repository root path",
    )
    parser.add_argument(
        "--ledger",
        type=Path,
        default=Path(
            "docs/reports/modular-split-exe-lib-dll/ms-0/"
            "reverse-dependency-ledger.json"
        ),
        help="Ledger path relative to --repo-root",
    )
    return parser.parse_args(argv)


def _as_non_empty_string(value: Any, field_name: str) -> str:
    if not isinstance(value, str) or not value:
        raise BoundaryInputError(f"{field_name} must be a non-empty string")
    return value


def _resolve_relative(repo_root: Path, value: str, field_name: str) -> Path:
    relative = Path(value)
    if relative.is_absolute() or ".." in relative.parts:
        raise BoundaryInputError(
            f"{field_name} must be repository-relative: {value}"
        )
    resolved = (repo_root / relative).resolve()
    try:
        resolved.relative_to(repo_root.resolve())
    except ValueError as exc:
        raise BoundaryInputError(
            f"{field_name} escapes repository root: {value}"
        ) from exc
    return resolved


def load_ledger(ledger_path: Path) -> dict[str, Any]:
    """Load and structurally validate the JSON ledger.

    Args:
        ledger_path: Path to the ledger JSON file.

    Returns:
        The validated ledger object.

    Raises:
        BoundaryInputError: If the file is missing, invalid JSON, or malformed.
    """
    if not ledger_path.is_file():
        raise BoundaryInputError(f"ledger not found: {ledger_path}")
    try:
        loaded = json.loads(ledger_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise BoundaryInputError(
            f"cannot read ledger {ledger_path}: {exc}"
        ) from exc
    if not isinstance(loaded, dict):
        raise BoundaryInputError("ledger root must be a JSON object")
    if loaded.get("schema_version") != SCHEMA_VERSION:
        raise BoundaryInputError(
            f"unsupported schema_version: {loaded.get('schema_version')!r}"
        )

    scope = loaded.get("scope")
    if not isinstance(scope, dict):
        raise BoundaryInputError("ledger scope must be a JSON object")
    if set(scope) != {"candidate_roots", "pch_files"}:
        raise BoundaryInputError(
            "ledger scope must contain exactly candidate_roots and pch_files"
        )
    roots = scope.get("candidate_roots")
    pch_files = scope.get("pch_files")
    expected_roots = [policy.scope_dict() for policy in EXPECTED_CANDIDATE_ROOTS]
    expected_pch = [policy.scope_dict() for policy in EXPECTED_PCH_FILES]
    if roots != expected_roots:
        raise BoundaryInputError(
            "scope.candidate_roots do not match checker policy"
        )
    if pch_files != expected_pch:
        raise BoundaryInputError("scope.pch_files do not match checker policy")

    entries = loaded.get("entries")
    if not isinstance(entries, list):
        raise BoundaryInputError("ledger entries must be a list")
    seen_ids: set[str] = set()
    seen_keys: set[tuple[str, int, str]] = set()
    for index, entry in enumerate(entries):
        if not isinstance(entry, dict):
            raise BoundaryInputError(f"entries[{index}] must be an object")
        missing = ENTRY_FIELDS - set(entry)
        extra = set(entry) - ENTRY_FIELDS
        if missing or extra:
            raise BoundaryInputError(
                f"entries[{index}] fields invalid; missing={sorted(missing)}, "
                f"extra={sorted(extra)}"
            )
        entry_id = _as_non_empty_string(entry["id"], f"entries[{index}].id")
        source = _as_non_empty_string(
            entry["source"], f"entries[{index}].source"
        )
        include_path = _as_non_empty_string(
            entry["include_path"], f"entries[{index}].include_path"
        )
        if entry_id in seen_ids:
            raise BoundaryInputError(f"duplicate entry id: {entry_id}")
        seen_ids.add(entry_id)
        # bool is a subclass of int in Python, so reject it explicitly to
        # keep JSON `line` strictly an integer (never true/false).
        if (
            isinstance(entry["line"], bool)
            or not isinstance(entry["line"], int)
            or entry["line"] < 1
        ):
            raise BoundaryInputError(
                f"entries[{index}].line must be a positive integer"
            )
        key = (source, entry["line"], include_path)
        if key in seen_keys:
            raise BoundaryInputError(f"duplicate evidence key: {key}")
        seen_keys.add(key)
        if entry_id != f"{source}:{entry['line']}:{include_path}":
            raise BoundaryInputError(
                f"entries[{index}].id does not match evidence key"
            )
        for field_name in (
            "candidate_target", "candidate_layer", "current_owner",
            "future_owner_layer", "disposition", "milestone",
        ):
            _as_non_empty_string(
                entry[field_name], f"entries[{index}].{field_name}"
            )
        policy = _candidate_for_source(source)
        if policy is None:
            raise BoundaryInputError(
                f"entries[{index}].source is outside checker policy: {source}"
            )
        for field_name, expected_value in zip(
            ("candidate_target", "candidate_layer", "current_owner"),
            (
                policy.candidate_target,
                policy.candidate_layer,
                policy.current_owner,
            ),
        ):
            if entry[field_name] != expected_value:
                raise BoundaryInputError(
                    f"entries[{index}].{field_name} must be {expected_value!r}"
                )
        prefixes = entry["forbidden_include_prefixes"]
        if prefixes != list(policy.forbidden_include_prefixes):
            raise BoundaryInputError(
                f"entries[{index}].forbidden_include_prefixes must match "
                f"candidate policy: "
                f"{list(policy.forbidden_include_prefixes)!r}"
            )
        if entry["future_owner_layer"] not in FUTURE_OWNER_LAYERS:
            raise BoundaryInputError(
                f"entries[{index}].future_owner_layer must be Game or App"
            )
        if entry["disposition"] not in DISPOSITIONS:
            raise BoundaryInputError(
                f"entries[{index}].disposition is not permitted: "
                f"{entry['disposition']!r}"
            )
        if entry["milestone"] not in MILESTONES:
            raise BoundaryInputError(
                f"entries[{index}].milestone is not one of MS-0..MS-8"
            )
    return loaded


def _candidate_for_source(source: str) -> CandidatePolicy | None:
    for policy in EXPECTED_PCH_FILES:
        if source == policy.path:
            return policy
    for policy in EXPECTED_CANDIDATE_ROOTS:
        if source == policy.path or source.startswith(f"{policy.path}/"):
            return policy
    return None


def _read_source_includes(source_path: Path) -> Iterator[tuple[int, str]]:
    try:
        lines = source_path.read_text(encoding="utf-8-sig").splitlines()
    except (OSError, UnicodeError) as exc:
        raise BoundaryInputError(
            f"cannot read candidate source {source_path}: {exc}"
        ) from exc
    for line_number, line in enumerate(lines, start=1):
        match = INCLUDE_PATTERN.match(line)
        if match:
            yield line_number, match.group(1) or match.group(2)


def scan_sources(repo_root: Path) -> list[ObservedInclude]:
    """Scan configured roots and PCH files for direct project includes.

    Args:
        repo_root: Repository root to scan.

    Returns:
        Sorted observed reverse includes.

    Raises:
        BoundaryInputError: If a configured source root or PCH is missing.
    """
    source_paths: set[Path] = set()
    for policy in EXPECTED_CANDIDATE_ROOTS:
        root_path = _resolve_relative(
            repo_root, policy.path, "checker candidate root"
        )
        if not root_path.is_dir():
            raise BoundaryInputError(
                f"candidate source root not found: {root_path}"
            )
        source_paths.update(
            path for path in root_path.rglob("*")
            if path.is_file() and path.suffix.lower() in SOURCE_EXTENSIONS
        )
    for policy in EXPECTED_PCH_FILES:
        pch_path = _resolve_relative(repo_root, policy.path, "checker PCH")
        if not pch_path.is_file():
            raise BoundaryInputError(f"candidate PCH not found: {pch_path}")
        source_paths.add(pch_path)

    observed: list[ObservedInclude] = []
    for source_path in sorted(source_paths):
        source = source_path.relative_to(repo_root).as_posix()
        policy = _candidate_for_source(source)
        if policy is None:
            raise BoundaryInputError(
                f"scanned source is outside configured scope: {source}"
            )
        for line_number, include_path in _read_source_includes(source_path):
            # Policy judgments are case-insensitive (Windows paths); the raw
            # include_path spelling is retained as ledger evidence below.
            if not _casefolded_startswith(
                include_path, PROJECT_INCLUDE_PREFIXES
            ):
                continue
            if _casefolded_startswith(
                include_path, policy.forbidden_include_prefixes
            ):
                observed.append(
                    ObservedInclude(
                        source, line_number, include_path,
                        policy.candidate_target, policy.candidate_layer,
                        policy.current_owner, policy.forbidden_include_prefixes,
                    )
                )
    return sorted(observed, key=lambda item: item.evidence_key)


def compare_ledger(
    observed: list[ObservedInclude], ledger: dict[str, Any]
) -> list[str]:
    """Return unregistered, stale, or target-mismatched ledger evidence."""
    errors: list[str] = []
    observed_by_key = {item.evidence_key: item for item in observed}
    entries = ledger["entries"]
    entries_by_key = {
        (entry["source"], entry["line"], entry["include_path"]): entry
        for entry in entries
    }
    for key, item in observed_by_key.items():
        entry = entries_by_key.get(key)
        if entry is None:
            errors.append(
                "untracked reverse dependency: "
                f"{item.source}:{item.line} includes \"{item.include_path}\""
            )
            continue
        expected = {
            "candidate_target": item.candidate_target,
            "candidate_layer": item.candidate_layer,
            "current_owner": item.current_owner,
            "forbidden_include_prefixes": list(item.forbidden_include_prefixes),
        }
        for field_name, expected_value in expected.items():
            if entry[field_name] != expected_value:
                errors.append(
                    f"target metadata mismatch at {item.source}:{item.line}: "
                    f"{field_name}={entry[field_name]!r}, "
                    f"expected={expected_value!r}"
                )
    for key, entry in entries_by_key.items():
        if key not in observed_by_key:
            errors.append(
                "stale ledger entry: "
                f"{entry['source']}:{entry['line']} includes "
                f"\"{entry['include_path']}\""
            )
    return errors


# ---------------------------------------------------------------------------
# Schema 3.0：CMake 目标模型
# ---------------------------------------------------------------------------

def _strip_cmake_comments(text: str) -> str:
    """移除 CMake 行注释，保留引号内内容。"""
    result_lines: list[str] = []
    for line in text.splitlines():
        quote: str | None = None
        escaped = False
        cut: int | None = None
        for index, char in enumerate(line):
            if escaped:
                escaped = False
                continue
            if char == "\\" and quote is not None:
                escaped = True
                continue
            if quote is not None:
                if char == quote:
                    quote = None
                continue
            if char in ('"', "'"):
                quote = char
            elif char == "#":
                cut = index
                break
        result_lines.append(line if cut is None else line[:cut])
    return "\n".join(result_lines)


def _iter_cmake_commands(text: str) -> Iterator[tuple[str, str]]:
    """按括号配对提取 CMake 命令及参数文本。"""
    command_pattern = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)\s*\(")
    position = 0
    while True:
        match = command_pattern.search(text, position)
        if match is None:
            return
        name = match.group(1).lower()
        index = match.end()
        depth = 1
        quote: str | None = None
        escaped = False
        while index < len(text) and depth > 0:
            char = text[index]
            if escaped:
                escaped = False
            elif char == "\\" and quote is not None:
                escaped = True
            elif quote is not None:
                if char == quote:
                    quote = None
            elif char in ('"', "'"):
                quote = char
            elif char == "(":
                depth += 1
            elif char == ")":
                depth -= 1
            index += 1
        if depth != 0:
            return
        yield name, text[match.end():index - 1]
        position = index


def _tokenize_cmake_arguments(text: str) -> list[str]:
    tokens = re.findall(r'"(?:[^"\\]|\\.)*"|\'[^\']*\'|\S+', text)
    cleaned: list[str] = []
    for token in tokens:
        if len(token) >= 2 and token[0] == token[-1] and token[0] in ('"', "'"):
            token = token[1:-1]
        if token:
            cleaned.append(token)
    return cleaned


def _expand_cmake_text(
    text: str,
    repo_root: Path,
    cmake_dir: Path,
    variables: dict[str, str],
) -> str:
    builtins = {
        "CMAKE_SOURCE_DIR": str(repo_root.resolve()),
        "PROJECT_SOURCE_DIR": str(repo_root.resolve()),
        "CMAKE_CURRENT_SOURCE_DIR": str(cmake_dir.resolve()),
        "CMAKE_CURRENT_LIST_DIR": str(cmake_dir.resolve()),
    }

    def replace(match: re.Match[str]) -> str:
        name = match.group(1)
        if name in builtins:
            return builtins[name]
        return variables.get(name, match.group(0))

    previous = None
    result = text
    for _ in range(8):
        if result == previous:
            break
        previous = result
        result = re.sub(r"\$\{([A-Za-z0-9_]+)\}", replace, result)
    return result


def _glob_paths(
    repo_root: Path, cmake_dir: Path, pattern: str, recursive: bool
) -> list[str]:
    candidate = Path(pattern)
    if not candidate.is_absolute():
        candidate = cmake_dir / candidate
    pattern_text = candidate.resolve().as_posix()
    if recursive and "/" in pattern_text:
        base, leaf = pattern_text.rsplit("/", 1)
        matches = glob.glob(f"{base}/**/{leaf}", recursive=True)
    else:
        matches = glob.glob(pattern_text, recursive=recursive)
    resolved: list[str] = []
    for match in sorted(set(matches)):
        match_path = Path(match)
        if not match_path.is_file():
            continue
        try:
            resolved.append(
                match_path.resolve().relative_to(repo_root.resolve()).as_posix()
            )
        except ValueError:
            continue
    return resolved


def _resolve_cmake_sources(
    repo_root: Path, cmake_dir: Path, token: str
) -> list[str]:
    if not token or "$" in token or "::" in token:
        return []
    if any(char in token for char in "*?["):
        return _glob_paths(repo_root, cmake_dir, token, recursive=False)
    candidate = Path(token)
    if not candidate.is_absolute():
        candidate = cmake_dir / candidate
    try:
        resolved = candidate.resolve()
        if not resolved.is_file():
            return []
        return [resolved.relative_to(repo_root.resolve()).as_posix()]
    except (OSError, ValueError):
        return []


def parse_cmake_model(repo_root: Path) -> CmakeModel:
    """解析仓库内的 CMake 目标、源归属和链接声明。"""
    repo_root = repo_root.resolve()
    cmake_files: list[Path] = []
    root_cmake = repo_root / "CMakeLists.txt"
    if root_cmake.is_file():
        cmake_files.append(root_cmake)
    src_root = repo_root / "src"
    if src_root.is_dir():
        cmake_files.extend(sorted(src_root.rglob("CMakeLists.txt")))

    targets: dict[str, CmakeTarget] = {}
    explicit_owners: dict[str, str] = {}
    variables: dict[str, str] = {}

    def ensure_target(name: str, directory: str) -> CmakeTarget:
        target = targets.get(name)
        if target is None:
            target = CmakeTarget(name=name, directory=directory)
            targets[name] = target
        return target

    for cmake_file in cmake_files:
        try:
            text = cmake_file.read_text(encoding="utf-8-sig")
        except (OSError, UnicodeError):
            continue
        cmake_dir = cmake_file.parent
        directory = cmake_dir.resolve().relative_to(repo_root).as_posix()
        if directory == ".":
            directory = ""
        for command, raw_arguments in _iter_cmake_commands(
            _strip_cmake_comments(text)
        ):
            expanded = _expand_cmake_text(
                raw_arguments, repo_root, cmake_dir, variables
            )
            tokens = _tokenize_cmake_arguments(expanded)
            if not tokens:
                continue
            if command == "set" and len(tokens) >= 2:
                variables[tokens[0]] = " ".join(tokens[1:])
                continue
            if command == "file" and len(tokens) >= 2:
                mode = tokens[0].upper()
                if mode in ("GLOB", "GLOB_RECURSE"):
                    variable_name = tokens[1]
                    patterns = [
                        item for item in tokens[2:]
                        if item not in ("CONFIGURE_DEPENDS", "RELATIVE")
                    ]
                    found: list[str] = []
                    for pattern in patterns:
                        found.extend(
                            _glob_paths(
                                repo_root, cmake_dir, pattern,
                                recursive=(mode == "GLOB_RECURSE"),
                            )
                        )
                    variables[variable_name] = " ".join(sorted(set(found)))
                continue
            if command in ("add_library", "add_executable"):
                target_name = tokens[0]
                rest = tokens[1:]
                kind_tokens = {
                    "STATIC", "SHARED", "MODULE", "OBJECT", "INTERFACE",
                    "ALIAS", "IMPORTED", "GLOBAL", "WIN32", "MACOSX_BUNDLE",
                    "EXCLUDE_FROM_ALL",
                }
                if any(item in ("ALIAS", "IMPORTED") for item in rest[:3]):
                    continue
                target = ensure_target(target_name, directory)
                target.defined = True
                target.kind = (
                    "executable" if command == "add_executable"
                    else (rest[0] if rest and rest[0] in kind_tokens else "")
                )
                for token in rest:
                    if token in kind_tokens or token.startswith("$"):
                        continue
                    for source in _resolve_cmake_sources(
                        repo_root, cmake_dir, token
                    ):
                        target.sources.add(source)
                        explicit_owners.setdefault(source, target_name)
                continue
            if command == "target_link_libraries" and len(tokens) >= 2:
                target = ensure_target(tokens[0], directory)
                mode = "PUBLIC"
                for token in tokens[1:]:
                    upper = token.upper()
                    if upper in ("PUBLIC", "PRIVATE", "INTERFACE"):
                        mode = upper
                        continue
                    if upper in ("LINK_PUBLIC", "LINK_PRIVATE"):
                        mode = "PUBLIC" if upper == "LINK_PUBLIC" else "PRIVATE"
                        continue
                    if upper in ("DEBUG", "OPTIMIZED", "GENERAL"):
                        continue
                    if not token or "$" in token or token in ("ra", "gl"):
                        continue
                    if token.startswith("$<"):
                        continue
                    target.all_links.add(token)
                    if mode in ("PUBLIC", "INTERFACE"):
                        target.public_links.add(token)
                continue

    # render 根目录同时存放 RenderCore 与 Systems 的头文件；按同名 .cpp
    # 的显式归属补齐头文件归属，再交给目录前缀回退。
    header_suffixes = {".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp"}
    source_suffixes = {".c", ".cc", ".cpp", ".cxx"}
    for target in targets.values():
        if not target.defined:
            continue
        for source_rel in sorted(target.sources):
            source_path = repo_root / source_rel
            if source_path.suffix.lower() not in source_suffixes:
                continue
            for header_suffix in sorted(header_suffixes):
                header_rel = source_path.with_suffix(header_suffix).relative_to(
                    repo_root
                ).as_posix()
                if (repo_root / header_rel).is_file():
                    explicit_owners.setdefault(header_rel, target.name)

    directory_map: dict[str, set[str]] = {}
    for prefix, owner in MANUAL_DIRECTORY_OWNERS.items():
        directory_map.setdefault(prefix, set()).add(owner)
    for target in targets.values():
        if (
            target.defined
            and target.directory.startswith("src/")
            and target.kind != "INTERFACE"
            and target.name not in AGGREGATE_OWNERS
        ):
            directory_map.setdefault(target.directory, set()).add(target.name)
    directory_owners: list[tuple[str, str]] = []
    for prefix, owners in directory_map.items():
        if len(owners) == 1:
            directory_owners.append((prefix, next(iter(owners))))
    directory_owners.sort(key=lambda item: len(item[0]), reverse=True)
    return CmakeModel(
        targets=targets,
        explicit_owners=explicit_owners,
        directory_owners=directory_owners,
    )


def _all_source_paths(repo_root: Path) -> list[str]:
    src_root = repo_root / "src"
    if not src_root.is_dir():
        return []
    return sorted(
        path.relative_to(repo_root).as_posix()
        for path in src_root.rglob("*")
        if path.is_file() and path.suffix.lower() in SOURCE_EXTENSIONS
    )


def _build_lower_file_map(repo_root: Path) -> dict[str, str]:
    src_root = repo_root / "src"
    if not src_root.is_dir():
        return {}
    return {
        path.relative_to(repo_root).as_posix().casefold():
            path.relative_to(repo_root).as_posix()
        for path in src_root.rglob("*")
        if path.is_file()
    }


def _resolve_include(
    source_rel: str,
    include_path: str,
    files_lower: dict[str, str],
) -> str | None:
    raw = include_path.replace("\\", "/")
    if raw.startswith("/") or re.match(r"^[A-Za-z]:/", raw):
        return None
    candidates: list[str] = []
    if raw.startswith(("../", "./")):
        candidates.append(
            posixpath.normpath(posixpath.join(posixpath.dirname(source_rel), raw))
        )
    candidates.append(posixpath.normpath(f"src/{raw}"))
    candidates.append(posixpath.normpath(f"src/game/{raw}"))
    candidates.append(
        posixpath.normpath(posixpath.join(posixpath.dirname(source_rel), raw))
    )
    if raw.startswith("src/"):
        candidates.insert(0, posixpath.normpath(raw))
    for candidate in candidates:
        if candidate.startswith("../") or candidate.startswith("/"):
            continue
        actual = files_lower.get(candidate.casefold())
        if actual is not None:
            return actual
    return None


def _inferred_src_rel(source_rel: str, include_path: str) -> str | None:
    raw = include_path.replace("\\", "/")
    if raw.startswith(("../", "./")):
        normalized = posixpath.normpath(
            posixpath.join(posixpath.dirname(source_rel), raw)
        )
        return normalized if normalized.startswith("src/") else None
    if raw.startswith("src/"):
        return posixpath.normpath(raw)
    if raw.startswith(("app/", "core/", "engine/", "game/")):
        return posixpath.normpath(f"src/{raw}")
    if raw.startswith(("foundation/", "systems/", "components/")):
        return posixpath.normpath(f"src/game/{raw}")
    return None


def _engine_layer_for(
    rel_path: str, target_name: str | None, model: CmakeModel
) -> str | None:
    if target_name in ENGINE_TARGET_LAYERS:
        return ENGINE_TARGET_LAYERS[target_name]
    folded = rel_path.casefold()
    if folded.startswith("src/engine/render/passes/"):
        return "passes"
    if folded.startswith("src/engine/render/systems/"):
        return "systems"
    if folded.startswith("src/engine/resource/"):
        return "resource"
    if folded.startswith("src/engine/vfx/"):
        return "vfx"
    if folded.startswith("src/engine/render/"):
        return "render_core"
    owner = model.owner_for(rel_path)
    return ENGINE_TARGET_LAYERS.get(owner) if owner else None


def analyze_architecture(
    repo_root: Path,
    source_rel_paths: list[str],
    files_lower: dict[str, str],
    model: CmakeModel,
) -> tuple[list[str], list[str]]:
    """返回 (未声明跨目标 include 错误, 架构规则错误)。"""
    undeclared_errors: list[str] = []
    architecture_errors: list[str] = []
    visible_cache: dict[str, set[str]] = {}

    # 1) CMake 目标链接层编号：低层不得直接链接更高层。
    for target_name in sorted(model.targets):
        source_layer = GAME_TARGET_LAYERS.get(target_name)
        if source_layer is None:
            continue
        target = model.targets[target_name]
        for dependency in sorted(target.all_links):
            dependency_layer = GAME_TARGET_LAYERS.get(dependency)
            if dependency_layer is not None and dependency_layer > source_layer:
                architecture_errors.append(
                    "architecture violation: layer target "
                    f"{target_name} (L{source_layer}) must not link higher "
                    f"layer target {dependency} (L{dependency_layer})"
                )

    for source_rel in source_rel_paths:
        source_path = repo_root / source_rel
        source_target = model.owner_for(source_rel)
        if source_target not in visible_cache:
            visible_cache[source_target] = (
                model.visible_targets(source_target)
                if source_target else set()
            )
        visible = visible_cache[source_target]
        source_folded = source_rel.casefold()

        for line_number, include_path in _read_source_includes(source_path):
            include_rel = _resolve_include(
                source_rel, include_path, files_lower
            )
            inc_target = model.owner_for(include_rel) if include_rel else None

            if (
                source_target
                and include_rel
                and inc_target
                and inc_target != source_target
                and inc_target not in visible
            ):
                undeclared_errors.append(
                    "undeclared cross-target include: "
                    f"{source_rel}:{line_number} includes "
                    f"\"{include_path}\" ({source_target} does not declare "
                    f"{inc_target})"
                )

            architecture_rel = include_rel or _inferred_src_rel(
                source_rel, include_path
            )
            if architecture_rel is None:
                continue
            inc_folded = architecture_rel.casefold()
            raw_folded = include_path.replace("\\", "/").casefold()

            if source_folded.startswith("src/game/foundation/contracts/"):
                if inc_folded.startswith((
                    "src/app/",
                    "src/engine/",
                    "src/game/application/",
                    "src/game/contracts/",
                    "src/game/systems/",
                )):
                    architecture_errors.append(
                        "architecture violation: foundation/contracts is L0 "
                        f"and must not include upper-layer header "
                        f"\"{include_path}\" at {source_rel}:{line_number}"
                    )

            if source_folded.startswith("src/game/foundation/"):
                if inc_folded.startswith((
                    "src/game/application/",
                    "src/game/systems/",
                )):
                    architecture_errors.append(
                        "architecture violation: foundation must not include "
                        f"systems/application header \"{include_path}\" at "
                        f"{source_rel}:{line_number}"
                    )

            if source_folded.startswith("src/game/systems/"):
                if inc_folded.startswith("src/game/application/"):
                    architecture_errors.append(
                        "architecture violation: systems must not include "
                        f"application header \"{include_path}\" at "
                        f"{source_rel}:{line_number}"
                    )

            if source_folded.startswith("src/game/systems/skill/"):
                if inc_folded.startswith("src/game/systems/item/"):
                    architecture_errors.append(
                        "architecture violation: Skill must not include Item "
                        f"header \"{include_path}\" at "
                        f"{source_rel}:{line_number}"
                    )
            if source_folded.startswith("src/game/systems/item/"):
                if inc_folded.startswith("src/game/systems/skill/"):
                    architecture_errors.append(
                        "architecture violation: Item must not include Skill "
                        f"header \"{include_path}\" at "
                        f"{source_rel}:{line_number}"
                    )

            source_is_behaviors = (
                source_target == "SkillBehaviors"
                or source_folded.startswith("src/game/systems/skill/behaviors/")
            )
            include_is_behaviors = (
                inc_target == "SkillBehaviors"
                or inc_folded.startswith("src/game/systems/skill/behaviors/")
                or "game/systems/skill/behaviors/" in raw_folded
                or "systems/skill/behaviors/" in raw_folded
            )
            if include_is_behaviors and not source_is_behaviors:
                architecture_errors.append(
                    "architecture violation: SkillBehaviors is a leaf and "
                    f"must not be included by other modules: "
                    f"\"{include_path}\" at {source_rel}:{line_number}"
                )

            source_engine_layer = _engine_layer_for(
                source_rel, source_target, model
            )
            include_engine_layer = _engine_layer_for(
                architecture_rel, inc_target, model
            )
            if (
                source_engine_layer
                and include_engine_layer
                and source_engine_layer != include_engine_layer
            ):
                violation = False
                if include_engine_layer == "vfx":
                    violation = True
                elif source_engine_layer == "vfx":
                    violation = include_engine_layer != "render_core"
                else:
                    violation = (
                        ENGINE_RANK[include_engine_layer]
                        > ENGINE_RANK[source_engine_layer]
                    )
                if violation:
                    architecture_errors.append(
                        "architecture violation: engine layer "
                        f"{source_engine_layer} must not include "
                        f"{include_engine_layer} header \"{include_path}\" at "
                        f"{source_rel}:{line_number}"
                    )

    return undeclared_errors, architecture_errors


def print_summary(
    observed: list[ObservedInclude],
    ledger: dict[str, Any],
    *,
    cmake_target_count: int = 0,
    undeclared_count: int = 0,
    architecture_count: int = 0,
) -> None:
    """Print concise totals and ownership groups."""
    entries = ledger["entries"]
    print(
        f"[Module Boundary] Observed/ledger edges: {len(observed)}/{len(entries)}; "
        f"files: {len({item.source for item in observed})}"
    )
    print(
        f"[Module Boundary] Schema {SCHEMA_VERSION} CMake targets: "
        f"{cmake_target_count}; undeclared cross-target includes: "
        f"{undeclared_count}; architecture violations: {architecture_count}"
    )
    grouped = Counter(
        (
            entry["candidate_target"], entry["future_owner_layer"],
            entry["disposition"], entry["milestone"],
        )
        for entry in entries
    )
    for (candidate, owner, disposition, milestone), count in sorted(
        grouped.items()
    ):
        print(
            f"[Module Boundary] {candidate} -> {owner}; {disposition}; "
            f"{milestone}: {count}"
        )


def main(argv: list[str] | None = None) -> int:
    """Run the boundary check and return its process status."""
    args = parse_args(argv)
    repo_root = args.repo_root.resolve()
    ledger_path = (
        args.ledger if args.ledger.is_absolute() else repo_root / args.ledger
    )
    try:
        ledger = load_ledger(ledger_path.resolve())
        observed = scan_sources(repo_root)
        model = parse_cmake_model(repo_root)
        source_rel_paths = _all_source_paths(repo_root)
        files_lower = _build_lower_file_map(repo_root)
        undeclared_errors, architecture_errors = analyze_architecture(
            repo_root, source_rel_paths, files_lower, model
        )
    except (BoundaryInputError, OSError) as exc:
        print(f"[Module Boundary] ERROR: {exc}")
        return 2

    print_summary(
        observed,
        ledger,
        cmake_target_count=len(model.targets),
        undeclared_count=len(undeclared_errors),
        architecture_count=len(architecture_errors),
    )
    errors = (
        compare_ledger(observed, ledger)
        + undeclared_errors
        + architecture_errors
    )
    if errors:
        print(f"[Module Boundary] FAILED: {len(errors)} violation(s).")
        for error in errors:
            print(f"[Module Boundary] - {error}")
        return 1
    print(
        "[Module Boundary] PASS: ledger, target visibility, and "
        "architecture rules match."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
