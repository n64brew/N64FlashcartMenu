#include "views.h"
#include "info_tabs.h"
#include "../sound.h"
#include "../ui_components/constants.h"
#include "utils/fs.h"
#include <libcart/cart.h>

static bool show_extra_info_message = false;
static int info_scroll_line = 0;
static bool info_scroll_needed = false;


static inline const char *format_boolean_type (bool bool_value) {
    return bool_value ? "Supported" : "Unsupported";
}

static const char *format_cart_type () {
    const char *name = flashcart_get_name();
    return name ? name : "Emulator?";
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
    static char buffer[FLASHCART_DIAGNOSTIC_VALUE_SIZE];
    bool pressed = false;

    if (!flashcart_has_button_state()) {
        return "Unsupported";
    }

    if (flashcart_get_button_state(&pressed) != FLASHCART_OK) {
        snprintf(buffer, sizeof(buffer), "Supported / Unavailable");
    } else {
        snprintf(buffer, sizeof(buffer), "%s", pressed ? "Pressed" : "Released");
    }
    return buffer;
}

static void append_diagnostic_line (char *text, size_t text_size, size_t *used,
                                    const char *label, const char *value) {
    if (*used >= text_size) {
        return;
    }

    size_t available = text_size - *used;
    int written = snprintf(text + *used, available, "  %.19s: %.23s\n", label, value);
    if (written > 0) {
        *used += ((size_t)written < available) ? (size_t)written : available - 1;
    }
}

static void append_input_voltage (char *text, size_t text_size, size_t *used) {
    if (!flashcart_has_input_voltage()) return;
    uint16_t voltage_mv;
    char value[FLASHCART_DIAGNOSTIC_VALUE_SIZE];
    if (flashcart_get_input_voltage(&voltage_mv) == FLASHCART_OK) {
        snprintf(value, sizeof(value), "%u mV", voltage_mv);
    } else {
        snprintf(value, sizeof(value), "Unavailable");
    }
    append_diagnostic_line(text, text_size, used, "Input Voltage", value);
}

static void append_battery_voltage (char *text, size_t text_size, size_t *used) {
    if (!flashcart_has_battery_voltage()) return;
    uint16_t voltage_mv;
    char value[FLASHCART_DIAGNOSTIC_VALUE_SIZE];
    if (flashcart_get_battery_voltage(&voltage_mv) == FLASHCART_OK) {
        snprintf(value, sizeof(value), "%u mV", voltage_mv);
    } else {
        snprintf(value, sizeof(value), "Unavailable");
    }
    append_diagnostic_line(text, text_size, used, "Battery", value);
}

static void append_temperature (char *text, size_t text_size, size_t *used) {
    if (!flashcart_has_temperature()) return;
    int16_t temperature_deci_c;
    char value[FLASHCART_DIAGNOSTIC_VALUE_SIZE];
    if (flashcart_get_temperature(&temperature_deci_c) == FLASHCART_OK) {
        int absolute = temperature_deci_c < 0 ? -temperature_deci_c : temperature_deci_c;
        snprintf(
            value,
            sizeof(value),
            "%s%d.%d C",
            temperature_deci_c < 0 ? "-" : "",
            absolute / 10,
            absolute % 10
        );
    } else {
        snprintf(value, sizeof(value), "Unavailable");
    }
    append_diagnostic_line(text, text_size, used, "Temperature", value);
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
    bool has_diagnostics_support = flashcart_has_diagnostics();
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
    } else if (!show_extra_info_message && info_scroll_needed && menu->actions.go_up && info_scroll_line > 0) {
        info_scroll_line--;
        sound_play_effect(SFX_CURSOR);
    } else if (!show_extra_info_message && info_scroll_needed && menu->actions.go_down) {
        info_scroll_line++;
        sound_play_effect(SFX_CURSOR);
    }
}

static void draw (menu_t *menu, surface_t *d) {
    bool has_button_support = flashcart_has_button_state();
    bool has_diagnostics_support = flashcart_has_diagnostics();
    bool has_extra_info = has_button_support || has_diagnostics_support;

    rdpq_attach(d, NULL);

    ui_components_background_draw();

    ui_components_tabs_draw(info_tabs, 3, 1, INFO_TAB_WIDTH);
    ui_components_layout_draw_tabbed();

    info_scroll_needed = ui_components_main_text_draw_scroll(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        &info_scroll_line,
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
        has_diagnostics_support ? "Available" : "Unavailable"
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
        info_scroll_needed ? "▼/▲ Scroll | ◀ Tabs ▶" : "\n◀ Tabs ▶"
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
        char diagnostics_text[640];
        size_t used = (size_t)snprintf(diagnostics_text, sizeof(diagnostics_text),
                                       "FLASHCART DIAGNOSTICS\n\n");

        append_diagnostic_line(diagnostics_text, sizeof(diagnostics_text), &used,
                              "Button", format_button_state());
        append_input_voltage(diagnostics_text, sizeof(diagnostics_text), &used);
        append_battery_voltage(diagnostics_text, sizeof(diagnostics_text), &used);
        append_temperature(diagnostics_text, sizeof(diagnostics_text), &used);

        if (flashcart_has_custom_diagnostics()) {
            flashcart_diagnostic_t diagnostics[FLASHCART_DIAGNOSTIC_MAX_COUNT] = {0};
            size_t count = 0;
            flashcart_err_t err = flashcart_get_diagnostics(
                diagnostics, FLASHCART_DIAGNOSTIC_MAX_COUNT, &count);
            if (err == FLASHCART_OK) {
                if (count == 0) {
                    append_diagnostic_line(diagnostics_text, sizeof(diagnostics_text), &used,
                                          "Diagnostics", "No readings available");
                } else {
                    for (size_t i = 0; i < count; i++) {
                        append_diagnostic_line(diagnostics_text, sizeof(diagnostics_text), &used,
                                              diagnostics[i].label, diagnostics[i].value);
                    }
                }
            } else if (err != FLASHCART_ERR_FUNCTION_NOT_SUPPORTED) {
                append_diagnostic_line(diagnostics_text, sizeof(diagnostics_text), &used,
                                      "Diagnostics", "Unavailable");
            }
        }

        ui_components_messagebox_draw(
            "%s%sPress L|Z to return.\n\n",
            diagnostics_text,
            cart_type == CART_SC
                ? "\nTo run hardware diagnostics, hold the flashcart button while powering on.\n\n"
                : "\n\n"
        );
    }

    rdpq_detach_show();
}


void view_flashcart_info_init (menu_t *menu) {
    show_extra_info_message = false;
    info_scroll_line = 0;
    info_scroll_needed = false;
}

void view_flashcart_info_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
