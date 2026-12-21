/**
 * @file hotkeys.c
 * @brief 存档状态快捷键视图：快速存档、快速读档、即时存档面板、逐帧步进
 *        和截图按键，可用于整个菜单或单个 ROM。
 * @ingroup view
 *
 * 通过按住手柄上的按键片刻来设置一行；在此期间菜单自身的操作会关闭，
 * 松开所有按键则取消。ROM 自身的设置存于其 ini
 * （hotkey_save 等、screenshot_button）；菜单的设置存于 config.ini。
 * 快捷键可由一个或多个按键组成，且不能包含在另一个快捷键中
 * （逐帧步进按键除外：它只在面板的逐帧速度下生效）；快捷键被按住时
 * 游戏永远收不到这些按键。拒绝 L + R + Start：原装手柄会将其识别为摇杆重置，
 * Start 会被报告为松开，因此此组合无法匹配。
 */

#include <libdragon.h>
#include <stdio.h>
#include <string.h>
#include "../rom_info.h"
#include "../settings.h"
#include "../sound.h"
#include "views.h"

enum { ROW_SAVE, ROW_LOAD, ROW_PANEL, ROW_STEP, ROW_SHOT, ROWS };

static const char *row_names[ROWS] = { "快速存档", "快速读档", "即时存档面板", "逐帧步进", "截图" };
static const char *row_defaults[ROWS] = { SC64SS_KEY_DEFAULT_SAVE, SC64SS_KEY_DEFAULT_LOAD, SC64SS_KEY_DEFAULT_PANEL, SC64SS_KEY_DEFAULT_STEP, "" };
static const char *row_ids[ROWS] = { "hotkey_save", "hotkey_load", "hotkey_panel", "hotkey_step", "screenshot_button" };
static const char *row_set_ids[ROWS] = { "hotkey_save_set", "hotkey_load_set", "hotkey_panel_set", "hotkey_step_set", "screenshot_button_set" };

static int row = 0;
static int capture = -1;            // 正在通过手柄设置的行，或 -1
static bool capture_armed = false;  // 启动设置的那个按键已松开
static uint16_t held_last = 0;
static int held_frames = 0;
static int idle_frames = 0;
static bool release_wait = false;   // 捕获之后：全部松开后视图才重新接收输入
static char message[96] = "";
static int message_frames = 0;
static int ask_row = -1;            // 按住后游戏页面：等待选择"此游戏还是所有游戏"的行
static char ask_text[40] = "";


static int rows_shown (menu_t *menu) {
    (void) menu;
    return ROWS;
}

static uint16_t buttons_now (void) {
    uint16_t raw = joypad_get_buttons_held(JOYPAD_PORT_1).raw;
    if (raw & 0x0080) {
        raw |= 0x1000;              // 重置标志：原装手柄在 L + R + Start 下触发
    }
    return raw & 0xFF3F;            // 从不是重置位或未使用的位
}

static int popcount16 (uint16_t v) {
    int n = 0;
    while (v) {
        n += (v & 1);
        v >>= 1;
    }
    return n;
}

static char *rom_field (menu_t *menu, int r) {
    switch (r) {
        case ROW_SAVE: return menu->load.rom_info.settings.hotkey_save;
        case ROW_LOAD: return menu->load.rom_info.settings.hotkey_load;
        case ROW_PANEL: return menu->load.rom_info.settings.hotkey_panel;
        case ROW_STEP: return menu->load.rom_info.settings.hotkey_step;
        case ROW_SHOT: return menu->load.rom_info.settings.screenshot_button;
        default: return "";
    }
}

static char **menu_field (menu_t *menu, int r) {
    switch (r) {
        case ROW_SAVE: return &menu->settings.ss_key_save;
        case ROW_LOAD: return &menu->settings.ss_key_load;
        case ROW_PANEL: return &menu->settings.ss_key_panel;
        case ROW_STEP: return &menu->settings.ss_key_step;
        case ROW_SHOT: return &menu->settings.ss_key_shot;
        default: return NULL;
    }
}

// 菜单对某行快捷键的"所有游戏"设置计数；在此计数之前设置的游戏专属按键
// 不再计入，因此为所有游戏设置一次即可覆盖每个游戏
static int *menu_set_field (menu_t *menu, int r) {
    switch (r) {
        case ROW_SAVE: return &menu->settings.ss_key_set_save;
        case ROW_LOAD: return &menu->settings.ss_key_set_load;
        case ROW_PANEL: return &menu->settings.ss_key_set_panel;
        case ROW_STEP: return &menu->settings.ss_key_set_step;
        case ROW_SHOT: return &menu->settings.ss_key_set_shot;
        default: return NULL;
    }
}

