import copy
import json
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import validate_canonical_schema  # noqa: E402


FAST_TRACK = [1001, 1007, 1009, 1012, 1029]
BATCH1 = [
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
]
BATCH2 = [1010, 1015, 1018, 1024, 1027, 1108, 1110, 1118]
BATCH3 = [1008, 1014, 1017, 1019, 1020, 1030, 1112, 1113, 1114, 1115, 1116, 1120]


def _status_entries() -> list[dict]:
    entries = [{"id": value} for value in range(3001, 3006)]
    entries.extend({"id": value} for value in range(3010, 3035))
    entries.extend({"id": value} for value in range(3040, 3048))
    entries.extend(
        [
            {"id": 3006},
            {"id": 3008, "is_aura_child": True},
            {"id": 3027},
        ]
    )
    return entries


def _base_fixture() -> dict[str, object]:
    legendary = []
    for legendary_type, status_id in zip(FAST_TRACK, range(3001, 3006)):
        legendary.append(
            {"type": legendary_type, "status_skill_ids": [status_id]}
        )
    for legendary_type, status_id in zip(BATCH1, range(3010, 3035)):
        legendary.append(
            {"type": legendary_type, "status_skill_ids": [status_id]}
        )
    for legendary_type, status_id in zip(BATCH2, range(3040, 3048)):
        legendary.append(
            {"type": legendary_type, "status_skill_ids": [status_id]}
        )
    for legendary_type in BATCH3:
        legendary.append({"type": legendary_type, "status_skill_ids": []})
    return {
        "status_skills.json": {"status_skills": _status_entries()},
        "legendary_affixes.json": legendary,
        "profession_talents.json": {
            "nodes": [
                {"id": 1010, "status_skill_ids": []},
                {"id": 1011, "status_skill_ids": [3027]},
                {"id": 1030, "status_skill_ids": []},
                {"id": 1031, "status_skill_ids": []},
                {"id": 1032, "status_skill_ids": [3006]},
            ]
        },
        "runes.json": {"runes": [{"id": 3001, "status_skill_ids": []}]},
        "runewords.json": {
            "runewords": [
                {
                    "id": 1,
                    "name": "Stealth",
                    "status_skill_ids": [3006],
                }
            ]
        },
    }


def _write_fixture(directory: Path, fixture: dict[str, object]) -> None:
    for name, payload in fixture.items():
        (directory / name).write_text(
            json.dumps(payload, ensure_ascii=False, indent=2),
            encoding="utf-8",
        )


class SkillContentTablesValidationTest(unittest.TestCase):
    def _validate(
        self, fixture: dict[str, object]
    ) -> dict[Path, list[str]]:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            _write_fixture(root, fixture)
            return validate_canonical_schema.validate_content_files(root)

    def _all_errors(self, fixture: dict[str, object]) -> list[str]:
        errors = self._validate(fixture)
        return [message for messages in errors.values() for message in messages]

    def test_accepts_valid_fixture(self) -> None:
        self.assertEqual(self._validate(_base_fixture()), {})

    def test_rejects_unknown_status_skill_id(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        fixture["legendary_affixes.json"][0]["status_skill_ids"] = [3999]
        errors = self._all_errors(fixture)
        self.assertTrue(
            any("unknown status skill id 3999" in error for error in errors)
        )

    def test_rejects_direct_aura_child_reference(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        fixture["legendary_affixes.json"][0]["status_skill_ids"] = [3008]
        errors = self._all_errors(fixture)
        self.assertTrue(
            any(
                "direct reference to aura child status skill id 3008"
                in error
                for error in errors
            )
        )

    def test_rejects_batch_total_mismatch(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        for entry in fixture["legendary_affixes.json"]:
            if entry["type"] == BATCH2[0]:
                entry["status_skill_ids"] = []
        errors = self._all_errors(fixture)
        self.assertTrue(
            any("legendary batch 'batch2' total error" in error for error in errors)
        )

    def test_rejects_legendary_entry_count_mismatch(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        fixture["legendary_affixes.json"].pop()
        errors = self._all_errors(fixture)
        self.assertTrue(
            any(
                "legendary coverage error: expected 50 entries, got 49"
                in error
                for error in errors
            )
        )

    def test_rejects_talent_mapping_and_empty_rule(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        nodes = fixture["profession_talents.json"]["nodes"]
        for node in nodes:
            if node["id"] == 1032:
                node["status_skill_ids"] = []
            if node["id"] == 1010:
                node["status_skill_ids"] = [3006]
        errors = self._all_errors(fixture)
        self.assertTrue(
            any(
                "Core node 1032 status_skill_ids must include 3006"
                in error
                for error in errors
            )
        )
        self.assertTrue(
            any(
                "Core node 1010 status_skill_ids must be empty" in error
                for error in errors
            )
        )

    def test_rejects_per_source_and_table_budget(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        fixture["legendary_affixes.json"][0]["status_skill_ids"] = [3001] * 33
        status_entries = fixture["status_skills.json"]["status_skills"]
        for value in range(3400, 3430):
            status_entries.append({"id": value})
        errors = self._all_errors(fixture)
        self.assertTrue(
            any("per-source status budget exceeded" in error for error in errors)
        )
        self.assertTrue(
            any("status table budget exceeded" in error for error in errors)
        )

    def test_accepts_description_template_placeholders(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        fixture["legendary_affixes.json"][0]["descriptionTemplate"] = (
            "暴击造成 ${value} 倍火焰伤害（${tier} 阶，暴击率 100%%）"
        )
        self.assertEqual(self._validate(fixture), {})

    def test_rejects_non_string_description_template(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        fixture["legendary_affixes.json"][0]["descriptionTemplate"] = 123
        errors = self._all_errors(fixture)
        self.assertTrue(
            any(
                "descriptionTemplate must be a string" in error
                for error in errors
            )
        )

    def test_rejects_empty_description_template(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        fixture["legendary_affixes.json"][0]["descriptionTemplate"] = "   "
        errors = self._all_errors(fixture)
        self.assertTrue(
            any(
                "descriptionTemplate must not be empty" in error
                for error in errors
            )
        )

    def test_rejects_unsupported_description_placeholder(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        fixture["legendary_affixes.json"][0]["descriptionTemplate"] = (
            "造成 ${cooldown} 秒冷却"
        )
        errors = self._all_errors(fixture)
        self.assertTrue(
            any(
                "unsupported placeholder ${cooldown}" in error
                for error in errors
            )
        )

    def test_rejects_unterminated_description_placeholder(self) -> None:
        fixture = copy.deepcopy(_base_fixture())
        fixture["legendary_affixes.json"][0]["descriptionTemplate"] = (
            "造成 ${value 火焰伤害"
        )
        errors = self._all_errors(fixture)
        self.assertTrue(
            any(
                "unterminated placeholder" in error
                for error in errors
            )
        )


if __name__ == "__main__":
    unittest.main()
