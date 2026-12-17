/**
 * @file sc64_ll.h
 * @brief SC64 烧录卡底层访问
 * @ingroup flashcart
 */

#ifndef FLASHCART_SC64_LL_H__
#define FLASHCART_SC64_LL_H__

#include <stddef.h>
#include <stdint.h>

/**
 * @addtogroup sc64
 * @{
 */

/** @brief SC64 缓冲区结构体。 */
typedef struct {
    uint8_t BUFFER[8192]; /**< 通用缓冲区 */
    uint8_t EEPROM[2048]; /**< EEPROM 缓冲区 */
    uint8_t DD_SECTOR[256]; /**< 磁盘驱动器扇区缓冲区 */
    uint8_t FLASHRAM[128]; /**< FlashRAM 缓冲区 */
} sc64_buffers_t;

#define SC64_BUFFERS_BASE       (0x1FFE0000UL)
#define SC64_BUFFERS            ((sc64_buffers_t *) SC64_BUFFERS_BASE)

/** @brief SC64 状态枚举。 */
typedef enum {
    SC64_OK, /**< 无错误 */
    SC64_ERROR_BAD_ARGUMENT, /**< 参数错误 */
    SC64_ERROR_BAD_ADDRESS, /**< 地址错误 */
    SC64_ERROR_BAD_CONFIG_ID, /**< 配置 ID 错误 */
    SC64_ERROR_TIMEOUT, /**< 超时错误 */
    SC64_ERROR_SD_CARD, /**< SD 卡错误 */
    SC64_ERROR_UNKNOWN_CMD = -1 /**< 未知命令错误 */
} sc64_error_t;

/** @brief SC64 配置 ID 枚举。 */
typedef enum {
    CFG_ID_BOOTLOADER_SWITCH, /**< 引导加载器切换配置 */
    CFG_ID_ROM_WRITE_ENABLE, /**< ROM 写入启用配置 */
    CFG_ID_ROM_SHADOW_ENABLE, /**< ROM 影子启用配置 */
    CFG_ID_DD_MODE, /**< 磁盘驱动器模式配置 */
    CFG_ID_ISV_ADDRESS, /**< ISV 地址配置 */
    CFG_ID_BOOT_MODE, /**< 启动模式配置 */
    CFG_ID_SAVE_TYPE, /**< 存档类型配置 */
    CFG_ID_CIC_SEED, /**< CIC 种子配置 */
    CFG_ID_TV_TYPE, /**< TV 制式配置 */
    CFG_ID_DD_SD_ENABLE, /**< 磁盘驱动器 SD 启用配置 */
    CFG_ID_DD_DRIVE_TYPE, /**< 磁盘驱动器类型配置 */
    CFG_ID_DD_DISK_STATE, /**< 磁盘驱动器磁盘状态配置 */
    CFG_ID_BUTTON_STATE, /**< 按键状态配置 */
    CFG_ID_BUTTON_MODE, /**< 按键模式配置 */
    CFG_ID_ROM_EXTENDED_ENABLE, /**< ROM 扩展启用配置 */
    CFG_ID_RTC_DISABLE /**< RTC 禁用配置（对 N64 隐藏 Joybus RTC） */
} sc64_cfg_id_t;

/** @brief SC64 磁盘驱动器模式枚举。 */
typedef enum {
    DD_MODE_DISABLED = 0, /**< 磁盘驱动器已禁用 */
    DD_MODE_REGS = 1, /**< 磁盘驱动器寄存器模式 */
    DD_MODE_IPL = 2, /**< 磁盘驱动器 IPL 模式 */
    DD_MODE_FULL = 3 /**< 磁盘驱动器完整模式 */
} sc64_dd_mode_t;

/** @brief SC64 启动模式枚举。 */
typedef enum {
    BOOT_MODE_MENU = 0, /**< 启动到菜单 */
    BOOT_MODE_ROM = 1, /**< 启动到 ROM */
    BOOT_MODE_DDIPL = 2, /**< 启动到磁盘驱动器 IPL */
    BOOT_MODE_DIRECT_ROM = 3, /**< 直接启动到 ROM */
    BOOT_MODE_DIRECT_DDIPL = 4 /**< 直接启动到磁盘驱动器 IPL */
} sc64_boot_mode_t;

/** @brief SC64 存档类型枚举。 */
typedef enum {
    SAVE_TYPE_NONE, /**< 无存档类型 */
    SAVE_TYPE_EEPROM_4KBIT, /**< EEPROM 4Kbit */
    SAVE_TYPE_EEPROM_16KBIT, /**< EEPROM 16Kbit */
    SAVE_TYPE_SRAM_256KBIT, /**< SRAM 256Kbit */
    SAVE_TYPE_FLASHRAM_1MBIT, /**< FlashRAM 1Mbit */
    SAVE_TYPE_SRAM_BANKED, /**< 分体（Banked）SRAM */
    SAVE_TYPE_SRAM_1MBIT /**< SRAM 1Mbit */
} sc64_save_type_t;

