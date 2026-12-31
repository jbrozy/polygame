/* dread.c - what the forest does to a mage who stays too long in it (dread.h),
 * and the Stillwalker, which it sends. */
#include "dread.h"
#include "ladder.h"
#include "sim_internal.h"
#include "tuning.h"
#include "../world/sites.h"
#include "../world/world.h"

static void say(SimState *sim, DreadEvent what, Vec3fx at) { sim_push_event(sim, SIM_EVENT_DREAD, at, (i32)what); }

/* ------------------------------------------------------------- safe ground */

static bool in_settlement(u64 seed, Vec3fx at)
{
    const i32 cx = world_site_cell(at.x), cz = world_site_cell(at.z);
    for (i32 z = cz - 1; z <= cz + 1; ++z) {
        for (i32 x = cx - 1; x <= cx + 1; ++x) {
            const Site site = world_site(seed, x, z);
            if (site_is_settlement(&site) && sim_distance_xz(at, v3fx(site.x, 0, site.z)) <= site.radius) return true;
        }
    }
    return false;
}

bool sim_on_safe_ground(const SimState *sim, Vec3fx at)
{
    if (v3fx_length_xz(v3fx(at.x, 0, at.z)) <= TUNE_DREAD_CAMP_RADIUS) return true;
    if (world_road_distance(sim->world_seed, at.x, at.z) <= ROAD_HALF_WIDTH + TUNE_DREAD_ROADSIDE) return true;
    return in_settlement(sim->world_seed, at);
}

static bool is_hunted(const SimState *sim, const Entity *mage)
{
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind == ENTITY_MOB && e->team == TEAM_MONSTER && e->target_id == mage->id
            && sim_distance_xz(e->pos, mage->pos) <= TUNE_DREAD_FIGHT) return true;
    }
    return false;
}

/* --------------------------------------------------------------- the snares */

/* Roots come up where the mage will be when the warning is over, if they just
 * keep walking. The wood has no body: a stand-in without an id owns them. */
static void lay_snare(SimState *sim)
{
    const Entity *mage = sim_player(sim);
    const u32 years = age_years_lived(sim->tick);
    Entity wood = { 0 };
    wood.damage    = TUNE_SNARE_DAMAGE + (i32)years * TUNE_SNARE_DAMAGE_PER_YEAR;
    wood.target_id = mage->id;
    const Vec3fx step = v3fx(mage->vel.x, 0, mage->vel.z);
    const Vec3fx at = v3fx_add(mage->pos, v3fx_scale(step, FX_INT(hazard_def(HAZARD_SNARE)->arm)));
    if (plots_near(sim->world_seed, at.x, at.z, FX_INT(2)) || at.y < WORLD_WATER_LEVEL) return;
    sim_spawn_hazard(sim, &wood, HAZARD_SNARE, at, mage->yaw);
}

/* ----------------------------------------------------------------- the hunt */

static Vec3fx hunt_place(SimState *sim, Vec3fx from, Angle yaw, fx distance, fx radius)
{
    Vec3fx at = v3fx_add(from, v3fx_scale(sim_forward(yaw), distance));
    world_resolve_circle(sim->world_seed, &at, NULL, radius);
    at.y = sim_ground_at(sim, at.x, at.z);
    return at;
}

/* The den of whoever hunts is where the mage was found: that far their leash
 * reaches, so a mage who runs for it can get away. */
static Entity *spawn_hunter(SimState *sim, MobKind kind, Angle yaw, fx distance)
{
    const Entity *mage = sim_player(sim);
    const u32 mage_id = mage->id;
    const Vec3fx found = mage->pos, at = hunt_place(sim, found, yaw, distance, mob_def(kind)->radius);
    if (plots_near(sim->world_seed, at.x, at.z, FX_INT(2))) return NULL;
    Entity *m = sim_spawn_mob(sim, kind, TEAM_MONSTER, at);
    if (!m) return NULL;
    sim_corrupt_mob(m, sim_land_kind(sim, at));
    m->home      = found;
    m->target_id = mage_id;
    m->ai_state  = AI_CHASE;
    sim_face(m, found);
    return m;
}

