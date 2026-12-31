/* scar_render.c - see scar_render.h. */
#include "scar_render.h"
#include "../world/scar.h"
#include "../world/world.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>
#include <string.h>

#define TILE        512
#define TILES_X     3
#define TILES_Z     2
#define TILE_HALF   100.0f    /* metres from the heart to a tile's edge; the 200.0 of SCAR_GLSL */
#define STRIP       32        /* rows painted by one job */
#define STRIPS      (TILE / STRIP)
#define HALO        3.0f      /* metres of glow beside a vein */
#define ATLAS_UNIT  7         /* no material map of ours uses it */
#define MAX_SHADERS 4
#define PRIO_SCAR   3         /* after the chunks underfoot, before the far forest */

typedef struct Look { Vector3 hot, rim; const char *banner; } Look;

static const Look LOOKS[SCAR_RENDER_MAX] = {
    { { 0.93f, 0.95f, 0.80f }, { 0.56f, 0.62f, 0.48f }, "The land above the crypt splits, white as bone" },
    { { 1.00f, 0.82f, 0.42f }, { 0.58f, 0.36f, 0.07f }, "The king's last ember runs through the earth" },
    { { 0.40f, 0.78f, 1.00f }, { 0.04f, 0.24f, 0.78f }, "Black water breaks through the banks" },
    { { 0.80f, 1.00f, 0.35f }, { 0.16f, 0.62f, 0.10f }, "Where the Rot Mother fell, the ground festers" },
    { { 0.85f, 0.45f, 1.00f }, { 0.40f, 0.06f, 0.95f }, "The Crone's storm goes on under the earth" },
    { { 1.00f, 0.42f, 0.08f }, { 0.80f, 0.13f, 0.02f }, "The old troll's blood sets the roots on fire" },
};

typedef struct Tile {
    bool used;
    u64  seed;
    i32  subtype;
    fx   x, z;
    u32  painting;    /* counts up with every new scar, so strips of the last one are thrown away */
    u32  asked;       /* bit per strip handed to the pool */
    u32  ready;       /* strips on the GPU */
} Tile;

typedef struct ScarShader { Shader shader; int count, mode, time, at, hot, rim; } ScarShader;

struct ScarRender {
    JobPool   *jobs;
    Texture2D  atlas;
    Tile       tile[SCAR_RENDER_MAX];
    ScarShader shader[MAX_SHADERS];
    int        shader_count;
};

typedef struct Strip {
    ScarRender *owner;
    int         tile, row;
    u32         painting;
    u64         seed;
    WorldChange scar;
    u8          pixel[STRIP * TILE][4];   /* core, halo, path, area */
} Strip;

/* --------------------------------------------------------------- painting */

static float metre(int texel) { return ((float)texel + 0.5f) * (2.0f * TILE_HALF / TILE) - TILE_HALF; }
static int   texel(float metres) { return (int)floorf((metres + TILE_HALF) * (TILE / (2.0f * TILE_HALF))); }

static void paint_vein(Strip *s, const ScarVein *v, float *nearest)
{
    Vector2 a = { fx_to_float(v->x0), fx_to_float(v->z0) }, b = { fx_to_float(v->x1), fx_to_float(v->z1) };
    float wide = fx_to_float(v->half_width), reach = wide + HALO + 0.5f;
    float path0 = fx_to_float(v->path0), path1 = fx_to_float(v->path1);
    int i0 = PG_MAX(texel(fminf(a.x, b.x) - reach), 0), i1 = PG_MIN(texel(fmaxf(a.x, b.x) + reach), TILE - 1);
    int j0 = PG_MAX(texel(fminf(a.y, b.y) - reach), s->row), j1 = PG_MIN(texel(fmaxf(a.y, b.y) + reach), s->row + STRIP - 1);
    Vector2 along = Vector2Subtract(b, a);
    float inv_len2 = 1.0f / (Vector2LengthSqr(along) + 1e-6f);
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            Vector2 p = Vector2Subtract((Vector2){ metre(i), metre(j) }, a);
            float t = Clamp(Vector2DotProduct(p, along) * inv_len2, 0.0f, 1.0f);
            float d = Vector2Distance(p, Vector2Scale(along, t));
            float core = Clamp(1.0f - d / wide, 0.0f, 1.0f);
            float halo = Clamp(1.0f - (d - wide * 0.5f) / HALO, 0.0f, 1.0f) * fminf(1.0f, wide / 0.8f);
            int k = (j - s->row) * TILE + i;
            u8 *q = s->pixel[k];
            q[0] = PG_MAX(q[0], (u8)(core * 255.0f));
            q[1] = PG_MAX(q[1], (u8)(halo * halo * 255.0f));
            if (d - wide < nearest[k]) { nearest[k] = d - wide; q[2] = (u8)(Lerp(path0, path1, t) * 255.0f); }
        }
}

