#include "ground_bank.h"
#include "fine_blocks.h"
#include "voxel.h"
#include "../world/plots.h"
#include "../world/world.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>
#include <string.h>

#define FINE LAND_PER_BLOCK
#define TILE 4                      /* columns along the edge of a square meshed at once */
#define CELL (VOXEL_NEAR / FINE)

#define PROFILE_LENGTH 14

/* How earth slides off a step: heights in small blocks, from the wall outwards.
 * The first is level with the step, so nothing of its dark wall stays in sight. */
static const u8 PROFILE[5][PROFILE_LENGTH] = {
    { 14, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 1 },
    { 14, 13, 13, 12, 11, 10, 8, 7, 5, 3, 2, 1, 0, 0 },    /* turf that still holds */
    { 14, 11, 9, 7, 6, 5, 4, 3, 3, 2, 2, 1, 1, 0 },        /* slumped */
    { 14, 12, 10, 7, 6, 6, 5, 3, 2, 2, 1, 0, 0, 0 },
    { 14, 12, 9, 8, 7, 4, 4, 3, 1, 1, 1, 1, 0, 0 },        /* clods */
};

static u32 stir(u32 h) { h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12; h *= 0x297a2d39u; return h ^ h >> 15; }
static u32 roll(i32 x, i32 z, u32 salt) { return stir((u32)x * 73856093u ^ (u32)z * 19349663u ^ salt * 83492791u); }

/* The height of the bank in small blocks at one of them, (u, v) of column
 * (cx, cz). `around`: the levels of the 3 x 3 columns, the middle one its own. */
static int bank_height(const int around[9], i32 cx, i32 cz, int u, int v)
{
    const int own = around[4];
    const int far[2][2] = { { u, FINE - 1 - u }, { v, FINE - 1 - v } };   /* from the walls at -x, +x and -z, +z */
    /* Some columns share a profile, and stretches of it have slid on by one.
     * Single loose blocks would look as good and cost four times the faces. */
    const u8 *slide = PROFILE[roll(cx >> 1, cz >> 1, 1) % 5];
    const int slid[2] = { (int)(roll(cx, cz * 3 + v * 3 / FINE, 2) & 1u), (int)(roll(cx * 3 + u * 3 / FINE, cz, 3) & 1u) };
    #define SLIDE(from) ((slide[((from) * 2 + 1) * PROFILE_LENGTH / (2 * FINE)] * FINE + PROFILE_LENGTH / 2) / PROFILE_LENGTH)
    int h = 0;
    for (int side = 0; side < 4; ++side) {
        static const int WALL[4] = { 3, 5, 1, 7 };   /* at -x, +x, -z, +z in `around` */
        if (around[WALL[side]] != own + 1) continue;
        const int away = far[side >> 1][side & 1], from = away > 0 ? away - slid[side >> 1] : 0, c = from ? SLIDE(from) : FINE;
        h = h > c ? h : c;
    }
    for (int k = 0; k < 4; ++k) {   /* round a corner */
        if (around[(k >> 1) * 6 + (k & 1) * 2] != own + 1) continue;
        const int a = far[0][k & 1], b = far[1][k >> 1], most = a > b ? a : b, c = most ? SLIDE(most) : FINE;
        h = h > c ? h : c;
    }
    #undef SLIDE
    return h;
}

/* The earth against a wall: a row or two of small blocks, now and then a third,
 * in stretches of their own. `wall`: which of the 3 x 3 columns are built on. */
static int foot_height(const bool wall[9], i32 cx, i32 cz, int u, int v)
{
    int least = FINE;
    for (int k = 0; k < 9; ++k) {
        if (!wall[k]) continue;
        const int dx = k % 3 - 1, dz = k / 3 - 1;
        const int a = dx < 0 ? u : dx > 0 ? FINE - 1 - u : 0, b = dz < 0 ? v : dz > 0 ? FINE - 1 - v : 0;
        const int away = a > b ? a : b;
        least = least < away ? least : away;
    }
    if (least == FINE) return 0;
    const u32 dice = roll((cx * FINE + u) >> 1, (cz * FINE + v) >> 1, 4);
    const int most = (2 + (int)(dice % 5u) / 2) * FINE / 6 + (dice >> 8) % 3u;   /* a sixth to two thirds of a column, and ragged */
    const int h = most - least - (int)(dice >> 16 & 1u);
    return h < 0 ? 0 : h > FINE ? FINE : h;
}

