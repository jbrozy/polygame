#include "mage_gear.h"
#include "voxel.h"
#include "../sim/armor.h"
#include "../sim/relics.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>
#include <string.h>

/* Model space: metres, y up, the mage looks along +z, his left is +x. */

/* ------------------------------------------------------------ the bare body
 * Triangle ranges of tools/gen_character_assets.py, the same at every age. */
#define BODY_TRIANGLES 1592

typedef enum BodyPart {
    PART_TROUSERS, PART_BOOT, PART_BOOT_CUFF, PART_ROBE, PART_HEM, PART_LINING, PART_EDGE, PART_MANTLE, PART_MANTLE_HEM,
    PART_CLASP, PART_RUNE, PART_SLEEVE_HEM, PART_HAIR, PART_HAT, PART_HAT_BAND, PART_BUCKLE, PART_SHAFT, PART_CLAW, PART_CRYSTAL,
    PART_OTHER
} BodyPart;

static const struct { short first; unsigned char part; } BODY[] = {
    { 0, PART_TROUSERS }, { 20, PART_BOOT }, { 30, PART_BOOT_CUFF }, { 40, PART_BOOT },
    { 64, PART_TROUSERS }, { 84, PART_BOOT }, { 94, PART_BOOT_CUFF }, { 104, PART_BOOT },
    { 128, PART_ROBE }, { 188, PART_HEM }, { 208, PART_LINING }, { 308, PART_EDGE },
    { 324, PART_ROBE }, { 388, PART_OTHER },
    { 552, PART_MANTLE }, { 592, PART_MANTLE_HEM }, { 612, PART_LINING }, { 672, PART_CLASP }, { 684, PART_RUNE },
    { 700, PART_ROBE }, { 736, PART_SLEEVE_HEM }, { 748, PART_LINING }, { 766, PART_OTHER },
    { 834, PART_ROBE }, { 870, PART_SLEEVE_HEM }, { 882, PART_LINING }, { 900, PART_OTHER },
    { 1200, PART_HAIR }, { 1368, PART_HAT }, { 1404, PART_HAT_BAND }, { 1422, PART_HAT_BAND }, { 1434, PART_HAT },
    { 1464, PART_BUCKLE }, { 1476, PART_SHAFT }, { 1536, PART_CLAW }, { 1572, PART_SHAFT }, { 1584, PART_CRYSTAL },
};
#define SKIRT_FIRST 128
#define SKIRT_END   324

static BodyPart part_of(int triangle)
{
    int i = (int)ARRAY_COUNT(BODY) - 1;
    while (i > 0 && BODY[i].first > triangle) --i;
    return (BodyPart)BODY[i].part;
}

/* -------------------------------------------------------------------- cloth */

typedef enum Stuff {
    STUFF_NONE = 255,     /* as coloured */
    WEAVE_CLOTH = 1, WEAVE_FUR, WEAVE_HIDE, WEAVE_SCALE, WEAVE_FEATHER, WEAVE_BARK, WEAVE_BONE, WEAVE_METAL, WEAVE_RAGS, WEAVE_CAP,
    WEAVE_TRIM_GREEN, WEAVE_TRIM_BLUE, WEAVE_TRIM_VIOLET, WEAVE_LIGHT, WEAVE_WING
} Stuff;

typedef struct Dye { u8 r, g, b, stuff; } Dye;

static const Dye BONE     = { 200, 188, 156, WEAVE_BONE };
static const Dye IRON     = { 98, 98, 104, WEAVE_METAL };
static const Dye SILVER   = { 176, 180, 196, WEAVE_METAL };
static const Dye GILT     = { 176, 134, 62, WEAVE_METAL };
static const Dye LEATHER  = { 92, 62, 40, WEAVE_HIDE };
static const Dye ROPE     = { 150, 124, 82, WEAVE_CLOTH };
static const Dye WOOD     = { 96, 70, 46, WEAVE_BARK };
static const Dye LEAF     = { 88, 108, 46, WEAVE_RAGS };
static const Dye INSIDE   = { 34, 26, 36, STUFF_NONE };

static const Dye TRIM[RARITY_COUNT] = { { 78, 112, 56, WEAVE_TRIM_GREEN }, { 50, 82, 142, WEAVE_TRIM_BLUE }, { 108, 58, 148, WEAVE_TRIM_VIOLET } };
static const Dye GEM[RARITY_COUNT]  = { { 112, 200, 100, WEAVE_LIGHT }, { 96, 160, 240, WEAVE_LIGHT }, { 184, 112, 238, WEAVE_LIGHT } };

/* The materials of a set, worn or not in full. */
typedef struct Cloth {
    Dye robe, mantle, boots;
    Dye light;                  /* the runes on the back and what glows on it */
} Cloth;

static const Cloth SET_CLOTH[ARMOR_SET_COUNT] = {
    [ARMOR_NONE]       = { { 74, 54, 78, WEAVE_CLOTH },  { 48, 38, 54, WEAVE_CLOTH },     { 88, 62, 42, WEAVE_HIDE },     { 120, 255, 140, WEAVE_LIGHT } },
    [ARMOR_WOLFPELT]   = { { 84, 68, 52, WEAVE_CLOTH },  { 116, 108, 98, WEAVE_FUR },     { 98, 90, 80, WEAVE_FUR },      { 214, 190, 130, WEAVE_LIGHT } },
    [ARMOR_BONEWARDEN] = { { 70, 65, 58, WEAVE_RAGS },   { 46, 43, 42, WEAVE_CLOTH },     { 62, 54, 46, WEAVE_HIDE },     { 150, 255, 170, WEAVE_LIGHT } },
    [ARMOR_WISPWEAVE]  = { { 56, 84, 92, WEAVE_CLOTH },  { 38, 58, 70, WEAVE_CLOTH },     { 52, 66, 72, WEAVE_HIDE },     { 160, 244, 232, WEAVE_LIGHT } },
    [ARMOR_TROLLHIDE]  = { { 76, 78, 58, WEAVE_CLOTH },  { 92, 100, 74, WEAVE_HIDE },     { 78, 76, 58, WEAVE_HIDE },     { 190, 210, 120, WEAVE_LIGHT } },
    [ARMOR_ROTWEAVE]   = { { 68, 72, 44, WEAVE_RAGS },   { 50, 54, 36, WEAVE_RAGS },      { 58, 52, 38, WEAVE_HIDE },     { 196, 214, 70, WEAVE_LIGHT } },
    [ARMOR_HEXSILVER]  = { { 58, 50, 80, WEAVE_CLOTH },  { 40, 36, 58, WEAVE_CLOTH },     { 60, 56, 70, WEAVE_HIDE },     { 196, 150, 255, WEAVE_LIGHT } },
    [ARMOR_HOLLOW]     = { { 38, 34, 46, WEAVE_CLOTH },  { 26, 24, 32, WEAVE_RAGS },      { 42, 40, 48, WEAVE_METAL },    { 170, 208, 255, WEAVE_LIGHT } },
    [ARMOR_WYRMSCALE]  = { { 40, 70, 74, WEAVE_CLOTH },  { 48, 92, 90, WEAVE_SCALE },     { 46, 84, 84, WEAVE_SCALE },    { 130, 240, 200, WEAVE_LIGHT } },
    [ARMOR_ROTMOTHER]  = { { 96, 84, 68, WEAVE_RAGS },   { 84, 48, 46, WEAVE_RAGS },      { 70, 58, 46, WEAVE_RAGS },     { 178, 236, 96, WEAVE_LIGHT } },
    [ARMOR_STORMCRONE] = { { 46, 48, 62, WEAVE_CLOTH },  { 36, 38, 52, WEAVE_FEATHER },   { 44, 44, 54, WEAVE_FEATHER },  { 150, 180, 255, WEAVE_LIGHT } },
    [ARMOR_ELDERBARK]  = { { 74, 66, 44, WEAVE_RAGS },   { 88, 66, 44, WEAVE_BARK },      { 84, 62, 42, WEAVE_BARK },     { 255, 176, 84, WEAVE_LIGHT } },
};

/* Relic garments dye themselves; all others that belong to no set stay plain. */
static Cloth cloth_of(const MageGarment *g)
{
    Cloth c = SET_CLOTH[g->armor < ARMOR_SET_COUNT ? g->armor : 0];
    if (!g->armor) c.light = GEM[g->rarity];
    switch (g->relic) {
    case RELIC_PYREKEEPER_SHROUD:
        c.robe = (Dye){ 66, 38, 32, WEAVE_RAGS }; c.mantle = (Dye){ 38, 30, 30, WEAVE_RAGS }; c.light = (Dye){ 255, 138, 48, WEAVE_LIGHT }; break;
    case RELIC_GRAVEWARDEN_SHROUD:
        c.robe = (Dye){ 74, 78, 72, WEAVE_RAGS }; c.mantle = (Dye){ 48, 54, 50, WEAVE_RAGS }; c.light = (Dye){ 140, 255, 160, WEAVE_LIGHT }; break;
    case RELIC_TOLLING_HOOD:       c.mantle = (Dye){ 58, 48, 38, WEAVE_CLOTH }; break;
    case RELIC_CROWN_OF_SPLINTERS: c.mantle = (Dye){ 44, 42, 62, WEAVE_CLOTH }; break;
    case RELIC_SHADOWSTRIDE:       c.boots = (Dye){ 34, 28, 44, WEAVE_CLOTH }; c.light = (Dye){ 176, 110, 255, WEAVE_LIGHT }; break;
    case RELIC_STILLWATER:         c.boots = (Dye){ 46, 74, 82, WEAVE_HIDE };  c.light = (Dye){ 130, 220, 240, WEAVE_LIGHT }; break;
    default: break;
    }
    return c;
}

/* ------------------------------------------------------------------- bones */

typedef enum Bone {
    B_HIPS, B_CHEST, B_HEAD, B_HAT_1, B_HAT_2, B_UPPER_L, B_UPPER_R, B_FORE_L, B_FORE_R, B_HAND_L,
    B_SHIN_L, B_SHIN_R, B_FOOT_L, B_FOOT_R, B_STAFF, B_STAFF_TIP, B_SKIRT_1, B_SKIRT_2 = B_SKIRT_1 + 8, B_COUNT = B_SKIRT_2 + 8
} Bone;

static const char *const BONE_NAMES[B_SKIRT_1] = {
    "hips", "chest", "head", "hat_1", "hat_2", "upperarm.L", "upperarm.R", "forearm.L", "forearm.R", "hand.L",
    "shin.L", "shin.R", "foot.L", "foot.R", "staff", "staff_tip",
};

/* What a point hangs on; the weights need not add up to one. */
typedef struct Hang { float of[B_COUNT]; } Hang;

static Hang hang(Bone b)
{
    Hang h = { 0 };
    h.of[b] = 1.0f;
    return h;
}

static Hang hang_both(Bone a, Bone b, float share_of_b)
{
    Hang h = { 0 };
    h.of[a] = 1.0f - share_of_b;
    h.of[b] += share_of_b;
    return h;
}

static float curve(float x, const float (*p)[2], int n)
{
    if (x <= p[0][0]) return p[0][1];
    for (int i = 1; i < n; ++i)
        if (x <= p[i][0]) return Lerp(p[i - 1][1], p[i][1], (x - p[i - 1][0]) / (p[i][0] - p[i - 1][0]));
    return p[n - 1][1];
}

/* Degrees around the body: 0 is the front, 90 the mage's left. */
static Vector3 around(float deg, float rx, float rz, float y)
{
    return (Vector3){ sinf(deg * DEG2RAD) * rx, y, cosf(deg * DEG2RAD) * rz - 0.01f };
}

/* A point on the robe below the belt, `out` metres in front of the cloth. */
static Vector3 on_skirt(float deg, float y, float out)
{
    static const float RX[5][2] = { { 0.1f, 0.35f }, { 0.45f, 0.29f }, { 0.6f, 0.265f }, { 0.85f, 0.2f }, { 1.02f, 0.165f } };
    static const float RZ[5][2] = { { 0.1f, 0.34f }, { 0.45f, 0.285f }, { 0.6f, 0.262f }, { 0.85f, 0.18f }, { 1.02f, 0.135f } };
    return around(deg, curve(y, RX, 5) * 1.04f + out, curve(y, RZ, 5) * 1.04f + out, y);
}

