/**
 * @file view_load_rom.c
 * @brief N64 ROM 加载界面（全 _T() 多语言版）
 */

#include "../bookkeeping.h"
#include "../cart_load.h"
#include "../datel_codes.h"
#include "../rom_info.h"
#include "../sound.h"
#include "../lang.h"
#include "boot/boot.h"
#include "utils/fs.h"
#include "views.h"
#include "../../libdragon/src/joybus/joybus_rtc.h"
#include <string.h>
#include <stdlib.h>

/* =========================
   静态状态
   ========================= */

static bool show_extra_info_message = false;
static bool show_advanced_info_message = false;
static component_boxart_t *boxart = NULL;
static char *rom_filename = NULL;

/* =========================
   封面图缓存
   ========================= */

static int16_t current_metadata_image_index = 0;

static const file_image_type_t metadata_image_filename_cache[] = {
    IMAGE_BOXART_FRONT,
    IMAGE_BOXART_BACK,
    IMAGE_BOXART_LEFT,
    IMAGE_BOXART_RIGHT,
    IMAGE_BOXART_TOP,
    IMAGE_BOXART_BOTTOM,
    IMAGE_GAMEPAK_FRONT,
    IMAGE_GAMEPAK_BACK
};

static const uint16_t metadata_image_filename_cache_length =
    sizeof(metadata_image_filename_cache) /
    sizeof(metadata_image_filename_cache[0]);

static bool metadata_image_available[
    sizeof(metadata_image_filename_cache) /
    sizeof(metadata_image_filename_cache[0])] = {false};

static bool metadata_images_scanned = false;

/* =========================
   封面扫描
   ========================= */

static void scan_metadata_images(menu_t *menu) {
    if (metadata_images_scanned) return;

    path_t *path = path_init(menu->storage_prefix, "menu/metadata");
    char game_code_path[50];

    if (menu->load.rom_info.game_code[1] == 'E' &&
        menu->load.rom_info.game_code[2] == 'D') {
        char safe_title[21];
        memcpy(safe_title, menu->load.rom_info.title, 20);
        safe_title[20] = '\0';
        snprintf(game_code_path, sizeof(game_code_path),
                 "homebrew/%s", safe_title);
        path_push(path, game_code_path);
    } else {
        snprintf(game_code_path, sizeof(game_code_path),
                 "%c/%c/%c/%c",
                 menu->load.rom_info.game_code[0],
                 menu->load.rom_info.game_code[1],
                 menu->load.rom_info.game_code[2],
                 menu->load.rom_info.game_code[3]);
        path_push(path, game_code_path);
        if (!directory_exists(path_get(path))) {
            path_pop(path);
        }
    }

    bool dir_exists = directory_exists(path_get(path));

    if (dir_exists) {
        char *filenames[] = {
            "boxart_front.png", "boxart_back.png",
            "boxart_left.png", "boxart_right.png",
            "boxart_top.png", "boxart_bottom.png",
            "gamepak_front.png", "gamepak_back.png"
        };
        for (uint16_t i = 0; i < metadata_image_filename_cache_length; i++) {
            path_push(path, filenames[i]);
            metadata_image_available[i] = file_exists(path_get(path));
            path_pop(path);
        }
    } else {
        for (uint16_t i = 0; i < metadata_image_filename_cache_length; i++) {
            metadata_image_available[i] = false;
        }
    }

    debugf("Metadata: Scanned metadata for ROM ID %s. \n", game_code_path);
    path_free(path);
    metadata_images_scanned = true;
}

/* =========================
   格式化函数（全部 _T() 化）
   ========================= */

static const char *format_rom_description(menu_t *menu) {
    if (menu->load.rom_info.meta.short_description &&
        strlen(menu->load.rom_info.meta.short_description) > 0) {
        return menu->load.rom_info.meta.short_description;
    }
    return _T(STR_ROM_DESC_NONE);
}

static char *convert_error_message(rom_err_t err) {
    switch (err) {
        case ROM_ERR_LOAD_IO: return (char *)_T(STR_ROM_ERR_LOAD_IO);
        case ROM_ERR_SAVE_IO: return (char *)_T(STR_ROM_ERR_SAVE_IO);
        case ROM_ERR_NO_FILE: return (char *)_T(STR_ROM_ERR_NO_FILE);
        default: return (char *)_T(STR_ROM_ERR_UNKNOWN);
    }
}

static const char *format_rom_endianness(rom_endianness_t e) {
    switch (e) {
        case ENDIANNESS_BIG: return _T(STR_ROM_ENDIAN_BIG);
        case ENDIANNESS_LITTLE: return _T(STR_ROM_ENDIAN_LITTLE);
        case ENDIANNESS_BYTE_SWAP: return _T(STR_ROM_ENDIAN_BYTE_SWAP);
        default: return _T(STR_ROM_ENDIAN_UNKNOWN);
    }
}

