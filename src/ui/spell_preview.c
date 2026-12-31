/* spell_preview.c - the scrying mirror: a spell played from its parts.
 *
 * The scene is laid out in art pixels inside the 200x150 frame: the mage on
 * the left, three foes on the right, all standing on GROUND. One loop lasts
 * LOOP seconds. Every beat is placed on that clock from the spell's form,
 * and drawn from the element's colour and particle, so the same code shows a
 * frost bolt that splinters and a grave cone that echoes.
 */
#include "spell_preview.h"
#include "ui_art.h"

#include <math.h>
#include <stdio.h>

#define LOOP      3.2f
#define GROUND    114.0f
#define GLASS_X0  10.0f
#define GLASS_Y0  10.0f
#define GLASS_X1  190.0f
#define GLASS_Y1  140.0f
#define MAGE_X    26.0f
#define FOE_COUNT 3

static const float FOE_X[FOE_COUNT] = { 118.0f, 144.0f, 168.0f };

typedef enum Particle { P_SPARK, P_EMBER, P_FROST, P_WISP, P_SMOKE, P_SHARD } Particle;

typedef struct Scene {
    const UiArt *art;
    int x, y, s;           /* frame origin on screen, scale */
    Color ink;             /* the element's colour */
    Particle mote;         /* the element's particle */
} Scene;

/* ----------------------------------------------------------------- helpers */

static float hash01(int i)
{
    unsigned h = (unsigned)i * 2654435761u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (float)(h & 0xffffu) / 65535.0f;
}

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
/* 0..1 while t is inside [from, from + len), else -1 */
static float phase(float t, float from, float len) { return t < from || t >= from + len ? -1.0f : (t - from) / len; }

static Vector2 at(const Scene *sc, float ax, float ay)
{
    return (Vector2){ (float)sc->x + ax * (float)sc->s, (float)sc->y + ay * (float)sc->s };
}

static bool in_glass(float ax, float ay) { return ax > GLASS_X0 && ax < GLASS_X1 && ay > GLASS_Y0 && ay < GLASS_Y1; }

Color spell_preview_element_color(DamageType element)
{
    switch (element) {
    case DAMAGE_NECROTIC:  return (Color){ 120, 255, 140, 255 };
    case DAMAGE_LIGHTNING: return (Color){ 185, 220, 255, 255 };
    case DAMAGE_FIRE:      return (Color){ 255, 150, 60, 255 };
    case DAMAGE_COLD:      return (Color){ 150, 235, 255, 255 };
    case DAMAGE_PHYSICAL: default: return (Color){ 210, 205, 215, 255 };
    }
}

static Particle element_mote(DamageType element)
{
    switch (element) {
    case DAMAGE_NECROTIC:  return P_WISP;
    case DAMAGE_LIGHTNING: return P_SPARK;
    case DAMAGE_FIRE:      return P_EMBER;
    case DAMAGE_COLD:      return P_FROST;
    case DAMAGE_PHYSICAL: default: return P_SHARD;
    }
}

/* One particle sprite, centred on (ax, ay). age 0..1 picks the frame. */
static void mote(const Scene *sc, Particle kind, float ax, float ay, float age, float alpha)
{
    if (!in_glass(ax, ay) || age < 0.0f || age >= 1.0f || alpha <= 0.0f) return;
    const Texture2D *tex = &sc->art->tex[UI_SCRY_PARTICLES];
    int frame = (int)kind * 4 + (int)(age * 4.0f);
    Vector2 p = at(sc, ax - 4.0f, ay - 4.0f);
    if (!tex->id) { DrawRectangleV(p, (Vector2){ 2.0f * sc->s, 2.0f * sc->s }, ColorAlpha(sc->ink, alpha)); return; }
    Rectangle src = { (float)(frame * 8), 0, 8, 8 };
    Rectangle dst = { p.x, p.y, 8.0f * sc->s, 8.0f * sc->s };
    DrawTexturePro(*tex, src, dst, (Vector2){ 0, 0 }, 0.0f, ColorAlpha(WHITE, clamp01(alpha)));
}

static void sprite(const Scene *sc, UiTex t, int frames, int frame, float ax, float ay, Color tint, bool flip)
{
    const Texture2D *tex = &sc->art->tex[t];
    if (!tex->id) return;
    float fw = (float)(tex->width / frames);
    Rectangle src = { fw * (float)frame, 0, flip ? -fw : fw, (float)tex->height };
    Vector2 p = at(sc, ax, ay);
    Rectangle dst = { p.x, p.y, fw * sc->s, (float)tex->height * sc->s };
    DrawTexturePro(*tex, src, dst, (Vector2){ 0, 0 }, 0.0f, tint);
}

static void glow_line(const Scene *sc, float x0, float y0, float x1, float y1, float thick, Color c)
{
    DrawLineEx(at(sc, x0, y0), at(sc, x1, y1), thick * 2.2f * sc->s, ColorAlpha(c, (float)c.a / 255.0f * 0.25f));
    DrawLineEx(at(sc, x0, y0), at(sc, x1, y1), thick * sc->s, c);
}

/* A jagged bolt of light between two points; `seed` keeps its shape for a beat. */
static void zigzag(const Scene *sc, float x0, float y0, float x1, float y1, int seed, Color c)
{
    const int steps = 6;
    float px = x0, py = y0;
    for (int i = 1; i <= steps; ++i) {
        float t = (float)i / steps;
        float nx = lerpf(x0, x1, t), ny = lerpf(y0, y1, t);
        if (i < steps) { nx += (hash01(seed * 31 + i) - 0.5f) * 7.0f; ny += (hash01(seed * 17 + i) - 0.5f) * 7.0f; }
        glow_line(sc, px, py, nx, ny, 1.0f, c);
        px = nx; py = ny;
    }
}

