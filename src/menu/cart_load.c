/**
 * @file cart_load.c
 * @brief Cart loading functions
 * @ingroup menu
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <rdk.h>
#include <miniz.h>
#include "cart_load.h"
#include "ini_parser.h"
#include "path.h"
#include "utils/fs.h"
#include "utils/utils.h"

#ifndef DDIPL_LOCATION
#define DDIPL_LOCATION          "/menu/64ddipl"
#endif
#ifndef EMU_LOCATION
#define EMU_LOCATION            "/menu/emulators"
#endif
#ifndef EMU_CONFIG
#define EMU_CONFIG              "/menu/emulators.ini"
#endif

/**
 * @brief Check if the 64DD is connected.
 * 
 * @return true if the 64DD is connected, false otherwise.
 */
bool is_64dd_connected (void) {
    bool is_64dd_io_present = ((io_read(0x05000540) & 0x0000FFFF) == 0x0000);
    bool is_64dd_ipl_present = (io_read(0x06001010) == 0x2129FFF8);
    return (is_64dd_io_present || is_64dd_ipl_present);
}

/**
 * @brief Create the saves subdirectory.
 * 
 * @param path Pointer to the path structure.
 * @return true if an error occurred, false otherwise.
 */
static bool create_saves_subdirectory (path_t *path) {
    path_t *save_folder_path = path_clone(path);
    path_pop(save_folder_path);
    path_push(save_folder_path, SAVE_DIRECTORY_NAME);
    bool error = directory_create(path_get(save_folder_path));
    path_free(save_folder_path);
    return error;
}

/**
 * @brief Convert the ROM save type to the flashcart save type.
 * 
 * @param save_type The ROM save type.
 * @return flashcart_save_type_t The flashcart save type.
 */
static flashcart_save_type_t convert_save_type (rom_save_type_t save_type) {
    switch (save_type) {
        case SAVE_TYPE_EEPROM_4KBIT: return FLASHCART_SAVE_TYPE_EEPROM_4KBIT;
        case SAVE_TYPE_EEPROM_16KBIT: return FLASHCART_SAVE_TYPE_EEPROM_16KBIT;
        case SAVE_TYPE_SRAM_256KBIT: return FLASHCART_SAVE_TYPE_SRAM_256KBIT;
        case SAVE_TYPE_SRAM_BANKED: return FLASHCART_SAVE_TYPE_SRAM_BANKED;
        case SAVE_TYPE_SRAM_1MBIT: return FLASHCART_SAVE_TYPE_SRAM_1MBIT;
        case SAVE_TYPE_FLASHRAM_1MBIT: return FLASHCART_SAVE_TYPE_FLASHRAM_1MBIT;
        case SAVE_TYPE_FLASHRAM_PKST2: return FLASHCART_SAVE_TYPE_FLASHRAM_PKST2;
        default: return FLASHCART_SAVE_TYPE_NONE;
    }
}

static path_t *create_patch_save_path(path_t *patch_path, path_t *rom_path) {
    mz_ulong identity = mz_crc32(0, NULL, 0);
    identity = mz_crc32(identity, (const uint8_t *)path_get(rom_path), strlen(path_get(rom_path)));
    identity = mz_crc32(identity, (const uint8_t *)path_get(patch_path), strlen(path_get(patch_path)));

    const char *patch_filename = path_last_get(patch_path);
    const char *extension = strrchr(patch_filename, '.');
    size_t stem_length = extension ? (size_t)(extension - patch_filename) : strlen(patch_filename);
    size_t max_stem_length = 255 - 1 - 8 - 5;
    if (stem_length > max_stem_length) stem_length = max_stem_length;
    while (stem_length > 0 && (patch_filename[stem_length] & 0xC0) == 0x80) {
        stem_length--;
    }

    char save_filename[256];
    snprintf(
        save_filename,
        sizeof(save_filename),
        "%.*s-%08lX.sav",
        (int)stem_length,
        patch_filename,
        (unsigned long)identity
    );

    path_t *save_path = path_clone(patch_path);
    path_pop(save_path);
    path_push(save_path, save_filename);
    return save_path;
}

