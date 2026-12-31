#include "intro_fx.h"
#include "world_render.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>

#define MAX_MOTES    1400
#define GROUND_SIDE  49          /* samples a side ... */
#define GROUND_STEP  0.5f        /* ... this far apart: 24 m around the stage */
#define RUNE_COUNT   8
#define RUNE_PX      32

typedef struct Mote {
    Vector3 pos, vel;
    Vector3 to;                  /* pulled towards this ... */
    float   pull;                /* ... this hard; 0: free */
    float   swirl;               /* turn about the vertical through `to`, rad/s */
    float   drag, lift;
    float   life, span, size;
    Color   color;
    i8      rune;                /* which letter, -1 a soft dot, -2 smoke */
} Mote;

struct IntroFx {
    Mote      motes[MAX_MOTES];
    int       count;
    Texture2D dot, runes;
    Vector3   centre;
    float     ground[GROUND_SIDE][GROUND_SIDE];
    u32       rng;
};

/* --------------------------------------------------------------- set up */

/* Letters of the forgotten tongue: straight cuts, as a knife makes them in
 * wood. Pairs of points on a 4 x 6 grid. */
static const signed char LETTERS[RUNE_COUNT][5][4] = {
    { { 1, 0, 1, 6 }, { 1, 1, 3, 3 }, { 3, 3, 1, 4 } },
    { { 0, 6, 2, 0 }, { 2, 0, 4, 6 }, { 1, 3, 3, 3 } },
    { { 2, 0, 2, 6 }, { 2, 2, 0, 0 }, { 2, 2, 4, 0 }, { 0, 5, 4, 5 } },
    { { 0, 0, 4, 6 }, { 4, 0, 0, 6 }, { 2, 0, 2, 6 } },
    { { 1, 0, 1, 6 }, { 3, 0, 3, 6 }, { 1, 2, 3, 4 } },
    { { 0, 3, 2, 0 }, { 2, 0, 4, 3 }, { 4, 3, 2, 6 }, { 2, 6, 0, 3 }, { 2, 2, 2, 4 } },
    { { 1, 6, 1, 0 }, { 1, 0, 4, 2 }, { 1, 3, 4, 5 } },
    { { 2, 0, 2, 6 }, { 0, 1, 2, 3 }, { 4, 1, 2, 3 }, { 0, 6, 2, 4 }, { 4, 6, 2, 4 } },
};

static Texture2D make_runes(void)
{
    Image img = GenImageColor(RUNE_COUNT * RUNE_PX, RUNE_PX, BLANK);
    for (int r = 0; r < RUNE_COUNT; ++r)
        for (int k = 0; k < 5; ++k) {
            const signed char *l = LETTERS[r][k];
            if (!l[0] && !l[1] && !l[2] && !l[3]) continue;
            Vector2 a = { (float)(r * RUNE_PX) + 6.0f + (float)l[0] * 5.0f, 4.0f + (float)l[1] * 4.0f };
            Vector2 b = { (float)(r * RUNE_PX) + 6.0f + (float)l[2] * 5.0f, 4.0f + (float)l[3] * 4.0f };
            ImageDrawLineEx(&img, a, b, 3, WHITE);
        }
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    return t;
}

IntroFx *intro_fx_create(u64 seed, Vector3 centre)
{
    IntroFx *efx = calloc(1, sizeof *efx);
    if (!efx) return NULL;
    efx->rng = 0x9E3779B9u;
    efx->centre = centre;
    Image img = GenImageGradientRadial(64, 64, 0.0f, WHITE, BLANK);
    efx->dot = LoadTextureFromImage(img);
    UnloadImage(img);
    efx->runes = make_runes();
    for (int j = 0; j < GROUND_SIDE; ++j)
        for (int i = 0; i < GROUND_SIDE; ++i)
            efx->ground[j][i] = world_render_ground(seed, centre.x + (float)(i - GROUND_SIDE / 2) * GROUND_STEP,
                                                   centre.z + (float)(j - GROUND_SIDE / 2) * GROUND_STEP, NULL);
    return efx;
}

void intro_fx_destroy(IntroFx *efx)
{
    if (!efx) return;
    UnloadTexture(efx->dot);
    UnloadTexture(efx->runes);
    free(efx);
}

