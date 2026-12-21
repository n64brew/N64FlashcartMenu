#ifndef UTILS_FS_H__
#define UTILS_FS_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @def FS_SECTOR_SIZE
 * @brief 文件系统扇区大小（字节）
 */
#define FS_SECTOR_SIZE (512)

/**
 * @def FS_MAX_PATH_SCAN_LENGTH
 * @brief Maximum path length scanned for defensive string validation.
 */
#define FS_MAX_PATH_SCAN_LENGTH (1024)

/**
 * @def FS_MAX_EXTENSION_LENGTH
 * @brief Maximum extension length scanned for defensive string validation.
 */
#define FS_MAX_EXTENSION_LENGTH (16)

/**
 * @file fs.h
 * @brief 文件系统工具函数：文件与目录操作
 * @ingroup utils
 */

/**
 * @brief 移除路径中的文件系统前缀
 *
 * 从给定的路径字符串中移除文件系统前缀（例如 ":/"）。
 *
 * @param path 需要处理的路径
 * @return 不包含前缀的路径指针
 */
char *strip_fs_prefix(char *path);

/**
 * @brief 获取路径中的文件名（不含目录）
 *
 * 返回给定路径中最后一个组成部分（文件名或目录名）。
 *
 * @param path 需要解析的路径
 * @return 指向文件名的指针
 */
char *file_basename(char *path);

/**
 * @brief 检查文件是否存在
 *
 * 判断指定路径上是否存在文件。
 *
 * @param path 文件路径
 * @return 如果存在则返回 true，否则返回 false
 */
bool file_exists(char *path);

/**
 * @brief 获取文件大小
 *
 * 返回指定路径上文件的大小（以字节为单位）。
 *
 * @param path 文件路径
 * @return 文件大小（字节）；如果文件不存在或发生错误，则返回 -1
 */
int64_t file_get_size(char *path);

/**
 * @brief 在指定路径上预分配一个文件
 *
 * 创建一个指定大小的空文件，并用零填充。
 *
 * @param path 文件路径
 * @param size 文件大小（字节）
 * @return 成功创建返回 true，否则返回 false
 */
bool file_allocate(char *path, size_t size);

/**
 * @brief 用指定值填充文件
 *
 * 将指定路径的文件内容全部填充为同一个字节值。
 *
 * @param path 文件路径
 * @param value 用于填充的字节值
 * @return 成功填充返回 true，否则返回 false
 */
bool file_fill(char *path, uint8_t value);

/** @brief Get total and free bytes for the mounted SD filesystem. */
bool filesystem_capacity(uint64_t *total_bytes, uint64_t *free_bytes);

/**
 * @brief 检查文件是否具有指定的扩展名之一
 *
 * 判断文件扩展名是否在给定列表中。
 *
 * @param path 文件路径
 * @param extensions 扩展名列表（以 NULL 结尾）
 * @return 如果扩展名匹配则返回 true，否则返回 false
 */
bool file_has_extensions(const char *path, const char *extensions[]);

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
const char *file_get_extension(const char *path);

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
bool file_has_extensions_ex(const char *ext, const char *extensions[]);
/**
 * @brief 检查目录是否存在
 *
 * 判断指定路径是否为一个存在的目录。
 *
 * @param path 目录路径
 * @return 如果存在则返回 true，否则返回 false
 */
bool directory_exists(char *path);

/**
 * @brief 创建目录
 *
 * 在指定路径上创建目录，必要时会递归创建父目录。
 *
 * @param path 目录路径
 * @return 成功创建返回 false，失败时返回 true（注意返回值语义）
 */
bool directory_create(char *path);

#endif // UTILS_FS_H__