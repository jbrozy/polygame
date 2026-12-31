#include "block_mesh.h"
#include "fine_blocks.h"
#include "../world/world.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>
#include <string.h>

#define LIGHT_MAX 15

/* Moss that grows on a roof keeps the straw or the slates below it. */
enum { MOSS_ON_THATCH = BLOCK_COUNT, MOSS_ON_SLATE, LOOK_COUNT };

typedef struct Look { Color color; float glow; } Look;   /* glow: how much of it shows without light */

static const Look LOOKS[LOOK_COUNT] = {
    [BLOCK_STONE]          = { { 108, 104, 98, 255 }, 0 },
    [BLOCK_STONE_DARK]     = { { 80, 76, 74, 255 }, 0 },
    [BLOCK_STONE_PALE]     = { { 130, 124, 112, 255 }, 0 },
    [BLOCK_STONE_MOSSY]    = { { 80, 88, 60, 255 }, 0 },
    [BLOCK_COBBLE]         = { { 92, 86, 80, 255 }, 0 },
    [BLOCK_TIMBER]         = { { 110, 78, 50, 255 }, 0 },
    [BLOCK_TIMBER_DARK]    = { { 66, 46, 34, 255 }, 0 },
    [BLOCK_PLANK]          = { { 146, 106, 68, 255 }, 0 },
    [BLOCK_PLANK_DARK]     = { { 100, 70, 46, 255 }, 0 },
    [BLOCK_PLASTER]        = { { 172, 160, 134, 255 }, 0 },
    [BLOCK_PLASTER_OCHRE]  = { { 156, 124, 80, 255 }, 0 },
    [BLOCK_PLASTER_GREY]   = { { 138, 134, 126, 255 }, 0 },
    [BLOCK_PLASTER_STAINED] = { { 126, 114, 90, 255 }, 0 },
    [BLOCK_BRICK]          = { { 112, 72, 56, 255 }, 0 },
    [BLOCK_THATCH]         = { { 120, 98, 58, 255 }, 0 },
    [BLOCK_THATCH_OLD]     = { { 92, 80, 54, 255 }, 0 },
    [BLOCK_SLATE]          = { { 58, 62, 74, 255 }, 0 },
    [BLOCK_SLATE_WORN]     = { { 76, 78, 82, 255 }, 0 },
    [BLOCK_TILE]           = { { 106, 52, 40, 255 }, 0 },
    [BLOCK_TILE_WORN]      = { { 86, 52, 42, 255 }, 0 },
    [BLOCK_GLASS]          = { { 58, 72, 92, 255 }, 0 },
    [BLOCK_GLASS_LIT]      = { { 244, 172, 84, 255 }, 1.0f },
    [BLOCK_GLASS_RED]      = { { 120, 34, 40, 255 }, 0.25f },
    [BLOCK_GLASS_BLUE]     = { { 40, 62, 132, 255 }, 0.25f },
    [BLOCK_LANTERN]        = { { 255, 196, 104, 255 }, 1.0f },
    [BLOCK_IRON]           = { { 62, 62, 68, 255 }, 0 },
    [BLOCK_GOLD]           = { { 206, 160, 66, 255 }, 0.1f },
    [BLOCK_COAL]           = { { 36, 32, 32, 255 }, 0 },
    [BLOCK_CLOTH_RED]      = { { 126, 34, 36, 255 }, 0 },
    [BLOCK_CLOTH_BLUE]     = { { 46, 62, 112, 255 }, 0 },
    [BLOCK_LINEN]          = { { 212, 202, 180, 255 }, 0 },
    [BLOCK_STRAW]          = { { 178, 148, 78, 255 }, 0 },
    [BLOCK_BOOK_RED]       = { { 128, 44, 40, 255 }, 0 },
    [BLOCK_BOOK_GREEN]     = { { 54, 88, 58, 255 }, 0 },
    [BLOCK_BOOK_BLUE]      = { { 50, 66, 108, 255 }, 0 },
    [BLOCK_BOOK_BROWN]     = { { 116, 82, 48, 255 }, 0 },
    [BLOCK_WATER]          = { { 40, 62, 74, 255 }, 0.1f },
    [BLOCK_SOIL]           = { { 62, 46, 34, 255 }, 0 },
    [BLOCK_FLAME]          = { { 255, 150, 50, 255 }, 1.0f },
    [BLOCK_CANDLE]         = { { 255, 186, 92, 255 }, 1.0f },
    [BLOCK_BANNER_RED]     = { { 136, 30, 34, 255 }, 0 },
    [BLOCK_BANNER_BLUE]    = { { 40, 56, 116, 255 }, 0 },
    [BLOCK_COBWEB]         = { { 170, 170, 170, 255 }, 0 },
    [BLOCK_CROP]           = { { 72, 96, 48, 255 }, 0 },
    [BLOCK_CROP_RIPE]      = { { 150, 126, 62, 255 }, 0 },
    [BLOCK_IVY]            = { { 58, 82, 44, 255 }, 0 },
    [MOSS_ON_THATCH]       = { { 88, 92, 50, 255 }, 0 },
    [MOSS_ON_SLATE]        = { { 66, 78, 60, 255 }, 0 },
};

static int shine_of(u8 b)
{
    switch (b) {
    case BLOCK_FLAME: case BLOCK_LANTERN: return LIGHT_MAX;
    case BLOCK_CANDLE: return 13;
    case BLOCK_GLASS_LIT: return 7;
    default: return 0;
    }
}

/* The fragment shader knows the blocks by number (fine_blocks.h). */
_Static_assert(LOOK_COUNT <= FINE_UPRIGHT && MOSS_ON_THATCH == 48 && BLOCK_STONE == 2 && BLOCK_COBBLE == 6 && BLOCK_TIMBER == 7 && BLOCK_PLANK == 9 &&
               BLOCK_PLASTER == 11 && BLOCK_BRICK == 15 && BLOCK_THATCH == 16 && BLOCK_SLATE == 18 && BLOCK_GLASS == 22 &&
               BLOCK_LANTERN == 26 && BLOCK_COAL == 29 && BLOCK_STRAW == 33 && BLOCK_BOOK_RED == 34 && BLOCK_WATER == 38 &&
               BLOCK_SOIL == 39 && BLOCK_FLAME == 40 && BLOCK_BANNER_RED == 42, "fine_blocks.h numbers the blocks");

/* Light and sight go through these; the small ones are drawn all the same. */
static bool is_clear(u8 b) { return b <= BLOCK_AIR || !block_is_solid(b); }
static bool lets_light(u8 b) { return is_clear(b) || (b >= BLOCK_GLASS && b <= BLOCK_LANTERN) || b == BLOCK_IRON; }

