/* rng.h - PCG32 random number generator with explicit state.
 *
 * There is no global RNG. Each owner (the simulation, a loot roll, a level
 * generator) holds its own Rng, so adding a random call in one system can never
 * shift the numbers another system sees. That keeps seeds stable across
 * patches, which speedrunners and seed-based races depend on.
 */
#ifndef PG_RNG_H
#define PG_RNG_H

#include "base.h"

typedef struct Rng {
    u64 state;
    u64 inc;
} Rng;

void rng_seed(Rng *rng, u64 seed, u64 stream);
u32  rng_next(Rng *rng);
/* Uniform integer in [lo, hi], without modulo bias. */
i32  rng_range(Rng *rng, i32 lo, i32 hi);

/* Derives an independent seed for a subsystem from the run seed and a tag,
 * e.g. rng_derive_seed(run_seed, "loot"). */
u64  rng_derive_seed(u64 seed, const char *tag);

#endif
