#include "building_cut.h"
#include "world.h"
#include "world_noise.h"

#include <stdlib.h>
#include <string.h>

/* ----------------------------------------------------------------- frames */

Cut cut_part(const Cut *c, i32 x, i32 y, i32 z, i32 w, i32 d, int turn)
{
    /* where local (0, 0) and the two axes of the turned frame lie in c */
    i32 ox = x, oz = z, ax = 1, az = 0, bx = 0, bz = 1;
    switch (turn & 3) {
    case 1: oz = z + w - 1; ax = 0; az = -1; bx = 1; bz = 0; break;
    case 2: ox = x + w - 1; oz = z + d - 1; ax = -1; bz = -1; break;
    case 3: ox = x + d - 1; ax = 0; az = 1; bx = -1; bz = 0; break;
    default: break;
    }
    return (Cut){
        .shop = c->shop,
        .gx = c->gx + ox * c->xx + oz * c->zx, .gy = c->gy + y, .gz = c->gz + ox * c->xz + oz * c->zz,
        .xx = ax * c->xx + az * c->zx, .xz = ax * c->xz + az * c->zz,
        .zx = bx * c->xx + bz * c->zx, .zz = bx * c->xz + bz * c->zz,
        .w = w, .d = d,
    };
}

Cut cut_side(const Cut *c, int side)
{
    return side & 1 ? cut_part(c, 0, 0, 0, c->d, c->w, side) : cut_part(c, 0, 0, 0, c->w, c->d, side);
}

static u8 *cell_at(const Cut *c, i32 x, i32 y, i32 z)
{
    const BlockGrid *g = c->shop->grid;
    i32 gx = c->gx + x * c->xx + z * c->zx, gy = c->gy + y, gz = c->gz + x * c->xz + z * c->zz;
    if (gx < 0 || gy < 0 || gz < 0 || gx >= g->w || gy >= g->h || gz >= g->d) return NULL;
    return &g->cell[(gy * g->d + gz) * g->w + gx];
}

void put(const Cut *c, i32 x, i32 y, i32 z, u8 block)
{
    u8 *cell = cell_at(c, x, y, z);
    if (cell) *cell = block;
}

u8 look(const Cut *c, i32 x, i32 y, i32 z)
{
    const u8 *cell = cell_at(c, x, y, z);
    return cell ? *cell : BLOCK_NONE;
}

void box(const Cut *c, i32 x0, i32 y0, i32 z0, i32 x1, i32 y1, i32 z1, u8 block)
{
    for (i32 y = y0; y < y1; ++y)
        for (i32 z = z0; z < z1; ++z)
            for (i32 x = x0; x < x1; ++x) put(c, x, y, z, block);
}

void walls(const Cut *c, i32 x0, i32 y0, i32 z0, i32 x1, i32 y1, i32 z1, i32 thick, u8 block)
{
    box(c, x0, y0, z0, x1, y1, z0 + thick, block);
    box(c, x0, y0, z1 - thick, x1, y1, z1, block);
    box(c, x0, y0, z0, x0 + thick, y1, z1, block);
    box(c, x1 - thick, y0, z0, x1, y1, z1, block);
}

void spot(const Cut *c, SpotKind kind, i32 x, i32 y, i32 z, int facing)
{
    Workshop *s = c->shop;
    if (s->spot_count >= s->spot_max) return;
    const BlockGrid *g = s->grid;
    i32 gx = g->x + c->gx + x * c->xx + z * c->zx, gz = g->z + c->gz + x * c->xz + z * c->zz;
    i32 sign = facing & 2 ? -1 : 1;
    i32 dx = sign * (facing & 1 ? c->xx : c->zx), dz = sign * (facing & 1 ? c->xz : c->zz);
    s->spots[s->spot_count++] = (BuildingSpot){ (u8)kind, angle_from_xz(FX_INT(dx), FX_INT(dz)),
        gx * WORLD_BLOCK + WORLD_BLOCK / 2, (g->y + c->gy + y) * WORLD_BLOCK, gz * WORLD_BLOCK + WORLD_BLOCK / 2 };
}

