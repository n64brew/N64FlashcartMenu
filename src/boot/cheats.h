/**
 * @file cheats.h
 * @brief 金手指安装函数声明。
 * @ingroup boot
 */

#ifndef CHEATS_H__
#define CHEATS_H__

#include <stdint.h>
#include "cic.h"

/**
 * @brief 根据 CIC 类型安装金手指。
 *
 * 根据指定 CIC 类型安装金手指列表中的代码。
 *
 * @param cic_type 使用的 CIC（防拷贝芯片）类型。
 * @param cheat_list 待安装金手指数组指针。
 * @return 安装成功时返回 true，否则返回 false。
 */
bool cheats_install(cic_type_t cic_type, uint32_t *cheat_list, const uint32_t *hook_blob, uint32_t hook_size, const uint32_t *boot_patches, uint32_t boot_patch_count, bool hook_borrowed, bool watch_reads, bool libdragon, uint32_t hook_staging_pi, uint32_t hook_monitor_pi, bool hook_lp_alt);

// SC64SS：由 libdragon IPL3 启动的 ROM（每个 libdragon ROM 都包含一份开源启动代码）。它会清空全部 RAM，
// 并在移交控制权前加载游戏 ELF，因此菜单暂存在 RAM 中的内容都会丢失。改为将第三阶段的移交点（从卡带运行）
// 指向卡带上的存根；存根先将修补器和引擎临时副本复制回 RAM，再像零售版 IPL3 一样使用 t1 中的入口地址进入修补器。
// 卡带区域位于 hook 暂存区之后：
//   +0x0000 存根（只读代码：从卡带运行的代码若通过 PIO 写入，会破坏下一条指令的取指）
//   +0x1000 修补器的 4 KiB 副本（RAM 地址 SC64SS_LDBOOT_PATCHER_RAM）
//   +0x2000 引擎临时副本和向量页片段（RAM 地址 SC64SS_LDBOOT_ENGINE_RAM）
#define SC64SS_LDBOOT_PI            (0x13FA0000UL)
#define SC64SS_LDBOOT_PATCHER_OFF   (0x1000UL)
#define SC64SS_LDBOOT_ENGINE_OFF    (0x2000UL)
#define SC64SS_LDBOOT_REGION_WORDS  (1024UL)
#define SC64SS_LDBOOT_PATCHER_RAM   (0x80700000UL)
#define SC64SS_LDBOOT_ENGINE_RAM    (0x80710000UL)

// 将存根指令写入 `out`（32 个字足够）；返回实际字数。
uint32_t cheats_libdragon_stub(uint32_t *out);

#endif // CHEATS_H__