static Hang hang_skirt(float deg, float y)
{
    if (y > 0.97f) return hang(B_HIPS);
    Hang h = { 0 };
    float x = Clamp((deg - 22.5f) / 45.0f, 0.0f, 7.0f);
    int i = (int)fminf(x, 6.0f);
    float f = x - (float)i, low = Clamp((0.68f - y) / 0.2f, 0.0f, 1.0f), hip = Clamp((y - 0.78f) / 0.19f, 0.0f, 1.0f);
    h.of[B_HIPS] = hip;
    for (int k = 0; k < 2; ++k) {
        float w = (1.0f - hip) * (k ? f : 1.0f - f);
        h.of[B_SKIRT_1 + i + k] = w * (1.0f - low);
        h.of[B_SKIRT_2 + i + k] = w * low;
    }
    return h;
}

/* A point on the mantle, y 1.26 .. 1.5. */
static Vector3 on_mantle(float deg, float y, float out)
{
    static const float RX[4][2] = { { 1.265f, 0.295f }, { 1.31f, 0.285f }, { 1.43f, 0.222f }, { 1.505f, 0.1f } };
    static const float RZ[4][2] = { { 1.265f, 0.216f }, { 1.31f, 0.208f }, { 1.43f, 0.162f }, { 1.505f, 0.095f } };
    return around(deg, curve(y, RX, 4) + out, curve(y, RZ, 4) + out, y);
}

static Hang hang_mantle(float deg)
{
    float s = sinf(deg * DEG2RAD);
    return hang_both(B_CHEST, s > 0.0f ? B_UPPER_L : B_UPPER_R, Clamp((fabsf(s) - 0.6f) / 0.4f, 0.0f, 1.0f) * 0.55f);
}

/* ------------------------------------------------------------------ sewing */

typedef struct Corner { Vector3 at; Hang on; } Corner;

typedef struct Tailor {
    float         *pos, *normal, *weight;
    unsigned char *color, *bone;
    int            count, cap;          /* vertices */
    int            bones[B_COUNT];
    bool           failed;
} Tailor;

static bool room(Tailor *t, int vertices)
{
    if (t->count + vertices <= t->cap) return !t->failed;
    int cap = PG_MAX(t->cap * 2, t->count + vertices);
    float *pos = realloc(t->pos, (size_t)cap * 3 * sizeof(float));
    if (pos) t->pos = pos;
    float *normal = realloc(t->normal, (size_t)cap * 3 * sizeof(float));
    if (normal) t->normal = normal;
    float *weight = realloc(t->weight, (size_t)cap * 4 * sizeof(float));
    if (weight) t->weight = weight;
    unsigned char *color = realloc(t->color, (size_t)cap * 4);
    if (color) t->color = color;
    unsigned char *bone = realloc(t->bone, (size_t)cap * 4);
    if (bone) t->bone = bone;
    if (!pos || !normal || !weight || !color || !bone) { t->failed = true; return false; }
    t->cap = cap;
    return !t->failed;
}

static Vector3 dye_color(Dye d) { return (Vector3){ (float)d.r, (float)d.g, (float)d.b }; }

static void put_color(unsigned char *to, Vector3 c, u8 stuff)
{
    to[0] = (unsigned char)Clamp(c.x, 0.0f, 255.0f);
    to[1] = (unsigned char)Clamp(c.y, 0.0f, 255.0f);
    to[2] = (unsigned char)Clamp(c.z, 0.0f, 255.0f);
    to[3] = stuff;
}

/* The four strongest bones, as shares. */
static void put_hang(const Tailor *t, const Hang *h, unsigned char *bone, float *weight)
{
    float left[B_COUNT], all = 0.0f;
    memcpy(left, h->of, sizeof left);
    for (int k = 0; k < 4; ++k) {
        int best = 0;
        for (int b = 1; b < B_COUNT; ++b) if (left[b] > left[best]) best = b;
        bone[k] = (unsigned char)t->bones[best];
        weight[k] = left[best];
        all += left[best];
        left[best] = 0.0f;
    }
    for (int k = 0; k < 4; ++k) weight[k] = all > 0.0f ? weight[k] / all : (k == 0 ? 1.0f : 0.0f);
}

/* The light baked into the body's own colours (bake() in the generator). */
static float daylight(Vector3 n)
{
    const Vector3 key = { -0.408f, 0.816f, 0.357f };
    return (0.7f + 0.28f * n.y + 0.2f * fmaxf(0.0f, Vector3DotProduct(n, key))) * 0.9f;
}

/* A triangle that faces away from `inside`. */
static void sew(Tailor *t, const Corner *a, const Corner *b, const Corner *c, Vector3 inside, Dye dye)
{
    Vector3 n = Vector3CrossProduct(Vector3Subtract(b->at, a->at), Vector3Subtract(c->at, a->at));
    if (Vector3Length(n) < 1e-9f || !room(t, 3)) return;
    n = Vector3Normalize(n);
    Vector3 middle = Vector3Scale(Vector3Add(a->at, Vector3Add(b->at, c->at)), 1.0f / 3.0f);
    if (Vector3DotProduct(n, Vector3Subtract(middle, inside)) < 0.0f) {
        const Corner *swap = b;
        b = c;
        c = swap;
        n = Vector3Negate(n);
    }
    const Corner *corner[3] = { a, b, c };
    Vector3 color = Vector3Scale(dye_color(dye), dye.stuff == WEAVE_LIGHT ? 1.0f : daylight(n));
    for (int k = 0; k < 3; ++k) {
        int v = t->count++;
        memcpy(&t->pos[v * 3], &corner[k]->at, 3 * sizeof(float));
        memcpy(&t->normal[v * 3], &n, 3 * sizeof(float));
        put_color(&t->color[v * 4], color, dye.stuff);
        put_hang(t, &corner[k]->on, &t->bone[v * 4], &t->weight[v * 4]);
    }
}

static void sew_quad(Tailor *t, const Corner q[4], Vector3 inside, Dye dye)
{
    sew(t, &q[0], &q[1], &q[2], inside, dye);
    sew(t, &q[0], &q[2], &q[3], inside, dye);
}

/* Any unit vector across `d`. */
static Vector3 across(Vector3 d)
{
    return Vector3Normalize(Vector3CrossProduct(d, fabsf(d.y) < 0.9f ? (Vector3){ 0, 1, 0 } : (Vector3){ 0, 0, 1 }));
}

#define TUBE_SIDES 6

/* A closed tube through n points; a radius of 0 at an end makes a point. */
typedef struct Bead { Vector3 at; float r; Hang on; } Bead;
static void tube(Tailor *t, const Bead *p, int n, Dye dye)
{
    Corner ring[2][TUBE_SIDES];
    Vector3 u = { 0 };
    for (int i = 0; i < n; ++i) {
        Vector3 d = Vector3Normalize(Vector3Subtract(p[i + 1 < n ? i + 1 : i].at, p[i > 0 ? i - 1 : 0].at));
        u = i == 0 ? across(d) : Vector3Normalize(Vector3Subtract(u, Vector3Scale(d, Vector3DotProduct(u, d))));
        Vector3 v = Vector3CrossProduct(d, u);
        for (int k = 0; k < TUBE_SIDES; ++k) {
            float a = 2.0f * PI * (float)k / TUBE_SIDES;
            Vector3 out = Vector3Add(Vector3Scale(u, cosf(a) * p[i].r), Vector3Scale(v, sinf(a) * p[i].r));
            ring[1][k] = (Corner){ Vector3Add(p[i].at, out), p[i].on };
        }
        if (i > 0) {
            Vector3 inside = Vector3Lerp(p[i - 1].at, p[i].at, 0.5f);
            for (int k = 0; k < TUBE_SIDES; ++k) {
                int j = (k + 1) % TUBE_SIDES;
                sew_quad(t, (Corner[4]){ ring[0][k], ring[0][j], ring[1][j], ring[1][k] }, inside, dye);
            }
        }
        if ((i == 0 || i == n - 1) && p[i].r > 0.0f) {
            Vector3 inside = p[i == 0 ? 1 : n - 2].at;
            Corner middle = { p[i].at, p[i].on };
            for (int k = 0; k < TUBE_SIDES; ++k) sew(t, &ring[1][k], &ring[1][(k + 1) % TUBE_SIDES], &middle, inside, dye);
        }
        memcpy(ring[0], ring[1], sizeof ring[0]);
    }
}

static void spike(Tailor *t, Vector3 from, Vector3 to, float r, Hang on, Dye dye)
{
    tube(t, (Bead[2]){ { from, r, on }, { to, 0.0f, on } }, 2, dye);
}

/* A horn: bends from `from` over `by` to `to`. */
static void horn(Tailor *t, Vector3 from, Vector3 by, Vector3 to, float r, Hang on, Dye dye)
{
    tube(t, (Bead[3]){ { from, r, on }, { by, r * 0.75f, on }, { to, r * 0.15f, on } }, 3, dye);
}

static void rod(Tailor *t, Vector3 from, Vector3 to, float r, Hang on, Dye dye)
{
    tube(t, (Bead[2]){ { from, r, on }, { to, r, on } }, 2, dye);
}

/* Eight faces around a point: gems, bottles, hearts. */
static void lump(Tailor *t, Vector3 at, Vector3 r, Hang on, Dye dye)
{
    const Corner top = { { at.x, at.y + r.y, at.z }, on }, low = { { at.x, at.y - r.y, at.z }, on };
    for (int k = 0; k < 8; ++k) {
        float a = 2.0f * PI * (float)k / 8.0f, b = 2.0f * PI * (float)(k + 1) / 8.0f;
        for (int half = -1; half <= 1; half += 2) {
            const float y = at.y + (float)half * r.y * 0.5f;
            Corner p = { { at.x + cosf(a) * r.x, y, at.z + sinf(a) * r.z }, on }, q = { { at.x + cosf(b) * r.x, y, at.z + sinf(b) * r.z }, on };
            sew(t, &p, &q, half > 0 ? &top : &low, at, dye);
            if (half < 0) sew_quad(t, (Corner[4]){ p, q, { { q.at.x, at.y + r.y * 0.5f, q.at.z }, on }, { { p.at.x, at.y + r.y * 0.5f, p.at.z }, on } }, at, dye);
        }
    }
}

static void ball(Tailor *t, Vector3 at, float r, Hang on, Dye dye) { lump(t, at, (Vector3){ r, r, r }, on, dye); }

/* A box turned about the vertical so that its front looks to `deg`. */
static void box(Tailor *t, Vector3 at, Vector3 size, float deg, Hang on, Dye dye)
{
    Vector3 x = Vector3Scale((Vector3){ cosf(deg * DEG2RAD), 0, -sinf(deg * DEG2RAD) }, size.x * 0.5f);
    Vector3 z = Vector3Scale((Vector3){ sinf(deg * DEG2RAD), 0, cosf(deg * DEG2RAD) }, size.z * 0.5f);
    Corner c[8];
    for (int i = 0; i < 8; ++i) {
        Vector3 p = Vector3Add(at, Vector3Add(Vector3Scale(x, i & 1 ? 1.0f : -1.0f), Vector3Scale(z, i & 4 ? 1.0f : -1.0f)));
        p.y += (i & 2 ? 0.5f : -0.5f) * size.y;
        c[i] = (Corner){ p, on };
    }
    static const int SIDE[6][4] = { { 0, 1, 3, 2 }, { 4, 5, 7, 6 }, { 0, 2, 6, 4 }, { 1, 3, 7, 5 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 } };
    for (int f = 0; f < 6; ++f) sew_quad(t, (Corner[4]){ c[SIDE[f][0]], c[SIDE[f][1]], c[SIDE[f][2]], c[SIDE[f][3]] }, at, dye);
}

/* A thin leaf seen from both sides: feathers, fins, tatters, wings. */
static void leaf(Tailor *t, const Corner q[4], Dye dye)
{
    Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(q[2].at, q[0].at), Vector3Subtract(q[3].at, q[1].at)));
    Vector3 middle = Vector3Scale(Vector3Add(Vector3Add(q[0].at, q[1].at), Vector3Add(q[2].at, q[3].at)), 0.25f);
    sew_quad(t, q, Vector3Subtract(middle, n), dye);
    sew_quad(t, q, Vector3Add(middle, n), dye);
}

