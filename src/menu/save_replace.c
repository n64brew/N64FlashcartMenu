#include <stdbool.h>
#include <fatfs/ff.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "save_replace.h"

// FatFs can report a full disk as FR_OK with a short write.
static bool stage_save (FIL *output, const char *source) {
    FIL input;
    if (f_open(&input, source, FA_READ) != FR_OK) {
        return false;
    }

    unsigned char buffer[1024];
    FSIZE_t remaining = f_size(&input);
    while (remaining) {
        UINT size = remaining < sizeof(buffer) ? (UINT)remaining : sizeof(buffer);
        UINT bytes;
        if (f_read(&input, buffer, size, &bytes) != FR_OK || bytes != size ||
            f_write(output, buffer, size, &bytes) != FR_OK || bytes != size) {
            break;
        }
        remaining -= size;
    }
    return f_close(&input) == FR_OK && remaining == 0;
}

static bool find_backup (char *path, size_t directory, const char *name) {
    const char *dot = strrchr(name, '.');
    size_t base = dot ? (size_t)(dot - name) : strlen(name);
    for (int n = 1; n <= 999; n++) {
        char suffix[24];
        int length = snprintf(suffix, sizeof(suffix), " (backup %d).sav", n);
        // Both FatFs and dir_t expose 255 bytes plus the terminator.
        size_t limit = SAVE_NAME_BYTES - 1 - length;
        if (base > limit) {
            base = limit;
            while (base && ((unsigned char)name[base] & 0xc0) == 0x80) {
                base--;
            }
        }
        memcpy(path + directory, name, base);
        strcpy(path + directory + base, suffix);
        FRESULT result = f_stat(path, NULL);
        if (result != FR_OK) {
            return result == FR_NO_FILE;
        }
    }
    return false;
}

char *save_replace (const char *source, const char *target, size_t entries, char backup_name[SAVE_NAME_BYTES]) {
    backup_name[0] = 0;
    FILINFO info;
    FRESULT status = f_stat(target, &info);
    bool existing = status == FR_OK;
    if ((existing && (info.fattrib & (AM_DIR | AM_RDO))) || (!existing && status != FR_NO_FILE)) {
        return "Can't access the current save";
    }
    if (existing && entries >= SAVE_PICKER_MAX_ENTRIES) {
        return "Move some saves out of this folder\nto make room for a backup";
    }

    const char *slash = strrchr(target, '/');
    size_t directory = slash ? (size_t)(slash + 1 - target) : 0;
    char *temporary = malloc(2 * (directory + SAVE_NAME_BYTES));
    if (!temporary) {
        return "Not enough memory to replace the save";
    }
    char *backup = temporary + directory + SAVE_NAME_BYTES;
    memcpy(temporary, target, directory);
    memcpy(backup, target, directory);

    char *error = NULL;
    if (existing && !find_backup(backup, directory, target + directory)) {
        error = "Couldn't find a free backup name";
        goto done;
    }

    FIL output;
    for (int n = 1; n <= 999; n++) {
        snprintf(temporary + directory, SAVE_NAME_BYTES, "save%d.tmp", n);
        status = f_open(&output, temporary, FA_CREATE_NEW | FA_WRITE);
        if (status != FR_EXIST) {
            break;
        }
    }
    if (status != FR_OK) {
        error = "Couldn't create a temporary save";
        goto done;
    }
    bool copied = stage_save(&output, source);
    if (f_close(&output) != FR_OK || !copied) {
        f_unlink(temporary);
        error = "Couldn't copy the selected save";
        goto done;
    }

    // FatFs refuses to rename onto an existing file. Move the whole old
    // save aside so no partially copied backup can appear in the picker.
    bool backup_failed = existing && f_rename(target, backup) != FR_OK;
    if (!backup_failed && f_rename(temporary, target) == FR_OK) {
        if (existing) {
            strcpy(backup_name, backup + directory);
        }
        goto done;
    }

    // FatFs may report a sync error after moving the file, or leave two
    // names sharing one cluster chain. Never unlink either possible alias.
    FRESULT target_status = f_stat(target, NULL);
    FSIZE_t original_size = existing ? info.fsize : 0;
    FRESULT backup_status = existing ? f_stat(backup, &info) : FR_NO_FILE;
    error = "Check the save folder and backups\non a computer before playing.\nDo not delete either copy.";
    if (backup_failed && target_status == FR_OK && backup_status == FR_NO_FILE) {
        error = "Couldn't move the current save to a backup";
    } else if (target_status == FR_NO_FILE && !existing) {
        error = "Couldn't install the selected save";
    } else if (target_status == FR_NO_FILE && backup_status == FR_OK &&
               !(info.fattrib & (AM_DIR | AM_RDO)) && info.fsize == original_size) {
        if (f_rename(backup, target) != FR_OK) {
            error = "Couldn't confirm restore. Check the\nsave and backup before playing.\nDo not delete either copy.";
            goto done;
        }
        error = "Save change failed. Original save restored.";
    } else {
        goto done;
    }
    f_unlink(temporary);

done:
    free(temporary);
    return error;
}