/* ----------------------------------------------------------------- weather */

static fx noise_at(u32 seed, i32 a, i32 b, int bits) { return value_noise(seed, FX_INT(a), FX_INT(b), bits); }

static bool open_at(const BlockGrid *g, i32 x, i32 y, i32 z) { return !block_is_solid(block_grid_at(g, x, y, z)); }

/* What rain, frost and poor repairs have made of one block. 'patch' is broad
 * and smooth, 'grain' differs from block to block; both 0 .. 255. */
static u8 weathered(u8 b, i32 y, i32 patch, i32 grain, bool top_open)
{
    const i32 low = PG_MAX(0, 40 - y * 5);   /* the damp comes from below */
    if (b >= BLOCK_THATCH && b <= BLOCK_TILE_WORN && patch < 40) return grain < 200 ? BLOCK_PLANK_DARK : BLOCK_TIMBER;   /* boards over a hole */
    switch (b) {
    case BLOCK_STONE: case BLOCK_STONE_PALE: case BLOCK_STONE_DARK:
        if (patch + grain / 3 + (top_open ? 40 : 0) + low > 232) return BLOCK_STONE_MOSSY;
        if (patch < 74 && grain < 150) return BLOCK_STONE_DARK;
        if (grain < 34) return b == BLOCK_STONE ? BLOCK_STONE_DARK : BLOCK_STONE;
        return b;
    case BLOCK_PLASTER: case BLOCK_PLASTER_OCHRE: case BLOCK_PLASTER_GREY:
        if (patch + low + grain / 6 > 206) return grain < 90 ? BLOCK_COBBLE : BLOCK_BRICK;       /* it has come off */
        if (patch + low + grain / 3 > 172 || grain < 14) return BLOCK_PLASTER_STAINED;
        return b;
    case BLOCK_THATCH: return patch + grain / 2 > 268 ? BLOCK_STONE_MOSSY : patch + grain / 3 > 150 ? BLOCK_THATCH_OLD : b;
    case BLOCK_SLATE:  return patch + grain / 2 > 262 ? BLOCK_STONE_MOSSY : grain < 60 || patch > 165 ? BLOCK_SLATE_WORN : b;
    case BLOCK_TILE:   return patch + grain / 2 > 262 ? BLOCK_STONE_MOSSY : grain < 70 || patch > 150 ? BLOCK_TILE_WORN : b;
    case BLOCK_PLANK:  return grain < 60 ? BLOCK_PLANK_DARK : b;
    case BLOCK_TIMBER_DARK: return grain < 26 ? BLOCK_TIMBER : b;
    default: return b;
    }
}

