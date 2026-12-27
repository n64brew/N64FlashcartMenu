#include <rdk.h>
#include <fatfs/ff.h>
#include <stdio.h>
#include <string.h>

#include "../actions.h"
#include "../sound.h"
#include "../transfer_pak.h"
#include "../ui_components/constants.h"
#include "utils/fs.h"
#include "views.h"

#define ACCESSORY_BLOCK_SIZE 32
#define ACCESSORY_BANK_SIZE 0x4000
#define ACCESSORY_DATA_ADDRESS 0xC000
#define ACCESSORY_STATUS_ADDRESS 0xB000
#define DUMP_DIRECTORY "/tpak_dumps"
#define DUMP_PATH_SIZE 128

typedef struct {
    int port;
    int bank;
    bool powered;
    uint8_t reset_status;
    menu_t *menu;
    FIL file;
    bool file_open;
    uint32_t total;
    uint32_t written;
    bool save;
} dump_session_t;

static joypad_port_t selected_port;
static tpak_cart_info_t cartridge;
static bool cartridge_valid;
static char message[192];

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
    session->powered = false;
    session->bank = -1;
    if (!connected(session->port)) {
        return false;
    }
    // Power off even if disabling access failed.
    int access = tpak_set_access(session->port, false);
    int power = tpak_set_power(session->port, false);
    return access == 0 && power == 0;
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
    UINT written = 0;
    if (f_write(&session->file, data, (UINT)size, &written) != FR_OK || written != size) {
        return TPAK_DUMP_OUTPUT;
    }
    session->written += size;
    surface_t *display = display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw((float)session->written / session->total,
            session->save ? "Backing up save... B: Cancel" : "Backing up ROM... B: Cancel");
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

static void probe(menu_t *menu) {
    dump_session_t session = {.port = selected_port, .bank = -1, .menu = menu};
    tpak_dump_io_t io = dump_io(&session);
    tpak_dump_result_t result = power_on(&session) ? tpak_cart_probe(&io, &cartridge) : TPAK_DUMP_IO;
    if (!power_off(&session) && result == TPAK_DUMP_OK) {
        result = TPAK_DUMP_IO;
    }
    cartridge_valid = result == TPAK_DUMP_OK;
    snprintf(message, sizeof(message), "%s", cartridge_valid ? "Cartridge ready" : tpak_dump_error(result));
}

static bool unused_path(const char *path) {
    FILINFO info;
    return f_stat(path, &info) == FR_NO_FILE;
}

/* All supported N64 flashcarts mount their SD card as the default FAT
 * volume (also used by filesystem_capacity). Use FatFs directly because
 * the pinned RDK stdio filesystem does not expose rename. */
static bool make_paths(bool save, char *final, char *partial) {
    FRESULT result = f_mkdir(DUMP_DIRECTORY);
    if (result != FR_OK && result != FR_EXIST) {
        return false;
    }
    FILINFO directory;
    if (f_stat(DUMP_DIRECTORY, &directory) != FR_OK || !(directory.fattrib & AM_DIR)) {
        return false;
    }

    const char *extension = save ? "sav" : (cartridge.color ? "gbc" : "gb");
    for (unsigned int i = 1; i <= 999; i++) {
        int n = snprintf(final, DUMP_PATH_SIZE, DUMP_DIRECTORY "/%s-%04X-%03u.%s",
            cartridge.title, (unsigned int)cartridge.checksum, i, extension);
        if (n < 0 || n >= DUMP_PATH_SIZE) {
            return false;
        }
        n = snprintf(partial, DUMP_PATH_SIZE, "%s.part", final);
        if (n < 0 || n >= DUMP_PATH_SIZE) {
            return false;
        }
        if (unused_path(final) && unused_path(partial)) {
            return true;
        }
    }
    return false;
}

