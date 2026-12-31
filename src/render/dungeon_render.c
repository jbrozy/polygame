#include "dungeon_render.h"
#include "mesh_build.h"
#include "voxel.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>

#define MAX_TORCHES   96
#define MAX_GLOWS     160
#define TORCH_REACH   9.0f
#define DUNGEON_BLOCK 0.33f      /* metres, in the voxel look */
#define CAVE_GLOW_CHANCE 0.17f   /* per wall side: crystals are a cave's only light */
#define TORCH_HEIGHT  2.35f
#define WALL_COLS     6
#define WALL_BANDS    6
#define ROOF_BASE     5.35f
#define ROOF_RANGE    0.75f
#define ROOF_WAVE     0.20f
#define ROOF_MIN      5.00f

struct DungeonRenderer {
    Shader    fog;
    Texture2D stone_tex;
    Texture2D rock_tex;   /* caves: nobody laid these stones */
    bool    built;
    bool    in_blocks;    /* the look it was built in (voxel.h) */
    i32     cx, cz;
    Model   model;
    int     torch_count;
    Vector3 torches[MAX_TORCHES];
    Vector3 torch_out[MAX_TORCHES];
    int     glow_count;
    float   glow_reach;   /* how far a growth lights the rock */
    Vector3 glows[MAX_GLOWS];
    Color   glow_colors[MAX_GLOWS];
};

static const Color FLOOR_A = { 70, 66, 61, 255 };
static const Color FLOOR_B = { 94, 84, 72, 255 };
static const Color FLOOR_MOSS = { 51, 68, 55, 255 };
static const Color ROCK = { 82, 79, 75, 255 };
static const Color ROCK_WARM = { 104, 90, 75, 255 };
static const Color ROCK_DARK = { 47, 49, 59, 255 };
static const Color ROOF = { 39, 40, 51, 255 };
static const Color RUNE = { 60, 120, 78, 255 };
static const Color FLAME = { 255, 160, 70, 255 };
static const Color GHOST = { 120, 255, 150, 255 };
static const Color CRYSTAL[3] = {
    { 78, 225, 195, 255 }, { 156, 120, 255, 255 }, { 170, 228, 96, 255 },
};
static const Color IRON = { 30, 27, 25, 255 };

DungeonRenderer *dungeon_render_create(Shader fog, Texture2D stone_tex, Texture2D rock_tex)
{
    DungeonRenderer *dr = calloc(1, sizeof *dr);
    if (dr) { dr->fog = fog; dr->stone_tex = stone_tex; dr->rock_tex = rock_tex; }
    return dr;
}

void dungeon_render_destroy(DungeonRenderer *dr)
{
    if (!dr) return;
    if (dr->built && dr->model.meshCount) UnloadModel(dr->model);
    free(dr);
}

bool dungeon_render_wall_at(const DungeonState *d, float x, float z)
{
    return dungeon_tile_at(&d->map, (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE)) == TILE_WALL;
}

static bool wall(const DungeonMap *m, i32 x, i32 z) { return dungeon_tile(m, x, z) == TILE_WALL; }

static u32 cave_hash(u32 a, u32 b, u32 c)
{
    u32 h = a * 0x9E3779B1u ^ b * 0x85EBCA77u ^ c * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2D358DCCu;
    h ^= h >> 12; h *= 0x9E3779B1u;
    h ^= h >> 16;
    return h;
}

static float hash01(i32 a, i32 b, i32 c)
{
    return (float)(cave_hash((u32)a, (u32)b, (u32)c) & 0xFFFFFFu) / 16777216.0f;
}

static u32 map_seed(const DungeonMap *m)
{
    return (u32)m->origin_x * 73856093u ^ (u32)m->origin_z * 19349663u ^ (u32)m->room_count * 83492791u;
}

static float roof_height(const DungeonMap *m, i32 gx, i32 gz)
{
    u32 seed = map_seed(m);
    float n = hash01(gx + 4096, gz + 4096, (i32)(seed & 0xFFFFu));
    float wave = 0.5f + 0.5f * sinf((float)gx * 0.37f + (float)gz * 0.21f + (float)(seed % 97u) * 0.1f);
    float y0 = fx_to_float(m->floor_y);
    float y = y0 + ROOF_BASE + n * ROOF_RANGE + (wave - 0.5f) * 2.0f * ROOF_WAVE;
    return fmaxf(y, y0 + ROOF_MIN);
}

static float roof_at(const DungeonMap *m, float wx, float wz)
{
    float ox = fx_to_float(m->origin_x), oz = fx_to_float(m->origin_z);
    float gx = wx - ox, gz = wz - oz;
    i32 ix = (i32)floorf(gx), iz = (i32)floorf(gz);
    float tx = gx - (float)ix, tz = gz - (float)iz;
    float h00 = roof_height(m, ix, iz), h10 = roof_height(m, ix + 1, iz);
    float h01 = roof_height(m, ix, iz + 1), h11 = roof_height(m, ix + 1, iz + 1);
    return Lerp(Lerp(h00, h10, tx), Lerp(h01, h11, tx), tz);
}

