/**
 * @file datel_code_editor.c
 * @brief Datel code editor implementation
 * @author Robin Jones (networkfusion)
 * @ingroup views
 */

#include "../ui_components/constants.h"
#include "../datel_codes.h"
#include "../sound.h"
#include "views.h"


static cheat_file_code_t *cheat_codes;
static short item_selected = 0;
static bool is_editing_mode_address = false;
static bool is_editing_mode_value = false;
static uint8_t editing_field_selected = 7; // 0-7 for 8 nibbles of the address or value (set to last nibble by default).

typedef enum {
    CONFIRM_NONE, CONFIRM_SAVE, CONFIRM_RELOAD, CONFIRM_COPY, CONFIRM_EXPORT
} cheat_confirm_t;
static cheat_confirm_t pending_confirm;
static const char *editor_notice;

static void request_reload(menu_t *menu, void *arg) {
    (void)menu; (void)arg;
    pending_confirm = CONFIRM_RELOAD;
}

static void request_local_copy(menu_t *menu, void *arg) {
    (void)menu; (void)arg;
    if (cheats_get_summary().source != CHEAT_SOURCE_SHARED) {
        editor_notice = "No shared pack is currently loaded";
        return;
    }
    pending_confirm = CONFIRM_COPY;
}

static void request_export(menu_t *menu, void *arg) {
    (void)menu; (void)arg;
    pending_confirm = CONFIRM_EXPORT;
}

/**
 * Draws the cheat editor UI component for address/value editing.
 * 
 * @param value The address or value to display (up to 32 bits).
 * @param selected_field The nibble currently selected for editing (0-7).
 */
