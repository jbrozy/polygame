/* hazards.c - how each hazard of hazards.h behaves. */
#include "hazards.h"
#include "sim_internal.h"
#include "tuning.h"

#define M(tenths) FX_RATIO(tenths, 10)      /* metres in tenths */
#define V(tenths) FX_RATIO(tenths, 600)     /* metres per second in tenths, per tick */
#define LOW   M(9)                          /* a jump clears it */
#define HIGH  M(30)                         /* it does not */

static const HazardDef HAZARDS[HAZARD_KIND_COUNT] = {
    /*                      arm life pulse  %   type             slow hold solid health radius  height speed */
    [HAZARD_NONE]        = {  0,   0,  0,   0, DAMAGE_PHYSICAL,   0,  0, 0,   0, M(10), HIGH,  0      },
    [HAZARD_BONE_SPIKE]  = { 34,  26,  0, 115, DAMAGE_PHYSICAL,   0,  0, 0,   0, M(11), M(20), 0      },
    [HAZARD_BONE_RIB]    = { 26, 200,  0,   0, DAMAGE_PHYSICAL,   0,  0, 1, 130, M(4),  M(26), 0      },
    [HAZARD_GRAVE]       = { 80,  20,  0,  60, DAMAGE_NECROTIC,  55,  0, 0,   0, M(13), LOW,   0      },
    [HAZARD_ORDER]       = { 66,   1, 48, 120, DAMAGE_NECROTIC,   0, 24, 0,   0, M(160), HIGH, 0      },
    [HAZARD_SPECTRE]     = { 50,  14,  0, 100, DAMAGE_NECROTIC,   0,  0, 0,   0, M(9),  HIGH,  0      },
    [HAZARD_BLADE]       = { 44,   0,  0,  70, DAMAGE_PHYSICAL,   0,  0, 0,   0, M(3),  HIGH,  V(170) },
    [HAZARD_CINDER]      = { 24, 300, 20,  22, DAMAGE_FIRE,       0,  0, 0,   0, M(14), LOW,   0      },
    [HAZARD_WHIRLPOOL]   = { 45, 210, 20,  28, DAMAGE_COLD,       0,  0, 0,   0, M(70), LOW,   V(30)  },
    [HAZARD_TIDE]        = { 10, 110,  0,  90, DAMAGE_COLD,       0,  0, 0,   0, M(8),  LOW,   V(90)  },
    [HAZARD_COIL]        = { 30,  84,  0, 120, DAMAGE_PHYSICAL,   0, 22, 0,   0, M(6),  HIGH,  0      },
    [HAZARD_EGG]         = { 24, 300,  0,   0, DAMAGE_NECROTIC,   0,  0, 1, 170, M(6),  M(13), 0      },
    [HAZARD_SPORES]      = { 50, 400, 30,  20, DAMAGE_NECROTIC,  25,  0, 0,   0, M(26), HIGH,  V(5)   },
    [HAZARD_BILE]        = { 14, 340, 30,  15, DAMAGE_NECROTIC,  40,  0, 0,   0, M(15), LOW,   0      },
    [HAZARD_CORD]        = { 40, 360, 30,  14, DAMAGE_NECROTIC,   0,  0, 0,   0, M(5),  HIGH,  0      },
    [HAZARD_FLIES]       = { 30, 420, 18,  14, DAMAGE_NECROTIC,   0,  0, 0,  90, M(9),  HIGH,  V(44)  },
    [HAZARD_STORM_MARK]  = { 100, 10,  0, 135, DAMAGE_LIGHTNING,  0,  0, 0,   0, M(26), HIGH,  0      },
    [HAZARD_HEX_STONE]   = { 55, 170, 16,  45, DAMAGE_LIGHTNING,  0,  0, 0, 150, M(5),  HIGH,  0      },
    [HAZARD_HEX_SEAL]    = { 185, 14,  0, 130, DAMAGE_LIGHTNING,  0,  0, 0,   0, M(34), HIGH,  0      },
    [HAZARD_WHIRLWIND]   = { 34, 460, 26,  40, DAMAGE_LIGHTNING,  0,  0, 0,   0, M(13), HIGH,  V(32)  },
    [HAZARD_GUST]        = {  0,  14,  0,  40, DAMAGE_PHYSICAL,   0,  0, 0,   0, M(80), HIGH,  V(260) },
    [HAZARD_QUAKE]       = {  4, 116,  0, 110, DAMAGE_PHYSICAL,   0,  0, 0,   0, M(5),  M(4),  V(80)  },
    [HAZARD_BOULDER]     = { 52,  96,  0, 125, DAMAGE_PHYSICAL,   0,  0, 0,   0, M(12), M(22), V(95)  },
    [HAZARD_SNARE]       = { 60,  50,  0, 100, DAMAGE_PHYSICAL,   0, 50, 0,   0, M(13), LOW,   0      },
    [HAZARD_ROOTS]       = { 46,  44,  0,  80, DAMAGE_PHYSICAL,   0, 54, 0,   0, M(7),  LOW,   0      },
};

