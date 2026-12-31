/* glades.c - places in the woods: a cold camp, a wayside shrine, a ring of
 * standing stones, a forgotten graveyard, a gibbet.
 *
 * At most one per 64 m cell. It is put in the widest natural gap between
 * the sim's trees and rocks, away from roads and sites, so it never needs
 * the forest to move aside and stays pure decoration (no collision, no
 * SIM_VERSION). The spawn clearing always has its camp: where the master
 * spent his last night. */
#include "decor_internal.h"
#include "../world/sites.h"

#include <math.h>
#include <stdlib.h>
#include <raymath.h>

static const Color WOOD       = { 78, 60, 43, 255 };
static const Color WOOD_DARK  = { 50, 39, 30, 255 };
static const Color CHARCOAL   = { 26, 23, 21, 255 };
static const Color ASH        = { 58, 56, 54, 255 };
static const Color STONE      = { 102, 100, 94, 255 };
static const Color STONE_DARK = { 72, 73, 72, 255 };
static const Color MOSS       = { 62, 78, 48, 255 };
static const Color CANVAS     = { 108, 94, 70, 255 };
static const Color CLOTH      = { 88, 34, 30, 255 };
static const Color IRON       = { 46, 46, 50, 255 };
static const Color EARTH      = { 52, 41, 31, 255 };
static const Color BONE       = { 176, 166, 140, 255 };

static const Color FIRE_LIGHT   = { 255, 132, 48, 255 };
static const Color CANDLE_LIGHT = { 255, 196, 110, 255 };
static const Color GRAVE_LIGHT  = { 140, 255, 150, 255 };
static const Color SPIRIT_LIGHT = { 170, 150, 255, 255 };

static fx to_fx(float v) { return (fx)lroundf(v * (float)FX_ONE); }
static float ang(DRng *r) { return drng_range(r, 0.0f, 2.0f * PI); }

static Vector3 ground_at(const DecorBuild *b, float x, float z) { return (Vector3){ x, decor_ground(b, x, z), z }; }

/* A point 'dist' metres from the glade centre, 'a' radians around. */
static Vector3 around(const DecorBuild *b, const Glade *g, float a, float dist)
{
    return ground_at(b, g->x + sinf(a) * dist, g->z + cosf(a) * dist);
}

/* ---------------------------------------------------------------- choice */

#define GLADE_CELL_METRES (1 << GLADE_CELL_SHIFT)
#define GLADE_SOLIDS_MAX  (16 * WORLD_MAX_PROPS_PER_CHUNK)

typedef struct Solid2 { float x, z, r; } Solid2;

/* Free ground is sampled on a 2 m grid inside the cell, 8 m in from its edges. */
#define GLADE_SPOT_STEP   2
#define GLADE_SPOT_MARGIN 8
#define GLADE_SPOT_SIDE   ((GLADE_CELL_METRES - 2 * GLADE_SPOT_MARGIN) / GLADE_SPOT_STEP + 1)

typedef struct GladeScratch {
    Solid2      solids[GLADE_SOLIDS_MAX];
    WorldProp   props[WORLD_MAX_PROPS_PER_CHUNK];
    RoadSegment roads[ROAD_MAX_NEAR];
    float       clear[GLADE_SPOT_SIDE * GLADE_SPOT_SIDE];
} GladeScratch;

/* How much free ground each kind wants around its centre. */
static const float GLADE_NEED[GLADE_KIND_COUNT] = {
    [GLADE_CAMP] = 4.0f, [GLADE_SHRINE] = 2.2f, [GLADE_STONES] = 4.8f, [GLADE_GRAVES] = 3.8f, [GLADE_GIBBET] = 2.5f,
};

static GladeKind pick_kind(u32 h)
{
    static const u8 WEIGHT[GLADE_KIND_COUNT] = {
        [GLADE_CAMP] = 30, [GLADE_SHRINE] = 25, [GLADE_STONES] = 18, [GLADE_GRAVES] = 17, [GLADE_GIBBET] = 10,
    };
    u32 roll = h % 100u;
    for (int k = 1; k < GLADE_KIND_COUNT; ++k) {
        if (roll < WEIGHT[k]) return (GladeKind)k;
        roll -= WEIGHT[k];
    }
    return GLADE_CAMP;
}

