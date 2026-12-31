/* bridges.h - where roads cross rivers, and what stands there.
 *
 * Rivers know nothing of roads, and a road only wants to get to the next
 * crossroads. In between, sites.c asks here where it had best cross: a little
 * up or down the river, where the channel is narrow and runs square to the
 * way. The road bends to that place, runs straight over the deck, and goes on.
 * Where no good place is near, the road fords the river as before.
 *
 * The bridge itself is a Building (buildings.h) of the world's blocks, so
 * mages, monsters and spells meet it like a house (plots.h) and it is drawn
 * like one. Which kind it is follows from the land:
 *   - stone arches near towns and castles, and old ones left on the moors;
 *   - a roofed timber bridge where villagers keep one up;
 *   - trestles of tarred piles in the woods;
 *   - slabs on heaped stones over narrow water in open country;
 *   - felled trunks over narrow water under trees.
 * The deeper and darker the woods, and the worse the land, the further it has
 * come down. It never falls so far that nobody gets across (bridge_build.c).
 *
 * Pure functions of the seed like the rest of world/: bump SIM_VERSION. */
#ifndef PG_BRIDGES_H
#define PG_BRIDGES_H

#include "sites.h"

/* From the water's edge to where the deck ends on dry land. */
#define BRIDGE_BANK   FX_INT(4)
/* The road runs straight for this much more at either end. */
#define BRIDGE_LEAD   FX_INT(3)

#define ROAD_MAX_CROSSINGS 3

typedef struct Crossing { fx ax, az, bx, bz; } Crossing;   /* from end to end, leads included, along x or z */

/* Where a straight way from a to b crosses rivers on bridges, in the order
 * they come. Knows rivers only, so it may be asked while the land is shaped. */
u32 road_crossings(u64 world_seed, fx ax, fx az, fx bx, fx bz, Crossing out[ROAD_MAX_CROSSINGS]);

/* How a road without a bridge best gets from a to b with dry feet. */
typedef struct Stretch {
    u32  wobble;      /* as wished, or 0 where its bends would lead into a river */
    bool round;       /* by way of (x, z), round a bend of the river */
    fx   x, z;
} Stretch;
Stretch road_stretch(u64 world_seed, fx ax, fx az, fx bx, fx bz, u32 wobble);

/* The bridge under a road segment that has one (RoadSegment.bridge). */
Building bridge_on(u64 world_seed, const RoadSegment *road);

/* The bridges whose middle lies in a site cell. */
#define CELL_MAX_BRIDGES 8
u32 world_bridges(u64 world_seed, i32 cell_x, i32 cell_z, Building *out, u32 max);

#endif