#define BOULDER_CRASH_RADIUS  M(25)
#define WHIRLPOOL_CORE        M(16)     /* the pulses bite here */
#define WHIRLPOOL_BURST       M(34)
#define WHIRLPOOL_BURST_PCT   130
#define CORD_HEAL_PER_1000    4
#define COIL_SHUT_PCT         130
#define WHIRLWIND_THROW       FX_RATIO(95, 600)
#define ORDER_STILL           FX_RATIO(2, 600)     /* slower than this counts as kneeling */

const HazardDef *hazard_def(HazardKind kind)
{
    if ((u32)kind >= HAZARD_KIND_COUNT) kind = HAZARD_NONE;
    return &HAZARDS[kind];
}

fx hazard_ring_radius(const Entity *z)
{
    const HazardDef *d = hazard_def((HazardKind)z->spell);
    if (z->hazard_arm > 0) return z->spell == HAZARD_COIL ? HAZARD_COIL_START : HAZARD_QUAKE_START;
    const i32 age = (i32)d->life - (i32)z->life_ticks;
    if (z->spell == HAZARD_COIL)
        return HAZARD_COIL_START - (fx)((i64)(HAZARD_COIL_START - HAZARD_COIL_END) * age / d->life);
    return HAZARD_QUAKE_START + d->speed * age;
}

Entity *sim_spawn_hazard(SimState *sim, const Entity *boss, HazardKind kind, Vec3fx at, Angle yaw)
{
    const HazardDef *d = hazard_def(kind);
    at.y = sim_floor_at(sim, at);
    if (sim_wall_at(sim, at.x, at.z)) return NULL;     /* not inside a dungeon's rock */
    Entity *z = sim_spawn_entity(sim, ENTITY_HAZARD, at);
    if (!z) return NULL;
    z->spell       = (u16)kind;
    z->owner_id    = boss->id;
    z->target_id   = boss->target_id;
    z->team        = TEAM_MONSTER;
    z->home        = at;
    z->yaw         = yaw;
    z->radius      = d->radius;
    z->height      = d->height;
    z->damage      = PG_MAX((i32)((i64)boss->damage * d->percent / 100), 1);
    z->damage_type = d->damage_type;
    z->penetration = boss->penetration;
    z->max_health  = z->health = (i32)((i64)boss->damage * d->health_percent / 100);
    z->hit_flags   = HIT_SECONDARY;
    z->life_ticks  = d->life;
    hazard_delay(z, d->arm);
    return z;
}

void hazard_delay(Entity *z, u32 ticks)
{
    z->hazard_arm  = (u16)PG_MAX(ticks, 1u);
    z->timer_ticks = z->hazard_arm;
}

/* ------------------------------------------------------------ who it touches */

/* Moves a mage as the ground, the wind or the water would. */
static void shove(SimState *sim, Entity *mage, Vec3fx by)
{
    if (mage->kind != ENTITY_PLAYER || mage->health <= 0) return;
    const u32 before = sim->active_player;
    sim_select_player(sim, mage->seat);
    if (sim->player.dash_ticks_left == 0) {
        const Vec3fx vel = mage->vel;
        mage->vel = v3fx(by.x, 0, by.z);
        sim_move_and_collide(sim, mage);
        mage->vel = vel;
    }
    sim_select_player(sim, before);
}