static bool near_site(u64 seed, float x, float z, float need)
{
    i32 sx = world_site_cell(to_fx(x)), sz = world_site_cell(to_fx(z));
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            Site s = world_site(seed, sx + dx, sz + dz);
            if (s.kind == SITE_NONE) continue;
            if (hypotf(x - fx_to_float(s.x), z - fx_to_float(s.z)) < fx_to_float(s.radius) + need + 2.0f) return true;
        }
    i32 ex = world_encounter_coord(to_fx(x)), ez = world_encounter_coord(to_fx(z));
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            WorldEncounter e = world_encounter(seed, ex + dx, ez + dz);
            if (e.kind == WORLD_ENCOUNTER_NONE) continue;
            if (hypotf(x - fx_to_float(e.x), z - fx_to_float(e.z)) < fx_to_float(e.radius) + need + 2.0f) return true;
        }
    return false;
}

static Glade find_glade_with(GladeScratch *scratch, u64 seed, i32 gx, i32 gz)
{
    Glade g = { gx, gz, GLADE_NONE, 0, 0, 0, 0, 0 };
    u32 h = decor_hash(seed, gx, gz, 0x61ADEu);
    bool spawn = gx == 0 && gz == 0;
    if (!spawn && (h & 0xFFu) >= 150u) return g;   /* about 60 % of cells */
    GladeKind kind = spawn ? GLADE_CAMP : pick_kind(h >> 8);

    /* the solids of every chunk the cell (and a margin) touches */
    Solid2 *solids = scratch->solids;
    WorldProp *props = scratch->props;
    u32 ns = 0;
    for (i32 cz = gz * 2 - 1; cz <= gz * 2 + 2; ++cz)
        for (i32 cx = gx * 2 - 1; cx <= gx * 2 + 2; ++cx) {
            u32 n = world_chunk_props(seed, cx, cz, props, WORLD_MAX_PROPS_PER_CHUNK);
            for (u32 i = 0; i < n && ns < GLADE_SOLIDS_MAX; ++i)
                if (props[i].radius > 0)
                    solids[ns++] = (Solid2){ fx_to_float(props[i].x), fx_to_float(props[i].z), fx_to_float(props[i].radius) };
        }

    /* the roads of the cell: their verges count as taken ground */
    RoadSegment *roads = scratch->roads;
    u32 nr = world_roads_near(seed, world_site_cell(to_fx((float)(gx * GLADE_CELL_METRES))),
                              world_site_cell(to_fx((float)(gz * GLADE_CELL_METRES))), roads, ROAD_MAX_NEAR);
    const float road_edge = fx_to_float(ROAD_HALF_WIDTH) + 0.5f;

    /* free ground at candidate spots on a 2 m grid, a little jitter to break ties */
    enum { STEP = GLADE_SPOT_STEP, MARGIN = GLADE_SPOT_MARGIN, SIDE = GLADE_SPOT_SIDE };
    float *clear = scratch->clear;
    float ox = (float)(gx * GLADE_CELL_METRES + MARGIN), oz = (float)(gz * GLADE_CELL_METRES + MARGIN);
    int hi = SIDE;
    if (spawn) { ox = 3.0f; oz = 3.0f; hi = 6; }   /* just off the crossroads, inside the clearing */
    DRng r = { h };
    for (int j = 0; j < SIDE; ++j)
        for (int i = 0; i < SIDE; ++i) {
            float best = -1.0f;
            if (i < hi && j < hi) {
                float x = ox + (float)(i * STEP), z = oz + (float)(j * STEP);
                best = 10.0f;
                for (u32 s = 0; s < ns; ++s) {
                    float dx = x - solids[s].x, dz = z - solids[s].z;
                    if (fabsf(dx) > best + 3.0f || fabsf(dz) > best + 3.0f) continue;
                    best = fminf(best, sqrtf(dx * dx + dz * dz) - solids[s].r);
                }
                for (u32 k = 0; k < nr && best > 0.0f; ++k)
                    best = fminf(best, fx_to_float(road_segment_distance(&roads[k], to_fx(x), to_fx(z))) - road_edge);
                best += drng_range(&r, 0.0f, 0.6f);
            }
            clear[j * SIDE + i] = best;
        }

    /* the widest gap that is not part of a ruin or a castle */
    for (int attempt = 0; attempt < 6; ++attempt) {
        int pick = 0;
        for (int k = 1; k < SIDE * SIDE; ++k) if (clear[k] > clear[pick]) pick = k;
        float room = clear[pick];
        if (room < GLADE_NEED[kind] - (spawn ? 1.0f : 0.0f)) {
            /* not enough room: a smaller place, or nothing */
            if (kind != GLADE_SHRINE && kind != GLADE_GIBBET && room >= GLADE_NEED[GLADE_SHRINE])
                kind = (h >> 20) & 1 ? GLADE_SHRINE : GLADE_GIBBET;
            else return g;
        }
        clear[pick] = -1.0f;
        float x = ox + (float)((pick % SIDE) * STEP), z = oz + (float)((pick / SIDE) * STEP);
        if (near_site(seed, x, z, GLADE_NEED[kind])) continue;
        if (!spawn && world_ground_rise(seed, to_fx(x), to_fx(z), to_fx(GLADE_NEED[kind])) > FX_INT(2)) continue;   /* no camp on a cliff */
        /* the spawn clearing is the camp's, and its settlers' (sim/camp_npc.h) */
        if (!spawn && x * x + z * z < (14.0f + GLADE_NEED[kind]) * (14.0f + GLADE_NEED[kind])) continue;
        g.kind = (u8)kind;
        g.x = x;
        g.z = z;
        g.radius = fminf(room, 7.0f);
        /* the spawn camp faces the crossroads; the others any way */
        g.yaw = spawn ? atan2f(-x, -z) : drng_range(&r, 0.0f, 2.0f * PI);
        g.seed = decor_hash(seed, gx, gz, 0x5EEDu);
        return g;
    }
    return g;
}

