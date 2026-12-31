#include "plots.h"
#include "bridges.h"
#include "sites.h"
#include "world.h"

#include <stdlib.h>
#include <string.h>

#define VERGE        FX_INT(4)    /* how far the ground runs back into the land */
#define CASTLE_VERGE FX_INT(12)
#define FULL         FX_ONE       /* level this far round a building: a metre of the land's grid */
#define RAMP         FX_INT(8)    /* from the land up to the end of a bridge */
#define SHOULDER     FX_INT(3)    /* and down again beside that */
#define MAX_PLOTS    48           /* in reach of one chunk */

/* The buildings that reach into one chunk, their verges included. */
typedef struct Plots {
    u64      seed;
    i32      cx, cz;
    bool     used;
    u32      count;
    Building building[MAX_PLOTS];
} Plots;

static fx verge_of(const Building *b) { return b->kind == BUILD_CASTLE ? CASTLE_VERGE : building_is_bridge(b->kind) ? RAMP : VERGE; }

/* Metres outside a building's rectangle, 0 inside. */
static fx outside(const Building *b, fx x, fx z)
{
    const fx x0 = b->x * WORLD_BLOCK, z0 = b->z * WORLD_BLOCK;
    const fx dx = PG_MAX(PG_MAX(x0 - x, x - x0 - building_size_x(b) * WORLD_BLOCK), 0);
    const fx dz = PG_MAX(PG_MAX(z0 - z, z - z0 - building_size_z(b) * WORLD_BLOCK), 0);
    return PG_MAX(dx, dz);
}

/* Adds the building if any of its ground lies in the chunk. */
static void add_plot(Plots *p, const Building *b)
{
    const fx side = FX_INT(WORLD_CHUNK_METRES), x0 = FX_INT(p->cx * WORLD_CHUNK_METRES), z0 = FX_INT(p->cz * WORLD_CHUNK_METRES);
    const fx far = verge_of(b) + FULL, bx = b->x * WORLD_BLOCK, bz = b->z * WORLD_BLOCK;
    if (p->count >= MAX_PLOTS) return;
    if (bx + building_size_x(b) * WORLD_BLOCK + far < x0 || bx - far > x0 + side) return;
    if (bz + building_size_z(b) * WORLD_BLOCK + far < z0 || bz - far > z0 + side) return;
    p->building[p->count++] = *b;
}

static void find_plots(u64 seed, i32 cx, i32 cz, Plots *p)
{
    const fx side = FX_INT(WORLD_CHUNK_METRES), x0 = FX_INT(cx * WORLD_CHUNK_METRES), z0 = FX_INT(cz * WORLD_CHUNK_METRES);
    const fx reach = SITE_MAX_RADIUS + CASTLE_VERGE + FULL;
    *p = (Plots){ .seed = seed, .cx = cx, .cz = cz, .used = true };
    for (i32 sz = world_site_cell(z0 - reach); sz <= world_site_cell(z0 + side + reach); ++sz)
        for (i32 sx = world_site_cell(x0 - reach); sx <= world_site_cell(x0 + side + reach); ++sx) {
            const Site s = world_site(seed, sx, sz);
            if (s.kind == SITE_NONE || s.x + reach < x0 || s.x - reach > x0 + side || s.z + reach < z0 || s.z - reach > z0 + side) continue;
            const SiteLayout *l = world_site_layout(seed, &s);
            for (u32 i = 0; i < l->building_count; ++i) add_plot(p, &l->buildings[i]);
        }

    const fx span = FX_INT(40);   /* half the longest bridge and its ramp */
    for (i32 sz = world_site_cell(z0 - span); sz <= world_site_cell(z0 + side + span); ++sz)
        for (i32 sx = world_site_cell(x0 - span); sx <= world_site_cell(x0 + side + span); ++sx) {
            Building bridge[CELL_MAX_BRIDGES];
            const u32 n = world_bridges(seed, sx, sz, bridge, CELL_MAX_BRIDGES);
            for (u32 i = 0; i < n; ++i) add_plot(p, &bridge[i]);
        }
}

static const Plots *plots_at(u64 seed, fx x, fx z)
{
    enum { SIDE = 16 };
    static PG_TLS Plots cache[SIDE][SIDE];
    const i32 cx = world_chunk_coord(x), cz = world_chunk_coord(z);
    Plots *p = &cache[cz & (SIDE - 1)][cx & (SIDE - 1)];
    if (!p->used || p->seed != seed || p->cx != cx || p->cz != cz) find_plots(seed, cx, cz, p);
    return p;
}