static Vector3 roof_vertex(const DungeonMap *m, i32 gx, i32 gz)
{
    return (Vector3){ fx_to_float(m->origin_x) + (float)gx, roof_height(m, gx, gz),
                      fx_to_float(m->origin_z) + (float)gz };
}

static Color shade(Color c, float v)
{
    return (Color){ (u8)fminf((float)c.r * v, 255.0f), (u8)fminf((float)c.g * v, 255.0f),
                    (u8)fminf((float)c.b * v, 255.0f), 255 };
}

/* Light baked into the cave's vertex colours: a dim cold ambient so unlit
 * rock stays near-black, warm local pools around torches, cooler pools
 * around the glowing growths. The sum is capped (scaled, hue preserved) so
 * a room ringed with torches does not blow out to flat orange; the staff's
 * lantern in the fog shader does the rest, lighting the way where the
 * mage stands. */
static Color lit(const DungeonRenderer *dr, Color c, Vector3 p)
{
    float r = 0.13f, g = 0.16f, b = 0.23f;
    for (int i = 0; i < dr->torch_count; ++i) {
        float d = Vector3Distance(p, dr->torches[i]);
        if (d >= TORCH_REACH) continue;
        float k = 1.0f - d / TORCH_REACH;
        k *= k;
        r += k * 1.35f; g += k * 0.85f; b += k * 0.45f;
    }
    for (int i = 0; i < dr->glow_count; ++i) {
        float d = Vector3Distance(p, dr->glows[i]);
        if (d >= dr->glow_reach) continue;
        float k = 1.0f - d / dr->glow_reach;
        k *= k;
        r += k * (float)dr->glow_colors[i].r / 255.0f * 0.55f;
        g += k * (float)dr->glow_colors[i].g / 255.0f * 0.55f;
        b += k * (float)dr->glow_colors[i].b / 255.0f * 0.55f;
    }
    float peak = fmaxf(r, fmaxf(g, b));
    if (peak > 1.5f) { float s = 1.5f / peak; r *= s; g *= s; b *= s; }
    return (Color){ (u8)fminf((float)c.r * r, 255.0f), (u8)fminf((float)c.g * g, 255.0f),
                    (u8)fminf((float)c.b * b, 255.0f), 255 };
}

static Vector3 side_start(const DungeonMap *m, i32 tx, i32 tz, int facing, float y)
{
    float s = (float)DUNGEON_TILE_METRES;
    float x0 = fx_to_float(m->origin_x) + (float)tx * s, z0 = fx_to_float(m->origin_z) + (float)tz * s;
    switch (facing) {
    case 0: return (Vector3){ x0 + s, y, z0 };
    case 1: return (Vector3){ x0, y, z0 + s };
    case 2: return (Vector3){ x0 + s, y, z0 + s };
    default:return (Vector3){ x0, y, z0 };
    }
}

static Vector3 side_end(const DungeonMap *m, i32 tx, i32 tz, int facing, float y)
{
    float s = (float)DUNGEON_TILE_METRES;
    float x0 = fx_to_float(m->origin_x) + (float)tx * s, z0 = fx_to_float(m->origin_z) + (float)tz * s;
    switch (facing) {
    case 0: return (Vector3){ x0 + s, y, z0 + s };
    case 1: return (Vector3){ x0, y, z0 };
    case 2: return (Vector3){ x0, y, z0 + s };
    default:return (Vector3){ x0 + s, y, z0 };
    }
}

static void side_inward(int facing, float *inx, float *inz)
{
    static const float IX[4] = { -1, 1, 0, 0 };
    static const float IZ[4] = { 0, 0, -1, 1 };
    *inx = IX[facing];
    *inz = IZ[facing];
}