/* Less than a whole block: put together from small ones in shapes(). */
static bool has_shape(u8 b) { return b == BLOCK_LANTERN || (b >= BLOCK_FLAME && b < BLOCK_COUNT); }

typedef struct Lit {
    const BlockGrid *g;
    bool coarse;        /* blocks of half a metre, without shapes and slopes */
    int  dx, dy, dz;    /* index steps */
    int  buried;        /* nothing shows below this layer */
    bool foot;          /* its lowest row stands in level ground (FINE_FOOT) */
    u8  *sky, *lamp;    /* 0 .. LIGHT_MAX a cell */
    struct Span { i16 from, to; } *span;   /* of each row along x, where anything stands */
    u8  *section;       /* cubes of SECTION blocks: 1 where a face may show, 0 where all is air, or stone inside of stone */
    int  sw, sh, sd;    /* sections along x, y, z */
} Lit;

#define SECTION 8

static bool find_spans(Lit *l)
{
    const BlockGrid *g = l->g;
    l->span = calloc((size_t)g->h * (size_t)g->d, sizeof *l->span);
    if (!l->span) return false;
    for (int row = 0; row < g->h * g->d; ++row) {
        const u8 *cell = &g->cell[row * g->w];
        int from = 0, to = g->w;
        while (from < to && cell[from] <= BLOCK_AIR) ++from;
        while (to > from && cell[to - 1] <= BLOCK_AIR) --to;
        l->span[row].from = (i16)from;
        l->span[row].to = (i16)to;
    }
    return true;
}

/* Most of a castle's box is air, and much of the rest is buried. */
static bool find_sections(Lit *l)
{
    const BlockGrid *g = l->g;
    l->sw = (g->w + SECTION - 1) / SECTION;
    l->sh = (g->h + SECTION - 1) / SECTION;
    l->sd = (g->d + SECTION - 1) / SECTION;
    const int count = l->sw * l->sh * l->sd;
    u16 *any = calloc((size_t)count * 2, sizeof *any), *full = any ? any + count : NULL;   /* blocks in each, and those nothing shows through */
    l->section = calloc((size_t)count, 1);
    if (!any || !l->section) { free(any); return false; }
    for (int y = 0; y < g->h; ++y)
        for (int z = 0; z < g->d; ++z) {
            const int row = y * g->d + z, first = (y / SECTION * l->sd + z / SECTION) * l->sw;
            const u8 *cell = &g->cell[row * g->w];
            for (int x = l->span[row].from; x < l->span[row].to; ++x) {
                any[first + x / SECTION] += cell[x] > BLOCK_AIR;
                full[first + x / SECTION] += !is_clear(cell[x]);
            }
        }
    for (int i = 0; i < count; ++i) {
        const int x = i % l->sw, z = i / l->sw % l->sd, y = i / l->sw / l->sd;
        const int next[7] = { i, x > 0 ? i - 1 : -1, x + 1 < l->sw ? i + 1 : -1, z > 0 ? i - l->sw : -1, z + 1 < l->sd ? i + l->sw : -1,
                              y > 0 ? i - l->sw * l->sd : -1, y + 1 < l->sh ? i + l->sw * l->sd : -1 };
        bool buried = true;
        for (int k = 0; k < 7 && buried; ++k) buried = next[k] >= 0 && full[next[k]] == SECTION * SECTION * SECTION;
        l->section[i] = any[i] > 0 && !buried;
    }
    free(any);
    return true;
}

static bool section_shows(const Lit *l, int x, int y, int z) { return l->section[(y / SECTION * l->sd + z / SECTION) * l->sw + x / SECTION]; }

/* Spreads from the cells queued already, one less for every block. */
static void spread(const Lit *l, u8 *light, int *queue, int head, int tail, int ring)
{
    const BlockGrid *g = l->g;
    while (head != tail) {
        int i = queue[head], x = i % g->w, z = i / l->dz % g->d, y = i / l->dy, v = light[i] - 1;
        head = (head + 1) % ring;
        if (v <= 0) continue;
        const int to[6] = { x > 0 ? i - 1 : -1, x + 1 < g->w ? i + 1 : -1, z > 0 ? i - l->dz : -1,
                            z + 1 < g->d ? i + l->dz : -1, y > 0 ? i - l->dy : -1, y + 1 < g->h ? i + l->dy : -1 };
        for (int k = 0; k < 6; ++k)
            if (to[k] >= 0 && light[to[k]] < v && lets_light(g->cell[to[k]])) {
                light[to[k]] = (u8)v;
                queue[tail] = to[k];
                tail = (tail + 1) % ring;
            }
    }
}

static bool work_out_light(Lit *l)
{
    const BlockGrid *g = l->g;
    const int n = g->w * g->h * g->d, ring = n;
    l->sky = calloc((size_t)n, 1);
    l->lamp = calloc((size_t)n, 1);
    int *queue = malloc((size_t)ring * sizeof *queue);
    if (!l->sky || !l->lamp || !queue) { free(queue); return false; }

    for (int c = 0; c < l->dy; ++c)
        for (int y = g->h - 1; y >= 0 && lets_light(g->cell[y * l->dy + c]); --y) l->sky[y * l->dy + c] = LIGHT_MAX;
    for (int y = BUILD_CELLAR / 2; y < g->h; ++y)   /* and from the side, where the building ends */
        for (int c = 0; c < l->dy; ++c) {
            const int x = c % g->w, z = c / g->w, i = y * l->dy + c;
            if ((x == 0 || z == 0 || x == g->w - 1 || z == g->d - 1) && lets_light(g->cell[i])) l->sky[i] = LIGHT_MAX;
        }
    int tail = 0;
    for (int i = 0; i < n; ++i) {   /* only open sky beside shade has anything to give */
        if (l->sky[i] != LIGHT_MAX) continue;
        int x = i % g->w, z = i / l->dz % g->d;
        if ((x > 0 && !l->sky[i - 1]) || (x + 1 < g->w && !l->sky[i + 1]) || (z > 0 && !l->sky[i - l->dz]) || (z + 1 < g->d && !l->sky[i + l->dz]))
            queue[tail++] = i;
    }
    spread(l, l->sky, queue, 0, tail, ring);
    tail = 0;
    for (int i = 0; i < n; ++i)
        if (shine_of(g->cell[i])) { l->lamp[i] = (u8)shine_of(g->cell[i]); queue[tail++] = i; }
    spread(l, l->lamp, queue, 0, tail, ring);
    free(queue);
    return true;
}