/* -------------------------------------------------------------------- land */

static fx eased(fx t) { return fx_mul(fx_mul(t, t), 3 * FX_ONE - 2 * t); }

/* Where (x, z) is to a bridge: metres from the end of its deck with the
 * smaller coordinate, and metres from its middle line. */
static fx along_bridge(const Building *b, fx x, fx z, fx *aside)
{
    const fx u = (b->turn & 1 ? z - b->z * WORLD_BLOCK : x - b->x * WORLD_BLOCK) - b->width * WORLD_BLOCK / 2;
    *aside = fx_abs(u);
    return b->turn & 1 ? x - b->x * WORLD_BLOCK : z - b->z * WORLD_BLOCK;
}

/* How much of the ground here is ramp, and how high that is. */
static fx ramp_at(const Building *b, fx x, fx z, fx *level)
{
    fx aside;
    const fx along = along_bridge(b, x, z, &aside), length = b->depth * WORLD_BLOCK, beside = aside - b->width * WORLD_BLOCK / 2 + FX_ONE;
    const bool far_end = along > length / 2;
    const fx out = far_end ? along - length : -along;   /* metres onto the land */
    if (out < -FX_RATIO(5, 2) || out >= RAMP || beside >= SHOULDER) return 0;
    *level = (b->y + b->deck + (far_end ? b->climb : 0)) * WORLD_BLOCK;
    fx w = out > FX_HALF ? eased(fx_div(RAMP - out, RAMP - FX_HALF)) : out < -FX_RATIO(3, 2) ? out + FX_RATIO(5, 2) : FX_ONE;
    return beside > 0 ? fx_mul(w, eased(fx_div(SHOULDER - beside, SHOULDER))) : w;
}

fx plots_level(u64 seed, fx x, fx z, fx land)
{
    const Plots *p = plots_at(seed, x, z);
    i64 weights = FX_ONE, sum = (i64)land * FX_ONE;
    for (u32 i = 0; i < p->count; ++i) {
        const Building *b = &p->building[i];
        if (b->kind == BUILD_TOWN_WALL) continue;
        if (building_is_bridge(b->kind)) {
            fx height = 0;
            const fx w = ramp_at(b, x, z, &height);
            const i64 k = (i64)w * FX_ONE / PG_MAX(FX_ONE - w, 1);
            weights += k;
            sum += k * height;
            continue;
        }
        const fx d = outside(b, x, z) - FULL, verge = verge_of(b);
        if (d >= verge) continue;
        const fx level = (b->y - 1) * WORLD_BLOCK;
        if (d <= 0) return level;
        const fx w = eased(fx_div(verge - d, verge));
        const i64 k = (i64)w * FX_ONE / PG_MAX(FX_ONE - w, 1);   /* the nearer, the heavier: whole at the wall */
        weights += k;
        sum += k * level;
    }
    return (fx)(sum / weights);
}

bool plots_near(u64 seed, fx x, fx z, fx reach)
{
    /* the list of a chunk holds what is within FULL + VERGE of it */
    for (i32 k = 0; k < 4; ++k) {
        const Plots *p = plots_at(seed, x + (k & 1 ? reach : -reach), z + (k & 2 ? reach : -reach));
        for (u32 i = 0; i < p->count; ++i)
            if (outside(&p->building[i], x, z) < reach) return true;
    }
    return false;
}

/* ------------------------------------------------------------------ blocks */

/* One building's solid blocks, a bit each, column by column. */
typedef struct Solids {
    bool     used;
    u32      last;
    Building of;
    i32      w, d, words;
    u64     *bits;
} Solids;

static bool same_building(const Building *a, const Building *b)
{
    return a->x == b->x && a->z == b->z && a->y == b->y && a->seed == b->seed && a->kind == b->kind &&
           a->turn == b->turn && a->decay == b->decay && a->climb == b->climb && a->width == b->width && a->depth == b->depth && a->deck == b->deck;
}

