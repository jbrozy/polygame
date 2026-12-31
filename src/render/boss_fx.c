#include "boss_fx.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>

#define TICK_S (1.0f / (float)SIM_TICK_RATE)

static const Color HURTS = { 255, 70, 50, 255 };
static const Color SAFE  = { 225, 220, 190, 255 };
static const Color BLOOD = { 120, 18, 22, 255 };
static const Color BONE  = { 206, 194, 158, 255 };
static const Color FOAM  = { 176, 206, 204, 255 };
static const Color EARTH = { 70, 56, 42, 255 };
static const Color WATER = { 38, 96, 100, 255 };
static const Color EMBER = { 255, 130, 45, 255 };
static const Color GHOST = { 150, 200, 230, 255 };
static const Color HEX   = { 190, 130, 255, 255 };
static const Color NIGHT = { 18, 14, 20, 255 };

BossColors boss_colors(MobKind boss)
{
    switch (boss) {
    case MOB_HOLLOW_KING: return (BossColors){ { 244, 196, 92, 255 },  { 92, 50, 14, 255 },  { 104, 98, 92, 255 } };
    case MOB_WATER_SNAKE: return (BossColors){ { 96, 214, 196, 255 },  { 6, 30, 34, 255 },   { 24, 54, 56, 255 } };
    case MOB_ROT_MOTHER:  return (BossColors){ { 164, 206, 62, 255 },  { 44, 56, 14, 255 },  { 92, 62, 58, 255 } };
    case MOB_STORM_CRONE: return (BossColors){ { 150, 196, 255, 255 }, { 34, 40, 78, 255 },  { 78, 80, 92, 255 } };
    case MOB_ELDER_TROLL: return (BossColors){ { 224, 138, 58, 255 },  { 58, 32, 14, 255 },  { 78, 60, 42, 255 } };
    case MOB_STILLWALKER: return (BossColors){ { 190, 176, 96, 255 },  { 40, 36, 20, 255 },  { 66, 50, 34, 255 } };
    default:              return (BossColors){ { 150, 232, 150, 255 }, { 26, 58, 34, 255 },  { 206, 194, 158, 255 } };
    }
}

static Vector3 to_v3(Vec3fx p) { return (Vector3){ fx_to_float(p.x), fx_to_float(p.y), fx_to_float(p.z) }; }
static Vector3 up(Vector3 p, float h) { return (Vector3){ p.x, p.y + h, p.z }; }
static Vector3 out(Vector3 p, float yaw, float dist) { return (Vector3){ p.x + sinf(yaw) * dist, p.y, p.z + cosf(yaw) * dist }; }
static Vector3 on_land(const Vfx *v, Vector3 p) { p.y = vfx_land(v, p.x, p.y, p.z); return p; }

HazardView hazard_view(const SimState *prev, const Entity *z, float alpha)
{
    const Entity *before = NULL;
    for (u32 i = 0; prev && i < prev->entity_count && !before; ++i)
        if (prev->entities[i].id == z->id) before = &prev->entities[i];
    const float left = fmaxf((float)z->timer_ticks - alpha, 0.0f);
    HazardView h = {
        .pos = to_v3(z->pos), .home = to_v3(z->home), .yaw = angle_to_radians(z->yaw), .radius = fx_to_float(z->radius),
        .armed = z->hazard_arm == 0, .arming = 1.0f,
        .left = fmaxf((float)z->life_ticks - alpha, 0.0f) * TICK_S,
    };
    if (before) {
        h.pos  = Vector3Lerp(to_v3(before->pos), h.pos, alpha);
        h.home = Vector3Lerp(to_v3(before->home), h.home, alpha);
    }
    if (!h.armed) h.arming = Clamp(1.0f - left / (float)z->hazard_arm, 0.0f, 1.0f);
    else h.age = fmaxf((float)hazard_def((HazardKind)z->spell)->life * TICK_S - h.left, 0.0f);
    return h;
}

bool hazard_is_blade(const Entity *e) { return e->kind == ENTITY_PROJECTILE && e->team == TEAM_MONSTER && e->mob_kind == HAZARD_BLADE; }

float hazard_toll(const Entity *z, const HazardView *h)
{
    const float every = (float)hazard_def((HazardKind)z->spell)->pulse;
    return h->armed && every > 0.0f ? Clamp(1.0f - (float)z->timer_ticks / every, 0.0f, 1.0f) : h->arming;
}

/* ----------------------------------------------------------------- strokes */

/* Particles rising off a circle, a line, or gathering in a hand. */
static void motes_ring(Vfx *v, Vector3 c, float radius, float per_second, float rise, Color col)
{
    for (int n = vfx_rate(v, per_second); n > 0; --n) {
        const Vector3 p = on_land(v, out(c, vfx_random(v, 0.0f, 2.0f * PI), radius));
        vfx_glow(v, p, (Vector3){ 0, vfx_random(v, 0.4f, 1.0f) * rise, 0 }, 0.6f, 0.08f, col, 0.0f);
    }
}

static void motes_line(Vfx *v, Vector3 a, Vector3 b, float half, float per_second, float rise, Color col)
{
    for (int n = vfx_rate(v, per_second); n > 0; --n) {
        Vector3 p = Vector3Lerp(a, b, vfx_random(v, 0.0f, 1.0f));
        p.x += vfx_random(v, -half, half); p.z += vfx_random(v, -half, half);
        vfx_glow(v, on_land(v, p), (Vector3){ 0, vfx_random(v, 0.4f, 1.0f) * rise, 0 }, 0.6f, 0.08f, col, 0.0f);
    }
}

static void gather(Vfx *v, Vector3 at, float progress, float radius, Color col)
{
    for (int n = vfx_rate(v, 30.0f + 70.0f * progress); n > 0; --n) {
        const float a = vfx_random(v, 0.0f, 2.0f * PI), h = vfx_random(v, -0.7f, 0.9f), life = 0.45f;
        const Vector3 d = { cosf(a) * radius, h * radius, sinf(a) * radius };
        vfx_glow(v, Vector3Add(at, d), Vector3Scale(d, -1.0f / life), life, 0.11f, col, 0.0f);
    }
}

/* ------------------------------------------------------------------- weight */

/* Power that gathers in a mouth, a hand, a blade: drawn in from all around,
 * brighter until it is let go, and it lights the body it hangs on. */
static void charge(Vfx *v, Vector3 at, float p, float size, Color col, float time)
{
    const float flicker = 0.85f + 0.15f * sinf(time * 43.0f + at.x) * sinf(time * 29.0f);
    gather(v, at, p, size * (1.6f + 1.2f * p), col);
    vfx_light(v, up(at, 0.2f), col, 1.5f * p * p * flicker, 4.0f + 4.0f * p, 0.0f);
    for (int n = vfx_rate(v, 45.0f); n > 0; --n)      /* its core */
        vfx_glow(v, at, (Vector3){ 0 }, 0.12f, size * (0.15f + 0.55f * p) * flicker, ColorAlpha(ColorLerp(col, WHITE, 0.5f * p), 0.35f), 0.0f);
    for (int n = vfx_rate(v, 50.0f * p * p); n > 0; --n)
        vfx_spark(v, at, (Vector3){ vfx_random(v, -4, 4), vfx_random(v, -2, 5), vfx_random(v, -4, 4) }, 0.25f, 0.05f, col, 6.0f);
}

/* Something very heavy meets the ground. power 1: a man's blow; 3: the arena shakes. */
static void impact(Vfx *v, Vector3 at, float power, Color light, Color matter)
{
    const Color dust = ColorBrightness(ColorLerp(EARTH, light, 0.18f), 0.12f);      /* lit from inside */
    at = on_land(v, at);
    vfx_crack(v, at, 0.0f, PI, 1.9f * power, 1.1f * power, 5.0f, light);
    vfx_light(v, up(at, 0.8f), light, 2.0f, 5.0f + 3.5f * power, 0.45f);
    vfx_wave(v, at, 0.3f, 2.4f * power, 0.35f * power, 0.35f, light);
    vfx_wave(v, at, 0.2f, 1.6f * power, 0.2f * power, 0.22f, WHITE);
    for (int i = 0; i < (int)(16.0f * power); ++i) {      /* a wall of dust that runs outward */
        const float a = vfx_random(v, 0, 2 * PI);
        vfx_smoke(v, on_land(v, out(at, a, 0.3f * power)), out((Vector3){ 0, 0.6f, 0 }, a, vfx_random(v, 2.5f, 5.0f) * power), vfx_random(v, 0.7f, 1.3f), 0.4f, 1.0f + 0.6f * power, ColorAlpha(dust, 0.6f));
    }
    for (int i = 0; i < (int)(9.0f * power); ++i)         /* and a column that hangs */
        vfx_smoke(v, up(at, 0.3f), (Vector3){ vfx_random(v, -0.8f, 0.8f), vfx_random(v, 1.5f, 5.5f) * sqrtf(power), vfx_random(v, -0.8f, 0.8f) }, vfx_random(v, 1.0f, 2.0f), 0.5f, 1.4f + 0.5f * power, ColorAlpha(dust, 0.55f));
    for (int i = 0; i < (int)(13.0f * power); ++i) {
        const float a = vfx_random(v, 0, 2 * PI), sp = vfx_random(v, 1.0f, 4.5f);
        vfx_rubble(v, up(at, 0.2f), out((Vector3){ 0, vfx_random(v, 4.0f, 8.0f) * sqrtf(power), 0 }, a, sp * sqrtf(power)), vfx_random(v, 1.4f, 2.6f), vfx_random(v, 0.08f, 0.17f + 0.05f * power), ColorBrightness(i & 1 ? matter : EARTH, vfx_random(v, -0.3f, 0.1f)));
    }
    for (int i = 0; i < (int)(18.0f * power); ++i)
        vfx_spark(v, up(at, 0.2f), out((Vector3){ 0, vfx_random(v, 2.0f, 9.0f), 0 }, vfx_random(v, 0, 2 * PI), vfx_random(v, 2.0f, 8.0f)), vfx_random(v, 0.3f, 0.7f), 0.07f, light, 11.0f);
}

/* The same in water: it goes up as a crown and comes down as rain. */
static void splash(Vfx *v, Vector3 at, float power)
{
    at = on_land(v, at);
    vfx_wave(v, at, 0.3f, 2.6f * power, 0.4f * power, 0.5f, FOAM);
    vfx_light(v, up(at, 1.0f), boss_colors(MOB_WATER_SNAKE).light, 1.1f, 5.0f + 3.0f * power, 0.4f);
    for (int i = 0; i < (int)(40.0f * power); ++i)
        vfx_spark(v, up(at, 0.2f), out((Vector3){ 0, vfx_random(v, 3.0f, 8.0f) * sqrtf(power), 0 }, vfx_random(v, 0, 2 * PI), vfx_random(v, 0.5f, 3.5f) * power), vfx_random(v, 0.6f, 1.1f), vfx_random(v, 0.05f, 0.11f), FOAM, 12.0f);
    for (int i = 0; i < (int)(10.0f * power); ++i)
        vfx_rubble(v, up(at, 0.2f), out((Vector3){ 0, vfx_random(v, 3.0f, 7.0f) * sqrtf(power), 0 }, vfx_random(v, 0, 2 * PI), vfx_random(v, 0.5f, 3.0f) * power), vfx_random(v, 0.6f, 1.0f), vfx_random(v, 0.06f, 0.14f), ColorLerp(WATER, FOAM, vfx_random(v, 0, 1)));
    for (int i = 0; i < (int)(10.0f * power); ++i)
        vfx_smoke(v, up(at, 0.4f), out((Vector3){ 0, vfx_random(v, 0.5f, 3.0f), 0 }, vfx_random(v, 0, 2 * PI), vfx_random(v, 0.5f, 2.5f) * power), vfx_random(v, 0.8f, 1.6f), 0.5f, 1.2f + 0.7f * power, ColorAlpha(FOAM, 0.30f));
}

/* Light that stands on the ground and reaches into the sky. */
static void pillar(Vfx *v, Vector3 at, float r, float height, float life, Color c)
{
    vfx_beam(v, at, up(at, height), life, r, c);
    vfx_light(v, up(at, 1.5f), c, 2.0f, 6.0f + 6.0f * r, life);
    for (int i = 0; i < (int)(60.0f * r) + 16; ++i)
        vfx_glow(v, out(at, vfx_random(v, 0, 2 * PI), r * vfx_random(v, 0.5f, 2.5f)), (Vector3){ 0, vfx_random(v, 3.0f, 11.0f), 0 }, vfx_random(v, 0.5f, 1.1f), 0.12f, c, -1.0f);
}

/* The weapon, or the claws, leave light where they are fast. */
static void trails(Vfx *v, const BossBody *b, Color c)
{
    if (b->armed) { vfx_ribbon(v, b->id * 2u, Vector3Lerp(b->grip, b->tip, 0.35f), b->tip, 9.0f * b->scale, c); return; }
    if (b->kind == MOB_WATER_SNAKE || b->kind == MOB_STORM_CRONE) return;
    for (u32 i = 0; i < 2; ++i) vfx_ribbon(v, b->id * 2u + i, Vector3Lerp(b->chest, b->hand[i], 0.72f), b->hand[i], 9.0f * b->scale, c);
}

/* Which side the blade came to rest on: a swing ends there. */
static float swing_side(const BossBody *b, float yaw)
{
    const Vector3 d = Vector3Subtract(b->armed ? b->tip : b->hand[0], b->foot);
    return d.x * cosf(yaw) - d.z * sinf(yaw) < 0.0f ? -1.0f : 1.0f;
}

static void disc(const Vfx *v, Vector3 at, float r, Color c, int blend) { vfx_mark_sector(v, at, 0.0f, PI, 0.0f, r, c, blend); }

/* The warning every area shares: red edge, fill growing in the boss's colour. */
static void warn_disc(const Vfx *v, Vector3 at, float r, float p, Color fill)
{
    vfx_mark_ring(v, at, r, 0.09f + 0.05f * p, ColorAlpha(HURTS, 0.35f + 0.5f * p));
    disc(v, at, r * p, ColorAlpha(fill, 0.10f + 0.22f * p), BLEND_ADDITIVE);
}

