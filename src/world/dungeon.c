#include "dungeon.h"
#include "world.h"
#include "world_noise.h"
#include "../core/rng.h"

#include <string.h>

#define N DUNGEON_TILES

static void carve(DungeonMap *m, i32 x0, i32 z0, i32 x1, i32 z1)
{
    for (i32 z = PG_MIN(z0, z1); z <= PG_MAX(z0, z1); ++z)
        for (i32 x = PG_MIN(x0, x1); x <= PG_MAX(x0, x1); ++x)
            if (x > 0 && z > 0 && x < N - 1 && z < N - 1 && m->tiles[z * N + x] == TILE_WALL) m->tiles[z * N + x] = TILE_FLOOR;
}

static i32 room_cx(const DungeonRoom *r) { return r->x + r->w / 2; }
static i32 room_cz(const DungeonRoom *r) { return r->z + r->h / 2; }

static bool rooms_overlap(const DungeonRoom *a, const DungeonRoom *b)
{
    const i32 gap = 2;   /* at least two tiles of rock between rooms */
    return a->x < b->x + b->w + gap && b->x < a->x + a->w + gap &&
           a->z < b->z + b->h + gap && b->z < a->z + a->h + gap;
}

/* An L-shaped corridor, two tiles wide, between two room centres. */
static void corridor(DungeonMap *m, Rng *rng, const DungeonRoom *a, const DungeonRoom *b)
{
    i32 ax = room_cx(a), az = room_cz(a), bx = room_cx(b), bz = room_cz(b);
    if (rng_range(rng, 0, 1)) {
        carve(m, ax, az, bx, az + 1);
        carve(m, bx, az, bx + 1, bz);
    } else {
        carve(m, ax, az, ax + 1, bz);
        carve(m, ax, bz, bx, bz + 1);
    }
}

/* A cavern: the room's ellipse with a ragged edge. */
static void cavern(DungeonMap *m, u64 seed, const DungeonRoom *r)
{
    const fx half_w = FX_INT(r->w) / 2, half_h = FX_INT(r->h) / 2;
    for (i32 z = r->z; z < r->z + r->h; ++z)
        for (i32 x = r->x; x < r->x + r->w; ++x) {
            fx dx = fx_div(FX_INT(x) + FX_HALF - FX_INT(r->x) - half_w, half_w);
            fx dz = fx_div(FX_INT(z) + FX_HALF - FX_INT(r->z) - half_h, half_h);
            fx ragged = fx_mul(lattice_value(seed, x, z) - FX_HALF, FX_RATIO(6, 10));
            if (fx_mul(dx, dx) + fx_mul(dz, dz) + ragged < FX_ONE) carve(m, x, z, x, z);
        }
    /* always room around the middle, where the tunnels meet */
    carve(m, room_cx(r) - 1, room_cz(r) - 1, room_cx(r) + 1, room_cz(r) + 1);
}

/* A winding tunnel, two tiles wide: a walk that mostly heads for its goal
 * and now and then strays sideways. */
static void tunnel(DungeonMap *m, Rng *rng, const DungeonRoom *a, const DungeonRoom *b)
{
    i32 x = room_cx(a), z = room_cz(a);
    const i32 bx = room_cx(b), bz = room_cz(b);
    while (x != bx || z != bz) {
        carve(m, x, z, x + 1, z + 1);
        i32 dx = bx - x, dz = bz - z;
        i32 ax = dx < 0 ? -dx : dx, az = dz < 0 ? -dz : dz;
        bool along_x = rng_range(rng, 1, ax + az) <= ax;
        i32 stray = rng_range(rng, 0, 9);
        if (stray < 2 && ax + az > 4) {   /* sideways, but never off the map */
            i32 way = stray ? 1 : -1;
            if (along_x) z = PG_CLAMP(z + way, 2, N - 4);
            else         x = PG_CLAMP(x + way, 2, N - 4);
            continue;
        }
        if (along_x) x += dx > 0 ? 1 : -1;
        else         z += dz > 0 ? 1 : -1;
    }
    carve(m, bx, bz, bx + 1, bz + 1);
}