static void slow(SimState *sim, const Entity *mage, u32 percent)
{
    if (mage->kind != ENTITY_PLAYER) return;
    PlayerState *ps = sim_seat_mut(sim, mage->seat);
    ps->slow_percent = (u8)PG_MAX(ps->slow_ticks > 0 ? ps->slow_percent : 0u, percent);
    ps->slow_ticks = 6;     /* renewed for as long as they stand in it */
}

static bool strike(SimState *sim, const Entity *z, Entity *t, i32 percent)
{
    const HazardDef *d = hazard_def((HazardKind)z->spell);
    const bool dodged = t->kind == ENTITY_PLAYER && sim_seat(sim, t->seat)->dash_ticks_left > 0;
    Hit hit = sim_entity_hit(z);
    hit.amount = PG_MAX((i32)((i64)hit.amount * percent / 100), 1);
    sim_apply_damage(sim, t, hit);
    if (!dodged && d->hold && t->kind == ENTITY_PLAYER)
        sim_seat_mut(sim, t->seat)->held_ticks = d->hold;
    return !dodged;
}

static bool in_height(const SimState *sim, const Entity *z, const Entity *t)
{
    if (fx_abs(t->pos.y - z->pos.y) > FX_INT(6)) return false;     /* another floor, or down a cliff */
    return t->pos.y - sim_floor_at(sim, t->pos) <= z->height;      /* jumped over it? */
}

/* Distance from p to the segment a-b on the ground. */
fx sim_segment_distance(Vec3fx p, Vec3fx a, Vec3fx b)
{
    const Vec3fx way = v3fx(b.x - a.x, 0, b.z - a.z);
    const fx length = v3fx_length_xz(way);
    if (length == 0) return sim_distance_xz(p, a);
    const Vec3fx dir = v3fx_normalize_xz(way);
    const fx along = PG_CLAMP(v3fx_dot(v3fx(p.x - a.x, 0, p.z - a.z), dir), 0, length);
    return sim_distance_xz(p, v3fx_add(a, v3fx_scale(dir, along)));
}

typedef enum Shape { SHAPE_DISC, SHAPE_LINE, SHAPE_RING } Shape;

static bool touches(const SimState *sim, const Entity *z, const Entity *t, Shape shape, fx size)
{
    if (t->kind == ENTITY_HAZARD || !sim_is_hostile(TEAM_MONSTER, t) || t->team == TEAM_NEUTRAL) return false;
    if (!in_height(sim, z, t)) return false;
    switch (shape) {
    case SHAPE_DISC: return sim_distance_xz(t->pos, z->pos) <= size + t->radius;
    case SHAPE_LINE: return sim_segment_distance(t->pos, z->pos, z->home) <= size + t->radius;
    case SHAPE_RING: return fx_abs(sim_distance_xz(t->pos, z->pos) - hazard_ring_radius(z)) <= size;
    }
    return false;
}

/* Hits everyone inside, now. */
static void strike_all(SimState *sim, const Entity *z, Shape shape, fx size, i32 percent)
{
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *t = &sim->entities[i];
        if (touches(sim, z, t, shape, size)) strike(sim, z, t, percent);
    }
}

/* Hits every mage inside once in the hazard's life, dodged or not. Minions
 * have no seat of their own: they are spared by whatever moves over them. */
static void strike_once(SimState *sim, Entity *z, Shape shape, fx size, i32 percent)
{
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        Entity *t = &sim->entities[seat];
        if ((z->bounces & (1u << seat)) || !touches(sim, z, t, shape, size)) continue;
        if (strike(sim, z, t, percent)) z->bounces |= (u16)(1u << seat);
    }
}

static void slow_all(SimState *sim, const Entity *z, u32 percent)
{
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        const Entity *t = &sim->entities[seat];
        if (touches(sim, z, t, SHAPE_DISC, z->radius)) slow(sim, t, percent);
    }
}

static bool pulse(Entity *z, const HazardDef *d)
{
    if (z->timer_ticks > 0 && --z->timer_ticks > 0) return false;
    z->timer_ticks = d->pulse;
    return true;
}

