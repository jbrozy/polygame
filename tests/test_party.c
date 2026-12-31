/* Tests for several mages in one run (sim/party.h).
 * Run: ctest, or the polygame_party_tests executable directly. */
#include "../src/sim/sim_internal.h"   /* white-box: hits and spawns directly */
#include "../src/sim/tuning.h"
#include "../src/world/world.h"
#include "../src/world/sites.h"
#include "../src/world/scar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); g_failures++; } \
} while (0)

static SimState *new_party(u64 seed, u32 players)
{
    SimState *s = malloc(sizeof *s);
    if (!s) abort();
    sim_init_party(s, seed, CAMPAIGN_STAGE_CRYPT, players);
    return s;
}

static void idle_ticks(SimState *s, u32 ticks)
{
    SimInput none[SIM_MAX_PLAYERS] = { 0 };
    for (u32 t = 0; t < ticks; ++t) sim_step(s, none);
}

static void random_inputs(Rng *r, u32 tick, SimInput in[SIM_MAX_PLAYERS])
{
    for (u32 p = 0; p < SIM_MAX_PLAYERS; ++p) {
        in[p].command = CMD_NONE;
        if (tick % 11u == p) {
            in[p].move_x    = (i8)rng_range(r, -127, 127);
            in[p].move_z    = (i8)rng_range(r, -40, 127);
            in[p].yaw_delta = (i16)rng_range(r, -400, 400);
            in[p].buttons   = (u16)rng_next(r);
        }
        if (tick % 60u == 5u + p) {
            in[p].command     = (u8)rng_range(r, CMD_NONE, CMD_CHOOSE_PERK);
            in[p].command_arg = (u8)rng_next(r);
        }
    }
}

/* ----------------------------------------------------------------- lockstep */

/* Every PC in a party selects its own seat after each tick. That must never
 * show in the outcome. */
static void test_the_active_seat_does_not_matter(void)
{
    for (u32 players = 2; players <= SIM_MAX_PLAYERS; ++players) {
        SimState *a = new_party(77 + players, players), *b = new_party(77 + players, players);
        Rng r;
        rng_seed(&r, players, 1);
        SimInput in[SIM_MAX_PLAYERS] = { 0 };
        for (u32 t = 0; t < 6000; ++t) {
            random_inputs(&r, t, in);
            sim_step(a, in);
            sim_step(b, in);
            sim_select_player(b, t % players);
            if (t % 20 == 0 && sim_hash(a) != sim_hash(b)) { CHECK(!"seats out of sync"); break; }
        }
        CHECK(sim_hash(a) == sim_hash(b));
        for (u32 p = 0; p < players; ++p) {
            CHECK(a->entities[p].kind == ENTITY_PLAYER);
            CHECK(a->entities[p].seat == p);
            CHECK(sim_seat(a, p)->entity_index == p);
        }
        free(a); free(b);
    }
}

static void test_the_hash_sees_every_mage(void)
{
    SimState *s = new_party(5, 3);
    u64 before = sim_hash(s);
    sim_seat_mut(s, 2)->gold++;
    CHECK(sim_hash(s) != before);
    sim_seat_mut(s, 2)->gold--;
    CHECK(sim_hash(s) == before);
    s->parked[1].camera_yaw++;
    CHECK(sim_hash(s) != before);
    free(s);
}

static void test_everyone_plays_their_own_input(void)
{
    SimState *s = new_party(9, 2);
    Vec3fx a = s->entities[0].pos, b = s->entities[1].pos;
    SimInput in[2] = { { 0 }, { .move_z = SIM_INPUT_AXIS_MAX, .buttons = BUTTON_PRIMARY } };
    bool bolt = false;
    for (u32 t = 0; t < 30; ++t) {
        sim_step(s, in);
        for (u32 i = 0; i < s->entity_count; ++i)
            if (s->entities[i].kind == ENTITY_PROJECTILE) { bolt = true; CHECK(s->entities[i].seat == 1); }
    }
    CHECK(bolt);
    CHECK(sim_distance_xz(s->entities[0].pos, a) == 0);
    CHECK(sim_distance_xz(s->entities[1].pos, b) > FX_ONE);
    free(s);
}

