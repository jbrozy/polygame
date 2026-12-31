#include "highlands.h"
#include "rivers.h"
#include "sites.h"
#include "world.h"
#include "world_noise.h"

#include <string.h>

/* How far a way through the mountains holds them back. The sides of its valley
 * stand about 45 degrees steep, so the reach grows with the height beside it. */
#define ROAD_VERGE        FX_INT(5)
#define ROAD_REACH        FX_INT(105)
#define SITE_VERGE        FX_INT(4)
#define SITE_REACH        FX_INT(80)
#define WAY_REACH_MIN     FX_INT(26)
#define BROOK_VERGE       FX_INT(7)
#define BROOK_REACH       FX_INT(40)
#define BROOK_HILLS       FX_INT(14)
#define RIVER_FLOOR       FX_INT(15)     /* the flat beside the water that world.c carves the bed into */
#define VALLEY_MIN        FX_INT(105)    /* river to the shoulder of the mountains */
#define VALLEY_VAR        FX_INT(120)
#define SPAWN_VERGE       FX_INT(45)
#define SPAWN_REACH       FX_INT(230)

/* The broad land roads and sites follow */
#define UPLAND_REACH      FX_INT(240)
#define UPLAND_LOW        FX_INT(5)
#define UPLAND_HIGH       FX_INT(48)
/* What stands on it */
#define MASSIF_HEIGHT     FX_INT(18)
#define RIDGE_HEIGHT      FX_INT(104)
#define SPUR_HEIGHT       FX_INT(48)
#define HILL_HEIGHT       FX_INT(17)
#define WARP              FX_INT(36)     /* bends the ridge lines */

#define HOME_DISTANCE     FX_INT(340)    /* one range always stands in sight of the spawn */
#define HOME_VALES_NEAR   FX_INT(180)    /* and gentler country lies on the other sides */
#define HOME_VALES_FAR    FX_INT(480)
#define HOME_RADIUS       FX_INT(285)

/* Gullies: water running down the slopes cuts four sizes of them. */
#define GULLY_OCTAVES     4
#define GULLY_FIRST_CELL  96             /* metres; halved with every octave */

/* The crag over a cave's mouth, in the cave's own frame (metres). */
#define CRAG_HALF_WIDTH   FX_INT(9)
#define CRAG_DEPTH        FX_INT(13)
#define CRAG_FADE         FX_INT(12)

/* Puzzles and elites get a level shelf wherever they are, even up a mountain. */
#define SHELF_VERGE       FX_INT(2)
#define SHELF_REACH       FX_INT(14)
#define SHELF_MAX_RISE    FX_INT(6)
#define PASS_MAX_SHELVES  4

/* 0 up to lo, 1 from hi on, smooth between. */
static fx rise(fx v, fx lo, fx hi)
{
    if (v <= lo) return 0;
    if (v >= hi) return FX_ONE;
    return smoothstep01(fx_div(v - lo, hi - lo));
}

/* ------------------------------------------------------- the big shape */

/* Where the mountains are: 0 lowland, 1 the heart of a range. */
fx highlands_range(u64 seed, fx x, fx z)
{
    fx n = fx_mul(value_noise(LAYER_SEED(seed, 60), x, z, 10), FX_RATIO(65, 100))
         + fx_mul(value_noise(LAYER_SEED(seed, 61), x, z, 9), FX_RATIO(35, 100));
    fx m = rise(n, FX_RATIO(43, 100), FX_RATIO(62, 100));
    if (m > 0) m = fx_mul(m, rise(v3fx_length_xz(v3fx(x, 0, z)), HOME_VALES_NEAR, HOME_VALES_FAR));

    Angle bearing = (Angle)(lattice_hash(LAYER_SEED(seed, 62), 0, 0) >> 16);
    fx hx = fx_mul(fx_sin(bearing), HOME_DISTANCE), hz = fx_mul(fx_cos(bearing), HOME_DISTANCE);
    fx d = v3fx_length_xz(v3fx(x - hx, 0, z - hz));
    return PG_MAX(m, FX_ONE - rise(d, HOME_RADIUS / 3, HOME_RADIUS));
}

/* Gradient noise in about [-1, 1], cells of 2^bits metres: rounder than value
 * noise, and its zero line winds on for kilometres, which is what a ridge is. */