static void ring(const Scene *sc, float ax, float ay, float r, float thick, Color c)
{
    Vector2 p = at(sc, ax, ay);
    float rr = r * sc->s;
    DrawRingLines(p, rr - thick * sc->s * 0.5f, rr + thick * sc->s * 0.5f, 0, 360, 36, c);
    DrawRing(p, rr - thick * sc->s * 0.5f, rr + thick * sc->s * 0.5f, 0, 360, 36, ColorAlpha(c, (float)c.a / 255.0f * 0.5f));
}

/* A flat ellipse on the ground: the casting glyph and blast rings. */
static void ground_ring(const Scene *sc, float ax, float r, Color c)
{
    Vector2 p = at(sc, ax, GROUND);
    DrawEllipseLines((int)p.x, (int)p.y, r * sc->s, r * 0.32f * sc->s, c);
    DrawEllipseLines((int)p.x, (int)p.y, (r - 1.0f) * sc->s, (r - 1.0f) * 0.32f * sc->s, ColorAlpha(c, (float)c.a / 510.0f));
}

static void label(const Scene *sc, const char *text, float ax, float ay, Color c)
{
    int size = 5 * sc->s;
    Vector2 p = at(sc, ax, ay);
    int w = ui_label_width(text, size);
    ui_label(text, (int)p.x - w / 2 + 1, (int)p.y + 1, size, ColorAlpha(BLACK, (float)c.a / 255.0f));
    ui_label(text, (int)p.x - w / 2, (int)p.y, size, c);
}

/* ------------------------------------------------------------------- beats */

typedef struct Beats {
    float cast;          /* the mage casts */
    float hit;           /* the first hit lands on foe 0 (or the burst) */
    float kill;          /* foe 0 falls, when a kill trigger wants to show; <0 never */
    bool  foe_hit[FOE_COUNT];
    float foe_hit_at[FOE_COUNT];
} Beats;

static void mark_hit(Beats *b, int foe, float when)
{
    if (foe < 0 || foe >= FOE_COUNT) return;
    if (!b->foe_hit[foe] || when < b->foe_hit_at[foe]) b->foe_hit_at[foe] = when;
    b->foe_hit[foe] = true;
}

static float foe_cx(int i) { return FOE_X[i] + 7.0f; }
static float foe_cy(void) { return GROUND - 12.0f; }

/* Where the mage stands: blink jumps in among the foes, the mantle walks in. */
static float mage_x(const SpellPreview *p, float t, float cast)
{
    if (p->shape == SPELL_SHAPE_BLINK) return t >= cast + 0.25f ? FOE_X[0] - 18.0f : MAGE_X;
    if (p->shape == SPELL_SHAPE_NOVA) return FOE_X[0] - 30.0f;   /* a melee burst: stand in close */
    if (p->shape == SPELL_SHAPE_AURA) return lerpf(MAGE_X, FOE_X[0] - 22.0f, clamp01((t - cast - 0.2f) / 0.5f));
    return MAGE_X;
}

