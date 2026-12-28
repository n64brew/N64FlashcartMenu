#include <acutest.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Run the real loader/INI parser against host files, mocking cartridge I/O. */
void debugf (const char *format, ...) { (void) format; }
void *scratch_malloc (size_t size) { return malloc(size); }
void scratch_free (void *pointer) { free(pointer); }

typedef struct { uint8_t r, g, b, a; } color_t;
bool is_memory_expanded (void);
#undef ALIGN
#undef MIN
#undef MAX
#include "../src/menu/cart_load.c"
#include "../src/menu/ini_parser.c"
#include "../src/menu/path.c"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "../src/utils/fs.c"
#pragma GCC diagnostic pop

static char directory[] = "/tmp/n64-emu-offset-XXXXXX";
static char calls[8];
static char loaded_emulator[512], loaded_game[512], loaded_save[512];
static uint32_t loaded_rom_offset, loaded_file_offset;
static flashcart_save_type_t loaded_save_type;
static flashcart_err_t file_result;
static menu_t menu;
static entry_t entry;

flashcart_err_t flashcart_load_rom (char *path, bool byte_swap, flashcart_progress_callback_t *progress) {
    (void)progress;
    TEST_CHECK(!byte_swap);
    snprintf(loaded_emulator, sizeof(loaded_emulator), "%s", path);
    strcat(calls, "R");
    return FLASHCART_OK;
}
flashcart_err_t flashcart_load_file (char *path, uint32_t rom_offset, uint32_t file_offset) {
    snprintf(loaded_game, sizeof(loaded_game), "%s", path);
    loaded_rom_offset = rom_offset;
    loaded_file_offset = file_offset;
    strcat(calls, "F");
    if (file_offset % FS_SECTOR_SIZE != 0) return FLASHCART_ERR_ARGS;
    return file_result;
}
flashcart_err_t flashcart_load_save (char *path, flashcart_save_type_t save_type) {
    snprintf(loaded_save, sizeof(loaded_save), "%s", path);
    loaded_save_type = save_type;
    strcat(calls, "S");
    return FLASHCART_OK;
}

