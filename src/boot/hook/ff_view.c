/* ---- 冻结帧：在已加载状态上使用 VIEW，以及拍照暂停（SC64SS_VIEW）---------------
 * 在加载之后、已加载世界的硬件设置和恢复之前：状态图形任务绘制的帧会在每个场
 * 重新绘制，其透视投影矩阵会被原地改写，用于由手柄（或通过暂存 cfg 的备用字由 PC）
 * 操控的相机。随后状态再次被加载，使 RAM 和 RCP 完全恢复为状态的样貌，
 * 游戏像任何加载之后一样恢复运行。拍照暂停会先把实时世界保存到卡带的暂存槽中，
 * 之后再丢弃它。这里不会写入任何卡文件。
 * 通用部分（遍历、矩阵运算）在 ff_core.c 中，
 * 并经过主机端测试。 */
#include "ff_core.c"

#define SP_MEM_ADDR   (*(vu32 *)0xA4040000u)
#define SP_DRAM_ADDR  (*(vu32 *)0xA4040004u)
#define SP_RD_LEN     (*(vu32 *)0xA4040008u)

#define FF_STEP       (6 * FX_ONE)          /* 普通速度下每帧移动的世界单位 */
#define FF_TURN       1966                  /* 摇杆推满时每帧转动的弧度：0.03 */
#define FF_PITCH_MAX  (3 * FX_ONE / 2)      /* 1.5 弧度 */
#define FF_TENTH_DEG  114                   /* 16.16 定点弧度，每十分之一度（PC 的单位） */
#define FF_MAX_REC    12u                   /* 从 RAM 扫描中保留的游戏任务记录 */

struct ff_view {
    struct ff_map map;
    uint32_t task[16];
    fx yaw, pitch, pos[3];
    fx delta[4][4], out[4][4];
    uint8_t raw[64];
    uint32_t buf[2], cur, frames, cmd_seq, far_x, prev, line_off;
    fx zoom;                                /* 视野：1.0 = 游戏原始视野 */
    fx roll;                                /* 绕视线轴的倾斜 */
    uint32_t r_stick;                       /* 按住 R 期间摇杆移动过（此时 R 不是点按） */
    uint32_t msg_frames;                    /* 截图提示信息还会显示的帧数 */
    const char *msg;
    uint32_t spare;                         /* 内存中我们自己拥有的、帧任务从不访问的颜色缓冲区（0：无） */
    uint32_t cfg_base;                      /* 卡带上的暂存 cfg，KSEG1：PC 的字位于此处 */
    uint32_t data_src, data_len;            /* 微码在 RAM 中的数据段（原始的，不是让出缓冲区） */
    uint32_t segtab_off;                    /* 该系列在 DMEM 中的段表 */
    uint32_t segtab[16];                    /* 状态离开时的样子：数据写入后放回 */
    uint32_t seed_ok;                       /* DMEM 属于此任务（RSP 最后运行它）：上表适用 */
    uint32_t src_ram;                       /* 记录来自 RAM（其 16 个字在启动时送入 DMEM 0xFC0） */
    uint32_t n_rec, rec[FF_MAX_REC];        /* 游戏在 RAM 中的任务记录（类型 1，合理） */
    uint32_t rec_cimg[FF_MAX_REC];          /* 每条记录列表的主颜色图像（0：无干净遍历） */
    uint32_t hud_off, fog_off;              /* 图层：2D 矩形和正交变换被隐藏；雾字清零 */
    uint32_t zc[16] __attribute__((aligned(16)));   /* 深度清除：我们自己的六条 RDP 命令（整条缓存行） */
    uint32_t width, height;                 /* 帧的颜色图像，单位为像素 */
    uint32_t rect_w0[FF_MAX_RECT];          /* 原始值，用于恢复 */
    uint32_t fog_w1[FF_MAX_FOG];
    uint32_t ortho_save[FF_MAX_ORTHO][16];
};
#define ffv (*(struct ff_view *)(void *)thumb_buf)              /* thumb_buf（9.6 KiB）在视图期间空闲 */
typedef char ff_view_fits_thumb[(sizeof(struct ff_view) <= THUMB_BYTES) ? 1 : -1];

/* 写入暂存 cfg 供 PC 读取的进度（+0x94：第 31 位表示结束，第 24..30 位为阶段，
 * 第 12..23 位为 RSP 的 PC，第 0..11 位为帧数） */
static void view_pc_report(uint32_t done, uint32_t stage, uint32_t pc) {
    pio_write(ffv.cfg_base + 0x94u, (done ? 0x80000000u : 0u) | ((stage & 0x7Fu) << 24) | ((pc & 0xFFFu) << 12) | (ffv.frames & 0xFFFu));
}

/* 用于拍照暂停的卡带暂存槽：优先空闲的，否则选择镜像不在进行中的最久未使用槽位
 * （card_bind 的规则），将其头部清零，它原来占用的卡槽忘掉它（卡上已有该状态），
 * 卡带表条目保持空闲：没有绑定任何卡槽，因此不会镜像任何内容，后续启动也不会
 * 把这个暂存槽当作存档状态。 */
#if SC64SS_CARD_DIRECT
/* 卡带直连：暂存是卡上的一个文件（<checkcode>.stx，其运行表在闪存中）；
 * 当 st_view_live 置位时，流式主体内容会写入其中 */
static uint32_t cart_scratch_take(void) {
    uint32_t magic = 0;
    if (!pio_read(0xA0000000u | CD_SCRATCH_TABLE_PI, &magic) || (magic != SD_RUNS_MAGIC)) return 0;
    return CD_TOKEN;
}