/**
 * @brief Convert the cart load error code to a human-readable message.
 * 
 * @param err The cart load error code.
 * @return char* The error message.
 */
char *cart_load_convert_error_message (cart_load_err_t err) {
    switch (err) {
        case CART_LOAD_OK: return "Cart load OK";
        case CART_LOAD_ERR_ROM_LOAD_FAIL: return "Error occured during ROM loading";
        case CART_LOAD_ERR_SAVE_LOAD_FAIL: return "Error occured during save loading";
        case CART_LOAD_ERR_BOOT_MODE_FAIL: return "Error occured during boot mode setting";
        case CART_LOAD_ERR_64DD_PRESENT: return "64DD accessory is connected to the N64";
        case CART_LOAD_ERR_64DD_IPL_NOT_FOUND: return "Required 64DD IPL file was not found";
        case CART_LOAD_ERR_64DD_IPL_LOAD_FAIL: return "Error occurred during 64DD IPL loading";
        case CART_LOAD_ERR_64DD_DISK_LOAD_FAIL: return "Error occurred during 64DD disk loading";
        case CART_LOAD_ERR_EMU_NOT_FOUND: return "Required emulator file was not found";
        case CART_LOAD_ERR_EMU_LOAD_FAIL: return "Error occurred during emulator ROM loading";
        case CART_LOAD_ERR_EMU_ROM_LOAD_FAIL: return "Error occurred during emulated ROM loading";
        case CART_LOAD_ERR_EMU_FILE_OFFSET_INVALID: return "Invalid emulator file_offset in emulators.ini";
        case CART_LOAD_ERR_CREATE_SAVES_SUBDIR_FAIL: return "Couldn't create saves subdirectory";
        case CART_LOAD_ERR_EXP_PAK_NOT_FOUND: return "Mandatory Expansion Pak accessory was not found";
        case CART_LOAD_ERR_FUNCTION_NOT_SUPPORTED: return "Your flashcart doesn't support required functionality";
        default: return "Unknown error [CART_LOAD]";
    }
}

/**
 * @brief Load an N64 ROM and its save file.
 * 
 * @param menu Pointer to the menu structure.
 * @param progress Progress callback function.
 * @return cart_load_err_t Error code.
 */
cart_load_err_t cart_load_n64_rom(menu_t *menu, flashcart_progress_callback_t progress) {
    bool byte_swap = (menu->load.rom_info.endianness == ENDIANNESS_BYTE_SWAP);
    menu->flashcart_err = flashcart_load_rom(path_get(menu->load.rom_path), byte_swap, progress);
    if (menu->flashcart_err != FLASHCART_OK) {
        return CART_LOAD_ERR_ROM_LOAD_FAIL;
    }
    return CART_LOAD_OK;
}

cart_load_err_t cart_load_n64_save(
    menu_t *menu,
    flashcart_progress_callback_t save_progress,
    path_t *save_identity_path
) {
    path_t *path = path_clone(menu->load.rom_path);
    flashcart_save_type_t save_type = convert_save_type(rom_info_get_save_type(&menu->load.rom_info));
    if (save_identity_path) {
        path_free(path);
        path = create_patch_save_path(save_identity_path, menu->load.rom_path);
    } else {
        path_ext_replace(path, "sav");
    }
    if (menu->settings.use_saves_folder) {
        if ((save_type != FLASHCART_SAVE_TYPE_NONE) && create_saves_subdirectory(path)) {
            path_free(path);
            return CART_LOAD_ERR_CREATE_SAVES_SUBDIR_FAIL;
        }
        path_push_subdir(path, SAVE_DIRECTORY_NAME);
    }

    if (save_progress && save_type != FLASHCART_SAVE_TYPE_NONE && !file_exists(path_get(path))) {
        save_progress(1.0f);
    }

    menu->flashcart_err = flashcart_load_save(path_get(path), save_type);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_SAVE_LOAD_FAIL;
    }