/* A leaf that starts at `from`, is widest in the middle and ends in a point. */
static void blade(Tailor *t, Vector3 from, Vector3 to, Vector3 side, float width, Hang root, Hang tip, Dye dye)
{
    Vector3 w = Vector3Scale(Vector3Normalize(side), width * 0.5f), m = Vector3Lerp(from, to, 0.45f);
    Hang half = { 0 };
    for (int b = 0; b < B_COUNT; ++b) half.of[b] = 0.55f * root.of[b] + 0.45f * tip.of[b];
    leaf(t, (Corner[4]){ { from, root }, { Vector3Add(m, w), half }, { to, tip }, { Vector3Subtract(m, w), half } }, dye);
}

/* A shell around the body: `rows` rings, each open by `gap` degrees to either
 * side of the front, seen from both sides. */
typedef struct Row { float y, rx, front, back, gap, z; Hang on; } Row;
#define SHELL_SIDES 14
static void shell(Tailor *t, const Row *row, int rows, Dye outside, Dye inside_dye, Dye edge)
{
    Corner last[2][SHELL_SIDES + 1], now[2][SHELL_SIDES + 1];
    for (int i = 0; i < rows; ++i) {
        const Row *r = &row[i];
        for (int k = 0; k <= SHELL_SIDES; ++k) {
            float deg = r->gap + (360.0f - 2.0f * r->gap) * (float)k / SHELL_SIDES, c = cosf(deg * DEG2RAD), s = sinf(deg * DEG2RAD);
            for (int in = 0; in < 2; ++in) {
                float d = in ? 0.016f : 0.0f;
                now[in][k] = (Corner){ { s * (r->rx - d), r->y - d * 0.3f, r->z + c * ((c > 0.0f ? r->front : r->back) - d) }, r->on };
            }
        }
        if (i > 0) {
            Vector3 axis = { 0.0f, (row[i - 1].y + r->y) * 0.5f, r->z };
            for (int k = 0; k < SHELL_SIDES; ++k) {
                sew_quad(t, (Corner[4]){ last[0][k], last[0][k + 1], now[0][k + 1], now[0][k] }, axis, k == 0 || k == SHELL_SIDES - 1 ? edge : outside);
                Vector3 m = Vector3Scale(Vector3Add(last[1][k].at, now[1][k + 1].at), 0.5f);   /* faces the axis */
                sew_quad(t, (Corner[4]){ last[1][k], last[1][k + 1], now[1][k + 1], now[1][k] }, Vector3Add(m, Vector3Subtract(m, axis)), inside_dye);
            }
        }
        memcpy(last, now, sizeof last);
    }
}

/* A band of beads or fur around the body. */
static void wreath(Tailor *t, Vector3 (*on)(float deg, float y, float out), Hang (*hold)(float deg, float y), float y, float out, float r,
                   float gap, int n, Dye dye)
{
    Bead p[33];
    n = PG_MIN(n, 32);
    for (int i = 0; i <= n; ++i) {
        float deg = gap + (360.0f - 2.0f * gap) * (float)i / (float)n;
        p[i] = (Bead){ on(deg, y, out), r * (i & 1 ? 1.12f : 0.92f), hold(deg, y) };
    }
    tube(t, p, n + 1, dye);
}

static Hang hold_mantle(float deg, float y) { (void)y; return hang_mantle(deg); }

static Vector3 v3(float x, float y, float z) { return (Vector3){ x, y, z }; }
/* The same on the other side of the body. */
static Vector3 sided(float s, float x, float y, float z) { return (Vector3){ s * x, y, z }; }

/* -------------------------------------------------------------------- head */

/* A hood that leaves the face free and falls onto the mantle. */
static void cowl(Tailor *t, Dye cloth, Dye trim, float fuller)
{
    const float f = fuller;
    const Hang neck = hang_both(B_CHEST, B_HEAD, 0.4f), head = hang(B_HEAD);
    const Row rows[] = {
        { 1.41f, 0.190f + f, 0.150f, 0.195f + f, 20.0f, -0.01f, hang(B_CHEST) },
        { 1.49f, 0.138f + f, 0.128f, 0.165f + f, 32.0f, -0.01f, neck },
        { 1.58f, 0.138f + f, 0.136f, 0.168f + f, 42.0f, -0.01f, head },
        { 1.68f, 0.150f + f, 0.152f, 0.185f + f, 42.0f, -0.01f, head },
        { 1.76f, 0.142f + f, 0.152f, 0.178f + f, 34.0f, -0.01f, head },
        { 1.815f, 0.112f + f, 0.135f, 0.145f + f, 14.0f, -0.012f, head },
        { 1.855f, 0.068f + f, 0.085f, 0.095f + f,  0.0f, -0.02f, head },
        { 1.875f, 0.020f, 0.03f, 0.04f, 0.0f, -0.03f, head },
    };
    const int n = (int)ARRAY_COUNT(rows);
    shell(t, rows, n, cloth, INSIDE, cloth);
    for (int side = -1; side <= 1; side += 2) {   /* a rolled hem around the face */
        Bead hem[7];
        for (int i = 0; i < 7; ++i) {
            const Row *r = &rows[i];
            const float deg = r->gap * (float)side * DEG2RAD;
            hem[i] = (Bead){ { sinf(deg) * r->rx, r->y, r->z + cosf(deg) * r->front }, 0.0125f, r->on };
        }
        tube(t, hem, 7, trim);
    }
}

/* A band around the brow, worn over a hood. */
static void circlet(Tailor *t, float y, float r, Dye dye)
{
    Bead p[17];
    for (int i = 0; i <= 16; ++i) p[i] = (Bead){ v3(sinf((float)i * PI / 8.0f) * 0.148f, y + 0.014f * cosf((float)i * PI / 8.0f), cosf((float)i * PI / 8.0f) * 0.165f - 0.015f), r, hang(B_HEAD) };
    tube(t, p, 17, dye);
}

static Vector3 brow(float deg, float y, float out)
{
    return v3(sinf(deg * DEG2RAD) * (0.148f + out), y, cosf(deg * DEG2RAD) * (0.165f + out) - 0.015f);
}

/* A beast's or a man's skull that looks out over the brow. */
static void skull(Tailor *t, Vector3 at, float size, float deg, Hang on)
{
    const Vector3 ahead = { sinf(deg * DEG2RAD), 0, cosf(deg * DEG2RAD) }, left = { ahead.z, 0, -ahead.x };
    box(t, at, v3(size, size * 0.85f, size), deg, on, BONE);
    box(t, Vector3Add(at, Vector3Add(Vector3Scale(ahead, size * 0.12f), v3(0, -size * 0.55f, 0))), v3(size * 0.62f, size * 0.4f, size * 0.7f), deg, on, BONE);
    for (int s = -1; s <= 1; s += 2)
        box(t, Vector3Add(at, Vector3Add(Vector3Scale(ahead, size * 0.46f), Vector3Add(Vector3Scale(left, size * 0.24f * (float)s), v3(0, -size * 0.08f, 0)))),
            v3(size * 0.26f, size * 0.28f, size * 0.16f), deg, on, (Dye){ 26, 22, 24, STUFF_NONE });
}

static bool wears_cowl(const MageGarment *hood)
{
    return hood->worn && ((hood->armor && hood->armor != ARMOR_HEXSILVER && hood->armor != ARMOR_STORMCRONE) || hood->relic == RELIC_CROWN_OF_SPLINTERS);
}

