/* SC64SS 存档状态钩子：在真实 N64 上的异常上下文中运行。
 *
 * 游戏每次发生异常时都会从 entry.S 到达这里，此时 Datel 引擎
 * （由菜单的启动修补器安装）已应用其代码。硬性规则：
 *   - EXL=1：我们运行期间游戏处于冻结状态；其他任何东西都无法发起 PI 操作。
 *   - 绝不触发异常：只解引用已验证的 KSEG0/KSEG1 RDRAM 和已知的
 *     KSEG1 I/O；不使用 FPU、除法/取模、libc，也不使用我们自己的栈之外的栈。
 *   - 仅在 PI_STATUS 空闲时才触碰 PI 总线，并带超时；如果
 *     卡带卡住，本次节拍就退出，而不是阻塞游戏。
 *   - 只在 VI 中断时做实际工作，并限制频率，因此开销在空闲时保持
 *     几微秒，活跃时也远低于一帧。
 *
 * 功能：监视手柄上的保存/读取/面板组合键（从游戏中
 * RAM 里的 joybus 块读取），通过卡带的 SDRAM（下方的状态引擎）捕获和恢复
 * 整机状态，将其镜像到 SD 卡，
 * 绘制面板和反馈文本（ss_overlay.c），并在
 * 游戏冻结期间保持画面稳定（VI 场服务）。
 */

#include <stdint.h>

/* 例程在 RAM 常驻时期留下的开发附加功能（冻结表、滑行、pak
 * 跟踪及其邮箱命令）：除非明确要求，否则也不会编入开发构建，
 * 因为该 blob 距离其 128 KiB 驻地只剩几 KiB */
/* SC64SS_CARD_DIRECT=1（build.sh；hook64 blob）：针对填满
 * 卡带 SDRAM（64 MiB）的 ROM 的直连卡模式。暂存副本和启动表位于卡带闪存中，
 * 索引和截图头在 RAM 中，状态和截图直接从 RAM 经数据缓冲区
 * 写入卡上的文件，期间游戏保持冻结：不使用卡带槽位、不镜像、
 * 不借用放置位置（始终常驻），也不使用虚拟 pak。其余部分与同一 blob 相同。 */
#ifndef SC64SS_CARD_DIRECT
#define SC64SS_CARD_DIRECT 0
#endif
/* AI_REPLAY：保存时记录音频接口在此刻的 FIFO（状态头 vi[14]：
 * 有效位、满、忙、正在播放的 DMA 的剩余长度；vi[15]：游戏通常的
 * 缓冲区长度，来自常驻节拍），读取时以相同长度的静音代替固定块
 * 进行重放：忠实的恢复。构建它是为了追查 Pokemon Stadium
 * 2 在读取流式场景后声音死亡的问题（探针：52 秒内每个节拍都空闲）；结果
 * 发现当时仍有卡带传输在运行，而“借用时刻”规则从未检查这一点
 * （monitor.S mt_why，现在为原因 8），重放本身在那里没有改变任何东西。
 * 目前仅用于直连卡构建：普通 blob 已满（先要修改 .bss）。 */
#define AI_REPLAY       SC64SS_CARD_DIRECT
#define AI_REC_VALID    0x20000000u
#define AI_REC_BUSY     0x40000000u
#define AI_REC_FULL     0x80000000u
#if SC64SS_CARD_DIRECT
#define CD_UNUSED __attribute__((unused))   /* 本模式从不调用的卡带槽路径例程 */
#else
#define CD_UNUSED
#endif

typedef volatile uint32_t vu32;
typedef volatile uint16_t vu16;

#define MI_INTERRUPT    (*(vu32 *)0xA4300008u)
#define PI_STATUS       (*(vu32 *)0xA4600010u)

#define BRAM_BASE       0xBFFE0000u
#define VIHIST_BRAM     0xBFFE0EE0u  /* 借用模式：VI 显示过的最后三个帧缓冲区，由
                                      * 监视器的节拍保存（monitor.S VIHIST：+0 为最新，+4、+8；+0xC 为 'VIH1'）：
                                      * 当屏幕上的缓冲区伸入我们的驻地时，面板使用另一个缓冲区 */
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

/* v6：存档状态引擎检查、丢弃并重新引发的 RCP 状态。 */
#define SP_STATUS       (*(vu32 *)0xA4040010u)
#define SP_SEMAPHORE_REG (*(vu32 *)0xA404001Cu)
#define SP_PC_REG        (*(vu32 *)0xA4080000u)
#define SP_HALT         (1u << 0)
#define SP_DMA_BUSY     (1u << 2)
#define SP_DMA_FULL     (1u << 3)
#define SP_CLR_INTR     (1u << 3)  /* 写 */
#define SP_SET_INTR     (1u << 4)  /* 写 */
#define DPC_START       (*(vu32 *)0xA4100000u)
#define DPC_END         (*(vu32 *)0xA4100004u)
#define DPC_CURRENT     (*(vu32 *)0xA4100008u)
#define DPC_STATUS      (*(vu32 *)0xA410000Cu)
#define DPC_CLR_XBUS    (1u << 0)  /* 写：命令来自 RDRAM */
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

#define SC64_V2_ID      0x53437632u /* "SCv2" */
#define KEY_RESET       0x00000000u
#define KEY_UNLOCK_1    0x5F554E4Cu
#define KEY_UNLOCK_2    0x4F434B5Fu

#if AI_REPLAY
#define HOOK_VERSION    15u /* （直连卡）15 = 此刻音频接口的速率，位于 rcp[4]：'AR' << 16 | AI_DACRATE 的值，来自监视器对借用第一瞬间正在播放的 DMA 的计时（0：未计时；该寄存器只写），读取时再次设置；其余如下 */
#else
#define HOOK_VERSION    14u /* 在每个状态头中：14 = 此刻音频接口的 FIFO，位于 vi[14]（AI_REC_*：有效、满、忙、剩余长度），游戏通常的缓冲区长度位于 vi[15]，读取时作为静音重放（AI_REPLAY 构建会记录它们；之前 vi[14] = 0）；13 = 该时刻对于发送全同步的游戏来说 RDP 管道空闲（读取一个在管道忙时捕获的较旧状态时，会运行该帧的同步）；12 = 保持期间排空的时刻（reraise_sp：RR_HOLD，期间挂起在位 0/1 中的线路，RR_RSP_RUN = RSP 从其状态等待处继续运行）；11 = RSP 的标量寄存器（rsp_gpr：libdragon 游戏的队列在其位置中休眠）；10 = RSP 的存储器和 PC 作为区域 1；9 = RDP 的命令指针和 SP_PC（rcp[]）；8 = 格式 v2（头在前）；7 = PI/SI 地址
                            * 寄存器、RCP 状态和状态携带的时钟；6：最初的状态 */
#endif

#define ST_OK           0u
#define ST_BAD_CMD      2u
#define ST_BAD_ARGS     3u
#define ST_CART_STALL   4u
#define ST_BUSY         5u
#define ST_DMA_FAIL     6u
#define ST_NO_ROM_WRITE 7u
#define ST_NO_STATE     8u /* v6：槽位中没有任何状态 */
#define ST_BAD_STATE    9u /* v6：状态属于另一个 ROM */
#define ST_TIMEOUT      10u /* v6：在 STATE_WAIT_MAX 帧内没有干净时刻 */
#define ST_NO_ROOM      12u /* 截图：最后一个槽位之上没有卡带空间（11 = ST_SD_FAIL） */
#define ST_NEEDS_RESIDENT 13u /* 一个在开启慢动作时保存的状态（7.75 MiB 映像），却在关闭时被请求：它
                               * 需要常驻钩子来读取（借用恢复的线程中途世界会冻结） */

/* ROM 之上的卡带 SDRAM（PI 地址）。build.sh 将这些导出给菜单
 * （hook_blob.h），菜单根据 ROM 大小布置槽位表：
 *   ROM 末尾（1 MiB 对齐） .. 0x13F60000  状态槽位，每个 STATE_SLOT_LEN
 *   0x13F60000 .. 0x13F80000  钩子的暂存副本（启动修补器和
 *                             重装存根将其复制到 RDRAM；blob <= 128 KiB，
 *                             其 RDRAM 驻地为 0x807D0000..0x807F0000）
 *   0x13F80000 .. 0x13F81000  截图文件的区段表（SHOT_TABLE_PI，菜单写入它）
 *   0x13F81000 .. 0x13F82000  截图文件的头块（SHOT_HDR_PI：菜单在
 *                             启动时写入，钩子保持其计数和条目并将其复制到文件）
 *   0x13F82000 .. 0x13F90000  卡槽的扇区映射（SLOT_MAPS_PI：'SLM1'、N、N 个偏移
 *                             字，然后是打包的映射；菜单在启动时写入它们）
 *   0x13F90000 .. 0x13F90010  借用 RAM 模式：pak 存根到监视器服务器的跳板（位于
 *                             64 KiB 边界：一条 lui 即可到达；pak_stub_place 写入它）
 *   0x13F90010 .. 0x13F91000  （空闲）
 *   0x13F91000 .. 0x13F92000  卡槽索引（SLOT_INDEX_PI：菜单在启动时从
 *                             文件写入，钩子在游戏内保持它）
 *   0x13F92000 .. 0x13F96000  文件头部，用于面板缩略图；删除标记扇区
 *                             （SLOT_SCRATCH_PI）
 *   0x13F96000 .. 0x13FA0000  （空闲）
 *   0x13FA0000 .. 0x13FA3000  libdragon ROM 的启动：存根、修补器的副本、引擎的副本（cheats.h）
 *   0x13FA3000 .. 0x13FA4000  虚拟 Controller Pak 的块 CRC（VPAK_CRC_PI：每个 32 字节
 *                             块一个字；菜单在启动时计算它们，监视器的写入路径保持
 *                             它们，其读取直接以它们作答，而不是从卡带运行 CRC 循环）
 *   0x13FA4000 .. 0x13FB0000  （空闲）
 *   0x13FB0000 .. 0x13FB8000  虚拟 Controller Pak 映像（32 KiB）
 *   0x13FB8000 .. 0x13FB9000  其 SD 文件的区段表（菜单写入它）
 *   0x13FB9000 .. 0x13FB9100  借用 RAM 模式：pak 的控制块（VPAK_CTL_PI）
 *   0x13FBA000 .. 0x13FBE000  借用 RAM 模式：监视器，从卡带原地运行（16 KiB：
 *                             +0x1200 为 pak 服务器，+0x2200 为读取收尾段，+0x3000 为安装器）
 *   0x13FBE000 .. 0x13FBE400  借用 RAM 模式：供监视器使用的已读取状态的 CPU 上下文
 *                             （+0x220 为跨借用保留的游戏的 Count/Compare）
 *   0x13FC0000 .. 0x13FE0000  借用 RAM 模式：钩子驻地的暂存区（128 KiB）
 *   0x13FE0000 .. 0x14000000  SC64 的 SRAM/FlashRAM 保存区域，绝不触碰
 * 槽位：ROM 不超过 8 MiB 时 7 个，不超过 16 MiB 时 6 个，32 MiB 时 4 个，40 MiB
 * （Paper Mario）时 3 个，64 MiB 时没有。 */
#define HOOK_STAGING_PI 0x13F60000u
#define HOOK_HOME_OFF   0x007D0000u /* 钩子的 RDRAM 驻地（常驻：住在这里；借用：借用它） */
#define FRAME_STASH_PI  0x13E20000u  /* 面板下方的画面：就在暂存区下方，1.25 MiB（640x480x4
                                     * 帧为 1.2 MiB；它在 0x13F80000 的 192 KiB 放不下 Racer 的
                                     * 640x237x2 缓冲区，因此从其面板保存会保留面板画面）。
                                     * 菜单会将其槽位停在此地址以下。 */
#define FRAME_STASH_LEN 0x00140000u
#define SHOT_TABLE_PI   0x13F80000u  /* 截图文件的区段表，由菜单写入 */
#define SHOT_HDR_PI     0x13F81000u  /* 其头块（4 KiB）：魔数、ROM 校验码、计数、容量、
                                     * 填充位置，然后每张截图一个条目（首扇区、长度）；菜单
                                     * 在启动时写入，钩子更新它并复制到扇区 0 */
#define SHOT_HDR_SECTORS 8u
#define SHOT_ENTRIES_MAX 508u        /* (4096 - 32) / 8 */
#define SD_MAGIC_SHOT   0x53484354u  /* "SHCT"：截图文件的头（随后是 ROM 的校验码） */
/* 卡槽：游戏的槽位列表就是它在卡上的文件，每个卡槽 n 一个，没有
 * 固定数量；卡带槽位（hook_cfg.slots，按 ROM 大小）是它们的缓存。菜单
 * 在启动时写入扇区映射和索引。 */
#define SLOT_MAPS_PI    0x13F82000u  /* 'SLM1'、N、N 个偏移字，然后是打包的映射（每个为 'SDR1'） */
#define SLOT_MAPS_LEN   0x0000E000u
#define SLOT_INDEX_PI   0x13F91000u  /* 'SLX1'、N、K、标志、LRU 计数器；+0x40 为卡带表，+0x80 为卡表 */
#define SLOT_SCRATCH_PI 0x13F92000u  /* 文件头部（16 KiB），用于面板的缩略图；删除标记扇区 */
#define CARD_SLOTS_MAX  256u
#define SLX_MAGIC       0x534C5831u  /* "SLX1" */
#define SLM_MAGIC       0x534C4D31u  /* "SLM1" */
#define SLX_LRU         0x10u
#define SLX_CART        0x40u        /* K x {卡槽 + 1（0 为空闲），lru} */
#define SLX_CARD        0x80u        /* N x {状态、日期、时间}：状态 = 头部的标志（0 为空） | (卡带槽 + 1) << 8 */
#define SLX_NONE        0xFFFFFFFFu
#define SLX_RESIDENT    0x10000u     /* 状态字的第 16 位：7.75 MiB 映像，在开启慢动作时保存 */
#define VPAK_PI         0x13FB0000u
#define VPAK_CRC_PI     0x13FA3000u  /* 块 CRC 表（monitor.S mp_read；每块一个字，4 KiB） */
#define VPAK_CTL_PI     0x13FB9000u  /* 借用模式：pak 的控制块（monitor.S PAK_CTL_*）：'VPK1'、
                                     * 状态、脏标记、bank 字节、站点方案、地址、字数，
                                     * 以及 +0x38 处的实时字：端口、是否插入（PAK_LIVE_*） */
#define MON_PAK_OFF     0x00001200u  /* 监视器的 pak 服务器（monitor.ld .pak）：RAM 存根跳转到那里 */
#define MON_EPIL_OFF    0x00002200u  /* 监视器的读取收尾段（mon_epi_load）：borrow_load_exit 跳转到那里 */
#define PAK_STUB_ADDR   0x80000060u  /* 存根在向量页中的驻地：8 个字，0x060..0x080 */
#define PAK_STUB_JR     0x80000118u  /* 其尾部（jr at / nop）：lowpage.S lp_tramp 的驻地，门控就位后废弃 */
#define PAK_DEFER_ADDR  0x800003F4u  /* 存根的延迟标志（monitor.S D_DEFER；启动时清零） */
#define MON_PAKTRAMP_PI 0x13F90000u  /* 到服务器的跳板：卡带上的 lui at / ori / jr at / nop */
#define MON_PAKTRAMP_KSEG1 (0xA0000000u | MON_PAKTRAMP_PI)
/* 借用 RAM 模式（用满 8 MiB 的游戏）：监视器从卡带原地运行；
 * 钩子的 128 KiB 驻地在此处暂存，持续一次操作的时间 */
#define MONITOR_PI      0x13FBA000u
#define MONITOR_LEN     0x00004000u
#define MONITOR_KSEG1   (0xA0000000u | MONITOR_PI)
#define STASH_PI        0x13FC0000u
#define STASH_LEN       0x00020000u
#define CTX_PI          0x13FBE000u  /* 已读取状态的 CPU 上下文，供监视器的读取收尾段使用 */
/* 直连卡模式（SC64SS_CARD_DIRECT，64 MiB ROM）：卡带的闪存（“ROM 扩展”，PI
 * 0x14000000..，从这里只读，菜单在启动时编程）将其第一个 128 KiB 块用于暂存副本，
 * 第二个块用于启动表；状态映像通过数据缓冲区中的 4 KiB 窗口流式传输
 * （BlockRAM，PI 0x1FFE0000..），每条命令 8 个扇区。 */
#define CD_STAGING_PI   0x14000000u  /* 块 0：已打补丁写入其配置的 blob（启动修补器从这里读取） */
#define CD_MAPS_PI      0x14020000u  /* 块 1：卡槽的扇区映射（'SLM1' ...，SLOT_MAPS_LEN） */
#define CD_SHOT_TABLE_PI 0x1402E000u /* 截图文件的区段表（'SDR1' ...） */
#define CD_INDEX_PI     0x1402F000u  /* 菜单构建的槽位索引（在第一节拍复制到 RAM） */
#define CD_SHOT_HDR_PI  0x14030000u  /* 菜单写入的截图文件头块（也在 RAM 中） */
#define CD_SCRATCH_TABLE_PI 0x14031000u /* FreeCam 临时文件的区段表（<checkcode>.stx，标记槽 CD_SCRATCH_N） */
#define CD_WIN_PI       0x1FFE1000u  /* 流式窗口：数据缓冲区的第二个 4 KiB（邮箱占用第一个） */
#define CD_WIN_SECTORS  8u
#define CD_CFG_MIRROR   0xBFFE0E00u  /* PC 视角的 hook_cfg（数据缓冲区中的 192 字节：视角的
                                     * 进度字和命令字位于此处，而不是暂存副本中） */
#define CD_SCRATCH_N    0xFFFFu      /* 临时文件的标记槽编号 */
/* 卡带借用放置位置（游戏使用全部 RAM 的 64 MiB ROM）：监视器位于
 * 闪存表块中，原地运行；钩子的驻地通过窗口暂存到卡上的文件
 * （monitor.S CARD_STASH；该文件的首扇区在闪存表中）；读取收尾段
 * 的上下文和 cfg 镜像位于数据缓冲区中 */
#define CD_MONITOR_PI   0x14038000u  /* 监视器的闪存驻地（16 KiB；+0x3000 必须与其同处一个 64 KiB 页） */
#define CD_MONITOR_KSEG1 0xB4038000u
#define CD_STASH_INFO_PI 0x14032000u /* 'STSH'、暂存文件的首扇区、其扇区数（256） */
#define CD_CTX_PI       0x1FFE0500u  /* 供监视器使用的已读取状态 CPU 上下文（0x23C 字节：+0x234 为 AI 字，+0x238 为 PI 线路；然后 +0x23C/+0x240 为 AI 的计时，monitor.S mon_airate） */
#define CD_CTX_KSEG1    0xBFFE0500u
#define CD_CFG_MIRROR_PI 0x1FFE0E00u /* cfg 镜像的 PI 地址（菜单在启动时写入） */
#define CD_CB_FLAGS     0xBFFE0EC0u  /* 监视器的标志字（第 0 位：卡已初始化） */
#define CD_TOKEN        1u           /* card_bind 代替卡带地址返回的值：实现体通过 st_card 执行 */
#define VPAK_LEN        0x00008000u
#define DMA_TIMEOUT_TICKS (46875u * 40u) /* 40 ms */
#define CMD_TIMEOUT_TICKS (46875u * 5u)  /* SC64 MCU 命令为 5 ms */

/* DIAG：RDRAM 中不涉及 PI 的阶段标记，由引擎跟踪在
 * 下一次异常时报告（1/2/6 由 entry.S 设置）。 */
static uint32_t tr_stage_unused;                 /* C 侧阶段标记是开发诊断（entry.S 保留自己的） */
#define TR_STAGE        tr_stage_unused

#define CAUSE_EXC_MASK  0x7Cu
#define CAUSE_IP2_RCP   (1u << 10)
#define CAUSE_IP4_PRENMI (1u << 12)
#define MI_INTR_VI      (1u << 3)

/* COUNT 以 46.875 MHz 运行：187500 个节拍 = 4 ms，93750 = 2 ms。 */
#define RATE_LIMIT_TICKS 187500u
#define PI_TIMEOUT_TICKS 93750u

static volatile uint32_t reentry = 0;
static uint32_t last_count = 0;
static uint32_t ticks = 0;
static uint32_t epoch = 0;
static uint32_t cart_stalled = 0; /* PI 超时时设置；下一节拍重试 */

static uint32_t dbg_entries = 0;
static uint32_t dbg_gate_pass = 0;
static uint32_t dbg_unlock_ok = 0;
static uint32_t dbg_unlock_fail = 0;
static uint32_t dbg_last_cause = 0;
static uint32_t flt_cause = 0, flt_epc = 0, flt_bad = 0, flt_count = 0, flt_n = 0;   /* 见到的最后一次真实故障 */
static uint32_t dbg_last_mi = 0;
static uint32_t dbg_last_pi = 0;

static uint32_t rom_write_enabled = 0; /* 由我们设置的 SC64 ROM_WRITE_ENABLE */
static uint32_t snap_active = 0;       /* 进行中的 PC 快照/上传（开发构建；否则为 0） */
static uint32_t st_pending;           /* v6：等待干净中断的保存/读取（定义见下方） */
#define SPEED_STEP      0xFFu
static uint32_t speed_div = 1;        /* 慢动作：每个游戏帧的场数（1 为正常；SPEED_STEP = 逐帧步进） */
static uint32_t speed_sel = 0;        /* 面板的选择，面板表中的索引 */
static uint32_t step_prev = 0xFFFFu;  /* 逐帧步进：我们自己的轮询看到的最后一个手柄字 */
static uint32_t step_run = 0;         /* 逐帧步进：当前步进中游戏已运行的节拍数（0：保持中） */
static uint32_t step_origin = 0;      /* ……以及开始时显示的缓冲区 */
static uint32_t step_held = 0;        /* 步进按钮被按住的轮询次数（按住重复） */
static uint32_t slow_sound = 0;       /* 慢动作声音：0 降调（DAC 随游戏减速），1 保持原样（出现间隙） */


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

static uint32_t rom_write_set(uint32_t on);   /* 见下方，与 SC64 命令一起 */

/* ---- 冻结期间的 VI ---------------------------------------------------
 * 隔行模式（Turok 2 的高分辨率）需要每场重新瞄准 VI：游戏的
 * VI 管理器会为奇场写入不同的 V_START、V_BURST、Y_SCALE 和 ORIGIN
 * （向下偏移一行），使其行落在偶场行之间。
 * 若在 2 秒冻结期间放着这些寄存器不管，会有一个场偏一行，
 * 整个保存、读取或面板期间画面以 60 Hz 上下抖动。钩子在每个 VI 中断节拍
 * 记录游戏为刚结束的场写入的寄存器组（寄存器中仍保留这些值：
 * 钩子在 VI 管理器之前运行），以 VI_CURRENT 的场位为键，方式与
 * libultra 为其表设键相同，并在游戏冻结期间为每个新场写入
 * 记录的寄存器组。ORIGIN
 * 围绕冻结时显示的缓冲区（已知
 * 完整的那个缓冲区）交替，依据是从连续两个场学到的单行偏移，
 * 这两个场显示同一缓冲区；在学到之前，两个场都显示其偶数
 * 行。每次冻结都在场开始时结束，届时游戏的 VI 处理程序
 * （恢复或读取后）预期正在运行。 */
#define VI_CTRL_SERRATE 0x40u
static uint32_t vi_fld[2][4] = {{0}};         /* [field]：V_START、V_BURST、Y_SCALE、INTR（已初始化：不使用 .bss） */
static uint32_t vi_fld_origin[2] = {0};
static uint32_t vi_fld_seen = 0;              /* 位 f：自 SERRATE 开启以来已记录 vi_fld[f] */
static int32_t vi_fld_lineoff = 0;            /* ORIGIN(场 1) - ORIGIN(场 0) */
static uint32_t vi_fld_line = 0;              /* 学到此偏移时所用的行大小 */
static uint32_t vi_frz_frozen = 0;            /* 冻结正在进行中 */
static uint32_t vi_frz_active = 0, vi_frz_base0 = 0;
static uint32_t vi_frz_prev = 0;              /* 冻结期间见到的最后一行（回绕 = 新场） */
static uint32_t vi_frz_count = 0;             /* 当前冻结期间瞄准的场数 */
static uint32_t frz_count0 = 0, frz_compare0 = 0;   /* 冻结开始时的游戏时钟 */
#if AI_REPLAY
static uint32_t ai_moment = 0;        /* 游戏留下的音频 FIFO，位于本异常入口处（AI_REC_*） */
static uint32_t frz_ai0 = 0;          /* ……冻结开始时（面板保持游戏期间音频会排空） */
static uint32_t ai_len_typ = 0;       /* 游戏通常的缓冲区长度：节拍见到的最大剩余长度，逐渐衰减 */
static uint32_t ai_len1 = 0, ai_len2 = 0;   /* 一次读取的静音：第一次 DMA 的长度，第二次的长度（0：无） */
static uint32_t ai_rate_bytes = 0, ai_rate_ticks = 0;   /* 监视器对借用第一瞬间正在播放的 DMA 的计时（CTX+0x23C/+0x240） */

/* v15：该计时得出的 AI_DACRATE 值，用于状态（'AR' << 16 | 它；0：太短无法判断，
 * 或超出范围）：按电视类型得到的控制台 AI 时钟除以速率，速率吸附到 1.5% 内的
 * 标准速率，如慢动作的测量所做（ai_measure_now），并按
 * osAiSetFrequency 的方式取整 */
static uint32_t ai_rate_word(uint32_t bytes, uint32_t ticks) {
    if ((bytes < 256u) || (bytes > 0xFFFFu) || (ticks < 46875u * 2u)) return 0u;   /* 低于 2 ms：太粗糙 */
    uint32_t q = bytes * 46875u;                         /* 每秒字节数 = 字节数 * 46,875,000 / 节拍数（Count：46.875 MHz） */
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
    uint32_t tv = *(vu32 *)0x80000300u;                  /* osTvType：0 PAL，1 NTSC，2 MPAL */
    uint32_t clock = (tv == 0u) ? 49656530u : ((tv == 2u) ? 48628316u : 48681812u);
    uint32_t d = (clock + rate / 2u) / rate;             /* 分频值；寄存器取其减一 */
    return 0x41520000u | ((d - 1u) & 0xFFFFu);
}
#endif
/* v12：保持（state_hold）。一个排空了 RSP 和 RDP 工作的垂直消隐时刻：期间挂起的
 * 线路，供头部记录，以及保持开始时的游戏时钟，
 * 冻结结束时会将其归还，好像保持是冻结的一部分。 */
