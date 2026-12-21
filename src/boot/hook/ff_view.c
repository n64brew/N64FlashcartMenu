/* ---- 冻结画面：在已加载的存档上查看画面，以及拍照暂停（SC64SS_VIEW） ------------------------
 * 读档后、游戏硬件初始化和恢复运行之前，逐场重新绘制存档图形任务生成的画面，并原地改写其透视
 * 投影矩阵，让手柄（或通过暂存配置备用字控制的 PC）驱动相机飞行。随后再次加载该存档，使 RAM
 * 和 RCP 恢复到存档原状，再像普通读档一样继续游戏。拍照暂停会先将当前游戏存入卡带临时槽，
 * 结束后再释放该槽。此处不会写入存储卡文件。通用部分（列表遍历和矩阵运算）位于 ff_core.c，
 * 并已通过主机端测试。 */
#include "ff_core.c"

#define SP_MEM_ADDR   (*(vu32 *)0xA4040000u)
#define SP_DRAM_ADDR  (*(vu32 *)0xA4040004u)
#define SP_RD_LEN     (*(vu32 *)0xA4040008u)

#define FF_STEP       (6 * FX_ONE)          /* 普通速度下每帧移动的世界单位 */
#define FF_TURN       1966                  /* 摇杆满量程时每帧旋转的弧度：0.03 */
#define FF_PITCH_MAX  (3 * FX_ONE / 2)      /* 俯仰上限：1.5 弧度 */
#define FF_TENTH_DEG  114                   /* 每 0.1 度对应的 16.16 弧度（PC 使用的单位） */
#define FF_MAX_REC    12u                   /* 从 RAM 扫描中保留的游戏任务记录数 */

struct ff_view {
    struct ff_map map;
    uint32_t task[16];
    fx yaw, pitch, pos[3];
    fx delta[4][4], out[4][4];
    uint8_t raw[64];
    uint32_t buf[2], cur, frames, cmd_seq, far_x, prev, line_off;
    fx zoom;                                /* 视野缩放：1.0 表示游戏原始视野 */
    fx roll;                                /* 绕视线轴的翻滚角 */
    uint32_t r_stick;                       /* 按住 R 期间摇杆是否移动（移动则不算轻点） */
    uint32_t msg_frames;                    /* 截图提示还需显示的帧数 */
    const char *msg;
    uint32_t spare;                         /* 画面任务不会触及的自有颜色缓冲区（0 表示没有） */
    uint32_t cfg_base;                      /* 卡带上的暂存配置，KSEG1 地址；PC 命令字存放在此 */
    uint32_t data_src, data_len;            /* RAM 中的微码数据段（原始副本，而非 yield 缓冲区） */
    uint32_t segtab_off;                    /* 此微码类别的 DMEM 段表偏移 */
    uint32_t segtab[16];                    /* 存档记录的段表；数据写入后需要恢复 */
    uint32_t seed_ok;                       /* DMEM 属于此任务（RSP 上次运行的任务），上述段表有效 */
    uint32_t src_ram;                       /* 任务记录来自 RAM；启动时将其 16 个字写入 DMEM 0xFC0 */
    uint32_t n_rec, rec[FF_MAX_REC];        /* RAM 中看起来有效的游戏任务记录（类型为 1） */
    uint32_t rec_cimg[FF_MAX_REC];          /* 每个任务列表使用的主颜色图像（0 表示未能正常遍历） */
    uint32_t hud_off, fog_off;              /* 图层控制：隐藏 2D 矩形和正交投影，并清零雾效字段 */
    uint32_t zc[16] __attribute__((aligned(16)));   /* 深度清除：自有的六条 RDP 命令（占用完整缓存行） */
    uint32_t width, height;                 /* 画面颜色图像的像素尺寸 */
    uint32_t rect_w0[FF_MAX_RECT];          /* 保存原始命令字，以便恢复 */
    uint32_t fog_w1[FF_MAX_FOG];
    uint32_t ortho_save[FF_MAX_ORTHO][16];
};
#define ffv (*(struct ff_view *)(void *)thumb_buf)              /* 查看画面期间 thumb_buf（9.6 KiB）处于空闲状态 */
typedef char ff_view_fits_thumb[(sizeof(struct ff_view) <= THUMB_BYTES) ? 1 : -1];

