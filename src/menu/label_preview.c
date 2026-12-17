/**
 * @file label_preview.c
 * @brief A3D 标签预览图加载（labels.db / /menu/labels PNG）
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "label_preview.h"
#include "path.h"
#include "utils/fs.h"

#define A3D_LABEL_WIDTH      74
#define A3D_LABEL_HEIGHT     86
#define A3D_KEYS_OFFSET      0x100
#define A3D_KEYS_SIZE        0x4000
#define A3D_DATA_OFFSET      0x4100
#define A3D_SLOT_SIZE        25600
#define A3D_ROM_ID_BYTES     8192

static uint32_t crc_table[256];
static bool crc_table_ready = false;

static void crc_table_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) {
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        crc_table[i] = c;
    }
    crc_table_ready = true;
}

static uint32_t crc32_ieee(const uint8_t *data, size_t len) {
    if (!crc_table_ready) {
        crc_table_init();
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        c = crc_table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

static inline uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool rom_id_from_path(const char *rom_path, uint32_t *id) {
    FILE *f = fopen(rom_path, "rb");
    if (!f) return false;
    uint8_t *buf = malloc(A3D_ROM_ID_BYTES);
    if (!buf) {
        fclose(f);
        return false;
    }
    size_t got = fread(buf, 1, A3D_ROM_ID_BYTES, f);
    fclose(f);
    if (got != A3D_ROM_ID_BYTES) {
        free(buf);
        return false;
    }

    // 统一转换为 Z64（大端）字节序
    if (buf[0] == 0x37 && buf[1] == 0x80) {
        for (size_t i = 0; i < A3D_ROM_ID_BYTES; i += 2) {
            uint8_t t = buf[i]; buf[i] = buf[i + 1]; buf[i + 1] = t;
        }
    } else if (buf[0] == 0x40 && buf[1] == 0x12) {
        for (size_t i = 0; i < A3D_ROM_ID_BYTES; i += 4) {
            uint8_t a = buf[i], b = buf[i + 1];
            buf[i] = buf[i + 3]; buf[i + 1] = buf[i + 2];
            buf[i + 2] = b; buf[i + 3] = a;
        }
    }

    *id = crc32_ieee(buf, A3D_ROM_ID_BYTES);
    free(buf);
    return true;
}

bool label_preview_find_png(
    const char *storage_prefix,
    const char *rom_name,
    bool is_disk,
    char *out_path,
    size_t out_len) {
    const char *dot = strrchr(rom_name, '.');
    size_t base_len = dot ? (size_t)(dot - rom_name) : strlen(rom_name);
    if (base_len == 0 || base_len + 5 >= out_len) return false;

    // 按磁盘优先 dd-labels，卡带优先 labels；另一个目录作为回退
    const char *dirs[2];
    int dir_count;
    if (is_disk) {
        dirs[0] = "menu/dd-labels";
        dirs[1] = "menu/labels";
        dir_count = 2;
    } else {
        dirs[0] = "menu/labels";
        dirs[1] = "menu/dd-labels";
        dir_count = 2;
    }

    char name[256];
    if (base_len + 5 > sizeof(name)) return false;
    memcpy(name, rom_name, base_len);
    memcpy(name + base_len, ".png", 5);

    for (int i = 0; i < dir_count; i++) {
        path_t *p = path_init(storage_prefix, (char *)dirs[i]);
        path_push(p, name);
        if (file_exists(path_get(p))) {
            const char *full = path_get(p);
            if (strlen(full) + 1 <= out_len) {
                strcpy(out_path, full);
                path_free(p);
                return true;
            }
        }
        path_free(p);
    }
    return false;
}

static surface_t *slot_to_surface(const uint8_t *bgra) {
    surface_t *out = calloc(1, sizeof(surface_t));
    if (!out) return NULL;

    *out = surface_alloc(FMT_RGBA16, A3D_LABEL_WIDTH, A3D_LABEL_HEIGHT);
    if (!out->buffer) {
        free(out);
        return NULL;
    }

    for (int y = 0; y < A3D_LABEL_HEIGHT; y++) {
        uint16_t *dst = (uint16_t *)((uint8_t *)out->buffer + y * out->stride);
        const uint8_t *src = &bgra[y * A3D_LABEL_WIDTH * 4];
        for (int x = 0; x < A3D_LABEL_WIDTH; x++) {
            const uint8_t *p = &src[x * 4];
            uint32_t r = (p[2] + 4) >> 3;
            uint32_t g = (p[1] + 4) >> 3;
            uint32_t b = (p[0] + 4) >> 3;
            if (r > 31) r = 31;
            if (g > 31) g = 31;
            if (b > 31) b = 31;
            dst[x] = (uint16_t)((r << 11) | (g << 6) | (b << 1) | 1);
        }
    }
    return out;
}

static surface_t *load_from_db_path(
    const char *db_path,
    uint32_t rom_id) {
    FILE *f = fopen(db_path, "rb");
    if (!f) return NULL;

    uint8_t header[0x40];
    if (fread(header, sizeof(header), 1, f) != 1 ||
        memcmp(&header[1], "Analogue-Co", 11) != 0) {
        fclose(f);
        return NULL;
    }

    uint8_t *table = malloc(A3D_KEYS_SIZE);
    if (!table) {
        fclose(f);
        return NULL;
    }
    if (fseek(f, A3D_KEYS_OFFSET, SEEK_SET) != 0 ||
        fread(table, A3D_KEYS_SIZE, 1, f) != 1) {
        free(table);
        fclose(f);
        return NULL;
    }

    int max_keys = A3D_KEYS_SIZE / 4;
    uint32_t previous = 0;
    int key_count = 0;
    for (int i = 0; i < max_keys; i++) {
        uint32_t key = read_le32(&table[i * 4]);
        if (key == 0xFFFFFFFFu || (i > 0 && key <= previous)) {
            break;
        }
        previous = key;
        key_count++;
    }

    int found = -1;
    int lo = 0, hi = key_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t key = read_le32(&table[mid * 4]);
        if (key == rom_id) {
            found = mid;
            break;
        } else if (key < rom_id) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    free(table);

    if (found < 0) {
        fclose(f);
        return NULL;
    }

    uint8_t *bgra = malloc(A3D_LABEL_WIDTH * A3D_LABEL_HEIGHT * 4);
    if (!bgra) {
        fclose(f);
        return NULL;
    }

    bool ok = (fseek(f, A3D_DATA_OFFSET + (long)found * A3D_SLOT_SIZE, SEEK_SET) == 0) &&
              (fread(bgra, A3D_LABEL_WIDTH * A3D_LABEL_HEIGHT * 4, 1, f) == 1);
    fclose(f);

    surface_t *surface = ok ? slot_to_surface(bgra) : NULL;
    free(bgra);
    return surface;
}

surface_t *label_preview_load_labels_db(
    const char *storage_prefix,
    const char *rom_path) {
    uint32_t rom_id;
    if (!rom_id_from_path(rom_path, &rom_id)) return NULL;

    static const char *paths[] = {
        "menu/labels.db",
        "labels.db",
        "Library/N64/Images/labels.db",
    };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        path_t *p = path_init(storage_prefix, (char *)paths[i]);
        surface_t *s = load_from_db_path(path_get(p), rom_id);
        path_free(p);
        if (s) return s;
    }
    return NULL;
}