/* Two mages read the notice board, and one of them steps back. */
static void test_everyone_speaks_for_themselves(void)
{
    SimState *s = new_party(4, 2);
    /* everybody is awake where a mage comes by */
    Site site;
    CHECK(village_nearest_to_start(s->world_seed, &site));
    for (u32 p = 0; p < 2; ++p) s->entities[p].pos = v3fx(site.x, sim_ground_at(s, site.x, site.z), site.z);
    s->tick -= s->tick % 30;
    village_update(s, s->event_count);
    VillageState *v = &s->villages.slot[0];
    CHECK(village_lives(v) && v->awake && v->count > 5);
    fx bx, bz;
    Angle yaw;
    village_board_at(s, v, &bx, &bz, &yaw);
    for (u32 p = 0; p < 2; ++p) s->entities[p].pos = v3fx(bx + (fx)p * FX_RATIO(5, 10), sim_ground_at(s, bx, bz), bz + FX_ONE);
    SimInput in[2] = { { .command = CMD_VILLAGER, .command_arg = cmd_villager_arg(VILLAGE_OP_BOARD, 0) },
                       { .command = CMD_VILLAGER, .command_arg = cmd_villager_arg(VILLAGE_OP_BOARD, 0) } };
    sim_step(s, in);
    CHECK(v->speaks_with[0] == VILLAGE_BOARD && v->speaks_with[1] == VILLAGE_BOARD);
    in[0].command = CMD_NONE;
    in[1].command_arg = cmd_villager_arg(VILLAGE_OP_LEAVE, 0);
    sim_step(s, in);
    CHECK(v->speaks_with[0] == VILLAGE_BOARD && v->speaks_with[1] == VILLAGE_NOBODY);
    free(s);
}

/* ------------------------------------------------------------------- fights */

static Entity *spawn_near(SimState *s, u32 seat, MobKind kind, fx metres)
{
    Vec3fx at = s->entities[seat].pos;
    at.x += metres;
    return sim_spawn_mob(s, kind, TEAM_MONSTER, at);
}

static Hit kill_hit(u32 seat) { return (Hit){ 1000000, 0, TEAM_PLAYER, DAMAGE_PHYSICAL, 100, 0, 0, (u8)seat }; }

static void test_kills_and_their_rewards(void)
{
    SimState *s = new_party(3, 3);
    for (u32 p = 3; p-- > 0;) { sim_select_player(s, p); s->player.gold = 0; }
    Entity *m = spawn_near(s, 0, MOB_CRYPT_LORD, FX_INT(3));
    sim_apply_damage(s, m, kill_hit(1));
    CHECK(s->active_player == 0);
    CHECK(sim_seat(s, 0)->kills == 0 && sim_seat(s, 1)->kills == 1);
    CHECK(sim_seat(s, 0)->damage_dealt == 0 && sim_seat(s, 1)->damage_dealt > 0);
    for (u32 p = 0; p < 3; ++p) {
        CHECK(sim_seat(s, p)->sigils == 1);
        CHECK(sim_seat(s, p)->crypt_lords_slain == 1);
        CHECK(sim_seat(s, p)->spell_pages == 1);
    }
    sim_apply_damage(s, spawn_near(s, 0, MOB_TROLL, FX_INT(4)), kill_hit(2));
    for (u32 p = 0; p < 3; ++p) CHECK(sim_seat(s, p)->gold > 0);
    free(s);
}

