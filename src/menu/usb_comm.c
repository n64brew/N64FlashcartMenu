/**
 * @file usb_comm.c
 * @brief USB communication component implementation
 * @ingroup ui_components
 */

// NOTE: This code doesn't implement EverDrive-64 USB protocol.
//       Main use of these functions is to aid menu development
//       (for example replace files on the SD card or reboot menu).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fatfs/ff.h>
#include <usb.h>

#include "sound.h"
#include "usb_comm.h"
#include "utils/utils.h"
#include "views/views.h"

#define MAX_FILE_SIZE   MiB(4)

// File commands (list-dir, stat, get-file, put-file, make-dir, delete, rename, free-space)
//
// These let a USB host manage the files on the SD card while the menu is running.
// Arguments are NUL terminated so paths may contain spaces; numbers are decimal and end with a space.
// A command may be followed by an id of the host's choosing, as in "put-file:1234".
// Every command answers with any data in DATATYPE_RAWBINARY packets, followed by one
// DATATYPE_TEXT packet that repeats the command and id: "put-file:1234:ok\n" or
// "put-file:1234:error:<FatFs result code>\n". Debug output shares the channel, so this
// lets the host tell a reply from other text, and from the reply to an earlier request.

#define MAX_REQUEST_LENGTH (64)
#define MAX_PATH_LENGTH (512)
#define DATA_CHUNK_SIZE (4096) // Small enough to be sent well within the USB write timeout
#define MAX_DELETE_DEPTH (16)

/** @brief The supported USB commands structure. */
typedef struct {
    /** @brief The command identifier. */
    const char *id;

    /** @brief The command operation. */
    void (*op) (menu_t *menu);
} usb_comm_command_t;

/**
 * @brief Get a character from the USB input.
 * 
 * @return int The character read, or -1 if no character is available.
 */
static int usb_comm_get_char (void) {
    unsigned char c;

    if (USBHEADER_GETSIZE(usb_poll()) <= 0) {
        return -1;
    }

    usb_read(&c, sizeof(c));

    return (int) (c);
}

/**
 * @brief Read a string from USB. On error the output remains NUL-terminated.
 * @param allow_nul Allow NUL as an alternate delimiter for command IDs only.
 * @return true on error, false on success.
 */
static bool usb_comm_read_token(char *string, size_t capacity, char end, bool allow_nul) {
    if (!capacity) return true;
    for (size_t i = 0; i < capacity; i++) {
        int c = usb_comm_get_char();
        if (c == end || (allow_nul && c == '\0')) {
            string[i] = '\0';
            return false;
        }
        if (c < 0 || c == '\0' || i == capacity - 1) {
            string[i] = '\0';
            return true;
        }
        string[i] = (char)c;
    }
    return true;
}

static bool usb_comm_read_string(char *string, size_t capacity, char end) {
    return usb_comm_read_token(string, capacity, end, false);
}

/** @brief Parse an unsigned decimal without signs, spaces or overflow. */
static bool usb_comm_parse_number(const char *text, uint64_t *value) {
    if (!*text) return false;
    uint64_t number = 0;
    for (; *text; text++) {
        if (*text < '0' || *text > '9') return false;
        unsigned digit = (unsigned)(*text - '0');
        if (number > (UINT64_MAX - digit) / 10) return false;
        number = number * 10 + digit;
    }
    *value = number;
    return true;
}

/**
 * @brief Send an error message over USB.
 * 
 * @param message The error message.
 */
static void usb_comm_send_error (const char *message) {
    usb_purge();
    usb_write(DATATYPE_TEXT, message, strlen(message));
}

/**
 * @brief Reboot the system.
 * 
 * @param menu Pointer to the menu structure.
 */
static void command_reboot (menu_t *menu) {
    // The uploader overwrites SDRAM (including DFS) before sending this command;
    // stop audio immediately so the mixer stops reading from overwritten ROM data.
    sound_deinit();
    menu->next_mode = MENU_MODE_BOOT;

    menu->boot_params->device_type = BOOT_DEVICE_TYPE_ROM;
    menu->boot_params->tv_type = BOOT_TV_TYPE_PASSTHROUGH;
    menu->boot_params->detect_cic_seed = true;
    menu->boot_params->cheat_list = NULL;
    menu->boot_params->clear_rdram = false;
}

