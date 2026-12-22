#!/usr/bin/env python3
"""生成 SC64SS 游戏内面板使用的 12x12 点阵字形表（WenQuanYi.ttf）。"""

import ast
import re
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


ROOT = Path(__file__).resolve().parents[3]
OVERLAY = Path(__file__).with_name("ss_overlay.c")
VIEWER = Path(__file__).with_name("ff_view.c")
HOOK = Path(__file__).with_name("hook.c")
HEADER = Path(__file__).with_name("ss_font_cn.h")
OUTPUT = ROOT / "src/menu/ss_cn_font.c"
TTF = ROOT / "assets/fonts/WenQuanYi.ttf"

CELL_W = 12
CELL_H = 12
# WenQuanYi 的 unitsPerEm 为 1500，15px 时可见汉字约 12x11，能完整放入 12x12 网格。
FONT_SIZE = 15
THRESHOLD = 96


def render_glyph(font, char):
    image = Image.new("L", (CELL_W, CELL_H), 0)
    draw = ImageDraw.Draw(image)
    bbox = draw.textbbox((0, 0), char, font=font)
    width = bbox[2] - bbox[0]
    height = bbox[3] - bbox[1]
    x = (CELL_W - width) // 2 - bbox[0]
    y = (CELL_H - height) // 2 - bbox[1]
    draw.text((x, y), char, font=font, fill=255)
    rows = []
    for y in range(CELL_H):
        bits = 0
        for x in range(CELL_W):
            if image.getpixel((x, y)) >= THRESHOLD:
                bits |= 1 << (CELL_W - 1 - x)
        rows.append(bits << 4)
    return rows


def pack_rows(rows):
    return [(rows[i] << 16) | rows[i + 1] for i in range(0, CELL_H, 2)]


def main():
    source = "\n".join(path.read_text(encoding="utf-8") for path in (OVERLAY, VIEWER, HOOK))
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    source = re.sub(r"//[^\n]*", "", source)
    strings = re.findall(r'"(?:\\.|[^"\\])*"', source)
    characters = sorted(
        {char for raw in strings for char in ast.literal_eval(raw) if ord(char) > 127},
        key=ord,
    )

    font = ImageFont.truetype(str(TTF), FONT_SIZE)
    records = []
    for char in characters:
        records.append((ord(char), pack_rows(render_glyph(font, char))))

    header = HEADER.read_text(encoding="utf-8")
    header = re.sub(
        r"#define SS_CN_FONT_GLYPH_COUNT \d+u",
        f"#define SS_CN_FONT_GLYPH_COUNT {len(records)}u",
        header,
    )
    HEADER.write_text(header, encoding="utf-8", newline="\n")

    with OUTPUT.open("w", encoding="utf-8", newline="\n") as output:
        output.write("/* 由 assets/fonts/WenQuanYi.ttf 以 12x12 点阵生成，并按 Unicode 码点排序。 */\n")
        output.write('#include "../boot/hook/ss_font_cn.h"\n\n')
        output.write("const uint32_t sc64ss_cn_font[SS_CN_FONT_GLYPH_COUNT * SS_CN_FONT_WORDS_PER_GLYPH] __attribute__((aligned(16))) = {\n")
        for codepoint, pairs in records:
            values = ", ".join(f"0x{word:08X}u" for word in pairs)
            output.write(f"    0x{codepoint:08X}u, {values}, /* U+{codepoint:04X} */\n")
        output.write("};\n\n")
        output.write("/* ASCII 32..95 的 12x12 字形，每个字 6 个字。 */\n")
        output.write("const uint32_t sc64ss_ascii_font[64u * SS_ASCII_FONT_WORDS_PER_GLYPH] __attribute__((aligned(16))) = {\n")
        for codepoint in range(32, 96):
            pairs = pack_rows(render_glyph(font, chr(codepoint)))
            values = ", ".join(f"0x{word:08X}u" for word in pairs)
            output.write(f"    {values}, /* 0x{codepoint:02X} */\n")
        output.write("};\n")

    print(f"Generated {len(records)} CJK glyphs ({len(records) * 28} bytes) and 64 ASCII glyphs from {TTF}")


if __name__ == "__main__":
    main()