/* The spell's own motion, from cast to hit. `ghost` draws an echo. */
static void play_form(const Scene *sc, const SpellPreview *p, float t, float cast, float alpha, Beats *b, bool ghost)
{
    Color ink = ColorAlpha(sc->ink, alpha);
    float hx = MAGE_X + 14.0f, hy = GROUND - 22.0f;   /* the staff's tip */
    const SpellEffects *e = &p->eff;

    switch (p->shape) {
    case SPELL_SHAPE_PROJECTILE: {
        int shots = 1 + (e->splinters ? 2 : 0);
        for (int k = 0; k < shots; ++k) {
            int foe = k;
            float flight = 0.32f + 0.05f * (float)k;
            float f = phase(t, cast, flight);
            if (!ghost) mark_hit(b, foe, cast + flight);
            if (f < 0.0f) continue;
            float tx = foe_cx(foe), ty = foe_cy() - (k == 1 ? 4.0f : k == 2 ? -3.0f : 0.0f);
            float bx = lerpf(hx, tx, f), by = lerpf(hy, ty, f) - sinf(f * PI) * (k ? 5.0f : 2.0f);
            for (int i = 0; i < 5; ++i) {   /* the trail: older motes behind */
                float ft = clamp01(f - 0.06f * (float)(i + 1));
                mote(sc, sc->mote, lerpf(hx, tx, ft), lerpf(hy, ty, ft) - sinf(ft * PI) * (k ? 5.0f : 2.0f),
                     0.25f + 0.15f * (float)i, alpha * (1.0f - 0.18f * (float)i));
            }
            DrawCircleV(at(sc, bx, by), 2.2f * sc->s, ink);
            DrawCircleV(at(sc, bx, by), 4.0f * sc->s, ColorAlpha(sc->ink, alpha * 0.25f));
        }
        break;
    }
    case SPELL_SHAPE_CONE: {
        float f = phase(t, cast, 0.28f);
        if (!ghost) { mark_hit(b, 0, cast + 0.2f); }
        if (f < 0.0f) break;
        float reach = lerpf(10.0f, foe_cx(0) - hx + 6.0f, f);
        Vector2 a = at(sc, hx, hy + 4.0f), c1 = at(sc, hx + reach, hy - 10.0f * f - 2.0f), c2 = at(sc, hx + reach, hy + 18.0f * f + 4.0f);
        DrawTriangle(a, c2, c1, ColorAlpha(sc->ink, alpha * 0.22f * (1.0f - f * 0.6f)));
        for (int i = 0; i < 14; ++i) {
            float rf = hash01(i * 7 + 3), ry = hash01(i * 13 + 5);
            float px = hx + reach * clamp01(f * (0.6f + rf * 0.6f)), py = hy + lerpf(-8.0f, 16.0f, ry) * f;
            mote(sc, sc->mote, px, py, f * 0.9f, alpha);
        }
        break;
    }
    case SPELL_SHAPE_STRIKE: {
        float delay = p->strike_delay < 0.25f ? 0.25f : p->strike_delay > 0.7f ? 0.7f : p->strike_delay;
        int strikes = 1 + (e->splinters ? 2 : 0);
        for (int k = 0; k < strikes; ++k) {
            float land = cast + delay + 0.06f * (float)k;
            if (!ghost) mark_hit(b, k, land);
            float mark = phase(t, cast, land - cast);
            if (mark >= 0.0f) {   /* the warning glyph on the ground, closing in */
                ground_ring(sc, foe_cx(k), lerpf(14.0f, 7.0f, mark), ColorAlpha(sc->ink, alpha * (0.4f + 0.5f * mark)));
            }
            float f = phase(t, land - 0.08f, 0.3f);
            if (f < 0.0f) continue;
            float top = GLASS_Y0 + 2.0f;
            if (p->element == DAMAGE_LIGHTNING || p->element == DAMAGE_PHYSICAL)
                zigzag(sc, foe_cx(k) + 2.0f, top, foe_cx(k), foe_cy(), (int)(cast * 10.0f) + k, ColorAlpha(sc->ink, alpha * (1.0f - f)));
            else
                glow_line(sc, foe_cx(k), top, foe_cx(k), GROUND, 4.0f * (1.0f - f), ColorAlpha(sc->ink, alpha * (1.0f - f) * 0.8f));
            for (int i = 0; i < 6; ++i)
                mote(sc, sc->mote, foe_cx(k) + (hash01(i + k * 9) - 0.5f) * 14.0f, GROUND - 2.0f - f * 18.0f * hash01(i * 3 + k), f, alpha);
        }
        break;
    }
    case SPELL_SHAPE_SUMMON: {
        float rise = phase(t, cast, 0.5f);
        float walk = clamp01((t - cast - 0.5f) / 0.5f);
        float sx = lerpf(48.0f, FOE_X[0] - 14.0f, walk);
        if (!ghost) mark_hit(b, 0, cast + 1.05f);
        if (t < cast) break;
        int frame = rise >= 0.0f ? (int)(rise * 4.0f) : 3;
        float bob = walk > 0.0f && walk < 1.0f ? (float)((int)(t * 8.0f) % 2) : 0.0f;
        sprite(sc, UI_SCRY_SKELETON, 4, frame, sx, GROUND - 20.0f - bob, ColorAlpha(WHITE, alpha), false);
        if (rise >= 0.0f) for (int i = 0; i < 4; ++i) mote(sc, sc->mote, sx + 3.0f + 3.0f * (float)i, GROUND - 2.0f - rise * 6.0f, rise, alpha);
        float swing = phase(t, cast + 1.0f, 0.15f);
        if (swing >= 0.0f) glow_line(sc, sx + 12.0f, GROUND - 16.0f, sx + 18.0f, GROUND - 8.0f, 1.0f, ink);
        break;
    }
    case SPELL_SHAPE_CORPSE: {
        /* a corpse lies between the foes; the burst catches the two beside it */
        float cx = (foe_cx(0) + foe_cx(1)) * 0.5f;
        float f = phase(t, cast + 0.15f, 0.35f);
        if (!ghost) { mark_hit(b, 0, cast + 0.2f); mark_hit(b, 1, cast + 0.22f); }
        if (t < cast + 0.15f) {
            DrawEllipse((int)at(sc, cx, GROUND - 1.0f).x, (int)at(sc, cx, GROUND - 1.0f).y, 6.0f * sc->s, 2.0f * sc->s,
                        ColorAlpha((Color){ 70, 60, 55, 255 }, alpha));
            break;
        }
        if (f < 0.0f) break;
        ring(sc, cx, GROUND - 6.0f, 4.0f + 18.0f * f, 2.0f, ColorAlpha(sc->ink, alpha * (1.0f - f)));
        for (int i = 0; i < 10; ++i) {
            float ang = (float)i / 10.0f * 2.0f * PI;
            mote(sc, sc->mote, cx + cosf(ang) * 20.0f * f, GROUND - 6.0f + sinf(ang) * 12.0f * f, f, alpha);
        }
        break;
    }
    case SPELL_SHAPE_BLINK: {
        /* the mage tears through the dark and lands among the foes; the rift bursts on both ends */
        float out = phase(t, cast, 0.25f);
        if (out >= 0.0f) {
            ring(sc, MAGE_X + 7.0f, GROUND - 12.0f, 3.0f + 10.0f * out, 2.0f, ColorAlpha(sc->ink, alpha * (1.0f - out)));
            for (int i = 0; i < 6; ++i) {   /* the void streak along the path */
                float ft = clamp01(out * 1.4f - 0.1f * (float)i);
                mote(sc, P_SMOKE, lerpf(MAGE_X + 7.0f, FOE_X[0] - 8.0f, ft), GROUND - 12.0f - sinf(ft * PI) * 6.0f, ft, alpha * 0.9f);
            }
        }
        if (!ghost) { mark_hit(b, 0, cast + 0.3f); mark_hit(b, 1, cast + 0.33f); }
        float f = phase(t, cast + 0.25f, 0.4f);
        if (f < 0.0f) break;
        float cx = FOE_X[0] - 4.0f;
        ring(sc, cx, GROUND - 10.0f, 4.0f + 24.0f * f, 2.5f * (1.0f - f) + 0.5f, ColorAlpha(sc->ink, alpha * (1.0f - f)));
        ring(sc, cx, GROUND - 10.0f, 2.0f + 14.0f * f, 1.0f, ColorAlpha(WHITE, alpha * 0.6f * (1.0f - f)));
        for (int i = 0; i < 10; ++i) {
            float ang = (float)i / 10.0f * 2.0f * PI;
            mote(sc, sc->mote, cx + cosf(ang) * 22.0f * f, GROUND - 10.0f + sinf(ang) * 10.0f * f, f, alpha);
        }
        break;
    }
    case SPELL_SHAPE_NOVA: {
        /* the mage stands in close; a ring of frost bursts along the ground and catches the near foes */
        float cx = mage_x(p, t, cast) + 7.0f;
        float reach = foe_cx(1) - cx + 4.0f;
        float f = phase(t, cast, 0.55f);
        if (!ghost) { mark_hit(b, 0, cast + 0.55f * (foe_cx(0) - cx) / reach); mark_hit(b, 1, cast + 0.5f); }
        if (f < 0.0f) break;
        float r = 4.0f + reach * f;
        DrawEllipse((int)at(sc, cx, GROUND).x, (int)at(sc, cx, GROUND).y, r * sc->s, r * 0.22f * sc->s, ColorAlpha(sc->ink, alpha * 0.18f * (1.0f - f)));
        ground_ring(sc, cx, r, ColorAlpha(sc->ink, alpha * (1.0f - f * 0.6f)));
        ground_ring(sc, cx, r * 0.8f, ColorAlpha(WHITE, alpha * 0.5f * (1.0f - f)));
        for (int i = 0; i < 9; ++i) {   /* ice spikes thrust up along the front of the ring */
            float side = (i % 2 ? 1.0f : -1.0f);
            float sx = cx + side * r * (0.75f + 0.25f * hash01(i * 7));
            float hgt = (5.0f + 6.0f * hash01(i * 3)) * (1.0f - f);
            if (side < 0.0f && sx < GLASS_X0) continue;
            glow_line(sc, sx, GROUND, sx + side * 1.5f, GROUND - hgt, 1.2f, ColorAlpha(WHITE, alpha * (1.0f - f)));
            mote(sc, sc->mote, sx, GROUND - hgt - 2.0f, f, alpha * 0.9f);
        }
        DrawCircleV(at(sc, cx, GROUND - 12.0f), 14.0f * (1.0f - f) * sc->s, ColorAlpha(WHITE, alpha * 0.15f * (1.0f - f)));
        break;
    }
    case SPELL_SHAPE_ZONE: {
        if (p->zone_kind == SPELL_ZONE_TOTEM) {
            /* a stone totem rises before the foes and lashes them with lightning */
            float tx = 86.0f;
            float rise = clamp01((t - cast) / 0.3f);
            if (t < cast) break;
            float top = GROUND - 20.0f * rise;
            DrawRectangleV(at(sc, tx - 2.5f, top), (Vector2){ 5.0f * sc->s, (GROUND - top) * sc->s }, ColorAlpha((Color){ 70, 66, 74, 255 }, alpha));
            DrawRectangleV(at(sc, tx - 2.5f, top + 6.0f * rise), (Vector2){ 5.0f * sc->s, 2.0f * sc->s }, ColorAlpha(sc->ink, alpha));
            DrawCircleV(at(sc, tx, top - 2.0f), 2.0f * sc->s, ColorAlpha(sc->ink, alpha));
            DrawCircleV(at(sc, tx, top - 2.0f), 5.0f * sc->s, ColorAlpha(sc->ink, alpha * 0.2f));
            for (int z = 0; z < 3; ++z) {
                float at_t = cast + 0.4f + 0.45f * (float)z;
                int foe = z % FOE_COUNT;
                if (!ghost) mark_hit(b, foe, at_t);
                float f = phase(t, at_t, 0.18f);
                if (f >= 0.0f) zigzag(sc, tx, top - 2.0f, foe_cx(foe), foe_cy(), z * 31 + 5, ColorAlpha(sc->ink, alpha * (1.0f - f)));
            }
        } else {
            /* a maw of the void opens among the foes, drags them in and collapses */
            float cx = foe_cx(1), cy = GROUND - 4.0f;
            float open = clamp01((t - cast - 0.1f) / 0.3f);
            if (t < cast + 0.1f) break;
            float life = t - cast;
            float collapse = phase(t, cast + 1.6f, 0.35f);
            float r = 22.0f * open * (collapse >= 0.0f ? 1.0f - collapse : life < 1.6f ? 1.0f : 0.0f);
            if (r > 0.5f) {
                DrawEllipse((int)at(sc, cx, cy).x, (int)at(sc, cx, cy).y, r * sc->s, r * 0.35f * sc->s, ColorAlpha((Color){ 8, 4, 14, 255 }, alpha * 0.85f));
                DrawEllipseLines((int)at(sc, cx, cy).x, (int)at(sc, cx, cy).y, r * sc->s, r * 0.35f * sc->s, ColorAlpha(sc->ink, alpha));
                for (int i = 0; i < 8; ++i) {   /* motes spiral into the throat */
                    float a = fmodf(life * 0.9f + hash01(i * 11), 1.0f);
                    float ang = hash01(i * 5) * 2.0f * PI + a * 3.0f;
                    mote(sc, sc->mote, cx + cosf(ang) * r * 1.6f * (1.0f - a), cy - 4.0f + sinf(ang) * 6.0f * (1.0f - a), a, alpha);
                }
            }
            if (!ghost) { mark_hit(b, 0, cast + 0.6f); mark_hit(b, 1, cast + 0.6f); mark_hit(b, 2, cast + 0.62f); }
            if (collapse >= 0.0f) {
                ring(sc, cx, cy - 6.0f, 4.0f + 30.0f * collapse, 2.0f, ColorAlpha(sc->ink, alpha * (1.0f - collapse)));
                if (collapse < 0.3f) label(sc, "collapse", cx, GROUND - 38.0f, ColorAlpha(sc->ink, alpha));
            }
        }
        break;
    }
    case SPELL_SHAPE_BEAM: {
        /* a held beam from the staff that runs through every foe in the line */
        float f = phase(t, cast, 1.4f);
        if (!ghost) for (int i = 0; i < FOE_COUNT; ++i) mark_hit(b, i, cast + 0.05f + 0.02f * (float)i);
        if (f < 0.0f) break;
        float fade = f > 0.85f ? (1.0f - f) / 0.15f : 1.0f;
        float end = GLASS_X1 - 2.0f;
        float wob = sinf(t * 40.0f) * 0.5f;
        glow_line(sc, hx, hy, end, hy + 6.0f + wob, 3.5f, ColorAlpha(sc->ink, alpha * 0.25f * fade));
        glow_line(sc, hx, hy, end, hy + 6.0f + wob, 1.2f, ColorAlpha(sc->ink, alpha * fade));
        glow_line(sc, hx, hy, end, hy + 6.0f, 0.5f, ColorAlpha(WHITE, alpha * 0.8f * fade));
        for (int i = 0; i < 8; ++i) {   /* the stolen life flows back to the mage */
            float a = fmodf(t * 1.6f + hash01(i * 7), 1.0f);
            float x = lerpf(end - 20.0f, hx, a);
            mote(sc, sc->mote, x, hy + 6.0f * (x - hx) / (end - hx) - 2.0f + sinf(a * 9.0f + (float)i) * 2.0f, a, alpha * fade);
        }
        break;
    }
    case SPELL_SHAPE_AURA: {
        /* a mantle of fire wraps the mage and scorches whatever stands close */
        if (t < cast) break;
        float grow = clamp01((t - cast) / 0.25f);
        float cx = mage_x(p, t, cast) + 7.0f;
        float r = 26.0f * grow;
        ground_ring(sc, cx, r, ColorAlpha(sc->ink, alpha * 0.5f));
        for (int i = 0; i < 14; ++i) {
            float a = fmodf(t * 1.3f + hash01(i * 3), 1.0f);
            float ang = hash01(i * 9) * 2.0f * PI + t * 1.5f;
            float rr = r * (0.4f + 0.6f * hash01(i * 13));
            mote(sc, sc->mote, cx + cosf(ang) * rr, GROUND - 2.0f - a * 22.0f, a, alpha);
        }
        DrawCircleV(at(sc, cx, GROUND - 12.0f), 13.0f * grow * sc->s, ColorAlpha(sc->ink, alpha * 0.12f));
        /* walk in among the foes: the mantle burns in pulses */
        for (int pz = 0; pz < 3; ++pz) {
            float pt = cast + 0.5f + 0.5f * (float)pz;
            if (!ghost) mark_hit(b, 0, cast + 0.5f);
            float f = phase(t, pt, 0.3f);
            if (f >= 0.0f) ring(sc, cx, GROUND - 10.0f, r * f, 1.5f, ColorAlpha(sc->ink, alpha * (1.0f - f)));
        }
        break;
    }
    default: break;
    }
}

