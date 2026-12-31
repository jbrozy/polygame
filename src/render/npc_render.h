/* npc_render.h - draws the settlers at the spawn camp (sim/camp_npc.h).
 *
 * People (person_render.h) in clothes of their own among what they work with
 * (assets/npcs, tools/gen_npc_assets.py): the smith hammers, the monk writes,
 * the pedlar beckons, over flickering fire- and rune-light. Only settlers who
 * have arrived are drawn.
 * Presentation only: nothing here feeds back into the sim. */
#ifndef PG_NPC_RENDER_H
#define PG_NPC_RENDER_H

#include "../sim/sim.h"
#include "cull.h"
#include <raylib.h>

/* After person_render_load; unload before person_render_unload. */
void npc_render_load(void);
void npc_render_unload(void);

/* Inside BeginMode3D, after world_render_draw. `talking` is the CampNpc the
 * mage is talking to, or -1: that settler turns from the work to the mage. */
void npc_render_draw(const SimState *s, Camera3D cam, const Culler *culler, Vector3 player, int talking, float time, float dt);

/* Additive halos round flames and rune-light; call with the other glow. */
void npc_render_draw_glow(const SimState *s, Camera3D cam, float time);

#endif
