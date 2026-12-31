#include "figure_paint.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>
#include <string.h>

/* What people dye with around here: madder, woad, weld, walnut, moss. */
static const Dye DYES[] = {
    { 122, 74, 46 }, { 78, 94, 58 }, { 66, 86, 122 }, { 134, 52, 46 }, { 146, 126, 86 }, { 90, 70, 104 }, { 150, 112, 48 },
    { 58, 92, 88 }, { 104, 58, 40 }, { 116, 112, 104 }, { 84, 60, 48 }, { 156, 82, 48 }, { 52, 62, 84 }, { 110, 100, 60 },
};
static const Dye ROBES[] = { { 72, 58, 58 }, { 58, 62, 84 }, { 88, 70, 52 } };
static const Dye RICH[]  = { { 122, 38, 52 }, { 42, 86, 88 }, { 90, 54, 110 }, { 46, 64, 120 } };
static const Dye HAIRS[] = { { 92, 62, 40 }, { 184, 150, 90 }, { 52, 42, 38 }, { 150, 80, 42 }, { 116, 86, 56 }, { 74, 50, 36 }, { 206, 178, 122 }, { 122, 52, 30 } };
static const Dye SKINS[] = { { 214, 170, 138 }, { 200, 152, 118 }, { 222, 182, 154 }, { 188, 138, 104 }, { 208, 158, 128 } };
static const Dye EYES[]  = { { 78, 116, 148 }, { 86, 58, 36 }, { 84, 118, 72 }, { 112, 120, 126 }, { 60, 42, 30 } };
static const Dye HOSES[] = { { 84, 72, 62 }, { 66, 74, 84 }, { 100, 82, 58 }, { 70, 78, 60 }, { 92, 64, 54 } };
static const Dye GREY = { 168, 164, 156 }, LINEN = { 176, 164, 138 }, HIDE = { 118, 80, 50 }, GILT = { 158, 122, 62 };
static const Vector3 LEATHER = { 116, 78, 48 }, DARK_LEATHER = { 74, 50, 36 }, IRON = { 132, 134, 140 }, DARK = { 34, 26, 24 }, MUD = { 66, 52, 38 };

#define COUNT(a) ((u32)(sizeof (a) / sizeof (a)[0]))

static u32 stir(u32 h) { h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12; h *= 0x297a2d39u; return h ^ h >> 15; }
/* One of n, the same for a person every time `what` is asked. */
static u32 choose(u32 seed, u32 what, u32 n) { return stir(seed * 2654435761u + what * 40503u) % n; }
static u32 pick(const FigurePaint *p, u32 what, u32 n)
{
    u32 seed;
    memcpy(&seed, p->seed, sizeof seed);
    return choose(seed, what, n);
}
static float speck(int x, int y, int z) { return (float)(stir((u32)x * 73856093u ^ (u32)y * 19349663u ^ (u32)z * 83492791u) & 255u) / 255.0f; }

static Vector3 rgb(Dye d) { return (Vector3){ d.r, d.g, d.b }; }
static Vector3 toned(Vector3 c, float k) { return Vector3Scale(c, k); }
static Dye     between(Dye a, Dye b, float t) { return (Dye){ (u8)Lerp(a.r, b.r, t), (u8)Lerp(a.g, b.g, t), (u8)Lerp(a.b, b.b, t) }; }
static bool    alike(Dye a, Dye b) { return abs(a.r - b.r) + abs(a.g - b.g) + abs(a.b - b.b) < 60; }

/* Years of rain, smoke and washing have been at every dye. */
static Dye worn(Dye d)
{
    const Vector3 c = rgb(d);
    const float grey = 0.3f * c.x + 0.55f * c.y + 0.15f * c.z;
    return between((Dye){ (u8)(grey * 1.02f), (u8)(grey * 0.97f), (u8)(grey * 0.88f) }, d, 0.76f);
}

