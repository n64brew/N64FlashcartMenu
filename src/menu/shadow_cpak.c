#include "shadow_cpak.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <libdragon.h>

#include "path.h"
#include "utils/cpakfs_utils.h"
#include "utils/fs.h"

#define SHADOW_CPAK_STATE_DIRECTORY "menu"
#define SHADOW_CPAK_STATE_FILENAME "shadow_cpak.ini"
#define SHADOW_CPAK_BACKUP_FILENAME "shadow_cpak_original.pak"
#define SHADOW_CPAK_PENDING_FILENAME "shadow_cpak_pending.pak"
#define SHADOW_CPAK_PHASE_PREPARING 1
#define SHADOW_CPAK_PHASE_ACTIVE 2
#define SHADOW_CPAK_PHASE_RESTORING 3
#define SHADOW_CPAK_IO_CHUNK 1024
#define SHADOW_CPAK_BANK_SIZE 32768
#define SHADOW_CPAK_STATE_MAGIC 0x5343504B
#define SHADOW_CPAK_SERIAL_SIZE CPAKFS_SERIAL_SIZE

typedef struct {
    uint32_t magic;
    uint8_t phase;
    uint8_t controller;
    uint8_t initializing;
    uint8_t reserved;
    char game_code[4];
    uint8_t original_serial[SHADOW_CPAK_SERIAL_SIZE];
} shadow_cpak_state_t;

static path_t *get_state_path(const char *storage_prefix, const char *filename) {
    path_t *path = path_init(storage_prefix, SHADOW_CPAK_STATE_DIRECTORY);
    path_push(path, (char *)filename);
    return path;
}

static void get_game_pak_path(const char *storage_prefix, const char game_code[4], path_t **out_path) {
    char filename[24];
    bool safe_name = true;
    for (size_t index = 0; index < 4; index++) {
        unsigned char value = (unsigned char)game_code[index];
        safe_name = safe_name &&
            ((value >= 'A' && value <= 'Z') ||
             (value >= 'a' && value <= 'z') ||
             (value >= '0' && value <= '9') ||
             value == '-' || value == '_');
    }
    if (safe_name) {
        snprintf(filename, sizeof(filename), "%.4s.pak", game_code);
    } else {
        snprintf(
            filename,
            sizeof(filename),
            "%02X%02X%02X%02X.pak",
            (unsigned char)game_code[0],
            (unsigned char)game_code[1],
            (unsigned char)game_code[2],
            (unsigned char)game_code[3]
        );
    }
    *out_path = path_init(storage_prefix, SHADOW_CPAK_DIRECTORY);
    path_push(*out_path, filename);
}

static bool copy_file_replace(
    const char *source,
    const char *destination,
    shadow_cpak_progress_callback_t progress,
    const char *operation
) {
    FILE *input = fopen(source, "rb");
    if (!input) {
        return false;
    }

    FILE *output = fopen(destination, "wb");
    if (!output) {
        fclose(input);
        return false;
    }

    uint8_t buffer[SHADOW_CPAK_IO_CHUNK];
    int64_t total_size = file_get_size((char *)source);
    int64_t copied = 0;
    bool ok = true;
    while (true) {
        size_t count = fread(buffer, 1, sizeof(buffer), input);
        if (count > 0 && fwrite(buffer, 1, count, output) != count) {
            ok = false;
            break;
        }
        if (count < sizeof(buffer)) {
            ok = !ferror(input);
            break;
        }
        copied += (int64_t)count;
        if (progress && total_size > 0) {
            progress((float)copied / (float)total_size, operation);
        }
    }

    if (fclose(output) != 0) {
        ok = false;
    }
    fclose(input);
    if (ok && progress) {
        progress(1.0f, operation);
    }
    if (!ok) {
        remove(destination);
    }
    return ok;
}

