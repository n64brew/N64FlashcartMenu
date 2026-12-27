#include <errno.h>
#include <miniz.h>
#include <miniz_zip.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "../cart_load.h"
#include "../fonts.h"
#include "../rom_search.h"
#include "../ui_components/constants.h"
#include "../zip_entry_count.h"
#include "utils/fs.h"
#include "views.h"
#include "../sound.h"

static const char *archive_extensions[] = { "zip", NULL };
static const char *cheat_extensions[] = {"cht", "datel", NULL};
static const char *disk_extensions[] = { "ndd", NULL };
static const char *emulator_extensions[] = { "nes", "sfc", "smc", "gb", "gbc", "sms", "gg", "sg", "chf", "rzx", "mx1", "mx2", "emu", NULL };
static const char *image_extensions[] = { "png", "jpg", "jpeg", NULL };
static const char *music_extensions[] = { "mp3", NULL };
static const char *n64_rom_extensions[] = { "z64", "n64", "v64", "rom", NULL };
static const char *patch_extensions[] = { "bps", "ips", "aps", "ups", "xdelta", "vcdiff", NULL };
static const char *save_extensions[] = { "sav", "eep", "sra", "srm", "fla", NULL };
static const char *text_extensions[] = { "txt", "ini", "yml", "yaml", NULL };
static const char *rom_meta_extensions[] = { "meta", "metadata", NULL };

#define ARCHIVE_MAX_ENTRIES_JUMPER_PAK 512
// Fixed cap keeps memory use predictable on 4MB systems when scanning huge folders.
#define DIRECTORY_MAX_ENTRIES_JUMPER_PAK 1024

static bool archive_entry_limit_exceeded = false;
static bool archive_entry_precheck_failed = false;
static bool directory_entry_limit_exceeded = false;
static rom_search_t rom_search;

static const char *hidden_root_paths[] = {
    "/menu.bin",
    "/menu",
    "/N64FlashcartMenu.n64",
    "/ED64",
    "/ED64P",
    "/sc64menu.n64",
    // Windows garbage
    "/System Volume Information",
    // macOS garbage
    "/.fseventsd",
    "/.Spotlight-V100",
    "/.Trashes",
    "/.VolumeIcon.icns",
    "/.metadata_never_index",
    NULL,
};

struct substr { const char *str; size_t len; };
#define substr(str) ((struct substr){ str, sizeof(str) - 1 })

static const struct substr hidden_basenames[] = {
    substr("desktop.ini"), // Windows Explorer settings
    substr("Thumbs.db"),   // Windows Explorer thumbnails
    substr(".DS_Store"),   // macOS Finder settings
};
#define HIDDEN_BASENAMES_COUNT (sizeof(hidden_basenames) / sizeof(hidden_basenames[0]))

static const struct substr hidden_prefixes[] = {
    substr("._"), // macOS "AppleDouble" metadata files
};
#define HIDDEN_PREFIXES_COUNT (sizeof(hidden_prefixes) / sizeof(hidden_prefixes[0]))

// static bool file_is_fat_hidden (const char *full_path) {
//     struct stat st;
    
//     if (stat(full_path, &st) == 0) {
//         return FAT_ATTR_IS_HID(&st);
//     }
    
//     return false;
// }

static bool path_is_hidden (path_t *path) {
    char *stripped_path = strip_fs_prefix(path_get(path));

    // Check for hidden files based on full path
    for (size_t i = 0; hidden_root_paths[i] != NULL; i++) {
        if (strcmp(stripped_path, hidden_root_paths[i]) == 0) {
            return true;
        }
    }

    char *basename = file_basename(stripped_path);
    size_t basename_len = strlen(basename);

    // Check for hidden files based on filename
    for (size_t i = 0; i < HIDDEN_BASENAMES_COUNT; i++) {
        if (basename_len == hidden_basenames[i].len &&
            strncmp(basename, hidden_basenames[i].str, hidden_basenames[i].len) == 0) {
            return true;
        }
    }
    
    // Check for hidden files based on filename prefix
    for (size_t i = 0; i < HIDDEN_PREFIXES_COUNT; i++) {
        if (basename_len > hidden_prefixes[i].len &&
            strncmp(basename, hidden_prefixes[i].str, hidden_prefixes[i].len) == 0) {
            return true;
        }
    }

    // if (file_is_fat_hidden(path_get(path))) {
    //     return true;
    // }

    return false;
}