static bool by_wall(const bool wall[9])
{
    if (wall[4]) return false;
    for (int k = 0; k < 9; ++k) if (wall[k]) return true;
    return false;
}

bool ground_bank_wall(u64 seed, i32 cx, i32 cz, int level)
{
    return plots_solid(seed, v3fx(cx * WORLD_BLOCK + WORLD_BLOCK / 2, level * WORLD_BLOCK + WORLD_BLOCK / 2, cz * WORLD_BLOCK + WORLD_BLOCK / 2));
}

static bool has_bank(const int around[9])
{
    for (int k = 0; k < 9; ++k) if (around[k] == around[4] + 1) return true;
    return false;
}

/* ------------------------------------------------------------------- mesh */

typedef struct Banks {
    float *pos, *normal;
    unsigned char *color;
    int    count, cap;
    /* the square at work: heights over its lowest column, and which of them are bank */
    float  x0, z0;
    int    fine[(TILE * FINE + 2) * (TILE * FINE + 2)];
    bool   bank[(TILE * FINE + 2) * (TILE * FINE + 2)];
    BankColor color_at;
    const void *ctx;
} Banks;

/* Only what stands on the columns: their own tops and walls are drawn already. */
static void add_quad(void *to, const Vector3 p[4], Vector3 n, const Color unused[4])
{
    (void)unused;
    Banks *b = to;
    const Vector3 mid = Vector3Scale(Vector3Add(p[0], p[2]), 0.5f);
    const Vector3 behind = Vector3Subtract(mid, Vector3Scale(n, 0.5f * CELL));   /* in the block this is a side of */
    const int i = (int)floorf((behind.x - b->x0) / CELL) + 1, j = (int)floorf((behind.z - b->z0) / CELL) + 1;
    if (i < 0 || j < 0 || i >= TILE * FINE + 2 || j >= TILE * FINE + 2 || !b->bank[j * (TILE * FINE + 2) + i]) return;
    if (b->count + 6 > b->cap) {
        const int cap = b->cap ? b->cap * 2 : 6 * 2048;
        float *pos = realloc(b->pos, (size_t)cap * 3 * sizeof *pos);
        if (pos) b->pos = pos;
        float *normal = realloc(b->normal, (size_t)cap * 3 * sizeof *normal);
        if (normal) b->normal = normal;
        unsigned char *color = realloc(b->color, (size_t)cap * 4);
        if (color) b->color = color;
        if (!pos || !normal || !color) return;
        b->cap = cap;
    }
    static const int ORDER[6] = { 0, 1, 2, 0, 2, 3 };
    Color c[4];
    /* sides hardly darker than tops, or fine steps would flicker from afar */
    for (int k = 0; k < 4; ++k) {
        const Color own = b->color_at(b->ctx, p[k].x, p[k].z);
        const float shade = n.y > 0.5f ? 1.08f : 0.98f;
        c[k] = (Color){ (u8)(own.r * shade), (u8)(own.g * shade), (u8)(own.b * shade), 254 };   /* 254: a bank, for the shader */
    }
    for (int k = 0; k < 6; ++k) {
        const int v = b->count++;
        memcpy(&b->pos[v * 3], &p[ORDER[k]], 3 * sizeof(float));
        memcpy(&b->normal[v * 3], &n, 3 * sizeof(float));
        memcpy(&b->color[v * 4], &c[ORDER[k]], 4);
    }
}

/* The levels of a column and its eight neighbours, where they are known. */
static void look_around(const int *level, const bool *wall, int side, int i, int j, int around[9], bool built[9])
{
    for (int k = 0; k < 9; ++k) {
        int x = i + k % 3 - 1, z = j + k / 3 - 1;
        x = x < 0 ? 0 : x >= side ? side - 1 : x;
        z = z < 0 ? 0 : z >= side ? side - 1 : z;
        around[k] = level[z * side + x];
        built[k] = wall[z * side + x];
    }
}

