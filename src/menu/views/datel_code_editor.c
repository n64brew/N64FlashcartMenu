/**
 * @file datel_code_editor.c
 * @brief Datel 金手指代码编辑器实现
 * @author Robin Jones (networkfusion)
 * @ingroup views
 */

#include <stdlib.h>
#include <string.h>
#include "../ui_components/constants.h"
#include "../datel_codes.h"
#include "../sound.h"
#include "views.h"

/* =========================
   静态状态变量
   ========================= */

/** @brief 当前加载的金手指代码列表 */
static cheat_file_code_t *cheat_codes;

/** @brief 当前选中的代码索引 */
static short item_selected = 0;

/** @brief 是否正在编辑地址 */
static bool is_editing_mode_address = false;

/** @brief 是否正在编辑数值 */
static bool is_editing_mode_value = false;

/**
 * @brief 当前正在编辑的半字节（nibble）索引
 * 0–7 对应 32 位地址或数值的 8 个十六进制位
 */
static uint8_t editing_field_selected = 7;

/** @brief 是否显示保存确认对话框 */
static bool show_message_save_confirm = false;


/* =========================
   编辑控件绘制
   ========================= */

/**
 * @brief 绘制地址 / 数值编辑控件
 *
 * @param value 要显示的 32 位地址或数值
 * @param selected_field 当前选中的半字节索引（0–7）
 */
static void cheat_ui_component_edit_field_draw(
    uint32_t value, int selected_field) {

    char nibbles[8][2];

    for (int i = 0; i < 8; ++i) {
        snprintf(nibbles[i], sizeof(nibbles[i]),
                 "%lX", (value >> (28 - i * 4)) & 0xF);
    }

    static const char *labels[8] = {
        "*", "*", "*", "*",
        "*", "*", "*", "*"
    };

    const char *nibble_ptrs[8];
    for (int i = 0; i < 8; ++i) {
        nibble_ptrs[i] = nibbles[i];
    }

    ui_component_value_editor(
        labels,
        nibble_ptrs,
        8,
        selected_field,
        20.0f
    );
}

/* =========================
   上下文菜单动作
   ========================= */

static void toggle_enable_selected_cheat(
    menu_t *menu, void *arg) {

    debugf("金手指编辑器：切换选中项启用状态\n");
    cheat_codes[item_selected].enabled =
        !cheat_codes[item_selected].enabled;
    set_cheat_codes(cheat_codes);
    sound_play_effect(SFX_SETTING);
}

static void edit_selected_cheat_address(
    menu_t *menu, void *arg) {

    debugf("金手指编辑器：编辑地址 %08lX\n",
           cheat_codes[item_selected].address);
    editing_field_selected = 0;
    is_editing_mode_address = true;
}

static void edit_selected_cheat_value(
    menu_t *menu, void *arg) {

    debugf("金手指编辑器：编辑数值 %04X\n",
           cheat_codes[item_selected].value);
    editing_field_selected = 4;
    is_editing_mode_value = true;
}

static void reset_selected_cheat(
    menu_t *menu, void *arg) {

    debugf("金手指编辑器：重置选中项\n");
    cheat_codes[item_selected].address = 0;
    cheat_codes[item_selected].value = 0;
    strncpy(cheat_codes[item_selected].description,
            "\0",
            sizeof(cheat_codes[item_selected].description));
    cheat_codes[item_selected].enabled = false;
    set_cheat_codes(cheat_codes);
}

static void disable_all_cheats(
    menu_t *menu, void *arg) {

    debugf("金手指编辑器：禁用所有金手指\n");
    for (int i = 0; i < MAX_CHEAT_CODES; i++) {
        cheat_codes[i].enabled = false;
    }
    set_cheat_codes(cheat_codes);
    sound_play_effect(SFX_SETTING);
}

static void enable_all_cheats(
    menu_t *menu, void *arg) {

    debugf("金手指编辑器：启用所有金手指\n");
    for (int i = 0; i < MAX_CHEAT_CODES; i++) {
        if (cheat_codes[i].address != 0 ){
            cheat_codes[i].enabled = true;
        }
        
    }
    set_cheat_codes(cheat_codes);
    sound_play_effect(SFX_SETTING);
}

/* =========================
   上下文菜单定义
   ========================= */

static component_context_menu_t cm_edit_selected_cheat = {
    .list = {
        { "编辑地址", edit_selected_cheat_address },
        { "编辑数值", edit_selected_cheat_value },
        COMPONENT_CONTEXT_MENU_LIST_END
    }
};