/* What sticks to a foe after it was hit: shock, burn, chill, leech. */
static void play_conditions(const Scene *sc, const SpellPreview *p, float t, const Beats *b)
{
    const SpellEffects *e = &p->eff;
    for (int i = 0; i < FOE_COUNT; ++i) {
        if (!b->foe_hit[i]) continue;
        float since = t - b->foe_hit_at[i];
        if (since < 0.0f || since > 2.0f) continue;
        if (b->kill >= 0.0f && i == 0 && t > b->kill) continue;
        float cx = foe_cx(i), cy = foe_cy();
        if (e->shock)
            for (int k = 0; k < 3; ++k) {
                float a = fmodf(since * 3.0f + hash01(i * 5 + k), 1.0f);
                mote(sc, P_SPARK, cx + (hash01(k * 11 + (int)(since * 6.0f)) - 0.5f) * 12.0f,
                     cy + (hash01(k * 3 + (int)(since * 6.0f)) - 0.5f) * 16.0f, a, 0.9f);
            }
        if (e->ignite)
            for (int k = 0; k < 4; ++k) {
                float a = fmodf(since * 1.6f + hash01(i * 7 + k), 1.0f);
                mote(sc, P_EMBER, cx - 5.0f + 3.5f * (float)k, cy + 8.0f - a * 18.0f, a, 1.0f - since / 2.0f);
            }
        if (e->chill)
            for (int k = 0; k < 3; ++k) {
                float a = fmodf(since * 0.9f + hash01(i * 3 + k), 1.0f);
                mote(sc, P_FROST, cx - 6.0f + 6.0f * (float)k, cy - 14.0f + a * 20.0f, a, 0.85f);
            }
        if (e->leech && i == 0) {
            float f = clamp01(since / 0.6f);
            for (int k = 0; k < 3; ++k) {
                float ff = clamp01(f - 0.12f * (float)k);
                if (ff <= 0.0f || ff >= 1.0f) continue;
                mote(sc, P_WISP, lerpf(cx, MAGE_X + 8.0f, ff), lerpf(cy, GROUND - 16.0f, ff) - sinf(ff * PI) * 18.0f, ff, 1.0f);
            }
        }
    }
}

