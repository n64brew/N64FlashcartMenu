/**
 * @file bookkeeping.c
 * @brief Bookkeeping functions for history and favorites
 * @ingroup menu
 */

#include <rdk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <sys/stat.h>
#include "ini_parser.h"

#include "bookkeeping.h"
#include "path.h"

static char *history_path = NULL;
static bool bookkeeping_available;

// The INI parser supports only 64 pairs per section. Each item uses three.
// Keep the original section and put additional slots in a second section.
#define FAVORITES_FIRST_SECTION 16
#define FAVORITE_PATH_MAX 254
#define BOOKKEEPING_PATH_MAX 255 // INI values have a 256-byte buffer, including NUL.

// Older firmware rewrites history.ini from scratch and emits no comments.
// Mark primary writes before any INI data so interrupted new-format writes
// can be distinguished from a successful save by older firmware.
static const char history_write_tag[] = "; N64FlashcartMenu bookkeeping\n";

bool bookkeeping_folder_path_valid(const char *path) {
    if (!path || path[0] != '/' || strlen(path) > FAVORITE_PATH_MAX) return false;
    if (path[1] == 0) return true;
    const char *component = path + 1;
    for (const char *p = component; ; p++) {
        unsigned char c = (unsigned char)*p;
        if (!c || c == '/') {
            size_t n = p - component;
            if (!n || (n == 1 && component[0] == '.') ||
                (n == 2 && component[0] == '.' && component[1] == '.')) return false;
            if (!c) return true;
            component = p + 1;
        } else if (c < 32 || c == 127 || c == ':' || c == '\\') {
            return false;
        }
    }
}

static char *history_suffix(const char *suffix) {
    size_t n = strlen(history_path) + strlen(suffix) + 1;
    char *path = malloc(n);
    if (path) snprintf(path, n, "%s%s", history_path, suffix);
    return path;
}

// 0: absent, 1: regular file, -1: inaccessible or not a file.
static int history_file_state(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return errno == ENOENT ? 0 : -1;
    return S_ISREG(st.st_mode) ? 1 : -1;
}

// The target filesystems implement stdio and unlink, but not POSIX rename.
// Copy using a bounded buffer and check both read and write completion.
static bool history_copy(const char *source, const char *destination, bool tag_primary) {
    FILE *input = fopen(source, "rb");
    if (!input) return false;
    FILE *output = fopen(destination, "wb");
    if (!output) {
        fclose(input);
        return false;
    }
    unsigned char buffer[512];
    bool ok = true;
    size_t size = fread(buffer, 1, sizeof(buffer), input);
    const size_t tag_size = sizeof(history_write_tag) - 1;
    if (tag_primary && (size < tag_size || memcmp(buffer, history_write_tag, tag_size) != 0)) {
        ok = fwrite(history_write_tag, 1, tag_size, output) == tag_size;
    }
    while (ok && size != 0) {
        if (fwrite(buffer, 1, size, output) != size) {
            ok = false;
            break;
        }
        size = fread(buffer, 1, sizeof(buffer), input);
    }
    if (ferror(input)) ok = false;
    if (fclose(output) != 0) ok = false;
    if (fclose(input) != 0) ok = false;
    return ok;
}

// Even a partial tag identifies the new writer. An empty or untagged
// primary is ambiguous: never automatically replace it with a backup.
static bool history_primary_tagged(void) {
    FILE *file = fopen(history_path, "rb");
    if (!file) return false;
    char tag[sizeof(history_write_tag) - 1];
    size_t size = fread(tag, 1, sizeof(tag), file);
    bool ok = !ferror(file) && size > 0 && memcmp(tag, history_write_tag, size) == 0;
    return fclose(file) == 0 && ok;
}

static bool history_files_equal(const char *left, const char *right) {
    FILE *a = fopen(left, "rb");
    if (!a) return false;
    FILE *b = fopen(right, "rb");
    if (!b) {
        fclose(a);
        return false;
    }
    unsigned char x[512], y[512];
    bool ok = true;
    while (true) {
        size_t nx = fread(x, 1, sizeof(x), a);
        size_t ny = fread(y, 1, sizeof(y), b);
        if (ferror(a) || ferror(b) || nx != ny || memcmp(x, y, nx) != 0) {
            ok = false;
            break;
        }
        if (nx < sizeof(x)) break;
    }
    if (fclose(a) != 0) ok = false;
    if (fclose(b) != 0) ok = false;
    return ok;
}

