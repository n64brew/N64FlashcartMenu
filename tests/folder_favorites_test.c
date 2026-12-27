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
// Emulate the target's lack of POSIX rename and inject partial writes of
// the primary file, including failures while restoring the old backup.
static char dir[] = "/tmp/n64-favorites-XXXXXX";
static char filename[128], backup[136], temp[136], marker[136];
static FILE *primary_output;
static int fail_primary_writes;
static int rename_calls;

static FILE *test_fopen(const char *name, const char *mode) {
    FILE *file = fopen(name, mode);
    if (file && strcmp(name, filename) == 0 && strcmp(mode, "wb") == 0)
        primary_output = file;
    return file;
}

static size_t test_fwrite(const void *data, size_t size, size_t count, FILE *file) {
    if (file == primary_output && fail_primary_writes > 0) {
        fail_primary_writes--;
        return fwrite(data, size, count / 2, file);
    }
    return fwrite(data, size, count, file);
}

static int test_fclose(FILE *file) {
    if (file == primary_output) primary_output = NULL;
    return fclose(file);
}

#define fopen test_fopen
#define fwrite test_fwrite
#define fclose test_fclose
// Fail if the production code reintroduces rename(). The host-only fixtures
// below may still use the real rename to simulate files left after interruption.
#define rename(a, b) (rename_calls++, errno = ENOSYS, -1)
#include "../src/menu/bookkeeping.c"
#undef rename
#undef fclose
#undef fwrite
#undef fopen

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

