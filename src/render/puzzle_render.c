#include "puzzle_render.h"
#include "fine_blocks.h"
#include "fine_props.h"
#include "voxel.h"
#include "world_render.h"
#include "../world/world.h"
#include "../world/sites.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>

#define COLUMN_DISTANCE 170.0f   /* the thread of light over an unsolved puzzle shows past the fog */
#define BEAM_HEIGHT     1.12f    /* lamp, mirrors and crystal are built around this height */

static Color dimmed(Color c, float light)
{
    return (Color){ (u8)((float)c.r * light), (u8)((float)c.g * light), (u8)((float)c.b * light), 255 };
}

/* ------------------------------------------------------------------- models */

static const char *const MODEL_NAMES[] = {
    [PIECE_BOWL] = "bowl", [PIECE_SINGER] = "singer", [PIECE_MIRROR] = "mirror", [PIECE_SEAL] = "seal",
    [PIECE_ANSWER] = "answer", [PIECE_HEART] = "heart", [PIECE_LAMP] = "lamp", [PIECE_CRYSTAL] = "crystal",
};
#define MODEL_COUNT (int)ARRAY_COUNT(MODEL_NAMES)

static struct {
    bool  loaded;
    LookModel stone[ARRAY_COUNT(MODEL_NAMES)];
    LookModel glow[ARRAY_COUNT(MODEL_NAMES)];
} models;