static void loose_hunt(SimState *sim)
{
    PlayerState *ps = &sim->player;
    const Vec3fx found = sim_player(sim)->pos;
    ps->dread = TUNE_DREAD_AFTER_HUNT;
    if (sim_on_safe_ground(sim, found)) { say(sim, DREAD_EVENT_SHAKEN, found); return; }

    const u32 stage = sim_stage_at(sim, found), years = age_years_lived(sim->tick);
    const MobKind kind = stage > 0 ? MOB_GRAVE_HOUND : MOB_WOLF;
    const u32 pack = PG_MIN(TUNE_HUNT_PACK + years / TUNE_HUNT_YEARS_PER_WOLF, TUNE_HUNT_PACK_MAX);
    for (u32 i = 0; i < pack; ++i) {       /* a loose line, so that they close in from the sides */
        const i32 spread = ((i32)i * 2 - (i32)(pack - 1u)) * TUNE_HUNT_SPREAD;
        spawn_hunter(sim, kind, (Angle)(ps->hunt_yaw + spread), TUNE_HUNT_DISTANCE);
    }
    say(sim, DREAD_EVENT_HUNT, found);

    if (world_gloom(sim->world_seed, found.x, found.z) < TUNE_STILLWALKER_GLOOM) return;
    const Entity *still = spawn_hunter(sim, MOB_STILLWALKER, (Angle)(sim->camera_yaw + ANGLE_FULL_TURN / 2), TUNE_STILLWALKER_DISTANCE);
    if (still) say(sim, DREAD_EVENT_STILLWALKER, still->pos);
}

static void take_scent(SimState *sim)
{
    PlayerState *ps = &sim->player;
    const Entity *mage = sim_player(sim);
    const i32 turn = rng_range(&sim->spawn_rng, -TUNE_HUNT_TURN, TUNE_HUNT_TURN);   /* anywhere but ahead */
    ps->hunt_yaw   = (Angle)(sim->camera_yaw + ANGLE_FULL_TURN / 2 + turn);
    ps->hunt_ticks = TUNE_HUNT_WARNING_TICKS;
    say(sim, DREAD_EVENT_SCENT, hunt_place(sim, mage->pos, ps->hunt_yaw, TUNE_HUNT_DISTANCE, 0));
}

/* ---------------------------------------------------------------- the dread */

/* What one look around (every TUNE_DREAD_PERIOD ticks) adds to the dread. */
static i32 dread_step(const SimState *sim, const Entity *mage)
{
    if (sim_on_safe_ground(sim, mage->pos)) return -TUNE_DREAD_EASE;
    const fx dark = world_gloom(sim->world_seed, mage->pos.x, mage->pos.z) - TUNE_DREAD_GLOOM;
    if (dark <= 0) return -TUNE_DREAD_EASE_WOODS;
    if (is_hunted(sim, mage)) return 0;     /* a fight is enough */
    const i32 grow = TUNE_DREAD_GROW + fx_to_int(fx_mul(fx_div(dark, FX_ONE - TUNE_DREAD_GLOOM), FX_INT(TUNE_DREAD_GROW_BLACK)));
    return grow * (100 + (i32)sim_stage_at(sim, mage->pos) * TUNE_DREAD_PER_STAGE) / 100;
}

static void update_mage(SimState *sim)
{
    PlayerState *ps = &sim->player;
    const Entity *mage = sim_player(sim);
    if (ps->hunt_ticks > 0) {
        if (--ps->hunt_ticks == 0) loose_hunt(sim);
        return;
    }
    if (ps->snare_ticks > 0) ps->snare_ticks--;
    if ((sim->tick + sim->active_player * 7u) % TUNE_DREAD_PERIOD != 0) return;

    const i32 step = dread_step(sim, mage);
    ps->dread = (u16)PG_CLAMP((i32)ps->dread + step, 0, DREAD_FULL);
    if (ps->dread >= DREAD_FULL) { take_scent(sim); return; }

    /* a little below each threshold before it can be crossed again */
    if (ps->dread_stage == DREAD_STAGE_CALM && ps->dread >= DREAD_NOTICED) {
        ps->dread_stage = DREAD_STAGE_NOTICED;
        say(sim, DREAD_EVENT_NOTICED, mage->pos);
    } else if (ps->dread_stage == DREAD_STAGE_NOTICED && ps->dread >= DREAD_STIRRED) {
        ps->dread_stage = DREAD_STAGE_STIRRED;
        ps->snare_ticks = TUNE_SNARE_FIRST_TICKS;
        say(sim, DREAD_EVENT_STIRRED, mage->pos);
    } else if (ps->dread < DREAD_NOTICED - TUNE_DREAD_SLACK) {
        ps->dread_stage = DREAD_STAGE_CALM;
    } else if (ps->dread_stage == DREAD_STAGE_STIRRED && ps->dread < DREAD_STIRRED - TUNE_DREAD_SLACK) {
        ps->dread_stage = DREAD_STAGE_NOTICED;
    }
    if (ps->dread_stage == DREAD_STAGE_STIRRED && step > 0 && ps->snare_ticks == 0) {
        lay_snare(sim);
        ps->snare_ticks = TUNE_SNARE_GAP_TICKS;
        ps->snare_ticks += (u32)rng_range(&sim->spawn_rng, 0, TUNE_SNARE_GAP_SPREAD);
    }
}

