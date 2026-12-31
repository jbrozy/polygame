/* altar_render.h - draws the rune altars (sim/altar.h) near the camera.
 *
 * Models from assets/altars (made by tools/gen_altar_assets.py): three altar
 * variants, picked and turned by where each altar stands, ringed by three
 * standing stones. Their rune-light pulses, and a faint beam rises from each
 * altar so it can be found through the fog. Presentation only. */
#ifndef PG_ALTAR_RENDER_H
#define PG_ALTAR_RENDER_H

#include "../core/base.h"
#include "vfx.h"
#include "../platform/jobs.h"
#include <raylib.h>

/* Loads the models and draws them with `fog` (world_render_fog_shader) and
 * the weathered `grit` texture on the carved stone. Missing files draw placeholders. */
void altar_render_load(Shader fog, Texture2D grit);
/* Cuts them into voxels on the pool; the first draw waits for nothing then. */
void altar_render_prepare(JobPool *jobs);
void altar_render_unload(void);

/* Call inside BeginMode3D, after world_render_draw (which sets the fog
 * shader's eye position). */
void altar_render_draw(u64 world_seed, Camera3D cam, Vector3 player, Vfx *vfx, float time);

/* The rune-light colour, shared with the HUD prompt and the altar panel. */
Color altar_glow_color(void);

#endif
