/**
 * @file ed64_v3.c
 * @brief EverDrive-64 V3 save support
 * @ingroup flashcart
 *
 * The FPGA configuration is left exactly as the official OS set it up.
 *
 * Saves live in the cart's battery-backed RAM while a game runs. The cart cannot report
 * save writes, so loading a save records it as pending and the next menu start copies it
 * to the SD card. Pending state is kept on the SD card, so this also works after power-off.
 *
 * This needs the ROM header settings of the "ed64-v3" make target. The official OS fills the
 * save RAM with 0xAA when it starts a ROM, then restores what it backed up at the last reset,
 * but only as much as the save type in the ROM header covers.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fatfs/ff.h>
#include <flashram.h>
#include <joybus.h>
#include <rdk.h>
#include <system.h>

#include "utils/fs.h"
#include "utils/utils.h"

#include "../flashcart_utils.h"
#include "ed64_pseudo_state.h"
#include "ed64_v3.h"
#include "ed64_v3_clock.h"
#include "ed64_xseries.h"

#define REG_EDID            (0x1F800014)
#define REG_KEY             (0x1F808004)
#define REG_GAM_CFG         (0x1F808018)

#define KEY_UNLOCK          (0xAA55)
#define CART_ID_V3          (0xED640008)

#define SAVE_ADDRESS        (0x08000000)
#define SAVE_BANK_STRIDE    (0x00040000)
#define SAVE_BANK_SIZE      (KiB(32))
#define SAVE_MAX_SIZE       (KiB(128))

#define EEPROM_PORT         (4)
#define EEPROM_BLOCK        (8)
#define EEPROM_ATTEMPTS     (3)

#define STATE_FILE          "sd:/menu/ed64_v3_state.ini"

#ifndef PI_DOM2_LAT // the host tests provide their own
#define PI_DOM2_LAT         ((volatile uint32_t *) (0xA4600024))
#define PI_DOM2_PWD         ((volatile uint32_t *) (0xA4600028))
#define PI_DOM2_PGS         ((volatile uint32_t *) (0xA460002C))
#define PI_DOM2_RLS         ((volatile uint32_t *) (0xA4600030))
#endif

/** @brief Save types as numbered by the cart's game configuration register. */
typedef enum {
    CART_SAVE_OFF = 0,
    CART_SAVE_EEP4K = 1,
    CART_SAVE_EEP16K = 2,
    CART_SAVE_SRM32K = 3,
    CART_SAVE_SRM96K = 4,
    CART_SAVE_FLASH = 5,
    CART_SAVE_SRM128K = 6,
} cart_save_t;

static const struct {
    cart_save_t cart;
    size_t size;
} SAVE_INFO[__FLASHCART_SAVE_TYPE_END] = {
    [FLASHCART_SAVE_TYPE_NONE] = { CART_SAVE_OFF, 0 },
    [FLASHCART_SAVE_TYPE_EEPROM_4KBIT] = { CART_SAVE_EEP4K, 512 },
    [FLASHCART_SAVE_TYPE_EEPROM_16KBIT] = { CART_SAVE_EEP16K, KiB(2) },
    [FLASHCART_SAVE_TYPE_SRAM_256KBIT] = { CART_SAVE_SRM32K, KiB(32) },
    [FLASHCART_SAVE_TYPE_SRAM_BANKED] = { CART_SAVE_SRM96K, KiB(96) },
    [FLASHCART_SAVE_TYPE_SRAM_1MBIT] = { CART_SAVE_SRM128K, KiB(128) },
    [FLASHCART_SAVE_TYPE_FLASHRAM_1MBIT] = { CART_SAVE_FLASH, KiB(128) },
    [FLASHCART_SAVE_TYPE_FLASHRAM_PKST2] = { CART_SAVE_FLASH, KiB(128) },
};

static uint8_t save_buffer[SAVE_MAX_SIZE] __attribute__((aligned(16)));
static uint8_t check_buffer[SAVE_MAX_SIZE] __attribute__((aligned(16)));

static flashcart_save_type_t current_type = FLASHCART_SAVE_TYPE_NONE;
static ed64_pseudo_writeback_t pending;
/** @brief Set once the state file has been read, so it is known if a save is pending. */
static bool pending_known = false;