static void test_partial_write_and_recovery(void) {
    bookkeeping_t b = {0};
    bookkeeping_load(&b);
    assert(bookkeeping_favorite_remove(&b, 0) == FAVORITE_OK);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);

    // Fail the primary replacement after the new temp and old backup were
    // written. The old primary and in-memory list must both be restored.
    fail_primary_writes = 1;
    assert(add(&b, "/Interrupted", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_IO_ERROR);
    assert(fail_primary_writes == 0);
    assert(bookkeeping_is_available());
    assert(access(marker, F_OK) != 0);
    assert(access(backup, F_OK) != 0);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);
    clean(&b);
    bookkeeping_load(&b);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);

    // Fail both the primary update and rollback. Don't trust the partial
    // primary, don't overwrite the backup, and disable changes until restart.
    fail_primary_writes = 2;
    assert(add(&b, "/Interrupted again", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_IO_ERROR);
    assert(fail_primary_writes == 0);
    assert(!bookkeeping_is_available());
    assert(access(marker, F_OK) == 0);
    assert(access(backup, F_OK) == 0);
    assert(add(&b, "/Blocked", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_IO_ERROR);
    assert(bookkeeping_favorite_remove(&b, 0) == FAVORITE_IO_ERROR);
    clean(&b);

    // Simulate restarting while the storage is still failing. Recovery keeps
    // the old list readable and pending transaction intact.
    bookkeeping_init(filename);
    fail_primary_writes = 1;
    bookkeeping_load(&b);
    assert(fail_primary_writes == 0);
    assert(!bookkeeping_is_available());
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);
    assert(access(marker, F_OK) == 0);
    clean(&b);

    // A subsequent restart with writable storage restores the intact backup.
    bookkeeping_init(filename);
    bookkeeping_load(&b);
    assert(bookkeeping_is_available());
    assert(access(marker, F_OK) != 0);
    assert(access(backup, F_OK) != 0);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Folder 31") == 0);
    assert(add(&b, "/After recovery", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_OK);
    clean(&b);
}

static void test_history_path_limits(void) {
    bookkeeping_t b = {0};
    bookkeeping_load(&b);
    char path255[256], path256[257];
    memset(path255, 'a', sizeof(path255) - 1);
    memset(path256, 'b', sizeof(path256) - 1);
    path255[0] = path256[0] = '/';
    path255[128] = path256[128] = '/';
    path255[255] = path256[256] = 0;
    path_t *fits = path_create(path255);
    path_t *too_long = path_create(path256);
    path_t *short_path = path_create("/Game.z64");

    bookkeeping_history_add(&b, fits, fits, BOOKKEEPING_TYPE_PATCH);
    assert(strcmp(path_get(b.history_items[0].primary_path), path255) == 0);
    assert(strcmp(path_get(b.history_items[0].secondary_path), path255) == 0);
    bookkeeping_history_add(&b, too_long, NULL, BOOKKEEPING_TYPE_ROM);
    bookkeeping_history_add(&b, short_path, too_long, BOOKKEEPING_TYPE_PATCH);
    bookkeeping_history_add(&b, NULL, NULL, BOOKKEEPING_TYPE_ROM);
    assert(strcmp(path_get(b.history_items[0].primary_path), path255) == 0);
    assert(strcmp(path_get(b.history_items[0].secondary_path), path255) == 0);

    // Invalid History entries must not poison subsequent Favorites saves.
    assert(bookkeeping_favorite_remove(&b, 0) == FAVORITE_OK);
    assert(add(&b, "/Path limit test", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_OK);
    clean(&b);
    bookkeeping_load(&b);
    assert(strcmp(path_get(b.history_items[0].primary_path), path255) == 0);
    assert(strcmp(path_get(b.history_items[0].secondary_path), path255) == 0);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Path limit test") == 0);
    path_free(fits);
    path_free(too_long);
    path_free(short_path);
    clean(&b);
}

static void test_downgrade_pending_recovery(void) {
    bookkeeping_t b = {0};
    // Simulate a pending recovery followed by a successful legacy writer.
    assert(history_copy(filename, backup, false));
    assert(history_mark_pending(marker));
    ini_t *legacy = ini_create();
    assert(legacy);
    ini_set_string(legacy, "history", "0_primary_path", "sd:/Legacy update.z64");
    ini_set_int(legacy, "history", "0_type", BOOKKEEPING_TYPE_ROM);
    ini_set_string(legacy, "favorite", "0_primary_path", "sd:/Legacy favorite.z64");
    ini_set_int(legacy, "favorite", "0_type", BOOKKEEPING_TYPE_ROM);
    assert(ini_save(legacy, filename));
    ini_free(legacy);
    assert(!history_primary_tagged());

    bookkeeping_init(filename);
    bookkeeping_load(&b);
    assert(!bookkeeping_is_available());
    assert(strcmp(path_get(b.history_items[0].primary_path), "sd:/Legacy update.z64") == 0);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "sd:/Legacy favorite.z64") == 0);
    assert(add(&b, "/Cannot overwrite backup", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_IO_ERROR);
    assert(access(marker, F_OK) == 0 && access(backup, F_OK) == 0);
    ini_t *preserved = ini_load(filename);
    assert(preserved);
    assert(strcmp(ini_get_string(preserved, "history", "0_primary_path", ""), "sd:/Legacy update.z64") == 0);
    ini_free(preserved);
    preserved = ini_load(backup);
    assert(preserved);
    assert(strcmp(ini_get_string(preserved, "favorite", "0_primary_path", ""), "/Path limit test") == 0);
    ini_free(preserved);
    clean(&b);

    // Even an empty legacy file is ambiguous. Keep the backup readable
    // without overwriting the empty primary or clearing pending recovery.
    FILE *empty = fopen(filename, "wb");
    assert(empty && fclose(empty) == 0);
    bookkeeping_init(filename);
    bookkeeping_load(&b);
    assert(!bookkeeping_is_available());
    struct stat st;
    assert(stat(filename, &st) == 0 && st.st_size == 0);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Path limit test") == 0);
    assert(access(marker, F_OK) == 0 && access(backup, F_OK) == 0);
    clean(&b);

    // User chooses the backup and moves the conflicting primary aside.
    assert(unlink(filename) == 0);
    bookkeeping_init(filename);
    bookkeeping_load(&b);
    assert(bookkeeping_is_available());
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/Path limit test") == 0);
    assert(access(marker, F_OK) != 0 && access(backup, F_OK) != 0);
    clean(&b);

    // An untouched legacy primary identical to its backup is safe.
    legacy_file();
    assert(history_copy(filename, backup, false));
    assert(history_mark_pending(marker));
    bookkeeping_init(filename);
    bookkeeping_load(&b);
    assert(bookkeeping_is_available());
    assert(strcmp(path_get(b.history_items[0].primary_path), "sd:/Game.z64") == 0);
    assert(access(marker, F_OK) != 0 && access(backup, F_OK) != 0);
    clean(&b);
}

static void test_read_only_and_first_save(void) {
    bookkeeping_t b = {0};
    assert(unlink(filename) == 0);
    assert(mkdir(filename, 0700) == 0);
    bookkeeping_init(filename);
    bookkeeping_load(&b);
    assert(!bookkeeping_is_available());
    assert(add(&b, "/Blocked", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_IO_ERROR);
    assert(rmdir(filename) == 0);
    // Storage returning mid-session doesn't authorize overwriting the list.
    assert(add(&b, "/Still blocked", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_IO_ERROR);
    bookkeeping_init(filename);
    bookkeeping_load(&b);
    assert(bookkeeping_is_available());
    assert(add(&b, "/First favorite", BOOKKEEPING_TYPE_FOLDER) == FAVORITE_OK);
    clean(&b);
    bookkeeping_load(&b);
    assert(strcmp(path_get(b.favorite_items[0].primary_path), "/First favorite") == 0);
    clean(&b);
}

int main(void) {
    assert(mkdtemp(dir));
    snprintf(filename, sizeof(filename), "%s/history.ini", dir);
    snprintf(backup, sizeof(backup), "%s.bak", filename);
    snprintf(temp, sizeof(temp), "%s.tmp", filename);
    snprintf(marker, sizeof(marker), "%s.txn", filename);
    bookkeeping_init(filename);
    test_legacy_and_capacity();
    test_invalid_and_failed_write();
    test_folder_never_enters_history();
    test_partial_write_and_recovery();
    test_history_path_limits();
    test_downgrade_pending_recovery();
    test_read_only_and_first_save();
    assert(rename_calls == 0);
    assert(access(temp, F_OK) != 0);
    assert(access(backup, F_OK) != 0);
    assert(access(marker, F_OK) != 0);
    assert(unlink(filename) == 0);
    assert(rmdir(dir) == 0);
    puts("Folder favorites: legacy compatibility, capacity, validation, rename-free persistence, partial-write rollback, restart recovery, history path limits, downgrade protection and read-only handling passed");
    return 0;
}
