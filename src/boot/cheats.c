/**
 * @file cheats.c
 * @brief 作弊引擎实现
 * @ingroup boot
 */

#include <libdragon.h>
#include "boot_io.h"
#include "cheats.h"
#include "vr4300_asm.h"
#include "hook_blob.h"

#define HIT_INVALIDATE_I ((4 << 2) | 0)
#define HIT_WRITE_BACK_D ((6 << 2) | 1)

#define D_CACHE_LINE_SIZE (16)

#define CAUSE_IRQ_PRE_NMI (1 << 12)
#define CAUSE_EXC_CODE_MASK (0x7C)
#define CAUSE_EXC_CODE_WATCH (0x5C)

#define WATCHLO_W (1 << 0)
#define WATCHLO_R (1 << 1)

// SC64SS：额外的指令编码器（vr4300_asm.h 缺少这些）
#define I_ADDU(rd, rs, rt) __ASM_R_INST(OP_SPECIAL, rs, rt, rd, 0, FUNCT_ADDU)
#define I_SUBU(rd, rs, rt) __ASM_R_INST(OP_SPECIAL, rs, rt, rd, 0, FUNCT_SUBU)
#define I_SLL(rd, rt, sa) __ASM_R_INST(OP_SPECIAL, 0, rt, rd, sa, FUNCT_SSL)
#define I_SLTIU(rt, rs, immediate) __ASM_I_INST(OP_SLTIU, rs, rt, immediate)


#define RELOCATED_EXCEPTION_HANDLER_ADDRESS (0x80000120)
#define EXCEPTION_HANDLER_ADDRESS (0x80000180)
#define PATCHER_ADDRESS (0x80700000)
#define ENGINE_TEMPORARY_ADDRESS (PATCHER_ADDRESS + 0x10000)
#define DEFAULT_ENGINE_ADDRESS (0x807C5C00)
// SC64SS：诸如 Zelda OoT 之类的游戏会在启动时将其引导段以上
// 直到 osMemSize 的所有 RAM 清零（DK64 还会清除 0x805FB300..0x80800000），这会擦除
// 位于 0x807C5C00 的引擎以及第一次中断之前的 hook。没有作弊码时，
// 引擎为 24 个字，可放入通用异常向量槽未使用的尾部
// （libultra 在 0x80000180 写入 16 字节；CPU 只会跳转到
// 0x180；6105 IPL3 的 RAM 窗口为 0x200..0x2FF），没有游戏会清扫这里。
// 其尾部随后运行位于 osAppNMIBuffer 和 6105
// memsize 字之间空洞中的桩，每当 hook 的第一个字缺失时，
// 就从卡带暂存区重新复制 hook，因此 hook 也能在游戏的清扫中幸存。
// SC64SS：引擎过去位于 0x80000190（通用异常槽的
// 尾部）。Banjo-Kazooie 的复制保护会读取 6103 IPL3 在
// 0x1D8（以及 0x200、0x22C、0x238）处的 RAM 副本，当 0x1D8 不是 IPL3 字时，会构造
// 每个相机的破坏性近/远裁剪平面（黑色天空、世界的一条细片，
// 只有薄薄一层世界）。XTLB-refill 槽的尾部（0x090..0x0EF）至今没有任何
// 已知游戏会检查，也从不会被执行：libultra 在 0x080 写入 16 字节。
#define SC64SS_LOWPAGE_ENGINE_ADDRESS   (0x80000090)
// SC64SS 二分调试（开发用，由 build_ce.sh 根据 SC64SS_BISECT 设置；0 = 真实
// 版本）：借用模式安装时省略部分内容，用于排查 Perfect Dark 的
// 黑屏。1 = 仅引擎（尾部直接跳转到游戏，无
// 片段、无门控），2 = 也包含片段但仍无门控，3 = 完全不包含引擎，
// 4 = 无观察点，5 = 观察点触发但引擎仅解除它（无
// 重定位），6/7 = 基址寄存器硬编码为 t7（7：之后解除），9 =
// 真实重定位，在第一次异常时解除，10 = 5 加上自修改
// 存储和缓存操作，11 = 5 且占位符构造为 ori t7,k0,0x120（无
// 运行时自修改），12 = 11 且尾部直接跳转到游戏。
#ifndef SC64SS_BISECT
#define SC64SS_BISECT 0
#endif
// SC64SS 诊断（开发用，由 build_ce.sh 设置）：引擎将所见的每次异常的 Cause
// 写到卡带缓冲区 +0x1FC8 处，替代 NMI 前的
// 解除操作，因此第一次中断前的卡死会显示游戏在何处循环。
#define SC64SS_DIAG_WATCHEPC 0
// SC64SS：引擎的观察点也覆盖对向量的读取（参见下面的 WatchLo
// 设置）；build_ce.sh 可以在二分调试时将其关闭。
#define SC64SS_WATCH_READS 1
#define SC64SS_REINSTALL_STUB_ADDRESS   (0x80000360)
// SC64SS：备用向量页布局（lowpage.S SC64SS_LP_ALT、lowpage_alt.ld），用于某个
// 首次中断后会清除 0x300 以下页面的游戏（Pokemon Stadium 2）：
// 引擎位于 0x360（该驻地可幸存），其尾部位于 0x3C0 的前端中，当门控存在于 0x200 时
// 就运行它，否则让卡带安装器放回所有片段；EXIT 从起始处就在
// 0x1DC。使用安装器备用版本的卡带借用监视器也一并采用此布局。
#define SC64SS_LOWPAGE_ALT_ENGINE_ADDRESS (0x80000360)
#define SC64SS_LOWPAGE_ALT_FRONT_ADDRESS  (0x800003C0)
#define SC64SS_LOWPAGE_ALT_GATE_ADDRESS   (0x80000200)
// SC64SS 借用模式：引擎的尾部首先运行向量页的预安装
// 检查（lowpage.S 中位于 0x1DC 的 lp_preinstall，然后是 0x118 和 0x178），该检查仅当
// 中断时 PI 空闲才继续执行卡带中监视器的门控安装器（monitor.S 的 mon_install）
// ——在游戏 DMA 期间进行卡带读取会冻住主机（Indiana
// Jones）——否则转到游戏的向量字；安装器将
// 门控复制到 0x360，并将尾部改写为 j 0x360。补丁程序无法自行将
// 门控留在那里：Perfect Dark 的启动栈位于低页（sp =
// 0x80000F10，栈帧向下到 0x35C），并在第一次中断前覆盖了它。
#define SC64SS_LOWPAGE_TRAMP_ADDRESS    (SC64SS_LOWPAGE_110_ADDRESS + 8)
// 卡带 SDRAM 中 hook 的暂存副本：由 hook 自身布局（hook.c），并
// 通过 hook_blob.h 导出，使菜单的槽位表和补丁程序保持一致。
#define SC64SS_HOOK_STAGING_PI_ADDRESS  (SC64SS_HOOK_STAGING_PI)
_Static_assert((SC64SS_HOOK_STAGING_PI_ADDRESS & 0xFFFF) == 0, "the staging address must be 64 KiB aligned (lui only)");

/** @brief 作弊码结构体 */
typedef struct {
    uint8_t type; /**< 作弊码类型 */
    uint32_t address; /**< 作弊码地址 */
    uint16_t value; /**< 作弊码值 */
} cheat_t;

/** @brief 作弊码条目结构体 */
typedef struct {
    cheat_t main; /**< 主作弊码 */
    cheat_t sub; /**< 子作弊码 */
} cheat_entry_t;

/** @brief 特殊作弊码类型枚举 */
typedef enum {
    SPECIAL_CLEAR_MEMORY = 0x20, /**< 启动时清除 0x80000200-0x80000300 之间的内存 */
    SPECIAL_SECONDARY_EXCEPTION_HANDLER = 0xCC, /**< 使用备用异常处理程序 */
    SPECIAL_SET_ENTRYPOINT_ADDR = 0xDE, /**< 设置启动入口点地址 */
    SPECIAL_DISABLE_EXPANSION_PAK = 0xEE, /**< 禁用扩展包（Expansion Pak） */
    SPECIAL_WRITE_BYTE_ON_BOOT = 0xF0, /**< 启动时写入字节 */
    SPECIAL_WRITE_SHORT_ON_BOOT = 0xF1, /**< 启动时写入半字 */
    SPECIAL_SET_STORE_LOCATION = 0xFF, /**< 设置存储位置 */
} cheat_type_special_t;

