#include "sites_internal.h"
#include "bridges.h"
#include "rivers.h"
#include "highlands.h"
#include "world.h"
#include "world_noise.h"

#include <string.h>

/* Footprint radius (no trees inside) and how far in front of the centre the
 * track to the gate starts. */
typedef struct SiteShape { fx radius, gate; } SiteShape;

static const SiteShape SHAPES[SITE_KIND_COUNT] = {
    [SITE_NONE]   = { 0,     0     },
    [SITE_RUIN]   = { M(15), M(14) },
    [SITE_CASTLE] = { M(46), M(38) },
    [SITE_CRYPT]  = { M(9),  M(7)  },
    [SITE_VILLAGE] = { M(42), 0    },   /* settlements sit on their crossroads */
    [SITE_TOWN]    = { M(66), 0    },
    [SITE_CAVE]    = { M(9),  M(7)  },
};

#define CAVE_RIVER_CLEAR M(44)
#define CAVE_CRAG_CLEAR  M(20)


/* What stands about, built to these footprints in Blender. */
static const SettleModelSize MODELS[SM_COUNT] = {
    [SM_STALL]     = { "stall",      M(3),   M(2),   DM(26)  },
    [SM_FENCE]     = { "fence",      DM(3),  M(2),   DM(11)  },
    [SM_BARRELS]   = { "barrels",    DM(16), DM(16), DM(11)  },
    [SM_CRATES]    = { "crates",     DM(14), DM(14), DM(12)  },
    [SM_HAY]       = { "hay",        M(2),   DM(14), DM(12)  },
    [SM_CART]      = { "cart",       DM(18), DM(32), DM(14)  },
    [SM_LANTERN]   = { "lantern",    DM(5),  DM(5),  DM(32)  },
    [SM_GALLOWS]   = { "gallows",    M(3),   DM(12), DM(42)  },
    [SM_SCARECROW] = { "scarecrow",  DM(14), DM(4),  DM(21)  },
};

const SettleModelSize *settle_model_size(SettleModel m) { return &MODELS[m < SM_COUNT ? m : 0]; }

/* Integer square root of a 64-bit value: sqrt of a Q32.32 number is Q16.16,
 * which is what distances between far-apart points need without overflow. */
static u32 isqrt64(u64 v)
{
    u64 r = 0, bit = 1ULL << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (u32)r;
}

fx fx_length(fx ax, fx az, fx bx, fx bz)
{
    const i64 dx = (i64)bx - ax, dz = (i64)bz - az;
    return (fx)isqrt64((u64)(dx * dx + dz * dz));
}

/* ------------------------------------------------------------- road net */

/* About one cell in four is a candidate; a candidate becomes a settlement
 * only if no neighbouring candidate outranks it, so settlements are never
 * neighbours. Kept per thread, for they are asked for by every road and site. */
#define SETTLE_CANDIDATE 64   /* of 256 */
#define SETTLE_TOWN      80   /* of 256 candidates */

typedef struct Node { fx x, z; } Node;

static Node find_node(u64 seed, i32 cx, i32 cz)
{
    if (cx == 0 && cz == 0) return (Node){ 0, 0 };   /* the spawn clearing is a crossroads */
    /* where a town may grow, the crossroads keeps to the middle of its cell:
     * then no road but its own comes near the walls */
    const bool town = (lattice_hash(LAYER_SEED(seed, 24), cx, cz) & 0xFF) < SETTLE_CANDIDATE;
    const u32 room = town ? 20u : 80u, edge = (SITE_CELL_METRES - room) / 2;
    u32 h = lattice_hash(LAYER_SEED(seed, 20), cx, cz);
    const Node wanted = { FX_INT(cx * SITE_CELL_METRES + (i32)(edge + h % room)),
                          FX_INT(cz * SITE_CELL_METRES + (i32)(edge + (h >> 8) % room)) };

    /* nobody meets in a river: back from the water, with room for a bridge to end */
    const fx dry = WORLD_RIVER_HALF_WIDTH + M(16), low = M(10), high = M(SITE_CELL_METRES - 10);
    const RiverSample r = river_sample(seed, wanted.x, wanted.z);
    if (r.distance >= dry) return wanted;
    Node best = wanted;
    fx most = r.distance;
    for (i32 k = 2; k < 24; ++k) {   /* to one side and the other, further each time */
        const fx off = (k & 1 ? -1 : 1) * (k / 2) * M(4);
        const Node n = { wanted.x - fx_mul(r.flow_z, off), wanted.z + fx_mul(r.flow_x, off) };
        const fx in_x = n.x - M(cx * SITE_CELL_METRES), in_z = n.z - M(cz * SITE_CELL_METRES);
        if (in_x < low || in_z < low || in_x > high || in_z > high) continue;
        const fx distance = river_sample(seed, n.x, n.z).distance;
        if (distance > most) { most = distance; best = n; }
        if (distance >= dry) break;
    }
    return best;
}

static Node road_node(u64 seed, i32 cx, i32 cz)
{
    enum { SIDE = 32 };
    typedef struct { u64 seed; i32 cx, cz; bool known; Node n; } Entry;
    static PG_TLS Entry cache[SIDE][SIDE];
    Entry *e = &cache[cz & (SIDE - 1)][cx & (SIDE - 1)];
    if (!e->known || e->seed != seed || e->cx != cx || e->cz != cz) *e = (Entry){ seed, cx, cz, true, find_node(seed, cx, cz) };
    return e->n;
}

