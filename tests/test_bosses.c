/* The boss fights: every boss has moves of its own, and every move keeps the
 * rules of sim_bosses.c. No window, no Raylib. */
#include "../src/sim/sim.h"
#include "../src/sim/sim_internal.h"
#include "../src/sim/tuning.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;
#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); g_failures++; } \
} while (0)
#define CHECK_MOVE(cond, move) do { \
    if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed for %s: %s\n", __FILE__, __LINE__, boss_move_def(move)->name, #cond); g_failures++; } \
} while (0)

static const MobKind BOSSES[] = { MOB_CRYPT_LORD, MOB_HOLLOW_KING, MOB_WATER_SNAKE, MOB_ROT_MOTHER, MOB_STORM_CRONE, MOB_ELDER_TROLL };
enum { BOSS_COUNT = sizeof BOSSES / sizeof *BOSSES };
#define PLENTY 100000000

/* An empty field, a mage, and one boss ahead. */
static i32 g_hurt;
static SimState *new_fight(u64 seed, MobKind kind, fx distance, Entity **boss)
{
    SimState *s = malloc(sizeof *s);
    sim_init(s, seed);
    s->next_spawn_tick = UINT32_MAX;
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind != ENTITY_PLAYER) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
    sim_step(s, &(SimInput){ 0 });
    Entity *p = &s->entities[s->player.entity_index];
    g_hurt = 0;
    *boss = sim_spawn_mob(s, kind, TEAM_MONSTER, v3fx(p->pos.x, p->pos.y, p->pos.z + distance));
    (*boss)->yaw = ANGLE_DEGREES(180);
    (*boss)->target_id = p->id;
    (*boss)->ai_state = AI_CHASE;
    return s;
}

/* The next move the boss makes by itself is far off. */
static void force_move(SimState *s, Entity *m, BossMove move, u32 phase)
{
    m->boss_cooldown = 10000;
    sim_boss_force(s, m, move, phase);
}

static Entity *mage(SimState *s) { return &s->entities[s->player.entity_index]; }

/* Steps, and adds up what the mage loses; they start every tick whole. */
static void step(SimState *s, SimInput in, u32 n)
{
    while (n--) {
        const i32 whole = mage(s)->health = mage(s)->max_health;
        sim_step(s, &in);
        g_hurt += whole - PG_MIN(mage(s)->health, whole);
    }
}

static u32 count_hazards(const SimState *s, HazardKind kind)
{
    u32 n = 0;
    for (u32 i = 0; i < s->entity_count; ++i)
        n += s->entities[i].kind == ENTITY_HAZARD && (kind == HAZARD_NONE || s->entities[i].spell == kind);
    return n;
}

static Entity *first_hazard(SimState *s, HazardKind kind)
{
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind == ENTITY_HAZARD && s->entities[i].spell == kind) return &s->entities[i];
    return NULL;
}

static u32 last_phase(MobKind boss) { return boss_temper(boss)->third_phase ? 2u : 1u; }

static void test_every_boss_has_its_own_moves(void)
{
    for (int b = 0; b < BOSS_COUNT; ++b) {
        int own = 0, at_once = 0;
        for (int k = BOSS_MOVE_PHASE + 1; k < BOSS_MOVE_COUNT; ++k) {
            const BossMoveDef *d = boss_move_def((BossMove)k);
            if (d->boss != BOSSES[b]) continue;
            own++;
            at_once += d->min_phase == 0;
            CHECK_MOVE(d->min_phase <= last_phase(BOSSES[b]), k);
            CHECK_MOVE(d->near_weight + d->far_weight > 0, k);
            for (int p = 0; p < BOSS_PHASES; ++p) CHECK_MOVE(d->windup[p] > boss_temper(BOSSES[b])->aim_lock, k);
        }
        CHECK(own >= 5);
        CHECK(at_once >= 3);
        CHECK(boss_move_def((BossMove)boss_temper(BOSSES[b])->basic)->boss == BOSSES[b]);
    }
    for (int k = BOSS_MOVE_PHASE + 1; k < BOSS_MOVE_COUNT; ++k) {
        CHECK_MOVE(boss_move_def((BossMove)k)->boss != MOB_NONE, k);
        CHECK(boss_move_def((BossMove)k)->name[0] != 0);
        for (int j = k + 1; j < BOSS_MOVE_COUNT; ++j)
            CHECK_MOVE(strcmp(boss_move_def((BossMove)j)->name, boss_move_def((BossMove)k)->name) != 0, k);
    }
}

