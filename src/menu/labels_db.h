/**
 * @file labels_db.h
 * @brief Analogue 3D labels.db 读取器。
 */
#ifndef LABELS_DB_H__
#define LABELS_DB_H__

#include <stdbool.h>
#include <stdint.h>
#include <libdragon.h>

#define LABELS_THUMBNAIL_WIDTH 56
#define LABELS_THUMBNAIL_HEIGHT 86

bool labels_db_init(const char *path);
void labels_db_free(void);
bool labels_db_available(void);
bool labels_db_rom_id(const char *rom_path, uint32_t *id);
bool labels_db_load(uint32_t id, surface_t *out);

#endif
