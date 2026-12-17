"""YOG 离线导入脚本与脱敏夹具回归测试。"""

from __future__ import annotations

import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import msgpack


REPO_ROOT = Path(__file__).resolve().parent.parent.parent
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import import_yog_skill_template as yog_import  # noqa: E402


SCRIPT_PATH = SCRIPTS_DIR / "import_yog_skill_template.py"
FIXTURE_ROOT = REPO_ROOT / "tests" / "fixtures" / "yog_mock"
MSGPACK_FIXTURE_ROOT = REPO_ROOT / "tests" / "fixtures" / "yog_mock_msgpack"


def _msgpack_document() -> dict[str, object]:
    """构造最小真实结构 MessagePack 规则图对象（仅合成内容）。"""
    return {
        "name": "msgpack_skill",
        "triggers": {
            "triggers": [
                {
                    "priority": 1,
                    "key": "msgpack_trigger",
                    "name": "msgpack_skill",
                    "desc": "离线合成触发器",
                    "actions": [
                        [1, {"key": "msgpack_common", "values": []}]
                    ],
                }
            ]
        },
        "commons": {
            "actions": [
                {
                    "scope": 0,
                    "key": "msgpack_common",
                    "name": "fireBallBounce",
                    "action": [[2, {"key": "leaf_common", "values": 1}]],
                },
                {
                    "scope": 0,
                    "key": "leaf_common",
                    "name": "leaf_action",
                    "action": [],
                },
            ]
        },
        "components": [],
    }


def _clean_env(overrides: dict[str, str] | None = None) -> dict[str, str]:
    """返回移除了外部 YOG 环境变量后再叠加指定覆盖值的环境字典。"""
    env = os.environ.copy()
    env.pop(yog_import.ENV_VAR_NAME, None)
    if overrides:
        env.update(overrides)
    return env


def _run_cli(
    args: list[str],
    env_overrides: dict[str, str] | None = None,
) -> subprocess.CompletedProcess[bytes]:
    """运行导入脚本子进程并保留原始字节输出以验证 UTF-8 编码。"""
    return subprocess.run(
        [sys.executable, str(SCRIPT_PATH), *args],
        cwd=REPO_ROOT,
        env=_clean_env(env_overrides),
        capture_output=True,
        check=False,
    )


def _write_tree_file(root: Path, relative_path: str, content: str) -> None:
    """在临时源目录中写入 UTF-8 文件并创建父目录。"""
    path = root / relative_path
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")


def _write_tree_bytes(root: Path, relative_path: str, content: bytes) -> None:
    """在临时源目录中写入原始字节并创建父目录。"""
    path = root / relative_path
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content)


def _create_minimal_source(
    root: Path,
    *,
    table_rows: str | None = None,
    graph_body: str | None = None,
) -> None:
    """生成仅含最小 tables/graphs 结构、用于错误与优先级测试的临时源目录。"""
    (root / "tables").mkdir(parents=True, exist_ok=True)
    (root / "graphs").mkdir(parents=True, exist_ok=True)
    if table_rows is not None:
        _write_tree_file(
            root,
            "tables/tpl_env_only.txt",
            f"<table>{table_rows}</table>\n",
        )
    if graph_body is not None:
        _write_tree_file(
            root,
            "graphs/mock_env.bin",
            f'<rule _wid="mock_env"><triggers>{graph_body}</triggers>'
            "<commons /><components /></rule>\n",
        )