#define IS_WIDTH_16(t) ((t) & (1 << 0))
#define IS_CONDITION_NOT_EQUAL(t) ((t) & (1 << 1))
#define IS_CONDITION_GS_BUTTON(t) ((t) & (1 << 3))

#define IS_TYPE_REPEATER(t) ((t) == 0x50)
#define IS_TYPE_WRITE(t) ((((t)&0xF0) == 0x80) || (((t)&0xF0) == 0xA0))
#define IS_TYPE_CONDITIONAL(t) (((t) == 0xD0) || ((t) == 0xD1) || ((t) == 0xD2) || ((t) == 0xD3))

#define IS_DOUBLE_ENTRY(t) (IS_TYPE_CONDITIONAL(t) || IS_TYPE_REPEATER(t))

#define X106_XOR_CONSTANT (0x0260BCD5)
#define X106_ENC_START (0x13C)

/**
 * @brief 获取 CIC x106 加密区域中给定偏移量的 XOR 值。
 *
 * 对此函数的调用应始终被化简为常量。
 *
 * @param seed IPL3 校验和种子（对于 x106 应始终为 0x85；参见 cic_get_seed()）。
 * @param offset 要计算的加密区域中的偏移量。
 * @return 计算出的 XOR 值。
 */
__attribute__((always_inline))
static inline uint32_t cheats_calc_x106_xor(uint8_t seed, uint8_t offset) {
    uint32_t val = X106_XOR_CONSTANT * seed + 1;
    #pragma GCC unroll 256
    for (uint8_t i = 0; i < offset; i++) {
        val *= X106_XOR_CONSTANT;
    }
    return val;
}

/**
 * @brief 用作弊引擎修补 IPL3。
 * 
 * @param cic_type CIC 类型。
 * @param target 目标地址。
 * @return 如果无法应用补丁（不支持的 IPL3）则返回 true，成功则返回 false。
 */
static bool cheats_patch_ipl3 (cic_type_t cic_type, io32_t *target) {
    uint32_t patch_offset = 0;
    uint32_t j_instruction = I_J((uint32_t)(target));

    io32_t *ipl3 = SP_MEM->DMEM;

    switch (cic_type) {
    case CIC_5101: patch_offset = 476; break;
    // SC64SS：6101 IPL3（CRC 6170A4A1，Star Fox 64）的 `jr $t1` 位于第
    // 476 个字，而不是 466；使用 466 时下面的检查看到的是 `bne`，游戏会静默地
    // 在没有引擎的情况下启动。7102（PAL）在验证之前保留上游的值。
    case CIC_6101: patch_offset = 476; break;
    case CIC_7102: patch_offset = 466; break;
    case CIC_x102: patch_offset = 475; break;
    case CIC_x103: patch_offset = 472; break;
    case CIC_x105: patch_offset = 499; break;
    case CIC_x106: patch_offset = 488; break;
    default: return true;
    }

    // 注意：检查 "jr $t1" 指令
    //       Libdragon IPL3 可能被暴力伪造为带有任意零售版
    //       CIC 种子和校验和，而我们仅支持零售版 libultra IPL3
    uint32_t test_instruction = cpu_io_read(&ipl3[patch_offset]);
    if (cic_type == CIC_x106) {
        // 注意：CIC x106 IPL3 是部分加扰的
        test_instruction ^= cheats_calc_x106_xor(cic_get_seed(cic_type), patch_offset - X106_ENC_START);
    }

    if ((test_instruction != I_JR(REG_T1)) && (cic_type != CIC_x106)) {
        // SC64SS：表中未命中（一个我们尚未测量的 IPL3 变体）。零售版
        // IPL3 在此附近以一条 `jr $t1` 结束其游戏启动；
        // 如果它唯一存在就用它，而不是在没有引擎的情况下启动。
        uint32_t found = 0, n = 0;
        for (uint32_t i = 440; i < 520; i++) {
            if (cpu_io_read(&ipl3[i]) == I_JR(REG_T1)) {
                found = i;
                n++;
            }
        }
        if (n == 1) {
            patch_offset = found;
            test_instruction = I_JR(REG_T1);
        }
    }
    if (test_instruction != I_JR(REG_T1)) {
        return true;
    }

    switch (cic_type) {
    case CIC_x105:
        // 注意：这会禁用游戏代码校验和验证
        cpu_io_write(&ipl3[486], I_NOP());
        break;

    case CIC_x106:
        // 注意：CIC x106 IPL3 是部分加扰的
        j_instruction ^= cheats_calc_x106_xor(cic_get_seed(cic_type), patch_offset - X106_ENC_START);
        break;

    default: break;
    }

    cpu_io_write(&ipl3[patch_offset], j_instruction);

    return false;
}

/**
 * @brief 从作弊码列表中获取下一个作弊码条目。
 * 
 * @param cheat_list 指向作弊码列表的指针。
 * @param cheat 指向作弊码条目结构体的指针。
 * @return 如果成功则返回 true，否则返回 false。
 */
static bool cheats_get_next (uint32_t **cheat_list, cheat_entry_t *cheat) {
    cheat_t *c = &cheat->main;
    cheat->sub.type = 0;

    for (int i = 0; i < 2; i++) {
        uint32_t raw[2] = {(*cheat_list)[0], (*cheat_list)[1]};

        (*cheat_list) += 2;

        if ((raw[0] == 0) && (raw[1] == 0)) {
            return false;
        }

        c->type = ((raw[0] >> 24) & 0xFF);
        c->address = (raw[0] & 0xA07FFFFF);
        c->value = (raw[1] & 0xFFFF);

        if (!IS_DOUBLE_ENTRY(c->type)) {
            break;
        }

        c = &cheat->sub;
    }

    return true;
}

/**
 * @brief 从作弊码列表中获取引擎地址。
 * 
 * @param cheat_list 指向作弊码列表的指针。
 * @return io32_t* 引擎地址。
 */
static io32_t *cheats_get_engine_address (uint32_t *cheat_list) {
    cheat_entry_t cheat;
    uint32_t entries = 0;
    while (cheats_get_next(&cheat_list, &cheat)) {
        entries++;
        if (cheat.main.type == SPECIAL_SET_STORE_LOCATION) {
            return (io32_t *)(cheat.main.address & 0x807FFFFF);
        }
    }
    if (entries == 0) {
        // SC64SS：仅有存档状态、无作弊码：引擎可放入向量页
        return (io32_t *)(SC64SS_LOWPAGE_ENGINE_ADDRESS);
    }
    return (io32_t *)(DEFAULT_ENGINE_ADDRESS);
}

/**
 * @brief 更新指定内存范围的缓存。
 * 
 * @param start 起始地址。
 * @param end 结束地址。
 */
static void cheats_update_cache (volatile void *start, volatile void *end) {
    data_cache_hit_writeback(start, (end - start));
    inst_cache_hit_invalidate(start, (end - start));
}

/**
 * @brief 安装作弊引擎。
 * 
 * @param cic_type CIC 类型。
 * @param cheat_list 指向作弊码列表的指针。
 * @return 如果成功则返回 true，否则返回 false。
 */
// SC64SS 借用模式：补丁代码，在 IPL3 运行后，将 `words` 个字从
// `src` 处的临时副本复制到 `dst` 处的驻地，然后回写缓存行
// 并将它们从 I-cache 中移除（与引擎副本使用的序列相同）。
static io32_t *cheats_emit_copy (io32_t *p, uint32_t src, uint32_t dst, uint32_t words) {
    uint32_t src_end = src + 4 * words;
    *p++ = I_LUI(REG_T3, A_BASE(src));
    *p++ = I_ADDIU(REG_T3, REG_T3, A_OFFSET(src));
    *p++ = I_LUI(REG_T4, A_BASE(src_end));
    *p++ = I_ADDIU(REG_T4, REG_T4, A_OFFSET(src_end));
    *p++ = I_LUI(REG_T5, A_BASE(dst));
    *p++ = I_ADDIU(REG_T5, REG_T5, A_OFFSET(dst));
    *p++ = I_ORI(REG_T6, REG_ZERO, 0);
    *p++ = I_LW(REG_K1, 0, REG_T3);
    *p++ = I_SW(REG_K1, 0, REG_T5);
    *p++ = I_ADDIU(REG_T3, REG_T3, 4);
    *p++ = I_ADDIU(REG_T5, REG_T5, 4);
    *p++ = I_BNE(REG_T3, REG_T4, -5);
    *p++ = I_ADDIU(REG_T6, REG_T6, 4);
    *p++ = I_LUI(REG_T5, A_BASE(dst));
    *p++ = I_ADDIU(REG_T5, REG_T5, A_OFFSET(dst));
    *p++ = I_CACHE(HIT_WRITE_BACK_D, 0, REG_T5);
    *p++ = I_CACHE(HIT_INVALIDATE_I, 0, REG_T5);
    *p++ = I_ADDIU(REG_T6, REG_T6, -D_CACHE_LINE_SIZE);
    *p++ = I_BGTZ(REG_T6, -4);
    *p++ = I_ADDIU(REG_T5, REG_T5, D_CACHE_LINE_SIZE);
    return p;
}