/* What a hit sets off at once: arcs, blasts, a freeze. */
static void play_on_hit(const Scene *sc, const SpellPreview *p, float t, Beats *b)
{
    const SpellEffects *e = &p->eff;
    if (!b->foe_hit[0]) return;
    float h = b->foe_hit_at[0];
    if (e->chain_targets) {
        int hops = e->chain_targets > 2 ? FOE_COUNT - 1 : (int)e->chain_targets;
        for (int k = 0; k < hops && k + 1 < FOE_COUNT; ++k) {
            float f = phase(t, h + 0.06f * (float)(k + 1), 0.22f);
            mark_hit(b, k + 1, h + 0.06f * (float)(k + 1));
            if (f < 0.0f) continue;
            zigzag(sc, foe_cx(k), foe_cy(), foe_cx(k + 1), foe_cy(), (int)(t * 20.0f) + k,
                   ColorAlpha((Color){ 190, 225, 255, 255 }, 1.0f - f));
        }
        if (e->chain_targets > 2) {   /* the milestone: the arc doubles back */
            float f = phase(t, h + 0.24f, 0.2f);
            if (f >= 0.0f) zigzag(sc, foe_cx(2), foe_cy() - 6.0f, foe_cx(0), foe_cy() - 8.0f, (int)(t * 20.0f) + 9,
                                  ColorAlpha((Color){ 190, 225, 255, 255 }, 1.0f - f));
        }
    }
    if (e->detonate_damage) {
        float radius = 12.0f * fx_to_float(e->detonate_radius) / 1.0f;
        float f = phase(t, h + 0.02f, 0.3f);
        if (radius > 26.0f) radius = 26.0f;
        if (f >= 0.0f) {
            ring(sc, foe_cx(0), foe_cy(), radius * f + 3.0f, 2.0f, ColorAlpha((Color){ 255, 160, 70, 255 }, 1.0f - f));
            for (int k = 0; k < 8; ++k) {
                float ang = (float)k / 8.0f * 2.0f * PI;
                mote(sc, P_EMBER, foe_cx(0) + cosf(ang) * radius * f, foe_cy() + sinf(ang) * radius * f, f, 1.0f);
            }
        }
        if (radius >= 22.0f) mark_hit(b, 1, h + 0.12f);
    }
    if (e->freeze_ticks) {   /* the second touch on a slowed foe locks it in ice */
        float f = phase(t, h + 0.55f, (float)e->freeze_ticks / 60.0f + 0.2f);
        if (f >= 0.0f && !(b->kill >= 0.0f && t > b->kill)) {
            Vector2 p0 = at(sc, FOE_X[0] - 2.0f, GROUND - 24.0f);
            Rectangle ice = { p0.x, p0.y, 18.0f * sc->s, 24.0f * sc->s };
            DrawRectangleRec(ice, ColorAlpha((Color){ 150, 225, 255, 255 }, 0.30f));
            DrawRectangleLinesEx(ice, (float)sc->s, ColorAlpha((Color){ 210, 245, 255, 255 }, 0.9f));
            DrawLineEx((Vector2){ ice.x + ice.width * 0.2f, ice.y + 3.0f * sc->s }, (Vector2){ ice.x + ice.width * 0.5f, ice.y + 9.0f * sc->s },
                       (float)sc->s, ColorAlpha(WHITE, 0.6f));
            if (f < 0.25f) label(sc, "frozen", foe_cx(0), GROUND - 34.0f, (Color){ 200, 240, 255, 255 });
        }
    }
}

