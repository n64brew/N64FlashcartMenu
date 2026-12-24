#include <acutest.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../../src/flashcart/sc64/sc64.c"
#pragma GCC diagnostic pop

static struct {
    sc64_error_t version_result;
    uint16_t major, minor;
    uint32_t revision;
    sc64_error_t config_result;
    sc64_error_t set_result;
    sc64_error_t writeback_pending_result;
    sc64_error_t writeback_enable_result;
    sc64_error_t flash_result;
    sc64_error_t mapping_result;
    bool pending[4];
    unsigned pending_index;
    unsigned pending_reads, unlocks, locks, config_sets, mapping_calls;
    sc64_cfg_id_t set_ids[64];
    uint32_t set_values[64];
    uint32_t config_value;
    sc64_disk_mapping_t mapping;
    uint32_t diagnostic;
    sc64_error_t diagnostic_result;
    FRESULT open_result, read_result, close_result, seek_result;
    FSIZE_t file_size, file_position;
    unsigned opens, reads, closes, progress_calls;
    const char *opened_path;
    uint32_t rom_reads, rom_writes;
    bool rom_read_ok, rom_write_ok;
    bool sector_failure;
    uint32_t sector_calls;
    void *last_address;
    uint32_t last_data_size;
} mock;

char *strip_fs_prefix (char *path) {
    const char *prefix = ":/";
    char *found = strstr(path, prefix);
    return found ? found + 1 : path;
}

void fatfs_fix_file_size (FIL *file) {
    (void)file;
}

bool fatfs_get_file_sectors (char *path, uint32_t *address, address_type_t type, uint32_t max_sectors) {
    (void)path;
    (void)type;
    mock.sector_calls++;
    if (!mock.sector_failure) {
        for (uint32_t i = 0; i < (max_sectors < 4 ? max_sectors : 4); i++) {
            io_write((uint32_t)(address + i), 0x80000 + i);
        }
    }
    return mock.sector_failure;
}

bool flashcart_read_rom_bytes (uint32_t base, uint32_t capacity, uint32_t offset, void *data, uint32_t size) {
    (void)base; (void)capacity; (void)data;
    mock.rom_reads++;
    return mock.rom_read_ok && offset <= capacity && size <= capacity - offset;
}

bool flashcart_overwrite_rom_bytes (uint32_t base, uint32_t capacity, uint32_t offset, const void *data, uint32_t size) {
    (void)base; (void)capacity; (void)data;
    mock.rom_writes++;
    return mock.rom_write_ok && offset <= capacity && size <= capacity - offset;
}

void pi_dma_write_data (void *source, void *destination, size_t length) {
    (void)source;
    mock.last_address = destination;
    mock.last_data_size = (uint32_t)length;
}

void io_write (pi_addr_t address, uint32_t value) {
    (void)address; (void)value;
}

FRESULT f_open (FIL *file, const char *path, uint8_t mode) {
    (void)mode;
    mock.opens++;
    mock.opened_path = path;
    memset(file, 0, sizeof(*file));
    file->obj.objsize = mock.file_size;
    return mock.open_result;
}

FRESULT f_read (FIL *file, void *buffer, UINT bytes, UINT *read) {
    (void)buffer;
    mock.reads++;
    mock.last_address = (void *)buffer;
    mock.last_data_size = bytes;
    UINT amount = mock.read_result == FR_OK && bytes <= mock.file_size - file->fptr
        ? bytes : (UINT)(mock.file_size - file->fptr);
    file->fptr += amount;
    mock.file_position = file->fptr;
    *read = amount;
    return mock.read_result;
}

FRESULT f_lseek (FIL *file, FSIZE_t offset) {
    if (mock.seek_result != FR_OK) return mock.seek_result;
    file->fptr = offset;
    return FR_OK;
}

FRESULT f_close (FIL *file) {
    (void)file;
    mock.closes++;
    return mock.close_result;
}

sc64_error_t sc64_ll_get_version (uint16_t *major, uint16_t *minor, uint32_t *revision) {
    *major = mock.major;
    *minor = mock.minor;
    *revision = mock.revision;
    return mock.version_result;
}

sc64_error_t sc64_ll_writeback_pending (bool *pending) {
    *pending = mock.pending[mock.pending_index];
    if (mock.pending_index < 3) mock.pending_index++;
    mock.pending_reads++;
    return mock.writeback_pending_result;
}