static int compare_entry (const void *pa, const void *pb) {
    entry_t *a = (entry_t *) (pa);
    entry_t *b = (entry_t *) (pb);

    if (a->type != b->type) {
        if (a->type == ENTRY_TYPE_DIR) {
            return -1;
        } else if (b->type == ENTRY_TYPE_DIR) {
            return 1;
        } else if (a->type == ENTRY_TYPE_ARCHIVE) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ARCHIVE) {
            return 1;
        } else if (a->type == ENTRY_TYPE_DISK) {
            return -1;
        } else if (b->type == ENTRY_TYPE_DISK) {
            return 1;
        } else if (a->type == ENTRY_TYPE_EMULATOR) {
            return -1;
        } else if (b->type == ENTRY_TYPE_EMULATOR) {
            return 1;
        } else if (a->type == ENTRY_TYPE_IMAGE) {
            return -1;
        } else if (b->type == ENTRY_TYPE_IMAGE) {
            return 1;
        } else if (a->type == ENTRY_TYPE_MUSIC) {
            return -1;
        } else if (b->type == ENTRY_TYPE_MUSIC) {
            return 1;
        } else if (a->type == ENTRY_TYPE_ROM) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ROM) {
            return 1;
        } else if (a->type == ENTRY_TYPE_ROM_CHEAT) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ROM_CHEAT) {
            return 1;
        } else if (a->type == ENTRY_TYPE_ROM_PATCH) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ROM_PATCH) {
            return 1;
        } else if (a->type == ENTRY_TYPE_SAVE) {
            return -1;
        } else if (b->type == ENTRY_TYPE_SAVE) {
            return 1;
        } else if (a->type == ENTRY_TYPE_TEXT) {
            return -1;
        } else if (b->type == ENTRY_TYPE_TEXT) {
            return 1;
        } else if (a->type == ENTRY_TYPE_ROM_META) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ROM_META) {
            return 1;
        }
    }

    return strcasecmp((const char *) (a->name), (const char *) (b->name));
}

static void browser_list_free (menu_t *menu) {
    // Result indices belong to the current list only (including USB reloads).
    rom_search_cancel(&rom_search);
    if (menu->browser.archive) {
        mz_zip_reader_end(&menu->browser.zip);
    }
    menu->browser.archive = false;

    for (int i = menu->browser.entries - 1; i >= 0; i--) {
        free(menu->browser.list[i].name);
    }

    free(menu->browser.list);

    menu->browser.list = NULL;
    menu->browser.list_capacity = 0;
    menu->browser.entries = 0;
    menu->browser.entry = NULL;
    menu->browser.selected = -1;
}

static bool browser_list_reserve(menu_t *menu, int32_t required) {
    if (required <= menu->browser.list_capacity) {
        return false;
    }

    int32_t new_capacity = menu->browser.list_capacity > 0 ? menu->browser.list_capacity : 32;
    while (new_capacity < required) {
        int32_t growth = new_capacity / 2;
        if (growth <= 0 || new_capacity > INT32_MAX - growth) {
            return true;
        }
        new_capacity += growth;
    }

    entry_t *grown = realloc(menu->browser.list, new_capacity * sizeof(entry_t));
    if (!grown) {
        return true;
    }

    menu->browser.list = grown;
    menu->browser.list_capacity = new_capacity;
    return false;
}

static bool load_archive (menu_t *menu) {
    browser_list_free(menu);
    archive_entry_limit_exceeded = false;
    archive_entry_precheck_failed = false;

    uint64_t prechecked_entries = 0;
    if (!zip_try_read_entry_count(path_get(menu->browser.directory), &prechecked_entries)) {
        archive_entry_precheck_failed = true;
        return true;
    }

    if (!is_memory_expanded() && prechecked_entries > ARCHIVE_MAX_ENTRIES_JUMPER_PAK) {
        archive_entry_limit_exceeded = true;
        return true;
    }

    mz_zip_zero_struct(&menu->browser.zip);
    if (!mz_zip_reader_init_file(&menu->browser.zip, path_get(menu->browser.directory), 0)) {
        return true;
    }

    menu->browser.archive = true;
    int32_t zip_entries = (int32_t)mz_zip_reader_get_num_files(&menu->browser.zip);

    if (!is_memory_expanded() && zip_entries > ARCHIVE_MAX_ENTRIES_JUMPER_PAK) {
        archive_entry_limit_exceeded = true;
        browser_list_free(menu);
        return true;
    }

    menu->browser.entries = 0;

    for (int32_t i = 0; i < zip_entries; i++) {
        if (browser_list_reserve(menu, menu->browser.entries + 1)) {
            browser_list_free(menu);
            return true;
        }

        entry_t *entry = &menu->browser.list[menu->browser.entries];

        mz_zip_archive_file_stat info;
        if (!mz_zip_reader_file_stat(&menu->browser.zip, i, &info)) {
            browser_list_free(menu);
            return true;
        }

        entry->name = strdup(info.m_filename);
        if (!entry->name) {
            browser_list_free(menu);
            return true;
        }

        entry->type = ENTRY_TYPE_ARCHIVED;
        entry->size = info.m_uncomp_size;
        entry->index = i;
        menu->browser.entries++;
    }

    if (menu->browser.entries > 0) {
        menu->browser.selected = 0;
        menu->browser.entry = &menu->browser.list[menu->browser.selected];
    }

    qsort(menu->browser.list, menu->browser.entries, sizeof(entry_t), compare_entry);

    return false;
}

