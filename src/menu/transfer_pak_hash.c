#include "transfer_pak_hash.h"

#include <string.h>

/* SHA-256 (FIPS 180-4) and reflected IEEE CRC-32, streamed in bounded memory. */
static uint32_t rotr(uint32_t n, unsigned int bits) {
    return (n >> bits) | (n << (32 - bits));
}

static void sha_block(tpak_hash_t *hash) {
    static const uint32_t k[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2,
    };
    uint32_t w[64];
    for (unsigned int i = 0; i < 16; i++) {
        const uint8_t *p = hash->block + i * 4;
        w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
    for (unsigned int i = 16; i < 64; i++) {
        uint32_t x = w[i-15], y = w[i-2];
        w[i] = w[i-16] + (rotr(x,7) ^ rotr(x,18) ^ (x >> 3)) +
               w[i-7] + (rotr(y,17) ^ rotr(y,19) ^ (y >> 10));
    }
    uint32_t a=hash->state[0], b=hash->state[1], c=hash->state[2], d=hash->state[3];
    uint32_t e=hash->state[4], f=hash->state[5], g=hash->state[6], h=hash->state[7];
    for (unsigned int i = 0; i < 64; i++) {
        uint32_t t1 = h + (rotr(e,6) ^ rotr(e,11) ^ rotr(e,25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
        uint32_t t2 = (rotr(a,2) ^ rotr(a,13) ^ rotr(a,22)) + ((a & b) ^ (a & c) ^ (b & c));
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    hash->state[0]+=a; hash->state[1]+=b; hash->state[2]+=c; hash->state[3]+=d;
    hash->state[4]+=e; hash->state[5]+=f; hash->state[6]+=g; hash->state[7]+=h;
}

void tpak_hash_init(tpak_hash_t *hash) {
    *hash = (tpak_hash_t){.crc=0xffffffffu, .state={
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19}};
}

void tpak_hash_update(tpak_hash_t *hash, const uint8_t *data, size_t size) {
    hash->bytes += size;
    for (size_t i=0; i<size; i++) {
        hash->crc ^= data[i];
        for (unsigned int j=0; j<8; j++) {
            hash->crc = (hash->crc >> 1) ^ (0xedb88320u & (0u - (hash->crc & 1u)));
        }
        hash->block[hash->used++] = data[i];
        if (hash->used == sizeof(hash->block)) {
            sha_block(hash);
            hash->used = 0;
        }
    }
}

void tpak_hash_finish(tpak_hash_t *hash, uint32_t *crc, char sha[65]) {
    uint64_t bits = hash->bytes * 8;
    *crc = hash->crc ^ 0xffffffffu;
    hash->block[hash->used++] = 0x80;
    if (hash->used > 56) {
        memset(hash->block + hash->used, 0, 64 - hash->used);
        sha_block(hash);
        hash->used = 0;
    }
    memset(hash->block + hash->used, 0, 56 - hash->used);
    for (unsigned int i=0; i<8; i++) {
        hash->block[63-i] = (uint8_t)(bits >> (i*8));
    }
    sha_block(hash);
    static const char hex[] = "0123456789abcdef";
    for (unsigned int i=0; i<64; i++) {
        sha[i] = hex[(hash->state[i/8] >> (28 - 4*(i%8))) & 15];
    }
    sha[64] = '\0';
}