void sc64_ll_lock (void) {
    mock.locks++;
}

void sc64_ll_unlock (void) {
    mock.unlocks++;
}

sc64_error_t sc64_ll_get_config (sc64_cfg_id_t id, uint32_t *value) {
    (void)id;
    *value = mock.config_value;
    return mock.config_result;
}

sc64_error_t sc64_ll_set_config (sc64_cfg_id_t id, uint32_t value) {
    if (mock.config_sets < 64) {
        mock.set_ids[mock.config_sets] = id;
        mock.set_values[mock.config_sets] = value;
    }
    mock.config_sets++;
    return mock.set_result;
}

sc64_error_t sc64_ll_writeback_enable (void *address) {
    mock.last_address = address;
    return mock.writeback_enable_result;
}

sc64_error_t sc64_ll_flash_get_erase_block_size (size_t *size) {
    *size = KiB(128);
    return mock.flash_result;
}

sc64_error_t sc64_ll_flash_erase_block (void *address) {
    mock.last_address = address;
    return mock.flash_result;
}

sc64_error_t sc64_ll_flash_wait_busy (void) {
    return mock.flash_result;
}

sc64_error_t sc64_ll_set_disk_mapping (sc64_disk_mapping_t *mapping) {
    mock.mapping = *mapping;
    mock.mapping_calls++;
    return mock.mapping_result;
}

sc64_error_t sc64_ll_get_diagnostic (sc64_diagnostic_id_t id, uint32_t *value) {
    (void)id;
    *value = mock.diagnostic;
    return mock.diagnostic_result;
}

static void reset (void) {
    memset(&mock, 0, sizeof(mock));
    mock.major = SUPPORTED_MAJOR_VERSION;
    mock.minor = SUPPORTED_MINOR_VERSION;
    mock.revision = SUPPORTED_REVISION;
    mock.rom_read_ok = mock.rom_write_ok = true;
}

static flashcart_t *adapter (void) {
    return sc64_get_flashcart();
}

static void progress (float value) {
    (void)value;
    mock.progress_calls++;
}

static void test_identity_version_and_features (void) {
    reset();
    TEST_CHECK(strcmp(adapter()->get_name(), "SummerCart64") == 0);
    flashcart_firmware_version_t version = adapter()->get_firmware_version();
    TEST_CHECK(version.major == 2 && version.minor == 18 && version.revision == 0);
    const flashcart_features_t supported[] = {
        FLASHCART_FEATURE_64DD, FLASHCART_FEATURE_RTC, FLASHCART_FEATURE_USB,
        FLASHCART_FEATURE_AUTO_CIC, FLASHCART_FEATURE_AUTO_REGION,
        FLASHCART_FEATURE_DIAGNOSTIC_DATA, FLASHCART_FEATURE_SAVE_WRITEBACK,
        FLASHCART_FEATURE_ROM_REBOOT_FAST,
    };
    for (size_t i = 0; i < sizeof(supported) / sizeof(supported[0]); i++) {
        TEST_CHECK(adapter()->has_feature(supported[i]));
    }
    TEST_CHECK(!adapter()->has_feature(FLASHCART_FEATURE_BIOS_UPDATE_FROM_MENU));
}

