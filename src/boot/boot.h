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
    bool detect_cic_seed; /**< 是否检测 CIC 种子 */
    uint32_t *cheat_list; /**< 金手指列表指针 */
    const uint32_t *hook_blob; /**< SC64SS USB hook 数据块（字数组），或 NULL */
    uint32_t hook_size; /**< SC64SS USB hook 数据块大小（字节） */
    bool clear_rdram; /**< 跳转到 IPL3 前是否清零 RDRAM */
    const uint32_t *boot_patches; /**< SC64SS：启动修补器在 IPL3 后写入的（RAM 地址，字）对；或 NULL */
    uint32_t boot_patch_count; /**< SC64SS：地址和值对的数量 */
    bool hook_borrowed; /**< SC64SS：借用 RAM 模式；不驻留 hook，每次操作时由向量页门控和卡带监视器临时占用其区域 */
    bool watch_reads; /**< SC64SS：引擎的监视点也会在读取 0x180 处向量时触发（若游戏自身读取不应被重定向，则设为 false） */
    uint32_t hook_staging_pi; /**< SC64SS：hook 暂存副本的卡带 PI 地址（0 表示 SDRAM 暂存区；卡带直连模式暂存于卡带闪存） */
    uint32_t hook_monitor_pi; /**< SC64SS：借用模式监视器的卡带 PI 地址（0 表示 SDRAM 版本；卡带借用布局位于闪存，并带有独立的向量页片段） */
    bool hook_lp_alt; /**< SC64SS：备用向量页布局（引擎位于 0x360，门控位于 0x200；卡带安装器会在游戏清除此页后恢复片段）；仅用于启动器列表中的指定游戏及卡带借用布局 */
} boot_params_t;

/**
 * @brief 使用指定参数启动系统。
 * 
 * @param params 启动参数结构体指针。
 */
void boot (boot_params_t *params);

#endif /* BOOT_H__ */
