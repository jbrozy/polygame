#include "feel.h"
#include "../world/scar.h"
#include "spell_fx.h"
#include "../sim/mobs.h"
#include "../sim/party.h"
#include "../sim/spells.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <raymath.h>

/* How long the world holds on an impact, in real seconds. Short: the game
 * is fast, a hit-stop is felt, not seen. A burst of hits shares one stop,
 * and a stop right after another is cut short so bolt spam never stutters. */
#define STOP_MELEE      0.035f
#define STOP_DASH_SLASH 0.050f
#define STOP_FINISHER   0.075f
#define STOP_CRIT       0.045f
#define STOP_KILL       0.055f
#define STOP_BOSS_KILL  0.180f
#define STOP_MAX        0.090f   /* anything but a boss kill */
#define STOP_COOLDOWN   0.10f    /* after a stop, the next one is shortened ... */
#define STOP_COOL_SCALE 0.35f    /* ... to this much */

#define HIT_MEMORY      0.6f     /* seconds a creature shows its last hit */
#define TRAUMA_DECAY    1.6f     /* per second */
#define TRAUMA_PER_TICK 0.40f    /* a five-mob finisher is not five times the shake */

typedef struct HitRec {
    u32     id;
    float   at;
    Vector3 dir;
    float   power;
    Color   color;
    bool    crit;
} HitRec;

/* A damped spring around zero: kicks set its velocity, it settles back with
 * a little overshoot, which reads as weight. */
typedef struct Spring { float x, v; } Spring;

struct Feel {
    HitRec hits[SIM_MAX_ENTITIES];
    u64    run_seed;
    u32    last_event_count, last_tick;
    float  now;
    float  intensity;

    float  trauma;
    float  freeze_left, freeze_cool;
    float  slow_left, slow_total;
    Spring fov, push, roll;
    float  edge;
    Color  edge_color;

    /* the ticks of the latest melee casts, to tell a slam hit from a bolt hit */
    u32    slam_tick, finisher_tick, dash_tick;
    u32    siphon_tick;   /* Soul Siphon pulses: many small hits, no stops */
    u32    trauma_tick;
    float  trauma_this_tick;
};

static const Color CRIT_GOLD = { 255, 190, 80, 255 };
static const Color KILL_PALE = { 220, 255, 223, 255 };
static const Color HURT_RED  = { 200, 30, 20, 255 };
static const Color FROST_EDGE = { 150, 215, 255, 255 };
static const Color FIRE_EDGE  = { 255, 120, 40, 255 };
static const Color VOID_EDGE  = { 140, 80, 230, 255 };

Feel *feel_create(void)
{
    Feel *f = calloc(1, sizeof *f);
    if (f) f->intensity = 1.0f;
    return f;
}

void feel_destroy(Feel *f) { free(f); }

void feel_set_intensity(Feel *f, float shake) { if (f) f->intensity = Clamp(shake, 0.0f, 1.0f); }

/* ---------------------------------------------------------------- kicks */

static void freeze(Feel *f, float seconds, float cap)
{
    if (seconds <= 0.0f) return;
    if (f->freeze_cool > 0.0f) seconds *= STOP_COOL_SCALE;
    seconds = fminf(seconds, cap);
    if (seconds > f->freeze_left) f->freeze_left = seconds;
}

static void shake(Feel *f, u32 tick, float amount)
{
    if (tick != f->trauma_tick) { f->trauma_tick = tick; f->trauma_this_tick = 0.0f; }
    amount = fminf(amount, TRAUMA_PER_TICK - f->trauma_this_tick);
    if (amount <= 0.0f) return;
    f->trauma_this_tick += amount;
    f->trauma = fminf(1.0f, f->trauma + amount);
}

static void edge(Feel *f, float strength, Color c)
{
    if (strength >= f->edge) f->edge_color = c;
    f->edge = fmaxf(f->edge, strength);
}

/* 1 next to the mage, 0 at 18 m. */
static float near(const SimState *s, Vec3fx at)
{
    const Entity *p = sim_player(s);
    float dx = fx_to_float(at.x - p->pos.x), dz = fx_to_float(at.z - p->pos.z);
    return Clamp(1.0f - sqrtf(dx * dx + dz * dz) / 18.0f, 0.0f, 1.0f);
}

