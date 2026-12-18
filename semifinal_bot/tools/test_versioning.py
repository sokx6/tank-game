"""Regression tests for copying and comparing C++ strategy versions."""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from versioning import changed_sources, copy_version, relocate_manifest, snapshot_latest, strategy_data_file


class VersioningTests(unittest.TestCase):
    def test_snapshot_numbers_numerically_and_refuses_duplicate(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with self.assertRaises(ValueError):
                snapshot_latest(root)
            for name in ("v99", "v421", "latest"):
                directory = root / name
                directory.mkdir()
                (directory / "submission.json").write_text(json.dumps({"entrypoint": name + "/main.cpp"}))
                (directory / "main.cpp").write_text("int first;")
            with self.assertRaisesRegex(ValueError, "No strategy changes"):
                snapshot_latest(root)
            (root / "latest/main.cpp").write_text("int second;")
            self.assertEqual(snapshot_latest(root), root / "v422")
            self.assertEqual((root / "v422/main.cpp").read_text(), "int second;")
            with self.assertRaisesRegex(ValueError, "No strategy changes"):
                snapshot_latest(root)

    def test_latest_and_snapshots_are_independent(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, latest, snapshot = [Path(tmp) / name for name in ("v345", "latest", "v422")]
            source.mkdir()
            (source / "submission.json").write_text('{"entrypoint":"v345/main.cpp"}')
            (source / "main.cpp").write_text("int original;")
            copy_version(source, latest)
            self.assertEqual(json.loads((latest / "submission.json").read_bytes())["entrypoint"], "latest/main.cpp")
            (latest / "main.cpp").write_text("int candidate;")
            copy_version(latest, snapshot)
            (latest / "main.cpp").write_text("int next;")
            self.assertEqual((source / "main.cpp").read_text(), "int original;")
            self.assertEqual((snapshot / "main.cpp").read_text(), "int candidate;")
            self.assertEqual(json.loads((snapshot / "submission.json").read_bytes())["entrypoint"], "v422/main.cpp")
            with self.assertRaises(FileExistsError):
                copy_version(latest, snapshot)
            with self.assertRaises(ValueError):
                copy_version(latest, snapshot, exist_ok=True)
            with self.assertRaises(ValueError):
                copy_version(source, latest, exist_ok=True)

    def test_multifile_copy_retargets_all_local_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, target = root / "v99", root / "v100"
            source.mkdir()
            (source / "submission.json").write_text(json.dumps({
                "runtime": "cpp", "entrypoint": "v99/main.cpp",
                "sources": ["v99/world.cpp", "v99/nested/movement.cpp", "common/shared.cpp"],
            }), encoding="utf-8")
            (source / "bot.hpp").write_text("#ifndef ZCY_SEMIFINAL_V99_BOT_HPP\n", encoding="utf-8")
            (source / "world.cpp").write_text("int example = 1;\n", encoding="utf-8")
            (source / "nested").mkdir()
            (source / "nested" / "movement.cpp").write_text("int move = 1;\n", encoding="utf-8")

            copy_version(source, target)

            result = json.loads((target / "submission.json").read_text(encoding="utf-8"))
            self.assertEqual(result["entrypoint"], "v100/main.cpp")
            self.assertEqual(result["sources"], ["v100/world.cpp", "v100/nested/movement.cpp", "common/shared.cpp"])
            self.assertIn("ZCY_SEMIFINAL_V100_BOT_HPP", (target / "bot.hpp").read_text(encoding="utf-8"))
            self.assertEqual(changed_sources(source, target), [])
            (target / "nested" / "movement.cpp").write_text("int move = 2;\n", encoding="utf-8")
            self.assertEqual(changed_sources(source, target), ["nested/movement.cpp"])

    def test_single_file_manifest_and_unsafe_path(self):
        self.assertEqual(relocate_manifest({"entrypoint": "v1/main.cpp"}, "v1", "v2"),
                         {"entrypoint": "v2/main.cpp"})
        for unsafe in ("v1/../../main.cpp", "/main.cpp", "C:/main.cpp", "v1\\..\\main.cpp", ""):
            with self.subTest(unsafe=unsafe), self.assertRaises(ValueError):
                relocate_manifest({"entrypoint": unsafe}, "v1", "v2")

    def test_copy_keeps_header_directories_and_relative_includes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, target = root / "v355", root / "v356"
            source.mkdir()
            (source / "submission.json").write_text(json.dumps({
                "runtime": "cpp", "entrypoint": "v355/main.cpp",
            }), encoding="utf-8")
            files = {
                "main.cpp": '#include "strategy.hpp"\n',
                "bot.hpp": "struct Bot {};\n",
                "strategy.hpp": '#include "combat/aim.hpp"\n#include "navigation/movement.hpp"\n',
                "combat/aim.hpp": '#pragma once\n#include "../bot.hpp"\n',
                "navigation/movement.hpp": '#pragma once\n#include "../bot.hpp"\n',
                "data/assault_routes.hpp": "// preserved route data\n",
            }
            for name, content in files.items():
                path = source / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(content, encoding="utf-8")

            copy_version(source, target)

            manifest = json.loads((target / "submission.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["entrypoint"], "v356/main.cpp")
            self.assertNotIn("sources", manifest)
            for name, content in files.items():
                self.assertEqual((target / name).read_text(encoding="utf-8"), content)
            self.assertEqual(changed_sources(source, target), [])

    def test_invalid_manifest_does_not_create_target(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, target = root / "v1", root / "v2"
            source.mkdir()
            (source / "submission.json").write_text('{"entrypoint":"../outside.cpp"}', encoding="utf-8")
            with self.assertRaises(ValueError):
                copy_version(source, target)
            self.assertFalse(target.exists())

    def test_data_header_supports_both_layouts_and_rejects_duplicates(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            legacy, organized = root / "v98", root / "v99"
            legacy.mkdir()
            (organized / "data").mkdir(parents=True)
            (legacy / "assault_routes.hpp").write_text("legacy", encoding="utf-8")
            (organized / "data" / "assault_routes.hpp").write_text("organized", encoding="utf-8")
            self.assertEqual(strategy_data_file(legacy, "assault_routes.hpp").read_text(), "legacy")
            self.assertEqual(strategy_data_file(organized, "assault_routes.hpp").read_text(), "organized")
            for invalid in ("../outside.hpp", "nested/file.hpp", "bot.cpp"):
                with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                    strategy_data_file(organized, invalid)
            (organized / "assault_routes.hpp").write_text("duplicate", encoding="utf-8")
            with self.assertRaises(ValueError):
                strategy_data_file(organized, "assault_routes.hpp")

    def test_retry_cannot_include_stale_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, target = root / "v99", root / "v100"
            source.mkdir()
            (source / "submission.json").write_text('{"entrypoint":"v99/main.cpp"}', encoding="utf-8")
            (source / "main.cpp").write_text("int main() {}\n", encoding="utf-8")
            copy_version(source, target)
            copy_version(source, target, exist_ok=True)
            (target / "stale.cpp").write_text("stale", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "stale.cpp"):
                copy_version(source, target, exist_ok=True)
            self.assertTrue((target / "stale.cpp").exists())

    def test_cli_copy_and_prevent_overwrite(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "v99"
            source.mkdir()
            (source / "submission.json").write_text('{"entrypoint":"v99/main.cpp"}', encoding="utf-8")
            (source / "main.cpp").write_text("int main() {}\n", encoding="utf-8")
            script = Path(__file__).with_name("versioning.py")
            command = [sys.executable, str(script), "--root", str(root), "copy", "v99", "v100"]
            self.assertEqual(subprocess.run(command, capture_output=True).returncode, 0)
            self.assertEqual(json.loads((root / "v100/submission.json").read_text())["entrypoint"],
                             "v100/main.cpp")
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)


if __name__ == "__main__":
    unittest.main()