/* The scratch is on the heap, not static: chunks are baked on several threads. */
static Glade find_glade(u64 seed, i32 gx, i32 gz)
{
    GladeScratch *scratch = malloc(sizeof *scratch);
    if (!scratch) return (Glade){ gx, gz, GLADE_NONE, 0, 0, 0, 0, 0 };
    Glade g = find_glade_with(scratch, seed, gx, gz);
    free(scratch);
    return g;
}

static const Glade *glade_of_cell(GladeCache *c, u64 seed, i32 gx, i32 gz)
{
    if (c->world_seed != seed) {
        for (int i = 0; i < GLADE_CACHE_SLOTS; ++i) c->used[i] = false;
        c->world_seed = seed;
    }
    for (int i = 0; i < GLADE_CACHE_SLOTS; ++i)
        if (c->used[i] && c->slots[i].gx == gx && c->slots[i].gz == gz) return &c->slots[i];
    u32 slot = c->next++ % GLADE_CACHE_SLOTS;
    c->slots[slot] = find_glade(seed, gx, gz);
    c->used[slot] = true;
    return &c->slots[slot];
}

/* --------------------------------------------------------------- the camp */

static void build_camp(DecorBuild *b, const Glade *g, DRng *r)
{
    MeshBuild *m = &b->coarse;
    Vector3 c = ground_at(b, g->x, g->z);

    /* the fire pit: a ring of stones, charred logs, ash */
    for (int i = 0; i < 9; ++i) {
        float a = (float)i * (2.0f * PI / 9.0f) + drng_range(r, -0.15f, 0.15f);
        Vector3 p = around(b, g, a, 0.7f);
        piece_model(m, b, PROP_ROCK_SMALL, place_at((Vector3){ p.x, p.y - 0.05f, p.z }, ang(r)), drng_range(r, 0.5f, 0.75f), (Color){ 120, 112, 104, 255 }, 0.0f);
    }
    for (int i = 0; i < 10; ++i) piece_leaf(m, r, (Vector3){ c.x + drng_range(r, -0.45f, 0.45f), c.y, c.z + drng_range(r, -0.45f, 0.45f) }, 0.3f, ASH);
    for (int i = 0; i < 4; ++i) {
        Place p = { { c.x, c.y + 0.02f, c.z }, (float)i * 1.57f + drng_range(r, -0.3f, 0.3f), -0.3f, 0.0f };
        piece_box(m, p, (Vector3){ 0, 0, 0.12f }, 0.06f, 0.32f, 0.1f, 0.9f, CHARCOAL);
    }
    decor_add_light(b, (Vector3){ c.x, c.y + 0.25f, c.z }, FIRE_LIGHT, 1.0f, LIGHT_FIRE);

    /* a tripod and a pot over the fire */
    for (int i = 0; i < 3; ++i) {
        float a = (float)i * 2.094f + g->yaw;
        Place leg = { around(b, g, a, 0.75f), a + PI, 0.48f, 0.0f };
        piece_box(m, leg, (Vector3){ 0, 0, 0 }, 0.025f, 0.025f, 1.45f, 1.0f, WOOD_DARK);
    }
    piece_cylinder(m, (Vector3){ c.x, c.y + 0.55f, c.z }, 0.2f, 0.16f, 0.24f, 6, IRON);

    /* logs to sit on, turned towards the fire */
    int benches = 1 + drng_int(r, 2);
    for (int i = 0; i < benches; ++i) {
        float a = g->yaw + PI * 0.5f + (float)i * 2.2f + drng_range(r, -0.3f, 0.3f);
        piece_model(m, b, PROP_LOG_FALLEN, place_at(around(b, g, a, 2.1f), a + PI * 0.5f), 0.75f, WHITE, 0.0f);
    }

    /* a lean-to tent behind the fire, its open side towards it */
    float ta = g->yaw + PI + drng_range(r, -0.4f, 0.4f);
    Vector3 t = around(b, g, ta, 3.0f);
    Place tp = place_at(t, ta + PI);   /* its local +z faces the fire */
    float hw = 1.0f, depth = 1.1f, high = 1.25f;
    Vector3 ridge_f = place_point(tp, (Vector3){ 0, high, depth }), ridge_b = place_point(tp, (Vector3){ 0, high, -depth });
    Vector3 lf = place_point(tp, (Vector3){ -hw, 0, depth }), lb = place_point(tp, (Vector3){ -hw, 0, -depth });
    Vector3 rf = place_point(tp, (Vector3){ hw, 0, depth }),  rb = place_point(tp, (Vector3){ hw, 0, -depth });
    Vector3 inside = place_point(tp, (Vector3){ 0, 0.4f, 0 });
    piece_panel(m, lb, lf, ridge_f, ridge_b, inside, CANVAS, true);
    piece_panel(m, rf, rb, ridge_b, ridge_f, inside, ColorBrightness(CANVAS, -0.08f), true);
    piece_panel(m, lb, rb, ridge_b, ridge_b, inside, ColorBrightness(CANVAS, -0.2f), true);   /* the closed back */
    piece_box(m, place_at(place_point(tp, (Vector3){ 0, 0, depth + 0.05f }), ta), (Vector3){ 0 }, 0.03f, 0.03f, high + 0.1f, 1.0f, WOOD_DARK);
    piece_box(m, place_at(place_point(tp, (Vector3){ 0.1f, 0.0f, 0.1f }), ta + 0.1f), (Vector3){ 0 }, 0.32f, 0.85f, 0.1f, 1.0f, CLOTH);  /* bedroll */

    /* a crate and a sack */
    float sa = ta + 1.0f;
    piece_box(m, place_at(around(b, g, sa, 2.6f), sa), (Vector3){ 0 }, 0.3f, 0.3f, 0.5f, 1.0f, WOOD);
    piece_box(m, place_at(around(b, g, sa + 0.35f, 2.5f), sa), (Vector3){ 0 }, 0.2f, 0.18f, 0.55f, 0.55f, CANVAS);

    /* whoever camped here did not leave */
    if (drng_chance(r, 0.35f)) {
        Vector3 p = around(b, g, ta + PI * 0.7f, 2.9f);
        piece_bone_scatter(m, b, r, p.x, p.z, 0.8f, 6);
    }
}

