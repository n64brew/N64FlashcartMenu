/**
 * @file flashcart.h
 * @brief 烧录卡子系统
 * @ingroup flashcart 
 */

#ifndef FLASHCART_H__
#define FLASHCART_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief 烧录卡错误枚举 */
typedef enum {
    FLASHCART_OK, /**< 无错误 */
    FLASHCART_ERR_OUTDATED, /**< 固件过旧错误 */
    FLASHCART_ERR_SD_CARD, /**< SD 卡错误 */
    FLASHCART_ERR_BBFS, /**< BBFS 错误 */
    FLASHCART_ERR_ARGS, /**< 参数错误 */
    FLASHCART_ERR_LOAD, /**< 加载错误 */
    FLASHCART_ERR_INT, /**< 内部错误 */
    FLASHCART_ERR_FUNCTION_NOT_SUPPORTED, /**< 功能不受支持错误 */
} flashcart_err_t;

/** @brief 可选支持的烧录卡功能列表 */
typedef enum {
    FLASHCART_FEATURE_64DD, /**< 64DD 支持 */
    FLASHCART_FEATURE_RTC, /**< 实时时钟支持 */
    FLASHCART_FEATURE_USB, /**< USB 支持 */
    FLASHCART_FEATURE_AUTO_CIC, /**< 自动 CIC 检测 */
    FLASHCART_FEATURE_AUTO_REGION, /**< 自动区域检测 */
    FLASHCART_FEATURE_DIAGNOSTIC_DATA, /**< 诊断数据支持 */
    FLASHCART_FEATURE_BIOS_UPDATE_FROM_MENU, /**< 从菜单更新 BIOS 支持 */
    FLASHCART_FEATURE_SAVE_WRITEBACK, /**< 存档回写支持 */
    FLASHCART_FEATURE_ROM_REBOOT_FAST /**< 快速 ROM 重启支持 */
} flashcart_features_t;

/** @brief 烧录卡存档类型枚举 */
typedef enum {
    FLASHCART_SAVE_TYPE_NONE, /**< 无存档类型 */
    FLASHCART_SAVE_TYPE_EEPROM_4KBIT, /**< EEPROM 4Kbit */
    FLASHCART_SAVE_TYPE_EEPROM_16KBIT, /**< EEPROM 16Kbit */
    FLASHCART_SAVE_TYPE_SRAM_256KBIT, /**< SRAM 256Kbit */
    FLASHCART_SAVE_TYPE_SRAM_BANKED, /**< SRAM 分页模式 */
    FLASHCART_SAVE_TYPE_SRAM_1MBIT, /**< SRAM 1Mbit */
    FLASHCART_SAVE_TYPE_FLASHRAM_1MBIT, /**< FlashRAM 1Mbit */
    FLASHCART_SAVE_TYPE_FLASHRAM_PKST2, /**< FlashRAM PKST2 */
    __FLASHCART_SAVE_TYPE_END /**< 存档类型结束标记 */
} flashcart_save_type_t;

/** @brief 烧录卡存档类型枚举 */
typedef enum {
    /** @brief 烧录卡在软重启（使用 RESET 按钮）时将重启进入菜单 */
    FLASHCART_REBOOT_MODE_MENU,
    /** @brief 烧录卡在软重启（使用 RESET 按钮）时将重启进入上一个 ROM */
    FLASHCART_REBOOT_MODE_ROM,
} flashcart_reboot_mode_t;

/** @brief 烧录卡磁盘参数结构体。 */
typedef struct {
    bool development_drive; /**< 开发驱动器标志 */
    uint8_t disk_type; /**< 磁盘类型 */
    bool bad_system_area_lbas[24]; /**< 坏系统区域 LBA */
    uint8_t defect_tracks[16][12]; /**< 缺陷磁道 */
} flashcart_disk_parameters_t;

/** @brief 烧录卡固件版本结构体。 */
typedef struct {
    uint16_t major; /**< 主版本号 */
    uint16_t minor; /**< 次版本号 */
    uint32_t revision; /**< 修订号 */
} flashcart_firmware_version_t;

/** @brief 烧录卡进度回调类型 */
typedef void flashcart_progress_callback_t (float progress);

