#include "village_plan.h"
#include "plots.h"
#include "world.h"

#include <stdlib.h>
#include <string.h>

#define BODY_RADIUS  FX_RATIO(32, 100)
#define FAR_AWAY     0xFFFFu
#define NO_WAY       8u                        /* also the way of the goal itself */
#define MAX_WAYS     112u                      /* places in the open */
#define PLANS_KEPT   8                         /* per thread: the settlements round a whole party */

static const i8 STEP_X[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
static const i8 STEP_Z[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };

/* The plan and everything behind it. The map to a place is drawn when somebody
 * first wants to go there. */
struct PlanCache {
    VillagePlan plan;                          /* first: the callers' plan is this address */
    u64         seed;
    u32         last_used;
    i32         tiles;                         /* side * side */
    u8         *open;
    u8         *way[MAX_WAYS];                 /* two steps a byte: 0..7, or NO_WAY; NULL: not drawn yet */
    u8          way_of[VILLAGE_MAX_PLACES];    /* of a place in the open */
    u32         way_count;
    u16        *dist;                          /* scratch of flood() */
    u32        *queue;
    struct House {                             /* only while the plan is made */
        Building     is;
        BlockGrid    grid;
        u32          spots;
        BuildingSpot spot[BUILDING_MAX_SPOTS];
    } *house;
    u32         houses;
};

static PG_TLS PlanCache *kept[PLANS_KEPT];
static PG_TLS u32 uses;

static PlanCache *behind(const VillagePlan *plan) { return (PlanCache *)(uintptr_t)plan; }

static void *grab(size_t size)
{
    void *m = calloc(1, size);
    if (!m) abort();
    return m;
}

/* ------------------------------------------------------------------ tiles */

static int tile_of(const VillagePlan *p, fx x, fx z)
{
    i32 i = (x - p->x0) >> (FX_SHIFT - 1), j = (z - p->z0) >> (FX_SHIFT - 1);
    if (i < 0 || j < 0 || i >= p->side || j >= p->side) return -1;
    return j * p->side + i;
}

static fx tile_x(const VillagePlan *p, int tile) { return p->x0 + (tile % p->side) * VILLAGE_TILE + VILLAGE_TILE / 2; }
static fx tile_z(const VillagePlan *p, int tile) { return p->z0 + (tile / p->side) * VILLAGE_TILE + VILLAGE_TILE / 2; }

/* The tile one step on, or -1 at the edge and where it is closed. A diagonal
 * step needs both tiles beside it open, or it would cut a corner. */
static int step_from(const PlanCache *c, int tile, u32 dir)
{
    const i32 side = c->plan.side;
    i32 i = tile % side, j = tile / side;
    i32 ni = i + STEP_X[dir], nj = j + STEP_Z[dir];
    if (ni < 0 || nj < 0 || ni >= side || nj >= side) return -1;
    int next = nj * side + ni;
    if (!c->open[next]) return -1;
    if ((dir & 1u) && (!c->open[j * side + ni] || !c->open[nj * side + i])) return -1;
    return next;
}

/* Walls, rooms and crops are not for the map: buildings have routes. */
static void close_building(PlanCache *c, const struct House *h)
{
    const Building *b = &h->is;
    const VillagePlan *p = &c->plan;
    enum { HEAD = 7 };   /* blocks, as in building_path: the portcullis hangs just above */
    const BlockGrid g = h->grid;
    if (!g.cell) return;
    /* the air of a room is closed too, but people walk through a gate */
    const u8 free_to = b->kind == BUILD_TOWN_GATE ? BLOCK_AIR : BLOCK_NONE;
    for (i32 z = 0; z < g.d; ++z)
        for (i32 x = 0; x < g.w; ++x) {
            bool built = false;
            for (i32 y = 0; y < HEAD && !built; ++y) built = block_grid_at(&g, x, b->y - g.y + y, z) > free_to;
            if (!built) continue;
            fx cx = (g.x + x) * WORLD_BLOCK + WORLD_BLOCK / 2, cz = (g.z + z) * WORLD_BLOCK + WORLD_BLOCK / 2;
            for (int k = 0; k < 4; ++k) {   /* the tiles a body's width around it */
                int t = tile_of(p, cx + (k & 1 ? BODY_RADIUS : -BODY_RADIUS), cz + (k & 2 ? BODY_RADIUS : -BODY_RADIUS));
                if (t >= 0) c->open[t] = 0;
            }
        }
}

static void mark_open_tiles(PlanCache *c)
{
    const VillagePlan *p = &c->plan;
    const u64 seed = c->seed;
    const i32 side = p->side;
    fx *ground = grab((size_t)c->tiles * sizeof *ground);
    fx reach = p->site.radius + FX_INT(2);
    for (int t = 0; t < c->tiles; ++t) {
        fx x = tile_x(p, t), z = tile_z(p, t);
        ground[t] = 0;
        c->open[t] = 0;
        if (v3fx_length_xz(v3fx(x - p->site.x, 0, z - p->site.z)) > reach) continue;
        ground[t] = world_block_top(seed, x, z);
        const BridgePart part = plots_deck(seed, x, z, &ground[t]);
        c->open[t] = part != BRIDGE_SIDE && ground[t] > WORLD_WATER_LEVEL && !world_circle_blocked_felled(seed, v3fx(x, ground[t], z), BODY_RADIUS, NULL, false);
    }
    for (u32 i = 0; i < c->houses; ++i) close_building(c, &c->house[i]);
    /* nobody climbs: beside a drop of more than three blocks the lower tile closes */
    for (int t = 0; t < c->tiles; ++t) {
        if (!c->open[t]) continue;
        i32 i = t % side, j = t / side;
        fx right = i + 1 < side && c->open[t + 1] ? ground[t + 1] : ground[t];
        fx below = j + 1 < side && c->open[t + side] ? ground[t + side] : ground[t];
        if (fx_abs(right - ground[t]) > 3 * WORLD_BLOCK || fx_abs(below - ground[t]) > 3 * WORLD_BLOCK) c->open[t] = 0;
    }
    free(ground);
}

/* Breadth first from a place outwards. Steps along the axes come before the
 * diagonals of the same ring, which keeps ways straight. */
static void flood(PlanCache *c, int goal, u8 *way)
{
    for (int t = 0; t < c->tiles; ++t) c->dist[t] = FAR_AWAY;
    memset(way, NO_WAY << 4 | NO_WAY, (size_t)c->tiles / 2 + 1);
    u32 head = 0, tail = 0;
    c->dist[goal] = 0;
    c->queue[tail++] = (u32)goal;
    while (head < tail) {
        int t = (int)c->queue[head++];
        for (u32 k = 0; k < 8; ++k) {
            u32 dir = k < 4 ? k * 2 : (k - 4) * 2 + 1;
            int next = step_from(c, t, dir);
            if (next < 0 || c->dist[next] != FAR_AWAY) continue;
            c->dist[next] = (u16)(c->dist[t] + 1);
            u32 back = (dir + 4) & 7u, shift = (next & 1) * 4;
            way[next / 2] = (u8)((way[next / 2] & ~(15u << shift)) | (back << shift));
            c->queue[tail++] = (u32)next;
        }
    }
}

static const u8 *way_to(PlanCache *c, u32 place)
{
    u8 **way = &c->way[c->way_of[place]];
    if (!*way) {
        *way = grab((size_t)c->tiles / 2 + 1);
        flood(c, tile_of(&c->plan, c->plan.place[place].x, c->plan.place[place].z), *way);
    }
    return *way;
}

/* The open tile nearest to a spot, at most `rings` tiles away. */
static int open_tile_near(const PlanCache *c, fx x, fx z, i32 rings)
{
    const VillagePlan *p = &c->plan;
    const i32 side = p->side;
    int t = tile_of(p, x, z);
    if (t < 0) return -1;
    if (c->open[t]) return t;
    i32 ci = t % side, cj = t / side;
    int best = -1;
    i32 best_d = 0;
    for (i32 j = PG_MAX(cj - rings, 0); j <= PG_MIN(cj + rings, side - 1); ++j)
        for (i32 i = PG_MAX(ci - rings, 0); i <= PG_MIN(ci + rings, side - 1); ++i) {
            i32 d = (i - ci) * (i - ci) + (j - cj) * (j - cj);
            if (c->open[j * side + i] && (best < 0 || d < best_d)) { best = j * side + i; best_d = d; }
        }
    return best;
}

/* ----------------------------------------------------------------- places */

static Angle towards(fx from_x, fx from_z, fx to_x, fx to_z) { return angle_from_xz(to_x - from_x, to_z - from_z); }

/* Adds a place at the open ground nearest to (x, z) if one can walk there
 * from the middle of the village. Returns its number or -1. */
static int add_place(PlanCache *c, PlaceKind kind, fx x, fx z, Angle yaw)
{
    VillagePlan *p = &c->plan;
    if (p->place_count >= VILLAGE_MAX_PLACES || c->way_count >= MAX_WAYS) return -1;
    int t = open_tile_near(c, x, z, 5);
    if (t < 0 || c->dist[t] == FAR_AWAY) return -1;
    u32 n = p->place_count++;
    c->way_of[n] = (u8)c->way_count++;
    p->place[n] = (VillagePlace){ .kind = (u8)kind, .door = (u8)n, .yaw = yaw, .x = tile_x(p, t), .z = tile_z(p, t) };
    return (int)n;
}

static bool add_route_point(VillagePlan *p, Vec3fx at)
{
    if (p->route_points >= VILLAGE_MAX_ROUTE) return false;
    p->route[p->route_points++] = at;
    return true;
}

/* The corners of a way through a building, with more points between them
 * wherever the floor rises or falls: on stairs a straight line from corner to
 * corner would run through the air. */
static bool add_route(PlanCache *c, Vec3fx door, const Vec3fx *corner, u32 count)
{
    Vec3fx at = door;
    if (!add_route_point(&c->plan, at)) return false;
    for (u32 i = 0; i < count; ++i) {
        Vec3fx d = v3fx_sub(corner[i], at), from = at, flat = at;
        i32 steps = fx_to_int(v3fx_length_xz(d) * 4) + 1;
        for (i32 k = 1; k <= steps; ++k) {
            Vec3fx to = v3fx(from.x + (fx)((i64)d.x * k / steps), 0, from.z + (fx)((i64)d.z * k / steps));
            to.y = plots_floor(c->seed, to.x, flat.y + 2 * WORLD_BLOCK, to.z);
            if (k == steps) to.y = corner[i].y;
            if (to.y != at.y && (flat.x != at.x || flat.z != at.z) && !add_route_point(&c->plan, flat)) return false;
            if ((to.y != at.y || k == steps) && !add_route_point(&c->plan, to)) return false;
            if (to.y != at.y || k == steps) at = to;
            flat = to;
        }
    }
    return true;
}

static void add_inner_places(PlanCache *c, const struct House *h, int door)
{
    static const u8 KIND[SPOT_KIND_COUNT] = {
        [SPOT_BED] = PLACE_BED, [SPOT_TABLE] = PLACE_TABLE, [SPOT_COUNTER] = PLACE_COUNTER, [SPOT_LECTERN] = PLACE_LECTERN,
        [SPOT_HEARTH] = PLACE_HEARTH, [SPOT_ANVIL] = PLACE_ANVIL, [SPOT_ALTAR] = PLACE_ALTAR, [SPOT_FIELD] = PLACE_FIELD,
    };
    enum { MAX_CORNERS = 48 };
    VillagePlan *p = &c->plan;
    const BuildingSpot *spot = h->spot;
    const u32 spots = h->spots;
    Vec3fx corner[MAX_CORNERS];
    if (spots < 2) return;
    int hearth = -1;
    bool counter = false;
    Vec3fx step = v3fx(spot[0].x, spot[0].y, spot[0].z);
    for (u32 i = 1; i < spots && p->place_count < VILLAGE_MAX_PLACES; ++i) {
        Vec3fx at = v3fx(spot[i].x, spot[i].y, spot[i].z);
        u8 kind = KIND[spot[i].kind];
        if (kind == PLACE_HOME) continue;   /* a throne, a guard's post */
        if (kind == PLACE_COUNTER && h->is.kind == BUILD_LIBRARY) kind = PLACE_LECTERN;
        u32 first = p->route_points, corners = building_path(&h->grid, step, at, corner, MAX_CORNERS);
        if (corners == 0 || !add_route(c, step, corner, corners)) { p->route_points = first; continue; }
        if (kind == PLACE_HEARTH) hearth = (int)p->place_count;
        counter |= kind == PLACE_COUNTER;
        p->place[p->place_count++] = (VillagePlace){ .kind = kind, .door = (u8)door, .yaw = spot[i].yaw, .x = at.x, .y = at.y, .z = at.z,
                                                     .route = (u16)first, .route_count = (u16)(p->route_points - first) };
    }
    if (h->is.kind == BUILD_TAVERN && !counter && hearth >= 0) p->place[hearth].kind = PLACE_COUNTER;   /* the innkeeper cooks */
}

/* Homes come first, so that place[n] is the doorstep of home n. */
static void add_buildings(PlanCache *c)
{
    VillagePlan *p = &c->plan;
    i16 door[SITE_MAX_BUILDINGS];
    const u32 count = c->houses;
    for (int homes = 1; homes >= 0; --homes) {
        for (u32 i = 0; i < count; ++i) {
            const Building *b = &c->house[i].is;
            const BuildingSpot *spot = c->house[i].spot;
            if (homes) door[i] = -1;
            if (b->decay > 0) continue;
            if (b->kind == BUILD_WELL) {   /* two at a time, before it and behind */
                fx x = (b->x * 2 + building_size_x(b)) * WORLD_BLOCK / 2, z = (b->z * 2 + building_size_z(b)) * WORLD_BLOCK / 2;
                fx off = b->depth * WORLD_BLOCK / 2 + FX_HALF;
                for (int side = -1; side <= 1 && !homes; side += 2) add_place(c, PLACE_WELL, x, z + side * off, side < 0 ? 0 : ANGLE_FULL_TURN / 2);
                continue;
            }
            const u32 spots = c->house[i].spots;
            bool beds = false;
            for (u32 k = 1; k < spots; ++k) beds |= spot[k].kind == SPOT_BED;
            if (beds != (homes == 1)) continue;
            /* one looks away from the house on its doorstep, whatever the spot says */
            door[i] = spots < 2 ? -1 : (i16)add_place(c, beds ? PLACE_HOME : PLACE_DOOR, spot[0].x, spot[0].z, (Angle)(b->turn * ANGLE_QUARTER));
        }
        if (homes) p->house_count = p->place_count;
    }
    /* trades first: should a town run out of places, a cottage stands empty */
    for (int trades = 1; trades >= 0; --trades)
        for (u32 i = 0; i < count; ++i) {
            const u8 kind = c->house[i].is.kind;
            bool dwelling = kind == BUILD_COTTAGE || kind == BUILD_FARMHOUSE || kind == BUILD_TOWNHOUSE;
            if (door[i] >= 0 && dwelling != (trades == 1)) add_inner_places(c, &c->house[i], door[i]);
        }
}

static void add_yards(PlanCache *c)
{
    const SiteLayout *layout = world_site_layout(c->seed, &c->plan.site);
    for (u32 i = 0; i < layout->piece_count; ++i) {
        const SitePiece *s = &layout->pieces[i];
        if (s->variant == SM_STALL) {
            fx x = s->x - fx_mul(FX_RATIO(14, 10), fx_sin(s->yaw)), z = s->z - fx_mul(FX_RATIO(14, 10), fx_cos(s->yaw));
            add_place(c, PLACE_STALL, x, z, s->yaw);
        }
        if (s->variant != SM_BARRELS && s->variant != SM_CRATES && s->variant != SM_CART) continue;
        fx x = s->x + fx_mul(s->half_length + FX_RATIO(7, 10), fx_sin(s->yaw)), z = s->z + fx_mul(s->half_length + FX_RATIO(7, 10), fx_cos(s->yaw));
        add_place(c, PLACE_YARD, x, z, towards(x, z, s->x, s->z));
    }
}

/* Places that need no building: meeting spots, the roads out, the woods. */
static void add_open_places(PlanCache *c)
{
    const u64 seed = c->seed;
    const Site *site = &c->plan.site;
    for (u32 i = 0; i < (site->kind == SITE_TOWN ? 14u : 6u); ++i) {   /* in a town a wider ring round the first */
        Angle a = (Angle)(site->yaw + (i < 6 ? i * (ANGLE_FULL_TURN / 6) : i * (ANGLE_FULL_TURN / 8)));
        fx d = i < 6 ? FX_RATIO(45, 10) : FX_RATIO(95, 10);
        fx x = site->x + fx_mul(d, fx_sin(a)), z = site->z + fx_mul(d, fx_cos(a));
        add_place(c, PLACE_GREEN, x, z, towards(x, z, site->x, site->z));
    }
    const bool town = site->kind == SITE_TOWN;
    const fx rim = site->radius - FX_INT(3), wall = FX_INT(37);   /* the watch of a town stands within its walls */
    const u32 roads = town ? 4 : 2, woods = town ? 5 : 3;
    u32 gates = 0, edges = 0;
    for (u32 i = 0; i < 48 && (gates < roads || edges < woods); ++i) {
        Angle a = (Angle)(site->yaw + (i * 17u % 48u) * (ANGLE_FULL_TURN / 48));   /* all round, not one after the other */
        fx x = site->x + fx_mul(rim, fx_sin(a)), z = site->z + fx_mul(rim, fx_cos(a));
        bool road = world_road_distance(seed, x, z) < ROAD_HALF_WIDTH + FX_INT(1);
        if (road && gates < roads) gates += add_place(c, PLACE_GATE, town ? site->x + fx_mul(wall, fx_sin(a)) : x, town ? site->z + fx_mul(wall, fx_cos(a)) : z, a) >= 0;
        if (!road && edges < woods) edges += add_place(c, PLACE_EDGE, x, z, a) >= 0;
    }
}

static void cut_houses(PlanCache *c)
{
    Building all[SITE_MAX_BUILDINGS];
    c->houses = world_site_buildings(c->seed, &c->plan.site, all, SITE_MAX_BUILDINGS);
    c->house = grab((size_t)SITE_MAX_BUILDINGS * sizeof *c->house);
    for (u32 i = 0; i < c->houses; ++i) {
        struct House *h = &c->house[i];
        h->is = all[i];
        if (!building_cut_with_spots(&h->is, &h->grid, h->spot, BUILDING_MAX_SPOTS, &h->spots)) h->spots = 0;
    }
}

PlanCache *village_plan_make(u64 seed, const Site *site)
{
    PlanCache *c = grab(sizeof *c);
    VillagePlan *p = &c->plan;
    c->seed = seed;
    p->site = *site;
    p->side = 2 * (fx_to_int(site->radius) + 2) * (FX_ONE / VILLAGE_TILE);
    p->x0 = site->x - p->side / 2 * VILLAGE_TILE;
    p->z0 = site->z - p->side / 2 * VILLAGE_TILE;
    c->tiles = p->side * p->side;
    c->open = grab((size_t)c->tiles);
    c->dist = grab((size_t)c->tiles * sizeof *c->dist);
    c->queue = grab((size_t)c->tiles * sizeof *c->queue);
    cut_houses(c);
    mark_open_tiles(c);

    /* what can be reached from the crossroads */
    int middle = open_tile_near(c, site->x, site->z, 8);
    if (middle >= 0) {
        u8 *way = grab((size_t)c->tiles / 2 + 1);
        flood(c, middle, way);
        free(way);
        add_buildings(c);
        add_open_places(c);
        add_yards(c);
    }
    for (u32 i = 0; i < c->houses; ++i) block_grid_free(&c->house[i].grid);
    free(c->house);
    c->house = NULL;
    return c;
}

static void drop(PlanCache *c)
{
    if (!c) return;
    for (u32 i = 0; i < MAX_WAYS; ++i) free(c->way[i]);
    free(c->open);
    free(c->dist);
    free(c->queue);
    free(c);
}

static PlanCache *find(u64 seed, const Site *site)
{
    for (u32 i = 0; i < PLANS_KEPT; ++i) {
        PlanCache *c = kept[i];
        if (c && c->seed == seed && c->plan.site.cell_x == site->cell_x && c->plan.site.cell_z == site->cell_z) return c;
    }
    return NULL;
}

bool village_plan_known(u64 seed, const Site *site) { return find(seed, site) != NULL; }

/* In place of the one nobody has asked for the longest. */
void village_plan_adopt(PlanCache *made)
{
    if (find(made->seed, &made->plan.site)) { drop(made); return; }
    u32 oldest = 0;
    for (u32 i = 0; i < PLANS_KEPT && kept[oldest]; ++i)
        if (!kept[i] || uses - kept[i]->last_used > uses - kept[oldest]->last_used) oldest = i;
    drop(kept[oldest]);
    kept[oldest] = made;
    made->last_used = ++uses;
}

const VillagePlan *village_plan(u64 seed, const Site *site)
{
    PlanCache *c = find(seed, site);
    if (!c) village_plan_adopt(c = village_plan_make(seed, site));
    c->last_used = ++uses;
    return &c->plan;
}

/* ---------------------------------------------------------------- walking */

bool village_open(const VillagePlan *p, fx x, fx z)
{
    int t = tile_of(p, x, z);
    return t >= 0 && behind(p)->open[t];
}

/* A straight walk stays on open tiles. Two lines are followed, a hand's width
 * to the left and right, so that no corner of a closed tile slips between two
 * samples and catches the walker. */
#define LINE_MARGIN FX_RATIO(7, 100)

bool village_clear(const VillagePlan *p, fx ax, fx az, fx bx, fx bz)
{
    Vec3fx d = v3fx(bx - ax, 0, bz - az), dir = v3fx_normalize_xz(d);
    fx side_x = fx_mul(dir.z, LINE_MARGIN), side_z = -fx_mul(dir.x, LINE_MARGIN);
    i32 n = fx_to_int(8 * v3fx_length_xz(d)) + 1;
    for (i32 i = 0; i <= n; ++i) {
        fx x = ax + (fx)((i64)d.x * i / n), z = az + (fx)((i64)d.z * i / n);
        if (!village_open(p, x + side_x, z + side_z) || !village_open(p, x - side_x, z - side_z)) return false;
    }
    return true;
}

#define LOOK_AHEAD 12   /* tiles */

void village_way(const VillagePlan *p, u32 place, fx x, fx z, fx *out_x, fx *out_z)
{
    const VillagePlace *goal = &p->place[place];
    *out_x = goal->x;
    *out_z = goal->z;
    PlanCache *c = behind(p);
    int t = open_tile_near(c, x, z, 4);
    if (t < 0) return;
    const u8 *way = way_to(c, place);
    fx best_x = tile_x(p, t), best_z = tile_z(p, t);
    bool inside = village_open(p, x, z);
    for (u32 i = 0; i < LOOK_AHEAD; ++i) {
        u32 dir = (way[t / 2] >> ((t & 1) * 4)) & 15u;
        if (dir == NO_WAY) break;
        t = step_from(c, t, dir);
        if (inside && !village_clear(p, x, z, tile_x(p, t), tile_z(p, t))) break;
        best_x = tile_x(p, t);
        best_z = tile_z(p, t);
        if (!inside) break;
    }
    *out_x = best_x;
    *out_z = best_z;
}

u32 village_places_of(const VillagePlan *p, PlaceKind kind)
{
    u32 n = 0;
    for (u32 i = 0; i < p->place_count; ++i) n += p->place[i].kind == kind;
    return n;
}

int village_place_of(const VillagePlan *p, PlaceKind kind, u32 n)
{
    for (u32 i = 0; i < p->place_count; ++i)
        if (p->place[i].kind == kind && n-- == 0) return (int)i;
    return -1;
}

int village_join(const VillagePlan *p, u32 place, Vec3fx at)
{
    const VillagePlace *goal = &p->place[place];
    for (u32 i = goal->route_count; i-- > 1;) {   /* the later the better */
        Vec3fx a = p->route[goal->route + i - 1], b = p->route[goal->route + i];
        if (fx_abs(b.y - at.y) > WORLD_BLOCK || fx_abs(a.y - at.y) > WORLD_BLOCK) continue;
        Vec3fx d = v3fx(b.x - a.x, 0, b.z - a.z);
        fx len = v3fx_length_xz(d);
        if (len <= 0) continue;
        fx along = PG_CLAMP(fx_div(fx_mul(at.x - a.x, d.x) + fx_mul(at.z - a.z, d.z), len), 0, len);
        fx dx = a.x + fx_mul(fx_div(d.x, len), along) - at.x, dz = a.z + fx_mul(fx_div(d.z, len), along) - at.z;
        if (v3fx_length_xz(v3fx(dx, 0, dz)) < FX_RATIO(3, 10)) return (int)i;
    }
    return -1;
}

/* ------------------------------------------------------------ the nearest */

/* The sim asks for the cells round every mage twice a second. */
bool village_in_cell(u64 seed, i32 cx, i32 cz, Site *out)
{
    enum { SIDE = 16 };
    typedef struct { u64 seed; i32 cx, cz; bool known, lived_in; Site site; } Entry;
    static PG_TLS Entry cache[SIDE][SIDE];
    Entry *e = &cache[cz & (SIDE - 1)][cx & (SIDE - 1)];
    if (!e->known || e->seed != seed || e->cx != cx || e->cz != cz) {
        *e = (Entry){ .seed = seed, .cx = cx, .cz = cz, .known = true, .site = world_site(seed, cx, cz) };
        e->lived_in = site_is_settlement(&e->site) && !world_settlement_deserted(&e->site);
    }
    if (e->lived_in) *out = e->site;
    return e->lived_in;
}

#define SEARCH_CELLS 6   /* about 800 m */

bool village_nearest_to_start(u64 seed, Site *out)
{
    bool found = false;
    fx best = 0;
    for (i32 j = -SEARCH_CELLS; j <= SEARCH_CELLS; ++j)
        for (i32 i = -SEARCH_CELLS; i <= SEARCH_CELLS; ++i) {
            Site s;
            if (!village_in_cell(seed, i, j, &s)) continue;
            fx d = v3fx_length_xz(v3fx(s.x, 0, s.z));
            if (!found || d < best) { *out = s; best = d; found = true; }
        }
    return found;
}
