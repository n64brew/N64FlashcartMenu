#include <libdragon.h>

#include "boot_io.h"
#include "boot.h"
#include "cheats.h"
#include "cic.h"
#include "reboot.h"
#include "vr4300_asm.h"
#include "../flashcart/sc64/sc64_ll.h"

/**
 * 为已配置的启动设备选择基础 IO 地址。
 *
 * @param params 启动参数，其 `device_type` 决定基础地址。
 * @returns 指向与 `params->device_type` 对应的启动设备基础 IO 寄存器的指针（例如 `ROM_CART` 或 `ROM_DDIPL`）。
 */
static io32_t *boot_get_device_base (boot_params_t *params) {
    io32_t *device_base_address = ROM_CART;
    if (params->device_type == BOOT_DEVICE_TYPE_64DD) {
        device_base_address = ROM_DDIPL;
    }
    return device_base_address;
}

static cic_type_t boot_detect_cic (boot_params_t *params) {
    io32_t *base = boot_get_device_base(params);

    uint8_t ipl3[IPL3_LENGTH] __attribute__((aligned(8)));

    data_cache_hit_writeback_invalidate(ipl3, sizeof(ipl3));
    dma_read_raw_async(ipl3, (uint32_t) (&base[16]), sizeof(ipl3));
    dma_wait();

    return cic_detect(ipl3);
}

// SC64SS：libdragon 的 IPL3 在引导代码中包含一个 16 字节对齐的横幅
static bool boot_ipl3_is_libdragon (io32_t *base) {
    for (uint32_t off = 0x40; off < 0x1000; off += 16) {
        if ((io_read((uint32_t) (base) + off) == 0x204C6962UL) && (io_read((uint32_t) (base) + off + 4) == 0x64726167UL)) {
            return true;   // " Lib" "drag"
        }
    }
    return false;
}

// SC64SS：libdragon 的 IPL3 第三阶段中移交点的 ROM 偏移量：一条 `jr a0`，其
// 延迟槽设置栈指针，位于引导代码和 ELF 头之间。若不能
// 恰好找到一次，则为 0。
static uint32_t boot_libdragon_handoff (io32_t *base) {
    uint32_t elf = 0;
    for (uint32_t off = 0x1000; off < 0x20000; off += 0x100) {
        if (io_read((uint32_t) (base) + off) == 0x7F454C46UL) {
            elf = off;
            break;
        }
    }
    if (elf == 0) {
        return 0;
    }
    uint32_t found = 0;
    uint32_t n = 0;
    for (uint32_t off = 0x1000; (off + 4) < elf; off += 4) {
        if (io_read((uint32_t) (base) + off) == 0x00800008UL) {
            uint32_t slot = io_read((uint32_t) (base) + off + 4) & 0xFC1FFFFFUL;
            if ((slot == 0x0000E825UL) || (slot == 0x0000E821UL)) {
                found = off;
                n++;
            }
        }
    }
    return (n == 1) ? found : 0;
}

// SC64SS：桩恢复的所有内容现在都写入卡带，而补丁程序和
// 引擎的临时副本仍在 RAM 中；随后将移交点指向该桩。
static void boot_libdragon_stage (io32_t *base, uint32_t handoff) {
    // 菜单在退出时锁定了卡带的寄存器并禁用了 ROM 写入
    io_write(0x1FFF0010UL, 0);
    io_write(0x1FFF0010UL, 0x5F554E4CUL);
    io_write(0x1FFF0010UL, 0x4F434B5FUL);
    sc64_ll_set_config(CFG_ID_ROM_WRITE_ENABLE, true);
    // （非缓存读取：生成器已回写其缓存，而每个 4 KiB 的其余部分
    // 是 RAM 中原有的内容，永远不会被执行）
    const volatile uint32_t *patcher = (const volatile uint32_t *) (0xA0000000UL | (SC64SS_LDBOOT_PATCHER_RAM & 0x1FFFFFFFUL));
    const volatile uint32_t *engine = (const volatile uint32_t *) (0xA0000000UL | (SC64SS_LDBOOT_ENGINE_RAM & 0x1FFFFFFFUL));
    for (uint32_t i = 0; i < SC64SS_LDBOOT_REGION_WORDS; i++) {
        io_write(SC64SS_LDBOOT_PI + SC64SS_LDBOOT_PATCHER_OFF + (4 * i), patcher[i]);
        io_write(SC64SS_LDBOOT_PI + SC64SS_LDBOOT_ENGINE_OFF + (4 * i), engine[i]);
    }
    uint32_t stub[32];
    uint32_t n = cheats_libdragon_stub(stub);
    for (uint32_t i = 0; i < n; i++) {
        io_write(SC64SS_LDBOOT_PI + (4 * i), stub[i]);
    }
    io_write((uint32_t) (base) + handoff, I_J(0xB0000000UL | SC64SS_LDBOOT_PI));
    // 卡带块 RAM 中供 PC 读取的线索：移交点的偏移量、一个标记
    io_write(0x1FFE0FF0UL, handoff);
    io_write(0x1FFE0FF4UL, 0x4C444254UL);
}

