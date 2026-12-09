#include "boot/boot.h"
#include "../cart_load.h"
#include "../rom_patch_info.h"
#include "../sound.h"
#include "utils/fs.h"
#include "views.h"

static bool load_pending;
static bool show_expansion_pak_warning;

static int find_menu_item_index_by_arg(const component_context_menu_t *menu, void *target_arg) {
    for (int i = 0; menu->list[i].text != NULL; i++) {
        if (menu->list[i].arg == target_arg) return i;
    }
    return 0;
}

static int get_cic_selection(menu_t *menu);
static int get_save_selection(menu_t *menu);
static int get_tv_selection(menu_t *menu);
static int get_clear_rdram_selection(menu_t *menu);

static void set_cic_type(menu_t *menu, void *arg) {
    rom_err_t err = rom_config_override_cic_type(
        menu->load.rom_patch_path,
        &menu->load.rom_info,
        (rom_cic_type_t)arg
    );
    if (err != ROM_OK) menu_show_error(menu, "Couldn't save patch CIC override");
}

static void set_save_type(menu_t *menu, void *arg) {
    rom_err_t err = rom_config_override_save_type(
        menu->load.rom_patch_path,
        &menu->load.rom_info,
        (rom_save_type_t)arg
    );
    if (err != ROM_OK) menu_show_error(menu, "Couldn't save patch save-type override");
}

static void set_tv_type(menu_t *menu, void *arg) {
    rom_err_t err = rom_config_override_tv_type(
        menu->load.rom_patch_path,
        &menu->load.rom_info,
        (rom_tv_type_t)arg
    );
    if (err != ROM_OK) menu_show_error(menu, "Couldn't save patch TV override");
}

static void set_clear_rdram(menu_t *menu, void *arg) {
    rom_err_t err = rom_config_setting_set_clear_rdram(
        menu->load.rom_patch_path,
        &menu->load.rom_info,
        (bool)arg
    );
    if (err != ROM_OK) menu_show_error(menu, "Couldn't save patch RDRAM override");
}

static void add_favorite(menu_t *menu, void *arg) {
    (void)arg;
    bookkeeping_favorite_add(
        &menu->bookkeeping,
        menu->load.rom_patch_path,
        menu->load.rom_path,
        BOOKKEEPING_TYPE_PATCH
    );
}

