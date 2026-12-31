/* decor.h - the small life of the forest floor, and the glades people left.
 *
 * Grass, fallen leaves, ferns, mushrooms, twigs and old bones are scattered
 * around the sim's trees and rocks, and now and then a glade holds a place
 * someone left behind: a cold camp, a wayside shrine, a ring of standing
 * stones, a forgotten graveyard, a gibbet. Fires, candles and glowing caps
 * give off light, and fireflies drift between the trunks.
 *
 * All of it is presentation. Placement comes from the world seed (integer
 * hashes), so the same seed shows the same forest, but nothing here blocks
 * the mage or feeds back into the simulation: no SIM_VERSION concerns.
 *
 * Each 32 m chunk is baked into two static meshes (one draw call each):
 * 'fine' clutter drawn close by, 'coarse' pieces drawn into the fog. Grass
 * and ferns sway in the wind in the vertex shader; the sway weight rides in
 * the vertex colour's alpha.
 */
#ifndef PG_DECOR_H
#define PG_DECOR_H

#include "cull.h"
#include "../world/world.h"
#include <raylib.h>

typedef struct Decor Decor;

typedef struct JobPool JobPool;

/* 'props' and 'prop_loaded' are the forest models of the world renderer,
 * borrowed (PROP_COUNT entries each); they must outlive the Decor. Chunks are
 * baked on 'jobs' (NULL: on the calling thread); the pool must have finished
 * every job (jobs_destroy) before decor_destroy. */
Decor *decor_create(float fog_start, float fog_end, const Model *props, const bool *prop_loaded, JobPool *jobs);
/* Whether decor bakes this model into its chunks. */
bool   decor_uses(PropKind kind);
/* Bakes everything again: the look has changed (voxel.h). No bake may be running. */
void   decor_forget(Decor *d);
void   decor_destroy(Decor *d);

/* Opaque pass, inside BeginMode3D, after the terrain. */
Shader decor_shader(const Decor *d);
/* The single light of world_render_set_light, colour times strength. */
void   decor_set_light(Decor *d, Vector3 pos, Vector3 color);
/* 0 day .. 1 night (Daylight.night): fireflies come out in the dark. */
void   decor_set_night(Decor *d, float night);

void decor_draw(Decor *d, u64 world_seed, Camera3D cam, const Culler *culler);

/* What is already baked, for the river's mirror: without the grass and the
 * leaves on the ground, which water never shows. Bakes and asks for nothing. */
void decor_draw_baked(Decor *d, u64 world_seed, Camera3D cam, const Culler *culler);

/* Fires, candles, glowing mushrooms and fireflies: additive, after every
 * opaque thing (mobs included), inside BeginMode3D. */
void decor_draw_glow(Decor *d, Camera3D cam);

/* Main-thread time the last decor_draw spent baking chunks itself, in ms. */
float decor_stream_ms(const Decor *d);

/* Chunks around the camera whose decor is not built yet. */
int decor_missing(Decor *d, Camera3D cam);

/* The glade of one 64 m cell, for the Grimoire. kind: 0 none, 1 camp,
 * 2 shrine, 3 standing stones, 4 graveyard, 5 gibbet. Searching the cell
 * costs a little, so ask again only when the cell changes. */
typedef struct DecorGlade { int kind; float x, z, radius; } DecorGlade;
DecorGlade decor_glade_of_cell(u64 world_seed, i32 gx, i32 gz);
i32        decor_glade_cell(float v);

#endif
