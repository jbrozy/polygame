/* villager_render.h - the people of the villages and towns (sim/village.h) as
 * persons (person_render.h) in the clothes of their trade (person_look.h). What
 * they do shows: a hoe going up and down, a nod in a good talk, arms thrown up
 * in a quarrel.
 * Presentation only: nothing here feeds back into the sim. */
#ifndef PG_VILLAGER_RENDER_H
#define PG_VILLAGER_RENDER_H

#include "../sim/sim.h"
#include "cull.h"
#include <raylib.h>

void villager_render_unload(void);   /* before person_render_unload */

/* Once a frame, before the sim's ticks: has the pool work out where people can
 * walk in the settlements the mages are heading for, so that waking one does
 * not hold up a frame. Without workers (jobs NULL) the sim does it itself. */
typedef struct JobPool JobPool;
void villager_render_prepare(JobPool *jobs, const SimState *sim);

/* Inside BeginMode3D, after world_render_draw. `t` is how far between the
 * two ticks the picture is taken. */
void villager_render_draw(const SimState *prev, const SimState *curr, float t, Camera3D cam, const Culler *culler, Vector3 player, float time, float dt);

/* A point above the head of somebody in village_here, for names and words. False: out of sight. */
bool villager_render_over_head(const SimState *curr, u32 who, Vector3 *out);
/* Over the notice board of village_here (sim/village.h village_board_at). */
bool villager_render_board_top(const SimState *curr, Vector3 *out);

#endif