/* 写入暂存配置中的 PC 进度信息（+0x94：第 31 位表示完成，24..30 位为阶段，
 * 12..23 位为 RSP 的 PC，0..11 位为帧数）。 */
static void view_pc_report(uint32_t done, uint32_t stage, uint32_t pc) {
    pio_write(ffv.cfg_base + 0x94u, (done ? 0x80000000u : 0u) | ((stage & 0x7Fu) << 24) | ((pc & 0xFFFu) << 12) | (ffv.frames & 0xFFFu));
}

/* 为拍照暂停分配一个卡带临时槽：优先使用空闲槽，否则选择镜像传输未进行中的最久未使用槽
 *（遵循 card_bind 的规则）。清空其头部，并从卡带槽表中解除原卡存档的绑定（存档文件仍在卡上）；
 * 保持卡带槽表项空闲，不绑定任何卡上槽位，因此不会进行镜像，后续启动也不会将临时槽当作存档使用。 */
#if SC64SS_CARD_DIRECT
/* 卡带直连模式：临时数据保存在卡上的 <校验码>.stx 文件中（运行表位于闪存）；
 * st_view_live 置位期间，数据流会写入该文件。 */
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

/* 扫描 RAM 中游戏自己的任务记录：类型为 1、标志值较小，列表指针、代码和数据地址均像有效 RAM 地址，
 * 且长度适合 RSP；最多保留前 FF_MAX_REC 条。 */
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

/* 使用微码名称对应的类别（失败时尝试另一类）遍历 ffv.task；若任务记录属于当前 RSP 任务，
 * 则从 DMEM 读取段表作为初值；遍历正常结束时返回 1。 */
static uint32_t view_walk_task(struct ff_mem *mem, uint32_t seed) {
    struct ff_view *v = &ffv;
    uint32_t i, clean = 0;
    /* OS 读档时会转换以下八个地址字段（游戏自己的记录中可能是虚拟地址）：启动代码、正文、数据、
     * 堆栈、输出缓冲区及其末尾、显示列表、yield 缓冲区。 */
    for (i = 2; i < 16u; i += 2u) v->task[i] &= 0x1FFFFFFFu;
    v->task[11] &= 0x1FFFFFFFu;
    for (i = 0; i < 2u && !clean; i++) {
#if FF_CBFD
        uint32_t family = (i == 0) ? (ff_cbfd_text(mem, v->task[4]) ? FF_FAM_F3DEX2CBFD : FF_FAM_F3DEX2) : FF_FAM_F3D;
#else
        uint32_t family = (i == 0) ? FF_FAM_F3DEX2 : FF_FAM_F3D;   /* 由遍历结果验证编码类型 */
#endif
        uint32_t seg[16], k;
        uint32_t tab = (family == FF_FAM_F3D) ? FF_SEGTAB_F3D : FF_SEGTAB_F3DEX2;
        for (k = 0; k < 16u; k++) seg[k] = seed ? *(vu32 *)(0xA4000000u + tab + 4u * k) : 0u;
        clean = (uint32_t)ff_walk(mem, v->task[12], family, seg, &v->map);
    }
    return clean;
}

/* 查找启动时应加载的微码数据段。游戏将任务让给音频任务并恢复后，记录中的 data 字段可能指向 yield
 * 缓冲区（即 RSP 任务中途状态的快照）。原始数据副本位于 RAM 其他位置，可通过数据中的版本字符串定位：
 * 字符串在缓冲区中的偏移与它在数据段中的偏移相同；任务执行期间数据段开头会变化，但字符串不会。
 * 若无法找到，则尝试从具有相同微码正文、且 data 不指向 yield 缓冲区的游戏任务记录中查找。 */
#if SC64SS_CARD_DIRECT
/* 判断两处微码正文是否相同（游戏可能同时保留同一微码的两份副本，并在记录中交替引用，例如 Conker's）；
 * 比较前 64 字节。 */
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
#define view_same_text(a, b, limit) ((a) == (b))   /* 普通 hook 二进制空间不足，仍按地址判断 */
#endif

