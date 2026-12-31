/* decor.c - scatters the forest floor of each chunk, bakes it into two
 * meshes, caches them around the camera, and draws them with their lights.
 * See decor.h. Render only. */
#include "decor_internal.h"
#include "fine_blocks.h"
#include "scar_render.h"
#include "shader.h"
#include "wind.h"
#include "../world/cascade.h"
#include "vfx.h"
#include "voxel.h"
#include "world_render.h"
#include "../world/plots.h"
#include "../world/sites.h"
#include "../platform/jobs.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>
#include <string.h>

#define DECOR_VIEW        2      /* chunks baked in each direction from the camera */
#define DECOR_SLOTS       ((2 * DECOR_VIEW + 1) * (2 * DECOR_VIEW + 1) + 8)
#define DECOR_BUILDS      1      /* without a job pool: outer chunks baked per frame (~4 ms each) */
#define DECOR_JOBS        12     /* chunks being baked on the job pool at once */
#define FINE_DISTANCE     34.0f  /* grass, leaves and bones are lost in the mist past this */

/* The world shader, plus wind: the vertex alpha says how far a vertex may
 * sway (0 at the roots), and is not a transparency. */
static const char *DECOR_VS =
    "#version 330\n"
    "in vec3 vertexPosition;\n"
    "in vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "uniform float time;\n"
    "out vec3 fragPos;\n"
    "out vec3 fragColor;\n"
    WIND_GLSL
    "void main() {\n"
    "    vec3 p = vertexPosition;\n"
    "    float gust = windGust(p.xz, time);\n"
    "    vec2 flutter = vec2(sin(time * 2.6 + p.x * 0.9 + p.z * 0.5), sin(time * 2.2 + p.z * 0.8 - p.x * 0.3));\n"
    "    p.xz += vertexColor.a * (WIND_DIR * 0.15 * gust + flutter * (0.03 + 0.05 * gust));\n"
    "    fragPos = vertexPosition;\n"     /* the grain stays on the blade */
    "    fragColor = vertexColor.rgb;\n"
    "    gl_Position = mvp * vec4(p, 1.0);\n"
    "}\n";

static const char *DECOR_FS =
    "#version 330\n"
    "in vec3 fragPos;\n"
    "in vec3 fragColor;\n"
    "uniform sampler2D texture0;\n"
    "uniform vec4 colDiffuse;\n"
    "uniform vec3 viewPos;\n"
    "uniform vec3 fogColor;\n"
    "uniform float fogStart;\n"
    "uniform float fogEnd;\n"
    "uniform float useGrit;\n"
    "out vec4 finalColor;\n"
    "uniform float smallBlocks;\n"
    WORLD_FOG_GLSL
    DAYLIGHT_GLSL
    SCAR_GLSL
    "uniform vec3 lanternPos;\n"
    "uniform vec3 lanternColor;\n"      /* times strength */
    FX_LIGHT_GLSL
    FINE_GLSL
    "void main() {\n"
    "    vec3 c = fragColor * colDiffuse.rgb;\n"
    "    if (smallBlocks > 0.5) {\n"     /* no normals here, but blocks stand on the world's axes */
    "        vec3 n = cross(dFdx(fragPos), dFdy(fragPos));\n"
    "        n = normalize(n + vec3(1e-12));\n"
    "        if (max(abs(n.x), max(abs(n.y), abs(n.z))) > 0.99) c *= fineShape(fragPos, dot(n, viewPos - fragPos) < 0.0 ? -n : n, viewPos, 62);\n"
    "    }\n"
    "    if (useGrit > 0.5) {\n"
    "        vec3 tx = texture(texture0, fragPos.xz * 0.65).rgb;\n"
    "        c *= mix(vec3(1.0), tx * 1.15, 0.55);\n"
    "    }\n"
    "    float luma = dot(c, vec3(0.299, 0.587, 0.114));\n"
    "    c = mix(c, vec3(luma) * vec3(0.90, 0.96, 1.03), 0.36);\n"
    "    vec3 light = scarLight(fragPos, vec3(0.0, 1.0, 0.0), 0.0, c);\n"
    "    float lamp = max(1.0 - length(lanternPos - fragPos) / 10.0, 0.0);\n"
    "    c = dayLit(c, 1.0) + c * lamp * lamp * lanternColor + (c * 2.6 + 0.03) * fxLight(fragPos);\n"
    "    float f = worldFog(length(viewPos - fragPos));\n"
    "    finalColor = vec4(mix(c, fogColor, f) + light * (1.0 - 0.6 * f), 1.0);\n"
    "}\n";

typedef struct DecorChunk {
    bool       used;
    i32        cx, cz;
    u32        last_frame;
    Model      fine, coarse;
    BoundingBox fine_box, coarse_box;   /* with room for the wind */
    u32        light_count;
    DecorLight lights[DECOR_MAX_LIGHTS];
} DecorChunk;

struct Decor {
    Shader      shader;
    int         loc_view, loc_time, loc_small;
    int         loc_lantern_pos, loc_lantern_color;
    float       fog_start, fog_end;
    float       night;               /* 0 day .. 1 */
    const Model *props;
    const bool  *prop_loaded;
    Texture2D   dot;                 /* soft round glow */
    Texture2D   grit;                /* Aseprite weathered grain */
    u64         seed;
    u32         frame;
    DecorChunk  slots[DECOR_SLOTS];
    /* Chunks are baked on the job pool (NULL: inline) and uploaded on the
     * main thread. One glade cache per worker, the last for inline bakes. */
    JobPool     *jobs;
    GladeCache  glades[JOBS_MAX_WORKERS + 1];
    u32         gen;                 /* bumped with the seed: late bakes for an old seed are dropped */
    i32         baking[DECOR_JOBS][2];
    int         baking_count;
    float       stream_ms;           /* main-thread time spent baking this frame */
};

/* Every kind that decor.c and glades.c hand to piece_model. One that is
 * missing here is still drawn, only in coarser blocks. */
bool decor_uses(PropKind kind)
{
    switch (kind) {
    case PROP_ROCK_SMALL: case PROP_ROCK_MEDIUM:
    case PROP_BUSH_B: case PROP_BRAMBLE: case PROP_FERN_A: case PROP_FERN_B:
    case PROP_LOG_FALLEN: case PROP_BRANCH_FALLEN:
    case PROP_MUSHROOM_FLY_AGARIC: case PROP_MUSHROOM_BOLETE: case PROP_MUSHROOM_GLOW: return true;
    default: return false;
    }
}

