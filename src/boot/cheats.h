/**
 * @file cheats.h
 * @brief 作弊码安装函数的头文件。
 * @ingroup boot
 */

#ifndef CHEATS_H__
#define CHEATS_H__

#include <stdint.h>
#include "cic.h"

/**
 * @brief 根据 CIC 类型安装作弊码。
 *
 * 此函数根据指定的 CIC 类型安装作弊码列表中
 * 提供的作弊码。
 *
 * @param cic_type 使用的 CIC（复制保护芯片）类型。
 * @param cheat_list 指向待安装作弊码数组的指针。
 * @return 如果作弊码安装成功则返回 true，否则返回 false。
 */
bool cheats_install(cic_type_t cic_type, uint32_t *cheat_list, const uint32_t *hook_blob, uint32_t hook_size, const uint32_t *boot_patches, uint32_t boot_patch_count, bool hook_borrowed, bool watch_reads, bool libdragon, uint32_t hook_staging_pi, uint32_t hook_monitor_pi, bool hook_lp_alt);

// SC64SS：由 libdragon 的 IPL3 引导的 ROM（每个 libdragon ROM 都自带该
// 开源引导代码的副本）。它会清空所有 RAM 并加载游戏的 ELF，然后才移交
// 控制权，因此菜单留在 RAM 中的任何内容都无法幸存。取而代之的是，其第三
// 阶段从卡带运行，被指向卡带上的一个桩：该桩将
// 补丁程序和引擎的临时副本复制回 RAM，并像零售版 IPL3 那样，
// 以 t1 中的入口点进入补丁程序。卡带区域，位于 hook 暂存区之上：
//   +0x0000 桩（只读代码：在卡带上运行的代码执行 PIO 写入会
//           破坏其下一次取指）
//   +0x1000 补丁程序的 4 KiB（RAM SC64SS_LDBOOT_PATCHER_RAM）
//   +0x2000 引擎的临时副本和向量页片段（SC64SS_LDBOOT_ENGINE_RAM）
#define SC64SS_LDBOOT_PI            (0x13FA0000UL)
#define SC64SS_LDBOOT_PATCHER_OFF   (0x1000UL)
#define SC64SS_LDBOOT_ENGINE_OFF    (0x2000UL)
#define SC64SS_LDBOOT_REGION_WORDS  (1024UL)
#define SC64SS_LDBOOT_PATCHER_RAM   (0x80700000UL)
#define SC64SS_LDBOOT_ENGINE_RAM    (0x80710000UL)

// 将桩生成到 `out` 中（32 个字足够）；返回字数。
uint32_t cheats_libdragon_stub(uint32_t *out);

#endif // CHEATS_H__