/* Torches burn against real rock walls, a little inside the room. */
static void place_torches(DungeonRenderer *dr, const DungeonMap *m)
{
    dr->torch_count = 0;
    if (m->cave) return;   /* nobody ever lit a fire down there */
    float floor_y = fx_to_float(m->floor_y), s = (float)DUNGEON_TILE_METRES;
    const float inset = 0.52f;
    for (u32 r = 0; r < m->room_count; ++r) {
        const DungeonRoom *room = &m->rooms[r];
        float x0 = fx_to_float(m->origin_x) + (float)room->x * s, z0 = fx_to_float(m->origin_z) + (float)room->z * s;
        float x1 = x0 + (float)room->w * s, z1 = z0 + (float)room->h * s;
        Vector3 spots[4] = {
            { (x0 + x1) * 0.5f, floor_y + TORCH_HEIGHT, z0 + inset },
            { (x0 + x1) * 0.5f, floor_y + TORCH_HEIGHT, z1 - inset },
            { x0 + inset, floor_y + TORCH_HEIGHT, (z0 + z1) * 0.5f },
            { x1 - inset, floor_y + TORCH_HEIGHT, (z0 + z1) * 0.5f },
        };
        Vector3 outs[4] = { { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 } };
        for (int k = 0; k < 4 && dr->torch_count < MAX_TORCHES; ++k) {
            Vector3 behind = Vector3Add(spots[k], Vector3Scale(outs[k], 0.72f));
            if (dungeon_tile_at(m, (fx)lroundf(behind.x * FX_ONE), (fx)lroundf(behind.z * FX_ONE)) != TILE_WALL) continue;
            dr->torches[dr->torch_count] = spots[k];
            dr->torch_out[dr->torch_count] = outs[k];
            dr->torch_count++;
        }
    }

    /* Corridor torches keep the narrow passages readable without relying
     * only on the staff light. */
    static const i32 CDX[4] = { 1, -1, 0, 0 }, CDZ[4] = { 0, 0, 1, -1 };
    for (i32 tz = 0; tz < DUNGEON_TILES && dr->torch_count < MAX_TORCHES; ++tz) {
        for (i32 tx = 0; tx < DUNGEON_TILES && dr->torch_count < MAX_TORCHES; ++tx) {
            if (dungeon_tile(m, tx, tz) == TILE_WALL) continue;
            bool in_room = false;
            for (u32 r = 0; r < m->room_count && !in_room; ++r) {
                const DungeonRoom *room = &m->rooms[r];
                in_room = tx >= room->x && tx < room->x + room->w && tz >= room->z && tz < room->z + room->h;
            }
            if (in_room) continue;
            for (int k = 0; k < 4 && dr->torch_count < MAX_TORCHES; ++k) {
                if (!wall(m, tx + CDX[k], tz + CDZ[k])) continue;
                i32 seed = tx * 131 + tz * 197 + k * 977 + 41;
                if (hash01(seed, 901, 0) >= 0.38f) continue;
                Vec3fx centre = dungeon_tile_centre(m, tx, tz);
                Vector3 at = { fx_to_float(centre.x) + (float)CDX[k] * 0.48f,
                               floor_y + TORCH_HEIGHT,
                               fx_to_float(centre.z) + (float)CDZ[k] * 0.48f };
                bool near_existing = false;
                for (int i = 0; i < dr->torch_count && !near_existing; ++i)
                    near_existing = Vector3Distance(at, dr->torches[i]) < 7.0f;
                if (near_existing) continue;
                dr->torches[dr->torch_count] = at;
                dr->torch_out[dr->torch_count] = (Vector3){ (float)CDX[k], 0, (float)CDZ[k] };
                dr->torch_count++;
            }
        }
    }
}

/* Bioluminescent growths and the portal give the cave cool pools of light. */
static void place_glows(DungeonRenderer *dr, const DungeonMap *m)
{
    dr->glow_count = 0;
    dr->glow_reach = m->cave ? 7.5f : 5.0f;
    float y0 = fx_to_float(m->floor_y);
    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    for (i32 z = 0; z < DUNGEON_TILES && dr->glow_count < MAX_GLOWS; ++z) {
        for (i32 x = 0; x < DUNGEON_TILES && dr->glow_count < MAX_GLOWS; ++x) {
            DungeonTile t = dungeon_tile(m, x, z);
            if (t == TILE_WALL) continue;
            if (t == TILE_PORTAL) {
                Vec3fx c = dungeon_tile_centre(m, x, z);
                dr->glows[dr->glow_count] = (Vector3){ fx_to_float(c.x), y0 + 0.7f, fx_to_float(c.z) };
                dr->glow_colors[dr->glow_count] = (Color){ 110, 240, 155, 255 };
                dr->glow_count++;
            }
            for (int k = 0; k < 4 && dr->glow_count < MAX_GLOWS; ++k) {
                if (!wall(m, x + DX[k], z + DZ[k])) continue;
                i32 seed = x * 131 + z * 197 + k * 977 + 29;
                float roll = hash01(seed, 701, 0);
                if (roll >= (m->cave ? CAVE_GLOW_CHANCE : 0.09f)) continue;
                Vector3 a = side_start(m, x, z, k, y0), c = side_end(m, x, z, k, y0);
                float along = 0.25f + 0.5f * hash01(seed, 702, 0);
                float inx, inz;
                side_inward(k, &inx, &inz);
                Vector3 at = Vector3Lerp(a, c, along);
                dr->glows[dr->glow_count] = (Vector3){ at.x + inx * 0.24f, y0 + 0.24f, at.z + inz * 0.24f };
                dr->glow_colors[dr->glow_count] = CRYSTAL[(u32)(seed + 3) % 3u];
                dr->glow_count++;
            }
        }
    }
}

