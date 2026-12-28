#include <rdk.h>
#include <fatfs/ff.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../actions.h"
#include "../sound.h"
#include "../transfer_pak.h"
#include "../transfer_pak_hash.h"
#include "../ui_components/constants.h"
#include "utils/fs.h"
#include "views.h"

#define ACCESSORY_BLOCK_SIZE 32
#define ACCESSORY_BANK_SIZE 0x4000
#define ACCESSORY_DATA_ADDRESS 0xC000
#define ACCESSORY_STATUS_ADDRESS 0xB000
#define DUMP_DIRECTORY "/tpak_dumps"
#define DUMP_PATH_SIZE 128
#define SHUTDOWN_ATTEMPTS 3

typedef struct {
    int port;
    int bank;
    bool powered;
    uint8_t reset_status;
    menu_t *menu;
    FIL file;
    uint32_t total;
    uint32_t written;
    uint64_t started_ms;
    const char *phase;
    bool verifying;
    tpak_hash_t hash;
} dump_session_t;

static joypad_port_t selected_port;
static tpak_cart_info_t cartridge;
static bool cartridge_valid;
static char message[192];

typedef enum { BACKUP_ALL, BACKUP_ROM, BACKUP_SAVE, BACKUP_RTC, BACKUP_MODE_COUNT } backup_mode_t;
typedef enum { FILE_ROM, FILE_SAVE, FILE_RTC, FILE_MANIFEST, FILE_COUNT } backup_file_t;
static backup_mode_t mode;
static bool verify_rom, details;

typedef struct {
    char final[DUMP_PATH_SIZE], partial[DUMP_PATH_SIZE];
    uint32_t size, crc;
    char sha[65];
    bool selected, created, published;
} backup_entry_t;

static bool connected(int port) {
    return joypad_get_accessory_type(port) == JOYPAD_ACCESSORY_TYPE_TRANSFER_PAK;
}

static bool read_status(dump_session_t *session, uint8_t *value) {
    uint8_t status[ACCESSORY_BLOCK_SIZE];
    if (!connected(session->port) ||
        joybus_accessory_read(session->port, ACCESSORY_STATUS_ADDRESS, status) != 0) {
        return false;
    }
    *value = status[0];
    const uint8_t required = TPAK_STATUS_READY | TPAK_STATUS_POWERED;
    return (status[0] & required) == required && !(status[0] & TPAK_STATUS_REMOVED);
}

static bool ready(dump_session_t *session) {
    uint8_t status;
    // Bit 3 may remain set during normal operation on real Transfer Paks
    // (0x89). Record its stable state after power-on; a new reset indication
    // or change during the dump is an error.
    return read_status(session, &status) && !(status & TPAK_STATUS_WAS_RESET) &&
           (status & TPAK_STATUS_IS_RESETTING) == session->reset_status;
}

static bool power_off(dump_session_t *session) {
    if (!session->powered) {
        return true;
    }
    session->bank = -1;
    // Keep the session alive until shutdown succeeds or the retry budget
    // is exhausted. Never send accessory commands to a different accessory.
    for (int attempt = 0; attempt < SHUTDOWN_ATTEMPTS; attempt++) {
        if (connected(session->port)) {
            // Always try power-off even if disabling access failed.
            int access = tpak_set_access(session->port, false);
            int power = tpak_set_power(session->port, false);
            if (access == 0 && power == 0) {
                session->powered = false;
                return true;
            }
        }
        if (attempt + 1 < SHUTDOWN_ATTEMPTS) {
            wait_ms(20);
        }
    }
    return false;
}

static bool power_on(dump_session_t *session) {
    if (!connected(session->port)) {
        return false;
    }
    session->powered = true; // Attempt cleanup even when a power command fails.
    session->bank = -1;
    if (tpak_set_power(session->port, false) != 0) {
        return false;
    }
    wait_ms(100);
    if (tpak_set_power(session->port, true) != 0) {
        return false;
    }
    wait_ms(120);
    if (tpak_set_access(session->port, true) != 0) {
        return false;
    }
    // Allow initial reset status to settle before recording a baseline.
    // A steady 0x81 or 0x89 can both indicate normal access.
    wait_ms(120);
    for (int i = 0; i < 10; i++) {
        uint8_t first, second;
        wait_ms(20);
        if (read_status(session, &first) && !(first & TPAK_STATUS_WAS_RESET)) {
            wait_ms(20);
            if (read_status(session, &second) && first == second) {
                session->reset_status = second & TPAK_STATUS_IS_RESETTING;
                return true;
            }
        }
    }
    return false;
}