static void sew_hood(Tailor *t, const MageGarment *g)
{
    const Cloth c = cloth_of(g);
    const Dye trim = TRIM[g->rarity], gem = GEM[g->rarity];
    const Hang head = hang(B_HEAD);
    if (wears_cowl(g)) cowl(t, c.mantle, trim, g->armor == ARMOR_WOLFPELT || g->armor == ARMOR_TROLLHIDE ? 0.012f : 0.0f);
    else ball(t, v3(0, 1.80f, 0.135f), 0.034f, head, gem);

    switch (g->armor) {
    case ARMOR_WOLFPELT: {   /* the wolf looks out over the mage's brow */
        const Dye fur = c.mantle, dark = { 74, 68, 62, WEAVE_FUR };
        box(t, v3(0, 1.88f, 0.06f), v3(0.17f, 0.09f, 0.18f), 0, head, fur);
        box(t, v3(0, 1.862f, 0.19f), v3(0.085f, 0.06f, 0.13f), 0, head, fur);
        box(t, v3(0, 1.88f, 0.255f), v3(0.05f, 0.03f, 0.03f), 0, head, (Dye){ 30, 26, 26, STUFF_NONE });
        for (int s = -1; s <= 1; s += 2) {
            spike(t, sided((float)s, 0.068f, 1.91f, 0.0f), sided((float)s, 0.09f, 2.02f, -0.03f), 0.04f, head, dark);
            box(t, sided((float)s, 0.05f, 1.895f, 0.152f), v3(0.03f, 0.022f, 0.02f), 0, head, gem);
            spike(t, sided((float)s, 0.03f, 1.84f, 0.235f), sided((float)s, 0.03f, 1.79f, 0.24f), 0.012f, head, BONE);
        }
        tube(t, (Bead[4]){ { v3(0, 1.87f, -0.1f), 0.07f, head }, { v3(0, 1.70f, -0.19f), 0.075f, head }, { v3(0, 1.50f, -0.21f), 0.07f, hang(B_CHEST) }, { v3(0, 1.36f, -0.235f), 0.04f, hang(B_CHEST) } }, 4, dark);
    } break;
    case ARMOR_BONEWARDEN:
        skull(t, v3(0, 1.86f, 0.115f), 0.12f, 0, head);
        for (int s = -1; s <= 1; s += 2) {
            horn(t, sided((float)s, 0.075f, 1.86f, 0.04f), sided((float)s, 0.17f, 1.93f, 0.0f), sided((float)s, 0.17f, 2.07f, 0.03f), 0.026f, head, BONE);
            rod(t, sided((float)s, 0.15f, 1.77f, 0.05f), sided((float)s, 0.145f, 1.58f, 0.08f), 0.014f, head, BONE);
        }
        break;
    case ARMOR_WISPWEAVE:   /* a long tip that sways, with a wisp caught in it */
        tube(t, (Bead[4]){ { v3(0, 1.83f, -0.04f), 0.105f, head }, { v3(0, 1.93f, -0.13f), 0.07f, hang_both(B_HEAD, B_HAT_1, 0.8f) },
                           { v3(0, 1.93f, -0.26f), 0.042f, hang(B_HAT_2) }, { v3(0, 1.82f, -0.34f), 0.016f, hang(B_HAT_2) } }, 4, c.mantle);
        ball(t, v3(0, 1.775f, -0.345f), 0.036f, hang(B_HAT_2), c.light);
        for (int i = -2; i <= 2; ++i) ball(t, brow(16.0f * (float)i, 1.80f - 0.006f * (float)(i * i), 0.004f), i ? 0.012f : 0.02f, head, c.light);
        break;
    case ARMOR_TROLLHIDE:
        circlet(t, 1.80f, 0.024f, IRON);
        for (int s = -1; s <= 1; s += 2) horn(t, sided((float)s, 0.13f, 1.79f, 0.08f), sided((float)s, 0.19f, 1.80f, 0.15f), sided((float)s, 0.17f, 1.90f, 0.20f), 0.032f, head, BONE);
        for (int i = 0; i < 5; ++i) spike(t, v3(0, 1.88f - 0.05f * (float)i * (float)i * 0.3f, 0.06f - 0.065f * (float)i), v3(0, 1.95f - 0.05f * (float)i * (float)i * 0.3f, 0.02f - 0.085f * (float)i), 0.022f, head, IRON);
        break;
    case ARMOR_ROTWEAVE:   /* rags over the brow and small caps growing on it */
        for (int i = 0; i < 9; ++i) {
            float deg = -56.0f + 14.0f * (float)i;
            blade(t, brow(deg, 1.80f, 0.01f), brow(deg, 1.70f - 0.03f * (float)(i * 5 % 3), 0.025f), v3(cosf(deg * DEG2RAD), 0, -sinf(deg * DEG2RAD)), 0.045f, head, head, c.mantle);
        }
        for (int i = 0; i < 4; ++i) {
            static const float AT[4][3] = { { 0.10f, 1.86f, 0.02f }, { 0.13f, 1.80f, -0.05f }, { -0.09f, 1.87f, -0.06f }, { 0.03f, 1.90f, -0.02f } };
            rod(t, v3(AT[i][0], AT[i][1] - 0.03f, AT[i][2]), v3(AT[i][0] * 1.15f, AT[i][1] + 0.03f, AT[i][2]), 0.010f, head, BONE);
            lump(t, v3(AT[i][0] * 1.15f, AT[i][1] + 0.045f, AT[i][2]), v3(0.036f, 0.022f, 0.036f), head, c.light);
        }
        break;
    case ARMOR_HEXSILVER:   /* the hat stays, bound in silver, with a moon on it */
        for (int i = 0; i < 9; ++i) {
            float a = (-130.0f + 260.0f * (float)i / 8.0f) * DEG2RAD, b = (-130.0f + 260.0f * (float)(i + 1) / 8.0f) * DEG2RAD;
            if (i < 8) rod(t, v3(cosf(a) * 0.055f, 1.89f + sinf(a) * 0.055f, 0.135f), v3(cosf(b) * 0.055f, 1.89f + sinf(b) * 0.055f, 0.135f), 0.013f, head, SILVER);
        }
        for (int i = 0; i < 8; ++i) {   /* small charms from the brim */
            Vector3 p = around(22.5f + 45.0f * (float)i, 0.285f, 0.30f, 1.735f);
            rod(t, p, v3(p.x, p.y - 0.05f, p.z), 0.007f, head, SILVER);
            ball(t, v3(p.x, p.y - 0.065f, p.z), 0.018f, head, i & 1 ? gem : SILVER);
        }
        break;
    case ARMOR_HOLLOW:   /* the king's crown: tall black iron, broken on one side */
        circlet(t, 1.815f, 0.024f, GILT);
        for (int i = 0; i < 10; ++i) {
            float deg = 36.0f * (float)i, h = i == 3 ? 0.05f : (i & 1 ? 0.13f : 0.21f);
            spike(t, brow(deg, 1.82f, 0.005f), brow(deg, 1.82f + h, 0.045f), 0.026f, head, (Dye){ 74, 68, 74, WEAVE_METAL });
            if (!(i & 1)) ball(t, brow(deg, 1.825f, 0.024f), 0.017f, head, c.light);
        }
        break;
    case ARMOR_WYRMSCALE: {   /* a fin from brow to nape, and gills */
        const Dye fin = { 84, 132, 112, WEAVE_WING };
        static const float CREST[6][3] = { { 1.87f, 0.10f, 0.05f }, { 1.90f, 0.03f, 0.10f }, { 1.90f, -0.05f, 0.13f }, { 1.84f, -0.13f, 0.12f }, { 1.72f, -0.18f, 0.10f }, { 1.58f, -0.19f, 0.06f } };
        for (int i = 0; i < 5; ++i) {
            Vector3 a = v3(0, CREST[i][0] - 0.03f, CREST[i][1]), b = v3(0, CREST[i + 1][0] - 0.03f, CREST[i + 1][1]);
            Vector3 up = Vector3Normalize(v3(0, a.y - 1.66f, a.z)), up2 = Vector3Normalize(v3(0, b.y - 1.66f, b.z));
            leaf(t, (Corner[4]){ { a, head }, { Vector3Add(a, Vector3Scale(up, CREST[i][2] + 0.03f)), head }, { Vector3Add(b, Vector3Scale(up2, CREST[i + 1][2] - 0.01f)), head }, { b, head } }, fin);
            spike(t, a, Vector3Add(a, Vector3Scale(up, CREST[i][2] + 0.05f)), 0.012f, head, BONE);
        }
        for (int s = -1; s <= 1; s += 2)
            for (int i = 0; i < 3; ++i)
                blade(t, sided((float)s, 0.145f, 1.74f - 0.06f * (float)i, -0.01f), sided((float)s, 0.24f, 1.80f - 0.075f * (float)i, -0.10f), v3(0, 1, 0.3f), 0.055f, head, head, fin);
        ball(t, v3(0, 1.80f, 0.155f), 0.022f, head, c.light);
    } break;
    case ARMOR_ROTMOTHER: {   /* he wears the cap of a great toadstool */
        const Dye cap = { 122, 46, 40, WEAVE_CAP }, gills = { 186, 170, 130, WEAVE_CLOTH };
        const Row top[] = {
            { 1.785f, 0.315f, 0.30f, 0.33f, 0, -0.02f, head }, { 1.83f, 0.325f, 0.31f, 0.34f, 0, -0.02f, head }, { 1.90f, 0.27f, 0.26f, 0.29f, 0, -0.025f, head },
            { 1.965f, 0.17f, 0.165f, 0.19f, 0, -0.03f, head }, { 1.995f, 0.04f, 0.04f, 0.05f, 0, -0.035f, head } };
        const Row under[] = { { 1.785f, 0.315f, 0.30f, 0.33f, 0, -0.02f, head }, { 1.80f, 0.14f, 0.15f, 0.16f, 0, -0.02f, head } };
        shell(t, top, 5, cap, gills, cap);
        shell(t, under, 2, gills, gills, gills);
        for (int i = 0; i < 7; ++i) {
            Vector3 p = around(51.4f * (float)i + 15.0f, 0.30f, 0.315f, 1.775f);
            float h = 0.05f + 0.03f * (float)(i % 3);
            rod(t, p, v3(p.x, p.y - h, p.z), 0.007f, head, gills);
            ball(t, v3(p.x, p.y - h, p.z), 0.017f, head, c.light);
        }
    } break;
    case ARMOR_STORMCRONE:   /* the hat bristles with crow feathers */
        for (int i = 0; i < 9; ++i) {
            float deg = 75.0f + 26.0f * (float)i;
            Vector3 from = around(deg, 0.12f, 0.125f, 1.80f), to = around(deg, 0.27f, 0.29f, 1.93f + 0.05f * (float)(i % 3));
            blade(t, from, to, v3(cosf(deg * DEG2RAD), 0, -sinf(deg * DEG2RAD)), 0.075f, head, hang_both(B_HEAD, B_HAT_1, 0.35f), i % 3 == 1 ? (Dye){ 72, 78, 108, WEAVE_FEATHER } : c.mantle);
        }
        break;
    case ARMOR_ELDERBARK:   /* a crown of living branches */
        circlet(t, 1.80f, 0.026f, WOOD);
        for (int s = -1; s <= 1; s += 2) {
            const float x = (float)s;
            horn(t, sided(x, 0.10f, 1.81f, 0.02f), sided(x, 0.21f, 1.93f, -0.02f), sided(x, 0.24f, 2.13f, 0.0f), 0.030f, head, WOOD);
            horn(t, sided(x, 0.19f, 1.90f, -0.01f), sided(x, 0.28f, 1.94f, 0.04f), sided(x, 0.34f, 2.03f, 0.05f), 0.019f, head, WOOD);
            horn(t, sided(x, 0.225f, 2.0f, -0.01f), sided(x, 0.17f, 2.07f, -0.02f), sided(x, 0.15f, 2.15f, -0.01f), 0.015f, head, WOOD);
            ball(t, sided(x, 0.31f, 2.02f, 0.05f), 0.035f, head, LEAF);
            ball(t, sided(x, 0.23f, 2.10f, 0.0f), 0.032f, head, LEAF);
            ball(t, sided(x, 0.12f, 1.85f, -0.06f), 0.04f, head, LEAF);
        }
        box(t, v3(0, 1.83f, 0.145f), v3(0.075f, 0.11f, 0.04f), 0, head, WOOD);
        ball(t, v3(0, 1.835f, 0.165f), 0.022f, head, c.light);
        break;
    default: break;
    }

    if (g->relic == RELIC_TOLLING_HOOD)   /* five bells around the brim */
        for (int i = 0; i < 5; ++i) {
            Vector3 p = around(72.0f * (float)i + 36.0f, 0.27f, 0.285f, 1.735f);
            rod(t, p, v3(p.x, p.y - 0.04f, p.z), 0.007f, head, ROPE);
            tube(t, (Bead[3]){ { v3(p.x, p.y - 0.035f, p.z), 0.014f, head }, { v3(p.x, p.y - 0.06f, p.z), 0.026f, head }, { v3(p.x, p.y - 0.10f, p.z), 0.038f, head } }, 3, GILT);
            ball(t, v3(p.x, p.y - 0.11f, p.z), 0.013f, head, gem);
        }
    if (g->relic == RELIC_CROWN_OF_SPLINTERS)   /* shards that float around the head */
        for (int i = 0; i < 9; ++i) {
            float deg = 40.0f * (float)i, lift = 0.03f * (float)(i % 3);
            lump(t, brow(deg, 1.90f + lift, 0.06f), v3(0.02f, 0.06f + lift * 0.5f, 0.02f), head, i % 3 == 0 ? (Dye){ 232, 226, 255, WEAVE_LIGHT } : gem);
        }
}

/* -------------------------------------------------------------------- robe */