void ed64_v3_reg_write (uint32_t reg, uint32_t value) {
    uint32_t data[4] __attribute__((aligned(16))) = { value };
    pi_dma_write_data(data, (void *) (reg), sizeof(uint32_t));
}

uint32_t ed64_v3_reg_read (uint32_t reg) {
    uint32_t data[4] __attribute__((aligned(16)));
    pi_dma_read_data((void *) (reg), data, sizeof(uint32_t));
    return data[0];
}

static void cart_set_save (cart_save_t save) {
    ed64_v3_reg_write(REG_KEY, KEY_UNLOCK);
    ed64_v3_reg_write(REG_GAM_CFG, save);
}

static void dom2_set (uint8_t lat, uint8_t pwd, uint8_t pgs, uint8_t rls) {
    dma_wait();
    *PI_DOM2_LAT = lat;
    *PI_DOM2_PWD = pwd;
    *PI_DOM2_PGS = pgs;
    *PI_DOM2_RLS = rls;
}

/* EEPROM contents are at the start of the shared save RAM. They are transferred there
 * directly, which does not depend on the joybus: the cart's joybus RTC shares that line, and
 * corrupts EEPROM transfers while it is enabled. */

static void eeprom_transfer (uint8_t *data, size_t size, bool write) {
    cart_set_save(CART_SAVE_SRM128K);
    dom2_set(0x05, 0x0C, 0x0D, 0x02);
    if (write) {
        pi_dma_write_data(data, (void *) (SAVE_ADDRESS), size);
    } else {
        pi_dma_read_data((void *) (SAVE_ADDRESS), data, size);
    }
}

/**
 * @brief Count EEPROM blocks that never read back as expected over the serial link.
 *
 * This is the view the game gets. The EEPROM driver of the SDK is not used because it caches
 * size and contents for the whole session, which is wrong for a second game.
 */
static int eeprom_count_bad_blocks (cart_save_t save, const uint8_t *data, size_t size, int attempts, int *retries) {
    uint16_t expected = (save == CART_SAVE_EEP16K)
        ? JOYBUS_IDENTIFIER_CART_EEPROM_16KBIT : JOYBUS_IDENTIFIER_CART_EEPROM_4KBIT;
    int bad = 0;

    *retries = 0;
    cart_set_save(save);
    for (size_t offset = 0; offset < size; offset += EEPROM_BLOCK) {
        bool match = false;
        for (int i = 0; (i < attempts) && !match; i++) {
            uint8_t id_send[1] = { 0x00 }, id[3] = { 0 };
            uint8_t send[2] = { 0x04, offset / EEPROM_BLOCK }, recv[EEPROM_BLOCK] = { 0 };
            if (i > 0) {
                (*retries)++;
                wait_ms(1);
            }
            joybus_exec_cmd(EEPROM_PORT, sizeof(id_send), sizeof(id), id_send, id);
            joybus_exec_cmd(EEPROM_PORT, sizeof(send), sizeof(recv), send, recv);
            match = (((id[0] << 8) | id[1]) == expected) && (memcmp(recv, &data[offset], EEPROM_BLOCK) == 0);
        }
        bad += match ? 0 : 1;
    }
    cart_set_save(CART_SAVE_OFF);
    return bad;
}

static void sram_transfer (cart_save_t save, uint8_t *data, size_t size, bool write) {
    size_t stride = (save == CART_SAVE_SRM96K) ? SAVE_BANK_STRIDE : SAVE_BANK_SIZE;

    dom2_set(0x05, 0x0C, 0x0D, 0x02);
    for (size_t offset = 0; offset < size; offset += SAVE_BANK_SIZE) {
        void *address = (void *) (SAVE_ADDRESS + ((offset / SAVE_BANK_SIZE) * stride));
        if (write) {
            pi_dma_write_data(&data[offset], address, SAVE_BANK_SIZE);
        } else {
            pi_dma_read_data(address, &data[offset], SAVE_BANK_SIZE);
        }
    }
}

static bool flash_transfer (uint8_t *data, size_t size, bool write) {
    // The save type must already be selected: the SDK probes the chip only once.
    if (!flashram_init(NULL, NULL)) {
        debugf("ed64v3: FlashRAM not responding\n");
        return false;
    }
    dom2_set(0x05, 0x0C, 0x0F, 0x02);
    int done = write ? flashram_write(data, 0, size) : flashram_read(data, 0, size);
    return done == (int) (size);
}