static bool load_directory (menu_t *menu) {
    int result;
    dir_t info;

    browser_list_free(menu);
    directory_entry_limit_exceeded = false;

    path_t *path = path_clone(menu->browser.directory);

    result = dir_findfirst(path_get(path), &info);

    while (result == 0) {
        bool hide = false;

        if (!menu->settings.show_protected_entries) {
            path_push(path, info.d_name);
            hide = path_is_hidden(path);
            path_pop(path);
        }

        if (!menu->settings.show_saves_folder) {
            path_push(path, info.d_name);
            // Skip the "saves" directory if it is hidden (this is case sensitive)
            if (strcmp(info.d_name, SAVE_DIRECTORY_NAME) == 0) {
                hide = true;
            }
            path_pop(path);
        }

        if (!menu->settings.show_save_files) {
            path_push(path, info.d_name);
            // Skip save files if they are hidden (this is case sensitive)
            if (file_has_extensions(info.d_name, save_extensions)) {
                hide = true;
            }
            path_pop(path);
        }

        if (!menu->settings.show_cheat_files) {
            path_push(path, info.d_name);
            // Skip cheat files if they are hidden (this is case sensitive)
            if (file_has_extensions(info.d_name, cheat_extensions)) {
                hide = true;
            }
            path_pop(path);
        }

        if (!hide) {
            if (!is_memory_expanded() && menu->browser.entries >= DIRECTORY_MAX_ENTRIES_JUMPER_PAK) {
                path_free(path);
                browser_list_free(menu);
                directory_entry_limit_exceeded = true;
                return true;
            }

            if (browser_list_reserve(menu, menu->browser.entries + 1)) {
                path_free(path);
                browser_list_free(menu);
                return true;
            }

            entry_t *entry = &menu->browser.list[menu->browser.entries];

            entry->name = strdup(info.d_name);
            if (!entry->name) {
                path_free(path);
                browser_list_free(menu);
                return true;
            }

            if (info.d_type == DT_DIR) {
                entry->type = ENTRY_TYPE_DIR;
            } else if (file_has_extensions(entry->name, n64_rom_extensions)) {
                entry->type = ENTRY_TYPE_ROM;
            } else if (file_has_extensions(entry->name, disk_extensions)) {
                entry->type = ENTRY_TYPE_DISK;
            } else if (file_has_extensions(entry->name, patch_extensions)) {
                entry->type = ENTRY_TYPE_ROM_PATCH;
            } else if (file_has_extensions(entry->name, cheat_extensions)) {
                entry->type = ENTRY_TYPE_ROM_CHEAT;
            } else if (file_has_extensions(entry->name, emulator_extensions)) {
                entry->type = ENTRY_TYPE_EMULATOR;
            } else if (file_has_extensions(entry->name, save_extensions)) {
                entry->type = ENTRY_TYPE_SAVE;
            } else if (file_has_extensions(entry->name, image_extensions)) {
                entry->type = ENTRY_TYPE_IMAGE;
            } else if (file_has_extensions(entry->name, text_extensions)) {
                entry->type = ENTRY_TYPE_TEXT;
            } else if (file_has_extensions(entry->name, music_extensions)) {
                entry->type = ENTRY_TYPE_MUSIC;
            } else if (file_has_extensions(entry->name, archive_extensions)) {
                entry->type = ENTRY_TYPE_ARCHIVE;
            } else if (file_has_extensions(entry->name, rom_meta_extensions)) {
                entry->type = ENTRY_TYPE_ROM_META;
            } else {
                entry->type = ENTRY_TYPE_OTHER;
            }

            entry->size = info.d_size;
            entry->index = menu->browser.entries;
            menu->browser.entries++;
        }

        result = dir_findnext(path_get(path), &info);
    }

    path_free(path);

    if (result < -1) {
        browser_list_free(menu);
        return true;
    }

    if (menu->browser.entries > 0) {
        menu->browser.selected = 0;
        menu->browser.entry = &menu->browser.list[menu->browser.selected];
    }

    qsort(menu->browser.list, menu->browser.entries, sizeof(entry_t), compare_entry);

    return false;
}

static bool reload_directory (menu_t *menu) {
    int selected = menu->browser.selected;

    if (load_directory(menu)) {
        return true;
    }

    menu->browser.selected = selected;
    if (menu->browser.selected >= menu->browser.entries) {
        menu->browser.selected = menu->browser.entries - 1;
    }
    if ((menu->browser.selected < 0) && (menu->browser.entries > 0)) {
        menu->browser.selected = 0;
    }
    menu->browser.entry = menu->browser.selected >= 0 ? &menu->browser.list[menu->browser.selected] : NULL;

    return false;
}

