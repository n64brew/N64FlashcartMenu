import importlib.util
from pathlib import Path
import unittest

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
        result = generator.generate(self.xml(BODY + BODY + BODY.replace(".z64", ".v64")))
        self.assertEqual(result.count("4096u"), 1)
        self.assertIn("0x12345678u", result)
        self.assertEqual(result, generator.generate(self.xml(BODY + BODY + BODY.replace(".z64", ".v64"))))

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
