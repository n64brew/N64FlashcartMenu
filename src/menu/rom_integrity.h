#ifndef ROM_INTEGRITY_H__
#define ROM_INTEGRITY_H__

#include <stdint.h>
#include <stddef.h>

typedef enum {
    ROM_INTEGRITY_IDLE,
    ROM_INTEGRITY_RUNNING,
    ROM_INTEGRITY_MATCH,
    ROM_INTEGRITY_UNKNOWN,
    ROM_INTEGRITY_INVALID,
    ROM_INTEGRITY_IO_ERROR,
    ROM_INTEGRITY_CANCELLED
} rom_integrity_status_t;

/* One read-only scan. Start, step once per frame, or cancel. */
rom_integrity_status_t rom_integrity_start(const char *filename);
rom_integrity_status_t rom_integrity_step(void);
void rom_integrity_cancel(void);
float rom_integrity_progress(void);
uint32_t rom_integrity_crc32(void);
const char *rom_integrity_database_version(void);
const char *rom_integrity_database_source(void);

/* Exact lookup of canonical big-endian size and both full-file hashes. */
int rom_integrity_reference_match(uint32_t size, uint32_t crc, const uint8_t sha1[20]);

#endif
