#include "rom_integrity.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHUNK_SIZE (64u * 1024u)

typedef struct {
    uint32_t size;
    uint32_t crc;
    uint8_t sha1[20];
} rom_checksum_record_t;

#include "rom_checksums.inc"

typedef struct {
    uint32_t h[5];
    uint64_t length;
    uint8_t block[64];
    size_t used;
} sha1_t;

static uint32_t rol(uint32_t x, unsigned shift) {
    return (x << shift) | (x >> (32 - shift));
}

static void sha1_block(sha1_t *s, const uint8_t *p) {
    uint32_t w[16];
    for (unsigned i = 0; i < 16; i++) {
        w[i] = ((uint32_t)p[4*i] << 24) | ((uint32_t)p[4*i+1] << 16) |
            ((uint32_t)p[4*i+2] << 8) | p[4*i+3];
    }
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (unsigned i = 0; i < 80; i++) {
        if (i >= 16) {
            w[i & 15] = rol(w[(i-3)&15] ^ w[(i-8)&15] ^ w[(i-14)&15] ^ w[i&15], 1);
        }
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | (~b & d); k = 0x5a827999u;
        } else if (i < 40) {
            f = b ^ c ^ d; k = 0x6ed9eba1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdcu;
        } else {
            f = b ^ c ^ d; k = 0xca62c1d6u;
        }
        uint32_t t = rol(a, 5) + f + e + k + w[i&15];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}

static void sha1_update(sha1_t *s, const uint8_t *p, size_t n) {
    s->length += n;
    if (s->used) {
        size_t take = 64 - s->used;
        if (take > n) take = n;
        memcpy(s->block + s->used, p, take);
        s->used += take; p += take; n -= take;
        if (s->used == 64) {
            sha1_block(s, s->block);
            s->used = 0;
        }
    }
    while (n >= 64) {
        sha1_block(s, p);
        p += 64; n -= 64;
    }
    if (n) {
        memcpy(s->block, p, n);
        s->used = n;
    }
}

static void sha1_final(sha1_t *s, uint8_t digest[20]) {
    uint64_t bits = s->length * 8;
    uint8_t pad[128] = {0x80};
    size_t padding = s->used < 56 ? 56 - s->used : 120 - s->used;
    for (unsigned i = 0; i < 8; i++) {
        pad[padding + i] = (uint8_t)(bits >> (56 - i * 8));
    }
    sha1_update(s, pad, padding + 8);
    for (unsigned i = 0; i < 20; i++) {
        digest[i] = (uint8_t)(s->h[i/4] >> (24 - (i%4)*8));
    }
}

static uint32_t crc_table[256];

static void crc_init(void) {
    for (unsigned i = 0; i < 256; i++) {
        uint32_t v = i;
        for (unsigned bit = 0; bit < 8; bit++) {
            v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
        }
        crc_table[i] = v;
    }
}

static uint32_t crc_update(uint32_t crc, const uint8_t *data, size_t count) {
    while (count--) {
        crc = (crc >> 8) ^ crc_table[(crc ^ *data++) & 255];
    }
    return crc;
}

int rom_integrity_reference_match(uint32_t size, uint32_t crc, const uint8_t sha1[20]) {
    size_t lo = 0, hi = sizeof(rom_checksums) / sizeof(rom_checksums[0]);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const rom_checksum_record_t *r = &rom_checksums[mid];
        int cmp = size < r->size ? -1 : size > r->size ? 1 :
            crc < r->crc ? -1 : crc > r->crc ? 1 : memcmp(sha1, r->sha1, 20);
        if (cmp == 0) return 1;
        if (cmp < 0) hi = mid;
        else lo = mid + 1;
    }
    return 0;
}

static struct {
    FILE *file;
    uint8_t *buffer;
    uint32_t size, done, crc;
    unsigned swap;
    sha1_t sha;
    rom_integrity_status_t status;
} scan;