/* The fall of foe 0 and what it sets off: lightning, a rising skeleton, a pyre. */
static void play_on_kill(const Scene *sc, const SpellPreview *p, float t, const Beats *b)
{
    const SpellEffects *e = &p->eff;
    if (b->kill < 0.0f || t < b->kill) return;
    float k = t - b->kill;
    float puff = phase(k, 0.0f, 0.4f);
    if (puff >= 0.0f) for (int i = 0; i < 5; ++i)
        mote(sc, P_SMOKE, foe_cx(0) - 6.0f + 3.0f * (float)i, GROUND - 4.0f - puff * 8.0f, puff, 0.9f);
    if (e->stormcall_damage) {
        float f = phase(k, 0.15f, 0.3f);
        if (f >= 0.0f) {
            zigzag(sc, foe_cx(1) + 4.0f, GLASS_Y0 + 2.0f, foe_cx(1), foe_cy(), 77, ColorAlpha((Color){ 200, 230, 255, 255 }, 1.0f - f));
            if (f < 0.5f) DrawRectangle(sc->x + (int)(GLASS_X0 * sc->s), sc->y + (int)(GLASS_Y0 * sc->s),
                                        (int)((GLASS_X1 - GLASS_X0) * sc->s), (int)((GLASS_Y1 - GLASS_Y0) * sc->s),
                                        ColorAlpha((Color){ 180, 210, 255, 255 }, 0.08f * (1.0f - f * 2.0f)));
        }
    }
    if (e->pyre_damage) {
        float f = clamp01(k / 0.6f);
        for (int i = 0; i < 9; ++i) {
            float a = fmodf(k * 1.4f + hash01(i * 3), 1.0f);
            float x = lerpf(foe_cx(0), foe_cx(1 + i % 2), f * hash01(i * 5 + 1));
            mote(sc, P_EMBER, x, GROUND - 2.0f - a * 14.0f, a, 1.0f - k / 1.6f);
        }
    }
    if (e->raise_chance) {
        float rise = clamp01((k - 0.15f) / 0.5f);
        if (k > 0.15f) {
            sprite(sc, UI_SCRY_SKELETON, 4, (int)(rise * 3.99f), FOE_X[0], GROUND - 20.0f, WHITE, true);
            if (rise < 1.0f) label(sc, TextFormat("%u%% rise", (unsigned)e->raise_chance), foe_cx(0), GROUND - 34.0f,
                                   (Color){ 150, 255, 160, 255 });
        }
    }
}

