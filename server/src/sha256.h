/* sha256.h - for player keys, run ids and the daily seed. */
#ifndef PGS_SHA256_H
#define PGS_SHA256_H

#include "core/base.h"

#define SHA256_BYTES 32u

typedef struct Sha256 {
    u32 state[8];
    u64 total;
    u8  block[64];
} Sha256;

void sha256_init(Sha256 *s);
void sha256_add(Sha256 *s, const void *data, size_t size);
void sha256_done(Sha256 *s, u8 out[SHA256_BYTES]);
void sha256(const void *data, size_t size, u8 out[SHA256_BYTES]);

#endif
