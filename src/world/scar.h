/* scar.h - the wound a slain ladder boss leaves in the land.
 *
 * Where a boss falls, glowing veins crawl outwards through the biome. A scar
 * is a pure function of (world seed, tier, place): a tree of straight pieces,
 * cut the same on every machine. The simulation asks it who stands on a vein,
 * the renderer paints the very same pieces, so what glows is what bites.
 *
 * Settlements and the camp are refuges: no vein enters one and the land in it
 * stays sound. Veins dive under roads and do not cross open water.
 *
 * Any change here: bump SIM_VERSION.
 */
#ifndef PG_SCAR_H
#define PG_SCAR_H

#include "changes.h"

#define SCAR_RADIUS        FX_INT(82)
#define SCAR_MAX_VEINS     1024
#define SCAR_MAX_REFUGES   8
#define SCAR_GROW_TICKS    (60u * 20u)   /* from the heart to the rim */
#define SCAR_PULSE_PERIOD  (60u * 6u)
#define SCAR_PULSE_TRAVEL  (60u * 4u)    /* heart to rim; quiet for the rest of the period */

/* A piece of vein, relative to the heart. `path` is the way along the veins
 * from the heart, 0 to 1: growth and pulse run along it. */
typedef struct ScarVein {
    fx x0, z0, x1, z1;
    fx half_width;
    fx path0, path1;
} ScarVein;

typedef struct ScarRefuge { fx x, z, radius; } ScarRefuge;   /* relative to the heart */

typedef struct ScarTree {
    u32        count;
    u32        refuge_count;
    ScarVein   vein[SCAR_MAX_VEINS];
    ScarRefuge refuge[SCAR_MAX_REFUGES];
} ScarTree;

/* The veins of a scar. Each thread keeps the ones it asked for last; the
 * pointer holds until it asks for another place with the same subtype. */
const ScarTree *scar_tree(u64 world_seed, const WorldChange *scar);

/* How wounded the land is at (x, z) once the scar is grown, 0 to 1. */
fx   scar_area(u64 world_seed, const WorldChange *scar, fx x, fx z);

/* How far along the veins it has grown by `tick`, 0 to 1 (0: not begun). */
fx   scar_growth(const WorldChange *scar, u32 tick);

/* Where the pulse is on its way from the heart, or -1 between two pulses and
 * while the scar is still growing. */
fx   scar_pulse(const WorldChange *scar, u32 tick);

/* Does a vein lie within `reach` of (x, z)? `path`: how far along the nearest one. */
bool scar_vein_at(u64 world_seed, const WorldChange *scar, fx x, fx z, fx reach, fx *path);

#endif