Mesh ground_bank_mesh(const int *level, const bool *wall, int side, i32 cx, i32 cz, BankColor color, const void *ctx)
{
    const int columns = side - 2, w = TILE * FINE + 2;
    const float corner = 0.0f;
    const Color white = WHITE;
    Mesh mesh = { 0 };
    Banks *b = calloc(1, sizeof *b);
    if (!b) return mesh;
    b->color_at = color;
    b->ctx = ctx;
    for (int tz = 0; tz < columns; tz += TILE)
        for (int tx = 0; tx < columns; tx += TILE) {
            bool any = false;
            int low = level[(tz + 1) * side + tx + 1];
            for (int j = tz; j < tz + TILE; ++j)
                for (int i = tx; i < tx + TILE; ++i) {
                    int around[9];
                    bool built[9];
                    look_around(level, wall, side, i + 1, j + 1, around, built);
                    any = any || has_bank(around) || by_wall(built);
                }
            if (!any) continue;
            /* every small column of the square, and one more all round */
            for (int j = tz - 1; j <= tz + TILE; ++j)
                for (int i = tx - 1; i <= tx + TILE; ++i) {
                    int around[9];
                    bool built[9];
                    look_around(level, wall, side, i + 1, j + 1, around, built);
                    const bool bank = has_bank(around), foot = by_wall(built);
                    const int u0 = i < tx ? FINE - 1 : 0, u1 = i >= tx + TILE ? 1 : FINE, v0 = j < tz ? FINE - 1 : 0, v1 = j >= tz + TILE ? 1 : FINE;
                    for (int v = v0; v < v1; ++v)
                        for (int u = u0; u < u1; ++u) {
                            const int at = ((j - tz) * FINE + v + 1) * w + (i - tx) * FINE + u + 1;
                            const int slid = bank ? bank_height(around, cx + i, cz + j, u, v) : 0, heaped = foot ? foot_height(built, cx + i, cz + j, u, v) : 0;
                            const int h = slid > heaped ? slid : heaped;
                            b->fine[at] = (around[4] - low) * FINE + h;
                            b->bank[at] = h > 0;
                        }
                }
            b->x0 = (float)(cx + tx) * VOXEL_NEAR;
            b->z0 = (float)(cz + tz) * VOXEL_NEAR;
            /* voxel_ground counts from height 0: lift what this square adds */
            const int first = b->count;
            voxel_ground(&(VoxelGround){ .x0 = b->x0, .z0 = b->z0, .cell = CELL, .rise = CELL, .quads = TILE * FINE, .step = 1.0f, .side = 2,
                                         .level = b->fine, .height = &corner, .color = (Color[4]){ white, white, white, white } }, add_quad, b);
            for (int k = first; k < b->count; ++k) b->pos[k * 3 + 1] += (float)low * VOXEL_NEAR;
        }
    mesh.vertexCount = b->count;
    mesh.triangleCount = b->count / 3;
    mesh.vertices = b->pos;
    mesh.normals = b->normal;
    mesh.colors = b->color;
    free(b);
    return mesh;
}

/* Feet ask for the same few columns every frame, so each thread keeps them. */
static int level_at(u64 seed, i32 cx, i32 cz, bool *wall)
{
    enum { SIDE = 64 };
    typedef struct { u64 seed; i32 cx, cz; int level; bool known, wall; } Entry;
    static PG_TLS Entry cache[SIDE][SIDE];
    Entry *e = &cache[cz & (SIDE - 1)][cx & (SIDE - 1)];
    if (!e->known || e->seed != seed || e->cx != cx || e->cz != cz)
    {
        const int level = world_block_top(seed, cx * WORLD_BLOCK + WORLD_BLOCK / 2, cz * WORLD_BLOCK + WORLD_BLOCK / 2) / WORLD_BLOCK;
        *e = (Entry){ seed, cx, cz, level, true, ground_bank_wall(seed, cx, cz, level) };
    }
    *wall = e->wall;
    return e->level;
}

float ground_bank_top(u64 world_seed, float x, float z)
{
    const i32 cx = (i32)floorf(x / VOXEL_NEAR), cz = (i32)floorf(z / VOXEL_NEAR);
    int around[9];
    bool built[9];
    for (int k = 0; k < 9; ++k) around[k] = level_at(world_seed, cx + k % 3 - 1, cz + k / 3 - 1, &built[k]);
    const float top = (float)around[4] * VOXEL_NEAR;
    const bool bank = has_bank(around), foot = by_wall(built);
    if (!bank && !foot) return top;
    const int u = (int)((x - (float)cx * VOXEL_NEAR) / CELL), v = (int)((z - (float)cz * VOXEL_NEAR) / CELL);
    const int fu = u < FINE ? u : FINE - 1, fv = v < FINE ? v : FINE - 1;
    const int slid = bank ? bank_height(around, cx, cz, fu, fv) : 0, heaped = foot ? foot_height(built, cx, cz, fu, fv) : 0;
    return top + (float)(slid > heaped ? slid : heaped) * CELL;
}
