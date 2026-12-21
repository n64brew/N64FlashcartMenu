/**
 * @file usb_comm.c
 * @brief USB 通信组件实现
 * @ingroup ui_components
 */

// NOTE: 此代码未实现 EverDrive-64 USB 协议。
//       这些函数主要用于辅助菜单开发
//       （例如替换 SD 卡上的文件或重启菜单）。

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fatfs/ff.h>
#include <usb.h>

#include "sound.h"
#include "usb_comm.h"
#include "utils/fs.h"
#include "utils/utils.h"
#include "../boot/hook_blob.h"
#if SC64SS_HOOK_DEV
#include <fatfs/ff.h>
#include <libdragon.h>
#include <errno.h>
#endif

#define MAX_FILE_SIZE   MiB(4)
#define MAX_REQUEST_LENGTH (64)
#define MAX_PATH_LENGTH (512)
#define DATA_CHUNK_SIZE (4096)
#define MAX_DELETE_DEPTH (16)

/** @brief 支持的 USB 命令结构体。 */
typedef struct {
    /** @brief 命令标识符。 */
    const char *id;

    /** @brief 命令操作。 */
    void (*op) (menu_t *menu);
} usb_comm_command_t;

/**
 * @brief 从 USB 输入获取一个字符。
 * 
 * @return int 读取到的字符，若没有可用字符则返回 -1。
 */
static int usb_comm_get_char (void) {
    char c;

    if (USBHEADER_GETSIZE(usb_poll()) <= 0) {
        return -1;
    }

    usb_read(&c, sizeof(c));

    return (int) (c);
}

/**
 * @brief 从 USB 输入读取字符串。
 * 
 * @param string 用于存储字符串的缓冲区。
 * @param length 字符串的最大长度。
 * @param end 表示字符串结束的字符。
 * @return true 表示字符串读取成功，否则为 false。
 */
static bool usb_comm_read_string (char *string, int length, char end) {
    for (int i = 0; i < length; i++) {
        int c = usb_comm_get_char();

        if (c < 0) {
            return true;
        }

        string[i] = (char) (c);

        if (c == '\0' || c == end) {
            string[i] = '\0';
            break;
        }

        if (i == (length - 1)) {
            return true;
        }
    }

    return false;
}

/**
 * @brief 通过 USB 发送错误消息。
 * 
 * @param message 错误消息。
 */
static void usb_comm_send_error (const char *message) {
    usb_purge();
    usb_write(DATATYPE_TEXT, message, strlen(message));
}

/**
 * @brief 重启系统。
 * 
 * @param menu 指向菜单结构体的指针。
 */
static void command_reboot (menu_t *menu) {
    // 上传器在发送此命令前会覆盖 SDRAM（包括 DFS）；
    // 立即停止音频，使混音器停止读取已被覆盖的 ROM 数据。
    sound_deinit();
    menu->next_mode = MENU_MODE_BOOT;

    menu->boot_params->device_type = BOOT_DEVICE_TYPE_ROM;
    menu->boot_params->tv_type = BOOT_TV_TYPE_PASSTHROUGH;
    menu->boot_params->detect_cic_seed = true;
    menu->boot_params->cheat_list = NULL;
    menu->boot_params->clear_rdram = false;
}

/**
 * @brief 通过 USB 接收文件并保存到存储设备。
 * 
 * @param menu 指向菜单结构体的指针。
 */