static void warn_sector(const Vfx *v, Vector3 at, float yaw, float half, float r0, float r1, float p, Color fill)
{
    vfx_mark_sector(v, at, yaw, half, r0, Lerp(r0, r1, p), ColorAlpha(fill, 0.12f + 0.26f * p), BLEND_ADDITIVE);
    vfx_mark_sector(v, at, yaw, half, r1 - 0.12f, r1, ColorAlpha(HURTS, 0.35f + 0.5f * p), BLEND_ADDITIVE);
    for (int side = -1; side <= 1; side += 2)
        vfx_mark_lane(v, out(at, yaw + half * (float)side, r0), out(at, yaw + half * (float)side, r1), 0.05f, ColorAlpha(HURTS, 0.3f + 0.4f * p), BLEND_ADDITIVE);
}

static void warn_lane(const Vfx *v, Vector3 a, Vector3 b, float half, float p, Color fill)
{
    const float yaw = atan2f(b.x - a.x, b.z - a.z);
    vfx_mark_lane(v, a, Vector3Lerp(a, b, p), half, ColorAlpha(fill, 0.12f + 0.26f * p), BLEND_ADDITIVE);
    for (int side = -1; side <= 1; side += 2) {
        const Vector3 off = out((Vector3){ 0 }, yaw + 0.5f * PI, half * (float)side);
        vfx_mark_lane(v, Vector3Add(a, off), Vector3Add(b, off), 0.05f, ColorAlpha(HURTS, 0.35f + 0.5f * p), BLEND_ADDITIVE);
    }
}

/* ------------------------------------------------------------------ windups */

/* What a mouth cannot hold any more. */
static void drool(Vfx *v, const BossBody *b, float per_second, Color c)
{
    for (int n = vfx_rate(v, per_second); n > 0; --n) {
        const float s = 0.25f * b->scale;
        const Vector3 q = Vector3Add(b->mouth, (Vector3){ vfx_random(v, -s, s), vfx_random(v, -0.5f * s, 0.5f * s), vfx_random(v, -s, s) });
        vfx_glow(v, q, Vector3Add(Vector3Scale(b->gaze, vfx_random(v, 0.0f, 1.5f)), (Vector3){ 0, vfx_random(v, -0.5f, 0.5f), 0 }), 0.9f, vfx_random(v, 0.06f, 0.13f), c, 9.0f);
    }
}

/* Small lightning that crawls over a body and down to the ground. */
static void storm_skin(Vfx *v, const BossBody *b, float per_second, Color c)
{
    if (!vfx_rate(v, per_second)) return;
    const Vector3 q = out(up(b->foot, vfx_random(v, 0.0f, 1.2f * b->scale)), vfx_random(v, 0, 2 * PI), vfx_random(v, 0.7f, 2.2f));
    vfx_bolt(v, b->chest, q, 0.10f, 0.03f, c);
}

void boss_fx_windup(Vfx *v, const Entity *e, const BossBody *b, float p, float time)
{
    const Vector3 pos = b->foot;
    const BossMove move = (BossMove)e->boss_move;
    const BossColors c = boss_colors((MobKind)e->mob_kind);
    const float reach = fx_to_float(boss_move_def(move)->reach), tall = fx_to_float(e->height);
    const float yaw = angle_to_radians(e->boss_aim_lock);
    if (p > 0.6f) trails(v, b, c.light);
    switch (move) {
    case BOSS_MOVE_PHASE:      /* the arena itself holds its breath: dust and stones lift towards the boss */
        warn_disc(v, pos, reach, p, c.light);
        charge(v, b->chest, p, 1.5f, c.light, time);
        for (int n = vfx_rate(v, 40.0f * p); n > 0; --n)
            vfx_rubble(v, on_land(v, out(pos, vfx_random(v, 0, 2 * PI), vfx_random(v, 1.0f, reach))), (Vector3){ 0, vfx_random(v, 3.0f, 6.0f) * p, 0 }, 0.8f, vfx_random(v, 0.05f, 0.13f), EARTH);
        break;

    case LORD_REAP:        /* the scythe swings wide: at his feet it goes over you */
        warn_sector(v, pos, yaw, 0.5f * PI, 2.0f, reach, p, c.light);
        vfx_mark_ring(v, pos, 1.9f, 0.07f, ColorAlpha(SAFE, 0.5f));
        for (int n = vfx_rate(v, 150.0f * p); n > 0; --n)      /* grave-fire runs along the blade */
            vfx_glow(v, Vector3Lerp(b->grip, b->tip, vfx_random(v, 0.3f, 1.0f)), (Vector3){ 0, vfx_random(v, 0.5f, 1.6f), 0 }, 0.45f, 0.13f, c.light, 0.0f);
        vfx_light(v, b->tip, c.light, 1.2f * p, 6.0f, 0.0f);
        break;
    case LORD_BONE_SPINE:
        charge(v, b->hand[1], p, 0.8f, c.light, time);
        for (int i = -1; i <= 1; ++i)
            if (i == 0 || e->boss_phase >= 1) warn_lane(v, out(pos, yaw + 24.0f * DEG2RAD * (float)i, 1.6f), out(pos, yaw + 24.0f * DEG2RAD * (float)i, 16.5f), 1.0f, p, c.light);
        break;

    case KING_SWORDPLAY: {
        const Color blade = e->boss_phase >= 2 ? EMBER : c.light;      /* at the end his sword burns */
        warn_sector(v, pos, yaw, acosf(0.25f), 0.0f, reach, p, e->boss_phase >= 2 ? HURTS : c.light);
        for (int n = vfx_rate(v, (e->boss_phase >= 2 ? 220.0f : 90.0f) * p); n > 0; --n)
            vfx_glow(v, Vector3Lerp(b->grip, b->tip, vfx_random(v, 0.15f, 1.0f)), (Vector3){ 0, vfx_random(v, 0.6f, 2.0f), 0 }, 0.4f, 0.12f, blade, 0.0f);
        vfx_light(v, b->tip, blade, 1.1f * p, 6.0f, 0.0f);
        break;
    }
    case KING_ORDER:       /* a hand is raised, and everything goes quiet */
        vfx_mark_ring(v, pos, 16.0f * p, 0.16f, ColorAlpha(c.light, 0.6f * p));
        charge(v, b->hand[1], p, 1.0f, c.light, time);
        motes_ring(v, pos, 16.0f * p, 120.0f, 1.5f, c.light);
        break;
    case KING_UNSEEN_STEP:
        if (p < 0.5f) {
            for (int n = vfx_rate(v, 220.0f * p); n > 0; --n)
                vfx_smoke(v, up(out(pos, vfx_random(v, 0, 2 * PI), 0.6f), vfx_random(v, 0.0f, tall)), (Vector3){ 0, 0.8f, 0 }, 0.7f, 0.3f, 0.9f, ColorAlpha(NIGHT, 0.7f));
        } else {
            warn_lane(v, pos, out(pos, yaw, reach), 0.9f, (p - 0.5f) * 2.0f, c.light);
            vfx_light(v, b->tip, c.light, 1.6f * p, 6.0f, 0.0f);
            for (int n = vfx_rate(v, 120.0f); n > 0; --n) vfx_spark(v, b->tip, (Vector3){ vfx_random(v, -2, 2), vfx_random(v, 0, 3), vfx_random(v, -2, 2) }, 0.25f, 0.05f, c.light, 7.0f);
        }
        break;

    case WYRM_JAWS:
        warn_sector(v, pos, yaw, acosf(0.6f), 0.0f, reach, p, c.light);
        drool(v, b, 90.0f * p, FOAM);
        break;
    case WYRM_BLACK_TIDE:      /* the ground sweats, and the water runs together under it */
        warn_lane(v, pos, out(pos, yaw, 10.0f * p), 7.0f, p * 0.5f, c.light);
        for (int n = vfx_rate(v, 260.0f * p); n > 0; --n) {
            const float a = vfx_random(v, 0, 2 * PI);
            vfx_spark(v, on_land(v, out(pos, a, vfx_random(v, 2.0f, 7.0f))), out((Vector3){ 0, vfx_random(v, 0.6f, 2.0f), 0 }, a + PI, 7.0f), 0.55f, 0.07f, FOAM, 3.0f);
        }
        for (int n = vfx_rate(v, 26.0f * p); n > 0; --n)
            vfx_smoke(v, on_land(v, out(pos, vfx_random(v, 0, 2 * PI), 2.5f)), (Vector3){ 0, 1.2f, 0 }, 1.0f, 0.6f, 1.9f, ColorAlpha(FOAM, 0.25f));
        drool(v, b, 60.0f * p, FOAM);
        break;
    case WYRM_DROWNING_JET:    /* it breathes the water in: threads of it from all over the arena */
        vfx_mark_sector(v, pos, yaw, 70.0f * DEG2RAD, 0.0f, reach, ColorAlpha(c.light, 0.05f + 0.07f * p), BLEND_ADDITIVE);
        warn_lane(v, pos, out(pos, angle_to_radians(sim_boss_act_yaw(e)), reach), 0.7f, p, c.light);
        charge(v, b->mouth, p, 1.5f, c.light, time);
        for (int n = vfx_rate(v, 170.0f * p); n > 0; --n) {
            const Vector3 q = on_land(v, out(pos, yaw + vfx_random(v, -1.4f, 1.4f), vfx_random(v, 3.0f, 11.0f)));
            vfx_spark(v, q, Vector3Scale(Vector3Subtract(b->mouth, q), 1.55f), 0.7f, 0.07f, FOAM, 0.0f);
        }
        drool(v, b, 120.0f * p, FOAM);
        break;
    case WYRM_WHIRLPOOL: case WYRM_COIL:
        charge(v, b->mouth, p, 0.9f, c.light, time);
        drool(v, b, 70.0f * p, FOAM);
        break;

    case MOTHER_RAKE:
        warn_sector(v, pos, yaw, acosf(0.25f), 0.0f, reach, p, c.light);
        for (int i = 0; i < 2; ++i) {      /* it runs off her claws */
            for (int n = vfx_rate(v, 60.0f * p); n > 0; --n) vfx_glow(v, b->hand[i], (Vector3){ vfx_random(v, -0.4f, 0.4f), 0, vfx_random(v, -0.4f, 0.4f) }, 0.7f, 0.11f, c.light, 9.0f);
            vfx_light(v, b->hand[i], c.light, 0.7f * p, 4.0f, 0.0f);
        }
        break;
    case MOTHER_BILE_SPEW:
        warn_sector(v, pos, yaw, acosf(0.8f), 0.0f, reach, p, c.light);
        drool(v, b, 260.0f * p, c.light);
        vfx_light(v, b->mouth, c.light, 1.6f * p * p, 6.0f, 0.0f);
        break;
    case MOTHER_BROOD_SACS: case MOTHER_CORD:      /* out of her belly */
        charge(v, b->chest, p, 1.1f, c.light, time);
        break;
    case MOTHER_SPORE_RAIN: case MOTHER_FLIES:     /* out of her throat */
        charge(v, b->mouth, p, 0.9f, c.light, time);
        drool(v, b, 60.0f * p, c.light);
        break;

    case CRONE_LASH:
        warn_lane(v, pos, out(pos, yaw, reach), 0.7f, p, c.light);
        charge(v, b->chest, p, 1.3f, c.light, time);
        storm_skin(v, b, 26.0f * p, c.light);
        break;
    case CRONE_STORM_RIDE:     /* the sky reaches for her first */
        warn_disc(v, pos, 2.6f, p, c.light);
        storm_skin(v, b, 40.0f * p, c.light);
        if (vfx_rate(v, 12.0f * p)) vfx_bolt(v, up(out(pos, vfx_random(v, 0, 2 * PI), 3.0f), 15.0f), b->chest, 0.12f, 0.05f, c.light);
        vfx_light(v, b->chest, c.light, 1.8f * p, 9.0f, 0.0f);
        break;
    case CRONE_GALE:
        warn_disc(v, pos, reach, p, c.light);
        charge(v, b->chest, p, 1.0f, c.light, time);
        for (int n = vfx_rate(v, 90.0f); n > 0; --n) {      /* she draws the air in first */
            const float a = vfx_random(v, 0, 2 * PI);
            vfx_smoke(v, up(out(pos, a, 6.0f), 0.8f), Vector3Scale(out((Vector3){ 0 }, a, 1.0f), -9.0f), 0.6f, 0.2f, 0.5f, ColorAlpha(c.matter, 0.35f));
        }
        break;

    case TROLL_CLUB:
        warn_lane(v, pos, out(pos, yaw, reach), 1.2f, p, c.light);
        for (int n = vfx_rate(v, 110.0f * p); n > 0; --n)
            vfx_glow(v, Vector3Lerp(b->grip, b->tip, vfx_random(v, 0.5f, 1.0f)), (Vector3){ vfx_random(v, -0.5f, 0.5f), vfx_random(v, 0.2f, 1.4f), vfx_random(v, -0.5f, 0.5f) }, 0.5f, 0.13f, c.light, 0.0f);
        vfx_light(v, b->tip, c.light, 1.2f * p, 6.0f, 0.0f);
        break;
    case TROLL_EARTHBREAKER:   /* pebbles jump before he does */
        warn_disc(v, pos, reach, p, c.light);
        for (int n = vfx_rate(v, 90.0f * p); n > 0; --n)
            vfx_rubble(v, on_land(v, out(pos, vfx_random(v, 0, 2 * PI), vfx_random(v, 0.5f, reach + 2.0f))), (Vector3){ 0, vfx_random(v, 1.0f, 3.5f), 0 }, 0.5f, vfx_random(v, 0.04f, 0.09f), EARTH);
        vfx_light(v, up(pos, 0.5f), c.light, 0.9f * p, reach + 3.0f, 0.0f);
        break;
    case TROLL_RAMPAGE:
        warn_lane(v, pos, out(pos, yaw, 14.7f), fx_to_float(e->radius) + 0.8f, p, c.light);
        if (vfx_rate(v, 8.0f)) vfx_dust(v, out(pos, yaw + PI, 0.8f), 3, 0.5f);      /* he paws the ground */
        break;
    case TROLL_BOULDER:        /* earth falls from the rock he has torn out */
        for (int n = vfx_rate(v, 70.0f * Clamp(p * 2.0f, 0.0f, 1.0f)); n > 0; --n)
            vfx_rubble(v, Vector3Add(Vector3Lerp(b->hand[0], b->hand[1], 0.5f), (Vector3){ vfx_random(v, -0.8f, 0.8f), 0.2f, vfx_random(v, -0.8f, 0.8f) }), (Vector3){ 0 }, 1.0f, vfx_random(v, 0.05f, 0.13f), EARTH);
        if (p > 0.2f && p < 0.35f && vfx_rate(v, 40.0f)) vfx_dust(v, on_land(v, out(pos, yaw, 1.6f)), 6, 1.2f);
        break;
    case TROLL_BARKSKIN:
        vfx_light(v, b->chest, c.light, 1.3f * p, 7.0f, 0.0f);
        for (int n = vfx_rate(v, 120.0f); n > 0; --n) {
            const Vector3 q = on_land(v, out(pos, vfx_random(v, 0, 2 * PI), 2.2f));
            vfx_glow(v, q, Vector3Scale(Vector3Subtract(up(pos, tall * 0.5f), q), 1.4f), 0.7f, 0.10f, c.light, 0.0f);
        }
        break;
    default:               /* whatever it calls, it calls with its hands */
        if (b->kind == MOB_STORM_CRONE) { charge(v, b->chest, p, 1.1f, c.light, time); storm_skin(v, b, 18.0f * p, c.light); }
        else for (int i = 0; i < 2; ++i) charge(v, b->hand[i], p, 0.7f, c.light, time);
        break;
    }
}