static bool history_remove(const char *path) {
    int state = history_file_state(path);
    return state == 0 || (state == 1 && remove(path) == 0);
}

// Created only after the backup has been completely written and closed.
// Its presence means the primary might be incomplete, even if it exists.
static bool history_mark_pending(const char *marker) {
    if (history_file_state(marker) != 0) return false;
    FILE *file = fopen(marker, "wb");
    return file && fclose(file) == 0;
}

static bool history_restore(const char *backup, const char *marker) {
    if (history_file_state(backup) != 1 ||
        history_file_state(history_path) < 0 ||
        !history_copy(backup, history_path, true) || !history_remove(marker)) return false;
    // The primary is authoritative once the marker has been removed.
    history_remove(backup);
    return true;
}

bool bookkeeping_is_available(void) {
    return bookkeeping_available;
}

/**
 * @brief Initialize the bookkeeping system with the specified path.
 * 
 * @param path Path to the history file.
 */
void bookkeeping_init (char *path) {
    if (history_path) {
        free(history_path);
    }
    history_path = strdup(path);
    bookkeeping_available = history_path != NULL;
}

/**
 * @brief Load a list of bookkeeping items from an INI file.
 * 
 * @param list Pointer to the list of bookkeeping items.
 * @param count Number of items in the list.
 * @param ini Pointer to the INI file structure.
 * @param group Name of the group in the INI file.
 */
static void bookkeeping_ini_load_list(bookkeeping_item_t *list, uint16_t count, ini_t *ini, const char *group) {
    char buf[64];
    for(uint16_t i = 0; i < count; i++) {
        snprintf(buf, sizeof(buf), "%d_type", i);
        int type = ini_get_int(ini, group, buf, BOOKKEEPING_TYPE_EMPTY);
        if (type <= BOOKKEEPING_TYPE_EMPTY || type > BOOKKEEPING_TYPE_FOLDER) continue;
        snprintf(buf, sizeof(buf), "%d_primary_path", i);
        const char *primary = ini_get_string(ini, group, buf, "");
        snprintf(buf, sizeof(buf), "%d_secondary_path", i);
        const char *secondary = ini_get_string(ini, group, buf, "");
        if (type == BOOKKEEPING_TYPE_FOLDER &&
            (strcmp(group, "history") == 0 || !bookkeeping_folder_path_valid(primary) || *secondary)) continue;
        if (!*primary) continue;
        list[i].primary_path = path_create(primary);
        list[i].secondary_path = *secondary ? path_create(secondary) : NULL;
        list[i].bookkeeping_type = type;
    }
}

/**
 * @brief Load the bookkeeping history and favorites from the history file.
 * 
 * @param history Pointer to the bookkeeping structure.
 */
void bookkeeping_load (bookkeeping_t *history) {
    if (!bookkeeping_available) return;
    char *backup = history_suffix(".bak");
    char *marker = history_suffix(".txn");
    ini_t *bookkeeping_ini = NULL;
    if (!backup || !marker) goto done;
    int primary = history_file_state(history_path);
    int pending = history_file_state(marker);
    int saved = history_file_state(backup);
    if (primary < 0 || pending < 0) goto done;
    if (saved < 0) {
        // An invalid sidecar must not prevent reading a trusted primary,
        // but do not allow any writes until the storage is repaired.
        bookkeeping_available = false;
        if (pending == 0 && primary == 1) bookkeeping_ini = ini_load(history_path);
        goto done;
    }

    if (pending == 1 || (primary == 0 && saved == 1)) {
        // Also recover a backup left by the earlier save implementation.
        // If recovery fails, load the intact backup read-only instead of
        // accepting a potentially partial primary.
        if (saved != 1) goto done;
        if (pending == 1 && primary == 1 && !history_primary_tagged()) {
            // Older firmware may have saved to the primary while a recovery
            // was pending. If the files are identical, no restore is needed.
            // Otherwise preserve BOTH versions and require manual resolution.
            if (history_files_equal(history_path, backup) && history_remove(marker)) {
                history_remove(backup);
            } else {
                bookkeeping_available = false;
                struct stat st;
                // An empty primary may be a failed write, so show the backup
                // read-only rather than hiding its recoverable entries.
                bookkeeping_ini = stat(history_path, &st) == 0 && st.st_size == 0
                    ? ini_load(backup) : ini_load(history_path);
                debugf("[BOOKKEEPING] Ambiguous pending recovery; keeping primary and backup\n");
                goto done;
            }
        } else {
            bool marked = pending == 1 || history_mark_pending(marker);
            if (!marked || !history_restore(backup, marker)) {
                bookkeeping_available = false;
                bookkeeping_ini = ini_load(backup);
                goto done;
            }
        }
        primary = 1;
    }

    // A missing configuration on a new installation is not a read error.
    bookkeeping_ini = primary == 0 ? ini_create() : ini_load(history_path);

done:
    free(backup);
    free(marker);
    if (bookkeeping_ini == NULL) {
        bookkeeping_available = false;
        debugf("[BOOKKEEPING] Failed to load INI from %s\n", history_path);
        return;
    }
    bookkeeping_ini_load_list(history->history_items, HISTORY_COUNT, bookkeeping_ini, "history");
    bookkeeping_ini_load_list(history->favorite_items, FAVORITES_FIRST_SECTION, bookkeeping_ini, "favorite");
    bookkeeping_ini_load_list(history->favorite_items + FAVORITES_FIRST_SECTION,
        FAVORITES_COUNT - FAVORITES_FIRST_SECTION, bookkeeping_ini, "favorite_extra");

    ini_free(bookkeeping_ini);
}

