#include "world.h"
#include "world_noise.h"
#include "plots.h"
#include "sites.h"
#include "cascade.h"
#include "highlands.h"
#include "rivers.h"
#include "../core/rng.h"

#include <string.h>

/* --------------------------------------------------------------- the props */

#define M(n)   FX_INT(n)
#define DM(n)  FX_RATIO(n, 10)     /* decimetres */
#define CM(n)  FX_RATIO(n, 100)

static const PropDef PROPS[PROP_COUNT] = {
    /*                          model                  radius  height   scale min..max   draw distance */
    [PROP_TREE_OAK_A]        = { "tree_oak_a",          DM(6),  DM(79),  DM(8),  DM(13),  M(200) },
    [PROP_TREE_OAK_B]        = { "tree_oak_b",          DM(6),  DM(74),  DM(8),  DM(13),  M(200) },
    [PROP_TREE_BEECH_A]      = { "tree_beech_a",        CM(45), DM(116), DM(8),  DM(12),  M(200) },
    [PROP_TREE_BEECH_B]      = { "tree_beech_b",        CM(45), DM(96),  DM(8),  DM(12),  M(200) },
    [PROP_TREE_FIR_A]        = { "tree_fir_a",          DM(4),  DM(128), DM(8),  DM(13),  M(200) },
    [PROP_TREE_FIR_B]        = { "tree_fir_b",          CM(35), DM(107), DM(8),  DM(13),  M(200) },
    [PROP_TREE_FIR_YOUNG]    = { "tree_fir_young",      DM(3),  DM(43),  DM(8),  DM(12),  M(90)  },
    [PROP_TREE_DEAD_A]       = { "tree_dead_a",         DM(5),  DM(73),  DM(9),  DM(12),  M(200) },
    [PROP_TREE_DEAD_B]       = { "tree_dead_b",         DM(5),  DM(57),  DM(9),  DM(12),  M(200) },
    [PROP_ROCK_SMALL]        = { "rock_small",          0,      0,       DM(7),  DM(14),  M(30)  },
    [PROP_ROCK_MEDIUM]       = { "rock_medium",         DM(7),  DM(7),   DM(8),  DM(12),  M(70)  },
    [PROP_ROCK_BOULDER]      = { "rock_boulder",        CM(140),DM(17),  DM(8),  DM(12),  M(120) },
    [PROP_ROCK_CLUSTER]      = { "rock_cluster",        DM(9),  DM(7),   DM(8),  DM(12),  M(70)  },
    [PROP_ROCK_OUTCROP]      = { "rock_outcrop",        CM(190),DM(26),  DM(9),  DM(11),  M(150) },
    [PROP_RUNE_STONE]        = { "rune_stone",          DM(6),  DM(23),  DM(9),  DM(11),  M(120) },
    [PROP_BUSH_A]            = { "bush_a",              0,      0,       DM(8),  DM(13),  M(50)  },
    [PROP_BUSH_B]            = { "bush_b",              0,      0,       DM(8),  DM(13),  M(50)  },
    [PROP_BRAMBLE]           = { "bramble",             0,      0,       DM(8),  DM(12),  M(45)  },
    [PROP_FERN_A]            = { "fern_a",              0,      0,       DM(8),  DM(13),  M(35)  },
    [PROP_FERN_B]            = { "fern_b",              0,      0,       DM(8),  DM(13),  M(30)  },
    [PROP_GRASS_A]           = { "grass_a",             0,      0,       DM(8),  DM(14),  M(25)  },
    [PROP_GRASS_B]           = { "grass_b",             0,      0,       DM(8),  DM(14),  M(25)  },
    [PROP_STUMP_CUT]         = { "stump_cut",           DM(5),  DM(6),   DM(8),  DM(12),  M(60)  },
    [PROP_STUMP_BROKEN]      = { "stump_broken",        DM(5),  DM(14),  DM(8),  DM(12),  M(60)  },
    [PROP_LOG_FALLEN]        = { "log_fallen",          0,      0,       DM(8),  DM(12),  M(60)  },
    [PROP_BRANCH_FALLEN]     = { "branch_fallen",       0,      0,       DM(8),  DM(12),  M(30)  },
    [PROP_MUSHROOM_FLY_AGARIC]={ "mushroom_fly_agaric", 0,      0,       DM(8),  DM(15),  M(25)  },
    [PROP_MUSHROOM_BOLETE]   = { "mushroom_bolete",     0,      0,       DM(8),  DM(15),  M(25)  },
    [PROP_MUSHROOM_GLOW]     = { "mushroom_glow",       0,      0,       DM(8),  DM(15),  M(40)  },
    [PROP_TREE_SPOOKY_A]     = { "tree_spooky_a",       DM(7),  DM(84),  DM(8),  DM(12),  M(200) },
    [PROP_TREE_SPOOKY_B]     = { "tree_spooky_b",       CM(45), DM(107), DM(8),  DM(12),  M(200) },
    [PROP_TREE_SPOOKY_C]     = { "tree_spooky_c",       DM(7),  DM(69),  DM(8),  DM(12),  M(200) },
    [PROP_TREE_SPOOKY_EYES]  = { "tree_spooky_eyes",    DM(7),  DM(83),  DM(9),  DM(12),  M(200) },
    [PROP_ROCK_MOSSY_A]      = { "rock_mossy_a",        CM(140),DM(16),  DM(8),  DM(12),  M(120) },
    [PROP_ROCK_MOSSY_B]      = { "rock_mossy_b",        CM(105),DM(10),  DM(7),  DM(12),  M(90)  },
    [PROP_ROCK_MOSSY_C]      = { "rock_mossy_c",        CM(170),DM(28),  DM(9),  DM(11),  M(150) },
    [PROP_TREE_ANCIENT]      = { "tree_ancient",        CM(150),DM(141), DM(9),  DM(12),  M(260) },
    [PROP_TREE_ANCIENT_DARK] = { "tree_ancient_dark",   CM(150),DM(134), DM(9),  DM(12),  M(260) },
    [PROP_FLOWERS_A]         = { "flowers_a",           0,      0,       DM(8),  DM(14),  M(30)  },
    [PROP_FLOWERS_B]         = { "flowers_b",           0,      0,       DM(8),  DM(14),  M(30)  },
    [PROP_RUIN_COLUMNS]      = { "ruin_columns",        CM(150),DM(34),  DM(9),  DM(11),  M(160) },
};

const PropDef *prop_def(PropKind kind)
{
    assert((u32)kind < PROP_COUNT);
    return &PROPS[kind];
}

/* Weighted tables used when filling a cell. */
typedef struct WeightedProp { PropKind kind; u16 weight; } WeightedProp;

static const WeightedProp TREES_DECIDUOUS[] = {
    { PROP_TREE_OAK_A, 30 }, { PROP_TREE_OAK_B, 20 }, { PROP_TREE_BEECH_A, 25 }, { PROP_TREE_BEECH_B, 25 },
};
static const WeightedProp TREES_CONIFER[] = {
    { PROP_TREE_FIR_A, 40 }, { PROP_TREE_FIR_B, 35 }, { PROP_TREE_FIR_YOUNG, 25 },
};
/* Dead and haunted trees: plain snags, and the gnarled ones with faces,
 * hanging lichen or a crooked back. */
static const WeightedProp TREES_DEAD[] = {
    { PROP_TREE_DEAD_A, 28 }, { PROP_TREE_DEAD_B, 24 }, { PROP_TREE_SPOOKY_A, 16 }, { PROP_TREE_SPOOKY_B, 16 },
    { PROP_TREE_SPOOKY_C, 11 }, { PROP_TREE_SPOOKY_EYES, 5 },
};
static const WeightedProp FEATURES[] = {
    { PROP_ROCK_SMALL, 20 }, { PROP_ROCK_MEDIUM, 15 }, { PROP_ROCK_BOULDER, 8 }, { PROP_ROCK_CLUSTER, 10 },
    { PROP_ROCK_OUTCROP, 4 }, { PROP_STUMP_CUT, 10 }, { PROP_STUMP_BROKEN, 8 }, { PROP_LOG_FALLEN, 10 },
    { PROP_BRANCH_FALLEN, 12 }, { PROP_RUNE_STONE, 2 }, { PROP_ROCK_MOSSY_A, 7 }, { PROP_ROCK_MOSSY_B, 9 },
};
/* Steep ground sheds its soil: boulders and ledges. */
static const WeightedProp FEATURES_STEEP[] = {
    { PROP_ROCK_MOSSY_A, 20 }, { PROP_ROCK_MOSSY_B, 18 }, { PROP_ROCK_MOSSY_C, 8 }, { PROP_ROCK_OUTCROP, 12 },
    { PROP_ROCK_BOULDER, 10 }, { PROP_ROCK_CLUSTER, 10 }, { PROP_ROCK_MEDIUM, 8 },
};
static const WeightedProp GROUND_COVER[] = {
    { PROP_BUSH_A, 12 }, { PROP_BUSH_B, 12 }, { PROP_BRAMBLE, 8 }, { PROP_FERN_A, 18 }, { PROP_FERN_B, 15 },
    { PROP_GRASS_A, 15 }, { PROP_GRASS_B, 12 }, { PROP_MUSHROOM_FLY_AGARIC, 3 }, { PROP_MUSHROOM_BOLETE, 3 },
    { PROP_MUSHROOM_GLOW, 2 },
};
static const WeightedProp FEATURES_MOOR[] = {
    { PROP_ROCK_SMALL, 24 }, { PROP_ROCK_MEDIUM, 22 }, { PROP_ROCK_BOULDER, 12 }, { PROP_ROCK_CLUSTER, 16 },
    { PROP_ROCK_OUTCROP, 10 }, { PROP_STUMP_BROKEN, 5 }, { PROP_BRANCH_FALLEN, 11 }, { PROP_ROCK_MOSSY_A, 8 },
    { PROP_ROCK_MOSSY_B, 8 }, { PROP_ROCK_MOSSY_C, 4 },
};
static const WeightedProp GROUND_COVER_MOOR[] = {
    { PROP_GRASS_A, 28 }, { PROP_GRASS_B, 24 }, { PROP_FERN_A, 12 }, { PROP_FERN_B, 10 },
    { PROP_ROCK_SMALL, 8 }, { PROP_MUSHROOM_BOLETE, 4 }, { PROP_BRANCH_FALLEN, 14 },
};
static const WeightedProp GROUND_COVER_THICKET[] = {
    { PROP_BUSH_A, 18 }, { PROP_BUSH_B, 18 }, { PROP_BRAMBLE, 24 }, { PROP_FERN_A, 16 }, { PROP_FERN_B, 14 },
    { PROP_MUSHROOM_GLOW, 4 }, { PROP_MUSHROOM_FLY_AGARIC, 6 },
};

