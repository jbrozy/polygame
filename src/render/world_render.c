#include "world_render.h"
#include "voxel.h"
#include "fine_blocks.h"
#include "fine_props.h"
#include "ground_bank.h"
#include "cull.h"
#include "static_mesh.h"
#include "shader.h"
#include "wind.h"
#include "site_render.h"
#include "dungeon_render.h"
#include "decor.h"
#include "scar_render.h"
#include "far_render.h"
#include "vfx.h"
#include "cascade_render.h"
#include "../world/cascade.h"
#include "../world/rivers.h"
#include "../world/sites.h"
#include "../world/plots.h"
#include "../platform/jobs.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>
#include <string.h>

#define VIEW_CHUNKS      3     /* chunks drawn in each direction from the camera */
#define CACHE_SLOTS      128   /* roomy LRU so turning/backtracking never rebuilds */
#define MAX_CHUNK_JOBS   24    /* terrain chunks being built on the job pool at once */
#define UPLOAD_BUDGET_MS 1.0   /* GPU uploads of finished chunks per frame; at least one always goes */
#ifdef __EMSCRIPTEN__
#define BANKS_REACH      0.0f  /* a browser has no worker to make them */
#else
#define BANKS_REACH      18.0f /* metres: the ground's steps are worn into banks (ground_bank.h) */
#endif
#define TERRAIN_STEP_M   2     /* terrain grid spacing */
#define TERRAIN_QUADS    (WORLD_CHUNK_METRES / TERRAIN_STEP_M)
#define TERRAIN_MAX_QUADS WORLD_CHUNK_METRES   /* 1 m grid where the ground has cliffs, brooks or falls */
#define TERRAIN_FINE_SLOPE 0.9f                /* metres up per metre along */

/* ------------------------------------------------------------- fog shader */

/* Per-pixel distance fog + world-space triplanar pixel-art texturing
 * (assets/textures built in Aseprite) + a bleak, desaturated "trist"
 * colour grade. The mage's staff lights the dark of a dungeon (lantern).
 * Trees and bushes bend in the wind (wind.h) where 'bend' is not 0; fragPos
 * stays where the point is at rest, so the bark's texture moves with it. */
static const char *FOG_VS =
    "#version 330\n"
    "in vec3 vertexPosition;\n"
    "in vec2 vertexTexCoord;\n"
    "in vec4 vertexNormal;\n"
    "in vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "uniform mat4 matModel;\n"
    "uniform vec3 viewPos;\n"
    "uniform vec3 bend;\n"
    "uniform float time;\n"
    "out vec3 fragPos;\n"
    "out vec3 fragNormal;\n"
    "out vec2 fragTexCoord;\n"
    "out vec4 fragColor;\n"
    "out vec3 ownPos;\n"        /* in the space of the model, where its blocks stand straight */
    "out vec3 ownNormal;\n"
    "out vec3 ownEye;\n"
    "out float skyShare;\n"     /* 1: only the sky lights it, 0: lamps do (static_mesh.h) */
    WIND_GLSL
    BLOCK_TONE_VS_GLSL
    SKIN_VS_GLSL
    "void main() {\n"
    "    blockTonePlace(vertexPosition, vertexNormal.xyz);\n"
    "    vec3 p = skinned(vertexPosition);\n"
    "    fragPos = vec3(matModel * vec4(p, 1.0));\n"
    "    fragNormal = mat3(matModel) * skinnedTurn(vertexNormal.xyz);\n"
    "    fragTexCoord = vertexTexCoord;\n"
    "    fragColor = vertexColor;\n"
    "    ownPos = vertexPosition;\n"
    "    ownNormal = vertexNormal.xyz;\n"
    "    skyShare = clamp(vertexNormal.w, 0.0, 1.0);\n"
    "    ownEye = ((viewPos - matModel[3].xyz) * mat3(matModel)) / dot(matModel[0].xyz, matModel[0].xyz);\n"
    "    if (bend.x > 0.0) {\n"
    "        vec3 root = matModel[3].xyz;\n"
    "        float calm = smoothstep(60.0, 95.0, distance(root, viewPos));\n"   /* the far forest (far_render.c) stands still */
    "        vec3 off = windBend(fragPos, root, bend, time) * (1.0 - calm);\n"
    "        p += (off * mat3(matModel)) / dot(matModel[0].xyz, matModel[0].xyz);\n"   /* back to model space */
    "    }\n"
    "    gl_Position = mvp * vec4(p, 1.0);\n"
    "}\n";

static const char *FOG_FS =
    "#version 330\n"
    "in vec3 fragPos;\n"
    "in vec3 fragNormal;\n"
    "in vec2 fragTexCoord;\n"
    "in vec4 fragColor;\n"
    "in vec3 ownPos;\n"
    "in vec3 ownNormal;\n"
    "in vec3 ownEye;\n"
    "in float skyShare;\n"
    "uniform float ownLight;\n"        /* 1 for what glows by itself (world_render_set_own_light) */
    "uniform sampler2D texture0;\n"
    "uniform vec4 colDiffuse;\n"
    "uniform vec3 viewPos;\n"
    "uniform vec3 fogColor;\n"
    "uniform float fogStart;\n"
    "uniform float fogEnd;\n"
    "uniform vec3 lanternPos;\n"
    "uniform float lanternStrength;\n"
    "uniform vec3 lanternColor;\n"
    "uniform float detailScale;\n"
    "uniform float detailStrength;\n"
    "uniform float voxelSize;\n"         /* metres; 0: not made of blocks */
    "uniform vec4 hitFlash;\n"          /* a struck creature flares (feel.h), 0 for the rest */
    "out vec4 finalColor;\n"
    WORLD_FOG_GLSL
    DAYLIGHT_GLSL
    SCAR_GLSL
    FX_LIGHT_GLSL
    FINE_GLSL
    BLOCK_TONE_FS_GLSL
    "void main() {\n"
    "    vec4 c = colDiffuse * fragColor;\n"
    "    c.rgb *= blockTone();\n"
    "    int stuff = int(fragColor.a * 255.0 + 0.5);\n"
    "    if (fineBlocks > 0.0) {\n"             /* a building: the alpha is a Block */
    "        c.rgb = fineFoot(c.rgb, fragPos, fragNormal, stuff);\n"
    "        c.rgb *= fineLook(fragPos, fragNormal, viewPos, stuff);\n"
    "        c.a = 1.0;\n"
    "    } else if (voxelSize == 0.0 && stuff >= 58 && stuff <= 62) {\n"   /* a tree, a rock, a creature: what it is made of (fine_props.h) */
    "        c.rgb *= fineThing(ownPos, ownNormal, ownEye, fragTexCoord, fragColor.rgb, stuff);\n"
    "        c.a = colDiffuse.a;\n"
    "    } else if (detailStrength > 0.001) {\n"
    "        vec3 n = length(fragNormal) > 0.0001 ? abs(normalize(fragNormal)) : vec3(0.0, 1.0, 0.0);\n"
    "        vec3 w = n * n * n;\n"
    "        w /= max(w.x + w.y + w.z, 0.0001);\n"
    "        vec3 at = fragPos;\n"
    "        float fine = 0.0;\n"
    "        if (voxelSize > 0.0) {\n"       /* the ground: small blocks near by, one shade and one spot of the texture for each large one far off */
    "            vec3 cell = floor((fragPos - normalize(fragNormal) * voxelSize * 0.5) / voxelSize + 0.001);\n"
    "            at = (cell + 0.5) * voxelSize;\n"
    "            float r = fract(sin(dot(cell, vec3(127.1, 311.7, 74.7))) * 43758.5453);\n"
    "            vec3 q = fragPos * 4.0 * LAND;\n"             /* small blocks */
    "            fine = 1.0 - smoothstep(1.0, 4.0, max(length(dFdx(q)), length(dFdy(q))));\n"
    "            c.rgb *= 1.0 + (r - 0.5) * 0.18 * (1.0 - 0.7 * fine) * clamp(1.0 - length(viewPos - fragPos) / 90.0, 0.0, 1.0);\n"
    "            c.a = 1.0;\n"
    "            if (fine > 0.0) c.rgb *= mix(vec3(1.0), fineGround(fragPos, fragNormal, viewPos, c.rgb, fragColor.a < 0.998), fine);\n"
    FINE_WEIGHT_GLSL
    "        }\n"
    "        vec3 p = at * detailScale;\n"
    "        vec3 tx = texture(texture0, p.zy).rgb;\n"
    "        vec3 ty = texture(texture0, p.xz).rgb;\n"
    "        vec3 tz = texture(texture0, p.xy).rgb;\n"
    "        vec3 tex = tx * w.x + ty * w.y + tz * w.z;\n"
    "        c.rgb *= mix(vec3(1.0), tex * 1.18, detailStrength * (1.0 - 0.75 * fine));\n"
    "    } else if (fragTexCoord.x >= 16.0) {\n"
    /* a 4 x 4 atlas: U = 16 * (tile + 1) + u, and u, v repeat inside the tile */
    "        float t = floor(fragTexCoord.x / 16.0);\n"
    "        vec2 l = fract(vec2(fragTexCoord.x - t * 16.0, fragTexCoord.y));\n"
    "        t -= 1.0;\n"
    "        vec2 a = (vec2(mod(t, 4.0), floor(t / 4.0)) + clamp(l, 0.004, 0.996)) / 4.0;\n"
    "        c.rgb *= texture(texture0, a).rgb * 1.22;\n"
    "    } else {\n"
    "        if (fragTexCoord.x >= 0.0) c.rgb *= texture(texture0, fragTexCoord).rgb * 1.22;\n"
    "    }\n"
    "    c.rgb *= fineLate();\n"
    "    /* Trist grade: mute saturation and wash lightly into cold ash-slate. */\n"
    "    float luma = dot(c.rgb, vec3(0.299, 0.587, 0.114));\n"
    "    c.rgb = mix(c.rgb, vec3(luma) * vec3(0.92, 0.96, 1.04), 0.34);\n"
    "    vec3 light = scarLight(fragPos, length(fragNormal) > 0.0001 ? normalize(fragNormal) : vec3(0.0, 1.0, 0.0), voxelSize, c.rgb);\n"
    "    float lamp = max(1.0 - length(lanternPos - fragPos) / 10.0, 0.0);\n"
    "    c.rgb = dayLit(c.rgb, skyShare * (1.0 - ownLight)) + c.rgb * lanternStrength * lamp * lamp * lanternColor + (c.rgb * 2.6 + 0.03) * fxLight(fragPos);\n"
    "    c.rgb = mix(c.rgb, hitFlash.rgb, hitFlash.a);\n"
    "    float f = worldFog(length(viewPos - fragPos));\n"
    "    finalColor = vec4(mix(c.rgb, fogColor, f) + light * (1.0 - 0.6 * f), c.a);\n"   /* it glows through the mist */
    "}\n";

#define MAX_WATER_RIPPLES 8

/* Overcast borderland water, built of blocks like the cascades:
 * - one flat block of surface per 1/6 m wherever the ground lies below the
 *   water, so the shore steps (build_water_cpu)
 * - per-block tilt, shimmer and foam carried downstream by the current
 * - concentric ripples from wading/splashes/spells, read per block
 * - screen-space refraction with Beer-Lambert depth absorption
 * - Fresnel-weighted planar reflection: the scene is drawn a second time from
 *   a camera mirrored below the water plane (world_render_begin_reflection)
 * - brooks, which lie higher than that plane, and rivers with the mirror
 *   switched off look their reflection up in the picture behind the water */
static const char *WATER_VS =
    "#version 330\n"
    "in vec3 vertexPosition;\n"
    "in vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "out vec3 fragPos;\n"
    "out float fragDepth;\n"
    "out vec3 fragFlow;\n"   /* xz direction, z = speed */
    "void main() {\n"
    "    fragPos = vertexPosition;\n"
    "    fragDepth = vertexColor.r;\n"
    "    vec2 dir = vertexColor.gb * 2.0 - 1.0;\n"
    "    fragFlow = vec3(dir / max(length(dir), 0.001), vertexColor.a);\n"
    "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
    "}\n";

/* Every block of surface (1/6 m, as the cascades) carries one value: its
 * own small tilt, its shimmer and its foam, carried a whole block at a time
 * downstream with the current, fastest mid-stream. The tilt bends the
 * reflection per block, so the mirror breaks into facets. Shallow blocks at
 * the shore and blocks in a fast current froth white now and then. */