/* ------------------------------------------------------------- the shrine */

static void build_shrine(DecorBuild *b, const Glade *g, DRng *r)
{
    MeshBuild *m = &b->coarse;
    Vector3 c = ground_at(b, g->x, g->z);
    Place p = place_at(c, g->yaw);
    piece_box(m, p, (Vector3){ 0, -0.1f, 0 }, 0.38f, 0.38f, 0.7f, 0.85f, STONE);
    piece_box(m, p, (Vector3){ 0, 0.55f, 0 }, 0.09f, 0.09f, 1.3f, 1.0f, WOOD_DARK);
    piece_box(m, p, (Vector3){ 0, 1.75f, 0 }, 0.3f, 0.22f, 0.45f, 1.0f, WOOD);           /* the little house */
    piece_box(m, p, (Vector3){ 0, 1.8f, 0.2f }, 0.2f, 0.03f, 0.33f, 1.0f, CHARCOAL);     /* its dark niche */
    /* a steep roof */
    Vector3 e0 = place_point(p, (Vector3){ -0.42f, 2.18f, -0.34f }), e1 = place_point(p, (Vector3){ 0.42f, 2.18f, -0.34f });
    Vector3 e2 = place_point(p, (Vector3){ 0.42f, 2.18f, 0.34f }),   e3 = place_point(p, (Vector3){ -0.42f, 2.18f, 0.34f });
    Vector3 r0 = place_point(p, (Vector3){ -0.42f, 2.55f, 0 }),      r1 = place_point(p, (Vector3){ 0.42f, 2.55f, 0 });
    Vector3 mid = place_point(p, (Vector3){ 0, 2.0f, 0 });
    piece_panel(m, e0, e1, r1, r0, mid, WOOD_DARK, true);
    piece_panel(m, e3, r0, r1, e2, mid, WOOD_DARK, true);
    decor_add_light(b, place_point(p, (Vector3){ 0, 1.86f, 0.22f }), CANDLE_LIGHT, 0.45f, LIGHT_CANDLE);

    /* candles, wild flowers and a skull left at its foot */
    int candles = 2 + drng_int(r, 3);
    for (int i = 0; i < candles; ++i) {
        Vector3 at = place_point(p, (Vector3){ drng_range(r, -0.5f, 0.5f), 0, drng_range(r, 0.5f, 0.8f) });
        at.y = decor_ground(b, at.x, at.z);
        float h = drng_range(r, 0.08f, 0.22f);
        piece_cylinder(m, at, 0.03f, 0.028f, h, 5, (Color){ 200, 190, 160, 255 });
        decor_add_light(b, (Vector3){ at.x, at.y + h + 0.05f, at.z }, CANDLE_LIGHT, 0.25f, LIGHT_CANDLE);
    }
    for (int i = 0; i < 5; ++i) {
        Vector3 at = place_point(p, (Vector3){ drng_range(r, -0.9f, 0.9f), 0, drng_range(r, -0.6f, 1.0f) });
        at.y = decor_ground(b, at.x, at.z);
        piece_tuft(m, r, at, 5, 0.35f, (Color){ 40, 56, 30, 255 }, (Color){ 150, 40, 60, 255 });
    }
    if (drng_chance(r, 0.6f)) {
        Vector3 at = place_point(p, (Vector3){ 0.25f, 0.6f, 0.3f });
        piece_skull(m, place_at(at, g->yaw + drng_range(r, -0.5f, 0.5f)), 1.0f, BONE);
    }
    for (int i = 0; i < 4; ++i) {
        Vector3 at = around(b, g, ang(r), drng_range(r, 0.9f, 1.8f));
        piece_model(m, b, PROP_MUSHROOM_FLY_AGARIC, place_at(at, ang(r)), drng_range(r, 0.7f, 1.2f), WHITE, 0.0f);
    }
}

