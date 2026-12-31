/* Tests for the forest's malice: dread, snares, hunts and the Stillwalker.
 * Run: ctest, or the polygame_dread_tests executable directly. */
#include "../src/sim/sim_internal.h"   /* white-box: hits and spawns directly */
#include "../src/sim/tuning.h"
#include "../src/world/world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); g_failures++; } \
} while (0)

static void step_n(SimState *s, SimInput in, u32 n)
{
    SimInput all[SIM_MAX_PLAYERS] = { in };
    for (u32 i = 0; i < n; ++i) sim_step(s, all);
}

static void clear(SimState *s)
{
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind != ENTITY_PLAYER) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
    sim_remove_flagged(s);
}

/* A mage alone in the black woods, far from any road. */
static SimState *new_wood(u64 seed, u32 players)
{
    SimState *s = malloc(sizeof *s);
    if (!s) abort();
    sim_init_party(s, seed, CAMPAIGN_STAGE_CRYPT, players);
    s->next_spawn_tick = UINT32_MAX;
    clear(s);
    for (i32 r = 80; r < 1200; r += 15) for (i32 k = 0; k < 32; ++k) {
        const Vec3fx way = sim_forward((Angle)(k * 2048));
        Vec3fx at = v3fx(way.x * r, 0, way.z * r);
        at.y = sim_ground_at(s, at.x, at.z);
        if (world_gloom(seed, at.x, at.z) < FX_RATIO(80, 100) || at.y < WORLD_WATER_LEVEL + FX_ONE || sim_on_safe_ground(s, at)) continue;
        world_resolve_circle(seed, &at, NULL, FX_ONE);
        for (u32 seat = 0; seat < players; ++seat) s->entities[seat].pos = at;
        step_n(s, (SimInput){ 0 }, 30);
        clear(s);
        return s;
    }
    fprintf(stderr, "seed %u has no black wood\n", (unsigned)seed);
    exit(1);
}

static u32 count(const SimState *s, EntityKind kind, u32 what)
{
    u32 n = 0;
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind == kind && (kind == ENTITY_HAZARD ? e->spell : e->mob_kind) == what) ++n;
    }
    return n;
}

static u32 events(const SimState *s, u32 since, DreadEvent what)
{
    u32 n = 0;
    for (u32 i = since; i < s->event_count; ++i) {
        const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
        if (ev->type == SIM_EVENT_DREAD && ev->amount == (i32)what) ++n;
    }
    return n;
}

static void test_dread_grows_and_sinks(void)
{
    SimState *s = new_wood(11, 1);
    s->player.dread = 0;
    const u32 before = s->event_count;
    step_n(s, (SimInput){ 0 }, 60 * 30);
    CHECK(s->player.dread > DREAD_NOTICED);
    CHECK(s->player.dread_stage >= DREAD_STAGE_NOTICED);
    CHECK(events(s, before, DREAD_EVENT_NOTICED) == 1);

    s->entities[0].pos = v3fx(FX_INT(3), sim_ground_at(s, FX_INT(3), FX_INT(3)), FX_INT(3));
    CHECK(sim_on_safe_ground(s, s->entities[0].pos));
    step_n(s, (SimInput){ 0 }, 60 * 13);
    CHECK(s->player.dread == 0 && s->player.dread_stage == DREAD_STAGE_CALM);
    free(s);
}

/* A slain monster eases it, a fight close by holds it. */
static void test_dread_and_fights(void)
{
    SimState *s = new_wood(11, 1);
    s->player.dread = 500;
    Vec3fx at = s->entities[0].pos;
    at.z += FX_INT(6);
    Entity *m = sim_spawn_mob(s, MOB_TROLL, TEAM_MONSTER, at);
    m->target_id = s->entities[0].id;
    m->ai_state = AI_CHASE;
    m->freeze_ticks = 60 * 6;
    step_n(s, (SimInput){ 0 }, 60 * 5);
    CHECK(s->player.dread == 500);
    s->player.dread = 500;
    sim_ease_dread(s, TUNE_DREAD_KILL);
    CHECK(s->player.dread == 500 - TUNE_DREAD_KILL);
    sim_ease_dread(s, 10000);
    CHECK(s->player.dread == 0);
    free(s);
}

/* The roots warn for a second, hurt and hold who stays, and miss who jumps or
 * leaves the circle. */
static void test_snare(void)
{
    for (int way = 0; way < 3; ++way) {      /* 0 stays, 1 jumps, 2 walks off */
        SimState *s = new_wood(11, 1);
        s->player.dread = DREAD_STIRRED + 50;
        s->player.dread_stage = DREAD_STAGE_STIRRED;
        s->player.snare_ticks = 1;
        u32 t = 0;
        while (!count(s, ENTITY_HAZARD, HAZARD_SNARE) && t++ < 200) step_n(s, (SimInput){ 0 }, 1);
        CHECK(count(s, ENTITY_HAZARD, HAZARD_SNARE) == 1);
        const i32 health = s->entities[0].health;
        u32 held = 0;
        for (u32 k = 0; k < 75; ++k) {
            SimInput in = { 0 };
            if (way == 1 && k == 48) in.buttons = BUTTON_JUMP;
            if (way == 2) in.move_z = SIM_INPUT_AXIS_MAX;
            step_n(s, in, 1);
            if (k < 50) CHECK(s->entities[0].health >= health);
            held = PG_MAX(held, (u32)s->player.held_ticks);
        }
        if (way == 0) CHECK(s->entities[0].health < health && held > 20);
        else          CHECK(s->entities[0].health >= health && held == 0);
        free(s);
    }
}

