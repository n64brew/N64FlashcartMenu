/**
 * @file datel_codes.c
 * @brief Datel 金手指代码解析与管理模块
 */

#include <ctype.h>
#include <string.h>
#include <libdragon.h>   // 仅用于 debugf
#include <sys/stat.h>
#include "datel_codes.h"
#include "utils/utils.h"
#include "utils/fs.h"
#include "utils/fs.h"

/* =========================
   常量定义
   ========================= */

#define MAX_FILE_SIZE KiB(256)

// 金手指目录名称
#ifndef CHEAT_DIRECTORY_NAME
#define CHEAT_DIRECTORY_NAME "cheats"
#endif

/* =========================
   内部数据结构
   ========================= */

/** @brief 金手指文本文件结构 */
typedef struct {
    FILE *f;              /**< 文件指针 */
    char *contents;       /**< 文件内容 */
    size_t length;       /**< 文件长度 */
} cheat_file_t;

/* =========================
   全局变量
   ========================= */

/** @brief 全局金手指代码数组 */
cheat_file_code_t cheat_codes[MAX_CHEAT_CODES];

/** @brief 当前打开的金手指文本文件 */
static cheat_file_t *cheat_file_text = NULL;

/* =========================
   工具函数
   ========================= */

/**
 * @brief 获取 ROM 本地金手指路径
 *
 * roms/SM64.z64
 * ↓
 * roms/cheats/SM64.datel
 */
path_t *get_cheat_datel_path(path_t *rom_path)
{
    path_t *cheat = path_clone(rom_path);

    /* 替换扩展名为 .datel */
    path_ext_replace(cheat, "datel");
    path_push_subdir(cheat, CHEAT_DIRECTORY_NAME);

    return cheat;
}

path_t *get_cheat_datel_txt_path(path_t *rom_path)
{
    //path_t *cheat_path = path_clone((path_t *)rom_path);
    path_t *cheat_path = get_cheat_datel_path(rom_path);
    path_ext_replace(cheat_path, "datel.txt");
    return cheat_path;
}

// Path of the ROM the in-memory cheat_codes array is currently considered current for
// (loaded from its cheat file, or applied/edited via the Datel Code Editor); NULL if none.
static path_t *cheats_synced_rom_path = NULL;

/**
 * @brief 生成已启用的金手指地址 / 数值数组
 *
 * 输出数组末尾始终包含两个 0，用于烧录卡接口。
 *
 * @param cheats_in 输入金手指数组
 * @param cheats_out 输出地址 / 数值数组
 * @return 实际写入的项数（包含末尾的两个 0）
 */
size_t generate_enabled_cheats_array(
    cheat_file_code_t *cheats_in,
    uint32_t *cheats_out) {

    size_t count = 0;

    for (int i = 0; i < MAX_CHEAT_CODES; ++i) {
        if (cheats_in[i].enabled) {
            cheats_out[count++] = cheats_in[i].address;
            cheats_out[count++] = (uint32_t)cheats_in[i].value;
        }
    }

    /* 确保末尾两项为 0 */
    cheats_out[count++] = 0;
    cheats_out[count++] = 0;

    return count;
}

/**
 * @brief 获取当前金手指代码数组
 */
cheat_file_code_t *get_cheat_codes(void) {
    return cheat_codes;
}

/**
 * @brief 设置金手指代码数组
 */
void set_cheat_codes(cheat_file_code_t *cheats) {
    if (cheats) {
        memcpy(cheat_codes, cheats,
               sizeof(cheat_file_code_t) * MAX_CHEAT_CODES);
    } else {
        memset(cheat_codes, 0,
               sizeof(cheat_file_code_t) * MAX_CHEAT_CODES);
    }
}

/**
 * @brief 填充金手指描述文本
 */
void populate_cheat_code_description(
    cheat_file_code_t *code,
    const char *description) {

    if (code && description) {
        strncpy(code->description, description,
                sizeof(code->description) - 1);
        code->description[
            sizeof(code->description) - 1] = '\0';
    }
}

/**
 * @brief 解析单行金手指字符串
 *
 * 支持格式：
 *   ADDRESS VALUE
 *   ADDRESS VALUE 描述文本
 *
 * @param code 输出的金手指结构
 * @param code_str 原始字符串
 */