/* Few people go into the mountains: past the foothills most links and most
 * sites are left out, which keeps the ranges whole. */
#define FOOTHILLS   FX_RATIO(30, 100)   /* of highlands_range */
#define WILDS_SITES 60                  /* of 256 sites that remain */

static bool in_the_wilds(u64 seed, fx x, fx z) { return highlands_range(seed, x, z) > FOOTHILLS; }

bool world_site_in_wilds(u64 seed, const Site *s) { return in_the_wilds(seed, s->x, s->z); }

static bool road_link(u64 seed, i32 cx, i32 cz, i32 dx, i32 dz, u32 roll)
{
    if (roll >= 150) return false;
    const i32 half = SITE_CELL_METRES / 2;
    return !in_the_wilds(seed, FX_INT(cx * SITE_CELL_METRES + half + dx * half), FX_INT(cz * SITE_CELL_METRES + half + dz * half));
}

/* About 60 % of the links exist; the four out of the spawn always do, and
 * so do the four out of a settlement (road_east_at / road_south_at). */
static bool road_east(u64 seed, i32 cx, i32 cz)
{
    if (cz == 0 && (cx == 0 || cx == -1)) return true;
    return road_link(seed, cx, cz, 1, 0, lattice_hash(LAYER_SEED(seed, 22), cx, cz) & 0xFF);
}

static bool road_south(u64 seed, i32 cx, i32 cz)
{
    if (cx == 0 && (cz == 0 || cz == -1)) return true;
    return road_link(seed, cx, cz, 0, 1, (lattice_hash(LAYER_SEED(seed, 22), cx, cz) >> 8) & 0xFF);
}

typedef struct SettleGrid SettleGrid;
static u8 grid_kind(SettleGrid *g, i32 cx, i32 cz);

/* ------------------------------------------------------------ settlements */

static bool settle_candidate(u64 seed, i32 cx, i32 cz, u32 *hash)
{
    u32 h = lattice_hash(LAYER_SEED(seed, 24), cx, cz);
    *hash = h;
    if ((h & 0xFF) >= SETTLE_CANDIDATE || (cx == 0 && cz == 0)) return false;
    Node at = road_node(seed, cx, cz);
    if (in_the_wilds(seed, at.x, at.z)) return false;
    if (cx >= -2 && cx <= 2 && cz >= -2 && cz <= 2) {   /* only near the spawn can it be too close */
        Node n = road_node(seed, cx, cz);
        fx radius = ((h >> 16) & 0xFF) < SETTLE_TOWN ? SHAPES[SITE_TOWN].radius : SHAPES[SITE_VILLAGE].radius;
        if (v3fx_length_xz(v3fx(n.x, 0, n.z)) < SITE_SAFE_RADIUS + radius) return false;
    }
    return true;
}

static u8 settlement_kind(u64 seed, i32 cx, i32 cz)
{
    u32 h, hn;
    if (!settle_candidate(seed, cx, cz, &h)) return SITE_NONE;
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx)
            if ((dx || dz) && settle_candidate(seed, cx + dx, cz + dz, &hn) && (hn >> 8) >= (h >> 8)) return SITE_NONE;
    return ((h >> 16) & 0xFF) < SETTLE_TOWN ? SITE_TOWN : SITE_VILLAGE;
}

/* Settlement kinds of the 5 x 5 cells around one, worked out on demand. */
typedef struct SettleGrid {
    u64 seed;
    i32 x0, z0;
    u8  kind[5][5];   /* 0xFF: not yet known */
} SettleGrid;

static void settle_grid(u64 seed, i32 cx, i32 cz, SettleGrid *g)
{
    g->seed = seed;
    g->x0 = cx - 2;
    g->z0 = cz - 2;
    memset(g->kind, 0xFF, sizeof g->kind);
}

static u8 grid_kind(SettleGrid *g, i32 cx, i32 cz)
{
    i32 i = cx - g->x0, j = cz - g->z0;
    if (i < 0 || i > 4 || j < 0 || j > 4) return settlement_kind(g->seed, cx, cz);
    if (g->kind[j][i] == 0xFF) g->kind[j][i] = settlement_kind(g->seed, cx, cz);
    return g->kind[j][i];
}

/* The roads that leave the cells from 'first' to +1 around one, without the
 * tracks to sites. */
static u32 net_of_cells(SettleGrid *g, i32 cell_x, i32 cell_z, i32 first, RoadSegment *out, u32 max);

/* --------------------------------------------------------------- castles */

#define CASTLE_CANDIDATE 30       /* of 256 cells */
#define CASTLE_HALF      M(35)    /* the largest one, moat of towers included */
#define CASTLE_ROAD_GAP  M(4)

/* No two castles are neighbours. Only hashes. */
static bool castle_wanted(u64 seed, i32 cx, i32 cz)
{
    u32 h = lattice_hash(LAYER_SEED(seed, 26), cx, cz);
    if ((h & 0xFF) >= CASTLE_CANDIDATE) return false;
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            u32 o = lattice_hash(LAYER_SEED(seed, 26), cx + dx, cz + dz);
            if ((dx || dz) && (o & 0xFF) < CASTLE_CANDIDATE && (o >> 8) >= (h >> 8)) return false;
        }
    return true;
}