float intro_fx_random(IntroFx *efx, float lo, float hi)
{
    efx->rng ^= efx->rng << 13;
    efx->rng ^= efx->rng >> 17;
    efx->rng ^= efx->rng << 5;
    return lo + (hi - lo) * (float)(efx->rng >> 8) / 16777216.0f;
}

static float ground_at(const IntroFx *efx, float x, float z)
{
    float u = Clamp((x - efx->centre.x) / GROUND_STEP + GROUND_SIDE / 2, 0.0f, GROUND_SIDE - 1.001f);
    float v = Clamp((z - efx->centre.z) / GROUND_STEP + GROUND_SIDE / 2, 0.0f, GROUND_SIDE - 1.001f);
    int i = (int)u, j = (int)v;
    u -= (float)i;
    v -= (float)j;
    return Lerp(Lerp(efx->ground[j][i], efx->ground[j][i + 1], u), Lerp(efx->ground[j + 1][i], efx->ground[j + 1][i + 1], u), v);
}

/* ------------------------------------------------------------- particles */

static Mote *emit(IntroFx *efx)
{
    if (efx->count == MAX_MOTES) return NULL;
    Mote *m = &efx->motes[efx->count++];
    *m = (Mote){ .rune = -1, .color = INTRO_GREEN };
    return m;
}

static int whole(IntroFx *efx, float n) { return (int)(n + intro_fx_random(efx, 0.0f, 1.0f)); }

static Vector3 in_ball(IntroFx *efx, float r)
{
    float y = intro_fx_random(efx, -1.0f, 1.0f), a = intro_fx_random(efx, 0.0f, 2.0f * PI);
    float w = sqrtf(1.0f - y * y);
    r *= cbrtf(intro_fx_random(efx, 0.0f, 1.0f));
    return (Vector3){ cosf(a) * w * r, y * r, sinf(a) * w * r };
}

static void live(Mote *m, float seconds) { m->life = m->span = seconds; }

void intro_fx_trail(IntroFx *efx, Vector3 from, float spread, float n, Color c)
{
    for (int k = whole(efx, n); k > 0; --k) {
        Mote *m = emit(efx);
        if (!m) return;
        m->pos = Vector3Add(from, in_ball(efx, spread));
        m->vel = in_ball(efx, 0.25f);
        m->lift = 0.18f;
        m->drag = 0.6f;
        m->size = intro_fx_random(efx, 0.02f, 0.06f);
        m->color = c;
        live(m, intro_fx_random(efx, 0.7f, 1.8f));
    }
}

void intro_fx_stream(IntroFx *efx, Vector3 from, Vector3 to, float n, Color c)
{
    for (int k = whole(efx, n); k > 0; --k) {
        Mote *m = emit(efx);
        if (!m) return;
        m->pos = Vector3Add(from, in_ball(efx, 0.2f));
        m->vel = Vector3Add(in_ball(efx, 3.0f), (Vector3){ 0, 1.2f, 0 });
        m->to = to;
        m->pull = 9.0f;
        m->drag = 3.2f;
        m->size = intro_fx_random(efx, 0.03f, 0.09f);
        m->color = c;
        live(m, intro_fx_random(efx, 0.9f, 1.5f));
    }
}

void intro_fx_gather(IntroFx *efx, Vector3 to, float radius, float n, Color c)
{
    for (int k = whole(efx, n); k > 0; --k) {
        Mote *m = emit(efx);
        if (!m) return;
        float a = intro_fx_random(efx, 0.0f, 2.0f * PI), r = radius * intro_fx_random(efx, 0.6f, 1.0f);
        m->pos = (Vector3){ to.x + sinf(a) * r, 0, to.z + cosf(a) * r };
        m->pos.y = ground_at(efx, m->pos.x, m->pos.z) + intro_fx_random(efx, 0.0f, 0.5f);
        m->to = to;
        m->pull = 2.2f;
        m->drag = 0.9f;
        m->swirl = 1.8f;
        m->size = intro_fx_random(efx, 0.02f, 0.06f);
        m->color = c;
        live(m, intro_fx_random(efx, 1.4f, 2.4f));
    }
}

