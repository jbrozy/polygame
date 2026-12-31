/* workbench.h - the bench in the camp where things are made (sim/crafting.h):
 * a scarred table with a vice, a hammer and cut cloth, an anvil on a stump
 * beside it, and a candle. Boxes made in code, drawn like the figures' parts
 * (figure_render.h), so in the voxel look its blocks are as small as the
 * mage's. Render only: it stands where the simulation says. */
#ifndef PG_WORKBENCH_H
#define PG_WORKBENCH_H

#include "cull.h"
#include "../sim/sim.h"

#include <raylib.h>

void workbench_load(Shader fog);
void workbench_unload(void);

void workbench_draw(const SimState *s, Camera3D cam, const Culler *culler);
/* The candle's light: after the world, with the other glows. */
void workbench_draw_glow(const SimState *s, Camera3D cam, float time);

#endif