Decor *decor_create(float fog_start, float fog_end, const Model *props, const bool *prop_loaded, JobPool *jobs)
{
    Decor *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->jobs = jobs;
    d->props = props;
    d->prop_loaded = prop_loaded;
    d->fog_start = fog_start;
    d->fog_end = fog_end;
    d->shader = shader_load(DECOR_VS, DECOR_FS);
    d->loc_view = GetShaderLocation(d->shader, "viewPos");
    d->loc_time = GetShaderLocation(d->shader, "time");
    d->loc_small = GetShaderLocation(d->shader, "smallBlocks");
    d->loc_lantern_pos   = GetShaderLocation(d->shader, "lanternPos");
    d->loc_lantern_color = GetShaderLocation(d->shader, "lanternColor");
    SetShaderValue(d->shader, GetShaderLocation(d->shader, "fogStart"), &fog_start, SHADER_UNIFORM_FLOAT);
    SetShaderValue(d->shader, GetShaderLocation(d->shader, "fogEnd"), &fog_end, SHADER_UNIFORM_FLOAT);

    Image img = GenImageGradientRadial(64, 64, 0.0f, WHITE, BLANK);
    d->dot = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(d->dot, TEXTURE_FILTER_BILINEAR);

    const char *grit_path = TextFormat("%sassets/textures/grit.png", GetApplicationDirectory());
    float use_grit = 0.0f;
    if (FileExists(grit_path)) {
        d->grit = LoadTexture(grit_path);
        SetTextureFilter(d->grit, TEXTURE_FILTER_POINT);
        SetTextureWrap(d->grit, TEXTURE_WRAP_REPEAT);
        use_grit = 1.0f;
    }
    SetShaderValue(d->shader, GetShaderLocation(d->shader, "useGrit"), &use_grit, SHADER_UNIFORM_FLOAT);
    return d;
}

Shader decor_shader(const Decor *d) { return d->shader; }
void   decor_set_night(Decor *d, float night) { d->night = night; }

void decor_set_light(Decor *d, Vector3 pos, Vector3 color)
{
    SetShaderValue(d->shader, d->loc_lantern_pos, &pos, SHADER_UNIFORM_VEC3);
    SetShaderValue(d->shader, d->loc_lantern_color, &color, SHADER_UNIFORM_VEC3);
}

static void free_chunk(DecorChunk *c)
{
    if (!c->used) return;
    if (c->fine.meshCount)   UnloadModel(c->fine);
    if (c->coarse.meshCount) UnloadModel(c->coarse);
    memset(c, 0, sizeof *c);
}

void decor_destroy(Decor *d)
{
    if (!d) return;
    for (int i = 0; i < DECOR_SLOTS; ++i) free_chunk(&d->slots[i]);
    if (d->grit.id > 0) UnloadTexture(d->grit);
    UnloadTexture(d->dot);
    UnloadShader(d->shader);
    free(d);
}

/* ---------------------------------------------------------- build helpers */

float decor_ground(const DecorBuild *b, float x, float z)
{
    float gx = (x - (b->x0 - (float)DECOR_GRID_MARGIN)) / (float)DECOR_GRID_STEP;
    float gz = (z - (b->z0 - (float)DECOR_GRID_MARGIN)) / (float)DECOR_GRID_STEP;
    int i = (int)floorf(gx), j = (int)floorf(gz);
    if (i < 0 || j < 0 || i >= DECOR_GRID_SIDE - 1 || j >= DECOR_GRID_SIDE - 1)
        return world_render_height(b->seed, x, z);
    float u = gx - (float)i, v = gz - (float)j;
    const float *h = &b->height[j * DECOR_GRID_SIDE + i];
    float h00 = h[0], h10 = h[1], h01 = h[DECOR_GRID_SIDE], h11 = h[DECOR_GRID_SIDE + 1];
    /* the same split as the terrain mesh: (00, 01, 10) and (10, 01, 11) */
    if (u + v <= 1.0f) return h00 + (h10 - h00) * u + (h01 - h00) * v;
    return h11 + (h01 - h11) * (1.0f - u) + (h10 - h11) * (1.0f - v);
}

static fx to_fx(float v) { return (fx)lroundf(v * (float)FX_ONE); }

/* On a floor or in a wall. The strip under the eaves and along the walls is open ground. */
static bool built_on(const DecorBuild *b, float x, float z)
{
    if (!plots_near(b->seed, to_fx(x), to_fx(z), FX_RATIO(1, 20))) return false;
    return plots_solid(b->seed, v3fx(to_fx(x), world_block_top(b->seed, to_fx(x), to_fx(z)) + WORLD_BLOCK / 2, to_fx(z)));
}

/* How well things grow or lie here, 0..1: nothing holds on a cliff, and the
 * mountain tops are bare. */
static float footing(const DecorBuild *b, float x, float z)
{
    if (built_on(b, x, z)) return 0.0f;
    float dx = decor_ground(b, x + 0.6f, z) - decor_ground(b, x - 0.6f, z);
    float dz = decor_ground(b, x, z + 0.6f) - decor_ground(b, x, z - 0.6f);
    float steep = sqrtf(dx * dx + dz * dz) / 1.2f;
    return Clamp((1.1f - steep) / 0.4f, 0.0f, 1.0f) * Clamp((105.0f - decor_ground(b, x, z)) / 35.0f, 0.0f, 1.0f);
}

void decor_add_light(DecorBuild *b, Vector3 pos, Color color, float size, DecorLightKind kind)
{
    if (b->light_count >= DECOR_MAX_LIGHTS) return;
    DecorLight *l = &b->lights[b->light_count++];
    l->pos = pos;
    l->color = color;
    l->size = size;
    l->kind = (u8)kind;
    l->phase = pos.x * 1.37f + pos.z * 0.71f;
}

/* What the ground is like at one spot of the chunk. */
typedef struct Spot {
    float road;       /* distance to the nearest road's centre line */
    float density;    /* 0.25 .. 0.85, how thick the woods are */
    u8    corruption;
    float rot;        /* corruption strength 0..1 */
} Spot;

#define SPOT_STEP 4
#define SPOT_SIDE (WORLD_CHUNK_METRES / SPOT_STEP + 1)

typedef struct Ground {
    Spot        spots[SPOT_SIDE * SPOT_SIDE];
    RoadSegment roads[ROAD_MAX_NEAR];
    u32         road_count;
} Ground;

static float road_distance(const Ground *g, float x, float z)
{
    fx best = ROAD_FAR;
    for (u32 i = 0; i < g->road_count; ++i) best = PG_MIN(best, road_segment_distance(&g->roads[i], to_fx(x), to_fx(z)));
    return fx_to_float(best);
}

static const Spot *spot_at(const Ground *g, const DecorBuild *b, float x, float z)
{
    int i = (int)Clamp(roundf((x - b->x0) / (float)SPOT_STEP), 0.0f, (float)(SPOT_SIDE - 1));
    int j = (int)Clamp(roundf((z - b->z0) / (float)SPOT_STEP), 0.0f, (float)(SPOT_SIDE - 1));
    return &g->spots[j * SPOT_SIDE + i];
}