FigurePaint figure_paint_of(u32 seed, FigureGarb garb, bool female, u32 age)
{
    FigurePaint p = { .garb = (u8)garb, .female = female, .age = (u8)PG_MIN(age, 255u), .weave = (u8)choose(seed, 25, 6) };
    memcpy(p.seed, &seed, sizeof seed);
    p.skin = SKINS[choose(seed, 2, COUNT(SKINS))];
    p.eyes = EYES[choose(seed, 5, COUNT(EYES))];
    p.hair = HAIRS[choose(seed, 1, COUNT(HAIRS))];
    if (age > 42) p.hair = between(p.hair, GREY, fminf((float)(age - 42) / 20.0f, 1.0f));
    p.cloth = garb == GARB_ROBE ? ROBES[choose(seed, 20, COUNT(ROBES))] : garb == GARB_RICH ? RICH[choose(seed, 20, COUNT(RICH))] : DYES[choose(seed, 20, COUNT(DYES))];
    p.trim = garb == GARB_RICH ? GILT : garb == GARB_ROBE ? (choose(seed, 21, 2) ? GILT : LINEN) : DYES[choose(seed, 21, COUNT(DYES))];
    if (alike(p.trim, p.cloth)) p.trim = LINEN;
    p.shawl = DYES[choose(seed, 27, COUNT(DYES))];
    if (alike(p.shawl, p.cloth)) p.shawl = between(LINEN, p.shawl, 0.4f);
    p.hood = garb == GARB_ROBE ? between(p.cloth, (Dye){ 0, 0, 0 }, 0.15f) : DYES[choose(seed, 28, COUNT(DYES))];
    p.apron = garb == GARB_APRON_LEATHER ? HIDE : between(LINEN, DYES[choose(seed, 29, COUNT(DYES))], choose(seed, 30, 3) ? 0.12f : 0.45f);
    p.hose = HOSES[choose(seed, 50, COUNT(HOSES))];
    p.cloth = worn(p.cloth); p.trim = worn(p.trim); p.shawl = worn(p.shawl); p.hood = worn(p.hood);
    return p;
}

/* Rows and columns of small blocks, in every cut the same. */
static int row_of(float v) { return (int)floorf(v / FIGURE_BLOCK); }

/* ------------------------------------------------------------------- face */

#define EYE_ROW   93     /* of row_of(y): tools/gen_people_assets.py face() */
#define MOUTH_ROW 88

/* What the shape does not have: cheeks, wrinkles, stubble, freckles, scars. */
static Vector3 paint_face(const FigurePaint *p, int x, int y, Vector3 skin)
{
    const int side = x >= 0 ? x : -1 - x;      /* 0 beside the middle, the same on both sides */
    Vector3 c = skin;
    if (y >= EYE_ROW - 3 && y <= EYE_ROW - 2 && side >= 2 && side <= 4 && pick(p, 7, 3) != 0) c = Vector3Lerp(skin, (Vector3){ 196, 92, 78 }, 0.26f);   /* cold cheeks */
    if (y == EYE_ROW - 1 && side >= 1 && side <= 2) c = toned(skin, p->age > 45 ? 0.74f : p->female ? 0.92f : 0.84f);    /* under the eyes */
    if (p->age > 48 && ((y == EYE_ROW + 4 && side < 4) || (y == EYE_ROW && side == 4) || (y >= MOUTH_ROW && y <= MOUTH_ROW + 1 && side == 3))) c = toned(skin, 0.78f);
    if (pick(p, 8, 5) == 0 && y >= EYE_ROW - 3 && y < EYE_ROW && side <= 4 && speck(x, y, 5) > 0.6f) c = toned(skin, 0.78f);
    if (!p->female && !p->beard && p->age > 18 && pick(p, 9, 2) == 0 && y <= MOUTH_ROW + 1) c = Vector3Lerp(c, rgb(p->hair), 0.18f + 0.22f * speck(x, y, 2));
    if (p->age > 18 && pick(p, 10, p->female ? 14 : 6) == 0 && x == (pick(p, 11, 2) ? 2 : -3) && y != EYE_ROW && y > EYE_ROW - 5 && y < EYE_ROW + 4)
        c = Vector3Lerp(skin, (Vector3){ 232, 172, 160 }, 0.75f);   /* a scar through the brow */
    return c;
}

/* ---------------------------------------------------------------- clothes */