static void command_receive_file (menu_t *menu) {
    FILE *f;
    char buffer[256];
    uint8_t data[8192];
    char length[8];

    if (usb_comm_read_string(buffer, sizeof(buffer), '@')) {
        return usb_comm_send_error("Invalid path argument\n");
    }

    // NOTE: 路径以 '@'（而非空格）结束，因此包含空格的
    //       文件名也可用；尾部空格会被去除，以兼容发出
    //       "send-file <path> @<len>@<data>" 的发送方。
    for (size_t n = strlen(buffer); (n > 0) && (buffer[n - 1] == ' '); n--) {
        buffer[n - 1] = '\0';
    }

    if (usb_comm_read_string(length, sizeof(length), '@')) {
        return usb_comm_send_error("Invalid file length argument\n");
    }

#if SC64SS_HOOK_DEV
    // SC64SS: 以 '+' 开头的路径会追加到文件，因此开发工具可以分片发送
    // 大于单个负载的文件（大型自制 ROM）；发布构建保持
    // 原有命令不变。
    char *name = buffer;
    const char *mode = "wb";
    if (name[0] == '+') {
        name++;
        mode = "ab";
    }
    path_t *path = path_init(menu->storage_prefix, name);

    if ((f = fopen(path_get(path), mode)) == NULL) {
#else
    path_t *path = path_init(menu->storage_prefix, buffer);

    if ((f = fopen(path_get(path), "wb")) == NULL) {
#endif
        path_free(path);
        return usb_comm_send_error("Couldn't create file\n");
    }
    setbuf(f, NULL);

    int remaining = atoi(length);
    int total = remaining;

    if (remaining > MAX_FILE_SIZE) {
        fclose(f);
        remove(path_get(path));
        path_free(path);
        return usb_comm_send_error("File size too big\n");
    }
    path_free(path);

    // SC64SS: 整个负载先全部读入 RAM，再一次性写入卡中。
    // 当主机在负载的两个片段之间耗时超过一秒时，卡带会丢弃剩余负载，
    // 而一次卡写入就可能耗时这么久（某个下午，启动后的首次写入 256 KiB
    // 花了七秒）；原有循环每写入一个 8 KiB 片段后再请求下一个，
    // 结果会在 usb_read 中等待已经丢失的数据而卡死。
    uint8_t *whole = (remaining > 0) ? malloc(remaining) : NULL;
    if (whole != NULL) {
        for (int offset = 0; offset < total; ) {
            int block_size = MIN(total - offset, (int) sizeof(data));
            usb_read(whole + offset, block_size);
            offset += block_size;
        }
        bool written = (fwrite(whole, 1, total, f) == (size_t) total);
        free(whole);
        if (!written) {
            fclose(f);
            return usb_comm_send_error("Couldn't write all required data to the file\n");
        }
    } else {
        while (remaining > 0) {
            int block_size = MIN(remaining, sizeof(data));
            usb_read(data, block_size);
            if (fwrite(data, 1, block_size, f) != block_size) {
                fclose(f);
                return usb_comm_send_error("Couldn't write all required data to the file\n");
            }
            remaining -= block_size;
        }
    }

    if (fclose(f)) {
        return usb_comm_send_error("Couldn't flush data to the file\n");
    }

    if (usb_comm_get_char() != '\0') {
        return usb_comm_send_error("Invalid token at the end of data stream\n");
    }

    // SC64SS: 发送方在对主机做任何其他操作前会等待这一行：
    // 文件此时才在卡上关闭，如果在此之前断电，会留下
    // 一个 0 字节文件（菜单文件本身曾遇到过这种情况）。
    char done[48];
    snprintf(done, sizeof(done), "push ok %d\n", total);
    usb_write(DATATYPE_TEXT, done, strlen(done));
}

// SC64SS: 通过 USB 从 PC 驱动菜单。
// "ping" 回应 "pong"：菜单已启动并提供 USB 服务。
static void command_ping (menu_t *menu) {
    usb_write(DATATYPE_TEXT, "pong\n", 5);
}

// "load-rom <path>@": 使用为该 ROM 保存的设置（存档状态、hook 布局、金手指）
// 启动卡上该路径的 ROM，无需按 A 键，与自动加载功能在启动时
// 启动的方式相同。路径以 '@' 结束，因此含空格的名称也可用。
extern void view_load_rom_preset (menu_t *menu, path_t *path);

static void command_load_rom (menu_t *menu) {
    char buffer[256];

    if (usb_comm_read_string(buffer, sizeof(buffer), '@')) {
        return usb_comm_send_error("Invalid path argument\n");
    }
    for (size_t n = strlen(buffer); (n > 0) && (buffer[n - 1] == ' '); n--) {
        buffer[n - 1] = '\0';
    }

    path_t *path = path_init(menu->storage_prefix, buffer);

    if (!file_exists(path_get(path))) {
        path_free(path);
        return usb_comm_send_error("No such file\n");
    }

    view_load_rom_preset(menu, path);
    usb_write(DATATYPE_TEXT, "loading\n", 8);
}

#if SC64SS_HOOK_DEV
// 仅 SC64SS 开发构建：通过 USB 提供卡的空闲空间、目录列表和文件
// 删除功能，用于 PC 驱动的测试循环。"disk-free" 回应 "free <clusters>
// of <clusters> x <bytes>"; "list-dir <path>" 回应每个条目一行 "d <name>" 或 "f <size> <name>"
// 最后是 "list end"; "remove-file <path>" 回应 "removed <path>" 或
// "remove failed <errno> <path>"。
static void command_disk_free (menu_t *menu) {
    (void) menu;
    FATFS *fs = NULL;
    DWORD nclst = 0;
    char line[96];
    FRESULT r = f_getfree("", &nclst, &fs);
    if ((r != FR_OK) || (fs == NULL)) {
        snprintf(line, sizeof(line), "disk-free failed %d\n", (int) r);
    } else {
        snprintf(line, sizeof(line), "free %lu of %lu x %lu\n", (unsigned long) nclst, (unsigned long) (fs->n_fatent - 2), (unsigned long) fs->csize * 512UL);
    }
    usb_write(DATATYPE_TEXT, line, strlen(line));
}

// "disk-scan": 直接从分配表本身获取空闲簇数量，而不是取自
// 卡的 FSInfo 提示（FatFs 一旦读到有效值就会信任它，而卡可能携带
// 错误值：一张半空的卡若显示 0 空闲，就会拒绝所有新文件）。该计数会在
// 下次同步时写回 FSInfo 扇区（此处创建并删除的目录）。
static void command_disk_scan (menu_t *menu) {
    (void) menu;
    FATFS *fs = NULL;
    DWORD nclst = 0;
    char line[96];
    FRESULT r = f_getfree("", &nclst, &fs);
    if ((r == FR_OK) && (fs != NULL)) {
        fs->free_clst = 0xFFFFFFFF;
        r = f_getfree("", &nclst, &fs);
    }
    if (r == FR_OK) {
        f_mkdir("/zz_scan");
        f_unlink("/zz_scan");
    }
    snprintf(line, sizeof(line), "scan %d free %lu\n", (int) r, (unsigned long) nclst);
    usb_write(DATATYPE_TEXT, line, strlen(line));
}

static void command_list_dir (menu_t *menu) {
    char buffer[256], line[300];
    dir_t info;
    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return usb_comm_send_error("Invalid path argument\n");
    }
    path_t *path = path_init(menu->storage_prefix, buffer);
    int result = dir_findfirst(path_get(path), &info);
    while (result == 0) {
        if (info.d_type == DT_DIR) {
            snprintf(line, sizeof(line), "d %s\n", info.d_name);
        } else {
            snprintf(line, sizeof(line), "f %lld %s\n", (long long) info.d_size, info.d_name);
        }
        usb_write(DATATYPE_TEXT, line, strlen(line));
        result = dir_findnext(path_get(path), &info);
    }
    path_free(path);
    usb_write(DATATYPE_TEXT, "list end\n", 9);
}

