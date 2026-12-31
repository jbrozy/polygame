/* sim_bosses.c - how the bosses fight.
 *
 * One brain for all of them: walk up, pick one of the boss's own moves
 * (boss_moves.h), warn, strike, stand open for a moment. The moves differ;
 * each is one function below. The rules they all keep:
 *   - Nothing hits without a warning, and every hit has a way out: a step, a
 *     dash, a jump, or something to destroy.
 *   - The aim locks a moment before the blow (BossTemper.aim_lock).
 *   - A move that would only pile up on itself is not picked (can_use).
 */
#include "sim_internal.h"
#include "tuning.h"

#define M(tenths) FX_RATIO(tenths, 10)      /* metres in tenths */
#define FAR_GAP           M(65)             /* beyond that a boss picks by far_weight */
#define ADDS_RADIUS       FX_INT(30)
#define PHASE_BURST_PCT   125
#define STEP_ARRIVE       24u               /* ticks between the unseen step and its stab */
#define REAP_BLIND_SPOT   M(20)
#define JET_SWEEP         ANGLE_DEGREES(140)
#define JET_HALF          M(7)
#define RAMPAGE_SPEED     FX_RATIO(105, 600)
#define RAMPAGE_DAZE      150u
#define FEAST_REACH       FX_INT(24)
#define FEAST_PULSE       40u
#define FEAST_HEAL_PCT    2
#define BARK_WARD_PCT     4
#define BARK_DAZE         150u
#define BARK_ROOTS_EVERY  75u
#define ROOT_LENGTH       M(110)

static void push_boss_event(SimState *sim, const Entity *m, BossMove move, BossEvent what, Vec3fx pos2)
{
    sim_push_event_flags(sim, SIM_EVENT_BOSS, m->pos, (i32)move, (u16)what);
    sim_last_event(sim)->pos2 = pos2;
}

static Angle random_angle(SimState *sim) { return (Angle)rng_range(&sim->spawn_rng, 0, ANGLE_FULL_TURN - 1); }

static Vec3fx beside(Vec3fx from, Angle yaw, fx dist) { return v3fx_add(from, v3fx_scale(sim_forward(yaw), dist)); }

/* Where the target will be in that many ticks if it keeps going. */
static Vec3fx ahead_of(const Entity *t, i32 ticks)
{
    return v3fx(t->pos.x + t->vel.x * ticks, t->pos.y, t->pos.z + t->vel.z * ticks);
}

u32 sim_boss_adds(const SimState *sim, Vec3fx around)
{
    u32 n = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || (e->flags & ENTITY_FLAG_REMOVE)) continue;
        if (!mob_def((MobKind)e->mob_kind)->boss && sim_distance_xz(e->pos, around) < ADDS_RADIUS) n++;
    }
    return n;
}

u32 sim_boss_windup_ticks(const Entity *m)
{
    const u32 phase = PG_MIN(m->boss_phase, BOSS_PHASES - 1u);
    /* the Wyrm's long, eerie stillness before the scream */
    if (m->boss_move == BOSS_MOVE_PHASE && m->mob_kind == MOB_WATER_SNAKE) return 66u;
    return boss_move_def((BossMove)m->boss_move)->windup[phase];
}

static u32 target_phase(const Entity *m)
{
    const BossTemper *t = boss_temper((MobKind)m->mob_kind);
    const i64 health = (i64)m->health * 100, max = m->max_health;
    if (t->third_phase && health <= max * t->phase_three) return 2;
    return health <= max * t->phase_two ? 1 : 0;
}

static void drop_ward(Entity *m)
{
    if (!m->elite) m->ward = m->ward_max = 0;
}

static void start_windup(SimState *sim, Entity *m, const Entity *target)
{
    m->ai_state    = AI_WINDUP;
    m->timer_ticks = sim_boss_windup_ticks(m);
    m->vel         = v3fx(0, 0, 0);
    if (target) sim_face(m, target->pos);
    m->boss_aim_lock = m->yaw;
    push_boss_event(sim, m, (BossMove)m->boss_move, BOSS_EVENT_WINDUP, m->pos);
}

static void start_move(SimState *sim, Entity *m, BossMove move, const Entity *target)
{
    m->boss_move      = (u8)move;
    m->boss_last_move = (u8)move;
    m->boss_combo     = boss_move_def(move)->repeats[PG_MIN(m->boss_phase, BOSS_PHASES - 1u)];
    drop_ward(m);
    start_windup(sim, m, target);
}

void sim_boss_force(SimState *sim, Entity *m, BossMove move, u32 phase)
{
    const BossTemper *t = boss_temper((MobKind)m->mob_kind);
    m->boss_phase = (u8)phase;
    m->health = m->max_health / 100 * (phase == 0 ? 85 : (phase == 1 ? t->phase_two : t->phase_three) - 5);
    start_move(sim, m, move, sim_find_entity(sim, m->target_id));
}

static void recover(Entity *m, u32 ticks)
{
    m->ai_state    = AI_RECOVER;
    m->timer_ticks = ticks;
    m->boss_move   = BOSS_MOVE_NONE;
    m->vel         = v3fx(0, 0, 0);
    drop_ward(m);
}