static bool copy_file_transactional(
    const char *source,
    const char *destination,
    const char *temporary,
    const char *backup,
    const char *completed,
    shadow_cpak_progress_callback_t progress,
    const char *operation
) {
    if (!copy_file_replace(source, temporary, progress, operation)) {
        return false;
    }

    if (file_get_size((char *)temporary) != file_get_size((char *)source)) {
        remove(temporary);
        return false;
    }

    bool had_backup = file_exists((char *)backup);
    if (had_backup &&
        !file_exists((char *)completed) &&
        file_get_size((char *)backup) != file_get_size((char *)source)) {
        if (remove(backup) != 0 && errno != ENOENT) {
            remove(temporary);
            return false;
        }
        had_backup = false;
    }
    if (file_exists((char *)completed)) {
        if (remove(backup) != 0 && errno != ENOENT) {
            remove(temporary);
            return false;
        }
        if (remove(completed) != 0 && errno != ENOENT) {
            remove(temporary);
            return false;
        }
        had_backup = false;
    }
    if (had_backup) {
        if (remove(destination) != 0 && errno != ENOENT) {
            remove(temporary);
            return false;
        }
        if (!copy_file_replace(backup, destination, NULL, NULL)) {
            remove(temporary);
            return false;
        }
    }

    bool had_destination = file_exists((char *)destination);
    if (had_destination && !had_backup &&
        !copy_file_replace(destination, backup, NULL, NULL)) {
        remove(temporary);
        return false;
    }
    if (remove(destination) != 0 && errno != ENOENT) {
        remove(temporary);
        remove(backup);
        return false;
    }

    bool restored = copy_file_replace(temporary, destination, NULL, NULL);
    remove(temporary);
    if (!restored && had_destination) {
        remove(destination);
        restored = copy_file_replace(backup, destination, NULL, NULL);
        return false;
    }
    if (!restored) {
        return false;
    }

    FILE *completed_file = fopen(completed, "wb");
    bool completion_saved = completed_file &&
        fwrite("1", 1, 1, completed_file) == 1;
    if (completed_file && fclose(completed_file) != 0) {
        completion_saved = false;
    }
    if (!completion_saved) {
        remove(completed);
        remove(destination);
        if (copy_file_replace(backup, destination, NULL, NULL)) {
            return false;
        }
        return false;
    }

    if (remove(backup) != 0 && errno != ENOENT) {
        return false;
    }
    if (remove(completed) != 0 && errno != ENOENT) {
        return false;
    }
    return true;
}

static int probe_banks_preserving_label(unsigned int controller_port) {
    uint8_t bank_zero_label[32];
    if (cpak_read(
        (joypad_port_t)controller_port,
        0,
        0,
        bank_zero_label,
        sizeof(bank_zero_label)
    ) != sizeof(bank_zero_label)) {
        return -1;
    }

    int banks = cpak_probe_banks(controller_port);
    if (banks < 1) {
        return banks;
    }

    uint8_t probed_bank_zero_label[32];
    if (cpak_read(
        (joypad_port_t)controller_port,
        0,
        0,
        probed_bank_zero_label,
        sizeof(probed_bank_zero_label)
    ) != sizeof(probed_bank_zero_label)) {
        return -1;
    }
    if (memcmp(
        bank_zero_label,
        probed_bank_zero_label,
        sizeof(bank_zero_label)
    ) != 0 &&
        cpak_write(
            (joypad_port_t)controller_port,
            0,
            0,
            bank_zero_label,
            sizeof(bank_zero_label)
        ) != sizeof(bank_zero_label)) {
        return -1;
    }
    return banks;
}