static bool set_bank(dump_session_t *session, int bank) {
    if (session->bank != bank) {
        if (tpak_set_bank(session->port, bank) != 0) {
            session->bank = -1;
            return false;
        }
        session->bank = bank;
    }
    return true;
}

/* The pinned RDK's tpak_read/tpak_write helpers ignore individual Joybus
 * errors. Check each 32-byte transfer instead, and reject removal/reset. */
static bool read_cartridge(void *opaque, uint16_t address, uint8_t *data, size_t size) {
    dump_session_t *session = opaque;
    if ((address % ACCESSORY_BLOCK_SIZE) || (size % ACCESSORY_BLOCK_SIZE) ||
        size == 0 || size > 0x10000u - address || !ready(session)) {
        return false;
    }
    while (size) {
        if (!set_bank(session, address / ACCESSORY_BANK_SIZE) ||
            joybus_accessory_read(session->port,
                ACCESSORY_DATA_ADDRESS + (address % ACCESSORY_BANK_SIZE), data) != 0) {
            return false;
        }
        address += ACCESSORY_BLOCK_SIZE;
        data += ACCESSORY_BLOCK_SIZE;
        size -= ACCESSORY_BLOCK_SIZE;
    }
    return ready(session);
}

static bool write_mapper_register(void *opaque, uint16_t address, uint8_t value) {
    dump_session_t *session = opaque;
    // This interface cannot write cartridge SRAM or RTC data.
    if (address >= 0x8000 || address % ACCESSORY_BLOCK_SIZE ||
        !ready(session) || !set_bank(session, address / ACCESSORY_BANK_SIZE)) {
        return false;
    }
    uint8_t block[ACCESSORY_BLOCK_SIZE];
    memset(block, value, sizeof(block));
    return joybus_accessory_write(session->port,
        ACCESSORY_DATA_ADDRESS + (address % ACCESSORY_BANK_SIZE), block) == 0;
}

static tpak_dump_result_t write_output(void *opaque, const uint8_t *data, size_t size) {
    dump_session_t *session = opaque;
    actions_update(session->menu);
    if (session->menu->actions.back) {
        return TPAK_DUMP_CANCELLED;
    }
    UINT transferred = 0;
    if (session->verifying) {
        uint8_t stored[512];
        if (size > sizeof(stored) ||
            f_read(&session->file, stored, (UINT)size, &transferred) != FR_OK || transferred != size) {
            return TPAK_DUMP_OUTPUT;
        }
        if (memcmp(stored, data, size)) {
            return TPAK_DUMP_VERIFY;
        }
    } else {
        if (f_write(&session->file, data, (UINT)size, &transferred) != FR_OK || transferred != size) {
            return TPAK_DUMP_OUTPUT;
        }
        tpak_hash_update(&session->hash, data, size);
    }
    session->written += size;
    surface_t *display = display_try_get();
    if (display) {
        uint64_t elapsed = get_ticks_us() / 1000 - session->started_ms;
        uint32_t rate = elapsed ? (uint64_t)session->written * 1000 / elapsed : 0;
        char progress[96];
        if (rate) {
            uint32_t eta = (session->total - session->written + rate - 1) / rate;
            snprintf(progress, sizeof(progress), "%s %luB/s ETA %lum%02lus",
                session->phase, (unsigned long)rate, (unsigned long)(eta / 60),
                (unsigned long)(eta % 60));
        } else {
            snprintf(progress, sizeof(progress), "%s...", session->phase);
        }
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw((float)session->written / session->total, progress);
        ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_BOTTOM, "B: Cancel");
        rdpq_detach_show();
    }
    sound_poll();
    return TPAK_DUMP_OK;
}