static bool before_is_floor(const u8 *before, i32 x, i32 z)
{
    return x >= 0 && z >= 0 && x < N && z < N && before[z * N + x] != TILE_WALL;
}

static int floor_neighbors_before(const u8 *before, i32 x, i32 z)
{
    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    int n = 0;
    for (int k = 0; k < 4; ++k) n += before_is_floor(before, x + DX[k], z + DZ[k]);
    return n;
}

static bool is_room_centre(const DungeonMap *m, i32 x, i32 z)
{
    for (u32 i = 0; i < m->room_count; ++i)
        if (room_cx(&m->rooms[i]) == x && room_cz(&m->rooms[i]) == z) return true;
    return false;
}

static bool has_outside_floor_before(const u8 *before, const DungeonRoom *r, i32 x, i32 z)
{
    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    for (int k = 0; k < 4; ++k) {
        i32 nx = x + DX[k], nz = z + DZ[k];
        bool outside = nx < r->x || nz < r->z || nx >= r->x + r->w || nz >= r->z + r->h;
        if (outside && before_is_floor(before, nx, nz)) return true;
    }
    return false;
}

/* Break up the carved rectangles: clip some room corners and edge teeth,
 * remove one-tile dead-end spurs, then dig one-tile alcoves into walls.
 * Decisions use a snapshot so edits cannot cascade, and entrances and room
 * centres are protected so the cave stays connected. */
static void cave_alcoves(DungeonMap *m, u64 seed)
{
    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    for (i32 z = 1; z < N - 1; ++z) {
        for (i32 x = 1; x < N - 1; ++x) {
            if (dungeon_tile(m, x, z) != TILE_WALL) continue;
            int floors = 0;
            for (int k = 0; k < 4; ++k) floors += dungeon_tile(m, x + DX[k], z + DZ[k]) != TILE_WALL;
            if (floors != 1) continue;
            float n = fx_to_float(value_noise(seed, FX_INT(x * DUNGEON_TILE_METRES),
                                              FX_INT(z * DUNGEON_TILE_METRES), 2));
            float h = (float)((lattice_hash(seed, x + 101, z + 57) >> 8) & 0xFFFFu) / 65535.0f;
            if (n > 0.66f && h < 0.74f) m->tiles[z * N + x] = TILE_FLOOR;
        }
    }
}

static void cave_shape(DungeonMap *m, u64 world_seed, const Site *crypt)
{
    u8 before[N * N];
    memcpy(before, m->tiles, sizeof before);
    u64 seed = LAYER_SEED(world_seed ^ crypt->layout_seed, 31);

    for (i32 z = 1; z < N - 1; ++z) {
        for (i32 x = 1; x < N - 1; ++x) {
            if (!before_is_floor(before, x, z) || is_room_centre(m, x, z)) continue;
            if (floor_neighbors_before(before, x, z) == 1) m->tiles[z * N + x] = TILE_WALL;
        }
    }

    for (u32 ri = 0; ri < m->room_count; ++ri) {
        const DungeonRoom *r = &m->rooms[ri];
        for (i32 z = r->z; z < r->z + r->h; ++z) {
            for (i32 x = r->x; x < r->x + r->w; ++x) {
                bool edge = x == r->x || z == r->z || x == r->x + r->w - 1 || z == r->z + r->h - 1;
                if (!edge || !before_is_floor(before, x, z) || is_room_centre(m, x, z)) continue;
                if (has_outside_floor_before(before, r, x, z)) continue;
                bool corner = (x == r->x || x == r->x + r->w - 1) && (z == r->z || z == r->z + r->h - 1);
                float h = (float)((lattice_hash(seed, x, z) >> 8) & 0xFFFFu) / 65535.0f;
                float n = fx_to_float(value_noise(seed, FX_INT(x * DUNGEON_TILE_METRES),
                                                  FX_INT(z * DUNGEON_TILE_METRES), 2));
                bool clip = corner ? h < 0.80f : (n < 0.20f && h < 0.80f);
                if (clip) m->tiles[z * N + x] = TILE_WALL;
            }
        }
    }

    cave_alcoves(m, seed);

    u16 dist[N * N];
    dungeon_flow_field(m, room_cx(&m->rooms[0]), room_cz(&m->rooms[0]), dist);
    bool connected = true;
    for (u32 i = 0; i < (u32)(N * N); ++i)
        if (m->tiles[i] != TILE_WALL && dist[i] == DUNGEON_FAR) connected = false;
    if (!connected) {
        memcpy(m->tiles, before, sizeof before);
        cave_alcoves(m, seed);   /* expanding alone can never disconnect the cave */
    }
}