static void cart_scratch_drop(uint32_t base) {
    (void) base;
}
#else
static uint32_t cart_scratch_take(void) {
    uint32_t k = hook_cfg.slots_n, p = CFG_SLOTS_MAX, best = SLX_NONE, i;
    if (k > CFG_SLOTS_MAX) k = CFG_SLOTS_MAX;
    for (i = 0; i < k; i++) {
        uint32_t base = hook_cfg.slots[i], c = 0, stamp = 0;
        if (!base) continue;
        if (((sd_state == 1u) && (sd_slot == base)) || (sd_pending_slot == base)) continue;
        slx_rd(SLX_CART + 8u * i, &c);
        if (c == 0) { p = i; break; }
        slx_rd(SLX_CART + 8u * i + 4u, &stamp);
        if ((best == SLX_NONE) || (stamp < best)) { best = stamp; p = i; }
    }
    if (p >= k) return 0;
    {
        uint32_t base = hook_cfg.slots[p], old = cart_card(p), was = slx_wren();
        if (was == 0xFFu) return 0;
        if (old != SLX_NONE) {
            uint32_t ost = 0;
            slx_rd(SLX_CARD + 12u * old, &ost);
            slx_wr(SLX_CARD + 12u * old, ost & 0xFFu);
        }
        pio_write(0xA0000000u | (base + STATE_HDR_OFF), 0);
        slx_wr(SLX_CART + 8u * p, 0);
        slx_wrdone(was);
        return base;
    }
}

static void cart_scratch_drop(uint32_t base) {
    uint32_t was = slx_wren();
    if (was == 0xFFu) return;
    pio_write(0xA0000000u | (base + STATE_HDR_OFF), 0);
    slx_wrdone(was);
}
#endif

/* 游戏在 RAM 中自己的任务记录：类型 1、标志位值较小、列表指针以及看起来像 RAM 的
 * 代码和数据地址、大小适合 RSP；取其中前 FF_MAX_REC 条 */
static void view_scan_records(uint32_t limit) {
    struct ff_view *v = &ffv;
    uint32_t a;
    v->n_rec = 0;
    for (a = 0x400u; (a + 64u <= limit) && (v->n_rec < FF_MAX_REC); a += 8u) {
        const vu32 *r = (const vu32 *)(0xA0000000u | a);
        uint32_t dp = r[12] & 0x1FFFFFFFu;
        if (r[0] != 1u || r[1] > 0xFFu) continue;
        if ((dp & 7u) || (dp < 0x400u) || (dp >= limit) || (r[13] > 0x200000u)) continue;
        if ((r[4] & 0x1FFFFFFFu) < 0x400u || (r[6] & 0x1FFFFFFFu) < 0x400u || !r[2]) continue;
        if (r[5] > 0x1000u || r[7] > 0x1000u || r[3] > 0x1000u) continue;
        v->rec[v->n_rec++] = a;
    }
}

/* 使用其微码指定的系列遍历 ffv.task 中的任务（另一个系列作为回退），
 * 当记录是 RSP 自己的记录时从 DMEM 初始化段表；遍历干净时返回 1 */
static uint32_t view_walk_task(struct ff_mem *mem, uint32_t seed) {
    struct ff_view *v = &ffv;
    uint32_t i, clean = 0;
    /* 操作系统在加载时转换的八个地址字段（游戏自己的记录可能保存的是虚拟地址）：
     * 启动、代码、数据、栈、输出缓冲区及其结束、列表、让出缓冲区 */
    for (i = 2; i < 16u; i += 2u) v->task[i] &= 0x1FFFFFFFu;
    v->task[11] &= 0x1FFFFFFFu;
    for (i = 0; i < 2u && !clean; i++) {
#if FF_CBFD
        uint32_t family = (i == 0) ? (ff_cbfd_text(mem, v->task[4]) ? FF_FAM_F3DEX2CBFD : FF_FAM_F3DEX2) : FF_FAM_F3D;
#else
        uint32_t family = (i == 0) ? FF_FAM_F3DEX2 : FF_FAM_F3D;   /* 遍历证明了编码方式 */
#endif
        uint32_t seg[16], k;
        uint32_t tab = (family == FF_FAM_F3D) ? FF_SEGTAB_F3D : FF_SEGTAB_F3DEX2;
        for (k = 0; k < 16u; k++) seg[k] = seed ? *(vu32 *)(0xA4000000u + tab + 4u * k) : 0u;
        clean = (uint32_t)ff_walk(mem, v->task[12], family, seg, &v->map);
    }
    return clean;
}

/* 启动时会加载的微码数据段。游戏让出给音频后又恢复的任务，其记录的数据字段
 * 指向让出缓冲区（任务中途 RSP 内存的快照）。原始数据是数据所携带版本字符串
 * 在 RAM 中的另一份拷贝（字符串在数据内的偏移即其在缓冲区中的偏移；任务期间
 * 数据的前几个字节会变化，而字符串不会），且位于让出缓冲区之外；
 * 若找不到，则使用文本相同且数据不是让出缓冲区的
 * 游戏记录。 */
#if SC64SS_CARD_DIRECT
/* 两处相同的微码文本（游戏可能保留同一微码的两份拷贝，其记录引用任意一份：
 * Conker 的情况）：前 64 字节相等 */
static uint32_t view_same_text(uint32_t a, uint32_t b, uint32_t limit) {
    uint32_t i;
    if ((a & 7u) || (b & 7u) || (a + 64u > limit) || (b + 64u > limit) || (a < 0x400u) || (b < 0x400u)) return 0;
    if (a == b) return 1u;
    for (i = 0; i < 16u; i++) {
        if (*(const vu32 *)(0xA0000000u | (a + 4u * i)) != *(const vu32 *)(0xA0000000u | (b + 4u * i))) return 0;
    }
    return 1u;
}
#else
#define view_same_text(a, b, limit) ((a) == (b))   /* 普通数据块已满：只能使用地址，与之前一样 */
#endif

