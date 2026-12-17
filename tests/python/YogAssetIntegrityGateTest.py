"""Yog 资产完整性门禁测试。"""

from __future__ import annotations

import contextlib
import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parent.parent.parent
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import validate_json  # noqa: E402


def _write_json(data_dir: Path, relative_path: str, payload: object) -> None:
    path = data_dir / relative_path
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        json.dumps(payload, indent=2, ensure_ascii=False),
        encoding="utf-8",
    )


def _schema2_modifier_payload(ops: list[dict] | None = None) -> dict:
    if ops is None:
        ops = [
            {
                "opcode": "ADD_STAT_FLAT",
                "target": "damage",
                "param_u32": 9,
                "param_f32": 1.0,
            }
        ]
    return {
        "schema_version": 2,
        "domain": "equipment",
        "records": [
            {
                "id": 9001,
                "domain": "equipment",
                "priority": 7,
                "filters": {
                    "profession_mask": 0,
                    "required_skill_tags_all": 0,
                    "forbidden_skill_tags_any": 0,
                    "weapon_class_mask": 0xFFFFFFFF,
                    "equip_slot_mask": 0,
                    "skill_id_whitelist": [11, 22],
                    "node_id_whitelist": [],
                },
                "constraints": {"exclusive_group": 0, "max_active": 1},
                "ops": ops,
            }
        ],
    }


def _schema3_modifier_payload(ops: list[dict] | None = None) -> dict:
    if ops is None:
        ops = [
            {
                "opcode": "DYNAMIC_SCALE_STAT_PERCENT_ADD",
                "flags": ["ScaleByDynamicSource"],
                "target": "PhysicalDamage",
                "source": "MissingHpPercent",
                "param_f32": 0.01,
            }
        ]
    return {
        "schema_version": 3,
        "domain": "status_skill",
        "records": [
            {
                "id": 7001,
                "priority": 3,
                "filters": {
                    "required_status_skill_id": 3001,
                    "condition_flags": ["LowHealth"],
                    "condition_threshold": 0.5,
                    "reserved_filter": 0,
                },
                "ops": ops,
            }
        ],
    }


def _write_valid_baseline(
    data_dir: Path,
    *,
    include_aux: bool = True,
    include_status: bool = True,
    include_modifiers: bool = True,
) -> None:
    _write_json(
        data_dir,
        "skills.json",
        {"schema_version": 1, "skills": [{"id": 11}, {"id": 12}]},
    )
    if include_aux:
        _write_json(
            data_dir,
            "aux_skills.json",
            {
                "schema_version": 1,
                "skills": [
                    {"id": 1001},
                    {"id": 1010},
                    {"id": 2001},
                    {"id": 2003},
                ],
            },
        )
    if include_status:
        _write_json(
            data_dir,
            "status_skills.json",
            {
                "schema_version": 1,
                "status_skills": [
                    {"id": 3001},
                    {"id": 3002},
                    {"id": 3006},
                ],
            },
        )
    if include_modifiers:
        _write_json(
            data_dir,
            "modifier_v2/modifier_catalog.json",
            {
                "schema_version": 2,
                "entries": [
                    {
                        "domain": "equipment",
                        "path": "equipment_modifiers.json",
                    }
                ],
            },
        )
        _write_json(
            data_dir,
            "modifier_v2/equipment_modifiers.json",
            _schema2_modifier_payload(),
        )
        _write_json(
            data_dir,
            "modifier_v3/modifier_catalog.json",
            {
                "schema_version": 3,
                "entries": [
                    {
                        "domain": "status_skill",
                        "path": "status_skill_modifiers.json",
                    }
                ],
            },
        )
        _write_json(
            data_dir,
            "modifier_v3/status_skill_modifiers.json",
            _schema3_modifier_payload(),
        )


