#include <rdk.h>
#include <stdio.h>

#include "../controller_pak_diagnostics.h"

#include "../controller_test_state.h"
#include "../sound.h"
#include "../ui_components/constants.h"
#include "views.h"

typedef struct {
    joypad_style_t style;
    bool connected;
    joypad_accessory_type_t accessory;
    joypad_inputs_t inputs;
    bool rumble_supported;
    controller_test_state_t state;
    cpak_diag_t pak_diag;
    bool pak_chord_armed;
} controller_test_port_t;

static controller_test_port_t ports[JOYPAD_PORT_COUNT];
static unsigned scan_cursor;

static bool supported_style(joypad_style_t style) {
    return style == JOYPAD_STYLE_N64 || style == JOYPAD_STYLE_GCN;
}

static const char *accessory_name(joypad_accessory_type_t accessory) {
    switch (accessory) {
        case JOYPAD_ACCESSORY_TYPE_NONE: return "No accessory";
        case JOYPAD_ACCESSORY_TYPE_CONTROLLER_PAK: return "Controller Pak";
        case JOYPAD_ACCESSORY_TYPE_RUMBLE_PAK: return "Rumble Pak";
        case JOYPAD_ACCESSORY_TYPE_TRANSFER_PAK: return "Transfer Pak";
        case JOYPAD_ACCESSORY_TYPE_BIO_SENSOR: return "Bio Sensor";
        case JOYPAD_ACCESSORY_TYPE_SNAP_STATION: return "Snap Station";
        default: return "Unknown accessory";
    }
}

static int read_pak_page(void *ctx, uint16_t address, void *buffer, size_t len) {
    joypad_port_t port = *(const joypad_port_t *)ctx;
    if (!joypad_is_connected(port) ||
        joypad_get_style(port) != JOYPAD_STYLE_N64 ||
        joypad_get_accessory_type(port) != JOYPAD_ACCESSORY_TYPE_CONTROLLER_PAK)
        return -1;

    // Read bank zero only. The SDK may select the bank via its control
    // register, but this path never writes to save memory or probes banks.
    return cpak_read(port, 0, address, buffer, len);
}

static void advance_pak_scans(void) {
    // One page per displayed frame across all ports. Round-robin scheduling
    // keeps button polling responsive and does not starve simultaneous scans.
    for (unsigned i = 0; i < JOYPAD_PORT_COUNT; i++) {
        joypad_port_t port = (joypad_port_t)((scan_cursor + i) % JOYPAD_PORT_COUNT);
        if (ports[port].pak_diag.status == CPAK_DIAG_READING) {
            cpak_diag_step(&ports[port].pak_diag, read_pak_page, &port);
            scan_cursor = (port + 1) % JOYPAD_PORT_COUNT;
            break;
        }
    }
}

static void process(menu_t *menu) {
    uint64_t now = get_ticks_ms();
    bool exit_requested = false;

    // actions_update has already polled the joypads this frame. Read the
    // individual ports directly instead of consuming menu navigation actions.
    JOYPAD_PORT_FOREACH (port) {
        controller_test_port_t *p = &ports[port];
        bool was_rumbling = p->state.rumble_active;
        joypad_style_t style = joypad_get_style(port);
        bool connected = joypad_is_connected(port);
        bool device_changed = style != p->style || connected != p->connected;
        if (device_changed) {
            p->state = (controller_test_state_t){0};
        }
        p->style = style;
        p->connected = connected;
        bool testable = connected && supported_style(style);
        p->inputs = testable ? joypad_get_inputs(port) : (joypad_inputs_t){0};
        joypad_accessory_type_t accessory = connected ?
            joypad_get_accessory_type(port) : JOYPAD_ACCESSORY_TYPE_NONE;
        if (device_changed || p->accessory != accessory) {
            p->pak_diag = (cpak_diag_t){0};
            p->pak_chord_armed = false;
        }
        p->accessory = accessory;
        p->rumble_supported = testable && joypad_get_rumble_supported(port);

        joypad_buttons_t buttons = p->inputs.btn;
        if (testable && style == JOYPAD_STYLE_N64 &&
            p->accessory == JOYPAD_ACCESSORY_TYPE_CONTROLLER_PAK) {
            bool chord = buttons.a && buttons.b;
            if (!chord) {
                p->pak_chord_armed = true;
            } else if (p->pak_chord_armed) {
                p->pak_chord_armed = false;
                if (!buttons.start && p->pak_diag.status != CPAK_DIAG_READING)
                    cpak_diag_start(&p->pak_diag);
            }
        }
        if (controller_test_update(&p->state, testable,
                p->inputs.stick_x, p->inputs.stick_y, buttons.start,
                buttons.l && buttons.r, p->rumble_supported, now)) {
            exit_requested = true;
        }
        if (was_rumbling != p->state.rumble_active) {
            joypad_set_rumble_active(port, p->state.rumble_active);
        }
    }

    if (exit_requested) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_SYSTEM_INFO;
    } else {
        advance_pak_scans();
    }
}