static tpak_dump_io_t dump_io(dump_session_t *session) {
    return (tpak_dump_io_t) {
        .context = session,
        .read = read_cartridge,
        .reg = write_mapper_register,
        .output = write_output,
    };
}

static bool mode_available(backup_mode_t candidate) {
    return candidate == BACKUP_ALL || candidate == BACKUP_ROM ||
           (candidate == BACKUP_SAVE && cartridge.ram_size != 0) ||
           (candidate == BACKUP_RTC && cartridge.rtc);
}

static bool finish_session(dump_session_t *session, tpak_dump_result_t *result) {
    bool shutdown_failed = !power_off(session);
    if (shutdown_failed && *result == TPAK_DUMP_OK) {
        *result = TPAK_DUMP_IO;
    }
    return shutdown_failed;
}

static void report_error(tpak_dump_result_t result, bool shutdown_failed, bool cleanup_failed) {
    snprintf(message, sizeof(message), "%s%s%s", tpak_dump_error(result),
        shutdown_failed ? "\nPak shutdown failed; power off console" : "",
        cleanup_failed ? "\nCheck tpak_dumps for leftover files" : "");
}

static void probe(menu_t *menu) {
    dump_session_t session = {.port = selected_port, .bank = -1, .menu = menu};
    tpak_dump_io_t io = dump_io(&session);
    tpak_dump_result_t result = power_on(&session) ? tpak_cart_probe(&io, &cartridge) : TPAK_DUMP_IO;
    bool shutdown_failed = finish_session(&session, &result);
    cartridge_valid = result == TPAK_DUMP_OK;
    if (cartridge_valid) {
        if (!mode_available(mode)) {
            mode = BACKUP_ALL;
        }
        snprintf(message, sizeof(message), "Cartridge ready");
    } else {
        report_error(result, shutdown_failed, false);
    }
}

static bool unused_path(const char *path) {
    FILINFO info;
    return f_stat(path, &info) == FR_NO_FILE;
}

/* Reserve a shared basename for every file in a backup set. A sequence
 * number prevents overwrites even when the clock is unset or unchanged. */
static bool make_paths(backup_entry_t entries[FILE_COUNT], char *base, size_t base_size,
                       char timestamp[20]) {
    FRESULT result = f_mkdir(DUMP_DIRECTORY);
    if (result != FR_OK && result != FR_EXIST) {
        return false;
    }
    FILINFO directory;
    if (f_stat(DUMP_DIRECTORY, &directory) != FR_OK || !(directory.fattrib & AM_DIR)) {
        return false;
    }
    time_t now = time(NULL);
    struct tm *date = localtime(&now);
    if (!date || date->tm_year < 100 || date->tm_year > 199 ||
        !strftime(timestamp, 20, "%Y%m%d-%H%M%S", date)) {
        strcpy(timestamp, "UNDATED");
    }
    const char *extensions[FILE_COUNT] = {cartridge.color ? "gbc" : "gb", "sav", "rtc.bin", "checksums.txt"};
    for (unsigned int i = 1; i <= 999; i++) {
        int n = snprintf(base, base_size, DUMP_DIRECTORY "/%s-%04X-%s-%03u",
            cartridge.title, (unsigned int)cartridge.checksum, timestamp, i);
        if (n < 0 || (size_t)n >= base_size) {
            return false;
        }
        bool available = true;
        for (unsigned int j = 0; j < FILE_COUNT; j++) {
            n = snprintf(entries[j].final, sizeof(entries[j].final), "%s.%s", base, extensions[j]);
            if (n < 0 || (size_t)n >= sizeof(entries[j].final)) {
                return false;
            }
            n = snprintf(entries[j].partial, sizeof(entries[j].partial), "%s.part", entries[j].final);
            if (n < 0 || (size_t)n >= sizeof(entries[j].partial)) {
                return false;
            }
            FILINFO file_info;
            FRESULT final_status = f_stat(entries[j].final, &file_info);
            FRESULT partial_status = f_stat(entries[j].partial, &file_info);
            if ((final_status != FR_OK && final_status != FR_NO_FILE) ||
                (partial_status != FR_OK && partial_status != FR_NO_FILE)) {
                return false;
            }
            if (final_status == FR_OK || partial_status == FR_OK) {
                available = false;
                break;
            }
        }
        if (available) {
            return true;
        }
    }
    return false;
}