/**
 * @brief Save a list of bookkeeping items to an INI file.
 * 
 * @param list Pointer to the list of bookkeeping items.
 * @param count Number of items in the list.
 * @param ini Pointer to the INI file structure.
 * @param group Name of the group in the INI file.
 */
static bool bookkeeping_ini_save_list(bookkeeping_item_t *list, uint16_t count, ini_t *ini, const char *group) {
    char buf[64];
    for (uint16_t i = 0; i < count; i++) {
        if (list[i].bookkeeping_type == BOOKKEEPING_TYPE_EMPTY) continue;
        snprintf(buf, sizeof(buf), "%d_primary_path", i);
        const char *primary = list[i].primary_path ? path_get(list[i].primary_path) : "";
        ini_set_string(ini, group, buf, primary);
        const char *stored = ini_get_string(ini, group, buf, NULL);
        if (!stored || strcmp(stored, primary) != 0) return false;

        snprintf(buf, sizeof(buf), "%d_secondary_path", i);
        const char *secondary = list[i].secondary_path ? path_get(list[i].secondary_path) : "";
        ini_set_string(ini, group, buf, secondary);
        stored = ini_get_string(ini, group, buf, NULL);
        if (!stored || strcmp(stored, secondary) != 0) return false;

        snprintf(buf, sizeof(buf), "%d_type", i);
        ini_set_int(ini, group, buf, list[i].bookkeeping_type);
        if (ini_get_int(ini, group, buf, -1) != (int)list[i].bookkeeping_type) return false;
    }
    return true;
}

/**
 * @brief Save the bookkeeping history and favorites to the history file.
 * 
 * @param history Pointer to the bookkeeping structure.
 */
bool bookkeeping_save(bookkeeping_t *history) {
    if (!bookkeeping_available) return false;
    ini_t *ini = ini_create();
    char *temp = history_suffix(".tmp");
    char *backup = history_suffix(".bak");
    char *marker = history_suffix(".txn");
    bool ok = false;
    if (!ini || !temp || !backup || !marker) goto done;
    if (!bookkeeping_ini_save_list(history->history_items, HISTORY_COUNT, ini, "history") ||
        !bookkeeping_ini_save_list(history->favorite_items, FAVORITES_FIRST_SECTION, ini, "favorite") ||
        !bookkeeping_ini_save_list(history->favorite_items + FAVORITES_FIRST_SECTION,
            FAVORITES_COUNT - FAVORITES_FIRST_SECTION, ini, "favorite_extra")) goto done;

    if (history_file_state(temp) < 0 || !ini_save(ini, temp)) goto done;
    int primary = history_file_state(history_path);
    int saved = history_file_state(backup);
    if (history_file_state(marker) != 0) {
        bookkeeping_available = false;
        goto done;
    }
    if (primary < 0 || saved < 0) goto done;

    if (primary == 0) {
        // Establish an empty prior configuration for the first transaction.
        // Do not overwrite any orphaned backup if storage changed mid-session.
        if (saved != 0) {
            bookkeeping_available = false;
            goto done;
        }
        FILE *empty = fopen(history_path, "wb");
        if (!empty || fclose(empty) != 0) goto done;
    }

    if (!history_copy(history_path, backup, false)) goto done;
    if (!history_mark_pending(marker)) {
        // A failed close may have created the marker. Leave the old primary
        // untouched and the complete backup available for restart recovery.
        if (history_file_state(marker) != 0) bookkeeping_available = false;
        goto done;
    }
    if (!history_copy(temp, history_path, true) || !history_remove(marker)) {
        if (!history_restore(backup, marker)) bookkeeping_available = false;
        goto done;
    }
    // A stale backup without a marker is harmless when the primary exists.
    history_remove(backup);
    ok = true;

done:
    if (!ok) debugf("[BOOKKEEPING] Failed to save history to %s\n", history_path);
    if (temp) history_remove(temp);
    if (ini) ini_free(ini);
    free(temp);
    free(backup);
    free(marker);
    return ok;
}

