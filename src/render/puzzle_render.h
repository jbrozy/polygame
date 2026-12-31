/* puzzle_render.h - draws the puzzles (sim/puzzle.h) near the camera.
 *
 * Models from assets/puzzles (made by tools/gen_puzzle_assets.py): stone, and
 * a second model for what lights up, tinted by the state of each piece. The
 * puzzle that is awake shows the sim's state; the others show how they start,
 * or how they were left once solved. Presentation only. */
#ifndef PG_PUZZLE_RENDER_H
#define PG_PUZZLE_RENDER_H

#include "../sim/sim.h"
#include "vfx.h"
#include "../platform/jobs.h"
#include <raylib.h>

/* Same material as the altars: the world's fog shader and its grit texture. */
void puzzle_render_load(Shader fog, Texture2D grit);
/* Cuts them into voxels on the pool; the first draw waits for nothing then. */
void puzzle_render_prepare(JobPool *jobs);
void puzzle_render_unload(void);

/* Call inside BeginMode3D, after world_render_draw. */
void puzzle_render_draw(const SimState *sim, Camera3D cam, Vfx *vfx, float time);

#endif