/**
 * @brief Receive a file over USB and save it to the storage.
 * 
 * @param menu Pointer to the menu structure.
 */
static void command_receive_file (menu_t *menu) {
    FILE *f;
    char buffer[256];
    uint8_t data[8192];
    char length[8];

    if (usb_comm_read_token(buffer, sizeof(buffer), ' ', true) || !buffer[0]) {
        return usb_comm_send_error("Invalid path argument\n");
    }

    if (usb_comm_get_char() != '@') {
        return usb_comm_send_error("Invalid argument\n");
    }

    if (usb_comm_read_string(length, sizeof(length), '@')) {
        return usb_comm_send_error("Invalid file length argument\n");
    }

    // Validate the declared length and the available packet bytes before
    // opening the destination: a malformed length or short packet must not truncate it.
    uint64_t declared_length;
    if (!usb_comm_parse_number(length, &declared_length)) {
        return usb_comm_send_error("Invalid file length argument\n");
    }
    if (declared_length > MAX_FILE_SIZE) {
        return usb_comm_send_error("File size too big\n");
    }
    if ((uint64_t)USBHEADER_GETSIZE(usb_poll()) < declared_length + 1) {
        return usb_comm_send_error("Incomplete file data\n");
    }
    if (menu->browser.archive) {
        return usb_comm_send_error("Cannot write while an archive is open\n");
    }

    path_t *path = path_init(menu->storage_prefix, buffer);
    if ((f = fopen(path_get(path), "wb")) == NULL) {
        path_free(path);
        return usb_comm_send_error("Couldn't create file\n");
    }
    setbuf(f, NULL);
    path_free(path);

    size_t remaining = (size_t)declared_length;

    while (remaining > 0) {
        size_t block_size = MIN(remaining, sizeof(data));
        usb_read(data, (int)block_size);
        if (fwrite(data, 1, block_size, f) != block_size) {
            fclose(f);
            return usb_comm_send_error("Couldn't write all required data to the file\n");
        }
        remaining -= block_size;
    }

    if (fclose(f)) {
        return usb_comm_send_error("Couldn't flush data to the file\n");
    }

    if (usb_comm_get_char() != '\0') {
        return usb_comm_send_error("Invalid token at the end of data stream\n");
    }
}

/** @brief The command being handled, with its id if it was given one. */
static char request[MAX_REQUEST_LENGTH];

/**
 * @brief Send the result of a file command.
 *
 * @param result FatFs result code.
 */
static void usb_comm_send_result (FRESULT result) {
    char message[MAX_REQUEST_LENGTH + 32];
    int length = (result == FR_OK)
        ? snprintf(message, sizeof(message), "%s:ok\n", request)
        : snprintf(message, sizeof(message), "%s:error:%d\n", request, (int)result);
    if (length < 0 || (size_t)length >= sizeof(message)) {
        usb_comm_send_error("Couldn't format command result\n");
        return;
    }
    usb_purge();
    usb_write(DATATYPE_TEXT, message, length);
}

/**
 * @brief Read a decimal number, terminated by a space, from the USB input.
 *
 * @param value Pointer to store the number.
 * @return true if the number could not be read, false otherwise.
 */
static bool usb_comm_read_number (uint64_t *value) {
    char buffer[24];
    return usb_comm_read_string(buffer, sizeof(buffer), ' ') ||
        !usb_comm_parse_number(buffer, value);
}

/**
 * @brief Format a directory entry as "attributes size date time name".
 *
 * @param buffer Buffer to store the line.
 * @param capacity Buffer capacity including the terminator.
 * @param info FatFs file information.
 * @return Length of the line, or -1 on truncation/invalid name.
 */
