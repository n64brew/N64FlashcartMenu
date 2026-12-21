/* SC64SS 即时存档：游戏内面板及所有绘制到屏幕上的内容。
 * 由 hook.c 在状态引擎和 SD 镜像逻辑之后包含（依赖 pio_*、pi_dma、sd_*、
 * st_hdr、state_do_save、hook_cfg、pad_dma_poll、si_wait）。
 *
 * 所有代码都在游戏暂停时的异常上下文中运行：VI 继续显示当前画面；我们通过非缓存段直接
 * 绘制到该缓冲区，并通过自己的 SI 传输读取手柄。玩家离开面板后，游戏恢复运行，下一帧
 * 会自然覆盖我们绘制的内容。 */

#include "ss_font.h"
#include "ss_font_cn.h"

#define STATE_OP_MENU   9u
#define VI_Y_SCALE_REG  (*(vu32 *)0xA4400034u)
#define SC64_CMD_TIME_GET 0x74u                /* 't' */
#define MENU_MAX_ROWS   8u
#define MSG_TICKS       75u                    /* 按键组合提示约显示 1.25 秒 */

/* 暂停时显示的画面信息 */
struct ov_screen {
    uint32_t fb;        /* 当前显示缓冲区的 KSEG1 地址 */
    uint32_t width;     /* 行跨度（VI_WIDTH） */
    uint32_t vis;       /* 屏幕实际显示的列数；面板按此宽度布局 */
    uint32_t height;
    uint32_t bpp;       /* 每像素字节数：2 或 4 */
    uint32_t scale;     /* 显示列数小于 512 时为 1，否则为 2 */
    uint32_t height_all;   /* VI 显示的总行数，包含 hook 所在区域（借用内存模式下截图从暂存区读取；
                            * 面板不会绘制到 hook 所在区域） */
};

static uint32_t thumb_buf[THUMB_BYTES / 4u] __attribute__((aligned(16))) = {0};
static uint32_t thumb_ready = 0;               /* thumb_buf 中保存着下一次存档对应的画面 */
/* fb_origins（最近显示过的缓冲区列表）在下方 ov_field_base 前定义。 */
static uint32_t fb_expect_width = 0;             /* 已加载游戏的 VI_WIDTH；实时 VI 匹配后才绘制 */
static const char *msg_text = 0;
static uint32_t msg_ticks = 0;
static uint32_t menu_saves = 0, menu_loads = 0, menu_opens = 0;
#define MENU_VIEW_KEY   0x0001u                     /* 存档行上的 C 右：查看冻结画面 */
#define MENU_CAM_ROW    1u                          /* 游戏页中的“自由镜头”行 */
#define MENU_SLOTS_FOOT "A读 Z存 C>镜 B关 >游戏"