/* Metres from a point to the castle's square, whole ones are enough. */
static fx to_square(fx cx, fx cz, fx x, fx z)
{
    return PG_MAX(PG_MAX(fx_abs(x - cx), fx_abs(z - cz)) - CASTLE_HALF, 0);
}

static bool castle_fits(SettleGrid *g, i32 cx, i32 cz, const RoadSegment *roads, u32 road_count, fx x, fx z)
{
    const u64 seed = g->seed;
    if (world_site_cell(x) != cx || world_site_cell(z) != cz) return false;
    if (v3fx_length_xz(v3fx(x, 0, z)) < SITE_SAFE_RADIUS + SHAPES[SITE_CASTLE].radius) return false;
    if (world_river_distance(seed, x, z) < WORLD_RIVER_HALF_WIDTH + CASTLE_HALF + M(12)) return false;
    fx brook;
    if (world_brook_lane(seed, x, z, CASTLE_HALF + M(10), &brook) > 0) return false;
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {   /* the crossroads around, with what may stand by them */
            Node o = road_node(seed, cx + dx, cz + dz);
            u8 k = dx || dz ? grid_kind(g, cx + dx, cz + dz) : SITE_NONE;
            fx keep = k != SITE_NONE ? SHAPES[k].radius + M(4) : dx || dz ? M(36) : M(3);
            if (to_square(x, z, o.x, o.z) < keep) return false;
        }
    /* no road may run through: asked along its square, which is wider than any gap */
    for (u32 i = 0; i < road_count; ++i)
        for (i32 s = -4; s <= 4; ++s)
            for (i32 t = -4; t <= 4; ++t)
                if (road_segment_distance(&roads[i], x + CASTLE_HALF * s / 4, z + CASTLE_HALF * t / 4) < CASTLE_HALF / 8 * 3 / 2 + CASTLE_ROAD_GAP) return false;
    return true;
}

/* Beside its crossroads, gate towards it, where there is room. */
static bool find_castle(SettleGrid *g, i32 cx, i32 cz, fx *x, fx *z)
{
    if ((cx == 0 && cz == 0) || !castle_wanted(g->seed, cx, cz) || grid_kind(g, cx, cz) != SITE_NONE) return false;
    RoadSegment roads[ROAD_MAX_AROUND];
    const u32 n = net_of_cells(g, cx, cz, -2, roads, ROAD_MAX_AROUND);
    const Node node = road_node(g->seed, cx, cz);
    const u32 h = lattice_hash(LAYER_SEED(g->seed, 27), cx, cz);
    for (u32 k = 0; k < 4 * 7; ++k) {
        const u32 side = (h + k) & 3u;
        const i32 aside = ((i32)((k / 4 + (h >> 4)) % 7u) - 3) * 10;
        const fx off = (side & 2u ? -1 : 1) * (CASTLE_HALF + M(17));
        *x = node.x + (side & 1u ? off : M(aside));
        *z = node.z + (side & 1u ? M(aside) : off);
        if (castle_fits(g, cx, cz, roads, n, *x, *z)) return true;
    }
    return false;
}

/* Every site near by asks, so each thread keeps the answers. */
static bool castle_at(SettleGrid *g, i32 cx, i32 cz, fx *x, fx *z)
{
    enum { SIDE = 32 };
    typedef struct { u64 seed; i32 cx, cz; bool known, here; fx x, z; } Entry;
    static PG_TLS Entry cache[SIDE][SIDE];
    Entry *e = &cache[cz & (SIDE - 1)][cx & (SIDE - 1)];
    if (!e->known || e->seed != g->seed || e->cx != cx || e->cz != cz) {
        fx px = 0, pz = 0;
        const bool here = find_castle(g, cx, cz, &px, &pz);
        *e = (Entry){ g->seed, cx, cz, true, here, px, pz };
    }
    *x = e->x;
    *z = e->z;
    return e->here;
}

/* Which of the four corners of a crossroads a ruin, a crypt or a cave takes:
 * the wanted one, unless a bridge begins there. Bit 0: +x, bit 1: +z. */
static u32 find_corner(SettleGrid *g, i32 cx, i32 cz, fx off, fx radius, u32 wanted)
{
    const Node n = road_node(g->seed, cx, cz);
    if (river_sample(g->seed, n.x, n.z).distance > M(70)) return wanted;
    RoadSegment roads[ROAD_MAX_NEAR];
    const u32 count = net_of_cells(g, cx, cz, -1, roads, ROAD_MAX_NEAR);
    for (u32 k = 0; k < 4; ++k) {
        const u32 corner = (wanted + k) & 3u;
        const fx x = n.x + (corner & 1u ? off : -off), z = n.z + (corner & 2u ? off : -off);
        bool open = true;
        for (u32 i = 0; i < count && open; ++i)
            open = !roads[i].bridge || road_segment_distance_within(&roads[i], x, z, radius + M(6)) >= radius + M(6);
        if (open) return corner;
    }
    return wanted;
}