/* `a`: columns round the body, `side`: columns from its middle. */
static Vector3 paint_cloth(const FigurePaint *p, Vector3 at, int a, int y, int side, bool front)
{
    const Vector3 dye = rgb(p->cloth), trim = rgb(p->trim);
    const bool below = at.y < 0.97f, arm = fabsf(at.x) > 0.24f && at.y > 0.99f;
    if (p->garb == GARB_ROBE) return dye;
    if (p->garb == GARB_RICH) return (a * 3 + y) % 12 == 0 && y % 4 == 0 ? rgb(GILT) : dye;            /* brocade */
    Vector3 to = dye;
    switch (p->weave) {
    case 0: if (front && side == 0 && !below && !arm) to = y % 3 == 0 ? rgb(LINEN) : DARK; break;      /* laced */
    case 1: if (front && side == 0 && !below && y % 4 == 0) to = LEATHER; break;                       /* buttons */
    case 2: if (arm) to = rgb(LINEN); else if (front && !below && side < 3) to = rgb(LINEN); else if (front && !below && side == 3) to = toned(dye, 0.62f); break;   /* an open vest */
    case 3: if (a % 4 == 0 && !arm) to = trim; break;                                                  /* striped */
    case 4: if (a % 5 == 0 || y % 7 == 0) to = a % 5 == 0 && y % 7 == 0 ? trim : Vector3Lerp(dye, trim, 0.4f); break;   /* chequered */
    default: if (at.y > 1.30f && !arm) to = Vector3Lerp(dye, trim, 0.8f); break;                       /* a yoke */
    }
    if (arm) {   /* a mended elbow */
        if (pick(p, 41, 3) == (at.x < 0.0f) && at.z < -0.01f && fabsf(at.y - 1.12f) < 0.05f) to = LEATHER;
        return to;
    }
    for (u32 i = 0; i < 1 + pick(p, 26, 3); ++i) {   /* patches */
        const int pa = (int)pick(p, 30 + i * 3, 60) - 30, py = row_of(p->female ? 0.25f : 0.66f) + (int)pick(p, 31 + i * 3, 30);
        const int da = a - pa, dy = y - py;
        if (da < 0 || da > 4 || dy < 0 || dy > 5) continue;
        const bool rim = da == 0 || da == 4 || dy == 0 || dy == 5;
        to = rim && ((da + dy) & 1) ? rgb(LINEN) : toned(rgb(DYES[pick(p, 32 + i * 3, COUNT(DYES))]), 0.85f);
    }
    return to;
}

static Vector3 paint_apron(const FigurePaint *p, Vector3 at, int x, int y, int side)
{
    const Vector3 stuff = rgb(p->apron);
    const bool leather = p->garb == GARB_APRON_LEATHER;
    if (!leather && y == row_of(0.80f) && side > 1 && side < 7) return toned(stuff, 0.70f);             /* a pocket */
    if (leather && speck(x / 2, y / 2, 11) > 0.92f) return toned(stuff, 0.45f);                         /* burns */
    if (!leather && pick(p, 22, 3) && speck(x / 3, y / 3, (int)pick(p, 23, 99)) > 0.90f) return Vector3Lerp(stuff, (Vector3){ 112, 84, 56 }, 0.45f);   /* stains */
    return toned(stuff, 0.92f + 0.14f * speck(x / 2, y / 3, at.z > 0.0f));
}

static Vector3 paint_tabard(const FigurePaint *p, Vector3 at, int y, int side)
{
    if (at.z > 0.0f && abs(y - row_of(1.20f)) + side < 5) return rgb(GILT);                            /* the badge */
    return (at.x >= 0.0f) == (at.z > 0.0f) ? rgb(p->cloth) : rgb(LINEN);
}