static void fixture_file (const char *relative, const char *contents, size_t size) {
    path_t *path = path_init(directory, (char *) relative);
    FILE *file = fopen(path_get(path), "wb");
    TEST_ASSERT(file != NULL);
    if (contents) {
        TEST_ASSERT(fwrite(contents, 1, size, file) == size);
    } else {
        TEST_ASSERT(ftruncate(fileno(file), (off_t) size) == 0);
    }
    TEST_ASSERT(fclose(file) == 0);
    path_free(path);
}
static void fixture_remove (const char *relative) {
    path_t *path = path_init(directory, (char *) relative);
    TEST_ASSERT(unlink(path_get(path)) == 0);
    path_free(path);
}
static void setup (size_t size, const char *config) {
    strcpy(directory, "/tmp/n64-emu-offset-XXXXXX");
    TEST_ASSERT(mkdtemp(directory) != NULL);
    memset(&menu, 0, sizeof(menu));
    menu.storage_prefix = directory;
    menu.browser.directory = path_create(directory);
    entry.name = "game.smc";
    menu.browser.entry = &entry;
    calls[0] = '\0';
    loaded_file_offset = UINT32_MAX;
    file_result = FLASHCART_OK;
    path_t *path = path_init(directory, EMU_LOCATION);
    TEST_ASSERT(!directory_create(path_get(path)));
    path_free(path);
    fixture_file("/menu/emulators/sodium64.z64", NULL, 1);
    fixture_file("/menu/emulators/neon64bu.rom", NULL, 1);
    fixture_file("/menu/emulators/custom.z64", NULL, 1);
    fixture_file("/game.smc", NULL, size);
    if (config) {
        fixture_file(EMU_CONFIG, config, strlen(config));
    }
}
static void teardown (const char *config, bool game_exists) {
    if (config) fixture_remove(EMU_CONFIG);
    if (game_exists) fixture_remove("/game.smc");
    fixture_remove("/menu/emulators/sodium64.z64");
    fixture_remove("/menu/emulators/neon64bu.rom");
    fixture_remove("/menu/emulators/custom.z64");
    path_t *path = path_init(directory, EMU_LOCATION);
    TEST_ASSERT(rmdir(path_get(path)) == 0);
    path_pop(path);
    TEST_ASSERT(rmdir(path_get(path)) == 0);
    TEST_ASSERT(rmdir(directory) == 0);
    path_free(path);
    path_free(menu.browser.directory);
}
static void expect_load (size_t size, const char *config, cart_load_emu_type_t type, uint32_t expected) {
    setup(size, config);
    TEST_CHECK(cart_load_emulator(&menu, type, NULL) == CART_LOAD_OK);
    TEST_CHECK(strcmp(calls, "RFS") == 0);
    TEST_CHECK(loaded_file_offset == expected);
    TEST_CHECK(strcmp(file_basename(loaded_game), "game.smc") == 0);
    TEST_CHECK(strcmp(file_basename(loaded_save), "game.sav") == 0);
    TEST_CHECK(file_get_size(loaded_game) == (int64_t) size);
    teardown(config, true);
}
static void test_defaults (void) {
    expect_load(1536, NULL, CART_LOAD_EMU_TYPE_SNES, 512);
    expect_load(1024, NULL, CART_LOAD_EMU_TYPE_SNES, 0);
    expect_load(1536, "[snes]\nrom = sodium64.z64\n", CART_LOAD_EMU_TYPE_SNES, 512);
    expect_load(1536, "[snes]\nfile_offset = auto\n", CART_LOAD_EMU_TYPE_SNES, 512);
    expect_load(1536, NULL, CART_LOAD_EMU_TYPE_NES, 0);
    expect_load(1536, "[snes]\nfile_offset = 512\n", CART_LOAD_EMU_TYPE_NES, 0);
}
static void test_overrides (void) {
    expect_load(1536, "[snes]\nfile_offset = 0\n", CART_LOAD_EMU_TYPE_SNES, 0);
    expect_load(1024, "[snes]\nfile_offset = 512\n", CART_LOAD_EMU_TYPE_SNES, 512);
    expect_load(1024, "[snes]\nfile_offset = 0x200\n", CART_LOAD_EMU_TYPE_SNES, 512);
    expect_load(1536, "[nes]\nfile_offset = 1024\n", CART_LOAD_EMU_TYPE_NES, 1024);
    expect_load(1024, "[nes]\nfile_offset = 0512\n", CART_LOAD_EMU_TYPE_NES, 512);

    const char *config = "[snes]\nrom = custom.z64\nrom_offset = 0x300000\nsave_type = 5\nfile_offset = 0x200\n";
    setup(1024, config);
    TEST_CHECK(cart_load_emulator(&menu, CART_LOAD_EMU_TYPE_SNES, NULL) == CART_LOAD_OK);
    TEST_CHECK(strcmp(calls, "RFS") == 0);
    TEST_CHECK(strcmp(file_basename(loaded_emulator), "custom.z64") == 0);
    TEST_CHECK(loaded_rom_offset == 0x300000);
    TEST_CHECK(loaded_file_offset == 512);
    TEST_CHECK(loaded_save_type == FLASHCART_SAVE_TYPE_SRAM_1MBIT);
    teardown(config, true);
}
static void test_invalid_offsets (void) {
    const char *values[] = {"", "-1", "+1", "0x", "0x100000000", "4294967296",
                            "18446744073709551616", "512junk", "1024", "2048",
                            "0xFFFFFFFF", "AUTOjunk", "16", "010", "513", "0x10"};
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        TEST_CASE(values[i]);
        char config[128];
        snprintf(config, sizeof(config), "[snes]\nfile_offset = %s\n", values[i]);
        setup(1024, config);
        TEST_CHECK(cart_load_emulator(&menu, CART_LOAD_EMU_TYPE_SNES, NULL) == CART_LOAD_ERR_EMU_FILE_OFFSET_INVALID);
        TEST_CHECK(calls[0] == '\0');
        teardown(config, true);
    }
    // Alignment is enforced for non-SNES emulators as well.
    const char *nes_invalid = "[nes]\nfile_offset = 16\n";
    setup(1024, nes_invalid);
    TEST_CHECK(cart_load_emulator(&menu, CART_LOAD_EMU_TYPE_NES, NULL) == CART_LOAD_ERR_EMU_FILE_OFFSET_INVALID);
    TEST_CHECK(calls[0] == '\0');
    teardown(nes_invalid, true);

    // Auto-detection must not strip the entire file either.
    setup(512, NULL);
    TEST_CHECK(cart_load_emulator(&menu, CART_LOAD_EMU_TYPE_SNES, NULL) == CART_LOAD_ERR_EMU_FILE_OFFSET_INVALID);
    TEST_CHECK(calls[0] == '\0');
    teardown(NULL, true);
}
static void test_truncated_offsets (void) {
    // A complete 255-character numeric value is legal; a longer one must
    // not be silently accepted as zero or as an otherwise aligned prefix.
    char zeroes[256];
    memset(zeroes, '0', sizeof(zeroes) - 1);
    zeroes[sizeof(zeroes) - 1] = '\0';
    char config[400];
    snprintf(config, sizeof(config), "[snes]\nfile_offset = %s\n", zeroes);
    expect_load(1536, config, CART_LOAD_EMU_TYPE_SNES, 0);
    const char *suffixes[] = {"512", "junk"};
    const char *quotes[] = {"", "\"", "'"};
    for (size_t q = 0; q < sizeof(quotes) / sizeof(quotes[0]); q++) {
        for (size_t s = 0; s < sizeof(suffixes) / sizeof(suffixes[0]); s++) {
            snprintf(config, sizeof(config), "[snes]\nfile_offset = %s%s%s%s\n",
                     quotes[q], zeroes, suffixes[s], quotes[q]);
            setup(1536, config);
            TEST_CHECK(cart_load_emulator(&menu, CART_LOAD_EMU_TYPE_SNES, NULL) == CART_LOAD_ERR_EMU_FILE_OFFSET_INVALID);
            TEST_CHECK(calls[0] == '\0');
            teardown(config, true);
        }
    }

    // An escaped quote beyond the storage cap must also mark the value truncated.
    snprintf(config, sizeof(config), "[snes]\nfile_offset = \"%s\\\"\"\n", zeroes);
    setup(1536, config);
    TEST_CHECK(cart_load_emulator(&menu, CART_LOAD_EMU_TYPE_SNES, NULL) == CART_LOAD_ERR_EMU_FILE_OFFSET_INVALID);
    TEST_CHECK(calls[0] == '\0');
    teardown(config, true);

    // A later, complete override clears the previous truncation status.
    snprintf(config, sizeof(config), "[snes]\nfile_offset = %s512\nfile_offset = auto\n", zeroes);
    expect_load(1536, config, CART_LOAD_EMU_TYPE_SNES, 512);

    // The checked getter also works for programmatic assignment and deletion.
    ini_t *ini = ini_create();
    TEST_ASSERT(ini != NULL);
    bool truncated = false;
    char oversized[260];
    snprintf(oversized, sizeof(oversized), "%s123", zeroes);
    ini_set_string(ini, "snes", "file_offset", oversized);
    TEST_CHECK(ini_get_string_checked(ini, "snes", "file_offset", NULL, &truncated) != NULL);
    TEST_CHECK(truncated);
    ini_set_string(ini, "snes", "file_offset", "auto");
    TEST_CHECK(strcmp(ini_get_string_checked(ini, "snes", "file_offset", "", &truncated), "auto") == 0);
    TEST_CHECK(!truncated);
    ini_delete_key(ini, "snes", "file_offset");
    TEST_CHECK(ini_get_string_checked(ini, "snes", "file_offset", NULL, &truncated) == NULL);
    TEST_CHECK(!truncated);
    ini_free(ini);
}