/* ------------------------------------------------------------------- blows */

static Hit boss_hit(const Entity *m, i32 percent)
{
    Hit hit = sim_entity_hit(m);
    hit.amount = PG_MAX((i32)((i64)hit.amount * percent / 100), 1);
    return hit;
}

static bool on_this_floor(const Entity *m, const Entity *t) { return fx_abs(t->pos.y - m->pos.y) <= m->height + FX_ONE; }

/* Everyone between `inner` and `reach` metres in front, inside the cone. */
static void hit_arc(SimState *sim, const Entity *m, fx inner, fx reach, fx cone_cos, i32 percent)
{
    const Hit hit = boss_hit(m, percent);
    const Vec3fx forward = sim_forward(m->boss_aim_lock);
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *t = &sim->entities[i];
        if (!sim_is_hostile(TEAM_MONSTER, t) || !on_this_floor(m, t)) continue;
        const Vec3fx d = v3fx(t->pos.x - m->pos.x, 0, t->pos.z - m->pos.z);
        const fx dist = v3fx_length_xz(d);
        if (dist > reach + t->radius || dist < inner) continue;
        const bool on_top = inner == 0 && dist <= m->radius + t->radius + M(6);
        if (on_top || v3fx_dot(v3fx_normalize_xz(d), forward) >= cone_cos) sim_apply_damage(sim, t, hit);
    }
}

static void hit_line(SimState *sim, const Entity *m, Angle yaw, fx length, fx half, i32 percent)
{
    const Hit hit = boss_hit(m, percent);
    const Vec3fx end = beside(m->pos, yaw, length);
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *t = &sim->entities[i];
        if (!sim_is_hostile(TEAM_MONSTER, t) || !on_this_floor(m, t)) continue;
        if (sim_segment_distance(t->pos, m->pos, end) <= half + t->radius && sim_can_see(sim, m->pos, t->pos))
            sim_apply_damage(sim, t, hit);
    }
}

/* Whoever stands in the way of a move that goes on, once each. A mage who
 * dashes through has not been hit. */
static bool hits_seat_now(SimState *sim, Entity *m, u32 seat, i32 percent)
{
    if ((m->bounces & (1u << seat)) || sim_seat(sim, seat)->dash_ticks_left > 0) return false;
    m->bounces |= (u16)(1u << seat);
    sim_apply_damage(sim, &sim->entities[seat], boss_hit(m, percent));
    return true;
}

/* -------------------------------------------------------------- Crypt Lord */

static void bone_spine(SimState *sim, Entity *m, Angle yaw)
{
    for (i32 i = 0; i < 9; ++i) {
        Entity *z = sim_spawn_hazard(sim, m, HAZARD_BONE_SPIKE, beside(m->pos, yaw, M(22 + 17 * i)), yaw);
        if (!z) return;      /* the spine ends at the wall */
        hazard_delay(z, 18u + 5u * (u32)i);
    }
}

static void bone_ring(SimState *sim, const Entity *m, i32 count, fx radius, u32 delay)
{
    for (i32 i = 0; i < count; ++i) {
        const Angle a = (Angle)(m->yaw + i * ANGLE_FULL_TURN / count);
        Entity *z = sim_spawn_hazard(sim, m, HAZARD_BONE_SPIKE, beside(m->pos, a, radius), a);
        if (z) hazard_delay(z, delay);
    }
}

#define CAGE_BARS    16
#define CAGE_RADIUS  M(32)
static void bone_cage(SimState *sim, const Entity *m, const Entity *target)
{
    const i32 gap = rng_range(&sim->spawn_rng, 0, CAGE_BARS - 1);
    for (i32 i = 0; i < CAGE_BARS; ++i) {
        if (i == gap || i == (gap + 1) % CAGE_BARS) continue;
        const Angle a = (Angle)(i * ANGLE_FULL_TURN / CAGE_BARS);
        sim_spawn_hazard(sim, m, HAZARD_BONE_RIB, beside(target->pos, a, CAGE_RADIUS), a);
    }
    Entity *floor = sim_spawn_hazard(sim, m, HAZARD_BONE_SPIKE, target->pos, 0);
    if (!floor) return;
    floor->radius = CAGE_RADIUS - M(4);
    hazard_delay(floor, 104u);
}

static void open_graves(SimState *sim, const Entity *m, Vec3fx around, i32 count)
{
    const Angle turn = random_angle(sim);
    for (i32 i = 0; i < count; ++i) {
        const Vec3fx at = i == 0 ? around : beside(around, (Angle)(turn + i * ANGLE_FULL_TURN / (count - 1)), M(36));
        Entity *z = sim_spawn_hazard(sim, m, HAZARD_GRAVE, at, (Angle)(turn + i * 9000));
        if (z) hazard_delay(z, 80u + 14u * (u32)i);
    }
}

static bool is_guard_of(const Entity *m, const Entity *e)
{
    return e->kind == ENTITY_MOB && e->mob_kind == MOB_GRAVE_GUARD && e->team == TEAM_MONSTER
        && !(e->flags & ENTITY_FLAG_REMOVE) && sim_distance_xz(e->pos, m->pos) <= FEAST_REACH;
}