static void sew_robe(Tailor *t, const MageGarment *g)
{
    const Cloth c = cloth_of(g);
    const Dye trim = TRIM[g->rarity], gem = GEM[g->rarity];
    const Hang chest = hang(B_CHEST);
    for (int side = -1; side <= 1; side += 2) {
        const float s = (float)side;
        const Hang arm = hang_both(B_CHEST, side > 0 ? B_UPPER_L : B_UPPER_R, 0.55f);
        const Vector3 top = sided(s, 0.20f, 1.44f, -0.01f);
        switch (g->armor) {
        case ARMOR_NONE:   /* found gear: a plain buckle on each shoulder */
            lump(t, sided(s, 0.205f, 1.42f, 0.0f), v3(0.055f, 0.035f, 0.075f), arm, LEATHER);
            ball(t, sided(s, 0.225f, 1.445f, 0.0f), 0.022f, arm, gem);
            break;
        case ARMOR_WOLFPELT:
            lump(t, sided(s, 0.21f, 1.42f, -0.01f), v3(0.115f, 0.075f, 0.135f), arm, c.mantle);
            break;
        case ARMOR_BONEWARDEN:   /* a skull on each shoulder, ribs around the chest */
            skull(t, sided(s, 0.245f, 1.455f, 0.0f), 0.115f, s * 70.0f, arm);
            for (int i = 0; i < 3; ++i) {
                float y = 1.385f - 0.06f * (float)i;
                horn(t, on_mantle(180.0f - s * 6.0f, y, 0.025f), on_mantle(180.0f - s * 42.0f, y - 0.005f, 0.035f), on_mantle(180.0f - s * 82.0f, y - 0.05f, 0.022f), 0.019f, chest, BONE);
                horn(t, on_mantle(s * 14.0f, y, 0.02f), on_mantle(s * 38.0f, y, 0.03f), on_mantle(s * 66.0f, y - 0.03f, 0.02f), 0.016f, chest, BONE);
            }
            break;
        case ARMOR_WISPWEAVE:   /* light sewn into the cloth, and veils from the shoulders */
            for (int i = 0; i < 3; ++i) {
                float deg = 180.0f - s * (22.0f + 26.0f * (float)i);
                rod(t, on_mantle(deg, 1.45f, 0.012f), on_mantle(deg, 1.29f, 0.014f), 0.008f, hang_mantle(deg), c.light);
                blade(t, on_mantle(deg, 1.29f, 0.012f), on_skirt(deg, 0.86f - 0.07f * (float)(i % 2), 0.075f), v3(1, 0, 0), 0.085f, chest, hang_skirt(deg, 0.8f), c.robe);
                ball(t, on_skirt(deg, 0.83f - 0.07f * (float)(i % 2), 0.075f), 0.017f, hang_skirt(deg, 0.8f), c.light);
            }
            break;
        case ARMOR_TROLLHIDE:   /* iron plates with studs */
            for (int i = 0; i < 3; ++i)
                lump(t, sided(s, 0.205f + 0.045f * (float)i, 1.455f - 0.052f * (float)i, -0.01f), v3(0.085f, 0.045f, 0.125f), arm, i & 1 ? c.mantle : IRON);
            spike(t, sided(s, 0.23f, 1.47f, -0.01f), sided(s, 0.29f, 1.57f, -0.01f), 0.028f, arm, IRON);
            break;
        case ARMOR_ROTWEAVE:
            for (int i = 0; i < 6; ++i) {
                float deg = 180.0f - s * (8.0f + 27.0f * (float)i);
                blade(t, on_mantle(deg, 1.30f, 0.01f), on_mantle(deg, 1.30f - 0.11f - 0.05f * (float)(i * 3 % 4), 0.02f), v3(cosf(deg * DEG2RAD), 0, -sinf(deg * DEG2RAD)), 0.09f, hang_mantle(deg), hang_mantle(deg), c.mantle);
            }
            for (int i = 0; i < 3; ++i) ball(t, on_mantle(180.0f - s * (35.0f + 24.0f * (float)i), 1.42f - 0.035f * (float)i, 0.012f), 0.028f - 0.004f * (float)i, arm, c.light);
            break;
        case ARMOR_HEXSILVER:   /* crescents on the shoulders, a chain between them */
            for (int i = 0; i < 6; ++i) {
                float a = (20.0f + 28.0f * (float)i) * DEG2RAD, b = a + 28.0f * DEG2RAD;
                rod(t, Vector3Add(top, sided(s, 0.05f, sinf(a) * 0.075f, cosf(a) * 0.105f)), Vector3Add(top, sided(s, 0.05f, sinf(b) * 0.075f, cosf(b) * 0.105f)), 0.02f, arm, SILVER);
            }
            ball(t, sided(s, 0.255f, 1.47f, -0.01f), 0.028f, arm, c.light);
            for (int i = 0; i < 5; ++i) ball(t, on_mantle(180.0f - s * (9.0f + 15.0f * (float)i), 1.33f + 0.0045f * (float)(i * i), 0.02f), 0.015f, chest, SILVER);
            break;
        case ARMOR_HOLLOW:   /* black iron that ends in thorns, a cold light below */
            for (int i = 0; i < 3; ++i)
                spike(t, sided(s, 0.19f + 0.03f * (float)i, 1.44f - 0.025f * (float)i, 0.06f - 0.07f * (float)i), sided(s, 0.32f + 0.03f * (float)i, 1.60f - 0.06f * (float)i, 0.08f - 0.10f * (float)i), 0.034f, arm, (Dye){ 74, 68, 74, WEAVE_METAL });
            lump(t, sided(s, 0.21f, 1.43f, -0.01f), v3(0.09f, 0.05f, 0.12f), arm, (Dye){ 58, 54, 62, WEAVE_METAL });
            ball(t, sided(s, 0.24f, 1.43f, 0.09f), 0.02f, arm, c.light);
            break;
        case ARMOR_WYRMSCALE:   /* scales over the shoulder, a fin along its ridge */
            for (int i = 0; i < 3; ++i) lump(t, sided(s, 0.20f + 0.04f * (float)i, 1.45f - 0.05f * (float)i, -0.01f), v3(0.085f, 0.045f, 0.125f), arm, c.mantle);
            for (int i = 0; i < 4; ++i)
                blade(t, sided(s, 0.225f, 1.47f, 0.08f - 0.055f * (float)i), sided(s, 0.31f, 1.57f - 0.02f * (float)i, 0.04f - 0.085f * (float)i), v3(0, 0.2f, 1), 0.06f, arm, arm, (Dye){ 84, 132, 112, WEAVE_WING });
            break;
        case ARMOR_ROTMOTHER:   /* shelves of fungus down the shoulders */
            for (int i = 0; i < 4; ++i) {
                Vector3 p = sided(s, 0.20f + 0.035f * (float)i, 1.48f - 0.055f * (float)i, 0.05f - 0.045f * (float)i);
                lump(t, p, v3(0.075f - 0.007f * (float)i, 0.024f, 0.08f), arm, i & 1 ? (Dye){ 122, 46, 40, WEAVE_CAP } : (Dye){ 158, 122, 82, WEAVE_CAP });
                ball(t, v3(p.x + s * 0.04f, p.y - 0.032f, p.z), 0.013f, arm, c.light);
            }
            for (int i = 0; i < 3; ++i) {
                float deg = 180.0f - s * (20.0f + 30.0f * (float)i);
                blade(t, on_mantle(deg, 1.29f, 0.01f), on_skirt(deg, 0.92f + 0.05f * (float)i, 0.06f), v3(1, 0, 0), 0.08f, chest, hang_skirt(deg, 0.9f), c.mantle);
            }
            break;
        case ARMOR_STORMCRONE:   /* a collar and wings of feathers */
            for (int i = 0; i < 7; ++i) {
                float deg = 180.0f - s * (7.0f + 24.0f * (float)i);
                Dye d = i & 1 ? (Dye){ 72, 78, 108, WEAVE_FEATHER } : c.mantle;
                Vector3 wide = v3(cosf(deg * DEG2RAD), 0, -sinf(deg * DEG2RAD));
                blade(t, on_mantle(deg, 1.45f, 0.0f), on_mantle(deg, 1.40f, 0.12f), wide, 0.10f, hang_mantle(deg), hang_mantle(deg), d);
                blade(t, on_mantle(deg, 1.33f, 0.005f), on_mantle(deg, 1.27f - 0.12f, 0.06f), wide, 0.11f, hang_mantle(deg), hang_mantle(deg), d);
            }
            break;
        case ARMOR_ELDERBARK:   /* bark plates, roots down the back, moss */
            for (int i = 0; i < 3; ++i) lump(t, sided(s, 0.205f + 0.045f * (float)i, 1.455f - 0.055f * (float)i, -0.01f), v3(0.09f, 0.05f, 0.13f), arm, c.mantle);
            horn(t, sided(s, 0.24f, 1.47f, -0.04f), sided(s, 0.33f, 1.55f, -0.08f), sided(s, 0.34f, 1.68f, -0.06f), 0.026f, arm, WOOD);
            ball(t, sided(s, 0.335f, 1.66f, -0.06f), 0.034f, arm, LEAF);
            ball(t, sided(s, 0.20f, 1.50f, 0.05f), 0.036f, arm, LEAF);
            tube(t, (Bead[4]){ { on_mantle(180.0f - s * 30.0f, 1.45f, 0.01f), 0.022f, chest }, { on_mantle(180.0f - s * 16.0f, 1.32f, 0.02f), 0.02f, chest },
                               { on_skirt(180.0f - s * 24.0f, 1.0f, 0.03f), 0.016f, hang(B_HIPS) }, { on_skirt(180.0f - s * 14.0f, 0.78f, 0.02f), 0.006f, hang_skirt(180.0f - s * 14.0f, 0.78f) } }, 4, WOOD);
            break;
        default: break;
        }
        if (g->relic == RELIC_PYREKEEPER_SHROUD)   /* embers in torn cloth */
            for (int i = 0; i < 5; ++i) {
                float deg = 180.0f - s * (14.0f + 30.0f * (float)i);
                const Dye ember = i & 1 ? (Dye){ 176, 66, 26, WEAVE_LIGHT } : c.light;
                rod(t, on_skirt(deg, 0.30f, 0.004f), on_skirt(deg + 5.0f, 0.44f, 0.004f), 0.010f, hang_skirt(deg, 0.35f), ember);
                spike(t, on_skirt(deg + 5.0f, 0.44f, 0.004f), on_skirt(deg - 4.0f, 0.62f + 0.09f * (float)(i % 3), 0.012f), 0.010f, hang_skirt(deg, 0.55f), ember);
                ball(t, on_mantle(deg, 1.29f, 0.004f), 0.014f, hang_mantle(deg), ember);
            }
        if (g->relic == RELIC_GRAVEWARDEN_SHROUD) {
            skull(t, sided(s, 0.24f, 1.455f, 0.0f), 0.11f, s * 60.0f, arm);
            for (int i = 0; i < 3; ++i) {
                float deg = 180.0f - s * (18.0f + 32.0f * (float)i);
                blade(t, on_mantle(deg, 1.30f, 0.01f), on_skirt(deg, 0.70f + 0.06f * (float)i, 0.06f), v3(1, 0, 0), 0.10f, chest, hang_skirt(deg, 0.75f), c.mantle);
            }
        }
    }
    if (g->armor == ARMOR_WOLFPELT) {   /* a fur collar and the tail behind */
        wreath(t, on_mantle, hold_mantle, 1.275f, 0.0f, 0.032f, 10.0f, 24, (Dye){ 134, 126, 114, WEAVE_FUR });
        tube(t, (Bead[4]){ { on_skirt(180, 1.03f, 0.03f), 0.03f, hang(B_HIPS) }, { on_skirt(180, 0.88f, 0.06f), 0.052f, hang_skirt(180, 0.88f) },
                           { on_skirt(180, 0.68f, 0.06f), 0.05f, hang_skirt(180, 0.68f) }, { on_skirt(180, 0.52f, 0.03f), 0.01f, hang_skirt(180, 0.52f) } }, 4, (Dye){ 98, 90, 82, WEAVE_FUR });
    }
    if (g->armor == ARMOR_HOLLOW)   /* a standing collar */
        shell(t, (Row[2]){ { 1.44f, 0.17f, 0.16f, 0.17f, 60.0f, -0.01f, chest }, { 1.60f, 0.23f, 0.2f, 0.225f, 78.0f, -0.02f, chest } }, 2, c.mantle, (Dye){ 78, 40, 58, WEAVE_CLOTH }, trim);
    if (g->armor == ARMOR_TROLLHIDE) box(t, v3(0, 1.045f, 0.165f), v3(0.11f, 0.09f, 0.03f), 0, hang(B_HIPS), IRON);
    if (g->rarity == RARITY_VIOLET) {   /* the rarest carry a second line of light above the hem */
        for (int i = 0; i < 9; ++i) {
            float deg = 28.0f + 304.0f * (float)i / 8.0f;
            ball(t, on_skirt(deg, 0.50f, 0.002f), 0.012f, hang_skirt(deg, 0.50f), gem);
        }
    }
}

/* ------------------------------------------------------------------- boots */

static void sew_boots(Tailor *t, const MageGarment *g)
{
    const Cloth c = cloth_of(g);
    const Dye trim = TRIM[g->rarity], gem = GEM[g->rarity];
    for (int side = -1; side <= 1; side += 2) {
        const float s = (float)side;
        const Hang shin = hang(side > 0 ? B_SHIN_L : B_SHIN_R), foot = hang(side > 0 ? B_FOOT_L : B_FOOT_R);
        tube(t, (Bead[2]){ { sided(s, 0.1f, 0.315f, 0.0f), 0.104f, shin }, { sided(s, 0.1f, 0.35f, 0.0f), 0.108f, shin } }, 2, trim);
        ball(t, sided(s, 0.1f, 0.30f, 0.095f), 0.02f, shin, gem);
        switch (g->armor) {
        case ARMOR_WOLFPELT:
            tube(t, (Bead[3]){ { sided(s, 0.1f, 0.20f, 0.0f), 0.095f, shin }, { sided(s, 0.1f, 0.26f, 0.0f), 0.118f, shin }, { sided(s, 0.1f, 0.31f, 0.0f), 0.105f, shin } }, 3, c.boots);
            for (int i = -1; i <= 1; ++i) spike(t, v3(s * 0.1f + 0.025f * (float)i, 0.045f, 0.17f), v3(s * 0.1f + 0.03f * (float)i, 0.02f, 0.25f), 0.012f, foot, BONE);
            break;
        case ARMOR_BONEWARDEN:
            for (int i = 0; i < 3; ++i) box(t, sided(s, 0.1f, 0.14f + 0.06f * (float)i, 0.078f + 0.006f * (float)i), v3(0.085f, 0.032f, 0.035f), 0, shin, BONE);
            break;
        case ARMOR_TROLLHIDE: case ARMOR_HOLLOW: case ARMOR_HEXSILVER: {
            const Dye metal = g->armor == ARMOR_HEXSILVER ? SILVER : g->armor == ARMOR_HOLLOW ? (Dye){ 74, 68, 74, WEAVE_METAL } : IRON;
            box(t, sided(s, 0.1f, 0.21f, 0.075f), v3(0.10f, 0.17f, 0.03f), 0, shin, metal);
            box(t, sided(s, 0.105f, 0.05f, 0.155f), v3(0.085f, 0.06f, 0.09f), s * 3.0f, foot, metal);
            if (g->armor == ARMOR_HOLLOW) spike(t, sided(s, 0.105f, 0.05f, 0.19f), sided(s, 0.11f, 0.10f, 0.29f), 0.022f, foot, metal);
        } break;
        case ARMOR_ROTWEAVE: case ARMOR_ROTMOTHER:
            for (int i = 0; i < 4; ++i) ball(t, sided(s, 0.1f + 0.07f * sinf((float)i * 1.7f), 0.10f + 0.05f * (float)i, 0.07f * cosf((float)i * 1.7f)), 0.02f, shin, i & 1 ? c.light : (Dye){ 158, 122, 82, WEAVE_CAP });
            break;
        case ARMOR_WYRMSCALE:
            for (int i = 0; i < 3; ++i) blade(t, sided(s, 0.18f, 0.28f - 0.05f * (float)i, -0.02f), sided(s, 0.25f, 0.33f - 0.06f * (float)i, -0.09f), v3(0, 1, 0), 0.05f, shin, shin, (Dye){ 84, 132, 112, WEAVE_WING });
            break;
        case ARMOR_STORMCRONE:   /* small wings at the ankles */
            for (int i = 0; i < 3; ++i) blade(t, sided(s, 0.17f, 0.18f + 0.03f * (float)i, -0.02f), sided(s, 0.23f, 0.24f + 0.07f * (float)i, -0.14f), v3(0, 1, 0.4f), 0.06f, shin, shin, i == 1 ? (Dye){ 72, 78, 108, WEAVE_FEATHER } : c.boots);
            break;
        case ARMOR_ELDERBARK:
            for (int i = -1; i <= 1; ++i) horn(t, v3(s * 0.1f + 0.03f * (float)i, 0.07f, 0.12f), v3(s * 0.1f + 0.045f * (float)i, 0.05f, 0.2f), v3(s * 0.1f + 0.06f * (float)i, 0.012f, 0.26f), 0.022f, foot, WOOD);
            ball(t, sided(s, 0.16f, 0.33f, 0.05f), 0.034f, shin, LEAF);
            break;
        case ARMOR_WISPWEAVE:
            for (int i = 0; i < 3; ++i) tube(t, (Bead[2]){ { sided(s, 0.1f, 0.13f + 0.06f * (float)i, 0.0f), 0.082f + 0.006f * (float)i, shin }, { sided(s, 0.1f, 0.142f + 0.06f * (float)i, 0.0f), 0.082f + 0.006f * (float)i, shin } }, 2, c.light);
            break;
        default: break;
        }
        if (g->relic)   /* a light under the soles */
            for (int i = 0; i < 4; ++i) ball(t, sided(s, 0.1f + (i & 1 ? 0.058f : -0.058f), 0.03f, i & 2 ? 0.10f : -0.05f), 0.02f, foot, c.light);
    }
}