static void view_find_data(uint32_t limit) {
    struct ff_view *v = &ffv;
    const uint32_t *t = v->task;
    uint32_t ylo = t[14], yhi = t[14] + t[15];
    uint32_t needle[8], a, i, off = 0;
    v->data_src = t[6];
    v->data_len = (t[7] && (t[7] <= 0x800u)) ? t[7] : 0x800u;
    if (!t[14] || (t[6] != t[14]) || (t[6] + 0x800u > limit)) return;   /* 任务记录指向自身数据，并非 yield 缓冲区 */
    for (a = 0; a + 4u <= 0x800u; a += 4u) {
        if (*(const vu32 *)(0xA0000000u | (t[6] + a)) == 0x52535020u) { off = a; break; }   /* “RSP ” */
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

/* 本次运行超时退出（RSP 未停止或 RDP 一直未空闲）：后续读档后主机必须仍能继续运行。
 * 曾因《Conker's》面板中的自由镜头卡死：RSP 停在 PC 0，游戏再也等不到合适时机。此处清除停止操作
 * 可能触发的 SP 中断和深度清除留下的 DP 中断，等待 RDP 最多 50 ms；随后将 8 个字写入卡带缓冲区
 * +0xC00（邮箱区域，不会被数据流覆盖）供 PC 读取：'VABT'、超时时的 SP_STATUS、SP_PC、DPC_STATUS、
 * 任务记录提供的启动地址、src_ram | MI_INTR、IMEM[0] 和 IMEM[1]。 */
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
#define view_abort_diag(sps, pc) do { (void)(sps); (void)(pc); } while (0)   /* 普通 hook 二进制空间已满，暂不记录诊断 */
#endif

/* 再次运行画面任务，流程与 osSpTaskLoad 和 osSpTaskStartGo 完全一致：将任务记录写入 DMEM 0xFC0
 *（来自存档或 RAM；若上次运行从 yield 状态恢复，则修正其 data 字段），将启动微码写入 IMEM，设置 PC 为 0
 * 并启动。之后等待 RSP break 和 RDP 空闲，并清除两者产生的中断。 */
static uint32_t view_task_run(void) {
    struct ff_view *v = &ffv;
    const uint32_t *t = v->task;
    uint32_t t0, i;
    if (!view_sp_dma_wait()) return 0;
    if (v->src_ram) {
        for (i = 0; i < 16u; i++) *(vu32 *)(0xA4000FC0u + 4u * i) = t[i];   /* 为启动任务写入游戏记录 */
    }
    *(vu32 *)0xA4000FC4u &= ~1u;            /* 清除 OS_TASK_YIELDED：从头开始运行完整任务 */
    *(vu32 *)0xA4000FD8u = v->data_src;     /* 使用原始数据段，而不是 yield 缓冲区 */
    *(vu32 *)0xA4000FDCu = v->data_len;
    SP_MEM_ADDR = 0x1000u;                  /* IMEM 指令存储器 */
    SP_DRAM_ADDR = t[2];
    SP_RD_LEN = ((t[3] && (t[3] <= 0x1000u)) ? t[3] : 0xD0u) - 1u;
    if (!view_sp_dma_wait()) return 0;
    SP_PC_REG = 0;
    /* 清除 HALT、BROKE、SSTEP，设置 break 中断，并清除信号 0..2。 */
    SP_STATUS = (1u << 0) | (1u << 2) | (1u << 5) | (1u << 8) | (1u << 9) | (1u << 11) | (1u << 13);
    t0 = c0_count();
    while (!(SP_STATUS & SP_HALT)) {
        if ((c0_count() - t0) > 46875u * 250u) {
            uint32_t pc = SP_PC_REG, sps = SP_STATUS;
            SP_STATUS = (1u << 1);          /* 停止 RSP */
            view_abort_diag(sps, pc);       /* 向 PC 记录现场；SP/DP 中断已清除，并等待 RDP */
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

/* 覆盖画面大部分区域的填充命令即视为清屏（《Banjo-Tooie》画面带有黑边）。 */
static __attribute__((noinline)) uint32_t view_rect_is_clear(uint32_t i) {
    struct ff_view *v = &ffv;
    uint32_t d = v->map.rect_dim[i];
    return (v->map.rect_pc[i] & 0x80000000u) && ((d >> 16) * 4u >= v->width * 3u) && ((d & 0xFFFFu) * 2u >= v->height);
}

/* 每帧开始前通过自有的六条 RDP 命令清除深度图像。有些游戏通过绘制覆盖整个视野的天空来清除深度
 *（如《Banjo-Tooie》）；相机移动后没有天空覆盖的区域会残留上一帧的深度，导致几何体互相穿透。 */
static uint32_t view_zclear(void) {
    struct ff_view *v = &ffv;
    uint32_t *c = v->zc, w = v->width, h = v->height, t0, i;
    if (!v->map.n_zimg || !w || !h) return 1u;
    c[0] = 0xFF100000u | (w - 1u);            c[1] = v->map.zimg[0];      /* SETCIMG：16 位格式、画面宽度、深度图像地址 */
    c[2] = 0xED000000u;                        c[3] = ((w << 2) << 12) | (h << 2);   /* SETSCISSOR：(0,0)-(w,h) */
    c[4] = 0xEF300000u;                        c[5] = 0;                   /* SETOTHERMODE：填充周期 */
    c[6] = 0xF7000000u;                        c[7] = 0xFFFCFFFCu;         /* SETFILLCOLOR：最远深度 */
    c[8] = 0xF6000000u | (((w - 1u) << 2) << 12) | ((h - 1u) << 2); c[9] = 0;   /* FILLRECT：(0,0)-(w-1,h-1) */
    c[10] = 0xE9000000u;                       c[11] = 0;                  /* FULLSYNC：完整同步 */
    for (i = 0; i < 16u; i += 4u) __asm__ volatile("cache 0x19, 0(%0)" : : "r"(c + i) : "memory");   /* Hit_Writeback_D，写回四条缓存行 */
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

/* HUD 图层：除整屏清除外，所有 2D 矩形命令都改为 RDP 空操作；每个正交投影矩阵改成点（仅保留 w），
 * 使三角形面积为 0。图层恢复时还原原值。雾效图层则将雾效字段清零（乘数和偏移均为 0 时顶点不受雾效影响），
 * 结束后同样恢复原值。 */
static void view_apply_layers(void) {
    struct ff_view *v = &ffv;
    uint32_t i, j;
    for (i = 0; i < v->map.n_rect; i++) {
        uint32_t pc = v->map.rect_pc[i];
        if (view_rect_is_clear(i)) continue;                          /* 清屏命令不隐藏 */
        *(vu32 *)(0xA0000000u | pc) = v->hud_off ? 0u : v->rect_w0[i];   /* 操作码 0 在两类微码中均为空操作（F3DEX2 中 0xC0 并非空操作） */
    }
    for (i = 0; i < v->map.n_orthom; i++) {
        vu32 *m = (vu32 *)(0xA0000000u | v->map.ortho_addr[i]);
        for (j = 0; j < 16u; j++) m[j] = v->hud_off ? ((j == 7u) ? 0x00010000u : 0u) : v->ortho_save[i][j];
    }
    for (i = 0; i < v->map.n_fog; i++) {
        *(vu32 *)(0xA0000000u | (v->map.fog_pc[i] + 4u)) = v->fog_off ? 0u : v->fog_w1[i];
    }
}

/* 使用截图按键对应的流程截取当前视角：将画面写入暂存区并保存为 PNG；在此处启动并等待卡写入完成
 *（读档退出不会执行访问流程末尾的清理）；然后将文件填充量和数量写入暂存配置，菜单下次启动时据此整理截图。 */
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

/* 沿相机自身坐标轴移动（增量矩阵的列是原始视点空间中的相机轴）：前方为 -z，右方为 x，上方为 y。 */
static void view_move(fx fwd, fx right, fx up) {
    uint32_t i;
    for (i = 0; i < 3u; i++) {
        ffv.pos[i] += ff_mul(right, ffv.delta[i][0]) + ff_mul(up, ffv.delta[i][1]) - ff_mul(fwd, ffv.delta[i][2]);
    }
}

/* PC 命令字位于 +0x9C：24..31 位为序号，16..23 位为命令，低位为有符号数值。
 * 命令：1 偏航，2 俯仰（单位为 0.1 度），3 前进，4 右移，5 上移（单位），6 重置，
 * 7 退出，8 将远平面设为游戏值的四倍（1）或恢复游戏值（0）。 */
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

/*（开发诊断）查看器拒绝运行时会在 +0x94 报告检查结果：第 31 位表示完成，阶段为 0x10 + 检查编号。
 * 1 遍历异常；2 缺少代码或数据指针；3 无透视矩阵或颜色图像；4 不是当前显示画面；
 * 5/6 列表绘制到 hook 区域下方且没有备用缓冲区；7 深度图像位于该区域。 */
#define VIEW_DECLINE(n) return ST_BAD_STATE

#if FF_CBFD
/* 当 RSP 副本（DMEM 0xFC0）不是画面起点时，查找游戏中保存的画面任务记录。列表中途切换微码会改写
 * 副本中的代码和列表字段（《Conker's》每帧先运行 F3DEXBG，在第 178 条命令处切换到 F3DEX；此时副本
 * 指向第二个微码及切换后的命令，恢复任务后则可能指向第二个微码和列表起点）。重新运行需要使用游戏
 * 静态记录中的第一个微码、数据段和列表起点：其列表范围必须覆盖副本的列表指针，启动代码、输出缓冲区
 * 和 yield 缓冲区须与副本一致，data 字段不能指向 yield 缓冲区（OS 恢复任务时使用的工作副本会指向它），
 * 且代码或列表字段至少有一项与副本不同。若副本本身就是画面起点，则返回 FF_MAX_REC。 */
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
    v->cfg_base = CD_CFG_MIRROR;                /* 暂存副本位于闪存，PC 命令字存放在数据缓冲区 */
#else
    v->cfg_base = 0xA0000000u | (HOOK_STAGING_PI + ((uint32_t)(uintptr_t)&hook_cfg - 0x807D0000u));
#endif
    mem.base = (const uint8_t *)0xA0000000u;    /* 非缓存段：RSP 所见的已加载内存镜像 */
    mem.limit = image_len();
    if (borrowed_mode()) {
        mem.deny_lo = BORROW_LO;
        mem.deny_hi = BORROW_HI;
    } else {
        mem.deny_lo = 0x7C0000u;
        mem.deny_hi = 0x800000u;
    }
    view_scan_records(mem.limit);
    /* 遍历游戏的每条任务记录，记录其列表和画面绘制使用的颜色图像（交换用的第二个缓冲区必须是其中之一，
     * 其他区域无法确认是完整画面缓冲区）。随后确定画面任务：若 RSP 最近运行的是图形任务（DMEM 0xFC0）
     * 且列表遍历正常，就使用该任务；否则从游戏自己的任务记录中优先选择颜色图像正由 VI 显示的正常记录，
     * 若没有则使用第一条正常记录。 */
    {
        uint32_t r;
        for (r = 0; r < v->n_rec; r++) {
            const vu32 *rec = (const vu32 *)(0xA0000000u | v->rec[r]);
            for (i = 0; i < 16u; i++) v->task[i] = rec[i];
            /* 必须是完整画面的列表，不能是游戏内存中看似任务的零散数据（《Banjo-Kazooie》曾出现仅含
             * 两个三角形、并将垃圾数据作为颜色图像地址的列表）。 */
            v->rec_cimg[r] = (view_walk_task(&mem, 0) && v->map.n_persp && (v->map.commands >= 64u) && !(v->map.main_cimg & 7u))
                             ? v->map.main_cimg : 0u;
        }
    }
    for (i = 0; i < 16u; i++) v->task[i] = *(vu32 *)(0xA4000FC0u + 4u * i);
    if (v->task[0] == 1u) {
#if FF_CBFD
        uint32_t r = view_frame_record();
        if (r < FF_MAX_REC) {                   /* 画面开始于其他微码或列表前部：改用游戏任务记录 */
            const vu32 *rec = (const vu32 *)(0xA0000000u | v->rec[r]);
            for (i = 0; i < 16u; i++) v->task[i] = rec[i];
            clean = view_walk_task(&mem, 0) && v->map.n_persp;   /* 使用该任务自身的数据，不采用其他微码留下的 DMEM 段表 */
            if (clean) v->src_ram = 1u;
            else for (i = 0; i < 16u; i++) v->task[i] = *(vu32 *)(0xA4000FC0u + 4u * i);
        }
        if (!clean)
#endif
        {
            clean = view_walk_task(&mem, 1u) && v->map.n_persp;   /* 最近运行的是 2D 任务（如《Turok》的 HUD）：3D 画面记录在 RAM 中 */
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
    /* 将存档中的段表写入启动时将加载的数据副本（此处修改的是临时世界；退出时重新加载存档会恢复原始内容）。 */
    if (v->seed_ok) {
        for (i = 0; i < 16u; i++) *(vu32 *)(0xA0000000u | (v->data_src + v->segtab_off + 4u * i)) = v->segtab[i];
    }
    /* 使用两个颜色缓冲区：列表绘制的缓冲区 A，以及位于任务从不读取的内存中的自有缓冲区 S。遍历过程
     * 标记所有读取区域，包括任务自身区域、图像、hook 所在区和低地址页交界；S 放在最长空闲区的中部。
     * 每帧先在屏幕外绘制，完成后再显示。若直接绘制到电视正在扫描的缓冲区，画面会闪烁（《Banjo-Tooie》
     * 的天空会先覆盖整个视野，之后世界画面才绘制在上方）。若没有空间分配 S（例如内存仅 4 MiB 且游戏
     * 占用密集），则仍像以前一样只使用主颜色图像 A。游戏缓冲区的显示起点可能有偏移（如《Mario Kart》
     * 偏移一行）；该偏移是 VI 起始地址 O 在 A 中的位置，必须按整行计算且通常只有几行，并应用于两个缓冲区。 */
    {
        uint32_t w0 = 0, line, size, a = v->map.main_cimg, o = st_hdr.vi[1] & 0x00FFFFFFu, b = a, off = 0;
        const uint32_t *t = v->task;
        for (i = 0; i < v->map.n_cimg; i++) if (v->map.cimg[i].addr == a) w0 = v->map.cimg[i].w0;
        v->width = (w0 & 0xFFFu) + 1u;
        if (v->width != (st_hdr.vi[2] & 0xFFFu)) VIEW_DECLINE(4u);   /* 不是当前显示画面（《Episode I Racer》中 320 列列表对应 640 列 VI） */
        v->height = v->map.scissor_h ? v->map.scissor_h : ((v->width >= 400u) ? 480u : 240u);
        line = v->width * ((((w0 >> 19) & 3u) == 3u) ? 4u : 2u);
        size = line * v->height;
        for (i = 0; i < v->map.n_cimg; i++) ff_mark(&v->map, v->map.cimg[i].addr, size + 0x2000u);
        for (i = 0; i < v->map.n_zimg; i++) ff_mark(&v->map, v->map.zimg[i], size + 0x2000u);
        ff_mark(&v->map, t[2] & 0x00FFFFFFu, t[3]);   /* 启动地址可能包含卡带域标志位；RSP 只使用低 24 位 */
        ff_mark(&v->map, t[4], 0x1800u);          /* 代码及其覆盖段 */
        ff_mark(&v->map, v->data_src, 0x1000u);
        ff_mark(&v->map, t[8], t[9]);
        ff_mark(&v->map, t[10], (t[11] > t[10]) ? (t[11] - t[10]) : t[11]);   /* 输出缓冲区：t[11] 表示末尾地址或长度 */
        ff_mark(&v->map, 0, 0x10000u);
        ff_mark(&v->map, mem.deny_lo, mem.deny_hi - mem.deny_lo);
        v->spare = ff_spare(&v->map, size, mem.limit);
        if (v->spare) b = v->spare;
        /* 若显示列表的缓冲区位于 hook 所在区域（借用模式下是游戏放在 hook 下方的区域；常驻模式下是 RAM 顶部），
         * RDP 写入就会覆盖 hook（《Pokemon Stadium 2》将 640x480 缓冲区放在 RAM 顶部，查看器曾覆盖 hook 并导致主机冻结）。
         * 此时改用两个备用缓冲区绘制，并保留 VI 起始地址的行偏移；若无法同时分配两个缓冲区，则拒绝查看。
         * 若深度图像也位于该区域，同样拒绝运行（游戏列表明确引用它，无法用备用缓冲区代替）。 */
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
    /* 恢复已加载存档的视频模式（加载器保存的四个寄存器），并按帧设置显示起始地址。 */
    *(vu32 *)(VI_BASE + 0x00u) = st_hdr.vi[0];
    *(vu32 *)(VI_BASE + 0x08u) = st_hdr.vi[2];
    *(vu32 *)(VI_BASE + 0x30u) = st_hdr.vi[12];
    DPC_STATUS = (1u << 2);                     /* 无论进入时状态如何，都解除 RDP 冻结 */
    rom_write_set(1u);                          /* 进度字写入卡带上的暂存配置 */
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
    v->prev = 0xFFFFu;                          /* 进入时已按住的按键不视为新按下 */
    v->zoom = FX_ONE;
    v->roll = 0;
    v->r_stick = 0;
    v->msg_frames = 0;
    {
        uint32_t w = 0;                         /* 当前 PC 命令字；仅处理新命令
                                                 *（旧会话残留的退出命令曾导致查看器立即关闭） */
        if (pio_read(v->cfg_base + 0x9Cu, &w)) v->cmd_seq = w >> 24;
    }
    for (;;) {
        uint32_t buttons = 0, k, target, exit = 0;
        fx step = FF_STEP;
        if (pad_dma_poll(&buttons)) {
            int32_t sx = (int32_t)(int8_t)pif_stick_x, sy = (int32_t)(int8_t)pif_stick_y;
            uint32_t edge = buttons & ~v->prev;                     /* 本帧新按下的按键 */
            uint32_t up = v->prev & ~buttons;                       /* 本帧松开的按键 */
            uint32_t r_held = buttons & 0x0010u;
            fx turn = FF_TURN;
            v->prev = buttons;
            if (edge & 0x4000u) exit = 1u;                          /* B 键 */
            if (edge & 0x8000u) {                                   /* A：重置镜头（缩放、翻滚、远平面）；按住 R 时仅重置镜头，否则同时重置相机 */
                v->zoom = FX_ONE; v->roll = 0; v->far_x = 0;
                if (r_held) v->r_stick = 1u; else { v->yaw = v->pitch = 0; v->pos[0] = v->pos[1] = v->pos[2] = 0; }
            }
            if (edge & 0x0010u) v->r_stick = 0;
            if ((up & 0x0010u) && !v->r_stick) v->far_x ^= 1u;      /* 轻点 R：将远平面切换为四倍距离或恢复原值 */
            if ((edge & 0x1000u) && !v->msg_frames) {               /* Start：截取当前视角（上一张截图提示显示期间不可用） */
                v->msg = (view_shot() == ST_OK) ? "截图已存" : "截图失败";
                v->msg_frames = 45u;
            }
            if (edge & 0x0200u) { v->hud_off ^= 1u; view_apply_layers(); }   /* 左方向键：切换 HUD 图层 */
            if (edge & 0x0100u) { v->fog_off ^= 1u; view_apply_layers(); }   /* 右方向键：切换雾效 */
            if (buttons & 0x0020u) { step *= 4; turn *= 4; }        /* L：加速 */
            if (buttons & 0x2000u) { step /= 4; turn /= 4; }        /* Z：减速，便于精确调整镜头 */
            if (sx > 8 || sx < -8) {
                if (r_held) { v->r_stick = 1u; v->roll -= sx * turn / 80; }   /* 按住 R：左右推动摇杆可翻滚（向右推动为顺时针倾斜） */
                else v->yaw -= sx * turn / 80;                      /* 摇杆向右推动时视角向右转 */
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
            if (buttons & 0x0008u) view_move(step, 0, 0);            /* C 上 */
            if (buttons & 0x0004u) view_move(-step, 0, 0);           /* C 下 */
            if (buttons & 0x0001u) view_move(0, step, 0);            /* C 右 */
            if (buttons & 0x0002u) view_move(0, -step, 0);           /* C 左 */
            if (buttons & 0x0800u) view_move(0, 0, step);            /* 上方向键 */
            if (buttons & 0x0400u) view_move(0, 0, -step);           /* 下方向键 */
        }
        if (view_pc_command()) exit = 1u;
        if (exit) {
            uint32_t t1 = c0_count();                               /* 等待按键松开后再让游戏读取手柄 */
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
                pio_write(v->cfg_base + 0x94u, w | 0x80000000u);   /* 标记完成，并保留阶段编号 */
            }
            return ST_TIMEOUT;
        }
        if (v->msg_frames) {                    /* 将截图提示绘制到当前画面，效果与游戏图层相同 */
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
        vi_frz_base0 = target + v->line_off;    /* 隔行冻结时，将各场定位到对应位置 */
        vi_hold_field();                        /* 等待场起始 */
        if (!vi_frz_active) {
            *(vu32 *)(VI_BASE + 0x04u) = target + v->line_off;
        }
        if (v->buf[1] != v->buf[0]) v->cur ^= 1u;
        v->frames++;
        if ((v->frames & 7u) == 0) view_pc_report(0, 2u, 0);
    }
    view_pc_report(1u, 3u, 0);
    thumb_ready = 0;                            /* 缩略图缓冲区由查看器临时使用 */
    return ST_OK;
}