static int format_entry(char *buffer, size_t capacity, const FILINFO *info) {
    if (!capacity || !memchr(info->fname, '\0', sizeof(info->fname))) return -1;
    int length = snprintf(
        buffer, capacity,
        "%u %llu %u %u %s\n",
        (unsigned)info->fattrib,
        (unsigned long long)info->fsize,
        (unsigned)info->fdate,
        (unsigned)info->ftime,
        info->fname
    );
    return length < 0 || (size_t)length >= capacity ? -1 : length;
}

/**
 * @brief List a directory.
 *
 * Arguments: <path>\0. The data is one line for each entry, in the format of format_entry().
 *
 * @param menu Pointer to the menu structure.
 */
static void command_list_dir (menu_t *menu) {
    char path[MAX_PATH_LENGTH];
    char data[DATA_CHUNK_SIZE];
    size_t length = 0;
    DIR dir;
    FILINFO info;

    if (usb_comm_read_string(path, sizeof(path), '\0')) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }
    usb_purge();

    FRESULT result = f_opendir(&dir, path);
    if (result != FR_OK) {
        return usb_comm_send_result(result);
    }

    while (((result = f_readdir(&dir, &info)) == FR_OK) && (info.fname[0] != '\0')) {
        if (length && sizeof(data) - length < sizeof(info.fname) + 64) {
            if (usb_write(DATATYPE_RAWBINARY, data, (int)length) != 1) {
                f_closedir(&dir);
                return;
            }
            length = 0;
        }
        int written = format_entry(data + length, sizeof(data) - length, &info);
        if (written < 0) {
            result = FR_INT_ERR;
            break;
        }
        length += (size_t)written;
    }

    FRESULT close_result = f_closedir(&dir);
    if (result == FR_OK) result = close_result;

    if ((result == FR_OK) && (length > 0) && (usb_write(DATATYPE_RAWBINARY, data, (int)length) != 1)) {
        return;
    }

    usb_comm_send_result(result);
}

/**
 * @brief Get the information about one file or directory.
 *
 * Arguments: <path>\0. The data is one line in the format of format_entry().
 *
 * @param menu Pointer to the menu structure.
 */
static void command_stat (menu_t *menu) {
    char path[MAX_PATH_LENGTH];
    char data[sizeof(((FILINFO *) (NULL))->fname) + 64];
    FILINFO info;

    if (usb_comm_read_string(path, sizeof(path), '\0')) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }
    usb_purge();

    FRESULT result = f_stat(path, &info);
    if (result == FR_OK) {
        int length = format_entry(data, sizeof(data), &info);
        if (length < 0) {
            result = FR_INT_ERR;
        } else if (usb_write(DATATYPE_RAWBINARY, data, (int)length) != 1) {
            return;
        }
    }

    usb_comm_send_result(result);
}

/**
 * @brief Send a part of a file to the USB host.
 *
 * Arguments: <offset> <length> <path>\0. The data is shorter than the length at the end of the file.
 *
 * @param menu Pointer to the menu structure.
 */
static void command_send_file (menu_t *menu) {
    char path[MAX_PATH_LENGTH];
    uint8_t data[DATA_CHUNK_SIZE];
    uint64_t offset;
    uint64_t remaining;
    FIL file;

    if (usb_comm_read_number(&offset) || usb_comm_read_number(&remaining) ||
        (uint64_t)(FSIZE_t)offset != offset) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }
    if (usb_comm_read_string(path, sizeof(path), '\0')) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }
    usb_purge();

    FRESULT result = f_open(&file, path, FA_READ);
    if (result != FR_OK) {
        return usb_comm_send_result(result);
    }

    result = f_lseek(&file, offset);

    while ((result == FR_OK) && (remaining > 0)) {
        UINT block_size = MIN(remaining, sizeof(data));
        UINT bytes_read;
        result = f_read(&file, data, block_size, &bytes_read);
        if ((result != FR_OK) || (bytes_read == 0)) {
            break;
        }
        if (usb_write(DATATYPE_RAWBINARY, data, bytes_read) != 1) {
            f_close(&file);
            return;
        }
        remaining -= bytes_read;
    }

    FRESULT close_result = f_close(&file);

    usb_comm_send_result((result == FR_OK) ? close_result : result);
}

