"""Regression tests for CI selection, ROM validation, and documentation caching."""

import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]


def load_script(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


planner = load_script("ci_plan", ".github/scripts/ci/plan.py")
artifacts = load_script("ci_artifacts", ".github/scripts/ci/validate_artifacts.py")
docs = load_script("versioned_docs", ".github/scripts/docs/build-versioned-docs.py")
links = load_script("docs_links", ".github/scripts/docs/check-links.py")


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
                archive = next(path for path in cache.iterdir() if not path.name.endswith(".sha256"))
                supports_zstd = ("zstdtar" in dict(docs.shutil.get_archive_formats()) and
                                 any(name == "zstdtar" for name, _, _ in docs.shutil.get_unpack_formats()))
                self.assertTrue(archive.name.endswith(".tar.zst" if supports_zstd else ".zip"))
                checksum = archive.with_name(archive.name + ".sha256")
                self.assertEqual(checksum.read_text().strip(), hashlib.sha256(archive.read_bytes()).hexdigest())
                archive.write_bytes(b"corrupt")
                self.assertFalse(docs.build_archived_site("V1", root / "third", (cache, "tools-v1")))
                self.assertEqual(builder.call_count, 2)
                # Verify that even a matching digest cannot make a malformed archive usable.
                archive.write_bytes(b"corrupt")
                checksum.write_text(hashlib.sha256(b"corrupt").hexdigest())
                self.assertFalse(docs.build_archived_site("V1", root / "fourth", (cache, "tools-v1")))
                self.assertEqual(builder.call_count, 3)
                checksum.unlink()
                self.assertFalse(docs.build_archived_site("V1", root / "fifth", (cache, "tools-v1")))
                self.assertEqual(builder.call_count, 4)
                self.assertFalse(docs.build_archived_site("V1", root / "sixth", (cache, "tools-v2")))
                self.assertEqual(builder.call_count, 5)

    def test_zip_fallback(self):
        # Force the fallback even when this test is executed under Python 3.14+.
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            cache = root / "cache"
            cache.mkdir()

            def build(source):
                site = source / "_site"
                site.mkdir()
                (site / "index.html").write_text("<head></head>")
                return site

            with patch.object(docs.shutil, "get_archive_formats", return_value=[("zip", "ZIP")]), \
                    patch.object(docs.subprocess, "check_output", return_value="commit-sha\n"), \
                    patch.object(docs, "extract_tag"), patch.object(docs, "build_site", side_effect=build) as builder:
                self.assertFalse(docs.build_archived_site("V1", root / "first", (cache, "tools")))
                self.assertTrue(docs.build_archived_site("V1", root / "second", (cache, "tools")))
                self.assertEqual(builder.call_count, 1)
                self.assertEqual(len(list(cache.glob("*.zip"))), 1)


    def test_corrupt_zip_deflate_rebuilds_without_partial_output(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            cache = root / "cache"
            cache.mkdir()
            destination = root / "site"
            key = hashlib.sha256(b"commit-sha\ntools\nzip").hexdigest()
            archive = cache / f"{key}.zip"
            with zipfile.ZipFile(archive, "w") as cached:
                cached.writestr("stale.html", "partial cache")
                cached.writestr("index.html", "<head></head>", compress_type=zipfile.ZIP_DEFLATED)
                offset = cached.getinfo("index.html").header_offset
            data = bytearray(archive.read_bytes())
            name_size, extra_size = struct.unpack_from("<HH", data, offset + 26)
            data[offset + 30 + name_size + extra_size] = 0xff
            archive.write_bytes(data)
            checksum = archive.with_name(archive.name + ".sha256")
            checksum.write_text(hashlib.sha256(data).hexdigest())
            with zipfile.ZipFile(archive) as cached:
                with self.assertRaises(zlib.error):
                    cached.read("index.html")

            def build(source):
                self.assertFalse(destination.exists(), "partial cache should be removed before rebuilding")
                site = source / "_site"
                site.mkdir()
                (site / "index.html").write_text("rebuilt")
                return site

            with patch.object(docs.shutil, "get_archive_formats", return_value=[("zip", "ZIP")]), \
                    patch.object(docs.subprocess, "check_output", return_value="commit-sha\n"), \
                    patch.object(docs, "extract_tag"), patch.object(docs, "build_site", side_effect=build) as builder:
                self.assertFalse(docs.build_archived_site("V1", destination, (cache, "tools")))
                builder.assert_called_once()
                self.assertEqual((destination / "index.html").read_text(), "rebuilt")
                self.assertFalse((destination / "stale.html").exists())
                self.assertTrue(docs.build_archived_site("V1", root / "reused", (cache, "tools")))
                builder.assert_called_once()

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



class DocsLinkTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.site = Path(directory.name)
        (self.site / "versions" / "V1").mkdir(parents=True)
        (self.site / "images").mkdir()
        (self.site / "images" / "console pic.png").write_bytes(b"image")
        (self.site / "version-selector.js").write_text("// selector")
        (self.site / "versions.json").write_text(json.dumps({"versions": [
            {"id": "latest", "path": ""},
            {"id": "V1", "path": "versions/V1/"},
        ]}))
        (self.site / "index.html").write_text(
            '<a href="versions/V1/#setup">Release</a><img src="images/console%20pic.png">'
            '<a href="https://example.invalid/no-check">External</a>'
            '<img src="data:image/png;base64,eA=="><a href="#top">Top</a>')
        (self.site / "versions" / "V1" / "index.html").write_text(
            '<h2 id="setup">Setup</h2><a href="../../">Latest</a>'
            '<script src="../../version-selector.js"></script>')

    def test_valid_site_cross_version_and_encoded_paths(self):
        pages, checked, issues, errors = links.check_site(self.site)
        self.assertEqual(pages, 2)
        self.assertEqual(checked, 5)
        self.assertEqual(issues, [])
        self.assertEqual(errors, [])

    def test_reuses_target_resolution_without_skipping_fragments(self):
        (self.site / "index.html").write_text(
            '<a href="versions/V1/?v=1#setup">Valid</a>'
            '<a href="versions/V1/?v=2#missing">Invalid anchor</a>')
        with patch.object(links, "local_target", wraps=links.local_target) as resolve:
            _, _, issues, _ = links.check_site(self.site)
        self.assertEqual(resolve.call_count, 3)
        self.assertEqual(len(issues), 1)
        self.assertEqual(issues[0][2], "missing HTML anchor")

    def test_missing_links_images_and_anchors(self):
        (self.site / "index.html").write_text(
            '<a href="missing.html">Missing</a><img src="images/bad.png">'
            '<a href="versions/V1/#nonexistent">Broken anchor</a>')
        _, _, issues, errors = links.check_site(self.site)
        self.assertEqual(len(issues), 3)
        self.assertIn("missing HTML anchor", {issue[2] for issue in issues})
        self.assertEqual(errors, [])

    def test_missing_version_entry_and_unsafe_manifest(self):
        (self.site / "versions" / "V1" / "index.html").unlink()
        self.assertTrue(links.version_errors(self.site))
        (self.site / "versions.json").write_text(json.dumps({"versions": [
            {"id": "latest", "path": ""}, {"id": "../outside", "path": "versions/../outside/"}
        ]}))
        self.assertTrue(any("invalid version path" in error for error in links.version_errors(self.site)))

    def test_nested_release_tag_and_unsafe_components(self):
        nested = self.site / "versions" / "V1" / "rc1"
        nested.mkdir()
        (nested / "index.html").write_text("<head></head>")
        manifest = self.site / "versions.json"

        def write_version(version_id):
            manifest.write_text(json.dumps({"versions": [
                {"id": "latest", "path": ""},
                {"id": version_id, "path": f"versions/{version_id}/"},
            ]}))

        write_version("V1/rc1")
        self.assertEqual(links.version_errors(self.site), [])
        for version_id in ("/V1", "V1/", "V1//rc1", "V1/./rc1", "V1/../rc1", r"V1\rc1"):
            with self.subTest(version_id=version_id):
                write_version(version_id)
                self.assertTrue(any("invalid version path" in error
                                    for error in links.version_errors(self.site)))
        (self.site / "versions" / "V1" / "escape").symlink_to(self.site, target_is_directory=True)
        write_version("V1/escape")
        self.assertTrue(links.version_errors(self.site))

    def test_invalid_base_url_reports_warning_and_continues(self):
        (self.site / "bad.html").write_text('<base href="http://["><a href="ignored.html">Bad base</a>')
        (self.site / "index.html").write_text('<a href="missing.html">Missing</a>')
        pages, _, issues, errors = links.check_site(self.site)
        self.assertEqual(pages, 3)
        self.assertEqual(issues, [
            ("bad.html", "http://[", "invalid local URL"),
            ("index.html", "missing.html", "missing local target"),
        ])
        self.assertEqual(errors, [])
        script = ROOT / ".github/scripts/docs/check-links.py"
        for args, expected in (([], 0), (["--strict"], 1)):
            with self.subTest(args=args):
                result = subprocess.run([sys.executable, str(script), str(self.site), *args],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, expected, result.stderr)
                self.assertIn("2 broken links/resources", result.stdout)

    def test_html_named_directory_is_not_read_as_a_page(self):
        directory = self.site / "examples.html"
        directory.mkdir()
        (directory / "index.html").write_text("<head></head>")
        pages, _, issues, errors = links.check_site(self.site)
        self.assertEqual(pages, 3)
        self.assertEqual(issues, [])
        self.assertEqual(errors, [])
        docs.postprocess_html(self.site, "latest", self.site, self.site / "version-selector.js")
        self.assertIn("data-doc-version", (directory / "index.html").read_text())

    def test_symlink_target_cannot_escape_site(self):
        with tempfile.TemporaryDirectory() as directory:
            outside = Path(directory) / "outside.html"
            outside.write_text("outside")
            (self.site / "outside.html").symlink_to(outside)
            (self.site / "index.html").write_text('<a href="outside.html">Outside</a>')
            _, _, issues, _ = links.check_site(self.site)
            self.assertEqual(issues[0][2], "invalid local URL")


class DocsFingerprintTests(unittest.TestCase):
    def test_fingerprint_changes_with_dotnet_browser_and_packages(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            browser = root / "chromium_headless_shell-1255" / "chrome-headless-shell-linux64" / "chrome-headless-shell"
            browser.parent.mkdir(parents=True)
            browser.write_bytes(b"browser-v1")
            versions = {"dotnet --version": "10.0.1", "dpkg-query": "libfont=1"}

            def tool_version(cmd, **kwargs):
                return versions.get(" ".join(cmd), versions.get(cmd[0], "1.0"))

            with patch.dict(os.environ, {"DOCS_ARCHIVE_CACHE": str(root / "cache"),
                                         "PLAYWRIGHT_BROWSERS_PATH": str(root)}), \
                    patch.object(docs.subprocess, "check_output", side_effect=tool_version):
                initial = docs.archive_cache_context()
                self.assertIsNotNone(initial)
                self.assertEqual(docs.archive_cache_context(), initial)
                versions["dotnet --version"] = "10.0.2"
                runtime_changed = docs.archive_cache_context()
                self.assertNotEqual(runtime_changed, initial)
                browser.write_bytes(b"browser-v2")
                browser_changed = docs.archive_cache_context()
                self.assertNotEqual(browser_changed, runtime_changed)
                versions["dpkg-query"] = "libfont=2"
                self.assertNotEqual(docs.archive_cache_context(), browser_changed)
                browser.unlink()
                self.assertIsNone(docs.archive_cache_context())


if __name__ == "__main__":
    unittest.main()