static component_context_menu_t options_context_menu = {
    .list = {
        { "启用 / 禁用", toggle_enable_selected_cheat },
        { "禁用所有", disable_all_cheats },
        { "启用所有", enable_all_cheats },
        { "编辑选中项", .submenu = &cm_edit_selected_cheat },
        { "重置选中项", reset_selected_cheat },
        COMPONENT_CONTEXT_MENU_LIST_END
    }
};

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {

    if (ui_components_context_menu_process(
            menu, &options_context_menu)) {
        return;
    }

    /* ===== 编辑模式 ===== */
    if (is_editing_mode_address || is_editing_mode_value) {

        if (menu->actions.go_left) {
            editing_field_selected =
                (editing_field_selected <= 0)
                    ? 7
                    : editing_field_selected - 1;
        } else if (menu->actions.go_right) {
            editing_field_selected =
                (editing_field_selected >= 7)
                    ? 0
                    : editing_field_selected + 1;
        } else if (menu->actions.go_up) {

            if (is_editing_mode_address) {
                uint32_t *addr =
                    &cheat_codes[item_selected].address;
                int shift =
                    (7 - editing_field_selected) * 4;
                uint32_t nibble =
                    (*addr >> shift) & 0xF;
                nibble = (nibble + 1) & 0xF;
                *addr =
                    (*addr & ~(0xFu << shift)) |
                    (nibble << shift);
            } else if (is_editing_mode_value) {
                uint16_t *val =
                    &cheat_codes[item_selected].value;
                int shift =
                    (7 - editing_field_selected) * 4;
                if (shift < 16) {
                    uint16_t nibble =
                        (*val >> shift) & 0xF;
                    nibble = (nibble + 1) & 0xF;
                    *val =
                        (*val & ~(0xFu << shift)) |
                        (nibble << shift);
                }
            }
            sound_play_effect(SFX_CURSOR);

        } else if (menu->actions.go_down) {

            if (is_editing_mode_address) {
                uint32_t *addr =
                    &cheat_codes[item_selected].address;
                int shift =
                    (7 - editing_field_selected) * 4;
                uint32_t nibble =
                    (*addr >> shift) & 0xF;
                nibble = (nibble - 1) & 0xF;
                *addr =
                    (*addr & ~(0xFu << shift)) |
                    (nibble << shift);
            } else if (is_editing_mode_value) {
                uint16_t *val =
                    &cheat_codes[item_selected].value;
                int shift =
                    (7 - editing_field_selected) * 4;
                if (shift < 16) {
                    uint16_t nibble =
                        (*val >> shift) & 0xF;
                    nibble = (nibble - 1) & 0xF;
                    *val =
                        (*val & ~(0xFu << shift)) |
                        (nibble << shift);
                }
            }
            sound_play_effect(SFX_CURSOR);

        } else if (menu->actions.enter) {
            is_editing_mode_address = false;
            is_editing_mode_value = false;
            cheat_codes[item_selected].enabled = true;
            debugf(
                "金手指编辑器：编辑完成并启用 %08lX %04X\n",
                cheat_codes[item_selected].address,
                cheat_codes[item_selected].value
            );
        } else if (menu->actions.back) {
            is_editing_mode_address = false;
            is_editing_mode_value = false;
            debugf(
                "金手指编辑器：编辑完成 %08lX %04X\n",
                cheat_codes[item_selected].address,
                cheat_codes[item_selected].value
            );
        }

    /* ===== 浏览模式 ===== */
    } else {

        if (menu->actions.go_down) {
            item_selected++;
            if (item_selected >= MAX_CHEAT_CODES) {
                item_selected = 0;
            }
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_up) {
            item_selected--;
            if (item_selected < 0) {
                item_selected = MAX_CHEAT_CODES - 1;
            }
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.enter) {

            if (show_message_save_confirm) {
                bool saved;
                if (menu->datel_editor.standalone_path) {
                    saved = save_cheats_to_file(
                        path_get(menu->datel_editor.standalone_path));
                } else {
                    path_t *rom_datel_filepath =
                        get_cheat_datel_path(menu->load.rom_path);
                    saved = save_cheats_to_file(path_get(rom_datel_filepath));
                    path_free(rom_datel_filepath);
                }
                if (!saved) {
                    menu_show_error(menu, (char *)"保存金手指文件失败");
                }
                sound_play_effect(SFX_SETTING);
                show_message_save_confirm = false;
            } else if (menu->datel_editor.standalone_path) {
                show_message_save_confirm = true;
                sound_play_effect(SFX_SETTING);
            } else {
                set_cheat_codes(cheat_codes);
                menu->next_mode = menu->datel_editor.standalone_path
                    ? menu->datel_editor.return_mode
                    : MENU_MODE_LOAD_ROM;
                debugf("金手指编辑器：应用金手指\n");
                sound_play_effect(SFX_ENTER);
            }

        } else if (menu->actions.back) {

            if (show_message_save_confirm) {
                show_message_save_confirm = false;
            } else {
                debugf("金手指编辑器：未保存或应用\n");
                menu->next_mode = MENU_MODE_LOAD_ROM;
            }
            sound_play_effect(SFX_EXIT);

        } else if (menu->actions.options) {
            ui_components_context_menu_show(
                &options_context_menu);
            sound_play_effect(SFX_SETTING);
        } else if (menu->actions.lz_context) {
            debugf("金手指编辑器：保存到文件\n");
            show_message_save_confirm = true;
            sound_play_effect(SFX_SETTING);
        }
    }
}