static bool inside_solid(u64 seed, const WorldProp *props, u32 n, float x, float z, float pad)
{
    if (pad > 0.0f && plots_near(seed, to_fx(x), to_fx(z), to_fx(pad))) return true;   /* a house, its yard or its eaves */
    for (u32 i = 0; i < n; ++i) {
        if (props[i].radius <= 0) continue;
        float r = fx_to_float(props[i].radius) + pad;
        float dx = x - fx_to_float(props[i].x), dz = z - fx_to_float(props[i].z);
        if (dx * dx + dz * dz < r * r) return true;
    }
    return false;
}

/* Within a foot of a wall as high as a man's chest: so not before a door. */
static bool under_wall(const DecorBuild *b, float x, float z)
{
    const fx top = world_block_top(b->seed, to_fx(x), to_fx(z));
    for (int k = 0; k < 4; ++k) {
        const float wx = x + (k == 0 ? 0.28f : k == 1 ? -0.28f : 0.0f), wz = z + (k == 2 ? 0.28f : k == 3 ? -0.28f : 0.0f);
        if (plots_solid(b->seed, v3fx(to_fx(wx), top + WORLD_BLOCK / 2, to_fx(wz))) &&
            plots_solid(b->seed, v3fx(to_fx(wx), top + 5 * WORLD_BLOCK + WORLD_BLOCK / 2, to_fx(wz)))) return true;
    }
    return false;
}

static bool is_kind(u16 k, PropKind a, PropKind b) { return k >= (u16)a && k <= (u16)b; }

/* A cascade's channel counts as river: no grass in it, stones on its bed.
 * So does a brook, its bed lined up with the river's edge: stones in it,
 * reeds along it. */
static float river_distance(u64 seed, float x, float z)
{
    if (world_in_cascade_channel(seed, to_fx(x), to_fx(z), 0)) return 0.0f;
    float rd = fx_to_float(world_river_distance(seed, to_fx(x), to_fx(z)));
    BrookSample b = world_brook(seed, to_fx(x), to_fx(z));
    if (b.strength > FX_RATIO(3, 10) && b.dist < WORLD_BROOK_OUTER + FX_INT(3))
        rd = fminf(rd, fx_to_float(WORLD_RIVER_HALF_WIDTH) - fx_to_float(WORLD_BROOK_HALF_WIDTH) + fx_to_float(b.dist));
    return rd;
}

/* Vosges / Schwarzwald borderland landmarks baked cleanly into chunk meshes. */
static void scatter_borderland(DecorBuild *b, const Ground *gr, const WorldProp *props, u32 np, DRng *r)
{
    static const Color SANDSTONE  = { 124, 102, 92, 255 };   /* pale pink-grey Vosges sandstone */
    static const Color STONE_DARK = { 78, 76, 74, 255 };
    static const Color OAK_WET    = { 68, 56, 44, 255 };
    static const Color OAK_LIGHT  = { 96, 78, 58, 255 };
    static const Color REED_ROOT  = { 54, 62, 40, 255 };
    static const Color REED_TIP   = { 112, 104, 68, 255 };
    static const Color BARK       = { 56, 46, 38, 255 };

    const float half_road  = fx_to_float(ROAD_HALF_WIDTH);
    const float half_river = fx_to_float(WORLD_RIVER_HALF_WIDTH);
    MeshBuild *fine = &b->fine, *coarse = &b->coarse;

    /* Riverbank reeds (Schilf) and mossy boulders. What carries a road across
     * a river is a building of blocks (bridges.h), never decor. */
    for (int j = 0; j < WORLD_CHUNK_METRES; j += 2) {
        for (int i = 0; i < WORLD_CHUNK_METRES; i += 2) {
            float x = b->x0 + (float)i + drng_range(r, 0.2f, 1.8f);
            float z = b->z0 + (float)j + drng_range(r, 0.2f, 1.8f);
            float rd = river_distance(b->seed, x, z);
            if (rd > half_river + 3.6f) continue;

            float road = road_distance(gr, x, z);
            if (road < half_road + 0.4f && rd < half_river + 1.8f) {
                /* a ford, or the water under a bridge: stones washed bare, no reeds */
                if (rd < half_river - 0.3f && drng_chance(r, 0.3f)) {
                    Place sp = { { x, decor_ground(b, x, z) - 0.08f, z }, drng_range(r, 0, 2.0f * PI), 0, 0 };
                    piece_model(coarse, b, PROP_ROCK_MEDIUM, sp, drng_range(r, 0.25f, 0.5f), (Color){ 116, 124, 118, 255 }, 0.0f);
                }
                continue;
            }

            if (rd >= half_river - 0.9f && rd <= half_river + 2.8f && drng_chance(r, 0.58f)) {
                Vector3 at = { x, decor_ground(b, x, z), z };
                piece_tuft(fine, r, at, 5 + drng_int(r, 4), drng_range(r, 0.65f, 1.35f), REED_ROOT, REED_TIP);
            }
            if (rd < half_river - 0.3f && drng_chance(r, 0.14f)) {
                Place mp = { { x, decor_ground(b, x, z) - 0.08f, z }, drng_range(r, 0, 2.0f * PI), 0, 0 };
                piece_model(coarse, b, PROP_ROCK_MEDIUM, mp, drng_range(r, 0.45f, 0.95f), (Color){ 116, 124, 118, 255 }, 0.0f);
            }
        }
    }

    /* Grenzsteine (mossy Vosges sandstone boundary stones) along riverbanks & roads. */
    for (int i = 0; i < 3; ++i) {
        float x = b->x0 + drng_range(r, 2.0f, 30.0f), z = b->z0 + drng_range(r, 2.0f, 30.0f);
        float rd = river_distance(b->seed, x, z);
        float road = road_distance(gr, x, z);
        bool near_border = (rd > half_river + 1.4f && rd < half_river + 6.5f)
                        || (road > half_road + 0.9f && road < half_road + 4.5f);
        if (!near_border || inside_solid(b->seed, props, np, x, z, 0.5f)) continue;
        Place gp = { { x, decor_ground(b, x, z) - 0.06f, z }, drng_range(r, 0, 2.0f * PI),
                     drng_range(r, -0.09f, 0.09f), drng_range(r, -0.09f, 0.09f) };
        piece_box(coarse, gp, (Vector3){ 0 }, 0.24f, 0.18f, 0.18f, 0.0f, STONE_DARK);
        piece_box(coarse, gp, (Vector3){ 0, 0.18f, 0 }, 0.17f, 0.13f, 0.72f, 0.0f, SANDSTONE);
        piece_box(coarse, gp, (Vector3){ 0, 0.88f, 0 }, 0.14f, 0.10f, 0.12f, 0.0f, (Color){ 156, 152, 146, 255 });
    }

    /* Stacked cordwood / firewood pile (Holzstapel) under a small bark shelter. */
    if (drng_chance(r, 0.45f)) {
        float x = b->x0 + drng_range(r, 4.0f, 28.0f), z = b->z0 + drng_range(r, 4.0f, 28.0f);
        float road = road_distance(gr, x, z);
        float rd = river_distance(b->seed, x, z);
        if (road > half_road + 1.2f && road < half_road + 9.0f && rd > half_river + 2.0f && !inside_solid(b->seed, props, np, x, z, 0.9f)) {
            Place wp = place_at((Vector3){ x, decor_ground(b, x, z) - 0.03f, z }, drng_range(r, 0, 2.0f * PI));
            for (int row = 0; row < 3; ++row) {
                for (int col = 0; col < 5; ++col) {
                    float off = -0.64f + (float)col * 0.32f;
                    Color lc = ColorLerp(OAK_WET, OAK_LIGHT, drng_f(r));
                    piece_box(coarse, wp, (Vector3){ off, 0.12f + (float)row * 0.24f, 0.0f }, 0.13f, 0.42f, 0.20f, 0.0f, lc);
                }
            }
            piece_box(coarse, wp, (Vector3){ 0.0f, 0.84f, 0.0f }, 0.96f, 0.52f, 0.06f, 0.0f, BARK);
        }
    }

    /* Quiet wayside stone cross (Wegkreuz) or timber signpost (Wegweiser) near roads. */
    if (drng_chance(r, 0.35f)) {
        float x = b->x0 + drng_range(r, 4.0f, 28.0f), z = b->z0 + drng_range(r, 4.0f, 28.0f);
        float road = road_distance(gr, x, z);
        float rd = river_distance(b->seed, x, z);
        if (road > half_road + 0.8f && road < half_road + 4.8f && rd > half_river + 1.5f && !inside_solid(b->seed, props, np, x, z, 0.6f)) {
            Place sp = { { x, decor_ground(b, x, z) - 0.05f, z }, drng_range(r, 0, 2.0f * PI),
                         drng_range(r, -0.06f, 0.06f), drng_range(r, -0.06f, 0.06f) };
            if (drng_chance(r, 0.5f)) {
                /* Wegkreuz: mossy sandstone cross */
                piece_box(coarse, sp, (Vector3){ 0 }, 0.28f, 0.28f, 0.26f, 0.0f, STONE_DARK);
                piece_box(coarse, sp, (Vector3){ 0, 0.26f, 0 }, 0.10f, 0.09f, 1.48f, 0.0f, SANDSTONE);
                piece_box(coarse, sp, (Vector3){ 0, 1.24f, 0 }, 0.42f, 0.09f, 0.14f, 0.0f, SANDSTONE);
            } else {
                /* Wegweiser: crooked border signpost */
                piece_box(coarse, sp, (Vector3){ 0 }, 0.07f, 0.07f, 1.85f, 0.0f, OAK_WET);
                piece_box(coarse, sp, (Vector3){ 0.34f, 1.58f, 0.02f }, 0.38f, 0.03f, 0.16f, 0.0f, OAK_LIGHT);
                piece_box(coarse, sp, (Vector3){ -0.30f, 1.34f, -0.02f }, 0.32f, 0.03f, 0.14f, 0.0f, OAK_LIGHT);
            }
        }
    }
}