static void weather(const Building *b, BlockGrid *g)
{
    const u32 seed = b->seed ^ 0x3EA7u;
    for (i32 y = BUILD_CELLAR - 1; y < g->h; ++y)
        for (i32 z = 0; z < g->d; ++z)
            for (i32 x = 0; x < g->w; ++x) {
                u8 *cell = &g->cell[(y * g->d + z) * g->w + x];
                if (!block_is_solid(*cell)) continue;
                const int bare = open_at(g, x - 1, y, z) + open_at(g, x + 1, y, z) + open_at(g, x, y, z - 1) + open_at(g, x, y, z + 1);
                const bool top = open_at(g, x, y + 1, z);
                if (!bare && !top && !open_at(g, x, y - 1, z)) continue;   /* nobody sees it */
                const i32 up = y - BUILD_CELLAR;
                /* patches run over the wall and around its corners */
                i32 patch = fx_to_int((noise_at(seed, x + z, up, 4) * 2 + noise_at(seed + 1u, x - z, up, 3)) * 256 / 3);
                const u8 was = *cell;
                const bool stone = was >= BLOCK_STONE && was <= BLOCK_STONE_MOSSY;
                const int length = stone ? 1 : 0;   /* a stone is two blocks long */
                i32 grain = (i32)(lattice_hash(seed + (u32)y * 7919u, (x + (y & length)) >> length, (z + (y & length)) >> length) & 255u);
                *cell = weathered(was, up, patch, grain, top);
                /* corners and crests break off; steps, which are of dark stone, hold */
                if (up < 4 || !top || was == BLOCK_TIMBER_DARK || was == BLOCK_PLANK || was == BLOCK_COBBLE) continue;
                if (stone && was != BLOCK_STONE_DARK && bare >= 2 && grain < 30 + patch / 3) *cell = BLOCK_AIR;
            }

    /* ivy: strands up the outside, thick at the foot and thin above */
    for (i32 z = 1; z < g->d - 1; ++z)
        for (i32 x = 1; x < g->w - 1; ++x) {
            i32 vigour = fx_to_int((noise_at(seed + 5u, x, z, 5) - FX_RATIO(66, 100)) * 170) + fx_to_int(noise_at(seed + 6u, x, z, 1) * 14);
            for (i32 y = BUILD_CELLAR - 1; y < PG_MIN(g->h, BUILD_CELLAR + vigour); ++y) {
                u8 *cell = &g->cell[(y * g->d + z) * g->w + x];
                if (*cell != BLOCK_NONE || !open_at(g, x, y - 1, z)) continue;
                if ((lattice_hash(seed + (u32)y * 31u, x, z) & 255u) < 60u + 130u * (u32)(y - BUILD_CELLAR + 1) / (u32)PG_MAX(1, vigour)) continue;
                const u8 beside[4] = { block_grid_at(g, x - 1, y, z), block_grid_at(g, x + 1, y, z), block_grid_at(g, x, y, z - 1), block_grid_at(g, x, y, z + 1) };
                for (int k = 0; k < 4; ++k)
                    if (block_is_solid(beside[k]) && !(beside[k] >= BLOCK_GLASS && beside[k] <= BLOCK_LANTERN)) { *cell = BLOCK_IVY; break; }
            }
        }
}

/* ------------------------------------------------------------------- decay */

/* Walls crumble from the top, in bays; roofs and floors go first. */
static void crumble(const Building *b, BlockGrid *g)
{
    const u32 seed = b->seed ^ 0xDECA1u;
    for (i32 z = 0; z < g->d; ++z)
        for (i32 x = 0; x < g->w; ++x) {
            fx bay = value_noise(seed, FX_INT(x), FX_INT(z), 4), edge = value_noise(seed + 1u, FX_INT(x), FX_INT(z), 2);
            i32 rough = fx_to_int((bay * 3 + edge) * 64);                       /* 0 .. 255 */
            i32 left = b->height - b->height * (b->decay * rough / 128) / 256;    /* what still stands of this column */
            for (i32 y = 0; y < g->h; ++y) {
                u8 *cell = &g->cell[(y * g->d + z) * g->w + x];
                if (*cell <= BLOCK_AIR || y < BUILD_CELLAR) continue;
                u32 h = lattice_hash(seed + (u32)y * 7919u, x, z);
                bool stone = *cell >= BLOCK_STONE && *cell <= BLOCK_COBBLE;
                fx hole = value_noise(seed + 2u + (u32)(y >> 2), FX_INT(x), FX_INT(z), 3);
                if (y - BUILD_CELLAR >= left || (!stone && fx_to_int(hole * 256) < b->decay * 5 / 4 && y > BUILD_CELLAR + 3)) *cell = BLOCK_AIR;
                else if (stone && (i32)(h & 255u) < b->decay / 2) *cell = BLOCK_STONE_MOSSY;
            }
        }
}

/* Blocks that no longer hang together with the ground fall; some of them lie
 * at the foot of the wall. */
