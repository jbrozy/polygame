/* mob_render.h - draws creatures and corpses with the models in assets/mobs.
 *
 * The pose is worked out from the sim state alone (AI state, timers,
 * velocity), so a replay, a seek or a dropped frame always shows the same
 * animation. A missing model falls back to a simple stand-in shape.
 */
#ifndef PG_MOB_RENDER_H
#define PG_MOB_RENDER_H

#include "../sim/sim.h"
#include "vfx.h"
#include "feel.h"
#include "ground.h"
#include <raylib.h>

typedef struct MobRenderer MobRenderer;

typedef struct JobPool JobPool;

MobRenderer *mob_render_create(void);   /* never NULL unless out of memory */
/* The workers that cut the creatures into blocks; without them it is done at
 * once. The pool must outlive the MobRenderer. */
void         mob_render_set_jobs(MobRenderer *m, JobPool *jobs);
/* Starts cutting, so that the menu can do it ahead of the first run; the first
 * frame in voxels waits for the rest. Until then keep calling jobs_collect. */
void         mob_render_prepare_voxels(MobRenderer *m);
void         mob_render_destroy(MobRenderer *m);
void         mob_render_set_material(MobRenderer *m, Shader shader, Texture2D grit);
/* Hit reactions (flash, squash, recoil) come from here; NULL shows none. */
void         mob_render_set_feel(MobRenderer *m, const Feel *feel);
/* New monsters condense out of this fog colour; far ones fade back into it. */
void         mob_render_set_veil(MobRenderer *m, Color fog);
/* The camera position this frame, for that fade. */
void         mob_render_set_eye(MobRenderer *m, Vector3 eye);

/* The terrain as drawn, for bodies that lie on it (the Drowned Wyrm). Set it
 * each frame before drawing; without it the ground is flat at the sim height. */
void         mob_render_set_ground(MobRenderer *m, Ground ground);

/* Draws an ENTITY_MOB or ENTITY_CORPSE. `prev` is the same entity one tick
 * earlier, or NULL. `tint` carries the distance fog. `vfx` NULL draws the body
 * alone and spawns no particles (the water reflection). */
void mob_render_draw(MobRenderer *m, Vfx *vfx, const Entity *prev, const Entity *e, float alpha,
                     Color tint, float time);

/* 0..1: how hard the Drowned Wyrm's scream is hitting right now (1 the
 * instant its head snaps round, fading over a second or two), for the
 * camera's shake and punch. */
float mob_render_scare(const MobRenderer *m, float time);

#endif