static u32 count_guards(const SimState *sim, const Entity *m)
{
    u32 n = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) n += is_guard_of(m, &sim->entities[i]);
    return n;
}

/* Every pulse takes a third of each guard's life and gives it to him. What is
 * left of a drained guard is dust: no loot, no corpse. */
static void marrow_feast(SimState *sim, Entity *m)
{
    if (m->timer_ticks % FEAST_PULSE != 1u) return;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *g = &sim->entities[i];
        if (!is_guard_of(m, g)) continue;
        push_boss_event(sim, m, LORD_MARROW_FEAST, BOSS_EVENT_DRAIN, g->pos);
        m->health = PG_MIN(m->health + m->max_health * FEAST_HEAL_PCT / 100, m->max_health);
        g->health -= g->max_health / 3 + 1;
        if (g->health > 0) continue;
        g->flags |= ENTITY_FLAG_REMOVE;
        sim_push_event(sim, SIM_EVENT_MOB_DEATH, g->pos, g->mob_kind);
    }
}

/* ------------------------------------------------------------- Hollow King */

static void leave_cinder(SimState *sim, const Entity *m, fx dist)
{
    if (m->boss_phase >= 2) sim_spawn_hazard(sim, m, HAZARD_CINDER, beside(m->pos, m->boss_aim_lock, dist), m->yaw);
}

static void crown_of_blades(SimState *sim, const Entity *m, i32 count)
{
    for (i32 i = 0; i < count; ++i) {
        Entity *z = sim_spawn_hazard(sim, m, HAZARD_BLADE, m->pos, (Angle)(i * ANGLE_FULL_TURN / count));
        if (z) hazard_delay(z, 44u + 12u * (u32)i);
    }
}

static void hollow_court(SimState *sim, const Entity *m, const Entity *target)
{
    const i32 ghosts = 3 + m->boss_phase;
    const Angle turn = random_angle(sim);
    for (i32 i = 0; i < ghosts; ++i) {
        const Angle a = (Angle)(turn + i * (ANGLE_FULL_TURN / 2) / ghosts + (i & 1) * ANGLE_FULL_TURN / 2);
        Entity *z = sim_spawn_hazard(sim, m, HAZARD_SPECTRE, target->pos, a);
        if (!z) continue;
        z->pos  = beside(target->pos, a, -M(65));
        z->home = beside(target->pos, a, M(65));
        hazard_delay(z, 50u + 16u * (u32)i);
    }
}

static void order_to_kneel(SimState *sim, const Entity *m)
{
    Entity *z = sim_spawn_hazard(sim, m, HAZARD_ORDER, m->pos, m->yaw);
    if (z) z->life_ticks = 1u + m->boss_phase;      /* one toll more per phase */
}

/* Free ground at `dist` from `around`, the wanted bearing first. */
static bool find_footing(SimState *sim, const Entity *m, Vec3fx around, Angle bearing, fx dist, Vec3fx *out)
{
    static const i32 TURNS[6] = { 0, 45, -45, 90, -90, 180 };
    for (int k = 0; k < 6; ++k) {
        Vec3fx at = beside(around, (Angle)(bearing + ANGLE_DEGREES(TURNS[k])), dist);
        if (sim_wall_at(sim, at.x, at.z) || !sim_can_see(sim, around, at)) continue;
        sim_resolve_terrain(sim, &at, NULL, m->radius);
        at.y = sim_floor_at(sim, at);
        if (fx_abs(at.y - around.y) > FX_INT(2)) continue;
        *out = at;
        return true;
    }
    return false;
}

static void vanish_to(SimState *sim, Entity *m, Vec3fx at)
{
    const Vec3fx from = m->pos;
    m->pos = at;
    push_boss_event(sim, m, (BossMove)m->boss_move, BOSS_EVENT_STEP, from);
}

/* ------------------------------------------------------------ Drowned Wyrm */

static void black_tide(SimState *sim, const Entity *m, Angle yaw, i32 waves, i32 fan, u32 apart)
{
    for (i32 i = 0; i < waves; ++i) {
        const i32 side = waves > 1 ? fan * i / (waves - 1) - fan / 2 : 0;
        Entity *z = sim_spawn_hazard(sim, m, HAZARD_TIDE, m->pos, (Angle)(yaw + side));
        if (z) hazard_delay(z, 10u + apart * (u32)i);
    }
}

/* It sweeps from one side to the other. Which one is as good as chance: the
 * lowest bit of the aim. */
Angle sim_boss_act_yaw(const Entity *m)
{
    if (m->boss_move != WYRM_DROWNING_JET) return m->boss_aim_lock;
    const i32 act = boss_move_def(WYRM_DROWNING_JET)->act;
    const i32 done = m->ai_state == AI_ACT ? act - (i32)PG_MIN(m->timer_ticks, (u32)act) : 0;
    const i32 off = JET_SWEEP * done / act - JET_SWEEP / 2;
    return (Angle)(m->boss_aim_lock + ((m->boss_aim_lock & 1) ? off : -off));
}