/* The creature a damage event was about: the closest living target to it. */
static const Entity *target_at(const SimState *s, Vec3fx at)
{
    const Entity *best = NULL;
    fx best_d = FX_RATIO(6, 10);
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind != ENTITY_MOB && e->kind != ENTITY_TRAINING_DUMMY) continue;
        fx d = fx_abs(e->pos.x - at.x) + fx_abs(e->pos.z - at.z);
        if (d < best_d) { best_d = d; best = e; }
    }
    return best;
}

static void on_damage(Feel *f, const SimState *s, const SimEvent *ev)
{
    bool mine = sim_event_mine(s, ev);
    if (!mine && (ev->flags & SIM_EVENT_FLAG_PLAYER)) return;   /* a companion was hurt, not us */
    bool crit = (ev->flags & SIM_EVENT_FLAG_CRIT) != 0;
    if (ev->flags & SIM_EVENT_FLAG_PLAYER) {
        const Entity *p = sim_player(s);
        float frac = p->max_health > 0 ? (float)ev->amount / (float)p->max_health : 0.1f;
        shake(f, ev->tick, 0.22f + Clamp(frac * 1.5f, 0.0f, 0.35f));
        f->roll.v += ((ev->tick & 1u) ? 1.0f : -1.0f) * (0.20f + frac);
        if (frac >= 0.15f) freeze(f, 0.04f, STOP_MAX);
        edge(f, 0.30f + Clamp(frac * 2.0f, 0.0f, 0.4f), HURT_RED);
        return;
    }

    if (ev->tick == f->siphon_tick && !crit) {   /* a beam pulse: just a flicker on the body */
        const Entity *t = target_at(s, ev->pos);
        if (t) {
            const Entity *p = sim_player(s);
            Vector3 dir = { fx_to_float(t->pos.x - p->pos.x), 0.0f, fx_to_float(t->pos.z - p->pos.z) };
            float len = Vector3Length(dir);
            dir = len > 0.001f ? Vector3Scale(dir, 1.0f / len) : (Vector3){ 0.0f, 0.0f, 1.0f };
            HitRec *h = &f->hits[t->id % SIM_MAX_ENTITIES];
            if (h->id != t->id || f->now - h->at > 0.05f || 0.3f >= h->power)
                *h = (HitRec){ t->id, f->now, dir, 0.3f, damage_type_color(sim_event_damage_type(ev->flags)), false };
        }
        return;
    }

    bool melee = ev->tick == f->slam_tick;
    bool finisher = ev->tick == f->finisher_tick;
    bool dash = ev->tick == f->dash_tick;
    float power = 0.45f;
    if (crit) power += 0.45f;
    if (ev->flags & SIM_EVENT_FLAG_WEAK) power += 0.15f;
    if (ev->flags & SIM_EVENT_FLAG_RESISTED) power -= 0.20f;
    if (melee) power += 0.20f;
    if (dash) power += 0.25f;
    if (finisher) power += 0.40f;

    const Entity *t = target_at(s, ev->pos);
    if (t) {
        if (t->max_health > 0) power += Clamp((float)ev->amount / (float)t->max_health * 1.2f, 0.0f, 0.4f);
        const Entity *p = sim_player(s);
        Vector3 dir = { fx_to_float(t->pos.x - p->pos.x), 0.0f, fx_to_float(t->pos.z - p->pos.z) };
        float len = Vector3Length(dir);
        dir = len > 0.001f ? Vector3Scale(dir, 1.0f / len) : (Vector3){ 0.0f, 0.0f, 1.0f };
        HitRec *h = &f->hits[t->id % SIM_MAX_ENTITIES];
        /* two hits in one moment: the stronger one is shown */
        if (h->id != t->id || f->now - h->at > 0.05f || power >= h->power)
            *h = (HitRec){ t->id, f->now, dir, power, damage_type_color(sim_event_damage_type(ev->flags)), crit };
    }

    if (!mine) return;   /* the creature flinches, but only our own hits jolt the view */

    float stop = 0.0f;
    if (melee)    stop = STOP_MELEE;
    if (dash)     stop = STOP_DASH_SLASH;
    if (finisher) stop = STOP_FINISHER;
    if (crit)     stop = fmaxf(stop, STOP_CRIT);
    freeze(f, stop, STOP_MAX);

    float k = near(s, ev->pos);
    shake(f, ev->tick, k * ((melee ? 0.10f : 0.03f) + (crit ? 0.12f : 0.0f) + (finisher ? 0.22f : 0.0f)));
    if (crit) {
        f->fov.v -= 24.0f;
        edge(f, 0.28f, CRIT_GOLD);
    }
}