static const char *WATER_FS =
    "#version 330\n"
    "in vec3 fragPos;\n"
    "in float fragDepth;\n"
    "in vec3 fragFlow;\n"
    "uniform sampler2D texture0;\n"
    "uniform sampler2D gritTex;\n"
    "uniform sampler2D reflectTex;\n"
    "uniform vec3 viewPos;\n"
    "uniform vec3 fogColor;\n"
    "uniform float fogStart;\n"
    "uniform float fogEnd;\n"
    "uniform float time;\n"
    "uniform vec2 resolution;\n"
    "uniform float hasRefract;\n"
    "uniform float hasGrit;\n"
    "uniform float hasReflect;\n"
    "uniform float mirrorY;\n"          /* the plane reflectTex was drawn for */
    "uniform mat4 mvp;\n"
    "uniform vec4 ripples[8];\n"
    "uniform vec3 bodyDir;\n"          /* towards the moon or the hidden sun */
    "uniform float glint;\n"
    "out vec4 finalColor;\n"
    "float hash2(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
    "float vnoise(vec2 p) {\n"
    "    vec2 i = floor(p), f = fract(p);\n"
    "    f = f * f * (3.0 - 2.0 * f);\n"
    "    return mix(mix(hash2(i), hash2(i + vec2(1, 0)), f.x),\n"
    "               mix(hash2(i + vec2(0, 1)), hash2(i + vec2(1, 1)), f.x), f.y);\n"
    "}\n"
    WORLD_FOG_GLSL
    DAYLIGHT_GLSL
    "void main() {\n"
    "    const float VOX = 6.0;\n"
    "    vec2 cell = floor(fragPos.xz * VOX);\n"
    "    vec2 centre = (cell + 0.5) / VOX;\n"
    "    float speed = fragFlow.z;\n"
    "    /* the current carries the pattern a whole block at a time */\n"
    "    vec2 shift = floor(fragFlow.xy * time * (0.25 + 1.6 * speed) * VOX);\n"
    "    vec2 src = cell - shift;\n"
    "    float slow = floor(time * 1.3 + hash2(src * 0.37) * 5.0);\n"
    "    float n1 = hash2(src);\n"
    "    float n2 = hash2(src.yx + 17.0);\n"
    "    float flick = hash2(src + slow * 3.1);\n"
    "    /* broad swells, read at the block centre: flat blocks, stepped tilts */\n"
    "    vec2 q = centre * 0.55 + vec2(time * 0.2, time * 0.08);\n"
    "    vec2 grad = vec2(vnoise(q + vec2(0.5, 0.0)) - vnoise(q), vnoise(q + vec2(0.0, 0.5)) - vnoise(q)) * 0.5;\n"
    "    grad += (vec2(n1, n2) - 0.5) * (0.07 + 0.12 * speed);\n"
    "    float ringGlint = 0.0;\n"
    "    for (int i = 0; i < 8; ++i) {\n"
    "        float age = time - ripples[i].z;\n"
    "        if (ripples[i].w > 0.0 && age >= 0.0 && age < 2.2) {\n"
    "            vec2 dv = centre - ripples[i].xy;\n"
    "            float d = length(dv) + 0.0001;\n"
    "            float ring = d - age * 2.8;\n"
    "            float fade = (1.0 - age / 2.2) * ripples[i].w;\n"
    "            float env = exp(-ring * ring * 3.8) * fade;\n"
    "            grad += (dv / d) * cos(ring * 7.5) * env * 0.2;\n"
    "            ringGlint += step(abs(ring), 0.12) * fade * 0.3;\n"
    "        }\n"
    "    }\n"
    "    float gritVal = 1.0;\n"
    "    if (hasGrit > 0.5) gritVal = mix(1.0, texture(gritTex, centre * 0.16).r * 1.15, 0.3);\n"
    "    vec3 N = normalize(vec3(-grad.x, 1.0, -grad.y));\n"
    "    vec3 V = normalize(viewPos - fragPos);\n"
    "    float ndotv = clamp(dot(N, V), 0.0, 1.0);\n"
    "    float fresnel = 0.04 + 0.96 * pow(1.0 - ndotv, 3.5);\n"
    "    vec3 shallowCol = dayLit(vec3(0.11, 0.15, 0.15), 1.0);\n"
    "    vec3 deepCol    = dayLit(vec3(0.045, 0.072, 0.088), 1.0);\n"
    "    vec3 H          = normalize(V + bodyDir);\n"
    /* the moon's path: the nearer to its mirror image, the more blocks glint */
    "    float path      = pow(max(dot(normalize(vec3(N.x * 0.6, N.y, N.z * 0.6)), H), 0.0), 220.0);\n"
    "    float spec      = step(1.0 - 0.45 * path, flick) * 0.4 * glint;\n"
    "    vec3 skyTint    = dayLit(vec3(0.17, 0.20, 0.24), 1.0);\n"
    "    vec2 uv = gl_FragCoord.xy / resolution;\n"
    "    vec3 reflected = skyTint;\n"
    "    if (hasReflect > 0.5 && abs(fragPos.y - mirrorY) < 0.1) {\n"
    "        float wobble = 0.05 / (1.0 + length(viewPos - fragPos) * 0.08);\n"
    "        vec2 reflUV = clamp(vec2(uv.x, 1.0 - uv.y) + N.xz * wobble, vec2(0.002), vec2(0.998));\n"
    "        reflected = texture(reflectTex, reflUV).rgb;\n"
    "    } else if (hasRefract > 0.5) {\n"
    /* what stands some metres along the mirrored ray, if the picture has it */
    "        vec4 hit = mvp * vec4(fragPos + reflect(-V, normalize(vec3(N.x * 0.5, N.y, N.z * 0.5))) * 6.0, 1.0);\n"
    "        vec2 at = hit.xy / max(hit.w, 0.001) * 0.5 + 0.5;\n"
    "        vec2 edge = smoothstep(vec2(0.0), vec2(0.12), at) * smoothstep(vec2(0.0), vec2(0.12), 1.0 - at);\n"
    "        float known = hit.w > 0.0 ? edge.x * edge.y : 0.0;\n"
    "        reflected = mix(skyTint, texture(texture0, clamp(at, vec2(0.002), vec2(0.998))).rgb, known);\n"
    "    }\n"
    /* a dark wood mirrors darker still: lifted, so that it reads as a mirror */
    "    reflected *= 1.0 + 0.45 / max(skyLight.g, 1.0);\n"
    "    float reflectW = clamp(0.06 + 0.94 * pow(1.0 - ndotv, 1.8), 0.42, 0.90);\n"
    "    vec3 col;\n"
    "    float outAlpha = 0.92;\n"
    "    if (hasRefract > 0.5 && resolution.x > 1.0) {\n"
    "        vec2 refrUV = clamp(uv + N.xz * 0.03, vec2(0.002), vec2(0.998));\n"
    "        vec3 bedCol = texture(texture0, refrUV).rgb;\n"
    "        vec3 absorb = exp(-fragDepth * vec3(2.4, 1.55, 1.35));\n"
    "        vec3 refracted = mix(deepCol, bedCol * absorb + shallowCol * (1.0 - absorb) * 0.55, 0.88);\n"
    "        col = mix(refracted, reflected, reflectW);\n"
    "        outAlpha = 0.55 + 0.45 * clamp(fragDepth * 4.0, 0.0, 1.0);\n"
    "    } else {\n"
    "        col = mix(shallowCol, deepCol, clamp(fragDepth * 1.5, 0.0, 1.0));\n"
    "        col = mix(col, reflected, reflectW);\n"
    "        outAlpha = clamp(0.5 + fragDepth * 0.45 + fresnel * 0.25, 0.5, 0.9);\n"
    "    }\n"
    "    /* each block a shade of its own, some catching the light */\n"
    "    col *= 0.9 + 0.2 * flick;\n"
    "    col += vec3(0.55, 0.62, 0.68) * (spec + ringGlint * min(skyLight.g, 1.0));\n"
    "    /* white water: at the shallow shore, and streaks in a fast current */\n"
    "    float shore = step(fragDepth, 0.17) * step(0.93, hash2(src * 1.3 + slow));\n"
    "    float race  = step(0.998 - speed * speed * 0.012, n1);\n"
    "    float foam = max(shore, race);\n"
    "    col = mix(col, dayLit(vec3(0.62, 0.68, 0.68), 1.0), foam * 0.75);\n"
    "    outAlpha = max(outAlpha, foam * 0.9);\n"
    "    col *= gritVal;\n"
    "    float f = worldFog(length(viewPos - fragPos));\n"
    "    finalColor = vec4(mix(col, fogColor, f), mix(outAlpha, 1.0, f));\n"
    "}\n";

#define MIRROR_BLOCKS_FROM 12.0f /* the same in the river's mirror, at half the resolution */
#define MIRROR_REACH      180.0f /* metres the mirror looks: past that a reflection is nearly all mist */
#define BIG_BLOCKS_FROM 45.0f   /* metres: where a forest in small blocks would cost more than it shows */

#define DAYLIT_SHADERS 5
#define BANK_CELLS 4   /* squares a chunk's banks are split into, each way */

/* ------------------------------------------------------------------ cache */

typedef struct ChunkSlot {
    bool      used;
    i32       cx, cz;
    u32       last_frame;
    StaticMesh *terrain;
    StaticMesh *banks;    /* only while the mage is near */
    bool      banks_asked;
    LandBlock land;       /* its ground, for the culler */
    BoundingBox water_box, falls_box, rock_box;
    BoundingBox river_box;   /* the part of the water that lies at WORLD_WATER_LEVEL */
    Model     water;
    bool      has_water, has_river;
    Model     falls;      /* pools and falls of cascades whose foot is here */
    bool      has_falls;
    Model     falls_rock; /* their boulder sills and wet stones */
    bool      has_falls_rock;
    u32       prop_count;
    WorldProp props[WORLD_MAX_PROPS_PER_CHUNK];
    Vector3   prop_pos[WORLD_MAX_PROPS_PER_CHUNK];
    Color     prop_tint[WORLD_MAX_PROPS_PER_CHUNK];  /* corrupted land discolours the woods */
} ChunkSlot;

typedef struct ChunkKey { i32 cx, cz; } ChunkKey;

/* A terrain chunk built off the main thread: the inputs, then the CPU meshes
 * and props, then uploaded by the main thread (chunk_job_done). */
typedef struct ChunkData {
    WorldRenderer *wr;
    u64       seed;
    u32       gen;
    i32       cx, cz;
    bool      voxels;
    StaticPack *terrain;
    LandBlock land;
    Mesh      water_mesh;
    bool      has_water, has_river;
    BoundingBox river_box;
    Mesh      falls_mesh;
    bool      has_falls;
    Mesh      falls_rock_mesh;
    bool      has_falls_rock;
    u32       prop_count;
    WorldProp props[WORLD_MAX_PROPS_PER_CHUNK];
    Vector3   prop_pos[WORLD_MAX_PROPS_PER_CHUNK];
    Color     prop_tint[WORLD_MAX_PROPS_PER_CHUNK];
} ChunkData;

struct WorldRenderer {
    Shader    fog;
    ScarRender *scars;
    Shader    water;
    Shader    falls;
    int       loc_view_pos;
    int       loc_water_view, loc_water_time, loc_water_ripples;
    int       loc_water_res, loc_water_has_refract, loc_water_has_grit, loc_water_has_reflect;
    int       loc_time, loc_bend;
    Vector3   bend;            /* what loc_bend was last set to */
    RenderTexture2D reflect;   /* the scene seen from below the water plane, half resolution */
    bool      reflect_broken;  /* the driver would not give us one: never asked again */
    bool      reflect_valid;   /* drawn this frame */
    Rectangle mirror_window;   /* the part of the mirrored view that the river shows, -1..1 */
    float     ripples[MAX_WATER_RIPPLES * 4];
    int       ripple_cursor;
    int       loc_detail_scale, loc_detail_strength, loc_voxel;
    bool      voxels;     /* the voxel look (voxel.h) */
    Texture2D tex_terrain, tex_stone, tex_grit;
    Color     fog_color;
    Model     props[PROP_COUNT];       /* the models drawn: one of the two sets below */
    Model     facets[PROP_COUNT], blocks[PROP_COUNT];   /* as loaded; as voxels, made when first wanted */
    StaticMesh *near_blocks[PROP_COUNT], *big_blocks[PROP_COUNT];  /* the voxels to draw, and again at twice the size, for BIG_BLOCKS_FROM on */
    FineProps *fine_props;             /* and again, much finer, for those around the camera */
    Model     mid_blocks[PROP_COUNT], undergrowth[PROP_COUNT];   /* what decor.c bakes: mid_blocks or facets */
    struct PropCut *cuts;              /* one for each kind, while the voxels are being made */
    int       cuts_left;
    bool      blocks_made;
    bool      prop_loaded[PROP_COUNT];
    float     prop_reach[PROP_COUNT];  /* widest horizontal extent at scale 1 (canopy, branches) */
    float     prop_low[PROP_COUNT], prop_top[PROP_COUNT];
    Culler   *culler;
    u64       land_key[2]; /* the ground the culler was last told about */
    u32       land_version;
    int       loc_fx_at[2], loc_fx_color[2], loc_fx_count[2];   /* fx_light.h: the fog shader's, the plants' */
    int       loc_lantern_pos, loc_lantern_strength, loc_lantern_color;
    Shader    daylit[DAYLIT_SHADERS];
    int       loc_fog_color[DAYLIT_SHADERS], loc_sky_light[DAYLIT_SHADERS], loc_body, loc_glint;
    u64       seed;
    u32       seed_gen;
    bool      seed_init;
    u32       frame;
    ChunkSlot slots[CACHE_SLOTS];
    /* Chunks are built on the job pool and uploaded on the main thread.
     * Only the main thread touches 'building'; NULL jobs builds inline. */
    JobPool   *jobs;
    ChunkKey   building[MAX_CHUNK_JOBS];
    int        building_count;
    float      stream_ms;   /* main-thread time on chunks in the last draw: inline builds, uploads */
    SiteRenderer    *sites;
    DungeonRenderer *dungeon;
    Decor           *decor;
    FarRender       *far;     /* the forest beyond the near chunks, to the horizon; grass, leaves, bones, glades: decoration only */
    const WorldFelled *felled;
    float             felled_tick;
};

static float fx_f(fx v) { return fx_to_float(v); }

float world_render_height(u64 world_seed, float x, float z)
{
    /* float -> fixed only to ask the same function the sim asks */
    return fx_f(world_height(world_seed, (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE)));
}

/* The land at a point of the metre grid. Rings, sparks and feet ask for the
 * same few points every frame, so each thread keeps its last answers. */
static float metre_height(u64 seed, i32 x, i32 z)
{
    enum { SIDE = 128 };
    typedef struct { u64 seed; i32 x, z; float height; bool known; } Entry;
    static PG_TLS Entry cache[SIDE][SIDE];
    Entry *e = &cache[z & (SIDE - 1)][x & (SIDE - 1)];
    if (!e->known || e->seed != seed || e->x != x || e->z != z)
        *e = (Entry){ seed, x, z, fx_f(world_height(seed, FX_INT(x), FX_INT(z))), true };
    return e->height;
}

float world_render_land(u64 world_seed, float x, float z)
{
    float x0 = floorf(x), z0 = floorf(z);
    i32 ix = (i32)x0, iz = (i32)z0;
    float near = Lerp(metre_height(world_seed, ix, iz), metre_height(world_seed, ix + 1, iz), x - x0);
    float far = Lerp(metre_height(world_seed, ix, iz + 1), metre_height(world_seed, ix + 1, iz + 1), x - x0);
    return Lerp(near, far, z - z0);
}

/* The terrain grid of a chunk, in metres: fine where a cascade or a brook
 * cuts its steps and where cliffs rise, coarse on rolling ground. Feet ask
 * for this many times a frame, so each thread keeps its last answers. */
static int terrain_step(u64 seed, i32 cx, i32 cz)
{
    enum { SIDE = 16, SPAN = 4, QUADS = WORLD_CHUNK_METRES / SPAN };
    typedef struct { u64 seed; i32 cx, cz; int step; } Entry;
    static PG_TLS Entry cache[SIDE][SIDE];
    Entry *e = &cache[cz & (SIDE - 1)][cx & (SIDE - 1)];
    if (e->step && e->seed == seed && e->cx == cx && e->cz == cz) return e->step;

    bool fine = cascade_render_any_near(seed, cx, cz);
    float row[QUADS + 1] = { 0 };
    for (int j = 0; j <= QUADS && !fine; ++j) {
        float left = 0.0f;
        for (int i = 0; i <= QUADS && !fine; ++i) {
            float h = world_render_height(seed, (float)(cx * WORLD_CHUNK_METRES + i * SPAN), (float)(cz * WORLD_CHUNK_METRES + j * SPAN));
            fine = (i > 0 && fabsf(h - left) > TERRAIN_FINE_SLOPE * SPAN) || (j > 0 && fabsf(h - row[i]) > TERRAIN_FINE_SLOPE * SPAN);
            left = row[i] = h;
        }
    }
    *e = (Entry){ seed, cx, cz, fine ? 1 : TERRAIN_STEP_M };
    return e->step;
}

float world_render_ground(u64 world_seed, float x, float z, Vector3 *normal)
{
    i32 cx = (i32)floorf(x / (float)WORLD_CHUNK_METRES), cz = (i32)floorf(z / (float)WORLD_CHUNK_METRES);
    int metres = terrain_step(world_seed, cx, cz);
    float step = (float)metres;
    float x0 = floorf(x / step) * step, z0 = floorf(z / step) * step;
    i32 ix = (i32)x0, iz = (i32)z0;
    float u = (x - x0) / step, v = (z - z0) / step;
    float h00 = metre_height(world_seed, ix, iz),          h10 = metre_height(world_seed, ix + metres, iz);
    float h01 = metre_height(world_seed, ix, iz + metres), h11 = metre_height(world_seed, ix + metres, iz + metres);
    /* the same split as build_terrain_cpu: (00, 01, 10) and (10, 01, 11) */
    float h, dhdx, dhdz;
    if (u + v <= 1.0f) { dhdx = h10 - h00; dhdz = h01 - h00; h = h00 + dhdx * u + dhdz * v; }
    else               { dhdx = h11 - h01; dhdz = h11 - h10; h = h11 - dhdx * (1.0f - u) - dhdz * (1.0f - v); }
    if (normal) *normal = Vector3Normalize((Vector3){ -dhdx / step, 1.0f, -dhdz / step });
    return h;
}

float world_render_block_top(u64 world_seed, float x, float z)
{
    if (BANKS_REACH > 0.0f) return ground_bank_top(world_seed, x, z);
    return fx_f(world_block_top(world_seed, (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE)));
}

bool world_render_floor(u64 world_seed, float x, float y, float z, float *top)
{
    const fx fx_x = (fx)lroundf(x * FX_ONE), fx_z = (fx)lroundf(z * FX_ONE);
    const fx floor = plots_floor(world_seed, fx_x, (fx)lroundf(y * FX_ONE), fx_z);
    if (floor <= world_block_top(world_seed, fx_x, fx_z)) return false;
    *top = fx_f(floor);
    return true;
}

#define STEP_REACH 0.6f    /* metres up or down that still are a step for one foot */

float world_render_tread(u64 world_seed, float x, float y, float z)
{
    const Vec3fx knee = { (fx)lroundf(x * FX_ONE), (fx)lroundf((y + STEP_REACH) * FX_ONE), (fx)lroundf(z * FX_ONE) };
    if (plots_solid(world_seed, knee)) return y;   /* the toes are in a wall */
    float top;
    if (!world_render_floor(world_seed, x, y + STEP_REACH, z, &top)) top = world_render_block_top(world_seed, x, z);
    return top < y - STEP_REACH ? y : top;
}