static fx slope_noise(u64 seed, fx x, fx z, int bits)
{
    static const i8 DIRS[16][2] = {
        { 64, 0 }, { 59, 24 }, { 45, 45 }, { 24, 59 }, { 0, 64 }, { -24, 59 }, { -45, 45 }, { -59, 24 },
        { -64, 0 }, { -59, -24 }, { -45, -45 }, { -24, -59 }, { 0, -64 }, { 24, -59 }, { 45, -45 }, { 59, -24 },
    };
    int shift = FX_SHIFT + bits;
    i32 ix = x >> shift, iz = z >> shift;
    fx u = (fx)(((i64)x - ((i64)ix << shift)) >> bits), v = (fx)(((i64)z - ((i64)iz << shift)) >> bits);
    fx c[4];
    for (i32 k = 0; k < 4; ++k) {
        i32 a = k & 1, b = k >> 1;
        const i8 *g = DIRS[lattice_hash(seed, ix + a, iz + b) >> 28];
        c[k] = (g[0] * (u - a * FX_ONE) + g[1] * (v - b * FX_ONE)) / 64;
    }
    fx su = smoothstep01(u), sv = smoothstep01(v);
    return lerp_fx(lerp_fx(c[0], c[1], su), lerp_fx(c[2], c[3], su), sv) * 3 / 2;
}

/* 1 along the winding zero line of a noise, falling away on both sides. */
static fx ridge_line(fx n)
{
    fx r = PG_MAX(0, FX_ONE - fx_abs(n) * 8 / 5);
    return (r + fx_mul(r, r)) / 2;
}

/* The land before water has worked on it. 'upland' is its broad swell alone,
 * gentle enough for a road; 'h' has the mountains on it. */
typedef struct Land { fx h, upland; } Land;

static Land uncut_land(u64 seed, fx x, fx z)
{
    fx open = rise(v3fx_length_xz(v3fx(x, 0, z)), SPAWN_VERGE, SPAWN_REACH);
    fx river = river_sample(seed, x, z).distance;
    if (open <= 0 || river <= RIVER_FLOOR) return (Land){ 0, 0 };

    fx range = highlands_range(seed, x, z);
    fx upland = fx_mul(fx_mul(rise(river, RIVER_FLOOR, UPLAND_REACH), open), lerp_fx(UPLAND_LOW, UPLAND_HIGH, range));

    fx reach = VALLEY_MIN + fx_mul(value_noise(LAYER_SEED(seed, 63), x, z, 8), VALLEY_VAR);
    fx valley = fx_mul(rise(river, RIVER_FLOOR, reach), open);
    fx wx = x + fx_mul(slope_noise(LAYER_SEED(seed, 64), x, z, 7), WARP);
    fx wz = z + fx_mul(slope_noise(LAYER_SEED(seed, 65), x, z, 7), WARP);
    fx spurs = ridge_line(slope_noise(LAYER_SEED(seed, 67), wx, wz, 7));
    fx high = 0;
    if (range > 0) {
        fx ridge = ridge_line(slope_noise(LAYER_SEED(seed, 66), wx, wz, 8));
        fx mighty = FX_RATIO(65, 100) + fx_mul(value_noise(LAYER_SEED(seed, 68), x, z, 9), FX_RATIO(60, 100));
        high = MASSIF_HEIGHT + fx_mul(fx_mul(ridge, mighty), RIDGE_HEIGHT)
             + fx_mul(fx_mul(spurs, SPUR_HEIGHT), FX_RATIO(30, 100) + fx_mul(ridge, FX_RATIO(70, 100)));
    }
    high = lerp_fx(fx_mul(spurs, HILL_HEIGHT), high, range);
    return (Land){ upland + fx_mul(high, valley), upland };
}

/* ---------------------------------------------------------------- erosion */

/* Stripes that run down the slope (gx, gz), made of overlapping round cells
 * so that they bend with it: 'ridge' is 1 on a rib and -1 in the gully beside
 * it, 'lean' how fast that changes along the side direction. */