static void rock_spire(MeshBuild *b, const DungeonRenderer *dr, Vector3 origin, float radius, float height,
                       int sides, u32 seed, Color tint, float dir_y)
{
    if (sides > 8) sides = 8;
    Vector3 base[8], mid[8];
    float jx = (hash01((i32)seed, 11, 0) - 0.5f) * radius * 0.3f;
    float jz = (hash01((i32)seed, 12, 0) - 0.5f) * radius * 0.3f;
    Vector3 tip = { origin.x + jx, origin.y + height * dir_y, origin.z + jz };
    for (int i = 0; i < sides; ++i) {
        float a = 2.0f * PI * (float)i / (float)sides;
        float r0 = radius * (0.78f + 0.34f * hash01((i32)seed, i, 1));
        float r1 = r0 * 0.48f;
        base[i] = (Vector3){ origin.x + sinf(a) * r0, origin.y, origin.z + cosf(a) * r0 };
        float a1 = a + 0.2f;
        mid[i] = (Vector3){ origin.x + sinf(a1) * r1, origin.y + height * dir_y * 0.54f,
                            origin.z + cosf(a1) * r1 };
    }
    for (int i = 0; i < sides; ++i) {
        int n = (i + 1) % sides;
        Vector3 centre = Vector3Scale(Vector3Add(Vector3Add(base[i], base[n]), Vector3Add(mid[n], mid[i])), 0.25f);
        float v = hash01((i32)seed, i, 2);
        Color c = lit(dr, shade(tint, 0.85f + 0.28f * v), centre);
        mb_tri(b, base[i], base[n], mid[n], c);
        mb_tri(b, base[i], mid[n], mid[i], shade(c, 0.93f));
        Vector3 tip_mid = Vector3Scale(Vector3Add(Vector3Add(mid[i], mid[n]), tip), 1.0f / 3.0f);
        Color tip_c = lit(dr, shade(ColorLerp(tint, ROCK_DARK, 0.35f), 0.86f + 0.2f * v), tip_mid);
        mb_tri(b, mid[i], mid[n], tip, tip_c);
    }
}

static void rock_column(MeshBuild *b, const DungeonRenderer *dr, Vector3 origin, float radius, float height,
                        u32 seed, Color tint)
{
    static const float FRAC[6] = { 0.0f, 0.18f, 0.40f, 0.62f, 0.82f, 1.0f };
    static const float RADF[6] = { 1.0f, 0.84f, 0.97f, 0.79f, 0.91f, 0.72f };
    const int sides = 7;
    Vector3 ring[6][8];
    for (int r = 0; r < 6; ++r) {
        float cx = origin.x, cz = origin.z;
        if (r > 0 && r < 5) {
            cx += (hash01((i32)seed, r * 31, 21) - 0.5f) * 0.14f;
            cz += (hash01((i32)seed, r * 37, 22) - 0.5f) * 0.14f;
        }
        for (int i = 0; i < sides; ++i) {
            float a = 2.0f * PI * (float)i / (float)sides + (float)r * 0.13f;
            float rr = radius * RADF[r] * (0.84f + 0.30f * hash01((i32)seed + i * 3, r * 17, 23));
            ring[r][i] = (Vector3){ cx + sinf(a) * rr, origin.y + height * FRAC[r], cz + cosf(a) * rr };
        }
    }
    for (int r = 0; r < 5; ++r) {
        for (int i = 0; i < sides; ++i) {
            int n = (i + 1) % sides;
            Vector3 a = ring[r][i], b1 = ring[r][n], c = ring[r + 1][n], d = ring[r + 1][i];
            Vector3 centre = Vector3Scale(Vector3Add(Vector3Add(a, b1), Vector3Add(c, d)), 0.25f);
            float v = hash01((i32)seed + i * 7, r * 13, 24);
            Color base = ColorLerp(tint, ROCK_DARK, (float)r / 5.0f * 0.30f);
            Color c0 = lit(dr, shade(base, 0.84f + 0.34f * v), centre);
            Color c1 = lit(dr, shade(base, 0.84f + 0.34f * hash01((i32)seed + i * 11, r * 19, 25)), centre);
            if (((i + r) & 1) != 0) {
                mb_tri(b, a, b1, c, c0);
                mb_tri(b, a, c, d, c1);
            } else {
                mb_tri(b, a, b1, d, c0);
                mb_tri(b, b1, c, d, c1);
            }
        }
    }
    Vector3 top = { origin.x, origin.y + height, origin.z };
    for (int i = 0; i < sides; ++i) {
        int n = (i + 1) % sides;
        Vector3 centre = Vector3Scale(Vector3Add(ring[5][i], ring[5][n]), 0.5f);
        Color c = lit(dr, shade(ColorLerp(tint, ROCK_DARK, 0.35f), 0.92f), centre);
        mb_tri(b, ring[5][i], ring[5][n], top, c);
    }
}

