/**
 * @file labels_db.c
 * @brief 读取 Analogue 3D 的标签缩略图数据库。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "labels_db.h"

#define LABELS_KEYS_OFFSET 0x100
#define LABELS_KEYS_SIZE 0x4000
#define LABELS_DATA_OFFSET 0x4100
#define LABELS_SLOT_SIZE 25600
#define LABELS_WIDTH 74
#define LABELS_HEIGHT 86
#define LABELS_PIXEL_BYTES (LABELS_WIDTH * LABELS_HEIGHT * 4)
#define ROM_SIGNATURE_BYTES 8192
#define LABELS_MAX_COUNT (LABELS_KEYS_SIZE / sizeof(uint32_t))

static FILE *labels_file;
static uint32_t *label_ids;
static int label_count;

static uint32_t read_le32(const uint8_t *bytes) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint32_t labels_crc32(const uint8_t *bytes, size_t length) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < length; i++) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 1) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

void labels_db_free(void) {
    if (labels_file) fclose(labels_file);
    labels_file = NULL;
    free(label_ids);
    label_ids = NULL;
    label_count = 0;
}

bool labels_db_init(const char *path) {
    labels_db_free();
    FILE *file = fopen(path, "rb");
    if (!file) return false;

    uint8_t header[0x40];
    uint8_t *key_bytes = malloc(LABELS_KEYS_SIZE);
    if (!key_bytes) {
        fclose(file);
        return false;
    }
    bool valid = fread(header, sizeof(header), 1, file) == 1 &&
                 memcmp(&header[1], "Analogue-Co", 11) == 0 &&
                 fseek(file, LABELS_KEYS_OFFSET, SEEK_SET) == 0 &&
                 fread(key_bytes, LABELS_KEYS_SIZE, 1, file) == 1;
    if (!valid) {
        free(key_bytes);
        fclose(file);
        return false;
    }

    uint32_t *ids = malloc(LABELS_MAX_COUNT * sizeof(*ids));
    if (!ids) {
        free(key_bytes);
        fclose(file);
        return false;
    }
    uint32_t previous = 0;
    int count = 0;
    for (int i = 0; i < LABELS_MAX_COUNT; i++) {
        uint32_t id = read_le32(&key_bytes[i * 4]);
        if (id == 0xFFFFFFFFu || (i > 0 && id <= previous)) break;
        ids[count++] = id;
        previous = id;
    }
    free(key_bytes);
    if (!count) {
        free(ids);
        fclose(file);
        return false;
    }

    labels_file = file;
    label_ids = ids;
    label_count = count;
    return true;
}

bool labels_db_available(void) {
    return labels_file != NULL && label_count > 0;
}

bool labels_db_rom_id(const char *rom_path, uint32_t *id) {
    if (!rom_path || !id) return false;
    FILE *rom = fopen(rom_path, "rb");
    if (!rom) return false;

    uint8_t bytes[ROM_SIGNATURE_BYTES];
    size_t read = fread(bytes, 1, sizeof(bytes), rom);
    fclose(rom);
    if (read != sizeof(bytes)) return false;

    // Normalize N64 byte-swapped and little-endian ROMs to Z64 byte order.
    if (bytes[0] == 0x37 && bytes[1] == 0x80) {
        for (size_t i = 0; i < sizeof(bytes); i += 2) {
            uint8_t tmp = bytes[i];
            bytes[i] = bytes[i + 1];
            bytes[i + 1] = tmp;
        }
    } else if (bytes[0] == 0x40 && bytes[1] == 0x12) {
        for (size_t i = 0; i < sizeof(bytes); i += 4) {
            uint8_t a = bytes[i], b = bytes[i + 1];
            bytes[i] = bytes[i + 3];
            bytes[i + 1] = bytes[i + 2];
            bytes[i + 2] = b;
            bytes[i + 3] = a;
        }
    }
    *id = labels_crc32(bytes, sizeof(bytes));
    return true;
}

static int find_label(uint32_t id) {
    int low = 0, high = label_count - 1;
    while (low <= high) {
        int middle = low + (high - low) / 2;
        if (label_ids[middle] == id) return middle;
        if (label_ids[middle] < id) low = middle + 1;
        else high = middle - 1;
    }
    return -1;
}

bool labels_db_load(uint32_t id, surface_t *out) {
    if (!labels_db_available() || !out) return false;
    int index = find_label(id);
    if (index < 0) return false;

    uint8_t *bgra = malloc(LABELS_PIXEL_BYTES);
    if (!bgra) return false;
    long offset = LABELS_DATA_OFFSET + (long)index * LABELS_SLOT_SIZE;
    if (fseek(labels_file, offset, SEEK_SET) != 0 ||
        fread(bgra, LABELS_PIXEL_BYTES, 1, labels_file) != 1) {
        free(bgra);
        return false;
    }

    *out = surface_alloc(FMT_RGBA16, LABELS_THUMBNAIL_WIDTH, LABELS_THUMBNAIL_HEIGHT);
    if (!out->buffer) {
        free(bgra);
        return false;
    }

    // Average neighbouring source pixels horizontally while shrinking 74px to 56px.
    for (int y = 0; y < LABELS_THUMBNAIL_HEIGHT; y++) {
        uint8_t *row = (uint8_t *)out->buffer + y * out->stride;
        const uint8_t *src = &bgra[y * LABELS_WIDTH * 4];
        for (int x = 0; x < LABELS_THUMBNAIL_WIDTH; x++) {
            float x0 = (float)x * LABELS_WIDTH / LABELS_THUMBNAIL_WIDTH;
            float x1 = (float)(x + 1) * LABELS_WIDTH / LABELS_THUMBNAIL_WIDTH;
            float color[3] = {0};
            float total = 0;
            for (int sx = (int)x0; sx < LABELS_WIDTH && sx < x1; sx++) {
                float lo = sx > x0 ? (float)sx : x0;
                float hi = (sx + 1) < x1 ? (float)(sx + 1) : x1;
                float weight = hi - lo;
                if (weight <= 0) continue;
                const uint8_t *pixel = &src[sx * 4];
                color[0] += pixel[2] * weight;
                color[1] += pixel[1] * weight;
                color[2] += pixel[0] * weight;
                total += weight;
            }
            int r = (int)(color[0] / total + 0.5f);
            int g = (int)(color[1] / total + 0.5f);
            int b = (int)(color[2] / total + 0.5f);
            r = (r + 4) >> 3;
            g = (g + 4) >> 3;
            b = (b + 4) >> 3;
            if (r > 31) r = 31;
            if (g > 31) g = 31;
            if (b > 31) b = 31;
            ((uint16_t *)row)[x] = (uint16_t)((r << 11) | (g << 6) | (b << 1) | 1);
        }
    }
    free(bgra);
    return true;
}