static void say(SimState *sim, const Entity *z, HazardEvent what)
{
    sim_push_event_flags(sim, SIM_EVENT_HAZARD, z->pos, z->spell, (u16)what);
    sim_last_event(sim)->pos2 = z->home;
}

static Entity *prey_of(SimState *sim, const Entity *z)
{
    Entity *t = sim_find_entity(sim, z->target_id);
    return t && sim_is_alive_target(t) ? t : NULL;
}

/* Across the ground towards `to`; false if something solid is in the way. */
static bool drift(SimState *sim, Entity *z, Vec3fx to, fx speed)
{
    Vec3fx d = v3fx_sub(to, z->pos);
    d.y = 0;
    const fx dist = v3fx_length_xz(d);
    if (dist == 0) return true;
    Vec3fx next = v3fx_add(z->pos, v3fx_scale(v3fx_normalize_xz(d), PG_MIN(speed, dist)));
    if (sim_wall_at(sim, next.x, next.z)) return false;
    next.y = sim_floor_at(sim, next);
    if (next.y - z->pos.y > FX_ONE) return false;      /* a cliff */
    z->pos = next;
    return true;
}

u32 sim_count_hazards(const SimState *sim, const Entity *boss, HazardKind kind)
{
    u32 n = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *z = &sim->entities[i];
        n += z->kind == ENTITY_HAZARD && z->spell == kind && z->owner_id == boss->id && !(z->flags & ENTITY_FLAG_REMOVE);
    }
    return n;
}

/* ------------------------------------------------------------ while it arms */

static void arm(SimState *sim, Entity *z, const Entity *boss)
{
    const Entity *prey;
    switch ((HazardKind)z->spell) {
    case HAZARD_GRAVE:
        slow_all(sim, z, hazard_def(HAZARD_GRAVE)->slow);
        break;
    case HAZARD_ORDER:
        z->pos = boss->pos;
        break;
    case HAZARD_BLADE:      /* the crown goes where he goes */
        z->pos = v3fx_add(boss->pos, v3fx_scale(sim_forward((Angle)(z->yaw + sim->tick * 220u)), M(17)));
        z->pos.y = boss->pos.y + boss->height;
        break;
    case HAZARD_STORM_MARK:
        prey = prey_of(sim, z);
        if (prey && z->timer_ticks > HAZARD_MARK_LOCK) { z->pos = prey->pos; z->pos.y = sim_floor_at(sim, prey->pos); }
        break;
    case HAZARD_HEX_SEAL:   /* no circle without all three stones */
        if (sim_count_hazards(sim, boss, HAZARD_HEX_STONE) >= 3u) break;
        say(sim, z, HAZARD_EVENT_BROKEN);
        z->flags |= ENTITY_FLAG_REMOVE;
        break;
    case HAZARD_CORD:
        prey = prey_of(sim, z);
        if (!prey) { z->flags |= ENTITY_FLAG_REMOVE; break; }
        z->pos = prey->pos;
        z->home = boss->pos;
        break;
    default:
        break;
    }
}

static void loose_blade(SimState *sim, Entity *z)
{
    const Entity *prey = prey_of(sim, z);
    z->flags |= ENTITY_FLAG_REMOVE;
    if (!prey) return;
    const Vec3fx to = v3fx_add(prey->pos, v3fx(0, prey->height / 2, 0));
    const Vec3fx dir = v3fx_normalize(v3fx_sub(to, z->pos));
    Entity *blade = sim_spawn_projectile(sim, z->pos, v3fx_scale(dir, hazard_def(HAZARD_BLADE)->speed), z->radius, 110u,
                                         sim_entity_hit(z), z->owner_id, SPELL_NONE);
    if (blade) blade->mob_kind = HAZARD_BLADE;     /* drawn as what it is */
}

static void hatch(SimState *sim, const Entity *z, MobKind kind, Corruption land)
{
    const u32 target = z->target_id;
    const Angle yaw = z->yaw;
    Entity *m = sim_spawn_mob(sim, kind, TEAM_MONSTER, z->pos);
    if (!m) return;
    sim_corrupt_mob(m, land);
    m->target_id = target;
    m->ai_state  = AI_CHASE;
    m->yaw       = yaw;
}

