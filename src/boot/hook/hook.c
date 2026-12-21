/* SC64SS 即时存档 hook：在真实 N64 的异常上下文中运行。
 *
 * 每次游戏发生异常时，entry.S 都会进入此处；此时菜单启动修补器安装的 Datel 引擎已经执行金手指代码。
 * 必须遵守以下规则：
 *   - EXL=1：运行期间游戏已暂停，其他代码不会启动 PI 操作。
 *   - 绝不能触发异常：仅访问经过验证的 KSEG0/KSEG1 RDRAM 和已知 KSEG1 IO；不使用 FPU、除法/取模、
 *     libc，也不使用自身栈以外的栈空间。
 *   - 仅当 PI_STATUS 空闲时访问 PI 总线，并设置超时；若卡带无响应，本次 tick 直接退出，不阻塞游戏。
 *   - 仅在 VI 中断时执行实际工作，并限制执行频率；空闲时开销为数微秒，活动时也远低于一帧。
 *
 * 功能：从游戏自己的 RAM joybus 区读取手柄状态，监视存档/读档/面板组合键；通过卡带 SDRAM 保存和恢复
 * 整机状态（下方的状态引擎），并将存档镜像到 SD 卡；绘制面板和提示文字（ss_overlay.c）；游戏冻结时
 * 通过 VI 场服务保持画面稳定。
 */

#include <stdint.h>

/* 来自早期常驻 RAM 版本的开发辅助功能（冻结表、滑行相机、记忆卡跟踪及其邮箱命令）默认也从开发构建中移除，
 * 除非显式启用；当前 hook 二进制距离 128 KiB 上限仅剩几 KiB。 */
/* SC64SS_CARD_DIRECT=1（build.sh 构建 hook64 blob）：用于游戏占满卡带 SDRAM（64 MiB）的卡带直连模式。
 * 暂存副本和启动表存放在卡带闪存中，索引和截图头部位于 RAM；游戏冻结时，状态和截图经数据缓冲区直接从 RAM
 * 写入存储卡文件，不使用卡带槽、镜像或借用内存布局（始终常驻），也不支持虚拟记忆卡。其他功能与普通 blob 相同。 */
#ifndef SC64SS_CARD_DIRECT
#define SC64SS_CARD_DIRECT 0
#endif
/* AI_REPLAY：存档时记录音频接口当下的 FIFO 状态（状态头 vi[14]：有效、满、忙标志及当前 DMA 剩余长度；
 * vi[15]：常驻 tick 记录的游戏常用缓冲区长度）；读档时以相同长度的静音块重放，尽量准确恢复音频状态。
 * 此功能是在排查《Pokemon Stadium 2》加载流式场景后无声时加入的（探测结果：连续 52 秒每个 tick 都空闲）；
 * 最终发现当时仍有卡带传输在运行，而借用模式的时机判断未检查此条件（monitor.S mt_why，现在原因码为 8）。
 * 单独重放音频状态并未解决问题。当前仅用于卡带直连构建：普通 blob 空间已满（先前调整 .bss 后才容纳得下）。 */
#define AI_REPLAY       SC64SS_CARD_DIRECT
#define AI_REC_VALID    0x20000000u
#define AI_REC_BUSY     0x40000000u
#define AI_REC_FULL     0x80000000u
#if SC64SS_CARD_DIRECT
#define CD_UNUSED __attribute__((unused))   /* 此模式不会调用卡带槽路径中的这些函数 */
#else
#define CD_UNUSED
#endif

typedef volatile uint32_t vu32;
typedef volatile uint16_t vu16;

#define MI_INTERRUPT    (*(vu32 *)0xA4300008u)
#define PI_STATUS       (*(vu32 *)0xA4600010u)

#define BRAM_BASE       0xBFFE0000u
#define VIHIST_BRAM     0xBFFE0EE0u  /* 借用模式：监视器 tick 保存的 VI 最近显示的三个画面缓冲区
                                      *（monitor.S VIHIST：+0 为最新项，+4、+8 为前两项；+0xC 为“VIH1”标记）；
                                      * 当前显示缓冲区延伸到 hook 区域时，面板可从中选择另一个缓冲区 */
#define SC64_REGS_BASE  0xBFFF0000u
#define SC64_IDENTIFIER (SC64_REGS_BASE + 0x0Cu)
#define SC64_KEY        (SC64_REGS_BASE + 0x10u)

#define SC64_SR_CMD     (SC64_REGS_BASE + 0x00u)
#define SC64_DATA0      (SC64_REGS_BASE + 0x04u)
#define SC64_DATA1      (SC64_REGS_BASE + 0x08u)
#define SC64_SR_CMD_ERROR (1u << 30)
#define SC64_SR_CPU_BUSY  (1u << 31)
#define SC64_CMD_CONFIG_SET 0x43u /* 'C' */
#define SC64_CFG_ROM_WRITE_ENABLE 1u

#define MI_INTR_MASK    (*(vu32 *)0xA430000Cu)
#define MI_MASK_PI      (1u << 4)
#define MI_MASK_CLR_PI  (1u << 8)
#define MI_MASK_SET_PI  (1u << 9)
#define MI_INTR_PI      (1u << 4)
#define PI_DRAM_ADDR    (*(vu32 *)0xA4600000u)
#define PI_CART_ADDR    (*(vu32 *)0xA4600004u)
#define PI_RD_LEN       (*(vu32 *)0xA4600008u) /* RDRAM -> 卡带 */
#define PI_WR_LEN       (*(vu32 *)0xA460000Cu) /* 卡带 -> RDRAM */
#define PI_STATUS_DMA_BUSY 1u
#define PI_STATUS_INTR  8u
#define PI_STATUS_W_RESET 1u
#define PI_STATUS_W_CLR_INTR 2u

/* v6：存档引擎检查、屏蔽并重新触发的 RCP 状态。 */
#define SP_STATUS       (*(vu32 *)0xA4040010u)
#define SP_SEMAPHORE_REG (*(vu32 *)0xA404001Cu)
#define SP_PC_REG        (*(vu32 *)0xA4080000u)
#define SP_HALT         (1u << 0)
#define SP_DMA_BUSY     (1u << 2)
#define SP_DMA_FULL     (1u << 3)
#define SP_CLR_INTR     (1u << 3)  /* 写入操作 */
#define SP_SET_INTR     (1u << 4)  /* 写入操作 */
#define DPC_START       (*(vu32 *)0xA4100000u)
#define DPC_END         (*(vu32 *)0xA4100004u)
#define DPC_CURRENT     (*(vu32 *)0xA4100008u)
#define DPC_STATUS      (*(vu32 *)0xA410000Cu)
#define DPC_CLR_XBUS    (1u << 0)  /* 写入此位：命令来自 RDRAM */
#define DPC_PIPE_BUSY   (1u << 5)
#define DPC_CMD_BUSY    (1u << 6)
#define DPC_DMA_BUSY    (1u << 8)
#define MI_INIT_MODE    (*(vu32 *)0xA4300000u)
#define MI_MODE_CLR_DP  (1u << 11)
#define MI_INTR_SP      (1u << 0)
#define MI_INTR_DP      (1u << 5)
#define MI_INTR_AI      (1u << 2)
#define VI_BASE         0xA4400000u
#define VI_CURRENT      (*(vu32 *)0xA4400010u)
#define AI_STATUS       (*(vu32 *)0xA450000Cu)
#define AI_DRAM_ADDR    (*(vu32 *)0xA4500000u)
#define AI_LEN          (*(vu32 *)0xA4500004u)
#define SI_STATUS       (*(vu32 *)0xA4800018u)
#define SI_DRAM_ADDR    (*(vu32 *)0xA4800000u)

#define SC64_V2_ID      0x53437632u /* “SCv2” */
#define KEY_RESET       0x00000000u
#define KEY_UNLOCK_1    0x5F554E4Cu
#define KEY_UNLOCK_2    0x4F434B5Fu

#if AI_REPLAY
#define HOOK_VERSION    15u /* 卡带直连模式：rcp[4] 保存当前音频采样率（'AR' << 16 | AI_DACRATE）。采样率由监视器在借用开始时对正在播放的 DMA 计时得出（无法计时或寄存器只写时为 0），读档后重新设置；其余版本说明见下方。 */
#else
#define HOOK_VERSION    14u /* 存档头部版本历史：14 = vi[14] 保存当前音频 FIFO（AI_REC_*：有效、满、忙和剩余长度），vi[15] 保存游戏常用缓冲区长度；读档时以静音重放（AI_REPLAY 构建会记录这些字段，之前 vi[14] 为 0）；13 = 捕获时 RDP 管线空闲，兼容会发送 full sync 的游戏（若旧存档捕获时管线忙，读档会执行该帧同步）；12 = 等待排空时机（reraise_sp：RR_HOLD，位 0/1 为期间挂起的中断，RR_RSP_RUN 表示从 RSP 状态等待处继续）；11 = RSP 标量寄存器（rsp_gpr：libdragon 游戏的 RSP 队列会在寄存器中保存当前位置）；10 = 将 RSP 存储器和 PC 作为区域 1 保存；9 = RDP 命令指针和 SP_PC（rcp[]）；8 = v2 格式（头部优先）；7 = PI/SI 地址寄存器、RCP 状态和存档中的时钟；6 = 初版存档。 */
#endif

#define ST_OK           0u
#define ST_BAD_CMD      2u
#define ST_BAD_ARGS     3u
#define ST_CART_STALL   4u
#define ST_BUSY         5u
#define ST_DMA_FAIL     6u
#define ST_NO_ROM_WRITE 7u
#define ST_NO_STATE     8u /* v6：槽位中没有存档 */
#define ST_BAD_STATE    9u /* v6：存档属于另一 ROM */
#define ST_TIMEOUT      10u /* 等待 STATE_WAIT_MAX 帧仍未找到安全时机 */
#define ST_NO_ROOM      12u /* 截图：最后一个存档槽上方没有卡带空间（11 = ST_SD_FAIL） */
#define ST_NEEDS_RESIDENT 13u /* 存档时启用了慢动作（7.75 MiB 镜像），但加载时未启用：必须使用常驻 hook
                               * 才能加载（借用模式恢复了线程中途状态，游戏会冻结） */

/* ROM 之后的卡带 SDRAM（PI 地址）。build.sh 将这些布局导出到菜单侧（hook_blob.h）；菜单依据 ROM 大小
 * 安排存档槽：
 *   ROM 末尾（按 1 MiB 对齐）..0x13F60000：存档槽，每槽 STATE_SLOT_LEN 字节
 *   0x13F60000..0x13F80000：hook 暂存副本（启动修补器和重装存根会将其复制到 RDRAM；blob 最大 128 KiB，
 *                            RDRAM 常驻地址为 0x807D0000..0x807F0000）
 *   0x13F80000..0x13F81000：截图文件运行表（SHOT_TABLE_PI，由菜单写入）
 *   0x13F81000..0x13F82000：截图文件头部块（SHOT_HDR_PI；菜单启动时写入，hook 更新数量和条目并回写文件）
 *   0x13F82000..0x13F90000：存档槽扇区映射表（SLOT_MAPS_PI：“SLM1”、N、N 个偏移字及打包映射表；菜单启动时写入）
 *   0x13F90000..0x13F90010：借用内存模式下记忆卡存根跳转到监视器服务的跳板（必须位于 64 KiB 边界内，
                            通过一条 lui 即可访问；由 pak_stub_place 写入）
 *   0x13F90010..0x13F91000：空闲
 *   0x13F91000..0x13F92000：存档槽索引（SLOT_INDEX_PI；菜单启动时从文件写入，hook 在游戏中维护）
 *   0x13F92000..0x13F96000：面板缩略图使用的文件头部和删除标记扇区（SLOT_SCRATCH_PI）
 *   0x13F96000..0x13FA0000：面板中文字库
 *   0x13FA0000..0x13FA3000：libdragon ROM 启动所需数据：存根、修补器副本和引擎副本（cheats.h）
 *   0x13FA3000..0x13FA4000：虚拟 Controller Pak 的块 CRC 表（VPAK_CRC_PI；每 32 字节块一个字，由菜单启动时计算，
                            监视器写入路径更新，读取时直接使用而不必由卡带 CPU 循环计算 CRC）
 *   0x13FA4000..0x13FB0000：空闲
 *   0x13FB0000..0x13FB8000：虚拟 Controller Pak 镜像（32 KiB）
 *   0x13FB8000..0x13FB9000：对应 SD 文件的运行表（菜单写入）
 *   0x13FB9000..0x13FB9100：借用内存模式下记忆卡控制块（VPAK_CTL_PI）
 *   0x13FBA000..0x13FBE000：借用内存模式下从卡带原地运行的监视器（16 KiB：+0x1200 为记忆卡服务端，
                            +0x2200 为读档收尾代码，+0x3000 为安装器）
 *   0x13FBE000..0x13FBE400：监视器使用的已加载存档 CPU 上下文（+0x220 保存借用期间游戏的 Count/Compare）
 *   0x13FC0000..0x13FE0000：借用内存模式下 hook 常驻区域的暂存备份（128 KiB）
 *   0x13FE0000..0x14000000：SC64 SRAM/FlashRAM 存档区，禁止触碰。
 * 存档槽数量：ROM 不超过 8 MiB 时 7 个，不超过 16 MiB 时 6 个，32 MiB 时 4 个，40 MiB 时 3 个
 *（《Paper Mario》），64 MiB 时没有。 */
#define HOOK_STAGING_PI 0x13F60000u
#define HOOK_HOME_OFF   0x007D0000u /* hook 在 RDRAM 中的区域（常驻模式时驻留于此；借用模式时临时占用） */
#define FRAME_STASH_PI  0x13E20000u  /* 面板下方画面的暂存区，位于 hook 暂存区之前，大小 1.25 MiB（640x480x4
                                     * 画面约 1.2 MiB；原先 0x13F80000 处的 192 KiB 无法容纳 Racer 的
                                     * 640x237x2 缓冲区，导致从面板存档时把面板一起存入）。菜单会将存档槽限制在此地址以下。 */
#define FRAME_STASH_LEN 0x00140000u
#define SHOT_TABLE_PI   0x13F80000u  /* 截图文件的运行表，由菜单写入 */
#define SHOT_HDR_PI     0x13F81000u  /* 截图文件头部块（4 KiB）：标记、ROM 校验码、数量、容量、填充量，
                                      * 以及每张截图的条目（首扇区、长度）；菜单启动时写入，hook 更新后复制到扇区 0 */
#define SHOT_HDR_SECTORS 8u
#define SHOT_ENTRIES_MAX 508u        /* (4096 - 32) / 8 */
#define SD_MAGIC_SHOT   0x53484354u  /* “SHCT”：截图文件头部标记，后面跟随 ROM 校验码 */
/* 存档槽：游戏在存储卡上的文件列表，每个文件对应一个卡上槽位 n，数量不限；卡带槽
 *（hook_cfg.slots，根据 ROM 大小分配）作为这些文件的缓存。菜单启动时写入扇区映射和索引。 */
#define SLOT_MAPS_PI    0x13F82000u  /* “SLM1”、N、N 个偏移字，随后为打包映射表（每个表以“SDR1”标记） */
#define SLOT_MAPS_LEN   0x0000E000u
#define SLOT_INDEX_PI   0x13F91000u  /* “SLX1”、N、K、标志位、LRU 计数器；+0x40 为卡带槽表，+0x80 为存储卡槽表 */
#define SLOT_SCRATCH_PI 0x13F92000u  /* 面板缩略图临时读取的文件头（16 KiB）以及删除标记扇区 */
#define CARD_SLOTS_MAX  256u
#define SLX_MAGIC       0x534C5831u  /* "SLX1" */
#define SLM_MAGIC       0x534C4D31u  /* "SLM1" */
#define SLX_LRU         0x10u
#define SLX_CART        0x40u        /* K 项，每项为 {存储卡槽 + 1（0 表示空闲），LRU} */
#define SLX_CARD        0x80u        /* N 项，每项为 {状态、日期、时间}；状态为头部标志（0 表示空）|（卡带槽 + 1）<<8 */
#define SLX_NONE        0xFFFFFFFFu
#define SLX_RESIDENT    0x10000u     /* 状态字第 16 位：7.75 MiB 镜像，存档时启用了慢动作 */
#define VPAK_PI         0x13FB0000u
#define VPAK_CRC_PI     0x13FA3000u  /* 块 CRC 表（monitor.S mp_read；每 32 字节块一个字，共 4 KiB） */
#define VPAK_CTL_PI     0x13FB9000u  /* 借用模式下的记忆卡控制块（monitor.S PAK_CTL_*）：“VPK1”、状态、脏标记、
                                      * bank 字节、站点方案/地址/字数；+0x38 为实时状态字：端口及插入状态（PAK_LIVE_*） */
#define MON_PAK_OFF     0x00001200u  /* 监视器记忆卡服务端（monitor.ld .pak）；RAM 存根跳转到此处 */
#define MON_EPIL_OFF    0x00002200u  /* 监视器读档收尾代码（mon_epi_load）；borrow_load_exit 跳转到此处 */
#define PAK_STUB_ADDR   0x80000060u  /* 向量页中的存根位置：8 个字，地址 0x060..0x080 */
#define PAK_STUB_JR     0x80000118u  /* 存根末尾的 jr/nop；门控安装后由 lowpage.S lp_tramp 占用 */
#define PAK_DEFER_ADDR  0x800003F4u  /* 存根延迟标志（monitor.S D_DEFER；启动时清零） */
#define MON_PAKTRAMP_PI 0x13F90000u  /* 跳转到服务端的卡带跳板：lui/ori/jr/nop */
#define MON_PAKTRAMP_KSEG1 (0xA0000000u | MON_PAKTRAMP_PI)
/* 借用 RAM 模式（游戏使用全部 8 MiB）：监视器从卡带原地运行；每次操作期间，hook 的 128 KiB 常驻区会暂存于此。 */
#define MONITOR_PI      0x13FBA000u
#define MONITOR_LEN     0x00004000u
#define MONITOR_KSEG1   (0xA0000000u | MONITOR_PI)
#define STASH_PI        0x13FC0000u
#define STASH_LEN       0x00020000u
#define CTX_PI          0x13FBE000u  /* 监视器读档收尾代码使用的已加载存档 CPU 上下文 */
/* 卡带直连模式（SC64SS_CARD_DIRECT，用于 64 MiB ROM）：卡带闪存的“ROM 扩展”区（PI 0x14000000 起；
 * 此处只读，菜单启动时负责写入）中，第一个 128 KiB 块保存暂存副本，第二个块保存启动表；状态镜像通过
 * 数据缓冲区（BlockRAM，PI 0x1FFE0000 起）中的 4 KiB 窗口流式传输，每条命令处理 8 个扇区。 */
#define CD_STAGING_PI   0x14000000u  /* 块 0：写入配置后的 hook blob，启动修补器从此处读取 */
#define CD_MAPS_PI      0x14020000u  /* 块 1：存档槽扇区映射表（“SLM1”及 SLOT_MAPS_LEN 字节数据） */
#define CD_SHOT_TABLE_PI 0x1402E000u /* 截图文件运行表（“SDR1”及后续数据） */
#define CD_INDEX_PI     0x1402F000u  /* 菜单构建的存档槽索引，首个 tick 时复制到 RAM */
#define CD_SHOT_HDR_PI  0x14030000u  /* 菜单写入的截图文件头部块（RAM 中也有副本） */
#define CD_SCRATCH_TABLE_PI 0x14031000u /* 自由镜头临时文件运行表（<校验码>.stx，标记槽位 CD_SCRATCH_N） */
#define CD_WIN_PI       0x1FFE1000u  /* 流式传输窗口：数据缓冲区的第二个 4 KiB（第一个用于邮箱） */
#define CD_WIN_SECTORS  8u
#define CD_CFG_MIRROR   0xBFFE0E00u  /* PC 读取的 hook_cfg 副本（数据缓冲区内 192 字节；查看器进度和命令字
                                      * 存放在此处，而非闪存暂存副本中） */
#define CD_SCRATCH_N    0xFFFFu      /* 临时文件使用的标记槽位编号 */
/* 卡带借用布局（64 MiB ROM 且游戏使用全部 RAM）：监视器在闪存表所在块内原地运行；hook 常驻区经由窗口
 * 暂存到存储卡文件（monitor.S CARD_STASH；文件首扇区记录在闪存表中）；读档收尾上下文和配置镜像位于数据缓冲区。 */
#define CD_MONITOR_PI   0x14038000u  /* 监视器在闪存中的位置（16 KiB；+0x3000 必须与其位于同一 64 KiB 页） */
#define CD_MONITOR_KSEG1 0xB4038000u
#define CD_STASH_INFO_PI 0x14032000u /* “STSH”、暂存文件的首扇区及扇区数（256） */
#define CD_CTX_PI       0x1FFE0500u  /* 监视器使用的已加载存档 CPU 上下文（0x23C 字节：+0x234 为 AI 字，+0x238 为 PI 中断；
                                      * +0x23C/+0x240 为 AI 时序，由 monitor.S mon_airate 使用） */
#define CD_CTX_KSEG1    0xBFFE0500u
#define CD_CFG_MIRROR_PI 0x1FFE0E00u /* 配置镜像的 PI 地址，由菜单启动时写入 */
#define CD_CB_FLAGS     0xBFFE0EC0u  /* 监视器标志字（第 0 位表示存储卡已初始化） */
#define CD_TOKEN        1u           /* card_bind 返回此值而非卡带地址；实际数据通过 st_card 标识 */
#define VPAK_LEN        0x00008000u
#define DMA_TIMEOUT_TICKS (46875u * 40u) /* 40 ms */
#define CMD_TIMEOUT_TICKS (46875u * 5u)  /* SC64 MCU 命令超时：5 ms */

/* 诊断信息：位于 RDRAM 中、不依赖 PI 的阶段标记；引擎跟踪会在下次异常时报告
 *（1/2/6 由 entry.S 设置）。 */
static uint32_t tr_stage_unused;                 /* C 侧阶段标记仅用于开发诊断；entry.S 保留自己的标记 */
#define TR_STAGE        tr_stage_unused

#define CAUSE_EXC_MASK  0x7Cu
#define CAUSE_IP2_RCP   (1u << 10)
#define CAUSE_IP4_PRENMI (1u << 12)
#define MI_INTR_VI      (1u << 3)

/* COUNT 计数频率为 46.875 MHz：187500 tick = 4 ms，93750 tick = 2 ms。 */
#define RATE_LIMIT_TICKS 187500u
#define PI_TIMEOUT_TICKS 93750u

static volatile uint32_t reentry = 0;
static uint32_t last_count = 0;
static uint32_t ticks = 0;
static uint32_t epoch = 0;
static uint32_t cart_stalled = 0; /* PI 超时后置位；下一个 tick 再试 */

static uint32_t dbg_entries = 0;
static uint32_t dbg_gate_pass = 0;
static uint32_t dbg_unlock_ok = 0;
static uint32_t dbg_unlock_fail = 0;
static uint32_t dbg_last_cause = 0;
static uint32_t flt_cause = 0, flt_epc = 0, flt_bad = 0, flt_count = 0, flt_n = 0;   /* 最近一次实际故障信息 */
static uint32_t dbg_last_mi = 0;
static uint32_t dbg_last_pi = 0;

static uint32_t rom_write_enabled = 0; /* 由本程序设置的 SC64 ROM_WRITE_ENABLE 状态 */
static uint32_t snap_active = 0;       /* PC 快照/上传正在进行（开发构建使用；否则为 0） */
static uint32_t st_pending;           /* v6：等待安全中断时机的存档/读档请求（定义见下文） */
#define SPEED_STEP      0xFFu
static uint32_t speed_div = 1;        /* 慢动作：每个游戏帧显示的场数（1 为正常；SPEED_STEP 表示逐帧） */
static uint32_t speed_sel = 0;        /* 面板选择的速度表索引 */
static uint32_t step_prev = 0xFFFFu;  /* 逐帧模式：本地手柄轮询上次读取的按键字 */
static uint32_t step_run = 0;         /* 逐帧模式：当前步进已运行的 tick 数（0 表示暂停等待） */
static uint32_t step_origin = 0;      /* 开始步进时显示缓冲区的地址 */
static uint32_t step_held = 0;        /* 逐帧按键已按住的轮询次数（用于按住连发） */
static uint32_t slow_sound = 0;       /* 慢动作音频：0 降低音调（DAC 随游戏减速），1 保持音调（声音会间断） */


static inline uint32_t c0_cause(void) {
    uint32_t v;
    __asm__ volatile("mfc0 %0, $13" : "=r"(v));
    return v;
}

static inline uint32_t c0_count(void) {
    uint32_t v;
    __asm__ volatile("mfc0 %0, $9" : "=r"(v));
    return v;
}

static inline uint32_t c0_status(void) {
    uint32_t v;
    __asm__ volatile("mfc0 %0, $12" : "=r"(v));
    return v;
}

static inline uint32_t c0_epc(void) {
    uint32_t v;
    __asm__ volatile("mfc0 %0, $14" : "=r"(v));
    return v;
}

static inline uint32_t c0_badvaddr(void) {
    uint32_t v;
    __asm__ volatile("mfc0 %0, $8" : "=r"(v));
    return v;
}

static inline uint32_t c0_compare(void) {
    uint32_t v;
    __asm__ volatile("mfc0 %0, $11" : "=r"(v));
    return v;
}

static inline void c0_set_count(uint32_t v) {
    __asm__ volatile("mtc0 %0, $9" : : "r"(v));
}

static inline void c0_set_compare(uint32_t v) {
    __asm__ volatile("mtc0 %0, $11" : : "r"(v));
}

static inline void c0_set_entryhi(uint32_t v) {
    __asm__ volatile("mtc0 %0, $10" : : "r"(v));
}

static inline uint32_t c0_watchlo(void) {
    uint32_t v;
    __asm__ volatile("mfc0 %0, $18" : "=r"(v));
    return v;
}

static inline void c0_set_watchlo(uint32_t v) {
    __asm__ volatile("mtc0 %0, $18" : : "r"(v));
}

static inline void c0_set_cause(uint32_t v) {
    __asm__ volatile("mtc0 %0, $13" : : "r"(v));
}

#define SEC_T0()    do { } while (0)
#define SEC_END(m)  do { } while (0)

static uint32_t rom_write_set(uint32_t on);   /* 在下方与 SC64 命令一同定义 */

/* ---- 冻结期间的 VI ----------------------------------------------------------
 * 隔行模式（如《Turok 2》的高分辨率模式）需要在每场重新设置 VI：游戏的 VI 管理器会为奇数场写入不同的
 * V_START、V_BURST、Y_SCALE 和 ORIGIN（向下偏移一行），使奇数场扫描线位于偶数场之间。若冻结两秒期间
 * 不更新寄存器，其中一场会偏移一行，整个存档、读档或面板操作期间画面都会以 60 Hz 抖动。hook 在每个
 * VI 中断 tick 中记录刚结束场对应的寄存器组（hook 在 VI 管理器之前运行，因此寄存器仍保留该组设置），
 * 并按 libultra 对照表的方式使用 VI_CURRENT 场标志索引；游戏冻结时，每进入新场就写入相应寄存器。
 * ORIGIN 在冻结时显示的完整缓冲区周围交替，行偏移通过连续两场显示同一缓冲区时计算；在确认偏移前，
 * 两场都会显示偶数行。每次冻结都在场起始处结束，以便游戏的 VI 处理程序从此处继续执行。 */
#define VI_CTRL_SERRATE 0x40u
static uint32_t vi_fld[2][4] = {{0}};         /* [场]：V_START、V_BURST、Y_SCALE、INTR（显式初始化，避免进入 .bss） */
static uint32_t vi_fld_origin[2] = {0};
static uint32_t vi_fld_seen = 0;              /* 自 SERRATE 启用后，已记录 vi_fld[f] 的场标志位 */
static int32_t vi_fld_lineoff = 0;            /* ORIGIN（场 1）- ORIGIN（场 0） */
static uint32_t vi_fld_line = 0;              /* 计算该偏移时使用的扫描行字节数 */
static uint32_t vi_frz_frozen = 0;            /* 当前是否正在冻结 */
static uint32_t vi_frz_active = 0, vi_frz_base0 = 0;
static uint32_t vi_frz_prev = 0;              /* 冻结期间最近读取的扫描行（回绕表示进入新场） */
static uint32_t vi_frz_count = 0;             /* 当前冻结期间已调整显示方向的场数 */
static uint32_t frz_count0 = 0, frz_compare0 = 0;   /* 冻结开始时游戏的时钟计数 */
#if AI_REPLAY
static uint32_t ai_moment = 0;        /* 本次异常进入时游戏留下的音频 FIFO 状态（AI_REC_*） */
static uint32_t frz_ai0 = 0;          /* 冻结开始时的音频 FIFO 状态（面板暂停游戏时音频仍会继续播放） */
static uint32_t ai_len_typ = 0;       /* 游戏常用缓冲区长度：tick 观察到的最大剩余长度，并随时间递减 */
static uint32_t ai_len1 = 0, ai_len2 = 0;   /* 读档时用于静音重放的 DMA 长度：第一段和第二段（0 表示无） */
static uint32_t ai_rate_bytes = 0, ai_rate_ticks = 0;   /* 监视器在借用开始时对正在播放 DMA 的计时（CTX+0x23C/+0x240） */

/* v15：将计时结果转换为 AI_DACRATE 并写入存档（'AR' << 16 | DACRATE；计时过短或结果超范围时为 0）。
 * 以主机电视制式对应的 AI 时钟除以采样率，并像慢动作采样测量（ai_measure_now）一样，将 1.5% 范围内的
 * 采样率归整到标准值，最后按 osAiSetFrequency 的方式取整。 */
static uint32_t ai_rate_word(uint32_t bytes, uint32_t ticks) {
    if ((bytes < 256u) || (bytes > 0xFFFFu) || (ticks < 46875u * 2u)) return 0u;   /* 少于 2 ms，计时精度不足 */
    uint32_t q = bytes * 46875u;                         /* 每秒字节数 = bytes * 46,875,000 / ticks（Count 频率为 46.875 MHz） */
    uint32_t bps = (q / ticks) * 1000u + ((q % ticks) * 1000u) / ticks;
    uint32_t rate = bps / 4u;                            /* 立体声 16 位采样 */
    static const uint32_t rates[8] = {8000u, 11025u, 16000u, 22050u, 24000u, 32000u, 44100u, 48000u};
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t diff = (rate > rates[i]) ? (rate - rates[i]) : (rates[i] - rate);
        if (diff * 200u <= rates[i] * 3u) {
            rate = rates[i];
            break;
        }
    }
    if ((rate < 4000u) || (rate > 64000u)) return 0u;
    uint32_t tv = *(vu32 *)0x80000300u;                  /* osTvType：0 PAL、1 NTSC、2 MPAL */
    uint32_t clock = (tv == 0u) ? 49656530u : ((tv == 2u) ? 48628316u : 48681812u);
    uint32_t d = (clock + rate / 2u) / rate;             /* 分频值；寄存器写入该值减一 */
    return 0x41520000u | ((d - 1u) & 0xFFFFu);
}
#endif
/* v12：冻结等待（state_hold）。在垂直消隐期间等待 RSP 和 RDP 完成工作；记录期间到达的中断线及等待开始时
 * 游戏时钟，冻结结束时恢复时钟，使等待时间看起来属于冻结过程。 */
#define RR_SP           1u          /* 重新触发 SP 中断线（单独置位表示时机来自 SP） */
#define RR_DP           2u          /* 重新触发 DP 中断线（单独置位表示时机来自 DP） */
#define RR_HOLD         0x10u       /* VI 时机通过等待排空；位 0/1 表示等待期间挂起的中断 */
#define RR_RSP_RUN      0x20u       /* RSP 停在状态轮询处；恢复时从轮询首条指令继续 */
#define RR_PI           0x40u       /* 卡带直连：等待了游戏尚未处理的卡带传输完成（游戏等待处 PI 线有效；见 monitor.S mt_why）；读档后重新触发 */
#define RR_VI           0x80u       /* 与 RR_PI 同时置位：VI 中断线也有效，该 VI 事件属于此时机 */
#define HOLD_TICKS      (46875u * 90u)   /* 单次等待上限：约五帧半 */
#define HOLD_SIG_TICKS  (46875u * 4u)    /* 状态轮询超过此时长且中断挂起时，说明 CPU 正在等待 */
#define HOLD_TRIES      4u          /* 每个请求最多等待次数；之后沿用原有普通等待方式 */
static uint32_t st_hold = 0;         /* 当前捕获时机的 RR_* 标志（0 表示未等待） */
static uint32_t st_hold_tries = 0;
static uint32_t hold_clock = 0, hold_count0 = 0, hold_compare0 = 0;
static uint32_t rsp_loop_pc = 0;     /* 等待期间在 RSP 状态循环内暂停的程序计数器：循环首条指令 */
static uint32_t vi_frz_ended = 0;                    /* 本 tick 结束了冻结：对齐恢复时机 */
#define DBG_VI(x)

static uint32_t vi_line_bytes(uint32_t ctrl) {
    return (*(vu32 *)(VI_BASE + 0x08u) & 0xFFFu) * (((ctrl & 3u) == 3u) ? 4u : 2u);
}

/* 在 VI 中断 tick 中、游戏中断处理程序运行之前执行。 */
static void vi_fld_record(void) {
    uint32_t ctrl = *(vu32 *)VI_BASE;
    if (!(ctrl & VI_CTRL_SERRATE)) {
        vi_fld_seen = 0;
        return;
    }
    DBG_VI(dbg_vi_tick = VI_CURRENT;)
    uint32_t f = (VI_CURRENT & 1u) ^ 1u;
    vi_fld[f][0] = *(vu32 *)(VI_BASE + 0x28u);
    vi_fld[f][1] = *(vu32 *)(VI_BASE + 0x2Cu);
    vi_fld[f][2] = *(vu32 *)(VI_BASE + 0x34u);
    vi_fld[f][3] = *(vu32 *)(VI_BASE + 0x0Cu);
    vi_fld_origin[f] = *(vu32 *)(VI_BASE + 0x04u) & 0x00FFFFFFu;
    vi_fld_seen |= 1u << f;
    if (vi_fld_seen == 3u) {
        int32_t d = (int32_t)vi_fld_origin[1] - (int32_t)vi_fld_origin[0];
        int32_t line = (int32_t)vi_line_bytes(ctrl);
        if (line && ((d == line) || (d == -line))) {
            vi_fld_lineoff = d;
            vi_fld_line = (uint32_t)line;
        }
    }
}

/* 按游戏在 VI 中断时的方式，将 VI 指向第 f 场。 */
static void vi_frz_aim(uint32_t f) {
    *(vu32 *)(VI_BASE + 0x28u) = vi_fld[f][0];
    *(vu32 *)(VI_BASE + 0x2Cu) = vi_fld[f][1];
    *(vu32 *)(VI_BASE + 0x34u) = vi_fld[f][2];
    *(vu32 *)(VI_BASE + 0x0Cu) = vi_fld[f][3];
    if (vi_frz_base0) {
        *(vu32 *)(VI_BASE + 0x04u) = vi_frz_base0 + (f ? (uint32_t)vi_fld_lineoff : 0u);
    }
    vi_frz_count++;
}

/* 半行计数器回绕后，等待游戏 VI 中断触发的半行位置，以便在与游戏相同的相位读取场标志。 */
static uint32_t vi_wait_intr_line(void) {
    uint32_t intr = (vi_fld[0][3] & 0x3FFu) >> 1;
    uint32_t t0 = c0_count();
    while (((VI_CURRENT >> 1) < intr) && ((c0_count() - t0) < (46875u / 2u))) {
    }
    return VI_CURRENT;
}

/* 游戏冻结期间，从各个等待循环调用：到达新场时，在游戏原本会设置 VI 的时机配置该场。 */
static void vi_frz_service(void) {
    if (!vi_frz_active) return;
    uint32_t cur = VI_CURRENT;
    DBG_VI(if ((cur & 1u) != dbg_vi_lastbit) { dbg_vi_lastbit = cur & 1u; dbg_vi_flip = cur; })   /* 调试探测：记录场标志翻转位置 */
    uint32_t line = cur >> 1;
    if (line >= vi_frz_prev) {
        vi_frz_prev = line;
        return;
    }
    DBG_VI(dbg_vi_wrap = (vi_frz_prev << 16) | cur;)
    cur = vi_wait_intr_line();
    DBG_VI(dbg_vi_intr = cur;)
    vi_frz_prev = cur >> 1;
    vi_frz_aim(cur & 1u);
}

/* at_vi：若为真，冻结从 VI 中断开始，此时游戏本应设置当前场；否则冻结从场中途开始，VI 已设置完毕。 */
#define AI_DG_EV(i, v)
#define AI_DG_KICK(v)

static void vi_frz_begin(uint32_t at_vi) {
    uint32_t ctrl = *(vu32 *)VI_BASE;
    vi_frz_frozen = 1;
    frz_count0 = hold_clock ? hold_count0 : c0_count();     /* 若捕获时等待过，则使用等待开始时的时钟 */
    frz_compare0 = hold_clock ? hold_compare0 : c0_compare();
#if AI_REPLAY
    frz_ai0 = ai_moment;                                    /* 捕获时机对应的 FIFO 状态 */
#endif
    vi_frz_active = 0;
    vi_frz_base0 = 0;
    vi_frz_count = 0;
    AI_DG_EV(5, AI_DG_SNAP(AI_LEN << 8));
    if (!(ctrl & VI_CTRL_SERRATE) || (vi_fld_seen != 3u)) return;
    uint32_t cur = VI_CURRENT;
    uint32_t f_cur = (cur & 1u) ^ (at_vi ? 1u : 0u);    /* 寄存器描述的场 */
    if (vi_fld_lineoff && (vi_fld_line == vi_line_bytes(ctrl))) {
        uint32_t base = *(vu32 *)(VI_BASE + 0x04u) & 0x00FFFFFFu;
        vi_frz_base0 = base - (f_cur ? (uint32_t)vi_fld_lineoff : 0u);
    }
    vi_frz_prev = cur >> 1;
    DBG_VI(dbg_vi_lastbit = cur & 1u;)
    vi_frz_active = 1;
    if (at_vi) {
        vi_frz_aim(cur & 1u);
    }
}

/* 游戏暂停期间等待完整一场：计数器回绕后，由场服务按游戏本来的方式设置新场。 */
static void vi_hold_field(void) {
    uint32_t t0 = c0_count();
    if (!((*(vu32 *)VI_BASE) & 3u)) {                 /* VI 已关闭：仅等待对应时长 */
        while ((c0_count() - t0) < (46875u * 17u)) {
        }
        return;
    }
    uint32_t prev = VI_CURRENT >> 1;
    while ((c0_count() - t0) < (46875u * 18u)) {
        uint32_t line = VI_CURRENT >> 1;
        vi_frz_service();
        if (line < prev) return;
        prev = line;
    }
}

/* 在游戏处理 VI 中断的时机结束冻结：恢复或读档后的游戏处理程序会从这里开始设置新场。 */
static void vi_frz_end(void) {
    if (!vi_frz_frozen) return;
    AI_DG_EV(6, AI_DG_SNAP((vi_frz_count << 8) | 0x10u));
    rom_write_set(0);                 /* 重新将卡带 ROM 设为游戏只读 */
    if ((*(vu32 *)VI_BASE) & 3u) {       /* VI 已开启：有限时等待计数器回绕 */
        uint32_t t0 = c0_count(), prev = VI_CURRENT >> 1;
        while ((c0_count() - t0) < (46875u * 18u)) {
            uint32_t line = VI_CURRENT >> 1;
            if (line < prev) {
                vi_wait_intr_line();
                break;
            }
            prev = line;
            vi_frz_service();
        }
    }
    /* 对游戏时钟而言，冻结从未发生：Count 恢复到原值（加上处理程序运行的几微秒），Compare 也重新设置为
     * 原值。否则《Turok 2》等通过 osGetTime 控制节奏的过场会在恢复后跳过冻结期间的时长，在面板停留一分钟
     * 就会损失一分钟过场。读档处理程序随后恢复存档世界的时钟（必须最后恢复，否则《Episode I Racer》的
     * 物理运算会将时间差计算进去）。重设 Compare 还会取消冻结期间到期的定时器中断；它会在相同时间间隔后再次触发。 */
    c0_set_count(frz_count0 + 400u);
    c0_set_compare(frz_compare0);
    vi_frz_frozen = 0;
    vi_frz_active = 0;
    vi_frz_base0 = 0;
    vi_frz_ended = 1u;
}

/* 等待 PI 总线空闲。PI_STATUS 本身是 RCP 寄存器，可安全读取；位 0/1 表示 DMA/IO 正忙。
 * 超时则返回 0。 */
static uint32_t pi_wait(void) {
    if (cart_stalled) {
        return 0;
    }
    uint32_t start = c0_count();
    while (PI_STATUS & 3u) {
        if ((c0_count() - start) > PI_TIMEOUT_TICKS) {
            cart_stalled = 1;
            return 0;
        }
    }
    return 1;
}

/* PI 会将 CPU 对卡带的每一次访问地址锁存到 PI_CART_ADDR（实测：hook 轮询邮箱后，此寄存器读出
 * 0x1FFE0014，即 BRAM 地址）。libultra 的 __osPiRawStartDma 会在中断开启时，分别写入 PI_DRAM_ADDR、
 * PI_CART_ADDR 和长度寄存器；若 hook 恰好在地址写入与长度写入之间进入异常，游戏 DMA 就会访问我们的地址，
 * 而非 ROM。《Star Fox 64》每秒会传输数千个 128 字节音频块，音乐开始数秒内就可能触发此问题，随后序列
 * 播放器会将标志表当作音频数据处理。SI 也存在相同的分步写入过程（先写 SI_DRAM_ADDR，再写 PIF 地址寄存器）。
 * 因此每次进入 hook 时都保存这些地址寄存器，并在返回游戏前恢复；存档也会保存这些寄存器。 */
static uint32_t pi_saved_dram = 0, pi_saved_cart = 0, pi_touched = 0;
static uint32_t si_saved_dram = 0, si_touched = 0;

static uint32_t pio_read(uint32_t kseg1_addr, uint32_t *value) {
    if (!pi_wait()) {
        return 0;
    }
    pi_touched = 1;
    *value = *(vu32 *)kseg1_addr;
    return 1;
}

/* 诊断：卡带写入后等待约 8.5 微秒，避免下一次 PI_STATUS 读取与 PI 忙标志竞争
 *（PI 忙时发出的写入会被静默丢弃）。 */
static void pi_settle(void) {
    uint32_t start = c0_count();
    while ((c0_count() - start) < 400u) {
    }
}

static uint32_t pio_write(uint32_t kseg1_addr, uint32_t value) {
    if (!pi_wait()) {
        return 0;
    }
    pi_touched = 1;
    *(vu32 *)kseg1_addr = value;
    pi_settle();
    return 1;
}


/* 在 BRAM（+0xF40）中记录阶段标记：即使 hook 已停止，PC 仍可读取，以定位卡死位置。
 * 仅在少数事件发生时写入（存档操作、SD 操作、tick 重入），不会逐帧写入。 */
#define CRUMB_BASE      0xF40u
#define CRUMB_MAGIC     0x53544731u /* “STG1” */
static uint32_t reentry_marked = 0;
#define crumb(stage, a, b) ((void)0)     /* 阶段标记仅由 PC 工具读取 */


/* 始终重新执行解锁序列（已解锁时重复执行无副作用；锁定时寄存器块读取结果为空），随后验证。 */
static uint32_t ensure_unlocked(void) {
    uint32_t id;
    if (!pio_write(SC64_KEY, KEY_RESET)) return 0;
    if (!pio_write(SC64_KEY, KEY_UNLOCK_1)) return 0;
    if (!pio_write(SC64_KEY, KEY_UNLOCK_2)) return 0;
    if (!pio_read(SC64_IDENTIFIER, &id)) return 0;
    return (id == SC64_V2_ID) ? 1u : 0u;
}

/* 执行 SC64 MCU 命令（寄存器已解锁）。等待有超时限制；失败时返回 0。 */
static uint32_t sc64_command(uint32_t id, uint32_t arg0, uint32_t arg1, uint32_t *rsp1) {
    uint32_t sr, start;
    if (!pio_write(SC64_DATA0, arg0)) return 0;
    if (!pio_write(SC64_DATA1, arg1)) return 0;
    if (!pio_write(SC64_SR_CMD, id & 0xFFu)) return 0;
    start = c0_count();
    for (;;) {
        if (!pio_read(SC64_SR_CMD, &sr)) return 0;
        if (!(sr & SC64_SR_CPU_BUSY)) break;
        if ((c0_count() - start) > CMD_TIMEOUT_TICKS) return 0;
    }
    if (sr & SC64_SR_CMD_ERROR) return 0;
    if (rsp1 != 0) {
        if (!pio_read(SC64_DATA1, rsp1)) return 0;
    }
    return 1;
}

/* 仅在 hook 需要时允许 N64 写入卡带 ROM 区：冻结期间复制状态、缩略图和画面，以及 PC 快照期间。
 * 若整个游戏过程中都保持可写，游戏对 ROM 的防拷贝写入会生效，游戏可能发现自己并非运行在掩模 ROM 上
 *（《Banjo-Kazooie》曾因此在片头黑屏）。 */
static uint32_t rom_write_set(uint32_t on) {
    uint32_t prev;
    if (rom_write_enabled == on) return 1;
    if (!sc64_command(SC64_CMD_CONFIG_SET, SC64_CFG_ROM_WRITE_ENABLE, on, &prev)) return 0;
    rom_write_enabled = on;
    return 1;
}

/* 将所有脏 D-cache 缓存行写回 RDRAM，确保 PI DMA 读取到的内容与 CPU 一致
 *（对全部 512 行执行 Index_Writeback_Invalidate，约需 100 微秒）。 */
static void dcache_writeback_all(void) {
    for (uint32_t a = 0x80000000u; a < 0x80002000u; a += 16u) {
        __asm__ volatile("cache 0x01, 0(%0)" : : "r"(a) : "memory");
    }
}



/* ---- 即时存档（hook v6） ---------------------------------------------------
 * 存档记录 CPU 所见的整个机器状态：金手指引擎以下的 RDRAM（0x80000000..0x807C0000），以及被中断时的 CPU
 * 上下文（所有 GPR、HI/LO、FPU、CP0 Status/EPC、Compare 倒计时、TLB）和 MI 中断屏蔽字。
 * 存档在异常上下文中进行（EXL=1，其他代码不会运行），并等待 RCP 没有待处理工作时捕获：VI 或 SP 完成中断，
 * RSP 已暂停，RDP/PI/SI 均空闲，且没有其他挂起中断；此时仅靠 RAM 即可描述完整状态。读档时将镜像 DMA 回 RAM，
 * 恢复硬件状态，丢弃被替换世界的挂起中断（重新触发快照捕获时对应的 SP 完成中断），然后直接 ERET 到存档上下文。
 *
 * 存档槽布局（格式 v2，卡带 SDRAM PI 地址；SD 文件复制前 STATE_IMAGE_OFF + image_len 字节；参见 docs/state-format.md）：
 *   +0x0000  头部（4 KiB，最后写入，避免未完成的存档带有有效标记）
 *   +0x1000  缩略图（80x60 RGBA5551）
 *   +0x3E00  清零扇区：镜像写入时先覆盖文件头部
 *   +0x4000  RAM 镜像，长度为 image_len（当前为 7.75 MiB；全 RAM 模式可能写入 8 MiB，加载器按头部记录的长度恢复）
 *   +0x7C7000  SD 文件运行表，由菜单写入（不会参与镜像） */
#define STATE_OP_SAVE   1u
#define STATE_OP_LOAD   2u
#define STATE_OP_QUERY  3u
#define STATE_MAGIC     0x53543634u /* “ST64” */
#define STATE_FMT       2u          /* v2：头部优先写入；加载器会接受其能够恢复的所有 >= 2 版本 */
#define STATE_IMAGE_BASE 0x80000000u
#define STATE_IMAGE_LEN 0x007C0000u /* 本构建保存和恢复的最大长度（hook 位于其上方） */
#define STATE_HDR_OFF   0x00000000u
#define STATE_HDR_LEN   0x1000u
#define STATE_THUMB_OFF 0x00001000u
#define STATE_ZERO_OFF  0x00003E00u
#define STATE_IMAGE_OFF 0x00004000u
#define STATE_SLOT_LEN  0x007C8000u /* 首版的槽位跨度（头部 16 KiB + 镜像 7.75 MiB + 预留空间）；两种布局现均使用 STATE_SLOT_LEN_B */
#define STATE_IMAGE_LEN_B 0x00800000u /* 借用模式：完整 RDRAM（hook 下方区域从暂存区恢复） */
#define STATE_SLOT_LEN_B  0x00810000u /* 借用模式：16 KiB 头部 + 8 MiB 镜像 + 预留空间，运行表位于最后 4 KiB */
#define THUMB_W         80u
#define THUMB_H         60u
#define THUMB_BYTES     (THUMB_W * THUMB_H * 2u)
#define STATE_CHUNK     0x40000u
/* v10：将 RSP 存储器（按 CPU 在 0xA4000000 处看到的 DMEM、IMEM 顺序）及其 PC 作为区域 1 保存在镜像后。
 * 游戏执行 osSpTaskLoad 后、osSpTaskStartGo 前存在一个安全时机（任务已 DMA 到 RSP，但尚未运行，PC 停在 0）；
 * 该时机通过所有空闲检查，但读档若只恢复此存档，会在 RSP 保留原有内容的情况下启动任务，导致《Episode I Racer》
 * 的 RDP 永远无法完成，游戏一直等待（曾在面板内存档后遇到）。 */
#define REGION_RSP      1u
#define STATE_RSP_LEN   0x2000u
#define STATE_DMA_TIMEOUT_TICKS (46875u * 2000u) /* 每块数据最多等待 2 秒 */
#define STATE_WAIT_MAX  600u                     /* 等待安全时机的 VI 帧数上限 */
#define STATE_PREFER_VI 30u                      /* SP/DP 已完成后，最多再等 30 个 VI 帧以优先选择帧边界 */
#define STATE_PIPE_WAIT 90u                      /* 检查 RDP 管线标志的 VI 帧数上限；之后放弃等待（适用于没有 full sync 的游戏） */
static uint32_t borrow_mi = 0;                   /* 借用模式：监视器捕获时机对应的 RCP 中断位 */
#if SC64SS_CARD_DIRECT
static uint32_t pi_rr_scratch[2] __attribute__((aligned(8))) = {1u, 1u};   /* 常驻模式读档时将 RR_PI 写到此处重新触发 PI（blob 没有 .bss） */
#endif

struct state_ctx {                        /* 偏移布局与 state.S 保持一致 */
    uint64_t gpr[32];                     /* 0x000：按寄存器编号排列（不使用 0、26、27） */
    uint64_t lo, hi;                      /* 0x100 */
    uint64_t fpr[32];                     /* 0x110：始终保存偶数寄存器；Status.FR 置位时也保存奇数寄存器 */
    uint32_t status, epc, fcr31, entryhi; /* 0x210 */
    uint32_t tlb[32][4];                  /* 0x220：pagemask、entryhi、entrylo0、entrylo1 */
};

struct state_hdr {                        /* 加载器需要的头部信息均位于前 512 字节 */
    uint32_t magic, version, flags, image_len;            /* 0x00：flags 第 0 位表示有效，第 1 位表示含缩略图 */
    uint32_t image_base, rom_crc1, rom_crc2, stamp;       /* 0x10：stamp 为 RTC 日期字 */
    uint32_t cause, badvaddr, compare_delta, mi_mask;     /* 0x20 */
    uint32_t reraise_sp, memsize, dma_ticks, wait_frames; /* 0x30 */
    uint32_t hook_version, stamp_time, reserved[6];       /* 0x40：reserved 依次为 PI_DRAM、PI_CART、SI_DRAM、DPC_STATUS、SP_STATUS、Count */
    uint32_t hdr_len, image_off, thumb_off, thumb_size;   /* 0x60：显式记录布局，加载器无需猜测 */
    uint32_t checksum, slot_len, regions_n, card_slot;    /* 0x70：计算头部校验和时此字段置 0（0 表示无校验和）；
                                                           * card_slot 为存入的存储卡槽位 + 1（1.8 之前版本为 0） */
    uint32_t vi[16];                                      /* 0x80 */
    struct state_ctx ctx;                                 /* 0xC0 */
    struct { uint32_t kind, off, len, arg; } regions[8];  /* 0x4E0：文件中的扩展区域（目前尚未定义） */
    uint32_t rcp[8];                                      /* 0x560：v9：当前 DPC_START、DPC_END、DPC_CURRENT、SP_PC，其余为 0 */
    uint32_t rsp_gpr[32];                                 /* 0x580：v11：当前 RSP 标量寄存器 1..31；捕获时 [0] = RSP_GPR_MAGIC */
    uint8_t pad[0x1000u - 0x600u];
};
#define RSP_GPR_MAGIC   0x52535047u   /* “RSPG” */

_Static_assert(sizeof(struct state_ctx) == 0x420u, "state_ctx layout");
_Static_assert(__builtin_offsetof(struct state_ctx, fpr) == 0x110u, "state_ctx fpr");
_Static_assert(__builtin_offsetof(struct state_ctx, status) == 0x210u, "state_ctx status");
_Static_assert(__builtin_offsetof(struct state_ctx, tlb) == 0x220u, "state_ctx tlb");
_Static_assert(__builtin_offsetof(struct state_hdr, hdr_len) == 0x60u, "state_hdr layout words");
_Static_assert(__builtin_offsetof(struct state_hdr, vi) == 0x80u, "state_hdr vi");
_Static_assert(__builtin_offsetof(struct state_hdr, ctx) == 0xC0u, "state_hdr ctx");
_Static_assert(__builtin_offsetof(struct state_hdr, regions) == 0x4E0u, "state_hdr regions");
_Static_assert(__builtin_offsetof(struct state_hdr, rcp) == 0x560u, "state_hdr rcp");
_Static_assert(__builtin_offsetof(struct state_hdr, rsp_gpr) == 0x580u, "state_hdr rsp_gpr");
_Static_assert(sizeof(struct state_hdr) == 0x1000u, "state_hdr size");

extern uint64_t save_area[32];   /* entry.S：被中断时的 GPR（参见 save_map），后接 lo、hi */
extern void fpu_save(struct state_ctx *ctx);
extern void tlb_save(struct state_ctx *ctx);
extern void tlb_restore(const struct state_ctx *ctx);
extern void state_resume(const struct state_ctx *ctx) __attribute__((noreturn));

static struct state_hdr st_hdr __attribute__((aligned(16))) = {0};     /* 显式初始化，避免进入 .bss */
static uint32_t st_pending = 0;      /* 等待安全中断时机的 STATE_OP_SAVE / STATE_OP_LOAD 请求 */
static uint32_t st_slot = 0;         /* 存档槽的卡带 PI 地址（0 表示稍后由 card_bind 分配） */
static uint32_t st_card = 0;         /* 当前待处理请求对应的存储卡槽位 */
static uint32_t st_prefer = 0xFFu;   /* PC 请求按地址指定的卡带槽（0xFF 表示任意槽位） */
#if SC64SS_CARD_DIRECT
static uint32_t cd_save_body(uint32_t cause, uint32_t mi);   /* 卡带直连模式的存档主体实现（位于存储卡槽定义之后） */
static uint32_t cd_load_body(void);
#if SC64SS_CARD_DIRECT
static void cd_load_hide(uint32_t ds, uint32_t dl);   /* 关闭显示输出，避免读档最后一轮填充缓冲区时出现画面 */
#endif
static void borrow_diag_words(uint32_t place);
#endif
static uint32_t st_seq = 0;
static uint32_t st_wait = 0;         /* VI frames spent waiting */
static uint32_t st_dma_ticks = 0;
static uint32_t st_last_op = 0;
static uint32_t st_last_status = 0;
static uint32_t st_last_dma = 0;
static uint32_t st_last_wait = 0;
/* 仅含一条命令的 RDP 列表（G_RDPFULLSYNC）：执行后重新触发快照捕获时对应的 DP 中断。 */
static uint64_t st_sync_cmd[2] __attribute__((aligned(16))) = {0xE900000000000000ull, 0};
/* 少量静音采样：读档后播放，以便 AI 为恢复后的游戏触发中断。 */
static uint64_t st_ai_silence[2] __attribute__((aligned(16))) = {0, 0};
/* 未找到安全时机的原因：请求排队后的计数器及最近的寄存器值。 */
#define ST_DBG(x)                   /* 仅供 PC 通过开发邮箱读取 */
/* SD 镜像逻辑（在触发块之后定义） */
static uint32_t sd_state;
static uint32_t sd_read_slot(uint32_t slot_base);
static uint32_t sd_write_begin(uint32_t slot_base);
static uint32_t sd_write_card2(uint32_t n, uint32_t base, uint32_t head_only);   /* 将存档槽状态镜像到 SD（head_only 表示仅写头部扇区） */
static void shot_request(void);                  /* 请求在下一安全画面截图（手柄按键或卡带直连邮箱命令） */
static uint32_t card_count(void);
static uint32_t card_info(uint32_t n, uint32_t *state, uint32_t *date, uint32_t *time);
static uint32_t card_bind(uint32_t n, uint32_t read, uint32_t prefer);
static void card_set(uint32_t n, uint32_t flags, uint32_t date, uint32_t time, uint32_t image_len);
static uint32_t card_of_base(uint32_t base);
static uint32_t card_map_pi(uint32_t n);
static uint32_t sd_write_begin_shot(uint32_t len);   /* 将帧暂存区中的截图追加到截图文件 */
static void shot_request(void);                              /* 截图按键已按下 */
static uint32_t shot_state = 0;      /* 1 表示等待截图（在下一张新画面捕获） */
static uint32_t shot_ticks = 0;      /* 已等待截图的 VI tick 数 */
static uint32_t shot_len = 0;        /* 帧暂存区中的 PNG 长度 */
static uint32_t shot_fill0 = 0;      /* 正在写入前的 hook_cfg.shot_fill 和 shot_count ... */
static uint32_t shot_count0 = 0;     /* ... 写入失败时恢复原值 */
static uint32_t sd_kind = 0;         /* SD 镜像写入类型：0 为存档，1 为截图 */
static uint32_t sd_shot_pending = 0; /* 等待在存档写入后复制的截图 ... */
static uint32_t sd_shot_len = 0;     /* ... 以及截图长度 */
static void pif_poll_block_send(void);         /* 读档后向 PIF 发送标准轮询块 */
static uint32_t sd_pending_slot;              /* 等待记忆卡写入结束后执行的存档镜像 */
static uint32_t st_suspend = 0;               /* 当前存档为挂起状态：下次启动时恢复 */
static uint32_t resume_pending = 0;           /* 为恢复启动而加载的槽位（+1） */
static uint32_t resume_done = 0;              /* 是否已尝试启动时恢复 */
static uint32_t vpak_serve(uint32_t base);    /* 虚拟 Controller Pak 服务端（定义在 SD 镜像逻辑之后） */
static void vpak_tramp_apply(uint32_t on);     /* 修改游戏处理程序中的跳转：安装跳板或恢复原始指令 */
static uint32_t tramp_state = 0;               /* 0 未尝试，1 已修补处理程序，2 未找到 libultra 位置，3 目标位置已变化 */
static uint32_t tramp_scheme = 0;              /* 0 常驻：4 字跳转到 vpak_tramp；借用：1 用 jal 替换原处理程序跳转，
                                                * 2 将 4 字跳转写入存根（处理程序位于 kuseg） */
static uint32_t pak_ctl_ok = 0;                /* 借用模式：已读取卡带中的控制块（pak_ctl_load） */
static uint32_t pak_ctl_load(void);
static uint32_t pak_flush_sync(void);
static void exit_wait_ms(uint32_t ms);
static uint32_t vpak_loaded;
/* 面板层（ss_overlay.c，在 SD 镜像逻辑之后包含） */
static uint32_t thumb_ready;
#if SC64SS_CARD_DIRECT
static uint32_t thumb_buf[THUMB_BYTES / 4u] __attribute__((aligned(16)));   /* 由 ss_overlay.c 使用；卡带直连存档会流式传输此缓冲区 */
#endif
static void thumb_capture(void);
static void thumb_store(uint32_t slot_base);
static void ov_stamp_now(uint32_t *date, uint32_t *time);
static uint32_t menu_run(uint32_t cause, uint32_t mi);
static void feedback_tick(void);
static void feedback_show(const char *text);
static void feedback_reset(uint32_t origin, uint32_t width);
static uint32_t frame_stash(void);
static void slot_patch_clean_frame(uint32_t slot_base);
static uint32_t bufsw_on, bufsw_vo, bufsw_base0;   /* 访问期间的显示缓冲区切换（在面板层之后定义）；存档记录游戏原先显示的缓冲区 */
static void ov_disp_range(uint32_t *start, uint32_t *len);
static void feedback_service(void);
static void view_decline_notice(void);   /* 借用模式：自由镜头拒绝运行时，在已加载画面上显示提示一秒 */
#define STATE_OP_MENU   9u
static uint32_t st_view = 0, st_view_done = 0, st_view_status = 0;   /* 读档后启动冻结画面查看器，随后再次读档 */
static uint32_t st_view_live = 0;     /* 查看当前游戏：先存入卡带临时槽，结束后再恢复 */
static uint32_t view_run(void);
static uint32_t cart_scratch_take(void);
static void cart_scratch_drop(uint32_t base);
static uint32_t image_len(void);
static uint32_t image_len_max(void);
static uint32_t slot_len_cur(void);
static uint32_t borrowed_mode(void);
static uint32_t borrow_image_copy(uint32_t slot, uint32_t ioff, uint32_t ilen, uint32_t to_cart);
static void borrow_diag_words(uint32_t place);
static void borrow_load_exit(void) __attribute__((noreturn));
static void borrow_pc_ack(uint32_t status);    /* PC 请求的借用操作：将结果写回卡带 */

/* 游戏冻结时等待单次 PI DMA 完成：屏蔽 PI 中断，吞掉本次完成中断，并恢复游戏原先挂起的 PI 地址寄存器。 */
static uint32_t pi_dma(uint32_t rdram, uint32_t cart, uint32_t len, uint32_t to_cart) {
    if (!pi_wait()) {
        return 0;
    }
    uint32_t mask = MI_INTR_MASK;
    uint32_t saved_dram = PI_DRAM_ADDR;
    uint32_t saved_cart = PI_CART_ADDR;
    MI_INTR_MASK = MI_MASK_CLR_PI;
    uint32_t t0 = c0_count();
    PI_DRAM_ADDR = rdram & 0x1FFFFFFFu;
    PI_CART_ADDR = cart & 0x1FFFFFFFu;
    if (to_cart) {
        PI_RD_LEN = len - 1u;
    } else {
        PI_WR_LEN = len - 1u;
    }
    uint32_t ok = 1;
    while (PI_STATUS & PI_STATUS_DMA_BUSY) {
        if ((c0_count() - t0) > STATE_DMA_TIMEOUT_TICKS) {
            ok = 0;
            break;
        }
        vi_frz_service();                /* 冻结期间仍需让隔行扫描游戏继续切换场 */
    }
    st_dma_ticks += (c0_count() - t0);
    PI_STATUS = ok ? PI_STATUS_W_CLR_INTR : PI_STATUS_W_RESET;
    PI_DRAM_ADDR = saved_dram;
    PI_CART_ADDR = saved_cart;
    if (mask & MI_MASK_PI) {
        MI_INTR_MASK = MI_MASK_SET_PI;
    }
    return ok;
}

static void icache_invalidate_all(void) {
    for (uint32_t a = 0x80000000u; a < 0x80004000u; a += 32u) {
        __asm__ volatile("cache 0x00, 0(%0)" : : "r"(a) : "memory");   /* Index_Invalidate_I */
    }
}

static void state_capture(uint32_t cause, uint32_t mi) {
    static const uint8_t save_map[29] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25,
                                         16, 17, 18, 19, 20, 21, 22, 23, 28, 29, 30, 31};
    struct state_hdr *h = &st_hdr;
    for (uint32_t i = 0; i < 32u; i++) {
        h->ctx.gpr[i] = 0;
    }
    for (uint32_t i = 0; i < 29u; i++) {
        h->ctx.gpr[save_map[i]] = save_area[i];
    }
    h->ctx.lo = save_area[29];
    h->ctx.hi = save_area[30];
    h->ctx.status = c0_status();
    h->ctx.epc = c0_epc();
    fpu_save(&h->ctx);
    tlb_save(&h->ctx);
    h->magic = STATE_MAGIC;
    h->version = STATE_FMT;
    h->image_len = image_len();
    h->image_base = STATE_IMAGE_BASE;
    h->rom_crc1 = 0;
    h->rom_crc2 = 0;
    pio_read(0xB0000010u, &h->rom_crc1);
    pio_read(0xB0000014u, &h->rom_crc2);
    ov_stamp_now(&h->stamp, &h->stamp_time);
    h->flags = 1u | (thumb_ready ? 2u : 0u) | (st_suspend ? 4u : 0u);   /* 第 2 位表示下次启动时恢复 */
    h->cause = cause;
    h->badvaddr = c0_badvaddr();
    /* 存档记录游戏最近看到的时钟，即冻结开始时的时钟，而不是当前值。面板内存档可能发生在冻结数分钟后，
     * 若记录当前 Count，读档会让游戏把整段面板停留时间当成一帧（《Episode I Racer》的飞船会停住或突然飞走）。 */
    uint32_t clk_count = vi_frz_frozen ? (frz_count0 + 400u) : c0_count();
    uint32_t clk_compare = vi_frz_frozen ? frz_compare0 : c0_compare();
    h->compare_delta = clk_compare - clk_count;
    h->mi_mask = MI_INTR_MASK & 0x3Fu;
    AI_DG_EV(7, AI_DG_SNAP((AI_LEN << 8) | 0x20u));
    h->reraise_sp = st_hold ? st_hold : ((mi == MI_INTR_SP) ? RR_SP : ((mi == MI_INTR_DP) ? RR_DP : 0u));
#if SC64SS_CARD_DIRECT
    if (borrowed_mode() && (borrow_mi & h->mi_mask & MI_INTR_PI)) {   /* 监视器捕获到卡带传输结束的时机 */
        h->reraise_sp |= RR_PI | ((borrow_mi & h->mi_mask & MI_INTR_VI) ? RR_VI : 0u);
    }
#endif
    h->memsize = *(vu32 *)0x80000318u;
    h->hook_version = HOOK_VERSION;
    for (uint32_t i = 0; i < 14u; i++) {
        h->vi[i] = *(vu32 *)(VI_BASE + 4u * i);
    }
    if (bufsw_on) h->vi[1] = bufsw_vo;   /* 保存游戏原先显示的缓冲区，而非访问期间显示的缓冲区（面板绘制在后者上，卡带直连存档曾把面板像素存入） */
#if AI_REPLAY
    h->vi[14] = vi_frz_frozen ? frz_ai0 : ai_moment;   /* v14：捕获时的音频 FIFO（AI_REC_*） */
    h->vi[15] = ai_len_typ;                             /* v14：游戏常用缓冲区长度（0 表示未测量） */
#else
    h->vi[14] = 0;
    h->vi[15] = 0;
#endif
    h->reserved[0] = pi_saved_dram;   /* v7：安全时机下游戏的 DMA 地址寄存器 */
    h->reserved[1] = pi_saved_cart;
    h->reserved[2] = si_saved_dram;
    h->reserved[3] = DPC_STATUS;      /* v7：RDP 冻结/XBUS 和 RSP 信号位；在帧间冻结 RDP 的调度器（Rare）会通过硬件跟踪这些状态 */
    h->reserved[4] = SP_STATUS;
    h->reserved[5] = clk_count;       /* v7：游戏时钟（osGetTime = Count + RAM）；读档时恢复 */
    h->rcp[0] = DPC_START;            /* v9：捕获时的 RDP 命令指针和 RSP PC。图形任务让给音频任务后，会从 RDP
                                       * 上次停下的命令环位置继续；缺少这些数据时，《Jet Force Gemini》读档后的首个任务
                                       * 会卡在命令总线上，最终触发看门狗停止游戏。 */
    h->rcp[1] = DPC_END;
    h->rcp[2] = DPC_CURRENT;
    h->rcp[3] = SP_PC_REG;
#if AI_REPLAY
    h->rcp[4] = ai_rate_word(ai_rate_bytes, ai_rate_ticks);   /* v15：捕获时的 AI 采样率（0 表示未计时） */
    h->rcp[5] = (((ai_rate_bytes < 4096u) ? ai_rate_bytes : 4095u) << 20) | (ai_rate_ticks & 0xFFFFFu);   /* v15：用于计算采样率的计时数据 */
#endif
    h->hdr_len = STATE_HDR_LEN;       /* v2：布局信息随存档保存 */
    h->image_off = STATE_IMAGE_OFF;
    h->thumb_off = STATE_THUMB_OFF;
    h->thumb_size = THUMB_BYTES;
    h->slot_len = slot_len_cur();
    h->regions_n = 0;
    h->card_slot = 0;
    h->checksum = 0;
    for (uint32_t i = 0; i < 8u; i++) {
        h->regions[i].kind = 0;
        h->regions[i].off = 0;
        h->regions[i].len = 0;
        h->regions[i].arg = 0;
    }
}

/* 将校验和字段视为 0，对头部各字执行循环移位异或；结果不能为 0。 */
static uint32_t hdr_checksum(const struct state_hdr *h) {
    const uint32_t *w = (const uint32_t *)h;
    uint32_t s = STATE_MAGIC;
    for (uint32_t i = 0; i < STATE_HDR_LEN / 4u; i++) {
        uint32_t v = (i == (__builtin_offsetof(struct state_hdr, checksum) / 4u)) ? 0u : w[i];
        s = ((s << 1) | (s >> 31)) ^ v;
    }
    return s ? s : 1u;
}

/* 当前构建能否恢复头部描述的存档？读取时尽量兼容：接受 2 及以上版本、hook 区域以下可容纳的任意镜像长度，
 * 并且仅在写入方提供校验和时才验证校验和。 */
static uint32_t hdr_status(const struct state_hdr *h, uint32_t crc1, uint32_t crc2) {
    if ((h->magic != STATE_MAGIC) || (h->version < 2u)) return ST_NO_STATE;
    if (h->checksum && (hdr_checksum(h) != h->checksum)) return ST_NO_STATE;
    if ((h->rom_crc1 != crc1) || (h->rom_crc2 != crc2)) return ST_BAD_STATE;
    if (borrowed_mode() && (h->image_len < STATE_IMAGE_LEN_B)) return ST_NEEDS_RESIDENT;   /* 存档时启用了慢动作 */
    if ((h->image_base != STATE_IMAGE_BASE) || (h->image_off < STATE_HDR_LEN) || (h->image_off & 0xFu) ||
        (h->image_len == 0) || (h->image_len & 0xFu) || (h->image_len > STATE_IMAGE_LEN_B) ||
        ((h->image_off + h->image_len) > (slot_len_cur() - 0x1000u))) {
        return ST_NO_STATE;           /* 此构建完全无法读取该存档 */
    }
    /* 全 RAM 存档（保存时 hook 位于卡带）也能由常驻 hook 加载：只恢复 hook 下方可容纳的部分，顶部区域保持不变。 */
    return ST_OK;
}

static uint32_t bounce[0x2000u / 4u] __attribute__((aligned(16)));   /* 在下方定义；存档会将其头部清零，供镜像扇区使用 */

/* 通过此缓冲区分两次读写 RSP 存储器，每次 4 KiB（捕获或加载存档时 RSP 已暂停，因此 CPU 可以访问）。 */
static uint32_t st_spmem[1024] __attribute__((aligned(16))) = {0};
/* 该 4 KiB 区域轮流用作（blob 空间不足）：读档恢复 RSP 存储器后用于比较 TLB 的实时上下文；以及 RSP 存根程序
 * 和被其覆盖的指令。存档在读取 RSP 存储器前使用，读档则在恢复存储器后使用；两者不会同时占用。 */
#define st_live             (*(struct state_ctx *)(void *)st_spmem)   /* 0x420 bytes at 0 */
#define rsp_stub_prog       (st_spmem + 0x120u)                         /* 40 words at 0x480 */
#define rsp_stub_imem_save  (st_spmem + 0x148u)                         /* 40 words at 0x520 */
#define rsp_stub_dmem_save  (st_spmem + 0x170u)                         /* 32 words at 0x5C0 */

static uint32_t CD_UNUSED rsp_mem_save(uint32_t cart) {
    for (uint32_t half = 0; half < 2u; half++) {
        const vu32 *src = (const vu32 *)(0xA4000000u + half * 0x1000u);
        for (uint32_t i = 0; i < 1024u; i++) {
            st_spmem[i] = src[i];
        }
        dcache_writeback_all();
        if (!pi_dma((uint32_t)(uintptr_t)st_spmem, cart + half * 0x1000u, 0x1000u, 1u)) return 0;
    }
    return 1u;
}

static uint32_t CD_UNUSED rsp_mem_load(uint32_t cart) {
    const vu32 *src = (const vu32 *)(0xA0000000u | ((uint32_t)(uintptr_t)st_spmem & 0x1FFFFFFFu));
    for (uint32_t half = 0; half < 2u; half++) {
        dcache_writeback_all();
        if (!pi_dma((uint32_t)(uintptr_t)st_spmem, cart + half * 0x1000u, 0x1000u, 0u)) return 0;
        vu32 *dst = (vu32 *)(0xA4000000u + half * 0x1000u);
        for (uint32_t i = 0; i < 1024u; i++) {
            dst[i] = src[i];
        }
    }
    return 1u;
}

/* RSP 标量寄存器。libdragon 游戏的 RSP 队列会在命令间暂停，并将读取位置保存在寄存器中；若读档只恢复 RSP
 * 存储器和 PC，RSP 会从错误位置继续，命令队列可能永久等待。CPU 无法直接访问这些寄存器，但可让已暂停的 RSP
 * 执行一小段自定义代码：在 IMEM 最后 160 字节放入程序，通过 DMEM 最后 128 字节保存或读取寄存器，然后触发 break。
 * 操作后恢复这两个区域和 PC；是否启用 break 中断及 BROKE 标志由调用方决定（读档会从存档世界恢复这些标志）。 */
#define RSP_STUB_IMEM   0x0F60u
#define RSP_STUB_DMEM   0x0F80u
#define RSP_STUB_WORDS  40u

static uint32_t rsp_stub_run(void) {
    vu32 *imem = (vu32 *)(0xA4001000u + RSP_STUB_IMEM);
    uint32_t pc = SP_PC_REG & 0xFFCu;
    uint32_t sr = SP_STATUS;
    if (!(sr & SP_HALT) || (sr & (SP_DMA_BUSY | SP_DMA_FULL))) {
        return 0;
    }
    /* RSP 解除暂停后的首次取指不可靠（libdragon 队列代码会考虑此情况）；而暂停时流水线状态与触发 break 时相同。
     * 因此，若游戏原有 break 指令正好位于其 PC 之前，就跳到该指令结束，使 RSP 与游戏原先暂停时完全一致；
     * 否则使用我们自己的 break 指令。 */
    uint32_t n = RSP_STUB_WORDS - 4u;
    uint32_t brk = pc - 4u;
    if ((pc >= 4u) && (*(vu32 *)(0xA4001000u + brk) == 0x0000000Du) && (brk < RSP_STUB_IMEM)) {
        rsp_stub_prog[n++] = 0x08000000u | (brk >> 2);   /* j：跳转到游戏原有的 break 指令 */
        rsp_stub_prog[n++] = 0;
    } else {
        rsp_stub_prog[n++] = 0x0000000Du;
        rsp_stub_prog[n++] = 0;
    }
    for (uint32_t i = 0; i < RSP_STUB_WORDS; i++) {
        rsp_stub_imem_save[i] = imem[i];
        imem[i] = rsp_stub_prog[i];
    }
    SP_STATUS = (1u << 7) | (1u << 5) | (1u << 2);   /* break 不触发中断，关闭单步，清除 BROKE */
    SP_PC_REG = RSP_STUB_IMEM;
    SP_STATUS = SP_HALT;                              /* 写入位 0：清除 HALT 并运行 */
    uint32_t t0 = c0_count();
    uint32_t ok = 0;
    while ((c0_count() - t0) < 46875u * 2u) {         /* 最多等待 2 ms；程序本身不到 1 微秒 */
        if (SP_STATUS & SP_HALT) {
            ok = 1u;
            break;
        }
    }
    if (!ok) {
        SP_STATUS = 2u;                               /* 无论如何都请求暂停 */
        t0 = c0_count();
        while (!(SP_STATUS & SP_HALT) && ((c0_count() - t0) < 46875u * 2u)) {
        }
    }
    for (uint32_t i = 0; i < RSP_STUB_WORDS; i++) {
        imem[i] = rsp_stub_imem_save[i];
    }
    SP_PC_REG = pc;
    return ok;
}

/* 存根程序：两条 nop（解除暂停后的首次取指不可靠），通过 DMEM 对寄存器 1..31 各执行一次读/写，随后 break 和 nop。 */
static void rsp_stub_build(uint32_t store) {
    uint32_t n = 0;
    rsp_stub_prog[n++] = 0;
    rsp_stub_prog[n++] = 0;
    for (uint32_t r = 1u; r < 32u; r++) {
        rsp_stub_prog[n++] = (store ? 0xAC000000u : 0x8C000000u) | (r << 16) | (RSP_STUB_DMEM + 4u * r);
    }
    while (n < RSP_STUB_WORDS) {
        rsp_stub_prog[n++] = 0;                       /* 结束指令在运行时填入 */
    }
}

static uint32_t rsp_regs_save(uint32_t *out) {
    vu32 *dmem = (vu32 *)(0xA4000000u + RSP_STUB_DMEM);
    uint32_t sr = SP_STATUS;
    for (uint32_t i = 0; i < 32u; i++) {
        rsp_stub_dmem_save[i] = dmem[i];
    }
    rsp_stub_build(1u);
    uint32_t ok = rsp_stub_run();
    out[0] = 0;
    for (uint32_t r = 1u; r < 32u; r++) {
        out[r] = dmem[r];
    }
    for (uint32_t i = 0; i < 32u; i++) {
        dmem[i] = rsp_stub_dmem_save[i];
    }
    /* 恢复游戏原有标志：break 中断使能状态，以及 BROKE（由我们的 break 指令置位）。 */
    SP_STATUS = (sr & 0x40u) ? (1u << 8) : (1u << 7);
    if (!(sr & 0x2u)) {
        SP_STATUS = 1u << 2;
    }
    return ok;
}

static uint32_t rsp_regs_load(const uint32_t *in) {
    vu32 *dmem = (vu32 *)(0xA4000000u + RSP_STUB_DMEM);
    for (uint32_t i = 0; i < 32u; i++) {
        rsp_stub_dmem_save[i] = dmem[i];
    }
    dmem[0] = 0;
    for (uint32_t r = 1u; r < 32u; r++) {
        dmem[r] = in[r];
    }
    rsp_stub_build(0);
    uint32_t ok = rsp_stub_run();
    for (uint32_t i = 0; i < 32u; i++) {
        dmem[i] = rsp_stub_dmem_save[i];
    }
    return ok;
}

/* 若 ROM 使用 libdragon 启动代码，其横幅会在 IPL3 中按 16 字节对齐。 */
static uint32_t rom_libdragon = 0;   /* 0 尚未检查，1 否，2 是 */
static uint32_t rom_is_libdragon(void) {
    if (rom_libdragon == 0) {
        rom_libdragon = 1u;
        for (uint32_t off = 0x40u; off < 0x1000u; off += 16u) {
            uint32_t a = 0, b = 0;
            if (!pio_read(0xB0000000u + off, &a)) break;
            if (a != 0x204C6962u) continue;                /* “ Lib” */
            if (!pio_read(0xB0000000u + off + 4u, &b)) break;
            if (b == 0x64726167u) {                        /* “drag” */
                rom_libdragon = 2u;
                break;
            }
        }
    }
    return rom_libdragon == 2u;
}

static uint32_t CD_UNUSED state_do_save_body(uint32_t cause, uint32_t mi) {
    state_capture(cause, mi);
    dcache_writeback_all();
    uint32_t ilen = st_hdr.image_len;
    if (borrowed_mode()) {
        borrow_diag_words(1u);        /* 将 entry.S 阶段标记下方的游戏数据写入镜像 */
        if (!borrow_image_copy(st_slot, STATE_IMAGE_OFF, ilen, 1u)) {
            return ST_DMA_FAIL;
        }
    } else {
        for (uint32_t off = 0; off < ilen; off += STATE_CHUNK) {
            if (!pi_dma(STATE_IMAGE_BASE + off, st_slot + STATE_IMAGE_OFF + off, STATE_CHUNK, 1u)) {
                return ST_DMA_FAIL;
            }
        }
    }
    /* v11：保存 libdragon 游戏的 RSP 寄存器（存储器由存根暂借，之后再保存） */
    st_hdr.rsp_gpr[0] = 0;
    if (rom_is_libdragon() && rsp_regs_save(st_hdr.rsp_gpr)) {
        st_hdr.rsp_gpr[0] = RSP_GPR_MAGIC;
    }
    /* v10：将 RSP 存储器和 PC 保存在镜像之后（区域 1） */
    {
        uint32_t roff = STATE_IMAGE_OFF + ilen;
        if (!rsp_mem_save(st_slot + roff)) {
            return ST_DMA_FAIL;
        }
        st_hdr.regions[0].kind = REGION_RSP;
        st_hdr.regions[0].off = roff;
        st_hdr.regions[0].len = STATE_RSP_LEN;
        st_hdr.regions[0].arg = rsp_loop_pc ? rsp_loop_pc : SP_PC_REG;   /* v12：若 RSP 在状态等待处暂停，则从首条指令继续 */
        st_hdr.regions_n = 1u;
    }
    /* 写入文件头部：先写缩略图，再写供镜像使用的清零扇区（此时中转缓冲区空闲，直接清零可避免 blob
     * 为 512 字节零常量额外占用空间），最后写入头部。 */
    thumb_store(st_slot);
    for (uint32_t i = 0; i < 128u; i++) {
        ((vu32 *)bounce)[i] = 0;
    }
    dcache_writeback_all();
    if (!pi_dma((uint32_t)(uintptr_t)bounce, st_slot + STATE_ZERO_OFF, 512u, 1u)) {
        return ST_DMA_FAIL;
    }
    st_hdr.card_slot = st_card + 1u;
    st_hdr.dma_ticks = st_dma_ticks;
    st_hdr.wait_frames = st_wait;
    st_hdr.checksum = 0;
    st_hdr.checksum = hdr_checksum(&st_hdr);
    dcache_writeback_all();
    if (!pi_dma((uint32_t)(uintptr_t)&st_hdr, st_slot + STATE_HDR_OFF, STATE_HDR_LEN, 1u)) {
        return ST_DMA_FAIL;
    }
    return ST_OK;
}

static uint32_t state_do_save(uint32_t cause, uint32_t mi) {
    vpak_tramp_apply(0);          /* 镜像应保留游戏原有处理程序指令，不应包含记忆卡跳板 */
#if SC64SS_CARD_DIRECT
    uint32_t r = cd_save_body(cause, mi);
#else
    uint32_t r = state_do_save_body(cause, mi);
#endif
    vpak_tramp_apply(1u);
    return r;
}

/* 异常向量页中的金手指引擎指令属于本次启动，而非存档：0x180 会跳转到本次启动放置引擎的位置
 *（未加载金手指时位于向量页，有金手指时位于 0x807C5C00）；0x090..0x0EF 存放向量页引擎，
 * 0x360..0x3EF 存放重装存根。若从另一种布局的存档直接恢复，读档后所有异常都会跳错位置：
 * 启用金手指时加载无金手指存档会让代码静默失效，反之则会跳入无效数据。复制存档期间必须保留本次启动的指令。 */
#if SC64SS_CARD_DIRECT
#define BOOT_WORDS_N    (36u + 4u + 37u + 28u + 20u + 28u)   /* 两种布局中较大的一种（备用门控占 36 字） */
#else
#define BOOT_WORDS_N    (24u + 4u + 37u + 28u + 20u + 28u)
#endif
static uint32_t boot_words[BOOT_WORDS_N] = {0};
/* RAM 偏移和字数：引擎、0x180 向量、重装存根或借用门控（其后 0x3F0 为监视器 SIAGE 字）；
 * 借用模式还包括监视器临时区（0x010）、辅助代码（0x130）、数据及安装前检查区域（0x190..0x200）。 */
static const uint32_t boot_ranges[6][2] = {{0x090u, 24u}, {0x180u, 4u}, {0x360u, 37u},
                                           {0x010u, 28u}, {0x130u, 20u}, {0x190u, 28u}};
#if SC64SS_CARD_DIRECT
/* 备用向量页布局（cfg spare 第 17 位；lowpage.S SC64SS_LP_ALT）：门控位于 0x200，
 * 引擎和入口位于 0x360..0x3EF，之后为 SIAGE。 */
static const uint32_t boot_ranges_alt[6][2] = {{0x200u, 36u}, {0x180u, 4u}, {0x360u, 37u},
                                               {0x010u, 28u}, {0x130u, 20u}, {0x190u, 28u}};
static uint32_t lp_alt_layout = 0;      /* cd_tables_init 读取 cfg spare 第 17 位（cfg 在后文声明） */
#define BOOT_RANGES (lp_alt_layout ? boot_ranges_alt : boot_ranges)
#else
#define BOOT_RANGES boot_ranges
#endif
static void boot_words_copy(uint32_t to_ram) {
    uint32_t k = 0;
    /* 引擎监视点覆盖 0x180..0x187；异常处理中对此处的写入不会被忽略，而是延迟执行（Cause.WP）。
     * 因此 eret 返回已加载世界、EPC 已切换为游戏值时，监视异常才会触发；引擎会将游戏指令误认为向量写入，
     * 并把该指令指定的寄存器覆盖为 0x80000120（《DK64》恢复地址处为 `slt at, t2, s4`，导致 t2 被破坏，
     * 游戏在关闭中断的情况下循环；若恢复到 `sll t8, t9, 6`，因 rs 为零而侥幸未出错）。复制前暂时关闭监视点，
     * 结束后清除 Cause.WP，以防其他写入也有延迟。监视点也会监视读取（有些游戏会先复制向量再跳转），
     * 因此保存时读取向量的操作也采用相同保护。 */
    uint32_t watch = c0_watchlo();
    c0_set_watchlo(0);
    for (uint32_t r = 0; r < 6u; r++) {
        vu32 *p = (vu32 *)(0xA0000000u + BOOT_RANGES[r][0]);
        for (uint32_t i = 0; i < BOOT_RANGES[r][1]; i++, k++) {
            if (to_ram) {
                p[i] = boot_words[k];
            } else {
                boot_words[k] = p[i];
            }
        }
    }
    c0_set_cause(c0_cause() & ~(1u << 22));       /* WP：清除延迟触发的观察异常 */
    c0_set_watchlo(watch);
}

/* 读取槽位头部；若存档属于当前 ROM，则用镜像替换 RAM（此后若发生错误，游戏内存将处于部分替换状态）。 */
static uint32_t CD_UNUSED state_do_load_body(void) {
    struct state_hdr *h = &st_hdr;
    uint32_t crc1 = 0, crc2 = 0;
    dcache_writeback_all();
    if (!pi_dma((uint32_t)(uintptr_t)h, st_slot + STATE_HDR_OFF, STATE_HDR_LEN, 0u)) {
        return ST_DMA_FAIL;
    }
    pio_read(0xB0000010u, &crc1);
    pio_read(0xB0000014u, &crc2);
    uint32_t st = hdr_status(h, crc1, crc2);
    if ((st == ST_NO_STATE) || (st == ST_BAD_STATE)) {
        /* SDRAM 中没有可用存档（断电重启或来自另一 ROM）：尝试从 SD 文件读取 */
        if (!sd_read_slot(st_slot)) {
            return st;
        }
        dcache_writeback_all();
        if (!pi_dma((uint32_t)(uintptr_t)h, st_slot + STATE_HDR_OFF, STATE_HDR_LEN, 0u)) {
            return ST_DMA_FAIL;
        }
        st = hdr_status(h, crc1, crc2);
    }
    if (st != ST_OK) {
        return st;
    }
    dcache_writeback_all();
    boot_words_copy(0);           /* 保存本次启动的引擎入口指令，镜像复制后恢复 */
    uint32_t ilen = h->image_len, ioff = h->image_off;
    if (ilen > image_len_max()) {
        ilen = image_len_max();       /* 常驻 hook 加载全 RAM 存档时，顶部 256 KiB（hook 和引擎所在区域）保留当前运行内容 */
    }
    /* 最后恢复当前显示缓冲区，使屏幕现有画面（面板或按下快速组合键时的画面）保持不变，直到加载的状态开始显示。 */
    uint32_t ds, dl;
    ov_disp_range(&ds, &dl);
    if (borrowed_mode()) {
        /* hook 下方的区域写入暂存区（收尾代码会将其恢复到 RAM）；写暂存区前需要开放卡带写入 */
        if (!rom_write_set(1u) || !borrow_image_copy(st_slot, ioff, ilen, 0u)) {
            return ST_DMA_FAIL;
        }
    } else {
        for (uint32_t pass = 0; pass < 2u; pass++) {
            for (uint32_t off = 0; off < ilen; off += STATE_CHUNK) {
                uint32_t n = ((ilen - off) < STATE_CHUNK) ? (ilen - off) : STATE_CHUNK;
                uint32_t overlaps = dl && (off < ds + dl) && (ds < off + n);
                if (overlaps != pass) continue;
                if (!pi_dma(STATE_IMAGE_BASE + off, st_slot + ioff + off, n, 0u)) {
                    return ST_DMA_FAIL;
                }
            }
        }
    }
    boot_words_copy(1u);
    if (borrowed_mode()) {
        borrow_diag_words(0);         /* 启动指令恢复后，将阶段标记下方空间还原为已加载世界的数据 */
    }
    /* v10：恢复存档捕获时的 RSP 存储器和 PC（旧版本存档不包含这些信息；保留本次启动的 RSP 状态适用于
     * 大多数安全时机，但不适用于任务已加载、尚未启动的情况）。 */
    if (h->regions_n && (h->regions[0].kind == REGION_RSP) && (h->regions[0].len == STATE_RSP_LEN) &&
        ((h->regions[0].off + STATE_RSP_LEN) <= (slot_len_cur() - 0x1000u))) {
        if (!rsp_mem_load(st_slot + h->regions[0].off)) {
            return ST_DMA_FAIL;
        }
        SP_PC_REG = h->regions[0].arg;
        if ((h->hook_version >= 11u) && (h->rsp_gpr[0] == RSP_GPR_MAGIC)) {
            rsp_regs_load(h->rsp_gpr);    /* 操作完成后，RSP 会再次停在该 PC */
        }
        rsp_loop_pc = 0;                  /* v12：RSP 状态循环位置已恢复为存档世界的状态 */
    }
    icache_invalidate_all();
    return ST_OK;
}

static uint32_t state_do_load(void) {
#if SC64SS_CARD_DIRECT
    uint32_t r = cd_load_body();
#else
    uint32_t r = state_do_load_body();
#endif
    vpak_tramp_apply(1u);         /* 恢复游戏原始处理程序指令（若复制未完成，则可能仍是我们的指令） */
    return r;
}

/* ---- 读档后为音频接口播放静音 -----------------------------------------------------
 * 游戏恢复后第一次检查若发现 AI 空闲，音频驱动可能改为等上一块播放完才提交下一块（《GoldenEye》每帧使用两场
 * 长度的缓冲区，此后每帧都会永久出现数百微秒的间隙）。若检查时 AI 仍忙，驱动会照常补充缓冲区并保持领先。
 * 因此读档后的静音必须持续到恢复完成并经过游戏首帧：从已加载世界自身 RAM 中选取最长零块区间的中部，
 * 读取 16 KiB（22 kHz 时 93 ms，44 kHz 时 46 ms；先抽样，再验证所选区域完整为零）。避开低 64 KiB、hook 区域，
 * 以及当前显示画面上下各半 MiB（黑屏画面也全为零，而且游戏会在该区域绘制）。未找到时返回 0。 */
#define AI_ZBLK         0x4000u
static uint32_t ai_zsrc = 0;         /* 最近一次读档使用的静音块（物理地址；0 表示无） */
#if AI_REPLAY
/* *need 为所需零数据字节数：向上取整到整块；若没有足够长的连续区间，则缩减为最长区间。 */
static uint32_t ai_silence_find(uint32_t *need) {
    uint32_t b, k, best = 0, best_end = 0, run = 0, n;
#else
static uint32_t ai_silence_find(void) {
    uint32_t b, k, best = 0, best_end = 0, run = 0;
#endif
    uint32_t fb = st_hdr.vi[1] & 0x00FFFFFFu;   /* 当前显示画面；绘制时会访问其周围的缓冲区 */
    for (b = 0x00010000u; b < 0x007D0000u; b += AI_ZBLK) {
        uint32_t z = 0;
        if (((b + AI_ZBLK) > (fb - 0x80000u)) && (b < (fb + 0x80000u))) { run = 0; continue; }
        for (k = 0; k < AI_ZBLK; k += AI_ZBLK / 32u) z |= *(vu32 *)(0xA0000000u + b + k);
        if (z) { run = 0; continue; }
        run++;
        if (run > best) { best = run; best_end = b + AI_ZBLK; }
    }
    if (!best) return 0;
#if AI_REPLAY
    n = (*need + AI_ZBLK - 1u) / AI_ZBLK;
    if (!n) n = 1u;
    if (n > best) { n = best; *need = n * AI_ZBLK; }
    b = best_end - ((best + n) / 2u) * AI_ZBLK;
    for (k = 0; k < n * AI_ZBLK; k += 4u) {
        if (*(vu32 *)(0xA0000000u + b + k)) return 0;
    }
#else
    b = best_end - ((best + 1u) / 2u) * AI_ZBLK;
    for (k = 0; k < AI_ZBLK; k += 4u) {
        if (*(vu32 *)(0xA0000000u + b + k)) return 0;
    }
#endif
    return b;
}

/* 恢复 RAM 之外的硬件状态，再恢复被替换世界的挂起中断。 */
static void state_finish_load(void) {
    struct state_hdr *h = &st_hdr;
    uint32_t cur = MI_INTR_MASK & 0x3Fu;
    uint32_t w = 0;
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t want = (h->mi_mask >> i) & 1u;
        uint32_t have = (cur >> i) & 1u;
        if (want && !have) {
            w |= 2u << (2u * i);
        }
        if (!want && have) {
            w |= 1u << (2u * i);
        }
    }
    if (w) {
        MI_INTR_MASK = w;
    }
    SP_STATUS = SP_CLR_INTR;
    MI_INIT_MODE = MI_MODE_CLR_DP;
    PI_STATUS = PI_STATUS_W_CLR_INTR;
    SI_STATUS = 0;
    AI_DG_EV(8, AI_DG_SNAP((AI_LEN << 8) | 0x40u));
    AI_STATUS = 0;
    /* v12：若在等待后捕获，则该时机归属于 VI，并包含等待期间挂起的中断线
     *（RR_HOLD 及位 0/1）；旧版本中的 1 或 2 单独表示 SP 或 DP 时机。 */
    uint32_t rr = h->reraise_sp;
    uint32_t sp_raise = (rr & RR_SP) != 0u;
    uint32_t dp_raise = (rr & RR_DP) != 0u;
#if SC64SS_CARD_DIRECT
    if ((rr != 0u) && !(rr & (RR_HOLD | RR_VI))) {
        VI_CURRENT = 0;               /* SP/DP 时机，或不伴随 VI 的传输结束时机：均不属于 VI 事件 */
    }
#else
    if ((rr != 0u) && !(rr & RR_HOLD)) {
        VI_CURRENT = 0;               /* SP/DP 时机不属于 VI 事件 */
    }
#endif
    /* VI 时机保留 VI 中断挂起状态（冻结期间未清除此中断，vi_frz_end 会在下一个 VI 中断到来时结束）：
     * 恢复后的 VI 管理器会立即运行并设置场参数，而不是等一场后才使用过期时序。 */
    if (sp_raise) {
        SP_STATUS = SP_SET_INTR;
    }
    if (dp_raise) {
        /* 快照是在 RDP 完成中断时捕获的：让空闲 RDP 执行 RDRAM 中的 full sync，
         * 使恢复后的世界也能收到同一个中断。 */
        __asm__ volatile("cache 0x19, 0(%0)" : : "r"(st_sync_cmd) : "memory");   /* Hit_Writeback_D */
        DPC_STATUS = DPC_CLR_XBUS;
        DPC_START = (uint32_t)(uintptr_t)st_sync_cmd & 0x1FFFFFFFu;
        DPC_END = ((uint32_t)(uintptr_t)st_sync_cmd & 0x1FFFFFFFu) + 8u;
    }
#if SC64SS_CARD_DIRECT
    if ((rr & RR_PI) && !borrowed_mode()) {
        /* 在卡带传输结束时捕获的状态由常驻 hook 加载时，我们执行的每次传输都会清除 PI 中断线（上方也清过）。
         * 从 ROM 首字节向临时缓冲区执行一个字节传输，会重新置起中断线；保留该状态，由游戏处理程序接收。
         * 借用模式则由监视器读档收尾代码 mon_pi_owed_exit 处理。游戏地址寄存器稍后恢复。 */
        uint32_t t1 = c0_count();
        PI_DRAM_ADDR = (uint32_t)(uintptr_t)pi_rr_scratch & 0x1FFFFFFFu;
        PI_CART_ADDR = 0x10000000u;
        PI_WR_LEN = 0;
        while ((PI_STATUS & 3u) && ((c0_count() - t1) < 46875u * 2u)) {
        }
    }
#endif
    pif_poll_block_send();            /* PIF 中仍是本次启动的最后一条命令，而非已加载世界的命令 */
    if (h->hook_version >= 7u) {
        /* 恢复后的世界可能正处于已写入 DMA 地址、尚未写入长度的状态 */
        PI_DRAM_ADDR = h->reserved[0];
        PI_CART_ADDR = h->reserved[1];
        SI_DRAM_ADDR = h->reserved[2];
        if (h->reserved[3] || h->reserved[4]) {
            /* RDP：恢复存档中的冻结和命令来源标志。上方重新触发的 full sync 会在 RDP 解冻状态下运行；
             * 等待其完成，再设置恢复后的调度器预期状态。 */
            uint32_t t0 = c0_count();
            while ((DPC_STATUS & (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY)) && ((c0_count() - t0) < 46875u * 20u)) {
            }
            uint32_t dpc = h->reserved[3];
            DPC_STATUS = (dpc & 2u) ? 8u : 4u;         /* 冻结：置位（位 3）/清除（位 2） */
            DPC_STATUS = (dpc & 1u) ? 2u : 1u;         /* XBUS：置位（位 1）/清除（位 0） */
            /* RSP：信号 0..7（读取位 7..14，再从位 9 起写入清除/设置对）、break 中断使能，以及被替换世界残留的 BROKE 标志 */
            uint32_t sp = h->reserved[4];
            uint32_t w = 0;
            for (uint32_t i = 0; i < 8u; i++) {
                w |= ((sp >> (7u + i)) & 1u) ? (2u << (9u + 2u * i)) : (1u << (9u + 2u * i));
            }
            w |= (sp & 0x40u) ? (1u << 8) : (1u << 7);  /* break 中断：设置/清除 */
            if (!(sp & 0x2u) && (SP_STATUS & 0x2u)) {
                w |= 1u << 2;                           /* 清除 BROKE */
            }
            SP_STATUS = w;
        }
    }
    /* v12：对 libdragon 游戏而言，管线标志不能说明实际位置（没有 full sync 的列表结束后该标志会一直置位；
     * 若捕获时 RSP 在状态等待中，标志也会置位。《Mysterious Barricades》读档后 RDP 留在本次启动的位置，
     * 下一列表从错误处开始运行，游戏随即崩溃）。 */
    uint32_t rdp_busy = rom_is_libdragon() ? (DPC_CMD_BUSY | DPC_DMA_BUSY) : (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY);
    if ((h->hook_version >= 9u) && !(h->reserved[3] & rdp_busy) && (h->rcp[2] == h->rcp[1])) {
        /* v9：恢复 RDP 命令指针。存档时 RDP 在 rcp[1] 处空闲；图形任务让给音频后会从该位置恢复命令环，
         * 并且只写 DPC_END，因此必须让 RDP 回到存档中的位置，而不是本次启动最后一个列表结束的位置
         *（《Jet Force Gemini》读档后的首个任务曾卡在命令总线上，最终被看门狗停止）。
         * 若列表为空（START 和 END 相等）则不能执行该 kick：它会使 PIPE_BUSY 一直置位到下次 full sync；
         * 若游戏在下一帧前一直轮询忙标志，就永远无法继续（《Wave Race 64》《Rayman 2》）。大多数游戏存档列表的
         * 最后一条命令都是 full sync：在原地址重放它，结束后管线会在 rcp[1] 处空闲（若该时机不是 RDP 中断，
         * 重放产生的中断会在下方清除）。 */
        uint32_t dpc0 = h->reserved[3];
        uint32_t last = h->rcp[1] - 8u;
        uint32_t cmd = 0;
        if (dpc0 & 1u) {                          /* XBUS：命令环位于 DMEM（《Jet Force Gemini》） */
            if ((h->rcp[1] >= 8u) && (h->rcp[1] <= 0x1000u)) {
                cmd = *(vu32 *)(0xA4000000u + last);   /* v10 已恢复存档中的 DMEM */
            }
        } else if ((h->rcp[1] >= 8u) && (h->rcp[1] <= h->memsize)) {
            cmd = *(vu32 *)(0xA0000000u | last);
        }
        if ((cmd >> 24) == 0xE9u) {
            /* 若游戏调度器会在帧间冻结 RDP（Rare），且捕获时 RDP 已冻结，上方已恢复该状态：先解冻并运行同步，
             * 完成后再重新冻结（在冻结状态下排队的 kick 会等游戏下次解冻才执行，并产生意外中断；《Banjo-Tooie》
             * 的下一个列表因此卡在命令总线上）。 */
            if (dpc0 & 2u) {
                DPC_STATUS = 4u;
            }
            DPC_START = last;
            DPC_END = h->rcp[1];
            uint32_t t0 = c0_count();
            while ((DPC_STATUS & (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY)) && ((c0_count() - t0) < 46875u * 20u)) {
            }
            if (!dp_raise) {
                MI_INIT_MODE = MI_MODE_CLR_DP;
            }
            if (dpc0 & 2u) {
                DPC_STATUS = 8u;
            }
        } else if (rom_is_libdragon() && !(dpc0 & 1u) && (h->rcp[1] >= 8u) && (h->rcp[1] <= h->memsize)) {
            /* libdragon 的 RSP 队列通过单独写入 DPC_END 来追加 RDP 列表，使用队列副本中的结束位置，并假定 RDP
             * 的 CURRENT 也在那里。因此即使列表没有 full sync，RDP 也必须回到存档结束位置以便继续执行。
             *《BotBoy!64》中 RDP 留在本次启动更靠后的位置，读档后写入的首个结束指针未达到该位置，RDP 便继续
             * 执行内存内容直至卡死。空列表可用于设置当前位置（libdragon 初始化时也用此方式记录首个缓冲区）；
             * 它留下的管线忙标志不会被 libdragon 轮询。 */
            DPC_START = h->rcp[1];
            DPC_END = h->rcp[1];
            uint32_t t0 = c0_count();
            while ((DPC_STATUS & 0x600u) && ((c0_count() - t0) < 46875u)) {   /* 等待 START/END_VALID 清除 */
            }
        }
        /* 列表末尾没有 full sync，且并非 libdragon：指针已过期（《Rayman 2》的指针曾指向帧缓冲区）；
         * 空列表 kick 只会令管线保持忙碌，因此让 RDP 留在本次启动的位置。 */
    }
    /* v13：捕获时 RDP 管线仍忙、但 RSP 任务已完成（hook v7..v12 会接受此类时机：state_service 中的检查会放过管线标志）。
     * 列表最后一条 full sync 尚未完成，因此存档世界仍欠一个中断；其调度器会一直等待。之前没有任何代码触发该中断，
     *《Wave Race 64》约三次读档就有一次冻结。现在在列表结束位置解冻并运行该同步，然后保留其 DP 中断：RDP 会在存档的
     * END 位置结束且管线空闲，与 v9 kick 后的状态一致。若列表末尾已不是同步命令（RDP 取走命令后，FIFO 内存会还给游戏；
     *《Wave Race 64》会在此处存放顶点数据），则临时借用这 8 字节写入 hook 自己的同步命令，运行后恢复原数据。绝不能用
     * hook 自己的缓冲区作为命令地址，否则 RDP 会停在那里，游戏的下一任务会从该 FIFO 位置继续，导致 RDP 越界读取内存
     *（《Wave Race 64》曾在此类读档后数秒冻结）。libdragon（没有待处理同步）和已让出执行权的任务（没有 TASKDONE 信号，
     * 列表末尾也无同步）不适用此处理，RDP 保持本次启动的位置。 */
    if ((h->hook_version >= 7u) && (h->hook_version < 13u) && !rom_is_libdragon() && !dp_raise &&
        (h->reserved[3] & DPC_PIPE_BUSY) && !(h->reserved[3] & (DPC_CMD_BUSY | DPC_DMA_BUSY)) &&
        (h->reserved[4] & 0x200u)) {                    /* SP_STATUS 信号 2：任务已完成 */
        uint32_t dpc0 = h->reserved[3];
        uint32_t end = (h->hook_version >= 9u) ? h->rcp[1] : 0u;
        vu32 *tail = 0;
        if ((end >= 8u) && (h->rcp[2] == end)) {
            if (dpc0 & 1u) {                      /* XBUS：列表位于 DMEM（v10 已恢复） */
                if (end <= 0x1000u) {
                    tail = (vu32 *)(0xA4000000u + end - 8u);
                }
            } else if (end <= h->memsize) {
                tail = (vu32 *)(0xA0000000u | (end - 8u));
            }
        }
        if (tail) {
            uint32_t w0 = tail[0], w1 = tail[1];
            uint32_t lent = ((w0 >> 24) != 0xE9u);
            if (lent) {
                tail[0] = 0xE9000000u;
                tail[1] = 0;
            }
            if (dpc0 & 2u) {
                DPC_STATUS = 4u;                           /* 运行期间解冻 */
            }
            DPC_START = end - 8u;
            DPC_END = end;
            uint32_t t0 = c0_count();
            while ((DPC_STATUS & (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY)) && ((c0_count() - t0) < 46875u * 20u)) {
            }
            if (lent) {
                tail[0] = w0;
                tail[1] = w1;
            }
            if (dpc0 & 2u) {
                DPC_STATUS = 8u;                           /* 再次冻结 */
            }
            crumb(0x2Bu, dpc0, end | lent);
        }
    }
    /* 提示文字会绘制到 hook 最近见过的帧缓冲区中；这些缓冲区可能属于即将被替换的世界。从《GoldenEye》主菜单
     * 读档进入任务后，旧缓冲区指向任务数据，提示文字因此写坏数据（崩溃地址仅差两个像素）。必须从已加载世界当前显示的
     * 缓冲区重新开始记录。 */
    /* 在其 VI 管理器运行前，VI 寄存器仍描述被替换世界的视频模式。从《GoldenEye》主菜单读档进入另一种显示模式的任务时，
     * 第一帧会按菜单的几何参数显示，提示文字也会用错误跨度栅格化，直接写入游戏数据。此处立即设置已加载世界的 VI 模式
     *（VI_CURRENT 仍保持清零）。 */
    /* 只恢复显示模式、显示缓冲区、宽度和水平缩放：隔行模式（如《Turok 2》高分辨率模式）的时序寄存器会逐场切换，
     * 若直接恢复存档中的场时序，画面会偏移一帧。 */
    *(vu32 *)(VI_BASE + 0x00u) = h->vi[0];
    *(vu32 *)(VI_BASE + 0x04u) = h->vi[1];
    *(vu32 *)(VI_BASE + 0x08u) = h->vi[2];
    *(vu32 *)(VI_BASE + 0x30u) = h->vi[12];
    feedback_reset(h->vi[1] & 0x00FFFFFFu, h->vi[2]);
    /* AI 是唯一不会重新触发其挂起工作的 RCP 单元：读档约需 1.6 秒，其间音频缓冲区会耗尽，完成中断却发给了被替换的世界
     *（并已在上方清除）。依赖该中断补充缓冲区的音频引擎（《Turok 2》）会永久静音；通过提前补充缓冲区保持领先的驱动
     *（《GoldenEye》）若在恢复后的首次检查中发现 AI 空闲，也会改为等上一块播放结束后才提交下一块，导致此后每帧永久出现
     * 数百微秒间隙（读档后的轻微卡顿）。因此若当前 AI 空闲，就从已加载世界 RAM 的零数据块播放 16 KiB 静音
     *（22 kHz 时 93 ms）：中断会发给恢复后的世界，音频驱动首次检查时会发现 AI 忙。借用模式要在此后复制区域，
     * 可能耗尽大部分静音，因此由监视器读档收尾代码在区域恢复后提交（borrow_load_exit 会移交缓冲区）。若找不到零数据块，
     * 至少提交 hook 自身的 8 字节以触发中断。若 AI 仍有 DMA 在播放，也需考虑队列中的第二块：《Pokemon Stadium 2》战斗演示
     * 会流式播放十万字节以上的缓冲区；一次三秒读档后首次检查时仍有一块播放，恰好在收尾代码复制期间结束，游戏恢复时 AI
     * 已空闲且没有新数据，驱动卡在等待间隙的循环中（监视器探测显示每个 tick 都空闲）。只有 AI 已满（队列中有两块）时才无需处理。 */
#if AI_REPLAY
    /* v15：恢复捕获时的 AI 采样率。AI_DACRATE 只写，且游戏会按场景设置：若在不同采样率的场景上读档，原采样率会残留
     *（《Pokemon Stadium 2》在菜单 32 kHz 下加载战斗存档，会导致战斗音乐加速且每帧出现间隙）。按 osAiSetFrequency 的
     * 写入格式设置采样率和位速率，下方静音也按此速率播放。 */
    if ((h->hook_version >= 15u) && ((h->rcp[4] >> 16) == 0x4152u)) {
        uint32_t r = h->rcp[4] & 0xFFFFu;
        uint32_t b = (r + 1u) / 66u;
        if (b > 16u) b = 16u;
        if (b) {
            *(vu32 *)0xA4500010u = r;                   /* AI_DACRATE */
            *(vu32 *)0xA4500014u = b - 1u;              /* AI_BITRATE */
        }
    }
#endif
    if (borrowed_mode() || !(AI_STATUS & 0x80000000u)) {   /* 借用模式由收尾代码在复制回 RAM 后处理 */
        const uint32_t kick = (AI_REPLAY && (h->vi[14] & AI_REC_VALID)) ? 7u : 4u;
#if AI_REPLAY
        uint32_t need = AI_ZBLK;
        ai_len1 = AI_ZBLK;
        ai_len2 = (kick == 5u) ? AI_ZBLK : 0u;
        if ((kick == 7u) && (h->vi[14] & AI_REC_BUSY)) {
            /* 将捕获时的 FIFO 状态转换为静音：先播放当前 DMA 的剩余字节数；若其后还排有第二块，则再播放一块游戏常用长度
             *（未知时使用固定块：借用布局没有 tick 可供测量）。若捕获时 AI 空闲，虽然没有 FIFO 内容可重放，仍需播放此块
             * 或下方的 8 字节，原因与普通重放相同：读档清除了 AI 中断，依赖该中断补充数据的驱动会一直等待
             *（《Resident Evil 2》曾在此类读档后无声，下一次切换房间时卡在等待音频）。 */
            uint32_t rec = h->vi[14];
            ai_len1 = ((rec & 0x3FFFFu) + 7u) & ~7u;
            if (!ai_len1) ai_len1 = 8u;
            ai_len2 = (rec & AI_REC_FULL) ? (h->vi[15] ? ((h->vi[15] + 7u) & ~7u) : AI_ZBLK) : 0u;
            need = (ai_len1 > ai_len2) ? ai_len1 : ai_len2;
        }
        ai_zsrc = ((kick == 4u) || (kick == 5u) || (kick == 7u)) ? ai_silence_find(&need) : 0u;
        if (ai_len1 > need) ai_len1 = need;
        if (ai_len2 > need) ai_len2 = need;
#else
        ai_zsrc = ((kick == 4u) || (kick == 5u)) ? ai_silence_find() : 0u;
#endif
        AI_DG_EV(6, ai_zsrc | kick);
        if (ai_zsrc && !borrowed_mode()) {
#if AI_REPLAY
            AI_DRAM_ADDR = ai_zsrc;
            AI_LEN = ai_len1;
            if (ai_len2 && !(AI_STATUS & 0x80000000u)) {   /* 捕获时 FIFO 中排在第一块之后的第二块 */
                AI_DRAM_ADDR = ai_zsrc;
                AI_LEN = ai_len2;
            }
        } else if (!ai_zsrc && !(AI_STATUS & 0x80000000u)) {   /* 找不到零数据块（《Resident Evil 2》的 RAM 中没有）：播放 8 字节以触发中断 */
#else
            AI_DRAM_ADDR = ai_zsrc;
            AI_LEN = AI_ZBLK;
        } else if (!ai_zsrc && !(AI_STATUS & 0x80000000u)) {
#endif
            __asm__ volatile("cache 0x19, 0(%0)" : : "r"(st_ai_silence) : "memory");   /* Hit_Writeback_D */
            AI_DRAM_ADDR = (uint32_t)(uintptr_t)st_ai_silence & 0x1FFFFFFFu;
            AI_LEN = 8u;
        }
        AI_DG_EV(9, ai_dg[9] + 1u + (kick << 8));
    }
    if ((h->hook_version >= 7u) && h->reserved[5]) {
        /* 继续已存档世界的时钟：否则游戏下一帧会把整个读档过程（以及存档之后的时间）视为经过的时间
         *（《GoldenEye》的镜头会猛跳，插值动画会突然跳帧）。 */
        c0_set_count(h->reserved[5]);
        c0_set_compare(h->reserved[5] + h->compare_delta);
    } else {
        c0_set_compare(c0_count() + h->compare_delta);
    }
    if (rr & RR_RSP_RUN) {
        /* v12：RSP 停在状态等待处，等待 CPU 处理 full sync 或上方重新触发的同步点；从等待首条指令继续运行
         *（区域 1 已保存该 PC），恢复后的中断处理程序会清除它等待的信号。 */
        SP_STATUS = 1u;               /* clear halt */
    }
    tlb_save(&st_live);
    uint32_t same = 1;
    for (uint32_t i = 0; i < 32u; i++) {
        for (uint32_t j = 0; j < 4u; j++) {
            if (st_live.tlb[i][j] != h->ctx.tlb[i][j]) {
                same = 0;
            }
        }
    }
    if (same) {
        c0_set_entryhi(h->ctx.entryhi);
    } else {
        tlb_restore(&h->ctx);
    }
}

/* 清除已恢复存档中的“下次启动继续恢复”标记：先写卡带头部，再写入 SD 文件对应头部扇区（镜像本体不变）。
 * 若写入中断，存储卡上短暂出现空槽的时间窗口约为数毫秒。 */
static void state_resume_flag_clear(void) {
    /* 无条件清除：菜单读取的是文件中的标记，而卡带槽副本可能已被清除（此前清除时头部镜像丢失，或直接从槽位加载，
     * 但文件仍保留标记）。无论如何都要写回头部，否则每次启动都会再次恢复。 */
    st_hdr.flags &= ~4u;
    st_hdr.checksum = 0;
    st_hdr.checksum = hdr_checksum(&st_hdr);
    dcache_writeback_all();
#if !SC64SS_CARD_DIRECT
    if (rom_write_set(1u)) {
        pi_dma((uint32_t)(uintptr_t)&st_hdr, st_slot + STATE_HDR_OFF, STATE_HDR_LEN, 1u);
        rom_write_set(0);
    }
#endif
    sd_write_card2(st_card, st_slot, 1u);
    crumb(18u, st_slot, sd_state);
}

static void hold_release(void) {
    if (rsp_loop_pc) {
        SP_PC_REG = rsp_loop_pc;      /* 写入 PC 会清空流水线，重新开始等待循环 */
        SP_STATUS = 1u;               /* clear halt */
        rsp_loop_pc = 0;
    }
    st_hold = 0;
    hold_clock = 0;
}

static void state_done(uint32_t status) {
    vi_frz_end();                 /* 所有冻结都在此处或 state_finish_load 前结束 */
    hold_release();               /* v12：若等待时在 RSP 状态轮询处暂停，则恢复运行 */
    st_last_op = st_pending;
    st_last_status = status;
    st_last_dma = st_dma_ticks;
    st_last_wait = st_wait;
    st_pending = 0;
}

/* 恢复后的游戏应在垂直消隐期间收到 VI 中断。冻结在中断扫描线结束，但读档恢复或镜像写入会继续占用时间；
 * 游戏处理程序真正运行时，扫描束可能已深入当前帧（曾有一次读档时到达半行 166），导致处理程序晚一场才设置画面。
 * libdragon 调试构建还会在该处理程序中通过 USB 输出警告，打印过程可能拖到下一次延迟中断（混音器测试的显示等待因此超时）。
 * 所以最后再等待一次计数器回绕和中断扫描线，最多一帧。仅适用于常驻布局；借用模式收尾代码之后还要继续复制多帧数据。 */
static void vi_resume_align(void) {
    vi_frz_ended = 0;
    if (!((*(vu32 *)VI_BASE) & 3u) || borrowed_mode()) return;
    uint32_t intr = (vi_fld[0][3] & 0x3FFu) >> 1;
    uint32_t line = VI_CURRENT >> 1;
    if ((line >= intr) && (line <= (intr + 3u))) return;    /* 已处于中断扫描线附近 */
    uint32_t t0 = c0_count(), prev = line;
    while ((c0_count() - t0) < (46875u * 18u)) {
        line = VI_CURRENT >> 1;
        if (line < prev) {
            vi_wait_intr_line();
            return;
        }
        prev = line;
    }
}

/* 识别 libdragon 的状态等待循环（rsp_dma.inc，SpStatusWait / DMAWaitLoop）：mfc0 $1,status；and $1,t2；
 * bnez $1,-2；延迟槽中再次执行 mfc0 $1,status；随后 jr ra。若 RSP 停在循环内部（第 1..3 条指令），
 * 无论流水线状态如何，从第 0 条指令重新开始都能继续等待（写入 PC 会清空流水线）。返回循环首条指令在 IMEM 中的地址，
 * 未找到则返回 0。 */
static uint32_t rsp_wait_loop(uint32_t pc) {
    const vu32 *imem = (const vu32 *)0xA4001000u;
    for (uint32_t back = 4u; back <= 12u; back += 4u) {
        if (pc < back) {
            break;
        }
        uint32_t top = pc - back;
        if ((top + 16u) > 0x1000u) {
            continue;
        }
        uint32_t w0 = imem[top >> 2];
        if (((w0 & 0xFFE0FFFFu) != 0x40002000u) ||                        /* mfc0 rt, $4（读取状态） */
            ((imem[(top >> 2) + 1u] & 0xFC00003Fu) != 0x00000024u) ||      /* and */
            ((imem[(top >> 2) + 2u] & 0xFC1FFFFFu) != 0x1400FFFEu) ||      /* bne rs, zero, -2 */
            (imem[(top >> 2) + 3u] != w0)) {
            continue;
        }
        return top;
    }
    return 0;
}

/* v12：在垂直消隐期间等待。libdragon 的 RSP 队列会执行 RDP 命令，队列清空后自行暂停（触发 break：RSPQCmd_WaitNewInput），
 * 因此若游戏 RSP 每次消隐时都忙（全屏 3D，如 GL 示例及 jam 中的三个项目），就永远找不到安全时机。此时 CPU 留在此处，
 * 等 RSP 清空队列并等待 RDP 完成。RSP 最终会暂停，或停在等待 CPU 处理 full sync/同步点的状态轮询处（在 CPU 停在此处期间，
 * 不会产生第二个同步点，因此等待不会自行结束）。若由我们在该处暂停，RSP 会从等待循环首条指令继续；存档世界和当前世界都如此。
 * 等待期间挂起的中断会写入头部并在读档时重新触发（full sync 对应 DP，同步点对应 SP；AI 补充由读档静音处理；Compare 匹配会从
 * 冻结结束时恢复的时钟继续，即等待开始时的时刻）。若结束时 PI 或 SI 仍挂起（两者都不重新触发），或存在其他中断，则等下一次
 * 垂直消隐。成功时返回 1 并设置 st_hold。 */
static uint32_t state_hold(void) {
    uint32_t t0 = c0_count(), t_sig = 0, ok = 0, halted = 0;
    hold_count0 = t0;
    hold_compare0 = c0_compare();
    rsp_loop_pc = 0;
    while ((c0_count() - t0) < HOLD_TICKS) {
        uint32_t sp = SP_STATUS;
        uint32_t dp = DPC_STATUS;
        if ((sp & (SP_DMA_BUSY | SP_DMA_FULL)) || (dp & (DPC_CMD_BUSY | DPC_DMA_BUSY))) {
            t_sig = 0;
            continue;
        }
        if (sp & SP_HALT) {
            ok = 1u;                                      /* RSP 已自行暂停 */
            break;
        }
        uint32_t mi = MI_INTERRUPT & MI_INTR_MASK & 0x3Fu;
        if (!(sp & 0x380u) || !(mi & (MI_INTR_SP | MI_INTR_DP))) {   /* 信号 0..2 需要由 CPU 清除 */
            t_sig = 0;
            continue;
        }
        if (t_sig == 0) {
            t_sig = c0_count() | 1u;
            continue;
        }
        if ((c0_count() - t_sig) < HOLD_SIG_TICKS) {
            continue;
        }
        /* 所有迹象都表明 RSP 在等待状态寄存器：暂停并进一步检查 */
        SP_STATUS = 2u;                                   /* 设置 HALT */
        uint32_t t1 = c0_count();
        while ((!(SP_STATUS & SP_HALT) || (SP_STATUS & (SP_DMA_BUSY | SP_DMA_FULL))) && ((c0_count() - t1) < 46875u)) {
        }
        if (SP_STATUS & SP_HALT) {
            uint32_t top = rsp_wait_loop(SP_PC_REG & 0xFFCu);
            if (top) {
                rsp_loop_pc = top;
                halted = 1u;
                ok = 1u;
                break;
            }
            SP_STATUS = 1u;                               /* 不在目标循环：恢复运行 */
        }
        t_sig = 0;
    }
    uint32_t mi = 0, ip = 0;
    if (ok) {
        /* 等待 PI 和 SI 完成当前操作（游戏 DMA 可能持续数毫秒） */
        uint32_t t1 = c0_count();
        while (((PI_STATUS & 3u) || (SI_STATUS & 3u)) && ((c0_count() - t1) < (46875u * 20u))) {
        }
        /* 冻结从游戏处理 VI 中断的位置开始：等待扫描计数回绕到中断扫描线。扫描行数在此之后读取，因为 RSP 最后发送的
         * full sync 可能在命令标志清除数微秒后才从管线完成，其产生的中断属于此捕获时机；《Repairman vs Creatures》曾漏掉
         * 该中断，导致 RSP 等待一个永远不会到来的处理。 */
        if ((*(vu32 *)VI_BASE) & 3u) {
            uint32_t prev = VI_CURRENT >> 1;
            t1 = c0_count();
            while ((c0_count() - t1) < (46875u * 18u)) {
                uint32_t line = VI_CURRENT >> 1;
                if (line < prev) {
                    vi_wait_intr_line();
                    break;
                }
                prev = line;
            }
        }
        t1 = c0_count();
        while ((DPC_STATUS & (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY)) && ((c0_count() - t1) < (46875u * 2u))) {
        }                                                 /* 没有 full sync 的列表会一直保持管线标志：最多等待 2 ms */
        mi = MI_INTERRUPT & MI_INTR_MASK & 0x3Fu;
        ip = c0_cause() & 0xFF00u;
        if (!(c0_status() & (1u << 15))) {
            ip &= ~(1u << 15);
        }
        if ((PI_STATUS & 3u) || (SI_STATUS & 3u) || (mi & ~(MI_INTR_VI | MI_INTR_SP | MI_INTR_DP | MI_INTR_AI)) ||
            (ip & ~(CAUSE_IP2_RCP | (1u << 15)))) {
            ok = 0;
        }
    }
    if (!ok) {
        if (halted) {
            SP_PC_REG = rsp_loop_pc;
            SP_STATUS = 1u;
            rsp_loop_pc = 0;
        }
        crumb(20u, c0_count() - t0, (SP_STATUS << 16) | (mi << 8) | (ip >> 8));
        return 0;
    }
    if ((ip & (1u << 15)) && ((hold_compare0 - hold_count0) < 1024u)) {
        hold_count0 = hold_compare0 - 1024u;              /* 匹配时刻落在处理程序自身耗时内：调整后使其再次触发 */
    }
    st_hold = RR_HOLD | ((mi & MI_INTR_SP) ? RR_SP : 0u) | ((mi & MI_INTR_DP) ? RR_DP : 0u) | (halted ? RR_RSP_RUN : 0u);
    hold_clock = 1u;
    crumb(19u, c0_count() - t0, (rsp_loop_pc << 16) | (mi << 8) | st_hold);
    return 1u;
}

/* 每次异常都会检查：等待中的存档/读档请求使用第一个安全的 RCP 中断时机。 */
static void state_service(uint32_t cause) {
    if (!st_pending) {
        return;
    }
    ST_DBG(st_dbg[0]++;)
    if ((cause & CAUSE_EXC_MASK) != 0) {
        ST_DBG(st_dbg[1]++;)
        return;                                   /* 不是中断 */
    }
    uint32_t sr = c0_status();
    uint32_t ip = cause & 0xFF00u;
    if (!(sr & (1u << 15))) {
        ip &= ~(1u << 15);                        /* 已屏蔽的 Compare 匹配：没有线程在等待 */
    }
    if (borrowed_mode()) {
        ip &= ~(1u << 15);                        /* 监视器捕获时没有 Compare 中断；若在借用期间 DMA 时到期，则属于冻结世界之后的时钟 */
    }
    ST_DBG(st_dbg[7] = cause;)
    ST_DBG(st_dbg[8] = sr;)
    if (ip != CAUSE_IP2_RCP) {
        ST_DBG(st_dbg[2]++;)
        return;                                   /* 仅 RCP 中断线挂起，没有其他中断 */
    }
    /* 借用模式：捕获时机来自监视器，在其暂存 hook 和执行 DMA 之前（这些操作需要数十毫秒，期间会到来新的 VI 和 AI 缓冲区切换；
     * 实时中断位不可能一直保持为同一组合，因此若不是从没有音频切换的 VI 开始，每次借用都会超时）。 */
    /* 只计入游戏已启用的中断：游戏若屏蔽某个中断并通过轮询等待（libdragon 会一直保留 PI 挂起位），
     * 该中断就不是冻结世界会丢失的事件。 */
    uint32_t mi = (borrowed_mode() ? borrow_mi : MI_INTERRUPT) & MI_INTR_MASK & 0x3Fu;
    ST_DBG(st_dbg[9] = mi;)
#if SC64SS_CARD_DIRECT
    /* 卡带直连监视器也会在卡带传输结束时捕获（可单独捕获或与 VI 同时捕获；流式场景通常只在帧边界让 PI 保持忙碌，
     * 见 monitor.S mt_why）。监视器退出时会重新触发该中断线（mon_pi_owed_exit），并由状态标记记录（RR_PI）：
     * 与 VI 同时发生时属于 VI 时机，单独发生则是类似 RSP/DP 的帧中途时机。 */
    if (borrowed_mode() && (mi == (MI_INTR_VI | MI_INTR_PI))) mi = MI_INTR_VI;
    if ((mi != MI_INTR_VI) && (mi != MI_INTR_SP) && (mi != MI_INTR_DP) && !(borrowed_mode() && (mi == MI_INTR_PI))) {
#else
    if ((mi != MI_INTR_VI) && (mi != MI_INTR_SP) && (mi != MI_INTR_DP)) {
#endif
        ST_DBG(st_dbg[3]++;)
        return;
    }
    if (mi & MI_INTR_VI) {
        st_wait++;                                /* 逐帧计数，等待最终可以超时结束 */
    }
    uint32_t sp = SP_STATUS;
    uint32_t dp = DPC_STATUS;
    ST_DBG(st_dbg[10] = sp;)
    ST_DBG(st_dbg[11] = dp;)
    uint32_t bad = 0;
    if (!(sp & SP_HALT) || (sp & (SP_DMA_BUSY | SP_DMA_FULL))) {
        ST_DBG(st_dbg[4]++;)
        bad = 1;
    }
    /* 要求 RDP 命令单元和 DMA 单元空闲；对显示列表以 full sync 结尾的游戏（所有零售游戏），还要等待管线空闲：
     * full sync 完成前管线标志会一直置位，因此 DP 中断仍未到来。此时存档会导致读档后的游戏永远等待该中断
     *（《Wave Race 64》约三分之一的演示读档会冻结，《Banjo-Kazooie》约五分之一；旧版本 1.2..1.4 为兼容 libdragon
     * 曾放过该标志）。libdragon 游戏的帧不以 sync 结尾，因此该标志会一直置位（曾在无待绘制内容的音频播放器 tick 中观察到）；
     * 不发送 sync 的零售游戏也会如此。所以等待 STATE_PIPE_WAIT 帧后放宽管线标志检查，读档时自行运行存档所欠的同步。 */
    uint32_t dp_busy = DPC_CMD_BUSY | DPC_DMA_BUSY;
    if (!rom_is_libdragon() && (st_wait < STATE_PIPE_WAIT)) {
        dp_busy |= DPC_PIPE_BUSY;
    }
    if (dp & dp_busy) {
        ST_DBG(st_dbg[5]++;)
        bad = 1;
    }
    if ((PI_STATUS & 3u) || (SI_STATUS & 3u)) {
        ST_DBG(st_dbg[6]++;)
        bad = 1;
    }
    if (snap_active) {
        bad = 1;
    }
    if (bad && !snap_active && (mi == MI_INTR_VI) && !borrowed_mode() && rom_is_libdragon() &&
        (st_hold_tries < HOLD_TRIES)) {
        st_hold_tries++;              /* v12：等待机制（参见 state_hold） */
        if (state_hold()) {
            bad = 0;
        }
    }
    if (bad) {
        if (st_wait > STATE_WAIT_MAX) {
            state_done(ST_TIMEOUT);
        }
        return;
    }
    if ((mi != MI_INTR_VI) && (st_wait < STATE_PREFER_VI) && !borrowed_mode()) {
        /* 借用模式下，监视器在 SP/DP 完成时机进入 hook 前已经等过帧边界；此处冻结期间不会再有 VI 到来。 */
        /* SP/DP 完成时机位于帧中途：会在帧间冻结/解冻 RDP 的调度器（如《Banjo-Tooie》）会将状态保存在我们未捕获的 RDP
         * 寄存器中，曾导致读档后 Boss 过场死锁。优先等到 RCP 空闲的 VI 中断；若游戏在每个 VI 时 RDP 都忙
         *（如《SM64》城堡庭院），则在 STATE_PREFER_VI 帧后仍可回退到 SP/DP 完成时机。 */
        return;
    }
    st_dma_ticks = 0;
    vi_frz_begin(mi == MI_INTR_VI);
    if (st_pending != STATE_OP_LOAD) {
        rom_write_set(1u);            /* 将状态、缩略图和画面写入卡带 */
    }
    crumb(2u, st_pending, mi);
    if (st_pending == STATE_OP_MENU) {
        uint32_t r = menu_run(cause, mi);
        if (r == 3u) {                    /* 在此启动自由镜头：先将当前世界存入临时槽，再进入查看器 */
            st_view_live = 1u;
            st_pending = STATE_OP_SAVE;
            goto view_live;
        }
        if (r != 1u) {
            state_done(ST_OK);            /* 面板已关闭或已在面板内存档：返回游戏 */
            return;
        }
        /* 用户选择了读档：st_slot 已设置，继续执行下方读档流程 */
    } else if (st_pending == STATE_OP_SAVE) {
view_live:
        if (st_view_live) {
            /* 拍照暂停：先将当前世界保存到卡带临时槽（不绑定存储卡槽，也不镜像到 SD），随后由下方读档流程
             * 加载该状态、进入查看器，再次加载并恢复游戏。 */
            st_slot = cart_scratch_take();
            if (!st_slot) {
                feedback_show("无存档槽");
                state_done(ST_NO_STATE);
                return;
            }
            uint32_t saved = state_do_save(cause, mi);
            crumb(3u, saved, st_slot);
            if (saved == ST_OK) slot_patch_clean_frame(st_slot);   /* 面板内存档：恢复面板下方的画面（无暂存画面时不处理） */
            if (saved != ST_OK) {
                cart_scratch_drop(st_slot);
                feedback_show("存档失败");
                state_done(saved);
                return;
            }
            st_view = 1u;
            goto load_path;
        }
        if (!st_slot) st_slot = card_bind(st_card, 0, st_prefer);   /* 为存储卡槽分配对应的卡带槽 */
        if (!st_slot) {
                feedback_show("无存档槽");
            state_done(ST_NO_STATE);
            return;
        }
        thumb_capture();
        uint32_t saved = state_do_save(cause, mi);
        crumb(3u, saved, st_slot);
        if (saved == ST_OK) {
            rom_write_set(0);             /* 镜像开始前关闭 ROM 写入：卡带会因镜像写入忙碌超过命令超时时间，
                                           * 若之后才发出“关闭”命令，该命令可能丢失 */
            card_set(st_card, st_hdr.flags, st_hdr.stamp, st_hdr.stamp_time, st_hdr.image_len);
            if (!sd_write_card2(st_card, st_slot, 0) && (sd_state == 1u)) {
                sd_pending_slot = st_slot;    /* 记忆卡镜像仍在流式写入：本次存档排在其后 */
            }
            feedback_show("存档已保存");
        } else {
            feedback_show("存档失败");
        }
        state_done(saved);
        return;
    }
load_path:
    st_view_done = 0;                 /* 清除本次读档的查看结果，不沿用上次查看状态 */
    if (!st_slot) {                   /* 组合键、恢复启动或 PC 请求：读取文件并分配卡带槽 */
        st_slot = card_bind(st_card, 1u, st_prefer);
        if (!st_slot) {
            feedback_show("无存档");
            state_done(ST_NO_STATE);
            return;
        }
    }
    uint32_t status = state_do_load();
    if (status != ST_OK) {
        state_done(status);       /* 头部检查通过后若读档失败，RAM 可能已被部分替换；至少向 PC 报告失败原因 */
        return;
    }
    if (st_view) {
        st_view = 0;
        st_view_done = 1u;
        st_view_status = view_run();  /* 飞行查看已加载画面；此后 RAM 和 RCP 状态可能已改变 */
        status = state_do_load();     /* 再次加载世界，确保完全恢复到存档状态 */
        if (st_view_live) {
            cart_scratch_drop(st_slot);   /* 临时状态不属于任何存档槽：清除其头部 */
            st_view_live = 0;
        }
        if (status != ST_OK) {
            state_done(status);
            return;
        }
    }
    if (resume_pending) {
        resume_pending = 0;
        state_resume_flag_clear();
    }
    vi_frz_end();                 /* 在场起始处结束冻结，然后设置已加载世界的 VI */
    state_finish_load();
    crumb(11u, st_hdr.ctx.epc, st_hdr.ctx.status);
    feedback_show((st_view_done && (st_view_status != ST_OK)) ? "无可用画面" : "已读取存档");   /* 自由镜头无法启动时显示提示，但存档仍已成功加载 */
    if (borrowed_mode() && st_view_done && (st_view_status != ST_OK)) {
        view_decline_notice();    /* 本次访问结束后不会再有 hook tick 显示提示：将消息绘制到当前画面并停留一秒 */
    }
    state_done(ST_OK);            /* 在切换回游戏世界前发送操作结果 */
    TR_STAGE = 7;
    reentry = 0;
    vi_resume_align();
    if ((st_hdr.hook_version >= 7u) && st_hdr.reserved[5]) {
        /* 最后再次恢复存档世界的时钟：state_do_load_body 已设置存档时钟，但 vi_frz_end 随后恢复了冻结期间的当前时钟，
         * 导致游戏下一帧把存档之后的全部时间都算作已流逝。《Episode I Racer》会按该时间差累计物理状态，读档后飞船可能爆炸
         * 或从空中坠下。借用模式还会在此后由收尾代码复制内存区域，最多再耗时数帧。 */
        c0_set_count(st_hdr.reserved[5]);
        c0_set_compare(st_hdr.reserved[5] + st_hdr.compare_delta);
    }
    if (borrowed_mode()) {
        borrow_pc_ack(st_view_done ? st_view_status : ST_OK);   /* 若曾启动查看器，则回复其运行结果 */
        borrow_load_exit();       /* hook 所在区域当前是暂存数据；监视器将其恢复后通过 eret 返回 */
    }
    state_resume(&st_hdr.ctx);
}


/* ---- 手柄触发（无需外接设备即可存档/读档） ----------------------------------------
 * 游戏通过 DMA 在 RAM 缓冲区和 PIF RAM 之间传输 64 字节 joybus 数据块来读取手柄。SI 会在 SI_DRAM_ADDR 中保留
 * 最近一次 DMA 的 RDRAM 地址，因此无需知道 libultra 将缓冲区放在哪里即可定位。每个 VI tick 从 RDRAM 非缓存段
 * 读取该数据块（确保看到 DMA 写入的内容），取出通道 0 的按键字；组合键持续按住 combo_hold 个 tick 后排入存档/读档请求。
 * 绝不直接访问 PIF RAM：若 PIF 正在事务处理中执行 PIO 读取，会卡住 SI，使游戏手柄读取永远无法完成（实机已复现两次）。
 * PIF 尚未响应时，数据块仍是 libultra 填充的 0xFF，读起来像“所有按键都按下”；此值会被拒绝。 */

/* 启动配置块。菜单分支会在暂存 blob 中修补此结构（偏移由 hook_blob.h 提供），并写入按 ROM 大小计算的槽位表；
 * PC 也可以通过邮箱修改触发键配置。默认值适用于 8 MiB ROM（SM64）。此结构不能声明为 static，以便 nm 找到其符号。 */
#define CFG_MAGIC       0x43464731u /* “CFG1” */
#define CFG_SLOTS_MAX   8u
struct hook_cfg {
    uint32_t magic;
    uint32_t slots_n;
    uint32_t slots[CFG_SLOTS_MAX];   /* 8 MiB 存档槽的卡带 PI 地址（0 表示无） */
    uint32_t combo_save;
    uint32_t combo_load;
    uint32_t combo_hold;             /* 组合键必须持续按住的 tick 数 */
    uint32_t combo_enabled;
    uint32_t cur_slot;               /* 组合键使用的存档槽 */
    uint32_t rom_size;               /* ROM 大小信息，由菜单设置 */
    uint32_t sd_sectors[CFG_SLOTS_MAX]; /* 槽位对应 SD 文件表中的扇区数（0 表示没有文件） */
    uint32_t combo_menu;             /* 打开面板的组合键 */
    uint32_t image_len;              /* 0 表示完整镜像；0x400000 表示游戏不使用 Expansion Pak */
    uint32_t feedback;               /* 快速组合键触发后是否显示存档/读档提示 */
    uint32_t spare;
    uint32_t dev_watch[4];           /* 开发诊断：监视器心跳每 tick 复制的 RAM 字（0 表示无）；PC 写入卡带暂存副本 */
    uint32_t pc_req;                 /* PC 通过 USB 发来的请求，存于暂存副本：低字节为操作（1 存档、2 读档、3 面板、5 截图），
                                      * 高半字为序号；监视器设置请求，hook 清除并回复 */
    uint32_t pc_ack;                 /* 序号 << 16 | 0x100 | 上一请求的状态 */
    uint32_t pc_shot;                /* 最近一张截图的卡带 PI 地址（0 表示无） */
    uint32_t pc_pad;                 /* PC 虚拟手柄，覆盖通道 0 响应：buttons << 16 | x << 8 | y ... */
    uint32_t pc_padn;                /* ... 对应轮询序号 << 16 | 轮询次数（monitor.S 保留计数） */
    uint32_t pc_spare[3];
    uint32_t combo_step;             /* 0xA0：逐帧模式的步进键（默认 L，菜单可更改） */
    uint32_t combo_shot;             /* 0xA4：截图键（轻按触发；0 表示无） */
    uint32_t shot_sectors;           /* 0xA8：截图文件扇区数（0 表示无文件；运行表位于 SHOT_TABLE_PI，头部块位于 SHOT_HDR_PI） */
    uint32_t shot_fill;              /* 0xAC：文件下一个空闲扇区（启动时跳过 SHOT_HDR_SECTORS） */
    uint32_t shot_count;             /* 0xB0：文件中的截图数量（菜单下次启动时整理文件） */
    uint32_t card_n;                 /* 0xB4：索引中的存储卡槽位/文件数；cur_slot 在其中计数 */
    uint32_t resume_card;            /* 0xB8：启动时恢复的存储卡槽位（+1；监视器通过 spare 第 8 位获知） */
    uint32_t card_flags;             /* 0xBC：位 0 表示卡满（空槽少于请求数），位 1 表示列表受映射区容量限制 */
};
struct hook_cfg hook_cfg __attribute__((aligned(16))) = {
    CFG_MAGIC, 7u, {0x10800000u, 0x10FC8000u, 0x11790000u, 0x11F58000u, 0x12720000u, 0x12EE8000u, 0x136B0000u, 0u},
     0x0830u /* L + R + 上方向键 */, 0x0430u /* L + R + 下方向键 */, 12u, 1u, 0u, 0u, {0},
     0x3010u /* R + Z + Start（原版手柄以 L + R + Start 重置摇杆） */, 0u, 1u, 0u, {0u, 0u, 0u, 0u}, 0u, 0u, 0u, 0u, 0u, {0u, 0u, 0u},
     0x0020u /* L：逐帧步进 */, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
#define CFG_WORDS       48u
_Static_assert(sizeof(struct hook_cfg) == CFG_WORDS * 4u, "CFG_WORDS");
/* monitor.S 按偏移从暂存副本读取这些字段 */
_Static_assert(__builtin_offsetof(struct hook_cfg, combo_save) == 0x28u, "monitor.S: combo_save");
_Static_assert(__builtin_offsetof(struct hook_cfg, combo_load) == 0x2Cu, "monitor.S: combo_load");
_Static_assert(__builtin_offsetof(struct hook_cfg, combo_hold) == 0x30u, "monitor.S: combo_hold");
_Static_assert(__builtin_offsetof(struct hook_cfg, combo_enabled) == 0x34u, "monitor.S: combo_enabled");
_Static_assert(__builtin_offsetof(struct hook_cfg, combo_menu) == 0x60u, "monitor.S: combo_menu");
_Static_assert(__builtin_offsetof(struct hook_cfg, dev_watch) == 0x70u, "monitor.S: dev_watch");
_Static_assert(__builtin_offsetof(struct hook_cfg, pc_req) == 0x80u, "monitor.S: pc_req");
_Static_assert(__builtin_offsetof(struct hook_cfg, pc_pad) == 0x8Cu, "monitor.S: pc_pad");
_Static_assert(__builtin_offsetof(struct hook_cfg, pc_padn) == 0x90u, "monitor.S: pc_padn");
_Static_assert(__builtin_offsetof(struct hook_cfg, spare) == 0x6Cu, "monitor.S: spare");
_Static_assert(__builtin_offsetof(struct hook_cfg, combo_step) == 0xA0u, "menu: combo_step");
_Static_assert(__builtin_offsetof(struct hook_cfg, combo_shot) == 0xA4u, "monitor.S: combo_shot");
_Static_assert(__builtin_offsetof(struct hook_cfg, shot_sectors) == 0xA8u, "menu: shot_sectors");
_Static_assert(__builtin_offsetof(struct hook_cfg, shot_fill) == 0xACu, "menu: shot_fill");
_Static_assert(__builtin_offsetof(struct hook_cfg, card_n) == 0xB4u, "menu: card_n");
_Static_assert(__builtin_offsetof(struct hook_cfg, resume_card) == 0xB8u, "menu: resume_card");
_Static_assert(__builtin_offsetof(struct hook_cfg, card_flags) == 0xBCu, "menu: card_flags");
_Static_assert(__builtin_offsetof(struct hook_cfg, shot_count) == 0xB0u, "menu: shot_count");
static uint32_t borrowed_mode(void) {
    return (hook_cfg.spare & 0x20u) ? 1u : 0u;   /* hook_cfg.spare 第 5 位：不驻留 hook，改由监视器借用其区域 */
}
static uint32_t step_button(void) {
    return hook_cfg.combo_step ? (hook_cfg.combo_step & 0xFFFFu) : 0x0020u;   /* 逐帧步进键（若未配置则为 L） */
}
static uint32_t image_len_max(void) {
    return borrowed_mode() ? STATE_IMAGE_LEN_B : STATE_IMAGE_LEN;
}
static uint32_t slot_len_cur(void) {
    /* 两种布局统一使用较大的借用模式槽位尺寸：无论游戏以何种方式启动，菜单槽位表和 SD 文件格式都相同，
     * 因此切换慢动作选项（需要常驻 hook）不会丢失存档。 */
    return STATE_SLOT_LEN_B;
}
static uint32_t image_len(void) {
    if (borrowed_mode()) return STATE_IMAGE_LEN_B;
    return (hook_cfg.image_len == 0x400000u) ? 0x400000u : STATE_IMAGE_LEN;
}
static uint32_t pad_buttons = 0;
static uint32_t pad_valid = 0;
static uint32_t combo_cnt_save = 0;
static uint32_t combo_cnt_load = 0;
static uint32_t combo_cnt_menu = 0;
static uint32_t combo_cnt_shot = 0;

static inline uint32_t pif_byte(const uint32_t *w, uint32_t i) {
    return (w[i >> 2] >> (24u - 8u * (i & 3u))) & 0xFFu;
}

static uint32_t pad_buf = 0;            /* 游戏 joybus 数据块在 RDRAM 中的地址（诊断用） */
static uint32_t pad_btn_addr = 0;       /* 数据块中通道 0 按键字的 RDRAM 地址 */
static uint32_t pad_si_age = 0;         /* 距上次 SI 传输完成、手柄数据更新以来的 VI tick 数 */

/* 解析 RDRAM 地址 `base` 处的 joybus 数据块；成功读取通道 0 按键时返回 1。 */
static uint32_t pad_parse(uint32_t base) {
    if ((base == 0) || (base & 7u) || (base > 0x007FFFC0u)) {
        return 0;
    }
    const vu32 *src = (const vu32 *)(0xA0000000u | base);
    uint32_t w[16];
    for (uint32_t i = 0; i < 16u; i++) {
        w[i] = src[i];
    }
    uint32_t i = 0, ch = 0;
    while (i < 63u) {
        uint32_t t = pif_byte(w, i);
        if (t == 0xFEu) {
            break;                       /* 数据块结束 */
        }
        if (t == 0xFFu) {
            i++;                         /* 填充字节 */
            continue;
        }
        if ((t == 0x00u) || (t == 0xFDu)) {
            ch++;                        /* 跳过/重置通道 */
            i++;
            continue;
        }
        uint32_t tx = t & 0x3Fu;
        uint32_t rxb = pif_byte(w, i + 1u);
        uint32_t rx = rxb & 0x3Fu;
        uint32_t cmd = pif_byte(w, i + 2u);
        if ((ch == 0u) && (cmd == 0x01u) && (rx >= 4u) && ((i + 4u) < 64u)) {
            if (rxb & 0xC0u) {
                return 1;                /* 无手柄或数据溢出：保留上次读取值 */
            }
            uint32_t b = (pif_byte(w, i + 3u) << 8) | pif_byte(w, i + 4u);
            if (b == 0xFFFFu) {
                return 1;                /* libultra 填充值：PIF 尚未完成对此数据块的响应 */
            }
            pad_buttons = b;
            pad_valid = 1;
            pad_buf = 0x80000000u | base;
            pad_btn_addr = 0xA0000000u | (base + i + 3u);
            return 1;
        }
        i += 2u + tx + rx;          /* 命令字节计入 tx 长度 */
        ch++;
    }
    return 0;
}

/* 每次 SI 传输完成时，游戏的数据块都是最新的；在 libultra 交给游戏前读取。组合键完整按住时，从数据块中清除对应按键，
 * 让游戏不会响应这些按键（例如按 Start 不会暂停，按 Z 不会蹲下）。 */
/* 组合键完整按住时要对游戏隐藏的按键：仅隐藏该组合独有的按键，不隐藏各组合共享的按键（例如配置中的 L 和 R）。
 * 游戏此前已经看到共享键处于按下状态；若在轻点方向键或 Start 时将其释放再按下，可能触发额外操作
 *（《Mario 64》曾将其识别为镜头按键）。单独配置的组合键则隐藏其全部按键。 */
static uint32_t pad_combo_hide(void) {
    uint32_t hide = 0, common = 0xFFFFu;
    const uint32_t masks[3] = {hook_cfg.combo_save, hook_cfg.combo_load, hook_cfg.combo_menu};
    for (uint32_t i = 0; i < 3u; i++) {
        uint32_t m = masks[i];
        if (!m) continue;
        common &= m;
        if ((pad_buttons & m) == m) hide |= m;
    }
    if (hide && (common != hide)) hide &= ~common;
    if (hook_cfg.combo_shot && ((pad_buttons & hook_cfg.combo_shot) == hook_cfg.combo_shot)) {
        hide |= hook_cfg.combo_shot;      /* 截图组合键仅由此功能使用 */
    }
    return hide;
}

static void pad_si_tick(void) {
    if (!hook_cfg.combo_enabled && !(hook_cfg.spare & 4u)) {
        return;
    }
    /* 64 字节传输完成后，SI 地址寄存器保存的是最后一个 8 字节单元的地址（起始地址 + 0x38）。优先尝试以此地址结尾的数据块。 */
    uint32_t a = SI_DRAM_ADDR & 0x00FFFFFFu;
    if ((hook_cfg.spare & 4u) && vpak_loaded && (a >= 0x38u) && (tramp_state != 1u)) {
        vpak_serve(a - 0x38u);       /* 虚拟 Controller Pak 响应通道 0 的附件命令
                                      *（备用路径：若游戏处理程序已修补，则由该处理程序响应） */
    }
    if (!hook_cfg.combo_enabled) {
        return;
    }
    uint32_t got = ((a >= 0x38u) && pad_parse(a - 0x38u)) || pad_parse(a);
    if (got) {
        pad_si_age = 0;               /* 本 tick 不再刷新：下方会从此数据块中清除已按住的组合键 */
    }
    if (got && pad_btn_addr) {
        uint32_t hide = pad_combo_hide();
        if (hide) {
            uint32_t w = ((uint32_t)*(volatile uint8_t *)pad_btn_addr << 8) | *(volatile uint8_t *)(pad_btn_addr + 1u);
            w &= ~hide;
            *(volatile uint8_t *)pad_btn_addr = (uint8_t)(w >> 8);
            *(volatile uint8_t *)(pad_btn_addr + 1u) = (uint8_t)w;
        } else if (speed_div == SPEED_STEP) {
            uint32_t sb = step_button();                       /* 步进键用于推进画面，游戏不会收到该按键 */
            *(volatile uint8_t *)pad_btn_addr &= (uint8_t)~(sb >> 8);
            *(volatile uint8_t *)(pad_btn_addr + 1u) &= (uint8_t)~sb;
        }
    }
}

/* 每个 VI tick 也刷新一次：libdragon 游戏通常会在关闭中断的情况下完成手柄传输，且不会触发异常（同步 joybus 路径会自行
 * 轮询并确认 SI），因此上方的传输完成处理不会运行，手柄数据会一直停留在启动时遗留的数据块中。SI 空闲时，其最近一次传输
 * 的数据块已完整，可直接读取；最多延迟一帧，而组合键会持续按住多个 tick。 */
static void pad_vi_refresh(void) {
    if (!hook_cfg.combo_enabled || (SI_STATUS & 3u)) {
        return;
    }
    if (pad_si_age < 1000u) {
        pad_si_age++;
    }
    if (pad_si_age < 4u) {
        return;                       /* 最近刚处理过传输完成，按键数据仍有效。若游戏每隔一帧轮询一次，则在中间帧重新读取数据块；
                                       * 否则，传输完成处理已清除组合键，持续按住的状态会丢失 */
    }
    uint32_t a = SI_DRAM_ADDR & 0x00FFFFFFu;
    if (!((a >= 0x38u) && pad_parse(a - 0x38u))) {
        pad_parse(a);
    }
}

/* 主机端请求（组合键或面板请求）：不通过邮箱回复。 */
static void state_queue(uint32_t op) {
    if (st_pending || snap_active || (sd_state == 1u) || shot_state) {
        return;
    }
    if ((op != STATE_OP_LOAD) && (dbg_unlock_ok == 0)) {
        return;                       /* 卡带尚未响应过 */
    }
    {
        uint32_t st = 0;
        if (!card_info(hook_cfg.cur_slot, &st, 0, 0)) {
            return;                  /* 存储卡槽不存在或尚未配置 */
        }
        if ((op == STATE_OP_LOAD) && !(st & 0xFFu)) {
            return;                  /* 该槽位没有存档 */
        }
        if ((op == STATE_OP_LOAD) && borrowed_mode() && (st & SLX_RESIDENT)) {
            return;                  /* 存档是在开启慢动作时创建的，必须使用该模式（面板会说明原因） */
        }
    }
    st_card = hook_cfg.cur_slot;
    st_slot = 0;                     /* 稍后在 state_service 中绑定到卡带槽 */
    st_prefer = 0xFFu;
    crumb(1u, op, pad_buttons);
    st_seq = 0;
    st_wait = 0;
    st_hold_tries = 0;
    st_dma_ticks = 0;
    st_pending = op;
}

static void combo_service(void) {
    if (!hook_cfg.combo_enabled || !pad_valid) {
        return;
    }
    if (hook_cfg.combo_save && ((pad_buttons & hook_cfg.combo_save) == hook_cfg.combo_save)) {
        if (++combo_cnt_save == hook_cfg.combo_hold) {
            state_queue(STATE_OP_SAVE);
        }
    } else {
        combo_cnt_save = 0;
    }
    if (hook_cfg.combo_load && ((pad_buttons & hook_cfg.combo_load) == hook_cfg.combo_load)) {
        if (++combo_cnt_load == hook_cfg.combo_hold) {
            state_queue(STATE_OP_LOAD);
        }
    } else {
        combo_cnt_load = 0;
    }
    if (hook_cfg.combo_menu && ((pad_buttons & hook_cfg.combo_menu) == hook_cfg.combo_menu)) {
        if (++combo_cnt_menu == hook_cfg.combo_hold) {
            state_queue(STATE_OP_MENU);
        }
    } else {
        combo_cnt_menu = 0;
    }
    if (hook_cfg.combo_shot && ((pad_buttons & hook_cfg.combo_shot) == hook_cfg.combo_shot)) {
        if (++combo_cnt_shot == 1u) {
                shot_request();               /* 轻按即触发，不需要持续按住 */
        }
    } else {
        combo_cnt_shot = 0;
    }
}


/* ---- SD 持久化 ------------------------------------------------------------------
 * 每个存档槽都可以在 SD 卡上对应一个文件。菜单只需分配一次（8 MiB；首扇区包含“STFR”标记、ROM CRC 和槽号），
 * 并在每次启动时将文件的运行表（连续扇区范围）写入槽位最后 4 KiB，即镜像范围之外。保存到 SDRAM 后，状态会立即
 * 异步镜像到文件（游戏运行期间由 MCU 将 SDRAM 数据传输到 SD），顺序为：先将文件头所在扇区清零，再写镜像、其余头部，
 * 最后写回文件头。若中途断电，文件会被识别为空，而不会成为看似有效的损坏存档。若 SDRAM 槽位中没有有效状态，读档时
 * 会先从文件读入。只有先读取文件首扇区并确认其中是本程序的标记或当前 ROM 的存档后才会写入，因此错误的运行表不会
 * 改动卡上的其他数据。 */
#define SD_TABLE_OFF        0x007C7000u    /* STATE_SLOT_LEN - 0x1000：运行表旧位置（1.8 之前每个卡带槽各有一份） */
#define SD_RUNS_MAGIC       0x53445231u    /* “SDR1”，后接 n、总扇区数，以及 n 组 {扇区, 文件扇区, 数量} */
#define SD_RUNS_MAX         64u
#define SD_FILE_SECTORS     0x3E30u        /* 普通存档文件的扇区数：头部（16 KiB）+ 镜像（7.75 MiB）+ RSP 存储器（8 KiB） */
#define SD_MAGIC_FREE       0x53544652u    /* "STFR" */
#define SC64_CMD_SD_CARD_OP 0x69u          /* 'i' */
#define SC64_CMD_SD_SECTOR_SET 0x49u       /* 'I' */
#define SC64_CMD_SD_READ    0x73u          /* 's' */
#define SC64_CMD_SD_WRITE   0x53u          /* 'S' */
#define SD_OP_INIT          1u
#define SD_INIT_TIMEOUT_TICKS (46875u * 3000u)  /* 3 s */
#define SD_XFER_TIMEOUT_TICKS (46875u * 8000u)  /* 8 s */
#define SD_BRAM_SECTOR      (BRAM_BASE + 0x1000u)   /* 数据缓冲区中的扇区暂存位置 */
#define SD_BRAM_SECTOR_PI   0x1FFE1000u
#define ST_SD_FAIL          11u
_Static_assert(SD_TABLE_OFF == STATE_SLOT_LEN - 0x1000u, "运行表位于槽位最后 4 KiB");
_Static_assert(SD_FILE_SECTORS == (STATE_IMAGE_OFF + STATE_IMAGE_LEN + STATE_RSP_LEN) / 512u, "normal file size");
#define SD_TABLE_OFF_B      0x0080F000u    /* 借用模式：STATE_SLOT_LEN_B - 0x1000 */
#define SD_FILE_SECTORS_B   0x4030u        /* 借用模式存档文件的扇区数：头部（16 KiB）+ 镜像（8 MiB）+ RSP 存储器（8 KiB） */
_Static_assert(SD_TABLE_OFF_B == STATE_SLOT_LEN_B - 0x1000u, "运行表位于借用模式槽位最后 4 KiB");
_Static_assert(SD_FILE_SECTORS_B == (STATE_IMAGE_OFF + STATE_IMAGE_LEN_B + STATE_RSP_LEN) / 512u, "借用模式文件大小");
_Static_assert((STATE_ZERO_OFF + 512u) <= STATE_IMAGE_OFF, "零扇区必须位于头部区域");

struct sd_run {
    uint32_t sector;        /* 该连续区间在 SD 卡上的首扇区 */
    uint32_t file_sector;   /* 在文件中的扇区偏移 */
    uint32_t count;
};
static struct sd_run sd_runs[SD_RUNS_MAX] = {{0, 0, 0}};
static uint32_t sd_run_n = 0;
static uint32_t sd_total = 0;              /* 运行表覆盖的文件扇区数 */
#if SC64SS_CARD_DIRECT
static uint32_t cd_xfer(uint32_t fs, uint32_t ram, uint32_t n, uint32_t write);
static uint32_t cd_begin(uint32_t n, uint32_t scratch);
static uint32_t cd_write_header(void);
static uint32_t cd_index[1024] __attribute__((aligned(16)));
static uint32_t cd_shot_hdr[1024] __attribute__((aligned(16)));
static uint32_t cd_thumb_slot;
#endif
/* 镜像操作按顺序写入文件片段列表（每段对应槽位中的一个连续范围）。 */
struct sd_seg {
    uint32_t file_sector;
    uint32_t count;
    uint32_t src;           /* 该片段首扇区的卡带 PI 地址 */
};
static struct sd_seg sd_segs[4] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
static uint32_t sd_seg_n = 0, sd_seg_i = 0, sd_seg_off = 0;
/* 镜像分块并限速：一次写入 8 MiB 会独占卡带 SDRAM，依赖卡带流式读取的游戏（如《Turok 2》）会在整个写入期间卡顿。 */
#define SD_CHUNK_SECTORS 256u              /* 每条 SD 写入命令写入 128 KiB */
#define SD_GAP_TICKS     1u                /* 分块写入安排在连续的空闲 tick 中 */
static uint32_t sd_chunk_len = 0, sd_gap = 0, sd_inflight = 0;
/* libdragon 游戏可能自行操作卡带命令寄存器（例如构建版本通过 USB 输出日志）。若一帧发出写入命令、下一帧才读取结果，
 * 游戏可能在此期间覆盖命令参数：卡带固件处理到该命令时才读取两个参数字，而游戏下一条日志可能已写入自己的参数。曾因此
 * 将日志头误当成扇区数量，导致写入命令报参数错误（所有启用日志的构建版本都能复现）。对此类 ROM，在同一 tick 内完成
 * 每个分块的写入，并缩小分块，以缩短每 tick 的停顿时间。 */
static uint32_t sd_sync = 0;                 /* 0 尚未确定，1 异步发出并收集结果（零售版），2 在同一 tick 内完成 */
static uint32_t sd_sync_mode(void) {
    if (sd_sync == 0) sd_sync = rom_is_libdragon() ? 2u : 1u;
    return sd_sync == 2u;
}
static void sd_chunk_done(void);
static void sd_fail(void);
static uint32_t sd_state = 0;         /* 0 空闲，1 正在镜像写入，2 上次操作失败 */
static uint32_t sd_slot = 0;          /* 正在镜像的槽位（卡带 PI 地址） */
static uint32_t sd_inited = 0;
static uint32_t sd_last_error = 0;    /* 失败命令的 DATA0 << 16 | DATA1，或本地错误码 */
static uint32_t sd_writes_done = 0;
static uint32_t sd_reads_done = 0;
static uint32_t sd_pending_slot = 0;  /* 排在记忆卡镜像之后等待写入的存档槽 */

/* 类似 sc64_command，但使用独立超时时间并捕获错误参数。 */
/* 游戏可能自行访问卡带（启用 USB 日志的 libdragon 构建会共用这些寄存器）：其命令可能正在执行、参数已写入，或结果尚未读取。
 * 等待游戏命令完成；执行完我们的命令后，再恢复游戏保存的两个参数字。 */
static uint32_t sc64_command_long_raw(uint32_t id, uint32_t arg0, uint32_t arg1, uint32_t timeout);
static uint32_t sc64_foreign_wait(uint32_t timeout) {
    uint32_t sr, start = c0_count();
    for (;;) {
        if (!pio_read(SC64_SR_CMD, &sr)) return 0;
        if (!(sr & SC64_SR_CPU_BUSY)) return 1u;
        if ((c0_count() - start) > timeout) return 0;
    }
}

static uint32_t sc64_command_long(uint32_t id, uint32_t arg0, uint32_t arg1, uint32_t timeout) {
    uint32_t sr, start, d0 = 0, d1 = 0, g0 = 0, g1 = 0;
    if (!sc64_foreign_wait(timeout)) {
        sd_last_error = 0xFFFE0000u | id;
        return 0;
    }
    pio_read(SC64_DATA0, &g0);
    pio_read(SC64_DATA1, &g1);
    uint32_t r = sc64_command_long_raw(id, arg0, arg1, timeout);
    pio_write(SC64_DATA0, g0);
    pio_write(SC64_DATA1, g1);
    (void) sr; (void) start; (void) d0; (void) d1;
    return r;
}

static uint32_t sc64_command_long_raw(uint32_t id, uint32_t arg0, uint32_t arg1, uint32_t timeout) {
    uint32_t sr, start, d0 = 0, d1 = 0;
    if (!pio_write(SC64_DATA0, arg0)) return 0;
    if (!pio_write(SC64_DATA1, arg1)) return 0;
    if (!pio_write(SC64_SR_CMD, id & 0xFFu)) return 0;
    start = c0_count();
    for (;;) {
        if (!pio_read(SC64_SR_CMD, &sr)) return 0;
        if (!(sr & SC64_SR_CPU_BUSY)) break;
        vi_frz_service();
        if ((c0_count() - start) > timeout) {
            sd_last_error = 0xFFFF0000u | id;
            return 0;
        }
    }
    if (sr & SC64_SR_CMD_ERROR) {
        pio_read(SC64_DATA0, &d0);
        pio_read(SC64_DATA1, &d1);
        sd_last_error = (d0 << 16) | (d1 & 0xFFFFu);
        return 0;
    }
    return 1;
}

/* 发出命令后立即返回；由 sd_service() 收集结果。 */
static uint32_t sc64_command_issue(uint32_t id, uint32_t arg0, uint32_t arg1) {
    if (!sc64_foreign_wait(CMD_TIMEOUT_TICKS)) return 0;
    if (!pio_write(SC64_DATA0, arg0)) return 0;
    if (!pio_write(SC64_DATA1, arg1)) return 0;
    if (!pio_write(SC64_SR_CMD, id & 0xFFu)) return 0;
    return 1;
}

static uint32_t sd_slot_index(uint32_t slot_base) {
    for (uint32_t i = 0; i < hook_cfg.slots_n; i++) {
        if (hook_cfg.slots[i] == slot_base) return i;
    }
    return CFG_SLOTS_MAX;
}

static uint32_t sd_ensure_init(void) {
    if (sd_inited) return 1;
    if (!ensure_unlocked()) return 0;
    if (!sc64_command_long(SC64_CMD_SD_CARD_OP, 0, SD_OP_INIT, SD_INIT_TIMEOUT_TICKS)) return 0;
    sd_inited = 1;
    return 1;
}

/* 读取菜单写入的文件运行表（通过 PIO 读取）：各连续区间必须按顺序从文件扇区 0 起无缝覆盖文件。 */
static uint32_t sd_load_runs_at(uint32_t table_pi) {
    uint32_t table = table_pi | 0xA0000000u;
    uint32_t magic = 0, n = 0, total = 0, next = 0;
    sd_run_n = 0;
    sd_total = 0;
    if (!pio_read(table, &magic) || (magic != SD_RUNS_MAGIC) || !pio_read(table + 4u, &n) || !pio_read(table + 8u, &total)) {
        sd_last_error = 0xEEEE0000u;
        return 0;
    }
    if ((n == 0) || (n > SD_RUNS_MAX) || (total == 0)) {
        sd_last_error = 0xEEEF0000u | (n & 0xFFFFu);
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint32_t s = 0, f = 0, c = 0;
        if (!pio_read(table + 12u + 12u * i, &s) || !pio_read(table + 16u + 12u * i, &f) || !pio_read(table + 20u + 12u * i, &c)) {
            sd_last_error = 0xEEED0000u | (i & 0xFFFFu);
            return 0;
        }
        if ((s == 0) || (c == 0) || (f != next)) {
            sd_last_error = 0xEEEC0000u | (i & 0xFFFFu);
            return 0;
        }
        sd_runs[i].sector = s;
        sd_runs[i].file_sector = f;
        sd_runs[i].count = c;
        next = f + c;
    }
    sd_run_n = n;
    sd_total = (next < total) ? next : total;
    return n;
}


/* 返回包含指定文件扇区的连续区间；未找到则返回 SD_RUNS_MAX。 */
static uint32_t sd_run_of(uint32_t file_sector) {
    for (uint32_t r = 0; r < sd_run_n; r++) {
        if ((file_sector >= sd_runs[r].file_sector) && (file_sector < sd_runs[r].file_sector + sd_runs[r].count)) {
            return r;
        }
    }
    return SD_RUNS_MAX;
}

static uint32_t sd_file_sector(uint32_t file_sector) {
    uint32_t r = sd_run_of(file_sector);
    return (r < SD_RUNS_MAX) ? (sd_runs[r].sector + (file_sector - sd_runs[r].file_sector)) : 0;
}

/* 将文件首扇区（头部）读入 BRAM 扇区暂存区。 */
static uint32_t sd_read_header_sector(void) {
    uint32_t sec = sd_file_sector(0);
    if (sec == 0) return 0;
    if (!sc64_command_long(SC64_CMD_SD_SECTOR_SET, sec, 0, CMD_TIMEOUT_TICKS)) return 0;
    if (!sc64_command_long(SC64_CMD_SD_READ, SD_BRAM_SECTOR_PI, 1u, SD_XFER_TIMEOUT_TICKS)) return 0;
    return 1;
}

/* 文件首扇区必须包含属于当前 ROM 和存储卡槽的新文件标记，或当前 ROM 的存档。 */
static uint32_t sd_verify_card(uint32_t n) {
    uint32_t w0 = 0, w1 = 0, w2 = 0, w3 = 0, crc1 = 0, crc2 = 0;
    if (!sd_read_header_sector()) return 0;
    pio_read(SD_BRAM_SECTOR + 0x0, &w0);
    pio_read(0xB0000010u, &crc1);
    pio_read(0xB0000014u, &crc2);
    if (w0 == STATE_MAGIC) {
        pio_read(SD_BRAM_SECTOR + 0x14, &w1);
        pio_read(SD_BRAM_SECTOR + 0x18, &w2);
        if ((w1 == crc1) && (w2 == crc2)) return 1;
    } else if (w0 == SD_MAGIC_FREE) {
        pio_read(SD_BRAM_SECTOR + 0x4, &w1);
        pio_read(SD_BRAM_SECTOR + 0x8, &w2);
        pio_read(SD_BRAM_SECTOR + 0xC, &w3);
        if ((w1 == crc1) && (w2 == crc2) && (w3 == n)) return 1;
    }
    sd_last_error = 0xDDDD0000u | (w0 >> 16);
    return 0;
}

/* 执行一次 SD_WRITE：写入当前片段的下一个分块，不能跨越连续区间边界。 */
static void sd_issue_chunk(void) {
    struct sd_seg *g = &sd_segs[sd_seg_i];
    uint32_t fs = g->file_sector + sd_seg_off;
    uint32_t r = sd_run_of(fs);
    if (r >= SD_RUNS_MAX) {
        sd_last_error = 0xEEEB0000u | (fs & 0xFFFFu);
        sd_state = 2;
        return;
    }
    uint32_t left = g->count - sd_seg_off;
    uint32_t run_left = sd_runs[r].file_sector + sd_runs[r].count - fs;
    sd_chunk_len = left;
    if (sd_chunk_len > run_left) sd_chunk_len = run_left;
    uint32_t sync = sd_sync_mode();
    uint32_t max = sync ? (SD_CHUNK_SECTORS / 2u) : SD_CHUNK_SECTORS;
    if (sd_chunk_len > max) sd_chunk_len = max;
    if (!sc64_command_long(SC64_CMD_SD_SECTOR_SET, sd_runs[r].sector + (fs - sd_runs[r].file_sector), 0, CMD_TIMEOUT_TICKS)) {
        sd_state = 2;
        return;
    }
    if (sync) {
        if (!sc64_command_long(SC64_CMD_SD_WRITE, g->src + sd_seg_off * 512u, sd_chunk_len, SD_XFER_TIMEOUT_TICKS)) {
            sd_fail();
            return;
        }
        sd_chunk_done();
        return;
    }
    if (!sc64_command_issue(SC64_CMD_SD_WRITE, g->src + sd_seg_off * 512u, sd_chunk_len)) {
        sd_state = 2;
        return;
    }
    sd_inflight = 1;
}

/* 将卡带槽中的存档镜像到存储卡槽 n 对应的文件（存档后或收到请求时）；head_only 为真时仅写入头部扇区（恢复标记）。 */
#if !SC64SS_CARD_DIRECT
static uint32_t sd_write_card2(uint32_t n, uint32_t base, uint32_t head_only) {
    uint32_t image_off = 0, image_len = 0, map = card_map_pi(n);
    if (!map) return 0;                                   /* 此存储卡槽没有对应文件 */
    if (sd_state == 1) return 0;
    crumb(4u, base, n);
    if (!sd_ensure_init()) {
        crumb(13u, 5u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    if (!sd_load_runs_at(map)) {
        crumb(13u, 6u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    /* 根据槽位头部确定存档数据的长度 */
    uint32_t hb = base | 0xA0000000u;
    if (!pio_read(hb + 0x0Cu, &image_len) || !pio_read(hb + 0x64u, &image_off) ||
        (image_off < STATE_HDR_LEN) || (image_off & 511u) || (image_len == 0)) {
        sd_last_error = 0xCCCC0000u;
        crumb(13u, 14u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    uint32_t head = image_off / 512u, isect = (image_len + 511u) / 512u;
    /* v10 起，状态会将 RSP 存储器（STATE_RSP_LEN）保存在镜像之后；文件空间足够时也一并写入存储卡
     *（本版本创建的所有文件都足够）。此前镜像只写到游戏镜像结束，因此断电后读档会错误地使用卡带内存中残留的 RSP 数据。 */
    if ((head + isect + STATE_RSP_LEN / 512u) <= sd_total) isect += STATE_RSP_LEN / 512u;
    if ((head + isect) > sd_total) {
        sd_last_error = 0xCCCD0000u | ((head + isect) & 0xFFFFu);   /* 文件空间不足，无法保存此状态 */
        crumb(13u, 15u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    if (!sd_verify_card(n)) {
        crumb(13u, 7u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    if (head_only) {
        /* 用槽位头部扇区覆盖文件头部，其余文件内容保持不变 */
        sd_segs[0].file_sector = 0; sd_segs[0].count = STATE_HDR_LEN / 512u; sd_segs[0].src = base;
        sd_seg_n = 1;
    } else {
        /* 先用零扇区覆盖文件头部，再写入镜像、头部其余部分，最后写回完整头部 */
        sd_segs[0].file_sector = 0;    sd_segs[0].count = 1;        sd_segs[0].src = base + STATE_ZERO_OFF;
        sd_segs[1].file_sector = head; sd_segs[1].count = isect;    sd_segs[1].src = base + image_off;
        sd_segs[2].file_sector = 1;    sd_segs[2].count = head - 1; sd_segs[2].src = base + 512u;
        sd_segs[3].file_sector = 0;    sd_segs[3].count = 1;        sd_segs[3].src = base;
        sd_seg_n = 4;
    }
    sd_pending_slot = 0;
    sd_seg_i = 0;
    sd_seg_off = 0;
    sd_slot = base;
    sd_inflight = 0;
    sd_gap = 0;
    sd_state = 1;
    sd_issue_chunk();
    crumb(8u, sd_state, isect);
    return (sd_state == 1) ? 1u : 0u;
}

#else
/* 卡带直连模式：存档时已直接写入文件；设置恢复标记时只需重写头部扇区。 */
static uint32_t sd_write_card2(uint32_t n, uint32_t base, uint32_t head_only) {
    (void) base;
    if (!head_only) return 1u;
    if (!cd_begin(n, 0)) return 0;
    return cd_write_header();
}
#endif

/* 根据卡带地址查找其中映射的存储卡槽（开发邮箱请求，或等待记忆卡镜像完成的存档）。 */
static uint32_t CD_UNUSED sd_write_begin(uint32_t slot_base) {
    uint32_t n = card_of_base(slot_base);
    return (n == SLX_NONE) ? 0 : sd_write_card2(n, slot_base, 0);
}

/* 截图文件首扇区必须包含属于当前 ROM 和索引的新文件标记：该标记由菜单分配文件时写入，之后不会被覆盖。 */
static uint32_t sd_verify_shot(void) {
    uint32_t w0 = 0, w1 = 0, w2 = 0, crc1 = 0, crc2 = 0;
    if (!sd_read_header_sector()) return 0;
    pio_read(SD_BRAM_SECTOR + 0x0, &w0);
    pio_read(SD_BRAM_SECTOR + 0x4, &w1);
    pio_read(SD_BRAM_SECTOR + 0x8, &w2);
    pio_read(0xB0000010u, &crc1);
    pio_read(0xB0000014u, &crc2);
    if ((w0 == SD_MAGIC_SHOT) && (w1 == crc1) && (w2 == crc2)) return 1;
    sd_last_error = 0xDDDC0000u | (w0 >> 16);
    return 0;
}

/* 检查截图文件是否还有空间保存一帧（按最大 PNG 大小计算）。 */
static uint32_t shot_room(void) {
    return hook_cfg.shot_sectors && (hook_cfg.shot_count < SHOT_ENTRIES_MAX) &&
           ((hook_cfg.shot_fill + FRAME_STASH_LEN / 512u) <= hook_cfg.shot_sectors);
}

/* 将截图追加到截图文件：先将暂存区中长度为 len 的 PNG 写入当前空闲位置，再写入更新后的头部块（截图数量和条目）。
 * 先更新卡带上的头部副本；若头部写入前失败，文件中的截图数量仍保持原值。若存档镜像正在进行，则等待其完成后再写入
 *（在此之前不会复用画面暂存区）。 */
#if SC64SS_CARD_DIRECT
/* 卡带直连模式：PNG 已由 shot_capture 直接写入文件空闲位置；接下来更新头部块中的条目、截图数量和空闲位置，
 * 并写入文件起始扇区，扇区 0 最后写入。 */
static void shot_write_failed(void);
static uint32_t sd_write_begin_shot(uint32_t len) {
    uint32_t sectors = (len + 511u) / 512u, i = hook_cfg.shot_count;
    if (!hook_cfg.shot_sectors || !len || (i >= SHOT_ENTRIES_MAX) ||
        ((hook_cfg.shot_fill + sectors) > hook_cfg.shot_sectors)) return 0;
    shot_fill0 = hook_cfg.shot_fill;
    shot_count0 = i;
    cd_shot_hdr[8u + 2u * i] = hook_cfg.shot_fill;
    cd_shot_hdr[9u + 2u * i] = len;
    cd_shot_hdr[3] = i + 1u;
    cd_shot_hdr[5] = hook_cfg.shot_fill + sectors;
    dcache_writeback_all();
    if (!cd_xfer(1u, (uint32_t)(uintptr_t)cd_shot_hdr + 512u, SHOT_HDR_SECTORS - 1u, 1u) ||
        !cd_xfer(0, (uint32_t)(uintptr_t)cd_shot_hdr, 1u, 1u)) {
        shot_write_failed();
        return 0;
    }
    hook_cfg.shot_fill += sectors;
    hook_cfg.shot_count = i + 1u;
    sd_writes_done++;
    return 1u;
}

static void shot_write_failed(void) {
    cd_shot_hdr[3] = shot_count0;
    cd_shot_hdr[5] = shot_fill0;
    hook_cfg.shot_fill = shot_fill0;
    hook_cfg.shot_count = shot_count0;
}
#else
static uint32_t sd_write_begin_shot(uint32_t len) {
    uint32_t sectors = (len + 511u) / 512u;
    if (!hook_cfg.shot_sectors || !len || (hook_cfg.shot_count >= SHOT_ENTRIES_MAX) ||
        ((hook_cfg.shot_fill + sectors) > hook_cfg.shot_sectors)) return 0;
    if (sd_state == 1u) {
        sd_shot_pending = 1u;
        sd_shot_len = len;
        return 1u;
    }
    crumb(0x68u, hook_cfg.shot_fill, len);
    if (!sd_ensure_init() || !sd_load_runs_at(SHOT_TABLE_PI)) {
        crumb(13u, 16u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    if ((hook_cfg.shot_fill + sectors) > sd_total) {
        sd_last_error = 0xCCCE0000u | (sectors & 0xFFFFu);
        crumb(13u, 17u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    if (!sd_verify_shot()) {
        crumb(13u, 18u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    uint32_t i = hook_cfg.shot_count, hdr = 0xA0000000u | SHOT_HDR_PI;
    shot_fill0 = hook_cfg.shot_fill;
    shot_count0 = i;
    if (!rom_write_set(1u)) return 0;
    pio_write(hdr + 32u + 8u * i, hook_cfg.shot_fill);
    pio_write(hdr + 36u + 8u * i, len);
    pio_write(hdr + 12u, i + 1u);
    pio_write(hdr + 20u, hook_cfg.shot_fill + sectors);
    rom_write_set(0);
    sd_segs[0].file_sector = hook_cfg.shot_fill; sd_segs[0].count = sectors; sd_segs[0].src = FRAME_STASH_PI;
    sd_segs[1].file_sector = 0; sd_segs[1].count = SHOT_HDR_SECTORS; sd_segs[1].src = SHOT_HDR_PI;
    hook_cfg.shot_fill += sectors;
    hook_cfg.shot_count = i + 1u;
    sd_seg_n = 2;
    sd_seg_i = 0;
    sd_seg_off = 0;
    sd_slot = 0;
    sd_inflight = 0;
    sd_gap = 0;
    sd_kind = 1u;
    sd_state = 1;
    sd_issue_chunk();
    return (sd_state == 1) ? 1u : 0u;
}

/* 截图写入失败：文件头部仍保留写入前的截图数量。 */
static void shot_write_failed(void) {
    hook_cfg.shot_fill = shot_fill0;
    hook_cfg.shot_count = shot_count0;
    if (rom_write_set(1u)) {
        pio_write((0xA0000000u | SHOT_HDR_PI) + 12u, shot_count0);
        pio_write((0xA0000000u | SHOT_HDR_PI) + 20u, shot_fill0);
        rom_write_set(0);
    }
}
#endif


/* 每个 VI tick 收集正在执行的写入结果，并开始写入下一个分块。 */
static uint32_t sd_retry = 0;          /* 读取到错误结果后重新发出的分块次数 */

/* 写入最终失败：停止镜像，排队等待的截图也会丢失。 */
static void sd_fail(void) {
    sd_state = 2;
    sd_inflight = 0;
    if (sd_kind == 1u) {
        shot_write_failed();
        feedback_show("截图丢失");
    }
    sd_kind = 0;
    sd_shot_pending = 0;
}

/* 一个分块写入完成：下一个 tick 继续写入；全部完成后启动排队等待的镜像操作。 */
static void sd_chunk_done(void) {
    sd_inflight = 0;
    sd_retry = 0;
    sd_seg_off += sd_chunk_len;
    while ((sd_seg_i < sd_seg_n) && (sd_seg_off >= sd_segs[sd_seg_i].count)) {
        sd_seg_i++;
        sd_seg_off = 0;
    }
    if (sd_seg_i >= sd_seg_n) {
        sd_state = 0;
        sd_kind = 0;
        sd_writes_done++;
        crumb(12u, sd_writes_done, 0);
        rom_write_set(0);             /* 防止冻结结束时的“关闭写入”命令丢失 */
        if (sd_shot_pending) {        /* 有截图在此操作后等待写入（画面仍保存在暂存区） */
            sd_shot_pending = 0;
            sd_write_begin_shot(sd_shot_len);
            return;
        }
        if (sd_pending_slot) {        /* 有存档镜像在此操作后等待写入 */
            uint32_t slot = sd_pending_slot;
            sd_pending_slot = 0;
            sd_write_begin(slot);
        }
        return;
    }
    sd_gap = 0;
}
static void sd_service(void) {
    uint32_t sr, d0 = 0, d1 = 0;
    if (sd_state != 1) return;
    if (sd_inflight) {
        if (!pio_read(SC64_SR_CMD, &sr)) return;
        if (sr & SC64_SR_CPU_BUSY) return;
        if (sr & SC64_SR_CMD_ERROR) {
            pio_read(SC64_DATA0, &d0);
            pio_read(SC64_DATA1, &d1);
            sd_last_error = (d0 << 16) | (d1 & 0xFFFFu);
            if (++sd_retry <= 3u) {
                sd_inflight = 0;          /* 重试同一分块：读到的错误可能属于游戏自己的命令（启用了 USB 日志的构建版本） */
                sd_gap = 0;
                return;
            }
            sd_fail();
            return;
        }
        sd_chunk_done();
        return;
    }
    if (++sd_gap < SD_GAP_TICKS) return;        /* 给游戏留出从卡带读取数据的时间 */
    sd_issue_chunk();
}

/* 将已加载运行表的文件扇区 [from, to) 读取到卡带内存 base 地址处。 */
static uint32_t sd_read_range(uint32_t base, uint32_t from, uint32_t to) {
    for (uint32_t r = 0; r < sd_run_n; r++) {
        uint32_t f0 = sd_runs[r].file_sector, f1 = f0 + sd_runs[r].count;
        if (f1 <= from) continue;
        if (f0 >= to) break;
        uint32_t a = (f0 > from) ? f0 : from, b = (f1 < to) ? f1 : to;
        if (!sc64_command_long(SC64_CMD_SD_SECTOR_SET, sd_runs[r].sector + (a - f0), 0, CMD_TIMEOUT_TICKS) ||
            !sc64_command_long(SC64_CMD_SD_READ, base + a * 512u, b - a, SD_XFER_TIMEOUT_TICKS)) {
            return 0;
        }
    }
    return 1;
}

/* 将存储卡槽 n 对应的文件读入卡带槽 base（同步执行，期间游戏被冻结）：先读扇区 1 及之后的数据，最后读头部扇区，
 * 这样若读取中断，部分镜像不会带有有效头部。若文件中没有当前 ROM 的存档则返回 0。 */
static uint32_t CD_UNUSED sd_read_card(uint32_t n, uint32_t base) {
    uint32_t w0 = 0, ver = 0, image_len = 0, image_off = 0, h1 = 0, h2 = 0, crc1 = 0, crc2 = 0, map = card_map_pi(n);
    if (!map || (sd_state == 1u)) return 0;
    crumb(9u, base, n);
    if (!sd_ensure_init() || !sd_load_runs_at(map) || !sd_read_header_sector()) {
        crumb(13u, 9u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    /* 头部扇区用于识别存档并确定其长度。应按槽位容量 STATE_IMAGE_LEN_B 检查，而非按当前布局的镜像容量检查：
     * 卡带布局创建的全 RAM 存档也必须能由常驻 hook 读取；常驻 hook 会将加载长度限制为 7.75 MiB（hdr_status 也相同）。
     * 若按 image_len_max() 检查则会拒绝该文件，导致恢复启动或断电后读档时报告“无存档”。 */
    pio_read(SD_BRAM_SECTOR + 0x00, &w0);
    pio_read(SD_BRAM_SECTOR + 0x04, &ver);
    pio_read(SD_BRAM_SECTOR + 0x0C, &image_len);
    pio_read(SD_BRAM_SECTOR + 0x14, &h1);
    pio_read(SD_BRAM_SECTOR + 0x18, &h2);
    pio_read(SD_BRAM_SECTOR + 0x64, &image_off);
    pio_read(0xB0000010u, &crc1);
    pio_read(0xB0000014u, &crc2);
    if ((w0 != STATE_MAGIC) || (ver < 2u) || (h1 != crc1) || (h2 != crc2) ||
        (image_off < STATE_HDR_LEN) || (image_off & 511u) || (image_len == 0) || (image_len > STATE_IMAGE_LEN_B) ||
        ((image_off + image_len) > (slot_len_cur() - 0x1000u))) {
        sd_last_error = 0xDDDE0000u | (w0 >> 16);
        return 0;
    }
    uint32_t total = (image_off + image_len + 511u) / 512u;
    if ((total + STATE_RSP_LEN / 512u) <= sd_total) total += STATE_RSP_LEN / 512u;   /* 镜像之后保存的 RSP 存储器 */
    if (total > sd_total) {
        sd_last_error = 0xCCCE0000u | (total & 0xFFFFu);
        return 0;
    }
    if (!sd_read_range(base, 1u, total) || !sd_read_range(base, 0, 1u)) {
        sd_state = 2;
        return 0;
    }
    sd_reads_done++;
    crumb(10u, sd_reads_done, 0);
    return 1;
}

/* 根据卡带地址读取对应存档（开发邮箱请求或读档备用路径）。 */
static uint32_t CD_UNUSED sd_read_slot(uint32_t slot_base) {
    uint32_t n = card_of_base(slot_base);
    return (n == SLX_NONE) ? 0 : sd_read_card(n, slot_base);
}

/* 将文件头部（头信息和缩略图）读入面板使用的暂存区。 */
#if SC64SS_CARD_DIRECT
static uint32_t sd_read_head(uint32_t n) {    /* 卡带直连模式：面板的 thumb_draw 会直接读取文件 */
    if (!cd_begin(n, 0)) return 0;
    cd_thumb_slot = n;
    return 1u;
}
#else
static uint32_t sd_read_head(uint32_t n) {
    uint32_t map = card_map_pi(n);
    if (!map || (sd_state == 1u) || !sd_ensure_init() || !sd_load_runs_at(map)) return 0;
    return sd_read_range(SLOT_SCRATCH_PI, 0, STATE_IMAGE_OFF / 512u);
}
#endif


/* ---- 存储卡槽 -------------------------------------------------------------------
 * 启动时由菜单写入索引（SLOT_INDEX_PI）和映射表（SLOT_MAPS_PI）。hook 会维护索引：存档时填充条目，删除时清除条目；
 * 卡带表则记录每个卡带槽当前缓存的存储卡槽，按最近最少使用策略优先淘汰。每次写入都会在前后开启和关闭卡带写入权限。 */
#if SC64SS_CARD_DIRECT
/* 卡带直连模式：索引是菜单在 RAM 中创建的副本（cd_tables_init）；文件是权威数据，菜单每次启动时都会据此重建索引。 */
static uint32_t slx_rd(uint32_t off, uint32_t *v) {
    if (off >= sizeof(cd_index)) return 0;
    *v = cd_index[off / 4u];
    return 1u;
}
static uint32_t slx_wr(uint32_t off, uint32_t v) {
    if (off >= sizeof(cd_index)) return 0;
    cd_index[off / 4u] = v;
    return 1u;
}
#else
static uint32_t slx_rd(uint32_t off, uint32_t *v) {
    return pio_read(0xA0000000u | (SLOT_INDEX_PI + off), v);
}
static uint32_t slx_wr(uint32_t off, uint32_t v) {
    return pio_write(0xA0000000u | (SLOT_INDEX_PI + off), v);
}
#endif

/* 索引记录的存储卡槽数量（0 表示没有索引）。 */
static uint32_t card_count(void) {
    uint32_t magic = 0, n = 0;
    if (!slx_rd(0, &magic) || (magic != SLX_MAGIC) || !slx_rd(4u, &n)) return 0;
    if (n > CARD_SLOTS_MAX) n = CARD_SLOTS_MAX;
    return (n < hook_cfg.card_n) ? n : hook_cfg.card_n;
}

/* 存储卡槽条目：状态（0 表示空；位 8..15 为其所在卡带槽编号 + 1）、日期和时间。 */
static uint32_t card_info(uint32_t n, uint32_t *state, uint32_t *date, uint32_t *time) {
    uint32_t off = SLX_CARD + 12u * n;
    *state = 0;
    if (date) *date = 0;
    if (time) *time = 0;
    if (n >= card_count()) return 0;
    if (!slx_rd(off, state)) return 0;
    if (date) slx_rd(off + 4u, date);
    if (time) slx_rd(off + 8u, time);
    return 1;
}

/* 存储卡槽扇区映射表的卡带地址（0 表示无）；卡带直连模式下映射表位于闪存。 */
#if SC64SS_CARD_DIRECT
#define MAPS_PI_CUR CD_MAPS_PI
#else
#define MAPS_PI_CUR SLOT_MAPS_PI
#endif
static uint32_t card_map_pi(uint32_t n) {
    uint32_t magic = 0, m = 0, off = 0;
    if (!pio_read(0xA0000000u | MAPS_PI_CUR, &magic) || (magic != SLM_MAGIC) ||
        !pio_read(0xA0000000u | (MAPS_PI_CUR + 4u), &m) || (n >= m) ||
        !pio_read(0xA0000000u | (MAPS_PI_CUR + 8u + 4u * n), &off) || (off == 0) || (off >= SLOT_MAPS_LEN)) {
        return 0;
    }
    return MAPS_PI_CUR + off;
}

/* 查询卡带槽缓存的存储卡槽（SLX_NONE 表示空闲）。 */
static uint32_t cart_card(uint32_t p) {
    uint32_t v = 0;
    if ((p >= hook_cfg.slots_n) || !slx_rd(SLX_CART + 8u * p, &v) || (v == 0)) return SLX_NONE;
    return v - 1u;
}

/* 查询卡带地址对应的存储卡槽：优先返回其中缓存的槽位，否则返回卡带槽编号（开发邮箱请求和等待中的镜像操作使用卡带地址）。 */
static uint32_t card_of_base(uint32_t base) {
    uint32_t p = sd_slot_index(base);
    if (p >= CFG_SLOTS_MAX) return SLX_NONE;
    uint32_t n = cart_card(p);
    return (n != SLX_NONE) ? n : p;
}

/* 写入索引前需开放卡带写入权限；完成后恢复调用方原有设置。 */
static uint32_t slx_wren(void) {
    uint32_t was = rom_write_enabled;
    if (!rom_write_set(1u)) return 0xFFu;
    return was;
}
static void slx_wrdone(uint32_t was) {
    if ((was != 0xFFu) && !was) rom_write_set(0);
}

/* 存档到存储卡槽 n 后更新索引：从头部获取条目信息并保留卡带槽编号；位 16 表示镜像为常驻布局的 7.75 MiB
 *（即存档时启用了慢动作）。 */
static void card_set(uint32_t n, uint32_t flags, uint32_t date, uint32_t time, uint32_t image_len) {
    uint32_t st = 0, off = SLX_CARD + 12u * n;
    if (n >= card_count()) return;
    slx_rd(off, &st);
    uint32_t was = slx_wren();
    if (was == 0xFFu) return;
    slx_wr(off, (st & 0xFF00u) | (flags & 0xFFu) | ((image_len < STATE_IMAGE_LEN_B) ? SLX_RESIDENT : 0u));
    slx_wr(off + 4u, date);
    slx_wr(off + 8u, time);
    slx_wrdone(was);
}

/* 为存储卡槽 n 分配卡带槽：优先使用当前缓存它的槽，其次空闲槽，最后选择未参与镜像且最久未使用的槽；`prefer` 指定优先槽
 *（0xFF 表示任意）。被淘汰的存储卡槽会解除与卡带槽的关联，并先清零卡带槽头部标记；这样保存或读取中途失败时，部分镜像上
 * 不会留有其他存档的有效头部。`read` 为真时同时从文件读入数据。无可用槽时返回 0。 */
#if SC64SS_CARD_DIRECT
/* 卡带直连模式无需绑定卡带槽：存储卡槽必须存在（读档时还必须有存档），数据主体通过 st_card 流式传输。
 * 使用令牌代替卡带地址。 */
static uint32_t card_bind(uint32_t n, uint32_t read, uint32_t prefer) {
    uint32_t st = 0;
    (void) prefer;
    if (!card_info(n, &st, 0, 0)) return 0;
    if (read && !(st & 0xFFu)) return 0;
    if (!card_map_pi(n)) return 0;
    return CD_TOKEN;
}
#else
static uint32_t card_bind(uint32_t n, uint32_t read, uint32_t prefer) {
    uint32_t st = 0, lru = 0, k = hook_cfg.slots_n, p = CFG_SLOTS_MAX, best = SLX_NONE;
    if (!card_info(n, &st, 0, 0)) return 0;
    if (k > CFG_SLOTS_MAX) k = CFG_SLOTS_MAX;
    slx_rd(SLX_LRU, &lru);
    lru++;
        if (st & 0xFF00u) {                                   /* 已缓存在卡带中 */
        p = ((st >> 8) & 0xFFu) - 1u;
        if ((p < k) && hook_cfg.slots[p]) {
            uint32_t was = slx_wren();
            if (was != 0xFFu) {
                slx_wr(SLX_LRU, lru);
                slx_wr(SLX_CART + 8u * p + 4u, lru);
                slx_wrdone(was);
            }
            return hook_cfg.slots[p];
        }
        p = CFG_SLOTS_MAX;
    }
    if ((prefer < k) && hook_cfg.slots[prefer]) {
        p = prefer;
    } else {
        for (uint32_t i = 0; i < k; i++) {
            uint32_t base = hook_cfg.slots[i], c = 0, stamp = 0;
            if (!base) continue;
            if (((sd_state == 1u) && (sd_slot == base)) || (sd_pending_slot == base)) continue;   /* 正在镜像此槽位 */
            slx_rd(SLX_CART + 8u * i, &c);
            if (c == 0) {                                 /* 空闲 */
                p = i;
                break;
            }
            slx_rd(SLX_CART + 8u * i + 4u, &stamp);
            if ((best == SLX_NONE) || (stamp < best)) {
                best = stamp;
                p = i;
            }
        }
    }
    if (p >= k) return 0;
    uint32_t base = hook_cfg.slots[p], old = cart_card(p);
    uint32_t was = slx_wren();
    if (was == 0xFFu) return 0;
    if ((old != SLX_NONE) && (old != n)) {                /* 被淘汰的存储卡槽解除卡带槽关联 */
        uint32_t ost = 0;
        slx_rd(SLX_CARD + 12u * old, &ost);
        slx_wr(SLX_CARD + 12u * old, ost & 0xFFu);
    }
    pio_write(0xA0000000u | (base + STATE_HDR_OFF), 0);   /* 清除旧头部，防止部分写入伪装成其他存档 */
    slx_wr(SLX_CART + 8u * p, n + 1u);
    slx_wr(SLX_CART + 8u * p + 4u, lru);
    slx_wr(SLX_LRU, lru);
    slx_wr(SLX_CARD + 12u * n, (st & 0xFFu) | ((p + 1u) << 8));
    slx_wrdone(was);
    crumb(19u, n, p);
    if (read && !sd_read_card(n, base)) {
        was = slx_wren();
        if (was != 0xFFu) {
            slx_wr(SLX_CART + 8u * p, 0);
            slx_wr(SLX_CARD + 12u * n, st & 0xFFu);
            slx_wrdone(was);
        }
        return 0;
    }
    return base;
}
#endif

/* 删除存储卡槽 n：在游戏冻结期间将新文件标记写到文件首扇区，清除索引条目并释放对应卡带槽。 */
#if SC64SS_CARD_DIRECT
/* 卡带直连模式：通过数据窗口将新文件标记写到文件首扇区，并清除 RAM 中的索引条目。 */
static uint32_t card_delete(uint32_t n) {
    uint32_t st = 0, crc1 = 0, crc2 = 0;
    if (!card_info(n, &st, 0, 0) || !cd_begin(n, 0)) return 0;
    pio_read(0xB0000010u, &crc1);
    pio_read(0xB0000014u, &crc2);
    for (uint32_t i = 0; i < 128u; i++) bounce[i] = 0;
    bounce[0] = SD_MAGIC_FREE;
    bounce[1] = crc1;
    bounce[2] = crc2;
    bounce[3] = n;
    dcache_writeback_all();
    if (!cd_xfer(0, (uint32_t)(uintptr_t)bounce, 1u, 1u)) return 0;
    slx_wr(SLX_CARD + 12u * n, 0);
    slx_wr(SLX_CARD + 12u * n + 4u, 0);
    slx_wr(SLX_CARD + 12u * n + 8u, 0);
    crumb(20u, n, 0);
    return 1u;
}
#else
static uint32_t card_delete(uint32_t n) {
    uint32_t st = 0, crc1 = 0, crc2 = 0, map = card_map_pi(n);
    if (!map || (sd_state == 1u) || !card_info(n, &st, 0, 0)) return 0;
    if (!sd_ensure_init() || !sd_load_runs_at(map) || !sd_verify_card(n)) return 0;
    pio_read(0xB0000010u, &crc1);
    pio_read(0xB0000014u, &crc2);
    uint32_t was = slx_wren();
    if (was == 0xFFu) return 0;
    uint32_t s = 0xA0000000u | SLOT_SCRATCH_PI;
    for (uint32_t i = 0; i < 128u; i++) pio_write(s + 4u * i, 0);
    pio_write(s, SD_MAGIC_FREE);
    pio_write(s + 4u, crc1);
    pio_write(s + 8u, crc2);
    pio_write(s + 12u, n);
    if (st & 0xFF00u) {                                   /* 重新释放其卡带槽 */
        uint32_t p = ((st >> 8) & 0xFFu) - 1u;
        if ((p < hook_cfg.slots_n) && hook_cfg.slots[p]) {
            pio_write(0xA0000000u | (hook_cfg.slots[p] + STATE_HDR_OFF), 0);
            slx_wr(SLX_CART + 8u * p, 0);
        }
    }
    slx_wr(SLX_CARD + 12u * n, 0);
    slx_wr(SLX_CARD + 12u * n + 4u, 0);
    slx_wr(SLX_CARD + 12u * n + 8u, 0);
    slx_wrdone(was);
    sd_segs[0].file_sector = 0; sd_segs[0].count = 1u; sd_segs[0].src = SLOT_SCRATCH_PI;
    sd_seg_n = 1;
    sd_seg_i = 0;
    sd_seg_off = 0;
    sd_slot = 0;
    sd_inflight = 0;
    sd_gap = 0;
    sd_state = 1;
    sd_issue_chunk();
    uint32_t t0 = c0_count();
    while (sd_state == 1u) {
        sd_service();
        if ((c0_count() - t0) > (46875u * 5000u)) {
            sd_fail();
            break;
        }
        exit_wait_ms(1u);
    }
    crumb(20u, n, sd_state);
    return (sd_state == 0) ? 1u : 0u;
}
#endif

#if SC64SS_CARD_DIRECT
/* ---- 卡带直连模式：流式传输原语 ---------------------------------------------------------
 * 通过数据缓冲区中的窗口，在 RAM（PI DMA 支持的任意 8 字节对齐地址）与已加载运行表的文件之间传输完整扇区。每条命令最多
 * 传输 CD_WIN_SECTORS 个扇区，且不能跨越连续区间边界。每次传输后，卡带扇区位置会按传输数量自动递增，因此只有位置变化时
 * 才发送 SD_SECTOR_SET。调用方必须在写入前回写 RAM 缓存行，或在读取前使其失效；dcache_writeback_all 会同时执行这两项操作。 */
static uint32_t cd_index[1024] __attribute__((aligned(16))) = {0};
static uint32_t cd_shot_hdr[1024] __attribute__((aligned(16))) = {0};
static uint32_t cd_thumb_slot = 0;
static uint32_t cd_inited = 0;
    static uint32_t cd_next_sec = 0;        /* 上次传输后的卡片位置（0 表示未知） */
    static uint32_t cd_xfers = 0;           /* 诊断：已完成传输次数 */
    static uint32_t cd_stash_sec = 0;       /* 卡带借用模式：暂存文件在卡片上的首扇区（由闪存表提供） */
    static uint32_t cd_image_xfer = 0;      /* 卡带借用模式：当前传输属于游戏镜像（hook 下方区域改从暂存文件读写）；
                                             * hook 自身缓冲区也位于该区域，不能走此路径 */

static uint32_t cd_xfer(uint32_t fs, uint32_t ram, uint32_t n, uint32_t write) {
    while (n) {
        uint32_t r = sd_run_of(fs);
        if (r >= SD_RUNS_MAX) {
            sd_last_error = 0xEEEB0000u | (fs & 0xFFFFu);
            cd_next_sec = 0;
            return 0;
        }
        uint32_t k = sd_runs[r].file_sector + sd_runs[r].count - fs;
        if (k > n) k = n;
        if (k > CD_WIN_SECTORS) k = CD_WIN_SECTORS;
        uint32_t sec = sd_runs[r].sector + (fs - sd_runs[r].file_sector);
        uint32_t phys = ram & 0x1FFFFFFFu;
        if (borrowed_mode() && cd_image_xfer && (phys < 0x00800000u)) {
            /* 卡带借用模式：本次访问期间 hook 下方区域保存在暂存文件中，因此在两个文件之间通过窗口复制数据，不经由 RAM；
             * 每个分块都在该区域边界处停止。 */
            if ((phys < 0x007D0000u) && ((phys + k * 512u) > 0x007D0000u)) k = (0x007D0000u - phys) / 512u;
            if ((phys < 0x007F0000u) && (phys >= 0x007D0000u) && ((phys + k * 512u) > 0x007F0000u)) k = (0x007F0000u - phys) / 512u;
            if ((phys >= 0x007D0000u) && (phys < 0x007F0000u)) {
                uint32_t ss = cd_stash_sec + (phys - 0x007D0000u) / 512u;
                if (!cd_stash_sec) { sd_last_error = 0xEEEA0000u; cd_next_sec = 0; return 0; }
                if (write) {                          /* 暂存文件扇区 -> 窗口 -> 目标文件 */
                    if (!sc64_command_long(SC64_CMD_SD_SECTOR_SET, ss, 0, CMD_TIMEOUT_TICKS) ||
                        !sc64_command_long(SC64_CMD_SD_READ, CD_WIN_PI, k, SD_XFER_TIMEOUT_TICKS) ||
                        !sc64_command_long(SC64_CMD_SD_SECTOR_SET, sec, 0, CMD_TIMEOUT_TICKS) ||
                        !sc64_command_long(SC64_CMD_SD_WRITE, CD_WIN_PI, k, SD_XFER_TIMEOUT_TICKS)) { cd_next_sec = 0; return 0; }
                } else {                              /* 目标文件扇区 -> 窗口 -> 暂存文件 */
                    if (!sc64_command_long(SC64_CMD_SD_SECTOR_SET, sec, 0, CMD_TIMEOUT_TICKS) ||
                        !sc64_command_long(SC64_CMD_SD_READ, CD_WIN_PI, k, SD_XFER_TIMEOUT_TICKS) ||
                        !sc64_command_long(SC64_CMD_SD_SECTOR_SET, ss, 0, CMD_TIMEOUT_TICKS) ||
                        !sc64_command_long(SC64_CMD_SD_WRITE, CD_WIN_PI, k, SD_XFER_TIMEOUT_TICKS)) { cd_next_sec = 0; return 0; }
                }
                cd_next_sec = 0;
                cd_xfers++;
                fs += k;
                ram += k * 512u;
                n -= k;
                continue;
            }
        }
        if ((sec != cd_next_sec) && !sc64_command_long(SC64_CMD_SD_SECTOR_SET, sec, 0, CMD_TIMEOUT_TICKS)) {
            cd_next_sec = 0;
            return 0;
        }
        cd_next_sec = 0;
        if (write) {
            if (!pi_dma(ram, CD_WIN_PI, k * 512u, 1u)) return 0;
            if (!sc64_command_long(SC64_CMD_SD_WRITE, CD_WIN_PI, k, SD_XFER_TIMEOUT_TICKS)) return 0;
        } else {
            if (!sc64_command_long(SC64_CMD_SD_READ, CD_WIN_PI, k, SD_XFER_TIMEOUT_TICKS)) return 0;
            if (!pi_dma(ram, CD_WIN_PI, k * 512u, 0)) return 0;
        }
        cd_next_sec = sec + k;
        cd_xfers++;
        fs += k;
        ram += k * 512u;
        n -= k;
    }
    return 1u;
}

/* 加载存储卡槽 n（或临时文件）的运行表，并验证首扇区（必须是当前 ROM 的存档或新文件标记）。 */
static uint32_t cd_begin(uint32_t n, uint32_t scratch) {
    uint32_t map = scratch ? CD_SCRATCH_TABLE_PI : card_map_pi(n);
    cd_next_sec = 0;
    if (!map || !sd_ensure_init() || !sd_load_runs_at(map)) return 0;
    if (!sd_verify_card(scratch ? CD_SCRATCH_N : n)) return 0;
    cd_next_sec = 0;                    /* 读取头部扇区后，卡片位置已改变 */
    return 1u;
}

/* 将 st_hdr 写入文件起始 4 KiB：先写扇区 1..7，再写扇区 0（校验和由调用方计算）。 */
static uint32_t cd_write_header(void) {
    dcache_writeback_all();
    return cd_xfer(1u, (uint32_t)(uintptr_t)&st_hdr + 512u, STATE_HDR_LEN / 512u - 1u, 1u) &&
           cd_xfer(0, (uint32_t)(uintptr_t)&st_hdr, 1u, 1u);
}

/* 从闪存副本读取一次索引和截图头部，并为 PC 保存配置镜像。卡带借用模式下每次访问都从 blob 的新副本开始，因此配置从镜像
 * 恢复（镜像在两次访问间保存真实状态）；索引根据各文件首扇区重建，截图头部从文件读取，暂存文件扇区号从闪存表读取。 */
static void cd_tables_init(void) {
    lp_alt_layout = (hook_cfg.spare >> 17) & 1u;   /* 备用向量页布局：启动指令位于其他位置 */
    if (cd_inited) return;
    for (uint32_t i = 0; i < 1024u; i++) {
        uint32_t v = 0;
        if (!pio_read(0xA0000000u | (CD_INDEX_PI + 4u * i), &v)) return;
        cd_index[i] = v;
    }
    for (uint32_t i = 0; i < 1024u; i++) {
        uint32_t v = 0;
        if (!pio_read(0xA0000000u | (CD_SHOT_HDR_PI + 4u * i), &v)) return;
        cd_shot_hdr[i] = v;
    }
    if (borrowed_mode()) {
        uint32_t *cw = (uint32_t *)&hook_cfg, magic = 0;
        if (pio_read(CD_CFG_MIRROR, &magic) && (magic == CFG_MAGIC)) {
            for (uint32_t i = 1u; i < CFG_WORDS; i++) {
                pio_read(CD_CFG_MIRROR + 4u * i, &cw[i]);
            }
        }
        pio_read(0xA0000000u | (CD_STASH_INFO_PI + 4u), &cd_stash_sec);
        if (sd_ensure_init()) {
            uint32_t n = card_count();
            for (uint32_t k = 0; k < n; k++) {
                uint32_t map = card_map_pi(k), w0 = 0, fl = 0, il = 0, d = 0, t = 0;
                if (!map || !sd_load_runs_at(map) || !sd_read_header_sector()) continue;
                pio_read(SD_BRAM_SECTOR + 0x00, &w0);
                if (w0 != STATE_MAGIC) {
                    cd_index[32u + 3u * k] = 0;
                    continue;
                }
                pio_read(SD_BRAM_SECTOR + 0x08, &fl);
                pio_read(SD_BRAM_SECTOR + 0x0C, &il);
                pio_read(SD_BRAM_SECTOR + 0x1C, &d);
                pio_read(SD_BRAM_SECTOR + 0x44, &t);
                cd_index[32u + 3u * k] = (fl & 0xFFu) | ((il < STATE_IMAGE_LEN_B) ? SLX_RESIDENT : 0u);
                cd_index[33u + 3u * k] = d;
                cd_index[34u + 3u * k] = t;
            }
            if (hook_cfg.shot_sectors && sd_load_runs_at(CD_SHOT_TABLE_PI)) {
                cd_next_sec = 0;
                dcache_writeback_all();
                cd_xfer(0, (uint32_t)(uintptr_t)cd_shot_hdr, SHOT_HDR_SECTORS, 0);
            }
            cd_next_sec = 0;
        }
    } else {
        const uint32_t *cw = (const uint32_t *)&hook_cfg;
        for (uint32_t i = 0; i < CFG_WORDS; i++) {
            pio_write(CD_CFG_MIRROR + 4u * i, cw[i]);
        }
    }
    cd_inited = 1u;
}

/* 卡带直连模式：游戏全程冻结时，通过窗口将存档直接写入存储卡文件（存储卡槽 st_card，或实时自由镜头的临时文件）。
 * 所有构建版本使用相同文件布局：先用零扇区覆盖头部（写入中断时不会留下有效存档），再写入镜像、RSP 存储器、缩略图和头部
 * 剩余零数据，最后写入头部扇区 1..7，再写扇区 0。 */
static uint32_t cd_save_body(uint32_t cause, uint32_t mi) {
    uint32_t scratch = st_view_live;
    state_capture(cause, mi);
    if (borrowed_mode()) borrow_diag_words(1u);   /* 保存游戏在 entry.S 阶段标记下方的原始数据，作为镜像内容 */
    dcache_writeback_all();
    uint32_t ilen = st_hdr.image_len, roff = STATE_IMAGE_OFF + ilen;
    if (!cd_begin(st_card, scratch)) return ST_SD_FAIL;
    if (((roff + STATE_RSP_LEN) / 512u) > sd_total) {
        sd_last_error = 0xCCCD0000u | (((roff + STATE_RSP_LEN) / 512u) & 0xFFFFu);   /* 文件空间不足，无法容纳此状态 */
        return ST_SD_FAIL;
    }
    st_hdr.rsp_gpr[0] = 0;
    if (rom_is_libdragon() && rsp_regs_save(st_hdr.rsp_gpr)) {
        st_hdr.rsp_gpr[0] = RSP_GPR_MAGIC;
    }
    st_hdr.regions[0].kind = REGION_RSP;
    st_hdr.regions[0].off = roff;
    st_hdr.regions[0].len = STATE_RSP_LEN;
    st_hdr.regions[0].arg = rsp_loop_pc ? rsp_loop_pc : SP_PC_REG;
    st_hdr.regions_n = 1u;
    st_hdr.card_slot = scratch ? 0 : (st_card + 1u);
    /* 1. 用零扇区覆盖文件头部 */
    for (uint32_t i = 0; i < sizeof(bounce) / 4u; i++) {
        ((vu32 *)bounce)[i] = 0;
    }
    dcache_writeback_all();
    if (!cd_xfer(0, (uint32_t)(uintptr_t)bounce, 1u, 1u)) return ST_SD_FAIL;
    /* 2. 从 RAM 写入镜像（卡带借用模式下，hook 下方区域从暂存文件复制） */
    cd_image_xfer = 1u;
    if (!cd_xfer(STATE_IMAGE_OFF / 512u, STATE_IMAGE_BASE, ilen / 512u, 1u)) { cd_image_xfer = 0; return ST_SD_FAIL; }
    cd_image_xfer = 0;
    /* 3. 通过 RSP 缓冲区写入 RSP 存储器（先 DMEM，再 IMEM） */
    for (uint32_t half = 0; half < 2u; half++) {
        const vu32 *src = (const vu32 *)(0xA4000000u + half * 0x1000u);
        for (uint32_t i = 0; i < 1024u; i++) {
            st_spmem[i] = src[i];
        }
        dcache_writeback_all();
        if (!cd_xfer(roff / 512u + half * 8u, (uint32_t)(uintptr_t)st_spmem, 8u, 1u)) return ST_SD_FAIL;
    }
    /* 4. 写入头部扇区 8..31：先写缩略图（19 个扇区），再用零填充至镜像起始位置 */
    if (thumb_ready) {
        dcache_writeback_all();
        if (!cd_xfer(STATE_THUMB_OFF / 512u, (uint32_t)(uintptr_t)thumb_buf, (THUMB_BYTES + 511u) / 512u, 1u)) return ST_SD_FAIL;
        if (!cd_xfer(STATE_THUMB_OFF / 512u + (THUMB_BYTES + 511u) / 512u, (uint32_t)(uintptr_t)bounce,
                     STATE_IMAGE_OFF / 512u - STATE_THUMB_OFF / 512u - (THUMB_BYTES + 511u) / 512u, 1u)) return ST_SD_FAIL;
    } else {
        if (!cd_xfer(STATE_THUMB_OFF / 512u, (uint32_t)(uintptr_t)bounce, sizeof(bounce) / 512u, 1u)) return ST_SD_FAIL;
        if (!cd_xfer(STATE_THUMB_OFF / 512u + sizeof(bounce) / 512u, (uint32_t)(uintptr_t)bounce,
                     STATE_IMAGE_OFF / 512u - STATE_THUMB_OFF / 512u - sizeof(bounce) / 512u, 1u)) return ST_SD_FAIL;
    }
    /* 5. 写入头部：先写扇区 1..7，再写扇区 0 */
    st_hdr.dma_ticks = st_dma_ticks;
    st_hdr.wait_frames = st_wait;
    st_hdr.checksum = 0;
    st_hdr.checksum = hdr_checksum(&st_hdr);
    if (!cd_write_header()) return ST_SD_FAIL;
    return ST_OK;
}

/* 卡带直连模式：通过窗口将存储卡文件中的状态读入 RAM。先读取头部并进行校验（若是标记或其他 ROM 的存档，则在此停止且不改动
 * RAM），再读取镜像，最后读取当前显示缓冲区所在分块，之后读取 RSP 存储器。 */
static uint32_t cd_load_body(void) {
    struct state_hdr *h = &st_hdr;
    uint32_t crc1 = 0, crc2 = 0, ds, dl;
    if (!cd_begin(st_card, st_view_live)) return ST_SD_FAIL;
    dcache_writeback_all();
    if (!cd_xfer(0, (uint32_t)(uintptr_t)h, STATE_HDR_LEN / 512u, 0)) return ST_SD_FAIL;
    pio_read(0xB0000010u, &crc1);
    pio_read(0xB0000014u, &crc2);
    uint32_t st = hdr_status(h, crc1, crc2);
    if (st != ST_OK) return st;
    if (((h->image_off + h->image_len + 511u) / 512u) > sd_total) {
        sd_last_error = 0xCCCE0000u;
        return ST_NO_STATE;
    }
    dcache_writeback_all();
    boot_words_copy(0);           /* 暂存本次启动的引擎入口指令，复制后恢复 */
    uint32_t ilen = h->image_len, ioff = h->image_off;
    if (ilen > image_len_max()) {
        ilen = image_len_max();
    }
    ov_disp_range(&ds, &dl);      /* 最后写入显示缓冲区：当前画面保持不变，直到加载的画面出现 */
    cd_image_xfer = 1u;           /* 卡带借用模式下，hook 下方区域写入暂存文件 */
    for (uint32_t pass = 0; pass < 2u; pass++) {
        if (pass == 1u) cd_load_hide(ds, dl);   /* 显示缓冲区分块会跨多个画面写入：期间先将显示切换到屏幕外的缓冲区 */
        for (uint32_t off = 0; off < ilen; off += CD_WIN_SECTORS * 512u) {
            uint32_t n = ((ilen - off) < (CD_WIN_SECTORS * 512u)) ? (ilen - off) : (CD_WIN_SECTORS * 512u);
            uint32_t overlaps = dl && (off < ds + dl) && (ds < off + n);
            if (overlaps != pass) continue;
            if (!cd_xfer((ioff + off) / 512u, STATE_IMAGE_BASE + off, (n + 511u) / 512u, 0)) {
                cd_image_xfer = 0;
                boot_words_copy(1u);
                return ST_DMA_FAIL;
            }
        }
    }
    cd_image_xfer = 0;
    boot_words_copy(1u);
    if (borrowed_mode()) borrow_diag_words(0);    /* 将已加载世界在阶段标记下方的数据交给收尾代码 */
    if (h->regions_n && (h->regions[0].kind == REGION_RSP) && (h->regions[0].len == STATE_RSP_LEN) &&
        ((h->regions[0].off + STATE_RSP_LEN) <= (slot_len_cur() - 0x1000u)) &&
        (((h->regions[0].off + STATE_RSP_LEN) / 512u) <= sd_total)) {
        const vu32 *src = (const vu32 *)(0xA0000000u | ((uint32_t)(uintptr_t)st_spmem & 0x1FFFFFFFu));
        for (uint32_t half = 0; half < 2u; half++) {
            dcache_writeback_all();
            if (!cd_xfer(h->regions[0].off / 512u + half * 8u, (uint32_t)(uintptr_t)st_spmem, 8u, 0)) return ST_DMA_FAIL;
            vu32 *dst = (vu32 *)(0xA4000000u + half * 0x1000u);
            for (uint32_t i = 0; i < 1024u; i++) {
                dst[i] = src[i];
            }
        }
        SP_PC_REG = h->regions[0].arg;
        if ((h->hook_version >= 11u) && (h->rsp_gpr[0] == RSP_GPR_MAGIC)) {
            rsp_regs_load(h->rsp_gpr);
        }
        rsp_loop_pc = 0;
    }
    icache_invalidate_all();
    return ST_OK;
}
#endif /* SC64SS_CARD_DIRECT */


/* ---- 虚拟 Controller Pak ---------------------------------------------------------
 * hook 在此保存一份 32 KiB 的记忆卡镜像（vpak_img），启动时从菜单写入的卡带文件中读取一次；每次 SI 中断时都从 RAM
 * 响应命令：在游戏处理程序运行前改写其 joybus 数据块，使附件读取（命令 2）返回镜像数据及 CRC，附件写入（命令 3）写入
 * 镜像并返回 CRC，识别命令（0 或 0xFF）报告记忆卡已插入。0x8000 及以上地址（银行选择和震动包检测）返回零，与 Controller
 * Pak 的行为一致；因此启用后游戏不会识别为 Rumble Pak。仅支持 1 号接口。镜像变更后等待 1.5 秒，再按每 tick 4 KiB 的分块
 * 写回卡带，随后通过镜像操作写入 SD 文件。 */
#define VPAK_TABLE_OFF    0x8000u          /* 记忆卡文件中的运行表位于镜像之后 */
#define VPAK_BLOCKS       (VPAK_LEN / 32u)
#define VPAK_SETTLE_TICKS 90u
#if SC64SS_CARD_DIRECT
static uint32_t vpak_img[4] __attribute__((aligned(16))) = {0};   /* 卡带直连模式不启用虚拟记忆卡（菜单不会设置对应标志） */
#else
static uint32_t vpak_img[VPAK_LEN / 4u] __attribute__((aligned(16))) = {0};
#endif
static uint32_t vpak_loaded = 0;
static uint32_t vpak_dirty = 0, vpak_dirty_tick = 0, vpak_flushing = 0, vpak_sd_pending = 0;
static uint32_t vpak_dirty_mask = 0, vpak_flush_mask = 0;   /* 上次写回后修改的 2 KiB 区域 / 本次仍待复制的区域 */
static uint32_t vpak_reads = 0, vpak_writes = 0, vpak_probes = 0;   /* 诊断计数 */
/* 实时记录记忆卡接口及插入状态：面板中的“虚拟记忆卡”选项可在游戏中更改（开发版 PC 也可以）。拔出后不再拦截该通道，
 * 游戏会识别真实接口中插入的设备（可能是 Rumble Pak，也可能为空）。状态变更后，该通道下一次识别命令会报告一次“记忆卡已更换”，
 * 与 PIF 更换附件后的行为一致，使自行缓存接口状态的游戏重新检测。借用模式下，同一组标志保存在控制块 +0x38 的
 * PAK_CTL_LIVE 字段中；菜单启动时写入，监视器服务每个数据块时读取，面板借用区域时则通过 pak_live_store 更新。 */
#define PAK_LIVE_IN     0x10u          /* 已插入 */
#define PAK_LIVE_PULL   0x20u          /* 下次识别命令报告“记忆卡已更换” */
#define PAK_LIVE_FAKE   0x40u          /* 开发用途：空接口模拟 Rumble Pak（仅常驻 hook） */
static uint32_t vpak_ch = 0;           /* 虚拟记忆卡所在通道（接口编号 - 1） */
static uint32_t vpak_in = 1;           /* 1 表示已插入，0 表示已拔出 */
static uint32_t vpak_pull = 0;         /* 等待在该通道下次识别时报告“记忆卡已更换” */
static uint32_t vpak_live_init = 0;    /* 常驻 hook 首次从 hook_cfg 读取接口配置 */
static uint32_t pak_live_word(void) {
    uint32_t w = (vpak_ch & 3u) | (vpak_in ? PAK_LIVE_IN : 0u) | (vpak_pull ? PAK_LIVE_PULL : 0u);
    return w;
}
static void pak_live_set(uint32_t w) {
    vpak_ch = w & 3u;
    vpak_in = (w & PAK_LIVE_IN) ? 1u : 0u;
    vpak_pull = (w & PAK_LIVE_PULL) ? 1u : 0u;
    vpak_live_init = 1u;
}
/* 常驻 hook：读取启动配置中的接口编号（spare 位 12..13），并设为已插入。 */
static void pak_live_from_cfg(void) {
    if (vpak_live_init) return;
    pak_live_set(((hook_cfg.spare >> 12) & 3u) | PAK_LIVE_IN);
}
/* 面板或 PC 请求更改状态：接口 0 表示拔出，接口 1..4 表示插入；只报告一次“记忆卡已更换”。 */
static void pak_live_change(uint32_t port) {
    if (port == 0) {
        vpak_in = 0;
    } else {
        vpak_in = 1u;
        vpak_ch = (port - 1u) & 3u;
    }
    vpak_pull = 1u;
    vpak_live_init = 1u;
}
#define VPAK_TRACE(cmd, rxb, d0, blk) do { } while (0)

/* 计算附件数据 CRC，与 libdragon 和 libultra 的算法一致。 */
static uint32_t vpak_crc(const uint8_t *d) {
    uint32_t crc = 0;
    for (uint32_t i = 0; i < 32u; i++) {
        uint32_t x = crc ^ d[i];
        crc = 0;
        if (x & 0x80u) crc ^= 0x89u;
        if (x & 0x40u) crc ^= 0x86u;
        if (x & 0x20u) crc ^= 0x43u;
        if (x & 0x10u) crc ^= 0xE3u;
        if (x & 0x08u) crc ^= 0xB3u;
        if (x & 0x04u) crc ^= 0x9Bu;
        if (x & 0x02u) crc ^= 0x8Fu;
        if (x & 0x01u) crc ^= 0x85u;
    }
    return crc & 0xFFu;
}

/* 处理 RDRAM 非缓存地址 `base` 处的 joybus 数据块：原位响应虚拟记忆卡所在通道的附件命令；拔出后不再处理该通道，
 * 但仍会报告一次“记忆卡已更换”。返回已响应的命令数。 */
static uint32_t vpak_serve(uint32_t base) {
    if ((base == 0) || (base & 7u) || (base > 0x007FFFC0u)) return 0;
    volatile uint8_t *b = (volatile uint8_t *)(0xA0000000u | base);
    uint8_t tmp[32];
    uint32_t i = 0, ch = 0, served = 0;
    while (i < 63u) {
        uint32_t t = b[i];
        if (t == 0xFEu) break;                       /* 数据块结束 */
        if (t == 0xFFu) { i++; continue; }           /* 填充 */
        if ((t == 0x00u) || (t == 0xFDu)) { ch++; i++; continue; }   /* 跳过/重置通道 */
        uint32_t rxb = b[i + 1u];
        uint32_t tx = t & 0x3Fu, rx = rxb & 0x3Fu, cmd = b[i + 2u];
        if ((tx == 0) || ((i + 2u + tx + rx) > 64u)) {
            break;                                                    /* 数据块格式无效 */
        }
        if ((ch == vpak_ch) && !(rxb & 0xC0u)) {   /* 虚拟记忆卡所在通道，且该通道有手柄响应（无手柄时保留 PIF 的结果） */
            uint32_t ident = ((cmd == 0x00u) || (cmd == 0xFFu)) && (tx == 1u) && (rx == 3u);
            uint32_t rd = (cmd == 0x02u) && (tx == 3u) && (rx == 33u);
            uint32_t wr = (cmd == 0x03u) && (tx == 35u) && (rx == 1u);
            uint32_t answer = vpak_in;             /* 已拔出：由真实接口自行响应 */
            if ((cmd == 0x02u) || (cmd == 0x03u)) {
                VPAK_TRACE(cmd, rxb, b[i + 5u], (((uint32_t)b[i + 3u] << 8) | b[i + 4u]) >> 5);
            }
            if (ident) {
                if (answer) {
                    b[i + 1u] = (uint8_t)rx;                                /* 无接收错误 */
                    b[i + 5u] = (uint8_t)((b[i + 5u] | 0x01u | (vpak_pull ? 0x02u : 0u)) & (vpak_pull ? 0xFFu : 0xFDu));   /* 记忆卡已插入；状态变更后仅报告一次更换 */
                    vpak_probes++;
                    served++;
                } else if (vpak_pull) {
                    b[i + 5u] |= 0x02u;                                     /* “记忆卡已更换”：通知游戏重新检测 */
                    served++;
                }
                vpak_pull = 0;
            } else if ((rd || wr) && answer) {
                uint32_t blk = (((uint32_t)b[i + 3u] << 8) | b[i + 4u]) >> 5;
                uint32_t img = (answer == 1u) && (blk < VPAK_BLOCKS);      /* 镜像数据；0x8000 及以上地址读取为零，与 Controller Pak 一致。
                                                                            * 若回显银行字节，游戏会将其误认成 Rumble Pak，并由 osMotorInit 初始化为震动包。 */
                uint8_t *p = (uint8_t *)vpak_img + blk * 32u;
                if (rd) {
                    uint8_t fill = 0;
                    for (uint32_t k = 0; k < 32u; k++) {
                        tmp[k] = img ? p[k] : fill;
                        b[i + 5u + k] = tmp[k];
                    }
                    vpak_reads++;
                } else {
                    for (uint32_t k = 0; k < 32u; k++) tmp[k] = b[i + 5u + k];
                    if (img) {
                        for (uint32_t k = 0; k < 32u; k++) p[k] = tmp[k];
                        vpak_dirty = 1;
                        vpak_dirty_tick = ticks;
                        vpak_dirty_mask |= 1u << (blk >> 6);       /* 标记所属 2 KiB 区域，写回时只复制这些区域 */
                    }
                    vpak_writes++;
                }
                b[i + 37u] = (uint8_t)vpak_crc(tmp);
                b[i + 1u] = (uint8_t)rx;
                served++;
            }
        }
        i += 2u + tx + rx;          /* 命令字节计入 tx 长度 */
        ch++;
    }
    return served;
}

/* ---- 在游戏中断处理程序内部响应 -----------------------------------------------------
 * 当前在 SI 中断到来时、游戏处理程序运行前响应数据块。但这会漏掉 libultra 的 __osException 在处理其他中断时发现的已挂起
 * SI 完成事件（一次遍历会处理所有挂起的 MI 位，第二个中断不会再次触发异常，因此 hook 看不到它），游戏随后便会读取真实手柄
 * 对记忆卡命令的响应，结果是“未插入记忆卡”。若在每次异常中等待正在进行的传输结束，最长会阻塞一个 joybus 事务（约 1 ms），
 * VI 中断期间还会造成画面抖动；若在传输期间屏蔽 MI 中的 SI 中断，该屏蔽状态会泄漏到 libultra 的线程中断掩码（每次异常时
 * 从硬件保存，线程调度时恢复），导致后续传输都延迟到下一个 tick。因此直接修补游戏处理程序：将 SI 确认处的指令
 *     lui rX, 0xa480 / sw zero, 0x18(rX) / jal send_mesg / li a0, OS_EVENT_SI*8
 * 替换为跳转到 vpak_tramp（entry.S），由它响应数据块并完成原指令的工作。修补位置通过扫描游戏原始 0x180 向量（由启动修补器
 * 移至 0x120）识别；若处理程序通过 TLB 映射运行（如《Turok 2》的 0x0029xxxx），则通过其物理页读取和修补。存档会保存游戏原始
 * 指令（复制存档前暂时移除跳转，读档后再恢复），因此不同构建版本的存档都可用。若无法匹配（自定义处理程序），则继续使用
 * 上方的异常时响应方式。 */
static uint32_t tramp_site_va = 0, tramp_site_pa = 0, tramp_hits = 0;
static uint32_t tramp_orig[8] = {0};    /* [4..7]：扫描到的被替换四条原始指令 */
uint32_t vpak_tramp_vec[4] = {0, 0, 0, 0};   /* entry.S 读取：send_mesg 地址、返回指令、send_mesg 的 a0 参数、rX | 低 16 位 << 16 */
extern void vpak_tramp(void);

/* 将虚拟地址转换为对应 RAM 地址：kseg0/1 直接映射，其他地址通过 TLB 查询（查询后恢复寄存器原值）。未映射时返回 0。 */
static uint32_t tlb_translate(uint32_t va) {
    if ((va >= 0x80000000u) && (va < 0xC0000000u)) return va & 0x1FFFFFFFu;
    uint32_t s_ehi, s_lo0, s_lo1, s_pm, s_idx, idx, lo0, lo1, pm, pa = 0;
    __asm__ volatile("mfc0 %0, $10\n\tnop" : "=r"(s_ehi));
    __asm__ volatile("mfc0 %0, $2\n\tnop" : "=r"(s_lo0));
    __asm__ volatile("mfc0 %0, $3\n\tnop" : "=r"(s_lo1));
    __asm__ volatile("mfc0 %0, $5\n\tnop" : "=r"(s_pm));
    __asm__ volatile("mfc0 %0, $0\n\tnop" : "=r"(s_idx));
    uint32_t ehi = (va & 0xFFFFE000u) | (s_ehi & 0xFFu);
    __asm__ volatile("mtc0 %0, $10\n\tnop\n\tnop\n\tnop\n\ttlbp\n\tnop\n\tnop\n\tnop" : : "r"(ehi) : "memory");
    __asm__ volatile("mfc0 %0, $0\n\tnop" : "=r"(idx));
    if (!(idx & 0x80000000u)) {
        __asm__ volatile("tlbr\n\tnop\n\tnop\n\tnop" : : : "memory");
        __asm__ volatile("mfc0 %0, $2\n\tnop" : "=r"(lo0));
        __asm__ volatile("mfc0 %0, $3\n\tnop" : "=r"(lo1));
        __asm__ volatile("mfc0 %0, $5\n\tnop" : "=r"(pm));
        uint32_t psize = ((pm >> 13) + 1u) << 12;               /* 4 KiB、16 KiB 等 */
        uint32_t lo = (va & psize) ? lo1 : lo0;
        if (lo & 2u) {                                           /* 有效 */
            pa = ((lo >> 6) << 12) | (va & (psize - 1u));
        }
    }
    __asm__ volatile("mtc0 %0, $0\n\tnop" : : "r"(s_idx));
    __asm__ volatile("mtc0 %0, $2\n\tnop" : : "r"(s_lo0));
    __asm__ volatile("mtc0 %0, $3\n\tnop" : : "r"(s_lo1));
    __asm__ volatile("mtc0 %0, $5\n\tnop" : : "r"(s_pm));
    __asm__ volatile("mtc0 %0, $10\n\tnop\n\tnop\n\tnop" : : "r"(s_ehi) : "memory");
    return pa;
}

/* 读取游戏处理程序所在页的一个指令字（非缓存访问；未映射时返回 0）。 */
static uint32_t code_page_va = 0xFFFFFFFFu, code_page_pa = 0;
static uint32_t code_word(uint32_t va, uint32_t *w) {
    if ((va & 0xFFFFF000u) != code_page_va) {
        code_page_va = va & 0xFFFFF000u;
        code_page_pa = tlb_translate(code_page_va);
    }
    if ((code_page_pa == 0) || (code_page_pa >= 0x00800000u)) return 0;
    *w = *(vu32 *)(0xA0000000u | code_page_pa | (va & 0xFFFu));
    return 1;
}

/* 匹配汇编器生成的 libultra SI 分支：`andi t1, s1, 2 / beqz t1`，随后按不同顺序执行（包括分支和 jal 的延迟槽）确认中断
 *（lui rX, 0xa480 [/ ori rX, rX, 0x18] / sw zero, 0x18|0(rX)）、`andi s1, s1, ~2`、send_mesg 的 a0 参数
 *（addiu/ori a0, zero, n）和若干 nop，其中包含 `jal send_mesg`。《Turok 2》顺序为 nop / andi / lui / sw / jal / li；
 *《Robotron 64》为 lui / andi / sw / jal / li。替换 jal 及其延迟槽结束处的四条指令；无论其间还有哪些指令，跳板都会重新执行全部
 * 指令（重复执行均安全）。返回 jal 的索引（5..9），未匹配则返回 0；同时写出 rx/lo（rX 及低位）和 a0。 */
static uint32_t tramp_match(const uint32_t *w, uint32_t *rx_out, uint32_t *lo_out, uint32_t *a0_out) {
    if ((w[0] != 0x32290002u) || ((w[1] >> 16) != 0x1120u)) return 0;
    uint32_t j = 0;
    for (uint32_t k = 5; k <= 9u; k++) {           /* 被替换指令从 j-2 开始且不早于 3，即位于分支及其延迟槽之后 */
        if ((w[k] >> 26) == 3u) { j = k; break; }
    }
    if (!j) return 0;
    uint32_t rx = 0, lo = 0, n_lui = 0, n_sw = 0, n_andi = 0, n_a0 = 0, a0 = 0;
    for (uint32_t k = 2; k <= j + 1u; k++) {
        uint32_t x = w[k];
        if (k == j) continue;
        if (x == 0) continue;                                                                   /* nop */
        if ((x & 0xFFE0FFFFu) == 0x3C00A480u) { rx = (x >> 16) & 0x1Fu; n_lui++; continue; }    /* lui rX, 0xa480 */
        if (n_lui && (x == (0x34000018u | (rx << 21) | (rx << 16)))) { lo = 0x18u; continue; }  /* ori rX, rX, 0x18 */
        if (n_lui && (x == (0xAC000000u | (rx << 21) | (0x18u - lo)))) { n_sw++; continue; }   /* sw zero, 0x18-lo(rX) */
        if (x == 0x3231003Du) { n_andi++; continue; }                                          /* andi s1, s1, ~MI_INTR_SI */
        if ((x >> 16) == 0x2404u) { a0 = (uint32_t)(int32_t)(int16_t)(x & 0xFFFFu); n_a0++; continue; }   /* addiu a0, zero, n */
        if ((x >> 16) == 0x3404u) { a0 = x & 0xFFFFu; n_a0++; continue; }                      /* ori a0, zero, n */
        return 0;                                                                               /* 遇到其他指令，匹配失败 */
    }
    if ((n_lui != 1u) || (n_sw != 1u) || (n_andi != 1u) || (n_a0 != 1u)) return 0;
    if ((rx != 1u) && (rx != 8u) && (rx != 9u)) return 0;                                       /* at、t0 或 t1 */
    *rx_out = rx;
    *lo_out = lo;
    *a0_out = a0;
    return j;
}

#define TRAMP_SCAN_WORDS 0x200u        /* 从处理程序入口开始扫描 2 KiB（RCP 代码段约位于 +0x400） */
static void vpak_tramp_install(void) {
    if (tramp_state != 0) return;
    tramp_state = 2;
    vu32 *pre = (vu32 *)0xA0000120u;   /* 游戏原始 0x180 向量指令：lui k0 / addiu k0 / jr k0 / nop */
    uint32_t w0 = pre[0], w1 = pre[1];
    if (((w0 >> 16) != 0x3C1Au) || ((w1 >> 16) != 0x275Au) || (pre[2] != 0x03400008u)) {
        crumb(16u, 1u, w0);
        return;
    }
    uint32_t hva = (w0 << 16) + (uint32_t)(int32_t)(int16_t)(w1 & 0xFFFFu);
    code_page_va = 0xFFFFFFFFu;
    for (uint32_t i = 0; (i + 12u) <= TRAMP_SCAN_WORDS; i++) {
        uint32_t va = hva + 4u * i, w[12], rx, lo, a0;
        if (!code_word(va, &w[0])) { crumb(16u, 2u, va); return; }
        if (w[0] != 0x32290002u) continue;                     /* andi t1, s1, MI_INTR_SI */
        for (uint32_t k = 1; k < 12u; k++) {
            if (!code_word(va + 4u * k, &w[k])) { crumb(16u, 2u, va); return; }
        }
        uint32_t j = tramp_match(w, &rx, &lo, &a0);
        if (!j) continue;
        uint32_t sva = va + 4u * (j - 2u);
        /* 借用模式下，服务程序位于卡带（monitor.S mon_pak_hit），由 PAK_STUB_ADDR 处的 RAM 存根跳转调用（pak_stub_place）。
         * 若处理程序位于 kseg0，则将 `jal send_mesg / li a0` 替换为 `jal stub / nop`，保留其自身的确认指令和 libultra 放在 jal
         * 之前的 andi（方案 3）：服务程序自行发送消息；PI 忙时存根可不发消息而直接返回，让处理程序继续运行。旧方案 1
         *（jal 前的两条指令，并在返回时调用处理程序自己的 jal）保留在代码中，但不再选择。若处理程序通过 TLB 运行
         *（《Turok 2》），则无法 jal 到 kseg0，因此将四条指令按常驻模式替换为跳转到存根（方案 2），由服务程序自行调用 send_mesg。 */
        uint32_t scheme = 0, nw = 4u, first = j - 2u;
        if (borrowed_mode()) {
            if ((sva & 0xF0000000u) != 0x80000000u) {
                scheme = 2u; nw = 4u;
            } else {
                scheme = 3u; nw = 2u; first = j; sva = va + 4u * first;
            }
        }
        if ((sva & 0xFFFu) > (0x1000u - 4u * nw)) { crumb(16u, 3u, sva); return; }   /* 指令会跨越页边界 */
        uint32_t spa = tlb_translate(sva & 0xFFFFF000u);
        if ((spa == 0) || (spa >= 0x00800000u)) { crumb(16u, 4u, sva); return; }
        spa |= sva & 0xFFFu;
        for (uint32_t k = 0; k < 4u; k++) {
            tramp_orig[k] = w[k];
            tramp_orig[4u + k] = ((first + k) < 12u) ? w[first + k] : 0u;   /* 超出 nw 的位置不会使用 */
        }
        tramp_site_va = sva;
        tramp_site_pa = spa;
        tramp_scheme = scheme;
        vpak_tramp_vec[0] = (sva & 0xF0000000u) | ((w[j] & 0x03FFFFFFu) << 2);   /* send_mesg 位于处理程序自身区域 */
        vpak_tramp_vec[1] = va + 4u * (j + 2u);                                    /* jal 返回后的地址 */
        vpak_tramp_vec[2] = a0;
        vpak_tramp_vec[3] = rx | (lo << 16);
        tramp_state = 1;
        vpak_tramp_apply(1u);
        crumb(16u, sva, spa);
        return;
    }
    crumb(16u, 5u, hva);
}

/* 借用模式下，修补位置跳转到向量页（0x060..0x080）中的存根；EXIT 已移出，因此该区域不再存放其他 hook 代码（借用期间
 * 游戏的 Count/Compare 状态由卡带保存）。游戏 DMA 期间从卡带取指会冻结主机，因此只有 PI 空闲时才能运行服务程序；无论采用
 * 哪种方案，at 和 a0 在此处都可覆盖。方案 3（处理程序保留确认指令和 andi，服务程序发送消息）：若 PI 忙，存根设置
 * PAK_DEFER_ADDR 标志并不发送消息，直接返回处理程序，使其完成工作并让游戏线程继续运行（包括必须按时切换画面的 VI 管理器）。
 * 之后 PI DMA 完成时，门控会允许 PI 中断；监视器下次在 PI 空闲时进入，会重新发起 SI 对 PIF RAM 的读取，并使处理程序再次
 * 到达此处，此时数据块内容未改变（等待中的记忆卡线程持有 SI，期间没有其他代码使用它）。若存根在关闭中断状态下自旋，VI
 * 会被 DMA 阻塞；若存根留下 SI 中断挂起状态，VI 管理器线程也会被阻塞。《THPS3》加载画面两种情况都会抖动：开发版 VI 延迟
 * 直方图中，四分之一的 VI 中断延迟了 1 至 2.4 ms。共需 8 条指令：服务程序入口位于卡带 64 KiB 边界
 *（MON_PAKTRAMP_PI，此处写入跳板），空闲路径的 jr at / nop 位于 PAK_STUB_JR。方案 1 和 2 仍使用原来的自旋存根。 */
static void pak_stub_place(void) {
    uint32_t t = MONITOR_KSEG1 + MON_PAK_OFF;
    vu32 *s = (vu32 *)(0xA0000000u | (PAK_STUB_ADDR & 0x1FFFFFFFu));
    dcache_writeback_all();                  /* 防止该页的脏缓存行之后覆盖刚写入的代码 */
    if (tramp_scheme == 3u) {
        vu32 *j = (vu32 *)(0xA0000000u | (PAK_STUB_JR & 0x1FFFFFFFu));
        if (rom_write_set(1u)) {
            pio_write(MON_PAKTRAMP_KSEG1 + 0u, 0x3C010000u | (t >> 16));       /* lui at, mon_pak_hit 高位 */
            pio_write(MON_PAKTRAMP_KSEG1 + 4u, 0x34210000u | (t & 0xFFFFu));   /* ori at, at, 低位 */
            pio_write(MON_PAKTRAMP_KSEG1 + 8u, 0x00200008u);                   /* jr at */
            pio_write(MON_PAKTRAMP_KSEG1 + 12u, 0);                            /* nop */
            rom_write_set(0);
        }
        s[0] = 0x3C01A460u;                               /* lui at, 0xA460 */
        s[1] = 0x8C240010u;                               /* lw a0, PI_STATUS(at) */
        s[2] = 0x30840003u;                               /* andi a0, a0, 3（DMA 或 IO 忙碌） */
        s[3] = 0x10800000u | (((PAK_STUB_JR - (PAK_STUB_ADDR + 0x10u)) >> 2) & 0xFFFFu);   /* PI 空闲则跳到 PAK_STUB_JR（服务程序） */
        s[4] = 0x3C010000u | (MON_PAKTRAMP_KSEG1 >> 16);   /* lui at, 0xB3F9（延迟槽：无论哪条路径都装入跳板地址） */
        s[5] = 0x3C048000u;                               /* lui a0, 0x8000（PI 忙：设置标志，不发送消息便返回） */
        s[6] = 0x03E00008u;                               /* jr ra */
        s[7] = 0xAC810000u | (PAK_DEFER_ADDR & 0xFFFFu);  /* sw at, D_DEFER(a0)（延迟槽） */
        j[0] = 0x00200008u;                               /* jr at */
        j[1] = 0;                                         /* nop */
        return;
    }
    s[0] = 0x3C04A460u;                      /* 1: lui a0, 0xA460 */
    s[1] = 0x8C840010u;                      /*    lw a0, PI_STATUS(a0) */
    s[2] = 0x30840003u;                      /*    andi a0, a0, 3（DMA 或 IO 忙碌） */
    s[3] = 0x1480FFFCu;                      /*    bnez a0, 1b */
    s[4] = 0x3C010000u | (t >> 16);          /*    lui at, 高位（延迟槽） */
    s[5] = 0x34210000u | (t & 0xFFFFu);      /*    ori at, at, 低位 */
    s[6] = 0x00200008u;                      /*    jr at */
    s[7] = 0;                                /*    nop */
}

/* on 为真时让修补位置跳转到跳板；否则恢复游戏原始指令（用于复制存档）。 */
static void vpak_tramp_apply(uint32_t on) {
    if (tramp_state != 1u) return;
    vu32 *s = (vu32 *)(0xA0000000u | tramp_site_pa);
    uint32_t j[4], nw = 4u;
    if ((tramp_scheme == 1u) || (tramp_scheme == 3u)) {
        j[0] = 0x0C000000u | ((PAK_STUB_ADDR >> 2) & 0x03FFFFFFu);                   /* jal stub */
        j[1] = 0; j[2] = 0; j[3] = 0;                                                /* nop */
        nw = 2u;
    } else if (tramp_scheme == 2u) {
        j[0] = 0x3C010000u | (PAK_STUB_ADDR >> 16);                                  /* lui at / ori at, at */
        j[1] = 0x34210000u | (PAK_STUB_ADDR & 0xFFFFu);
        j[2] = 0x00200008u; j[3] = 0;                                                /* jr at / nop */
    } else {
        uint32_t t = (uint32_t)(uintptr_t)vpak_tramp;
        j[0] = 0x3C1F0000u | (t >> 16); j[1] = 0x37FF0000u | (t & 0xFFFFu);         /* lui ra / ori ra, ra */
        j[2] = 0x03E00008u; j[3] = 0;                                                /* jr ra / nop */
    }
    uint32_t is_orig = 1u, is_jump = 1u;
    for (uint32_t k = 0; k < nw; k++) {
        if (s[k] != tramp_orig[4u + k]) is_orig = 0;
        if (s[k] != j[k]) is_jump = 0;
    }
    if (!is_orig && !is_jump) {                    /* 当前处理程序并非被修补的版本：保持不变 */
        tramp_state = 3;
        crumb(16u, 6u, s[0]);
        return;
    }
    for (uint32_t k = 0; k < nw; k++) {
        s[k] = on ? j[k] : tramp_orig[4u + k];
    }
    if (on && tramp_scheme) {
        pak_stub_place();                          /* 每次修补位置时都重新布置存根：加载的镜像会覆盖 0x060 区域 */
    }
    icache_invalidate_all();
}

/* 由 vpak_tramp 在游戏处理程序的 SI 确认位置调用：此时数据块刚刚传输完成。 */
void vpak_si_hit(void) {
    tramp_hits++;
    if (!vpak_loaded) return;
    uint32_t a = SI_DRAM_ADDR & 0x00FFFFFFu;
    if (a >= 0x38u) vpak_serve(a - 0x38u);
}

/* 将卡带中的记忆卡文件（由菜单预先写入）镜像到 SD 卡。 */
static uint32_t sd_write_begin_pak(void) {
    if (sd_state == 1u) return 0;
    if (!sd_ensure_init() || !sd_load_runs_at(VPAK_PI + VPAK_TABLE_OFF)) {
        crumb(13u, 16u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    if (sd_total < (VPAK_LEN / 512u)) {
        sd_last_error = 0xCCCF0000u;
        sd_state = 2;
        return 0;
    }
    sd_segs[0].file_sector = 0; sd_segs[0].count = VPAK_LEN / 512u; sd_segs[0].src = VPAK_PI;
    sd_seg_n = 1;
    sd_seg_i = 0;
    sd_seg_off = 0;
    sd_slot = VPAK_PI;
    sd_inflight = 0;
    sd_gap = 0;
    sd_state = 1;
    sd_issue_chunk();
    crumb(14u, sd_state, 0);
    return (sd_state == 1) ? 1u : 0u;
}

/* VI tick 时若 PI 空闲且卡带已解锁，则首次加载镜像；有修改时将其写回。 */
static void vpak_service(void) {
    if (!(hook_cfg.spare & 4u)) return;
    if (!vpak_loaded) {
        pak_live_from_cfg();
        dcache_writeback_all();
        if (pi_dma((uint32_t)(uintptr_t)vpak_img, VPAK_PI, VPAK_LEN, 0u)) {
            vpak_loaded = 1;
            crumb(15u, VPAK_PI, 0);
            sd_ensure_init();           /* 在启动时初始化存储卡，而非稍后的 tick：初始化可能耗时数百毫秒，此时游戏已冻结 */
            vpak_tramp_install();       /* 从此由游戏处理程序响应 */
        }
        return;
    }
    if (vpak_flushing) {
        /* 每个 tick 写入一个 2 KiB 区域（含写入权限切换约 0.5 ms）：游戏通常一次写入的数据，如 FAT 和存档记录，只需两三个
         * tick，而不是让画面停顿整帧。 */
        uint32_t r = 0;
        while ((r < 16u) && !(vpak_flush_mask & (1u << r))) r++;
        if (r >= 16u) {
            vpak_flushing = 0;
            vpak_sd_pending = 1;
            return;
        }
        if (!rom_write_set(1u)) return;
        dcache_writeback_all();
        uint32_t off = r << 11;
        uint32_t ok = pi_dma((uint32_t)(uintptr_t)vpak_img + off, VPAK_PI + off, 0x800u, 1u);
        rom_write_set(0);
        if (!ok) {
            vpak_flushing = 0;
            vpak_dirty = 1;                       /* 稍后重试，并重新写入全部待处理数据 */
            vpak_dirty_mask |= vpak_flush_mask;
            return;
        }
        vpak_flush_mask &= ~(1u << r);
        if (!vpak_flush_mask) {
            vpak_flushing = 0;
            vpak_sd_pending = 1;
        }
        return;
    }
    if (vpak_sd_pending && (sd_state != 1u)) {
        vpak_sd_pending = 0;
        sd_write_begin_pak();
        return;
    }
    if (vpak_dirty && ((ticks - vpak_dirty_tick) >= VPAK_SETTLE_TICKS) && !st_pending && !vi_frz_frozen) {
        vpak_dirty = 0;
        vpak_flushing = 1;
        vpak_flush_mask = vpak_dirty_mask;
        vpak_dirty_mask = 0;
    }
}

/* ---- 借用模式下的虚拟 Controller Pak -----------------------------------------------
 * 镜像不会读入 RAM：监视器服务程序（monitor.S mp_serve）直接从卡带响应每次 SI 传输完成；游戏处理程序修补后，也会通过
 * PAK_STUB_ADDR 处的存根调用服务程序。每次借用结束后 hook 状态都会丢失，因此修补位置的指令保存在卡带控制块 VPAK_CTL_PI
 * 中（菜单启动时写入“VPK1”标记和初始数据），每次进入 hook 时再恢复到全局变量。服务借用操作（op 6，pak_borrow）会在游戏
 * 完成一次手柄轮询后安装修补；监视器的脏标记达到 90 tick 后将镜像写入存储卡，退出面板时也会执行写回。 */
#define PAK_CTL_MAGIC   0x56504B31u   /* “VPK1” */
#define PAK_CTL_KSEG1   (0xA0000000u | VPAK_CTL_PI)

#define PAK_CTL_LIVE_OFF 0x38u
static uint32_t pak_ctl_load(void) {
    uint32_t w[15];
    pak_ctl_ok = 0;
    if (!borrowed_mode() || !(hook_cfg.spare & 4u)) return 0;
    for (uint32_t i = 0; i < 15u; i++) {
        if (!pio_read(PAK_CTL_KSEG1 + 4u * i, &w[i])) return 0;
    }
    if (w[0] != PAK_CTL_MAGIC) return 0;
    pak_ctl_ok = 1;
    pak_live_set(w[14]);                /* +38：接口、插入状态和待报告的“记忆卡已更换”标记 */
    tramp_state = w[1];                 /* +4 状态，+8 脏标记时间，+C 银行字节（监视器） */
    tramp_scheme = w[4];                /* +10 */
    tramp_site_pa = w[5];               /* +14 */
    for (uint32_t k = 0; k < 4u; k++) {
        tramp_orig[4u + k] = w[6u + k]; /* +18..+24：修补位置的原始指令 */
        vpak_tramp_vec[k] = w[10u + k]; /* +28..+34：send_mesg、返回指令、a0、rX | lo << 16 */
    }
    return 1;
}

static uint32_t pak_ctl_store(void) {
    if (!pak_ctl_ok || !rom_write_set(1u)) return 0;
    uint32_t ok = pio_write(PAK_CTL_KSEG1 + 0x04u, tramp_state);
    ok &= pio_write(PAK_CTL_KSEG1 + 0x10u, tramp_scheme);
    ok &= pio_write(PAK_CTL_KSEG1 + 0x14u, tramp_site_pa);
    for (uint32_t k = 0; k < 4u; k++) {
        ok &= pio_write(PAK_CTL_KSEG1 + 0x18u + 4u * k, tramp_orig[4u + k]);
        ok &= pio_write(PAK_CTL_KSEG1 + 0x28u + 4u * k, vpak_tramp_vec[k]);
    }
    ok &= pio_write(PAK_CTL_KSEG1 + PAK_CTL_LIVE_OFF, pak_live_word());
    rom_write_set(0);
    return ok;
}

/* 仅写入实时状态字段（借用模式下由面板或 PC 请求更改；借用结束后监视器立即使用新值）。 */
static uint32_t pak_live_store(void) {
    if (!borrowed_mode()) return 1u;
    if (!pak_ctl_ok || !rom_write_set(1u)) return 0;
    uint32_t ok = pio_write(PAK_CTL_KSEG1 + PAK_CTL_LIVE_OFF, pak_live_word());
    rom_write_set(0);
    return ok;
}

/* 将卡带镜像完整写入存储卡，并清除脏标记。 */
static uint32_t pak_flush_sync(void) {
    uint32_t dirty = 0, st = ST_OK;
    if (!pak_ctl_ok || !pio_read(PAK_CTL_KSEG1 + 0x08u, &dirty) || !dirty) return ST_OK;
    if (!sd_write_begin_pak()) {
        st = ST_SD_FAIL;
    } else {
        uint32_t t0 = c0_count();
        while (sd_state == 1u) {
            sd_service();
            if ((c0_count() - t0) > 46875u * 30000u) break;
            exit_wait_ms(1u);
        }
        if (sd_state != 0) st = ST_SD_FAIL;
    }
    if ((st == ST_OK) && rom_write_set(1u)) {
        pio_write(PAK_CTL_KSEG1 + 0x08u, 0);
        rom_write_set(0);
    }
    crumb(0x67u, st, sd_last_error);
    return st;
}

/* op 6：安装一次修补位置，并在镜像有修改时写回。 */
static uint32_t pak_borrow(void) {
    if (!pak_ctl_ok) return ST_BAD_ARGS;
    if (tramp_state == 0) {
        vpak_tramp_install();               /* 修补调用位置并布置存根；失败时记录原因 */
        if (tramp_state == 0) tramp_state = 2;
        pak_ctl_store();
        crumb(0x66u, tramp_state | (tramp_scheme << 8), tramp_site_pa);
        sd_ensure_init();                   /* 立即初始化存储卡，不等到首次写回 */
    }
    return pak_flush_sync();
}


/* ---- 游戏冻结期间的 IO：VI 寄存器供面板读取，手柄轮询由我们发起 SI 传输
 *（游戏已冻结，因此此时 SI 由我们独占）。 */
#define VI_STATUS_REG   (*(vu32 *)0xA4400000u)
#define VI_ORIGIN_REG   (*(vu32 *)0xA4400004u)
#define VI_WIDTH_REG    (*(vu32 *)0xA4400008u)
#define VI_V_VIDEO_REG  (*(vu32 *)0xA4400028u)
#define VI_X_SCALE_REG  (*(vu32 *)0xA4400030u)
#define SI_PIF_AD_RD64B (*(vu32 *)0xA4800004u)
#define SI_PIF_AD_WR64B (*(vu32 *)0xA4800010u)
#define PIF_RAM_PHYS    0x1FC007C0u

static uint32_t pif_block[16] __attribute__((aligned(16))) = {0};
static uint32_t pif_stick_y = 0;
static uint32_t pif_stick_x = 0;

static uint32_t si_wait(void) {
    uint32_t t0 = c0_count();
    while (SI_STATUS & 3u) {
        if ((c0_count() - t0) > (46875u * 20u)) {
            return 0;
        }
        vi_frz_service();
    }
    return 1;
}

/* 使用 SI DMA 轮询一次手柄（游戏已冻结，SI 由我们使用）；清除产生的中断，避免游戏收到这些中断。 */
static uint32_t pad_dma_poll(uint32_t *buttons) {
    uint32_t phys = (uint32_t)(uintptr_t)pif_block & 0x1FFFFFFFu;
    vu32 *blk = (vu32 *)(0xA0000000u | phys);
    for (uint32_t ch = 0; ch < 4u; ch++) {
        blk[2u * ch] = 0xFF010401u;            /* 手柄：tx 1、rx 4、命令 1（读取按键） */
        blk[2u * ch + 1u] = 0xFFFFFFFFu;       /* 响应缓冲区 */
    }
    blk[8] = 0xFE000000u;                      /* 数据块结束 */
    for (uint32_t i = 9; i < 15u; i++) {
        blk[i] = 0;
    }
    blk[15] = 0x00000001u;                     /* PIF：执行 joybus 命令 */
    if (!si_wait()) return 0;
    SI_DRAM_ADDR = phys;
    si_touched = 1;
    SI_PIF_AD_WR64B = PIF_RAM_PHYS;
    if (!si_wait()) return 0;
    SI_STATUS = 0;
    SI_DRAM_ADDR = phys;
    si_touched = 1;
    SI_PIF_AD_RD64B = PIF_RAM_PHYS;
    if (!si_wait()) return 0;
    SI_STATUS = 0;
    uint32_t w0 = blk[0], w1 = blk[1];
    if ((w0 & 0x00C00000u) != 0) return 0;     /* rx 错误位：未检测到手柄 */
    *buttons = w1 >> 16;
    pif_stick_x = (w1 >> 8) & 0xFFu;
    pif_stick_y = w1 & 0xFFu;
    return 1;
}

/* PIF 命令块属于 RAM 之外的硬件状态。libultra 只有在上次命令变化时（__osContLastCmd）才会重新发送手柄轮询块。因此若存档
 * 世界上次执行的是手柄轮询，而当前启动环境的 PIF 中保存着其他命令（例如《Mario 64》存档时正读取 EEPROM），恢复后会一直按该命令
 * 轮询：游戏和 hook 读到的是 EEPROM 数据而非手柄输入。运行已加载世界前先写入标准四通道轮询块；若存档时正在执行其他操作，
 * 游戏会自行重新发送对应命令块。 */
static void pif_poll_block_send(void) {
    uint32_t phys = (uint32_t)(uintptr_t)pif_block & 0x1FFFFFFFu;
    vu32 *blk = (vu32 *)(0xA0000000u | phys);
    for (uint32_t ch = 0; ch < 4u; ch++) {
        blk[2u * ch] = 0xFF010401u;            /* 手柄：tx 1、rx 4、命令 1（读取按键） */
        blk[2u * ch + 1u] = 0xFFFFFFFFu;
    }
    blk[8] = 0xFE000000u;
    for (uint32_t i = 9; i < 15u; i++) {
        blk[i] = 0;
    }
    blk[15] = 0x00000001u;                     /* PIF：执行 joybus 命令 */
    if (!si_wait()) return;
    SI_DRAM_ADDR = phys;
    SI_PIF_AD_WR64B = PIF_RAM_PHYS;
    si_wait();
    SI_STATUS = 0;                             /* 此次传输由我们发起，不属于已加载世界 */
    /* 再将响应读回：此时 PIF 手柄轮询已完成，游戏首次读取 PIF RAM 时会看到本次结果，而不是面板上次的轮询数据 */
    SI_DRAM_ADDR = phys;
    si_touched = 1;
    SI_PIF_AD_RD64B = PIF_RAM_PHYS;
    si_wait();
    SI_STATUS = 0;
}

/* ---- 慢动作和逐帧模式 -------------------------------------------------------------
 * 在面板的“游戏”页面中设置。VI 中断到来时，在异常处理程序中额外等待 div-1 场，由场同步服务保持画面不变，然后在原本处理
 * VI 中断的位置恢复游戏：游戏每 div 场只收到一次 VI 事件，以 60/div Hz 运行，而屏幕仍以 60 Hz 刷新，每个游戏画面会显示 div 次。
 * 等待期间回退 Count 计数器，因此游戏时钟也会减慢。慢动作期间游戏生成的音频少于主机播放量，声音会出现卡顿，这是该模式的代价。
 * 逐帧模式会暂停游戏，直到按下 Z（pad_si_tick 会对游戏隐藏该按键）或按下打开面板的组合键。若有存档/读档请求排队，
 * 或正在执行镜像写入，则不会启动该功能。 */
/* 慢动作音频：游戏每 div 场生成一个音频缓冲区，而 AI 每场播放一个，因此声音要么出现间隔，要么随游戏一起减速。DAC 采样率
 * 寄存器只写，因此根据 AI_LEN 缓冲区的消耗速度测量游戏采样率，再按主机电视制式对应的 AI 时钟换算，并除以 div：以 1/div 的
 * 音高连续播放。速度恢复正常时恢复原采样率。测量时 AI 必须正忙于播放新缓冲区：正常速度下始终如此；慢动作下仅在游戏运行的一帧
 * 内、刚提交缓冲区后满足条件（到下一个 VI tick 时 AI 已播放完毕）。因此在任何发现 AI 正忙且至少还剩 1.5 KiB 的异常中测量，
 * 最多暂停游戏 12 ms，并由冻结机制保持画面和时钟不变。 */
#define AI_LEN_REG      (*(vu32 *)0xA4500004u)
#define AI_DACRATE_REG  (*(vu32 *)0xA4500010u)
static uint32_t ai_game_dacrate = 0;    /* 游戏原始采样率（0 表示尚未测量） */
static uint32_t ai_slow_applied = 0;
static uint32_t ai_measure_pending = 0; /* 降低音高的慢动作模式正在等待采样率测量 */
static uint32_t ai_measure_tries = 0, ai_measured_bps = 0;   /* 诊断数据 */

static void ai_measure_now(void) {
    uint32_t prev = AI_LEN_REG, bytes = 0, t0 = c0_count(), t_last = t0;
    ai_measure_tries++;
    vi_frz_begin(0);
    while ((c0_count() - t0) < (46875u * 12u)) {
        uint32_t l = AI_LEN_REG;
        if (l != prev) {
            if (l > prev) break;                        /* 下一个缓冲区已开始：测量区间完整 */
            bytes += prev - l;
            prev = l;
            t_last = c0_count();
        }
        vi_frz_service();
    }
    vi_frz_end();
    uint32_t dt = t_last - t0;
    if ((bytes < 1024u) || (dt < (46875u * 6u))) return;   /* 测量数据不足：稍后在其他异常中重试 */
    uint32_t tv = *(vu32 *)0x80000300u;                 /* osTvType：0 PAL、1 NTSC、2 MPAL */
    uint32_t clock = (tv == 0u) ? 49656530u : ((tv == 2u) ? 48628316u : 48681812u);
    uint32_t bps = (bytes * 46875u) / (dt / 1000u);     /* 每秒字节数；每个立体声采样占 4 字节 */
    if (bps < 16000u) return;
    ai_measured_bps = bps;
    /* 测量精度约为 0.5%；游戏通常使用标准采样率，因此若测量结果与某个标准值相差不超过 1.5%，就取该标准值
     *（之后恢复时可以精确还原），否则保留测量值。 */
    static const uint32_t rates[8] = {8000u, 11025u, 16000u, 22050u, 24000u, 32000u, 44100u, 48000u};
    uint32_t rate = bps / 4u;
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t diff = (rate > rates[i]) ? (rate - rates[i]) : (rates[i] - rate);
        if (diff * 200u <= rates[i] * 3u) {
            rate = rates[i];
            break;
        }
    }
    uint32_t d = clock / rate;                           /* 与 libultra 一样：dacrate + 1 = clock / rate */
    if (d < 2u) return;
    ai_game_dacrate = d - 1u;
    ai_measure_pending = 0;
}

static void ai_slow_set(uint32_t on) {
    if (on) {
        if (!ai_game_dacrate) {
            ai_measure_pending = 1;                     /* 下一个 AI 忙碌异常时进行测量；此前声音会有间隔 */
            return;
        }
        uint32_t r = (ai_game_dacrate + 1u) * speed_div - 1u;
        if (r > 0x3FFFu) r = 0x3FFFu;
        AI_DACRATE_REG = r;
        ai_slow_applied = 1;
    } else {
        ai_measure_pending = 0;
        if (ai_slow_applied) {
            AI_DACRATE_REG = ai_game_dacrate;
            ai_slow_applied = 0;
        }
        ai_game_dacrate = 0;                            /* 游戏可能调整采样率；下次重新测量 */
    }
}

static void speed_hold(void) {
    if ((speed_div <= 1u) || (speed_div == SPEED_STEP) || slow_sound) {
        ai_slow_set(0);
    }
    if ((speed_div <= 1u) || st_pending || (sd_state == 1u) || vi_frz_frozen) return;
    if ((speed_div == SPEED_STEP) && step_run) {
        /* 正在执行一步：让游戏运行到显示新画面为止（30 fps 游戏每帧需两个 tick），最多等待五个 tick
         *（例如游戏已暂停或画面静止）。 */
        if (((VI_ORIGIN_REG & 0x00FFFFFFu) == step_origin) && (++step_run <= 5u)) return;
        step_run = 0;
    }
    vi_frz_begin(1u);
    if ((speed_div != SPEED_STEP) && !slow_sound) {
        ai_slow_set(1u);                                /* 每次暂停时都重新设置：游戏可能改写了采样率 */
    }
    if (speed_div == SPEED_STEP) {
        /* 按下逐帧步进键后放行一帧（游戏会运行到显示新画面为止，参见上方 step_run）；持续按住半秒后改为每秒步进十次。
         * 每 4 ms 轮询一次，因此轻按可在一帧内识别。 */
        uint32_t stepb = step_button();
        uint32_t held = 0;
        for (;;) {
            uint32_t b = 0;
            if (pad_dma_poll(&b)) {
                uint32_t pressed = b & ~step_prev;
                if (step_prev == 0xFFFFu) pressed = 0;
                step_prev = b;
                if ((b & stepb) == stepb) {
                    if (step_held < 100000u) step_held++;
                    if ((pressed & stepb) || ((step_held > 125u) && ((step_held % 25u) == 0))) {
                        step_run = 1u;
                        step_origin = VI_ORIGIN_REG & 0x00FFFFFFu;
                        break;
                    }
                } else {
                    step_held = 0;
                }
                if (hook_cfg.combo_menu && ((b & hook_cfg.combo_menu) == hook_cfg.combo_menu)) {
                    if (++held >= 30u) {
                        state_queue(STATE_OP_MENU);
                        break;
                    }
                } else {
                    held = 0;
                }
            }
            uint32_t t1 = c0_count();
            while ((c0_count() - t1) < (46875u * 4u)) { vi_frz_service(); }
        }
    } else {
        for (uint32_t f = 2u; f < speed_div; f++) vi_hold_field();   /* 最后一场由 vi_frz_end 保持 */
    }
    vi_frz_end();
}

/* ---- 退出到 SC64 菜单 ----------------------------------------------------------------
 * 以软件方式执行复位键操作。先完成仍在写入存储卡的数据（记忆卡脏区域及其文件、存档镜像，以及卡带自身的存档回写；SC64 会在游戏
 * 最后一次写入后稍作延迟自动回写），然后像菜单启动 ROM 前那样关闭硬件，将 SC64 引导程序切回 0x10000000，并通过 SP DMEM 中的
 * IPL3、菜单放在 IMEM 中的启动例程（reboot_blob、entry.S）及 PIF 应设置的寄存器重新启动。之后引导程序会像复位后一样从存储卡
 * 加载 sc64menu.n64。 */
#define SC64_CFG_BOOTLOADER_SWITCH 0u
#define SC64_CMD_WRITEBACK_PENDING 0x77u /* 'w' */
#define VI_V_INTR_REG    (*(vu32 *)0xA440000Cu)
#define VI_H_VIDEO_REG   (*(vu32 *)0xA4400024u)
#define PI_DOM0_LAT      (*(vu32 *)0xA4600014u)
#define PI_DOM0_PWD      (*(vu32 *)0xA4600018u)
#define PI_DOM0_PGS      (*(vu32 *)0xA460001Cu)
#define PI_DOM0_RLS      (*(vu32 *)0xA4600020u)
extern const uint32_t reboot_blob[];
extern char reboot_blob_size[], reboot_blob_entry_off[];
static uint32_t bounce[0x2000u / 4u] __attribute__((aligned(16)));   /* 下方定义并使用 */
#define ipl3w bounce                      /* 引导程序 IPL3（4032 字节），用于检测 CIC 种子：读入 8 KiB 暂存缓冲区。
                                           * 退出时借用模式的状态复制和截图已完成；另有 4 KiB 空间供 blob 使用 */
static uint32_t exit_stage = 0;

/* 计算 CIC 验证的 IPL3 校验和，与菜单 src/boot/cic.c 中的实现一致。 */
static uint32_t cic_sum3(uint32_t a0, uint32_t a1, uint32_t a2) {
    uint64_t prod = (uint64_t)a0 * (uint64_t)((a1 == 0) ? a2 : a1);
    uint32_t hi = (uint32_t)(prod >> 32), lo = (uint32_t)prod, diff = hi - lo;
    return diff ? diff : a0;
}
#define ROL32(a, s) (((a) << ((s) & 31u)) | ((a) >> ((32u - (s)) & 31u)))
#define ROR32(a, s) (((a) >> ((s) & 31u)) | ((a) << ((32u - (s)) & 31u)))

static uint64_t cic_checksum(uint32_t seed) {
    const uint32_t MAGIC = 0x6C078965u;
    uint32_t data, prev, next, buf[16], fin[4];
    data = prev = next = ipl3w[0];
    uint32_t init = (MAGIC * seed + 1u) ^ data;
    for (uint32_t i = 0; i < 16u; i++) buf[i] = init;
    for (uint32_t i = 1; i <= 1008u; i++) {
        prev = data;
        data = next;
        buf[0] += cic_sum3(1007u - i, data, i);
        buf[1] = cic_sum3(buf[1], data, i);
        buf[2] ^= data;
        buf[3] += cic_sum3(data + 5u, MAGIC, i);
        buf[4] += ROR32(data, prev & 0x1Fu);
        buf[5] += ROL32(data, prev >> 27);
        buf[6] = (data < buf[6]) ? ((buf[3] + buf[6]) ^ (data + i)) : ((buf[4] + data) ^ buf[6]);
        buf[7] = cic_sum3(buf[7], ROL32(data, prev & 0x1Fu), i);
        buf[8] = cic_sum3(buf[8], ROR32(data, prev >> 27), i);
        buf[9] = (prev < data) ? cic_sum3(buf[9], data, i) : (buf[9] + data);
        if (i == 1008u) break;
        next = ipl3w[i];
        buf[10] = cic_sum3(buf[10] + data, next, i);
        buf[11] = cic_sum3(buf[11] ^ data, next, i);
        buf[12] += buf[8] ^ data;
        buf[13] += ROR32(data, data & 0x1Fu) + ROR32(next, next & 0x1Fu);
        buf[14] = cic_sum3(cic_sum3(buf[14], ROR32(data, prev & 0x1Fu), i), ROR32(next, data & 0x1Fu), i);
        buf[15] = cic_sum3(cic_sum3(buf[15], ROL32(data, prev >> 27), i), ROL32(next, data >> 27), i);
    }
    for (uint32_t i = 0; i < 4u; i++) fin[i] = buf[0];
    for (uint32_t i = 0; i < 16u; i++) {
        uint32_t d = buf[i];
        fin[0] += ROR32(d, d & 0x1Fu);
        fin[1] = (d < fin[0]) ? (fin[1] + d) : cic_sum3(fin[1], d, i);
        fin[2] = (((d & 2u) >> 1) == (d & 1u)) ? (fin[2] + d) : cic_sum3(fin[2], d, i);
        fin[3] = ((d & 1u) == 1u) ? (fin[3] ^ d) : cic_sum3(fin[3], d, i);
    }
    uint32_t fsum = cic_sum3(fin[0], fin[1], 16u), fxor = fin[3] ^ fin[2];
    return (((uint64_t)(fsum & 0xFFFFu)) << 32) | fxor;
}

static uint32_t cic_seed_detect(void) {
    uint64_t c = cic_checksum(0x3Fu);
    if ((c == 0x45CC73EE317AULL) || (c == 0x44160EC5D9AFULL) || (c == 0xA536C0F1D859ULL)) return 0x3Fu;
    if (cic_checksum(0x78u) == 0x586FD4709867ULL) return 0x78u;
    if (cic_checksum(0x85u) == 0x2BBAD4E6EB74ULL) return 0x85u;
    if (cic_checksum(0x91u) == 0x8618A45BC2D3ULL) return 0x91u;
    return 0x3Fu;
}

static void exit_wait_ms(uint32_t ms) {
    uint32_t t = c0_count();
    while ((c0_count() - t) < 46875u * ms) vi_frz_service();
}

/* 从面板调用，游戏已被冻结。若卡带未切换则返回 0（此时尚未停止任何硬件，可返回面板）；否则不会返回。 */
static uint32_t menu_exit(void) {
    uint32_t t0, w, name0 = 0, name1 = 0;
    exit_stage = 1;
    crumb(17u, 1u, 0);
    if (borrowed_mode()) {
        pak_flush_sync();                                    /* 镜像已写入卡带：此处写入存储卡副本 */
    }
    if (vpak_loaded && (vpak_dirty || vpak_dirty_mask)) {   /* 立即写回记忆卡修改区域，不再等待稳定时间 */
        vpak_dirty = 0;
        vpak_flushing = 1;
        vpak_flush_mask |= vpak_dirty_mask;
        vpak_dirty_mask = 0;
    }
    t0 = c0_count();
    while (vpak_flushing || vpak_sd_pending || (sd_state == 1u) || sd_pending_slot) {
        vpak_service();
        sd_service();
        if ((c0_count() - t0) > 46875u * 20000u) break;   /* 最多等待 20 秒；仍未完成的操作将保持未完成状态 */
        exit_wait_ms(1u);
    }
    t0 = c0_count();
    for (;;) {                                              /* 等待卡带自身的存档回写 */
        uint32_t pend = 0;
        if (!sc64_command(SC64_CMD_WRITEBACK_PENDING, 0, 0, 0) || !pio_read(SC64_DATA0, &pend) || !pend) break;
        if ((c0_count() - t0) > 46875u * 5000u) break;
        exit_wait_ms(10u);
    }
    rom_write_set(0);
    exit_stage = 2;
    /* 将 SC64 引导程序切回 0x10000000；启动模式沿用菜单设置 */
    pio_read(0xB0000020u, &name0);
    pio_read(0xB0000024u, &name1);
    if (!sc64_command(SC64_CMD_CONFIG_SET, SC64_CFG_BOOTLOADER_SWITCH, 1u, 0)) {
        crumb(17u, 0xEu, 1u);
        return 0;
    }
    pio_read(0xB0000020u, &w);
    if (w == name0) {
        pio_read(0xB0000024u, &w);
        if (w == name1) {                                   /* 镜像未改变：卡带未执行切换 */
            sc64_command(SC64_CMD_CONFIG_SET, SC64_CFG_BOOTLOADER_SWITCH, 0, 0);
            crumb(17u, 0xEu, 2u);
            return 0;
        }
    }
    exit_stage = 3;
    crumb(17u, 3u, w);
    /* 关闭硬件：屏蔽中断、暂停 RSP、等待 DP 完成，并停止音频和视频 */
    MI_INTR_MASK = 0x555u;
    SP_STATUS = 0x00AAAAAEu;                                /* 暂停；清除 BROKE、中断、单步、break 中断及各信号 */
    t0 = c0_count();
    while ((SP_STATUS & SP_DMA_BUSY) && ((c0_count() - t0) < 46875u * 100u)) {}
    SP_SEMAPHORE_REG = 0;
    SP_PC_REG = 0;
    PI_STATUS = PI_STATUS_W_CLR_INTR | PI_STATUS_W_RESET;
    t0 = c0_count();
    while (((VI_CURRENT & ~1u) != 0) && ((c0_count() - t0) < 46875u * 40u)) {}
    VI_V_INTR_REG = 0x3FFu;
    VI_H_VIDEO_REG = 0;
    VI_CURRENT = 0;
    AI_DRAM_ADDR = 0;
    AI_LEN = 0;
    if (DPC_STATUS & 1u) {
        t0 = c0_count();
        while ((DPC_STATUS & 0x20u) && ((c0_count() - t0) < 46875u * 100u)) {}
    }
    /* 将启动例程写入 IMEM，并设置 PI 时序、读取新镜像的 IPL3 */
    {
        uint32_t nw = (uint32_t)(uintptr_t)reboot_blob_size / 4u;
        for (uint32_t i = 0; i < nw; i++) *(vu32 *)(0xA4001000u + 4u * i) = reboot_blob[i];
    }
    PI_DOM0_LAT = 0xFFu; PI_DOM0_PWD = 0xFFu; PI_DOM0_PGS = 0x0Fu; PI_DOM0_RLS = 0x03u;
    pio_read(0xB0000000u, &w);
    PI_DOM0_LAT = w & 0xFFu; PI_DOM0_PWD = (w >> 8) & 0xFFu; PI_DOM0_PGS = (w >> 16) & 0x0Fu; PI_DOM0_RLS = (w >> 20) & 0x03u;
    for (uint32_t i = 16u; i < 1024u; i++) {
        pio_read(0xB0000000u + 4u * i, &w);
        ipl3w[i - 16u] = w;
        *(vu32 *)(0xA4000000u + 4u * i) = w;
    }
    uint32_t seed = cic_seed_detect();
    /* 使用主机自身的电视制式（菜单启动时记录在 cfg spare 位 22 和位 20..21）。osTvType 通常属于游戏：例如 PAL 游戏运行在 NTSC
     * 主机上时，或 ROM 电视制式选项生效时，二者可能不同；此时返回菜单应恢复菜单启动时的主机制式。旧版菜单配置未设置该标志，
     * 则沿用 osTvType。0 PAL、1 NTSC、2 MPAL。 */
    uint32_t tv = (hook_cfg.spare & 0x400000u) ? ((hook_cfg.spare >> 20) & 3u) : ((*(vu32 *)0xA0000300u) & 3u);
    uint32_t ver = (tv == 0) ? 6u : ((tv == 1u) ? 1u : 4u);
    crumb(17u, 4u, seed);
    exit_stage = 4;
    /* 标记本次是用户请求返回菜单（退出到菜单或挂起），而不是按下复位键：两者都会以热启动方式进入菜单，复位键也可能按菜单
     * 设置重新启动游戏。菜单启动时读取并清除此标志；数据缓冲区 +0x1EF8 没有其他用途。 */
    pio_write(BRAM_BASE + 0x1EF8u, 0x45584954u);   /* 'EXIT' */
    {
        register uint32_t r_s1 __asm__("s1") = 0;           /* 不清除 RDRAM */
        register uint32_t r_a0 __asm__("a0") = 0;           /* 不保留 RDRAM：按冷启动复位 */
        register uint32_t r_s3 __asm__("s3") = 0;           /* 启动设备：卡带 */
        register uint32_t r_s4 __asm__("s4") = tv;
        register uint32_t r_s5 __asm__("s5") = 0;           /* 复位类型：冷复位 */
        register uint32_t r_s6 __asm__("s6") = seed;
        register uint32_t r_s7 __asm__("s7") = ver;
        uint32_t entry = 0xA4001000u + (uint32_t)(uintptr_t)reboot_blob_entry_off;
        __asm__ volatile(
            "lui $t3, 0x3400\n\t"                          /* Status：启用 CU1、CU0、FR；关闭中断且不设置 EXL */
            "mtc0 $t3, $12\n\t"
            "nop\n\tnop\n\tnop\n\t"
            ".set push\n\t.set hardfloat\n\t"
            "ctc1 $zero, $f31\n\t"
            ".set pop\n\t"
            "jr %0\n\t"
            "nop"
            : : "r"(entry), "r"(r_s1), "r"(r_a0), "r"(r_s3), "r"(r_s4), "r"(r_s5), "r"(r_s6), "r"(r_s7)
            : "t3", "memory");
    }
    for (;;) {}
}

#include "ss_overlay.c"

/* 若帧缓冲区延伸到 hook 所在区域，访问期间其底部会显示 hook 自身数据（《Pokemon Stadium 2》的缓冲区位于 RAM 顶部：面板下方会出现
 * 噪点，读档期间持续三秒，存档期间持续五秒）。借用模式开始时，根据监视器历史记录（ov_other_buffer）将显示切换到游戏的另一完整
 * 缓冲区，并保留当前场的行偏移；访问结束时再切回。读档不会返回此处：继续使用已加载世界的寄存器（由 state_do_load_body 写入）。 */
static uint32_t bufsw_on = 0, bufsw_vo = 0, bufsw_base0 = 0;
#if SC64SS_CARD_DIRECT
static uint32_t bufsw_copy_from = 0, bufsw_copy_to = 0, bufsw_copy_len = 0;   /* 面板显示的画面，复制到面板绘制过的缓冲区 */
static uint32_t bufsw_home = 0;      /* 当前显示缓冲区延伸到 hook 区域：结束时不切回该缓冲区 */
#endif
/* always 为真时始终切换缓冲区：卡带直连模式没有画面暂存区，无法让面板存档获得干净画面；面板绘制到游戏的另一缓冲区，
 * 存档则记录当前显示的缓冲区。 */
static void bufsw_begin(uint32_t always) {
    struct ov_screen s;
    uint32_t other;
    bufsw_on = 0;
    ov_screen_read(&s);
#if SC64SS_CARD_DIRECT
    /* 检查显示模式而非当前缓冲区：完全位于 hook 区域内的缓冲区已没有可供显示的扫描行（《Pokemon Stadium 2》战斗时循环使用三个
     * 320x240 缓冲区，第三个位于 0x7DA000；若捕获时正使用该缓冲区，切换和面板自身检查都会失败，导致访问结束时面板未能显示，
     * 屏幕上却留下 hook 数据）。 */
    if (!ov_mode_ok(&s) || (!always && (s.height_all <= s.height))) return;
    bufsw_home = (s.height < s.height_all) ? 1u : 0u;
#else
    if (!ov_screen_ok(&s) || (!always && (s.height_all <= s.height))) return;
#endif
    other = ov_other_buffer(&s);
    if (!other) return;
    bufsw_vo = VI_ORIGIN_REG;
    bufsw_base0 = vi_frz_base0;
#if SC64SS_CARD_DIRECT
    /* 面板绘制到另一缓冲区；若在帧中途捕获，该处可能已有游戏下一帧即将显示的完整画面（《Conker's Bad Fur Day》关闭面板后曾多显示
     * 一帧面板）。访问结束时将当前显示画面复制到未被面板绘制的缓冲区；若显示缓冲区延伸到 hook 区域，则不复制这些扫描行，因为访问期间
     * 其中存放的是 hook 数据。 */
    bufsw_copy_len = 0;
    if (always && (s.height_all == s.height)) {
        bufsw_copy_from = s.fb & 0x00FFFFFFu;
        bufsw_copy_to = other;
        bufsw_copy_len = s.width * s.height * s.bpp;
    }
#endif
    other += (bufsw_vo & 0x00FFFFFFu) - (s.fb & 0x00FFFFFFu);   /* 根据寄存器保留当前场的行偏移 */
    if (vi_frz_active && vi_frz_base0) vi_frz_base0 = other;
    VI_ORIGIN_REG = other;
    bufsw_on = 1u;
}
static void bufsw_end(void) {
    if (!bufsw_on) return;
#if SC64SS_CARD_DIRECT
    if (bufsw_copy_len) {
        const vu32 *src = (const vu32 *)(0xA0000000u | bufsw_copy_from);
        vu32 *dst = (vu32 *)(0xA0000000u | bufsw_copy_to);
        for (uint32_t i = 0; i < bufsw_copy_len / 4u; i++) dst[i] = src[i];
        bufsw_copy_len = 0;
    }
#endif
#if SC64SS_CARD_DIRECT
    if (bufsw_home) {
        /* 监视器恢复该区域前，显示缓冲区中位于 hook 区域内的扫描行仍是 hook 数据，因此继续保持屏幕外；游戏下次设置 VI 时会重新显示
         * 该缓冲区，届时其中的数据已完整恢复。期间由切换后的缓冲区保持画面。 */
        bufsw_home = 0;
        bufsw_on = 0;
        return;
    }
#endif
    if (vi_frz_active) vi_frz_base0 = bufsw_base0;
    VI_ORIGIN_REG = bufsw_vo;
    bufsw_on = 0;
}

#if SC64SS_CARD_DIRECT
/* 在已加载镜像中查找一段足以容纳一帧画面的零数据（黑屏），避开低 64 KiB、hook 区域和指定范围。与 ai_silence_find 一样按 16 KiB
 * 分块抽样，找到后再验证整个区域。0 表示未找到。 */
static uint32_t zero_run_find(uint32_t bytes, uint32_t avoid_lo, uint32_t avoid_hi) {
    uint32_t need = (bytes + AI_ZBLK - 1u) / AI_ZBLK + 1u, b, k, run = 0;
    for (b = 0x00010000u; b < 0x007D0000u; b += AI_ZBLK) {
        uint32_t z = 0;
        if (((b + AI_ZBLK) > avoid_lo) && (b < avoid_hi)) { run = 0; continue; }
        for (k = 0; k < AI_ZBLK; k += AI_ZBLK / 32u) z |= *(vu32 *)(0xA0000000u + b + k);
        if (z) { run = 0; continue; }
        if (++run >= need) {
            uint32_t start = b + AI_ZBLK - need * AI_ZBLK;
            for (k = 0; k < need * AI_ZBLK; k += 4u) {
                if (*(vu32 *)(0xA0000000u + start + k)) return 0;
            }
            return start;
        }
    }
    return 0;
}

/* 读档最后一轮会跨多帧、每次 4 KiB 地填充当前显示缓冲区，期间画面会逐块变化。此时将显示切换到游戏的另一个完整缓冲区
 *（此时已成为加载世界的另一帧），或切换到加载镜像中的一段零数据（黑屏）；完成后由 state_finish_load 设置新世界自己的寄存器。 */
static void cd_load_hide(uint32_t ds, uint32_t dl) {
    struct ov_screen s;
    uint32_t to, size;
    ov_screen_read(&s);
    if (!ov_screen_ok(&s) || !dl) return;
    size = s.width * s.bpp * s.height_all;
    to = ov_other_buffer(&s);
    if (to) {
        to += (VI_ORIGIN_REG & 0x00FFFFFFu) - (s.fb & 0x00FFFFFFu);   /* 根据寄存器保留当前场的行偏移 */
    } else {
        to = zero_run_find(size, ds, ds + dl);
    }
    if (!to) return;
    if (vi_frz_active && vi_frz_base0) vi_frz_base0 = to;
    VI_ORIGIN_REG = to;
}
#endif


/* ---- 借用 RAM 模式 ----------------------------------------------------------------
 * 对使用全部 8 MiB RAM 的游戏（如《DK64》《Perfect Dark》）不驻留 hook。卡带上的监视器（monitor.S，原位运行）通过向量页门控
 *（lowpage.S）监测组合键；触发后先将 hook 所在的 128 KiB 区域保存到 STASH_PI，再通过 DMA 从暂存副本加载 hook，并像引擎尾部
 * 一样跳转执行。随后 entry.S 会返回监视器收尾例程 borrow_epilogue，而不是返回游戏；收尾代码再恢复被借用区域。下方所有操作都在
 * 单次借用期间完成：请求来自向量页，镜像复制时将 hook 下方区域经由暂存区读写；除写入卡带的内容外，不会有 hook 状态保留到下次访问。 */
#define BORROW_GUARD    (*(vu32 *)0xA0000190u)
#define BORROW_REQ      (*(vu32 *)0xA0000194u)
#define BORROW_DIAG0    (*(vu32 *)0xA00001A8u)
#define BORROW_DIAG1    (*(vu32 *)0xA00001ACu)
#define BORROW_LO       0x007D0000u
#define BORROW_HI       0x007F0000u
#if SC64SS_CARD_DIRECT
#define CTX_PI_CUR          CD_CTX_PI          /* 卡带借用模式：数据缓冲区中的上下文 */
#define MONITOR_KSEG1_CUR   CD_MONITOR_KSEG1   /* 监视器位于闪存表所在块 */
#define CFG_STAGED_CUR      CD_CFG_MIRROR      /* 暂存配置的实时副本（镜像） */
#else
#define CTX_PI_CUR          CTX_PI
#define MONITOR_KSEG1_CUR   MONITOR_KSEG1
#define CFG_STAGED_CUR      (0xA0000000u | (HOOK_STAGING_PI + ((uint32_t)(uintptr_t)&hook_cfg - 0x807D0000u)))
#endif
extern uint32_t borrow_epilogue;          /* entry.S：替代游戏返回地址；0 表示返回游戏 */
static uint32_t bounce[0x2000u / 4u] __attribute__((aligned(16))) = {0};   /* 卡带到卡带复制的 8 KiB 暂存区 */

/* entry.S 将阶段标记保存在 0x807FFFF8/FC；游戏原始数据保存在向量页（由监视器暂存）。place 为 1 时将游戏数据写入 RAM，
 * 供镜像复制使用；为 0 时从已加载镜像中取回游戏数据，交由收尾代码恢复。 */
static void borrow_diag_words(uint32_t place) {
    if (place) {
        *(vu32 *)0xA07FFFF8u = BORROW_DIAG0;
        *(vu32 *)0xA07FFFFCu = BORROW_DIAG1;
    } else {
        BORROW_DIAG0 = *(vu32 *)0xA07FFFF8u;
        BORROW_DIAG1 = *(vu32 *)0xA07FFFFCu;
    }
}

/* 复制镜像时，将 hook 下方区域从暂存区取出或写入暂存区。 */
static uint32_t borrow_image_copy(uint32_t slot, uint32_t ioff, uint32_t ilen, uint32_t to_cart) {
    /* 读档完成前继续显示被替换世界的画面，因此最后才恢复显示缓冲区（与常驻模式的两轮复制相同；《DK64》从菜单读档进入过场时，
     * 曾通过旧画面几何参数显示正在写入的数据）。 */
    uint32_t ds = 0, dl = 0;
    if (!to_cart) {
        ov_disp_range(&ds, &dl);
    }
    for (uint32_t pass = 0; pass < 2u; pass++) {
    for (uint32_t off = 0; off < ilen; off += 0x10000u) {
        uint32_t n = ((ilen - off) < 0x10000u) ? (ilen - off) : 0x10000u;
        uint32_t cart = slot + ioff + off;
        uint32_t overlaps = dl && (off < ds + dl) && (ds < off + n);
        if (overlaps != pass) continue;
        if ((off >= BORROW_LO) && (off < BORROW_HI)) {
            uint32_t stash = STASH_PI + (off - BORROW_LO);
            uint32_t b = (uint32_t)(uintptr_t)bounce;
            for (uint32_t k = 0; k < n; k += sizeof(bounce)) {
                if (to_cart) {
                    if (!pi_dma(b, stash + k, sizeof(bounce), 0u) || !pi_dma(b, cart + k, sizeof(bounce), 1u)) return 0;
                } else {
                    if (!pi_dma(b, cart + k, sizeof(bounce), 0u) || !pi_dma(b, stash + k, sizeof(bounce), 1u)) return 0;
                }
            }
        } else if (!pi_dma(STATE_IMAGE_BASE + off, cart, n, to_cart)) {
            return 0;
        }
    }
    }
    return 1u;
}

/* 读档收尾：state_resume 会从 hook 中的上下文副本 eret 回已加载世界，但 hook 下方区域仍需恢复为该世界的数据（目前保存在暂存区）。
 * 因此先将上下文写入卡带，再由监视器读档收尾例程从卡带恢复该区域和上下文。本函数不会返回。 */
static void borrow_load_exit(void) {
    *(vu32 *)0x800001D0u = st_hdr.reserved[0];   /* 已加载世界的 PI 地址寄存器：监视器 */
    *(vu32 *)0x800001D4u = st_hdr.reserved[1];   /* 读档收尾例程和 RAM 退出存根最后恢复这些寄存器 */
    rom_write_set(1u);
    dcache_writeback_all();
    pi_dma((uint32_t)(uintptr_t)&st_hdr.ctx, CTX_PI_CUR, 0x220u, 1u);
    /* 供监视器读档收尾例程在区域恢复后播放的静音（0 表示无；第一个长度的位 31 表示后面还有第二段，长度保存在 +0x230） */
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x228u), ai_zsrc);
#if SC64SS_CARD_DIRECT
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x238u), (st_hdr.reraise_sp & RR_PI) ? 1u : 0u);   /* 存档时挂起的 PI 中断线：由收尾例程重新触发（mon_pi_owed_exit） */
#endif
#if AI_REPLAY
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x22Cu), ai_zsrc ? (ai_len1 | (ai_len2 ? 0x80000000u : 0u)) : 0u);
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x230u), ai_zsrc ? ai_len2 : 0u);
#elif AI_DIAG
    if ((ai_kick_mode & 7u) == 3u) {   /*（探测模式）从该数据块播放两段短静音，由收尾例程执行两次 DMA */
        pio_write(0xA0000000u | (CTX_PI_CUR + 0x22Cu), ai_zsrc ? (1968u | 0x80000000u) : 0u);
        pio_write(0xA0000000u | (CTX_PI_CUR + 0x230u), ai_zsrc ? 1968u : 0u);
    } else {
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x22Cu), ai_zsrc ? (AI_ZBLK | (((ai_kick_mode & 7u) == 5u) ? 0x80000000u : 0u)) : 0u);
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x230u), ai_zsrc ? AI_ZBLK : 0u);
    }
#else
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x22Cu), ai_zsrc ? AI_ZBLK : 0u);
#endif
    rom_write_set(0);
    crumb(0x63u, st_hdr.ctx.epc, st_hdr.ctx.status);
    ((void (*)(void))(uintptr_t)(MONITOR_KSEG1_CUR + MON_EPIL_OFF))();
    for (;;) {
    }
}

/* ---- PC 请求（借用模式） ----------------------------------------------------------
 * PC 通过 USB 将请求写入卡带暂存副本中的 hook_cfg.pc_req；监视器（monitor.S）据此启动借用，并将该配置块副本传入 hook。
 * 回复也按相同路径写回：清除 pc_req，pc_ack 写入请求序号、0x100 和执行结果，pc_shot 写入截图保存位置。 */
static uint32_t borrow_pc = 0;

static void borrow_pc_ack(uint32_t status) {
    if (!borrow_pc) return;
    uint32_t base = CFG_STAGED_CUR;
    if (rom_write_set(1u)) {          /* 暂存副本位于 ROM 空间，只有开启卡带写入权限后才能写入；若未开启，请求不会清除，
                                       * 监视器就会不断重复截图 */
        pio_write(base + 0x88u, hook_cfg.pc_shot);
        pio_write(base + 0x80u, 0);
        pio_write(base + 0x84u, (borrow_pc & 0xFFFF0000u) | 0x100u | (status & 0xFFu));
        rom_write_set(0);
    }
    borrow_pc = 0;
}

/* 截图请求（op 5）：按 VI 当前显示内容，将画面写入最后一个存档槽上方的卡带区域。包含 16 字节头部（“SHOT”、stride | visible << 16、
 * height | bpp << 16、RDRAM 起始地址），之后按 stride 写入各行。 */
/* 将显示画面的一段数据从 RDRAM 物理地址 src 复制到卡带。借用模式下，hook 所在区域的数据已移入本次访问的暂存区，因此从暂存区
 * 经由 bounce 读取；这样高分辨率缓冲区即使位于 RAM 高端（如《Rush 2049》的记忆卡画面、《Indiana Jones》的菜单），也能完整截图。 */
static uint32_t shot_copy(uint32_t src, uint32_t dst, uint32_t n) {
    while (n) {
        uint32_t piece = (n < STATE_CHUNK) ? n : STATE_CHUNK;
        if (borrowed_mode() && (src < BORROW_HI) && ((src + piece) > BORROW_LO)) {
            if (src < BORROW_LO) {
                piece = BORROW_LO - src;                        /* 直接复制至 hook 区域起始处 */
            } else {
                if (piece > (BORROW_HI - src)) piece = BORROW_HI - src;
                uint32_t b = (uint32_t)(uintptr_t)bounce;
                for (uint32_t k = 0; k < piece; k += sizeof(bounce)) {
                    uint32_t m = ((piece - k) < sizeof(bounce)) ? (piece - k) : sizeof(bounce);
                    if (!pi_dma(b, STASH_PI + (src + k - BORROW_LO), m, 0u) || !pi_dma(b, dst + k, m, 1u)) return 0;
                }
                src += piece; dst += piece; n -= piece;
                continue;
            }
        }
        if (!pi_dma(0x80000000u | src, dst, piece, 1u)) return 0;
        src += piece; dst += piece; n -= piece;
    }
    return 1u;
}

static uint32_t CD_UNUSED shot_take(void) {
    struct ov_screen s;
    static uint32_t hdr[4] __attribute__((aligned(16))) = {0x53484F54u, 0, 0, 0};   /* 显式初始化，放入 .data 而非 .bss */
    ov_screen_read(&s);
    uint32_t height = borrowed_mode() ? s.height_all : s.height;   /* 借用模式下也包含从暂存区恢复的 hook 区域扫描行 */
    if (((s.fb & 0x00FFFFFFu) == 0) || (s.width < 256u) || (s.width > 640u) || (s.vis < 256u) || (height < 160u)) {
        return ST_BAD_ARGS;
    }
    uint32_t n = hook_cfg.slots_n;
    if (!n || (n > CFG_SLOTS_MAX) || !hook_cfg.slots[n - 1u]) return ST_NO_ROOM;
    uint32_t dst = hook_cfg.slots[n - 1u] + slot_len_cur();
    uint32_t len = (s.width * height * s.bpp + 15u) & ~15u;
    if ((dst + 16u + len) > FRAME_STASH_PI) return ST_NO_ROOM;   /* 画面暂存区位于 hook 暂存区下方 */
    hdr[0] = 0x53484F54u;
    hdr[1] = s.width | (s.vis << 16);
    hdr[2] = height | (s.bpp << 16);
    hdr[3] = s.fb & 0x00FFFFFFu;
    if (!rom_write_set(1u)) return ST_NO_ROM_WRITE;
    dcache_writeback_all();
    uint32_t ok = pi_dma((uint32_t)(uintptr_t)hdr, dst, 16u, 1u) && shot_copy(hdr[3], dst + 16u, len);
    rom_write_set(0);
    hook_cfg.pc_shot = dst;
    return ok ? ST_OK : ST_DMA_FAIL;
}

/* ---- 截图 ---------------------------------------------------------------------------
 * 轻按截图键会将当前画面以 PNG 格式保存到存储卡：每行编码为 24 位 RGB，并使用未压缩的 deflate 数据块，因此无需压缩器，所有图片
 * 查看器均可打开。文件由菜单预先分配在 sd:/screenshots/pending 下（每个文件长 SHOT_FILE_LEN，运行表位于 SHOT_TABLE_PI）；
 * 菜单下次启动时会按游戏命名并移入对应文件夹。PNG 先通过 8 KiB bounce 缓冲区生成到卡带画面暂存区，再由 SD 镜像机制复制。
 * 游戏冻结时，320x240 画面约需 0.1 秒，640x480 约需 0.5 秒。 */
#define PNG_BLOCK_MAX   65535u
static const uint32_t crc_nib[16] = {0, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
                                     0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu};
static uint32_t pw_dst = 0, pw_fill = 0, pw_total = 0, pw_len = 0, pw_crc = 0, pw_ok = 1;
static uint32_t pw_a = 1, pw_b = 0, pw_an = 0;          /* Adler-32 累加值，以及自上次取模以来的字节数 */
static uint32_t png_raw_left = 0, png_blk_left = 0, png_first = 0;

static uint32_t mod65521(uint32_t x) {                 /* 2^16 ≡ 15 (mod 65521) */
    x = (x & 0xFFFFu) + (x >> 16) * 15u;
    x = (x & 0xFFFFu) + (x >> 16) * 15u;
    while (x >= 65521u) x -= 65521u;
    return x;
}

static void pw_flush(uint32_t all) {
#if SC64SS_CARD_DIRECT
    /* 卡带直连模式：从文件扇区 pw_dst 起写入完整扇区 */
    uint32_t n = pw_fill;
    (void) all;
    if (n == 0) return;
    dcache_writeback_all();
    if (!cd_xfer(pw_dst + pw_total / 512u, (uint32_t)(uintptr_t)bounce, (n + 511u) / 512u, 1u)) pw_ok = 0;
    pw_total += (n + 511u) & ~511u;
    pw_fill = 0;
#else
    uint32_t n = all ? ((pw_fill + 15u) & ~15u) : pw_fill;   /* 最后一段补齐到 16 字节（文件后续仍有空间） */
    if (n == 0) return;
    dcache_writeback_all();
    if (!pi_dma((uint32_t)(uintptr_t)bounce, pw_dst + pw_total, n, 1u)) pw_ok = 0;
    pw_total += n;
    pw_fill = 0;
#endif
}

static void pw_byte(uint32_t b) {
    ((uint8_t *)bounce)[pw_fill++] = (uint8_t)b;
    pw_len++;
    pw_crc = (pw_crc >> 4) ^ crc_nib[(pw_crc ^ b) & 15u];
    pw_crc = (pw_crc >> 4) ^ crc_nib[(pw_crc ^ (b >> 4)) & 15u];
    if (pw_fill == sizeof(bounce)) pw_flush(0);
}

static void pw_be32(uint32_t w) {
    pw_byte(w >> 24); pw_byte((w >> 16) & 0xFFu); pw_byte((w >> 8) & 0xFFu); pw_byte(w & 0xFFu);
}

static void pw_chunk_open(const char *type, uint32_t len) {   /* 先写长度，再写类型（CRC 从类型字段开始计算） */
    pw_be32(len);
    pw_crc = 0xFFFFFFFFu;
    pw_byte((uint32_t)(uint8_t)type[0]); pw_byte((uint32_t)(uint8_t)type[1]);
    pw_byte((uint32_t)(uint8_t)type[2]); pw_byte((uint32_t)(uint8_t)type[3]);
}

static void pw_chunk_close(void) {
    uint32_t c = ~pw_crc;
    pw_be32(c);
}

/* 每个 IDAT 块只包含一个未压缩的 deflate 数据块。 */
static void png_block_open(void) {
    uint32_t len = (png_raw_left > PNG_BLOCK_MAX) ? PNG_BLOCK_MAX : png_raw_left;
    uint32_t last = (len == png_raw_left) ? 1u : 0u;
    pw_chunk_open("IDAT", (png_first ? 2u : 0u) + 5u + len + (last ? 4u : 0u));
    if (png_first) { pw_byte(0x78u); pw_byte(0x01u); png_first = 0; }   /* zlib 头部 */
    pw_byte(last); pw_byte(len & 0xFFu); pw_byte(len >> 8); pw_byte(~len & 0xFFu); pw_byte((~len >> 8) & 0xFFu);
    png_blk_left = len;
}

static void png_block_close(void) {
    if (png_raw_left == 0) {                           /* 数据流结束：写入原始数据的 Adler-32 */
        pw_be32((mod65521(pw_b) << 16) | mod65521(pw_a));
    }
    pw_chunk_close();
}

/* 写入一个原始字节（滤镜类型或像素数据）；当前块写满后自动开始下一块。 */
static void png_raw(uint32_t b) {
    if (png_blk_left == 0) {
        png_block_close();
        png_block_open();
    }
    pw_byte(b);
    pw_a += b;
    pw_b += pw_a;
    if (++pw_an == 4000u) { pw_a = mod65521(pw_a); pw_b = mod65521(pw_b); pw_an = 0; }
    png_blk_left--;
    png_raw_left--;
}

static void png_rgb5(uint32_t p) {                     /* 将一个 RGBA5551 像素转换为三个字节 */
    uint32_t r = p >> 11, g = (p >> 6) & 31u, b = (p >> 1) & 31u;
    png_raw((r << 3) | (r >> 2)); png_raw((g << 3) | (g >> 2)); png_raw((b << 3) | (b >> 2));
}

/* 读取一行像素：普通模式从 RAM 非缓存段读取（与 VI 看到的数据一致）；借用模式下，hook 所在区域的数据从本次访问的暂存区读取
 *（《Rush 2049》的记忆卡画面使用位于 RAM 高端的高分辨率缓冲区）。 */
static const uint8_t *shot_row(uint32_t phys, uint32_t bytes) {
    if (!borrowed_mode() || (phys >= BORROW_HI) || ((phys + bytes) <= BORROW_LO)) {
        return (const uint8_t *)(0xA0000000u | phys);
    }
    uint8_t *d = (uint8_t *)(0xA0000000u | ((uint32_t)(uintptr_t)bounce_buf & 0x1FFFFFFFu));
    uint32_t below = (phys < BORROW_LO) ? (BORROW_LO - phys) : 0u;
    const vu32 *src = (const vu32 *)(0xA0000000u | phys);
    for (uint32_t i = 0; i < below; i += 4u) {
        uint32_t v = src[i / 4u];
        d[i] = (uint8_t)(v >> 24); d[i + 1u] = (uint8_t)(v >> 16); d[i + 2u] = (uint8_t)(v >> 8); d[i + 3u] = (uint8_t)v;
    }
    uint32_t rest = bytes - below;
#if SC64SS_CARD_DIRECT
    if (rest) {                           /* 卡带借用模式：先将暂存文件扇区读入窗口，再复制所需字节 */
        uint32_t off = phys + below - BORROW_LO, s0 = off / 512u, cnt = (off % 512u + rest + 511u) / 512u;
        if (!cd_stash_sec || (cnt > CD_WIN_SECTORS) ||
            !sc64_command_long(SC64_CMD_SD_SECTOR_SET, cd_stash_sec + s0, 0, CMD_TIMEOUT_TICKS) ||
            !sc64_command_long(SC64_CMD_SD_READ, CD_WIN_PI, cnt, SD_XFER_TIMEOUT_TICKS) ||
            !pi_dma((uint32_t)(uintptr_t)bounce_buf + below, CD_WIN_PI + (off % 512u), rest, 0u)) pw_ok = 0;
        cd_next_sec = 0;
    }
#else
    if (rest && !pi_dma((uint32_t)(uintptr_t)bounce_buf + below, STASH_PI + (phys + below - BORROW_LO), rest, 0u)) pw_ok = 0;
#endif
    return d;
}

/* 将显示画面编码为 PNG 并写入卡带画面暂存区；编码长度保存在 shot_len。 */
static uint32_t shot_capture(void) {
    struct ov_screen s;
    char stamp[24];
    uint32_t date = 0, time = 0;
    ov_screen_read(&s);
    if (!ov_screen_ok(&s) || (s.vis & 1u)) return ST_BAD_ARGS;
    uint32_t w = s.vis, h = borrowed_mode() ? s.height_all : s.height, phys = s.fb & 0x00FFFFFFu;
    uint32_t rowb = w * s.bpp, stride = s.width * s.bpp;
    if ((rowb > sizeof(bounce_buf)) || (phys + stride * h > 0x00800000u)) return ST_BAD_ARGS;
    ov_stamp_now(&date, &time);
    if (!rom_write_set(1u)) return ST_NO_ROM_WRITE;
#if SC64SS_CARD_DIRECT
    /* 卡带直连模式：生成 PNG 时直接写入截图文件的空闲位置（随后由 sd_write_begin_shot 写入头部）；先加载运行表并验证文件标记。 */
    if (!hook_cfg.shot_sectors || !shot_room()) return ST_NO_ROOM;
    cd_next_sec = 0;
    if (!sd_ensure_init() || !sd_load_runs_at(CD_SHOT_TABLE_PI) || !sd_verify_shot()) return ST_SD_FAIL;
    cd_next_sec = 0;
    pw_dst = hook_cfg.shot_fill;
#else
    pw_dst = FRAME_STASH_PI;
#endif
    pw_fill = 0; pw_total = 0; pw_len = 0; pw_ok = 1;
    pw_a = 1; pw_b = 0; pw_an = 0;
    pw_byte(0x89u); pw_byte(0x50u); pw_byte(0x4Eu); pw_byte(0x47u); pw_byte(0x0Du); pw_byte(0x0Au); pw_byte(0x1Au); pw_byte(0x0Au);
    pw_chunk_open("IHDR", 13u);
    pw_be32(w); pw_be32(h); pw_byte(8u); pw_byte(2u); pw_byte(0); pw_byte(0); pw_byte(0);   /* 8 位 RGB */
    pw_chunk_close();
    if (date) {                                        /* 用于文件名的卡带时钟 */
        ov_stamp_text(stamp, date, time);              /* 日期格式：20YY-MM-DD HH:MM */
        uint32_t n = 0;
        while (stamp[n]) n++;
        pw_chunk_open("tEXt", 14u + n + 3u);
        const char *k = "Creation Time";
        for (uint32_t i = 0; i < 14u; i++) pw_byte((uint32_t)(uint8_t)k[i]);   /* 关键字及其结尾的 NUL */
        for (uint32_t i = 0; i < n; i++) pw_byte((uint32_t)(uint8_t)stamp[i]);
        pw_byte(':'); pw_byte('0' + ((time >> 4) & 0xFu)); pw_byte('0' + (time & 0xFu));   /* 秒（BCD 编码） */
        pw_chunk_close();
    }
    png_raw_left = h * (1u + 3u * w);
    png_first = 1u;
    png_block_open();
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *row = shot_row(phys + y * stride, rowb);
        png_raw(0);                                    /* 无滤镜 */
        if (s.bpp == 2u) {
            const vu32 *src = (const vu32 *)row;
            for (uint32_t x = 0; x < w; x += 2u) {
                uint32_t v = *src++;
                png_rgb5(v >> 16);
                png_rgb5(v & 0xFFFFu);
            }
        } else {
            const vu32 *src = (const vu32 *)row;
            for (uint32_t x = 0; x < w; x++) {
                uint32_t v = *src++;
                png_raw(v >> 24); png_raw((v >> 16) & 0xFFu); png_raw((v >> 8) & 0xFFu);
            }
        }
    }
    png_block_close();
    pw_chunk_open("IEND", 0);
    pw_chunk_close();
    pw_flush(1u);
    rom_write_set(0);
    if (!pw_ok) return ST_DMA_FAIL;
    shot_len = pw_len;
    return ST_OK;
}

/* 常驻 hook 的组合键服务检测到截图键轻按。 */
static void shot_request(void) {
    if (shot_state || st_pending || snap_active) return;
    if (!hook_cfg.shot_sectors) {
        feedback_show("没有截图文件");
        return;
    }
    if (!shot_room()) {
        feedback_show("截图空间已满");    /* 下次进入菜单时会清空截图文件 */
        return;
    }
    if (((sd_state == 1u) && (sd_kind == 1u)) || sd_shot_pending) {
        feedback_show("截图处理中");     /* 暂存区仍保存着上一张截图 */
        return;
    }
    shot_state = 1u;
    shot_ticks = 0;
}

/* 截图时机按 state_service 的规则选择：必须是异常，且只有 RCP 中断线挂起；若游戏正在等待 Compare 匹配，必须让该中断正常送达
 *（冻结结束时会重新设置 Compare，若吞掉已到期的匹配则游戏会丢失该事件）。游戏启用的中断中只能有 VI、SP 或 DP 单独挂起，
 * 同时 PI 和 SI 必须空闲。画面复制 DMA 完成时会清除 PI 中断线：若在游戏自己的 DMA 完成异常中截图，或 PI 中断已挂起时截图，
 * 复制操作会吞掉游戏线程正在等待的完成事件，导致该线程永远无法唤醒。音频引擎会在每次暂停后通过 DMA 突发式传输采样数据，
 * 连续快速截图时很快就会遇到此类异常，进而导致音乐或游戏停止。返回捕获时机的中断类型（MI_INTR_VI、_SP 或 _DP）；无合适时机时返回 0。 */
#define SHOT_WAIT_MAX   120u     /* 最多等待 120 个 VI tick；超时后取消截图并显示提示 */
static uint32_t shot_moment(void) {
    uint32_t cz = c0_cause();
    if ((cz & CAUSE_EXC_MASK) != 0) return 0;
    uint32_t ip = cz & 0xFF00u;
    if (!(c0_status() & (1u << 15))) ip &= ~(1u << 15);
    if (ip != CAUSE_IP2_RCP) return 0;
    uint32_t mi = MI_INTERRUPT & MI_INTR_MASK & 0x3Fu;
    if ((mi != MI_INTR_VI) && (mi != MI_INTR_SP) && (mi != MI_INTR_DP)) return 0;
    if ((PI_STATUS & 3u) || (SI_STATUS & 3u)) return 0;
    return mi;
}


/* 在安全时机截图：优先等帧边界，之后也接受 RSP/RDP 完成时机（《Perfect Dark》每次 VI 时 RCP 都忙）。还要确保当前显示画面上
 * 没有提示文字（每次异常都会检查，因此可在提示文字绘制到新缓冲区之前捕获该缓冲区）。 */
static void shot_service(void) {
    if (shot_state != 1u) return;
    uint32_t mi = shot_moment();
    if (mi && (mi != MI_INTR_VI) && (shot_ticks < STATE_PREFER_VI)) mi = 0;
    if (!mi) {
        if (shot_ticks > SHOT_WAIT_MAX) {
            shot_state = 0;
            crumb(0x69u, ST_TIMEOUT, shot_ticks);
            feedback_show("截图失败");
        }
        return;
    }
    uint32_t o = VI_ORIGIN_REG & 0x00FFFFFFu;
    if (msg_ticks && (shot_ticks < 4u) && (fb_same_buffer(o) == fb_drawn)) return;
    vi_frz_begin(mi == MI_INTR_VI);                   /* VI 中断时按游戏原计划选择目标场 */
    uint32_t r = shot_capture();
    vi_frz_end();
    shot_state = 0;
    crumb(0x69u, r, shot_len);
    if (r != ST_OK) {
        feedback_show("截图失败");
        return;
    }
    if (!sd_write_begin_shot(shot_len)) {
        crumb(0x6Au, sd_last_error, hook_cfg.shot_count);
        feedback_show("截图失败");
        return;
    }
    feedback_show("截图已保存");
}

/* 借用模式：截图轻按请求由监视器传入（op 7）；在本次访问内完成截图并将数据写入存储卡。不会显示提示，因为访问结束后没有 hook 留下绘制文字。 */
static uint32_t shot_borrow(void) {
    if (!shot_room()) {
        crumb(0x69u, ST_NO_ROOM, hook_cfg.shot_count);
        return ST_NO_ROOM;
    }
    vi_frz_begin(1u);
    uint32_t r = shot_capture();
    vi_frz_end();
    crumb(0x69u, r, shot_len);
    if (r != ST_OK) return r;
    if (!sd_write_begin_shot(shot_len)) {
        crumb(0x6Au, sd_last_error, hook_cfg.shot_count);
        return ST_SD_FAIL;
    }
    return ST_OK;
}

/* 单次借用：同步执行监视器请求的操作。 */
static void borrow_run(void) {
    uint32_t op = BORROW_REQ & 0xFFu;
    borrow_mi = (BORROW_REQ >> 8) & 0x3Fu;   /* 监视器捕获的时机（mt_trigger） */
    uint32_t cause = c0_cause();
    uint32_t c_in = c0_count(), cmp_in = c0_compare();   /* 捕获时游戏的时钟 */
    uint32_t slot0 = hook_cfg.cur_slot, shot_fill0_in = hook_cfg.shot_fill;
    BORROW_REQ = 0;
    borrow_epilogue = MONITOR_KSEG1_CUR;  /* +0：mon_epilogue */
#if SC64SS_CARD_DIRECT
    /* 首先将显示切换到 hook 区域之外的缓冲区：下方代码会从存储卡读取每个槽位的头部（耗时数十毫秒）；切换前，当前显示缓冲区中
     * 位于 hook 区域的扫描行会显示 hook 自身数据（《Pokemon Stadium 2》战斗画面的顶部或底部曾在打开面板时出现噪声条）。切换时
     * 只读取 VI 寄存器和监视器历史记录；打开面板（op 3）时始终执行，恢复启动最终会转为读档（op 4）。 */
    if ((op == 1u) || (op == 2u) || (op == 3u) || (op == 4u) || (op == 7u)) bufsw_begin(op == 3u);
#endif
    crumb(0x60u, op, BORROW_GUARD);
    if (ensure_unlocked()) {
        dbg_unlock_ok++;                  /* state_queue 要求卡带至少响应过一次 */
    } else {
        crumb(0x61u, 0, 0);
#if SC64SS_CARD_DIRECT
        bufsw_end();
#endif
        return;
    }
#if SC64SS_CARD_DIRECT
    cd_tables_init();                     /* 从镜像恢复配置，根据文件重建索引并读取暂存文件扇区 */
#endif
    if (op == 4u) {                       /* 恢复挂起的存档，与常驻 hook 的恢复流程相同 */
        uint32_t slot = hook_cfg.resume_card;   /* 存储卡槽编号 + 1（菜单在文件中找到恢复标记） */
        if (!slot || (slot > card_count())) {
#if SC64SS_CARD_DIRECT
            bufsw_end();
#endif
            return;
        }
        hook_cfg.cur_slot = slot - 1u;
        resume_pending = slot;
        op = 2u;
    }
    pak_ctl_load();                   /* 读取虚拟记忆卡修补位置指令，供存档复制和 op 6 使用 */
    if (op != 6u) {                   /* 记忆卡专用借用不响应 PC 请求；待处理请求保留在卡带上，之后由监视器启动 */
        borrow_pc = hook_cfg.pc_req;  /* 若本次借用由 PC 请求触发，则在结束时回复 */
        AI_DG_KICK((hook_cfg.pc_req >> 8) & 0xFu);
        hook_cfg.pc_req = 0;          /* 避免写回配置块后重复执行该请求 */
    }
#if !SC64SS_CARD_DIRECT
    if ((op == 1u) || (op == 2u) || (op == 3u) || (op == 7u)) bufsw_begin((op == 3u) && SC64SS_CARD_DIRECT);   /* 显示切换到 hook 区域之外的缓冲区；卡带直连模式下面板始终切换 */
#endif
    uint32_t pc_status = ST_OK;
    if (op == 5u) {
#if SC64SS_CARD_DIRECT
        pc_status = ST_BAD_ARGS;      /* PC 请求将原始画面写入卡带槽：此模式没有卡带槽 */
#else
        pc_status = shot_take();      /* PC 请求截图：不经过存档状态流程 */
#endif
        crumb(0x64u, pc_status, hook_cfg.pc_shot);
    } else if (op == 7u) {
        pc_status = shot_borrow();    /* 截图键或 PC 请求：将画面写入存储卡 */
    } else if (op == 6u) {
        pc_status = pak_borrow();     /* 虚拟记忆卡服务：安装修补位置并镜像到存储卡 */
        crumb(0x65u, pc_status, tramp_state);
    } else if (op == 1u) {
        if ((borrow_pc & 0xFF00u) == 0x5700u) {
            st_view_live = 1u;        /* PC 的拍照暂停请求附加在存档操作中 */
        }
        state_queue(STATE_OP_SAVE);
    } else if (op == 2u) {
        if ((borrow_pc & 0xFF00u) == 0x5600u) {
            st_view = 1u;             /* PC 的查看请求附加在读档操作中 */
        }
        state_queue(STATE_OP_LOAD);
    } else if (op == 3u) {
        state_queue(STATE_OP_MENU);
    } else {
        return;
    }
    /* 监视器会在干净的 VI 时机触发（RCP 空闲，且只有 VI 中断挂起），因此通常第一次检查就会启动操作；短暂等待用于处理例外情况。 */
    uint32_t t0 = c0_count();
    while (st_pending) {
        state_service(cause);
        if (!st_pending) break;
        if ((c0_count() - t0) > 46875u * 2000u) {
            state_done(ST_TIMEOUT);
            break;
        }
        exit_wait_ms(1u);
    }
    /* 等待存档完成写入 SD 镜像 */
    t0 = c0_count();
    while ((sd_state == 1u) || sd_pending_slot || sd_shot_pending) {
        sd_service();
        if ((c0_count() - t0) > 46875u * 30000u) break;
        exit_wait_ms(1u);
    }
    rom_write_set(0);
    if ((hook_cfg.cur_slot != slot0) || (hook_cfg.shot_fill != shot_fill0_in)) {
        /* 将面板选择的槽位或截图文件的空闲位置写回暂存副本，供下次访问继续使用（本次访问的静态变量不会保留）。 */
#if SC64SS_CARD_DIRECT
        const uint32_t *cw = (const uint32_t *)&hook_cfg;
        for (uint32_t i = 0; i < CFG_WORDS; i++) {
            pio_write(CD_CFG_MIRROR + 4u * i, cw[i]);
        }
#else
        if (rom_write_set(1u)) {
            dcache_writeback_all();
            pi_dma((uint32_t)(uintptr_t)&hook_cfg, HOOK_STAGING_PI + ((uint32_t)(uintptr_t)&hook_cfg - 0x807D0000u), sizeof(hook_cfg), 1u);
            rom_write_set(0);
        }
#endif
    }
    /* 恢复游戏时钟，使整个借用过程仿佛从未发生。状态流程中的冻结（vi_frz_end）只隐藏自身耗时；借用模式下必须等存档完整镜像到 SD
     * 后才能归还 RAM，这期间游戏暂停而 Count 仍在运行，可能持续一秒以上。《Episode I Racer》会按该时间差积分物理状态，曾在每次
     * 存档后让飞船向前瞬移；截图也会产生同样的时钟偏移。将 Count 和 Compare 恢复到借用开始时（监视器在进入和退出收尾时记录的时间
     * 差最多几帧）。读档不会执行到此处。 */
    c0_set_count(c_in + 400u);
    c0_set_compare(cmp_in);
    bufsw_end();
    borrow_pc_ack(((op == 5u) || (op == 7u) || ((op == 3u) && (borrow_pc & 0xFF00u))) ? pc_status : st_last_status);
    crumb(0x62u, st_last_status, sd_state);
}

void hook_tick(void) {
    if (reentry) {
        if (!reentry_marked) {
            reentry_marked = 1;
            crumb(0xEEu, c0_cause(), c0_epc());
        }
        return;
    }
    reentry = 1;
    TR_STAGE = 3; /* DIAG: C entered */
    dbg_entries++;
    if (borrowed_mode()) {
        /* 在监视器执行卡带取指和传输、覆盖这些寄存器之前，先保存游戏的 PI 地址寄存器
         *（lowpage.S 中向量页 0x1D0/0x1D4 处的指令）。 */
        pi_saved_dram = *(vu32 *)0x800001D0u;
        pi_saved_cart = *(vu32 *)0x800001D4u;
    } else {
        pi_saved_dram = PI_DRAM_ADDR;
        pi_saved_cart = PI_CART_ADDR;
    }
    si_saved_dram = SI_DRAM_ADDR;
#if AI_REPLAY
    if (borrowed_mode()) {
        /* 监视器在借用开始时将其保存到 CTX+0x234；经过暂存和 hook 自身传输后，少量音频 DMA 已经消耗 */
        pio_read(0xA0000000u | (CTX_PI_CUR + 0x234u), &ai_moment);
        pio_read(0xA0000000u | (CTX_PI_CUR + 0x23Cu), &ai_rate_bytes);   /* 以及监视器计时得到的 DMA 消耗量（mon_airate） */
        pio_read(0xA0000000u | (CTX_PI_CUR + 0x240u), &ai_rate_ticks);
    } else {
        ai_moment = (AI_STATUS & (AI_REC_FULL | AI_REC_BUSY)) | AI_REC_VALID | (AI_LEN & 0x3FFFFu);   /* 游戏留下的音频 FIFO 状态 */
        ai_rate_bytes = 0;
        ai_rate_ticks = 0;
    }
#endif
    pi_touched = 0;
    si_touched = 0;

    cart_stalled = 0;

    if (borrowed_mode()) {
        borrow_run();                     /* 卡带监视器为执行单项操作而进入 hook */
        goto out;
    }


    {
        uint32_t cz = c0_cause();
        if (((cz & CAUSE_EXC_MASK) != 0) && (((cz >> 2) & 0x1Fu) != 11u)) {
            flt_cause = cz;          /* 诊断：游戏异常（非延迟启用 FPU） */
            flt_epc = c0_epc();
            flt_bad = c0_badvaddr();
            flt_count = c0_count();
            flt_n++;
            if (flt_n <= 8u) {
                crumb(0xFAu, flt_epc, cz);   /* 本次启动最初几次异常：崩溃后可从 BRAM 读取 */
            }
        }
        state_service(cz);           /* v6：等待中的存档/读档使用第一个安全的 RCP 中断时机 */
        if (ai_measure_pending && !st_pending && !vi_frz_frozen && (AI_STATUS & 0x40000000u) && (AI_LEN_REG >= 1536u)) {
            ai_measure_now();        /* 慢动作音频：测量一次游戏的采样率 */
        }
        if (((cz & CAUSE_EXC_MASK) == 0) && (cz & CAUSE_IP2_RCP) && (MI_INTERRUPT & (1u << 1))) {
            pad_si_tick();           /* 游戏的手柄数据块刚刚传输完成 */
        }
    }

    {
        SEC_T0();
        shot_service();                  /* 处理截图请求：在画面上绘制提示前捕获当前显示画面 */
        feedback_service();              /* 将提示绘制到刚刚成为显示缓冲区的画面 */
        SEC_END(dbg_sec_fb);
    }


    uint32_t cause = c0_cause();
    dbg_last_cause = cause;
    if ((cause & CAUSE_EXC_MASK) != 0) goto out;   /* not an interrupt */
    if (cause & CAUSE_IP4_PRENMI) {
        /* 按下复位键：不干预复位流程；在数据缓冲区 +0x1EFC 写入“RSET”，供菜单启动时读取并清除。菜单的“复位按钮”设置可能会
         * 在之后重新启动游戏；上电启动时此处不会留下标记。 */
        pio_write(BRAM_BASE + 0x1EFCu, 0x52534554u);
        goto out;
    }
    if (!(cause & CAUSE_IP2_RCP)) goto out;        /* RCP 中断线未挂起 */
    dbg_last_mi = MI_INTERRUPT;
    if (!(dbg_last_mi & MI_INTR_VI)) goto out;     /* 不是 VI 中断 */

    uint32_t now = c0_count();
    if ((now - last_count) < RATE_LIMIT_TICKS) goto out;
    last_count = now;
    if (epoch == 0) {
        epoch = (now | 1u);
    }
    ticks++;
#if AI_REPLAY
    {   /* 游戏常用音频缓冲区长度：记录观察到的最大剩余长度，并缓慢衰减 */
        uint32_t l = AI_LEN & 0x3FFFFu;
        if (l > ai_len_typ) ai_len_typ = l; else if (!(ticks & 63u)) ai_len_typ -= ai_len_typ >> 3;
    }
#endif
    vi_fld_record();                                 /* 记录游戏为刚结束的场写入的 VI 寄存器 */
    dbg_gate_pass++;
    TR_STAGE = 4; /* DIAG: VI gate passed */
    cart_stalled = 0; /* 每个 tick 都重新尝试访问卡带 */
    pad_vi_refresh();                                /* 为 SI 完成不会触发异常的游戏，读取上次传输数据块中的按键 */
    combo_service();                                 /* v6：处理存档/读档/菜单组合键（手柄数据在 SI 时读取） */
    if (shot_state) shot_ticks++;
    {
        SEC_T0();
        feedback_tick();
        SEC_END(dbg_sec_fb);
    }
    speed_hold();                                    /* 慢动作/逐帧模式：游戏在此处等待 */


    dbg_last_pi = PI_STATUS;
    if (dbg_last_pi & 3u) goto out; /* 游戏正在执行 PI 操作：暂不访问卡带 */
    {
        SEC_T0();
        sd_service();               /* 若有 SD 镜像则继续处理。只在此处执行：此前在游戏处理程序中轮询会等待游戏自身传输
                                     *（《Turok 2》流式读取时每帧最多阻塞 2 ms），导致镜像操作表现为卡顿 */
        SEC_END(dbg_sec_sd);
    }

    uint32_t unlocked;
    {
        SEC_T0();
        unlocked = ensure_unlocked();
        SEC_END(dbg_sec_ul);
    }
    if (!unlocked) {
        dbg_unlock_fail++;
        goto out;
    }
    dbg_unlock_ok++;
#if SC64SS_CARD_DIRECT
    cd_tables_init();                /* 从闪存加载一次索引和截图头部 */
#endif

    {
        SEC_T0();
        vpak_service();              /* 虚拟 Controller Pak：启动时加载，有修改时写回 */
        SEC_END(dbg_sec_vp);
    }
    if (!resume_done && hook_cfg.resume_card && !st_pending && !snap_active &&
        (((ticks >= 60u) && pad_valid) || (ticks >= 600u))) {
        /* 恢复挂起的存档（菜单在槽位文件中找到恢复标记）：等游戏启动并开始轮询手柄后再像组合键读档一样加载，
         * 至少等待 1 秒、最多 10 秒，以便游戏完成硬件初始化。 */
        resume_done = 1;
        uint32_t slot = hook_cfg.resume_card - 1u;
        if (slot < card_count()) {
            hook_cfg.cur_slot = slot;
            resume_pending = slot + 1u;
            state_queue(STATE_OP_LOAD);
        }
    }
    /* 此处保持 ROM 写入关闭；仅在冻结或快照期间调用 rom_write_set(1) */

out:
    TR_STAGE = 5; /* DIAG: C leaving */
    if (vi_frz_ended) {
        vi_resume_align();        /* 游戏的 VI 处理程序应在垂直消隐期运行，而非帧中途 */
    }
    if (pi_touched && pi_wait()) {
        PI_DRAM_ADDR = pi_saved_dram;
        PI_CART_ADDR = pi_saved_cart;
    }
    if (si_touched && !(SI_STATUS & 3u)) {
        SI_DRAM_ADDR = si_saved_dram;
    }
    reentry = 0;
}

#include "ff_view.c"      /* 冻结画面查看器：加载存档后可选择 VIEW（需放在其所有依赖之后） */