static bool push_directory (menu_t *menu, char *directory, bool archive) {
    path_t *previous_directory = path_clone(menu->browser.directory);

    path_push(menu->browser.directory, directory);

    if (archive ? load_archive(menu) : load_directory(menu)) {
        path_free(menu->browser.directory);
        menu->browser.directory = previous_directory;
        return true;
    }

    if (!path_are_match(previous_directory, menu->browser.directory)) {
        rom_search_clear(&rom_search);
    }
    path_free(previous_directory);

    return false;
}

static bool pop_directory (menu_t *menu) {
    path_t *previous_directory = path_clone(menu->browser.directory);

    path_pop(menu->browser.directory);

    if (load_directory(menu)) {
        path_free(menu->browser.directory);
        menu->browser.directory = previous_directory;
        return true;
    }

    for (uint16_t i = 0; i < menu->browser.entries; i++) {
        if (strcmp(menu->browser.list[i].name, path_last_get(previous_directory)) == 0) {
            menu->browser.selected = i;
            menu->browser.entry = &menu->browser.list[menu->browser.selected];
            break;
        }
    }

    if (!path_are_match(previous_directory, menu->browser.directory)) {
        rom_search_clear(&rom_search);
    }
    path_free(previous_directory);

    return false;
}

static bool select_file (menu_t *menu, path_t *file) {
    path_t *previous_directory = path_clone(menu->browser.directory);

    path_free(menu->browser.directory);
    menu->browser.directory = path_clone(file);
    path_pop(menu->browser.directory);

    if (load_directory(menu)) {
        path_free(menu->browser.directory);
        menu->browser.directory = previous_directory;
        return true;
    }

    for (uint16_t i = 0; i < menu->browser.entries; i++) {
        if (strcmp(menu->browser.list[i].name, path_last_get(file)) == 0) {
            menu->browser.selected = i;
            menu->browser.entry = &menu->browser.list[menu->browser.selected];
            break;
        }
    }

    if (!path_are_match(previous_directory, menu->browser.directory)) {
        rom_search_clear(&rom_search);
    }
    path_free(previous_directory);

    return false;
}

static void show_properties (menu_t *menu, void *arg) {
    menu->next_mode = menu->browser.entry->type == ENTRY_TYPE_ARCHIVED ? MENU_MODE_EXTRACT_FILE : MENU_MODE_FILE_INFO;
}

static void delete_entry (menu_t *menu, void *arg) {
    path_t *path = path_clone_push(menu->browser.directory, menu->browser.entry->name);

    if (remove(path_get(path))) {
        menu->browser.valid = false;
        if (menu->browser.entry->type == ENTRY_TYPE_DIR) {
            menu_show_error(menu, "Couldn't delete directory\nDirectory might not be empty");
        } else {
            menu_show_error(menu, "Couldn't delete file");
        }
        path_free(path);
        return;
    }

    path_free(path);

    if (reload_directory(menu)) {
        menu->browser.valid = false;
        menu_show_error(menu, "Couldn't refresh directory contents after delete operation");
    }
}

static void extract_entry (menu_t *menu, void *arg) {
    menu->load_pending.extract_file = true;
    menu->next_mode = MENU_MODE_EXTRACT_FILE;
}

static void set_default_directory (menu_t *menu, void *arg) {
    free(menu->settings.default_directory);
    menu->settings.default_directory = strdup(strip_fs_prefix(path_get(menu->browser.directory)));
    settings_save(&menu->settings);
}

static void open_selected_rom(menu_t *menu) {
    if (menu->load.rom_patch_selecting_rom) {
        rom_info_free_meta(&menu->load.rom_info);
        path_free(menu->load.rom_path);
        menu->load.rom_path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
        menu->load.load_history_id = -1;
        menu->load.load_favorite_id = -1;
        menu->load.rom_patch_selecting_rom = false;
        menu->load.rom_patch_rom_selected = true;
        menu->next_mode = MENU_MODE_LOAD_ROM_PATCH;
    } else {
        menu->next_mode = MENU_MODE_LOAD_ROM;
    }
}

static const char *search_rom_name(void *context, int32_t index) {
    const menu_t *menu = context;
    const entry_t *entry = &menu->browser.list[index];
    return entry->type == ENTRY_TYPE_ROM ? entry->name : NULL;
}

static void refresh_rom_search(menu_t *menu) {
    rom_search_collect(&rom_search, menu->browser.entries, search_rom_name, menu);
}

static void start_rom_search(menu_t *menu, void *arg) {
    (void)arg;
    rom_search_reopen(&rom_search);
    refresh_rom_search(menu);
}

