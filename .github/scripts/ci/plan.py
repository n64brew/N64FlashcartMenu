#!/usr/bin/env python3
"""Conservatively select checks for the effective changes in a pull request."""

import json
import os
from pathlib import Path
import subprocess

ALL = frozenset(("host", "rom", "docs"))


def classify(paths):
    checks = set()
    for path in paths:
        if path.startswith("docs/") or path in (
            "README.md", "CONTRIBUTING.md", "CHANGELOG.md", "LICENSE.md",
            "index.md", "toc.yml", "docfx.json", "Doxyfile",
        ) or path.startswith((".github/scripts/docs/", ".devcontainer/doc-builder/")):
            checks.add("docs")
        elif path.startswith("tests/") and path.endswith((".c", ".h", ".mk")):
            checks.add("host")
        elif path == "tests/Makefile":
            checks.add("host")
        elif path.startswith("tests/") and path.endswith((".md", ".yml")):
            # DocFX consumes Markdown and YAML throughout the repository.
            checks.update(("host", "docs"))
        elif path.startswith(".devcontainer/ci/") and not path.endswith((".md", ".yml")):
            checks.update(("host", "rom"))
        else:
            # Source code, assets, submodules, Python tests, workflows and any
            # unrecognized path can affect multiple build products.
            return ALL
    return checks or ALL


def git(*args):
    return subprocess.check_output(["git", *args], stderr=subprocess.PIPE)


def plan(event_name, event):
    # Pushes, releases and manual runs retain their complete existing checks.
    if event_name != "pull_request":
        return ALL
    try:
        pr = event["pull_request"]
        base, head = pr["base"]["sha"], pr["head"]["sha"]
        # Checkout must be the actual GitHub PR merge commit, not merely the
        # feature branch head. Never skip checks on incomplete/ambiguous data.
        parents = git("show", "-s", "--format=%P", "HEAD").decode().split()
        if parents != [base, head]:
            return ALL
        # --no-renames reports both old and new paths when files move.
        changed = git("diff", "--name-only", "-z", "--no-renames", base, "HEAD", "--")
        return classify(os.fsdecode(path) for path in changed.split(b"\0") if path)
    except (KeyError, TypeError, ValueError, OSError, subprocess.SubprocessError):
        return ALL


def main():
    try:
        event = json.loads(Path(os.environ["GITHUB_EVENT_PATH"]).read_text())
        selected = plan(os.environ["GITHUB_EVENT_NAME"], event)
    except (KeyError, ValueError, OSError):
        selected = ALL
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
        for check in sorted(ALL):
            print(f"{check}={str(check in selected).lower()}", file=output)
    print("Selected CI checks:", ", ".join(sorted(selected)))


if __name__ == "__main__":
    main()
