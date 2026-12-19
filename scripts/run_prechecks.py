#!/usr/bin/env python3
"""并行执行构建前检查，并按输入指纹复用未变化的只读检查结果。

生成步骤（GPU ABI 与修改器运行时产物）始终串行先行，不参与缓存跳过；
其余只读检查在单个 Python 进程内并行调度，缓存文件保存在
``<build_dir>/.precheck_cache.json``。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path
from typing import Mapping, Sequence

CACHE_VERSION = 1
DEFAULT_BUILD_DIR = "build-ninja"
DEFAULT_JOBS = min(8, max(1, os.cpu_count() or 1))

GENERATED_PATTERNS = (
    "assets/shaders/generated/*",
    "assets/generated/modifier_runtime_v3.bin",
    "assets/generated/modifier_runtime_v3.debug.json",
)

CODE_ROOTS = ("scripts", "tools/render_abi")


@dataclass(frozen=True)
class CheckSpec:
    """一项构建前检查的命令、展示名与输入范围。"""

    name: str
    label: str
    command: tuple[str, ...]
    inputs: tuple[str, ...] = ()
    extra_files: tuple[str, ...] = ()
    directory_probes: tuple[str, ...] = ()


GENERATION_SPECS: tuple[CheckSpec, ...] = (
    CheckSpec(
        name="generate_gpu_abi",
        label="Generating render ABI includes",
        command=("tools/render_abi/generate_gpu_abi.py",),
    ),
    CheckSpec(
        name="ensure_modifier_runtime",
        label="Ensuring modifier runtime binary freshness",
        command=("scripts/gen_modifier_runtime.py", "--ensure"),
    ),
)

READ_ONLY_SPECS: tuple[CheckSpec, ...] = (
    CheckSpec(
        name="worktree_mapping",
        label="Verifying worktree mapping prerequisites",
        command=("scripts/check_worktree_mapping.py",),
        directory_probes=("third_party",),
    ),
    CheckSpec(
        name="legacy_reintroduction",
        label="Checking legacy/version marker reintroduction",
        command=("scripts/check_legacy_reintroduction.py",),
        inputs=("src/**/*",),
        extra_files=(
            "docs/reports/four-pillars/phase-0/P0-1/inventory.json",
        ),
    ),
    CheckSpec(
        name="module_boundaries",
        label="Checking candidate module boundaries",
        command=("scripts/check_module_boundaries.py",),
        inputs=("src/**/*",),
        extra_files=(
            "docs/reports/modular-split-exe-lib-dll/ms-0/"
            "reverse-dependency-ledger.json",
        ),
    ),
    CheckSpec(
        name="manual_abi_structs",
        label="Checking render ABI struct governance",
        command=("tools/render_abi/check_no_manual_abi_structs.py",),
        inputs=("assets/shaders/**/*",),
        extra_files=("tools/render_abi/abi_manifest.json",),
    ),
    CheckSpec(
        name="validate_json",
        label="Validating assets",
        command=("scripts/validate_json.py",),
        inputs=("assets/data/**/*",),
    ),
    CheckSpec(
        name="map_monster_modifiers",
        label="Validating Map/Monster modifier generation",
        command=("scripts/gen_map_monster_modifier_v2.py", "--check"),
        extra_files=(
            "src/game/foundation/data/MapAffix.hpp",
            "src/game/foundation/data/MapAffixRegistry.hpp",
            "src/game/foundation/data/MonsterAffixRegistry.hpp",
            "src/game/foundation/components/DamageType.hpp",
            "src/game/foundation/components/StatModifiers.hpp",
            "src/game/foundation/components/CombatStats.hpp",
            "assets/data/modifier_v2/map_modifiers.json",
            "assets/data/modifier_v2/monster_modifiers.json",
        ),
    ),
    CheckSpec(
        name="monster_behavior_dispatch",
        label="Checking monster behavior dispatch contract",
        command=("scripts/check_monster_behavior_dispatch.py",),
        extra_files=(
            "src/game/foundation/components/ModifierContext.hpp",
            "src/game/systems/combat/MonsterAffixSystem.hpp",
        ),
    ),
    CheckSpec(
        name="skill_spec_modifiers",
        label="Validating skill spec modifiers",
        command=(
            "scripts/validate_skill_spec_modifiers.py",
            "--check",
        ),
        inputs=("assets/data/**/*",),
    ),
    CheckSpec(
        name="skill_mechanics_schema",
        label="Checking skill mechanics schema",
        command=("scripts/gen_skill_mechanics_schema.py", "--check"),
        inputs=("src/**/*",),
        extra_files=(
            "assets/data/skill_mechanics.json",
            "assets/data/skill_mechanics_schema.json",
        ),
    ),
)


def parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    """解析命令行参数。"""
    parser = argparse.ArgumentParser(
        description=(
            "Run build prechecks in parallel with a per-build-directory "
            "fingerprint cache."
        )
    )
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parents[1],
        help="Repository root path",
    )
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=Path(DEFAULT_BUILD_DIR),
        help=(
            "Build directory used to store .precheck_cache.json "
            f"(default: {DEFAULT_BUILD_DIR})"
        ),
    )
    parser.add_argument(
        "--config",
        action="append",
        default=[],
        metavar="KEY=VALUE",
        help="Build configuration value included in cache signatures",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        help="Ignore cached read-only results and run every check",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=DEFAULT_JOBS,
        help=f"Maximum parallel read-only checks (default: {DEFAULT_JOBS})",
    )
    return parser.parse_args(argv)


def parse_config_values(raw_values: Sequence[str]) -> dict[str, str]:
    """把重复的 --config KEY=VALUE 转换为排序字典。"""
    config: dict[str, str] = {}
    for raw_value in raw_values:
        if "=" not in raw_value:
            raise ValueError(f"invalid --config value (expected KEY=VALUE): {raw_value}")
        key, value = raw_value.split("=", 1)
        key = key.strip()
        if not key:
            raise ValueError(f"empty --config key: {raw_value}")
        config[key] = value.strip()
    return dict(sorted(config.items()))


def _sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as file_stream:
        for chunk in iter(lambda: file_stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _sorted_unique_files(root: Path, patterns: Sequence[str]) -> list[Path]:
    files: dict[str, Path] = {}
    for pattern in patterns:
        for path in root.glob(pattern):
            if path.is_file():
                files[path.relative_to(root).as_posix()] = path
    return [files[key] for key in sorted(files)]


def compute_code_hash(root: Path) -> str:
    """汇总检查脚本及公共模块的内容哈希。"""
    files: dict[str, Path] = {}
    for relative_root in CODE_ROOTS:
        code_root = root / relative_root
        if not code_root.is_dir():
            continue
        for path in code_root.rglob("*.py"):
            if path.is_file():
                files[path.relative_to(root).as_posix()] = path
    digest = hashlib.sha256()
    for relative_name in sorted(files):
        digest.update(relative_name.encode("utf-8"))
        digest.update(b"\0")
        digest.update(files[relative_name].read_bytes())
        digest.update(b"\0")
    return digest.hexdigest()


def _file_state(path: Path) -> list[object]:
    if not path.exists() or not path.is_file():
        return ["missing"]
    stat_result = path.stat()
    return ["file", stat_result.st_size, stat_result.st_mtime_ns]


def _input_file_states(root: Path, patterns: Sequence[str]) -> dict[str, list[object]]:
    return {
        path.relative_to(root).as_posix(): _file_state(path)
        for path in _sorted_unique_files(root, patterns)
    }


def _extra_file_states(root: Path, names: Sequence[str]) -> dict[str, list[object]]:
    return {name: _file_state(root / name) for name in names}


def _directory_states(root: Path, names: Sequence[str]) -> dict[str, object]:
    states: dict[str, object] = {}
    for name in names:
        path = root / name
        exists = path.exists()
        is_dir = path.is_dir()
        entries: list[str] = []
        if is_dir:
            try:
                entries = sorted(entry.name for entry in path.iterdir())
            except OSError:
                entries = ["<unreadable>"]
        states[name] = {
            "exists": exists,
            "is_dir": is_dir,
            "entries": entries,
        }
    return states


def _generated_output_states(root: Path) -> dict[str, object]:
    states: dict[str, object] = {}
    files = _sorted_unique_files(root, GENERATED_PATTERNS)
    for path in files:
        relative_name = path.relative_to(root).as_posix()
        states[relative_name] = {
            "exists": True,
            "sha256": _sha256_file(path),
        }
    for pattern in GENERATED_PATTERNS:
        if any(character in pattern for character in "*?["):
            continue
        relative_name = pattern
        if relative_name not in states:
            states[relative_name] = {
                "exists": (root / relative_name).exists(),
                "sha256": None,
            }
    return states


def build_signature(
    spec: CheckSpec,
    root: Path,
    config: Mapping[str, str],
    code_hash: str,
    generated_outputs: Mapping[str, object],
) -> str:
    """计算一项检查的完整输入指纹。"""
    payload = {
        "cache_version": CACHE_VERSION,
        "check": spec.name,
        "config": dict(config),
        "code_hash": code_hash,
        "inputs": _input_file_states(root, spec.inputs),
        "extra_files": _extra_file_states(root, spec.extra_files),
        "directory_probes": _directory_states(root, spec.directory_probes),
        "generated_outputs": dict(generated_outputs),
    }
    canonical = json.dumps(
        payload,
        ensure_ascii=False,
        sort_keys=True,
        separators=(",", ":"),
    )
    return hashlib.sha256(canonical.encode("utf-8")).hexdigest()


def _cache_path(root: Path, build_dir: Path) -> Path:
    resolved_build_dir = build_dir if build_dir.is_absolute() else root / build_dir
    return resolved_build_dir / ".precheck_cache.json"


def _load_cache(cache_path: Path) -> tuple[dict[str, object], dict[str, str]]:
    if not cache_path.is_file():
        return {}, {}
    try:
        loaded = json.loads(cache_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError):
        return {}, {}
    if not isinstance(loaded, dict):
        return {}, {}
    if loaded.get("version") != CACHE_VERSION:
        return {}, {}
    checks = loaded.get("checks")
    if not isinstance(checks, dict):
        return {}, {}
    signatures: dict[str, str] = {}
    for name, entry in checks.items():
        if isinstance(name, str) and isinstance(entry, dict):
            signature = entry.get("signature")
            if isinstance(signature, str):
                signatures[name] = signature
    return loaded, signatures


def _write_cache(cache_path: Path, checks: Mapping[str, str]) -> None:
    payload = {
        "version": CACHE_VERSION,
        "checks": {
            name: {"signature": checks[name]} for name in sorted(checks)
        },
    }
    cache_path.parent.mkdir(parents=True, exist_ok=True)
    temp_path = cache_path.with_name(cache_path.name + ".tmp")
    temp_path.write_text(
        json.dumps(payload, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    temp_path.replace(cache_path)


def _subprocess_env() -> dict[str, str]:
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    env["PYTHONIOENCODING"] = "utf-8"
    return env


def _run_command(
    root: Path, command: Sequence[str], env: Mapping[str, str]
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, *command],
        cwd=root,
        env=dict(env),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )


def _print_failure(spec: CheckSpec, returncode: int, output: str) -> None:
    print(f"[Precheck] FAILED: {spec.label} (exit code {returncode})")
    if output:
        print(output.rstrip())


def _print_passed(spec: CheckSpec, cached: bool) -> None:
    if cached:
        print(f"[CACHE HIT] {spec.label}")
    else:
        print(f"[Precheck] OK: {spec.label}")


def _run_generation_steps(root: Path, env: Mapping[str, str]) -> int:
    for spec in GENERATION_SPECS:
        print(f"[Precheck] {spec.label}...")
        result = _run_command(root, spec.command, env)
        output = (result.stdout or "") + (result.stderr or "")
        if result.returncode != 0:
            _print_failure(spec, result.returncode, output)
            return result.returncode if result.returncode != 0 else 1
    return 0


def main(argv: Sequence[str] | None = None) -> int:
    """执行全部构建前检查并维护指纹缓存。"""
    args = parse_args(argv)
    try:
        config = parse_config_values(args.config)
    except ValueError as exc:
        print(f"[Precheck] ERROR: {exc}", file=sys.stderr)
        return 2

    root = args.repo_root.resolve()
    if not root.is_dir():
        print(f"[Precheck] ERROR: invalid repo root: {root}", file=sys.stderr)
        return 2
    if args.jobs < 1:
        print("[Precheck] ERROR: --jobs must be >= 1", file=sys.stderr)
        return 2

    cache_path = _cache_path(root, args.build_dir)
    _, cached_signatures = _load_cache(cache_path)
    env = _subprocess_env()

    generation_exit = _run_generation_steps(root, env)
    if generation_exit != 0:
        return generation_exit

    code_hash = compute_code_hash(root)
    generated_outputs = _generated_output_states(root)
    signatures = {
        spec.name: build_signature(
            spec, root, config, code_hash, generated_outputs
        )
        for spec in READ_ONLY_SPECS
    }

    pending_specs = [
        spec
        for spec in READ_ONLY_SPECS
        if args.force or cached_signatures.get(spec.name) != signatures[spec.name]
    ]
    results: dict[str, subprocess.CompletedProcess[str]] = {}
    if pending_specs:
        with ThreadPoolExecutor(max_workers=args.jobs) as executor:
            future_map = {
                spec.name: executor.submit(_run_command, root, spec.command, env)
                for spec in pending_specs
            }
            for spec in pending_specs:
                results[spec.name] = future_map[spec.name].result()

    all_passed = True
    next_signatures: dict[str, str] = {}
    for spec in READ_ONLY_SPECS:
        if spec.name not in results:
            _print_passed(spec, cached=True)
            next_signatures[spec.name] = signatures[spec.name]
            continue
        result = results[spec.name]
        output = (result.stdout or "") + (result.stderr or "")
        if result.returncode == 0:
            _print_passed(spec, cached=False)
            next_signatures[spec.name] = signatures[spec.name]
        else:
            all_passed = False
            _print_failure(spec, result.returncode, output)

    if cache_path.is_dir():
        print(f"[Precheck] ERROR: cache path is a directory: {cache_path}", file=sys.stderr)
        return 2
    _write_cache(cache_path, next_signatures)
    return 0 if all_passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