static void stripes(u64 seed, fx x, fx z, i32 cell, fx side_x, fx side_z, fx *ridge, fx *lean)
{
    i32 ix = fx_to_int(x), iz = fx_to_int(z);
    i32 cx = ix >= 0 ? ix / cell : -((-ix + cell - 1) / cell), cz = iz >= 0 ? iz / cell : -((-iz + cell - 1) / cell);
    fx u = (x - FX_INT(cx * cell)) / cell, v = (z - FX_INT(cz * cell)) / cell;
    i64 sum = 0, c = 0, s = 0;
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            u32 h = lattice_hash(seed, cx + dx, cz + dz);
            fx px = u - dx * FX_ONE - (FX_ONE / 4 + (fx)((h & 0xFFFFu) >> 1));
            fx pz = v - dz * FX_ONE - (FX_ONE / 4 + (fx)(h >> 17));
            fx q = FX_ONE - fx_mul(fx_mul(px, px) + fx_mul(pz, pz), FX_RATIO(64, 100));   /* cells reach 1.25 wide */
            if (q <= 0) continue;
            fx w = fx_mul(q, q);
            fx across = fx_mul(px, side_x) + fx_mul(pz, side_z);
            Angle phase = (Angle)(across * 3 / 2);   /* three ribs to two cells */
            c += (i64)w * fx_cos(phase);
            s += (i64)w * fx_sin(phase);
            sum += w;
        }
    if (sum <= 0) { *ridge = *lean = 0; return; }
    *ridge = (fx)(c / sum);
    *lean = (fx)(-s / sum);
}

/* What running water leaves of a slope: gullies between ribs, each octave
 * turned by the ones before it, so small gullies run into the big ones. */
static fx erosion(u64 seed, fx x, fx z, fx gx, fx gz)
{
    fx cut = 0;
    i32 cell = GULLY_FIRST_CELL;
    for (int o = 0; o < GULLY_OCTAVES; ++o, cell /= 2) {
        fx len = v3fx_length_xz(v3fx(gx, 0, gz));
        fx steep = rise(len, FX_RATIO(6, 100), FX_RATIO(80, 100));   /* level ground stays whole */
        if (steep <= 0) break;
        fx side_x = fx_div(-gz, len), side_z = fx_div(gx, len);
        fx ridge, lean;
        stripes(LAYER_SEED(seed, 73 + o), x, z, cell, side_x, side_z, &ridge, &lean);
        fx depth = cell * fx_mul(steep, FX_RATIO(75, 1000));
        cut += fx_mul(depth, ridge - FX_ONE / 2);
        /* d ridge / d side = lean * 2 pi * 1.5 / cell */
        fx tilt = fx_mul(fx_mul(steep, lean), FX_RATIO(707, 1000));
        gx += fx_mul(tilt, side_x);
        gz += fx_mul(tilt, side_z);
    }
    return cut;
}

/* ------------------------------------------------------------- the lattice */

/* The land is worked out on a lattice of points and runs straight between
 * them. Each thread keeps the points it has worked out lately; a point is the
 * same with or without. */
#define NODE_METRES      2
#define TILE_NODES       16              /* a tile of nodes is one chunk wide */
#define TILE_CACHE_SIDE  8

typedef struct LandTile {
    u64  seed;
    i32  tx, tz;
    bool used;
    u16  known[2][TILE_NODES];              /* by row: [0] the uncut land, [1] what water left of it */
    Land node[2][TILE_NODES][TILE_NODES];
} LandTile;

static Land worked_land(u64 seed, i32 nx, i32 nz);

static Land land_node(u64 seed, i32 nx, i32 nz, int worked)
{
    static PG_TLS LandTile cache[TILE_CACHE_SIDE][TILE_CACHE_SIDE];
    i32 tx = nx >> 4, tz = nz >> 4, i = nx & 15, j = nz & 15;
    LandTile *t = &cache[tz & (TILE_CACHE_SIDE - 1)][tx & (TILE_CACHE_SIDE - 1)];
    bool here = t->used && t->seed == seed && t->tx == tx && t->tz == tz;
    if (here && (t->known[worked][j] >> i & 1u)) return t->node[worked][j][i];

    Land l = worked ? worked_land(seed, nx, nz) : uncut_land(seed, FX_INT(nx * NODE_METRES), FX_INT(nz * NODE_METRES));
    if (!t->used || t->seed != seed || t->tx != tx || t->tz != tz) {   /* asked again: worked_land uses the cache too */
        t->seed = seed;
        t->tx = tx;
        t->tz = tz;
        t->used = true;
        memset(t->known, 0, sizeof t->known);
    }
    t->node[worked][j][i] = l;
    t->known[worked][j] |= (u16)(1u << i);
    return l;
}