/* A cavern's ragged edge can leave single tiles cut off: back to rock. */
static void close_pockets(DungeonMap *m)
{
    u16 dist[N * N];
    dungeon_flow_field(m, room_cx(&m->rooms[0]), room_cz(&m->rooms[0]), dist);
    for (u32 i = 0; i < (u32)(N * N); ++i)
        if (dist[i] == DUNGEON_FAR) m->tiles[i] = TILE_WALL;
}

void dungeon_generate(u64 world_seed, const Site *crypt, DungeonMap *m)
{
    memset(m, 0, sizeof *m);
    m->cave = crypt->kind == SITE_CAVE;
    const u64 edge_seed = LAYER_SEED(world_seed ^ crypt->layout_seed, 33);
    Rng rng;
    rng_seed(&rng, crypt->layout_seed, 30);

    /* rooms: the stairs room in the middle, then random tries that keep apart */
    m->rooms[0] = (DungeonRoom){ N / 2 - 3, N / 2 - 3, 7, 7 };
    m->room_count = 1;
    for (int attempt = 0; attempt < 120 && m->room_count < DUNGEON_MAX_ROOMS; ++attempt) {
        DungeonRoom r;
        r.w = (u8)rng_range(&rng, 6, m->cave ? 13 : 10);
        r.h = (u8)rng_range(&rng, 6, m->cave ? 13 : 10);
        r.x = (u8)rng_range(&rng, 1, N - 2 - r.w);
        r.z = (u8)rng_range(&rng, 1, N - 2 - r.h);
        bool clear = true;
        for (u32 i = 0; i < m->room_count && clear; ++i) clear = !rooms_overlap(&r, &m->rooms[i]);
        if (clear) m->rooms[m->room_count++] = r;
    }
    for (u32 i = 0; i < m->room_count; ++i) {
        const DungeonRoom *r = &m->rooms[i];
        if (m->cave) cavern(m, edge_seed, r);
        else carve(m, r->x, r->z, r->x + r->w - 1, r->z + r->h - 1);
    }

    /* corridors: each room joins the nearest room already joined, a tree from the stairs */
    bool joined[DUNGEON_MAX_ROOMS] = { true };
    for (u32 k = 1; k < m->room_count; ++k) {
        i32 best = 1 << 30, from = 0, to = 0;
        for (u32 i = 0; i < m->room_count; ++i) {
            if (!joined[i]) continue;
            for (u32 j = 0; j < m->room_count; ++j) {
                if (joined[j]) continue;
                i32 d = PG_MAX(room_cx(&m->rooms[i]) - room_cx(&m->rooms[j]), room_cx(&m->rooms[j]) - room_cx(&m->rooms[i]))
                      + PG_MAX(room_cz(&m->rooms[i]) - room_cz(&m->rooms[j]), room_cz(&m->rooms[j]) - room_cz(&m->rooms[i]));
                if (d < best) { best = d; from = (i32)i; to = (i32)j; }
            }
        }
        if (m->cave) tunnel(m, &rng, &m->rooms[from], &m->rooms[to]);
        else corridor(m, &rng, &m->rooms[from], &m->rooms[to]);
        joined[to] = true;
    }
    if (m->cave) close_pockets(m);
    else cave_shape(m, world_seed, crypt);

    /* the boss waits in the room the longest walk away */
    u16 dist[N * N];
    dungeon_flow_field(m, room_cx(&m->rooms[0]), room_cz(&m->rooms[0]), dist);
    u16 far = 0;
    for (u32 i = 1; i < m->room_count; ++i) {
        u16 d = dist[room_cz(&m->rooms[i]) * N + room_cx(&m->rooms[i])];
        if (d != DUNGEON_FAR && d > far) { far = d; m->boss_room = (u8)i; }
    }

    const DungeonRoom *start = &m->rooms[0], *boss = &m->rooms[m->boss_room];
    m->tiles[room_cz(start) * N + room_cx(start)] = TILE_STAIRS;
    if (m->boss_room != 0) m->tiles[room_cz(boss) * N + room_cx(boss)] = TILE_PORTAL;

    /* the stairs room lies right under the crypt */
    Vec3fx stairs = world_crypt_stairs(crypt);
    m->origin_x = stairs.x - FX_INT(room_cx(start) * DUNGEON_TILE_METRES + DUNGEON_TILE_METRES / 2);
    m->origin_z = stairs.z - FX_INT(room_cz(start) * DUNGEON_TILE_METRES + DUNGEON_TILE_METRES / 2);
    m->floor_y  = world_height(world_seed, stairs.x, stairs.z) - DUNGEON_DEPTH;
}