/**
 * @brief Write a part of a file from the USB host.
 *
 * Arguments: <offset> <path>\0, then the data. Offset 0 makes a new file.
 *
 * @param menu Pointer to the menu structure.
 */
static void command_put_file (menu_t *menu) {
    char path[MAX_PATH_LENGTH];
    uint8_t data[DATA_CHUNK_SIZE];
    uint64_t offset;
    FIL file;

    if (usb_comm_read_number(&offset) || (uint64_t)(FSIZE_t)offset != offset) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }
    if (usb_comm_read_string(path, sizeof(path), '\0')) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }

    // FatFs does not prevent changes to an open file, thus no changes are permitted while an archive is open
    if (menu->browser.archive) {
        return usb_comm_send_result(FR_LOCKED);
    }

    // The rest of the packet is the data. Offset 0 starts a new file, anything else continues one.
    size_t remaining = USBHEADER_GETSIZE(usb_poll());
    if ((uint64_t)remaining > (uint64_t)((FSIZE_t)-1) - offset) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }

    FRESULT result = f_open(&file, path, FA_WRITE | ((offset == 0) ? FA_CREATE_ALWAYS : FA_OPEN_EXISTING));
    if (result != FR_OK) {
        return usb_comm_send_result(result);
    }

    result = f_lseek(&file, offset);

    while ((result == FR_OK) && (remaining > 0)) {
        UINT block_size = MIN(remaining, sizeof(data));
        UINT bytes_written;
        usb_read(data, block_size);
        result = f_write(&file, data, block_size, &bytes_written);
        if ((result == FR_OK) && (bytes_written != block_size)) {
            result = FR_DENIED; // The card is full
        }
        remaining -= block_size;
    }

    FRESULT close_result = f_close(&file);

    usb_comm_send_result((result == FR_OK) ? close_result : result);
}

/**
 * @brief Make a directory.
 *
 * Arguments: <path>\0.
 *
 * @param menu Pointer to the menu structure.
 */
static void command_make_dir (menu_t *menu) {
    char path[MAX_PATH_LENGTH];

    if (usb_comm_read_string(path, sizeof(path), '\0')) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }

    FRESULT result = f_mkdir(path);

    menu->browser.reload = true;

    usb_comm_send_result(result);
}

/**
 * @brief Delete a file, or a directory and everything in it.
 *
 * @param path Path to delete, used as a work buffer of MAX_PATH_LENGTH bytes while descending.
 * @param depth Current directory depth.
 * @return FRESULT FatFs result code.
 */
static FRESULT delete_tree (char *path, int depth) {
    DIR dir;
    FILINFO info;

    FRESULT result = f_unlink(path);

    // FR_DENIED: either a directory that is not empty, or a read-only entry
    if ((result != FR_DENIED) || (depth >= MAX_DELETE_DEPTH) || (f_opendir(&dir, path) != FR_OK)) {
        return result;
    }

    size_t length = strlen(path);

    while (((result = f_readdir(&dir, &info)) == FR_OK) && (info.fname[0] != '\0')) {
        size_t name_length = strnlen(info.fname, sizeof(info.fname));
        if (name_length == sizeof(info.fname) ||
            (length + name_length + 2) > MAX_PATH_LENGTH) {
            result = FR_INVALID_NAME;
            break;
        }
        path[length] = '/';
        memcpy(path + length + 1, info.fname, name_length + 1);
        result = delete_tree(path, depth + 1);
        path[length] = '\0';
        if (result != FR_OK) {
            break;
        }
    }

    f_closedir(&dir);

    return (result == FR_OK) ? f_unlink(path) : result;
}

/**
 * @brief Delete a file, or a directory and everything in it.
 *
 * Arguments: <path>\0.
 *
 * @param menu Pointer to the menu structure.
 */
