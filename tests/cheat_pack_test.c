#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Compile the actual loader with the host SDK stub, not a separate mock implementation.
#define debugf(...) ((void)0)
#include "../src/menu/datel_codes.c"

static void write_fixture(path_t *path, const char *text) {
    FILE *file = fopen(path_get(path), "w");
    assert(file);
    assert(fputs(text, file) >= 0);
    assert(fclose(file) == 0);
}

static void expect_code(uint32_t address) {
    assert(get_cheat_codes()[0].address == address);
    assert(get_cheat_codes()[0].enabled == (address != 0));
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
    // Copy changes locally, leaving the shared pack untouched.
    summary = cheats_get_summary();
    assert(summary.source == CHEAT_SOURCE_SHARED && summary.available == 1 && summary.enabled == 0);
    assert(save_cheats_local(rom, true));
    assert(cheats_get_summary().source == CHEAT_SOURCE_LOCAL);
    get_cheat_codes()[0].enabled = true;
    assert(!save_cheats_local(rom, true));
    assert(!export_cheats_to_pack(root, &info));
    invalidate_cheats_sync();
    assert(load_cheats_for_rom_path(rom, root, &info));
    assert(!get_cheat_codes()[0].enabled && get_cheat_codes()[0].address == 0x80000001);
    assert(load_cheats_for_rom_path(second, root, &info));
    expect_code(0x80000001);

    // Reload observes storage changes, and export creates a new exact identity.
    write_fixture(shared, "80000003 0003 Updated\n: 80000004 0004 Disabled\n");
    assert(load_cheats_for_rom_path(second, root, &info));
    summary = cheats_get_summary();
    assert(summary.source == CHEAT_SOURCE_SHARED && summary.available == 2 && summary.enabled == 1);
    expect_code(0x80000003);
    char export_root[] = "/tmp/n64-cheat-export-XXXXXX";
    assert(mkdtemp(export_root));
    assert(export_cheats_to_pack(export_root, &info));
    assert(!export_cheats_to_pack(export_root, &info));
    path_t *exported = shared_cheat_path(export_root, &info);
    assert(load_cheats_from_file(path_get(exported)));
    expect_code(0x80000003);
    assert(!get_cheat_codes()[1].enabled);
    assert(unlink(path_get(exported)) == 0);
    path_free(exported);
    path_t *export_dir = path_init(export_root, "menu/cheats");
    assert(rmdir(path_get(export_dir)) == 0);
    path_free(export_dir);
    export_dir = path_init(export_root, "menu");
    assert(rmdir(path_get(export_dir)) == 0);
    path_free(export_dir);
    assert(rmdir(export_root) == 0);

    // An invalid shared list must not retain previously loaded cheats.
    write_fixture(shared, "malformed\n");
    assert(!load_cheats_for_rom_path(second, root, &info));
    expect_code(0);
    assert(!cheats_loaded_for_rom_path(second, &info));
    assert(cheats_get_summary().source == CHEAT_SOURCE_ERROR);
    assert(unlink(path_get(shared)) == 0);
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
