/** @brief Allocation-free, ASCII case-insensitive ROM filename search. */
#ifndef ROM_SEARCH_H__
#define ROM_SEARCH_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ROM_SEARCH_QUERY_MAX 32
#define ROM_SEARCH_COLUMNS 10
#define ROM_SEARCH_ROWS 4
#define ROM_SEARCH_PAGE_SIZE 16
#define ROM_SEARCH_PREVIEW_SIZE 4

static const char rom_search_keys[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -'.";
_Static_assert(sizeof(rom_search_keys) - 1 == ROM_SEARCH_COLUMNS * ROM_SEARCH_ROWS,
               "ROM search keyboard dimensions must match its keys");

/* Return NULL for entries that are not eligible ROMs. */
typedef const char *(*rom_search_name_at_t)(void *context, int32_t index);

typedef struct {
    bool active;
    bool results;
    bool suspended;
    bool resume_requested;
    char query[ROM_SEARCH_QUERY_MAX + 1];
    size_t length;
    int key;
    int32_t selected;
    int32_t total;
    int32_t page_start;
    int32_t page_count;
    int32_t page[ROM_SEARCH_PAGE_SIZE];
    int32_t preview_count;
    int32_t preview[ROM_SEARCH_PREVIEW_SIZE];
} rom_search_t;

static inline unsigned char rom_search_fold(unsigned char c) {
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static inline bool rom_search_contains(const char *name, const char *word, size_t length) {
    for (; *name; name++) {
        size_t i = 0;
        while (i < length && name[i] &&
               rom_search_fold((unsigned char)word[i]) == rom_search_fold((unsigned char)name[i])) {
            i++;
        }
        if (i == length) return true;
    }
    return false;
}

/* Each space-separated word must occur, in any order; no temporary strings. */
static inline bool rom_search_matches(const char *name, const char *query) {
    if (!name) return false;
    while (*query) {
        while (*query == ' ') query++;
        if (!*query) break;
        const char *word = query;
        while (*query && *query != ' ') query++;
        if (!rom_search_contains(name, word, (size_t)(query - word))) return false;
    }
    return true;
}

/* Rescan the already-loaded list; retain only indices from the current page.
 * Never cache entry pointers or allocate memory proportional to the directory. */
static inline void rom_search_collect(rom_search_t *search, int32_t entries,
                                     rom_search_name_at_t name_at, void *context) {
    search->page_start = (search->selected / ROM_SEARCH_PAGE_SIZE) * ROM_SEARCH_PAGE_SIZE;
    search->page_count = 0;
    search->preview_count = 0;
    search->total = 0;
    for (int32_t i = 0; i < entries; i++) {
        if (!rom_search_matches(name_at(context, i), search->query)) continue;
        if (search->preview_count < ROM_SEARCH_PREVIEW_SIZE) {
            search->preview[search->preview_count++] = i;
        }
        if (search->total >= search->page_start && search->page_count < ROM_SEARCH_PAGE_SIZE) {
            search->page[search->page_count++] = i;
        }
        search->total++;
    }
}

static inline void rom_search_begin(rom_search_t *search) {
    *search = (rom_search_t){ .active = true };
}

static inline void rom_search_move_key(rom_search_t *search, int dx, int dy) {
    int x = (search->key % ROM_SEARCH_COLUMNS + dx + ROM_SEARCH_COLUMNS) % ROM_SEARCH_COLUMNS;
    int y = (search->key / ROM_SEARCH_COLUMNS + dy + ROM_SEARCH_ROWS) % ROM_SEARCH_ROWS;
    search->key = y * ROM_SEARCH_COLUMNS + x;
}

static inline bool rom_search_append(rom_search_t *search) {
    if (search->length >= ROM_SEARCH_QUERY_MAX) return false;
    search->query[search->length++] = rom_search_keys[search->key];
    search->query[search->length] = '\0';
    search->selected = 0;
    return true;
}

static inline bool rom_search_erase(rom_search_t *search) {
    if (!search->length) return false;
    search->query[--search->length] = '\0';
    search->selected = 0;
    return true;
}

/* Return whether the displayed page needs to be rebuilt. */
static inline bool rom_search_move_result(rom_search_t *search, int delta, bool wrap) {
    if (!search->total) return false;
    int64_t next = (int64_t)search->selected + delta;
    if (wrap) {
        next = (next % search->total + search->total) % search->total;
    } else {
        if (next < 0) next = 0;
        if (next >= search->total) next = search->total - 1;
    }
    search->selected = (int32_t)next;
    return search->selected / ROM_SEARCH_PAGE_SIZE != search->page_start / ROM_SEARCH_PAGE_SIZE;
}

static inline bool rom_search_clear(rom_search_t *search) {
    if (!search->length) return false;
    search->length = 0;
    search->query[0] = '\0';
    search->selected = 0;
    return true;
}

static inline int32_t rom_search_selected_index(const rom_search_t *search) {
    int32_t offset = search->selected - search->page_start;
    return offset >= 0 && offset < search->page_count ? search->page[offset] : -1;
}

/* Cached index state is valid only for this exact browser list. */
static inline void rom_search_cancel(rom_search_t *search) {
    search->active = false;
    search->suspended = false;
    search->resume_requested = false;
}

static inline void rom_search_suspend(rom_search_t *search) {
    search->suspended = search->active && search->results &&
        rom_search_selected_index(search) >= 0;
    search->active = false;
    search->resume_requested = false;
}

static inline void rom_search_request_resume(rom_search_t *search) {
    if (search->suspended) search->resume_requested = true;
}

static inline bool rom_search_resume(rom_search_t *search, bool same_list,
                                     int32_t browser_index) {
    bool restore = search->suspended && search->resume_requested && same_list &&
        browser_index >= 0 && rom_search_selected_index(search) == browser_index;
    rom_search_cancel(search);
    search->active = restore;
    search->results = restore;
    return restore;
}

#endif