/* Friendly groves: meadow flowers, grass, berry bushes, a fairy ring. */
static const WeightedProp GROUND_COVER_COZY[] = {
    { PROP_FLOWERS_A, 22 }, { PROP_FLOWERS_B, 18 }, { PROP_GRASS_A, 18 }, { PROP_GRASS_B, 14 }, { PROP_BUSH_B, 9 },
    { PROP_FERN_A, 7 }, { PROP_MUSHROOM_FLY_AGARIC, 5 }, { PROP_MUSHROOM_BOLETE, 5 },
};
/* The black woods: thorns, ferns, rot and pale lights in the dark. */
static const WeightedProp GROUND_COVER_GLOOM[] = {
    { PROP_BRAMBLE, 24 }, { PROP_FERN_A, 18 }, { PROP_FERN_B, 14 }, { PROP_MUSHROOM_GLOW, 9 },
    { PROP_MUSHROOM_FLY_AGARIC, 4 }, { PROP_BRANCH_FALLEN, 14 }, { PROP_BUSH_A, 6 },
};
static const WeightedProp FEATURES_GLOOM[] = {
    { PROP_LOG_FALLEN, 18 }, { PROP_STUMP_BROKEN, 12 }, { PROP_BRANCH_FALLEN, 14 }, { PROP_ROCK_MOSSY_A, 12 },
    { PROP_ROCK_MOSSY_B, 12 }, { PROP_ROCK_MOSSY_C, 4 }, { PROP_RUNE_STONE, 3 }, { PROP_ROCK_MEDIUM, 6 },
};
/* Brook banks: mossy stones and ferns, a tree come down across the water. */
static const WeightedProp FEATURES_BROOK[] = {
    { PROP_ROCK_MOSSY_B, 24 }, { PROP_ROCK_MOSSY_A, 12 }, { PROP_ROCK_MEDIUM, 10 }, { PROP_LOG_FALLEN, 12 },
    { PROP_FERN_A, 22 }, { PROP_FERN_B, 18 }, { PROP_STUMP_BROKEN, 4 },
};

static PropKind pick_weighted(Rng *rng, const WeightedProp *table, u32 count)
{
    i32 total = 0;
    for (u32 i = 0; i < count; ++i) total += table[i].weight;
    i32 roll = rng_range(rng, 0, total - 1);
    for (u32 i = 0; i < count; ++i) {
        if (roll < table[i].weight) return table[i].kind;
        roll -= table[i].weight;
    }
    return table[0].kind;
}

/* ---------------------------------------------------------------- terrain */

fx world_river_distance(u64 seed, fx x, fx z)
{
    fx d = river_sample(seed, x, z).distance;
    /* Keep the full spawn clearing (camp, altar, dummies) completely dry. */
    fx from_origin = v3fx_length_xz(v3fx(x, 0, z));
    if (from_origin < WORLD_SPAWN_CLEARING + FX_INT(10)) {
        fx push = WORLD_SPAWN_CLEARING + FX_INT(10) - from_origin;
        d = PG_MAX(d, WORLD_RIVER_HALF_WIDTH + push);
    }
    return d;
}

static fx clamp01(fx v) { return PG_CLAMP(v, 0, FX_ONE); }

/* ----------------------------------------------------------------- brooks */

/* Two families of brooks, like the rivers: one winding west-east, one
 * north-south, a band every BROOK_PERIOD metres. Each band carries the brook
 * only along stretches where a noise along it says so. */
#define BROOK_DEPTH        FX_RATIO(6, 10)
#define BROOK_SPAWN_CLEAR  FX_INT(45)
#define BROOK_WALL_CLEAR   FX_INT(5)    /* a brook keeps this far from the foot of a mountain */

typedef struct BrookFamily { u32 layer; i32 period; i32 offset; } BrookFamily;
static const BrookFamily BROOKS[2] = { { 50u, 152, 104 }, { 53u, 168, 47 } };

static fx brook_meander(u64 seed, u32 layer, fx along, i32 band)
{
    fx n1 = value_noise(LAYER_SEED(seed, layer), along, FX_INT(band * 211), 6) - FX_HALF;
    fx n2 = value_noise(LAYER_SEED(seed, layer + 1u), along, FX_INT(band * 211 + 97), 4) - FX_HALF;
    return fx_mul(n1, FX_INT(36)) + fx_mul(n2, FX_INT(9));
}

/* Where a band carries water: a noise along it, less inside the mountain
 * ranges, which would otherwise be cut to pieces by brook valleys. */
static fx brook_run(u64 seed, const BrookFamily *f, fx along, i32 band)
{
    fx run = value_noise(LAYER_SEED(seed, f->layer + 2u), along, FX_INT(band * 389), 7);
    if (run <= FX_RATIO(32, 100)) return run;
    fx across = FX_INT(f->offset + band * f->period);
    fx range = f == &BROOKS[0] ? highlands_range(seed, along, across) : highlands_range(seed, across, along);
    return run - range;
}

static i32 floor_div(fx v, i32 period)
{
    i32 q = fx_to_int(fx_div(v, FX_INT(period)));
    if (FX_INT(q * period) > v) q--;
    return q;
}

/* along: coordinate down the family's axis; across: the other one. */
static BrookSample brook_family(u64 seed, const BrookFamily *f, fx along, fx across, bool swap)
{
    BrookSample b = { FX_INT(1000), 0, 0, 0, 0, 0 };
    /* The band whose meandering centre is nearest. The meander moves a centre
     * at most ~22 m, so the band below and above are enough. */
    fx rel = across - FX_INT(f->offset);
    i32 k0 = floor_div(rel + FX_INT(f->period / 2), f->period);
    for (i32 k = k0 - 1; k <= k0 + 1; ++k) {
        /* the meander swings at most 22.5 m: skip bands that cannot reach */
        if (fx_abs(rel - FX_INT(k * f->period)) > FX_INT(23) + WORLD_BROOK_OUTER * 2) continue;
        fx centre = FX_INT(f->offset + k * f->period) + brook_meander(seed, f->layer, along, k);
        fx d = fx_abs(across - centre);
        if (d >= WORLD_BROOK_OUTER * 2 || d >= b.dist) continue;
        /* a stretch of brook, or dry here */
        fx run = brook_run(seed, f, along, k);
        fx strength = smoothstep01(PG_CLAMP(fx_mul(run - FX_RATIO(42, 100), FX_INT(6)), 0, FX_ONE));
        if (strength <= 0) continue;
        fx slope = (brook_meander(seed, f->layer, along + FX_ONE, k) - brook_meander(seed, f->layer, along - FX_ONE, k)) / 2;
        fx len = fx_sqrt(FX_ONE + fx_mul(slope, slope));
        b.dist = fx_div(d, len);   /* across the slanted channel, not along the axis */
        b.strength = strength;
        fx ux = fx_div(FX_ONE, len), uy = fx_div(slope, len);
        if (!swap) { b.cx = along; b.cz = centre; b.dx = ux; b.dz = uy; }
        else       { b.cx = centre; b.cz = along; b.dx = uy; b.dz = ux; }
    }
    return b;
}

fx world_brook_lane(u64 seed, fx x, fx z, fx reach, fx *distance)
{
    fx open = 0;
    *distance = reach;
    for (int fam = 0; fam < 2; ++fam) {
        const BrookFamily *f = &BROOKS[fam];
        fx along = fam ? z : x, across = fam ? x : z;
        fx rel = across - FX_INT(f->offset);
        i32 k0 = floor_div(rel + FX_INT(f->period / 2), f->period);
        for (i32 k = k0 - 1; k <= k0 + 1; ++k) {
            if (fx_abs(rel - FX_INT(k * f->period)) > FX_INT(23) + reach) continue;
            /* opens well before the water starts, so a brook never begins on a wall */
            fx run = brook_run(seed, f, along, k);
            fx here = smoothstep01(PG_CLAMP(fx_mul(run - FX_RATIO(32, 100), FX_INT(11)), 0, FX_ONE));
            if (here <= 0) continue;
            fx d = fx_abs(rel - FX_INT(k * f->period) - brook_meander(seed, f->layer, along, k));
            /* a lane that has barely opened is still far away: nothing jumps where it begins */
            d += fx_mul(FX_ONE - here, reach);
            if (d >= *distance) continue;
            *distance = d;
            open = here;
        }
    }
    return open;
}

