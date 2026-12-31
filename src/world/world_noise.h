/* world_noise.h - the integer noise every world generator shares.
 *
 * Only world.c, highlands.c, sites.c and dungeon.c include this. Everything is pure
 * integer math on (seed, position), so any machine computes the same world.
 * Any change here reshapes every world: bump SIM_VERSION.
 */
#ifndef PG_WORLD_NOISE_H
#define PG_WORLD_NOISE_H

#include "../core/fixed.h"
#include "../core/hash.h"

/* Integer hash of a lattice point. */
static inline u32 lattice_hash(u64 seed, i32 x, i32 z)
{
    u64 h = seed ^ cell_bits(x, z);
    h ^= h >> 30; h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 27; h *= 0x94D049BB133111EBULL;
    h ^= h >> 31;
    return (u32)(h >> 32);
}

static inline fx lattice_value(u64 seed, i32 x, i32 z) { return (fx)(lattice_hash(seed, x, z) >> 16); }  /* [0, 1) */

static inline fx smoothstep01(fx t) { return fx_mul(fx_mul(t, t), FX_INT(3) - 2 * t); }

static inline fx lerp_fx(fx a, fx b, fx t) { return a + fx_mul(b - a, t); }

/* Value noise in [0, 1) with a cell size of 2^cell_bits metres. */
static inline fx value_noise(u64 seed, fx x, fx z, int cell_bits)
{
    int shift = FX_SHIFT + cell_bits;
    i32 ix = x >> shift, iz = z >> shift;
    fx fx_ = (fx)(((i64)x - ((i64)ix << shift)) >> cell_bits);
    fx fz  = (fx)(((i64)z - ((i64)iz << shift)) >> cell_bits);
    fx sx = smoothstep01(fx_), sz = smoothstep01(fz);
    fx a = lattice_value(seed, ix, iz),     b = lattice_value(seed, ix + 1, iz);
    fx c = lattice_value(seed, ix, iz + 1), d = lattice_value(seed, ix + 1, iz + 1);
    return lerp_fx(lerp_fx(a, b, sx), lerp_fx(c, d, sx), sz);
}

/* Seeds for the separate noise layers, derived from the world seed.
 * Numbers in use: 1-5 terrain and woods, 9 props, 11-12 corruption,
 * 20-25 roads, sites and encounters, 30 dungeons, 31-38 rivers, 40-44 cascades
 * and relief, 50-57 brooks and gloom, 60-76 highlands. */
#define LAYER_SEED(world_seed, n) ((world_seed) * 0x2545F4914F6CDD1DULL + (u64)(n) * 0x9E3779B97F4A7C15ULL)

#endif