void parse_cheat_code_string(
    cheat_file_code_t *code,
    const char *code_str) {

    if (!code || !code_str) {
        debugf("无效的金手指代码或字符串\n");
        if (code) {
            memset(code, 0, sizeof(*code));
        }
        return;
    }

    unsigned int addr = 0, val = 0;
    char description[32] = {0};

    int parsed = sscanf(
        code_str, " %x %x %31[^\n]",
        &addr, &val, description);

    if (parsed == 3) {
        code->address = (uint32_t)addr;
        code->value   = (uint32_t)val;
        code->enabled = true;
        populate_cheat_code_description(code, description);
    } else if (parsed == 2) {
        code->address = (uint32_t)addr;
        code->value   = (uint32_t)val;
        code->enabled = true;
        code->description[0] = '\0';
    } else {
        debugf("无法解析金手指代码：%s\n", code_str);
        memset(code, 0, sizeof(*code));
    }
}

/* =========================
   文件操作
   ========================= */

/**
 * @brief 释放金手指文件资源
 */
static void deinit_cheat_file(void) {
    if (cheat_file_text) {
        if (cheat_file_text->f) {
            fclose(cheat_file_text->f);
        }
        if (cheat_file_text->contents) {
            free(cheat_file_text->contents);
        }
        free(cheat_file_text);
        cheat_file_text = NULL;
    }
}

/**
 * @brief 打开金手指文本文件
 */
cheat_file_load_err_t open_cheat_file(char *path) {
    if ((cheat_file_text = calloc(1, sizeof(cheat_file_t))) == NULL) {
        return CHEAT_FILE_LOAD_ERR_MEMORY_ALLOC_FAIL;
    }

    cheat_file_text->f = fopen(path, "r");
    if (!cheat_file_text->f) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_OPEN_FAIL;
    }

    struct stat st;
    if (fstat(fileno(cheat_file_text->f), &st)) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_STAT_FAIL;
    }

    cheat_file_text->length = st.st_size;

    if (cheat_file_text->length <= 0) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_EMPTY;
    }

    if (cheat_file_text->length > MAX_FILE_SIZE) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_TOO_BIG;
    }

    cheat_file_text->contents =
        malloc((cheat_file_text->length + 1) * sizeof(char));
    if (!cheat_file_text->contents) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_CONTENTS_ALLOC_FAIL;
    }

    if (fread(cheat_file_text->contents,
              cheat_file_text->length,
              1,
              cheat_file_text->f) != 1) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_READ_FAIL;
    }

    cheat_file_text->contents[cheat_file_text->length] = '\0';

    fclose(cheat_file_text->f);
    cheat_file_text->f = NULL;

    return CHEAT_FILE_LOAD_OK;
}

/**
 * @brief 输出金手指文件加载结果（调试用）
 */
