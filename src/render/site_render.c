#include "site_render.h"
#include "building_render.h"
#include "fine_blocks.h"
#include "mesh_build.h"
#include "static_mesh.h"
#include "voxel.h"
#include "world_render.h"
#include "../world/bridges.h"
#include "../world/world.h"
#include "../platform/jobs.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>

#define VIEW_CELLS 4    /* cells around the camera whose buildings can be seen */
#define SITE_SLOTS ((2 * VIEW_CELLS + 1) * (2 * VIEW_CELLS + 1) + 16)
#define PIECES_VIEW 200.0f   /* carts and graves are lost in the mist past this */
#define SITE_JOBS  8    /* sites being built on the job pool at once */

typedef struct SiteSlot {
    bool  used;
    i32   cx, cz;
    u32   last_frame;
    Site  site;
    Model model;   /* its pieces; empty for a cell without a site */
    BoundingBox box;
    u32   buildings, bridges;   /* their sets in building_render.h */
} SiteSlot;

struct SiteRenderer {
    Shader   fog;
    Texture2D stone_tex;
    Texture2D rock_tex;    /* the land's own: caves are not built */
    Texture2D settle_tex;          /* the Aseprite atlas of the settlement models */
    Model    settle[SM_COUNT];     /* CPU geometry read by builds on any thread */
    bool     settle_loaded[SM_COUNT];
    Mesh     settle_blocks[SM_COUNT];   /* the same in the voxel look, made when it is first on */
    int      loc_detail_strength, loc_voxel, loc_fine;
    BuildingRenderer *buildings;
    u32      frame;
    SiteSlot slots[SITE_SLOTS];
    u64      seed;
    u32      gen;                  /* bumped with the seed: late builds for an old seed are dropped */
    JobPool *jobs;                 /* NULL: built inline */
    i32      building[SITE_JOBS][2];
    int      building_count;
    float    stream_ms;            /* main-thread time spent building this frame */
};

/* One site cell built off the main thread, uploaded by site_job_done. */
typedef struct SiteJob {
    SiteRenderer *sr;
    u32       gen;
    u64       seed;
    i32       cx, cz;
    Site      site;
    Mesh      mesh;     /* the pieces, ready to upload */
    SiteLayout layout;
    Building  bridge[CELL_MAX_BRIDGES];
    u32       bridge_count;
} SiteJob;

static const Color STONE      = { 112, 102, 88, 255 };
static const Color STONE_DARK = { 72, 68, 64, 255 };
static const Color MOSS_STONE = { 74, 88, 58, 255 };
static const Color GRAVE      = { 104, 102, 96, 255 };
static const Color PIT        = { 6, 5, 8, 255 };

SiteRenderer *site_render_create(Shader fog, Texture2D stone_tex, Texture2D rock_tex, JobPool *jobs)
{
    SiteRenderer *sr = calloc(1, sizeof *sr);
    if (!sr) return NULL;
    sr->fog = fog;
    sr->stone_tex = stone_tex;
    sr->rock_tex = rock_tex;
    sr->jobs = jobs;
    sr->buildings = building_render_create(jobs);
    if (!sr->buildings) { free(sr); return NULL; }
    sr->loc_detail_strength = GetShaderLocation(fog, "detailStrength");
    sr->loc_voxel = GetShaderLocation(fog, "voxelSize");
    sr->loc_fine = GetShaderLocation(fog, "fineBlocks");
    const char *tex = TextFormat("%sassets/textures/settlement.png", GetApplicationDirectory());
    if (FileExists(tex)) {
        sr->settle_tex = LoadTexture(tex);
        SetTextureFilter(sr->settle_tex, TEXTURE_FILTER_POINT);
    } else {
        TraceLog(LOG_WARNING, "missing texture %s", tex);
    }
    for (int m = 0; m < SM_COUNT; ++m) {
        const char *path = TextFormat("%sassets/settlement/%s.glb", GetApplicationDirectory(), settle_model_size((SettleModel)m)->file);
        if (!FileExists(path)) {
            TraceLog(LOG_WARNING, "missing model %s, drawing a plain box", path);
            continue;
        }
        sr->settle[m] = LoadModel(path);
        sr->settle_loaded[m] = sr->settle[m].meshCount > 0 && sr->settle[m].meshes[0].vertices;
    }
    return sr;
}