typedef struct Faces { float *pos, *normal, *sky; unsigned char *color; int count, cap; } Faces;

static bool faces_room(Faces *f)
{
    if (f->count + 6 <= f->cap) return true;
    int cap = f->cap ? f->cap * 2 : 6 * 4096;
    float *p = realloc(f->pos, (size_t)cap * 3 * sizeof *p);
    if (p) f->pos = p;
    float *nr = realloc(f->normal, (size_t)cap * 3 * sizeof *nr);
    if (nr) f->normal = nr;
    float *sk = realloc(f->sky, (size_t)cap * 2 * sizeof *sk);   /* sky_share, 0: a texture coordinate to static_mesh.h */
    if (sk) f->sky = sk;
    unsigned char *c = realloc(f->color, (size_t)cap * 4);
    if (c) f->color = c;
    if (!p || !nr || !sk || !c) return false;
    f->cap = cap;
    return true;
}

/* What a face looks like, packed so that equal faces can be told at a glance:
 * block | sky | lamp | the shade of its four corners. 0: no face. */
typedef u32 FaceKey;

static float sun_on(Vector3 n) { return 0.60f + 0.40f * fmaxf(Vector3DotProduct(n, (Vector3){ 0.422f, 0.858f, 0.302f }), 0.0f); }

/* The alpha says what the face is made of, for the small blocks in it. */
static Color face_color(FaceKey k, Vector3 normal, int corner)
{
    const Look *look = &LOOKS[k & (FINE_UPRIGHT - 1)];
    float sky = (float)(k >> 8 & 15) / LIGHT_MAX, lamp = (float)(k >> 12 & 15) / LIGHT_MAX, shade = 1.0f - 0.17f * (float)(k >> (16 + 2 * corner) & 3);
    float cold = (0.24f + 0.76f * sky) * sun_on(normal), warm = lamp * sqrtf(lamp) * 2.4f;
    float r = fmaxf((cold + warm * 1.00f) * shade, look->glow), g = fmaxf((cold + warm * 0.64f) * shade, look->glow), b = fmaxf((cold + warm * 0.28f) * shade, look->glow);
    return (Color){ (u8)fminf((float)look->color.r * r, 255.0f), (u8)fminf((float)look->color.g * g, 255.0f), (u8)fminf((float)look->color.b * b, 255.0f), (u8)(k & 0xFF) };
}

/* How much of that light is the sky's: windows and lit rooms keep theirs at
 * night. By the green, which stands between the warm and the cold. */
static float sky_share(FaceKey k, Vector3 normal)
{
    const float sky = (float)(k >> 8 & 15) / LIGHT_MAX, lamp = (float)(k >> 12 & 15) / LIGHT_MAX;
    const float cold = (0.24f + 0.76f * sky) * sun_on(normal), warm = lamp * sqrtf(lamp) * 2.4f * 0.64f;
    return cold / (cold + warm) * (1.0f - LOOKS[k & (FINE_UPRIGHT - 1)].glow);
}

typedef struct Face { int axis, sign; } Face;

static bool solid_look(const BlockGrid *g, int x, int y, int z) { return !is_clear(block_grid_at(g, x, y, z)); }

/* The grain of a beam runs along it: up this face, or across? */
static bool grain_upright(const BlockGrid *g, const int at[3], int u, int v, u8 b)
{
    int run[2] = { 0, 0 };
    const int along[2] = { u, v };
    for (int k = 0; k < 2; ++k)
        for (int sign = -1; sign <= 1; sign += 2) {
            int p[3] = { at[0], at[1], at[2] };
            for (int n = 0; n < 5; ++n) {
                p[along[k]] += sign;
                if (block_grid_at(g, p[0], p[1], p[2]) != b) break;
                ++run[k];
            }
        }
    return run[1] > run[0];
}

/* What a block shows: itself, but for moss on a roof. */
static u8 look_of(const BlockGrid *g, int x, int y, int z)
{
    const u8 b = block_grid_at(g, x, y, z);
    if (b != BLOCK_STONE_MOSSY) return b;
    for (int k = 0; k < 27; ++k) {
        const u8 o = block_grid_at(g, x + k % 3 - 1, y + k / 3 % 3 - 1, z + k / 9 - 1);
        if (o == BLOCK_THATCH || o == BLOCK_THATCH_OLD) return MOSS_ON_THATCH;
        if (o >= BLOCK_SLATE && o <= BLOCK_TILE_WORN) return MOSS_ON_SLATE;
    }
    return b;
}

static FaceKey key_at(const Lit *l, const int at[3], Face f, bool sky_only)
{
    const BlockGrid *g = l->g;
    u8 b = block_grid_at(g, at[0], at[1], at[2]);
    if (b <= BLOCK_AIR) return 0;
    int o[3] = { at[0], at[1], at[2] };
    o[f.axis] += f.sign;
    u8 before = block_grid_at(g, o[0], o[1], o[2]);
    if (!l->coarse && has_shape(b)) return 0;
    if (!(is_clear(before) || (!l->coarse && has_shape(before))) || before == b) return 0;
    if (o[1] < l->buried) return 0;
    bool inside = o[0] >= 0 && o[1] >= 0 && o[2] >= 0 && o[0] < g->w && o[1] < g->h && o[2] < g->d;
    int i = inside ? (o[1] * g->d + o[2]) * g->w + o[0] : 0;
    int sky = inside ? l->sky[i] : LIGHT_MAX, lamp = inside ? l->lamp[i] : 0;
    if (sky_only && sky < 9) return 0;
    /* a window shows the light of the room behind it */
    if (b == BLOCK_GLASS || b == BLOCK_GLASS_RED || b == BLOCK_GLASS_BLUE) {
        int own = l->lamp[(at[1] * g->d + at[2]) * g->w + at[0]];
        lamp = own > 3 ? LIGHT_MAX : lamp;
        if (own > 3 && b == BLOCK_GLASS) b = BLOCK_LANTERN;
    }
    if (shine_of(b)) return b | 15u << 8;
    if (b == BLOCK_STONE_MOSSY && !l->coarse) b = look_of(g, at[0], at[1], at[2]);
    FaceKey k = b | (u32)(sky | 1) << 8 | (u32)(lamp ? lamp | 1 : 0) << 12;
    const int u = f.axis == 0 ? 2 : 0, v = f.axis == 1 ? 2 : 1;
    if ((b == BLOCK_TIMBER || b == BLOCK_TIMBER_DARK) && grain_upright(g, at, u, v, b)) k |= FINE_UPRIGHT;
    if (l->foot && f.axis != 1 && at[1] == BUILD_CELLAR - 1) k |= FINE_FOOT;
    for (int c = 0; c < 4; ++c) {   /* corners shaded by what stands beside them */
        int su[3] = { o[0], o[1], o[2] }, sv[3] = { o[0], o[1], o[2] }, sc[3] = { o[0], o[1], o[2] };
        int du = c & 1 ? 1 : -1, dv = c & 2 ? 1 : -1;
        su[u] += du; sv[v] += dv; sc[u] += du; sc[v] += dv;
        int a = solid_look(g, su[0], su[1], su[2]), d = solid_look(g, sv[0], sv[1], sv[2]), e = solid_look(g, sc[0], sc[1], sc[2]);
        k |= (u32)(a && d ? 3 : a + d + e) << (16 + 2 * c);
    }
    return k;
}