/* ------------------------------------------------------- standing stones */

static void build_stones(DecorBuild *b, const Glade *g, DRng *r)
{
    MeshBuild *m = &b->coarse;
    float ring = fminf(g->radius - 0.8f, 4.6f);
    int count = 7 + drng_int(r, 4);
    int fallen = drng_int(r, count);
    for (int i = 0; i < count; ++i) {
        float a = g->yaw + (float)i * (2.0f * PI / (float)count) + drng_range(r, -0.1f, 0.1f);
        Vector3 at = around(b, g, a, ring);
        Color c = ColorLerp(STONE_DARK, MOSS, drng_range(r, 0.0f, 0.45f));
        float h = drng_range(r, 1.7f, 2.9f);
        Place p = { { at.x, at.y - 0.15f, at.z }, a, drng_range(r, -0.12f, 0.12f), drng_range(r, -0.1f, 0.1f) };
        if (i == fallen) { p.tilt_x = 1.45f; p.base.y += 0.25f; h *= 0.8f; }   /* toppled long ago */
        piece_box(m, p, (Vector3){ 0 }, drng_range(r, 0.3f, 0.45f), drng_range(r, 0.18f, 0.28f), h, drng_range(r, 0.55f, 0.8f), c);
    }
    /* the altar at the heart: a slab on two stones, an offering of bones */
    Vector3 c = ground_at(b, g->x, g->z);
    Place p = place_at(c, g->yaw);
    piece_box(m, p, (Vector3){ -0.55f, -0.1f, 0 }, 0.18f, 0.3f, 0.65f, 0.9f, STONE_DARK);
    piece_box(m, p, (Vector3){ 0.55f, -0.1f, 0 }, 0.18f, 0.3f, 0.65f, 0.9f, STONE_DARK);
    piece_box(m, p, (Vector3){ 0, 0.52f, 0 }, 0.85f, 0.45f, 0.16f, 0.95f, STONE);
    piece_skull(m, place_at(place_point(p, (Vector3){ 0.2f, 0.68f, 0.05f }), g->yaw + 0.4f), 1.0f, BONE);
    piece_long_bone(m, place_at(place_point(p, (Vector3){ -0.3f, 0.68f, -0.1f }), g->yaw + 1.2f), 0.4f, BONE);
    decor_add_light(b, place_point(p, (Vector3){ 0, 1.3f, 0 }), SPIRIT_LIGHT, 1.3f, LIGHT_SPIRIT);

    /* pale caps grow in a ring inside the stones */
    for (int i = 0; i < 7; ++i) {
        Vector3 at = around(b, g, ang(r), ring * drng_range(r, 0.45f, 0.75f));
        piece_model(m, b, PROP_MUSHROOM_GLOW, place_at(at, ang(r)), drng_range(r, 0.7f, 1.1f), WHITE, 0.0f);
        if (i < 3) decor_add_light(b, (Vector3){ at.x, at.y + 0.25f, at.z }, (Color){ 90, 220, 200, 255 }, 0.5f, LIGHT_GLOW);
    }
}

