#!/usr/bin/env python3
"""生成 SC64SS 游戏内面板使用的紧凑型中日韩字形表。"""

import ast
import re
from pathlib import Path

from PIL import Image, ImageFont


ROOT = Path(__file__).resolve().parents[3]
OVERLAY = Path(__file__).with_name("ss_overlay.c")
VIEWER = Path(__file__).with_name("ff_view.c")
HOOK = Path(__file__).with_name("hook.c")
HEADER = Path(__file__).with_name("ss_font_cn.h")
OUTPUT = ROOT / "src/menu/ss_cn_font.c"
TTF = ROOT / "assets/fonts/default.ttf"
ASCII_HEADER = Path(__file__).with_name("ss_font.h")


def main():
    source = "\n".join(path.read_text(encoding="utf-8") for path in (OVERLAY, VIEWER, HOOK))
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    source = re.sub(r"//[^\n]*", "", source)
    strings = re.findall(r'"(?:\\.|[^"\\])*"', source)
    characters = sorted(
        {char for raw in strings for char in ast.literal_eval(raw) if ord(char) > 127},
        key=ord,
    )

    font = ImageFont.truetype(str(TTF), 12)
    records = []
    for char in characters:
        mask = font.getmask(char)
        width, height = mask.size
        image = Image.new("L", (width, height))
        image.putdata(list(mask))
        image = image.resize((8, 8), Image.Resampling.LANCZOS)
        rows = []
        for y in range(8):
            bits = 0
            for x in range(8):
                if image.getpixel((x, y)) >= 96:
                    bits |= 0x80 >> x
            rows.append(bits)
        pairs = [(rows[i] << 24) | (rows[i + 1] << 16) | (rows[i + 2] << 8) | rows[i + 3]
                 for i in range(0, 8, 4)]
        records.append((ord(char), pairs))

    header = HEADER.read_text(encoding="utf-8")
    header = re.sub(
        r"#define SS_CN_FONT_GLYPH_COUNT \d+u",
        f"#define SS_CN_FONT_GLYPH_COUNT {len(records)}u",
        header,
    )
    HEADER.write_text(header, encoding="utf-8", newline="\n")

    with OUTPUT.open("w", encoding="utf-8", newline="\n") as output:
        output.write("/* 由 assets/fonts/default.ttf 按 12 像素栅格化，再缩为 8x8，并按 Unicode 码点排序。 */\n")
        output.write('#include "../boot/hook/ss_font_cn.h"\n\n')
        output.write("const uint32_t sc64ss_cn_font[SS_CN_FONT_GLYPH_COUNT * SS_CN_FONT_WORDS_PER_GLYPH] __attribute__((aligned(16))) = {\n")
        for codepoint, pairs in records:
            values = ", ".join(f"0x{word:08X}u" for word in pairs)
            output.write(f"    0x{codepoint:08X}u, {values}, /* U+{codepoint:04X} */\n")
        output.write("};\n\n")
        output.write("/* ss_font.h 中的 ASCII 8x8 字形，每个字按四行打包为一个字。 */\n")
        output.write("const uint32_t sc64ss_ascii_font[64u * 2u] __attribute__((aligned(16))) = {\n")
        ascii_source = ASCII_HEADER.read_text(encoding="utf-8")
        glyph_rows = re.findall(r"\{\s*((?:0x[0-9A-Fa-f]{2}\s*,?\s*){8})\}", ascii_source)
        if len(glyph_rows) != 64:
            raise RuntimeError(f"expected 64 ASCII glyphs in {ASCII_HEADER}, found {len(glyph_rows)}")
        for glyph in glyph_rows:
            rows = [int(value, 16) for value in re.findall(r"0x([0-9A-Fa-f]{2})", glyph)]
            words = [(rows[i] << 24) | (rows[i + 1] << 16) | (rows[i + 2] << 8) | rows[i + 3] for i in (0, 4)]
            output.write("    " + ", ".join(f"0x{word:08X}u" for word in words) + ",\n")
        output.write("};\n")

    print(f"Generated {len(records)} glyphs ({len(records) * 12} bytes) from {TTF}")


if __name__ == "__main__":
    main()