static void build_corner_pillars(MeshBuild *b, const DungeonRenderer *dr, const DungeonMap *m, float y0)
{
    float ox = fx_to_float(m->origin_x), oz = fx_to_float(m->origin_z);
    float s = (float)DUNGEON_TILE_METRES;
    for (i32 gz = 0; gz <= DUNGEON_TILES; ++gz) {
        for (i32 gx = 0; gx <= DUNGEON_TILES; ++gx) {
            int floors = 0;
            floors += dungeon_tile(m, gx - 1, gz - 1) != TILE_WALL;
            floors += dungeon_tile(m, gx, gz - 1) != TILE_WALL;
            floors += dungeon_tile(m, gx - 1, gz) != TILE_WALL;
            floors += dungeon_tile(m, gx, gz) != TILE_WALL;
            if (floors != 1 && floors != 3) continue;
            i32 seed = gx * 131 + gz * 197 + floors * 977;
            Vector3 centre = { ox + (float)gx * s, y0, oz + (float)gz * s };
            float roof = roof_at(m, centre.x, centre.z);
            float height = roof - y0 - 0.12f;
            if (height < 1.2f) continue;
            float radius = (floors == 1 ? 0.50f : 0.42f) * (0.90f + 0.22f * hash01(seed, 801, 0));
            Color tint = ColorLerp(ROCK, ROCK_WARM, hash01(seed, 802, 0) * 0.55f);
            rock_column(b, dr, centre, radius, height, (u32)seed + 12345u, tint);
        }
    }
}

static void build_floor_tile(MeshBuild *b, const DungeonRenderer *dr, const DungeonMap *m,
                             i32 tx, i32 tz, DungeonTile tile, float y0)
{
    const float ox = fx_to_float(m->origin_x), oz = fx_to_float(m->origin_z);
    const float step = 0.5f;
    i32 gx0 = tx * 4, gz0 = tz * 4;
    Vector3 p[5][5];
    for (int j = 0; j <= 4; ++j) {
        for (int i = 0; i <= 4; ++i) {
            i32 gx = gx0 + i, gz = gz0 + j;
            float wx = ox + (float)gx * step, wz = oz + (float)gz * step;
            if ((gx & 3) != 0 && (gz & 3) != 0) {
                wx += (hash01(gx, gz, 31) - 0.5f) * 0.18f;
                wz += (hash01(gx, gz, 32) - 0.5f) * 0.18f;
            }
            p[j][i] = (Vector3){ wx, y0, wz };
        }
    }
    u32 seed = map_seed(m);
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i) {
            Vector3 a = p[j][i], b1 = p[j][i + 1], c = p[j + 1][i + 1], d = p[j + 1][i];
            float wave = 0.5f + 0.5f * sinf((float)(gx0 + i) * 0.29f + (float)(gz0 + j) * 0.23f
                                            + (float)(seed % 53u) * 0.12f);
            float moss = Clamp((wave - 0.55f) / 0.45f, 0.0f, 1.0f);
            bool flip = ((gx0 + i + gz0 + j) & 1) != 0;
            Vector3 tr1[3], tr2[3];
            if (flip) {
                tr1[0] = a; tr1[1] = b1; tr1[2] = c;
                tr2[0] = a; tr2[1] = c; tr2[2] = d;
            } else {
                tr1[0] = a; tr1[1] = b1; tr1[2] = d;
                tr2[0] = b1; tr2[1] = c; tr2[2] = d;
            }
            for (int k = 0; k < 2; ++k) {
                Vector3 *tri = k == 0 ? tr1 : tr2;
                Vector3 ctr = Vector3Scale(Vector3Add(Vector3Add(tri[0], tri[1]), tri[2]), 1.0f / 3.0f);
                float r = hash01(gx0 + i, gz0 + j, 41 + k * 7);
                Color base = ColorLerp(FLOOR_A, FLOOR_B, r);
                base = ColorLerp(base, FLOOR_MOSS, moss * (0.25f + 0.45f * hash01(gx0 + i, gz0 + j, 55)));
                if (tile == TILE_PORTAL) base = ColorLerp(base, RUNE, 0.58f);
                if (tile == TILE_STAIRS) base = ColorLerp(base, FLOOR_B, 0.25f);
                Color col = lit(dr, shade(base, 0.90f + 0.20f * hash01(gx0 + i, gz0 + j, 61 + k * 11)), ctr);
                mb_tri(b, tri[0], tri[1], tri[2], col);
            }
        }
    }
}