static void free_slot(SiteRenderer *sr, SiteSlot *s)
{
    if (s->used && s->model.meshCount) UnloadModel(s->model);
    building_render_remove(sr->buildings, s->buildings);
    building_render_remove(sr->buildings, s->bridges);
    *s = (SiteSlot){ 0 };
}

static void free_slots(SiteRenderer *sr)
{
    for (int i = 0; i < SITE_SLOTS; ++i) free_slot(sr, &sr->slots[i]);
}

void site_render_destroy(SiteRenderer *sr)
{
    if (!sr) return;
    free_slots(sr);
    for (int m = 0; m < SM_COUNT; ++m) {
        if (sr->settle[m].meshCount) UnloadModel(sr->settle[m]);
        mb_free_mesh(&sr->settle_blocks[m]);
    }
    building_render_destroy(sr->buildings);
    if (sr->settle_tex.id > 0) UnloadTexture(sr->settle_tex);
    free(sr);
}

static float ff(fx v) { return fx_to_float(v); }

void site_render_new_look(SiteRenderer *sr)
{
    free_slots(sr);
    sr->gen++;
    if (!voxel_look()) return;
    Image atlas = LoadImageFromTexture(sr->settle_tex);
    for (int m = 0; m < SM_COUNT; ++m) {
        if (!sr->settle_loaded[m] || sr->settle_blocks[m].vertexCount > 0) continue;
        const SettleModelSize *s = settle_model_size((SettleModel)m);
        float extent = fmaxf(ff(s->height), fmaxf(ff(s->width), ff(s->depth)));
        sr->settle_blocks[m] = voxel_textured_mesh(&sr->settle[m], Clamp(extent / 26.0f, 0.10f, 0.38f), atlas.data ? &atlas : NULL);
    }
    UnloadImage(atlas);
}

static u32 seed_of(const SitePiece *p)
{
    u32 h = (u32)p->x * 73856093u ^ (u32)p->z * 19349663u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return h;
}

/* Every piece gets its own shade of stone, the same on every visit. */
static Color stone_for(const SitePiece *p, Color base)
{
    u32 h = seed_of(p);
    Color c = ColorLerp(base, MOSS_STONE, (float)(h & 0xFF) / 255.0f * 0.5f);
    return ColorLerp(c, STONE_DARK, (float)((h >> 8) & 0xFF) / 255.0f * 0.4f);
}

/* A tiny hash stream for masonry: the same stones every time. */
static u32 next_hash(u32 *h)
{
    *h ^= *h << 13; *h ^= *h >> 17; *h ^= *h << 5;
    return *h;
}

static float hash01(u32 *h) { return (float)(next_hash(h) & 0xFFFF) / 65535.0f; }

/* Moss creeps up from the ground, and every stone has its own shade. */
static Color stone_shade(Color base, u32 *h, float height_above_ground)
{
    Color c = ColorLerp(base, STONE_DARK, hash01(h) * 0.45f);
    float moss = Clamp(1.0f - height_above_ground / 1.6f, 0.0f, 1.0f) * hash01(h);
    return ColorLerp(c, MOSS_STONE, moss * 0.8f);
}

/* A wall laid in courses of blocks, each a little in or out and its own
 * shade, with a ragged, broken top. */
static void masonry(MeshBuild *b, Vector3 bottom, float ground, float yaw, float hl, float hw, float top, Color base, u32 seed)
{
    const float course = 0.5f;
    Vector3 f = { sinf(yaw), 0, cosf(yaw) }, r = { -cosf(yaw), 0, sinf(yaw) };
    u32 h = seed | 1u;
    int courses = (int)ceilf((top - bottom.y) / course);
    for (int c = 0; c < courses; ++c) {
        float y = bottom.y + (float)c * course, height = fminf(course, top - y);
        bool last = c == courses - 1;
        float start = -hl;
        while (start < hl - 0.05f) {
            float len = 0.7f + 0.7f * hash01(&h);
            float end = fminf(start + len, hl);
            if (hl - end < 0.3f) end = hl;   /* no slivers at the end */
            float in = (hash01(&h) - 0.5f) * 0.07f;
            float bh = last ? height * (0.35f + 0.65f * hash01(&h)) : height;
            if (last && hash01(&h) < 0.2f) { start = end; continue; }   /* a stone has fallen */
            Vector3 at = Vector3Add(Vector3Add(bottom, Vector3Scale(f, (start + end) * 0.5f)), Vector3Scale(r, in));
            at.y = y;
            mb_box(b, at, yaw, (end - start) * 0.5f, hw + in * 0.5f, bh, stone_shade(base, &h, y - ground));
            start = end;
        }
    }
}