static const char *format_rom_media_type(rom_category_type_t m) {
    switch (m) {
        case N64_CART: return _T(STR_ROM_MEDIA_CART);
        case N64_DISK: return _T(STR_ROM_MEDIA_DISK);
        case N64_CART_EXPANDABLE: return _T(STR_ROM_MEDIA_CART_EXP);
        case N64_DISK_EXPANDABLE: return _T(STR_ROM_MEDIA_DISK_EXP);
        case N64_ALECK64: return _T(STR_ROM_MEDIA_ALECK64);
        default: return _T(STR_ROM_MEDIA_UNKNOWN);
    }
}

static const char *format_rom_destination_market(rom_destination_type_t m) {
    switch (m) {
        case MARKET_JAPANESE_MULTI: return _T(STR_ROM_MARKET_JP_MULTI);
        case MARKET_BRAZILIAN: return _T(STR_ROM_MARKET_BRAZIL);
        case MARKET_CHINESE: return _T(STR_ROM_MARKET_CHINESE);
        case MARKET_GERMAN: return _T(STR_ROM_MARKET_GERMAN);
        case MARKET_NORTH_AMERICA: return _T(STR_ROM_MARKET_NORTH_AMERICA);
        case MARKET_FRENCH: return _T(STR_ROM_MARKET_FRENCH);
        case MARKET_DUTCH: return _T(STR_ROM_MARKET_DUTCH);
        case MARKET_ITALIAN: return _T(STR_ROM_MARKET_ITALIAN);
        case MARKET_JAPANESE: return _T(STR_ROM_MARKET_JAPANESE);
        case MARKET_KOREAN: return _T(STR_ROM_MARKET_KOREAN);
        case MARKET_CANADIAN: return _T(STR_ROM_MARKET_CANADIAN);
        case MARKET_SPANISH: return _T(STR_ROM_MARKET_SPANISH);
        case MARKET_AUSTRALIAN: return _T(STR_ROM_MARKET_AUSTRALIAN);
        case MARKET_SCANDINAVIAN: return _T(STR_ROM_MARKET_SCANDINAVIAN);
        case MARKET_GATEWAY64_NTSC: return _T(STR_ROM_MARKET_GATEWAY_NTSC);
        case MARKET_GATEWAY64_PAL: return _T(STR_ROM_MARKET_GATEWAY_PAL);
        case MARKET_EUROPEAN_BASIC: return _T(STR_ROM_MARKET_EUROPEAN_BASIC);
        case MARKET_OTHER_X: return _T(STR_ROM_MARKET_OTHER_X);
        case MARKET_OTHER_Y: return _T(STR_ROM_MARKET_OTHER_Y);
        case MARKET_OTHER_Z: return _T(STR_ROM_MARKET_OTHER_Z);
        default: return _T(STR_ROM_MARKET_UNKNOWN);
    }
}

static const char *format_rom_save_type(
    rom_save_type_t save_type, bool supports_cpak) {

    switch (save_type) {
        case SAVE_TYPE_NONE:
            return supports_cpak ? _T(STR_ROM_SAVE_NONE_CPAK) : _T(STR_ROM_SAVE_NONE);
        case SAVE_TYPE_EEPROM_4KBIT:
            return supports_cpak ? _T(STR_ROM_SAVE_EEPROM_4K_CPAK) : _T(STR_ROM_SAVE_EEPROM_4K);
        case SAVE_TYPE_EEPROM_16KBIT:
            return supports_cpak ? _T(STR_ROM_SAVE_EEPROM_16K_CPAK) : _T(STR_ROM_SAVE_EEPROM_16K);
        case SAVE_TYPE_SRAM_256KBIT:
            return supports_cpak ? _T(STR_ROM_SAVE_SRAM_256K_CPAK) : _T(STR_ROM_SAVE_SRAM_256K);
        case SAVE_TYPE_SRAM_BANKED:
            return supports_cpak ? _T(STR_ROM_SAVE_SRAM_768K_CPAK) : _T(STR_ROM_SAVE_SRAM_768K);
        case SAVE_TYPE_SRAM_1MBIT:
            return supports_cpak ? _T(STR_ROM_SAVE_SRAM_1M_CPAK) : _T(STR_ROM_SAVE_SRAM_1M);
        case SAVE_TYPE_FLASHRAM_1MBIT:
            return supports_cpak ? _T(STR_ROM_SAVE_FLASHRAM_1M_CPAK) : _T(STR_ROM_SAVE_FLASHRAM_1M);
        case SAVE_TYPE_FLASHRAM_PKST2:
            return supports_cpak ? _T(STR_ROM_SAVE_FLASHRAM_PKST2_CPAK) : _T(STR_ROM_SAVE_FLASHRAM_PKST2);
        default:
            return _T(STR_ROM_SAVE_UNKNOWN);
    }
}

static const char *format_rom_tv_type(rom_tv_type_t tv_type) {
    switch (tv_type) {
        case ROM_TV_TYPE_PAL: return _T(STR_ROM_TV_PAL);
        case ROM_TV_TYPE_NTSC: return _T(STR_ROM_TV_NTSC);
        case ROM_TV_TYPE_MPAL: return _T(STR_ROM_TV_MPAL);
        default: return _T(STR_ROM_TV_UNKNOWN);
    }
}

