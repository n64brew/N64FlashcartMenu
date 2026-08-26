/**
 * @file file_info.c
 * @brief 文件信息 UI 组件实现
 * @ingroup ui_components
 */

#include <stdlib.h>

#include "../views/views.h"
#include "../ui_components.h"
#include "../utils/fs.h"
#include "../fonts.h"
#include "../lang.h"
#include "constants.h"

/* =========================
   文件扩展名分类
   ========================= */

/** @brief N64 ROM 扩展名 */
static const char *n64_rom_extensions[] = {
    "z64", "n64", "v64", "rom", NULL
};

/** @brief 文本文件扩展名 */
static const char *text_extensions[] = {
    "txt", NULL
};

/** @brief 配置文件扩展名 */
static const char *config_extensions[] = {
    "ini", "cfg", "yml", "yaml", "toml", NULL
};

/** @brief 存档文件扩展名 */
static const char *save_extensions[] = {
    "sav", "eep", "eeprom", "sra", "srm",
    "ram", "fla", "flashram", NULL
};

/** @brief 补丁文件扩展名 */
static const char *patch_extensions[] = {
    "aps", "bps", "ips", "pps", "ups", "xdelta", NULL
};

/** @brief 压缩包扩展名 */
static const char *archive_extensions[] = {
    "zip", "rar", "7z", "tar", "gz", NULL
};

/** @brief 图片文件扩展名 */
static const char *image_extensions[] = {
    "png", "jpg", "gif", NULL
};

/** @brief 音频文件扩展名 */
static const char *music_extensions[] = {
    "mp3", "wav", "ogg", "wma", "flac", NULL
};

/** @brief 手柄记忆卡文件扩展名 */
static const char *controller_pak_extensions[] = {
    "mpk", "pak", NULL
};

/** @brief 手柄记忆卡存档项文件扩展名 */
static const char *controller_pak_note_extensions[] = {
    "mpkn", "paknote", NULL
};

/** @brief 模拟器 ROM 扩展名 */
static const char *emulator_extensions[] = {
    "nes", "fc", "sfc", "smc", "fig", "swc",
    "gb", "gbc", "sms", "gg", "chf", NULL
};

/** @brief 金手指文件扩展名 */
static const char *cheat_extensions[] = {
    "cht", "cheats", "datel", "gameshark", NULL
};

/* =========================
   文件类型描述
   ========================= */

/**
 * @brief 根据扩展名格式化人类可读的文件类型
 *
 * @param name 文件名（含扩展名）
 * @param info 文件信息结构体指针
 * @return 常量字符串，描述文件类型
 */
static const char *format_file_type(char *name, file_info_t *info) {
    if (info->directory) {
        return _T(STR_FILE_TYPE_DIR);
    }

    const char *ext = file_get_extension(name);
    if (file_has_extensions_ex(ext, n64_rom_extensions)) {
        return _T(STR_FILE_TYPE_N64_ROM);
    }

    if (file_has_extensions_ex(ext, text_extensions)) {
        return _T(STR_FILE_TYPE_TEXT);
    }

    if (file_has_extensions_ex(ext, config_extensions)) {
        return _T(STR_FILE_TYPE_CONFIG);
    }

    if (file_has_extensions_ex(ext, save_extensions)) {
        return _T(STR_FILE_TYPE_SAVE);
    }

    if (file_has_extensions_ex(ext, patch_extensions)) {
        return _T(STR_FILE_TYPE_PATCH);
    }

    if (file_has_extensions_ex(ext, archive_extensions)) {
        return _T(STR_FILE_TYPE_ARCHIVE);
    }

    if (file_has_extensions_ex(ext, image_extensions)) {
        return _T(STR_FILE_TYPE_IMAGE);
    }

    if (file_has_extensions_ex(ext, music_extensions)) {
        return _T(STR_FILE_TYPE_AUDIO);
    }

    if (file_has_extensions_ex(ext, controller_pak_extensions)) {
        info->pak_file_attributes.is_controller_pak_dump = true;
        return _T(STR_FILE_TYPE_PAK_DUMP);
    }

    if (file_has_extensions_ex(ext, controller_pak_note_extensions)) {
        info->pak_file_attributes.is_controller_pak_dump_note = true;
        return _T(STR_FILE_TYPE_PAK_NOTE);
    }

    if (file_has_extensions_ex(ext, emulator_extensions)) {
        return _T(STR_FILE_TYPE_EMULATOR);
    }

    if (file_has_extensions_ex(ext, cheat_extensions)) {
        return _T(STR_FILE_TYPE_CHEAT);
    }

    return _T(STR_FILE_TYPE_UNKNOWN);
}

/* =========================
   FAT 属性格式化
   ========================= */

/**
 * @brief 将 FAT 属性格式化为可读字符串
 *
 * @param name 文件名
 * @param info 文件信息结构体指针
 * @return FAT 属性字符串（如 R-HS）
 */
static const char *format_fat_file_attributes_type(
    char *name, file_info_t *info) {

    static char fat_attributes[5];
    /* 4 个属性 + 字符串结束符 */

    snprintf(fat_attributes, sizeof(fat_attributes),
        "%s%s%s%s",
        (info->fat_file_attributes.is_read_only ? "R" : "-"),
        (info->fat_file_attributes.is_hidden    ? "H" : "-"),
        (info->fat_file_attributes.is_system    ? "S" : "-"),
        (info->fat_file_attributes.is_archive   ? "A" : "-")
    );

    return fat_attributes;
}

/* =========================
   文件信息绘制
   ========================= */

/**
 * @brief 绘制文件信息界面
 *
 * @param filename 文件名
 * @param info 文件信息结构体指针
 */
void ui_components_file_info_draw(
    char *filename, file_info_t *info) {

    if (!info) {
        return;
    }

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        _T(STR_FILE_INFO_TITLE),
        filename
    );

    const char *file_type =
        format_file_type(filename, info);

    const char *file_mode =
        info->directory
            ? _T(STR_FILE_INFO_MODE_DIR)
            : _T(STR_FILE_INFO_MODE_FILE);

    const char *zip_file_access =
        info->zip_file_attributes.encrypted
            ? _T(STR_FILE_INFO_ZIP_ENCRYPTED)
            : info->zip_file_attributes.writeable
                ? _T(STR_FILE_INFO_ZIP_NORMAL)
                : _T(STR_FILE_INFO_ZIP_READONLY);

    /* ZIP / 压缩文件 */
    if (info->zip_file_attributes.compressed_size > 0) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            _T(STR_FILE_INFO_ZIP_DETAIL),
            info->size,
            info->zip_file_attributes.compressed_size,
            file_mode,
            zip_file_access,
            format_fat_file_attributes_type(filename, info),
            file_type,
            format_datetime(&info->mtime),
            info->zip_file_attributes.crc32
        );
    }
    /* 目录 */
    else if (info->directory) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            _T(STR_FILE_INFO_DIR_DETAIL),
            file_mode,
            format_fat_file_attributes_type(filename, info),
            file_type,
            format_datetime(&info->mtime)
        );
    }
    /* 普通文件 */
    else {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            _T(STR_FILE_INFO_FILE_DETAIL),
            info->size,
            file_mode,
            format_fat_file_attributes_type(filename, info),
            file_type,
            format_datetime(&info->mtime)
        );
    }
}