/* ---- 颜色 ------------------------------------------------------------------ */
static uint32_t ov_rgb(const struct ov_screen *s, uint32_t r, uint32_t g, uint32_t b) {   /* 0..255 each */
    if (s->bpp == 2u) {
        return ((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | 1u;
    }
    return (r << 24) | (g << 16) | (b << 8) | 0xFFu;
}

static uint32_t fb_origins[3] = {0};           /* 最近显示过的缓冲区；提示文字会绘制到这些缓冲区 */

/* 隔行模式会从相差一行的两个起始地址显示同一缓冲区（奇数场向内偏移一行）。缓冲区从较低地址开始；
 * 若从另一个地址按完整高度绘制，就会越过缓冲区末尾，写坏游戏保存在那里的数据（曾导致 640x480
 * 游戏的堆块头被面板变暗操作破坏，后续释放内存时崩溃）。 */
static uint32_t ov_field_base(uint32_t origin) {
    if (!vi_fld_lineoff || (vi_fld_seen != 3u)) return origin;
    uint32_t d = (vi_fld_lineoff > 0) ? (uint32_t)vi_fld_lineoff : (uint32_t)(-vi_fld_lineoff);
    if (((vi_fld_origin[0] + d) == vi_fld_origin[1]) || ((vi_fld_origin[1] + d) == vi_fld_origin[0])) {
        uint32_t lo = (vi_fld_origin[0] < vi_fld_origin[1]) ? vi_fld_origin[0] : vi_fld_origin[1];
        if ((origin == lo) || (origin == lo + d)) return lo;
    }
    for (uint32_t k = 0; k < 3u; k++) {
        if (fb_origins[k] && (origin == fb_origins[k] + d)) return fb_origins[k];
        if (fb_origins[k] && (fb_origins[k] == origin + d)) return origin;
    }
    return origin;
}

static void ov_screen_read(struct ov_screen *s) {
    uint32_t status = VI_STATUS_REG, origin = VI_ORIGIN_REG & 0x00FFFFFFu, width = VI_WIDTH_REG;
    uint32_t vv = VI_V_VIDEO_REG, ys = VI_Y_SCALE_REG & 0xFFFu;
    if (vi_frz_active && vi_frz_base0) origin = vi_frz_base0;   /* 冻结期间 ORIGIN 会随场交替 */
    origin = ov_field_base(origin);
    s->fb = 0xA0000000u | origin;
    s->width = width;
    s->bpp = ((status & 3u) == 3u) ? 4u : 2u;
    uint32_t lines = (((vv & 0x3FFu) - (vv >> 16)) / 2u);
    uint32_t h = (ys ? (lines * ys) / 1024u : lines);
    if (h < 200u) h = 240u;
    if (h > 480u) h = 480u;
    /* 确保扫描行不越过 RDRAM 边界 */
    if (width && (origin < 0x00800000u)) {
        uint32_t max_all = (0x00800000u - origin) / (width * s->bpp);
        if (h > max_all) h = max_all;
    } else {
        h = 0;
    }
    s->height_all = h;
    /* 不得越过 hook 所在区域（0x807D0000，常驻和借用模式均适用）：有些缓冲区会延伸到 RAM 顶部
     *（例如《恶魔城：暗影之王》的隔行高分辨率模式，以及《Rush 2049》和《夺宝奇兵》的高分辨率菜单），
     * 面板不能在 hook 上变暗或绘制。借用模式下的截图仍会从暂存区取得这些行（hook.c shot_take）。 */
    if (width && (origin < HOOK_HOME_OFF)) {
        uint32_t max_h = (HOOK_HOME_OFF - origin) / (width * s->bpp);
        if (h > max_h) h = max_h;
    } else {
        h = 0;
    }
    s->height = h;
    /* 根据 VI 窗口和水平缩放计算实际显示列数。《恶魔城：暗影之王》的高分辨率模式在 640 列跨度中
     * 只绘制并显示 490 列（整个窗口的 X_SCALE 约为 0.77）；其余部分既不显示，也不会由游戏重绘。
     * 若按完整跨度布局面板，面板会宽出约三分之一、右侧被截断，并留下闪烁残影。 */
    uint32_t hv = VI_H_VIDEO_REG, xs = VI_X_SCALE_REG & 0xFFFu;
    uint32_t cols = ((hv & 0x3FFu) > (hv >> 16)) ? ((hv & 0x3FFu) - (hv >> 16)) : 0u;
    uint32_t vis = xs ? (cols * xs) / 1024u : width;
    if ((vis < 256u) || (vis > width)) vis = width;
    s->vis = vis;
    s->scale = (vis >= 512u) ? 2u : 1u;
}

static uint32_t ov_screen_ok(const struct ov_screen *s) {
    return ((s->fb & 0x00FFFFFFu) != 0) && (s->width >= 256u) && (s->width <= 640u) && (s->vis >= 256u) &&
           (s->height >= 160u);
}
#if SC64SS_CARD_DIRECT
/* 检查整个缓冲区高度；用于访问期间的显示模式切换。切换操作要求当前显示缓冲区完全避开 hook 区域
 *（hook.c bufsw_begin）。 */
static uint32_t ov_mode_ok(const struct ov_screen *s) {
    return ((s->fb & 0x00FFFFFFu) != 0) && (s->width >= 256u) && (s->width <= 640u) && (s->vis >= 256u) &&
           (s->height_all >= 160u);
}
#endif

#define OV_STASH_CART   FRAME_STASH_PI         /* 面板下方的原始画面暂存区：卡带 SDRAM 中存档槽之后的位置（hook.c） */
static uint32_t stash_origin = 0, stash_len = 0;

/* 将当前画面备份到卡带，以便稍后恢复（面板内存档前先保存干净画面，避免存档包含面板；
 * 读档后则保留该画面，直到恢复后的游戏绘制第一帧）。 */
#if SC64SS_CARD_DIRECT
static uint32_t frame_stash(void) {           /* 卡带直连模式没有画面暂存区（面板内存档会保留面板画面） */
    stash_len = 0;
    return 0;
}
#else
static uint32_t frame_stash(void) {
    struct ov_screen s;
    ov_screen_read(&s);
    stash_len = 0;
    if (!ov_screen_ok(&s)) return 0;
    uint32_t len = (s.width * s.height * s.bpp + 15u) & ~15u;
    if (len > FRAME_STASH_LEN) return 0;    /* 暂存区为 1.25 MiB，足以容纳所有模式；否则面板内存档会将面板一起保存 */
    stash_origin = s.fb & 0x00FFFFFFu;
    dcache_writeback_all();
    for (uint32_t off = 0; off < len; off += STATE_CHUNK) {
        uint32_t n = ((len - off) < STATE_CHUNK) ? (len - off) : STATE_CHUNK;
        if (!pi_dma(0x80000000u | (stash_origin + off), OV_STASH_CART + off, n, 1u)) return 0;
    }
    stash_len = len;
    return 1;
}
#endif

/* 当前显示缓冲区在 RDRAM 中的范围（从 0x80000000 起算的偏移和字节长度）。 */
static void ov_disp_range(uint32_t *start, uint32_t *len) {
    struct ov_screen s;
    ov_screen_read(&s);
    *start = 0; *len = 0;
    if (!ov_screen_ok(&s)) return;
    *start = s.fb & 0x00FFFFFFu;
    *len = (s.width * s.height * s.bpp + 15u) & ~15u;
}

/* 面板显示期间存档时，将打开面板时暂存的干净画面写回存档中的显示缓冲区（卡带 -> 中转缓冲区 -> 存档），
 * 这样存档不含面板，屏幕显示也不会发生变化。 */
#define bounce_buf bounce                 /* hook.c 的 8 KiB 中转缓冲区：不会同时使用（借用模式的存档复制会先结束，PNG 写入有独立操作） */
static void slot_patch_clean_frame(uint32_t slot_base) {
    if (!stash_len) return;
    uint32_t image = st_hdr.image_len;
    for (uint32_t off = 0; off < stash_len; off += sizeof(bounce_buf)) {
        uint32_t n = ((stash_len - off) < sizeof(bounce_buf)) ? (stash_len - off) : sizeof(bounce_buf);
        uint32_t dst = stash_origin + off;
        if (dst + n > image) break;              /* 缓冲区位于存档镜像范围之外 */
        if (!pi_dma((uint32_t)(uintptr_t)bounce_buf, OV_STASH_CART + off, n, 0u)) return;
        if (!pi_dma((uint32_t)(uintptr_t)bounce_buf, slot_base + STATE_IMAGE_OFF + dst, n, 1u)) return;
    }
}


static void ov_px(const struct ov_screen *s, uint32_t x, uint32_t y, uint32_t color) {
    if ((x >= s->width) || (y >= s->height)) return;
    if (s->bpp == 2u) {
        *(vu16 *)(s->fb + (y * s->width + x) * 2u) = (uint16_t)color;
    } else {
        *(vu32 *)(s->fb + (y * s->width + x) * 4u) = color;
    }
}

static void ov_rect(const struct ov_screen *s, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint32_t color) {
    for (uint32_t y = y0; y < y0 + h; y++) {
        if (y >= s->height) break;
        if (s->bpp == 2u) {
            vu16 *row = (vu16 *)(s->fb + (y * s->width + x0) * 2u);
            for (uint32_t x = 0; (x < w) && (x0 + x < s->width); x++) row[x] = (uint16_t)color;
        } else {
            vu32 *row = (vu32 *)(s->fb + (y * s->width + x0) * 4u);
            for (uint32_t x = 0; (x < w) && (x0 + x < s->width); x++) row[x] = color;
        }
    }
}

/* 调暗实际显示的画面以突出面板（超出可见范围的列不会显示，且游戏无需重绘，因此保持原样）。 */
static void ov_dim(const struct ov_screen *s) {
    for (uint32_t y = 0; y < s->height; y++) {
        if (s->bpp == 2u) {
            vu16 *p = (vu16 *)(s->fb + y * s->width * 2u);
            for (uint32_t x = 0; x < s->vis; x++) {
                uint32_t v = p[x];
                p[x] = (uint16_t)(((v >> 2) & 0x39CEu) | 1u);      /* each channel / 4 */
            }
        } else {
            vu32 *p = (vu32 *)(s->fb + y * s->width * 4u);
            for (uint32_t x = 0; x < s->vis; x++) {
                uint32_t v = p[x];
                p[x] = ((v >> 2) & 0x3F3F3F00u) | 0xFFu;
            }
        }
    }
}

/* 默认字库生成的常用汉字表位于卡带 SDRAM / 扩展闪存中。 */
#define SS_CN_FONT_PI    0x13F96000u
#define SS_CN_FONT_PI_CD 0x14034000u
#if SC64SS_CARD_DIRECT
#define OV_CN_FONT_ADDR (0xA0000000u | SS_CN_FONT_PI_CD)
#else
#define OV_CN_FONT_ADDR (0xA0000000u | SS_CN_FONT_PI)
#endif

static const volatile uint32_t *ov_cn_glyph(uint32_t codepoint) {
    const volatile uint32_t *font = (const volatile uint32_t *)OV_CN_FONT_ADDR;
    uint32_t lo = 0, hi = SS_CN_FONT_GLYPH_COUNT;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        uint32_t found = font[mid * SS_CN_FONT_WORDS_PER_GLYPH];
        if (found < codepoint) lo = mid + 1u;
        else hi = mid;
    }
    return font + lo * SS_CN_FONT_WORDS_PER_GLYPH + 1u;
}

static uint32_t ov_utf8_next(const uint8_t **text) {
    uint32_t c = *(*text)++;
    if (c < 0x80u) return c;
    if ((c & 0xF0u) == 0xE0u) {
        uint32_t c1 = *(*text)++, c2 = *(*text)++;
        return ((c & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
    }
    return '?';
}

static void ov_text(const struct ov_screen *s, uint32_t x, uint32_t y, const char *str, uint32_t color) {
    uint32_t sc = s->scale;
    const uint8_t *text = (const uint8_t *)str;
    while (*text) {
        uint32_t c = ov_utf8_next(&text);
        uint32_t cn = c >= 0x80u;
        const uint8_t *ascii = 0;
        const volatile uint32_t *glyph = 0;
        if (c < 0x80u) {
            if ((c >= 97u) && (c <= 122u)) c -= 32u; /* 英文小写转大写；ROM 标题也可能含小写字母 */
            if ((c < 32u) || (c > 95u)) c = 63u;
            ascii = font8x8[c - 32u];
        } else {
            glyph = ov_cn_glyph(c);
        }
        for (uint32_t gy = 0; gy < 8u; gy++) {
            uint32_t bits = cn ? ((glyph[gy / 4u] >> (24u - 8u * (gy & 3u))) & 0xFFu) : ascii[gy];
            for (uint32_t gx = 0; gx < 8u; gx++) {
                if (!(bits & (0x80u >> gx))) continue;
                for (uint32_t dy = 0; dy < sc; dy++) {
                    for (uint32_t dx = 0; dx < sc; dx++) ov_px(s, x + gx * sc + dx, y + gy * sc + dy, color);
                }
            }
        }
        x += 7u * sc;
    }
}

/* ---- 文本辅助函数（不依赖 libc） -------------------------------------------- */
static char *ov_cat(char *d, const char *src) {
    while (*src) *d++ = *src++;
    *d = 0;
    return d;
}

static char *ov_num2(char *d, uint32_t bcd) {           /* 两位 BCD 数字 */
    *d++ = (char)('0' + ((bcd >> 4) & 0xFu));
    *d++ = (char)('0' + (bcd & 0xFu));
    *d = 0;
    return d;
}

static char *ov_dec(char *d, uint32_t v) {
    char tmp[12];
    uint32_t n = 0;
    do { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v);
    while (n) *d++ = tmp[--n];
    *d = 0;
    return d;
}

/* 根据 SC64 RTC 的两个字生成“20YY-MM-DD HH:MM”；时钟不可用时显示“无时钟”。 */
static void ov_stamp_text(char *d, uint32_t date, uint32_t time) {
    uint32_t year = (date >> 16) & 0xFFu, month = (date >> 8) & 0xFFu, day = date & 0xFFu;
    uint32_t hour = (time >> 16) & 0xFFu, minute = (time >> 8) & 0xFFu;
    if ((date == 0) || (month == 0) || (month > 0x12u) || (day == 0) || (day > 0x31u)) {
        ov_cat(d, "无时钟");
        return;
    }
    d = ov_cat(d, "20"); d = ov_num2(d, year); *d++ = '-'; d = ov_num2(d, month); *d++ = '-'; d = ov_num2(d, day);
    *d++ = ' '; d = ov_num2(d, hour); *d++ = ':'; d = ov_num2(d, minute); *d = 0;
}

/* 读取卡带时钟并写入头部（不可用时为 0） */
static void ov_stamp_now(uint32_t *date, uint32_t *time) {
    uint32_t d0 = 0, d1 = 0;
    *date = 0; *time = 0;
    if (!ensure_unlocked()) return;
    if (!sc64_command_long(SC64_CMD_TIME_GET, 0, 0, CMD_TIMEOUT_TICKS)) return;
    pio_read(SC64_DATA0, &d0);
    pio_read(SC64_DATA1, &d1);
    *time = d0;
    *date = d1;
}

/* ---- 缩略图 ------------------------------------------------------------------ */
/* 将当前画面缩小采样为 80x60 RGBA5551，并写入 thumb_buf。 */
static void thumb_capture(void) {
    struct ov_screen s;
    ov_screen_read(&s);
    thumb_ready = 0;
    if (!ov_screen_ok(&s)) return;
    uint32_t sx = s.vis / THUMB_W, sy = s.height / THUMB_H;
    if (sx == 0) sx = 1;
    if (sy == 0) sy = 1;
    vu16 *dst = (vu16 *)thumb_buf;
    for (uint32_t y = 0; y < THUMB_H; y++) {
        vi_frz_service();
        for (uint32_t x = 0; x < THUMB_W; x++) {
            uint32_t px = x * sx, py = y * sy, v;
            if (s.bpp == 2u) {
                v = *(vu16 *)(s.fb + (py * s.width + px) * 2u);
            } else {
                uint32_t c = *(vu32 *)(s.fb + (py * s.width + px) * 4u);
                v = (((c >> 27) & 31u) << 11) | (((c >> 19) & 31u) << 6) | (((c >> 11) & 31u) << 1) | 1u;
            }
            dst[y * THUMB_W + x] = (uint16_t)v;
        }
    }
    thumb_ready = 1;
}

/* 存档成功后，将捕获的缩略图写入存档槽。 */
static void thumb_store(uint32_t slot_base) {
    if (!thumb_ready) return;
    dcache_writeback_all();
    pi_dma((uint32_t)(uintptr_t)thumb_buf, slot_base + STATE_THUMB_OFF, THUMB_BYTES, 1u);
}

#if SC64SS_CARD_DIRECT
/* 卡带直连模式：从高亮存档文件中读取缩略图（sd_read_head 已定位文件）；
 * 通过 8 KiB 中转缓冲区分段读取缩略图扇区。 */
static void thumb_draw(const struct ov_screen *s, uint32_t slot_base, uint32_t x0, uint32_t y0) {
    (void) slot_base;
    const vu32 *src = (const vu32 *)(0xA0000000u | ((uint32_t)(uintptr_t)bounce_buf & 0x1FFFFFFFu));
    uint32_t sc = s->scale;
    if (!cd_begin(cd_thumb_slot, 0)) return;
    for (uint32_t part = 0; part < 2u; part++) {
        uint32_t b0 = part ? sizeof(bounce_buf) : 0u;
        uint32_t cnt = part ? (THUMB_BYTES - sizeof(bounce_buf)) : sizeof(bounce_buf);
        dcache_writeback_all();
        if (!cd_xfer(STATE_THUMB_OFF / 512u + b0 / 512u, (uint32_t)(uintptr_t)bounce_buf, (cnt + 511u) / 512u, 0)) return;
        for (uint32_t y = 0; y < THUMB_H; y++) {
            for (uint32_t x = 0; x < THUMB_W; x += 2u) {
                uint32_t b = (y * THUMB_W + x) * 2u;
                if ((b < b0) || (b >= b0 + cnt)) continue;
                uint32_t w = src[(b - b0) / 4u];
                uint32_t p0 = w >> 16, p1 = w & 0xFFFFu;
                uint32_t c0 = p0, c1 = p1;
                if (s->bpp == 4u) {
                    c0 = ((((p0 >> 11) & 31u) * 255u / 31u) << 24) | ((((p0 >> 6) & 31u) * 255u / 31u) << 16) | ((((p0 >> 1) & 31u) * 255u / 31u) << 8) | 0xFFu;
                    c1 = ((((p1 >> 11) & 31u) * 255u / 31u) << 24) | ((((p1 >> 6) & 31u) * 255u / 31u) << 16) | ((((p1 >> 1) & 31u) * 255u / 31u) << 8) | 0xFFu;
                }
                ov_rect(s, x0 + x * sc, y0 + y * sc, sc, sc, c0);
                ov_rect(s, x0 + (x + 1u) * sc, y0 + y * sc, sc, sc, c1);
            }
        }
    }
}
#else
/* 将卡带 SDRAM 中的存档缩略图直接绘制到屏幕。 */
static void thumb_draw(const struct ov_screen *s, uint32_t slot_base, uint32_t x0, uint32_t y0) {
    uint32_t src = 0xA0000000u | (slot_base + STATE_THUMB_OFF);
    uint32_t sc = s->scale;
    for (uint32_t y = 0; y < THUMB_H; y++) {
        for (uint32_t x = 0; x < THUMB_W; x += 2u) {
            uint32_t w;
            if (!pio_read(src + (y * THUMB_W + x) * 2u, &w)) return;
            uint32_t p0 = w >> 16, p1 = w & 0xFFFFu;
            uint32_t c0 = p0, c1 = p1;
            if (s->bpp == 4u) {
                c0 = ((((p0 >> 11) & 31u) * 255u / 31u) << 24) | ((((p0 >> 6) & 31u) * 255u / 31u) << 16) | ((((p0 >> 1) & 31u) * 255u / 31u) << 8) | 0xFFu;
                c1 = ((((p1 >> 11) & 31u) * 255u / 31u) << 24) | ((((p1 >> 6) & 31u) * 255u / 31u) << 16) | ((((p1 >> 1) & 31u) * 255u / 31u) << 8) | 0xFFu;
            }
            ov_rect(s, x0 + x * sc, y0 + y * sc, sc, sc, c0);
            ov_rect(s, x0 + (x + 1u) * sc, y0 + y * sc, sc, sc, c1);
        }
    }
}
#endif

/* ---- 面板 -------------------------------------------------------------------------- */
static void menu_draw_frame(const struct ov_screen *s, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h) {
    uint32_t sc = s->scale;
    ov_rect(s, x0, y0, w, h, ov_rgb(s, 235, 235, 235));
    ov_rect(s, x0 + 2u * sc, y0 + 2u * sc, w - 4u * sc, h - 4u * sc, ov_rgb(s, 16, 24, 64));
}

/* 页脚区域：先清空，再绘制文字（文字函数只写入点亮的像素）。 */
static void menu_footer(const struct ov_screen *s, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, const char *text, uint32_t color) {
    uint32_t sc = s->scale;
    ov_rect(s, x0 + 2u * sc, y0 + h - 18u * sc, w - 4u * sc, 16u * sc, ov_rgb(s, 16, 24, 64));
    ov_text(s, x0 + 8u * sc, y0 + h - 14u * sc, text, color);
}

static void menu_rom_title(char *d) {
    uint32_t w;
    char *p = d;
    for (uint32_t i = 0; i < 5u; i++) {
        if (!pio_read(0xB0000020u + 4u * i, &w)) break;
        for (uint32_t k = 0; k < 4u; k++) {
            char c = (char)((w >> (24u - 8u * k)) & 0xFFu);
            if ((c < 32) || (c > 126)) c = ' ';
            *p++ = c;
        }
    }
    *p = 0;
    while ((p > d) && (p[-1] == ' ')) *--p = 0;   /* 去除末尾空格 */
}

/* 按面板顺序将按键掩码转换为文字，例如“L+R+开始”。 */
static const char *const btn_names[14] = {"L", "R", "Z", "A", "B", "开始", "上", "下", "左", "右",
                                          "C上", "C下", "C左", "C右"};
static const uint8_t btn_bits[14] = {5, 4, 13, 15, 14, 12, 11, 10, 9, 8, 3, 2, 1, 0};
static char *combo_text(uint32_t mask, char *d) {
    char *p = d;
    *p = 0;
    for (uint32_t i = 0; i < 14u; i++) {
        if (!(mask & (1u << btn_bits[i]))) continue;
        if (p != d) *p++ = '+';
        p = ov_cat(p, btn_names[i]);
    }
    if (p == d) ov_cat(d, "无");
    return d;
}

static const char *const speed_names[5] = {"正常", "1/2", "1/4", "1/8", "逐帧"};
static const uint32_t speed_divs[5] = {1u, 2u, 4u, 8u, SPEED_STEP};
static const char *const sound_names[2] = {"降低音调", "断续播放"};

/* 统计空闲存档槽；except 指定一个不参与统计的槽（SLX_NONE 表示不排除）。 */
static uint32_t card_empties(uint32_t n, uint32_t except) {
    uint32_t c = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t st = 0;
        if (i == except) continue;
        slx_rd(SLX_CARD + 12u * i, &st);
        if (!(st & 0xFFu)) c++;
    }
    return c;
}

/* 返回值：0 表示继续游戏，1 表示加载 st_slot。存档操作在本函数内完成。
 * 面板分为两页，按 L/R 切换：存档槽和游戏设置（速度等）。 */
static uint32_t menu_run(uint32_t cause, uint32_t mi) {
    struct ov_screen s;
    char line[48], title[24];
    uint32_t n = card_count();
    menu_opens++;
    thumb_capture();                              /* 保存从此处开始的画面，供面板内存档使用 */
    ov_screen_read(&s);
    crumb(0x70u, (s.width << 16) | s.vis, (s.scale << 16) | s.height);   /* 面板读取到的屏幕参数 */
    if (!ov_screen_ok(&s)) return 0;              /* 即使 n 为 0、存档关闭，游戏设置页仍可使用 */
    frame_stash();                                /* 暂存干净画面，供每次存档前恢复 */
    uint32_t sc = s.scale;
    uint32_t x0 = 24u * sc, y0 = 20u * sc, w = s.vis - 48u * sc, h = s.height - 40u * sc;
    /* 计算标题和页脚之间可容纳的存档行数。若缓冲区延伸到 RAM 顶部并被 hook 区域截短
     *（如《Pokemon Stadium 2》的 640x480 缓冲区），只能显示五行，而非完整画面的八行；否则列表会溢出面板。 */
    uint32_t vrows = (h > 62u * sc) ? ((h - 48u * sc) / (14u * sc)) : 1u;
    if (vrows > MENU_MAX_ROWS) vrows = MENU_MAX_ROWS;
    uint32_t white = ov_rgb(&s, 240, 240, 240), grey = ov_rgb(&s, 150, 150, 160), hi = ov_rgb(&s, 255, 220, 60);
    uint32_t dark = ov_rgb(&s, 16, 24, 64), red = ov_rgb(&s, 240, 80, 60);
    uint32_t tx = x0 + w - (THUMB_W + 8u) * sc, ty = y0 + 30u * sc;

    /* 只有能够在之后恢复画面时才会调暗背景：高分辨率画面可能大于暂存区，游戏不会重绘最外侧的行和列
     *（如《恶魔城：暗影之王》），若将其调暗，屏幕边缘会一直闪烁，直到显示模式改变。 */
    if (stash_len) ov_dim(&s);
    menu_draw_frame(&s, x0, y0, w, h);
    menu_rom_title(title);
    ov_text(&s, x0 + 8u * sc, y0 + 8u * sc, "即时存档", white);
    ov_text(&s, x0 + 8u * sc, y0 + 8u * sc + 10u * sc, title, grey);

    /* 列表对应存储卡中的该游戏存档文件，每次显示 MENU_MAX_ROWS 行。日期和时间来自索引；
     * 缩略图从缓存该存档的卡带槽读取；若存档仅在存储卡上，则从文件头读入临时缓冲区。 */
    uint32_t cur = (n && (hook_cfg.cur_slot < n)) ? hook_cfg.cur_slot : 0, top = 0;
    uint32_t prev = 0xFFFFu, confirm = 0, result = 0, redraw = 1, page = 0, grow = 0, exit_after = 0;
    uint32_t pak_on = (hook_cfg.spare & 4u) ? 1u : 0u, rows = (pak_on ? 6u : 5u) + MENU_CAM_ROW;   /* 游戏页选项：速度、音效、返回菜单、存档并退出、[记忆卡、] 删除存档、[自由镜头] */
    uint32_t gcam = rows - 1u;                    /* 自由镜头选项（仅查看器构建启用） */
    uint32_t gdel = gcam - MENU_CAM_ROW;          /* 删除存档选项 */
    uint32_t thumb_n = SLX_NONE;                  /* 临时缓冲区中存放缩略图的存储卡槽位 */
    uint32_t cst = 0;                             /* 当前高亮行的状态字 */
    if (pak_on && !borrowed_mode()) pak_live_from_cfg();
    if (borrowed_mode()) grow = 2u;              /* 游戏页中的慢动作选项需要常驻 hook 支持 */
    uint32_t last_move = c0_count();
    const char *note = 0;
    crumb(0x71u, cur, n);                         /* 即将开始绘制 */
    for (;;) {
        if (sd_state == 1u) sd_service();        /* 存档镜像仍在传输时继续处理 */
        if (redraw) {
            ov_rect(&s, x0 + 2u * sc, y0 + 28u * sc, w - 4u * sc, h - 30u * sc, dark);
            {   /* 页签位于标题的第二行 */
                uint32_t tabx = x0 + w - 8u * sc - 7u * sc * 11u;
                ov_rect(&s, tabx, y0 + 18u * sc, 7u * sc * 11u, 8u * sc, dark);
                ov_text(&s, tabx, y0 + 18u * sc, "存档", page ? grey : hi);
                ov_text(&s, tabx + 7u * sc * 4u, y0 + 18u * sc, "游戏", page ? hi : grey);
            }
            card_info(cur, &cst, 0, 0);
            if (page == 0) {
                if (cur < top) top = cur;
                if (cur >= top + vrows) top = cur + 1u - vrows;
                uint32_t empties = card_empties(n, SLX_NONE);
                if (n == 0) ov_text(&s, x0 + 8u * sc, y0 + 30u * sc, "本游戏未启用存档", grey);
                for (uint32_t i = 0; i < vrows; i++) {
                    uint32_t idx = top + i, st = 0, d = 0, t = 0, y = y0 + 30u * sc + i * 14u * sc;
                    char *p = line;
                    if (idx >= n) {
                        if (n && (idx == n) && !empties) {   /* 列表末尾且没有剩余空位 */
                            ov_text(&s, x0 + 8u * sc, y, (hook_cfg.card_flags & 1u) ? "卡满：无空位" : "无空位，重启菜单", grey);
                        }
                        break;
                    }
                    card_info(idx, &st, &d, &t);
                    p = ov_cat(p, (idx == cur) ? "> " : "  ");
                    if (idx + 1u < 100u) *p++ = ' ';
                    if (idx + 1u < 10u) *p++ = ' ';
                    p = ov_dec(p, idx + 1u);
                    p = ov_cat(p, "  ");
                    if (st & 0xFFu) {
                        ov_stamp_text(p, d, t);
                        if (st & SLX_RESIDENT) ov_cat(p + 16u, " 慢动作");   /* 存档时启用了慢动作 */
                    } else {
                        ov_cat(p, "空位");
                    }
                    ov_text(&s, x0 + 8u * sc, y, line, (idx == cur) ? hi : ((st & 0xFFu) ? white : grey));
                }
                ov_rect(&s, tx - 2u * sc, ty - 2u * sc, (THUMB_W + 4u) * sc, (THUMB_H + 4u) * sc, grey);
                uint32_t tsrc = 0;
                if ((cst & 0xFFu) && (cst & 2u)) {
                    if (cst & 0xFF00u) {
                        uint32_t p = ((cst >> 8) & 0xFFu) - 1u;
                        if ((p < hook_cfg.slots_n) && hook_cfg.slots[p]) tsrc = hook_cfg.slots[p];
                    }
                    if (!tsrc) {                          /* 仅在存储卡上：将文件头读入临时缓冲区 */
                        if (thumb_n != cur) thumb_n = sd_read_head(cur) ? cur : SLX_NONE;
                        if (thumb_n == cur) tsrc = SLOT_SCRATCH_PI;
                    }
                }
                if (tsrc) {
                    thumb_draw(&s, tsrc, tx, ty);
                } else {
                    ov_rect(&s, tx, ty, THUMB_W * sc, THUMB_H * sc, dark);
                    ov_text(&s, tx + 12u * sc, ty + 26u * sc, (cst & 0xFFu) ? "无截图" : "空位", grey);
                }
                if ((30u + vrows * 14u + 30u + 8u) * sc <= h) {   /* 最后一行下方仍有空间 */
                    if (confirm == 4u) {
                        ov_text(&s, x0 + 8u * sc, y0 + h - 30u * sc, "重启解锁更多存档", grey);
                    } else if (confirm == 6u) {
                        ov_text(&s, x0 + 8u * sc, y0 + h - 30u * sc, "请启用本游戏存档", grey);
                    } else if (!confirm) {
                        char hk[80], kb[40];
                        ov_cat(ov_cat(ov_cat(ov_cat(hk, "存档 "), combo_text(hook_cfg.combo_save, kb)), "  读档 "), combo_text(hook_cfg.combo_load, kb));
                        ov_text(&s, x0 + 8u * sc, y0 + h - 30u * sc, hk, grey);   /* 避开页脚区域（h - 18） */
                    }
                }
                const char *foot = (confirm == 1u) ? "覆盖？A是 B否" :
                                   ((confirm == 4u) ? "最后空位？A是 B否" :
                                   ((confirm == 6u) ? "慢动作存档 B返回" : MENU_SLOTS_FOOT));
                menu_footer(&s, x0, y0, w, h, foot, confirm ? red : white);
            } else {
                char *p;
                if (borrowed_mode()) {
                    /* 没有 hook 代码常驻：不冻结 VI，也不调整 DAC。 */
                    ov_text(&s, x0 + 8u * sc, y0 + 30u * sc, "慢动作不可用", grey);
                    ov_text(&s, x0 + 8u * sc, y0 + 44u * sc, "慢动作不可用", grey);
                } else {
                    p = ov_cat(line, (grow == 0) ? "> 速度 < " : "  速度 < ");
                    p = ov_cat(p, speed_names[speed_sel]);
                    ov_cat(p, " >");
                    ov_text(&s, x0 + 8u * sc, y0 + 30u * sc, line, (grow == 0) ? hi : white);
                    p = ov_cat(line, (grow == 1u) ? "> 音效 < " : "  音效 < ");
                    p = ov_cat(p, sound_names[slow_sound & 1u]);
                    ov_cat(p, " >");
                    ov_text(&s, x0 + 8u * sc, y0 + 44u * sc, line, (grow == 1u) ? hi : white);
                }
                    ov_text(&s, x0 + 8u * sc, y0 + 58u * sc, (grow == 2u) ? "> 菜单" : "  菜单", (grow == 2u) ? hi : white);
                p = ov_cat(line, (grow == 3u) ? "> 存档退出 " : "  存档退出 ");
                ov_dec(p, cur + 1u);
                ov_text(&s, x0 + 8u * sc, y0 + 72u * sc, line, (grow == 3u) ? hi : white);
                if (pak_on) {
                    p = ov_cat(line, (grow == 4u) ? "> 记忆卡 < " : "  记忆卡 < ");
                    if (vpak_in) {
                        p = ov_cat(p, "插入 ");
                        p = ov_dec(p, vpak_ch + 1u);
                    } else {
                        p = ov_cat(p, "拔出");
                    }
                    ov_cat(p, " >");
                    ov_text(&s, x0 + 8u * sc, y0 + 86u * sc, line, (grow == 4u) ? hi : white);
                }
                p = ov_cat(line, (grow == gdel) ? "> 删除 " : "  删除 ");
                ov_dec(p, cur + 1u);
                ov_text(&s, x0 + 8u * sc, y0 + (pak_on ? 100u : 86u) * sc, line, (grow == gdel) ? hi : ((cst & 0xFFu) ? white : grey));
                ov_text(&s, x0 + 8u * sc, y0 + (pak_on ? 114u : 100u) * sc, (grow == gcam) ? "> 镜头" : "  镜头", (grow == gcam) ? hi : white);
                if (confirm == 2u) {
                    menu_footer(&s, x0, y0, w, h, "退出？A是 B否", red);
                } else if (confirm == 3u) {
                    menu_footer(&s, x0, y0, w, h, (cst & 0xFFu) ? "覆盖退出？A是 B否" : "存档退出？A是 B否", red);
                } else if (confirm == 5u) {
                    p = ov_cat(line, "删除 ");
                    p = ov_dec(p, cur + 1u);
                    ov_cat(p, "？A是 B否");
                    menu_footer(&s, x0, y0, w, h, line, red);
                } else {
                    uint32_t hy = (pak_on ? 120u : 106u) + 14u * MENU_CAM_ROW;   /* 提示位于最后一行下方（查看器构建中最后一行为自由镜头；
                                                                                   * 原提示只低 6 像素，与选项文字重叠了一半） */
                    if (speed_div == SPEED_STEP) {
                        char hk[80], kb[40];
                        ov_cat(ov_cat(ov_cat(hk, "按 "), combo_text(step_button(), kb)), " 前进一帧");
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, hk, grey);
                        ov_cat(ov_cat(hk, combo_text(hook_cfg.combo_menu, kb)), " 打开此面板");
                        ov_text(&s, x0 + 8u * sc, y0 + (hy + 10u) * sc, hk, grey);
                    } else if (speed_div > 1u) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, slow_sound ? "音频间断" : "音频减速", grey);
                    } else if (grow == 2u) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, "SC64 菜单", grey);
                    } else if (grow == 3u) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, "下次从此处继续", grey);
                    } else if (pak_on && (grow == 4u)) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, vpak_in ? "插入：用虚拟卡" : "拔出：用真实卡槽", grey);
                    } else if (grow == gdel) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, (cst & 0xFFu) ? "删除存档" : "槽为空", grey);
                    }
                    menu_footer(&s, x0, y0, w, h, ((grow == 2u) || (grow == 3u) || (grow >= gdel)) ? "A选 B关 <存档" : "左右改 B关 L存档", white);
                }
            }
            if (note) ov_text(&s, x0 + w - 8u * sc - 7u * sc * 12u, y0 + 8u * sc, note, hi);
            redraw = 0;
        }
        uint32_t b = 0;
        if (!pad_dma_poll(&b)) {
            uint32_t t1 = c0_count();
            while ((c0_count() - t1) < (46875u * 16u)) { vi_frz_service(); }
            continue;
        }
        uint32_t pressed = b & ~prev;
        if (prev == 0xFFFFu) pressed = 0;          /* 用于打开面板的按键不计为新按下 */
        prev = b;
        int32_t sy = (int32_t)(int8_t)(pif_stick_y), sx = (int32_t)(int8_t)(pif_stick_x);
        uint32_t up = (pressed & 0x0800u) != 0, down = (pressed & 0x0400u) != 0;
        uint32_t left = (pressed & 0x0200u) != 0, right = (pressed & 0x0100u) != 0;
        if ((c0_count() - last_move) > (46875u * 180u)) {
            if (sy > 40) up = 1;
            if (sy < -40) down = 1;
            if (sx < -40) left = 1;
            if (sx > 40) right = 1;
            if ((b & 0x0800u) && !up) up = 1;
            if ((b & 0x0400u) && !down) down = 1;
            if ((b & 0x0200u) && !left) left = 1;
            if ((b & 0x0100u) && !right) right = 1;
        }
        if (up || down || left || right) {
            last_move = c0_count();
        }
        if (!confirm && (pressed & 0x0030u)) {   /* L 或 R：切换到另一页 */
            page ^= 1u;
            redraw = 1;
        } else if ((confirm == 2u) || (confirm == 3u)) {   /* 退出确认：是或否 */
            if (pressed & 0x8000u) {
                if (confirm == 3u) {
                    confirm = 0;
                    exit_after = 1u;
                    st_suspend = 1u;
                    goto do_save;
                }
                confirm = 0;
                menu_footer(&s, x0, y0, w, h, "正在退出…", hi);
                if (!menu_exit()) note = "无法退出";   /* 卡带未切换 */
                redraw = 1;
            } else if (pressed & 0x4000u) {
                confirm = 0;
                redraw = 1;
            }
        } else if (confirm == 5u) {              /* 删除确认：是或否 */
            if (pressed & 0x8000u) {
                confirm = 0;
                menu_footer(&s, x0, y0, w, h, "正在删除…", hi);
                note = card_delete(cur) ? "已删除" : "删除失败";
                thumb_n = SLX_NONE;
                redraw = 1;
            } else if (pressed & 0x4000u) {
                confirm = 0;
                redraw = 1;
            }
        } else if (page == 1u) {
            if (up || down) {
                if (borrowed_mode()) {                /* 仅显示返回菜单、存档并退出、记忆卡和删除选项 */
                    uint32_t k = grow - 2u, m = rows - 2u;
                    grow = 2u + (up ? ((k + m - 1u) % m) : ((k + 1u) % m));
                } else {
                    grow = up ? ((grow + rows - 1u) % rows) : ((grow + 1u) % rows);
                }
                redraw = 1;
            }
            if (pak_on && (grow == 4u) && (left || right || (pressed & 0x8000u))) {   /* 记忆卡：拔出，或插入 1..4 号端口 */
                uint32_t st = vpak_in ? (vpak_ch + 1u) : 0u;
                st = left ? ((st + 4u) % 5u) : ((st + 1u) % 5u);
                pak_live_change(st);
                if (!pak_live_store()) note = "卡带忙碌";
                redraw = 1;
            }
            if (((grow == 2u) || (grow == 3u) || (grow >= gdel)) && (left || right)) {   /* 此选项没有可调整的数值：切换页面 */
                page = 0;
                redraw = 1;
                continue;
            }
            if ((grow < 2u) && (left || right || (pressed & 0x8000u))) {
                if (grow == 0) {
                    speed_sel = (right || (pressed & 0x8000u)) ? ((speed_sel + 1u) % 5u) : ((speed_sel + 4u) % 5u);
                    speed_div = speed_divs[speed_sel];
                    step_prev = 0xFFFFu;
                } else {
                    slow_sound ^= 1u;
                }
                redraw = 1;
            } else if (((grow == 2u) || (grow == 3u)) && (pressed & 0x8000u)) {   /* A: exit, or suspend */
                if ((grow == 3u) && !n) { note = "无存档槽"; redraw = 1; continue; }
                if ((grow == 3u) && (sd_state == 1u)) { note = "存储卡忙碌"; redraw = 1; continue; }
                confirm = (grow == 2u) ? 2u : 3u;
                redraw = 1;
            } else if ((grow == gcam) && (pressed & 0x8000u)) {   /* A：对当前游戏启动自由镜头（调用方先保存到临时槽，再进入查看） */
                result = 3u;
                break;
            } else if ((grow == gdel) && (pressed & 0x8000u)) {   /* A：删除高亮存档槽中的状态 */
                if (!(cst & 0xFFu)) { note = "存档槽为空"; redraw = 1; continue; }
                if (sd_state == 1u) { note = "存储卡忙碌"; redraw = 1; continue; }
                confirm = 5u;
                redraw = 1;
            }
            if (pressed & 0x5000u) {              /* B 或 Start：关闭 */
                result = 0;
                break;
            }
        } else if (confirm == 6u) {              /* 操作被拒绝：返回 */
            if (pressed & 0xC000u) {
                confirm = 0;
                redraw = 1;
            }
        } else if (confirm) {                    /* 1 表示覆盖，4 表示最后一个空位 */
            if (pressed & 0x8000u) {              /* A：继续 */
                confirm = 0;
                goto do_save;
            }
            if (pressed & 0x4000u) {              /* B */
                confirm = 0;
                redraw = 1;
            }
        } else {
            if (n && (up || down)) {
                cur = up ? ((cur + n - 1u) % n) : ((cur + 1u) % n);
                redraw = 1;
            }
            if (n && (pressed & 0x0008u)) {       /* C-up: a page up */
                cur = (cur >= vrows) ? (cur - vrows) : 0u;
                redraw = 1;
            }
            if (n && (pressed & 0x0004u)) {       /* C-down: a page down */
                cur = ((cur + vrows) < n) ? (cur + vrows) : (n - 1u);
                redraw = 1;
            }
            if (left || right) {                  /* L/R 切换到游戏页 */
                page = 1u;
                redraw = 1;
                continue;
            }
            if (pressed & 0x4000u || pressed & 0x1000u) {   /* B 或 Start：关闭 */
                result = 0;
                break;
            }
            if ((pressed & (0x8000u | MENU_VIEW_KEY)) && (cst & 0xFFu)) {   /* A：读档；C 右：读档并查看画面 */
                if (borrowed_mode() && (cst & SLX_RESIDENT)) { confirm = 6u; redraw = 1; continue; }   /* 存档时启用了慢动作，需要常驻模式才能加载 */
                if (sd_state == 1u) { note = "存储卡忙碌"; redraw = 1; continue; }
                menu_footer(&s, x0, y0, w, h, (cst & 0xFF00u) ? "正在读档…" : "读取存储卡…", hi);
                uint32_t base = card_bind(cur, 1u, 0xFFu);   /* 返回对应卡带槽；若未缓存，则从文件读取 */
                if (!base) { note = "存储卡错误"; redraw = 1; continue; }
                st_slot = base;
                st_card = cur;
                hook_cfg.cur_slot = cur;
                result = 1;
                menu_loads++;
                if (pressed & 0x0001u) st_view = 1u;   /* 先显示冻结画面，按 B 后再恢复游戏 */
                menu_footer(&s, x0, y0, w, h, "正在读档…", hi);
                /* 必须等按键松开后再开始加载：否则已加载游戏第一次读取手柄时仍会读到选择存档的 A 键并触发操作
                 *（《Episode I Racer》）；短于一次手柄轮询的轻触则可能完全检测不到。 */
                {
                    uint32_t t1 = c0_count();
                    while ((c0_count() - t1) < (46875u * 1000u)) {
                        if (!pad_dma_poll(&b) || !(b & (0x8000u | MENU_VIEW_KEY))) break;
                        vi_frz_service();
                    }
                }
                break;
            }
            if (n && (pressed & 0x2000u)) {       /* Z：存档 */
                if (sd_state == 1u) { note = "存储卡忙碌"; redraw = 1; continue; }
                if (cst & 0xFFu) { confirm = 1; redraw = 1; continue; }
                if (card_empties(n, cur) == 0) { confirm = 4u; redraw = 1; continue; }   /* 最后一个空位：先提示确认 */
                goto do_save;
            }
        }
        {
            uint32_t t1 = c0_count();
            while ((c0_count() - t1) < (46875u * 16u)) { vi_frz_service(); }
        }
        continue;
