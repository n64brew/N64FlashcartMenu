#include "../bookkeeping.h"
// SC64SS 诊断：Perfect Dark 启动探测（由 build_ce.sh 根据 SC64SS_PDPROBE 设置）
#ifndef SC64SS_PDPROBE
#define SC64SS_PDPROBE 0
// SC64SS 诊断（build_ce.sh）：修补 Indiana Jones 的向量链复制操作，使其读取
// 0x120 处已重定位的字（用于二分排查引擎的读监视点）
#endif
#include "../cart_load.h"
#include "../datel_codes.h"
#include "../path.h"
#include "../rom_info.h"
#include "../sound.h"
#include "../shadow_cpak.h"
#include "boot/boot.h"
#include "utils/fs.h"
#include "views.h"
#include "../fonts.h"
#include "../ui_components/constants.h"
#include "../../boot/hook_blob.h"
#include "../../boot/hook/ss_font_cn.h"
#include "../../flashcart/flashcart.h"
#include "../../flashcart/flashcart_utils.h"
#include "../../../libdragon/src/joybus/joybus_rtc.h"
// SC64SS 卡带直连：卡带驱动的闪存和配置调用（sc64_ll.h 本身与
// rom_info.h 的存档类型名称冲突，因此在这里声明这三项；它们的枚举为 int）
extern int sc64_ll_flash_erase_block (void *address);
extern int sc64_ll_flash_wait_busy (void);
extern int sc64_ll_set_config (int cfg, uint32_t value);
#define SC64SS_LL_OK                    (0)
#define SC64SS_CFG_ID_ROM_EXTENDED_ENABLE (14)
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <string.h>

// SC64SS：SD 卡上每个卡槽对应一个文件（sd:/savestates/<checkcode>.stN，8 MiB，
// 一次分配完成，其首个扇区带有新文件标记；状态头也位于
// 此处，格式为 v2）。文件列表即游戏的存档槽列表，数量不固定：
// 参见下方的 sc64ss_prepare_state_files。
#define SC64SS_STATE_FILE_SIZE  (8 * 1024 * 1024)
#define SC64SS_STATE_FILE_SIZE_B (SC64SS_STATE_IMAGE_OFF + SC64SS_STATE_IMAGE_LEN_B + 0x2000)   /* 借用模式：头部 + 全部 8 MiB + RSP 的存储器（hook v10） */
#define SC64SS_STATE_SECTORS    (SC64SS_SD_FILE_SECTORS)
#define SC64SS_STATE_MARKER     (0x53544652UL)   /* "STFR" */
#define SC64SS_STATE_MAGIC      (0x53543634UL)   /* "ST64" */

// SC64SS：状态文件起始处的标记扇区（STFR、ROM 检查码、槽位）。
static void sc64ss_state_file_mark (char *fp, uint32_t crc1, uint32_t crc2, uint32_t slot) {
    FILE *f = fopen(fp, "r+b");
    if (f) {
        static uint32_t marker[128];
        memset(marker, 0, sizeof(marker));
        marker[0] = SC64SS_STATE_MARKER;
        marker[1] = crc1;
        marker[2] = crc2;
        marker[3] = slot;
        if (fseek(f, 0, SEEK_SET) == 0) {
            fwrite(marker, 1, sizeof(marker), f);
        }
        fclose(f);
    }
}

// SC64SS：将文件的扇区生成为供 hook 使用的运行表：SDR1、n、total、n x {扇区、
// 文件扇区、数量}。文件不存在或过于碎片化（64 个运行段）时返回 false。
static bool sc64ss_state_file_runs (char *fp, uint32_t *table, uint32_t *total, uint32_t max_sectors) {
    uint32_t *secs = malloc(max_sectors * sizeof(uint32_t));
    uint32_t n = 0;
    bool ok = false;
    *total = 0;
    if (secs == NULL) {
        return false;
    }
    memset(secs, 0, max_sectors * sizeof(uint32_t));
    if (!fatfs_get_file_sectors(fp, secs, ADDRESS_TYPE_MEM, max_sectors)) {
        ok = true;
        for (uint32_t s = 0; s < max_sectors; s++) {
            if (secs[s] == 0) {
                break;
            }
            if ((n > 0) && (secs[s] == table[3 + 3 * (n - 1)] + table[5 + 3 * (n - 1)])) {
                table[5 + 3 * (n - 1)]++;
            } else {
                if (n >= SC64SS_SD_RUNS_MAX) {
                    ok = false;
                    break;
                }
                table[3 + 3 * n] = secs[s];
                table[4 + 3 * n] = s;
                table[5 + 3 * n] = 1;
                n++;
            }
            (*total)++;
        }
    }
    free(secs);
    if (!ok || (n == 0)) {
        return false;
    }
    table[0] = SC64SS_SD_RUNS_MAGIC;
    table[1] = n;
    table[2] = *total;
    return true;
}

// SC64SS：状态槽位于 ROM 之上的卡带 SDRAM 中，彼此间隔 SC64SS_STATE_SLOT_LEN
// （ROM 之后按 1 MiB 对齐），位于 hook 的暂存副本之下；hook_blob.h 定义了
// 构建 hook 时采用的布局。返回槽数量（0 表示 ROM 没有留下空间）。
// libdragon ROM 的槽位保留在卡带内存的最后 8 MiB 以下：libdragon 的 USB
// 日志会把游戏的打印输出放在那里（usb.c，DEBUG_ADDRESS），正好落在覆盖该区域的槽内。
#define SC64SS_LIBDRAGON_SLOT_TOP 0x13800000UL
static uint32_t sc64ss_slot_table (int64_t rom_size, uint32_t *slots, uint32_t stride, bool libdragon) {
    uint64_t top = libdragon ? SC64SS_LIBDRAGON_SLOT_TOP : SC64SS_FRAME_STASH_PI;
    uint32_t n = 0;
    if (rom_size <= 0) {
        return 0;
    }
    uint64_t base = 0x10000000ULL + (((uint64_t) rom_size + 0xFFFFFULL) & ~0xFFFFFULL);
    for (uint64_t a = base; ((a + stride) <= top) && (n < SC64SS_SLOTS_MAX); a += stride) {   // 位于帧暂存区（hook.c）之下，而帧暂存区又位于暂存副本之下
        slots[n++] = (uint32_t) a;
    }
    return n;
}

// SC64SS：卡槽（1.8）。游戏的槽列表就是它在卡上的文件，
// 即 sd:/savestates/<checkcode>.st<n>，n 从 0 开始且数量不固定；卡带槽
// （位于 ROM 之上，取决于 ROM 大小）是这些文件的缓存，由 hook 维护（hook.c 的“Card
// slots”）。启动时在此处：文件 0..N-1（缺失的会重新创建
// 为空文件；最后一个已使用槽之后至少保留 `savestates_spare` 个空槽；总数绝不少于
// 卡带槽数；超出部分为空的文件会被裁剪），它们的扇区映射打包在
// SC64SS_SLOT_MAPS_PI（'SLM1'、N、N 个偏移字，然后是各映射表），索引位于
// SC64SS_SLOT_INDEX_PI（'SLX1'、N、K、flags、lru；+0x40 处为每个卡带槽的卡带表 {卡槽 + 1, lru}
// ；+0x80 处为每个卡槽的卡表 {state, date, time}，对于卡带槽仍保留的状态，
// state = 头部的 flags | (卡带槽 + 1) << 8：只有卡带中的残余数据
// 其 4 KiB 头部与文件一致时才可信）。cfg[45] = N，cfg[46] =
// 要恢复的卡槽（+1），cfg[47] = 标志（第 0 位表示卡已满，第 1 位表示列表
// 被映射区域截断）。
#ifndef SC64SS_SLOT_INDEX_PI                  // （来自引入卡槽之前的 hook blob）
#define SC64SS_SLOT_MAPS_PI     (0x13F82000UL)
#define SC64SS_SLOT_MAPS_LEN    (0xE000UL)
#define SC64SS_SLOT_INDEX_PI    (0x13F91000UL)
#define SC64SS_CARD_SLOTS_MAX   (256UL)
#endif
#define SC64SS_SLX_MAGIC        (0x534C5831UL)   /* "SLX1" */
#define SC64SS_SLM_MAGIC        (0x534C4D31UL)   /* "SLM1" */
#define SC64SS_CARD_FULL        (1UL)
#define SC64SS_CARD_CAPPED      (2UL)

static bool sc64ss_file_runs (char *fp, uint32_t *table, uint32_t *total, uint32_t max_sectors);
static bool sc64ss_fil_runs (FIL *fil, uint32_t *table, uint32_t *total, uint32_t max_sectors);

static void sc64ss_card_name (char *name, size_t len, uint32_t crc1, uint32_t crc2, uint32_t n) {
    snprintf(name, len, "%08lX%08lX.st%lu", (unsigned long) crc1, (unsigned long) crc2, (unsigned long) n);
}

// 槽文件的前 `bytes` 字节
static bool sc64ss_card_head (char *fp, uint32_t *head, size_t bytes) {
    FILE *f = fopen(fp, "rb");
    if (!f) {
        return false;
    }
    bool ok = (fread(head, 1, bytes, f) == bytes);
    fclose(f);
    return ok;
}

// 一次处理槽文件 n：缺失（size < 0）或过短（首个发布版本的
// 大小）时重新创建，将其首个扇区读入 head，为杂散文件重新加标记，并将其簇运行段写入
// table（runs_ok 表示是否能装入表中）。0 表示无（无空间），1 表示空（我们的标记），
// 2 表示状态。
static int sc64ss_card_file (char *fp, uint32_t crc1, uint32_t crc2, uint32_t n, uint32_t *head, uint32_t file_size,
                             int64_t size, uint32_t *table, uint32_t *total, uint32_t max_sectors, bool *runs_ok) {
    FIL fil;
    UINT br = 0;
    int kind = 1;
    *runs_ok = false;
    *total = 0;
    if ((size >= 0) && (size < (int64_t) file_size)) {
        remove(fp);
        debugf("SC64SS: state file %s was too small, remade\n", fp);
        size = -1;
    }
    if (size < 0) {
        if (file_allocate(fp, file_size)) {
            debugf("SC64SS: could not allocate %s\n", fp);
            return 0;
        }
        sc64ss_state_file_mark(fp, crc1, crc2, n);
        debugf("SC64SS: state file %s created\n", fp);
    }
    if (f_open(&fil, strip_fs_prefix(fp), FA_READ) != FR_OK) {
        return 0;
    }
    fatfs_fix_file_size(&fil);
    memset(head, 0, 512);
    if ((f_read(&fil, head, 512, &br) != FR_OK) || (br != 512)) {
        f_close(&fil);
        return 0;
    }
    if (head[0] == SC64SS_STATE_MAGIC) {
        kind = 2;
    } else if (head[0] != SC64SS_STATE_MARKER) {
        // 来自格式 v2 之前的文件（头部位于 7.75 MiB）或任何不以我们的标记
        // 或状态开头的文件：将其重新标记为新文件
        f_close(&fil);
        sc64ss_state_file_mark(fp, crc1, crc2, n);
        debugf("SC64SS: state file %s re-marked\n", fp);
        if (f_open(&fil, strip_fs_prefix(fp), FA_READ) != FR_OK) {
            return 1;
        }
        fatfs_fix_file_size(&fil);
    }
    *runs_ok = sc64ss_fil_runs(&fil, table, total, max_sectors);
    f_close(&fil);
    return kind;
}

// 将卡槽 i 的映射写入打包区域（先写偏移字，再写映射表）；映射超出
// 区域末尾时，将列表截断到 i
static void sc64ss_map_pack (uint32_t *maps, uint32_t i, const uint32_t *table, bool runs_ok, uint32_t *off, uint32_t *capped) {
    if (!runs_ok) {
        debugf("SC64SS: no run table for state file %lu\n", (unsigned long) i);   // （hook 会拒绝该槽）
        return;
    }
    uint32_t bytes = 12 + 12 * table[1];
    if ((*off + bytes) > SC64SS_SLOT_MAPS_LEN) {
        if (i < *capped) {
            *capped = i;
        }
        return;
    }
    memcpy((uint8_t *) maps + *off, table, bytes);
    maps[2 + i] = *off;
    *off = (*off + bytes + 15) & ~15UL;
}

// SC64SS 卡带直连模式（占满卡带 SDRAM 的 ROM，64 MiB）：将 hook64 blob
// 及其配置、槽映射、索引、截图文件的运行表和头部，以及
// FreeCam 临时文件的运行表在此组合成一个 256 KiB 镜像，写入卡上的
// 一个文件，并烧录到卡带闪存的前两个擦除块（"ROM extended"，
// PI 0x14000000），供启动修补器和例程读取。在镜像组合期间，
// sc64ss_cd_stage 指向它，准备函数会将表复制到
// 其中，而不是写入 SDRAM。
#ifndef SC64SS_HOOK64_PRESENT
#define SC64SS_HOOK64_PRESENT 0
#endif
#ifndef SC64SS_HOOK64_CB_PRESENT
#define SC64SS_HOOK64_CB_PRESENT 0
#endif
#define SC64SS_CD_STASH_SECTORS (256UL)   // 从卡借用的暂存文件：128 KiB，单个连续运行段
#define SC64SS_CD_STAGE_LEN     (0x40000UL)
#define SC64SS_CD_BLOCK_LEN     (0x20000UL)
#define SC64SS_CD_STAGE_FILE    "/menu/sc64ss_stage.bin"
#define SC64SS_CD_OFF(pi)       ((pi) - SC64SS_CD_STAGING_PI)
static uint8_t *sc64ss_cd_stage = NULL;

// 适合卡带直连模式的 ROM：它会触及卡带上的引擎基础设施，大小不超过
// 卡带的 64 MiB（更大 ROM 的超出的部分会进入该模式暂存所用的闪存区域），
// 并且是零售 ROM（libdragon ROM 的启动方式不同）
static bool sc64ss_card_direct_rom (menu_t *menu, int64_t rom_size) {
    return SC64SS_HOOK64_PRESENT && (rom_size > (int64_t) (SC64SS_FRAME_STASH_PI - 0x10000000UL)) &&
           (rom_size <= (int64_t) (64UL * 1024UL * 1024UL)) && !menu->load.rom_info.libdragon;
}

#if SC64SS_HOOK64_PRESENT
static bool sc64ss_cd_program (menu_t *menu) {
    path_t *p = path_init(menu->storage_prefix, SC64SS_CD_STAGE_FILE);
    char *fp = path_get(p);
    bool ok = false;
    long t0 = (long) TIMER_MICROS(get_ticks());
    // 将镜像写入其文件（在每次启动之间保留，若大小一致则就地重写）
    int64_t have = file_exists(fp) ? file_get_size(fp) : -1;
    FILE *f = fopen(fp, (have == (int64_t) SC64SS_CD_STAGE_LEN) ? "r+b" : "wb");
    if (f) {
        ok = (fwrite(sc64ss_cd_stage, 1, SC64SS_CD_STAGE_LEN, f) == SC64SS_CD_STAGE_LEN);
        fclose(f);
    }
    if (!ok) {
        debugf("SC64SS: card-direct: could not write %s (%d)\n", fp, errno);
        path_free(p);
        return false;
    }
    // 然后写入闪存：擦除一个块，将文件的扇区直接写入闪存窗口
    // （由 SD 读取进行编程，就如同菜单加载大 ROM 的扩展部分），等待
    FIL fil;
    UINT br = 0;
    ok = false;
    if (f_open(&fil, strip_fs_prefix(fp), FA_READ) == FR_OK) {
        fatfs_fix_file_size(&fil);
        ok = true;
        for (uint32_t blk = 0; ok && (blk < (SC64SS_CD_STAGE_LEN / SC64SS_CD_BLOCK_LEN)); blk++) {
            void *addr = (void *) (SC64SS_CD_STAGING_PI + blk * SC64SS_CD_BLOCK_LEN);
            if (sc64_ll_flash_erase_block(addr) != SC64SS_LL_OK) {
                debugf("SC64SS: card-direct: flash erase failed at %p\n", addr);
                ok = false;
            } else if ((f_read(&fil, addr, SC64SS_CD_BLOCK_LEN, &br) != FR_OK) || (br != SC64SS_CD_BLOCK_LEN)) {
                debugf("SC64SS: card-direct: flash program failed at %p (%lu bytes)\n", addr, (unsigned long) br);
                ok = false;
            } else if (sc64_ll_flash_wait_busy() != SC64SS_LL_OK) {
                debugf("SC64SS: card-direct: flash wait failed at %p\n", addr);
                ok = false;
            }
        }
        f_close(&fil);
    } else {
        debugf("SC64SS: card-direct: could not open %s for the flash\n", fp);
    }
    if (ok && (sc64_ll_set_config(SC64SS_CFG_ID_ROM_EXTENDED_ENABLE, 1) != SC64SS_LL_OK)) {
        debugf("SC64SS: card-direct: the extended window could not be enabled\n");
        ok = false;
    }
    debugf("SC64SS: card-direct staging %s (%ld ms)\n", ok ? "programmed into the cart's flash" : "FAILED", ((long) TIMER_MICROS(get_ticks()) - t0) / 1000);
    path_free(p);
    return ok;
}
#endif

// SC64SS：在“Loading ROM”下显示第二条进度条，同时检查游戏的存档状态文件，
// 每次启动逐一检查（每个文件约十分之一秒：拥有许多状态的游戏会晚几秒
// 启动，这会说明原因）
static void draw_states_progress (float progress) {
    surface_t *d = (progress >= 1.0f) ? display_get() : display_try_get();

    if (d) {
        int y0 = LOADER_Y + LOADER_HEIGHT + 16;

        rdpq_attach(d, NULL);

        ui_components_background_draw();

        ui_components_loader_draw(1.0f, "正在加载 ROM...");
        ui_components_border_draw(LOADER_X, y0, LOADER_X + LOADER_WIDTH, y0 + LOADER_HEIGHT);
        ui_components_progressbar_draw(LOADER_X, y0, LOADER_X + LOADER_WIDTH, y0 + LOADER_HEIGHT, progress);
        rdpq_text_printf(
            &(rdpq_textparms_t) {
                .width = LOADER_WIDTH,
                .height = LOADER_HEIGHT,
                .align = ALIGN_CENTER,
                .valign = VALIGN_CENTER,
            },
            FNT_DEFAULT,
            LOADER_X,
            y0,
            "正在加载存档状态..."
        );

        rdpq_detach_show();
    }
}