static void test_monsters_go_for_the_nearest(void)
{
    SimState *s = new_party(4, 2);
    s->entities[1].pos.x += FX_INT(30);
    s->entities[1].pos.y = sim_ground_at(s, s->entities[1].pos.x, s->entities[1].pos.z);
    Entity *m = spawn_near(s, 1, MOB_GHOUL, FX_INT(3));
    u32 id = m->id;
    idle_ticks(s, 5);
    m = sim_find_entity(s, id);
    CHECK(m && m->target_id == s->entities[1].id);
    idle_ticks(s, 240);
    CHECK(s->entities[1].health < s->entities[1].max_health);
    CHECK(s->entities[0].health == s->entities[0].max_health);
    free(s);
}

static void test_more_mages_tougher_monsters(void)
{
    SimState *one = new_party(4, 1), *four = new_party(4, 4);
    i32 alone = spawn_near(one, 0, MOB_TROLL, FX_INT(5))->max_health;
    i32 party = spawn_near(four, 0, MOB_TROLL, FX_INT(5))->max_health;
    CHECK(party == alone * (100 + 3 * PARTY_HEALTH_PER_MAGE) / 100);
    free(one); free(four);
}

/* ------------------------------------------------------- fallen and raised */

static void slay(SimState *s, u32 seat)
{
    s->entities[seat].flags |= ENTITY_FLAG_DAMAGEABLE;
    sim_apply_damage(s, &s->entities[seat], (Hit){ 1000000, 0, TEAM_MONSTER, DAMAGE_PHYSICAL, 100, 0, 0, 0 });
    CHECK(s->entities[seat].health == 0);
}

static void test_a_companion_raises_the_fallen(void)
{
    SimState *s = new_party(6, 2);
    s->entities[1].pos.x += FX_INT(10);
    slay(s, 1);
    CHECK(sim_party_alive(s));
    idle_ticks(s, PARTY_REVIVE_TICKS + 5);
    CHECK(s->entities[1].health == 0);              /* too far away */
    s->entities[0].pos = s->entities[1].pos;
    idle_ticks(s, PARTY_REVIVE_TICKS - 1);
    CHECK(s->entities[1].health == 0);
    idle_ticks(s, 2);
    CHECK(s->entities[1].health > 0 && s->entities[1].health < s->entities[1].max_health);
    CHECK(s->entities[1].flags & ENTITY_FLAG_DAMAGEABLE);

    slay(s, 0);
    slay(s, 1);
    CHECK(!sim_party_alive(s));
    idle_ticks(s, PARTY_REVIVE_TICKS * 2);
    CHECK(!sim_party_alive(s));                     /* nobody left to help */
    free(s);
}

/* ------------------------------------------------------------------- crypts */

static Site find_crypt(u64 world_seed)
{
    for (i32 r = 1; r < 12; ++r)
        for (i32 z = -r; z <= r; ++z)
            for (i32 x = -r; x <= r; ++x) {
                Site s = world_site(world_seed, x, z);
                if (s.kind == SITE_CRYPT) return s;
            }
    abort();
}

static void put(SimState *s, u32 seat, Vec3fx at)
{
    s->entities[seat].pos = v3fx(at.x, sim_ground_at(s, at.x, at.z), at.z);
    s->entities[seat].health = s->entities[seat].max_health;
}

static void sweep_monsters(SimState *s)
{
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind == ENTITY_MOB) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
    sim_remove_flagged(s);
}

