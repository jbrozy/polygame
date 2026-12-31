#include "bridges.h"
#include "rivers.h"
#include "sites_internal.h"
#include "world.h"
#include "world_noise.h"
#include "../core/hash.h"

#define STRIDE        M(8)     /* a road is searched for water at this pace: no bend of a river is shorter */
#define SEARCH_STEPS  8        /* up and down the river for a better place ... */
#define SEARCH_STEP   M(3)     /* ... this far apart */
#define SHARED        M(32)    /* roads that meet a river this close together look in the same places, and share a bridge */
#define REACH         M(17)    /* the furthest water's edge from the middle of the channel */
#define DECK_HALF     M(3)     /* the water has to end this far to both sides of the way, too */
#define WET           M(1)     /* half a width a cart does not splash through */
#define CAMP_CLEAR    M(17)    /* no deck begins in the first camp */

/* ---------------------------------------------------------------- dry land */

/* Where a stretch gets wet, if it does: from and to, in metres along it. */
static bool gets_wet(u64 seed, const RoadSegment *r, fx *from, fx *to)
{
    const fx len = fx_length(r->ax, r->az, r->bx, r->bz);
    bool wet = false;
    for (fx along = 0; along < len; along += M(4)) {
        fx x, z;
        road_segment_point(r, len, along, &x, &z);
        if (river_sample(seed, x, z).distance >= WORLD_RIVER_HALF_WIDTH + M(2)) continue;
        if (!wet) *from = along;
        *to = along;
        wet = true;
    }
    return wet;
}

static Stretch find_stretch(u64 seed, const RoadSegment *wished)
{
    RoadSegment r = *wished;
    fx from, to, mx, mz;
    if (!gets_wet(seed, &r, &from, &to)) return (Stretch){ .wobble = r.wobble_seed };
    r.wobble_seed = 0;
    if (!gets_wet(seed, &r, &from, &to)) return (Stretch){ 0 };
    road_segment_point(&r, fx_length(r.ax, r.az, r.bx, r.bz), from / 2 + to / 2, &mx, &mz);
    const RiverSample river = river_sample(seed, mx, mz);
    for (i32 k = 2; k < 18; ++k) {   /* to one side and the other, further each time */
        const fx off = (k & 1 ? -1 : 1) * (k / 2) * M(4), x = mx - fx_mul(river.flow_z, off), z = mz + fx_mul(river.flow_x, off);
        const RoadSegment there = { r.ax, r.az, x, z, 0, BRIDGE_NONE }, on = { x, z, r.bx, r.bz, 0, BRIDGE_NONE };
        if (!gets_wet(seed, &there, &from, &to) && !gets_wet(seed, &on, &from, &to)) return (Stretch){ .round = true, .x = x, .z = z };
    }
    return (Stretch){ 0 };   /* a ford, then */
}

Stretch road_stretch(u64 seed, fx ax, fx az, fx bx, fx bz, u32 wobble)
{
    enum { KEPT = 1024 };
    typedef struct { u64 seed; RoadSegment road; bool known; Stretch way; } Entry;
    static PG_TLS Entry cache[KEPT];
    Entry *e = &cache[lattice_hash(seed ^ wobble, ax ^ bx, az ^ bz) % KEPT];
    const RoadSegment *k = &e->road;
    if (!e->known || e->seed != seed || k->ax != ax || k->az != az || k->bx != bx || k->bz != bz || k->wobble_seed != wobble) {
        *e = (Entry){ .seed = seed, .road = { ax, az, bx, bz, wobble, BRIDGE_NONE }, .known = true };
        e->way = find_stretch(seed, &e->road);
    }
    return e->way;
}

/* ---------------------------------------------------------------- crossing */

/* Metres from (x, z) along one axis to dry land. REACH: too far. */
static fx to_the_bank(u64 seed, fx x, fx z, bool along_z, int sign)
{
    for (fx d = FX_ONE; d < REACH; d += FX_HALF) {
        bool dry = true;
        for (int side = -1; side <= 1 && dry; ++side) {
            const fx a = sign * d, c = side * DECK_HALF;
            dry = river_sample(seed, x + (along_z ? c : a), z + (along_z ? a : c)).distance >= WORLD_RIVER_HALF_WIDTH;
        }
        if (dry) return d;
    }
    return REACH;
}