static const char *format_rom_expansion_pak_info(rom_expansion_pak_t e) {
    switch (e) {
        case EXPANSION_PAK_REQUIRED: return _T(STR_ROM_EXPANSION_REQUIRED);
        case EXPANSION_PAK_RECOMMENDED: return _T(STR_ROM_EXPANSION_RECOMMENDED);
        case EXPANSION_PAK_FAULTY: return _T(STR_ROM_EXPANSION_FAULTY);
        default: return _T(STR_ROM_EXPANSION_NONE);
    }
}

static const char *format_rom_pak_feature_info(bool v) {
    return v ? _T(STR_ROM_PAK_SUPPORTED) : _T(STR_ROM_PAK_UNUSED);
}

static const char *format_cic_type(rom_cic_type_t cic_type) {
    switch (cic_type) {
        case ROM_CIC_TYPE_5101: return _T(STR_ROM_CIC_5101);
        case ROM_CIC_TYPE_5167: return _T(STR_ROM_CIC_5167);
        case ROM_CIC_TYPE_6101: return _T(STR_ROM_CIC_6101);
        case ROM_CIC_TYPE_7102: return _T(STR_ROM_CIC_7102);
        case ROM_CIC_TYPE_x102: return _T(STR_ROM_CIC_x102);
        case ROM_CIC_TYPE_x103: return _T(STR_ROM_CIC_x103);
        case ROM_CIC_TYPE_x105: return _T(STR_ROM_CIC_x105);
        case ROM_CIC_TYPE_x106: return _T(STR_ROM_CIC_x106);
        case ROM_CIC_TYPE_8301: return _T(STR_ROM_CIC_8301);
        case ROM_CIC_TYPE_8302: return _T(STR_ROM_CIC_8302);
        case ROM_CIC_TYPE_8303: return _T(STR_ROM_CIC_8303);
        case ROM_CIC_TYPE_8401: return _T(STR_ROM_CIC_8401);
        case ROM_CIC_TYPE_8501: return _T(STR_ROM_CIC_8501);
        default: return _T(STR_ROM_CIC_UNKNOWN);
    }
}

static const char *format_age_rating(uint32_t age_rating) {
    if (age_rating >= 18) return _T(STR_ROM_AGE_ADULT);
    if (age_rating >= 17) return _T(STR_ROM_AGE_MATURE);
    if (age_rating >= 13) return _T(STR_ROM_AGE_TEEN);
    if (age_rating >= 10) return _T(STR_ROM_AGE_10PLUS);
    if (age_rating > 0) return _T(STR_ROM_AGE_EVERYONE);
    if (age_rating == 0) return _T(STR_ROM_AGE_NONE);
    return _T(STR_ROM_TV_UNKNOWN);
}

/* =========================
   配置覆盖回调
   ========================= */

static void set_cic_type(menu_t *menu, void *arg) {
    rom_cic_type_t cic_type = (rom_cic_type_t)(arg);
    rom_err_t err = rom_config_override_cic_type(
        menu->load.rom_path, &menu->load.rom_info, cic_type);
    if (err != ROM_OK)
        menu_show_error(menu, convert_error_message(err));
    menu->browser.reload = true;
}

static void set_save_type(menu_t *menu, void *arg) {
    rom_save_type_t save_type = (rom_save_type_t)(arg);
    rom_err_t err = rom_config_override_save_type(
        menu->load.rom_path, &menu->load.rom_info, save_type);
    if (err != ROM_OK)
        menu_show_error(menu, convert_error_message(err));
    menu->browser.reload = true;
}

static void set_tv_type(menu_t *menu, void *arg) {
    rom_tv_type_t tv_type = (rom_tv_type_t)(arg);
    rom_err_t err = rom_config_override_tv_type(
        menu->load.rom_path, &menu->load.rom_info, tv_type);
    if (err != ROM_OK)
        menu_show_error(menu, convert_error_message(err));
    menu->browser.reload = true;
}

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
static void set_autoload_type(menu_t *menu, void *arg) {
    (void)arg;
    free(menu->settings.rom_autoload_filename);
    // Save the ROM this screen shows, not the browser's selection. Rebuild the path from the
    // storage prefix first so path_pop() on a ROM in the SD card's root folder does not leave "sd:".
    path_t *rom = path_init(menu->storage_prefix, strip_fs_prefix(path_get(menu->load.rom_path)));
    menu->settings.rom_autoload_filename = strdup(path_last_get(rom));
    path_pop(rom);
    free(menu->settings.rom_autoload_path);
    menu->settings.rom_autoload_path = strdup(strip_fs_prefix(path_get(rom)));
    path_free(rom);
    menu->settings.rom_autoload_enabled = true;
    settings_save(&menu->settings);
    menu->browser.reload = true;
}
#endif

static void set_cheat_option(menu_t *menu, void *arg) {
    if (!is_memory_expanded()) {
        rom_config_setting_set_cheats(
            menu->load.rom_path, &menu->load.rom_info, false);
        menu_show_error(menu, _T(STR_ROM_ERR_EXPANSION_REQUIRED_FOR_CHEATS));
        menu->browser.reload = true;
    } else {
        rom_config_setting_set_cheats(
            menu->load.rom_path, &menu->load.rom_info, (bool)arg);
        menu->browser.reload = true;
    }
}