static void view_find_data(uint32_t limit) {
    struct ff_view *v = &ffv;
    const uint32_t *t = v->task;
    uint32_t ylo = t[14], yhi = t[14] + t[15];
    uint32_t needle[8], a, i, off = 0;
    v->data_src = t[6];
    v->data_len = (t[7] && (t[7] <= 0x800u)) ? t[7] : 0x800u;
    if (!t[14] || (t[6] != t[14]) || (t[6] + 0x800u > limit)) return;   /* 记录自己的数据：不是让出缓冲区 */
    for (a = 0; a + 4u <= 0x800u; a += 4u) {
        if (*(const vu32 *)(0xA0000000u | (t[6] + a)) == 0x52535020u) { off = a; break; }   /* "RSP " */
    }
    if (off) {
        for (i = 0; i < 8u; i++) needle[i] = *(const vu32 *)(0xA0000000u | (t[6] + off + 4u * i));
        for (a = 0x400u + off; a + 32u <= limit; a += 4u) {
            const vu32 *p = (const vu32 *)(0xA0000000u | a);
            if (p[0] != needle[0] || p[1] != needle[1]) continue;
            if ((a >= ylo) && (a < yhi)) continue;
            for (i = 2; i < 8u; i++) if (p[i] != needle[i]) break;
            if (i == 8u) {
                v->data_src = a - off;
                v->data_len = 0x800u;
                return;
            }
        }
    }
    for (i = 0; i < v->n_rec; i++) {
        const vu32 *r = (const vu32 *)(0xA0000000u | v->rec[i]);
        uint32_t d = r[6] & 0x1FFFFFFFu;
        if (!view_same_text(r[4] & 0x1FFFFFFFu, t[4], limit) || (d == t[14]) || (d + 0x800u > limit) || !r[7] || (r[7] > 0x800u)) continue;
        v->data_src = d;
        v->data_len = r[7];
        return;
    }
}

static uint32_t view_sp_dma_wait(void) {
    uint32_t t0 = c0_count();
    while (SP_STATUS & (SP_DMA_BUSY | SP_DMA_FULL)) {
        if ((c0_count() - t0) > 46875u * 20u) return 0;
    }
    return 1u;
}

/* 一次放弃的运行（RSP 从未停止、RDP 从未空闲）：主机必须能够在此后的加载之后
 * 继续运行（Conker 的面板 FreeCam 曾使其卡死：RSP 停留在 PC 0，游戏再也找不到
 * 执行时机）。清除停止可能触发的 SP 线路和深度清除留下的 DP 线路，给 RDP 50 ms
 * 稳定时间，并将八个字写入卡带缓冲区 +0xC00（邮箱，没有流会经过它）供 PC 读取：
 * 'VABT'、超时时的 SP_STATUS、SP_PC、DPC_STATUS、记录给出的启动地址、
 * src_ram | MI_INTR、IMEM[0]、IMEM[1]。 */
#if SC64SS_CARD_DIRECT
static void view_abort_diag(uint32_t sps, uint32_t pc) {
    struct ff_view *v = &ffv;
    uint32_t t0 = c0_count();
    while (DPC_STATUS & (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY)) {
        if ((c0_count() - t0) > 46875u * 50u) break;
    }
    pio_write(BRAM_BASE + 0xC00u, 0x56414254u);
    pio_write(BRAM_BASE + 0xC04u, sps);
    pio_write(BRAM_BASE + 0xC08u, pc);
    pio_write(BRAM_BASE + 0xC0Cu, DPC_STATUS);
    pio_write(BRAM_BASE + 0xC10u, v->task[2]);
    pio_write(BRAM_BASE + 0xC14u, (v->src_ram ? 0x80000000u : 0u) | (MI_INTERRUPT & 0x3Fu));
    pio_write(BRAM_BASE + 0xC18u, *(vu32 *)0xA4001000u);
    pio_write(BRAM_BASE + 0xC1Cu, *(vu32 *)0xA4001004u);
    pio_write(BRAM_BASE + 0xC20u, st_hdr.reraise_sp);
    pio_write(BRAM_BASE + 0xC24u, DPC_START);
    pio_write(BRAM_BASE + 0xC28u, DPC_END);
    pio_write(BRAM_BASE + 0xC2Cu, DPC_CURRENT);
    pio_write(BRAM_BASE + 0xC30u, v->data_src);
    pio_write(BRAM_BASE + 0xC34u, v->data_len);
    pio_write(BRAM_BASE + 0xC38u, v->map.main_cimg);
    pio_write(BRAM_BASE + 0xC3Cu, v->spare);
    {
        uint32_t cur = DPC_CURRENT & 0x00FFFFF8u, i;
        for (i = 0; i < 8u; i++) {
            pio_write(BRAM_BASE + 0xC40u + 4u * i, ((cur >= 16u) && (cur + 16u < 0x00800000u)) ? *(const vu32 *)(0xA0000000u | (cur - 16u + 4u * i)) : 0u);
        }
    }
    SP_STATUS = SP_CLR_INTR;
    MI_INIT_MODE = MI_MODE_CLR_DP;
}
#else
#define view_abort_diag(sps, pc) do { (void)(sps); (void)(pc); } while (0)   /* 普通数据块已满：暂无空间 */
#endif

/* 再次运行帧任务，与 osSpTaskLoad 和 osSpTaskStartGo 的执行方式完全一致：将任务
 * 记录放入 DMEM 0xFC0（来自状态自身，或来自 RAM 中的游戏记录；若上次运行从让出
 * 缓冲区恢复则修复其数据字段），将启动微码载入 IMEM，PC 置 0，开始运行。然后等待
 * RSP 的 break 和 RDP 的空闲，并清除两者引发的中断。 */
