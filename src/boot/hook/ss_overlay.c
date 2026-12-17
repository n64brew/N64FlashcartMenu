/* SC64SS 存档状态：游戏内叠加层以及屏幕上绘制的所有内容。
 * 由 hook.c 在状态引擎和 SD 镜像之后包含（需要 pio_*、
 * pi_dma、sd_*、st_hdr、state_do_save、hook_cfg、pad_dma_poll、si_wait）。
 *
 * 所有这一切都在游戏冻结时的异常处理中运行：VI 继续
 * 显示它正在显示的那一帧，我们通过非缓存段直接绘制到
 * 该缓冲区中，用自己的 SI 传输轮询控制器，当
 * 玩家离开时，游戏继续运行，其下一帧会直接覆盖
 * 我们绘制的内容。 */

#include "ss_font.h"

#define STATE_OP_MENU   9u
#define VI_Y_SCALE_REG  (*(vu32 *)0xA4400034u)
#define SC64_CMD_TIME_GET 0x74u                /* 't' */
#define MENU_MAX_ROWS   8u
#define MSG_TICKS       75u                    /* 组合键反馈保持约 1.25 秒 */

/* 冻结的一帧 */
struct ov_screen {
    uint32_t fb;        /* 正在显示的缓冲区的 KSEG1 地址 */
    uint32_t width;     /* 步幅（VI_WIDTH） */
    uint32_t vis;       /* 屏幕上的列数：面板据此进行布局 */
    uint32_t height;
    uint32_t bpp;       /* 2 或 4 */
    uint32_t scale;     /* 可见列数为 1 到 511 时取 1，512 及以上取 2 */
    uint32_t height_all;   /* VI 显示的行数，包括 hook 的驻地（借用模式下截图
                            * 从暂存区读取这些行；面板永远不会绘制到那里） */
};

static uint32_t thumb_buf[THUMB_BYTES / 4u] __attribute__((aligned(16))) = {0};
static uint32_t thumb_ready = 0;               /* thumb_buf 保存下一次存档所属的帧 */
/* （fb_origins，即最近几个显示过的缓冲区，定义在下面的 ov_field_base 之前） */
static uint32_t fb_expect_width = 0;             /* 已加载世界的 VI_WIDTH：仅在活动 VI 一致时才绘制 */
static const char *msg_text = 0;
static uint32_t msg_ticks = 0;
static uint32_t menu_saves = 0, menu_loads = 0, menu_opens = 0;
#define MENU_VIEW_KEY   0x0001u                     /* 在状态行上按 C-right：冻结帧 */
#define MENU_CAM_ROW    1u                          /* Game 页面的 FREECAM HERE 行 */
#define MENU_SLOTS_FOOT "A LOAD  Z SAVE  C> CAM  B CLOSE  > GAME"