static void cut_solids(Solids *s, const Building *b)
{
    free(s->bits);
    *s = (Solids){ .used = true, .of = *b };
    BlockGrid g;
    if (!building_cut(b, &g)) return;
    s->w = g.w;
    s->d = g.d;
    s->words = (g.h + 63) >> 6;
    s->bits = calloc((size_t)g.w * (size_t)g.d * (size_t)s->words, sizeof *s->bits);
    const u8 *cell = g.cell;
    for (i32 y = 0; s->bits && y < g.h; ++y)
        for (i32 c = 0; c < g.w * g.d; ++c)
            if (block_is_solid(*cell++)) s->bits[c * s->words + (y >> 6)] |= 1ull << (y & 63);
    block_grid_free(&g);
}

static const Solids *solids_of(const Building *b)
{
    enum { KEPT = 40 };
    static PG_TLS Solids cache[KEPT];
    static PG_TLS u32 clock;
    Solids *oldest = &cache[0];
    for (u32 i = 0; i < KEPT; ++i) {
        Solids *s = &cache[i];
        if (s->used && same_building(&s->of, b)) { s->last = ++clock; return s; }
        if (!s->used || (oldest->used && s->last < oldest->last)) oldest = s;
    }
    cut_solids(oldest, b);
    oldest->last = ++clock;
    return oldest;
}

/* The column of blocks a building has at one place of the world. */
typedef struct Column { const u64 *bits; i32 y, h; } Column;

static bool column_at(const Building *b, i32 bx, i32 bz, Column *out)
{
    const i32 x = bx - b->x, z = bz - b->z;
    if (x < 0 || z < 0 || x >= building_size_x(b) || z >= building_size_z(b)) return false;
    const Solids *s = solids_of(b);
    if (!s->bits) return false;
    *out = (Column){ s->bits + (z * s->w + x) * s->words, b->y - BUILD_CELLAR, s->words * 64 };
    return true;
}

static bool solid_in(const Column *c, i32 y)   /* y in blocks of the world */
{
    const i32 at = y - c->y;
    return at >= 0 && at < c->h && (c->bits[at >> 6] >> (at & 63) & 1u);
}

enum { MAX_OVERLAP = 4 };   /* a wall's end reaches into its tower */

static u32 columns_at(u64 seed, fx x, fx z, Column out[MAX_OVERLAP])
{
    const Plots *p = plots_at(seed, x, z);
    const i32 bx = x >> (FX_SHIFT - 2), bz = z >> (FX_SHIFT - 2);
    u32 n = 0;
    for (u32 i = 0; i < p->count && n < MAX_OVERLAP; ++i) n += column_at(&p->building[i], bx, bz, &out[n]);
    return n;
}

static bool any_solid(const Column *c, u32 n, i32 y)
{
    for (u32 i = 0; i < n; ++i) if (solid_in(&c[i], y)) return true;
    return false;
}

static i32 top_of(const Column *c, u32 n)
{
    i32 top = c[0].y + c[0].h;
    for (u32 i = 1; i < n; ++i) top = PG_MAX(top, c[i].y + c[i].h);
    return top;
}

fx plots_floor(u64 seed, fx x, fx y, fx z)
{
    const fx land = world_block_top(seed, x, z);
    Column c[MAX_OVERLAP];
    const u32 n = columns_at(seed, x, z, c);
    if (n == 0 || y <= land) return land;
    const i32 low = land >> (FX_SHIFT - 2);
    for (i32 at = PG_MIN(y >> (FX_SHIFT - 2), top_of(c, n)); at > low; --at)
        if (!any_solid(c, n, at) && any_solid(c, n, at - 1)) return at * WORLD_BLOCK;
    return land;
}

fx plots_ceiling(u64 seed, fx x, fx y, fx z)
{
    Column c[MAX_OVERLAP];
    const u32 n = columns_at(seed, x, z, c);
    if (n == 0) return PLOTS_OPEN_SKY;
    const i32 top = top_of(c, n);
    for (i32 at = y >> (FX_SHIFT - 2); at < top; ++at)
        if (any_solid(c, n, at)) return at * WORLD_BLOCK;
    return PLOTS_OPEN_SKY;
}

bool plots_solid(u64 seed, Vec3fx at)
{
    Column c[MAX_OVERLAP];
    const u32 n = columns_at(seed, at.x, at.z, c);
    return n > 0 && any_solid(c, n, at.y >> (FX_SHIFT - 2));
}

i32 plots_lean(u64 seed, Vec3fx at, Vec3fx lean)
{
    for (i32 k = 1; k <= 4; ++k)
        if (plots_solid(seed, v3fx(at.x + lean.x * k / 4, at.y + lean.y * k / 4, at.z + lean.z * k / 4))) return k - 1;
    return 4;
}