/* Which way equal faces may be joined. Shade that changes across a face, as
 * along the foot of a wall, may still be the same all along the wall. */
enum { RUNS_U = 1, RUNS_V = 2 };
static int runs_of(FaceKey k)
{
    const u32 c0 = k >> 16 & 3, c1 = k >> 18 & 3, c2 = k >> 20 & 3, c3 = k >> 22 & 3;
    return (c0 == c1 && c2 == c3 ? RUNS_U : 0) | (c0 == c2 && c1 == c3 ? RUNS_V : 0);
}

static bool emit_face(Faces *out, const BlockGrid *g, float size, Face f, int layer, int u0, int v0, int nu, int nv, FaceKey k)
{
    if (!faces_room(out)) return false;
    const int u = f.axis == 0 ? 2 : 0, v = f.axis == 1 ? 2 : 1;
    Vector3 normal = { 0 };
    float *na = (float *)&normal;
    na[f.axis] = (float)f.sign;
    const float origin[3] = { (float)g->x * size, (float)g->y * size, (float)g->z * size };
    Vector3 p[4];
    Color c[4];
    for (int i = 0; i < 4; ++i) {
        float *at = (float *)&p[i];
        at[f.axis] = origin[f.axis] + (float)(layer + (f.sign > 0)) * size;
        at[u] = origin[u] + (float)(u0 + (i & 1 ? nu : 0)) * size;
        at[v] = origin[v] + (float)(v0 + (i & 2 ? nv : 0)) * size;
        c[i] = face_color(k, normal, i);
    }
    /* counter-clockwise from outside, split along the evener diagonal */
    bool flip = (f.axis == 2) == (f.sign < 0);
    static const int RING[4] = { 0, 1, 3, 2 };
    int s0 = (int)(k >> 16 & 3) + (int)(k >> 22 & 3), s1 = (int)(k >> 18 & 3) + (int)(k >> 20 & 3);
    int start = s0 > s1 ? 1 : 0;
    int q[4];
    for (int i = 0; i < 4; ++i) q[i] = RING[(start + (flip ? 4 - i : i)) & 3];
    static const int TRI[6] = { 0, 1, 2, 0, 2, 3 };
    const float share = sky_share(k, normal);
    for (int i = 0; i < 6; ++i) {
        int w = q[TRI[i]], n = out->count++;
        memcpy(&out->pos[n * 3], &p[w], 3 * sizeof(float));
        memcpy(&out->normal[n * 3], &normal, 3 * sizeof(float));
        memcpy(&out->color[n * 4], &c[w], 4);
        out->sky[n * 2] = share;
        out->sky[n * 2 + 1] = 0.0f;
    }
    return true;
}

/* All faces that look one way, layer by layer, joined into rectangles. */
static bool sweep(Faces *out, const Lit *l, Face f, float size, bool sky_only)
{
    const BlockGrid *g = l->g;
    const int dim[3] = { g->w, g->h, g->d };
    const int step[3] = { l->dx, l->dy, l->dz };
    const int u = f.axis == 0 ? 2 : 0, v = f.axis == 1 ? 2 : 1, nu = dim[u], nv = dim[v];
    FaceKey *mask = calloc((size_t)nu * (size_t)nv, sizeof *mask);   /* clean again after every layer */
    bool *filled = calloc((size_t)nv, sizeof *filled);   /* rows of the mask */
    if (!mask || !filled) { free(mask); free(filled); return false; }
    bool ok = true;
    for (int layer = 0; layer < dim[f.axis] && ok; ++layer) {
        int at[3];
        at[f.axis] = layer;
        /* nearly every cell is air or buried: those are passed over here */
        const bool rim = layer + f.sign < 0 || layer + f.sign >= dim[f.axis];
        for (at[v] = 0; at[v] < nv; ++at[v]) {
            const u8 *cells = &g->cell[layer * step[f.axis] + at[v] * step[v]];
            const struct Span *span = &l->span[f.axis == 1 ? layer * g->d + at[v] : f.axis == 2 ? at[v] * g->d + layer : at[v] * g->d];
            FaceKey *row = &mask[at[v] * nu];
            const int from = f.axis ? span->from : 0, to = f.axis ? span->to : nu;
            for (at[u] = from; at[u] < to; ++at[u]) {
                if ((at[u] == from || at[u] % SECTION == 0) && !section_shows(l, at[0], at[1], at[2])) { at[u] |= SECTION - 1; continue; }
                if (!f.axis && (layer < span[at[u]].from || layer >= span[at[u]].to)) continue;
                const u8 *cell = &cells[at[u] * step[u]];
                if (*cell > BLOCK_AIR && (rim || is_clear(cell[f.sign * step[f.axis]]) || has_shape(cell[f.sign * step[f.axis]]))) filled[at[v]] |= (row[at[u]] = key_at(l, at, f, sky_only)) != 0;
            }
        }
        for (int j = 0; j < nv; ++j) {
            if (!filled[j]) continue;
            filled[j] = false;
            for (int i = 0; i < nu; ) {
                FaceKey k = mask[j * nu + i];
                if (!k) { ++i; continue; }
                int w = 1, h = 1;
                const int runs = runs_of(k);
                if (runs & RUNS_U) while (i + w < nu && mask[j * nu + i + w] == k) ++w;
                if (runs & RUNS_V) {
                    for (; j + h < nv; ++h) {
                        int n = 0;
                        while (n < w && mask[(j + h) * nu + i + n] == k) ++n;
                        if (n < w) break;
                    }
                }
                for (int b = 0; b < h; ++b) memset(&mask[(j + b) * nu + i], 0, (size_t)w * sizeof *mask);
                ok = ok && emit_face(out, g, size, f, layer, i, j, w, h, k);
                i += w;
            }
        }
    }
    free(filled);
    free(mask);
    return ok;
}

/* ----------------------------------------------- shapes of small blocks */

