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

static const char rom_search_keys[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -'.";
_Static_assert(sizeof(rom_search_keys) - 1 == ROM_SEARCH_COLUMNS * ROM_SEARCH_ROWS,
               "ROM search keyboard dimensions must match its keys");

/* Return NULL for entries that are not eligible ROMs. */
typedef const char *(*rom_search_name_at_t)(void *context, int32_t index);

typedef struct {
    bool active;
    bool results;
    char query[ROM_SEARCH_QUERY_MAX + 1];
    size_t length;
    int key;
    int32_t selected;
    int32_t total;
    int32_t page_start;
    int32_t page_count;
    int32_t page[ROM_SEARCH_PAGE_SIZE];
} rom_search_t;

static inline unsigned char rom_search_fold(unsigned char c) {
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static inline bool rom_search_matches(const char *name, const char *query) {
    if (!name) return false;
    if (!*query) return true;
    for (; *name; name++) {
        size_t i = 0;
        while (query[i] && name[i] &&
               rom_search_fold((unsigned char)query[i]) == rom_search_fold((unsigned char)name[i])) {
            i++;
        }
        if (!query[i]) return true;
    }
    return false;
}

/* Rescan the already-loaded list; retain only indices from the current page.
 * Never cache entry pointers or allocate memory proportional to the directory. */
static inline void rom_search_collect(rom_search_t *search, int32_t entries,
                                     rom_search_name_at_t name_at, void *context) {
    search->page_start = (search->selected / ROM_SEARCH_PAGE_SIZE) * ROM_SEARCH_PAGE_SIZE;
    search->page_count = 0;
    search->total = 0;
    for (int32_t i = 0; i < entries; i++) {
        if (!rom_search_matches(name_at(context, i), search->query)) continue;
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

static inline int32_t rom_search_selected_index(const rom_search_t *search) {
    int32_t offset = search->selected - search->page_start;
    return offset >= 0 && offset < search->page_count ? search->page[offset] : -1;
}

#endif