static component_context_menu_t set_cic_type_context_menu = {
    .get_default_selection = get_cic_selection,
    .list = {
        {.text = "Automatic", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_AUTOMATIC},
        {.text = "CIC-6101", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_6101},
        {.text = "CIC-7102", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_7102},
        {.text = "CIC-6102 / 7101", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_x102},
        {.text = "CIC-6103 / 7103", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_x103},
        {.text = "CIC-6105 / 7105", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_x105},
        {.text = "CIC-6106 / 7106", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_x106},
        {.text = "Aleck64 CIC-5101", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_5101},
        {.text = "64DD CIC-5167", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_5167},
        {.text = "NDDJ0 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8301},
        {.text = "NDDJ1 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8302},
        {.text = "NDDJ2 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8303},
        {.text = "NDXJ0 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8401},
        {.text = "NDDE0 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8501},
        COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_save_type_context_menu = {
    .get_default_selection = get_save_selection,
    .list = {
        {.text = "Automatic", .action = set_save_type, .arg = (void *)SAVE_TYPE_AUTOMATIC},
        {.text = "None", .action = set_save_type, .arg = (void *)SAVE_TYPE_NONE},
        {.text = "EEPROM 4kbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_EEPROM_4KBIT},
        {.text = "EEPROM 16kbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_EEPROM_16KBIT},
        {.text = "SRAM 256kbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_SRAM_256KBIT},
        {.text = "SRAM 768kbit / 3 banks", .action = set_save_type, .arg = (void *)SAVE_TYPE_SRAM_BANKED},
        {.text = "SRAM 1Mbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_SRAM_1MBIT},
        {.text = "FlashRAM 1Mbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_FLASHRAM_1MBIT},
        COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_tv_type_context_menu = {
    .get_default_selection = get_tv_selection,
    .list = {
        {.text = "Automatic", .action = set_tv_type, .arg = (void *)ROM_TV_TYPE_AUTOMATIC},
        {.text = "PAL", .action = set_tv_type, .arg = (void *)ROM_TV_TYPE_PAL},
        {.text = "NTSC", .action = set_tv_type, .arg = (void *)ROM_TV_TYPE_NTSC},
        {.text = "MPAL", .action = set_tv_type, .arg = (void *)ROM_TV_TYPE_MPAL},
        COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_clear_rdram_context_menu = {
    .get_default_selection = get_clear_rdram_selection,
    .list = {
        {.text = "Enabled", .action = set_clear_rdram, .arg = (void *)true},
        {.text = "Disabled", .action = set_clear_rdram, .arg = (void *)false},
        COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t patch_options_context_menu = { .list = {
    {.text = "Set CIC Type", .submenu = &set_cic_type_context_menu},
    {.text = "Set Save Type", .submenu = &set_save_type_context_menu},
    {.text = "Set TV Type", .submenu = &set_tv_type_context_menu},
    {.text = "Clear RDRAM on boot", .submenu = &set_clear_rdram_context_menu},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t rom_patch_options_context_menu = { .list = {
    {.text = "Set CIC Type", .submenu = &set_cic_type_context_menu},
    {.text = "Set Save Type", .submenu = &set_save_type_context_menu},
    {.text = "Set TV Type", .submenu = &set_tv_type_context_menu},
    {.text = "Clear RDRAM on boot", .submenu = &set_clear_rdram_context_menu},
    {.text = "Add to favorites", .action = add_favorite},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t *get_options_context_menu(menu_t *menu) {
    return menu->load.rom_patch_rom_selected
        ? &rom_patch_options_context_menu
        : &patch_options_context_menu;
}

static int get_cic_selection(menu_t *menu) {
    return menu->load.rom_info.boot_override.cic
        ? find_menu_item_index_by_arg(
            &set_cic_type_context_menu,
            (void *)menu->load.rom_info.boot_override.cic_type
        )
        : 0;
}

static int get_save_selection(menu_t *menu) {
    return menu->load.rom_info.boot_override.save
        ? find_menu_item_index_by_arg(
            &set_save_type_context_menu,
            (void *)menu->load.rom_info.boot_override.save_type
        )
        : 0;
}

static int get_tv_selection(menu_t *menu) {
    return menu->load.rom_info.boot_override.tv
        ? find_menu_item_index_by_arg(
            &set_tv_type_context_menu,
            (void *)menu->load.rom_info.boot_override.tv_type
        )
        : 0;
}

static int get_clear_rdram_selection(menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_clear_rdram_context_menu,
        (void *)menu->load.rom_info.settings.clear_rdram_enabled
    );
}

static char *convert_error_message(rom_patch_err_t err) {
    switch (err) {
        case ROM_PATCH_ERR_NO_FILE: return "Couldn't open patch file";
        case ROM_PATCH_ERR_INVALID: return "Patch file is invalid or malformed";
        case ROM_PATCH_ERR_MISMATCH: return "Patch does not match the selected ROM";
        case ROM_PATCH_ERR_UNSUPPORTED: return "Patch type or source ROM format is not supported";
        case ROM_PATCH_ERR_IO: return "Couldn't patch loaded ROM";
        case ROM_PATCH_ERR_TOO_LARGE: return "ROM is too large to patch";
        default: return "Unknown patch error";
    }
}

static void draw_progress(float progress) {
    sound_poll();
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Loading ROM...");
        rdpq_detach_show();
    }
}

static void draw_creating_save(float progress) {
    sound_poll();
    surface_t *display = display_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Creating initial save file...");
        rdpq_detach_show();
    }
}

static void draw_applying_patch(float progress) {
    sound_poll();
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Applying ROM patch...");
        rdpq_detach_show();
    }
}

static void draw_checking_patch(float progress) {
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Checking patch compatibility...");
        rdpq_detach_show();
    }
}

static void process(menu_t *menu) {
    if (ui_components_context_menu_process(menu, get_options_context_menu(menu))) return;
    if (show_expansion_pak_warning) {
        if (menu->actions.enter) {
            show_expansion_pak_warning = false;
            load_pending = true;
        } else if (menu->actions.back) {
            show_expansion_pak_warning = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (menu->actions.enter) {
        if (!menu->load.rom_patch_path) {
            sound_play_effect(SFX_ERROR);
            menu_show_error(menu, "Select a patch from the browser first");
            return;
        }
        if (!menu->load.rom_patch_rom_selected) {
            menu->load.rom_patch_selecting_rom = true;
            menu->next_mode = MENU_MODE_BROWSER;
            return;
        }
        if (!menu->load.rom_path) {
            sound_play_effect(SFX_ERROR);
            menu_show_error(menu, "Choose a ROM before applying this patch");
            return;
        }
        if (menu->load.rom_info.features.expansion_pak == EXPANSION_PAK_REQUIRED &&
            !is_memory_expanded()) {
            show_expansion_pak_warning = true;
            sound_play_effect(SFX_ERROR);
        } else {
            load_pending = true;
        }
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        if (menu->load.rom_patch_rom_selected) {
            menu->load.rom_patch_rom_selected = false;
            menu->load.rom_patch_selecting_rom = true;
            menu->next_mode = MENU_MODE_BROWSER;
        } else {
            path_free(menu->load.rom_patch_path);
            menu->load.rom_patch_path = NULL;
            menu->load.rom_patch_selecting_rom = false;
            menu->next_mode = MENU_MODE_BROWSER;
        }
    } else if (menu->actions.options) {
        ui_components_context_menu_show(get_options_context_menu(menu));
        sound_play_effect(SFX_SETTING);
    }
}

static void draw(menu_t *menu, surface_t *display) {
    rdpq_attach(display, NULL);
    ui_components_background_draw();

    if (load_pending) {
        ui_components_loader_draw(0.0f, NULL);
    } else {
        ui_components_layout_draw();
        if (menu->load.rom_patch_rom_selected && menu->load.rom_path) {
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_CENTER,
                VALIGN_TOP,
                "Apply ROM Patch?\n\n%s",
                path_last_get(menu->load.rom_patch_path)
            );
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT,
                VALIGN_TOP,
                "\n\n\n\n\n ROM: %s",
                path_last_get(menu->load.rom_path)
            );
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT,
                VALIGN_TOP,
                "A: Apply and boot\nB: Choose another ROM"
            );
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_RIGHT,
                VALIGN_TOP,
                "R: Options"
            );
        } else {
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_CENTER,
                VALIGN_TOP,
                "Choose an N64 ROM to patch\n\n%s",
                menu->load.rom_patch_path ? path_last_get(menu->load.rom_patch_path) : ""
            );
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT,
                VALIGN_TOP,
                "A: Choose ROM\nB: Cancel"
            );
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_RIGHT,
                VALIGN_TOP,
                "R: Options"
            );
        }
        if (show_expansion_pak_warning) {
            ui_components_messagebox_draw(
                "This ROM requires an Expansion Pak\n"
                "which was not detected.\n\n"
                "It may not run correctly without one.\n\n"
                "A: Continue anyway, B: Cancel\n"
            );
        }
        ui_components_context_menu_draw(get_options_context_menu(menu));
    }

    rdpq_detach_show();
}

static void load(menu_t *menu) {
    sound_suspend_for_rom_load();
    rom_patch_err_t preflight_err = ROM_PATCH_OK;
    rom_patch_bps_validation_t bps_validation;
    rom_patch_ups_validation_t ups_validation;
    if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "ips", NULL })) {
        preflight_err = rom_patch_preflight_ips(menu->load.rom_path, menu->load.rom_patch_path, draw_checking_patch);
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "bps", NULL })) {
        preflight_err = rom_patch_preflight_bps(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_checking_patch,
            &bps_validation
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "ups", NULL })) {
        preflight_err = rom_patch_preflight_ups(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_checking_patch,
            &ups_validation
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "aps", NULL })) {
        preflight_err = rom_patch_preflight_aps(menu->load.rom_path, menu->load.rom_patch_path, draw_checking_patch);
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "xdelta", "vcdiff", NULL })) {
        preflight_err = rom_patch_preflight_xdelta(menu->load.rom_path, menu->load.rom_patch_path, draw_checking_patch);
    }
    if (preflight_err != ROM_PATCH_OK) {
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        sound_resume_after_rom_load();
        menu_show_error(menu, convert_error_message(preflight_err));
        return;
    }

    sound_invalidate_rom_sources();
    cart_load_err_t cart_err = cart_load_n64_rom(menu, draw_progress);
    if (cart_err != CART_LOAD_OK) {
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, cart_load_convert_error_message(cart_err));
        return;
    }

    rom_patch_err_t patch_err;
    if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "ips", NULL })) {
        patch_err = rom_patch_apply_ips(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_applying_patch
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "bps", NULL })) {
        patch_err = rom_patch_apply_bps(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_applying_patch,
            &bps_validation
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "ups", NULL })) {
        patch_err = rom_patch_apply_ups(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_applying_patch,
            &ups_validation
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "aps", NULL })) {
        patch_err = rom_patch_apply_aps(menu->load.rom_path, menu->load.rom_patch_path, draw_applying_patch);
    } else if (file_has_extensions(
            path_get(menu->load.rom_patch_path),
            (const char *[]){ "xdelta", "vcdiff", NULL }
        )) {
        patch_err = rom_patch_apply_xdelta(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_applying_patch
        );
    } else {
        patch_err = ROM_PATCH_ERR_UNSUPPORTED;
    }

    if (patch_err != ROM_PATCH_OK) {
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, convert_error_message(patch_err));
        return;
    }

    if (rom_info_refresh_from_flashcart(&menu->load.rom_info) != ROM_OK) {
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, "Couldn't load patched ROM information");
        return;
    }
    if (rom_config_load_patch_overrides(
            menu->load.rom_patch_path,
            &menu->load.rom_info
        ) != ROM_OK) {
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, "Couldn't load patch ROM overrides");
        return;
    }

    cart_err = cart_load_n64_save(menu, draw_creating_save, menu->load.rom_patch_path);
    if (cart_err != CART_LOAD_OK) {
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, cart_load_convert_error_message(cart_err));
        return;
    }

    bookkeeping_history_add(
        &menu->bookkeeping,
        menu->load.rom_patch_path,
        menu->load.rom_path,
        BOOKKEEPING_TYPE_PATCH
    );

    menu->next_mode = MENU_MODE_BOOT;
    menu->boot_params->device_type = BOOT_DEVICE_TYPE_ROM;
    menu->boot_params->detect_cic_seed = rom_info_get_cic_seed(&menu->load.rom_info, &menu->boot_params->cic_seed);
    switch (rom_info_get_tv_type(&menu->load.rom_info)) {
        case ROM_TV_TYPE_NTSC: menu->boot_params->tv_type = BOOT_TV_TYPE_NTSC; break;
        case ROM_TV_TYPE_PAL: menu->boot_params->tv_type = BOOT_TV_TYPE_PAL; break;
        case ROM_TV_TYPE_MPAL: menu->boot_params->tv_type = BOOT_TV_TYPE_MPAL; break;
        default: menu->boot_params->tv_type = BOOT_TV_TYPE_PASSTHROUGH; break;
    }
    menu->boot_params->cheat_list = NULL;
    menu->boot_params->clear_rdram = menu->load.rom_info.settings.clear_rdram_enabled;
    menu->load.rom_patch_selecting_rom = false;
    menu->load.rom_patch_rom_selected = false;
    path_free(menu->load.rom_patch_path);
    menu->load.rom_patch_path = NULL;
}