/* ------------------------------------------------------------ the scatter */

static Color grass_tip(DRng *r, const Spot *s)
{
    static const Color FRESH = { 104, 126, 60, 255 }, DRY = { 140, 128, 72, 255 }, SHADE = { 70, 96, 50, 255 };
    Color c = ColorLerp(ColorLerp(FRESH, DRY, drng_f(r) * 0.6f), SHADE, drng_f(r) * 0.5f);
    if (s->corruption != CORRUPTION_NONE) c = ColorLerp(c, corruption_color((Corruption)s->corruption, false), 0.75f * s->rot);
    return c;
}

static void scatter_chunk(DecorBuild *b, const Ground *gr, const WorldProp *props, u32 np)
{
    DRng r = { decor_hash(b->seed, b->cx, b->cz, 0xDEC0u) };
    const float half_road = fx_to_float(ROAD_HALF_WIDTH);
    static const Color ROOT = { 36, 46, 26, 255 };
    static const Color AUTUMN[5] = { { 124, 60, 30, 255 }, { 142, 104, 42, 255 }, { 86, 60, 36, 255 },
                                     { 150, 126, 60, 255 }, { 104, 44, 32, 255 } };
    static const Color NEEDLES = { 98, 68, 42, 255 };
    static const Color TWIG = { 70, 54, 40, 255 };
    MeshBuild *fine = &b->fine, *coarse = &b->coarse;
    bool spawn = b->cx >= -1 && b->cx <= 0 && b->cz >= -1 && b->cz <= 0;

    /* grass: thick in the open, thin under the trees, in clumps */
    for (int j = 0; j < WORLD_CHUNK_METRES; ++j) {
        for (int i = 0; i < WORLD_CHUNK_METRES; ++i) {
            float x = b->x0 + (float)i + drng_f(&r), z = b->z0 + (float)j + drng_f(&r);
            float roll = drng_f(&r);
            const Spot *s = spot_at(gr, b, x, z);
            float open = 1.0f - (s->density - 0.25f) / 0.6f;
            float clump = 0.5f + 0.5f * sinf(x * 0.37f + 2.0f * sinf(z * 0.21f)) * sinf(z * 0.33f + 1.7f * sinf(x * 0.19f));
            float p = (0.2f + 0.7f * open) * (0.3f + 1.1f * clump);
            if (spawn) p *= 1.4f;
            if (roll >= p || roll >= p * footing(b, x, z)) continue;
            float road = road_distance(gr, x, z);
            if (road < half_road - 0.4f || (road < half_road + 0.6f && drng_chance(&r, 0.6f))) continue;
            if (river_distance(b->seed, x, z) < fx_to_float(WORLD_RIVER_HALF_WIDTH) + 0.3f) continue;
            if (inside_solid(b->seed, props, np, x, z, -0.1f)) continue;
            Vector3 at = { x, decor_ground(b, x, z), z };
            float h = 0.25f + 0.35f * clump * drng_range(&r, 0.6f, 1.2f);
            piece_tuft(fine, &r, at, 6 + drng_int(&r, 4), h, ROOT, grass_tip(&r, s));
        }
    }

    /* along walls, where no foot and no scythe comes: a fringe of tall grass */
    DRng fringe = { decor_hash(b->seed, b->cx, b->cz, 0xFEE7u) };
    for (int j = 0; j < WORLD_CHUNK_METRES; ++j)
        for (int i = 0; i < WORLD_CHUNK_METRES; ++i) {
            if (!plots_near(b->seed, to_fx(b->x0 + (float)i + 0.5f), to_fx(b->z0 + (float)j + 0.5f), FX_ONE)) continue;
            for (int k = 0; k < 7; ++k) {
                const float x = b->x0 + (float)i + drng_f(&fringe), z = b->z0 + (float)j + drng_f(&fringe), tall = drng_range(&fringe, 0.16f, 0.42f);
                if (!under_wall(b, x, z) || footing(b, x, z) < 0.5f || road_distance(gr, x, z) < half_road - 0.4f) continue;
                piece_tuft(fine, &fringe, (Vector3){ x, decor_ground(b, x, z), z }, 4 + drng_int(&fringe, 4), tall, ROOT, grass_tip(&fringe, spot_at(gr, b, x, z)));
            }
        }

    /* around every tree: its fallen leaves or needles, ferns in its shade,
     * a few caps at its foot */
    u32 ferns = 0;
    for (u32 t = 0; t < np; ++t) {
        const WorldProp *w = &props[t];
        if (!is_kind(w->kind, PROP_TREE_OAK_A, PROP_TREE_DEAD_B)) continue;
        float tx = fx_to_float(w->x), tz = fx_to_float(w->z);
        bool broadleaf = is_kind(w->kind, PROP_TREE_OAK_A, PROP_TREE_BEECH_B);
        bool dead = is_kind(w->kind, PROP_TREE_DEAD_A, PROP_TREE_DEAD_B);
        const Spot *s = spot_at(gr, b, tx, tz);
        int leaves = broadleaf ? 14 + drng_int(&r, 10) : dead ? 3 : 8;
        for (int i = 0; i < leaves; ++i) {
            float a = drng_range(&r, 0.0f, 2.0f * PI), d = drng_range(&r, 0.4f, broadleaf ? 3.8f : 2.2f);
            float x = tx + cosf(a) * d, z = tz + sinf(a) * d;
            if (road_distance(gr, x, z) < half_road || footing(b, x, z) < 0.3f) continue;
            Color c = broadleaf ? AUTUMN[drng_int(&r, 5)] : NEEDLES;
            if (s->corruption != CORRUPTION_NONE) c = ColorLerp(c, (Color){ 50, 46, 44, 255 }, 0.6f * s->rot);
            piece_leaf(fine, &r, (Vector3){ x, decor_ground(b, x, z), z }, broadleaf ? drng_range(&r, 0.07f, 0.12f) : 0.06f, c);
        }
        if (!dead && ferns < 26 && drng_chance(&r, 0.5f * (1.0f - s->rot))) {
            int n = 1 + drng_int(&r, 3);
            for (int i = 0; i < n; ++i, ++ferns) {
                float a = drng_range(&r, 0.0f, 2.0f * PI), d = drng_range(&r, 1.0f, 2.6f);
                float x = tx + cosf(a) * d, z = tz + sinf(a) * d;
                if (road_distance(gr, x, z) < half_road + 0.5f || inside_solid(b->seed, props, np, x, z, 0.2f) || footing(b, x, z) < 0.5f) continue;
                PropKind k = drng_chance(&r, 0.5f) ? PROP_FERN_A : PROP_FERN_B;
                piece_model(coarse, b, k, place_at((Vector3){ x, decor_ground(b, x, z) - 0.02f, z }, drng_range(&r, 0.0f, 2.0f * PI)),
                            drng_range(&r, 0.8f, 1.3f), WHITE, 0.6f);
            }
        }
        if (drng_chance(&r, dead ? 0.35f : 0.12f)) {
            /* caps cluster at the foot of the trunk */
            float a = drng_range(&r, 0.0f, 2.0f * PI), d = fx_to_float(w->radius) + drng_range(&r, 0.15f, 0.6f);
            float cx = tx + cosf(a) * d, cz = tz + sinf(a) * d;
            bool glow = s->rot > 0.2f || drng_chance(&r, 0.15f);
            PropKind k = glow ? PROP_MUSHROOM_GLOW : drng_chance(&r, 0.5f) ? PROP_MUSHROOM_FLY_AGARIC : PROP_MUSHROOM_BOLETE;
            int n = 2 + drng_int(&r, 4);
            for (int i = 0; i < n; ++i) {
                float x = cx + drng_range(&r, -0.35f, 0.35f), z = cz + drng_range(&r, -0.35f, 0.35f);
                piece_model(fine, b, k, place_at((Vector3){ x, decor_ground(b, x, z) - 0.02f, z }, drng_range(&r, 0.0f, 2.0f * PI)),
                            drng_range(&r, 0.5f, 1.1f), WHITE, 0.0f);
            }
            if (glow) decor_add_light(b, (Vector3){ cx, decor_ground(b, cx, cz) + 0.25f, cz },
                                      (Color){ 90, 220, 200, 255 }, 0.45f, LIGHT_GLOW);
        }
    }

    /* twigs, pebbles, a fallen branch here and there */
    for (int i = 0; i < 28; ++i) {
        float x = b->x0 + drng_range(&r, 0.0f, 32.0f), z = b->z0 + drng_range(&r, 0.0f, 32.0f);
        if (road_distance(gr, x, z) < half_road - 0.6f || footing(b, x, z) < 0.3f) continue;
        Place p = { { x, decor_ground(b, x, z) - 0.005f, z }, drng_range(&r, 0.0f, 2.0f * PI), 0.0f, drng_range(&r, -0.1f, 0.1f) };
        if (i % 3 == 0)
            piece_model(fine, b, PROP_ROCK_SMALL, p, drng_range(&r, 0.3f, 0.7f), (Color){ 150, 150, 150, 255 }, 0.0f);
        else
            piece_box(fine, p, (Vector3){ 0 }, 0.014f, drng_range(&r, 0.15f, 0.35f), 0.03f, 1.0f, ColorBrightness(TWIG, drng_range(&r, -0.2f, 0.2f)));
    }
    for (int i = 0; i < 5; ++i) {
        float x = b->x0 + drng_range(&r, 0.0f, 32.0f), z = b->z0 + drng_range(&r, 0.0f, 32.0f);
        if (road_distance(gr, x, z) < half_road + 0.5f || inside_solid(b->seed, props, np, x, z, 0.3f) || footing(b, x, z) < 0.5f) continue;
        PropKind k = i < 3 ? PROP_BRANCH_FALLEN : (drng_chance(&r, 0.5f) ? PROP_BUSH_B : PROP_BRAMBLE);
        if (i >= 3 && x * x + z * z < 100.0f) continue;   /* the settlers' camp stays open */
        piece_model(coarse, b, k, place_at((Vector3){ x, decor_ground(b, x, z) - 0.03f, z }, drng_range(&r, 0.0f, 2.0f * PI)),
                    drng_range(&r, 0.7f, 1.1f), WHITE, k == PROP_BRANCH_FALLEN ? 0.0f : 0.25f);
    }

    /* old bones: rare in the woods, everywhere where the land has rotted */
    const Spot *mid = spot_at(gr, b, b->x0 + 16.0f, b->z0 + 16.0f);
    int heaps = (drng_chance(&r, 0.25f) ? 1 : 0) + (int)(mid->rot * 4.0f);
    for (int i = 0; i < heaps; ++i) {
        float x = b->x0 + drng_range(&r, 2.0f, 30.0f), z = b->z0 + drng_range(&r, 2.0f, 30.0f);
        if (road_distance(gr, x, z) < half_road + 0.5f || spawn) continue;
        piece_bone_scatter(fine, b, &r, x, z, drng_range(&r, 0.6f, 1.4f), 3 + drng_int(&r, 5));
    }

    scatter_borderland(b, gr, props, np, &r);

    /* fireflies over healthy ground; the rotten woods have their own motes */
    int flies = mid->corruption == CORRUPTION_NONE ? 3 + drng_int(&r, 4) : 0;
    for (int i = 0; i < flies; ++i) {
        float x = b->x0 + drng_range(&r, 0.0f, 32.0f), z = b->z0 + drng_range(&r, 0.0f, 32.0f);
        decor_add_light(b, (Vector3){ x, decor_ground(b, x, z) + drng_range(&r, 0.6f, 2.0f), z },
                        (Color){ 200, 255, 120, 255 }, 0.22f, LIGHT_FIREFLY);
    }
}