DungeonTile dungeon_tile(const DungeonMap *m, i32 tx, i32 tz)
{
    if (tx < 0 || tz < 0 || tx >= N || tz >= N) return TILE_WALL;
    return (DungeonTile)m->tiles[tz * N + tx];
}

DungeonTile dungeon_tile_at(const DungeonMap *m, fx x, fx z)
{
    return dungeon_tile(m, dungeon_tile_coord(x, m->origin_x), dungeon_tile_coord(z, m->origin_z));
}

Vec3fx dungeon_tile_centre(const DungeonMap *m, i32 tx, i32 tz)
{
    return v3fx(m->origin_x + FX_INT(tx * DUNGEON_TILE_METRES + DUNGEON_TILE_METRES / 2), m->floor_y,
                m->origin_z + FX_INT(tz * DUNGEON_TILE_METRES + DUNGEON_TILE_METRES / 2));
}

Vec3fx dungeon_room_centre(const DungeonMap *m, u32 room)
{
    const DungeonRoom *r = &m->rooms[room < m->room_count ? room : 0];
    return dungeon_tile_centre(m, room_cx(r), room_cz(r));
}

/* ------------------------------------------------------------- collision */

/* Pushes a circle out of one wall tile. Returns false if they do not touch. */
static bool push_out_of_tile(const DungeonMap *m, i32 tx, i32 tz, Vec3fx pos, fx r, fx *px, fx *pz)
{
    const fx size = FX_INT(DUNGEON_TILE_METRES);
    fx x0 = m->origin_x + tx * size, z0 = m->origin_z + tz * size;
    fx cx = PG_CLAMP(pos.x, x0, x0 + size), cz = PG_CLAMP(pos.z, z0, z0 + size);
    fx dx = pos.x - cx, dz = pos.z - cz;
    if (dx == 0 && dz == 0) {   /* centre inside the rock: out the nearest side */
        fx left = pos.x - x0, right = x0 + size - pos.x, near = pos.z - z0, back = z0 + size - pos.z;
        fx best = PG_MIN(PG_MIN(left, right), PG_MIN(near, back));
        *px = 0;
        *pz = 0;
        if (best == left)       *px = -(left + r);
        else if (best == right) *px = right + r;
        else if (best == near)  *pz = -(near + r);
        else                    *pz = back + r;
        return true;
    }
    if (fx_abs(dx) >= r || fx_abs(dz) >= r) return false;
    fx dist = v3fx_length_xz(v3fx(dx, 0, dz));
    if (dist >= r) return false;
    *px = fx_mul(fx_div(dx, dist), r - dist);
    *pz = fx_mul(fx_div(dz, dist), r - dist);
    return true;
}

