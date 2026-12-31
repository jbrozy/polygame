/* scar_render.h - how a boss's scar looks (world/scar.h, sim/scars.h).
 *
 * The veins of a scar are painted once into a tile of one texture: how deep
 * inside a vein a spot lies, the glow around it, how far along the vein it is
 * and how dead the land. The world's shaders look their own position up in it
 * (SCAR_GLSL), so growing, glowing and pulsing cost no geometry and no chunk
 * is rebuilt. Painting is spread over the job pool.
 */
#ifndef PG_SCAR_RENDER_H
#define PG_SCAR_RENDER_H

#include "../platform/jobs.h"
#include "../sim/sim.h"
#include "vfx.h"

#include <raylib.h>

#define SCAR_RENDER_MAX 6   /* one per ladder boss; tiles of the texture, 3 x 2 */

/* What a shader is drawing, its scarMode uniform. */
typedef enum ScarMode {
    SCAR_MODE_NONE = 0,   /* creatures, the mage, things in a hand */
    SCAR_MODE_GROUND,     /* veins run through it */
    SCAR_MODE_STANDING,   /* trees, walls, grass: charred, with cracks glowing in the bark */
    SCAR_MODE_FAR,        /* ground and trees in one mesh: the face's direction decides */
} ScarMode;

/* GLSL: vec3 scarLight(world position, normal, block size, inout colour)
 * chars the colour and returns the light to add on top of it. */
