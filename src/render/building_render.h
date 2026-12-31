/* building_render.h - draws the buildings of the world (world/buildings.h).
 *
 * A site's buildings come as one set, the bridges of its cell as another. Each building is meshed on the job pool
 * in the detail its distance asks for: with its rooms when the mage may look
 * in, from outside further off, and in coarse blocks towards the horizon.
 * Until the wanted mesh is there, the one it has is drawn. Owned and called by
 * site_render.c. */
#ifndef PG_BUILDING_RENDER_H
#define PG_BUILDING_RENDER_H

#include "cull.h"
#include "../world/sites.h"

#include <raylib.h>

#define BUILDING_VIEW_METRES 420.0f

typedef struct JobPool JobPool;
typedef struct BuildingRenderer BuildingRenderer;

/* 'jobs' NULL: one mesh a frame on the calling thread. The pool must have
 * finished every job (jobs_destroy) before building_render_destroy. */
BuildingRenderer *building_render_create(JobPool *jobs);
void              building_render_destroy(BuildingRenderer *r);

/* Buildings that come and go together, copied: those of a site, or the bridges
 * of a cell. Returns their set, 0 if there is no room or 'count' is 0. */
u32  building_render_add(BuildingRenderer *r, const Building *buildings, u32 count);
void building_render_remove(BuildingRenderer *r, u32 set);

/* Once a frame: what each needs seen from 'eye', and what to build next. */
void building_render_update(BuildingRenderer *r, Vector3 eye);

/* Between static_mesh_begin and static_mesh_end. */
void building_render_draw(const BuildingRenderer *r, Vector3 eye, const Culler *culler);

/* Buildings near 'eye' that cannot be drawn yet, and time spent building on
 * the main thread in the last update. */
int   building_render_missing(const BuildingRenderer *r, Vector3 eye);
float building_render_stream_ms(const BuildingRenderer *r);

#endif