/* =========================
   金手指列表绘制
   ========================= */

void cheat_code_list_draw(
    cheat_file_code_t *list,
    int entries,
    int selected) {

    int starting_position = 0;

    if (entries > LIST_ENTRIES &&
        selected >= (LIST_ENTRIES / 2)) {
        starting_position =
            selected - (LIST_ENTRIES / 2);
        if (starting_position >=
            entries - LIST_ENTRIES) {
            starting_position =
                entries - LIST_ENTRIES;
        }
    }

    ui_components_list_scrollbar_draw(
        selected, entries, LIST_ENTRIES);

    if (entries == 0) {
        ui_components_main_text_draw(
            STL_RED,
            ALIGN_LEFT, VALIGN_TOP,
            "\n%s",
            "^%02X** 未找到金手指 **"
        );
        return;
    }

    rdpq_paragraph_t *cheat_list_layout;
    rdpq_paragraph_t *layout;

    size_t cheat_string_lengths[LIST_ENTRIES];
    size_t total_length = 1;

    for (int i = 0; i < LIST_ENTRIES; i++) {
        int entry_index = starting_position + i;
        if (entry_index >= entries) {
            cheat_string_lengths[i] = 0;
        } else {
            cheat_string_lengths[i] = 64;
            total_length += cheat_string_lengths[i];
        }
    }

    cheat_list_layout =
        malloc(sizeof(rdpq_paragraph_t) +
               sizeof(rdpq_paragraph_char_t) * total_length);
    memset(cheat_list_layout, 0,
           sizeof(rdpq_paragraph_t));
    cheat_list_layout->capacity = total_length;

    rdpq_paragraph_builder_begin(
        &(rdpq_textparms_t) {
            .width = FILE_LIST_MAX_WIDTH + 40 -
                     (TEXT_MARGIN_HORIZONTAL * 2),
            .height = LAYOUT_ACTIONS_SEPARATOR_Y -
                      VISIBLE_AREA_Y0 -
                      (TEXT_MARGIN_VERTICAL * 2),
            .wrap = WRAP_ELLIPSES,
            .line_spacing = TEXT_LINE_SPACING_ADJUST,
        },
        FNT_DEFAULT,
        cheat_list_layout
    );

    for (int i = 0; i < LIST_ENTRIES; i++) {
        int entry_index = starting_position + i;
        cheat_file_code_t *entry =
            &list[entry_index];

        menu_font_style_t style =
            entry->enabled ? STL_GREEN : STL_RED;

        rdpq_paragraph_builder_style(style);

        char str_buffer[64];
        if (entry->description[0] != '\0') {
            snprintf(str_buffer, sizeof(str_buffer),
                     "%02d: %08lX %04X - %s",
                     entry_index + 1,
                     entry->address,
                     entry->value,
                     entry->description);
        } else {
            snprintf(str_buffer, sizeof(str_buffer),
                     "%02d: %08lX %04X",
                     entry_index + 1,
                     entry->address,
                     entry->value);
        }

        rdpq_paragraph_builder_span(
            str_buffer, strlen(str_buffer));

        if ((entry_index + 1) >= entries) {
            break;
        }

        rdpq_paragraph_builder_newline();
    }

    layout = rdpq_paragraph_builder_end();

    int highlight_height =
        (layout->bbox.y1 - layout->bbox.y0) /
        layout->nlines;

    int highlight_y =
        VISIBLE_AREA_Y0 +
        TEXT_MARGIN_VERTICAL +
        TAB_HEIGHT +
        TEXT_OFFSET_VERTICAL +
        ((selected - starting_position) *
         highlight_height);

    ui_components_box_draw(
        FILE_LIST_HIGHLIGHT_X,
        highlight_y,
        FILE_LIST_HIGHLIGHT_X +
            FILE_LIST_HIGHLIGHT_WIDTH,
        highlight_y + highlight_height,
        FILE_LIST_HIGHLIGHT_COLOR
    );

    rdpq_paragraph_render(
        layout,
        VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
        VISIBLE_AREA_Y0 +
            TEXT_MARGIN_VERTICAL +
            TAB_HEIGHT +
            TEXT_OFFSET_VERTICAL
    );

    rdpq_paragraph_free(layout);

    /* 右侧状态列（ON / OFF） */
    rdpq_paragraph_builder_begin(
        &(rdpq_textparms_t) {
            .width = VISIBLE_AREA_WIDTH -
                     LIST_SCROLLBAR_WIDTH -
                     (TEXT_MARGIN_HORIZONTAL * 2),
            .height = LAYOUT_ACTIONS_SEPARATOR_Y -
                      VISIBLE_AREA_Y0 -
                      (TEXT_MARGIN_VERTICAL * 2),
            .align = ALIGN_RIGHT,
            .wrap = WRAP_NONE,
            .line_spacing = TEXT_LINE_SPACING_ADJUST,
        },
        FNT_DEFAULT,
        NULL
    );

    for (int i = starting_position;
         i < entries &&
         i < starting_position + LIST_ENTRIES;
         i++) {

        cheat_file_code_t *entry = &list[i];
        menu_font_style_t style =
            entry->enabled ? STL_GREEN : STL_RED;

        rdpq_paragraph_builder_style(style);

        char str_enabled_buffer[4];
        snprintf(str_enabled_buffer,
                 sizeof(str_enabled_buffer),
                 "%s",
                 entry->enabled
                     ? "启用"
                     : "关闭");

        rdpq_paragraph_builder_span(
            str_enabled_buffer,
            strlen(str_enabled_buffer));

        if ((i + 1) ==
            (starting_position + LIST_ENTRIES)) {
            break;
        }

        rdpq_paragraph_builder_newline();
    }

    layout = rdpq_paragraph_builder_end();

    rdpq_paragraph_render(
        layout,
        VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
        VISIBLE_AREA_Y0 +
            TEXT_MARGIN_VERTICAL +
            TAB_HEIGHT +
            TEXT_OFFSET_VERTICAL
    );

    rdpq_paragraph_free(layout);
}

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *display) {
    rdpq_attach(display, NULL);

    ui_components_background_draw();
    ui_components_layout_draw();

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "%s\n",
        "Datel 金手指编辑器"
    );

    cheat_code_list_draw(
        cheat_codes,
        MAX_CHEAT_CODES,
        item_selected);

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s\n",
        "A：应用到 ROM\nB：返回"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "%s\n",
        "L｜Z：保存修改\n  R：选项"
    );

    ui_components_context_menu_draw(
        &options_context_menu);

    if (is_editing_mode_address) {
        cheat_ui_component_edit_field_draw(
            cheat_codes[item_selected].address,
            editing_field_selected
        );
    }

    if (is_editing_mode_value) {
        cheat_ui_component_edit_field_draw(
            cheat_codes[item_selected].value,
            editing_field_selected
        );
    }

    if (show_message_save_confirm) {
        ui_components_messagebox_draw(
            "%s",
            "是否覆盖文件？\n\nA：是    B：否"
        );
    }

    rdpq_detach_show();
}