/* --------------------------------------------------------- moves that go on */

/* The Wyrm empties the river out of its throat. A hard jet stands between its
 * open jaws and the ground; from there on the water runs along the ground to
 * the end of the lane that hurts, and leaves a furrow. */
static void water_jet(Vfx *v, const Entity *e, const BossBody *b, float time)
{
    enum { STEPS = 22, SURGE = 220 };
    const Color teal = boss_colors(MOB_WATER_SNAKE).light;
    const float reach = fx_to_float(boss_move_def(WYRM_DROWNING_JET)->reach), yaw = angle_to_radians(sim_boss_act_yaw(e));
    const Vector3 mouth = b->mouth, hit = on_land(v, out(b->foot, yaw, 0.45f * reach)), end = on_land(v, out(b->foot, yaw, reach));
    const Vector3 way = Vector3Normalize(Vector3Subtract(hit, mouth)), side = { cosf(yaw), 0.0f, -sinf(yaw) }, lift = Vector3CrossProduct(way, side);
    vfx_mark_lane(v, b->foot, end, 0.7f, ColorAlpha(HURTS, 0.28f), BLEND_ADDITIVE);

    Vector3 path[STEPS + 1];
    float wide[STEPS + 1];
    for (int i = 0; i <= STEPS; ++i) {      /* thicker away from the mouth, and lumps of water race along it */
        const float k = (float)i / (float)STEPS;
        path[i] = up(Vector3Lerp(mouth, hit, k), 0.5f * sinf(k * PI));
        wide[i] = (0.24f + 0.40f * k) * (1.0f + 0.16f * sinf(k * 24.0f - time * 52.0f) + 0.07f * sinf(k * 61.0f - time * 90.0f));
    }
    for (int i = 0; i < STEPS; ++i) DrawCylinderEx(path[i], path[i + 1], 0.62f * wide[i], 0.62f * wide[i + 1], 8, (Color){ 222, 246, 242, 255 });
    for (int strand = 0; strand < 4; ++strand)      /* it is twisted like a rope */
        for (int i = 0; i < STEPS; ++i) {
            Vector3 p[2];
            for (int j = 0; j < 2; ++j) {
                const float k = (float)(i + j) / (float)STEPS, a = k * 13.0f - time * 26.0f + (float)strand * 0.5f * PI, r = 0.85f * wide[i + j];
                p[j] = Vector3Add(path[i + j], Vector3Add(Vector3Scale(side, r * cosf(a)), Vector3Scale(lift, r * sinf(a))));
            }
            DrawCylinderEx(p[0], p[1], 0.05f + 0.04f * wide[i], 0.05f + 0.04f * wide[i + 1], 4, strand & 1 ? WATER : FOAM);
        }
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ALPHA);
    for (int i = 0; i < STEPS; ++i) DrawCylinderEx(path[i], path[i + 1], wide[i], wide[i + 1], 10, (Color){ 58, 142, 146, 150 });
    EndBlendMode();
    BeginBlendMode(BLEND_ADDITIVE);
    for (int i = 0; i < STEPS; ++i) DrawCylinderEx(path[i], path[i + 1], 1.7f * wide[i], 1.7f * wide[i + 1], 10, ColorAlpha(teal, 0.13f));
    rlDrawRenderBatchActive();
    EndBlendMode();
    rlEnableDepthMask();

    /* on the ground: a ridge of water that never lies still, with blocks of it tumbling along */
    const float ground_run = Vector3Distance(hit, end);
    for (int i = 0; i < STEPS; ++i) {
        Vector3 q[2];
        float r[2];
        for (int j = 0; j < 2; ++j) {
            const float k = (float)(i + j) / (float)STEPS;
            q[j] = on_land(v, out(hit, yaw, ground_run * k));
            r[j] = (0.62f - 0.30f * k) * sqrtf(1.0f - 0.98f * k * k) * (1.0f + 0.22f * sinf(k * 31.0f - time * 40.0f) + 0.12f * sinf(k * 73.0f - time * 57.0f));
        }
        DrawCylinderEx(q[0], q[1], 0.72f * r[0], 0.72f * r[1], 8, i & 1 ? (Color){ 150, 205, 202, 255 } : (Color){ 176, 222, 218, 255 });
        DrawCylinderEx(q[0], q[1], r[0], r[1], 10, (Color){ 58, 142, 146, 120 });
    }
    for (int i = 0; i < SURGE; ++i) {       /* blocks of water that tumble outward along the lane */
        const float s = (float)i * 0.6180340f, u = s + time * (1.5f + 0.5f * sinf((float)i)) - floorf(s + time * (1.5f + 0.5f * sinf((float)i)));
        const float x = 0.75f * sinf((float)i * 2.4f) * (0.5f + 0.5f * u), size = (0.07f + 0.13f * fabsf(sinf((float)i * 1.7f))) * (1.2f - 0.5f * u);
        const Vector3 q = on_land(v, Vector3Add(out(hit, yaw, ground_run * u), Vector3Scale(side, x)));
        const float hop = fabsf(sinf(u * 17.0f + (float)i)) * (1.0f - 0.6f * u) * 1.1f * (1.0f - 0.7f * fabsf(x));
        DrawCubeV(up(q, hop), (Vector3){ size, size, size }, ColorLerp(WATER, FOAM, 0.25f + 0.75f * fabsf(sinf((float)i * 3.1f))));
    }
    const float half = 0.8f;
    for (int n = vfx_rate(v, 420.0f); n > 0; --n) {      /* where it strikes, it bursts */
        const float a = yaw + vfx_random(v, -1.7f, 1.7f);
        vfx_spark(v, up(hit, 0.2f), out((Vector3){ 0, vfx_random(v, 2.0f, 9.0f), 0 }, a, vfx_random(v, 2.0f, 9.0f)), vfx_random(v, 0.4f, 0.9f), vfx_random(v, 0.05f, 0.11f), FOAM, 13.0f);
    }
    for (int n = vfx_rate(v, 260.0f); n > 0; --n) {      /* two curtains to either side of the furrow */
        const float s = vfx_random(v, 0, 1) < 0.5f ? -1.0f : 1.0f;
        const Vector3 q = on_land(v, Vector3Add(out(hit, yaw, ground_run * vfx_random(v, 0, 1)), Vector3Scale(side, s * half * 0.6f)));
        vfx_glow(v, q, Vector3Add(Vector3Scale(side, s * vfx_random(v, 1.0f, 3.0f)), out((Vector3){ 0, vfx_random(v, 1.5f, 4.5f), 0 }, yaw, 3.0f)), 0.6f, vfx_random(v, 0.07f, 0.14f), FOAM, 11.0f);
    }
    for (int n = vfx_rate(v, 220.0f); n > 0; --n)        /* and a cone of spray right at the teeth */
        vfx_spark(v, mouth, Vector3Add(Vector3Scale(way, vfx_random(v, 8.0f, 20.0f)), (Vector3){ vfx_random(v, -3, 3), vfx_random(v, -3, 3), vfx_random(v, -3, 3) }), 0.35f, 0.06f, FOAM, 4.0f);
    for (int n = vfx_rate(v, 34.0f); n > 0; --n)
        vfx_smoke(v, up(Vector3Lerp(hit, end, vfx_random(v, 0, 1)), 0.4f), (Vector3){ vfx_random(v, -1, 1), vfx_random(v, 0.8f, 2.4f), vfx_random(v, -1, 1) }, 1.2f, 0.7f, 2.4f, ColorAlpha(FOAM, 0.26f));
    if (vfx_rate(v, 4.0f)) vfx_crack(v, hit, yaw, 0.1f, ground_run, 1.0f, 3.5f, teal);
    vfx_light(v, mouth, teal, 1.5f + 0.2f * sinf(time * 51.0f), 8.0f, 0.0f);
    vfx_light(v, up(hit, 1.0f), teal, 1.5f + 0.2f * sinf(time * 37.0f), 11.0f, 0.0f);
}

/* Bile, as long as her stomach lasts: thick ropes of it out of the open jaw. */
static void bile_stream(Vfx *v, const BossBody *b, float yaw, float strength, Color c, Color deep)
{
    for (int n = vfx_rate(v, 520.0f * strength); n > 0; --n) {
        const float a = yaw + vfx_random(v, -0.5f, 0.5f), sp = vfx_random(v, 6.0f, 13.0f);
        const Vector3 vel = out((Vector3){ 0, vfx_random(v, -0.5f, 2.5f), 0 }, a, sp);
        const float shade = vfx_random(v, 0, 1);
        if (shade < 0.25f) vfx_rubble(v, b->mouth, vel, 0.9f, vfx_random(v, 0.08f, 0.2f), ColorLerp(deep, c, vfx_random(v, 0.1f, 0.6f)));
        else vfx_glow(v, b->mouth, vel, 0.9f, vfx_random(v, 0.14f, 0.28f), ColorAlpha(ColorLerp(c, deep, 0.7f * shade), 0.8f), 9.0f);
    }
    for (int n = vfx_rate(v, 40.0f * strength); n > 0; --n)
        vfx_smoke(v, b->mouth, out((Vector3){ 0, 0.5f, 0 }, yaw + vfx_random(v, -0.4f, 0.4f), vfx_random(v, 3.0f, 9.0f)), 1.1f, 0.5f, 2.0f, ColorAlpha(ColorLerp(deep, c, 0.4f), 0.45f));
    vfx_light(v, Vector3Add(b->mouth, Vector3Scale(b->gaze, 0.6f)), c, 1.6f * strength, 8.0f, 0.0f);
}

void boss_fx_act(Vfx *v, const Entity *e, const BossBody *b, float alpha, float time)
{
    const Vector3 pos = b->foot;
    const BossColors c = boss_colors((MobKind)e->mob_kind);
    const float left = fmaxf((float)e->timer_ticks - alpha, 0.0f);
    trails(v, b, c.light);
    switch ((BossMove)e->boss_move) {
    case LORD_MARROW_FEAST:
        charge(v, b->mouth, 0.8f + 0.2f * sinf(time * 5.0f), 1.6f, c.light, time);
        motes_ring(v, pos, 2.4f, 70.0f, 4.0f, c.light);
        vfx_mark_ring(v, pos, 2.4f + 0.3f * sinf(time * 5.0f), 0.1f, ColorAlpha(c.light, 0.6f));
        break;
    case WYRM_DROWNING_JET: water_jet(v, e, b, time); break;
    case TROLL_RAMPAGE: {
        const float yaw = angle_to_radians(e->boss_aim_lock);
        warn_lane(v, pos, out(pos, yaw, 10.5f * left * TICK_S), fx_to_float(e->radius) + 0.8f, 0.8f, c.light);
        for (int n = vfx_rate(v, 110.0f); n > 0; --n)
            vfx_smoke(v, on_land(v, out(pos, vfx_random(v, 0, 2 * PI), 1.0f)), out((Vector3){ 0, vfx_random(v, 0.6f, 2.2f), 0 }, yaw + PI + vfx_random(v, -0.9f, 0.9f), 2.5f), vfx_random(v, 0.8f, 1.6f), 0.5f, 1.8f, ColorAlpha(EARTH, 0.6f));
        for (int n = vfx_rate(v, 60.0f); n > 0; --n)
            vfx_rubble(v, on_land(v, pos), out((Vector3){ 0, vfx_random(v, 3.0f, 7.0f), 0 }, yaw + PI + vfx_random(v, -1.4f, 1.4f), vfx_random(v, 1.0f, 4.0f)), 1.4f, vfx_random(v, 0.06f, 0.2f), EARTH);
        if (vfx_rate(v, 5.0f)) impact(v, out(pos, yaw + 0.5f * PI, vfx_random(v, -0.7f, 0.7f)), 0.55f, c.light, EARTH);      /* every step */
        break;
    }
    case TROLL_BARKSKIN: {      /* the ring closes in on the moment the bark bursts */
        const float p = 1.0f - Clamp(left / (float)boss_move_def(TROLL_BARKSKIN)->act, 0.0f, 1.0f);
        warn_disc(v, pos, fx_to_float(boss_move_def(TROLL_BARKSKIN)->reach), p * p, c.light);
        vfx_light(v, b->chest, c.light, 0.5f + 1.4f * p * p + 0.2f * sinf(time * (6.0f + 20.0f * p)), 6.0f + 4.0f * p, 0.0f);
        for (int n = vfx_rate(v, 30.0f + 160.0f * p * p); n > 0; --n)      /* it glows through the seams */
            vfx_glow(v, up(out(pos, vfx_random(v, 0, 2 * PI), 1.5f), vfx_random(v, 0.3f, 3.6f)), (Vector3){ 0, vfx_random(v, 0.5f, 2.0f), 0 }, 0.6f, 0.11f, c.light, 0.0f);
        break;
    }
    default: break;
    }
}