// The plot uses the full signed 8-bit input range. Positive Y is up.
static void draw_stick(int cx, int cy, int x, int y) {
    const int radius = 30;
    ui_components_box_draw(cx - radius, cy - radius, cx + radius + 1, cy + radius + 1,
                           RGBA32(0x30, 0x30, 0x30, 0xFF));
    ui_components_box_draw(cx - radius, cy, cx + radius + 1, cy + 1, BORDER_COLOR);
    ui_components_box_draw(cx, cy - radius, cx + 1, cy + radius + 1, BORDER_COLOR);
    int px = cx + x * (radius - 3) / 128;
    int py = cy - y * (radius - 3) / 128;
    ui_components_box_draw(px - 2, py - 2, px + 3, py + 3,
                           RGBA32(0x54, 0xE8, 0x74, 0xFF));
}

static void format_pak_status(const cpak_diag_t *diag, char *out, size_t size) {
    switch (diag->status) {
        case CPAK_DIAG_IDLE:
            snprintf(out, size, "Pak: A + B to scan (read-only)");
            break;
        case CPAK_DIAG_READING:
            snprintf(out, size, "Pak: Reading bank 0... %u%%",
                diag->bytes_read * 100 / CPAK_DIAG_BANK_SIZE);
            break;
        case CPAK_DIAG_READ_ERROR:
            snprintf(out, size, "Pak: Read failed at 0x%04X | A+B retry", diag->bytes_read);
            break;
        case CPAK_DIAG_COMPLETE:
            switch (diag->layout) {
                case CPAK_DIAG_LAYOUT_OK:
                case CPAK_DIAG_LAYOUT_WARNING:
                    snprintf(out, size, "Pak: %s | %u used, %u free | %u/16 notes",
                        diag->layout == CPAK_DIAG_LAYOUT_OK ? "OK" : "Warning",
                        diag->used_pages, diag->free_pages, diag->notes);
                    break;
                case CPAK_DIAG_LAYOUT_MULTIBANK:
                    snprintf(out, size, "Pak: Bank 0 readable | Multi-bank not checked");
                    break;
                default:
                    snprintf(out, size, "Pak: Read OK | Metadata invalid/unsupported");
                    break;
            }
            break;
    }
}