static void let_fall(BlockGrid *g, u32 seed)
{
    const i32 n = g->w * g->h * g->d, layer = g->w * g->d;
    u8 *held = calloc((size_t)n, 1);
    i32 *queue = malloc((size_t)n * sizeof *queue);
    if (!held || !queue) { free(held); free(queue); return; }
    i32 head = 0, tail = 0;
    for (i32 i = 0; i < layer * BUILD_CELLAR; ++i) if (g->cell[i] > BLOCK_AIR) { held[i] = 1; queue[tail++] = i; }
    while (head < tail) {
        i32 i = queue[head++], x = i % g->w, z = i / g->w % g->d, y = i / layer;
        const i32 to[6] = { x > 0 ? i - 1 : -1, x + 1 < g->w ? i + 1 : -1, z > 0 ? i - g->w : -1,
                            z + 1 < g->d ? i + g->w : -1, y > 0 ? i - layer : -1, y + 1 < g->h ? i + layer : -1 };
        for (int k = 0; k < 6; ++k)
            if (to[k] >= 0 && !held[to[k]] && g->cell[to[k]] > BLOCK_AIR) { held[to[k]] = 1; queue[tail++] = to[k]; }
    }
    for (i32 i = layer * BUILD_CELLAR; i < n; ++i) if (!held[i] && g->cell[i] > BLOCK_AIR) g->cell[i] = BLOCK_AIR;

    /* low heaps, never higher than a step beside the next */
    for (i32 z = 0; z < g->d; ++z)
        for (i32 x = 0; x < g->w; ++x) {
            i32 i = BUILD_CELLAR * layer + z * g->w + x;
            if (g->cell[i] != BLOCK_AIR || g->cell[i - layer] <= BLOCK_AIR) continue;
            fx heap = value_noise(seed + 9u, FX_INT(x), FX_INT(z), 3);
            if (heap > FX_RATIO(68, 100)) g->cell[i] = lattice_hash(seed, x, z) & 1u ? BLOCK_STONE_MOSSY : BLOCK_STONE_DARK;
        }
    free(held);
    free(queue);
}

/* ---------------------------------------------------------------- building */

typedef void (*Builder)(const Cut *c);

static const Builder BUILDERS[BUILD_KIND_COUNT] = {
    [BUILD_COTTAGE] = build_cottage, [BUILD_FARMHOUSE] = build_farmhouse, [BUILD_TOWNHOUSE] = build_townhouse,
    [BUILD_TAVERN] = build_tavern, [BUILD_SMITHY] = build_smithy, [BUILD_LIBRARY] = build_library,
    [BUILD_CHAPEL] = build_chapel, [BUILD_BARN] = build_barn, [BUILD_WELL] = build_well, [BUILD_FIELD] = build_field,
    [BUILD_TOWN_WALL] = build_town_wall, [BUILD_TOWN_GATE] = build_town_gate, [BUILD_TOWN_TOWER] = build_town_tower,
    [BUILD_CASTLE] = build_castle,
    [BUILD_BRIDGE_STONE] = build_bridge_stone, [BUILD_BRIDGE_COVERED] = build_bridge_covered, [BUILD_BRIDGE_TIMBER] = build_bridge_timber,
    [BUILD_BRIDGE_SLABS] = build_bridge_slabs, [BUILD_BRIDGE_LOGS] = build_bridge_logs,
};

void building_measure(Building *b, i32 along)
{
    Size s = building_is_bridge(b->kind) ? bridge_size((BuildingKind)b->kind, b->depth) : b->kind >= BUILD_TOWN_WALL ? castle_size((BuildingKind)b->kind, b->seed, along) : house_size((BuildingKind)b->kind, b->seed);
    b->width = (u16)s.w;
    b->height = (u16)(s.h + abs(b->climb));
    b->depth = (u16)s.d;
}

