#!/usr/bin/env python3
"""Name, validate and migrate N64FlashcartMenu Datel cheat packs."""
import argparse
import os
import tempfile
from collections import defaultdict
from pathlib import Path
import re
import sys

ROM_EXTENSIONS = {".z64", ".v64", ".n64"}
PACK_NAME = re.compile(r"[A-Z0-9]{4}-[0-9A-F]{2}-[0-9A-F]{16}\.datel")
# The console's %x fields accept unpadded hexadecimal numbers and C whitespace.
# Require unsigned, whitespace-separated fields and check numeric limits below.
CODE = re.compile(rb"((?:0[xX])?[0-9a-fA-F]+)[ \t\r\f\v]+"
                  rb"((?:0[xX])?[0-9a-fA-F]+)(?:[ \t\r\f\v]+(.*))?")
MAX_BYTES = 128 * 1024
MAX_CODES = 64


def pack_name(path):
    with path.open("rb") as stream:
        header = stream.read(64)
    if len(header) != 64:
        raise ValueError("incomplete N64 header")
    magic = header[:4]
    if magic == bytes.fromhex("37804012"):
        header = bytes(header[i ^ 1] for i in range(64))
    elif magic == bytes.fromhex("40123780"):
        header = bytes(header[i ^ 3] for i in range(64))
    elif magic != bytes.fromhex("80371240"):
        raise ValueError("unrecognized N64 byte order")
    game = header[0x3B:0x3F]
    checksum = header[0x10:0x18]
    if not re.fullmatch(rb"[A-Z0-9]{4}", game) or checksum in (b"\0" * 8, b"\xff" * 8):
        raise ValueError("unusable ROM header identity")
    return f"{game.decode('ascii')}-{header[0x3F]:02X}-{checksum.hex().upper()}.datel"


def read_codes(path):
    with path.open("rb") as stream:
        data = stream.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES:
        raise ValueError("file exceeds 128 KiB")
    if b"\0" in data:
        raise ValueError("embedded NUL")
    entries = []
    for number, line in enumerate(data.split(b"\n"), 1):
        # Match on-console ordering, enable state, and description; ignore
        # comments, blank lines and alternate line endings/hex casing.
        line = line.removesuffix(b"\r").lstrip()
        disabled = line.startswith(b":")
        if disabled:
            line = line[1:].lstrip()
        if not line or line.startswith((b"#", b";", b"//")):
            continue
        match = CODE.fullmatch(line)
        if not match:
            raise ValueError(f"line {number}: expected hexadecimal address and value")
        address, value = int(match[1], 16), int(match[2], 16)
        if address > 0xFFFFFFFF or value > 0xFFFF or not (address or value):
            raise ValueError(f"line {number}: expected nonzero pair within 32-bit address and 16-bit value limits")
        if match[3] and len(match[3]) > 31:
            print(f"WARNING {path}:{number}: description will be truncated", file=sys.stderr)
        entries.append((address, value, not disabled, (match[3] or b"").lstrip()))
        if len(entries) > MAX_CODES:
            raise ValueError("more than 64 codes")
    return data, entries


def validate(directory):
    if not directory.is_dir():
        raise ValueError("pack directory does not exist")
    errors = 0
    seen = set()
    for path in sorted(directory.iterdir()):
        if path.suffix.lower() != ".datel":
            continue
        try:
            key = path.name.casefold()
            if key in seen:
                raise ValueError("duplicate case-insensitive pack identity")
            seen.add(key)
            if not PACK_NAME.fullmatch(path.name):
                raise ValueError("noncanonical pack filename")
            if path.name[8:24] in ("0" * 16, "F" * 16):
                raise ValueError("unusable header checksum")
            read_codes(path)
            print(f"OK {path.name}")
        except (OSError, ValueError) as exc:
            print(f"ERROR {path}: {exc}", file=sys.stderr)
            errors += 1
    return bool(errors)


def publish_codes(destination, data):
    # Stage in the same directory. Publish only after a successful write/close.
    # Windows rename refuses existing destinations; POSIX rename would overwrite,
    # so use an exclusive hard link instead. Unsupported filesystems fail safely.
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=destination.parent, prefix=".cheat-pack-",
                                         suffix=".tmp", delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        if os.name == "nt":
            os.rename(temporary, destination)
        else:
            os.link(temporary, destination)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def build(root, output, dry_run):
    root, output = root.resolve(), output.resolve()
    if not root.is_dir():
        raise ValueError("ROM directory does not exist")
    if output == root or root in output.parents:
        raise ValueError("output directory must be outside ROM directory")
    roms, cheats = defaultdict(list), defaultdict(list)
    for path in sorted(root.rglob("*")):
        if not path.is_file():
            continue
        key = (path.parent, path.stem.casefold())
        if path.suffix.lower() in ROM_EXTENSIONS:
            roms[key].append(path)
        elif path.suffix.lower() == ".datel":
            cheats[key].append(path)

    planned = {}
    errors = 0
    for key, files in cheats.items():
        if key not in roms:
            for path in files:
                print(f"UNMATCHED {path}")
            continue
        try:
            identities = {pack_name(rom) for rom in roms[key]}
            if len(identities) != 1:
                raise ValueError("sibling ROMs have different header identities")
            name = identities.pop()
            for path in files:
                data, entries = read_codes(path)
                if name in planned:
                    previous, _, previous_entries = planned[name]
                    if entries != previous_entries:
                        raise ValueError(f"conflicting identity {name}: {previous} and {path}")
                    print(f"DUPLICATE {path} -> {name}")
                else:
                    planned[name] = (path, data, entries)
        except (OSError, ValueError) as exc:
            print(f"ERROR {files[0]}: {exc}", file=sys.stderr)
            errors += 1

    existing = defaultdict(list)
    if output.exists():
        if not output.is_dir():
            raise ValueError("output is not a directory")
        for path in output.iterdir():
            existing[path.name.casefold()].append(path)
    pending = []
    for name, (source, data, entries) in sorted(planned.items()):
        matches = existing[name.casefold()]
        if matches:
            if len(matches) == 1 and matches[0].name == name and read_codes(matches[0])[1] == entries:
                print(f"EXISTS {name}")
            else:
                print(f"ERROR destination conflict: {name}", file=sys.stderr)
                errors += 1
        else:
            pending.append((name, data))
            print(f"{'WOULD CREATE' if dry_run else 'PLAN'} {source} -> {name}")
    if errors or dry_run or not pending:
        return bool(errors)
    output.mkdir(parents=True, exist_ok=True)
    for name, data in pending:
        destination = output / name
        publish_codes(destination, data)
        print(f"CREATED {destination}")
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    name = sub.add_parser("name", help="derive exact pack names from ROM headers")
    name.add_argument("roms", nargs="+", type=Path)
    check = sub.add_parser("validate", help="validate a flat shared pack directory")
    check.add_argument("directory", type=Path)
    migrate = sub.add_parser("build", help="copy sibling cheats into a shared pack")
    migrate.add_argument("rom_root", type=Path)
    migrate.add_argument("output", type=Path)
    migrate.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    try:
        if args.command == "name":
            for rom in args.roms:
                print(f"{pack_name(rom)}\t{rom}")
            return 0
        if args.command == "validate":
            return int(validate(args.directory))
        return int(build(args.rom_root, args.output, args.dry_run))
    except (OSError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