/**
 * 准备系统硬件，加载重启代码和 IPL3，安装作弊码，并使用提供的启动参数将控制权移交给重启例程。
 *
 * 此函数执行 CIC 检测（并可选地填充 CIC 种子），规范化直通 TV 类型，配置并复位 CPU/SP/PI/VI/AI 状态，根据启动设备编程 PI DOM 时序，将重启例程复制到 SP IMEM、IPL3 复制到 SP DMEM，安装作弊码，安排启动时寄存器，并跳转到内存中的重启入口。如果控制权返回，该函数将无限循环。
 *
 * @param params 启动配置和状态。读取的字段包括 device_type、tv_type、detect_cic_seed 和 cheat_list。返回时此函数可能修改 params->tv_type（应用直通规范化时）和 params->cic_seed（detect_cic_seed 为 true 时）。
 */
void boot (boot_params_t *params) {
    cic_type_t cic_type = boot_detect_cic(params);
    // SC64SS：该 ROM 是否使用 libdragon 的引导代码启动，在此处读取（CIC 检测
    // 也以同样方式读取 ROM），而不是在下面的 PI 复位之后：在那里读取会导致主机
    // 在每个游戏上都卡死。
    bool libdragon = boot_ipl3_is_libdragon(boot_get_device_base(params));

    if (params->detect_cic_seed) {
        params->cic_seed = cic_get_seed(cic_type);
    }

    if (params->tv_type == BOOT_TV_TYPE_PASSTHROUGH) {
        switch (get_tv_type()) {
            case TV_PAL:
                params->tv_type = BOOT_TV_TYPE_PAL;
                break;
            case TV_NTSC:
                params->tv_type = BOOT_TV_TYPE_NTSC;
                break;
            case TV_MPAL:
                params->tv_type = BOOT_TV_TYPE_MPAL;
                break;
            default:
                params->tv_type = BOOT_TV_TYPE_NTSC;
                break;
        }
    }

    while (!(cpu_io_read(&SP->SR) & SP_SR_HALT));

    cpu_io_write(&SP->SR,
        SP_SR_CLR_SIG7 |
        SP_SR_CLR_SIG6 |
        SP_SR_CLR_SIG5 |
        SP_SR_CLR_SIG4 |
        SP_SR_CLR_SIG3 |
        SP_SR_CLR_SIG2 |
        SP_SR_CLR_SIG1 |
        SP_SR_CLR_SIG0 |
        SP_SR_CLR_INTR_BREAK |
        SP_SR_CLR_SSTEP |
        SP_SR_CLR_INTR |
        SP_SR_CLR_BROKE |
        SP_SR_SET_HALT
    );
    cpu_io_write(&SP->SEMAPHORE, 0);
    cpu_io_write(&SP->PC, 0);

    while (cpu_io_read(&SP->DMA_BUSY));

    cpu_io_write(&PI->SR, PI_SR_CLR_INTR | PI_SR_RESET);

    // 在继续之前等待 VI 完成当前帧。 
    // 这确保 VI 不会正在读取 RDRAM， 
    // 从而避免在清空 RDRAM 时导致数据损坏。
    while ((cpu_io_read(&VI->CURR_LINE) & ~(VI_CURR_LINE_FIELD)) != 0);

    /* 完全重新初始化音频寄存器（所有被引导的 ROM 都应自行初始化） */
    cpu_io_write(&AI->MADDR, 0);
    cpu_io_write(&AI->LEN, 0);

    /* 完全重新初始化 VI 寄存器（所有被引导的 ROM 都应自行初始化） */
    cpu_io_write(&VI->V_INTR, 0x3FF); /*< 垂直中断。 */
    cpu_io_write(&VI->H_LIMITS, 0); /*< 水平限制。 */
    cpu_io_write(&VI->CURR_LINE, 0); /*< 当前扫描线。 */
    // SC64SS：不适用于使用 libdragon 引导代码的 ROM。
    if (!libdragon) {
    cpu_io_write(&VI->CR, 0); /**< 控制：关闭 VI（SC64SS）。 */
    cpu_io_write(&VI->MADDR, 0); /**< 内存地址。 */
    cpu_io_write(&VI->H_WIDTH, 0); /**< 水平宽度。 */
    cpu_io_write(&VI->TIMING, 0); /**< 时序。 */
    cpu_io_write(&VI->V_SYNC, 0); /**< 垂直同步。 */
    cpu_io_write(&VI->H_SYNC, 0); /**< 水平同步。（此参数对 RD RAM 初始化尤为重要） */
    cpu_io_write(&VI->H_SYNC_LEAP, 0); /**< 水平同步跳跃。 */
    cpu_io_write(&VI->V_LIMITS, 0); /**< 垂直限制。 */
    cpu_io_write(&VI->COLOR_BURST, 0); /**< 色同步。 */
    cpu_io_write(&VI->H_SCALE, 0); /**< 水平缩放。 */
    cpu_io_write(&VI->V_SCALE, 0); /**< 垂直缩放。 */
    }

    while (cpu_io_read(&SP->SR) & SP_SR_DMA_BUSY);

    uint32_t *reboot_src = &reboot_start;
    io32_t *reboot_dst = SP_MEM->IMEM;
    size_t reboot_instructions = (size_t) (&reboot_size) / sizeof(uint32_t);

    for (unsigned int i = 0; i < reboot_instructions; i++) {
        cpu_io_write(&reboot_dst[i], reboot_src[i]);
    }

    cpu_io_write(&PI->DOM[0].LAT, 0xFF);
    cpu_io_write(&PI->DOM[0].PWD, 0xFF);
    cpu_io_write(&PI->DOM[0].PGS, 0x0F);
    cpu_io_write(&PI->DOM[0].RLS, 0x03);

    io32_t *base = boot_get_device_base(params);
    uint32_t pi_config = io_read((uint32_t) (base));

    cpu_io_write(&PI->DOM[0].LAT, pi_config & 0xFF);
    cpu_io_write(&PI->DOM[0].PWD, pi_config >> 8);
    cpu_io_write(&PI->DOM[0].PGS, pi_config >> 16);
    cpu_io_write(&PI->DOM[0].RLS, pi_config >> 20);

    if (cpu_io_read(&DPC->SR) & DPC_SR_XBUS_DMEM_DMA) {
        while (cpu_io_read(&DPC->SR) & DPC_SR_PIPE_BUSY);
    }

    io32_t *ipl3_src = base;
    io32_t *ipl3_dst = SP_MEM->DMEM;

    for (int i = 16; i < 1024; i++) {
        cpu_io_write(&ipl3_dst[i], io_read((uint32_t) (&ipl3_src[i])));
    }

    // SC64SS：使用 libdragon IPL3 的 ROM 通过卡带上的桩获取引擎
    // （cheats.h）：驻留在 RAM 中的任何内容都无法在该引导代码下幸存，而它向
    // 游戏的移交从卡带运行，菜单可以在那里将其指向该桩。
    uint32_t handoff = libdragon ? boot_libdragon_handoff(base) : 0;

    // SC64SS：没有移交点的 libdragon 引导代码（比此查找器更新的引导代码
    // 会如此识别）：不安装任何内容，零售方式会修补非零售版的
    // 引导代码，游戏则照常运行（菜单也会让该例程不介入）
    bool cheats_installed = (libdragon && (handoff == 0)) ? false :
        cheats_install(cic_type, params->cheat_list, params->hook_blob, params->hook_size, params->boot_patches, params->boot_patch_count, params->hook_borrowed, params->watch_reads, libdragon, params->hook_staging_pi, params->hook_monitor_pi, params->hook_lp_alt);

    if (libdragon && (handoff != 0) && cheats_installed) {
        boot_libdragon_stage(base, handoff);
    }

    register uint32_t clear_rdram asm ("s1");
    register uint32_t skip_rdram_reset asm ("a0");
    register uint32_t boot_device asm ("s3");
    register uint32_t tv_type asm ("s4");
    register uint32_t reset_type asm ("s5");
    register uint32_t cic_seed asm ("s6");
    register uint32_t version asm ("s7");

    // SC64SS：即使安装了作弊码或存档状态，每个 ROM 的“清除 RDRAM”选项
    // 仍然有效。清除仅覆盖低 4 MiB；补丁程序
    // 和引擎的临时副本位于 0x80700000 和 0x80710000，
    // 之后 hook 从卡带获取，因此我们的任何内容都不会丢失。
    clear_rdram = params->clear_rdram;
    // （libdragon ROM 的引擎在卡带上等待，因此其 RAM 可以照常复位）
    skip_rdram_reset = cheats_installed && !libdragon;
    boot_device = (params->device_type & 0x01);
    tv_type = (params->tv_type & 0x03);
    reset_type = BOOT_RESET_TYPE_COLD;
    cic_seed = (params->cic_seed & 0xFF);
    version = (params->tv_type == BOOT_TV_TYPE_PAL) ? 6
            : (params->tv_type == BOOT_TV_TYPE_NTSC) ? 1
            : (params->tv_type == BOOT_TV_TYPE_MPAL) ? 4
            : 0;

    asm volatile (
        "li $t3, %[c0_status] \n"
        "mtc0 $t3, $12 \n"
        "ctc1 $zero, $f31 \n"
        "la $t3, reboot \n"
        "jr $t3 \n" ::
        [c0_status] "i" (C0_STATUS_CU1 | C0_STATUS_CU0 | C0_STATUS_FR),
        [clear_rdram] "r" (clear_rdram),
        [skip_rdram_reset] "r" (skip_rdram_reset),
        [boot_device] "r" (boot_device),
        [tv_type] "r" (tv_type),
        [reset_type] "r" (reset_type),
        [cic_seed] "r" (cic_seed),
        [version] "r" (version) :
        "t3"
    );

    while (1);
}