void intro_fx_burst(IntroFx *efx, Vector3 at, float speed, int n, Color c)
{
    for (int k = 0; k < n; ++k) {
        Mote *m = emit(efx);
        if (!m) return;
        m->pos = at;
        m->vel = Vector3Scale(Vector3Normalize(in_ball(efx, 1.0f)), speed * intro_fx_random(efx, 0.3f, 1.0f));
        m->drag = 1.8f;
        m->lift = -0.8f;
        m->size = intro_fx_random(efx, 0.03f, 0.10f);
        m->color = c;
        live(m, intro_fx_random(efx, 0.5f, 1.8f));
    }
}

void intro_fx_runes(IntroFx *efx, Vector3 at, float n)
{
    for (int k = whole(efx, n); k > 0; --k) {
        Mote *m = emit(efx);
        if (!m) return;
        float a = intro_fx_random(efx, 0.0f, 2.0f * PI);
        m->pos = Vector3Add(at, in_ball(efx, 0.12f));
        m->vel = (Vector3){ sinf(a) * 1.1f, intro_fx_random(efx, 0.5f, 1.4f), cosf(a) * 1.1f };
        m->to = at;
        m->swirl = 2.2f;
        m->drag = 0.7f;
        m->lift = 0.5f;
        m->size = intro_fx_random(efx, 0.09f, 0.20f);
        m->rune = (i8)(efx->rng % RUNE_COUNT);
        live(m, intro_fx_random(efx, 1.6f, 3.2f));
    }
}

void intro_fx_smoke(IntroFx *efx, Vector3 at, float n)
{
    for (int k = whole(efx, n); k > 0; --k) {
        Mote *m = emit(efx);
        if (!m) return;
        m->pos = Vector3Add(at, in_ball(efx, 0.25f));
        m->vel = Vector3Add(in_ball(efx, 0.2f), (Vector3){ 0, 0.8f, 0 });
        m->drag = 0.5f;
        m->size = intro_fx_random(efx, 0.5f, 0.9f);
        m->rune = -2;
        m->color = (Color){ 70, 72, 78, 255 };
        live(m, intro_fx_random(efx, 1.6f, 2.8f));
    }
}

void intro_fx_update(IntroFx *efx, float dt)
{
    for (int i = 0; i < efx->count;) {
        Mote *m = &efx->motes[i];
        if ((m->life -= dt) <= 0.0f) { *m = efx->motes[--efx->count]; continue; }
        if (m->pull > 0.0f) m->vel = Vector3Add(m->vel, Vector3Scale(Vector3Subtract(m->to, m->pos), m->pull * dt));
        m->vel.y += m->lift * dt;
        m->vel = Vector3Scale(m->vel, expf(-m->drag * dt));
        m->pos = Vector3Add(m->pos, Vector3Scale(m->vel, dt));
        if (m->swirl != 0.0f) {
            Vector3 d = Vector3Subtract(m->pos, m->to);
            float c = cosf(m->swirl * dt), s = sinf(m->swirl * dt);
            m->pos.x = m->to.x + d.x * c + d.z * s;
            m->pos.z = m->to.z - d.x * s + d.z * c;
        }
        ++i;
    }
}

/* ------------------------------------------------------------------ draw */

void intro_fx_begin(void)
{
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    BeginBlendMode(BLEND_ADDITIVE);
}

void intro_fx_end(void)
{
    EndBlendMode();
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
}

static Color faded(Color c, float a)
{
    c.a = (unsigned char)(255.0f * Clamp(a, 0.0f, 1.0f));
    return c;
}

void intro_fx_glow(IntroFx *efx, Camera3D cam, Vector3 at, float size, Color c, float strength)
{
    if (strength > 0.0f) DrawBillboard(cam, efx->dot, at, size, faded(c, strength));
}

