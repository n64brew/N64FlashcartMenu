#!/usr/bin/env python3
"""Check generated local documentation links, resources and version entry points."""

import argparse
from html.parser import HTMLParser
import json
import os
from pathlib import Path
from urllib.parse import quote, unquote, urljoin, urlsplit

SITE_ORIGIN = "https://menu.summercart64.dev"


class Page(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.anchors = set()
        self.links = []
        self.base = None

    def handle_starttag(self, tag, attributes):
        attrs = dict(attributes)
        for key in (("id", "name") if tag == "a" else ("id",)):
            if attrs.get(key):
                self.anchors.add(attrs[key])
        if tag == "base":
            if self.base is None:
                self.base = attrs.get("href")
            return
        for key in (("href", "src", "poster", "data") if tag == "object" else ("href", "src", "poster")):
            if attrs.get(key):
                self.links.append(attrs[key])

    def handle_startendtag(self, tag, attributes):
        self.handle_starttag(tag, attributes)


def local_target(site, url):
    """Resolve a same-origin URL without allowing access beyond the site."""
    parsed = urlsplit(url)
    if parsed.scheme not in ("http", "https") or parsed.hostname != urlsplit(SITE_ORIGIN).hostname:
        return None
    target = (site / unquote(parsed.path).lstrip("/")).resolve()
    if target.is_dir():
        target = (target / "index.html").resolve()
    if not target.is_relative_to(site):
        raise ValueError("target escapes generated site")
    return target


def version_errors(site):
    errors = []
    for name in ("index.html", "version-selector.js", "versions.json"):
        if not (site / name).resolve().is_relative_to(site) or not (site / name).is_file():
            errors.append(f"Missing required site file: {name}")
    if errors:
        return errors
    try:
        versions = json.loads((site / "versions.json").read_text(encoding="utf-8"))["versions"]
        if not isinstance(versions, list) or not versions:
            raise ValueError("missing version entries")
        ids = set()
        for version in versions:
            version_id, path = version["id"], version["path"]
            if not isinstance(version_id, str) or not version_id or version_id in ids:
                raise ValueError("missing or duplicate version ID")
            ids.add(version_id)
            expected = "" if version_id == "latest" else f"versions/{version_id}/"
            if (path != expected or "\\" in version_id
                    or any(part in ("", ".", "..") for part in version_id.split("/"))):
                raise ValueError(f"invalid version path: {path!r}")
            target = (site / path / "index.html").resolve()
            version_directory = site if version_id == "latest" else site / "versions"
            if not target.is_relative_to(version_directory) or not target.is_file():
                errors.append(f"Missing version entry point: {path}index.html")
        if "latest" not in ids:
            errors.append("Missing latest version entry")
    except (OSError, ValueError, TypeError, KeyError) as exc:
        errors.append(f"Invalid versions.json: {exc}")
    return errors


def check_site(site):
    site = site.resolve()
    pages = {}
    for path in sorted(site.rglob("*.html")):
        if not path.is_file() or not path.resolve().is_relative_to(site):
            continue
        page = Page()
        page.feed(path.read_text(encoding="utf-8", errors="replace"))
        page.close()
        pages[path] = page

    # The generated site is read-only during validation. Reuse resolution and
    # file existence results across pages, fragments and query strings.
    targets = {}
    issues = set()
    checked = 0
    for path, page in pages.items():
        relative = path.relative_to(site)
        base = SITE_ORIGIN + "/" + quote(relative.as_posix(), safe="/")
        if page.base:
            try:
                base = urljoin(base, page.base)
            except ValueError:
                issues.add((str(relative), page.base, "invalid local URL"))
                continue
        for link in set(page.links):
            try:
                url = urljoin(base, link.strip())
                parsed = urlsplit(url)
                key = (parsed.scheme, parsed.netloc, parsed.path)
                if key not in targets:
                    target = local_target(site, url)
                    targets[key] = (target, target is not None and target.is_file())
                target, exists = targets[key]
                if target is None:
                    continue
                checked += 1
                if not exists:
                    issues.add((str(relative), link, "missing local target"))
                    continue
                fragment = unquote(parsed.fragment).split(":~:text=", 1)[0]
                if (fragment and fragment.lower() != "top" and target in pages
                        and fragment not in pages[target].anchors):
                    issues.add((str(relative), link, "missing HTML anchor"))
            except (ValueError, OSError, RuntimeError):
                issues.add((str(relative), link, "invalid local URL"))
    return len(pages), checked, sorted(issues), version_errors(site)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("site", type=Path)
    parser.add_argument("--strict", action="store_true", help="Fail on broken local links and anchors")
    args = parser.parse_args()
    pages, checked, issues, errors = check_site(args.site)
    for source, link, reason in issues:
        print(f"{source!r}: {link!r}: {reason}")
    for error in errors:
        print(f"Site structure error: {error}")
    summary = (f"Checked {pages} HTML pages and {checked} local references; "
               f"{len(issues)} broken links/resources and {len(errors)} site structure errors.")
    print(summary)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as output:
            print("### Documentation link validation", file=output)
            print(summary, file=output)
            if issues:
                print("See the link validation step log for affected pages and URLs.", file=output)
    if issues and os.environ.get("GITHUB_ACTIONS"):
        print(f"::warning::{len(issues)} broken local documentation references; see link validation logs.")
    return 1 if errors or (args.strict and issues) else 0


if __name__ == "__main__":
    raise SystemExit(main())