/* A long fight in every phase: the boss shows everything it has, nothing of
 * another boss, and its arena never clutters. */
static void test_long_fights(void)
{
    u8 hazard_owner[HAZARD_KIND_COUNT] = { 0 };
    for (int b = 0; b < BOSS_COUNT; ++b) {
        u32 used[BOSS_MOVE_COUNT] = { 0 }, most = 0;
        for (u32 phase = 0; phase <= last_phase(BOSSES[b]); ++phase) {
            Entity *m;
            SimState *s = new_fight(900 + phase, BOSSES[b], FX_INT(9), &m);
            const u32 id = m->id;
            sim_boss_force(s, m, (BossMove)boss_temper(BOSSES[b])->basic, phase);
            const i32 health = m->health;
            Rng rng;
            rng_seed(&rng, 5 + phase, 9);
            SimInput in = { 0 };
            for (u32 t = 0; t < 7200; ++t) {
                if (t % 40 == 0) {
                    in.move_x = (i8)rng_range(&rng, -127, 127);
                    in.move_z = (i8)rng_range(&rng, -127, 127);
                    in.buttons = rng_range(&rng, 0, 3) == 0 ? BUTTON_DASH : 0;
                }
                sim_step(s, &in);
                m = sim_find_entity(s, id);
                if (!m) { CHECK(!"the boss is gone"); break; }
                m->health = health;
                mage(s)->health = mage(s)->max_health;
                if (m->ai_state == AI_WINDUP || m->ai_state == AI_ACT) {
                    const BossMoveDef *d = boss_move_def((BossMove)m->boss_move);
                    CHECK_MOVE(d->boss == BOSSES[b], m->boss_move);
                    CHECK_MOVE(m->boss_phase >= d->min_phase, m->boss_move);
                    used[m->boss_move]++;
                }
                for (u32 i = 0; i < s->entity_count; ++i) {
                    const Entity *z = &s->entities[i];
                    if (z->kind != ENTITY_HAZARD) continue;
                    CHECK(hazard_owner[z->spell] == 0 || hazard_owner[z->spell] == BOSSES[b]);
                    hazard_owner[z->spell] = (u8)BOSSES[b];
                }
                most = PG_MAX(most, s->entity_count);
            }
            free(s);
        }
        printf("boss %d: at most %u entities; ticks per move:", b, most);
        for (int k = BOSS_MOVE_PHASE + 1; k < BOSS_MOVE_COUNT; ++k) {
            if (boss_move_def((BossMove)k)->boss != BOSSES[b]) continue;
            printf(" %s %u,", boss_move_def((BossMove)k)->name, used[k]);
            CHECK_MOVE(used[k] > 0, k);
        }
        printf("\n");
        CHECK(most < 90);
    }
    for (int k = 1; k < HAZARD_KIND_COUNT; ++k)      /* the snare is the wood's own (test_dread.c) */
        if (!hazard_owner[k] && k != HAZARD_SNARE) { fprintf(stderr, "hazard %d never seen\n", k); g_failures++; }
}

