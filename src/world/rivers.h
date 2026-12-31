/* rivers.h - where the rivers run.
 *
 * Main rivers wind from west to east, half a kilometre apart. Tributaries
 * rise as thin headwaters in the high ground between them and join one main
 * river each. All of it lies at WORLD_WATER_LEVEL: the mountains stand up from
 * the water, so a river far inside a range runs at the bottom of a deep valley.
 *
 * Integer math on (seed, position). Any change here reshapes every world:
 * bump SIM_VERSION.
 */
#ifndef PG_RIVERS_H
#define PG_RIVERS_H

#include "../core/base.h"
#include "../core/fixed.h"

#define RIVER_FAMILIES 2   /* 0: main rivers, along x; 1: tributaries, along z */

/* One course as a graph: at 'along' its centre lies at 'across'. */
typedef struct RiverPoint {
    fx across;      /* centre line */
    fx slope;       /* d across / d along */
    fx half_width;  /* 0 or less: no water here */
} RiverPoint;

RiverPoint river_point(u64 world_seed, int family, i32 band, fx along);
/* The band whose course can come nearest to 'across', and its neighbour. */
i32 river_band(int family, fx across);
/* Where the band's course swings about. */
fx  river_band_middle(int family, i32 band);
/* False if no bend of this band comes within reach of 'across'. */
bool river_band_reaches(int family, i32 band, fx across, fx reach);

/* The nearest course: its distance as world_river_distance gives it, and the
 * unit direction the water runs in there. */
typedef struct RiverSample { fx distance, flow_x, flow_z; } RiverSample;
RiverSample river_sample(u64 world_seed, fx x, fx z);

#endif