/* ---------------------------------------------------- staff, ring, amulet */

#define STAFF_X (-0.515f)
#define STAFF_Z 0.053f

static Dye staff_light(const MageGarment *g)
{
    if (!g->worn) return (Dye){ 120, 255, 140, WEAVE_LIGHT };
    if (g->relic == RELIC_FOURTH_BELL)  return (Dye){ 255, 206, 110, WEAVE_LIGHT };
    if (g->relic == RELIC_RIMECALL_ROD) return (Dye){ 160, 230, 255, WEAVE_LIGHT };
    return GEM[g->rarity];
}

static Vector3 by_staff(float deg, float r, float y) { return v3(STAFF_X + cosf(deg * DEG2RAD) * r, y, STAFF_Z + sinf(deg * DEG2RAD) * r); }

static void sew_staff(Tailor *t, const MageGarment *g)
{
    const Hang on = hang(B_STAFF), tip = hang(B_STAFF_TIP);
    const Dye trim = TRIM[g->rarity], light = staff_light(g);
    /* green: bound in dyed leather with feathers. blue: caged in iron.
     * violet: a crown of horn, with splinters that float around the light. */
    rod(t, by_staff(0, 0, 1.27f), by_staff(0, 0, 1.40f), 0.036f, on, trim);
    rod(t, by_staff(0, 0, 0.0f), by_staff(0, 0, 0.09f), 0.032f, on, IRON);
    if (g->relic == RELIC_FOURTH_BELL) {
        horn(t, by_staff(200, 0.02f, 1.70f), by_staff(200, 0.16f, 1.80f), by_staff(200, 0.20f, 1.72f), 0.02f, on, IRON);
        tube(t, (Bead[4]){ { by_staff(200, 0.20f, 1.71f), 0.016f, on }, { by_staff(200, 0.20f, 1.68f), 0.045f, on }, { by_staff(200, 0.20f, 1.60f), 0.055f, on }, { by_staff(200, 0.20f, 1.57f), 0.074f, on } }, 4, GILT);
        ball(t, by_staff(200, 0.20f, 1.55f), 0.026f, on, light);
    } else if (g->relic == RELIC_RIMECALL_ROD) {
        for (int i = 0; i < 6; ++i) spike(t, by_staff(60.0f * (float)i, 0.03f, 1.62f + 0.05f * (float)(i % 3)), by_staff(60.0f * (float)i, 0.13f, 1.82f + 0.09f * (float)(i % 3)), 0.026f, on, (Dye){ 176, 214, 236, WEAVE_LIGHT });
        for (int i = 0; i < 4; ++i) spike(t, by_staff(90.0f * (float)i + 20.0f, 0.02f, 1.52f - 0.03f * (float)i), by_staff(90.0f * (float)i + 20.0f, 0.06f, 1.42f - 0.03f * (float)i), 0.014f, on, (Dye){ 176, 214, 236, WEAVE_LIGHT });
    } else if (g->rarity == RARITY_GREEN) {
        for (int i = 0; i < 3; ++i)
            blade(t, by_staff(60.0f + 50.0f * (float)i, 0.035f, 1.40f), by_staff(60.0f + 50.0f * (float)i, 0.10f, 1.17f - 0.03f * (float)i), v3(1, 0, 0.6f), 0.05f, on, on, i == 1 ? (Dye){ 150, 140, 120, WEAVE_FEATHER } : (Dye){ 82, 70, 56, WEAVE_FEATHER });
    } else {
        const bool violet = g->rarity == RARITY_VIOLET;
        const int n = violet ? 5 : 4;
        for (int i = 0; i < n; ++i) {
            float deg = 360.0f * (float)i / (float)n + 20.0f;
            horn(t, by_staff(deg, 0.03f, 1.72f), by_staff(deg, violet ? 0.155f : 0.12f, 1.88f), by_staff(deg, violet ? 0.09f : 0.03f, violet ? 2.13f : 2.06f), violet ? 0.024f : 0.018f, on, violet ? BONE : IRON);
        }
        for (int i = 0; i < 2 + (int)violet; ++i) rod(t, by_staff(0, 0, 1.46f + 0.08f * (float)i), by_staff(0, 0, 1.49f + 0.08f * (float)i), 0.045f, on, violet ? GILT : IRON);
        for (int i = 0; i < 4 && violet; ++i) lump(t, by_staff(90.0f * (float)i, 0.19f, 1.98f + 0.05f * (float)(i & 1)), v3(0.018f, 0.045f, 0.018f), tip, light);
    }
}

/* On the left hand, which holds nothing: one stone that can be seen. */
static void sew_ring(Tailor *t, const MageGarment *g)
{
    const Hang hand = hang(B_HAND_L);
    const Vector3 at = { 0.505f, 0.935f, 0.055f };
    tube(t, (Bead[2]){ { Vector3Add(at, v3(-0.010f, 0.012f, 0)), 0.044f, hand }, { Vector3Add(at, v3(0.004f, -0.010f, 0)), 0.044f, hand } }, 2, GILT);
    const Dye stone = g->relic == RELIC_THUNDERBOUND_COIL ? (Dye){ 176, 190, 255, WEAVE_LIGHT } : g->relic == RELIC_SHATTERED_MIRROR ? (Dye){ 230, 236, 244, WEAVE_LIGHT } : GEM[g->rarity];
    ball(t, Vector3Add(at, v3(0.036f, 0.02f, 0.018f)), 0.026f + 0.004f * (float)g->rarity, hand, stone);
}

/* On the chest; the chain goes around the neck and shows from behind. */
static void sew_amulet(Tailor *t, const MageGarment *g)
{
    const Hang chest = hang(B_CHEST);
    const Dye metal = g->rarity == RARITY_GREEN ? IRON : g->rarity == RARITY_BLUE ? SILVER : GILT;
    const Dye stone = g->relic == RELIC_SANGUINE_COVENANT ? (Dye){ 230, 44, 52, WEAVE_LIGHT } : g->relic == RELIC_CONVERGING_LENS ? (Dye){ 240, 240, 220, WEAVE_LIGHT } : GEM[g->rarity];
    for (int i = 0; i < 20; ++i) {
        float deg = 18.0f * (float)i, front = 0.5f + 0.5f * cosf(deg * DEG2RAD);
        ball(t, on_mantle(deg, 1.46f - 0.09f * front * front, 0.012f), 0.013f, chest, metal);
    }
    const Vector3 at = on_mantle(0, 1.345f, 0.03f);
    lump(t, at, v3(0.05f, 0.055f, 0.022f), chest, metal);
    lump(t, v3(at.x, at.y, at.z + 0.014f), v3(0.032f, 0.036f, 0.022f), chest, stone);
}

/* ------------------------------------------------------------- accessories */

/* A cord from the belt; returns its end. */
static Vector3 from_belt(Tailor *t, float deg, float length, Hang *on)
{
    Vector3 top = around(deg, 0.205f, 0.175f, 1.04f), end = on_skirt(deg, 1.03f - length, 0.045f);
    *on = hang_both(B_HIPS, B_SKIRT_1 + (int)Clamp((deg - 0.0f) / 45.0f, 0.0f, 7.0f), 0.5f);
    rod(t, top, end, 0.009f, *on, ROPE);
    return end;
}

static void bottle(Tailor *t, float deg, float length, Dye light)
{
    Hang on;
    Vector3 p = from_belt(t, deg, length, &on);
    rod(t, p, v3(p.x, p.y - 0.03f, p.z), 0.017f, on, LEATHER);
    lump(t, v3(p.x, p.y - 0.078f, p.z), v3(0.045f, 0.056f, 0.045f), on, light);
    tube(t, (Bead[2]){ { v3(p.x, p.y - 0.032f, p.z), 0.03f, on }, { v3(p.x, p.y - 0.042f, p.z), 0.034f, on } }, 2, IRON);
}

static void fangs(Tailor *t, float deg, float length)
{
    Hang on;
    Vector3 p = from_belt(t, deg, length, &on);
    ball(t, p, 0.024f, on, LEATHER);
    for (int s = -1; s <= 1; s += 2) horn(t, v3(p.x + 0.022f * (float)s, p.y, p.z), v3(p.x + 0.035f * (float)s, p.y - 0.06f, p.z), v3(p.x + 0.018f * (float)s, p.y - 0.12f, p.z), 0.018f, on, BONE);
}

/* A wing on each shoulder blade, given as its left outline from the root round
 * to the root: a dark rim, a field, two spots, and veins from the root. */
typedef struct Wing { Vector2 rim[13]; int n; Vector2 middle, spot[2]; int vein[4]; } Wing;
static const Wing MOTH = {   /* folded, like a cape */
    { { 0.03f, 1.43f }, { 0.13f, 1.48f }, { 0.26f, 1.44f }, { 0.35f, 1.31f }, { 0.38f, 1.14f }, { 0.35f, 0.98f }, { 0.28f, 0.93f }, { 0.25f, 0.84f }, { 0.18f, 0.74f }, { 0.09f, 0.73f }, { 0.04f, 0.88f }, { 0.03f, 1.16f } }, 12,
    { 0.17f, 1.14f }, { { 0.25f, 1.24f }, { 0.15f, 0.88f } }, { 2, 4, 6, 8 } };
static const Wing STORM = {   /* spread and torn */
    { { 0.03f, 1.43f }, { 0.16f, 1.60f }, { 0.31f, 1.70f }, { 0.47f, 1.68f }, { 0.50f, 1.54f }, { 0.43f, 1.46f }, { 0.48f, 1.32f }, { 0.38f, 1.27f }, { 0.39f, 1.08f }, { 0.28f, 1.08f }, { 0.23f, 0.86f }, { 0.11f, 0.98f }, { 0.04f, 1.18f } }, 13,
    { 0.22f, 1.35f }, { { 0.35f, 1.55f }, { 0.24f, 1.12f } }, { 3, 6, 8, 10 } };

static Corner on_wing(const Wing *w, float s, Vector2 p)
{
    (void)w;
    return (Corner){ { s * p.x, p.y, -0.25f - 0.22f * p.x - 0.10f * fmaxf(1.42f - p.y, 0.0f) }, hang(B_CHEST) };
}

