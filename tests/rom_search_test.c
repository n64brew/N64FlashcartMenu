#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "menu/rom_search.h"

typedef struct {
    const char *name;
    bool rom;
} test_entry_t;

static const char *rom_name_at(void *context, int32_t index) {
    const test_entry_t *entries = context;
    return entries[index].rom ? entries[index].name : NULL;
}

static void test_matching(void) {
    assert(rom_search_matches("Super Mario 64 (USA).z64", "mArIo"));
    assert(rom_search_matches("Mario Kart 64.z64", "64.z64"));
    assert(rom_search_matches("Pokemon Stadium 2.n64", "STADIUM 2"));
    assert(rom_search_matches("007 - GoldenEye.v64", "007 -"));
    assert(rom_search_matches("Yoshi's Story.z64", "YOSHI'S"));
    assert(rom_search_matches("Pok\xc3\xa9mon Stadium.z64", "STADIUM"));
    assert(!rom_search_matches("Mario Kart 64.z64", "kart 64xx"));
    assert(!rom_search_matches("a", "aaaa"));
    assert(!rom_search_matches("", "a"));
    assert(rom_search_matches("Mario.z64", ""));
    assert(!rom_search_matches(NULL, ""));
}

static void test_keyboard(void) {
    rom_search_t search;
    rom_search_begin(&search);
    assert(search.active && !search.results && !search.length && search.key == 0);
    assert(!rom_search_erase(&search));
    rom_search_move_key(&search, -1, -1);
    assert(search.key == ROM_SEARCH_COLUMNS * ROM_SEARCH_ROWS - 1);
    rom_search_move_key(&search, 1, 1);
    assert(search.key == 0);

    for (int i = 0; i < ROM_SEARCH_QUERY_MAX; i++) assert(rom_search_append(&search));
    assert(!rom_search_append(&search));
    assert(search.length == ROM_SEARCH_QUERY_MAX && strlen(search.query) == ROM_SEARCH_QUERY_MAX);
    assert(rom_search_erase(&search));
    assert(search.length == ROM_SEARCH_QUERY_MAX - 1);
    for (int i = 0; i < ROM_SEARCH_COLUMNS * ROM_SEARCH_ROWS; i++) {
        rom_search_begin(&search);
        search.key = i;
        assert(rom_search_append(&search));
        assert(search.query[0] == rom_search_keys[i] && search.query[1] == '\0');
    }
    rom_search_begin(&search);
    assert(!search.length && !search.page_count && rom_search_selected_index(&search) == -1);
}

static void test_result_mapping(void) {
    test_entry_t entries[] = {
        {"Mario folder", false}, {"Mario Kart 64.Z64", true}, {"Mario.ini", false},
        {"Mario Party.n64", true}, {"F-Zero X.z64", true}, {"Mario.sav", false},
        {"Super Mario 64 (USA).v64", true}, {"Mario.zip", false}
    };
    rom_search_t search;
    rom_search_begin(&search);
    strcpy(search.query, "MARIO");
    rom_search_collect(&search, 8, rom_name_at, entries);
    assert(search.total == 3 && search.page_count == 3);
    assert(search.page[0] == 1 && search.page[1] == 3 && search.page[2] == 6);
    assert(rom_search_selected_index(&search) == 1);
    assert(!rom_search_move_result(&search, 1, false));
    assert(rom_search_selected_index(&search) == 3);
    assert(!rom_search_move_result(&search, 10, false));
    assert(rom_search_selected_index(&search) == 6);
    assert(!rom_search_move_result(&search, 1, true));
    assert(rom_search_selected_index(&search) == 1);
    strcpy(search.query, "NO RESULTS");
    search.selected = 0;
    rom_search_collect(&search, 8, rom_name_at, entries);
    assert(search.total == 0 && search.page_count == 0 && rom_search_selected_index(&search) == -1);
    assert(!rom_search_move_result(&search, 10, true));
    rom_search_begin(&search);
    rom_search_collect(&search, 8, rom_name_at, entries);
    assert(search.total == 4 && search.page[2] == 4);
    rom_search_collect(&search, 0, rom_name_at, NULL);
    assert(search.total == 0 && rom_search_selected_index(&search) == -1);
}

static void test_large_directory(void) {
    test_entry_t entries[1024];
    rom_search_t search;
    for (int i = 0; i < 1024; i++) {
        entries[i] = (test_entry_t){ "Game.z64", i % 2 == 0 };
    }
    rom_search_begin(&search);
    rom_search_collect(&search, 1024, rom_name_at, entries);
    assert(search.total == 512 && search.page_count == ROM_SEARCH_PAGE_SIZE);
    assert(rom_search_move_result(&search, 16, false));
    rom_search_collect(&search, 1024, rom_name_at, entries);
    assert(search.page_start == 16 && rom_search_selected_index(&search) == 32);
    assert(rom_search_move_result(&search, -17, true));
    rom_search_collect(&search, 1024, rom_name_at, entries);
    assert(search.selected == 511 && rom_search_selected_index(&search) == 1022);
    assert(rom_search_move_result(&search, 1, true));
    rom_search_collect(&search, 1024, rom_name_at, entries);
    assert(search.selected == 0 && rom_search_selected_index(&search) == 0);

    // Partial final page and an exact last result.
    rom_search_begin(&search);
    rom_search_collect(&search, 35, rom_name_at, entries);
    assert(search.total == 18 && rom_search_move_result(&search, 99, false));
    rom_search_collect(&search, 35, rom_name_at, entries);
    assert(search.page_count == 2 && rom_search_selected_index(&search) == 34);
}

int main(void) {
    test_matching();
    test_keyboard();
    test_result_mapping();
    test_large_directory();
    puts("ROM search: matching, keyboard editing, result mapping, paging and large directories passed");
    return 0;
}
