/* ladder_render.h - how the boss ladder and the world stage show (sim/ladder.h).
 *
 * Render-side only: a beacon over the next boss's lair, its mark on the map,
 * the objective line, banners and boss titles, and the world's mood (mist
 * and motes darken stage by stage). Nothing here feeds back into the sim.
 */
#ifndef PG_LADDER_RENDER_H
#define PG_LADDER_RENDER_H

#include "raylib.h"
#include "../sim/sim.h"
#include "vfx.h"

/* A pillar of light over the lair, seen from far beyond the fog. In 3D mode. */
void ladder_render_beacon(const SimState *s, Vector3 eye, float time);
/* The lair on the map screen; `at` is its spot, clamped into `area`. */
void ladder_render_map_marker(const SimState *s, Vector2 at, Rectangle area, int ui_scale);

/* "STAGE 3/6 - SLAY THE ROT MOTHER", or NULL when the climb is over. */
const char *ladder_objective(const SimState *s);
/* Where the needle beside it points: the lair, below ground the next corner on
 * the way to the boss, then the way out. False: nowhere. */
bool ladder_way(const SimState *s, float *x, float *z);
/* The first Crypt Lord teaches how bosses are read: what to do about the move
 * he is winding up. NULL for every later boss. */
const char *ladder_lesson(const SimState *s, const Entity *boss);
const char *ladder_boss_title(const Entity *boss);       /* boss bar title for the new bosses */
const char *ladder_phase_line(MobKind kind, i32 phase);  /* banner when such a boss changes phase */
/* What the fall of the last boss did to the world, or NULL. */
const char *ladder_stage_omen(u32 stage);

/* The mist of a world further along: colder, sicker, thicker. */
Color ladder_mist_color(Color base, u32 stage);
/* Ash and motes drifting around the mage in later stages, in 3D mode. */
void ladder_render_motes(Vfx *v, const SimState *s, Vector3 around);

#endif