static bool code_char(uint8_t c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z');
}

static const char *mode_name(void) {
    switch (mode) {
        case BACKUP_ALL: return "All available data";
        case BACKUP_ROM: return "ROM only";
        case BACKUP_SAVE: return "Save RAM only";
        case BACKUP_RTC: return "RTC only";
        default: return "";
    }
}

static tpak_dump_result_t dump_entry(dump_session_t *session, const tpak_dump_io_t *io,
                                    const tpak_cart_info_t *info, backup_entry_t *entry,
                                    backup_file_t kind, bool verify) {
    if (f_open(&session->file, entry->partial, FA_READ | FA_WRITE | FA_CREATE_NEW) != FR_OK) {
        return TPAK_DUMP_OUTPUT;
    }
    entry->created = true;
    session->phase = kind == FILE_ROM ? "ROM" : (kind == FILE_SAVE ? "Save" : "RTC");
    session->verifying = false;
    tpak_hash_init(&session->hash);
    uint32_t before = session->written;
    tpak_dump_result_t result = kind == FILE_RTC ? tpak_cart_dump_rtc(io, info) :
        tpak_cart_dump(io, info, kind == FILE_SAVE);
    if (result == TPAK_DUMP_OK && session->written - before != entry->size) {
        result = TPAK_DUMP_OUTPUT;
    }
    if (result == TPAK_DUMP_OK) {
        tpak_hash_finish(&session->hash, &entry->crc, entry->sha);
        if (verify && kind == FILE_ROM) {
            if (f_sync(&session->file) != FR_OK || f_size(&session->file) != entry->size || f_lseek(&session->file, 0) != FR_OK) {
                result = TPAK_DUMP_OUTPUT;
            } else {
                session->verifying = true;
                session->phase = "Verify";
                before = session->written;
                result = tpak_cart_dump(io, info, false);
                if (result == TPAK_DUMP_OK && session->written - before != entry->size) {
                    result = TPAK_DUMP_VERIFY;
                }
            }
        }
    }
    session->verifying = false;
    if (f_close(&session->file) != FR_OK && result == TPAK_DUMP_OK) {
        result = TPAK_DUMP_OUTPUT;
    }
    return result;
}

static bool write_manifest(dump_session_t *session, backup_entry_t entries[FILE_COUNT],
                           const char *timestamp, bool verify) {
    backup_entry_t *manifest = &entries[FILE_MANIFEST];
    if (f_open(&session->file, manifest->partial, FA_WRITE | FA_CREATE_NEW) != FR_OK) {
        return false;
    }
    manifest->created = true;
    char line[256];
    UINT written;
    int n = snprintf(line, sizeof(line), "Transfer Pak backup\nBackup start time: %s\nROM read-back: %s\n",
        timestamp, !entries[FILE_ROM].selected ? "not applicable" : (verify ? "passed" : "not requested"));
    bool ok = n >= 0 && (size_t)n < sizeof(line) &&
        f_write(&session->file, line, (UINT)n, &written) == FR_OK && written == (UINT)n;
    for (unsigned int i = 0; i < FILE_MANIFEST && ok; i++) {
        if (!entries[i].selected) {
            continue;
        }
        const char *name = strrchr(entries[i].final, '/');
        n = snprintf(line, sizeof(line), "%s\nBytes: %lu\nCRC32: %08lX\nSHA256: %s\n",
            name ? name + 1 : entries[i].final, (unsigned long)entries[i].size,
            (unsigned long)entries[i].crc, entries[i].sha);
        ok = n >= 0 && (size_t)n < sizeof(line) &&
            f_write(&session->file, line, (UINT)n, &written) == FR_OK && written == (UINT)n;
    }
    return f_close(&session->file) == FR_OK && ok;
}

