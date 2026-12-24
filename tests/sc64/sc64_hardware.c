#include <inttypes.h>
#include <libcart/cart.h>
#include <libdragon.h>
#include <stdio.h>
#include <string.h>

#include <fatfs/ff.h>

#include "flashcart/sc64/sc64.h"
#include "flashcart/sc64/sc64_ll.h"

#ifndef SC64_TEST_BUILD_ID
#error Build this ROM with tests/sc64/Makefile.hardware
#endif

#define SC64_TEST_LOAD_PATH "/sc64-test/load.z64"
#define SC64_TEST_V64_PATH "/sc64-test/load.v64"
#define SC64_TEST_AUX_PATH "/sc64-test/load-offset.bin"
#define SC64_TEST_SAVE_PATH "/sc64-test/save.srm"
#define SC64_TEST_DD_IPL_PATH "/sc64-test/NDDJ2.n64"
#define SC64_TEST_DD_DISK_PATH "/sc64-test/test.ndd"

static void terminal (void) __attribute__((noreturn));

static void terminal (void) {
    printf("\nTest halted. Power cycle before host SD access.\n");
    uint32_t last_report = TICKS_READ();
    for (;;) {
        console_render();
        if (TICKS_READ() - last_report >= TICKS_FROM_MS(1000)) {
            debugf("[SC64 TEST] terminal; attach debug capture and inspect on-screen summary\n");
            last_report = TICKS_READ();
        }
    }
}

static void fail (const char *message) {
    printf("FAILED: %s\n", message);
    terminal();
}

static void print_identity (flashcart_t *adapter) {
    flashcart_firmware_version_t version = adapter->get_firmware_version();
    printf("SummerCart64 hardware test\nBuild: %s\n", SC64_TEST_BUILD_ID);
    printf("Firmware: %u.%u.%lu\n", version.major, version.minor, (unsigned long)version.revision);
    printf("Name: %s\n", adapter->get_name());
}

static void check_diagnostics (flashcart_t *adapter) {
    uint16_t voltage = 0;
    int16_t temperature = 0;
    bool pressed = false;
    if (adapter->get_button_state(&pressed) != FLASHCART_OK ||
        adapter->get_input_voltage(&voltage) != FLASHCART_OK ||
        adapter->get_temperature(&temperature) != FLASHCART_OK) {
        fail("diagnostic callbacks");
    }
    printf("Button: %s; %u mV; %s%d.%d C\n",
           pressed ? "Pressed" : "Released",
           voltage,
           temperature < 0 ? "-" : "",
           (temperature < 0 ? -temperature : temperature) / 10,
           (temperature < 0 ? -temperature : temperature) % 10);
}

#ifdef SC64_TEST_LOAD
static bool fixture_size (const char *path, uint32_t *size) {
    FIL file;
    if (f_open(&file, path, FA_READ) != FR_OK) return false;
    *size = (uint32_t)f_size(&file);
    return f_close(&file) == FR_OK;
}

static void compare_fixture (const char *path, uint32_t rom_offset, uint32_t file_offset, bool byteswap) {
    FIL file;
    if (f_open(&file, path, FA_READ) != FR_OK || f_lseek(&file, file_offset) != FR_OK) {
        fail("comparison open");
    }
    uint8_t source[4096] __attribute__((aligned(8)));
    uint8_t cart[4096] __attribute__((aligned(8)));
    uint32_t offset = 0;
    uint32_t remaining = (uint32_t)f_size(&file) - file_offset;
    while (remaining) {
        UINT length = remaining > sizeof(source) ? sizeof(source) : remaining;
        UINT read = 0;
        if (f_read(&file, source, length, &read) != FR_OK || read != length) {
            fail("comparison read");
        }
        if (byteswap) {
            for (UINT i = 0; i + 1 < length; i += 2) {
                uint8_t byte = source[i];
                source[i] = source[i + 1];
                source[i + 1] = byte;
            }
        }
        flashcart_t *adapter = sc64_get_flashcart();
        if (adapter->read_rom(rom_offset + offset, cart, length) != FLASHCART_OK ||
            memcmp(source, cart, length) != 0) {
            printf("Mismatch at ROM +%08" PRIX32 "\n", rom_offset + offset);
            fail("ROM comparison");
        }
        offset += length;
        remaining -= length;
    }
    if (f_close(&file) != FR_OK) fail("comparison close");
}

