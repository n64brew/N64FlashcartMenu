/**
 * @file datel_codes.h
 * @brief 金手指代码管理
 * @ingroup menu 
 */

#ifndef DATEL_CODES_H__
#define DATEL_CODES_H__

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "path.h"

// 支持的最大金手指数量取决于 N64 内存空间
// 暂时硬编码为 1024 个，可满足绝大多数游戏需求（官方菜单仅支持 34 个）
#define MAX_CHEAT_CODES (1024)  // 最大支持金手指数量，可根据需要调整

// 金手指数组最大容量：地址+值对 + 结尾两个 0 作为结束标记
#define MAX_CHEAT_CODE_ARRAYLIST_SIZE (MAX_CHEAT_CODES * 2 + 2)

/**
 * @brief 金手指代码结构体
 */
typedef struct {
    uint32_t address;      // 金手指内存地址
    uint16_t value;        // 金手指数值
    bool enabled;         // 金手指启用标记
    char description[32]; // 金手指描述文字
} cheat_file_code_t;

/**
 * @brief 金手指文件加载错误码枚举
 */
typedef enum {
    CHEAT_FILE_LOAD_OK,                    // 加载成功
    CHEAT_FILE_LOAD_ERR_MEMORY_ALLOC_FAIL, // 内存分配失败
    CHEAT_FILE_LOAD_ERR_FILE_OPEN_FAIL,    // 文件打开失败
    CHEAT_FILE_LOAD_ERR_FILE_STAT_FAIL,    // 获取文件信息失败
    CHEAT_FILE_LOAD_ERR_FILE_EMPTY,        // 文件为空
    CHEAT_FILE_LOAD_ERR_FILE_TOO_BIG,      // 文件过大
    CHEAT_FILE_LOAD_ERR_FILE_CONTENTS_ALLOC_FAIL, // 文件内容缓冲区分配失败
    CHEAT_FILE_LOAD_ERR_FILE_READ_FAIL,    // 文件读取失败
    CHEAT_FILE_LOAD_ERR_FILE_CLOSE_FAIL,   // 文件关闭失败
    CHEAT_FILE_LOAD_ERR_UNKNOWN            // 未知错误
} cheat_file_load_err_t;

/**
 * @brief 获取金手指代码对应的 Datel 格式文件路径
 * 
 * @param rom_path 当前 ROM 游戏的路径对象（用于提取游戏名称）
 * @return path_t* 返回拼接好的 Datel 代码文件路径对象（调用者需负责释放内存）
 */
path_t *get_cheat_datel_path(path_t *rom_path);

/**
 * @brief 获取金手指代码对应的 Datel 格式文本说明文件路径
 * 
 * @param rom_path 当前 ROM 游戏的路径对象（用于提取游戏名称）
 * @return path_t* 返回拼接好的 Datel 文本文件路径对象（调用者需负责释放内存）
 */
path_t *get_cheat_datel_txt_path(path_t *rom_path);

/**
 * @brief 生成仅包含已启用金手指的地址/值数组
 *        数组最后两项固定为 0 作为结束标记
 * 
 * @param cheats_in  输入金手指结构体数组
 * @param cheats_out 输出 uint32_t 数组（容量至少 MAX_CHEAT_CODE_ARRAYLIST_SIZE）
 * @return 写入的地址/值对数量（包含结尾 0）
 */
size_t generate_enabled_cheats_array(cheat_file_code_t *cheats_in, uint32_t *cheats_out);

/**
 * @brief 获取金手指代码数组指针
 * 
 * @return 金手指结构体数组指针
 */
cheat_file_code_t *get_cheat_codes(void);

/**
 * @brief 设置金手指代码数组
 * 
 * @param cheats 金手指结构体数组指针
 */
void set_cheat_codes(cheat_file_code_t *cheats);

/**
 * @brief 从文件加载金手指
 * 
 * @param path 金手指文件路径
 */
bool load_cheats_from_file(char *path);

/**
 * @brief Load the cheat codes for a ROM's cheat file into memory, if one exists.
 *
 * Looks for a sibling file next to the ROM with a ".datel" extension. Clears the
 * in-memory cheat list if it doesn't exist, so stale cheats from a previously viewed ROM
 * are never carried over.
 *
 * @param rom_path Path to the ROM file.
 * @return true if the file loaded or was confirmed absent, false on I/O or syntax failure.
 */
bool load_cheats_for_rom_path(path_t *rom_path);

/**
 * @brief Check whether the in-memory cheat list is already current for this ROM: either
 * freshly loaded from its cheat file, or already synced by a prior
 * load_cheats_for_rom_path() call for this exact ROM (e.g. from visiting the Datel Code
 * Editor, which always loads fresh from file on entry).
 *
 * @param rom_path Path to the ROM file.
 * @return true if the in-memory cheat list is already current for this ROM.
 */
bool cheats_loaded_for_rom_path(path_t *rom_path);

/**
 * @brief Invalidate the cheat sync marker, forcing the next load_cheats_for_rom_path()
 * call to reload from file rather than trusting stale state.
 *
 * Needed after loading cheats outside of load_cheats_for_rom_path() (e.g. for a
 * standalone cheat file opened directly from the browser, not tied to any ROM), since
 * that also replaces the shared in-memory cheat list without updating the marker.
 */
void invalidate_cheats_sync(void);

/**
 * @brief 保存金手指到文件
 * 
 * @param path 保存文件路径
 */
bool save_cheats_to_file(char *path);

#endif /* DATEL_CODES_H__ */