static void backup(menu_t *menu, bool save) {
    if (strcmp(menu->storage_prefix, "sd:/") != 0) {
        snprintf(message, sizeof(message), "Backup requires a mounted SD card");
        return;
    }
    dump_session_t session = {
        .port = selected_port, .bank = -1, .menu = menu, .save = save,
        .total = save ? cartridge.ram_size : cartridge.rom_size,
    };
    tpak_dump_io_t io = dump_io(&session);
    tpak_cart_info_t current;
    char final[DUMP_PATH_SIZE], partial[DUMP_PATH_SIZE];
    tpak_dump_result_t result = TPAK_DUMP_IO;
    bool partial_created = false;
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
    if ((filesystem_capacity(&total_bytes, &free_bytes) && free_bytes < session.total) ||
        !make_paths(save, final, partial)) {
        result = TPAK_DUMP_OUTPUT;
        goto cleanup;
    }

    // Use exclusive creation, never truncate an existing backup or partial.
    if (f_open(&session.file, partial, FA_WRITE | FA_CREATE_NEW) != FR_OK) {
        result = TPAK_DUMP_OUTPUT;
        goto cleanup;
    }
    partial_created = true;
    session.file_open = true;
    result = tpak_cart_dump(&io, &current, save);
    if (result == TPAK_DUMP_OK && session.written != session.total) {
        result = TPAK_DUMP_OUTPUT;
    }

cleanup:
    if (session.file_open && f_close(&session.file) != FR_OK && result == TPAK_DUMP_OK) {
        result = TPAK_DUMP_OUTPUT;
    }
    if (!power_off(&session) && result == TPAK_DUMP_OK) {
        result = TPAK_DUMP_IO;
    }
    if (result == TPAK_DUMP_OK) {
        // The mounted FAT filesystem rejects existing targets. Check anyway;
        // never replace an existing ROM or save backup.
        if (!unused_path(final) || f_rename(partial, final) != FR_OK) {
            result = TPAK_DUMP_OUTPUT;
        } else {
            partial_created = false;
            menu->browser.reload = true;
            snprintf(message, sizeof(message), "Saved:\nsd:%s", final);
        }
    }
    if (partial_created && f_unlink(partial) != FR_OK) {
        snprintf(message, sizeof(message), "Backup failed; remove incomplete file:\nsd:%s", partial);
    } else if (result != TPAK_DUMP_OK) {
        snprintf(message, sizeof(message), "%s", tpak_dump_error(result));
    }
    if (result == TPAK_DUMP_CHANGED || result == TPAK_DUMP_IO || result == TPAK_DUMP_BAD_HEADER) {
        cartridge_valid = false;
    }
    sound_play_effect(result == TPAK_DUMP_OK ? SFX_ENTER : SFX_ERROR);
}

void view_transfer_pak_init(menu_t *menu) {
    (void)menu;
    selected_port = JOYPAD_PORT_1;
    cartridge_valid = false;
    snprintf(message, sizeof(message), "Select a controller port, then press A to inspect.");
}

void view_transfer_pak_display(menu_t *menu, surface_t *display) {
    bool run_backup = false;
    bool save = false;
    if (!connected(selected_port) && cartridge_valid) {
        cartridge_valid = false;
        snprintf(message, sizeof(message), "Transfer Pak disconnected");
    }
    if (menu->actions.back) {
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.go_left || menu->actions.go_right) {
        selected_port = (selected_port + (menu->actions.go_left ? 3 : 1)) % JOYPAD_PORT_COUNT;
        cartridge_valid = false;
        snprintf(message, sizeof(message), "Press A to inspect cartridge.");
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.enter && connected(selected_port)) {
        if (cartridge_valid) {
            run_backup = true;
        } else {
            probe(menu);
        }
    } else if (menu->actions.options && cartridge_valid && cartridge.ram_size) {
        run_backup = true;
        save = true;
    } else if (menu->actions.lz_context && connected(selected_port)) {
        probe(menu);
    }

    rdpq_attach(display, NULL);
    ui_components_background_draw();
    ui_components_layout_draw();
    ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
        "Transfer Pak backups\n\n"
        "Controller %d: %s\n",
        selected_port + 1, connected(selected_port) ? "Transfer Pak detected" : "No Transfer Pak");
    if (cartridge_valid) {
        ui_components_main_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\n%s\nMapper: %s\nROM: %lu KiB (%s)\n"
            "Save RAM: %lu bytes%s\n%s",
            cartridge.title, tpak_mapper_name(cartridge.mapper),
            (unsigned long)(cartridge.rom_size / 1024), cartridge.color ? "GB/GBC" : "GB",
            (unsigned long)cartridge.ram_size, cartridge.battery ? " (battery)" : "",
            cartridge.rtc ? "RTC registers not included in save backup" : "");
    }
    ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_BOTTOM, "%s", message);
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
        "%s\nB: Back", cartridge_valid ? "A: Backup ROM" : "A: Inspect");
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP,
        "%s\nL|Z: Inspect", cartridge_valid && cartridge.ram_size ? "R: Backup save" : "");
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
        "Left/Right: Port");
    rdpq_detach_show();

    if (run_backup) {
        backup(menu, save);
    }
}