/* A forged spell pushes back by its shape, harder the stronger it is. */
static void on_forged_cast(Feel *f, const SimEvent *ev, const SpellLook *look)
{
    const float force = 1.0f + 1.3f * fmaxf(look->power, 0.0f) + 0.15f * (float)look->tier;
    switch (look->shape) {
    case SPELL_SHAPE_PROJECTILE:
        f->push.v -= 1.3f * force;
        f->fov.v -= 10.0f * force;
        break;
    case SPELL_SHAPE_CONE:
        f->slam_tick = ev->tick;
        f->push.v += 1.8f * force;
        f->fov.v += 14.0f * force;
        break;
    default:
        f->fov.v -= 8.0f * force;
        break;
    }
    if (force > 1.4f) shake(f, ev->tick, 0.05f * force);
}

static void on_cast(Feel *f, const SimState *s, const SimEvent *ev)
{
    if (spell_id_is_generated((SpellId)ev->amount)) {
        const SpellLook look = spell_look_cast(s, ev->seat, (SpellId)ev->amount);
        on_forged_cast(f, ev, &look);
        return;
    }
    switch ((SpellId)ev->amount) {
    case SPELL_GRAVE_BOLT:
        f->push.v -= 1.3f;   /* recoil */
        f->fov.v -= 10.0f;
        break;
    case SPELL_HEX_SLAM:
        f->slam_tick = ev->tick;
        f->push.v += 1.8f;   /* lunge into it */
        f->fov.v += 14.0f;
        if (ev->flags & SIM_EVENT_FLAG_FINISHER) {
            f->finisher_tick = ev->tick;
            f->fov.v -= 60.0f;
            shake(f, ev->tick, 0.16f);
        }
        if (ev->flags & SIM_EVENT_FLAG_DASH_SLASH) {
            f->dash_tick = ev->tick;
            f->fov.v += 20.0f;
            shake(f, ev->tick, 0.10f);
        }
        break;
    case SPELL_LIGHTNING_STRIKE:
        f->fov.v -= 6.0f;
        break;
    case SPELL_UMBRAL_RIFT:          /* a lurch through space: the view stretches, then snaps back */
        f->slam_tick = ev->tick;
        f->fov.v += 55.0f;
        f->push.v += 3.5f;
        shake(f, ev->tick, 0.12f);
        edge(f, 0.30f, VOID_EDGE);
        break;
    case SPELL_RIME_NOVA:            /* the air cracks outwards */
        f->slam_tick = ev->tick;
        f->fov.v -= 34.0f;
        shake(f, ev->tick, 0.20f);
        edge(f, 0.26f, FROST_EDGE);
        break;
    case SPELL_HOLLOW_MAW:
        f->fov.v -= 14.0f;
        f->push.v -= 0.8f;
        break;
    case SPELL_SOUL_SIPHON:
        f->siphon_tick = ev->tick;
        f->push.v -= 0.25f;
        break;
    case SPELL_EMBER_MANTLE:         /* a whoomph of heat */
        f->fov.v -= 28.0f;
        shake(f, ev->tick, 0.12f);
        edge(f, 0.32f, FIRE_EDGE);
        break;
    case SPELL_STORM_TOTEM:
        f->fov.v -= 10.0f;
        f->push.v += 0.8f;
        break;
    default:
        f->fov.v -= 8.0f;
        break;
    }
}

/* 1 at a scar's heart, 0 out of its reach. */
static float scar_near(const SimState *s, Vec3fx heart)
{
    float away = fx_to_float(v3fx_length_xz(v3fx_sub(sim_player(s)->pos, heart)));
    return 1.0f - fminf(away / (1.4f * fx_to_float(SCAR_RADIUS)), 1.0f);
}