/* The best place to cross a river that a road meets at 'along'. */
static bool find_place(u64 seed, int family, i32 band, fx along, Crossing *out)
{
    const bool along_z = family == 0;   /* square to the way the river runs */
    fx toll[2 * SEARCH_STEPS + 1];
    along = (along + SHARED / 2) & ~(SHARED - 1);
    for (i32 k = 0; k <= 2 * SEARCH_STEPS; ++k) {
        const fx aside = (k - SEARCH_STEPS) * SEARCH_STEP;
        const RiverPoint p = river_point(seed, family, band, along + aside);
        toll[k] = fx_mul(2 * p.half_width, FX_ONE + fx_mul(p.slope, p.slope)) + fx_abs(aside) * 2 / 5;
        if (p.half_width < WET) toll[k] = M(1000);
    }
    for (int attempt = 0; attempt < 4; ++attempt) {
        i32 best = 0;
        for (i32 k = 1; k <= 2 * SEARCH_STEPS; ++k) if (toll[k] < toll[best]) best = k;
        if (toll[best] >= M(1000)) return false;
        for (i32 k = PG_MAX(best - 1, 0); k <= PG_MIN(best + 1, 2 * SEARCH_STEPS); ++k) toll[k] = M(1000);   /* next time somewhere else */

        const fx at = along + (best - SEARCH_STEPS) * SEARCH_STEP;
        const fx centre = river_point(seed, family, band, at).across;
        const fx x = along_z ? at : centre, z = along_z ? centre : at;
        const fx back = to_the_bank(seed, x, z, along_z, -1), ahead = to_the_bank(seed, x, z, along_z, 1);
        if (back >= REACH || ahead >= REACH) continue;
        const fx from = centre - back - BRIDGE_BANK - BRIDGE_LEAD, to = centre + ahead + BRIDGE_BANK + BRIDGE_LEAD;
        *out = along_z ? (Crossing){ at, from, at, to } : (Crossing){ from, at, to, at };
        return true;
    }
    return false;
}

/* A way from a to b, walked in whole metres: it may be longer than fx can square. */
typedef struct Way { fx ax, az; i64 ex, ez; fx len; } Way;

static fx progress(const Way *w, fx x, fx z)
{
    return (fx)(((i64)(x - w->ax) * w->ex + (i64)(z - w->az) * w->ez) / w->len);
}

static u32 find_crossings(u64 seed, fx ax, fx az, fx bx, fx bz, Crossing out[ROAD_MAX_CROSSINGS])
{
    const Way w = { ax, az, (i64)bx - ax, (i64)bz - az, fx_length(ax, az, bx, bz) };
    if (w.len < 2 * M(12)) return 0;
    const i32 steps = w.len / STRIDE + 1;
    Crossing found[8];
    u32 n = 0;
    for (int family = 0; family < RIVER_FAMILIES; ++family) {
        const fx a0 = family ? az : ax, c0 = family ? ax : az, a1 = family ? bz : bx, c1 = family ? bx : bz;
        for (i32 band = river_band(family, PG_MIN(c0, c1)) - 1; band <= river_band(family, PG_MAX(c0, c1)) + 1; ++band) {
            if (!river_band_reaches(family, band, PG_CLAMP(river_band_middle(family, band), PG_MIN(c0, c1), PG_MAX(c0, c1)), 0)) continue;
            fx before = 0;
            const u32 first = n;
            u32 met = 0;
            for (i32 i = 0; i <= steps; ++i) {
                const fx along = a0 + (fx)((i64)(a1 - a0) * i / steps), across = c0 + (fx)((i64)(c1 - c0) * i / steps);
                const fx off = across - river_point(seed, family, band, along).across;
                if (i > 0 && (off < 0) != (before < 0) && n < ARRAY_COUNT(found)) {
                    /* between the last two steps, in proportion */
                    const fx back = (fx)((i64)(a1 - a0) / steps * fx_abs(off) / PG_MAX(fx_abs(off) + fx_abs(before), 1));
                    n += find_place(seed, family, band, along - back, &found[n]);
                    met++;
                }
                before = off;
            }
            /* over and back again: better round the bend, if there is a way */
            if (met && met % 2 == 0 && find_stretch(seed, &(RoadSegment){ ax, az, bx, bz, 0, BRIDGE_NONE }).round) n = first;
        }
    }

    /* in the order they come; one that would lead back, or into another, is left a ford */
    u32 kept = 0;
    fx done = M(3);
    while (kept < ROAD_MAX_CROSSINGS) {
        u32 next = n;
        fx from = 0, to = 0;
        for (u32 i = 0; i < n; ++i) {
            fx pa = progress(&w, found[i].ax, found[i].az), pb = progress(&w, found[i].bx, found[i].bz);
            const fx lo = PG_MIN(pa, pb), hi = PG_MAX(pa, pb);
            if (lo < done || hi > w.len - M(3)) continue;
            if (next == n || lo < from) { next = i; from = lo; to = hi; }
        }
        if (next == n) break;
        done = to + M(3);
        Crossing c = found[next];
        /* a river that runs along the road is crossed square to both: go by the shorter way */
        const fx here_x = kept ? out[kept - 1].bx : ax, here_z = kept ? out[kept - 1].bz : az;
        const fx on = fx_length(here_x, here_z, c.ax, c.az) + fx_length(c.bx, c.bz, bx, bz), back = fx_length(here_x, here_z, c.bx, c.bz) + fx_length(c.ax, c.az, bx, bz);
        if (back < on) c = (Crossing){ c.bx, c.bz, c.ax, c.az };
        const fx camp = PG_MIN(v3fx_length_xz(v3fx(PG_CLAMP(c.ax, -M(99), M(99)), 0, PG_CLAMP(c.az, -M(99), M(99)))),
                               v3fx_length_xz(v3fx(PG_CLAMP(c.bx, -M(99), M(99)), 0, PG_CLAMP(c.bz, -M(99), M(99)))));
        if (camp < CAMP_CLEAR - BRIDGE_LEAD) continue;
        out[kept++] = c;
    }
    return kept;
}