/* =========================
   视图生命周期
   ========================= */

void view_datel_code_editor_init(menu_t *menu) {
    if (!menu->datel_editor.standalone_path && !is_memory_expanded()) {
        menu_show_error(menu, (char*)"Datel 金手指需要扩展内存卡（Expansion Pak）");
        return;
    }
    is_editing_mode_address = false;
    is_editing_mode_value = false;

    ui_components_context_menu_init(&options_context_menu);
    ui_components_context_menu_init(
        &cm_edit_selected_cheat);

    item_selected = 0;
    show_message_save_confirm = false;
    if (menu->datel_editor.standalone_path) {
        bool loaded = load_cheats_from_file(
            path_get(menu->datel_editor.standalone_path));
        invalidate_cheats_sync();
        if (!loaded) {
            set_cheat_codes(NULL);
            menu->text_viewer.return_mode = MENU_MODE_BROWSER;
            menu->text_viewer.content = NULL;
            menu->next_mode = MENU_MODE_TEXT_VIEWER;
            path_free(menu->datel_editor.standalone_path);
            menu->datel_editor.standalone_path = NULL;
            return;
        }
    } else if (!cheats_loaded_for_rom_path(menu->load.rom_path) &&
               !load_cheats_for_rom_path(menu->load.rom_path)) {
        menu_show_error(menu, (char *)"无法读取金手指文件，原文件未更改");
        return;
    }

    cheat_codes = get_cheat_codes();
}

void view_datel_code_editor_display(
    menu_t *menu, surface_t *display) {

    process(menu);
    draw(menu, display);

    if (menu->next_mode != MENU_MODE_DATEL_CODE_EDITOR &&
        menu->datel_editor.standalone_path) {
        path_free(menu->datel_editor.standalone_path);
        menu->datel_editor.standalone_path = NULL;
    }
}