do_save:
        {
            menu_footer(&s, x0, y0, w, h, exit_after ? "正在存档并退出…" : "正在存档…", hi);
            uint32_t base = card_bind(cur, 0, 0xFFu);   /* 为其分配卡带槽（必要时替换最久未使用的槽） */
            if (!base) {
                note = "卡带无空槽";
                exit_after = 0;
                st_suspend = 0;
                redraw = 1;
                continue;
            }
            st_slot = base;
            st_card = cur;
            hook_cfg.cur_slot = cur;
            st_dma_ticks = 0;
            uint32_t r = state_do_save(cause, mi);
            st_suspend = 0;
            if (r == ST_OK) {
                slot_patch_clean_frame(st_slot);  /* 将面板下方的干净画面写入存档 */
                rom_write_set(0);                 /* 镜像前关闭 ROM 写入（参见组合键存档流程） */
                card_set(cur, st_hdr.flags, st_hdr.stamp, st_hdr.stamp_time, st_hdr.image_len);
                if (!sd_write_card2(cur, st_slot, 0) && (sd_state == 1u)) {
                    sd_pending_slot = st_slot;
                }
                menu_saves++;
                note = "已存档";
                if (exit_after) {
                    exit_after = 0;
                    menu_footer(&s, x0, y0, w, h, "正在退出…", hi);
                    if (!menu_exit()) note = "无法退出";
                }
            } else {
                note = "存档失败";
                exit_after = 0;
            }
            /* 面板仍显示在屏幕上，其下方的画面没有改变。 */
            redraw = 1;
        }
    }
    c0_set_compare(c0_count() + 46875u);          /* 长时间冻结后重设操作系统定时器 */
    return result;
}

