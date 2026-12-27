#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "menu/folder_bookmarks.h"

// Reuse the real INI parser with the same host stubs as rom_info_test.
void debugf(const char *fmt, ...) { (void)fmt; }
void *scratch_malloc(size_t size) { return malloc(size); }
void scratch_free(void *pointer) { free(pointer); }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../src/menu/ini_parser.c"
#pragma GCC diagnostic pop

typedef struct {
    char dir[64];
    char path[96];
    char backup[104];
    char temp[104];
} fixture_t;

static fixture_t fixture(void) {
    fixture_t f = { .dir = "/tmp/n64-bookmarks-XXXXXX" };
    assert(mkdtemp(f.dir));
    snprintf(f.path, sizeof(f.path), "%s/bookmarks.ini", f.dir);
    snprintf(f.backup, sizeof(f.backup), "%s.bak", f.path);
    snprintf(f.temp, sizeof(f.temp), "%s.tmp", f.path);
    return f;
}

static void cleanup(fixture_t *f) {
    remove(f->path);
    remove(f->backup);
    remove(f->temp);
    assert(rmdir(f->dir) == 0);
}

static void write_config(const char *path, const char *content) {
    FILE *file = fopen(path, "wb");
    assert(file);
    assert(fputs(content, file) >= 0);
    assert(fclose(file) == 0);
}

static void test_persistence_and_order(void) {
    fixture_t f = fixture();
    folder_bookmarks_t b = {0};
    folder_bookmarks_init(&b, f.path);
    assert(b.available && b.count == 0);
    assert(folder_bookmarks_add(&b, "/Games/N64") == FOLDER_BOOKMARK_OK);
    assert(folder_bookmarks_add(&b, "/Homebrew") == FOLDER_BOOKMARK_OK);
    assert(folder_bookmarks_add(&b, "/") == FOLDER_BOOKMARK_OK);
    assert(folder_bookmarks_add(&b, "/games/n64") == FOLDER_BOOKMARK_DUPLICATE);
    folder_bookmarks_deinit(&b);
    folder_bookmarks_init(&b, f.path);
    assert(b.available && b.count == 3);
    assert(strcmp(b.entries[0].path, "/Games/N64") == 0);
    assert(strcmp(b.entries[1].path, "/Homebrew") == 0);
    assert(strcmp(folder_bookmark_display_name(&b.entries[2]), "SD card root") == 0);
    assert(folder_bookmarks_remove(&b, 1) == FOLDER_BOOKMARK_OK);
    folder_bookmarks_deinit(&b);
    folder_bookmarks_init(&b, f.path);
    assert(b.count == 2 && strcmp(b.entries[1].path, "/") == 0);
    assert(folder_bookmarks_remove(&b, 1) == FOLDER_BOOKMARK_OK);
    assert(folder_bookmarks_remove(&b, 0) == FOLDER_BOOKMARK_OK);
    folder_bookmarks_deinit(&b);
    folder_bookmarks_init(&b, f.path);
    assert(b.available && b.count == 0);
    folder_bookmarks_deinit(&b);
    cleanup(&f);
}

static void test_full_list(void) {
    fixture_t f = fixture();
    folder_bookmarks_t b = {0};
    folder_bookmarks_init(&b, f.path);
    for (int i = 0; i < FOLDER_BOOKMARK_COUNT; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/Folder%d", i);
        assert(folder_bookmarks_add(&b, path) == FOLDER_BOOKMARK_OK);
    }
    assert(folder_bookmarks_add(&b, "/Overflow") == FOLDER_BOOKMARK_FULL);
    assert(b.count == FOLDER_BOOKMARK_COUNT && strcmp(b.entries[0].path, "/Folder0") == 0);
    assert(folder_bookmarks_remove(&b, -1) == FOLDER_BOOKMARK_INVALID);
    assert(folder_bookmarks_remove(&b, FOLDER_BOOKMARK_COUNT) == FOLDER_BOOKMARK_INVALID);
    assert(folder_bookmarks_remove(&b, 3) == FOLDER_BOOKMARK_OK);
    assert(strcmp(b.entries[3].path, "/Folder4") == 0);
    assert(folder_bookmarks_add(&b, "/Overflow") == FOLDER_BOOKMARK_OK);
    folder_bookmarks_deinit(&b);
    folder_bookmarks_init(&b, f.path);
    assert(b.count == FOLDER_BOOKMARK_COUNT);
    assert(strcmp(b.entries[FOLDER_BOOKMARK_COUNT - 1].path, "/Overflow") == 0);
    folder_bookmarks_deinit(&b);
    cleanup(&f);
}