#define RR_SP           1u          /* 重新引发 SP 线路（单独：该时刻属于 SP） */
#define RR_DP           2u          /* 重新引发 DP 线路（单独：该时刻属于 DP） */
#define RR_HOLD         0x10u       /* 保持期间排空的 VI 时刻；位 0/1 表示期间挂起的线路 */
#define RR_RSP_RUN      0x20u       /* RSP 停在状态等待中：它从等待的第一个字继续运行 */
#define RR_PI           0x40u       /* 直连卡：该时刻捕获了世界尚未接收的卡带传输结束（
                                     * 游戏监听的 PI 线路已置起，monitor.S mt_why）：读取时会再次引发它 */
#define RR_VI           0x80u       /* 带 RR_PI 时：VI 线路也曾置起（VI 事件属于该时刻） */
#define HOLD_TICKS      (46875u * 90u)   /* 保持最多：五帧半 */
#define HOLD_SIG_TICKS  (46875u * 4u)    /* 状态等待这么久且其线路挂起，是给 CPU 的 */
#define HOLD_TRIES      4u          /* 每次请求的保持次数；之后普通等待像以前一样超时 */
static uint32_t st_hold = 0;         /* 正在捕获的时刻的 RR_*（0：无保持） */
static uint32_t st_hold_tries = 0;
static uint32_t hold_clock = 0, hold_count0 = 0, hold_compare0 = 0;
static uint32_t rsp_loop_pc = 0;     /* RSP 被保持在状态等待中暂停：等待的第一个字 */
static uint32_t vi_frz_ended = 0;                    /* 本次节拍中有冻结结束：对齐恢复位置 */
#define DBG_VI(x)

static uint32_t vi_line_bytes(uint32_t ctrl) {
    return (*(vu32 *)(VI_BASE + 0x08u) & 0xFFFu) * (((ctrl & 3u) == 3u) ? 4u : 2u);
}

/* 在 VI 中断节拍，游戏的处理器之前 */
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

/* 像游戏在其 VI 中断时那样为场 f 瞄准 VI */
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

/* 半行计数器回绕之后：等待游戏 VI 中断触发的那个半行，
 * 以便在与游戏读取相同的相位读取场位 */
static uint32_t vi_wait_intr_line(void) {
    uint32_t intr = (vi_fld[0][3] & 0x3FFu) >> 1;
    uint32_t t0 = c0_count();
    while (((VI_CURRENT >> 1) < intr) && ((c0_count() - t0) < (46875u / 2u))) {
    }
    return VI_CURRENT;
}

/* 游戏冻结时，从每个等待循环调用：新场在游戏自己的 VI 中断
 * 本会编程它的时刻获得其寄存器组 */