static u32 corner_at(SettleGrid *g, i32 cx, i32 cz, fx off, fx radius, u32 wanted)
{
    enum { SIDE = 32 };
    typedef struct { u64 seed; i32 cx, cz; bool known; u32 corner; } Entry;   /* the rest follows from these */
    static PG_TLS Entry cache[SIDE][SIDE];
    Entry *e = &cache[cz & (SIDE - 1)][cx & (SIDE - 1)];
    if (!e->known || e->seed != g->seed || e->cx != cx || e->cz != cz) *e = (Entry){ g->seed, cx, cz, true, find_corner(g, cx, cz, off, radius, wanted) };
    return e->corner;
}

/* ------------------------------------------------------------------ sites */

static Site site_at(SettleGrid *g, i32 cx, i32 cz);

Site world_site(u64 seed, i32 cx, i32 cz)
{
    SettleGrid g;
    settle_grid(seed, cx, cz, &g);
    return site_at(&g, cx, cz);
}

static Site site_at(SettleGrid *g, i32 cx, i32 cz)
{
    u64 seed = g->seed;
    Site s = { 0 };
    if (cx == 0 && cz == 0) return s;

    u8 settle = grid_kind(g, cx, cz);
    if (settle != SITE_NONE) {
        Node n = road_node(seed, cx, cz);
        s.kind = settle;
        s.cell_x = cx;
        s.cell_z = cz;
        s.x = n.x;
        s.z = n.z;
        s.layout_seed = lattice_hash(LAYER_SEED(seed, 23), cx, cz);
        s.yaw = (Angle)(s.layout_seed >> 16);
        s.radius = SHAPES[settle].radius;
        return s;
    }

    fx castle_x, castle_z;
    if (castle_at(g, cx, cz, &castle_x, &castle_z)) {
        Node n = road_node(seed, cx, cz);
        s.kind = SITE_CASTLE;
        s.cell_x = cx;
        s.cell_z = cz;
        s.x = castle_x;
        s.z = castle_z;
        s.yaw = (Angle)(facing_turn(n.x - s.x, n.z - s.z) * ANGLE_QUARTER);
        s.radius = SHAPES[SITE_CASTLE].radius;
        s.layout_seed = lattice_hash(LAYER_SEED(seed, 23), cx, cz);
        return s;
    }

    u32 h = lattice_hash(LAYER_SEED(seed, 21), cx, cz);
    u32 roll = h & 0xFF;
    SiteKind kind = roll < 48 ? SITE_RUIN : roll < 84 ? SITE_CRYPT : roll < 124 ? SITE_CAVE : SITE_NONE;
    if (kind == SITE_NONE) return s;

    /* off the crossroads, diagonally, with the node just outside the walls */
    Node n = road_node(seed, cx, cz);
    fx radius = SHAPES[kind].radius;
    fx off = fx_mul(radius + M(6), FX_RATIO(7071, 10000));
    const u32 corner = corner_at(g, cx, cz, off, radius, (h >> 8) & 3u);
    fx x = n.x + (corner & 1u ? off : -off);
    fx z = n.z + (corner & 2u ? off : -off);
    if (v3fx_length_xz(v3fx(x, 0, z)) < SITE_SAFE_RADIUS + radius) return s;

    /* crypts stay: a run needs them within reach, whatever country it starts in */
    if (kind != SITE_CAVE && kind != SITE_CRYPT && (h >> 24) >= WILDS_SITES && in_the_wilds(seed, x, z)) return s;
    /* a cave's crag needs dry ground behind it */
    if (kind == SITE_CAVE && world_river_distance(seed, x, z) < CAVE_RIVER_CLEAR) return s;

    /* ruins, castles, crypts and caves keep out of a neighbouring settlement */
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            u8 k = (dx || dz) ? grid_kind(g, cx + dx, cz + dz) : SITE_NONE;
            if (k == SITE_NONE) continue;
            Node o = road_node(seed, cx + dx, cz + dz);
            if (v3fx_length_xz(v3fx(x - o.x, 0, z - o.z)) < radius + SHAPES[k].radius + (kind == SITE_CAVE ? CAVE_CRAG_CLEAR : M(4))) return s;
        }
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx)
            if ((dx || dz) && castle_at(g, cx + dx, cz + dz, &castle_x, &castle_z)
                && to_square(castle_x, castle_z, x, z) < radius + (kind == SITE_CAVE ? CAVE_CRAG_CLEAR + M(10) : M(4))) return s;

    s.kind = (u8)kind;
    s.cell_x = cx;
    s.cell_z = cz;
    s.x = x;
    s.z = z;
    s.yaw = angle_from_xz(n.x - x, n.z - z);   /* the gate faces the crossroads */
    s.radius = radius;
    s.layout_seed = lattice_hash(LAYER_SEED(seed, 23), cx, cz);
    return s;
}

static Vec3fx site_point(const Site *s, fx right, fx forward)
{
    fx sn = fx_sin(s->yaw), cs = fx_cos(s->yaw);
    /* forward is (sin, cos), the right hand side (-cos, sin) */
    return v3fx(s->x + fx_mul(forward, sn) - fx_mul(right, cs), 0, s->z + fx_mul(forward, cs) + fx_mul(right, sn));
}

Vec3fx world_crypt_stairs(const Site *crypt) { return site_point(crypt, 0, crypt->kind == SITE_CAVE ? -DM(50) : -DM(5)); }
Vec3fx world_crypt_front(const Site *crypt)  { return site_point(crypt, 0, M(5)); }