static void process_rom_search(menu_t *menu) {
    if ((menu->actions.lz_context && rom_search.results) ||
        (menu->actions.back && !rom_search.results)) {
        rom_search_cancel(&rom_search);
        sound_play_effect(SFX_EXIT);
        return;
    }

    if (rom_search.results) {
        if (menu->actions.back) {
            rom_search.results = false;
            sound_play_effect(SFX_EXIT);
        } else if (menu->actions.enter) {
            int32_t index = rom_search_selected_index(&rom_search);
            if (index >= 0 && index < menu->browser.entries &&
                menu->browser.list[index].type == ENTRY_TYPE_ROM) {
                menu->browser.selected = index;
                menu->browser.entry = &menu->browser.list[index];
                if (menu->load.rom_patch_selecting_rom) {
                    rom_search_cancel(&rom_search);
                } else {
                    rom_search_suspend(&rom_search);
                }
                sound_play_effect(SFX_ENTER);
                open_selected_rom(menu);
            } else {
                sound_play_effect(SFX_ERROR);
            }
        } else if (menu->actions.go_up || menu->actions.go_down) {
            int delta = menu->actions.go_fast ? 10 : 1;
            if (menu->actions.go_up) delta = -delta;
            if (rom_search_move_result(&rom_search, delta, menu->settings.wrap_file_list_scrolling)) {
                refresh_rom_search(menu);
            }
            if (rom_search.total) sound_play_effect(SFX_CURSOR);
        }
        return;
    }

    if (menu->actions.settings) {
        rom_search.results = true;
        sound_play_effect(SFX_ENTER);
    } else if (menu->actions.enter) {
        if (rom_search_append(&rom_search)) {
            refresh_rom_search(menu);
            sound_play_effect(SFX_ENTER);
        } else {
            sound_play_effect(SFX_ERROR);
        }
    } else if (menu->actions.options) {
        if (rom_search_erase(&rom_search)) {
            refresh_rom_search(menu);
            sound_play_effect(SFX_EXIT);
        }
    } else if (menu->actions.lz_context) {
        if (rom_search_clear(&rom_search)) {
            refresh_rom_search(menu);
            sound_play_effect(SFX_EXIT);
        }
    } else if (menu->actions.go_up || menu->actions.go_down ||
               menu->actions.go_left || menu->actions.go_right) {
        int dx = (int)menu->actions.go_right - (int)menu->actions.go_left;
        int dy = (int)menu->actions.go_down - (int)menu->actions.go_up;
        rom_search_move_key(&rom_search, dx, dy);
        sound_play_effect(SFX_CURSOR);
    }
}

static void draw_rom_search(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);
    ui_components_background_draw();

    if (rom_search.results) {
        ui_components_tabs_common_draw(0);
        ui_components_layout_draw_tabbed();
        // Render a bounded page using the ordinary file list and name ticker.
        entry_t page[ROM_SEARCH_PAGE_SIZE];
        for (int32_t i = 0; i < rom_search.page_count; i++) {
            page[i] = menu->browser.list[rom_search.page[i]];
        }
        char header[ROM_SEARCH_QUERY_MAX + 48];
        snprintf(header, sizeof(header), "Search: %s (%ld-%ld of %ld)",
                 rom_search.length ? rom_search.query : "All ROMs",
                 (long)(rom_search.total ? rom_search.page_start + 1 : 0),
                 (long)(rom_search.page_start + rom_search.page_count),
                 (long)rom_search.total);
        ui_components_file_list_draw_search(page, rom_search.page_count,
            rom_search.page_count ? rom_search.selected - rom_search.page_start : -1,
            ROM_SEARCH_PAGE_SIZE, header, "No matching ROMs", rom_search.query);
        ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
            "A: Select ROM\nB: Edit search\nL|Z: Cancel");
        ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP,
            "Up/Down: Browse\nC-Up/Down: Fast Scroll");
    } else {
        ui_components_layout_draw();
        ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
            "SEARCH ROMS IN THIS FOLDER\n\n%s\n%ld matching ROMs",
            rom_search.length ? rom_search.query : "(All ROMs)", (long)rom_search.total);

        const int cell_width = 48;
        const int cell_height = 36;
        const int left = DISPLAY_CENTER_X - ROM_SEARCH_COLUMNS * cell_width / 2;
        const int top = VISIBLE_AREA_Y0 + 101;
        for (int i = 0; i < ROM_SEARCH_COLUMNS * ROM_SEARCH_ROWS; i++) {
            int x = left + (i % ROM_SEARCH_COLUMNS) * cell_width;
            int y = top + (i / ROM_SEARCH_COLUMNS) * cell_height;
            if (i == rom_search.key) {
                ui_components_box_draw(x + 2, y + 2, x + cell_width - 2,
                    y + cell_height - 2, CONTEXT_MENU_HIGHLIGHT_COLOR);
            }
            char label[2] = { rom_search_keys[i], '\0' };
            rdpq_text_print(&(rdpq_textparms_t){
                    .width = cell_width, .height = cell_height,
                    .align = ALIGN_CENTER, .valign = VALIGN_CENTER,
                }, FNT_DEFAULT, x, y, label[0] == ' ' ? "Space" : label);
        }
        // Preview the first matches, even after editing from a later results
        // page. Render literal spans just as the file list does so filenames
        // are not interpreted as inline style controls.
        const int preview_y = top + ROM_SEARCH_ROWS * cell_height + 8;
        const int preview_x = VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL;
        rdpq_text_print(&(rdpq_textparms_t){ .style_id = STL_GRAY },
            FNT_DEFAULT, preview_x, preview_y,
            rom_search.preview_count ? "First matches:" : "No matching ROMs");

        if (rom_search.preview_count) {
            const int names_y = preview_y + TAB_HEIGHT;
            rdpq_paragraph_builder_begin(&(rdpq_textparms_t){
                    .width = VISIBLE_AREA_WIDTH - 2 * TEXT_MARGIN_HORIZONTAL,
                    .height = LAYOUT_ACTIONS_SEPARATOR_Y - names_y - TEXT_MARGIN_VERTICAL,
                    .wrap = WRAP_ELLIPSES,
                    .line_spacing = TEXT_LINE_SPACING_ADJUST,
                }, FNT_DEFAULT, NULL);
            for (int32_t i = 0; i < rom_search.preview_count; i++) {
                const char *name = menu->browser.list[rom_search.preview[i]].name;
                if (i) rdpq_paragraph_builder_newline();
                ui_components_search_name_span(name, rom_search.query);
            }
            rdpq_paragraph_t *layout = rdpq_paragraph_builder_end();
            if (layout) {
                rdpq_paragraph_render(layout, preview_x, names_y);
                rdpq_paragraph_free(layout);
            }
        }

        ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
            "A: Add character\nR: Backspace\nB: Cancel");
        ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP,
            "Start: Show results\nL|Z: Clear query\nD-Pad / Stick: Move");
    }
    rdpq_detach_show();
}