/* ---- 颜色 --------------------------------------------------------------- */
static uint32_t ov_rgb(const struct ov_screen *s, uint32_t r, uint32_t g, uint32_t b) {   /* 各通道 0..255 */
    if (s->bpp == 2u) {
        return ((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | 1u;
    }
    return (r << 24) | (g << 16) | (b << 8) | 0xFFu;
}

static uint32_t fb_origins[3] = {0};           /* 最近几个显示过的缓冲区：反馈会绘制到所有缓冲区上 */

/* 隔行模式会从相距一行的两个原点显示同一个缓冲区（奇数场
 * 多出一行）。缓冲区从较低的那个原点开始：从另一个原点按其完整高度绘制
 * 任何内容都会超出其末尾一行，进入游戏保存在那里的任何数据（一个 640x480
 * 游戏的堆：面板的变暗操作破坏了块头，其下一次 free 就崩溃了）。 */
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
    if (vi_frz_active && vi_frz_base0) origin = vi_frz_base0;   /* 冻结期间 ORIGIN 每场交替 */
    origin = ov_field_base(origin);
    s->fb = 0xA0000000u | origin;
    s->width = width;
    s->bpp = ((status & 3u) == 3u) ? 4u : 2u;
    uint32_t lines = (((vv & 0x3FFu) - (vv >> 16)) / 2u);
    uint32_t h = (ys ? (lines * ys) / 1024u : lines);
    if (h < 200u) h = 240u;
    if (h > 480u) h = 480u;
    /* 永远不超过 RDRAM 的边界一行 */
    if (width && (origin < 0x00800000u)) {
        uint32_t max_all = (0x00800000u - origin) / (width * s->bpp);
        if (h > max_all) h = max_all;
    } else {
        h = 0;
    }
    s->height_all = h;
    /* 永远不超过 hook 的驻地（0x807D0000，常驻和借用模式皆然）：一个
     * 到达 RAM 顶部的缓冲区（Castlevania LoD 的隔行高分辨率模式会把它放在
     * 那里；Rush 2049 和 Indiana Jones 的高分辨率菜单也是如此）不得让
     * 面板变暗或绘制到 hook 之上。借用模式下的截图仍可从暂存区获取
     * 那些行（hook.c 中的 shot_take）。 */
    if (width && (origin < HOOK_HOME_OFF)) {
        uint32_t max_h = (HOOK_HOME_OFF - origin) / (width * s->bpp);
        if (h > max_h) h = max_h;
    } else {
        h = 0;
    }
    s->height = h;
    /* VI 显示的列数，由其窗口和水平缩放计算：步幅中有多少
     * 显示在屏幕上。Castlevania LoD 的高分辨率在 640 步幅中绘制 490 列，
     * 并且只显示这些列（在整个窗口上 X_SCALE 为 0.77）；其余部分永远不在
     * 屏幕上，也不会被游戏重绘，因此按整个步幅布局的面板会大出
     * 三分之一，右侧被截断，并在那里留下闪烁的残留 */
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
/* 该模式的检查，即缓冲区的完整高度：用于访问期间的显示切换，其处理目标是
 * 一个显示中的缓冲区，且其自身没有任何一行避开我们的驻地（hook.c 中的 bufsw_begin） */
static uint32_t ov_mode_ok(const struct ov_screen *s) {
    return ((s->fb & 0x00FFFFFFu) != 0) && (s->width >= 256u) && (s->width <= 640u) && (s->vis >= 256u) &&
           (s->height_all >= 160u);
}
#endif

#define OV_STASH_CART   FRAME_STASH_PI         /* 面板下方的画面：位于槽位上方的卡带 SDRAM（hook.c） */
static uint32_t stash_origin = 0, stash_len = 0;

/* 显示中的帧 -> 卡带，以便之后可以放回（在从面板存档之前：
 * 这样状态永远不会包含面板；在加载前后：画面保持到
 * 恢复后的游戏绘制其第一帧为止） */
#if SC64SS_CARD_DIRECT
static uint32_t frame_stash(void) {           /* 卡带直连：没有地方暂存帧（从面板存档会保留它） */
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
    if (len > FRAME_STASH_LEN) return 0;    /* （1.25 MiB：所有模式都能容纳；否则从面板存档会保留面板） */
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

/* 正在显示的缓冲区的 RDRAM 范围（从 0x80000000 开始的偏移量，字节长度） */
static void ov_disp_range(uint32_t *start, uint32_t *len) {
    struct ov_screen s;
    ov_screen_read(&s);
    *start = 0; *len = 0;
    if (!ov_screen_ok(&s)) return;
    *start = s.fb & 0x00FFFFFFu;
    *len = (s.width * s.height * s.bpp + 15u) & ~15u;
}

/* 在面板显示于屏幕上时存档之后：槽位中正在显示的缓冲区副本
 * 会获得面板打开时暂存的干净帧（卡带 -> bounce -> 槽位），
 * 因此状态永远不会带有面板，同时屏幕也从不改变。 */
#define bounce_buf bounce                 /* hook.c 的 8 KiB bounce：不会同时使用（存档的借用
                                           * 副本在此运行之前结束，PNG 写入器有自己的操作） */
static void slot_patch_clean_frame(uint32_t slot_base) {
    if (!stash_len) return;
    uint32_t image = st_hdr.image_len;
    for (uint32_t off = 0; off < stash_len; off += sizeof(bounce_buf)) {
        uint32_t n = ((stash_len - off) < sizeof(bounce_buf)) ? (stash_len - off) : sizeof(bounce_buf);
        uint32_t dst = stash_origin + off;
        if (dst + n > image) break;              /* 缓冲区位于已保存映像之外 */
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

/* 调暗可见帧以突出面板（超过可见部分的列
 * 从不在屏幕上；保持原样，游戏无需重绘它们） */
static void ov_dim(const struct ov_screen *s) {
    for (uint32_t y = 0; y < s->height; y++) {
        if (s->bpp == 2u) {
            vu16 *p = (vu16 *)(s->fb + y * s->width * 2u);
            for (uint32_t x = 0; x < s->vis; x++) {
                uint32_t v = p[x];
                p[x] = (uint16_t)(((v >> 2) & 0x39CEu) | 1u);      /* 每个通道 / 4 */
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

static void ov_text(const struct ov_screen *s, uint32_t x, uint32_t y, const char *str, uint32_t color) {
    uint32_t sc = s->scale;
    for (; *str; str++, x += 7u * sc) {          /* 字形宽 6 像素 */
        uint32_t c = (uint32_t)(uint8_t)*str;
        if ((c >= 97u) && (c <= 122u)) c -= 32u;    /* a..z 显示为 A..Z：字体到 '_' 为止（ROM 标题可能包含这些字母） */
        if ((c < 32u) || (c > 95u)) c = 63u;
        const uint8_t *g = font8x8[c - 32u];
        for (uint32_t gy = 0; gy < 8u; gy++) {
            uint32_t bits = g[gy];
            if (!bits) continue;
            for (uint32_t gx = 0; gx < 8u; gx++) {
                if (!(bits & (0x80u >> gx))) continue;
                for (uint32_t dy = 0; dy < sc; dy++) {
                    for (uint32_t dx = 0; dx < sc; dx++) {
                        ov_px(s, x + gx * sc + dx, y + gy * sc + dy, color);
                    }
                }
            }
        }
    }
}

/* ---- 文本辅助函数（不使用 libc） -------------------------------------------------- */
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

/* 根据两个 SC64 RTC 字生成 "20YY-MM-DD HH:MM"，或 "NO CLOCK" */
static void ov_stamp_text(char *d, uint32_t date, uint32_t time) {
    uint32_t year = (date >> 16) & 0xFFu, month = (date >> 8) & 0xFFu, day = date & 0xFFu;
    uint32_t hour = (time >> 16) & 0xFFu, minute = (time >> 8) & 0xFFu;
    if ((date == 0) || (month == 0) || (month > 0x12u) || (day == 0) || (day > 0x31u)) {
        ov_cat(d, "NO CLOCK");
        return;
    }
    d = ov_cat(d, "20"); d = ov_num2(d, year); *d++ = '-'; d = ov_num2(d, month); *d++ = '-'; d = ov_num2(d, day);
    *d++ = ' '; d = ov_num2(d, hour); *d++ = ':'; d = ov_num2(d, minute); *d = 0;
}

/* 将卡带时钟写入头部（不可用时为 0） */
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

/* ---- 缩略图 --------------------------------------------------------------- */
/* 将显示中的帧降采样为 80x60 RGBA5551 存入 thumb_buf */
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

/* 将捕获的缩略图写入槽位（成功存档之后） */
static void thumb_store(uint32_t slot_base) {
    if (!thumb_ready) return;
    dcache_writeback_all();
    pi_dma((uint32_t)(uintptr_t)thumb_buf, slot_base + STATE_THUMB_OFF, THUMB_BYTES, 1u);
}

#if SC64SS_CARD_DIRECT
/* 卡带直连：从文件读取高亮卡槽的缩略图（sd_read_head 已命名该文件）：
 * 通过 bounce 读取文件的缩略图扇区，先 8 KiB，然后读取其余部分 */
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
/* 将槽位的缩略图从卡带 SDRAM 直接绘制到屏幕 */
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

/* ---- 菜单 ---------------------------------------------------------------------- */
static void menu_draw_frame(const struct ov_screen *s, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h) {
    uint32_t sc = s->scale;
    ov_rect(s, x0, y0, w, h, ov_rgb(s, 235, 235, 235));
    ov_rect(s, x0 + 2u * sc, y0 + 2u * sc, w - 4u * sc, h - 4u * sc, ov_rgb(s, 16, 24, 64));
}

/* 页脚行：先清除，再写入（文本只绘制点亮的像素） */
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
    while ((p > d) && (p[-1] == ' ')) *--p = 0;   /* 尾部空格 */
}

/* 按菜单顺序将按钮掩码显示为文本："L+R+START" */
static const char *const btn_names[14] = {"L", "R", "Z", "A", "B", "START", "UP", "DOWN", "LEFT", "RIGHT",
                                          "C-UP", "C-DOWN", "C-LEFT", "C-RIGHT"};
static const uint8_t btn_bits[14] = {5, 4, 13, 15, 14, 12, 11, 10, 9, 8, 3, 2, 1, 0};
static char *combo_text(uint32_t mask, char *d) {
    char *p = d;
    *p = 0;
    for (uint32_t i = 0; i < 14u; i++) {
        if (!(mask & (1u << btn_bits[i]))) continue;
        if (p != d) *p++ = '+';
        p = ov_cat(p, btn_names[i]);
    }
    if (p == d) ov_cat(d, "NONE");
    return d;
}

static const char *const speed_names[5] = {"NORMAL", "1/2", "1/4", "1/8", "STEP"};
static const uint32_t speed_divs[5] = {1u, 2u, 4u, 8u, SPEED_STEP};
static const char *const sound_names[2] = {"PITCH DOWN", "STUTTER"};

/* 空的卡槽，其中一个（`except`）不计入数量（SLX_NONE：无） */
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

/* 返回 0 = 恢复游戏，1 = 加载 st_slot。存档在内部进行。
 * 两个页面，按 L 或 R 切换：Slots（状态）和 Game（速度）。 */
static uint32_t menu_run(uint32_t cause, uint32_t mi) {
    struct ov_screen s;
    char line[48], title[24];
    uint32_t n = card_count();
    menu_opens++;
    thumb_capture();                              /* 从此处存档所属的帧 */
    ov_screen_read(&s);
    crumb(0x70u, (s.width << 16) | s.vis, (s.scale << 16) | s.height);   /* 面板对屏幕的视图 */
    if (!ov_screen_ok(&s)) return 0;              /* （n == 0，状态功能关闭：Game 页面仍然可用） */
    frame_stash();                                /* 干净帧，在每次存档时放回 */
    uint32_t sc = s.scale;
    uint32_t x0 = 24u * sc, y0 = 20u * sc, w = s.vis - 48u * sc, h = s.height - 40u * sc;
    /* 标题和页脚之间可容纳的槽位行数：被 hook 驻地截断的屏幕
     * （一个到达 RAM 顶部的缓冲区，Pokemon Stadium 2 的 640x480 那个）只能容纳
     * 五行，而不是完整屏幕的八行；否则这些行会溢出框外 */
    uint32_t vrows = (h > 62u * sc) ? ((h - 48u * sc) / (14u * sc)) : 1u;
    if (vrows > MENU_MAX_ROWS) vrows = MENU_MAX_ROWS;
    uint32_t white = ov_rgb(&s, 240, 240, 240), grey = ov_rgb(&s, 150, 150, 160), hi = ov_rgb(&s, 255, 220, 60);
    uint32_t dark = ov_rgb(&s, 16, 24, 64), red = ov_rgb(&s, 240, 80, 60);
    uint32_t tx = x0 + w - (THUMB_W + 8u) * sc, ty = y0 + 30u * sc;

    /* 只有当帧之后能够放回时才会将其调暗：对于暂存区来说过大的
     * 高分辨率帧会保留游戏从不重绘的部分（Castlevania LoD 中其最外侧的
     * 行和列），那里的暗色细条会在画面边缘闪烁，直到
     * 模式改变 */
    if (stash_len) ov_dim(&s);
    menu_draw_frame(&s, x0, y0, w, h);
    menu_rom_title(title);
    ov_text(&s, x0 + 8u * sc, y0 + 8u * sc, "SAVE STATES", white);
    ov_text(&s, x0 + 8u * sc, y0 + 8u * sc + 10u * sc, title, grey);

    /* 列表属于卡带：该游戏的每个文件，显示在 MENU_MAX_ROWS 行的窗口中。
     * 行的日期和时间来自索引；缩略图来自保存该状态的卡槽，
     * 对于仅存在于卡带上的状态，则来自读入暂存区的文件头部 */
    uint32_t cur = (n && (hook_cfg.cur_slot < n)) ? hook_cfg.cur_slot : 0, top = 0;
    uint32_t prev = 0xFFFFu, confirm = 0, result = 0, redraw = 1, page = 0, grow = 0, exit_after = 0;
    uint32_t pak_on = (hook_cfg.spare & 4u) ? 1u : 0u, rows = (pak_on ? 6u : 5u) + MENU_CAM_ROW;   /* Game 页面的行：SPEED、SOUND、EXIT、SUSPEND、[PAK]、DELETE[、FREECAM] */
    uint32_t gcam = rows - 1u;                    /* FREECAM HERE 行（查看器构建版本） */
    uint32_t gdel = gcam - MENU_CAM_ROW;          /* DELETE 行 */
    uint32_t thumb_n = SLX_NONE;                  /* 其头部位于暂存区中的卡槽 */
    uint32_t cst = 0;                             /* 高亮行的状态字 */
    if (pak_on && !borrowed_mode()) pak_live_from_cfg();
    if (borrowed_mode()) grow = 2u;              /* Game 页面的速度行需要 Slow motion 选项（常驻 hook） */
    uint32_t last_move = c0_count();
    const char *note = 0;
    crumb(0x71u, cur, n);                         /* 即将绘制 */
    for (;;) {
        if (sd_state == 1u) sd_service();        /* 镜像写入可能仍在进行 */
        if (redraw) {
            ov_rect(&s, x0 + 2u * sc, y0 + 28u * sc, w - 4u * sc, h - 30u * sc, dark);
            {   /* 页面标签，位于标题第二行 */
                uint32_t tabx = x0 + w - 8u * sc - 7u * sc * 11u;
                ov_rect(&s, tabx, y0 + 18u * sc, 7u * sc * 11u, 8u * sc, dark);
                ov_text(&s, tabx, y0 + 18u * sc, "SLOTS", page ? grey : hi);
                ov_text(&s, tabx + 7u * sc * 7u, y0 + 18u * sc, "GAME", page ? hi : grey);
            }
            card_info(cur, &cst, 0, 0);
            if (page == 0) {
                if (cur < top) top = cur;
                if (cur >= top + vrows) top = cur + 1u - vrows;
                uint32_t empties = card_empties(n, SLX_NONE);
                if (n == 0) ov_text(&s, x0 + 8u * sc, y0 + 30u * sc, "  SAVE STATES ARE OFF FOR THIS GAME", grey);
                for (uint32_t i = 0; i < vrows; i++) {
                    uint32_t idx = top + i, st = 0, d = 0, t = 0, y = y0 + 30u * sc + i * 14u * sc;
                    char *p = line;
                    if (idx >= n) {
                        if (n && (idx == n) && !empties) {   /* 列表末尾，没有剩余空行 */
                            ov_text(&s, x0 + 8u * sc, y, (hook_cfg.card_flags & 1u) ? "  CARD FULL: NO EMPTY SLOTS" : "  NO EMPTY SLOTS: RELAUNCH FOR MORE", grey);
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
                        if (st & SLX_RESIDENT) ov_cat(p + 16u, " SLOW");   /* 在 Slow motion 开启时保存 */
                    } else {
                        ov_cat(p, "EMPTY");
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
                    if (!tsrc) {                          /* 仅存在于卡带上：将其头部读入暂存区 */
                        if (thumb_n != cur) thumb_n = sd_read_head(cur) ? cur : SLX_NONE;
                        if (thumb_n == cur) tsrc = SLOT_SCRATCH_PI;
                    }
                }
                if (tsrc) {
                    thumb_draw(&s, tsrc, tx, ty);
                } else {
                    ov_rect(&s, tx, ty, THUMB_W * sc, THUMB_H * sc, dark);
                    ov_text(&s, tx + 12u * sc, ty + 26u * sc, (cst & 0xFFu) ? "NO IMAGE" : "EMPTY", grey);
                }
                if ((30u + vrows * 14u + 30u + 8u) * sc <= h) {   /* 最后一行下方的空间 */
                    if (confirm == 4u) {
                        ov_text(&s, x0 + 8u * sc, y0 + h - 30u * sc, "MORE AFTER A RELAUNCH FROM THE MENU", grey);
                    } else if (confirm == 6u) {
                        ov_text(&s, x0 + 8u * sc, y0 + h - 30u * sc, "SWITCH IT ON FOR THIS GAME TO LOAD IT", grey);
                    } else if (!confirm) {
                        char hk[80], kb[40];
                        ov_cat(ov_cat(ov_cat(ov_cat(hk, "SAVE "), combo_text(hook_cfg.combo_save, kb)), "  LOAD "), combo_text(hook_cfg.combo_load, kb));
                        ov_text(&s, x0 + 8u * sc, y0 + h - 30u * sc, hk, grey);   /* 避开页脚框（h - 18） */
                    }
                }
                const char *foot = (confirm == 1u) ? "OVERWRITE?  A YES   B NO" :
                                   ((confirm == 4u) ? "LAST EMPTY SLOT: SAVE?  A YES  B NO" :
                                   ((confirm == 6u) ? "SAVED WITH SLOW MOTION ON   B BACK" : MENU_SLOTS_FOOT));
                menu_footer(&s, x0, y0, w, h, foot, confirm ? red : white);
            } else {
                char *p;
                if (borrowed_mode()) {
                    /* 我们的任何内容都不驻留：不占用 VI，也不重新调谐 DAC */
                    ov_text(&s, x0 + 8u * sc, y0 + 30u * sc, "  SPEED     SLOW MOTION IS OFF", grey);
                    ov_text(&s, x0 + 8u * sc, y0 + 44u * sc, "  SOUND     SLOW MOTION IS OFF", grey);
                } else {
                    p = ov_cat(line, (grow == 0) ? "> SPEED     < " : "  SPEED     < ");
                    p = ov_cat(p, speed_names[speed_sel]);
                    ov_cat(p, " >");
                    ov_text(&s, x0 + 8u * sc, y0 + 30u * sc, line, (grow == 0) ? hi : white);
                    p = ov_cat(line, (grow == 1u) ? "> SOUND     < " : "  SOUND     < ");
                    p = ov_cat(p, sound_names[slow_sound & 1u]);
                    ov_cat(p, " >");
                    ov_text(&s, x0 + 8u * sc, y0 + 44u * sc, line, (grow == 1u) ? hi : white);
                }
                ov_text(&s, x0 + 8u * sc, y0 + 58u * sc, (grow == 2u) ? "> EXIT TO MENU" : "  EXIT TO MENU", (grow == 2u) ? hi : white);
                p = ov_cat(line, (grow == 3u) ? "> SUSPEND TO SLOT " : "  SUSPEND TO SLOT ");
                ov_dec(p, cur + 1u);
                ov_text(&s, x0 + 8u * sc, y0 + 72u * sc, line, (grow == 3u) ? hi : white);
                if (pak_on) {
                    p = ov_cat(line, (grow == 4u) ? "> PAK       < " : "  PAK       < ");
                    if (vpak_in) {
                        p = ov_cat(p, "IN PORT ");
                        p = ov_dec(p, vpak_ch + 1u);
                    } else {
                        p = ov_cat(p, "OUT");
                    }
                    ov_cat(p, " >");
                    ov_text(&s, x0 + 8u * sc, y0 + 86u * sc, line, (grow == 4u) ? hi : white);
                }
                p = ov_cat(line, (grow == gdel) ? "> DELETE SLOT " : "  DELETE SLOT ");
                ov_dec(p, cur + 1u);
                ov_text(&s, x0 + 8u * sc, y0 + (pak_on ? 100u : 86u) * sc, line, (grow == gdel) ? hi : ((cst & 0xFFu) ? white : grey));
                ov_text(&s, x0 + 8u * sc, y0 + (pak_on ? 114u : 100u) * sc, (grow == gcam) ? "> FREECAM HERE" : "  FREECAM HERE", (grow == gcam) ? hi : white);
                if (confirm == 2u) {
                    menu_footer(&s, x0, y0, w, h, "LEAVE THE GAME?  A YES   B NO", red);
                } else if (confirm == 3u) {
                    menu_footer(&s, x0, y0, w, h, (cst & 0xFFu) ? "OVERWRITE AND LEAVE?  A YES  B NO" : "SAVE AND LEAVE?  A YES   B NO", red);
                } else if (confirm == 5u) {
                    p = ov_cat(line, "DELETE SLOT ");
                    p = ov_dec(p, cur + 1u);
                    ov_cat(p, "?  A YES   B NO");
                    menu_footer(&s, x0, y0, w, h, line, red);
                } else {
                    uint32_t hy = (pak_on ? 120u : 106u) + 14u * MENU_CAM_ROW;   /* 提示行，位于最后一行之下（在查看器构建版本中 FREECAM HERE：
                                                                                   * 提示位于其下方 6 个单位处，一半覆盖在其文本上） */
                    if (speed_div == SPEED_STEP) {
                        char hk[80], kb[40];
                        ov_cat(ov_cat(ov_cat(hk, "TAP "), combo_text(step_button(), kb)), " FOR ONE FRAME");
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, hk, grey);
                        ov_cat(ov_cat(hk, combo_text(hook_cfg.combo_menu, kb)), " FOR THIS PANEL");
                        ov_text(&s, x0 + 8u * sc, y0 + (hy + 10u) * sc, hk, grey);
                    } else if (speed_div > 1u) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, slow_sound ? "SOUND PLAYS WITH GAPS" : "SOUND SLOWED WITH THE GAME", grey);
                    } else if (grow == 2u) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, "BACK TO THE SC64 MENU", grey);
                    } else if (grow == 3u) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, "THE NEXT LAUNCH RESUMES HERE", grey);
                    } else if (pak_on && (grow == 4u)) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, vpak_in ? "IN: THE GAME SEES THIS PAK IN THE PORT" : "OUT: THE GAME SEES THE REAL SLOT", grey);
                    } else if (grow == gdel) {
                        ov_text(&s, x0 + 8u * sc, y0 + hy * sc, (cst & 0xFFu) ? "DELETES THIS SAVE STATE" : "THE SLOT IS EMPTY ALREADY", grey);
                    }
                    menu_footer(&s, x0, y0, w, h, ((grow == 2u) || (grow == 3u) || (grow >= gdel)) ? "A SELECT   B CLOSE   < SLOTS" : "< > CHANGE   B CLOSE   L:SLOTS", white);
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
        if (prev == 0xFFFFu) pressed = 0;          /* 打开菜单的按钮不计入 */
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
        if (!confirm && (pressed & 0x0030u)) {   /* L 或 R：另一页 */
            page ^= 1u;
            redraw = 1;
        } else if ((confirm == 2u) || (confirm == 3u)) {   /* 离开：是或否 */
            if (pressed & 0x8000u) {
                if (confirm == 3u) {
                    confirm = 0;
                    exit_after = 1u;
                    st_suspend = 1u;
                    goto do_save;
                }
                confirm = 0;
                menu_footer(&s, x0, y0, w, h, "LEAVING...", hi);
                if (!menu_exit()) note = "NO EXIT HERE";   /* 卡带未切换 */
                redraw = 1;
            } else if (pressed & 0x4000u) {
                confirm = 0;
                redraw = 1;
            }
        } else if (confirm == 5u) {              /* 删除：是或否 */
            if (pressed & 0x8000u) {
                confirm = 0;
                menu_footer(&s, x0, y0, w, h, "DELETING...", hi);
                note = card_delete(cur) ? "DELETED     " : "NOT DELETED ";
                thumb_n = SLX_NONE;
                redraw = 1;
            } else if (pressed & 0x4000u) {
                confirm = 0;
                redraw = 1;
            }
        } else if (page == 1u) {
            if (up || down) {
                if (borrowed_mode()) {                /* 仅 EXIT、SUSPEND、PAK 和 DELETE */
                    uint32_t k = grow - 2u, m = rows - 2u;
                    grow = 2u + (up ? ((k + m - 1u) % m) : ((k + 1u) % m));
                } else {
                    grow = up ? ((grow + rows - 1u) % rows) : ((grow + 1u) % rows);
                }
                redraw = 1;
            }
            if (pak_on && (grow == 4u) && (left || right || (pressed & 0x8000u))) {   /* 手柄记忆卡：拔出，或插入端口 1..4 */
                uint32_t st = vpak_in ? (vpak_ch + 1u) : 0u;
                st = left ? ((st + 4u) % 5u) : ((st + 1u) % 5u);
                pak_live_change(st);
                if (!pak_live_store()) note = "CART BUSY";
                redraw = 1;
            }
            if (((grow == 2u) || (grow == 3u) || (grow >= gdel)) && (left || right)) {   /* 此处无值：另一页 */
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
            } else if (((grow == 2u) || (grow == 3u)) && (pressed & 0x8000u)) {   /* A：退出或挂起 */
                if ((grow == 3u) && !n) { note = "NO SLOTS    "; redraw = 1; continue; }
                if ((grow == 3u) && (sd_state == 1u)) { note = "CARD BUSY"; redraw = 1; continue; }
                confirm = (grow == 2u) ? 2u : 3u;
                redraw = 1;
            } else if ((grow == gcam) && (pressed & 0x8000u)) {   /* A：对运行中的游戏启用 FreeCam（调用者将其保存到临时槽位并查看） */
                result = 3u;
                break;
            } else if ((grow == gdel) && (pressed & 0x8000u)) {   /* A：删除高亮槽位的状态 */
                if (!(cst & 0xFFu)) { note = "SLOT EMPTY  "; redraw = 1; continue; }
                if (sd_state == 1u) { note = "CARD BUSY"; redraw = 1; continue; }
                confirm = 5u;
                redraw = 1;
            }
            if (pressed & 0x5000u) {              /* B 或 Start：关闭 */
                result = 0;
                break;
            }
        } else if (confirm == 6u) {              /* 拒绝提示：返回 */
            if (pressed & 0xC000u) {
                confirm = 0;
                redraw = 1;
            }
        } else if (confirm) {                    /* 1 覆盖，4 最后一个空槽位 */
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
            if (n && (pressed & 0x0008u)) {       /* C-up：向上翻一页 */
                cur = (cur >= vrows) ? (cur - vrows) : 0u;
                redraw = 1;
            }
            if (n && (pressed & 0x0004u)) {       /* C-down：向下翻一页 */
                cur = ((cur + vrows) < n) ? (cur + vrows) : (n - 1u);
                redraw = 1;
            }
            if (left || right) {                  /* Game 页面，显示 L 和 R */
                page = 1u;
                redraw = 1;
                continue;
            }
            if (pressed & 0x4000u || pressed & 0x1000u) {   /* B 或 Start：关闭 */
                result = 0;
                break;
            }
            if ((pressed & (0x8000u | MENU_VIEW_KEY)) && (cst & 0xFFu)) {   /* A：加载（C-right：加载并查看该帧） */
                if (borrowed_mode() && (cst & SLX_RESIDENT)) { confirm = 6u; redraw = 1; continue; }   /* 在 Slow motion 开启时保存：它需要该选项 */
                if (sd_state == 1u) { note = "CARD BUSY"; redraw = 1; continue; }
                menu_footer(&s, x0, y0, w, h, (cst & 0xFF00u) ? "LOADING..." : "READING THE CARD...", hi);
                uint32_t base = card_bind(cur, 1u, 0xFFu);   /* 其卡槽；不在卡槽中时读入文件 */
                if (!base) { note = "CARD ERROR  "; redraw = 1; continue; }
                st_slot = base;
                st_card = cur;
                hook_cfg.cur_slot = cur;
                result = 1;
                menu_loads++;
                if (pressed & 0x0001u) st_view = 1u;   /* 先显示冻结帧，按 B 后回到游戏 */
                menu_footer(&s, x0, y0, w, h, "LOADING...", hi);
                /* 按键必须在加载开始前松开：被加载游戏的下一次
                 * 轮询会发现选择槽位的 A 键并对其作出反应（Episode I Racer）；
                 * 短于一次轮询的轻点从不会被发现 */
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
                if (sd_state == 1u) { note = "CARD BUSY"; redraw = 1; continue; }
                if (cst & 0xFFu) { confirm = 1; redraw = 1; continue; }
                if (card_empties(n, cur) == 0) { confirm = 4u; redraw = 1; continue; }   /* 最后一个空槽位：先进行提示 */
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
            menu_footer(&s, x0, y0, w, h, exit_after ? "SAVING, THEN LEAVING..." : "SAVING...", hi);
            uint32_t base = card_bind(cur, 0, 0xFFu);   /* 为其分配一个卡槽（最久未使用的会被替换） */
            if (!base) {
                note = "NO CART SLOT";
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
                slot_patch_clean_frame(st_slot);  /* 状态获得面板下方的帧 */
                rom_write_set(0);                 /* 在镜像之前（参见组合键存档路径） */
                card_set(cur, st_hdr.flags, st_hdr.stamp, st_hdr.stamp_time, st_hdr.image_len);
                if (!sd_write_card2(cur, st_slot, 0) && (sd_state == 1u)) {
                    sd_pending_slot = st_slot;
                }
                menu_saves++;
                note = "SAVED       ";
                if (exit_after) {
                    exit_after = 0;
                    menu_footer(&s, x0, y0, w, h, "LEAVING...", hi);
                    if (!menu_exit()) note = "NO EXIT HERE";
                }
            } else {
                note = "SAVE FAILED ";
                exit_after = 0;
            }
            /* 面板仍在；其下方的帧未改变 */
            redraw = 1;
        }
    }
    c0_set_compare(c0_count() + 46875u);          /* 长时间冻结后的 OS 定时器 */
    return result;
}

/* ---- 事后绘制的快捷组合键反馈 -------------------------------------
 * 带阴影的文本，在每个缓冲区成为显示缓冲区时绘制一次（在每次异常时
 * 检查，因此会在交换后的几百微秒内出现）。较早的
 * 版本在每个 VI tick 时把框和文本绘制到最后看到的三个缓冲区中：
 * Turok 2 高分辨率模式下约 17000 次非缓存存储（2.7 ms），这会让
 * 游戏自身的 VI 编程被拖延超过场顶，并在消息显示期间
 * 导致画面抖动。 */
static uint32_t fb_drawn = 0;

/* 隔行模式从相距一行的两个原点显示同一缓冲区：两者共用一个名称 */
/* 游戏的另一个完整帧缓冲区，避开 hook 的驻地，供面板在屏幕上的
 * 缓冲区伸入驻地时使用：VI 最近显示过的缓冲区（借用模式下
 * 卡带缓冲区中的监视器历史），排除屏幕上的那个
 * 以及位于其上方的任何缓冲区，隔行场依赖的第二个原点（进入其缓冲区的
 * 一行）不视为基址。没有时返回 0。 */
static uint32_t ov_other_buffer(const struct ov_screen *s) {
    uint32_t cand[3] = {0, 0, 0}, i, j, line = s->width * s->bpp, size = line * s->height_all;
    uint32_t shown = s->fb & 0x00FFFFFFu;
    uint32_t d = (vi_fld_lineoff > 0) ? (uint32_t)vi_fld_lineoff : (uint32_t)(-vi_fld_lineoff);
    if (!size) return 0;
    {   /* 监视器的历史记录（借用模式；常驻模式的游戏不可能有缓冲区位于 hook 之下） */
        uint32_t magic = 0;
        if (!borrowed_mode() || !pio_read(VIHIST_BRAM + 0xCu, &magic) || (magic != 0x56494831u)) return 0;
        for (i = 0; i < 3u; i++) {
            if (!pio_read(VIHIST_BRAM + 4u * i, &cand[i])) return 0;
        }
    }
    for (i = 0; i < 3u; i++) {
        uint32_t c = cand[i] & 0x00FFFFFFu;
        if ((c < 0x1000u) || (c + size > HOOK_HOME_OFF)) continue;      /* 完整且避开驻地 */
        if ((c + size > shown) && (c < shown + size)) continue;         /* 屏幕上的那个，或位于其上方的 */
        if (d) {
            for (j = 0; j < 3u; j++) {
                if (((cand[j] & 0x00FFFFFFu) + d) == c) break;             /* 场的第二个原点：其基址也会列出 */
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
                return (fb_origins[k] < origin) ? fb_origins[k] : origin;   /* 缓冲区的基址 */
            }
        }
    }
    return ov_field_base(origin);
}

static void feedback_service(void) {
    if (!msg_ticks || !msg_text) return;
    uint32_t origin = fb_same_buffer(VI_ORIGIN_REG & 0x00FFFFFFu);
    if (!origin || (origin == fb_drawn)) return;
    if (fb_expect_width && (VI_WIDTH_REG != fb_expect_width)) return;   /* 游戏尚未设置其模式 */
    if ((VI_STATUS_REG & 3u) == 0) return;                               /* 消隐：原点可能已过期 */
    struct ov_screen s;
    ov_screen_read(&s);
    if (!ov_screen_ok(&s)) return;
    s.fb = 0xA0000000u | origin;
    if ((origin + s.width * s.height * s.bpp) > 0x007C0000u) return;   /* 永远不超过映像边界（hook 位于其上方） */
    uint32_t sc = s.scale, x = 22u * sc, y = s.height - 36u * sc;
    ov_text(&s, x + sc, y + sc, msg_text, ov_rgb(&s, 8, 8, 24));
    ov_text(&s, x, y, msg_text, ov_rgb(&s, 255, 220, 60));
    fb_drawn = origin;
}

static uint32_t ready_shown = 0, ready_origin0 = 0, ready_ticks = 0;

static void feedback_tick(void) {
    uint32_t origin = fb_same_buffer(VI_ORIGIN_REG & 0x00FFFFFFu);
    if (!ready_shown && hook_cfg.feedback) {
        /* 等到游戏启动并显示自己的画面之后，绝不再早：就在
         * 移交之后，VI 仍指向菜单遗留的缓冲区，而游戏
         * 正在那里加载代码（当文本写到那里时，Mario 64 启动后
         * 出现黑屏）。因此：原点已从最初看到的原点移开，
         * VI 正在显示画面，游戏已轮询控制器，且经过了两秒。 */
        uint32_t o = VI_ORIGIN_REG & 0x00FFFFFFu;
        if (ready_origin0 == 0) ready_origin0 = o ? o : 1u;
        if ((++ready_ticks > 120u) && pad_valid && o && (o != ready_origin0) && ((VI_STATUS_REG & 3u) != 0)) {
            struct ov_screen s;
            ov_screen_read(&s);
            if (ov_screen_ok(&s)) {
                ready_shown = 1;
                feedback_show("SAVE STATES READY");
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

/* 加载替换了世界：之前看到的缓冲区现在可能已变成任何内容。 */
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

/* 借用模式：被拒绝的 FreeCam 在访问后没有我们自己的 tick 来传递其消息
 * （游戏恢复时什么都没说，如 Resident Evil 2 的 2D 房间），因此在这里将其绘制到
 * 已加载的帧上，并将游戏保持一秒以显示它。 */
static void view_decline_notice(void) {
    struct ov_screen s;
    if (!hook_cfg.feedback) return;
    ov_screen_read(&s);
    if (!ov_screen_ok(&s)) return;
    {
        /* 位于画面顶部：每种模式都会显示其前几行，而 ov_screen_read 猜测的
         * 高度底部可能超出较短的缓冲区（Resident Evil 2 的标题：
         * 宽 264、32 位，在 VI 中缩放 0.75；消息在那里不可见） */
        uint32_t sc = s.scale, x = 22u * sc, y = 16u * sc, t0 = c0_count();
        ov_text(&s, x, y, "NO FRAME TO FLY", ov_rgb(&s, 255, 220, 60));   /* （没有阴影行：该 blob 的 128 KiB 已满） */
        while ((c0_count() - t0) < (46875u * 1000u)) vi_frz_service();
    }
}