static uint32_t view_task_run(void) {
    struct ff_view *v = &ffv;
    const uint32_t *t = v->task;
    uint32_t t0, i;
    if (!view_sp_dma_wait()) return 0;
    if (v->src_ram) {
        for (i = 0; i < 16u; i++) *(vu32 *)(0xA4000FC0u + 4u * i) = t[i];   /* 游戏的记录，供启动使用 */
    }
    *(vu32 *)0xA4000FC4u &= ~1u;            /* 关闭 OS_TASK_YIELDED：完整任务，从其起点开始 */
    *(vu32 *)0xA4000FD8u = v->data_src;     /* 数据段，不是让出缓冲区 */
    *(vu32 *)0xA4000FDCu = v->data_len;
    SP_MEM_ADDR = 0x1000u;                  /* IMEM */
    SP_DRAM_ADDR = t[2];
    SP_RD_LEN = ((t[3] && (t[3] <= 0x1000u)) ? t[3] : 0xD0u) - 1u;
    if (!view_sp_dma_wait()) return 0;
    SP_PC_REG = 0;
    /* 清除 halt、清除 broke、清除 sstep、设置 break 时中断、清除信号 0..2 */
    SP_STATUS = (1u << 0) | (1u << 2) | (1u << 5) | (1u << 8) | (1u << 9) | (1u << 11) | (1u << 13);
    t0 = c0_count();
    while (!(SP_STATUS & SP_HALT)) {
        if ((c0_count() - t0) > 46875u * 250u) {
            uint32_t pc = SP_PC_REG, sps = SP_STATUS;
            SP_STATUS = (1u << 1);          /* 停止它 */
            view_abort_diag(sps, pc);       /* 它看到的内容，供 PC 查看；清除 SP 和 DP 线路，并等待 RDP */
            view_pc_report(0, 6u, pc);
            return 0;
        }
    }
    t0 = c0_count();
    while (DPC_STATUS & (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY)) {
        if ((c0_count() - t0) > 46875u * 250u) {
            view_abort_diag(SP_STATUS, SP_PC_REG);
            view_pc_report(0, 7u, SP_PC_REG);
            return 0;
        }
    }
    SP_STATUS = SP_CLR_INTR;
    MI_INIT_MODE = MI_MODE_CLR_DP;
    return 1u;
}

/* 覆盖画面大部分区域的填充：一次清除（Banjo-Tooie 的带黑边） */
static __attribute__((noinline)) uint32_t view_rect_is_clear(uint32_t i) {
    struct ff_view *v = &ffv;
    uint32_t d = v->map.rect_dim[i];
    return (v->map.rect_pc[i] & 0x80000000u) && ((d >> 16) * 4u >= v->width * 3u) && ((d & 0xFFFFu) * 2u >= v->height);
}

/* 每帧之前由我们自己的六条 RDP 命令清除深度图像：通过在整个视野上绘制天空来清除
 * 深度的游戏（Banjo-Tooie）会在移动后的视图没有天空的地方留下上一帧的深度，
 * 导致几何体之间互相穿透显示。 */
static uint32_t view_zclear(void) {
    struct ff_view *v = &ffv;
    uint32_t *c = v->zc, w = v->width, h = v->height, t0, i;
    if (!v->map.n_zimg || !w || !h) return 1u;
    c[0] = 0xFF100000u | (w - 1u);            c[1] = v->map.zimg[0];      /* SETCIMG：16 位、帧宽度、深度图像 */
    c[2] = 0xED000000u;                        c[3] = ((w << 2) << 12) | (h << 2);   /* SETSCISSOR (0,0)-(w,h) */
    c[4] = 0xEF300000u;                        c[5] = 0;                   /* SETOTHERMODE：填充周期 */
    c[6] = 0xF7000000u;                        c[7] = 0xFFFCFFFCu;         /* SETFILLCOLOR：最远深度 */
    c[8] = 0xF6000000u | (((w - 1u) << 2) << 12) | ((h - 1u) << 2); c[9] = 0;   /* FILLRECT (0,0)-(w-1,h-1) */
    c[10] = 0xE9000000u;                       c[11] = 0;                  /* FULLSYNC */
    for (i = 0; i < 16u; i += 4u) __asm__ volatile("cache 0x19, 0(%0)" : : "r"(c + i) : "memory");   /* Hit_Writeback_D，四条缓存行 */
    DPC_STATUS = DPC_CLR_XBUS;
    DPC_START = (uint32_t)(uintptr_t)c & 0x1FFFFFFFu;
    DPC_END = ((uint32_t)(uintptr_t)c & 0x1FFFFFFFu) + 48u;
    t0 = c0_count();
    while (DPC_STATUS & (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY)) {
        if ((c0_count() - t0) > 46875u * 50u) return 0;
    }
    MI_INIT_MODE = MI_MODE_CLR_DP;
    return 1u;
}

/* HUD 图层：每个不是全屏清除的 2D 矩形都变为 RDP 空操作，每个正交投影矩阵变为
 * 一个点（只剩 w），使其三角形面积为零。图层恢复时还原原始值。
 * 雾效：将雾字清零（乘数和偏移为 0 使所有顶点无雾），
 * 之后恢复原始值。 */
static void view_apply_layers(void) {
    struct ff_view *v = &ffv;
    uint32_t i, j;
    for (i = 0; i < v->map.n_rect; i++) {
        uint32_t pc = v->map.rect_pc[i];
        if (view_rect_is_clear(i)) continue;                          /* 一次清除 */
        *(vu32 *)(0xA0000000u | pc) = v->hud_off ? 0u : v->rect_w0[i];   /* 操作码 0：在两个系列中都是空操作（0xC0 在 F3DEX2 中不是空操作） */
    }
    for (i = 0; i < v->map.n_orthom; i++) {
        vu32 *m = (vu32 *)(0xA0000000u | v->map.ortho_addr[i]);
        for (j = 0; j < 16u; j++) m[j] = v->hud_off ? ((j == 7u) ? 0x00010000u : 0u) : v->ortho_save[i][j];
    }
    for (i = 0; i < v->map.n_fog; i++) {
        *(vu32 *)(0xA0000000u | (v->map.fog_pc[i] + 4u)) = v->fog_off ? 0u : v->fog_w1[i];
    }
}