/* ------------------------------------------------------------------ roads */

u8 facing_turn(fx dx, fx dz)
{
    return fx_abs(dx) > fx_abs(dz) ? (dx > 0 ? 1 : 3) : (dz >= 0 ? 0 : 2);
}

void town_gate(u64 seed, i32 cx, i32 cz, int side, fx beyond, fx *x, fx *z)
{
    static const i8 OX[4] = { 0, 1, 0, -1 }, OZ[4] = { 1, 0, -1, 0 };
    const i32 ox = OX[side & 3], oz = OZ[side & 3];
    const Node here = road_node(seed, cx, cz), there = road_node(seed, cx + ox, cz + oz);
    const fx dx = there.x - here.x, dz = there.z - here.z;   /* the gate stands where the straight way crosses the wall */
    fx aside = ox ? (fx)((i64)dz * TOWN_HALF / fx_abs(dx)) : (fx)((i64)dx * TOWN_HALF / fx_abs(dz));
    aside = PG_CLAMP(aside, -M(19), M(19)) / WORLD_BLOCK * WORLD_BLOCK;
    *x = here.x + ox * (TOWN_HALF + beyond) + (ox ? 0 : aside);
    *z = here.z + oz * (TOWN_HALF + beyond) + (ox ? aside : 0);
}

/* A stretch without a bridge: bent if it is long enough, round the river's
 * bends if need be. */
static u32 lay_stretch(u64 seed, Node a, Node b, u32 wobble, bool short_is_straight, RoadSegment *out, u32 n)
{
    if (short_is_straight && fx_length(a.x, a.z, b.x, b.z) <= M(30)) wobble = 0;
    const Stretch s = road_stretch(seed, a.x, a.z, b.x, b.z, wobble);
    if (!s.round) { out[n++] = (RoadSegment){ a.x, a.z, b.x, b.z, s.wobble, BRIDGE_NONE }; return n; }
    out[n++] = (RoadSegment){ a.x, a.z, s.x, s.z, 0, BRIDGE_NONE };
    out[n++] = (RoadSegment){ s.x, s.z, b.x, b.z, 0, BRIDGE_NONE };
    return n;
}

/* A way from a to b, over a bridge wherever there is a good place for one. */
static u32 lay_way(u64 seed, Node a, Node b, u32 wobble, RoadBridge whose, RoadSegment *out, u32 n, u32 max)
{
    Crossing over[ROAD_MAX_CROSSINGS];
    const u32 count = road_crossings(seed, a.x, a.z, b.x, b.z, over);
    if (n + 3 * count + 2 > max) return n;
    for (u32 i = 0; i < count; ++i) {
        const Crossing *c = &over[i];
        n = lay_stretch(seed, a, (Node){ c->ax, c->az }, wobble, true, out, n);
        out[n++] = (RoadSegment){ c->ax, c->az, c->bx, c->bz, 0, (u8)whose };
        a = (Node){ c->bx, c->bz };
        wobble = wobble ? wobble * 0x9E3779B1u | 1u : 0;
    }
    return lay_stretch(seed, a, b, wobble, count > 0, out, n);
}

/* Who keeps up the bridges of a road between two cells. */
static RoadBridge road_keeper(SettleGrid *g, i32 ax, i32 az, i32 bx, i32 bz)
{
    RoadBridge best = BRIDGE_OF_THE_ROAD;
    for (int end = 0; end < 2; ++end) {
        const i32 cx = end ? bx : ax, cz = end ? bz : az;
        const u8 kind = grid_kind(g, cx, cz);
        if (kind == SITE_NONE) continue;
        const Site s = { .kind = kind, .layout_seed = lattice_hash(LAYER_SEED(g->seed, 23), cx, cz) };
        const RoadBridge whose = world_settlement_deserted(&s) ? BRIDGE_FORSAKEN : kind == SITE_TOWN ? BRIDGE_OF_TOWN : BRIDGE_OF_VILLAGE;
        if (best == BRIDGE_OF_THE_ROAD || whose > best) best = whose;
    }
    return best;
}

/* The road from one node to the next, 'side' the way it leaves (town_gate). In
 * a town it runs straight to its gate and through it. */
static u32 lay_road(SettleGrid *g, i32 cx, i32 cz, int side, u32 wobble, RoadSegment *out, u32 n, u32 max)
{
    const i32 bx = cx + (side == 1), bz = cz + (side == 0);
    const RoadBridge whose = road_keeper(g, cx, cz, bx, bz);
    Node a = road_node(g->seed, cx, cz), b = road_node(g->seed, bx, bz);
    for (int end = 0; end < 2; ++end) {
        const i32 tx = end ? bx : cx, tz = end ? bz : cz;
        if (grid_kind(g, tx, tz) != SITE_TOWN || n + 2 > max) continue;
        const int gate = end ? side + 2 : side;
        Node *node = end ? &b : &a, in, outside;
        town_gate(g->seed, tx, tz, gate, -M(7), &in.x, &in.z);
        town_gate(g->seed, tx, tz, gate, M(7), &outside.x, &outside.z);
        n = lay_way(g->seed, *node, in, 0, whose, out, n, max);
        if (n < max) out[n++] = (RoadSegment){ in.x, in.z, outside.x, outside.z, 0, BRIDGE_NONE };
        *node = outside;
    }
    return lay_way(g->seed, a, b, wobble, whose, out, n, max);
}