static void command_remove_file (menu_t *menu) {
    char buffer[256], line[300];
    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return usb_comm_send_error("Invalid path argument\n");
    }
    path_t *path = path_init(menu->storage_prefix, buffer);
    if (remove(path_get(path)) == 0) {
        snprintf(line, sizeof(line), "removed %s\n", buffer);
    } else {
        snprintf(line, sizeof(line), "remove failed %d %s\n", errno, buffer);
    }
    path_free(path);
    usb_write(DATATYPE_TEXT, line, strlen(line));
}
#endif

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
        ? sprintf(message, "%s:ok\n", request)
        : sprintf(message, "%s:error:%d\n", request, (int) (result));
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
    char *end;

    if (usb_comm_read_string(buffer, sizeof(buffer), ' ') || (buffer[0] == '\0')) {
        return true;
    }

    *value = strtoull(buffer, &end, 10);

    return (*end != '\0');
}

/**
 * @brief Format a directory entry as "attributes size date time name".
 *
 * @param buffer Buffer to store the line.
 * @param info FatFs file information.
 * @return int Length of the line.
 */
static int format_entry (char *buffer, FILINFO *info) {
    return sprintf(
        buffer,
        "%u %llu %u %u %s\n",
        info->fattrib,
        (unsigned long long) (info->fsize),
        info->fdate,
        info->ftime,
        info->fname
    );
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
    int length = 0;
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
        if (length > (sizeof(data) - sizeof(info.fname) - 64)) {
            if (usb_write(DATATYPE_RAWBINARY, data, length) != 1) {
                f_closedir(&dir);
                return;
            }
            length = 0;
        }
        length += format_entry(data + length, &info);
    }

    f_closedir(&dir);

    if ((result == FR_OK) && (length > 0) && (usb_write(DATATYPE_RAWBINARY, data, length) != 1)) {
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
    if ((result == FR_OK) && (usb_write(DATATYPE_RAWBINARY, data, format_entry(data, &info)) != 1)) {
        return;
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

    if (usb_comm_read_number(&offset) || usb_comm_read_number(&remaining)) {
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

    f_close(&file);

    usb_comm_send_result(result);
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

    if (usb_comm_read_number(&offset)) {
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
    int remaining = USBHEADER_GETSIZE(usb_poll());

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
        if ((length + strlen(info.fname) + 2) > MAX_PATH_LENGTH) {
            result = FR_INVALID_NAME;
            break;
        }
        path[length] = '/';
        strcpy(path + length + 1, info.fname);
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
    if (result == FR_OK) {
        uint64_t cluster_size = (uint64_t) (fs->csize) * FF_MAX_SS;
        int length = sprintf(
            data,
            "%llu %llu\n",
            (unsigned long long) ((fs->n_fatent - 2) * cluster_size),
            (unsigned long long) (free_clusters * cluster_size)
        );
        if (usb_write(DATATYPE_RAWBINARY, data, length) != 1) {
            return;
        }
    }

    usb_comm_send_result(result);
}

static usb_comm_command_t commands[] = {
    { .id = "reboot", .op = command_reboot },
#if SC64SS_HOOK_DEV
    { .id = "disk-free", .op = command_disk_free },
    { .id = "disk-scan", .op = command_disk_scan },
    { .id = "list-dir", .op = command_list_dir },
    { .id = "remove-file", .op = command_remove_file },
#endif
    { .id = "list-dir", .op = command_list_dir },
    { .id = "stat", .op = command_stat },
    { .id = "get-file", .op = command_send_file },
    { .id = "put-file", .op = command_put_file },
    { .id = "make-dir", .op = command_make_dir },
    { .id = "delete", .op = command_delete },
    { .id = "rename", .op = command_rename },
    { .id = "free-space", .op = command_free_space },
    { .id = "send-file", .op = command_receive_file }, // 注意，这与和 PC 命令相关的 `id` 存在交叉。
    { .id = "ping", .op = command_ping },
    { .id = "load-rom", .op = command_load_rom },
    { .id = NULL },
};

/**
 * @brief 轮询 USB 输入以获取命令。
 * 
 * @param menu 指向菜单结构体的指针。
 */
void usb_comm_poll (menu_t *menu) {
    uint32_t header = usb_poll();

    if (USBHEADER_GETTYPE(header) != DATATYPE_TEXT) {
        usb_purge();
        return;
    }

    if (USBHEADER_GETSIZE(header) > 0) {
        if (usb_comm_read_string(request, sizeof(request), ' ')) {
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