/* The warning is over. */
static void go_off(SimState *sim, Entity *z)
{
    say(sim, z, HAZARD_EVENT_STRUCK);
    switch ((HazardKind)z->spell) {
    case HAZARD_BONE_SPIKE:
    case HAZARD_SNARE:
    case HAZARD_STORM_MARK:
    case HAZARD_HEX_SEAL:
        strike_all(sim, z, SHAPE_DISC, z->radius, 100);
        break;
    case HAZARD_GRAVE:
        strike_all(sim, z, SHAPE_DISC, z->radius, 100);
        if (sim_boss_adds(sim, z->pos) < BOSS_ADDS_MAX) hatch(sim, z, MOB_GRAVE_GUARD, CORRUPTION_NONE);
        break;
    case HAZARD_SPECTRE:
    case HAZARD_ROOTS:
        strike_all(sim, z, SHAPE_LINE, z->radius, 100);
        break;
    case HAZARD_BOULDER:
        strike_all(sim, z, SHAPE_DISC, BOULDER_CRASH_RADIUS, 100);
        for (u32 seat = 0; seat < sim->player_count; ++seat)     /* one rock, one blow */
            if (touches(sim, z, &sim->entities[seat], SHAPE_DISC, BOULDER_CRASH_RADIUS))
                z->bounces |= (u16)(1u << seat);
        break;
    case HAZARD_BONE_RIB:
        z->flags |= ENTITY_FLAG_SOLID | ENTITY_FLAG_STATIC | ENTITY_FLAG_DAMAGEABLE;
        break;
    case HAZARD_EGG:
        z->flags |= ENTITY_FLAG_SOLID | ENTITY_FLAG_STATIC | ENTITY_FLAG_DAMAGEABLE;
        break;
    case HAZARD_FLIES:
    case HAZARD_HEX_STONE:
        z->flags |= ENTITY_FLAG_DAMAGEABLE;
        break;
    case HAZARD_BLADE:
        loose_blade(sim, z);
        break;
    default:
        break;
    }
}

/* -------------------------------------------------------- while it is loose */

static void pull_in(SimState *sim, const Entity *z, fx speed)
{
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        Entity *t = &sim->entities[seat];
        const fx dist = sim_distance_xz(t->pos, z->pos);
        if (!touches(sim, z, t, SHAPE_DISC, z->radius) || dist < M(4)) continue;
        /* stronger towards the middle */
        const fx pull = speed + fx_mul(speed / 2, FX_ONE - PG_MIN(fx_div(dist, z->radius), FX_ONE));
        shove(sim, t, v3fx_scale(v3fx_normalize_xz(v3fx_sub(z->pos, t->pos)), PG_MIN(pull, dist)));
    }
}

static void run_tide(SimState *sim, Entity *z, const HazardDef *d)
{
    const Vec3fx way = sim_forward(z->yaw), across = sim_forward((Angle)(z->yaw + ANGLE_QUARTER));
    z->pos = v3fx_add(z->pos, v3fx_scale(way, d->speed));
    z->pos.y = sim_floor_at(sim, z->pos);
    Entity crest = *z;     /* the wave as a line across its way */
    crest.pos  = v3fx_sub(z->pos, v3fx_scale(across, HAZARD_TIDE_HALF));
    crest.home = v3fx_add(z->pos, v3fx_scale(across, HAZARD_TIDE_HALF));
    crest.pos.y = z->pos.y;
    strike_once(sim, &crest, SHAPE_LINE, z->radius, 100);
    z->bounces = crest.bounces;
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        Entity *t = &sim->entities[seat];
        if (touches(sim, &crest, t, SHAPE_LINE, z->radius)) shove(sim, t, v3fx_scale(way, fx_mul(d->speed, FX_RATIO(7, 10))));
    }
}

static void run_coil(SimState *sim, Entity *z)
{
    strike_once(sim, z, SHAPE_RING, z->radius, 100);
    if (z->life_ticks > 1) return;
    say(sim, z, HAZARD_EVENT_ENDED);
    strike_all(sim, z, SHAPE_DISC, HAZARD_COIL_END, COIL_SHUT_PCT);
}

