/**
 * @file save_picker.c
 * @brief Save file picker view.
 *
 * Lets the user pick an existing save file (for example one that belongs to a differently
 * named copy of the same game) and use it for the currently selected ROM. The chosen file is
 * copied over the save file the menu loads for this ROM, so the ROM keeps using its own
 * file name. The save it replaces is first kept as an ordinary "(backup N)" save file, which
 * shows up in this list and can be restored the same way.
 * @ingroup views
 */

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "../cart_load.h"
#include "../rom_info.h"
#include "../save_replace.h"
#include "../sound.h"
#include "../ui_components/constants.h"
#include "utils/fs.h"
#include "views.h"

typedef enum {
    SAVE_PICKER_STATE_LIST,
    SAVE_PICKER_STATE_CONFIRM,
    SAVE_PICKER_STATE_DONE,
} save_picker_state_t;

static const char *save_extensions[] = { "sav", "eep", "sra", "srm", "fla", NULL };

static save_picker_state_t state;
static entry_t *list;
static int entries;
static int selected;
static bool list_truncated;
static path_t *save_directory;
static char *current_save_name;
static char backup_name[SAVE_NAME_BYTES];
static bool size_mismatch;
static char done_message[160];

static void list_free (void) {
    for (int i = 0; i < entries; i++) {
        free(list[i].name);
    }
    free(list);
    list = NULL;
    entries = 0;
    selected = 0;
}

static void state_free (void) {
    list_free();
    if (save_directory) {
        path_free(save_directory);
        save_directory = NULL;
    }
    free(current_save_name);
    current_save_name = NULL;
}

static int compare_entry (const void *pa, const void *pb) {
    const entry_t *a = (const entry_t *) (pa);
    const entry_t *b = (const entry_t *) (pb);
    return strcasecmp(a->name, b->name);
}

/**
 * @brief Expected size in bytes of a save file for a given save type.
 *
 * @return The size, or -1 when the save type has no fixed size.
 */
static int64_t expected_save_size (rom_save_type_t save_type) {
    switch (save_type) {
        case SAVE_TYPE_EEPROM_4KBIT: return 512;
        case SAVE_TYPE_EEPROM_16KBIT: return 2048;
        case SAVE_TYPE_SRAM_256KBIT: return 32768;
        case SAVE_TYPE_SRAM_BANKED: return 98304;
        case SAVE_TYPE_SRAM_1MBIT: return 131072;
        case SAVE_TYPE_FLASHRAM_1MBIT: return 131072;
        case SAVE_TYPE_FLASHRAM_PKST2: return 131072;
        default: return -1;
    }
}

static path_t *entry_path (const char *name) {
    path_t *path = path_clone(save_directory);
    path_push(path, (char *) (name));
    return path;
}

static bool add_entry (const dir_t *info) {
    if (entries >= SAVE_PICKER_MAX_ENTRIES) {
        list_truncated = true;
        return true;
    }
    entry_t *grown = realloc(list, (entries + 1) * sizeof(entry_t));
    if (!grown) {
        return false;
    }
    list = grown;
    entry_t *entry = &list[entries];
    entry->name = strdup(info->d_name);
    if (!entry->name) {
        return false;
    }
    entry->type = ENTRY_TYPE_SAVE;
    entry->size = info->d_size;
    entry->index = entries;
    entries++;
    return true;
}

static bool load_list (void) {
    bool failed = false;
    list_truncated = false;
    path_t *path = path_clone(save_directory);
    dir_t info;
    int result = dir_findfirst(path_get(path), &info);

    while (result == 0) {
        if (!failed && !list_truncated && info.d_type != DT_DIR && file_has_extensions(info.d_name, save_extensions)) {
            failed = !add_entry(&info);
        }
        // The directory iterator releases its handle at end of directory.
        result = dir_findnext(path_get(path), &info);
    }
    path_free(path);

    if (failed || result != -1) {
        return false;
    }
    if (entries > 1) {
        qsort(list, entries, sizeof(entry_t), compare_entry);
    }

    // Start on the file the ROM currently uses, if it exists.
    for (int i = 0; i < entries; i++) {
        if (current_save_name && (strcasecmp(list[i].name, current_save_name) == 0)) {
            selected = i;
            break;
        }
    }
    return true;
}

