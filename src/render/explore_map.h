/* explore_map.h - the map of the land the mage has walked.
 *
 * The world is endless and generated from the seed, so the map does not
 * store terrain: it stores which 8 m cells the player has come near, and
 * the colour of each cell, worked out once from the same world functions
 * the sim uses (height, forest density, corruption). Nothing here goes back
 * into the sim. A new run (another seed, or the clock going backwards after
 * a restart or a replay seek) starts with a blank map.
 */
#ifndef PG_EXPLORE_MAP_H
#define PG_EXPLORE_MAP_H

#include "../sim/sim.h"
#include "../ui/ui_art.h"

#define EXPLORE_CELL_METRES   8
#define EXPLORE_REVEAL_METRES 40

typedef struct ExploreMap ExploreMap;

ExploreMap *explore_map_create(void);   /* NULL only when out of memory */
void        explore_map_destroy(ExploreMap *m);

/* Reveals the land around the player. Call once per frame. */
void explore_map_update(ExploreMap *m, const SimState *sim);

/* True once the cell holding (x, z) has been seen this run. */
bool explore_map_seen(const ExploreMap *m, float x, float z);

/* The full-screen map, centred on the player. The mouse wheel zooms. */
void explore_map_draw(ExploreMap *m, const UiArt *art, const SimState *sim);

#endif