static void test_the_party_goes_down_together(void)
{
    SimState *s = new_party(8, 2);
    Site crypt = find_crypt(s->world_seed);
    Vec3fx stairs = world_crypt_stairs(&crypt);
    put(s, 0, stairs);
    idle_ticks(s, 1);                               /* the guardians rise */
    sweep_monsters(s);
    put(s, 0, stairs);
    idle_ticks(s, 1);
    CHECK(!s->dungeon.active);                      /* the other one is far away */
    CHECK(sim_party_waiting(s));

    put(s, 1, v3fx_add(stairs, v3fx(FX_INT(5), 0, 0)));
    put(s, 0, stairs);
    idle_ticks(s, 1);
    CHECK(s->dungeon.active && !sim_party_waiting(s));
    CHECK(sim_distance_xz(s->entities[0].pos, s->entities[1].pos) < FX_INT(3));
    sweep_monsters(s);
    idle_ticks(s, 60);
    CHECK(s->dungeon.active);                       /* arriving beside the stairs does not lead back */

    /* one on the stairs, one deep inside: they wait, then all go */
    s->entities[1].pos = dungeon_room_centre(&s->dungeon.map, s->dungeon.map.boss_room);
    const DungeonRoom *room = &s->dungeon.map.rooms[0];
    Vec3fx up = { 0 };
    for (i32 z = room->z; z < room->z + room->h; ++z)
        for (i32 x = room->x; x < room->x + room->w; ++x)
            if (dungeon_tile(&s->dungeon.map, x, z) == TILE_STAIRS) up = dungeon_tile_centre(&s->dungeon.map, x, z);
    s->entities[0].pos = up;
    idle_ticks(s, PARTY_GATHER_TICKS / 2);
    CHECK(s->dungeon.active && sim_party_waiting(s));
    idle_ticks(s, PARTY_GATHER_TICKS / 2 + 2);
    CHECK(!s->dungeon.active);
    CHECK(sim_distance_xz(s->entities[0].pos, s->entities[1].pos) < FX_INT(3));
    free(s);
}

/* A scar's pulse burns every mage who stands on a vein, each once, and the
 * hash still agrees whoever's seat is looked through. */
static void test_a_scar_burns_everyone_on_it(void)
{
    SimState *a = new_party(91, 2), *b = new_party(91, 2);
    SimState *both[2] = { a, b };
    for (int n = 0; n < 2; ++n) {
        SimState *s = both[n];
        s->next_spawn_tick = s->next_world_event_tick = UINT32_MAX;
        sim_add_scar(s, 3, v3fx(FX_INT(300), 0, FX_INT(-200)));
        s->changes.item[0].since = 0;
        s->tick = SCAR_GROW_TICKS + SCAR_PULSE_PERIOD - 1u;
    }
    const ScarTree *tree = scar_tree(a->world_seed, &a->changes.item[0]);
    CHECK(tree->count > 100);
    SimInput none[SIM_MAX_PLAYERS] = { 0 };
    i32 health[2] = { sim_seat_entity(a, 0)->health, sim_seat_entity(a, 1)->health };
    u32 hits[2] = { 0, 0 };
    for (u32 t = 0; t < SCAR_PULSE_PERIOD; ++t) {
        for (int n = 0; n < 2; ++n) {
            for (u32 p = 0; p < 2; ++p) {
                const ScarVein *v = &tree->vein[20u + 40u * p];
                both[n]->entities[p].pos.x = a->changes.item[0].x + v->x1;
                both[n]->entities[p].pos.z = a->changes.item[0].z + v->z1;
            }
            sim_step(both[n], none);
        }
        sim_select_player(b, t % 2u);
        CHECK(sim_hash(a) == sim_hash(b));
        for (u32 p = 0; p < 2; ++p) {
            if (sim_seat_entity(a, p)->health < health[p]) hits[p]++;
            health[p] = sim_seat_entity(a, p)->health;
        }
    }
    CHECK(hits[0] == 1 && hits[1] == 1);
    free(a); free(b);
}

int main(void)
{
    test_the_active_seat_does_not_matter();
    test_the_hash_sees_every_mage();
    test_everyone_plays_their_own_input();
    test_everyone_speaks_for_themselves();
    test_kills_and_their_rewards();
    test_monsters_go_for_the_nearest();
    test_more_mages_tougher_monsters();
    test_a_companion_raises_the_fallen();
    test_the_party_goes_down_together();
    test_a_scar_burns_everyone_on_it();
    if (g_failures) { fprintf(stderr, "%d check(s) failed\n", g_failures); return 1; }
    printf("all party tests passed\n");
    return 0;
}
