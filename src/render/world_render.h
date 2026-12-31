/* world_render.h - draws the generated world: terrain chunks, props, the
 * sites on them (site_render.c), and the dungeon below (dungeon_render.c).
 *
 * Calls the same world.h functions the simulation uses and caches the result
 * per chunk (terrain mesh + prop list), so what you see is exactly what you
 * collide with. Models come from assets/forest/<name>.glb; a missing file is
 * drawn as a placeholder instead of crashing.
 */
#ifndef PG_WORLD_RENDER_H
#define PG_WORLD_RENDER_H

#include "../world/world.h"
#include "../sim/sim.h"
#include "../platform/jobs.h"

#include "cull.h"
#include "daylight.h"
#include "fx_light.h"

#include <raylib.h>

/* Fog: a near mist that thickens over the first hundred metres or so (the
 * mood), then a slow haze in which the far forest stands as fading layers of
 * silhouettes, gone at FOG_END. worldFog(d) / world_render_fog_amount(d) is
 * the one curve every shader and the CPU side use; scale from these two
 * values rather than writing distances of your own. */
#define WORLD_RENDER_FOG_START 10.0f
#define WORLD_RENDER_FOG_END   700.0f
#define WORLD_RENDER_MIST_DEPTH 85.0f   /* metres for the near mist to reach 63 % of its weight */

#define WORLD_FOG_STR2(x) #x
#define WORLD_FOG_STR(x) WORLD_FOG_STR2(x)
/* GLSL; needs the fogStart and fogEnd uniforms */
#define WORLD_FOG_GLSL \
    "float worldFog(float d) {\n" \
    "    float mist = 1.0 - exp(-max(d - fogStart, 0.0) / " WORLD_FOG_STR(WORLD_RENDER_MIST_DEPTH) ");\n" \
    "    return min(0.86 * mist + 0.14 * smoothstep(0.55 * fogEnd, fogEnd, d), 1.0);\n" \
    "}\n"

/* The same fog as worldFog, 0 (clear) .. 1 (only fog), d in metres from the eye. */
float world_render_fog_amount(float d);

typedef struct WorldRenderer WorldRenderer;

/* worker_threads: threads that build chunks in the background; 0 picks one
 * per CPU core (less the main thread). The world looks the same either way. */
WorldRenderer *world_render_create(int worker_threads);
void           world_render_destroy(WorldRenderer *wr);
/* Draws the land and the forest in small blocks (voxel.h) or, without, in
 * low-poly facets. A change rebuilds what is in view over the next frames. */
void           world_render_set_voxels(WorldRenderer *wr, bool on);
/* Starts cutting the forest into blocks on the job pool, so that the menu can
 * do it ahead of the first run. world_render_set_voxels waits for what is still
 * missing; until then keep calling jobs_collect. */
void           world_render_prepare_voxels(WorldRenderer *wr);

/* Leaves out what the camera cannot see: beside the screen, behind a hill
 * (cull.h). On from the start; the picture is the same either way. */
void           world_render_set_culling(WorldRenderer *wr, bool on);

/* Call inside BeginMode3D. */
void world_render_draw(WorldRenderer *wr, u64 world_seed, Camera3D cam);

/* Cached-only variant for the planar reflection pass. It never builds,
 * uploads, or queues chunks, so a reflection cannot double streaming work. */
void world_render_draw_reflection(WorldRenderer *wr, u64 world_seed, Camera3D cam);

/* The trees the sim has felled (SimState.felled) and the current tick with
 * its fraction: they are drawn falling, then lying beside a broken stump.
 * NULL draws the untouched forest. */
void world_render_set_felled(WorldRenderer *wr, const WorldFelled *felled, float tick);

/* The scars of slain bosses (scar_render.h), before anything of this frame is
 * drawn; `t` is the fraction of the current tick. NULL: none. */
void world_render_set_scars(WorldRenderer *wr, const SimState *s, float t);

/* Camp fires, candles, glowing caps and fireflies of the forest (decor.h).
 * Additive: call after every opaque thing, inside BeginMode3D. */
void world_render_draw_glow(WorldRenderer *wr, Camera3D cam);

/* Draws the dungeon instead of the forest while the mage is below. */
void world_render_draw_dungeon(WorldRenderer *wr, const DungeonState *d, Camera3D cam, float time);

/* The staff's light: brightens everything the world shader draws within
 * 10 m of pos. Strength 0 switches it off. */
void world_render_set_lantern(WorldRenderer *wr, Vector3 pos, float strength);
/* The light of the hour (daylight.h), before anything of this frame is drawn;
 * daylight_timeless() until the first call. */
