#include "boot/boot.h"
#include "../cart_load.h"
#include "../rom_patch_info.h"
#include "../sound.h"
#include "utils/fs.h"
#include "views.h"

static bool load_pending;
static bool show_expansion_pak_warning;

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
        }
        if (show_expansion_pak_warning) {
            ui_components_messagebox_draw(
                "This ROM requires an Expansion Pak\n"
                "which was not detected.\n\n"
                "It may not run correctly without one.\n\n"
                "A: Continue anyway, B: Cancel\n"
            );
        }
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
}

void view_load_rom_patch_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);

    if (load_pending) {
        load_pending = false;
        load(menu);
    }

}