bool dungeon_resolve_circle(const DungeonMap *m, Vec3fx *pos, Vec3fx *vel, fx radius)
{
    bool touched = false;
    i32 tx0 = dungeon_tile_coord(pos->x - radius, m->origin_x), tx1 = dungeon_tile_coord(pos->x + radius, m->origin_x);
    i32 tz0 = dungeon_tile_coord(pos->z - radius, m->origin_z), tz1 = dungeon_tile_coord(pos->z + radius, m->origin_z);
    for (i32 tz = tz0; tz <= tz1; ++tz) {
        for (i32 tx = tx0; tx <= tx1; ++tx) {
            fx px, pz;
            if (dungeon_tile(m, tx, tz) != TILE_WALL || !push_out_of_tile(m, tx, tz, *pos, radius, &px, &pz)) continue;
            pos->x += px;
            pos->z += pz;
            if (vel) {
                Vec3fx n = v3fx_normalize_xz(v3fx(px, 0, pz));
                fx into = v3fx_dot(*vel, n);
                if (into < 0) *vel = v3fx_sub(*vel, v3fx_scale(n, into));
            }
            touched = true;
        }
    }
    return touched;
}

bool dungeon_circle_blocked(const DungeonMap *m, Vec3fx pos, fx radius)
{
    i32 tx0 = dungeon_tile_coord(pos.x - radius, m->origin_x), tx1 = dungeon_tile_coord(pos.x + radius, m->origin_x);
    i32 tz0 = dungeon_tile_coord(pos.z - radius, m->origin_z), tz1 = dungeon_tile_coord(pos.z + radius, m->origin_z);
    for (i32 tz = tz0; tz <= tz1; ++tz) {
        for (i32 tx = tx0; tx <= tx1; ++tx) {
            fx px, pz;
            if (dungeon_tile(m, tx, tz) == TILE_WALL && push_out_of_tile(m, tx, tz, pos, radius, &px, &pz)) return true;
        }
    }
    return false;
}

bool dungeon_line_clear(const DungeonMap *m, Vec3fx a, Vec3fx b)
{
    /* half-metre steps: tiles are 2 m, so no wall can slip between them */
    Vec3fx d = v3fx_sub(b, a);
    d.y = 0;
    fx len = v3fx_length_xz(d);
    i32 steps = fx_to_int(len * 2) + 1;
    for (i32 i = 0; i <= steps; ++i) {
        fx t = fx_div(FX_INT(i), FX_INT(steps));
        if (dungeon_tile_at(m, a.x + fx_mul(d.x, t), a.z + fx_mul(d.z, t)) == TILE_WALL) return false;
    }
    return true;
}

void dungeon_flow_field(const DungeonMap *m, i32 tx, i32 tz, u16 *dist)
{
    u16 queue[N * N];
    for (u32 i = 0; i < N * N; ++i) dist[i] = DUNGEON_FAR;
    if (dungeon_tile(m, tx, tz) == TILE_WALL) return;
    u32 head = 0, tail = 0;
    dist[tz * N + tx] = 0;
    queue[tail++] = (u16)(tz * N + tx);
    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    while (head < tail) {
        u16 at = queue[head++];
        i32 x = at % N, z = at / N;
        for (int k = 0; k < 4; ++k) {
            i32 nx = x + DX[k], nz = z + DZ[k];
            if (dungeon_tile(m, nx, nz) == TILE_WALL || dist[nz * N + nx] != DUNGEON_FAR) continue;
            dist[nz * N + nx] = (u16)(dist[at] + 1);
            queue[tail++] = (u16)(nz * N + nx);
        }
    }
}