static bool backup_physical(
    const char *destination,
    unsigned int controller_port,
    const uint8_t expected_serial[SHADOW_CPAK_SERIAL_SIZE],
    shadow_cpak_progress_callback_t progress,
    const char *operation
) {
    int banks = probe_banks_preserving_label(controller_port);
    if (banks < 1) {
        return false;
    }

    FILE *output = fopen(destination, "wb");
    if (!output) {
        return false;
    }

    uint8_t buffer[SHADOW_CPAK_IO_CHUNK];
    size_t copied = 0;
    size_t total_size = (size_t)banks * SHADOW_CPAK_BANK_SIZE;
    bool ok = true;
    for (int bank = 0; bank < banks && ok; bank++) {
        for (uint32_t address = 0; address < SHADOW_CPAK_BANK_SIZE && ok; address += sizeof(buffer)) {
            uint8_t live_serial[SHADOW_CPAK_SERIAL_SIZE];
            if (cpakfs_get_serial((joypad_port_t)controller_port, live_serial) != 0 ||
                memcmp(live_serial, expected_serial, SHADOW_CPAK_SERIAL_SIZE) != 0 ||
                cpak_read(
                (joypad_port_t)controller_port,
                (uint8_t)bank,
                (uint16_t)address,
                buffer,
                sizeof(buffer)
            ) != sizeof(buffer) ||
                cpakfs_get_serial((joypad_port_t)controller_port, live_serial) != 0 ||
                memcmp(live_serial, expected_serial, SHADOW_CPAK_SERIAL_SIZE) != 0 ||
                fwrite(buffer, 1, sizeof(buffer), output) != sizeof(buffer)) {
                ok = false;
            }
            copied += sizeof(buffer);
            if (progress) {
                progress((float)copied / (float)total_size, operation);
            }
        }
    }

    if (fclose(output) != 0) {
        ok = false;
    }
    if (!ok) {
        remove(destination);
    }
    return ok;
}

static bool restore_different_chunks(
    const char *current_file,
    const char *desired_file,
    unsigned int controller_port,
    const uint8_t expected_serial[SHADOW_CPAK_SERIAL_SIZE],
    shadow_cpak_progress_callback_t progress,
    const char *operation
) {
    int banks = probe_banks_preserving_label(controller_port);
    if (banks < 1) {
        return false;
    }

    int64_t expected_size = (int64_t)banks * SHADOW_CPAK_BANK_SIZE;
    if (file_get_size((char *)current_file) != expected_size ||
        file_get_size((char *)desired_file) != expected_size) {
        return false;
    }

    static const uint16_t serial_offsets[] = {0x20, 0x60, 0x80, 0xC0};
    uint8_t live_serial_sectors[4][32];
    if (expected_serial) {
        uint8_t live_serial[SHADOW_CPAK_SERIAL_SIZE];
        if (cpakfs_get_serial((joypad_port_t)controller_port, live_serial) != 0 ||
            memcmp(live_serial, expected_serial, SHADOW_CPAK_SERIAL_SIZE) != 0) {
            return false;
        }
        for (size_t index = 0;
             index < sizeof(serial_offsets) / sizeof(serial_offsets[0]);
             index++) {
            if (cpak_read(
                (joypad_port_t)controller_port,
                0,
                serial_offsets[index],
                live_serial_sectors[index],
                sizeof(live_serial_sectors[index])
            ) != sizeof(live_serial_sectors[index])) {
                return false;
            }
        }
    }

    FILE *current = fopen(current_file, "rb");
    FILE *desired = fopen(desired_file, "rb");
    if (!current || !desired) {
        if (current) fclose(current);
        if (desired) fclose(desired);
        return false;
    }

    uint8_t current_buffer[SHADOW_CPAK_IO_CHUNK];
    uint8_t desired_buffer[SHADOW_CPAK_IO_CHUNK];
    size_t processed = 0;
    bool ok = true;
    for (int bank = 0; bank < banks && ok; bank++) {
        for (uint32_t address = 0; address < SHADOW_CPAK_BANK_SIZE && ok; address += sizeof(current_buffer)) {
            if (fread(current_buffer, 1, sizeof(current_buffer), current) != sizeof(current_buffer) ||
                fread(desired_buffer, 1, sizeof(desired_buffer), desired) != sizeof(desired_buffer)) {
                ok = false;
                break;
            }
            if (expected_serial && bank == 0) {
                for (size_t index = 0;
                     index < sizeof(serial_offsets) / sizeof(serial_offsets[0]);
                     index++) {
                    uint16_t serial_offset = serial_offsets[index];
                    if (serial_offset >= address &&
                        serial_offset + 32 <= address + sizeof(current_buffer)) {
                        memcpy(
                            desired_buffer + (serial_offset - address),
                            live_serial_sectors[index],
                            32
                        );
                    }
                }
            }
            processed += sizeof(current_buffer);
            if (memcmp(current_buffer, desired_buffer, sizeof(current_buffer)) == 0) {
                if (progress) {
                    progress((float)processed / (float)expected_size, operation);
                }
                continue;
            }
            if (expected_serial) {
                uint8_t live_serial[SHADOW_CPAK_SERIAL_SIZE];
                if (cpakfs_get_serial((joypad_port_t)controller_port, live_serial) != 0 ||
                    memcmp(live_serial, expected_serial, SHADOW_CPAK_SERIAL_SIZE) != 0) {
                    ok = false;
                    break;
                }
            }
            if (cpak_write(
                (joypad_port_t)controller_port,
                (uint8_t)bank,
                (uint16_t)address,
                desired_buffer,
                sizeof(desired_buffer)
            ) != sizeof(desired_buffer)) {
                ok = false;
            }
            if (progress) {
                progress((float)processed / (float)expected_size, operation);
            }
        }
    }

    fclose(current);
    fclose(desired);
    return ok;
}

