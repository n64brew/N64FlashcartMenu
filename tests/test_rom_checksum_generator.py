import importlib.util
from contextlib import redirect_stderr
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

SCRIPT = Path(__file__).resolve().parents[1] / "tools/update_rom_checksums.py"
spec = importlib.util.spec_from_file_location("update_rom_checksums", SCRIPT)
generator = importlib.util.module_from_spec(spec)
spec.loader.exec_module(generator)

DIGEST = "a" * 40
BODY = f'<rom name="Test.z64" size="4096" crc="12345678" sha1="{DIGEST}"/>'
HEADER = '<header><name>Nintendo - Nintendo 64 (BigEndian)</name><version>2026-12-01</version></header>'


class GeneratorTest(unittest.TestCase):
    def xml(self, body):
        return f"<datafile>{HEADER}<game>{body}</game></datafile>".encode()

    def test_xml(self):
        swapped = BODY.replace(".z64", ".v64").replace("12345678", "abcdef01")
        little_endian = BODY.replace(".z64", ".n64").replace("12345678", "87654321")
        source = self.xml(BODY + BODY + swapped + little_endian)
        result = generator.generate(source)
        self.assertEqual(result.count("4096u"), 1)
        self.assertIn("0x12345678u", result)
        self.assertNotIn("0xabcdef01u", result)
        self.assertNotIn("0x87654321u", result)
        self.assertEqual(result, generator.generate(source))

    def test_cmp(self):
        source = f"""clrmamepro (
 name "Nintendo - Nintendo 64"
 version "2026.11.14"
 homepage "http://github.com/robloach/libretro-dats"
)
game (
 name "Test (USA)"
 rom ( name "Test.z64" size 4096 crc 12345678 sha1 {DIGEST} )
)
""".encode()
        self.assertIn("Libretro / No-Intro", generator.generate(source))

    def test_cmp_compact_blocks_and_quoted_parentheses(self):
        header = 'clrmamepro(name "Nintendo - Nintendo 64" version "2026.11.14")'
        first = (f'game(name "(" rom(name "Test (USA) #1.z64" size 4096 '
                 f'crc 12345678 sha1 {DIGEST}))')
        second = (f'game(name ")" rom(name "Test (Japan).z64" size 8192 '
                  f'crc abcdef01 sha1 {DIGEST}))')
        compact = f"{header}{first}# ignored )) (\n{second}"
        spaced = (
            'clrmamepro ( name "Nintendo - Nintendo 64" version "2026.11.14" )\n'
            f'game ( name "(" rom ( name "Test (USA) #1.z64" size 4096 '
            f'crc 12345678 sha1 {DIGEST} ) )\n'
            f'game ( name ")" rom ( name "Test (Japan).z64" size 8192 '
            f'crc abcdef01 sha1 {DIGEST} ) )'
        )
        self.assertEqual(generator.read_cmp(compact), generator.read_cmp(spaced))
        _, roms = generator.read_cmp(compact)
        self.assertEqual([rom["name"] for rom in roms],
                         ["Test (USA) #1.z64", "Test (Japan).z64"])
        result = generator.generate(compact.encode())
        self.assertIn("4096u, 0x12345678u", result)
        self.assertIn("8192u, 0xabcdef01u", result)

    def test_cmp_invalid_tokens(self):
        header = 'clrmamepro(name "Nintendo - Nintendo 64" version "2026.11.14")'
        for suffix in ('game(rom(name "unterminated)', 'game(rom(name "x.z64")',
                       'game(rom(name ))', 'game(( name "x" ))'):
            with self.subTest(suffix=suffix), self.assertRaises(ValueError):
                generator.read_cmp(header + suffix)

    def test_cmp_dump_flags(self):
        header = 'clrmamepro(name "Nintendo - Nintendo 64" version "2026.11.14")'
        good = f'game(rom(name "Good.z64" size 4096 crc 12345678 sha1 {DIGEST}))'
        for field in ("flags", "status"):
            for marker in ("baddump", "nodump", "BAD", "missing"):
                with self.subTest(field=field, marker=marker):
                    # Exclude marked records both with valid hashes and without them.
                    flagged = (
                        f'game(rom(name "Bad.z64" size 8192 crc abcdef01 '
                        f'sha1 {DIGEST} {field} {marker}))'
                        f'game(rom(name "Missing.z64" {field} {marker}))'
                    )
                    result = generator.generate((header + good + flagged).encode())
                    self.assertIn("4096u, 0x12345678u", result)
                    self.assertNotIn("8192u", result)
                    self.assertNotIn("0xabcdef01u", result)
        # A missing checksum without a bad/missing marker is still an error.
        with self.assertRaises(ValueError):
            generator.generate((header + good + 'game(rom(name "Invalid.z64" flags verified))').encode())

    def test_cli_write_and_check(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "input.dat"
            output = Path(directory) / "output.inc"
            source.write_bytes(self.xml(BODY))
            argv = [str(SCRIPT), str(source), "--output", str(output)]
            # Python <3.10 cannot use Path.write_text(newline=...). Ensure
            # generation uses the compatible open/write path instead.
            with patch.object(Path, "write_text", side_effect=TypeError("legacy Path.write_text")):
                with patch.object(sys, "argv", argv):
                    generator.main()
            self.assertEqual(output.read_bytes(), generator.generate(source.read_bytes()).encode())
            with patch.object(sys, "argv", argv + ["--check"]):
                generator.main()

            # The check must detect even line-ending-only differences, and
            # it must not rewrite a file that fails the comparison.
            crlf = output.read_bytes().replace(b"\n", b"\r\n")
            output.write_bytes(crlf)
            stderr = io.StringIO()
            with patch.object(sys, "argv", argv + ["--check"]), redirect_stderr(stderr):
                with self.assertRaises(SystemExit) as error:
                    generator.main()
            self.assertEqual(error.exception.code, 2)
            self.assertIn("Generated database differs", stderr.getvalue())
            self.assertEqual(output.read_bytes(), crlf)

    def test_invalid(self):
        for body in ("", BODY.replace("12345678", "bad"), BODY.replace("4096", "3"),
                     BODY.replace("/>", ' status="baddump"/>')):
            with self.subTest(body=body), self.assertRaises(ValueError):
                generator.generate(self.xml(body))

    def test_wrong_system(self):
        with self.assertRaises(ValueError):
            generator.generate(self.xml(BODY).replace(b"Nintendo 64 (BigEndian)", b"Nintendo 64DD"))


if __name__ == "__main__":
    unittest.main()