static void test_initialization_and_cleanup (void) {
    reset();
    mock.pending[0] = true;
    mock.pending[1] = false;
    TEST_CHECK(adapter()->init() == FLASHCART_OK);
    TEST_CHECK(mock.unlocks == 1 && mock.pending_reads == 2 && mock.config_sets == 14);
    TEST_CHECK(mock.set_ids[0] == CFG_ID_BOOTLOADER_SWITCH && mock.set_values[0] == false);
    TEST_CHECK(mock.set_ids[6] == CFG_ID_SAVE_TYPE && mock.set_values[6] == SAVE_TYPE_NONE);
    TEST_CHECK(adapter()->deinit() == FLASHCART_OK && mock.locks == 1);

    reset();
    mock.minor = SUPPORTED_MINOR_VERSION;
    mock.revision = SUPPORTED_REVISION > 0 ? SUPPORTED_REVISION - 1 : 0;
    TEST_CHECK(adapter()->init() == (SUPPORTED_REVISION > 0 ? FLASHCART_ERR_OUTDATED : FLASHCART_OK));
    reset();
    mock.minor = SUPPORTED_MINOR_VERSION - 1;
    TEST_CHECK(adapter()->init() == FLASHCART_ERR_OUTDATED && mock.config_sets == 0);
    reset();
    mock.major = SUPPORTED_MAJOR_VERSION - 1;
    mock.minor = UINT16_MAX;
    TEST_CHECK(adapter()->init() == FLASHCART_ERR_OUTDATED && mock.config_sets == 0);
    reset();
    mock.minor = SUPPORTED_MINOR_VERSION;
    mock.revision = SUPPORTED_REVISION;
    TEST_CHECK(adapter()->init() == FLASHCART_OK);
    reset();
    mock.major = SUPPORTED_MAJOR_VERSION + 2;
    mock.minor = 0;
    mock.revision = 0;
    TEST_CHECK(adapter()->init() == FLASHCART_OK);
    reset();
    mock.version_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->init() == FLASHCART_ERR_OUTDATED);
    reset();
    mock.pending[0] = true;
    mock.writeback_pending_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->init() == FLASHCART_ERR_INT);
    reset();
    mock.set_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->init() == FLASHCART_ERR_INT && mock.config_sets == 1);
}

static void test_64dd_bad_sectors_and_mapping (void) {
    reset();
    flashcart_disk_parameters_t parameters = {.disk_type = 0};
    parameters.bad_system_area_lbas[0] = true;
    parameters.defect_tracks[0][0] = 0;
    TEST_CHECK(adapter()->load_64dd_disk("sd:/disk.ndd", &parameters) == FLASHCART_OK);
    TEST_CHECK(mock.mapping.count == 1 && mock.mapping_calls == 1);

    for (uint8_t disk_type = 0; disk_type < DISK_TYPES; disk_type++) {
        reset();
        parameters.disk_type = disk_type;
        memset(parameters.bad_system_area_lbas, 0, sizeof(parameters.bad_system_area_lbas));
        memset(parameters.defect_tracks, 0, sizeof(parameters.defect_tracks));
        TEST_CHECK(adapter()->load_64dd_disk("sd:/disk.ndd", &parameters) == FLASHCART_OK);
    }
}

static void test_rom_load_paths (void) {
    reset();
    mock.file_size = 64 * 1024;
    TEST_CHECK(adapter()->load_rom("sd:/game.z64", progress) == FLASHCART_OK);
    TEST_CHECK(mock.opens == 1 && mock.closes == 1 && mock.reads == 1 && mock.progress_calls == 1);
    TEST_CHECK(strcmp(mock.opened_path, "/game.z64") == 0);

    reset();
    mock.file_size = MiB(78) + 1;
    TEST_CHECK(adapter()->load_rom("sd:/too-big.z64", NULL) == FLASHCART_ERR_LOAD && mock.reads == 0);

    reset();
    mock.file_size = MiB(64) + 1;
    TEST_CHECK(adapter()->load_rom("sd:/extended.z64", NULL) == FLASHCART_OK);
    TEST_CHECK(mock.config_sets >= 2);
    TEST_CHECK(mock.set_ids[0] == CFG_ID_ROM_SHADOW_ENABLE && mock.set_values[0]);
    TEST_CHECK(mock.set_ids[1] == CFG_ID_ROM_EXTENDED_ENABLE && mock.set_values[1]);

    reset();
    mock.file_size = 64 * 1024;
    mock.open_result = FR_NO_FILE;
    TEST_CHECK(adapter()->load_rom("sd:/missing.z64", NULL) == FLASHCART_ERR_LOAD);
    reset();
    mock.file_size = 64 * 1024;
    mock.read_result = FR_DISK_ERR;
    TEST_CHECK(adapter()->load_rom("sd:/bad.z64", NULL) == FLASHCART_ERR_LOAD);
    reset();
    mock.file_size = 64 * 1024;
    mock.close_result = FR_DISK_ERR;
    TEST_CHECK(adapter()->load_rom("sd:/close-fails.z64", NULL) == FLASHCART_ERR_LOAD);
    reset();
    mock.file_size = MiB(64) + 1;
    mock.flash_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->load_rom("sd:/flash-fails.z64", NULL) == FLASHCART_ERR_INT);
}