static void log_mismatch (const char *stage, const uint8_t *want, const uint8_t *got, size_t size) {
    size_t bad = 0, first = 0;
    for (size_t i = 0; i < size; i++) {
        if (want[i] != got[i]) {
            first = bad++ ? first : i;
        }
    }
    const uint8_t *w = &want[first & ~7], *g = &got[first & ~7];
    debugf("ed64v3: %s: %u of %u bytes differ, first at %u\n", stage, (unsigned) (bad), (unsigned) (size), (unsigned) (first));
    debugf("ed64v3:   want %02X%02X%02X%02X%02X%02X%02X%02X got %02X%02X%02X%02X%02X%02X%02X%02X\n",
        w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7]);
}

/** @brief Transfer a save between a buffer and the cart. */
static bool cart_transfer (flashcart_save_type_t type, uint8_t *data, bool write) {
    cart_save_t save = SAVE_INFO[type].cart;
    size_t size = SAVE_INFO[type].size;
    bool ok = true;

    cart_set_save(save);
    switch (save) {
        case CART_SAVE_OFF:
            break;
        case CART_SAVE_EEP4K:
        case CART_SAVE_EEP16K:
            eeprom_transfer(data, size, write);
            break;
        case CART_SAVE_FLASH:
            ok = flash_transfer(data, size, write);
            break;
        default:
            sram_transfer(save, data, size, write);
            break;
    }
    cart_set_save(CART_SAVE_OFF);
    return ok;
}

/** @brief Write save_buffer to the cart and check that it reads back correctly. */
static bool cart_write_verified (flashcart_save_type_t type) {
    size_t size = SAVE_INFO[type].size;

    if (!cart_transfer(type, save_buffer, true) || !cart_transfer(type, check_buffer, false)) {
        debugf("ed64v3: transfer of save type %d failed\n", type);
        return false;
    }
    if (memcmp(save_buffer, check_buffer, size) != 0) {
        log_mismatch("readback", save_buffer, check_buffer, size);
        return false;
    }

    if ((type == FLASHCART_SAVE_TYPE_EEPROM_4KBIT) || (type == FLASHCART_SAVE_TYPE_EEPROM_16KBIT)) {
        int retries;
        int bad = eeprom_count_bad_blocks(SAVE_INFO[type].cart, save_buffer, size, EEPROM_ATTEMPTS, &retries);
        debugf("ed64v3: EEPROM check: %d bad blocks, %d retries\n", bad, retries);
        return bad == 0;
    }
    return true;
}

/** @brief Read a save twice and require identical results. */
static bool cart_read_stable (flashcart_save_type_t type) {
    return cart_transfer(type, save_buffer, false)
        && cart_transfer(type, check_buffer, false)
        && (memcmp(save_buffer, check_buffer, SAVE_INFO[type].size) == 0);
}

/** @brief Check for save memory that was erased, or filled by the official OS (0xAA). */
static bool is_erased (const uint8_t *data, size_t size) {
    return ((data[0] == 0x00) || (data[0] == 0xAA) || (data[0] == 0xFF)) && (memcmp(data, data + 1, size - 1) == 0);
}

static bool file_read_exact (const char *path, uint8_t *data, size_t size) {
    FIL fil;
    UINT br = 0;
    if (f_open(&fil, strip_fs_prefix((char *) (path)), FA_READ) != FR_OK) {
        return false;
    }
    bool ok = (f_size(&fil) == size) && (f_read(&fil, data, size, &br) == FR_OK) && (br == size);
    return (f_close(&fil) == FR_OK) && ok;
}