static u32 net_of_cells(SettleGrid *g, i32 cell_x, i32 cell_z, i32 first, RoadSegment *out, u32 max)
{
    u32 n = 0;
    for (i32 cz = cell_z + first; cz <= cell_z + 1; ++cz)
        for (i32 cx = cell_x + first; cx <= cell_x + 1; ++cx) {
            const u32 wobble = lattice_hash(LAYER_SEED(g->seed, 22), cz, cx);
            const bool here = grid_kind(g, cx, cz) != SITE_NONE;
            if (here || grid_kind(g, cx + 1, cz) != SITE_NONE || road_east(g->seed, cx, cz))
                n = lay_road(g, cx, cz, 1, wobble, out, n, max);
            if (here || grid_kind(g, cx, cz + 1) != SITE_NONE || road_south(g->seed, cx, cz))
                n = lay_road(g, cx, cz, 0, wobble ^ 0x5A5A5A5Au, out, n, max);
        }
    return n;
}

/* The roads and tracks that start in the cells from 'first' to +1 around one. */
static u32 roads_of_cells(u64 seed, i32 cell_x, i32 cell_z, i32 first, RoadSegment *out, u32 max)
{
    SettleGrid g;
    settle_grid(seed, cell_x, cell_z, &g);
    u32 n = net_of_cells(&g, cell_x, cell_z, first, out, max);
    for (i32 cz = cell_z + first; cz <= cell_z + 1; ++cz)
        for (i32 cx = cell_x + first; cx <= cell_x + 1; ++cx) {
            const Site s = site_at(&g, cx, cz);
            if (n == max || s.kind == SITE_NONE || site_is_settlement(&s) || in_the_wilds(seed, s.x, s.z)) continue;
            const Vec3fx gate = site_point(&s, 0, SHAPES[s.kind].gate);
            const Node a = road_node(seed, cx, cz);
            out[n++] = (RoadSegment){ gate.x, gate.z, a.x, a.z, 0, BRIDGE_NONE };   /* a straight track */
        }
    return n;
}

u32 world_roads_near(u64 seed, i32 cell_x, i32 cell_z, RoadSegment *out, u32 max)
{
    return roads_of_cells(seed, cell_x, cell_z, -1, out, max);
}

u32 world_roads_around(u64 seed, i32 cell_x, i32 cell_z, RoadSegment *out, u32 max)
{
    return roads_of_cells(seed, cell_x, cell_z, -2, out, max);
}

void road_segment_point(const RoadSegment *r, fx length, fx along, fx *x, fx *z)
{
    const fx t = fx_div(along, length), ex = r->bx - r->ax, ez = r->bz - r->az;
    *x = r->ax + fx_mul(t, ex);
    *z = r->az + fx_mul(t, ez);
    if (!r->wobble_seed) return;
    /* the same bend road_segment_distance measures from */
    const fx window = 4 * fx_mul(t, FX_ONE - t);
    const fx offset = fx_mul(fx_mul(value_noise(r->wobble_seed, along, 0, 5) - FX_HALF, 2 * ROAD_MAX_BEND), window);
    *x += fx_mul(offset, fx_div(ez, length));
    *z -= fx_mul(offset, fx_div(ex, length));
}

fx road_segment_distance(const RoadSegment *r, fx x, fx z)
{
    return road_segment_distance_within(r, x, z, ROAD_FAR);
}

fx road_segment_distance_within(const RoadSegment *r, fx x, fx z, fx limit)
{
    /* cheap reject: well outside the segment's box */
    fx margin = limit + ROAD_MAX_BEND;
    if (x < PG_MIN(r->ax, r->bx) - margin || x > PG_MAX(r->ax, r->bx) + margin ||
        z < PG_MIN(r->az, r->bz) - margin || z > PG_MAX(r->az, r->bz) + margin) return limit;

    /* 64-bit products: a segment can be longer than Q16.16 can square */
    i64 ex = r->bx - r->ax, ez = r->bz - r->az;
    i64 dx = x - r->ax, dz = z - r->az;
    i64 len2 = ex * ex + ez * ez;                       /* Q32.32 */
    if (len2 == 0) return limit;
    fx len = (fx)isqrt64((u64)len2);                    /* Q16.16 */
    fx t = (fx)((dx * ex + dz * ez) / (len2 >> FX_SHIFT));
    fx dist;
    if (t <= 0 || t >= FX_ONE) {
        i64 px = t <= 0 ? dx : x - r->bx, pz = t <= 0 ? dz : z - r->bz;
        dist = (fx)isqrt64((u64)(px * px + pz * pz));
    } else {
        fx side = (fx)((dx * ez - dz * ex) / len);
        fx offset = 0;
        if (r->wobble_seed) {
            /* a gentle bend, fading to nothing at both ends so roads meet at their nodes */
            fx along = fx_mul(t, len);
            fx window = 4 * fx_mul(t, FX_ONE - t);
            offset = fx_mul(fx_mul(value_noise(r->wobble_seed, along, 0, 5) - FX_HALF, 2 * ROAD_MAX_BEND), window);
        }
        dist = fx_abs(side - offset);
    }
    return PG_MIN(dist, limit);
}