/** @brief 烧录卡结构体 */
typedef struct {
    /** @brief 烧录卡初始化函数 */
    flashcart_err_t (*init) (void);
    /** @brief 烧录卡反初始化函数 */
    flashcart_err_t (*deinit) (void);
    /** @brief 烧录卡功能查询函数 */
    bool (*has_feature) (flashcart_features_t feature);
    /** @brief 烧录卡固件版本获取函数 */
    flashcart_firmware_version_t (*get_firmware_version) (void);
    /** @brief 补丁程序可写入的 ROM 最大字节数 */
    size_t rom_write_capacity;
    /** @brief 烧录卡 ROM 加载函数 */
    flashcart_err_t (*load_rom) (char *rom_path, flashcart_progress_callback_t *progress);
    /** @brief 从当前已加载的 ROM 镜像读取数据 */
    flashcart_err_t (*read_rom) (uint32_t rom_offset, void *data, uint32_t data_size);
    /** @brief 覆写当前已加载 ROM 镜像中的数据 */
    flashcart_err_t (*overwrite_rom) (uint32_t rom_offset, const void *data, uint32_t data_size);
    /** @brief 烧录卡文件加载函数 */
    flashcart_err_t (*load_file) (char *file_path, uint32_t rom_offset, uint32_t file_offset);
    /** @brief 烧录卡存档文件加载函数 */
    flashcart_err_t (*load_save) (char *save_path);
    /** @brief 烧录卡磁盘 BIOS 加载函数 */
    flashcart_err_t (*load_64dd_ipl) (char *ipl_path, flashcart_progress_callback_t *progress);
    /** @brief 烧录卡磁盘加载函数 */
    flashcart_err_t (*load_64dd_disk) (char *disk_path, flashcart_disk_parameters_t *disk_parameters);
    /** @brief 烧录卡多磁盘加载函数 */
    flashcart_err_t (*load_64dd_disks) (char *disk_path, flashcart_disk_parameters_t *disk_parameters, char **swap_disk_paths, int swap_disk_count);
    /** @brief 查询硬件按钮状态（如果烧录卡支持）。 */
    flashcart_err_t (*get_button_state) (bool *pressed);
    /** @brief 查询实时电压/温度诊断数据（如果支持）。 */
    flashcart_err_t (*get_voltage_temperature) (uint16_t *voltage_mv, int16_t *temperature_deci_c);
    /** @brief 烧录卡设置存档类型函数 */
    flashcart_err_t (*set_save_type) (flashcart_save_type_t save_type);
    /** @brief 烧录卡设置存档回写函数 */
    flashcart_err_t (*set_save_writeback) (char *save_path);
    /** @brief 烧录卡设置启动模式函数 */
    flashcart_err_t (*set_next_boot_mode) (flashcart_reboot_mode_t boot_mode);
    /** @brief 烧录卡设置 RTC 启用状态函数（禁用时对 N64 隐藏 Joybus RTC） */
    flashcart_err_t (*set_rtc_enabled) (bool enabled);
} flashcart_t;

/**
 * @brief 将烧录卡错误码转换为人类可读的错误消息。
 * 
 * @param err 烧录卡错误码。
 * @return char* 人类可读的错误消息。
 */
char *flashcart_convert_error_message (flashcart_err_t err);

/**
 * @brief 初始化烧录卡。
 * 
 * @param storage_prefix 指向存储前缀的指针。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_init (const char **storage_prefix);

/**
 * @brief 反初始化烧录卡。
 * 
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_deinit (void);

/**
 * @brief 检查烧录卡是否具有特定功能。
 * 
 * @param feature 要检查的烧录卡功能。
 * @return bool 如果支持该功能则返回 true，否则返回 false。
 */
bool flashcart_has_feature (flashcart_features_t feature);

/** @brief 检查当前烧录卡是否能报告固件版本。 */
bool flashcart_has_firmware_version (void);

/**
 * @brief 获取烧录卡固件版本。
 * 
 * @return flashcart_firmware_version_t 固件版本。
 */
flashcart_firmware_version_t flashcart_get_firmware_version (void);

