/**
 * @file flashcart.c
 * @brief Flashcart functions implementation
 * @ingroup flashcart
 */

#include <stddef.h>
#include <sys/time.h>
#include <libcart/cart.h>
#include <rdk.h>
#include <usb.h>

#include "utils/fs.h"
#include "utils/utils.h"
#include "flashcart.h"
#include "flashcart_utils.h"
#include "ed64/ed64_v3.h"
#include "ed64/ed64_vseries.h"
#include "ed64/ed64_xseries.h"
#include "ed64_pro/ed64_pro.h"
#include "64drive/64drive.h"
#include "sc64/sc64.h"

/** @brief Save sizes for different flashcart save types. */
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
 * @brief Dummy initialization function for flashcart.
 * 
 * @return flashcart_err_t Error code.
 */
static flashcart_err_t dummy_init (void) {
    return FLASHCART_OK;
}

/**
 * @brief Dummy function to check if a feature is supported by the flashcart.
 * 
 * @param feature The feature to check.
 * @return true if the feature is supported, false otherwise.
 */
static bool dummy_has_feature (flashcart_features_t feature) {
    switch (feature) {
        default:
            return false;
    }
}

/**
 * @brief Dummy function to get the flashcart firmware version.
 *
 * @return flashcart_firmware_version_t A zeroed firmware version.
 */
static flashcart_firmware_version_t dummy_get_firmware_version (void) {
    return (flashcart_firmware_version_t) { 0 };
}

/**
 * @brief Dummy function to load a ROM into the flashcart.
 * 
 * @param rom_path Path to the ROM file.
 * @param progress Progress callback function.
 * @return flashcart_err_t Error code.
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
 * @brief Dummy function to load a file into the flashcart.
 * 
 * @param file_path Path to the file.
 * @param rom_offset ROM offset.
 * @param file_offset File offset.
 * @return flashcart_err_t Error code.
 */
static flashcart_err_t dummy_load_file (char *file_path, uint32_t rom_offset, uint32_t file_offset) {
    return FLASHCART_OK;
}

/**
 * @brief Dummy function to load a save file into the flashcart.
 * 
 * @param save_path Path to the save file.
 * @return flashcart_err_t Error code.
 */
static flashcart_err_t dummy_load_save (char *save_path) {
    return FLASHCART_OK;
}

/**
 * @brief Dummy function to set the save type for the flashcart.
 * 
 * @param save_type The save type.
 * @return flashcart_err_t Error code.
 */
static flashcart_err_t dummy_set_save_type (flashcart_save_type_t save_type) {
    return FLASHCART_OK;
}

/** @brief Flashcart structure with dummy functions. */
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
    .get_input_voltage = NULL,
    .get_battery_voltage = NULL,
    .get_temperature = NULL,
    .get_time = NULL,
    .set_time = NULL,
    .get_diagnostics = NULL,
    .set_save_type = dummy_set_save_type,
    .set_save_writeback = NULL,
    .set_next_boot_mode = NULL,
});

#ifdef NDEBUG
    // HACK: libdragon mocks every debug function if NDEBUG flag is enabled.
    //       Code below reverts that and point to real function instead.
    #undef debug_init_sdfs
    bool debug_init_sdfs (const char *prefix, int npart);
#endif

/**
 * @brief Convert a flashcart error code to a human-readable message.
 * 
 * @param err The flashcart error code.
 * @return char* The error message.
 */