static void sc64ss_prepare_state_files (menu_t *menu, uint32_t *cfg, uint32_t n_cart, bool borrowed, void (*progress)(float)) {
    (void) borrowed;   // 两种布局使用同一种槽布局和同一种文件大小（Slow motion 可自由切换）
    static uint32_t maps[SC64SS_SLOT_MAPS_LEN / 4] __attribute__((aligned(16)));
    static uint32_t index[1024] __attribute__((aligned(16)));
    static uint32_t table[4 + 3 * SC64SS_SD_RUNS_MAX] __attribute__((aligned(16)));
    static uint32_t head[128] __attribute__((aligned(16)));
    static uint32_t fhdr[1024] __attribute__((aligned(16)));
    static uint32_t chdr[1024] __attribute__((aligned(16)));
    static uint8_t occ[SC64SS_CARD_SLOTS_MAX];
    static int64_t sizes[SC64SS_CARD_SLOTS_MAX];
    const uint32_t file_size = SC64SS_STATE_FILE_SIZE_B, file_sectors = SC64SS_SD_FILE_SECTORS_B;
    uint64_t check_code = (uint64_t) menu->load.rom_info.check_code;
    uint32_t crc1 = (uint32_t) (check_code >> 32), crc2 = (uint32_t) (check_code & 0xFFFFFFFFULL);
    uint32_t spare = menu->load.rom_info.settings.savestates_spare, flags = 0, resume = 0, N = 0, total = 0;
    uint32_t off = (8 + 4 * SC64SS_CARD_SLOTS_MAX + 15) & ~15UL;   // 映射表位于偏移字之后
    uint32_t capped = SC64SS_CARD_SLOTS_MAX;
    int last_used = -1, max_n = -1;
    bool runs_ok = false;
    char name[48], prefix[24];

    for (uint32_t i = 0; i < SC64SS_SLOTS_MAX; i++) {
        cfg[16 + i] = 0;               // （1.4 到 1.7 为每个卡带槽保留运行表：现在没有了）
    }
    cfg[27] &= ~0xF00UL;               // hook_cfg.spare 第 8..11 位：有待恢复的状态（槽本身位于 cfg[46]）
    cfg[45] = 0;
    cfg[46] = 0;
    cfg[47] = 0;
    if ((spare < 1) || (spare > 64)) {
        spare = 6;
    }
    memset(index, 0, sizeof(index));
    memset(occ, 0, sizeof(occ));
    memset(maps, 0, sizeof(maps));
    maps[0] = SC64SS_SLM_MAGIC;
    for (uint32_t i = 0; i < SC64SS_CARD_SLOTS_MAX; i++) {
        sizes[i] = -1;
    }
    path_t *dir = path_init(menu->storage_prefix, "/savestates");   // 状态文件位于其顶层，pak 文件位于 paks/
    if (!directory_exists(path_get(dir))) {
        directory_create(path_get(dir));
    }
    // 其中的文件：通过一次遍历文件夹获取其编号和大小
    snprintf(prefix, sizeof(prefix), "%08lX%08lX.st", (unsigned long) crc1, (unsigned long) crc2);
    {
        dir_t entry;
        int r = dir_findfirst(path_get(dir), &entry);
        while (r == 0) {
            if ((entry.d_type == DT_REG) && (strncasecmp(entry.d_name, prefix, 19) == 0)) {
                char *e = NULL;
                long v = strtol(entry.d_name + 19, &e, 10);
                if (e && (e != entry.d_name + 19) && (*e == 0) && (v >= 0) && (v < (long) SC64SS_CARD_SLOTS_MAX)) {
                    sizes[v] = entry.d_size;
                    if (v > max_n) {
                        max_n = (int) v;
                    }
                }
            }
            r = dir_findnext(path_get(dir), &entry);
        }
    }
    // 进度条：先处理已有文件，然后最多新建 `spare` 个新文件
    uint32_t steps = (uint32_t) (max_n + 1) + spare;
    if (progress) {
        progress(0.0f);
    }
    // 按其当前状态处理每个文件：状态（条目取自头部）、空文件或重新标记；并打包其映射
    for (int i = 0; i <= max_n; i++) {
        if (progress) {
            progress((float) i / (float) steps);
        }
        sc64ss_card_name(name, sizeof(name), crc1, crc2, (uint32_t) i);
        path_t *file = path_clone(dir);
        path_push(file, name);
        int k = sc64ss_card_file(path_get(file), crc1, crc2, (uint32_t) i, head, file_size, sizes[i], table, &total, file_sectors, &runs_ok);
        path_free(file);
        if (k == 0) {
            if (sizes[i] < 0) {
                flags |= SC64SS_CARD_FULL;         // 缺失的文件无法重新创建：没有空间
            }
            continue;
        }
        sc64ss_map_pack(maps, (uint32_t) i, table, runs_ok, &off, &capped);
        if (k == 2) {
            occ[i] = 1;
            last_used = i;
            index[32 + 3 * i] = (head[2] & 0xFF) | ((head[3] < SC64SS_STATE_IMAGE_LEN_B) ? 0x10000UL : 0);   // 头部的标志；第 16 位：在开启 Slow motion 时保存（7.75 MiB 镜像）
            index[33 + 3 * i] = head[7];           // 时间戳（日期）
            index[34 + 3 * i] = head[17];          // 时间戳（时间）
            if (!resume && (head[2] & 4)) {
                resume = (uint32_t) i + 1;         // 挂起的状态：游戏启动后由 hook 加载它
            }
        }
    }
    // 数量：至少为卡带槽数，并在最后一个已用槽之后有 `spare` 个空槽
    uint32_t want = (uint32_t) (last_used + 1) + spare;
    if (want < n_cart) {
        want = n_cart;
    }
    if (want > SC64SS_CARD_SLOTS_MAX) {
        want = SC64SS_CARD_SLOTS_MAX;
    }
    for (int i = (int) want; i <= max_n; i++) {   // 超出部分的空文件会归还其空间
        if (!occ[i] && (sizes[i] >= 0)) {
            sc64ss_card_name(name, sizeof(name), crc1, crc2, (uint32_t) i);
            path_t *file = path_clone(dir);
            path_push(file, name);
            remove(path_get(file));
            debugf("SC64SS: state file %s trimmed\n", path_get(file));
            path_free(file);
        }
    }
    N = ((uint32_t) (max_n + 1) < want) ? (uint32_t) (max_n + 1) : want;
    for (; N < want; N++) {                        // 前面的空文件新建为初始状态，并打包其映射
        if (progress) {
            progress((float) ((N < steps) ? N : steps) / (float) steps);
        }
        sc64ss_card_name(name, sizeof(name), crc1, crc2, N);
        path_t *file = path_clone(dir);
        path_push(file, name);
        int k = sc64ss_card_file(path_get(file), crc1, crc2, N, head, file_size, -1, table, &total, file_sectors, &runs_ok);
        path_free(file);
        if (k == 0) {
            flags |= SC64SS_CARD_FULL;             // 没有空间：列表到此结束
            break;
        }
        sc64ss_map_pack(maps, N, table, runs_ok, &off, &capped);
    }
    if (progress) {
        progress(1.0f);
    }
    if (N > capped) {                              // 映射区域已满：列表到此截断
        N = capped;
        flags |= SC64SS_CARD_CAPPED;
    }
    maps[1] = N;
    if (resume > N) {
        resume = 0;
    }
    // 索引：通过头部相等性将卡带槽的残余数据映射到其文件
    index[0] = SC64SS_SLX_MAGIC;
    index[1] = N;
    index[2] = n_cart;
    index[3] = flags;
    for (uint32_t p = 0; p < n_cart; p++) {
        uint32_t base = cfg[2 + p];
        if (!base) {
            continue;
        }
        data_cache_hit_writeback_invalidate(chdr, sizeof(chdr));
        dma_read(chdr, base, sizeof(chdr));
        if ((chdr[0] != SC64SS_STATE_MAGIC) || (chdr[1] < 2) || (chdr[5] != crc1) || (chdr[6] != crc2)) {
            continue;
        }
        uint32_t cand = chdr[0x7C / 4];            // 它写入的卡槽 + 1（1.8 之前为 0：按时间戳查找）
        for (uint32_t i = 0; i < N; i++) {
            if (!occ[i] || (index[32 + 3 * i] & 0xFF00)) {
                continue;
            }
            if (cand ? (i != (cand - 1)) : ((index[33 + 3 * i] != chdr[7]) || (index[34 + 3 * i] != chdr[17]))) {
                continue;
            }
            sc64ss_card_name(name, sizeof(name), crc1, crc2, i);
            path_t *file = path_clone(dir);
            path_push(file, name);
            bool same = sc64ss_card_head(path_get(file), fhdr, sizeof(fhdr)) && (memcmp(fhdr, chdr, sizeof(fhdr)) == 0);
            path_free(file);
            if (!same) {
                continue;
            }
            index[16 + 2 * p] = i + 1;
            index[32 + 3 * i] |= (p + 1) << 8;
            debugf("SC64SS: cart slot %lu holds card slot %lu\n", (unsigned long) p, (unsigned long) i);
            break;
        }
    }
    for (uint32_t i = N; i < SC64SS_CARD_SLOTS_MAX; i++) {   // 列表之后的条目：无
        index[32 + 3 * i] = 0;
        index[33 + 3 * i] = 0;
        index[34 + 3 * i] = 0;
    }
    if (sc64ss_cd_stage) {
        // 卡带直连：将各表写入暂存镜像，以及 FreeCam 临时文件
        // （<checkcode>.stx，一个不属于任何槽的状态文件：其标记将其命名为槽
        // SC64SS_CD_SCRATCH_N）及其运行表
        memcpy(sc64ss_cd_stage + SC64SS_CD_OFF(SC64SS_CD_MAPS_PI), maps, sizeof(maps));
        memcpy(sc64ss_cd_stage + SC64SS_CD_OFF(SC64SS_CD_INDEX_PI), index, sizeof(index));
        snprintf(name, sizeof(name), "%08lX%08lX.stx", (unsigned long) crc1, (unsigned long) crc2);
        path_t *file = path_clone(dir);
        path_push(file, name);
        int64_t have = file_exists(path_get(file)) ? file_get_size(path_get(file)) : -1;
        int k = sc64ss_card_file(path_get(file), crc1, crc2, SC64SS_CD_SCRATCH_N, head, file_size, have, table, &total, file_sectors, &runs_ok);
        if (k && runs_ok) {
            memcpy(sc64ss_cd_stage + SC64SS_CD_OFF(SC64SS_CD_SCRATCH_TABLE_PI), table, 12 + 12 * table[1]);
            debugf("SC64SS: card-direct: scratch file %s ready\n", path_get(file));
        } else {
            debugf("SC64SS: card-direct: no scratch file (%s): no FreeCam on the live game\n", path_get(file));
        }
        path_free(file);
        // 从卡借用布局的暂存文件：128 KiB 的单个运行段（会分配两倍大小的文件，
        // 并占用其第一个达到该大小的运行段；FAT 按自己的方式分配运行段）
        snprintf(name, sizeof(name), "%08lX%08lX.stash", (unsigned long) crc1, (unsigned long) crc2);
        file = path_clone(dir);
        path_push(file, name);
        uint32_t stash_sec = 0;
        for (uint32_t attempt = 0; !stash_sec && (attempt < 2); attempt++) {
            int64_t have = file_exists(path_get(file)) ? file_get_size(path_get(file)) : -1;
            if ((have < (int64_t) (2 * 512 * SC64SS_CD_STASH_SECTORS)) && (file_allocate(path_get(file), 2 * 512 * SC64SS_CD_STASH_SECTORS) != 0)) {
                break;
            }
            memset(table, 0, sizeof(table));
            if (sc64ss_file_runs(path_get(file), table, &total, 2 * SC64SS_CD_STASH_SECTORS)) {
                for (uint32_t r = 0; r < table[1]; r++) {
                    if (table[3 + 3 * r + 2] >= SC64SS_CD_STASH_SECTORS) {
                        stash_sec = table[3 + 3 * r];
                        break;
                    }
                }
            }
            if (!stash_sec) {
                remove(path_get(file));   // 碎片过多：重新创建（FAT 可能将其放在别处）
            }
        }
        {
            uint32_t *info = (uint32_t *) (sc64ss_cd_stage + SC64SS_CD_OFF(SC64SS_CD_STASH_INFO_PI));
            info[0] = stash_sec ? 0x53545348UL : 0;   // 'STSH'
            info[1] = stash_sec;
            info[2] = SC64SS_CD_STASH_SECTORS;
        }
        debugf("SC64SS: card-direct: stash file %s %s\n", path_get(file), stash_sec ? "ready" : "NOT AVAILABLE (no contiguous run)");
        path_free(file);
    } else {
        data_cache_hit_writeback(maps, sizeof(maps));
        dma_write(maps, SC64SS_SLOT_MAPS_PI, sizeof(maps));
        data_cache_hit_writeback(index, sizeof(index));
        dma_write(index, SC64SS_SLOT_INDEX_PI, sizeof(index));
    }
    cfg[45] = N;
    cfg[46] = resume;
    cfg[47] = flags;
    if (resume) {
        cfg[27] |= 0x100;
    }
    debugf("SC64SS: %lu card slots (%d used, %lu cart slots, flags %lu)\n", (unsigned long) N, last_used + 1, (unsigned long) n_cart, (unsigned long) flags);
    path_free(dir);
}

// SC64SS：截图。游戏将每张截图以 PNG 追加到 sd:/screenshots/pending.bin，这是
// 菜单保持已分配状态的文件（游戏中的例程可以写入文件，但不能
// 创建文件）：其运行表位于卡带的 SC64SS_SHOT_TABLE_PI，4 KiB 头部
// 块位于 SC64SS_SHOT_HDR_PI（魔数、ROM 的检查码、数量、容量、
// 填充点、每张截图一个条目 {first sector, length}、启动 ROM 的文件名位于
// SC64SS_SHOTS_OWNER_OFF），例程会保持其最新，并在每次截图后
// 将其复制到文件的前几个扇区。当菜单再次启动时，sc64ss_shots_finish 会将
// 截图复制到 sd:/screenshots/<ROM 的文件名>/，以例程写入其中的
// 时间戳命名，并清空该文件。
#define SC64SS_SHOTS_DIR      "/screenshots"
#define SC64SS_SHOTS_FILE     "pending.bin"
#define SC64SS_SHOTS_OLD_DIR  "pending"       // （早期布局：若干文件；会被清除）
#ifndef SC64SS_SHOT_HDR_PI                    // （来自截图功能之前的 hook blob：没有文件）
#define SC64SS_SHOT_TABLE_PI    (0x13F80000UL)
#define SC64SS_SHOT_HDR_PI      (0x13F81000UL)
#define SC64SS_SHOT_HDR_SECTORS (8UL)
#define SC64SS_SHOT_ENTRIES_MAX (508UL)
#define SC64SS_SD_MAGIC_SHOT    (0x53484354UL)
#endif
#define SC64SS_SHOTS_SIZE_MAX  (64UL * 1024 * 1024)
#define SC64SS_SHOTS_SIZE_MIN  (4UL * 1024 * 1024)
#define SC64SS_SHOTS_OWNER_OFF (2048)

// 从已打开的文件生成供 hook 使用的运行表（SDR1、n、total、n x {扇区、文件
// 扇区、数量}），无需列出每个扇区：定位到每个簇的第二个
// 扇区即可确定该簇，而且由于按扇区对齐，不会让文件系统
// 读取任何数据（定位到扇区中部会读取该扇区：每个槽文件 256 次读取，
// 截图文件 2048 次，每次启动每个槽耗时约三分之一秒）。大文件只有在
// 不超过 SC64SS_SD_RUNS_MAX 个片段时才能容纳：更碎片化时返回 false。
static bool sc64ss_fil_runs (FIL *fil, uint32_t *table, uint32_t *total, uint32_t max_sectors) {
    uint32_t n = 0;
    bool ok = true;
    *total = 0;
    FATFS *fs = fil->obj.fs;
    uint32_t csize = fs->csize;
    uint32_t sectors = (uint32_t) (f_size(fil) / 512);
    if (sectors > max_sectors) {
        sectors = max_sectors;
    }
    if (csize < 2) {
        return false;                             // （单扇区簇没有第二个扇区可用于定位它）
    }
    for (uint32_t fsec = 0; fsec < sectors; fsec += csize) {
        if (f_lseek(fil, ((FSIZE_t) fsec * 512) + 512) != FR_OK) {
            ok = false;
            break;
        }
        uint32_t cluster = fil->clust;
        if ((cluster < 2) || (cluster >= fs->n_fatent)) {
            ok = false;
            break;
        }
        uint32_t sector = (uint32_t) (fs->database + ((LBA_t) csize * (cluster - 2)));
        uint32_t count = (csize < (sectors - fsec)) ? csize : (sectors - fsec);
        if ((n > 0) && (sector == table[3 + 3 * (n - 1)] + table[5 + 3 * (n - 1)])) {
            table[5 + 3 * (n - 1)] += count;
        } else {
            if (n >= SC64SS_SD_RUNS_MAX) {
                ok = false;
                break;
            }
            table[3 + 3 * n] = sector;
            table[4 + 3 * n] = fsec;
            table[5 + 3 * n] = count;
            n++;
        }
        *total += count;
    }
    if (!ok || (n == 0)) {
        return false;
    }
    table[0] = SC64SS_SD_RUNS_MAGIC;
    table[1] = n;
    table[2] = *total;
    return true;
}

// 对按路径指定的文件执行相同操作；文件缺失时同样返回 false
static bool sc64ss_file_runs (char *fp, uint32_t *table, uint32_t *total, uint32_t max_sectors) {
    FIL fil;
    if (f_open(&fil, strip_fs_prefix(fp), FA_READ) != FR_OK) {
        return false;
    }
    fatfs_fix_file_size(&fil);
    bool ok = sc64ss_fil_runs(&fil, table, total, max_sectors);
    f_close(&fil);
    return ok;
}

// 菜单启动时写入的头部块：没有截图，填充点位于块之后
static void sc64ss_shot_header_init (uint32_t *hdr, uint32_t crc1, uint32_t crc2, uint32_t sectors, const char *owner) {
    memset(hdr, 0, 4096);
    hdr[0] = SC64SS_SD_MAGIC_SHOT;
    hdr[1] = crc1;
    hdr[2] = crc2;
    hdr[3] = 0;
    hdr[4] = sectors;
    hdr[5] = SC64SS_SHOT_HDR_SECTORS;
    snprintf((char *) hdr + SC64SS_SHOTS_OWNER_OFF, 256, "%s", owner);
}