/* A round tower in courses, each ring a little wider or narrower. */
static void round_masonry(MeshBuild *b, Vector3 bottom, float ground, float radius, float top, int sides, Color base, u32 seed)
{
    const float course = 0.7f;
    u32 h = seed | 1u;
    for (float y = bottom.y; y < top - 0.05f; y += course) {
        float height = fminf(course, top - y), rr = radius * (0.97f + 0.06f * hash01(&h));
        mb_cylinder(b, (Vector3){ bottom.x, y, bottom.z }, rr, rr, height, sides, stone_shade(base, &h, y - ground));
    }
}

/* The lowest ground under a box's corners: walls sink into the slope instead
 * of floating over it. */
static float lowest_ground(u64 seed, const SitePiece *p)
{
    float yaw = angle_to_radians(p->yaw), hl = ff(p->half_length), hw = ff(p->half_width);
    float x = ff(p->x), z = ff(p->z), low = world_render_height(seed, x, z);
    for (int k = 0; k < 4; ++k) {
        float a = k & 1 ? hl : -hl, s = k & 2 ? hw : -hw;
        low = fminf(low, world_render_height(seed, x + sinf(yaw) * a - cosf(yaw) * s, z + cosf(yaw) * a + sinf(yaw) * s));
    }
    return low;
}

/* ----------------------------------------------------------------- caves */

#define VAULT_COLS 11
#define VAULT_ROWS 8
#define VAULT_HALF 4.7f   /* the rock reaches this far out, into the crag on both sides */

/* 'core' lies inside the rock's arch: outsides face away from it. */
static Color rock_color(Vector3 a, Vector3 b, Vector3 c, Vector3 core, float dark, u32 *h)
{
    static const Color ROCK = { 92, 88, 84, 255 }, ROCK_WARM = { 104, 90, 78, 255 }, MOSS = { 58, 70, 42, 255 };
    Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a)));
    if (Vector3DotProduct(n, Vector3Subtract(a, core)) < 0.0f) n = Vector3Negate(n);
    if (dark > 0.0f) n = Vector3Negate(n);   /* seen from within */
    Color col = ColorLerp(ROCK, ROCK_WARM, hash01(h) * 0.7f);
    col = ColorLerp(col, MOSS, Clamp((n.y - 0.55f) / 0.35f, 0.0f, 1.0f) * 0.75f);
    Vector3 sun = Vector3Normalize((Vector3){ 0.4f, 0.85f, 0.3f });
    float shade = (0.55f + 0.45f * fmaxf(Vector3DotProduct(n, sun), 0.0f)) * (0.88f + 0.2f * hash01(h));
    col = (Color){ (u8)(col.r * shade), (u8)(col.g * shade), (u8)(col.b * shade), 255 };
    return ColorLerp(col, PIT, dark);
}

static void rock_quad(MeshBuild *b, Vector3 p, Vector3 q, Vector3 r, Vector3 s, Vector3 core, float dark, u32 *h)
{
    mb_tri(b, p, q, r, rock_color(p, q, r, core, dark, h));
    mb_tri(b, p, r, s, rock_color(p, r, s, core, dark, h));
}

/* A cave's mouth: a ragged arch of rock, the passage behind it sinking into
 * black, and the roof that closes the crag above. p is the way in. */