/* ---------------------------------------------------------------- caching */

static DecorChunk *find_chunk(Decor *d, i32 cx, i32 cz)
{
    for (int i = 0; i < DECOR_SLOTS; ++i)
        if (d->slots[i].used && d->slots[i].cx == cx && d->slots[i].cz == cz) return &d->slots[i];
    return NULL;
}

static DecorChunk *free_slot(Decor *d)
{
    DecorChunk *oldest = &d->slots[0];
    for (int i = 0; i < DECOR_SLOTS; ++i) {
        DecorChunk *s = &d->slots[i];
        if (!s->used) return s;
        if (s->last_frame < oldest->last_frame) oldest = s;
    }
    free_chunk(oldest);
    return oldest;
}

/* One chunk's bake: its inputs, the scratch it needs, and the meshes it
 * grows. Allocated per bake so any thread can own it. */
typedef struct DecorJob {
    Decor      *decor;
    u32         gen;
    DecorBuild  build;
    Mesh        fine, coarse;        /* the build's meshes, ready to upload */
    Ground      ground;
    WorldProp   props[WORLD_MAX_PROPS_PER_CHUNK];
} DecorJob;

static DecorJob *new_job(Decor *d, u64 seed, i32 cx, i32 cz)
{
    DecorJob *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    j->decor = d;
    j->gen = d->gen;
    DecorBuild *b = &j->build;
    b->seed = seed;
    b->cx = cx;
    b->cz = cz;
    b->x0 = (float)(cx * WORLD_CHUNK_METRES);
    b->z0 = (float)(cz * WORLD_CHUNK_METRES);
    b->models = d->props;
    b->loaded = d->prop_loaded;
    return j;
}