float world_render_ride(u64 world_seed, float x, float y, float z, Vector3 *normal)
{
    const float block = fx_f(WORLD_BLOCK);
    float here;
    if (!world_render_floor(world_seed, x, y + block, z, &here)) return world_render_ground(world_seed, x, z, normal);
    if (normal) *normal = (Vector3){ 0, 1, 0 };
    /* a metre square, the blocks at its rim by the share that lies in it */
    const float bx = x / block, bz = z / block, cx = floorf(bx), cz = floorf(bz);
    float sum = 0.0f;
    for (int j = -2; j <= 2; ++j) {
        const float wz = j == -2 ? 1.0f - (bz - cz) : j == 2 ? bz - cz : 1.0f;
        for (int i = -2; i <= 2; ++i) {
            const float wx = i == -2 ? 1.0f - (bx - cx) : i == 2 ? bx - cx : 1.0f;
            float top;
            if (!world_render_floor(world_seed, (cx + (float)i + 0.5f) * block, here + STEP_REACH, (cz + (float)j + 0.5f) * block, &top)
                || fabsf(top - here) > STEP_REACH) top = here;
            sum += top * wx * wz;
        }
    }
    return sum / 16.0f;
}

float world_render_stand(u64 world_seed, float x, float z)
{
    return voxel_look() ? world_render_block_top(world_seed, x, z) : world_render_height(world_seed, x, z);
}

Shader world_render_fog_shader(const WorldRenderer *wr) { return wr->fog; }
Texture2D world_render_grit_tex(const WorldRenderer *wr) { return wr->tex_grit; }
JobPool  *world_render_jobs(const WorldRenderer *wr) { return wr->jobs; }
const Culler *world_render_culler(const WorldRenderer *wr) { return wr->culler; }

void world_render_set_detail(WorldRenderer *wr, float scale, float strength)
{
    SetShaderValue(wr->fog, wr->loc_detail_scale, &scale, SHADER_UNIFORM_FLOAT);
    SetShaderValue(wr->fog, wr->loc_detail_strength, &strength, SHADER_UNIFORM_FLOAT);
}

void world_render_add_ripple(WorldRenderer *wr, Vector3 pos, float strength)
{
    if (!wr) return;
    int i = wr->ripple_cursor;
    wr->ripple_cursor = (wr->ripple_cursor + 1) % MAX_WATER_RIPPLES;
    wr->ripples[i * 4 + 0] = pos.x;
    wr->ripples[i * 4 + 1] = pos.z;
    wr->ripples[i * 4 + 2] = (float)GetTime();
    wr->ripples[i * 4 + 3] = Clamp(strength, 0.1f, 1.5f);
}

static Texture2D load_pixel_tex(const char *name)
{
    const char *path = TextFormat("%sassets/textures/%s.png", GetApplicationDirectory(), name);
    if (!FileExists(path)) {
        TraceLog(LOG_WARNING, "missing texture %s", path);
        return (Texture2D){ 0 };
    }
    Texture2D t = LoadTexture(path);
    SetTextureFilter(t, TEXTURE_FILTER_POINT);
    SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
    return t;
}

static void set_block_size(WorldRenderer *wr, float size) { SetShaderValue(wr->fog, wr->loc_voxel, &size, SHADER_UNIFORM_FLOAT); }

/* How each kind of plant gives in the wind (wind.h); the rest stands still. */
static const Vector3 PROP_BEND[PROP_COUNT] = {
    [PROP_TREE_OAK_A]     = { 0.0045f, 0.18f, 2.6f }, [PROP_TREE_OAK_B]     = { 0.0045f, 0.18f, 2.6f },
    [PROP_TREE_BEECH_A]   = { 0.0054f, 0.19f, 2.2f }, [PROP_TREE_BEECH_B]   = { 0.0054f, 0.19f, 2.2f },
    [PROP_TREE_FIR_A]     = { 0.0048f, 0.14f, 1.8f }, [PROP_TREE_FIR_B]     = { 0.0048f, 0.14f, 1.8f },
    [PROP_TREE_FIR_YOUNG] = { 0.0165f, 0.09f, 1.0f },
    [PROP_TREE_DEAD_A]    = { 0.0018f, 0.07f, 2.0f }, [PROP_TREE_DEAD_B]    = { 0.0018f, 0.07f, 2.0f },
    [PROP_TREE_SPOOKY_A]  = { 0.0021f, 0.09f, 2.2f }, [PROP_TREE_SPOOKY_B]  = { 0.0021f, 0.09f, 2.2f },
    [PROP_TREE_SPOOKY_C]  = { 0.0021f, 0.09f, 2.2f }, [PROP_TREE_SPOOKY_EYES] = { 0.0021f, 0.09f, 2.2f },
    [PROP_TREE_ANCIENT]   = { 0.0012f, 0.19f, 4.5f }, [PROP_TREE_ANCIENT_DARK] = { 0.0012f, 0.15f, 4.5f },
    [PROP_BUSH_A]    = { 0.045f, 0.07f, 0.7f }, [PROP_BUSH_B]    = { 0.045f, 0.07f, 0.7f }, [PROP_BRAMBLE] = { 0.045f, 0.04f, 0.9f },
    [PROP_FERN_A]    = { 0.080f, 0.04f, 0.6f }, [PROP_FERN_B]    = { 0.080f, 0.04f, 0.6f },
    [PROP_GRASS_A]   = { 0.220f, 0.02f, 0.4f }, [PROP_GRASS_B]   = { 0.220f, 0.02f, 0.4f },
    [PROP_FLOWERS_A] = { 0.220f, 0.02f, 0.4f }, [PROP_FLOWERS_B] = { 0.220f, 0.02f, 0.4f },
};

static void set_bend(WorldRenderer *wr, Vector3 bend)
{
    if (memcmp(&bend, &wr->bend, sizeof bend) == 0) return;
    wr->bend = bend;
    SetShaderValue(wr->fog, wr->loc_bend, &bend, SHADER_UNIFORM_VEC3);
}

static void use_fog_shader(WorldRenderer *wr, Model *m, Texture2D tex)
{
    for (int i = 0; i < m->materialCount; ++i) {
        m->materials[i].shader = wr->fog;
        if (tex.id > 0) m->materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = tex;
    }
}

/* ground, far land, plants, water, cascades: all that the sky lights */
static void find_daylight(WorldRenderer *wr)
{
    const Shader lit[DAYLIT_SHADERS] = { wr->fog, wr->water, wr->falls, decor_shader(wr->decor), wr->far ? far_render_shader(wr->far) : wr->fog };
    for (int i = 0; i < DAYLIT_SHADERS; ++i) {
        wr->daylit[i] = lit[i];
        wr->loc_fog_color[i] = GetShaderLocation(lit[i], "fogColor");
        wr->loc_sky_light[i] = GetShaderLocation(lit[i], "skyLight");
    }
    wr->loc_body  = GetShaderLocation(wr->water, "bodyDir");
    wr->loc_glint = GetShaderLocation(wr->water, "glint");
}

void world_render_set_daylight(WorldRenderer *wr, const Daylight *d)
{
    const float fog[3] = { d->fog.r / 255.0f, d->fog.g / 255.0f, d->fog.b / 255.0f };
    for (int i = 0; i < DAYLIT_SHADERS; ++i) {
        SetShaderValue(wr->daylit[i], wr->loc_fog_color[i], fog, SHADER_UNIFORM_VEC3);
        SetShaderValue(wr->daylit[i], wr->loc_sky_light[i], &d->light, SHADER_UNIFORM_VEC3);
    }
    SetShaderValue(wr->water, wr->loc_body, &d->body, SHADER_UNIFORM_VEC3);
    SetShaderValue(wr->water, wr->loc_glint, &d->night, SHADER_UNIFORM_FLOAT);   /* the sun never comes through */
    wr->fog_color = d->fog;
    decor_set_night(wr->decor, d->night);
}

void world_render_set_own_light(Shader fog, float share)
{
    SetShaderValue(fog, GetShaderLocation(fog, "ownLight"), &share, SHADER_UNIFORM_FLOAT);
}

WorldRenderer *world_render_create(int worker_threads)
{
    WorldRenderer *wr = calloc(1, sizeof *wr);
    if (!wr) return NULL;

    wr->fog = shader_load(FOG_VS, FOG_FS);
    wr->fog.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocation(wr->fog, "matModel");
    wr->loc_view_pos = GetShaderLocation(wr->fog, "viewPos");
    wr->loc_time     = GetShaderLocation(wr->fog, "time");
    wr->loc_bend     = GetShaderLocation(wr->fog, "bend");
    float start = WORLD_RENDER_FOG_START, end = WORLD_RENDER_FOG_END;
    SetShaderValue(wr->fog, GetShaderLocation(wr->fog, "fogStart"), &start, SHADER_UNIFORM_FLOAT);
    SetShaderValue(wr->fog, GetShaderLocation(wr->fog, "fogEnd"), &end, SHADER_UNIFORM_FLOAT);
    wr->falls = cascade_render_shader();
    wr->water = shader_load(WATER_VS, WATER_FS);
    wr->loc_water_view = GetShaderLocation(wr->water, "viewPos");
    wr->loc_water_time = GetShaderLocation(wr->water, "time");
    wr->loc_water_ripples = GetShaderLocation(wr->water, "ripples[0]");
    wr->loc_water_res     = GetShaderLocation(wr->water, "resolution");
    wr->water.locs[SHADER_LOC_MAP_METALNESS] = GetShaderLocation(wr->water, "gritTex");
    wr->loc_water_has_refract = GetShaderLocation(wr->water, "hasRefract");
    wr->loc_water_has_grit    = GetShaderLocation(wr->water, "hasGrit");
    wr->loc_water_has_reflect = GetShaderLocation(wr->water, "hasReflect");
    wr->water.locs[SHADER_LOC_MAP_NORMAL] = GetShaderLocation(wr->water, "reflectTex");
    float mirror_y = fx_f(WORLD_WATER_LEVEL);
    SetShaderValue(wr->water, GetShaderLocation(wr->water, "mirrorY"), &mirror_y, SHADER_UNIFORM_FLOAT);
    SetShaderValue(wr->water, GetShaderLocation(wr->water, "fogStart"), &start, SHADER_UNIFORM_FLOAT);
    SetShaderValue(wr->water, GetShaderLocation(wr->water, "fogEnd"), &end, SHADER_UNIFORM_FLOAT);
    wr->loc_lantern_pos      = GetShaderLocation(wr->fog, "lanternPos");
    wr->loc_lantern_strength = GetShaderLocation(wr->fog, "lanternStrength");
    wr->loc_lantern_color    = GetShaderLocation(wr->fog, "lanternColor");
    wr->loc_detail_scale     = GetShaderLocation(wr->fog, "detailScale");
    wr->loc_detail_strength  = GetShaderLocation(wr->fog, "detailStrength");
    wr->loc_voxel            = GetShaderLocation(wr->fog, "voxelSize");
    wr->tex_terrain = load_pixel_tex("terrain");
    wr->tex_stone   = load_pixel_tex("stone");
    wr->tex_grit    = load_pixel_tex("grit");
    world_render_set_detail(wr, 0.28f, wr->tex_terrain.id > 0 ? 0.80f : 0.0f);
    wr->culler  = culler_create();
    if (!wr->culler) { world_render_destroy(wr); return NULL; }
    wr->jobs    = jobs_create(worker_threads);   /* NULL: everything is built inline, just slower */
    wr->sites   = site_render_create(wr->fog, wr->tex_stone, wr->tex_terrain, wr->jobs);
    wr->dungeon = dungeon_render_create(wr->fog, wr->tex_stone, wr->tex_terrain);
    if (!wr->sites || !wr->dungeon) { world_render_destroy(wr); return NULL; }

    for (int k = 0; k < PROP_COUNT; ++k) {
        /* the build copies assets/ next to the executable */
        const char *path = TextFormat("%sassets/forest/%s.glb", GetApplicationDirectory(), prop_def((PropKind)k)->model);
        if (!FileExists(path)) {
            TraceLog(LOG_WARNING, "missing model %s, drawing a placeholder", path);
            continue;
        }
        wr->props[k] = LoadModel(path);
        wr->prop_loaded[k] = wr->props[k].meshCount > 0;
        if (wr->prop_loaded[k]) {
            use_fog_shader(wr, &wr->props[k], wr->tex_grit);
            BoundingBox b = GetModelBoundingBox(wr->props[k]);
            wr->prop_reach[k] = fmaxf(fmaxf(fabsf(b.min.x), fabsf(b.max.x)), fmaxf(fabsf(b.min.z), fabsf(b.max.z)));
            wr->prop_low[k] = b.min.y;
            wr->prop_top[k] = b.max.y;
        }
    }
    memcpy(wr->undergrowth, wr->facets, sizeof wr->undergrowth);
    wr->decor = decor_create(WORLD_RENDER_FOG_START, WORLD_RENDER_FOG_END, wr->undergrowth, wr->prop_loaded, wr->jobs);
    if (!wr->decor) { world_render_destroy(wr); return NULL; }
    wr->far = far_render_create(wr->props, wr->prop_loaded, FOG_FS, wr->tex_terrain, wr->jobs);
    memcpy(wr->facets, wr->props, sizeof wr->facets);
    wr->scars = scar_render_create(wr->jobs);
    if (!wr->scars) { world_render_destroy(wr); return NULL; }
    scar_render_add_shader(wr->scars, wr->fog);
    scar_render_add_shader(wr->scars, decor_shader(wr->decor));
    find_daylight(wr);
    world_render_set_lantern(wr, (Vector3){ 0, 0, 0 }, 0.0f);
    const Daylight timeless = daylight_timeless();
    world_render_set_daylight(wr, &timeless);
    const Shader lit[] = { wr->fog, decor_shader(wr->decor) };
    for (int i = 0; i < 2; ++i) {
        wr->loc_fx_at[i]    = GetShaderLocation(lit[i], "fxLightAt");
        wr->loc_fx_color[i] = GetShaderLocation(lit[i], "fxLightColor");
        wr->loc_fx_count[i] = GetShaderLocation(lit[i], "fxLightCount");
    }
    if (wr->far) scar_render_add_shader(wr->scars, far_render_shader(wr->far));
    return wr;
}

static void forget_banks(ChunkSlot *s)
{
    static_mesh_free(s->banks);
    s->banks = NULL;
    s->banks_asked = false;
}

static void free_mesh_cpu(Mesh *m)
{
    free(m->vertices);
    free(m->normals);
    free(m->texcoords);
    free(m->colors);
    memset(m, 0, sizeof *m);
}

static void free_chunk_data(ChunkData *d)
{
    if (!d) return;
    static_mesh_discard(d->terrain);
    if (d->has_water) free_mesh_cpu(&d->water_mesh);
    if (d->has_falls) free_mesh_cpu(&d->falls_mesh);
    if (d->has_falls_rock) free_mesh_cpu(&d->falls_rock_mesh);
    free(d);
}

void world_render_destroy(WorldRenderer *wr)
{
    if (!wr) return;
    /* first: finishes the jobs still out, whose done callbacks need wr and decor */
    jobs_destroy(wr->jobs);
    wr->jobs = NULL;
    far_render_destroy(wr->far);
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        if (wr->slots[i].used) {
            static_mesh_free(wr->slots[i].terrain);
            forget_banks(&wr->slots[i]);
            if (wr->slots[i].has_water) UnloadModel(wr->slots[i].water);
            if (wr->slots[i].has_falls) UnloadModel(wr->slots[i].falls);
            if (wr->slots[i].has_falls_rock) UnloadModel(wr->slots[i].falls_rock);
        }
    }
    for (int k = 0; k < PROP_COUNT; ++k) {
        if (!wr->prop_loaded[k]) continue;
        UnloadModel(wr->facets[k]);
        if (wr->blocks_made) {
            UnloadModel(wr->blocks[k]);
            if (decor_uses((PropKind)k)) UnloadModel(wr->mid_blocks[k]);
            static_mesh_free(wr->near_blocks[k]);
            static_mesh_free(wr->big_blocks[k]);
        }
    }
    free(wr->cuts);
    fine_props_destroy(wr->fine_props);
    culler_destroy(wr->culler);
    decor_destroy(wr->decor);
    scar_render_destroy(wr->scars);
    site_render_destroy(wr->sites);
    dungeon_render_destroy(wr->dungeon);
    if (wr->tex_terrain.id > 0) UnloadTexture(wr->tex_terrain);
    if (wr->tex_stone.id > 0)   UnloadTexture(wr->tex_stone);
    if (wr->tex_grit.id > 0)    UnloadTexture(wr->tex_grit);
    if (wr->reflect.id > 0) UnloadRenderTexture(wr->reflect);
    UnloadShader(wr->water);
    UnloadShader(wr->falls);
    UnloadShader(wr->fog);
    free(wr);
}