static void add_vault(MeshBuild *b, u64 seed, const SitePiece *p)
{
    static const float ROW[VAULT_ROWS] = { 4.4f, 3.0f, 1.4f, -0.2f, -1.8f, -3.5f, -4.4f, -5.6f };  /* along, from the piece's middle */
    const float yaw = angle_to_radians(p->yaw), hw = ff(p->half_width), top = ff(p->height);
    const Vector3 f = { sinf(yaw), 0, cosf(yaw) }, r = { -cosf(yaw), 0, sinf(yaw) };
    const float ground = world_render_height(seed, ff(p->x), ff(p->z));
    u32 h = seed_of(p) | 1u;
    #define AT(along, side, y) ((Vector3){ ff(p->x) + f.x * (along) + r.x * (side), (y), ff(p->z) + f.z * (along) + r.z * (side) })

    const Vector3 core = AT(0.0f, 0.0f, ground + 0.5f);
    Vector3 inner[VAULT_ROWS][VAULT_COLS], outer[VAULT_ROWS][VAULT_COLS];
    for (int j = 0; j < VAULT_ROWS; ++j) {
        Vector3 left = AT(ROW[j], -VAULT_HALF, 0), right = AT(ROW[j], VAULT_HALF, 0);
        float hl = world_render_height(seed, left.x, left.z), hr = world_render_height(seed, right.x, right.z);
        for (int i = 0; i < VAULT_COLS; ++i) {
            float t = (float)i / (float)(VAULT_COLS - 1), a = PI * t;
            bool foot = i == 0 || i == VAULT_COLS - 1;
            /* the passage: upright sides, a low round roof */
            float side = -cosf(a), up = powf(fmaxf(sinf(a), 0.0f), 0.6f);   /* sinf(PI) is a hair below 0 */
            float jag = foot ? 0.0f : 0.3f * hash01(&h);
            inner[j][i] = AT(ROW[j] + 0.3f * (hash01(&h) - 0.5f), side * (hw + 0.1f + 0.35f * up * hash01(&h)), ground + (foot ? -0.6f : up * top - jag));
            /* the rock over it: a dome at the mouth that runs into the crag behind */
            float s = -VAULT_HALF + 2.0f * VAULT_HALF * t;
            float dome = ground + 5.4f * sqrtf(fmaxf(1.0f - (s * s) / (VAULT_HALF * VAULT_HALF), 0.0f));
            float crag = hl + (hr - hl) * t;
            float y = fmaxf(dome, crag + 0.1f) + (foot ? -0.8f : 1.5f * (hash01(&h) - 0.3f));
            outer[j][i] = AT(ROW[j] - 0.9f * (j ? 0.0f : fabsf(s) / VAULT_HALF) + 1.3f * (hash01(&h) - 0.5f), s + (foot ? 0.0f : 0.5f * (hash01(&h) - 0.5f)), y);
        }
    }
    for (int i = 0; i + 1 < VAULT_COLS; ++i) {
        rock_quad(b, inner[0][i], inner[0][i + 1], outer[0][i + 1], outer[0][i], core, 0.0f, &h);   /* the face */
        for (int j = 0; j + 1 < VAULT_ROWS; ++j) {
            float dark = Clamp(0.25f + 0.2f * (float)j, 0.0f, 1.0f);
            rock_quad(b, outer[j][i], outer[j][i + 1], outer[j + 1][i + 1], outer[j + 1][i], core, 0.0f, &h);
            if (j + 2 < VAULT_ROWS) rock_quad(b, inner[j][i], inner[j + 1][i], inner[j + 1][i + 1], inner[j][i + 1], core, dark, &h);
        }
    }
    /* the floor runs into the dark, and nothing is seen behind it */
    for (int j = 0; j + 2 < VAULT_ROWS; ++j) {
        Vector3 q[4] = { AT(ROW[j], -hw - 0.3f, 0), AT(ROW[j], hw + 0.3f, 0), AT(ROW[j + 1], hw + 0.3f, 0), AT(ROW[j + 1], -hw - 0.3f, 0) };
        for (int k = 0; k < 4; ++k) q[k].y = world_render_height(seed, q[k].x, q[k].z) + 0.05f;
        rock_quad(b, q[0], q[1], q[2], q[3], core, Clamp(0.15f + 0.2f * (float)j, 0.0f, 1.0f), &h);
    }
    const float end = ROW[VAULT_ROWS - 2] + 0.2f;
    mb_quad(b, AT(end, -hw - 1.0f, ground - 0.5f), AT(end, hw + 1.0f, ground - 0.5f), AT(end, hw + 1.0f, ground + top + 1.0f),
            AT(end, -hw - 1.0f, ground + top + 1.0f), PIT);
    #undef AT
}

