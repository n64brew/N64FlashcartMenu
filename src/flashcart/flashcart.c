/**
 * @file flashcart.c
 * @brief 烧录卡功能实现
 * @ingroup flashcart
 */

#include <stddef.h>
#include <libcart/cart.h>
#include <libdragon.h>
#include <usb.h>

#include "utils/fs.h"
#include "utils/utils.h"
#include "flashcart.h"
#include "flashcart_utils.h"
#include "ed64/ed64_vseries.h"
#include "ed64/ed64_xseries.h"
#include "64drive/64drive.h"
#include "sc64/sc64.h"

/** @brief 不同烧录卡存档类型的存档大小。 */
static const size_t SAVE_SIZE[__FLASHCART_SAVE_TYPE_END] = {
    0,
    512,
    KiB(2),
    KiB(32),
    KiB(96),
    KiB(128),
    KiB(128),
    KiB(128),
};

/**
 * @brief 用于烧录卡的虚拟初始化函数。
 * 
 * @return flashcart_err_t 错误码。
 */
static flashcart_err_t dummy_init (void) {
    return FLASHCART_OK;
}

/**
 * @brief 用于检查烧录卡是否支持某项功能的虚拟函数。
 * 
 * @param feature 要检查的功能。
 * @return true 表示支持该功能，否则为 false。
 */
static bool dummy_has_feature (flashcart_features_t feature) {
    switch (feature) {
        default:
            return false;
    }
}

/** @brief 获取虚拟烧录卡固件版本。 */
static flashcart_firmware_version_t dummy_get_firmware_version (void) {
    return (flashcart_firmware_version_t) { 0 };
}

/**
 * @brief 将 ROM 加载到烧录卡的虚拟函数。
 * 
 * @param rom_path ROM 文件路径。
 * @param progress 进度回调函数。
 * @return flashcart_err_t 错误码。
 */
static flashcart_err_t dummy_load_rom (char *rom_path, flashcart_progress_callback_t *progress) {
    return FLASHCART_OK;
}

static flashcart_err_t dummy_read_rom (uint32_t rom_offset, void *data, uint32_t data_size) {
    return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
}

static flashcart_err_t dummy_overwrite_rom (uint32_t rom_offset, const void *data, uint32_t data_size) {
    return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
}

/**
 * @brief 将文件加载到烧录卡的虚拟函数。
 * 
 * @param file_path 文件路径。
 * @param rom_offset ROM 偏移。
 * @param file_offset 文件偏移。
 * @return flashcart_err_t 错误码。
 */
static flashcart_err_t dummy_load_file (char *file_path, uint32_t rom_offset, uint32_t file_offset) {
    return FLASHCART_OK;
}

/**
 * @brief 将存档文件加载到烧录卡的虚拟函数。
 * 
 * @param save_path 存档文件路径。
 * @return flashcart_err_t 错误码。
 */
static flashcart_err_t dummy_load_save (char *save_path) {
    return FLASHCART_OK;
}

/**
 * @brief 设置烧录卡存档类型的虚拟函数。
 * 
 * @param save_type 存档类型。
 * @return flashcart_err_t 错误码。
 */
static flashcart_err_t dummy_set_save_type (flashcart_save_type_t save_type) {
    return FLASHCART_OK;
}

/** @brief 包含虚拟函数的烧录卡结构体。 */
static flashcart_t *flashcart = &((flashcart_t) {
    .init = dummy_init,
    .deinit = NULL,
    .has_feature = dummy_has_feature,
    .get_firmware_version = dummy_get_firmware_version,
    .rom_write_capacity = 0,
    .load_rom = dummy_load_rom,
    .read_rom = dummy_read_rom,
    .overwrite_rom = dummy_overwrite_rom,
    .load_file = dummy_load_file,
    .load_save = dummy_load_save,
    .load_64dd_ipl = NULL,
    .load_64dd_disk = NULL,
    .load_64dd_disks = NULL,
    .get_button_state = NULL,
    .get_voltage_temperature = NULL,
    .set_save_type = dummy_set_save_type,
    .set_save_writeback = NULL,
    .set_next_boot_mode = NULL,
});

#ifdef NDEBUG
    // HACK: 如果启用了 NDEBUG 标志，libdragon 会模拟所有调试函数。
    //       下面的代码会撤销这一行为，改为指向真实函数。
    #undef debug_init_sdfs
    bool debug_init_sdfs (const char *prefix, int npart);
#endif

/**
 * @brief 将烧录卡错误码转换为人类可读的消息。
 * 
 * @param err 烧录卡错误码。
 * @return char* 错误消息。
 */
char *flashcart_convert_error_message (flashcart_err_t err) {
    switch (err) {
        case FLASHCART_OK: return "No error";
        case FLASHCART_ERR_OUTDATED: return "Outdated flashcart firmware";
        case FLASHCART_ERR_SD_CARD: return "Error during SD card initialization";
        case FLASHCART_ERR_BBFS: return "Error during iQue NAND initialization";
        case FLASHCART_ERR_ARGS: return "Invalid argument passed to flashcart function";
        case FLASHCART_ERR_LOAD: return "Error during loading data into flashcart";
        case FLASHCART_ERR_INT: return "Internal flashcart error";
        case FLASHCART_ERR_FUNCTION_NOT_SUPPORTED: return "Flashcart doesn't support this function";
        default: return "Unknown flashcart error";
    }
}