/* Who stands still in the open is hit, and never before the warning is over. */
static void test_moves_warn_then_hit(void)
{
    for (int k = BOSS_MOVE_PHASE + 1; k < BOSS_MOVE_COUNT; ++k) {
        const BossMoveDef *d = boss_move_def((BossMove)k);
        for (u32 phase = d->min_phase; phase <= last_phase(d->boss); ++phase) {
            Entity *m;
            SimState *s = new_fight(77, d->boss, k == CRONE_STORM_RIDE ? FX_RATIO(25, 10) : FX_INT(4), &m);
            force_move(s, m, (BossMove)k, phase);
            const u32 id = m->id;
            const u32 windup = m->timer_ticks;
            step(s, (SimInput){ 0 }, windup - 1u);
            CHECK_MOVE(g_hurt == 0, k);
            for (u32 t = 0; t < 620; ++t) {
                step(s, (SimInput){ 0 }, 1);
                m = sim_find_entity(s, id);
                if (m->ai_state != AI_ACT && m->ai_state != AI_WINDUP) { m->ai_state = AI_RECOVER; m->timer_ticks = 5; }
                for (u32 i = 0; i < s->entity_count; ++i)      /* the brood does not count */
                    if (s->entities[i].kind == ENTITY_MOB && &s->entities[i] != m) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
            }
            const bool harmless = k == KING_ORDER || k == LORD_MARROW_FEAST || k == MOTHER_BROOD_SACS;
            CHECK_MOVE(harmless ? g_hurt == 0 : g_hurt > 0, k);
            CHECK_MOVE(count_hazards(s, HAZARD_NONE) == 0, k);     /* and it cleans up after itself */
            free(s);
        }
    }
}

static void test_reap_spares_who_stands_close(void)
{
    for (int close = 0; close <= 1; ++close) {
        Entity *m;
        SimState *s = new_fight(5, MOB_CRYPT_LORD, close ? FX_RATIO(14, 10) : FX_RATIO(35, 10), &m);
        force_move(s, m, LORD_REAP, 0);
        step(s, (SimInput){ 0 }, m->timer_ticks);
        CHECK((g_hurt == 0) == (close == 1));
        free(s);
    }
}

static void test_order_strikes_who_moves(void)
{
    for (int moves = 0; moves <= 1; ++moves) {
        Entity *m;
        SimState *s = new_fight(6, MOB_HOLLOW_KING, FX_INT(6), &m);
        force_move(s, m, KING_ORDER, 0);
        step(s, (SimInput){ .move_x = (i8)(moves ? 127 : 0) }, m->timer_ticks + 90u);
        CHECK((g_hurt > 0) == (moves == 1));
        free(s);
    }
}

static void test_king_arrives_behind(void)
{
    Entity *m;
    SimState *s = new_fight(7, MOB_HOLLOW_KING, FX_INT(12), &m);
    force_move(s, m, KING_UNSEEN_STEP, 0);
    step(s, (SimInput){ 0 }, m->timer_ticks - 20u);
    CHECK(m->pos.z < mage(s)->pos.z);      /* the mage looks towards +z, he came from there */
    CHECK(sim_distance_xz(m->pos, mage(s)->pos) < FX_INT(4));
    step(s, (SimInput){ 0 }, 12);
    step(s, (SimInput){ .buttons = BUTTON_DASH, .move_x = 127 }, 12);
    CHECK(g_hurt == 0);                    /* and a dash gets out of it */
    free(s);
}

static void test_jump_over_the_quake(void)
{
    for (int jumps = 0; jumps <= 1; ++jumps) {
        Entity *m;
        SimState *s = new_fight(8, MOB_ELDER_TROLL, FX_INT(7), &m);
        force_move(s, m, TROLL_EARTHBREAKER, 0);
        for (u32 t = 0; t < 200; ++t) {
            SimInput in = { 0 };
            const Entity *z = first_hazard(s, HAZARD_QUAKE);
            if (jumps && z && z->hazard_arm == 0 && sim_distance_xz(z->pos, mage(s)->pos) - hazard_ring_radius(z) < FX_RATIO(15, 10)) in.buttons = BUTTON_JUMP;
            step(s, in, 1);
            if (m->ai_state != AI_WINDUP) { m->ai_state = AI_RECOVER; m->timer_ticks = 5; }
        }
        CHECK((g_hurt == 0) == (jumps == 1));
        free(s);
    }
}

