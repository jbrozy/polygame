/* site_render.h - draws ruins, castles, settlements and crypts (world/sites.h).
 *
 * Each site's pieces become one baked mesh, cached per site cell; its
 * buildings are drawn block by block (building_render.h). So the walls on
 * screen are exactly the walls the sim collides with. Owned and called by
 * world_render.c. */
#ifndef PG_SITE_RENDER_H
#define PG_SITE_RENDER_H

#include "cull.h"
#include "../world/sites.h"

#include <raylib.h>

typedef struct SiteRenderer SiteRenderer;

typedef struct JobPool JobPool;

/* Sites are built on 'jobs' (NULL: on the calling thread); the pool must have
 * finished every job (jobs_destroy) before site_render_destroy. */
SiteRenderer *site_render_create(Shader fog, Texture2D stone_tex, Texture2D rock_tex, JobPool *jobs);
void          site_render_destroy(SiteRenderer *sr);

/* Builds everything again: the look has changed (voxel.h). No build may be running. */
void site_render_new_look(SiteRenderer *sr);

/* Call inside BeginMode3D. */
void site_render_draw(SiteRenderer *sr, u64 world_seed, Camera3D cam, const Culler *culler);

/* What is already built, for the river's mirror: builds and asks for nothing. */
void site_render_draw_built(SiteRenderer *sr, u64 world_seed, Camera3D cam, const Culler *culler);

/* Sites and buildings in view that are still in the making. */
int site_render_missing(const SiteRenderer *sr, u64 world_seed, Camera3D cam);

/* Main-thread time the last site_render_draw spent building sites itself, in ms. */
float site_render_stream_ms(const SiteRenderer *sr);

#endif