void world_render_set_lantern(WorldRenderer *wr, Vector3 pos, float strength)
{
    world_render_set_light(wr, pos, (Vector3){ 0.85f, 1.0f, 0.85f }, strength);
}

void world_render_set_light(WorldRenderer *wr, Vector3 pos, Vector3 color, float strength)
{
    float p[3] = { pos.x, pos.y, pos.z }, c[3] = { color.x, color.y, color.z };
    SetShaderValue(wr->fog, wr->loc_lantern_color, c, SHADER_UNIFORM_VEC3);
    SetShaderValue(wr->fog, wr->loc_lantern_pos, p, SHADER_UNIFORM_VEC3);
    SetShaderValue(wr->fog, wr->loc_lantern_strength, &strength, SHADER_UNIFORM_FLOAT);
    decor_set_light(wr->decor, pos, Vector3Scale(color, strength));
}

void world_render_set_fx_lights(WorldRenderer *wr, const FxLights *l)
{
    const float count = (float)l->count;
    const Shader lit[] = { wr->fog, decor_shader(wr->decor) };
    for (int i = 0; i < 2; ++i) {
        SetShaderValue(lit[i], wr->loc_fx_count[i], &count, SHADER_UNIFORM_FLOAT);
        if (l->count == 0) continue;
        SetShaderValueV(lit[i], wr->loc_fx_at[i], l->at, SHADER_UNIFORM_VEC4, l->count);
        SetShaderValueV(lit[i], wr->loc_fx_color[i], l->color, SHADER_UNIFORM_VEC3, l->count);
    }
}

/* ---------------------------------------------------------------- terrain */

/* Forest floor: moss and earth drifting into each other over tens of metres,
 * with a little per-triangle variation for the low-poly look. Render only,
 * so plain float math is fine here. */
static Color terrain_color(u64 seed, float x, float z, Vector3 normal, const Cascade *falls, u32 fall_count);

Color world_render_ground_color(u64 seed, float x, float z, Vector3 normal)
{
    return terrain_color(seed, x, z, normal, NULL, 0);
}

float world_render_fog_amount(float d)
{
    float mist = 1.0f - expf(-fmaxf(d - WORLD_RENDER_FOG_START, 0.0f) / WORLD_RENDER_MIST_DEPTH);
    float t = Clamp((d - 0.55f * WORLD_RENDER_FOG_END) / (0.45f * WORLD_RENDER_FOG_END), 0.0f, 1.0f);
    return fminf(0.86f * mist + 0.14f * t * t * (3.0f - 2.0f * t), 1.0f);
}

/* Up the mountains the woods' floor gives way to thin grass, then bare
 * scree, and old snow lies where the tops are flat enough to hold it. */
static Color mountain_color(u64 seed, float x, float z, Vector3 normal, u32 h, Color c)
{
    float y = world_render_height(seed, x, z);
    if (y < 34.0f) return c;
    static const Color HEATH = { 58, 60, 44, 255 }, SCREE = { 70, 70, 74, 255 }, SNOW = { 158, 168, 186, 255 };
    float ragged = 7.0f * sinf(x * 0.053f + 1.1f * sinf(z * 0.037f)) + 3.0f * sinf(z * 0.13f) + 2.0f * ((float)((h >> 6) & 0xFF) / 255.0f);
    float lie = Clamp((normal.y - 0.60f) / 0.16f, 0.0f, 1.0f);   /* only cliffs stay bare rock */
    c = ColorLerp(c, HEATH, Clamp((y + ragged - 44.0f) / 30.0f, 0.0f, 1.0f) * 0.55f * lie);
    c = ColorLerp(c, SCREE, Clamp((y + ragged - 78.0f) / 30.0f, 0.0f, 1.0f) * 0.8f * lie);
    return ColorLerp(c, SNOW, Clamp((y + ragged - 122.0f) / 22.0f, 0.0f, 1.0f) * 0.9f * lie);
}

/* Mountains are read by their ribs and gullies, and from far away only light
 * can show them: the moon rakes across the slopes, and hollows lie dark. */
static float relief_shade(u64 seed, float x, float z, Vector3 normal)
{
    float y = world_render_height(seed, x, z);
    float high = Clamp((y - 6.0f) / 24.0f, 0.0f, 1.0f);
    if (high <= 0.0f) return 1.0f;
    const float reach = 8.0f;
    float around = 0.25f * (world_render_height(seed, x + reach, z) + world_render_height(seed, x - reach, z) +
                            world_render_height(seed, x, z + reach) + world_render_height(seed, x, z - reach));
    float hollow = Clamp((around - y) / 2.6f, -1.0f, 1.0f);
    float moon = Vector3DotProduct(normal, Vector3Normalize((Vector3){ -0.45f, 0.42f, 0.85f }));
    float lit = 0.80f + 1.40f * fmaxf(moon, 0.0f);
    return Lerp(1.0f, lit * (1.0f - 0.38f * hollow), high);
}

static Color terrain_color(u64 seed, float x, float z, Vector3 normal, const Cascade *falls, u32 fall_count)
{
    static const Color MOSS  = { 46, 56, 34, 255 };
    static const Color EARTH = { 58, 48, 37, 255 };
    static const Color LEAF  = { 66, 52, 33, 255 };
    float off = (float)(seed % 1000u);
    float n1 = 0.5f + 0.5f * sinf(x * 0.071f + off + 1.7f * sinf(z * 0.053f));
    float n2 = 0.5f + 0.5f * sinf(z * 0.097f - off + 1.3f * sinf(x * 0.083f));
    Color c = ColorLerp(ColorLerp(MOSS, EARTH, n1), LEAF, n2 * 0.45f);

    /* The same broad biomes that change collision and cover also change the
     * floor palette, so open moors and close thickets read at a glance. */
    switch (world_biome(seed, (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE))) {
    case WORLD_BIOME_MOOR:    c = ColorLerp(c, (Color){ 78, 72, 60, 255 }, 0.48f); break;
    case WORLD_BIOME_GROVE:   c = ColorLerp(c, (Color){ 58, 78, 40, 255 }, 0.38f); break;
    case WORLD_BIOME_THICKET: c = ColorLerp(c, (Color){ 27, 43, 30, 255 }, 0.48f); break;
    default: break;
    }

    u32 h = ((u32)(i32)floorf(x * 2.0f) * 73856093u) ^ ((u32)(i32)floorf(z * 2.0f) * 19349663u);
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    float jitter = 0.94f + 0.12f * (float)(h & 0xFF) / 255.0f;

    /* Friendly groves: sunlit grass and clover. The black woods: needle
     * litter and black humus where no light gets down. */
    float gloom = fx_f(world_gloom(seed, (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE)));
    if (gloom < 0.35f) {
        static const Color MEADOW = { 74, 88, 42, 255 }, CLOVER = { 62, 84, 44, 255 };
        Color warm = ColorLerp(MEADOW, CLOVER, n2);
        c = ColorLerp(c, warm, (0.35f - gloom) / 0.35f * 0.62f);
    } else if (gloom > 0.55f) {
        static const Color HUMUS = { 24, 24, 22, 255 }, LITTER = { 38, 30, 26, 255 };
        Color dark = ColorLerp(HUMUS, LITTER, n1);
        c = ColorLerp(c, dark, (gloom - 0.55f) / 0.45f * 0.7f);
    }

    /* corrupted land: the moss dies into the corruption's colour */
    CorruptionSample cs = world_corruption(seed, (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE));
    if (cs.kind != CORRUPTION_NONE) {
        float k = fx_f(cs.strength);
        c = ColorLerp(c, corruption_color((Corruption)cs.kind, false), 0.7f * k);
    }

    /* riverbanks & gravel bed: wet cold slate mud, shingle and Vosges sandstone */
    fx fx_x = (fx)lroundf(x * FX_ONE), fx_z = (fx)lroundf(z * FX_ONE);
    float river = fx_f(world_river_distance(seed, fx_x, fx_z));
    float rhalf = fx_f(WORLD_RIVER_HALF_WIDTH);
    float rbank = fx_f(WORLD_BANK_WIDTH);
    if (river < rhalf + rbank) {
        static const Color BED     = { 42, 46, 48, 255 };
        static const Color SHINGLE = { 84, 78, 74, 255 };
        static const Color SANDST  = { 104, 88, 78, 255 };  /* muted Vosges sandstone */
        Color bank = ColorLerp(SHINGLE, SANDST, (float)((h >> 12) & 0xFF) / 255.0f * 0.55f);
        if (river < rhalf) {
            float wet = Clamp((rhalf - river) / 2.2f, 0.0f, 1.0f);
            c = ColorLerp(bank, BED, wet * 0.85f);
        } else {
            float t = Clamp((rhalf + rbank - river) / rbank, 0.0f, 1.0f);
            c = ColorLerp(c, bank, t * 0.82f);
        }
    }

    /* brooks: a bed of wet stones and gravel, dark mud and moss on the banks */
    BrookSample brook = world_brook(seed, fx_x, fx_z);
    if (brook.strength > FX_RATIO(5, 100) && brook.dist < WORLD_BROOK_OUTER + FX_ONE) {
        float bd = fx_f(brook.dist), k = fx_f(brook.strength);
        static const Color PEBBLES = { 70, 68, 64, 255 }, WET = { 36, 38, 36, 255 }, MUD = { 40, 36, 28, 255 }, BANK_MOSS = { 40, 58, 30, 255 };
        if (bd < fx_f(WORLD_BROOK_HALF_WIDTH) + 0.25f) {
            Color bed = ColorLerp(WET, PEBBLES, (float)((h >> 12) & 0xFF) / 255.0f * 0.7f);
            c = ColorLerp(c, bed, k);
        } else {
            float t = 1.0f - (bd - fx_f(WORLD_BROOK_HALF_WIDTH) - 0.25f) / (fx_f(WORLD_BROOK_OUTER) + 1.0f - fx_f(WORLD_BROOK_HALF_WIDTH) - 0.25f);
            Color bank = ColorLerp(MUD, BANK_MOSS, Clamp(t * 1.6f - 0.3f, 0.0f, 1.0f) * 0.0f + (float)((h >> 9) & 0xFF) / 255.0f * 0.6f);
            c = ColorLerp(c, bank, Clamp(t, 0.0f, 1.0f) * 0.75f * k);
        }
    }

    /* roads: trodden earth and gravel, fraying into the moss at the edges */
    float road = fx_f(world_road_distance(seed, (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE)));
    float half = fx_f(ROAD_HALF_WIDTH);
    if (road < half + 0.8f) {
        static const Color DIRT = { 74, 62, 48, 255 }, GRAVEL = { 88, 82, 72, 255 };
        Color track = ColorLerp(DIRT, GRAVEL, (float)((h >> 8) & 0xFF) / 255.0f * 0.6f);
        c = ColorLerp(c, track, Clamp((half + 0.8f - road) / 1.6f, 0.0f, 1.0f));
    }

    /* terrace risers and steep banks: bare grey stone, moss on its shoulders */
    if (normal.y < 0.80f) {
        static const Color STONE = { 66, 66, 70, 255 }, MOSSY = { 52, 62, 38, 255 };
        Color rock = ColorLerp(STONE, MOSSY, Clamp((normal.y - 0.56f) / 0.24f, 0.0f, 1.0f) * 0.6f);
        rock = ColorLerp(rock, (Color){ 96, 80, 70, 255 }, (float)((h >> 16) & 0xFF) / 255.0f * 0.35f);
        /* the beds it was laid down in, tilted a little: pale, red and dark. They
         * fade into each other, for a triangle has one colour and sharp seams
         * would come out as a chequerboard. */
        float layer = world_render_height(seed, x, z) + 2.5f * sinf(x * 0.031f) + 2.5f * sinf(z * 0.027f);
        float beds = 1.0f - 0.8f * Clamp((layer - 8.0f) / 22.0f, 0.0f, 1.0f);   /* up high the granite is one mass */
        float pale = sinf(layer * 0.62f) + 0.6f * sinf(layer * 0.27f + 1.3f), red = sinf(layer * 0.19f + 0.8f);
        rock = ColorLerp(rock, (Color){ 108, 80, 66, 255 }, Clamp(red, 0.0f, 1.0f) * 0.45f * beds);
        rock = pale > 0.0f ? ColorLerp(rock, (Color){ 124, 118, 110, 255 }, Clamp(pale, 0.0f, 1.0f) * 0.45f * beds)
                           : ColorBrightness(rock, -0.3f * Clamp(-pale, 0.0f, 1.0f) * beds);
        c = ColorLerp(c, rock, Clamp((0.80f - normal.y) / 0.16f, 0.0f, 1.0f));
    }

    c = mountain_color(seed, x, z, normal, h, c);

    /* cascades: dark wet stone in the bed, deep moss up the walls */
    for (u32 i = 0; i < fall_count; ++i) {
        fx s_, t_;
        cascade_local(&falls[i], (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE), &s_, &t_);
        float s = fx_f(s_), t = fabsf(fx_f(t_)), hw = fx_f(falls[i].half_width), len = fx_f(falls[i].length);
        if (s < -1.5f || s > len + 4.0f || t > hw + fx_f(CASCADE_BANK) + 1.5f) continue;
        static const Color BED = { 34, 36, 34, 255 }, WALL_STONE = { 64, 64, 60, 255 }, WALL_MOSS = { 44, 62, 30, 255 };
        if (t < hw + 0.3f) c = ColorLerp(BED, (Color){ 58, 56, 52, 255 }, (float)((h >> 4) & 0xFF) / 255.0f * 0.5f);
        else {
            /* walls: bare wet stone where steep, cushions of moss where it levels off */
            Color wall = ColorLerp(WALL_STONE, WALL_MOSS, Clamp((normal.y - 0.7f) / 0.25f, 0.0f, 1.0f));
            wall = ColorLerp(wall, (Color){ 50, 46, 40, 255 }, (float)((h >> 20) & 0xFF) / 255.0f * 0.4f);
            c = ColorLerp(c, wall, Clamp((hw + fx_f(CASCADE_BANK) + 1.5f - t) / 2.0f, 0.0f, 1.0f));
        }
    }

    Vector3 sun = Vector3Normalize((Vector3){ 0.4f, 0.85f, 0.3f });
    float shade = (0.6f + 0.4f * fmaxf(Vector3DotProduct(normal, sun), 0.0f)) * jitter * relief_shade(seed, x, z, normal);
    return (Color){ (u8)fminf(c.r * shade, 255.0f), (u8)fminf(c.g * shade, 255.0f), (u8)fminf(c.b * shade, 255.0f), 255 };
}