/* Roads are laid anew for every question about them, so each thread keeps
 * what it has found out about the last ones. */
u32 road_crossings(u64 seed, fx ax, fx az, fx bx, fx bz, Crossing out[ROAD_MAX_CROSSINGS])
{
    enum { KEPT = 1024 };
    typedef struct { u64 seed; fx ax, az, bx, bz; bool known; u8 count; Crossing at[ROAD_MAX_CROSSINGS]; } Entry;
    static PG_TLS Entry cache[KEPT];
    Entry *e = &cache[lattice_hash(seed ^ cell_bits(ax, bz), az, bx) % KEPT];
    if (!e->known || e->seed != seed || e->ax != ax || e->az != az || e->bx != bx || e->bz != bz) {
        *e = (Entry){ .seed = seed, .ax = ax, .az = az, .bx = bx, .bz = bz, .known = true };
        e->count = (u8)find_crossings(seed, ax, az, bx, bz, e->at);
    }
    for (u32 i = 0; i < e->count; ++i) out[i] = e->at[i];
    return e->count;
}

/* ------------------------------------------------------------------ bridge */

#define WATER_BLOCK (-7)   /* the first block that stands clear of the water */
#define HIGHEST     34     /* blocks a deck may lie above it */

/* What the people and the land here would build, and how it has fared. */
static void choose(u64 seed, const RoadSegment *r, fx x, fx z, fx water, Building *b)
{
    const u32 luck = lattice_hash(b->seed, 1, 0) & 255u, fate = lattice_hash(b->seed, 2, 0) & 255u;
    const WorldBiome land = world_biome(seed, x, z);
    const fx gloom = world_gloom(seed, x, z);
    const bool open = land == WORLD_BIOME_MOOR || land == WORLD_BIOME_GROVE, narrow = water < M(10);
    const RoadBridge near = (RoadBridge)r->bridge;

    if (near == BRIDGE_OF_TOWN)         b->kind = luck < 190 ? BUILD_BRIDGE_STONE : BUILD_BRIDGE_COVERED;
    else if (near == BRIDGE_OF_VILLAGE) b->kind = luck < 100 ? BUILD_BRIDGE_COVERED : luck < 180 ? BUILD_BRIDGE_TIMBER : BUILD_BRIDGE_STONE;
    else if (narrow && open)            b->kind = luck < 190 ? BUILD_BRIDGE_SLABS : BUILD_BRIDGE_STONE;
    else if (narrow)                    b->kind = luck < 170 ? BUILD_BRIDGE_LOGS : BUILD_BRIDGE_TIMBER;
    else if (open)                      b->kind = luck < 165 ? BUILD_BRIDGE_STONE : BUILD_BRIDGE_TIMBER;
    else                                b->kind = luck < 150 ? BUILD_BRIDGE_TIMBER : luck < 225 ? BUILD_BRIDGE_STONE : BUILD_BRIDGE_COVERED;
    if (b->kind == BUILD_BRIDGE_COVERED && water < M(8)) b->kind = BUILD_BRIDGE_TIMBER;

    /* who looks after it? */
    const i32 rot = near == BRIDGE_OF_TOWN ? 20 : near == BRIDGE_OF_VILLAGE ? 45 : near == BRIDGE_FORSAKEN ? 150 : 80;
    const i32 bad = fx_to_int(gloom * 60) + fx_to_int(world_corruption(seed, x, z).strength * 70);
    b->decay = (u8)PG_CLAMP(rot + bad + (i32)fate / 3 - 30, 5, 250);
    b->lit = near == BRIDGE_OF_TOWN || near == BRIDGE_OF_VILLAGE;
}

