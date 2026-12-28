#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <fatfs/ff.h>

static bool fail_close;
static unsigned int fail_rename_at;
static unsigned int fail_restore_at;
static unsigned int rename_calls;

static int test_fclose(FILE *file) {
    int result = fclose(file);
    if (fail_close) {
        fail_close = false;
        return EOF;
    }
    return result;
}

// Model FatFs rename semantics: an existing destination must not be replaced.
FRESULT f_rename(const TCHAR *old_path, const TCHAR *new_path) {
    struct stat st;
    if (++rename_calls == fail_rename_at || rename_calls == fail_restore_at) return FR_DISK_ERR;
    if (stat(new_path, &st) == 0) return FR_EXIST;
    if (errno != ENOENT) return FR_DISK_ERR;
    return rename(old_path, new_path) == 0 ? FR_OK : FR_DISK_ERR;
}

char *strip_fs_prefix(char *path) { return path; }

// Compile the actual loader with the host SDK stub, not a separate mock implementation.
#define debugf(...) ((void)0)
#define fclose test_fclose
#include "../src/menu/datel_codes.c"
#undef fclose

static void write_fixture(path_t *path, const char *text) {
    FILE *file = fopen(path_get(path), "w");
    assert(file);
    assert(fputs(text, file) >= 0);
    assert(fclose(file) == 0);
}

static void expect_file_contents(const char *path, const char *expected) {
    FILE *file = fopen(path, "rb");
    assert(file);
    char data[128];
    size_t length = fread(data, 1, sizeof(data), file);
    assert(!ferror(file));
    assert(fclose(file) == 0);
    assert(length == strlen(expected));
    assert(memcmp(data, expected, length) == 0);
}

static void expect_code(uint32_t address) {
    assert(get_cheat_codes()[0].address == address);
    assert(get_cheat_codes()[0].enabled == (address != 0));
}

// Exercise the append/replace boundary and all valid long CHT lengths.
static void test_long_cht_paths(path_t *games) {
    for (size_t length = FF_MAX_LFN - 4; length <= FF_MAX_LFN; length++) {
        bool shortened = length > FF_MAX_LFN - 4;
        char name[FF_MAX_LFN + 1];
        memset(name, 'C', length - 4);
        memcpy(name + length - 4, length == FF_MAX_LFN ? ".CHT" : ".cht", 5);
        path_t *file = path_clone_push(games, name);

        char expected[FF_MAX_LFN + 1];
        size_t prefix = shortened ? length - 4 : length;
        memcpy(expected, name, prefix);
        memcpy(expected + prefix, shortened ? ".cbk" : ".bak", 5);
        path_t *backup = path_clone_push(games, expected);
        memcpy(expected + prefix, shortened ? ".ctm" : ".tmp", 5);
        path_t *temporary = path_clone_push(games, expected);
        char *actual = cheat_sidecar_path(path_get(file), ".bak");
        assert(actual && strcmp(actual, path_get(backup)) == 0);
        free(actual);
        actual = cheat_sidecar_path(path_get(file), ".tmp");
        assert(actual && strcmp(actual, path_get(temporary)) == 0);
        free(actual);

        const char *original = "80000002 0002 Local\n";
        const char *disabled = ": 80000002 0002 Local\n";
        write_fixture(file, original);
        assert(load_cheats_from_file(path_get(file)));
        get_cheat_codes()[0].enabled = false;
        fail_close = true;
        assert(!save_cheats_to_file(path_get(file)));
        expect_file_contents(path_get(file), original);
        assert(save_cheats_to_file(path_get(file)));
        expect_file_contents(path_get(file), disabled);
        assert(access(path_get(backup), F_OK) != 0);
        assert(access(path_get(temporary), F_OK) != 0);

        get_cheat_codes()[0].enabled = true;
        write_fixture(backup, "existing backup");
        assert(!save_cheats_to_file(path_get(file)));
        expect_file_contents(path_get(backup), "existing backup");
        expect_file_contents(path_get(file), disabled);
        assert(unlink(path_get(backup)) == 0);
        write_fixture(temporary, "existing temporary");
        assert(!save_cheats_to_file(path_get(file)));
        expect_file_contents(path_get(temporary), "existing temporary");
        expect_file_contents(path_get(file), disabled);
        assert(unlink(path_get(temporary)) == 0);

        // Failed publication and rollback retain the original for manual recovery.
        rename_calls = 0;
        fail_rename_at = 2;
        fail_restore_at = 3;
        assert(!save_cheats_to_file(path_get(file)));
        fail_rename_at = fail_restore_at = 0;
        expect_file_contents(path_get(backup), disabled);
        assert(access(path_get(file), F_OK) != 0);
        assert(access(path_get(temporary), F_OK) != 0);
        assert(!save_cheats_to_file(path_get(file)));
        expect_file_contents(path_get(backup), disabled);
        assert(f_rename(path_get(backup), path_get(file)) == FR_OK);
        assert(load_cheats_from_file(path_get(file)));
        assert(!get_cheat_codes()[0].enabled);
        assert(unlink(path_get(file)) == 0);

        path_free(temporary);
        path_free(backup);
        path_free(file);
    }
}