static fx brook_cut(BrookSample b);

/* Brooks keep out of the camp and run out into the river valleys. */
static fx brook_fade(u64 seed, fx x, fx z)
{
    fx f = FX_ONE;
    fx from_origin = v3fx_length_xz(v3fx(x, 0, z));
    if (from_origin < BROOK_SPAWN_CLEAR + FX_INT(15)) f = clamp01(fx_div(from_origin - BROOK_SPAWN_CLEAR, FX_INT(15)));
    fx rd = world_river_distance(seed, x, z);
    fx valley = WORLD_RIVER_HALF_WIDTH + WORLD_BANK_WIDTH + FX_INT(4);
    if (rd < valley + FX_INT(8)) f = fx_mul(f, clamp01(fx_div(rd - valley, FX_INT(8))));
    return f;
}

/* Water runs level or downhill, so a brook never climbs a mountain: it
 * springs at the foot. Judged on the centre line, for both banks alike. */
static fx brook_on_low_land(u64 seed, BrookSample b)
{
    const fx ahead = FX_INT(3);
    fx fall = fx_abs(highlands_height(seed, b.cx + fx_mul(b.dx, ahead), b.cz + fx_mul(b.dz, ahead)) -
                     highlands_height(seed, b.cx - fx_mul(b.dx, ahead), b.cz - fx_mul(b.dz, ahead)));
    fx level = clamp01(FX_INT(2) - fx_mul(fall, FX_RATIO(6, 10)));   /* dry from 0.55 : 1 on */
    if (level <= 0) return 0;
    fx rx = fx_mul(-b.dz, BROOK_WALL_CLEAR), rz = fx_mul(b.dx, BROOK_WALL_CLEAR);
    fx steep = fx_abs(highlands_steep_height(seed, b.cx, b.cz));
    steep = PG_MAX(steep, fx_abs(highlands_steep_height(seed, b.cx + rx, b.cz + rz)));
    steep = PG_MAX(steep, fx_abs(highlands_steep_height(seed, b.cx - rx, b.cz - rz)));
    return fx_mul(level, clamp01(FX_RATIO(5, 4) - steep));
}

BrookSample world_brook(u64 seed, fx x, fx z)
{
    BrookSample a = brook_family(seed, &BROOKS[0], x, z, false);
    BrookSample b = brook_family(seed, &BROOKS[1], z, x, true);
    /* the one cutting deeper here */
    BrookSample best = brook_cut(b) > brook_cut(a) || (a.strength <= 0 && b.dist < a.dist) ? b : a;
    if (best.strength <= 0) return best;
    best.strength = fx_mul(best.strength, brook_fade(seed, x, z));
    if (best.strength > 0) best.strength = fx_mul(best.strength, brook_on_low_land(seed, best));
    return best;
}

fx world_brook_distance(u64 seed, fx x, fx z)
{
    BrookSample b = world_brook(seed, x, z);
    return b.strength > FX_RATIO(15, 100) ? b.dist : FX_INT(1000);
}

/* How far a brook lowers the ground at its distance d: a flat bed, then
 * banks that ease back up to the land. */
static fx brook_cut(BrookSample b)
{
    if (b.strength <= 0 || b.dist >= WORLD_BROOK_OUTER) return 0;
    fx depth = fx_mul(BROOK_DEPTH, b.strength);
    if (b.dist <= WORLD_BROOK_HALF_WIDTH) {
        fx u = fx_div(b.dist, WORLD_BROOK_HALF_WIDTH);
        return depth - fx_mul(depth, fx_mul(fx_mul(u, u), FX_RATIO(15, 100)));
    }
    fx t = fx_div(b.dist - WORLD_BROOK_HALF_WIDTH, WORLD_BROOK_OUTER - WORLD_BROOK_HALF_WIDTH);
    return fx_mul(fx_mul(depth, FX_RATIO(85, 100)), FX_ONE - smoothstep01(t));
}

bool world_brook_in_rect(u64 seed, fx x0, fx z0, fx x1, fx z1)
{
    for (int fam = 0; fam < 2; ++fam) {
        const BrookFamily *f = &BROOKS[fam];
        fx a0 = fam ? z0 : x0, a1 = fam ? z1 : x1, c0 = fam ? x0 : z0, c1 = fam ? x1 : z1;
        fx margin = WORLD_BROOK_OUTER + FX_INT(12);
        i32 k0 = floor_div(c0 - FX_INT(f->offset) - FX_INT(30), f->period), k1 = floor_div(c1 - FX_INT(f->offset) + FX_INT(30), f->period) + 1;
        for (i32 k = k0; k <= k1; ++k) {
            for (int q = 0; q <= 2; ++q) {
                fx a = a0 + fx_mul(a1 - a0, q * FX_HALF);
                fx centre = FX_INT(f->offset + k * f->period) + brook_meander(seed, f->layer, a, k);
                if (centre < c0 - margin || centre > c1 + margin) continue;
                fx run = value_noise(LAYER_SEED(seed, f->layer + 2u), a, FX_INT(k * 389), 7);
                if (run > FX_RATIO(36, 100)) return true;
            }
        }
    }
    return false;
}

/* Where two brooks cross, the deeper cut wins, so the ground stays whole. */
static fx brook_depth_at(u64 seed, fx x, fx z)
{
    BrookSample a = brook_family(seed, &BROOKS[0], x, z, false);
    BrookSample b = brook_family(seed, &BROOKS[1], z, x, true);
    if (brook_cut(a) <= 0 && brook_cut(b) <= 0) return 0;
    fx fade = brook_fade(seed, x, z);
    a.strength = fx_mul(a.strength, fade);
    b.strength = fx_mul(b.strength, fade);
    if (brook_cut(a) > 0) a.strength = fx_mul(a.strength, brook_on_low_land(seed, a));
    if (brook_cut(b) > 0) b.strength = fx_mul(b.strength, brook_on_low_land(seed, b));
    return PG_MAX(brook_cut(a), brook_cut(b));
}

/* ------------------------------------------------------------------ gloom */

static fx chunk_gloom(fx g00, fx g10, fx g01, fx g11, fx dx, fx dz)
{
    fx u = clamp01(dx / WORLD_CHUNK_METRES), v = clamp01(dz / WORLD_CHUNK_METRES);
    fx a = g00 + fx_mul(g10 - g00, u), b = g01 + fx_mul(g11 - g01, u);
    return a + fx_mul(b - a, v);
}

fx world_gloom(u64 seed, fx x, fx z)
{
    fx n = value_noise(LAYER_SEED(seed, 56), x, z, 8);
    fx m = value_noise(LAYER_SEED(seed, 57), x, z, 7);
    /* broad dark and light country, sharpened, with a smaller ripple in it */
    fx g = clamp01(fx_mul(n - FX_HALF, FX_RATIO(17, 10)) + FX_RATIO(47, 100) + fx_mul(m - FX_HALF, FX_RATIO(5, 10)));
    g = PG_MIN(FX_ONE, g + fx_mul(world_corruption(seed, x, z).strength, FX_RATIO(25, 100)));
    /* the camp sits in friendly woods */
    fx from_origin = v3fx_length_xz(v3fx(x, 0, z));
    if (from_origin < FX_INT(90)) {
        fx cap = FX_RATIO(35, 100) + fx_mul(FX_RATIO(65, 100), fx_div(from_origin, FX_INT(90)));
        g = PG_MIN(g, cap);
    }
    return g;
}

/* Rolling hills, and long ridges in some places. */
static fx hills(u64 seed, fx x, fx z)
{
    fx big = fx_mul(value_noise(LAYER_SEED(seed, 1), x, z, 6) - FX_HALF, FX_INT(8));
    /* folded noise: crests where it crosses one half */
    fx rn = value_noise(LAYER_SEED(seed, 42), x, z, 7);
    fx ridge = FX_ONE - fx_abs(2 * rn - FX_ONE);
    ridge = fx_mul(ridge, ridge);
    fx ridge_mask = smoothstep01(clamp01(fx_mul(value_noise(LAYER_SEED(seed, 43), x, z, 8) - FX_RATIO(35, 100), FX_RATIO(25, 10))));
    return big + fx_mul(fx_mul(ridge, FX_INT(5)), ridge_mask) - FX_INT(1);
}

/* The broad shape of the land. In rocky country (the open moors and patches
 * elsewhere) the hills break into flat terraces with steeper risers, which
 * keeps the land below about 1:1. */
static fx relief(u64 seed, fx x, fx z)
{
    fx big = hills(seed, x, z);
    fx moor = clamp01(fx_mul(FX_RATIO(40, 100) - value_noise(LAYER_SEED(seed, 6), x, z, 8), FX_INT(6)));
    fx patch = clamp01(fx_mul(value_noise(LAYER_SEED(seed, 44), x, z, 7) - FX_RATIO(55, 100), FX_INT(4)));
    fx terrace = smoothstep01(PG_MAX(moor, patch));
    if (terrace <= 0) return big;

    const fx step = FX_RATIO(22, 10);
    fx q = big + FX_INT(64);   /* positive, so the steps line up everywhere */
    i32 k = fx_to_int(fx_div(q, step));
    fx base = k * step;
    fx f = fx_div(q - base, step);
    fx stepped = base + fx_mul(step, smoothstep01(f)) - FX_INT(64);
    return big + fx_mul(stepped - big, terrace);
}