/* What was added since vertex 'from', in blocks on the grid of the ground. */
static void in_blocks(MeshBuild *b, int from)
{
    if (!voxel_look() || b->count == from) return;
    Mesh part = { .vertexCount = b->count - from, .triangleCount = (b->count - from) / 3,
                  .vertices = b->pos + from * 3, .colors = b->color + from * 4 };
    Model m = { .transform = MatrixIdentity(), .meshCount = 1, .meshes = &part };
    Mesh blocks = voxel_model_mesh(&m, VOXEL_NEAR);
    b->count = from;
    for (int t = 0; t < blocks.triangleCount; ++t) {
        const float *v = &blocks.vertices[t * 9];
        const unsigned char *c = &blocks.colors[t * 12];
        mb_tri(b, (Vector3){ v[0], v[1], v[2] }, (Vector3){ v[3], v[4], v[5] }, (Vector3){ v[6], v[7], v[8] }, (Color){ c[0], c[1], c[2], 255 });
    }
    mb_free_mesh(&blocks);
}

static void add_piece(MeshBuild *b, u64 seed, const SitePiece *p)
{
    const int from = b->count;
    float x = ff(p->x), z = ff(p->z), yaw = angle_to_radians(p->yaw);
    float ground = world_render_height(seed, x, z);
    float low = lowest_ground(seed, p) - 0.4f;
    float hl = ff(p->half_length), hw = ff(p->half_width), h = ff(p->height), base = ff(p->base);

    switch ((PieceKind)p->kind) {
    case PIECE_WALL:
        masonry(b, (Vector3){ x, low, z }, ground, yaw, hl, hw, ground + h, stone_for(p, STONE), seed_of(p));
        break;
    case PIECE_TOWER:
        round_masonry(b, (Vector3){ x, low, z }, ground, hw, ground + h, 8, stone_for(p, STONE), seed_of(p));
        for (int k = 0; k < 8; k += 2) {   /* broken battlements */
            float a = (float)k * PI / 4.0f + yaw;
            mb_box(b, (Vector3){ x + sinf(a) * hw * 0.8f, ground + h, z + cosf(a) * hw * 0.8f }, a, 0.35f, 0.3f, 0.6f, stone_for(p, STONE_DARK));
        }
        in_blocks(b, from);
        break;
    case PIECE_PILLAR:
        round_masonry(b, (Vector3){ x, low, z }, ground, hw, ground + h, 6, stone_for(p, STONE), seed_of(p));
        in_blocks(b, from);
        break;
    case PIECE_RUBBLE:
        /* a heap: three tilted blocks */
        for (int k = 0; k < 3; ++k) {
            float a = yaw + (float)k * 2.1f, d = (float)k * 0.3f;
            mb_box(b, (Vector3){ x + sinf(a) * d * hl, ground - 0.2f, z + cosf(a) * d * hw }, a, hl * (0.8f - 0.2f * (float)k),
                   hw * (0.7f - 0.15f * (float)k), h * (1.0f - 0.3f * (float)k) + 0.2f, stone_for(p, k ? STONE_DARK : STONE));
        }
        break;
    case PIECE_LINTEL:
        mb_box(b, (Vector3){ x, ground + base, z }, yaw, hl, hw, h, stone_for(p, STONE_DARK));
        break;
    case PIECE_STAIRS: {
        /* the dark pit, and steps going down into it */
        Vector3 f = { sinf(yaw), 0, cosf(yaw) }, r = { -cosf(yaw), 0, sinf(yaw) };
        Vector3 c = { x, ground + 0.03f, z };
        Vector3 q[4] = {
            Vector3Add(c, Vector3Add(Vector3Scale(f, -hl), Vector3Scale(r, -hw))),
            Vector3Add(c, Vector3Add(Vector3Scale(f, -hl), Vector3Scale(r, hw))),
            Vector3Add(c, Vector3Add(Vector3Scale(f, hl), Vector3Scale(r, hw))),
            Vector3Add(c, Vector3Add(Vector3Scale(f, hl), Vector3Scale(r, -hw))),
        };
        mb_quad(b, q[0], q[1], q[2], q[3], PIT);
        for (int k = 0; k < 3; ++k) {
            Vector3 at = Vector3Add(c, Vector3Scale(f, hl - 0.3f - 0.45f * (float)k));
            mb_box(b, (Vector3){ at.x, ground - 0.25f * (float)k - 0.2f, at.z }, yaw, 0.2f, hw * 0.9f, 0.2f,
                   ColorLerp(STONE_DARK, PIT, 0.3f * (float)k + 0.2f));
        }
        break;
    }
    case PIECE_VAULT:
        add_vault(b, seed, p);   /* draws the PIECE_ROCK walls beside it too */
        in_blocks(b, from);
        break;
    case PIECE_GRAVE:
        mb_box(b, (Vector3){ x, ground - 0.3f, z }, yaw, hl, hw, h + 0.3f, stone_for(p, GRAVE));
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------ settlements */

/* The model's triangles, turned, scaled to the piece and set on the ground. */
static void add_model(MeshBuild *b, const SiteRenderer *sr, u64 seed, const SitePiece *p)
{
    SettleModel m = (SettleModel)p->variant;
    const SettleModelSize *size = settle_model_size(m);
    float x = ff(p->x), z = ff(p->z), yaw = angle_to_radians(p->yaw);
    float hl = ff(p->half_length), hw = ff(p->half_width);
    bool round = p->kind == PIECE_POST;
    float sx = 2.0f * hw / ff(size->width);
    float sz = round ? sx : 2.0f * hl / ff(size->depth);
    float sy = ff(p->height) / ff(size->height);
    float ground;
    if (p->kind == PIECE_CLUTTER) ground = world_render_height(seed, x, z);
    else {   /* the highest corner: the plinth reaches down into the slope below */
        ground = world_render_height(seed, x, z);
        for (int k = 0; k < 4; ++k) {
            float a = k & 1 ? hl : -hl, s = k & 2 ? hw : -hw;
            ground = fmaxf(ground, world_render_height(seed, x + sinf(yaw) * a - cosf(yaw) * s, z + cosf(yaw) * a + sinf(yaw) * s));
        }
        ground -= 0.08f;
    }
    if (!sr->settle_loaded[m]) {   /* no model: a plain box of the right size */
        mb_box(b, (Vector3){ x, ground - 0.5f, z }, yaw, round ? hw : hl, hw, ff(p->height) + 0.5f, stone_for(p, STONE));
        return;
    }
    float cs = cosf(yaw), sn = sinf(yaw);
    bool blocks = voxel_look() && sr->settle_blocks[m].vertexCount > 0;
    const Mesh *meshes = blocks ? &sr->settle_blocks[m] : sr->settle[m].meshes;
    int mesh_count = blocks ? 1 : sr->settle[m].meshCount;
    for (int mi = 0; mi < mesh_count; ++mi) {
        const Mesh *mesh = &meshes[mi];
        if (!mesh->vertices || !mesh->texcoords) continue;
        int tris = mesh->triangleCount;
        for (int t = 0; t < tris; ++t) {
            Vector3 pos[3];
            Vector2 uv[3];
            Color col[3];
            for (int k = 0; k < 3; ++k) {
                int i = mesh->indices ? mesh->indices[t * 3 + k] : t * 3 + k;
                float vx = mesh->vertices[i * 3] * sx, vy = mesh->vertices[i * 3 + 1] * sy, vz = mesh->vertices[i * 3 + 2] * sz;
                pos[k] = (Vector3){ x + vx * cs + vz * sn, ground + vy, z - vx * sn + vz * cs };
                uv[k] = (Vector2){ mesh->texcoords[i * 2], mesh->texcoords[i * 2 + 1] };
                col[k] = mesh->colors ? (Color){ mesh->colors[i * 4], mesh->colors[i * 4 + 1], mesh->colors[i * 4 + 2], 255 }
                                      : (Color){ 200, 200, 200, 255 };
            }
            Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(pos[1], pos[0]), Vector3Subtract(pos[2], pos[0])));
            mb_tri_uv(b, pos, n, uv, col);
        }
    }
}