char *flashcart_convert_error_message (flashcart_err_t err) {
    if (err != FLASHCART_OK && flashcart->get_error_message) {
        char *message = flashcart->get_error_message(err);
        if (message) {
            return message;
        }
    }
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
 * @brief Initialize the flashcart.
 * 
 * @param storage_prefix Pointer to the storage prefix.
 * @return flashcart_err_t Error code.
 */
flashcart_err_t flashcart_init (const char **storage_prefix) {
    flashcart_err_t err;

    if (sys_bbplayer()) {
        // TODO: Add iQue callbacks
        *storage_prefix = "bbfs:/";
        if (bbfs_init()) {
            return FLASHCART_ERR_BBFS;
        }
        return FLASHCART_OK;
    }

    ed64_pro_probe_t pro = ed64_pro_probe();
    if (pro.outcome != ED64_PRO_PROBE_ABSENT) {
        cart_type = CART_MAX;
        *storage_prefix = "sd:/";
        flashcart = ed64_pro_get_flashcart();
        if (pro.outcome != ED64_PRO_PROBE_IDENTIFIED) {
            return FLASHCART_ERR_INT;
        }
        if ((err = flashcart->init()) != FLASHCART_OK) {
            return err;
        }
        if (!ed64_pro_init_sdfs(*storage_prefix, -1)) {
            return FLASHCART_ERR_SD_CARD;
        }
        return FLASHCART_OK;
    }

    *storage_prefix = "sd:/";
    bool sd_card_initialized = debug_init_sdfs(*storage_prefix, -1);

    switch (cart_type) {
        case CART_CI:   // 64drive
            flashcart = d64_get_flashcart();
            break;

        case CART_EDX:  // Official EverDrive 64 Series X 
            // A V3 started by its official OS looks like an X series cart to libcart
            flashcart = ed64_v3_detect() ? ed64_v3_get_flashcart() : ed64_xseries_get_flashcart();
            break;

        case CART_ED:   // Series V EverDrive-64 or clone
            flashcart = ed64_vseries_get_flashcart();
            break;

        case CART_SC:   // SummerCart64
            flashcart = sc64_get_flashcart();
            break;

        default:        // Probably emulator
            *storage_prefix = "rom:/";
            debug_init_isviewer();
            break;
    }

#ifndef NDEBUG
    // NOTE: Some flashcarts doesn't have USB port, can't throw error here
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
 * @brief Deinitialize the flashcart.
 * 
 * @return flashcart_err_t Error code.
 */
flashcart_err_t flashcart_deinit (void) {
    if (flashcart->deinit) {
        return flashcart->deinit();
    }

    return FLASHCART_OK;
}

/**
 * @brief Check if the flashcart has a specific feature.
 * 
 * @param feature The feature to check.
 * @return true if the feature is supported, false otherwise.
 */
bool flashcart_has_feature (flashcart_features_t feature) {
    return flashcart->has_feature(feature);
}

flashcart_err_t flashcart_sync_time (void) {
    struct timeval now = {0};
    if (!flashcart->get_time) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }
    flashcart_err_t err = flashcart->get_time(&now.tv_sec);
    if (err == FLASHCART_OK) {
        settimeofday(&now, NULL);
    }
    return err;
}

flashcart_err_t flashcart_set_time (time_t time) {
    return flashcart->set_time ? flashcart->set_time(time) : FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
}

/**
 * @brief Check whether the flashcart driver reports a firmware version.
 *
 * @return bool True if supported.
 */
bool flashcart_has_firmware_version (void) {
    return (flashcart->get_firmware_version != NULL);
}

/**
 * @brief Get the firmware version of the flashcart.
 * 
 * @return flashcart_firmware_version_t The firmware version.
 */
flashcart_firmware_version_t flashcart_get_firmware_version (void) {
    if (!flashcart->get_firmware_version) {
        return (flashcart_firmware_version_t) { 0 };
    }

    return flashcart->get_firmware_version();
}

/** @brief Return the active backend display name. */
const char *flashcart_get_name (void) {
    return flashcart->get_name ? flashcart->get_name() : NULL;
}

/**
 * @brief Load a ROM into the flashcart.
 * 
 * @param rom_path Path to the ROM file.
 * @param byte_swap Flag indicating whether to byte swap the ROM.
 * @param progress Progress callback function.
 * @return flashcart_err_t Error code.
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
    return (uint32_t)flashcart->rom_write_capacity;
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
 * @brief Load a file into the flashcart.
 * 
 * @param file_path Path to the file.
 * @param rom_offset ROM offset.
 * @param file_offset File offset.
 * @return flashcart_err_t Error code.
 */
flashcart_err_t flashcart_load_file (char *file_path, uint32_t rom_offset, uint32_t file_offset) {
    if ((file_path == NULL) || ((file_offset % FS_SECTOR_SIZE) != 0)) {
        return FLASHCART_ERR_ARGS;
    }

    return flashcart->load_file(file_path, rom_offset, file_offset);
}

/**
 * @brief Load a save file into the flashcart.
 * 
 * @param save_path Path to the save file.
 * @param save_type The save type.
 * @return flashcart_err_t Error code.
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
 * @brief Load the 64DD IPL into the flashcart.
 * 
 * @param ipl_path Path to the IPL file.
 * @param progress Progress callback function.
 * @return flashcart_err_t Error code.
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
 * @brief Load a 64DD disk into the flashcart.
 * 
 * @param disk_path Path to the disk file.
 * @param disk_parameters Pointer to the disk parameters.
 * @return flashcart_err_t Error code.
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
 * @brief Load 64DD disks into the flashcart.
 *
 * @param disk_path Path to the primary disk file.
 * @param disk_parameters Pointer to the disk parameters.
 * @param swap_disk_paths Array of paths to swap disk files.
 * @param swap_disk_count Number of swap disks.
 * @return flashcart_err_t Error code.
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
 * @brief Check whether hardware button state query is supported.
 *
 * @return bool True if supported.
 */
bool flashcart_has_button_state (void) {
    return (flashcart->get_button_state != NULL);
}

/**
 * @brief Get realtime hardware button state.
 *
 * @param pressed Output pointer for button state.
 * @return flashcart_err_t Result code.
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
 * @brief Check whether input voltage readings are supported.
 *
 * @return bool True when supported.
 */
bool flashcart_has_input_voltage (void) {
    return (flashcart->get_input_voltage != NULL);
}

/**
 * @brief Get the realtime input voltage supplied to the flashcart.
 *
 * @param input_voltage_mv Voltage supplied to the flashcart, in millivolts.
 * @return flashcart_err_t Result code.
 */
flashcart_err_t flashcart_get_input_voltage (uint16_t *input_voltage_mv) {
    if (input_voltage_mv == NULL) {
        return FLASHCART_ERR_ARGS;
    }

    if (!flashcart->get_input_voltage) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    return flashcart->get_input_voltage(input_voltage_mv);
}

bool flashcart_has_battery_voltage (void) {
    return flashcart->get_battery_voltage != NULL;
}

flashcart_err_t flashcart_get_battery_voltage (uint16_t *battery_voltage_mv) {
    if (!battery_voltage_mv) {
        return FLASHCART_ERR_ARGS;
    }
    if (!flashcart->get_battery_voltage) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }
    return flashcart->get_battery_voltage(battery_voltage_mv);
}