static Mesh build_terrain_cpu(u64 seed, i32 cx, i32 cz, const float *heights, int step, int quads)
{
    const int verts_per_side = quads + 1;
    Cascade falls[CASCADE_MAX_NEAR];
    fx half = FX_INT(WORLD_CHUNK_METRES / 2);
    u32 fall_count = world_cascades_near(seed, FX_INT(cx * WORLD_CHUNK_METRES) + half, FX_INT(cz * WORLD_CHUNK_METRES) + half,
                                         FX_INT(24), falls, CASCADE_MAX_NEAR);
    float x0 = (float)(cx * WORLD_CHUNK_METRES), z0 = (float)(cz * WORLD_CHUNK_METRES);

    /* flat shaded: every triangle has its own three vertices (pure CPU, thread-safe) */
    Mesh mesh = { 0 };
    mesh.triangleCount = quads * quads * 2;
    mesh.vertexCount   = mesh.triangleCount * 3;
    mesh.vertices  = calloc((size_t)mesh.vertexCount * 3, sizeof(float));
    mesh.normals   = calloc((size_t)mesh.vertexCount * 3, sizeof(float));
    mesh.texcoords = calloc((size_t)mesh.vertexCount * 2, sizeof(float));
    mesh.colors    = calloc((size_t)mesh.vertexCount * 4, 1);

    int v = 0;
    for (int j = 0; j < quads; ++j) {
        for (int i = 0; i < quads; ++i) {
            Vector3 p00 = { x0 + (float)(i * step),       heights[j * verts_per_side + i],           z0 + (float)(j * step) };
            Vector3 p10 = { x0 + (float)((i + 1) * step), heights[j * verts_per_side + i + 1],       z0 + (float)(j * step) };
            Vector3 p01 = { x0 + (float)(i * step),       heights[(j + 1) * verts_per_side + i],     z0 + (float)((j + 1) * step) };
            Vector3 p11 = { x0 + (float)((i + 1) * step), heights[(j + 1) * verts_per_side + i + 1], z0 + (float)((j + 1) * step) };
            /* counter-clockwise seen from above, so the faces point up */
            Vector3 tris[2][3] = { { p00, p01, p10 }, { p10, p01, p11 } };
            for (int t = 0; t < 2; ++t) {
                Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(tris[t][1], tris[t][0]),
                                                                 Vector3Subtract(tris[t][2], tris[t][0])));
                Vector3 mid = Vector3Scale(Vector3Add(Vector3Add(tris[t][0], tris[t][1]), tris[t][2]), 1.0f / 3.0f);
                Color c = terrain_color(seed, mid.x, mid.z, n, falls, fall_count);
                for (int k = 0; k < 3; ++k, ++v) {
                    mesh.vertices[v * 3 + 0] = tris[t][k].x;
                    mesh.vertices[v * 3 + 1] = tris[t][k].y;
                    mesh.vertices[v * 3 + 2] = tris[t][k].z;
                    mesh.normals[v * 3 + 0] = n.x;
                    mesh.normals[v * 3 + 1] = n.y;
                    mesh.normals[v * 3 + 2] = n.z;
                    mesh.texcoords[v * 2 + 0] = 0.0f;
                    mesh.texcoords[v * 2 + 1] = 0.0f;
                    mesh.colors[v * 4 + 0] = c.r;
                    mesh.colors[v * 4 + 1] = c.g;
                    mesh.colors[v * 4 + 2] = c.b;
                    mesh.colors[v * 4 + 3] = 255;
                }
            }
        }
    }
    return mesh;
}

enum { GROUND_SIDE = WORLD_CHUNK_METRES + 3, GROUND_COLUMNS = WORLD_CHUNK_METRES * WORLD_BLOCKS_PER_METRE + 2 };

/* A chunk's ground on the metre grid, a point more on each side, and its columns. */
typedef struct GroundGrid {
    float x0, z0;
    float height[GROUND_SIDE * GROUND_SIDE];
    Color color[GROUND_SIDE * GROUND_SIDE];
    int   level[GROUND_COLUMNS * GROUND_COLUMNS];
    bool  wall[GROUND_COLUMNS * GROUND_COLUMNS];   /* something built stands on the column (read_walls) */
} GroundGrid;

static void read_ground(GroundGrid *g, u64 seed, i32 cx, i32 cz)
{
    enum { SIDE = GROUND_SIDE, COLUMNS = GROUND_COLUMNS };
    float *height = g->height;
    int *level = g->level;
    Color *color = g->color;
    float x0 = g->x0 = (float)(cx * WORLD_CHUNK_METRES), z0 = g->z0 = (float)(cz * WORLD_CHUNK_METRES);
    fx land_at[SIDE * SIDE];
    Cascade falls[CASCADE_MAX_NEAR];
    fx half = FX_INT(WORLD_CHUNK_METRES / 2);
    u32 fall_count = world_cascades_near(seed, FX_INT(cx * WORLD_CHUNK_METRES) + half, FX_INT(cz * WORLD_CHUNK_METRES) + half,
                                         FX_INT(24), falls, CASCADE_MAX_NEAR);
    for (int j = 0; j < SIDE; ++j)
        for (int i = 0; i < SIDE; ++i) {
            land_at[j * SIDE + i] = world_height(seed, FX_INT(cx * WORLD_CHUNK_METRES + i - 1), FX_INT(cz * WORLD_CHUNK_METRES + j - 1));
            height[j * SIDE + i] = fx_f(land_at[j * SIDE + i]);
        }
    /* the columns the simulation walks on, not merely alike */
    for (int j = 0; j < COLUMNS; ++j)
        for (int i = 0; i < COLUMNS; ++i) {
            int a = i + WORLD_BLOCKS_PER_METRE - 1, b = j + WORLD_BLOCKS_PER_METRE - 1;   /* columns from the first grid point on */
            const fx *h = &land_at[b / WORLD_BLOCKS_PER_METRE * SIDE + a / WORLD_BLOCKS_PER_METRE];
            level[j * COLUMNS + i] = world_block_level(h[0], h[1], h[SIDE], h[SIDE + 1], a % WORLD_BLOCKS_PER_METRE, b % WORLD_BLOCKS_PER_METRE);
        }
    for (int j = 0; j < SIDE; ++j)
        for (int i = 0; i < SIDE; ++i) {
            int w = i ? i - 1 : i, e = i < SIDE - 1 ? i + 1 : i, n = j ? j - 1 : j, s = j < SIDE - 1 ? j + 1 : j;
            Vector3 up = Vector3Normalize((Vector3){ (height[j * SIDE + w] - height[j * SIDE + e]) / (float)(e - w), 1.0f,
                                                     (height[n * SIDE + i] - height[s * SIDE + i]) / (float)(s - n) });
            color[j * SIDE + i] = terrain_color(seed, x0 + (float)(i - 1), z0 + (float)(j - 1), up, falls, fall_count);
        }
}

/* The same ground as blocks (voxel.h). */
static Mesh build_blocks_cpu(u64 seed, i32 cx, i32 cz, LandBlock *land)
{
    GroundGrid *g = malloc(sizeof *g);
    if (!g) return (Mesh){ 0 };
    read_ground(g, seed, cx, cz);
    land_block_read(land, g->height, GROUND_SIDE, 1, 1, 1, 0.5f * VOXEL_NEAR);
    Mesh mesh = voxel_ground_mesh(&(VoxelGround){ .x0 = g->x0, .z0 = g->z0, .cell = VOXEL_NEAR, .rise = VOXEL_NEAR,
        .quads = (int)(WORLD_CHUNK_METRES / VOXEL_NEAR), .step = 1.0f, .side = GROUND_SIDE, .height = g->height, .level = g->level, .color = g->color, .skirt = 2.0f });
    free(g);
    return mesh;
}

static void read_walls(GroundGrid *g, u64 seed, i32 cx, i32 cz)
{
    const i32 x0 = cx * WORLD_CHUNK_METRES * WORLD_BLOCKS_PER_METRE - 1, z0 = cz * WORLD_CHUNK_METRES * WORLD_BLOCKS_PER_METRE - 1;
    for (int j = 0; j < GROUND_COLUMNS; ++j)
        for (int i = 0; i < GROUND_COLUMNS; ++i)
            g->wall[j * GROUND_COLUMNS + i] = ground_bank_wall(seed, x0 + i, z0 + j, g->level[j * GROUND_COLUMNS + i]);
}

static Color ground_grid_color(const void *ctx, float x, float z)
{
    const GroundGrid *g = ctx;
    const float gx = x - g->x0 + 1.0f, gz = z - g->z0 + 1.0f;
    const int i = (int)gx, j = (int)gz;
    const Color *c = &g->color[j * GROUND_SIDE + i];
    return ColorLerp(ColorLerp(c[0], c[1], gx - (float)i), ColorLerp(c[GROUND_SIDE], c[GROUND_SIDE + 1], gx - (float)i), gz - (float)j);
}

/* One mesh of both (vertices, normals, texcoords, colours); frees both. */
static Mesh append_mesh_cpu(Mesh a, bool has_a, Mesh b, bool *has_out)
{
    if (!has_a) { *has_out = true; return b; }
    Mesh m = { 0 };
    m.vertexCount = a.vertexCount + b.vertexCount;
    m.triangleCount = a.triangleCount + b.triangleCount;
    m.vertices  = malloc((size_t)m.vertexCount * 3 * sizeof(float));
    m.normals   = malloc((size_t)m.vertexCount * 3 * sizeof(float));
    m.texcoords = malloc((size_t)m.vertexCount * 2 * sizeof(float));
    m.colors    = malloc((size_t)m.vertexCount * 4);
    memcpy(m.vertices, a.vertices, (size_t)a.vertexCount * 3 * sizeof(float));
    memcpy(m.vertices + a.vertexCount * 3, b.vertices, (size_t)b.vertexCount * 3 * sizeof(float));
    memcpy(m.normals, a.normals, (size_t)a.vertexCount * 3 * sizeof(float));
    memcpy(m.normals + a.vertexCount * 3, b.normals, (size_t)b.vertexCount * 3 * sizeof(float));
    memcpy(m.texcoords, a.texcoords, (size_t)a.vertexCount * 2 * sizeof(float));
    memcpy(m.texcoords + a.vertexCount * 2, b.texcoords, (size_t)b.vertexCount * 2 * sizeof(float));
    memcpy(m.colors, a.colors, (size_t)a.vertexCount * 4);
    memcpy(m.colors + a.vertexCount * 4, b.colors, (size_t)b.vertexCount * 4);
    free_mesh_cpu(&a);
    free_mesh_cpu(&b);
    *has_out = true;
    return m;
}

static float sample_chunk_height(const float *heights, int step, int quads, float x0, float z0, float x, float z)
{
    const int side = quads + 1;
    float gx = Clamp((x - x0) / (float)step, 0.0f, (float)quads - 0.0001f);
    float gz = Clamp((z - z0) / (float)step, 0.0f, (float)quads - 0.0001f);
    int i = (int)gx, j = (int)gz;
    float u = gx - (float)i, v = gz - (float)j;
    float h00 = heights[j * side + i], h10 = heights[j * side + i + 1];
    float h01 = heights[(j + 1) * side + i], h11 = heights[(j + 1) * side + i + 1];
    /* Match build_terrain's triangle split: (00, 01, 10) and (10, 01, 11). */
    if (u + v <= 1.0f) return h00 + (h10 - h00) * u + (h01 - h00) * v;
    return h11 + (h01 - h11) * (1.0f - u) + (h10 - h11) * (1.0f - v);
}

/* ------------------------------------------------------------------ water */

#define WATER_VOX 6   /* water blocks per metre, as the cascades' */

/* Which way and how fast the river at (x, z) runs. Render only. The world's
 * water lies level; the current is what moves on it, fastest mid-stream and
 * still at the banks. Standing water elsewhere does not move. */
static void river_flow(u64 seed, float x, float z, float *fx_out, float *fz_out, float *speed)
{
    RiverSample r = river_sample(seed, (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE));
    float u = Clamp(fx_f(r.distance) / (fx_f(WORLD_RIVER_HALF_WIDTH) + 1.5f), 0.0f, 1.0f);
    *fx_out = fx_f(r.flow_x);
    *fz_out = fx_f(r.flow_z);
    *speed = 1.0f - u * u;
}

static void water_vertex(Mesh *m, int v, float x, float y, float z, float depth, float fdx, float fdz, float speed)
{
    m->vertices[v * 3 + 0] = x;
    m->vertices[v * 3 + 1] = y;
    m->vertices[v * 3 + 2] = z;
    m->normals[v * 3 + 0] = 0.0f;
    m->normals[v * 3 + 1] = 1.0f;
    m->normals[v * 3 + 2] = 0.0f;
    m->texcoords[v * 2 + 0] = 0.0f;
    m->texcoords[v * 2 + 1] = 0.0f;
    m->colors[v * 4 + 0] = (u8)Clamp(depth * 140.0f, 0.0f, 255.0f);
    m->colors[v * 4 + 1] = (u8)Clamp(127.5f + fdx * 127.0f, 0.0f, 255.0f);
    m->colors[v * 4 + 2] = (u8)Clamp(127.5f + fdz * 127.0f, 0.0f, 255.0f);
    m->colors[v * 4 + 3] = (u8)Clamp(speed * 255.0f, 0.0f, 255.0f);
}

/* The water of a chunk as blocks: a block of surface wherever the ground at
 * its centre lies below the water, so the shore steps like the cascades'
 * stone. Each block knows its depth in whole blocks (the shader shades and
 * foams by it); runs of equal blocks along x share one quad. */
static Mesh build_water_cpu(u64 seed, i32 cx, i32 cz, const float *heights, int step, int quads, bool *has_water)
{
    const int side = quads + 1, n = WORLD_CHUNK_METRES * WATER_VOX;
    const float b = 1.0f / (float)WATER_VOX;
    float wy = fx_f(WORLD_WATER_LEVEL);
    float x0 = (float)(cx * WORLD_CHUNK_METRES), z0 = (float)(cz * WORLD_CHUNK_METRES);
    float lowest = 1e9f;
    for (int idx = 0; idx < side * side; ++idx) lowest = fminf(lowest, heights[idx]);
    *has_water = false;
    if (lowest >= wy) return (Mesh){ 0 };

    /* depth of each block in whole blocks, 0 = dry */
    u8 *level = malloc((size_t)n * n);
    if (!level) return (Mesh){ 0 };
    int runs = 0;
    for (int j = 0; j < n; ++j) {
        u8 prev = 0;
        for (int i = 0; i < n; ++i) {
            float x = x0 + ((float)i + 0.5f) * b, z = z0 + ((float)j + 0.5f) * b;
            float depth = wy - sample_chunk_height(heights, step, quads, x0, z0, x, z);
            u8 q = depth <= 0.0f ? 0 : (u8)PG_MIN(6, (int)ceilf(depth * (float)WATER_VOX));
            level[j * n + i] = q;
            if (q && q != prev) runs++;
            prev = q;
        }
    }
    if (runs == 0) { free(level); return (Mesh){ 0 }; }

    Mesh mesh = { 0 };
    mesh.triangleCount = runs * 2;
    mesh.vertexCount   = mesh.triangleCount * 3;
    mesh.vertices  = calloc((size_t)mesh.vertexCount * 3, sizeof(float));
    mesh.normals   = calloc((size_t)mesh.vertexCount * 3, sizeof(float));
    mesh.texcoords = calloc((size_t)mesh.vertexCount * 2, sizeof(float));
    mesh.colors    = calloc((size_t)mesh.vertexCount * 4, 1);

    int v = 0;
    for (int j = 0; j < n; ++j) {
        int i = 0;
        while (i < n) {
            u8 q = level[j * n + i];
            if (!q) { ++i; continue; }
            int e = i + 1;
            while (e < n && level[j * n + e] == q) ++e;
            float xa = x0 + (float)i * b, xb = x0 + (float)e * b;
            float za = z0 + (float)j * b, zb = za + b;
            float depth = (float)q / (float)WATER_VOX;
            float fa[3], fb[3];
            river_flow(seed, xa, za + 0.5f * b, &fa[0], &fa[1], &fa[2]);
            river_flow(seed, xb, za + 0.5f * b, &fb[0], &fb[1], &fb[2]);
            /* (a, za) (a, zb) (b, za) / (b, za) (a, zb) (b, zb): up-facing */
            water_vertex(&mesh, v++, xa, wy, za, depth, fa[0], fa[1], fa[2]);
            water_vertex(&mesh, v++, xa, wy, zb, depth, fa[0], fa[1], fa[2]);
            water_vertex(&mesh, v++, xb, wy, za, depth, fb[0], fb[1], fb[2]);
            water_vertex(&mesh, v++, xb, wy, za, depth, fb[0], fb[1], fb[2]);
            water_vertex(&mesh, v++, xa, wy, zb, depth, fa[0], fa[1], fa[2]);
            water_vertex(&mesh, v++, xb, wy, zb, depth, fb[0], fb[1], fb[2]);
            i = e;
        }
    }
    free(level);
    *has_water = true;
    return mesh;
}