static bool file_write_exact (const char *path, const uint8_t *data, size_t size) {
    FIL fil;
    UINT bw = 0;
    if (f_open(&fil, strip_fs_prefix((char *) (path)), FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
        return false;
    }
    bool ok = (f_write(&fil, data, size, &bw) == FR_OK) && (bw == size);
    return (f_close(&fil) == FR_OK) && ok;
}

/** @brief Replace a save file, keeping the previous one as .bak. */
static bool file_replace_save (char *path, size_t size) {
    char tmp[512], bak[512];
    if ((snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int) (sizeof(tmp)))
        || (snprintf(bak, sizeof(bak), "%s.bak", path) >= (int) (sizeof(bak)))) {
        return false;
    }

    if (!file_write_exact(tmp, save_buffer, size) || !file_read_exact(tmp, check_buffer, size)
        || (memcmp(save_buffer, check_buffer, size) != 0)) {
        return false;
    }

    bool backed_up = file_exists(path);
    if (backed_up) {
        FRESULT res = f_unlink(strip_fs_prefix(bak));
        if ((res != FR_OK) && (res != FR_NO_FILE)) {
            return false;
        }
        if (f_rename(strip_fs_prefix(path), strip_fs_prefix(bak)) != FR_OK) {
            return false;
        }
    }
    if (f_rename(strip_fs_prefix(tmp), strip_fs_prefix(path)) != FR_OK) {
        if (backed_up) {
            // Without a save file, the menu would create a blank one.
            f_rename(strip_fs_prefix(bak), strip_fs_prefix(path));
        }
        return false;
    }
    return true;
}

/**
 * @brief Store the pending state and confirm it reached the SD card.
 *
 * After a failure the file may hold the old or the new state, or be damaged. The save then
 * stays pending, so the cart is not given another save until an update is confirmed.
 */
static bool pending_store (bool expecting) {
    ed64_pseudo_writeback_t check = { 0 };

    pending.is_expecting_save_writeback = expecting;
    bool ok = ed64_pseudo_state_save(&pending) && ed64_pseudo_state_load(&check)
        && (check.is_expecting_save_writeback == expecting) && (check.save_type == pending.save_type)
        && pending.last_save_path && (strcmp(check.last_save_path, pending.last_save_path) == 0);
    ed64_pseudo_state_free(&check);
    if (!ok) {
        pending.is_expecting_save_writeback = true;
    }
    return ok;
}

/** @brief Copy the last game's save from the cart to the SD card, if one is pending. */
static bool pending_flush (void) {
    if (!pending_known) {
        pending_known = ed64_pseudo_state_load(&pending);
        if (!pending_known) {
            debugf("ed64v3: could not read %s, will retry\n", STATE_FILE);
            return false;
        }
    }
    if (!pending.is_expecting_save_writeback) {
        return true;
    }

    flashcart_save_type_t type = pending.save_type;
    char *path = pending.last_save_path;

    if ((type <= FLASHCART_SAVE_TYPE_NONE) || (type >= __FLASHCART_SAVE_TYPE_END) || !path || !path[0]) {
        debugf("ed64v3: ignoring invalid pending save\n");
        return pending_store(false);
    }

    size_t size = SAVE_INFO[type].size;

    if (!cart_read_stable(type)) {
        debugf("ed64v3: could not read save from cart, will retry\n");
        return false;
    }

    if (file_read_exact(path, check_buffer, size) && (memcmp(save_buffer, check_buffer, size) == 0)) {
        debugf("ed64v3: save unchanged: %s\n", path);
        return pending_store(false);
    }

    if (is_erased(save_buffer, size)) {
        // Erased save memory, not a game's save. Keep the file on the SD card.
        debugf("ed64v3: cart save is blank (%02X), keeping %s\n", save_buffer[0], path);
        return pending_store(false);
    }

    if (!file_replace_save(path, size)) {
        debugf("ed64v3: could not write %s, will retry\n", path);
        return false;
    }

    debugf("ed64v3: saved %s (%u bytes)\n", path, (unsigned) (size));
    return pending_store(false);
}

static flashcart_err_t ed64_v3_get_time (time_t *time) {
    ed64_v3_reg_write(REG_KEY, KEY_UNLOCK);
    return ed64_v3_clock_read(time) ? FLASHCART_OK : FLASHCART_ERR_INT;
}

static flashcart_err_t ed64_v3_set_time (time_t time) {
    ed64_v3_reg_write(REG_KEY, KEY_UNLOCK);
    return ed64_v3_clock_write(time) ? FLASHCART_OK : FLASHCART_ERR_INT;
}

static time_t init_time;

static int get_init_time (time_t *time) {
    *time = init_time;
    return RTC_ESUCCESS;
}