bool flashcart_has_temperature (void) {
    return flashcart->get_temperature != NULL;
}

flashcart_err_t flashcart_get_temperature (int16_t *temperature_deci_c) {
    if (!temperature_deci_c) {
        return FLASHCART_ERR_ARGS;
    }
    if (!flashcart->get_temperature) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }
    return flashcart->get_temperature(temperature_deci_c);
}

bool flashcart_has_diagnostics (void) {
    return flashcart->get_input_voltage != NULL ||
           flashcart->get_battery_voltage != NULL ||
           flashcart->get_temperature != NULL ||
           flashcart->get_diagnostics != NULL;
}

bool flashcart_has_custom_diagnostics (void) {
    return flashcart->get_diagnostics != NULL;
}

flashcart_err_t flashcart_get_diagnostics (flashcart_diagnostic_t *diagnostics,
                                           size_t capacity, size_t *count) {
    if (count == NULL || (capacity > 0 && diagnostics == NULL)) {
        return FLASHCART_ERR_ARGS;
    }

    *count = 0;
    if (!flashcart->get_diagnostics) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    flashcart_err_t err = flashcart->get_diagnostics(diagnostics, capacity, count);
    if (err != FLASHCART_OK) {
        return err;
    }
    if (*count > capacity) {
        *count = 0;
        return FLASHCART_ERR_INT;
    }

    for (size_t i = 0; i < *count; i++) {
        diagnostics[i].label[sizeof(diagnostics[i].label) - 1] = '\0';
        diagnostics[i].value[sizeof(diagnostics[i].value) - 1] = '\0';
    }
    return FLASHCART_OK;
}

/**
 * @brief Set the next boot mode for the flashcart.
 * 
 * @param boot_mode The boot mode to set.
 * @return flashcart_err_t Error code.
 */
flashcart_err_t flashcart_set_next_boot_mode (flashcart_reboot_mode_t boot_mode) {
    if (!flashcart->set_next_boot_mode) {
        return FLASHCART_ERR_FUNCTION_NOT_SUPPORTED;
    }

    return flashcart->set_next_boot_mode(boot_mode);
}