static void open_datel_code_editor(menu_t *menu, void *arg) {
    (void)arg;
    if (!is_memory_expanded()) {
        rom_config_setting_set_cheats(
            menu->load.rom_path, &menu->load.rom_info, false);
        menu_show_error(menu, _T(STR_ROM_ERR_EXPANSION_REQUIRED_FOR_CHEATS));
        menu->browser.reload = true;
        return;
    }
    menu->next_mode = MENU_MODE_DATEL_CODE_EDITOR;
}

#ifdef FEATURE_PATCHER_GUI_ENABLED
static void set_patcher_option(menu_t *menu, void *arg) {
    rom_config_setting_set_patches(
        menu->load.rom_path, &menu->load.rom_info, (bool)arg);
    menu->browser.reload = true;
}
#endif

static void set_clear_rdram_option(menu_t *menu, void *arg) {
    rom_config_setting_set_clear_rdram(
        menu->load.rom_path, &menu->load.rom_info, (bool)arg);
    menu->browser.reload = true;
}

static void add_favorite(menu_t *menu, void *arg) {
    (void)arg;
    bookkeeping_favorite_add(
        &menu->bookkeeping,
        menu->load.rom_path, NULL, BOOKKEEPING_TYPE_ROM);
}

/* =========================
   封面切换（保留你的新版低内存逻辑）
   ========================= */

static void iterate_metadata_image(menu_t *menu, int direction) {
    scan_metadata_images(menu);
    bool low_memory_mode = !is_memory_expanded();
    int16_t previous_metadata_image_index = current_metadata_image_index;

    int16_t start = current_metadata_image_index;
    int16_t next =
        (current_metadata_image_index + direction +
         metadata_image_filename_cache_length) %
        metadata_image_filename_cache_length;

    while (next != start) {
        if (metadata_image_available[next]) {
            if (low_memory_mode && boxart != NULL) {
                ui_components_boxart_free(boxart);
                boxart = NULL;
            }

            component_boxart_t *new_boxart =
                ui_components_boxart_init(
                    menu->storage_prefix,
                    menu->load.rom_info.game_code,
                    menu->load.rom_info.title,
                    metadata_image_filename_cache[next]);

            if (new_boxart != NULL) {
                if (!low_memory_mode) {
                    ui_components_boxart_free(boxart);
                }
                boxart = new_boxart;
                current_metadata_image_index = next;
                sound_play_effect(SFX_SETTING);
                break;
            } else if (low_memory_mode) {
                if (metadata_image_available[previous_metadata_image_index]) {
                    boxart = ui_components_boxart_init(
                        menu->storage_prefix,
                        menu->load.rom_info.game_code,
                        menu->load.rom_info.title,
                        metadata_image_filename_cache[previous_metadata_image_index]);
                }
                if (boxart == NULL) {
                    menu_show_error(menu, _T(STR_ROM_ERR_BOXART_SWAP_FAILED));
                }
                break;
            }
        }
        next = (next + direction + metadata_image_filename_cache_length) %
               metadata_image_filename_cache_length;
    }
}

/* =========================
   上下文菜单定义（.text = NULL，全部移走）
   ========================= */