static bool load_one(const char *name, Shader fog, Texture2D tex, Model *out)
{
    const char *path = TextFormat("%sassets/puzzles/%s.glb", GetApplicationDirectory(), name);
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

void puzzle_render_load(Shader fog, Texture2D grit)
{
    Texture2D none = { 0 };
    models.loaded = true;
    for (int k = 0; k < MODEL_COUNT; ++k) {
        models.loaded &= load_one(MODEL_NAMES[k], fog, grit, &models.stone[k].facets);
        models.loaded &= load_one(TextFormat("%s_glow", MODEL_NAMES[k]), fog, none, &models.glow[k].facets);
        models.stone[k].size = models.glow[k].size = 2.0f * FIGURE_BLOCK;   /* two small blocks */
        models.stone[k].stuff = STUFF_STONE;
        models.glow[k].swell = 0.006f;   /* out of the stone it is set in */
    }
    if (!models.loaded) TraceLog(LOG_WARNING, "puzzle models missing, drawing placeholders");
}

void puzzle_render_prepare(JobPool *jobs)
{
    for (int k = 0; k < MODEL_COUNT; ++k) {
        look_model_prepare(&models.stone[k], jobs);
        look_model_prepare(&models.glow[k], jobs);
    }
}

void puzzle_render_unload(void)
{
    for (int k = 0; k < MODEL_COUNT; ++k) {
        look_model_unload(&models.stone[k]);
        look_model_unload(&models.glow[k]);
    }
    models.loaded = false;
}

/* ------------------------------------------------------------------ nearby */

/* The puzzles around the camera, looked up again when it crosses into
 * another hunting-ground cell. Riddles are searched one site cell a frame:
 * finding their free spot is slow where the forest is thick. */
#define ARENA_REACH 2
#define ARENAS      ((2 * ARENA_REACH + 1) * (2 * ARENA_REACH + 1))
#define SITES       9

typedef struct NearPuzzle {
    PuzzleSite   site;
    PuzzleLayout layout;
    float        y[PUZZLE_MAX_PIECES];   /* ground under each piece */
} NearPuzzle;

static struct {
    bool valid;
    u64  seed;
    i32  ex, ez, sx, sz;
    u32  sites_done;
    NearPuzzle near[ARENAS + SITES];
} cache;

static void remember(NearPuzzle *n, u64 seed, PuzzleSite site)
{
    n->site = site;
    if (site.kind == PUZZLE_NONE) return;
    puzzle_layout(&site, &n->layout);
    for (u32 i = 0; i < n->layout.count; ++i)
        n->y[i] = world_render_height(seed, fx_to_float(n->layout.piece[i].x), fx_to_float(n->layout.piece[i].z));
}

static void refresh(u64 seed, Vector3 eye)
{
    fx x = (fx)(eye.x * FX_ONE), z = (fx)(eye.z * FX_ONE);
    i32 ex = world_encounter_coord(x), ez = world_encounter_coord(z);
    i32 sx = world_site_cell(x), sz = world_site_cell(z);
    bool fresh = !cache.valid || cache.seed != seed;
    if (fresh || cache.ex != ex || cache.ez != ez)
        for (int i = 0; i < ARENAS; ++i) {
            int side = 2 * ARENA_REACH + 1;
            remember(&cache.near[i], seed, puzzle_in_arena(seed, ex + i % side - ARENA_REACH, ez + i / side - ARENA_REACH));
        }
    if (fresh || cache.sx != sx || cache.sz != sz) {
        cache.sites_done = 0;
        for (int i = 0; i < SITES; ++i) cache.near[ARENAS + i].site.kind = PUZZLE_NONE;
    }
    cache.valid = true;
    cache.seed = seed;
    cache.ex = ex; cache.ez = ez;
    cache.sx = sx; cache.sz = sz;
    if (cache.sites_done < SITES) {
        i32 i = (i32)cache.sites_done++;
        remember(&cache.near[ARENAS + i], seed, puzzle_at_site(seed, sx + i % 3 - 1, sz + i / 3 - 1));
    }
}

/* -------------------------------------------------------------------- draw */

static void draw_model(PuzzlePieceKind kind, Vector3 at, float yaw, Color light)
{
    if (!models.loaded) {
        DrawCylinder(at, 0.35f, 0.45f, 1.2f, 6, GRAY);
        DrawCylinder((Vector3){ at.x, at.y + 1.2f, at.z }, 0.2f, 0.2f, 0.3f, 6, light);
        return;
    }
    Matrix place = MatrixMultiply(MatrixRotateY(yaw), MatrixTranslate(at.x, at.y, at.z));
    Model *stone = look_model(&models.stone[kind]), *glow = look_model(&models.glow[kind]);
    stone->transform = place;
    DrawModel(*stone, (Vector3){ 0 }, 1.0f, WHITE);
    if (light.r + light.g + light.b == 0) return;
    glow->transform = place;
    world_render_set_own_light(glow->materials[0].shader, 1.0f);
    DrawModel(*glow, (Vector3){ 0 }, 1.0f, light);
    world_render_set_own_light(glow->materials[0].shader, 0.0f);
}

static void light_column(Vector3 at, float dist, float strength)
{
    float far = Clamp((dist - 12.0f) / 30.0f, 0.0f, 1.0f) * strength;
    if (far <= 0.0f) return;
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    DrawCylinder((Vector3){ at.x, at.y + 1.5f, at.z }, 0.12f, 0.32f, 26.0f, 7, ColorAlpha(PUZZLE_GOLD, 0.36f * far));
    rlEnableDepthMask();
    EndBlendMode();
}

static void draw_light_path(u64 seed, const NearPuzzle *n, const u8 *states, float time)
{
    PuzzleBeam beam;
    puzzle_beam(&n->layout, states, &beam);
    Vector3 p[PUZZLE_BEAM_POINTS];
    for (u32 i = 0; i < beam.count; ++i) {
        fx x, z;
        puzzle_grid_point(&n->site, &n->layout, beam.gx[i], beam.gz[i], &x, &z);
        p[i] = (Vector3){ fx_to_float(x), 0.0f, fx_to_float(z) };
        p[i].y = world_render_land(seed, p[i].x, p[i].z) + BEAM_HEIGHT;
    }
    Color c = puzzle_piece_color(PUZZLE_MIRRORS, 0, 0);
    float shimmer = 0.85f + 0.15f * sinf(time * 5.0f);
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    for (u32 i = 0; i + 1 < beam.count; ++i) {
        DrawCylinderEx(p[i], p[i + 1], 0.022f, 0.022f, 6, ColorAlpha(WHITE, 0.95f));
        DrawCylinderEx(p[i], p[i + 1], 0.06f, 0.06f, 8, ColorAlpha(c, 0.45f * shimmer));
        DrawCylinderEx(p[i], p[i + 1], 0.14f, 0.14f, 8, ColorAlpha(c, 0.12f * shimmer));
    }
    rlEnableDepthMask();
    EndBlendMode();
}

/* A stone that sounds or burns, seen from the corner of the eye too. */
static void halo(Vector3 at, float height, float strength, Color c)
{
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    DrawSphereEx((Vector3){ at.x, at.y + height, at.z }, 0.75f, 8, 10, ColorAlpha(c, 0.20f * strength));
    DrawSphereEx((Vector3){ at.x, at.y + height, at.z }, 1.25f, 8, 10, ColorAlpha(c, 0.10f * strength));
    DrawCylinder((Vector3){ at.x, at.y + height, at.z }, 0.02f, 0.34f, 5.0f, 8, ColorAlpha(c, 0.16f * strength));
    rlEnableDepthMask();
    EndBlendMode();
}

static bool beam_touches(const NearPuzzle *n, const u8 *states, const PuzzlePiece *piece)
{
    PuzzleBeam beam;
    puzzle_beam(&n->layout, states, &beam);
    for (u32 i = 0; i < beam.count; ++i) if (beam.gx[i] == piece->gx && beam.gz[i] == piece->gz) return true;
    return false;
}

static void draw_piece(const NearPuzzle *n, u32 i, const u8 *states, const PuzzleState *awake, bool solved, float time, Vfx *vfx)
{
    const PuzzlePiece *piece = &n->layout.piece[i];
    Vector3 at = { fx_to_float(piece->x), n->y[i], fx_to_float(piece->z) };
    float yaw = angle_to_radians(piece->yaw);
    Color c = puzzle_piece_color((PuzzleKind)n->site.kind, i, piece->element);
    bool locked = awake && awake->phase == PUZZLE_PHASE_LOCKED;
    bool asleep = awake && awake->asleep && !solved;
    float breath = 0.5f + 0.5f * sinf(time * 1.6f + (float)i * 1.3f);
    float light = 0.0f;

    switch ((PuzzlePieceKind)piece->kind) {
    case PIECE_BOWL:
        c = WHITE;   /* the fire brings its own colours */
        light = states[i] ? 0.92f + 0.08f * sinf(time * 13.0f + (float)i * 2.1f) : 0.0f;
        if (states[i]) vfx_puzzle_fire(vfx, (Vector3){ at.x, at.y + 1.2f, at.z });
        break;
    case PIECE_SINGER:
        light = states[i] ? 1.0f : 0.20f + 0.06f * breath;
        if (states[i] && !solved) halo(at, 1.2f, 1.0f, c);
        if (states[i]) vfx_altar(vfx, (Vector3){ at.x, at.y + 1.5f, at.z }, c);
        break;
    case PIECE_SEAL:
        light = states[i] ? 1.0f : 0.26f + 0.08f * breath;
        /* burning low: it gutters for the last three seconds */
        if (awake && !solved && states[i] && awake->glow[i] < 180) light = 0.65f + 0.35f * sinf(time * 14.0f);
        if (states[i]) halo(at, 0.95f, 0.6f * light, c);
        if (states[i]) vfx_altar(vfx, (Vector3){ at.x, at.y + 1.3f, at.z }, c);
        break;
    case PIECE_MIRROR:
        yaw -= (float)(states[i] & 3u) * (PI / 4.0f);   /* '/' on the grid is turn 1 */
        light = beam_touches(n, states, piece) ? 1.0f : 0.30f;
        break;
    case PIECE_LAMP:
        yaw += PI / 2.0f;                               /* shines along the grid's x */
        c = PUZZLE_GOLD;
        light = 0.92f + 0.08f * breath;
        break;
    case PIECE_CRYSTAL:
        light = solved ? 0.9f + 0.1f * breath : 0.22f;
        if (solved) vfx_altar(vfx, (Vector3){ at.x, at.y + 1.6f, at.z }, c);
        break;
    case PIECE_ANSWER:
        light = solved ? 0.35f : 0.75f + 0.2f * breath;
        break;
    case PIECE_HEART:
        light = solved ? 0.35f : 0.7f + 0.3f * breath;
        break;
    }
    if (locked && !solved) {
        c = piece->kind == PIECE_HEART ? (Color){ 255, 70, 50, 255 } : c;
        light = piece->kind == PIECE_HEART ? 1.0f : 0.12f;
    } else if (asleep) {
        light *= 0.4f;
    }
    draw_model((PuzzlePieceKind)piece->kind, at, yaw, dimmed(c, Clamp(light, 0.0f, 1.0f)));
}

static void draw_one(const SimState *sim, const NearPuzzle *n, Camera3D cam, Vfx *vfx, float time)
{
    Vector3 centre = { fx_to_float(n->site.x), n->y[0], fx_to_float(n->site.z) };
    float dist = Vector3Distance(centre, cam.position);
    if (dist > COLUMN_DISTANCE) return;

    const PuzzleState *p = &sim->puzzle;
    bool is_awake = p->site.kind == n->site.kind && p->site.place == n->site.place
                 && p->site.cell_x == n->site.cell_x && p->site.cell_z == n->site.cell_z;
    bool solved = is_awake ? p->solved : sim_puzzle_solved(sim, &n->site);
    if (!solved) light_column(centre, dist, 0.85f + 0.15f * sinf(time * 1.3f));
    if (dist > WORLD_RENDER_FOG_END + 8.0f) return;

    u8 states[PUZZLE_MAX_PIECES];
    for (u32 i = 0; i < n->layout.count; ++i)
        states[i] = is_awake ? p->piece[i] : solved ? n->layout.piece[i].goal : n->layout.piece[i].start;
    for (u32 i = 0; i < n->layout.count; ++i) draw_piece(n, i, states, is_awake ? p : NULL, solved, time, vfx);
    if (n->site.kind == PUZZLE_MIRRORS) draw_light_path(sim->world_seed, n, states, time);
}

void puzzle_render_draw(const SimState *sim, Camera3D cam, Vfx *vfx, float time)
{
    refresh(sim->world_seed, cam.position);
    for (int i = 0; i < ARENAS + SITES; ++i)
        if (cache.near[i].site.kind != PUZZLE_NONE) draw_one(sim, &cache.near[i], cam, vfx, time);
}