class YogImportMockTest(unittest.TestCase):
    """覆盖导入脚本 API、CLI、错误路径与离线契约。"""

    def setUp(self) -> None:
        # 测试开始时显式清理外部环境变量，避免依赖本机未入库的解包目录。
        patcher = mock.patch.dict(os.environ, {}, clear=False)
        patcher.start()
        self.addCleanup(patcher.stop)
        os.environ.pop(yog_import.ENV_VAR_NAME, None)

    def test_resolve_source_root_precedence_and_missing_error(self) -> None:
        self.assertEqual(
            yog_import.resolve_source_root(
                "cli-root", {yog_import.ENV_VAR_NAME: "env-root"}
            ),
            Path("cli-root"),
        )
        self.assertEqual(
            yog_import.resolve_source_root(
                None, {yog_import.ENV_VAR_NAME: "env-root"}
            ),
            Path("env-root"),
        )
        with self.assertRaises(ValueError) as context:
            yog_import.resolve_source_root(None, {})
        message = str(context.exception)
        self.assertIn("--source-root", message)
        self.assertIn("NMD_YOG_EXTRACT", message)

    def test_offline_fixture_runs_when_env_unset(self) -> None:
        self.assertNotIn(yog_import.ENV_VAR_NAME, os.environ)
        result = yog_import.extract_skill_closure(FIXTURE_ROOT, "mock_skill")
        self.assertEqual(result["query"]["mode"], "keyword")
        self.assertEqual(result["query"]["value"], "mock_skill")
        self.assertGreaterEqual(len(result["tables"]), 1)

    def test_extract_by_keyword(self) -> None:
        result = yog_import.extract_skill_closure(FIXTURE_ROOT, "mock_skill")

        tables = result["tables"]
        self.assertEqual(len(tables), 1)
        table = tables[0]
        self.assertEqual(table["table"], "tpl_mock_skill.txt")
        self.assertEqual(table["relative_path"], "tables/tpl_mock_skill.txt")
        self.assertEqual(table["row_id"], "1001")
        self.assertEqual(table["fields"]["id"], "1001")
        self.assertEqual(table["fields"]["name"], "mock_skill")
        self.assertEqual(table["fields"]["note"], "离线合成夹具记录")
        serialized = json.dumps(result, ensure_ascii=False, sort_keys=True)
        self.assertNotIn("unrelated_entry", serialized)

        triggers = result["triggers"]
        self.assertEqual(len(triggers), 1)
        trigger = triggers[0]
        self.assertEqual(trigger["graph"], "mock_skill.bin")
        self.assertEqual(trigger["relative_path"], "graphs/mock_skill.bin")
        self.assertEqual(trigger["key"], "7")
        self.assertEqual(trigger["name"], "mock_skill trigger 1001")
        self.assertEqual(trigger["use_action_keys"], ["mock_arrow"])

        self.assertEqual(result["matched_common_actions"], [])
        self.assertEqual(
            result["closure_common_action_keys"],
            ["mock_arrow", "mock_chain", "mock_leaf"],
        )
        closure_records = result["common_action_closure"]
        closure_keys = [record["key"] for record in closure_records]
        self.assertEqual(closure_keys, ["mock_arrow", "mock_chain", "mock_leaf"])
        self.assertEqual(len(closure_keys), len(set(closure_keys)))
        by_key = {record["key"]: record for record in closure_records}
        self.assertEqual(by_key["mock_arrow"]["use_action_keys"], ["mock_chain"])
        self.assertEqual(by_key["mock_chain"]["use_action_keys"], ["mock_leaf"])
        self.assertEqual(by_key["mock_leaf"]["use_action_keys"], [])
        self.assertIn("suggested_delivery_kind", by_key["mock_arrow"])
        self.assertIsNone(by_key["mock_arrow"]["suggested_delivery_kind"])
        self.assertEqual(result["unresolved_use_action_keys"], [])
        self.assertEqual(result["cycles"], [])

        upper_result = yog_import.extract_skill_closure(FIXTURE_ROOT, "MOCK_SKILL")
        self.assertEqual(upper_result["tables"], result["tables"])
        self.assertEqual(upper_result["triggers"], result["triggers"])

    def test_extract_by_skill_id(self) -> None:
        result = yog_import.extract_skill_closure(
            FIXTURE_ROOT, "1001", match_mode="skill_id"
        )
        self.assertEqual(result["query"], {"mode": "skill_id", "value": "1001"})
        self.assertEqual(len(result["tables"]), 1)
        self.assertEqual(result["tables"][0]["fields"]["id"], "1001")
        self.assertEqual(len(result["triggers"]), 1)
        self.assertEqual(result["triggers"][0]["key"], "7")
        self.assertEqual(
            result["closure_common_action_keys"],
            ["mock_arrow", "mock_chain", "mock_leaf"],
        )

        exact_other = yog_import.extract_skill_closure(
            FIXTURE_ROOT, "2002", match_mode="skill_id"
        )
        self.assertEqual(len(exact_other["tables"]), 1)
        self.assertEqual(exact_other["tables"][0]["fields"]["name"], "unrelated_entry")
        self.assertEqual(exact_other["triggers"], [])
        self.assertEqual(exact_other["common_action_closure"], [])

        partial = yog_import.extract_skill_closure(
            FIXTURE_ROOT, "100", match_mode="skill_id"
        )
        self.assertEqual(partial["tables"], [])
        self.assertEqual(partial["triggers"], [])
        self.assertEqual(partial["matched_common_actions"], [])

    def test_closure_cycle_is_bounded_and_reported(self) -> None:
        result = yog_import.extract_skill_closure(FIXTURE_ROOT, "mock_cycle_a")
        self.assertEqual(
            result["closure_common_action_keys"],
            ["mock_cycle_a", "mock_cycle_b"],
        )
        self.assertEqual(result["cycles"], [["mock_cycle_a", "mock_cycle_b"]])
        closure_keys = [
            record["key"] for record in result["common_action_closure"]
        ]
        self.assertEqual(len(closure_keys), len(set(closure_keys)))
        self.assertEqual(
            set(closure_keys), {"mock_cycle_a", "mock_cycle_b"}
        )

    def test_closure_reports_unresolved_use_action_key(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            _create_minimal_source(
                root,
                table_rows="",
                graph_body=(
                    '<trigger key="7" name="mock_skill trigger">'
                    '<use-action key="mock_missing" /></trigger>'
                ),
            )
            result = yog_import.extract_skill_closure(root, "mock_skill")
            self.assertEqual(result["closure_common_action_keys"], [])
            self.assertEqual(
                result["unresolved_use_action_keys"], ["mock_missing"]
            )

    def test_prototype_delivery_kind_suggestions(self) -> None:
        self.assertEqual(
            yog_import.suggest_delivery_kind("survivorArrowStrike"),
            "Projectile",
        )
        self.assertEqual(
            yog_import.suggest_delivery_kind("fireBallBounce"), "Skyfall"
        )
        self.assertEqual(
            yog_import.suggest_delivery_kind("roguelightingFork"), "Chain"
        )
        self.assertIsNone(yog_import.suggest_delivery_kind("mock_unknown"))
        allowed = {
            "Nova",
            "Projectile",
            "Boomerang",
            "Chain",
            "Skyfall",
            "GroundField",
            "Orbit",
            "Beam",
            "SelfStatus",
            "Restore",
        }
        self.assertTrue(
            set(yog_import.PROTOTYPE_DELIVERY_KIND_MAP.values()) <= allowed
        )

    def test_output_is_deterministic_and_contains_no_absolute_source_path(
        self,
    ) -> None:
        first = yog_import.extract_skill_closure(FIXTURE_ROOT, "mock_skill")
        second = yog_import.extract_skill_closure(FIXTURE_ROOT, "mock_skill")
        first_text = json.dumps(first, ensure_ascii=False, sort_keys=True)
        second_text = json.dumps(second, ensure_ascii=False, sort_keys=True)
        self.assertEqual(first_text, second_text)

        absolute_forms = {
            str(FIXTURE_ROOT),
            str(FIXTURE_ROOT.resolve()),
            str(REPO_ROOT),
            str(REPO_ROOT.resolve()),
        }
        for absolute_form in absolute_forms:
            self.assertNotIn(absolute_form, first_text)
        for group_name in (
            "tables",
            "triggers",
            "matched_common_actions",
            "common_action_closure",
        ):
            for record in first[group_name]:
                self.assertFalse(Path(record["relative_path"]).is_absolute())
                self.assertNotIn(":", record["relative_path"])

        process_one = _run_cli(
            ["--source-root", str(FIXTURE_ROOT), "--keyword", "mock_skill"]
        )
        process_two = _run_cli(
            ["--source-root", str(FIXTURE_ROOT), "--keyword", "mock_skill"]
        )
        self.assertEqual(process_one.returncode, 0)
        self.assertEqual(process_one.stdout, process_two.stdout)

    def test_cli_stdout_json(self) -> None:
        process = _run_cli(
            ["--source-root", str(FIXTURE_ROOT), "--keyword", "mock_skill"]
        )
        self.assertEqual(process.returncode, 0, process.stderr.decode("utf-8"))
        stdout_text = process.stdout.decode("utf-8")
        payload = json.loads(stdout_text)
        self.assertEqual(payload["query"]["value"], "mock_skill")
        self.assertEqual(payload["tables"][0]["fields"]["id"], "1001")
        self.assertEqual(payload["triggers"][0]["key"], "7")
        self.assertEqual(
            payload["closure_common_action_keys"],
            ["mock_arrow", "mock_chain", "mock_leaf"],
        )
        self.assertIn("离线合成夹具记录", stdout_text)
        self.assertNotIn(str(FIXTURE_ROOT), stdout_text)

    def test_cli_output_file_is_utf8_and_parseable(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            output_path = Path(temp_dir) / "nested" / "closure.json"
            process = _run_cli(
                [
                    "--source-root",
                    str(FIXTURE_ROOT),
                    "--skill-id",
                    "1001",
                    "--output",
                    str(output_path),
                ]
            )
            self.assertEqual(process.returncode, 0, process.stderr.decode("utf-8"))
            self.assertEqual(process.stdout, b"")
            raw_bytes = output_path.read_bytes()
            self.assertNotIn(b"\r\n", raw_bytes)
            payload = json.loads(raw_bytes.decode("utf-8"))
            expected = yog_import.extract_skill_closure(
                FIXTURE_ROOT, "1001", match_mode="skill_id"
            )
            self.assertEqual(payload, expected)

    def test_cli_env_fallback_and_source_root_precedence(self) -> None:
        env_process = _run_cli(
            ["--keyword", "mock_skill"],
            env_overrides={yog_import.ENV_VAR_NAME: str(FIXTURE_ROOT)},
        )
        self.assertEqual(
            env_process.returncode, 0, env_process.stderr.decode("utf-8")
        )
        env_payload = json.loads(env_process.stdout.decode("utf-8"))
        self.assertEqual(env_payload["tables"][0]["fields"]["id"], "1001")

        with tempfile.TemporaryDirectory() as temp_dir:
            env_root = Path(temp_dir) / "mock_env_root"
            _create_minimal_source(
                env_root,
                table_rows=(
                    "<row><id>9999</id><name>mock_skill</name></row>"
                ),
                graph_body="",
            )
            precedence_process = _run_cli(
                [
                    "--source-root",
                    str(FIXTURE_ROOT),
                    "--keyword",
                    "mock_skill",
                ],
                env_overrides={yog_import.ENV_VAR_NAME: str(env_root)},
            )
            self.assertEqual(
                precedence_process.returncode,
                0,
                precedence_process.stderr.decode("utf-8"),
            )
            precedence_payload = json.loads(
                precedence_process.stdout.decode("utf-8")
            )
            self.assertEqual(
                precedence_payload["tables"][0]["table"], "tpl_mock_skill.txt"
            )
            self.assertEqual(precedence_payload["tables"][0]["fields"]["id"], "1001")

    def test_cli_missing_source_root_and_bad_arguments_fail(self) -> None:
        missing_root = _run_cli(["--keyword", "mock_skill"])
        self.assertNotEqual(missing_root.returncode, 0)
        stderr_text = missing_root.stderr.decode("utf-8")
        self.assertIn("--source-root", stderr_text)
        self.assertIn("NMD_YOG_EXTRACT", stderr_text)

        no_query = _run_cli(["--source-root", str(FIXTURE_ROOT)])
        self.assertNotEqual(no_query.returncode, 0)

        both_queries = _run_cli(
            [
                "--source-root",
                str(FIXTURE_ROOT),
                "--skill-id",
                "1001",
                "--keyword",
                "mock_skill",
            ]
        )
        self.assertNotEqual(both_queries.returncode, 0)

        empty_keyword = _run_cli(
            ["--source-root", str(FIXTURE_ROOT), "--keyword", "   "]
        )
        self.assertNotEqual(empty_keyword.returncode, 0)

    def test_missing_directories_and_malformed_xml_errors(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            with self.assertRaises(yog_import.YogImportError) as dir_error:
                yog_import.extract_skill_closure(root, "mock_skill")
            self.assertIn("tables", str(dir_error.exception))
            self.assertIn("graphs", str(dir_error.exception))

            (root / "tables").mkdir()
            with self.assertRaises(yog_import.YogImportError) as graph_dir_error:
                yog_import.extract_skill_closure(root, "mock_skill")
            self.assertIn("graphs", str(graph_dir_error.exception))

    def test_malformed_table_and_graph_xml_fail_with_relative_path(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            _create_minimal_source(root)
            _write_tree_file(root, "tables/bad_table.txt", "<table><row>")
            with self.assertRaises(yog_import.YogImportError) as table_error:
                yog_import.extract_skill_closure(root, "mock_skill")
            message = str(table_error.exception)
            self.assertIn("malformed XML", message)
            self.assertIn("tables/bad_table.txt", message)
            self.assertNotIn(str(root), message)

        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            _create_minimal_source(root)
            _write_tree_file(root, "graphs/bad_graph.bin", "not xml at all")
            with self.assertRaises(yog_import.YogImportError) as graph_error:
                yog_import.extract_skill_closure(root, "mock_skill")
            message = str(graph_error.exception)
            # 非 XML 内容按 MessagePack 解析，错误必须带相对路径且不泄漏临时根路径。
            self.assertIn("malformed MessagePack", message)
            self.assertIn("graphs/bad_graph.bin", message)
            self.assertNotIn(str(root), message)

            cli_process = _run_cli(
                ["--source-root", str(root), "--keyword", "mock_skill"]
            )
            self.assertNotEqual(cli_process.returncode, 0)
            self.assertIn(
                "graphs/bad_graph.bin",
                cli_process.stderr.decode("utf-8"),
            )

        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            _create_minimal_source(root)
            _write_tree_file(root, "graphs/wrong_root.xml", "<not-rule />")
            with self.assertRaises(yog_import.YogImportError) as root_error:
                yog_import.extract_skill_closure(root, "mock_skill")
            self.assertIn("expected <rule>", str(root_error.exception))

    def test_msgpack_fixture_import_and_offline_notice(self) -> None:
        result = yog_import.extract_skill_closure(
            MSGPACK_FIXTURE_ROOT, "msgpack_skill"
        )
        self.assertEqual(result["notice"], "仅离线参考，不入正式资产")
        self.assertEqual(result["query"]["value"], "msgpack_skill")
        self.assertEqual(len(result["tables"]), 1)
        self.assertEqual(result["tables"][0]["fields"]["id"], "9001")
        self.assertEqual(len(result["triggers"]), 1)
        trigger = result["triggers"][0]
        self.assertEqual(trigger["key"], "msgpack_trigger")
        self.assertEqual(
            trigger["use_action_keys"], ["msgpack_common", "nested_common"]
        )
        self.assertNotIn("actions", trigger["attributes"])
        # definition_xml 保留字段名，MessagePack 内容为稳定 JSON 文本。
        self.assertTrue(trigger["definition_xml"].startswith("{"))
        self.assertIn("msgpack_common", result["closure_common_action_keys"])
        self.assertIn("nested_common", result["closure_common_action_keys"])
        self.assertEqual(result["unresolved_use_action_keys"], [])
        self.assertEqual(
            result["suggested_delivery_kinds"].get("msgpack_common"),
            "Skyfall",
        )

    def test_msgpack_graph_compatible_with_legacy_xml_graph(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            (root / "tables").mkdir()
            (root / "graphs").mkdir()
            legacy_graph = (FIXTURE_ROOT / "graphs" / "mock_skill.bin").read_bytes()
            legacy_table = (
                FIXTURE_ROOT / "tables" / "tpl_mock_skill.txt"
            ).read_bytes()
            _write_tree_bytes(root, "tables/tpl_mock_skill.txt", legacy_table)
            _write_tree_bytes(root, "graphs/legacy_mock.bin", legacy_graph)
            _write_tree_bytes(
                root,
                "graphs/msgpack_mock.bin",
                msgpack.packb(_msgpack_document(), use_bin_type=True),
            )
            result = yog_import.extract_skill_closure(root, "mock_skill")
            graph_paths = {item["relative_path"] for item in result["triggers"]}
            self.assertIn("graphs/legacy_mock.bin", graph_paths)
            msgpack_result = yog_import.extract_skill_closure(
                root, "msgpack_skill"
            )
            self.assertEqual(
                [item["key"] for item in msgpack_result["triggers"]],
                ["msgpack_trigger"],
            )
            self.assertEqual(
                msgpack_result["closure_common_action_keys"],
                ["leaf_common", "msgpack_common"],
            )

    def test_multi_version_tables_select_largest_payload(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            _create_minimal_source(root)
            _write_tree_file(
                root,
                "tables/tpl_multi.1.txt",
                "<table><row><id>1</id><name>v1_row</name></row></table>\n",
            )
            _write_tree_file(
                root,
                "tables/tpl_multi.2.txt",
                "<table><row><id>2</id><name>preferred_row</name>"
                "<note>最大全量版本</note></row></table>\n",
            )
            _write_tree_file(
                root,
                "tables/tpl_multi.10.txt",
                "<table><row><id>10</id><name>v10_row</name></row></table>\n",
            )
            result = yog_import.extract_skill_closure(root, "preferred_row")
            self.assertEqual(
                [row["table"] for row in result["tables"]],
                ["tpl_multi.2.txt"],
            )
            self.assertEqual(len(result["table_selection"]), 1)
            selection = result["table_selection"][0]
            self.assertEqual(selection["base"], "tpl_multi")
            self.assertEqual(selection["selected"], "tpl_multi.2.txt")
            self.assertEqual(selection["selected_version"], 2)
            self.assertEqual(
                [item["table"] for item in selection["skipped"]],
                ["tpl_multi.1.txt", "tpl_multi.10.txt"],
            )

    def test_malformed_msgpack_shapes_report_relative_path(self) -> None:
        cases = [
            (
                b"\xc1",
                "malformed MessagePack",
            ),
            (
                msgpack.packb([1, 2], use_bin_type=True),
                "root must be a mapping",
            ),
            (
                msgpack.packb(
                    {"triggers": {}, "commons": {"actions": []}},
                    use_bin_type=True,
                ),
                "missing triggers.triggers list",
            ),
            (
                msgpack.packb(
                    {
                        "triggers": {"triggers": [1]},
                        "commons": {"actions": []},
                    },
                    use_bin_type=True,
                ),
                "triggers.triggers[0] must be a mapping",
            ),
            (
                msgpack.packb(
                    {
                        "triggers": {"triggers": []},
                        "commons": {"actions": "bad"},
                    },
                    use_bin_type=True,
                ),
                "missing commons.actions list",
            ),
        ]
        for content, expected in cases:
            with self.subTest(expected=expected):
                with tempfile.TemporaryDirectory() as temp_dir:
                    root = Path(temp_dir)
                    _create_minimal_source(root)
                    _write_tree_bytes(root, "graphs/bad_msgpack.bin", content)
                    with self.assertRaises(
                        yog_import.YogImportError
                    ) as error:
                        yog_import.extract_skill_closure(root, "mock_skill")
                    message = str(error.exception)
                    self.assertIn(expected, message)
                    self.assertIn("graphs/bad_msgpack.bin", message)
                    self.assertNotIn(str(root), message)

    def test_script_source_has_no_hardcoded_personal_paths(self) -> None:
        source_text = SCRIPT_PATH.read_text(encoding="utf-8")
        self.assertEqual(yog_import.ENV_VAR_NAME, "NMD_YOG_EXTRACT")
        for forbidden in (
            "C:\\Users",
            "C:/Users",
            "AppData",
            "opencode",
            "yog_extract",
            "\\Temp\\",
            "/tmp/",
        ):
            self.assertNotIn(forbidden, source_text)
        self.assertIsNone(re.search(r"[A-Za-z]:[\\/]", source_text))


if __name__ == "__main__":
    unittest.main()
