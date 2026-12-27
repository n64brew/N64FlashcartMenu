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

/* Ignore common filename separators within words, but keep non-ASCII bytes
 * literal. Punctuation-only tokens retain their literal meaning. */
static inline bool rom_search_separator(unsigned char c) {
    return c == ' ' || c == '-' || c == '_' || c == '\'' || c == '.';
}

static inline bool rom_search_has_text(const char *p, const char *end) {
    for (; p < end; p++) if (!rom_search_separator((unsigned char)*p)) return true;
    return false;
}

/* Return the end of a match at this byte, or NULL. A filename apostrophe
 * can also stand for an omitted vowel (Cruis'n / Cruisin). */
static inline const char *rom_search_match_at(const char *name, const char *name_end,
                                              const char *word, const char *word_end) {
    const char *first = word;
    while (first < word_end && rom_search_separator((unsigned char)*first)) first++;
    bool literal = first == word_end;
    if (!literal) {
        if (name == name_end || rom_search_fold((unsigned char)*name) !=
            rom_search_fold((unsigned char)*first)) return NULL;
        word = first;
    }
    while (word < word_end) {
        if (!literal && rom_search_separator((unsigned char)*word)) {
            word++;
            continue;
        }
        if (name == name_end) return NULL;
        if (!literal && rom_search_separator((unsigned char)*name)) {
            unsigned char c = rom_search_fold((unsigned char)*word);
            if (*name == '\'' && (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u') &&
                name + 1 < name_end && word + 1 < word_end &&
                rom_search_fold((unsigned char)name[1]) == rom_search_fold((unsigned char)word[1]) &&
                rom_search_fold((unsigned char)name[1]) != c) {
                word++;
            }
            name++;
            continue;
        }
        if (rom_search_fold((unsigned char)*name) != rom_search_fold((unsigned char)*word)) return NULL;
        name++;
        word++;
    }
    return name;
}

static inline const char *rom_search_contains(const char *name, const char *name_end,
                                              const char *word, const char *word_end) {
    for (; name < name_end; name++) {
        if (rom_search_match_at(name, name_end, word, word_end)) return name;
    }
    return NULL;
}

/* Each space-separated word must occur, in any order. */
static inline bool rom_search_matches(const char *name, const char *query) {
    if (!name) return false;
    const char *name_end = name + strlen(name);
    while (*query) {
        while (*query == ' ') query++;
        if (!*query) break;
        const char *word = query;
        while (*query && *query != ' ') query++;
        if (!rom_search_contains(name, name_end, word, query)) return false;
    }
    return true;
}

enum { ROM_SEARCH_EXACT, ROM_SEARCH_PREFIX, ROM_SEARCH_PARTIAL, ROM_SEARCH_RANKS };

static inline int rom_search_rank(const char *name, const char *query) {
    if (!name) return -1;
    while (*query == ' ') query++;
    if (!*query) return ROM_SEARCH_PARTIAL;
    const char *query_end = query + strlen(query);
    const char *name_end = name + strlen(name);
    const char *stem_end = strrchr(name, '.');
    if (!stem_end || stem_end == name) stem_end = name_end;
    /* Exclude trailing region/revision tags from exact title ranking only. */
    while (stem_end > name) {
        while (stem_end > name && stem_end[-1] == ' ') stem_end--;
        char close = stem_end > name ? stem_end[-1] : 0;
        if (close != ')' && close != ']') break;
        char open = close == ')' ? '(' : '[';
        const char *tag = stem_end - 1;
        while (tag > name && *tag != open) tag--;
        if (*tag != open || tag == name) break;
        stem_end = tag;
    }
    if (rom_search_has_text(query, query_end)) {
        const char *start = name;
        while (start < stem_end && rom_search_separator((unsigned char)*start)) start++;
        const char *end = rom_search_match_at(start, stem_end, query, query_end);
        if (end && end > start) {
            while (end < stem_end && rom_search_separator((unsigned char)*end)) end++;
            /* Prefix/exact normalization must not bypass the multi-word rule
             * (including punctuation-only tokens). */
            if (rom_search_matches(name, query))
                return end == stem_end ? ROM_SEARCH_EXACT : ROM_SEARCH_PREFIX;
        }
    }
    return rom_search_matches(name, query) ? ROM_SEARCH_PARTIAL : -1;
}

/* Return the next merged matching byte range. Only ASCII match boundaries
 * are introduced; the original filename is never modified or escaped. */
static inline bool rom_search_highlight_next(const char *name, size_t length,
                                             const char *query, size_t offset,
                                             size_t *start, size_t *end) {
    if (offset >= length || !*query) return false;
    const char *name_end = name + length;
    bool found = false;
    size_t limit = offset;
    for (size_t i = offset; i < length && (!found || i <= limit); i++) {
        const char *q = query;
        while (*q) {
            while (*q == ' ') q++;
            if (!*q) break;
            const char *word = q;
            while (*q && *q != ' ') q++;
            const char *match = rom_search_match_at(name + i, name_end, word, q);
            if (match && match > name + i) {
                if (!found) { *start = i; found = true; }
                size_t finish = (size_t)(match - name);
                if (finish > limit) limit = finish;
            }
        }
    }
    if (found) *end = limit;
    return found;
}

/* Count each rank and retain its first page in one scan. Later pages need
 * at most one additional scan; directory order is stable within each rank. */
static inline void rom_search_collect(rom_search_t *search, int32_t entries,
                                     rom_search_name_at_t name_at, void *context) {
    int32_t count[ROM_SEARCH_RANKS] = {0};
    int32_t first[ROM_SEARCH_RANKS][ROM_SEARCH_PAGE_SIZE];
    search->page_count = 0;
    search->preview_count = 0;
    search->total = 0;
    for (int32_t i = 0; i < entries; i++) {
        int rank = rom_search_rank(name_at(context, i), search->query);
        if (rank < 0) continue;
        if (count[rank] < ROM_SEARCH_PAGE_SIZE) first[rank][count[rank]] = i;
        count[rank]++;
        search->total++;
    }
    if (search->selected >= search->total) search->selected = search->total ? search->total - 1 : 0;
    search->page_start = (search->selected / ROM_SEARCH_PAGE_SIZE) * ROM_SEARCH_PAGE_SIZE;
    int32_t base[ROM_SEARCH_RANKS], position = 0;
    for (int rank = 0; rank < ROM_SEARCH_RANKS; rank++) {
        base[rank] = position;
        position += count[rank];
        for (int32_t i = 0; i < count[rank] && search->preview_count < ROM_SEARCH_PREVIEW_SIZE; i++)
            search->preview[search->preview_count++] = first[rank][i];
    }
    search->page_count = search->total - search->page_start;
    if (search->page_count > ROM_SEARCH_PAGE_SIZE) search->page_count = ROM_SEARCH_PAGE_SIZE;
    if (!search->page_start) {
        int32_t out = 0;
        for (int rank = 0; rank < ROM_SEARCH_RANKS; rank++)
            for (int32_t i = 0; i < count[rank] && out < search->page_count; i++)
                search->page[out++] = first[rank][i];
    } else {
        for (int32_t i = 0; i < entries; i++) {
            int rank = rom_search_rank(name_at(context, i), search->query);
            if (rank < 0) continue;
            int32_t index = base[rank]++;
            if (index >= search->page_start && index - search->page_start < search->page_count)
                search->page[index - search->page_start] = i;
        }
    }
}

static inline void rom_search_begin(rom_search_t *search) {
    *search = (rom_search_t){ .active = true };
}

/* Reopen the keyboard with only the query retained, not stale indices. */
static inline void rom_search_reopen(rom_search_t *search) {
    char query[ROM_SEARCH_QUERY_MAX + 1];
    size_t length = search->length;
    memcpy(query, search->query, length + 1);
    rom_search_begin(search);
    memcpy(search->query, query, length + 1);
    search->length = length;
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
