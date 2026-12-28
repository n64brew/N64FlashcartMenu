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
#include "../sound.h"
#include "../ui_components/constants.h"
#include "utils/fs.h"
#include "views.h"

/** @brief Upper bound on listed save files, to keep memory use predictable on 4MB systems. */
#define SAVE_PICKER_MAX_ENTRIES (256)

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
static char *backup_name;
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
    free(backup_name);
    backup_name = NULL;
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

static void load_list (void) {
    list_free();
    list_truncated = false;

    path_t *path = path_clone(save_directory);
    dir_t info;
    int result = dir_findfirst(path_get(path), &info);

    while (result == 0) {
        if ((info.d_type != DT_DIR) && file_has_extensions(info.d_name, save_extensions)) {
            if (entries >= SAVE_PICKER_MAX_ENTRIES) {
                list_truncated = true;
                break;
            }

            entry_t *grown = realloc(list, (entries + 1) * sizeof(entry_t));
            if (!grown) {
                break;
            }
            list = grown;

            entry_t *entry = &list[entries];
            entry->name = strdup(info.d_name);
            if (!entry->name) {
                break;
            }
            entry->type = ENTRY_TYPE_SAVE;
            entry->size = info.d_size;
            entry->index = entries;
            entries++;
        }

        result = dir_findnext(path_get(path), &info);
    }

    path_free(path);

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
}

/**
 * @brief Build the first unused "<name> (backup N).<ext>" file name next to the current save.
 *
 * Numbered rather than timestamped so it does not depend on the RTC being set.
 */
static char *make_backup_name (void) {
    size_t length = strlen(current_save_name);
    const char *dot = strrchr(current_save_name, '.');
    size_t base_length = dot ? (size_t) (dot - current_save_name) : length;
    const char *extension = dot ? dot : ".sav";
    size_t buffer_length = base_length + strlen(extension) + 32;
    char *name = malloc(buffer_length);

    if (!name) {
        return NULL;
    }

    for (int n = 1; n < 1000; n++) {
        snprintf(name, buffer_length, "%.*s (backup %d)%s", (int) (base_length), current_save_name, n, extension);
        path_t *path = entry_path(name);
        bool exists = file_exists(path_get(path));
        path_free(path);
        if (!exists) {
            return name;
        }
    }

    free(name);
    return NULL;
}

static void apply_selected_save (menu_t *menu) {
    const char *chosen_name = list[selected].name;
    path_t *target = cart_load_get_save_path(menu);
    path_t *chosen = entry_path(chosen_name);
    char *error = NULL;

    if (file_exists(path_get(target))) {
        // Keep the save being replaced, as a normal save file that is listed here.
        free(backup_name);
        backup_name = make_backup_name();
        if (!backup_name) {
            error = "Couldn't pick a name for the backup save";
        } else {
            path_t *backup = entry_path(backup_name);
            if (file_copy(path_get(target), path_get(backup))) {
                error = "Couldn't back up the current save, nothing was changed";
            }
            path_free(backup);
        }
    } else {
        free(backup_name);
        backup_name = NULL;
    }

    if (!error) {
        if (file_copy(path_get(chosen), path_get(target))) {
            error = backup_name
                ? "Couldn't copy the save file. Restore the backup save from this list"
                : "Couldn't copy the save file";
        }
    }

    path_free(chosen);
    path_free(target);

    if (error) {
        menu_show_error(menu, error);
        return;
    }

    if (backup_name) {
        snprintf(done_message, sizeof(done_message),
            "Now using:\n%.60s\n\nPrevious save kept as:\n%.60s\n\nA: OK", chosen_name, backup_name);
    } else {
        snprintf(done_message, sizeof(done_message), "Now using:\n%.60s\n\nA: OK", chosen_name);
    }

    load_list();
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
    save_directory = path_clone(target);
    path_pop(save_directory);
    path_free(target);

    load_list();
}

void view_save_picker_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);

    // Leaving the view: release what it holds before the next view takes over.
    if (menu->next_mode != menu->mode) {
        state_free();
    }
}
