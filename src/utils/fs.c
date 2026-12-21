/**
 * @file fs.c
 * @brief 文件系统工具函数的实现
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <fatfs/ff.h>

#include "fs.h"
#include "utils.h"

/**
 * @brief 移除路径中的文件系统前缀（":/"）
 */
char *strip_fs_prefix(char *path) {
    if (!path) return path;
    const char *prefix = ":/";
    char *found = strstr(path, prefix);
    return found ? (found + 2) : path; // 固定长度，避免 strlen
}

bool filesystem_capacity(uint64_t *total_bytes, uint64_t *free_bytes) {
    if (!total_bytes || !free_bytes) return false;

    DWORD free_clusters = 0;
    FATFS *filesystem = NULL;
    if (f_getfree("", &free_clusters, &filesystem) != FR_OK || !filesystem) return false;

    uint64_t cluster_size = (uint64_t)filesystem->csize * FF_MAX_SS;
    *total_bytes = ((uint64_t)filesystem->n_fatent - 2) * cluster_size;
    *free_bytes = (uint64_t)free_clusters * cluster_size;
    return true;
}

/**
 * @brief 获取路径中的文件名（不含目录）
 *
 * 返回给定路径中最后一个组成部分（文件名或目录名）。
 *
 * @param path 需要解析的路径
 * @return 指向文件名的指针
 */
char *file_basename(char *path) {
    char *base = strrchr(path, '/');
    return base ? base + 1 : path;
}

/**
 * @brief 检查文件是否存在
 *
 * 判断指定路径上是否存在文件。
 *
 * @param path 文件路径
 * @return 如果存在则返回 true，否则返回 false
 */
bool file_exists(char *path) {
    struct stat st;
    int error = stat(path, &st);
    return ((error == 0) && S_ISREG(st.st_mode));
}

/**
 * @brief 获取文件大小
 *
 * 返回指定路径上文件的大小（以字节为单位）。
 *
 * @param path 文件路径
 * @return 文件大小（字节）；如果文件不存在或发生错误，则返回 -1
 */
int64_t file_get_size(char *path) {
    struct stat st;
    if (stat(path, &st)) {
        return -1;
    }
    return (int64_t)(st.st_size);
}

/**
 * @brief 在指定路径上预分配一个文件
 *
 * 创建一个指定大小的空文件，并用零填充。
 *
 * @param path 文件路径
 * @param size 文件大小（字节）
 * @return 成功创建返回 true，否则返回 false
 */
bool file_allocate(char *path, size_t size) {
    FILE *f;
    if ((f = fopen(path, "wb")) == NULL) {
        return true;
    }
    if (fseek(f, size, SEEK_SET)) {
        fclose(f);
        return true;
    }
    if (ftell(f) != size) {
        fclose(f);
        return true;
    }
    if (fclose(f)) {
        return true;
    }
    return false;
}

/**
 * @brief 用指定值填充文件
 *
 * 将指定路径的文件内容全部填充为同一个字节值。
 *
 * @param path 文件路径
 * @param value 用于填充的字节值
 * @return 成功填充返回 true，否则返回 false
 */
bool file_fill(char *path, uint8_t value) {
    FILE *f;
    bool error = false;
    uint8_t buffer[FS_SECTOR_SIZE * 8];
    size_t bytes_to_write;

    /* 初始化填充缓冲区 */
    for (int i = 0; i < sizeof(buffer); i++) {
        buffer[i] = value;
    }

    if ((f = fopen(path, "rb+")) == NULL) {
        return true;
    }

    /* 禁用缓冲以提高写入可靠性 */
    setbuf(f, NULL);

    fseek(f, 0, SEEK_END);
    size_t size = ftell(f);
    fseek(f, 0, SEEK_SET);

    /* 分块写入填充数据 */
    for (size_t i = 0; i < size; i += sizeof(buffer)) {
        bytes_to_write = MIN(size - ftell(f), sizeof(buffer));
        if (fwrite(buffer, 1, bytes_to_write, f) != bytes_to_write) {
            error = true;
            break;
        }
    }

    if (fclose(f)) {
        error = true;
    }

    return error;
}