void boss_fx_after(Vfx *v, const Entity *e, BossMove move, const BossBody *b, float strength, float time)
{
    const BossColors c = boss_colors((MobKind)e->mob_kind);
    if (strength > 0.9f) trails(v, b, move == KING_SWORDPLAY && e->boss_phase >= 2 ? EMBER : c.light);
    if (move == MOTHER_BILE_SPEW && strength > 0.45f) bile_stream(v, b, angle_to_radians(e->boss_aim_lock), Clamp((strength - 0.45f) * 5.0f, 0.0f, 1.0f), c.light, c.deep);
    if (b->armed && strength > 0.3f)      /* the edge still smokes */
        for (int n = vfx_rate(v, 50.0f * strength); n > 0; --n)
            vfx_glow(v, Vector3Lerp(b->grip, b->tip, vfx_random(v, 0.3f, 1.0f)), (Vector3){ 0, 1.0f, 0 }, 0.5f, 0.09f, c.light, 0.0f);
    (void)time;
}

/* ------------------------------------------------------------------- hazards */

static void draw_fence(Vfx *v, Vector3 a, Vector3 b, float strength, Color c)
{
    vfx_mark_lane(v, a, b, 0.4f, ColorAlpha(HURTS, 0.30f * strength), BLEND_ADDITIVE);
    if (vfx_rate(v, 22.0f * strength)) {
        const float h = vfx_random(v, 0.4f, 1.7f);
        vfx_bolt(v, up(a, h), up(b, vfx_random(v, 0.4f, 1.7f)), 0.14f, 0.035f, c);
    }
}

/* A wall of black water that leans the way it goes, foam along its lip. */
static void draw_tide(Vfx *v, const HazardView *h, float time)
{
    enum { ACROSS = 28, RISE = 5 };
    static const float SHAPE[RISE][2] = { { -2.6f, 0.0f }, { -1.2f, 0.75f }, { -0.3f, 1.55f }, { 0.45f, 1.80f }, { 0.95f, 1.35f } };
    const float half = fx_to_float(HAZARD_TIDE_HALF), grow = h->armed ? Clamp(h->age * 5.0f, 0.15f, 1.0f) * Clamp(h->left * 3.0f, 0.0f, 1.0f) : 0.15f * h->arming;
    const Vector2 way = { sinf(h->yaw), cosf(h->yaw) };
    Vector3 last[RISE] = { 0 };
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ALPHA);
    for (int i = 0; i <= ACROSS; ++i) {
        const float s = 2.0f * (float)i / (float)ACROSS - 1.0f, x = s * half;
        const float swell = grow * (1.0f - 0.55f * s * s) * (0.88f + 0.12f * sinf(time * 7.0f + s * 9.0f));
        Vector3 now[RISE];
        for (int k = 0; k < RISE; ++k) {
            const float f = SHAPE[k][0] * (0.4f + 0.6f * grow) - 0.9f * s * s;      /* the ends hang back */
            now[k] = (Vector3){ h->pos.x + way.x * f + way.y * x, h->pos.y, h->pos.z + way.y * f - way.x * x };
            now[k].y = vfx_land(v, now[k].x, now[k].y, now[k].z) + SHAPE[k][1] * swell;
        }
        for (int k = 0; k + 1 < RISE && i > 0; ++k) {
            const Color deep = ColorAlpha(ColorLerp((Color){ 8, 30, 36, 255 }, (Color){ 92, 140, 142, 255 }, (float)k / (float)(RISE - 1)), 0.88f);
            DrawTriangle3D(last[k], now[k], now[k + 1], deep); DrawTriangle3D(last[k], now[k + 1], now[k], deep);
            DrawTriangle3D(last[k], now[k + 1], last[k + 1], deep); DrawTriangle3D(last[k], last[k + 1], now[k + 1], deep);
        }
        if (h->armed) {
            const float lump = 0.16f + 0.14f * fabsf(sinf((float)i * 2.7f + time * 5.0f));      /* foam rides the lip in blocks */
            DrawCubeV(up(now[3], 0.04f), (Vector3){ lump * 1.6f, lump, lump * 1.6f }, FOAM);
            DrawCubeV(now[4], (Vector3){ lump, lump * 0.8f, lump }, ColorLerp(WATER, FOAM, 0.6f));
            for (int n = vfx_rate(v, 14.0f); n > 0; --n)
                vfx_spark(v, now[3], (Vector3){ way.x * 7.0f + vfx_random(v, -1, 1), vfx_random(v, 0.5f, 3.5f), way.y * 7.0f + vfx_random(v, -1, 1) }, 0.6f, 0.07f, FOAM, 10.0f);
            if (vfx_rate(v, 2.5f)) vfx_smoke(v, now[1], (Vector3){ way.x * 2.0f, 0.8f, way.y * 2.0f }, 1.3f, 0.7f, 2.2f, ColorAlpha(FOAM, 0.28f));
        }
        for (int k = 0; k < RISE; ++k) last[k] = now[k];
    }
    rlDrawRenderBatchActive();
    EndBlendMode();
    rlEnableDepthMask();
    if (h->armed) vfx_light(v, up(on_land(v, h->pos), 1.2f), boss_colors(MOB_WATER_SNAKE).light, 1.0f * grow, 8.0f, 0.0f);
    const Vector3 a = { h->pos.x + way.y * half, 0, h->pos.z - way.x * half }, b = { h->pos.x - way.y * half, 0, h->pos.z + way.x * half };
    vfx_mark_lane(v, a, b, 0.12f, ColorAlpha(HURTS, 0.55f), BLEND_ADDITIVE);
}

static void draw_whirlpool(Vfx *v, const HazardView *h, float time)
{
    const float r = h->radius * (h->armed ? Clamp(h->left * 4.0f, 0.4f, 1.0f) : h->arming);
    const bool swells = h->armed && h->left < (float)HAZARD_BURST_WARNING * TICK_S;
    disc(v, h->pos, r, (Color){ 5, 16, 20, 120 }, BLEND_ALPHA);
    disc(v, h->pos, r * 0.6f, (Color){ 3, 10, 14, 140 }, BLEND_ALPHA);
    for (int arm = 0; arm < 5; ++arm)      /* foam that turns in */
        for (int i = 0; i < 14; ++i) {
            const float k0 = (float)i / 14.0f, k1 = (float)(i + 1) / 14.0f, turn = time * 2.6f + (float)arm * 2.0f * PI / 5.0f;
            vfx_mark_lane(v, out(h->pos, turn + k0 * 3.4f, r * (1.0f - k0)), out(h->pos, turn + k1 * 3.4f, r * (1.0f - k1)), 0.10f * (1.0f - 0.5f * k0),
                          ColorAlpha(FOAM, 0.20f + 0.25f * k0), BLEND_ALPHA);
        }
    for (int i = 0; i < 70; ++i) {         /* what floats on it is dragged in and down */
        const float s = (float)i * 0.6180340f + time * 0.55f, k = s - floorf(s), a = (float)i * 1.7f + time * 2.6f + k * 5.0f;
        const float size = 0.10f + 0.12f * fabsf(sinf((float)i * 1.3f));
        DrawCubeV(up(on_land(v, out(h->pos, a, r * (1.0f - k))), 0.12f * (1.0f - k)), (Vector3){ size, size, size }, ColorLerp(WATER, FOAM, fabsf(sinf((float)i))));
    }
    for (int n = vfx_rate(v, 90.0f); n > 0; --n) {
        const float a = vfx_random(v, 0, 2 * PI), q = r * vfx_random(v, 0.5f, 1.0f);
        vfx_spark(v, on_land(v, out(h->pos, a, q)), Vector3Add(out((Vector3){ 0, 1.2f, 0 }, a + 0.5f * PI, 6.0f), out((Vector3){ 0 }, a + PI, 3.0f)), 0.5f, 0.07f, FOAM, 4.0f);
    }
    vfx_light(v, up(h->pos, 0.8f), boss_colors(MOB_WATER_SNAKE).light, (h->armed ? 0.9f : 0.5f * h->arming) + (swells ? 1.2f : 0.0f), r + 3.0f, 0.0f);
    vfx_mark_ring(v, h->pos, 1.6f, 0.1f, ColorAlpha(HURTS, h->armed ? 0.7f : 0.4f * h->arming));
    if (swells) warn_disc(v, h->pos, 3.4f, 1.0f - h->left / ((float)HAZARD_BURST_WARNING * TICK_S), FOAM);
}

/* The ground itself stands up in a ring and runs outward. */
static void draw_quake(Vfx *v, const Entity *z, const HazardView *h, float alpha)
{
    const float r = fx_to_float(hazard_ring_radius(z)) + (h->armed ? fx_to_float(hazard_def(HAZARD_QUAKE)->speed) * alpha : 0.0f);
    if (!h->armed) return;
    const float fade = Clamp(h->left * 2.0f, 0.0f, 1.0f);
    const int n = (int)Clamp(2.0f * PI * r / 0.42f, 12.0f, 230.0f);
    for (int i = 0; i < n; ++i) {
        const float a = 2.0f * PI * (float)i / (float)n;
        const u32 mix = ((u32)i * 2654435761u + z->id * 97u) >> 16;
        const float wild = (float)(mix & 255u) / 255.0f, tall = (0.30f + 0.75f * wild) * fade, wide = 0.26f + 0.2f * (float)((mix >> 8) & 15u) / 15.0f;
        const Vector3 q = on_land(v, out(h->pos, a, r + 0.25f * (wild - 0.5f)));
        DrawCubeV(up(q, 0.5f * tall - 0.1f), (Vector3){ wide, tall, wide }, ColorBrightness(EARTH, -0.35f + 0.45f * wild));
    }
    vfx_mark_ring(v, h->pos, r, 0.16f, ColorAlpha(HURTS, 0.8f * fade));
    const Color hot = boss_colors(MOB_ELDER_TROLL).light;
    vfx_mark_ring(v, h->pos, fmaxf(r - 0.7f, 0.1f), 0.9f, ColorAlpha(hot, 0.16f * fade));      /* the earth is hot where it was just torn */
    for (int k = vfx_rate(v, 12.0f * r); k > 0; --k) {
        const float a = vfx_random(v, 0, 2 * PI);
        vfx_rubble(v, on_land(v, out(h->pos, a, r)), out((Vector3){ 0, vfx_random(v, 2.0f, 5.0f), 0 }, a, 3.0f), 0.9f, vfx_random(v, 0.06f, 0.16f), EARTH);
        vfx_spark(v, on_land(v, out(h->pos, a, r)), out((Vector3){ 0, vfx_random(v, 1.0f, 4.0f), 0 }, a, 4.0f), 0.4f, 0.06f, hot, 9.0f);
    }
    for (int k = vfx_rate(v, 110.0f); k > 0; --k) {
        const Vector3 q = on_land(v, out(h->pos, vfx_random(v, 0, 2 * PI), r));
        vfx_smoke(v, q, (Vector3){ 0, 1.3f, 0 }, 1.1f, 0.4f, 1.7f, ColorAlpha(EARTH, 0.5f));
    }
}

/* One of the court: a tall, empty robe with a blade held out before it. */
static void draw_spectre(Vfx *v, const HazardView *h, Color c)
{
    const float yaw = atan2f(h->home.x - h->pos.x, h->home.z - h->pos.z);
    const float run = h->armed ? Clamp(h->age / 0.23f, 0.0f, 1.0f) : 0.0f;
    const Vector3 at = Vector3Lerp(h->pos, h->home, run);
    const float ghost = h->armed ? 0.75f : 0.15f + 0.45f * h->arming;
    if (!h->armed) warn_lane(v, h->pos, h->home, h->radius, h->arming, c);
    const Vector3 lean = out((Vector3){ 0 }, yaw, h->armed ? 0.7f : 0.0f);
    const Vector3 foot = up(on_land(v, at), 0.15f), neck = Vector3Add(up(foot, 2.0f), lean), crown = up(neck, 0.5f);
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    DrawCylinderEx(foot, neck, 0.62f, 0.26f, 8, ColorAlpha(c, 0.35f * ghost));
    if (h->armed) DrawCylinderEx(up(neck, 0.1f), Vector3Subtract(up(foot, 1.0f), out((Vector3){ 0 }, yaw, 2.6f)), 0.32f, 0.02f, 8, ColorAlpha(c, 0.30f));      /* the cloak, torn back by its run */
    DrawCylinderEx(foot, neck, 0.40f, 0.16f, 8, ColorAlpha(c, 0.45f * ghost));
    DrawCubeV(up(neck, 0.22f), (Vector3){ 0.32f, 0.36f, 0.32f }, ColorAlpha(c, 0.6f * ghost));
    for (int i = 0; i < 5; ++i) {
        const float a = 2.0f * PI * (float)i / 5.0f;
        DrawCubeV(out(crown, a, 0.17f), (Vector3){ 0.06f, 0.22f, 0.06f }, ColorAlpha(c, ghost));
    }
    const Vector3 grip = out(up(foot, 1.35f), yaw, 0.45f);
    DrawCylinderEx(grip, out(up(grip, h->armed ? 0.0f : 1.2f), yaw, h->armed ? 1.9f : 0.5f), 0.07f, 0.02f, 4, ColorAlpha(WHITE, 0.8f * ghost));
    rlDrawRenderBatchActive();
    EndBlendMode();
    rlEnableDepthMask();
    vfx_light(v, up(foot, 1.3f), c, h->armed ? 1.1f : 0.6f * h->arming, 5.0f, 0.0f);
    for (int n = vfx_rate(v, h->armed ? 420.0f : 50.0f); n > 0; --n)
        vfx_glow(v, up(at, vfx_random(v, 0.2f, 2.3f)), Vector3Add(out((Vector3){ 0 }, yaw + PI, h->armed ? 2.5f : 0.3f), (Vector3){ vfx_random(v, -0.5f, 0.5f), 0.5f, vfx_random(v, -0.5f, 0.5f) }), 0.55f, 0.15f, c, 0.0f);
    for (int n = vfx_rate(v, 24.0f); n > 0; --n)      /* its hem is mist */
        vfx_smoke(v, on_land(v, at), (Vector3){ vfx_random(v, -0.6f, 0.6f), 0.3f, vfx_random(v, -0.6f, 0.6f) }, 1.0f, 0.5f, 1.3f, ColorAlpha(c, 0.18f));
}

