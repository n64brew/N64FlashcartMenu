#include "views.h"
#include "info_tabs.h"
#include "../sound.h"
#include "utils/fs.h"
#include <libcart/cart.h>

static bool show_extra_info_message = false;


static inline const char *format_boolean_type (bool bool_value) {
    return bool_value ? "Supported" : "Unsupported";
}

static const char *format_cart_type () {
    const char *name = flashcart_get_name();
    if (name) {
        return name;
    }
    switch (cart_type) {
        case CART_CI:
            return "64drive";

        case CART_EDX:
            return "Series X EverDrive-64";

        case CART_ED:
            return "Series V EverDrive-64";

        case CART_SC:
            return "SummerCart64";

        default:        // Probably emulator
            return "Emulator?";
    }
}

static const char *format_cart_version () {
    if (!flashcart_has_firmware_version()) {
        return "Not available";
    }

    flashcart_firmware_version_t version = flashcart_get_firmware_version();
    static char buffer[16];
    snprintf(buffer, sizeof(buffer), "%u.%u.%lu", version.major, version.minor, version.revision);
    return buffer;
}

static const char *format_button_state (void) {
    static const char *unknown = "Unknown";
    bool pressed = false;

    if (!flashcart_has_button_state()) {
        return unknown;
    }

    if (flashcart_get_button_state(&pressed) != FLASHCART_OK) {
        return unknown;
    }

    return pressed ? "Pressed" : "Released";
}

static const char *format_voltage_temperature (void) {
    static char buffer[48];
    uint16_t voltage_mv;
    int16_t temperature_deci_c;
    int temperature_abs;
    int temperature_whole;
    int temperature_frac;

    if (!flashcart_has_voltage()) {
        return "Unsupported";
    }

    if (!flashcart_has_voltage_temperature()) {
        if (flashcart_get_voltage(&voltage_mv) != FLASHCART_OK) {
            return "Unavailable / Unsupported";
        }
        snprintf(buffer, sizeof(buffer), "%u mV / Unsupported", voltage_mv);
        return buffer;
    }

    if (flashcart_get_voltage_temperature(&voltage_mv, &temperature_deci_c) != FLASHCART_OK) {
        return "Unavailable";
    }

    temperature_abs = (temperature_deci_c < 0) ? -temperature_deci_c : temperature_deci_c;
    temperature_whole = (temperature_abs / 10);
    temperature_frac = (temperature_abs % 10);

    snprintf(
        buffer,
        sizeof(buffer),
        "%u mV / %s%d.%d C",
        voltage_mv,
        (temperature_deci_c < 0) ? "-" : "",
        temperature_whole,
        temperature_frac
    );
    return buffer;
}

static const char *format_sd_capacity(void) {
    static char buffer[64];
    uint64_t total_bytes;
    uint64_t free_bytes;
    if (!filesystem_capacity(&total_bytes, &free_bytes)) return "Unavailable";
    snprintf(
        buffer,
        sizeof(buffer),
        "%lu / %lu MiB",
        (unsigned long)(free_bytes / (1024u * 1024u)),
        (unsigned long)(total_bytes / (1024u * 1024u))
    );
    return buffer;
}

static void process (menu_t *menu) {
    bool has_button_support = flashcart_has_button_state();
    bool has_diagnostics_support = flashcart_has_voltage();
    bool has_extra_info = has_button_support || has_diagnostics_support;

    if (menu->actions.go_left) {
        sound_play_effect(SFX_SETTING);
        menu->next_mode = MENU_MODE_CREDITS;
    } else if (menu->actions.go_right) {
        sound_play_effect(SFX_SETTING);
        menu->next_mode = MENU_MODE_SYSTEM_INFO;
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.lz_context && has_extra_info) {
        show_extra_info_message = !show_extra_info_message;
        sound_play_effect(SFX_SETTING);
    }
}

static void draw (menu_t *menu, surface_t *d) {
    bool has_button_support = flashcart_has_button_state();
    bool has_diagnostics_support = flashcart_has_voltage();
    bool has_extra_info = has_button_support || has_diagnostics_support;

    rdpq_attach(d, NULL);

    ui_components_background_draw();

    ui_components_tabs_draw(info_tabs, 3, 1, 162.0f);
    ui_components_layout_draw_tabbed();

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n"
        "Type:            \t%s\n"
        "SD (free/total): \t%s\n"
        "Firmware:        \t%s\n"
        "Menu updates are separate from firmware.\n\n"
        "Features:\n"
        "  64DD:        \t%s.\n"
        "  RTC:         \t%s.\n"
        "  USB Debug:   \t%s.\n"
        "  Auto CIC:    \t%s.\n"
        "  Region:      \t%s.\n"
        "  Saveback:    \t%s.\n"
        "  F/W Update:  \t%s.\n"
        "  Fast Reboot: \t%s.\n"
        "  Button:      \t%s.\n"
        "  Diagnostics: \t%s.\n",
        format_cart_type(),
        format_sd_capacity(),
        format_cart_version(),
        format_boolean_type(flashcart_has_feature(FLASHCART_FEATURE_64DD)),
        format_boolean_type(flashcart_has_feature(FLASHCART_FEATURE_RTC)),
        format_boolean_type(flashcart_has_feature(FLASHCART_FEATURE_USB)),
        format_boolean_type(flashcart_has_feature(FLASHCART_FEATURE_AUTO_CIC)),
        format_boolean_type(flashcart_has_feature(FLASHCART_FEATURE_AUTO_REGION)),
        format_boolean_type(flashcart_has_feature(FLASHCART_FEATURE_SAVE_WRITEBACK)),
        format_boolean_type(flashcart_has_feature(FLASHCART_FEATURE_BIOS_UPDATE_FROM_MENU)),
        format_boolean_type(flashcart_has_feature(FLASHCART_FEATURE_ROM_REBOOT_FAST)),
        format_boolean_type(has_button_support),
        format_boolean_type(has_diagnostics_support)
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n"
        "B: Exit"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "\n"
        "◀ Tabs ▶"
    );

    if (has_extra_info) {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_RIGHT, VALIGN_TOP,
            "\n"
            "L|Z: Diagnostics"
        );
    }

    if (show_extra_info_message && has_extra_info) {
        ui_components_messagebox_draw(
            "FLASHCART DIAGNOSTICS\n"
            "\n"
            "Diagnostics:\n"
            "  Button Realtime: %s\n"
            "  Voltage / Temp: %s\n"
            "\n"
            "Press L|Z to return.\n",
            format_button_state(),
            format_voltage_temperature()
        );
    }

    rdpq_detach_show();
}


void view_flashcart_info_init (menu_t *menu) {
    show_extra_info_message = false;
}

void view_flashcart_info_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