static bool cut_with_spots(const Building *b, BlockGrid *g, BuildingSpot *spots, u32 max, u32 *count)
{
    *g = (BlockGrid){ .x = b->x, .y = b->y - BUILD_CELLAR, .z = b->z,
                      .w = building_size_x(b), .h = b->height + BUILD_CELLAR, .d = building_size_z(b) };
    g->cell = calloc((size_t)g->w * (size_t)g->h * (size_t)g->d, 1);
    if (!g->cell) return false;

    Workshop shop = { .grid = g, .spots = spots, .spot_max = max, .lit = b->lit, .climb = b->climb, .of = b };
    rng_seed(&shop.rng, b->seed, 12);
    const Cut site = { .shop = &shop, .gy = BUILD_CELLAR, .xx = 1, .zz = 1, .w = g->w, .d = g->d };
    const Cut c = cut_part(&site, 0, 0, 0, b->width, b->depth, b->turn);
    BUILDERS[b->kind](&c);

    /* whatever stands on the floor reaches down into the slope */
    const i32 layer = g->w * g->d;
    for (i32 i = 0; i < layer; ++i) {
        if (g->cell[(BUILD_CELLAR - 1) * layer + i] <= BLOCK_AIR) continue;
        for (i32 y = 0; y < BUILD_CELLAR - 1; ++y)
            if (g->cell[y * layer + i] == BLOCK_NONE) g->cell[y * layer + i] = BLOCK_STONE_DARK;
    }
    weather(b, g);
    if (b->decay && !building_is_bridge(b->kind)) {   /* a bridge comes down in its own way */
        crumble(b, g);
        let_fall(g, b->seed);
    }
    if (count) *count = shop.spot_count;
    return true;
}

bool building_cut_with_spots(const Building *b, BlockGrid *grid, BuildingSpot *spots, u32 max, u32 *count) { return cut_with_spots(b, grid, spots, max, count); }
bool building_cut(const Building *b, BlockGrid *grid) { return cut_with_spots(b, grid, NULL, 0, NULL); }

void block_grid_free(BlockGrid *g)
{
    free(g->cell);
    *g = (BlockGrid){ 0 };
}

/* ------------------------------------------------------------------- walks */

/* Outside the walls the land lies one block below the floor. */
static bool is_floor(const BlockGrid *g, i32 x, i32 y, i32 z)
{
    return y < BUILD_CELLAR - 1 || block_is_solid(block_grid_at(g, x, y, z));
}

/* Room for somebody whose feet are in (x, y, z): head height, and a block to each side. */
static bool can_stand(const BlockGrid *g, i32 x, i32 y, i32 z)
{
    enum { HEAD = 7 };
    if (x < 0 || z < 0 || x >= g->w || z >= g->d || y < 1 || y >= g->h) return false;
    if (!is_floor(g, x, y - 1, z)) return false;
    for (i32 k = 0; k < 9; ++k)
        for (i32 h = k == 4 ? 0 : 1; h < HEAD; ++h)   /* beside the feet a step may begin */
            if (block_is_solid(block_grid_at(g, x + k % 3 - 1, y + h, z + k / 3 - 1))) return false;
    return true;
}

static i32 grid_index(const BlockGrid *g, Vec3fx p)
{
    i32 x = (p.x >> (FX_SHIFT - 2)) - g->x, y = (p.y >> (FX_SHIFT - 2)) - g->y, z = (p.z >> (FX_SHIFT - 2)) - g->z;
    if (x < 0 || y < 0 || z < 0 || x >= g->w || y >= g->h || z >= g->d) return -1;
    for (i32 k = 0; k < 3; ++k)   /* on the floor, or a step above or below it */
        for (i32 s = 0; s < 2; ++s) {
            i32 at = y + (s ? -k : k);
            if (can_stand(g, x, at, z)) return (at * g->d + z) * g->w + x;
        }
    return -1;
}

/* Where the feet are after one step from height y to (x, z); -1: no way. */
static i32 step_to(const BlockGrid *g, i32 x, i32 y, i32 z)
{
    for (i32 to = y + 1; to >= y - 1; --to) if (can_stand(g, x, to, z)) return to;
    return -1;
}