/* ----------------------------------------------------- the old graveyard */

static void build_graves(DecorBuild *b, const Glade *g, DRng *r)
{
    MeshBuild *m = &b->coarse;
    Place yard = place_at(ground_at(b, g->x, g->z), g->yaw);
    float hx = fminf(g->radius - 0.6f, 3.4f), hz = hx * 0.8f;

    /* headstones and crosses in crooked rows; one grave stands open */
    int open = drng_int(r, 6);
    int k = 0;
    for (float z = -hz + 0.8f; z <= hz - 0.6f; z += 1.6f) {
        for (float x = -hx + 0.7f; x <= hx - 0.6f; x += 1.2f, ++k) {
            if (drng_chance(r, 0.2f)) continue;
            Vector3 at = place_point(yard, (Vector3){ x + drng_range(r, -0.15f, 0.15f), 0, z });
            at.y = decor_ground(b, at.x, at.z) - 0.1f;
            Place p = { at, g->yaw + drng_range(r, -0.15f, 0.15f), drng_range(r, -0.25f, 0.2f), drng_range(r, -0.15f, 0.15f) };
            if (drng_chance(r, 0.3f)) {
                piece_box(m, p, (Vector3){ 0 }, 0.035f, 0.035f, 1.0f, 1.0f, WOOD_DARK);
                piece_box(m, p, (Vector3){ 0, 0.62f, 0 }, 0.24f, 0.035f, 0.07f, 1.0f, WOOD_DARK);
            } else {
                Color c = ColorLerp(STONE, MOSS, drng_range(r, 0.0f, 0.5f));
                float h = drng_range(r, 0.55f, 0.9f);
                piece_box(m, p, (Vector3){ 0 }, 0.25f, 0.07f, h, 0.9f, c);
                piece_box(m, p, (Vector3){ 0, h, 0 }, 0.17f, 0.06f, 0.1f, 0.6f, c);   /* the rounded top */
            }
            /* the mound in front of it */
            Place mound = { place_point(p, (Vector3){ 0, 0.05f, -0.75f }), p.yaw, 0, 0 };
            if (k == open) {
                piece_box(m, mound, (Vector3){ 0 }, 0.35f, 0.6f, 0.06f, 1.0f, (Color){ 12, 10, 9, 255 });
                piece_box(m, mound, (Vector3){ 0.75f, 0, 0 }, 0.3f, 0.5f, 0.4f, 0.5f, EARTH);
                Vector3 bones = place_point(mound, (Vector3){ 1.2f, 0, 0.3f });
                piece_bone_scatter(m, b, r, bones.x, bones.z, 0.6f, 5);
            } else {
                piece_box(m, mound, (Vector3){ 0 }, 0.3f, 0.55f, 0.12f, 0.7f, EARTH);
            }
        }
    }

    /* a broken fence, posts missing */
    for (int side = 0; side < 4; ++side) {
        float len = side % 2 ? hz : hx;
        for (float t = -len; t <= len + 0.01f; t += 1.1f) {
            if (drng_chance(r, 0.3f)) continue;
            Vector3 l = side == 0 ? (Vector3){ t, 0, -hz - 0.5f } : side == 1 ? (Vector3){ hx + 0.5f, 0, t }
                      : side == 2 ? (Vector3){ t, 0, hz + 0.5f }  : (Vector3){ -hx - 0.5f, 0, t };
            Vector3 at = place_point(yard, l);
            at.y = decor_ground(b, at.x, at.z) - 0.05f;
            Place post = { at, g->yaw, drng_range(r, -0.12f, 0.12f), drng_range(r, -0.12f, 0.12f) };
            piece_box(m, post, (Vector3){ 0 }, 0.05f, 0.05f, drng_range(r, 0.6f, 0.85f), 1.0f, WOOD_DARK);
            if (drng_chance(r, 0.6f)) {   /* a rail to the next post */
                float yaw = g->yaw + (side % 2 ? 0.0f : PI * 0.5f);
                Place rail = { place_point(post, (Vector3){ 0, 0.5f, 0 }), yaw, 0, 0 };
                piece_box(m, rail, (Vector3){ 0, 0, 0.55f }, 0.025f, 0.55f, 0.06f, 1.0f, WOOD);
            }
        }
    }

    /* a lantern on a pole at the gate, still burning green */
    Vector3 at = place_point(yard, (Vector3){ hx * 0.4f, 0, -hz - 0.9f });
    at.y = decor_ground(b, at.x, at.z);
    Place pole = place_at(at, g->yaw);
    piece_box(m, pole, (Vector3){ 0 }, 0.05f, 0.05f, 1.9f, 1.0f, WOOD_DARK);
    piece_box(m, pole, (Vector3){ 0, 1.9f, 0.2f }, 0.025f, 0.24f, 0.05f, 1.0f, WOOD_DARK);
    piece_box(m, pole, (Vector3){ 0, 1.5f, 0.4f }, 0.1f, 0.1f, 0.25f, 0.8f, IRON);
    decor_add_light(b, place_point(pole, (Vector3){ 0, 1.62f, 0.4f }), GRAVE_LIGHT, 0.7f, LIGHT_CANDLE);
}