fx world_height_uncascaded(u64 seed, fx x, fx z)
{
    /* the broad land, smaller bumps, and a little roughness */
    fx h = highlands_height(seed, x, z) + relief(seed, x, z)
         + fx_mul(value_noise(LAYER_SEED(seed, 2), x, z, 4) - FX_HALF, FX_INT(2))
         + fx_mul(value_noise(LAYER_SEED(seed, 3), x, z, 2) - FX_HALF, FX_RATIO(4, 10));

    /* Keep dry ground outside river valleys cleanly above the water level so
     * spawn, camps and forest floor never form accidental flooded puddles. */
    fx dry_floor = WORLD_WATER_LEVEL + FX_RATIO(45, 100);
    if (h < dry_floor) h = PG_MAX(dry_floor + (h - dry_floor) / 8, WORLD_WATER_LEVEL + FX_RATIO(2, 10));

    /* a brook's bed, a little below the land it winds through */
    fx cut = brook_depth_at(seed, x, z);
    if (cut > 0) h = PG_MAX(h - cut, PG_MIN(h, WORLD_WATER_LEVEL + FX_RATIO(15, 100)));

    /* Carve a gentle terraced river valley down to a wadeable gravel bed. */
    fx rd = world_river_distance(seed, x, z);
    fx outer = WORLD_RIVER_HALF_WIDTH + WORLD_BANK_WIDTH + FX_INT(8);
    if (rd < outer) {
        fx bed = WORLD_WATER_LEVEL - FX_RATIO(85, 100);
        if (rd < WORLD_RIVER_HALF_WIDTH) {
            fx inner = fx_div(rd, WORLD_RIVER_HALF_WIDTH);
            fx depth = smoothstep01(FX_ONE - inner);
            h = bed + fx_mul(WORLD_WATER_LEVEL - bed, FX_ONE - depth);
        } else {
            fx t = smoothstep01(fx_div(rd - WORLD_RIVER_HALF_WIDTH, outer - WORLD_RIVER_HALF_WIDTH));
            h = WORLD_WATER_LEVEL + fx_mul(h - WORLD_WATER_LEVEL, t);
        }
    }
    return h;
}

fx world_height(u64 seed, fx x, fx z)
{
    return plots_level(seed, x, z, world_height_unbuilt(seed, x, z));
}

fx world_height_unbuilt(u64 seed, fx x, fx z)
{
    fx h = world_height_uncascaded(seed, x, z);
    /* now and then a stream falls in steps down a bank into the river */
    Cascade near[CASCADE_MAX_NEAR];
    u32 n = world_cascades_near(seed, x, z, 0, near, CASCADE_MAX_NEAR);
    for (u32 i = 0; i < n; ++i) {
        fx s, t;
        cascade_local(&near[i], x, z, &s, &t);
        h = cascade_shape(&near[i], h, s, t);
    }
    return h;
}

i32 world_block_level(fx h00, fx h10, fx h01, fx h11, i32 i, i32 j)
{
    const i64 u = 2 * i + 1, v = 2 * j + 1;   /* eighths of a metre */
    i64 h = (h00 * (8 - u) + h10 * u) * (8 - v) + (h01 * (8 - u) + h11 * u) * v;   /* 64 times the height */
    return (i32)((h + 32 * (i64)WORLD_BLOCK) >> (FX_SHIFT - 2 + 6));   /* rounded to a whole block */
}

/* The land at a point of the metre grid. Feet ask for the same few points
 * every tick, so each thread keeps its last answers. */
static fx metre_height(u64 seed, i32 x, i32 z)
{
    enum { SIDE = 64 };
    typedef struct { u64 seed; i32 x, z; fx height; bool known; } Entry;
    static PG_TLS Entry cache[SIDE][SIDE];
    Entry *e = &cache[z & (SIDE - 1)][x & (SIDE - 1)];
    if (!e->known || e->seed != seed || e->x != x || e->z != z)
        *e = (Entry){ seed, x, z, world_height(seed, FX_INT(x), FX_INT(z)), true };
    return e->height;
}

fx world_block_top(u64 seed, fx x, fx z)
{
    i32 mx = fx_to_int(x), mz = fx_to_int(z);
    i32 level = world_block_level(metre_height(seed, mx, mz), metre_height(seed, mx + 1, mz),
                                  metre_height(seed, mx, mz + 1), metre_height(seed, mx + 1, mz + 1),
                                  (x - FX_INT(mx)) / WORLD_BLOCK, (z - FX_INT(mz)) / WORLD_BLOCK);
    return level * WORLD_BLOCK;
}

static fx forest_density(u64 seed, fx x, fx z)
{
    /* Broad land types make the same forest feel like different places:
     * open moors, bright groves, ordinary woods and close thickets. */
    fx d = FX_RATIO(25, 100) + fx_mul(value_noise(LAYER_SEED(seed, 4), x, z, 7), FX_RATIO(60, 100));
    switch (world_biome(seed, x, z)) {
    case WORLD_BIOME_MOOR:    d = fx_mul(d, FX_RATIO(45, 100)); break;
    case WORLD_BIOME_GROVE:   d = fx_mul(d, FX_RATIO(70, 100)); break;
    case WORLD_BIOME_THICKET: d = PG_MIN(d + FX_RATIO(15, 100), FX_RATIO(95, 100)); break;
    default: break;
    }
    return PG_CLAMP(d, FX_RATIO(12, 100), FX_RATIO(95, 100));
}

WorldBiome world_biome(u64 seed, fx x, fx z)
{
    fx n = value_noise(LAYER_SEED(seed, 6), x, z, 8);
    if (n < FX_RATIO(28, 100)) return WORLD_BIOME_MOOR;
    if (n < FX_RATIO(45, 100)) return WORLD_BIOME_GROVE;
    if (n < FX_RATIO(72, 100)) return WORLD_BIOME_WOODLAND;
    return WORLD_BIOME_THICKET;
}

fx world_forest_density(u64 seed, fx x, fx z) { return forest_density(seed, x, z); }

/* ------------------------------------------------------------- corruption */

/* The region of one 128 m cell, if it has one: a jittered centre, a radius
 * and a kind, all from one hash. */
typedef struct CorruptRegion { u8 kind; fx x, z, radius; } CorruptRegion;

static CorruptRegion corruption_region(u64 seed, i32 cx, i32 cz)
{
    CorruptRegion r = { CORRUPTION_NONE, 0, 0, 0 };
    u32 h = lattice_hash(LAYER_SEED(seed, 11), cx, cz);
    if ((h & 0xFF) >= 90) return r;                        /* about 35 % of cells */
    const i32 cell = 1 << WORLD_CORRUPTION_CELL_SHIFT;
    r.kind   = (h >> 8) & 1 ? CORRUPTION_HEX : CORRUPTION_BLIGHT;
    r.x      = FX_INT(cx * cell + 24 + (i32)((h >> 9) % 80u));
    r.z      = FX_INT(cz * cell + 24 + (i32)((h >> 16) % 80u));
    r.radius = FX_INT(28 + (i32)((h >> 23) % 26u));
    if (v3fx_length_xz(v3fx(r.x, 0, r.z)) < WORLD_CORRUPTION_SAFE_RADIUS + r.radius) r.kind = CORRUPTION_NONE;
    return r;
}

CorruptionSample world_corruption(u64 seed, fx x, fx z)
{
    CorruptionSample best = { CORRUPTION_NONE, 0 };
    i32 cx = x >> (FX_SHIFT + WORLD_CORRUPTION_CELL_SHIFT), cz = z >> (FX_SHIFT + WORLD_CORRUPTION_CELL_SHIFT);
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            CorruptRegion r = corruption_region(seed, cx + dx, cz + dz);
            if (r.kind == CORRUPTION_NONE) continue;
            fx d = v3fx_length_xz(v3fx(x - r.x, 0, z - r.z));
            if (d >= r.radius) continue;
            /* a ragged edge: noise pushes the border in and out by a few metres */
            fx wobble = fx_mul(value_noise(LAYER_SEED(seed, 12), x, z, 3) - FX_HALF, FX_INT(8));
            fx s = fx_div(r.radius - d + wobble, r.radius);
            if (s <= 0) continue;
            s = smoothstep01(PG_MIN(fx_mul(s, FX_INT(2)), FX_ONE));  /* full strength in the inner half */
            if (s > best.strength) { best.kind = r.kind; best.strength = s; }
        }
    }
    return best;
}

#define PUZZLE_MAX_RISE FX_RATIO(24, 10)   /* a puzzle's stones must see each other */
#define ARENA_MAX_RISE  FX_INT(5)          /* a pack's ground is no cliff */

fx world_ground_rise(u64 seed, fx x, fx z, fx radius)
{
    fx lo = world_height_uncascaded(seed, x, z), hi = lo;
    for (int k = 0; k < 4; ++k) {
        Angle a = (Angle)(k * ANGLE_QUARTER);
        fx h = world_height_uncascaded(seed, x + fx_mul(fx_sin(a), radius), z + fx_mul(fx_cos(a), radius));
        lo = PG_MIN(lo, h);
        hi = PG_MAX(hi, h);
    }
    return hi - lo;
}

/* Dry and level enough to set a ring of stones on. */
static bool puzzle_ground(u64 seed, fx x, fx z, fx radius)
{
    if (world_river_distance(seed, x, z) < WORLD_RIVER_HALF_WIDTH + WORLD_BANK_WIDTH + radius) return false;
    if (world_brook_distance(seed, x, z) < WORLD_BROOK_OUTER + radius) return false;
    return world_ground_rise(seed, x, z, radius) < PUZZLE_MAX_RISE;
}