fx world_road_distance(u64 seed, fx x, fx z)
{
    RoadSegment roads[ROAD_MAX_NEAR];
    u32 n = world_roads_near(seed, world_site_cell(x), world_site_cell(z), roads, ROAD_MAX_NEAR);
    fx best = ROAD_FAR;
    for (u32 i = 0; i < n; ++i) best = PG_MIN(best, road_segment_distance(&roads[i], x, z));
    return best;
}

/* ----------------------------------------------------------------- pieces */

static bool on_road(const Builder *b, fx x, fx z, fx reach)
{
    for (u32 i = 0; i < b->road_count; ++i)
        if (road_segment_distance(&b->roads[i], x, z) < ROAD_HALF_WIDTH + reach) return true;
    return false;
}

/* A piece at (right, forward) in the site's frame, turned by 'yaw' from the site. */
static void emit(Builder *b, PieceKind kind, fx right, fx forward, Angle yaw, fx half_length, fx half_width, fx base, fx height)
{
    Vec3fx p = site_point(b->site, right, forward);
    bool overhead = kind == PIECE_LINTEL || kind == PIECE_STAIRS;   /* never in a road's way */
    if (b->out->piece_count >= SITE_MAX_PIECES) return;
    if (!overhead && on_road(b, p.x, p.z, PG_MAX(half_length, half_width) + FX_HALF)) return;
    b->out->pieces[b->out->piece_count++] = (SitePiece){ (u8)kind, (Angle)(b->site->yaw + yaw), p.x, p.z, half_length, half_width, base, height, 0 };
}

Building *add_building(Builder *b, Building p, fx x, fx z, fx door_x, fx door_z)
{
    SiteLayout *l = b->out;
    if (l->building_count >= SITE_MAX_BUILDINGS) return NULL;
    const i32 ground = (world_height_unbuilt(b->seed, door_x, door_z) + WORLD_BLOCK / 2) >> (FX_SHIFT - 2);
    p.number = (u16)l->building_count;
    p.x = (x + WORLD_BLOCK / 2 - building_size_x(&p) * WORLD_BLOCK / 2) >> (FX_SHIFT - 2);
    p.z = (z + WORLD_BLOCK / 2 - building_size_z(&p) * WORLD_BLOCK / 2) >> (FX_SHIFT - 2);
    p.y = ground + 1;   /* one block up from the doorstep */
    l->buildings[l->building_count] = p;
    return &l->buildings[l->building_count++];
}

static void build_ruin(Builder *b)
{
    static const u8 WAS[8] = { BUILD_CHAPEL, BUILD_CHAPEL, BUILD_FARMHOUSE, BUILD_TAVERN, BUILD_TOWN_TOWER, BUILD_TOWN_TOWER, BUILD_SMITHY, BUILD_LIBRARY };
    const Site *s = b->site;
    Building p = { .kind = WAS[rng_range(&b->rng, 0, 7)], .seed = s->layout_seed, .turn = facing_turn(fx_sin(s->yaw), fx_cos(s->yaw)) };
    p.decay = (u8)(130 + rng_range(&b->rng, 0, 70));
    building_measure(&p, 0);
    add_building(b, p, s->x, s->z, s->x, s->z);

    const i32 heaps = rng_range(&b->rng, 4, 8);   /* what fell further out */
    for (i32 i = 0; i < heaps; ++i) {
        const Angle a = (Angle)rng_range(&b->rng, 0, 65535), lie = (Angle)rng_range(&b->rng, 0, 65535);
        const fx d = roll(b, M(10), M(14)), half_length = roll(b, DM(6), DM(12)), half_width = roll(b, DM(5), DM(10));
        emit(b, PIECE_RUBBLE, fx_mul(d, fx_sin(a)), fx_mul(d, fx_cos(a)), lie, half_length, half_width, 0, DM(5));
    }
    const i32 graves = p.kind == BUILD_CHAPEL ? rng_range(&b->rng, 3, 7) : 0;   /* a churchyard behind it */
    for (i32 i = 0; i < graves; ++i) {
        const fx r = roll(b, -M(6), M(6)), f = -roll(b, M(11), M(14)), height = roll(b, DM(6), DM(11));
        const Angle lean = (Angle)rng_range(&b->rng, -1500, 1500);
        emit(b, PIECE_GRAVE, r, f, lean, DM(1), DM(4), 0, height);
    }
}

/* One building of its own (castle.c). A good half have been given up. */
static void build_castle_site(Builder *b)
{
    const Site *s = b->site;
    Building p = { .kind = BUILD_CASTLE, .seed = s->layout_seed, .turn = (u8)(s->yaw / ANGLE_QUARTER) };
    const i32 fate = rng_range(&b->rng, 0, 99), wear = rng_range(&b->rng, 0, 60);
    p.decay = (u8)(fate < 45 ? 0 : 50 + wear);
    p.lit = p.decay == 0;
    building_measure(&p, 0);
    add_building(b, p, s->x, s->z, s->x, s->z);
}

