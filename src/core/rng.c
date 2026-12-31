#include "rng.h"
#include "hash.h"

void rng_seed(Rng *rng, u64 seed, u64 stream)
{
    rng->state = 0;
    rng->inc = (stream << 1) | 1u;
    rng_next(rng);
    rng->state += seed;
    rng_next(rng);
}

u32 rng_next(Rng *rng)
{
    u64 old = rng->state;
    rng->state = old * 6364136223846793005ULL + rng->inc;
    u32 xorshifted = (u32)(((old >> 18) ^ old) >> 27);
    u32 rot = (u32)(old >> 59);
    return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31));
}

i32 rng_range(Rng *rng, i32 lo, i32 hi)
{
    assert(lo <= hi);
    u32 span = (u32)(hi - lo) + 1u;
    if (span == 0) return (i32)rng_next(rng);  /* full 32-bit range */
    u32 threshold = (0u - span) % span;
    for (;;) {
        u32 r = rng_next(rng);
        if (r >= threshold) return lo + (i32)(r % span);
    }
}

u64 rng_derive_seed(u64 seed, const char *tag)
{
    Hasher h;
    hasher_init(&h);
    hasher_u64(&h, seed);
    while (*tag) hasher_u8(&h, (u8)*tag++);
    return hasher_finish(&h);
}
