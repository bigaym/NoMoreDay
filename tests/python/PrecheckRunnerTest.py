"""run_prechecks.py 缓存、失效与失败聚合的自测。"""

from __future__ import annotations

import contextlib
import importlib.util
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock


REPO_ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = REPO_ROOT / "scripts" / "run_prechecks.py"
SPEC = importlib.util.spec_from_file_location("run_prechecks", MODULE_PATH)
assert SPEC is not None and SPEC.loader is not None
run_prechecks = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = run_prechecks
SPEC.loader.exec_module(run_prechecks)


class PrecheckRunnerTest(unittest.TestCase):
    """验证 T8 约定中的缓存命中、输入失效、产物失效、强制重跑与失败聚合。"""

    def setUp(self) -> None:
        self._temp_dir = tempfile.TemporaryDirectory(prefix="nmd_precheck_")
        self.root = Path(self._temp_dir.name)
        self._prepare_fixture(failing=())

    def tearDown(self) -> None:
        self._temp_dir.cleanup()

    def _prepare_fixture(self, failing: set[str]) -> None:
        """创建隔离的仓库夹具与检查/生成脚本。"""
        scripts_dir = self.root / "scripts"
        scripts_dir.mkdir(parents=True, exist_ok=True)
        (self.root / "src").mkdir(exist_ok=True)
        (self.root / "assets" / "generated").mkdir(parents=True, exist_ok=True)
        (self.root / "calls").mkdir(exist_ok=True)
        (self.root / "src" / "a.txt").write_text("a1\n", encoding="utf-8")
        (self.root / "src" / "b.txt").write_text("b1\n", encoding="utf-8")
        (self.root / "src" / "c.txt").write_text("c1\n", encoding="utf-8")
        (self.root / "gen_source.txt").write_text("v1", encoding="utf-8")

        generation_script = scripts_dir / "fixture_generate.py"
        generation_script.write_text(
            "import sys\n"
            "from pathlib import Path\n"
            "with Path('calls/gen.log').open('a', encoding='utf-8') as log:\n"
            "    log.write('gen\\n')\n"
            "rc_path = Path('gen_rc.txt')\n"
            "if rc_path.exists() and rc_path.read_text(encoding='utf-8').strip():\n"
            "    sys.exit(int(rc_path.read_text(encoding='utf-8').strip()))\n"
            "out = Path('assets/generated/out.bin')\n"
            "out.write_text(Path('gen_source.txt').read_text(encoding='utf-8'), encoding='utf-8')\n",
            encoding="utf-8",
        )

        for name in ("check_a", "check_b", "check_c"):
            script = scripts_dir / f"{name}.py"
            failed = name in failing
            body = (
                "import sys\n"
                "from pathlib import Path\n"
                f"with Path('calls/{name}.log').open('a', encoding='utf-8') as log:\n"
                f"    log.write('{name}\\n')\n"
            )
            if failed:
                body += f"print('{name} failed')\n"
            body += f"sys.exit({2 if failed else 0})\n"
            script.write_text(body, encoding="utf-8")

    @contextlib.contextmanager
    def _patched(self):
        generation_specs = (
            run_prechecks.CheckSpec(
                name="generate_fixture",
                label="Generate fixture artifact",
                command=("scripts/fixture_generate.py",),
            ),
        )
        read_specs = (
            run_prechecks.CheckSpec(
                name="check_a",
                label="Check A",
                command=("scripts/check_a.py",),
                inputs=("src/a.txt",),
            ),
            run_prechecks.CheckSpec(
                name="check_b",
                label="Check B",
                command=("scripts/check_b.py",),
                inputs=("src/b.txt",),
            ),
            run_prechecks.CheckSpec(
                name="check_c",
                label="Check C",
                command=("scripts/check_c.py",),
                inputs=("src/c.txt",),
            ),
        )
        with mock.patch.multiple(
            run_prechecks,
            GENERATION_SPECS=generation_specs,
            READ_ONLY_SPECS=read_specs,
            CODE_ROOTS=("scripts",),
            GENERATED_PATTERNS=("assets/generated/out.bin",),
        ):
            yield

    def _run(self, *extra_args: str) -> tuple[int, str, str]:
        stdout = io.StringIO()
        stderr = io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            returncode = run_prechecks.main(
                [
                    "--repo-root",
                    str(self.root),
                    "--build-dir",
                    "test-build",
                    *extra_args,
                ]
            )
        return returncode, stdout.getvalue(), stderr.getvalue()

    def _call_counts(self) -> dict[str, int]:
        counts: dict[str, int] = {"gen": 0, "check_a": 0, "check_b": 0, "check_c": 0}
        for name in counts:
            log_path = self.root / "calls" / f"{name}.log"
            if log_path.exists():
                counts[name] = len(
                    [line for line in log_path.read_text(encoding="utf-8").splitlines() if line.strip()]
                )
        return counts

    def _rerun_checks(self, before: dict[str, int]) -> list[str]:
        after = self._call_counts()
        return sorted(name for name in ("check_a", "check_b", "check_c") if after[name] > before[name])

    def _cache_path(self) -> Path:
        return self.root / "test-build" / ".precheck_cache.json"

    def test_cache_hit_skips_readonly_checks_but_always_runs_generation(self) -> None:
        with self._patched():
            code, stdout, _ = self._run()
            self.assertEqual(code, 0)
            self.assertEqual(sorted(self._rerun_checks({k: 0 for k in self._call_counts()})), ["check_a", "check_b", "check_c"])
            self.assertIn("[Precheck] OK: Check A", stdout)

            before = self._call_counts()
            code, stdout, _ = self._run()
            self.assertEqual(code, 0)
            self.assertEqual(self._rerun_checks(before), [])
            self.assertEqual(self._call_counts()["gen"], 2)
            self.assertEqual(stdout.count("[CACHE HIT]"), 3)
            self.assertTrue(self._cache_path().is_file())

    def test_changed_input_invalidates_only_affected_check(self) -> None:
        with self._patched():
            self.assertEqual(self._run()[0], 0)
            (self.root / "src" / "a.txt").write_text("a1 changed\n", encoding="utf-8")

            before = self._call_counts()
            code, stdout, _ = self._run()
            self.assertEqual(code, 0)
            self.assertEqual(self._rerun_checks(before), ["check_a"])
            self.assertIn("[Precheck] OK: Check A", stdout)
            self.assertIn("[CACHE HIT] Check B", stdout)
            self.assertIn("[CACHE HIT] Check C", stdout)

    def test_changed_generated_output_invalidates_all_checks(self) -> None:
        with self._patched():
            self.assertEqual(self._run()[0], 0)
            (self.root / "gen_source.txt").write_text("v2", encoding="utf-8")

            before = self._call_counts()
            code, _, _ = self._run()
            self.assertEqual(code, 0)
            self.assertEqual(self._rerun_checks(before), ["check_a", "check_b", "check_c"])

    def test_force_reruns_all_checks(self) -> None:
        with self._patched():
            self.assertEqual(self._run()[0], 0)

            before = self._call_counts()
            code, stdout, _ = self._run("--force")
            self.assertEqual(code, 0)
            self.assertEqual(self._rerun_checks(before), ["check_a", "check_b", "check_c"])
            self.assertNotIn("[CACHE HIT]", stdout)

    def test_config_change_invalidates_cache(self) -> None:
        with self._patched():
            self.assertEqual(self._run("--config", "BUILD_TYPE=RelWithDebInfo")[0], 0)

            before = self._call_counts()
            self.assertEqual(self._run("--config", "BUILD_TYPE=RelWithDebInfo")[0], 0)
            self.assertEqual(self._rerun_checks(before), [])

            before = self._call_counts()
            self.assertEqual(self._run("--config", "BUILD_TYPE=Debug")[0], 0)
            self.assertEqual(self._rerun_checks(before), ["check_a", "check_b", "check_c"])

    def test_failures_are_aggregated_and_not_cached(self) -> None:
        self._prepare_fixture(failing={"check_a", "check_b"})
        with self._patched():
            code, stdout, _ = self._run()
            self.assertEqual(code, 1)
            self.assertEqual(sorted(self._rerun_checks({k: 0 for k in self._call_counts()})), ["check_a", "check_b", "check_c"])
            self.assertIn("check_a failed", stdout)
            self.assertIn("check_b failed", stdout)
            self.assertIn("[Precheck] FAILED: Check A", stdout)
            self.assertIn("[Precheck] FAILED: Check B", stdout)
            cache = json.loads(self._cache_path().read_text(encoding="utf-8"))
            self.assertEqual(sorted(cache["checks"]), ["check_c"])

            before = self._call_counts()
            code, stdout, _ = self._run()
            self.assertEqual(code, 1)
            self.assertEqual(self._rerun_checks(before), ["check_a", "check_b"])
            self.assertIn("[CACHE HIT] Check C", stdout)

    def test_generation_failure_stops_before_readonly_checks(self) -> None:
        with self._patched():
            (self.root / "gen_rc.txt").write_text("7", encoding="utf-8")
            code, stdout, _ = self._run()
            self.assertEqual(code, 7)
            self.assertIn("FAILED: Generate fixture artifact", stdout)
            self.assertEqual(self._rerun_checks({k: 0 for k in self._call_counts()}), [])
            self.assertFalse(self._cache_path().exists())


if __name__ == "__main__":
    unittest.main()