static void load_tests (flashcart_t *adapter) {
    if (!debug_init_sdfs("sd:/", 4)) fail("SD mount");
    float progress = 0;
    if (adapter->load_rom("sd:/sc64-test/load.z64", NULL) != FLASHCART_OK) {
        fail("z64 load");
    }
    compare_fixture("/sc64-test/load.z64", 0, 0, false);
    uint8_t original[16] __attribute__((aligned(8)));
    uint8_t replacement[sizeof(original)] __attribute__((aligned(8)));
    uint8_t verification[sizeof(original)] __attribute__((aligned(8)));
    if (adapter->read_rom(0, original, sizeof(original)) != FLASHCART_OK) fail("ROM read");
    for (size_t i = 0; i < sizeof(original); i++) replacement[i] = original[i] ^ 0xFFu;
    if (adapter->overwrite_rom(0, replacement, sizeof(replacement)) != FLASHCART_OK ||
        adapter->read_rom(0, verification, sizeof(verification)) != FLASHCART_OK ||
        memcmp(replacement, verification, sizeof(replacement)) != 0 ||
        adapter->overwrite_rom(0, original, sizeof(original)) != FLASHCART_OK) {
        fail("ROM patch read/write");
    }
    uint32_t rom_size;
    uint32_t auxiliary_size;
    if (!fixture_size(SC64_TEST_LOAD_PATH, &rom_size) ||
        !fixture_size(SC64_TEST_AUX_PATH, &auxiliary_size) ||
        adapter->load_file("sd:/sc64-test/load-offset.bin", rom_size, 512) != FLASHCART_OK) {
        fail("auxiliary load");
    }
    compare_fixture("/sc64-test/load-offset.bin", rom_size, 512, false);
    cart_card_byteswap = true;
    flashcart_err_t error = adapter->load_rom("sd:/sc64-test/load.v64", NULL);
    cart_card_byteswap = false;
    if (error != FLASHCART_OK) fail("v64 load");
    compare_fixture("/sc64-test/load.v64", 0, 0, true);
    if (adapter->set_save_type(FLASHCART_SAVE_TYPE_SRAM_256KBIT) != FLASHCART_OK ||
        adapter->load_save("sd:/sc64-test/save.srm") != FLASHCART_OK) {
        fail("save staging");
    }
    printf("ROM, patch, auxiliary, v64, and save PASS.\n");
    (void)progress;
    (void)auxiliary_size;
}
#endif

#ifdef SC64_TEST_DD
static void dd_tests (flashcart_t *adapter) {
    if (!debug_init_sdfs("sd:/", 4)) fail("SD mount");
    if (adapter->load_64dd_ipl(SC64_TEST_DD_IPL_PATH, NULL) != FLASHCART_OK) {
        fail("64DD IPL staging");
    }
    flashcart_disk_parameters_t parameters = {
        .development_drive = false,
        .disk_type = 0,
    };
    if (adapter->load_64dd_disk(SC64_TEST_DD_DISK_PATH, &parameters) != FLASHCART_OK) {
        fail("64DD mapping");
    }
    printf("64DD IPL and disk mapping PASS.\n");
}
#endif

int main (void) {
    console_init();
    console_set_debug(true);
    console_set_render_mode(RENDER_MANUAL);
    joypad_init();

    flashcart_t *adapter = sc64_get_flashcart();
    uint16_t major = 0, minor = 0;
    uint32_t revision = 0;
    sc64_error_t version_error = sc64_ll_get_version(&major, &minor, &revision);
    printf("SC64 version query: %d, %u.%u.%lu\n",
           (int)version_error, major, minor, (unsigned long)revision);
    console_render();
    flashcart_err_t init_error = adapter->init();
    if (init_error != FLASHCART_OK) {
        printf("FAILED: SC64 initialization (%u)\n", (unsigned)init_error);
        terminal();
    }
    bool usb_debug = debug_init_usblog();
    bool isv_debug = false;
    if (sc64_ll_set_config(CFG_ID_ISV_ADDRESS, 0x03FF0000u) == SC64_OK) {
        isv_debug = debug_init_isviewer();
    }
    printf("Debug channels: USB=%s, ISV=%s\n", usb_debug ? "yes" : "no", isv_debug ? "yes" : "no");
    print_identity(adapter);
    check_diagnostics(adapter);
#ifdef SC64_TEST_LOAD
    load_tests(adapter);
#elif defined(SC64_TEST_DD)
    dd_tests(adapter);
#else
    printf("Initialization and diagnostics PASS.\n");
#endif
    terminal();
}