/* 视图的截图，走截图按键自己的路径：把当前显示的帧作为 PNG 写入帧暂存区，
 * 在此启动卡带写入并驱动至完成（加载的退出永远不会到达访问的末尾），
 * 并将文件的填充值和计数写入暂存 cfg
 * （菜单下次启动时据此归档截图）。 */
static uint32_t view_shot(void) {
    uint32_t t0, r;
    if (!shot_room()) return ST_NO_ROOM;
    r = shot_capture();
    if (r != ST_OK) return r;
    if (!sd_write_begin_shot(shot_len)) return ST_SD_FAIL;
    t0 = c0_count();
    while ((sd_state == 1u) || sd_shot_pending) {
        sd_service();
        if ((c0_count() - t0) > 46875u * 8000u) break;
    }
    rom_write_set(1u);
    pio_write(ffv.cfg_base + 0xACu, hook_cfg.shot_fill);
    pio_write(ffv.cfg_base + 0xB0u, hook_cfg.shot_count);
    pio_write(ffv.cfg_base + 0x88u, hook_cfg.pc_shot);
    return ST_OK;
}

/* 沿相机自身轴移动（delta 的各列是原始眼空间中相机的各轴）：
 * 前进 = -z，右 = x，上 = y */
static void view_move(fx fwd, fx right, fx up) {
    uint32_t i;
    for (i = 0; i < 3u; i++) {
        ffv.pos[i] += ff_mul(right, ffv.delta[i][0]) + ff_mul(up, ffv.delta[i][1]) - ff_mul(fwd, ffv.delta[i][2]);
    }
}

/* PC 的命令字（+0x9C：第 24..31 位为序号，第 16..23 位为命令，低位为带符号值）；
 * 1 偏航，2 俯仰（单位十分之一度），3 前进，4 右移，5 上移（单位为世界单位），
 * 6 重置，7 离开，8 远平面四倍远（1）或游戏原始值（0） */
static uint32_t view_pc_command(void) {
    uint32_t w = 0, seq, cmd;
    int32_t val;
    if (!pio_read(ffv.cfg_base + 0x9Cu, &w)) return 0;
    seq = w >> 24;
    if (!seq || (seq == ffv.cmd_seq)) return 0;
    ffv.cmd_seq = seq;
    cmd = (w >> 16) & 0xFFu;
    val = (int32_t)(int16_t)(w & 0xFFFFu);
    switch (cmd) {
    case 1u: ffv.yaw += val * FF_TENTH_DEG; break;
    case 2u: ffv.pitch += val * FF_TENTH_DEG; break;
    case 3u: view_move(val * FX_ONE, 0, 0); break;
    case 4u: view_move(0, val * FX_ONE, 0); break;
    case 5u: view_move(0, 0, val * FX_ONE); break;
    case 6u: ffv.yaw = ffv.pitch = ffv.roll = 0; ffv.pos[0] = ffv.pos[1] = ffv.pos[2] = 0; ffv.zoom = FX_ONE; break;
    case 7u: return 1u;
    case 8u: ffv.far_x = val ? 1u : 0u; break;
    case 9u: view_shot(); break;
    case 10u: ffv.hud_off = val ? 1u : 0u; view_apply_layers(); break;
    case 11u: ffv.fog_off = val ? 1u : 0u; view_apply_layers(); break;
    default: break;
    }
    return 0;
}

/* （开发）被拒绝的视图在 +0x94 处说明是哪项检查：结束位，阶段 0x10 + 检查编号
 * （1 无干净遍历，2 无代码或数据指针，3 无透视或颜色图像，4 不是屏幕上的帧，
 * 5/6 在钩子下绘制列表时没有备用缓冲区，7 该处有深度图像） */
#define VIEW_DECLINE(n) return ST_BAD_STATE

#if FF_CBFD
/* 当 RSP 的拷贝（DMEM 0xFC0）不是帧的起点时，
 * 获取游戏自己的、RSP 当前所在帧的记录。列表中途切换微码会改写拷贝的代码和列表字段
 * （Conker：每一帧都以 F3DEXBG 开始，并在第 178 条命令时切换到 F3DEX；此时拷贝
 * 指向第二个微码和切换后的命令，或者在恢复后指向第二个微码和列表起点）。
 * 全新运行需要第一个微码、其数据以及列表起点，正如游戏静态记录所保存的那样：
 * 该记录的列表跨越拷贝的列表指针，具有与拷贝相同的启动、输出缓冲区和让出缓冲区，
 * 数据字段不是让出缓冲区（操作系统对已恢复任务的工作拷贝才是那样），
 * 且代码或列表字段与拷贝不同。
 * 如果拷贝就是帧的起点，则返回 FF_MAX_REC。 */
static uint32_t view_frame_record(void) {
    struct ff_view *v = &ffv;
    const uint32_t *t = v->task;
    uint32_t r, ptr = t[12] & 0x1FFFFFFFu;
    for (r = 0; r < v->n_rec; r++) {
        const vu32 *rec = (const vu32 *)(0xA0000000u | v->rec[r]);
        uint32_t list = rec[12] & 0x1FFFFFFFu, code = rec[4] & 0x1FFFFFFFu, data = rec[6] & 0x1FFFFFFFu;
        if (((rec[2] ^ t[2]) & 0x1FFFFFFFu) || ((rec[10] ^ t[10]) & 0x1FFFFFFFu) || ((rec[14] ^ t[14]) & 0x1FFFFFFFu)) continue;
        if (data == (rec[14] & 0x1FFFFFFFu)) continue;
        if ((ptr < list) || (ptr >= list + rec[13])) continue;
        if ((code == (t[4] & 0x1FFFFFFFu)) && (list == ptr)) continue;
        return r;
    }
    return FF_MAX_REC;
}
#endif