/* The CPU half: scatter and grow the meshes. Reads only the seed, the world.h
 * functions and the forest models' vertex arrays, so it may run on a worker;
 * 'glades' must belong to the calling thread. */
static void bake_chunk(DecorJob *j, GladeCache *glades)
{
    DecorBuild *b = &j->build;
    u64 seed = b->seed;
    b->glades = glades;
    for (int jj = 0; jj < DECOR_GRID_SIDE; ++jj)
        for (int i = 0; i < DECOR_GRID_SIDE; ++i)
            b->height[jj * DECOR_GRID_SIDE + i] = world_render_height(seed, b->x0 - (float)DECOR_GRID_MARGIN + (float)(i * DECOR_GRID_STEP),
                                                                             b->z0 - (float)DECOR_GRID_MARGIN + (float)(jj * DECOR_GRID_STEP));

    Ground *ground = &j->ground;
    ground->road_count = world_roads_near(seed, world_site_cell(to_fx(b->x0)), world_site_cell(to_fx(b->z0)), ground->roads, ROAD_MAX_NEAR);
    for (int jj = 0; jj < SPOT_SIDE; ++jj)
        for (int i = 0; i < SPOT_SIDE; ++i) {
            fx x = to_fx(b->x0 + (float)(i * SPOT_STEP)), z = to_fx(b->z0 + (float)(jj * SPOT_STEP));
            CorruptionSample cs = world_corruption(seed, x, z);
            Spot *s = &ground->spots[jj * SPOT_SIDE + i];
            s->density = fx_to_float(world_forest_density(seed, x, z));
            s->corruption = cs.kind;
            s->rot = cs.kind == CORRUPTION_NONE ? 0.0f : fx_to_float(cs.strength);
        }

    u32 np = world_chunk_props(seed, b->cx, b->cz, j->props, WORLD_MAX_PROPS_PER_CHUNK);
    scatter_chunk(b, ground, j->props, np);
    glades_build(b);
    b->glades = NULL;
    j->fine = mb_take_mesh(&b->fine);
    j->coarse = mb_take_mesh(&b->coarse);
}

static void discard_job(DecorJob *j)
{
    mb_free_mesh(&j->fine);
    mb_free_mesh(&j->coarse);
    free(j);
}

static BoundingBox swaying_bounds(const Mesh *m)
{
    if (m->vertexCount == 0) return (BoundingBox){ 0 };
    BoundingBox b = GetMeshBoundingBox(*m);
    const Vector3 sway = { 0.2f, 0.0f, 0.2f };
    return (BoundingBox){ Vector3Subtract(b.min, sway), Vector3Add(b.max, sway) };
}

/* The GPU half, main thread only: upload the meshes into a cache slot. */
static DecorChunk *install_chunk(Decor *d, DecorJob *j)
{
    DecorBuild *b = &j->build;
    DecorChunk *c = find_chunk(d, b->cx, b->cz);
    if (c) { discard_job(j); return c; }   /* baked inline meanwhile */
    c = free_slot(d);
    c->used = true;
    c->cx = b->cx;
    c->cz = b->cz;
    c->last_frame = d->frame;
    c->fine_box = swaying_bounds(&j->fine);
    c->coarse_box = swaying_bounds(&j->coarse);
    c->fine = mb_upload_static(&j->fine, d->shader);
    c->coarse = mb_upload_static(&j->coarse, d->shader);
    if (d->grit.id > 0) {
        if (c->fine.meshCount)   c->fine.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = d->grit;
        if (c->coarse.meshCount) c->coarse.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = d->grit;
    }
    c->light_count = b->light_count;
    memcpy(c->lights, b->lights, sizeof(DecorLight) * b->light_count);
    free(j);
    return c;
}

