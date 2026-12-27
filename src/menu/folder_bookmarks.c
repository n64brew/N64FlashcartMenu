#include "folder_bookmarks.h"
#include "ini_parser.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define BOOKMARK_CONFIG_MAX_BYTES 8192
#define BOOKMARK_GROUP "bookmarks"

bool folder_bookmark_path_valid(const char *path) {
    if (!path || path[0] != '/') return false;
    size_t length = strlen(path);
    if (length > FOLDER_BOOKMARK_PATH_MAX) return false;
    if (length == 1) return true;

    // Only canonical root-relative directory paths, never a device prefix,
    // dot traversal, empty component, or control character.
    const char *component = path + 1;
    for (const char *p = component; ; p++) {
        unsigned char ch = (unsigned char)*p;
        if (!ch || ch == '/') {
            size_t n = p - component;
            if (!n || (n == 1 && component[0] == '.') ||
                (n == 2 && component[0] == '.' && component[1] == '.'))
                return false;
            if (!ch) break;
            component = p + 1;
        } else if (ch < 32 || ch == 127 || ch == ':' || ch == '\\') {
            return false;
        }
    }
    return true;
}

static bool name_valid(const char *name) {
    if (strlen(name) > FOLDER_BOOKMARK_NAME_MAX) return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        if (*p < 32 || *p == 127) return false;
    }
    return true;
}

const char *folder_bookmark_display_name(const folder_bookmark_t *entry) {
    if (entry->name[0]) return entry->name;
    if (strcmp(entry->path, "/") == 0) return "SD card root";
    const char *slash = strrchr(entry->path, '/');
    return slash ? slash + 1 : entry->path;
}

static bool contains(const folder_bookmarks_t *bookmarks, const char *path) {
    for (int i = 0; i < bookmarks->count; i++) {
        // The active flashcart uses a FAT filesystem.
        if (strcasecmp(bookmarks->entries[i].path, path) == 0) return true;
    }
    return false;
}

static char *with_suffix(const char *filename, const char *suffix) {
    size_t n = strlen(filename) + strlen(suffix) + 1;
    char *result = malloc(n);
    if (result) snprintf(result, n, "%s%s", filename, suffix);
    return result;
}

// -1: inaccessible/invalid, 0: absent, 1: a bounded regular file.
static int config_exists(const char *filename) {
    struct stat st;
    if (stat(filename, &st) != 0) return errno == ENOENT ? 0 : -1;
    return S_ISREG(st.st_mode) && st.st_size >= 0 &&
           st.st_size <= BOOKMARK_CONFIG_MAX_BYTES ? 1 : -1;
}

void folder_bookmarks_init(folder_bookmarks_t *bookmarks, const char *filename) {
    *bookmarks = (folder_bookmarks_t){0};
    bookmarks->filename = strdup(filename);
    if (!bookmarks->filename) return;

    char *backup = with_suffix(filename, ".bak");
    if (!backup) return;
    int exists = config_exists(filename);
    const char *source = filename;
    // Recover the previous list if power was lost between renames.
    if (exists == 0) {
        exists = config_exists(backup);
        source = backup;
    }
    if (exists == 0) {
        bookmarks->available = true;
    } else if (exists == 1) {
        ini_t *ini = ini_load(source);
        if (ini) {
            char key[32];
            for (int i = 0; i < FOLDER_BOOKMARK_COUNT; i++) {
                snprintf(key, sizeof(key), "path_%d", i);
                const char *path = ini_get_string(ini, BOOKMARK_GROUP, key, "");
                if (!folder_bookmark_path_valid(path) || contains(bookmarks, path))
                    continue;
                folder_bookmark_t *entry = &bookmarks->entries[bookmarks->count++];
                strcpy(entry->path, path);
                snprintf(key, sizeof(key), "name_%d", i);
                const char *name = ini_get_string(ini, BOOKMARK_GROUP, key, "");
                if (name_valid(name)) strcpy(entry->name, name);
            }
            ini_free(ini);
            bookmarks->available = true;
        }
    }
    free(backup);
}