int main(void) {
    char root[] = "/tmp/n64-cheat-pack-XXXXXX";
    assert(mkdtemp(root));
    path_t *menu = path_init(root, "menu");
    path_t *pack = path_clone_push(menu, "cheats");
    path_t *games = path_init(root, "games");
    assert(mkdir(path_get(menu), 0700) == 0);
    assert(mkdir(path_get(pack), 0700) == 0);
    assert(mkdir(path_get(games), 0700) == 0);
    rom_info_t info = {.game_code = {'N','A','B','E'}, .version = 0, .check_code = (int64_t)0x123456789ABCDEF0ULL};
    rom_info_t other = info;
    other.game_code[3] = 'J';
    path_t *shared = path_clone_push(pack, "NABE-00-123456789ABCDEF0.datel");
    path_t *rom = path_clone_push(games, "Renamed Game.z64");
    path_t *second = path_init(root, "Some Other Name.v64");
    path_t *local = path_clone(rom);
    path_ext_replace(local, "datel");

    write_fixture(shared, "80000001 0001 Shared\n");
    assert(load_cheats_for_rom_path(rom, root, &info));
    expect_code(0x80000001);
    assert(cheats_loaded_for_rom_path(rom, &info));
    cheat_summary_t summary = cheats_get_summary();
    assert(summary.source == CHEAT_SOURCE_SHARED && summary.available == 1 && summary.enabled == 1);
    assert(!cheats_allowed_for_boot(false));
    assert(cheats_allowed_for_boot(true));

    // A valid 255-character cheat filename needs same-length staging and
    // backup names. Both ordinary saves and interrupted-save recovery work.
    char long_name[254];
    memset(long_name, 'A', 249);
    memcpy(long_name + 249, ".z64", 5);
    path_t *long_rom = path_clone_push(games, long_name);
    path_t *long_local = path_clone(long_rom);
    path_ext_replace(long_local, "datel");
    path_t *long_backup = path_clone(long_local);
    path_ext_replace(long_backup, "d.bak");
    path_t *long_temporary = path_clone(long_local);
    path_ext_replace(long_temporary, "d.tmp");
    assert(strlen(path_last_get(long_local)) == FF_MAX_LFN);
    assert(load_cheats_for_rom_path(long_rom, root, &info));
    assert(cheats_get_summary().source == CHEAT_SOURCE_SHARED);
    expect_code(0x80000001);
    assert(save_cheats_local(long_rom, true));
    expect_file_contents(path_get(long_local), "80000001 0001 Shared\n");
    assert(!save_cheats_local(long_rom, true));

    get_cheat_codes()[0].enabled = false;
    assert(save_cheats_to_file(path_get(long_local)));
    const char *long_old = ": 80000001 0001 Shared\n";
    expect_file_contents(path_get(long_local), long_old);
    assert(access(path_get(long_backup), F_OK) != 0);
    assert(access(path_get(long_temporary), F_OK) != 0);

    get_cheat_codes()[0].enabled = true;
    write_fixture(long_backup, "existing backup");
    assert(!save_cheats_local(long_rom, false));
    expect_file_contents(path_get(long_backup), "existing backup");
    expect_file_contents(path_get(long_local), long_old);
    assert(unlink(path_get(long_backup)) == 0);
    write_fixture(long_temporary, "existing temporary");
    assert(!save_cheats_local(long_rom, false));
    expect_file_contents(path_get(long_temporary), "existing temporary");
    expect_file_contents(path_get(long_local), long_old);
    assert(unlink(path_get(long_temporary)) == 0);

    rename_calls = 0;
    fail_rename_at = 2;
    fail_restore_at = 3;
    assert(!save_cheats_local(long_rom, false));
    fail_rename_at = fail_restore_at = 0;
    expect_file_contents(path_get(long_backup), long_old);
    assert(access(path_get(long_local), F_OK) != 0);
    assert(!load_cheats_for_rom_path(long_rom, root, &info));
    assert(cheats_get_summary().source == CHEAT_SOURCE_RECOVERY);
    assert(!save_cheats_local(long_rom, true));
    expect_file_contents(path_get(long_backup), long_old);
    assert(f_rename(path_get(long_backup), path_get(long_local)) == FR_OK);
    assert(load_cheats_for_rom_path(long_rom, root, &info));
    assert(cheats_get_summary().source == CHEAT_SOURCE_LOCAL);
    assert(!get_cheat_codes()[0].enabled);
    assert(unlink(path_get(long_local)) == 0);
    path_free(long_temporary);
    path_free(long_backup);
    path_free(long_local);
    path_free(long_rom);
    test_long_cht_paths(games);
    assert(load_cheats_for_rom_path(rom, root, &info));
    assert(!cheats_loaded_for_rom_path(second, &info));
    assert(load_cheats_for_rom_path(second, root, &info));
    expect_code(0x80000001);

    // Exact region, revision and header checksum are all required.
    assert(!cheats_loaded_for_rom_path(second, &other));
    assert(load_cheats_for_rom_path(second, root, &other));
    expect_code(0);
    other = info; other.version = 1;
    assert(load_cheats_for_rom_path(second, root, &other));
    expect_code(0);
    other = info; other.check_code++;
    assert(load_cheats_for_rom_path(second, root, &other));
    expect_code(0);
    other = info; other.game_code[0] = '/';
    assert(!shared_cheat_path(root, &other));
    assert(load_cheats_for_rom_path(second, root, &other));
    expect_code(0);
    other = info; other.check_code = 0;
    assert(!shared_cheat_path(root, &other));

    // An existing sibling wins, even if empty or malformed.
    write_fixture(local, "80000002 0002 Local\n");
    assert(load_cheats_for_rom_path(rom, root, &info));
    expect_code(0x80000002);
    write_fixture(local, "");
    assert(load_cheats_for_rom_path(rom, root, &info));
    expect_code(0);
    write_fixture(local, "not a cheat\n");
    assert(!load_cheats_for_rom_path(rom, root, &info));
    expect_code(0);
    assert(!cheats_loaded_for_rom_path(rom, &info));
    assert(unlink(path_get(local)) == 0);
    assert(mkdir(path_get(local), 0700) == 0);
    assert(!load_cheats_for_rom_path(rom, root, &info));
    expect_code(0);
    assert(rmdir(path_get(local)) == 0);

    assert(load_cheats_for_rom_path(rom, root, &info));
    expect_code(0x80000001);
    get_cheat_codes()[0].enabled = false;
    assert(cheats_loaded_for_rom_path(rom, &info));
    // Failed ordinary saves must not create an override that masks a shared pack.
    fail_close = true;
    assert(!save_cheats_local(rom, false));
    assert(access(path_get(local), F_OK) != 0);
    rename_calls = 0;
    fail_rename_at = 1;
    assert(!save_cheats_local(rom, false));
    fail_rename_at = 0;
    assert(access(path_get(local), F_OK) != 0);
    assert(load_cheats_for_rom_path(rom, root, &info));
    assert(cheats_get_summary().source == CHEAT_SOURCE_SHARED);
    expect_code(0x80000001);
    get_cheat_codes()[0].enabled = false;
    // Copy changes locally, leaving the shared pack untouched.
    summary = cheats_get_summary();
    assert(summary.source == CHEAT_SOURCE_SHARED && summary.available == 1 && summary.enabled == 0);
    assert(save_cheats_local(rom, true));
    assert(cheats_get_summary().source == CHEAT_SOURCE_LOCAL);
    assert(cheats_allowed_for_boot(false));
    assert(cheats_allowed_for_boot(true));
    get_cheat_codes()[0].enabled = true;
    assert(!save_cheats_local(rom, true));
    assert(!export_cheats_to_pack(root, &info));

    // Preserve existing overrides on write/close, backup, and commit failures.
    const char *old_contents = ": 80000001 0001 Shared\n";
    fail_close = true;
    assert(!save_cheats_local(rom, false));
    expect_file_contents(path_get(local), old_contents);
    rename_calls = 0;
    fail_rename_at = 1;
    assert(!save_cheats_local(rom, false));
    expect_file_contents(path_get(local), old_contents);
    rename_calls = 0;
    fail_rename_at = 2;
    assert(!save_cheats_local(rom, false));
    expect_file_contents(path_get(local), old_contents);

    // If the storage also rejects rollback, retain the original as .bak and
    // refuse further saves until the user has recovered it.
    rename_calls = 0;
    fail_restore_at = 3;
    assert(!save_cheats_local(rom, false));
    fail_rename_at = fail_restore_at = 0;
    char backup[512];
    assert(snprintf(backup, sizeof(backup), "%s.bak", path_get(local)) > 0);
    expect_file_contents(backup, old_contents);
    assert(!save_cheats_local(rom, false));
    expect_file_contents(backup, old_contents);
    // A recoverable local override is not absent: do not enable shared codes.
    assert(!load_cheats_for_rom_path(rom, root, &info));
    expect_code(0);
    assert(cheats_get_summary().source == CHEAT_SOURCE_RECOVERY);
    assert(!cheats_loaded_for_rom_path(rom, &info));
    assert(!save_cheats_local(rom, true));
    expect_file_contents(backup, old_contents);
    assert(f_rename(backup, path_get(local)) == FR_OK);

    invalidate_cheats_sync();
    assert(load_cheats_for_rom_path(rom, root, &info));
    assert(!get_cheat_codes()[0].enabled && get_cheat_codes()[0].address == 0x80000001);
    get_cheat_codes()[0].enabled = true;
    assert(save_cheats_local(rom, false));
    assert(load_cheats_for_rom_path(rom, root, &info));
    expect_code(0x80000001);
    assert(load_cheats_for_rom_path(second, root, &info));
    expect_code(0x80000001);

    // Reload observes storage changes, and export creates a new exact identity.
    write_fixture(shared, "80000003 0003 Updated\r\n: 80000004 0004 Disabled\r\n");
    assert(load_cheats_for_rom_path(second, root, &info));
    summary = cheats_get_summary();
    assert(summary.source == CHEAT_SOURCE_SHARED && summary.available == 2 && summary.enabled == 1);
    expect_code(0x80000003);
    assert(strcmp(get_cheat_codes()[0].description, "Updated") == 0);
    assert(strcmp(get_cheat_codes()[1].description, "Disabled") == 0);
    char export_root[] = "/tmp/n64-cheat-export-XXXXXX";
    assert(mkdtemp(export_root));
    assert(export_cheats_to_pack(export_root, &info));
    assert(!export_cheats_to_pack(export_root, &info));
    path_t *exported = shared_cheat_path(export_root, &info);
    assert(load_cheats_from_file(path_get(exported)));
    expect_code(0x80000003);
    assert(!get_cheat_codes()[1].enabled);
    FILE *export_file = fopen(path_get(exported), "rb");
    assert(export_file);
    int byte;
    while ((byte = fgetc(export_file)) != EOF) assert(byte != '\r');
    assert(fclose(export_file) == 0);
    assert(unlink(path_get(exported)) == 0);
    path_free(exported);
    path_t *export_dir = path_init(export_root, "menu/cheats");
    assert(rmdir(path_get(export_dir)) == 0);
    path_free(export_dir);
    export_dir = path_init(export_root, "menu");
    assert(rmdir(path_get(export_dir)) == 0);
    path_free(export_dir);
    assert(rmdir(export_root) == 0);

    // Embedded NULs must not hide an unparsed suffix from the console loader.
    FILE *nul_file = fopen(path_get(shared), "wb");
    assert(nul_file);
    static const char nul_contents[] = "80000001 0001 Valid\n\0malformed\n";
    assert(fwrite(nul_contents, 1, sizeof(nul_contents) - 1, nul_file) == sizeof(nul_contents) - 1);
    assert(fclose(nul_file) == 0);
    assert(!load_cheats_for_rom_path(second, root, &info));
    assert(cheats_get_summary().source == CHEAT_SOURCE_ERROR);
    expect_code(0);
    assert(!cheats_loaded_for_rom_path(second, &info));

    // An invalid shared list must not retain previously loaded cheats.
    write_fixture(shared, "malformed\n");
    assert(!load_cheats_for_rom_path(second, root, &info));
    expect_code(0);
    assert(!cheats_loaded_for_rom_path(second, &info));
    assert(cheats_get_summary().source == CHEAT_SOURCE_ERROR);
    assert(snprintf(backup, sizeof(backup), "%s.bak", path_get(shared)) > 0);
    assert(f_rename(path_get(shared), backup) == FR_OK);
    assert(!load_cheats_for_rom_path(second, root, &info));
    assert(cheats_get_summary().source == CHEAT_SOURCE_RECOVERY);
    expect_code(0);
    assert(unlink(backup) == 0);
    assert(load_cheats_for_rom_path(second, root, &info));
    expect_code(0);
    assert(cheats_get_summary().source == CHEAT_SOURCE_NONE);

    invalidate_cheats_sync();
    assert(unlink(path_get(local)) == 0);
    assert(rmdir(path_get(games)) == 0);
    assert(rmdir(path_get(pack)) == 0);
    assert(rmdir(path_get(menu)) == 0);
    assert(rmdir(root) == 0);
    path_free(local); path_free(second); path_free(rom); path_free(shared);
    path_free(games); path_free(pack); path_free(menu);
    puts("Shared cheat pack lookup and override tests passed");
    return 0;
}
