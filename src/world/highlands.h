/* highlands.h - the big shape of the land: mountain ranges cut by running
 * water, hills, and the crags that caves open into.
 *
 * world.c lays its small hills, brooks and river beds on top of this. The
 * land rises away from the rivers (rivers.h); roads, brooks, sites and the
 * spawn clearing are let into it, so everything a run needs stays easy to
 * walk to, however wild the country around it is.
 *
 * Integer math on (seed, position) like the rest of world/. Any change here
 * reshapes every world: bump SIM_VERSION.
 */
#ifndef PG_HIGHLANDS_H
#define PG_HIGHLANDS_H

#include "../core/base.h"
#include "../core/fixed.h"

#define HIGHLANDS_MAX_HEIGHT FX_INT(256)   /* nothing here rises further than this */

/* Metres of high ground at (x, z), 0 in the lowlands and by the rivers. */
fx highlands_height(u64 world_seed, fx x, fx z);
/* Where the mountain ranges are: 0 lowland, 1 the heart of one. */
fx highlands_range(u64 world_seed, fx x, fx z);
/* The part of it that is mountain or crag; the rest rises gently. */
fx highlands_steep_height(u64 world_seed, fx x, fx z);

#endif