/* ------------------------------------------------------------ the gibbet */

static void build_gibbet(DecorBuild *b, const Glade *g, DRng *r)
{
    MeshBuild *m = &b->coarse;
    Vector3 c = ground_at(b, g->x, g->z);
    Place post = { { c.x, c.y - 0.1f, c.z }, g->yaw, drng_range(r, -0.04f, 0.04f), 0 };
    piece_box(m, post, (Vector3){ 0 }, 0.12f, 0.12f, 3.4f, 0.9f, WOOD_DARK);
    Vector3 top = place_point(post, (Vector3){ 0, 3.2f, 0 });
    Place arm = { top, g->yaw, 0, PI * 0.5f };          /* lying along the local -x */
    piece_box(m, arm, (Vector3){ 0 }, 0.08f, 0.08f, 1.5f, 1.0f, WOOD_DARK);
    Place brace = { place_point(post, (Vector3){ 0, 2.4f, 0 }), g->yaw, 0, PI * 0.25f };
    piece_box(m, brace, (Vector3){ 0 }, 0.05f, 0.05f, 1.1f, 1.0f, WOOD);

    /* the cage on its chain, and who is still in it */
    Vector3 hook = place_point(arm, (Vector3){ 0, 1.35f, 0 });
    piece_box(m, place_at((Vector3){ hook.x, hook.y - 0.45f, hook.z }, 0), (Vector3){ 0 }, 0.015f, 0.015f, 0.45f, 1.0f, IRON);
    Vector3 cage = { hook.x, hook.y - 1.75f, hook.z };
    float sway = drng_range(r, -0.08f, 0.08f);
    Place cp = { cage, g->yaw + drng_range(r, 0.0f, 1.0f), sway, -sway };
    for (int i = 0; i < 8; ++i) {
        float a = (float)i * (PI / 4.0f);
        piece_box(m, cp, (Vector3){ sinf(a) * 0.32f, 0, cosf(a) * 0.32f }, 0.015f, 0.015f, 1.3f, 1.0f, IRON);
    }
    piece_box(m, cp, (Vector3){ 0, -0.04f, 0 }, 0.35f, 0.35f, 0.05f, 1.0f, IRON);
    piece_box(m, cp, (Vector3){ 0, 1.28f, 0 }, 0.35f, 0.35f, 0.05f, 0.3f, IRON);
    piece_ribs(m, (Place){ place_point(cp, (Vector3){ 0, 0.25f, 0 }), cp.yaw, 1.2f, 0 }, 1.0f, BONE);
    piece_skull(m, (Place){ place_point(cp, (Vector3){ 0.05f, 0.03f, 0.1f }), cp.yaw + 0.8f, 0.3f, 0.4f }, 1.0f, BONE);

    Vector3 below = { cage.x, 0, cage.z };
    piece_bone_scatter(m, b, r, below.x, below.z, 1.4f, 7);
    if (drng_chance(r, 0.5f))
        decor_add_light(b, (Vector3){ cage.x, cage.y + 0.7f, cage.z }, SPIRIT_LIGHT, 0.8f, LIGHT_SPIRIT);
}