/** @brief SC64 CIC 种子枚举。 */
typedef enum {
    CIC_SEED_AUTO = 0xFFFF /**< 自动 CIC 种子 */
} sc64_cic_seed_t;

/** @brief SC64 TV 制式枚举。 */
typedef enum {
    TV_TYPE_PAL = 0, /**< PAL 制式 */
    TV_TYPE_NTSC = 1, /**< NTSC 制式 */
    TV_TYPE_MPAL = 2, /**< MPAL 制式 */
    TV_TYPE_PASSTHROUGH = 3 /**< 直通（Passthrough）制式 */
} sc64_tv_type_t;

/** @brief SC64 驱动器类型枚举。 */
typedef enum {
    DRIVE_TYPE_RETAIL, /**< 零售驱动器类型 */
    DRIVE_TYPE_DEVELOPMENT /**< 开发驱动器类型 */
} sc64_drive_type_t;

/** @brief SC64 磁盘状态枚举。 */
typedef enum {
    DISK_STATE_EJECTED, /**< 磁盘已弹出 */
    DISK_STATE_INSERTED, /**< 磁盘已插入 */
    DISK_STATE_CHANGED /**< 磁盘状态已更改 */
} sc64_disk_state_t;

/** @brief SC64 按键模式枚举。 */
typedef enum {
    BUTTON_MODE_NONE, /**< 无按键模式 */
    BUTTON_MODE_N64_IRQ, /**< N64 IRQ 按键模式 */
    BUTTON_MODE_USB_PACKET, /**< USB 数据包按键模式 */
    BUTTON_MODE_DD_DISK_SWAP /**< 磁盘驱动器换盘按键模式 */
} sc64_button_mode_t;

/** @brief SC64 诊断 ID 枚举。 */
typedef enum {
    DIAGNOSTIC_ID_VOLTAGE_TEMPERATURE = 0, /**< 电压与温度综合读数 */
} sc64_diagnostic_id_t;

#define SC64_DISK_MAPPING_MAX_DISKS 4

/** @brief SC64 磁盘映射结构体。 */
typedef struct {
    int count; /**< 磁盘数量 */
    struct {
        uint32_t thb_table; /**< THB 表 */
        uint32_t sector_table; /**< 扇区表 */
    } disks[4]; /**< 磁盘数组 */
} sc64_disk_mapping_t;

/**
 * @brief 锁定 SC64。
 */
void sc64_ll_lock(void);

/**
 * @brief 获取 SC64 版本。
 * 
 * @param major 用于存储主版本号的指针。
 * @param minor 用于存储次版本号的指针。
 * @param revision 用于存储修订版本的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_get_version(uint16_t *major, uint16_t *minor, uint32_t *revision);

/**
 * @brief 获取 SC64 配置。
 * 
 * @param cfg 配置 ID。
 * @param value 用于存储配置值的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_get_config(sc64_cfg_id_t cfg, uint32_t *value);

/**
 * @brief 设置 SC64 配置。
 * 
 * @param cfg 配置 ID。
 * @param value 配置值。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_set_config(sc64_cfg_id_t cfg, uint32_t value);

/**
 * @brief 设置 SC64 磁盘映射。
 * 
 * @param disk_mapping 指向磁盘映射结构的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_set_disk_mapping(sc64_disk_mapping_t *disk_mapping);

/**
 * @brief 检查是否有待处理的回写。
 * 
 * @param pending 用于存储待处理状态的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_writeback_pending(bool *pending);

/**
 * @brief 启用回写。
 * 
 * @param address 要启用回写的地址。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_writeback_enable(void *address);

/**
 * @brief 等待闪存不忙。
 * 
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_flash_wait_busy(void);

/**
 * @brief 获取闪存擦除块大小。
 * 
 * @param erase_block_size 用于存储擦除块大小的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_flash_get_erase_block_size(size_t *erase_block_size);

/**
 * @brief 擦除一个闪存块。
 * 
 * @param address 要擦除的块的地址。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_flash_erase_block(void *address);

/**
 * @brief 从 SC64 获取诊断值。
 *
 * @param id 诊断 ID。
 * @param value 用于存储返回诊断值的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_get_diagnostic(sc64_diagnostic_id_t id, uint32_t *value);

/** @} */ /* sc64 */

#endif // FLASHCART_SC64_LL_H__