/* ---- 按键组合提示：在画面切换后绘制 ----------------------------------------------
 * 带阴影的文字会在缓冲区切换为当前显示缓冲区时绘制一次（每次异常都会检查，因此通常在切换后数百微秒内
 * 完成）。旧版本在每个 VI tick 都向最近使用的三个缓冲区绘制背景框和文字；《Turok 2》高分辨率模式
 * 每次约需 17000 次非缓存写入（2.7 ms），导致游戏设置 VI 的时机错过场起始，提示显示期间画面持续抖动。 */
static uint32_t fb_drawn = 0;

/* 隔行模式会从相差一行的两个起始地址显示同一缓冲区；此处将它们视为同一缓冲区。 */
/* 当屏幕缓冲区延伸至 hook 区域时，为面板寻找游戏的另一个完整缓冲区，且该缓冲区必须避开 hook：
 * 候选项来自 VI 最近显示的缓冲区记录（借用模式下保存在卡带缓冲区中）、当前屏幕缓冲区及与其重叠的区域；
 * 隔行场的第二个起始地址（位于缓冲区内一行处）也不能作为基址。没有合适缓冲区时返回 0。 */
static uint32_t ov_other_buffer(const struct ov_screen *s) {
    uint32_t cand[3] = {0, 0, 0}, i, j, line = s->width * s->bpp, size = line * s->height_all;
    uint32_t shown = s->fb & 0x00FFFFFFu;
    uint32_t d = (vi_fld_lineoff > 0) ? (uint32_t)vi_fld_lineoff : (uint32_t)(-vi_fld_lineoff);
    if (!size) return 0;
    {   /* 读取监视器维护的历史记录（借用模式；常驻模式下游戏缓冲区不会位于 hook 下方） */
        uint32_t magic = 0;
        if (!borrowed_mode() || !pio_read(VIHIST_BRAM + 0xCu, &magic) || (magic != 0x56494831u)) return 0;
        for (i = 0; i < 3u; i++) {
            if (!pio_read(VIHIST_BRAM + 4u * i, &cand[i])) return 0;
        }
    }
    for (i = 0; i < 3u; i++) {
        uint32_t c = cand[i] & 0x00FFFFFFu;
        if ((c < 0x1000u) || (c + size > HOOK_HOME_OFF)) continue;      /* 必须是完整缓冲区，且避开 hook 所在区 */
        if ((c + size > shown) && (c < shown + size)) continue;         /* 排除当前显示缓冲区及与其重叠的区域 */
        if (d) {
            for (j = 0; j < 3u; j++) {
                if (((cand[j] & 0x00FFFFFFu) + d) == c) break;             /* 场的第二个起始地址：其缓冲区基址也在列表中 */
            }
            if (j < 3u) continue;
        }
        return c;
    }
    return 0;
}