static bool current_pak_matches(
    unsigned int controller_port,
    const uint8_t original_serial[SHADOW_CPAK_SERIAL_SIZE]
) {
    uint8_t serial[SHADOW_CPAK_SERIAL_SIZE];
    if (cpakfs_get_serial((joypad_port_t)controller_port, serial) != 0) {
        return false;
    }
    return memcmp(serial, original_serial, SHADOW_CPAK_SERIAL_SIZE) == 0;
}

static bool save_state_file(
    path_t *path,
    int phase,
    unsigned int controller_port,
    const char game_code[4],
    bool initializing,
    const uint8_t original_serial[SHADOW_CPAK_SERIAL_SIZE]
) {
    shadow_cpak_state_t state = {
        .magic = SHADOW_CPAK_STATE_MAGIC,
        .phase = (uint8_t)phase,
        .controller = (uint8_t)controller_port,
        .initializing = initializing ? 1 : 0,
    };
    memcpy(state.game_code, game_code, 4);
    memcpy(state.original_serial, original_serial, sizeof(state.original_serial));

    FILE *file = fopen(path_get(path), "wb");
    bool ok = file && fwrite(&state, 1, sizeof(state), file) == sizeof(state);
    if (file && fclose(file) != 0) ok = false;
    return ok;
}

static bool save_state(
    const char *storage_prefix,
    int phase,
    unsigned int controller_port,
    const char game_code[4],
    bool initializing,
    const uint8_t original_serial[SHADOW_CPAK_SERIAL_SIZE]
) {
    path_t *temporary_path = get_state_path(storage_prefix, "shadow_cpak.tmp");
    path_t *state_path = get_state_path(storage_prefix, SHADOW_CPAK_STATE_FILENAME);
    bool ok = save_state_file(
        temporary_path,
        phase,
        controller_port,
        game_code,
        initializing,
        original_serial
    ) &&
        copy_file_replace(path_get(temporary_path), path_get(state_path), NULL, NULL);
    path_free(temporary_path);
    path_free(state_path);
    return ok;
}

static bool load_state_file(path_t *path, int *phase, unsigned int *controller_port,
                            char game_code[5], bool *initializing,
                            uint8_t original_serial[SHADOW_CPAK_SERIAL_SIZE]) {
    shadow_cpak_state_t state;
    FILE *file = fopen(path_get(path), "rb");
    bool ok = file && fread(&state, 1, sizeof(state), file) == sizeof(state);
    if (file && fclose(file) != 0) ok = false;
    ok = ok &&
        state.magic == SHADOW_CPAK_STATE_MAGIC &&
        (state.phase == SHADOW_CPAK_PHASE_PREPARING ||
         state.phase == SHADOW_CPAK_PHASE_ACTIVE ||
         state.phase == SHADOW_CPAK_PHASE_RESTORING) &&
        state.controller < JOYPAD_PORT_COUNT &&
        state.initializing <= 1;
    if (ok) {
        *phase = state.phase;
        *controller_port = state.controller;
        memcpy(game_code, state.game_code, 4);
        game_code[4] = '\0';
        *initializing = state.initializing != 0;
        memcpy(original_serial, state.original_serial, SHADOW_CPAK_SERIAL_SIZE);
    }
    return ok;
}