static SiteSlot *find_site(SiteRenderer *sr, i32 cx, i32 cz)
{
    for (int i = 0; i < SITE_SLOTS; ++i)
        if (sr->slots[i].used && sr->slots[i].cx == cx && sr->slots[i].cz == cz) return &sr->slots[i];
    return NULL;
}

/* The CPU half: the site and its mesh, from the seed alone. Any thread. */
static void build_site(SiteJob *j)
{
    j->site = world_site(j->seed, j->cx, j->cz);
    j->bridge_count = world_bridges(j->seed, j->cx, j->cz, j->bridge, CELL_MAX_BRIDGES);
    if (j->site.kind == SITE_NONE) return;
    j->layout = *world_site_layout(j->seed, &j->site);
    MeshBuild b = { 0 };
    for (u32 i = 0; i < j->layout.piece_count; ++i) {
        const SitePiece *p = &j->layout.pieces[i];
        const PieceKind k = (PieceKind)p->kind;
        if (k == PIECE_BUILDING || k == PIECE_POST || k == PIECE_CLUTTER) add_model(&b, j->sr, j->seed, p);
        else add_piece(&b, j->seed, p);
    }
    j->mesh = mb_take_mesh(&b);
}

/* The GPU half, main thread only: upload into the least recently drawn slot. */
static SiteSlot *install_site(SiteRenderer *sr, SiteJob *j)
{
    SiteSlot *s = find_site(sr, j->cx, j->cz);
    if (s) {   /* built inline meanwhile */
        mb_free_mesh(&j->mesh);
        free(j);
        return s;
    }
    s = &sr->slots[0];
    for (int i = 0; i < SITE_SLOTS; ++i) {
        SiteSlot *c = &sr->slots[i];
        if (!c->used) { s = c; break; }
        if (c->last_frame < s->last_frame) s = c;
    }
    free_slot(sr, s);
    *s = (SiteSlot){ .used = true, .cx = j->cx, .cz = j->cz, .last_frame = sr->frame, .site = j->site };
    if (j->site.kind != SITE_NONE) s->buildings = building_render_add(sr->buildings, j->layout.buildings, j->layout.building_count);
    s->bridges = building_render_add(sr->buildings, j->bridge, j->bridge_count);
    if (j->mesh.vertexCount > 0) s->box = GetMeshBoundingBox(j->mesh);
    s->model = mb_upload_static(&j->mesh, sr->fog);   /* an empty mesh gives an empty model */
    Texture2D tex = site_is_settlement(&j->site) ? sr->settle_tex : j->site.kind == SITE_CAVE ? sr->rock_tex : sr->stone_tex;
    if (tex.id > 0 && s->model.meshCount)
        for (int i = 0; i < s->model.materialCount; ++i)
            s->model.materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = tex;
    free(j);
    return s;
}