static component_context_menu_t set_cic_type_context_menu = {
    .list = {
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_AUTOMATIC },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_6101 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_7102 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_x102 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_x103 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_x105 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_x106 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_5101 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_5167 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_8301 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_8302 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_8303 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_8401 },
        { NULL, set_cic_type, (void *)ROM_CIC_TYPE_8501 },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t set_save_type_context_menu = {
    .list = {
        { NULL, set_save_type, (void *)SAVE_TYPE_AUTOMATIC },
        { NULL, set_save_type, (void *)SAVE_TYPE_NONE },
        { NULL, set_save_type, (void *)SAVE_TYPE_EEPROM_4KBIT },
        { NULL, set_save_type, (void *)SAVE_TYPE_EEPROM_16KBIT },
        { NULL, set_save_type, (void *)SAVE_TYPE_SRAM_256KBIT },
        { NULL, set_save_type, (void *)SAVE_TYPE_SRAM_BANKED },
        { NULL, set_save_type, (void *)SAVE_TYPE_SRAM_1MBIT },
        { NULL, set_save_type, (void *)SAVE_TYPE_FLASHRAM_1MBIT },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t set_tv_type_context_menu = {
    .list = {
        { NULL, set_tv_type, (void *)ROM_TV_TYPE_AUTOMATIC },
        { NULL, set_tv_type, (void *)ROM_TV_TYPE_PAL },
        { NULL, set_tv_type, (void *)ROM_TV_TYPE_NTSC },
        { NULL, set_tv_type, (void *)ROM_TV_TYPE_MPAL },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t set_cheat_options_menu = {
    .list = {
        { NULL, set_cheat_option, (void *)true },
        { NULL, set_cheat_option, (void *)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

#ifdef FEATURE_PATCHER_GUI_ENABLED
static component_context_menu_t set_patcher_options_menu = {
    .list = {
        { NULL, set_patcher_option, (void *)true },
        { NULL, set_patcher_option, (void *)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};
#endif

static component_context_menu_t set_clear_rdram_options_menu = {
    .list = {
        { NULL, set_clear_rdram_option, (void *)true },
        { NULL, set_clear_rdram_option, (void *)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t options_context_menu = {
    .list = {
        { NULL, .submenu = &set_cic_type_context_menu },
        { NULL, .submenu = &set_save_type_context_menu },
        { NULL, .submenu = &set_tv_type_context_menu },
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
        { NULL, set_autoload_type },
#endif
        { NULL, .submenu = &set_cheat_options_menu },
        { NULL, open_datel_code_editor },
#ifdef FEATURE_PATCHER_GUI_ENABLED
        { NULL, .submenu = &set_patcher_options_menu },
#endif
        { NULL, .submenu = &set_clear_rdram_options_menu },
        { NULL, add_favorite },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    if (ui_components_context_menu_process(menu, &options_context_menu))
        return;

    if (menu->actions.enter) {
        menu->load_pending.rom_file = true;
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.options) {
        ui_components_context_menu_show(&options_context_menu);
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.lz_context) {
        show_extra_info_message = !show_extra_info_message;
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.settings) {
        show_advanced_info_message = !show_advanced_info_message;
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.go_right) {
        iterate_metadata_image(menu, 1);
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_left) {
        iterate_metadata_image(menu, -1);
        sound_play_effect(SFX_CURSOR);
    }
}

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);
    ui_components_background_draw();

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (menu->load_pending.rom_file &&
        menu->settings.loading_progress_bar_enabled) {
        ui_components_loader_draw(0.0f, NULL);
    } else {
#endif
        ui_components_layout_draw();

        const char *safe_filename =
            (rom_filename && *rom_filename)
                ? rom_filename : _T(STR_ROM_INFO_UNKNOWN);

        ui_components_main_text_draw(
            STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
            "%s\n%.20s\n", safe_filename, menu->load.rom_info.title
        );

        ui_components_main_text_draw(
            STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\t%.120s\n", format_rom_description(menu)
        );

        ui_components_main_text_draw(
            STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\n\n\n\n\n\n\n\n"
            "%s:\t\t%s\n"
            "%s:\t\t%s\n\n"
            "%s:\t%s\n"
            "%s:\t\t%s\n"
            "%s:\t%s\n\n"
            "%s:\t\t%s\n"
            "%s:\t\t%s\n"
            "%s:\t\t%s\n",
            _T(STR_ROM_SAVE_TYPE),
            format_rom_save_type(
                rom_info_get_save_type(&menu->load.rom_info),
                menu->load.rom_info.features.controller_pak),
            _T(STR_ROM_TV_SYSTEM),
            format_rom_tv_type(
                rom_info_get_tv_type(&menu->load.rom_info)),
            _T(STR_ROM_EXPANSION_PAK),
            format_rom_expansion_pak_info(
                menu->load.rom_info.features.expansion_pak),
            _T(STR_ROM_RUMBLE_PAK),
            format_rom_pak_feature_info(
                menu->load.rom_info.features.rumble_pak),
            _T(STR_ROM_TRANSFER_PAK),
            format_rom_pak_feature_info(
                menu->load.rom_info.features.transfer_pak),
            _T(STR_ROM_CHEATS),
            format_switch(
                menu->load.rom_info.settings.cheats_enabled),
            _T(STR_ROM_PATCHES),
            format_switch(
                menu->load.rom_info.settings.patches_enabled),
            _T(STR_ROM_CLEAR_RDRAM),
            format_switch(
                menu->load.rom_info.settings.clear_rdram_enabled)
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
            "%s\n%s\n",
            _T(STR_ROM_ACT_LOAD), _T(STR_ROM_ACT_BACK)
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
            "%s\n%s\n",
            _T(STR_ROM_ACT_ADVANCED), _T(STR_ROM_ACT_SWITCH_COVER)
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP,
            "%s\n%s\n",
            _T(STR_ROM_ACT_EXTRA_INFO), _T(STR_ROM_ACT_OPTIONS)
        );

        if (boxart != NULL)
            ui_components_boxart_draw(boxart, -1, -1);

        if (show_extra_info_message) {
            ui_components_messagebox_draw(
                "%s\n\n"
                "%s: %.20s\n"
                "%s: %s\n"
                "%s: %s\n"
                "%s: %s\n"
                "%s: %s\n"
                "%s: %s\n"
                "%s: %c%c%c%c\n"
                "%s: %s\n"
                "%s: %s\n"
                "%s: %hhu\n"
                "%s: %s\n\n"
                "%s",
                _T(STR_ROM_EXTRA_INFO_TITLE),
                _T(STR_ROM_TITLE), menu->load.rom_info.title,
                _T(STR_ROM_AGE), format_age_rating(menu->load.rom_info.meta.age_rating),
                _T(STR_ROM_RELEASE_DATE), menu->load.rom_info.meta.release_date ? menu->load.rom_info.meta.release_date : _T(STR_ROM_INFO_UNKNOWN),
                _T(STR_ROM_AUTHOR), menu->load.rom_info.meta.author ? menu->load.rom_info.meta.author : _T(STR_ROM_INFO_UNKNOWN),
                _T(STR_ROM_WEBSITE), menu->load.rom_info.meta.website ? menu->load.rom_info.meta.website : _T(STR_ROM_INFO_UNKNOWN),
                _T(STR_ROM_LICENSE), menu->load.rom_info.meta.osi_license ? menu->load.rom_info.meta.osi_license : _T(STR_ROM_INFO_UNKNOWN),
                _T(STR_ROM_GAME_CODE),
                menu->load.rom_info.game_code[0],
                menu->load.rom_info.game_code[1],
                menu->load.rom_info.game_code[2],
                menu->load.rom_info.game_code[3],
                _T(STR_ROM_MEDIA_TYPE), format_rom_media_type(menu->load.rom_info.category_code),
                _T(STR_ROM_DEST_MARKET), format_rom_destination_market(menu->load.rom_info.destination_code),
                _T(STR_ROM_VERSION), menu->load.rom_info.version,
                _T(STR_ROM_CIC), format_cic_type(rom_info_get_cic_type(&menu->load.rom_info)),
                _T(STR_ROM_ACT_EXTRA_INFO)
            );
        }

        if (show_advanced_info_message) {
            ui_components_messagebox_draw(
                "%s\n\n"
                "%s: 0x%08lX\n"
                "%s: %.1f%c\n"
                "%s: %.2f MHz\n"
                "%s: 0x%016llX\n"
                "%s: %s\n\n"
                "%s",
                _T(STR_ROM_ADVANCED_INFO_TITLE),
                _T(STR_ROM_BOOT_ADDR), menu->load.rom_info.boot_address,
                _T(STR_ROM_SDK_VER), menu->load.rom_info.libultra.version / 10.0f,
                menu->load.rom_info.libultra.revision,
                _T(STR_ROM_CLOCK_RATE), menu->load.rom_info.clock_rate,
                _T(STR_ROM_CHECK_CODE), menu->load.rom_info.check_code,
                _T(STR_ROM_ENDIANNESS), format_rom_endianness(menu->load.rom_info.endianness),
                _T(STR_ROM_ACT_ADVANCED)
            );
        }

        ui_components_context_menu_draw(&options_context_menu);
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    }
#endif

    rdpq_detach_show();
}

/* =========================
   进度回调
   ========================= */

static void draw_progress(float progress) {
    surface_t *d =
        (progress >= 1.0f) ? display_get() : display_try_get();
    if (d) {
        rdpq_attach(d, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, _T(STR_ROM_LOADING));
        rdpq_detach_show();
    }
}

static void draw_creating_save(float progress) {
    surface_t *d = display_get();
    if (d) {
        rdpq_attach(d, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, _T(STR_ROM_CREATING_SAVE));
        rdpq_detach_show();
    }
}

/* =========================
   ROM 加载
   ========================= */

static void load(menu_t *menu) {
    debugf("Load ROM: load function called\n");
    cart_load_err_t err;

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (!menu->settings.loading_progress_bar_enabled)
        err = cart_load_n64_rom_and_save(menu, NULL, NULL);
    else
        err = cart_load_n64_rom_and_save(menu, draw_progress, draw_creating_save);
#else
    err = cart_load_n64_rom_and_save(menu, draw_progress, draw_creating_save);
#endif

    if (err != CART_LOAD_OK) {
        menu_show_error(menu, cart_load_convert_error_message(err));
        return;
    }

    bookkeeping_history_add(&menu->bookkeeping,
        menu->load.rom_path, NULL, BOOKKEEPING_TYPE_ROM);
    menu->next_mode = MENU_MODE_BOOT;

    /* 神游版《动物森林》（BAFC）：模拟 FLASHRAM + 内部 RTC，RTC 运行时启动游戏会卡死，启动前停止 Joybus RTC */
    if (memcmp(menu->load.rom_info.game_code, "BAFC", 4) == 0 && rtc_get_source() == RTC_SOURCE_JOYBUS) {
        joybus_rtc_set_stopped(true);
    }

    menu->boot_params->device_type = BOOT_DEVICE_TYPE_ROM;
    menu->boot_params->detect_cic_seed =
        rom_info_get_cic_seed(&menu->load.rom_info,
                              &menu->boot_params->cic_seed);

    switch (rom_info_get_tv_type(&menu->load.rom_info)) {
        case ROM_TV_TYPE_PAL:
            menu->boot_params->tv_type = BOOT_TV_TYPE_PAL; break;
        case ROM_TV_TYPE_NTSC:
            menu->boot_params->tv_type = BOOT_TV_TYPE_NTSC; break;
        case ROM_TV_TYPE_MPAL:
            menu->boot_params->tv_type = BOOT_TV_TYPE_MPAL; break;
        default:
            menu->boot_params->tv_type = BOOT_TV_TYPE_PASSTHROUGH; break;
    }

    if (is_memory_expanded() &&
        menu->load.rom_info.settings.cheats_enabled) {
        uint32_t tmp_cheats[MAX_CHEAT_CODE_ARRAYLIST_SIZE];
        size_t cheat_item_count =
            generate_enabled_cheats_array(get_cheat_codes(), tmp_cheats);

        if (cheat_item_count > 2) {
            uint32_t *cheats =
                malloc(cheat_item_count * sizeof(uint32_t));
            if (cheats) {
                memcpy(cheats, tmp_cheats,
                       cheat_item_count * sizeof(uint32_t));
                for (size_t i = 0; i + 1 < cheat_item_count; i += 2) {
                    debugf("Cheat %u: Address: 0x%08lX, Value: 0x%08lX\n",
                           i / 2, cheats[i], cheats[i + 1]);
                }
                debugf("Cheats enabled, %u cheats found\n",
                       (unsigned)(cheat_item_count / 2));
                menu->boot_params->cheat_list = cheats;
            } else {
                debugf("Failed to allocate memory for cheat list\n");
                menu->boot_params->cheat_list = NULL;
            }
        } else {
            debugf("Cheats enabled, but no cheats found\n");
            menu->boot_params->cheat_list = NULL;
        }
    } else {
        debugf("Cheats disabled or Expansion Pak not present\n");
        menu->boot_params->cheat_list = NULL;
    }

    menu->boot_params->clear_rdram =
        menu->load.rom_info.settings.clear_rdram_enabled;
}

/* =========================
   资源清理（释放所有 strdup 字符串）
   ========================= */

static void deinit(void) {
    ui_components_boxart_free(boxart);
    boxart = NULL;
    current_metadata_image_index = 0;
    metadata_images_scanned = false;
    for (uint16_t i = 0; i < metadata_image_filename_cache_length; i++)
        metadata_image_available[i] = false;

    /* 释放 text_init 里 strdup 的所有字符串 */
    for (int i = 0; i < 15; i++)
        free((void *)set_cic_type_context_menu.list[i].text);
    for (int i = 0; i < 8; i++)
        free((void *)set_save_type_context_menu.list[i].text);
    for (int i = 0; i < 4; i++)
        free((void *)set_tv_type_context_menu.list[i].text);
    free((void *)set_cheat_options_menu.list[0].text);
    free((void *)set_cheat_options_menu.list[1].text);
#ifdef FEATURE_PATCHER_GUI_ENABLED
    free((void *)set_patcher_options_menu.list[0].text);
    free((void *)set_patcher_options_menu.list[1].text);
#endif
    free((void *)set_clear_rdram_options_menu.list[0].text);
    free((void *)set_clear_rdram_options_menu.list[1].text);

    int oi = 0;
    free((void *)options_context_menu.list[oi++].text); // CIC
    free((void *)options_context_menu.list[oi++].text); // Save
    free((void *)options_context_menu.list[oi++].text); // TV
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    free((void *)options_context_menu.list[oi++].text); // Autoload
#endif
    free((void *)options_context_menu.list[oi++].text); // Cheats
    free((void *)options_context_menu.list[oi++].text); // Datel
#ifdef FEATURE_PATCHER_GUI_ENABLED
    free((void *)options_context_menu.list[oi++].text); // Patches
#endif
    free((void *)options_context_menu.list[oi++].text); // Clear RDRAM
    free((void *)options_context_menu.list[oi++].text); // Favorite
}

/* =========================
   文本初始化
   ========================= */

void view_load_rom_text_init(void) {
    int i = 0;

    /* CIC 子菜单 */
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_AUTO));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_6101));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_7102));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_x102));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_x103));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_x105));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_x106));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_5101));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_5167));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_8301));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_8302));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_8303));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_8401));
    set_cic_type_context_menu.list[i++].text = strdup(_T(STR_ROM_CIC_8501));

    /* 存档子菜单 */
    i = 0;
    set_save_type_context_menu.list[i++].text = strdup(_T(STR_ROM_AUTO));
    set_save_type_context_menu.list[i++].text = strdup(_T(STR_ROM_SAVE_NONE));
    set_save_type_context_menu.list[i++].text = strdup(_T(STR_ROM_SAVE_EEPROM_4K));
    set_save_type_context_menu.list[i++].text = strdup(_T(STR_ROM_SAVE_EEPROM_16K));
    set_save_type_context_menu.list[i++].text = strdup(_T(STR_ROM_SAVE_SRAM_256K));
    set_save_type_context_menu.list[i++].text = strdup(_T(STR_ROM_SAVE_SRAM_768K));
    set_save_type_context_menu.list[i++].text = strdup(_T(STR_ROM_SAVE_SRAM_1M));
    set_save_type_context_menu.list[i++].text = strdup(_T(STR_ROM_SAVE_FLASHRAM_1M));

    /* 电视制式子菜单 */
    i = 0;
    set_tv_type_context_menu.list[i++].text = strdup(_T(STR_ROM_AUTO));
    set_tv_type_context_menu.list[i++].text = strdup(_T(STR_ROM_TV_PAL));
    set_tv_type_context_menu.list[i++].text = strdup(_T(STR_ROM_TV_NTSC));
    set_tv_type_context_menu.list[i++].text = strdup(_T(STR_ROM_TV_MPAL));

    /* 金手指开关 */
    i = 0;
    set_cheat_options_menu.list[i++].text = strdup(_T(STR_SWITCH_ON));
    set_cheat_options_menu.list[i++].text = strdup(_T(STR_SWITCH_OFF));