static void drowning_jet(SimState *sim, Entity *m)
{
    const Angle yaw = sim_boss_act_yaw(m);
    const Vec3fx end = beside(m->pos, yaw, boss_move_def(WYRM_DROWNING_JET)->reach);
    m->yaw = yaw;
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        const Entity *t = &sim->entities[seat];
        if (t->health > 0 && on_this_floor(m, t) && sim_segment_distance(t->pos, m->pos, end) <= JET_HALF + t->radius)
            hits_seat_now(sim, m, seat, 120);
    }
}

/* -------------------------------------------------------------- Rot Mother */

static void lay_sacs(SimState *sim, const Entity *m, i32 count)
{
    for (i32 i = 0; i < count; ++i) {
        const Angle a = (Angle)(m->yaw + ANGLE_FULL_TURN / 2 / count + i * ANGLE_FULL_TURN / count);
        Entity *z = sim_spawn_hazard(sim, m, HAZARD_EGG, beside(m->pos, a, M(32)), a);
        if (z) z->home = m->pos;
    }
}

static void spore_rain(SimState *sim, const Entity *m, Vec3fx around, i32 count)
{
    const Angle turn = random_angle(sim);
    for (i32 i = 0; i < count; ++i) {
        const Vec3fx at = i == 0 ? around : beside(around, (Angle)(turn + i * ANGLE_FULL_TURN / PG_MAX(count - 1, 1)), M(45));
        Entity *z = sim_spawn_hazard(sim, m, HAZARD_SPORES, at, turn);
        if (!z) continue;
        z->home = v3fx_add(m->pos, v3fx(0, m->height, 0));      /* they are thrown */
        hazard_delay(z, 50u + 8u * (u32)i);
    }
}

static void bile_spew(SimState *sim, const Entity *m, fx reach)
{
    hit_arc(sim, m, 0, reach, FX_RATIO(80, 100), 95);
    const i32 rows = 3;
    for (i32 row = 0; row < rows; ++row)
        for (i32 i = 0; i <= row; ++i) {
            const Angle a = (Angle)(m->boss_aim_lock + (row ? ANGLE_DEGREES(54) * i / row - ANGLE_DEGREES(27) : 0));
            sim_spawn_hazard(sim, m, HAZARD_BILE, beside(m->pos, a, M(26 + 24 * row)), a);
        }
}

/* ------------------------------------------------------------- Storm Crone */

static void storm_mark(SimState *sim, const Entity *m, Vec3fx at, u32 delay, bool follows)
{
    Entity *z = sim_spawn_hazard(sim, m, HAZARD_STORM_MARK, at, 0);
    if (!z) return;
    if (!follows) z->target_id = 0;
    hazard_delay(z, delay);
}

#define HEX_RADIUS M(56)
static void hex_stones(SimState *sim, const Entity *m, const Entity *target)
{
    const Angle turn = random_angle(sim);
    Entity *stone[3];
    for (i32 i = 0; i < 3; ++i) {
        const Angle a = (Angle)(turn + i * ANGLE_FULL_TURN / 3);
        stone[i] = sim_spawn_hazard(sim, m, HAZARD_HEX_STONE, beside(target->pos, a, HEX_RADIUS), a);
    }
    for (i32 i = 0; i < 3; ++i) {      /* each keeps the fence to the next */
        const Entity *next = stone[(i + 1) % 3];
        if (!stone[i]) continue;
        stone[i]->target_id = next ? next->id : 0;
        if (next) stone[i]->home = next->pos;
    }
    if (stone[0] && stone[1] && stone[2]) sim_spawn_hazard(sim, m, HAZARD_HEX_SEAL, target->pos, 0);
}

static void witch_winds(SimState *sim, const Entity *m, i32 count)
{
    for (i32 i = 0; i < count; ++i) {
        const Angle a = (Angle)(m->yaw + ANGLE_DEGREES(100) * i / PG_MAX(count - 1, 1) - ANGLE_DEGREES(50));
        sim_spawn_hazard(sim, m, HAZARD_WHIRLWIND, beside(m->pos, a, M(24)), a);
    }
}

static void storm_ride(SimState *sim, Entity *m, const Entity *target)
{
    Vec3fx at;
    storm_mark(sim, m, m->pos, 38u, false);      /* the bolt she leaves behind */
    const Vec3fx from = target ? target->pos : m->pos;
    const Angle away = (Angle)(m->boss_aim_lock + ANGLE_FULL_TURN / 2 + rng_range(&sim->spawn_rng, -ANGLE_DEGREES(50), ANGLE_DEGREES(50)));
    if (find_footing(sim, m, from, away, FX_INT(13), &at)) vanish_to(sim, m, at);
    if (target) sim_face(m, target->pos);
}

static void call_wisps(SimState *sim, const Entity *m, i32 count)
{
    for (i32 i = 0; i < count && sim_boss_adds(sim, m->pos) < BOSS_ADDS_MAX; ++i) {
        Vec3fx at = beside(m->pos, (Angle)(m->yaw + i * ANGLE_FULL_TURN / count), M(36));
        sim_resolve_terrain(sim, &at, NULL, M(6));
        Entity *w = sim_spawn_mob(sim, MOB_STORM_WISP, TEAM_MONSTER, at);
        if (!w) return;
        w->target_id = m->target_id;
        w->ai_state  = AI_CHASE;
        w->yaw       = m->yaw;
    }
}