#define SCAR_GLSL \
    "uniform sampler2D scarAtlas;\n" \
    "uniform int scarCount;\n" \
    "uniform float scarMode;\n" \
    "uniform float scarTime;\n" \
    "uniform vec4 scarAt[6];\n"      /* heart x, z; grown so far; the pulse, -1 without */ \
    "uniform vec4 scarHot[6];\n"     /* colour of a vein's core; w: tile of the atlas */ \
    "uniform vec3 scarRim[6];\n" \
    "float scarHash(vec3 p) { return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453); }\n" \
    "float scarNoise(vec3 p) {\n" \
    "    vec3 i = floor(p), f = fract(p);\n" \
    "    f = f * f * (3.0 - 2.0 * f);\n" \
    "    vec4 a = vec4(scarHash(i), scarHash(i + vec3(1, 0, 0)), scarHash(i + vec3(0, 1, 0)), scarHash(i + vec3(1, 1, 0)));\n" \
    "    vec4 b = vec4(scarHash(i + vec3(0, 0, 1)), scarHash(i + vec3(1, 0, 1)), scarHash(i + vec3(0, 1, 1)), scarHash(i + vec3(1, 1, 1)));\n" \
    "    vec4 m = mix(a, b, f.z);\n" \
    "    return mix(mix(m.x, m.y, f.x), mix(m.z, m.w, f.x), f.y);\n" \
    "}\n" \
    "vec3 scarLight(vec3 pos, vec3 normal, float block, inout vec3 c) {\n" \
    "    vec3 light = vec3(0.0);\n" \
    "    if (scarMode < 0.5) return light;\n" \
    "    bool ground = scarMode < 1.5 || (scarMode > 2.5 && normal.y > 0.6);\n" \
    "    block = ground ? max(block, 0.125) : 0.0625;\n"   /* cracks are finer than the blocks of the bark */ \
    "    vec3 at = (floor((pos - normal * block * 0.5) / block + 0.001) + 0.5) * block;\n" \
    "    for (int i = 0; i < scarCount; ++i) {\n" \
    "        vec2 uv = (at.xz - scarAt[i].xy) / 200.0 + 0.5;\n" \
    "        if (uv.x <= 0.002 || uv.y <= 0.002 || uv.x >= 0.998 || uv.y >= 0.998) continue;\n" \
    "        vec2 tile = vec2(mod(scarHot[i].w, 3.0), floor(scarHot[i].w / 3.0));\n" \
    "        vec4 s = textureLod(scarAtlas, (tile + uv) / vec2(3.0, 2.0), 0.0);\n" \
    "        if (s.a + s.g <= 0.0) continue;\n" \
    "        float grow = scarAt[i].z, pulse = scarAt[i].w;\n" \
    "        float born = grow >= 1.0 ? 1.0 : 1.0 - smoothstep(grow - 0.02, grow + 0.004, s.b);\n" \
    "        float front = grow >= 1.0 ? 0.0 : exp(-abs(grow - s.b) * 26.0) * step(s.b, grow);\n" \
    "        float behind = pulse - s.b;\n"   /* the beat: a crest with a tail, no light runs ahead of it */ \
    "        float beat = pulse < 0.0 ? 0.0 : (behind > 0.0 ? exp(-behind * 9.0) : exp(behind * 60.0));\n" \
    "        float level = 0.62 + 0.08 * sin(scarTime * 1.7 - s.b * 14.0) + 1.1 * beat + 1.6 * front;\n" \
    "        float heart = exp(-distance(at.xz, scarAt[i].xy) / 11.0);\n" \
    "        float grey = dot(c, vec3(0.34));\n" \
    "        if (ground) {\n" \
    "            c = mix(c, vec3(grey * 0.42), s.a * born * 0.72);\n" \
    "            c *= 1.0 - 0.6 * smoothstep(0.0, 0.25, s.r) * born;\n" \
    "            float crust = scarNoise(at * vec3(1.9, 1.0, 1.9)) * 0.65 + scarHash(floor(at / 0.25)) * 0.35;\n" \
    "            float core = smoothstep(0.42, 0.80, s.r * 1.15 - 0.95 * crust + 0.34);\n" \
    "            light += scarRim[i] * heart * heart * 0.55 * born;\n" \
    "            light += born * level * (scarHot[i].rgb * core * core * 1.45\n" \
    "                   + scarRim[i] * (0.55 * s.g * s.g + 0.85 * core + 0.22 * smoothstep(0.02, 0.3, s.r) * (1.0 - crust)));\n" \
    "        } else {\n" \
    "            c = mix(c, vec3(grey * 0.35), s.a * born * 0.8);\n" \
    "            float bark = scarNoise(vec3(at.x * 2.3, at.y * 0.7, at.z * 2.3) + 3.0);\n" \
    "            float crack = (1.0 - smoothstep(0.02, 0.06, abs(bark - 0.5))) * smoothstep(0.30, 0.5, scarNoise(at * 0.35 + 9.0))\n" \
    "                        * smoothstep(0.02, 0.45, s.g + 0.12);\n" \
    "            light += born * s.a * level * crack * mix(scarRim[i], scarHot[i].rgb, 0.4) * 1.3;\n" \
    "            light += scarRim[i] * born * level * (s.g * 0.24 + 0.22 * heart);\n" \
    "        }\n" \
    "    }\n" \
    "    return light;\n" \
    "}\n"

typedef struct ScarRender ScarRender;

ScarRender *scar_render_create(JobPool *jobs);   /* jobs may be NULL */
void        scar_render_destroy(ScarRender *r);  /* after the pool has finished every job */

/* Shaders built with SCAR_GLSL. */
void scar_render_add_shader(ScarRender *r, Shader shader);

/* Once a frame, before the world is drawn: paints what is new and tells the
 * shaders. `t`: the fraction of the current tick. NULL: no scars (a dungeon,
 * the intro). */
void scar_render_update(ScarRender *r, const SimState *s, float t);
void scar_render_mode(ScarRender *r, ScarMode mode);   /* for every shader */

Color scar_color(u32 tier, bool core);                 /* a vein's core or its glow */
const char *scar_banner(u32 tier);
/* Sparks drifting around the mage inside a scar, in 3D mode. */
void  scar_render_motes(Vfx *v, const SimState *s, Vector3 around);
/* A growing scar on the map, over the cells `seen` allows. */
typedef Vector2 (*ScarToScreen)(void *ctx, float x, float z, bool *seen);
void  scar_render_map(const SimState *s, ScarToScreen to_screen, void *ctx, float pixels_per_metre);

#endif