void intro_fx_draw(IntroFx *efx, Camera3D cam)
{
    /* dots first, then letters: two textures, two batches */
    for (int i = 0; i < efx->count; ++i) {
        const Mote *m = &efx->motes[i];
        if (m->rune >= 0) continue;
        float k = m->life / m->span;
        if (m->rune == -2) { DrawBillboard(cam, efx->dot, m->pos, m->size * (2.2f - 1.4f * k), faded(m->color, 0.3f * k * fminf(1.0f, (1.0f - k) * 5.0f))); continue; }
        float a = fminf(1.0f, k * 2.0f) * fminf(1.0f, (1.0f - k) * 8.0f);
        DrawBillboard(cam, efx->dot, m->pos, m->size * 2.6f, faded(m->color, a * 0.30f));
        DrawBillboard(cam, efx->dot, m->pos, m->size, faded(ColorLerp(m->color, WHITE, 0.35f), a * 0.85f));
    }
    for (int i = 0; i < efx->count; ++i) {
        const Mote *m = &efx->motes[i];
        if (m->rune < 0) continue;
        float k = m->life / m->span, a = fminf(1.0f, k * 1.6f) * fminf(1.0f, (1.0f - k) * 6.0f);
        Rectangle src = { (float)(m->rune * RUNE_PX), 0, RUNE_PX, RUNE_PX };
        DrawBillboardRec(cam, efx->runes, src, m->pos, (Vector2){ m->size, m->size }, faded(m->color, a));
    }
}

/* A flat band on the ground between two radii, `a0`..`a1` radians, following the terrain. */
static void band(const IntroFx *efx, float a0, float a1, float r0, float r1, int steps, Color inner, Color outer)
{
    rlBegin(RL_TRIANGLES);
    Vector3 p[2] = { { 0, 0, 0 }, { 0, 0, 0 } };
    for (int i = 0; i <= steps; ++i) {
        float a = a0 + (a1 - a0) * (float)i / (float)steps, s = sinf(a), c = cosf(a);
        Vector3 in = { efx->centre.x + s * r0, 0, efx->centre.z + c * r0 }, out = { efx->centre.x + s * r1, 0, efx->centre.z + c * r1 };
        in.y = ground_at(efx, in.x, in.z) + 0.07f;
        out.y = ground_at(efx, out.x, out.z) + 0.07f;
        if (i) {
            rlColor4ub(inner.r, inner.g, inner.b, inner.a); rlVertex3f(p[0].x, p[0].y, p[0].z);
            rlColor4ub(outer.r, outer.g, outer.b, outer.a); rlVertex3f(p[1].x, p[1].y, p[1].z); rlVertex3f(out.x, out.y, out.z);
            rlColor4ub(inner.r, inner.g, inner.b, inner.a); rlVertex3f(p[0].x, p[0].y, p[0].z);
            rlColor4ub(outer.r, outer.g, outer.b, outer.a); rlVertex3f(out.x, out.y, out.z);
            rlColor4ub(inner.r, inner.g, inner.b, inner.a); rlVertex3f(in.x, in.y, in.z);
        }
        p[0] = in;
        p[1] = out;
    }
    rlEnd();
}

/* A letter lying on the ground, its foot towards the middle. */
static void ground_rune(const IntroFx *efx, int rune, float a, float r, float size, Color c)
{
    float h = size * 0.5f, u0 = (float)rune / RUNE_COUNT, u1 = (float)(rune + 1) / RUNE_COUNT;
    Vector2 out = { sinf(a), cosf(a) }, side = { cosf(a), -sinf(a) };
    static const float K[4][2] = { { -1, 1 }, { -1, -1 }, { 1, -1 }, { 1, 1 } };
    rlColor4ub(c.r, c.g, c.b, c.a);
    for (int i = 0; i < 4; ++i) {
        float x = efx->centre.x + out.x * (r + K[i][1] * h) + side.x * K[i][0] * h;
        float z = efx->centre.z + out.y * (r + K[i][1] * h) + side.y * K[i][0] * h;
        rlTexCoord2f(K[i][0] < 0 ? u0 : u1, K[i][1] > 0 ? 0.0f : 1.0f);
        rlVertex3f(x, ground_at(efx, x, z) + 0.075f, z);
    }
}