/* Can one walk straight from cell a to cell b? */
static bool walks_straight(const BlockGrid *g, i32 a, i32 b)
{
    const i32 layer = g->w * g->d;
    i32 x = a % g->w, z = a / g->w % g->d, y = a / layer;
    const i32 dx = b % g->w - x, dz = b / g->w % g->d - z, nx = abs(dx), nz = abs(dz);
    for (i32 ix = 0, iz = 0; ix < nx || iz < nz; ) {   /* side to side, never over a corner */
        if ((1 + 2 * ix) * nz < (1 + 2 * iz) * nx) { x += dx > 0 ? 1 : -1; ++ix; }
        else { z += dz > 0 ? 1 : -1; ++iz; }
        y = step_to(g, x, y, z);
        if (y < 0) return false;
    }
    return y == b / layer;
}

/* The cells one can walk to from 'start', breadth first: came[i] is the cell
 * before i on the way, -1 where nobody gets. Stops at 'goal' if there is one.
 * NULL: out of memory. Free it. */
static i32 *walk_everywhere(const BlockGrid *g, i32 start, i32 goal)
{
    const i32 n = g->w * g->h * g->d;
    i32 *came = malloc((size_t)n * sizeof *came), *queue = malloc((size_t)n * sizeof *queue);
    if (!came || !queue) { free(came); free(queue); return NULL; }
    for (i32 i = 0; i < n; ++i) came[i] = -1;
    i32 head = 0, tail = 0;
    came[start] = start;
    queue[tail++] = start;
    while (head < tail && (goal < 0 || came[goal] < 0)) {
        i32 i = queue[head++], x = i % g->w, z = i / g->w % g->d, y = i / (g->w * g->d);
        static const i32 DX[4] = { 1, 0, -1, 0 }, DZ[4] = { 0, 1, 0, -1 };
        for (int k = 0; k < 4; ++k) {
            const i32 y2 = step_to(g, x + DX[k], y, z + DZ[k]), next = (y2 * g->d + z + DZ[k]) * g->w + x + DX[k];
            if (y2 >= 0 && came[next] < 0) { came[next] = i; queue[tail++] = next; }
        }
    }
    free(queue);
    return came;
}

u32 building_spots(const Building *b, BuildingSpot *out, u32 max)
{
    BlockGrid g;
    BuildingSpot all[BUILDING_MAX_SPOTS];
    u32 count = 0, n = 0;
    if (!cut_with_spots(b, &g, all, BUILDING_MAX_SPOTS, &count)) return 0;
    /* decay may have taken a bed, or only the stairs to it */
    const i32 door = b->decay && count > 0 ? grid_index(&g, v3fx(all[0].x, all[0].y, all[0].z)) : -1;
    i32 *came = door >= 0 ? walk_everywhere(&g, door, -1) : NULL;
    for (u32 i = 0; i < count && n < max; ++i) {
        const i32 at = grid_index(&g, v3fx(all[i].x, all[i].y, all[i].z));
        if (i == 0 || (at >= 0 && (b->decay ? came && came[at] >= 0 : true))) out[n++] = all[i];
    }
    free(came);
    block_grid_free(&g);
    return n;
}

u32 building_path(const BlockGrid *g, Vec3fx from, Vec3fx to, Vec3fx *out, u32 max)
{
    /* walked back from the goal, so that following it runs forwards */
    const i32 start = grid_index(g, to), goal = grid_index(g, from);
    i32 *came = start >= 0 && goal >= 0 && max > 0 ? walk_everywhere(g, start, goal) : NULL;
    if (!came) return 0;
    u32 count = 0;
    if (came[goal] >= 0) {
        for (i32 from_here = goal, at = goal; at != start && count < max; at = came[at])   /* corners only */
            if (!walks_straight(g, from_here, came[at])) {
                const i32 x = at % g->w, z = at / g->w % g->d, y = at / (g->w * g->d);
                out[count++] = v3fx((g->x + x) * WORLD_BLOCK + WORLD_BLOCK / 2, (g->y + y) * WORLD_BLOCK, (g->z + z) * WORLD_BLOCK + WORLD_BLOCK / 2);
                from_here = at;
            }
        if (count < max) out[count++] = to;
        else count = 0;   /* too winding for the caller's room */
    }
    free(came);
    return count;
}
