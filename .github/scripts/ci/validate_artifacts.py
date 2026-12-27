#!/usr/bin/env python3
"""Check the shared ROM and each Makefile-produced cart copy before upload."""

import hashlib
import os
from pathlib import Path

ROM_PATHS = (
    "output/N64FlashcartMenu.n64",
    "output/menu.n64",
    "output/menu.bin",
    "output/OS64.v64",
    "output/OS64P.v64",
    "output/sc64menu.n64",
)
ELF_PATH = "build/N64FlashcartMenu.elf"


def validate(root):
    entries = []
    for name in (*ROM_PATHS, ELF_PATH):
        path = root / name
        size = path.stat().st_size
        with path.open("rb") as stream:
            magic = stream.read(4)
            if name == ELF_PATH:
                if magic != b"\x7fELF" or size < 52:
                    raise ValueError(f"{name}: invalid ELF header or size")
            elif magic != bytes.fromhex("80371240") or size < 4096:
                raise ValueError(f"{name}: invalid N64 ROM header or size")
            stream.seek(0)
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        entries.append((name, size, digest))
    if any(entry[1:] != entries[0][1:] for entry in entries[1:len(ROM_PATHS)]):
        raise ValueError("Flashcart ROM copies do not match the shared ROM")
    return entries


def main():
    entries = validate(Path("."))
    Path("output/SHA256SUMS").write_text(
        "".join(f"{digest}  {name}\n" for name, _, digest in entries), encoding="utf-8")
    summary = ["### Validated build artifacts", "", "| File | Bytes | SHA-256 |", "| --- | ---: | --- |"]
    for name, size, digest in entries:
        summary.append(f"| `{name}` | {size:,} | `{digest}` |")
    print("\n".join(summary))
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as output:
            output.write("\n".join(summary) + "\n")


if __name__ == "__main__":
    main()