void view_load_rom_patch_init(menu_t *menu) {
    load_pending = false;

    if (menu->load.load_history_id != -1 || menu->load.load_favorite_id != -1) {
        bookkeeping_item_t *item = NULL;
        int32_t selected = menu->load.load_history_id;
        if (selected >= 0 && selected < HISTORY_COUNT) {
            item = &menu->bookkeeping.history_items[selected];
        } else {
            selected = menu->load.load_favorite_id;
            if (selected >= 0 && selected < FAVORITES_COUNT) {
                item = &menu->bookkeeping.favorite_items[selected];
            }
        }
        menu->load.load_history_id = -1;
        menu->load.load_favorite_id = -1;

        if (!item || item->bookkeeping_type != BOOKKEEPING_TYPE_PATCH ||
            !path_has_value(item->primary_path) || !path_has_value(item->secondary_path)) {
            menu_show_error(menu, "Invalid patched ROM history entry");
            return;
        }
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = path_clone(item->primary_path);
        rom_info_free_meta(&menu->load.rom_info);
        path_free(menu->load.rom_path);
        menu->load.rom_path = path_clone(item->secondary_path);
        menu->load.rom_patch_selecting_rom = false;
        menu->load.rom_patch_rom_selected = true;
    }

    if (!menu->load.rom_patch_path) {
        menu_show_error(menu, "Select a patch from the browser first");
        return;
    }

    if (menu->load.rom_patch_rom_selected && menu->load.rom_path) {
        rom_info_free_meta(&menu->load.rom_info);
        if (rom_config_load(menu->load.rom_path, &menu->load.rom_info) != ROM_OK) {
            menu->load.rom_patch_rom_selected = false;
            menu->load.rom_patch_selecting_rom = true;
            menu_show_error(menu, "Couldn't load selected ROM information");
            return;
        }
    }
    rom_config_load_patch_overrides(menu->load.rom_patch_path, &menu->load.rom_info);
    ui_components_context_menu_init(&set_cic_type_context_menu);
    ui_components_context_menu_init(&set_save_type_context_menu);
    ui_components_context_menu_init(&set_tv_type_context_menu);
    ui_components_context_menu_init(&set_clear_rdram_context_menu);
    ui_components_context_menu_init(&patch_options_context_menu);
    ui_components_context_menu_init(&rom_patch_options_context_menu);
}

void view_load_rom_patch_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);

    if (load_pending) {
        load_pending = false;
        load(menu);
    }

}