#ifdef FEATURE_PATCHER_GUI_ENABLED
    i = 0;
    set_patcher_options_menu.list[i++].text = strdup(_T(STR_SWITCH_ON));
    set_patcher_options_menu.list[i++].text = strdup(_T(STR_SWITCH_OFF));
#endif

    /* Clear RDRAM 开关 */
    i = 0;
    set_clear_rdram_options_menu.list[i++].text = strdup(_T(STR_SWITCH_ON));
    set_clear_rdram_options_menu.list[i++].text = strdup(_T(STR_SWITCH_OFF));

    /* 主选项菜单 —— #ifdef 跟 .list 定义完全同步 */
    i = 0;
    options_context_menu.list[i++].text = strdup(_T(STR_ROM_SET_CIC));
    options_context_menu.list[i++].text = strdup(_T(STR_ROM_SET_SAVE));
    options_context_menu.list[i++].text = strdup(_T(STR_ROM_SET_TV));
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    options_context_menu.list[i++].text = strdup(_T(STR_ROM_AUTOLOAD));
#endif
    options_context_menu.list[i++].text = strdup(_T(STR_ROM_CHEATS));
    options_context_menu.list[i++].text = strdup(_T(STR_ROM_DATEL_EDITOR));
#ifdef FEATURE_PATCHER_GUI_ENABLED
    options_context_menu.list[i++].text = strdup(_T(STR_ROM_PATCHES));