static void on_event(Feel *f, const SimState *s, const SimEvent *ev)
{
    if (!sim_event_mine(s, ev) && (ev->type == SIM_EVENT_PLAYER_DEATH || ev->type == SIM_EVENT_MANTLE)) return;
    switch ((SimEventType)ev->type) {
    case SIM_EVENT_DAMAGE: if (ev->amount > 0) on_damage(f, s, ev); break;
    case SIM_EVENT_MOB_DEATH: {
        MobKind kind = (MobKind)ev->amount;
        bool boss = kind > MOB_NONE && kind < MOB_KIND_COUNT && mob_def(kind)->boss;
        if (boss) {
            freeze(f, STOP_BOSS_KILL, STOP_BOSS_KILL);
            f->slow_left = f->slow_total = 1.1f;
            shake(f, ev->tick, 0.9f);
            f->fov.v -= 70.0f;
            edge(f, 0.7f, CRIT_GOLD);
        } else {
            freeze(f, STOP_KILL, STOP_MAX);
            shake(f, ev->tick, 0.20f * fmaxf(near(s, ev->pos), 0.4f));
            f->fov.v -= 18.0f;
            edge(f, 0.16f, KILL_PALE);
        }
        break;
    }
    case SIM_EVENT_KNOCKDOWN:
        freeze(f, STOP_KILL, STOP_MAX);
        shake(f, ev->tick, 0.15f);
        break;
    case SIM_EVENT_STRIKE:
        shake(f, ev->tick, 0.30f * fmaxf(near(s, ev->pos), 0.3f));
        f->fov.v -= 14.0f;
        break;
    case SIM_EVENT_CORPSE_EXPLOSION: shake(f, ev->tick, 0.30f * near(s, ev->pos)); f->fov.v -= 12.0f; break;
    case SIM_EVENT_DETONATE:         shake(f, ev->tick, 0.14f * near(s, ev->pos)); break;
    case SIM_EVENT_MOB_ATTACK: {
        MobKind kind = (MobKind)ev->amount;
        float k = near(s, ev->pos);
        if (ev->flags != 0) {      /* a blow, or only a call; the troll's two are the heaviest there are */
            const BossMove move = (BossMove)ev->flags;
            const bool heavy = move == TROLL_CLUB || move == TROLL_EARTHBREAKER || move == BOSS_MOVE_PHASE;
            shake(f, ev->tick, (heavy ? 0.60f : boss_move_def(move)->reach > FX_INT(2) ? 0.36f : 0.10f) * k);
            if (heavy) f->fov.v -= 16.0f * k;
        }
        else if (kind == MOB_TROLL) shake(f, ev->tick, 0.28f * k);
        break;
    }
    case SIM_EVENT_BOSS:
        if (ev->flags == BOSS_EVENT_BURST || ev->flags == BOSS_EVENT_CRASH) shake(f, ev->tick, 0.65f * near(s, ev->pos));
        else if (ev->flags == BOSS_EVENT_BROKEN) { shake(f, ev->tick, 0.35f); freeze(f, STOP_KILL, STOP_MAX); f->fov.v -= 24.0f; }
        break;
    case SIM_EVENT_HAZARD: {
        static const u8 WEIGHT[HAZARD_KIND_COUNT] = {      /* percent of a full shake as it strikes */
            [HAZARD_BONE_SPIKE] = 10, [HAZARD_GRAVE] = 24, [HAZARD_TIDE] = 26, [HAZARD_COIL] = 18, [HAZARD_STORM_MARK] = 42, [HAZARD_HEX_SEAL] = 75,
            [HAZARD_GUST] = 36, [HAZARD_QUAKE] = 45, [HAZARD_BOULDER] = 50, [HAZARD_ROOTS] = 20, [HAZARD_SNARE] = 14,
        };
        const float k = near(s, ev->pos);
        if (ev->flags == HAZARD_EVENT_STRUCK)      shake(f, ev->tick, 0.01f * (float)WEIGHT[ev->amount] * k);
        else if (ev->flags == HAZARD_EVENT_PULSE)  shake(f, ev->tick, 0.34f * k);      /* the toll */
        else if (ev->flags == HAZARD_EVENT_ENDED && ev->amount != HAZARD_EGG && ev->amount != HAZARD_CORD) shake(f, ev->tick, 0.45f * k);
        break;
    }
    case SIM_EVENT_BOSS_PHASE: shake(f, ev->tick, 0.45f); break;
    case SIM_EVENT_MAW_COLLAPSE:
        shake(f, ev->tick, 0.34f * fmaxf(near(s, ev->pos), 0.25f));
        freeze(f, STOP_MELEE, STOP_MAX);
        f->fov.v -= 18.0f;
        break;
    case SIM_EVENT_ZONE_OPEN:
        if (ev->amount == SPELL_STORM_TOTEM) shake(f, ev->tick, 0.16f * near(s, ev->pos));
        break;
    case SIM_EVENT_TOTEM_ZAP:  shake(f, ev->tick, 0.05f * near(s, ev->pos)); break;
    case SIM_EVENT_MANTLE:     if (ev->amount == 1) shake(f, ev->tick, 0.03f); break;
    case SIM_EVENT_SPELL_LEARNED:
        edge(f, 0.5f, CRIT_GOLD);
        f->fov.v -= 30.0f;
        break;
    case SIM_EVENT_SCAR:       shake(f, ev->tick, 0.8f * fmaxf(scar_near(s, ev->pos), 0.15f)); f->fov.v -= 30.0f; break;
    case SIM_EVENT_SCAR_PULSE: shake(f, ev->tick, 0.10f * scar_near(s, ev->pos)); break;
    case SIM_EVENT_TREE_FELLED: shake(f, ev->tick, 0.12f * near(s, ev->pos)); break;
    case SIM_EVENT_PLAYER_DEATH: shake(f, ev->tick, 0.6f); f->slow_left = f->slow_total = 0.8f; break;
    default: break;
    }
}

