#include "altar.h"
#include "../core/hash.h"
#include "../core/rng.h"
#include "../world/world.h"

#define CANDIDATES   8
#define CELL_MARGIN  24                   /* metres kept free at the cell's edge */
#define FREE_RADIUS  FX_RATIO(25, 10)     /* no trunk or rock this close to the stone */
#define MAX_RISE     FX_RATIO(25, 10)     /* across that circle: an altar needs a level spot */

i32 altar_cell_coord(fx v)
{
    i32 m = v >> FX_SHIFT;   /* floor to whole metres */
    return m >= 0 ? m / ALTAR_CELL_METRES : -((-m + ALTAR_CELL_METRES - 1) / ALTAR_CELL_METRES);
}

static bool find_altar(u64 world_seed, i32 cx, i32 cz, Altar *out)
{
    Rng r;
    u64 key = rng_derive_seed(world_seed, "altars") ^ cell_bits(cx, cz);
    rng_seed(&r, key, 7);

    if (cx == 0 && cz == 0) {
        /* the first altar stands at the edge of the spawn clearing, which is
         * always free, so a new mage finds it before anything else */
        Angle a = (Angle)rng_range(&r, 0, ANGLE_FULL_TURN - 1);
        *out = (Altar){ fx_mul(fx_sin(a), ALTAR_START_DISTANCE), fx_mul(fx_cos(a), ALTAR_START_DISTANCE), 0, 0 };
        return true;
    }

    const i32 span = ALTAR_CELL_METRES - 2 * CELL_MARGIN;
    for (int i = 0; i < CANDIDATES; ++i) {
        fx x = FX_INT(cx * ALTAR_CELL_METRES + CELL_MARGIN) + rng_range(&r, 0, FX_INT(span));
        fx z = FX_INT(cz * ALTAR_CELL_METRES + CELL_MARGIN) + rng_range(&r, 0, FX_INT(span));
        if (world_circle_blocked(world_seed, v3fx(x, 0, z), FREE_RADIUS)) continue;
        if (world_ground_rise(world_seed, x, z, FREE_RADIUS) > MAX_RISE) continue;
        *out = (Altar){ x, z, cx, cz };
        return true;
    }
    return false;   /* the forest is too thick here: no altar in this cell */
}

/* The search looks through the forest of several chunks, and the sound asks for
 * the nearest altar in every frame. The answer never changes, so each thread
 * keeps the cells it asked for last. */
bool altar_in_cell(u64 world_seed, i32 cx, i32 cz, Altar *out)
{
    enum { SIDE = 8 };
    typedef struct { u64 seed; i32 cx, cz; bool known, has; Altar altar; } Entry;
    static PG_TLS Entry cache[SIDE][SIDE];
    Entry *e = &cache[cz & (SIDE - 1)][cx & (SIDE - 1)];
    if (!e->known || e->seed != world_seed || e->cx != cx || e->cz != cz) {
        *e = (Entry){ .seed = world_seed, .cx = cx, .cz = cz, .known = true };
        e->has = find_altar(world_seed, cx, cz, &e->altar);
    }
    if (e->has) *out = e->altar;
    return e->has;
}

bool altar_nearest(u64 world_seed, fx x, fx z, Altar *out)
{
    i32 cx = altar_cell_coord(x), cz = altar_cell_coord(z);
    bool found = false;
    fx best = 0;
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            Altar a;
            if (!altar_in_cell(world_seed, cx + dx, cz + dz, &a)) continue;
            fx d = v3fx_length_xz(v3fx(a.x - x, 0, a.z - z));
            if (!found || d < best) { *out = a; best = d; found = true; }
        }
    }
    return found;
}

/* Cheap query for the sim: every altar but the first stands at least
 * CELL_MARGIN metres inside its cell, so anything closer than that to the
 * mage is in the mage's own cell, or is the first altar near the origin. */
bool altar_within(u64 world_seed, fx x, fx z, fx range, Altar *out)
{
    Altar a;
    if (altar_in_cell(world_seed, altar_cell_coord(x), altar_cell_coord(z), &a)
        && v3fx_length_xz(v3fx(a.x - x, 0, a.z - z)) <= range) { *out = a; return true; }
    if (fx_abs(x) > ALTAR_START_DISTANCE + range || fx_abs(z) > ALTAR_START_DISTANCE + range) return false;
    altar_in_cell(world_seed, 0, 0, &a);
    if (v3fx_length_xz(v3fx(a.x - x, 0, a.z - z)) > range) return false;
    *out = a;
    return true;
}

bool altar_in_reach(u64 world_seed, fx x, fx z)
{
    Altar a;
    return altar_within(world_seed, x, z, ALTAR_REACH, &a);
}