static void test_hunt(void)
{
    for (int safe = 0; safe < 2; ++safe) {
        SimState *s = new_wood(11, 1);
        s->player.dread = DREAD_FULL - 1;
        const u32 before = s->event_count;
        step_n(s, (SimInput){ 0 }, TUNE_DREAD_PERIOD);
        CHECK(events(s, before, DREAD_EVENT_SCENT) == 1);
        CHECK(s->player.hunt_ticks > TUNE_HUNT_WARNING_TICKS - TUNE_DREAD_PERIOD - 1u);
        CHECK(count(s, ENTITY_MOB, MOB_WOLF) == 0);
        clear(s);
        if (safe) s->entities[0].pos = v3fx(FX_INT(3), sim_ground_at(s, FX_INT(3), FX_INT(3)), FX_INT(3));
        step_n(s, (SimInput){ 0 }, s->player.hunt_ticks);
        CHECK(events(s, before, DREAD_EVENT_SHAKEN) == (u32)safe);
        CHECK(events(s, before, DREAD_EVENT_HUNT) == (u32)!safe);
        CHECK(count(s, ENTITY_MOB, MOB_WOLF) == (safe ? 0u : TUNE_HUNT_PACK));
        CHECK(s->player.dread < DREAD_NOTICED);
        for (u32 i = 0; i < s->entity_count; ++i) {      /* never out of thin air beside the mage */
            const Entity *e = &s->entities[i];
            if (e->kind == ENTITY_MOB && !safe) CHECK(sim_distance_xz(e->pos, s->entities[0].pos) > FX_INT(20));
        }
        free(s);
    }
}

static Entity *spawn_still(SimState *s, bool in_sight)
{
    const Angle yaw = (Angle)(s->camera_yaw + (in_sight ? 0 : ANGLE_FULL_TURN / 2));
    Vec3fx at = v3fx_add(s->entities[0].pos, v3fx_scale(sim_forward(yaw), FX_INT(14)));
    at.y = sim_ground_at(s, at.x, at.z);
    Entity *m = sim_spawn_mob(s, MOB_STILLWALKER, TEAM_MONSTER, at);
    m->target_id = s->entities[0].id;
    m->ai_state = AI_CHASE;
    return m;
}

static void test_stillwalker(void)
{
    SimState *s = new_wood(11, 1);
    u32 id = spawn_still(s, true)->id;
    step_n(s, (SimInput){ 0 }, 2);
    const Vec3fx was = sim_find_entity(s, id)->pos;
    step_n(s, (SimInput){ 0 }, TUNE_STILLWALKER_PATIENCE - 20u);
    Entity *m = sim_find_entity(s, id);
    CHECK(m->boss_phase == STILLWALKER_HELD);
    CHECK(sim_distance_xz(was, m->pos) < FX_RATIO(1, 10));

    /* held it is bark: fire gets through, the rest hardly */
    CHECK(sim_stillwalker_bark(m, (Hit){ .type = DAMAGE_PHYSICAL }, 100) == TUNE_STILLWALKER_BARK);
    CHECK(sim_stillwalker_bark(m, (Hit){ .type = DAMAGE_FIRE }, 100) == 100);

    /* stared at for too long it walks all the same */
    step_n(s, (SimInput){ 0 }, 60);
    m = sim_find_entity(s, id);
    CHECK(m->boss_phase == STILLWALKER_RESTLESS);
    CHECK(sim_stillwalker_bark(m, (Hit){ .type = DAMAGE_PHYSICAL }, 100) == 100);
    CHECK(sim_distance_xz(was, m->pos) > FX_RATIO(5, 10));
    clear(s);

    /* unseen it comes close and strikes */
    id = spawn_still(s, false)->id;
    const i32 health = s->entities[0].health;
    step_n(s, (SimInput){ 0 }, 60 * 6);
    m = sim_find_entity(s, id);
    CHECK(m && sim_distance_xz(m->pos, s->entities[0].pos) < FX_INT(4));
    CHECK(s->entities[0].health < health);
    free(s);
}

/* Each mage has a dread of their own, and a run plays back the same. */
static void test_party_and_replay(void)
{
    SimState *a = new_wood(23, 2), *b = new_wood(23, 2);
    a->entities[1].pos = b->entities[1].pos = v3fx(FX_INT(3), sim_ground_at(a, FX_INT(3), FX_INT(3)), FX_INT(3));
    Rng rng;
    rng_seed(&rng, 3, 5);
    for (u32 t = 0; t < 60 * 60; ++t) {
        SimInput in[SIM_MAX_PLAYERS] = { 0 };
        in[0].move_z = (i8)rng_range(&rng, -60, 60);
        in[0].yaw_delta = (i16)rng_range(&rng, -200, 200);
        a->entities[0].health = a->entities[0].max_health;
        b->entities[0].health = b->entities[0].max_health;
        sim_step(a, in);
        sim_step(b, in);
    }
    CHECK(sim_hash(a) == sim_hash(b));
    CHECK(events(a, 0, DREAD_EVENT_NOTICED) + events(a, 0, DREAD_EVENT_SCENT) + a->player.dread > 0);
    CHECK(sim_seat(a, 1)->dread == 0);
    free(a);
    free(b);
}

int main(void)
{
    test_dread_grows_and_sinks();
    test_dread_and_fights();
    test_snare();
    test_hunt();
    test_stillwalker();
    test_party_and_replay();
    if (g_failures) { fprintf(stderr, "%d checks failed\n", g_failures); return 1; }
    printf("all dread tests passed\n");
    return 0;
}
