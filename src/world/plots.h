/* plots.h - where buildings meet the land, and what is solid in them.
 *
 * The ground under a building is levelled to its floor and runs back into the
 * land within a few metres, so houses on a slope stand on terraces and no wall
 * hangs in the air. Town walls are the exception: they climb with the hill.
 * A bridge (bridges.h) lifts the land only at its two ends, as a ramp up to
 * the deck; below it the river runs on.
 *
 * A building is solid block by block (buildings.h), so one spot can have
 * several floors above each other. Everything here therefore asks with a
 * height: the floor below it, the ceiling above it.
 *
 * Pure functions of the seed like the rest of world/. Cutting a house takes
 * about a millisecond, so each thread keeps the last ones it asked for. */
#ifndef PG_PLOTS_H
#define PG_PLOTS_H

#include "buildings.h"

/* The land's height at (x, z), levelled where something is built. */
fx plots_level(u64 world_seed, fx x, fx z, fx land);

/* Is a building's ground, eaves included, within 'reach'? */
bool plots_near(u64 world_seed, fx x, fx z, fx reach);

#define PLOTS_OPEN_SKY FX_INT(20000)
/* The top of the highest solid block that ends at or below y, but never below
 * the land. */
fx plots_floor(u64 world_seed, fx x, fx y, fx z);
/* The underside of the lowest solid block that ends above y (below y when y
 * itself lies in a wall), or PLOTS_OPEN_SKY. */
fx plots_ceiling(u64 world_seed, fx x, fx y, fx z);
/* In a wall, a roof, a table? The land does not count. */
bool plots_solid(u64 world_seed, Vec3fx at);
/* The same for a box around (x, z), 'half' to every side, from y0 up to y1. */
bool plots_box_solid(u64 world_seed, fx x, fx z, fx half, fx y0, fx y1);
/* How far one can lean from 'at' by 'lean' before something solid is in the
 * way, in quarters: 4 is all of it. A wall is thinner than a shoulder's width,
 * so the camera beside the mage would else look out of the next room. */
i32 plots_lean(u64 world_seed, Vec3fx at, Vec3fx lean);

/* Where on a bridge (x, z) is, and the height of its deck there. The middle
 * can always be walked; at the sides stand rails, or planks are missing. */
typedef enum BridgePart { BRIDGE_OFF, BRIDGE_SIDE, BRIDGE_MIDDLE } BridgePart;
BridgePart plots_deck(u64 world_seed, fx x, fx z, fx *top);

/* Which point to walk to now on the way from 'from' to 'to', when one of them
 * is up on a bridge and the other is not: the end of the deck. Else 'to'. */
Vec3fx plots_way(u64 world_seed, Vec3fx from, Vec3fx to);

/* The lowest place with 'room' above it: the ground floor in a house, the
 * land anywhere else. */
fx plots_ground(u64 world_seed, fx x, fx z, fx room);

#endif