static component_context_menu_t entry_context_menu = {
    .list = {
        { .text = "Search ROMs in this folder", .action = start_rom_search },
        { .text = "Show entry properties", .action = show_properties },
        { .text = "Delete selected entry", .action = delete_entry },
        { .text = "Set current directory as default", .action = set_default_directory },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t archive_context_menu = {
    .list = {
        { .text = "Show entry properties", .action = show_properties },
        { .text = "Extract selected entry", .action = extract_entry },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static void set_menu_next_mode (menu_t *menu, void *arg) {
    menu_mode_t next_mode = (menu_mode_t) (arg);
    menu->next_mode = next_mode;
}

static component_context_menu_t settings_context_menu = {
    .list = {
        { .text = "Controller Pak manager", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_CONTROLLER_PAKFS) },
        { .text = "Menu settings", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_SETTINGS_EDITOR) },
        { .text = "Time (RTC) settings", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_RTC) },
        { .text = "Device information", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_CREDITS) },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static void process (menu_t *menu) {
    if (ui_components_context_menu_process(menu, menu->browser.archive ? &archive_context_menu : &entry_context_menu)) {
        return;
    }

    if (ui_components_context_menu_process(menu, &settings_context_menu)) {
        return;
    }

    int scroll_speed = menu->actions.go_fast ? 10 : 1;

    if (menu->browser.entries > 1) {
        if (menu->actions.go_up) {
            menu->browser.selected -= scroll_speed;
            if (menu->settings.wrap_file_list_scrolling) {
                // Wrap around to end if we go past the beginning
                menu->browser.selected = (menu->browser.selected % menu->browser.entries + menu->browser.entries) % menu->browser.entries;
            } else {
                // Clamp to beginning
                if (menu->browser.selected < 0) {
                    menu->browser.selected = 0;
                }
            }
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_down) {
            menu->browser.selected += scroll_speed;
            if (menu->settings.wrap_file_list_scrolling) {
                // Wrap around to beginning if we go past the end
                menu->browser.selected = menu->browser.selected % menu->browser.entries;
            } else {
                // Clamp to end
                if (menu->browser.selected >= menu->browser.entries) {
                    menu->browser.selected = menu->browser.entries - 1;
                }
            }
            sound_play_effect(SFX_CURSOR);
        }
        menu->browser.entry = &menu->browser.list[menu->browser.selected];
    }

    if (menu->actions.enter && menu->browser.entry) {
        if (menu->load.rom_patch_selecting_rom &&
            menu->browser.entry->type != ENTRY_TYPE_DIR &&
            menu->browser.entry->type != ENTRY_TYPE_ROM) {
            sound_play_effect(SFX_ERROR);
            menu_show_error(menu, "Choose an N64 ROM to patch");
            return;
        }
        sound_play_effect(SFX_ENTER);
        switch (menu->browser.entry->type) {
            case ENTRY_TYPE_ARCHIVE:
                if (push_directory(menu, menu->browser.entry->name, true)) {
                    menu->browser.valid = false;
                    menu_show_error(
                        menu,
                        archive_entry_limit_exceeded
                            ? "Archive is too large for Jumper Pak\nUse a smaller archive or an Expansion Pak"
                            : archive_entry_precheck_failed
                                ? "Could not inspect archive safely\nTry another archive"
                            : "Couldn't open file archive"
                    );
                }
                break;
            case ENTRY_TYPE_ARCHIVED:
                menu->next_mode = MENU_MODE_EXTRACT_FILE;
                break;
            case ENTRY_TYPE_DIR:
                if (push_directory(menu, menu->browser.entry->name, false)) {
                    menu->browser.valid = false;
                    menu_show_error(
                        menu,
                        directory_entry_limit_exceeded
                            ? "Directory is too large for Jumper Pak\nUse an Expansion Pak"
                            : "Couldn't open next directory"
                    );
                }
                break;
            case ENTRY_TYPE_DISK:
                menu->next_mode = MENU_MODE_LOAD_DISK;
                break;
            case ENTRY_TYPE_EMULATOR:
                menu->next_mode = MENU_MODE_LOAD_EMULATOR;
                break;
            case ENTRY_TYPE_IMAGE:
                menu->next_mode = MENU_MODE_IMAGE_VIEWER;
                break;
            case ENTRY_TYPE_MUSIC:
                menu->next_mode = MENU_MODE_MUSIC_PLAYER;
                break;
            case ENTRY_TYPE_ROM:
                open_selected_rom(menu);
                break;
            case ENTRY_TYPE_ROM_CHEAT:
                // Try the Datel Code Editor first; it falls back to the text viewer
                // itself if the file can't actually be read as a cheat file.
                menu->datel_editor.standalone_path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
                menu->datel_editor.return_mode = MENU_MODE_BROWSER;
                menu->next_mode = MENU_MODE_DATEL_CODE_EDITOR;
                break;
            case ENTRY_TYPE_ROM_PATCH:
                path_free(menu->load.rom_patch_path);
                menu->load.rom_patch_path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
                menu->load.rom_patch_selecting_rom = true;
                menu->load.rom_patch_rom_selected = false;
                menu->next_mode = MENU_MODE_LOAD_ROM_PATCH;
                break;
            case ENTRY_TYPE_TEXT:
                menu->text_viewer.return_mode = MENU_MODE_BROWSER;
                menu->text_viewer.content = NULL;
                menu->next_mode = MENU_MODE_TEXT_VIEWER;
                break;
            case ENTRY_TYPE_ROM_META:
                menu->next_mode = MENU_MODE_FILE_INFO; // FIXME: Implement MENU_MODE_LOAD_ROM_META.
                break;

            default:
                menu->next_mode = MENU_MODE_FILE_INFO;
                break;
        }
    } else if ((menu->actions.lz_context && menu->load.rom_patch_selecting_rom) ||
               (menu->actions.back && menu->load.rom_patch_selecting_rom &&
                path_is_root(menu->browser.directory))) {
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_selecting_rom = false;
        menu->load.rom_patch_rom_selected = false;
        sound_play_effect(SFX_EXIT);
    } else if (menu->actions.back && !path_is_root(menu->browser.directory)) {
        if (pop_directory(menu)) {
            menu->browser.valid = false;
            menu_show_error(
                menu,
                directory_entry_limit_exceeded
                    ? "Directory is too large for Jumper Pak\nUse an Expansion Pak"
                    : "Couldn't open last directory"
            );
        }
        sound_play_effect(SFX_EXIT);
    } else if (menu->actions.options && menu->browser.entry) {
        ui_components_context_menu_show(menu->browser.archive ? &archive_context_menu : &entry_context_menu);
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.settings) {
        ui_components_context_menu_show(&settings_context_menu);
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.go_right) {
        menu->next_mode = MENU_MODE_HISTORY;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_left) {
        menu->next_mode = MENU_MODE_FAVORITE;
        sound_play_effect(SFX_CURSOR);
    }
}

static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();

    ui_components_tabs_common_draw(0);

    ui_components_layout_draw_tabbed();

    ui_components_file_list_draw(menu->browser.list, menu->browser.entries, menu->browser.selected, LIST_ENTRIES, true, NULL, NULL);

    const char *action = NULL;

    if (menu->load.rom_patch_selecting_rom && menu->browser.entry) {
        switch (menu->browser.entry->type) {
            case ENTRY_TYPE_DIR: action = "A: Open folder"; break;
            case ENTRY_TYPE_ROM: action = "A: Select ROM"; break;
            default: action = "A: Choose a ROM"; break;
        }
    } else if (menu->browser.entry) {
        switch (menu->browser.entry->type) {
            case ENTRY_TYPE_DIR: action = "A: Enter"; break;
            case ENTRY_TYPE_ROM: action = "A: Load"; break;
            case ENTRY_TYPE_DISK: action = "A: Load"; break;
            case ENTRY_TYPE_IMAGE: action = "A: Show"; break;
            case ENTRY_TYPE_TEXT: action = "A: View"; break;
            case ENTRY_TYPE_ROM_CHEAT: action = "A: Edit"; break;
            case ENTRY_TYPE_MUSIC: action = "A: Play"; break;
            case ENTRY_TYPE_ARCHIVE: action = "A: Open"; break;
            default: action = "A: Info"; break;
        }
    }

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s\n"
        "%s\n"
        "^%02XB: Back^00",
        menu->browser.entries == 0 ? "" : action,
        menu->load.rom_patch_selecting_rom ? "^00L|Z: Cancel patch^00" : "",
        path_is_root(menu->browser.directory) && !menu->load.rom_patch_selecting_rom
            ? STL_GRAY
            : STL_DEFAULT
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "^%02XStart: Settings^00\n"
        "^%02XR:  Options^00",
        menu->browser.entries == 0 ? STL_GRAY : STL_DEFAULT,
        menu->browser.entries == 0 ? STL_GRAY : STL_DEFAULT
    );

    if (menu->current_time >= 0) {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "C-▼/▲ Fast Scroll | ◀ Tabs ▶ \n"
            "%s",
            ctime(&menu->current_time)
        );
    } else {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "C-▼/▲ Fast Scroll | ◀ Tabs ▶ \n"
            "\n"
        );
    }

    ui_components_context_menu_draw(menu->browser.archive ? &archive_context_menu : &entry_context_menu);

    ui_components_context_menu_draw(&settings_context_menu);

    rdpq_detach_show();
}