WorldEncounter world_encounter_spot(u64 seed, i32 cx, i32 cz)
{
    WorldEncounter e = { 0 };
    e.cell_x = cx;
    e.cell_z = cz;
    u32 h = lattice_hash(LAYER_SEED(seed, 24), cx, cz);
    if ((h & 0xFFu) >= 150u) return e;       /* about 60 % of cells have one */

    const i32 cell = WORLD_ENCOUNTER_CELL_METRES;
    e.x = FX_INT(cx * cell + 12 + (i32)((h >> 8) % 40u));
    e.z = FX_INT(cz * cell + 12 + (i32)((h >> 16) % 40u));
    e.radius = FX_INT(8 + (i32)((h >> 24) % 5u));
    if (v3fx_length_xz(v3fx(e.x, 0, e.z)) < WORLD_ENCOUNTER_SAFE_RADIUS + e.radius) return e;
    u32 kind_hash = lattice_hash(LAYER_SEED(seed, 25), cx, cz);
    u32 roll = kind_hash & 7u;   /* one in eight is an elite's ground, two in eight hold a puzzle */
    e.kind = roll == 0 ? WORLD_ENCOUNTER_ELITE : roll <= 2 ? WORLD_ENCOUNTER_PUZZLE : WORLD_ENCOUNTER_PACK;
    return e;
}

WorldEncounter world_encounter_candidate(u64 seed, i32 cx, i32 cz)
{
    WorldEncounter e = world_encounter_spot(seed, cx, cz);
    if (e.kind == WORLD_ENCOUNTER_PUZZLE && !puzzle_ground(seed, e.x, e.z, e.radius)) e.kind = WORLD_ENCOUNTER_PACK;
    return e;
}

WorldEncounter world_encounter(u64 seed, i32 cx, i32 cz)
{
    WorldEncounter e = world_encounter_candidate(seed, cx, cz);
    if (e.kind == WORLD_ENCOUNTER_NONE) return e;

    /* Full validation is only needed when an arena is drawn or wakes, not
     * for every prop/collision query. */
    if (world_road_distance(seed, e.x, e.z) < ROAD_HALF_WIDTH + e.radius + FX_INT(2)) {
        e.kind = WORLD_ENCOUNTER_NONE;
        return e;
    }
    if (world_ground_rise(seed, e.x, e.z, e.radius) > ARENA_MAX_RISE) {
        e.kind = WORLD_ENCOUNTER_NONE;
        return e;
    }
    i32 scx = world_site_cell(e.x), scz = world_site_cell(e.z);
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            Site s = world_site(seed, scx + dx, scz + dz);
            if (s.kind == SITE_NONE) continue;
            if (v3fx_length_xz(v3fx(e.x - s.x, 0, e.z - s.z)) < e.radius + s.radius + FX_INT(4)) {
                e.kind = WORLD_ENCOUNTER_NONE;
                return e;
            }
        }
    }
    return e;
}

static bool is_conifer_land(u64 seed, fx x, fx z, fx height)
{
    WorldBiome biome = world_biome(seed, x, z);
    if (biome == WORLD_BIOME_THICKET) return true;
    if (biome == WORLD_BIOME_GROVE || biome == WORLD_BIOME_MOOR) return height > FX_INT(3);
    return value_noise(LAYER_SEED(seed, 5), x, z, 6) > FX_RATIO(55, 100) || height > FX_INT(2);
}

/* ------------------------------------------------------------- placement */

#define TREE_LINE      FX_INT(72)   /* metres up */
#define TREE_LINE_FADE FX_INT(30)
#define CLIFF_STEEP    FX_INT(6)    /* rise across a 4 m cell */

static void make_prop(WorldProp *p, Rng *rng, PropKind kind, fx x, fx z)
{
    const PropDef *d = &PROPS[kind];
    p->kind   = (u16)kind;
    p->x      = x;
    p->z      = z;
    p->yaw    = (Angle)rng_range(rng, 0, ANGLE_FULL_TURN - 1);
    p->scale  = d->min_scale + rng_range(rng, 0, d->max_scale - d->min_scale);
    p->radius = fx_mul(d->collision_radius, p->scale);
}

static fx random_in_cell(Rng *rng, i32 cell_origin_m)
{
    /* stay 0.5 m away from cell edges so neighbours never sit on top of each other */
    return FX_INT(cell_origin_m) + FX_HALF + rng_range(rng, 0, FX_INT(WORLD_CELL_METRES) - FX_ONE);
}

/* What a chunk must keep clear of: the roads through it and the sites
 * reaching into it, gathered once so each cell only tests a few. */
typedef struct ChunkClearance {
    RoadSegment roads[ROAD_MAX_NEAR];
    u32         road_count;
    Site        sites[9];
    u32         site_count;
    WorldEncounter encounters[9];
    u32         encounter_count;
} ChunkClearance;

static void gather_clearance(u64 seed, i32 cx, i32 cz, ChunkClearance *c)
{
    const fx margin = FX_INT(8) + ROAD_HALF_WIDTH;   /* road bends stay within 5 m */
    fx x0 = FX_INT(cx * WORLD_CHUNK_METRES), z0 = FX_INT(cz * WORLD_CHUNK_METRES);
    fx x1 = x0 + FX_INT(WORLD_CHUNK_METRES), z1 = z0 + FX_INT(WORLD_CHUNK_METRES);
    i32 scx = world_site_cell(x0), scz = world_site_cell(z0);   /* a chunk lies inside one site cell */

    RoadSegment near[ROAD_MAX_NEAR];
    u32 n = world_roads_near(seed, scx, scz, near, ROAD_MAX_NEAR);
    c->road_count = 0;
    for (u32 i = 0; i < n; ++i) {
        const RoadSegment *r = &near[i];
        if (PG_MAX(r->ax, r->bx) + margin < x0 || PG_MIN(r->ax, r->bx) - margin > x1 ||
            PG_MAX(r->az, r->bz) + margin < z0 || PG_MIN(r->az, r->bz) - margin > z1) continue;
        c->roads[c->road_count++] = *r;
    }

    c->site_count = 0;
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            Site s = world_site(seed, scx + dx, scz + dz);
            if (s.kind == SITE_NONE) continue;
            if (s.x + s.radius < x0 || s.x - s.radius > x1 || s.z + s.radius < z0 || s.z - s.radius > z1) continue;
            c->sites[c->site_count++] = s;
        }
    }

    c->encounter_count = 0;
    i32 ecx = world_encounter_coord((x0 + x1) / 2), ecz = world_encounter_coord((z0 + z1) / 2);
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            WorldEncounter e = world_encounter_candidate(seed, ecx + dx, ecz + dz);
            if (e.kind == WORLD_ENCOUNTER_NONE) continue;
            fx encounter_margin = e.radius + FX_INT(2);
            if (e.x + encounter_margin < x0 || e.x - encounter_margin > x1 || e.z + encounter_margin < z0 || e.z - encounter_margin > z1) continue;
            bool blocked = false;
            for (u32 r = 0; r < c->road_count && !blocked; ++r)
                blocked = road_segment_distance(&c->roads[r], e.x, e.z) < ROAD_HALF_WIDTH + e.radius + FX_INT(2);
            i32 esx = world_site_cell(e.x), esz = world_site_cell(e.z);
            for (i32 sz = -1; sz <= 1 && !blocked; ++sz)
                for (i32 sx = -1; sx <= 1 && !blocked; ++sx) {
                    Site s = world_site(seed, esx + sx, esz + sz);
                    if (s.kind != SITE_NONE && v3fx_length_xz(v3fx(e.x - s.x, 0, e.z - s.z)) < e.radius + s.radius + FX_INT(4))
                        blocked = true;
                }
            if (!blocked) c->encounters[c->encounter_count++] = e;
        }
    }
}

static fx clearance_road_distance(const ChunkClearance *c, fx x, fx z)
{
    fx best = ROAD_FAR;
    for (u32 i = 0; i < c->road_count; ++i) best = PG_MIN(best, road_segment_distance(&c->roads[i], x, z) - (c->roads[i].bridge ? FX_RATIO(15, 10) : 0));   /* a bridge is wider */
    return best;
}

static bool in_site(const ChunkClearance *c, fx x, fx z)
{
    for (u32 i = 0; i < c->site_count; ++i)
        if (v3fx_length_xz(v3fx(x - c->sites[i].x, 0, z - c->sites[i].z)) < c->sites[i].radius) return true;
    return false;
}

static bool in_encounter(const ChunkClearance *c, fx x, fx z, fx margin)
{
    for (u32 i = 0; i < c->encounter_count; ++i) {
        const WorldEncounter *e = &c->encounters[i];
        if (v3fx_length_xz(v3fx(x - e->x, 0, z - e->z)) < e->radius + margin) return true;
    }
    return false;
}

static bool in_cascade_channel(const Cascade *list, u32 count, fx x, fx z, fx margin)
{
    for (u32 i = 0; i < count; ++i) {
        fx s, t;
        cascade_local(&list[i], x, z, &s, &t);
        if (s > -FX_INT(1) - margin && s < list[i].length + FX_INT(3) + margin &&
            fx_abs(t) < list[i].half_width + CASCADE_BANK + margin) return true;
    }
    return false;
}

/* The boulders, ferns and the odd haunted tree of one cascade that stand in
 * chunk (cx, cz). Every roll is made for every piece, in or out of the chunk. */
