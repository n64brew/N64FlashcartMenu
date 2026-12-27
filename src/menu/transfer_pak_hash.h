#ifndef TRANSFER_PAK_HASH_H__
#define TRANSFER_PAK_HASH_H__

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t crc, state[8];
    uint64_t bytes;
    uint8_t block[64];
    size_t used;
} tpak_hash_t;

void tpak_hash_init(tpak_hash_t *hash);
void tpak_hash_update(tpak_hash_t *hash, const uint8_t *data, size_t size);
void tpak_hash_finish(tpak_hash_t *hash, uint32_t *crc, char sha[65]);

#endif