static void test_rom_memory_and_file_loading (void) {
    reset();
    uint8_t buffer[32] = {0};
    TEST_CHECK(adapter()->read_rom(1, buffer, sizeof(buffer)) == FLASHCART_OK && mock.rom_reads == 1);
    TEST_CHECK(adapter()->overwrite_rom(2, buffer, sizeof(buffer)) == FLASHCART_OK && mock.rom_writes == 1);
    mock.rom_read_ok = mock.rom_write_ok = false;
    TEST_CHECK(adapter()->read_rom(0, buffer, 1) == FLASHCART_ERR_ARGS);
    TEST_CHECK(adapter()->overwrite_rom(0, buffer, 1) == FLASHCART_ERR_ARGS);

    reset();
    mock.file_size = KiB(8);
    TEST_CHECK(adapter()->load_file("sd:/emulator.bin", MiB(2), KiB(4)) == FLASHCART_OK);
    TEST_CHECK(mock.file_position == mock.file_size);
    reset();
    mock.file_size = MiB(65);
    TEST_CHECK(adapter()->load_file("sd:/too-big.bin", 0, 0) == FLASHCART_ERR_ARGS);
}

static void test_save_types_and_writeback (void) {
    const struct {
        flashcart_save_type_t input;
        sc64_save_type_t output;
    } cases[] = {
        {FLASHCART_SAVE_TYPE_NONE, SAVE_TYPE_NONE},
        {FLASHCART_SAVE_TYPE_EEPROM_4KBIT, SAVE_TYPE_EEPROM_4KBIT},
        {FLASHCART_SAVE_TYPE_EEPROM_16KBIT, SAVE_TYPE_EEPROM_16KBIT},
        {FLASHCART_SAVE_TYPE_SRAM_256KBIT, SAVE_TYPE_SRAM_256KBIT},
        {FLASHCART_SAVE_TYPE_SRAM_BANKED, SAVE_TYPE_SRAM_BANKED},
        {FLASHCART_SAVE_TYPE_SRAM_1MBIT, SAVE_TYPE_SRAM_1MBIT},
        {FLASHCART_SAVE_TYPE_FLASHRAM_1MBIT, SAVE_TYPE_FLASHRAM_1MBIT},
        {FLASHCART_SAVE_TYPE_FLASHRAM_PKST2, SAVE_TYPE_FLASHRAM_1MBIT},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        reset();
        TEST_CHECK(adapter()->set_save_type(cases[i].input) == FLASHCART_OK);
        TEST_CHECK(mock.set_ids[0] == CFG_ID_SAVE_TYPE && mock.set_values[0] == cases[i].output);
    }
    TEST_CHECK(adapter()->set_save_type((flashcart_save_type_t)99) == FLASHCART_ERR_ARGS);

    reset();
    TEST_CHECK(adapter()->set_save_writeback("sd:/saves/game.sav") == FLASHCART_OK);
    TEST_CHECK(mock.sector_calls == 1 && mock.last_data_size == 1024);
    reset();
    mock.sector_failure = true;
    TEST_CHECK(adapter()->set_save_writeback("sd:/saves/missing.sav") == FLASHCART_ERR_LOAD);
    reset();
    mock.writeback_enable_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->set_save_writeback("sd:/saves/game.sav") == FLASHCART_ERR_INT);

    const sc64_save_type_t load_types[] = {
        SAVE_TYPE_EEPROM_4KBIT, SAVE_TYPE_EEPROM_16KBIT,
        SAVE_TYPE_SRAM_256KBIT, SAVE_TYPE_SRAM_BANKED,
        SAVE_TYPE_SRAM_1MBIT, SAVE_TYPE_FLASHRAM_1MBIT,
    };
    for (size_t i = 0; i < sizeof(load_types) / sizeof(load_types[0]); i++) {
        reset();
        mock.config_value = load_types[i];
        mock.file_size = 512;
        TEST_CHECK(adapter()->load_save("sd:/saves/game.sav") == FLASHCART_OK);
    }
    reset();
    mock.config_value = SAVE_TYPE_NONE;
    TEST_CHECK(adapter()->load_save("sd:/saves/game.sav") == FLASHCART_ERR_ARGS);
}