static u32 cascade_props(const Cascade *c, i32 cx, i32 cz, WorldProp *out, u32 n, u32 max)
{
    Rng r;
    rng_seed(&r, c->seed, 8);
    for (int piece = 0; piece < 3 + 2 * CASCADE_MAX_STEPS + 12 + 5; ++piece) {
        fx s, t;
        PropKind kind;
        bool keep = true;
        i32 roll = rng_range(&r, 0, 99);
        fx js = rng_range(&r, -FX_HALF, FX_HALF), jt = rng_range(&r, 0, FX_RATIO(8, 10));
        if (piece == 0) {                       /* the spring wells up under a heap of boulders */
            kind = PROP_ROCK_MOSSY_C;
            s = c->length + FX_RATIO(18, 10) + js / 2;
            t = js;
        } else if (piece < 3) {                 /* and a haunted tree watches over it */
            kind = piece == 1 ? PROP_TREE_SPOOKY_B : PROP_TREE_SPOOKY_A;
            keep = roll < (piece == 1 ? 55 : 30);
            s = c->length + FX_INT(4) + jt * 3;
            t = (piece == 1 ? FX_INT(5) : -FX_INT(6)) + js * 2;
        } else if (piece < 3 + 2 * CASCADE_MAX_STEPS) {  /* boulders flank every fall */
            int k = 1 + (piece - 3) / 2;
            fx side = (piece - 3) & 1 ? FX_ONE : -FX_ONE;
            keep = k <= c->steps && roll < 80;
            if (k > c->steps) k = c->steps;
            kind = roll < 40 ? PROP_ROCK_MOSSY_A : PROP_ROCK_MOSSY_B;
            s = (c->rise_start[k] + c->rise_end[k]) / 2 + js;
            t = fx_mul(side, c->half_width + FX_ONE + jt);
        } else if (piece >= 3 + 2 * CASCADE_MAX_STEPS + 12) {   /* dead wood washed onto the banks */
            kind = roll < 45 ? PROP_LOG_FALLEN : PROP_BRANCH_FALLEN;
            keep = roll < 80;
            s = FX_ONE + fx_mul(c->length + FX_INT(3), (fx)rng_range(&r, 0, FX_ONE));
            t = (roll & 1) ? c->half_width + FX_INT(2) + jt * 3 : -(c->half_width + FX_INT(2) + jt * 3);
        } else {                                /* ferns on the damp banks */
            kind = roll < 60 ? PROP_FERN_A : PROP_FERN_B;
            s = FX_ONE + fx_mul(c->length + FX_ONE, (fx)rng_range(&r, 0, FX_ONE));
            t = (roll & 1) ? c->half_width + FX_RATIO(15, 10) + jt * 2 : -(c->half_width + FX_RATIO(15, 10) + jt * 2);
        }
        fx x, z;
        cascade_world(c, s, t, &x, &z);
        WorldProp p;
        make_prop(&p, &r, kind, x, z);
        if (keep && n < max && world_chunk_coord(x) == cx && world_chunk_coord(z) == cz) out[n++] = p;
    }
    return n;
}

typedef fx CornerHeights[WORLD_CELLS_PER_SIDE + 1][WORLD_CELLS_PER_SIDE + 1];

/* Metres the ground rises across one cell, along both axes together. */
static fx cell_steepness(CornerHeights h, int i, int j)
{
    return (fx_abs(h[j][i + 1] - h[j][i]) + fx_abs(h[j + 1][i + 1] - h[j + 1][i]) +
            fx_abs(h[j + 1][i] - h[j][i]) + fx_abs(h[j + 1][i + 1] - h[j][i + 1])) / 2;
}

