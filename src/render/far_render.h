/* far_render.h - the forest beyond the near chunks, out to the horizon.
 *
 * Two levels of detail, both baked on the job pool into one static mesh per
 * tile, so each tile is one draw call:
 *
 *   near   chunks around the camera, drawn by world_render.c in full
 *   L0     32 m chunks out to about 200 m: 4 m terrain, simplified trees,
 *          rocks and ruins
 *   L1     128 m cells out to about 700 m: 8 m terrain, coarse trees
 *
 * Every tile comes from the world seed through world.h (pure functions), so
 * a far forest turns into the same near forest as you walk in. The trees are
 * the forest models, simplified once at start by vertex clustering. Render
 * only: nothing here touches the simulation.
 */
#ifndef PG_FAR_RENDER_H
#define PG_FAR_RENDER_H

#include "../world/world.h"
#include "cull.h"
#include <raylib.h>

typedef struct FarRender FarRender;
typedef struct JobPool JobPool;

/* Chunks drawn in full around the camera: the far layer leaves these out
 * when world_render has them ready, and fills in for them when it has not. */
#define FAR_NEAR_CHUNKS 3

/* 'props' and 'loaded' are the world renderer's forest models (PROP_COUNT
 * each), read once here. 'fog_fs' is the world fog fragment shader source,
 * so the far forest is shaded exactly like the near one. The pool must have
 * finished every job (jobs_destroy) before far_render_destroy. */
FarRender *far_render_create(const Model *props, const bool *loaded, const char *fog_fs,
                             Texture2D terrain_tex, JobPool *jobs);
void       far_render_destroy(FarRender *f);

/* The voxel look (voxel.h) or facets; tiles of the other look are thrown away. */
void far_render_set_voxels(FarRender *f, bool on);

/* Which near chunks world_render drew this frame, for chunk (cx + dx, cz + dz),
 * dx and dz in -FAR_NEAR_CHUNKS..FAR_NEAR_CHUNKS. */
typedef struct FarNearMask {
    i32  cx, cz;
    bool drawn[2 * FAR_NEAR_CHUNKS + 1][2 * FAR_NEAR_CHUNKS + 1];
} FarNearMask;

/* Once a frame, before the other two: has the missing tiles built. */
void far_render_update(FarRender *f, u64 world_seed, const FarNearMask *near);

/* Puts the ground of the far tiles that are drawn between culler_land_begin
 * and _end. It changed when far_render_land_version did. */
void far_render_land(const FarRender *f, Culler *c);
u32  far_render_land_version(const FarRender *f);

/* Opaque pass, inside BeginMode3D, after the near terrain. */
/* Tiles further than 'reach' metres are left out. */
void far_render_draw(FarRender *f, Camera3D cam, const FarNearMask *near, const Culler *c, float reach);

Shader far_render_shader(const FarRender *f);

/* Tiles in view not built yet (for the benchmark). */
int  far_render_missing(const FarRender *f, u64 world_seed, Camera3D cam);

#endif