static void build_ceiling_tile(MeshBuild *b, const DungeonRenderer *dr, const DungeonMap *m, i32 tx, i32 tz)
{
    i32 gx0 = tx * 2, gz0 = tz * 2;
    Vector3 p[3][3];
    for (int j = 0; j <= 2; ++j)
        for (int i = 0; i <= 2; ++i)
            p[j][i] = roof_vertex(m, gx0 + i, gz0 + j);
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            Vector3 a = p[j][i], b1 = p[j][i + 1], c = p[j + 1][i + 1], d = p[j + 1][i];
            Vector3 ctr = Vector3Scale(Vector3Add(Vector3Add(a, b1), Vector3Add(c, d)), 0.25f);
            float r = hash01(gx0 + i, gz0 + j, 71);
            Color base = ColorLerp(ROOF, ROCK, 0.18f + 0.38f * r);
            Color col = lit(dr, shade(base, 0.82f + 0.34f * hash01(gx0 + i, gz0 + j, 72)), ctr);
            bool flip = ((gx0 + i + gz0 + j) & 1) != 0;
            if (flip) {
                mb_tri(b, a, b1, c, col);
                mb_tri(b, a, c, d, shade(col, 0.91f));
            } else {
                mb_tri(b, a, b1, d, col);
                mb_tri(b, b1, c, d, shade(col, 0.91f));
            }
        }
    }
}

static void build_wall_side(MeshBuild *b, const DungeonRenderer *dr, const DungeonMap *m,
                            i32 tx, i32 tz, int facing, float y0)
{
    static const float VF[WALL_BANDS + 1] = { 0.0f, 0.12f, 0.28f, 0.46f, 0.64f, 0.82f, 1.0f };
    Vector3 a = side_start(m, tx, tz, facing, y0), c = side_end(m, tx, tz, facing, y0);
    float inx, inz;
    side_inward(facing, &inx, &inz);
    i32 side_seed = tx * 131 + tz * 197 + facing * 977 + 17;
    Vector3 pt[WALL_COLS + 1][WALL_BANDS + 1];
    for (int i = 0; i <= WALL_COLS; ++i) {
        float t = (float)i / (float)WALL_COLS;
        Vector3 base = Vector3Lerp(a, c, t);
        float roof = roof_at(m, base.x, base.z);
        float shape = sinf(PI * t);
        for (int j = 0; j <= WALL_BANDS; ++j) {
            float off = 0.0f;
            if (j < WALL_BANDS) {
                float r = hash01(side_seed + i * 31, j * 17, 501);
                switch (j) {
                case 0: off = shape * (0.07f + 0.07f * r); break;
                case 1: off = shape * (0.16f + 0.28f * r); break;
                case 2: off = shape * (0.06f + 0.46f * r); break;
                case 3: off = shape * (-0.10f + 0.52f * r); break;
                case 4: off = shape * (-0.16f + 0.46f * r); break;
                default: off = shape * (0.30f * r); break;
                }
            }
            float y = y0 + (roof - y0) * VF[j];
            if (j > 0 && j < WALL_BANDS)
                y += shape * (hash01(side_seed + i * 41, j * 23, 601) - 0.5f) * 0.22f;
            pt[i][j] = (Vector3){ base.x + inx * off, y, base.z + inz * off };
        }
    }
    for (int i = 0; i < WALL_COLS; ++i) {
        for (int j = 0; j < WALL_BANDS; ++j) {
            Vector3 p00 = pt[i][j], p10 = pt[i + 1][j], p11 = pt[i + 1][j + 1], p01 = pt[i][j + 1];
            Vector3 centre = Vector3Scale(Vector3Add(Vector3Add(p00, p10), Vector3Add(p11, p01)), 0.25f);
            float r = hash01(side_seed + i * 57, j * 101, 777);
            Color base = ColorLerp(ROCK, ROCK_WARM, r * 0.58f);
            if (j == 0) base = ColorLerp(base, FLOOR_MOSS, 0.18f + 0.24f * hash01(side_seed, i, 3));
            base = ColorLerp(base, ROCK_DARK, ((float)j / (float)WALL_BANDS) * 0.42f);
            Color c0 = lit(dr, shade(base, 0.82f + 0.36f * hash01(side_seed + i * 13, j * 19, 801)), centre);
            Color c1 = lit(dr, shade(base, 0.82f + 0.36f * hash01(side_seed + i * 13, j * 19, 802)), centre);
            if (((i + j) & 1) != 0) {
                mb_tri(b, p00, p10, p11, c0);
                mb_tri(b, p00, p11, p01, c1);
            } else {
                mb_tri(b, p00, p10, p01, c0);
                mb_tri(b, p10, p11, p01, c1);
            }
        }
    }

    float roll = hash01(side_seed, 901, 0);
    if (roll < 0.34f) {
        float t = 0.20f + 0.60f * hash01(side_seed, 902, 0);
        Vector3 at = Vector3Lerp(a, c, t);
        float rad = 0.10f + 0.20f * hash01(side_seed, 903, 0);
        float h = 0.45f + 1.15f * hash01(side_seed, 904, 0);
        Vector3 base = { at.x + inx * 0.18f, y0, at.z + inz * 0.18f };
        Color tint = ColorLerp(ROCK, ROCK_WARM, hash01(side_seed, 905, 0) * 0.6f);
        rock_spire(b, dr, base, rad, h, 6, (u32)side_seed + 41u, tint, 1.0f);
    } else if (roll > 0.80f && roll < 0.92f) {
        float t = 0.25f + 0.5f * hash01(side_seed, 906, 0);
        Vector3 at = Vector3Lerp(a, c, t);
        float rad = 0.18f + 0.14f * hash01(side_seed, 907, 0);
        Vector3 base = { at.x + inx * 0.28f, y0, at.z + inz * 0.28f };
        Color tint = ColorLerp(ROCK, ROCK_DARK, 0.15f);
        rock_spire(b, dr, base, rad, 0.22f + 0.24f * hash01(side_seed, 908, 0), 6, (u32)side_seed + 73u, tint, 1.0f);
    }
    float hang = hash01(side_seed, 911, 0);
    if (hang < 0.38f) {
        float t = 0.18f + 0.64f * hash01(side_seed, 912, 0);
        Vector3 at = Vector3Lerp(a, c, t);
        float roof = roof_at(m, at.x, at.z);
        float rad = 0.10f + 0.12f * hash01(side_seed, 913, 0);
        float h = 0.32f + 0.34f * hash01(side_seed, 914, 0);
        Vector3 base = { at.x + inx * 0.14f, roof, at.z + inz * 0.14f };
        rock_spire(b, dr, base, rad, h, 5, (u32)side_seed + 97u, ColorLerp(ROCK_DARK, ROCK, 0.4f), -1.0f);
    }
}

