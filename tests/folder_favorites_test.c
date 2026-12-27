#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "menu/bookkeeping.h"

void debugf(const char *fmt, ...) { (void)fmt; }
void *scratch_malloc(size_t size) { return malloc(size); }
void scratch_free(void *pointer) { free(pointer); }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../src/menu/ini_parser.c"
#pragma GCC diagnostic pop
#include "../src/menu/bookkeeping.c"

static char dir[] = "/tmp/n64-favorites-XXXXXX";
static char filename[128], backup[136], temp[136];

static void clean(bookkeeping_t *b) {
    for (int i = 0; i < HISTORY_COUNT; i++) {
        path_free(b->history_items[i].primary_path);
        path_free(b->history_items[i].secondary_path);
    }
    for (int i = 0; i < FAVORITES_COUNT; i++) {
        path_free(b->favorite_items[i].primary_path);
        path_free(b->favorite_items[i].secondary_path);
    }
    memset(b, 0, sizeof(*b));
}

static favorite_result_t add(bookkeeping_t *b, const char *name, bookkeeping_item_types_t type) {
    path_t *p = path_create(name);
    favorite_result_t result = bookkeeping_favorite_add(b, p, NULL, type);
    path_free(p);
    return result;
}

static void legacy_file(void) {
    FILE *f = fopen(filename, "w");
    assert(f);
    fprintf(f, "[history]\n0_primary_path=sd:/Game.z64\n0_type=1\n"
               "[favorite]\n0_primary_path=sd:/Game.z64\n0_type=1\n"
               "1_primary_path=sd:/Expansion.ndd\n1_secondary_path=sd:/Base.z64\n1_type=2\n"
               "2_primary_path=sd:/Patch.bps\n2_secondary_path=sd:/Base.z64\n2_type=3\n");
    assert(fclose(f) == 0);
}

static void test_legacy_and_capacity(void) {
    bookkeeping_t b = {0};
    legacy_file();
    bookkeeping_load(&b);
    assert(b.favorite_items[0].bookkeeping_type == BOOKKEEPING_TYPE_ROM);
    assert(b.favorite_items[1].bookkeeping_type == BOOKKEEPING_TYPE_DISK);
    assert(b.favorite_items[2].bookkeeping_type == BOOKKEEPING_TYPE_PATCH);
    assert(b.history_items[0].bookkeeping_type == BOOKKEEPING_TYPE_ROM);
    assert(add(&b, "/Games", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_OK);
    assert(add(&b, "/games", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_OK);
    assert(b.favorite_items[1].bookkeeping_type == BOOKKEEPING_TYPE_ROM);
    for (int i = 4; i < FAVORITES_COUNT; i++) {
        char folder[32]; snprintf(folder, sizeof(folder), "/Folder %d", i);
        assert(add(&b, folder, BOOKKEEPING_TYPE_FOLDER) == FAVORITE_OK);
    }
    assert(add(&b, "/Extra", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_FULL);
    assert(b.favorite_items[31].bookkeeping_type == BOOKKEEPING_TYPE_PATCH);
    clean(&b);
    bookkeeping_load(&b);
    for (int i = 0; i < FAVORITES_COUNT; i++) {
        assert(b.favorite_items[i].bookkeeping_type != BOOKKEEPING_TYPE_EMPTY);
    }
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);
    assert(strcmp(path_get(b.favorite_items[28].primary_path), "/Games") == 0);
    assert(b.favorite_items[29].bookkeeping_type == BOOKKEEPING_TYPE_ROM);
    assert(b.favorite_items[30].bookkeeping_type == BOOKKEEPING_TYPE_DISK);
    assert(strcmp(path_get(b.favorite_items[31].secondary_path), "sd:/Base.z64") == 0);
    assert(b.history_items[0].bookkeeping_type == BOOKKEEPING_TYPE_ROM);
    assert(bookkeeping_favorite_remove(&b, 16) == FAVORITE_OK);
    assert(add(&b, "/", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_OK);
    clean(&b);
    bookkeeping_load(&b);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/") == 0);
    assert(b.favorite_items[31].bookkeeping_type == BOOKKEEPING_TYPE_PATCH);
    assert(bookkeeping_favorite_remove(&b, -1) == FAVORITE_INVALID);
    assert(bookkeeping_favorite_remove(&b, FAVORITES_COUNT) == FAVORITE_INVALID);
    clean(&b);
}

static void test_invalid_and_failed_write(void) {
    bookkeeping_t b = {0};
    bookkeeping_load(&b);
    assert(!bookkeeping_folder_path_valid("sd:/Games"));
    assert(!bookkeeping_folder_path_valid("/../Games"));
    assert(!bookkeeping_folder_path_valid("/Games//Test"));
    assert(!bookkeeping_folder_path_valid("/Games/"));
    assert(!bookkeeping_folder_path_valid("/Games\n"));
    assert(!bookkeeping_folder_path_valid("/Games\\Other"));
    char long_path[256]; memset(long_path, 'a', sizeof(long_path)); long_path[0] = '/'; long_path[255] = 0;
    assert(!bookkeeping_folder_path_valid(long_path));
    long_path[254] = 0;
    assert(bookkeeping_folder_path_valid(long_path));
    assert(bookkeeping_favorite_remove(&b, 0) == FAVORITE_OK);
    assert(add(&b, "/../Bad", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_INVALID);
    assert(mkdir(temp, 0700) == 0);
    assert(add(&b, "/Unavailable", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_IO_ERROR);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);
    assert(bookkeeping_favorite_remove(&b, 0) == FAVORITE_IO_ERROR);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);
    assert(rmdir(temp) == 0);
    clean(&b);
    bookkeeping_load(&b);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);
    assert(rename(filename, backup) == 0);
    clean(&b);
    bookkeeping_load(&b);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);
    assert(add(&b, "/Recovered", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_OK);
    assert(access(backup, F_OK) != 0);
    clean(&b);
}

static void test_folder_never_enters_history(void) {
    bookkeeping_t b = {0};
    bookkeeping_load(&b);
    path_t *folder = path_create("/Games");
    bookkeeping_history_add(&b, folder, NULL, BOOKKEEPING_TYPE_FOLDER);
    assert(b.history_items[0].bookkeeping_type == BOOKKEEPING_TYPE_ROM);
    path_free(folder);
    clean(&b);
}

int main(void) {
    assert(mkdtemp(dir));
    snprintf(filename, sizeof(filename), "%s/history.ini", dir);
    snprintf(backup, sizeof(backup), "%s.bak", filename);
    snprintf(temp, sizeof(temp), "%s.tmp", filename);
    bookkeeping_init(filename);
    test_legacy_and_capacity();
    test_invalid_and_failed_write();
    test_folder_never_enters_history();
    assert(unlink(filename) == 0);
    assert(rmdir(dir) == 0);
    puts("Folder favorites: legacy compatibility, 32-slot persistence, validation, failure rollback and history isolation passed");
    return 0;
}