static void cheat_ui_component_edit_field_draw(uint32_t value, int selected_field) {
    char nibbles[8][2];

    // Format each nibble as a single hex digit
    for (int i = 0; i < 8; ++i) {
        snprintf(nibbles[i], sizeof(nibbles[i]), "%lX", (value >> (28 - i * 4)) & 0xF);
    }

    static const char *labels[8] = { "*", "*", "*", "*", "*", "*", "*", "*" };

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


static void toggle_enable_selected_cheat (menu_t *menu, void *arg) {
    debugf("Cheat Editor: Edit Selected Cheat toggle.\n");
    cheat_codes[item_selected].enabled = !cheat_codes[item_selected].enabled;
    set_cheat_codes(cheat_codes);
    sound_play_effect(SFX_SETTING);
}

static void edit_selected_cheat_address (menu_t *menu, void *arg) {
    debugf("Cheat Editor: Edit Selected Cheat address %08lX.\n", cheat_codes[item_selected].address);
    editing_field_selected = 0; // Reset to the first nibble of the address.
    is_editing_mode_address = true;
}

static void edit_selected_cheat_value (menu_t *menu, void *arg) {
    debugf("Cheat Editor: Edit Selected Cheat value: %04X.\n", cheat_codes[item_selected].value);
    editing_field_selected = 4; // Reset to the first nibble of the value.
    is_editing_mode_value = true;
}

static void reset_selected_cheat (menu_t *menu, void *arg) {
    debugf("Cheat Editor: Reset Selected Cheat.\n");
    cheat_codes[item_selected].address = 0; // Reset the cheat address.
    cheat_codes[item_selected].value = 0; // Reset the cheat value.
    strncpy(cheat_codes[item_selected].description, "\0", sizeof(cheat_codes[item_selected].description));
    cheat_codes[item_selected].enabled = false;// Mark the cheat as disabled instead of deleting it.
    set_cheat_codes(cheat_codes);
}

static component_context_menu_t cm_edit_selected_cheat = { .list = {
    { .text = "Toggle Enabled", .action = toggle_enable_selected_cheat },
    { .text = "Edit Address", .action = edit_selected_cheat_address },
    { .text = "Edit Value", .action = edit_selected_cheat_value },
    COMPONENT_CONTEXT_MENU_LIST_END
}};

static component_context_menu_t options_context_menu = { .list = {
    { .text = "Edit Selected Item", .submenu = &cm_edit_selected_cheat },
    { .text = "Reset Selected Item", .action = reset_selected_cheat },
    { .text = "Reload from storage", .action = request_reload },
    { .text = "Copy to local override", .action = request_local_copy },
    { .text = "Export to shared pack", .action = request_export },
    COMPONENT_CONTEXT_MENU_LIST_END
}};




static void confirm_operation(menu_t *menu) {
    bool standalone = menu->datel_editor.standalone_path != NULL;
    bool ok = false;
    switch (pending_confirm) {
        case CONFIRM_SAVE:
            ok = standalone ? save_cheats_to_file(path_get(menu->datel_editor.standalone_path)) :
                              save_cheats_local(menu->load.rom_path, false);
            editor_notice = ok ? "Cheats saved" : "Could not save cheat file";
            break;
        case CONFIRM_RELOAD:
            if (standalone) {
                ok = load_cheats_from_file(path_get(menu->datel_editor.standalone_path));
                invalidate_cheats_sync();
            } else {
                ok = load_cheats_for_rom_path(menu->load.rom_path, menu->storage_prefix, &menu->load.rom_info);
            }
            cheat_codes = get_cheat_codes();
            item_selected = 0;
            editor_notice = ok ? "Cheats reloaded" : "Could not reload cheat file";
            if (!ok && !standalone) {
                menu_show_error(menu, cheats_get_summary().source == CHEAT_SOURCE_RECOVERY ?
                    "Cheat backup needs recovery\nRestore the .bak file before retrying" :
                    "Couldn't reload cheat file\nExisting file was not changed");
            }
            break;
        case CONFIRM_COPY:
            ok = !standalone && save_cheats_local(menu->load.rom_path, true);
            editor_notice = ok ? "Local override created" : "Copy failed (file exists or I/O error)";
            break;
        case CONFIRM_EXPORT:
            ok = !standalone && export_cheats_to_pack(menu->storage_prefix, &menu->load.rom_info);
            editor_notice = ok ? "Shared pack exported" : "Export failed (existing file, header or I/O error)";
            break;
        default: break;
    }
    if (ok && pending_confirm != CONFIRM_RELOAD) {
        menu->browser.reload = true;
    }
    sound_play_effect(ok ? SFX_SETTING : SFX_ERROR);
    pending_confirm = CONFIRM_NONE;
}

static void process(menu_t *menu) {
    if (editor_notice) {
        if (menu->actions.enter || menu->actions.back) {
            editor_notice = NULL;
        }
        return;
    }
    if (pending_confirm != CONFIRM_NONE) {
        if (menu->actions.enter) {
            confirm_operation(menu);
        } else if (menu->actions.back) {
            pending_confirm = CONFIRM_NONE;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (ui_components_context_menu_process(menu, &options_context_menu)) {
        return;
    }

    if (is_editing_mode_address || is_editing_mode_value) {
        if (menu->actions.go_left) {
            if ( editing_field_selected <= 0 ) { editing_field_selected = 7; }
            else { editing_field_selected = editing_field_selected - 1; }
        }
        else if (menu->actions.go_right) {
            if ( editing_field_selected >= 7 ) { editing_field_selected = 0; }
            else { editing_field_selected = editing_field_selected + 1; }
       
        }
        else if (menu->actions.go_up) {
            // Increment the selected nibble
            if (is_editing_mode_address) {
                // Edit the address field, one nibble at a time.
                uint32_t *addr = &cheat_codes[item_selected].address;
                // Calculate the bit position for the selected nibble (0 = leftmost/highest nibble)
                int shift = (7 - editing_field_selected) * 4;
                // Extract the current nibble value
                uint32_t nibble = (*addr >> shift) & 0xF;
                // Increment the nibble, wrapping around from 0xF to 0x0
                nibble = (nibble + 1) & 0xF;
                // Clear the old nibble and set the new value
                *addr = (*addr & ~(0xFu << shift)) | (nibble << shift);
            } else if (is_editing_mode_value) {
                // Edit the value field, one nibble at a time (only lower 4 nibbles for 16-bit value)
                uint16_t *val = &cheat_codes[item_selected].value;
                int shift = (7 - editing_field_selected) * 4;
                if (shift < 16) { // Only modify valid nibbles in the 16-bit value
                    // Extract the current nibble value
                    uint16_t nibble = (*val >> shift) & 0xF;
                    // Increment the nibble, wrapping around from 0xF to 0x0
                    nibble = (nibble + 1) & 0xF;
                    // Clear the old nibble and set the new value
                    *val = (*val & ~(0xFu << shift)) | (nibble << shift);
                }
            }
            sound_play_effect(SFX_CURSOR);
        }
        else if (menu->actions.go_down) {
            // Decrement the selected nibble
            if (is_editing_mode_address) {
                // Edit the address field, one nibble at a time.
                uint32_t *addr = &cheat_codes[item_selected].address;
                // Calculate the bit position for the selected nibble (0 = leftmost/highest nibble)
                int shift = (7 - editing_field_selected) * 4;
                // Extract the current nibble value
                uint32_t nibble = (*addr >> shift) & 0xF;
                // Decrement the nibble, wrapping around from 0x0 to 0xF
                nibble = (nibble - 1) & 0xF;
                // Clear the old nibble and set the new value
                *addr = (*addr & ~(0xFu << shift)) | (nibble << shift);
            } else if (is_editing_mode_value) {
                // Edit the value field, one nibble at a time (only lower 4 nibbles for 16-bit value)
                uint16_t *val = &cheat_codes[item_selected].value;
                int shift = (7 - editing_field_selected) * 4;
                if (shift < 16) { // Only modify valid nibbles in the 16-bit value
                    // Extract the current nibble value
                    uint16_t nibble = (*val >> shift) & 0xF;
                    // Decrement the nibble, wrapping around from 0x0 to 0xF
                    nibble = (nibble - 1) & 0xF;
                    // Clear the old nibble and set the new value
                    *val = (*val & ~(0xFu << shift)) | (nibble << shift);
                }
            }
            sound_play_effect(SFX_CURSOR);
        }
        else if (menu->actions.enter) { // finish editing and ensure enabled
            is_editing_mode_address = false;
            is_editing_mode_value = false;
            cheat_codes[item_selected].enabled = true;
            debugf("Cheat Editor: Edited and enabled selected Cheat %08lX %04X.\n", cheat_codes[item_selected].address, cheat_codes[item_selected].value);
        }
        else if (menu->actions.back) { // finish editing
            is_editing_mode_address = false;
            is_editing_mode_value = false;
            debugf("Cheat Editor: Edited selected Cheat %08lX %04X.\n", cheat_codes[item_selected].address, cheat_codes[item_selected].value);
        }
    } 
    else {
        if(menu->actions.go_down) {
            item_selected++;
            if (item_selected >= MAX_CHEAT_CODES) {
                item_selected = 0;
            }
            sound_play_effect(SFX_CURSOR);
        } else if(menu->actions.go_up) {
            item_selected--;
            if (item_selected < 0) {
                item_selected = MAX_CHEAT_CODES - 1;
            }
            sound_play_effect(SFX_CURSOR);
        } else if(menu->actions.enter) {
            if (menu->datel_editor.standalone_path) {
                // Standalone mode (opened directly from the browser): there's no loaded
                // ROM to apply these cheats to, so "A" just saves, same as "L|Z" below.
                debugf("Cheat Editor: Prompting to save cheats (standalone).\n");
                pending_confirm = CONFIRM_SAVE;
                sound_play_effect(SFX_SETTING);
            }
            else {
                set_cheat_codes(cheat_codes);
                menu->next_mode = MENU_MODE_LOAD_ROM;
                debugf("Cheat Editor: Applying cheats.\n");
                sound_play_effect(SFX_ENTER);
            }
        } else if (menu->actions.back) {
            debugf("Cheat Editor: Cheats not saved or applied.\n");
            menu->next_mode = menu->datel_editor.standalone_path ? menu->datel_editor.return_mode : MENU_MODE_LOAD_ROM;
            sound_play_effect(SFX_EXIT);
        } else if (menu->actions.options) {
            ui_components_context_menu_show(&options_context_menu);
            sound_play_effect(SFX_SETTING);
        } else if (menu->actions.lz_context) {
            debugf("Cheat Editor: Saving cheats to file.\n");
            pending_confirm = CONFIRM_SAVE;
            sound_play_effect(SFX_SETTING);
        }
    }
}

/**
 * @brief Draw the cheat list.
 * 
 * @param list Pointer to the list of entries.
 * @param entries Number of entries in the list.
 * @param selected Index of the currently selected entry.
 */
void cheat_code_list_draw (cheat_file_code_t *list, int entries, int selected) {
    int starting_position = 0;

    if (entries > LIST_ENTRIES && selected >= (LIST_ENTRIES / 2)) {
        starting_position = selected - (LIST_ENTRIES / 2);
        if (starting_position >= entries - LIST_ENTRIES) {
            starting_position = entries - LIST_ENTRIES;
        }
    }

    ui_components_list_scrollbar_draw(selected, entries, LIST_ENTRIES);

    if (entries == 0) {
        ui_components_main_text_draw(
            STL_RED,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "^%02X** no cheats found **"
        );
    } else {
        rdpq_paragraph_t *cheat_list_layout;
        rdpq_paragraph_t *layout;

        size_t cheat_string_lengths[LIST_ENTRIES];
        size_t total_length = 1;

        for (int i = 0; i < LIST_ENTRIES; i++) {
            int entry_index = starting_position + i;

            if (entry_index >= entries) {
                cheat_string_lengths[i] = 0;
            } else {
                cheat_string_lengths[i] = 64; //length;
                total_length += cheat_string_lengths[i];
            }
        }

        cheat_list_layout = malloc(sizeof(rdpq_paragraph_t) + (sizeof(rdpq_paragraph_char_t) * total_length));
        memset(cheat_list_layout, 0, sizeof(rdpq_paragraph_t));
        cheat_list_layout->capacity = total_length;

        rdpq_paragraph_builder_begin(
            &(rdpq_textparms_t) {
                .width = FILE_LIST_MAX_WIDTH + 40 - (TEXT_MARGIN_HORIZONTAL * 2),
                .height = LAYOUT_ACTIONS_SEPARATOR_Y - VISIBLE_AREA_Y0  - (TEXT_MARGIN_VERTICAL * 2),
                .wrap = WRAP_ELLIPSES,
                .line_spacing = TEXT_LINE_SPACING_ADJUST,
            },
            FNT_DEFAULT,
            cheat_list_layout
        );

        for (int i = 0; i < LIST_ENTRIES; i++) {
            int entry_index = starting_position + i;

            cheat_file_code_t *entry = &list[entry_index];

            menu_font_style_t style;

            style = entry->enabled ? STL_GREEN : STL_RED;

            rdpq_paragraph_builder_style(style);

            char str_buffer[64];
            if (entry->description[0] != '\0') {
                snprintf(str_buffer, sizeof(str_buffer), "%02d: %08lX %04X - %s",
                    entry_index + 1, entry->address, entry->value, entry->description
                );
            } else {
                snprintf(str_buffer, sizeof(str_buffer), "%02d: %08lX %04X",
                    entry_index + 1, entry->address, entry->value
                );
            }

            rdpq_paragraph_builder_span(str_buffer, strlen(str_buffer));

            if ((entry_index + 1) >= entries) {
                break;
            }

            rdpq_paragraph_builder_newline();
        }

        layout = rdpq_paragraph_builder_end();

        int highlight_height = (layout->bbox.y1 - layout->bbox.y0) / layout->nlines;
        int highlight_y = VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TAB_HEIGHT + TEXT_OFFSET_VERTICAL + ((selected - starting_position) * highlight_height);

        ui_components_box_draw(
            FILE_LIST_HIGHLIGHT_X,
            highlight_y,
            FILE_LIST_HIGHLIGHT_X + FILE_LIST_HIGHLIGHT_WIDTH,
            highlight_y + highlight_height,
            FILE_LIST_HIGHLIGHT_COLOR
        );

        rdpq_paragraph_render(
            layout,
            VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
            VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TAB_HEIGHT + TEXT_OFFSET_VERTICAL
        );

        rdpq_paragraph_free(layout);

        rdpq_paragraph_builder_begin(
            &(rdpq_textparms_t) {
                .width = VISIBLE_AREA_WIDTH - LIST_SCROLLBAR_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2),
                .height = LAYOUT_ACTIONS_SEPARATOR_Y - VISIBLE_AREA_Y0  - (TEXT_MARGIN_VERTICAL * 2),
                .align = ALIGN_RIGHT,
                .wrap = WRAP_NONE,
                .line_spacing = TEXT_LINE_SPACING_ADJUST,
            },
            FNT_DEFAULT,
            NULL
        );

        for (int i = starting_position; i < entries; i++) {
            cheat_file_code_t *entry = &list[i];

            menu_font_style_t style;

            style = entry->enabled ? STL_GREEN : STL_RED;

            rdpq_paragraph_builder_style(style);

            char str_enabled_buffer[4];
            snprintf(str_enabled_buffer, sizeof(str_enabled_buffer), "%s",
                entry->enabled ? "ON" : "OFF"
            );

            rdpq_paragraph_builder_span(str_enabled_buffer, strlen(str_enabled_buffer));

            if ((i + 1) == (starting_position + LIST_ENTRIES)) {
                break;
            }

            rdpq_paragraph_builder_newline();
        }

        layout = rdpq_paragraph_builder_end();

        rdpq_paragraph_render(
            layout,
            VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
            VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TAB_HEIGHT + TEXT_OFFSET_VERTICAL
        );

        rdpq_paragraph_free(layout);
    }
}

static void draw (menu_t *menu, surface_t *display) {
    rdpq_attach(display, NULL);

    ui_components_background_draw();

    ui_components_layout_draw();

    cheat_summary_t summary = cheats_get_summary();
    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "%s - %u/%u enabled\n",
        menu->datel_editor.standalone_path ? "Cheat file" : cheats_source_name(summary.source),
        summary.enabled, summary.available
    );

    // ui_components_main_text_draw(
    //     STL_DEFAULT,
    //     ALIGN_LEFT, VALIGN_TOP,
    //     "\n"
    //     "ID  Address  Value  Description\n"
    // );

    cheat_code_list_draw(cheat_codes, MAX_CHEAT_CODES, item_selected);

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        menu->datel_editor.standalone_path
            ? "A: Save\n"
              "B: Back"
            : "A: Apply to ROM\n"
              "B: Back"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "L|Z: Save changes\n"
        "  R: Item options\n"
    );

    ui_components_context_menu_draw(&options_context_menu);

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

    if (pending_confirm != CONFIRM_NONE) {
        const char *prompt = "";
        switch (pending_confirm) {
            case CONFIRM_SAVE:
                prompt = menu->datel_editor.standalone_path ? "Overwrite file?" : "Save ROM-local cheat file?";
                break;
            case CONFIRM_RELOAD: prompt = "Reload cheats?\nUnsaved changes will be discarded."; break;
            case CONFIRM_COPY: prompt = "Create local override?\nExisting files will not be replaced."; break;
            case CONFIRM_EXPORT: prompt = "Export new shared cheat file?\nExisting files will not be replaced."; break;
            default: break;
        }
        ui_components_messagebox_draw("%s\n\nA: Yes, B: No", prompt);
    } else if (editor_notice) {
        ui_components_messagebox_draw("%s\n\nA/B: Dismiss", editor_notice);
    }

    rdpq_detach_show();
}