static uint32_t view_run(void) {
    struct ff_view *v = &ffv;
    struct ff_mem mem;
    uint32_t i, clean = 0;
    zero(v, sizeof *v);
#if SC64SS_CARD_DIRECT
    v->cfg_base = CD_CFG_MIRROR;                /* 暂存副本位于闪存：PC 的字存放在数据缓冲区中 */
#else
    v->cfg_base = 0xA0000000u | (HOOK_STAGING_PI + ((uint32_t)(uintptr_t)&hook_cfg - 0x807D0000u));
#endif
    mem.base = (const uint8_t *)0xA0000000u;    /* 非缓存：RSP 所看到的已加载镜像 */
    mem.limit = image_len();
    if (borrowed_mode()) {
        mem.deny_lo = BORROW_LO;
        mem.deny_hi = BORROW_HI;
    } else {
        mem.deny_lo = 0x7C0000u;
        mem.deny_hi = 0x800000u;
    }
    view_scan_records(mem.limit);
    /* 对游戏的每条记录遍历一次：其列表及其帧绘制的颜色图像
     * （交换的第二个缓冲区必须是其中之一；除此之外不知道还有哪个是整帧缓冲区）。
     * 然后确定帧任务：如果 RSP 最后运行的记录（DMEM 0xFC0）是列表遍历干净的
     * 图形任务则使用它；否则使用游戏自己的记录，优先选择颜色图像正被 VI 显示的
     * 干净记录，再否则选第一条干净记录。 */
    {
        uint32_t r;
        for (r = 0; r < v->n_rec; r++) {
            const vu32 *rec = (const vu32 *)(0xA0000000u | v->rec[r]);
            for (i = 0; i < 16u; i++) v->task[i] = rec[i];
            /* 整帧的列表，而不是游戏内存中的某个任务形状的碎片
             * （Banjo-Kazooie：只有两个三角形的列表，却把垃圾数据当作颜色图像） */
            v->rec_cimg[r] = (view_walk_task(&mem, 0) && v->map.n_persp && (v->map.commands >= 64u) && !(v->map.main_cimg & 7u))
                             ? v->map.main_cimg : 0u;
        }
    }
    for (i = 0; i < 16u; i++) v->task[i] = *(vu32 *)(0xA4000FC0u + 4u * i);
    if (v->task[0] == 1u) {
#if FF_CBFD
        uint32_t r = view_frame_record();
        if (r < FF_MAX_REC) {                   /* 帧在另一个微码下开始，或在列表中更早的位置开始：使用游戏的记录 */
            const vu32 *rec = (const vu32 *)(0xA0000000u | v->rec[r]);
            for (i = 0; i < 16u; i++) v->task[i] = rec[i];
            clean = view_walk_task(&mem, 0) && v->map.n_persp;   /* 使用自己的数据，不从 DMEM 取种子（那是另一个微码的） */
            if (clean) v->src_ram = 1u;
            else for (i = 0; i < 16u; i++) v->task[i] = *(vu32 *)(0xA4000FC0u + 4u * i);
        }
        if (!clean)
#endif
        {
            clean = view_walk_task(&mem, 1u) && v->map.n_persp;   /* 最后运行的是 2D 任务（Turok 的 HUD）：3D 帧是 RAM 中的一条记录 */
            v->seed_ok = clean;
        }
    }
    if (!clean) {
        uint32_t best = FF_MAX_REC, r;
        uint32_t shown_lo = st_hdr.vi[1] & 0x00FFFFFFu;
        for (r = 0; r < v->n_rec; r++) {
            uint32_t c = v->rec_cimg[r];
            if (!c) continue;
            if (best == FF_MAX_REC) best = r;
            if ((shown_lo >= c) && (shown_lo < c + 0x100000u)) { best = r; break; }
        }
        if (best < FF_MAX_REC) {
            const vu32 *rec = (const vu32 *)(0xA0000000u | v->rec[best]);
            for (i = 0; i < 16u; i++) v->task[i] = rec[i];
            clean = view_walk_task(&mem, 0);
            v->src_ram = 1u;
        }
    }
    if (!clean) {
        VIEW_DECLINE(1u);
    }
    v->segtab_off = (v->map.family == FF_FAM_F3D) ? FF_SEGTAB_F3D : FF_SEGTAB_F3DEX2;
    for (i = 0; i < 16u; i++) v->segtab[i] = v->seed_ok ? *(vu32 *)(0xA4000000u + v->segtab_off + 4u * i) : 0u;
    view_find_data(mem.limit);
    if (!v->task[2] || !v->task[4]) {
        VIEW_DECLINE(2u);
    }
    if (!v->map.n_persp || !v->map.main_cimg) {
        VIEW_DECLINE(3u);
    }
    /* 将状态留下的段表写入启动时将加载的数据副本（世界是可丢弃的：
     * 退出时重新加载会放回原始字节） */
    if (v->seed_ok) {
        for (i = 0; i < 16u; i++) *(vu32 *)(0xA0000000u | (v->data_src + v->segtab_off + 4u * i)) = v->segtab[i];
    }
    /* 两个颜色缓冲区：此列表绘制的那个（A），以及内存中我们自己的、帧任务从不读取的
     * 那个（S）：遍历已标记它读取的区域，包括任务自身区域、图像、钩子的所在地和低页
     * 范围，S 放在最长连续空闲区域的中间。每帧在离屏处绘制，绘制完整后再显示：如果直接
     * 绘制到电视正在扫描的缓冲区上会闪烁（Banjo-Tooie 的天空会在世界重新覆盖其上之前
     * 重绘整个视野）。如果没有空间放 S，则和以前一样只用主颜色图像 A
     * （4 MiB 主机运行大型游戏时）。
     * 游戏会从其内部某个偏移处开始显示缓冲区
     * （Mario Kart：差一行）：该偏移是 VI 原点（O）在 A 中的位置，仅按整行计算，
     * 最多几行，两个缓冲区相同。 */
    {
        uint32_t w0 = 0, line, size, a = v->map.main_cimg, o = st_hdr.vi[1] & 0x00FFFFFFu, b = a, off = 0;
        const uint32_t *t = v->task;
        for (i = 0; i < v->map.n_cimg; i++) if (v->map.cimg[i].addr == a) w0 = v->map.cimg[i].w0;
        v->width = (w0 & 0xFFFu) + 1u;
        if (v->width != (st_hdr.vi[2] & 0xFFFu)) VIEW_DECLINE(4u);   /* 不是屏幕上的帧（Episode I Racer：640 宽的 VI 下是一个 320 宽的列表） */
        v->height = v->map.scissor_h ? v->map.scissor_h : ((v->width >= 400u) ? 480u : 240u);
        line = v->width * ((((w0 >> 19) & 3u) == 3u) ? 4u : 2u);
        size = line * v->height;
        for (i = 0; i < v->map.n_cimg; i++) ff_mark(&v->map, v->map.cimg[i].addr, size + 0x2000u);
        for (i = 0; i < v->map.n_zimg; i++) ff_mark(&v->map, v->map.zimg[i], size + 0x2000u);
        ff_mark(&v->map, t[2] & 0x00FFFFFFu, t[3]);   /* （启动地址可能带有卡带域位：RSP 取 24 位） */
        ff_mark(&v->map, t[4], 0x1800u);          /* 代码及其覆盖层 */
        ff_mark(&v->map, v->data_src, 0x1000u);
        ff_mark(&v->map, t[8], t[9]);
        ff_mark(&v->map, t[10], (t[11] > t[10]) ? (t[11] - t[10]) : t[11]);   /* 输出缓冲区：结束地址或大小 */
        ff_mark(&v->map, 0, 0x10000u);
        ff_mark(&v->map, mem.deny_lo, mem.deny_hi - mem.deny_lo);
        v->spare = ff_spare(&v->map, size, mem.limit);
        if (v->spare) b = v->spare;
        /* 列表自身的缓冲区位于钩子的所在地之内（借用模式：游戏保留在钩子下方的区域；
         * 常驻模式：RAM 顶部）：RDP 写入那里会覆盖钩子（Pokemon Stadium 2 的 640x480
         * 缓冲区一直延伸到 RAM 顶部：视图绘制到钩子之上，导致主机死机）。因此改为将帧
         * 写入两个备用缓冲区，并沿用原点的行偏移；如果两者放不下，则拒绝该视图。
         * 如果那里是深度图像也同样拒绝
         * （游戏的列表指明了它，没有备用缓冲区可替代）。 */
        if ((a < mem.deny_hi) && ((a + size) > mem.deny_lo)) {
            uint32_t s2 = 0;
            if (!v->spare) VIEW_DECLINE(5u);
            ff_mark(&v->map, v->spare, size);
            s2 = ff_spare(&v->map, size, mem.limit);
            if (!s2) VIEW_DECLINE(6u);
            if ((o >= a) && (o < a + size)) off = o - a;
            a = v->spare;
            b = s2;
        }
        for (i = 0; i < v->map.n_zimg; i++) {
            if ((v->map.zimg[i] < mem.deny_hi) && ((v->map.zimg[i] + size) > mem.deny_lo)) VIEW_DECLINE(7u);
        }
        if ((o >= a) && (o < a + size)) off = o - a;
        if (!line || (off % line) || (off > 8u * line)) off = 0;
        v->line_off = off;
        v->buf[0] = a;
        v->buf[1] = b;
    }
    /* 已加载状态的视频模式（加载器自己的四个寄存器），以及每帧的原点 */
    *(vu32 *)(VI_BASE + 0x00u) = st_hdr.vi[0];
    *(vu32 *)(VI_BASE + 0x08u) = st_hdr.vi[2];
    *(vu32 *)(VI_BASE + 0x30u) = st_hdr.vi[12];
    DPC_STATUS = (1u << 2);                     /* 解冻 RDP，无论此前留下什么状态 */
    rom_write_set(1u);                          /* 进度字写入卡带上的暂存 cfg */
    for (i = 0; i < v->map.n_rect; i++) {
        uint32_t pc = v->map.rect_pc[i] & 0x00FFFFFFu;
        vu32 *w0 = (vu32 *)(0xA0000000u | pc);
        v->rect_w0[i] = *w0;
    }
    for (i = 0; i < v->map.n_fog; i++) v->fog_w1[i] = *(vu32 *)(0xA0000000u | (v->map.fog_pc[i] + 4u));
    for (i = 0; i < v->map.n_orthom; i++) {
        uint32_t j;
        for (j = 0; j < 16u; j++) v->ortho_save[i][j] = *(vu32 *)(0xA0000000u | (v->map.ortho_addr[i] + 4u * j));
    }
    v->prev = 0xFFFFu;                          /* 进入时按住的按键不算作按下 */
    v->zoom = FX_ONE;
    v->roll = 0;
    v->r_stick = 0;
    v->msg_frames = 0;
    {
        uint32_t w = 0;                         /* 找到的 PC 命令字：只有新命令才算数
                                                 * （早先会话遗留的退出命令会立即结束面板视图） */
        if (pio_read(v->cfg_base + 0x9Cu, &w)) v->cmd_seq = w >> 24;
    }
    for (;;) {
        uint32_t buttons = 0, k, target, exit = 0;
        fx step = FF_STEP;
        if (pad_dma_poll(&buttons)) {
            int32_t sx = (int32_t)(int8_t)pif_stick_x, sy = (int32_t)(int8_t)pif_stick_y;
            uint32_t edge = buttons & ~v->prev;                     /* 本帧按下 */
            uint32_t up = v->prev & ~buttons;                       /* 本帧松开 */
            uint32_t r_held = buttons & 0x0010u;
            fx turn = FF_TURN;
            v->prev = buttons;
            if (edge & 0x4000u) exit = 1u;                          /* B */
            if (edge & 0x8000u) {                                   /* A：重置镜头（缩放、滚转、远平面）；按住 R 时只重置这些，否则也重置相机位置 */
                v->zoom = FX_ONE; v->roll = 0; v->far_x = 0;
                if (r_held) v->r_stick = 1u; else { v->yaw = v->pitch = 0; v->pos[0] = v->pos[1] = v->pos[2] = 0; }
            }
            if (edge & 0x0010u) v->r_stick = 0;
            if ((up & 0x0010u) && !v->r_stick) v->far_x ^= 1u;      /* 点按 R：远平面四倍远，再按恢复 */
            if ((edge & 0x1000u) && !v->msg_frames) {               /* Start：截取此视图的截图（上一张截图提示显示期间不可用） */
                v->msg = (view_shot() == ST_OK) ? "SCREENSHOT SAVED" : "SCREENSHOT FAILED";
                v->msg_frames = 45u;
            }
            if (edge & 0x0200u) { v->hud_off ^= 1u; view_apply_layers(); }   /* D-left：HUD 图层 */
            if (edge & 0x0100u) { v->fog_off ^= 1u; view_apply_layers(); }   /* D-right：雾效 */
            if (buttons & 0x0020u) { step *= 4; turn *= 4; }        /* L：快速 */
            if (buttons & 0x2000u) { step /= 4; turn /= 4; }        /* Z：慢速，用于构图 */
            if (sx > 8 || sx < -8) {
                if (r_held) { v->r_stick = 1u; v->roll -= sx * turn / 80; }   /* 按住 R：摇杆左右控制滚转（向右为顺时针倾斜） */
                else v->yaw -= sx * turn / 80;                      /* 摇杆向右则向右看 */
            }
            if (sy > 8 || sy < -8) {
                if (r_held) {                                       /* 按住 R：摇杆向前放大，向后缩小 */
                    v->r_stick = 1u;
                    v->zoom += (fx)(((int64_t)sy * v->zoom) / 4000);
                    if (v->zoom < FX_ONE / 4) v->zoom = FX_ONE / 4;
                    if (v->zoom > FX_ONE * 4) v->zoom = FX_ONE * 4;
                } else {
                    v->pitch += sy * turn / 80;
                }
            }
            if (buttons & 0x0008u) view_move(step, 0, 0);            /* C-up */
            if (buttons & 0x0004u) view_move(-step, 0, 0);           /* C-down */
            if (buttons & 0x0001u) view_move(0, step, 0);            /* C-right */
            if (buttons & 0x0002u) view_move(0, -step, 0);           /* C-left */
            if (buttons & 0x0800u) view_move(0, 0, step);            /* D-up */
            if (buttons & 0x0400u) view_move(0, 0, -step);           /* D-down */
        }
        if (view_pc_command()) exit = 1u;
        if (exit) {
            uint32_t t1 = c0_count();                               /* 在游戏轮询之前结束按键 */
            while ((c0_count() - t1) < (46875u * 1000u)) {
                if (!pad_dma_poll(&buttons) || !(buttons & 0x4000u)) break;
                vi_frz_service();
            }
            break;
        }
        if (v->pitch > FF_PITCH_MAX) v->pitch = FF_PITCH_MAX;
        if (v->pitch < -FF_PITCH_MAX) v->pitch = -FF_PITCH_MAX;
        ff_delta(v->yaw, v->pitch, v->roll, v->pos, v->delta);
        for (k = 0; k < v->map.n_persp; k++) {
            struct ff_persp *p = &v->map.persp[k];
            vu32 *dst = (vu32 *)(0xA0000000u | p->addr);
            const uint32_t *src = (const uint32_t *)(const void *)v->raw;
            ff_rebuild(p, v->delta, v->far_x ? p->far_i * 4 : 0, v->zoom, v->out);
            ff_mtx_encode(v->out, v->raw);
            for (i = 0; i < 16u; i++) dst[i] = src[i];
        }
        target = v->buf[v->cur];
        for (k = 0; k < v->map.n_cimg; k++) {
            struct ff_cimg *c = &v->map.cimg[k];
            if (c->addr != v->map.main_cimg) continue;
            {
                vu32 *w1 = (vu32 *)(0xA0000000u | (c->pc + 4u));
                *w1 = (*w1 & 0xFF000000u) | ((target - c->seg_base) & 0x00FFFFFFu);
            }
        }
        if (!view_zclear() || !view_task_run()) {
            {
                uint32_t w = 0;
                pio_read(v->cfg_base + 0x94u, &w);
                pio_write(v->cfg_base + 0x94u, w | 0x80000000u);   /* 结束，保留阶段 */
            }
            return ST_TIMEOUT;
        }
        if (v->msg_frames) {                    /* 将截图提示信息像游戏自身信息一样绘制到此帧 */
            struct ov_screen s;
            ov_screen_read(&s);
            s.fb = 0xA0000000u | target;
            if (ov_screen_ok(&s)) {
                uint32_t sc = s.scale, x = 22u * sc, y = s.height - 36u * sc;
                ov_text(&s, x + sc, y + sc, v->msg, ov_rgb(&s, 8, 8, 24));
                ov_text(&s, x, y, v->msg, ov_rgb(&s, 255, 220, 60));
            }
            v->msg_frames--;
        }
        vi_frz_base0 = target + v->line_off;    /* 隔行冻结会将场指向它 */
        vi_hold_field();                        /* 场起始 */
        if (!vi_frz_active) {
            *(vu32 *)(VI_BASE + 0x04u) = target + v->line_off;
        }
        if (v->buf[1] != v->buf[0]) v->cur ^= 1u;
        v->frames++;
        if ((v->frames & 7u) == 0) view_pc_report(0, 2u, 0);
    }
    view_pc_report(1u, 3u, 0);
    thumb_ready = 0;                            /* 面板的缩略图缓冲区原本属于我们 */
    return ST_OK;
}