/**
 * @brief 初始化烧录卡。
 * 
 * @param storage_prefix 指向存储前缀的指针。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_init (const char **storage_prefix) {
    flashcart_err_t err;

    if (sys_bbplayer()) {
        // TODO: 添加 iQue 回调
        *storage_prefix = "bbfs:/";
        if (bbfs_init()) {
            return FLASHCART_ERR_BBFS;
        }
        return FLASHCART_OK;
    }

    *storage_prefix = "sd:/";
    bool sd_card_initialized = debug_init_sdfs(*storage_prefix, -1);

    switch (cart_type) {
        case CART_CI:   // 64drive
            flashcart = d64_get_flashcart();
            break;

        case CART_EDX:  // 官方 EverDrive 64 Series X
            flashcart = ed64_xseries_get_flashcart();
            break;

        case CART_ED:   // Series V EverDrive-64 或克隆
            flashcart = ed64_vseries_get_flashcart();
            break;

        case CART_SC:   // SummerCart64
            flashcart = sc64_get_flashcart();
            break;

        default:        // 可能是模拟器
            *storage_prefix = "rom:/";
            debug_init_isviewer();
            break;
    }

#ifndef NDEBUG
    // NOTE: 某些烧录卡没有 USB 端口，因此不能在这里抛出错误
    debug_init_usblog();
#endif

    if ((err = flashcart->init()) != FLASHCART_OK) {
        return err;
    }

    if ((cart_type != CART_NULL) && (!sd_card_initialized)) {
        return FLASHCART_ERR_SD_CARD;
    }

    return FLASHCART_OK;
}

/**
 * @brief 反初始化烧录卡。
 * 
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_deinit (void) {
    if (flashcart->deinit) {
        return flashcart->deinit();
    }

    return FLASHCART_OK;
}

/**
 * @brief 检查烧录卡是否具有特定功能。
 * 
 * @param feature 要检查的功能。
 * @return true 表示支持该功能，否则为 false。
 */
bool flashcart_has_feature (flashcart_features_t feature) {
    return flashcart->has_feature(feature);
}

bool flashcart_has_firmware_version (void) {
    return flashcart && flashcart->get_firmware_version != NULL;
}

/**
 * @brief 获取烧录卡的固件版本。
 * 
 * @return flashcart_firmware_version_t 固件版本。
 */
flashcart_firmware_version_t flashcart_get_firmware_version (void) {
    if (flashcart->get_firmware_version == NULL) {
        flashcart_firmware_version_t none = {0};
        return none;
    }
    return flashcart->get_firmware_version();
}