static void reset_chunk_cache(WorldRenderer *wr, u64 seed)
{
    wr->seed_gen++;          /* chunks still being built for the old seed are dropped when they arrive */
    wr->building_count = 0;
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        if (!wr->slots[i].used) continue;
        static_mesh_free(wr->slots[i].terrain);
        forget_banks(&wr->slots[i]);
        if (wr->slots[i].has_water) UnloadModel(wr->slots[i].water);
        if (wr->slots[i].has_falls) UnloadModel(wr->slots[i].falls);
        if (wr->slots[i].has_falls_rock) UnloadModel(wr->slots[i].falls_rock);
        wr->slots[i].has_falls_rock = false;
        wr->slots[i].used = false;
        wr->slots[i].has_water = false;
        wr->slots[i].has_falls = false;
    }
    wr->land_version++;
    wr->seed = seed;
    wr->seed_init = true;
}

#define PROP_TOLERANCE 12    /* of 255: sides this alike are joined (voxel_merged_mesh) */
#define SWAY_LONGEST   0.6f  /* metres: longer sides of what bends in the wind would leave gaps */

static VoxelMerge prop_merge(PropKind kind, float size)
{
    const Vector3 bend = PROP_BEND[kind];
    VoxelMerge how = { .tolerance = PROP_TOLERANCE };
    if (bend.x > 0.0f) { how.longest = (int)fmaxf(SWAY_LONGEST / size, 2.0f); how.stem = 0.12f * bend.z; }
    return how;
}

static StaticPack *packed_blocks(const Model *facets, PropKind kind, float size)
{
    Mesh m = voxel_merged_mesh(facets, size, prop_merge(kind, size));
    fine_prop_tag(&m, kind, size);
    return static_mesh_pack(&m, (StaticGrid){ .cells = 1, .block = size, .vary = VOXEL_VARY });
}

/* 'baked': decor.c puts it into other meshes, by the hundred. */
static Mesh mesh_in_blocks(const Model *facets, PropKind kind, float size, bool baked)
{
    VoxelMerge how = prop_merge(kind, size);
    how.vary = VOXEL_VARY;
    Mesh m = baked ? voxel_merged_mesh(facets, size, how) : voxel_model_mesh(facets, size);
    fine_prop_tag(&m, kind, size);
    return m;
}

static Model model_of_blocks(WorldRenderer *wr, Mesh m)
{
    UploadMesh(&m, false);
    Model blocks = LoadModelFromMesh(m);
    use_fog_shader(wr, &blocks, wr->tex_grit);
    return blocks;
}

/* Ferns and bushes are baked by the hundred: coarser blocks than the same
 * things get alone near by, except where they are small. */
static float undergrowth_size(const Model *m)
{
    BoundingBox b = GetModelBoundingBox(*m);
    return fmaxf(fine_size(Vector3Distance(b.min, b.max) < 0.95f ? 0.036f : 0.054f), 0.036f);
}

/* One kind of prop on its way into blocks: the meshes are cut on a worker and
 * uploaded on the main thread. */
typedef struct PropCut {
    WorldRenderer *wr;
    PropKind       kind;
    Mesh           whole, undergrowth;
    StaticPack    *near_pack, *big_pack;
} PropCut;

static void prop_cut_run(void *data, int worker)
{
    (void)worker;
    PropCut *c = data;
    const Model *m = &c->wr->facets[c->kind];
    const float size = fine_size(voxel_model_size(m));
    c->whole     = mesh_in_blocks(m, c->kind, size, false);
    c->near_pack = packed_blocks(m, c->kind, size);
    c->big_pack  = packed_blocks(m, c->kind, size * 2.0f);
    if (decor_uses(c->kind)) c->undergrowth = mesh_in_blocks(m, c->kind, undergrowth_size(m), true);
}

static void prop_cut_done(void *data)
{
    PropCut *c = data;
    WorldRenderer *wr = c->wr;
    wr->blocks[c->kind]      = model_of_blocks(wr, c->whole);
    wr->near_blocks[c->kind] = static_mesh_upload(c->near_pack);
    wr->big_blocks[c->kind]  = static_mesh_upload(c->big_pack);
    wr->mid_blocks[c->kind]  = decor_uses(c->kind) ? model_of_blocks(wr, c->undergrowth) : wr->blocks[c->kind];
    if (--wr->cuts_left == 0) wr->blocks_made = true;
}

void world_render_prepare_voxels(WorldRenderer *wr)
{
    enum { PRIORITY = 0 };
    if (wr->blocks_made || wr->cuts) return;
    wr->cuts = calloc(PROP_COUNT, sizeof *wr->cuts);
    if (!wr->cuts) return;
    for (int k = 0; k < PROP_COUNT; ++k) wr->cuts_left += wr->prop_loaded[k];
    if (wr->cuts_left == 0) wr->blocks_made = true;
    for (int k = 0; k < PROP_COUNT; ++k) {
        if (!wr->prop_loaded[k]) continue;
        PropCut *c = &wr->cuts[k];
        *c = (PropCut){ .wr = wr, .kind = (PropKind)k };
        if (wr->jobs && jobs_submit(wr->jobs, PRIORITY, prop_cut_run, prop_cut_done, c)) continue;
        prop_cut_run(c, 0);
        prop_cut_done(c);
    }
}

void world_render_set_voxels(WorldRenderer *wr, bool on)
{
    if (wr->voxels == on) return;
    if (on) world_render_prepare_voxels(wr);
    if (wr->jobs) jobs_wait_idle(wr->jobs);   /* builds read the look and the models */
    if (on && wr->jobs && !wr->blocks_made) jobs_collect(wr->jobs, JOBS_CAPACITY);
    if (on && !wr->blocks_made) return;       /* out of memory */
    wr->voxels = on;
    voxel_look_set(on);
    if (on && !wr->fine_props) wr->fine_props = fine_props_create(wr->facets, wr->prop_loaded, prop_merge, wr->jobs);
    memcpy(wr->props, on ? wr->blocks : wr->facets, sizeof wr->props);
    memcpy(wr->undergrowth, on ? wr->mid_blocks : wr->facets, sizeof wr->undergrowth);
    if (wr->far) far_render_set_voxels(wr->far, on);
    decor_forget(wr->decor);
    site_render_new_look(wr->sites);
    if (wr->seed_init) reset_chunk_cache(wr, wr->seed);
}

static ChunkSlot *find_chunk(WorldRenderer *wr, i32 cx, i32 cz)
{
    for (int i = 0; i < CACHE_SLOTS; ++i)
        if (wr->slots[i].used && wr->slots[i].cx == cx && wr->slots[i].cz == cz)
            return &wr->slots[i];
    return NULL;
}

static bool chunk_behind(i32 cx, i32 cz, Camera3D cam)
{
    Vector3 look = Vector3Subtract(cam.target, cam.position);
    for (int k = 0; k < 4; ++k) {
        float x = (float)((cx + (k & 1)) * WORLD_CHUNK_METRES);
        float z = (float)((cz + (k >> 1)) * WORLD_CHUNK_METRES);
        if ((x - cam.position.x) * look.x + (z - cam.position.z) * look.z > 0.0f) return false;
    }
    return true;
}

/* Fills d from its seed and chunk. Pure CPU: reads only the seed and the
 * world.h functions (which keep no state), so any thread may run it. */
static void build_chunk_cpu(ChunkData *d)
{
    u64 seed = d->seed;
    i32 cx = d->cx, cz = d->cz;
    const int step = terrain_step(seed, cx, cz);
    const int quads = WORLD_CHUNK_METRES / step;
    const int side = quads + 1;
    float x0 = (float)(cx * WORLD_CHUNK_METRES), z0 = (float)(cz * WORLD_CHUNK_METRES);
    float heights[(TERRAIN_MAX_QUADS + 1) * (TERRAIN_MAX_QUADS + 1)];
    for (int j = 0; j < side; ++j)
        for (int i = 0; i < side; ++i)
            heights[j * side + i] = world_render_height(seed, x0 + (float)(i * step), z0 + (float)(j * step));
    Mesh terrain = d->voxels ? build_blocks_cpu(seed, cx, cz, &d->land) : build_terrain_cpu(seed, cx, cz, heights, step, quads);
    if (!d->voxels) land_block_read(&d->land, heights, side, 0, 0, step, 0.0f);
    d->terrain = static_mesh_pack(&terrain, (StaticGrid){ .x0 = x0, .z0 = z0, .size = 0.5f * (float)WORLD_CHUNK_METRES, .cells = 2 });
    d->water_mesh   = build_water_cpu(seed, cx, cz, heights, step, quads, &d->has_water);
    d->has_river    = d->has_water;
    if (d->has_river) d->river_box = GetMeshBoundingBox(d->water_mesh);
    Mesh brook = { 0 };
    bool has_brook = false;
    cascade_render_build(seed, cx, cz, &d->falls_mesh, &d->has_falls, &d->falls_rock_mesh, &d->has_falls_rock, &brook, &has_brook);
    if (has_brook) d->water_mesh = append_mesh_cpu(d->water_mesh, d->has_water, brook, &d->has_water);
    d->prop_count   = world_chunk_props(seed, cx, cz, d->props, WORLD_MAX_PROPS_PER_CHUNK);
    for (u32 i = 0; i < d->prop_count; ++i) {
        float x = fx_f(d->props[i].x), z = fx_f(d->props[i].z);
        d->prop_pos[i] = (Vector3){ x, sample_chunk_height(heights, step, quads, x0, z0, x, z), z };
        CorruptionSample cs = world_corruption(seed, d->props[i].x, d->props[i].z);
        Color sick = ColorLerp(WHITE, corruption_color((Corruption)cs.kind, true), 0.35f);
        d->prop_tint[i] = cs.kind == CORRUPTION_NONE ? WHITE : ColorLerp(WHITE, ColorTint(sick, (Color){ 170, 170, 170, 255 }), fx_f(cs.strength));
    }
}

static ChunkData *new_chunk_data(WorldRenderer *wr, u64 seed, i32 cx, i32 cz)
{
    ChunkData *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    *d = (ChunkData){ .wr = wr, .seed = seed, .gen = wr->seed_gen, .cx = cx, .cz = cz, .voxels = wr->voxels };
    return d;
}

static ChunkSlot *upload_chunk_data(WorldRenderer *wr, ChunkData *d)
{
    ChunkSlot *existing = find_chunk(wr, d->cx, d->cz);
    if (existing) { free_chunk_data(d); existing->last_frame = wr->frame; return existing; }

    ChunkSlot *oldest = &wr->slots[0];
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        ChunkSlot *s = &wr->slots[i];
        if (!s->used) { oldest = s; break; }
        if (s->last_frame < oldest->last_frame) oldest = s;
    }
    ChunkSlot *s = oldest;
    if (s->used) {
        static_mesh_free(s->terrain);
        forget_banks(s);
        if (s->has_water) UnloadModel(s->water);
        if (s->has_falls) UnloadModel(s->falls);
        if (s->has_falls_rock) UnloadModel(s->falls_rock);
    }
    wr->land_version++;
    s->land = d->land;
    s->terrain = static_mesh_upload(d->terrain);
    if (d->has_water) {
        s->water_box = GetMeshBoundingBox(d->water_mesh);
        UploadMesh(&d->water_mesh, false);
        s->water = LoadModelFromMesh(d->water_mesh);
        for (int i = 0; i < s->water.materialCount; ++i) s->water.materials[i].shader = wr->water;
    }
    if (d->has_falls) {
        s->falls_box = GetMeshBoundingBox(d->falls_mesh);
        UploadMesh(&d->falls_mesh, false);
        s->falls = LoadModelFromMesh(d->falls_mesh);
        for (int i = 0; i < s->falls.materialCount; ++i) s->falls.materials[i].shader = wr->falls;
    }
    if (d->has_falls_rock) {
        s->rock_box = GetMeshBoundingBox(d->falls_rock_mesh);
        UploadMesh(&d->falls_rock_mesh, false);
        s->falls_rock = LoadModelFromMesh(d->falls_rock_mesh);
        use_fog_shader(wr, &s->falls_rock, wr->tex_stone);
    }
    s->used = true;
    s->cx = d->cx;
    s->cz = d->cz;
    s->last_frame = wr->frame;
    s->has_water = d->has_water;
    s->has_river = d->has_river;
    s->river_box = d->river_box;
    s->has_falls = d->has_falls;
    s->has_falls_rock = d->has_falls_rock;
    s->prop_count = d->prop_count;
    memcpy(s->props, d->props, sizeof(WorldProp) * d->prop_count);
    memcpy(s->prop_pos, d->prop_pos, sizeof(Vector3) * d->prop_count);
    memcpy(s->prop_tint, d->prop_tint, sizeof(Color) * d->prop_count);
    free(d);   /* mesh arrays now owned by Raylib Models */
    return s;
}

static ChunkSlot *build_chunk(WorldRenderer *wr, u64 seed, i32 cx, i32 cz)
{
    ChunkData *d = new_chunk_data(wr, seed, cx, cz);
    if (!d) return NULL;
    build_chunk_cpu(d);
    return upload_chunk_data(wr, d);
}

static int find_building(const WorldRenderer *wr, i32 cx, i32 cz)
{
    for (int i = 0; i < wr->building_count; ++i)
        if (wr->building[i].cx == cx && wr->building[i].cz == cz) return i;
    return -1;
}

static void chunk_job_run(void *data, int worker)
{
    (void)worker;
    build_chunk_cpu((ChunkData *)data);
}

/* Main thread, from jobs_collect. */
static void chunk_job_done(void *data)
{
    ChunkData *d = (ChunkData *)data;
    WorldRenderer *wr = d->wr;
    if (d->gen != wr->seed_gen) { free_chunk_data(d); return; }   /* built for a seed we left */
    int i = find_building(wr, d->cx, d->cz);
    if (i >= 0) wr->building[i] = wr->building[--wr->building_count];
    upload_chunk_data(wr, d);
}

/* Asks the job pool for a chunk; nearer rings are built first. */
static void queue_chunk(WorldRenderer *wr, u64 seed, i32 cx, i32 cz, int ring)
{
    if (!wr->jobs) { build_chunk(wr, seed, cx, cz); return; }
    if (wr->building_count >= MAX_CHUNK_JOBS || find_building(wr, cx, cz) >= 0) return;
    ChunkData *d = new_chunk_data(wr, seed, cx, cz);
    if (!d) return;
    /* terrain of ring r before decor of ring r (2r + 1), before terrain of ring r + 1 */
    if (!jobs_submit(wr->jobs, 2 * ring, chunk_job_run, chunk_job_done, d)) { free(d); return; }
    wr->building[wr->building_count++] = (ChunkKey){ cx, cz };
}

/* The banks of a chunk (ground_bank.h), made once the mage comes near. */
typedef struct BankJob { WorldRenderer *wr; u64 seed; u32 gen; i32 cx, cz; StaticPack *pack; } BankJob;

static void bank_job_run(void *data, int worker)
{
    (void)worker;
    BankJob *b = data;
    GroundGrid *g = malloc(sizeof *g);
    if (!g) return;
    read_ground(g, b->seed, b->cx, b->cz);
    read_walls(g, b->seed, b->cx, b->cz);
    Mesh mesh = ground_bank_mesh(g->level, g->wall, GROUND_COLUMNS, b->cx * WORLD_CHUNK_METRES * WORLD_BLOCKS_PER_METRE, b->cz * WORLD_CHUNK_METRES * WORLD_BLOCKS_PER_METRE,
                                 ground_grid_color, g);
    b->pack = static_mesh_pack(&mesh, (StaticGrid){ .x0 = g->x0, .z0 = g->z0, .size = (float)WORLD_CHUNK_METRES / BANK_CELLS, .cells = BANK_CELLS });
    free(g);
}

