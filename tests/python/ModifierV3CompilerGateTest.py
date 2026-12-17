"""UMR v3 修饰器主编译器门禁测试。"""

from __future__ import annotations

import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parent.parent.parent
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import gen_modifier_runtime as runtime_generator  # noqa: E402
import gen_modifier_runtime_v2 as v2_shim  # noqa: E402
import validate_json  # noqa: E402


def _write_json(path: Path, payload: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        json.dumps(payload, indent=2, ensure_ascii=False),
        encoding="utf-8",
    )


def _write_v3_input(input_dir: Path, ops: list[dict]) -> None:
    _write_json(
        input_dir / "modifier_catalog.json",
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
        input_dir / "status_skill_modifiers.json",
        {
            "schema_version": 3,
            "domain": "status_skill",
            "records": [
                {
                    "id": 7001,
                    "priority": 3,
                    "filters": {
                        "required_status_skill_id": 3003,
                        "condition_flags": ["LowHealth"],
                        "condition_threshold": 0.5,
                        "reserved_filter": 0,
                    },
                    "ops": ops,
                }
            ],
        },
    )


def _write_v2_input(input_dir: Path) -> None:
    _write_json(
        input_dir / "modifier_catalog.json",
        {
            "schema_version": 2,
            "entries": [
                {"domain": "equipment", "path": "equipment_modifiers.json"}
            ],
        },
    )
    _write_json(
        input_dir / "equipment_modifiers.json",
        {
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
                        "node_id_whitelist": [33],
                    },
                    "constraints": {
                        "exclusive_group": 0,
                        "max_active": 1,
                    },
                    "ops": [
                        {
                            "opcode": "ADD_STAT_FLAT",
                            "target": "damage",
                            "param_u32": 9,
                            "param_f32": 12.5,
                        }
                    ],
                }
            ],
        },
    )


def _run_script(
    script_name: str, args: list[str]
) -> subprocess.CompletedProcess:
    env = os.environ.copy()
    env["PYTHONIOENCODING"] = "utf-8"
    return subprocess.run(
        [sys.executable, str(SCRIPTS_DIR / script_name), *args],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        env=env,
        check=False,
    )