#ifndef FEATURE_AUTOLOAD_ROM_ENABLED
    if (menu->settings.rom_fast_reboot_enabled) {
        if (!flashcart_has_feature(FLASHCART_FEATURE_ROM_REBOOT_FAST)) {
            return CART_LOAD_ERR_FUNCTION_NOT_SUPPORTED;
        }
        menu->flashcart_err = flashcart_set_next_boot_mode(FLASHCART_REBOOT_MODE_ROM);
        if (menu->flashcart_err != FLASHCART_OK) {
            path_free(path);
            return CART_LOAD_ERR_BOOT_MODE_FAIL;
        }
    }
#endif

    path_free(path);

    return CART_LOAD_OK;
}

cart_load_err_t cart_load_n64_rom_and_save (
    menu_t *menu,
    flashcart_progress_callback_t progress,
    flashcart_progress_callback_t save_progress,
    path_t *save_identity_path
) {
    cart_load_err_t err = cart_load_n64_rom(menu, progress);
    if (err != CART_LOAD_OK) return err;
    return cart_load_n64_save(menu, save_progress, save_identity_path);
}

/**
 * @brief Load the 64DD IPL and disk.
 * 
 * @param menu Pointer to the menu structure.
 * @param progress Progress callback function.
 * @return cart_load_err_t Error code.
 */
cart_load_err_t cart_load_64dd_ipl_and_disks (menu_t *menu, flashcart_progress_callback_t progress) {
    if (!flashcart_has_feature(FLASHCART_FEATURE_64DD)) {
        return CART_LOAD_ERR_FUNCTION_NOT_SUPPORTED;
    }

    if (is_64dd_connected()) {
        return CART_LOAD_ERR_64DD_PRESENT;
    }

    if (!is_memory_expanded()) {
        return CART_LOAD_ERR_EXP_PAK_NOT_FOUND;
    }

    path_t *path = path_init(menu->storage_prefix, DDIPL_LOCATION);
    flashcart_disk_parameters_t disk_parameters;

    disk_parameters.development_drive = (menu->load.disk_slots.primary.disk_info.region == DISK_REGION_DEVELOPMENT);
    disk_parameters.disk_type = menu->load.disk_slots.primary.disk_info.disk_type;
    memcpy(disk_parameters.bad_system_area_lbas, menu->load.disk_slots.primary.disk_info.bad_system_area_lbas, sizeof(disk_parameters.bad_system_area_lbas));
    memcpy(disk_parameters.defect_tracks, menu->load.disk_slots.primary.disk_info.defect_tracks, sizeof(disk_parameters.defect_tracks));

    switch (menu->load.disk_slots.primary.disk_info.region) {
        case DISK_REGION_DEVELOPMENT:
            path_push(path, "NDXJ0.n64");
            break;
        case DISK_REGION_JAPANESE:
            path_push(path, "NDDJ2.n64");
            break;
        case DISK_REGION_USA:
            path_push(path, "NDDE0.n64");
            break;
    }

    if (!file_exists(path_get(path))) {
        path_free(path);
        return CART_LOAD_ERR_64DD_IPL_NOT_FOUND;
    }

    menu->flashcart_err = flashcart_load_64dd_ipl(path_get(path), progress);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_64DD_IPL_LOAD_FAIL;
    }

    path_free(path);

    int swap_disk_count = 0;
    char *swap_disk_paths[3];
    for (int i = 0; i < 3; i++) {
        if (menu->load.disk_slots.swap_slot[i].disk_path) {
            swap_disk_paths[swap_disk_count++] = path_get(menu->load.disk_slots.swap_slot[i].disk_path);
        }
    }

    if (swap_disk_count > 0) {
        menu->flashcart_err = flashcart_load_64dd_disks(path_get(menu->load.disk_slots.primary.disk_path), &disk_parameters, swap_disk_paths, swap_disk_count);
    } else {
        menu->flashcart_err = flashcart_load_64dd_disk(path_get(menu->load.disk_slots.primary.disk_path), &disk_parameters);
    }
    if (menu->flashcart_err != FLASHCART_OK) {
        return CART_LOAD_ERR_64DD_DISK_LOAD_FAIL;
    }

    return CART_LOAD_OK;
}

