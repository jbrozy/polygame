/* cascade.h - forest streams that tumble down a rocky slope into a river.
 *
 * Now and then a stream comes out from under a heap of mossy boulders on a
 * river bank and falls in steps to the river: a short riser, a small pool,
 * another riser. Like the rest of the world a cascade is a pure function of
 * the world seed: the river banks are cut into slots, and a hash decides
 * whether a slot has one, which bank it is on, and how its steps fall.
 *
 * A cascade raises a hill around itself and cuts its channel into it, so it
 * reshapes world_height; its boulders and ferns are props of the chunks it
 * crosses. The pools and falls are drawn by the renderer, the sim only feels
 * the ground. Any change here changes outcomes: bump SIM_VERSION.
 */
#ifndef PG_CASCADE_H
#define PG_CASCADE_H

#include "../core/base.h"
#include "../core/fixed.h"

#define CASCADE_MAX_STEPS   5
#define CASCADE_MAX_NEAR    8
#define CASCADE_HILL_SIDE   FX_INT(22)   /* the raised hill fades out this far beside the banks */
#define CASCADE_HILL_BACK   FX_INT(20)   /* ... and this far behind the spring */
#define CASCADE_BANK        FX_INT(4)    /* channel walls slope over this width */

typedef struct Cascade {
    u8  axis;                /* 0 on the main river, 1 on the tributary */
    i32 slot, band;          /* which bank slot it belongs to */
    u32 seed;                /* details: boulders, ferns, strands of the falls */
    fx  x, z;                /* the foot, where it meets the river */
    fx  ux, uz;              /* unit direction uphill, away from the river */
    fx  half_width;          /* of the channel floor */
    fx  length;              /* foot to the spring */
    u8  steps;
    fx  level[CASCADE_MAX_STEPS + 1];       /* water surface of each pool, [0] is the river */
    fx  rise_start[CASCADE_MAX_STEPS + 1];  /* risers [k] climb from level k-1 to level k, k >= 1 */
    fx  rise_end[CASCADE_MAX_STEPS + 1];
} Cascade;

/* Every valid cascade whose hill may reach (x, z) within 'reach', in a fixed order. */
u32 world_cascades_near(u64 world_seed, fx x, fx z, fx reach, Cascade *out, u32 max);

/* (x, z) in a cascade's frame: s metres uphill from the foot, t to the side. */
void cascade_local(const Cascade *c, fx x, fx z, fx *s, fx *t);
/* Back to the world: the point s uphill, t to the side. */
void cascade_world(const Cascade *c, fx s, fx t, fx *x, fx *z);

/* Height of the channel bed at s (pools dip below their water level). */
fx cascade_floor(const Cascade *c, fx s);

/* The ground at (s, t) once the cascade has raised its hill on 'base' and cut its channel. */
fx cascade_shape(const Cascade *c, fx base, fx s, fx t);

/* True if (x, z) lies in a cascade's channel or on its walls (keep it free
 * of trees and big rocks). margin widens the test. */
bool world_in_cascade_channel(u64 world_seed, fx x, fx z, fx margin);

#endif