static void wings(Tailor *t, const Wing *w, Dye field, Dye rim, Dye vein, Dye spot)
{
    for (int side = -1; side <= 1; side += 2) {
        const float s = (float)side;
        const Corner middle = on_wing(w, s, w->middle);
        for (int i = 0; i < w->n; ++i) {
            const Vector2 a = w->rim[i], b = w->rim[(i + 1) % w->n];
            const Corner in_a = on_wing(w, s, Vector2Lerp(w->middle, a, 0.84f)), in_b = on_wing(w, s, Vector2Lerp(w->middle, b, 0.84f));
            leaf(t, (Corner[4]){ on_wing(w, s, a), on_wing(w, s, b), in_b, in_a }, rim);
            leaf(t, (Corner[4]){ in_a, in_b, middle, middle }, field);
        }
        const Corner root = on_wing(w, s, w->rim[0]);
        for (int i = 0; i < 4; ++i) spike(t, root.at, on_wing(w, s, Vector2Lerp(w->middle, w->rim[w->vein[i]], 0.9f)).at, 0.0125f, root.on, vein);
        for (int i = 0; i < 2; ++i) {
            const Vector3 p = on_wing(w, s, w->spot[i]).at;
            const float r = i ? 0.030f : 0.042f;
            lump(t, p, v3(r, r, 0.013f), root.on, rim);
            lump(t, p, v3(r * 0.5f, r * 0.5f, 0.022f), root.on, spot);
        }
    }
}

static void claws(Tailor *t)
{
    const Hang hand = hang(B_HAND_L);
    rod(t, v3(0.485f, 0.965f, 0.04f), v3(0.50f, 0.94f, 0.045f), 0.05f, hand, LEATHER);
    for (int i = -1; i <= 1; ++i) horn(t, v3(0.515f, 0.945f, 0.05f + 0.03f * (float)i), v3(0.575f, 0.895f, 0.055f + 0.036f * (float)i), v3(0.575f, 0.81f, 0.06f + 0.04f * (float)i), 0.015f, hand, IRON);
}

static void brambles(Tailor *t, bool right, Dye thorn, const Dye *spark)
{
    const float s = right ? -1.0f : 1.0f;
    const Vector3 a = sided(s, 0.235f, 1.335f, -0.02f), b = sided(s, 0.335f, 1.19f, -0.03f), c = sided(s, 0.43f, 1.045f, 0.015f);
    const Hang upper = hang(right ? B_UPPER_R : B_UPPER_L), fore = hang(right ? B_FORE_R : B_FORE_L);
    Bead p[19];
    for (int i = 0; i < 19; ++i) {
        float f = (float)i / 18.0f, turn = f * 3.0f * 2.0f * PI;
        Vector3 mid = f < 0.5f ? Vector3Lerp(a, b, f * 2.0f) : Vector3Lerp(b, c, f * 2.0f - 1.0f), d = Vector3Normalize(Vector3Subtract(c, a)), u = across(d), v = Vector3CrossProduct(d, u);
        Vector3 out = Vector3Add(Vector3Scale(u, cosf(turn)), Vector3Scale(v, sinf(turn)));
        p[i] = (Bead){ Vector3Add(mid, Vector3Scale(out, 0.098f)), 0.013f, f < 0.45f ? upper : f > 0.55f ? fore : hang_both(right ? B_UPPER_R : B_UPPER_L, right ? B_FORE_R : B_FORE_L, 0.5f) };
        if (i % 2 == 0) spike(t, p[i].at, Vector3Add(p[i].at, Vector3Scale(out, 0.05f)), 0.012f, p[i].on, thorn);
        if (spark && i % 4 == 1) ball(t, Vector3Add(p[i].at, Vector3Scale(out, 0.02f)), 0.022f, p[i].on, *spark);
    }
    tube(t, p, 19, thorn);
}

static void heart(Tailor *t, Vector3 p, float size, Hang on, Dye flesh)
{
    lump(t, v3(p.x, p.y, p.z), v3(size, size * 1.1f, size * 0.8f), on, flesh);
    spike(t, v3(p.x, p.y - size * 0.4f, p.z), v3(p.x + size * 0.2f, p.y - size * 1.7f, p.z), size * 0.75f, on, flesh);
    rod(t, v3(p.x, p.y + size * 0.6f, p.z), v3(p.x + size * 0.4f, p.y + size * 1.4f, p.z), size * 0.28f, on, flesh);
}

static void coins(Tailor *t, float deg, float length, int n)
{
    Hang on;
    Vector3 p = from_belt(t, deg, length, &on);
    for (int i = 0; i < n; ++i) {
        Vector3 c = v3(p.x + 0.012f * (float)(i % 2), p.y - 0.055f * (float)i, p.z);
        Vector3 out = Vector3Normalize(v3(p.x, 0, p.z));
        rod(t, Vector3Subtract(c, Vector3Scale(out, 0.007f)), Vector3Add(c, Vector3Scale(out, 0.007f)), 0.034f, on, i & 1 ? GILT : (Dye){ 156, 96, 58, WEAVE_METAL });
    }
}

static void lodestone(Tailor *t, float deg, float length)
{
    Hang on;
    Vector3 p = from_belt(t, deg, length, &on);
    lump(t, v3(p.x, p.y - 0.045f, p.z), v3(0.042f, 0.036f, 0.034f), on, (Dye){ 66, 66, 76, WEAVE_METAL });
    lump(t, v3(p.x, p.y - 0.085f, p.z), v3(0.032f, 0.026f, 0.028f), on, (Dye){ 190, 62, 48, STUFF_NONE });
}

/* Gold over the right shoulder and down to the left hip, front and back. */
static void hoard_chain(Tailor *t)
{
    for (int i = 0; i < 30; ++i) {
        float deg = 12.0f * (float)i, k = 0.5f - 0.5f * sinf(deg * DEG2RAD);   /* 1 = right shoulder */
        float y = Lerp(1.05f, 1.44f, k);
        static const float R[4][2] = { { 1.05f, 0.215f }, { 1.20f, 0.205f }, { 1.27f, 0.30f }, { 1.44f, 0.235f } };
        float rx = curve(y, R, 4);
        Vector3 p = around(deg, rx, rx * 0.76f, y);
        Hang on = hang_both(B_HIPS, B_CHEST, Clamp((y - 1.08f) / 0.12f, 0.0f, 1.0f));
        ball(t, p, i & 1 ? 0.017f : 0.024f, on, GILT);
        if (i % 6 == 3) {
            Vector3 out = Vector3Normalize(v3(p.x, 0, p.z)), c = v3(p.x, p.y - 0.045f, p.z);
            rod(t, c, Vector3Add(c, Vector3Scale(out, 0.016f)), 0.03f, on, (Dye){ 206, 160, 76, WEAVE_METAL });
        }
    }
}

static void sew_accessories(Tailor *t, const u8 worn[ACCESSORY_COUNT])
{
    const Hang chest = hang(B_CHEST);
    const Dye storm = { 170, 150, 255, WEAVE_LIGHT };
    for (int id = 1; id < ACCESSORY_COUNT; ++id) {
        if (!worn[id]) continue;
        switch ((AccessoryId)id) {
        case ACCESSORY_PACK_FANG:      fangs(t, 164.0f, 0.12f); break;
        case ACCESSORY_BOTTLED_WISP:   bottle(t, 112.0f, 0.13f, (Dye){ 150, 244, 232, WEAVE_LIGHT }); break;
        case ACCESSORY_BOTTLED_STORM:  bottle(t, 207.0f, 0.08f, storm); break;
        case ACCESSORY_TROLL_BLOOD:    bottle(t, 233.0f, 0.18f, (Dye){ 206, 44, 50, WEAVE_LIGHT }); break;
        case ACCESSORY_GRAVE_PENNY:    coins(t, 140.0f, 0.18f, 3); break;
        case ACCESSORY_LODESTONE:      lodestone(t, 86.0f, 0.16f); break;
        case ACCESSORY_GHOULS_HEART: {
            Hang on;
            Vector3 p = from_belt(t, 187.0f, 0.13f, &on);
            heart(t, v3(p.x, p.y - 0.04f, p.z), 0.05f, on, (Dye){ 120, 34, 40, WEAVE_CAP });
        } break;
        case ACCESSORY_RAMMING_TUSK:   /* on the left shoulder, pointing ahead */
            tube(t, (Bead[4]){ { v3(0.24f, 1.43f, -0.10f), 0.045f, hang(B_UPPER_L) }, { v3(0.32f, 1.45f, 0.02f), 0.043f, hang(B_UPPER_L) },
                               { v3(0.33f, 1.51f, 0.15f), 0.030f, hang(B_UPPER_L) }, { v3(0.29f, 1.62f, 0.21f), 0.0f, hang(B_UPPER_L) } }, 4, BONE);
            tube(t, (Bead[2]){ { v3(0.27f, 1.435f, -0.055f), 0.058f, hang(B_UPPER_L) }, { v3(0.29f, 1.44f, -0.025f), 0.058f, hang(B_UPPER_L) } }, 2, IRON);
            break;
        case ACCESSORY_LAST_BREATH:    /* hovers behind the right shoulder */
            lump(t, v3(-0.30f, 1.70f, -0.20f), v3(0.04f, 0.10f, 0.04f), chest, GEM[RARITY_VIOLET]);
            lump(t, v3(-0.36f, 1.61f, -0.18f), v3(0.018f, 0.04f, 0.018f), chest, GEM[RARITY_VIOLET]);
            lump(t, v3(-0.25f, 1.82f, -0.21f), v3(0.018f, 0.035f, 0.018f), chest, GEM[RARITY_VIOLET]);
            break;
        case ACCESSORY_MOTH_MANTLE:
            wings(t, &MOTH, (Dye){ 142, 122, 92, STUFF_NONE }, (Dye){ 84, 64, 48, WEAVE_WING }, (Dye){ 98, 78, 58, STUFF_NONE }, (Dye){ 220, 176, 92, STUFF_NONE }); break;
        case ACCESSORY_STORMWINGS:
            wings(t, &STORM, (Dye){ 62, 60, 98, WEAVE_FUR }, (Dye){ 38, 36, 60, WEAVE_FUR }, (Dye){ 132, 122, 210, WEAVE_LIGHT }, (Dye){ 140, 214, 235, WEAVE_LIGHT }); break;
        case ACCESSORY_CLIMBING_CLAWS: claws(t); break;
        case ACCESSORY_HUNTSMANS_KIT: {   /* claws, fangs, and a coil of rope on the back */
            claws(t);
            fangs(t, 172.0f, 0.12f);
            Bead p[17];
            for (int i = 0; i <= 16; ++i) p[i] = (Bead){ v3(0.12f + cosf((float)i * PI / 8.0f) * 0.085f, 1.36f + sinf((float)i * PI / 8.0f) * 0.085f, -0.235f + 0.012f * (float)(i & 1)), 0.022f, chest };
            tube(t, p, 17, ROPE);
        } break;
        case ACCESSORY_BRAMBLE_BAND:   brambles(t, false, (Dye){ 78, 82, 44, WEAVE_BARK }, NULL); break;
        case ACCESSORY_THUNDERBRAMBLE:
            brambles(t, false, (Dye){ 70, 60, 78, WEAVE_BARK }, &storm);
            brambles(t, true, (Dye){ 70, 60, 78, WEAVE_BARK }, &storm);
            break;
        case ACCESSORY_BONE_WHISTLE:   /* on a strap across the back */
            rod(t, on_mantle(150.0f, 1.45f, 0.01f), on_mantle(205.0f, 1.31f, 0.02f), 0.012f, chest, LEATHER);
            rod(t, v3(-0.17f, 1.33f, -0.215f), v3(0.01f, 1.27f, -0.255f), 0.024f, chest, BONE);
            ball(t, v3(-0.18f, 1.335f, -0.21f), 0.034f, chest, BONE);
            break;
        case ACCESSORY_OLD_WOOD_HEART:   /* grown onto the left shoulder blade */
            heart(t, v3(0.12f, 1.40f, -0.225f), 0.065f, chest, WOOD);
            ball(t, v3(0.12f, 1.40f, -0.265f), 0.034f, chest, (Dye){ 255, 150, 70, WEAVE_LIGHT });
            horn(t, v3(0.13f, 1.44f, -0.21f), v3(0.16f, 1.50f, -0.10f), v3(0.15f, 1.40f, 0.12f), 0.018f, chest, WOOD);
            horn(t, v3(0.08f, 1.36f, -0.23f), v3(-0.02f, 1.32f, -0.235f), v3(-0.13f, 1.27f, -0.22f), 0.016f, chest, WOOD);
            ball(t, v3(0.17f, 1.49f, -0.10f), 0.03f, chest, LEAF);
            break;
        case ACCESSORY_HOARDERS_CHAIN: hoard_chain(t); break;
        case ACCESSORY_NONE: case ACCESSORY_COUNT: break;
        }
    }
}