static void apply_selected_save (menu_t *menu) {
    const char *chosen_name = list[selected].name;
    path_t *target = cart_load_get_save_path(menu);
    path_t *chosen = entry_path(chosen_name);
    char *error = save_replace(strip_fs_prefix(path_get(chosen)), strip_fs_prefix(path_get(target)),
                               entries, backup_name);
    path_free(chosen);
    path_free(target);

    if (error) {
        menu_show_error(menu, error);
        return;
    }

    if (backup_name[0]) {
        snprintf(done_message, sizeof(done_message),
            "Now using:\n%.60s\n\nPrevious save kept as:\n%.60s\n\nA: OK", chosen_name, backup_name);
    } else {
        snprintf(done_message, sizeof(done_message), "Now using:\n%.60s\n\nA: OK", chosen_name);
    }

    state = SAVE_PICKER_STATE_DONE;
    sound_play_effect(SFX_SETTING);
}

static void process (menu_t *menu) {
    if (state == SAVE_PICKER_STATE_DONE) {
        if (menu->actions.enter || menu->actions.back) {
            menu->next_mode = MENU_MODE_LOAD_ROM;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (state == SAVE_PICKER_STATE_CONFIRM) {
        if (menu->actions.enter) {
            apply_selected_save(menu);
        } else if (menu->actions.back) {
            state = SAVE_PICKER_STATE_LIST;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (menu->actions.go_down) {
        if (selected < (entries - 1)) {
            selected++;
            sound_play_effect(SFX_CURSOR);
        }
    } else if (menu->actions.go_up) {
        if (selected > 0) {
            selected--;
            sound_play_effect(SFX_CURSOR);
        }
    } else if (menu->actions.enter && (entries > 0)) {
        if (current_save_name && (strcasecmp(list[selected].name, current_save_name) == 0)) {
            // Copying a file onto itself would only wipe it.
            sound_play_effect(SFX_ERROR);
            return;
        }

        int64_t expected = expected_save_size(rom_info_get_save_type(&menu->load.rom_info));
        size_mismatch = (expected > 0) && (list[selected].size != expected);

        state = SAVE_PICKER_STATE_CONFIRM;
        sound_play_effect(SFX_ENTER);
    } else if (menu->actions.back) {
        menu->next_mode = MENU_MODE_LOAD_ROM;
        sound_play_effect(SFX_EXIT);
    }
}

static void draw (menu_t *menu, surface_t *display) {
    rdpq_attach(display, NULL);

    ui_components_background_draw();

    ui_components_layout_draw();

    if (entries > 0) {
        ui_components_file_list_draw(list, entries, selected, LIST_ENTRIES, true, NULL, NULL);
    } else {
        ui_components_messagebox_draw("No save files found\n\nB: Back");
    }

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s\n"
        "B: Back",
        (entries > 0) ? "A: Use this save" : ""
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "Replaces: %.40s\n"
        "%s",
        current_save_name ? current_save_name : "-",
        list_truncated ? "(list truncated)" : ""
    );

    if (state == SAVE_PICKER_STATE_CONFIRM) {
        ui_components_messagebox_draw(
            "USE THIS SAVE?\n"
            "\n"
            "%.60s\n"
            "will be copied to\n"
            "%.60s\n"
            "%s"
            "\n"
            "The save it replaces is kept\n"
            "as a backup in this list.\n"
            "\n"
            "A: Yes        B: No",
            list[selected].name,
            current_save_name ? current_save_name : "-",
            size_mismatch ? "\nWarning: size doesn't match this\nROM's save type.\n" : ""
        );
    } else if (state == SAVE_PICKER_STATE_DONE) {
        ui_components_messagebox_draw("%s", done_message);
    }

    rdpq_detach_show();
}

void view_save_picker_init (menu_t *menu) {
    state_free();

    state = SAVE_PICKER_STATE_LIST;

    path_t *target = cart_load_get_save_path(menu);
    current_save_name = strdup(path_last_get(target));
    if (!current_save_name) {
        path_free(target);
        menu_show_error(menu, "Not enough memory to open the save picker");
        return;
    }
    save_directory = target;
    path_pop(save_directory);
    if (!load_list()) {
        state_free();
        menu_show_error(menu, "Couldn't list the save files");
    }
}

void view_save_picker_display (menu_t *menu, surface_t *display) {
    if (menu->next_mode == MENU_MODE_ERROR) {
        return;
    }
    process(menu);
    draw(menu, display);

    // Leaving the view: release what it holds before the next view takes over.
    if (menu->next_mode != menu->mode) {
        state_free();
    }
}