static void draw_cord(Vfx *v, const HazardView *h, const BossBody *her, float time)
{
    const Color bile = boss_colors(MOB_ROT_MOTHER).light;
    const Vector3 a = her ? her->chest : up(h->home, 2.2f), b = up(h->pos, 1.0f);
    const float reach = h->armed ? 1.0f : h->arming, length = Vector3Distance(a, b);
    const float taut = Clamp(length / fx_to_float(HAZARD_CORD_LENGTH), 0.0f, 1.0f);
    const Color flesh = ColorLerp((Color){ 122, 66, 62, 255 }, (Color){ 226, 190, 160, 255 }, taut * taut);
    Vector3 last = a;
    for (int i = 1; i <= 18; ++i) {
        const float k = (float)i / 18.0f * reach;
        Vector3 q = Vector3Lerp(a, b, k);
        q.y -= sinf(k * PI) * 1.1f * (1.0f - taut);
        const float beat = h->armed ? fmaxf(0.0f, sinf(time * 6.0f + k * 9.0f)) : 0.0f;      /* it drinks: lumps run to her */
        DrawCylinderEx(last, q, 0.08f + 0.08f * beat, 0.08f + 0.08f * beat, 7, ColorLerp(flesh, BLOOD, beat));
        if (beat > 0.8f && vfx_rate(v, 14.0f)) vfx_glow(v, q, (Vector3){ vfx_random(v, -0.4f, 0.4f), 0, vfx_random(v, -0.4f, 0.4f) }, 0.8f, 0.10f, beat > 0.95f ? bile : BLOOD, 9.0f);
        last = q;
    }
    vfx_light(v, a, bile, 0.8f + 0.3f * sinf(time * 6.0f), 5.0f, 0.0f);
    vfx_light(v, b, (Color){ 220, 60, 50, 255 }, h->armed ? 0.7f - 0.3f * sinf(time * 6.0f) : 0.0f, 3.5f, 0.0f);
    /* how far it still reaches: beyond this ring it tears */
    vfx_mark_ring(v, h->home, fx_to_float(HAZARD_CORD_LENGTH), 0.10f, ColorAlpha(SAFE, 0.2f + 0.5f * taut));
}

static void draw_flies(Vfx *v, const Entity *z, const HazardView *h, float time)
{
    const float r = h->radius * (h->armed ? Clamp(h->left, 0.0f, 1.0f) : h->arming);
    for (int i = 0; i < 130; ++i) {
        const float s = (float)i * 2.39996f + (float)z->id, w = 5.0f + (float)(i % 7);
        const Vector3 q = { h->pos.x + r * cosf(s + time * w * 0.7f) * sinf((float)i + time * 3.1f), h->pos.y + 1.1f + r * 0.7f * sinf(s * 1.7f + time * w * 0.5f),
                            h->pos.z + r * sinf(s + time * w * 0.6f) * cosf((float)i * 0.7f + time * 2.3f) };
        const float size = 0.04f + 0.022f * (float)(i % 3);
        DrawCubeV(q, (Vector3){ size * 1.6f, size, size }, z->hit_flash_ticks ? RAYWHITE : i % 5 == 0 ? (Color){ 150, 190, 70, 255 } : (Color){ 14, 16, 10, 255 });      /* bodies like flies have: black, and here and there green */
    }
    vfx_mark_ring(v, h->pos, h->radius, 0.10f, ColorAlpha(HURTS, 0.7f));
    if (vfx_rate(v, 14.0f)) vfx_smoke(v, up(h->pos, 1.0f), (Vector3){ 0, 0.3f, 0 }, 0.8f, 0.8f, 1.5f, ColorAlpha((Color){ 70, 84, 30, 255 }, 0.5f));
}

static void draw_whirlwind(Vfx *v, const HazardView *h, float time, Color c)
{
    const float grow = h->armed ? Clamp(h->left * 2.0f, 0.0f, 1.0f) : h->arming;
    for (int i = 0; i < 9; ++i) {      /* rings of torn air, each a little off the last */
        const float k = (float)i / 8.0f, a = time * (9.0f - 4.0f * k) + (float)i * 1.3f, r = (0.25f + 1.15f * k) * grow;
        const Vector3 q = { h->pos.x + 0.22f * sinf(time * 2.0f + k * 4.0f), h->pos.y + 0.15f + 3.4f * k * grow, h->pos.z + 0.22f * cosf(time * 1.7f + k * 4.0f) };
        for (int s = 0; s < 3; ++s)
            for (int j = 0; j < 5; ++j) {
                const float b = a + (float)s * 2.0f * PI / 3.0f + (float)j * 0.22f;
                DrawCubeV(out(q, b, r), (Vector3){ 0.10f + 0.05f * k, 0.08f, 0.10f + 0.05f * k }, ColorAlpha(ColorLerp((Color){ 88, 92, 108, 255 }, c, 0.25f * (float)j / 4.0f), 0.55f - 0.08f * (float)j));
            }
    }
    for (int i = 0; i < 26; ++i) {         /* branches and stones it has picked up */
        const float k = (float)(i % 13) / 13.0f, a = time * (7.0f - 3.0f * k) + (float)i * 2.4f, size = 0.07f + 0.09f * fabsf(sinf((float)i * 1.9f));
        DrawCubeV(up(out(h->pos, a, (0.6f + 1.5f * k) * grow), 0.3f + 3.6f * k * grow + 0.2f * sinf(time * 5.0f + (float)i)), (Vector3){ size, size, i % 4 ? size : 4.0f * size }, ColorBrightness(EARTH, 0.25f * sinf((float)i)));
    }
    if (h->armed) vfx_light(v, up(h->pos, 1.6f), c, 0.5f + 0.3f * sinf(time * 23.0f), 5.0f, 0.0f);
    for (int n = vfx_rate(v, 60.0f); n > 0; --n) {
        const float a = vfx_random(v, 0, 2 * PI);
        vfx_smoke(v, on_land(v, out(h->pos, a, 1.0f)), Vector3Add(out((Vector3){ 0 }, a + 1.4f, 3.0f), (Vector3){ 0, 2.4f, 0 }), 0.7f, 0.25f, 0.8f, ColorAlpha(EARTH, 0.4f));
    }
    if (h->armed && vfx_rate(v, 6.0f)) vfx_bolt(v, up(h->pos, 0.2f), up(h->pos, 3.6f), 0.14f, 0.05f, c);
    vfx_mark_ring(v, h->pos, h->radius, 0.09f, ColorAlpha(HURTS, h->armed ? 0.7f : 0.4f * h->arming));
}

static void draw_puddle(Vfx *v, const Entity *z, const HazardView *h, float time, Color light, Color deep)
{
    if (h->armed && z->spell == HAZARD_BILE) vfx_light(v, up(h->pos, 0.4f), light, 0.35f, h->radius + 2.0f, 0.0f);
    const float r = h->radius * (h->armed ? Clamp(h->left * 2.0f, 0.0f, 1.0f) : h->arming);
    for (int i = 0; i < 5; ++i) {      /* never a clean circle */
        const float a = (float)i * 2.4f + (float)z->id, o = i ? 0.45f * r : 0.0f;
        disc(v, out(h->pos, a, o), r * (i ? 0.55f : 0.72f), ColorAlpha(deep, 0.55f), BLEND_ALPHA);
    }
    disc(v, h->pos, r * 0.6f, ColorAlpha(light, 0.10f + 0.04f * sinf(time * 3.0f + (float)z->id)), BLEND_ADDITIVE);
    vfx_mark_ring(v, h->pos, r, 0.05f, ColorAlpha(HURTS, 0.35f));
    for (int n = vfx_rate(v, 7.0f); n > 0; --n) {
        const Vector3 q = on_land(v, out(h->pos, vfx_random(v, 0, 2 * PI), r * sqrtf(vfx_random(v, 0, 1))));
        vfx_glow(v, q, (Vector3){ 0, 0.7f, 0 }, 0.7f, 0.09f, light, 0.0f);
    }
}

static void draw_order(Vfx *v, const HazardView *h, Color c, float toll)
{
    const float r = 16.0f, p = h->arming;
    vfx_light(v, up(h->pos, 4.5f), c, 0.5f * p + 1.4f * toll * toll, 17.0f, 0.0f);
    motes_ring(v, h->pos, 0.6f + (r - 0.6f) * (1.0f - toll), 160.0f, 2.0f, c);
    for (int n = vfx_rate(v, 60.0f * p); n > 0; --n)      /* gold dust falls from the bell */
        vfx_glow(v, up(out(h->pos, vfx_random(v, 0, 2 * PI), vfx_random(v, 0.3f, 1.1f)), 5.4f), (Vector3){ 0, -0.6f, 0 }, 1.6f, 0.08f, c, 0.8f);
    vfx_mark_ring(v, h->pos, r, 0.18f, ColorAlpha(HURTS, 0.8f));
    for (int i = 0; i < 3; ++i)      /* rings that close on him: the bell tolls when they are there */
        vfx_mark_ring(v, h->pos, 0.6f + (r - 0.6f) * (1.0f - toll) * (1.0f - 0.16f * (float)i), 0.42f - 0.1f * (float)i, ColorAlpha(c, (0.35f + 0.6f * toll) * (1.0f - 0.25f * (float)i)));
    for (int i = 0; i < 12; ++i) {   /* rays that lead every eye to him */
        const float a = 2.0f * PI * (float)i / 12.0f;
        vfx_mark_lane(v, out(h->pos, a, 2.0f), out(h->pos, a, 2.0f + 13.0f * p), 0.05f, ColorAlpha(c, 0.18f + 0.3f * toll), BLEND_ADDITIVE);
    }
}

static void draw_mark(Vfx *v, const Entity *z, const HazardView *h, float time, Color c)
{
    if (h->armed) return;
    const bool locked = z->timer_ticks <= HAZARD_MARK_LOCK;
    const float p = h->arming;
    if (locked) warn_disc(v, h->pos, h->radius, 1.0f - (float)z->timer_ticks / (float)HAZARD_MARK_LOCK, c);
    else vfx_mark_ring(v, h->pos, h->radius, 0.08f, ColorAlpha(c, 0.4f + 0.3f * p));
    for (int i = 0; i < 3; ++i) {      /* three strokes of a rune that spin until it settles */
        const float a = (locked ? 0.0f : time * 2.5f) + (float)i * 2.0f * PI / 3.0f;
        vfx_mark_lane(v, out(h->pos, a, h->radius * 0.9f), out(h->pos, a + 2.1f, h->radius * 0.9f), 0.045f, ColorAlpha(c, 0.55f), BLEND_ADDITIVE);
    }
    motes_ring(v, h->pos, h->radius, 20.0f + 60.0f * p, 3.0f, c);
    if (locked) {      /* the first threads feel their way down */
        if (vfx_rate(v, 26.0f)) vfx_bolt(v, up(out(h->pos, vfx_random(v, 0, 2 * PI), 1.0f), 9.0f), out(h->pos, vfx_random(v, 0, 2 * PI), h->radius), 0.08f, 0.02f, c);
        vfx_light(v, up(h->pos, 1.0f), c, 0.8f, 6.0f, 0.0f);
    }
}

