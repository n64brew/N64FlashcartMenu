#include <acutest.h>
#include <stdint.h>
#include <string.h>

#include "../../src/flashcart/sc64/sc64_ll.c"

enum {
    REG_SR_CMD = 0x1FFF0000,
    REG_DATA0 = 0x1FFF0004,
    REG_DATA1 = 0x1FFF0008,
    REG_IDENTIFIER = 0x1FFF000C,
    REG_KEY = 0x1FFF0010,
};

static struct {
    uint32_t writes[32][2];
    unsigned write_count;
    uint32_t command;
    uint32_t response[2];
    uint32_t status;
    uint32_t dma_source[8];
    size_t dma_length;
} mock;

void io_write (pi_addr_t address, uint32_t value) {
    if (mock.write_count < 32) {
        mock.writes[mock.write_count][0] = address;
        mock.writes[mock.write_count][1] = value;
    }
    mock.write_count++;
    if (address == REG_SR_CMD) mock.command = value;
}

uint32_t io_read (pi_addr_t address) {
    if (address == REG_SR_CMD) return mock.status;
    if (address == REG_DATA0) return mock.response[0];
    if (address == REG_DATA1) return mock.response[1];
    return 0;
}

void pi_dma_write_data (void *source, void *destination, size_t length) {
    (void)destination;
    memcpy(mock.dma_source, source, length);
    mock.dma_length = length;
}

void dma_wait (void) {}
void data_cache_hit_writeback_invalidate (volatile void *ram, unsigned long length) { (void)ram; (void)length; }
void data_cache_hit_writeback (const volatile void *ram, unsigned long length) { (void)ram; (void)length; }

static void reset (void) {
    memset(&mock, 0, sizeof(mock));
}

static uint32_t last_value (uint32_t address) {
    for (int i = (int)mock.write_count - 1; i >= 0; i--) {
        if (mock.writes[i][0] == address) return mock.writes[i][1];
    }
    TEST_CHECK(false);
    return 0;
}

static void test_version_and_config_commands (void) {
    reset();
    uint16_t major = 0, minor = 0;
    uint32_t revision = 0;
    mock.response[0] = 2u << 16 | 18u;
    mock.response[1] = 7;
    TEST_CHECK(sc64_ll_get_version(&major, &minor, &revision) == SC64_OK);
    TEST_CHECK(major == 2 && minor == 18 && revision == 7);
    TEST_CHECK(mock.command == 'V' && last_value(REG_DATA0) == 0);

    reset();
    uint32_t value = 0;
    mock.response[1] = 0x12345678;
    TEST_CHECK(sc64_ll_get_config(CFG_ID_TV_TYPE, &value) == SC64_OK && value == 0x12345678);
    TEST_CHECK(mock.command == 'c' && last_value(REG_DATA0) == CFG_ID_TV_TYPE);

    reset();
    TEST_CHECK(sc64_ll_set_config(CFG_ID_ROM_WRITE_ENABLE, true) == SC64_OK);
    TEST_CHECK(mock.command == 'C' && last_value(REG_DATA0) == CFG_ID_ROM_WRITE_ENABLE &&
               last_value(REG_DATA1) == true);
}

static void test_error_status_and_lock (void) {
    reset();
    mock.status = SC64_SR_CMD_ERROR;
    mock.response[0] = SC64_ERROR_TIMEOUT;
    uint32_t value = 0;
    TEST_CHECK(sc64_ll_get_config(CFG_ID_TV_TYPE, &value) == SC64_ERROR_TIMEOUT);

    reset();
    sc64_ll_unlock();
    TEST_CHECK(mock.write_count == 3);
    TEST_CHECK(mock.writes[0][0] == REG_KEY && mock.writes[0][1] == 0);
    TEST_CHECK(mock.writes[1][1] == 0x5F554E4C && mock.writes[2][1] == 0x4F434B5F);

    reset();
    sc64_ll_lock();
    TEST_CHECK(last_value(REG_KEY) == SC64_KEY_LOCK);
}

static void test_disk_mapping_bounds_and_payload (void) {
    sc64_disk_mapping_t mapping = {0};
    TEST_CHECK(sc64_ll_set_disk_mapping(&mapping) == SC64_ERROR_BAD_ARGUMENT);
    mapping.count = SC64_DISK_MAPPING_MAX_DISKS + 1;
    TEST_CHECK(sc64_ll_set_disk_mapping(&mapping) == SC64_ERROR_BAD_ARGUMENT);

    reset();
    mapping.count = 2;
    mapping.disks[0].thb_table = 0x1000;
    mapping.disks[0].sector_table = 0x2000;
    mapping.disks[1].thb_table = 0x3000;
    mapping.disks[1].sector_table = 0x4000;
    TEST_CHECK(sc64_ll_set_disk_mapping(&mapping) == SC64_OK);
    TEST_CHECK(mock.command == 'D' && mock.dma_length == 16);
    TEST_CHECK(mock.dma_source[0] == 0x1000 && mock.dma_source[1] == 0x2000);
    TEST_CHECK(mock.dma_source[2] == 0x3000 && mock.dma_source[3] == 0x4000);
    TEST_CHECK(last_value(REG_DATA1) == 16);
}

static void test_remaining_commands (void) {
    reset();
    bool pending = false;
    mock.response[0] = 1;
    TEST_CHECK(sc64_ll_writeback_pending(&pending) == SC64_OK && pending);
    TEST_CHECK(mock.command == 'w');

    reset();
    TEST_CHECK(sc64_ll_writeback_enable((void *)0x1234) == SC64_OK);
    TEST_CHECK(mock.command == 'W' && last_value(REG_DATA0) == 0x1234);

    reset();
    TEST_CHECK(sc64_ll_flash_wait_busy() == SC64_OK && mock.command == 'p');
    TEST_CHECK(last_value(REG_DATA0) == true);

    reset();
    mock.response[0] = 128 * 1024;
    size_t block = 0;
    TEST_CHECK(sc64_ll_flash_get_erase_block_size(&block) == SC64_OK && block == 128 * 1024);

    reset();
    TEST_CHECK(sc64_ll_flash_erase_block((void *)0x14000000) == SC64_OK);
    TEST_CHECK(mock.command == 'P' && last_value(REG_DATA0) == 0x14000000);

    reset();
    mock.response[1] = 0x0149021F;
    uint32_t diagnostic = 0;
    TEST_CHECK(sc64_ll_get_diagnostic(DIAGNOSTIC_ID_VOLTAGE_TEMPERATURE, &diagnostic) == SC64_OK);
    TEST_CHECK(diagnostic == 0x0149021F && mock.command == '%');
}

TEST_LIST = {
    {"version and configuration commands", test_version_and_config_commands},
    {"error status and lock", test_error_status_and_lock},
    {"disk mapping bounds and payload", test_disk_mapping_bounds_and_payload},
    {"writeback flash and diagnostic commands", test_remaining_commands},
    {NULL, NULL},
};