static void bank_job_done(void *data)
{
    BankJob *b = data;
    ChunkSlot *s = b->gen == b->wr->seed_gen ? find_chunk(b->wr, b->cx, b->cz) : NULL;
    if (s && s->banks_asked && !s->banks && b->pack) s->banks = static_mesh_upload(b->pack);
    else static_mesh_discard(b->pack);
    free(b);
}

/* Metres from the eye to the nearest point of a square on the map. */
static float square_distance(float x0, float z0, float size, Vector3 eye)
{
    return Vector2Length((Vector2){ fmaxf(fmaxf(x0 - eye.x, eye.x - x0 - size), 0.0f), fmaxf(fmaxf(z0 - eye.z, eye.z - z0 - size), 0.0f) });
}

static void draw_banks(WorldRenderer *wr, ChunkSlot *s, Vector3 eye, bool ask)
{
    const float x0 = (float)(s->cx * WORLD_CHUNK_METRES), z0 = (float)(s->cz * WORLD_CHUNK_METRES), size = (float)WORLD_CHUNK_METRES / BANK_CELLS;
    const float away = square_distance(x0, z0, (float)WORLD_CHUNK_METRES, eye);
    if (ask && away > BANKS_REACH + (float)WORLD_CHUNK_METRES) forget_banks(s);
    if (away >= BANKS_REACH || !wr->jobs) return;
    if (ask && !s->banks_asked) {
        BankJob *b = calloc(1, sizeof *b);
        if (!b) return;
        *b = (BankJob){ .wr = wr, .seed = wr->seed, .gen = wr->seed_gen, .cx = s->cx, .cz = s->cz };
        s->banks_asked = jobs_submit(wr->jobs, 2, bank_job_run, bank_job_done, b);
        if (!s->banks_asked) free(b);
    }
    u32 skip = 0;
    for (int i = 0; i < BANK_CELLS * BANK_CELLS; ++i)
        if (square_distance(x0 + (float)(i % BANK_CELLS) * size, z0 + (float)(i / BANK_CELLS) * size, size, eye) >= BANKS_REACH) skip |= 1u << i;
    static_mesh_draw(s->banks, wr->culler, skip);
}

/* ------------------------------------------------------------------- draw */

static void draw_placeholder(const WorldProp *p, Vector3 pos, Color fog)
{
    float r = p->radius > 0 ? fx_f(p->radius) : 0.25f;
    float h = p->radius > 0 ? 4.0f * fx_f(p->scale) : 0.4f;
    DrawCylinder(pos, r * 0.6f, r, h, 5, ColorLerp((Color){ 80, 30, 120, 255 }, fog, 0.3f));
}

/* A prop is hidden when it would fill the screen: the camera is inside its
 * branches, or its trunk or thick boughs stand between the camera and the
 * player. Ground-plane test against the camera-to-target segment. */
static bool blocks_view(Vector3 pos, float trunk_radius, float reach, Camera3D cam)
{
    Vector2 a = { cam.position.x, cam.position.z }, b = { cam.target.x, cam.target.z }, p = { pos.x, pos.z };
    if (Vector2Distance(a, p) < reach + 0.4f) return true;
    if (trunk_radius <= 0.0f) return false;
    Vector2 ab = Vector2Subtract(b, a);
    float len2 = Vector2LengthSqr(ab);
    if (len2 < 0.0001f) return false;
    float t = Vector2DotProduct(Vector2Subtract(p, a), ab) / len2;
    if (t < -0.1f || t > 0.95f) return false;
    Vector2 closest = Vector2Add(a, Vector2Scale(ab, Clamp(t, 0.0f, 1.0f)));
    return Vector2Distance(p, closest) < fmaxf(trunk_radius + 0.7f, 0.55f * reach);
}

void world_render_set_felled(WorldRenderer *wr, const WorldFelled *felled, float tick)
{
    wr->felled = felled;
    wr->felled_tick = tick;
}

void world_render_set_scars(WorldRenderer *wr, const SimState *s, float t) { scar_render_update(wr->scars, s, t); }

static const FelledTree *find_felled(const WorldFelled *f, i32 cx, i32 cz, u32 index)
{
    u32 n = PG_MIN(f->count, (u32)WORLD_MAX_FELLED);
    for (u32 i = 0; i < n; ++i)
        if (f->trees[i].cx == cx && f->trees[i].cz == cz && f->trees[i].index == index) return &f->trees[i];
    return NULL;
}

/* A felled tree: snapped above a broken stump, it tips away slowly, then
 * faster, slams down with a small rebound and stays there. */
static void draw_felled(WorldRenderer *wr, const ChunkSlot *s, u32 i, const FelledTree *t)
{
    const WorldProp *p = &s->props[i];
    Vector3 pos = s->prop_pos[i];
    float scale = fx_f(p->scale);
    if (wr->prop_loaded[PROP_STUMP_BROKEN]) {
        float ss = Clamp(fx_f(p->radius) / 0.5f, 0.6f, 1.6f);
        DrawModelEx(wr->props[PROP_STUMP_BROKEN], pos, (Vector3){ 0, 1, 0 }, angle_to_radians(p->yaw) * RAD2DEG,
                    (Vector3){ ss, ss, ss }, s->prop_tint[i]);
    }
    if (!wr->prop_loaded[p->kind]) return;

    const float fall_s = 1.5f;
    float age = (wr->felled_tick - (float)t->tick) / (float)SIM_TICK_RATE - 0.12f;   /* the trunk gives first */
    float k = Clamp(age / fall_s, 0.0f, 1.0f);
    float tilt = 86.0f * k * k;                                         /* gravity: slow, then fast */
    if (age > fall_s) tilt -= 7.0f * expf(-(age - fall_s) * 6.0f) * fabsf(sinf((age - fall_s) * 11.0f));
    if (age < 0.0f) tilt = 2.5f * sinf((age + 0.12f) * 90.0f);         /* a shudder before it goes */

    float a = angle_to_radians(t->fall_yaw);
    Vector3 dir = { sinf(a), 0.0f, cosf(a) };
    Quaternion q_tilt = QuaternionFromAxisAngle((Vector3){ dir.z, 0.0f, -dir.x }, tilt * DEG2RAD);
    Quaternion q_yaw = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, angle_to_radians(p->yaw));
    Vector3 axis;
    float angle;
    QuaternionToAxisAngle(QuaternionMultiply(q_tilt, q_yaw), &axis, &angle);
    Vector3 base = Vector3Add(pos, (Vector3){ 0.0f, 0.45f * scale, 0.0f });   /* broken off above the stump */
    DrawModelEx(wr->props[p->kind], base, axis, angle * RAD2DEG, (Vector3){ scale, scale, scale }, s->prop_tint[i]);
}

#define NEAR_SIDE (2 * VIEW_CHUNKS + 1)
STATIC_ASSERT(VIEW_CHUNKS == FAR_NEAR_CHUNKS, "the far layer begins where the near chunks end");

/* The chunks around the camera that are built, nearest ring first. Missing
 * ones are asked for when 'stream' is set: the one under the camera is built
 * at once (a new run, a portal), the rings around it on the job pool. */
static int gather_chunks(WorldRenderer *wr, u64 seed, Camera3D cam, bool stream, ChunkSlot *found[NEAR_SIDE * NEAR_SIDE], FarNearMask *near)
{
    int count = 0;
    for (int ring = 0; ring <= VIEW_CHUNKS; ++ring) {
        for (i32 dz = -ring; dz <= ring; ++dz) {
            for (i32 dx = -ring; dx <= ring; ++dx) {
                if (abs(dx) != ring && abs(dz) != ring) continue;
                i32 cx = near->cx + dx, cz = near->cz + dz;
                bool behind = ring >= 2 && chunk_behind(cx, cz, cam);
                ChunkSlot *s = find_chunk(wr, cx, cz);
                if (!s && stream && ring == 0) {
                    double t0 = GetTime();
                    s = build_chunk(wr, seed, cx, cz);
                    wr->stream_ms += (float)((GetTime() - t0) * 1000.0);
                } else if (!s && stream && !behind) {
                    queue_chunk(wr, seed, cx, cz, ring);
                }
                if (!s) continue;
                s->last_frame = wr->frame;
                near->drawn[dz + FAR_NEAR_CHUNKS][dx + FAR_NEAR_CHUNKS] = true;
                if (!behind) found[count++] = s;
            }
        }
    }
    return count;
}

/* Tells the culler which ground is drawn, if that changed. */
static void tell_culler(WorldRenderer *wr, const FarNearMask *near)
{
    u64 mask = 0;
    for (int i = 0; i < NEAR_SIDE * NEAR_SIDE; ++i) mask |= (u64)near->drawn[i / NEAR_SIDE][i % NEAR_SIDE] << i;
    u64 key[2] = { mask ^ ((u64)wr->land_version << 50), (u64)(u32)near->cx << 40 ^ (u64)(u32)near->cz << 16 ^ (u64)(wr->far ? far_render_land_version(wr->far) : 0u) };
    if (memcmp(key, wr->land_key, sizeof key) == 0) return;
    memcpy(wr->land_key, key, sizeof key);
    culler_land_begin(wr->culler, near->cx, near->cz);
    if (wr->far) far_render_land(wr->far, wr->culler);
    for (int i = 0; i < NEAR_SIDE * NEAR_SIDE; ++i) {
        if (!((mask >> i) & 1u)) continue;
        i32 cx = near->cx + i % NEAR_SIDE - VIEW_CHUNKS, cz = near->cz + i / NEAR_SIDE - VIEW_CHUNKS;
        const ChunkSlot *s = find_chunk(wr, cx, cz);
        if (s) culler_land_replace(wr->culler, cx, cz, &s->land);
    }
    culler_land_end(wr->culler);
}

static bool is_felled(const u64 gone[2], u32 i) { return i < 128 && (gone[i >> 6] >> (i & 63)) & 1u; }

/* The box a prop fills however it is turned, with room for its blocks. */
static BoundingBox prop_box(const WorldRenderer *wr, PropKind kind, Vector3 pos, float scale)
{
    const float room = 0.5f * scale + (PROP_BEND[kind].x > 0.0f ? WIND_REACH : 0.0f);
    if (!wr->prop_loaded[kind]) return (BoundingBox){ { pos.x - 2.0f, pos.y - 1.0f, pos.z - 2.0f }, { pos.x + 2.0f, pos.y + 8.0f, pos.z + 2.0f } };
    float r = wr->prop_reach[kind] * scale * 1.4143f + room;
    return (BoundingBox){ { pos.x - r, pos.y + wr->prop_low[kind] * scale - room, pos.z - r },
                          { pos.x + r, pos.y + wr->prop_top[kind] * scale + room, pos.z + r } };
}

/* Past 'coarse_from' metres the voxels are drawn at twice the size. */
static void draw_chunk_props(WorldRenderer *wr, const ChunkSlot *s, Camera3D cam, Vector3 look, float coarse_from)
{
    u64 gone[2] = { 0, 0 };
    if (wr->felled && wr->felled->count > 0) world_felled_mask(wr->felled, s->cx, s->cz, gone);
    for (u32 i = 0; i < s->prop_count; ++i) {
        if (is_felled(gone, i)) continue;
        const WorldProp *p = &s->props[i];
        Vector3 pos = s->prop_pos[i];
        Vector3 to = Vector3Subtract(pos, cam.position);
        float dist = Vector3Length(to);
        float max_dist = fminf(fx_f(prop_def((PropKind)p->kind)->draw_distance), WORLD_RENDER_FOG_END + 10.0f);
        if (dist > max_dist) continue;
        if (dist > 12.0f && Vector3DotProduct(to, look) < 0.0f) continue;  /* behind the camera */

        float scale = fx_f(p->scale);
        float reach = wr->prop_loaded[p->kind] ? wr->prop_reach[p->kind] * scale : 0.0f;
        if (blocks_view(pos, fx_f(p->radius), reach, cam)) continue;
        if (!culler_sees(wr->culler, prop_box(wr, (PropKind)p->kind, pos, scale))) continue;
        if (!wr->prop_loaded[p->kind]) { draw_placeholder(p, pos, wr->fog_color); continue; }
        set_bend(wr, PROP_BEND[p->kind]);
        if (wr->voxels) {
            Matrix place = MatrixMultiply(MatrixMultiply(MatrixScale(scale, scale, scale), MatrixRotate((Vector3){ 0, 1, 0 }, angle_to_radians(p->yaw))),
                                          MatrixTranslate(pos.x, pos.y, pos.z));
            /* as far as its branches reach, a tree is near */
            const StaticMesh *fine = coarse_from >= BIG_BLOCKS_FROM && dist < FINE_PROPS_REACH + reach ? fine_props_get(wr->fine_props, (PropKind)p->kind) : NULL;
            static_mesh_draw_at(fine ? fine : dist > coarse_from ? wr->big_blocks[p->kind] : wr->near_blocks[p->kind], wr->culler, place, s->prop_tint[i]);
        } else {
            DrawModelEx(wr->props[p->kind], pos, (Vector3){ 0, 1, 0 }, angle_to_radians(p->yaw) * RAD2DEG,
                        (Vector3){ scale, scale, scale }, s->prop_tint[i]);
        }
    }
}

static void draw_chunk_felled(WorldRenderer *wr, const ChunkSlot *s, Camera3D cam)
{
    u64 gone[2] = { 0, 0 };
    world_felled_mask(wr->felled, s->cx, s->cz, gone);
    for (u32 i = 0; i < s->prop_count; ++i) {
        if (!is_felled(gone, i)) continue;
        const FelledTree *t = find_felled(wr->felled, s->cx, s->cz, i);
        if (t && Vector3Distance(s->prop_pos[i], cam.position) < WORLD_RENDER_FOG_END + 10.0f) draw_felled(wr, s, i, t);
    }
}

static void world_render_draw_impl(WorldRenderer *wr, u64 seed, Camera3D cam, bool mirror)
{
    const bool stream = !mirror;
    if (stream) {
        if (!wr->seed_init || wr->seed != seed) reset_chunk_cache(wr, seed);
        wr->frame++;
        double start = GetTime();
        if (wr->jobs) while (jobs_collect(wr->jobs, 1) && (GetTime() - start) * 1000.0 < UPLOAD_BUDGET_MS) {}
        wr->stream_ms = (float)((GetTime() - start) * 1000.0);
    } else if (!wr->seed_init || wr->seed != seed) {
        return;
    }
    float view[3] = { cam.position.x, cam.position.y, cam.position.z };
    float time = (float)GetTime();
    SetShaderValue(wr->fog, wr->loc_view_pos, view, SHADER_UNIFORM_VEC3);
    SetShaderValue(wr->fog, wr->loc_time, &time, SHADER_UNIFORM_FLOAT);

    FarNearMask near = { .cx = (i32)floorf(cam.target.x / (float)WORLD_CHUNK_METRES),
                         .cz = (i32)floorf(cam.target.z / (float)WORLD_CHUNK_METRES) };
    ChunkSlot *chunks[NEAR_SIDE * NEAR_SIDE];
    int count = gather_chunks(wr, seed, cam, stream, chunks, &near);
    if (stream) {
        if (wr->far) far_render_update(wr->far, seed, &near);
        tell_culler(wr, &near);
    }
    /* the mirrored eye looks up through the ground, which hides nothing from it */
    if (mirror) culler_look_through(wr->culler, cam.position, wr->mirror_window);
    else culler_look(wr->culler, cam.position, true);

    /* The forest first, then the ground it stands on: what the trees cover is
     * never shaded. */
    Vector3 look = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    world_render_set_detail(wr, 0.45f, wr->tex_grit.id > 0 ? 0.68f : 0.0f);
    scar_render_mode(wr->scars, SCAR_MODE_STANDING);
    if (wr->voxels) static_mesh_begin(wr->fog, wr->tex_grit);
    for (int i = 0; i < count; ++i) draw_chunk_props(wr, chunks[i], cam, look, mirror ? MIRROR_BLOCKS_FROM : BIG_BLOCKS_FROM);
    if (wr->voxels) static_mesh_end();
    set_bend(wr, (Vector3){ 0 });
    for (int i = 0; i < count && wr->felled && wr->felled->count > 0; ++i) draw_chunk_felled(wr, chunks[i], cam);

    world_render_set_detail(wr, 0.28f, wr->tex_terrain.id > 0 ? 0.80f : 0.0f);
    if (wr->voxels) set_block_size(wr, VOXEL_NEAR);
    scar_render_mode(wr->scars, SCAR_MODE_GROUND);
    static_mesh_begin(wr->fog, wr->tex_terrain);
    for (int i = 0; i < count; ++i) static_mesh_draw(chunks[i]->terrain, wr->culler, 0);
    for (int i = 0; i < count && wr->voxels && !mirror; ++i) draw_banks(wr, chunks[i], cam.target, stream);
    static_mesh_end();
    if (wr->voxels) set_block_size(wr, 0.0f);

    world_render_set_detail(wr, 0.30f, wr->tex_stone.id > 0 ? 0.7f : 0.0f);
    for (int i = 0; i < count; ++i)
        if (chunks[i]->has_falls_rock && culler_sees(wr->culler, chunks[i]->rock_box)) DrawModel(chunks[i]->falls_rock, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);

    scar_render_mode(wr->scars, SCAR_MODE_FAR);
    if (wr->far) far_render_draw(wr->far, cam, &near, wr->culler, mirror ? MIRROR_REACH : WORLD_RENDER_FOG_END);
    scar_render_mode(wr->scars, SCAR_MODE_STANDING);
    if (mirror) decor_draw_baked(wr->decor, seed, cam, wr->culler);
    else decor_draw(wr->decor, seed, cam, wr->culler);
    world_render_set_detail(wr, 0.30f, wr->tex_stone.id > 0 ? 0.88f : 0.0f);
    if (mirror) site_render_draw_built(wr->sites, seed, cam, wr->culler);
    else site_render_draw(wr->sites, seed, cam, wr->culler);
    scar_render_mode(wr->scars, SCAR_MODE_NONE);
    world_render_set_detail(wr, 0.45f, wr->tex_grit.id > 0 ? 0.65f : 0.0f);
}