static Land worked_land(u64 seed, i32 nx, i32 nz)
{
    enum { AROUND = 2 };   /* nodes to each side the slope is measured over */
    Land l = land_node(seed, nx, nz, 0);
    if (l.h - l.upland < FX_RATIO(1, 10)) return l;
    fx gx = (land_node(seed, nx + AROUND, nz, 0).h - land_node(seed, nx - AROUND, nz, 0).h) / (2 * AROUND * NODE_METRES);
    fx gz = (land_node(seed, nx, nz + AROUND, 0).h - land_node(seed, nx, nz - AROUND, 0).h) / (2 * AROUND * NODE_METRES);
    l.h = PG_MAX(l.h + erosion(seed, FX_INT(nx * NODE_METRES), FX_INT(nz * NODE_METRES), gx, gz), PG_MIN(l.h, l.upland));
    return l;
}

static Land land_at(u64 seed, fx x, fx z)
{
    i32 nx = x >> (FX_SHIFT + 1), nz = z >> (FX_SHIFT + 1);
    fx u = (x & (FX_INT(NODE_METRES) - 1)) / NODE_METRES, v = (z & (FX_INT(NODE_METRES) - 1)) / NODE_METRES;
    Land a = land_node(seed, nx, nz, 1);
    if (!u && !v) return a;
    Land b = land_node(seed, nx + 1, nz, 1), c = land_node(seed, nx, nz + 1, 1), d = land_node(seed, nx + 1, nz + 1, 1);
    return (Land){ lerp_fx(lerp_fx(a.h, b.h, u), lerp_fx(c.h, d.h, u), v),
                   lerp_fx(lerp_fx(a.upland, b.upland, u), lerp_fx(c.upland, d.upland, u), v) };
}

/* ------------------------------------------------- ways through the hills */

/* The roads and sites whose valleys reach into one chunk. Finding them costs
 * far more than using them, and heights are asked for chunk by chunk, so each
 * thread keeps the last ones; the answer is the same with or without. */
#define PASS_CACHE_SIDE 16
#define PASS_MAX_ROADS  80
#define PASS_MAX_SITES  12

typedef struct Shelf { fx x, z, radius, level; } Shelf;

typedef struct Passes {
    u64         seed;
    i32         cx, cz;
    bool        used;
    u32         road_count, site_count, shelf_count;
    RoadSegment roads[PASS_MAX_ROADS];
    Site        sites[PASS_MAX_SITES];
    fx          site_level[PASS_MAX_SITES];   /* the height each one stands at */
    bool        site_high[PASS_MAX_SITES];    /* up in the wilds */
    Shelf       shelves[PASS_MAX_SHELVES];
} Passes;

static bool box_near(fx ax, fx az, fx bx, fx bz, fx x0, fx z0, fx reach)
{
    const fx side = FX_INT(WORLD_CHUNK_METRES);
    return PG_MAX(ax, bx) + reach >= x0 && PG_MIN(ax, bx) - reach <= x0 + side &&
           PG_MAX(az, bz) + reach >= z0 && PG_MIN(az, bz) - reach <= z0 + side;
}

static void find_ways(u64 seed, i32 cx, i32 cz, Passes *p)
{
    fx x0 = FX_INT(cx * WORLD_CHUNK_METRES), z0 = FX_INT(cz * WORLD_CHUNK_METRES);
    p->seed = seed;
    p->cx = cx;
    p->cz = cz;
    p->used = true;
    p->road_count = 0;
    p->site_count = 0;
    p->shelf_count = 0;

    RoadSegment near[ROAD_MAX_AROUND];
    u32 n = world_roads_around(seed, world_site_cell(x0), world_site_cell(z0), near, ROAD_MAX_AROUND);
    for (u32 i = 0; i < n; ++i) {
        const RoadSegment *r = &near[i];
        if (p->road_count < PASS_MAX_ROADS && box_near(r->ax, r->az, r->bx, r->bz, x0, z0, ROAD_REACH + ROAD_MAX_BEND))
            p->roads[p->road_count++] = *r;
    }
    for (i32 dz = -2; dz <= 2; ++dz)   /* a town's reach goes past the next cell */
        for (i32 dx = -2; dx <= 2; ++dx) {
            Site s = world_site(seed, world_site_cell(x0) + dx, world_site_cell(z0) + dz);
            if (s.kind != SITE_NONE && p->site_count < PASS_MAX_SITES && box_near(s.x, s.z, s.x, s.z, x0, z0, s.radius + SITE_REACH)) {
                Land there = land_at(seed, s.x, s.z);
                p->sites[p->site_count] = s;
                p->site_high[p->site_count] = world_site_in_wilds(seed, &s);
                p->site_level[p->site_count] = p->site_high[p->site_count] ? there.h : there.upland;
                p->site_count++;
            }
        }
}