u32 world_chunk_props(u64 seed, i32 cx, i32 cz, WorldProp *out, u32 max)
{
    Cascade falls[CASCADE_MAX_NEAR];
    const fx half_chunk = FX_INT(WORLD_CHUNK_METRES / 2);
    u32 fall_count = world_cascades_near(seed, FX_INT(cx * WORLD_CHUNK_METRES) + half_chunk,
                                         FX_INT(cz * WORLD_CHUNK_METRES) + half_chunk, FX_INT(24), falls, CASCADE_MAX_NEAR);
    /* ground height at the cell corners, for how steep each cell is
     * (before cascades: their banks get their own boulders) */
    CornerHeights corner;
    for (int j = 0; j <= WORLD_CELLS_PER_SIDE; ++j)
        for (int i = 0; i <= WORLD_CELLS_PER_SIDE; ++i)
            corner[j][i] = world_height_uncascaded(seed, FX_INT(cx * WORLD_CHUNK_METRES + i * WORLD_CELL_METRES),
                                                   FX_INT(cz * WORLD_CHUNK_METRES + j * WORLD_CELL_METRES));
    /* Now and then a cell holds something big: a tree older than the roads,
     * or what is left of a hall of the old kings. Its neighbours stay clear. */
    const i32 ox0 = cx * WORLD_CHUNK_METRES, oz0 = cz * WORLD_CHUNK_METRES;
    /* gloom changes over hundreds of metres: the chunk's corners are enough */
    fx g00 = world_gloom(seed, FX_INT(ox0), FX_INT(oz0)), g10 = world_gloom(seed, FX_INT(ox0 + WORLD_CHUNK_METRES), FX_INT(oz0));
    fx g01 = world_gloom(seed, FX_INT(ox0), FX_INT(oz0 + WORLD_CHUNK_METRES));
    fx g11 = world_gloom(seed, FX_INT(ox0 + WORLD_CHUNK_METRES), FX_INT(oz0 + WORLD_CHUNK_METRES));
#define CHUNK_GLOOM(px, pz) chunk_gloom(g00, g10, g01, g11, (px) - FX_INT(ox0), (pz) - FX_INT(oz0))
    enum { BIG_NONE = 0, BIG_ANCIENT, BIG_RUIN };
    u8 big[WORLD_CELLS_PER_SIDE][WORLD_CELLS_PER_SIDE];
    bool shaded[WORLD_CELLS_PER_SIDE][WORLD_CELLS_PER_SIDE];
    memset(big, 0, sizeof big);
    memset(shaded, 0, sizeof shaded);
    for (int j = 1; j < WORLD_CELLS_PER_SIDE - 1; ++j) {
        for (int i = 1; i < WORLD_CELLS_PER_SIDE - 1; ++i) {
            if (big[j - 1][i - 1] || big[j - 1][i] || big[j - 1][i + 1] || big[j][i - 1]) continue;
            i32 gx = cx * WORLD_CELLS_PER_SIDE + i, gz = cz * WORLD_CELLS_PER_SIDE + j;
            u32 h = lattice_hash(LAYER_SEED(seed, 58), gx, gz);
            fx mx = FX_INT(gx * WORLD_CELL_METRES + WORLD_CELL_METRES / 2), mz = FX_INT(gz * WORLD_CELL_METRES + WORLD_CELL_METRES / 2);
            if (v3fx_length_xz(v3fx(mx, 0, mz)) < WORLD_SPAWN_CLEARING + FX_INT(30)) continue;
            if ((h & 1023u) >= 50u && ((h >> 10) & 1023u) >= 4u) continue;
            fx g = CHUNK_GLOOM(mx, mz);
            if (cell_steepness(corner, i, j) > FX_INT(4)) continue;   /* they stand on good ground */
            u32 ancient = 6u + (u32)fx_to_int(g * 44);          /* per 1024 cells */
            if ((h & 1023u) < ancient) big[j][i] = BIG_ANCIENT;
            else if (((h >> 10) & 1023u) < 4u && g > FX_RATIO(3, 10)) big[j][i] = BIG_RUIN;
        }
    }
    for (int j = 0; j < WORLD_CELLS_PER_SIDE; ++j)
        for (int i = 0; i < WORLD_CELLS_PER_SIDE; ++i)
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    int a = j + dj, b = i + di;
                    if ((dj || di) && a >= 0 && b >= 0 && a < WORLD_CELLS_PER_SIDE && b < WORLD_CELLS_PER_SIDE && big[a][b])
                        shaded[j][i] = true;
                }

    Rng rng;
    rng_seed(&rng, (u64)lattice_hash(LAYER_SEED(seed, 9), cx, cz) | ((u64)lattice_hash(seed, cz, cx) << 32), 3);
    ChunkClearance clear;
    gather_clearance(seed, cx, cz, &clear);
    u32 n = 0;

    for (int j = 0; j < WORLD_CELLS_PER_SIDE; ++j) {
        for (int i = 0; i < WORLD_CELLS_PER_SIDE; ++i) {
            i32 ox = cx * WORLD_CHUNK_METRES + i * WORLD_CELL_METRES;
            i32 oz = cz * WORLD_CHUNK_METRES + j * WORLD_CELL_METRES;

            /* Every roll happens whether or not it is used, so one cell's
             * outcome never shifts the random numbers of the next. */
            fx x = random_in_cell(&rng, ox), z = random_in_cell(&rng, oz);
            fx roll = rng_range(&rng, 0, FX_ONE - 1);
            u32 pick_seed = rng_next(&rng);
            fx cover_x = random_in_cell(&rng, ox), cover_z = random_in_cell(&rng, oz);
            WorldBiome biome = world_biome(seed, x, z);
            u32 cover_percent = biome == WORLD_BIOME_MOOR ? 48u : biome == WORLD_BIOME_THICKET ? 86u : 70u;
            bool cover = rng_range(&rng, 0, 99) < (i32)cover_percent;
            u32 cover_seed = rng_next(&rng);

            Rng pick;
            rng_seed(&pick, pick_seed, 4);
            bool in_clearing = v3fx_length_xz(v3fx(x, 0, z)) < WORLD_SPAWN_CLEARING;
            fx density = forest_density(seed, x, z);
            fx gloom = CHUNK_GLOOM(x, z);
            /* friendly country opens into glades; the black woods close in */
            fx tree_chance = fx_mul(fx_mul(density, FX_RATIO(55, 100)), FX_RATIO(55, 100) + fx_mul(gloom, FX_RATIO(75, 100)));
            fx feature_chance = biome == WORLD_BIOME_MOOR ? FX_RATIO(22, 100) : FX_RATIO(12, 100);
            const WeightedProp *feature_table = biome == WORLD_BIOME_MOOR ? FEATURES_MOOR : FEATURES;
            u32 feature_count = biome == WORLD_BIOME_MOOR ? ARRAY_COUNT(FEATURES_MOOR) : ARRAY_COUNT(FEATURES);
            if (gloom > FX_RATIO(68, 100) && biome != WORLD_BIOME_MOOR) {
                feature_table = FEATURES_GLOOM;
                feature_count = ARRAY_COUNT(FEATURES_GLOOM);
                feature_chance += FX_RATIO(6, 100);
            }
            BrookSample brook = world_brook(seed, x, z);
            bool by_brook = brook.strength > FX_RATIO(15, 100) && brook.dist < WORLD_BROOK_OUTER + FX_INT(3);
            /* terrace risers and steep banks: fewer trees, more boulders */
            fx steep = cell_steepness(corner, i, j);
            /* the woods thin out up the mountains and stop at the bare tops */
            tree_chance = fx_mul(tree_chance, FX_ONE - smoothstep01(clamp01(fx_div(corner[j][i] - TREE_LINE, TREE_LINE_FADE))));
            if (!in_clearing && steep > CLIFF_STEEP) {   /* nothing holds on a cliff but the odd boulder */
                tree_chance = 0;
                feature_chance = FX_RATIO(5, 100);
                feature_table = FEATURES_STEEP;
                feature_count = ARRAY_COUNT(FEATURES_STEEP);
            } else if (!in_clearing && steep > FX_RATIO(17, 10)) {   /* over 1.7 m across a 4 m cell */
                tree_chance = fx_mul(tree_chance, FX_RATIO(6, 10));
                feature_chance += FX_RATIO(20, 100);
                feature_table = FEATURES_STEEP;
                feature_count = ARRAY_COUNT(FEATURES_STEEP);
            }

            if (by_brook) {   /* the banks: stones and ferns, fewer trees */
                tree_chance = fx_mul(tree_chance, FX_RATIO(5, 10));
                feature_table = FEATURES_BROOK;
                feature_count = ARRAY_COUNT(FEATURES_BROOK);
                feature_chance += FX_RATIO(25, 100);
            }

            if (!in_clearing && n < max && (big[j][i] || !shaded[j][i])) {
                WorldProp p = { 0 };
                bool placed = true;
                if (big[j][i]) {
                    fx bx = FX_INT(ox + WORLD_CELL_METRES / 2) + (x - FX_INT(ox + WORLD_CELL_METRES / 2)) / 4;
                    fx bz = FX_INT(oz + WORLD_CELL_METRES / 2) + (z - FX_INT(oz + WORLD_CELL_METRES / 2)) / 4;
                    x = bx; z = bz;
                    PropKind kind = big[j][i] == BIG_RUIN ? PROP_RUIN_COLUMNS
                                  : gloom > FX_RATIO(62, 100) ? PROP_TREE_ANCIENT_DARK : PROP_TREE_ANCIENT;
                    make_prop(&p, &pick, kind, x, z);
                } else if (roll < tree_chance) {
                    PropKind kind;
                    /* corruption kills the woods: most trees in it are dead */
                    fx rot = world_corruption(seed, x, z).strength;
                    i32 dead_percent = (biome == WORLD_BIOME_THICKET ? 15 : 9) + fx_to_int(rot * 70) +
                                       fx_to_int(PG_MAX(gloom - FX_RATIO(55, 100), 0) * 60);
                    if (rng_range(&pick, 0, 99) < dead_percent) kind = pick_weighted(&pick, TREES_DEAD, ARRAY_COUNT(TREES_DEAD));
                    else if (is_conifer_land(seed, x, z, world_height_uncascaded(seed, x, z)))
                        kind = pick_weighted(&pick, TREES_CONIFER, ARRAY_COUNT(TREES_CONIFER));
                    else kind = pick_weighted(&pick, TREES_DECIDUOUS, ARRAY_COUNT(TREES_DECIDUOUS));
                    make_prop(&p, &pick, kind, x, z);
                } else if (roll < tree_chance + feature_chance) {
                    make_prop(&p, &pick, pick_weighted(&pick, feature_table, feature_count), x, z);
                } else {
                    placed = false;
                }
                /* Roads, sites, rivers and hunting arenas stay walkable. */
                if (placed && !in_site(&clear, x, z) && !in_encounter(&clear, x, z, p.radius + FX_RATIO(1, 2)) &&
                    world_river_distance(seed, x, z) >= WORLD_RIVER_HALF_WIDTH + FX_RATIO(15, 10) &&
                    clearance_road_distance(&clear, x, z) >= ROAD_HALF_WIDTH + p.radius + FX_RATIO(6, 10) &&
                    !in_cascade_channel(falls, fall_count, x, z, p.radius + FX_RATIO(6, 10)) &&
                    !(brook.strength > FX_RATIO(15, 100) &&
                      brook.dist < (p.radius > 0 ? WORLD_BROOK_OUTER + p.radius : WORLD_BROOK_HALF_WIDTH + FX_RATIO(3, 10))) &&
                    !plots_near(seed, x, z, p.radius + FX_RATIO(5, 10)))   /* a castle or a town's wall may reach out of its site */
                    out[n++] = p;
            }

            /* Ruins are overgrown, but the beaten track, river bed and floors stay bare. */
            if (cover && n < max && clearance_road_distance(&clear, cover_x, cover_z) >= ROAD_HALF_WIDTH &&
                world_river_distance(seed, cover_x, cover_z) >= WORLD_RIVER_HALF_WIDTH &&
                !in_cascade_channel(falls, fall_count, cover_x, cover_z, 0) &&
                !(by_brook && world_brook_distance(seed, cover_x, cover_z) < WORLD_BROOK_HALF_WIDTH + FX_RATIO(2, 10)) &&
                !plots_near(seed, cover_x, cover_z, FX_RATIO(3, 10))) {
                Rng c;
                rng_seed(&c, cover_seed, 5);
                const WeightedProp *table = GROUND_COVER;
                u32 count = ARRAY_COUNT(GROUND_COVER);
                if (biome == WORLD_BIOME_MOOR) { table = GROUND_COVER_MOOR; count = ARRAY_COUNT(GROUND_COVER_MOOR); }
                else if (gloom > FX_RATIO(68, 100)) { table = GROUND_COVER_GLOOM; count = ARRAY_COUNT(GROUND_COVER_GLOOM); }
                else if (gloom < FX_RATIO(3, 10)) { table = GROUND_COVER_COZY; count = ARRAY_COUNT(GROUND_COVER_COZY); }
                else if (biome == WORLD_BIOME_THICKET) { table = GROUND_COVER_THICKET; count = ARRAY_COUNT(GROUND_COVER_THICKET); }
                make_prop(&out[n++], &c, pick_weighted(&c, table, count), cover_x, cover_z);
            }
        }
    }
    /* Cascades come last, so the cell props keep their places in the list
     * (felled trees are named by them). */
    for (u32 i = 0; i < fall_count; ++i) n = cascade_props(&falls[i], cx, cz, out, n, max);
    return n;
}

/* -------------------------------------------------------------- collision */

/* Everything solid is a circle (trunks, rocks, towers, pillars) or a box
 * turned by a yaw (walls). To whoever walks on the land both are infinitely
 * tall columns; world_resolve_circle_above asks for their height. */
typedef struct Solid {
    fx    x, z;
    fx    radius;                   /* circle */
    bool  box;
    Angle yaw;                      /* box: half_length along (sin yaw, cos yaw) */
    fx    half_length, half_width;
    fx    height;                   /* above the ground at (x, z) */
} Solid;

/* How far, and which way, to push a circle at (x, z) out of a solid.
 * Returns false if they do not touch. */
static bool solid_push(const Solid *s, fx x, fx z, fx r, fx *push_x, fx *push_z)
{
    fx dx = x - s->x, dz = z - s->z;
    if (!s->box) {
        fx min_dist = r + s->radius;
        if (fx_abs(dx) >= min_dist || fx_abs(dz) >= min_dist) return false;  /* cheap reject */
        fx dist = v3fx_length_xz(v3fx(dx, 0, dz));
        if (dist >= min_dist) return false;
        Vec3fx n = dist > 0 ? v3fx_normalize_xz(v3fx(dx, 0, dz)) : v3fx(FX_ONE, 0, 0);
        *push_x = fx_mul(n.x, min_dist - dist);
        *push_z = fx_mul(n.z, min_dist - dist);
        return true;
    }

    fx reach = r + s->half_length + s->half_width;
    if (fx_abs(dx) >= reach || fx_abs(dz) >= reach) return false;
    /* into the box's frame and back: the matrix [sin cos; cos -sin] is its own inverse */
    fx sn = fx_sin(s->yaw), cs = fx_cos(s->yaw);
    fx along = fx_mul(dx, sn) + fx_mul(dz, cs), side = fx_mul(dx, cs) - fx_mul(dz, sn);
    fx ca = PG_CLAMP(along, -s->half_length, s->half_length), cside = PG_CLAMP(side, -s->half_width, s->half_width);
    fx pa, ps;
    if (ca != along || cside != side) {             /* outside: push from the nearest point */
        fx da = along - ca, ds = side - cside;
        fx dist = v3fx_length_xz(v3fx(da, 0, ds));
        if (dist >= r || dist == 0) return false;
        pa = fx_mul(fx_div(da, dist), r - dist);
        ps = fx_mul(fx_div(ds, dist), r - dist);
    } else if (s->half_length - fx_abs(along) < s->half_width - fx_abs(side)) {   /* inside: out the short way */
        pa = (along >= 0 ? 1 : -1) * (s->half_length - fx_abs(along) + r);
        ps = 0;
    } else {
        pa = 0;
        ps = (side >= 0 ? 1 : -1) * (s->half_width - fx_abs(side) + r);
    }
    *push_x = fx_mul(pa, sn) + fx_mul(ps, cs);
    *push_z = fx_mul(pa, cs) - fx_mul(ps, sn);
    return true;
}