// 行当前显示的文字：设置时用 ROM 自身的，否则用菜单的；*own 指明是哪一个
static const char *row_text (menu_t *menu, int r, bool *own) {
    if (menu->hotkeys_for_rom) {
        const char *t = rom_field(menu, r);
        int *ms = menu_set_field(menu, r);
        if (t[0] && (!ms || (menu->load.rom_info.settings.hotkey_set[r] >= *ms))) {
            *own = true;
            return t;
        }
    }
    *own = false;
    char **m = menu_field(menu, r);
    return (m && *m) ? *m : "";
}

static uint16_t row_mask (menu_t *menu, int r) {
    bool own;
    uint16_t m = sc64ss_keys_parse(row_text(menu, r, &own));
    if (!m && (r != ROW_SHOT)) {
        m = sc64ss_keys_parse(row_defaults[r]);   // 读取为空的设置：使用内置值
    }
    return m;
}

static void show_message (const char *text) {
    snprintf(message, sizeof(message), "%s", text);
    message_frames = 150;
}

// 某行的新设置相对于其他设置的检查：没问题返回 NULL，否则返回原因
static const char *check_mask (menu_t *menu, int r, uint16_t m) {
    if (!m) {
        return "未按住任何按键。";
    }
    if ((m & 0x1030) == 0x1030) {
        return "L + R + Start 是原装手柄的\n摇杆重置组合，游戏无法收到此按键。";
    }
    if (r == ROW_STEP) {
        // 逐帧步进仅在面板的逐帧速度下生效，可以与其他快捷键重叠；
        // 但不能与截图按键重叠，因为逐帧时轻按截图键也会触发截图。
        uint16_t sm = row_mask(menu, ROW_SHOT);
        if (sm && (((sm & m) == m) || ((sm & m) == sm))) {
            return "逐帧步进按键与截图按键重叠。\n请为它们设置不同的按键。";
        }
        return NULL;
    }
    for (int o = ROW_SAVE; o <= ROW_SHOT; o++) {
        uint16_t om = ((o == ROW_STEP) && (r != ROW_SHOT)) ? 0 : row_mask(menu, o);
        if ((o != r) && om && (((om & m) == m) || ((om & m) == om))) {
            return "该组合与其他快捷键重叠，\n请设置互不包含的按键组合。";
        }
    }
    return NULL;
}

// 某行为此游戏设置的新文字（NULL：恢复为所有游戏的值），同时带上菜单的
// 计数，使该按键从现在起计入
static void store_rom (menu_t *menu, int r, const char *text) {
    snprintf(rom_field(menu, r), 32, "%s", text ? text : "");
    rom_config_setting_set_text(menu->load.rom_path, row_ids[r], text);
    int *ms = menu_set_field(menu, r);
    if (ms) {
        char n[16];
        menu->load.rom_info.settings.hotkey_set[r] = text ? *ms : 0;
        snprintf(n, sizeof(n), "%d", *ms);
        rom_config_setting_set_text(menu->load.rom_path, row_set_ids[r], text ? n : NULL);
    }
}

// 某行为所有游戏设置的新文字（NULL：恢复为内置值）：计数增加，因此
// 游戏之前自己的按键不再计入；在游戏页面上该游戏自己的设置也会被移除
static void store_menu (menu_t *menu, int r, const char *text) {
    char **m = menu_field(menu, r);
    int *ms = menu_set_field(menu, r);
    if (!m || !ms) {
        return;
    }
    free(*m);
    *m = strdup(text ? text : row_defaults[r]);
    (*ms)++;
    settings_save(&menu->settings);
    if (menu->hotkeys_for_rom && rom_field(menu, r)[0]) {
        store_rom(menu, r, NULL);
    }
}

// 在页面所属一侧设置某行的新文字（NULL：恢复默认值）
static void store (menu_t *menu, int r, const char *text) {
    if (menu->hotkeys_for_rom) {
        store_rom(menu, r, text);
    } else {
        store_menu(menu, r, text);
    }
}