/* ------------------------------------------------------------------- scene */

/* The maw drags the outer foes in toward its throat. */
static float foe_pull(const SpellPreview *p, float t, float cast, int i)
{
    if (!p->valid || p->shape != SPELL_SHAPE_ZONE || p->zone_kind != SPELL_ZONE_MAW) return 0.0f;
    float k = clamp01((t - cast - 0.35f) / 1.2f);
    return (FOE_X[1] - FOE_X[i]) * 0.6f * k * (2.0f - k);
}

static void draw_foes(const Scene *sc, const SpellPreview *p, float t, const Beats *b)
{
    for (int i = 0; i < FOE_COUNT; ++i) {
        float since = b->foe_hit[i] ? t - b->foe_hit_at[i] : -1.0f;
        bool recoil = since >= 0.0f && since < 0.18f;
        Color tint = WHITE;
        if (recoil) tint = (Color){ 255, 255, 255, 255 };
        if (since >= 0.0f && since < 2.0f && b->foe_hit[i]) {
            /* chilled foes go pale blue for as long as the slow lasts */
            tint = recoil ? (Color){ 255, 240, 240, 255 } : tint;
        }
        float fall = 0.0f;
        if (i == 0 && b->kill >= 0.0f && t > b->kill) {
            fall = clamp01((t - b->kill) / 0.3f);
            if (fall >= 1.0f) continue;
        }
        tint.a = (unsigned char)(255.0f * (1.0f - fall));
        sprite(sc, UI_SCRY_FOE, 2, recoil ? 1 : 0, FOE_X[i] + foe_pull(p, t, b->cast, i), GROUND - 22.0f + fall * 6.0f, tint, false);
        if (recoil) {
            Vector2 c = at(sc, foe_cx(i) + foe_pull(p, t, b->cast, i), foe_cy());
            DrawCircleV(c, 7.0f * sc->s, ColorAlpha(WHITE, 0.25f * (1.0f - since / 0.18f)));
        }
    }
}

static void draw_numbers(const Scene *sc, const SpellPreview *p, float t, const Beats *b)
{
    const SpellEffects *e = &p->eff;
    for (int i = 0; i < FOE_COUNT; ++i) {
        if (!b->foe_hit[i]) continue;
        float f = phase(t, b->foe_hit_at[i], 0.7f);
        if (f < 0.0f) continue;
        i32 amount = p->hit_damage;
        if (i > 0 && e->chain_targets && p->shape != SPELL_SHAPE_CORPSE) amount = amount * (i32)e->chain_damage / 100;
        if (i > 0 && e->splinters) amount = p->hit_damage * (i32)e->splinter_damage / 100;
        if (i == 0 && e->ambush) amount += amount * (i32)e->ambush / 100;
        Color c = i == 0 && e->ambush ? (Color){ 255, 214, 110, 255 } : (Color){ 235, 225, 210, 255 };
        c.a = (unsigned char)(255.0f * (1.0f - f * f));
        label(sc, TextFormat("%d", (int)amount), foe_cx(i), GROUND - 30.0f - f * 10.0f, c);
    }
}

static void draw_mage(const Scene *sc, const SpellPreview *p, float t, float cast)
{
    float mx = mage_x(p, t, cast);
    if (p->shape == SPELL_SHAPE_BLINK && phase(t, cast + 0.05f, 0.2f) >= 0.0f) return;   /* inside the rift */
    if (p->eff.on_dash) {   /* Shadowstep: the dash itself casts */
        float d = clamp01(t / 0.25f);
        mx = lerpf(MAGE_X - 14.0f, MAGE_X, d);
        if (d < 1.0f) for (int i = 0; i < 4; ++i) mote(sc, P_SMOKE, mx - 4.0f - 4.0f * (float)i, GROUND - 8.0f - 3.0f * (float)i, d, 0.9f);
    }
    bool casting = t >= cast - 0.05f && t < cast + 0.35f;
    sprite(sc, UI_SCRY_MAGE, 2, casting ? 1 : 0, mx, GROUND - 24.0f, WHITE, false);
    if (p->eff.haste && t > cast && t < cast + 1.5f)   /* speed lines while the haste lasts */
        for (int i = 0; i < 3; ++i) {
            float off = fmodf(t * 40.0f + (float)i * 9.0f, 14.0f);
            glow_line(sc, mx - 4.0f - off, GROUND - 6.0f - 6.0f * (float)i, mx - 1.0f - off, GROUND - 6.0f - 6.0f * (float)i, 0.6f,
                      ColorAlpha((Color){ 190, 150, 240, 255 }, 0.7f));
        }
}

