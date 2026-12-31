#include "altar_render.h"
#include "fine_blocks.h"
#include "fine_props.h"
#include "voxel.h"
#include "world_render.h"
#include "../sim/altar.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>

static const Color GLOW = { 190, 120, 255, 255 };

#define BEAM_DISTANCE   150.0f  /* the beam shows well past the fog */
#define MENHIR_COUNT    3
#define MENHIR_DISTANCE 2.7f    /* clear of the dais and its rubble (1.9 m) */

Color altar_glow_color(void) { return GLOW; }

/* ------------------------------------------------------------------ models */

typedef enum AltarModel { ALTAR_CRYSTAL, ALTAR_BONE, ALTAR_RUIN, ALTAR_MENHIR, ALTAR_MODEL_COUNT } AltarModel;

#define ALTAR_BLOCK    (2.0f * FIGURE_BLOCK)   /* two small blocks, in the voxel look */
#define GLOW_SWELL     0.006f   /* the runes stand out of the stone they are cut into */
#define ALTAR_VARIANTS 3   /* the first three are altars; the menhir stands round them */

static const char *const MODEL_NAMES[ALTAR_MODEL_COUNT] = { "altar_crystal", "altar_bone", "altar_ruin", "altar_menhir" };

/* Each model is its stone and its rune-light (assets/altars/README.md); the
 * light is drawn with a pulsing tint. The world's fog shader draws both. */
typedef struct AltarModels {
    bool  loaded;
    LookModel stone[ALTAR_MODEL_COUNT];
    LookModel glow[ALTAR_MODEL_COUNT];
} AltarModels;

static AltarModels models;

static bool load_one(const char *name, Shader fog, Texture2D tex, Model *out)
{
    /* the build copies assets/ next to the executable */
    const char *path = TextFormat("%sassets/altars/%s.glb", GetApplicationDirectory(), name);
    if (!FileExists(path)) {
        TraceLog(LOG_WARNING, "missing model %s", path);
        return false;
    }
    *out = LoadModel(path);
    for (int i = 0; i < out->materialCount; ++i) {
        out->materials[i].shader = fog;
        if (tex.id > 0) out->materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = tex;
    }
    return out->meshCount > 0;
}

void altar_render_load(Shader fog, Texture2D grit)
{
    bool ok = true;
    Texture2D none = { 0 };
    for (int k = 0; k < ALTAR_MODEL_COUNT; ++k) {
        ok &= load_one(MODEL_NAMES[k], fog, grit, &models.stone[k].facets);
        ok &= load_one(TextFormat("%s_glow", MODEL_NAMES[k]), fog, none, &models.glow[k].facets);
        models.stone[k].size = models.glow[k].size = ALTAR_BLOCK;
        models.stone[k].stuff = STUFF_STONE;
        models.glow[k].swell = GLOW_SWELL;
    }
    models.loaded = ok;
    if (!ok) TraceLog(LOG_WARNING, "altar models missing, drawing placeholders");
}

void altar_render_prepare(JobPool *jobs)
{
    for (int k = 0; k < ALTAR_MODEL_COUNT; ++k) {
        look_model_prepare(&models.stone[k], jobs);
        look_model_prepare(&models.glow[k], jobs);
    }
}

void altar_render_unload(void)
{
    for (int k = 0; k < ALTAR_MODEL_COUNT; ++k) {
        look_model_unload(&models.stone[k]);
        look_model_unload(&models.glow[k]);
    }
    models = (AltarModels){ 0 };
}

/* ------------------------------------------------------------------- draw */

/* The same altar looks the same on every visit: its variant and turn come
 * from where it stands. */
static u32 altar_hash(const Altar *a)
{
    u32 h = (u32)a->x * 73856093u ^ (u32)a->z * 19349663u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return h;
}

static void draw_model(AltarModel k, Matrix transform, Color light)
{
    Model *stone = look_model(&models.stone[k]), *glow = look_model(&models.glow[k]);
    stone->transform = transform;
    glow->transform = transform;
    DrawModel(*stone, (Vector3){ 0 }, 1.0f, WHITE);
    world_render_set_own_light(glow->materials[0].shader, 1.0f);
    DrawModel(*glow, (Vector3){ 0 }, 1.0f, light);
    world_render_set_own_light(glow->materials[0].shader, 0.0f);
}