static bool load_state(
    const char *storage_prefix,
    int *phase,
    unsigned int *controller_port,
    char game_code[5],
    bool *initializing,
    uint8_t original_serial[SHADOW_CPAK_SERIAL_SIZE]
) {
    path_t *temporary_path = get_state_path(storage_prefix, "shadow_cpak.tmp");
    if (load_state_file(
        temporary_path,
        phase,
        controller_port,
        game_code,
        initializing,
        original_serial
    )) {
        path_free(temporary_path);
        return true;
    }
    path_free(temporary_path);

    path_t *state_path = get_state_path(storage_prefix, SHADOW_CPAK_STATE_FILENAME);
    bool ok = load_state_file(
        state_path,
        phase,
        controller_port,
        game_code,
        initializing,
        original_serial
    );
    path_free(state_path);
    return ok;
}

bool shadow_cpak_recovery_pending(const char *storage_prefix) {
    path_t *state_path = get_state_path(storage_prefix, SHADOW_CPAK_STATE_FILENAME);
    path_t *temporary_path = get_state_path(storage_prefix, "shadow_cpak.tmp");
    struct stat state_stat;
    struct stat temporary_stat;
    bool state_missing = stat(path_get(state_path), &state_stat) != 0 && errno == ENOENT;
    bool temporary_missing = stat(path_get(temporary_path), &temporary_stat) != 0 &&
        errno == ENOENT;
    bool exists = !state_missing || !temporary_missing;
    path_free(state_path);
    path_free(temporary_path);
    return exists;
}

static bool clear_state(const char *storage_prefix) {
    struct stat stat_result;
    path_t *path = get_state_path(storage_prefix, SHADOW_CPAK_STATE_FILENAME);
    remove(path_get(path));
    bool cleared = stat(path_get(path), &stat_result) != 0 && errno == ENOENT;
    path_free(path);
    if (!cleared) {
        return false;
    }
    path = get_state_path(storage_prefix, "shadow_cpak.tmp");
    remove(path_get(path));
    cleared = stat(path_get(path), &stat_result) != 0 && errno == ENOENT;
    path_free(path);
    return cleared;
}