static void draw_glyph(const Scene *sc, float t, float cast, bool broken, float mx)
{
    float f = phase(t, cast - 0.08f, 0.5f);
    if (f < 0.0f) return;
    Color c = broken ? (Color){ 230, 80, 70, 255 } : sc->ink;
    ground_ring(sc, mx + 8.0f, 6.0f + f * 6.0f, ColorAlpha(c, 1.0f - f));
    if (!broken) return;
    Vector2 hand = at(sc, mx + 14.0f, GROUND - 22.0f);
    const Texture2D *tex = &sc->art->tex[UI_CIRCLE_FX_FIZZLE];
    if (tex->id) {
        int frame = (int)(f * 6.0f);
        Rectangle src = { (float)(frame * 32), 0, 32, 32 };
        Rectangle dst = { hand.x - 16.0f * sc->s, hand.y - 16.0f * sc->s, 32.0f * sc->s, 32.0f * sc->s };
        DrawTexturePro(*tex, src, dst, (Vector2){ 0, 0 }, 0.0f, WHITE);
    }
}

void spell_preview_draw(const UiArt *art, int x, int y, int s, const SpellPreview *p, float time)
{
    if (art->tex[UI_SCRY_FRAME].id)
        DrawTextureEx(art->tex[UI_SCRY_FRAME], (Vector2){ (float)x, (float)y }, 0.0f, (float)s, WHITE);
    else
        DrawRectangle(x, y, SPELL_PREVIEW_W * s, SPELL_PREVIEW_H * s, (Color){ 12, 12, 18, 255 });

    Scene sc = { art, x, y, s, spell_preview_element_color(p->element), element_mote(p->element) };
    BeginScissorMode(x + (int)(GLASS_X0 * s), y + (int)(GLASS_Y0 * s),
                     (int)((GLASS_X1 - GLASS_X0) * s), (int)((GLASS_Y1 - GLASS_Y0) * s));

    /* a cold moon and the dead wood behind the foes */
    Vector2 moon = at(&sc, 156.0f, 36.0f);
    DrawCircleV(moon, 13.0f * s, ColorAlpha((Color){ 160, 170, 190, 255 }, 0.06f));
    DrawCircleV(moon, 8.0f * s, (Color){ 120, 126, 140, 255 });
    DrawCircleV((Vector2){ moon.x + 3.0f * s, moon.y - 2.0f * s }, 7.0f * s, (Color){ 14, 16, 22, 255 });
    static const float TREES[][3] = { { 40, 46, 2 }, { 78, 34, 3 }, { 98, 52, 2 }, { 132, 40, 3 }, { 176, 30, 2 } };
    for (int i = 0; i < 5; ++i) {
        float tx = TREES[i][0], top = TREES[i][1], wdt = TREES[i][2];
        Color bark = (Color){ 20, 22, 28, 255 };
        DrawRectangleV(at(&sc, tx, top), (Vector2){ wdt * s, (GROUND - top) * s }, bark);
        DrawLineEx(at(&sc, tx + 1.0f, top + 12.0f), at(&sc, tx + 9.0f, top + 4.0f), (float)s, bark);
        DrawLineEx(at(&sc, tx + 1.0f, top + 20.0f), at(&sc, tx - 7.0f, top + 13.0f), (float)s, bark);
    }
    for (int i = 0; i < 3; ++i) {   /* ground mist drifting */
        float mx = fmodf(time * (4.0f + (float)i) + (float)i * 70.0f, 220.0f) - 20.0f;
        DrawEllipse((int)at(&sc, mx, GROUND - 3.0f).x, (int)at(&sc, mx, GROUND - 3.0f).y, 34.0f * s, 4.0f * s,
                    ColorAlpha((Color){ 90, 100, 110, 255 }, 0.07f));
    }

    /* the ground: a strip of dark earth */
    DrawRectangle(x + (int)(GLASS_X0 * s), y + (int)(GROUND * s), (int)((GLASS_X1 - GLASS_X0) * s), (int)((GLASS_Y1 - GROUND) * s),
                  (Color){ 22, 20, 20, 255 });
    DrawRectangle(x + (int)(GLASS_X0 * s), y + (int)(GROUND * s), (int)((GLASS_X1 - GLASS_X0) * s), s, (Color){ 48, 44, 40, 255 });

    if (p->empty) {
        label(&sc, "an empty slot: forge a spell first", 100.0f, 70.0f, (Color){ 150, 140, 130, 255 });
        EndScissorMode();
        return;
    }

    float t = fmodf(time, LOOP);
    float cast = p->eff.on_dash ? 0.3f : 0.15f;
    Beats b = { cast, -1.0f, -1.0f, { false, false, false }, { 0, 0, 0 } };

    draw_glyph(&sc, t, cast, !p->valid, p->shape == SPELL_SHAPE_BLINK ? MAGE_X : mage_x(p, cast, cast));
    if (p->valid) {
        play_form(&sc, p, t, cast, 1.0f, &b, false);
        if (p->eff.echo_damage) {   /* the echo: the same cast again, a ghost of it */
            play_form(&sc, p, t, cast + 0.4f, 0.45f, &b, true);
            float f = phase(t, cast + 0.4f, 0.4f);
            if (f >= 0.0f) label(&sc, "echo", MAGE_X + 10.0f, GROUND - 36.0f, ColorAlpha((Color){ 140, 255, 160, 255 }, 1.0f - f));
        }
        bool kill_trigger = p->eff.stormcall_damage || p->eff.raise_chance || p->eff.pyre_damage;
        if (kill_trigger && b.foe_hit[0]) b.kill = b.foe_hit_at[0] + 0.85f;
        play_on_hit(&sc, p, t, &b);
        play_conditions(&sc, p, t, &b);
        play_on_kill(&sc, p, t, &b);
    }
    draw_foes(&sc, p, t, &b);
    draw_mage(&sc, p, t, cast);
    if (p->valid) draw_numbers(&sc, p, t, &b);
    else label(&sc, "the circle does not hold", 100.0f, 30.0f, (Color){ 235, 110, 95, 255 });
    EndScissorMode();
}