/* Crystals grow in clumps wherever a cave glows, bright by themselves. */
static void build_crystals(MeshBuild *b, const DungeonRenderer *dr, float y0)
{
    for (int i = 0; i < dr->glow_count; ++i) {
        Vector3 at = dr->glows[i];
        int n = 3 + (int)(3.0f * hash01(i, 951, 0));
        for (int k = 0; k < n; ++k) {
            float a = 2.0f * PI * hash01(i, k, 952), d = k ? 0.12f + 0.25f * hash01(i, k, 953) : 0.0f;
            float height = (k ? 0.3f : 0.7f) + 0.6f * hash01(i, k, 954), w = 0.06f + 0.07f * height;
            Vector3 foot = { at.x + sinf(a) * d, y0 - 0.05f, at.z + cosf(a) * d };
            Vector3 tip = { foot.x + sinf(a) * d * 0.9f, y0 + height, foot.z + cosf(a) * d * 0.9f };
            Vector3 ring[4];
            for (int s = 0; s < 4; ++s) {
                float sa = a + 0.5f * PI * (float)s;
                ring[s] = (Vector3){ foot.x + sinf(sa) * w, foot.y, foot.z + cosf(sa) * w };
            }
            for (int s = 0; s < 4; ++s)
                mb_tri(b, ring[s], ring[(s + 1) % 4], tip, shade(dr->glow_colors[i], 0.45f + 0.18f * (float)s));
        }
    }
}

static void build(DungeonRenderer *dr, const DungeonMap *m)
{
    place_torches(dr, m);
    place_glows(dr, m);
    MeshBuild b = { 0 };
    float y0 = fx_to_float(m->floor_y);
    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    for (i32 z = 0; z < DUNGEON_TILES; ++z) {
        for (i32 x = 0; x < DUNGEON_TILES; ++x) {
            DungeonTile t = dungeon_tile(m, x, z);
            if (t == TILE_WALL) continue;
            build_floor_tile(&b, dr, m, x, z, t, y0);
            build_ceiling_tile(&b, dr, m, x, z);
            for (int k = 0; k < 4; ++k)
                if (wall(m, x + DX[k], z + DZ[k])) build_wall_side(&b, dr, m, x, z, k, y0);
            if (t == TILE_STAIRS && !m->cave) {
                Vec3fx centre = dungeon_tile_centre(m, x, z);
                Vector3 mid = { fx_to_float(centre.x), y0, fx_to_float(centre.z) };
                for (int k = 0; k < 4; ++k) {
                    Color step = lit(dr, ColorLerp(ROCK, FLOOR_B, 0.25f), mid);
                    mb_box(&b, (Vector3){ mid.x, y0, mid.z - 0.75f + 0.5f * (float)k }, 0.0f,
                           0.25f, 0.95f - 0.04f * (float)k, 0.3f + 0.3f * (float)k, step);
                }
            }
        }
    }
    build_corner_pillars(&b, dr, m, y0);
    if (m->cave) build_crystals(&b, dr, y0);
    if (dr->built && dr->model.meshCount) UnloadModel(dr->model);
    if (voxel_look() && b.count > 0) {
        Mesh facets = mb_take_mesh(&b);
        dr->model = mb_upload(voxel_surface_mesh(&facets, DUNGEON_BLOCK, y0), dr->fog);
        mb_free_mesh(&facets);
    } else {
        dr->model = mb_finish(&b, dr->fog);
    }
    dr->in_blocks = voxel_look();
    const Texture2D tex = m->cave ? dr->rock_tex : dr->stone_tex;
    if (tex.id > 0 && dr->model.meshCount)
        for (int i = 0; i < dr->model.materialCount; ++i)
            dr->model.materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = tex;
    dr->built = true;
}