static void test_feast_drains_the_guards(void)
{
    Entity *m;
    SimState *s = new_fight(9, MOB_CRYPT_LORD, FX_INT(9), &m);
    const i32 before = m->max_health * 85 / 100;
    for (int i = -1; i <= 1; i += 2) sim_spawn_mob(s, MOB_GRAVE_GUARD, TEAM_MONSTER, v3fx_add(m->pos, v3fx(FX_INT(4) * i, 0, 0)));
    force_move(s, m, LORD_MARROW_FEAST, 0);
    step(s, (SimInput){ 0 }, 170);
    CHECK(m->health > before);
    u32 guards = 0;
    for (u32 i = 0; i < s->entity_count; ++i) guards += s->entities[i].kind == ENTITY_MOB && s->entities[i].mob_kind == MOB_GRAVE_GUARD;
    CHECK(guards == 0);
    CHECK(m->ai_state != AI_ACT);
    free(s);
}

static void test_cord_tears(void)
{
    Entity *m;
    SimState *s = new_fight(10, MOB_ROT_MOTHER, FX_INT(8), &m);
    force_move(s, m, MOTHER_CORD, 0);
    step(s, (SimInput){ 0 }, m->timer_ticks + 60u);
    CHECK(count_hazards(s, HAZARD_CORD) == 1);
    const i32 health = m->health;
    step(s, (SimInput){ 0 }, 60);
    CHECK(m->health > health);     /* it feeds her */
    m->pos = v3fx_add(mage(s)->pos, v3fx(0, 0, FX_INT(15)));
    step(s, (SimInput){ 0 }, 2);
    CHECK(count_hazards(s, HAZARD_CORD) == 0);
    free(s);
}

static void test_broken_things_break(void)
{
    const Hit blow = { .amount = PLENTY, .team = TEAM_PLAYER, .type = DAMAGE_FIRE, .penetration = 100 };
    Entity *m;
    /* a stone falls, the sky stays shut */
    SimState *s = new_fight(11, MOB_STORM_CRONE, FX_INT(12), &m);
    force_move(s, m, CRONE_HEX_STONES, 0);
    step(s, (SimInput){ 0 }, m->timer_ticks + 60u);
    CHECK(count_hazards(s, HAZARD_HEX_STONE) == 3 && count_hazards(s, HAZARD_HEX_SEAL) == 1);
    sim_apply_damage(s, first_hazard(s, HAZARD_HEX_STONE), blow);
    step(s, (SimInput){ 0 }, 2);
    CHECK(count_hazards(s, HAZARD_HEX_STONE) == 2 && count_hazards(s, HAZARD_HEX_SEAL) == 0);
    free(s);
    /* a burst sac hatches nothing */
    s = new_fight(12, MOB_ROT_MOTHER, FX_INT(9), &m);
    force_move(s, m, MOTHER_BROOD_SACS, 0);
    step(s, (SimInput){ 0 }, m->timer_ticks + 30u);
    const u32 eggs = count_hazards(s, HAZARD_EGG);
    CHECK(eggs >= 3);
    sim_apply_damage(s, first_hazard(s, HAZARD_EGG), blow);
    step(s, (SimInput){ 0 }, 320);
    u32 ghouls = 0;
    for (u32 i = 0; i < s->entity_count; ++i) ghouls += s->entities[i].kind == ENTITY_MOB && s->entities[i].mob_kind == MOB_GHOUL;
    CHECK(ghouls == eggs - 1u);
    free(s);
    /* the bars of the cage hold until one gives way */
    s = new_fight(13, MOB_CRYPT_LORD, FX_INT(9), &m);
    force_move(s, m, LORD_BONE_CAGE, 0);
    step(s, (SimInput){ 0 }, m->timer_ticks + 40u);
    CHECK(count_hazards(s, HAZARD_BONE_RIB) == 14);
    sim_apply_damage(s, first_hazard(s, HAZARD_BONE_RIB), blow);
    step(s, (SimInput){ 0 }, 2);
    CHECK(count_hazards(s, HAZARD_BONE_RIB) == 13);
    free(s);
}