void feel_read_events(Feel *f, const SimState *s)
{
    if (!f) return;
    bool restarted = s->seed != f->run_seed || s->tick < f->last_tick || s->event_count < f->last_event_count;
    if (restarted) {
        float intensity = f->intensity;
        memset(f, 0, sizeof *f);
        f->intensity = intensity;
        f->run_seed = s->seed;
        f->last_event_count = s->event_count;
    }
    if (s->tick != f->last_tick)      /* while water roars or a troll runs, the ground never quite rests */
        for (u32 i = 0; i < s->entity_count; ++i) {
            const Entity *e = &s->entities[i];
            if (e->kind == ENTITY_MOB && e->ai_state == AI_ACT && (e->boss_move == WYRM_DROWNING_JET || e->boss_move == TROLL_RAMPAGE))
                f->trauma = fmaxf(f->trauma, 0.34f * near(s, e->pos));
        }
    f->last_tick = s->tick;

    u32 first = f->last_event_count;
    if (s->event_count - first > SIM_MAX_EVENTS) first = s->event_count - SIM_MAX_EVENTS;
    /* casts first: a slam's hits come in the same tick, maybe before it */
    for (u32 i = first; i < s->event_count; ++i) {
        const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
        if (s->tick - ev->tick > 30) continue;
        if (ev->type == SIM_EVENT_CAST && sim_event_mine(s, ev)) on_cast(f, s, ev);
    }
    for (u32 i = first; i < s->event_count; ++i) {
        const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
        if (s->tick - ev->tick > 30) continue;   /* stale: a long pause or a fast-forward */
        if (ev->type != SIM_EVENT_CAST) on_event(f, s, ev);
    }
    f->last_event_count = s->event_count;
    /* the ground does not come to rest while the veins of a scar crawl through it */
    for (u32 i = 0; i < s->changes.count && !s->dungeon.active; ++i) {
        const WorldChange *c = &s->changes.item[i];
        float grown = fx_to_float(scar_growth(c, s->tick));
        if (c->kind == WORLD_CHANGE_SCAR && grown > 0.0f && grown < 1.0f)
            f->trauma = fmaxf(f->trauma, 0.34f * (1.0f - 0.6f * grown) * scar_near(s, v3fx(c->x, 0, c->z)));
    }
}

/* ---------------------------------------------------------------- update */

static void spring_step(Spring *s, float stiffness, float damping, float dt)
{
    /* a few fixed substeps keep it stable at any frame rate */
    int n = (int)ceilf(dt / 0.004f);
    if (n < 1) n = 1;
    if (n > 16) n = 16;
    float h = dt / (float)n;
    for (int i = 0; i < n; ++i) {
        s->v += (-stiffness * s->x - damping * s->v) * h;
        s->x += s->v * h;
    }
}