static void build_crypt(Builder *b)
{
    /* an intact mausoleum, open to the front, over the stairs */
    emit(b, PIECE_WALL, -DM(24), -DM(3), 0, DM(28), DM(3), 0, DM(32));
    emit(b, PIECE_WALL,  DM(24), -DM(3), 0, DM(28), DM(3), 0, DM(32));
    emit(b, PIECE_WALL, 0, -DM(31), ANGLE_QUARTER, DM(27), DM(3), 0, DM(32));
    emit(b, PIECE_PILLAR, -DM(20), DM(26), 0, DM(4), DM(4), 0, DM(32));
    emit(b, PIECE_PILLAR,  DM(20), DM(26), 0, DM(4), DM(4), 0, DM(32));
    emit(b, PIECE_LINTEL, 0, DM(26), 0, DM(5), DM(27), DM(30), DM(6));
    emit(b, PIECE_LINTEL, 0, -DM(3), 0, DM(32), DM(29), DM(32), DM(4));   /* the roof, in two steps */
    emit(b, PIECE_LINTEL, 0, -DM(5), 0, DM(24), DM(21), DM(36), DM(4));
    emit(b, PIECE_STAIRS, 0, -DM(5), 0, DM(16), DM(12), 0, DM(1));

    i32 graves = rng_range(&b->rng, 4, 8);
    for (i32 i = 0; i < graves; ++i) {
        fx r = roll(b, M(3), M(7));
        if (!rng_range(&b->rng, 0, 1)) r = -r;
        fx f = roll(b, -M(4), M(4));
        Angle lean = (Angle)rng_range(&b->rng, -2000, 2000);
        emit(b, PIECE_GRAVE, r, f, lean, DM(1), DM(4), 0, roll(b, DM(6), DM(12)));
    }
}

/* The way in runs between two walls of rock under a vault, to where the dark
 * takes over. The crag behind it is terrain (highlands.c). */
static void build_cave(Builder *b)
{
    const fx wall = DM(8), mid = -CAVE_SLOT_DEPTH / 2;
    emit(b, PIECE_ROCK, -(CAVE_SLOT_HALF_WIDTH + wall), mid, 0, CAVE_SLOT_DEPTH / 2, wall, 0, DM(42));
    emit(b, PIECE_ROCK,   CAVE_SLOT_HALF_WIDTH + wall,  mid, 0, CAVE_SLOT_DEPTH / 2, wall, 0, DM(42));
    emit(b, PIECE_ROCK, 0, -CAVE_SLOT_DEPTH - DM(5), ANGLE_QUARTER, CAVE_SLOT_HALF_WIDTH + 2 * wall, DM(6), 0, DM(42));
    emit(b, PIECE_VAULT, 0, mid, 0, CAVE_SLOT_DEPTH / 2, CAVE_SLOT_HALF_WIDTH, 0, DM(34));   /* drawn with the walls */

    i32 heaps = rng_range(&b->rng, 3, 5);   /* what has come down from above */
    for (i32 i = 0; i < heaps; ++i) {
        fx r = roll(b, DM(30), DM(70));
        if (!rng_range(&b->rng, 0, 1)) r = -r;
        fx f = roll(b, DM(5), DM(35));
        Angle yaw = (Angle)rng_range(&b->rng, 0, 65535);
        fx half_length = roll(b, DM(6), DM(13));
        fx half_width = roll(b, DM(5), DM(10));
        emit(b, PIECE_RUBBLE, r, f, yaw, half_length, half_width, 0, DM(7));
    }
}

static void lay_out(u64 seed, const Site *site, SiteLayout *out)
{
    out->piece_count = out->building_count = 0;
    if (site->kind == SITE_NONE) return;
    Builder b = { .site = site, .seed = seed, .out = out };
    rng_seed(&b.rng, site->layout_seed, 7);
    b.road_count = world_roads_near(seed, site->cell_x, site->cell_z, b.roads, ROAD_MAX_NEAR);
    switch ((SiteKind)site->kind) {
    case SITE_RUIN:    build_ruin(&b);        break;
    case SITE_CASTLE:  build_castle_site(&b); break;
    case SITE_CRYPT:   build_crypt(&b);       break;
    case SITE_CAVE:    build_cave(&b);        break;
    case SITE_VILLAGE:
    case SITE_TOWN:    build_settlement(&b);  break;
    default: break;
    }
}

const SiteLayout *world_site_layout(u64 seed, const Site *site)
{
    enum { KEPT = 6 };
    typedef struct { bool used; u64 seed; i32 cx, cz; u8 kind; SiteLayout layout; } Entry;
    static PG_TLS Entry cache[KEPT];
    static PG_TLS u32 next;
    for (u32 i = 0; i < KEPT; ++i) {
        const Entry *e = &cache[i];
        if (e->used && e->seed == seed && e->cx == site->cell_x && e->cz == site->cell_z && e->kind == site->kind) return &e->layout;
    }
    Entry *e = &cache[next++ % KEPT];
    e->used = true;
    e->seed = seed;
    e->cx = site->cell_x;
    e->cz = site->cell_z;
    e->kind = site->kind;
    lay_out(seed, site, &e->layout);
    return &e->layout;
}

u32 world_site_buildings(u64 seed, const Site *site, Building *out, u32 max)
{
    const SiteLayout *l = world_site_layout(seed, site);
    const u32 n = PG_MIN(l->building_count, max);
    memcpy(out, l->buildings, n * sizeof *out);
    return n;
}