static rom_integrity_status_t finish(rom_integrity_status_t status) {
    if (scan.file) fclose(scan.file);
    free(scan.buffer);
    scan.file = NULL;
    scan.buffer = NULL;
    return scan.status = status;
}

void rom_integrity_cancel(void) {
    if (scan.status == ROM_INTEGRITY_RUNNING) finish(ROM_INTEGRITY_CANCELLED);
}

rom_integrity_status_t rom_integrity_start(const char *filename) {
    rom_integrity_cancel();
    memset(&scan, 0, sizeof(scan));
    scan.file = fopen(filename, "rb");
    if (!scan.file) return finish(ROM_INTEGRITY_IO_ERROR);
    if (fseek(scan.file, 0, SEEK_END)) return finish(ROM_INTEGRITY_IO_ERROR);
    long size = ftell(scan.file);
    if (size < 0 || fseek(scan.file, 0, SEEK_SET)) return finish(ROM_INTEGRITY_IO_ERROR);
    if (size < 4096 || (uint64_t)size > UINT32_MAX) return finish(ROM_INTEGRITY_INVALID);
    scan.size = (uint32_t)size;
    uint8_t magic[4];
    if (fread(magic, 1, 4, scan.file) != 4) return finish(ROM_INTEGRITY_IO_ERROR);
    if (!memcmp(magic, "\x80\x37\x12\x40", 4)) scan.swap = 0;
    else if (!memcmp(magic, "\x37\x80\x40\x12", 4)) scan.swap = 1;
    else if (!memcmp(magic, "\x40\x12\x37\x80", 4)) scan.swap = 3;
    else return finish(ROM_INTEGRITY_INVALID);
    if (scan.swap && (scan.size & scan.swap)) return finish(ROM_INTEGRITY_INVALID);
    if (fseek(scan.file, 0, SEEK_SET)) return finish(ROM_INTEGRITY_IO_ERROR);
    scan.buffer = malloc(CHUNK_SIZE);
    if (!scan.buffer) return finish(ROM_INTEGRITY_IO_ERROR);
    scan.sha = (sha1_t){ .h = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u, 0xc3d2e1f0u} };
    crc_init();
    scan.crc = UINT32_MAX;
    return scan.status = ROM_INTEGRITY_RUNNING;
}

rom_integrity_status_t rom_integrity_step(void) {
    if (scan.status != ROM_INTEGRITY_RUNNING) return scan.status;
    size_t count = scan.size - scan.done;
    if (count > CHUNK_SIZE) count = CHUNK_SIZE;
    if (fread(scan.buffer, 1, count, scan.file) != count) return finish(ROM_INTEGRITY_IO_ERROR);
    if (scan.swap) {
        for (size_t i = 0; i < count; i++) {
            size_t j = i ^ scan.swap;
            if (i < j) {
                uint8_t tmp = scan.buffer[i];
                scan.buffer[i] = scan.buffer[j];
                scan.buffer[j] = tmp;
            }
        }
    }
    scan.crc = crc_update(scan.crc, scan.buffer, count);
    sha1_update(&scan.sha, scan.buffer, count);
    scan.done += count;
    if (scan.done != scan.size) return scan.status;
    if (fgetc(scan.file) != EOF || ferror(scan.file)) return finish(ROM_INTEGRITY_IO_ERROR);
    uint8_t digest[20];
    sha1_final(&scan.sha, digest);
    scan.crc ^= UINT32_MAX;
    return finish(rom_integrity_reference_match(scan.size, scan.crc, digest) ?
        ROM_INTEGRITY_MATCH : ROM_INTEGRITY_UNKNOWN);
}

float rom_integrity_progress(void) {
    return scan.size ? (float)scan.done / (float)scan.size : 0;
}

uint32_t rom_integrity_crc32(void) {
    return scan.crc;
}

const char *rom_integrity_database_version(void) {
    return ROM_CHECKSUM_DATABASE_VERSION;
}

const char *rom_integrity_database_source(void) {
    return ROM_CHECKSUM_DATABASE_SOURCE;
}