shadow_cpak_err_t shadow_cpak_prepare(
    const char *storage_prefix,
    const char game_code[4],
    unsigned int controller_port,
    shadow_cpak_progress_callback_t progress
) {
    if (!game_code || controller_port >= JOYPAD_PORT_COUNT) {
        return SHADOW_CPAK_ERR_ARGS;
    }
    if (shadow_cpak_recovery_pending(storage_prefix)) {
        return SHADOW_CPAK_ERR_STATE;
    }

    joypad_poll();
    if (!has_cpak(controller_port)) {
        return SHADOW_CPAK_ERR_NO_PAK;
    }

    path_t *shadow_directory = path_init(storage_prefix, SHADOW_CPAK_DIRECTORY);
    if (directory_create(path_get(shadow_directory))) {
        path_free(shadow_directory);
        return SHADOW_CPAK_ERR_IO;
    }
    path_free(shadow_directory);

    path_t *shadow_path;
    path_t *backup_path = get_state_path(storage_prefix, SHADOW_CPAK_BACKUP_FILENAME);
    path_t *pending_path = get_state_path(storage_prefix, SHADOW_CPAK_PENDING_FILENAME);
    get_game_pak_path(storage_prefix, game_code, &shadow_path);
    bool initializing = !file_exists(path_get(shadow_path));
    uint8_t original_serial[SHADOW_CPAK_SERIAL_SIZE];
    uint8_t backup_serial[SHADOW_CPAK_SERIAL_SIZE];

    struct stat pending_stat;
    if ((remove(path_get(pending_path)) != 0 && errno != ENOENT) ||
        stat(path_get(pending_path), &pending_stat) == 0 ||
        errno != ENOENT) {
        path_free(shadow_path);
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_ERR_IO;
    }

    if (cpakfs_get_serial((joypad_port_t)controller_port, original_serial) != 0) {
        path_free(shadow_path);
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_ERR_IO;
    }
    if (cpakfs_serial_is_generic(original_serial)) {
        path_free(shadow_path);
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_ERR_GENERIC_SERIAL;
    }
    if (!backup_physical(
        path_get(backup_path),
        controller_port,
        original_serial,
        progress,
        "Backing up physical C-Pak"
    )) {
        path_free(shadow_path);
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_ERR_IO;
    }
    int64_t shadow_size = file_get_size(path_get(shadow_path));
    int64_t backup_size = file_get_size(path_get(backup_path));
    if (!initializing && shadow_size != backup_size) {
        if (remove(path_get(shadow_path)) != 0 ||
            file_exists(path_get(shadow_path))) {
            path_free(shadow_path);
            path_free(backup_path);
            path_free(pending_path);
            return SHADOW_CPAK_ERR_IO;
        }
        initializing = true;
    }
    if (cpakfs_get_serial((joypad_port_t)controller_port, backup_serial) != 0 ||
        memcmp(original_serial, backup_serial, SHADOW_CPAK_SERIAL_SIZE) != 0) {
        path_free(shadow_path);
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_ERR_PAK_MISMATCH;
    }
    if (!save_state(
        storage_prefix,
        SHADOW_CPAK_PHASE_PREPARING,
        controller_port,
        game_code,
        initializing,
        original_serial
    )) {
        path_free(shadow_path);
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_ERR_IO;
    }

    bool swapped = true;
    if (!file_exists(path_get(shadow_path))) {
        swapped = copy_file_replace(
            path_get(backup_path),
            path_get(shadow_path),
            progress,
            "Creating Shadow C-Pak"
        );
    } else if (swapped) {
        swapped = restore_different_chunks(
            path_get(backup_path),
            path_get(shadow_path),
            controller_port,
            original_serial,
            progress,
            "Loading Shadow C-Pak"
        );
    }
    if (swapped && !current_pak_matches(
        controller_port,
        original_serial
    )) {
        swapped = false;
    }
    if (!swapped ||
        !save_state(
            storage_prefix,
            SHADOW_CPAK_PHASE_ACTIVE,
            controller_port,
            game_code,
            false,
            original_serial
        )) {
        bool restored = save_state(
            storage_prefix,
            SHADOW_CPAK_PHASE_RESTORING,
            controller_port,
            game_code,
            initializing,
            original_serial
        ) &&
            current_pak_matches(
                controller_port,
                original_serial
            ) &&
            backup_physical(
                path_get(pending_path),
                controller_port,
                original_serial,
                progress,
                "Reading C-Pak"
            ) &&
            restore_different_chunks(
                path_get(pending_path),
                path_get(backup_path),
                controller_port,
                original_serial,
                progress,
                "Restoring original C-Pak"
            );
        bool cleaned = restored && clear_state(storage_prefix);
        if (initializing && cleaned) {
            remove(path_get(shadow_path));
        }
        path_free(shadow_path);
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_ERR_IO;
    }

    path_free(shadow_path);
    path_free(backup_path);
    path_free(pending_path);
    return SHADOW_CPAK_OK;
}