/* Collision asks for the same few chunks many times a tick, and making one
 * costs far more than everything else in a tick. Each thread keeps the last
 * ones it made; the answer is the same with or without. The pointer is good
 * until this thread asks for a chunk that shares its place. */
#define PROP_CACHE_SIDE 8

static const WorldProp *chunk_props_cached(u64 seed, i32 cx, i32 cz, u32 *count)
{
    typedef struct { u64 seed; i32 cx, cz; bool used; u32 count; WorldProp props[WORLD_MAX_PROPS_PER_CHUNK]; } Entry;
    static PG_TLS Entry cache[PROP_CACHE_SIDE][PROP_CACHE_SIDE];
    Entry *e = &cache[cz & (PROP_CACHE_SIDE - 1)][cx & (PROP_CACHE_SIDE - 1)];
    if (!e->used || e->seed != seed || e->cx != cx || e->cz != cz) {
        e->count = world_chunk_props(seed, cx, cz, e->props, WORLD_MAX_PROPS_PER_CHUNK);
        e->seed = seed;
        e->cx = cx;
        e->cz = cz;
        e->used = true;
    }
    *count = e->count;
    return e->props;
}

typedef bool (*SolidVisitor)(const Solid *s, void *ctx);

/* Calls 'visit' for each solid near a circle: props of the chunks it might
 * touch, then the walls of sites it might reach, in a fixed order. Stops
 * early if the visitor returns true. */
void world_felled_mask(const WorldFelled *felled, i32 cx, i32 cz, u64 mask[2])
{
    mask[0] = mask[1] = 0;
    if (!felled) return;
    u32 n = PG_MIN(felled->count, (u32)WORLD_MAX_FELLED);
    for (u32 i = 0; i < n; ++i) {
        const FelledTree *t = &felled->trees[i];
        if (t->cx == cx && t->cz == cz && t->index < 128) mask[t->index >> 6] |= 1ull << (t->index & 63);
    }
}

static bool masked(const u64 mask[2], u32 i) { return i < 128 && (mask[i >> 6] >> (i & 63)) & 1u; }

static bool visit_solids_near(u64 seed, Vec3fx pos, fx radius, const WorldFelled *felled, bool ignore_trees,
                              SolidVisitor visit, void *ctx)
{
    fx reach = radius + WORLD_MAX_PROP_RADIUS;
    i32 cx0 = world_chunk_coord(pos.x - reach), cx1 = world_chunk_coord(pos.x + reach);
    i32 cz0 = world_chunk_coord(pos.z - reach), cz1 = world_chunk_coord(pos.z + reach);

    for (i32 cz = cz0; cz <= cz1; ++cz) {
        for (i32 cx = cx0; cx <= cx1; ++cx) {
            u32 n;
            const WorldProp *props = chunk_props_cached(seed, cx, cz, &n);
            u64 gone[2];
            world_felled_mask(felled, cx, cz, gone);
            for (u32 i = 0; i < n; ++i) {
                if (props[i].radius <= 0) continue;
                if (world_prop_is_tree((PropKind)props[i].kind) && (ignore_trees || masked(gone, i))) continue;
                Solid s = { props[i].x, props[i].z, props[i].radius, false, 0, 0, 0, fx_mul(prop_def((PropKind)props[i].kind)->height, props[i].scale) };
                if (visit(&s, ctx)) return true;
            }
        }
    }

    /* a site's centre always lies in its own cell */
    fx site_reach = radius + SITE_MAX_RADIUS;
    i32 sx0 = world_site_cell(pos.x - site_reach), sx1 = world_site_cell(pos.x + site_reach);
    i32 sz0 = world_site_cell(pos.z - site_reach), sz1 = world_site_cell(pos.z + site_reach);
    for (i32 sz = sz0; sz <= sz1; ++sz) {
        for (i32 sx = sx0; sx <= sx1; ++sx) {
            Site site = world_site(seed, sx, sz);
            if (site.kind == SITE_NONE) continue;
            if (v3fx_length_xz(v3fx(pos.x - site.x, 0, pos.z - site.z)) > site.radius + radius) continue;
            const SiteLayout *l = world_site_layout(seed, &site);
            for (u32 i = 0; i < l->piece_count; ++i) {
                const SitePiece *p = &l->pieces[i];
                if (!piece_is_solid(p)) continue;
                /* cheap reject: well clear of this piece */
                fx span = radius + p->half_length + p->half_width;
                if (fx_abs(pos.x - p->x) > span || fx_abs(pos.z - p->z) > span) continue;
                Solid s = { p->x, p->z, p->half_width, piece_is_box(p), p->yaw, p->half_length, p->half_width, p->base + p->height };
                if (visit(&s, ctx)) return true;
            }
        }
    }
    return false;
}

typedef struct ResolveCtx { u64 seed; Vec3fx *pos; Vec3fx *vel; fx radius; bool above, touched; } ResolveCtx;

static bool resolve_visitor(const Solid *s, void *vctx)
{
    ResolveCtx *c = vctx;
    fx px, pz;
    if (!solid_push(s, c->pos->x, c->pos->z, c->radius, &px, &pz)) return false;
    if (c->above && c->pos->y >= world_block_top(c->seed, s->x, s->z) + s->height) return false;
    c->pos->x += px;
    c->pos->z += pz;
    if (c->vel) {
        Vec3fx n = v3fx_normalize_xz(v3fx(px, 0, pz));
        fx into = v3fx_dot(*c->vel, n);
        if (into < 0) *c->vel = v3fx_sub(*c->vel, v3fx_scale(n, into));
    }
    c->touched = true;
    return false;  /* keep going: may touch several */
}

bool world_resolve_circle_felled(u64 seed, Vec3fx *pos, Vec3fx *vel, fx radius, const WorldFelled *felled)
{
    ResolveCtx ctx = { seed, pos, vel, radius, false, false };
    visit_solids_near(seed, *pos, radius, felled, false, resolve_visitor, &ctx);
    return ctx.touched;
}

bool world_resolve_circle_above(u64 seed, Vec3fx *pos, Vec3fx *vel, fx radius, const WorldFelled *felled)
{
    ResolveCtx ctx = { seed, pos, vel, radius, true, false };
    visit_solids_near(seed, *pos, radius, felled, false, resolve_visitor, &ctx);
    return ctx.touched;
}

bool world_resolve_circle(u64 seed, Vec3fx *pos, Vec3fx *vel, fx radius)
{
    return world_resolve_circle_felled(seed, pos, vel, radius, NULL);
}

typedef struct BlockedCtx { Vec3fx pos; fx radius; } BlockedCtx;

static bool blocked_visitor(const Solid *s, void *vctx)
{
    const BlockedCtx *c = vctx;
    fx px, pz;
    return solid_push(s, c->pos.x, c->pos.z, c->radius, &px, &pz);
}

bool world_circle_blocked_felled(u64 seed, Vec3fx pos, fx radius, const WorldFelled *felled, bool ignore_trees)
{
    BlockedCtx ctx = { pos, radius };
    return visit_solids_near(seed, pos, radius, felled, ignore_trees, blocked_visitor, &ctx);
}

bool world_circle_blocked(u64 seed, Vec3fx pos, fx radius)
{
    return plots_near(seed, pos.x, pos.z, radius) || world_circle_blocked_felled(seed, pos, radius, NULL, false);
}

u32 world_trees_in_circle(u64 seed, fx x, fx z, fx radius, const WorldFelled *felled, WorldPropRef *out, u32 max)
{
    fx reach = radius + WORLD_MAX_PROP_RADIUS;
    i32 cx0 = world_chunk_coord(x - reach), cx1 = world_chunk_coord(x + reach);
    i32 cz0 = world_chunk_coord(z - reach), cz1 = world_chunk_coord(z + reach);
    u32 found = 0;
    for (i32 cz = cz0; cz <= cz1; ++cz) {
        for (i32 cx = cx0; cx <= cx1; ++cx) {
            u32 n;
            const WorldProp *props = chunk_props_cached(seed, cx, cz, &n);
            u64 gone[2];
            world_felled_mask(felled, cx, cz, gone);
            for (u32 i = 0; i < n && found < max; ++i) {
                const WorldProp *p = &props[i];
                if (i >= 128 || p->radius <= 0 || !world_prop_is_tree((PropKind)p->kind) || masked(gone, i)) continue;
                fx dx = p->x - x, dz = p->z - z, min_dist = radius + p->radius;
                if (fx_abs(dx) >= min_dist || fx_abs(dz) >= min_dist) continue;
                if (v3fx_length_xz(v3fx(dx, 0, dz)) >= min_dist) continue;
                out[found++] = (WorldPropRef){ cx, cz, (u16)i, *p };
            }
        }
    }
    return found;
}