/** @brief Parse a non-negative byte count in decimal or hexadecimal. */
static bool parse_emulator_file_offset (const char *value, uint32_t *offset) {
    // Reject signs, whitespace, partial numbers and overflow before narrowing.
    if (value[0] < '0' || value[0] > '9') {
        return false;
    }
    int base = (value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) ? 16 : 10;
    char *end = NULL;
    errno = 0;
    unsigned long long parsed = strtoull(value, &end, base);
    if (errno == ERANGE || end == value || *end != '\0' || parsed > UINT32_MAX) {
        return false;
    }
    *offset = (uint32_t) parsed;
    return true;
}

/**
 * @brief Load an emulator and its ROM.
 * 
 * @param menu Pointer to the menu structure.
 * @param emu_type The type of emulator to load.
 * @param progress Progress callback function.
 * @return cart_load_err_t Error code.
 */
cart_load_err_t cart_load_emulator (menu_t *menu, cart_load_emu_type_t emu_type, flashcart_progress_callback_t progress) {
    path_t *path = path_init(menu->storage_prefix, EMU_LOCATION);

    flashcart_save_type_t save_type = FLASHCART_SAVE_TYPE_NONE;
    uint32_t emulated_rom_offset = 0x200000;
    uint32_t emulated_file_offset = 0;
    bool automatic_file_offset = true;

    const char *emu_section = NULL;
    const char *default_rom_filename = NULL;

    switch (emu_type) {
        case CART_LOAD_EMU_TYPE_NES:
            emu_section = "nes";
            default_rom_filename = "neon64bu.rom";
            // Tested against Neon 64 v1.2, v0.3 and v2
            save_type = FLASHCART_SAVE_TYPE_SRAM_1MBIT;
            break;
        case CART_LOAD_EMU_TYPE_SNES:
            emu_section = "snes";
            default_rom_filename = "sodium64.z64";
            save_type = FLASHCART_SAVE_TYPE_SRAM_256KBIT;
            break;
        case CART_LOAD_EMU_TYPE_GAMEBOY:
            emu_section = "gb";
            default_rom_filename = "gb.v64";
            // TODO: Saves might be less problematic by using the FAKE type.
            save_type = FLASHCART_SAVE_TYPE_FLASHRAM_1MBIT; //FLASHCART_SAVE_TYPE_FLASHRAM_FAKE;
            break;
        case CART_LOAD_EMU_TYPE_GAMEBOY_COLOR:
            emu_section = "gbc";
            default_rom_filename = "gbc.v64";
            // TODO: Saves might be less problematic by using the FAKE type.
            save_type = FLASHCART_SAVE_TYPE_FLASHRAM_1MBIT; //FLASHCART_SAVE_TYPE_FLASHRAM_FAKE;
            break;
        case CART_LOAD_EMU_TYPE_SEGA_GENERIC_8BIT:
            emu_section = "sega8bit";
            default_rom_filename = "smsPlus64.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
        case CART_LOAD_EMU_TYPE_FAIRCHILD_CHANNELF:
            emu_section = "channelf";
            default_rom_filename = "Press-F.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
        case CART_LOAD_EMU_TYPE_SINCLAIR_ZXSPECTRUM:
            emu_section = "zxspectrum";
            default_rom_filename = "zx-spectrum.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
        case CART_LOAD_EMU_TYPE_MICROSOFT_MSX:
            emu_section = "msx";
            default_rom_filename = "msx.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
        case CART_LOAD_EMU_TYPE_DEV:
            emu_section = "dev";
            default_rom_filename = "dev_emu.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
    }

    // Apply per-emulator overrides from sd:/menu/emulators.ini if present
    if (emu_section) {
        path_t *cfg_path = path_init(menu->storage_prefix, EMU_CONFIG);
        ini_t *cfg = ini_load(path_get(cfg_path));
        path_free(cfg_path);
        if (cfg) {
            const char *rom_override = ini_get_string(cfg, emu_section, "rom", default_rom_filename);
            char rom_filename_buf[256];
            strncpy(rom_filename_buf, rom_override, sizeof(rom_filename_buf) - 1);
            rom_filename_buf[sizeof(rom_filename_buf) - 1] = '\0';
            path_push(path, rom_filename_buf);
            int save_type_override = ini_get_int(cfg, emu_section, "save_type", (int) save_type);
            if (save_type_override >= FLASHCART_SAVE_TYPE_NONE && save_type_override < __FLASHCART_SAVE_TYPE_END) {
                save_type = (flashcart_save_type_t) save_type_override;
            }
            const char *rom_offset_str = ini_get_string(cfg, emu_section, "rom_offset", NULL);
            if (rom_offset_str) {
                char *end = NULL;
                unsigned long parsed = strtoul(rom_offset_str, &end, 0);
                if (end != rom_offset_str && *end == '\0') {
                    emulated_rom_offset = (uint32_t) parsed;
                }
            }
            bool file_offset_truncated = false;
            const char *file_offset_str = ini_get_string_checked(cfg, emu_section, "file_offset", NULL,
                                                                  &file_offset_truncated);
            bool explicit_file_offset = file_offset_str && strcmp(file_offset_str, "auto") != 0;
            if (file_offset_truncated ||
                (explicit_file_offset && !parse_emulator_file_offset(file_offset_str, &emulated_file_offset))) {
                ini_free(cfg);
                path_free(path);
                return CART_LOAD_ERR_EMU_FILE_OFFSET_INVALID;
            }
            if (explicit_file_offset) {
                automatic_file_offset = false;
            }
            ini_free(cfg);
        } else {
            char default_buf[256];
            strncpy(default_buf, default_rom_filename, sizeof(default_buf) - 1);
            default_buf[sizeof(default_buf) - 1] = '\0';
            path_push(path, default_buf);
        }
    }

    if (!file_exists(path_get(path))) {
        path_free(path);
        return CART_LOAD_ERR_EMU_NOT_FOUND;
    }

    path_t *game_path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
    int64_t game_size = file_get_size(path_get(game_path));
    if (game_size <= 0 || (uint64_t) game_size > UINT32_MAX) {
        path_free(game_path);
        path_free(path);
        return CART_LOAD_ERR_EMU_ROM_LOAD_FAIL;
    }

    // Preserve Sodium64's automatic copier-header detection by default.
    if (automatic_file_offset && emu_type == CART_LOAD_EMU_TYPE_SNES) {
        emulated_file_offset = ((game_size & 0x3FF) == 0x200) ? 0x200 : 0;
    }

    // The backends subtract the file offset from the file size. Validate
    // before loading either ROM so an invalid override cannot underflow
    // the subtraction or leave an empty game payload. The shared dispatcher
    // requires sector-aligned source offsets for every flashcart backend.
    if (emulated_file_offset >= (uint64_t) game_size || (emulated_file_offset % FS_SECTOR_SIZE) != 0) {
        path_free(game_path);
        path_free(path);
        return CART_LOAD_ERR_EMU_FILE_OFFSET_INVALID;
    }

    menu->flashcart_err = flashcart_load_rom(path_get(path), false, progress);
    path_free(path);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(game_path);
        return CART_LOAD_ERR_EMU_LOAD_FAIL;
    }

    path = game_path;

    menu->flashcart_err = flashcart_load_file(path_get(path), emulated_rom_offset, emulated_file_offset);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_EMU_ROM_LOAD_FAIL;
    }

    path_ext_replace(path, "sav");
    if (menu->settings.use_saves_folder) {
        if ((save_type != FLASHCART_SAVE_TYPE_NONE) && create_saves_subdirectory(path)) {
            path_free(path);
            return CART_LOAD_ERR_CREATE_SAVES_SUBDIR_FAIL;
        }
        path_push_subdir(path, SAVE_DIRECTORY_NAME);
    }

    menu->flashcart_err = flashcart_load_save(path_get(path), save_type);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_SAVE_LOAD_FAIL;
    }

    path_free(path);

    return CART_LOAD_OK;
}