shadow_cpak_err_t shadow_cpak_finish(
    const char *storage_prefix,
    shadow_cpak_progress_callback_t progress
) {
    int phase = 0;
    unsigned int controller_port = 0;
    char game_code[5] = {0};
    bool initializing = false;
    uint8_t original_serial[SHADOW_CPAK_SERIAL_SIZE];
    if (!load_state(
        storage_prefix,
        &phase,
        &controller_port,
        game_code,
        &initializing,
        original_serial
    )) {
        if (shadow_cpak_recovery_pending(storage_prefix)) {
            return SHADOW_CPAK_ERR_STATE;
        }
        path_t *backup_path = get_state_path(storage_prefix, SHADOW_CPAK_BACKUP_FILENAME);
        path_t *pending_path = get_state_path(storage_prefix, SHADOW_CPAK_PENDING_FILENAME);
        remove(path_get(backup_path));
        remove(path_get(pending_path));
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_OK;
    }

    joypad_poll();
    if (!has_cpak(controller_port)) {
        return SHADOW_CPAK_ERR_RECOVERY_NO_PAK;
    }
    if (!current_pak_matches(controller_port, original_serial)) {
        return SHADOW_CPAK_ERR_PAK_MISMATCH;
    }

    path_t *shadow_path;
    path_t *backup_path = get_state_path(storage_prefix, SHADOW_CPAK_BACKUP_FILENAME);
    get_game_pak_path(storage_prefix, game_code, &shadow_path);
    path_t *pending_path = get_state_path(storage_prefix, SHADOW_CPAK_PENDING_FILENAME);
    bool saved_shadow = true;
    if (phase == SHADOW_CPAK_PHASE_ACTIVE) {
        saved_shadow = backup_physical(
            path_get(pending_path),
            controller_port,
            original_serial,
            progress,
            "Reading C-Pak"
        );
        if (saved_shadow) {
            path_t *temporary_path = get_state_path(
                storage_prefix,
                "shadow_cpak_shadow.tmp"
            );
            path_t *backup_shadow_path = get_state_path(
                storage_prefix,
                "shadow_cpak_shadow.bak"
            );
            path_t *completed_shadow_path = get_state_path(
                storage_prefix,
                "shadow_cpak_shadow.done"
            );
            saved_shadow = copy_file_transactional(
                path_get(pending_path),
                path_get(shadow_path),
                path_get(temporary_path),
                path_get(backup_shadow_path),
                path_get(completed_shadow_path),
                progress,
                "Writing Shadow C-Pak"
            );
            path_free(temporary_path);
            path_free(backup_shadow_path);
            path_free(completed_shadow_path);
        }
        if (saved_shadow &&
            !save_state(
                storage_prefix,
                SHADOW_CPAK_PHASE_RESTORING,
                controller_port,
                (const char *)game_code,
                false,
                original_serial
            )) {
            saved_shadow = false;
        }
    }

    if (phase == SHADOW_CPAK_PHASE_PREPARING) {
        saved_shadow = backup_physical(
            path_get(pending_path),
            controller_port,
            original_serial,
            progress,
            "Reading C-Pak"
        );
        if (saved_shadow &&
            !save_state(
                storage_prefix,
                SHADOW_CPAK_PHASE_RESTORING,
                controller_port,
                (const char *)game_code,
                initializing,
                original_serial
            )) {
            saved_shadow = false;
        }
    }

    if (phase == SHADOW_CPAK_PHASE_RESTORING) {
        saved_shadow = backup_physical(
            path_get(pending_path),
            controller_port,
            original_serial,
            progress,
            "Reading C-Pak"
        );
    }

    bool restored = saved_shadow &&
        restore_different_chunks(
            path_get(pending_path),
            path_get(backup_path),
            controller_port,
            original_serial,
            progress,
            "Restoring original C-Pak"
        );
    if (!restored) {
        path_free(shadow_path);
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_ERR_IO;
    }

    if (!clear_state(storage_prefix)) {
        path_free(shadow_path);
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_ERR_IO;
    }
    if (initializing) {
        remove(path_get(shadow_path));
    }
    remove(path_get(backup_path));
    remove(path_get(pending_path));
    path_free(shadow_path);
    path_free(backup_path);
    path_free(pending_path);
    return SHADOW_CPAK_OK;
}