static void command_delete (menu_t *menu) {
    char path[MAX_PATH_LENGTH];

    // An empty path and the root directory are not permitted
    if (usb_comm_read_string(path, sizeof(path), '\0') || (path[strspn(path, "/")] == '\0')) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }

    if (menu->browser.archive) {
        return usb_comm_send_result(FR_LOCKED);
    }

    FRESULT result = delete_tree(path, 0);

    menu->browser.reload = true;

    usb_comm_send_result(result);
}

/**
 * @brief Rename or move a file or directory.
 *
 * Arguments: <old path>\0<new path>\0.
 *
 * @param menu Pointer to the menu structure.
 */
static void command_rename (menu_t *menu) {
    char old_path[MAX_PATH_LENGTH];
    char new_path[MAX_PATH_LENGTH];

    if (usb_comm_read_string(old_path, sizeof(old_path), '\0') ||
        usb_comm_read_string(new_path, sizeof(new_path), '\0')) {
        return usb_comm_send_result(FR_INVALID_PARAMETER);
    }

    if (menu->browser.archive) {
        return usb_comm_send_result(FR_LOCKED);
    }

    FRESULT result = f_rename(old_path, new_path);

    menu->browser.reload = true;

    usb_comm_send_result(result);
}

/**
 * @brief Get the size of the SD card and the free space.
 *
 * The data is one line: "<total bytes> <free bytes>".
 *
 * @param menu Pointer to the menu structure.
 */
static void command_free_space (menu_t *menu) {
    char data[64];
    FATFS *fs;
    DWORD free_clusters;

    usb_purge();

    FRESULT result = f_getfree("", &free_clusters, &fs);
    if (result == FR_OK && (!fs || fs->n_fatent < 2 || free_clusters > fs->n_fatent - 2)) {
        result = FR_INT_ERR;
    }
    if (result == FR_OK) {
        uint64_t cluster_size = (uint64_t) (fs->csize) * FF_MAX_SS;
        int length = snprintf(
            data, sizeof(data),
            "%llu %llu\n",
            (unsigned long long) ((fs->n_fatent - 2) * cluster_size),
            (unsigned long long) (free_clusters * cluster_size)
        );
        if (length < 0 || (size_t)length >= sizeof(data)) {
            result = FR_INT_ERR;
        } else if (usb_write(DATATYPE_RAWBINARY, data, (int)length) != 1) {
            return;
        }
    }

    usb_comm_send_result(result);
}

static usb_comm_command_t commands[] = {
    { .id = "reboot", .op = command_reboot },
    { .id = "send-file", .op = command_receive_file }, // Note that this is a crossover with the `id` related to the PC commands.
    { .id = "list-dir", .op = command_list_dir },
    { .id = "stat", .op = command_stat },
    { .id = "get-file", .op = command_send_file },
    { .id = "put-file", .op = command_put_file },
    { .id = "make-dir", .op = command_make_dir },
    { .id = "delete", .op = command_delete },
    { .id = "rename", .op = command_rename },
    { .id = "free-space", .op = command_free_space },
    { .id = NULL },
};

/**
 * @brief Poll the USB input for commands.
 * 
 * @param menu Pointer to the menu structure.
 */
void usb_comm_poll (menu_t *menu) {
    uint32_t header = usb_poll();

    if (USBHEADER_GETTYPE(header) != DATATYPE_TEXT) {
        usb_purge();
        return;
    }

    if (USBHEADER_GETSIZE(header) > 0) {
        if (usb_comm_read_token(request, sizeof(request), ' ', true)) {
            usb_comm_send_error("Command id too long\n");
        } else {
            usb_comm_command_t *cmd = commands;

            // The command ends at the ':' that starts an optional request id
            size_t cmd_id_length = strcspn(request, ":");

            while (cmd->id != NULL) {
                if ((strlen(cmd->id) == cmd_id_length) && (strncmp(cmd->id, request, cmd_id_length) == 0)) {
                    cmd->op(menu);
                    break;
                }
                cmd++;
            }

            usb_purge();

            if (cmd->id == NULL) {
                usb_comm_send_error("Unknown command\n");
            }
        }
    }
}