/**
 * @brief 将 ROM 加载到烧录卡。
 * 
 * @param rom_path ROM 文件路径。
 * @param byte_swap 是否对 ROM 进行字节交换。
 * @param progress 用于进度更新的回调函数。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_rom (char *rom_path, bool byte_swap, flashcart_progress_callback_t *progress);

/** @brief 获取当前烧录卡补丁程序可写入的最大 ROM 字节数。 */
uint32_t flashcart_get_rom_write_capacity (void);

/** @brief 读取当前已加载 ROM 镜像中的数据。 */
flashcart_err_t flashcart_read_rom (uint32_t rom_offset, void *data, uint32_t data_size);

/** @brief 覆写当前已加载 ROM 镜像中的数据。 */
flashcart_err_t flashcart_overwrite_rom (uint32_t rom_offset, const void *data, uint32_t data_size);

/**
 * @brief 将文件加载到烧录卡。
 * 
 * @param file_path 文件路径。
 * @param rom_offset ROM 偏移量。
 * @param file_offset 文件偏移量。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_file (char *file_path, uint32_t rom_offset, uint32_t file_offset);

/**
 * @brief 将存档文件加载到烧录卡。
 * 
 * @param save_path 存档文件路径。
 * @param save_type 存档类型。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_save (char *save_path, flashcart_save_type_t save_type);

/**
 * @brief 将 64DD IPL（BIOS）加载到烧录卡。
 * 
 * @param ipl_path IPL 文件路径。
 * @param progress 用于进度更新的回调函数。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_64dd_ipl (char *ipl_path, flashcart_progress_callback_t *progress);

/**
 * @brief 将 64DD 磁盘加载到烧录卡。
 * 
 * @param disk_path 磁盘文件路径。
 * @param disk_parameters 指向磁盘参数结构体的指针。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_64dd_disk (char *disk_path, flashcart_disk_parameters_t *disk_parameters);

/**
 * @brief 将多个 64DD 磁盘加载到烧录卡。
 *
 * @param disk_path 主磁盘文件路径。
 * @param disk_parameters 指向磁盘参数的指针。
 * @param swap_disk_paths 交换磁盘文件的路径数组。
 * @param swap_disk_count 交换磁盘数量。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_64dd_disks (char *disk_path, flashcart_disk_parameters_t *disk_parameters, char **swap_disk_paths, int swap_disk_count);

/**
 * @brief 检查当前活动烧录卡是否支持查询硬件按钮状态。
 *
 * @return bool 如果支持按钮状态查询则返回 true。
 */
bool flashcart_has_button_state (void);

/**
 * @brief 从当前活动烧录卡获取实时硬件按钮状态。
 *
 * @param pressed 输出指针，当按钮当前被按下时接收 true。
 * @return flashcart_err_t 结果码。
 */
flashcart_err_t flashcart_get_button_state (bool *pressed);

/**
 * @brief 检查是否支持实时电压/温度诊断。
 *
 * @return bool 当支持电压/温度查询时返回 true。
 */
bool flashcart_has_voltage_temperature (void);

/**
 * @brief 获取实时电压和温度诊断数据。
 *
 * @param voltage_mv 输出电压，单位毫伏。
 * @param temperature_deci_c 输出温度，单位为十分之一摄氏度。
 * @return flashcart_err_t 结果码。
 */
flashcart_err_t flashcart_get_voltage_temperature (uint16_t *voltage_mv, int16_t *temperature_deci_c);

/**
* @brief 设置烧录卡的下次启动模式。
* 
* @param boot_mode 要设置的启动模式。
* @return flashcart_err_t 错误码。
*/
flashcart_err_t flashcart_set_next_boot_mode (flashcart_reboot_mode_t boot_mode);

/**
 * @brief 启用或禁用 N64 可见的 RTC（如果烧录卡支持）。
 *
 * @param enabled RTC 是否应对 N64 可见。
 * @return flashcart_err_t 错误码（不支持时为 FLASHCART_ERR_FUNCTION_NOT_SUPPORTED）。
 */
flashcart_err_t flashcart_set_rtc_enabled (bool enabled);

#endif /* FLASHCART_H__ */