void folder_bookmarks_deinit(folder_bookmarks_t *bookmarks) {
    free(bookmarks->filename);
    *bookmarks = (folder_bookmarks_t){0};
}

static bool set_checked(ini_t *ini, const char *key, const char *value) {
    ini_set_string(ini, BOOKMARK_GROUP, key, value);
    const char *stored = ini_get_string(ini, BOOKMARK_GROUP, key, NULL);
    return stored && strcmp(stored, value) == 0;
}

static bool save(const folder_bookmarks_t *bookmarks) {
    char *temp = with_suffix(bookmarks->filename, ".tmp");
    char *backup = with_suffix(bookmarks->filename, ".bak");
    ini_t *ini = ini_create();
    bool ok = false;
    if (!temp || !backup || !ini) goto done;

    char key[32];
    for (int i = 0; i < bookmarks->count; i++) {
        snprintf(key, sizeof(key), "path_%d", i);
        if (!set_checked(ini, key, bookmarks->entries[i].path)) goto done;
        snprintf(key, sizeof(key), "name_%d", i);
        if (!set_checked(ini, key, bookmarks->entries[i].name)) goto done;
    }
    // Do not truncate the previous list on a failed write. FAT rename does
    // not necessarily replace an existing destination.
    if (config_exists(temp) < 0 || !ini_save(ini, temp)) goto done;

    int exists = config_exists(bookmarks->filename);
    if (exists < 0) goto done;
    bool moved = false;
    if (exists == 1) {
        int backup_exists = config_exists(backup);
        if (backup_exists < 0 || (backup_exists == 1 && remove(backup) != 0))
            goto done;
        if (rename(bookmarks->filename, backup) != 0) goto done;
        moved = true;
    }
    if (rename(temp, bookmarks->filename) != 0) {
        if (moved) rename(backup, bookmarks->filename);
        goto done;
    }
    // If interrupted before cleanup, the valid primary remains authoritative.
    if (config_exists(backup) == 1) remove(backup);
    ok = true;

done:
    if (temp && !ok && config_exists(temp) == 1) remove(temp);
    if (ini) ini_free(ini);
    free(temp);
    free(backup);
    return ok;
}

folder_bookmark_result_t folder_bookmarks_add(folder_bookmarks_t *bookmarks, const char *path) {
    if (!bookmarks->available) return FOLDER_BOOKMARK_IO_ERROR;
    if (!folder_bookmark_path_valid(path)) return FOLDER_BOOKMARK_INVALID;
    if (contains(bookmarks, path)) return FOLDER_BOOKMARK_DUPLICATE;
    if (bookmarks->count >= FOLDER_BOOKMARK_COUNT) return FOLDER_BOOKMARK_FULL;

    folder_bookmark_t *entry = &bookmarks->entries[bookmarks->count++];
    *entry = (folder_bookmark_t){0};
    strcpy(entry->path, path);
    if (!save(bookmarks)) {
        *entry = (folder_bookmark_t){0};
        bookmarks->count--;
        return FOLDER_BOOKMARK_IO_ERROR;
    }
    return FOLDER_BOOKMARK_OK;
}

folder_bookmark_result_t folder_bookmarks_remove(folder_bookmarks_t *bookmarks, int index) {
    if (!bookmarks->available) return FOLDER_BOOKMARK_IO_ERROR;
    if (index < 0 || index >= bookmarks->count) return FOLDER_BOOKMARK_INVALID;

    folder_bookmark_t removed = bookmarks->entries[index];
    int following = bookmarks->count - index - 1;
    memmove(&bookmarks->entries[index], &bookmarks->entries[index + 1],
        following * sizeof(folder_bookmark_t));
    bookmarks->count--;
    bookmarks->entries[bookmarks->count] = (folder_bookmark_t){0};
    if (!save(bookmarks)) {
        memmove(&bookmarks->entries[index + 1], &bookmarks->entries[index],
            following * sizeof(folder_bookmark_t));
        bookmarks->entries[index] = removed;
        bookmarks->count++;
        return FOLDER_BOOKMARK_IO_ERROR;
    }
    return FOLDER_BOOKMARK_OK;
}