static void vi_frz_service(void) {
    if (!vi_frz_active) return;
    uint32_t cur = VI_CURRENT;
    DBG_VI(if ((cur & 1u) != dbg_vi_lastbit) { dbg_vi_lastbit = cur & 1u; dbg_vi_flip = cur; })   /* 探针：场位在何处翻转 */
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

/* at_vi：冻结在 VI 中断处开始，此时游戏会编程
 * 当前场；否则在场中间，已编程完毕 */
#define AI_DG_EV(i, v)
#define AI_DG_KICK(v)

static void vi_frz_begin(uint32_t at_vi) {
    uint32_t ctrl = *(vu32 *)VI_BASE;
    vi_frz_frozen = 1;
    frz_count0 = hold_clock ? hold_count0 : c0_count();     /* 被保持的时刻：保持开始时的时钟 */
    frz_compare0 = hold_clock ? hold_compare0 : c0_compare();
#if AI_REPLAY
    frz_ai0 = ai_moment;                                    /* 该时刻的 FIFO */
#endif
    vi_frz_active = 0;
    vi_frz_base0 = 0;
    vi_frz_count = 0;
    AI_DG_EV(5, AI_DG_SNAP(AI_LEN << 8));
    if (!(ctrl & VI_CTRL_SERRATE) || (vi_fld_seen != 3u)) return;
    uint32_t cur = VI_CURRENT;
    uint32_t f_cur = (cur & 1u) ^ (at_vi ? 1u : 0u);    /* 这些寄存器所描述的场 */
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

/* 游戏保持期间的一个完整场：计数器回绕，场服务按游戏本会
 * 做的那样瞄准新场 */
static void vi_hold_field(void) {
    uint32_t t0 = c0_count();
    if (!((*(vu32 *)VI_BASE) & 3u)) {                 /* 关闭 VI：仅处理时间 */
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

/* 冻结在将要处理 VI 中断的位置结束：游戏自己的处理器
 * （恢复或读取后）从那里编程新场 */
static void vi_frz_end(void) {
    if (!vi_frz_frozen) return;
    AI_DG_EV(6, AI_DG_SNAP((vi_frz_count << 8) | 0x10u));
    rom_write_set(0);                 /* 卡带 ROM 对游戏来说重新变为只读 */
    if ((*(vu32 *)VI_BASE) & 3u) {       /* 开启 VI：有界等待计数器回绕 */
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
    /* 就游戏时钟而言，冻结从未发生：Count
     * 回到原来的位置（加上处理器消耗的几微秒），Compare
     * 也在原来的位置重新设定。否则以 osGetTime 计时的过场动画（Turok 2）
     * 会在游戏恢复时跳过冻结的时长，在面板里待一分钟就会丢失
     * 一分钟的过场动画。读取处理器会在此之后把已保存世界的时钟放回
     * （它必须最后执行：否则 Episode I Racer 的物理会
     * 在时间差上运行）。重写 Compare 还会丢弃冻结期间到期的定时器中断；
     * 它会在相同距离后再次到期。 */
    c0_set_count(frz_count0 + 400u);
    c0_set_compare(frz_compare0);
    vi_frz_frozen = 0;
    vi_frz_active = 0;
    vi_frz_base0 = 0;
    vi_frz_ended = 1u;
}

/* 等待 PI 总线空闲。PI_STATUS 本身是 RCP 寄存器，
 * 读取始终安全；位 0/1 表示 DMA/IO 忙。超时返回 0。 */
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

/* PI 会把每次 CPU 访问卡带的地址锁存到 PI_CART_ADDR
 * （实测：钩子的邮箱轮询之后该寄存器读数为 0x1FFE0014，我们的
 * BRAM 地址）。libultra 的 __osPiRawStartDma 先写 PI_DRAM_ADDR、PI_CART_ADDR，
 * 然后在中断开启的情况下单独写长度寄存器，因此一次钩子异常若
 * 落在地址写和长度写之间，就会把游戏的 DMA 发到我们的地址而不是
 * ROM。Star Fox 64 每秒以数千个 128 字节 DMA 流式传输音频，
 * 在音乐开始几秒内就撞上了这个问题（其序列播放器随后
 * 啃坏了一张标志表）。SI 也存在同样的两步操作
 * （先 SI_DRAM_ADDR，然后 PIF 地址寄存器）。
 * 所以：每次进入钩子都记录这三个地址寄存器，并在返回游戏前将它们
 * 放回；保存的状态也会携带它们。 */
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

/* DIAG：卡带写入后等待约 8.5 us，使下一次 PI_STATUS 轮询不会
 * 与 PI 的忙标志竞争（忙时发出的写入会被静默丢弃）。 */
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


/* 阶段碎屑记录在 BRAM（+0xF40）：即使钩子已经
 * 停止运行也能从 PC 读取，因此可以定位卡死位置。只在罕见事件（状态操作、SD
 * 工作、重入节拍）时写入，绝不每帧写入。 */
#define CRUMB_BASE      0xF40u
#define CRUMB_MAGIC     0x53544731u /* "STG1" */
static uint32_t reentry_marked = 0;
#define crumb(stage, a, b) ((void)0)     /* 阶段碎屑仅由 PC 工具读取 */


/* 始终重放解锁序列（已解锁时幂等，且
 * 锁定时寄存器块读作无），然后验证。 */
static uint32_t ensure_unlocked(void) {
    uint32_t id;
    if (!pio_write(SC64_KEY, KEY_RESET)) return 0;
    if (!pio_write(SC64_KEY, KEY_UNLOCK_1)) return 0;
    if (!pio_write(SC64_KEY, KEY_UNLOCK_2)) return 0;
    if (!pio_read(SC64_IDENTIFIER, &id)) return 0;
    return (id == SC64_V2_ID) ? 1u : 0u;
}

/* 运行一条 SC64 MCU 命令（寄存器已解锁）。有界等待；失败返回 0。 */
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

/* 卡带的 ROM 区域仅在我们需要时（冻结期间做状态、缩略图和帧
 * 复制，以及 PC 快照期间）才可从 N64 写入。
 * 若整个游戏期间都保持开启，针对 ROM 的防拷贝写入会生效，游戏
 * 就会知道自己并非运行在掩膜 ROM 上（Banjo-Kazooie 的开场变黑）。 */
static uint32_t rom_write_set(uint32_t on) {
    uint32_t prev;
    if (rom_write_enabled == on) return 1;
    if (!sc64_command(SC64_CMD_CONFIG_SET, SC64_CFG_ROM_WRITE_ENABLE, on, &prev)) return 0;
    rom_write_enabled = on;
    return 1;
}

/* 将每条脏 D-cache 行推入 RDRAM，使 PI DMA 看到与 CPU
 * 相同的内容（对所有 512 行执行 Index_Writeback_Invalidate；约 100 us）。 */
static void dcache_writeback_all(void) {
    for (uint32_t a = 0x80000000u; a < 0x80002000u; a += 16u) {
        __asm__ volatile("cache 0x01, 0(%0)" : : "r"(a) : "memory");
    }
}



/* ---- 存档状态（钩子 v6） --------------------------------------------------
 * 状态就是 CPU 所见的整台机器：作弊引擎之下的 RDRAM
 * （0x80000000..0x807C0000）加上被中断的 CPU 上下文（所有 GPR、HI/LO、
 * FPU、CP0 Status/EPC、Compare 倒计时、TLB）以及 MI 掩码。
 * 它在异常内（EXL=1：其他都不运行）当 RCP 没有自身工作时
 * 捕获：RSP 暂停时的 VI 或 SP 完成中断，
 * RDP/PI/SI 空闲且无其他中断挂起，因此仅 RAM 就能描述一切。
 * 读取时把映像 DMA 回来，恢复硬件位，
 * 丢弃被替换世界的挂起中断（重新引发捕获快照时的
 * SP 完成），然后直接 ERET 到已保存的
 * 上下文。
 *
 * 槽位布局（格式 v2，卡带 SDRAM PI 地址，SD 文件是前
 * STATE_IMAGE_OFF + image_len 字节的副本；docs/state-format.md）：
 *   +0x0000  头（4 KiB，最后写入，因此中断的保存永远不会带有有效魔数）
 *   +0x1000  缩略图（80x60 RGBA5551）
 *   +0x3E00  一个清零的扇区：镜像先将其写覆盖文件的头部
 *   +0x4000  RAM 映像，image_len 字节（这里为 7.75 MiB；全 RAM 模式可
 *            写入 8 MiB，加载器接受头部所述能放下的任何大小）
 *   +0x7C7000  SD 文件的区段表，由菜单写入（从不镜像） */
#define STATE_OP_SAVE   1u
#define STATE_OP_LOAD   2u
#define STATE_OP_QUERY  3u
#define STATE_MAGIC     0x53543634u /* "ST64" */
#define STATE_FMT       2u          /* v2：头在前；加载器接受任何它能恢复的 >= 2 版本 */
#define STATE_IMAGE_BASE 0x80000000u
#define STATE_IMAGE_LEN 0x007C0000u /* 本构建保存的内容，以及它最多恢复的内容（钩子位于上方） */
#define STATE_HDR_OFF   0x00000000u
#define STATE_HDR_LEN   0x1000u
#define STATE_THUMB_OFF 0x00001000u
#define STATE_ZERO_OFF  0x00003E00u
#define STATE_IMAGE_OFF 0x00004000u
#define STATE_SLOT_LEN  0x007C8000u /* 第一个版本的步幅（头 16 KiB + 映像 7.75 MiB + 备用）；两种放置现在都使用 STATE_SLOT_LEN_B */
#define STATE_IMAGE_LEN_B 0x00800000u /* 借用模式：全部 RDRAM（钩子之下的区域来自暂存区） */
#define STATE_SLOT_LEN_B  0x00810000u /* 借用模式：头 16 KiB + 映像 8 MiB + 备用，区段表位于最后 4 KiB */
#define THUMB_W         80u
#define THUMB_H         60u
#define THUMB_BYTES     (THUMB_W * THUMB_H * 2u)
#define STATE_CHUNK     0x40000u
/* v10：RSP 的存储器（先 DMEM 后 IMEM，按 CPU 在 0xA4000000 所见）及其
 * PC 作为区域 1 随状态一起保存，紧跟在映像之后。游戏的 osSpTaskLoad 和
 * osSpTaskStartGo 之间的时刻（任务已 DMA 进 RSP 但尚未启动：
 * 暂停在 PC 0）会通过所有空闲检查，而读取这样的状态会在
 * 当时 RSP 所持有的内容上启动任务：Episode I Racer 的 RDP 永远无法完成，
 * 游戏一直等待（从面板保存的状态）。 */
#define REGION_RSP      1u
#define STATE_RSP_LEN   0x2000u
#define STATE_DMA_TIMEOUT_TICKS (46875u * 2000u) /* 每块 2 秒 */
#define STATE_WAIT_MAX  600u                     /* 等待干净时刻的 VI 帧数 */
#define STATE_PREFER_VI 30u                      /* 在捕获 SP/DP 完成时刻之前，为等待帧边界而最多坚持的 VI 帧数 */
#define STATE_PIPE_WAIT 90u                      /* RDP 管道标志在时刻判断中最多计入的 VI 帧数；然后放行（不发全同步的游戏） */
static uint32_t borrow_mi = 0;                   /* 借用模式：监视器时刻对应的 RCP 中断（一个 MI 位） */
#if SC64SS_CARD_DIRECT
static uint32_t pi_rr_scratch[2] __attribute__((aligned(8))) = {1u, 1u};   /* 常驻读取的 PI 重新引发落在这里（RR_PI；blob 没有 .bss） */
#endif

struct state_ctx {                        /* 由 state.S 镜像的偏移 */
    uint64_t gpr[32];                     /* 0x000：按寄存器编号（0、26、27 未使用） */
    uint64_t lo, hi;                      /* 0x100 */
    uint64_t fpr[32];                     /* 0x110：偶数寄存器始终保存，奇数寄存器在 Status.FR 时保存 */
    uint32_t status, epc, fcr31, entryhi; /* 0x210 */
    uint32_t tlb[32][4];                  /* 0x220：pagemask、entryhi、entrylo0、entrylo1 */
};

struct state_hdr {                        /* 读取者需要的一切都在前 512 字节中 */
    uint32_t magic, version, flags, image_len;            /* 0x00：标志，bit0 有效，bit1 存在缩略图 */
    uint32_t image_base, rom_crc1, rom_crc2, stamp;       /* 0x10：时间戳 = RTC 日期字 */
    uint32_t cause, badvaddr, compare_delta, mi_mask;     /* 0x20 */
    uint32_t reraise_sp, memsize, dma_ticks, wait_frames; /* 0x30 */
    uint32_t hook_version, stamp_time, reserved[6];       /* 0x40：保留 = PI_DRAM、PI_CART、SI_DRAM、DPC_STATUS、SP_STATUS、Count */
    uint32_t hdr_len, image_off, thumb_off, thumb_size;   /* 0x60：布局，因此读取者无需假设它 */
    uint32_t checksum, slot_len, regions_n, card_slot;    /* 0x70：对头部计算校验和时该字取 0（0 = 无）；
                                                           * card_slot = 状态写入的卡槽 + 1（1.8 之前为 0） */
    uint32_t vi[16];                                      /* 0x80 */
    struct state_ctx ctx;                                 /* 0xC0 */
    struct { uint32_t kind, off, len, arg; } regions[8];  /* 0x4E0：文件中的额外区域（尚未定义） */
    uint32_t rcp[8];                                      /* 0x560：v9：时刻的 DPC_START、DPC_END、DPC_CURRENT、SP_PC，然后为零 */
    uint32_t rsp_gpr[32];                                 /* 0x580：v11：时刻的 RSP 标量寄存器 1..31，[0] = 捕获时的 RSP_GPR_MAGIC */
    uint8_t pad[0x1000u - 0x600u];
};
#define RSP_GPR_MAGIC   0x52535047u   /* "RSPG" */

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

extern uint64_t save_area[32];   /* entry.S：被中断的 GPR（见 save_map），然后 lo、hi */
extern void fpu_save(struct state_ctx *ctx);
extern void tlb_save(struct state_ctx *ctx);
extern void tlb_restore(const struct state_ctx *ctx);
extern void state_resume(const struct state_ctx *ctx) __attribute__((noreturn));

static struct state_hdr st_hdr __attribute__((aligned(16))) = {0};     /* 已初始化：使其不进入 .bss */
static uint32_t st_pending = 0;      /* 等待干净中断的 STATE_OP_SAVE / STATE_OP_LOAD */
static uint32_t st_slot = 0;         /* 槽位的卡带 PI 地址（0：在时刻绑定时由 card_bind 确定） */
static uint32_t st_card = 0;         /* 待处理操作的卡槽 */
static uint32_t st_prefer = 0xFFu;   /* PC 请求按地址指定的卡带槽（0xFF：任意） */
#if SC64SS_CARD_DIRECT
static uint32_t cd_save_body(uint32_t cause, uint32_t mi);   /* 直连卡实现体（在卡槽之后） */
static uint32_t cd_load_body(void);
#if SC64SS_CARD_DIRECT
static void cd_load_hide(uint32_t ds, uint32_t dl);   /* 关闭读取最后一遍所填充缓冲区上的显示 */
#endif
static void borrow_diag_words(uint32_t place);
#endif
static uint32_t st_seq = 0;
static uint32_t st_wait = 0;         /* 等待所花费的 VI 帧数 */
static uint32_t st_dma_ticks = 0;
static uint32_t st_last_op = 0;
static uint32_t st_last_status = 0;
static uint32_t st_last_dma = 0;
static uint32_t st_last_wait = 0;
/* 一条命令的 RDP 列表（G_RDPFULLSYNC）：运行它会重新引发捕获快照时的 DP 中断 */
static uint64_t st_sync_cmd[2] __attribute__((aligned(16))) = {0xE900000000000000ull, 0};
/* 几采样静音：读取后播放，使 AI 为恢复的世界引发中断 */
static uint64_t st_ai_silence[2] __attribute__((aligned(16))) = {0, 0};
/* 找不到干净时刻的原因：请求入队以来的计数器、最后的寄存器值 */
#define ST_DBG(x)                   /* （仅 PC 通过开发邮箱读取它们） */
/* SD 镜像（定义在触发块之后） */
static uint32_t sd_state;
static uint32_t sd_read_slot(uint32_t slot_base);
static uint32_t sd_write_begin(uint32_t slot_base);
static uint32_t sd_write_card2(uint32_t n, uint32_t base, uint32_t head_only);   /* 卡槽状态镜像（head_only：仅头部的扇区） */
static void shot_request(void);                  /* 下一个干净帧时的截图（按钮；直连卡邮箱） */
static uint32_t card_count(void);
static uint32_t card_info(uint32_t n, uint32_t *state, uint32_t *date, uint32_t *time);
static uint32_t card_bind(uint32_t n, uint32_t read, uint32_t prefer);
static void card_set(uint32_t n, uint32_t flags, uint32_t date, uint32_t time, uint32_t image_len);
static uint32_t card_of_base(uint32_t base);
static uint32_t card_map_pi(uint32_t n);
static uint32_t sd_write_begin_shot(uint32_t len);   /* 从帧暂存区截取一帧，追加到截图文件 */
static void shot_request(void);                              /* 截图按钮被轻按 */
static uint32_t shot_state = 0;      /* 1：已请求截图（在下一个新帧捕获） */
static uint32_t shot_ticks = 0;      /* 为此等待的 VI 节拍数 */
static uint32_t shot_len = 0;        /* 帧暂存区中 PNG 的长度 */
static uint32_t shot_fill0 = 0;      /* 进行中的写入之前的 hook_cfg.shot_fill 和 shot_count …… */
static uint32_t shot_count0 = 0;     /* ……（失败时放回） */
static uint32_t sd_kind = 0;         /* SD 镜像正在写入的内容：0 状态，1 截图 */
static uint32_t sd_shot_pending = 0; /* 截图的复制排在状态复制之后 …… */
static uint32_t sd_shot_len = 0;     /* …… 及其长度 */
static void pif_poll_block_send(void);         /* 标准轮询块写入 PIF（读取之后） */
static uint32_t sd_pending_slot;              /* 等待 pak 镜像完成的 状态镜像 */
static uint32_t st_suspend = 0;               /* 正在保存的状态是挂起状态：下次启动时恢复它 */
static uint32_t resume_pending = 0;           /* 为恢复而读取的槽位（+1） */
static uint32_t resume_done = 0;              /* 已尝试启动时恢复 */
static uint32_t vpak_serve(uint32_t base);    /* 虚拟 Controller Pak（定义在 SD 镜像之后） */
static void vpak_tramp_apply(uint32_t on);     /* 其在游戏处理器中的跳转：原地跳转，或游戏自己的字 */
static uint32_t tramp_state = 0;               /* 0 未尝试，1 处理器已修补，2 无 libultra 站点，3 站点已改变 */
static uint32_t tramp_scheme = 0;              /* 0 常驻：四个字跳到 vpak_tramp；借用：1 就地跳转到存根的 jal 代替
                                                * 处理器自己的 jal，2 四个字到存根（kuseg 处理器） */
static uint32_t pak_ctl_ok = 0;                /* 借用：已读取卡带上的控制块（pak_ctl_load） */
static uint32_t pak_ctl_load(void);
static uint32_t pak_flush_sync(void);
static void exit_wait_ms(uint32_t ms);
static uint32_t vpak_loaded;
/* 覆盖层（ss_overlay.c，包含在 SD 镜像之后） */
static uint32_t thumb_ready;
#if SC64SS_CARD_DIRECT
static uint32_t thumb_buf[THUMB_BYTES / 4u] __attribute__((aligned(16)));   /* （ss_overlay.c；直连卡保存会流式传输它） */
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
static uint32_t bufsw_on, bufsw_vo, bufsw_base0;   /* 访问的显示切换（定义在覆盖层之后）：保存记录游戏显示的缓冲区 */
static void ov_disp_range(uint32_t *start, uint32_t *len);
static void feedback_service(void);
static void view_decline_notice(void);   /* 借用模式：被拒绝的 FreeCam 的消息，在已读取的帧上显示一秒 */
#define STATE_OP_MENU   9u
static uint32_t st_view = 0, st_view_done = 0, st_view_status = 0;   /* 读取后进入冻结帧查看器，然后再次读取 */
static uint32_t st_view_live = 0;     /* 实时游戏：先保存到临时卡带槽，之后同样 */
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
static void borrow_pc_ack(uint32_t status);    /* PC 请求的借用：其答案在卡带上 */

/* 在游戏冻结时跑完一次 PI DMA：屏蔽 PI 中断，
 * 吞掉我们的完成，放回游戏挂起的 PI 地址寄存器。 */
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
        vi_frz_service();                /* 冻结的隔行游戏仍会获得它的场 */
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
    h->flags = 1u | (thumb_ready ? 2u : 0u) | (st_suspend ? 4u : 0u);   /* 第 2 位：下次启动时恢复 */
    h->cause = cause;
    h->badvaddr = c0_badvaddr();
    /* 世界的时钟是游戏最后一次看到的时钟：冻结开始时，而不是现在。
     * 从面板保存已进入冻结数分钟，而状态过去携带的是
     * 当前 Count；读取后等于把整个访问当成一帧交给游戏
     * （Episode I Racer 的悬浮艇要么骤停要么飞出）。 */
    uint32_t clk_count = vi_frz_frozen ? (frz_count0 + 400u) : c0_count();
    uint32_t clk_compare = vi_frz_frozen ? frz_compare0 : c0_compare();
    h->compare_delta = clk_compare - clk_count;
    h->mi_mask = MI_INTR_MASK & 0x3Fu;
    AI_DG_EV(7, AI_DG_SNAP((AI_LEN << 8) | 0x20u));
    h->reraise_sp = st_hold ? st_hold : ((mi == MI_INTR_SP) ? RR_SP : ((mi == MI_INTR_DP) ? RR_DP : 0u));
#if SC64SS_CARD_DIRECT
    if (borrowed_mode() && (borrow_mi & h->mi_mask & MI_INTR_PI)) {   /* 监视器在传输结束时的时刻 */
        h->reraise_sp |= RR_PI | ((borrow_mi & h->mi_mask & MI_INTR_VI) ? RR_VI : 0u);
    }
#endif
    h->memsize = *(vu32 *)0x80000318u;
    h->hook_version = HOOK_VERSION;
    for (uint32_t i = 0; i < 14u; i++) {
        h->vi[i] = *(vu32 *)(VI_BASE + 4u * i);
    }
    if (bufsw_on) h->vi[1] = bufsw_vo;   /* 游戏显示的缓冲区，而不是访问放到屏幕上的缓冲区（面板画在那里：直连卡保存过去会保留面板像素） */
#if AI_REPLAY
    h->vi[14] = vi_frz_frozen ? frz_ai0 : ai_moment;   /* v14：该时刻的音频 FIFO（AI_REC_*） */
    h->vi[15] = ai_len_typ;                             /* v14：游戏通常的缓冲区长度（0：未测量） */
#else
    h->vi[14] = 0;
    h->vi[15] = 0;
#endif
    h->reserved[0] = pi_saved_dram;   /* v7：干净时刻游戏的 DMA 地址寄存器 */
    h->reserved[1] = pi_saved_cart;
    h->reserved[2] = si_saved_dram;
    h->reserved[3] = DPC_STATUS;      /* v7：RDP 冻结/xbus 和 RSP 信号位：在帧之间冻结 RDP 的
                                       * 调度器（Rare）在硬件中跟踪它们 */
    h->reserved[4] = SP_STATUS;
    h->reserved[5] = clk_count;       /* v7：世界的时钟（osGetTime = Count + RAM）；读取时恢复 */
    h->rcp[0] = DPC_START;            /* v9：该时刻 RDP 的命令指针和 RSP 的 PC。为音频而让出的
                                       * gfx 任务会从 RDP 离开的位置恢复其命令环；没有它们，
                                       * Jet Force Gemini 读取后的第一个任务会在命令总线上
                                       * 卡住，其看门狗会暂停游戏 */
    h->rcp[1] = DPC_END;
    h->rcp[2] = DPC_CURRENT;
    h->rcp[3] = SP_PC_REG;
#if AI_REPLAY
    h->rcp[4] = ai_rate_word(ai_rate_bytes, ai_rate_ticks);   /* v15：该时刻 AI 的速率（0：未计时） */
    h->rcp[5] = (((ai_rate_bytes < 4096u) ? ai_rate_bytes : 4095u) << 20) | (ai_rate_ticks & 0xFFFFFu);   /* v15：计时来源 */
#endif
    h->hdr_len = STATE_HDR_LEN;       /* v2：布局随状态一起保存 */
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

/* 对头部字进行旋转异或，校验和字按 0 处理；结果绝不为 0。 */
static uint32_t hdr_checksum(const struct state_hdr *h) {
    const uint32_t *w = (const uint32_t *)h;
    uint32_t s = STATE_MAGIC;
    for (uint32_t i = 0; i < STATE_HDR_LEN / 4u; i++) {
        uint32_t v = (i == (__builtin_offsetof(struct state_hdr, checksum) / 4u)) ? 0u : w[i];
        s = ((s << 1) | (s >> 31)) ^ v;
    }
    return s ? s : 1u;
}

/* 本构建能否恢复头部所描述的状态？读取时宽容：接受
 * 从 2 起的任何版本、能放在钩子下方的任何映像长度，仅在写入者
 * 存了校验和时才校验。 */
static uint32_t hdr_status(const struct state_hdr *h, uint32_t crc1, uint32_t crc2) {
    if ((h->magic != STATE_MAGIC) || (h->version < 2u)) return ST_NO_STATE;
    if (h->checksum && (hdr_checksum(h) != h->checksum)) return ST_NO_STATE;
    if ((h->rom_crc1 != crc1) || (h->rom_crc2 != crc2)) return ST_BAD_STATE;
    if (borrowed_mode() && (h->image_len < STATE_IMAGE_LEN_B)) return ST_NEEDS_RESIDENT;   /* 在开启慢动作时保存 */
    if ((h->image_base != STATE_IMAGE_BASE) || (h->image_off < STATE_HDR_LEN) || (h->image_off & 0xFu) ||
        (h->image_len == 0) || (h->image_len & 0xFu) || (h->image_len > STATE_IMAGE_LEN_B) ||
        ((h->image_off + h->image_len) > (slot_len_cur() - 0x1000u))) {
        return ST_NO_STATE;           /* 完全不是本构建能读取的状态 */
    }
    /* 在卡带上的例程开启时保存的全 RAM 状态也能在
     * 常驻钩子上读取：读取恢复钩子下方放得下的部分，顶部保持原样 */
    return ST_OK;
}

static uint32_t bounce[0x2000u / 4u] __attribute__((aligned(16)));   /* （定义在下方；保存时清零其头部，供镜像的扇区使用） */

/* RSP 的存储器，每次 4 KiB 半边通过此缓冲区（保存或读取所取的任何时刻
 * RSP 都处于暂停状态，因此 CPU 可以访问它们） */
static uint32_t st_spmem[1024] __attribute__((aligned(16))) = {0};
/* 其 4 KiB 轮流使用（blob 空间紧张）：读取在存储器写入后
 * 用来比较 TLB 的实时上下文；RSP 存根的程序及其替换的字，
 * 保存时在读取存储器之前使用，读取时在存储器写入之后使用。
 * 绝不同时使用。 */
#define st_live             (*(struct state_ctx *)(void *)st_spmem)   /* 偏移 0 处 0x420 字节 */
#define rsp_stub_prog       (st_spmem + 0x120u)                         /* 0x480 处 40 个字 */
#define rsp_stub_imem_save  (st_spmem + 0x148u)                         /* 0x520 处 40 个字 */
#define rsp_stub_dmem_save  (st_spmem + 0x170u)                         /* 0x5C0 处 32 个字 */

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

/* RSP 的标量寄存器。libdragon 游戏的 RSP 队列在命令之间休眠时
 * 将读取位置保存在寄存器中，因此仅放回 RSP 存储器和 PC 的读取
 * 会将其从原位唤醒（其命令队列随后永远等待）。这些寄存器
 * CPU 够不到，但暂停的 RSP 可以运行我们的几个字：位于 IMEM 最后 160 字节的
 * 程序通过 DMEM 最后 128 字节存储（或加载）它们，然后
 * 中断。之后两个区域和 PC 都会放回；中断于中断的指令和 broke
 * 标志留给调用者（读取自己的恢复会从已保存世界设置它们）。 */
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
    /* RSP 在取消暂停后的最初取指不可信（libdragon 的队列
     * 代码就是围绕这一点安排的），而暂停会让流水线保持中断发现它时的
     * 状态：因此当游戏自己的 break 正好位于其 PC 之前时，用该 break 结束，
     * 这会把 RSP 恰好停在游戏让它停的位置。否则使用我们的 break。 */
    uint32_t n = RSP_STUB_WORDS - 4u;
    uint32_t brk = pc - 4u;
    if ((pc >= 4u) && (*(vu32 *)(0xA4001000u + brk) == 0x0000000Du) && (brk < RSP_STUB_IMEM)) {
        rsp_stub_prog[n++] = 0x08000000u | (brk >> 2);   /* j：游戏的 break */
        rsp_stub_prog[n++] = 0;
    } else {
        rsp_stub_prog[n++] = 0x0000000Du;
        rsp_stub_prog[n++] = 0;
    }
    for (uint32_t i = 0; i < RSP_STUB_WORDS; i++) {
        rsp_stub_imem_save[i] = imem[i];
        imem[i] = rsp_stub_prog[i];
    }
    SP_STATUS = (1u << 7) | (1u << 5) | (1u << 2);   /* 中断时不产生中断、不单步、清除 broke */
    SP_PC_REG = RSP_STUB_IMEM;
    SP_STATUS = SP_HALT;                              /* （写第 0 位：清除暂停，运行） */
    uint32_t t0 = c0_count();
    uint32_t ok = 0;
    while ((c0_count() - t0) < 46875u * 2u) {         /* 2 ms；该程序耗时不到一微秒 */
        if (SP_STATUS & SP_HALT) {
            ok = 1u;
            break;
        }
    }
    if (!ok) {
        SP_STATUS = 2u;                               /* 无论如何都暂停它 */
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

/* 程序：两条 nop（RSP 在取消暂停后的最初取指不可信），
 * 对寄存器 1..31 每个通过 DMEM 执行一次存储或加载，一条 break，nop */
static void rsp_stub_build(uint32_t store) {
    uint32_t n = 0;
    rsp_stub_prog[n++] = 0;
    rsp_stub_prog[n++] = 0;
    for (uint32_t r = 1u; r < 32u; r++) {
        rsp_stub_prog[n++] = (store ? 0xAC000000u : 0x8C000000u) | (r << 16) | (RSP_STUB_DMEM + 4u * r);
    }
    while (n < RSP_STUB_WORDS) {
        rsp_stub_prog[n++] = 0;                       /* （结尾在运行时填入） */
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
    /* 游戏留下的标志：中断于中断，以及 broke（我们的 break 设置了它） */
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

/* ROM 的启动代码是 libdragon 的：其横幅位于 IPL3 中，按 16 字节对齐。 */
static uint32_t rom_libdragon = 0;   /* 0 尚未查看，1 否，2 是 */
static uint32_t rom_is_libdragon(void) {
    if (rom_libdragon == 0) {
        rom_libdragon = 1u;
        for (uint32_t off = 0x40u; off < 0x1000u; off += 16u) {
            uint32_t a = 0, b = 0;
            if (!pio_read(0xB0000000u + off, &a)) break;
            if (a != 0x204C6962u) continue;                /* " Lib" */
            if (!pio_read(0xB0000000u + off + 4u, &b)) break;
            if (b == 0x64726167u) {                        /* "drag" */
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
        borrow_diag_words(1u);        /* entry.S 阶段标记下方游戏的原始字，用于映像 */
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
    /* v11：libdragon 游戏的 RSP 寄存器（在存储器之前，因为存根会借用它们） */
    st_hdr.rsp_gpr[0] = 0;
    if (rom_is_libdragon() && rsp_regs_save(st_hdr.rsp_gpr)) {
        st_hdr.rsp_gpr[0] = RSP_GPR_MAGIC;
    }
    /* v10：RSP 的存储器和 PC，紧跟在映像之后（区域 1） */
    {
        uint32_t roff = STATE_IMAGE_OFF + ilen;
        if (!rsp_mem_save(st_slot + roff)) {
            return ST_DMA_FAIL;
        }
        st_hdr.regions[0].kind = REGION_RSP;
        st_hdr.regions[0].off = roff;
        st_hdr.regions[0].len = STATE_RSP_LEN;
        st_hdr.regions[0].arg = rsp_loop_pc ? rsp_loop_pc : SP_PC_REG;   /* v12：状态等待从其第一个字恢复 */
        st_hdr.regions_n = 1u;
    }
    /* 头部：缩略图、供镜像使用的清零扇区（弹跳缓冲区，此处空闲，清零：
     * 单独的零扇区让 blob 多花了 512 字节），然后最后是头 */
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
    vpak_tramp_apply(0);          /* 映像携带游戏自己的处理器字，绝不携带 pak 的跳转 */
#if SC64SS_CARD_DIRECT
    uint32_t r = cd_save_body(cause, mi);
#else
    uint32_t r = state_do_save_body(cause, mi);
#endif
    vpak_tramp_apply(1u);
    return r;
}

/* 异常向量页中作弊引擎的字属于启动，而不属于
 * 状态：0x180 跳到本次启动放置引擎的位置（未加载代码时为向量页，
 * 有代码时为 0x807C5C00），0x090..0x0EF 存放向量页
 * 引擎，0x360..0x3EF 存放其重装存根。在另一种放置下保存的状态
 * 否则会在读取后把每次异常送错方向：代码悄然停止
 * （在开启代码时读取无代码状态），或者游戏跳入垃圾
 * （反过来）。复制期间保留本次启动的字。 */
#if SC64SS_CARD_DIRECT
#define BOOT_WORDS_N    (36u + 4u + 37u + 28u + 20u + 28u)   /* 两种布局中较大者（备选门控为 36 个字） */
#else
#define BOOT_WORDS_N    (24u + 4u + 37u + 28u + 20u + 28u)
#endif
static uint32_t boot_words[BOOT_WORDS_N] = {0};
/* RAM 偏移、字数：引擎、0x180 向量、重装存根或借用
 * 门控（借用的监视器的 SIAGE 字随后位于 0x3F0），以及借用模式下
 * 监视器的暂存（0x010）、其助手（0x130）及其数据加上安装前
 * 检查（0x190..0x200） */
static const uint32_t boot_ranges[6][2] = {{0x090u, 24u}, {0x180u, 4u}, {0x360u, 37u},
                                           {0x010u, 28u}, {0x130u, 20u}, {0x190u, 28u}};
#if SC64SS_CARD_DIRECT
/* 备选向量页布局（cfg 备用位 17；lowpage.S SC64SS_LP_ALT）：门控位于 0x200，
 * 引擎和前端位于 0x360..0x3EF（之后是 SIAGE） */
static const uint32_t boot_ranges_alt[6][2] = {{0x200u, 36u}, {0x180u, 4u}, {0x360u, 37u},
                                               {0x010u, 28u}, {0x130u, 20u}, {0x190u, 28u}};
static uint32_t lp_alt_layout = 0;      /* cfg 备用位 17，由 cd_tables_init 占用（cfg 在后面声明） */
#define BOOT_RANGES (lp_alt_layout ? boot_ranges_alt : boot_ranges)
#else
#define BOOT_RANGES boot_ranges
#endif
static void boot_words_copy(uint32_t to_ram) {
    uint32_t k = 0;
    /* 引擎的观察点覆盖 0x180..0x187，在异常内部对其存储不会被忽略，而是
     * 被延迟（Cause.WP）：观察异常在 eret 落入已读取世界的那一刻触发，
     * 携带游戏的 EPC，随后引擎把游戏的指令解码为向量存储，
     * 并用 0x80000120 覆盖它指定的任一寄存器
     * （DK64：恢复地址处的 `slt at, t2, s4`，
     * t2 被破坏，游戏在中断关闭下空转；恢复于 `sll t8, t9, 6`，
     * rs = zero，侥幸存活）。在写入前后解除武装，并在之后清除
     * Cause.WP，以防其他东西延迟了异常。观察点也覆盖加载
     * （在链接到向量之前复制向量的游戏），因此
     * 保存的读取也做同样处理。 */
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
    c0_set_cause(c0_cause() & ~(1u << 22));       /* WP：被延迟的观察异常 */
    c0_set_watchlo(watch);
}

/* 读取槽位头，当它属于本 ROM 时用映像替换 RAM
 * （过了这一点，失败会让游戏处于半替换状态）。 */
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
        /* SDRAM 中没有可用内容（断电、其他 ROM）：SD 文件可能有 */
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
    boot_words_copy(0);           /* 本次启动的引擎入口字，在复制后放回 */
    uint32_t ilen = h->image_len, ioff = h->image_off;
    if (ilen > image_len_max()) {
        ilen = image_len_max();       /* 常驻钩子上的全 RAM 状态：顶部 256 KiB（钩子的
                                       * 驻地和引擎的驻地）保持运行中游戏的原样 */
    }
    /* 显示的缓冲区最后恢复，因此屏幕上的内容（面板，或
     * 按下快速组合键时的帧）会保持到已读取时刻出现 */
    uint32_t ds, dl;
    ov_disp_range(&ds, &dl);
    if (borrowed_mode()) {
        /* 钩子下方的区域进入暂存区（收尾段将其放回 RAM）；
         * 写暂存区需要卡带可写 */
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
        borrow_diag_words(0);         /* 阶段标记下方已读取世界的原始字（在启动字放回之后） */
    }
    /* v10：已保存世界当时的 RSP 存储器和 PC（较旧状态不携带：
     * RSP 保持本次启动的内容，除已加载但未启动的任务外，对每个时刻都正确） */
    if (h->regions_n && (h->regions[0].kind == REGION_RSP) && (h->regions[0].len == STATE_RSP_LEN) &&
        ((h->regions[0].off + STATE_RSP_LEN) <= (slot_len_cur() - 0x1000u))) {
        if (!rsp_mem_load(st_slot + h->regions[0].off)) {
            return ST_DMA_FAIL;
        }
        SP_PC_REG = h->regions[0].arg;
        if ((h->hook_version >= 11u) && (h->rsp_gpr[0] == RSP_GPR_MAGIC)) {
            rsp_regs_load(h->rsp_gpr);    /* （之后 RSP 会再次暂停在该 PC） */
        }
        rsp_loop_pc = 0;                  /* v12：被保持暂停的 RSP 现在属于已读取世界 */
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
    vpak_tramp_apply(1u);         /* 站点再次持有游戏的字（若复制提前停止，则仍是我们的） */
    return r;
}

/* ---- 读取后音频接口的静音 -------------------------------
 * 游戏音频驱动在恢复后第一次检查时若发现 AI 空闲，可能
 * 稳定地变成仅在前一个缓冲区结束后才排队每个缓冲区（GoldenEye：每帧一个
 * 两场缓冲区，每帧有几百微秒的间隙，永久如此）。
 * 如果那次检查时 AI 正忙，它会照常补充并保持领先。因此读取时的
 * 静音必须持续超过恢复及游戏第一帧：16 KiB（22 kHz 下 93 ms，
 * 44 kHz 下 46 ms），从已读取世界自身 RAM 中的零块读取，
 * 取最长连续零块的中间（采样后整体验证所选），
 * 位于低 64 KiB、钩子驻地和显示帧前后各半兆字节之外
 * （黑色帧也是零，而游戏会在那里绘制）。0 = 未找到。 */
#define AI_ZBLK         0x4000u
static uint32_t ai_zsrc = 0;         /* 上次读取的块（物理地址；0 = 无） */
#if AI_REPLAY
/* *need 字节的零：向上取整到块，若没有这么长的连续块则缩减到最长连续块 */
static uint32_t ai_silence_find(uint32_t *need) {
    uint32_t b, k, best = 0, best_end = 0, run = 0, n;
#else
static uint32_t ai_silence_find(void) {
    uint32_t b, k, best = 0, best_end = 0, run = 0;
#endif
    uint32_t fb = st_hdr.vi[1] & 0x00FFFFFFu;   /* 显示的帧：其周围的缓冲区会被绘制 */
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

/* 位于 RAM 之外的位，然后是被替换世界的挂起
 * 中断。 */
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
    /* v12：被保持的时刻属于 VI，带有保持期间挂起的线路
     * （带位 0/1 的 RR_HOLD）；较旧状态中的 1 或 2 是单独的 SP 或 DP 时刻 */
    uint32_t rr = h->reraise_sp;
    uint32_t sp_raise = (rr & RR_SP) != 0u;
    uint32_t dp_raise = (rr & RR_DP) != 0u;
#if SC64SS_CARD_DIRECT
    if ((rr != 0u) && !(rr & (RR_HOLD | RR_VI))) {
        VI_CURRENT = 0;               /* SP/DP 时刻，或没有 VI 的传输结束：没有 VI 事件属于它 */
    }
#else
    if ((rr != 0u) && !(rr & RR_HOLD)) {
        VI_CURRENT = 0;               /* SP/DP 时刻：没有 VI 事件属于它 */
    }
#endif
    /* VI 时刻保持 VI 中断挂起（冻结期间没有任何东西清除它，
     * 且 vi_frz_end 在下一个 VI 中断处结束）：恢复的 VI 管理器会
     * 立即运行并瞄准场，而不是晚一个场且时序陈旧 */
    if (sp_raise) {
        SP_STATUS = SP_SET_INTR;
    }
    if (dp_raise) {
        /* 快照是在 RDP 完成中断上捕获的：让空闲的 RDP 从 RDRAM 退休一次
         * 全同步，使同一中断在恢复的世界中到达 */
        __asm__ volatile("cache 0x19, 0(%0)" : : "r"(st_sync_cmd) : "memory");   /* Hit_Writeback_D */
        DPC_STATUS = DPC_CLR_XBUS;
        DPC_START = (uint32_t)(uintptr_t)st_sync_cmd & 0x1FFFFFFFu;
        DPC_END = ((uint32_t)(uintptr_t)st_sync_cmd & 0x1FFFFFFFu) + 8u;
    }
#if SC64SS_CARD_DIRECT
    if ((rr & RR_PI) && !borrowed_mode()) {
        /* 在卡带传输结束时捕获的状态，在常驻钩子下读取：我们的每次
         * 传输都清除了该线路（也就在上方）；从
         * ROM 首字节到我们暂存区的一字节传输结束时会让它再次置起，保持如此，游戏的
         * 处理器会处理它（借用：监视器的读取收尾段 mon_pi_owed_exit）。
         * 世界的地址寄存器在下方放回。 */
        uint32_t t1 = c0_count();
        PI_DRAM_ADDR = (uint32_t)(uintptr_t)pi_rr_scratch & 0x1FFFFFFFu;
        PI_CART_ADDR = 0x10000000u;
        PI_WR_LEN = 0;
        while ((PI_STATUS & 3u) && ((c0_count() - t1) < 46875u * 2u)) {
        }
    }
#endif
    pif_poll_block_send();            /* PIF 持有本次启动的最后命令，不是已读取世界的 */
    if (h->hook_version >= 7u) {
        /* 恢复的世界可能正处于写入 DMA 地址和长度之间 */
        PI_DRAM_ADDR = h->reserved[0];
        PI_CART_ADDR = h->reserved[1];
        SI_DRAM_ADDR = h->reserved[2];
        if (h->reserved[3] || h->reserved[4]) {
            /* RDP：已保存世界的冻结和命令源位。上方重新引发的
             * 全同步在 RDP 未冻结时运行；等待它完成，然后设置
             * 恢复的调度器认为生效的位。 */
            uint32_t t0 = c0_count();
            while ((DPC_STATUS & (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY)) && ((c0_count() - t0) < 46875u * 20u)) {
            }
            uint32_t dpc = h->reserved[3];
            DPC_STATUS = (dpc & 2u) ? 8u : 4u;         /* 冻结：设置（位 3）/ 清除（位 2） */
            DPC_STATUS = (dpc & 1u) ? 2u : 1u;         /* xbus：  设置（位 1）/ 清除（位 0） */
            /* RSP：信号 0..7（读取位 7..14 -> 从第 9 位起写清除/设置对），
             * 中断于中断，以及被替换世界残留的 'broke' 标志 */
            uint32_t sp = h->reserved[4];
            uint32_t w = 0;
            for (uint32_t i = 0; i < 8u; i++) {
                w |= ((sp >> (7u + i)) & 1u) ? (2u << (9u + 2u * i)) : (1u << (9u + 2u * i));
            }
            w |= (sp & 0x40u) ? (1u << 8) : (1u << 7);  /* 中断于中断：设置 / 清除 */
            if (!(sp & 0x2u) && (SP_STATUS & 0x2u)) {
                w |= 1u << 2;                           /* 清除 broke */
            }
            SP_STATUS = w;
        }
    }
    /* v12：对 libdragon 游戏而言管道标志不能说明位置（任何没有全同步的
     * 列表之后它都保持置起，而 RSP 处于状态等待的保持时刻就有这种列表：
     * Mysterious Barricades 的 RDP 过去留在本次启动的位置，其下一个
     * 列表从那里运行，游戏立刻死亡） */
    uint32_t rdp_busy = rom_is_libdragon() ? (DPC_CMD_BUSY | DPC_DMA_BUSY) : (DPC_PIPE_BUSY | DPC_CMD_BUSY | DPC_DMA_BUSY);
    if ((h->hook_version >= 9u) && !(h->reserved[3] & rdp_busy) && (h->rcp[2] == h->rcp[1])) {
        /* v9：RDP 的命令指针。已保存世界的 RDP 在 rcp[1] 处空闲；为音频
         * 让出的 gfx 任务从那里恢复其命令环，并且只写 DPC_END，
         * 因此 RDP 必须位于已保存世界留下它的位置，而不是
         * 本次启动最后一个列表结束的位置（Jet Force Gemini：读取后的第一个任务
         * 在命令总线上卡住，其看门狗暂停了游戏）。
         * 空列表（START 然后 END，相等）不行：那次踢动会让 PIPE_BUSY
         * 保持设置直到下一次全同步，而在忙碌位上空转直到下一帧的
         * 游戏永远到不了下一帧（Wave Race 64、Rayman 2）。在几乎所有游戏中，
         * 已保存列表的最后一条命令就是该全同步：就地再运行一次，
         * 它在 rcp[1] 处以管道空闲结束（它引发的中断属于本次运行，
         * 在下方清除，除非该时刻是 RDP 自己的）。 */
        uint32_t dpc0 = h->reserved[3];
        uint32_t last = h->rcp[1] - 8u;
        uint32_t cmd = 0;
        if (dpc0 & 1u) {                          /* xbus：命令环在 DMEM 中（Jet Force Gemini） */
            if ((h->rcp[1] >= 8u) && (h->rcp[1] <= 0x1000u)) {
                cmd = *(vu32 *)(0xA4000000u + last);   /* v10 已经放回了已保存的 DMEM */
            }
        } else if ((h->rcp[1] >= 8u) && (h->rcp[1] <= h->memsize)) {
            cmd = *(vu32 *)(0xA0000000u | last);
        }
        if ((cmd >> 24) == 0xE9u) {
            /* 在帧之间保持 RDP 冻结的调度器（Rare）在时刻处让它保持冻结，
             * 且冻结已在上面重新设置：现在在未冻结状态下运行同步，
             * 之后再冻结（冻结下锁存的踢动会在游戏下次解除冻结时运行，
             * 其中断会不请自来：Banjo-Tooie 的下一个列表在命令总线上
             * 卡住） */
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
            /* libdragon 的 RSP 队列通过仅写 DPC_END 向 RDP 列表追加，
             * 依据其自身副本所说列表结束的位置，并信任
             * RDP 的 CURRENT 就在那里。因此即使没有可再次运行的全同步，
             * RDP 也必须位于已保存的结束位置：BotBoy!64 的 RDP 过去留在本次启动
             * 更晚的位置，读取后写入的第一个结束指针没达到它，
             * RDP 便一路运行穿过内存直到卡住。空列表
             * 会设置位置（libdragon 自己的初始化就是这样存储其第一个缓冲区）；
             * 它留下的管道忙标志是 libdragon 从不等待的。 */
            DPC_START = h->rcp[1];
            DPC_END = h->rcp[1];
            uint32_t t0 = c0_count();
            while ((DPC_STATUS & 0x600u) && ((c0_count() - t0) < 46875u)) {   /* START/END_VALID */
            }
        }
        /* 那里没有全同步（也不是 libdragon）：指针是陈旧的（Rayman 2 的
         * 指向了帧缓冲区），空踢动只会让管道保持忙碌：RDP
         * 保持本次启动的位置。 */
    }
    /* v13：在 RDP 管道仍忙且 RSP 任务已完成时捕获的状态（钩子
     * 版本 7 至 12 会捕获这样的时刻：它们的测试让管道标志通过，见
     * state_service）。列表的最后一条命令，即其全同步，尚未退休，因此其
     * 中断仍欠已保存世界，而该世界的调度器正等待它；没有任何东西
     * 引发它，Wave Race 64 三次读取中有一次会冻结。现在在列表末尾
     * 就地运行该同步，不冻结，并像 DP 时刻那样让其中断保持挂起：
     * RDP 以管道空闲结束于已保存的 END，即 v9 踢动留下的形状。
     * 当列表的最后一条命令不再是同步时（RDP 取走它之后 fifo 的内存
     * 又属于游戏：Wave Race 64 的保持顶点数据就在那里），那八个字节
     * 在运行时借给钩子自己的同步，之后再放回。绝不使用钩子自己的缓冲区：
     * 否则 RDP 之后会留在那里，游戏的下一个任务会从该结束位置
     * 延续其 fifo，RDP 会一路运行穿过内存（Wave Race 64 在此类
     * 读取后几秒就冻结）。不适用于 libdragon（没有欠下的同步），
     * 也不适用于让出的任务（没有 TASKDONE 信号且末尾没有同步：
     * RDP 像以前一样保持本次启动的位置）。 */
    if ((h->hook_version >= 7u) && (h->hook_version < 13u) && !rom_is_libdragon() && !dp_raise &&
        (h->reserved[3] & DPC_PIPE_BUSY) && !(h->reserved[3] & (DPC_CMD_BUSY | DPC_DMA_BUSY)) &&
        (h->reserved[4] & 0x200u)) {                    /* SP_STATUS 信号 2：任务完成 */
        uint32_t dpc0 = h->reserved[3];
        uint32_t end = (h->hook_version >= 9u) ? h->rcp[1] : 0u;
        vu32 *tail = 0;
        if ((end >= 8u) && (h->rcp[2] == end)) {
            if (dpc0 & 1u) {                      /* xbus：列表在 DMEM 中（v10 已放回） */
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
                DPC_STATUS = 4u;                           /* 运行期间不冻结 */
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
    /* 反馈文本绘制到钩子见过的帧缓冲区中。那些
     * 属于被替换世界：从 GoldenEye 主菜单读取到任务中后，
     * 它们指向了任务数据，文本便落在那里
     * （崩溃的坏地址是两个像素值）。从已读取世界
     * 自己的显示缓冲区重新开始。 */
    /* 在已替换世界的 VI 管理器运行之前，VI 寄存器描述的是它的视频模式；
     * 从 GoldenEye 主菜单加载的任务（不同的模式）其第一帧
     * 通过菜单的几何显示，反馈文本以错误的步幅
     * 光栅化，直接写入游戏数据。
     * 现在就放入已读取世界的 VI 设置（VI_CURRENT 保持清零）。 */
    /* 仅模式、显示缓冲区、宽度和 x 缩放：时序
     * 寄存器在隔行模式下按场交替（Turok 2 的高分辨率），
     * 恢复已保存场的值会让画面偏移一帧。 */
    *(vu32 *)(VI_BASE + 0x00u) = h->vi[0];
    *(vu32 *)(VI_BASE + 0x04u) = h->vi[1];
    *(vu32 *)(VI_BASE + 0x08u) = h->vi[2];
    *(vu32 *)(VI_BASE + 0x30u) = h->vi[12];
    feedback_reset(h->vi[1] & 0x00FFFFFFu, h->vi[2]);
    /* AI 是唯一不会重新引发挂起工作的 RCP 单元：读取
     * 耗时约 1.6 秒，期间音频缓冲区耗尽，完成
     * 中断在被替换世界中触发（并在上方清除）。
     * 依赖该中断重新填充的音频引擎（Turok 2）随后会永久静音；
     * 而通过补充保持领先的驱动（GoldenEye）在恢复后第一次
     * 检查发现 AI 空闲时，会稳定地变成仅在前一个缓冲区结束后才排队每个缓冲区：
     * 每帧几百微秒的间隙，永久如此（读取后微妙的卡顿）。所以如果 AI 现在
     * 空闲，就从已读取世界自身 RAM 的零块播放 16 KiB 静音
     * （22 kHz 下 93 ms）：中断到达恢复的世界，其驱动
     * 在第一次检查时无论何时都会发现 AI 正忙。借用模式下
     * 区域复制回去会吃掉大部分，因此监视器的读取收尾段会在区域
     * 放回后排队它（borrow_load_exit 交出该块）。若没有零块，
     * 就用钩子自己的 8 字节，至少为了中断。
     * 也在仍在播放的 DMA 之后排队（AI 会排队第二个）：Pokemon Stadium 2 的对战
     * 演示流式传输上百千字节的缓冲区，其中一个在
     * 三秒读取后的这次检查时仍在进行，在收尾段复制回去期间结束，游戏
     * 恢复后 AI 空闲且无排队内容，其驱动陷入间隙循环（用
     * 监视器的探针测量：每个节拍都空闲）。
     * 只有满 AI（两个已排队）才不接受任何内容。 */
#if AI_REPLAY
    /* v15：该时刻 AI 的速率。AI_DACRATE 是只写的，游戏按
     * 场景设置它：在另一速率的场景上读取会保留该速率（Pokemon Stadium 2：在其菜单的
     * 32 kHz 上加载对战状态，对战音乐变快，每帧都有间隙）。按
     * osAiSetFrequency 的方式写入，连同位速率；下方的静音按此播放 */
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
    if (borrowed_mode() || !(AI_STATUS & 0x80000000u)) {   /* 借用：收尾段在复制回去后决定 */
        const uint32_t kick = (AI_REPLAY && (h->vi[14] & AI_REC_VALID)) ? 7u : 4u;
#if AI_REPLAY
        uint32_t need = AI_ZBLK;
        ai_len1 = AI_ZBLK;
        ai_len2 = (kick == 5u) ? AI_ZBLK : 0u;
        if ((kick == 7u) && (h->vi[14] & AI_REC_BUSY)) {
            /* 将此刻的 FIFO 作为静音：正在播放的 DMA 的剩余字节，然后
             * 若其后排队了第二个，则使用游戏通常长度的一个（不知道时使用
             * 一个块：借用放置没有节拍来测量）。空闲时刻没有可重放的内容，
             * 但仍获得该块，或重放前的 8 字节：读取清除了 AI 的中断，
             * 依赖它重新填充的驱动会永久等待
             * （Resident Evil 2：此类读取后静音，下一次换房间卡在声音上） */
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
            if (ai_len2 && !(AI_STATUS & 0x80000000u)) {   /* 其后有第二个，如同该时刻所有 */
                AI_DRAM_ADDR = ai_zsrc;
                AI_LEN = ai_len2;
            }
        } else if (!ai_zsrc && !(AI_STATUS & 0x80000000u)) {   /* 没有零块（Resident Evil 2 的 RAM 中没有）：8 字节，用于中断 */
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
        /* 继续已保存世界的时钟：没有这个，游戏下一帧
         * 会把整个读取（以及保存以来的一切）当作已流逝时间
         * （GoldenEye 的镜头猛跳，插值骤变） */
        c0_set_count(h->reserved[5]);
        c0_set_compare(h->reserved[5] + h->compare_delta);
    } else {
        c0_set_compare(c0_count() + h->compare_delta);
    }
    if (rr & RR_RSP_RUN) {
        /* v12：RSP 停在状态等待中，等待 CPU 处理全同步或
         * 上方重新引发的同步点：它从等待的第一个字继续（区域 1
         * 放入了该 PC），恢复的处理器会清除它等待的信号 */
        SP_STATUS = 1u;               /* 清除暂停 */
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

/* 恢复状态的“下次启动时恢复”标记被移除：先是卡带上的头，
 * 然后是该文件头部的扇区（映像保持不变）。若中断，槽位从卡上读取
 * 为空，持续几毫秒的窗口。 */
static void state_resume_flag_clear(void) {
    /* 无条件：菜单读到的是文件中的标记，而槽位的头副本
     * 可能已经清除（较早的清除丢失了其头部镜像，或从槽位读取状态时
     * 文件仍携带标记）：头部无论如何都要写出，否则每次启动
     * 都会再次恢复 */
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
        SP_PC_REG = rsp_loop_pc;      /* （写操作会让流水线重新干净：等待重新开始） */
        SP_STATUS = 1u;               /* 清除暂停 */
        rsp_loop_pc = 0;
    }
    st_hold = 0;
    hold_clock = 0;
}

static void state_done(uint32_t status) {
    vi_frz_end();                 /* 每次冻结都在这里或紧挨 state_finish_load 之前结束 */
    hold_release();               /* v12：被保持在状态等待中暂停的 RSP 继续运行 */
    st_last_op = st_pending;
    st_last_status = status;
    st_last_dma = st_dma_ticks;
    st_last_wait = st_wait;
    st_pending = 0;
}

/* 恢复的游戏在垂直消隐内处理其 VI 中断。冻结在
 * 中断线处结束，但读取的恢复操作或镜像的一大块紧随其后，等到游戏处理器运行时
 * 电子束已到帧下方（某次读取到达半行 166）：它编程的
 * 帧会晚一个场显示，而 libdragon 调试构建从该处理器内部通过
 * USB 打印警告，打印会拖住它直到下一个迟到中断（
 * 混音器测试的显示等待因此超时）。所以最后再等待一次：计数器
 * 回绕和中断线，最多一帧。仅限常驻放置：
 * 借用收尾段在此之后还有数帧的复制要做。 */
static void vi_resume_align(void) {
    vi_frz_ended = 0;
    if (!((*(vu32 *)VI_BASE) & 3u) || borrowed_mode()) return;
    uint32_t intr = (vi_fld[0][3] & 0x3FFu) >> 1;
    uint32_t line = VI_CURRENT >> 1;
    if ((line >= intr) && (line <= (intr + 3u))) return;    /* 已经在上面了 */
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

/* libdragon 的状态等待（rsp_dma.inc，SpStatusWait / DMAWaitLoop）：mfc0 $1,status; and
 * $1,t2; bnez $1,-2; 延迟槽中为 mfc0 $1,status；然后 jr ra。在其中（字
 * 1..3）暂停时，无论流水线持有什么，RSP 都从字 0 重新开始等待（写入
 * 其 PC 会使其干净启动）。返回字 0 的 IMEM 地址，或 0。 */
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
        if (((w0 & 0xFFE0FFFFu) != 0x40002000u) ||                        /* mfc0 rt, $4（状态） */
            ((imem[(top >> 2) + 1u] & 0xFC00003Fu) != 0x00000024u) ||      /* 与 */
            ((imem[(top >> 2) + 2u] & 0xFC1FFFFFu) != 0x1400FFFEu) ||      /* bne rs, zero, -2 */
            (imem[(top >> 2) + 3u] != w0)) {
            continue;
        }
        return top;
    }
    return 0;
}

/* v12：保持。libdragon 的 RSP 队列运行 RDP，队列为空时自行暂停（一条
 * break：RSPQCmd_WaitNewInput），因此 RSP 在每个垂直消隐时都忙的游戏（全屏
 * 3D：GL 演示、Game Jam 的三个参赛作品）从未出现干净时刻。在这样的
 * 垂直消隐时，CPU 留在这里，直到 RSP 处理完其队列且 RDP 完成。
 * RSP 最终暂停，或停在状态等待中等待 CPU 处理其引发的全同步或
 * 同步点（在此之前它不会引发第二个，因此在 CPU 留在这里时该等待无法结束）：
 * 被我们暂停在那里后，它在已保存世界和当前世界中都从第一个字重新开始等待。
 * 期间挂起的线路由头部在读取时重新引发（同步的 DP、同步点的 SP；
 * AI 的重新填充是读取的静音；Compare 匹配会从冻结归还的时钟
 * 再次到来，即保持的开始）。若结束时 PI 或 SI 挂起（那些不会重新引发），
 * 或存在任何其他线路，则不做；转而等到下一个垂直消隐。
 * 成功时返回 1 并设置 st_hold。 */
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
            ok = 1u;                                      /* 自行休眠 */
            break;
        }
        uint32_t mi = MI_INTERRUPT & MI_INTR_MASK & 0x3Fu;
        if (!(sp & 0x380u) || !(mi & (MI_INTR_SP | MI_INTR_DP))) {   /* 信号 0..2 由 CPU 清除 */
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
        /* 从各种迹象看都是状态等待：暂停它并查看 */
        SP_STATUS = 2u;                                   /* 设置暂停 */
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
            SP_STATUS = 1u;                               /* 在其他位置：继续运行 */
        }
        t_sig = 0;
    }
    uint32_t mi = 0, ip = 0;
    if (ok) {
        /* PI 和 SI 完成它们已有的工作（游戏的一次 DMA：数毫秒） */
        uint32_t t1 = c0_count();
        while (((PI_STATUS & 3u) || (SI_STATUS & 3u)) && ((c0_count() - t1) < (46875u * 20u))) {
        }
        /* 冻结在将要处理 VI 中断的位置开始：计数器回绕，然后
         * 是线路（在此之后读取线路：RSP 最后发送的全同步会在命令标志
         * 清除后几微秒从管道退休，其中断属于该时刻；
         * Repairman vs Creatures 丢失了它，其 RSP 等待一个
         * 永远不会到来的服务） */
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
        }                                                 /* （没有全同步的列表会保持管道标志：至多 2 ms） */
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
        hold_count0 = hold_compare0 - 1024u;              /* 匹配落在处理器自身的几微秒内：它会再次到来 */
    }
    st_hold = RR_HOLD | ((mi & MI_INTR_SP) ? RR_SP : 0u) | ((mi & MI_INTR_DP) ? RR_DP : 0u) | (halted ? RR_RSP_RUN : 0u);
    hold_clock = 1u;
    crumb(19u, c0_count() - t0, (rsp_loop_pc << 16) | (mi << 8) | st_hold);
    return 1u;
}

/* 每次异常：挂起的保存/读取占用第一个干净的 RCP 中断。 */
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
        ip &= ~(1u << 15);                        /* 被屏蔽的 Compare 匹配：没有人在等待它 */
    }
    if (borrowed_mode()) {
        ip &= ~(1u << 15);                        /* 监视器在其时刻没有看到；在借用 DMA 期间
                                                   * 成熟的匹配属于冻结世界的未来 */
    }
    ST_DBG(st_dbg[7] = cause;)
    ST_DBG(st_dbg[8] = sr;)
    if (ip != CAUSE_IP2_RCP) {
        ST_DBG(st_dbg[2]++;)
        return;                                   /* 只有 RCP 线路，没有其他挂起 */
    }
    /* 借用模式：该时刻来自监视器，早于其暂存和钩子 DMA
     * （数十毫秒，期间下一个 VI 和 AI 的缓冲区交换到来：
     * 实时位将永远不会再读作单一中断，除非借用从没有音频交换到期的 VI 开始，
     * 否则每次借用都会超时） */
    /* 只有游戏已启用的中断才算数：游戏屏蔽并轮询的中断
     * （libdragon 永久保留 PI 的挂起）不是冻结世界会
     * 丢失的事件 */
    uint32_t mi = (borrowed_mode() ? borrow_mi : MI_INTERRUPT) & MI_INTR_MASK & 0x3Fu;
    ST_DBG(st_dbg[9] = mi;)
#if SC64SS_CARD_DIRECT
    /* 直连卡监视器也接受卡带传输结束，单独或与 VI 一起（流式
     * 场景在多数帧边界让 PI 忙碌，monitor.S mt_why）；其退出再次引发该线路
     * （mon_pi_owed_exit），状态也记录它（RR_PI）：与 VI 一起时时刻属于 VI，
     * 单独时是帧中时刻，如同 RSP 或 RDP 时刻 */
    if (borrowed_mode() && (mi == (MI_INTR_VI | MI_INTR_PI))) mi = MI_INTR_VI;
    if ((mi != MI_INTR_VI) && (mi != MI_INTR_SP) && (mi != MI_INTR_DP) && !(borrowed_mode() && (mi == MI_INTR_PI))) {
#else
    if ((mi != MI_INTR_VI) && (mi != MI_INTR_SP) && (mi != MI_INTR_DP)) {
#endif
        ST_DBG(st_dbg[3]++;)
        return;
    }
    if (mi & MI_INTR_VI) {
        st_wait++;                                /* （每帧都计数，因此等待可以结束） */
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
    /* RDP 的命令和 DMA 单元空闲，对于列表
     * 以全同步结束的游戏（所有零售作品）管道也空闲：管道标志会保持置起直到该同步
     * 退休，因此置起时该帧的 DP 中断仍会到来，在此保存的世界
     * 读取后会永远等待它（Wave Race 64 在其吸引演示中三次读取有一次冻结，
     * Banjo-Kazooie 五次中有一次；1.2 到 1.4 的测试为 libdragon
     * 让该标志通过）。libdragon 游戏在帧末尾没有同步
     * 并永久保持该标志置起（在没有任何可绘制内容的音频播放器每个节拍都
     * 置起）；不发送同步的零售游戏也会如此，因此经过
     * STATE_PIPE_WAIT 帧后再次放行该标志，读取时会自行运行
     * 此类状态需要的同步。 */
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
        st_hold_tries++;              /* v12：保持（见 state_hold） */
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
        /* （借用模式：监视器在因 SP/DP 完成时刻进入钩子之前
         * 已坚持等待帧边界；在此冻结时不会再有 VI 到来） */
        /* 干净的 SP/DP 完成时刻位于流水线中间：
         * 在帧之间冻结和
         * 解冻 RDP 的调度器（Banjo-Tooie）将状态保存在我们未捕获的 RDP 寄存器中，
         * 在那里读取会在首领过场动画中死锁。先坚持等到 RCP 空闲的 VI 中断；
         * RDP 在每个 VI 都忙的游戏（SM64 的城堡庭院）
         * 在 STATE_PREFER_VI 帧后仍会走后备路径。 */
        return;
    }
    st_dma_ticks = 0;
    vi_frz_begin(mi == MI_INTR_VI);
    if (st_pending != STATE_OP_LOAD) {
        rom_write_set(1u);            /* 状态、缩略图和帧复制发送到卡带 */
    }
    crumb(2u, st_pending, mi);
    if (st_pending == STATE_OP_MENU) {
        uint32_t r = menu_run(cause, mi);
        if (r == 3u) {                    /* 这里的 FreeCam：实时世界写入临时槽，然后是查看器 */
            st_view_live = 1u;
            st_pending = STATE_OP_SAVE;
            goto view_live;
        }
        if (r != 1u) {
            state_done(ST_OK);            /* 已关闭，或从内部保存：返回游戏 */
            return;
        }
        /* 已选择读取：st_slot 已设置，继续进入读取路径 */
    } else if (st_pending == STATE_OP_SAVE) {
view_live:
        if (st_view_live) {
            /* 拍照暂停：实时世界写入临时卡带槽（无卡槽、无镜像），
             * 然后下方读取路径读取它、查看它、再次读取并恢复 */
            st_slot = cart_scratch_take();
            if (!st_slot) {
                feedback_show("NO SLOT");
                state_done(ST_NO_STATE);
                return;
            }
            uint32_t saved = state_do_save(cause, mi);
            crumb(3u, saved, st_slot);
            if (saved == ST_OK) slot_patch_clean_frame(st_slot);   /* 从面板：其下方的帧（无暂存：没有） */
            if (saved != ST_OK) {
                cart_scratch_drop(st_slot);
                feedback_show("SAVE FAILED");
                state_done(saved);
                return;
            }
            st_view = 1u;
            goto load_path;
        }
        if (!st_slot) st_slot = card_bind(st_card, 0, st_prefer);   /* 为卡槽分配一个卡带槽 */
        if (!st_slot) {
            feedback_show("NO SLOT");
            state_done(ST_NO_STATE);
            return;
        }
        thumb_capture();
        uint32_t saved = state_do_save(cause, mi);
        crumb(3u, saved, st_slot);
        if (saved == ST_OK) {
            rom_write_set(0);             /* 在镜像之前：卡带忙于该写入的时间
                                           * 超过一次命令超时，因此后来的“关闭”会丢失 */
            card_set(st_card, st_hdr.flags, st_hdr.stamp, st_hdr.stamp_time, st_hdr.image_len);
            if (!sd_write_card2(st_card, st_slot, 0) && (sd_state == 1u)) {
                sd_pending_slot = st_slot;    /* pak 的镜像正在流式传输：这个排在它后面 */
            }
            feedback_show("STATE SAVED");
        } else {
            feedback_show("SAVE FAILED");
        }
        state_done(saved);
        return;
    }
load_path:
    st_view_done = 0;                 /* 本次读取自己的结论，不是上次查看的 */
    if (!st_slot) {                   /* 组合键、恢复或 PC：一个卡带槽，文件已读入 */
        st_slot = card_bind(st_card, 1u, st_prefer);
        if (!st_slot) {
            feedback_show("NO STATE");
            state_done(ST_NO_STATE);
            return;
        }
    }
    uint32_t status = state_do_load();
    if (status != ST_OK) {
        state_done(status);       /* 头部检查后这会让 RAM 半替换；至少 PC 能知道原因 */
        return;
    }
    if (st_view) {
        st_view = 0;
        st_view_done = 1u;
        st_view_status = view_run();  /* 已读取的帧，飞行中：RAM 和 RCP 随后任意 */
        status = state_do_load();     /* 再一次世界，完全如状态所示 */
        if (st_view_live) {
            cart_scratch_drop(st_slot);   /* 临时状态不属于任何人：其头部去除 */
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
    vi_frz_end();                 /* 在场开始时，已读取世界的 VI 设置放入之前 */
    state_finish_load();
    crumb(11u, st_hdr.ctx.epc, st_hdr.ctx.status);
    feedback_show((st_view_done && (st_view_status != ST_OK)) ? "NO FRAME TO FLY" : "STATE LOADED");   /* 被拒绝的 FreeCam 会说明：状态仍然被读取 */
    if (borrowed_mode() && st_view_done && (st_view_status != ST_OK)) {
        view_decline_notice();    /* 本次访问之后没有我们的节拍来传递消息：现在就画在帧上，持续一秒 */
    }
    state_done(ST_OK);            /* 回复在世界改变之前发出 */
    TR_STAGE = 7;
    reentry = 0;
    vi_resume_align();
    if ((st_hdr.hook_version >= 7u) && st_hdr.reserved[5]) {
        /* 已保存世界的时钟，最后一次，也是最终一次：state_do_load_body 设置了它，
         * 然后 vi_frz_end 放回了冻结自己的时钟（当前时钟），因此游戏
         * 下一帧会把保存以来的一切当作已流逝时间。Episode I Racer
         * 在该时间差上积分其物理：读取后悬浮艇会爆炸或
         * 从天上掉下来）。借用模式在此之后还有收尾段的区域复制，
         * 至多数帧。 */
        c0_set_count(st_hdr.reserved[5]);
        c0_set_compare(st_hdr.reserved[5] + st_hdr.compare_delta);
    }
    if (borrowed_mode()) {
        borrow_pc_ack(st_view_done ? st_view_status : ST_OK);   /* 查看以查看器的结论作答 */
        borrow_load_exit();       /* 我们下方的区域属于暂存区：监视器将其放回，然后 eret */
    }
    state_resume(&st_hdr.ctx);
}


/* ---- 手柄触发（无线保存/读取） ------------------------------
 * 游戏通过在其 RAM 缓冲区和 PIF RAM 之间 DMA 一个 64 字节 joybus 块
 * 来轮询手柄。SI 在 SI_DRAM_ADDR 中保留其上次 DMA 的 RDRAM 地址，
 * 因此无需知道 libultra 把它放在哪里就能为任何游戏找到该缓冲区。
 * 每个 VI 节拍从 RDRAM 读取该块一次
 * （非缓存，因此能看到 DMA 的字节），取通道 0 的按键字，
 * 当组合键保持 combo_hold 个节拍后排队保存/读取。
 * 绝不触碰 PIF RAM 本身：当 PIF 正处于事务中间时在那里进行 PIO 读取
 * 会卡住 SI，游戏的手柄读取永远无法完成
 * （在硬件上见过两次）。
 * 在 PIF 作答之前，该块仍持有 libultra 的 0xFF 填充字节，
 * 读起来像“所有按键”：该值会被拒绝。 */

/* 启动时配置块。菜单分支在暂存的 blob 中修补它
 * （hook_blob.h 带有其偏移），使用根据 ROM 大小计算出的槽位表；
 * PC 可以通过邮箱重写触发部分。默认值适用于
 * 8 MiB ROM（SM64）。非 static，便于 nm 报告它。 */
#define CFG_MAGIC       0x43464731u /* "CFG1" */
#define CFG_SLOTS_MAX   8u
struct hook_cfg {
    uint32_t magic;
    uint32_t slots_n;
    uint32_t slots[CFG_SLOTS_MAX];   /* 8 MiB 状态槽的卡带 PI 地址（0 = 无） */
    uint32_t combo_save;
    uint32_t combo_load;
    uint32_t combo_hold;             /* 组合键必须保持的节拍数 */
    uint32_t combo_enabled;
    uint32_t cur_slot;               /* 组合键使用的槽位 */
    uint32_t rom_size;               /* 信息用途，由菜单设置 */
    uint32_t sd_sectors[CFG_SLOTS_MAX]; /* 槽位的 SD 文件表中的扇区数（0 = 无文件） */
    uint32_t combo_menu;             /* 打开覆盖层 */
    uint32_t image_len;              /* 0 = 整个映像，0x400000 = 游戏从不使用扩展 pak */
    uint32_t feedback;               /* 快速组合键后在屏幕上显示“已保存/已读取状态” */
    uint32_t spare;
    uint32_t dev_watch[4];           /* 开发：监视器心跳每个节拍复制的 RAM 字
                                      * （0 = 无）；PC 在卡带上的暂存副本中设置它们 */
    uint32_t pc_req;                 /* 来自 PC 通过 USB 的请求，位于暂存副本中：op 在
                                      * 低字节（1 保存，2 读取，3 面板，5 截图），序列在
                                      * 高半部；监视器装备它，钩子清除它并作答 */
    uint32_t pc_ack;                 /* sequence << 16 | 0x100 | 上次请求的状态 */
    uint32_t pc_shot;                /* 上次截图去向（卡带 PI 地址；0 = 无） */
    uint32_t pc_pad;                 /* PC 的手柄，覆盖通道 0 的答案：buttons << 16 | x << 8 | y ... */
    uint32_t pc_padn;                /* …… 用于这些轮询：sequence << 16 | 轮询次数（monitor.S 保持计数） */
    uint32_t pc_spare[3];
    uint32_t combo_step;             /* 0xA0：逐帧步进按钮（步进模式；除非菜单另有说明，否则为 L） */
    uint32_t combo_shot;             /* 0xA4：截图按钮（轻按；0 = 无） */
    uint32_t shot_sectors;           /* 0xA8：截图文件的扇区大小（0 = 无文件；其区段
                                      * 表位于 SHOT_TABLE_PI，头块位于 SHOT_HDR_PI） */
    uint32_t shot_fill;              /* 0xAC：文件的下一个空闲扇区（启动时为 SHOT_HDR_SECTORS） */
    uint32_t shot_count;             /* 0xB0：其中的截图数（菜单在其下次启动时归档它们） */
    uint32_t card_n;                 /* 0xB4：索引列出的卡槽（文件）数；cur_slot 也计入其中 */
    uint32_t resume_card;            /* 0xB8：启动时要恢复的卡槽（+1）（备用位 8 告知监视器） */
    uint32_t card_flags;             /* 0xBC：位 0 卡已满（空闲槽少于请求），位 1 列表
                                      * 受映射区域限制 */
};
struct hook_cfg hook_cfg __attribute__((aligned(16))) = {
    CFG_MAGIC, 7u, {0x10800000u, 0x10FC8000u, 0x11790000u, 0x11F58000u, 0x12720000u, 0x12EE8000u, 0x136B0000u, 0u},
    0x0830u /* L + R + 方向键上 */, 0x0430u /* L + R + 方向键下 */, 12u, 1u, 0u, 0u, {0},
    0x3010u /* R + Z + Start（L + R + Start 是原装手柄的摇杆复位） */, 0u, 1u, 0u, {0u, 0u, 0u, 0u}, 0u, 0u, 0u, 0u, 0u, {0u, 0u, 0u},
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
    return (hook_cfg.spare & 0x20u) ? 1u : 0u;   /* hook_cfg.spare 位 5：无常驻钩子，监视器借用 */
}
static uint32_t step_button(void) {
    return hook_cfg.combo_step ? (hook_cfg.combo_step & 0xFFFFu) : 0x0020u;   /* 逐帧步进按钮（除非配置，否则为 L） */
}
static uint32_t image_len_max(void) {
    return borrowed_mode() ? STATE_IMAGE_LEN_B : STATE_IMAGE_LEN;
}
static uint32_t slot_len_cur(void) {
    /* 两种放置使用同一种槽位布局（借用方式，较大）：
     * 无论游戏以何种方式启动，菜单的槽位表和 SD 文件都相同，因此
     * 可以在不丢失状态的情况下切换慢动作选项（常驻钩子） */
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

static uint32_t pad_buf = 0;            /* 游戏 joybus 块的 RDRAM 地址（诊断） */
static uint32_t pad_btn_addr = 0;       /* 该块中通道 0 按键字的 RDRAM 地址 */
static uint32_t pad_si_age = 0;         /* 自上次 SI 完成提供按键以来的 VI 节拍数 */

/* 解析 RDRAM 地址 `base` 处的 joybus 块；取得通道 0 按键时返回 1。 */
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
            break;                       /* 块结束 */
        }
        if (t == 0xFFu) {
            i++;                         /* 填充 */
            continue;
        }
        if ((t == 0x00u) || (t == 0xFDu)) {
            ch++;                        /* 通道跳过 / 复位 */
            i++;
            continue;
        }
        uint32_t tx = t & 0x3Fu;
        uint32_t rxb = pif_byte(w, i + 1u);
        uint32_t rx = rxb & 0x3Fu;
        uint32_t cmd = pif_byte(w, i + 2u);
        if ((ch == 0u) && (cmd == 0x01u) && (rx >= 4u) && ((i + 4u) < 64u)) {
            if (rxb & 0xC0u) {
                return 1;                /* 无手柄 / 溢出：保留上次的值 */
            }
            uint32_t b = (pif_byte(w, i + 3u) << 8) | pif_byte(w, i + 4u);
            if (b == 0xFFFFu) {
                return 1;                /* libultra 的填充字节：PIF 尚未对此块作答 */
            }
            pad_buttons = b;
            pad_valid = 1;
            pad_buf = 0x80000000u | base;
            pad_btn_addr = 0xA0000000u | (base + i + 3u);
            return 1;
        }
        i += 2u + tx + rx;          /* 命令字节计入 tx */
        ch++;
    }
    return 0;
}

/* 每次 SI 传输完成：游戏的块是新鲜的，在 libultra
 * 交给游戏之前读取它。当组合键完全按住时，在块中清除其按键，
 * 使游戏永远不会对它们作出反应（按 Start 不暂停，按 Z 不下蹲）。 */
/* 完全按住的组合键对游戏隐藏的按键：是组合键自己的按键，而不是所有
 * 组合键共用的按键（按配置的 L 和 R）。游戏已经看到它们被按住，否则会在轻按
 * 方向键或 Start 周围看到它们被释放再按下（Mario 64 会将其
 * 当作镜头按键）。单独的组合键隐藏其全部按键。 */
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
        hide |= hook_cfg.combo_shot;      /* 截图按钮仅属于例程本身 */
    }
    return hide;
}

static void pad_si_tick(void) {
    if (!hook_cfg.combo_enabled && !(hook_cfg.spare & 4u)) {
        return;
    }
    /* 64 字节传输后，SI 的地址寄存器保存最后一个 8 字节单元的地址
     * （起始 + 0x38）。先尝试在那里结束的块。 */
    uint32_t a = SI_DRAM_ADDR & 0x00FFFFFFu;
    if ((hook_cfg.spare & 4u) && vpak_loaded && (a >= 0x38u) && (tramp_state != 1u)) {
        vpak_serve(a - 0x38u);       /* 虚拟 Controller Pak 回答通道 0 的配件命令
                                      * （回退：游戏的处理器已修补时，从那里提供响应） */
    }
    if (!hook_cfg.combo_enabled) {
        return;
    }
    uint32_t got = ((a >= 0x38u) && pad_parse(a - 0x38u)) || pad_parse(a);
    if (got) {
        pad_si_age = 0;               /* 本次节拍的刷新退让：下方会从此块中清除按住的组合键 */
    }
    if (got && pad_btn_addr) {
        uint32_t hide = pad_combo_hide();
        if (hide) {
            uint32_t w = ((uint32_t)*(volatile uint8_t *)pad_btn_addr << 8) | *(volatile uint8_t *)(pad_btn_addr + 1u);
            w &= ~hide;
            *(volatile uint8_t *)pad_btn_addr = (uint8_t)(w >> 8);
            *(volatile uint8_t *)(pad_btn_addr + 1u) = (uint8_t)w;
        } else if (speed_div == SPEED_STEP) {
            uint32_t sb = step_button();                       /* 步进按钮推进帧；游戏永远看不到它 */
            *(volatile uint8_t *)pad_btn_addr &= (uint8_t)~(sb >> 8);
            *(volatile uint8_t *)(pad_btn_addr + 1u) &= (uint8_t)~sb;
        }
    }
}

/* 每个 VI 节拍也如此：libdragon 游戏在关闭中断且完全没有异常的情况下
 * 处理其大多数手柄传输（其同步 joybus 路径轮询 SI 并自行确认），
 * 因此上面的完成事件永远看不到，按键会停留在启动留下的块中。
 * 当 SI 空闲时，其上次传输的块是完整的：从那里取按键。
 * 最坏晚一帧，而组合键要按住很多
 * 帧。 */
static void pad_vi_refresh(void) {
    if (!hook_cfg.combo_enabled || (SI_STATUS & 3u)) {
        return;
    }
    if (pad_si_age < 1000u) {
        pad_si_age++;
    }
    if (pad_si_age < 4u) {
        return;                       /* 最近见到过完成事件：其按键有效。每隔一帧才轮询的游戏
                                       * 否则会在中间帧重新读取其块，
                                       * 其中持有完成事件清除了的按住的组合键 */
    }
    uint32_t a = SI_DRAM_ADDR & 0x00FFFFFFu;
    if (!((a >= 0x38u) && pad_parse(a - 0x38u))) {
        pad_parse(a);
    }
}

/* 主机侧请求（组合键或之后的覆盖层）：无邮箱回复。 */
static void state_queue(uint32_t op) {
    if (st_pending || snap_active || (sd_state == 1u) || shot_state) {
        return;
    }
    if ((op != STATE_OP_LOAD) && (dbg_unlock_ok == 0)) {
        return;                       /* 卡带从未作答 */
    }
    {
        uint32_t st = 0;
        if (!card_info(hook_cfg.cur_slot, &st, 0, 0)) {
            return;                  /* 没有这样的卡槽（或未配置任何卡槽） */
        }
        if ((op == STATE_OP_LOAD) && !(st & 0xFFu)) {
            return;                  /* 那里没有保存任何内容 */
        }
        if ((op == STATE_OP_LOAD) && borrowed_mode() && (st & SLX_RESIDENT)) {
            return;                  /* 在开启慢动作时保存：需要它（面板会如此说明） */
        }
    }
    st_card = hook_cfg.cur_slot;
    st_slot = 0;                     /* 在时刻绑定到卡带槽（state_service） */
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
            shot_request();               /* 轻按：按下本身，没有按住 */
        }
    } else {
        combo_cnt_shot = 0;
    }
}


/* ---- SD 持久化 ----------------------------------------------------------
 * 每个槽位都可以在 SD 卡上有文件。菜单只分配一次（8 MiB，
 * 首扇区为标记 "STFR" + ROM CRC + 槽位），并在每次启动时
 * 将文件的区段表（其连续扇区范围）写入槽位的最后
 * 4 KiB，位于镜像范围之外。保存会在 SDRAM 复制后立即镜像到文件，
 * 异步进行（游戏运行时 MCU 流式传输 SDRAM -> SD），
 * 顺序如下：清零扇区覆盖文件的头，映像，头的其余部分，最后是头；
 * 中途断电会留下
 * 一个读起来为空的文件，而不是一个看似合理的损坏状态。
 * 若读取时其 SDRAM 槽位没有有效状态，则先从文件读回。
 * 在读取文件首扇区并发现其带有我们的标记或本 ROM 的状态之前，
 * 绝不写入任何内容，因此错误的表无法触碰
 * 卡上的其他任何东西。 */
#define SD_TABLE_OFF        0x007C7000u    /* STATE_SLOT_LEN - 0x1000：区段表的旧位置（1.8 之前：每个卡带槽一个） */
#define SD_RUNS_MAGIC       0x53445231u    /* "SDR1"，然后 n、总扇区数、n x {扇区, file_sector, 计数} */
#define SD_RUNS_MAX         64u
#define SD_FILE_SECTORS     0x3E30u        /* 普通状态文件的扇区数：头（16 KiB）+ 映像（7.75 MiB）+ RSP 的存储器（8 KiB） */
#define SD_MAGIC_FREE       0x53544652u    /* "STFR" */
#define SC64_CMD_SD_CARD_OP 0x69u          /* 'i' */
#define SC64_CMD_SD_SECTOR_SET 0x49u       /* 'I' */
#define SC64_CMD_SD_READ    0x73u          /* 's' */
#define SC64_CMD_SD_WRITE   0x53u          /* 'S' */
#define SD_OP_INIT          1u
#define SD_INIT_TIMEOUT_TICKS (46875u * 3000u)  /* 3 s */
#define SD_XFER_TIMEOUT_TICKS (46875u * 8000u)  /* 8 s */
#define SD_BRAM_SECTOR      (BRAM_BASE + 0x1000u)   /* 数据缓冲区中的暂存扇区 */
#define SD_BRAM_SECTOR_PI   0x1FFE1000u
#define ST_SD_FAIL          11u
_Static_assert(SD_TABLE_OFF == STATE_SLOT_LEN - 0x1000u, "the run table sits in the slot's last 4 KiB");
_Static_assert(SD_FILE_SECTORS == (STATE_IMAGE_OFF + STATE_IMAGE_LEN + STATE_RSP_LEN) / 512u, "normal file size");
#define SD_TABLE_OFF_B      0x0080F000u    /* 借用模式：STATE_SLOT_LEN_B - 0x1000 */
#define SD_FILE_SECTORS_B   0x4030u        /* 借用模式：头（16 KiB）+ 映像（8 MiB）+ RSP 的存储器（8 KiB） */
_Static_assert(SD_TABLE_OFF_B == STATE_SLOT_LEN_B - 0x1000u, "the run table sits in the borrowed slot's last 4 KiB");
_Static_assert(SD_FILE_SECTORS_B == (STATE_IMAGE_OFF + STATE_IMAGE_LEN_B + STATE_RSP_LEN) / 512u, "borrowed file size");
_Static_assert((STATE_ZERO_OFF + 512u) <= STATE_IMAGE_OFF, "the zero sector lies in the head");

struct sd_run {
    uint32_t sector;        /* 区段的第一个 SD 扇区 */
    uint32_t file_sector;   /* 以扇区为单位的文件偏移 */
    uint32_t count;
};
static struct sd_run sd_runs[SD_RUNS_MAX] = {{0, 0, 0}};
static uint32_t sd_run_n = 0;
static uint32_t sd_total = 0;              /* 表覆盖的文件扇区 */
#if SC64SS_CARD_DIRECT
static uint32_t cd_xfer(uint32_t fs, uint32_t ram, uint32_t n, uint32_t write);
static uint32_t cd_begin(uint32_t n, uint32_t scratch);
static uint32_t cd_write_header(void);
static uint32_t cd_index[1024] __attribute__((aligned(16)));
static uint32_t cd_shot_hdr[1024] __attribute__((aligned(16)));
static uint32_t cd_thumb_slot;
#endif
/* 镜像按顺序写入文件段列表（每段是连续的槽位范围） */
struct sd_seg {
    uint32_t file_sector;
    uint32_t count;
    uint32_t src;           /* 段首扇区的卡带 PI 地址 */
};
static struct sd_seg sd_segs[4] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
static uint32_t sd_seg_n = 0, sd_seg_i = 0, sd_seg_off = 0;
/* 镜像分块并限速：一次 8 MiB 写入会独占卡带的 SDRAM，
 * 从卡带流式读取的游戏（Turok 2）在整个写入期间都会卡顿。 */
#define SD_CHUNK_SECTORS 256u              /* 每条 SD 写命令 128 KiB */
#define SD_GAP_TICKS     1u                /* 各块在连续的节拍中依次跟随 */
static uint32_t sd_chunk_len = 0, sd_gap = 0, sd_inflight = 0;
/* libdragon 游戏可能自己驱动卡带的命令寄存器（通过 USB 记录日志的
 * 构建），因此在某个节拍发出、在稍后节拍收集的写入在期间对它敞开：
 * 卡带仅在其固件处理命令时才读取命令的两个参数字，而到那时游戏的下一次打印
 * 已将自己的字放在那里。我们的扇区写入带着打印的头作为计数发出，
 * 卡带拒绝了它（参数错误，每个日志构建尝试时都如此）。这样的 ROM
 * 会在节拍内写入每个块，此时游戏无法访问寄存器，并使用更小的块，
 * 使每个节拍的停顿保持短暂。 */
static uint32_t sd_sync = 0;                 /* 0 尚未决定，1 发出并收集（零售），2 在节拍内 */
static uint32_t sd_sync_mode(void) {
    if (sd_sync == 0) sd_sync = rom_is_libdragon() ? 2u : 1u;
    return sd_sync == 2u;
}
static void sd_chunk_done(void);
static void sd_fail(void);
static uint32_t sd_state = 0;         /* 0 空闲，1 镜像写入进行中，2 上次操作失败 */
static uint32_t sd_slot = 0;          /* 正在镜像的槽位（卡带 PI 地址） */
static uint32_t sd_inited = 0;
static uint32_t sd_last_error = 0;    /* 失败命令的 DATA0 << 16 | DATA1，或本地代码 */
static uint32_t sd_writes_done = 0;
static uint32_t sd_reads_done = 0;
static uint32_t sd_pending_slot = 0;  /* 等待在 pak 镜像之后的状态镜像 */

/* 类似 sc64_command，但有自己的超时并捕获错误字。 */
/* 游戏可能自己与卡带通信（通过 USB 记录日志的 libdragon 构建共享这些
 * 寄存器）：其自己的命令可能在进行中，或参数已暂存，或结果尚未读取。
 * 等它的命令结束，并在我们的命令之后放回它的两个字。 */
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

/* 发出命令并立即返回；sd_service() 收集结果。 */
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

/* 菜单写入的文件区段表（PIO 读取）：各段必须按顺序从扇区 0
 * 铺满整个文件。 */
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


/* 包含某文件扇区的区段，或 SD_RUNS_MAX */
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

/* 将文件的首扇区（头）读入 BRAM 暂存扇区。 */
static uint32_t sd_read_header_sector(void) {
    uint32_t sec = sd_file_sector(0);
    if (sec == 0) return 0;
    if (!sc64_command_long(SC64_CMD_SD_SECTOR_SET, sec, 0, CMD_TIMEOUT_TICKS)) return 0;
    if (!sc64_command_long(SC64_CMD_SD_READ, SD_BRAM_SECTOR_PI, 1u, SD_XFER_TIMEOUT_TICKS)) return 0;
    return 1;
}

/* 文件的首扇区必须带有本 ROM 和卡槽的新文件标记，
 * 或是本 ROM 的状态。 */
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

/* 一次 SD_WRITE：当前段的下一个块，绝不跨越区段边界。 */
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

/* 开始将卡带槽的状态镜像到卡槽 n 的文件（保存后，或按
 * 请求）；head_only：仅头部的扇区（恢复标记）。 */
#if !SC64SS_CARD_DIRECT
static uint32_t sd_write_card2(uint32_t n, uint32_t base, uint32_t head_only) {
    uint32_t image_off = 0, image_len = 0, map = card_map_pi(n);
    if (!map) return 0;                                   /* 此卡槽没有文件 */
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
    /* 槽位的头说明其中有多少是状态 */
    uint32_t hb = base | 0xA0000000u;
    if (!pio_read(hb + 0x0Cu, &image_len) || !pio_read(hb + 0x64u, &image_off) ||
        (image_off < STATE_HDR_LEN) || (image_off & 511u) || (image_len == 0)) {
        sd_last_error = 0xCCCC0000u;
        crumb(13u, 14u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    uint32_t head = image_off / 512u, isect = (image_len + 511u) / 512u;
    /* v10 状态将 RSP 的存储器紧跟在映像之后保存（STATE_RSP_LEN）：文件有空间时
     * 它们随之写入卡（本版本创建的每个文件都有空间；
     * 在此之前镜像停在映像处，断电后读取的状态从
     * 卡带存储器仍残留的内容取 RSP 的存储器） */
    if ((head + isect + STATE_RSP_LEN / 512u) <= sd_total) isect += STATE_RSP_LEN / 512u;
    if ((head + isect) > sd_total) {
        sd_last_error = 0xCCCD0000u | ((head + isect) & 0xFFFFu);   /* 文件对此状态来说太小 */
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
        /* 头部的扇区覆盖文件的，其余文件保持原样 */
        sd_segs[0].file_sector = 0; sd_segs[0].count = STATE_HDR_LEN / 512u; sd_segs[0].src = base;
        sd_seg_n = 1;
    } else {
        /* 清零扇区先覆盖文件的头，然后是映像、头的其余部分，最后是头 */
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
/* 直连卡：保存自己写入了文件；恢复标记重写头部的扇区 */
static uint32_t sd_write_card2(uint32_t n, uint32_t base, uint32_t head_only) {
    (void) base;
    if (!head_only) return 1u;
    if (!cd_begin(n, 0)) return 0;
    return cd_write_header();
}
#endif

/* 按卡带地址：它持有的卡槽（开发邮箱；等待过 pak 镜像的镜像） */
static uint32_t CD_UNUSED sd_write_begin(uint32_t slot_base) {
    uint32_t n = card_of_base(slot_base);
    return (n == SLX_NONE) ? 0 : sd_write_card2(n, slot_base, 0);
}

/* 截图文件的首扇区必须带有本 ROM 和索引的新文件标记：
 * 菜单位于分配文件时写入，之后绝不覆盖其他任何内容。 */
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

/* 截图文件中容纳另一帧的空间（单帧 PNG 可能的最大值） */
static uint32_t shot_room(void) {
    return hook_cfg.shot_sectors && (hook_cfg.shot_count < SHOT_ENTRIES_MAX) &&
           ((hook_cfg.shot_fill + FRAME_STASH_LEN / 512u) <= hook_cfg.shot_sectors);
}

/* 一张截图（帧暂存区中 len 字节的 PNG）追加到截图文件：
 * PNG 写入填充位置，然后是带有新计数和该截图条目的头块
 * （先更新卡带上的副本；头之前失败的写入会让文件的计数
 * 保持原样）。若状态的镜像正在进行，它等待轮到自己
 * （在其完成之前不会重用暂存区）。 */
#if SC64SS_CARD_DIRECT
/* 直连卡：PNG 已在文件中（shot_capture 在填充位置流式写入）；
 * 头块获得条目、计数和新填充位置，并写入文件的首批扇区，
 * 扇区 0 最后 */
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

/* 截图写入失败：文件的头仍显示之前的计数 */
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


/* 每个 VI 节拍：收集进行中的写入，启动下一个块。 */
static uint32_t sd_retry = 0;          /* 错误读取后再次发出的块 */

/* 永久失败的写入：镜像停止，排在后面的截图也会丢失 */
static void sd_fail(void) {
    sd_state = 2;
    sd_inflight = 0;
    if (sd_kind == 1u) {
        shot_write_failed();
        feedback_show("SCREENSHOT LOST");
    }
    sd_kind = 0;
    sd_shot_pending = 0;
}

/* 一块已写入：下一块在下一节拍，或镜像完成（排在后面的开始） */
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
        rom_write_set(0);             /* 以防冻结结束时的“关闭”丢失 */
        if (sd_shot_pending) {        /* 有截图排在此之后（其帧在暂存区中） */
            sd_shot_pending = 0;
            sd_write_begin_shot(sd_shot_len);
            return;
        }
        if (sd_pending_slot) {        /* 有状态镜像排在此之后 */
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
                sd_inflight = 0;          /* 相同的块再来一次：错误读取可能是游戏自己的
                                           * 命令（通过 USB 记录日志的构建） */
                sd_gap = 0;
                return;
            }
            sd_fail();
            return;
        }
        sd_chunk_done();
        return;
    }
    if (++sd_gap < SD_GAP_TICKS) return;        /* 放行游戏的卡带读取 */
    sd_issue_chunk();
}

/* 将已加载区段的文件扇区 [from, to) 读入基址处的卡带存储器。 */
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

/* 将卡槽 n 的文件读入基址处的卡带槽（同步，期间游戏冻结）：
 * 先读扇区 1..，最后读头部扇区，因此中断的读取不会在不完整的映像上
 * 留下有效头。文件不含本 ROM 的状态时返回 0。 */
static uint32_t CD_UNUSED sd_read_card(uint32_t n, uint32_t base) {
    uint32_t w0 = 0, ver = 0, image_len = 0, image_off = 0, h1 = 0, h2 = 0, crc1 = 0, crc2 = 0, map = card_map_pi(n);
    if (!map || (sd_state == 1u)) return 0;
    crumb(9u, base, n);
    if (!sd_ensure_init() || !sd_load_runs_at(map) || !sd_read_header_sector()) {
        crumb(13u, 9u, sd_last_error);
        sd_state = 2;
        return 0;
    }
    /* 头部扇区说明它是否为状态及长度。长度对照槽位容量
     * （STATE_IMAGE_LEN_B）检查，而不是此放置的映像：在卡带放置中
     * 制作的全 RAM 状态也会为常驻钩子读回，其读取将其钳制到
     * 7.75 MiB（hdr_status 也是如此）；若对照 image_len_max() 检查则会拒绝，
     * 断电后的恢复或读取会得到
     * “无状态” */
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
    if ((total + STATE_RSP_LEN / 512u) <= sd_total) total += STATE_RSP_LEN / 512u;   /* 映像之后的 RSP 存储器 */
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

/* 按卡带地址（开发邮箱；读取的后备路径） */
static uint32_t CD_UNUSED sd_read_slot(uint32_t slot_base) {
    uint32_t n = card_of_base(slot_base);
    return (n == SLX_NONE) ? 0 : sd_read_card(n, slot_base);
}

/* 将文件的头部（头和缩略图）读入暂存区域，供面板使用 */
#if SC64SS_CARD_DIRECT
static uint32_t sd_read_head(uint32_t n) {    /* 直连卡：面板的 thumb_draw 自己读取文件 */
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


/* ---- 卡槽 ---------------------------------------------------------------
 * 菜单在启动时写入的索引（SLOT_INDEX_PI）和映射（SLOT_MAPS_PI）。
 * 钩子保持索引：保存填充一个条目，删除清除一个条目，卡带
 * 表说明每个卡带槽持有哪个卡槽（即缓存），最近最少使用的
 * 先淘汰。每次写入都是一次 PIO 存储，期间让卡带可写。 */
#if SC64SS_CARD_DIRECT
/* 直连卡：索引是菜单构建的索引的 RAM 副本（cd_tables_init）；文件
 * 是真相，菜单每次启动都从文件重建它 */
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

/* 索引列出的卡槽（0：无索引） */
static uint32_t card_count(void) {
    uint32_t magic = 0, n = 0;
    if (!slx_rd(0, &magic) || (magic != SLX_MAGIC) || !slx_rd(4u, &n)) return 0;
    if (n > CARD_SLOTS_MAX) n = CARD_SLOTS_MAX;
    return (n < hook_cfg.card_n) ? n : hook_cfg.card_n;
}

/* 卡槽的条目：状态（0 = 空；持有它的卡带槽 + 1 位于位 8..15）、日期、时间 */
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

/* 卡槽扇区映射的卡带地址（0 = 无）；直连卡：映射在闪存中 */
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

/* 卡带槽持有的卡槽（SLX_NONE：空闲） */
static uint32_t cart_card(uint32_t p) {
    uint32_t v = 0;
    if ((p >= hook_cfg.slots_n) || !slx_rd(SLX_CART + 8u * p, &v) || (v == 0)) return SLX_NONE;
    return v - 1u;
}

/* 卡带地址背后的卡槽：它所持有的那个，否则为其自身编号（开发
 * 邮箱和等待中的镜像按地址指定卡带槽） */
static uint32_t card_of_base(uint32_t base) {
    uint32_t p = sd_slot_index(base);
    if (p >= CFG_SLOTS_MAX) return SLX_NONE;
    uint32_t n = cart_card(p);
    return (n != SLX_NONE) ? n : p;
}

/* 索引写入需要卡带可写；调用者的设置之后恢复 */
static uint32_t slx_wren(void) {
    uint32_t was = rom_write_enabled;
    if (!rom_write_set(1u)) return 0xFFu;
    return was;
}
static void slx_wrdone(uint32_t was) {
    if ((was != 0xFFu) && !was) rom_write_set(0);
}

/* 保存到卡槽 n 后：从头部取条目（保留卡带槽字节）；第 16 位
 * 表示映像是常驻放置的 7.75 MiB（在开启慢动作时保存） */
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

/* 卡槽 n 对应的卡带槽：正在持有它的那个，否则空闲的，否则是
 * 最近最少使用且镜像未在进行或等待中的；`prefer` 指定一个（0xFF：
 * 任意）。被淘汰的卡槽忘记其卡带槽，且卡带槽的头部魔数
 * 首先清零，因此中途停止的保存或读取不会让其他状态的头留在
 * 不完整的映像上。带 `read` 时读入文件。无法取得时返回 0。 */
#if SC64SS_CARD_DIRECT
/* 直连卡：无需绑定卡带槽；卡槽必须存在（读取时还必须持有状态），
 * 实现体通过 st_card 流式传输。令牌代替卡带地址。 */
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
    if (st & 0xFF00u) {                                   /* 已在卡带中 */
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
            if (((sd_state == 1u) && (sd_slot == base)) || (sd_pending_slot == base)) continue;   /* 其镜像正在流式传输 */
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
    if ((old != SLX_NONE) && (old != n)) {                /* 被淘汰的卡槽忘记其卡带槽 */
        uint32_t ost = 0;
        slx_rd(SLX_CARD + 12u * old, &ost);
        slx_wr(SLX_CARD + 12u * old, ost & 0xFFu);
    }
    pio_write(0xA0000000u | (base + STATE_HDR_OFF), 0);   /* 不让其他状态的头留在接下来写入的内容上 */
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

/* 删除卡槽 n：新文件标记覆盖其文件的首扇区（在此写出，
 * 游戏冻结），索引条目清除，其卡带槽释放。 */
#if SC64SS_CARD_DIRECT
/* 直连卡：通过窗口将新文件标记覆盖文件首扇区，清除 RAM 条目 */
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
    if (st & 0xFF00u) {                                   /* 其卡带槽再次空闲 */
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
/* ---- 直连卡模式：流式传输原语 ------------------------------------------
 * 传输通过数据缓冲区中的窗口在 RAM（PI 可 DMA 的任何 8 字节对齐地址）和
 * 已加载区段的文件之间移动整扇区，每条命令最多
 * CD_WIN_SECTORS，绝不跨越区段边界。卡带在每次传输后按计数推进其扇区，
 * 因此仅当位置变化时才发出 SD_SECTOR_SET。
 * 调用者必须写回（写入）或无效化（读取）RAM 缓冲区的缓存行：
 * dcache_writeback_all 两者都做。 */
static uint32_t cd_index[1024] __attribute__((aligned(16))) = {0};
static uint32_t cd_shot_hdr[1024] __attribute__((aligned(16))) = {0};
static uint32_t cd_thumb_slot = 0;
static uint32_t cd_inited = 0;
static uint32_t cd_next_sec = 0;        /* 上次传输后的卡位置（0：未知） */
static uint32_t cd_xfers = 0;           /* 诊断：已完成的传输 */
static uint32_t cd_stash_sec = 0;       /* 卡带借用：暂存文件的首扇区（闪存表） */
static uint32_t cd_image_xfer = 0;      /* 卡带借用：进行中的传输是映像的（钩子下方的区域
                                         * 此时来自/去往暂存文件）；钩子自己的缓冲区也位于
                                         * 该区域中，绝不能走那条路径 */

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
            /* 卡带借用：钩子下方的区域本次访问在暂存文件中，因此
             * 其字节通过窗口在两个文件之间移动，不涉及 RAM；块
             * 在区域边缘停止 */
            if ((phys < 0x007D0000u) && ((phys + k * 512u) > 0x007D0000u)) k = (0x007D0000u - phys) / 512u;
            if ((phys < 0x007F0000u) && (phys >= 0x007D0000u) && ((phys + k * 512u) > 0x007F0000u)) k = (0x007F0000u - phys) / 512u;
            if ((phys >= 0x007D0000u) && (phys < 0x007F0000u)) {
                uint32_t ss = cd_stash_sec + (phys - 0x007D0000u) / 512u;
                if (!cd_stash_sec) { sd_last_error = 0xEEEA0000u; cd_next_sec = 0; return 0; }
                if (write) {                          /* 暂存区的扇区 -> 窗口 -> 文件的扇区 */
                    if (!sc64_command_long(SC64_CMD_SD_SECTOR_SET, ss, 0, CMD_TIMEOUT_TICKS) ||
                        !sc64_command_long(SC64_CMD_SD_READ, CD_WIN_PI, k, SD_XFER_TIMEOUT_TICKS) ||
                        !sc64_command_long(SC64_CMD_SD_SECTOR_SET, sec, 0, CMD_TIMEOUT_TICKS) ||
                        !sc64_command_long(SC64_CMD_SD_WRITE, CD_WIN_PI, k, SD_XFER_TIMEOUT_TICKS)) { cd_next_sec = 0; return 0; }
                } else {                              /* 文件的扇区 -> 窗口 -> 暂存区的扇区 */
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

/* 卡槽 n 的文件（或临时文件）：已加载其区段，已检查其首扇区
 * （本 ROM 的状态，或它的新文件标记） */
static uint32_t cd_begin(uint32_t n, uint32_t scratch) {
    uint32_t map = scratch ? CD_SCRATCH_TABLE_PI : card_map_pi(n);
    cd_next_sec = 0;
    if (!map || !sd_ensure_init() || !sd_load_runs_at(map)) return 0;
    if (!sd_verify_card(scratch ? CD_SCRATCH_N : n)) return 0;
    cd_next_sec = 0;                    /* （读取头部扇区移动了卡的位置） */
    return 1u;
}

/* st_hdr 覆盖文件的前 4 KiB：扇区 1..7，然后 0（其校验和由调用者计算） */
static uint32_t cd_write_header(void) {
    dcache_writeback_all();
    return cd_xfer(1u, (uint32_t)(uintptr_t)&st_hdr + 512u, STATE_HDR_LEN / 512u - 1u, 1u) &&
           cd_xfer(0, (uint32_t)(uintptr_t)&st_hdr, 1u, 1u);
}

/* 从闪存副本读入索引和截图头，仅一次；供 PC 使用的 cfg 镜像。
 * 卡带借用：每次访问都从 blob 的新副本开始，因此 cfg 来自
 * 镜像（访问之间的真相），索引从文件的首扇区重建，
 * 截图头从其文件读取，暂存文件的扇区从闪存表读取。 */
static void cd_tables_init(void) {
    lp_alt_layout = (hook_cfg.spare >> 17) & 1u;   /* 备选向量页布局：启动的字位于别处 */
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

/* 直连卡：状态直接写入卡上的文件（卡槽 st_card，或实时 FreeCam 的临时
 * 文件），通过窗口，全程游戏冻结。文件布局
 * 与每个构建写入的相同：清零扇区先覆盖头（中断的写入
 * 不留下有效状态），然后是映像、RSP 的存储器、缩略图和头部
 * 的零、头部的扇区 1..7，最后是扇区 0。 */
static uint32_t cd_save_body(uint32_t cause, uint32_t mi) {
    uint32_t scratch = st_view_live;
    state_capture(cause, mi);
    if (borrowed_mode()) borrow_diag_words(1u);   /* entry.S 阶段标记下方游戏的原始字，用于映像 */
    dcache_writeback_all();
    uint32_t ilen = st_hdr.image_len, roff = STATE_IMAGE_OFF + ilen;
    if (!cd_begin(st_card, scratch)) return ST_SD_FAIL;
    if (((roff + STATE_RSP_LEN) / 512u) > sd_total) {
        sd_last_error = 0xCCCD0000u | (((roff + STATE_RSP_LEN) / 512u) & 0xFFFFu);   /* 文件对此状态来说太小 */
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
    /* 1. 清零扇区覆盖文件的头 */
    for (uint32_t i = 0; i < sizeof(bounce) / 4u; i++) {
        ((vu32 *)bounce)[i] = 0;
    }
    dcache_writeback_all();
    if (!cd_xfer(0, (uint32_t)(uintptr_t)bounce, 1u, 1u)) return ST_SD_FAIL;
    /* 2. 映像，来自 RAM（卡带借用：钩子下方的区域来自暂存文件） */
    cd_image_xfer = 1u;
    if (!cd_xfer(STATE_IMAGE_OFF / 512u, STATE_IMAGE_BASE, ilen / 512u, 1u)) { cd_image_xfer = 0; return ST_SD_FAIL; }
    cd_image_xfer = 0;
    /* 3. RSP 的存储器（先 DMEM，后 IMEM），通过 RSP 缓冲区 */
    for (uint32_t half = 0; half < 2u; half++) {
        const vu32 *src = (const vu32 *)(0xA4000000u + half * 0x1000u);
        for (uint32_t i = 0; i < 1024u; i++) {
            st_spmem[i] = src[i];
        }
        dcache_writeback_all();
        if (!cd_xfer(roff / 512u + half * 8u, (uint32_t)(uintptr_t)st_spmem, 8u, 1u)) return ST_SD_FAIL;
    }
    /* 4. 头的扇区 8..31：缩略图（19 个扇区），然后零直到映像 */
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
    /* 5. 头：扇区 1..7，然后扇区 0 */
    st_hdr.dma_ticks = st_dma_ticks;
    st_hdr.wait_frames = st_wait;
    st_hdr.checksum = 0;
    st_hdr.checksum = hdr_checksum(&st_hdr);
    if (!cd_write_header()) return ST_SD_FAIL;
    return ST_OK;
}

/* 直连卡：状态从卡上的文件通过窗口进入 RAM：先读头以进行检查
 * （标记或其他 ROM 的状态在此停止，RAM 不受影响），然后是映像
 * （显示缓冲区的块最后），然后 RSP 的存储器。 */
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
    boot_words_copy(0);           /* 本次启动的引擎入口字，在复制后放回 */
    uint32_t ilen = h->image_len, ioff = h->image_off;
    if (ilen > image_len_max()) {
        ilen = image_len_max();
    }
    ov_disp_range(&ds, &dl);      /* 显示的缓冲区最后：画面保持到已读取时刻出现 */
    cd_image_xfer = 1u;           /* （卡带借用：钩子下方的区域进入暂存文件） */
    for (uint32_t pass = 0; pass < 2u; pass++) {
        if (pass == 1u) cd_load_hide(ds, dl);   /* 显示缓冲区的块在数帧内陆续写入：期间关闭屏幕 */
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
    if (borrowed_mode()) borrow_diag_words(0);    /* 阶段标记下方已读取世界的原始字，用于收尾段 */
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


/* ---- 虚拟 Controller Pak ---------------------------------------------------
 * 一个 32 KiB 的 pak 映像驻留在钩子中（vpak_img），从卡带加载一次，
 * 菜单位于此处放置游戏的 pak 文件，并在每个 SI 中断时从 RAM 作答：
 * 在游戏的处理器运行之前重写游戏自己的 joybus 块，因此
 * 配件读取（命令 2）得到映像的块及其 CRC，配件
 * 写入（命令 3）落入映像并返回其 CRC，识别
 * 命令（0 或 0xFF）报告存在 pak。地址 0x8000 及以上（bank 选择和
 * 震动探测）读作零，这正是 Controller Pak 的
 * 回答；因此开启此项时永远看不到 Rumble Pak。仅端口 1。
 * 脏映像按节拍以 4 KiB 块写回卡带，在最后一次写入后一秒半，
 * 然后通过镜像写入 SD 文件。 */
#define VPAK_TABLE_OFF    0x8000u          /* pak 文件的区段表，位于映像之后 */
#define VPAK_BLOCKS       (VPAK_LEN / 32u)
#define VPAK_SETTLE_TICKS 90u
#if SC64SS_CARD_DIRECT
static uint32_t vpak_img[4] __attribute__((aligned(16))) = {0};   /* 直连卡：无虚拟 pak（菜单从不设置其位） */
#else
static uint32_t vpak_img[VPAK_LEN / 4u] __attribute__((aligned(16))) = {0};
#endif
static uint32_t vpak_loaded = 0;
static uint32_t vpak_dirty = 0, vpak_dirty_tick = 0, vpak_flushing = 0, vpak_sd_pending = 0;
static uint32_t vpak_dirty_mask = 0, vpak_flush_mask = 0;   /* 自上次刷新以来写入的 / 本次刷新中仍待复制的 2 KiB 区域 */
static uint32_t vpak_reads = 0, vpak_writes = 0, vpak_probes = 0;   /* 诊断 */
/* pak 的端口和存在状态，实时：面板的 VIRTUAL PAK 行在游戏内
 * 改变它们（开发时 PC 也可以）。移除后，通道留给真实插槽中的内容：
 * 游戏随后会找到 Rumble Pak，或什么都找不到。变更后
 * 通道上的下一次识别会报告一次“pak changed”，如同 PIF 在
 * 交换后所做，因此保留自己对插槽认知的游戏会再次查看。借用模式下
 * 相同的位位于控制块的 +0x38 字中（PAK_CTL_LIVE），菜单
 * 在启动时写入，监视器的服务器在每个块读取，面板的
 * 借用重写它（pak_live_store）。 */
#define PAK_LIVE_IN     0x10u          /* 已插入 */
#define PAK_LIVE_PULL   0x20u          /* 下一次识别报告“pak changed” */
#define PAK_LIVE_FAKE   0x40u          /* 开发：空插槽回答为 Rumble Pak（仅常驻钩子） */
static uint32_t vpak_ch = 0;           /* 虚拟 pak 所在的通道（port - 1） */
static uint32_t vpak_in = 1;           /* 1 已插入；0 已移除 */
static uint32_t vpak_pull = 0;         /* 通道下一次识别时挂起的“pak changed” */
static uint32_t vpak_live_init = 0;    /* 端口从 hook_cfg 取一次（常驻钩子） */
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
/* 常驻钩子：端口来自启动配置（备用位 12..13），已插入 */
static void pak_live_from_cfg(void) {
    if (vpak_live_init) return;
    pak_live_set(((hook_cfg.spare >> 12) & 3u) | PAK_LIVE_IN);
}
/* 来自面板或 PC 的变更：拔出（端口 0）或在端口 1..4 插入；“pak changed”一次 */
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

/* 配件数据 CRC，按 libdragon 和 libultra 的计算方式 */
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

/* RDRAM `base` 处的 joybus 块（非缓存）：pak 所在通道的
 * 配件命令就地回答；移除后，通道保持原样，除了
 * 那一次“pak changed”报告。返回回答了多少条。 */
static uint32_t vpak_serve(uint32_t base) {
    if ((base == 0) || (base & 7u) || (base > 0x007FFFC0u)) return 0;
    volatile uint8_t *b = (volatile uint8_t *)(0xA0000000u | base);
    uint8_t tmp[32];
    uint32_t i = 0, ch = 0, served = 0;
    while (i < 63u) {
        uint32_t t = b[i];
        if (t == 0xFEu) break;                       /* 块结束 */
        if (t == 0xFFu) { i++; continue; }           /* 填充 */
        if ((t == 0x00u) || (t == 0xFDu)) { ch++; i++; continue; }   /* 通道跳过 / 复位 */
        uint32_t rxb = b[i + 1u];
        uint32_t tx = t & 0x3Fu, rx = rxb & 0x3Fu, cmd = b[i + 2u];
        if ((tx == 0) || ((i + 2u + tx + rx) > 64u)) {
            break;                                                    /* 终究不是块 */
        }
        if ((ch == vpak_ch) && !(rxb & 0xC0u)) {   /* pak 的通道，且那里有手柄作答（没有手柄的端口
                                                     * 保持 PIF 报告的样子：无手柄） */
            uint32_t ident = ((cmd == 0x00u) || (cmd == 0xFFu)) && (tx == 1u) && (rx == 3u);
            uint32_t rd = (cmd == 0x02u) && (tx == 3u) && (rx == 33u);
            uint32_t wr = (cmd == 0x03u) && (tx == 35u) && (rx == 1u);
            uint32_t answer = vpak_in;             /* 已移除：真实插槽自己作答 …… */
            if ((cmd == 0x02u) || (cmd == 0x03u)) {
                VPAK_TRACE(cmd, rxb, b[i + 5u], (((uint32_t)b[i + 3u] << 8) | b[i + 4u]) >> 5);
            }
            if (ident) {
                if (answer) {
                    b[i + 1u] = (uint8_t)rx;                                /* 无接收错误 */
                    b[i + 5u] = (uint8_t)((b[i + 5u] | 0x01u | (vpak_pull ? 0x02u : 0u)) & (vpak_pull ? 0xFFu : 0xFDu));   /* 存在 pak；变更后报告一次“pulled” */
                    vpak_probes++;
                    served++;
                } else if (vpak_pull) {
                    b[i + 5u] |= 0x02u;                                     /* “pak changed”：游戏再次查看 */
                    served++;
                }
                vpak_pull = 0;
            } else if ((rd || wr) && answer) {
                uint32_t blk = (((uint32_t)b[i + 3u] << 8) | b[i + 4u]) >> 5;
                uint32_t img = (answer == 1u) && (blk < VPAK_BLOCKS);      /* 映像；0x8000 及以上读作零，如同
                                                                            * Controller Pak（回显 bank 字节是 Rumble Pak 的
                                                                            * 回答，会让 osMotorInit 将此 pak 当作它） */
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
                        vpak_dirty_mask |= 1u << (blk >> 6);       /* 其 2 KiB 区域：刷新只复制这些 */
                    }
                    vpak_writes++;
                }
                b[i + 37u] = (uint8_t)vpak_crc(tmp);
                b[i + 1u] = (uint8_t)rx;
                served++;
            }
        }
        i += 2u + tx + rx;          /* 命令字节计入 tx */
        ch++;
    }
    return served;
}

/* ---- 从游戏处理器内部提供服务 ----------------------------------------
 * 该块在 SI 中断时、游戏的处理器运行之前得到回答。这会
 * 漏掉 libultra 的 __osException 在处理另一个中断时发现已经挂起的完成事件
 * （每个挂起的 MI 位在一次处理中全部服务，不会为第二个引发
 * 异常，钩子永远看不到它），随后游戏读取真实控制器对 pak 命令的
 * 回答：没有 pak。在每个异常时等待进行中的传输能堵住这一点，代价至多一次 joybus 事务
 * （约 1 ms），且当异常是 VI 时表现为抖动；在传输进行中时
 * 在 MI 中屏蔽 SI 会泄漏进 libultra 的每线程掩码（每个异常时从
 * 硬件保存，每次分派时恢复）并把每次传输都拖到下一节拍。因此处理器本身被修补：
 * 在其 SI 确认处，字
 *     lui rX, 0xa480 / sw zero, 0x18(rX) / jal send_mesg / li a0, OS_EVENT_SI*8
 * 变成跳转到 vpak_tramp（entry.S），它回答该块，然后执行
 * 那些字原本做的事。该站点通过从游戏原始 0x180 向量（由启动修补器
 * 移到 0x120）按模式查找；通过 TLB 映射运行处理器的游戏
 * （Turok 2，位于 0x0029xxxx）通过物理页读取和修补。
 * 存档状态携带游戏自己的字（复制时提升该跳转，读取后
 * 放回），因此状态适用于任何构建。没有匹配时（自定义
 * 处理器），上述异常时服务
 * 仍然保留。 */
static uint32_t tramp_site_va = 0, tramp_site_pa = 0, tramp_hits = 0;
static uint32_t tramp_orig[8] = {0};    /* [4..7]：找到的四个被替换的字 */
uint32_t vpak_tramp_vec[4] = {0, 0, 0, 0};   /* 由 entry.S 读取：send_mesg、返回字、send_mesg 的 a0、rX | 其低半部 << 16 */
extern void vpak_tramp(void);

/* 虚拟地址背后的 RAM：kseg0/1 直接访问，其他通过 TLB
 * （探测；寄存器按发现时放回）。未映射时返回 0。 */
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
        uint32_t psize = ((pm >> 13) + 1u) << 12;               /* 4 KiB、16 KiB、…… */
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

/* 游戏处理器的一个字，无论其页在哪里（非缓存；未映射时为 0） */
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

/* 汇编器留下的 libultra SI 分支：`andi t1, s1, 2 / beqz t1`，然后以某种
 * 顺序（包括分支延迟槽和 jal 的延迟槽）出现确认
 * （lui rX, 0xa480 [/ ori rX, rX, 0x18] / sw zero, 0x18|0(rX)）、`andi s1, s1, ~2`、send_mesg 的
 * a0（addiu/ori a0, zero, n）和 nop，其中夹着 `jal send_mesg`。Turok 2
 * 有 nop / andi / lui / sw / jal / li；Robotron 64 有 lui / andi / sw / jal / li。以 jal 的延迟槽
 * 结尾的四个字是被替换的那些；它们原本包含的任何其他内容，
 * 跳板都会全部重做（每个重复执行都无害）。返回 jal 的
 * 索引（5..9）或 0；填充 rx/lo（rX 及其低半部）和 a0。 */
static uint32_t tramp_match(const uint32_t *w, uint32_t *rx_out, uint32_t *lo_out, uint32_t *a0_out) {
    if ((w[0] != 0x32290002u) || ((w[1] >> 16) != 0x1120u)) return 0;
    uint32_t j = 0;
    for (uint32_t k = 5; k <= 9u; k++) {           /* 被替换的字从 j-2 >= 3 开始：越过分支及其延迟槽 */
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
        return 0;                                                                               /* 路上有其他东西 */
    }
    if ((n_lui != 1u) || (n_sw != 1u) || (n_andi != 1u) || (n_a0 != 1u)) return 0;
    if ((rx != 1u) && (rx != 8u) && (rx != 9u)) return 0;                                       /* at、t0 或 t1 */
    *rx_out = rx;
    *lo_out = lo;
    *a0_out = a0;
    return j;
}

#define TRAMP_SCAN_WORDS 0x200u        /* 从处理器入口起 2 KiB（rcp 段大约在 +0x400） */
static void vpak_tramp_install(void) {
    if (tramp_state != 0) return;
    tramp_state = 2;
    vu32 *pre = (vu32 *)0xA0000120u;   /* 游戏原始的 0x180 字：lui k0 / addiu k0 / jr k0 / nop */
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
        /* 借用模式：服务器在卡带上（monitor.S mon_pak_hit），位于
         * PAK_STUB_ADDR 的 RAM 存根之后（pak_stub_place）。kseg0 中的处理器
         * 放弃其 `jal send_mesg / li a0`，改为 `jal stub / nop`，并保留
         * 自己的确认和 andi，libultra 把它们放在 jal 正前方（方案 3）：
         * 服务器自己发送消息，存根可以在 PI 忙时
         * 不发送消息而让处理器继续。（方案 1，jal 前的两个字和处理器自己的 jal
         * 在返回时执行，保留在代码中但不再选用。）通过 TLB 运行的
         * 处理器（Turok 2）无法 jal 到 kseg0，因此其四个字走常驻
         * 方式，跳到存根（方案 2），服务器自己调用 send_mesg。 */
        uint32_t scheme = 0, nw = 4u, first = j - 2u;
        if (borrowed_mode()) {
            if ((sva & 0xF0000000u) != 0x80000000u) {
                scheme = 2u; nw = 4u;
            } else {
                scheme = 3u; nw = 2u; first = j; sva = va + 4u * first;
            }
        }
        if ((sva & 0xFFFu) > (0x1000u - 4u * nw)) { crumb(16u, 3u, sva); return; }   /* 这些字会跨越页 */
        uint32_t spa = tlb_translate(sva & 0xFFFFF000u);
        if ((spa == 0) || (spa >= 0x00800000u)) { crumb(16u, 4u, sva); return; }
        spa |= sva & 0xFFFu;
        for (uint32_t k = 0; k < 4u; k++) {
            tramp_orig[k] = w[k];
            tramp_orig[4u + k] = ((first + k) < 12u) ? w[first + k] : 0u;   /* 超过 nw：未使用 */
        }
        tramp_site_va = sva;
        tramp_site_pa = spa;
        tramp_scheme = scheme;
        vpak_tramp_vec[0] = (sva & 0xF0000000u) | ((w[j] & 0x03FFFFFFu) << 2);   /* send_mesg，位于处理器自己的区域 */
        vpak_tramp_vec[1] = va + 4u * (j + 2u);                                    /* jal 原本会返回的位置 */
        vpak_tramp_vec[2] = a0;
        vpak_tramp_vec[3] = rx | (lo << 16);
        tramp_state = 1;
        vpak_tramp_apply(1u);
        crumb(16u, sva, spa);
        return;
    }
    crumb(16u, 5u, hva);
}

/* 借用模式：被修补站点跳转到的存根，位于向量页（0x060..0x080，
 * 自 EXIT 移出后我们的其他东西都不住在那里；跨借用的游戏 Count/Compare
 * 为此去了卡带）。游戏 DMA 下的卡带取指会冻结主机，
 * 因此服务器仅可在 PI 空闲时运行。at 和 a0 在站点处无论如何都已无用。
 * 方案 3（处理器保留确认和 andi，服务器发送消息）：当
 * PI 忙时存根标记 PAK_DEFER_ADDR 并返回处理器而不发送消息，
 * 因此处理器完成，游戏线程继续运行（其中包括 VI 管理器，
 * 其交换必须准时）；监视器在 PI 空闲的下一次入口（
 * 门控允许为此的 PI 中断：DMA 结束）再次将 PIF RAM 的 SI 读取运行到
 * 块中，该完成会带着原样的块把处理器带回这里
 * （没有其他东西使用 SI：libultra 的 SI 访问由等待中的 pak 线程持有）。
 * 在这里关闭中断空转的存根会让 VI 停顿 DMA 的时长，而让 SI
 * 中断保持挂起的存根会拖住 VI 管理器线程：THPS3 的加载画面两种方式都会抖动，
 * 其四分之一的 VI 中断晚 1 到 2.4 ms（开发构建的 VI 延迟直方图）。
 * 八个字：服务器的入口在卡带上位于 64 KiB 边界（MON_PAKTRAMP_PI，
 * 在此写入的跳板），
 * 空闲路径的 jr at / nop 位于 PAK_STUB_JR。
 * 方案 1 和 2：空转存根，和以前一样。 */
static void pak_stub_place(void) {
    uint32_t t = MONITOR_KSEG1 + MON_PAK_OFF;
    vu32 *s = (vu32 *)(0xA0000000u | (PAK_STUB_ADDR & 0x1FFFFFFFu));
    dcache_writeback_all();                  /* 该页的任何脏行之后不得落到它上面 */
    if (tramp_scheme == 3u) {
        vu32 *j = (vu32 *)(0xA0000000u | (PAK_STUB_JR & 0x1FFFFFFFu));
        if (rom_write_set(1u)) {
            pio_write(MON_PAKTRAMP_KSEG1 + 0u, 0x3C010000u | (t >> 16));       /* lui at, hi(mon_pak_hit) */
            pio_write(MON_PAKTRAMP_KSEG1 + 4u, 0x34210000u | (t & 0xFFFFu));   /* ori at, at, lo */
            pio_write(MON_PAKTRAMP_KSEG1 + 8u, 0x00200008u);                   /* jr at */
            pio_write(MON_PAKTRAMP_KSEG1 + 12u, 0);                            /* nop */
            rom_write_set(0);
        }
        s[0] = 0x3C01A460u;                               /* lui at, 0xA460 */
        s[1] = 0x8C240010u;                               /* lw a0, PI_STATUS(at) */
        s[2] = 0x30840003u;                               /* andi a0, a0, 3（DMA 或 IO 忙） */
        s[3] = 0x10800000u | (((PAK_STUB_JR - (PAK_STUB_ADDR + 0x10u)) >> 2) & 0xFFFFu);   /* beqz a0, PAK_STUB_JR（空闲：服务器） */
        s[4] = 0x3C010000u | (MON_PAKTRAMP_KSEG1 >> 16);   /* lui at, 0xB3F9（延迟槽，两条路径都是：跳板） */
        s[5] = 0x3C048000u;                               /* lui a0, 0x8000（忙：标志，不带消息返回） */
        s[6] = 0x03E00008u;                               /* jr ra */
        s[7] = 0xAC810000u | (PAK_DEFER_ADDR & 0xFFFFu);  /* sw at, D_DEFER(a0)（延迟槽） */
        j[0] = 0x00200008u;                               /* jr at */
        j[1] = 0;                                         /* nop */
        return;
    }
    s[0] = 0x3C04A460u;                      /* 1: lui a0, 0xA460 */
    s[1] = 0x8C840010u;                      /*    lw a0, PI_STATUS(a0) */
    s[2] = 0x30840003u;                      /*    andi a0, a0, 3（DMA 或 IO 忙） */
    s[3] = 0x1480FFFCu;                      /*    bnez a0, 1b */
    s[4] = 0x3C010000u | (t >> 16);          /*    lui at, hi（延迟槽） */
    s[5] = 0x34210000u | (t & 0xFFFFu);      /*    ori at, at, lo */
    s[6] = 0x00200008u;                      /*    jr at */
    s[7] = 0;                                /*    nop */
}

/* 开启：站点跳转到跳板；关闭：游戏自己的字（用于状态的复制） */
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
    if (!is_orig && !is_jump) {                    /* 不是曾被修补的处理器：别管它 */
        tramp_state = 3;
        crumb(16u, 6u, s[0]);
        return;
    }
    for (uint32_t k = 0; k < nw; k++) {
        s[k] = on ? j[k] : tramp_orig[4u + k];
    }
    if (on && tramp_scheme) {
        pak_stub_place();                          /* 始终随站点一起：已读取的映像带来了它自己的 0x060 */
    }
    icache_invalidate_all();
}

/* 来自 vpak_tramp，在游戏处理器的 SI 确认处内部：块刚刚到达。 */
void vpak_si_hit(void) {
    tramp_hits++;
    if (!vpak_loaded) return;
    uint32_t a = SI_DRAM_ADDR & 0x00FFFFFFu;
    if (a >= 0x38u) vpak_serve(a - 0x38u);
}

/* pak 文件，从卡带（菜单写在那里）到 SD 卡 */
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

/* VI 节拍、PI 空闲、卡带解锁：加载一次映像；刷新脏映像 */
static void vpak_service(void) {
    if (!(hook_cfg.spare & 4u)) return;
    if (!vpak_loaded) {
        pak_live_from_cfg();
        dcache_writeback_all();
        if (pi_dma((uint32_t)(uintptr_t)vpak_img, VPAK_PI, VPAK_LEN, 0u)) {
            vpak_loaded = 1;
            crumb(15u, VPAK_PI, 0);
            sd_ensure_init();           /* 现在就在启动时处理卡，而不是在之后的节拍中：初始化可能
                                         * 耗时数百毫秒，期间游戏冻结 */
            vpak_tramp_install();       /* 游戏处理器从现在起从此处提供服务 */
        }
        return;
    }
    if (vpak_flushing) {
        /* 每个节拍写入一个 2 KiB 区域（开启写使能的往返约 0.5 ms）：
         * 游戏通常的突发写入（FAT 和一个笔记）只需两三个节拍，而不是整帧卡顿 */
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
            vpak_dirty = 1;                       /* 稍后重试，全部重来 */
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

/* ---- 借用模式下的虚拟 Controller Pak ------------------------------------
 * 映像从不进入 RAM：监视器的服务器（monitor.S mp_serve）从卡带作答，
 * 在节拍的 SI 完成时，以及游戏处理器被修补后，从
 * 处理器本身通过 PAK_STUB_ADDR 的存根作答。
 * 任何属于钩子的东西在借用后都不留存，
 * 因此站点的字位于卡带上的控制块中（VPAK_CTL_PI：
 * 菜单在启动时写入 'VPK1' 和零），并在每次访问时回到常驻全局变量。服务借用
 * （op 6，pak_borrow）在游戏轮询其控制器后安装站点，
 * 并在监视器的脏标记达到 90 个节拍时把映像镜像到卡；面板退出时也会镜像它。 */
#define PAK_CTL_MAGIC   0x56504B31u   /* 'VPK1' */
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
    pak_live_set(w[14]);                /* +38：端口、已插入、挂起的“pak changed” */
    tramp_state = w[1];                 /* +4 状态，+8 脏标记，+C bank 字节（监视器的） */
    tramp_scheme = w[4];                /* +10 */
    tramp_site_pa = w[5];               /* +14 */
    for (uint32_t k = 0; k < 4u; k++) {
        tramp_orig[4u + k] = w[6u + k]; /* +18..+24：站点自己的字 */
        vpak_tramp_vec[k] = w[10u + k]; /* +28..+34：send_mesg、返回字、a0、rX | lo << 16 */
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

/* 仅实时字（在借用模式下来自面板或 PC 的变更：借用结束后
 * 监视器立即从它提供服务） */
static uint32_t pak_live_store(void) {
    if (!borrowed_mode()) return 1u;
    if (!pak_ctl_ok || !rom_write_set(1u)) return 0;
    uint32_t ok = pio_write(PAK_CTL_KSEG1 + PAK_CTL_LIVE_OFF, pak_live_word());
    rom_write_set(0);
    return ok;
}

/* 卡带上的映像写入卡，直到结束，并清除脏标记 */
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

/* op 6：站点一次，脏时镜像 */
static uint32_t pak_borrow(void) {
    if (!pak_ctl_ok) return ST_BAD_ARGS;
    if (tramp_state == 0) {
        vpak_tramp_install();               /* 修补站点并放置存根，或说明为何不行 */
        if (tramp_state == 0) tramp_state = 2;
        pak_ctl_store();
        crumb(0x66u, tramp_state | (tramp_scheme << 8), tramp_site_pa);
        sd_ensure_init();                   /* 现在处理卡，而不是在第一次刷新时 */
    }
    return pak_flush_sync();
}


/* ---- 冻结游戏的 I/O：面板读取的 VI 寄存器，以及通过
 * 我们自己的 SI 传输进行的手柄轮询（游戏冻结，因此 SI 此刻归我们）。 */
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

/* 通过我们自己的 SI DMA 进行一次手柄轮询（游戏冻结，SI 归我们）；
 * 清除我们引发的中断，使游戏永远看不到它们。 */
static uint32_t pad_dma_poll(uint32_t *buttons) {
    uint32_t phys = (uint32_t)(uintptr_t)pif_block & 0x1FFFFFFFu;
    vu32 *blk = (vu32 *)(0xA0000000u | phys);
    for (uint32_t ch = 0; ch < 4u; ch++) {
        blk[2u * ch] = 0xFF010401u;            /* 手柄、tx 1、rx 4、cmd 1（读取按键） */
        blk[2u * ch + 1u] = 0xFFFFFFFFu;       /* 应答空间 */
    }
    blk[8] = 0xFE000000u;                      /* 块结束 */
    for (uint32_t i = 9; i < 15u; i++) {
        blk[i] = 0;
    }
    blk[15] = 0x00000001u;                     /* PIF：运行 joybus 命令 */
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
    if ((w0 & 0x00C00000u) != 0) return 0;     /* rx 错误位：无手柄 */
    *buttons = w1 >> 16;
    pif_stick_x = (w1 >> 8) & 0xFFu;
    pif_stick_y = w1 & 0xFFu;
    return 1;
}

/* PIF 的命令块是 RAM 之外的硬件状态。libultra 仅在其最后命令改变时
 * 才重新发送其轮询块（__osContLastCmd），因此一个最后命令是轮询的世界
 * 被读取到一个 PIF 持有其他内容的启动中（Mario 64 开始半秒时：
 * 对其存档的 EEPROM 读取），会通过该命令永远轮询：按键得到 EEPROM
 * 字节，游戏和钩子的组合键都没有输入。在已读取世界运行之前
 * 把标准的四通道轮询块放进去；正处于其他操作中间的世界
 * 无论如何都会重新发送自己的块。 */
static void pif_poll_block_send(void) {
    uint32_t phys = (uint32_t)(uintptr_t)pif_block & 0x1FFFFFFFu;
    vu32 *blk = (vu32 *)(0xA0000000u | phys);
    for (uint32_t ch = 0; ch < 4u; ch++) {
        blk[2u * ch] = 0xFF010401u;            /* 手柄、tx 1、rx 4、cmd 1（读取按键） */
        blk[2u * ch + 1u] = 0xFFFFFFFFu;
    }
    blk[8] = 0xFE000000u;
    for (uint32_t i = 9; i < 15u; i++) {
        blk[i] = 0;
    }
    blk[15] = 0x00000001u;                     /* PIF：运行 joybus 命令 */
    if (!si_wait()) return;
    SI_DRAM_ADDR = phys;
    SI_PIF_AD_WR64B = PIF_RAM_PHYS;
    si_wait();
    SI_STATUS = 0;                             /* 该完成是我们的，不是已读取世界的 */
    /* 以及把答案收回来：PIF 的轮询随后完成，因此已读取游戏对 PIF RAM 的第一次
     * 读取会看到本次轮询，而不是面板的最后一次 */
    SI_DRAM_ADDR = phys;
    si_touched = 1;
    SI_PIF_AD_RD64B = PIF_RAM_PHYS;
    si_wait();
    SI_STATUS = 0;
}

/* ---- 慢动作与逐帧步进 ---------------------------------------------
 * 从面板的游戏页设置。在 VI 中断时，游戏在异常内保持
 * 再 div-1 个场，画面由场服务保持稳定，然后
 * 在将要处理 VI 中断的位置释放：游戏每个 div 场看到一个 VI
 * 事件，以 60/div Hz 运行而屏幕以 60 刷新，
 * 每个游戏帧显示 div 次。Count 在保持期间回滚，因此
 * 游戏时钟随之变慢。游戏产生的音频少于主机在保持期间播放的量，
 * 因此声音会卡顿；这就是代价。STEP 保持到轻按 Z（由 pad_si_tick
 * 对游戏隐藏）或面板组合键请求面板为止。绝不
 * 在排队的状态操作或进行中的镜像期间启用。 */
/* 慢动作的声音：游戏每个 div 场产生一个音频缓冲区，AI
 * 每个场播放一个，因此要么声音有间隙，要么 AI 随游戏一起减速。
 * DAC 速率寄存器是只写的，因此从 AI_LEN 排空的速度
 * 测量游戏速率，用主机电视类型的 AI 时钟换算，然后
 * 按 div 缩放：连续的声音，音高为 1/div。速度恢复时放回。
 * 测量需要 AI 正忙于一个新鲜缓冲区。正常速度下
 * 总是如此；慢动作下仅在游戏帧内、刚排队一个缓冲区后
 * （到下一个 VI 节拍时 AI 已完成它）。因此它从任何发现 AI
 * 忙且至少还剩 1.5 KiB 的异常运行，最多将游戏保持 12 ms，
 * 由冻结机制维持画面和时钟。 */
#define AI_LEN_REG      (*(vu32 *)0xA4500004u)
#define AI_DACRATE_REG  (*(vu32 *)0xA4500010u)
static uint32_t ai_game_dacrate = 0;    /* 游戏自己的值（0 = 未测量） */
static uint32_t ai_slow_applied = 0;
static uint32_t ai_measure_pending = 0; /* 降调的慢速等待测量 */
static uint32_t ai_measure_tries = 0, ai_measured_bps = 0;   /* 诊断 */

static void ai_measure_now(void) {
    uint32_t prev = AI_LEN_REG, bytes = 0, t0 = c0_count(), t_last = t0;
    ai_measure_tries++;
    vi_frz_begin(0);
    while ((c0_count() - t0) < (46875u * 12u)) {
        uint32_t l = AI_LEN_REG;
        if (l != prev) {
            if (l > prev) break;                        /* 下一个缓冲区开始：干净的结束 */
            bytes += prev - l;
            prev = l;
            t_last = c0_count();
        }
        vi_frz_service();
    }
    vi_frz_end();
    uint32_t dt = t_last - t0;
    if ((bytes < 1024u) || (dt < (46875u * 6u))) return;   /* 太少：在之后的异常重试 */
    uint32_t tv = *(vu32 *)0x80000300u;                 /* osTvType：0 PAL，1 NTSC，2 MPAL */
    uint32_t clock = (tv == 0u) ? 49656530u : ((tv == 2u) ? 48628316u : 48681812u);
    uint32_t bps = (bytes * 46875u) / (dt / 1000u);     /* 每秒字节数；每个立体声采样 4 字节 */
    if (bps < 16000u) return;
    ai_measured_bps = bps;
    /* 测量精度约半个百分点；游戏使用几个标准速率，
     * 因此在 1.5% 内吸附到某个标准速率（恢复便精确），否则保留所见值 */
    static const uint32_t rates[8] = {8000u, 11025u, 16000u, 22050u, 24000u, 32000u, 44100u, 48000u};
    uint32_t rate = bps / 4u;
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t diff = (rate > rates[i]) ? (rate - rates[i]) : (rates[i] - rate);
        if (diff * 200u <= rates[i] * 3u) {
            rate = rates[i];
            break;
        }
    }
    uint32_t d = clock / rate;                           /* dacrate + 1 = 时钟 / 速率，按 libultra 的计算方式 */
    if (d < 2u) return;
    ai_game_dacrate = d - 1u;
    ai_measure_pending = 0;
}

static void ai_slow_set(uint32_t on) {
    if (on) {
        if (!ai_game_dacrate) {
            ai_measure_pending = 1;                     /* 下一个忙异常进行测量；之前会有间隙 */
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
        ai_game_dacrate = 0;                            /* 下次重新测量：游戏可能重新调音 */
    }
}

static void speed_hold(void) {
    if ((speed_div <= 1u) || (speed_div == SPEED_STEP) || slow_sound) {
        ai_slow_set(0);
    }
    if ((speed_div <= 1u) || st_pending || (sd_state == 1u) || vi_frz_frozen) return;
    if ((speed_div == SPEED_STEP) && step_run) {
        /* 步进进行中：游戏运行直到显示新帧（30 fps 游戏需要
         * 两个节拍显示一帧），最多五个节拍（暂停或静止画面） */
        if (((VI_ORIGIN_REG & 0x00FFFFFFu) == step_origin) && (++step_run <= 5u)) return;
        step_run = 0;
    }
    vi_frz_begin(1u);
    if ((speed_div != SPEED_STEP) && !slow_sound) {
        ai_slow_set(1u);                                /* 每次保持：游戏可能已重写速率 */
    }
    if (speed_div == SPEED_STEP) {
        /* 步进按钮：按一次放行一帧（游戏运行直到显示新帧，
         * 见上方 step_run）；按住超过半秒后每秒重复十次。
         * 每 4 ms 轮询，因此轻按会在一帧内被接收。 */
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
        for (uint32_t f = 2u; f < speed_div; f++) vi_hold_field();   /* vi_frz_end 保持最后一个 */
    }
    vi_frz_end();
}

/* ---- 退出到 SC64 菜单 ----------------------------------------------------------
 * 复位按钮在软件中做的事情。仍在写往卡的一切会先写完
 * （pak 的区域及其文件、状态镜像、卡带自己的保存写回，
 * SC64 会在游戏最后一次写入后片刻自行完成），然后
 * 按菜单在启动 ROM 之前静默硬件的方式静默硬件，把 SC64 的
 * 引导加载程序切回 0x10000000，并用菜单在 IMEM 中的启动例程
 * （reboot_blob，entry.S）以及 PIF 本会设置的寄存器，从 SP DMEM 运行其 IPL3。
 * 随后引导加载程序像复位后一样从卡加载 sc64menu.n64。 */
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
static uint32_t bounce[0x2000u / 4u] __attribute__((aligned(16)));   /* （定义在下方） */
#define ipl3w bounce                      /* 引导加载程序的 IPL3（4032 字节），用于其 CIC 种子：读入
                                           * 8 KiB 弹跳缓冲区，其自身用途（借用模式下的状态复制、
                                           * 截图）在退出读取它时已结束；占用 blob 4 KiB */
static uint32_t exit_stage = 0;

/* 各 CIC 验证的 IPL3 校验和，按菜单的计算方式（src/boot/cic.c） */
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

/* 来自面板，游戏冻结。卡带未切换时返回 0（此时尚未停止
 * 任何东西：返回面板）；否则永不返回。 */
static uint32_t menu_exit(void) {
    uint32_t t0, w, name0 = 0, name1 = 0;
    exit_stage = 1;
    crumb(17u, 1u, 0);
    if (borrowed_mode()) {
        pak_flush_sync();                                    /* 映像已在卡带上：处理卡上的副本 */
    }
    if (vpak_loaded && (vpak_dirty || vpak_dirty_mask)) {   /* 立即写入 pak 的已写区域，不等待稳定 */
        vpak_dirty = 0;
        vpak_flushing = 1;
        vpak_flush_mask |= vpak_dirty_mask;
        vpak_dirty_mask = 0;
    }
    t0 = c0_count();
    while (vpak_flushing || vpak_sd_pending || (sd_state == 1u) || sd_pending_slot) {
        vpak_service();
        sd_service();
        if ((c0_count() - t0) > 46875u * 20000u) break;   /* 20 s：卡住的东西就让它卡住 */
        exit_wait_ms(1u);
    }
    t0 = c0_count();
    for (;;) {                                              /* 卡带自己的保存写回 */
        uint32_t pend = 0;
        if (!sc64_command(SC64_CMD_WRITEBACK_PENDING, 0, 0, 0) || !pio_read(SC64_DATA0, &pend) || !pend) break;
        if ((c0_count() - t0) > 46875u * 5000u) break;
        exit_wait_ms(10u);
    }
    rom_write_set(0);
    exit_stage = 2;
    /* SC64 的引导加载程序回到 0x10000000；启动模式保持菜单设置的值 */
    pio_read(0xB0000020u, &name0);
    pio_read(0xB0000024u, &name1);
    if (!sc64_command(SC64_CMD_CONFIG_SET, SC64_CFG_BOOTLOADER_SWITCH, 1u, 0)) {
        crumb(17u, 0xEu, 1u);
        return 0;
    }
    pio_read(0xB0000020u, &w);
    if (w == name0) {
        pio_read(0xB0000024u, &w);
        if (w == name1) {                                   /* 相同映像：此卡带不切换 */
            sc64_command(SC64_CMD_CONFIG_SET, SC64_CFG_BOOTLOADER_SWITCH, 0, 0);
            crumb(17u, 0xEu, 2u);
            return 0;
        }
    }
    exit_stage = 3;
    crumb(17u, 3u, w);
    /* 安静：无中断、RSP 暂停、DP 排空、音频和视频停止 */
    MI_INTR_MASK = 0x555u;
    SP_STATUS = 0x00AAAAAEu;                                /* 暂停；清除 broke、intr、sstep、intr-break、信号 */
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
    /* 启动例程写入 IMEM，PI 时序和来自新映像的 IPL3 */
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
    /* 主机自身的电视类型，按菜单启动时的类型（cfg 备用位 22 和位 20..21）；
     * osTvType 是游戏的，PAL 游戏在 NTSC 主机上，或 ROM 的电视类型选项，
     * 会将其设为别的：菜单会以游戏的模式回来。没有该位时（较旧菜单的 cfg），
     * 像以前一样使用 osTvType。0 PAL，1 NTSC，2 MPAL */
    uint32_t tv = (hook_cfg.spare & 0x400000u) ? ((hook_cfg.spare >> 20) & 3u) : ((*(vu32 *)0xA0000300u) & 3u);
    uint32_t ver = (tv == 0) ? 6u : ((tv == 1u) ? 1u : 4u);
    crumb(17u, 4u, seed);
    exit_stage = 4;
    /* 接下来出现的菜单是被请求的（退出到菜单、挂起），而不是复位按钮的：
     * 两者都以热启动到达它，而复位按钮可能重启游戏（菜单的复位
     * 按钮设置）。菜单在其开始时读取并清除它；数据缓冲区的 +0x1EF8 没有
     * 其他用途 */
    pio_write(BRAM_BASE + 0x1EF8u, 0x45584954u);   /* 'EXIT' */
    {
        register uint32_t r_s1 __asm__("s1") = 0;           /* 清除 RDRAM：否 */
        register uint32_t r_a0 __asm__("a0") = 0;           /* 保持 RDRAM 上电：否，冷启动复位 */
        register uint32_t r_s3 __asm__("s3") = 0;           /* 启动设备：卡带 */
        register uint32_t r_s4 __asm__("s4") = tv;
        register uint32_t r_s5 __asm__("s5") = 0;           /* 复位类型：冷启动 */
        register uint32_t r_s6 __asm__("s6") = seed;
        register uint32_t r_s7 __asm__("s7") = ver;
        uint32_t entry = 0xA4001000u + (uint32_t)(uintptr_t)reboot_blob_entry_off;
        __asm__ volatile(
            "lui $t3, 0x3400\n\t"                          /* Status：CU1、CU0、FR；无中断，无 EXL */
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

/* 伸入我们驻地的帧缓冲区会一直在地部显示我们自己的字节，
 * 只要我们还在其中（Pokemon Stadium 2 将其缓冲区放在 RAM 顶部：面板下出现噪点，
 * 贯穿读取的三秒或保存的五秒）。借用访问开始时，显示切到
 * 游戏另一个完整的缓冲区，来自监视器的历史记录（ov_other_buffer），并保留
 * 场的行偏移；访问结束时切回。读取永不返回到这里：
 * 已读取世界的寄存器保持不变（state_do_load_body 写入它们）。 */
static uint32_t bufsw_on = 0, bufsw_vo = 0, bufsw_base0 = 0;
#if SC64SS_CARD_DIRECT
static uint32_t bufsw_copy_from = 0, bufsw_copy_to = 0, bufsw_copy_len = 0;   /* 面板的：在所绘制缓冲区之上显示帧 */
static uint32_t bufsw_home = 0;      /* 显示的缓冲区伸入我们的驻地：结束时不放回屏幕 */
#endif
/* 总是：直连卡模式下的面板，它没有帧暂存区来为从面板
 * 保存提供干净帧：画在游戏的另一个缓冲区上，保存记录显示的那个 */
static void bufsw_begin(uint32_t always) {
    struct ov_screen s;
    uint32_t other;
    bufsw_on = 0;
    ov_screen_read(&s);
#if SC64SS_CARD_DIRECT
    /* 检查模式，而不是显示的缓冲区：一个完全位于我们驻地内的缓冲区
     * 已没有属于自己的行（Pokemon Stadium 2 的对战轮换三个 320x240 缓冲区，
     * 第三个在 0x7DA000：在某时刻位于其上时切换放弃，面板自己的检查也以同样方式失败，
     * 访问结束时没有面板，期间屏幕上是钩子的字节） */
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
    /* 面板在另一个缓冲区上绘制；帧中时刻可能在那里发现游戏接下来要显示的
     * 已完成帧（关闭后面板又回来一帧，Conker 的血条）：结束时它
     * 获得显示的帧，而面板从未画过它（当显示的帧伸入
     * 我们驻地时则不是：那些行在访问期间属于我们） */
    bufsw_copy_len = 0;
    if (always && (s.height_all == s.height)) {
        bufsw_copy_from = s.fb & 0x00FFFFFFu;
        bufsw_copy_to = other;
        bufsw_copy_len = s.width * s.height * s.bpp;
    }
#endif
    other += (bufsw_vo & 0x00FFFFFFu) - (s.fb & 0x00FFFFFFu);   /* 场的行进入位置，按寄存器所述 */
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
        /* 显示的缓冲区在我们驻地中的行在监视器放回区域之前属于我们：
         * 它停留在屏幕之外（游戏下一次 VI 编程会再次显示它，届时
         * 已完整）；期间切换到的缓冲区承载画面） */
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
/* 已读取映像中一段足够长到一帧的连续零（黑色画面），位于低
 * 64 KiB、钩子驻地和给定范围之外：像 ai_silence_find 那样每 16 KiB 块采样，
 * 然后整体验证所选。0 = 无。 */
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

/* 读取的最后一遍填充屏幕上的缓冲区，在数帧内每次 4 KiB，
 * 期间画面逐片变化。显示切到游戏另一个完整的缓冲区
 * （此时为已读取世界的另一个帧），或已读取映像中的一段连续零（黑色），
 * 持续该遍；state_finish_load 之后设置已读取世界自己的寄存器。 */
static void cd_load_hide(uint32_t ds, uint32_t dl) {
    struct ov_screen s;
    uint32_t to, size;
    ov_screen_read(&s);
    if (!ov_screen_ok(&s) || !dl) return;
    size = s.width * s.bpp * s.height_all;
    to = ov_other_buffer(&s);
    if (to) {
        to += (VI_ORIGIN_REG & 0x00FFFFFFu) - (s.fb & 0x00FFFFFFu);   /* 场的行进入位置，按寄存器所述 */
    } else {
        to = zero_run_find(size, ds, ds + dl);
    }
    if (!to) return;
    if (vi_frz_active && vi_frz_base0) vi_frz_base0 = to;
    VI_ORIGIN_REG = to;
}
#endif


/* ---- 借用 RAM 模式 --------------------------------------------------------
 * 用满 8 MiB 的游戏（DK64、Perfect Dark）没有常驻钩子。卡带上的监视器
 * （monitor.S，原地运行）从向量页的门控（lowpage.S）监视
 * 组合键；触发时将我们 128 KiB 的驻地暂存到 STASH_PI，从暂存副本
 * DMAs 钩子进来，并像引擎尾部那样进入它，然后 entry.S
 * 返回监视器的收尾段（borrow_epilogue）而不是游戏，收尾段把
 * 区域放回。以下一切都在那一次访问内发生：请求来自
 * 向量页，映像复制将我们下方的区域经由暂存区路由，
 * 我们的任何东西都不会留存到下次访问，除了写入卡带的内容。 */
#define BORROW_GUARD    (*(vu32 *)0xA0000190u)
#define BORROW_REQ      (*(vu32 *)0xA0000194u)
#define BORROW_DIAG0    (*(vu32 *)0xA00001A8u)
#define BORROW_DIAG1    (*(vu32 *)0xA00001ACu)
#define BORROW_LO       0x007D0000u
#define BORROW_HI       0x007F0000u
#if SC64SS_CARD_DIRECT
#define CTX_PI_CUR          CD_CTX_PI          /* 卡带借用：数据缓冲区中的上下文 */
#define MONITOR_KSEG1_CUR   CD_MONITOR_KSEG1   /* ……以及闪存表块中的监视器 */
#define CFG_STAGED_CUR      CD_CFG_MIRROR      /* ……以及暂存 cfg 的实时副本：镜像 */
#else
#define CTX_PI_CUR          CTX_PI
#define MONITOR_KSEG1_CUR   MONITOR_KSEG1
#define CFG_STAGED_CUR      (0xA0000000u | (HOOK_STAGING_PI + ((uint32_t)(uintptr_t)&hook_cfg - 0x807D0000u)))
#endif
extern uint32_t borrow_epilogue;          /* entry.S：去哪里而不是游戏，0 = 游戏 */
static uint32_t bounce[0x2000u / 4u] __attribute__((aligned(16))) = {0};   /* 卡带 <-> 卡带，每次 8 KiB */

/* 0x807FFFF8/FC 处的字：entry.S 在此保留其阶段标记，游戏自己的
 * 值位于向量页（监视器保存了它们）。1：把游戏的放入 RAM
 * 用于映像复制；0：取出已读取映像的，供收尾段放回。 */
static void borrow_diag_words(uint32_t place) {
    if (place) {
        *(vu32 *)0xA07FFFF8u = BORROW_DIAG0;
        *(vu32 *)0xA07FFFFCu = BORROW_DIAG1;
    } else {
        BORROW_DIAG0 = *(vu32 *)0xA07FFFF8u;
        BORROW_DIAG1 = *(vu32 *)0xA07FFFFCu;
    }
}

/* 映像，其中钩子下方的区域从暂存区取回 / 放入暂存区。 */
static uint32_t borrow_image_copy(uint32_t slot, uint32_t ioff, uint32_t ilen, uint32_t to_cart) {
    /* 读取在已读取时刻出现之前显示被替换世界的帧：其
     * 缓冲区最后恢复（如同常驻路径的两遍所做；DK64 的菜单 <->
     * 过场读取期间通过旧几何显示传入的数据） */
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

/* 读取结束：state_resume 本会从钩子的上下文副本 eret 到
 * 已读取世界，但钩子下方的区域仍须变成已读取世界的（它正在
 * 暂存区中）。因此上下文送到卡带，监视器的读取收尾段
 * 从那里恢复区域，然后恢复上下文。永不返回。 */
static void borrow_load_exit(void) {
    *(vu32 *)0x800001D0u = st_hdr.reserved[0];   /* 已读取世界的 PI 地址寄存器：监视器的 */
    *(vu32 *)0x800001D4u = st_hdr.reserved[1];   /* 读取收尾段和 RAM 退出存根最后将它们放回 */
    rom_write_set(1u);
    dcache_writeback_all();
    pi_dma((uint32_t)(uintptr_t)&st_hdr.ctx, CTX_PI_CUR, 0x220u, 1u);
    /* 供监视器的读取收尾段在区域放回后排队的静音（0：无；
     * 第一个长度的位 31：其后有第二个，长度位于 +0x230） */
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x228u), ai_zsrc);
#if SC64SS_CARD_DIRECT
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x238u), (st_hdr.reraise_sp & RR_PI) ? 1u : 0u);   /* 已读取时刻的 PI 线路：收尾段再次引发它（mon_pi_owed_exit） */
#endif
#if AI_REPLAY
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x22Cu), ai_zsrc ? (ai_len1 | (ai_len2 ? 0x80000000u : 0u)) : 0u);
    pio_write(0xA0000000u | (CTX_PI_CUR + 0x230u), ai_zsrc ? ai_len2 : 0u);
#elif AI_DIAG
    if ((ai_kick_mode & 7u) == 3u) {   /* （探针）来自该块的两段短静音，收尾段的两次 DMA */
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

/* ---- PC 的请求（借用模式） ---------------------------------------
 * PC 通过 USB 在卡带上的暂存副本中写入 hook_cfg.pc_req；监视器
 * 为其装备一次借用（monitor.S），此块副本会携带它进入。答案以同样
 * 方式回去：pc_req 清除，pc_ack = 请求的序列带 0x100 和结果，
 * pc_shot = 截图的去向。 */
static uint32_t borrow_pc = 0;

static void borrow_pc_ack(uint32_t status) {
    if (!borrow_pc) return;
    uint32_t base = CFG_STAGED_CUR;
    if (rom_write_set(1u)) {          /* 暂存副本是 ROM 空间：仅当卡带的
                                       * ROM 写使能开启时写入才生效（没有它，请求会保留，
                                       * 监视器会一张接一张地截图） */
        pio_write(base + 0x88u, hook_cfg.pc_shot);
        pio_write(base + 0x80u, 0);
        pio_write(base + 0x84u, (borrow_pc & 0xFFFF0000u) | 0x100u | (status & 0xFFu));
        rom_write_set(0);
    }
    borrow_pc = 0;
}

/* 截图（op 5）：VI 所显示的显示帧，写入卡带上最后一个状态槽
 * 上方的位置：16 字节头（'SHOT'、stride | visible << 16、
 * height | bpp << 16、RDRAM 起始地址）以及按其步幅排列的行。 */
/* 显示帧的一个连续段（src：RDRAM 物理地址）写入卡带。借用模式下
 * 钩子驻地之下的行在本次访问中属于暂存区（为钩子已将该区域移出），
 * 因此它们经由弹跳缓冲区从那里取得：位于 RAM 高处的高分辨率缓冲区
 * （Rush 2049 的 pak 画面、Indiana Jones 的菜单）在截图中完整无缺。 */
static uint32_t shot_copy(uint32_t src, uint32_t dst, uint32_t n) {
    while (n) {
        uint32_t piece = (n < STATE_CHUNK) ? n : STATE_CHUNK;
        if (borrowed_mode() && (src < BORROW_HI) && ((src + piece) > BORROW_LO)) {
            if (src < BORROW_LO) {
                piece = BORROW_LO - src;                        /* 直到驻地：直接传输 */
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
    static uint32_t hdr[4] __attribute__((aligned(16))) = {0x53484F54u, 0, 0, 0};   /* 已初始化：.data，而非 .bss */
    ov_screen_read(&s);
    uint32_t height = borrowed_mode() ? s.height_all : s.height;   /* 驻地的行也来自暂存区 */
    if (((s.fb & 0x00FFFFFFu) == 0) || (s.width < 256u) || (s.width > 640u) || (s.vis < 256u) || (height < 160u)) {
        return ST_BAD_ARGS;
    }
    uint32_t n = hook_cfg.slots_n;
    if (!n || (n > CFG_SLOTS_MAX) || !hook_cfg.slots[n - 1u]) return ST_NO_ROOM;
    uint32_t dst = hook_cfg.slots[n - 1u] + slot_len_cur();
    uint32_t len = (s.width * height * s.bpp + 15u) & ~15u;
    if ((dst + 16u + len) > FRAME_STASH_PI) return ST_NO_ROOM;   /* 帧暂存区位于暂存副本下方 */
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

/* ---- 截图 -----------------------------------------------------------------
 * 轻按截图按钮会把显示帧作为 PNG 写入卡：各行作为 24 位 RGB
 * 放在存储（未压缩）deflate 块中，因此这里不需要压缩器，
 * 任何查看器都能打开。该文件是菜单在
 * sd:/screenshots/pending 中分配的少数文件之一（每个 SHOT_FILE_LEN，其区段表位于 SHOT_TABLE_PI）；
 * 菜单在下次启动时按游戏命名它们并移到其文件夹。PNG
 * 在卡带上的帧暂存区中通过 8 KiB 弹跳缓冲区构建，然后
 * 由 SD 镜像机制从那里复制。320x240 帧在游戏保持下约需十分之一秒，
 * 640x480 约需半秒。 */
#define PNG_BLOCK_MAX   65535u
static const uint32_t crc_nib[16] = {0, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
                                     0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu};
static uint32_t pw_dst = 0, pw_fill = 0, pw_total = 0, pw_len = 0, pw_crc = 0, pw_ok = 1;
static uint32_t pw_a = 1, pw_b = 0, pw_an = 0;          /* Adler-32 和，以及自上次取模以来的字节数 */
static uint32_t png_raw_left = 0, png_blk_left = 0, png_first = 0;

static uint32_t mod65521(uint32_t x) {                 /* 2^16 = 15（模 65521） */
    x = (x & 0xFFFFu) + (x >> 16) * 15u;
    x = (x & 0xFFFFu) + (x >> 16) * 15u;
    while (x >= 65521u) x -= 65521u;
    return x;
}

static void pw_flush(uint32_t all) {
#if SC64SS_CARD_DIRECT
    /* 直连卡：截图文件的整扇区，从 pw_dst（一个文件扇区）开始 */
    uint32_t n = pw_fill;
    (void) all;
    if (n == 0) return;
    dcache_writeback_all();
    if (!cd_xfer(pw_dst + pw_total / 512u, (uint32_t)(uintptr_t)bounce, (n + 511u) / 512u, 1u)) pw_ok = 0;
    pw_total += (n + 511u) & ~511u;
    pw_fill = 0;
#else
    uint32_t n = all ? ((pw_fill + 15u) & ~15u) : pw_fill;   /* 最后一块被填充（文件本来就更长） */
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

static void pw_chunk_open(const char *type, uint32_t len) {   /* 长度，然后类型（CRC 从那里开始） */
    pw_be32(len);
    pw_crc = 0xFFFFFFFFu;
    pw_byte((uint32_t)(uint8_t)type[0]); pw_byte((uint32_t)(uint8_t)type[1]);
    pw_byte((uint32_t)(uint8_t)type[2]); pw_byte((uint32_t)(uint8_t)type[3]);
}

static void pw_chunk_close(void) {
    uint32_t c = ~pw_crc;
    pw_be32(c);
}

/* 一个存储 deflate 块位于其自己的 IDAT 块中 */
static void png_block_open(void) {
    uint32_t len = (png_raw_left > PNG_BLOCK_MAX) ? PNG_BLOCK_MAX : png_raw_left;
    uint32_t last = (len == png_raw_left) ? 1u : 0u;
    pw_chunk_open("IDAT", (png_first ? 2u : 0u) + 5u + len + (last ? 4u : 0u));
    if (png_first) { pw_byte(0x78u); pw_byte(0x01u); png_first = 0; }   /* zlib 头 */
    pw_byte(last); pw_byte(len & 0xFFu); pw_byte(len >> 8); pw_byte(~len & 0xFFu); pw_byte((~len >> 8) & 0xFFu);
    png_blk_left = len;
}

static void png_block_close(void) {
    if (png_raw_left == 0) {                           /* 流结束：原始字节的 Adler-32 */
        pw_be32((mod65521(pw_b) << 16) | mod65521(pw_a));
    }
    pw_chunk_close();
}

/* 一个原始字节（滤波类型或像素）：进入当前块，满时进入下一块 */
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

static void png_rgb5(uint32_t p) {                     /* 一个 RGBA5551 像素转为三个字节 */
    uint32_t r = p >> 11, g = (p >> 6) & 31u, b = (p >> 1) & 31u;
    png_raw((r << 3) | (r >> 2)); png_raw((g << 3) | (g >> 2)); png_raw((b << 3) | (b >> 2));
}

/* 一行的字节，可读取：来自 RAM（非缓存，如 VI 所见），或在借用模式下，
 * 钩子驻地之下的部分来自本次访问的暂存区（Rush 2049 的 pak 画面
 * 将高分辨率缓冲区保持在那里） */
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
    if (rest) {                           /* 卡带借用：暂存文件的扇区进入窗口，然后取字节 */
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

/* 显示帧作为 PNG 写入卡带上的帧暂存区；长度存入 shot_len */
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
    /* 直连卡：PNG 在构建时直接写入截图文件的填充位置
     * （sd_write_begin_shot 随后写入头）；先加载文件的区段和标记 */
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
    if (date) {                                        /* 卡带的时钟，用于文件名 */
        ov_stamp_text(stamp, date, time);              /* "20YY-MM-DD HH:MM" */
        uint32_t n = 0;
        while (stamp[n]) n++;
        pw_chunk_open("tEXt", 14u + n + 3u);
        const char *k = "Creation Time";
        for (uint32_t i = 0; i < 14u; i++) pw_byte((uint32_t)(uint8_t)k[i]);   /* 关键字及其 NUL */
        for (uint32_t i = 0; i < n; i++) pw_byte((uint32_t)(uint8_t)stamp[i]);
        pw_byte(':'); pw_byte('0' + ((time >> 4) & 0xFu)); pw_byte('0' + (time & 0xFu));   /* 秒数（BCD） */
        pw_chunk_close();
    }
    png_raw_left = h * (1u + 3u * w);
    png_first = 1u;
    png_block_open();
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *row = shot_row(phys + y * stride, rowb);
        png_raw(0);                                    /* 滤波：无 */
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

/* 截图按钮被轻按（常驻钩子的组合键服务） */
static void shot_request(void) {
    if (shot_state || st_pending || snap_active) return;
    if (!hook_cfg.shot_sectors) {
        feedback_show("NO SCREENSHOT FILE");
        return;
    }
    if (!shot_room()) {
        feedback_show("SCREENSHOTS FULL");    /* 文件在下次访问菜单时清空 */
        return;
    }
    if (((sd_state == 1u) && (sd_kind == 1u)) || sd_shot_pending) {
        feedback_show("SCREENSHOT BUSY");     /* 暂存区仍保留最后一张 */
        return;
    }
    shot_state = 1u;
    shot_ticks = 0;
}

/* 可以截图的时刻，按状态路径选择自己时刻的方式
 * （state_service）挑选：一次中断，只有 RCP 线路挂起（游戏监听的
 * Compare 匹配必须到达它：冻结会重新设定 Compare，已经到期的会被
 * 丢弃），并且在游戏已启用的线路中只有 VI、RSP 或 RDP 的，
 * 且 PI 和 SI 空闲。帧复制的 DMA 在完成时清除 PI 线路：
 * 若在游戏自己的 DMA 完成异常时或有一个挂起时截图，复制会吞掉
 * 游戏某线程正在等待的完成事件，该线程永远不会醒来。音频
 * 引擎通过此类 DMA 流式传输样本，在每次保持后突发，因此连续
 * 快速轻按会在几次截图内碰到这样的异常：音乐停止，或
 * 游戏停止。返回时刻对应的线路（MI_INTR_VI、_SP 或 _DP），无则 0。 */
#define SHOT_WAIT_MAX   120u     /* 等待一个的 VI 节拍数；之后放弃截图，并显示消息 */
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


/* 在干净时刻截图（前几帧为帧边界，之后还有 RSP 或 RDP 完成：
 * Perfect Dark 在每个 VI 都忙），在显示帧没有绘制消息之后
 * （每个异常都会查看，因此新缓冲区在反馈文本画上去之前
 * 被捕获） */
static void shot_service(void) {
    if (shot_state != 1u) return;
    uint32_t mi = shot_moment();
    if (mi && (mi != MI_INTR_VI) && (shot_ticks < STATE_PREFER_VI)) mi = 0;
    if (!mi) {
        if (shot_ticks > SHOT_WAIT_MAX) {
            shot_state = 0;
            crumb(0x69u, ST_TIMEOUT, shot_ticks);
            feedback_show("SCREENSHOT FAILED");
        }
        return;
    }
    uint32_t o = VI_ORIGIN_REG & 0x00FFFFFFu;
    if (msg_ticks && (shot_ticks < 4u) && (fb_same_buffer(o) == fb_drawn)) return;
    vi_frz_begin(mi == MI_INTR_VI);                   /* 在 VI 中断时，冻结按游戏本会做的那样瞄准场 */
    uint32_t r = shot_capture();
    vi_frz_end();
    shot_state = 0;
    crumb(0x69u, r, shot_len);
    if (r != ST_OK) {
        feedback_show("SCREENSHOT FAILED");
        return;
    }
    if (!sd_write_begin_shot(shot_len)) {
        crumb(0x6Au, sd_last_error, hook_cfg.shot_count);
        feedback_show("SCREENSHOT FAILED");
        return;
    }
    feedback_show("SCREENSHOT SAVED");
}

/* 借用模式：轻按来自监视器（op 7）；帧被捕获，其复制到卡的操作
 * 在该次访问内跑到结束。无文本：我们的任何东西都不会留下来绘制它。 */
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

/* 一次访问：同步执行监视器请求的动作。 */
static void borrow_run(void) {
    uint32_t op = BORROW_REQ & 0xFFu;
    borrow_mi = (BORROW_REQ >> 8) & 0x3Fu;   /* 监视器的时刻（mt_trigger） */
    uint32_t cause = c0_cause();
    uint32_t c_in = c0_count(), cmp_in = c0_compare();   /* 我们发现时的游戏时钟 */
    uint32_t slot0 = hook_cfg.cur_slot, shot_fill0_in = hook_cfg.shot_fill;
    BORROW_REQ = 0;
    borrow_epilogue = MONITOR_KSEG1_CUR;  /* +0：mon_epilogue */
#if SC64SS_CARD_DIRECT
    /* 首先把显示切离我们驻地之下的缓冲区：下方各表要从卡读取每个卡槽
     * 的头（数十毫秒），在切换之前显示缓冲区在我们驻地中的行会显示
     * 我们自己的字节（Pokemon Stadium 2 的对战：面板打开时顶部或底部出现一条噪点带）。
     * 切换只读取 VI 和监视器的
     * 历史；面板总是如此（op 3），恢复则作为它变成的读取（op 4） */
    if ((op == 1u) || (op == 2u) || (op == 3u) || (op == 4u) || (op == 7u)) bufsw_begin(op == 3u);
#endif
    crumb(0x60u, op, BORROW_GUARD);
    if (ensure_unlocked()) {
        dbg_unlock_ok++;                  /* state_queue 希望已收到卡带的回应 */
    } else {
        crumb(0x61u, 0, 0);
#if SC64SS_CARD_DIRECT
        bufsw_end();
#endif
        return;
    }
#if SC64SS_CARD_DIRECT
    cd_tables_init();                     /* cfg 来自镜像，索引来自文件，暂存文件的扇区 */
#endif
    if (op == 4u) {                       /* 挂起状态：如同常驻钩子的恢复 */
        uint32_t slot = hook_cfg.resume_card;   /* 卡槽 + 1（菜单在其文件中找到了标记） */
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
    pak_ctl_load();                   /* 虚拟 pak 的站点字，用于状态复制（以及 op 6） */
    if (op != 6u) {                   /* （pak 自己的借用不回答 PC 请求：挂起的请求
                                       * 留在卡带上，供监视器在其之后装备） */
        borrow_pc = hook_cfg.pc_req;  /* PC 的请求，若本次借用是其一：在结束时回答 */
        AI_DG_KICK((hook_cfg.pc_req >> 8) & 0xFu);
        hook_cfg.pc_req = 0;          /* （对块的写回不得重复它） */
    }
#if !SC64SS_CARD_DIRECT
    if ((op == 1u) || (op == 2u) || (op == 3u) || (op == 7u)) bufsw_begin((op == 3u) && SC64SS_CARD_DIRECT);   /* 显示切离我们驻地之下的缓冲区；面板总是如此，直连卡 */
#endif
    uint32_t pc_status = ST_OK;
    if (op == 5u) {
#if SC64SS_CARD_DIRECT
        pc_status = ST_BAD_ARGS;      /* PC 的原始帧写入卡带槽：此模式下没有卡带槽 */
#else
        pc_status = shot_take();      /* 给 PC 的截图：不涉及状态机制 */
#endif
        crumb(0x64u, pc_status, hook_cfg.pc_shot);
    } else if (op == 7u) {
        pc_status = shot_borrow();    /* 截图按钮（或 PC 的请求）：帧写入卡 */
    } else if (op == 6u) {
        pc_status = pak_borrow();     /* 虚拟 pak 的服务：站点、卡镜像 */
        crumb(0x65u, pc_status, tramp_state);
    } else if (op == 1u) {
        if ((borrow_pc & 0xFF00u) == 0x5700u) {
            st_view_live = 1u;        /* PC 的拍照暂停走保存操作 */
        }
        state_queue(STATE_OP_SAVE);
    } else if (op == 2u) {
        if ((borrow_pc & 0xFF00u) == 0x5600u) {
            st_view = 1u;             /* PC 的查看请求走读取操作 */
        }
        state_queue(STATE_OP_LOAD);
    } else if (op == 3u) {
        state_queue(STATE_OP_MENU);
    } else {
        return;
    }
    /* 监视器在干净的 VI 时刻触发（RCP 空闲，VI 是唯一挂起的
     * 中断），因此第一次查看应该能捕获它；短暂等待覆盖罕见情况 */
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
    /* 保存的 SD 镜像，直到结束 */
    t0 = c0_count();
    while ((sd_state == 1u) || sd_pending_slot || sd_shot_pending) {
        sd_service();
        if ((c0_count() - t0) > 46875u * 30000u) break;
        exit_wait_ms(1u);
    }
    rom_write_set(0);
    if ((hook_cfg.cur_slot != slot0) || (hook_cfg.shot_fill != shot_fill0_in)) {
        /* 面板上选中的槽位，或截图在文件中的位置，写入暂存
         * 副本：下次访问从它开始（访问的静态变量不会留存） */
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
    /* 游戏时钟：整个借用从未发生。状态机制的冻结
     * 只隐藏自身跨度（vi_frz_end），而在借用模式下保存的 SD 镜像
     * 必须在游戏取回 RAM 之前跑到结束：
     * 一秒或更久，游戏被保持且 Count 仍在走。
     * Episode I Racer 在该间隙上积分物理，每次保存后悬浮艇都会向前传送）；
     * 截图也以同样方式泄漏了自身跨度。Count 和 Compare
     * 回到借用的第一瞬间（监视器围绕此处的副本以及
     * 收尾段的副本至多数帧）。读取永不走到这里。 */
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
    TR_STAGE = 3; /* DIAG：C 进入 */
    dbg_entries++;
    if (borrowed_mode()) {
        /* 监视器在它自己的卡带取指和传输替换它们之前
         * 取得了游戏的 PI 地址寄存器（向量字 0x1D0/0x1D4，lowpage.S） */
        pi_saved_dram = *(vu32 *)0x800001D0u;
        pi_saved_cart = *(vu32 *)0x800001D4u;
    } else {
        pi_saved_dram = PI_DRAM_ADDR;
        pi_saved_cart = PI_CART_ADDR;
    }
    si_saved_dram = SI_DRAM_ADDR;
#if AI_REPLAY
    if (borrowed_mode()) {
        /* 监视器在借用的第一瞬间取得它（CTX+0x234）：现在，经过暂存
         * 和钩子自己的传输后，一个小 DMA 已排空 */
        pio_read(0xA0000000u | (CTX_PI_CUR + 0x234u), &ai_moment);
        pio_read(0xA0000000u | (CTX_PI_CUR + 0x23Cu), &ai_rate_bytes);   /* 以及在那里计时的 DMA 排空（mon_airate） */
        pio_read(0xA0000000u | (CTX_PI_CUR + 0x240u), &ai_rate_ticks);
    } else {
        ai_moment = (AI_STATUS & (AI_REC_FULL | AI_REC_BUSY)) | AI_REC_VALID | (AI_LEN & 0x3FFFFu);   /* 游戏留下的音频 FIFO */
        ai_rate_bytes = 0;
        ai_rate_ticks = 0;
    }
#endif
    pi_touched = 0;
    si_touched = 0;

    cart_stalled = 0;

    if (borrowed_mode()) {
        borrow_run();                     /* 卡带监视器为一次操作进入我们 */
        goto out;
    }


    {
        uint32_t cz = c0_cause();
        if (((cz & CAUSE_EXC_MASK) != 0) && (((cz >> 2) & 0x1Fu) != 11u)) {
            flt_cause = cz;          /* 诊断：游戏故障（不是惰性 FPU 启用） */
            flt_epc = c0_epc();
            flt_bad = c0_badvaddr();
            flt_count = c0_count();
            flt_n++;
            if (flt_n <= 8u) {
                crumb(0xFAu, flt_epc, cz);   /* 启动最初几次故障：崩溃后可从 BRAM 读取 */
            }
        }
        state_service(cz);           /* v6：挂起的保存/读取占用第一个干净的 RCP 中断 */
        if (ai_measure_pending && !st_pending && !vi_frz_frozen && (AI_STATUS & 0x40000000u) && (AI_LEN_REG >= 1536u)) {
            ai_measure_now();        /* 慢动作声音：游戏音频速率，一次 */
        }
        if (((cz & CAUSE_EXC_MASK) == 0) && (cz & CAUSE_IP2_RCP) && (MI_INTERRUPT & (1u << 1))) {
            pad_si_tick();           /* 游戏的手柄块刚刚到达 */
        }
    }

    {
        SEC_T0();
        shot_service();                  /* 请求截图：显示帧，在任何文本画上去之前 */
        feedback_service();              /* 消息写入刚成为显示缓冲区的缓冲区 */
        SEC_END(dbg_sec_fb);
    }


    uint32_t cause = c0_cause();
    dbg_last_cause = cause;
    if ((cause & CAUSE_EXC_MASK) != 0) goto out;   /* 不是中断 */
    if (cause & CAUSE_IP4_PRENMI) {
        /* 按下复位：放手，并在数据缓冲区的 +0x1EFC 写入 'RSET' 供菜单使用，
         * 菜单在其开始时读取并清除它（其复位按钮设置可能随后重启游戏；
         * 上电不会留下字） */
        pio_write(BRAM_BASE + 0x1EFCu, 0x52534554u);
        goto out;
    }
    if (!(cause & CAUSE_IP2_RCP)) goto out;        /* RCP 线路未挂起 */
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
    {   /* 游戏通常的音频缓冲区：见到的最大剩余长度，缓慢衰减 */
        uint32_t l = AI_LEN & 0x3FFFFu;
        if (l > ai_len_typ) ai_len_typ = l; else if (!(ticks & 63u)) ai_len_typ -= ai_len_typ >> 3;
    }
#endif
    vi_fld_record();                                 /* 游戏为刚结束的场写入的寄存器组 */
    dbg_gate_pass++;
    TR_STAGE = 4; /* DIAG：通过 VI 门控 */
    cart_stalled = 0; /* 每个节拍重试卡带 */
    pad_vi_refresh();                                /* 来自上次传输块的按键，用于 SI 完成不引发异常的游戏 */
    combo_service();                                 /* v6：保存/读取/菜单组合键（在手柄读取时于 SI 时刻读取） */
    if (shot_state) shot_ticks++;
    {
        SEC_T0();
        feedback_tick();
        SEC_END(dbg_sec_fb);
    }
    speed_hold();                                    /* 慢动作 / 逐帧步进：游戏在此等待 */


    dbg_last_pi = PI_STATUS;
    if (dbg_last_pi & 3u) goto out; /* 有游戏 PI 操作在进行中：礼貌地跳过 */
    {
        SEC_T0();
        sd_service();               /* 进行中的 SD 镜像（如有）。仅从这里：它的轮询过去
                                     * 会等待游戏自己的传输（处理程序中最多 2 ms，
                                     * Turok 2 流式传输时每帧都如此），镜像感觉像延迟 */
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
    cd_tables_init();                /* 从闪存读入索引和截图头，一次 */
#endif

    {
        SEC_T0();
        vpak_service();              /* 虚拟 Controller Pak：加载一次，脏时刷新 */
        SEC_END(dbg_sec_vp);
    }
    if (!resume_done && hook_cfg.resume_card && !st_pending && !snap_active &&
        (((ticks >= 60u) && pad_valid) || (ticks >= 600u))) {
        /* 挂起状态（菜单在槽位文件中找到了其标记）：像
         * 组合键那样读取它，在游戏启动并轮询其控制器之后（至少一秒，
         * 至多十秒），以便其硬件已设置好 */
        resume_done = 1;
        uint32_t slot = hook_cfg.resume_card - 1u;
        if (slot < card_count()) {
            hook_cfg.cur_slot = slot;
            resume_pending = slot + 1u;
            state_queue(STATE_OP_LOAD);
        }
    }
    /* ROM 写入在此保持关闭；仅在冻结或快照时调用 rom_write_set(1) */

out:
    TR_STAGE = 5; /* DIAG：C 离开 */
    if (vi_frz_ended) {
        vi_resume_align();        /* 游戏的 VI 处理器在垂直消隐中运行，而不是帧中间 */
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

#include "ff_view.c"      /* 冻结帧查看器：对已读取状态按 VIEW（在其使用的所有内容之后） */