static SiteJob *new_job(SiteRenderer *sr, u64 seed, i32 cx, i32 cz)
{
    SiteJob *j = calloc(1, sizeof *j);
    if (j) { j->sr = sr; j->gen = sr->gen; j->seed = seed; j->cx = cx; j->cz = cz; }
    return j;
}

static void site_job_run(void *data, int worker)
{
    (void)worker;
    build_site((SiteJob *)data);
}

/* Main thread, from jobs_collect. */
static void site_job_done(void *data)
{
    SiteJob *j = (SiteJob *)data;
    SiteRenderer *sr = j->sr;
    for (int i = 0; i < sr->building_count; ++i)
        if (sr->building[i][0] == j->cx && sr->building[i][1] == j->cz) {
            sr->building[i][0] = sr->building[sr->building_count - 1][0];
            sr->building[i][1] = sr->building[sr->building_count - 1][1];
            sr->building_count--;
            break;
        }
    if (j->gen != sr->gen) { mb_free_mesh(&j->mesh); free(j); return; }
    install_site(sr, j);
}

/* The cell under the camera is built at once; its neighbours on the job pool.
 * Returns NULL while a site is still being built. */
static SiteSlot *get_site(SiteRenderer *sr, u64 seed, i32 cx, i32 cz, bool now)
{
    SiteSlot *s = find_site(sr, cx, cz);
    if (s) { s->last_frame = sr->frame; return s; }
    if (now || !sr->jobs) {
        SiteJob *j = new_job(sr, seed, cx, cz);
        if (!j) return NULL;
        double t0 = GetTime();
        build_site(j);
        s = install_site(sr, j);
        sr->stream_ms += (float)((GetTime() - t0) * 1000.0);
        return s;
    }
    for (int i = 0; i < sr->building_count; ++i)
        if (sr->building[i][0] == cx && sr->building[i][1] == cz) return NULL;
    if (sr->building_count >= SITE_JOBS) return NULL;
    SiteJob *j = new_job(sr, seed, cx, cz);
    if (!j) return NULL;
    if (!jobs_submit(sr->jobs, 3, site_job_run, site_job_done, j)) { free(j); return NULL; }   /* with the second terrain ring */
    sr->building[sr->building_count][0] = cx;
    sr->building[sr->building_count][1] = cz;
    sr->building_count++;
    return NULL;
}

