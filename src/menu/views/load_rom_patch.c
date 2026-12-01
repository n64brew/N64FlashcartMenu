#include "boot/boot.h"
#include "../cart_load.h"
#include "../rom_patch_info.h"
#include "../sound.h"
#include "utils/fs.h"
#include "views.h"

static bool load_pending;
static path_t *rom_patch_path;

static char *convert_error_message(rom_patch_err_t err) {
    switch (err) {
        case ROM_PATCH_ERR_NO_FILE: return "Couldn't open patch file";
        case ROM_PATCH_ERR_INVALID: return "Invalid patch file";
        case ROM_PATCH_ERR_UNSUPPORTED: return "Patch type is not supported";
        case ROM_PATCH_ERR_IO: return "Couldn't patch loaded ROM";
        case ROM_PATCH_ERR_TOO_LARGE: return "ROM is too large to patch";
        default: return "Unknown patch error";
    }
}

static void draw_progress(float progress) {
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Loading ROM...");
        rdpq_detach_show();
    }
}

static void draw_creating_save(float progress) {
    surface_t *display = display_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Creating initial save file...");
        rdpq_detach_show();
    }
}

static void process(menu_t *menu) {
    if (menu->actions.enter) {
        if (!menu->load.rom_patch_selection_pending || !menu->load.rom_path) {
            sound_play_effect(SFX_ERROR);
            menu_show_error(menu, "Select a ROM, then choose Apply Patch");
            return;
        }
        load_pending = true;
    } else if (menu->actions.back) {
        menu->load.rom_patch_selection_pending = false;
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    }
}

static void draw(menu_t *menu, surface_t *display) {
    rdpq_attach(display, NULL);
    ui_components_background_draw();

    if (load_pending) {
        ui_components_loader_draw(0.0f, NULL);
    } else {
        ui_components_layout_draw();
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER,
            VALIGN_TOP,
            "Patch ROM\n\n%s",
            rom_patch_path ? path_last_get(rom_patch_path) : "No patch selected"
        );
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT,
            VALIGN_TOP,
            "\n\n\n\n\n ROM: %s",
            menu->load.rom_path ? path_last_get(menu->load.rom_path) : "None selected"
        );
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT,
            VALIGN_TOP,
            "A: Load patched ROM\nB: Exit"
        );
    }

    rdpq_detach_show();
}

static void load(menu_t *menu) {
    cart_load_err_t cart_err = cart_load_n64_rom_and_save(
        menu,
        draw_progress,
        draw_creating_save
    );
    if (cart_err != CART_LOAD_OK) {
        menu->load.rom_patch_selection_pending = false;
        menu_show_error(menu, cart_load_convert_error_message(cart_err));
        return;
    }

    rom_patch_err_t patch_err;
    if (file_has_extensions(path_get(rom_patch_path), (const char *[]){ "ips", NULL })) {
        patch_err = rom_patch_apply_ips(menu->load.rom_path, rom_patch_path);
    } else {
        patch_err = ROM_PATCH_ERR_UNSUPPORTED;
    }

    if (patch_err != ROM_PATCH_OK) {
        menu->load.rom_patch_selection_pending = false;
        menu_show_error(menu, convert_error_message(patch_err));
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
    menu->load.rom_patch_selection_pending = false;
}

void view_load_rom_patch_init(menu_t *menu) {
    if (!menu->load.rom_patch_selection_pending) {
        menu_show_error(menu, "Choose Apply Patch from the ROM info screen first");
        return;
    }
    if (rom_patch_path) {
        path_free(rom_patch_path);
        rom_patch_path = NULL;
    }
    rom_patch_path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
    load_pending = false;
}

void view_load_rom_patch_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);

    if (load_pending) {
        load_pending = false;
        load(menu);
    }

    if (menu->next_mode != MENU_MODE_LOAD_ROM_PATCH) {
        menu->load.rom_patch_selection_pending = false;
        if (rom_patch_path) {
            path_free(rom_patch_path);
            rom_patch_path = NULL;
        }
    }
}
