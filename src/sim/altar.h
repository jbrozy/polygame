/* altar.h - the old stone altars where spell runes are carved.
 *
 * Like the forest, altars are never stored: where they stand is a pure
 * function of (world seed, cell). One stands at the edge of the spawn
 * clearing; after that there is at most one per ALTAR_CELL_METRES square,
 * on a spot the forest leaves free. The sim asks these functions to check
 * that the mage really is at an altar before it carves anything; the
 * renderer and the map ask the same ones to draw them.
 *
 * Any change here changes outcomes: bump SIM_VERSION.
 */
#ifndef PG_ALTAR_H
#define PG_ALTAR_H

#include "../core/base.h"
#include "../core/fixed.h"

#define ALTAR_CELL_METRES 160
#define ALTAR_RADIUS      FX_RATIO(9, 10)   /* the stone blocks the mage */
#define ALTAR_REACH       FX_INT(3)         /* centre to mage: close enough to carve */
#define ALTAR_START_DISTANCE FX_RATIO(125, 10) /* from the origin, in the spawn clearing */

typedef struct Altar {
    fx  x, z;      /* y comes from world_height */
    i32 cx, cz;    /* its cell */
} Altar;

/* Cell that contains a coordinate (floor division). */
i32  altar_cell_coord(fx v);

/* The altar of one cell, if it has one. */
bool altar_in_cell(u64 world_seed, i32 cx, i32 cz, Altar *out);

/* The nearest altar to (x, z) among the 3x3 cells around it. */
bool altar_nearest(u64 world_seed, fx x, fx z, Altar *out);

/* The altar within `range` of (x, z), for ranges under 20 m. Cheap enough
 * to ask every tick. */
bool altar_within(u64 world_seed, fx x, fx z, fx range, Altar *out);

/* Is the mage close enough to an altar to carve runes? */
bool altar_in_reach(u64 world_seed, fx x, fx z);

#endif