/* ------------------------------------------------------------- Elder Troll */

static void quake_rings(SimState *sim, const Entity *m, i32 rings)
{
    for (i32 i = 0; i < rings; ++i) {
        Entity *z = sim_spawn_hazard(sim, m, HAZARD_QUAKE, m->pos, 0);
        if (z) hazard_delay(z, 4u + 36u * (u32)i);
    }
}

static void hurl_rock(SimState *sim, const Entity *m, const Entity *target)
{
    const Vec3fx at = ahead_of(target, 22);
    const Vec3fx way = v3fx_sub(at, m->pos);
    const Angle yaw = way.x != 0 || way.z != 0 ? angle_from_xz(way.x, way.z) : m->yaw;
    Entity *z = sim_spawn_hazard(sim, m, HAZARD_BOULDER, at, yaw);
    if (z) z->home = v3fx_add(m->pos, v3fx(0, m->height, 0));
}

static void root_line(SimState *sim, const Entity *m, Angle yaw, u32 delay)
{
    Entity *z = sim_spawn_hazard(sim, m, HAZARD_ROOTS, m->pos, yaw);
    if (!z) return;
    z->home = beside(m->pos, yaw, ROOT_LENGTH);
    hazard_delay(z, delay);
}

static void root_spokes(SimState *sim, const Entity *m, i32 count, i32 turn, u32 delay)
{
    for (i32 i = 0; i < count; ++i) root_line(sim, m, (Angle)(m->boss_aim_lock + turn + i * ANGLE_FULL_TURN / count), delay);
}

/* Straight on, through trees, mages and his own hounds. Something harder than
 * him ends it early and leaves him dazed: that is the opening to play for. */
static bool rampage(SimState *sim, Entity *m)
{
    const u32 act = boss_move_def(TROLL_RAMPAGE)->act;
    if (m->timer_ticks + 2u < act && v3fx_length_xz(m->vel) < RAMPAGE_SPEED / 2) return false;
    sim_fell_trees(sim, m);
    const Vec3fx way = sim_forward(m->boss_aim_lock);
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        const Entity *t = &sim->entities[seat];
        if (t->health > 0 && on_this_floor(m, t) && sim_distance_xz(t->pos, m->pos) <= m->radius + t->radius + M(8))
            hits_seat_now(sim, m, seat, 140);
    }
    m->yaw = m->boss_aim_lock;
    m->vel = v3fx_scale(way, RAMPAGE_SPEED);
    return true;
}

/* Returns true while the bark holds. */
static bool barkskin(SimState *sim, Entity *m, const Entity *target)
{
    if (m->ward <= 0) {
        push_boss_event(sim, m, TROLL_BARKSKIN, BOSS_EVENT_BROKEN, m->pos);
        recover(m, BARK_DAZE);
        return false;
    }
    if (target && m->timer_ticks > BARK_ROOTS_EVERY && m->timer_ticks % BARK_ROOTS_EVERY == 0) {
        const Vec3fx d = v3fx_sub(target->pos, m->pos);
        if (d.x != 0 || d.z != 0) root_line(sim, m, angle_from_xz(d.x, d.z), 46u);
    }
    return true;
}

/* ------------------------------------------------------------ which and when */

static bool can_use(const SimState *sim, const Entity *m, BossMove move, fx gap)
{
    switch (move) {
    case LORD_BONE_CAGE:    return sim_count_hazards(sim, m, HAZARD_BONE_RIB) == 0;
    case LORD_OPEN_GRAVES:  return sim_boss_adds(sim, m->pos) + sim_count_hazards(sim, m, HAZARD_GRAVE) < 2u;
    case LORD_MARROW_FEAST: return m->health < m->max_health * 9 / 10 && count_guards(sim, m) > 0;
    case KING_ORDER:        return sim_count_hazards(sim, m, HAZARD_BLADE) + sim_count_hazards(sim, m, HAZARD_SPECTRE) == 0;
    case KING_CROWN_OF_BLADES: return sim_count_hazards(sim, m, HAZARD_BLADE) == 0;
    case WYRM_WHIRLPOOL:    return sim_count_hazards(sim, m, HAZARD_WHIRLPOOL) == 0;
    case WYRM_COIL:         return sim_count_hazards(sim, m, HAZARD_COIL) == 0;
    case WYRM_DROWNING_JET: return gap < FX_INT(12);
    case MOTHER_BROOD_SACS: return sim_boss_adds(sim, m->pos) + sim_count_hazards(sim, m, HAZARD_EGG) < BOSS_ADDS_MAX;
    case MOTHER_SPORE_RAIN: return sim_count_hazards(sim, m, HAZARD_SPORES) < 4u;
    case MOTHER_BILE_SPEW:  return gap < FX_INT(7);
    case MOTHER_CORD:       return gap < FX_INT(9) && sim_count_hazards(sim, m, HAZARD_CORD) == 0;
    case MOTHER_FLIES:      return sim_count_hazards(sim, m, HAZARD_FLIES) == 0;
    case CRONE_STORM_MARK:  return sim_count_hazards(sim, m, HAZARD_STORM_MARK) == 0;
    case CRONE_HEX_STONES:  return sim_count_hazards(sim, m, HAZARD_HEX_STONE) == 0;
    case CRONE_WITCH_WINDS: return sim_count_hazards(sim, m, HAZARD_WHIRLWIND) < 2u;
    case CRONE_STORM_RIDE:
    case CRONE_GALE:        return gap < FX_INT(5);
    case TROLL_ROOTGRASP:   return sim_count_hazards(sim, m, HAZARD_ROOTS) == 0 && gap < FX_INT(10);
    default:                return true;
    }
}

