/**
 * @file file_info.c
 * @brief Implementation of the file information UI component.
 * @ingroup ui_components
 */

#include <stdlib.h>
#include <time.h>

#include "../ui_components.h"
#include "../utils/fs.h"
#include "../fonts.h"
#include "constants.h"

static const char *n64_rom_extensions[] = { "z64", "n64", "v64", "rom", NULL };
static const char *text_extensions[] = { "txt", NULL };
static const char *config_extensions[] = { "ini", "cfg", "yml", "yaml", "toml", NULL };
static const char *save_extensions[] = { "sav", "eep", "eeprom", "sra", "srm", "ram", "fla", "flashram", NULL };
static const char *patch_extensions[] = { "aps", "bps", "ips", "pps", "ups", "xdelta", "vcdiff", NULL };
static const char *archive_extensions[] = { "zip", "rar", "7z", "tar", "gz", NULL };
static const char *image_extensions[] = { "png", "jpg", "gif", NULL };
static const char *music_extensions[] = { "mp3", "wav", "ogg", "wma", "flac", NULL };
static const char *controller_pak_extensions[] = { "mpk", "pak", NULL };
static const char *controller_pak_note_extensions[] = { "mpkn", "paknote", NULL };
static const char *emulator_extensions[] = { "nes", "smc", "gb", "gbc", "sms", "gg", "chf", NULL };
static const char *cheat_extensions[] = {"cht", "cheats", "datel", "gameshark", NULL};

/**
 * @brief Format the file extension into a human-readable file type string.
 *
 * @param name The filename including the extension.
 * @param info Pointer to the file information structure (used for flags).
 * @return Constant string describing the file type.
 */
static const char *format_file_type(char *name, file_info_t *info) {
    if (info->directory) {
        return "";
    } if (file_has_extensions(name, n64_rom_extensions)) {
        return " 类型：N64 ROM\n";
    } else if (file_has_extensions(name, text_extensions)) {
        return " 类型：文本文件\n";
    } else if (file_has_extensions(name, config_extensions)) {
        return " 类型：配置文件\n";
    } else if (file_has_extensions(name, save_extensions)) {
        return " 类型：N64 存档\n";
    } else if (file_has_extensions(name, patch_extensions)) {
        return " 类型：ROM 补丁\n";
    } else if (file_has_extensions(name, archive_extensions)) {
        return " 类型：压缩包\n";
    } else if (file_has_extensions(name, image_extensions)) {
        return " 类型：图像文件\n";
    } else if (file_has_extensions(name, music_extensions)) {
        return " 类型：音乐文件\n";
    } else if (file_has_extensions(name, controller_pak_extensions)) {
        info->pak_file_attributes.is_controller_pak_dump = true;
        return " 类型：手柄记忆卡文件\n";
    } else if (file_has_extensions(name, controller_pak_note_extensions)) {
        info->pak_file_attributes.is_controller_pak_dump_note = true;
        return " 类型：手柄记忆卡便笺\n";
    } else if (file_has_extensions(name, emulator_extensions)) {
        return " 类型：模拟器 ROM 文件\n";
    } else if (file_has_extensions(name, cheat_extensions)) {
        return " 类型：金手指文件\n";
    }
    return " 类型：未知文件\n";
}

/**
 * @brief Format the FAT attributes into a human-readable string.
 *
 * @param name The filename including the extension.
 * @param info Pointer to the file information structure (used for flags).
 * @return Constant string describing the FAT attributes.
 */
static const char *format_fat_file_attributes_type(char *name, file_info_t *info) {
    static char fat_attributes[64];
    size_t used = 0;
    (void)name;

    if (info->fat_file_attributes.is_read_only) {
        used += snprintf(fat_attributes + used, sizeof(fat_attributes) - used, "只读 ");
    }
    if (info->fat_file_attributes.is_hidden) {
        used += snprintf(fat_attributes + used, sizeof(fat_attributes) - used, "隐藏 ");
    }
    if (info->fat_file_attributes.is_system) {
        used += snprintf(fat_attributes + used, sizeof(fat_attributes) - used, "系统 ");
    }
    if (info->fat_file_attributes.is_archive) {
        used += snprintf(fat_attributes + used, sizeof(fat_attributes) - used, "存档 ");
    }
    if (used == 0) {
        snprintf(fat_attributes, sizeof(fat_attributes), "无特殊属性");
    }
    return fat_attributes;
}

/**
 * @brief Draw the file information UI component.
 *
 * @param filename Name of the file to display information for.
 * @param info Pointer to the file information structure.
 */
void ui_components_file_info_draw(char* filename, file_info_t *info) {
    if (!info) {
        return;
    }

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "条目信息\n"
        "\n"
        "%s",
        filename
    );

    const char *file_type = format_file_type(filename, info);
    const char *file_mode = info->directory ? "目录" : "文件";
    const char *zip_file_access = info->zip_file_attributes.encrypted ? "（已加密）" : info->zip_file_attributes.writeable ? "" : "（只读）";
    char modified[32];
    struct tm *modified_time = localtime(&info->mtime);
    if (!modified_time || strftime(modified, sizeof(modified), "%Y-%m-%d %H:%M", modified_time) == 0) {
        snprintf(modified, sizeof(modified), "未知");
    }
    if (info->zip_file_attributes.compressed_size > 0) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "\n"
            "\n"
            "\n"
            " 原始大小：%llu 字节\n"
            " 压缩后大小：%llu 字节\n"
            " 属性：%s %s %s\n"
            "%s"
            " 修改时间：%s\n"
            " CRC32：%08X",
            info->size,
            info->zip_file_attributes.compressed_size,
            file_mode,
            zip_file_access,
            format_fat_file_attributes_type(filename, info),
            file_type,
            modified,
            info->zip_file_attributes.crc32
        );
    } else if (info->directory) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "\n"
            "\n"
            "\n"
            " 属性：%s %s\n"
            "%s"
            " 修改时间：%s",
            file_mode,
            format_fat_file_attributes_type(filename, info),
            file_type,
            modified
        );
    }  else {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "\n"
            "\n"
            "\n"
            " 大小：%llu 字节\n"
            " 属性：%s %s\n"
            "%s"
            " 修改时间：%s",
            info->size,
            file_mode,
            format_fat_file_attributes_type(filename, info),
            file_type,
            modified
        );
    }
}