void dungeon_render_draw(DungeonRenderer *dr, const DungeonState *d, Camera3D cam, float time)
{
    (void)cam;
    if (!dr->built || dr->in_blocks != voxel_look() || dr->cx != d->cell_x || dr->cz != d->cell_z) {
        dr->cx = d->cell_x;
        dr->cz = d->cell_z;
        build(dr, &d->map);
    }
    rlDisableBackfaceCulling();
    if (dr->model.meshCount) DrawModel(dr->model, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
    rlEnableBackfaceCulling();

    for (int i = 0; i < dr->torch_count; ++i) {
        Vector3 p = dr->torches[i], out = dr->torch_out[i];
        Vector3 wall_pt = Vector3Add(p, Vector3Scale(out, 0.48f));
        Vector3 arm = Vector3Scale(Vector3Add(p, wall_pt), 0.5f);
        arm.y = p.y - 0.20f;
        DrawCubeV(arm, (Vector3){ fabsf(out.x) > 0.5f ? 0.50f : 0.10f, 0.07f,
                                  fabsf(out.z) > 0.5f ? 0.50f : 0.10f }, IRON);
        DrawCubeV((Vector3){ wall_pt.x, p.y - 0.08f, wall_pt.z }, (Vector3){ 0.16f, 0.30f, 0.16f }, IRON);
        DrawCubeV((Vector3){ p.x, p.y - 0.27f, p.z }, (Vector3){ 0.10f, 0.42f, 0.10f }, IRON);
        float flicker = 0.8f + 0.2f * sinf(time * 13.0f + (float)i * 1.7f) * sinf(time * 7.3f + (float)i);
        BeginBlendMode(BLEND_ADDITIVE);
        DrawSphereEx((Vector3){ p.x, p.y + 0.05f, p.z }, 0.12f * flicker, 4, 6, ColorAlpha(FLAME, 0.9f));
        DrawSphereEx((Vector3){ p.x, p.y + 0.10f, p.z }, 0.35f * flicker, 4, 6, ColorAlpha(FLAME, 0.18f));
        EndBlendMode();
    }

    BeginBlendMode(BLEND_ADDITIVE);
    for (int i = 0; i < dr->glow_count; ++i) {
        Vector3 p = dr->glows[i];
        Color c = dr->glow_colors[i];
        float pulse = 0.72f + 0.28f * sinf(time * 2.6f + (float)i * 1.9f);
        DrawSphereEx(p, 0.055f * pulse, 3, 5, ColorAlpha(c, 0.9f));
        DrawSphereEx(p, 0.20f * pulse, 3, 5, ColorAlpha(c, 0.16f));
    }
    EndBlendMode();

    Vector3 portal = { 0 };
    const DungeonMap *m = &d->map;
    if (m->cave) {   /* daylight falls in where the mage came down */
        Vec3fx c = dungeon_room_centre(m, 0);
        Vector3 at = { fx_to_float(c.x), fx_to_float(c.y), fx_to_float(c.z) };
        BeginBlendMode(BLEND_ADDITIVE);
        DrawCylinder(at, 0.7f, 1.3f, ROOF_MIN + 0.6f, 9, ColorAlpha((Color){ 170, 190, 215, 255 }, 0.14f));
        DrawCylinder(at, 0.4f, 0.9f, ROOF_MIN + 0.6f, 9, ColorAlpha((Color){ 190, 205, 225, 255 }, 0.12f));
        EndBlendMode();
    }
    if (m->boss_room < m->room_count) {
        Vec3fx c = dungeon_room_centre(m, m->boss_room);
        portal = (Vector3){ fx_to_float(c.x), fx_to_float(c.y), fx_to_float(c.z) };
        BeginBlendMode(BLEND_ADDITIVE);
        if (d->boss_dead) {
            float pulse = 0.85f + 0.15f * sinf(time * 4.0f);
            DrawCylinder(portal, 0.9f * pulse, 0.6f, 4.0f, 10, ColorAlpha(GHOST, 0.22f));
            DrawCylinder(portal, 0.45f, 0.2f, 4.0f, 8, ColorAlpha(GHOST, 0.35f));
            for (int k = 0; k < 6; ++k) {
                float a = time * 1.5f + (float)k * PI / 3.0f, h = fmodf(time * 0.8f + (float)k * 0.4f, 3.5f);
                DrawSphereEx((Vector3){ portal.x + sinf(a) * 0.8f, portal.y + h, portal.z + cosf(a) * 0.8f },
                             0.06f, 3, 4, ColorAlpha(GHOST, 0.8f));
            }
        } else {
            DrawCylinder(portal, 0.95f, 0.95f, 0.04f, 16, ColorAlpha(GHOST, 0.08f + 0.04f * sinf(time * 2.0f)));
        }
        EndBlendMode();
    }
}