#define SMALL (1.0f / FINE_PER_BLOCK)

static u32 stir(u32 h) { h ^= h >> 13; h *= 0x5bd1e995u; return h ^ h >> 15; }

/* One block of the grid, to put small ones into. */
typedef struct Cell {
    Faces    *out;
    const Lit *l;
    int       at[3];
    float     size;       /* of the big block */
    FaceKey   light;      /* what falls on it */
    u32       luck;
    bool      ok;
} Cell;

static u32 roll(Cell *c, u32 n) { c->luck = stir(c->luck * 1664525u + 1013904223u); return c->luck % n; }

static void put_quad(Faces *out, const Vector3 p[4], Vector3 normal, Color c, float share)
{
    static const int TRI[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; ++i) {
        const int n = out->count++;
        memcpy(&out->pos[n * 3], &p[TRI[i]], 3 * sizeof(float));
        memcpy(&out->normal[n * 3], &normal, 3 * sizeof(float));
        memcpy(&out->color[n * 4], &c, 4);
        out->sky[n * 2] = share;
        out->sky[n * 2 + 1] = 0.0f;
    }
}

/* A side of a box, to leave out where it lies against something. */
#define SIDE(axis, plus) (1u << ((axis) * 2 + ((plus) ? 1 : 0)))

/* A box from its corners in small blocks, in the colours of block `look`. */
static void put_box_but(Cell *c, const int lo[3], const int hi[3], u8 look, float tone, u32 hidden)
{
    const BlockGrid *g = c->l->g;
    const int origin[3] = { g->x, g->y, g->z };
    float a[3], b[3];
    for (int i = 0; i < 3; ++i) {
        a[i] = ((float)(origin[i] + c->at[i]) + (float)lo[i] * SMALL) * c->size;
        b[i] = ((float)(origin[i] + c->at[i]) + (float)hi[i] * SMALL) * c->size;
    }
    for (int axis = 0; axis < 3 && c->ok; ++axis)
        for (int side = 0; side < 2; ++side) {
            if (hidden & SIDE(axis, side)) continue;
            if (!faces_room(c->out)) { c->ok = false; return; }
            const int u = (axis + 1) % 3, v = (axis + 2) % 3;
            Vector3 p[4], normal = { 0 };
            ((float *)&normal)[axis] = side ? 1.0f : -1.0f;
            for (int i = 0; i < 4; ++i) {
                const int k = side ? i : 3 - i;
                float *q = (float *)&p[i];
                q[axis] = side ? b[axis] : a[axis];
                q[u] = k == 1 || k == 2 ? b[u] : a[u];
                q[v] = k >= 2 ? b[v] : a[v];
            }
            Color color = face_color(c->light | look, normal, 0);
            color.r = (u8)fminf((float)color.r * tone, 255.0f);
            color.g = (u8)fminf((float)color.g * tone, 255.0f);
            color.b = (u8)fminf((float)color.b * tone, 255.0f);
            if (look != BLOCK_BANNER_RED && look != BLOCK_BANNER_BLUE) color.a = 0;   /* small already */
            put_quad(c->out, p, normal, color, sky_share(c->light | look, normal));
        }
}

static void put_box(Cell *c, const int lo[3], const int hi[3], u8 look, float tone) { put_box_but(c, lo, hi, look, tone, 0); }

#define BOX(c, x0, y0, z0, x1, y1, z1, look, tone) put_box(c, (int[3]){ x0, y0, z0 }, (int[3]){ x1, y1, z1 }, look, tone)

static void shape_candles(Cell *c)
{
    BOX(c, 4, 0, 4, 11, 1, 11, BLOCK_IRON, 1.0f);
    static const int AT[3][2] = { { 5, 6 }, { 8, 5 }, { 8, 8 } };
    for (int i = 0; i < 3; ++i) {
        const int x = AT[i][0], z = AT[i][1], tall = 3 + (int)roll(c, 5);
        BOX(c, x, 1, z, x + 2, tall, z + 2, BLOCK_LINEN, 1.15f);
        BOX(c, x, tall, z, x + 1, tall + 2, z + 1, BLOCK_CANDLE, 1.0f);
    }
}

static void shape_flame(Cell *c)
{
    for (int i = 0; i < 12; ++i) {   /* tongues, tall in the middle */
        const int x = 1 + (int)roll(c, 11), z = 1 + (int)roll(c, 11);
        const int off = abs(x - 6) > abs(z - 6) ? abs(x - 6) : abs(z - 6), tall = 13 - 2 * off + (int)roll(c, 3) - 1, mid = tall > 4 ? tall * 3 / 5 : 1;
        BOX(c, x, 0, z, x + 2, mid, z + 2, BLOCK_CANDLE, 1.0f);
        BOX(c, x, mid, z, x + 1, tall > mid ? tall : mid + 1, z + 1, BLOCK_FLAME, 0.9f);
    }
}

static void shape_lantern(Cell *c)
{
    BOX(c, 3, 1, 3, 11, 2, 11, BLOCK_IRON, 1.0f);
    BOX(c, 3, 11, 3, 11, 12, 11, BLOCK_IRON, 1.0f);
    BOX(c, 5, 12, 5, 9, 13, 9, BLOCK_IRON, 1.0f);
    BOX(c, 6, 13, 6, 8, 14, 8, BLOCK_IRON, 1.0f);
    for (int i = 0; i < 4; ++i) {
        const int x = i & 1 ? 10 : 3, z = i & 2 ? 10 : 3;
        BOX(c, x, 2, z, x + 1, 11, z + 1, BLOCK_IRON, 1.0f);
    }
    BOX(c, 5, 2, 5, 9, 9, 9, BLOCK_LANTERN, 1.0f);
}

static void shape_cobweb(Cell *c)
{
    for (int i = 0; i < 14; ++i) {
        BOX(c, i, i, 7, i + 1, i + 1, 8, BLOCK_COBWEB, 0.8f);
        BOX(c, 13 - i, i, 7, 14 - i, i + 1, 8, BLOCK_COBWEB, 0.8f);
        if (i >= 3 && i < 11) {
            BOX(c, i, 3, 7, i + 1, 4, 8, BLOCK_COBWEB, 0.7f);
            BOX(c, i, 10, 7, i + 1, 11, 8, BLOCK_COBWEB, 0.7f);
        }
    }
}

