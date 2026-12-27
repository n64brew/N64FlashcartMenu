"""Regression tests for CI selection, ROM validation, and documentation caching."""

import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]


def load_script(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


planner = load_script("ci_plan", ".github/scripts/ci/plan.py")
artifacts = load_script("ci_artifacts", ".github/scripts/ci/validate_artifacts.py")
docs = load_script("versioned_docs", ".github/scripts/docs/build-versioned-docs.py")


class PlanTests(unittest.TestCase):
    def test_documentation_only(self):
        for path in ("README.md", "docs/guide.md", "Doxyfile", ".devcontainer/doc-builder/Dockerfile.docbuilder"):
            with self.subTest(path=path):
                self.assertEqual(planner.classify([path]), {"docs"})

    def test_host_only(self):
        self.assertEqual(planner.classify(["tests/Makefile", "tests/stubs/example.h"]), {"host"})

    def test_test_documentation(self):
        self.assertEqual(planner.classify(["tests/README.md"]), {"host", "docs"})

    def test_ci_container(self):
        self.assertEqual(planner.classify([".devcontainer/ci/Dockerfile"]), {"host", "rom"})

    def test_mixed_and_unknown(self):
        self.assertEqual(planner.classify(["docs/guide.md", "tests/test.c"]), {"host", "docs"})
        for path in ("src/menu.c", "Makefile", ".gitmodules", ".github/workflows/build.yml",
                     "tests/test_ci_helpers.py", "assets/font.bin"):
            with self.subTest(path=path):
                self.assertEqual(planner.classify(["docs/guide.md", path]), planner.ALL)
        self.assertEqual(planner.classify([]), planner.ALL)

    def test_non_pr(self):
        for event in ("push", "release", "workflow_dispatch"):
            self.assertEqual(planner.plan(event, {}), planner.ALL)

    def test_unavailable_diff(self):
        event = {"pull_request": {"base": {"sha": "base"}, "head": {"sha": "head"}}}
        with patch.object(planner, "git", side_effect=subprocess.CalledProcessError(1, "git")):
            self.assertEqual(planner.plan("pull_request", event), planner.ALL)
        with patch.object(planner, "git", return_value=b"other head"):
            self.assertEqual(planner.plan("pull_request", event), planner.ALL)
        self.assertEqual(planner.plan("pull_request", {}), planner.ALL)

    def test_actual_shallow_merge_diff_and_rename(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp) / "repo"
            repo.mkdir()

            def git(*args):
                return subprocess.check_output(["git", "-C", str(repo), *args], stderr=subprocess.PIPE)

            git("init", "-b", "main")
            git("config", "user.name", "CI Test")
            git("config", "user.email", "ci@example.invalid")
            (repo / "source.c").write_text("source")
            git("add", ".")
            git("commit", "-m", "base")
            git("checkout", "-b", "feature")
            (repo / "docs").mkdir()
            (repo / "docs" / "guide.md").write_text("guide")
            git("add", ".")
            git("commit", "-m", "docs")
            head = git("rev-parse", "HEAD").decode().strip()
            git("checkout", "main")
            (repo / "other.c").write_text("unrelated base change")
            git("add", ".")
            git("commit", "-m", "base change")
            base = git("rev-parse", "HEAD").decode().strip()
            git("merge", "--no-ff", "feature", "-m", "PR merge")
            shallow = Path(temp) / "shallow"
            subprocess.run(["git", "clone", "--quiet", "--depth", "2", repo.as_uri(), str(shallow)], check=True)
            event = {"pull_request": {"base": {"sha": base}, "head": {"sha": head}}}
            with patch.object(planner, "git", side_effect=lambda *args: subprocess.check_output(
                    ["git", "-C", str(shallow), *args], stderr=subprocess.PIPE)):
                self.assertEqual(planner.plan("pull_request", event), {"docs"})
            git("checkout", "feature")
            git("mv", "source.c", "docs/source.c")
            git("commit", "-m", "rename source into docs")
            head = git("rev-parse", "HEAD").decode().strip()
            git("checkout", "main")
            base = git("rev-parse", "HEAD").decode().strip()
            git("merge", "--no-ff", "feature", "-m", "second merge")
            event = {"pull_request": {"base": {"sha": base}, "head": {"sha": head}}}
            with patch.object(planner, "git", side_effect=git):
                self.assertEqual(planner.plan("pull_request", event), planner.ALL)


class ArtifactTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        for name in artifacts.ROM_PATHS:
            path = self.root / name
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_bytes(bytes.fromhex("80371240") + bytes(4092))
        elf = self.root / artifacts.ELF_PATH
        elf.parent.mkdir(exist_ok=True)
        elf.write_bytes(b"\x7fELF" + bytes(48))

    def test_valid(self):
        entries = artifacts.validate(self.root)
        self.assertEqual(len(entries), 7)
        self.assertEqual(len({digest for _, _, digest in entries[:-1]}), 1)

    def test_missing(self):
        (self.root / artifacts.ROM_PATHS[-1]).unlink()
        with self.assertRaises(FileNotFoundError):
            artifacts.validate(self.root)

    def test_different_rom(self):
        path = self.root / artifacts.ROM_PATHS[-1]
        path.write_bytes(path.read_bytes()[:-1] + b"\x01")
        with self.assertRaisesRegex(ValueError, "do not match"):
            artifacts.validate(self.root)

    def test_invalid_header(self):
        (self.root / artifacts.ELF_PATH).write_bytes(bytes(52))
        with self.assertRaisesRegex(ValueError, "invalid ELF"):
            artifacts.validate(self.root)

    def test_truncated_rom(self):
        (self.root / artifacts.ROM_PATHS[0]).write_bytes(bytes.fromhex("80371240"))
        with self.assertRaisesRegex(ValueError, "invalid N64 ROM"):
            artifacts.validate(self.root)


class DocsCacheTests(unittest.TestCase):
    def test_cache_reuse_invalidation_and_corruption(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            cache = root / "cache"
            cache.mkdir()

            def build(source):
                site = source / "_site"
                site.mkdir()
                (site / "index.html").write_text("<head></head>")
                return site

            with patch.object(docs.subprocess, "check_output", return_value="commit-sha\n"), \
                    patch.object(docs, "extract_tag"), patch.object(docs, "build_site", side_effect=build) as builder:
                self.assertFalse(docs.build_archived_site("V1", root / "first", (cache, "tools-v1")))
                self.assertTrue((root / "cache-changed").is_file())
                self.assertTrue(docs.build_archived_site("V1", root / "second", (cache, "tools-v1")))
                self.assertEqual(builder.call_count, 1)
                self.assertEqual((root / "second" / "index.html").read_text(), "<head></head>")
                next(cache.glob("*.zip")).write_bytes(b"corrupt")
                self.assertFalse(docs.build_archived_site("V1", root / "third", (cache, "tools-v1")))
                self.assertEqual(builder.call_count, 2)
                self.assertFalse(docs.build_archived_site("V1", root / "fourth", (cache, "tools-v2")))
                self.assertEqual(builder.call_count, 3)


    def test_cache_summary_outputs(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            latest = root / "latest"
            latest.mkdir()
            (latest / "index.html").write_text("<head></head>")
            selector = root / "selector.js"
            selector.write_text("// selector")
            summary = root / "outputs"

            def build_archive(tag, destination, cache):
                destination.mkdir(parents=True)
                (destination / "index.html").write_text("<head></head>")
                return tag == "V1"

            with patch.object(docs, "ROOT", root), \
                    patch.object(docs, "OUTPUT", root / "site"), \
                    patch.object(docs, "SELECTOR_SOURCE", selector), \
                    patch.object(docs, "tagged_releases", return_value=["V1", "V2"]), \
                    patch.object(docs, "archive_cache_context", return_value=(root, "tools")), \
                    patch.object(docs, "build_site", return_value=latest), \
                    patch.object(docs, "build_archived_site", side_effect=build_archive), \
                    patch.object(docs.sys, "argv", ["build-versioned-docs.py", "--with-releases"]), \
                    patch.dict(os.environ, {"GITHUB_OUTPUT": str(summary)}):
                docs.main()

            self.assertEqual(dict(line.split("=", 1) for line in summary.read_text().splitlines()), {
                "historical_cache_status": "enabled",
                "historical_cache_hits": "1",
                "historical_cache_misses": "1",
                "historical_rebuilt": "1",
            })


if __name__ == "__main__":
    unittest.main()