/**
 * @brief 将 ROM 加载到烧录卡。
 * 
 * @param rom_path ROM 文件路径。
 * @param byte_swap 指示是否对 ROM 进行字节交换的标志。
 * @param progress 进度回调函数。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_rom (char *rom_path, bool byte_swap, flashcart_progress_callback_t *progress) {
    flashcart_err_t err;

    if (rom_path == NULL) {
        return FLASHCART_ERR_ARGS;
    }

    cart_card_byteswap = byte_swap;
    err = flashcart->load_rom(rom_path, progress);
    cart_card_byteswap = false;

    return err;
}

uint32_t flashcart_get_rom_write_capacity (void) {
    return flashcart ? (uint32_t)flashcart->rom_write_capacity : 0;
}

flashcart_err_t flashcart_overwrite_rom (uint32_t rom_offset, const void *data, uint32_t data_size) {
    if (!flashcart || !flashcart->overwrite_rom || !data || data_size == 0) {
        return FLASHCART_ERR_ARGS;
    }
    return flashcart->overwrite_rom(rom_offset, data, data_size);
}

flashcart_err_t flashcart_read_rom (uint32_t rom_offset, void *data, uint32_t data_size) {
    if (!flashcart || !flashcart->read_rom || !data || data_size == 0) {
        return FLASHCART_ERR_ARGS;
    }
    return flashcart->read_rom(rom_offset, data, data_size);
}

/**
 * @brief 将文件加载到烧录卡。
 * 
 * @param file_path 文件路径。
 * @param rom_offset ROM 偏移。
 * @param file_offset 文件偏移。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_file (char *file_path, uint32_t rom_offset, uint32_t file_offset) {
    if ((file_path == NULL) || ((file_offset % FS_SECTOR_SIZE) != 0) || (rom_offset >= 0x04000000)) {
        return FLASHCART_ERR_ARGS;
    }

    return flashcart->load_file(file_path, rom_offset, file_offset);
}

/**
 * @brief 将存档文件加载到烧录卡。
 * 
 * @param save_path 存档文件路径。
 * @param save_type 存档类型。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_save (char *save_path, flashcart_save_type_t save_type) {
    flashcart_err_t err;

    if (save_type >= __FLASHCART_SAVE_TYPE_END) {
        return FLASHCART_ERR_ARGS;
    }

    if ((err = flashcart->set_save_type(save_type)) != FLASHCART_OK) {
        return err;
    }

    if ((save_path == NULL) || (save_type == FLASHCART_SAVE_TYPE_NONE)) {
        return FLASHCART_OK;
    }

    if (!file_exists(save_path)) {
        if (file_allocate(save_path, SAVE_SIZE[save_type])) {
            return FLASHCART_ERR_LOAD;
        }
        if (file_fill(save_path, 0xFF)) {
            return FLASHCART_ERR_LOAD;
        }
    }

    if (file_get_size(save_path) != SAVE_SIZE[save_type]) {
        return FLASHCART_ERR_LOAD;
    }

    if ((err = flashcart->load_save(save_path)) != FLASHCART_OK) {
        return err;
    }

    if (!flashcart->set_save_writeback) {
        return FLASHCART_OK;
    }

    return flashcart->set_save_writeback(save_path);
}

/**
 * @brief 将 64DD IPL 加载到烧录卡。
 * 
 * @param ipl_path IPL 文件路径。
 * @param progress 进度回调函数。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_64dd_ipl (char *ipl_path, flashcart_progress_callback_t *progress) {
    if (!flashcart->load_64dd_ipl) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    if (ipl_path == NULL) {
        return FLASHCART_ERR_ARGS;
    }

    return flashcart->load_64dd_ipl(ipl_path, progress);
}

/**
 * @brief 将 64DD 磁盘加载到烧录卡。
 * 
 * @param disk_path 磁盘文件路径。
 * @param disk_parameters 指向磁盘参数的指针。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_64dd_disk (char *disk_path, flashcart_disk_parameters_t *disk_parameters) {
    if (!flashcart->load_64dd_disk) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    if ((disk_path == NULL) || (disk_parameters == NULL)) {
        return FLASHCART_ERR_ARGS;
    }

    return flashcart->load_64dd_disk(disk_path, disk_parameters);
}

/**
 * @brief 将多个 64DD 磁盘加载到烧录卡。
 *
 * @param disk_path 主磁盘文件路径。
 * @param disk_parameters 指向磁盘参数的指针。
 * @param swap_disk_paths 用于交换磁盘文件的路径数组。
 * @param swap_disk_count 交换磁盘的数量。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_load_64dd_disks (char *disk_path, flashcart_disk_parameters_t *disk_parameters, char **swap_disk_paths, int swap_disk_count) {
    if (!flashcart->load_64dd_disks) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    if ((disk_path == NULL) || (disk_parameters == NULL) || (swap_disk_count > 0 && swap_disk_paths == NULL)) {
        return FLASHCART_ERR_ARGS;
    }

    return flashcart->load_64dd_disks(disk_path, disk_parameters, swap_disk_paths, swap_disk_count);

}

/**
 * @brief 检查是否支持硬件按键状态查询。
 *
 * @return bool 支持时为 true。
 */
bool flashcart_has_button_state (void) {
    return (flashcart->get_button_state != NULL);
}

/**
 * @brief 获取实时硬件按键状态。
 *
 * @param pressed 用于输出按键状态的指针。
 * @return flashcart_err_t 结果码。
 */
flashcart_err_t flashcart_get_button_state (bool *pressed) {
    if (pressed == NULL) {
        return FLASHCART_ERR_ARGS;
    }

    if (!flashcart->get_button_state) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    return flashcart->get_button_state(pressed);
}

/**
 * @brief 检查是否支持电压/温度诊断。
 *
 * @return bool 支持时为 true。
 */
bool flashcart_has_voltage_temperature (void) {
    return (flashcart->get_voltage_temperature != NULL);
}

/**
 * @brief 获取实时电压和温度诊断。
 *
 * @param voltage_mv 输出电压，单位为毫伏。
 * @param temperature_deci_c 输出温度，单位为 0.1 摄氏度。
 * @return flashcart_err_t 结果码。
 */
flashcart_err_t flashcart_get_voltage_temperature (uint16_t *voltage_mv, int16_t *temperature_deci_c) {
    if ((voltage_mv == NULL) || (temperature_deci_c == NULL)) {
        return FLASHCART_ERR_ARGS;
    }

    if (!flashcart->get_voltage_temperature) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    return flashcart->get_voltage_temperature(voltage_mv, temperature_deci_c);
}

/**
 * @brief 设置烧录卡的下次启动模式。
 * 
 * @param boot_mode 要设置的启动模式。
 * @return flashcart_err_t 错误码。
 */
flashcart_err_t flashcart_set_next_boot_mode (flashcart_reboot_mode_t boot_mode) {
    if (!flashcart->set_next_boot_mode) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    return flashcart->set_next_boot_mode(boot_mode);
}

flashcart_err_t flashcart_set_rtc_enabled (bool enabled) {
    if (!flashcart->set_rtc_enabled) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    return flashcart->set_rtc_enabled(enabled);
}