void feel_update(Feel *f, float dt)
{
    if (!f) return;
    dt = Clamp(dt, 0.0f, 0.1f);
    f->now += dt;
    if (f->freeze_left > 0.0f) {
        f->freeze_left -= dt;
        if (f->freeze_left <= 0.0f) { f->freeze_left = 0.0f; f->freeze_cool = STOP_COOLDOWN; }
    } else if (f->freeze_cool > 0.0f) {
        f->freeze_cool = fmaxf(0.0f, f->freeze_cool - dt);
    }
    if (f->slow_left > 0.0f && f->freeze_left <= 0.0f) f->slow_left = fmaxf(0.0f, f->slow_left - dt);
    f->trauma = fmaxf(0.0f, f->trauma - TRAUMA_DECAY * dt);
    f->edge = fmaxf(0.0f, f->edge - 3.5f * dt);
    spring_step(&f->fov, 190.0f, 15.0f, dt);
    spring_step(&f->push, 220.0f, 18.0f, dt);
    spring_step(&f->roll, 160.0f, 12.0f, dt);
}

float feel_time_scale(const Feel *f)
{
    if (!f) return 1.0f;
    if (f->freeze_left > 0.0f) return 0.0f;
    if (f->slow_left > 0.0f && f->slow_total > 0.0f) {
        float k = 1.0f - f->slow_left / f->slow_total;   /* 0 -> 1 */
        return Lerp(0.25f, 1.0f, k * k);
    }
    return 1.0f;
}

/* Smooth pseudo-noise in -1..1 from a few incommensurate sines. */
static float wobble(float t, float seed)
{
    return 0.5f * sinf(t * 37.0f + seed) + 0.3f * sinf(t * 61.0f + seed * 2.3f) + 0.2f * sinf(t * 97.0f + seed * 4.1f);
}

void feel_apply_camera(const Feel *f, Camera3D *cam)
{
    if (!f || f->intensity <= 0.0f) return;
    Vector3 view = Vector3Normalize(Vector3Subtract(cam->target, cam->position));
    Vector3 right = Vector3Normalize(Vector3CrossProduct(view, cam->up));
    Vector3 up = Vector3CrossProduct(right, view);

    float amount = f->trauma * f->trauma * f->intensity;
    float ox = amount * 0.20f * wobble(f->now, 0.0f);
    float oy = amount * 0.15f * wobble(f->now, 3.7f);
    float roll = amount * 0.030f * wobble(f->now, 7.1f) + f->roll.x * 0.05f * f->intensity;

    Vector3 offset = Vector3Add(Vector3Scale(right, ox), Vector3Scale(up, oy));
    offset = Vector3Add(offset, Vector3Scale(view, Clamp(f->push.x, -0.3f, 0.3f) * f->intensity));
    cam->position = Vector3Add(cam->position, offset);
    cam->target = Vector3Add(cam->target, Vector3Scale(offset, 0.8f));
    cam->up = Vector3RotateByAxisAngle(cam->up, view, roll);
    cam->fovy += Clamp(f->fov.x, -8.0f, 8.0f) * f->intensity;
}

void feel_draw_screen(const Feel *f)
{
    if (!f || f->edge <= 0.01f) return;
    int w = GetScreenWidth(), h = GetScreenHeight();
    Color c = ColorAlpha(f->edge_color, 0.45f * fminf(f->edge, 1.0f));
    Color none = ColorAlpha(c, 0.0f);
    int bw = w / 7, bh = h / 6;
    BeginBlendMode(BLEND_ADDITIVE);
    DrawRectangleGradientH(0, 0, bw, h, c, none);
    DrawRectangleGradientH(w - bw, 0, bw, h, none, c);
    DrawRectangleGradientV(0, 0, w, bh, c, none);
    DrawRectangleGradientV(0, h - bh, w, bh, none, c);
    EndBlendMode();
}

bool feel_hit_for(const Feel *f, u32 entity_id, FeelHit *out)
{
    if (!f) return false;
    const HitRec *h = &f->hits[entity_id % SIM_MAX_ENTITIES];
    if (h->id != entity_id || h->power <= 0.0f) return false;
    float age = f->now - h->at;
    if (age < 0.0f || age > HIT_MEMORY) return false;
    *out = (FeelHit){ age, h->dir, h->power, h->color, h->crit, f->freeze_left > 0.0f };
    return true;
}