static void process (menu_t *menu) {
    uint16_t now = buttons_now();

    if (capture >= 0) {
        // 该行的按键，直接从手柄读取
        if (!capture_armed) {
            if (now == 0) {
                capture_armed = true;
            }
            return;
        }
        if (now == 0) {
            held_frames = 0;
            held_last = 0;
            if (++idle_frames > 240) {
                capture = -1;
                show_message("未按住任何按键：保持原样。");
            }
            return;
        }
        idle_frames = 0;
        if (now == held_last) {
            held_frames++;
        } else {
            held_last = now;
            held_frames = 0;
        }
        if (held_frames == ((popcount16(now) > 1) ? 45 : 20)) {
            const char *why = check_mask(menu, capture, now);
            if (why) {
                show_message(why);
                sound_play_effect(SFX_ERROR);
            } else if (menu->hotkeys_for_rom) {
                // 仅此游戏还是所有游戏：全部松开后询问
                sc64ss_keys_text(now, ask_text, sizeof(ask_text));
                ask_row = capture;
                sound_play_effect(SFX_SETTING);
            } else {
                char t[40];
                sc64ss_keys_text(now, t, sizeof(t));
                store(menu, capture, t);
                show_message("已设置。");
                sound_play_effect(SFX_SETTING);
            }
            capture = -1;
            release_wait = true;
        }
        return;
    }

    if (release_wait) {
        if (now == 0) {
            release_wait = false;
        }
        return;
    }

    if (ask_row >= 0) {
        if (menu->actions.enter) {
            store_rom(menu, ask_row, ask_text);
            show_message("已为此游戏设置。");
            sound_play_effect(SFX_SETTING);
            ask_row = -1;
        } else if (menu->actions.lz_context) {
            store_menu(menu, ask_row, ask_text);
            show_message("已为所有游戏设置。");
            sound_play_effect(SFX_SETTING);
            ask_row = -1;
        } else if (menu->actions.back) {
            show_message("保持原样。");
            sound_play_effect(SFX_EXIT);
            ask_row = -1;
        }
        return;
    }

    if (message_frames && (menu->actions.enter || menu->actions.back)) {
        message_frames = 0;
        return;
    }

    if (menu->actions.go_up) {
        row = (row + rows_shown(menu) - 1) % rows_shown(menu);
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_down) {
        row = (row + 1) % rows_shown(menu);
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.enter) {
        capture = row;
        capture_armed = false;
        held_last = 0;
        held_frames = 0;
        idle_frames = 0;
        sound_play_effect(SFX_ENTER);
    } else if (menu->actions.options) {
        store(menu, row, NULL);
        if (menu->hotkeys_for_rom) {
            show_message("恢复为所有游戏的设置。");
        } else {
            show_message((row == ROW_SHOT)
                ? "截图按键：无（适用于所有游戏）。"
                : "恢复为内置设置。");
        }
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = menu->hotkeys_for_rom ? MENU_MODE_LOAD_ROM : MENU_MODE_SETTINGS_EDITOR;
    }
}

static void draw (menu_t *menu, surface_t *d) {
    char body[640], t[40];
    size_t used = 0;

    rdpq_attach(d, NULL);

    ui_components_background_draw();

    ui_components_layout_draw();

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "即时存档快捷键\n%.40s\n",
        menu->hotkeys_for_rom ? menu->load.rom_info.title : "适用于所有游戏"
    );

    body[0] = 0;
    for (int r = 0; r < rows_shown(menu); r++) {
        bool own = false;
        const char *text = row_text(menu, r, &own);
        uint16_t m = sc64ss_keys_parse(text);
        const char *tag = "";
        if (menu->hotkeys_for_rom) {
            tag = own ? "  （此游戏）" : "";
        }
        if ((r == ROW_SHOT) && !m) {
            snprintf(t, sizeof(t), "%s", "无");
        } else if (!m) {
            sc64ss_keys_text(sc64ss_keys_parse(row_defaults[r]), t, sizeof(t));
        } else {
            sc64ss_keys_text(m, t, sizeof(t));
        }
        used += snprintf(body + used, (used < sizeof(body)) ? (sizeof(body) - used) : 0,
                         "%s %s:\t\t%s%s\n", (r == row) ? ">" : " ", row_names[r], t, tag);
    }

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n\n\n"
        "%s"
        "\n"
        "%s",
        body,
        menu->hotkeys_for_rom
            ? "按住组合键后，A 将其设为本游戏专用，\n"
              "Z 将其应用于所有游戏。可设置一个或多个按键；\n"
              "设置期间，游戏不会收到被按住的按键，\n"
              "请选择游戏不常用的按键。"
            : "这些设置适用于所有游戏。此前的游戏专属\n"
              "设置仍有效；之后也可为单个游戏另行设置。\n"
              "可设置一个或多个按键。设置期间，\n"
              "游戏不会收到被按住的快捷键按键。"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "A：从手柄设置\nB：返回"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "R：恢复默认\n\n"
    );

    if (capture >= 0) {
        sc64ss_keys_text(held_last, t, sizeof(t));
        ui_components_messagebox_draw(
            "%s\n\n请在手柄上按住要设置的按键。\n\n当前：%s\n\n保持按键不变片刻。\n松开所有按键可取消。",
            row_names[capture],
            held_last ? t : "..."
        );
    } else if (ask_row >= 0) {
        ui_components_messagebox_draw(
            "%s：%s\n\nA：仅此游戏\nZ：所有游戏\nB：保持原设置",
            row_names[ask_row],
            ask_text
        );
    } else if (message_frames) {
        message_frames--;
        ui_components_messagebox_draw("%s", message);
    }

    rdpq_detach_show();
}


void view_hotkeys_init (menu_t *menu) {
    (void) menu;
    row = 0;
    capture = -1;
    release_wait = false;
    message_frames = 0;
    ask_row = -1;
}

void view_hotkeys_display (menu_t *menu, surface_t *display) {
    process(menu);

    draw(menu, display);
}