static void shape_crop(Cell *c, u8 b, bool near)
{
    if (!near) { BOX(c, 1, 0, 1, 13, 10, 13, b, 0.9f); return; }
    for (int i = 0; i < 9; ++i) {
        const int x = 1 + i % 3 * 4 + (int)roll(c, 3), z = 1 + i / 3 * 4 + (int)roll(c, 3), tall = 8 + (int)roll(c, 5);
        const float tone = 0.8f + 0.05f * (float)roll(c, 8);
        put_box_but(c, (int[3]){ x, 0, z }, (int[3]){ x + 1, tall, z + 1 }, b, tone * 0.85f, SIDE(1, 0));
        if (b == BLOCK_CROP_RIPE) BOX(c, x - 1, tall - 3, z, x + 1, tall + 1, z + 1, b, tone * 1.25f);
        else BOX(c, x - 1, tall - 4, z - 1, x + 2, tall - 3, z + 2, b, tone * 1.1f);
    }
}

/* What hangs on walls lies flat against them. */
static void shape_hanging(Cell *c, u8 b, bool near)
{
    bool hung = false;
    for (int k = 0; k < 4 || (k == 4 && !hung); ++k) {
        const int axis = k & 1 ? 2 : 0, side = k >> 1 & 1;   /* 4: free in the air, across x */
        int to[3] = { c->at[0], c->at[1], c->at[2] };
        to[axis] += side ? 1 : -1;
        if (k < 4 && (!solid_look(c->l->g, to[0], to[1], to[2]) || (hung && b != BLOCK_IVY))) continue;
        hung = true;
        const int across = axis ? 0 : 2;
        const int thin = b == BLOCK_IVY ? 3 : 1, leaves = b == BLOCK_IVY && near ? 15 : 1;
        for (int i = 0; i < leaves; ++i) {
            int lo[3] = { 0, 0, 0 }, hi[3] = { 14, 14, 14 }, from = k == 4 ? 7 : 1, deep = thin;
            float tone = 1.0f;
            if (leaves > 1) {
                lo[across] = i % 4 * 4 - 1 + (int)roll(c, 3); hi[across] = lo[across] + 2 + (int)roll(c, 3);
                lo[1] = i / 4 * 4 - 1 + (int)roll(c, 3);      hi[1] = lo[1] + 2 + (int)roll(c, 3);
                from = (int)roll(c, 4);
                deep = 1;
                tone = 0.72f + 0.09f * (float)roll(c, 8);
            }
            lo[axis] = side && k < 4 ? 14 - from - deep : from;
            hi[axis] = lo[axis] + deep;
            put_box_but(c, lo, hi, b, tone, k < 4 ? SIDE(axis, side) : 0);   /* nobody looks out of the wall */
        }
    }
}

/* No edge stays straight: straw hangs from the eaves, slates and tiles have
 * slipped over them, and here and there a stone stands out of the wall. */
static bool wear(Faces *out, const Lit *l, float size)
{
    const BlockGrid *g = l->g;
    for (int y = BUILD_CELLAR; y < g->h; ++y)
        for (int z = 0; z < g->d; ++z) {
            const struct Span span = l->span[y * g->d + z];
            for (int x = span.from; x < span.to; ++x) {
                if (!section_shows(l, x, y, z)) { x |= SECTION - 1; continue; }
                const u8 b = look_of(g, x, y, z);
                const bool straw = b == BLOCK_THATCH || b == BLOCK_THATCH_OLD || b == MOSS_ON_THATCH;
                const bool slate = (b >= BLOCK_SLATE && b <= BLOCK_TILE_WORN) || b == MOSS_ON_SLATE, stone = b >= BLOCK_STONE && b <= BLOCK_COBBLE;
                if (!straw && !slate && !stone) continue;
                for (int k = 0; k < 4; ++k) {
                    const int axis = k & 1 ? 2 : 0, sign = k >> 1 ? 1 : -1, across = axis ? 0 : 2;
                    int o[3] = { x, y, z };
                    o[axis] += sign;
                    const bool inside = o[0] >= 0 && o[2] >= 0 && o[0] < g->w && o[2] < g->d;
                    if (solid_look(g, o[0], o[1], o[2])) continue;
                    const int i = inside ? (o[1] * g->d + o[2]) * g->w + o[0] : -1;
                    const int sky = inside ? l->sky[i] : LIGHT_MAX, lamp = inside ? l->lamp[i] : 0;
                    if (sky < 9) continue;
                    const u32 luck = stir((u32)(g->x + x) * 73856093u ^ (u32)(g->y + y) * 19349663u ^ (u32)(g->z + z) * 83492791u ^ (u32)k << 9);
                    Cell c = { out, l, { x, y, z }, size, (u32)(sky | 1) << 8 | (u32)(lamp ? lamp | 1 : 0) << 12, luck, true };
                    int lo[3], hi[3];
                    if (stone) {
                        if (roll(&c, 9) != 0) continue;
                        const int out_by = 1 + (int)roll(&c, 2);
                        lo[across] = (int)roll(&c, 7); hi[across] = lo[across] + 5 + (int)roll(&c, 4);
                        lo[1] = (int)roll(&c, 8);      hi[1] = lo[1] + 3 + (int)roll(&c, 3);
                        lo[axis] = sign > 0 ? 14 : -out_by;
                        hi[axis] = sign > 0 ? 14 + out_by : 0;
                        put_box_but(&c, lo, hi, b, 0.80f + 0.05f * (float)roll(&c, 8), SIDE(axis, sign < 0));
                    } else if (!solid_look(g, x, y - 1, z) && !solid_look(g, o[0], y - 1, o[2])) {   /* the eaves */
                        for (int n = 0; n < (straw ? 6 : 2) && c.ok; ++n) {
                            if (slate && roll(&c, 3) == 0) continue;
                            const int thick = 1 + (int)roll(&c, 2), hang = straw ? 1 + (int)roll(&c, 6) : 1 + (int)roll(&c, 3);
                            lo[across] = straw ? n * 7 / 3 : n * 7 + (int)roll(&c, 2); hi[across] = lo[across] + (straw ? 1 + (int)roll(&c, 3) : 6);
                            lo[1] = -hang;                                             hi[1] = straw ? 4 : 5;
                            lo[axis] = sign > 0 ? 14 - thick : -1;
                            hi[axis] = sign > 0 ? 15 : thick;
                            put_box(&c, lo, hi, b, 0.70f + 0.07f * (float)roll(&c, 8));
                        }
                    }
                    if (!c.ok) return false;
                }
            }
        }
    return true;
}

