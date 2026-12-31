/* cascade_render.h - the water of the cascades (world/cascade.h): still
 * pools on every step, strands of water spilling between boulder sills,
 * foam and spray, and the wet stones themselves.
 * world_render.c builds one mesh per chunk (the cascades whose foot lies in
 * it) on its worker threads and draws them with the water. Render only.
 */
#ifndef PG_CASCADE_RENDER_H
#define PG_CASCADE_RENDER_H

#include "../core/base.h"
#include <raylib.h>

Shader cascade_render_shader(void);
/* Camera and time for this frame's draws. */
void   cascade_render_frame(Shader s, Camera3D cam, float time);

/* CPU only, thread-safe: the water (draw with cascade_render_shader, blended)
 * and the stones (opaque, baked colours, the world's fog shader) of the
 * cascades whose foot lies in chunk (cx, cz). A has_ flag is false for an empty mesh. */
/* brook: the tops of the brooks' water in chunk (cx, cz), for the world's
 * water shader (vertex colour: depth, flow direction, speed); their falls and
 * white water go into 'water'. */
void   cascade_render_build(u64 world_seed, i32 cx, i32 cz, Mesh *water, bool *has_water, Mesh *rocks, bool *has_rocks,
                            Mesh *brook, bool *has_brook);

/* True if a cascade or a brook reshapes the ground of chunk (cx, cz): it gets a finer terrain grid. */
bool   cascade_render_any_near(u64 world_seed, i32 cx, i32 cz);

#endif
