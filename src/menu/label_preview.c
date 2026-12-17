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
#define ROM_ID_CACHE_SIZE    64

static uint32_t crc_table[256];
static bool crc_table_ready = false;

/* ROM 路径 -> CRC32 签名缓存，避免重复读取 ROM 前 8KB */
typedef struct {
    uint32_t path_hash;
    uint32_t id;
    bool valid;
} rom_id_cache_t;
static rom_id_cache_t rom_id_cache[ROM_ID_CACHE_SIZE];

/* labels.db 缓存：文件句柄和索引表只加载一次 */
static FILE *db_file = NULL;
static uint32_t *db_keys = NULL;
static int db_key_count = 0;
static bool db_tried = false;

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

static uint32_t path_hash(const char *p) {
    uint32_t h = 2166136261u;
    while (*p) {
        h ^= (uint8_t)*p++;
        h *= 16777619u;
    }
    return h;
}

static bool rom_id_from_path(const char *rom_path, uint32_t *id) {
    uint32_t h = path_hash(rom_path);
    rom_id_cache_t *cache = &rom_id_cache[h % ROM_ID_CACHE_SIZE];
    if (cache->valid && cache->path_hash == h) {
        *id = cache->id;
        return true;
    }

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

    cache->path_hash = h;
    cache->id = *id;
    cache->valid = true;
    return true;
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

static bool labels_db_open(const char *storage_prefix) {
    if (db_tried) {
        return db_file != NULL;
    }
    db_tried = true;

    path_t *p = path_init(storage_prefix, "menu/labels.db");
    FILE *f = fopen(path_get(p), "rb");
    path_free(p);
    if (!f) return false;

    uint8_t header[0x40];
    if (fread(header, sizeof(header), 1, f) != 1 ||
        memcmp(&header[1], "Analogue-Co", 11) != 0) {
        fclose(f);
        return false;
    }

    uint32_t *table = malloc(A3D_KEYS_SIZE);
    if (!table) {
        fclose(f);
        return false;
    }
    if (fseek(f, A3D_KEYS_OFFSET, SEEK_SET) != 0 ||
        fread(table, A3D_KEYS_SIZE, 1, f) != 1) {
        free(table);
        fclose(f);
        return false;
    }

    int max_keys = A3D_KEYS_SIZE / 4;
    uint32_t previous = 0;
    int key_count = 0;
    for (int i = 0; i < max_keys; i++) {
        uint32_t key = read_le32((const uint8_t *)&table[i]);
        if (key == 0xFFFFFFFFu || (i > 0 && key <= previous)) {
            break;
        }
        previous = key;
        key_count++;
    }
    if (key_count == 0) {
        free(table);
        fclose(f);
        return false;
    }

    db_file = f;
    db_keys = table;
    db_key_count = key_count;
    return true;
}

static surface_t *load_cached(
    const char *storage_prefix,
    uint32_t rom_id) {
    if (!labels_db_open(storage_prefix)) return NULL;

    int found = -1;
    int lo = 0, hi = db_key_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t key = read_le32((const uint8_t *)&db_keys[mid]);
        if (key == rom_id) {
            found = mid;
            break;
        } else if (key < rom_id) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    if (found < 0) return NULL;

    uint8_t *bgra = malloc(A3D_LABEL_WIDTH * A3D_LABEL_HEIGHT * 4);
    if (!bgra) return NULL;

    bool ok = (fseek(db_file, A3D_DATA_OFFSET + (long)found * A3D_SLOT_SIZE, SEEK_SET) == 0) &&
              (fread(bgra, A3D_LABEL_WIDTH * A3D_LABEL_HEIGHT * 4, 1, db_file) == 1);

    surface_t *surface = ok ? slot_to_surface(bgra) : NULL;
    free(bgra);
    return surface;
}

surface_t *label_preview_load_labels_db(
    const char *storage_prefix,
    const char *rom_path) {
    uint32_t rom_id;
    if (!rom_id_from_path(rom_path, &rom_id)) return NULL;
    return load_cached(storage_prefix, rom_id);
}
