/** @brief Persistent shortcuts to directories on the active flashcart. */
#ifndef FOLDER_BOOKMARKS_H__
#define FOLDER_BOOKMARKS_H__

#include <stdbool.h>

#define FOLDER_BOOKMARK_COUNT 8
// The shared INI parser supports up to 255 bytes per value. Reserve one
// additional byte so a truncated, oversized INI entry will not be accepted.
#define FOLDER_BOOKMARK_PATH_MAX 254
#define FOLDER_BOOKMARK_NAME_MAX 63

typedef struct {
    char path[FOLDER_BOOKMARK_PATH_MAX + 1];
    char name[FOLDER_BOOKMARK_NAME_MAX + 1];
} folder_bookmark_t;

typedef struct {
    folder_bookmark_t entries[FOLDER_BOOKMARK_COUNT];
    int count;
    char *filename;
    bool available;
} folder_bookmarks_t;

typedef enum {
    FOLDER_BOOKMARK_OK,
    FOLDER_BOOKMARK_DUPLICATE,
    FOLDER_BOOKMARK_FULL,
    FOLDER_BOOKMARK_INVALID,
    FOLDER_BOOKMARK_IO_ERROR,
} folder_bookmark_result_t;

/** Load a zero-initialized list. Missing configuration is an empty list. */
void folder_bookmarks_init(folder_bookmarks_t *bookmarks, const char *filename);
void folder_bookmarks_deinit(folder_bookmarks_t *bookmarks);
bool folder_bookmark_path_valid(const char *path);
const char *folder_bookmark_display_name(const folder_bookmark_t *entry);
folder_bookmark_result_t folder_bookmarks_add(folder_bookmarks_t *bookmarks, const char *path);
folder_bookmark_result_t folder_bookmarks_remove(folder_bookmarks_t *bookmarks, int index);

#endif