void intro_fx_circle(IntroFx *efx, const float ring[3], float flare, float time)
{
    static const float RADIUS[3] = { 0.95f, 1.55f, 2.30f }, TURN[3] = { 0.35f, -0.22f, 0.13f };
    static const int   LETTER_COUNT[3] = { 9, 14, 22 };
    for (int k = 0; k < 3; ++k) {
        if (ring[k] <= 0.0f) continue;
        /* the ring is drawn as if by a finger, then burns */
        float a0 = time * TURN[k], sweep = 2.0f * PI * Clamp(ring[k], 0.0f, 1.0f);
        float r = RADIUS[k], pulse = 0.75f + 0.25f * sinf(time * 2.6f + (float)k) + flare;
        Color hot = faded(ColorLerp(INTRO_GREEN, WHITE, 0.35f), 0.9f * pulse), soft = faded(INTRO_GREEN, 0.35f * pulse), none = faded(INTRO_GREEN, 0.0f);
        int steps = 24 + 20 * k;
        band(efx, a0, a0 + sweep, r - 0.012f, r + 0.012f, steps, hot, hot);
        band(efx, a0, a0 + sweep, r - 0.20f, r, steps, none, soft);
        band(efx, a0, a0 + sweep, r, r + 0.12f, steps, soft, none);
        band(efx, a0, a0 + sweep, r - 0.31f, r - 0.30f, steps, hot, hot);
        rlSetTexture(efx->runes.id);
        rlBegin(RL_QUADS);
        for (int i = 0; i < LETTER_COUNT[k]; ++i) {
            float at = (float)i / (float)LETTER_COUNT[k];
            float lit = Clamp((ring[k] - at) * 6.0f, 0.0f, 1.0f);
            if (lit > 0.0f) ground_rune(efx, (i * 5 + k * 3) % RUNE_COUNT, a0 + at * 2.0f * PI, r - 0.155f, 0.25f, faded(INTRO_GREEN, lit * pulse));
        }
        rlEnd();
        rlSetTexture(0);
    }
}

void intro_fx_wave(IntroFx *efx, float radius, float strength)
{
    if (strength <= 0.0f) return;
    Color crest = faded(ColorLerp(INTRO_GREEN, WHITE, 0.4f), strength), none = faded(INTRO_GREEN, 0.0f);
    float back = fmaxf(0.0f, radius - 1.6f);
    band(efx, 0.0f, 2.0f * PI, back, radius, 72, none, crest);
    band(efx, 0.0f, 2.0f * PI, radius, radius + 0.25f, 72, crest, none);
}

/* An upright strip facing the camera, brightest in the middle, fading upwards. */
static void strip(Camera3D cam, Vector3 base, float half, float height, Color core)
{
    Vector3 to = Vector3Subtract(cam.position, base);
    Vector3 side = Vector3Scale(Vector3Normalize((Vector3){ to.z, 0, -to.x }), half);
    Color none = faded(core, 0.0f);
    rlBegin(RL_TRIANGLES);
    for (int s = -1; s <= 1; s += 2) {
        Vector3 e = Vector3Add(base, Vector3Scale(side, (float)s));
        rlColor4ub(core.r, core.g, core.b, core.a); rlVertex3f(base.x, base.y, base.z);
        rlColor4ub(none.r, none.g, none.b, 0);      rlVertex3f(e.x, e.y, e.z); rlVertex3f(e.x, e.y + height, e.z);
        rlColor4ub(core.r, core.g, core.b, core.a); rlVertex3f(base.x, base.y, base.z);
        rlColor4ub(none.r, none.g, none.b, 0);      rlVertex3f(e.x, e.y + height, e.z); rlVertex3f(base.x, base.y + height, base.z);
    }
    rlEnd();
}

void intro_fx_beam(IntroFx *efx, Camera3D cam, Vector3 base, float height, float strength, float time)
{
    (void)efx;
    if (strength <= 0.0f) return;
    float f = 0.92f + 0.08f * sinf(time * 31.0f);
    strip(cam, base, 0.80f * f, height, faded(INTRO_GREEN, 0.28f * strength));
    strip(cam, base, 0.30f * f, height, faded(INTRO_GREEN, 0.55f * strength));
    strip(cam, base, 0.09f, height * 0.9f, faded((Color){ 235, 255, 235, 255 }, 0.9f * strength));
}