static uint32_t fb_same_buffer(uint32_t origin) {
    if (vi_fld_lineoff && (vi_fld_seen == 3u)) {
        uint32_t d = (uint32_t)vi_fld_lineoff;
        for (uint32_t k = 0; k < 3u; k++) {
            if (fb_origins[k] && ((origin == fb_origins[k] + d) || (origin == fb_origins[k] - d))) {
                return (fb_origins[k] < origin) ? fb_origins[k] : origin;   /* 返回缓冲区基址 */
            }
        }
    }
    return ov_field_base(origin);
}

static void feedback_service(void) {
    if (!msg_ticks || !msg_text) return;
    uint32_t origin = fb_same_buffer(VI_ORIGIN_REG & 0x00FFFFFFu);
    if (!origin || (origin == fb_drawn)) return;
    if (fb_expect_width && (VI_WIDTH_REG != fb_expect_width)) return;   /* 游戏尚未设置好显示模式 */
    if ((VI_STATUS_REG & 3u) == 0) return;                               /* VI 已关闭：起始地址可能已过期 */
    struct ov_screen s;
    ov_screen_read(&s);
    if (!ov_screen_ok(&s)) return;
    s.fb = 0xA0000000u | origin;
    if ((origin + s.width * s.height * s.bpp) > 0x007C0000u) return;   /* 不得越过游戏镜像末尾（hook 位于其上方） */
    uint32_t sc = s.scale, x = 22u * sc, y = s.height - 36u * sc;
    ov_text(&s, x + sc, y + sc, msg_text, ov_rgb(&s, 8, 8, 24));
    ov_text(&s, x, y, msg_text, ov_rgb(&s, 255, 220, 60));
    fb_drawn = origin;
}

