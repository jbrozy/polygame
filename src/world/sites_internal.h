/* sites_internal.h - what sites.c and settlements.c share. Nobody else includes it. */
#ifndef PG_SITES_INTERNAL_H
#define PG_SITES_INTERNAL_H

#include "sites.h"
#include "../core/rng.h"

#define M(n)   FX_INT(n)
#define DM(n)  FX_RATIO(n, 10)

/* A site being laid out. */
typedef struct Builder {
    const Site  *site;
    u64          seed;
    Rng          rng;
    SiteLayout  *out;
    RoadSegment  roads[ROAD_MAX_NEAR];
    u32          road_count;
} Builder;

/* Never two rolls in one call or expression: C leaves open which comes
 * first, compilers differ, and mages on different builds would stand in
 * different ruins. */
static inline fx roll(Builder *b, fx lo, fx hi) { return lo + rng_range(&b->rng, 0, hi - lo); }

/* The quarter turn whose front looks most nearly along (dx, dz). */
u8 facing_turn(fx dx, fx dz);

/* One more building, its middle at (x, z), standing at the height of the land
 * at (door_x, door_z). kind, turn, decay, lit, seed and climb come from b.
 * NULL: no room left in the list. */
Building *add_building(Builder *b, Building plan, fx x, fx z, fx door_x, fx door_z);

void build_settlement(Builder *b);

/* Half a town, to the middle of its wall. */
#define TOWN_HALF M(44)
/* The gate in one side of a town (0 front +z, 1 +x, 2 -z, 3 -x), or the point
 * that lies 'beyond' it: its road runs straight through. */
void town_gate(u64 seed, i32 cx, i32 cz, int side, fx beyond, fx *x, fx *z);

fx fx_length(fx ax, fx az, fx bx, fx bz);   /* also between points far apart */

/* The point of a road 'along' metres from its end a, bends included. */
void road_segment_point(const RoadSegment *r, fx length, fx along, fx *x, fx *z);

#endif