static void backup(menu_t *menu) {
    if (strcmp(menu->storage_prefix, "sd:/") != 0) {
        snprintf(message, sizeof(message), "Backup requires a mounted SD card");
        return;
    }
    backup_entry_t entries[FILE_COUNT] = {
        [FILE_ROM] = {.selected = mode == BACKUP_ALL || mode == BACKUP_ROM, .size = cartridge.rom_size},
        [FILE_SAVE] = {.selected = mode == BACKUP_SAVE || (mode == BACKUP_ALL && cartridge.ram_size),
                       .size = cartridge.ram_size},
        [FILE_RTC] = {.selected = mode == BACKUP_RTC || (mode == BACKUP_ALL && cartridge.rtc), .size = 5},
        [FILE_MANIFEST] = {.selected = true},
    };
    uint32_t bytes = 0;
    for (unsigned int i = 0; i < FILE_MANIFEST; i++) {
        if (entries[i].selected) {
            bytes += entries[i].size;
        }
    }
    bool verify = verify_rom && entries[FILE_ROM].selected;
    dump_session_t session = {
        .port = selected_port, .bank = -1, .menu = menu,
        .total = bytes + (verify ? cartridge.rom_size : 0),
        .started_ms = get_ticks_us() / 1000,
    };
    tpak_dump_io_t io = dump_io(&session);
    tpak_cart_info_t current;
    char base[DUMP_PATH_SIZE], timestamp[20];
    tpak_dump_result_t result = TPAK_DUMP_IO;
    bool shutdown_failed;
    if (!power_on(&session)) {
        goto cleanup;
    }
    result = tpak_cart_probe(&io, &current);
    if (result != TPAK_DUMP_OK) {
        goto cleanup;
    }
    if (memcmp(current.header, cartridge.header, sizeof(current.header))) {
        result = TPAK_DUMP_CHANGED;
        goto cleanup;
    }
    uint64_t total_bytes, free_bytes;
    if ((filesystem_capacity(&total_bytes, &free_bytes) && free_bytes < bytes + 1024u) ||
        !make_paths(entries, base, sizeof(base), timestamp)) {
        result = TPAK_DUMP_OUTPUT;
        goto cleanup;
    }
    for (unsigned int i = 0; i < FILE_MANIFEST; i++) {
        if (entries[i].selected) {
            result = dump_entry(&session, &io, &current, &entries[i], i, verify);
            if (result != TPAK_DUMP_OK) {
                goto cleanup;
            }
        }
    }
    if (!write_manifest(&session, entries, timestamp, verify)) {
        result = TPAK_DUMP_OUTPUT;
    }

cleanup:
    shutdown_failed = finish_session(&session, &result);
    if (result == TPAK_DUMP_OK) {
        // Publish the manifest last: it marks a complete backup set.
        for (unsigned int i = 0; i < FILE_COUNT; i++) {
            if (!entries[i].selected) {
                continue;
            }
            if (!unused_path(entries[i].final) ||
                f_rename(entries[i].partial, entries[i].final) != FR_OK) {
                result = TPAK_DUMP_OUTPUT;
                break;
            }
            entries[i].created = false;
            entries[i].published = true;
        }
    }
    if (result == TPAK_DUMP_OK) {
        menu->browser.reload = true;
        snprintf(message, sizeof(message), "Backup complete:\nsd:%s", base);
    } else {
        bool cleanup_failed = false;
        for (unsigned int i = 0; i < FILE_COUNT; i++) {
            const char *path = entries[i].created ? entries[i].partial :
                               (entries[i].published ? entries[i].final : NULL);
            if (path && f_unlink(path) != FR_OK) {
                cleanup_failed = true;
            }
        }
        report_error(result, shutdown_failed, cleanup_failed);
        menu->browser.reload = true;
    }
    if (shutdown_failed || result == TPAK_DUMP_CHANGED || result == TPAK_DUMP_IO || result == TPAK_DUMP_BAD_HEADER) {
        cartridge_valid = false;
    }
    sound_play_effect(result == TPAK_DUMP_OK ? SFX_ENTER : SFX_ERROR);
}

