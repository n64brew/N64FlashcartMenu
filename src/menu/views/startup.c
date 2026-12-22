#include "utils/fs.h"
#include "../../flashcart/flashcart.h"
#include "../shadow_cpak.h"
#include "views.h"
#include <stdlib.h>
#include <string.h>



static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach_clear(d, NULL);
    rdpq_detach_show();
}

static char low_space_warning[256];
#define SHADOW_CPAK_RECOVERY_MAX_ATTEMPTS 30

static void draw_shadow_cpak_progress(float progress, const char *operation) {
    surface_t *display = progress >= 1.0f ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, operation);
        rdpq_detach_show();
    }
}

void view_startup_init (menu_t *menu) {
    if (flashcart_has_voltage_temperature()) {
        uint16_t voltage_mv;
        int16_t temperature_deci_c;

        if (flashcart_get_voltage_temperature(&voltage_mv, &temperature_deci_c) == FLASHCART_OK && voltage_mv < 3000) {
            menu_show_error(menu, "ERROR: Low voltage detected\n\n"
                                  "The flashcart reports a voltage less than 3.0V.\n"
                                  "\n"
                                  "COMMON CAUSES:\n"
                                  "- Faulty power supply\n"
                                  "- Clone Flashcart modifications."
                                  );
            return;
        }
    }

    if (menu->settings.shadow_cpak_enabled ||
        shadow_cpak_recovery_pending(menu->storage_prefix)) {
        shadow_cpak_err_t shadow_err = SHADOW_CPAK_OK;
        for (int attempt = 0; attempt < SHADOW_CPAK_RECOVERY_MAX_ATTEMPTS; attempt++) {
            joypad_poll();
            shadow_err = shadow_cpak_finish(menu->storage_prefix, draw_shadow_cpak_progress);
            if (shadow_err != SHADOW_CPAK_ERR_RECOVERY_NO_PAK) {
                break;
            }
            wait_ms(16);
        }
        if (shadow_err != SHADOW_CPAK_OK) {
            menu_show_error(menu, shadow_cpak_error_message(shadow_err));
            return;
        }
    }

    uint64_t total_bytes;
    uint64_t free_bytes;
    if (filesystem_capacity(&total_bytes, &free_bytes) &&
        free_bytes < LOW_SD_SPACE_THRESHOLD_BYTES) {
        snprintf(
            low_space_warning,
            sizeof(low_space_warning),
            "WARNING: Low SD card space\n\n"
            "Free space: %lu MiB\n"
            "Total size: %lu MiB\n\n"
            "Save writeback and file creation may fail.\n"
            "Remove unused files and restart the menu.",
            (unsigned long)(free_bytes / (1024u * 1024u)),
            (unsigned long)(total_bytes / (1024u * 1024u))
        );
        menu_show_error(menu, low_space_warning);
        return;
    }

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    // FIXME: rather than use a controller button, would it be better to use the cart button?
    JOYPAD_PORT_FOREACH (port) {
        joypad_poll();
        joypad_buttons_t b_held = joypad_get_buttons_held(port);

        if (menu->settings.rom_autoload_enabled && b_held.start) {
            menu->settings.rom_autoload_enabled = false;
            // set_autoload_type() frees these, so they stay heap strings.
            free(menu->settings.rom_autoload_path);
            menu->settings.rom_autoload_path = strdup("");
            free(menu->settings.rom_autoload_filename);
            menu->settings.rom_autoload_filename = strdup("");
            settings_save(&menu->settings);
        }
    }
    if (menu->settings.rom_autoload_enabled) {
        menu->browser.directory = path_init(menu->storage_prefix, menu->settings.rom_autoload_path);
        menu->load.rom_path = path_clone_push(menu->browser.directory, menu->settings.rom_autoload_filename);
        menu->load_pending.rom_file = true;
        menu->next_mode = MENU_MODE_LOAD_ROM;

        return;
    }
#endif
    
    if (menu->settings.first_run) {
        menu->settings.first_run = false;
        settings_save(&menu->settings);
        menu->next_mode = MENU_MODE_CREDITS;
    }
    else {
        menu->next_mode = MENU_MODE_BROWSER;
    }
}

void view_startup_display (menu_t *menu, surface_t *display) {
    draw(menu, display);
}