/* 0 on a way, 1 where the mountains beside it stand undisturbed. */
static fx way_side(fx distance, fx verge, fx reach, fx beside)
{
    return rise(distance, verge, verge + PG_CLAMP(fx_mul(beside, FX_RATIO(13, 10)), WAY_REACH_MIN, reach - verge));
}

/* ------------------------------------------------------------------ crags */

/* The rock a cave opens into: a sheer face behind the mouth, a slot where
 * the way in runs, and a back that sinks into the land. */
static fx crag(const Site *s, const Passes *p, fx x, fx z)
{
    fx dx = x - s->x, dz = z - s->z;
    const fx far = CRAG_HALF_WIDTH + CRAG_DEPTH + CRAG_FADE;
    if (fx_abs(dx) > far || fx_abs(dz) > far) return 0;
    fx sn = fx_sin(s->yaw), cs = fx_cos(s->yaw);
    fx back = -(fx_mul(dx, sn) + fx_mul(dz, cs));                 /* metres behind the mouth */
    fx side = fx_abs(fx_mul(dz, sn) - fx_mul(dx, cs));
    if (back <= 0) return 0;

    fx h = FX_INT(9) + (fx)((s->layout_seed >> 8) % (u32)FX_INT(5));
    h = fx_mul(h, FX_RATIO(7, 10) + fx_mul(value_noise(LAYER_SEED(s->layout_seed, 1), x, z, 2), FX_RATIO(6, 10)));   /* craggy, not a cone */
    h = fx_mul(h, rise(back, 0, FX_INT(4)));
    h = fx_mul(h, FX_ONE - rise(back, CRAG_DEPTH, CRAG_DEPTH + CRAG_FADE));
    h = fx_mul(h, FX_ONE - rise(side, CRAG_HALF_WIDTH / 2, CRAG_HALF_WIDTH + CRAG_FADE / 2));
    /* never across a road that happens to pass behind it */
    fx road = FX_INT(12);
    for (u32 i = 0; i < p->road_count; ++i) road = PG_MIN(road, road_segment_distance_within(&p->roads[i], x, z, FX_INT(12)));
    h = fx_mul(h, rise(road, FX_INT(3), FX_INT(12)));
    const fx width = CAVE_SLOT_HALF_WIDTH + CAVE_SLOT_MARGIN, depth = CAVE_SLOT_DEPTH + CAVE_SLOT_MARGIN;
    fx open = fx_mul(FX_ONE - rise(side, width, width + FX_INT(1)), FX_ONE - rise(back, depth, depth + FX_INT(1)));
    return h - fx_mul(h, open);
}

/* Metres from a site's edge. */
static fx site_edge(const Site *s, fx x, fx z) { return v3fx_length_xz(v3fx(x - s->x, 0, z - s->z)) - s->radius; }

/* The worked land, let down to the gentle upland along roads and brooks and
 * to a level floor at sites. 'wild' says how undisturbed it is. */
static fx high_ground(u64 seed, const Passes *p, fx x, fx z, fx *wild_out, fx *gentle_out)
{
    Land l = land_at(seed, x, z);
    fx above = l.h - l.upland;
    fx wild = FX_ONE;
    /* sites up in the wilds stand on a shelf of the slope: no road leads there */
    for (u32 i = 0; i < p->site_count; ++i) {
        if (!p->site_high[i]) continue;
        fx level = p->site_level[i] - l.upland;
        fx w = way_side(site_edge(&p->sites[i], x, z), SITE_VERGE, SITE_REACH, fx_abs(above - level));
        above = lerp_fx(level, above, w);
        wild = PG_MIN(wild, w);
    }
    fx way = FX_ONE;
    for (u32 i = 0; i < p->road_count && way > 0; ++i)
        way = PG_MIN(way, way_side(road_segment_distance_within(&p->roads[i], x, z, ROAD_REACH), ROAD_VERGE, ROAD_REACH, above));
    fx d;
    fx tame = FX_ONE - rise(above, BROOK_HILLS, 2 * BROOK_HILLS);   /* a brook cuts through hills, not mountains */
    if (way > 0 && tame > 0 && world_brook_lane(seed, x, z, BROOK_REACH, &d) > 0)
        way = PG_MIN(way, FX_ONE - fx_mul(tame, FX_ONE - way_side(d, BROOK_VERGE, BROOK_REACH, above)));
    wild = PG_MIN(wild, way);

    fx h = l.upland + fx_mul(above, way), gentle = l.upland;
    for (u32 i = 0; i < p->site_count; ++i) {
        if (p->site_high[i]) continue;
        /* a settlement lies on the gentle upland as it rises and falls (settlements.c) */
        fx level = site_is_settlement(&p->sites[i]) ? l.upland : p->site_level[i];
        fx w = way_side(site_edge(&p->sites[i], x, z), SITE_VERGE, SITE_REACH, fx_abs(h - level));
        h = lerp_fx(level, h, w);
        gentle = lerp_fx(level, gentle, w);
        wild = PG_MIN(wild, w);
    }
    *wild_out = wild;
    *gentle_out = gentle;
    return h;
}