shadow_cpak_err_t shadow_cpak_cancel(
    const char *storage_prefix,
    shadow_cpak_progress_callback_t progress
) {
    int phase = 0;
    unsigned int controller_port = 0;
    char game_code[5] = {0};
    bool initializing = false;
    uint8_t original_serial[SHADOW_CPAK_SERIAL_SIZE];
    if (!load_state(
        storage_prefix,
        &phase,
        &controller_port,
        game_code,
        &initializing,
        original_serial
    )) {
        return shadow_cpak_recovery_pending(storage_prefix)
            ? SHADOW_CPAK_ERR_STATE
            : SHADOW_CPAK_OK;
    }

    joypad_poll();
    if (!has_cpak(controller_port)) {
        return SHADOW_CPAK_ERR_RECOVERY_NO_PAK;
    }
    if (!current_pak_matches(controller_port, original_serial)) {
        return SHADOW_CPAK_ERR_PAK_MISMATCH;
    }

    path_t *backup_path = get_state_path(storage_prefix, SHADOW_CPAK_BACKUP_FILENAME);
    path_t *pending_path = get_state_path(storage_prefix, SHADOW_CPAK_PENDING_FILENAME);
    bool restored = backup_physical(
            path_get(pending_path),
            controller_port,
            original_serial,
            progress,
            "Reading C-Pak"
        ) &&
        save_state(
            storage_prefix,
            SHADOW_CPAK_PHASE_RESTORING,
            controller_port,
            game_code,
            initializing,
            original_serial
        ) &&
        restore_different_chunks(
            path_get(pending_path),
            path_get(backup_path),
            controller_port,
            original_serial,
            progress,
            "Restoring original C-Pak"
        );
    if (restored && clear_state(storage_prefix)) {
        remove(path_get(backup_path));
        remove(path_get(pending_path));
        path_free(backup_path);
        path_free(pending_path);
        return SHADOW_CPAK_OK;
    }
    path_free(backup_path);
    path_free(pending_path);
    return SHADOW_CPAK_ERR_IO;
}

shadow_cpak_err_t shadow_cpak_abandon(const char *storage_prefix) {
    if (!clear_state(storage_prefix)) {
        return SHADOW_CPAK_ERR_STATE;
    }

    const char *filenames[] = {
        SHADOW_CPAK_BACKUP_FILENAME,
        SHADOW_CPAK_PENDING_FILENAME,
        "shadow_cpak_shadow.tmp",
        "shadow_cpak_shadow.bak",
        "shadow_cpak_shadow.done",
    };
    for (size_t index = 0;
         index < sizeof(filenames) / sizeof(filenames[0]);
         index++) {
        path_t *path = get_state_path(storage_prefix, filenames[index]);
        if (remove(path_get(path)) != 0 && errno != ENOENT) {
            path_free(path);
            return SHADOW_CPAK_ERR_IO;
        }
        path_free(path);
    }
    return SHADOW_CPAK_OK;
}

char *shadow_cpak_error_message(shadow_cpak_err_t error) {
    switch (error) {
        case SHADOW_CPAK_OK: return "Shadow Controller Pak OK";
        case SHADOW_CPAK_ERR_NO_PAK: return "No Controller Pak in configured physical controller port";
        case SHADOW_CPAK_ERR_RECOVERY_NO_PAK:
            return "Insert the original Controller Pak\n"
                   "in Controller 1, then press A to retry.";
        case SHADOW_CPAK_ERR_STATE: return "Shadow Controller Pak recovery state is invalid";
        case SHADOW_CPAK_ERR_PAK_MISMATCH: return "Insert the Controller Pak used for the pending recovery";
        case SHADOW_CPAK_ERR_GENERIC_SERIAL:
            return "This Controller Pak has a legacy serial\nRepair it in Controller Pak Manager";
        case SHADOW_CPAK_ERR_ALLOC: return "Not enough memory for Shadow Controller Pak";
        case SHADOW_CPAK_ERR_ARGS: return "Invalid Shadow Controller Pak configuration";
        default: return "Shadow Controller Pak I/O failed";
    }
}