static int find_baking(const Decor *d, i32 cx, i32 cz)
{
    for (int i = 0; i < d->baking_count; ++i)
        if (d->baking[i][0] == cx && d->baking[i][1] == cz) return i;
    return -1;
}

static void bake_job_run(void *data, int worker)
{
    DecorJob *j = (DecorJob *)data;
    bake_chunk(j, &j->decor->glades[worker]);
}

/* Main thread, from jobs_collect. */
static void bake_job_done(void *data)
{
    DecorJob *j = (DecorJob *)data;
    Decor *d = j->decor;
    if (j->gen != d->gen) { discard_job(j); return; }
    int i = find_baking(d, j->build.cx, j->build.cz);
    if (i >= 0) {
        d->baking[i][0] = d->baking[d->baking_count - 1][0];
        d->baking[i][1] = d->baking[d->baking_count - 1][1];
        d->baking_count--;
    }
    install_chunk(d, j);
}

/* Bakes and uploads at once, on this thread. */
static DecorChunk *build_chunk_now(Decor *d, u64 seed, i32 cx, i32 cz)
{
    DecorJob *j = new_job(d, seed, cx, cz);
    if (!j) return NULL;
    bake_chunk(j, &d->glades[JOBS_MAX_WORKERS]);
    return install_chunk(d, j);
}

/* Hands a chunk to the job pool; nearer rings first, each just after its terrain. */
static void queue_chunk(Decor *d, u64 seed, i32 cx, i32 cz, int ring)
{
    if (d->baking_count >= DECOR_JOBS || find_baking(d, cx, cz) >= 0) return;
    DecorJob *j = new_job(d, seed, cx, cz);
    if (!j) return;
    if (!jobs_submit(d->jobs, 2 * ring + 1, bake_job_run, bake_job_done, j)) { free(j); return; }
    d->baking[d->baking_count][0] = cx;
    d->baking[d->baking_count][1] = cz;
    d->baking_count++;
}

/* Distance from the camera to the nearest point of a chunk, on the ground plane. */
static float chunk_distance(i32 cx, i32 cz, Vector3 eye)
{
    float x0 = (float)(cx * WORLD_CHUNK_METRES), z0 = (float)(cz * WORLD_CHUNK_METRES);
    float dx = fmaxf(fmaxf(x0 - eye.x, eye.x - (x0 + WORLD_CHUNK_METRES)), 0.0f);
    float dz = fmaxf(fmaxf(z0 - eye.z, eye.z - (z0 + WORLD_CHUNK_METRES)), 0.0f);
    return sqrtf(dx * dx + dz * dz);
}

/* True if the whole chunk lies behind the camera. */
static bool chunk_behind(i32 cx, i32 cz, Camera3D cam)
{
    Vector3 look = Vector3Subtract(cam.target, cam.position);
    for (int k = 0; k < 4; ++k) {
        float x = (float)((cx + (k & 1)) * WORLD_CHUNK_METRES), z = (float)((cz + (k >> 1)) * WORLD_CHUNK_METRES);
        if ((x - cam.position.x) * look.x + (z - cam.position.z) * look.z > 0.0f) return false;
    }
    return true;
}

void decor_forget(Decor *d)
{
    for (int i = 0; i < DECOR_SLOTS; ++i) free_chunk(&d->slots[i]);
    d->gen++;
    d->baking_count = 0;
}

void decor_draw(Decor *d, u64 seed, Camera3D cam, const Culler *culler)
{
    if (d->seed != seed) {
        decor_forget(d);
        d->seed = seed;
    }
    d->frame++;
    d->stream_ms = 0.0f;
    float view[3] = { cam.position.x, cam.position.y, cam.position.z }, time = (float)GetTime();
    SetShaderValue(d->shader, d->loc_view, view, SHADER_UNIFORM_VEC3);
    const float small = voxel_look() ? 1.0f : 0.0f;
    SetShaderValue(d->shader, d->loc_small, &small, SHADER_UNIFORM_FLOAT);
    SetShaderValue(d->shader, d->loc_time, &time, SHADER_UNIFORM_FLOAT);

    i32 ccx = (i32)floorf(cam.target.x / (float)WORLD_CHUNK_METRES);
    i32 ccz = (i32)floorf(cam.target.z / (float)WORLD_CHUNK_METRES);
    int builds = DECOR_BUILDS;
    for (int ring = 0; ring <= DECOR_VIEW; ++ring) {
        for (i32 dz = -ring; dz <= ring; ++dz) {
            for (i32 dx = -ring; dx <= ring; ++dx) {
                if (abs(dx) != ring && abs(dz) != ring) continue;
                i32 cx = ccx + dx, cz = ccz + dz;
                DecorChunk *c = find_chunk(d, cx, cz);
                if (!c) {
                    /* the chunk under the camera at once; the rest on the job pool, or
                     * without one the far ring a chunk per frame */
                    if (ring > 0 && d->jobs) { queue_chunk(d, seed, cx, cz, ring); continue; }
                    if (ring > 1 && builds <= 0) continue;
                    --builds;
                    double t0 = GetTime();
                    c = build_chunk_now(d, seed, cx, cz);
                    d->stream_ms += (float)((GetTime() - t0) * 1000.0);
                    if (!c) continue;
                }
                c->last_frame = d->frame;
                float dist = chunk_distance(cx, cz, cam.position);
                if (dist > d->fog_end || (dist > 8.0f && chunk_behind(cx, cz, cam))) continue;
                if (c->coarse.meshCount && culler_sees(culler, c->coarse_box)) DrawModel(c->coarse, (Vector3){ 0 }, 1.0f, WHITE);
                if (c->fine.meshCount && dist < FINE_DISTANCE && culler_sees(culler, c->fine_box)) DrawModel(c->fine, (Vector3){ 0 }, 1.0f, WHITE);
            }
        }
    }
}

void decor_draw_baked(Decor *d, u64 seed, Camera3D cam, const Culler *culler)
{
    if (d->seed != seed) return;
    float view[3] = { cam.position.x, cam.position.y, cam.position.z }, time = (float)GetTime();
    SetShaderValue(d->shader, d->loc_view, view, SHADER_UNIFORM_VEC3);
    const float small = voxel_look() ? 1.0f : 0.0f;
    SetShaderValue(d->shader, d->loc_small, &small, SHADER_UNIFORM_FLOAT);
    SetShaderValue(d->shader, d->loc_time, &time, SHADER_UNIFORM_FLOAT);
    for (int i = 0; i < DECOR_SLOTS; ++i) {
        const DecorChunk *c = &d->slots[i];
        if (!c->used || c->last_frame != d->frame || !c->coarse.meshCount) continue;
        if (culler_sees(culler, c->coarse_box)) DrawModel(c->coarse, (Vector3){ 0 }, 1.0f, WHITE);
    }
}