bool plots_box_solid(u64 seed, fx x, fx z, fx half, fx y0, fx y1)
{
    if (y1 <= y0) return false;
    const i32 x0 = (x - half) >> (FX_SHIFT - 2), x1 = (x + half - 1) >> (FX_SHIFT - 2);
    const i32 z0 = (z - half) >> (FX_SHIFT - 2), z1 = (z + half - 1) >> (FX_SHIFT - 2);
    const i32 low = y0 >> (FX_SHIFT - 2), high = (y1 - 1) >> (FX_SHIFT - 2);
    const Plots *p = plots_at(seed, x, z);
    for (u32 i = 0; i < p->count; ++i) {
        const Building *b = &p->building[i];
        if (x1 < b->x || z1 < b->z || x0 >= b->x + building_size_x(b) || z0 >= b->z + building_size_z(b)) continue;
        for (i32 bz = z0; bz <= z1; ++bz)
            for (i32 bx = x0; bx <= x1; ++bx) {
                Column c;
                if (!column_at(b, bx, bz, &c)) continue;
                for (i32 y = low; y <= high; ++y) if (solid_in(&c, y)) return true;
            }
    }
    return false;
}

BridgePart plots_deck(u64 seed, fx x, fx z, fx *top)
{
    const Plots *p = plots_at(seed, x, z);
    for (u32 i = 0; i < p->count; ++i) {
        const Building *b = &p->building[i];
        fx aside;
        if (!building_is_bridge(b->kind)) continue;
        const fx along = along_bridge(b, x, z, &aside);
        if (along < 0 || along >= b->depth * WORLD_BLOCK || aside > b->width * WORLD_BLOCK / 2) continue;
        *top = (b->y + bridge_deck(b, along / WORLD_BLOCK)) * WORLD_BLOCK;
        return aside <= FX_RATIO(5, 4) ? BRIDGE_MIDDLE : BRIDGE_SIDE;
    }
    return BRIDGE_OFF;
}

static bool stands_on_deck(const Building *b, Vec3fx p)
{
    fx aside;
    const fx along = along_bridge(b, p.x, p.z, &aside);
    if (along < 0 || along >= b->depth * WORLD_BLOCK || aside > b->width * WORLD_BLOCK / 2) return false;
    return p.y >= (b->y + bridge_deck(b, along / WORLD_BLOCK) - 3) * WORLD_BLOCK;
}

Vec3fx plots_way(u64 seed, Vec3fx from, Vec3fx to)
{
    const Plots *p = plots_at(seed, to.x, to.z);
    for (u32 i = 0; i < p->count; ++i) {
        const Building *b = &p->building[i];
        if (!building_is_bridge(b->kind) || stands_on_deck(b, from) == stands_on_deck(b, to)) continue;
        const fx length = b->depth * WORLD_BLOCK, middle = b->width * WORLD_BLOCK / 2, before = FX_RATIO(3, 2);
        Vec3fx best = to;
        fx least = 0;
        for (int end = 0; end < 2; ++end) {
            const fx along = end ? length + before : -before, x = b->x * WORLD_BLOCK, z = b->z * WORLD_BLOCK;
            const Vec3fx foot = b->turn & 1 ? v3fx(x + along, to.y, z + middle) : v3fx(x + middle, to.y, z + along);
            const fx way = v3fx_length_xz(v3fx_sub(foot, from)) + v3fx_length_xz(v3fx_sub(to, foot));
            if (end == 0 || way < least) { least = way; best = foot; }
        }
        /* before it already, or on the ramp: straight on */
        fx aside;
        const fx along = along_bridge(b, from.x, from.z, &aside), out = PG_MAX(-along, along - length);
        return out >= 0 && out <= before + FX_ONE && aside < FX_RATIO(5, 4) ? to : best;
    }
    return to;
}

fx plots_ground(u64 seed, fx x, fx z, fx room)
{
    fx at = world_block_top(seed, x, z);
    for (;;) {
        const fx ceiling = plots_ceiling(seed, x, at, z);
        if (ceiling - at >= room) return at;
        at = ceiling + WORLD_BLOCK;   /* on top of that block, if it ends there */
        while (plots_solid(seed, v3fx(x, at, z))) at += WORLD_BLOCK;
    }
}