/* -------------------------------------------------------------- the outfit */

MageOutfit mage_outfit_of(const Item equipped[ITEM_SLOT_COUNT], const Item accessories[ACCESSORY_SLOTS])
{
    MageOutfit o = { 0 };
    for (int s = 0; s < ITEM_SLOT_COUNT; ++s) {
        const Item *it = &equipped[s];
        if (it->present) o.slot[s] = (MageGarment){ 1, (u8)PG_MIN(it->rarity, RARITY_VIOLET), it->armor, it->relic };
    }
    for (int i = 0; i < ACCESSORY_SLOTS; ++i)
        if (accessories[i].present && accessories[i].accessory < ACCESSORY_COUNT) o.accessory[accessories[i].accessory] = 1;
    return o;
}

Color mage_gear_light(const MageOutfit *outfit)
{
    Dye d = staff_light(&outfit->slot[ITEM_SLOT_STAFF]);
    return (Color){ d.r, d.g, d.b, 255 };
}

/* The body's shading, dirt and patches stay, the cloth's own colour goes. */
static Vector3 redyed(Vector3 was, Vector3 usual, Dye dye)
{
    const float now = 0.3f * was.x + 0.59f * was.y + 0.11f * was.z, norm = 0.3f * usual.x + 0.59f * usual.y + 0.11f * usual.z;
    Vector3 c = Vector3Scale(dye_color(dye), Clamp(now / norm, 0.35f, 1.25f));
    return dye.stuff == WEAVE_LIGHT ? dye_color(dye) : Vector3Lerp(c, was, 0.12f);
}

/* How a triangle of the body looks under this outfit. False: not at all. */
static bool redress(BodyPart part, const MageOutfit *o, Vector3 was, Vector3 *color, u8 *stuff)
{
    const MageGarment *hood = &o->slot[ITEM_SLOT_HOOD], *robe = &o->slot[ITEM_SLOT_ROBE], *boots = &o->slot[ITEM_SLOT_BOOTS], *staff = &o->slot[ITEM_SLOT_STAFF];
    const Vector3 cloth = { 58, 38, 68 }, dark = { 44, 28, 54 }, gold = { 118, 90, 50 }, hide = { 76, 52, 34 };
    Dye dye = { 0, 0, 0, STUFF_NONE };
    Vector3 usual = cloth;
    switch (part) {
    case PART_ROBE:        if (robe->worn) dye = cloth_of(robe).robe; break;
    case PART_MANTLE:      usual = dark; if (robe->worn) dye = cloth_of(robe).mantle; break;
    case PART_HEM: case PART_EDGE: case PART_MANTLE_HEM: case PART_SLEEVE_HEM:
                           usual = gold; if (robe->worn) dye = TRIM[robe->rarity]; break;
    case PART_RUNE: case PART_CLASP:   /* they brighten with the years, whatever he wears */
        if (robe->worn) {
            const Dye light = cloth_of(robe).light;
            *color = Vector3Scale(dye_color(light), Clamp(0.35f + was.y / 340.0f, 0.5f, 1.0f));
            *stuff = WEAVE_LIGHT;
        }
        return true;
    case PART_BOOT: case PART_BOOT_CUFF:
                           usual = hide; if (boots->worn) dye = cloth_of(boots).boots; break;
    case PART_HAIR:        if (wears_cowl(hood)) return false; break;
    case PART_HAT: case PART_HAT_BAND: case PART_BUCKLE:
        if (wears_cowl(hood)) return false;
        if (hood->worn) dye = part == PART_HAT ? cloth_of(hood).mantle : part == PART_HAT_BAND ? TRIM[hood->rarity] : GILT;
        usual = part == PART_HAT ? dark : gold;
        break;
    case PART_CRYSTAL:     if (staff->worn) dye = staff_light(staff); break;
    case PART_CLAW:
        if (staff->worn && staff->rarity == RARITY_VIOLET) { dye = (Dye){ 70, 54, 62, WEAVE_BARK }; usual = (Vector3){ 90, 64, 42 }; }
        break;
    default: break;
    }
    if (dye.stuff == STUFF_NONE) return true;
    Vector3 to = redyed(was, usual, dye);
    if (part == PART_CRYSTAL) to = Vector3Scale(to, 0.75f + 0.35f * was.y / 255.0f);   /* its facets */
    *color = to;
    *stuff = dye.stuff;
    return true;
}

/* Boots are worn to be seen: the robe is tucked up over them. */
static float tucked(float y) { return y < 0.5f ? 0.31f + (y - 0.11f) * (0.19f / 0.39f) : y; }

static int bone_named(const Model *m, const char *name)
{
    for (int i = 0; i < (int)m->skeleton.boneCount; ++i) if (strcmp(m->skeleton.bones[i].name, name) == 0) return i;
    return -1;
}

static bool find_bones(Tailor *t, const Model *m)
{
    for (int b = 0; b < B_COUNT; ++b) {
        char skirt[] = "skirt0_1";
        if (b >= B_SKIRT_1) { skirt[5] = (char)('0' + (b - B_SKIRT_1) % 8); skirt[7] = b >= B_SKIRT_2 ? '2' : '1'; }
        t->bones[b] = bone_named(m, b < B_SKIRT_1 ? BONE_NAMES[b] : skirt);
        if (t->bones[b] < 0) return false;
    }
    return true;
}

static void put_body(Tailor *t, const Mesh *from, const MageOutfit *o)
{
    if (!room(t, BODY_TRIANGLES * 3)) return;
    for (int i = 0; i < BODY_TRIANGLES; ++i) {
        const BodyPart part = part_of(i);
        for (int k = 0; k < 3; ++k) {
            const int v = from->indices ? from->indices[i * 3 + k] : i * 3 + k, to = t->count;
            Vector3 color = { (float)from->colors[v * 4], (float)from->colors[v * 4 + 1], (float)from->colors[v * 4 + 2] };
            u8 stuff = STUFF_NONE;
            if (!redress(part, o, color, &color, &stuff)) break;
            memcpy(&t->pos[to * 3], &from->vertices[v * 3], 3 * sizeof(float));
            memcpy(&t->normal[to * 3], &from->normals[v * 3], 3 * sizeof(float));
            memcpy(&t->bone[to * 4], &from->boneIndices[v * 4], 4);
            memcpy(&t->weight[to * 4], &from->boneWeights[v * 4], 4 * sizeof(float));
            put_color(&t->color[to * 4], color, stuff);
            if (o->slot[ITEM_SLOT_BOOTS].worn && i >= SKIRT_FIRST && i < SKIRT_END) t->pos[to * 3 + 1] = tucked(t->pos[to * 3 + 1]);
            ++t->count;
        }
    }
}

Mesh mage_gear_dress(const Model *bare, const MageOutfit *outfit)
{
    Mesh none = { 0 };
    const Mesh *from = &bare->meshes[0];
    Tailor t = { 0 };
    if (bare->meshCount != 1 || from->triangleCount != BODY_TRIANGLES || !from->colors || !from->normals || !from->boneIndices || !from->boneWeights) return none;
    if (!find_bones(&t, bare)) return none;
    put_body(&t, from, outfit);
    const MageGarment *slot = outfit->slot;
    if (slot[ITEM_SLOT_HOOD].worn)   sew_hood(&t, &slot[ITEM_SLOT_HOOD]);
    if (slot[ITEM_SLOT_ROBE].worn)   sew_robe(&t, &slot[ITEM_SLOT_ROBE]);
    if (slot[ITEM_SLOT_BOOTS].worn)  sew_boots(&t, &slot[ITEM_SLOT_BOOTS]);
    if (slot[ITEM_SLOT_STAFF].worn)  sew_staff(&t, &slot[ITEM_SLOT_STAFF]);
    if (slot[ITEM_SLOT_RING].worn)   sew_ring(&t, &slot[ITEM_SLOT_RING]);
    if (slot[ITEM_SLOT_AMULET].worn) sew_amulet(&t, &slot[ITEM_SLOT_AMULET]);
    sew_accessories(&t, outfit->accessory);
    if (t.failed || t.count == 0) {
        free(t.pos); free(t.normal); free(t.weight); free(t.color); free(t.bone);
        return none;
    }
    return (Mesh){ .vertexCount = t.count, .triangleCount = t.count / 3, .vertices = t.pos, .normals = t.normal, .colors = t.color,
                   .boneIndices = t.bone, .boneWeights = t.weight };
}

/* ------------------------------------------------------------------- weave */

static unsigned speckle(int x, int y, int z)
{
    unsigned h = (unsigned)x * 73856093u ^ (unsigned)y * 19349663u ^ (unsigned)z * 83492791u;
    h ^= h >> 13; h *= 0x5bd1e995u;
    return h ^ h >> 15;
}

/* One block of cloth, fur, scale ... The patterns run around the figure: `along`
 * counts blocks across a surface, y up it. */
void mage_gear_weave(unsigned char stuff, Vector3 at, Vector3 normal, Vector3 *color)
{
    if (stuff == STUFF_NONE || stuff == WEAVE_LIGHT) return;
    const int x = (int)floorf(at.x / FIGURE_BLOCK), y = (int)floorf(at.y / FIGURE_BLOCK), z = (int)floorf(at.z / FIGURE_BLOCK);
    const int along = (fabsf(normal.x) > 0.5f ? z : x) + 1000, row = y + 1000;
    const unsigned h = speckle(x, y, z), strand = speckle(along, row / 4, 7);
    float k = 1.0f;
    Vector3 c = *color;
    switch (stuff) {
    case WEAVE_CLOTH:   k = (along + row) & 1 ? 1.05f : 0.93f; break;
    case WEAVE_RAGS:    k = (0.72f + 0.4f * (float)(strand & 255u) / 255.0f) * (h % 11u == 0 ? 0.6f : 1.0f); break;
    case WEAVE_FUR: {   /* tufts, no two of which begin at the same height */
        const int from = row + (int)(speckle(along, 5, 11) % 5u);
        k = 0.74f + 0.38f * (float)(speckle(along, from / 5, 7) & 255u) / 255.0f;
        if (from % 5 == 0) k *= 0.82f;
    } break;
    case WEAVE_HIDE:    k = h % 19u == 0 ? 0.6f : 0.86f + 0.22f * (float)(h & 255u) / 255.0f; break;
    case WEAVE_SCALE: { /* rows of scales, each lit above and dark at its lower edge */
        int r = row / 3, in = (along + (r & 1 ? 2 : 0)) % 4;
        k = row % 3 == 0 ? 0.62f : in == 0 ? 0.72f : row % 3 == 2 ? 1.28f : 1.04f;
    } break;
    case WEAVE_FEATHER: k = (along + row * 2) % 5 == 0 ? 1.45f : 0.82f + 0.24f * (float)(strand & 255u) / 255.0f; break;
    case WEAVE_BARK:
        k = 0.7f + 0.45f * (float)(speckle(along, row / 7, 3) & 255u) / 255.0f;
        if (h % 9u == 0) c = Vector3Lerp(c, (Vector3){ 78, 94, 44 }, 0.6f);   /* moss */
        break;
    case WEAVE_BONE:    k = strand % 13u == 0 ? 0.62f : 0.88f + 0.16f * (float)(h & 255u) / 255.0f; break;
    case WEAVE_METAL:
        k = 0.84f + 0.26f * (float)(h & 255u) / 255.0f;
        if (h % 23u == 0) c = Vector3Lerp(c, (Vector3){ 112, 64, 38 }, 0.6f);   /* rust */
        break;
    case WEAVE_CAP:
        k = 0.9f + 0.16f * (float)(h & 255u) / 255.0f;
        if (speckle(x / 2, y / 2, z / 2) % 9u == 0) c = Vector3Lerp(c, (Vector3){ 214, 200, 168 }, 0.75f);
        break;
    case WEAVE_WING:    k = (along * 2 + row) % 7 == 0 ? 0.66f : 0.9f + 0.18f * (float)(h & 255u) / 255.0f; break;
    case WEAVE_TRIM_GREEN:  if (along % 4 == 0) k = 1.35f; break;
    case WEAVE_TRIM_BLUE:   if (along % 5 == 0 && row % 2 == 0) c = (Vector3){ 112, 164, 232 }; break;
    case WEAVE_TRIM_VIOLET: if ((along + 2 * row) % 6 == 0) c = (Vector3){ 186, 122, 236 }; else k = along % 3 == 0 ? 0.86f : 1.0f; break;
    default: break;
    }
    *color = Vector3Scale(c, k);
}