float decor_stream_ms(const Decor *d) { return d->stream_ms; }

int decor_missing(Decor *d, Camera3D cam)
{
    i32 ccx = (i32)floorf(cam.target.x / (float)WORLD_CHUNK_METRES);
    i32 ccz = (i32)floorf(cam.target.z / (float)WORLD_CHUNK_METRES);
    int missing = 0;
    for (i32 dz = -DECOR_VIEW; dz <= DECOR_VIEW; ++dz)
        for (i32 dx = -DECOR_VIEW; dx <= DECOR_VIEW; ++dx)
            if (!find_chunk(d, ccx + dx, ccz + dz)) ++missing;
    return missing;
}

/* ------------------------------------------------------------------ glow */

static void glow(const Decor *d, Camera3D cam, Vector3 p, float size, Color c, float strength)
{
    float dist = Vector3Distance(p, cam.position);
    float fade = 1.0f - world_render_fog_amount(dist);
    if (fade <= 0.0f || strength <= 0.0f) return;
    DrawBillboard(cam, d->dot, p, size, ColorAlpha(c, Clamp(strength * fade, 0.0f, 1.0f)));
}

/* A pool of light lying on the ground. */
static void ground_glow(const Decor *d, Vector3 p, float radius, Color c)
{
    rlSetTexture(d->dot.id);
    rlBegin(RL_QUADS);
    rlColor4ub(c.r, c.g, c.b, c.a);
    rlNormal3f(0, 1, 0);
    rlTexCoord2f(0, 0); rlVertex3f(p.x - radius, p.y, p.z - radius);
    rlTexCoord2f(0, 1); rlVertex3f(p.x - radius, p.y, p.z + radius);
    rlTexCoord2f(1, 1); rlVertex3f(p.x + radius, p.y, p.z + radius);
    rlTexCoord2f(1, 0); rlVertex3f(p.x + radius, p.y, p.z - radius);
    rlEnd();
    rlSetTexture(0);
}

static float frac(float v) { return v - floorf(v); }

static void draw_light(const Decor *d, const DecorLight *l, Camera3D cam, float t)
{
    float ph = l->phase;
    switch ((DecorLightKind)l->kind) {
    case LIGHT_FIRE: {
        float flicker = 0.8f + 0.12f * sinf(t * 11.0f + ph) + 0.08f * sinf(t * 23.0f + ph * 2.0f);
        ground_glow(d, (Vector3){ l->pos.x, l->pos.y - 0.12f, l->pos.z }, 4.5f * l->size * flicker, ColorAlpha(l->color, 0.6f));
        glow(d, cam, (Vector3){ l->pos.x, l->pos.y + 0.3f, l->pos.z }, 4.5f * l->size * flicker, l->color, 0.45f);
        for (int i = 0; i < 4; ++i) {   /* tongues of flame, rising and shrinking */
            float k = frac(t * 1.6f + (float)i * 0.25f + ph);
            Vector3 p = { l->pos.x + 0.08f * sinf(t * 5.0f + (float)i * 2.0f), l->pos.y + k * 0.6f, l->pos.z + 0.08f * cosf(t * 4.0f + (float)i) };
            glow(d, cam, p, (1.1f - 0.7f * k) * l->size, ColorLerp((Color){ 255, 220, 120, 255 }, l->color, k), 1.0f - k);
        }
        for (int i = 0; i < 7; ++i) {   /* embers */
            float k = frac(t * 0.45f + (float)i / 7.0f + ph);
            float a = (float)i * 2.4f + t * 0.7f;
            Vector3 p = { l->pos.x + sinf(a) * 0.3f * k, l->pos.y + 0.2f + k * 2.4f, l->pos.z + cosf(a) * 0.3f * k };
            glow(d, cam, p, 0.07f, (Color){ 255, 170, 70, 255 }, 1.0f - k);
        }
        break;
    }
    case LIGHT_CANDLE: {
        float flicker = 0.85f + 0.15f * sinf(t * 9.0f + ph) * sinf(t * 5.3f + ph);
        glow(d, cam, l->pos, 1.6f * l->size * flicker, l->color, 0.45f);
        glow(d, cam, l->pos, 0.3f * l->size, (Color){ 255, 240, 200, 255 }, 0.9f);
        break;
    }
    case LIGHT_GLOW: {
        float pulse = 0.6f + 0.4f * sinf(t * 1.3f + ph);
        glow(d, cam, l->pos, 2.2f * l->size, l->color, 0.45f * pulse);
        break;
    }
    case LIGHT_SPIRIT: {
        Vector3 p = { l->pos.x + 0.3f * sinf(t * 0.7f + ph), l->pos.y + 0.25f * sinf(t * 1.1f + ph), l->pos.z + 0.3f * cosf(t * 0.6f + ph) };
        float pulse = 0.55f + 0.45f * sinf(t * 2.3f + ph);
        glow(d, cam, p, 2.2f * l->size, l->color, 0.3f * pulse);
        glow(d, cam, p, 0.35f * l->size, WHITE, 0.6f * pulse);
        for (int i = 0; i < 3; ++i) {
            float a = t * 1.4f + (float)i * 2.09f + ph;
            Vector3 m = { p.x + sinf(a) * 0.7f * l->size, p.y + 0.3f * sinf(a * 1.7f), p.z + cosf(a) * 0.7f * l->size };
            glow(d, cam, m, 0.12f, l->color, 0.8f);
        }
        break;
    }
    case LIGHT_FIREFLY: {
        Vector3 p = { l->pos.x + 1.6f * sinf(t * 0.31f + ph * 3.0f), l->pos.y + 0.5f * sinf(t * 0.73f + ph),
                      l->pos.z + 1.6f * cosf(t * 0.27f + ph * 2.0f) };
        float blink = d->night * powf(fmaxf(sinf(t * 1.1f + ph * 5.0f), 0.0f), 3.0f);
        glow(d, cam, p, 0.5f, l->color, 0.5f * blink);
        glow(d, cam, p, 0.08f, (Color){ 240, 255, 200, 255 }, blink);
        break;
    }
    }
}

void decor_draw_glow(Decor *d, Camera3D cam)
{
    float t = (float)GetTime();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    for (int i = 0; i < DECOR_SLOTS; ++i) {
        const DecorChunk *c = &d->slots[i];
        if (!c->used || c->last_frame != d->frame) continue;
        if (chunk_distance(c->cx, c->cz, cam.position) > d->fog_end) continue;
        for (u32 k = 0; k < c->light_count; ++k) draw_light(d, &c->lights[k], cam, t);
    }
    EndBlendMode();
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}