def _run_validate(data_dir: Path) -> tuple[bool, str, str]:
    stdout = io.StringIO()
    stderr = io.StringIO()
    with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
        result = validate_json.validate_json_files(str(data_dir))
    return result, stdout.getvalue(), stderr.getvalue()


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as file_stream:
        for chunk in iter(lambda: file_stream.read(65536), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _git_status() -> str | None:
    try:
        completed = subprocess.run(
            ["git", "status", "--porcelain=v1", "--untracked-files=all"],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
    except OSError:
        return None
    if completed.returncode != 0:
        return None
    return completed.stdout


class YogAssetIntegrityGateTest(unittest.TestCase):
    def test_schema2_and_schema3_modifier_files_accepted(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            data_dir = Path(temp_dir)
            _write_valid_baseline(data_dir)

            result, output, _ = _run_validate(data_dir)

            self.assertTrue(result, output)
            v2_path = data_dir / "modifier_v2/equipment_modifiers.json"
            v3_path = data_dir / "modifier_v3/status_skill_modifiers.json"
            v2_payload = json.loads(v2_path.read_text(encoding="utf-8"))
            v3_payload = json.loads(v3_path.read_text(encoding="utf-8"))
            self.assertEqual(
                validate_json._validate_modifier_record_file(
                    v2_path, v2_payload
                ),
                [],
            )
            self.assertEqual(
                validate_json._validate_modifier_record_file(
                    v3_path, v3_payload
                ),
                [],
            )

    def test_skill_table_id_ranges_and_duplicates(self) -> None:
        cases = [
            (
                "aux_out_of_range_low",
                "aux_skills.json",
                {"skills": [{"id": 999}]},
                ("out of range 1000..2999", "999"),
            ),
            (
                "aux_out_of_range_high",
                "aux_skills.json",
                {"skills": [{"id": 3000}]},
                ("out of range 1000..2999", "3000"),
            ),
            (
                "aux_duplicate",
                "aux_skills.json",
                {"skills": [{"id": 1001}, {"id": 1001}]},
                ("duplicate", "1001"),
            ),
            (
                "status_out_of_range_low",
                "status_skills.json",
                {"status_skills": [{"id": 2999}]},
                ("out of range 3000..3999", "2999"),
            ),
            (
                "status_out_of_range_high",
                "status_skills.json",
                {"status_skills": [{"id": 4000}]},
                ("out of range 3000..3999", "4000"),
            ),
            (
                "status_duplicate",
                "status_skills.json",
                {"status_skills": [{"id": 3001}, {"id": 3001}]},
                ("duplicate", "3001"),
            ),
            (
                "base_skill_out_of_range",
                "skills.json",
                {"skills": [{"id": 100}]},
                ("out of range 1..99", "100"),
            ),
        ]
        for name, relative_path, payload, fragments in cases:
            with self.subTest(case=name), tempfile.TemporaryDirectory() as temp_dir:
                data_dir = Path(temp_dir)
                _write_valid_baseline(data_dir)
                _write_json(data_dir, relative_path, payload)

                result, output, _ = _run_validate(data_dir)

                self.assertFalse(result, output)
                self.assertIn(relative_path, output)
                for fragment in fragments:
                    self.assertIn(fragment, output)

    def test_table_namespaces_isolated_from_other_json_files(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            data_dir = Path(temp_dir)
            _write_valid_baseline(data_dir)
            _write_json(
                data_dir,
                "aux_skills.json",
                {
                    "schema_version": 1,
                    "skills": [
                        {"id": skill_id}
                        for skill_id in [*range(1001, 1011), *range(2001, 2004)]
                    ],
                },
            )
            _write_json(
                data_dir,
                "status_skills.json",
                {
                    "schema_version": 1,
                    "status_skills": [
                        {"id": status_id}
                        for status_id in range(3001, 3007)
                    ],
                },
            )
            _write_json(
                data_dir,
                "runes.json",
                {
                    "runes": [
                        {"id": rune_id} for rune_id in range(3001, 3034)
                    ]
                },
            )
            _write_json(
                data_dir,
                "materials.json",
                {
                    "materials": [
                        {"id": material_id}
                        for material_id in [
                            1001,
                            1002,
                            2001,
                            2002,
                            3001,
                            3002,
                            4001,
                        ]
                    ]
                },
            )

            result, output, _ = _run_validate(data_dir)

            self.assertTrue(result, output)

    def test_cross_table_reference_closure_accepted(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            data_dir = Path(temp_dir)
            _write_valid_baseline(data_dir)
            _write_json(
                data_dir,
                "aux_skills.json",
                {
                    "schema_version": 1,
                    "skills": [
                        {
                            "id": 1001,
                            "cast_skill_id": 0,
                            "on_arrive_skill_id": 0,
                            "on_hit_skill_id": 11,
                            "on_expire_skill_id": 1010,
                            "status_skill_ids": [3001, 3006],
                            "delivery": {
                                "on_arrive_skill_id": 2001,
                                "on_hit_skill_id": 0,
                            },
                        },
                        {"id": 1010},
                        {"id": 2001},
                    ],
                },
            )
            _write_json(
                data_dir,
                "status_skills.json",
                {
                    "schema_version": 1,
                    "status_skills": [
                        {
                            "id": 3001,
                            "modifier_record_ids": [9001, 7001],
                            "on_expire_skill_id": 1001,
                        },
                        {"id": 3006},
                    ],
                },
            )

            result, output, _ = _run_validate(data_dir)

            self.assertTrue(result, output)

    def test_cross_table_reference_dangling_rejected(self) -> None:
        cases = [
            (
                "status_skill_ids_dangling",
                "aux_skills.json",
                {
                    "schema_version": 1,
                    "skills": [
                        {"id": 1001, "status_skill_ids": [3999]}
                    ],
                },
                ("status_skill_ids", "3999"),
            ),
            (
                "modifier_record_ids_dangling",
                "status_skills.json",
                {
                    "schema_version": 1,
                    "status_skills": [
                        {"id": 3001, "modifier_record_ids": [7777]}
                    ],
                },
                ("modifier_record_ids", "7777"),
            ),
            (
                "on_arrive_dangling",
                "aux_skills.json",
                {
                    "schema_version": 1,
                    "skills": [{"id": 1001, "on_arrive_skill_id": 8888}],
                },
                ("on_arrive_skill_id", "8888"),
            ),
            (
                "on_hit_dangling",
                "aux_skills.json",
                {
                    "schema_version": 1,
                    "skills": [{"id": 1001, "on_hit_skill_id": 8889}],
                },
                ("on_hit_skill_id", "8889"),
            ),
            (
                "on_expire_dangling",
                "aux_skills.json",
                {
                    "schema_version": 1,
                    "skills": [{"id": 1001, "on_expire_skill_id": 8890}],
                },
                ("on_expire_skill_id", "8890"),
            ),
            (
                "cast_dangling",
                "aux_skills.json",
                {
                    "schema_version": 1,
                    "skills": [{"id": 1001, "cast_skill_id": 8891}],
                },
                ("cast_skill_id", "8891"),
            ),
        ]
        for name, relative_path, payload, fragments in cases:
            with self.subTest(case=name), tempfile.TemporaryDirectory() as temp_dir:
                data_dir = Path(temp_dir)
                _write_valid_baseline(data_dir)
                _write_json(data_dir, relative_path, payload)

                result, output, _ = _run_validate(data_dir)

                self.assertFalse(result, output)
                for fragment in fragments:
                    self.assertIn(fragment, output)

    def test_reference_target_table_missing_rejected(self) -> None:
        cases = [
            (
                "status_table_missing",
                {"include_status": False},
                "aux_skills.json",
                {
                    "schema_version": 1,
                    "skills": [
                        {"id": 1001, "status_skill_ids": [3001]}
                    ],
                },
                ("status_skill_ids", "status skill id 3001"),
            ),
            (
                "modifier_table_missing",
                {"include_modifiers": False},
                "extra_refs.json",
                {"modifier_record_ids": [9001]},
                ("modifier_record_ids", "modifier record id 9001"),
            ),
            (
                "aux_table_missing",
                {"include_aux": False},
                "extra_refs.json",
                {"cast_skill_id": 1001},
                ("cast_skill_id", "skill id 1001"),
            ),
        ]
        for name, baseline_options, relative_path, payload, fragments in cases:
            with self.subTest(case=name), tempfile.TemporaryDirectory() as temp_dir:
                data_dir = Path(temp_dir)
                _write_valid_baseline(data_dir, **baseline_options)
                _write_json(data_dir, relative_path, payload)

                result, output, _ = _run_validate(data_dir)

                self.assertFalse(result, output)
                for fragment in fragments:
                    self.assertIn(fragment, output)

    def test_todo_manual_map_blocked_in_keys_and_string_values(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            data_dir = Path(temp_dir)
            _write_valid_baseline(data_dir)
            _write_json(
                data_dir,
                "extra/notes.json",
                {
                    "safe": "hello",
                    "nested": {"todo_manual_map": {}},
                    "items": ["ok", "todo_manual_map"],
                    "list_items": [{"todo_manual_map": []}],
                    "string_nested": {"hint": "use todo_manual_map here"},
                },
            )

            result, output, _ = _run_validate(data_dir)

            self.assertFalse(result, output)
            self.assertIn("notes.json", output)
            self.assertIn("$.nested.todo_manual_map", output)
            self.assertIn("$.items[1]", output)
            self.assertIn("$.list_items[0].todo_manual_map", output)
            self.assertIn("$.string_nested.hint", output)

    def test_stat_convert_self_loop_rejected_with_path(self) -> None:
        ops = [
            {
                "opcode": "STAT_CONVERT_TO_FLAT",
                "target": "Dexterity",
                "source": "Dexterity",
                "param_f32": 1.0,
            }
        ]
        with tempfile.TemporaryDirectory() as temp_dir:
            data_dir = Path(temp_dir)
            _write_valid_baseline(data_dir)
            payload = _schema3_modifier_payload(ops)
            _write_json(
                data_dir,
                "modifier_v3/status_skill_modifiers.json",
                payload,
            )

            result, output, _ = _run_validate(data_dir)

            self.assertFalse(result, output)
            self.assertIn("STAT_CONVERT", output)
            self.assertIn("Dexterity -> Dexterity", output)
            direct_errors = validate_json._validate_modifier_record_file(
                data_dir / "modifier_v3/status_skill_modifiers.json",
                payload,
            )
            self.assertTrue(
                any("Dexterity -> Dexterity" in err for err in direct_errors),
                direct_errors,
            )

    def test_stat_convert_mutual_cycle_rejected_with_path(self) -> None:
        ops = [
            {
                "opcode": "STAT_CONVERT_TO_FLAT",
                "target": "PhysicalDamage",
                "source": "Dexterity",
                "param_f32": 1.0,
            },
            {
                "opcode": "STAT_CONVERT_TO_FLAT",
                "target": "Dexterity",
                "source": "PhysicalDamage",
                "param_f32": 1.0,
            },
        ]
        with tempfile.TemporaryDirectory() as temp_dir:
            data_dir = Path(temp_dir)
            _write_valid_baseline(data_dir)
            _write_json(
                data_dir,
                "modifier_v3/status_skill_modifiers.json",
                _schema3_modifier_payload(ops),
            )

            result, output, _ = _run_validate(data_dir)

            self.assertFalse(result, output)
            self.assertIn("Dexterity -> PhysicalDamage -> Dexterity", output)

    def test_stat_convert_schema2_self_loop_rejected(self) -> None:
        ops = [
            {
                "opcode": "STAT_CONVERT_TO_FLAT",
                "target": "Dexterity",
                "source": "Dexterity",
                "param_u32": 0,
                "param_f32": 1.0,
            }
        ]
        with tempfile.TemporaryDirectory() as temp_dir:
            data_dir = Path(temp_dir)
            _write_valid_baseline(data_dir)
            _write_json(
                data_dir,
                "modifier_v2/equipment_modifiers.json",
                _schema2_modifier_payload(ops),
            )

            result, output, _ = _run_validate(data_dir)

            self.assertFalse(result, output)
            self.assertIn("Dexterity -> Dexterity", output)

    def test_stat_convert_valid_dag_accepted(self) -> None:
        ops = [
            {
                "opcode": "STAT_CONVERT_TO_FLAT",
                "target": "PhysicalDamage",
                "source": "Dexterity",
                "param_f32": 1.0,
            },
            {
                "opcode": "STAT_CONVERT_TO_FLAT",
                "target": "Strength",
                "source": "PhysicalDamage",
                "param_f32": 1.0,
            },
        ]
        with tempfile.TemporaryDirectory() as temp_dir:
            data_dir = Path(temp_dir)
            _write_valid_baseline(data_dir)
            payload = _schema3_modifier_payload(ops)
            _write_json(
                data_dir,
                "modifier_v3/status_skill_modifiers.json",
                payload,
            )

            result, output, stderr = _run_validate(data_dir)

            self.assertTrue(result, output)
            stderr_buffer = io.StringIO()
            with contextlib.redirect_stderr(stderr_buffer):
                direct_errors = validate_json._validate_modifier_record_file(
                    data_dir / "modifier_v3/status_skill_modifiers.json",
                    payload,
                )
            self.assertEqual(direct_errors, [])
            self.assertIn("WARNING", stderr)

    def test_intercept_lethal_isolated_from_damage_listen_event(self) -> None:
        cases = [
            ("string_event", "OnTakeDamage"),
            ("numeric_event", 1),
        ]
        for name, listen_event in cases:
            with self.subTest(case=name), tempfile.TemporaryDirectory() as temp_dir:
                data_dir = Path(temp_dir)
                _write_valid_baseline(data_dir)
                _write_json(
                    data_dir,
                    "status_skills.json",
                    {
                        "schema_version": 1,
                        "status_skills": [
                            {
                                "id": 3001,
                                "actions": [
                                    {
                                        "action": "InterceptLethal",
                                        "listen_event": listen_event,
                                    }
                                ],
                            }
                        ],
                    },
                )

                result, output, _ = _run_validate(data_dir)

                self.assertFalse(result, output)
                self.assertIn("InterceptLethal", output)
                self.assertIn("listen_event", output)

    def test_invalid_bom_and_non_utf8_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            data_dir = Path(temp_dir)
            _write_valid_baseline(data_dir)
            extra_dir = data_dir / "extra"
            extra_dir.mkdir(parents=True, exist_ok=True)
            (extra_dir / "utf16.json").write_bytes(
                '{"a": 1}'.encode("utf-16")
            )
            result, output, _ = _run_validate(data_dir)

            self.assertFalse(result, output)
            self.assertIn("utf16.json", output)
            self.assertIn("UTF-8", output)

    def test_current_repository_assets_validate(self) -> None:
        original_cwd = os.getcwd()
        stdout = io.StringIO()
        stderr = io.StringIO()
        try:
            os.chdir(REPO_ROOT)
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(
                stderr
            ):
                result = validate_json.validate_json_files("assets/data")
        finally:
            os.chdir(original_cwd)

        self.assertTrue(result, stdout.getvalue() + stderr.getvalue())

    @unittest.skipUnless(os.name == "nt", "build.bat check requires Windows")
    def test_build_check_is_read_only(self) -> None:
        generated_dir = REPO_ROOT / "assets" / "generated"
        target_paths = [
            generated_dir / "modifier_runtime_v3.bin",
            generated_dir / "modifier_runtime_v3.debug.json",
        ]

        def snapshot() -> dict[str, tuple[int, int, str] | None]:
            state: dict[str, tuple[int, int, str] | None] = {}
            for path in target_paths:
                if path.exists():
                    stat = path.stat()
                    state[path.name] = (
                        stat.st_size,
                        stat.st_mtime_ns,
                        _sha256(path),
                    )
                else:
                    state[path.name] = None
            return state

        git_status_before = _git_status()
        files_before = snapshot()
        env = os.environ.copy()
        env.setdefault("PYTHONIOENCODING", "utf-8")

        completed = subprocess.run(
            ["cmd", "/c", "build.bat", "check"],
            cwd=REPO_ROOT,
            env=env,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
        output = (completed.stdout or "") + (completed.stderr or "")

        self.assertEqual(completed.returncode, 0, output[-4000:])
        files_after = snapshot()
        for name, before_state in files_before.items():
            if before_state is None:
                # 干净检出时允许按需生成缺失的受忽略运行产物。
                self.assertIsNotNone(
                    files_after[name],
                    f"build.bat check should materialize missing {name}",
                )
            else:
                self.assertEqual(
                    before_state,
                    files_after[name],
                    f"build.bat check must not rewrite existing {name}",
                )
        if git_status_before is not None:
            git_status_after = _git_status()
            self.assertEqual(
                git_status_before,
                git_status_after,
                "build.bat check must not change git workspace state",
            )


if __name__ == "__main__":
    unittest.main()