void cheat_file_open_res_debug(cheat_file_load_err_t res) {
    switch (res) {
        case CHEAT_FILE_LOAD_OK:
            debugf("金手指文件加载成功\n");
            break;
        case CHEAT_FILE_LOAD_ERR_MEMORY_ALLOC_FAIL:
            debugf("金手指加载失败：内存分配错误\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_OPEN_FAIL:
            debugf("金手指加载失败：无法打开文件\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_STAT_FAIL:
            debugf("金手指加载失败：无法获取文件信息\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_EMPTY:
            debugf("金手指加载失败：文件为空\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_TOO_BIG:
            debugf("金手指加载失败：文件过大\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_CONTENTS_ALLOC_FAIL:
            debugf("金手指加载失败：无法分配内容缓冲区\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_READ_FAIL:
            debugf("金手指加载失败：读取文件失败\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_CLOSE_FAIL:
            debugf("金手指加载失败：关闭文件失败\n");
            break;
        default:
            debugf("金手指加载失败：未知错误\n");
            break;
    }
}

/* =========================
   金手指加载与保存
   ========================= */

/**
 * @brief 从文件加载金手指代码
 */
bool load_cheats_from_file(char *path) {
    debugf("金手指编辑器：从 %s 加载代码\n", path);

    cheat_file_code_t previous_cheats[MAX_CHEAT_CODES];
    memcpy(previous_cheats, cheat_codes, sizeof(previous_cheats));

    cheat_file_load_err_t res =
        open_cheat_file(path);

    if (res == CHEAT_FILE_LOAD_OK) {
        int code_count = 0;
        bool unsupported_line = false;
        char *saveptr = NULL;
        char *token =
            strtok_r(cheat_file_text->contents, "\n", &saveptr);

        while (token && code_count < MAX_CHEAT_CODES) {
            char *p = token;
            while (*p && isspace((unsigned char)*p)) {
                p++;
            }

            bool disabled = false;
            if (*p == ':') {
                disabled = true;
                p++;
                while (*p && isspace((unsigned char)*p)) {
                    p++;
                }
            }

            if (*p &&
                !(p[0] == '#' ||
                  p[0] == ';' ||
                  (p[0] == '/' && p[1] == '/'))) {
                if (code_count >= MAX_CHEAT_CODES) {
                    unsupported_line = true;
                } else {
                    parse_cheat_code_string(&cheat_codes[code_count], p);
                    bool parsed = cheat_codes[code_count].address != 0 ||
                                  cheat_codes[code_count].value != 0;
                    if (parsed) {
                        if (disabled) cheat_codes[code_count].enabled = false;
                        code_count++;
                    } else {
                        unsupported_line = true;
                    }
                }
            }

            token = strtok_r(NULL, "\n", &saveptr);
        }

        for (int i = code_count; i < MAX_CHEAT_CODES; ++i) {
            memset(&cheat_codes[i], 0,
                   sizeof(cheat_file_code_t));
        }

        if (unsupported_line) {
            set_cheat_codes(previous_cheats);
            deinit_cheat_file();
            debugf("金手指文件包含不支持的格式。\n");
            return false;
        }

        set_cheat_codes(cheat_codes);
        deinit_cheat_file();

#if DEBUG
        uint32_t cheats[MAX_CHEAT_CODE_ARRAYLIST_SIZE];
        size_t cnt =
            generate_enabled_cheats_array(
                get_cheat_codes(), cheats);
        debugf("金手指编辑器：共解析 %u 条代码\n", cnt);
#endif
        return true;
    } else {
        if (res == CHEAT_FILE_LOAD_ERR_FILE_EMPTY) {
            set_cheat_codes(NULL);
            deinit_cheat_file();
            debugf("金手指文件为空，已加载空列表。\n");
            return true;
        }
        cheat_file_open_res_debug(res);
        set_cheat_codes(previous_cheats);
        deinit_cheat_file();
        return false;
    }
}

bool load_cheats_for_rom_path(path_t *rom_path) {
    path_t *cheat_path = get_cheat_datel_path(rom_path);
    path_t *legacy_path = get_cheat_datel_txt_path(rom_path);
    bool loaded = true;

    if (file_exists(path_get(cheat_path))) {
        debugf("正在加载金手指：%s\n", path_get(cheat_path));
        loaded = load_cheats_from_file(path_get(cheat_path));
    } else if (file_exists(path_get(legacy_path))) {
        debugf("正在加载金手指：%s\n", path_get(legacy_path));
        loaded = load_cheats_from_file(path_get(legacy_path));
    } else {
        set_cheat_codes(NULL);
    }

    path_free(cheat_path);
    path_free(legacy_path);
    if (loaded) {
        path_free(cheats_synced_rom_path);
        cheats_synced_rom_path = path_clone(rom_path);
    }
    return loaded;
}

bool cheats_loaded_for_rom_path(path_t *rom_path) {
    return cheats_synced_rom_path && path_are_match(cheats_synced_rom_path, rom_path);
}

void invalidate_cheats_sync(void) {
    path_free(cheats_synced_rom_path);
    cheats_synced_rom_path = NULL;
}

/**
 * @brief 将金手指代码保存到文件
 */
bool save_cheats_to_file(char *path) {
    FILE *f = fopen(path, "w");
    if (!f) {
        debugf("金手指编辑器：无法打开文件写入 %s\n", path);
        return false;
    }

    bool write_failed = false;
    for (int i = 0; i < MAX_CHEAT_CODES; ++i) {
        cheat_file_code_t *code = &cheat_codes[i];

        if (code->address != 0) {
            if (!code->enabled) {
                fprintf(f, ": ");
            }

            if (code->description[0] != '\0') {
                if (fprintf(f, "%08lX %04X %s\n",
                        code->address,
                        code->value,
                        code->description) < 0) write_failed = true;
            } else {
                if (fprintf(f, "%08lX %04X\n",
                        code->address,
                        code->value) < 0) write_failed = true;
            }
        }
    }

    if (fclose(f) != 0) {
        debugf("金手指编辑器：无法关闭文件 %s\n", path);
        return false;
    }

    if (write_failed) {
        debugf("金手指编辑器：写入文件失败 %s\n", path);
        return false;
    }

    debugf("金手指编辑器：已保存到 %s\n", path);
    return true;
}