static void run_cord(SimState *sim, Entity *z, const HazardDef *d, Entity *boss)
{
    Entity *prey = prey_of(sim, z);
    if (!prey || sim_distance_xz(prey->pos, boss->pos) > HAZARD_CORD_LENGTH) {
        say(sim, z, HAZARD_EVENT_ENDED);
        z->flags |= ENTITY_FLAG_REMOVE;
        return;
    }
    z->pos  = prey->pos;
    z->home = boss->pos;
    if (!pulse(z, d)) return;
    if (strike(sim, z, prey, 100))
        boss->health = PG_MIN(boss->health + PG_MAX(boss->max_health * CORD_HEAL_PER_1000 / 1000, 1), boss->max_health);
}

static void run_order(SimState *sim, Entity *z, const HazardDef *d, const Entity *boss)
{
    z->pos = boss->pos;
    if (!pulse(z, d)) { z->life_ticks++; return; }     /* it lives by its tolls, one per life tick */
    say(sim, z, HAZARD_EVENT_PULSE);
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        Entity *t = &sim->entities[seat];
        if (!touches(sim, z, t, SHAPE_DISC, z->radius) || !sim_can_see(sim, z->pos, t->pos)) continue;
        const bool still = sim_seat(sim, seat)->grounded && v3fx_length_xz(t->vel) <= ORDER_STILL;
        if (!still) strike(sim, z, t, 100);
    }
}

static void run_boulder(SimState *sim, Entity *z, const HazardDef *d)
{
    const Vec3fx ahead = v3fx_add(z->pos, v3fx_scale(sim_forward(z->yaw), FX_INT(4)));
    Vec3fx probe = v3fx_add(z->pos, v3fx_scale(sim_forward(z->yaw), d->speed));
    const Vec3fx free_way = probe;
    sim_resolve_terrain(sim, &probe, NULL, z->radius / 2);
    if (sim_distance_xz(probe, free_way) > M(2) || !drift(sim, z, ahead, d->speed)) { z->life_ticks = 1; return; }   /* it bursts */
    strike_once(sim, z, SHAPE_DISC, z->radius, 75);
}

static void run_whirlwind(SimState *sim, Entity *z, const HazardDef *d)
{
    const Entity *prey = prey_of(sim, z);
    if (prey) {     /* never straight: it sways around the way to the mage */
        const Vec3fx to = v3fx_sub(prey->pos, z->pos);
        const Angle sway = (Angle)fx_to_int(fx_mul(fx_sin((Angle)(sim->tick * 300u + z->id * 9973u)), FX_INT(ANGLE_DEGREES(55))));
        if (to.x != 0 || to.z != 0) z->yaw = (Angle)(angle_from_xz(to.x, to.z) + sway);
    }
    drift(sim, z, v3fx_add(z->pos, v3fx_scale(sim_forward(z->yaw), FX_INT(4))), d->speed);
    if (z->timer_ticks > 1) { z->timer_ticks--; return; }     /* it has just thrown somebody */
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        Entity *t = &sim->entities[seat];
        if (!touches(sim, z, t, SHAPE_DISC, z->radius) || !strike(sim, z, t, 100)) continue;
        t->vel.y = WHIRLWIND_THROW;
        sim_seat_mut(sim, seat)->grounded = 0;
        z->timer_ticks = d->pulse;
        say(sim, z, HAZARD_EVENT_PULSE);
    }
}