/**
 * @brief Check if two bookkeeping items match.
 * 
 * @param left Pointer to the first bookkeeping item.
 * @param right Pointer to the second bookkeeping item.
 * @return true if the items match, false otherwise.
 */
static bool bookkeeping_item_match(bookkeeping_item_t *left, bookkeeping_item_t *right) {
    if(left != NULL && right != NULL) {
        return path_are_match(left->primary_path, right->primary_path) && path_are_match(left->secondary_path, right->secondary_path) && left->bookkeeping_type == right->bookkeeping_type;
    }

    return false;
}

/**
 * @brief Clear a bookkeeping item.
 * 
 * @param item Pointer to the bookkeeping item.
 * @param leave_null Flag indicating whether to leave the paths as NULL.
 */
static void bookkeeping_clear_item(bookkeeping_item_t *item, bool leave_null) {
    if(item->primary_path != NULL){
        path_free(item->primary_path);

        if(leave_null) {
            item->primary_path = NULL;
        } else {
            item->primary_path = path_create("");
        }
    }
    if(item->secondary_path != NULL){
        path_free(item->secondary_path);

        if(leave_null) {
            item->secondary_path = NULL;
        } else {
            item->secondary_path = path_create("");
        }
    }
    item->bookkeeping_type = BOOKKEEPING_TYPE_EMPTY;
}

/**
 * @brief Copy a bookkeeping item.
 * 
 * @param source Pointer to the source bookkeeping item.
 * @param destination Pointer to the destination bookkeeping item.
 */
static void bookkeeping_copy_item(bookkeeping_item_t *source, bookkeeping_item_t *destination) {
    bookkeeping_clear_item(destination, true);

    destination->primary_path =  source->primary_path != NULL ? path_clone(source->primary_path) : path_create("");   
    destination->secondary_path = source->secondary_path != NULL ? path_clone(source->secondary_path) : path_create("");
    destination->bookkeeping_type = source->bookkeeping_type;
}

/**
 * @brief Move bookkeeping items down in the list.
 * 
 * @param list Pointer to the list of bookkeeping items.
 * @param start Start index.
 * @param end End index.
 */
static void bookkeeping_move_items_down(bookkeeping_item_t *list, int start, int end) {
    int current = end;

    do {
        if(current <= start || current < 0) {
            break;
        }        

        bookkeeping_copy_item(&list[current - 1], &list[current]);
        current--;
    } while(true);
}

/**
 * @brief Insert a bookkeeping item at the top of the list.
 * 
 * @param list Pointer to the list of bookkeeping items.
 * @param count Number of items in the list.
 * @param new_item Pointer to the new bookkeeping item.
 */
static void bookkeeping_insert_top(bookkeeping_item_t *list, int count, bookkeeping_item_t *new_item) {
    // if it matches the top of the list already then nothing to do
    if(bookkeeping_item_match(&list[0], new_item)) {
        return;
    }

    // if the top isn't empty then we need to move things around
    if(list[0].bookkeeping_type != BOOKKEEPING_TYPE_EMPTY) {
        int found_at = -1;
        for(int i = 1; i < count; i++) {
            if(bookkeeping_item_match(&list[i], new_item)){
                found_at = i;
                break;
            }
        }

        if(found_at == -1) {
            bookkeeping_move_items_down(list, 0, count - 1);
        } else {
            bookkeeping_move_items_down(list, 0, found_at);
        }
    }
    
    bookkeeping_copy_item(new_item, &list[0]);
}

static bool bookkeeping_paths_fit(path_t *primary_path, path_t *secondary_path) {
    return path_has_value(primary_path) && strlen(path_get(primary_path)) <= BOOKKEEPING_PATH_MAX &&
        (!path_has_value(secondary_path) || strlen(path_get(secondary_path)) <= BOOKKEEPING_PATH_MAX);
}