static void test_bark(void)
{
    for (int breaks = 0; breaks <= 1; ++breaks) {
        Entity *m;
        SimState *s = new_fight(14, MOB_ELDER_TROLL, FX_INT(7), &m);
        force_move(s, m, TROLL_BARKSKIN, 1);
        step(s, (SimInput){ 0 }, m->timer_ticks + 5u);
        CHECK(m->ai_state == AI_ACT && m->ward > 0);
        if (breaks) {
            sim_apply_damage(s, m, (Hit){ .amount = m->ward * 3, .team = TEAM_PLAYER, .type = DAMAGE_FIRE, .penetration = 100 });
            step(s, (SimInput){ 0 }, 2);
            CHECK(m->ai_state == AI_RECOVER && m->timer_ticks > 100);
        } else {
            step(s, (SimInput){ 0 }, 414);
            const i32 before = g_hurt;
            step(s, (SimInput){ 0 }, 4);
            CHECK(g_hurt > before);
            CHECK(m->ward == 0);
        }
        free(s);
    }
}

static void test_rampage_crashes(void)
{
    Entity *m;
    SimState *s = new_fight(15, MOB_ELDER_TROLL, FX_INT(9), &m);
    force_move(s, m, TROLL_RAMPAGE, 0);
    step(s, (SimInput){ 0 }, m->timer_ticks + 20u);
    CHECK(m->ai_state == AI_ACT);
    CHECK(sim_distance_xz(m->pos, v3fx(mage(s)->pos.x, 0, mage(s)->pos.z + FX_INT(9))) > FX_INT(2));
    m->vel = v3fx(0, 0, 0);      /* as a wall leaves it */
    step(s, (SimInput){ 0 }, 1);
    CHECK(m->ai_state == AI_RECOVER && m->timer_ticks > 100);
    free(s);
}

static void test_hazards_die_with_the_boss(void)
{
    Entity *m;
    SimState *s = new_fight(16, MOB_STORM_CRONE, FX_INT(10), &m);
    force_move(s, m, CRONE_HEX_STONES, 0);
    step(s, (SimInput){ 0 }, m->timer_ticks + 20u);
    CHECK(count_hazards(s, HAZARD_NONE) > 0);
    sim_apply_damage(s, m, (Hit){ .amount = PLENTY, .team = TEAM_PLAYER, .type = DAMAGE_FIRE, .penetration = 100 });
    step(s, (SimInput){ 0 }, 3);
    CHECK(count_hazards(s, HAZARD_NONE) == 0);
    free(s);
}

/* The same fight twice, and one number for all compilers to agree on. */
#define GOLDEN_FIGHTS 0x74b8dbdc8a1a585cull
static void test_deterministic(void)
{
    u64 all = 0;
    for (int b = 0; b < BOSS_COUNT; ++b)
        for (u32 phase = 0; phase <= last_phase(BOSSES[b]); ++phase) {
            u64 hash[2];
            for (int run = 0; run < 2; ++run) {
                Entity *m;
                SimState *s = new_fight(40, BOSSES[b], FX_INT(9), &m);
                sim_boss_force(s, m, (BossMove)boss_temper(BOSSES[b])->basic, phase);
                for (u32 t = 0; t < 2400; ++t)
                    sim_step(s, &(SimInput){ .move_x = (i8)(t / 50 % 3 * 100 - 100), .move_z = (i8)(t / 70 % 3 * 90 - 90),
                                             .buttons = t % 90 < 2 ? BUTTON_DASH : t % 30 == 0 ? BUTTON_PRIMARY : 0 });
                hash[run] = sim_hash(s);
                free(s);
            }
            CHECK(hash[0] == hash[1]);
            all = all * 1099511628211ull ^ hash[0];
        }
    if (all != GOLDEN_FIGHTS) { fprintf(stderr, "golden fights are 0x%016llxull\n", (unsigned long long)all); g_failures++; }
}

int main(void)
{
    test_every_boss_has_its_own_moves();
    test_long_fights();
    test_moves_warn_then_hit();
    test_reap_spares_who_stands_close();
    test_order_strikes_who_moves();
    test_king_arrives_behind();
    test_jump_over_the_quake();
    test_feast_drains_the_guards();
    test_cord_tears();
    test_broken_things_break();
    test_bark();
    test_rampage_crashes();
    test_hazards_die_with_the_boss();
    test_deterministic();
    if (g_failures) { fprintf(stderr, "%d check(s) failed\n", g_failures); return 1; }
    printf("all boss tests passed\n");
    return 0;
}