float site_render_stream_ms(const SiteRenderer *sr) { return sr->stream_ms + building_render_stream_ms(sr->buildings); }

static void set_detail_strength(SiteRenderer *sr, float strength)
{
    SetShaderValue(sr->fog, sr->loc_detail_strength, &strength, SHADER_UNIFORM_FLOAT);
}

static void draw_sites(SiteRenderer *sr, u64 seed, Camera3D cam, const Culler *culler, bool build)
{
    i32 ccx = (i32)floorf(cam.target.x / (float)SITE_CELL_METRES), ccz = (i32)floorf(cam.target.z / (float)SITE_CELL_METRES);
    const Vector2 here = { cam.target.x, cam.target.z };
    rlDisableBackfaceCulling();
    SiteSlot *settlements[(2 * VIEW_CELLS + 1) * (2 * VIEW_CELLS + 1)];
    int settlement_count = 0;
    for (i32 dz = -VIEW_CELLS; dz <= VIEW_CELLS; ++dz) {
        for (i32 dx = -VIEW_CELLS; dx <= VIEW_CELLS; ++dx) {
            /* a site's centre lies in its cell: skip cells too far to show anything */
            float x0 = (float)((ccx + dx) * SITE_CELL_METRES), z0 = (float)((ccz + dz) * SITE_CELL_METRES);
            const Vector2 near = { Clamp(here.x, x0, x0 + SITE_CELL_METRES), Clamp(here.y, z0, z0 + SITE_CELL_METRES) };
            const float distance = Vector2Distance(near, here) - ff(SITE_MAX_RADIUS);
            if (distance > BUILDING_VIEW_METRES) continue;
            SiteSlot *s = build ? get_site(sr, seed, ccx + dx, ccz + dz, dx == 0 && dz == 0) : find_site(sr, ccx + dx, ccz + dz);
            if (!s || !s->model.meshCount || distance > PIECES_VIEW || !culler_sees(culler, s->box)) continue;
            if (site_is_settlement(&s->site)) settlements[settlement_count++] = s;   /* drawn by uv below */
            else DrawModel(s->model, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
        }
    }
    if (settlement_count > 0) {
        /* the atlas is mapped by texture coordinates, not by world position */
        set_detail_strength(sr, 0.0f);
        for (int i = 0; i < settlement_count; ++i) DrawModel(settlements[i]->model, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
    }
    rlEnableBackfaceCulling();

    /* the caller sets the detail texturing again for what it draws next */
    if (build) building_render_update(sr->buildings, cam.position);
    const float block = ff(WORLD_BLOCK), fine = FINE_PER_BLOCK / block, none = 0.0f;
    SetShaderValue(sr->fog, sr->loc_fine, &fine, SHADER_UNIFORM_FLOAT);
    SetShaderValue(sr->fog, sr->loc_voxel, &block, SHADER_UNIFORM_FLOAT);
    static_mesh_begin(sr->fog, sr->stone_tex);
    building_render_draw(sr->buildings, cam.position, culler);
    static_mesh_end();
    SetShaderValue(sr->fog, sr->loc_voxel, &none, SHADER_UNIFORM_FLOAT);
    SetShaderValue(sr->fog, sr->loc_fine, &none, SHADER_UNIFORM_FLOAT);
}

void site_render_draw(SiteRenderer *sr, u64 seed, Camera3D cam, const Culler *culler)
{
    if (sr->seed != seed) {   /* a new run: the cached sites belong to the old world */
        free_slots(sr);
        sr->seed = seed;
        sr->gen++;
    }
    sr->frame++;
    sr->stream_ms = 0.0f;
    draw_sites(sr, seed, cam, culler, true);
}

void site_render_draw_built(SiteRenderer *sr, u64 seed, Camera3D cam, const Culler *culler)
{
    if (sr->seed == seed) draw_sites(sr, seed, cam, culler, false);
}

int site_render_missing(const SiteRenderer *sr, u64 seed, Camera3D cam)
{
    if (sr->seed != seed) return 1;
    return sr->building_count + building_render_missing(sr->buildings, cam.position);
}