class ModifierV3CompilerGateTest(unittest.TestCase):
    def test_abi_layout_and_v3_blob_unpack(self) -> None:
        header_struct = runtime_generator.HEADER_STRUCT
        record_struct = runtime_generator.RECORD_STRUCT
        filter_struct = runtime_generator.FILTER_STRUCT
        op_struct = runtime_generator.OP_STRUCT

        self.assertEqual(header_struct.size, 64)
        self.assertEqual(record_struct.size, 24)
        self.assertEqual(filter_struct.size, 64)
        self.assertEqual(op_struct.size, 16)
        self.assertEqual(struct.calcsize("<IHHIIIIIIIII"), 44)
        self.assertEqual(struct.calcsize("<QQQIIIIII"), 48)
        self.assertEqual(struct.calcsize("<QQQIIIIIIII"), 56)
        self.assertEqual(struct.calcsize("<QQQIIIIIIIIf"), 60)
        self.assertEqual(struct.calcsize("<HH"), 4)
        self.assertEqual(struct.calcsize("<HHI"), 8)
        self.assertEqual(struct.calcsize("<HHII"), 12)
        self.assertEqual(struct.calcsize("<HHIIf"), 16)

        ops = [
            {
                "opcode": "ADD_STAT_PERCENT_ADD",
                "flags": ["ScaleByStatusStacks"],
                "target": "Armor",
                "source_u32": 3003,
                "param_f32": 0.10,
            },
            {
                "opcode": "DYNAMIC_SCALE_STAT_PERCENT_ADD",
                "flags": ["ScaleByDynamicSource"],
                "target": "PhysicalDamage",
                "source": "MissingHpPercent",
                "param_f32": 0.01,
            },
        ]
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            input_dir = root / "input"
            output_bin = root / "out/modifier_runtime_v3.bin"
            output_debug = root / "out/modifier_runtime_v3.debug.json"
            _write_v3_input(input_dir, ops)
            completed = _run_script(
                "gen_modifier_runtime.py",
                [
                    "--input-dir",
                    str(input_dir),
                    "--output-bin",
                    str(output_bin),
                    "--output-debug",
                    str(output_debug),
                ],
            )
            self.assertEqual(completed.returncode, 0, completed.stderr)
            blob = output_bin.read_bytes()

            (
                magic,
                version,
                endian,
                record_count,
                filter_count,
                op_count,
                index_count,
                records_offset,
                filters_offset,
                ops_offset,
                index_offset,
                crc32,
                reserved,
            ) = header_struct.unpack_from(blob, 0)
            self.assertEqual(magic, runtime_generator.RUNTIME_MAGIC)
            self.assertEqual(version, 3)
            self.assertEqual(endian, 1)
            self.assertEqual(record_count, 1)
            self.assertEqual(filter_count, 1)
            self.assertEqual(op_count, 2)
            self.assertEqual(index_count, 0)
            self.assertEqual(records_offset, 64)
            self.assertEqual(filters_offset, records_offset + 24)
            self.assertEqual(filters_offset, 88)
            self.assertEqual(ops_offset, filters_offset + 64)
            self.assertEqual(ops_offset, 152)
            self.assertEqual(index_offset, ops_offset + 32)
            self.assertEqual(index_offset, 184)
            self.assertEqual(len(blob), 184)
            self.assertEqual(reserved, b"\x00" * 20)
            payload = blob[64:]
            self.assertEqual(zlib.crc32(payload) & 0xFFFFFFFF, crc32)

            record = record_struct.unpack_from(blob, records_offset)
            self.assertEqual(record, (7001, 3, 0, 0, 2, 0))

            filter_fields = filter_struct.unpack_from(blob, filters_offset)
            self.assertEqual(filter_fields[9], 3003)
            self.assertEqual(filter_fields[10], 1)
            self.assertAlmostEqual(filter_fields[11], 0.5, places=6)
            self.assertEqual(filter_fields[12], 0)

            first_op = op_struct.unpack_from(blob, ops_offset)
            self.assertEqual(first_op[:4], (1, 2, 8, 3003))
            self.assertAlmostEqual(first_op[4], 0.10, places=6)
            second_op = op_struct.unpack_from(blob, ops_offset + 16)
            self.assertEqual(second_op[:4], (53, 4, 9, 1))
            self.assertAlmostEqual(second_op[4], 0.01, places=6)

    def test_determinism_and_check_is_read_only(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            v3_input = root / "v3_input"
            v2_input = root / "v2_input"
            _write_v3_input(
                v3_input,
                [
                    {
                        "opcode": "ADD_STAT_FLAT",
                        "target": "Dexterity",
                        "param_f32": 5.0,
                    }
                ],
            )
            _write_v2_input(v2_input)

            for name, input_dir in (
                ("v3", v3_input),
                ("v2", v2_input),
            ):
                bin_a = root / f"{name}_a.bin"
                debug_a = root / f"{name}_a.debug.json"
                bin_b = root / f"{name}_b.bin"
                debug_b = root / f"{name}_b.debug.json"
                args_a = [
                    "--input-dir",
                    str(input_dir),
                    "--output-bin",
                    str(bin_a),
                    "--output-debug",
                    str(debug_a),
                ]
                args_b = [
                    "--input-dir",
                    str(input_dir),
                    "--output-bin",
                    str(bin_b),
                    "--output-debug",
                    str(debug_b),
                ]
                result_a = _run_script("gen_modifier_runtime.py", args_a)
                result_b = _run_script("gen_modifier_runtime.py", args_b)
                self.assertEqual(result_a.returncode, 0, result_a.stderr)
                self.assertEqual(result_b.returncode, 0, result_b.stderr)
                self.assertEqual(bin_a.read_bytes(), bin_b.read_bytes())

                before_bytes = bin_a.read_bytes()
                before_mtime = bin_a.stat().st_mtime_ns
                debug_bytes = debug_a.read_bytes()
                debug_mtime = debug_a.stat().st_mtime_ns
                check_result = _run_script(
                    "gen_modifier_runtime.py", [*args_a, "--check"]
                )
                self.assertEqual(
                    check_result.returncode, 0, check_result.stderr
                )
                self.assertIn("Check passed", check_result.stdout)
                self.assertEqual(bin_a.read_bytes(), before_bytes)
                self.assertEqual(bin_a.stat().st_mtime_ns, before_mtime)
                self.assertEqual(debug_a.read_bytes(), debug_bytes)
                self.assertEqual(debug_a.stat().st_mtime_ns, debug_mtime)

            # v2 资产新字段默认补 0，target 仍按 param_u32 映射。
            v2_blob = (root / "v2_a.bin").read_bytes()
            v2_header = runtime_generator.HEADER_STRUCT.unpack_from(
                v2_blob, 0
            )
            self.assertEqual(v2_header[1], 3)
            record = runtime_generator.RECORD_STRUCT.unpack_from(v2_blob, 64)
            self.assertEqual(record[1], 7)
            filter_offset = v2_header[8]
            filter_fields = runtime_generator.FILTER_STRUCT.unpack_from(
                v2_blob, filter_offset
            )
            self.assertEqual(filter_fields[9:13], (0, 0, 0.0, 0))
            op_offset = v2_header[9]
            op_fields = runtime_generator.OP_STRUCT.unpack_from(
                v2_blob, op_offset
            )
            self.assertEqual(op_fields[:4], (0, 0, 9, 0))
            self.assertAlmostEqual(op_fields[4], 12.5, places=6)

            # 目标不一致时 --check 返回失败且不改写已有 .bin。
            drift_bin = root / "drift.bin"
            drift_bin.write_bytes(b"not-a-valid-blob")
            drift_mtime = drift_bin.stat().st_mtime_ns
            drift_result = _run_script(
                "gen_modifier_runtime.py",
                [
                    "--input-dir",
                    str(v3_input),
                    "--output-bin",
                    str(drift_bin),
                    "--check",
                ],
            )
            self.assertNotEqual(drift_result.returncode, 0)
            self.assertEqual(drift_bin.read_bytes(), b"not-a-valid-blob")
            self.assertEqual(drift_bin.stat().st_mtime_ns, drift_mtime)

    def _assert_cycle_rejected(
        self, ops: list[dict], expected_path: str
    ) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            input_dir = root / "input"
            _write_v3_input(input_dir, ops)
            with self.assertRaises(RuntimeError) as context:
                runtime_generator.compile_from_input(input_dir)
            self.assertIn(expected_path, str(context.exception))

            output_bin = root / "out.bin"
            output_debug = root / "out.debug.json"
            completed = _run_script(
                "gen_modifier_runtime.py",
                [
                    "--input-dir",
                    str(input_dir),
                    "--output-bin",
                    str(output_bin),
                    "--output-debug",
                    str(output_debug),
                ],
            )
            self.assertNotEqual(completed.returncode, 0)
            self.assertIn(expected_path, completed.stderr)
            self.assertFalse(output_bin.exists())

    def test_stat_convert_self_loop_rejected(self) -> None:
        self._assert_cycle_rejected(
            [
                {
                    "opcode": "STAT_CONVERT_TO_FLAT",
                    "target": "Dexterity",
                    "source": "Dexterity",
                    "param_f32": 1.0,
                }
            ],
            "Dexterity -> Dexterity",
        )

    def test_stat_convert_mutual_cycle_rejected(self) -> None:
        self._assert_cycle_rejected(
            [
                {
                    "opcode": "STAT_CONVERT_TO_FLAT",
                    "target": "PhysicalDamage",
                    "source": "Dexterity",
                    "param_f32": 1.0,
                },
                {
                    "opcode": "STAT_CONVERT_TO_PERCENT_ADD",
                    "target": "Dexterity",
                    "source": "PhysicalDamage",
                    "param_f32": 1.0,
                },
            ],
            "Dexterity -> PhysicalDamage -> Dexterity",
        )

    def test_stat_convert_two_hop_chain_warns(self) -> None:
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
            root = Path(temp_dir)
            input_dir = root / "input"
            _write_v3_input(input_dir, ops)
            output_bin = root / "out.bin"
            output_debug = root / "out.debug.json"
            completed = _run_script(
                "gen_modifier_runtime.py",
                [
                    "--input-dir",
                    str(input_dir),
                    "--output-bin",
                    str(output_bin),
                    "--output-debug",
                    str(output_debug),
                ],
            )
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertTrue(output_bin.exists())
            self.assertIn(
                "Dexterity -> PhysicalDamage -> Strength",
                completed.stderr,
            )
            self.assertIn("Pass 2 为单跳快照语义", completed.stderr)

    def test_stat_convert_unknown_stat_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            input_dir = Path(temp_dir) / "input"
            _write_v3_input(
                input_dir,
                [
                    {
                        "opcode": "STAT_CONVERT_TO_FLAT",
                        "target": "NotAStat",
                        "source": "Dexterity",
                        "param_f32": 1.0,
                    }
                ],
            )
            with self.assertRaises((ValueError, RuntimeError)):
                runtime_generator.compile_from_input(input_dir)

        with tempfile.TemporaryDirectory() as temp_dir:
            input_dir = Path(temp_dir) / "input"
            _write_v3_input(
                input_dir,
                [
                    {
                        "opcode": "STAT_CONVERT_TO_FLAT",
                        "target": "Dexterity",
                        "source": 999,
                        "param_f32": 1.0,
                    }
                ],
            )
            with self.assertRaises((ValueError, RuntimeError)) as context:
                runtime_generator.compile_from_input(input_dir)
            message = str(context.exception)
            self.assertIn("StatType out of range", message)
            self.assertIn("999", message)

    def test_non_convert_ops_do_not_join_graph(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            input_dir = root / "input"
            _write_v3_input(
                input_dir,
                [
                    {
                        "opcode": "ADD_STAT_FLAT",
                        "target": "Dexterity",
                        "source": "Dexterity",
                        "param_f32": 1.0,
                    },
                    {
                        "opcode": "DYNAMIC_SCALE_STAT_FLAT",
                        "target": "Dexterity",
                        "source": "CurrentMana",
                        "param_f32": 1.0,
                    },
                ],
            )
            blob, records = runtime_generator.compile_from_input(input_dir)
            self.assertEqual(len(blob) > 64, True)
            self.assertEqual(len(records), 1)

    def test_compile_rejects_opcode_operand_kind_mismatch(self) -> None:
        # M5：50/51 target 必须为 StatType，52-54 source 必须为 DynamicSourceKind。
        cases = [
            (
                {
                    "opcode": "STAT_CONVERT_TO_FLAT",
                    "target": "NotAStat",
                    "source": "Dexterity",
                    "param_f32": 1.0,
                },
                "StatType",
            ),
            (
                {
                    "opcode": "DYNAMIC_SCALE_STAT_FLAT",
                    "target": "Dexterity",
                    "source": "Dexterity",
                    "param_f32": 1.0,
                },
                "DynamicSourceKind",
            ),
            (
                {
                    "opcode": "ADD_STAT_FLAT",
                    "target": "NotAStat",
                    "param_f32": 1.0,
                },
                "unsupported target",
            ),
        ]
        for op, expected in cases:
            with self.subTest(opcode=op["opcode"], expected=expected):
                with tempfile.TemporaryDirectory() as temp_dir:
                    input_dir = Path(temp_dir) / "input"
                    _write_v3_input(input_dir, [op])
                    with self.assertRaises((ValueError, RuntimeError)) as context:
                        runtime_generator.compile_from_input(input_dir)
                    self.assertIn(expected, str(context.exception))

    def test_compile_rejects_invalid_reserved_filter_and_duplicate_id(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            input_dir = Path(temp_dir) / "input"
            _write_v3_input(input_dir, [])
            record_path = input_dir / "status_skill_modifiers.json"
            payload = json.loads(record_path.read_text(encoding="utf-8"))
            payload["records"][0]["filters"]["reserved_filter"] = 1
            _write_json(record_path, payload)
            with self.assertRaises(ValueError) as context:
                runtime_generator.compile_from_input(input_dir)
            self.assertIn("reserved_filter must be 0", str(context.exception))

        with tempfile.TemporaryDirectory() as temp_dir:
            input_dir = Path(temp_dir) / "input"
            _write_v3_input(input_dir, [])
            record_path = input_dir / "status_skill_modifiers.json"
            payload = json.loads(record_path.read_text(encoding="utf-8"))
            duplicate = dict(payload["records"][0])
            payload["records"].append(duplicate)
            _write_json(record_path, payload)
            with self.assertRaises(ValueError) as context:
                runtime_generator.compile_from_input(input_dir)
            self.assertIn("duplicate modifier record id 7001", str(context.exception))

    def test_validate_json_accepts_schema_2_and_3(self) -> None:
        v2_payload = {
            "schema_version": 2,
            "domain": "equipment",
            "records": [
                {
                    "id": 1,
                    "domain": "equipment",
                    "priority": 1,
                    "filters": {
                        "profession_mask": 0,
                        "required_skill_tags_all": 0,
                        "forbidden_skill_tags_any": 0,
                        "weapon_class_mask": 0xFFFFFFFF,
                        "equip_slot_mask": 0,
                        "skill_id_whitelist": [],
                        "node_id_whitelist": [],
                    },
                    "constraints": {
                        "exclusive_group": 0,
                        "max_active": 1,
                    },
                    "ops": [
                        {
                            "opcode": "ADD_STAT_FLAT",
                            "target": "damage",
                            "param_u32": 9,
                            "param_f32": 1.0,
                        }
                    ],
                }
            ],
        }
        v3_payload = {
            "schema_version": 3,
            "domain": "status_skill",
            "records": [
                {
                    "id": 3003,
                    "priority": 1,
                    "filters": {
                        "required_status_skill_id": 3003,
                        "condition_flags": ["LowHealth"],
                        "condition_threshold": 0.5,
                        "reserved_filter": 0,
                    },
                    "ops": [
                        {
                            "opcode": "DYNAMIC_SCALE_STAT_PERCENT_ADD",
                            "flags": ["ScaleByDynamicSource"],
                            "target": "PhysicalDamage",
                            "source": "MissingHpPercent",
                            "param_f32": 0.01,
                        }
                    ],
                }
            ],
        }
        with tempfile.TemporaryDirectory() as temp_dir:
            path = (
                Path(temp_dir)
                / "assets/data/modifier_v2/status_skill_modifiers.json"
            )
            self.assertEqual(
                validate_json._validate_modifier_record_file(path, v2_payload),
                [],
            )
            self.assertEqual(
                validate_json._validate_modifier_record_file(path, v3_payload),
                [],
            )
            invalid = dict(v3_payload)
            invalid["schema_version"] = 4
            errors = validate_json._validate_modifier_record_file(path, invalid)
            self.assertTrue(errors)
            self.assertTrue(
                any("schema_version" in error for error in errors), errors
            )

    def test_validate_json_catalog_accepts_schema_3(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            _write_v3_input(root, [])
            catalog_path = root / "modifier_catalog.json"
            catalog = json.loads(catalog_path.read_text(encoding="utf-8"))
            self.assertEqual(
                validate_json._validate_modifier_catalog(catalog_path, catalog),
                [],
            )
            catalog["schema_version"] = 4
            errors = validate_json._validate_modifier_catalog(
                catalog_path, catalog
            )
            self.assertTrue(errors)

    def test_v2_shim_exports_and_cli_passthrough(self) -> None:
        self.assertEqual(
            v2_shim.OPCODE_VALUES, runtime_generator.OPCODE_VALUES
        )
        self.assertEqual(v2_shim.OPCODE_VALUES["STAT_CONVERT_TO_FLAT"], 50)
        self.assertEqual(
            v2_shim.OPCODE_VALUES["DYNAMIC_SCALE_STAT_PERCENT_MULT"], 54
        )
        self.assertIs(callable(v2_shim.main), True)

        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            input_dir = root / "input"
            _write_v3_input(
                input_dir,
                [
                    {
                        "opcode": "ADD_STAT_FLAT",
                        "target": "Armor",
                        "param_f32": 1.0,
                    }
                ],
            )
            output_bin = root / "out.bin"
            output_debug = root / "out.debug.json"
            args = [
                "--input-dir",
                str(input_dir),
                "--output-bin",
                str(output_bin),
                "--output-debug",
                str(output_debug),
            ]
            completed = _run_script("gen_modifier_runtime_v2.py", args)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertTrue(output_bin.exists())
            compiled_blob, _ = runtime_generator.compile_from_input(input_dir)
            self.assertEqual(output_bin.read_bytes(), compiled_blob)

            check_result = _run_script(
                "gen_modifier_runtime_v2.py", [*args, "--check"]
            )
            self.assertEqual(
                check_result.returncode, 0, check_result.stderr
            )
            self.assertIn("Check passed", check_result.stdout)

            determinism = _run_script(
                "gen_modifier_runtime_v2.py",
                [*args, "--check-determinism"],
            )
            self.assertEqual(determinism.returncode, 0, determinism.stderr)
            self.assertIn("determinism: ok", determinism.stdout)


if __name__ == "__main__":
    unittest.main()