static bool shapes(Faces *out, const Lit *l, float size, bool near)
{
    const BlockGrid *g = l->g;
    for (int y = 0; y < g->h; ++y)
        for (int z = 0; z < g->d; ++z) {
            const struct Span span = l->span[y * g->d + z];
            for (int x = span.from; x < span.to; ++x) {
                const int i = (y * g->d + z) * g->w + x;
                const u8 b = g->cell[i];
                if (!has_shape(b) || (!near && l->sky[i] < 9) || y < l->buried) continue;
                const u32 luck = stir((u32)(g->x + x) * 73856093u ^ (u32)(g->y + y) * 19349663u ^ (u32)(g->z + z) * 83492791u);
                const u32 lamp = l->lamp[i];
                Cell c = { out, l, { x, y, z }, size, (u32)(l->sky[i] | 1) << 8 | (lamp ? lamp | 1 : 0) << 12, luck, true };
                switch (b) {
                case BLOCK_CANDLE:  shape_candles(&c); break;
                case BLOCK_FLAME:   shape_flame(&c); break;
                case BLOCK_LANTERN: shape_lantern(&c); break;
                case BLOCK_COBWEB:  shape_cobweb(&c); break;
                case BLOCK_CROP: case BLOCK_CROP_RIPE: shape_crop(&c, b, near); break;
                default: shape_hanging(&c, b, near); break;
                }
                if (!c.ok) return false;
            }
        }
    return true;
}

/* ----------------------------------------------------------------- slopes */

#define STEEPEST 3   /* blocks a roof may rise in one */

static bool roof_at(const BlockGrid *g, int x, int y, int z)
{
    const u8 b = look_of(g, x, y, z);
    return (b >= BLOCK_THATCH && b <= BLOCK_TILE_WORN) || b == BLOCK_TIMBER_DARK || b == BLOCK_TIMBER || b >= MOSS_ON_THATCH;
}

/* Blocks the roof rises from the free cell `at` to its neighbour along
 * `axis`, 0 if there is no slope to fill. */
static int slope_at(const Lit *l, const int at[3], int axis, int sign)
{
    const BlockGrid *g = l->g;
    if (at[0] < 0 || at[1] < 1 || at[2] < 0 || at[0] >= g->w || at[1] >= g->h || at[2] >= g->d) return 0;
    const int i = (at[1] * g->d + at[2]) * g->w + at[0];
    if (g->cell[i] > BLOCK_AIR || l->sky[i] < LIGHT_MAX || !roof_at(g, at[0], at[1] - 1, at[2])) return 0;
    int up[3] = { at[0], at[1], at[2] }, down[3] = { at[0], at[1], at[2] };
    up[axis] += sign;
    down[axis] -= sign;
    if (solid_look(g, down[0], down[1], down[2])) return 0;   /* a gutter between two roofs */
    int rise = 0;
    while (rise <= STEEPEST && roof_at(g, up[0], up[1] + rise, up[2])) ++rise;
    return rise > STEEPEST || solid_look(g, up[0], up[1] + rise, up[2]) ? 0 : rise;
}

/* A slow noise, 0..1, on a grid `wide` blocks across. */
static float slow(int x, int z, int wide, u32 salt)
{
    const int cx = (x + 65536) / wide, cz = (z + 65536) / wide;
    float tx = (float)((x + 65536) % wide) / (float)wide, tz = (float)((z + 65536) % wide) / (float)wide, c[4];
    tx *= tx * (3.0f - 2.0f * tx);
    tz *= tz * (3.0f - 2.0f * tz);
    for (int i = 0; i < 4; ++i) c[i] = (float)(stir((u32)(cx + (i & 1)) * 73856093u ^ (u32)(cz + (i >> 1)) * 19349663u ^ salt) & 1023u) / 1023.0f;
    return Lerp(Lerp(c[0], c[1], tx), Lerp(c[2], c[3], tx), tz);
}

/* Rafters give way: the small blocks the roof swells above its stairs here. */
static int swell_at(const BlockGrid *g, const int at[3])
{
    return (int)(7.0f * slow(g->x + at[0], g->z + at[2], 9, 11u) * slow(g->x + at[0], g->z + at[2], 5, 12u) * 1.6f);
}

/* A roof made of whole blocks is a flight of stairs. Every stair gets small
 * steps, `steps` of them, drawn across the whole run of equal ones. */
static bool slope_run(Faces *out, const Lit *l, const int at[3], int axis, int sign, int rise, int run, int steps, float size, const bool open[2])
{
    const BlockGrid *g = l->g;
    const int across = axis ? 0 : 2, i = (at[1] * g->d + at[2]) * g->w + at[0];
    const u8 b = look_of(g, at[0], at[1] - 1, at[2]);
    const u32 lamp = l->lamp[i];
    FaceKey key = b | (axis == 0 && b >= BLOCK_THATCH ? FINE_UPRIGHT : 0) | (u32)LIGHT_MAX << 8 | (lamp ? lamp | 1 : 0) << 12;
    const float x0 = (float)((axis ? g->z : g->x) + at[axis] + (sign < 0)) * size, y0 = (float)(g->y + at[1]) * size;
    const float w0 = (float)((axis ? g->x : g->z) + at[across]) * size, w1 = w0 + (float)run * size;
    const float swell = steps == FINE_PER_BLOCK ? (float)swell_at(g, at) * SMALL * size : 0.0f;
    const float deep = size / (float)steps * (float)sign, tall = size * (float)rise / (float)steps;
    Vector3 tread = { 0, 1, 0 }, riser = { 0 }, slope = { 0, 0.75f, 0 };
    ((float *)&riser)[axis] = (float)-sign;
    ((float *)&slope)[axis] = -0.66f * (float)sign;
    /* tread and riser nearly alike, or fine steps would flicker from afar */
    const Color light = face_color(key, slope, 0), dark = { (u8)(light.r * 9 / 10), (u8)(light.g * 9 / 10), (u8)(light.b * 9 / 10), light.a };
    const bool flip = (axis == 0) == (sign > 0);
    for (int s = 0; s < steps; ++s) {
        const float a = x0 + deep * (float)s, e = a + deep, lo = s ? y0 + swell + tall * (float)s : y0, hi = y0 + swell + tall * (float)(s + 1);
        const float shape[5][4][3] = {   /* along the slope, up, across */
            { { a, lo, w0 }, { a, lo, w1 }, { a, hi, w1 }, { a, hi, w0 } },
            { { a, hi, w0 }, { a, hi, w1 }, { e, hi, w1 }, { e, hi, w0 } },
            { { a, y0, w0 }, { a, hi, w0 }, { e, hi, w0 }, { e, y0, w0 } },
            { { a, y0, w1 }, { e, y0, w1 }, { e, hi, w1 }, { a, hi, w1 } },
            { { e, hi - swell, w1 }, { e, hi - swell, w0 }, { e, hi, w0 }, { e, hi, w1 } },   /* its back, where the ridge is lower */
        };
        for (int q = 0; q < (s == steps - 1 && swell > 0.0f ? 5 : 4); ++q) {
            if ((q == 2 || q == 3) && !open[q - 2]) continue;
            if (!faces_room(out)) return false;
            Vector3 p[4], normal = q == 0 ? riser : tread;
            if (q == 4) normal = Vector3Negate(riser);
            else if (q >= 2) { normal = (Vector3){ 0 }; ((float *)&normal)[across] = q == 2 ? -1.0f : 1.0f; }
            for (int k = 0; k < 4; ++k) {
                const float *from = shape[q][flip ? k : 3 - k];
                float *to = (float *)&p[k];
                to[axis] = from[0]; to[1] = from[1]; to[across] = from[2];
            }
            put_quad(out, p, normal, q == 1 ? light : dark, sky_share(key, slope));
        }
    }
    return true;
}