#endif
    options_context_menu.list[i++].text = strdup(_T(STR_ROM_CLEAR_RDRAM));
    options_context_menu.list[i++].text = strdup(_T(STR_ROM_ADD_FAVORITE));
}

/* =========================
   视图生命周期
   ========================= */

void view_load_rom_init(menu_t *menu) {
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (!menu->settings.rom_autoload_enabled) {
#endif
        if (menu->load.rom_path) {
            rom_info_free_meta(&menu->load.rom_info);
            path_free(menu->load.rom_path);
        }

        if (menu->load.load_history_id != -1) {
            menu->load.rom_path =
                path_clone(menu->bookkeeping.history_items
                               [menu->load.load_history_id].primary_path);
        } else if (menu->load.load_favorite_id != -1) {
            menu->load.rom_path =
                path_clone(menu->bookkeeping.favorite_items
                               [menu->load.load_favorite_id].primary_path);
        } else {
            menu->load.rom_path =
                path_clone_push(menu->browser.directory,
                                menu->browser.entry->name);
        }

        rom_filename = path_last_get(menu->load.rom_path);
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    }
#endif

    show_extra_info_message = false;
    show_advanced_info_message = false;

    rom_err_t err = rom_config_load(
        menu->load.rom_path, &menu->load.rom_info);
    if (err != ROM_OK) {
        rom_info_free_meta(&menu->load.rom_info);
        path_free(menu->load.rom_path);
        menu->load.rom_path = NULL;
        menu->load.load_history_id = -1;
        menu->load.load_favorite_id = -1;
        menu_show_error(menu, convert_error_message(err));
        return;
    }

    if (!is_memory_expanded()) {
        menu->load.rom_info.settings.cheats_enabled = false;
    }

    if (menu->load.rom_info.meta.size_limit_exceeded) {
        menu_show_error(menu, _T(STR_ROM_ERR_META_SKIPPED));
    }

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (!menu->settings.rom_autoload_enabled) {
#endif
        current_metadata_image_index = 0;
        boxart = ui_components_boxart_init(
            menu->storage_prefix,
            menu->load.rom_info.game_code,
            menu->load.rom_info.title,
            IMAGE_BOXART_FRONT);

        ui_components_context_menu_init(&options_context_menu);
        ui_components_context_menu_init(&set_cic_type_context_menu);
        ui_components_context_menu_init(&set_save_type_context_menu);
        ui_components_context_menu_init(&set_tv_type_context_menu);
        ui_components_context_menu_init(&set_cheat_options_menu);
#ifdef FEATURE_PATCHER_GUI_ENABLED
        ui_components_context_menu_init(&set_patcher_options_menu);
#endif
        ui_components_context_menu_init(&set_clear_rdram_options_menu);

        view_load_rom_text_init();
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    }
#endif
}

void view_load_rom_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);

    if (menu->load_pending.rom_file) {
        menu->load_pending.rom_file = false;
        load(menu);
    }

    if (menu->next_mode != MENU_MODE_LOAD_ROM &&
        menu->next_mode != MENU_MODE_DATEL_CODE_EDITOR) {
        menu->load.load_history_id = -1;
        menu->load.load_favorite_id = -1;
        deinit();
    }
}