static void paint_strip(void *data, int worker)
{
    (void)worker;
    Strip *s = data;
    float *nearest = malloc(STRIP * TILE * sizeof *nearest);
    if (!nearest) return;
    for (int j = 0; j < STRIP; ++j)
        for (int i = 0; i < TILE; ++i) {
            float x = metre(i), z = metre(s->row + j), away = sqrtf(x * x + z * z);
            u8 *q = s->pixel[j * TILE + i];
            float pool = Clamp((1.0f - away / 8.0f) * 1.6f, 0.0f, 1.0f);    /* the heart itself */
            q[0] = q[1] = (u8)(pool * 255.0f);
            q[2] = (u8)(pool > 0.0f ? 0.0f : Clamp(away / fx_to_float(SCAR_RADIUS), 0.0f, 1.0f) * 255.0f);
            q[3] = (u8)(fx_to_float(scar_area(s->seed, &s->scar, s->scar.x + (fx)(x * FX_ONE), s->scar.z + (fx)(z * FX_ONE))) * 255.0f);
            nearest[j * TILE + i] = pool > 0.0f ? -1000.0f : 8.0f;
        }
    const ScarTree *tree = scar_tree(s->seed, &s->scar);
    for (u32 i = 0; i < tree->count; ++i) paint_vein(s, &tree->vein[i], nearest);
    free(nearest);
}

static void strip_done(void *data)
{
    Strip *s = data;
    Tile *t = &s->owner->tile[s->tile];
    if (t->used && t->painting == s->painting) {
        Rectangle at = { (float)(s->tile % TILES_X * TILE), (float)(s->tile / TILES_X * TILE + s->row), TILE, STRIP };
        UpdateTextureRec(s->owner->atlas, at, s->pixel);
        t->ready++;
    }
    free(s);
}

static void ask_strips(ScarRender *r, int index, u64 seed, const WorldChange *scar)
{
    Tile *t = &r->tile[index];
    for (int i = 0; i < STRIPS; ++i) {
        if (t->asked & (1u << i)) continue;
        Strip *s = calloc(1, sizeof *s);
        if (!s) return;
        s->owner = r;
        s->tile = index;
        s->row = i * STRIP;
        s->painting = t->painting;
        s->seed = seed;
        s->scar = *scar;
        if (r->jobs && !jobs_submit(r->jobs, PRIO_SCAR, paint_strip, strip_done, s)) { free(s); return; }   /* full: next frame */
        t->asked |= 1u << i;
        if (!r->jobs) { paint_strip(s, 0); strip_done(s); return; }   /* a strip a frame */
    }
}

/* ---------------------------------------------------------------- shaders */