/* Does the side of a run at `at` show, or does the roof go on beside it just
 * as high, or a wall? `beside`: blocks from `at`, before or past the run. */
static bool end_shows(const Lit *l, const int at[3], int axis, int sign, int rise, int beside, int steps)
{
    const BlockGrid *g = l->g;
    const int across = axis ? 0 : 2;
    int next[3] = { at[0], at[1], at[2] };
    next[across] += beside;
    const int swell = steps == FINE_PER_BLOCK ? swell_at(g, at) : 0;
    if (slope_at(l, next, axis, sign) == rise) return steps == FINE_PER_BLOCK && swell_at(g, next) < swell;
    for (int y = 0; y < rise + (swell > 0); ++y) if (!solid_look(g, next[0], next[1] + y, next[2])) return true;
    return false;
}

static bool slopes(Faces *out, const Lit *l, int steps, float size)
{
    const BlockGrid *g = l->g;
    for (int axis = 0; axis < 3; axis += 2)
        for (int sign = -1; sign <= 1; sign += 2) {
            const int across = axis ? 0 : 2, length = axis ? g->w : g->d, others = axis ? g->d : g->w;
            for (int y = BUILD_CELLAR; y < g->h; ++y)
                for (int o = 0; o < others; ++o)
                    for (int from = 0; from < length; ) {
                        int at[3] = { 0, y, 0 };
                        at[axis] = o;
                        at[across] = from;
                        if (!section_shows(l, at[0], y - 1, at[2])) { from = (from | (SECTION - 1)) + 1; continue; }   /* no roof below */
                        const int rise = slope_at(l, at, axis, sign);
                        int run = 1, next[3] = { at[0], y, at[2] };
                        const int i = (y * g->d + at[2]) * g->w + at[0], step = axis ? 1 : g->w;
                        while (rise && from + run < length) {
                            next[across] = from + run;
                            if (slope_at(l, next, axis, sign) != rise || (steps == FINE_PER_BLOCK && swell_at(g, next) != swell_at(g, at)) || g->cell[i + run * step - l->dy] != g->cell[i - l->dy] ||
                                l->lamp[i + run * step] != l->lamp[i]) break;
                            ++run;
                        }
                        const bool open[2] = { rise && end_shows(l, at, axis, sign, rise, -1, steps), rise && end_shows(l, at, axis, sign, rise, run, steps) };
                        if (rise && !slope_run(out, l, at, axis, sign, rise, run, steps, size, open)) return false;
                        from += run;
                    }
        }
    return true;
}

/* Every 2 x 2 x 2 blocks become the one most seen from outside. */
static bool halve(const BlockGrid *g, BlockGrid *out)
{
    i32 x0 = g->x & ~1, y0 = g->y & ~1, z0 = g->z & ~1;
    *out = (BlockGrid){ x0 / 2, y0 / 2, z0 / 2, (g->w + 3) / 2, (g->h + 3) / 2, (g->d + 3) / 2, NULL };
    out->cell = calloc((size_t)out->w * (size_t)out->h * (size_t)out->d, 1);
    if (!out->cell) return false;
    for (i32 y = 0; y < out->h; ++y)
        for (i32 z = 0; z < out->d; ++z)
            for (i32 x = 0; x < out->w; ++x) {
                u8 pick = BLOCK_NONE;
                int solid = 0;
                for (int k = 0; k < 8; ++k) {
                    u8 b = block_grid_at(g, x * 2 + (k & 1) - (g->x - x0), y * 2 + (k >> 2) - (g->y - y0), z * 2 + (k >> 1 & 1) - (g->z - z0));
                    if (is_clear(b)) continue;
                    solid++;
                    if (b == BLOCK_GLASS || b == BLOCK_GLASS_LIT || (pick != BLOCK_GLASS && pick != BLOCK_GLASS_LIT)) pick = b;
                }
                out->cell[(y * out->d + z) * out->w + x] = solid >= 3 ? pick : BLOCK_NONE;
            }
    return true;
}

Mesh block_mesh(const BlockGrid *grid, BlockDetail detail, bool on_ground)
{
    const bool coarse = detail == BLOCKS_FAR;
    Mesh mesh = { 0 };
    BlockGrid half = { 0 };
    float size = fx_to_float(WORLD_BLOCK);
    if (coarse) {
        if (!halve(grid, &half)) return mesh;
        grid = &half;
        size *= 2.0f;
    }
    Lit l = { .g = grid, .coarse = coarse, .buried = (BUILD_CELLAR - 5) / (coarse ? 2 : 1), .foot = on_ground && !coarse, .dx = 1, .dz = grid->w, .dy = grid->w * grid->d };
    Faces f = { 0 };
    bool ok = work_out_light(&l) && find_spans(&l) && find_sections(&l);
    for (int axis = 0; axis < 3 && ok; ++axis)
        for (int sign = -1; sign <= 1 && ok; sign += 2) ok = sweep(&f, &l, (Face){ axis, sign }, size, detail != BLOCKS_ALL);
    if (!coarse) ok = ok && shapes(&f, &l, size, detail == BLOCKS_ALL) && (detail != BLOCKS_ALL || wear(&f, &l, size)) && slopes(&f, &l, detail == BLOCKS_ALL ? FINE_PER_BLOCK : 4, size);
    free(l.sky);
    free(l.lamp);
    free(l.span);
    free(l.section);
    free(half.cell);
    if (!ok || f.count == 0) {
        free(f.pos); free(f.normal); free(f.sky); free(f.color);
        return mesh;
    }
    mesh.vertexCount = f.count;
    mesh.triangleCount = f.count / 3;
    mesh.vertices = f.pos;
    mesh.normals = f.normal;
    mesh.colors = f.color;
    mesh.texcoords = f.sky;
    return mesh;
}
