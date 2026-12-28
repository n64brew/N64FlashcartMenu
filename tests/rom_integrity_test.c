#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <unistd.h>

#include "../src/menu/rom_integrity.c"

static void test_hashes(void) {
    sha1_t s = { .h = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u, 0xc3d2e1f0u} };
    const uint8_t expected[] = {0xa9,0x99,0x3e,0x36,0x47,0x06,0x81,0x6a,0xba,0x3e,
        0x25,0x71,0x78,0x50,0xc2,0x6c,0x9c,0xd0,0xd8,0x9d};
    uint8_t digest[20];
    sha1_update(&s, (const uint8_t *)"a", 1);
    sha1_update(&s, (const uint8_t *)"bc", 2);
    sha1_final(&s, digest);
    assert(!memcmp(digest, expected, sizeof(digest)));
    crc_init();
    assert((crc_update(UINT32_MAX, (const uint8_t *)"123456789", 9) ^ UINT32_MAX) == 0xcbf43926u);
}

static void test_table(void) {
    size_t count = sizeof(rom_checksums) / sizeof(rom_checksums[0]);
    assert(count > 1000);
    for (size_t i = 0; i < count; i++) {
        const rom_checksum_record_t *r = &rom_checksums[i];
        assert(rom_integrity_reference_match(r->size, r->crc, r->sha1));
        if (i) {
            const rom_checksum_record_t *p = &rom_checksums[i-1];
            assert(p->size < r->size || (p->size == r->size &&
                (p->crc < r->crc || (p->crc == r->crc && memcmp(p->sha1, r->sha1, 20) < 0))));
        }
    }
    uint8_t wrong[20] = {0};
    assert(!rom_integrity_reference_match(rom_checksums[0].size, rom_checksums[0].crc, wrong));
}

static uint8_t data[CHUNK_SIZE + 64];

static void write_file(const char *path, unsigned swap, size_t size) {
    FILE *f = fopen(path, "wb");
    assert(f);
    for (size_t i = 0; i < size; i++) {
        assert(fputc(data[i ^ swap], f) != EOF);
    }
    assert(!fclose(f));
}

static void test_scans(void) {
    char filename[] = "/tmp/n64-rom-integrity-XXXXXX";
    int fd = mkstemp(filename);
    assert(fd >= 0);
    assert(!close(fd));
    for (size_t i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i * 37 + 17);
    memcpy(data, "\x80\x37\x12\x40", 4);
    uint32_t canonical_crc = 0;
    uint8_t canonical_sha[20];
    for (unsigned swap = 0; swap <= 3; swap += swap == 0 ? 1 : 2) {
        write_file(filename, swap, sizeof(data));
        assert(rom_integrity_start(filename) == ROM_INTEGRITY_RUNNING);
        assert(rom_integrity_step() == ROM_INTEGRITY_RUNNING);
        assert(rom_integrity_progress() > 0 && rom_integrity_progress() < 1);
        assert(rom_integrity_step() == ROM_INTEGRITY_UNKNOWN);
        uint8_t digest[20];
        for (unsigned i = 0; i < 20; i++) {
            digest[i] = (uint8_t)(scan.sha.h[i/4] >> (24 - (i%4)*8));
        }
        assert(rom_integrity_progress() == 1);
        if (!swap) {
            canonical_crc = rom_integrity_crc32();
            assert(canonical_crc == 0x3feddd25u);
            const uint8_t expected[] = {0x64,0x2f,0x6a,0xe7,0x1e,0x6c,0x09,0x83,0xdc,0x64,
                0x32,0xec,0x3b,0x7c,0x5c,0x50,0xc6,0x1c,0x1e,0xb5};
            assert(!memcmp(digest, expected, 20));
            memcpy(canonical_sha, digest, 20);
        } else {
            assert(rom_integrity_crc32() == canonical_crc);
            assert(!memcmp(digest, canonical_sha, 20));
        }
        assert(!scan.file && !scan.buffer);
    }
    assert(rom_integrity_start(filename) == ROM_INTEGRITY_RUNNING);
    rom_integrity_cancel();
    assert(rom_integrity_step() == ROM_INTEGRITY_CANCELLED);
    assert(!scan.file && !scan.buffer);
    write_file(filename, 0, sizeof(data));
    assert(rom_integrity_start(filename) == ROM_INTEGRITY_RUNNING);
    assert(!truncate(filename, CHUNK_SIZE));
    assert(rom_integrity_step() == ROM_INTEGRITY_RUNNING);
    assert(rom_integrity_step() == ROM_INTEGRITY_IO_ERROR);
    assert(!scan.file && !scan.buffer);
    write_file(filename, 0, sizeof(data) - 1);
    assert(rom_integrity_start(filename) == ROM_INTEGRITY_RUNNING);
    assert(rom_integrity_step() == ROM_INTEGRITY_RUNNING);
    assert(rom_integrity_step() == ROM_INTEGRITY_UNKNOWN);
    write_file(filename, 0, 4);
    assert(rom_integrity_start(filename) == ROM_INTEGRITY_INVALID);
    data[0] = 0;
    write_file(filename, 0, sizeof(data));
    assert(rom_integrity_start(filename) == ROM_INTEGRITY_INVALID);
    assert(!unlink(filename));
    assert(rom_integrity_start(filename) == ROM_INTEGRITY_IO_ERROR);
}

int main(void) {
    test_hashes();
    test_table();
    test_scans();
    puts("ROM integrity tests passed");
    return 0;
}