_Static_assert(PATCHER_ADDRESS == SC64SS_LDBOOT_PATCHER_RAM, "cheats.h: the libdragon stub restores the patcher here");
_Static_assert(ENGINE_TEMPORARY_ADDRESS == SC64SS_LDBOOT_ENGINE_RAM, "cheats.h: the libdragon stub restores the engine's copy here");

bool cheats_install (cic_type_t cic_type, uint32_t *cheat_list, const uint32_t *hook_blob, uint32_t hook_size, const uint32_t *boot_patches, uint32_t boot_patch_count, bool hook_borrowed, bool watch_reads, bool libdragon, uint32_t hook_staging_pi, uint32_t hook_monitor_pi, bool hook_lp_alt) {
    // SC64SS：借用模式监视器的驻地及其向量页片段：指 SDRAM 中的那些，
    // 或卡带借用布局中的那些（监视器位于卡带闪存中，其片段专门为其链接）
    uint32_t monitor_pi = hook_monitor_pi ? hook_monitor_pi : SC64SS_MONITOR_PI;
    bool cb = (hook_monitor_pi != 0) && (hook_monitor_pi != SC64SS_MONITOR_PI);
    // 备用向量页布局：仅与卡带借用监视器一起使用（其安装器的备用版本）
    bool alt = hook_lp_alt && cb && SC64SS_HOOK64_ALT_PRESENT;
    const uint32_t *lp_360 = alt ? sc64ss_lowpage64b_200 : cb ? sc64ss_lowpage64_360 : sc64ss_lowpage_360;   // 门控（在备用布局中位于 0x200）
    const uint32_t *lp_130 = alt ? sc64ss_lowpage64b_130 : cb ? sc64ss_lowpage64_130 : sc64ss_lowpage_130;
    const uint32_t *lp_1dc = alt ? sc64ss_lowpage64b_1dc : cb ? sc64ss_lowpage64_1dc : sc64ss_lowpage_1dc;   // 备用布局中的 EXIT 本身，否则为预安装检查
    const uint32_t *lp_0f0 = alt ? sc64ss_lowpage64b_0f0 : cb ? sc64ss_lowpage64_0f0 : sc64ss_lowpage_0f0;
    const uint32_t *lp_110 = alt ? sc64ss_lowpage64b_110 : cb ? sc64ss_lowpage64_110 : sc64ss_lowpage_110;
    const uint32_t *lp_3c0 = sc64ss_lowpage64b_3c0;   // 备用布局的前端
    uint32_t lp_360_words = alt ? sc64ss_lowpage64b_200_words : cb ? sc64ss_lowpage64_360_words : sc64ss_lowpage_360_words;
    uint32_t lp_130_words = alt ? sc64ss_lowpage64b_130_words : cb ? sc64ss_lowpage64_130_words : sc64ss_lowpage_130_words;
    uint32_t lp_1dc_words = alt ? sc64ss_lowpage64b_1dc_words : cb ? sc64ss_lowpage64_1dc_words : sc64ss_lowpage_1dc_words;
    uint32_t lp_0f0_words = alt ? sc64ss_lowpage64b_0f0_words : cb ? sc64ss_lowpage64_0f0_words : sc64ss_lowpage_0f0_words;
    uint32_t lp_110_words = alt ? sc64ss_lowpage64b_110_words : cb ? sc64ss_lowpage64_110_words : sc64ss_lowpage_110_words;
    uint32_t lp_3c0_words = sc64ss_lowpage64b_3c0_words;
    // SC64SS：hook 暂存副本所在位置（补丁程序通过 PIO 复制它，
    // 重装桩通过 DMA 复制）：默认为 SDRAM 区域，除非菜单另行指定（卡带直连
    // 模式将 64 MiB ROM 的 hook 暂存在卡带闪存中）。一条 lui 即可到达：64 KiB 对齐。
    uint32_t staging_pi = hook_staging_pi ? hook_staging_pi : SC64SS_HOOK_STAGING_PI_ADDRESS;
    if (staging_pi & 0xFFFF) {
        return false;
    }
    if (!cheat_list) {
        return false;
    }

    io32_t *engine_start = (io32_t *)(ENGINE_TEMPORARY_ADDRESS);
    io32_t *engine_p = engine_start;

    io32_t *patcher_start = (io32_t *)(PATCHER_ADDRESS);
    io32_t *patcher_p = patcher_start;

    // SC64SS：libdragon 的 IPL3 不是在 DMEM 中修补的；其在卡带上的第三阶段
    // 被指向该桩（boot.c），该桩像零售版 IPL3 那样以 t1 中的
    // 入口点进入此补丁程序。
    if (!libdragon && cheats_patch_ipl3(cic_type, patcher_start)) {
        return false;
    }

    io32_t *final_engine_address = cheats_get_engine_address(cheat_list);
    // SC64SS：备用布局的引擎驻地（无作弊码时：向量页中的引擎）
    uint32_t lowpage_engine = alt ? SC64SS_LOWPAGE_ALT_ENGINE_ADDRESS : SC64SS_LOWPAGE_ENGINE_ADDRESS;
    if (alt && ((uint32_t)(final_engine_address) == SC64SS_LOWPAGE_ENGINE_ADDRESS)) {
        final_engine_address = (io32_t *)(SC64SS_LOWPAGE_ALT_ENGINE_ADDRESS);
    }

    // 原始观察异常处理程序代码由 Jay Oster 'Parasyte' 编写
    // https://github.com/parasyte/alt64/blob/master/utils.c#L1024-L1054

    uint32_t ori_placeholder_instruction = I_ORI(REG_ZERO, REG_K0, A_OFFSET(RELOCATED_EXCEPTION_HANDLER_ADDRESS));
    uint32_t ori_placeholder_address = (uint32_t)(final_engine_address + 20);

#if SC64SS_DIAG_WATCHEPC
    // 最近一次 WATCH 异常的 EPC 位于 +0x1FC8（此处第二次存储需要
    // 等待 PI：上一次 PIO 写入仍在忙时进行的 PIO 写入会被丢弃）。比真实引擎
    // 多六个字：仅用于常驻布局，因为那里 0x0F0..0x117
    // 是空闲的（借用的退出桩位于那里）。
    *engine_p++ = I_MFC0(REG_K1, C0_REG_CAUSE);
    *engine_p++ = I_ANDI(REG_K1, REG_K1, CAUSE_EXC_CODE_MASK);
    *engine_p++ = I_ADDIU(REG_K1, REG_K1, -CAUSE_EXC_CODE_WATCH);
    *engine_p++ = I_BNE(REG_K1, REG_ZERO, 4);       // 不是 Watch 异常：不记录
    *engine_p++ = I_NOP();
    *engine_p++ = I_MFC0(REG_K1, C0_REG_EPC);
    *engine_p++ = I_LUI(REG_K0, 0xBFFE);
    *engine_p++ = I_SW(REG_K1, 0x1FC8, REG_K0);
    *engine_p++ = I_MFC0(REG_K0, C0_REG_CAUSE);
#else
    // 加载 cause 寄存器
    *engine_p++ = I_MFC0(REG_K0, C0_REG_CAUSE);

    // 按下复位按钮时禁用观察异常
#if SC64SS_BISECT == 9
    // 二分 9：真实重定位，并在第一次异常时解除观察点
    *engine_p++ = I_NOP();
    *engine_p++ = I_NOP();
    *engine_p++ = I_MTC0(REG_ZERO, C0_REG_WATCH_LO);
#else
    *engine_p++ = I_ANDI(REG_K1, REG_K0, CAUSE_IRQ_PRE_NMI);
    *engine_p++ = I_BNEL(REG_K1, REG_ZERO, 1);
    *engine_p++ = I_MTC0(REG_ZERO, C0_REG_WATCH_LO);
#endif
#endif

    // 检查是否发生了观察异常，如果是则继续重定位游戏异常处理程序
    *engine_p++ = I_ANDI(REG_K0, REG_K0, CAUSE_EXC_CODE_MASK);
    *engine_p++ = I_ORI(REG_K1, REG_ZERO, CAUSE_EXC_CODE_WATCH);
    *engine_p++ = I_BNE(REG_K0, REG_K1, 15); // 跳转到 'eret' 指令之后

    // 从存储指令中提取基址寄存器编号
#if SC64SS_BISECT == 5 || SC64SS_BISECT == 11 || SC64SS_BISECT == 12
    // 二分 5：观察点触发，引擎仅解除它并继续（
    // 随后占位符作为 ori $zero 运行：空操作）；与真实路径字数相同。
    // 二分 11：相同，但占位符构造为 ori t7, k0, 0x120（见下文）：
    // 重定位在没有运行时自修改的情况下发生
    *engine_p++ = I_MFC0(REG_K1, C0_REG_EPC);
    *engine_p++ = I_MTC0(REG_ZERO, C0_REG_WATCH_LO);
    for (uint32_t i = 0; i < 10; i++) {
        *engine_p++ = I_NOP();
    }
#elif SC64SS_BISECT == 10
    // 二分 10：类似 5（无重定位），但自修改存储和两个缓存
    // 操作会运行，将空操作 ori $zero 写入占位符
    *engine_p++ = I_MFC0(REG_K1, C0_REG_EPC);
    *engine_p++ = I_MTC0(REG_ZERO, C0_REG_WATCH_LO);
    *engine_p++ = I_OR(REG_K1, REG_ZERO, REG_ZERO);
    *engine_p++ = I_NOP();
    *engine_p++ = I_NOP();
    *engine_p++ = I_LUI(REG_K0, ori_placeholder_instruction >> 16);
    *engine_p++ = I_ORI(REG_K0, REG_K0, ori_placeholder_instruction);
    *engine_p++ = I_OR(REG_K0, REG_K0, REG_K1);
    *engine_p++ = I_LUI(REG_K1, A_BASE(ori_placeholder_address));
    *engine_p++ = I_SW(REG_K0, A_OFFSET(ori_placeholder_address), REG_K1);
    *engine_p++ = I_CACHE(HIT_WRITE_BACK_D, A_OFFSET(ori_placeholder_address), REG_K1);
    *engine_p++ = I_CACHE(HIT_INVALIDATE_I, A_OFFSET(ori_placeholder_address), REG_K1);
#else
    *engine_p++ = I_MFC0(REG_K1, C0_REG_EPC);
#if SC64SS_BISECT == 6 || SC64SS_BISECT == 7
    // 二分 6：基址寄存器不从 EPC 处的指令读取（Perfect Dark 中的
    // TLB 映射的 kuseg 地址），而是硬编码为 t7，即 PD 使用的寄存器；
    // 二分 7：相同，且重定位完成后观察点被解除
    *engine_p++ = I_LUI(REG_K1, 0x000F);
    *engine_p++ = (SC64SS_BISECT == 7) ? I_MTC0(REG_ZERO, C0_REG_WATCH_LO) : I_NOP();
    *engine_p++ = I_NOP();
    *engine_p++ = I_NOP();
#else
    *engine_p++ = I_LW(REG_K1, 0, REG_K1);
    *engine_p++ = I_LUI(REG_K0, 0x03E0);
    *engine_p++ = I_AND(REG_K1, REG_K0, REG_K1);
    *engine_p++ = I_SRL(REG_K1, REG_K1, 5);
#endif

    // 更新并创建最终指令，并更新其目标寄存器编号
    *engine_p++ = I_LUI(REG_K0, ori_placeholder_instruction >> 16);
    *engine_p++ = I_ORI(REG_K0, REG_K0, ori_placeholder_instruction);
    *engine_p++ = I_OR(REG_K0, REG_K0, REG_K1);

    // 将创建的指令写入占位符
    *engine_p++ = I_LUI(REG_K1, A_BASE(ori_placeholder_address));
    *engine_p++ = I_SW(REG_K0, A_OFFSET(ori_placeholder_address), REG_K1);

    // 强制写入并使指令缓存失效
    *engine_p++ = I_CACHE(HIT_WRITE_BACK_D, A_OFFSET(ori_placeholder_address), REG_K1);
    *engine_p++ = I_CACHE(HIT_INVALIDATE_I, A_OFFSET(ori_placeholder_address), REG_K1);
#endif

    // 加载地址基址并执行创建的指令
    *engine_p++ = I_LUI(REG_K0, A_BASE(RELOCATED_EXCEPTION_HANDLER_ADDRESS));
    *engine_p++ = (SC64SS_BISECT == 11 || SC64SS_BISECT == 12) ? I_ORI(REG_T7, REG_K0, A_OFFSET(RELOCATED_EXCEPTION_HANDLER_ADDRESS)) : I_NOP();

    // 从异常返回
    *engine_p++ = I_ERET();

    // SC64SS：引擎（以及存档状态 hook）需要扩展包（Expansion Pak），
    // 而为它们保持 RDRAM 活动的启动路径会让 IPL3 跳过其
    // 内存容量检测，导致 osMemSize 为 0（已实测）。检查它的游戏
    // ——所有扩展包游戏——会拒绝启动。将真实的
    // 大小写入两个位置（大多数 IPL3 为 0x318，x105 的为 0x3F0）。
    // 下方列表中的 EE 代码仍会将其覆盖为 4 MiB。
    *patcher_p++ = I_LUI(REG_K0, 0xA000);
    *patcher_p++ = I_LUI(REG_K1, 0x0080);
    *patcher_p++ = I_SW(REG_K1, 0x318, REG_K0);
    *patcher_p++ = I_SW(REG_K1, 0x3F0, REG_K0);

    cheat_entry_t cheat;

    while (cheats_get_next(&cheat_list, &cheat)) {
        cheat_t *c = &cheat.main;

        switch (c->type) {
            case SPECIAL_WRITE_BYTE_ON_BOOT:
            case SPECIAL_WRITE_SHORT_ON_BOOT: {
                *patcher_p++ = I_LUI(REG_K0, A_BASE(c->address));
                *patcher_p++ = I_ORI(REG_K1, REG_ZERO, c->value);
                *patcher_p++ = IS_WIDTH_16(c->type) ? I_SH(REG_K1, A_OFFSET(c->address), REG_K0)
                                                    : I_SB(REG_K1, A_OFFSET(c->address), REG_K0);
                break;
            }
            case SPECIAL_CLEAR_MEMORY: {
                *patcher_p++ = I_LUI(REG_K0, 0xA000);
                *patcher_p++ = I_ORI(REG_K1, REG_K0, (0x300 - 0x200) - 4);
                *patcher_p++ = I_SW(REG_ZERO, 0x0200, REG_K0);
                *patcher_p++ = I_BNE(REG_K0, REG_K1, -2); // 可能是 BNEL
                *patcher_p++ = I_ADDIU(REG_K0, REG_K0, 4);
                break;
            }
            // 不适用
            case SPECIAL_SECONDARY_EXCEPTION_HANDLER:
            // 使用 N64FlashcartMenu 的启动方法时不需要
            case SPECIAL_SET_ENTRYPOINT_ADDR:
            // 已处理
            case SPECIAL_SET_STORE_LOCATION: {
                // 不做任何操作
                break;
            }
            case SPECIAL_DISABLE_EXPANSION_PAK: {
                *patcher_p++ = I_LUI(REG_K0, 0xA000);
                *patcher_p++ = I_LUI(REG_K1, 0x0040);
                *patcher_p++ = I_SW(REG_K1, 0x318, REG_K0);
                *patcher_p++ = I_SW(REG_K1, 0x3F0, REG_K0);
                break;
            }
            default: {
                if (IS_TYPE_REPEATER(c->type)) {
                    if ((!IS_TYPE_WRITE(cheat.sub.type)) || IS_CONDITION_GS_BUTTON(cheat.sub.type)) {
                        continue;
                    }

                    int count = ((c->address >> 8) & 0xFF);
                    int step = (c->address & 0xFF);
                    int16_t increment = (int16_t)(c->value);

                    c = &cheat.sub;

                    for (int i = 0; i < count; i++) {
                        *engine_p++ = I_LUI(REG_K0, A_BASE(c->address));
                        *engine_p++ = I_ORI(REG_K1, REG_ZERO, c->value);
                        *engine_p++ = IS_WIDTH_16(c->type) ? I_SH(REG_K1, A_OFFSET(c->address), REG_K0)
                                                        : I_SB(REG_K1, A_OFFSET(c->address), REG_K0);

                        c->address += step;
                        c->value += increment;
                    }

                    continue;
                }

                if (IS_TYPE_CONDITIONAL(c->type)) {
                    if ((!IS_TYPE_WRITE(cheat.sub.type)) || IS_CONDITION_GS_BUTTON(cheat.sub.type)) {
                        continue;
                    }

                    *engine_p++ = I_LUI(REG_K0, A_BASE(c->address));
                    *engine_p++ = IS_WIDTH_16(c->type) ? I_LHU(REG_K0, A_OFFSET(c->address), REG_K0)
                                                    : I_LBU(REG_K0, A_OFFSET(c->address), REG_K0);
                    *engine_p++ = I_ORI(REG_K1, REG_ZERO, c->value & (IS_WIDTH_16(c->type) ? 0xFFFF : 0xFF));
                    *engine_p++ = IS_CONDITION_NOT_EQUAL(c->type) ? I_BEQ(REG_K0, REG_K1, 3) : I_BNE(REG_K0, REG_K1, 3);

                    c = &cheat.sub;
                }

                if (IS_TYPE_WRITE(c->type)) {
                    if (IS_CONDITION_GS_BUTTON(c->type)) {
                        continue;
                    }

                    *engine_p++ = I_LUI(REG_K0, A_BASE(c->address));
                    *engine_p++ = I_ORI(REG_K1, REG_ZERO, c->value);
                    *engine_p++ = IS_WIDTH_16(c->type) ? I_SH(REG_K1, A_OFFSET(c->address), REG_K0)
                                                    : I_SB(REG_K1, A_OFFSET(c->address), REG_K0);

                    continue;
                }
            }
        }
    }

    // SC64SS：将 USB hook blob 放到其链接基址，并让
    // 引擎尾部经由它走；hook 自身以 j 0x80000120 结束。
    uint32_t hook_address = 0;
    if (!hook_borrowed && (hook_blob != NULL) && (hook_size > 0) && (hook_size <= SC64SS_HOOK_STAGING_LEN)) {
        hook_address = 0x807D0000;
        io32_t *hook_dst = (io32_t *) (hook_address);
        uint32_t hook_words = ((hook_size + 3) / 4);
        for (uint32_t i = 0; i < hook_words; i++) {
            hook_dst[i] = hook_blob[i];
        }
        cheats_update_cache(hook_dst, hook_dst + hook_words);
        // SC64SS 诊断：将 0x807FFFF0 处的 RDRAM 诊断字清零：
        //   +4 引擎跟踪通过计数器，+8 hook 入口计数器，+C hook 阶段
        io32_t *diag_flags = (io32_t *) (0x807FFFF0);
        diag_flags[0] = 0;
        diag_flags[1] = 0;
        diag_flags[2] = 0;
        diag_flags[3] = 0;
        cheats_update_cache(diag_flags, diag_flags + 4);
    }


    // 注意：先求值目标；原有的 I_J 宏过去会将其
    // 参数不加括号地展开，因此其中包含的 ?: 表达式会被错误移位
    // （会生成 j 0x81F40000 而不是 j 0x807D0000）。
    uint32_t lowpage = hook_address && ((uint32_t)(final_engine_address) == lowpage_engine);
    // SC64SS 借用模式：无常驻 hook；引擎尾部运行借用门控
    // 位于重装桩地址处，其他片段则前往其向量页
    // 驻地，而 hook 留在暂存副本中等待卡带监视器拉入。
    uint32_t borrow = hook_borrowed && (hook_blob != NULL) && ((uint32_t)(final_engine_address) == lowpage_engine);
    uint32_t tail_target = (borrow && (SC64SS_BISECT == 1 || SC64SS_BISECT == 2 || SC64SS_BISECT == 12)) ? RELOCATED_EXCEPTION_HANDLER_ADDRESS
                         : (lowpage || borrow) ? SC64SS_REINSTALL_STUB_ADDRESS
                         : (hook_address ? hook_address : RELOCATED_EXCEPTION_HANDLER_ADDRESS);
    if (alt && borrow) {
        // 备用布局：尾部永久落入 0x3C0 的前端（当门控在 0x200 时它运行门控，
        // 不在时则运行卡带安装器）
        *engine_p++ = I_J(SC64SS_LOWPAGE_ALT_FRONT_ADDRESS);
        *engine_p++ = I_NOP();
    } else if (borrow && (tail_target == SC64SS_REINSTALL_STUB_ADDRESS)) {
        // 借用模式：通过预安装检查进入安装器（k0 = 监视器 kseg1 基址的
        // lui，检查会加上低半部分）；安装器运行后变为 j 0x360 / nop
        // 安装器已运行一次
        *engine_p++ = I_J(SC64SS_LOWPAGE_1DC_ADDRESS);
        *engine_p++ = I_LUI(REG_K0, ((0xA0000000UL | monitor_pi) >> 16));
    } else {
        *engine_p++ = I_J(tail_target);
        *engine_p++ = I_NOP();
    }
    io32_t *engine_end = engine_p;

    io32_t *borrow_130 = (io32_t *)(ENGINE_TEMPORARY_ADDRESS + 0x800);
    io32_t *borrow_1dc = (io32_t *)(ENGINE_TEMPORARY_ADDRESS + 0x900);
    io32_t *borrow_0f0 = (io32_t *)(ENGINE_TEMPORARY_ADDRESS + 0xB00);
    io32_t *borrow_110 = (io32_t *)(ENGINE_TEMPORARY_ADDRESS + 0xC00);
    io32_t *borrow_200 = (io32_t *)(ENGINE_TEMPORARY_ADDRESS + 0xD00);   // 备用布局的门控（0x200）和前端（0x3C0）
    io32_t *borrow_3c0 = (io32_t *)(ENGINE_TEMPORARY_ADDRESS + 0xE00);
    if (borrow && (SC64SS_BISECT != 1)) {
        if (alt) {
            // 备用布局：门控和前端通过下面的补丁程序副本写入，就像
            // 其他片段一样（引擎之后没有任何内容：不复制桩副本）
            for (uint32_t i = 0; i < lp_360_words; i++) {
                borrow_200[i] = lp_360[i];
            }
            for (uint32_t i = 0; i < lp_3c0_words; i++) {
                borrow_3c0[i] = lp_3c0[i];
            }
            cheats_update_cache(borrow_200, borrow_200 + lp_360_words);
            cheats_update_cache(borrow_3c0, borrow_3c0 + lp_3c0_words);
        } else {
        // 门控 + DMA 原语：恰好是 0x360 处重装桩的 36 个字
        for (uint32_t i = 0; i < lp_360_words; i++) {
            *engine_p++ = lp_360[i];
        }
        while ((engine_p - engine_end) < 36) {
            *engine_p++ = I_NOP();
        }
        }
        // 其他片段在引擎临时副本上方等待补丁程序处理
        for (uint32_t i = 0; i < lp_130_words; i++) {
            borrow_130[i] = lp_130[i];
        }
        for (uint32_t i = 0; i < lp_1dc_words; i++) {
            borrow_1dc[i] = lp_1dc[i];
        }
        for (uint32_t i = 0; i < lp_0f0_words; i++) {
            borrow_0f0[i] = lp_0f0[i];
        }
        for (uint32_t i = 0; i < lp_110_words; i++) {
            borrow_110[i] = lp_110[i];
        }
        cheats_update_cache(borrow_130, borrow_130 + sc64ss_lowpage_130_words);
        cheats_update_cache(borrow_1dc, borrow_1dc + sc64ss_lowpage_1dc_words);
        cheats_update_cache(borrow_0f0, borrow_0f0 + sc64ss_lowpage_0f0_words);
        cheats_update_cache(borrow_110, borrow_110 + sc64ss_lowpage_110_words);
    } else if (lowpage) {
        // SC64SS 重装桩（34 个字，仅使用 k0/k1，在引擎之后的每次异常时
        // 运行）：hook 存在 -> 跳转到它；PI 传输忙碌或
        // 有 PI 中断挂起 -> 本次不干扰游戏；否则
        // 刷新每个缓存行（清扫产生的脏零行不得落回
        // 新副本上），通过 DMA 将暂存 blob 传回，清除该 DMA 引发的
        // 中断，然后进入 hook。
        uint32_t magic = hook_blob[0];
        uint32_t dma_len = ((hook_size + 15u) & ~15u) - 1u;
        *engine_p++ = I_LUI(REG_K0, A_BASE(hook_address));                 //  0
        *engine_p++ = I_LW(REG_K0, A_OFFSET(hook_address), REG_K0);        //  1
        *engine_p++ = I_LUI(REG_K1, magic >> 16);                          //  2
        *engine_p++ = I_ORI(REG_K1, REG_K1, magic & 0xFFFF);               //  3
        *engine_p++ = I_BEQ(REG_K0, REG_K1, 25);                           //  4 -> HOOK (30)
        *engine_p++ = I_LUI(REG_K0, 0xA460);                               //  5（延迟槽）
        *engine_p++ = I_LW(REG_K1, 0x0010, REG_K0);                        //  6 PI_STATUS
        *engine_p++ = I_ANDI(REG_K1, REG_K1, 0x000B);                      //  7 dma/io 忙碌 | 中断
        *engine_p++ = I_BNE(REG_K1, REG_ZERO, 23);                         //  8 -> GAME (32)
        *engine_p++ = I_LUI(REG_K0, 0x8000);                               //  9（延迟槽）
        *engine_p++ = I_ORI(REG_K1, REG_K0, 0x4000);                       // 10 结束：16 KiB 的索引操作
        *engine_p++ = I_CACHE(0x01, 0, REG_K0);                            // 11 L1: Index_Writeback_Invalidate_D
        *engine_p++ = I_CACHE(0x00, 0, REG_K0);                            // 12     Index_Invalidate_I
        *engine_p++ = I_ADDIU(REG_K0, REG_K0, 16);                         // 13
        *engine_p++ = I_BNE(REG_K0, REG_K1, -4);                           // 14 -> L1
        *engine_p++ = I_NOP();                                             // 15
        *engine_p++ = I_LUI(REG_K0, 0xA460);                               // 16
        *engine_p++ = I_LUI(REG_K1, (hook_address & 0x1FFFFFFF) >> 16);    // 17
        *engine_p++ = I_SW(REG_K1, 0x0000, REG_K0);                        // 18 PI_DRAM_ADDR
        *engine_p++ = I_LUI(REG_K1, staging_pi >> 16);                     // 19（暂存副本：SDRAM 或闪存窗口）
        *engine_p++ = I_SW(REG_K1, 0x0004, REG_K0);                        // 20 PI_CART_ADDR
        *engine_p++ = I_LUI(REG_K1, dma_len >> 16);                        // 21（blob 可能超过 64 KiB）
        *engine_p++ = I_ORI(REG_K1, REG_K1, dma_len & 0xFFFF);             // 22
        *engine_p++ = I_SW(REG_K1, 0x000C, REG_K0);                        // 22 PI_WR_LEN：卡带 -> RDRAM
        *engine_p++ = I_LW(REG_K1, 0x0010, REG_K0);                        // 23 L2: PI_STATUS
        *engine_p++ = I_ANDI(REG_K1, REG_K1, 0x0001);                      // 24
        *engine_p++ = I_BNE(REG_K1, REG_ZERO, -3);                         // 25 -> L2
        *engine_p++ = I_NOP();                                             // 26
        *engine_p++ = I_ORI(REG_K1, REG_ZERO, 0x0002);                     // 27
        *engine_p++ = I_SW(REG_K1, 0x0010, REG_K0);                        // 28 清除我们的 PI 中断
        *engine_p++ = I_J(hook_address);                                   // 29 HOOK
        *engine_p++ = I_NOP();                                             // 30
        *engine_p++ = I_J(RELOCATED_EXCEPTION_HANDLER_ADDRESS);            // 31 GAME
        *engine_p++ = I_NOP();                                             // 32
    }

    uint32_t j_engine_from_handler = I_J((uint32_t)(final_engine_address));

    if (SC64SS_BISECT != 3) {   // 二分 3：无引擎、无向量补丁、无观察点
    // 将引擎复制到最终位置
    *patcher_p++ = I_LUI(REG_T3, A_BASE((uint32_t)(engine_start)));
    *patcher_p++ = I_ADDIU(REG_T3, REG_T3, A_OFFSET((uint32_t)(engine_start)));

    *patcher_p++ = I_LUI(REG_T4, A_BASE((uint32_t)(engine_end)));
    *patcher_p++ = I_ADDIU(REG_T4, REG_T4, A_OFFSET((uint32_t)(engine_end)));

    *patcher_p++ = I_LUI(REG_T5, A_BASE((uint32_t)(final_engine_address)));
    *patcher_p++ = I_ADDIU(REG_T5, REG_T5, A_OFFSET((uint32_t)(final_engine_address)));

    *patcher_p++ = I_ORI(REG_T6, REG_ZERO, 0);

    *patcher_p++ = I_LW(REG_K1, 0, REG_T3);
    *patcher_p++ = I_SW(REG_K1, 0, REG_T5);
    *patcher_p++ = I_ADDIU(REG_T3, REG_T3, 4);
    *patcher_p++ = I_ADDIU(REG_T5, REG_T5, 4);
    *patcher_p++ = I_BNE(REG_T3, REG_T4, -5);
    *patcher_p++ = I_ADDIU(REG_T6, REG_T6, 4);

    // 强制写入并使指令缓存失效
    *patcher_p++ = I_LUI(REG_T5, A_BASE((uint32_t)(final_engine_address)));
    *patcher_p++ = I_ADDIU(REG_T5, REG_T5, A_OFFSET((uint32_t)(final_engine_address)));

    *patcher_p++ = I_CACHE(HIT_WRITE_BACK_D, 0, REG_T5);
    *patcher_p++ = I_CACHE(HIT_INVALIDATE_I, 0, REG_T5);
    *patcher_p++ = I_ADDIU(REG_T6, REG_T6, -D_CACHE_LINE_SIZE);
    *patcher_p++ = I_BGTZ(REG_T6, -4);
    *patcher_p++ = I_ADDIU(REG_T5, REG_T5, D_CACHE_LINE_SIZE);

    if ((lowpage || borrow) && (engine_p != engine_end)) {
        // SC64SS：将重装桩或借用门控（引擎之后的临时副本）复制到其驻地
        // （下面的循环至少复制一个字：在未追加任何内容时，没有门控的二分调试中，
        // 它会破坏桩地址处的第一个字，当其驻地为 0x360 时就是引擎的字）
        *patcher_p++ = I_LUI(REG_T3, A_BASE((uint32_t)(engine_end)));
        *patcher_p++ = I_ADDIU(REG_T3, REG_T3, A_OFFSET((uint32_t)(engine_end)));
        *patcher_p++ = I_LUI(REG_T4, A_BASE((uint32_t)(engine_p)));
        *patcher_p++ = I_ADDIU(REG_T4, REG_T4, A_OFFSET((uint32_t)(engine_p)));
        *patcher_p++ = I_LUI(REG_T5, A_BASE(SC64SS_REINSTALL_STUB_ADDRESS));
        *patcher_p++ = I_ADDIU(REG_T5, REG_T5, A_OFFSET(SC64SS_REINSTALL_STUB_ADDRESS));
        *patcher_p++ = I_ORI(REG_T6, REG_ZERO, 0);
        *patcher_p++ = I_LW(REG_K1, 0, REG_T3);
        *patcher_p++ = I_SW(REG_K1, 0, REG_T5);
        *patcher_p++ = I_ADDIU(REG_T3, REG_T3, 4);
        *patcher_p++ = I_ADDIU(REG_T5, REG_T5, 4);
        *patcher_p++ = I_BNE(REG_T3, REG_T4, -5);
        *patcher_p++ = I_ADDIU(REG_T6, REG_T6, 4);
        *patcher_p++ = I_LUI(REG_T5, A_BASE(SC64SS_REINSTALL_STUB_ADDRESS));
        *patcher_p++ = I_ADDIU(REG_T5, REG_T5, A_OFFSET(SC64SS_REINSTALL_STUB_ADDRESS));
        *patcher_p++ = I_CACHE(HIT_WRITE_BACK_D, 0, REG_T5);
        *patcher_p++ = I_CACHE(HIT_INVALIDATE_I, 0, REG_T5);
        *patcher_p++ = I_ADDIU(REG_T6, REG_T6, -D_CACHE_LINE_SIZE);
        *patcher_p++ = I_BGTZ(REG_T6, -4);
        *patcher_p++ = I_ADDIU(REG_T5, REG_T5, D_CACHE_LINE_SIZE);
    }
    if (borrow && (SC64SS_BISECT != 1)) {
        // SC64SS 借用模式：辅助程序、预安装检查和 eret 退出
        // 桩就位（EXIT 本身随卡带安装器一起提供：门控安装后位于
        // 0x1DC），监视器的数据字（0x190..0x1D8）和 pak 桩的延迟
        // 标志（0x3F4）清零
        patcher_p = cheats_emit_copy(patcher_p, (uint32_t)(borrow_130), SC64SS_LOWPAGE_130_ADDRESS, lp_130_words);
        patcher_p = cheats_emit_copy(patcher_p, (uint32_t)(borrow_1dc), SC64SS_LOWPAGE_1DC_ADDRESS, lp_1dc_words);
        patcher_p = cheats_emit_copy(patcher_p, (uint32_t)(borrow_0f0), SC64SS_LOWPAGE_0F0_ADDRESS, lp_0f0_words);
        patcher_p = cheats_emit_copy(patcher_p, (uint32_t)(borrow_110), SC64SS_LOWPAGE_110_ADDRESS, lp_110_words);
        if (alt) {
            // 备用布局：门控位于 0x200，前端位于 0x3C0（引擎尾部会落到那里）
            patcher_p = cheats_emit_copy(patcher_p, (uint32_t)(borrow_200), SC64SS_LOWPAGE_ALT_GATE_ADDRESS, lp_360_words);
            patcher_p = cheats_emit_copy(patcher_p, (uint32_t)(borrow_3c0), SC64SS_LOWPAGE_ALT_FRONT_ADDRESS, lp_3c0_words);
        }
        *patcher_p++ = I_LUI(REG_K0, 0x8000);
        for (uint32_t i = 0; i < 18; i++) {
            *patcher_p++ = I_SW(REG_ZERO, 0x190 + 4 * i, REG_K0);
        }
        *patcher_p++ = I_SW(REG_ZERO, 0x3F4, REG_K0);
    }

    if (libdragon) {
        // SC64SS：libdragon 游戏的异常向量随其 ELF 通过 DMA 到达，早于
        // 此处运行，因此下面的观察点永远看不到它本应重定向的存储。现在
        // 将游戏的向量（指向其处理程序的 `j` 以及延迟槽）移动到重定位后的
        // 地址；然后引擎的跳转就会像其他任何游戏一样经由该向量。
        *patcher_p++ = I_LUI(REG_K0, 0xA000);
        *patcher_p++ = I_LW(REG_K1, A_OFFSET(EXCEPTION_HANDLER_ADDRESS), REG_K0);
        *patcher_p++ = I_SW(REG_K1, A_OFFSET(RELOCATED_EXCEPTION_HANDLER_ADDRESS), REG_K0);
        *patcher_p++ = I_LW(REG_K1, A_OFFSET(EXCEPTION_HANDLER_ADDRESS) + 4, REG_K0);
        *patcher_p++ = I_SW(REG_K1, A_OFFSET(RELOCATED_EXCEPTION_HANDLER_ADDRESS) + 4, REG_K0);
        *patcher_p++ = I_LUI(REG_K0, A_BASE(RELOCATED_EXCEPTION_HANDLER_ADDRESS));
        *patcher_p++ = I_CACHE(HIT_INVALIDATE_I, A_OFFSET(RELOCATED_EXCEPTION_HANDLER_ADDRESS), REG_K0);
    }

    // 将跳转指令写入异常处理程序
    *patcher_p++ = I_LUI(REG_K0, A_BASE(EXCEPTION_HANDLER_ADDRESS));
    *patcher_p++ = I_ADDIU(REG_K0, REG_K0, A_OFFSET(EXCEPTION_HANDLER_ADDRESS));

    *patcher_p++ = I_LUI(REG_K1, j_engine_from_handler >> 16);
    *patcher_p++ = I_ORI(REG_K1, REG_K1, j_engine_from_handler);
    *patcher_p++ = I_SW(REG_K1, 0, REG_K0);
    *patcher_p++ = I_SW(REG_ZERO, 4, REG_K0);

    *patcher_p++ = I_CACHE(HIT_WRITE_BACK_D, 0, REG_K0);
    *patcher_p++ = I_CACHE(HIT_INVALIDATE_I, 0, REG_K0);

    // 在地址 0x80000180 上设置观察异常
    // SC64SS：也观察对向量的读取。Indiana Jones and the Infernal
    // Machine 在安装自己的处理程序之前会复制 0x180 处的四个字，
    // 并从那里链接到该副本；如果向量中是引擎的跳转，
    // 该副本会直接链回引擎，每次中断都会循环
    // 门控 -> 游戏前端 -> 门控，未被应答（黑屏）。下面的
    // 观察处理程序将加载视为存储：基址寄存器变为
    // 0x80000120，因此游戏复制的是它自己写在那里的字。
    // 并非适用于所有游戏：Banjo-Kazooie 在启动时以某种形式读取向量，
    // 重定向会破坏它（两种布局下都会在第一次中断前黑屏；
    // 在读取观察出现之前它就能启动），因此菜单对其列表中的游戏
    // 传入 watch_reads = false，对于 ROM ini 中 watch_reads=0 的
    // 情况也是如此：观察点仅覆盖写入，与首个版本相同。
    // SC64SS：不适用于 libdragon 游戏。其向量随 ELF 到达且从不
    // 被改写，因此观察点无物可捕，而从异常内部访问向量字
    // （被 CPU 延迟到游戏恢复时）会导致上面的重定位
    // 改为改写游戏下一条指令的寄存器：
    // 每次都会在从 enable_interrupts 返回时报告一个 Watch 异常。
    if ((SC64SS_BISECT != 4) && !libdragon) {   // 二分 4：无观察点（游戏自身的向量写入直接通过）
    *patcher_p++ = I_ORI(REG_K1, REG_ZERO, EXCEPTION_HANDLER_ADDRESS | WATCHLO_W | ((SC64SS_WATCH_READS && watch_reads) ? WATCHLO_R : 0));
    *patcher_p++ = I_MTC0(REG_K1, C0_REG_WATCH_LO);
    *patcher_p++ = I_MTC0(REG_ZERO, C0_REG_WATCH_HI);
    }
    }   // 二分 3

    // SC64SS：解锁卡带，留下线索，然后从其位于卡带 SDRAM 的暂存副本
    // （PI SC64SS_HOOK_STAGING_PI）安装 hook，并使用显式的缓存
    // 刷新——在 IPL3 之后，与引擎完全一样。在此处 IPL3 之前
    // 进行的有缓存 CPU 存储无法可靠地到达 RDRAM。
    #define DIAG_PI_WAIT() do { \
        *patcher_p++ = I_LUI(REG_T5, 0xA460); \
        *patcher_p++ = I_LW(REG_T5, 0x0010, REG_T5); \
        *patcher_p++ = I_ANDI(REG_T5, REG_T5, 0x0003); \
        *patcher_p++ = I_BNE(REG_T5, REG_ZERO, -4); \
        *patcher_p++ = I_NOP(); \
    } while (0)
    *patcher_p++ = I_LUI(REG_T3, 0xBFFF);
    DIAG_PI_WAIT();
    *patcher_p++ = I_SW(REG_ZERO, 0x0010, REG_T3);
    *patcher_p++ = I_LUI(REG_T4, 0x5F55);
    *patcher_p++ = I_ORI(REG_T4, REG_T4, 0x4E4C);
    DIAG_PI_WAIT();
    *patcher_p++ = I_SW(REG_T4, 0x0010, REG_T3);
    *patcher_p++ = I_LUI(REG_T4, 0x4F43);
    *patcher_p++ = I_ORI(REG_T4, REG_T4, 0x4B5F);
    DIAG_PI_WAIT();
    *patcher_p++ = I_SW(REG_T4, 0x0010, REG_T3);
    // PI 规则（硬件实测）：当卡带 PIO 写入仍在进行时发起的
    // 卡带 PIO 读取会返回写入的数据（总线锁存），
    // 并设置 PI_STATUS.error。下面的复制循环必须等到
    // KEY 写入完成后才能开始：等待约 8.5 微秒稳定，然后等待 PI 空闲。
    *patcher_p++ = I_MFC0(REG_T5, C0_REG_COUNT);
    *patcher_p++ = I_MFC0(REG_T4, C0_REG_COUNT);
    *patcher_p++ = I_SUBU(REG_T4, REG_T4, REG_T5);
    *patcher_p++ = I_SLTIU(REG_T4, REG_T4, 400);
    *patcher_p++ = I_BNE(REG_T4, REG_ZERO, -4);
    *patcher_p++ = I_NOP();
    DIAG_PI_WAIT();
    // SC64SS：来自菜单的启动补丁（本会解除引擎观察点的 WatchLo 写入）：
    // 在 IPL3 加载游戏之后进行非缓存字存储，
    // 并对该缓存行执行 I-cache 失效，以免运行过期副本。
    for (uint32_t i = 0; (boot_patches != NULL) && (i < boot_patch_count); i++) {
        uint32_t addr = boot_patches[2 * i] | 0x80000000u;
        uint32_t val = boot_patches[2 * i + 1];
        *patcher_p++ = I_LUI(REG_K0, A_BASE(addr | 0x20000000u));
        *patcher_p++ = I_LUI(REG_K1, val >> 16);
        *patcher_p++ = I_ORI(REG_K1, REG_K1, val & 0xFFFFu);
        *patcher_p++ = I_SW(REG_K1, A_OFFSET(addr), REG_K0);
        *patcher_p++ = I_LUI(REG_K0, A_BASE(addr));
        *patcher_p++ = I_CACHE(HIT_INVALIDATE_I, A_OFFSET(addr), REG_K0);
    }
    if (hook_address) {
        // 复制：卡带 SDRAM（PIO 读取，同步）-> RDRAM（缓存存储）
        *patcher_p++ = I_LUI(REG_T3, (0xA0000000 | staging_pi) >> 16);   // 暂存副本的 KSEG1 视图（SDRAM 或闪存窗口）
        *patcher_p++ = I_LUI(REG_T5, 0x807D);
        *patcher_p++ = I_LUI(REG_T4, ((hook_size + 3) & ~3u) >> 16);
        *patcher_p++ = I_ORI(REG_T4, REG_T4, ((hook_size + 3) & ~3u) & 0xFFFF);
        *patcher_p++ = I_LW(REG_K1, 0, REG_T3);
        *patcher_p++ = I_SW(REG_K1, 0, REG_T5);
        *patcher_p++ = I_ADDIU(REG_T3, REG_T3, 4);
        *patcher_p++ = I_ADDIU(REG_T5, REG_T5, 4);
        *patcher_p++ = I_ADDIU(REG_T4, REG_T4, -4);
        *patcher_p++ = I_BGTZ(REG_T4, -6);
        *patcher_p++ = I_NOP();
        // 刷新：在 hook 上回写 D-cache 并使 I-cache 失效
        *patcher_p++ = I_LUI(REG_T5, 0x807D);
        *patcher_p++ = I_LUI(REG_T6, ((hook_size + 15) & ~15u) >> 16);
        *patcher_p++ = I_ORI(REG_T6, REG_T6, ((hook_size + 15) & ~15u) & 0xFFFF);
        *patcher_p++ = I_CACHE(HIT_WRITE_BACK_D, 0, REG_T5);
        *patcher_p++ = I_CACHE(HIT_INVALIDATE_I, 0, REG_T5);
        *patcher_p++ = I_ADDIU(REG_T6, REG_T6, -D_CACHE_LINE_SIZE);
        *patcher_p++ = I_BGTZ(REG_T6, -4);
        *patcher_p++ = I_ADDIU(REG_T5, REG_T5, D_CACHE_LINE_SIZE);
    }
    DIAG_PI_WAIT();
    #undef DIAG_PI_WAIT

    if (libdragon && !hook_borrowed) {
        // SC64SS：libdragon 游戏从 DMEM 中的引导标志获取内存大小（
        // 零售版游戏读取 0x318 处的字），并将其栈放在其顶部。当
        // hook 常驻于此时，游戏少 256 KiB，其栈也随之向下移动：
        // 按 libdragon 自身的检测，它仍然是扩展包。
        *patcher_p++ = I_LUI(REG_K0, 0xA400);
        *patcher_p++ = I_LW(REG_K1, 0x0000, REG_K0);
        *patcher_p++ = I_LUI(REG_T3, 0x0004);
        *patcher_p++ = I_SUBU(REG_K1, REG_K1, REG_T3);
        *patcher_p++ = I_SW(REG_K1, 0x0000, REG_K0);
        // 栈指针也随之调整：加载程序在此桩接管前一条指令处
        // 将其设为完整大小内存的顶部，入口代码保持该值（位于那里的栈
        // 位于 hook 的驻地内且在保存的映像之外：一次加载放回了
        // 指向状态从未包含的栈的寄存器，调用深度逐帧变化的游戏
        // 在第一次加载时就崩溃了）
        *patcher_p++ = I_SUBU(REG_SP, REG_SP, REG_T3);
    }

    // 跳回游戏代码
    *patcher_p++ = I_JR(REG_T1);
    *patcher_p++ = I_NOP();

    cheats_update_cache(engine_start, engine_p);
    cheats_update_cache(patcher_start, patcher_p);

    return true;
}