static void draw_port(joypad_port_t port, int y) {
    const controller_test_port_t *p = &ports[port];
    const int x = VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL;
    const rdpq_textparms_t text = {
        .width = VISIBLE_AREA_WIDTH - 2 * TEXT_MARGIN_HORIZONTAL - 76,
        .height = 76,
        .wrap = WRAP_ELLIPSES,
        .style_id = STL_DEFAULT,
    };

    if (!p->connected || !supported_style(p->style)) {
        rdpq_text_printf(&text, FNT_DEFAULT, x, y,
            "Port %d: %s", port + 1,
            !p->connected ? "Disconnected" :
            p->style == JOYPAD_STYLE_MOUSE ? "Mouse (not tested)" : "Unsupported device");
        return;
    }

    const joypad_buttons_t b = p->inputs.btn;
    const controller_test_state_t *s = &p->state;
    char accessory_status[96];
    if (p->style == JOYPAD_STYLE_N64 &&
        p->accessory == JOYPAD_ACCESSORY_TYPE_CONTROLLER_PAK) {
        format_pak_status(&p->pak_diag, accessory_status, sizeof(accessory_status));
    } else {
        const char *rumble = !p->rumble_supported ? "Unavailable" :
                             s->rumble_active ? "Pulse requested" : "Ready";
        snprintf(accessory_status, sizeof(accessory_status), "Rumble: %s", rumble);
    }
    // The font styles already used throughout the menu highlight held buttons.
#define BUTTON_STYLE(held) ((held) ? STL_GREEN : STL_GRAY)
    rdpq_text_printf(&text, FNT_DEFAULT, x, y,
        "Port %d: %s | %s\n"
        "^%02XA ^%02XB ^%02XZ ^%02XStart ^%02XL ^%02XR "
        "^%02XD-U ^%02XD-D ^%02XD-L ^%02XD-R "
        "^%02XC-U ^%02XC-D ^%02XC-L ^%02XC-R^00\n"
        "Stick X:%+4d Y:%+4d   Range X:%+d/%+d Y:%+d/%+d\n"
        "%s%s",
        port + 1, p->style == JOYPAD_STYLE_N64 ? "N64" : "GCN (mapped)",
        accessory_name(p->accessory),
        BUTTON_STYLE(b.a), BUTTON_STYLE(b.b), BUTTON_STYLE(b.z), BUTTON_STYLE(b.start),
        BUTTON_STYLE(b.l), BUTTON_STYLE(b.r),
        BUTTON_STYLE(b.d_up), BUTTON_STYLE(b.d_down), BUTTON_STYLE(b.d_left), BUTTON_STYLE(b.d_right),
        BUTTON_STYLE(b.c_up), BUTTON_STYLE(b.c_down), BUTTON_STYLE(b.c_left), BUTTON_STYLE(b.c_right),
        p->inputs.stick_x, p->inputs.stick_y, s->min_x, s->max_x, s->min_y, s->max_y,
        accessory_status, s->start_held ? " | Hold Start to exit" : "");
#undef BUTTON_STYLE

    draw_stick(VISIBLE_AREA_X1 - 40, y + 31, p->inputs.stick_x, p->inputs.stick_y);
}

static void draw(surface_t *display) {
    rdpq_attach(display, NULL);
    ui_components_background_draw();
    ui_components_layout_draw();

    ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
        "Controller Test - green buttons are held");

    const int top = VISIBLE_AREA_Y0 + 32;
    const int row_height = (LAYOUT_ACTIONS_SEPARATOR_Y - top - 4) / JOYPAD_PORT_COUNT;
    JOYPAD_PORT_FOREACH (port) {
        draw_port(port, top + port * row_height);
    }

    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
        "Hold Start (1s): Return  |  L+R: Rumble  |  A+B: Scan Pak\n"
        "Release stick to check center; ranges reset on reconnect.");
    rdpq_detach_show();
}

void view_controller_test_init(menu_t *menu) {
    (void)menu;
    scan_cursor = 0;
    JOYPAD_PORT_FOREACH (port) {
        ports[port] = (controller_test_port_t){0};
    }
}

void view_controller_test_display(menu_t *menu, surface_t *display) {
    // A USB reboot can request a mode change between frames.
    if (menu->next_mode == MENU_MODE_CONTROLLER_TEST) {
        process(menu);
    }
    draw(display);
}

void view_controller_test_exit(void) {
    // Called for every transition out of the utility, including USB reboot.
    JOYPAD_PORT_FOREACH (port) {
        if (ports[port].state.rumble_active) {
            joypad_set_rumble_active(port, false);
            ports[port].state.rumble_active = false;
        }
    }
}
