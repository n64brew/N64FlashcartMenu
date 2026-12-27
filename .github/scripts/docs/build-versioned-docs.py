#!/usr/bin/env python3

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import posixpath
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile
import zlib

try:
    from compression.zstd import ZstdError
except ImportError:
    # Python 3.13 and builds without the optional zstd module use ZIP.
    ZSTD_ERRORS = ()
else:
    ZSTD_ERRORS = (ZstdError,)


ROOT = Path(__file__).resolve().parents[3]
SELECTOR_SOURCE = ROOT / ".github" / "scripts" / "docs" / "version-selector.js"
OUTPUT = ROOT / "_site"


def run(command, cwd):
    subprocess.run(command, cwd=cwd, check=True)


def tagged_releases():
    tags = subprocess.run(
        ["git", "tag", "--list", "V*", "--sort=-version:refname"],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True,
    ).stdout.splitlines()

    buildable = []
    for tag in tags:
        result = subprocess.run(
            ["git", "cat-file", "-e", f"{tag}:docfx.json"],
            cwd=ROOT,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        if result.returncode == 0:
            buildable.append(tag)
    return buildable


def extract_tag(tag, destination):
    with tempfile.TemporaryFile() as archive:
        subprocess.run(["git", "archive", tag], cwd=ROOT, stdout=archive, check=True)
        archive.seek(0)
        with tarfile.open(fileobj=archive) as files:
            files.extractall(destination, filter="data")


def relative_url(page, target):
    relative = posixpath.relpath(target.as_posix(), page.parent.as_posix())
    return relative.replace("\\", "/")


def postprocess_html(site, version_id, version_root, global_selector):
    for page in sorted(version_root.rglob("*.html")):
        if not page.is_file():
            continue
        if version_id == "latest" and "versions" in page.relative_to(site).parts:
            continue
        selector_path = relative_url(page, global_selector)
        text = page.read_text(encoding="utf-8")

        resource_root = Path(os.path.relpath(version_root, page.parent))
        resource_root_url = resource_root.as_posix().replace("\\", "/")
        if not resource_root_url.endswith("/"):
            resource_root_url += "/"

        def rewrite_root_resource(match):
            quote = match.group(1)
            path = match.group(2).lstrip("/")
            return f"{quote}{resource_root_url.rstrip('/')}/{path}{quote}"

        text = re.sub(r'(["\'])/+(docs/[^"\']+)\1', rewrite_root_resource, text)
        text = re.sub(r'((?:\.\./)+)/+docs/', r'\1docs/', text)
        version_home = relative_url(page, version_root / "index.html")
        text = text.replace('href="https://menu.summercart64.dev"', f'href="{version_home}"')
        script = (
            f'<script defer src="{selector_path}" data-doc-version="{version_id}" '
            f'data-version-root="{Path(os.path.relpath(version_root, page.parent)).as_posix()}/"></script>'
        )
        text = text.replace("</head>", script + "\n</head>", 1)
        page.write_text(text, encoding="utf-8")


def build_site(source):
    shutil.rmtree(source / "_site", ignore_errors=True)
    if (source / "Doxyfile").exists():
        run(["doxygen"], source)
    run(["docfx", "docfx.json"], source)
    return source / "_site"


def archive_cache_context():
    """Only use optional CI cache when actual generator versions are known."""
    location = os.environ.get("DOCS_ARCHIVE_CACHE")
    if not location:
        return None
    try:
        versions = [sys.version, platform.machine(),
                    hashlib.sha256(Path(__file__).read_bytes()).hexdigest()]
        commands = [
            ["doxygen", "--version"], ["docfx", "--version"],
            ["node", "--version"], ["npm", "--version"],
            ["dotnet", "--version"], ["dotnet", "--list-runtimes"],
            ["dpkg-query", "-W", "-f=${binary:Package}=${Version}\n"],
        ]
        for command in commands:
            versions.append(subprocess.check_output(
                command, cwd=ROOT, text=True, stderr=subprocess.STDOUT
            ).strip())

        # DocFX downloads its Playwright browser during the first PDF build.
        # Capture the actual browser revisions and binaries after the latest
        # site has been generated. Unknown environments bypass the cache.
        browser_path = os.environ.get("PLAYWRIGHT_BROWSERS_PATH", "")
        if browser_path == "0":
            return None
        browser_root = Path(browser_path) if browser_path else Path.home() / ".cache" / "ms-playwright"
        browsers = sorted(path for path in browser_root.glob("chromium*/*/*")
                          if path.name in ("chrome", "chrome-headless-shell", "headless_shell")
                          and path.is_file())
        if not browsers:
            print("Historical documentation cache unavailable: Playwright browser not found")
            return None
        for browser in browsers:
            with browser.open("rb") as binary:
                versions.append(f"{browser.relative_to(browser_root)}:{hashlib.file_digest(binary, 'sha256').hexdigest()}")
        directory = Path(location).resolve()
        directory.mkdir(parents=True, exist_ok=True)
        return directory, "\n".join(versions)
    except (OSError, subprocess.SubprocessError):
        return None


def build_archived_site(tag, destination, cache):
    """Cache raw tagged output; regenerate final version links on every build."""
    archive = None
    archive_format = "zip"
    if cache:
        if ("zstdtar" in dict(shutil.get_archive_formats()) and
                any(name == "zstdtar" for name, _, _ in shutil.get_unpack_formats())):
            archive_format = "zstdtar"
        directory, versions = cache
        try:
            commit = subprocess.check_output(
                ["git", "rev-parse", f"{tag}^{{commit}}"], cwd=ROOT, text=True
            ).strip()
            key = hashlib.sha256(f"{commit}\n{versions}\n{archive_format}".encode()).hexdigest()
            extension = ".tar.zst" if archive_format == "zstdtar" else ".zip"
            archive = directory / f"{key}{extension}"
            checksum = archive.with_name(archive.name + ".sha256")
            if archive.is_file():
                with archive.open("rb") as binary:
                    actual = hashlib.file_digest(binary, "sha256").hexdigest()
                if actual != checksum.read_text(encoding="ascii").strip():
                    raise ValueError("cached archive checksum mismatch")
                if archive_format == "zstdtar":
                    shutil.unpack_archive(archive, destination, filter="data")
                else:
                    shutil.unpack_archive(archive, destination)
                if not (destination / "index.html").is_file():
                    raise ValueError("cached site is incomplete")
                print(f"Reusing cached documentation for {tag} ({archive_format})")
                return True
        except ((OSError, ValueError, shutil.ReadError, zipfile.BadZipFile, tarfile.TarError,
                 RuntimeError, EOFError, NotImplementedError, zlib.error, subprocess.SubprocessError)
                + ZSTD_ERRORS):
            # Never leave partial cached files mixed with a rebuilt site.
            shutil.rmtree(destination, ignore_errors=True)
            print(f"Documentation cache unavailable for {tag}; rebuilding")

    with tempfile.TemporaryDirectory(prefix="n64-docs-") as tag_temporary:
        source = Path(tag_temporary) / "source"
        source.mkdir()
        extract_tag(tag, source)
        archived_site = build_site(source)
        shutil.copytree(archived_site, destination)

    if archive:
        try:
            # Atomic publication avoids saving incomplete archives.
            with tempfile.TemporaryDirectory(dir=archive.parent) as temporary:
                staged = Path(shutil.make_archive(str(Path(temporary) / "site"), archive_format, destination))
                with staged.open("rb") as binary:
                    digest = hashlib.file_digest(binary, "sha256").hexdigest()
                staged_checksum = Path(temporary) / "checksum"
                staged_checksum.write_text(digest + "\n", encoding="ascii")
                os.replace(staged, archive)
                os.replace(staged_checksum, checksum)
            archive.parent.with_name(archive.parent.name + "-changed").touch()
        except ((OSError, ValueError, zipfile.BadZipFile, tarfile.TarError,
                 RuntimeError, EOFError, NotImplementedError) + ZSTD_ERRORS):
            print(f"Could not cache documentation for {tag}; generated site retained")
    return False


def main():
    parser = argparse.ArgumentParser(description="Build latest and tagged DocFX documentation")
    parser.add_argument(
        "--with-releases",
        action="store_true",
        help="Also build each release tag that contains a DocFX configuration",
    )
    parser.add_argument(
        "--release",
        action="append",
        default=[],
        help="Build one specific release tag (repeatable)",
    )
    args = parser.parse_args()

    releases = tagged_releases() if args.with_releases else args.release
    archive_hits = 0
    with tempfile.TemporaryDirectory(prefix="n64-docs-site-") as temporary:
        staging = Path(temporary) / "site"
        staging.mkdir()

        latest_site = build_site(ROOT)
        archive_cache = archive_cache_context() if args.with_releases else None
        shutil.copytree(latest_site, staging, dirs_exist_ok=True)
        shutil.rmtree(latest_site)

        versions = [{"id": "latest", "label": "Latest (main)", "path": ""}]
        for tag in releases:
            destination = staging / "versions" / tag
            if build_archived_site(tag, destination, archive_cache):
                archive_hits += 1
            versions.append({
                "id": tag,
                "label": tag,
                "path": f"versions/{tag}/",
            })

        selector = staging / "version-selector.js"
        shutil.copy2(SELECTOR_SOURCE, selector)
        (staging / "versions.json").write_text(
            json.dumps({"versions": versions}, indent=2) + "\n",
            encoding="utf-8",
        )

        postprocess_html(staging, "latest", staging, selector)
        for version in versions[1:]:
            postprocess_html(
                staging,
                version["id"],
                staging / version["path"],
                selector,
            )

        shutil.rmtree(OUTPUT, ignore_errors=True)
        shutil.copytree(staging, OUTPUT)

    if os.environ.get("GITHUB_OUTPUT"):
        status = ("enabled" if archive_cache else
                  "unavailable" if args.with_releases and os.environ.get("DOCS_ARCHIVE_CACHE") else
                  "disabled")
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
            print(f"historical_cache_status={status}", file=output)
            print(f"historical_cache_hits={archive_hits}", file=output)
            print(f"historical_cache_misses={len(releases) - archive_hits if archive_cache else 0}", file=output)
            print(f"historical_rebuilt={len(releases) - archive_hits}", file=output)


if __name__ == "__main__":
    main()