void view_datel_code_editor_init (menu_t *menu) {
    // Editing cheat files doesn't itself require an Expansion Pak; only actually applying
    // them when launching a ROM does (enforced separately in load_rom.c). This check only
    // guards the ROM-association flow, which will otherwise try to apply them at boot.
    if (!menu->datel_editor.standalone_path && !is_memory_expanded()) {
        menu_show_error(menu, "Datel Cheats require an Expansion Pak");
        return;
    }

    is_editing_mode_address = false;
    is_editing_mode_value = false;

    pending_confirm = CONFIRM_NONE;
    editor_notice = NULL;
    item_selected = 0;
    // The standalone editor has no ROM header to resolve a local or shared path.
    options_context_menu.list[3].text = menu->datel_editor.standalone_path ? NULL : "Copy to local override";
    ui_components_context_menu_init(&options_context_menu);
    ui_components_context_menu_init(&cm_edit_selected_cheat);

    if (menu->datel_editor.standalone_path) {
        // Opened directly from the browser for a specific cheat file, not tied to a
        // loaded ROM. The file is already known to exist (it was listed by the
        // browser), so a load failure here means it couldn't actually be read as a
        // cheat file; fall back to showing it in the plain text viewer instead.
        //
        // Either way this replaces the shared in-memory cheat list outside of
        // load_cheats_for_rom_path()'s own tracking, so invalidate its sync marker:
        // otherwise a ROM previously marked synced would stay (incorrectly) trusted.
        bool standalone_loaded = load_cheats_from_file(path_get(menu->datel_editor.standalone_path));
        invalidate_cheats_sync();
        if (!standalone_loaded) {
            set_cheat_codes(NULL);
            menu->text_viewer.return_mode = MENU_MODE_BROWSER;
            menu->text_viewer.content = NULL;
            menu->next_mode = MENU_MODE_TEXT_VIEWER;
            path_free(menu->datel_editor.standalone_path);
            menu->datel_editor.standalone_path = NULL;
            return;
        }
    } else if (!cheats_loaded_for_rom_path(menu->load.rom_path, &menu->load.rom_info)) {
        // Only reload from the cheat file if not already in sync for this exact ROM, so
        // re-entering the editor doesn't discard a previous, still-unsaved Apply to ROM.
        if (!load_cheats_for_rom_path(menu->load.rom_path, menu->storage_prefix, &menu->load.rom_info)) {
            menu_show_error(menu, cheats_get_summary().source == CHEAT_SOURCE_RECOVERY ?
                "Cheat backup needs recovery\nRestore the .bak file before retrying" :
                "Couldn't load cheat file\nExisting file was not changed");
            return;
        }
    }
    cheat_codes = get_cheat_codes();
}

void view_datel_code_editor_display (menu_t *menu, surface_t *display) {
    process(menu);

    draw(menu, display);

    if (menu->next_mode != MENU_MODE_DATEL_CODE_EDITOR && menu->datel_editor.standalone_path) {
        path_free(menu->datel_editor.standalone_path);
        menu->datel_editor.standalone_path = NULL;
    }
}