/*
 * 大小写不敏感字符串比较
 * 仅适用于 ASCII
 */
static bool str_equals_case_insensitive(const char *a, const char *b) {
    while (1) {
        unsigned char ca = *a++;
        unsigned char cb = *b++;
        if (ca == 0 || cb == 0)
            return ca == cb;
        if (ca >= 'A' && ca <= 'Z') ca |= 0x20;
        if (cb >= 'A' && cb <= 'Z') cb |= 0x20;
        if (ca != cb) return false;
    }
}

/**
 * @brief 检查文件是否具有指定的扩展名之一
 *
 * 判断文件扩展名是否在给定列表中。
 *
 * @param path 文件路径
 * @param extensions 扩展名列表（以 NULL 结尾）
 * @return 如果扩展名匹配则返回 true，否则返回 false
 */
bool file_has_extensions(const char *path, const char *extensions[])
{
    const char *ext = strrchr(path, '.');
    if (!ext) {
        return false;
    }

    ext++; // 跳过 '.'

    while (*extensions) {
        if (str_equals_case_insensitive(ext, *extensions)) {
            return true;
        }
        extensions++;
    }

    return false;
}

/**
 * @brief 从文件路径中提取扩展名
 *
 * 该函数只负责解析路径，
 * 不做任何扩展名合法性判断。
 *
 * @param path 文件路径
 * @return 扩展名字符串（不含 '.'），如 "n64"
 * @return NULL 如果没有扩展名
 */
const char *file_get_extension(const char *path)
{
    if (!path) {
        return NULL;
    }

    const char *ext = strrchr(path, '.');
    if (!ext) {
        return NULL;
    }

    return ext + 1; /* 跳过 '.' */
}

/**
 * @brief 判断扩展名是否匹配给定列表
 *
 * 该函数只负责“扩展名字符串比较”，
 * 不负责从路径中提取扩展名。
 *
 * 设计原则：
 * - 单一职责
 * - 无 IO
 * - 无内存分配
 * - 可被复用（ROM / 视频 / 存档 / 元数据）
 *
 * @param ext        扩展名字符串（不含点，如 "n64"）
 * @param extensions 以 NULL 结尾的扩展名列表
 * @return true  扩展名匹配
 * @return false 扩展名不匹配或参数非法
 */
bool file_has_extensions_ex(const char *ext, const char *extensions[])
{
    /* 参数防御 */
    if (!ext || !extensions) {
        return false;
    }

    /*
     * 遍历扩展名列表
     *
     * 约定：
     * - 列表必须以 NULL 结尾
     * - 比较不区分大小写
     */
    while (*extensions) {
        if (str_equals_case_insensitive(ext, *extensions)) {
            return true;
        }
        extensions++;
    }

    return false;
}

/**
 * @brief 检查目录是否存在
 *
 * 判断指定路径是否为一个存在的目录。
 *
 * @param path 目录路径
 * @return 如果存在则返回 true，否则返回 false
 */
bool directory_exists(char *path) {
    struct stat st;
    int error = stat(path, &st);
    return ((error == 0) && S_ISDIR(st.st_mode));
}

/**
 * @brief 创建目录
 *
 * 在指定路径上创建目录，必要时会递归创建父目录。
 *
 * @param path 目录路径
 * @return 成功创建返回 false，失败时返回 true（注意返回值语义）
 */
bool directory_create(char *path) {
    bool error = false;

    /* 如果目录已存在，直接返回成功 */
    if (directory_exists(path)) {
        return false;
    }

    char *directory = strdup(path);
    if (directory == NULL) {
        return true;
    }
    char *separator = strip_fs_prefix(directory);

    if (separator != directory) {
        separator++;
    }

    /* 逐级创建目录 */
    do {
        separator = strchr(separator, '/');

        if (separator != NULL) {
            *separator++ = '\0';
        }

        if (directory[0] != '\0') {
            if (mkdir(directory, 0777) && (errno != EEXIST)) {
                error = true;
                break;
            }
        }

        if (separator != NULL) {
            *(separator - 1) = '/';
        }
    } while (separator != NULL);

    free(directory);

    return error;
}