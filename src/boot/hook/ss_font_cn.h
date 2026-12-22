/* 从 assets/fonts/WenQuanYi.ttf 以 12x12 点阵生成的游戏内面板常用字形子集。 */
#ifndef SS_FONT_CN_H
#define SS_FONT_CN_H

#include <stdint.h>

#define SS_FONT_W 12u
#define SS_FONT_H 12u
#define SS_CN_FONT_GLYPH_COUNT 140u
#define SS_CN_FONT_WORDS_PER_GLYPH 7u
#define SS_CN_FONT_BYTES (SS_CN_FONT_GLYPH_COUNT * SS_CN_FONT_WORDS_PER_GLYPH * 4u)
#define SS_ASCII_FONT_WORDS_PER_GLYPH 6u
#define SS_ASCII_FONT_BYTES (64u * SS_ASCII_FONT_WORDS_PER_GLYPH * 4u)

extern const uint32_t sc64ss_cn_font[SS_CN_FONT_GLYPH_COUNT * SS_CN_FONT_WORDS_PER_GLYPH];
extern const uint32_t sc64ss_ascii_font[64u * SS_ASCII_FONT_WORDS_PER_GLYPH];

#endif