static void draw_hazard(Vfx *v, const SimState *s, const Entity *z, const HazardView *h, MobKind boss, float alpha, float time)
{
    const BossColors c = boss_colors(boss);
    const BossBody *body = vfx_body(v, boss, h->home);
    switch ((HazardKind)z->spell) {
    case HAZARD_BONE_SPIKE:
        if (h->armed) break;
        warn_disc(v, h->pos, h->radius, h->arming, c.light);
        for (int n = vfx_rate(v, 34.0f * h->arming); n > 0; --n) {      /* light from below, through the earth that lifts */
            const Vector3 q = on_land(v, out(h->pos, vfx_random(v, 0, 2 * PI), h->radius * vfx_random(v, 0, 0.8f)));
            vfx_rubble(v, q, (Vector3){ 0, vfx_random(v, 1.0f, 3.0f), 0 }, 0.6f, vfx_random(v, 0.05f, 0.11f), EARTH);
            vfx_glow(v, q, (Vector3){ 0, 1.6f, 0 }, 0.4f, 0.14f, c.light, 0.0f);
        }
        break;
    case HAZARD_BONE_RIB:
        if (!h->armed) vfx_mark_ring(v, h->pos, h->radius * 1.3f, 0.08f, ColorAlpha(c.light, 0.6f));
        break;
    case HAZARD_GRAVE:
        warn_disc(v, h->pos, h->radius, h->arming, c.light);
        motes_ring(v, h->pos, h->radius * 0.6f, 40.0f, 1.8f, c.light);
        vfx_light(v, up(h->pos, 0.6f), c.light, 0.7f * h->arming + 0.15f * sinf(time * 9.0f), 5.0f, 0.0f);
        if (vfx_rate(v, 9.0f)) vfx_smoke(v, on_land(v, h->pos), (Vector3){ vfx_random(v, -0.5f, 0.5f), 0.3f, vfx_random(v, -0.5f, 0.5f) }, 1.8f, 0.8f, 2.2f, ColorAlpha(c.light, 0.10f));
        break;
    case HAZARD_ORDER:     draw_order(v, h, c.light, hazard_toll(z, h)); break;
    case HAZARD_SPECTRE:   draw_spectre(v, h, GHOST); break;
    case HAZARD_CINDER:
        draw_puddle(v, z, h, time, (Color){ 255, 120, 40, 255 }, (Color){ 24, 12, 8, 255 });
        if (h->armed) vfx_light(v, up(h->pos, 0.5f), EMBER, 0.8f + 0.2f * sinf(time * 17.0f + (float)z->id), 4.5f, 0.0f);
        for (int n = vfx_rate(v, h->armed ? 60.0f : 8.0f); n > 0; --n) {
            const Vector3 q = on_land(v, out(h->pos, vfx_random(v, 0, 2 * PI), h->radius * sqrtf(vfx_random(v, 0, 1))));
            vfx_glow(v, q, (Vector3){ vfx_random(v, -0.2f, 0.2f), vfx_random(v, 1.2f, 3.4f), vfx_random(v, -0.2f, 0.2f) }, 0.8f, 0.24f, EMBER, 0.0f);
        }
        break;
    case HAZARD_WHIRLPOOL: draw_whirlpool(v, h, time); break;
    case HAZARD_TIDE:      draw_tide(v, h, time); break;
    case HAZARD_COIL:
        vfx_mark_ring(v, h->pos, fx_to_float(hazard_ring_radius(z)), 0.2f, ColorAlpha(HURTS, 0.35f + 0.5f * h->arming));
        if (h->armed) {      /* scales grind the earth up */
            const float r = fx_to_float(hazard_ring_radius(z));
            for (int n = vfx_rate(v, 150.0f); n > 0; --n) {
                const float a = vfx_random(v, 0, 2 * PI);
                vfx_rubble(v, on_land(v, out(h->pos, a, r)), out((Vector3){ 0, vfx_random(v, 1.5f, 4.0f), 0 }, a + 0.5f * PI, 3.0f), 0.8f, vfx_random(v, 0.05f, 0.14f), n & 1 ? EARTH : WATER);
                vfx_smoke(v, on_land(v, out(h->pos, a, r)), (Vector3){ 0, 1.0f, 0 }, 0.9f, 0.4f, 1.4f, ColorAlpha(n & 1 ? EARTH : FOAM, 0.3f));
            }
            vfx_light(v, up(h->pos, 1.0f), c.light, 0.9f, r + 3.0f, 0.0f);
        }
        warn_disc(v, h->pos, fx_to_float(HAZARD_COIL_END), h->armed ? Clamp(h->age / 1.4f, 0.0f, 1.0f) : 0.1f, c.light);
        break;
    case HAZARD_EGG:
        disc(v, h->pos, 0.9f, ColorAlpha(c.deep, 0.6f), BLEND_ALPHA);
        if (vfx_rate(v, 9.0f)) vfx_glow(v, up(h->pos, 0.75f), (Vector3){ 0, 0.05f, 0 }, 0.7f, 0.95f, ColorAlpha(c.light, 0.22f + 0.12f * sinf(time * 3.0f)), 0.0f);      /* something is alight in there */
        vfx_light(v, up(h->pos, 0.8f), c.light, 0.45f + 0.2f * sinf(time * (h->left < 1.6f ? 16.0f : 3.0f)), 3.5f, 0.0f);
        if (h->armed && h->left < 1.6f && vfx_rate(v, 20.0f)) vfx_glow(v, up(h->pos, 1.0f), (Vector3){ vfx_random(v, -1, 1), 1.5f, vfx_random(v, -1, 1) }, 0.5f, 0.1f, c.light, 6.0f);
        break;
    case HAZARD_SPORES: {
        const float r = h->radius * (h->armed ? Clamp(h->left, 0.0f, 1.0f) : 1.0f);
        if (!h->armed) { warn_disc(v, h->pos, r, h->arming, c.light); break; }
        vfx_mark_ring(v, h->pos, r, 0.08f, ColorAlpha(HURTS, 0.5f));
        vfx_light(v, up(h->pos, 1.0f), c.light, 0.5f + 0.1f * sinf(time * 2.0f + (float)z->id), r + 2.0f, 0.0f);
        for (int n = vfx_rate(v, 34.0f); n > 0; --n) {
            const Vector3 q = up(on_land(v, out(h->pos, vfx_random(v, 0, 2 * PI), r * sqrtf(vfx_random(v, 0, 1)))), vfx_random(v, 0.2f, 1.6f));
            vfx_smoke(v, q, (Vector3){ vfx_random(v, -0.3f, 0.3f), 0.15f, vfx_random(v, -0.3f, 0.3f) }, 1.4f, 0.8f, 1.9f, ColorAlpha(ColorLerp(c.deep, c.light, 0.45f), 0.62f));
            vfx_glow(v, q, (Vector3){ 0, 0.3f, 0 }, 1.0f, 0.08f, c.light, 0.0f);
        }
        break;
    }
    case HAZARD_BILE:  draw_puddle(v, z, h, time, c.light, c.deep); break;
    case HAZARD_CORD:  draw_cord(v, h, body, time); break;
    case HAZARD_FLIES: draw_flies(v, z, h, time); break;
    case HAZARD_STORM_MARK: draw_mark(v, z, h, time, c.light); break;
    case HAZARD_HEX_STONE:
        for (u32 i = 0; i < s->entity_count; ++i)
            if (s->entities[i].id == z->target_id) draw_fence(v, h->pos, h->home, h->armed ? 1.0f : 0.35f * h->arming, c.light);
        break;
    case HAZARD_HEX_SEAL:
        if (h->armed) break;
        warn_disc(v, h->pos, h->radius, h->arming, HEX);
        vfx_light(v, up(h->pos, 2.0f), HEX, 1.5f * h->arming * h->arming, h->radius + 5.0f, 0.0f);
        if (vfx_rate(v, 14.0f * h->arming * h->arming)) vfx_bolt(v, up(out(h->pos, vfx_random(v, 0, 2 * PI), h->radius), 11.0f), up(out(h->pos, vfx_random(v, 0, 2 * PI), 1.0f), 8.0f), 0.12f, 0.05f, HEX);
        for (int n = vfx_rate(v, 170.0f * h->arming); n > 0; --n) {      /* the sky comes down towards it */
            const Vector3 q = up(out(h->pos, vfx_random(v, 0, 2 * PI), h->radius * vfx_random(v, 0, 1)), 7.0f);
            vfx_glow(v, q, (Vector3){ 0, -7.0f, 0 }, 0.9f, 0.10f, c.light, 0.0f);
        }
        break;
    case HAZARD_WHIRLWIND: draw_whirlwind(v, h, time, c.light); break;
    case HAZARD_QUAKE: draw_quake(v, z, h, alpha); break;
    case HAZARD_BOULDER:
        if (!h->armed) warn_disc(v, h->pos, 2.5f, h->arming, c.light);
        else {
            vfx_mark_ring(v, h->pos, h->radius, 0.10f, ColorAlpha(HURTS, 0.7f));
            if (vfx_rate(v, 30.0f)) vfx_dust(v, on_land(v, h->pos), 4, 0.8f);
            for (int n = vfx_rate(v, 60.0f); n > 0; --n)
                vfx_rubble(v, on_land(v, h->pos), (Vector3){ vfx_random(v, -2, 2), vfx_random(v, 2.0f, 6.0f), vfx_random(v, -2, 2) }, 1.2f, vfx_random(v, 0.06f, 0.18f), EARTH);
        }
        break;
    case HAZARD_ROOTS:
        if (h->armed) break;
        warn_lane(v, h->pos, h->home, h->radius, h->arming, c.light);
        motes_line(v, h->pos, h->home, h->radius, 30.0f * h->arming, 1.0f, c.light);
        break;
    case HAZARD_SNARE:
        if (h->armed) break;
        warn_disc(v, h->pos, h->radius, h->arming, c.light);
        for (int n = vfx_rate(v, 14.0f + 40.0f * h->arming); n > 0; --n)
            vfx_rubble(v, on_land(v, out(h->pos, vfx_random(v, 0, 2 * PI), h->radius * vfx_random(v, 0, 0.9f))), (Vector3){ 0, vfx_random(v, 0.8f, 2.4f), 0 }, 0.5f, vfx_random(v, 0.04f, 0.10f), EARTH);
        break;
    case HAZARD_BLADE:     /* it hangs in its own light */
        for (int n = vfx_rate(v, 26.0f); n > 0; --n)
            vfx_glow(v, Vector3Add(h->pos, (Vector3){ vfx_random(v, -0.2f, 0.2f), vfx_random(v, -0.9f, 0.6f), vfx_random(v, -0.2f, 0.2f) }), (Vector3){ 0, -0.5f, 0 }, 0.6f, 0.09f, c.light, 0.0f);
        vfx_light(v, h->pos, c.light, 0.6f * h->arming, 5.0f, 0.0f);
        break;
    default: break;      /* a gust is over at once */
    }
}

/* A sword that is loose is a streak of light: at its speed the blade alone is not seen. */
static void draw_flying_blade(Vfx *v, const SimState *prev, const Entity *z, float alpha)
{
    const Vector3 tip = hazard_view(prev, z, alpha).pos, way = Vector3Normalize(to_v3(z->vel));
    const Color c = boss_colors(MOB_HOLLOW_KING).light;
    BeginBlendMode(BLEND_ADDITIVE);
    DrawCylinderEx(Vector3Subtract(tip, Vector3Scale(way, 4.2f)), Vector3Subtract(tip, Vector3Scale(way, 1.0f)), 0.005f, 0.14f, 6, ColorAlpha(c, 0.55f));
    DrawCylinderEx(Vector3Subtract(tip, Vector3Scale(way, 3.0f)), tip, 0.005f, 0.05f, 6, ColorAlpha(WHITE, 0.7f));
    EndBlendMode();
    vfx_light(v, tip, c, 1.0f, 5.0f, 0.0f);
    for (int n = vfx_rate(v, 120.0f); n > 0; --n)
        vfx_glow(v, Vector3Subtract(tip, Vector3Scale(way, vfx_random(v, 0.0f, 2.4f))), (Vector3){ vfx_random(v, -0.4f, 0.4f), vfx_random(v, -0.2f, 0.6f), vfx_random(v, -0.4f, 0.4f) }, 0.4f, 0.10f, c, 0.0f);
}

void boss_fx_hazards(Vfx *v, const SimState *prev, const SimState *s, float alpha, float time)
{
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *z = &s->entities[i];
        if (hazard_is_blade(z)) draw_flying_blade(v, prev, z, alpha);
        if (z->kind != ENTITY_HAZARD) continue;
        MobKind boss = z->spell == HAZARD_SNARE ? MOB_STILLWALKER : MOB_NONE;      /* the wood's own have no owner */
        for (u32 k = 0; k < s->entity_count; ++k) if (s->entities[k].id == z->owner_id) boss = (MobKind)s->entities[k].mob_kind;
        const HazardView h = hazard_view(prev, z, alpha);
        draw_hazard(v, s, z, &h, boss, alpha, time);
    }
}

/* -------------------------------------------------------------------- events */

static MobKind hazard_owner(HazardKind kind)      /* the event outlives the hazard: the kind tells whose it was */
{
    return kind == HAZARD_SNARE ? MOB_STILLWALKER : kind <= HAZARD_GRAVE ? MOB_CRYPT_LORD : kind <= HAZARD_CINDER ? MOB_HOLLOW_KING : kind <= HAZARD_COIL ? MOB_WATER_SNAKE
         : kind <= HAZARD_FLIES ? MOB_ROT_MOTHER : kind <= HAZARD_GUST ? MOB_STORM_CRONE : MOB_ELDER_TROLL;
}

/* A whole tree of lightning, and the ground it leaves behind. */
static void sky_bolt(Vfx *v, Vector3 at, float r, Color c)
{
    const Vector3 cloud = up(out(at, vfx_random(v, 0, 2 * PI), 2.5f), 26.0f);
    at = on_land(v, at);
    vfx_bolt(v, cloud, at, 0.42f, 0.20f, c);
    vfx_bolt(v, cloud, at, 0.30f, 0.08f, WHITE);
    for (int i = 0; i < 4; ++i)            /* it runs on along the ground */
        vfx_bolt(v, up(at, 0.15f), up(on_land(v, out(at, vfx_random(v, 0, 2 * PI), r * vfx_random(v, 0.9f, 1.6f))), 0.15f), 0.28f, 0.05f, c);
    vfx_glow(v, cloud, (Vector3){ 0 }, 0.35f, 9.0f, ColorAlpha(c, 0.5f), 0.0f);
    impact(v, at, 0.45f * r, c, EARTH);
    vfx_light(v, up(at, 2.0f), c, 4.0f, 18.0f, 0.35f);
    for (int i = 0; i < 40; ++i)
        vfx_spark(v, up(at, 0.3f), (Vector3){ vfx_random(v, -8, 8), vfx_random(v, 1, 9), vfx_random(v, -8, 8) }, vfx_random(v, 0.2f, 0.6f), 0.08f, i % 3 ? c : WHITE, 12.0f);
    for (int i = 0; i < 8; ++i) vfx_smoke(v, up(at, 0.3f), (Vector3){ vfx_random(v, -0.4f, 0.4f), vfx_random(v, 0.8f, 2.4f), vfx_random(v, -0.4f, 0.4f) }, 2.0f, 0.4f, 1.6f, ColorAlpha(NIGHT, 0.6f));
    vfx_flash(v, 0.7f);
}