/* Each shelf lies at the height the land has in its middle. */
static void find_shelves(u64 seed, Passes *p)
{
    fx x0 = FX_INT(p->cx * WORLD_CHUNK_METRES), z0 = FX_INT(p->cz * WORLD_CHUNK_METRES);
    i32 ex = world_encounter_coord(x0), ez = world_encounter_coord(z0);
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            WorldEncounter e = world_encounter_spot(seed, ex + dx, ez + dz);
            if (e.kind != WORLD_ENCOUNTER_PUZZLE && e.kind != WORLD_ENCOUNTER_ELITE) continue;
            if (p->shelf_count >= PASS_MAX_SHELVES || !box_near(e.x, e.z, e.x, e.z, x0, z0, e.radius + SHELF_REACH)) continue;
            Passes there;   /* the middle may lie in another chunk */
            find_ways(seed, world_chunk_coord(e.x), world_chunk_coord(e.z), &there);
            fx wild, gentle;
            fx level = high_ground(seed, &there, e.x, e.z, &wild, &gentle), rough = 0;
            for (i32 k = 0; k < 4; ++k) {   /* no shelf on a mountainside: nothing happens there */
                fx ox = k < 2 ? (2 * k - 1) * e.radius : 0, oz = k < 2 ? 0 : (2 * k - 5) * e.radius;
                rough = PG_MAX(rough, fx_abs(high_ground(seed, &there, e.x + ox, e.z + oz, &wild, &gentle) - level));
            }
            if (rough > SHELF_MAX_RISE) continue;
            p->shelves[p->shelf_count++] = (Shelf){ e.x, e.z, e.radius, level };
        }
}

static const Passes *passes_at(u64 seed, fx x, fx z)
{
    static PG_TLS Passes cache[PASS_CACHE_SIDE][PASS_CACHE_SIDE];
    i32 cx = world_chunk_coord(x), cz = world_chunk_coord(z);
    Passes *p = &cache[cz & (PASS_CACHE_SIDE - 1)][cx & (PASS_CACHE_SIDE - 1)];
    if (!p->used || p->seed != seed || p->cx != cx || p->cz != cz) {
        find_ways(seed, cx, cz, p);
        find_shelves(seed, p);
    }
    return p;
}

static fx height_and_gentle(u64 seed, fx x, fx z, fx *gentle)
{
    const Passes *p = passes_at(seed, x, z);
    fx wild;
    fx h = high_ground(seed, p, x, z, &wild, gentle);
    for (u32 i = 0; i < p->shelf_count; ++i) {
        const Shelf *s = &p->shelves[i];
        fx d = v3fx_length_xz(v3fx(x - s->x, 0, z - s->z)) - s->radius;
        if (d >= SHELF_REACH) continue;
        fx w = PG_MIN(FX_ONE - rise(d, SHELF_VERGE, SHELF_REACH), rise(wild, 0, FX_RATIO(35, 100)));   /* roads keep their own height */
        h = lerp_fx(h, s->level, w);
    }
    for (u32 i = 0; i < p->site_count; ++i)
        if (p->sites[i].kind == SITE_CAVE) h = PG_MAX(h, 0) + crag(&p->sites[i], p, x, z);
    return h;
}

fx highlands_height(u64 seed, fx x, fx z)
{
    fx gentle;
    return height_and_gentle(seed, x, z, &gentle);
}

fx highlands_steep_height(u64 seed, fx x, fx z)
{
    fx gentle;
    fx h = height_and_gentle(seed, x, z, &gentle);
    return h - gentle;
}