static void draw_one(u64 seed, const Altar *a, Camera3D cam, Vector3 player, Vfx *vfx, float time)
{
    float x = fx_to_float(a->x), z = fx_to_float(a->z);
    float y = world_render_land(seed, x, z);
    Vector3 base = { x, y, z };
    float dist = Vector3Distance(base, cam.position);
    if (dist > BEAM_DISTANCE) return;

    float near = Vector3Distance(base, player) <= fx_to_float(ALTAR_REACH) ? 1.0f : 0.0f;
    float pulse = Clamp(0.82f + 0.12f * sinf(time * 1.7f + x * 0.1f) + 0.1f * near, 0.0f, 1.0f);

    if (dist < WORLD_RENDER_FOG_END) {
        if (models.loaded) {
            u32 h = altar_hash(a);
            Color light = ColorBrightness(WHITE, pulse - 1.0f);
            float yaw = (float)(h & 0xFFFF) / 65536.0f * 2.0f * PI;
            draw_model((AltarModel)((h >> 16) % ALTAR_VARIANTS),
                       MatrixMultiply(MatrixRotateY(yaw), MatrixTranslate(x, y, z)), light);

            /* standing stones round it, each on its own patch of ground, the
             * carved face (+Z of the model) turned out to whoever comes, leaning out */
            for (int i = 0; i < MENHIR_COUNT; ++i) {
                float ang = yaw + (float)i * (2.0f * PI / MENHIR_COUNT) + 0.6f;
                float sx = x + sinf(ang) * MENHIR_DISTANCE, sz = z + cosf(ang) * MENHIR_DISTANCE;
                float s = 0.9f + 0.18f * (float)i;
                Matrix m = MatrixMultiply(MatrixScale(s, s, s), MatrixRotateX(0.12f));
                m = MatrixMultiply(m, MatrixRotateY(ang));
                draw_model(ALTAR_MENHIR, MatrixMultiply(m, MatrixTranslate(sx, world_render_land(seed, sx, sz), sz)), light);
            }
        } else {
            DrawCylinder(base, 0.6f, 0.8f, 1.2f, 6, GRAY);
        }
        if (dist < 40.0f) vfx_altar(vfx, (Vector3){ x, y + 1.3f, z }, GLOW);
    }

    /* the beam: a thread of rune-light that reads through fog and night,
     * fading in with distance so it never fills the view up close */
    float far = Clamp((dist - 10.0f) / 30.0f, 0.0f, 1.0f);
    if (far > 0.0f) {
        BeginBlendMode(BLEND_ADDITIVE);
        rlDisableDepthMask();
        DrawCylinder((Vector3){ x, y + 1.2f, z }, 0.04f, 0.12f, 30.0f, 5, ColorAlpha(GLOW, 0.22f * far * pulse));
        rlEnableDepthMask();
        EndBlendMode();
    }
}

/* The 3x3 cells around the camera, worked out again only when the camera
 * crosses into another cell or the run changes. */
static struct {
    bool  valid;
    u64   seed;
    i32   cx, cz;
    bool  has[9];
    Altar altar[9];
} cache;

void altar_render_draw(u64 world_seed, Camera3D cam, Vector3 player, Vfx *vfx, float time)
{
    i32 cx = altar_cell_coord((fx)(cam.position.x * 65536.0f));
    i32 cz = altar_cell_coord((fx)(cam.position.z * 65536.0f));
    if (!cache.valid || cache.seed != world_seed || cache.cx != cx || cache.cz != cz) {
        for (int i = 0; i < 9; ++i)
            cache.has[i] = altar_in_cell(world_seed, cx + i % 3 - 1, cz + i / 3 - 1, &cache.altar[i]);
        cache.valid = true;
        cache.seed = world_seed;
        cache.cx = cx;
        cache.cz = cz;
    }
    for (int i = 0; i < 9; ++i)
        if (cache.has[i]) draw_one(world_seed, &cache.altar[i], cam, player, vfx, time);
}