static void test_paths(void) {
    assert(folder_bookmark_path_valid("/"));
    assert(folder_bookmark_path_valid("/A/B C"));
    assert(folder_bookmark_path_valid("/A^B/$C"));
    assert(!folder_bookmark_path_valid(NULL));
    const char *invalid[] = {"", "relative", "sd:/ROMs", "/sd:/ROMs", "/A/../B",
        "/A/./B", "/A//B", "/A/", "/A\\B", "/A\nB", "/A\tB"};
    for (unsigned i = 0; i < sizeof(invalid)/sizeof(invalid[0]); i++)
        assert(!folder_bookmark_path_valid(invalid[i]));
    char path[FOLDER_BOOKMARK_PATH_MAX + 2];
    memset(path, 'A', sizeof(path)); path[0] = '/';
    path[FOLDER_BOOKMARK_PATH_MAX] = 0;
    assert(folder_bookmark_path_valid(path));
    path[FOLDER_BOOKMARK_PATH_MAX] = 'A'; path[FOLDER_BOOKMARK_PATH_MAX+1] = 0;
    assert(!folder_bookmark_path_valid(path));
}

static void test_labels_and_invalid_entries(void) {
    fixture_t f = fixture();
    write_config(f.path,
        "[bookmarks]\npath_0 = /A\nname_0 = Custom name\n"
        "path_1 = /a\npath_2 = ../bad\npath_4 = /Nested/B\n"
        "name_4 = Second name\npath_7 = /Missing\n");
    folder_bookmarks_t b = {0};
    folder_bookmarks_init(&b, f.path);
    assert(b.available && b.count == 3);
    assert(strcmp(folder_bookmark_display_name(&b.entries[0]), "Custom name") == 0);
    assert(strcmp(folder_bookmark_display_name(&b.entries[1]), "Second name") == 0);
    assert(strcmp(folder_bookmark_display_name(&b.entries[2]), "Missing") == 0);
    assert(folder_bookmarks_remove(&b, 0) == FOLDER_BOOKMARK_OK);
    folder_bookmarks_deinit(&b);
    folder_bookmarks_init(&b, f.path);
    assert(b.count == 2 && strcmp(b.entries[0].name, "Second name") == 0);
    folder_bookmarks_deinit(&b);
    cleanup(&f);
}

static void test_failed_write_rollback(void) {
    fixture_t f = fixture();
    folder_bookmarks_t b = {0};
    folder_bookmarks_init(&b, f.path);
    assert(folder_bookmarks_add(&b, "/A") == FOLDER_BOOKMARK_OK);
    assert(folder_bookmarks_add(&b, "/B") == FOLDER_BOOKMARK_OK);
    // Block temporary-file creation without relying on process privileges.
    assert(mkdir(f.temp, 0700) == 0);
    assert(folder_bookmarks_add(&b, "/C") == FOLDER_BOOKMARK_IO_ERROR);
    assert(folder_bookmarks_remove(&b, 0) == FOLDER_BOOKMARK_IO_ERROR);
    assert(b.count == 2 && strcmp(b.entries[0].path, "/A") == 0);
    folder_bookmarks_deinit(&b);
    folder_bookmarks_init(&b, f.path);
    assert(b.count == 2 && strcmp(b.entries[1].path, "/B") == 0);
    folder_bookmarks_deinit(&b);
    cleanup(&f);
}

static void test_recovery(void) {
    fixture_t f = fixture();
    write_config(f.backup, "[bookmarks]\npath_0 = /Recovered\n");
    folder_bookmarks_t b = {0};
    folder_bookmarks_init(&b, f.path);
    assert(b.available && b.count == 1);
    assert(strcmp(b.entries[0].path, "/Recovered") == 0);
    assert(folder_bookmarks_add(&b, "/New") == FOLDER_BOOKMARK_OK);
    folder_bookmarks_deinit(&b);
    folder_bookmarks_init(&b, f.path);
    assert(b.available && b.count == 2);
    folder_bookmarks_deinit(&b);
    cleanup(&f);
}

static void test_bad_file(void) {
    fixture_t f = fixture();
    assert(mkdir(f.path, 0700) == 0);
    folder_bookmarks_t b = {0};
    folder_bookmarks_init(&b, f.path);
    assert(!b.available && !b.count);
    assert(folder_bookmarks_add(&b, "/A") == FOLDER_BOOKMARK_IO_ERROR);
    folder_bookmarks_deinit(&b);
    cleanup(&f);
}

int main(void) {
    test_persistence_and_order();
    test_full_list();
    test_paths();
    test_labels_and_invalid_entries();
    test_failed_write_rollback();
    test_recovery();
    test_bad_file();
    puts("Folder bookmarks: 7 cases passed");
    return 0;
}