void world_render_draw(WorldRenderer *wr, u64 seed, Camera3D cam)
{
    world_render_draw_impl(wr, seed, cam, false);
}

void world_render_draw_reflection(WorldRenderer *wr, u64 seed, Camera3D cam)
{
    world_render_draw_impl(wr, seed, cam, true);
}

float world_render_stream_ms(const WorldRenderer *wr)
{
    return wr->stream_ms + decor_stream_ms(wr->decor) + site_render_stream_ms(wr->sites);
}

int world_render_missing(WorldRenderer *wr, u64 seed, Camera3D cam)
{
    if (!wr->seed_init || wr->seed != seed) return 1;
    i32 ccx = (i32)floorf(cam.target.x / (float)WORLD_CHUNK_METRES);
    i32 ccz = (i32)floorf(cam.target.z / (float)WORLD_CHUNK_METRES);
    int missing = 0;
    for (i32 dz = -VIEW_CHUNKS; dz <= VIEW_CHUNKS; ++dz)
        for (i32 dx = -VIEW_CHUNKS; dx <= VIEW_CHUNKS; ++dx) {
            int ring = abs(dx) > abs(dz) ? abs(dx) : abs(dz);
            if (ring >= 2 && chunk_behind(ccx + dx, ccz + dz, cam)) continue;
            if (!find_chunk(wr, ccx + dx, ccz + dz)) ++missing;
        }
    return missing + decor_missing(wr->decor, cam) + site_render_missing(wr->sites, seed, cam) + (wr->far ? far_render_missing(wr->far, seed, cam) : 0);
}

void world_render_draw_water(WorldRenderer *wr, u64 seed, Camera3D cam, Texture2D refract_tex, Vector2 resolution)
{
    (void)seed;
    i32 ccx = (i32)floorf(cam.target.x / (float)WORLD_CHUNK_METRES);
    i32 ccz = (i32)floorf(cam.target.z / (float)WORLD_CHUNK_METRES);
    float view[3] = { cam.position.x, cam.position.y, cam.position.z };
    float res[2]  = { resolution.x, resolution.y };
    float has_ref = refract_tex.id > 0 ? 1.0f : 0.0f;
    float has_grit = wr->tex_grit.id > 0 ? 1.0f : 0.0f;
    float has_reflect = wr->reflect_valid ? 1.0f : 0.0f;
    float time = (float)GetTime();
    SetShaderValue(wr->water, wr->loc_water_view, view, SHADER_UNIFORM_VEC3);
    SetShaderValue(wr->water, wr->loc_water_time, &time, SHADER_UNIFORM_FLOAT);
    SetShaderValue(wr->water, wr->loc_water_res, res, SHADER_UNIFORM_VEC2);
    SetShaderValue(wr->water, wr->loc_water_has_refract, &has_ref, SHADER_UNIFORM_FLOAT);
    SetShaderValue(wr->water, wr->loc_water_has_grit, &has_grit, SHADER_UNIFORM_FLOAT);
    SetShaderValue(wr->water, wr->loc_water_has_reflect, &has_reflect, SHADER_UNIFORM_FLOAT);
    if (wr->loc_water_ripples >= 0)
        SetShaderValueV(wr->water, wr->loc_water_ripples, wr->ripples, SHADER_UNIFORM_VEC4, MAX_WATER_RIPPLES);
    const Texture2D blank = { rlGetTextureIdDefault(), 1, 1, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    rlDisableDepthMask();
    for (i32 dz = -VIEW_CHUNKS; dz <= VIEW_CHUNKS; ++dz) {
        for (i32 dx = -VIEW_CHUNKS; dx <= VIEW_CHUNKS; ++dx) {
            i32 cx = ccx + dx, cz = ccz + dz;
            if ((abs(dx) >= 2 || abs(dz) >= 2) && chunk_behind(cx, cz, cam)) continue;
            ChunkSlot *s = find_chunk(wr, cx, cz);
            if (!s || !s->has_water || !culler_sees(wr->culler, s->water_box)) continue;
            /* every sampler gets a texture, needed or not: one left alone may still see the scene's own
             * depth from the passes after it, and a browser then refuses to draw the water */
            s->water.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture   = refract_tex.id > 0 ? refract_tex : blank;
            s->water.materials[0].maps[MATERIAL_MAP_METALNESS].texture = wr->tex_grit.id > 0 ? wr->tex_grit : blank;
            s->water.materials[0].maps[MATERIAL_MAP_NORMAL].texture    = wr->reflect_valid ? wr->reflect.texture : blank;
            DrawModel(s->water, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
            /* both pictures are made anew when the window changes size: keep no name of a dead one */
            s->water.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = (Texture2D){ 0 };
            s->water.materials[0].maps[MATERIAL_MAP_NORMAL].texture  = (Texture2D){ 0 };
        }
    }
    /* the cascades: pools and falls above the river level, over the opaque scene */
    cascade_render_frame(wr->falls, cam, time);
    rlDisableBackfaceCulling();
    for (i32 dz = -VIEW_CHUNKS; dz <= VIEW_CHUNKS; ++dz) {
        for (i32 dx = -VIEW_CHUNKS; dx <= VIEW_CHUNKS; ++dx) {
            ChunkSlot *s = find_chunk(wr, ccx + dx, ccz + dz);
            if (!s || !s->has_falls || !culler_sees(wr->culler, s->falls_box)) continue;
            DrawModel(s->falls, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
        }
    }
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
    wr->reflect_valid = false;   /* one reflection per frame */
}

bool world_render_water_visible(const WorldRenderer *wr)
{
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        const ChunkSlot *s = &wr->slots[i];
        if (s->used && s->last_frame == wr->frame && s->has_water && culler_sees(wr->culler, s->water_box)) return true;
    }
    return false;
}

void world_render_set_culling(WorldRenderer *wr, bool on) { culler_enable(wr->culler, on); }

/* The screen's rectangle (-1..1) that a level square of water covers; its
 * corners behind the eye are cut off first. False if none of it is in front. */
static bool water_on_screen(BoundingBox b, Matrix view_proj, Rectangle *out)
{
    const float near = 0.05f;
    const Vector3 corner[4] = { { b.min.x, b.max.y, b.min.z }, { b.max.x, b.max.y, b.min.z }, { b.max.x, b.max.y, b.max.z }, { b.min.x, b.max.y, b.max.z } };
    Vector3 p[4];   /* clip space x, y, w */
    for (int i = 0; i < 4; ++i) {
        Vector3 c = corner[i];
        p[i] = (Vector3){ view_proj.m0 * c.x + view_proj.m4 * c.y + view_proj.m8 * c.z + view_proj.m12,
                          view_proj.m1 * c.x + view_proj.m5 * c.y + view_proj.m9 * c.z + view_proj.m13,
                          view_proj.m3 * c.x + view_proj.m7 * c.y + view_proj.m11 * c.z + view_proj.m15 };
    }
    Vector2 lo = { 1.0f, 1.0f }, hi = { -1.0f, -1.0f };
    for (int i = 0; i < 4; ++i) {
        Vector3 a = p[i], n = p[(i + 1) & 3];
        Vector3 points[2] = { a, a };
        int count = a.z >= near;
        if ((a.z >= near) != (n.z >= near)) points[count++] = Vector3Lerp(a, n, (near - a.z) / (n.z - a.z));
        for (int k = 0; k < count; ++k) {
            Vector2 at = { points[k].x / points[k].z, points[k].y / points[k].z };
            lo = Vector2Min(lo, at);
            hi = Vector2Max(hi, at);
        }
    }
    lo = Vector2Max(lo, (Vector2){ -1.0f, -1.0f });
    hi = Vector2Min(hi, (Vector2){ 1.0f, 1.0f });
    *out = (Rectangle){ lo.x, lo.y, hi.x - lo.x, hi.y - lo.y };
    return hi.x > lo.x && hi.y > lo.y;
}

/* The mirror's picture, half the window's size. Made outside any other
 * target, and only from here. */
static bool reflection_target(WorldRenderer *wr)
{
    int w = PG_MAX(GetRenderWidth() / 2, 1), h = PG_MAX(GetRenderHeight() / 2, 1);
    if (wr->reflect_broken) return false;
    if (wr->reflect.id > 0 && wr->reflect.texture.width == w && wr->reflect.texture.height == h) return true;
    if (wr->reflect.id > 0) UnloadRenderTexture(wr->reflect);
    wr->reflect = LoadRenderTexture(w, h);
    wr->reflect_broken = wr->reflect.id == 0 || wr->reflect.texture.id == 0 || !rlFramebufferComplete(wr->reflect.id);
    rlDisableFramebuffer();
    if (wr->reflect_broken) {
        TraceLog(LOG_WARNING, "no target for the river's mirror, drawing without");
        if (wr->reflect.id > 0) UnloadRenderTexture(wr->reflect);
        wr->reflect = (RenderTexture2D){ 0 };
        return false;
    }
    SetTextureFilter(wr->reflect.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(wr->reflect.texture, TEXTURE_WRAP_CLAMP);
    BeginTextureMode(wr->reflect);   /* new memory holds anything */
    ClearBackground(wr->fog_color);
    EndTextureMode();
    return true;
}

bool world_render_reflection_wanted(WorldRenderer *wr, u64 seed, Camera3D cam)
{
    wr->reflect_valid = false;
    if (!wr->seed_init || wr->seed != seed || cam.position.y <= fx_f(WORLD_WATER_LEVEL) + 0.05f) return false;
    i32 ccx = (i32)floorf(cam.target.x / (float)WORLD_CHUNK_METRES), ccz = (i32)floorf(cam.target.z / (float)WORLD_CHUNK_METRES);
    const ChunkSlot *rivers[NEAR_SIDE * NEAR_SIDE];
    int count = 0;
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        const ChunkSlot *s = &wr->slots[i];
        if (s->used && s->has_river && abs(s->cx - ccx) <= VIEW_CHUNKS && abs(s->cz - ccz) <= VIEW_CHUNKS) rivers[count++] = s;
    }
    if (count == 0) return false;

    Vector2 lo = { 1.0f, 1.0f }, hi = { -1.0f, -1.0f };
    BeginMode3D(cam);
    culler_look(wr->culler, cam.position, true);
    Matrix view_proj = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    for (int i = 0; i < count; ++i) {
        Rectangle r;
        if (!culler_sees(wr->culler, rivers[i]->river_box) || !water_on_screen(rivers[i]->river_box, view_proj, &r)) continue;
        lo = Vector2Min(lo, (Vector2){ r.x, r.y });
        hi = Vector2Max(hi, (Vector2){ r.x + r.width, r.y + r.height });
    }
    EndMode3D();
    if (hi.x <= lo.x || hi.y <= lo.y || !reflection_target(wr)) return false;
    /* the mirrored picture is upside down; waves look a little past the edge */
    const float past = 0.06f;
    wr->mirror_window = (Rectangle){ lo.x - past, -hi.y - past, hi.x - lo.x + 2.0f * past, hi.y - lo.y + 2.0f * past };
    return true;
}

/* Lengyel's oblique near plane: the projection's near plane becomes the water
 * plane, so whatever lies below the surface (river bed, wading legs) is clipped
 * from the reflection without touching any shader. */
static void clip_below_water(float water_y)
{
    Matrix view = rlGetMatrixModelview();
    Matrix proj = rlGetMatrixProjection();
    Vector3 o = Vector3Transform((Vector3){ 0, water_y, 0 }, view);
    Vector3 n = Vector3Subtract(Vector3Transform((Vector3){ 0, 1, 0 }, view), Vector3Transform((Vector3){ 0, 0, 0 }, view));
    Vector4 c = { n.x, n.y, n.z, -Vector3DotProduct(n, o) };
    Vector4 q = { ((c.x > 0.0f ? 1.0f : -1.0f) + proj.m8) / proj.m0,
                  ((c.y > 0.0f ? 1.0f : -1.0f) + proj.m9) / proj.m5,
                  -1.0f,
                  (1.0f + proj.m10) / proj.m14 };
    float k = 2.0f / (c.x * q.x + c.y * q.y + c.z * q.z + c.w * q.w);
    proj.m2 = c.x * k;
    proj.m6 = c.y * k;
    proj.m10 = c.z * k + 1.0f;
    proj.m14 = c.w * k;
    rlSetMatrixProjection(proj);
}

Camera3D world_render_begin_reflection(WorldRenderer *wr, Camera3D cam)
{
    /* Mirror the eye and the target through the plane and keep `up`: a
     * rigid camera, so faces keep their winding; the image comes out flipped
     * vertically, which the water shader undoes. */
    float wy = fx_f(WORLD_WATER_LEVEL);
    Camera3D m = cam;
    m.position.y = 2.0f * wy - cam.position.y;
    m.target.y   = 2.0f * wy - cam.target.y;
    BeginTextureMode(wr->reflect);
    const float w = 0.5f * (float)wr->reflect.texture.width, h = 0.5f * (float)wr->reflect.texture.height;
    const Rectangle seen = wr->mirror_window;
    rlEnableScissorTest();
    rlScissor((int)floorf((seen.x + 1.0f) * w), (int)floorf((seen.y + 1.0f) * h), (int)ceilf(seen.width * w) + 1, (int)ceilf(seen.height * h) + 1);
    ClearBackground(wr->fog_color);
    BeginMode3D(m);
    clip_below_water(wy - 0.03f);
    return m;
}

void world_render_end_reflection(WorldRenderer *wr)
{
    EndMode3D();
    rlDisableScissorTest();
    EndTextureMode();
    wr->reflect_valid = true;
}

void world_render_draw_glow(WorldRenderer *wr, Camera3D cam)
{
    decor_draw_glow(wr->decor, cam);
}

void world_render_draw_dungeon(WorldRenderer *wr, const DungeonState *d, Camera3D cam, float time)
{
    float view[3] = { cam.position.x, cam.position.y, cam.position.z };
    SetShaderValue(wr->fog, wr->loc_view_pos, view, SHADER_UNIFORM_VEC3);
    world_render_set_detail(wr, 0.28f, wr->tex_stone.id > 0 ? 0.88f : 0.0f);
    dungeon_render_draw(wr->dungeon, d, cam, time);
}