void intro_fx_rays(IntroFx *efx, Camera3D cam, Vector3 at, float length, float strength, float time)
{
    (void)efx;
    if (strength <= 0.0f) return;
    Vector3 look = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    Vector3 right = Vector3Normalize(Vector3CrossProduct(look, cam.up)), up = Vector3CrossProduct(right, look);
    rlBegin(RL_TRIANGLES);
    for (int i = 0; i < 14; ++i) {
        float a = (float)i * 0.449f + time * (i & 1 ? 0.18f : -0.13f), w = 0.035f + 0.03f * sinf((float)i * 4.1f);
        float len = length * (0.55f + 0.45f * sinf((float)i * 2.7f + time * 1.9f));
        Vector3 p[2];
        for (int k = 0; k < 2; ++k) {
            float b = a + (k ? w : -w);
            p[k] = Vector3Add(at, Vector3Add(Vector3Scale(right, sinf(b) * len), Vector3Scale(up, cosf(b) * len)));
        }
        rlColor4ub(190, 255, 200, (unsigned char)(120.0f * Clamp(strength, 0.0f, 1.0f)));
        rlVertex3f(at.x, at.y, at.z);
        rlColor4ub(INTRO_GREEN.r, INTRO_GREEN.g, INTRO_GREEN.b, 0);
        rlVertex3f(p[0].x, p[0].y, p[0].z);
        rlVertex3f(p[1].x, p[1].y, p[1].z);
    }
    rlEnd();
}

void intro_fx_arc(IntroFx *efx, Camera3D cam, Vector3 a, Vector3 b, float strength)
{
    if (strength <= 0.0f) return;
    enum { STEPS = 11 };
    Vector3 p = a, look = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    float wild = 0.09f * Vector3Distance(a, b);
    rlBegin(RL_TRIANGLES);
    for (int i = 1; i <= STEPS; ++i) {
        Vector3 q = Vector3Lerp(a, b, (float)i / STEPS);
        if (i < STEPS) q = Vector3Add(q, in_ball(efx, wild));
        Vector3 side = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(q, p), look));
        for (int pass = 0; pass < 2; ++pass) {
            Vector3 s = Vector3Scale(side, pass ? 0.006f : 0.028f);
            Color c = pass ? faded((Color){ 235, 255, 240, 255 }, strength) : faded(INTRO_GREEN, 0.4f * strength);
            Vector3 p0 = Vector3Subtract(p, s), p1 = Vector3Add(p, s), q0 = Vector3Subtract(q, s), q1 = Vector3Add(q, s);
            rlColor4ub(c.r, c.g, c.b, c.a);
            rlVertex3f(p0.x, p0.y, p0.z); rlVertex3f(p1.x, p1.y, p1.z); rlVertex3f(q1.x, q1.y, q1.z);
            rlVertex3f(p0.x, p0.y, p0.z); rlVertex3f(q1.x, q1.y, q1.z); rlVertex3f(q0.x, q0.y, q0.z);
        }
        p = q;
    }
    rlEnd();
}

void intro_fx_flame(IntroFx *efx, Camera3D cam, Vector3 at, float size, Color c, float strength, float time)
{
    if (strength <= 0.0f) return;
    intro_fx_glow(efx, cam, (Vector3){ at.x, at.y + 0.3f, at.z }, 3.5f * size, c, 0.30f * strength);
    for (int i = 0; i < 7; ++i) {
        float k = time * 1.3f + (float)i / 7.0f;
        k -= floorf(k);
        Vector3 p = { at.x + 0.10f * size * sinf(time * 5.0f + (float)i * 2.0f), at.y + k * 1.1f * size, at.z + 0.10f * size * cosf(time * 4.0f + (float)i) };
        intro_fx_glow(efx, cam, p, (0.8f - 0.6f * k) * size, ColorLerp(ColorLerp(c, WHITE, 0.6f), c, k), strength * (1.0f - k) * 0.8f);
    }
}

void intro_fx_eyes(IntroFx *efx, Camera3D cam, Vector3 at, float open, Color c)
{
    if (open <= 0.0f) return;
    Vector3 look = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    Vector3 right = Vector3Normalize(Vector3CrossProduct(look, cam.up));
    Rectangle all = { 0, 0, (float)efx->dot.width, (float)efx->dot.height };
    for (int s = -1; s <= 1; s += 2) {
        Vector3 p = Vector3Add(at, Vector3Scale(right, 0.13f * (float)s));
        DrawBillboardRec(cam, efx->dot, all, p, (Vector2){ 0.60f, 0.60f * open }, faded(c, 0.35f * open));
        DrawBillboardRec(cam, efx->dot, all, p, (Vector2){ 0.23f, 0.16f * open }, faded(c, 1.0f));
        DrawBillboardRec(cam, efx->dot, all, p, (Vector2){ 0.12f, 0.09f * open }, faded(ColorLerp(c, WHITE, 0.6f), 1.0f));
    }
}