static uint32_t ready_shown = 0, ready_origin0 = 0, ready_ticks = 0;

static void feedback_tick(void) {
    uint32_t origin = fb_same_buffer(VI_ORIGIN_REG & 0x00FFFFFFu);
    if (!ready_shown && hook_cfg.feedback) {
        /* 只在游戏已启动并显示自己的画面后显示，不能更早：刚交接控制权时，VI 仍指向菜单留下的缓冲区，
         * 游戏正将代码加载到该区域（曾因将提示绘制在那里导致《Mario 64》启动后黑屏）。因此需等待：
         * 显示起始地址已改变、VI 正在显示画面、游戏已读取手柄，并且至少经过两秒。 */
        uint32_t o = VI_ORIGIN_REG & 0x00FFFFFFu;
        if (ready_origin0 == 0) ready_origin0 = o ? o : 1u;
        if ((++ready_ticks > 120u) && pad_valid && o && (o != ready_origin0) && ((VI_STATUS_REG & 3u) != 0)) {
            struct ov_screen s;
            ov_screen_read(&s);
            if (ov_screen_ok(&s)) {
                ready_shown = 1;
                feedback_show("存档已就绪");
            }
        }
    }
    if (origin && (origin != fb_origins[0])) {
        fb_origins[2] = fb_origins[1];
        fb_origins[1] = fb_origins[0];
        fb_origins[0] = origin;
    }
    if (msg_ticks) msg_ticks--;
    feedback_service();
}

