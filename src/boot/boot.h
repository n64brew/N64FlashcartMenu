/**
 * @file boot.h
 * @brief 烧录卡启动子系统
 * @ingroup boot
 */

#ifndef BOOT_H__
#define BOOT_H__

#include <stdbool.h>
#include <stdint.h>

/** @brief 启动设备类型枚举 */
typedef enum {
    BOOT_DEVICE_TYPE_ROM = 0, /**< 从 ROM 启动 */
    BOOT_DEVICE_TYPE_64DD = 1, /**< 从 64DD 启动 */
} boot_device_type_t;

/** @brief 复位类型枚举 */
typedef enum {
    BOOT_RESET_TYPE_COLD = 0, /**< 冷复位 */
    BOOT_RESET_TYPE_NMI = 1, /**< 不可屏蔽中断复位 */
} boot_reset_type_t;

/** @brief 电视制式类型枚举 */
typedef enum {
    BOOT_TV_TYPE_PAL = 0, /**< PAL 电视制式 */
    BOOT_TV_TYPE_NTSC = 1, /**< NTSC 电视制式 */
    BOOT_TV_TYPE_MPAL = 2, /**< MPAL 电视制式 */
    BOOT_TV_TYPE_PASSTHROUGH = 3, /**< 直通电视制式 */
} boot_tv_type_t;

/** @brief 启动参数结构体 */
typedef struct {
    boot_device_type_t device_type; /**< 启动设备类型 */
    boot_tv_type_t tv_type; /**< 电视制式 */
    uint8_t cic_seed; /**< CIC 种子 */
    bool detect_cic_seed; /**< 是否检测 CIC 种子的标志 */
    uint32_t *cheat_list; /**< 金手指列表指针 */
    const uint32_t *hook_blob; /**< SC64SS USB 钩子数据块（字数组）或 NULL */
    uint32_t hook_size; /**< SC64SS USB 钩子数据块大小（字节） */
    bool clear_rdram; /**< 移交给 IPL3 之前将 RDRAM 清零 */
    const uint32_t *boot_patches; /**< SC64SS：启动补丁器在 IPL3 之后写入的（RAM 地址, 字）对，或 NULL */
    uint32_t boot_patch_count; /**< SC64SS：对数 */
    bool hook_borrowed; /**< SC64SS：借用 RAM 模式：无常驻钩子；向量页门控和卡带监视器在每次操作时借用其所在区域 */
    bool watch_reads; /**< SC64SS：引擎的观察点对 0x180 处向量的读取也会触发（对自身对该向量的读取不得被重定向的游戏为 false） */
    uint32_t hook_staging_pi; /**< SC64SS：钩子暂存副本的卡带 PI 地址（0：SDRAM 暂存区；卡带直连模式暂存于卡带闪存中） */
    uint32_t hook_monitor_pi; /**< SC64SS：借用模式监视器的卡带 PI 地址（0：SDRAM 中的那个；卡带借用布局的位于闪存中，并带有自己的向量页片段） */
    bool hook_lp_alt; /**< SC64SS：备用向量页布局（引擎位于 0x360，门控位于 0x200，卡带安装器在游戏清除该页后把片段放回）：仅用于启动器列表中的游戏，且仅限卡带借用布局 */
} boot_params_t;

/**
 * @brief 使用指定参数启动系统。
 * 
 * @param params 启动参数结构体指针。
 */
void boot (boot_params_t *params);

#endif /* BOOT_H__ */