static void hazard_event(Vfx *v, HazardKind kind, HazardEvent what, Vector3 at, Vector3 home)
{
    const BossColors c = boss_colors(hazard_owner(kind));
    if (what == HAZARD_EVENT_BROKEN) {
        const bool soft = kind == HAZARD_EGG || kind == HAZARD_FLIES;
        vfx_chunks(v, up(at, 0.8f), 40, 6.5f, kind == HAZARD_FLIES ? (Color){ 18, 20, 14, 255 } : c.matter);
        vfx_burst(v, up(at, 0.8f), 26, 5.0f, 0.5f, 0.13f, c.light);
        vfx_light(v, up(at, 0.8f), c.light, 1.6f, 6.0f, 0.35f);
        if (soft) vfx_smoke(v, up(at, 0.6f), (Vector3){ 0, 0.6f, 0 }, 1.0f, 0.6f, 1.8f, ColorAlpha(c.deep, 0.6f));
        return;
    }
    if (what == HAZARD_EVENT_PULSE) {
        if (kind == HAZARD_ORDER) {      /* the bell */
            vfx_wave(v, at, 0.5f, 16.0f, 1.4f, 0.6f, c.light);
            vfx_wave(v, at, 0.5f, 12.0f, 0.5f, 0.45f, WHITE);
            pillar(v, at, 0.55f, 24.0f, 0.55f, c.light);
            vfx_light(v, up(at, 5.0f), c.light, 3.0f, 22.0f, 0.6f);
            for (int i = 0; i < 70; ++i) {      /* the sound lifts the dust off the whole floor */
                const Vector3 q = on_land(v, out(at, vfx_random(v, 0, 2 * PI), 16.0f * sqrtf(vfx_random(v, 0.02f, 1))));
                vfx_smoke(v, q, (Vector3){ 0, vfx_random(v, 1.0f, 2.5f), 0 }, 1.0f, 0.3f, 1.4f, ColorAlpha(EARTH, 0.5f));
                vfx_glow(v, q, (Vector3){ 0, vfx_random(v, 2.0f, 6.0f), 0 }, 0.6f, 0.10f, c.light, 3.0f);
            }
            vfx_flash(v, 0.5f);
        } else vfx_burst(v, up(at, 0.8f), 20, 6.0f, 0.4f, 0.12f, c.light);
        return;
    }
    if (what == HAZARD_EVENT_ENDED) {
        switch (kind) {
        case HAZARD_WHIRLPOOL:      /* the column that throws everything back up */
            splash(v, at, 3.0f);
            for (int i = 0; i < 150; ++i) {
                const Vector3 vel = { vfx_random(v, -1.6f, 1.6f), vfx_random(v, 6.0f, 17.0f), vfx_random(v, -1.6f, 1.6f) };
                if (i % 3) vfx_spark(v, at, vel, 1.2f, 0.13f, FOAM, 13.0f);
                else vfx_rubble(v, at, vel, 1.3f, vfx_random(v, 0.12f, 0.3f), ColorLerp(WATER, FOAM, vfx_random(v, 0, 1)));
            }
            vfx_crack(v, at, 0.0f, PI, 4.0f, 3.2f, 5.0f, c.light);
            vfx_light(v, up(at, 3.0f), c.light, 2.5f, 15.0f, 0.7f);
            break;
        case HAZARD_COIL:    impact(v, at, 1.9f, c.light, WATER); splash(v, at, 1.4f); break;
        case HAZARD_EGG:
            vfx_chunks(v, up(at, 0.6f), 40, 6.0f, c.matter);
            for (int i = 0; i < 50; ++i) vfx_glow(v, up(at, 0.6f), (Vector3){ vfx_random(v, -4, 4), vfx_random(v, 1, 6), vfx_random(v, -4, 4) }, 0.8f, 0.16f, c.light, 10.0f);
            vfx_crack(v, at, 0.0f, PI, 0.8f, 1.4f, 5.0f, c.light);
            vfx_light(v, up(at, 0.8f), c.light, 2.0f, 7.0f, 0.4f);
            break;
        case HAZARD_CORD:    vfx_chunks(v, up(Vector3Lerp(at, home, 0.5f), 1.2f), 14, 3.0f, BLOOD); break;
        case HAZARD_BOULDER:
            impact(v, at, 1.4f, c.light, (Color){ 92, 88, 84, 255 });
            for (int i = 0; i < 36; ++i)      /* it goes to pieces, big ones */
                vfx_rubble(v, up(at, 1.0f), (Vector3){ vfx_random(v, -6, 6), vfx_random(v, 2, 8), vfx_random(v, -6, 6) }, 2.4f, vfx_random(v, 0.14f, 0.42f), ColorBrightness((Color){ 92, 88, 84, 255 }, vfx_random(v, -0.3f, 0.1f)));
            break;
        default: break;
        }
        return;
    }
    switch (kind) {      /* its warning is over */
    case HAZARD_BONE_SPIKE:
        for (int i = 0; i < 12; ++i)
            vfx_rubble(v, at, (Vector3){ vfx_random(v, -2.5f, 2.5f), vfx_random(v, 4.0f, 9.0f), vfx_random(v, -2.5f, 2.5f) }, 1.6f, vfx_random(v, 0.06f, 0.18f), i % 3 ? EARTH : BONE);
        for (int i = 0; i < 9; ++i) vfx_spark(v, at, (Vector3){ vfx_random(v, -2, 2), vfx_random(v, 4, 10), vfx_random(v, -2, 2) }, 0.5f, 0.07f, c.light, 8.0f);
        vfx_dust(v, at, 7, 1.0f);
        vfx_wave(v, at, 0.2f, 1.5f, 0.25f, 0.25f, c.light);
        vfx_light(v, up(at, 0.8f), c.light, 1.3f, 5.0f, 0.35f);
        break;
    case HAZARD_BONE_RIB:   vfx_chunks(v, at, 12, 5.0f, EARTH); vfx_dust(v, at, 5, 0.7f); vfx_light(v, up(at, 0.6f), c.light, 0.9f, 4.0f, 0.4f); break;
    case HAZARD_GRAVE:
        impact(v, at, 1.1f, c.light, EARTH);
        pillar(v, at, 0.35f, 9.0f, 0.7f, c.light);
        vfx_souls(v, at, 40, c.light);
        break;
    case HAZARD_SPECTRE:    vfx_wave(v, at, 0.2f, 2.4f, 0.35f, 0.3f, GHOST); vfx_burst(v, up(at, 1.2f), 24, 5.0f, 0.4f, 0.12f, GHOST); vfx_light(v, up(at, 1.2f), GHOST, 1.4f, 6.0f, 0.3f); break;
    case HAZARD_BLADE:
        vfx_wave(v, at, 0.1f, 1.2f, 0.12f, 0.2f, c.light);
        for (int i = 0; i < 16; ++i) vfx_spark(v, at, (Vector3){ vfx_random(v, -5, 5), vfx_random(v, -3, 5), vfx_random(v, -5, 5) }, 0.35f, 0.06f, c.light, 7.0f);
        vfx_light(v, at, c.light, 1.5f, 6.0f, 0.25f);
        break;
    case HAZARD_CINDER:
        vfx_burst(v, up(at, 0.2f), 30, 6.0f, 0.7f, 0.17f, EMBER);
        vfx_crack(v, at, 0.0f, PI, 1.3f, 1.2f, 5.0f, EMBER);
        break;
    case HAZARD_TIDE:       splash(v, at, 2.0f); break;
    case HAZARD_WHIRLPOOL:  vfx_wave(v, at, 7.0f, 0.5f, 0.8f, 0.6f, FOAM); splash(v, at, 1.2f); break;
    case HAZARD_COIL:       vfx_wave(v, at, 8.5f, 7.0f, 0.8f, 0.4f, c.light); vfx_dust(v, at, 30, 7.0f); break;
    case HAZARD_SPORES:     
        vfx_burst(v, up(at, 0.3f), 60, 6.0f, 0.8f, 0.12f, c.light);
        for (int i = 0; i < 16; ++i) vfx_smoke(v, up(at, 0.4f), (Vector3){ vfx_random(v, -3, 3), vfx_random(v, 0.5f, 3.5f), vfx_random(v, -3, 3) }, 1.6f, 0.6f, 2.4f, ColorAlpha(ColorLerp(c.deep, c.light, 0.4f), 0.55f));
        vfx_light(v, up(at, 1.0f), c.light, 1.6f, 7.0f, 0.5f);
        break;
    case HAZARD_CORD:       vfx_chunks(v, up(at, 1.0f), 10, 2.5f, BLOOD); break;
    case HAZARD_STORM_MARK: sky_bolt(v, at, 3.0f, c.light); break;
    case HAZARD_HEX_STONE:  impact(v, at, 0.7f, c.light, c.matter); vfx_bolt(v, up(at, 14.0f), up(at, 2.0f), 0.3f, 0.10f, c.light); break;
    case HAZARD_HEX_SEAL:   /* everything at once */
        for (int i = 0; i < 5; ++i) sky_bolt(v, out(at, (float)i * 1.2566f, i ? 1.9f : 0.0f), i ? 1.6f : 5.0f, HEX);
        pillar(v, at, 1.1f, 26.0f, 0.6f, HEX);
        vfx_flash(v, 1.0f);
        break;
    case HAZARD_GUST:
        for (int i = 0; i < 90; ++i) {
            const float a = vfx_random(v, 0, 2 * PI);
            vfx_smoke(v, up(out(at, a, 0.8f), vfx_random(v, 0.2f, 1.8f)), out((Vector3){ 0, 0.4f, 0 }, a, vfx_random(v, 12.0f, 26.0f)), 0.8f, 0.5f, 2.4f, ColorAlpha(FOAM, 0.55f));
        }
        for (int i = 0; i < 90; ++i) {      /* it takes the forest floor along */
            const float a = vfx_random(v, 0, 2 * PI), sp = vfx_random(v, 7.0f, 17.0f);
            if (i % 3) vfx_spark(v, up(out(at, a, 0.8f), vfx_random(v, 0.2f, 1.6f)), out((Vector3){ 0, vfx_random(v, 0.0f, 2.0f), 0 }, a, sp), 0.5f, 0.06f, c.light, 2.0f);
            else vfx_rubble(v, on_land(v, out(at, a, 1.0f)), out((Vector3){ 0, vfx_random(v, 2.0f, 6.0f), 0 }, a, 0.7f * sp), 1.2f, vfx_random(v, 0.05f, 0.14f), EARTH);
        }
        vfx_wave(v, at, 0.5f, 9.0f, 1.4f, 0.35f, c.light);
        vfx_wave(v, at, 0.5f, 6.5f, 0.5f, 0.25f, WHITE);
        vfx_light(v, up(at, 1.5f), c.light, 2.0f, 13.0f, 0.4f);
        break;
    case HAZARD_QUAKE:      vfx_dust(v, at, 24, 1.8f); vfx_chunks(v, at, 24, 7.0f, EARTH); vfx_light(v, up(at, 0.6f), c.light, 1.4f, 9.0f, 0.4f); break;
    case HAZARD_BOULDER:    impact(v, at, 2.0f, c.light, (Color){ 92, 88, 84, 255 }); break;
    case HAZARD_SNARE:
        for (int i = 0; i < 6; ++i) vfx_chunks(v, on_land(v, out(at, 1.047f * (float)i, 0.9f)), 5, 4.5f, i & 1 ? EARTH : c.matter);
        vfx_dust(v, at, 10, 1.3f);
        break;
    case HAZARD_ROOTS:
        for (int i = 0; i < 10; ++i) {
            const Vector3 q = on_land(v, Vector3Lerp(at, home, (float)i / 9.0f));
            vfx_chunks(v, q, 8, 6.0f, i & 1 ? EARTH : c.matter);
            vfx_dust(v, q, 4, 0.8f);
        }
        vfx_crack(v, at, atan2f(home.x - at.x, home.z - at.z), 0.05f, Vector3Distance(at, home), 0.0f, 4.0f, c.light);
        vfx_light(v, up(Vector3Lerp(at, home, 0.4f), 0.6f), c.light, 1.2f, 7.0f, 0.4f);
        break;
    default: break;
    }
}

static void boss_event(Vfx *v, BossMove move, BossEvent what, Vector3 at, Vector3 other)
{
    const MobKind boss = boss_move_def(move)->boss;
    const BossColors c = boss_colors(boss);
    const BossBody *b = vfx_body(v, boss, at);
    const float tall = fx_to_float(mob_def(boss)->height);
    const Vector3 heart = up(at, tall * 0.5f);
    switch (what) {
    case BOSS_EVENT_STEP:
        for (int end = 0; end < 2; ++end) {
            const Vector3 p = end ? other : at;
            if (move == CRONE_STORM_RIDE) { sky_bolt(v, p, 2.8f, c.light); continue; }
            for (int i = 0; i < 60; ++i) vfx_smoke(v, up(p, vfx_random(v, 0.0f, tall)), (Vector3){ vfx_random(v, -2.5f, 2.5f), vfx_random(v, 0.2f, 1.5f), vfx_random(v, -2.5f, 2.5f) }, 1.0f, 0.5f, 1.7f, ColorAlpha(NIGHT, 0.8f));
            for (int i = 0; i < 30; ++i) vfx_spark(v, up(p, vfx_random(v, 0.2f, tall)), (Vector3){ vfx_random(v, -4, 4), vfx_random(v, 0, 5), vfx_random(v, -4, 4) }, 0.5f, 0.05f, c.light, 6.0f);
            vfx_crack(v, p, 0.0f, PI, 1.6f, 1.4f, 4.0f, c.light);
        }
        break;
    case BOSS_EVENT_DRAIN: {      /* the marrow of the fallen, out of them and between his teeth */
        const Vector3 mouth = b ? b->mouth : up(at, tall * 0.8f), from = up(other, 1.0f);
        for (int i = 0; i < 70; ++i) {
            const Vector3 q = Vector3Add(from, (Vector3){ vfx_random(v, -0.5f, 0.5f), vfx_random(v, -0.7f, 0.7f), vfx_random(v, -0.5f, 0.5f) });
            const float life = vfx_random(v, 0.35f, 0.9f);
            const Vector3 vel = Vector3Scale(Vector3Subtract(mouth, q), 1.35f / life);
            if (i % 3) vfx_glow(v, q, vel, life, 0.17f, c.light, 0.0f);
            else vfx_spark(v, q, vel, life, 0.09f, BONE, 0.0f);
        }
        vfx_beam(v, from, mouth, 0.55f, 0.10f, c.light);
        vfx_souls(v, other, 20, c.light);
        vfx_light(v, from, c.light, 1.6f, 7.0f, 0.5f);
        break;
    }
    case BOSS_EVENT_BROKEN:
        vfx_chunks(v, heart, 110, 9.0f, c.matter);
        vfx_burst(v, heart, 50, 8.0f, 0.6f, 0.15f, c.light);
        vfx_wave(v, at, 0.5f, 5.5f, 0.6f, 0.4f, SAFE);
        vfx_light(v, heart, SAFE, 2.5f, 11.0f, 0.4f);
        break;
    case BOSS_EVENT_BURST:
        impact(v, at, 3.2f, HURTS, c.matter);
        for (int i = 0; i < 110; ++i) {      /* every slab of bark is a splinter now */
            const float a = vfx_random(v, 0, 2 * PI);
            vfx_rubble(v, out(up(at, vfx_random(v, 0.6f, 3.4f)), a, 1.5f), out((Vector3){ 0, vfx_random(v, 1.0f, 6.0f), 0 }, a, vfx_random(v, 7.0f, 16.0f)), 1.8f, vfx_random(v, 0.10f, 0.32f), c.matter);
        }
        for (int i = 0; i < 160; ++i)        /* the sap that held them is still burning */
            vfx_spark(v, up(at, vfx_random(v, 0.5f, 3.2f)), out((Vector3){ 0, vfx_random(v, 1.0f, 9.0f), 0 }, vfx_random(v, 0, 2 * PI), vfx_random(v, 6.0f, 15.0f)), vfx_random(v, 0.6f, 1.3f), 0.11f, c.light, 9.0f);
        vfx_crack(v, at, 0.0f, PI, 9.0f, 3.0f, 6.0f, c.light);
        pillar(v, at, 0.8f, 12.0f, 0.6f, c.light);
        vfx_wave(v, at, 0.5f, 9.0f, 1.2f, 0.45f, HURTS);
        vfx_light(v, heart, c.light, 3.5f, 20.0f, 1.1f);
        vfx_flash(v, 0.4f);
        break;
    case BOSS_EVENT_CRASH:
        impact(v, at, 2.4f, c.light, EARTH);
        vfx_chunks(v, up(at, 1.5f), 50, 9.0f, EARTH);
        break;
    default: break;
    }
}

