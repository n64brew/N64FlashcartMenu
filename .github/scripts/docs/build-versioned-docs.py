#!/usr/bin/env python3

import argparse
import json
import os
from pathlib import Path
import posixpath
import re
import shutil
import subprocess
import tarfile
import tempfile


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
    with tempfile.TemporaryDirectory(prefix="n64-docs-site-") as temporary:
        staging = Path(temporary) / "site"
        staging.mkdir()

        latest_site = build_site(ROOT)
        shutil.copytree(latest_site, staging, dirs_exist_ok=True)
        shutil.rmtree(latest_site)

        versions = [{"id": "latest", "label": "Latest (main)", "path": ""}]
        for tag in releases:
            with tempfile.TemporaryDirectory(prefix="n64-docs-") as tag_temporary:
                source = Path(tag_temporary) / "source"
                source.mkdir()
                extract_tag(tag, source)
                archived_site = build_site(source)
                destination = staging / "versions" / tag
                shutil.copytree(archived_site, destination)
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


if __name__ == "__main__":
    main()