static i32 land_above_water(u64 seed, fx x, fx z)
{
    return ((world_height_unbuilt(seed, x, z) + WORLD_BLOCK / 2) >> (FX_SHIFT - 2)) - WATER_BLOCK;
}

static Building lay_bridge(u64 seed, const RoadSegment *r)
{
    const bool along_z = fx_abs(r->bz - r->az) > fx_abs(r->bx - r->ax);
    const fx x0 = PG_MIN(r->ax, r->bx), z0 = PG_MIN(r->az, r->bz);
    const fx length = PG_MAX(fx_abs(r->bx - r->ax), fx_abs(r->bz - r->az)) - 2 * BRIDGE_LEAD;
    const fx from = (along_z ? z0 : x0) + BRIDGE_LEAD, x = along_z ? x0 : x0 + BRIDGE_LEAD + length / 2, z = along_z ? z0 + BRIDGE_LEAD + length / 2 : z0;

    Building b = { .turn = along_z ? 0 : 1, .y = WATER_BLOCK };
    b.seed = lattice_hash(LAYER_SEED(seed, 90), x >> (FX_SHIFT - 2), z >> (FX_SHIFT - 2));
    choose(seed, r, x, z, length - 2 * BRIDGE_BANK, &b);
    b.depth = (u16)(length / WORLD_BLOCK);
    building_measure(&b, 0);

    /* level with the land at both ends, but well above the water */
    const i32 clear = b.kind == BUILD_BRIDGE_SLABS ? 3 : b.kind == BUILD_BRIDGE_LOGS ? 4 : b.kind == BUILD_BRIDGE_COVERED ? 7 : 6;
    const fx far = from + length + FX_ONE, near = from - FX_ONE;
    i32 low = PG_CLAMP(land_above_water(seed, along_z ? x : near, along_z ? near : z), clear, HIGHEST);
    i32 high = PG_CLAMP(land_above_water(seed, along_z ? x : far, along_z ? far : z), clear, HIGHEST);
    const i32 most = b.kind == BUILD_BRIDGE_COVERED ? 0 : b.depth / 9;   /* a roofed one lies level */
    low = PG_MAX(low, high - most);
    high = PG_MAX(high, low - most);
    b.deck = (u16)low;
    b.climb = (i16)(high - low);
    b.height = (u16)(b.height + PG_MAX(low, high));

    const fx half_wide = b.width * WORLD_BLOCK / 2;
    b.x = (along_z ? x - half_wide : from) >> (FX_SHIFT - 2);
    b.z = (along_z ? from : z - half_wide) >> (FX_SHIFT - 2);
    return b;
}

Building bridge_on(u64 seed, const RoadSegment *r)
{
    enum { KEPT = 64 };
    typedef struct { u64 seed; RoadSegment road; bool known; Building b; } Entry;
    static PG_TLS Entry cache[KEPT];
    Entry *e = &cache[lattice_hash(seed, r->ax ^ r->bx, r->az ^ r->bz) % KEPT];
    const RoadSegment *k = &e->road;
    if (!e->known || e->seed != seed || k->ax != r->ax || k->az != r->az || k->bx != r->bx || k->bz != r->bz) {
        const Building b = lay_bridge(seed, r);   /* asks for the land, which asks for the roads */
        *e = (Entry){ seed, *r, true, b };
    }
    return e->b;
}

static bool share_ground(const Building *a, const Building *b)
{
    return a->x < b->x + building_size_x(b) && b->x < a->x + building_size_x(a) && a->z < b->z + building_size_z(b) && b->z < a->z + building_size_z(a);
}

u32 world_bridges(u64 seed, i32 cell_x, i32 cell_z, Building *out, u32 max)
{
    RoadSegment roads[ROAD_MAX_NEAR];
    const u32 count = world_roads_near(seed, cell_x, cell_z, roads, ROAD_MAX_NEAR);
    u32 n = 0;
    for (u32 i = 0; i < count && n < max; ++i) {
        const RoadSegment *r = &roads[i];
        if (!r->bridge || world_site_cell(r->ax / 2 + r->bx / 2) != cell_x || world_site_cell(r->az / 2 + r->bz / 2) != cell_z) continue;
        out[n] = bridge_on(seed, r);
        out[n].number = (u16)n;
        bool taken = false;   /* two roads, one bridge */
        for (u32 k = 0; k < n && !taken; ++k) taken = share_ground(&out[k], &out[n]);
        n += !taken;
    }
    return n;
}