// SC64SS：libdragon ROM 第三引导阶段跳转到的桩，位于卡带上（cheats.h）。
// 它从卡带运行，因此只读取卡带：补丁程序的 4 KiB 和引擎的
// 临时副本通过非缓存存储回到其 RAM 地址（引导代码
// 已清空两个缓存），随后入口点移到 t1，补丁程序像零售版
// IPL3 之后那样运行。
uint32_t cheats_libdragon_stub (uint32_t *out) {
    uint32_t n = 0;
    const uint32_t regions[2][2] = {
        { 0xB0000000UL | (SC64SS_LDBOOT_PI + SC64SS_LDBOOT_PATCHER_OFF), 0xA0000000UL | (PATCHER_ADDRESS & 0x1FFFFFFFUL) },
        { 0xB0000000UL | (SC64SS_LDBOOT_PI + SC64SS_LDBOOT_ENGINE_OFF), 0xA0000000UL | (ENGINE_TEMPORARY_ADDRESS & 0x1FFFFFFFUL) },
    };
    for (int r = 0; r < 2; r++) {
        out[n++] = I_LUI(REG_T3, regions[r][0] >> 16);
        out[n++] = I_ORI(REG_T3, REG_T3, regions[r][0] & 0xFFFF);
        out[n++] = I_LUI(REG_T5, regions[r][1] >> 16);
        out[n++] = I_ORI(REG_T5, REG_T5, regions[r][1] & 0xFFFF);
        out[n++] = I_ORI(REG_T4, REG_ZERO, SC64SS_LDBOOT_REGION_WORDS);
        out[n++] = I_LW(REG_K1, 0, REG_T3);
        out[n++] = I_SW(REG_K1, 0, REG_T5);
        out[n++] = I_ADDIU(REG_T3, REG_T3, 4);
        out[n++] = I_ADDIU(REG_T5, REG_T5, 4);
        out[n++] = I_ADDIU(REG_T4, REG_T4, -1);
        out[n++] = I_BGTZ(REG_T4, -6);
        out[n++] = I_NOP();
    }
    out[n++] = I_OR(REG_T1, REG_A0, REG_ZERO);
    out[n++] = I_LUI(REG_K0, A_BASE(PATCHER_ADDRESS));
    out[n++] = I_ADDIU(REG_K0, REG_K0, A_OFFSET(PATCHER_ADDRESS));
    out[n++] = I_JR(REG_K0);
    out[n++] = I_NOP();
    return n;
}