static void test_bad_files_and_backend_error (void) {
    setup(0, NULL);
    TEST_CHECK(cart_load_emulator(&menu, CART_LOAD_EMU_TYPE_SNES, NULL) == CART_LOAD_ERR_EMU_ROM_LOAD_FAIL);
    TEST_CHECK(calls[0] == '\0');
    teardown(NULL, true);

    setup(1024, NULL);
    fixture_remove("/game.smc");
    TEST_CHECK(cart_load_emulator(&menu, CART_LOAD_EMU_TYPE_SNES, NULL) == CART_LOAD_ERR_EMU_ROM_LOAD_FAIL);
    TEST_CHECK(calls[0] == '\0');
    teardown(NULL, false);

    setup(1024, "[nes]\nfile_offset = 512\n");
    file_result = FLASHCART_ERR_ARGS;
    TEST_CHECK(cart_load_emulator(&menu, CART_LOAD_EMU_TYPE_NES, NULL) == CART_LOAD_ERR_EMU_ROM_LOAD_FAIL);
    TEST_CHECK(strcmp(calls, "RF") == 0);
    TEST_CHECK(menu.flashcart_err == FLASHCART_ERR_ARGS);
    teardown("[nes]\nfile_offset = 512\n", true);
}

TEST_LIST = {
    {"default and automatic file offsets", test_defaults},
    {"explicit offsets and existing overrides", test_overrides},
    {"invalid offsets prevent loading", test_invalid_offsets},
    {"truncated INI offsets prevent loading", test_truncated_offsets},
    {"missing files and backend errors stop loading", test_bad_files_and_backend_error},
    {NULL, NULL},
};