void view_transfer_pak_init(menu_t *menu) {
    (void)menu;
    selected_port = JOYPAD_PORT_1;
    cartridge_valid = false;
    mode = BACKUP_ALL;
    verify_rom = false;
    details = false;
    snprintf(message, sizeof(message), "Select a controller port, then press A to inspect.");
}

void view_transfer_pak_display(menu_t *menu, surface_t *display) {
    bool run_backup = false;
    if (!connected(selected_port) && cartridge_valid) {
        cartridge_valid = false;
        snprintf(message, sizeof(message), "Transfer Pak disconnected");
    }
    if (menu->actions.back) {
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.go_left || menu->actions.go_right) {
        selected_port = (selected_port + (menu->actions.go_left ? 3 : 1)) % JOYPAD_PORT_COUNT;
        cartridge_valid = false;
        mode = BACKUP_ALL;
        details = false;
        snprintf(message, sizeof(message), "Press A to inspect cartridge.");
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.enter && connected(selected_port)) {
        if (cartridge_valid) {
            run_backup = true;
        } else {
            probe(menu);
        }
    } else if (menu->actions.settings && connected(selected_port)) {
        probe(menu);
        mode = BACKUP_ALL;
    } else if (cartridge_valid) {
        if (menu->actions.go_up || menu->actions.go_down) {
            do {
                mode = (mode + (menu->actions.go_up ? BACKUP_MODE_COUNT - 1 : 1)) % BACKUP_MODE_COUNT;
            } while (!mode_available(mode));
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.options) {
            verify_rom = !verify_rom;
        } else if (menu->actions.lz_context) {
            details = !details;
        }
    }

    rdpq_attach(display, NULL);
    ui_components_background_draw();
    ui_components_layout_draw();
    ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
        "Transfer Pak backups\n\nController %d: %s\n",
        selected_port + 1, connected(selected_port) ? "Transfer Pak detected" : "No Transfer Pak");
    if (cartridge_valid && details) {
        const uint8_t *h = cartridge.header;
        char publisher[12];
        if (h[0x4b] == 0x33 && code_char(h[0x44]) && code_char(h[0x45])) {
            snprintf(publisher, sizeof(publisher), "%c%c", h[0x44], h[0x45]);
        } else {
            snprintf(publisher, sizeof(publisher), "%02X", (unsigned int)h[0x4b]);
        }
        ui_components_main_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\n%s\nType: %02X  Revision: %u\nRegion: %s  Publisher: %s\n"
            "CGB: %s  SGB: %s\nHeader checksum: %02X\nGlobal checksum: %04X",
            cartridge.title, (unsigned int)h[0x47], (unsigned int)h[0x4c],
            h[0x4a] == 0 ? "Japan" : (h[0x4a] == 1 ? "Overseas" : "Unknown"),
            publisher, h[0x43] == 0xc0 ? "Only" : (cartridge.color ? "Yes" : "No"),
            h[0x46] == 3 && h[0x4b] == 0x33 ? "Yes" : "No",
            (unsigned int)h[0x4d], (unsigned int)cartridge.checksum);
    } else if (cartridge_valid) {
        ui_components_main_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\n%s\nMapper: %s\nROM: %lu KiB (%s)\n"
            "Save: %lu bytes%s\nRTC: %s  Rumble: %s\nMode: %s\nROM verify: %s",
            cartridge.title, tpak_mapper_name(cartridge.mapper),
            (unsigned long)(cartridge.rom_size / 1024), cartridge.color ? "GB/GBC" : "GB",
            (unsigned long)cartridge.ram_size, cartridge.battery ? " (battery)" : "",
            cartridge.rtc ? "Yes" : "No", cartridge.rumble ? "Yes" : "No",
            mode_name(), verify_rom ? "On" : "Off");
    }
    ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_BOTTOM, "%s", message);
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
        "%s\nB: Back", cartridge_valid ? "A: Backup" : "A: Inspect");
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
        "Left/Right: Port\n%s", cartridge_valid ? "Up/Down: Mode" : "");
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP,
        "%s\n%s", cartridge_valid ? "R: Verify" : "", cartridge_valid ? "L|Z: Details" : "Start: Inspect");
    rdpq_detach_show();

    if (run_backup) {
        backup(menu);
    }
}
