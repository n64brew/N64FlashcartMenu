/**
 * @file label_preview.h
 * @brief A3D 标签预览图加载（labels.db / /menu/labels PNG）
 */
#ifndef LABEL_PREVIEW_H__
#define LABEL_PREVIEW_H__

#include <stdbool.h>
#include <stddef.h>
#include <libdragon.h>

/**
 * @brief 从 labels.db 读取 ROM 对应标签并生成 RGBA16 surface（调用者 free）。
 * @return 成功返回 surface 指针（使用 calloc，需 free），失败返回 NULL。
 */
surface_t *label_preview_load_labels_db(
    const char *storage_prefix,
    const char *rom_path);

#endif