static void test_64dd_ipl_and_disk_mapping (void) {
    reset();
    mock.file_size = MiB(4);
    TEST_CHECK(adapter()->load_64dd_ipl("sd:/menu/64ddipl/NDDJ2.n64", progress) == FLASHCART_OK);
    TEST_CHECK(mock.reads == 32 && mock.progress_calls == 32 && mock.closes == 1);

    reset();
    mock.file_size = MiB(4) + 1;
    TEST_CHECK(adapter()->load_64dd_ipl("sd:/bad.n64", NULL) == FLASHCART_ERR_LOAD);

    reset();
    flashcart_disk_parameters_t parameters = {.disk_type = 0};
    TEST_CHECK(adapter()->load_64dd_disk("sd:/disk.ndd", &parameters) == FLASHCART_OK);
    TEST_CHECK(mock.mapping.count == 1 && mock.mapping_calls == 1);
    TEST_CHECK(mock.set_ids[0] == CFG_ID_DD_MODE && mock.set_values[0] == DD_MODE_FULL);
    TEST_CHECK(mock.set_ids[4] == CFG_ID_BUTTON_MODE && mock.set_values[4] == BUTTON_MODE_NONE);

    reset();
    char *swaps[] = {"sd:/disk-2.ndd", "sd:/disk-3.ndd", "sd:/disk-4.ndd", NULL};
    TEST_CHECK(adapter()->load_64dd_disks("sd:/disk.ndd", &parameters, swaps, 4) == FLASHCART_OK);
    TEST_CHECK(mock.mapping.count == 4 && mock.set_values[5] == BUTTON_MODE_DD_DISK_SWAP);

    reset();
    mock.sector_failure = true;
    TEST_CHECK(adapter()->load_64dd_disk("sd:/missing.ndd", &parameters) == FLASHCART_ERR_LOAD);
    TEST_CHECK(mock.mapping_calls == 0);
    reset();
    mock.mapping_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->load_64dd_disk("sd:/disk.ndd", &parameters) == FLASHCART_ERR_INT);
    reset();
    mock.set_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->load_64dd_disk("sd:/disk.ndd", &parameters) == FLASHCART_ERR_INT);
}

static void test_diagnostics_and_boot_mode (void) {
    reset();
    mock.config_value = 1;
    bool pressed = false;
    TEST_CHECK(adapter()->get_button_state(&pressed) == FLASHCART_OK && pressed);
    mock.diagnostic = ((uint32_t)3300 << 16) | 235u;
    uint16_t voltage = 0;
    int16_t temperature = 0;
    TEST_CHECK(adapter()->get_input_voltage(&voltage) == FLASHCART_OK && voltage == 3300);
    TEST_CHECK(adapter()->get_temperature(&temperature) == FLASHCART_OK && temperature == 235);
    TEST_CHECK(adapter()->get_battery_voltage == NULL && adapter()->get_diagnostics == NULL);
    mock.config_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->get_button_state(&pressed) == FLASHCART_ERR_INT);
    mock.diagnostic_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->get_input_voltage(&voltage) == FLASHCART_ERR_INT);
    TEST_CHECK(adapter()->get_temperature(&temperature) == FLASHCART_ERR_INT);

    reset();
    TEST_CHECK(adapter()->set_next_boot_mode(FLASHCART_REBOOT_MODE_ROM) == FLASHCART_OK);
    TEST_CHECK(mock.set_ids[0] == CFG_ID_BOOT_MODE && mock.set_values[0] == BOOT_MODE_ROM);
    mock.set_result = SC64_ERROR_TIMEOUT;
    TEST_CHECK(adapter()->set_next_boot_mode(FLASHCART_REBOOT_MODE_MENU) == FLASHCART_ERR_INT);
}

TEST_LIST = {
    {"identity version and features", test_identity_version_and_features},
    {"initialization and cleanup", test_initialization_and_cleanup},
    {"ROM load paths", test_rom_load_paths},
    {"ROM memory and auxiliary loading", test_rom_memory_and_file_loading},
    {"save types and writeback", test_save_types_and_writeback},
    {"64DD IPL and disk mapping", test_64dd_ipl_and_disk_mapping},
    {"64DD bad-sector and all disk mappings", test_64dd_bad_sectors_and_mapping},
    {"diagnostics and boot mode", test_diagnostics_and_boot_mode},
    {NULL, NULL},
};
