/* hazard_render.h - the solid pieces of the boss fights: bones, graves,
 * swords, egg sacs, hex stones, rocks, roots, scales and bark. Boxes made in
 * code, drawn like the figures' parts (figure_render.h), so in the voxel look
 * their blocks are as small as the mage's. Everything that glows is in
 * boss_fx.h. Render only. */
#ifndef PG_HAZARD_RENDER_H
#define PG_HAZARD_RENDER_H

#include "boss_fx.h"
#include "cull.h"

void hazard_render_load(Shader fog);
void hazard_render_unload(void);
void hazard_render_draw(const SimState *prev, const SimState *s, const Vfx *v, const Culler *culler, float alpha, float time);


#endif