void figure_paint_side(const void *data, unsigned char stuff, Vector3 at, Vector3 normal, Vector3 *color)
{
    const FigurePaint *p = data;
    const int x = row_of(at.x), y = row_of(at.y), z = row_of(at.z), side = x >= 0 ? x : -1 - x;
    const float round = atan2f(at.x, at.z), k = speck(x, y, z);
    const int a = (int)floorf(round * 11.0f);
    const float thread = ((x + y + z) & 1) ? 1.03f : 0.97f;
    float light = color->x / 255.0f * 1.12f;
    Vector3 c = { 150, 140, 125 };
    bool cloth = false;      /* gets dirty at the hem */
    switch ((FigureStuff)stuff) {
    case MADE_FACE:  light = Lerp(light, 0.88f, 0.35f); c = at.z > 0.07f && normal.z > 0.5f ? paint_face(p, x, y, rgb(p->skin)) : rgb(p->skin); break;
    case MADE_SKIN:  c = toned(rgb(p->skin), 0.96f + 0.06f * k); break;
    case MADE_HAIR:  c = toned(rgb(p->hair), 0.78f + 0.40f * speck(x, 7, z)); break;
    case MADE_BEARD: c = toned(rgb(p->hair), 0.70f + 0.42f * speck(x, 9, z)); break;
    case MADE_BROW:  c = Vector3Lerp(toned(rgb(p->hair), 0.80f), rgb(p->skin), 0.18f); break;
    case MADE_EYE:   light = 1.0f; c = (Vector3){ 184, 176, 162 }; break;
    case MADE_IRIS:  light = 1.0f; c = toned(rgb(p->eyes), 0.75f); break;
    case MADE_LIP:   c = p->beard ? (Vector3){ 116, 62, 54 } : p->female ? (Vector3){ 190, 92, 84 } : Vector3Lerp(rgb(p->skin), (Vector3){ 150, 78, 68 }, 0.55f); break;
    case MADE_CLOTH: c = toned(paint_cloth(p, at, a, y, side, at.z > 0.06f && normal.z > -0.5f), thread); cloth = true; break;
    case MADE_TRIM:  c = toned(rgb(p->trim), p->garb == GARB_RICH || p->garb == GARB_ROBE ? 0.86f + 0.24f * (float)((a + y) & 1) : thread); cloth = true; break;
    case MADE_LINING: c = toned(rgb(p->cloth), 0.52f); cloth = true; break;
    case MADE_LINEN: c = toned(rgb(LINEN), 0.94f * thread); break;
    case MADE_LEATHER: c = toned(LEATHER, 0.90f + 0.18f * k); break;
    case MADE_DARK_LEATHER: c = toned(DARK_LEATHER, 0.90f + 0.18f * k); break;
    case MADE_METAL: c = toned(IRON, 0.82f + 0.30f * k); if (k > 0.93f) c = Vector3Lerp(c, (Vector3){ 122, 72, 44 }, 0.6f); break;   /* rust */
    case MADE_GOLD:  c = toned(rgb(GILT), 0.86f + 0.24f * k); break;
    case MADE_STRAW: c = toned((Vector3){ 160, 134, 82 }, (a + y) & 1 ? 1.04f : 0.78f); break;
    case MADE_HOSE:
        c = toned(rgb(p->hose), thread);
        if (pick(p, 51, 3) == 0 && at.y < 0.48f) c = toned(rgb(LINEN), (y + (x >> 1)) % 3 == 0 ? 0.42f : 0.72f);   /* leg wraps */
        if (pick(p, 52, 4) == (at.x < 0.0f) && at.z > 0.0f && at.y > 0.44f && at.y < 0.57f) c = LEATHER;            /* a mended knee */
        cloth = true;
        break;
    case MADE_BOOT:
        c = toned(DARK_LEATHER, 0.90f + 0.10f * (float)pick(p, 53, 5));
        if (at.z > 0.05f && y % 3 == 0 && at.y > 0.07f) c = toned(LEATHER, 1.15f);   /* laces */
        cloth = true;
        break;
    case MADE_FUR:   c = toned((Vector3){ 122, 96, 72 }, 0.62f + 0.70f * k); break;
    case MADE_ROPE:  c = toned((Vector3){ 168, 144, 98 }, (a + y) & 1 ? 1.0f : 0.72f); break;
    case MADE_HOOD:  c = toned(rgb(p->hood), thread * (0.94f + 0.10f * k)); break;
    case MADE_APRON: c = paint_apron(p, at, x, y, side); cloth = p->female != 0; break;
    case MADE_TABARD: c = toned(paint_tabard(p, at, y, side), thread); break;
    case MADE_WOOD:  c = toned((Vector3){ 128, 92, 58 }, 0.84f + 0.30f * speck(x, y / 4, z)); break;
    case MADE_PAPER: c = toned((Vector3){ 214, 202, 166 }, x % 2 && y % 2 ? 0.86f : 1.0f); break;
    case MADE_MAIL:  c = toned(IRON, ((a + y) & 1) ? 0.88f : 0.56f); break;
    case MADE_SHAWL: c = toned(rgb(p->shawl), thread * (pick(p, 60, 2) && (a % 4 == 0 || y % 5 == 0) ? 0.76f : 1.0f)); break;
    case MADE_GREEN: c = toned((Vector3){ 92, 124, 62 }, 0.70f + 0.55f * k); break;
    case MADE_WATER: light = 1.0f; c = toned((Vector3){ 52, 70, 86 }, 0.90f + 0.20f * k); break;
    case MADE_PLAIN: break;
    }
    if (p->soot && k > 0.70f && stuff != MADE_EYE && stuff != MADE_IRIS && at.y > 0.3f) c = Vector3Lerp(c, DARK, stuff == MADE_FACE ? 0.24f : 0.36f);
    c = toned(c, light);
    if (cloth && k < 0.9f * Clamp(1.0f - at.y / (p->female ? 0.34f : 0.26f), 0.0f, 1.0f)) c = Vector3Lerp(c, MUD, 0.62f);
    *color = c;
}