/* A weighted pick among the boss's own moves, never the last one again. */
static BossMove choose_move(SimState *sim, const Entity *m, fx gap)
{
    const bool far = gap > FAR_GAP;
    u8 weight[BOSS_MOVE_COUNT];
    i32 total = 0;
    for (int k = 0; k < BOSS_MOVE_COUNT; ++k) {
        const BossMoveDef *d = boss_move_def((BossMove)k);
        const bool usable = d->boss != MOB_NONE && d->boss == m->mob_kind && m->boss_phase >= d->min_phase && k != m->boss_last_move;
        weight[k] = usable && can_use(sim, m, (BossMove)k, gap) ? (far ? d->far_weight : d->near_weight) : 0;
        total += weight[k];
    }
    if (total == 0) return (BossMove)boss_temper((MobKind)m->mob_kind)->basic;
    i32 roll = rng_range(&sim->spawn_rng, 0, total - 1);
    for (int k = 0; k < BOSS_MOVE_COUNT; ++k) {
        if (roll < weight[k]) return (BossMove)k;
        roll -= weight[k];
    }
    return (BossMove)boss_temper((MobKind)m->mob_kind)->basic;
}

void sim_boss_chase(SimState *sim, Entity *m, Entity *target)
{
    const MobDef *d = mob_def((MobKind)m->mob_kind);
    const BossTemper *t = boss_temper((MobKind)m->mob_kind);
    const u32 phase = PG_MIN(m->boss_phase, BOSS_PHASES - 1u);
    const fx gap = sim_edge_distance(m, target);
    const bool in_reach = gap <= d->attack_range;
    fx speed = d->speed * t->speed_percent[phase] / 100;
    if (m->mob_kind == MOB_WATER_SNAKE && gap > FX_INT(7)) speed = speed * 118 / 100;   /* no kiting it for free */
    if (in_reach) m->vel = v3fx(0, 0, 0);
    else sim_walk(sim, m, target->pos, speed);
    sim_face(m, target->pos);

    if (m->boss_cooldown == 0 && gap <= t->cast_range && sim_can_see(sim, m->pos, target->pos)) {
        m->boss_cooldown = in_reach ? t->rest_near[phase] : t->rest_far[phase];
        start_move(sim, m, choose_move(sim, m, gap), target);
    } else if (in_reach) {
        start_move(sim, m, (BossMove)t->basic, target);
    }
}

/* ------------------------------------------------------------------ phases */

/* What each boss does with its roar, once the blast around it is dealt. */
static void turn_phase(SimState *sim, Entity *m, const Entity *target)
{
    const bool last = m->boss_phase >= 2;
    switch ((MobKind)m->mob_kind) {
    case MOB_CRYPT_LORD:
        bone_ring(sim, m, 10, M(82), 24u);
        bone_ring(sim, m, 14, M(108), 36u);
        break;
    case MOB_HOLLOW_KING:
        if (!last) { crown_of_blades(sim, m, 8); break; }
        for (i32 i = 0; i < 12; ++i)      /* the ember: a burning ring around his ground */
            sim_spawn_hazard(sim, m, HAZARD_CINDER, beside(m->pos, (Angle)(m->yaw + i * ANGLE_FULL_TURN / 12), M(80)), 0);
        break;
    case MOB_WATER_SNAKE:
        for (i32 i = 0; i < 4; ++i) black_tide(sim, m, (Angle)(m->boss_aim_lock + i * ANGLE_QUARTER), 1, 0, 0);
        if (last && target) sim_spawn_hazard(sim, m, HAZARD_WHIRLPOOL, target->pos, 0);
        break;
    case MOB_ROT_MOTHER:
        lay_sacs(sim, m, 4);
        spore_rain(sim, m, m->pos, 3);
        break;
    case MOB_STORM_CRONE:
        call_wisps(sim, m, 3);
        witch_winds(sim, m, 2);
        break;
    case MOB_ELDER_TROLL:
        quake_rings(sim, m, last ? 3 : 2);
        if (last) root_spokes(sim, m, 8, 0, 60u);
        break;
    default:
        break;
    }
}

