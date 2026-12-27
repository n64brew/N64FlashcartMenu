"""Regression tests for the repository's Python build and hardware-test tools."""

import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zlib


ROOT = Path(__file__).resolve().parents[1]


def load_docs_builder():
    spec = importlib.util.spec_from_file_location(
        "build_versioned_docs", ROOT / ".github/scripts/docs/build-versioned-docs.py"
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class PythonToolsTest(unittest.TestCase):
    def test_versioned_docs(self):
        docs = load_docs_builder()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            selector = root / "version-selector.js"
            selector.write_text("// selector", encoding="utf-8")
            (root / "docfx.json").write_text("{}", encoding="utf-8")

            def git(*args):
                subprocess.run(["git", *args], cwd=root, check=True, capture_output=True)

            git("init", "-q")
            git("add", "docfx.json")
            git("-c", "user.name=Test", "-c", "user.email=test@example.invalid",
                "commit", "-qm", "Test release")
            git("tag", "V1.0")

            # Exercise the real Git archive extraction and versioned site assembly.
            # Replace only the external Doxygen/DocFX invocation with a test fixture.
            def build_site(source):
                self.assertTrue((source / "docfx.json").is_file())
                site = source / "_site"
                site.mkdir()
                (site / "index.html").write_text(
                    '<html><head></head><body><a href="/docs/page.html">Docs</a></body></html>',
                    encoding="utf-8",
                )
                return site

            with mock.patch.multiple(
                docs, ROOT=root, SELECTOR_SOURCE=selector, OUTPUT=root / "_site",
                build_site=build_site
            ), mock.patch.object(sys, "argv", ["build-versioned-docs.py", "--with-releases"]):
                docs.main()

            site = root / "_site"
            manifest = json.loads((site / "versions.json").read_text(encoding="utf-8"))
            self.assertEqual([v["id"] for v in manifest["versions"]], ["latest", "V1.0"])
            self.assertTrue((site / "version-selector.js").is_file())
            latest = (site / "index.html").read_text(encoding="utf-8")
            archived = (site / "versions/V1.0/index.html").read_text(encoding="utf-8")
            self.assertIn('data-doc-version="latest"', latest)
            self.assertIn('data-doc-version="V1.0"', archived)
            self.assertIn('../../version-selector.js', archived)
            self.assertIn('href="./docs/page.html"', latest)

    def test_ed64_pro_fixtures(self):
        script = ROOT / "tests/ed64_pro/prepare_fixtures.py"
        with tempfile.TemporaryDirectory() as directory:
            fixture = Path(directory)
            subprocess.run([sys.executable, str(script), directory], check=True,
                           capture_output=True)
            raw = (fixture / "read.bin").read_bytes()
            self.assertEqual(len(raw), 1024 * 1024)
            pattern = bytes((i * 37 + (i >> 8) * 11 + 0x6D) & 255 for i in range(65536))
            self.assertEqual(zlib.crc32(raw), zlib.crc32(pattern * 16))
            self.assertEqual((fixture / "load.z64").stat().st_size, 8 * 1024 * 1024)
            self.assertEqual((fixture / "load.v64").stat().st_size, 8 * 1024 * 1024)
            with (fixture / "load.z64").open("rb") as rom:
                self.assertEqual(rom.read(4), bytes.fromhex("80371240"))
            with (fixture / "load.v64").open("rb") as rom:
                self.assertEqual(rom.read(4), bytes.fromhex("37804012"))
            self.assertEqual((fixture / "load-offset.bin").stat().st_size, 1024 * 1024 + 512)


if __name__ == "__main__":
    unittest.main()