/**
 * @brief Add a new item to the bookkeeping history.
 * 
 * @param bookkeeping Pointer to the bookkeeping structure.
 * @param primary_path Pointer to the primary path.
 * @param secondary_path Pointer to the secondary path.
 * @param type The type of the bookkeeping item.
 */
void bookkeeping_history_add(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type) {
    if (type < BOOKKEEPING_TYPE_ROM || type > BOOKKEEPING_TYPE_PATCH ||
        !bookkeeping_paths_fit(primary_path, secondary_path)) return;
    bookkeeping_item_t new_item = {
        .primary_path = primary_path,
        .secondary_path = secondary_path,
        .bookkeeping_type = type
    };

    bookkeeping_insert_top(bookkeeping->history_items, HISTORY_COUNT, &new_item);
    bookkeeping_save(bookkeeping);
}

/**
 * @brief Add a new item to the bookkeeping favorites.
 * 
 * @param bookkeeping Pointer to the bookkeeping structure.
 * @param primary_path Pointer to the primary path.
 * @param secondary_path Pointer to the secondary path.
 * @param type The type of the bookkeeping item.
 */
favorite_result_t bookkeeping_favorite_add(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type) {
    if (!bookkeeping_available) return FAVORITE_IO_ERROR;
    if (!bookkeeping_paths_fit(primary_path, secondary_path) ||
        (type == BOOKKEEPING_TYPE_FOLDER &&
         (!bookkeeping_folder_path_valid(path_get(primary_path)) || path_has_value(secondary_path)))) {
        return FAVORITE_INVALID;
    }
    if (type < BOOKKEEPING_TYPE_ROM || type > BOOKKEEPING_TYPE_FOLDER) return FAVORITE_INVALID;

    bookkeeping_item_t new_item = { primary_path, secondary_path, type };
    bookkeeping_item_t *items = bookkeeping->favorite_items;
    int slot = -1;
    for (int i = 0; i < FAVORITES_COUNT; i++) {
        if (bookkeeping_item_match(&items[i], &new_item) ||
            (type == BOOKKEEPING_TYPE_FOLDER && items[i].bookkeeping_type == type &&
             path_has_value(items[i].primary_path) &&
             strcasecmp(path_get(items[i].primary_path), path_get(primary_path)) == 0)) {
            // Already a favorite. Don't reorder or consume another slot.
            return FAVORITE_OK;
        }
        if (slot < 0 && items[i].bookkeeping_type == BOOKKEEPING_TYPE_EMPTY) slot = i;
    }
    if (slot < 0) return FAVORITE_FULL;

    // Shift ownership, rather than copying the full list. Keep the old empty
    // entry intact until the new configuration has been saved successfully.
    bookkeeping_item_t old_empty = items[slot];
    memmove(items + 1, items, slot * sizeof(*items));
    items[0] = (bookkeeping_item_t){
        .primary_path = path_clone(primary_path),
        .secondary_path = secondary_path ? path_clone(secondary_path) : NULL,
        .bookkeeping_type = type,
    };
    if (!bookkeeping_save(bookkeeping)) {
        bookkeeping_clear_item(&items[0], true);
        memmove(items, items + 1, slot * sizeof(*items));
        items[slot] = old_empty;
        return FAVORITE_IO_ERROR;
    }
    bookkeeping_clear_item(&old_empty, true);
    return FAVORITE_OK;
}

favorite_result_t bookkeeping_favorite_remove(bookkeeping_t *bookkeeping, int selection) {
    if (!bookkeeping_available) return FAVORITE_IO_ERROR;
    if (selection < 0 || selection >= FAVORITES_COUNT ||
        bookkeeping->favorite_items[selection].bookkeeping_type == BOOKKEEPING_TYPE_EMPTY) return FAVORITE_INVALID;

    bookkeeping_item_t *items = bookkeeping->favorite_items;
    bookkeeping_item_t removed = items[selection];
    size_t following = FAVORITES_COUNT - selection - 1;
    memmove(items + selection, items + selection + 1, following * sizeof(*items));
    items[FAVORITES_COUNT - 1] = (bookkeeping_item_t){0};
    if (!bookkeeping_save(bookkeeping)) {
        memmove(items + selection + 1, items + selection, following * sizeof(*items));
        items[selection] = removed;
        return FAVORITE_IO_ERROR;
    }
    bookkeeping_clear_item(&removed, true);
    return FAVORITE_OK;
}
