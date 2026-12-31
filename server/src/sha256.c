#include "sha256.h"

#include <string.h>

static const u32 K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static u32 ror(u32 v, u32 n) { return (v >> n) | (v << (32u - n)); }

static void add_block(Sha256 *s)
{
    u32 w[64], v[8];
    for (u32 i = 0; i < 16; ++i) {
        const u8 *b = s->block + i * 4;
        w[i] = ((u32)b[0] << 24) | ((u32)b[1] << 16) | ((u32)b[2] << 8) | b[3];
    }
    for (u32 i = 16; i < 64; ++i) {
        u32 a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (ror(a, 7) ^ ror(a, 18) ^ (a >> 3)) + w[i - 7] + (ror(b, 17) ^ ror(b, 19) ^ (b >> 10));
    }
    memcpy(v, s->state, sizeof v);
    for (u32 i = 0; i < 64; ++i) {
        u32 t1 = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
        u32 t2 = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 7 * sizeof v[0]);
        v[4] += t1;
        v[0] = t1 + t2;
    }
    for (u32 i = 0; i < 8; ++i) s->state[i] += v[i];
}

void sha256_init(Sha256 *s)
{
    static const u32 START[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->state, START, sizeof START);
    s->total = 0;
}

void sha256_add(Sha256 *s, const void *data, size_t size)
{
    const u8 *p = data;
    while (size > 0) {
        size_t at = (size_t)(s->total % 64u), n = PG_MIN(size, 64u - at);
        memcpy(s->block + at, p, n);
        s->total += n;
        p += n;
        size -= n;
        if (at + n == 64u) add_block(s);
    }
}

void sha256_done(Sha256 *s, u8 out[SHA256_BYTES])
{
    static const u8 PAD[64] = { 0x80 };
    u64 bits = s->total * 8u;
    u8 length[8];
    for (u32 i = 0; i < 8; ++i) length[i] = (u8)(bits >> (56u - 8u * i));
    sha256_add(s, PAD, (size_t)(s->total % 64u < 56u ? 56u - s->total % 64u : 120u - s->total % 64u));
    sha256_add(s, length, sizeof length);
    for (u32 i = 0; i < SHA256_BYTES; ++i) out[i] = (u8)(s->state[i / 4] >> (24u - 8u * (i % 4)));
}

void sha256(const void *data, size_t size, u8 out[SHA256_BYTES])
{
    Sha256 s;
    sha256_init(&s);
    sha256_add(&s, data, size);
    sha256_done(&s, out);
}