static void reload_if_requested (menu_t *menu) {
    // An open archive keeps the request until the browser goes out of the archive
    if (!menu->browser.reload || menu->browser.archive) {
        return;
    }

    // An open context menu keeps the request, because its actions use the selected entry
    if ((entry_context_menu.row_selected >= 0) || (archive_context_menu.row_selected >= 0)) {
        return;
    }

    menu->browser.reload = false;
    if (reload_directory(menu)) {
        menu_show_error(
            menu,
            directory_entry_limit_exceeded
                ? "Current directory is too large for Jumper Pak\nUse an Expansion Pak"
                : "Error while reloading current directory"
        );
        menu->browser.valid = false;
    }
}

void view_browser_request_rom_search_resume(void) {
    rom_search_request_resume(&rom_search);
}

void view_browser_init (menu_t *menu) {
    rom_search.active = false;
    if (!menu->browser.valid) {
        // An invalid browser may have been redirected to a different folder.
        rom_search_clear(&rom_search);
        ui_components_context_menu_init(&entry_context_menu);
        ui_components_context_menu_init(&archive_context_menu);
        ui_components_context_menu_init(&settings_context_menu);
        if (load_directory(menu)) {
            path_free(menu->browser.directory);
            menu->browser.directory = path_init(menu->storage_prefix, "");
            menu_show_error(
                menu,
                directory_entry_limit_exceeded
                    ? "Initial directory is too large for Jumper Pak\nUse an Expansion Pak"
                    : "Error while opening initial directory"
            );
        } else {
            menu->browser.valid = true;
        }
    }

    if (menu->browser.select_file) {
        if (select_file(menu, menu->browser.select_file)) {
            menu->browser.valid = false;
            menu_show_error(
                menu,
                directory_entry_limit_exceeded
                    ? "Target directory is too large for Jumper Pak\nUse an Expansion Pak"
                    : "Error while navigating to file"
            );
        }
        path_free(menu->browser.select_file);
        menu->browser.select_file = NULL;
    }

    reload_if_requested(menu);

    // A list reload, directory change, invalid browser, or non-ROM-info
    // return must never reactivate cached result indices.
    int32_t selected = menu->browser.selected;
    bool same_list = rom_search.resume_requested && menu->browser.valid &&
        menu->browser.list && menu->browser.entry && !menu->browser.archive &&
        !menu->browser.reload && !menu->load.rom_patch_selecting_rom &&
        selected >= 0 && selected < menu->browser.entries &&
        menu->browser.entry == &menu->browser.list[selected] &&
        menu->browser.entry->type == ENTRY_TYPE_ROM;
    rom_search_resume(&rom_search, same_list, selected);
}

void view_browser_display (menu_t *menu, surface_t *display) {
    // Files can change while the browser is on screen (see usb_comm.c).
    // Consume this frame's input if a reload cancels an active search.
    bool was_searching = rom_search.active;
    if (menu->browser.valid) {
        reload_if_requested(menu);
    }

    if (was_searching) {
        if (rom_search.active) process_rom_search(menu);
        if (rom_search.active) draw_rom_search(menu, display);
        else draw(menu, display);
        return;
    }

    process(menu);
    // The context menu must finish its normal draw to dismiss itself when
    // its Search action opens the modal. Search rendering starts next frame.
    draw(menu, display);
}