ScarRender *scar_render_create(JobPool *jobs)
{
    ScarRender *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->jobs = jobs;
    Image blank = GenImageColor(TILES_X * TILE, TILES_Z * TILE, BLANK);
    r->atlas = LoadTextureFromImage(blank);
    UnloadImage(blank);
    SetTextureFilter(r->atlas, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(r->atlas, TEXTURE_WRAP_CLAMP);
    return r;
}

void scar_render_destroy(ScarRender *r)
{
    if (!r) return;
    UnloadTexture(r->atlas);
    free(r);
}

void scar_render_add_shader(ScarRender *r, Shader shader)
{
    if (r->shader_count == MAX_SHADERS) return;
    r->shader[r->shader_count++] = (ScarShader){
        .shader = shader,
        .count = GetShaderLocation(shader, "scarCount"), .mode = GetShaderLocation(shader, "scarMode"),
        .time  = GetShaderLocation(shader, "scarTime"),  .at   = GetShaderLocation(shader, "scarAt[0]"),
        .hot   = GetShaderLocation(shader, "scarHot[0]"), .rim = GetShaderLocation(shader, "scarRim[0]"),
    };
    int unit = ATLAS_UNIT;
    SetShaderValue(shader, GetShaderLocation(shader, "scarAtlas"), &unit, SHADER_UNIFORM_INT);
}

static Tile *tile_for(ScarRender *r, u64 seed, const WorldChange *scar)
{
    int index = scar->subtype % SCAR_RENDER_MAX;
    Tile *t = &r->tile[index];
    if (!t->used || t->seed != seed || t->subtype != scar->subtype || t->x != scar->x || t->z != scar->z)
        *t = (Tile){ true, seed, scar->subtype, scar->x, scar->z, t->painting + 1u, 0, 0 };
    if (t->ready < STRIPS) ask_strips(r, index, seed, scar);
    return t;
}

/* The pulse between two ticks. */
static float pulse_now(const WorldChange *scar, u32 tick, float t)
{
    fx now = scar_pulse(scar, tick);
    return now < 0 ? -1.0f : fx_to_float(now) + t / (float)SCAR_PULSE_TRAVEL;
}

void scar_render_update(ScarRender *r, const SimState *s, float t)
{
    Vector4 at[SCAR_RENDER_MAX], hot[SCAR_RENDER_MAX];
    Vector3 rim[SCAR_RENDER_MAX];
    int count = 0;
    for (u32 i = 0; s && !s->dungeon.active && i < s->changes.count && count < SCAR_RENDER_MAX; ++i) {
        const WorldChange *c = &s->changes.item[i];
        if (c->kind != WORLD_CHANGE_SCAR) continue;
        const Tile *tile = tile_for(r, s->world_seed, c);
        if (tile->ready < STRIPS || scar_growth(c, s->tick) == 0) continue;
        const Look *look = &LOOKS[c->subtype % SCAR_RENDER_MAX];
        at[count]  = (Vector4){ fx_to_float(c->x), fx_to_float(c->z), fx_to_float(scar_growth(c, s->tick)), pulse_now(c, s->tick, t) };
        hot[count] = (Vector4){ look->hot.x, look->hot.y, look->hot.z, (float)(tile - r->tile) };
        rim[count] = look->rim;
        ++count;
    }
    float time = (float)fmod(GetTime(), 3600.0);
    for (int i = 0; i < r->shader_count; ++i) {
        const ScarShader *k = &r->shader[i];
        SetShaderValue(k->shader, k->count, &count, SHADER_UNIFORM_INT);
        if (count == 0) continue;
        SetShaderValue(k->shader, k->time, &time, SHADER_UNIFORM_FLOAT);
        SetShaderValueV(k->shader, k->at, at, SHADER_UNIFORM_VEC4, count);
        SetShaderValueV(k->shader, k->hot, hot, SHADER_UNIFORM_VEC4, count);
        SetShaderValueV(k->shader, k->rim, rim, SHADER_UNIFORM_VEC3, count);
    }
    /* bound all the time: a sampler without a texture stops a browser from drawing */
    rlActiveTextureSlot(ATLAS_UNIT);
    rlEnableTexture(r->atlas.id);
    rlActiveTextureSlot(0);
}

void scar_render_mode(ScarRender *r, ScarMode mode)
{
    float value = (float)mode;
    for (int i = 0; i < r->shader_count; ++i) SetShaderValue(r->shader[i].shader, r->shader[i].mode, &value, SHADER_UNIFORM_FLOAT);
}

/* ----------------------------------------------------------------- around */

Color scar_color(u32 tier, bool core)
{
    Vector3 c = core ? LOOKS[tier % SCAR_RENDER_MAX].hot : LOOKS[tier % SCAR_RENDER_MAX].rim;
    return ColorFromNormalized((Vector4){ c.x, c.y, c.z, 1.0f });
}

const char *scar_banner(u32 tier) { return LOOKS[tier % SCAR_RENDER_MAX].banner; }

void scar_render_motes(Vfx *v, const SimState *s, Vector3 around)
{
    const WorldChange *scar = sim_scar_at(s, sim_player(s)->pos);
    if (scar) vfx_motes(v, around, ColorLerp(scar_color(scar->subtype, false), scar_color(scar->subtype, true), 0.5f), scar_color(scar->subtype, false), 1.2f);
}

void scar_render_map(const SimState *s, ScarToScreen to_screen, void *ctx, float pixels_per_metre)
{
    for (u32 i = 0; i < s->changes.count; ++i) {
        const WorldChange *c = &s->changes.item[i];
        if (c->kind != WORLD_CHANGE_SCAR) continue;
        const fx grown = scar_growth(c, s->tick);
        if (grown == 0) continue;
        const ScarTree *tree = scar_tree(s->world_seed, c);
        const Color color = ColorLerp(scar_color(c->subtype, false), scar_color(c->subtype, true), 0.6f);
        for (u32 k = 0; k < tree->count; ++k) {
            const ScarVein *v = &tree->vein[k];
            if (v->path1 > grown) continue;
            bool seen0, seen1;
            Vector2 a = to_screen(ctx, fx_to_float(c->x + v->x0), fx_to_float(c->z + v->z0), &seen0);
            Vector2 b = to_screen(ctx, fx_to_float(c->x + v->x1), fx_to_float(c->z + v->z1), &seen1);
            if (seen0 && seen1) DrawLineEx(a, b, fmaxf(2.0f * fx_to_float(v->half_width) * pixels_per_metre, 1.0f), color);
        }
    }
}