static void run(SimState *sim, Entity *z, Entity *boss)
{
    const HazardDef *d = hazard_def((HazardKind)z->spell);
    const Entity *prey;
    switch ((HazardKind)z->spell) {
    case HAZARD_CINDER:
        if (pulse(z, d)) strike_all(sim, z, SHAPE_DISC, z->radius, 100);
        break;
    case HAZARD_BILE:
        slow_all(sim, z, d->slow);
        if (pulse(z, d)) strike_all(sim, z, SHAPE_DISC, z->radius, 100);
        break;
    case HAZARD_SPORES:
        prey = prey_of(sim, z);
        if (prey) drift(sim, z, prey->pos, d->speed);
        slow_all(sim, z, d->slow);
        if (pulse(z, d)) strike_all(sim, z, SHAPE_DISC, z->radius, 100);
        break;
    case HAZARD_FLIES:
        prey = prey_of(sim, z);
        if (prey) drift(sim, z, prey->pos, d->speed);
        if (pulse(z, d)) strike_all(sim, z, SHAPE_DISC, z->radius, 100);
        break;
    case HAZARD_WHIRLPOOL:
        pull_in(sim, z, d->speed);
        if (pulse(z, d)) strike_all(sim, z, SHAPE_DISC, WHIRLPOOL_CORE, 100);
        if (z->life_ticks == 1) {
            say(sim, z, HAZARD_EVENT_ENDED);
            strike_all(sim, z, SHAPE_DISC, WHIRLPOOL_BURST, WHIRLPOOL_BURST_PCT * 100 / d->percent);
        }
        break;
    case HAZARD_GUST:
        strike_once(sim, z, SHAPE_DISC, z->radius, 100);
        for (u32 seat = 0; seat < sim->player_count; ++seat) {
            Entity *t = &sim->entities[seat];
            if (touches(sim, z, t, SHAPE_DISC, z->radius))
                shove(sim, t, v3fx_scale(v3fx_normalize_xz(v3fx(t->pos.x - z->pos.x, 0, t->pos.z - z->pos.z)), d->speed));
        }
        break;
    case HAZARD_HEX_STONE:      /* its fence, for as long as the next stone stands too */
        if (!sim_find_entity(sim, z->target_id)) { z->home = z->pos; break; }
        if (pulse(z, d)) strike_all(sim, z, SHAPE_LINE, M(4), 100);
        break;
    case HAZARD_EGG:
        if (z->life_ticks > 1) break;
        say(sim, z, HAZARD_EVENT_ENDED);
        z->target_id = boss->target_id;
        hatch(sim, z, MOB_GHOUL, CORRUPTION_BLIGHT);
        break;
    case HAZARD_TIDE:      run_tide(sim, z, d); break;
    case HAZARD_COIL:      run_coil(sim, z); break;
    case HAZARD_QUAKE:     strike_once(sim, z, SHAPE_RING, z->radius, 100); break;
    case HAZARD_CORD:      run_cord(sim, z, d, boss); break;
    case HAZARD_ORDER:     run_order(sim, z, d, boss); break;
    case HAZARD_BOULDER:   run_boulder(sim, z, d); break;
    case HAZARD_WHIRLWIND: run_whirlwind(sim, z, d); break;
    default: break;      /* spikes, roots, ghosts: they stand for a moment and are gone */
    }
}

void sim_update_hazard(SimState *sim, Entity *z)
{
    Entity *boss = sim_find_entity(sim, z->owner_id);
    if (!boss && z->spell != HAZARD_SNARE) { z->flags |= ENTITY_FLAG_REMOVE; return; }
    if (z->hit_flash_ticks > 0) z->hit_flash_ticks--;
    if (z->hazard_arm > 0) {
        arm(sim, z, boss);
        if (z->flags & ENTITY_FLAG_REMOVE) return;
        if (z->timer_ticks > 0 && --z->timer_ticks > 0) return;
        go_off(sim, z);
        z->hazard_arm  = 0;
        z->timer_ticks = 1;      /* the first pulse comes at once */
        if (z->life_ticks == 0) z->flags |= ENTITY_FLAG_REMOVE;
        return;
    }
    run(sim, z, boss);
    if (z->life_ticks > 0) z->life_ticks--;
    if (z->life_ticks > 0) return;
    if (z->spell == HAZARD_BOULDER) say(sim, z, HAZARD_EVENT_ENDED);
    z->flags |= ENTITY_FLAG_REMOVE;
}

void sim_hazard_destroyed(SimState *sim, Entity *z)
{
    if (z->flags & ENTITY_FLAG_REMOVE) return;
    say(sim, z, HAZARD_EVENT_BROKEN);
    z->flags |= ENTITY_FLAG_REMOVE;
}