void sim_boss_begin_tick(SimState *sim, Entity *m)
{
    if (m->boss_cooldown > 0) m->boss_cooldown--;
    /* Bosses are immune to freeze-lock and shrug off stagger during swings. */
    m->freeze_ticks = 0;
    m->frozen_more = 0;
    if (m->chill > 20) m->chill = 20;
    /* The roar of a new phase comes at once, whatever it was doing. */
    if (m->boss_move != BOSS_MOVE_PHASE) {
        const u32 next = target_phase(m);
        if (next > m->boss_phase) {
            Entity *target = sim_find_entity(sim, m->target_id);
            if (!target) target = sim_find_prey(sim, m, m->pos, mob_def((MobKind)m->mob_kind)->aggro_range * TUNE_MOB_LEASH_FACTOR);
            /* the Wyrm goes through every mood, even under a burst: one at a time */
            m->boss_phase = (u8)(m->mob_kind == MOB_WATER_SNAKE ? m->boss_phase + 1u : next);
            m->chill_ticks = 0;
            m->chill = 0;
            m->stagger_ticks = 0;
            m->boss_cooldown = 0;
            start_move(sim, m, BOSS_MOVE_PHASE, target);
            sim_push_event_flags(sim, SIM_EVENT_BOSS_PHASE, m->pos, (i32)m->boss_phase, (u16)m->mob_kind);
        }
    }
    if (m->ai_state == AI_WINDUP || m->ai_state == AI_ACT || m->boss_move == BOSS_MOVE_PHASE) m->stagger_ticks = 0;
    else if (m->stagger_ticks > 4) m->stagger_ticks = 4;
}

/* ------------------------------------------------------------- one move's way */

/* The windup is over: what the move does. */
static void land_move(SimState *sim, Entity *m, Entity *target)
{
    const BossMove move = (BossMove)m->boss_move;
    const fx reach = boss_move_def(move)->reach;
    const Angle aim = m->boss_aim_lock;
    const u8 p = m->boss_phase;
    sim_push_event_flags(sim, SIM_EVENT_MOB_ATTACK, m->pos, m->mob_kind, (u16)move);
    sim_last_event(sim)->pos2 = v3fx(reach, (fx)p, (fx)aim);

    /* these need somebody to aim at */
    if (target) switch (move) {
    case LORD_BONE_CAGE:       bone_cage(sim, m, target); break;
    case LORD_OPEN_GRAVES:     open_graves(sim, m, target->pos, p >= 1 ? 4 : 3); break;
    case KING_HOLLOW_COURT:    hollow_court(sim, m, target); break;
    case WYRM_WHIRLPOOL:       sim_spawn_hazard(sim, m, HAZARD_WHIRLPOOL, ahead_of(target, 10), 0); break;
    case WYRM_COIL:            sim_spawn_hazard(sim, m, HAZARD_COIL, target->pos, 0); break;
    case MOTHER_SPORE_RAIN:    spore_rain(sim, m, target->pos, p >= 1 ? 3 : 2); break;
    case MOTHER_CORD:          sim_spawn_hazard(sim, m, HAZARD_CORD, target->pos, 0); break;
    case CRONE_STORM_MARK:
        storm_mark(sim, m, target->pos, 100u, true);
        if (p >= 1) storm_mark(sim, m, target->pos, 145u, true);
        break;
    case CRONE_HEX_STONES:     hex_stones(sim, m, target); break;
    case TROLL_BOULDER:        hurl_rock(sim, m, target); break;
    default: break;
    }

    switch (move) {
    case BOSS_MOVE_PHASE:
        hit_arc(sim, m, 0, reach, -FX_ONE, PHASE_BURST_PCT);
        turn_phase(sim, m, target);
        break;
    case LORD_REAP:            hit_arc(sim, m, REAP_BLIND_SPOT, reach, 0, 120); break;
    case LORD_BONE_SPINE:
        bone_spine(sim, m, aim);
        if (p >= 1) { bone_spine(sim, m, (Angle)(aim + ANGLE_DEGREES(24))); bone_spine(sim, m, (Angle)(aim - ANGLE_DEGREES(24))); }
        break;
    case KING_SWORDPLAY:
        hit_arc(sim, m, 0, reach, FX_RATIO(25, 100), m->boss_combo == 0 ? 125 : 90);
        leave_cinder(sim, m, M(28));
        break;
    case KING_ORDER:           order_to_kneel(sim, m); break;
    case KING_CROWN_OF_BLADES: crown_of_blades(sim, m, p >= 2 ? 8 : p == 1 ? 6 : 5); break;
    case KING_UNSEEN_STEP:
        hit_line(sim, m, aim, reach, M(9), 130);
        leave_cinder(sim, m, 0);
        break;
    case WYRM_JAWS:            hit_arc(sim, m, 0, reach, FX_RATIO(60, 100), m->boss_combo == 0 ? 120 : 90); break;
    case WYRM_BLACK_TIDE:      black_tide(sim, m, aim, 1 + p, p ? ANGLE_DEGREES(50) : 0, 38u); break;
    case MOTHER_RAKE:
        hit_arc(sim, m, 0, reach, FX_RATIO(25, 100), m->boss_combo == 0 ? 115 : 85);
        if (m->boss_combo == 0) sim_spawn_hazard(sim, m, HAZARD_BILE, beside(m->pos, aim, M(30)), aim);
        break;
    case MOTHER_BROOD_SACS:    lay_sacs(sim, m, p >= 1 ? 4 : 3); break;
    case MOTHER_BILE_SPEW:     bile_spew(sim, m, reach); break;
    case MOTHER_FLIES:
        for (i32 i = -1; i <= 1; i += 2) sim_spawn_hazard(sim, m, HAZARD_FLIES, beside(m->pos, (Angle)(aim + i * ANGLE_QUARTER), M(24)), aim);
        break;
    case CRONE_LASH:           hit_line(sim, m, aim, reach, M(7), 100); break;
    case CRONE_WITCH_WINDS:    witch_winds(sim, m, p >= 1 ? 3 : 2); break;
    case CRONE_STORM_RIDE:     storm_ride(sim, m, target); break;
    case CRONE_GALE:           sim_spawn_hazard(sim, m, HAZARD_GUST, m->pos, 0); break;
    case TROLL_CLUB:           hit_line(sim, m, aim, reach, M(12), 135); break;
    case TROLL_EARTHBREAKER:
        hit_arc(sim, m, 0, reach, -FX_ONE, 110);
        quake_rings(sim, m, 1 + p);
        break;
    case TROLL_ROOTGRASP:
        root_spokes(sim, m, 6, 0, 46u);
        if (p >= 2) root_spokes(sim, m, 6, ANGLE_DEGREES(30), 84u);
        break;
    case TROLL_BARKSKIN:
        m->ward = m->ward_max = PG_MAX(m->max_health * BARK_WARD_PCT / 100, 1);
        break;
    default: break;
    }
}