static flashcart_err_t ed64_v3_init (void) {
    directory_create("sd:/menu");
    ed64_pseudo_state_init(STATE_FILE);
    pending_known = ed64_pseudo_state_load(&pending);
    debugf("ed64v3: save pending: %d type %d %s\n",
        pending.is_expecting_save_writeback, pending.save_type, pending.last_save_path ? pending.last_save_path : "(unknown)");
    // A failure must not lock the user out of the menu. The save stays pending, and
    // load_save refuses to overwrite it until it has been copied.
    // The menu starts its clock later, so provide the time to date the save file with.
    rtc_hooks_t hooks = { .gettime = get_init_time };
    bool has_time = (ed64_v3_get_time(&init_time) == FLASHCART_OK);
    if (has_time) {
        hook_rtc_calls(&hooks);
    }
    pending_flush();
    if (has_time) {
        unhook_rtc_calls(&hooks);
    }
    return FLASHCART_OK;
}

static flashcart_err_t ed64_v3_deinit (void) {
    ed64_pseudo_state_free(&pending);
    // Cartridge defaults used by the official OS when it starts a game.
    dom2_set(0x40, 0x12, 0x07, 0x03);
    // SD card access can reset the save type, so select it last.
    cart_set_save(SAVE_INFO[current_type].cart);
    // Leave the boot configuration register alone: the official OS only backs up the save RAM
    // after a reset if its game mode flag is still set.
    return FLASHCART_OK;
}

static const char *ed64_v3_get_name (void) {
    return "EverDrive-64 V3";
}

static bool ed64_v3_has_feature (flashcart_features_t feature) {
    switch (feature) {
        case FLASHCART_FEATURE_RTC:
        case FLASHCART_FEATURE_USB:
        case FLASHCART_FEATURE_AUTO_CIC:
        case FLASHCART_FEATURE_AUTO_REGION:
        case FLASHCART_FEATURE_SAVE_WRITEBACK:
            return true;
        default:
            return false;
    }
}

static flashcart_err_t ed64_v3_set_save_type (flashcart_save_type_t type) {
    if ((type < FLASHCART_SAVE_TYPE_NONE) || (type >= __FLASHCART_SAVE_TYPE_END)) {
        return FLASHCART_ERR_ARGS;
    }
    current_type = type;
    return FLASHCART_OK;
}

static flashcart_err_t ed64_v3_load_save (char *path) {
    size_t size = SAVE_INFO[current_type].size;

    if (size == 0) {
        return FLASHCART_OK;
    }
    // Without a complete path in the state file, the save could not be copied back.
    if (strlen(path) > ED64_PSEUDO_STATE_PATH_MAX) {
        debugf("ed64v3: save path is too long: %s\n", path);
        return FLASHCART_ERR_LOAD;
    }
    if (!pending_flush()) {
        return FLASHCART_ERR_LOAD;
    }
    if (!file_read_exact(path, save_buffer, size)) {
        return FLASHCART_ERR_LOAD;
    }
    char *save_path = strdup(path);
    if (!save_path) {
        return FLASHCART_ERR_LOAD;
    }
    if (!cart_write_verified(current_type)) {
        debugf("ed64v3: save did not verify on the cart: %s\n", path);
        free(save_path);
        return FLASHCART_ERR_LOAD;
    }

    free(pending.last_save_path);
    pending.last_save_path = save_path;
    pending.save_type = current_type;
    if (!pending_store(true)) {
        debugf("ed64v3: could not record the pending save\n");
        return FLASHCART_ERR_LOAD;
    }
    debugf("ed64v3: loaded and verified %s (type %d)\n", path, current_type);
    return FLASHCART_OK;
}

bool ed64_v3_detect (void) {
    return ed64_v3_reg_read(REG_EDID) == CART_ID_V3;
}

flashcart_t *ed64_v3_get_flashcart (void) {
    // ROM loading is identical to the X series.
    static flashcart_t flashcart;
    flashcart = *ed64_xseries_get_flashcart();
    flashcart.init = ed64_v3_init;
    flashcart.deinit = ed64_v3_deinit;
    flashcart.get_name = ed64_v3_get_name;
    flashcart.has_feature = ed64_v3_has_feature;
    flashcart.set_save_type = ed64_v3_set_save_type;
    flashcart.load_save = ed64_v3_load_save;
    flashcart.get_time = ed64_v3_get_time;
    flashcart.set_time = ed64_v3_set_time;
    return &flashcart;
}