// 为例程准备好截图文件（缺失时分配，将其运行表和
// 头部块写入卡带，并在起始处设置 hook_cfg 的填充点和数量）；返回
// 其以扇区为单位的大小，不存在时返回 0
static uint32_t __attribute__((unused)) sc64ss_prepare_shot_file (menu_t *menu, uint32_t *cfg) {
    static uint32_t table[4 + 3 * SC64SS_SD_RUNS_MAX] __attribute__((aligned(16)));
    static uint32_t hdr[1024] __attribute__((aligned(16)));
    uint64_t check_code = (uint64_t) menu->load.rom_info.check_code;
    uint32_t crc1 = (uint32_t) (check_code >> 32);
    uint32_t crc2 = (uint32_t) (check_code & 0xFFFFFFFFULL);
    uint32_t sectors = 0, total = 0;
    char owner[256];

    sc64ss_shots_finish(menu->storage_prefix);   // （其中不残留上一款游戏的任何内容）

    path_t *dir = path_init(menu->storage_prefix, SC64SS_SHOTS_DIR);
    if (!directory_exists(path_get(dir)) && directory_create(path_get(dir))) {
        debugf("SC64SS: could not create %s (%d)\n", path_get(dir), errno);
    }
    path_t *old = path_clone(dir);                // 早期布局的文件（如果有）
    path_push(old, SC64SS_SHOTS_OLD_DIR);
    if (directory_exists(path_get(old))) {
        for (uint32_t i = 0; i < 8; i++) {
            char name[24];
            snprintf(name, sizeof(name), "shot-%lu.png", (unsigned long) i);
            path_t *f = path_clone(old);
            path_push(f, name);
            remove(path_get(f));
            path_free(f);
        }
        path_t *o = path_clone(old);
        path_push(o, "owner.txt");
        remove(path_get(o));
        path_free(o);
        remove(path_get(old));
    }
    path_free(old);

    path_t *stem = path_clone(menu->load.rom_path);
    path_ext_remove(stem);
    snprintf(owner, sizeof(owner), "%s", path_last_get(stem));
    path_free(stem);

    path_t *file = path_clone(dir);
    path_push(file, SC64SS_SHOTS_FILE);
    char *fp = path_get(file);
    int64_t have = file_exists(fp) ? file_get_size(fp) : 0;
    if (have >= (int64_t) SC64SS_SHOTS_SIZE_MIN) {
        memset(table, 0, sizeof(table));
        if (sc64ss_file_runs(fp, table, &total, (uint32_t) (have / 512))) {
            sectors = total;
        } else {
            remove(fp);
        }
    } else if (have > 0) {
        remove(fp);
    }
    for (uint32_t size = SC64SS_SHOTS_SIZE_MAX; !sectors && (size >= SC64SS_SHOTS_SIZE_MIN); size /= 2) {
        if (file_allocate(fp, size)) {            // 没有空间容纳这么大的文件
            remove(fp);
            continue;
        }
        memset(table, 0, sizeof(table));
        if (sc64ss_file_runs(fp, table, &total, size / 512)) {
            sectors = total;
        } else {
            remove(fp);                           // 片段过多，无法放入运行表：缩小文件
        }
    }
    if (sectors) {
        sc64ss_shot_header_init(hdr, crc1, crc2, sectors, owner);
        FILE *f = fopen(fp, "r+b");
        if (f) {
            if (fwrite(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
                sectors = 0;
            }
            fclose(f);
        } else {
            sectors = 0;
        }
    }
    if (sectors) {
        if (sc64ss_cd_stage) {                    // 卡带直连：写入暂存镜像
            memcpy(sc64ss_cd_stage + SC64SS_CD_OFF(SC64SS_CD_SHOT_TABLE_PI), table, sizeof(table));
            memcpy(sc64ss_cd_stage + SC64SS_CD_OFF(SC64SS_CD_SHOT_HDR_PI), hdr, sizeof(hdr));
        } else {
            data_cache_hit_writeback(table, sizeof(table));
            dma_write(table, SC64SS_SHOT_TABLE_PI, sizeof(table));
            data_cache_hit_writeback(hdr, sizeof(hdr));
            dma_write(hdr, SC64SS_SHOT_HDR_PI, sizeof(hdr));
        }
        cfg[43] = SC64SS_SHOT_HDR_SECTORS;        // hook_cfg.shot_fill
        cfg[44] = 0;                              // hook_cfg.shot_count
        debugf("SC64SS: screenshot file %s, %lu sectors\n", fp, (unsigned long) sectors);
    } else {
        debugf("SC64SS: no screenshot file (%d)\n", errno);
    }
    path_free(file);
    path_free(dir);
    return sectors;
}

// 将上一款游戏的截图从待处理文件移出，放入该游戏的文件夹
void sc64ss_shots_finish (const char *storage_prefix) {
    static uint32_t hdr[1024] __attribute__((aligned(16)));
    char owner[80];
    path_t *file = path_init((char *) storage_prefix, SC64SS_SHOTS_DIR);
    path_push(file, SC64SS_SHOTS_FILE);
    char *fp = path_get(file);
    FILE *f = fopen(fp, "r+b");
    if (!f) {
        path_free(file);
        return;
    }
    setbuf(f, NULL);
    if ((fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) || (hdr[0] != SC64SS_SD_MAGIC_SHOT) ||
        (hdr[3] == 0) || (hdr[3] > SC64SS_SHOT_ENTRIES_MAX)) {
        fclose(f);
        path_free(file);
        return;
    }
    uint32_t count = hdr[3];
    int64_t size = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : 0;
    snprintf(owner, sizeof(owner), "%.79s", (const char *) hdr + SC64SS_SHOTS_OWNER_OFF);
    for (char *p = owner; *p; p++) {
        if (strchr("\\/:*?\"<>|\r\n", *p)) {
            *p = '_';
        }
    }
    if (!owner[0]) {
        snprintf(owner, sizeof(owner), "unknown");
    }
    uint8_t *buf = malloc(32768);
    path_t *gdir = path_init((char *) storage_prefix, SC64SS_SHOTS_DIR);
    path_push(gdir, owner);
    if (!directory_exists(path_get(gdir))) {
        directory_create(path_get(gdir));
    }
    uint32_t seq = 0;
    for (uint32_t i = 0; (buf != NULL) && (i < count); i++) {
        uint32_t sector = hdr[8 + 2 * i], len = hdr[9 + 2 * i];
        char stamp[32] = "", fname[160];
        uint8_t ch[8];
        uint32_t off = 8;
        bool ok = false;
        if (!len || (sector < SC64SS_SHOT_HDR_SECTORS) || (((int64_t) sector * 512 + len) > size)) {
            continue;
        }
        if ((fseek(f, (long) sector * 512, SEEK_SET) != 0) || (fread(ch, 1, 8, f) != 8) ||
            (memcmp(ch, "\x89PNG\r\n\x1a\n", 8) != 0)) {
            continue;
        }
        for (int k = 0; k < 64; k++) {    // 直到 IEND 的各数据块：时间戳
            uint32_t clen;
            if (fread(ch, 1, 8, f) != 8) {
                break;
            }
            clen = ((uint32_t) ch[0] << 24) | ((uint32_t) ch[1] << 16) | ((uint32_t) ch[2] << 8) | ch[3];
            if ((off + 12 + clen) > len) {
                break;
            }
            off += 12 + clen;
            if ((memcmp(ch + 4, "tEXt", 4) == 0) && (clen < 64)) {
                char t[64];
                if (fread(t, 1, clen, f) != clen) {
                    break;
                }
                t[clen] = 0;
                if ((clen > 14) && (memcmp(t, "Creation Time", 14) == 0)) {
                    snprintf(stamp, sizeof(stamp), "%s", t + 14);
                }
                fseek(f, 4, SEEK_CUR);
            } else if (memcmp(ch + 4, "IEND", 4) == 0) {
                ok = true;
                break;
            } else {
                fseek(f, (long) (clen + 4), SEEK_CUR);
            }
        }
        if (!ok) {
            continue;
        }
        if (stamp[0]) {
            for (char *p = stamp; *p; p++) {
                if (*p == ':') {
                    *p = '-';
                }
            }
            snprintf(fname, sizeof(fname), "%s %s.png", owner, stamp);
        } else {
            snprintf(fname, sizeof(fname), "%s %04lu.png", owner, (unsigned long) ++seq);
        }
        path_t *dst = path_clone(gdir);
        path_push(dst, fname);
        for (uint32_t k = 2; file_exists(path_get(dst)) && (k < 100); k++) {   // 同一秒出现两次：添加后缀
            path_pop(dst);
            if (stamp[0]) {
                snprintf(fname, sizeof(fname), "%s %s (%lu).png", owner, stamp, (unsigned long) k);
            } else {
                snprintf(fname, sizeof(fname), "%s %04lu (%lu).png", owner, (unsigned long) seq, (unsigned long) k);
            }
            path_push(dst, fname);
        }
        FILE *o = fopen(path_get(dst), "wb");
        if (o) {
            uint32_t left = len;
            if (fseek(f, (long) sector * 512, SEEK_SET) != 0) {
                left = 0;
            }
            while (left) {
                uint32_t n = (left > 32768) ? 32768 : left;
                if ((fread(buf, 1, n, f) != n) || (fwrite(buf, 1, n, o) != n)) {
                    break;
                }
                left -= n;
            }
            fclose(o);
            debugf("SC64SS: screenshot %lu -> %s (%s)\n", (unsigned long) i, path_get(dst), left ? "short" : "ok");
        }
        path_free(dst);
    }
    free(buf);
    path_free(gdir);
    hdr[3] = 0;                                   // 再次清空文件
    hdr[5] = SC64SS_SHOT_HDR_SECTORS;
    memset(&hdr[8], 0, (SC64SS_SHOTS_OWNER_OFF / 4 - 8) * 4);
    if (fseek(f, 0, SEEK_SET) == 0) {
        fwrite(hdr, 1, sizeof(hdr), f);
    }
    fclose(f);
    path_free(file);
}

// SC64SS：新格式化的 Controller Pak 镜像（单 bank），其布局与
// libdragon 的 cpakfs_format 写入真实镜像的方式一致：ID 块位于 0x20/0x60/0x80/0xC0
// （序列号、设备 ID 1、单 bank、两个校验和），FAT 位于 0x100，备份位于
// 0x200（五个保留页，其余空闲，条目 0 中有一个校验和字节），空的
// 便签表位于 0x300。
void sc64ss_pak_format (uint8_t *img, uint32_t crc1, uint32_t crc2) {
    uint8_t id[32];
    uint32_t seed = crc1 ^ (crc2 * 2654435761u) ^ (uint32_t) get_ticks();
    uint32_t sum = 0;
    memset(img, 0, SC64SS_VPAK_LEN);
    memset(id, 0, sizeof(id));
    for (int i = 0; i < 16; i++) {
        seed = seed * 1103515245u + 12345u;
        id[i] = (uint8_t) (seed >> 24);
    }
    memcpy(id + 16, "SC64SS", 6);
    id[24] = 0x00; id[25] = 0x01;      // 设备 ID
    id[26] = 0x01; id[27] = 0x00;      // 单 bank
    for (int i = 0; i < 28; i += 2) {
        sum += (uint32_t) ((id[i] << 8) | id[i + 1]);
    }
    sum &= 0xFFFF;
    id[28] = (uint8_t) (sum >> 8); id[29] = (uint8_t) sum;
    sum = (0xFFF2 - sum) & 0xFFFF;
    id[30] = (uint8_t) (sum >> 8); id[31] = (uint8_t) sum;
    memcpy(img + 0x20, id, 32);
    memcpy(img + 0x60, id, 32);
    memcpy(img + 0x80, id, 32);
    memcpy(img + 0xC0, id, 32);
    uint8_t *fat = img + 0x100;
    uint32_t chk = 0;
    for (int i = 5; i < 128; i++) {
        fat[2 * i] = 0;
        fat[2 * i + 1] = 3;
    }
    for (int i = 1; i < 128; i++) {
        chk += fat[2 * i] + fat[2 * i + 1];
    }
    fat[0] = 0;
    fat[1] = (uint8_t) chk;
    memcpy(img + 0x200, fat, 256);
}

// SC64SS：32 字节块的配件数据 CRC（多项式 0x85），与控制器
// 应答的一致；借用模式服务器以该块的字节和来自卡带表的这个
// 字来应答读取（hook/monitor.S 的 mp_read），其写入路径维护该表
static uint8_t sc64ss_pak_data_crc (const uint8_t *d) {
    uint32_t crc = 0;
    for (int i = 0; i < 32; i++) {
        uint32_t x = crc ^ d[i];
        crc = 0;
        if (x & 0x80) crc ^= 0x89;
        if (x & 0x40) crc ^= 0x86;
        if (x & 0x20) crc ^= 0x43;
        if (x & 0x10) crc ^= 0xE3;
        if (x & 0x08) crc ^= 0xB3;
        if (x & 0x04) crc ^= 0x9B;
        if (x & 0x02) crc ^= 0x8F;
        if (x & 0x01) crc ^= 0x85;
    }
    return (uint8_t) (crc & 0xFF);
}

// SC64SS：游戏的虚拟 Controller Pak：sd:/savestates/paks/<checkcode>.pak（32 KiB，
// 菜单的 Controller Pak 工具可读取的普通 pak 镜像），以已格式化状态创建，加载
// 到卡带内存的 SC64SS_VPAK_PI，其后紧跟其运行表。true = hook 可以
// 启用该 pak（cfg 的 spare 第 2 位）。
static bool sc64ss_prepare_pak (menu_t *menu) {
    static uint8_t img[SC64SS_VPAK_LEN] __attribute__((aligned(16)));
    static uint32_t table[4 + 3 * SC64SS_SD_RUNS_MAX] __attribute__((aligned(16)));
    uint64_t check_code = (uint64_t) menu->load.rom_info.check_code;
    uint32_t crc1 = (uint32_t) (check_code >> 32);
    uint32_t crc2 = (uint32_t) (check_code & 0xFFFFFFFFULL);
    uint32_t total = 0;
    bool ok = false;
    char name[48];
    path_t *dir = path_init(menu->storage_prefix, "/savestates");
    if (!directory_exists(path_get(dir))) {
        directory_create(path_get(dir));
    }
    path_push(dir, "paks");
    if (!directory_exists(path_get(dir))) {
        directory_create(path_get(dir));
    }
    snprintf(name, sizeof(name), "%08lX%08lX.pak", (unsigned long) crc1, (unsigned long) crc2);
    path_t *file = path_clone(dir);
    path_push(file, name);
    char *fp = path_get(file);
    FILE *f = fopen(fp, "rb");
    bool foreign = false;
    if (f) {
        long size = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1L;
        rewind(f);
        if ((size != 0) && (size != (long) SC64SS_VPAK_LEN)) {
            // 不是普通的单 bank 镜像，而是手动复制到这里的文件：绝不被覆盖（
            // 启动会在执行到此前拒绝）；空文件（创建时断电所致）会重新创建
            foreign = true;
        } else {
            size_t got = fread(img, 1, SC64SS_VPAK_LEN, f);
            ok = (got == SC64SS_VPAK_LEN);
        }
        fclose(f);
    }
    if (!ok && !foreign) {
        sc64ss_pak_format(img, crc1, crc2);
        f = fopen(fp, "wb");
        if (f) {
            ok = (fwrite(img, 1, SC64SS_VPAK_LEN, f) == SC64SS_VPAK_LEN);
            fclose(f);
        }
        debugf("SC64SS: pak file %s %s\n", fp, ok ? "created" : "NOT created");
    }
    if (ok) {
        sc64ss_vpak_label_store(fp, path_last_get(menu->load.rom_path));   // 用于 pak 视图的游戏名称
        memset(table, 0, sizeof(table));
        ok = sc64ss_state_file_runs(fp, table, &total, SC64SS_VPAK_LEN / 512);
        if (ok && (total >= SC64SS_VPAK_LEN / 512)) {
            data_cache_hit_writeback(img, sizeof(img));
            dma_write(img, SC64SS_VPAK_PI, sizeof(img));
            data_cache_hit_writeback(table, sizeof(table));
            dma_write(table, SC64SS_VPAK_PI + SC64SS_VPAK_LEN, sizeof(table));
            // 各块 CRC，每块一个字，供借用模式服务器的读取使用
            static uint32_t crcs[SC64SS_VPAK_LEN / 32] __attribute__((aligned(16)));
            for (uint32_t b = 0; b < SC64SS_VPAK_LEN / 32; b++) {
                crcs[b] = sc64ss_pak_data_crc(img + b * 32);
            }
            data_cache_hit_writeback(crcs, sizeof(crcs));
            dma_write(crcs, SC64SS_VPAK_CRC_PI, sizeof(crcs));
            // 借用模式：pak 的控制块以干净状态开始（'VPK1'，状态 0：
            // hook 在服务借用中安装游戏的处理程序补丁，监视器的
            // 服务器在此保留其脏标记和 bank 字节）
            static uint32_t ctl[16] __attribute__((aligned(16)));
            memset(ctl, 0, sizeof(ctl));
            ctl[0] = 0x56504B31UL;
            // +0x38 实时字（hook.c 的 PAK_LIVE_*）：该端口的通道，表示已插入；
            // 面板会在游戏中修改它
            ctl[14] = (uint32_t) ((menu->load.rom_info.settings.vpak_port - 1) & 3) | 0x10;
            data_cache_hit_writeback(ctl, sizeof(ctl));
            dma_write(ctl, SC64SS_VPAK_CTL_PI, sizeof(ctl));
            debugf("SC64SS: virtual pak loaded from %s\n", fp);
        } else {
            debugf("SC64SS: no run table for %s\n", fp);
            ok = false;
        }
    }
    path_free(file);
    path_free(dir);
    return ok;
}

// SC64SS：卡上此游戏虚拟 pak 文件的大小，无文件时为 -1，以及其
// 名称（<checkcode>.pak），用于消息显示
static long sc64ss_pak_file_size (menu_t *menu, char *name, size_t name_len) {
    uint64_t check_code = (uint64_t) menu->load.rom_info.check_code;
    snprintf(name, name_len, "%08lX%08lX.pak", (unsigned long) (check_code >> 32), (unsigned long) (check_code & 0xFFFFFFFFULL));
    path_t *file = path_init(menu->storage_prefix, "/savestates/paks");
    path_push(file, name);
    long size = -1L;
    FILE *f = fopen(path_get(file), "rb");
    if (f) {
        size = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1L;
        fclose(f);
    }
    path_free(file);
    return size;
}
static char vpak_file_text[320];

static bool show_extra_info_message = false;
static bool show_advanced_info_message = false;
static bool show_expansion_pak_warning = false;
static bool show_shadow_cpak_warning = false;
static bool launch_without_shadow_cpak = false;
static bool boot_without_cheats = false;
static bool show_autoload_message = false;          // SC64SS：“Set ROM to autoload”之后的框
static component_boxart_t *boxart;
static char *rom_filename = NULL;

static int16_t current_metadata_image_index = 0;
static const file_image_type_t metadata_image_filename_cache[] = {
    IMAGE_BOXART_FRONT,
    IMAGE_BOXART_BACK,
    IMAGE_BOXART_LEFT,
    IMAGE_BOXART_RIGHT,
    IMAGE_BOXART_TOP,
    IMAGE_BOXART_BOTTOM,
    IMAGE_GAMEPAK_FRONT,
    IMAGE_GAMEPAK_BACK
};
static const uint16_t metadata_image_filename_cache_length = sizeof(metadata_image_filename_cache) / sizeof(metadata_image_filename_cache[0]);
static bool metadata_image_available[sizeof(metadata_image_filename_cache) / sizeof(metadata_image_filename_cache[0])] = {false};
static bool metadata_images_scanned = false;

static void scan_metadata_images(menu_t *menu) {
    if (metadata_images_scanned) {
        return;
    }

    path_t *path = path_init(menu->storage_prefix, "menu/metadata"); // 应为 METADATA_BASE_DIRECTORY
    char game_code_path[50];

    if (menu->load.rom_info.game_code[1] == 'E' && menu->load.rom_info.game_code[2] == 'D') {
        // 这里使用的是自制 ROM ID，因此改用标题作为文件名。
        // 创建标题的以空字符结尾的副本，以便安全地进行字符串操作
        char safe_title[21];  // 20 个字符 + 空终止符
        memcpy(safe_title, menu->load.rom_info.title, 20);
        safe_title[20] = '\0';
        
        snprintf(game_code_path, sizeof(game_code_path), "homebrew/%s", safe_title); // 应为 HOMEBREW_ID_SUBDIRECTORY
        path_push(path, game_code_path);
    }
    else {
        snprintf(game_code_path, sizeof(game_code_path), "%c/%c/%c/%c",
            menu->load.rom_info.game_code[0],
            menu->load.rom_info.game_code[1],
            menu->load.rom_info.game_code[2],
            menu->load.rom_info.game_code[3]);
        path_push(path, game_code_path);

        if (!directory_exists(path_get(path))) { // 允许封面图不指定区域代码。
            path_pop(path);
        }
    }

    bool dir_exists = directory_exists(path_get(path));

    if (dir_exists) {
        // 文件名数组与 metadata_image_filename_cache 的顺序一致，以便按索引访问
        // 注意：此映射也存在于 boxart.c 中，但在这里重复一份
        // 以便高效扫描，而无需调用组件层
        char *filenames[] = {
            "boxart_front.png",
            "boxart_back.png",
            "boxart_left.png",
            "boxart_right.png",
            "boxart_top.png",
            "boxart_bottom.png",
            "gamepak_front.png",
            "gamepak_back.png"
        };

        for (uint16_t i = 0; i < metadata_image_filename_cache_length; i++) {
            path_push(path, filenames[i]);
            metadata_image_available[i] = file_exists(path_get(path));
            path_pop(path);
        }
    } else {
        // 目录不存在，将所有图像标记为不可用
        for (uint16_t i = 0; i < metadata_image_filename_cache_length; i++) {
            metadata_image_available[i] = false;
        }
    }

    debugf("Metadata: Scanned metadata for ROM ID %s. \n", game_code_path);

    path_free(path);
    metadata_images_scanned = true;
}

static const char *format_rom_description(menu_t *menu) {
    const char *rom_description = NULL;

    if (menu->load.rom_info.meta.short_description != NULL && strlen(menu->load.rom_info.meta.short_description) > 0) {
        rom_description = menu->load.rom_info.meta.short_description;
    }

    return rom_description ? rom_description : "暂无描述信息。";
}

static char *convert_error_message (rom_err_t err) {
    switch (err) {
        case ROM_ERR_LOAD_IO: return "加载 ROM 信息或配置时发生 I/O 错误";
        case ROM_ERR_SAVE_IO: return "保存 ROM 配置时发生 I/O 错误";
        case ROM_ERR_NO_FILE: return "无法打开 ROM 文件";
        default: return "未知的 ROM 加载错误";
    }
}

static const char *format_rom_endianness (rom_endianness_t endianness) {
    switch (endianness) {
        case ENDIANNESS_BIG: return "大端序（默认）";
        case ENDIANNESS_LITTLE: return "小端序（不支持）";
        case ENDIANNESS_BYTE_SWAP: return "字节交换";
        default: return "未知";
    }
}

static const char *format_rom_media_type (rom_category_type_t media_type) {
    switch (media_type) {
        case N64_CART: return "卡带";
        case N64_DISK: return "磁盘";
        case N64_CART_EXPANDABLE: return "卡带（可扩展）";
        case N64_DISK_EXPANDABLE: return "磁盘（可扩展）";
        case N64_ALECK64: return "Aleck64";
        default: return "未知";
    }
}

static const char *format_rom_destination_market (rom_destination_type_t market_type) {
    // TODO: 这些都只是假设，如有需要应予以纠正。
    // From http://n64devkit.square7.ch/info/submission/pal/01-01.html
    switch (market_type) {
        case MARKET_JAPANESE_MULTI: return "日文 & 英文"; // 1080 单板滑雪 日版
        case MARKET_BRAZILIAN: return "巴西（葡萄牙文）";
        case MARKET_CHINESE: return "中文";
        case MARKET_GERMAN: return "德文";
        case MARKET_NORTH_AMERICA: return "美式英文";
        case MARKET_FRENCH: return "法文";
        case MARKET_DUTCH: return "荷兰文";
        case MARKET_ITALIAN: return "意大利文";
        case MARKET_JAPANESE: return "日文";
        case MARKET_KOREAN: return "韩文";
        case MARKET_CANADIAN: return "加拿大（英文 & 法文）";
        case MARKET_SPANISH: return "西班牙文";
        case MARKET_AUSTRALIAN: return "澳洲（英文）";
        case MARKET_SCANDINAVIAN: return "斯堪的纳维亚";
        case MARKET_GATEWAY64_NTSC: return "LodgeNet / Gateway（NTSC）";
        case MARKET_GATEWAY64_PAL: return "LodgeNet / Gateway（PAL）";
        case MARKET_EUROPEAN_BASIC: return "PAL（含英文）"; // 主要为欧版，但也用于部分澳大利亚 ROM
        case MARKET_OTHER_X: return "区域（非特定）"; // FIXME: 澳大利亚版 HSV Racing ROM 和亚洲版 Top Gear Rally 也使用它，因此不只是欧版
        case MARKET_OTHER_Y: return "欧洲（非特定）";
        case MARKET_OTHER_Z: return "区域（未知）";
        default: return "未知";
    }
}

static const char *format_rom_save_type (rom_save_type_t save_type, bool supports_cpak) {
    switch (save_type) {
        case SAVE_TYPE_NONE: return supports_cpak ? "手柄记忆卡" : "无";
        case SAVE_TYPE_EEPROM_4KBIT: return supports_cpak ?   "EEPROM 4kbit | 手柄记忆卡" : "EEPROM 4kbit";
        case SAVE_TYPE_EEPROM_16KBIT: return supports_cpak ?  "EEPROM 16kbit | 手柄记忆卡" : "EEPROM 16kbit";
        case SAVE_TYPE_SRAM_256KBIT: return supports_cpak ?   "SRAM 256kbit | 手柄记忆卡" : "SRAM 256kbit";
        case SAVE_TYPE_SRAM_BANKED: return supports_cpak ?    "SRAM 768kbit / 3 Bank | 手柄记忆卡" : "SRAM 768kbit / 3 Bank";
        case SAVE_TYPE_SRAM_1MBIT: return supports_cpak ?     "SRAM 1Mbit | 手柄记忆卡" : "SRAM 1Mbit";
        case SAVE_TYPE_FLASHRAM_1MBIT: return supports_cpak ? "FlashRAM 1Mbit | 手柄记忆卡" : "FlashRAM 1Mbit";
        case SAVE_TYPE_FLASHRAM_PKST2: return supports_cpak ? "FlashRAM（口袋妖怪竞技场2）| 手柄记忆卡" : "FlashRAM（口袋妖怪竞技场2）";
        default: return "未知";
    }
}

static const char *format_rom_tv_type (rom_tv_type_t tv_type) {
    switch (tv_type) {
        case ROM_TV_TYPE_PAL: return "PAL";
        case ROM_TV_TYPE_NTSC: return "NTSC";
        case ROM_TV_TYPE_MPAL: return "MPAL";
        default: return "未知";
    }
}

static const char *format_rom_expansion_pak_info (rom_expansion_pak_t expansion_pak_info) {
    switch (expansion_pak_info) {
        case EXPANSION_PAK_REQUIRED: return "必须";
        case EXPANSION_PAK_RECOMMENDED: return "推荐";
        case EXPANSION_PAK_FAULTY: return "可能需要 ROM 补丁";
        default: return "不需要";
    }
}

static const char *format_rom_pak_feature_info (bool pak_feature_info) {
    if (pak_feature_info) {
        return "支持";
    } else {
        return "不使用";
    }
}

static const char *format_cic_type (rom_cic_type_t cic_type) {
    switch (cic_type) {
        case ROM_CIC_TYPE_5101: return "5101";
        case ROM_CIC_TYPE_5167: return "5167";
        case ROM_CIC_TYPE_6101: return "6101";
        case ROM_CIC_TYPE_7102: return "7102";
        case ROM_CIC_TYPE_x102: return "6102 / 7101";
        case ROM_CIC_TYPE_x103: return "6103 / 7103";
        case ROM_CIC_TYPE_x105: return "6105 / 7105";
        case ROM_CIC_TYPE_x106: return "6106 / 7106";
        case ROM_CIC_TYPE_8301: return "8301";
        case ROM_CIC_TYPE_8302: return "8302";
        case ROM_CIC_TYPE_8303: return "8303";
        case ROM_CIC_TYPE_8401: return "8401";
        case ROM_CIC_TYPE_8501: return "8501";
        default: return "未知";
    }
}

static const char *format_age_rating (uint32_t age_rating) {
    if (age_rating >= 18) {
        return "仅限成人";
    }
    else if (age_rating >= 17) {
        return "成熟";
    }
    else if (age_rating >= 13) {
        return "青少年";
    }
    else if (age_rating >= 10) {
        return "10 岁以上";
    }
    else if (age_rating > 0) {
        return "全年龄";
    }
    else if (age_rating == 0) {
        return "无";
    }
    else {
        return "未知";
    }
}

static inline const char *format_boolean_type (bool bool_value) {
    return bool_value ? "开启" : "关闭";
}

// 默认选择辅助函数的前向声明（定义位于上下文菜单结构体之后）
static int get_rom_cic_override_current_selection (menu_t *menu);
static int get_rom_save_override_current_selection (menu_t *menu);
static int get_rom_tv_override_current_selection (menu_t *menu);
static int get_rom_cheat_override_current_selection (menu_t *menu);
static int get_rom_savestate_current_selection (menu_t *menu);
static int get_rom_vpak_current_selection (menu_t *menu);
static int get_rom_slowmotion_current_selection (menu_t *menu);
#ifdef FEATURE_PATCHER_GUI_ENABLED
static int get_rom_patch_override_current_selection (menu_t *menu);
#endif

static void set_cic_type (menu_t *menu, void *arg) {
    rom_cic_type_t cic_type = (rom_cic_type_t) (arg);
    rom_err_t err = rom_config_override_cic_type(menu->load.rom_path, &menu->load.rom_info, cic_type);
    if (err != ROM_OK) {
        menu_show_error(menu, convert_error_message(err));
    }
    menu->browser.reload = true;
}

static void set_save_type (menu_t *menu, void *arg) {
    rom_save_type_t save_type = (rom_save_type_t) (arg);
    rom_err_t err = rom_config_override_save_type(menu->load.rom_path, &menu->load.rom_info, save_type);
    if (err != ROM_OK) {
        menu_show_error(menu, convert_error_message(err));
    }
    menu->browser.reload = true;
}

static void set_tv_type (menu_t *menu, void *arg) {
    rom_tv_type_t tv_type = (rom_tv_type_t) (arg);
    rom_err_t err = rom_config_override_tv_type(menu->load.rom_path, &menu->load.rom_info, tv_type);
    if (err != ROM_OK) {
        menu_show_error(menu, convert_error_message(err));
    }
    menu->browser.reload = true;
}
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
static void set_autoload_type (menu_t *menu, void *arg) {
    // SC64SS：此界面显示的 ROM，无论界面是从何处打开的。仅当从浏览器打开时，
    // 浏览器的文件夹和高亮条目才是该 ROM；从历史记录或收藏夹打开时，
    // 它们可能是任何其他文件。路径先根据存储前缀重建：
    // bookkeeping 使用 path_create() 加载路径，其根为字符串开头，
    // 因此对根文件夹中的 ROM 调用 path_pop() 会
    // 留下 "sd:"。
    path_t *rom = path_init(menu->storage_prefix, strip_fs_prefix(path_get(menu->load.rom_path)));
    free(menu->settings.rom_autoload_filename);
    menu->settings.rom_autoload_filename = strdup(path_last_get(rom));
    path_pop(rom);
    free(menu->settings.rom_autoload_path);
    menu->settings.rom_autoload_path = strdup(strip_fs_prefix(path_get(rom)));
    path_free(rom);
    menu->settings.rom_autoload_enabled = true;
    settings_save(&menu->settings);
    menu->browser.reload = true;
    show_autoload_message = true;   // SC64SS：明确说明，界面没有其他迹象表明这一点
}
#endif

static void set_cheat_option(menu_t *menu, void *arg) {
    debugf("Load Rom: setting cheat option to %d\n", (int)arg);
    if (!is_memory_expanded()) {
        // 如果未安装扩展 pak，则无法使用金手指，强制将其关闭（以防万一）。
        rom_config_setting_set_cheats(menu->load.rom_path, &menu->load.rom_info, false);
        menu_show_error(menu, "Datel 金手指需要 Expansion Pak");
        menu->browser.reload = true;
    }
    else {
        bool enabled = (bool)arg;
        rom_config_setting_set_cheats(menu->load.rom_path, &menu->load.rom_info, enabled);
        if (enabled && !cheats_loaded_for_rom_path(menu->load.rom_path)) {
            // Load the cheat list right away so it's ready to apply without requiring a
            // separate Datel Code Editor visit first. Skipped if the user already applied
            // (possibly unsaved) changes via the editor for this exact ROM, so enabling
            // the setting afterwards doesn't discard them.
            load_cheats_for_rom_path(menu->load.rom_path);
        }
        menu->browser.reload = true;
    }
}

// SC64SS：存档状态需要扩展 pak（hook 位于其顶部 64 KiB）并且
// 需要在 ROM 之上的卡带 SDRAM 中至少有一个槽的空间。
static void set_savestate_option (menu_t *menu, void *arg) {
    bool enabled = (bool)arg;
    if (enabled && !is_memory_expanded()) {
        rom_config_setting_set_savestates(menu->load.rom_path, &menu->load.rom_info, false);
        menu_show_error(menu, "存档状态需要 Expansion Pak");
        menu->browser.reload = true;
        return;
    }
    if (enabled) {
        uint32_t slots[SC64SS_SLOTS_MAX];
        int64_t rom_size = file_get_size(path_get(menu->load.rom_path));
        if (!sc64ss_card_direct_rom(menu, rom_size) &&
            (sc64ss_slot_table(rom_size, slots, SC64SS_STATE_SLOT_LEN_B, menu->load.rom_info.libdragon) == 0)) {
            rom_config_setting_set_savestates(menu->load.rom_path, &menu->load.rom_info, false);
            menu_show_error(menu, "没有空间保存存档状态：\nROM 已占满卡带内存");
            menu->browser.reload = true;
            return;
        }
    }
    rom_config_setting_set_savestates(menu->load.rom_path, &menu->load.rom_info, enabled);
    menu->browser.reload = true;
}

// SC64SS：虚拟 Controller Pak 使用与存档状态相同的引擎（在
// 借用模式下，监视器从卡带提供它）。该选项决定它启动时所处的端口
// （1..4：游戏启动时该端口必须有控制器，因为游戏只会与
// 启动时发现的端口通信）或关闭；面板的 Game 页面可以在游戏运行时将其移除
// 并放入任意端口。
// SC64SS：某一端口（1..4）中的真实 Controller Pak，以手柄子系统本帧所见为准。
// 该端口中的虚拟 pak 会先应答游戏，而游戏的写入也会落到真实
// pak 中：因此该端口会被拒绝，在端口列表和启动时均如此。
static bool vpak_port_holds_pak (int port) {
    joypad_port_t p = (joypad_port_t) (port - 1);
    return (port >= 1) && (port <= 4) && joypad_is_connected(p) && (joypad_get_accessory_type(p) == JOYPAD_ACCESSORY_TYPE_CONTROLLER_PAK);
}
static char vpak_conflict_text[224];

static void set_vpak_option (menu_t *menu, void *arg) {
    int port = (int) (uintptr_t) arg;
    bool enabled = (port != 0);
    if (enabled && !is_memory_expanded()) {
        rom_config_setting_set_vpak(menu->load.rom_path, &menu->load.rom_info, false);
        menu_show_error(menu, "虚拟手柄记忆卡需要 Expansion Pak");
        menu->browser.reload = true;
        return;
    }
    if (enabled && vpak_port_holds_pak(port)) {
        snprintf(vpak_conflict_text, sizeof(vpak_conflict_text),
                 "端口 %d 中插有手柄记忆卡。游戏的写入数据会同时写入该卡和虚拟记忆卡。\n请将其拔出以使用此端口，或选择其他端口。", port);
        menu_show_error(menu, vpak_conflict_text);
        menu->browser.reload = true;
        return;
    }
    rom_config_setting_set_vpak(menu->load.rom_path, &menu->load.rom_info, enabled);
    if (enabled) {
        rom_config_setting_set_vpak_port(menu->load.rom_path, &menu->load.rom_info, port);
    }
    menu->browser.reload = true;
}

// SC64SS：ROM 信息文本中的虚拟 pak："Off" 或它起始所在的端口
static const char *format_vpak_info (rom_info_t *rom_info) {
    static char text[12];
    if (!rom_info->settings.vpak_enabled) {
        return "关闭";
    }
    snprintf(text, sizeof(text), "端口 %d", rom_info->settings.vpak_port);
    return text;
}

// SC64SS：慢动作（面板的 Game 页面：1/2、1/4、1/8、逐帧，声音
// 同步放慢）需要例程常驻于 RAM 顶部，以便在帧间暂停
// 游戏；卡带侧的引擎无法做到。该选项决定布局：
// 开 = 常驻 hook（hook_borrowed=0），关 = 借用引擎（默认）。
// 槽和文件在两种布局下使用同一种格式，因此切换不会丢失状态；开启时保存的状态
// 会保存例程下方的 RAM（7.75 MiB），两种方式均可加载。使用全部
// 扩展 pak 的游戏（Donkey Kong 64、Perfect Dark、Indiana Jones、Rush
// 2049）在开启时永远无法启动，因为例程位于 RAM 顶部的位置属于它们，
// 且 Resident Evil 2 的过场动画会将数据保存在那里（曾导致主机死机）：
// 对这些游戏会拒绝该选项，启动时无论旧 ini 怎么写，
// 都会为它们保留借用引擎。
static bool sc64ss_full_ram_title (const rom_info_t *rom_info) {
    static const char codes[][3] = {
        { 'N', 'P', 'D' },      // 完美黑暗
        { 'N', 'D', 'O' },      // 大金刚 64
        { 'N', 'I', 'J' },      // 印第安纳琼斯与恶魔机器
        { 'N', 'R', 'U' },      // 旧金山狂飙 2049
        { 'N', '3', 'T' },      // 托尼霍克职业滑板 3（其高分辨率模式）
        { 'N', 'R', 'E' },      // 生化危机 2（其过场动画）
    };
    for (uint32_t k = 0; k < sizeof(codes) / sizeof(codes[0]); k++) {
        if (memcmp(rom_info->game_code, codes[k], 3) == 0) {
            return true;
        }
    }
    return false;
}

// Pokemon Stadium 2 清除常驻 hook 所在的低页内存，只能使用借用引擎。
static bool sc64ss_lp_alt_title (const rom_info_t *rom_info) {
    return memcmp(rom_info->game_code, "NP3", 3) == 0;
}

static void set_slowmotion_option (menu_t *menu, void *arg) {
    bool enabled = (bool)arg;
    if (enabled && !is_memory_expanded()) {
        rom_config_setting_set_hook_borrowed(menu->load.rom_path, &menu->load.rom_info, true);
        menu_show_error(menu, "慢动作需要 Expansion Pak。");
        menu->browser.reload = true;
        return;
    }
    if (enabled && sc64ss_full_ram_title(&menu->load.rom_info)) {
        rom_config_setting_set_hook_borrowed(menu->load.rom_path, &menu->load.rom_info, true);
        menu_show_error(menu, "此游戏占用全部扩展内存，无法启用慢动作。");
        menu->browser.reload = true;
        return;
    }
    if (enabled && sc64ss_lp_alt_title(&menu->load.rom_info)) {
        rom_config_setting_set_hook_borrowed(menu->load.rom_path, &menu->load.rom_info, true);
        menu_show_error(menu, "此游戏启动时会清除 hook 驻留区，只能使用借用引擎。");
        menu->browser.reload = true;
        return;
    }
    rom_config_setting_set_hook_borrowed(menu->load.rom_path, &menu->load.rom_info, !enabled);
    menu->browser.reload = true;
}

// SC64SS：此 ROM 自身的快捷键及其截图键
// SC64SS：从选项菜单打开的页面在返回时会带回菜单，并回到
// 打开它时所在的行
static bool options_reopen = false;
static int options_last_row = 0;

static void open_hotkeys (menu_t *menu, void *arg) {
    options_reopen = true;
    (void)arg;
    menu->hotkeys_for_rom = true;
    menu->next_mode = MENU_MODE_HOTKEYS;
}

// SC64SS：此游戏的虚拟 pak 与真实 Controller Pak 并列，支持双向复制
static void open_vpak_copy (menu_t *menu, void *arg) {
    options_reopen = true;
    (void)arg;
    menu->vpak_view.check_code = menu->load.rom_info.check_code;
    menu->vpak_view.from_rom = true;
    menu->next_mode = MENU_MODE_VIRTUAL_PAK;
}

// SC64SS：启动时交给例程的按键：若 ROM 自身的设置可解析为
// 按键则使用它，否则使用菜单设置，再否则使用内置按键
static uint16_t sc64ss_key_effective (const char *rom_text, const char *menu_text, const char *builtin) {
    uint16_t m = sc64ss_keys_parse(rom_text);
    if (!m) {
        m = sc64ss_keys_parse(menu_text);
    }
    if (!m) {
        m = sc64ss_keys_parse(builtin);
    }
    return m;
}

// SC64SS：当游戏自身的快捷键文本有效时使用它（设置时间不早于菜单对所有游戏最近一次设置
// 该快捷键的时间），否则为空；k = 0 保存、1 加载、2 面板、3 逐帧步进、4 截图
static const char *sc64ss_rom_key (menu_t *menu, int k) {
    const char *t;
    int menu_set;
    switch (k) {
        case 0: t = menu->load.rom_info.settings.hotkey_save; menu_set = menu->settings.ss_key_set_save; break;
        case 1: t = menu->load.rom_info.settings.hotkey_load; menu_set = menu->settings.ss_key_set_load; break;
        case 2: t = menu->load.rom_info.settings.hotkey_panel; menu_set = menu->settings.ss_key_set_panel; break;
        case 3: t = menu->load.rom_info.settings.hotkey_step; menu_set = menu->settings.ss_key_set_step; break;
        default: t = menu->load.rom_info.settings.screenshot_button; menu_set = menu->settings.ss_key_set_shot; break;
    }
    return sc64ss_key_own(t, menu->load.rom_info.settings.hotkey_set[k], menu_set) ? t : "";
}

static void open_datel_code_editor (menu_t *menu, void *arg) {
    (void)arg;

    if (!is_memory_expanded()) {
        rom_config_setting_set_cheats(menu->load.rom_path, &menu->load.rom_info, false);
        menu_show_error(menu, "Datel 金手指需要 Expansion Pak");
        menu->browser.reload = true;
        return;
    }

    menu->next_mode = MENU_MODE_DATEL_CODE_EDITOR;
}

static void set_clear_rdram_option(menu_t *menu, void *arg) {
    bool enabled = (bool)arg;
    rom_config_setting_set_clear_rdram(menu->load.rom_path, &menu->load.rom_info, enabled);
    menu->browser.reload = true;
}

static void add_favorite (menu_t *menu, void *arg) {
    // SC64SS：新收藏项会放到列表末尾，列表容量为 FAVORITES_COUNT
    if (bookkeeping_favorite_add(&menu->bookkeeping, menu->load.rom_path, NULL, BOOKKEEPING_TYPE_ROM) == BOOKKEEPING_FAVORITE_FULL) {
        menu_show_error(menu, "收藏夹已满：请先移除一项");
    }
}

static void iterate_metadata_image(menu_t *menu, int direction) {
    scan_metadata_images(menu);
    bool low_memory_mode = !is_memory_expanded();
    int16_t previous_metadata_image_index = current_metadata_image_index;

    // 根据方向切换到下一个/上一个可用图像（1 = 下一个，-1 = 上一个）
    int16_t start_metadata_image_index = current_metadata_image_index;
    int16_t new_metadata_image_index = (current_metadata_image_index + direction + metadata_image_filename_cache_length) % metadata_image_filename_cache_length;

    // 从缓存的列表中查找下一个可用图像
    while (new_metadata_image_index != start_metadata_image_index) {
        if (metadata_image_available[new_metadata_image_index]) {
            if (low_memory_mode && boxart != NULL) {
                // 在使用 Jumper Pak 时，避免同时持有新旧封面纹理。
                ui_components_boxart_free(boxart);
                boxart = NULL;
            }

            // 如果 PNG 解码器正忙，ui_components_boxart_init 返回 NULL
            component_boxart_t *new_boxart = ui_components_boxart_init(
                menu->storage_prefix,
                menu->load.rom_info.game_code,
                menu->load.rom_info.title,
                metadata_image_filename_cache[new_metadata_image_index]
            );

            if (new_boxart != NULL) {
                // 仅在新分配成功后才释放旧封面
                if (!low_memory_mode) {
                    ui_components_boxart_free(boxart);
                }
                boxart = new_boxart;
                current_metadata_image_index = new_metadata_image_index;
                sound_play_effect(SFX_SETTING);
                break;
            } else if (low_memory_mode) {
                // 低内存交换失败后尽力恢复先前的图像。
                if (metadata_image_available[previous_metadata_image_index]) {
                    boxart = ui_components_boxart_init(
                        menu->storage_prefix,
                        menu->load.rom_info.game_code,
                        menu->load.rom_info.title,
                        metadata_image_filename_cache[previous_metadata_image_index]
                    );
                }
                if (boxart == NULL) {
                    menu_show_error(menu, "切换封面图片失败");
                }
                break;
            }
        }
        new_metadata_image_index = (new_metadata_image_index + direction + metadata_image_filename_cache_length) % metadata_image_filename_cache_length;
    }
}

static component_context_menu_t set_cic_type_context_menu = {
    .get_default_selection = get_rom_cic_override_current_selection,
    .list = {
    {.text = "自动", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_AUTOMATIC), .stay = true },
    {.text = "CIC-6101", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_6101), .stay = true },
    {.text = "CIC-7102", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_7102), .stay = true },
    {.text = "CIC-6102 / CIC-7101", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_x102), .stay = true },
    {.text = "CIC-6103 / CIC-7103", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_x103), .stay = true },
    {.text = "CIC-6105 / CIC-7105", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_x105), .stay = true },
    {.text = "CIC-6106 / CIC-7106", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_x106), .stay = true },
    {.text = "Aleck64 CIC-5101", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_5101), .stay = true },
    {.text = "64DD ROM 转换 CIC-5167", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_5167), .stay = true },
    {.text = "NDDJ0 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8301), .stay = true },
    {.text = "NDDJ1 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8302), .stay = true },
    {.text = "NDDJ2 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8303), .stay = true },
    {.text = "NDXJ0 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8401), .stay = true },
    {.text = "NDDE0 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8501), .stay = true },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_save_type_context_menu = {
    .get_default_selection = get_rom_save_override_current_selection,
    .list = {
    { .text = "自动", .action = set_save_type, .arg = (void *) (SAVE_TYPE_AUTOMATIC), .stay = true },
    { .text = "无", .action = set_save_type, .arg = (void *) (SAVE_TYPE_NONE), .stay = true },
    { .text = "EEPROM 4kbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_EEPROM_4KBIT), .stay = true },
    { .text = "EEPROM 16kbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_EEPROM_16KBIT), .stay = true },
    { .text = "SRAM 256kbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_SRAM_256KBIT), .stay = true },
    { .text = "SRAM 768kbit / 3 Bank", .action = set_save_type, .arg = (void *) (SAVE_TYPE_SRAM_BANKED), .stay = true },
    { .text = "SRAM 1Mbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_SRAM_1MBIT), .stay = true },
    { .text = "FlashRAM 1Mbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_FLASHRAM_1MBIT), .stay = true },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_tv_type_context_menu = {
    .get_default_selection = get_rom_tv_override_current_selection,
    .list = {
    { .text = "自动", .action = set_tv_type, .arg = (void *) (ROM_TV_TYPE_AUTOMATIC), .stay = true },
    { .text = "PAL", .action = set_tv_type, .arg = (void *) (ROM_TV_TYPE_PAL), .stay = true },
    { .text = "NTSC", .action = set_tv_type, .arg = (void *) (ROM_TV_TYPE_NTSC), .stay = true },
    { .text = "MPAL", .action = set_tv_type, .arg = (void *) (ROM_TV_TYPE_MPAL), .stay = true },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

// SC64SS：在最后一个已用槽之前保留的空槽（槽文件列表会随着填充而增长；
// ROM ini 中的 savestates_spare，未设置时为 6）
static int get_rom_savestate_spare_current_selection (menu_t *menu);
static void set_savestate_spare_option (menu_t *menu, void *arg) {
    rom_config_setting_set_savestates_spare(menu->load.rom_path, &menu->load.rom_info, (int) (uintptr_t) arg);
    menu->browser.reload = true;
}
static component_context_menu_t set_savestate_spare_menu = {
    .get_default_selection = get_rom_savestate_spare_current_selection,
    .list = {
    { .text = "保留 6 个空槽位（默认）", .action = set_savestate_spare_option, .arg = (void *) (6), .stay = true},
    { .text = "保留 12 个空槽位", .action = set_savestate_spare_option, .arg = (void *) (12), .stay = true},
    { .text = "保留 24 个空槽位", .action = set_savestate_spare_option, .arg = (void *) (24), .stay = true},
    { .text = "保留 48 个空槽位", .action = set_savestate_spare_option, .arg = (void *) (48), .stay = true},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_savestate_options_menu = {
    .get_default_selection = get_rom_savestate_current_selection,
    .list = {
    { .text = "启用", .action = set_savestate_option, .arg = (void *) (true), .stay = true},
    { .text = "禁用", .action = set_savestate_option, .arg = (void *) (false), .stay = true},
    { .text = "保留空槽位数", .submenu = &set_savestate_spare_menu },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

// SC64SS：端口条目的文本显示每个端口中插入了什么（vpak_ports_refresh，
// 视图运行的每一帧都会调用，因此拔出或插入 pak 会立即显示）
static char vpak_port_text[4][40] = { "Port 1", "Port 2", "Port 3", "Port 4" };

static component_context_menu_t set_vpak_options_menu = {
    .get_default_selection = get_rom_vpak_current_selection,
    .list = {
    { .text = vpak_port_text[0], .action = set_vpak_option, .arg = (void *) (1), .stay = true},
    { .text = vpak_port_text[1], .action = set_vpak_option, .arg = (void *) (2), .stay = true},
    { .text = vpak_port_text[2], .action = set_vpak_option, .arg = (void *) (3), .stay = true},
    { .text = vpak_port_text[3], .action = set_vpak_option, .arg = (void *) (4), .stay = true},
    { .text = "关闭", .action = set_vpak_option, .arg = (void *) (0), .stay = true},
    { .text = "管理存档", .action = open_vpak_copy, .arg = (void *) (0x100)},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_slowmotion_options_menu = {
    .get_default_selection = get_rom_slowmotion_current_selection,
    .list = {
    { .text = "启用", .action = set_slowmotion_option, .arg = (void *) (true), .stay = true},
    { .text = "禁用", .action = set_slowmotion_option, .arg = (void *) (false), .stay = true},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

// SC64SS：引擎的默认布局为借用：没有常驻 hook；向量页
// 门控和卡带监视器在每次操作期间借用扩展 pak 顶部，
// 因此使用全部 8 MiB 的游戏也能运行。Slow motion 选项则将 hook
// 常驻在 RAM 顶部（ROM ini 中 hook_borrowed=0）。金手指（使用带 .datel 的
// 金手指）保留经典布局：引擎位于 RAM 顶部。

static component_context_menu_t set_cheat_options_menu = {
    .get_default_selection = get_rom_cheat_override_current_selection,
    .list = {
    { .text = "启用", .action = set_cheat_option, .arg = (void *) (true), .stay = true},
    { .text = "禁用", .action = set_cheat_option, .arg = (void *) (false), .stay = true},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

#ifdef FEATURE_PATCHER_GUI_ENABLED
static component_context_menu_t set_patcher_options_menu = {
    .get_default_selection = get_rom_patch_override_current_selection,
    .list = {
    { .text = "启用", .action = set_patcher_option, .arg = (void *) (true), .stay = true},
    { .text = "禁用", .action = set_patcher_option, .arg = (void *) (false), .stay = true},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};
#endif

static int get_rom_clear_rdram_current_selection (menu_t *menu);

static component_context_menu_t set_clear_rdram_options_menu = {
    .get_default_selection = get_rom_clear_rdram_current_selection,
    .list = {
    { .text = "启用", .action = set_clear_rdram_option, .arg = (void *) (true), .stay = true},
    { .text = "禁用", .action = set_clear_rdram_option, .arg = (void *) (false), .stay = true},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t options_context_menu = { .list = {
    { .text = "设置 CIC 类型", .submenu = &set_cic_type_context_menu },
    { .text = "设置存档类型", .submenu = &set_save_type_context_menu },
    { .text = "设置电视制式", .submenu = &set_tv_type_context_menu },
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    { .text = "设为开机自动加载", .action = set_autoload_type },   // SC64SS：由它的框接管
#endif
    { .text = "即时存档功能", .submenu = &set_savestate_options_menu },
    { .text = "虚拟手柄记忆卡", .submenu = &set_vpak_options_menu },
    { .text = "慢动作", .submenu = &set_slowmotion_options_menu },
    { .text = "快捷键与截图", .action = open_hotkeys },
    { .text = "使用金手指", .submenu = &set_cheat_options_menu },
    { .text = "Datel 金手指编辑器", .action = open_datel_code_editor },
#ifdef FEATURE_PATCHER_GUI_ENABLED
    { .text = "使用补丁", .submenu = &set_patcher_options_menu },
#endif
    { .text = "启动时清除 RDRAM", .submenu = &set_clear_rdram_options_menu },
    { .text = "添加到收藏夹", .action = add_favorite },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

// 通用辅助函数：在上下文菜单中搜索与目标参数值匹配的条目。
// 返回第一个匹配条目的索引，未找到时返回 0（默认为第一项）。
static int find_menu_item_index_by_arg (const component_context_menu_t *menu, void *target_arg) {
    for (int i = 0; menu->list[i].text != NULL; i++) {
        if (menu->list[i].arg == target_arg) {
            return i;
        }
    }
    return 0; // 未找到；默认为第一项
}

// 默认选择辅助函数：查找与当前覆盖值匹配的菜单项
static int get_rom_cic_override_current_selection (menu_t *menu) {
    if (!menu->load.rom_info.boot_override.cic) {
        return 0;
    }
    return find_menu_item_index_by_arg(
        &set_cic_type_context_menu,
        (void *) (menu->load.rom_info.boot_override.cic_type));
}

static int get_rom_save_override_current_selection (menu_t *menu) {
    if (!menu->load.rom_info.boot_override.save) {
        return 0;
    }
    return find_menu_item_index_by_arg(
        &set_save_type_context_menu,
        (void *) (menu->load.rom_info.boot_override.save_type));
}

static int get_rom_tv_override_current_selection (menu_t *menu) {
    if (!menu->load.rom_info.boot_override.tv) {
        return 0;
    }
    return find_menu_item_index_by_arg(
        &set_tv_type_context_menu,
        (void *) (menu->load.rom_info.boot_override.tv_type));
}

static int get_rom_cheat_override_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_cheat_options_menu,
        (void *) (menu->load.rom_info.settings.cheats_enabled ? true : false));
}

static int get_rom_savestate_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_savestate_options_menu,
        (void *) (menu->load.rom_info.settings.savestates_enabled ? true : false));
}

static int get_rom_savestate_spare_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(&set_savestate_spare_menu, (void *) (uintptr_t) menu->load.rom_info.settings.savestates_spare);
}

static int get_rom_vpak_current_selection (menu_t *menu) {
    int port = menu->load.rom_info.settings.vpak_enabled ? menu->load.rom_info.settings.vpak_port : 0;
    return find_menu_item_index_by_arg(&set_vpak_options_menu, (void *) (uintptr_t) port);
}

static int get_rom_slowmotion_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_slowmotion_options_menu,
        (void *) (menu->load.rom_info.settings.hook_borrowed ? false : true));
}

#ifdef FEATURE_PATCHER_GUI_ENABLED
static int get_rom_patch_override_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_patcher_options_menu,
        (void *) (menu->load.rom_info.settings.patches_enabled ? true : false));
}
#endif

static int get_rom_clear_rdram_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_clear_rdram_options_menu,
        (void *) (menu->load.rom_info.settings.clear_rdram_enabled ? true : false));
}

static bool rom_requires_missing_expansion_pak (menu_t *menu) {
    return (menu->load.rom_info.features.expansion_pak == EXPANSION_PAK_REQUIRED) && !is_memory_expanded();
}

static bool rom_has_enabled_cheats_available(menu_t *menu) {
    if (!is_memory_expanded() || !menu->load.rom_info.settings.cheats_enabled ||
        !cheats_loaded_for_rom_path(menu->load.rom_path)) {
        return false;
    }
    uint32_t cheats[MAX_CHEAT_CODE_ARRAYLIST_SIZE];
    return generate_enabled_cheats_array(get_cheat_codes(), cheats) > 2;
}

// SC64SS：每个端口中插入了什么，显示在虚拟 Controller Pak 列表对应条目旁。真实的
// Controller Pak 会将端口置灰（其选择会被拒绝）；Rumble Pak 或 Transfer Pak 仅
// 作提示，因为该端口中的虚拟 pak 是面板的“拔出”用法（Beetle Adventure
// Racing 在其他时候需要 Rumble Pak）；空端口也会提示，因为非 1 号端口
// 需要在游戏启动时有控制器插入。
static void vpak_ports_refresh (void) {
    for (int p = 0; p < 4; p++) {
        const char *note = "";
        bool gray = false;
        if (!joypad_is_connected((joypad_port_t) p)) {
            note = "   未连接手柄";
        } else {
            switch (joypad_get_accessory_type((joypad_port_t) p)) {
                case JOYPAD_ACCESSORY_TYPE_CONTROLLER_PAK: note = "   已插入手柄记忆卡"; gray = true; break;
                case JOYPAD_ACCESSORY_TYPE_RUMBLE_PAK: note = "   已插入震动包"; break;
                case JOYPAD_ACCESSORY_TYPE_TRANSFER_PAK: note = "   已插入传输包"; break;
                default: break;
            }
        }
        snprintf(vpak_port_text[p], sizeof(vpak_port_text[p]), "端口 %d%s", p + 1, note);
        set_vpak_options_menu.list[p].gray = gray;
    }
}

static void confirm_launch_with_cheats (menu_t *menu, void *arg) {
    (void)arg;
    boot_without_cheats = false;
    menu->load_pending.rom_file = true;
}

static void confirm_launch_without_cheats (menu_t *menu, void *arg) {
    (void)arg;
    boot_without_cheats = true;
    menu->load_pending.rom_file = true;
}

static component_context_menu_t cheats_load_confirm_menu = { .list = {
    { .text = "启用金手指启动", .action = confirm_launch_with_cheats },
    { .text = "不启用金手指启动", .action = confirm_launch_without_cheats },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static void process (menu_t *menu) {
    vpak_ports_refresh();
    if (options_context_menu.row_selected >= 0) {
        options_last_row = options_context_menu.row_selected;   // SC64SS：页面返回时重新打开它的位置
    }
    if (ui_components_context_menu_process(menu, &options_context_menu)) {
        return;
    }
    if (ui_components_context_menu_process(menu, &cheats_load_confirm_menu)) {
        return;
    }

    if (show_autoload_message) {                    // SC64SS：A 或 B 关闭自动加载框
        if (menu->actions.enter || menu->actions.back) {
            show_autoload_message = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (show_expansion_pak_warning) {
        if (menu->actions.enter) {
            show_expansion_pak_warning = false;
            menu->load_pending.rom_file = true;
        } else if (menu->actions.back) {
            show_expansion_pak_warning = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }
    if (show_shadow_cpak_warning) {
        if (menu->actions.enter) {
            show_shadow_cpak_warning = false;
            launch_without_shadow_cpak = true;
            menu->load_pending.rom_file = true;
        } else if (menu->actions.back) {
            show_shadow_cpak_warning = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (menu->actions.enter) {
        if (rom_requires_missing_expansion_pak(menu)) {
            show_expansion_pak_warning = true;
            sound_play_effect(SFX_ERROR);
        } else if (rom_has_enabled_cheats_available(menu)) {
            ui_components_context_menu_show(&cheats_load_confirm_menu);
            sound_play_effect(SFX_SETTING);
        } else {
            menu->load_pending.rom_file = true;
        }
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.options) {
        ui_components_context_menu_show(&options_context_menu);
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.lz_context) {
        if (show_extra_info_message) {
            show_extra_info_message = false;
        } else {
            show_extra_info_message = true;
        }
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.settings) { // TODO: 实现 go_right/go_left 后改为使用它们
        if (show_advanced_info_message) {
            show_advanced_info_message = false;
        } else {
            show_advanced_info_message = true;
        }
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.go_right) {
        iterate_metadata_image(menu, 1);
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_left) {
        iterate_metadata_image(menu, -1);
        sound_play_effect(SFX_CURSOR);
    }
}

static void draw (menu_t *menu, surface_t *d) {
    char key_save_text[40], key_load_text[40];
    rdpq_attach(d, NULL);

    ui_components_background_draw();
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (menu->load_pending.rom_file && menu->settings.loading_progress_bar_enabled) {
        ui_components_loader_draw(0.0f, NULL);
    } else {
#endif
        ui_components_layout_draw();

        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "%s\n"
            "%.20s\n",
            rom_filename,
            menu->load.rom_info.title
        );

        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\t%.120s\n",
            format_rom_description(menu)
            
        );

        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\n\n\n\n\n\n\n\n存档类型：\t\t%s\n电视制式：\t\t%s\n\n扩展卡：\t%s\n震动包：\t\t%s\n传输包：\t\t%s\n存档状态：\t\t%s，记忆卡 %s\n快捷键：\t\t\t%s 保存，%s 加载\nDatel 金手指：\t\t%s\n补丁：\t\t\t%s\n清除 RDRAM：\t\t%s\n",
            
            format_rom_save_type(rom_info_get_save_type(&menu->load.rom_info), menu->load.rom_info.features.controller_pak),
            format_rom_tv_type(rom_info_get_tv_type(&menu->load.rom_info)),
            format_rom_expansion_pak_info(menu->load.rom_info.features.expansion_pak),
            format_rom_pak_feature_info(menu->load.rom_info.features.rumble_pak),
            format_rom_pak_feature_info(menu->load.rom_info.features.transfer_pak),
            format_boolean_type(menu->load.rom_info.settings.savestates_enabled),
            format_vpak_info(&menu->load.rom_info),
            sc64ss_keys_text(sc64ss_key_effective(sc64ss_rom_key(menu, 0), menu->settings.ss_key_save, SC64SS_KEY_DEFAULT_SAVE), key_save_text, sizeof(key_save_text)),
            sc64ss_keys_text(sc64ss_key_effective(sc64ss_rom_key(menu, 1), menu->settings.ss_key_load, SC64SS_KEY_DEFAULT_LOAD), key_load_text, sizeof(key_load_text)),
            format_boolean_type(menu->load.rom_info.settings.cheats_enabled),
            format_boolean_type(menu->load.rom_info.settings.clear_rdram_enabled)
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "A：加载并运行 ROM\nB：返回\n"
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "START：高级信息\n◀ 切换游戏图片 ▶\n"
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_RIGHT, VALIGN_TOP,
            "L｜Z：额外信息\nR：高级选项\n"
        );

        if (boxart != NULL) {
            ui_components_boxart_draw(boxart, -1, -1);
        }

        if (show_extra_info_message) {
            ui_components_messagebox_draw(
                "额外 ROM 信息\n\n标题：%.20s\n年龄分级：%s\n玩家数：%u\n发行日期：%s\n作者：%s\n网站：%s\n许可证：%s\n游戏代码：%c%c%c%c\n媒体类型：%s\n变体：%s\n版本：%hhu\nCIC：%s\n\n\n按 L｜Z 返回。\n",
                menu->load.rom_info.title,
                format_age_rating(menu->load.rom_info.meta.age_rating),
                menu->load.rom_info.meta.num_players,
                menu->load.rom_info.meta.release_date,
                menu->load.rom_info.meta.author,
                menu->load.rom_info.meta.website,
                menu->load.rom_info.meta.osi_license,
                menu->load.rom_info.game_code[0], menu->load.rom_info.game_code[1], menu->load.rom_info.game_code[2], menu->load.rom_info.game_code[3],
                format_rom_media_type(menu->load.rom_info.category_code),
                format_rom_destination_market(menu->load.rom_info.destination_code),
                menu->load.rom_info.version,
                format_cic_type(rom_info_get_cic_type(&menu->load.rom_info))
            );
        }

        if (show_advanced_info_message) {
            ui_components_messagebox_draw(
                "高级 ROM 信息\n\n启动地址：0x%08lX\nSDK 版本：%.1f%c\n时钟频率：%.2fMHz\n校验码：0x%016llX\n字节序：%s\n\n\n按 START 返回。\n",
                menu->load.rom_info.boot_address,
                (menu->load.rom_info.libultra.version / 10.0f), menu->load.rom_info.libultra.revision,
                menu->load.rom_info.clock_rate,
                menu->load.rom_info.check_code,
                format_rom_endianness(menu->load.rom_info.endianness)
            );
        }

        if (show_expansion_pak_warning) {
            ui_components_messagebox_draw(
                "此 ROM 需要 Expansion Pak\n但未检测到它。\n\n缺少它时游戏可能无法正常运行。\n\nA：仍然继续，B：取消\n"
            );
        }

        if (show_autoload_message) {                 // SC64SS
            ui_components_messagebox_draw(
                "已设置自动加载：\n%s\n\n此游戏现在会自动启动。\n开机时按住 Start，\n即可返回菜单。\n",
                rom_filename
            );
        }
        if (show_shadow_cpak_warning) {
            ui_components_messagebox_draw(
                "手柄 1 未检测到 Controller Pak。\n\n"
                "本次启动将禁用影子手柄记忆卡。\n\n"
                "A：不使用影子记忆卡启动，B：取消"
            );
        }

        ui_components_context_menu_draw(&options_context_menu);
        ui_components_context_menu_draw(&cheats_load_confirm_menu);
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    }
#endif

    rdpq_detach_show();
}

static void draw_progress (float progress) {
    surface_t *d = (progress >= 1.0f) ? display_get() : display_try_get();

    if (d) {
        rdpq_attach(d, NULL);

        ui_components_background_draw();

        ui_components_loader_draw(progress, "正在加载 ROM...");

        rdpq_detach_show();
    }
}

static void draw_creating_save (float progress) {
    surface_t *d = display_get();

    if (d) {
        rdpq_attach(d, NULL);

        ui_components_background_draw();

        ui_components_loader_draw(progress, "正在创建初始存档文件...");

        rdpq_detach_show();
    }
}

static void draw_shadow_cpak_progress(float progress, const char *operation) {
    surface_t *display = progress >= 1.0f ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, operation);
        rdpq_detach_show();
    }
}

static char shadow_cpak_launch_error[320];

static void load (menu_t *menu) {
    debugf("Load ROM: load function called\n");
    cart_load_err_t err;
    bool shadow_cpak_prepared = false;

    if (!launch_without_shadow_cpak &&
        menu->settings.shadow_cpak_enabled &&
        menu->load.rom_info.features.controller_pak) {
        shadow_cpak_err_t shadow_err = shadow_cpak_prepare(
            menu->storage_prefix,
            menu->load.rom_info.game_code,
            JOYPAD_PORT_1,
            draw_shadow_cpak_progress
        );
        if (shadow_err != SHADOW_CPAK_OK) {
            if (shadow_err == SHADOW_CPAK_ERR_NO_PAK) {
                show_shadow_cpak_warning = true;
                sound_play_effect(SFX_ERROR);
                return;
            }
            if (shadow_cpak_recovery_pending(menu->storage_prefix)) {
                snprintf(
                    shadow_cpak_launch_error,
                    sizeof(shadow_cpak_launch_error),
                    "%s\n\n手柄记忆卡恢复尚未完成。\n"
                    "请插入原始 Controller Pak，然后重启菜单。",
                    shadow_cpak_error_message(shadow_err)
                );
                menu_show_error(menu, shadow_cpak_launch_error);
            } else {
                menu_show_error(menu, shadow_cpak_error_message(shadow_err));
            }
            return;
        }
        shadow_cpak_prepared = true;
        menu->load.shadow_cpak_prepared = true;
    }

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (!menu->settings.loading_progress_bar_enabled) {
        err = cart_load_n64_rom_and_save(menu, NULL, NULL, NULL);
    } else  {
        err = cart_load_n64_rom_and_save(menu, draw_progress, draw_creating_save, NULL);
    }
#else
    err = cart_load_n64_rom_and_save(menu, draw_progress, draw_creating_save, NULL);
#endif

    if (err != CART_LOAD_OK) {
        if (shadow_cpak_prepared) {
            shadow_cpak_err_t cancel_err = shadow_cpak_cancel(
                menu->storage_prefix,
                draw_shadow_cpak_progress
            );
            if (cancel_err != SHADOW_CPAK_OK) {
                menu->load.shadow_cpak_prepared = false;
                snprintf(
                    shadow_cpak_launch_error,
                    sizeof(shadow_cpak_launch_error),
                    "%s\n\n手柄记忆卡恢复失败：\n%s",
                    cart_load_convert_error_message(err),
                    shadow_cpak_error_message(cancel_err)
                );
                menu_show_error(menu, shadow_cpak_launch_error);
                return;
            }
            menu->load.shadow_cpak_prepared = false;
        }
        menu_show_error(menu, cart_load_convert_error_message(err));
        return;
    }

    bookkeeping_history_add(&menu->bookkeeping, menu->load.rom_path, NULL, BOOKKEEPING_TYPE_ROM);

    menu->next_mode = MENU_MODE_BOOT;

    /* 设置 RTC 是否对 N64 可见。SC64 由固件屏蔽 Joybus RTC 应答，等效 ED64P 无 RTC。
       不支持或设置失败时，关闭状态退回为停止 Joybus RTC 时钟 */
    bool rtc_visible = menu->settings.joybus_rtc_enabled;
    if (flashcart_set_rtc_enabled(rtc_visible) != FLASHCART_OK &&
        !rtc_visible && rtc_get_source() == RTC_SOURCE_JOYBUS) {
        joybus_rtc_set_stopped(true);
    }

    menu->boot_params->device_type = BOOT_DEVICE_TYPE_ROM;
    menu->boot_params->detect_cic_seed = rom_info_get_cic_seed(&menu->load.rom_info, &menu->boot_params->cic_seed);
    switch (rom_info_get_tv_type(&menu->load.rom_info)) {
        case ROM_TV_TYPE_PAL: menu->boot_params->tv_type = BOOT_TV_TYPE_PAL; break;
        case ROM_TV_TYPE_NTSC: menu->boot_params->tv_type = BOOT_TV_TYPE_NTSC; break;
        case ROM_TV_TYPE_MPAL: menu->boot_params->tv_type = BOOT_TV_TYPE_MPAL; break;
        default: menu->boot_params->tv_type = BOOT_TV_TYPE_PASSTHROUGH; break;
    }

    // SC64SS：当启用金手指（代码）或启用存档状态时，会启动 Datel 引擎
    // （引擎的异常路径带有常驻 hook）；两者都需要
    // 扩展 pak。有代码时，引擎位于经典的 0x807C5C00；
    // 仅存档状态时，它可放入异常向量页（cheats.c）。
    bool ce_cheats = is_memory_expanded() &&
        menu->load.rom_info.settings.cheats_enabled && !boot_without_cheats;
    bool ce_states = is_memory_expanded() && menu->load.rom_info.settings.savestates_enabled;
    bool ce_vpak = is_memory_expanded() && menu->load.rom_info.settings.vpak_enabled;
    // SC64SS：快捷键（ROM 自身设置，否则菜单设置，否则内置）和截图
    // 键；仅设置截图键也会像存档状态那样启用该例程
    uint16_t ce_key_save = sc64ss_key_effective(sc64ss_rom_key(menu, 0), menu->settings.ss_key_save, SC64SS_KEY_DEFAULT_SAVE);
    uint16_t ce_key_load = sc64ss_key_effective(sc64ss_rom_key(menu, 1), menu->settings.ss_key_load, SC64SS_KEY_DEFAULT_LOAD);
    uint16_t ce_key_panel = sc64ss_key_effective(sc64ss_rom_key(menu, 2), menu->settings.ss_key_panel, SC64SS_KEY_DEFAULT_PANEL);
    uint16_t ce_key_step = sc64ss_key_effective(sc64ss_rom_key(menu, 3), menu->settings.ss_key_step, SC64SS_KEY_DEFAULT_STEP);
    uint16_t ce_key_shot = sc64ss_key_effective(sc64ss_rom_key(menu, 4), menu->settings.ss_key_shot, "");
    bool ce_shots = is_memory_expanded() && (ce_key_shot != 0);
    if (menu->load.rom_info.libdragon_old && (ce_states || ce_vpak || ce_shots)) {
        // SC64SS：早于其自带启动代码的 libdragon 入口代码会将游戏的
        // 异常向量复制到例程的通道上；安装该例程后游戏无法启动
        // （黑屏）。因此保持不安装：存档状态、pak 和截图全部关闭。
        debugf("SC64SS: libdragon entry code from before its own boot code: the routine stays out\n");
        ce_states = false;
        ce_vpak = false;
        ce_shots = false;
    }
    if (menu->load.rom_info.libdragon && !menu->load.rom_info.libdragon_handoff && (ce_states || ce_vpak || ce_shots)) {
        // SC64SS：是 libdragon 启动代码，但没有例程所依赖的交接入口（启动代码
        // 比此菜单所知的更新）：例程不安装，游戏照常运行
        // （boot.c 采用相同的防护方式）
        debugf("SC64SS: libdragon boot code without the hand-off the routine knows: the routine stays out\n");
        ce_states = false;
        ce_vpak = false;
        ce_shots = false;
    }
    // SC64SS：先处理代码。有代码时，引擎位于 RAM 顶部的经典位置，
    // hook 也随之常驻（像借用模式之前一样）；没有代码时，
    // 此版本的唯一布局是借用。
    uint32_t tmp_cheats[MAX_CHEAT_CODE_ARRAYLIST_SIZE];
    size_t cheat_item_count = 0;
    if (ce_cheats) {
        if (!cheats_loaded_for_rom_path(menu->load.rom_path)) {
            load_cheats_for_rom_path(menu->load.rom_path);
        }
        cheat_item_count = generate_enabled_cheats_array(get_cheat_codes(), tmp_cheats);
    }
    if (cheat_item_count < 2) {
        // 无代码：列表只有其终止符（引擎仍会为 hook 而启动）
        tmp_cheats[0] = 0;
        tmp_cheats[1] = 0;
        cheat_item_count = 2;
    }
    bool ce_codes = (cheat_item_count > 2);
    // SC64SS：菜单按游戏代码特殊处理的内置标题列表（玩家
    // 只会看到一种布局，没有开关）。标题可能需要以下处理：
    //  - 监视点仅监视写入。引擎的监视点同时覆盖对
    //    0x180 处异常向量的读取和写入（Indiana Jones 会复制该向量的
    //    字并跳转到副本；监视处理程序会把游戏自己写入的字交给它）。
    //    Rare 的 Banjo-Kazooie 和 GoldenEye 007 在开启读监视时无论哪种布局
    //    都会在启动时崩溃：最后一个 Watch 异常是 libultra 首次写入该向量
    //    （引擎自身的触发点），随后该写入会针对未映射地址重试，
    //    因此重定位以某种尚未理解的方式出错。像首个发布版本
    //    那样仅监视写入时，两者都能启动。对不在列表中的标题，
    //    在 ROM 的 ini 中设置 watch_reads=0 也有相同效果。
    //  - 监视器的寄存器暂存区使用 0x2A8 而非 0x010（卡带监视器每次进入时
    //    会在向量页停放十个寄存器）。GoldenEye 007 在 0x000..0x07F 保留自己的 TLB
    //    重填处理程序，若暂存区覆盖到它会在启动时崩溃；其页面中
    //    IPL3 尾声之后的字是空闲的。虚拟 pak 的存根会位于
    //    0x060，正好在同一个处理程序内，因此此类标题不会获得虚拟 pak。
    //  - 使用常驻 hook 而非借用引擎（已没有标题需要它；
    //    Slow motion 选项是玩家启用它的方式）。
    //  - 备用向量页布局（lp_alt；cheats.c、lowpage.S 的 SC64SS_LP_ALT）：适用于在其首次
    //    中断后清除 0x300 以下页面的标题。Pokemon Stadium 2 在几帧后清除了
    //    引擎、出口、辅助程序、数据字和门控（导致黑屏）；
    //    将引擎放在 0x360 时它可启动，卡带安装程序会在清除后将其余
    //    内容放回。仅适用于从卡借用布局（常驻 hook 位于 0x090 的引擎也会被清除）。
    // （区域字母为 '*' 时匹配所有区域的代码）
    static const struct { char code[4]; bool watch_reads; bool resident; bool scratch_hi; bool lp_alt; } sc64ss_titles[] = {
        { {'N', 'B', 'K', 'E'}, false, false, false, false },     // 班卓熊大冒险
        { {'N', 'G', 'E', 'E'}, false, false, true, false },      // 黄金眼 007
        { {'N', 'P', '3', '*'}, true, false, false, true },       // 宝可梦竞技场 2
    };
    bool ce_watch_reads = menu->load.rom_info.settings.watch_reads;
    bool ce_resident_title = false;
    bool ce_lp_alt = false;
    bool ce_scratch_hi = false;
    for (uint32_t k = 0; k < sizeof(sc64ss_titles) / sizeof(sc64ss_titles[0]); k++) {
        if ((memcmp(menu->load.rom_info.game_code, sc64ss_titles[k].code, 3) == 0) &&
            ((sc64ss_titles[k].code[3] == '*') || (menu->load.rom_info.game_code[3] == sc64ss_titles[k].code[3]))) {
            if (!sc64ss_titles[k].watch_reads) {
                ce_watch_reads = false;
                debugf("SC64SS: %.4s boots with the watchpoint on writes only (a title on the built-in list)\n", menu->load.rom_info.game_code);
            }
            if (sc64ss_titles[k].resident) {
                ce_resident_title = true;
                debugf("SC64SS: %.4s takes the resident hook (a title on the built-in list)\n", menu->load.rom_info.game_code);
            }
            if (sc64ss_titles[k].lp_alt) {
                ce_lp_alt = true;
                debugf("SC64SS: %.4s clears the vector page at boot: the alternate layout (a title on the built-in list)\n", menu->load.rom_info.game_code);
            }
            if (sc64ss_titles[k].scratch_hi) {
                ce_scratch_hi = true;
                debugf("SC64SS: %.4s gets the monitor with its scratch at 0x2A8, and no virtual pak (a title on the built-in list)\n", menu->load.rom_info.game_code);
            }
        }
    }
    if (ce_scratch_hi && ce_vpak) {
        ce_vpak = false;                      // pak 存根的地址（0x060）位于游戏自身的处理程序内
    }
    if (ce_lp_alt && ce_codes && (ce_states || ce_vpak || ce_shots)) {
        // 代码需要使用常驻布局，而备用布局仅属于借用引擎
        // （此游戏在启动时清除的正是常驻引擎所在的页面）：因此仅启用代码
        debugf("SC64SS: %.4s with codes: the codes alone, no save states, screenshots or pak\n", menu->load.rom_info.game_code);
        ce_states = false;
        ce_vpak = false;
        ce_shots = false;
    }
    if (!menu->load.rom_info.settings.watch_reads) {
        debugf("SC64SS: watch_reads=0 in the ini, the watchpoint covers writes only\n");
    }
    // SC64SS：此游戏在卡上的 pak 文件必须是普通的单 bank 镜像。大小不同的
    // 文件是手动复制过去的（多 bank 镜像、带转储头的数据），此时启动会
    // 停止，而不是替换它或让游戏误读
    if (ce_vpak) {
        char pak_name[48];
        long pak_size = sc64ss_pak_file_size(menu, pak_name, sizeof(pak_name));
        if ((pak_size > 0) && (pak_size != (long) SC64SS_VPAK_LEN)) {
            snprintf(vpak_file_text, sizeof(vpak_file_text),
                     "该游戏的虚拟记忆卡文件不是普通的 32 KiB 记忆卡镜像（%ld 字节）：\nsd:/savestates/paks/\n%s\n本次启动不会改动它。请替换为单 bank 镜像，或删除它，游戏将以全新的记忆卡启动。",
                     pak_size, pak_name);
            menu_show_error(menu, vpak_file_text);
            return;
        }
    }
    // SC64SS：虚拟 pak 所在端口的真实 Controller Pak 会与虚拟 pak 一同接收
    // 游戏的写入：启动会等待它拔出，或将 pak 设置到别处
    if (ce_vpak && vpak_port_holds_pak(menu->load.rom_info.settings.vpak_port)) {
        snprintf(vpak_conflict_text, sizeof(vpak_conflict_text),
                 "端口 %d 中插有手柄记忆卡，而游戏的虚拟记忆卡要使用该端口。游戏的写入数据会落入其中。\n请将其拔出，或在 ROM 选项中把虚拟记忆卡设为其他端口或关闭。",
                 menu->load.rom_info.settings.vpak_port);
        menu_show_error(menu, vpak_conflict_text);
        return;
    }
    menu->boot_params->watch_reads = ce_watch_reads;
    // SC64SS 借用 RAM 模式：无常驻 hook；向量页门控和卡带
    // 监视器按每次操作借用 hook 的位置，存档状态和虚拟 pak 均如此
    // （监视器从卡带提供 pak）。代码需要经典布局。
    // Slow motion 选项（ROM ini 中的 hook_borrowed=0）会保留常驻 hook。
    bool ce_borrowed = (ce_states || ce_vpak || ce_shots) && menu->load.rom_info.settings.hook_borrowed && !ce_codes && !ce_resident_title;
    if (!ce_borrowed && (ce_states || ce_vpak || ce_shots) && !ce_codes && !ce_resident_title && sc64ss_full_ram_title(&menu->load.rom_info)) {
        ce_borrowed = true;                   // 常驻 hook 的位置属于此游戏的 RAM：因此使用借用引擎，无论旧 ini 怎么写
        debugf("SC64SS: %.4s uses all of the Expansion Pak: the borrowed engine, whatever the ini says\n", menu->load.rom_info.game_code);
    }
    if (ce_borrowed && menu->load.rom_info.libdragon) {
        ce_borrowed = false;                  // libdragon ROM 保留常驻 hook：其启动代码会清除全部
        debugf("SC64SS: libdragon ROM, resident placement\n");   // RAM，且借用布局对它尚未确定
    }
    menu->boot_params->hook_borrowed = ce_borrowed;
    uint32_t ce_slots[SC64SS_SLOTS_MAX];
    uint32_t ce_slots_n = 0;
    int64_t rom_size = 0;
    menu->boot_params->cheat_list = NULL;
    menu->boot_params->hook_blob = NULL;
    menu->boot_params->hook_size = 0;
    menu->boot_params->boot_patches = NULL;
    menu->boot_params->boot_patch_count = 0;
    bool ce_direct = false;                   // SC64SS 卡带直连模式：hook64 blob，暂存在卡带闪存中
    if (ce_states || ce_vpak || ce_shots) {
        // SC64SS：卡带上的引擎基础设施（帧暂存区、hook 暂存、
        // 虚拟 pak、监视器、暂存文件）从 SC64SS_FRAME_STASH_PI 起向上分布；
        // 触及该区域的 ROM（64 MiB：Conker、Resident Evil 2、Pokemon Stadium 2）在此菜单
        // 包含 card-direct hook 时会获得它：常驻布局、暂存副本
        // 和启动表位于卡带闪存中，状态与截图通过数据缓冲区流式写入
        // 卡中，没有虚拟 pak。否则在没有引擎的情况下启动。
        rom_size = file_get_size(path_get(menu->load.rom_path));
        if ((rom_size <= 0) || (rom_size > (int64_t) (SC64SS_FRAME_STASH_PI - 0x10000000UL))) {
            if (sc64ss_card_direct_rom(menu, rom_size) && (ce_states || ce_shots) && (sc64ss_hook64_blob_size <= SC64SS_HOOK_STAGING_LEN)) {
                ce_direct = true;
                if (ce_vpak) {
                    debugf("SC64SS: card-direct mode: the virtual pak is off for a %lld byte ROM\n", rom_size);
                }
                ce_vpak = false;
                // 布局与任何游戏相同：除非 Slow motion 选项让 hook 常驻
                // （或代码需要经典引擎），否则为借用；此时借用监视器
                // 从卡带闪存运行，其暂存文件位于卡上
                ce_borrowed = (menu->load.rom_info.settings.hook_borrowed || sc64ss_full_ram_title(&menu->load.rom_info)) &&
                              !ce_codes && !ce_resident_title && SC64SS_HOOK64_CB_PRESENT;   // （被拒绝的标题：无论旧 ini 怎么写都使用借用模式）
                if (ce_lp_alt && SC64SS_HOOK64_ALT_PRESENT && !ce_codes && !ce_borrowed) {
                    ce_borrowed = true;               // 备用布局需要卡带监视器：因此使用借用引擎，无论 ini 怎么写
                    debugf("SC64SS: %.4s: the alternate layout takes the borrowed engine, whatever the ini says\n", menu->load.rom_info.game_code);
                }
                menu->boot_params->hook_borrowed = ce_borrowed;
                debugf("SC64SS: card-direct mode for a %lld byte ROM (hook64 %lu bytes, %s placement)\n", rom_size, sc64ss_hook64_blob_size, ce_borrowed ? "borrowed" : "resident");
            } else {
                debugf("SC64SS: a %lld byte ROM leaves no room on the cart, save states and the virtual pak off\n", rom_size);
                ce_states = false;
                ce_vpak = false;
                ce_shots = false;
            }
        }
    }
    const uint32_t *ce_blob = ce_direct ? sc64ss_hook64_blob : sc64ss_hook_blob;
    uint32_t ce_blob_size = ce_direct ? sc64ss_hook64_blob_size : sc64ss_hook_blob_size;
    uint32_t ce_cfg_off = ce_direct ? SC64SS_HOOK64_CFG_OFFSET : SC64SS_HOOK_CFG_OFFSET;
    if (ce_states && !ce_direct) {
        ce_slots_n = sc64ss_slot_table(rom_size, ce_slots, SC64SS_STATE_SLOT_LEN_B, menu->load.rom_info.libdragon);   // 两种布局使用同一种格式
        if (ce_slots_n == 0) {
            debugf("SC64SS: no room for a state slot above a %lld byte ROM, save states off\n", rom_size);
            ce_states = false;
        } else if (ce_blob_size > SC64SS_HOOK_STAGING_LEN) {
            debugf("SC64SS: hook blob too large (%lu bytes), save states off\n", ce_blob_size);
            ce_states = false;
        }
    }
    if ((ce_vpak || ce_shots) && (ce_blob_size > SC64SS_HOOK_STAGING_LEN)) {
        ce_vpak = false;
        ce_shots = false;
    }
    if (ce_cheats || ce_states || ce_vpak || ce_shots) {
        if ((cheat_item_count == 2) && !ce_states && !ce_vpak && !ce_shots) {
            debugf("Cheats enabled, but no cheats found\n");
        } else {
            uint32_t *cheats = malloc(cheat_item_count * sizeof(uint32_t));
            if (cheats) {
                memcpy(cheats, tmp_cheats, cheat_item_count * sizeof(uint32_t));
                for (size_t i = 0; i + 1 < cheat_item_count; i += 2) {
                    debugf("Cheat %u: Address: 0x%08lX, Value: 0x%08lX\n", i / 2, cheats[i], cheats[i + 1]);
                }
                debugf("Cheats enabled, %u cheats found\n", cheat_item_count / 2);
                menu->boot_params->cheat_list = cheats;
                if (ce_states || ce_vpak || ce_shots) {
                    menu->boot_params->hook_blob = ce_blob;
                    menu->boot_params->hook_size = ce_blob_size;
                    menu->boot_params->hook_staging_pi = ce_direct ? SC64SS_CD_STAGING_PI : SC64SS_HOOK_STAGING_PI;
                    menu->boot_params->hook_monitor_pi = (ce_direct && ce_borrowed) ? SC64SS_CD_MONITOR_PI : 0;
                    menu->boot_params->hook_lp_alt = ce_direct && ce_borrowed && ce_lp_alt && SC64SS_HOOK64_ALT_PRESENT;   // 备用向量页布局（卡带监视器的备用构建随之使用）
                    if (ce_direct) {
                        // SC64SS 卡带直连：暂存镜像在 RAM 中组合，待所有内容就绪后
                        // 烧录到卡带闪存中（sc64ss_cd_program）
                        sc64ss_cd_stage = malloc(SC64SS_CD_STAGE_LEN);
                        if (sc64ss_cd_stage) {
                            memset(sc64ss_cd_stage, 0xFF, SC64SS_CD_STAGE_LEN);
                            memcpy(sc64ss_cd_stage, ce_blob, ce_blob_size);
                            memcpy(sc64ss_cd_stage + (SC64SS_CD_CN_FONT_PI - SC64SS_CD_STAGING_PI),
                                   sc64ss_cn_font, SS_CN_FONT_BYTES);
                            memcpy(sc64ss_cd_stage + (SC64SS_CD_CN_FONT_PI - SC64SS_CD_STAGING_PI) + SS_CN_FONT_BYTES,
                                   sc64ss_ascii_font, SS_ASCII_FONT_BYTES);
                        } else {
                            debugf("SC64SS: card-direct: no memory for the staging image\n");
                            menu->boot_params->hook_blob = NULL;
                            ce_states = false;
                            ce_shots = false;
                        }
                    } else {
                        // SC64SS：将 hook 暂存到卡带 SDRAM（SC64SS_HOOK_STAGING_PI）；启动
                        // 修补器在 IPL3 运行后将其复制到 RDRAM，若游戏启动时的 RAM 清理将其
                        // 清除，重装存根会再次复制它。
                        data_cache_hit_writeback((void *) ce_blob, ce_blob_size);
                        dma_write(ce_blob, SC64SS_HOOK_STAGING_PI, ((ce_blob_size + 1) & ~1));
                        data_cache_hit_writeback((void *) sc64ss_cn_font, SS_CN_FONT_BYTES);
                        dma_write(sc64ss_cn_font, SC64SS_CN_FONT_PI, SS_CN_FONT_BYTES);
                        data_cache_hit_writeback((void *) sc64ss_ascii_font, SS_ASCII_FONT_BYTES);
                        dma_write(sc64ss_ascii_font, SC64SS_CN_FONT_PI + SS_CN_FONT_BYTES, SS_ASCII_FONT_BYTES);
                    }
                    debugf("SC64SS hook armed, %lu bytes, %lu slots for a %lld byte ROM%s\n", ce_blob_size, ce_slots_n, rom_size, ce_direct ? " (card-direct)" : "");
                    // SC64SS：用槽表修补暂存副本中的 hook 配置块
                    // （启动修补器会将该副本复制到 RDRAM）。
                    if ((menu->boot_params->hook_blob != NULL) && (ce_cfg_off + SC64SS_HOOK_CFG_WORDS * 4 <= ce_blob_size)) {
                        static uint32_t sc64ss_cfg[SC64SS_HOOK_CFG_WORDS] __attribute__((aligned(16)));
                        memcpy(sc64ss_cfg, &ce_blob[ce_cfg_off / 4], sizeof(sc64ss_cfg));
                        if (sc64ss_cfg[0] == SC64SS_HOOK_CFG_MAGIC) {
                            for (uint32_t i = 0; i < SC64SS_SLOTS_MAX; i++) {
                                sc64ss_cfg[2 + i] = (i < ce_slots_n) ? ce_slots[i] : 0;
                            }
                            sc64ss_cfg[1] = ce_slots_n;
                            sc64ss_cfg[15] = (uint32_t) rom_size;
                            sc64ss_cfg[10] = ce_states ? ce_key_save : 0;   // hook_cfg.combo_save（存档状态关闭时不拦截）
                            sc64ss_cfg[11] = ce_states ? ce_key_load : 0;   // hook_cfg.combo_load
                            sc64ss_cfg[24] = (ce_states || ce_vpak || ce_shots) ? ce_key_panel : 0;    // hook_cfg.combo_menu
#if SC64SS_HOOK_CFG_WORDS > 44
                            sc64ss_cfg[40] = ce_key_step;       // hook_cfg.combo_step
                            sc64ss_cfg[41] = ce_shots ? ce_key_shot : 0;     // hook_cfg.combo_shot
                            sc64ss_cfg[42] = ce_shots ? sc64ss_prepare_shot_file(menu, sc64ss_cfg) : 0;   // hook_cfg.shot_sectors (+ shot_fill, shot_count)
#endif
                            // 始终捕获完整的 8 MiB。4 MiB 的“冻结一半”
                            // 快捷方式曾信任 rom_info 的扩展 pak
                            // 标志，但该数据库不完整：Banjo-Tooie
                            // （以及数据库未列出的任何 pak 游戏）会落入
                            // EXPANSION_PAK_NONE，因此其状态只捕获了
                            // RAM 的下半部分，游戏会在加载几秒后
                            // 逐渐崩溃。宁可牺牲 0.7 秒也要保证正确性。
                            sc64ss_cfg[25] = 0;
                            if (ce_borrowed) {
                                sc64ss_cfg[25] = SC64SS_STATE_IMAGE_LEN_B;   // hook_cfg.image_len：全部 8 MiB
                                sc64ss_cfg[27] |= 0x20;                      // hook_cfg.spare 第 5 位：借用
                            }
                            // hook_cfg.spare 第 22 位以及第 20..21 位：主机自身的电视制式，即
                            // 此菜单启动时的制式。游戏使用其 ROM 的制式（或电视制式选项的制式），因此“退出
                            // 到菜单”会将此制式带回引导加载程序：NTSC 主机上的 PAL 游戏
                            // 会使菜单停留在 PAL，导致 NTSC 电视画面滚动
                            sc64ss_cfg[27] = (sc64ss_cfg[27] & ~0x700000UL) | 0x400000UL | (((uint32_t) get_tv_type() & 3) << 20);
                            if (ce_direct) {
                                sc64ss_cfg[27] |= 0x10000;                   // hook_cfg.spare 第 16 位：卡带直连（供 PC 工具使用；blob 已知）
                                if (menu->boot_params->hook_lp_alt) {
                                    sc64ss_cfg[27] |= 0x20000;               // hook_cfg.spare 第 17 位：备用向量页布局（hook 据此保留其启动字）
                                }
                            }
                            if (ce_states) {
                                sc64ss_prepare_state_files(menu, sc64ss_cfg, ce_slots_n, ce_borrowed,
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
                                    menu->settings.loading_progress_bar_enabled ? draw_states_progress : NULL
#else
                                    draw_states_progress
#endif
                                );
                            }
                            if (ce_vpak && sc64ss_prepare_pak(menu)) {
                                sc64ss_cfg[27] |= 4;       // hook_cfg.spare 第 2 位：已启用虚拟 pak
                                sc64ss_cfg[27] |= (uint32_t) ((menu->load.rom_info.settings.vpak_port - 1) & 3) << 12;   // 第 12..13 位：启动时所在端口
                            }
                            if (ce_direct) {
#if SC64SS_HOOK64_PRESENT
                                memcpy(sc64ss_cd_stage + ce_cfg_off, sc64ss_cfg, sizeof(sc64ss_cfg));
#if SC64SS_HOOK64_CB_PRESENT
                                if (ce_borrowed) {   // 将监视器写入闪存表的块
                                    memcpy(sc64ss_cd_stage + SC64SS_CD_OFF(SC64SS_CD_MONITOR_PI), menu->boot_params->hook_lp_alt ? sc64ss_monitor64b_blob : sc64ss_monitor64_blob, menu->boot_params->hook_lp_alt ? sc64ss_monitor64b_blob_size : sc64ss_monitor64_blob_size);   // 备用布局的监视器带有安装程序的备用版本
                                }
#endif
                                if (!sc64ss_cd_program(menu)) {
                                    debugf("SC64SS: card-direct staging failed: the game boots without the routine\n");
                                    menu->boot_params->hook_blob = NULL;
                                    menu->boot_params->hook_size = 0;
                                } else {
                                    // 数据缓冲区中 cfg 的镜像（借用期间的权威数据）以及
                                    // 监视器的标志字清零：放在闪存步骤之后，因为该步骤从 SD 读入
                                    // 闪存窗口的数据会经由缓冲区的前 4 KiB 中转（实测：之前写入的镜像
                                    // 读回时会变成暂存镜像的 0xFF 填充值）
                                    static uint32_t sc64ss_mirror[64] __attribute__((aligned(16)));
                                    memset(sc64ss_mirror, 0, sizeof(sc64ss_mirror));
                                    memcpy(sc64ss_mirror, sc64ss_cfg, sizeof(sc64ss_cfg));
                                    data_cache_hit_writeback(sc64ss_mirror, sizeof(sc64ss_mirror));
                                    dma_write(sc64ss_mirror, SC64SS_CD_CFG_MIRROR_PI, sizeof(sc64ss_mirror));
                                }
                                free(sc64ss_cd_stage);
                                sc64ss_cd_stage = NULL;
#endif
                            } else {
                                data_cache_hit_writeback(sc64ss_cfg, sizeof(sc64ss_cfg));
                                dma_write(sc64ss_cfg, SC64SS_HOOK_STAGING_PI + SC64SS_HOOK_CFG_OFFSET, sizeof(sc64ss_cfg));
                            }
                            if (menu->load.rom_info.check_code_from_content) {
                                // hook 通过头部的检查码字识别 ROM。头部没有检查码的 ROM
                                // 会在那里写入计算得到的检查码（ROM 自身不会读取这些字），
                                // 以便其状态和文件保持一致。
                                static uint32_t sc64ss_ident[4] __attribute__((aligned(16)));
                                sc64ss_ident[0] = (uint32_t) (menu->load.rom_info.check_code >> 32);
                                sc64ss_ident[1] = (uint32_t) (menu->load.rom_info.check_code & 0xFFFFFFFFULL);
                                data_cache_hit_writeback(sc64ss_ident, sizeof(sc64ss_ident));
                                dma_write(sc64ss_ident, 0x10000010, 8);
                            }
                            if (ce_borrowed && !ce_direct) {
                                // 监视器，由向量页门控从卡带就地运行
                                const uint32_t *mon = sc64ss_monitor_blob;
                                static uint32_t sc64ss_monitor_copy[SC64SS_MONITOR_LEN / 4] __attribute__((aligned(16)));
                                if (ce_scratch_hi) {
                                    // 相同的代码，但寄存器暂存区位于 0x2A8：将不同的字
                                    // 应用到副本上（hook_blob.c，由 build.sh 生成）
                                    memcpy(sc64ss_monitor_copy, sc64ss_monitor_blob, sc64ss_monitor_blob_size);
                                    for (uint32_t i = 0; i < sc64ss_monitor_hi_patch_pairs; i++) {
                                        sc64ss_monitor_copy[sc64ss_monitor_hi_patch[2 * i]] = sc64ss_monitor_hi_patch[2 * i + 1];
                                    }
                                    mon = sc64ss_monitor_copy;
                                }
                                data_cache_hit_writeback((void *) mon, sc64ss_monitor_blob_size);
                                dma_write(mon, SC64SS_MONITOR_PI, ((sc64ss_monitor_blob_size + 1) & ~1));
                                debugf("SC64SS: borrowed-RAM mode, monitor %lu bytes at 0x%08lX%s\n", (unsigned long) sc64ss_monitor_blob_size, (unsigned long) SC64SS_MONITOR_PI, ce_scratch_hi ? " (scratch at 0x2A8)" : "");
                                {   // 监视器保存在数据缓冲区中的帧缓冲历史（monitor.S VIHIST）：
                                    // 来自上一款游戏的陈旧数据会被清除（卡带直连启动时的镜像写入会覆盖它）
                                    static uint32_t sc64ss_vihist[4] __attribute__((aligned(16)));
                                    memset(sc64ss_vihist, 0, sizeof(sc64ss_vihist));
                                    data_cache_hit_writeback(sc64ss_vihist, sizeof(sc64ss_vihist));
                                    dma_write(sc64ss_vihist, 0x1FFE0EE0UL, sizeof(sc64ss_vihist));
                                }
                            }
                        }
                    }
                }
                // SC64SS：libultra 2.0K+（Smash Bros、Paper Mario、Pokemon Stadium、
                // Turok 2、Resident Evil 2、Diddy Kong Racing……）会在
                // __osInitialize_common 中写入 CP0 WatchLo，从而在游戏安装异常
                // 处理程序之前解除引擎的监视点：此后代码和 hook 都永远不会
                // 运行。查找启动段中所有 `mtc0 rt, $18`
                // （1 MiB 的 IPL3 从 ROM 0x1000 复制到入口点），并让
                // 启动修补器在该复制后将其 NOP 掉。游戏中没有其他内容会写入
                // WatchLo。
                {
                    static uint32_t sc64ss_boot_patches[2 * 192];
                    uint32_t n_patches = 0;
                    uint8_t *raw = malloc(65536 + 16);
                    if (raw) {
                        uint32_t *abuf = (uint32_t *) (((uintptr_t) raw + 15) & ~(uintptr_t) 15);
                        for (uint32_t off = 0; (off < 0x100000) && (n_patches < 8); off += 65536) {
                            data_cache_hit_writeback_invalidate(abuf, 65536);
                            dma_read(abuf, 0x10001000 + off, 65536);
                            for (uint32_t i = 0; (i < 65536 / 4) && (n_patches < 8); i++) {
                                if ((abuf[i] & 0xFFE0FFFF) == 0x40809000) {
                                    uint32_t ram = (uint32_t) menu->load.rom_info.boot_address + off + 4 * i;
                                    sc64ss_boot_patches[2 * n_patches] = ram;
                                    sc64ss_boot_patches[2 * n_patches + 1] = 0;
                                    n_patches++;
                                    debugf("SC64SS: WatchLo write at 0x%08lX -> nop\n", ram);
                                }
                            }
                        }
                        free(raw);
                    }
                    // SC64SS：在启动时解压其 libultra 的游戏（Mario Tennis、Excitebike
                    // 64）会从上述扫描无法看到的代码中写入 WatchLo，导致引擎的
                    // 监视点在写入向量之前就消失了（见 README 的“压缩代码
                    // 清理”）。对此，在 0x2A8 放置一个 20 字的存根（6105 IPL3 的窗口：这些
                    // 是 6102/6103 标题），在解压后的程序中扫描 `mtc0 rt, $18`，将每个命中
                    // 都 NOP 掉（写回并逐出 I-cache），然后继续执行启动代码原本
                    // 要去的地方，挂钩在该代码离开解压器的位置：Mario Tennis
                    // 在其 `j 0x80031000` 处，Excitebike 在其四段解压循环之后（一个 `jal`；
                    // 存根以 `j` 跳转到同一例程结尾，ra 为 jal 的返回地址）。首先在 ROM 中
                    // 检查该位置的指令字。不放在 0x200：IPL3 将其尾声留在
                    // 0x200..0x2A7（它用完 RSP 存储器后从 RAM 运行的例程；
                    // 菜单的修补器挂钩其最后一次跳转），并且 Excitebike 64 会检查
                    // 其第一个字是否仍为 0xAC290000：若被存根覆盖，游戏会设置
                    // 其金手指设备标志（0x800C3960）并进入忙循环，每轮迭代增加 100 次，
                    // 两分钟内片头从每秒 30 帧降到每秒 3 帧。0x2A8..0x2FF 是空闲的，
                    // 只要使用 t0..t4，存根就能容纳。
                    {
                        static const struct { char code[4]; uint32_t site, word, hook, start, end, next; } scrubs[] = {
                            { "NM8E", 0x80300070, 0x0800C400, 0x080000AA, 0x80031000, 0x80200000, 0x0800C400 },
                            { "NMXE", 0x800014E8, 0x0C0006A9, 0x0C0000AA, 0x80300000, 0x80600000, 0x080006A9 },
                        };
                        static uint32_t sbuf[8] __attribute__((aligned(16)));
                        for (uint32_t k = 0; k < sizeof(scrubs) / sizeof(scrubs[0]); k++) {
                            const typeof(scrubs[0]) *s = &scrubs[k];
                            if (memcmp(menu->load.rom_info.game_code, s->code, 4) != 0) continue;
                            debugf("SC64SS: scrub table match %.4s, CIC %d, boot 0x%08lX\n", s->code, (int) rom_info_get_cic_type(&menu->load.rom_info), (unsigned long) (uint32_t) menu->load.rom_info.boot_address);
                            if (rom_info_get_cic_type(&menu->load.rom_info) == ROM_CIC_TYPE_x105) continue;
                            uint32_t rom_off = 0x1000 + (s->site - (uint32_t) menu->load.rom_info.boot_address);
                            data_cache_hit_writeback_invalidate(sbuf, sizeof(sbuf));
                            dma_read(sbuf, (0x10000000 + rom_off) & ~0xFUL, sizeof(sbuf));
                            uint32_t found = sbuf[(rom_off & 0xF) / 4];
                            if (found != s->word) {
                                debugf("SC64SS: scrub site 0x%08lX holds %08lX, not %08lX: no scrub\n", (unsigned long) s->site, (unsigned long) found, (unsigned long) s->word);
                                continue;
                            }
                            // t0..t4：调用者保存，因此两处位置都允许使用（Excitebike 的位置是
                            // 跳转到一个自行设置参数的 C 函数；Mario Tennis 的位置是
                            // 跳转到解压后的入口，参数位于 a0..a2），而且中断处理程序
                            // 会保存它们，不像 k0/k1（异常暂存：一个在中断开启时运行的
                            // 第一阶段，即 Excitebike 的，会破坏遍历的指针，直到存根在 Status
                            // 清除的情况下运行；现在不需要了）。
                            const uint32_t stub[20] = {
                                0x3C080000 | (s->start >> 16),          // 0x2A8 lui  t0, hi(start)
                                0x35080000 | (s->start & 0xFFFF),       // 0x2AC ori  t0, t0, lo(start)
                                0x3C090000 | (s->end >> 16),            // 0x2B0 lui  t1, hi(end)
                                0x35290000 | (s->end & 0xFFFF),         // 0x2B4 ori  t1, t1, lo(end)
                                0x3C0BFFE0,                             // 0x2B8 lui  t3, 0xFFE0
                                0x356BFFFF,                             // 0x2BC ori  t3, t3, 0xFFFF     (the mask: rt out)
                                0x3C0C4080,                             // 0x2C0 lui  t4, 0x4080
                                0x358C9000,                             // 0x2C4 ori  t4, t4, 0x9000     (mtc0 rt, $18)
                                0x8D0A0000,                             // 0x2C8 lw   t2, 0(t0)          (L)
                                0x014B5024,                             // 0x2CC and  t2, t2, t3
                                0x154C0004,                             // 0x2D0 bne  t2, t4, next
                                0x00000000,                             // 0x2D4 nop
                                0xAD000000,                             // 0x2D8 sw   zero, 0(t0)        (mtc0 rt, $18 -> nop)
                                0xBD190000,                             // 0x2DC cache Hit_Writeback_D, 0(t0)
                                0xBD100000,                             // 0x2E0 cache Hit_Invalidate_I, 0(t0)
                                0x25080004,                             // 0x2E4 addiu t0, t0, 4        (next)
                                0x1509FFF7,                             // 0x2E8 bne  t0, t1, L
                                0x00000000,                             // 0x2EC nop
                                s->next,                                // 0x2F0 j    where the boot code was going
                                0x00000000,                             // 0x2F4 nop
                            };
                            for (uint32_t i = 0; i < 20; i++) {
                                sc64ss_boot_patches[2 * n_patches] = 0x800002A8 + 4 * i;
                                sc64ss_boot_patches[2 * n_patches + 1] = stub[i];
                                n_patches++;
                            }
                            sc64ss_boot_patches[2 * n_patches] = s->site;
                            sc64ss_boot_patches[2 * n_patches + 1] = s->hook;
                            n_patches++;
                            debugf("SC64SS: compressed-code scrub for %.4s: site 0x%08lX, scan 0x%08lX..0x%08lX, stub at 0x2A8\n", s->code, (unsigned long) s->site, (unsigned long) s->start, (unsigned long) s->end);
                            break;
                        }
                    }
                    // 启动补丁还可以在游戏自身的代码中植入探针（生成脚本
                    // 会输出这样的列表：Indiana Jones 的页面调入处理程序将其寄存器转储到
                    // 卡带缓冲区）。这些内容不会保留在构建中。
#if SC64SS_PDPROBE
                    // SC64SS 诊断（SC64SS_PDPROBE、build_ce.sh）：Perfect Dark 启动探测。
                    // 位于 RAM 0x200 的存根（6105 IPL3 窗口；PD 只读取其 0x2E8 处的字）
                    // 代替 PD 调用 osInitialize，然后通过 0x130 处的向量页 PIO 写入器
                    // 将 'INI2'、Cause 和 Status 写入卡带缓冲区 +0x1FD0
                    // （借用模式），两者都通过 PD 的 TLB 别名 0x70000000 访问；PD 启动段中
                    // 0x8000182C 处的调用被重定向到该存根。
                    if (memcmp(menu->load.rom_info.game_code, "NPDE", 4) == 0) {
                        static const uint32_t pdprobe_stub[] = {
                            0x27BDFFE0, 0xAFBF001C, 0x0C0016D8, 0x00000000, 0x3C04BFFF, 0x24840010,
                            0x3C055F55, 0x0C00004C, 0x24A54E4C, 0x3C054F43, 0x0C00004C, 0x24A54B5F,
                            0x3C04BFFE, 0x24841FD0, 0x3C05494E, 0x0C00004C, 0x24A54932, 0x24840004,
                            0x0C00004C, 0x40056800, 0x24840004, 0x0C00004C, 0x40056000, 0x40084800,
                            0x3C090400, 0x01094021, 0x40885800, 0x8FBF001C, 0x27BD0020, 0x03E00008,
                            0x00000000
                        };
                        static const uint32_t pdprobe_stub2[] = {
                            0x00808025, 0x3C04BFFF, 0x24840010, 0x3C055F55, 0x0C00004C, 0x24A54E4C,
                            0x3C054F43, 0x0C00004C, 0x24A54B5F, 0x3C04BFFE, 0x24841FE0, 0x3C055448,
                            0x0C00004C, 0x24A55231, 0x02002025, 0x080006A9, 0x00000000
                        };
                        for (uint32_t i = 0; i < sizeof(pdprobe_stub) / sizeof(pdprobe_stub[0]); i++) {
                            sc64ss_boot_patches[2 * n_patches] = 0x80000200 + 4 * i;
                            sc64ss_boot_patches[2 * n_patches + 1] = pdprobe_stub[i];
                            n_patches++;
                        }
                        for (uint32_t i = 0; i < sizeof(pdprobe_stub2) / sizeof(pdprobe_stub2[0]); i++) {
                            sc64ss_boot_patches[2 * n_patches] = 0x80000280 + 4 * i;
                            sc64ss_boot_patches[2 * n_patches + 1] = pdprobe_stub2[i];
                            n_patches++;
                        }
                        sc64ss_boot_patches[2 * n_patches] = 0x80001878;    // 主线程入口 -> 存根 2（addiu a2, a2, 0x0280）
                        sc64ss_boot_patches[2 * n_patches + 1] = 0x24C60280;
                        n_patches++;
                        sc64ss_boot_patches[2 * n_patches] = 0x8000182C;
                        sc64ss_boot_patches[2 * n_patches + 1] = 0x0C000080;    // jal 0x70000200
                        n_patches++;
                        debugf("SC64SS: PD boot probe planted (%lu patches)\n", (unsigned long) n_patches);
                    }
#endif
                    menu->boot_params->boot_patches = n_patches ? sc64ss_boot_patches : NULL;
                    menu->boot_params->boot_patch_count = n_patches;
                }
            } else {
                debugf("Failed to allocate memory for cheat list\n");
            }
        }
    } else {
        debugf("Cheats and save states disabled, or Expansion Pak not present\n");
    }

    menu->boot_params->clear_rdram = menu->load.rom_info.settings.clear_rdram_enabled;

    // SC64SS：将复位键设置为重启游戏（菜单设置）：复位后出现的菜单
    // 会再次启动此 ROM（view_startup_init）。因消息而停止的启动
    // 不会被记录。
    if (menu->settings.reset_restarts_rom && (menu->next_mode == MENU_MODE_BOOT)) {
        free(menu->settings.reset_rom_path);
        menu->settings.reset_rom_path = strdup(path_get(menu->load.rom_path));
        settings_save(&menu->settings);
    }
}

static void deinit (void) {
    ui_components_boxart_free(boxart);
    boxart = NULL;
    current_metadata_image_index = 0;
    metadata_images_scanned = false;

    // 清除可用性缓存
    for (uint16_t i = 0; i < metadata_image_filename_cache_length; i++) {
        metadata_image_available[i] = false;
    }
}


// SC64SS：通过 USB 选择的 ROM（usb_comm.c 的 "load-rom"）：视图将路径作为
// 自己的路径，并在无需按 A 的情况下启动它，就像自动加载功能在启动时那样。
// 先离开当前模式可让主循环再次运行此视图的初始化，即使
// 菜单已经位于某个 ROM 页面。
static bool usb_preset = false;

void view_load_rom_preset (menu_t *menu, path_t *path) {
    if (menu->load.rom_path) {
        rom_info_free_meta(&menu->load.rom_info);
        path_free(menu->load.rom_path);
    }
    menu->load.rom_path = path;
    menu->load.load_history_id = -1;
    menu->load.load_favorite_id = -1;
    usb_preset = true;
    menu->load_pending.rom_file = true;
    if (menu->mode == MENU_MODE_LOAD_ROM) {
        menu->mode = MENU_MODE_NONE;
    }
    menu->next_mode = MENU_MODE_LOAD_ROM;
}

void view_load_rom_init (menu_t *menu) {
    if (usb_preset) {
        usb_preset = false;                 // SC64SS：路径已经是视图自己的了
        rom_filename = path_last_get(menu->load.rom_path);
    } else
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    // SC64SS：只有启动时的自动加载会带着待加载状态和已设置的路径到达；
    // 本次会话中设置的自动加载不得为后续详情保留先前 ROM 的路径。
    if (!menu->load_pending.rom_file)
#endif
    {
        if (menu->load.rom_path) {
            rom_info_free_meta(&menu->load.rom_info);
            path_free(menu->load.rom_path);
            menu->load.rom_path = NULL;
        }

        if(menu->load.load_history_id != -1) {
            menu->load.rom_path = path_clone(menu->bookkeeping.history_items[menu->load.load_history_id].primary_path);
        } else if(menu->load.load_favorite_id != -1) {
            menu->load.rom_path = path_clone(menu->bookkeeping.favorite_items[menu->load.load_favorite_id].primary_path);
        } else {
            menu->load.rom_path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
        }

        rom_filename = path_last_get(menu->load.rom_path);
    } 

    if (show_extra_info_message) {
        show_extra_info_message = false;
    }
    if (show_advanced_info_message) {
        show_advanced_info_message = false;
    }
    show_expansion_pak_warning = false;
    show_shadow_cpak_warning = false;
    launch_without_shadow_cpak = false;
    boot_without_cheats = false;
    show_autoload_message = false;

    debugf("Load ROM: loading ROM info from %s\n", path_get(menu->load.rom_path));
    rom_err_t err = rom_config_load(menu->load.rom_path, &menu->load.rom_info);
    if (err != ROM_OK) {
        rom_info_free_meta(&menu->load.rom_info);
        path_free(menu->load.rom_path);
        menu->load.rom_path = NULL;
        menu->load_pending.rom_file = false;    // SC64SS：失败的自动加载不得影响到下一个详情界面
        //禁用加载收藏/历史记录的尝试
        menu->load.load_history_id = -1;
        menu->load.load_favorite_id = -1;
        // FIXME: 这里应使用 bookkeeping_favorite_remove()，而不是仅显示错误并保留损坏的收藏/历史条目
        menu_show_error(menu, convert_error_message(err));
        return;
    }

    if (!is_memory_expanded()) {
        menu->load.rom_info.settings.cheats_enabled = false;
        menu->load.rom_info.settings.savestates_enabled = false;
        menu->load.rom_info.settings.vpak_enabled = false;
    }

    // Keep the in-memory cheat list in sync with the currently displayed ROM: cheats are
    // applied straight from here (see load()) without requiring a Datel Code Editor visit.
    // Skipped if already in sync for this exact ROM (e.g. returning from the Datel Code
    // Editor, or from the full description view, or after re-enabling the setting), since
    // the editor's "Apply to ROM" is intentionally volatile and must not be clobbered by
    // reloading from the saved file.
    if (menu->load.rom_info.settings.cheats_enabled && !cheats_loaded_for_rom_path(menu->load.rom_path)) {
        load_cheats_for_rom_path(menu->load.rom_path);
    }

    if (menu->load.rom_info.meta.size_limit_exceeded) {
        menu_show_error(menu, "已跳过 ROM 元数据\nmetadata.ini 超出大小限制");
    }

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    // SC64SS：与上述相同的规则：除启动自动加载（它会立即启动）外，每个
    // 详情界面都会设置封面图和选项菜单。
    if (!menu->load_pending.rom_file) {
#endif
        current_metadata_image_index = 0;
        boxart = ui_components_boxart_init_for_rom_path(
            menu->load.rom_path ? path_get(menu->load.rom_path) : NULL,
            menu->storage_prefix,
            menu->load.rom_info.game_code,
            menu->load.rom_info.title,
            IMAGE_BOXART_FRONT,
            menu->settings.preview_enabled
        );
        ui_components_context_menu_init(&options_context_menu);
        if (options_reopen) {   // SC64SS：从选项菜单打开的页面返回：再次显示菜单并定位到该行
            options_reopen = false;
            ui_components_context_menu_show(&options_context_menu);
            options_context_menu.row_selected = options_last_row;
        }
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    }
#endif

}

void view_load_rom_display (menu_t *menu, surface_t *display) {
    process(menu);

    draw(menu, display);

    if (menu->load_pending.rom_file) {
        menu->load_pending.rom_file = false;
        load(menu);
    }

    if (menu->next_mode != MENU_MODE_LOAD_ROM && menu->next_mode != MENU_MODE_DATEL_CODE_EDITOR) {
        if (menu->next_mode != MENU_MODE_HOTKEYS) {   // SC64SS：快捷键页面会返回到此 ROM，
            menu->load.load_history_id = -1;          // 无论它从何处打开
            menu->load.load_favorite_id = -1;
        }
        deinit();
    }
}