void world_render_set_daylight(WorldRenderer *wr, const Daylight *d);
/* For models drawn with the fog shader that glow by themselves: 1 before, 0
 * after them. Night does not darken such a thing, nor day brighten it. */
void world_render_set_own_light(Shader fog, float share);
/* The light of spells and boss attacks, for everything drawn after. */
void world_render_set_fx_lights(WorldRenderer *wr, const FxLights *lights);
/* The same single light in any colour (the story intro's fire and spell). The
 * next set_lantern takes it back. */
void world_render_set_light(WorldRenderer *wr, Vector3 pos, Vector3 color, float strength);

/* Draws the translucent river water with refraction from `refract_tex` (pass a
 * zeroed texture to skip it) and the planar reflection drawn this frame, if any. */
void world_render_draw_water(WorldRenderer *wr, u64 world_seed, Camera3D cam, Texture2D refract_tex, Vector2 resolution);

/* After world_render_draw: is any water of this view to be drawn at all?
 * If not, draw_water needs no copy of the scene. */
bool world_render_water_visible(const WorldRenderer *wr);

/* The river's mirror image. At the start of a frame, before anything else is
 * drawn (outside BeginMode3D and any texture mode), ask reflection_wanted: is
 * a river in sight? If so call begin_reflection, draw the scene with the
 * camera it returns, then end_reflection; this frame's draw_water shows it.
 * Anything below the water plane is clipped, and so is what the river in this
 * view cannot show. */
bool     world_render_reflection_wanted(WorldRenderer *wr, u64 world_seed, Camera3D cam);
Camera3D world_render_begin_reflection(WorldRenderer *wr, Camera3D cam);
void     world_render_end_reflection(WorldRenderer *wr);

/* Adds an expanding interactive water ripple ring at world position `pos`. */
void world_render_add_ripple(WorldRenderer *wr, Vector3 pos, float strength);

/* The fog shader the world draws with, for other models that sit in it. */
Shader world_render_fog_shader(const WorldRenderer *wr);
/* Shared Aseprite pixel-art textures (point-filtered, repeat-wrapped). */
Texture2D world_render_grit_tex(const WorldRenderer *wr);
const Culler *world_render_culler(const WorldRenderer *wr);   /* as of the last world_render_draw */
JobPool  *world_render_jobs(const WorldRenderer *wr);   /* its workers, NULL without */
/* Sets triplanar detail scale and strength (0 = untextured) on the fog shader. */
void world_render_set_detail(WorldRenderer *wr, float scale, float strength);

/* Main-thread time the last world_render_draw spent on chunks, in ms: building
 * the ones under the camera, uploading the ones the workers finished. */
float world_render_stream_ms(const WorldRenderer *wr);

/* Chunks in view (terrain and decor) that are not built yet; 0 once the view is complete. */
int world_render_missing(WorldRenderer *wr, u64 world_seed, Camera3D cam);

/* The near terrain's colour of the ground at (x, z) with this surface normal
 * (render only; the far layer paints its coarse ground with it). */
Color world_render_ground_color(u64 world_seed, float x, float z, Vector3 normal);

/* Render-side terrain height (float), for the camera. */
float world_render_height(u64 world_seed, float x, float z);

/* The same height read off the metre grid that the blocks are cut from, and
 * remembered: for what is drawn on the ground every frame. A few centimetres
 * from world_render_height on broken ground, a hundredth of the cost. */
float world_render_land(u64 world_seed, float x, float z);

/* Height and normal of the terrain as it is drawn: the triangle of the chunk
 * grid under (x, z), not the smooth function behind it. Feet stand on this.
 * `normal` may be NULL. */
float world_render_ground(u64 world_seed, float x, float z, Vector3 *normal);
/* The top of the block under (x, z), as the chunks around the mage are cut. */
float world_render_block_top(u64 world_seed, float x, float z);
/* Is there a floor somebody built at or below y: a bridge's deck, a room, a
 * stair, a roof? Then `top` is its height. */
bool world_render_floor(u64 world_seed, float x, float y, float z, float *top);
/* What a foot at (x, z) treads on when its body stands at height y: the floor
 * or the block of land. Over an edge or in a wall it stays level with the body. */
float world_render_tread(u64 world_seed, float x, float y, float z);
/* The height a body rides at there: world_render_ground on land; on a floor
 * the mean around it, so that stairs and an arched deck are a slope. */
float world_render_ride(u64 world_seed, float x, float y, float z, Vector3 *normal);
/* Where something that stands still is put: on the block or on the land,
 * whichever look is on. Main thread. */
float world_render_stand(u64 world_seed, float x, float z);

#endif