/* The blow itself. pos2 carries the reach, the phase and the aim. */
static void landed(Vfx *v, MobKind boss, BossMove move, Vector3 at, float reach, u32 phase, float yaw)
{
    const BossColors c = boss_colors(boss);
    const BossBody *b = vfx_body(v, boss, at);
    const float side = b ? swing_side(b, yaw) : 1.0f;
    const Vector3 front = on_land(v, out(at, yaw, 0.7f * reach));
    switch (move) {
    case BOSS_MOVE_PHASE:
        impact(v, at, 3.0f, c.light, c.matter);
        pillar(v, at, 0.9f, 28.0f, 0.9f, c.light);
        vfx_wave(v, at, 0.5f, reach, 1.0f, 0.55f, c.light);
        vfx_wave(v, at, 0.3f, reach * 0.7f, 0.5f, 0.4f, WHITE);
        vfx_souls(v, at, 50, c.light);
        vfx_light(v, up(at, 3.0f), c.light, 3.5f, 22.0f, 0.9f);
        vfx_flash(v, 0.6f);
        break;
    case LORD_REAP:            /* a scythe of grave-fire, and what it cut loose */
        vfx_slash(v, up(at, 1.35f), yaw, 0.55f * PI, reach, side, 0.35f, 0.38f, c.light);
        vfx_slash(v, up(at, 0.75f), yaw, 0.50f * PI, reach * 0.92f, side, 0.15f, 0.50f, c.light);
        for (int i = 0; i < 70; ++i) {
            const float a = yaw + vfx_random(v, -1.5f, 1.5f);
            const Vector3 q = on_land(v, out(at, a, reach * vfx_random(v, 0.55f, 1.0f)));
            if (i & 1) vfx_glow(v, up(q, vfx_random(v, 0.0f, 1.4f)), out((Vector3){ 0, vfx_random(v, 0.5f, 2.5f), 0 }, a + 1.4f * side, 4.0f), 0.7f, 0.14f, c.light, -0.5f);
            else vfx_rubble(v, q, out((Vector3){ 0, vfx_random(v, 2.0f, 5.0f), 0 }, a + 1.4f * side, 4.0f), 1.2f, vfx_random(v, 0.05f, 0.13f), EARTH);
        }
        vfx_light(v, up(front, 1.2f), c.light, 2.2f, reach + 4.0f, 0.4f);
        break;
    case KING_SWORDPLAY: {     /* clean and bright; at the end it burns */
        const Color blade = phase >= 2 ? EMBER : c.light;
        vfx_slash(v, up(at, 1.45f), yaw, 1.30f, reach, side, -0.55f, 0.32f, blade);
        vfx_slash(v, up(at, 1.38f), yaw, 1.25f, reach * 0.97f, side, -0.55f, 0.18f, WHITE);
        for (int i = 0; i < 60; ++i) {
            const float a = yaw + vfx_random(v, -1.2f, 1.2f);
            vfx_spark(v, up(out(at, a, reach * vfx_random(v, 0.6f, 1.0f)), vfx_random(v, 0.3f, 1.8f)), out((Vector3){ 0, vfx_random(v, 0.0f, 4.0f), 0 }, a + 1.2f * side, vfx_random(v, 4.0f, 11.0f)), 0.45f, 0.07f, blade, 9.0f);
        }
        vfx_crack(v, out(at, yaw, 0.35f * reach), yaw, 0.7f, 0.8f * reach, 0.0f, 3.5f, blade);
        vfx_light(v, up(front, 1.2f), blade, 2.2f, reach + 4.0f, 0.35f);
        break;
    }
    case MOTHER_RAKE:          /* five claws, five cuts */
        for (int i = 0; i < 4; ++i) vfx_slash(v, up(at, 0.8f + 0.34f * (float)i), yaw, 1.25f, reach * (1.0f - 0.05f * (float)i), side, 0.6f, 0.30f + 0.04f * (float)i, i & 1 ? (Color){ 200, 40, 36, 255 } : c.light);
        for (int i = 0; i < 80; ++i) {
            const float a = yaw + vfx_random(v, -1.1f, 1.1f);
            vfx_glow(v, up(out(at, a, reach * vfx_random(v, 0.5f, 1.0f)), vfx_random(v, 0.5f, 1.9f)), out((Vector3){ 0, vfx_random(v, 0.5f, 3.0f), 0 }, a + 1.3f * side, 5.0f), 0.8f, 0.14f, i % 3 ? c.light : BLOOD, 9.0f);
        }
        vfx_light(v, up(front, 1.2f), c.light, 1.8f, reach + 4.0f, 0.35f);
        break;
    case WYRM_JAWS:            /* two rows of teeth meet, and the ground between them is gone */
        for (int s = -1; s <= 1; s += 2) vfx_slash(v, up(at, 1.1f), yaw, 0.93f, reach, (float)s, 0.0f, 0.30f, c.light);
        impact(v, front, 1.3f, c.light, WATER);
        splash(v, front, 1.3f);
        if (b) for (int i = 0; i < 50; ++i) vfx_spark(v, b->mouth, Vector3Add(Vector3Scale(b->gaze, vfx_random(v, 2.0f, 9.0f)), (Vector3){ vfx_random(v, -4, 4), vfx_random(v, -1, 5), vfx_random(v, -4, 4) }), 0.6f, 0.08f, FOAM, 11.0f);
        break;
    case KING_UNSEEN_STEP: {   /* one line of light through whoever stood there */
        const Vector3 end = on_land(v, out(at, yaw, reach));
        vfx_beam(v, up(at, 1.4f), up(end, 1.2f), 0.35f, 0.16f, c.light);
        vfx_slash(v, up(at, 1.5f), yaw, 0.75f, reach, side, -0.9f, 0.30f, WHITE);
        vfx_crack(v, at, yaw, 0.05f, reach, 0.0f, 4.0f, c.light);
        for (int i = 0; i < 60; ++i) vfx_spark(v, up(Vector3Lerp(at, end, vfx_random(v, 0, 1)), vfx_random(v, 0.3f, 1.6f)), out((Vector3){ vfx_random(v, -2, 2), vfx_random(v, 0, 5), vfx_random(v, -2, 2) }, yaw, 7.0f), 0.5f, 0.06f, c.light, 9.0f);
        vfx_light(v, up(front, 1.2f), c.light, 2.4f, reach + 4.0f, 0.35f);
        break;
    }
    case MOTHER_BILE_SPEW:     /* the stream itself runs on while she holds the pose: boss_fx_after */
        if (b) { vfx_burst(v, b->mouth, 40, 5.0f, 0.6f, 0.2f, c.light); vfx_light(v, b->mouth, c.light, 2.4f, 10.0f, 0.5f); }
        break;
    case WYRM_DROWNING_JET:    /* the first gulp of it, as the jaws come open */
        if (b) {
            vfx_burst(v, b->mouth, 60, 9.0f, 0.4f, 0.18f, FOAM);
            vfx_light(v, b->mouth, c.light, 3.0f, 14.0f, 0.4f);
        }
        splash(v, out(at, yaw, 0.45f * reach), 1.6f);
        break;
    case CRONE_LASH: {
        const Vector3 end = up(on_land(v, out(at, yaw, reach)), 0.3f), from = b ? b->chest : up(at, 2.4f);
        vfx_bolt(v, from, end, 0.34f, 0.12f, c.light);
        vfx_bolt(v, from, end, 0.24f, 0.05f, WHITE);
        vfx_bolt(v, from, on_land(v, out(at, yaw, 0.55f * reach)), 0.28f, 0.07f, c.light);
        for (int i = 1; i <= 8; ++i) {      /* wherever the whip touches, it jumps on */
            const Vector3 q = on_land(v, out(at, yaw, reach * (float)i / 8.0f));
            for (int n = 0; n < 9; ++n) vfx_spark(v, up(q, 0.2f), (Vector3){ vfx_random(v, -5, 5), vfx_random(v, 1, 7), vfx_random(v, -5, 5) }, 0.4f, 0.07f, n & 1 ? c.light : WHITE, 11.0f);
            vfx_chunks(v, q, 4, 5.0f, EARTH);
            if (i % 2) vfx_smoke(v, q, (Vector3){ 0, 1.4f, 0 }, 1.6f, 0.4f, 1.5f, ColorAlpha(NIGHT, 0.6f));
        }
        vfx_crack(v, at, yaw, 0.05f, reach, 0.0f, 4.0f, c.light);
        vfx_crack(v, end, 0.0f, PI, 1.6f, 1.3f, 4.5f, c.light);
        vfx_light(v, from, c.light, 2.5f, 12.0f, 0.35f);
        vfx_light(v, up(front, 1.0f), c.light, 2.5f, 12.0f, 0.35f);
        vfx_flash(v, 0.45f);
        break;
    }
    case TROLL_CLUB:           /* the club goes in, and the ground splits away from it */
        impact(v, out(at, yaw, 0.55f * reach), 2.0f, c.light, EARTH);
        vfx_crack(v, out(at, yaw, 0.5f * reach), yaw, 0.35f, 0.8f * reach, 0.0f, 5.5f, c.light);
        for (int i = 2; i <= 6; ++i) {
            const Vector3 q = on_land(v, out(at, yaw, reach * (float)i / 6.0f));
            for (int n = 0; n < 9; ++n) vfx_rubble(v, q, out((Vector3){ vfx_random(v, -2, 2), vfx_random(v, 3.0f, 9.0f), vfx_random(v, -2, 2) }, yaw, 2.0f), 2.0f, vfx_random(v, 0.10f, 0.34f), ColorBrightness(EARTH, vfx_random(v, -0.35f, 0.1f)));
            vfx_dust(v, q, 6, 0.9f);
        }
        break;
    case TROLL_EARTHBREAKER:
        impact(v, at, 3.0f, c.light, EARTH);
        vfx_wave(v, at, 0.4f, reach, 0.9f, 0.35f, c.light);
        break;
    case MOTHER_FLIES: case MOTHER_SPORE_RAIN:      /* they come out of her throat */
        if (b) for (int i = 0; i < 110; ++i) {
            const Vector3 vel = Vector3Add(Vector3Scale(b->gaze, vfx_random(v, 2.0f, 8.0f)), (Vector3){ vfx_random(v, -4, 4), vfx_random(v, 0, 5), vfx_random(v, -4, 4) });
            if (move == MOTHER_FLIES) vfx_rubble(v, b->mouth, vel, 0.8f, 0.05f, (Color){ 14, 16, 10, 255 });
            else vfx_smoke(v, b->mouth, vel, 1.1f, 0.3f, 1.3f, ColorAlpha(ColorLerp(c.deep, c.light, 0.45f), 0.35f));
        }
        if (b) vfx_light(v, b->mouth, c.light, 1.8f, 8.0f, 0.5f);
        break;
    default:                   /* called: it leaves the hands, and the answer is a hazard */
        vfx_wave(v, at, 0.4f, 3.4f, 0.35f, 0.4f, c.light);
        for (int i = 0; i < 2 && b; ++i) {
            vfx_burst(v, b->hand[i], 26, 6.0f, 0.5f, 0.13f, c.light);
            vfx_light(v, b->hand[i], c.light, 1.8f, 8.0f, 0.4f);
        }
        break;
    }
}

void boss_fx_event(Vfx *v, const SimState *s, const SimEvent *ev)
{
    const Vector3 at = to_v3(ev->pos), other = to_v3(ev->pos2);
    (void)s;
    if (ev->type == SIM_EVENT_HAZARD)    hazard_event(v, (HazardKind)ev->amount, (HazardEvent)ev->flags, at, other);
    else if (ev->type == SIM_EVENT_BOSS) boss_event(v, (BossMove)ev->amount, (BossEvent)ev->flags, at, other);
    else landed(v, (MobKind)ev->amount, (BossMove)ev->flags, at, other.x, (u32)ev->pos2.y, angle_to_radians((Angle)ev->pos2.z));
}