/* ---------------------------------------------------------------- build */

void glades_build(DecorBuild *b)
{
    i32 gx = b->cx >> 1, gz = b->cz >> 1;   /* two chunks per glade cell */
    const Glade *g = glade_of_cell(b->glades, b->seed, gx, gz);
    if (g->kind == GLADE_NONE) return;
    if ((i32)floorf(g->x / (float)WORLD_CHUNK_METRES) != b->cx || (i32)floorf(g->z / (float)WORLD_CHUNK_METRES) != b->cz) return;
    /* Never put campfires, shrines or graves inside a river or wet bank. */
    if (world_river_distance(b->seed, (fx)lroundf(g->x * FX_ONE), (fx)lroundf(g->z * FX_ONE))
        < WORLD_RIVER_HALF_WIDTH + FX_INT(8)) return;

    DRng r = { g->seed };
    switch ((GladeKind)g->kind) {
    case GLADE_CAMP:   build_camp(b, g, &r);   break;
    case GLADE_SHRINE: build_shrine(b, g, &r); break;
    case GLADE_STONES: build_stones(b, g, &r); break;
    case GLADE_GRAVES: build_graves(b, g, &r); break;
    case GLADE_GIBBET: build_gibbet(b, g, &r); break;
    case GLADE_NONE:
    case GLADE_KIND_COUNT: break;
    }

    /* the ground of a used place: trampled, grass only at the edge */
    MeshBuild *m = &b->fine;
    for (int i = 0; i < 26; ++i) {
        float a = ang(&r), d = g->radius * drng_range(&r, 0.75f, 1.05f);
        Vector3 at = around(b, g, a, d);
        piece_tuft(m, &r, at, 7, 0.45f, (Color){ 38, 50, 28, 255 }, (Color){ 104, 112, 60, 255 });
    }
}

DecorGlade decor_glade_of_cell(u64 world_seed, i32 gx, i32 gz)
{
    Glade g = find_glade(world_seed, gx, gz);
    return (DecorGlade){ g.kind, g.x, g.z, g.radius };
}

i32 decor_glade_cell(float v) { return (i32)floorf(v / (float)GLADE_CELL_METRES); }