/* Again from the start, a little quicker, or the end of it. */
static void repeat_or_recover(SimState *sim, Entity *m, const Entity *target)
{
    if (m->boss_combo > 0 && target) {
        m->boss_combo--;
        start_windup(sim, m, target);
        if (m->boss_move != KING_UNSEEN_STEP) m->timer_ticks -= m->timer_ticks / 6u;
        return;
    }
    recover(m, boss_move_def((BossMove)m->boss_move)->recover[PG_MIN(m->boss_phase, BOSS_PHASES - 1u)]);
}

void sim_boss_windup(SimState *sim, Entity *m, Entity *target)
{
    const MobDef *d = mob_def((MobKind)m->mob_kind);
    const BossTemper *t = boss_temper((MobKind)m->mob_kind);
    const BossMoveDef *move = boss_move_def((BossMove)m->boss_move);

    if (m->boss_move == KING_UNSEEN_STEP && m->timer_ticks == STEP_ARRIVE && target) {
        Vec3fx at;      /* behind their back, but not in front of the camera, which looks over the other shoulder */
        if (find_footing(sim, m, target->pos, (Angle)(target->yaw + ANGLE_DEGREES(132)), M(27), &at)) vanish_to(sim, m, at);
        sim_face(m, target->pos);
        m->boss_aim_lock = m->yaw;
    }

    /* Track early, then lock the aim so that a timed step or dash gets out. */
    if (m->boss_move != BOSS_MOVE_PHASE && m->timer_ticks > t->aim_lock && target) {
        sim_face(m, target->pos);
        m->boss_aim_lock = m->yaw;
    } else {
        m->yaw = m->boss_aim_lock;
    }

    /* a chain steps into its blows */
    if (move->pose == BOSS_POSE_CHAIN && m->timer_ticks > 0 && m->timer_ticks <= 6u) {
        const fx step = d->speed * t->speed_percent[PG_MIN(m->boss_phase, BOSS_PHASES - 1u)] / 100;
        m->vel = v3fx_scale(sim_forward(m->boss_aim_lock), fx_mul(step, m->mob_kind == MOB_WATER_SNAKE ? M(22) : M(14)));
    }
    if (m->timer_ticks > 0) return;

    land_move(sim, m, target);
    if (move->act > 0) {
        m->ai_state    = AI_ACT;
        m->timer_ticks = move->act;
        m->bounces     = 0;
        return;
    }
    repeat_or_recover(sim, m, target);
}

void sim_boss_act(SimState *sim, Entity *m, Entity *target)
{
    if (m->boss_move != TROLL_RAMPAGE) m->vel = v3fx(0, 0, 0);
    if (m->timer_ticks > 0) {
        switch ((BossMove)m->boss_move) {
        case LORD_MARROW_FEAST:
            marrow_feast(sim, m);
            if (count_guards(sim, m) > 0) return;
            break;                              /* nothing left to drink */
        case WYRM_DROWNING_JET: drowning_jet(sim, m); return;
        case TROLL_RAMPAGE:
            if (rampage(sim, m)) return;
            push_boss_event(sim, m, TROLL_RAMPAGE, BOSS_EVENT_CRASH, m->pos);
            quake_rings(sim, m, 1);
            recover(m, RAMPAGE_DAZE);
            return;
        case TROLL_BARKSKIN:    barkskin(sim, m, target); return;
        default: break;
        }
    } else if (m->boss_move == TROLL_BARKSKIN) {      /* nobody broke it in time */
        push_boss_event(sim, m, TROLL_BARKSKIN, BOSS_EVENT_BURST, m->pos);
        hit_arc(sim, m, 0, boss_move_def(TROLL_BARKSKIN)->reach, -FX_ONE, 160);
    }
    repeat_or_recover(sim, m, target);
}
