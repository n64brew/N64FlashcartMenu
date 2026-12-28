import importlib.util
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from pathlib import Path

TOOL = Path(__file__).resolve().parents[1] / "tools" / "cheat_pack.py"
NAME = "NABE-01-123456789ABCDEF0.datel"
CODES = b"80000001 0001 Test\n: 80000002 0002 Disabled\n"


class CheatPackTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.roms = self.root / "roms"
        self.roms.mkdir()
        self.output = self.root / "pack"

    def run_tool(self, *args, success=True):
        result = subprocess.run([sys.executable, str(TOOL), *map(str, args)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0 if success else 1, result.stdout + result.stderr)
        return result.stdout + result.stderr

    def rom(self, stem, suffix=".z64", order=0, revision=1):
        header = bytearray(64)
        header[:4] = bytes.fromhex("80371240")
        header[0x10:0x18] = bytes.fromhex("123456789ABCDEF0")
        header[0x3B:0x40] = b"NABE" + bytes([revision])
        path = self.roms / (stem + suffix)
        path.write_bytes(bytes(header[i ^ order] for i in range(64)))
        return path

    def test_byte_orders(self):
        for suffix, order in ((".z64", 0), (".v64", 1), (".n64", 3)):
            self.assertIn(NAME, self.run_tool("name", self.rom("Game", suffix, order)))
        bad = self.roms / "bad.z64"
        bad.write_bytes(b"bad")
        self.run_tool("name", bad, success=False)

    def test_migration_duplicates_and_dry_run(self):
        self.rom("a").with_suffix(".datel").write_bytes(CODES)
        self.rom("b", ".n64", 3).with_suffix(".datel").write_bytes(CODES)
        (self.roms / "missing.datel").write_bytes(CODES)
        report = self.run_tool("build", self.roms, self.output, "--dry-run")
        self.assertIn("DUPLICATE", report)
        self.assertIn("UNMATCHED", report)
        self.assertFalse(self.output.exists())
        self.run_tool("build", self.roms, self.output)
        self.assertEqual((self.output / NAME).read_bytes(), CODES)
        self.assertIn("EXISTS", self.run_tool("build", self.roms, self.output))
        self.run_tool("validate", self.output)

    def test_normalized_duplicates_preserve_original_bytes(self):
        original = b"# Comment\n8000000A 00AF Test\n: 80000002 0002 Disabled\n"
        equivalent = b"; Different comment\r\n  8000000a\t00af Test\r\n:80000002 0002 Disabled\r\n"
        self.rom("a").with_suffix(".datel").write_bytes(original)
        other = self.rom("b").with_suffix(".datel")
        other.write_bytes(equivalent)
        self.assertIn("DUPLICATE", self.run_tool("build", self.roms, self.output))
        destination = self.output / NAME
        self.assertEqual(destination.read_bytes(), original)
        self.assertEqual(other.read_bytes(), equivalent)
        # An equivalent existing pack is kept exactly as it was.
        destination.write_bytes(equivalent)
        self.assertIn("EXISTS", self.run_tool("build", self.roms, self.output))
        self.assertEqual(destination.read_bytes(), equivalent)
        # Enable state and ordering must still distinguish conflicting lists.
        for different in (equivalent.replace(b":800", b"800"),
                          b": 80000002 0002 Disabled\n8000000A 00AF Test\n"):
            other.write_bytes(different)
            self.run_tool("build", self.roms, self.output, success=False)
            self.assertEqual(destination.read_bytes(), equivalent)

    def test_code_only_trailing_whitespace(self):
        original = b"80000001 0001\n: 80000002 0002\n"
        equivalent = b"80000001 0001\r\r\n: 80000002 0002\f\v\t \r\n"
        self.rom("a").with_suffix(".datel").write_bytes(original)
        other = self.rom("b").with_suffix(".datel")
        other.write_bytes(equivalent)
        self.assertIn("DUPLICATE", self.run_tool("build", self.roms, self.output))
        destination = self.output / NAME
        self.assertEqual(destination.read_bytes(), original)
        destination.write_bytes(equivalent)
        self.run_tool("validate", self.output)
        self.assertIn("EXISTS", self.run_tool("build", self.roms, self.output))
        # Meaningful description whitespace is not stripped.
        self.rom("a").with_suffix(".datel").write_bytes(b"80000001 0001 Test \n")
        other.write_bytes(b"80000001 0001 Test\n")
        fresh_output = self.root / "description-conflict"
        report = self.run_tool("build", self.roms, fresh_output, success=False)
        self.assertIn("conflicting identity", report)
        self.assertFalse(fresh_output.exists())
        self.assertEqual(destination.read_bytes(), equivalent)

    def test_console_compatible_numeric_fields(self):
        legacy = (b"80000001\f0001 Test\n"
                  b":8000001 0001 Short\n"
                  b"80000001\r0001 CR\n"
                  b"0x80000002\v2 Prefixed\n"
                  b"00080000003 00003 Padded\n")
        canonical = (b"80000001 0001 Test\n"
                     b":08000001 0001 Short\n"
                     b"80000001 0001 CR\n"
                     b"80000002 0002 Prefixed\n"
                     b"80000003 0003 Padded\n")
        self.rom("a").with_suffix(".datel").write_bytes(legacy)
        self.rom("b").with_suffix(".datel").write_bytes(canonical)
        self.assertIn("DUPLICATE", self.run_tool("build", self.roms, self.output))
        destination = self.output / NAME
        self.assertEqual(destination.read_bytes(), legacy)
        self.run_tool("validate", self.output)
        self.assertIn("EXISTS", self.run_tool("build", self.roms, self.output))

    def test_numeric_limits(self):
        self.output.mkdir()
        path = self.output / NAME
        path.write_bytes(b"FFFFFFFF FFFF Max\n0 1 Nonzero value\n")
        self.run_tool("validate", self.output)
        for bad in (b"100000000 1\n", b"80000001 10000\n",
                    b"0 0\n", b"-1 1\n", b"1 -1\n",
                    b"0x 1\n", b"80000001\n"):
            with self.subTest(bad=bad):
                path.write_bytes(bad)
                self.run_tool("validate", self.output, success=False)

    def test_publish_only_complete_files(self):
        spec = importlib.util.spec_from_file_location("cheat_pack", TOOL)
        pack = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(pack)
        self.output.mkdir()
        destination = self.output / NAME

        # Failure after writing but before publication leaves no canonical file.
        with patch.object(pack.os, "fsync", side_effect=OSError("simulated I/O failure")):
            with self.assertRaises(OSError):
                pack.publish_codes(destination, CODES)
        self.assertFalse(destination.exists())
        self.assertEqual(list(self.output.iterdir()), [])

        # A competing writer must not be overwritten at publication time.
        destination.write_bytes(b"existing")
        with self.assertRaises(FileExistsError):
            pack.publish_codes(destination, CODES)
        self.assertEqual(destination.read_bytes(), b"existing")
        self.assertEqual(list(self.output.iterdir()), [destination])
        destination.unlink()

        pack.publish_codes(destination, CODES)
        self.assertEqual(destination.read_bytes(), CODES)
        self.assertEqual(list(self.output.iterdir()), [destination])

    def test_conflicts_do_not_overwrite(self):
        self.rom("a").with_suffix(".datel").write_bytes(CODES)
        other = self.rom("b").with_suffix(".datel")
        other.write_bytes(b"80000003 0003\n")
        self.assertIn("conflicting identity", self.run_tool("build", self.roms, self.output, success=False))
        self.assertFalse(self.output.exists())
        other.unlink()
        self.output.mkdir()
        destination = self.output / NAME
        destination.write_bytes(b"80000004 0004\n")
        self.run_tool("build", self.roms, self.output, success=False)
        self.assertEqual(destination.read_bytes(), b"80000004 0004\n")

    def test_validation(self):
        self.output.mkdir()
        path = self.output / NAME
        path.write_bytes(CODES * 32)
        self.run_tool("validate", self.output)
        for bad in (CODES * 33, b"invalid\n", b"\0", b" " * (128 * 1024 + 1)):
            path.write_bytes(bad)
            self.run_tool("validate", self.output, success=False)

    def test_casefold_duplicate(self):
        self.output.mkdir()
        (self.output / NAME).write_bytes(CODES)
        duplicate = self.output / NAME.lower()
        if duplicate.exists():
            self.skipTest("case-insensitive volume cannot contain both filenames")
        duplicate.write_bytes(CODES)
        self.assertIn("duplicate case-insensitive pack identity",
                      self.run_tool("validate", self.output, success=False))

    def test_ambiguous_siblings(self):
        self.rom("a").with_suffix(".datel").write_bytes(CODES)
        self.rom("a", ".v64", 1, revision=2)
        self.run_tool("build", self.roms, self.output, success=False)
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