void sim_update_dread(SimState *sim)
{
    const u32 before = sim->active_player;
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        sim_select_player(sim, seat);
        if (sim_player_alive(sim)) update_mage(sim);
    }
    sim_select_player(sim, before);
}

void sim_ease_dread(SimState *sim, u32 by)
{
    PlayerState *ps = &sim->player;
    ps->dread = (u16)(ps->dread > by ? ps->dread - by : 0u);
}

/* -------------------------------------------------------------- Stillwalker */

/* Does anyone look at it? The camera hangs behind the mage, so its picture is
 * what counts, not the way the mage faces; but what stands at the mage's back,
 * between them and the camera, they do not see. Trees in between do not matter. */
static bool is_watched(const SimState *sim, Vec3fx at)
{
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        if (!sim_seat_alive(sim, seat)) continue;
        const Vec3fx view = sim_forward(sim_seat_view(sim, seat).camera_yaw);
        const Vec3fx mage = sim_seat_entity(sim, seat)->pos;
        if (v3fx_dot(v3fx(at.x - mage.x, 0, at.z - mage.z), view) <= 0) continue;
        const Vec3fx eye = v3fx_sub(mage, v3fx_scale(view, TUNE_CAMERA_DISTANCE));
        const Vec3fx to = v3fx(at.x - eye.x, 0, at.z - eye.z);
        if (v3fx_length_xz(to) > TUNE_STILLWALKER_SIGHT) continue;
        if (v3fx_dot(v3fx_normalize_xz(to), view) > fx_cos((Angle)TUNE_STILLWALKER_CONE)) return true;
    }
    return false;
}

/* boss_phase is its StillwalkerState, boss_cooldown the ticks it has been
 * stared at. A blow it has begun is not stopped by a glance. */
bool sim_stillwalker_held(SimState *sim, Entity *m)
{
    if (m->ai_state == AI_WINDUP || m->ai_state == AI_RECOVER) { m->boss_phase = STILLWALKER_LOOSE; return false; }
    const u8 before = m->boss_phase;
    if (!is_watched(sim, m->pos)) {
        m->boss_phase = STILLWALKER_LOOSE;
        if (m->boss_cooldown > 0) m->boss_cooldown--;
        return false;
    }
    if (++m->boss_cooldown >= TUNE_STILLWALKER_PATIENCE + TUNE_STILLWALKER_RESTLESS) m->boss_cooldown = 0;
    m->boss_phase = m->boss_cooldown < TUNE_STILLWALKER_PATIENCE ? STILLWALKER_HELD : STILLWALKER_RESTLESS;
    if (m->boss_phase != before) say(sim, m->boss_phase == STILLWALKER_HELD ? DREAD_EVENT_HELD : DREAD_EVENT_RESTLESS, m->pos);
    return m->boss_phase == STILLWALKER_HELD;
}

/* Standing still it is wood, and only fire gets through the bark. */
i32 sim_stillwalker_bark(const Entity *m, Hit hit, i32 amount)
{
    if (m->mob_kind != MOB_STILLWALKER || m->boss_phase != STILLWALKER_HELD || hit.type == DAMAGE_FIRE) return amount;
    return PG_MAX(amount * TUNE_STILLWALKER_BARK / 100, 1);
}