/* 读档替换了游戏世界；此前记录的缓冲区地址可能已失效。 */
static void feedback_reset(uint32_t origin, uint32_t width) {
    fb_origins[0] = origin;
    fb_origins[1] = 0;
    fb_origins[2] = 0;
    fb_drawn = 0;
    fb_expect_width = width;
}

static void feedback_show(const char *text) {
    if (!hook_cfg.feedback) return;
    msg_text = text;
    msg_ticks = MSG_TICKS;
}

/* 借用模式下，若自由镜头拒绝运行，访问流程结束后不会再触发 hook tick 来显示提示（《Resident Evil 2》的
 * 2D 房间场景会直接恢复，玩家看不到原因）；因此将提示绘制到已加载画面上，并暂停游戏一秒供玩家查看。 */
static void view_decline_notice(void) {
    struct ov_screen s;
    if (!hook_cfg.feedback) return;
    ov_screen_read(&s);
    if (!ov_screen_ok(&s)) return;
    {
        /* 显示在画面顶部：所有模式都会显示顶部区域；ov_screen_read 推算出的底部可能超出较短的缓冲区
         *（《Resident Evil 2》标题画面宽 264 像素、32 位色，VI 缩放为 0.75，原提示因此不可见）。 */
        uint32_t sc = s.scale, x = 22u * sc, y = 16u * sc, t0 = c0_count();
        ov_text(&s, x, y, "没有可用画面", ov_rgb(&s, 255, 220, 60));   /* 不绘制阴影：hook 二进制已占满 128 KiB */
        while ((c0_count() - t0) < (46875u * 1000u)) vi_frz_service();
    }
}
