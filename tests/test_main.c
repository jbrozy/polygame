/* Tests for the deterministic core. No window, no Raylib.
 * Run: ctest, or the polygame_tests executable directly. */
#include "../src/core/fixed.h"
#include "../src/core/rng.h"
#include "../src/sim/sim.h"
#include "../src/sim/character.h"
#include "../src/sim/sim_internal.h"  /* white-box: spawn mobs directly */
#include "../src/sim/tuning.h"
#include "../src/world/world.h"
#include "../src/world/scar.h"
#include "../src/world/highlands.h"
#include "../src/world/bridges.h"
#include "../src/world/plots.h"
#include "../src/sim/altar.h"
#include "../src/sim/puzzle.h"
#include "../src/core/hash.h"
#include "../src/sim/aethran.h"
#include "../src/world/sites.h"
#include "../src/sim/ladder.h"
#include "../src/sim/spell_pages.h"
#include "../src/world/dungeon.h"

#include <time.h>
#include "../src/replay/replay.h"
#include "../src/game/game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

/* mirror sim/tuning.h: tests state the rules they expect */
#define TUNE_DUMMY_HEALTH_FOR_TEST 120
#define TUNE_DUMMY_RESPAWN_TICKS_FOR_TEST 180
#define TUNE_BOLT_MAX_BOUNCES_FOR_TEST 4u

#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); g_failures++; } \
} while (0)

/* Scripted "player": pseudo-random but fully deterministic inputs, held for
 * a few ticks at a time like a human would. */
typedef struct Bot { Rng rng; SimInput current; u32 hold; } Bot;

static void bot_init(Bot *b, u64 seed) { rng_seed(&b->rng, seed, 7); b->hold = 0; b->current = (SimInput){ 0 }; }

static SimInput bot_next(Bot *b)
{
    if (b->hold == 0) {
        b->current.move_x    = (i8)rng_range(&b->rng, -127, 127);
        b->current.move_z    = (i8)rng_range(&b->rng, -127, 127);
        b->current.yaw_delta = (i16)rng_range(&b->rng, -400, 400);
        b->current.pitch_delta = (i16)rng_range(&b->rng, -300, 300);
        b->current.buttons   = 0;
        if (rng_range(&b->rng, 0, 9) == 0) b->current.buttons |= BUTTON_DASH;
        if (rng_range(&b->rng, 0, 2) == 0) b->current.buttons |= BUTTON_PRIMARY;
        if (rng_range(&b->rng, 0, 4) == 0) b->current.buttons |= BUTTON_SECONDARY;
        if (rng_range(&b->rng, 0, 7) == 0) b->current.buttons |= BUTTON_SPELL_3;
        if (rng_range(&b->rng, 0, 7) == 0) b->current.buttons |= BUTTON_SPELL_4;
        if (rng_range(&b->rng, 0, 7) == 0) b->current.buttons |= BUTTON_SPELL_5;
        if (rng_range(&b->rng, 0, 19) == 0) b->current.buttons |= BUTTON_SHOULDER;
        b->current.command = CMD_NONE;
        if (rng_range(&b->rng, 0, 7) == 0) {  /* fiddle with the inventory and runes */
            b->current.command     = (u8)rng_range(&b->rng, CMD_EQUIP, CMD_DISCARD_SPELL_RUNE);
            b->current.command_arg = (u8)rng_range(&b->rng, 0, 255);
        }
        b->hold = (u32)rng_range(&b->rng, 1, 30);
    }
    b->hold--;
    SimInput out = b->current;
    b->current.command = CMD_NONE;  /* a command fires once, not every held tick */
    return out;
}

static SimState *new_sim(u64 seed) { SimState *s = malloc(sizeof *s); sim_init(s, seed); return s; }

/* ------------------------------------------------------------------ tests */

static void test_fixed_point(void)
{
    CHECK(fx_mul(FX_INT(3), FX_HALF) == FX_RATIO(3, 2));
    CHECK(fx_div(FX_INT(1), FX_INT(4)) == FX_RATIO(1, 4));
    CHECK(fx_sqrt(FX_INT(4)) == FX_INT(2));
    CHECK(fx_sqrt(FX_INT(2)) == 92681);  /* sqrt(2) * 65536, truncated */
    CHECK(fx_sin(0) == 0);
    CHECK(fx_sin(ANGLE_QUARTER) == FX_ONE);
    CHECK(fx_sin(ANGLE_QUARTER * 2) == 0);
    CHECK(fx_sin(ANGLE_QUARTER * 3) == -FX_ONE);
    CHECK(fx_cos(0) == FX_ONE);

    double worst = 0.0;
    for (u32 a = 0; a < ANGLE_FULL_TURN; a += 7) {
        double expect = sin((double)a / ANGLE_FULL_TURN * 6.283185307179586);
        double err = fabs(fx_to_float(fx_sin((Angle)a)) - expect);
        if (err > worst) worst = err;
    }
    CHECK(worst < 1e-4);

    CHECK(v3fx_length_xz(v3fx(FX_INT(3), 0, FX_INT(4))) == FX_INT(5));
}

static void test_rng(void)
{
    Rng a, b, c;
    rng_seed(&a, 123, 0);
    rng_seed(&b, 123, 0);
    rng_seed(&c, 124, 0);
    bool differs = false;
    for (int i = 0; i < 1000; ++i) {
        u32 x = rng_next(&a);
        CHECK(x == rng_next(&b));
        if (x != rng_next(&c)) differs = true;
    }
    CHECK(differs);
    for (int i = 0; i < 10000; ++i) {
        i32 v = rng_range(&a, -3, 5);
        CHECK(v >= -3 && v <= 5);
    }
    CHECK(rng_derive_seed(1, "loot") != rng_derive_seed(1, "sim"));
}

static bool find_site(u64 world_seed, SiteKind kind, Site *out);

static void test_same_inputs_same_state(void)
{
    SimState *a = new_sim(42), *b = new_sim(42);
    Bot bot_a, bot_b;
    bot_init(&bot_a, 99);
    bot_init(&bot_b, 99);
    for (int i = 0; i < 20000; ++i) {
        SimInput ia = bot_next(&bot_a), ib = bot_next(&bot_b);
        sim_step(a, &ia);
        sim_step(b, &ib);
        if (sim_hash(a) != sim_hash(b)) { CHECK(!"diverged"); break; }
    }
    /* the run must actually have moved, or the test proves nothing */
    CHECK(sim_player(a)->pos.x != 0 || sim_player(a)->pos.z != 0);
    free(a);
    free(b);
}

static void test_seed_changes_world(void)
{
    SimState *a = new_sim(1), *b = new_sim(2);
    CHECK(sim_hash(a) != sim_hash(b));
    free(a);
    free(b);
}

/* Golden value: the state after a fixed script on seed 42. If this test fails
 * the rules changed. That is fine on purpose, but then bump SIM_VERSION in
 * sim.h (old replays become invalid) and update the value here. If it fails
 * on only one compiler or OS, determinism is broken: that is a real bug. */
#define GOLDEN_SEED   42u
#define GOLDEN_TICKS  6000
#define GOLDEN_HASH   0x23324338fc28609dull

/* What stands in the world must not depend on the compiler. Two things once
 * did: the order of dice inside one call (sites.c), and cell numbers wrapping
 * from -1 to 0 inside a loop (cell_bits in core/hash.h). */
#define GOLDEN_WORLD  0x8c11b765d8836bd9ull

static void test_golden_world(void)
{
    Hasher h;
    hasher_init(&h);
    for (i32 z = -8; z <= 8; ++z) {
        for (i32 x = -8; x <= 8; ++x) {
            Site site = world_site(GOLDEN_SEED, x, z);
            if (site.kind == SITE_NONE) continue;
            const SiteLayout *layout = world_site_layout(GOLDEN_SEED, &site);
            for (u32 i = 0; i < layout->building_count; ++i) {
                const Building *b = &layout->buildings[i];
                hasher_u8(&h, b->kind);
                hasher_u8(&h, b->turn);
                hasher_u8(&h, b->decay);
                hasher_u32(&h, b->seed);
                hasher_i32(&h, b->x);
                hasher_i32(&h, b->y);
                hasher_i32(&h, b->z);
                hasher_i32(&h, b->climb);
            }
            const SitePiece *pieces = layout->pieces;
            for (u32 i = 0; i < layout->piece_count; ++i) {
                hasher_u8(&h, pieces[i].kind);
                hasher_i32(&h, pieces[i].x);
                hasher_i32(&h, pieces[i].z);
                hasher_u16(&h, pieces[i].yaw);
                hasher_i32(&h, pieces[i].half_length);
                hasher_i32(&h, pieces[i].half_width);
                hasher_i32(&h, pieces[i].height);
            }
        }
    }
    for (i32 z = -8; z <= 8; ++z)
        for (i32 x = -8; x <= 8; ++x) {
            Building bridge[CELL_MAX_BRIDGES];
            const u32 n = world_bridges(GOLDEN_SEED, x, z, bridge, CELL_MAX_BRIDGES);
            for (u32 i = 0; i < n; ++i) {
                const Building *b = &bridge[i];
                BlockGrid grid;
                hasher_u8(&h, b->kind);
                hasher_u8(&h, b->decay);
                hasher_i32(&h, b->x);
                hasher_i32(&h, b->z);
                hasher_i32(&h, b->depth);
                hasher_i32(&h, b->deck);
                hasher_i32(&h, b->climb);
                if (!building_cut(b, &grid)) continue;
                for (i32 c = 0; c < grid.w * grid.h * grid.d; ++c) hasher_u8(&h, grid.cell[c]);
                block_grid_free(&grid);
            }
        }
    for (i32 z = -480; z <= 480; z += 15)
        for (i32 x = -480; x <= 480; x += 15) hasher_i32(&h, world_height(GOLDEN_SEED, FX_INT(x), FX_INT(z)));
    u64 hash = hasher_finish(&h);
    if (hash != GOLDEN_WORLD) fprintf(stderr, "golden world is %016llx\n", (unsigned long long)hash);
    CHECK(hash == GOLDEN_WORLD);

    /* a puzzle found in a loop over cells is the one its own cell has */
    u32 found = 0;
    for (u64 seed = 1; seed <= 4; ++seed) {
        for (i32 z = -300; z <= 300; z += 30) {
            for (i32 x = -300; x <= 300; x += 30) {
                PuzzleSite p;
                if (!puzzle_nearest(seed, FX_INT(x), FX_INT(z), FX_INT(48), &p) || p.place != PUZZLE_PLACE_ARENA) continue;
                PuzzleSite own = puzzle_in_arena(seed, p.cell_x, p.cell_z);
                CHECK(own.kind == p.kind && own.seed == p.seed);
                found++;
            }
        }
    }
    CHECK(found > 50);
}

static void test_golden_hash(void)
{
    SimState *s = new_sim(GOLDEN_SEED);
    Bot bot;
    bot_init(&bot, 5);
    for (int i = 0; i < GOLDEN_TICKS; ++i) { SimInput in = bot_next(&bot); sim_step(s, &in); }
    u64 h = sim_hash(s);
    if (h != GOLDEN_HASH) fprintf(stderr, "golden hash is %016llx\n", (unsigned long long)h);
    CHECK(h == GOLDEN_HASH);
    CHECK(s->player.damage_dealt > 0);  /* the script must exercise combat too */
    free(s);
}

/* Puts a fresh dummy straight ahead of the player (camera yaw 0 = +z). */
static Entity *place_dummy_ahead(SimState *s, fx distance)
{
    for (u32 i = 0; i < s->entity_count; ++i) {
        Entity *e = &s->entities[i];
        if (e->kind != ENTITY_PLAYER) e->flags &= (u16)~ENTITY_FLAG_SOLID;  /* clear the field */
        if (e->kind == ENTITY_TRAINING_DUMMY) e->flags &= (u16)~ENTITY_FLAG_DAMAGEABLE;
    }
    for (u32 i = 0; i < s->entity_count; ++i) {
        Entity *e = &s->entities[i];
        if (e->kind != ENTITY_TRAINING_DUMMY) continue;
        e->flags = ENTITY_FLAG_SOLID | ENTITY_FLAG_DAMAGEABLE;
        e->pos = e->home = v3fx(0, world_height(s->world_seed, 0, distance), distance);
        return e;
    }
    return NULL;
}

/* A hit is either the normal hit or a crit; both are legal outcomes. */
static bool is_valid_hit(const SimState *s, SpellId spell, i32 amount)
{
    ModifierList mods;
    character_modifiers(s, &mods);
    SpellStats st = character_spell_stats(&mods, spell);
    i32 crit = fx_to_int(fx_mul(FX_INT(st.hit_damage), st.crit_multiplier) + FX_HALF);
    return amount == st.hit_damage || amount == crit;
}

static const Entity *find_entity(const SimState *s, u32 id)
{
    for (u32 i = 0; i < s->entity_count; ++i) if (s->entities[i].id == id) return &s->entities[i];
    return NULL;
}

static void step_n(SimState *s, SimInput in, int n) { for (int i = 0; i < n; ++i) sim_step(s, &in); }

static void test_grave_bolt_hits_dummy(void)
{
    SimState *s = new_sim(3);
    Entity *dummy = place_dummy_ahead(s, FX_INT(6));
    CHECK(dummy != NULL);
    u32 dummy_id = dummy->id;

    SimInput cast = { .buttons = BUTTON_PRIMARY };
    sim_step(s, &cast);                                 /* one bolt */
    CHECK(s->entities[s->entity_count - 1].kind == ENTITY_PROJECTILE);
    step_n(s, (SimInput){ 0 }, 30);                     /* let it fly 12 units */

    for (u32 i = 0; i < s->entity_count; ++i) CHECK(s->entities[i].kind != ENTITY_PROJECTILE);  /* popped */
    const Entity *d = find_entity(s, dummy_id);
    CHECK(d && d->health == TUNE_DUMMY_HEALTH_FOR_TEST - (i32)s->player.damage_dealt);
    CHECK(is_valid_hit(s, SPELL_GRAVE_BOLT, (i32)s->player.damage_dealt));
    free(s);
}

static Entity *last_projectile(SimState *s)
{
    for (u32 i = s->entity_count; i-- > 0;) if (s->entities[i].kind == ENTITY_PROJECTILE) return &s->entities[i];
    return NULL;
}

/* Fires a bolt and follows it until it is gone. Every bounce must keep 70 %
 * of the speed and 80 % of the damage, and the bolt must fizzle before its
 * lifetime runs out. Returns the number of bounces. */
static u32 follow_bolt(SimState *s, Entity *bolt)
{
    u32 id = bolt->id, bounces = bolt->bounces;  /* may have bounced already */
    fx speed = v3fx_length(bolt->vel);
    i32 damage = bolt->damage;
    for (int t = 0; t < 75; ++t) {
        sim_step(s, &(SimInput){ 0 });
        const Entity *b = find_entity(s, id);
        if (!b) return bounces;
        if (b->bounces != bounces) {
            CHECK(b->bounces == bounces + 1);
            fx expect = fx_mul(speed, FX_RATIO(70, 100));
            fx got = v3fx_length(b->vel);
            CHECK(fx_abs(got - expect) < FX_RATIO(3, 100));  /* gravity adds a little */
            CHECK(b->damage == (damage * 80 + 50) / 100);
            bounces = b->bounces;
            damage = b->damage;
        }
        speed = v3fx_length(b->vel);
    }
    CHECK(!"bolt outlived its lifetime");
    return bounces;
}

static void test_bolt_bounces_off_ground(void)
{
    SimState *s = new_sim(11);
    place_dummy_ahead(s, FX_INT(40));                   /* clear the field */
    sim_step(s, &(SimInput){ .buttons = BUTTON_PRIMARY });
    Entity *bolt = last_projectile(s);
    CHECK(bolt != NULL);
    bolt->vel = v3fx(0, -FX_RATIO(30, 100), FX_RATIO(10, 100));  /* straight into the ground */
    u32 id = bolt->id;

    const Entity *b = bolt;
    for (int t = 0; t < 10 && b && b->bounces == 0; ++t) {
        sim_step(s, &(SimInput){ 0 });
        b = find_entity(s, id);
    }
    CHECK(b && b->bounces == 1 && b->vel.y > 0);       /* came back up, did not pop */
    if (b) CHECK(follow_bolt(s, (Entity *)b) <= TUNE_BOLT_MAX_BOUNCES_FOR_TEST);
    free(s);
}

static void test_bolt_bounces_off_tree(void)
{
    SimState *s = new_sim(12);
    place_dummy_ahead(s, FX_INT(40));

    /* Find a solid prop with a clear 5 m lane south of it, and stand there
     * facing it (yaw 0 faces +z). */
    WorldProp props[256];
    Vec3fx stand = { 0 };
    bool found = false;
    for (i32 cz = 1; cz < 6 && !found; ++cz) {
        u32 n = world_chunk_props(s->world_seed, 2, cz, props, 256);
        for (u32 i = 0; i < n && !found; ++i) {
            if (props[i].radius < FX_RATIO(3, 10)) continue;
            Vec3fx at = v3fx(props[i].x, 0, props[i].z - props[i].radius - FX_INT(5));
            bool clear = true;
            for (fx d = 0; d < FX_INT(4); d += FX_RATIO(1, 4))
                if (world_circle_blocked(s->world_seed, v3fx(at.x, 0, at.z + d), FX_RATIO(6, 10))) clear = false;
            if (!clear) continue;
            stand = at;
            found = true;
        }
    }
    CHECK(found);
    Entity *player = &s->entities[s->player.entity_index];
    stand.y = world_height(s->world_seed, stand.x, stand.z);
    player->pos = stand;
    s->camera_pitch = 0;                                /* level, at the trunk */

    sim_step(s, &(SimInput){ .buttons = BUTTON_PRIMARY });
    Entity *bolt = last_projectile(s);
    CHECK(bolt != NULL && bolt->vel.z > 0);
    u32 id = bolt->id;
    i32 damage = bolt->damage;
    for (int t = 0; t < 30; ++t) {
        sim_step(s, &(SimInput){ 0 });
        const Entity *b = find_entity(s, id);
        if (!b || b->bounces > 0) {
            CHECK(b != NULL);                           /* bounced, did not pop */
            if (b) {
                CHECK(b->vel.z < 0);                    /* came back towards us */
                CHECK(b->damage == (damage * 80 + 50) / 100);
                follow_bolt(s, (Entity *)b);
            }
            break;
        }
    }
    free(s);
}

static void test_hex_slam_cone(void)
{
    SimState *s = new_sim(4);
    Entity *dummy = place_dummy_ahead(s, FX_RATIO(15, 10));
    u32 id = dummy->id;
    SimInput cast = { .buttons = BUTTON_SECONDARY };
    sim_step(s, &cast);
    u32 first_hit = s->player.damage_dealt;
    CHECK(is_valid_hit(s, SPELL_HEX_SLAM, (i32)first_hit));

    /* Turn around: the dummy is now behind us and must not be hit. */
    step_n(s, (SimInput){ 0 }, 60);
    SimInput turned = { .yaw_delta = ANGLE_FULL_TURN / 2 - 1, .buttons = BUTTON_SECONDARY };
    sim_step(s, &turned);
    CHECK(s->player.damage_dealt == first_hit);
    CHECK(find_entity(s, id)->health == TUNE_DUMMY_HEALTH_FOR_TEST - (i32)first_hit);
    free(s);
}

static void test_dummy_knockdown_and_respawn(void)
{
    SimState *s = new_sim(5);
    Entity *dummy = place_dummy_ahead(s, FX_RATIO(15, 10));
    u32 id = dummy->id;
    SimInput slam = { .buttons = BUTTON_SECONDARY };
    /* Three chained slams include the finisher and knock the dummy down
     * before its respawn timer can make the old six-hit assumption ambiguous. */
    step_n(s, slam, 42 * 3);

    const Entity *d = NULL;
    for (u32 i = 0; i < s->entity_count; ++i) if (s->entities[i].id == id) d = &s->entities[i];
    CHECK(d && (d->flags & ENTITY_FLAG_DOWNED));
    step_n(s, (SimInput){ 0 }, (int)TUNE_DUMMY_RESPAWN_TICKS_FOR_TEST + 1);
    for (u32 i = 0; i < s->entity_count; ++i) if (s->entities[i].id == id) d = &s->entities[i];
    CHECK(d && !(d->flags & ENTITY_FLAG_DOWNED) && d->health == TUNE_DUMMY_HEALTH_FOR_TEST);
    free(s);
}

static void test_stat_formula(void)
{
    ModifierList l;
    modlist_clear(&l);
    /* (100 + 20) * (1 + 0.5 - 0.25) * 1.2 * 1.5 = 270 */
    modlist_add(&l, STAT_MAX_HEALTH, MOD_FLAT,      FX_INT(20),        0, SOURCE_BASE, 0);
    modlist_add(&l, STAT_MAX_HEALTH, MOD_INCREASED, FX_RATIO(50, 100), 0, SOURCE_BASE, 0);
    modlist_add(&l, STAT_MAX_HEALTH, MOD_INCREASED, -FX_RATIO(25, 100), 0, SOURCE_BASE, 0);
    modlist_add(&l, STAT_MAX_HEALTH, MOD_MORE,      FX_RATIO(20, 100), 0, SOURCE_BASE, 0);
    modlist_add(&l, STAT_MAX_HEALTH, MOD_MORE,      FX_RATIO(50, 100), 0, SOURCE_BASE, 0);
    StatBreakdown b;
    fx v = stat_compute(&l, STAT_MAX_HEALTH, 0, &b);
    CHECK(fx_abs(v - FX_INT(270)) < FX_RATIO(1, 100));
    CHECK(b.flat == FX_INT(20));

    /* tag filtering: melee damage does not count for projectiles */
    modlist_add(&l, STAT_DAMAGE, MOD_INCREASED, FX_ONE, TAG_MELEE, SOURCE_BASE, 0);
    CHECK(stat_compute_with_base(&l, STAT_DAMAGE, TAG_PROJECTILE, FX_INT(10), NULL) == FX_INT(10));
    CHECK(stat_compute_with_base(&l, STAT_DAMAGE, TAG_MELEE | TAG_AREA, FX_INT(10), NULL) == FX_INT(20));

    /* clamps: crit chance never passes 95% */
    modlist_add(&l, STAT_CRIT_CHANCE, MOD_FLAT, FX_INT(5), 0, SOURCE_BASE, 0);
    CHECK(stat_compute(&l, STAT_CRIT_CHANCE, 0, NULL) == FX_RATIO(95, 100));
}

static void test_age(void)
{
    CHECK(age_from_ticks(0).years == 16);
    CHECK(age_from_ticks(AGE_TICKS_PER_YEAR * 3 + AGE_TICKS_PER_YEAR / 2).years == 19);
    CHECK(age_from_ticks(AGE_TICKS_PER_YEAR * 3 + AGE_TICKS_PER_YEAR / 2).months == 6);
    CHECK(age_rune_sockets(0) == 1);
    CHECK(age_rune_sockets(AGE_TICKS_PER_YEAR * 3) == 2);
    CHECK(age_rune_sockets(AGE_TICKS_PER_YEAR * 1000) == AGE_MAX_RUNE_SOCKETS);

    ModifierList young, old;
    modlist_clear(&young);
    modlist_clear(&old);
    age_add_modifiers(0, &young);
    age_add_modifiers(AGE_TICKS_PER_YEAR * 40, &old);  /* 56 years old */
    CHECK(stat_compute(&young, STAT_MOVE_SPEED, 0, NULL) > FX_ONE);
    CHECK(stat_compute(&old, STAT_MOVE_SPEED, 0, NULL) < FX_ONE);
    CHECK(stat_compute(&old, STAT_MAX_HEALTH, 0, NULL) < FX_INT(100));
    CHECK(stat_compute_with_base(&old, STAT_DAMAGE, 0, FX_INT(10), NULL) >
          stat_compute_with_base(&young, STAT_DAMAGE, 0, FX_INT(10), NULL));
}

static void test_item_generation(void)
{
    /* every slot must be able to roll a full violet item */
    for (int slot = 0; slot < ITEM_SLOT_COUNT; ++slot) {
        int eligible = 0;
        for (int a = 1; a < AFFIX_COUNT; ++a) if (affix_def((AffixId)a)->slot_mask & (1u << slot)) eligible++;
        CHECK(eligible >= ITEM_MAX_AFFIXES);
    }

    Rng a, b;
    rng_seed(&a, 11, 0);
    rng_seed(&b, 11, 0);
    u32 seen[RARITY_COUNT] = { 0 };
    for (int i = 0; i < 2000; ++i) {
        Item x, y;
        item_generate(&x, &a, 5, FX_ONE);
        item_generate(&y, &b, 5, FX_ONE);
        CHECK(x.slot == y.slot && x.rarity == y.rarity && x.affix_count == y.affix_count);
        CHECK(x.affix_count >= 1 && x.affix_count <= ITEM_MAX_AFFIXES);
        if (x.rarity == RARITY_VIOLET) CHECK(x.affix_count >= (x.relic ? 3 : 4));
        for (u32 j = 0; j < x.affix_count; ++j) {
            CHECK(x.affixes[j].affix == y.affixes[j].affix && x.affixes[j].value == y.affixes[j].value);
            CHECK(affix_def((AffixId)x.affixes[j].affix)->slot_mask & (1u << x.slot));
            for (u32 k = j + 1; k < x.affix_count; ++k) CHECK(x.affixes[j].affix != x.affixes[k].affix);
        }
        seen[x.rarity]++;
    }
    CHECK(seen[RARITY_GREEN] > seen[RARITY_BLUE] && seen[RARITY_BLUE] > seen[RARITY_VIOLET] && seen[RARITY_VIOLET] > 0);

    /* higher item level, bigger numbers (same rolls, different level) */
    Rng lo, hi;
    rng_seed(&lo, 3, 0);
    rng_seed(&hi, 3, 0);
    Item l, h;
    item_generate(&l, &lo, 1, FX_ONE);
    item_generate(&h, &hi, 50, FX_ONE);
    CHECK(h.affixes[0].value > l.affixes[0].value);
}

static void test_equip_and_runes(void)
{
    SimState *s = new_sim(8);
    Item ring = { .present = 1, .slot = ITEM_SLOT_RING, .rarity = RARITY_BLUE, .affix_count = 1, .item_level = 1 };
    ring.affixes[0].affix = AFFIX_INC_MOVE_SPEED;  /* not normally on rings; fine for a test */
    ring.affixes[0].value = FX_RATIO(50, 100);
    s->player.bag[3] = ring;

    ModifierList before, after;
    character_modifiers(s, &before);
    SimInput equip = { .command = CMD_EQUIP, .command_arg = 3 };
    sim_step(s, &equip);
    character_modifiers(s, &after);
    CHECK(s->player.equipped[ITEM_SLOT_RING].present && !s->player.bag[3].present);
    CHECK(character_stat(&after, STAT_MOVE_SPEED) > character_stat(&before, STAT_MOVE_SPEED));

    /* only one socket is open at 16; the second refuses */
    SimInput sock0 = { .command = CMD_SOCKET_RUNE, .command_arg = cmd_socket_arg(0, RUNE_WITCH) };
    SimInput sock1 = { .command = CMD_SOCKET_RUNE, .command_arg = cmd_socket_arg(1, RUNE_EMBER) };
    sim_step(s, &sock0);
    sim_step(s, &sock1);
    CHECK(s->player.rune_sockets[0] == RUNE_WITCH);
    CHECK(s->player.rune_sockets[1] == RUNE_NONE);

    ModifierList witch;
    character_modifiers(s, &witch);
    SpellStats with = character_spell_stats(&witch, SPELL_GRAVE_BOLT);
    SpellStats without = character_spell_stats(&after, SPELL_GRAVE_BOLT);
    CHECK(with.hit_damage > without.hit_damage);        /* 25% more damage */
    CHECK(with.cooldown_ticks > without.cooldown_ticks); /* 20% less cast speed */
    free(s);
}

static void test_loot_drop_and_pickup(void)
{
    bool dropped = false;
    for (u64 seed = 1; seed < 20 && !dropped; ++seed) {
        SimState *s = new_sim(seed);
        place_dummy_ahead(s, FX_RATIO(15, 10));
        step_n(s, (SimInput){ .buttons = BUTTON_SECONDARY }, 42 * 6);
        for (u32 i = 0; i < s->entity_count; ++i) {
            Entity *loot = &s->entities[i];
            if (loot->kind != ENTITY_LOOT) continue;
            dropped = true;
            Item expect = loot->item;
            CHECK(expect.present && expect.item_level >= 1);
            s->entities[s->player.entity_index].pos = loot->pos;  /* stand on it */
            step_n(s, (SimInput){ 0 }, 1);
            CHECK(s->player.bag[0].present && s->player.bag[0].rarity == expect.rarity);
            break;
        }
        free(s);
    }
    CHECK(dropped);
}

static void test_world_generation(void)
{
    static WorldProp a[WORLD_MAX_PROPS_PER_CHUNK], b[WORLD_MAX_PROPS_PER_CHUNK];
    u64 seed = 0xABCDEFull;

    /* same chunk twice, in any order relative to other chunks: identical */
    u32 na = world_chunk_props(seed, 3, -7, a, WORLD_MAX_PROPS_PER_CHUNK);
    world_chunk_props(seed, 100, 100, b, WORLD_MAX_PROPS_PER_CHUNK);
    u32 nb = world_chunk_props(seed, 3, -7, b, WORLD_MAX_PROPS_PER_CHUNK);
    CHECK(na == nb && na > 0);
    CHECK(memcmp(a, b, na * sizeof a[0]) == 0);

    /* props stay inside their chunk; a forest has trees */
    u32 trees = 0, total = 0;
    for (i32 cz = -4; cz < 4; ++cz) {
        for (i32 cx = -4; cx < 4; ++cx) {
            u32 n = world_chunk_props(seed, cx, cz, a, WORLD_MAX_PROPS_PER_CHUNK);
            total += n;
            for (u32 i = 0; i < n; ++i) {
                CHECK(world_chunk_coord(a[i].x) == cx && world_chunk_coord(a[i].z) == cz);
                if (a[i].kind <= PROP_TREE_DEAD_B) trees++;
                /* the spawn clearing has nothing solid */
                if (a[i].radius > 0) CHECK(v3fx_length_xz(v3fx(a[i].x, 0, a[i].z)) >= WORLD_SPAWN_CLEARING);
            }
        }
    }
    CHECK(trees > 200 && total > trees);

    /* a different seed is a different forest */
    world_chunk_props(seed, 3, -7, a, WORLD_MAX_PROPS_PER_CHUNK);
    u32 nc = world_chunk_props(seed + 1, 3, -7, b, WORLD_MAX_PROPS_PER_CHUNK);
    CHECK(nc != na || memcmp(a, b, na * sizeof a[0]) != 0);

    /* terrain is continuous: even a cliff takes some ground to rise */
    fx worst = 0;
    for (i32 i = -2000; i < 2000; ++i) {
        fx x = FX_RATIO(i, 10), z = FX_RATIO(i * 7, 10);
        fx d = fx_abs(world_height(seed, x + FX_RATIO(1, 10), z) - world_height(seed, x, z));
        if (d > worst) worst = d;
    }
    CHECK(worst < FX_RATIO(3, 2));
}

static fx road_top(u64 seed, fx x, fx z)
{
    fx top;
    return plots_deck(seed, x, z, &top) == BRIDGE_OFF ? world_height(seed, x, z) : top;
}

/* Mountains, cliffs and the ways between them. */
static void test_highlands(void)
{
    for (u64 k = 0; k < 4; ++k) {
        u64 seed = rng_derive_seed(500 + k, "world");
        static fx first[61][61];
        fx top = 0;
        for (i32 j = 0; j <= 60; ++j)
            for (i32 i = 0; i <= 60; ++i) {
                first[j][i] = world_height(seed, FX_INT(i * 10 - 300), FX_INT(j * 10 - 300));
                top = PG_MAX(top, first[j][i]);
            }
        CHECK(top > FX_INT(40));   /* every run has a mountain within reach of the camp */
        CHECK(top < HIGHLANDS_MAX_HEIGHT);

        /* the per-thread caches change nothing: ask again in another order, after another world */
        for (i32 i = -300; i < 300; i += 7) world_height(seed + 1, FX_INT(i), FX_INT(-i));
        for (i32 j = 60; j >= 0; --j)
            for (i32 i = 60; i >= 0; --i)
                CHECK(world_height(seed, FX_INT(i * 10 - 300), FX_INT(j * 10 - 300)) == first[j][i]);

        /* what a chunk knows of its surroundings ends at its border, the land does not */
        fx seam = 0, climb = 0;
        for (i32 c = -20; c <= 20; ++c)
            for (i32 i = -640; i <= 640; ++i) {
                fx edge = FX_INT(c * WORLD_CHUNK_METRES), at = FX_INT(i);
                seam = PG_MAX(seam, fx_abs(world_height(seed, edge, at) - world_height(seed, edge - 1, at)));
                seam = PG_MAX(seam, fx_abs(world_height(seed, at, edge) - world_height(seed, at, edge - 1)));
            }
        CHECK(seam < FX_RATIO(15, 100));  /* no step a foot would notice */

        /* roads stay walkable: never steeper than one to one */
        for (i32 z = -300; z <= 300; z += 2)
            for (i32 x = -300; x <= 300; x += 2) {
                if (world_road_distance(seed, FX_INT(x), FX_INT(z)) > FX_ONE) continue;
                if (world_road_distance(seed, FX_INT(x + 1), FX_INT(z)) > FX_ONE) continue;
                climb = PG_MAX(climb, fx_abs(road_top(seed, FX_INT(x + 1), FX_INT(z)) - road_top(seed, FX_INT(x), FX_INT(z))));
            }
        /* water does not run up mountains: brooks keep to their valleys */
        u32 wet = 0, steep = 0;
        for (i32 z = -300; z <= 300; z += 2)
            for (i32 x = -300; x <= 300; x += 2) {
                BrookSample b = world_brook(seed, FX_INT(x), FX_INT(z));
                if (b.strength <= FX_RATIO(1, 10) || b.dist > WORLD_BROOK_HALF_WIDTH) continue;
                fx fall = fx_abs(world_height(seed, b.cx + b.dx, b.cz + b.dz) - world_height(seed, b.cx - b.dx, b.cz - b.dz));
                wet++;
                steep += fall > FX_RATIO(12, 10);   /* over two metres */
            }
        CHECK(wet > 50 && steep * 50 < wet);
        if (climb >= FX_ONE) fprintf(stderr, "steepest road %.2f\n", (double)fx_to_float(climb));
        CHECK(climb < FX_ONE);
    }
}

/* Cliffs slow a climb and let a mage who runs over the edge fall. */
static void test_cliffs(void)
{
    SimState *s = new_sim(42);
    s->next_spawn_tick = 0xFFFFFFFFu;
    /* a wall that rises towards +x: at least 7 m within 3 m, level above */
    i32 wx = 0, wz = 0;
    for (i32 z = -600; z <= 600 && !wx; z += 3)
        for (i32 x = -600; x <= 600 && !wx; x += 1) {
            fx low = world_height(s->world_seed, FX_INT(x), FX_INT(z)), high = world_height(s->world_seed, FX_INT(x + 3), FX_INT(z));
            fx beyond = world_height(s->world_seed, FX_INT(x + 6), FX_INT(z));
            if (high - low > FX_INT(7) && fx_abs(beyond - high) < FX_INT(2)) { wx = x; wz = z; }
        }
    CHECK(wx != 0);
    Entity *p = &s->entities[s->player.entity_index];

    /* up: a wall is climbed hand over hand while the mage pushes, no faster */
    p->pos = v3fx(FX_INT(wx), sim_ground_at(s, FX_INT(wx), FX_INT(wz)), FX_INT(wz));
    p->vel = v3fx(0, 0, 0);
    fx from = p->pos.y;
    for (int t = 0; t < 60; ++t) {
        p->vel.x = FX_RATIO(125, 1000);
        p->vel.y -= s->player.grounded ? 0 : TUNE_PLAYER_GRAVITY;
        sim_move_and_collide(s, p);
        CHECK(p->pos.y >= sim_ground_at(s, p->pos.x, p->pos.z));
    }
    CHECK(p->pos.y - from > FX_INT(1) && p->pos.y - from < FX_INT(8));

    /* down: over the edge, through the air, and safe on the ground below */
    p->pos = v3fx(FX_INT(wx + 5), sim_ground_at(s, FX_INT(wx + 5), FX_INT(wz)), FX_INT(wz));
    p->vel = v3fx(0, 0, 0);
    from = p->pos.y;
    s->player.grounded = 1;
    bool fell = false;
    for (int t = 0; t < 180; ++t) {
        if (p->pos.x > FX_INT(wx - 3)) { p->vel.x = -FX_RATIO(125, 1000); p->vel.z = 0; }
        sim_step(s, &(SimInput){ 0 });
        p = &s->entities[s->player.entity_index];
        fell = fell || !s->player.grounded;
        CHECK(p->pos.y >= sim_ground_at(s, p->pos.x, p->pos.z));
    }
    CHECK(fell && s->player.grounded);
    CHECK(from - p->pos.y > FX_INT(5));
    free(s);
}

/* The first wall across x of `blocks` blocks, three columns wide, with an easy
 * run-up of three; nothing solid near. */
static bool find_wall(const SimState *s, i32 blocks, fx *x, fx *z)
{
    for (i32 j = -700; j < 700; ++j)
        for (i32 i = -700; i < 700; ++i) {
            fx wx = i * WORLD_BLOCK, wz = j * WORLD_BLOCK + WORLD_BLOCK / 2;
            fx low = sim_ground_at(s, wx - WORLD_BLOCK / 2, wz);
            bool fits = sim_ground_at(s, wx + WORLD_BLOCK / 2, wz) - low == blocks * WORLD_BLOCK;
            for (i32 b = -1; b <= 1 && fits; ++b)
                for (i32 a = -3; a <= 1 && fits; ++a) {
                    fx top = sim_ground_at(s, wx + a * WORLD_BLOCK + WORLD_BLOCK / 2, wz + b * WORLD_BLOCK);
                    if (a == 0)      fits = top == low + blocks * WORLD_BLOCK;
                    else if (a == 1) fits = top > low;
                    else             fits = top == low || (a < -1 && top == low - WORLD_BLOCK);
                }
            Vec3fx at = v3fx(wx, 0, wz);
            if (!fits || world_resolve_circle(s->world_seed, &at, NULL, FX_INT(1))) continue;
            *x = wx;
            *z = wz;
            return true;
        }
    return false;
}

/* Runs a mage at a wall for `ticks`, jumping at once when `jump`. */
static fx run_at_wall(SimState *s, fx x, fx z, int ticks, bool jump)
{
    Entity *p = &s->entities[s->player.entity_index];
    p->pos = v3fx(x - WORLD_BLOCK * 5 / 2, sim_ground_at(s, x - WORLD_BLOCK * 5 / 2, z), z);
    p->vel = v3fx(0, jump ? TUNE_PLAYER_JUMP_SPEED : 0, 0);
    s->player.grounded = !jump;
    for (int t = 0; t < ticks; ++t) {
        p->vel.x = FX_RATIO(4, 60);
        if (!s->player.grounded) p->vel.y -= TUNE_PLAYER_GRAVITY;
        sim_move_and_collide(s, p);
    }
    return p->pos.x - x;
}

/* One block is a step, more is a wall: over it by a jump or, slowly, by climbing. */
static void test_blocks(void)
{
    /* rounded to the nearest block, below zero too, and the same across the metre */
    CHECK(world_block_level(0, 0, 0, 0, 0, 0) == 0);
    CHECK(world_block_level(-FX_ONE, -FX_ONE, -FX_ONE, -FX_ONE, 3, 3) == -4);
    CHECK(world_block_level(0, FX_ONE, 0, FX_ONE, 0, 2) == 1 && world_block_level(0, FX_ONE, 0, FX_ONE, 3, 0) == 4);
    CHECK(world_block_level(-FX_RATIO(2, 10), -FX_RATIO(2, 10), -FX_RATIO(2, 10), -FX_RATIO(2, 10), 1, 1) == -1);

    SimState *s = new_sim(42);
    fx worst = 0;
    for (i32 z = -200; z < 200; z += 7)
        for (i32 x = -200; x < 200; x += 7) {
            fx px = FX_INT(x) + WORLD_BLOCK * (x & 3) + WORLD_BLOCK / 2, pz = FX_INT(z) + WORLD_BLOCK * (z & 3) + WORLD_BLOCK / 2;
            fx top = world_block_top(s->world_seed, px, pz);
            CHECK(top % WORLD_BLOCK == 0);
            CHECK(top == world_block_top(s->world_seed, px + WORLD_BLOCK / 2 - 1, pz - WORLD_BLOCK / 2));
            if (fx_abs(world_height(s->world_seed, FX_INT(x), FX_INT(z)) - world_height(s->world_seed, FX_INT(x + 1), FX_INT(z))) < FX_HALF)
                worst = PG_MAX(worst, fx_abs(top - world_height(s->world_seed, px, pz)));
        }
    CHECK(worst < FX_HALF);

    /* level ground up to the wall and beyond it, so 40 ticks at 4 m/s go 2.6 m */
    fx x = 0, z = 0;
    for (u32 i = 0; i < s->entity_count; ++i) if (s->entities[i].kind != ENTITY_PLAYER) s->entities[i].flags = 0;
    CHECK(find_wall(s, 1, &x, &z));
    CHECK(run_at_wall(s, x, z, 14, false) > 0 && s->player.grounded);
    CHECK(find_wall(s, 2, &x, &z));
    CHECK(run_at_wall(s, x, z, 12, false) <= -TUNE_FOOT_REACH && !s->player.grounded);   /* stopped, and climbing */
    CHECK(run_at_wall(s, x, z, 24, false) > 0);
    CHECK(run_at_wall(s, x, z, 14, true) > 0);

    /* a monster goes the same way, and falls when it lets go */
    s->entities[s->player.entity_index].pos.x += FX_INT(30);
    fx start = x - WORLD_BLOCK * 5 / 2;
    Entity *m = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, v3fx(start, sim_ground_at(s, start, z), z));
    for (int t = 0; t < 30; ++t) { m->vel = v3fx(FX_RATIO(4, 60), 0, 0); sim_move_and_collide(s, m); }
    CHECK(m->pos.x > x && m->pos.y >= sim_ground_at(s, m->pos.x, m->pos.z));
    m->pos.y += FX_INT(2);
    for (int t = 0; t < 10; ++t) { m->vel = v3fx(0, 0, 0); sim_move_and_collide(s, m); }
    fx rest = sim_ground_at(s, m->pos.x, m->pos.z);   /* a foot on the edge of a block is enough */
    for (int k = -1; k <= 1; k += 2) {
        rest = PG_MAX(rest, sim_ground_at(s, m->pos.x + k * TUNE_FOOT_REACH, m->pos.z));
        rest = PG_MAX(rest, sim_ground_at(s, m->pos.x, m->pos.z + k * TUNE_FOOT_REACH));
    }
    CHECK(m->pos.y == rest);
    free(s);
}

/* From anywhere, in any direction: nobody is held by the land. */
static void test_blocks_never_trap(void)
{
    SimState *s = new_sim(42);
    for (u32 i = 0; i < s->entity_count; ++i) if (s->entities[i].kind != ENTITY_PLAYER) s->entities[i].flags = 0;
    Entity *p = &s->entities[s->player.entity_index];
    Rng rng;
    rng_seed(&rng, 9, 1);
    for (int n = 0; n < 150; ++n) {
        fx x = rng_range(&rng, -FX_INT(600), FX_INT(600));
        fx z = rng_range(&rng, -FX_INT(600), FX_INT(600));
        Vec3fx way = v3fx_scale(sim_forward((Angle)rng_range(&rng, 0, ANGLE_FULL_TURN - 1)), FX_RATIO(125, 1000));
        if (plots_near(s->world_seed, x, z, FX_ONE)) continue;   /* who starts in a parlour needs its door */
        p->pos = v3fx(x, sim_ground_at(s, x, z), z);
        p->vel = v3fx(0, 0, 0);
        s->player.grounded = 1;
        for (int t = 0; t < 900; ++t) {
            p->vel.x = way.x;
            p->vel.z = way.z;
            if (!s->player.grounded) p->vel.y -= TUNE_PLAYER_GRAVITY;
            /* around trees and rocks as a player would */
            if (t % 90 > 60) { p->vel.x = way.z; p->vel.z = -way.x; }
            sim_move_and_collide(s, p);
            CHECK(p->pos.y >= sim_ground_at(s, p->pos.x, p->pos.z));
        }
        fx dx = p->pos.x - x, dz = p->pos.z - z;
        CHECK(fx_abs(dx) + fx_abs(dz) > FX_INT(15) || plots_near(s->world_seed, p->pos.x, p->pos.z, FX_ONE));   /* a town's wall may stop it */
    }
    free(s);
}

/* Walks the mage in a straight line; false if something is in the way. */
static bool walks_to(SimState *s, Entity *p, Vec3fx to)
{
    const fx pace = FX_RATIO(1, 10);
    const i32 patience = 60 + 4 * sim_distance_xz(p->pos, to) / pace;
    for (i32 t = 0; t < patience; ++t) {
        const Vec3fx d = v3fx(to.x - p->pos.x, 0, to.z - p->pos.z);
        const fx dist = v3fx_length_xz(d);
        if (dist < FX_RATIO(5, 100)) return fx_abs(p->pos.y - to.y) <= 2 * WORLD_BLOCK;
        const Vec3fx v = v3fx_scale(v3fx_normalize_xz(d), PG_MIN(pace, dist));
        p->vel = v3fx(v.x, s->player.grounded ? 0 : p->vel.y - TUNE_PLAYER_GRAVITY, v.z);
        sim_move_and_collide(s, p);
    }
    /* a corner of the way may lie closer to a wall than a body gets */
    return sim_distance_xz(p->pos, to) < FX_RATIO(20, 100) && fx_abs(p->pos.y - to.y) <= 2 * WORLD_BLOCK;
}

/* From outside through the door to every bed, counter, lectern and tower:
 * what building_path says must be true for the feet of a mage. */
static void test_buildings_are_open(void)
{
    static const SiteKind KINDS[4] = { SITE_VILLAGE, SITE_TOWN, SITE_CASTLE, SITE_RUIN };
    SimState *s = new_sim(42);
    Entity *p = &s->entities[s->player.entity_index];
    for (u32 i = 0; i < s->entity_count; ++i) if (&s->entities[i] != p) s->entities[i].flags = 0;
    u32 houses = 0, walked = 0, stuck = 0;
    for (int k = 0; k < 4; ++k) {
        Site site;
        CHECK(find_site(s->world_seed, KINDS[k], &site));
        const u32 count = world_site_layout(s->world_seed, &site)->building_count;
        for (u32 i = 0; i < count; ++i) {
            const Building b = world_site_layout(s->world_seed, &site)->buildings[i];
            BuildingSpot spot[BUILDING_MAX_SPOTS];
            BlockGrid grid;
            const u32 spots = building_spots(&b, spot, BUILDING_MAX_SPOTS);
            if (spots < 2 || !building_cut(&b, &grid)) continue;
            houses++;
            for (u32 j = 1; j < spots; ++j) {
                Vec3fx way[64];
                const Vec3fx door = v3fx(spot[0].x, spot[0].y, spot[0].z);
                const u32 n = building_path(&grid, door, v3fx(spot[j].x, spot[j].y, spot[j].z), way, 64);
                if (n == 0) {
                    fprintf(stderr, "building kind %u seed %u decay %u: no way to spot %u, kind %u\n", b.kind, b.seed, b.decay, j, spot[j].kind);
                    stuck++;
                    continue;
                }
                p->pos = door;
                p->pos.y = sim_floor_at(s, door);
                s->player.grounded = 1;
                bool there = true;
                u32 w = 0;
                for (; there && w < n; ++w) there = walks_to(s, p, way[w]);
                walked++;
                if (there) continue;
                stuck++;
                if (stuck < 12) fprintf(stderr, "%s %u, building %u kind %u turn %u: spot %u kind %u, corner %u of %u: at %.2f %.2f %.2f, wants %.2f %.2f %.2f\n",
                    site_is_settlement(&site) ? "settlement" : "site", site.kind, i, b.kind, b.turn, j, spot[j].kind, w, n,
                    fx_to_float(p->pos.x), fx_to_float(p->pos.y), fx_to_float(p->pos.z), fx_to_float(way[w - 1].x), fx_to_float(way[w - 1].y), fx_to_float(way[w - 1].z));
            }
            block_grid_free(&grid);
        }
    }
    printf("buildings: %u entered, %u places walked to\n", houses, walked);
    CHECK(houses > 15 && stuck == 0);
    free(s);
}

/* Walks the mage about in and around every kind of building, in any direction:
 * the body stays out of the blocks that are drawn. */
static void test_bodies_stay_out_of_walls(void)
{
    u32 seen[BUILD_KIND_COUNT] = { 0 }, ticks = 0, inside = 0, hung = 0;
    SimState *s = new_sim(42);
    Entity *p = &s->entities[s->player.entity_index];
    for (u32 i = 0; i < s->entity_count; ++i) if (&s->entities[i] != p) s->entities[i].flags = 0;
    Rng rng;
    rng_seed(&rng, 9, 2);
    for (i32 cz = -5; cz <= 5; ++cz)
        for (i32 cx = -5; cx <= 5; ++cx) {
            Building b[SITE_MAX_BUILDINGS + CELL_MAX_BRIDGES];
            const Site site = world_site(s->world_seed, cx, cz);
            u32 n = site.kind ? world_site_buildings(s->world_seed, &site, b, SITE_MAX_BUILDINGS) : 0;
            n += world_bridges(s->world_seed, cx, cz, b + n, CELL_MAX_BRIDGES);
            for (u32 i = 0; i < n; ++i) {
                if (seen[b[i].kind]++ >= 3) continue;
                for (int k = 0; k < 40; ++k) {
                    Vec3fx at = { 0 };
                    at.x = b[i].x * WORLD_BLOCK + rng_range(&rng, 0, building_size_x(&b[i]) * WORLD_BLOCK);
                    at.z = b[i].z * WORLD_BLOCK + rng_range(&rng, 0, building_size_z(&b[i]) * WORLD_BLOCK);
                    at.y = sim_ground_at(s, at.x, at.z);
                    if (plots_box_solid(s->world_seed, at.x, at.z, TUNE_BODY_SLIM, at.y + WORLD_BLOCK, at.y + TUNE_HEADROOM)) continue;
                    p->pos = at;
                    s->player.grounded = 1;
                    for (int leg = 0; leg < 4; ++leg) {
                        const Vec3fx way = v3fx_scale(sim_forward((Angle)rng_range(&rng, 0, ANGLE_FULL_TURN - 1)), FX_RATIO(12, 100));
                        for (int t = 0; t < 25; ++t) {
                            p->vel = v3fx(way.x, s->player.grounded ? 0 : p->vel.y - TUNE_PLAYER_GRAVITY, way.z);
                            sim_move_and_collide(s, p);
                            ticks++;
                            inside += plots_box_solid(s->world_seed, p->pos.x, p->pos.z, FX_RATIO(15, 100), p->pos.y + 2 * WORLD_BLOCK, p->pos.y + TUNE_NECK_HEIGHT);
                            hung += plots_solid(s->world_seed, v3fx(p->pos.x, p->pos.y + FX_ONE, p->pos.z));
                        }
                    }
                }
            }
        }
    printf("bodies and walls: %u ticks, an arm in the wall in %u, the middle in %u\n", ticks, inside, hung);
    CHECK(ticks > 50000 && inside * 200 < ticks && hung == 0);
    free(s);
}

static void test_world_collision(void)
{
    u64 seed = 77;
    static WorldProp props[WORLD_MAX_PROPS_PER_CHUNK];
    u32 n = world_chunk_props(seed, 2, 2, props, WORLD_MAX_PROPS_PER_CHUNK);
    const WorldProp *tree = NULL;
    for (u32 i = 0; i < n && !tree; ++i) if (props[i].radius > 0) tree = &props[i];
    CHECK(tree != NULL);
    if (!tree) return;

    /* standing inside a trunk gets you pushed out to its edge */
    Vec3fx pos = v3fx(tree->x + FX_RATIO(1, 10), 0, tree->z);
    Vec3fx vel = v3fx(-FX_ONE, 0, 0);
    CHECK(world_resolve_circle(seed, &pos, &vel, FX_RATIO(4, 10)));
    CHECK(v3fx_length_xz(v3fx(pos.x - tree->x, 0, pos.z - tree->z)) >= tree->radius + FX_RATIO(39, 100));
    CHECK(vel.x >= 0);  /* no longer moving into the tree */
    CHECK(world_circle_blocked(seed, v3fx(tree->x, 0, tree->z), FX_RATIO(1, 10)));

    /* collision queries are cheap enough to run for every entity every tick */
    clock_t t0 = clock();
    for (int i = 0; i < 2000; ++i) {
        Vec3fx p = v3fx(FX_INT(i), 0, FX_INT(i / 3));
        world_resolve_circle(seed, &p, NULL, FX_RATIO(4, 10));
    }
    double ms_per_query = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC / 2000.0;
    printf("world collision query: %.3f ms\n", ms_per_query);
    CHECK(ms_per_query < 0.5);
}

static void record_run(Replay *r, u64 seed, int ticks)
{
    SimState *s = new_sim(seed);
    Bot bot;
    bot_init(&bot, seed * 3 + 1);
    replay_begin(r, seed);
    for (int i = 0; i < ticks; ++i) {
        SimInput in = bot_next(&bot);
        sim_step(s, &in);
        replay_record(r, &in, s);
    }
    free(s);
}

static void test_replay_round_trip(void)
{
    const char *path = "test_replay.pgr";
    Replay rec = { 0 }, loaded = { 0 };
    record_run(&rec, 777, 3000);
    CHECK(rec.checkpoint_count == 3000 / REPLAY_CHECKPOINT_INTERVAL);
    CHECK(replay_save(&rec, path) == REPLAY_OK);
    CHECK(replay_load(&loaded, path) == REPLAY_OK);
    CHECK(loaded.input_count == rec.input_count);
    CHECK(loaded.final_hash == rec.final_hash);

    ReplayVerifyResult v = replay_verify(&loaded);
    CHECK(v.ok);
    CHECK(v.ticks == 3000);
    CHECK(v.final_hash == rec.final_hash);

    replay_free(&rec);
    replay_free(&loaded);
    remove(path);
}

static void test_wyrm_stage_replay_round_trip(void)
{
    const char *path = "test_wyrm_replay.pgr";
    Replay rec = { 0 }, loaded = { 0 };
    SimState *s = new_sim(909);
    sim_init_stage(s, 909, CAMPAIGN_STAGE_DROWNED_WYRM);
    replay_begin_stage(&rec, 909, CAMPAIGN_STAGE_DROWNED_WYRM);
    for (int i = 0; i < 120; ++i) {
        SimInput in = { 0 };
        sim_step(s, &in);
        replay_record(&rec, &in, s);
    }
    CHECK(replay_save(&rec, path) == REPLAY_OK);
    CHECK(replay_load(&loaded, path) == REPLAY_OK);
    CHECK(loaded.campaign_stage == CAMPAIGN_STAGE_DROWNED_WYRM);
    CHECK(replay_verify(&loaded).ok);
    free(s); replay_free(&rec); replay_free(&loaded); remove(path);
}

static void test_tampered_replay_is_caught(void)
{
    Replay r = { 0 };
    record_run(&r, 555, 1200);
    /* A cheater nudges the camera by a few degrees at tick 700. */
    r.inputs[700].yaw_delta = (i16)(r.inputs[700].yaw_delta + 500);
    ReplayVerifyResult v = replay_verify(&r);
    CHECK(!v.ok);
    CHECK(v.desync_tick == 720);  /* first checkpoint after the change */
    replay_free(&r);
}

static void test_bad_files_rejected(void)
{
    const char *path = "test_garbage.pgr";
    FILE *f = fopen(path, "wb");
    fputs("definitely not a replay", f);
    fclose(f);
    Replay r = { 0 };
    CHECK(replay_load(&r, path) == REPLAY_ERR_BAD_MAGIC);
    CHECK(replay_load(&r, "does_not_exist.pgr") == REPLAY_ERR_IO);
    remove(path);
}

/* The same 2 seconds of held input at 30 fps and at 144 fps must produce the
 * same game. This is what makes runs on slow and fast PCs comparable. */
static void test_frame_rate_independence(void)
{
    Game *slow = game_create(), *fast = game_create();
    game_start_live(slow, 9);
    game_start_live(fast, 9);
    FrameInput hold_forward = { .move_x = 60, .move_z = 127, .buttons = 0 };

    for (int i = 0; i < 30 * 2; ++i)  game_advance(slow, 1.0 / 30.0,  &hold_forward);
    for (int i = 0; i < 144 * 2; ++i) game_advance(fast, 1.0 / 144.0, &hold_forward);

    /* Float accumulation can leave one side a tick short; compare at the same tick. */
    u32 ticks = PG_MIN(slow->curr.tick, fast->curr.tick);
    CHECK(ticks >= 119);
    SimState *a = new_sim(9), *b = new_sim(9);
    for (u32 t = 0; t < ticks; ++t) { sim_step(a, &slow->replay.inputs[t]); sim_step(b, &fast->replay.inputs[t]); }
    CHECK(sim_hash(a) == sim_hash(b));

    free(a);
    free(b);
    game_destroy(slow);
    game_destroy(fast);
}


/* ------------------------------------------------------- spells and mobs */

static void test_angle_from_xz(void)
{
    double worst = 0;
    for (int i = 0; i < 360; ++i) {
        double r = i * 3.14159265358979 / 180.0;
        fx x = (fx)lround(sin(r) * 5 * FX_ONE), z = (fx)lround(cos(r) * 5 * FX_ONE);
        Angle a = angle_from_xz(x, z);
        double expect = fmod(r / (2 * 3.14159265358979) * 65536.0, 65536.0);
        double err = fabs((double)a - expect);
        if (err > 32768) err = 65536 - err;
        if (err > worst) worst = err;
    }
    CHECK(worst < 50);  /* 50 units = 0.27 degrees */
    CHECK(angle_from_xz(0, 0) == 0);
}

/* An empty field: dummies out of the way, no spawner. Legacy spell tests
 * restore the classic five-spell loadout; new runs start with only two. */
static SimState *new_arena(u64 seed)
{
    SimState *s = new_sim(seed);
    s->player.slot_spell[2] = SPELL_LIGHTNING_STRIKE;
    s->player.slot_spell[3] = SPELL_RAISE_SKELETON;
    s->player.slot_spell[4] = SPELL_CORPSE_EXPLOSION;
    s->next_spawn_tick = UINT32_MAX;
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind == ENTITY_TRAINING_DUMMY) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
    sim_step(s, &(SimInput){ 0 });   /* sweeps them away */
    return s;
}

static Entity *spawn_ahead(SimState *s, MobKind kind, Team team, fx distance)
{
    const Entity *p = sim_player(s);
    return sim_spawn_mob(s, kind, team, v3fx(p->pos.x, 0, p->pos.z + distance));
}

static u32 count_kind(const SimState *s, EntityKind kind, Team team)
{
    u32 n = 0;
    for (u32 i = 0; i < s->entity_count; ++i) n += s->entities[i].kind == kind && s->entities[i].team == team;
    return n;
}

static void test_mob_hurts_and_kills_player(void)
{
    SimState *s = new_arena(21);
    const MobDef *d = mob_def(MOB_GHOUL);
    Entity *g = spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, FX_RATIO(12, 10));
    i32 damage = g->damage;
    i32 hp = sim_player(s)->health;

    /* Nothing lands before the windup is over: that is the dodge window. */
    step_n(s, (SimInput){ 0 }, (int)d->windup_ticks - 1);
    CHECK(sim_player(s)->health == hp);
    step_n(s, (SimInput){ 0 }, 2);
    CHECK(sim_player(s)->health == hp - damage);

    step_n(s, (SimInput){ 0 }, 60 * 30);
    CHECK(sim_player(s)->health == 0);
    bool death_event = false;
    for (u32 i = 0; i < SIM_MAX_EVENTS; ++i) death_event |= s->events[i].type == SIM_EVENT_PLAYER_DEATH;
    CHECK(death_event || s->event_count > SIM_MAX_EVENTS);

    /* The dead do not walk or cast. */
    Vec3fx at = sim_player(s)->pos;
    step_n(s, (SimInput){ .move_z = 127, .buttons = BUTTON_PRIMARY }, 30);
    CHECK(sim_player(s)->pos.z == at.z && s->player.damage_dealt == 0);
    free(s);
}

static void test_dash_dodges_windup(void)
{
    SimState *s = new_arena(22);
    spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, FX_RATIO(12, 10));
    i32 hp = sim_player(s)->health;
    step_n(s, (SimInput){ 0 }, 4);                                    /* the windup starts */
    step_n(s, (SimInput){ .move_z = -127, .buttons = BUTTON_DASH }, 1);  /* dash back */
    step_n(s, (SimInput){ .move_z = -127 }, (int)mob_def(MOB_GHOUL)->windup_ticks);
    CHECK(sim_player(s)->health == hp);
    free(s);
}

static void test_lightning_strike(void)
{
    SimState *s = new_arena(23);
    Entity *g = spawn_ahead(s, MOB_TROLL, TEAM_MONSTER, FX_INT(9));
    g->flags &= (u16)~ENTITY_FLAG_SOLID;
    u32 id = g->id;
    i32 hp = g->health;
    u32 delay = spell_def(SPELL_LIGHTNING_STRIKE)->delay_ticks;

    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    CHECK(count_kind(s, ENTITY_STRIKE, TEAM_PLAYER) == 1);
    step_n(s, (SimInput){ 0 }, (int)delay - 2);
    CHECK(find_entity(s, id)->health == hp);                          /* still telegraphing */
    step_n(s, (SimInput){ 0 }, 2);
    CHECK(count_kind(s, ENTITY_STRIKE, TEAM_PLAYER) == 0);
    CHECK(is_valid_hit(s, SPELL_LIGHTNING_STRIKE, hp - find_entity(s, id)->health));
    free(s);
}

static void test_raise_skeleton(void)
{
    SimState *s = new_arena(24);
    Entity *g = spawn_ahead(s, MOB_TROLL, TEAM_MONSTER, FX_INT(7));
    g->max_health = g->health = 100000;
    g->damage = 0;
    u32 id = g->id;

    SimInput raise = { .buttons = BUTTON_SPELL_4 };
    u32 cd = spell_def(SPELL_RAISE_SKELETON)->cooldown_ticks;
    for (int i = 0; i < 4; ++i) step_n(s, raise, (int)cd);
    CHECK(count_kind(s, ENTITY_MOB, TEAM_PLAYER) == 3);              /* the oldest made room */

    step_n(s, (SimInput){ 0 }, 120);
    CHECK(find_entity(s, id)->health < 100000);
    CHECK(s->player.damage_dealt > 0);                               /* minion damage counts */

    step_n(s, (SimInput){ 0 }, (int)spell_def(SPELL_RAISE_SKELETON)->summon_life_ticks);
    CHECK(count_kind(s, ENTITY_MOB, TEAM_PLAYER) == 0);              /* crumbled */
    free(s);
}

static void test_corpse_explosion(void)
{
    SimState *s = new_arena(25);
    SimInput burst = { .buttons = BUTTON_SPELL_5 };
    sim_step(s, &burst);
    CHECK(s->player.spell_cooldown_left[4] == 0 && s->player.cast_anim_ticks == 0);  /* no corpse: no cast */

    Entity *victim = spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, FX_INT(6));
    Entity *bystander = spawn_ahead(s, MOB_TROLL, TEAM_MONSTER, FX_RATIO(75, 10));
    bystander->damage = victim->damage = 0;
    bystander->resist[DAMAGE_PHYSICAL] = 0;   /* resistances have their own test */
    u32 by_id = bystander->id;
    i32 victim_max = victim->max_health;
    sim_apply_damage(s, victim, (Hit){ .amount = victim->health, .team = TEAM_PLAYER, .type = DAMAGE_NECROTIC, .penetration = 100 });
    sim_step(s, &(SimInput){ 0 });
    CHECK(count_kind(s, ENTITY_CORPSE, TEAM_NEUTRAL) == 1);
    CHECK(s->player.kills == 1);
    /* This test isolates corpse damage; Bloodrush has its own test below. */
    s->player.fury_stacks = 0;
    s->player.fury_ticks_left = 0;

    i32 hp = find_entity(s, by_id)->health;
    sim_step(s, &burst);
    CHECK(count_kind(s, ENTITY_CORPSE, TEAM_NEUTRAL) == 0);
    i32 bonus = victim_max * (i32)spell_def(SPELL_CORPSE_EXPLOSION)->corpse_health_percent / 100;
    CHECK(is_valid_hit(s, SPELL_CORPSE_EXPLOSION, hp - find_entity(s, by_id)->health - bonus));
    free(s);
}

static void test_resistances(void)
{
    SimState *s = new_arena(27);
    Entity *g = spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, FX_INT(6));
    i32 plain_health = g->max_health;
    CHECK(g->resist[DAMAGE_NECROTIC] == 25 && g->corruption == CORRUPTION_NONE);

    sim_corrupt_mob(g, CORRUPTION_BLIGHT);
    CHECK(g->corruption == CORRUPTION_BLIGHT && g->damage_type == DAMAGE_NECROTIC);
    CHECK(g->max_health == plain_health * 140 / 100 && g->health == g->max_health);
    CHECK(g->resist[DAMAGE_PHYSICAL] == 10);
    CHECK(g->resist[DAMAGE_NECROTIC] == MOB_RESIST_MAX);            /* 25 + 75, capped */
    CHECK(g->resist[DAMAGE_LIGHTNING] == -30);

    Hit necro = { .amount = 100, .team = TEAM_PLAYER, .type = DAMAGE_NECROTIC };
    Hit bolt  = { .amount = 100, .team = TEAM_PLAYER, .type = DAMAGE_LIGHTNING };
    CHECK(sim_resisted_damage(g, necro) == 10);
    CHECK(sim_resisted_damage(g, bolt) == 130);                       /* weak to lightning */
    necro.penetration = 50;
    CHECK(sim_resisted_damage(g, necro) == 60);
    necro.penetration = 100;
    CHECK(sim_resisted_damage(g, necro) == 100);                      /* never below 0 resistance */
    bolt.penetration = 100;
    CHECK(sim_resisted_damage(g, bolt) == 130);                       /* weakness stays */
    CHECK(sim_resisted_damage(g, (Hit){ .amount = 1, .type = DAMAGE_NECROTIC }) == 1);

    /* The damage event tells the renderer what happened. */
    u32 before = s->event_count;
    sim_apply_damage(s, g, (Hit){ .amount = 10, .team = TEAM_PLAYER, .type = DAMAGE_LIGHTNING });
    CHECK(s->event_count == before + 1);
    const SimEvent *ev = &s->events[before % SIM_MAX_EVENTS];
    CHECK(ev->type == SIM_EVENT_DAMAGE && ev->amount == 13);
    CHECK((ev->flags & SIM_EVENT_FLAG_WEAK) && sim_event_damage_type(ev->flags) == DAMAGE_LIGHTNING);

    /* Player resistances come from gear: a robe with +40% necrotic. */
    Item robe = { .present = 1, .slot = ITEM_SLOT_ROBE, .item_level = 1, .affix_count = 1 };
    robe.affixes[0] = (ItemAffix){ .affix = AFFIX_RES_NECROTIC, .value = FX_RATIO(40, 100) };
    s->player.equipped[ITEM_SLOT_ROBE] = robe;
    sim_step(s, &(SimInput){ 0 });
    CHECK(sim_player(s)->resist[DAMAGE_NECROTIC] == 40);
    free(s);
}

/* Packs take the corruption of the land they are made in. Packs are made
 * 40-54 m from the player, further than a corrupted region is wide, so the
 * player is put down at many places, and each monster is checked against the
 * land where it stands (where that is clearly corrupted, or clearly not). */
static void test_corrupted_lands(void)
{
    SimState *s = new_sim(28);
    CHECK(world_corruption(s->world_seed, 0, 0).kind == CORRUPTION_NONE);   /* the clearing is clean */
    CHECK(world_corruption(s->world_seed, FX_INT(60), FX_INT(-40)).kind == CORRUPTION_NONE);
    free(s);

    u32 corrupted[CORRUPTION_COUNT] = { 0 }, plain = 0, wrong = 0;
    const fx margin = FX_RATIO(8, 100);
    for (i32 z = -1536; z <= 1536; z += 96) {
        for (i32 x = -1536; x <= 1536; x += 96) {
            if (corrupted[CORRUPTION_BLIGHT] && corrupted[CORRUPTION_HEX] && plain) break;
            SimState *t = new_sim(28);
            Entity *p = &t->entities[t->player.entity_index];
            p->pos = v3fx(FX_INT(x), sim_ground_at(t, FX_INT(x), FX_INT(z)), FX_INT(z));
            t->next_spawn_tick = t->tick;
            sim_step(t, &(SimInput){ 0 });
            for (u32 i = 0; i < t->entity_count; ++i) {
                const Entity *e = &t->entities[i];
                if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER) continue;
                CorruptionSample c = world_corruption(t->world_seed, e->pos.x, e->pos.z);
                if (c.kind != CORRUPTION_NONE && c.strength >= TUNE_CORRUPT_PACK_STRENGTH + margin) {
                    wrong += e->corruption != c.kind;
                    corrupted[c.kind] += e->corruption == c.kind;
                } else if (c.kind == CORRUPTION_NONE || c.strength < TUNE_CORRUPT_PACK_STRENGTH - margin) {
                    wrong += e->corruption != CORRUPTION_NONE;
                    plain += e->corruption == CORRUPTION_NONE;
                }
            }
            free(t);
        }
    }
    CHECK(wrong == 0);
    CHECK(corrupted[CORRUPTION_BLIGHT] > 0 && corrupted[CORRUPTION_HEX] > 0 && plain > 0);
}

static const Entity *newest_projectile(const SimState *s)
{
    const Entity *found = NULL;
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind == ENTITY_PROJECTILE && s->entities[i].team == TEAM_PLAYER) found = &s->entities[i];
    return found;
}

static void test_camera_aim(void)
{
    SimState *s = new_arena(29);
    CHECK(s->camera_pitch == (i16)TUNE_CAMERA_PITCH_START && s->camera_shoulder == 1);

    /* the view tilts, within limits */
    sim_step(s, &(SimInput){ .pitch_delta = 30000 });
    CHECK(s->camera_pitch == TUNE_CAMERA_PITCH_MAX);
    sim_step(s, &(SimInput){ .buttons = BUTTON_PRIMARY });
    const Entity *up = newest_projectile(s);
    CHECK(up && up->vel.y > 0);                                    /* aimed at the sky: the bolt climbs */

    step_n(s, (SimInput){ .pitch_delta = -30000 }, 30);
    CHECK(s->camera_pitch == TUNE_CAMERA_PITCH_MIN);
    sim_step(s, &(SimInput){ .buttons = BUTTON_PRIMARY });
    const Entity *down = newest_projectile(s);
    CHECK(down && down->vel.y < 0);                                /* aimed at the ground ahead */

    /* Lightning lands under the crosshair: straight ahead of the pivot,
     * on the shoulder's side. */
    step_n(s, (SimInput){ .pitch_delta = (i16)(ANGLE_DEGREES(-30) - s->camera_pitch) }, 1);
    step_n(s, (SimInput){ 0 }, 60);
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    const Entity *strike = NULL;
    for (u32 i = 0; i < s->entity_count; ++i) if (s->entities[i].kind == ENTITY_STRIKE) strike = &s->entities[i];
    CHECK(strike != NULL);
    if (strike) {
        fx ahead = strike->pos.z - sim_player(s)->pos.z;           /* yaw 0 looks down +z */
        fx side  = strike->pos.x - sim_player(s)->pos.x;           /* right shoulder: the mage's right is -x */
        CHECK(ahead > FX_INT(1) && ahead < FX_INT(6));
        CHECK(side < 0);
    }

    /* the shoulder swaps on a press, not while held */
    sim_step(s, &(SimInput){ .buttons = BUTTON_SHOULDER });
    sim_step(s, &(SimInput){ .buttons = BUTTON_SHOULDER });
    CHECK(s->camera_shoulder == -1);
    sim_step(s, &(SimInput){ 0 });
    sim_step(s, &(SimInput){ .buttons = BUTTON_SHOULDER });
    CHECK(s->camera_shoulder == 1);
    free(s);
}

static void test_spawner(void)
{
    SimState *a = new_sim(26), *b = new_sim(26);
    step_n(a, (SimInput){ 0 }, (int)TUNE_SPAWN_FIRST_TICK - 1);
    CHECK(count_kind(a, ENTITY_MOB, TEAM_MONSTER) == 0);             /* the quiet start */
    step_n(a, (SimInput){ 0 }, 2);
    CHECK(count_kind(a, ENTITY_MOB, TEAM_MONSTER) > 0);
    step_n(b, (SimInput){ 0 }, (int)TUNE_SPAWN_FIRST_TICK + 1);
    CHECK(sim_hash(a) == sim_hash(b));

    /* Every pack spawns well outside the clearing, then comes hunting. */
    for (u32 i = 0; i < a->entity_count; ++i) {
        const Entity *e = &a->entities[i];
        if (e->kind != ENTITY_MOB) continue;
        CHECK(sim_distance_xz(e->pos, sim_player(a)->pos) > FX_INT(20));
    }
    free(a);
    free(b);
}


/* ------------------------------------------------------------ spell craft */

static SpellRune srune(SpellRuneKind kind, u16 power) { return (SpellRune){ (u8)kind, RARITY_BLUE, power, 0 }; }
static SpellRune grune(SpellRuneKind kind) { return (SpellRune){ (u8)kind, RARITY_GREEN, 100, 0 }; }
/* violet: star edges on both inner sides, fits on anything below it */
static SpellRune vrune(SpellRuneKind kind, u16 power) { return (SpellRune){ (u8)kind, RARITY_VIOLET, power, 0 }; }

static void test_spellcraft_resolve(void)
{
    SpellEffects e;
    /* Ember core, two bridge stones in Ring I, Detonate across them in Ring II */
    SpellRune c[CIRCLE_SLOTS] = { 0 };
    c[0] = srune(SRUNE_EMBER_SIGIL, 100);
    c[1] = vrune(SRUNE_FLOW_STONE, 100);
    c[2] = vrune(SRUNE_FLOW_STONE, 100);
    c[4] = vrune(SRUNE_DETONATE, 100);
    spellcraft_resolve(c, SPELL_GRAVE_BOLT, &e);
    CHECK(e.has_element && e.element == DAMAGE_FIRE);
    CHECK(e.group_count[GROUP_EMBER] == 2);
    CHECK(e.ignite == 40 + 25);                 /* the sigil, plus the Ember bonus for two */
    CHECK(e.detonate_damage == 50 && e.detonate_radius == FX_INT(2));
    CHECK(e.more_cast_speed == -3);             /* 0.95 x 1.06 x 1.06 x 0.90 */

    /* the milestone; Pyre rests only on Detonate, its own group: resonance */
    c[7] = vrune(SRUNE_PYRE, 100);
    CHECK(circle_resonant(c, 7) && !circle_resonant(c, 4));
    spellcraft_resolve(c, SPELL_GRAVE_BOLT, &e);
    CHECK(e.detonate_radius == FX_INT(3) && e.pyre_damage == 150);   /* 60 x 1.25, doubled */

    /* a piece with nothing below it carries no power and does nothing */
    SpellRune lone[CIRCLE_SLOTS] = { 0 };
    lone[7] = vrune(SRUNE_PYRE, 100);
    bool powered[CIRCLE_SLOTS];
    circle_powered(lone, spell_def(SPELL_GRAVE_BOLT), powered);
    CHECK(!powered[7]);
    spellcraft_resolve(lone, SPELL_GRAVE_BOLT, &e);
    CHECK(e.pyre_damage == 0 && e.group_count[GROUP_EMBER] == 0);

    /* power scales the main number */
    SpellRune hot[CIRCLE_SLOTS] = { srune(SRUNE_EMBER_SIGIL, 150) };
    spellcraft_resolve(hot, SPELL_GRAVE_BOLT, &e);
    CHECK(e.ignite == 60 && e.group_count[GROUP_EMBER] == 1 && e.detonate_damage == 0);

    /* the same rune twice counts once, Splinter does not fit a cone */
    SpellRune odd[CIRCLE_SLOTS] = { 0 };
    odd[1] = vrune(SRUNE_CHAIN, 100);
    odd[2] = vrune(SRUNE_CHAIN, 100);
    odd[3] = vrune(SRUNE_SPLINTER, 100);
    spellcraft_resolve(odd, SPELL_HEX_SLAM, &e);
    CHECK(e.group_count[GROUP_STORM] == 1 && e.group_count[GROUP_FROST] == 0 && e.splinters == 0);
    CHECK(!spell_rune_fits(SRUNE_SPLINTER, SPELL_HEX_SLAM) && spell_rune_fits(SRUNE_SPLINTER, SPELL_LIGHTNING_STRIKE));

    /* storm milestone: Chain reaches further and keeps its damage */
    SpellRune storm[CIRCLE_SLOTS] = { 0 };
    storm[0] = srune(SRUNE_STORM_SIGIL, 100);
    storm[1] = vrune(SRUNE_CHAIN, 100);
    storm[2] = vrune(SRUNE_FLOW_STONE, 100);
    storm[4] = vrune(SRUNE_FORCE_STONE, 100);
    storm[7] = vrune(SRUNE_STORMCALL, 100);
    spellcraft_resolve(storm, SPELL_GRAVE_BOLT, &e);
    CHECK(e.chain_targets == 4 && e.chain_damage == 100 && e.crit_chance == 5);
    CHECK(e.stormcall_damage == 80 && e.more_damage == 8);

    /* a full ring closes: Ring I gives 15% more damage */
    SpellRune full[CIRCLE_SLOTS] = { 0 };
    full[1] = vrune(SRUNE_AMBUSH, 100);
    full[2] = vrune(SRUNE_FOCUS_STONE, 100);
    full[3] = vrune(SRUNE_FOCUS_STONE, 100);
    spellcraft_resolve(full, SPELL_GRAVE_BOLT, &e);
    CHECK(e.rings_closed == CIRCLE_RING_BIT(CIRCLE_RING_INNER) && e.more_damage == 15 && e.crit_chance == 6);

    /* rings open with age, rebuilds cost more every time */
    CHECK(circle_open_rings(0) == 2);
    CHECK(circle_open_rings(6 * AGE_TICKS_PER_YEAR) == 3);
    CHECK(circle_open_rings(15 * AGE_TICKS_PER_YEAR) == 4);
    CHECK(spellcraft_rebuild_cost(0) == 50 && spellcraft_rebuild_cost(1) == 100 && spellcraft_rebuild_cost(3) == 350);

    /* drops: valid kinds, power by rarity, stronger with age */
    Rng r;
    rng_seed(&r, 9, 1);
    u32 young = 0, old = 0;
    for (int i = 0; i < 400; ++i) {
        SpellRune a, b;
        spell_rune_generate(&a, &r, 0, FX_ONE);
        spell_rune_generate(&b, &r, 20, FX_ONE);
        CHECK(a.kind > SRUNE_NONE && a.kind < SRUNE_KIND_COUNT && a.rarity < RARITY_COUNT && !a.flipped);
        CHECK(a.power >= 80 && a.power <= 160);
        young += a.power;
        old += b.power;
    }
    CHECK(old > young);
}

/* The puzzle: rings, edges, turning a piece over, building from the core out. */
static void test_spell_circle_fit(void)
{
    const SpellDef *bolt = spell_def(SPELL_GRAVE_BOLT);   /* necrotic core: ports arc, wave, arc */
    const SpellDef *slam = spell_def(SPELL_HEX_SLAM);     /* physical core: tooth, arc, thorn */
    SpellRune c[CIRCLE_SLOTS] = { 0 };

    CHECK(circle_check_place(c, bolt, 2, 1, grune(SRUNE_FOCUS_STONE)).fit == FIT_OK);     /* arc on arc */
    CHECK(circle_check_place(c, bolt, 2, 1, grune(SRUNE_SPLINTER)).fit == FIT_EDGE_BELOW); /* wave on arc */
    CHECK(circle_check_place(c, bolt, 2, 2, grune(SRUNE_SPLINTER)).fit == FIT_OK);         /* wave on wave */
    CHECK(circle_check_place(c, bolt, 2, 0, grune(SRUNE_CHAIN)).fit == FIT_WRONG_RING);    /* the core takes sigils */
    CHECK(circle_check_place(c, bolt, 2, 1, grune(SRUNE_PYRE)).fit == FIT_WRONG_RING);     /* triggers sit outside */
    CHECK(circle_check_place(c, bolt, 2, 4, grune(SRUNE_DETONATE)).fit == FIT_LOCKED);    /* Ring II: later in life */
    CHECK(circle_check_place(c, bolt, 4, 7, vrune(SRUNE_PYRE, 100)).fit == FIT_NOTHING_BELOW);
    CHECK(circle_check_place(c, slam, 2, 1, vrune(SRUNE_SPLINTER, 100)).fit == FIT_WRONG_SHAPE);

    /* turning a piece over swaps its left and right edges */
    SpellRune focus = grune(SRUNE_FOCUS_STONE);           /* inner arc, thorn */
    CHECK(circle_check_place(c, slam, 2, 3, focus).fit == FIT_EDGE_BELOW);
    focus.flipped = 1;
    CHECK(circle_check_place(c, slam, 2, 3, focus).fit == FIT_OK);
    /* blue runes have a star as left inner edge */
    CHECK(circle_check_place(c, bolt, 2, 1, srune(SRUNE_SPLINTER, 100)).fit == FIT_OK);

    /* a rune once per circle, bridge stones as often as they fit */
    c[1] = vrune(SRUNE_AMBUSH, 100);
    CHECK(circle_check_place(c, bolt, 2, 3, vrune(SRUNE_AMBUSH, 100)).fit == FIT_TWICE);
    c[1] = grune(SRUNE_FOCUS_STONE);
    c[2] = vrune(SRUNE_FLOW_STONE, 100);
    CHECK(circle_check_place(c, bolt, 2, 3, vrune(SRUNE_FLOW_STONE, 100)).fit == FIT_OK);

    /* Ring II bridges two Ring I pieces: Focus' right edge tooth, Flow's left edge arc */
    CHECK(circle_check_place(c, bolt, 3, 4, grune(SRUNE_DEEP_FREEZE)).fit == FIT_EDGE_BELOW);  /* wants wave first */
    CHECK(circle_check_place(c, bolt, 3, 4, grune(SRUNE_FLOW_STONE)).fit == FIT_EDGE_BELOW);
    SpellRune haste = grune(SRUNE_HASTE);                 /* inner arc, tooth */
    CHECK(circle_check_place(c, bolt, 3, 4, haste).fit == FIT_EDGE_BELOW);
    c[4] = vrune(SRUNE_HASTE, 100);
    CHECK(circle_check_remove(c, 1).fit == FIT_HOLDS_PIECES && circle_check_remove(c, 4).fit == FIT_OK);

    /* a new core must still hold what rests on it */
    CHECK(circle_check_place(c, bolt, 2, 0, grune(SRUNE_STORM_SIGIL)).fit == FIT_EDGE_ABOVE);
    CHECK(circle_check_place(c, bolt, 2, 0, grune(SRUNE_GRAVE_SIGIL)).fit == FIT_OK);
    CHECK(circle_element(c, bolt) == DAMAGE_NECROTIC);

    /* geometry: who rests on whom */
    u8 below[2], above[3];
    CHECK(circle_below(4, below) == 2 && below[0] == 1 && below[1] == 2);
    CHECK(circle_below(12, below) == 1 && below[0] == 6);
    CHECK(circle_above(1, above) == 2 && circle_above(CIRCLE_CORE, above) == 3);
}

static void test_altars(void)
{
    u64 seed = rng_derive_seed(77, "world");
    Altar a, b;
    CHECK(altar_in_cell(seed, 0, 0, &a));
    CHECK(altar_in_cell(seed, 0, 0, &b) && a.x == b.x && a.z == b.z);   /* a pure function */
    fx d = v3fx_length_xz(v3fx(a.x, 0, a.z));
    CHECK(d > FX_INT(12) && d < WORLD_SPAWN_CLEARING);                   /* at the clearing's edge */
    CHECK(altar_in_reach(seed, a.x + FX_INT(2), a.z) && !altar_in_reach(seed, a.x + FX_INT(4), a.z));

    /* further out: most cells have one, never inside a trunk, never near the cell edge */
    int found = 0;
    for (i32 cz = -3; cz <= 3; ++cz) {
        for (i32 cx = -3; cx <= 3; ++cx) {
            if (cx == 0 && cz == 0) continue;
            Altar c;
            if (!altar_in_cell(seed, cx, cz, &c)) continue;
            found++;
            CHECK(!world_circle_blocked(seed, v3fx(c.x, 0, c.z), FX_INT(2)));
            CHECK(altar_cell_coord(c.x) == cx && altar_cell_coord(c.z) == cz);
            Altar w;
            CHECK(altar_within(seed, c.x + FX_INT(1), c.z, FX_INT(2), &w) && w.x == c.x);
        }
    }
    CHECK(found >= 40);
}

/* A sim with the player standing next to the first altar. */
static SimState *new_at_altar(u64 seed)
{
    SimState *s = new_arena(seed);
    Altar a;
    altar_in_cell(s->world_seed, 0, 0, &a);
    Entity *p = &s->entities[s->player.entity_index];
    p->pos = v3fx(a.x + FX_INT(2), world_height(s->world_seed, a.x + FX_INT(2), a.z), a.z);
    return s;
}

static void command(SimState *s, SimCommand c, u32 arg)
{
    sim_step(s, &(SimInput){ .command = (u8)c, .command_arg = (u8)arg });
}

/* The Hood of the Tolling Bell: every spell echoes. */
static void wear_hood(SimState *s)
{
    s->player.equipped[relic_def(RELIC_TOLLING_HOOD)->slot] = (Item){
        .present = 1, .slot = relic_def(RELIC_TOLLING_HOOD)->slot, .rarity = RARITY_VIOLET, .item_level = 1, .relic = RELIC_TOLLING_HOOD };
}

/* An echo always comes, however fast the spell, and only ever adds. */
static void test_echo_is_a_gift(void)
{
    /* a held Grave Bolt: with the hood, more damage in ten seconds than without */
    u32 dealt[2];
    for (int with = 0; with < 2; ++with) {
        SimState *s = new_arena(33);
        Entity *g = spawn_ahead(s, MOB_TROLL, TEAM_MONSTER, FX_INT(4));
        g->max_health = g->health = 1000000;
        g->damage = 0;
        if (with) wear_hood(s);
        step_n(s, (SimInput){ .buttons = BUTTON_PRIMARY }, 600);
        dealt[with] = s->player.damage_dealt;
        free(s);
    }
    CHECK(dealt[0] > 0 && dealt[1] > dealt[0] * 105u / 100u);

    /* Umbral Rift: one step, not two */
    SimState *s = new_arena(34);
    s->player.slot_spell[2] = SPELL_UMBRAL_RIFT;
    wear_hood(s);
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    Vec3fx landed = s->entities[s->player.entity_index].pos;
    step_n(s, (SimInput){ 0 }, 60);
    CHECK(s->player.echo_ticks[2] == 0);
    CHECK(sim_distance_xz(landed, s->entities[s->player.entity_index].pos) < FX_ONE);
    free(s);

    /* skeletons: an echo fills the ranks, but no full one crumbles for it */
    s = new_arena(35);
    wear_hood(s);
    step_n(s, (SimInput){ .buttons = BUTTON_SPELL_4 }, 30);
    CHECK(count_kind(s, ENTITY_MOB, TEAM_PLAYER) == 2);
    step_n(s, (SimInput){ .buttons = BUTTON_SPELL_4 }, 90);
    CHECK(count_kind(s, ENTITY_MOB, TEAM_PLAYER) == 3);
    free(s);

    /* Ember Mantle: the echo feeds the fire instead of replacing it */
    s = new_arena(36);
    s->player.slot_spell[2] = SPELL_EMBER_MANTLE;
    wear_hood(s);
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    i32 burn = s->player.mantle_damage;
    step_n(s, (SimInput){ 0 }, 40);
    CHECK(burn > 0 && s->player.mantle_damage > burn);
    free(s);
}

static void test_altar_inscribe(void)
{
    SimState *s = new_at_altar(31);
    PlayerState *ps = &s->player;
    ps->gold = 0;
    ps->rune_pouch[0] = grune(SRUNE_FOCUS_STONE);
    ps->rune_pouch[2] = grune(SRUNE_SPLINTER);
    ps->rune_pouch[3] = srune(SRUNE_STORM_SIGIL, 100);
    ps->rune_pouch[4] = grune(SRUNE_FLOW_STONE);
    ps->rune_pouch[5] = vrune(SRUNE_AMBUSH, 100);
    ps->rune_pouch[6] = grune(SRUNE_FOCUS_STONE);

    /* no gold, no carving */
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(1, 0));
    CHECK(ps->spell_runes[0][1].kind == SRUNE_NONE && ps->rune_pouch[0].kind == SRUNE_FOCUS_STONE);

    ps->gold = 1000;
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(1, 0));
    CHECK(ps->spell_runes[0][1].kind == SRUNE_FOCUS_STONE && ps->rune_pouch[0].kind == SRUNE_NONE);
    CHECK(ps->gold == 950 && ps->rebuilds[0] == 1);

    /* an edge that does not match, a locked ring: refused and free */
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(3, 2));
    CHECK(ps->spell_runes[0][3].kind == SRUNE_NONE && ps->gold == 950);
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(4, 4));
    CHECK(ps->spell_runes[0][4].kind == SRUNE_NONE && ps->gold == 950);
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(2, 2));
    CHECK(ps->spell_runes[0][2].kind == SRUNE_SPLINTER && ps->gold == 850);

    /* replacing a piece puts the old one back where the new one came from */
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(1, 5));
    CHECK(ps->spell_runes[0][1].kind == SRUNE_AMBUSH && ps->rune_pouch[5].kind == SRUNE_FOCUS_STONE);
    CHECK(ps->gold == 650 && ps->rebuilds[0] == 3);

    /* taking one out is a change too; it goes to the first free pouch place */
    command(s, CMD_ALTAR_REMOVE, 2);
    CHECK(ps->spell_runes[0][2].kind == SRUNE_NONE && ps->rune_pouch[0].kind == SRUNE_SPLINTER && ps->gold == 300);

    /* another spell has its own price; the Focus Stone fits Hex Slam only turned over */
    command(s, CMD_ALTAR_SPELL, 1);
    CHECK(ps->altar_spell == 1);
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(3, 6));
    CHECK(ps->spell_runes[1][3].kind == SRUNE_NONE && ps->gold == 300);
    command(s, CMD_ALTAR_INSCRIBE_FLIPPED, cmd_inscribe_arg(3, 6));
    CHECK(ps->spell_runes[1][3].kind == SRUNE_FOCUS_STONE && ps->spell_runes[1][3].flipped && ps->gold == 250);

    /* a Storm core would leave the Focus Stone hanging: refused */
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(CIRCLE_CORE, 3));
    CHECK(ps->spell_runes[1][0].kind == SRUNE_NONE && ps->gold == 250);

    /* away from the altar nothing happens */
    Entity *p = &s->entities[ps->entity_index];
    p->pos.x += FX_INT(60);
    p->pos.z += FX_INT(60);
    CHECK(!sim_player_at_altar(s));
    command(s, CMD_ALTAR_REMOVE, 3);
    CHECK(ps->spell_runes[1][3].kind == SRUNE_FOCUS_STONE && ps->gold == 250);

    command(s, CMD_DISCARD_SPELL_RUNE, 2);
    CHECK(ps->rune_pouch[2].kind == SRUNE_NONE);
    free(s);
}

/* Debug runs: everything open, nothing consumed, every circle can be filled,
 * normal runs keep their hashes, and the replay refuses to be saved. */
static void test_debug_run(void)
{
    SimState *normal = new_sim(77), *s = new_sim(77);
    u64 before = sim_hash(normal);
    CHECK(sim_hash(s) == before);
    CHECK(sim_open_rings(s) == 2 && sim_rune_sockets(s) == 1);

    /* CMD_DEBUG does nothing in a normal run */
    command(normal, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_FILL, 0));
    for (u32 i = 0; i < CIRCLE_SLOTS; ++i) CHECK(normal->player.spell_runes[0][i].kind == SRUNE_NONE);

    sim_enable_debug(s);
    PlayerState *ps = &s->player;
    CHECK(sim_hash(s) != before);
    CHECK(sim_open_rings(s) == CIRCLE_RING_COUNT && sim_rune_sockets(s) == AGE_MAX_RUNE_SOCKETS);
    CHECK(ps->gold == UINT32_MAX);
    /* the first five base spells fill the loadout, every spell is known */
    for (u32 id = SPELL_NONE + 1; id <= PLAYER_SPELL_SLOTS; ++id) {
        bool have = false;
        for (u32 i = 0; i < PLAYER_SPELL_SLOTS; ++i) have |= ps->slot_spell[i] == id;
        CHECK(have);
    }
    CHECK(ps->known_spells == SPELL_KNOWN_ALL);
    for (u32 id = SPELL_NONE + 1; id < SPELL_COUNT; ++id) CHECK(sim_spell_known(s, (SpellId)id));
    CHECK(ps->rune_pouch[0].kind == SRUNE_STORM_SIGIL && ps->rune_pouch[0].rarity == RARITY_VIOLET);

    /* far from any altar, at age 16: Ring III takes a piece, the pouch keeps it */
    Entity *p = &s->entities[ps->entity_index];
    p->pos.x += FX_INT(500);
    CHECK(sim_player_at_altar(s));
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(CIRCLE_CORE, 1));   /* Grave Sigil */
    CHECK(ps->spell_runes[0][0].kind == SRUNE_GRAVE_SIGIL && ps->rune_pouch[1].kind == SRUNE_GRAVE_SIGIL);
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(1, 5));             /* Splinter, violet */
    CHECK(ps->spell_runes[0][1].kind == SRUNE_SPLINTER && ps->rune_pouch[5].kind == SRUNE_SPLINTER && ps->rebuilds[0] == 0);
    command(s, CMD_ALTAR_REMOVE, 1);
    CHECK(ps->spell_runes[0][1].kind == SRUNE_NONE && ps->rune_pouch[5].kind == SRUNE_SPLINTER);

    /* refill: green stones at 250 % */
    command(s, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_POUCH, RARITY_GREEN | 1u << 2 | 3u << 3));
    CHECK(ps->rune_pouch[1].kind == SRUNE_FOCUS_STONE && ps->rune_pouch[1].rarity == RARITY_GREEN && ps->rune_pouch[1].power == 250);
    CHECK(ps->rune_pouch[3].kind == SRUNE_NONE);

    /* fill closes every ring of every spell, in order and at random; clear empties */
    for (u32 slot = 0; slot < PLAYER_SPELL_SLOTS; ++slot)
        for (u32 random = 0; random < 2; ++random) {
            command(s, CMD_ALTAR_SPELL, slot);
            command(s, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_CLEAR, 0));
            if (slot == 0 && random == 0) CHECK(ps->spell_runes[0][0].kind == SRUNE_NONE);
            command(s, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_FILL, random | RARITY_GREEN << 1));
            SpellDef def;
            spell_def_for_sim(s, (SpellId)ps->slot_spell[slot], &def);
            bool powered[CIRCLE_SLOTS];
            circle_powered(ps->spell_runes[slot], &def, powered);
            for (u32 i = 0; i < CIRCLE_SLOTS; ++i) CHECK(ps->spell_runes[slot][i].kind && powered[i]);
            SpellEffects e;
            spellcraft_resolve_def(ps->spell_runes[slot], &def, &e);
            CHECK(e.rings_closed == (CIRCLE_RING_BIT(CIRCLE_RING_INNER) | CIRCLE_RING_BIT(CIRCLE_RING_MIDDLE) | CIRCLE_RING_BIT(CIRCLE_RING_OUTER)));
        }

    /* the ordered fill builds around the core: Grave Bolt gets the necromancy milestone */
    command(s, CMD_ALTAR_SPELL, 0);
    command(s, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_CLEAR, 0));
    command(s, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_POUCH, RARITY_VIOLET));
    command(s, CMD_ALTAR_INSCRIBE, cmd_inscribe_arg(CIRCLE_CORE, 1));
    command(s, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_FILL, RARITY_VIOLET << 1));
    SpellEffects e;
    spellcraft_resolve(ps->spell_runes[0], SPELL_GRAVE_BOLT, &e);
    CHECK(e.group_count[GROUP_NECROMANCY] == 2 && e.raise_chance == 100);

    /* invincible: no hit lands, not even a deadly one, until it is switched off */
    Hit blow = { .amount = 1000000, .type = DAMAGE_PHYSICAL, .team = TEAM_MONSTER };
    command(normal, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_INVINCIBLE, 1));
    CHECK(!normal->debug_invincible);
    command(s, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_INVINCIBLE, 1));
    s->player.dash_ticks_left = 0;
    i32 health = sim_player(s)->health;
    u64 mortal_hash, invincible_hash = sim_hash(s);
    sim_apply_damage(s, &s->entities[ps->entity_index], blow);
    CHECK(health > 0 && sim_player(s)->health == health && sim_hash(s) == invincible_hash);
    s->debug_invincible = 0;
    mortal_hash = sim_hash(s);
    s->debug_invincible = 1;
    CHECK(mortal_hash != invincible_hash);
    command(s, CMD_DEBUG, cmd_debug_arg(DEBUG_OP_INVINCIBLE, 0));
    s->player.dash_ticks_left = 0;
    sim_apply_damage(s, &s->entities[ps->entity_index], blow);
    CHECK(sim_player(s)->health == 0);

    /* a debug replay is never written */
    Replay r = { 0 };
    replay_begin(&r, 77);
    r.debug = true;
    CHECK(replay_save(&r, "debug_run_should_not_exist.pgr") == REPLAY_ERR_DEBUG_RUN);
    FILE *f = fopen("debug_run_should_not_exist.pgr", "rb");
    CHECK(f == NULL);
    if (f) fclose(f);
    replay_free(&r);
    free(normal);
    free(s);
}

/* Sets pieces straight into a spell's circle, as the altar would. */
static void fit(SimState *s, u32 spell_slot, u32 circle_slot, SpellRune r)
{
    s->player.spell_runes[spell_slot][circle_slot] = r;
}

static Entity *tough_mob(SimState *s, fx x, fx z)
{
    Entity *m = sim_spawn_mob(s, MOB_TROLL, TEAM_MONSTER, v3fx(x, 0, z));
    m->max_health = m->health = 100000;
    m->damage = 0;
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t) m->resist[t] = 0;
    m->flags &= (u16)~ENTITY_FLAG_SOLID;
    return m;
}

static void test_spell_rune_effects(void)
{
    /* Chain: one hit arcs on to the others */
    SimState *s = new_arena(41);
    fit(s, 0, 1, vrune(SRUNE_CHAIN, 100));
    Entity *a = tough_mob(s, 0, FX_INT(5)), *b = tough_mob(s, FX_INT(3), FX_INT(5)), *c = tough_mob(s, FX_INT(6), FX_INT(5));
    u32 bid = b->id, cid = c->id;
    sim_apply_damage(s, a, (Hit){ .amount = 100, .team = TEAM_PLAYER, .type = DAMAGE_NECROTIC, .slot = 1 });
    CHECK(find_entity(s, bid)->health == 100000 - 60);
    CHECK(find_entity(s, cid)->health == 100000 - 60);
    free(s);

    /* Ember Sigil: hits burn in four pulses over two seconds */
    s = new_arena(42);
    fit(s, 0, CIRCLE_CORE, srune(SRUNE_EMBER_SIGIL, 100));
    a = tough_mob(s, 0, FX_INT(5));
    u32 aid = a->id;
    sim_apply_damage(s, a, (Hit){ .amount = 100, .team = TEAM_PLAYER, .type = DAMAGE_FIRE, .slot = 1 });
    CHECK(a->burn_ticks == SPELLCRAFT_BURN_TICKS && a->burn_pulse == 10);
    i32 after_hit = a->health;
    step_n(s, (SimInput){ 0 }, (int)SPELLCRAFT_BURN_TICKS + 5);
    CHECK(find_entity(s, aid)->health == after_hit - 40);
    free(s);

    /* Rime Sigil + Deep Freeze: the first hit slows, the second freezes */
    s = new_arena(43);
    fit(s, 0, CIRCLE_CORE, srune(SRUNE_RIME_SIGIL, 100));
    fit(s, 0, 1, vrune(SRUNE_FLOW_STONE, 100));
    fit(s, 0, 2, vrune(SRUNE_FLOW_STONE, 100));
    fit(s, 0, 4, vrune(SRUNE_DEEP_FREEZE, 100));
    a = tough_mob(s, 0, FX_INT(8));
    Hit cold = { .amount = 10, .team = TEAM_PLAYER, .type = DAMAGE_COLD, .slot = 1 };
    sim_apply_damage(s, a, cold);
    CHECK(a->chill == 45 && a->chill_ticks > 0 && a->freeze_ticks == 0);   /* 30 + the Frost bonus */
    sim_apply_damage(s, a, cold);
    CHECK(a->freeze_ticks == 36 && a->chill_ticks == 0);
    Vec3fx at = a->pos;
    aid = a->id;
    step_n(s, (SimInput){ 0 }, 30);
    CHECK(find_entity(s, aid)->pos.x == at.x && find_entity(s, aid)->pos.z == at.z);  /* frozen still */
    free(s);

    /* Ambush: more against the unhurt; shock: more for everyone after */
    s = new_arena(44);
    fit(s, 0, CIRCLE_CORE, srune(SRUNE_STORM_SIGIL, 100));
    fit(s, 0, 1, vrune(SRUNE_AMBUSH, 100));
    a = tough_mob(s, 0, FX_INT(5));
    sim_apply_damage(s, a, (Hit){ .amount = 100, .team = TEAM_PLAYER, .type = DAMAGE_LIGHTNING, .slot = 1 });
    CHECK(a->health == 100000 - 150 && a->shock == 15);
    sim_apply_damage(s, a, (Hit){ .amount = 100, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL });
    CHECK(a->health == 100000 - 150 - 115);
    free(s);

    /* Grave Sigil leeches; kills pay gold */
    s = new_arena(45);
    fit(s, 0, CIRCLE_CORE, srune(SRUNE_GRAVE_SIGIL, 100));
    Entity *p = &s->entities[s->player.entity_index];
    p->health = 50;
    a = tough_mob(s, 0, FX_INT(5));
    sim_apply_damage(s, a, (Hit){ .amount = 200, .team = TEAM_PLAYER, .type = DAMAGE_NECROTIC, .slot = 1 });
    CHECK(p->health == 60);
    Entity *g = spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, FX_INT(4));
    sim_apply_damage(s, g, (Hit){ .amount = 10000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL });
    CHECK(s->player.gold == 150u + 3u);   /* what a run starts with, and a ghoul's purse */
    free(s);
}

static void test_spell_rune_casts(void)
{
    /* Splinter: three bolts instead of one */
    SimState *s = new_arena(51);
    fit(s, 0, 2, vrune(SRUNE_SPLINTER, 100));
    sim_step(s, &(SimInput){ .buttons = BUTTON_PRIMARY });
    CHECK(count_kind(s, ENTITY_PROJECTILE, TEAM_PLAYER) == 3);
    free(s);

    /* the Tolling Hood: the spell goes off again by itself */
    s = new_arena(52);
    wear_hood(s);
    sim_step(s, &(SimInput){ .buttons = BUTTON_PRIMARY });
    step_n(s, (SimInput){ 0 }, (int)SPELLCRAFT_ECHO_TICKS);
    u32 casts = 0;
    for (u32 i = 0; i < s->event_count && i < SIM_MAX_EVENTS; ++i) casts += s->events[i].type == SIM_EVENT_CAST;
    CHECK(casts == 2);
    free(s);

    /* Shadowstep: the dash casts, and Umbral Haste speeds the mage up */
    s = new_arena(53);
    fit(s, 2, 1, vrune(SRUNE_FLOW_STONE, 100));
    fit(s, 2, 2, vrune(SRUNE_FLOW_STONE, 100));
    fit(s, 2, 4, vrune(SRUNE_HASTE, 100));
    fit(s, 2, 7, vrune(SRUNE_SHADOWSTEP, 100));
    sim_step(s, &(SimInput){ .move_z = 127, .buttons = BUTTON_DASH });
    CHECK(count_kind(s, ENTITY_STRIKE, TEAM_PLAYER) == 1 && s->player.spell_cooldown_left[2] > 0);
    CHECK(s->player.haste_ticks > 0);
    ModifierList mods;
    character_modifiers(s, &mods);
    CHECK(character_stat(&mods, STAT_MOVE_SPEED) > FX_ONE);
    free(s);

    /* the element changes the spell's damage type and its tags */
    s = new_arena(54);
    fit(s, 0, CIRCLE_CORE, srune(SRUNE_EMBER_SIGIL, 100));
    sim_step(s, &(SimInput){ .buttons = BUTTON_PRIMARY });
    bool fire = false;
    for (u32 i = 0; i < s->entity_count; ++i)
        fire |= s->entities[i].kind == ENTITY_PROJECTILE && s->entities[i].damage_type == DAMAGE_FIRE && s->entities[i].cast_slot == 1;
    CHECK(fire);
    free(s);
}

/* Crafted spells must replay exactly like everything else. */
static void test_spell_runes_deterministic(void)
{
    SimState *a = new_sim(61), *b = new_sim(61);
    SimState *sims[2] = { a, b };
    for (int k = 0; k < 2; ++k) {
        SimState *s = sims[k];
        fit(s, 0, CIRCLE_CORE, srune(SRUNE_EMBER_SIGIL, 90));
        fit(s, 0, 1, vrune(SRUNE_CHAIN, 110));
        fit(s, 0, 2, vrune(SRUNE_SPLINTER, 130));
        fit(s, 0, 4, vrune(SRUNE_DETONATE, 100));
        fit(s, 0, 7, vrune(SRUNE_PYRE, 100));
        fit(s, 1, CIRCLE_CORE, srune(SRUNE_RIME_SIGIL, 100));
        fit(s, 1, 1, vrune(SRUNE_FORCE_STONE, 100));
        fit(s, 1, 2, vrune(SRUNE_FOCUS_STONE, 100));
        fit(s, 1, 3, vrune(SRUNE_FLOW_STONE, 100));
        fit(s, 1, 4, vrune(SRUNE_DEEP_FREEZE, 100));
        fit(s, 2, CIRCLE_CORE, srune(SRUNE_STORM_SIGIL, 100));
        fit(s, 2, 1, vrune(SRUNE_AMBUSH, 100));
        fit(s, 2, 2, vrune(SRUNE_FLOW_STONE, 100));
        fit(s, 2, 4, vrune(SRUNE_HASTE, 100));
        fit(s, 2, 7, vrune(SRUNE_STORMCALL, 100));
        fit(s, 2, 8, vrune(SRUNE_SHADOWSTEP, 100));
        fit(s, 3, CIRCLE_CORE, srune(SRUNE_GRAVE_SIGIL, 100));
        fit(s, 3, 1, vrune(SRUNE_AMBUSH, 100));
        fit(s, 3, 2, vrune(SRUNE_FORCE_STONE, 100));
        fit(s, 3, 4, vrune(SRUNE_FOCUS_STONE, 100));
        fit(s, 3, 7, vrune(SRUNE_RAISE_FALLEN, 100));
        /* packs leave the mage alone until close: bring some to the bot */
        for (int g = 0; g < 4; ++g) spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, FX_INT(8 + 3 * g));
    }
    Bot ba, bb;
    bot_init(&ba, 5);
    bot_init(&bb, 5);
    for (int i = 0; i < 4000; ++i) {
        SimInput ia = bot_next(&ba), ib = bot_next(&bb);
        sim_step(a, &ia);
        sim_step(b, &ib);
    }
    CHECK(sim_hash(a) == sim_hash(b));
    CHECK(a->player.damage_dealt > 0);
    free(a);
    free(b);
}

/* ------------------------------------------------------------ sites, roads */

/* The nearest site of a kind, searching outward from the spawn. */
static bool find_site(u64 world_seed, SiteKind kind, Site *out)
{
    for (i32 r = 1; r < 12; ++r)
        for (i32 cz = -r; cz <= r; ++cz)
            for (i32 cx = -r; cx <= r; ++cx) {
                if (PG_MAX(cx < 0 ? -cx : cx, cz < 0 ? -cz : cz) != r) continue;
                Site s = world_site(world_seed, cx, cz);
                if (s.kind == kind) { *out = s; return true; }
            }
    return false;
}

static void test_roads_and_sites(void)
{
    u64 seed = rng_derive_seed(31, "world");

    /* the spawn is a crossroads, and the same seed gives the same land */
    CHECK(world_road_distance(seed, 0, 0) < FX_ONE);
    Site a = world_site(seed, 3, -2), b = world_site(seed, 3, -2);
    CHECK(a.kind == b.kind && a.x == b.x && a.z == b.z && a.yaw == b.yaw && a.layout_seed == b.layout_seed);

    /* every kind exists, outside the spawn's safe ring, and has walls */
    for (int k = SITE_RUIN; k < SITE_KIND_COUNT; ++k) {
        Site s;
        CHECK(find_site(seed, (SiteKind)k, &s));
        CHECK(v3fx_length_xz(v3fx(s.x, 0, s.z)) >= SITE_SAFE_RADIUS);
        CHECK(world_site_cell(s.x) == s.cell_x && world_site_cell(s.z) == s.cell_z);
        static SiteLayout first;
        first = *world_site_layout(seed, &s);
        for (i32 far = 1; far < 200; ++far) { Site other = world_site(seed, far, 77); (void)world_site_layout(seed, &other); }
        const SiteLayout *again = world_site_layout(seed, &s);   /* laid out anew */
        const SitePiece *pieces = first.pieces;
        const u32 n = first.piece_count;
        CHECK(n + first.building_count > 0 && n == again->piece_count && first.building_count == again->building_count);
        for (u32 i = 0; i < n; ++i)
            CHECK(pieces[i].kind == again->pieces[i].kind && pieces[i].x == again->pieces[i].x && pieces[i].z == again->pieces[i].z &&
                  pieces[i].yaw == again->pieces[i].yaw && pieces[i].height == again->pieces[i].height);

        /* what is solid blocks; it stands inside the footprint */
        bool blocked = first.building_count > 0;
        for (u32 i = 0; i < first.building_count; ++i) {
            const Building *b = &first.buildings[i];
            const Vec3fx middle = v3fx((b->x + building_size_x(b) / 2) * WORLD_BLOCK, 0, (b->z + building_size_z(b) / 2) * WORLD_BLOCK);
            CHECK(b->x == again->buildings[i].x && b->z == again->buildings[i].z && b->y == again->buildings[i].y);
            CHECK(b->seed == again->buildings[i].seed && b->number == i);
            CHECK(v3fx_length_xz(v3fx(middle.x - s.x, 0, middle.z - s.z)) < s.radius);
            CHECK(world_circle_blocked(seed, middle, FX_RATIO(1, 10)));
        }
        for (u32 i = 0; i < n; ++i) {
            CHECK(v3fx_length_xz(v3fx(pieces[i].x - s.x, 0, pieces[i].z - s.z)) < s.radius);
            if (piece_is_solid(&pieces[i]) && !blocked)
                blocked = world_circle_blocked(seed, v3fx(pieces[i].x, 0, pieces[i].z), FX_RATIO(1, 10));
        }
        CHECK(blocked);
    }

    /* settlements: houses along the roads, never so many pieces that some are lost */
    for (u64 k = 0; k < 6; ++k) {
        u64 sseed = seed + k;
        for (int kind = SITE_VILLAGE; kind <= SITE_TOWN; ++kind) {
            Site s;
            CHECK(find_site(sseed, (SiteKind)kind, &s));
            const SiteLayout *l = world_site_layout(sseed, &s);
            u32 houses = 0, wells = 0;
            for (u32 i = 0; i < l->piece_count; ++i)
                CHECK(l->pieces[i].kind < PIECE_BUILDING || l->pieces[i].variant < SM_COUNT);
            for (u32 i = 0; i < l->building_count; ++i) {
                houses += l->buildings[i].kind < BUILD_WELL;
                wells  += l->buildings[i].kind == BUILD_WELL;
            }
            if (k == 0) printf("%s: %u pieces, %u houses\n", kind == SITE_TOWN ? "town" : "village", l->piece_count, houses);
            CHECK(l->piece_count < SITE_MAX_PIECES && l->building_count < SITE_MAX_BUILDINGS);
            CHECK(houses >= (kind == SITE_TOWN ? 8u : 2u) && wells <= 1);
            char name[32];
            world_settlement_name(&s, name, sizeof name);
            CHECK(name[0] != 0);
        }
    }

    /* no trunk, rock or wall stands on a road */
    u32 on_road = 0;
    for (i32 z = -300; z <= 300; z += 3) {
        for (i32 x = -300; x <= 300; x += 3) {
            fx px = FX_INT(x), pz = FX_INT(z);
            if (world_road_distance(seed, px, pz) > FX_ONE) continue;
            on_road++;
            /* a town's gate spans its road: there is room under it, over its paving */
            fx top = world_block_top(seed, px, pz);
            plots_deck(seed, px, pz, &top);
            const fx floor = plots_floor(seed, px, top + 2 * TUNE_STEP_UP, pz);
            if (world_circle_blocked_felled(seed, v3fx(px, 0, pz), FX_RATIO(4, 10), NULL, false)
                || floor > top + 2 * TUNE_STEP_UP || plots_ceiling(seed, px, floor, pz) - floor < TUNE_HEADROOM) {
                fprintf(stderr, "blocked road at %d %d\n", x, z);
                CHECK(!"road blocked");
                return;
            }
        }
    }
    CHECK(on_road > 200);
}

/* Every bridge near the camp carries a mage from land to land, down the middle
 * and to both sides of it, however far it has come down; and a monster at its
 * foot finds the way up. */
static void test_bridges(void)
{
    u32 count = 0, kinds[5] = { 0 }, stuck = 0, fords = 0, crossings = 0;
    for (u64 run = 42; run < 50; ++run) {
        SimState *s = new_sim(run);
        Entity *p = &s->entities[s->player.entity_index];
        for (u32 i = 0; i < s->entity_count; ++i) if (&s->entities[i] != p) s->entities[i].flags = 0;
        for (i32 cz = -6; cz <= 6; ++cz)
            for (i32 cx = -6; cx <= 6; ++cx) {
                RoadSegment road[ROAD_MAX_AROUND];
                CHECK(world_roads_near(s->world_seed, cx, cz, road, ROAD_MAX_NEAR) < ROAD_MAX_NEAR);
                CHECK(world_roads_around(s->world_seed, cx, cz, road, ROAD_MAX_AROUND) < ROAD_MAX_AROUND);
                Building bridge[CELL_MAX_BRIDGES];
                const u32 n = world_bridges(s->world_seed, cx, cz, bridge, CELL_MAX_BRIDGES);
                CHECK(n < CELL_MAX_BRIDGES);
                for (u32 i = 0; i < n; ++i) {
                    const Building *b = &bridge[i];
                    const fx length = b->depth * WORLD_BLOCK, x = b->x * WORLD_BLOCK, z = b->z * WORLD_BLOCK, middle = b->width * WORLD_BLOCK / 2;
                    CHECK(building_is_bridge(b->kind));
                    count++;
                    kinds[b->kind - BUILD_BRIDGE_STONE]++;
                    for (i32 k = 1; k < b->depth; ++k) CHECK(abs(bridge_deck(b, k) - bridge_deck(b, k - 1)) <= 1);
                    for (int lane = -1; lane <= 1; ++lane) {
                        const fx u = middle + lane * FX_RATIO(6, 10), from = lane ? length + FX_ONE : -FX_ONE, to = lane ? -FX_ONE : length + FX_ONE;
                        const Vec3fx start = b->turn & 1 ? v3fx(x + from, 0, z + u) : v3fx(x + u, 0, z + from);
                        Vec3fx end = b->turn & 1 ? v3fx(x + to, 0, z + u) : v3fx(x + u, 0, z + to);
                        end.y = sim_ground_at(s, end.x, end.z);
                        p->pos = v3fx(start.x, sim_ground_at(s, start.x, start.z), start.z);
                        s->player.grounded = 1;
                        if (walks_to(s, p, end)) continue;
                        if (++stuck < 12) fprintf(stderr, "run %u: bridge kind %u decay %u at %.1f %.1f turn %u, lane %d: stuck at %.2f %.2f %.2f, wants %.2f %.2f %.2f\n", (u32)run,
                            b->kind - BUILD_BRIDGE_STONE, b->decay, fx_to_float(x), fx_to_float(z), b->turn, lane, fx_to_float(p->pos.x), fx_to_float(p->pos.y),
                            fx_to_float(p->pos.z), fx_to_float(end.x), fx_to_float(end.y), fx_to_float(end.z));
                    }
                }
            }
        /* how often a road still fords a river */
        for (i32 z = -400; z <= 400; z += 2)
            for (i32 x = -400; x <= 400; x += 2) {
                const fx px = FX_INT(x), pz = FX_INT(z);
                fx top;
                if (world_road_distance(s->world_seed, px, pz) > FX_ONE || world_river_distance(s->world_seed, px, pz) > WORLD_RIVER_HALF_WIDTH / 2) continue;
                crossings++;
                fords += plots_deck(s->world_seed, px, pz, &top) == BRIDGE_OFF;
            }

        /* a monster beside the bridge does not run at the parapet but round to its end */
        Building b;
        if (run == 43 && world_bridges(s->world_seed, 0, 0, &b, 1) == 1) {
            const fx far_off = b.depth * WORLD_BLOCK / 2;
            const Vec3fx mid = v3fx((b.x + building_size_x(&b) / 2) * WORLD_BLOCK, 0, (b.z + building_size_z(&b) / 2) * WORLD_BLOCK);
            p->pos = mid;
            CHECK(plots_deck(s->world_seed, mid.x, mid.z, &p->pos.y) == BRIDGE_MIDDLE);
            Entity *m = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, b.turn & 1 ? v3fx(mid.x - far_off - FX_INT(2), 0, mid.z + FX_INT(5)) : v3fx(mid.x + FX_INT(5), 0, mid.z - far_off - FX_INT(2)));
            CHECK(m != NULL);
            for (int t = 0; m && t < 900 && sim_distance_xz(m->pos, p->pos) > FX_INT(2); ++t) {
                sim_walk(s, m, p->pos, FX_RATIO(8, 100));
                sim_move_and_collide(s, m);
            }
            CHECK(m && sim_distance_xz(m->pos, p->pos) <= FX_INT(2) && fx_abs(m->pos.y - p->pos.y) < FX_ONE);
        }
        free(s);
    }
    printf("bridges: %u (stone %u, covered %u, timber %u, slabs %u, logs %u), %u of %u wet road spots forded\n", count, kinds[0], kinds[1], kinds[2], kinds[3], kinds[4], fords, crossings);
    CHECK(count > 60 && stuck == 0);
    for (int k = 0; k < 5; ++k) CHECK(kinds[k] > 0);
}

static void test_dungeon_generation(SiteKind kind)
{
    u64 seed = rng_derive_seed(32, "world");
    for (int i = 0; i < 6; ++i) {
        Site crypt;
        CHECK(find_site(seed + (u64)i, kind, &crypt));
        DungeonMap *m = malloc(sizeof *m), *again = malloc(sizeof *again);
        dungeon_generate(seed + (u64)i, &crypt, m);
        dungeon_generate(seed + (u64)i, &crypt, again);
        CHECK(memcmp(m, again, sizeof *m) == 0);
        CHECK(m->room_count >= 4 && m->boss_room != 0);

        /* the stairs lie under the crypt, and every floor tile can be walked to */
        Vec3fx stairs = world_crypt_stairs(&crypt);
        CHECK(dungeon_tile_at(m, stairs.x, stairs.z) == TILE_STAIRS);
        u16 dist[DUNGEON_TILES * DUNGEON_TILES];
        dungeon_flow_field(m, dungeon_tile_coord(stairs.x, m->origin_x), dungeon_tile_coord(stairs.z, m->origin_z), dist);
        u32 stairs_n = 0, portals = 0;
        for (u32 t = 0; t < DUNGEON_TILES * DUNGEON_TILES; ++t) {
            if (m->tiles[t] == TILE_WALL) continue;
            CHECK(dist[t] != DUNGEON_FAR);
            stairs_n += m->tiles[t] == TILE_STAIRS;
            portals += m->tiles[t] == TILE_PORTAL;
        }
        CHECK(stairs_n == 1 && portals == 1);
        free(m);
        free(again);
    }
}

static u32 count_mob_kind(const SimState *s, MobKind kind)
{
    u32 n = 0;
    for (u32 i = 0; i < s->entity_count; ++i)
        n += s->entities[i].kind == ENTITY_MOB && s->entities[i].mob_kind == kind && sim_is_alive_target(&s->entities[i]);
    return n;
}

static void kill_monsters(SimState *s, MobKind only)
{
    for (u32 i = 0; i < s->entity_count; ++i) {
        Entity *e = &s->entities[i];
        if (e->kind == ENTITY_MOB && e->team == TEAM_MONSTER && (only == MOB_NONE || e->mob_kind == only))
            sim_apply_damage(s, e, (Hit){ .amount = 1000000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    }
}

/* Items on the ground plus items in the bag: nothing may get lost. */
static u32 count_items(const SimState *s)
{
    u32 n = count_kind(s, ENTITY_LOOT, TEAM_NEUTRAL);
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i) n += s->player.bag[i].present;
    return n;
}

static void put_player(SimState *s, Vec3fx at)
{
    Entity *p = &s->entities[s->player.entity_index];
    p->pos = v3fx(at.x, sim_ground_at(s, at.x, at.z), at.z);
    p->vel = v3fx(0, 0, 0);
}

/* The whole way through a crypt: guardians, the stairs, the boss, the portal. */
static void run_crypt(SimState *s, const Site *crypt)
{
    s->next_spawn_tick = 0xFFFFFFFFu;                    /* no forest packs in the way */
    put_player(s, world_crypt_front(crypt));
    sim_step(s, &(SimInput){ 0 });
    CHECK(count_mob_kind(s, MOB_GRAVE_GUARD) >= 2 && count_mob_kind(s, MOB_BARROW_WIGHT) == 1);
    CHECK(sim_crypt_guarded(s, crypt));

    put_player(s, world_crypt_stairs(crypt));            /* the door stays shut while they stand */
    sim_step(s, &(SimInput){ 0 });
    CHECK(!s->dungeon.active);

    kill_monsters(s, MOB_NONE);                          /* still on the stairs: down we go */
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->dungeon.active);
    CHECK(sim_player(s)->pos.y == s->dungeon.map.floor_y);
    CHECK(count_mob_kind(s, MOB_CRYPT_LORD) == 1);
    CHECK(dungeon_tile_at(&s->dungeon.map, sim_player(s)->pos.x, sim_player(s)->pos.z) == TILE_FLOOR);

    /* the walls hold */
    Entity *p = &s->entities[s->player.entity_index];
    p->vel = v3fx(FX_RATIO(4, 10), 0, 0);
    for (int t = 0; t < 120; ++t) {
        p->vel = v3fx(FX_RATIO(4, 10), 0, 0);
        sim_step(s, &(SimInput){ 0 });
        CHECK(!dungeon_circle_blocked(&s->dungeon.map, sim_player(s)->pos, FX_RATIO(39, 100)));
    }

    /* the portal stays closed until the Crypt Lord falls */
    Vec3fx portal = dungeon_room_centre(&s->dungeon.map, s->dungeon.map.boss_room);
    put_player(s, portal);
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->dungeon.active && !s->dungeon.boss_dead);
    kill_monsters(s, MOB_CRYPT_LORD);
    CHECK(s->dungeon.boss_dead);
    CHECK(s->player.crypt_lords_slain == 1 && s->player.sigils == 1);
    u32 items = count_items(s);
    CHECK(count_kind(s, ENTITY_LOOT, TEAM_NEUTRAL) >= 3);
    step_n(s, (SimInput){ 0 }, 2);
    CHECK(!s->dungeon.active);                           /* stood on the portal: back up */

    Vec3fx front = world_crypt_front(crypt);
    CHECK(sim_distance_xz(sim_player(s)->pos, front) < FX_ONE);
    CHECK(sim_player(s)->pos.y == sim_ground_at(s, front.x, front.z));
    CHECK(count_items(s) == items);                      /* the loot came along */
    const SiteRecord *r = sim_site_record(s, crypt->cell_x, crypt->cell_z);
    CHECK(r && (r->flags & SITE_FLAG_CLEARED));

    /* a cleared crypt stays sealed and quiet */
    put_player(s, world_crypt_stairs(crypt));
    step_n(s, (SimInput){ 0 }, 3);
    CHECK(!s->dungeon.active && count_mob_kind(s, MOB_GRAVE_GUARD) == 0);
}

/* A cave: nobody guards the way in, its keeper's death opens the way out. */
static void test_cave(void)
{
    SimState *s = new_sim(34);
    Site cave;
    CHECK(find_site(s->world_seed, SITE_CAVE, &cave));
    s->next_spawn_tick = 0xFFFFFFFFu;

    /* walked, not placed: from the front straight in, between the rocks */
    put_player(s, world_crypt_front(&cave));
    Vec3fx in = world_crypt_stairs(&cave);
    for (int t = 0; t < 240 && !s->dungeon.active; ++t) {
        Entity *p = &s->entities[s->player.entity_index];
        p->vel = v3fx_scale(v3fx_normalize_xz(v3fx(in.x - p->pos.x, 0, in.z - p->pos.z)), FX_RATIO(1, 10));
        sim_step(s, &(SimInput){ 0 });
    }
    CHECK(s->dungeon.active && s->dungeon.map.cave);
    CHECK(count_mob_kind(s, MOB_GRAVE_GUARD) == 0 && count_mob_kind(s, MOB_CRYPT_LORD) == 0);
    Entity *keeper = (Entity *)find_entity(s, s->dungeon.keeper_id);
    CHECK(keeper != NULL);
    if (!keeper) { free(s); return; }

    put_player(s, dungeon_room_centre(&s->dungeon.map, s->dungeon.map.boss_room));
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->dungeon.active && !s->dungeon.boss_dead);
    keeper = (Entity *)find_entity(s, s->dungeon.keeper_id);
    sim_apply_damage(s, keeper, (Hit){ .amount = 100000000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    CHECK(s->dungeon.boss_dead);
    CHECK(s->player.sigils == 0 && s->player.crypt_lords_slain == 0);   /* only crypts further the campaign */
    step_n(s, (SimInput){ 0 }, 2);
    CHECK(!s->dungeon.active);
    const SiteRecord *r = sim_site_record(s, cave.cell_x, cave.cell_z);
    CHECK(r && (r->flags & SITE_FLAG_CLEARED));
    put_player(s, in);
    step_n(s, (SimInput){ 0 }, 3);
    CHECK(!s->dungeon.active);
    free(s);
}

static void test_crypt_and_dungeon(void)
{
    SimState *a = new_sim(33), *b = new_sim(33);
    Site crypt;
    CHECK(find_site(a->world_seed, SITE_CRYPT, &crypt));
    run_crypt(a, &crypt);
    run_crypt(b, &crypt);
    CHECK(sim_hash(a) == sim_hash(b));
    free(a);
    free(b);
}

static Entity *frozen_target(SimState *s, fx distance)
{
    Entity *e = spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, distance);
    e->flags &= (u16)~ENTITY_FLAG_SOLID;
    e->damage = 0;
    e->max_health = e->health = 100000;
    e->freeze_ticks = 60000;
    e->frozen_more = 0;
    return e;
}

static void test_hex_slam_combo_and_finisher(void)
{
    SimState *s = new_arena(101);
    Entity *front = frozen_target(s, FX_RATIO(15, 10));
    Entity *back = frozen_target(s, -FX_RATIO(15, 10));
    u32 front_id = front->id, back_id = back->id;
    i32 back_hp = back->health;
    SimInput slam = { .buttons = BUTTON_SECONDARY };

    sim_step(s, &slam);
    CHECK(s->player.combo_step == 1 && s->player.cast_combo == 1);
    CHECK(find_entity(s, back_id)->health == back_hp);
    step_n(s, (SimInput){ 0 }, 32);
    sim_step(s, &slam);
    CHECK(s->player.combo_step == 2 && s->player.cast_combo == 2);
    CHECK(find_entity(s, back_id)->health == back_hp);
    step_n(s, (SimInput){ 0 }, 32);
    sim_step(s, &slam);
    CHECK(s->player.cast_combo == 3 && s->player.combo_step == 0);
    CHECK(find_entity(s, back_id)->health < back_hp);
    CHECK(find_entity(s, front_id)->health < 100000);
    CHECK(find_entity(s, front_id)->stagger_ticks > 0);
    bool finisher_event = false;
    for (u32 i = 0; i < SIM_MAX_EVENTS; ++i)
        if (s->events[i].type == SIM_EVENT_CAST && (s->events[i].flags & SIM_EVENT_FLAG_FINISHER)) finisher_event = true;
    CHECK(finisher_event);
    free(s);
}

static void test_dash_slash(void)
{
    SimState *s = new_arena(102);
    Entity *target = frozen_target(s, FX_RATIO(25, 10));
    u32 id = target->id;
    i32 hp = target->health;
    SimInput in = { .move_z = 127, .buttons = BUTTON_DASH | BUTTON_SECONDARY };
    sim_step(s, &in);
    CHECK(s->player.dash_attack_used == 1 && s->player.cast_dash == 1);
    CHECK(find_entity(s, id)->health < hp);
    u32 dealt = s->player.damage_dealt;
    sim_step(s, &in);
    CHECK(s->player.damage_dealt == dealt);
    free(s);
}

static void test_bloodrush(void)
{
    SimState *a = new_arena(103), *b = new_arena(103);
    frozen_target(a, FX_RATIO(15, 10));
    frozen_target(b, FX_RATIO(15, 10));
    b->player.fury_stacks = TUNE_FURY_MAX_STACKS;
    b->player.fury_ticks_left = TUNE_FURY_WINDOW_TICKS;
    SimInput slam = { .buttons = BUTTON_SECONDARY };
    sim_step(a, &slam);
    sim_step(b, &slam);
    CHECK(b->player.damage_dealt > a->player.damage_dealt);

    SimInput move = { .move_z = 127 };
    sim_step(a, &move);
    sim_step(b, &move);
    CHECK(v3fx_length_xz(sim_player(b)->vel) > v3fx_length_xz(sim_player(a)->vel));

    a->player.fury_stacks = 2;
    a->player.fury_ticks_left = 1;
    sim_step(a, &(SimInput){ 0 });
    CHECK(a->player.fury_stacks == 0);
    u8 before = b->player.fury_stacks;
    sim_apply_damage(b, (Entity *)sim_player(b), (Hit){ .amount = 1, .team = TEAM_MONSTER, .type = DAMAGE_PHYSICAL });
    CHECK(b->player.fury_stacks == before - 1);
    free(a);
    free(b);

    SimState *heal = new_arena(104);
    Entity *target = frozen_target(heal, FX_RATIO(15, 10));
    target->max_health = target->health = 1;
    heal->player.combo_step = 2;
    heal->player.combo_ticks_left = TUNE_COMBO_WINDOW_TICKS;
    ((Entity *)sim_player(heal))->health = 50;
    sim_step(heal, &slam);
    CHECK(heal->player.cast_combo == 3);
    CHECK(sim_player(heal)->health > 50);
    CHECK(heal->player.fury_stacks == 1);
    free(heal);
}

static bool find_world_encounter(u64 seed, WorldEncounterKind kind, WorldEncounter *out)
{
    for (i32 z = -16; z <= 16; ++z) {
        for (i32 x = -16; x <= 16; ++x) {
            WorldEncounter candidate = world_encounter_candidate(seed, x, z);
            if (candidate.kind != kind) continue;
            WorldEncounter w = world_encounter(seed, x, z);
            if (w.kind == kind) { *out = w; return true; }
        }
    }
    return false;
}

static void test_encounter_lifecycle(void)
{
    SimState *s = new_arena(105);
    WorldEncounter w;
    CHECK(find_world_encounter(s->world_seed, WORLD_ENCOUNTER_PACK, &w));
    i32 ccx = world_chunk_coord(w.x), ccz = world_chunk_coord(w.z);
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            WorldProp props[WORLD_MAX_PROPS_PER_CHUNK];
            u32 n = world_chunk_props(s->world_seed, ccx + dx, ccz + dz, props, WORLD_MAX_PROPS_PER_CHUNK);
            for (u32 i = 0; i < n; ++i) {
                if (props[i].radius == 0) continue;
                fx d = v3fx_length_xz(v3fx(props[i].x - w.x, 0, props[i].z - w.z));
                CHECK(d >= w.radius);
            }
        }
    }

    put_player(s, v3fx(w.x, 0, w.z));
    u32 gold_before = s->player.gold;
    sim_step(s, &(SimInput){ 0 });
    CHECK(sim_encounter_state(s, w.cell_x, w.cell_z) == ENCOUNTER_STATE_ACTIVE);
    u32 tagged = 0;
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].encounter_active && s->entities[i].encounter_x == w.cell_x && s->entities[i].encounter_z == w.cell_z) tagged++;
    CHECK(tagged > 0);
    for (u32 i = 0; i < s->entity_count; ++i) {
        Entity *e = &s->entities[i];
        if (!e->encounter_active || e->encounter_x != w.cell_x || e->encounter_z != w.cell_z) continue;
        sim_apply_damage(s, e, (Hit){ .amount = 1000000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    }
    CHECK(sim_encounter_state(s, w.cell_x, w.cell_z) == ENCOUNTER_STATE_CLEARED);
    CHECK(s->player.gold > gold_before);
    step_n(s, (SimInput){ 0 }, 3);
    CHECK(sim_encounter_state(s, w.cell_x, w.cell_z) == ENCOUNTER_STATE_CLEARED);
    for (u32 i = 0; i < s->entity_count; ++i)
        CHECK(!s->entities[i].encounter_active || !sim_is_alive_target(&s->entities[i]));
    free(s);

    SimState *elite = new_arena(106);
    CHECK(find_world_encounter(elite->world_seed, WORLD_ENCOUNTER_ELITE, &w));
    put_player(elite, v3fx(w.x, 0, w.z));
    sim_step(elite, &(SimInput){ 0 });
    bool found_elite = false;
    for (u32 i = 0; i < elite->entity_count; ++i)
        if (elite->entities[i].encounter_active && elite->entities[i].elite) found_elite = true;
    CHECK(found_elite);
    free(elite);
}

static void test_biomes(void)
{
    u64 seed = 0x51A7u;
    bool seen[WORLD_BIOME_COUNT] = { 0 };
    for (i32 z = -256; z <= 256; z += 32) {
        for (i32 x = -256; x <= 256; x += 32) {
            fx px = FX_INT(x), pz = FX_INT(z);
            WorldBiome b = world_biome(seed, px, pz);
            seen[b] = true;
            CHECK(b == world_biome(seed, px, pz));
            fx density = world_forest_density(seed, px, pz);
            CHECK(density >= FX_RATIO(12, 100) && density <= FX_RATIO(95, 100));
        }
    }
    for (int i = 0; i < WORLD_BIOME_COUNT; ++i) CHECK(seen[i]);
}

static const SimEvent *last_event_of(const SimState *s, u16 type)
{
    const SimEvent *best = NULL;
    u32 n = PG_MIN(s->event_count, SIM_MAX_EVENTS);
    for (u32 i = 0; i < n; ++i) {
        const SimEvent *ev = &s->events[i];
        if (ev->type != type) continue;
        if (!best || ev->tick >= best->tick) best = ev;
    }
    return best;
}

static void test_spell_weave_table(void)
{
    CHECK(spell_weave_between(SPELL_GRAVE_BOLT, SPELL_HEX_SLAM) == SPELL_WEAVE_GRAVEFIRE);
    CHECK(spell_weave_between(SPELL_HEX_SLAM, SPELL_LIGHTNING_STRIKE) == SPELL_WEAVE_CONDUIT);
    CHECK(spell_weave_between(SPELL_LIGHTNING_STRIKE, SPELL_HEX_SLAM) == SPELL_WEAVE_THUNDERCLAP);
    CHECK(spell_weave_between(SPELL_RAISE_SKELETON, SPELL_CORPSE_EXPLOSION) == SPELL_WEAVE_BONEBLOOM);
    CHECK(spell_weave_between(SPELL_CORPSE_EXPLOSION, SPELL_RAISE_SKELETON) == SPELL_WEAVE_SOULARMY);
    CHECK(spell_weave_between(SPELL_GRAVE_BOLT, SPELL_LIGHTNING_STRIKE) == SPELL_WEAVE_FLOW);
    CHECK(spell_weave_between(SPELL_HEX_SLAM, SPELL_HEX_SLAM) == SPELL_WEAVE_NONE);
    CHECK(spell_weave_between(SPELL_NONE, SPELL_HEX_SLAM) == SPELL_WEAVE_NONE);
    CHECK(spell_weave_name(SPELL_WEAVE_GRAVEFIRE)[0] != '\0');
}

static void test_weave_input_buffer_and_gravefire(void)
{
    SimState *s = new_arena(107);
    Entity *front = frozen_target(s, FX_RATIO(34, 10));
    Entity *behind = frozen_target(s, FX_RATIO(54, 10));
    CHECK(front && behind);
    u32 back_id = behind->id;
    i32 back_hp = behind->health;
    SimInput bolt = { .buttons = BUTTON_PRIMARY };
    sim_step(s, &bolt);
    CHECK(s->player.cast_lock_ticks == TUNE_WEAVE_LOCK_TICKS);
    CHECK(s->player.weave_last_spell == SPELL_GRAVE_BOLT && s->player.weave_chain == 1);
    CHECK(last_event_of(s, SIM_EVENT_CAST) && last_event_of(s, SIM_EVENT_CAST)->amount == SPELL_GRAVE_BOLT);

    SimInput slam = { .buttons = BUTTON_SECONDARY };
    sim_step(s, &slam);
    CHECK(s->player.weave_count == 1);
    CHECK(s->player.cast_lock_ticks == TUNE_WEAVE_LOCK_TICKS - 1);
    CHECK(last_event_of(s, SIM_EVENT_CAST)->amount == SPELL_GRAVE_BOLT);

    step_n(s, (SimInput){ 0 }, (int)TUNE_WEAVE_LOCK_TICKS - 1);
    CHECK(last_event_of(s, SIM_EVENT_CAST)->amount == SPELL_HEX_SLAM);
    CHECK(s->player.cast_weave == SPELL_WEAVE_GRAVEFIRE);
    CHECK(s->player.weave_chain == 2 && s->player.weave_count == 0);
    const SimEvent *weave = last_event_of(s, SIM_EVENT_WEAVE);
    CHECK(weave && weave->amount == SPELL_WEAVE_GRAVEFIRE && weave->flags == 2);
    CHECK(find_entity(s, back_id)->health < back_hp);

    ModifierList mods;
    character_modifiers(s, &mods);
    u32 base_cooldown = character_slot_stats(s, &mods, 1).cooldown_ticks;
    CHECK(s->player.spell_cooldown_left[1] == base_cooldown * TUNE_WEAVE_COOLDOWN_PERCENT / 100u);
    free(s);

    SimState *expire = new_arena(108);
    frozen_target(expire, FX_RATIO(15, 10));
    sim_step(expire, &slam);
    sim_step(expire, &(SimInput){ 0 });
    sim_step(expire, &slam);
    CHECK(expire->player.weave_count == 1);
    step_n(expire, (SimInput){ 0 }, (int)TUNE_WEAVE_BUFFER_TICKS + 2);
    CHECK(expire->player.weave_count == 0);
    CHECK(last_event_of(expire, SIM_EVENT_CAST)->amount == SPELL_HEX_SLAM);
    free(expire);
}

static void test_weave_conduit_and_thunderclap(void)
{
    SimState *s = new_arena(109);
    frozen_target(s, FX_RATIO(15, 10));
    Entity *near1 = frozen_target(s, FX_INT(5));
    Entity *near2 = frozen_target(s, FX_INT(5));
    near1->pos.x = 0; near1->pos.z = FX_INT(5);
    near2->pos.x = FX_INT(2); near2->pos.z = FX_INT(5);
    u32 near1_id = near1->id;
    near1->health = near1->max_health = 100000;
    near2->health = near2->max_health = 100000;

    SimInput slam = { .buttons = BUTTON_SECONDARY };
    SimInput strike = { .buttons = BUTTON_SPELL_3 };
    sim_step(s, &slam);
    step_n(s, (SimInput){ 0 }, (int)TUNE_WEAVE_LOCK_TICKS);
    sim_step(s, &strike);
    CHECK(s->player.cast_weave == SPELL_WEAVE_CONDUIT);
    u32 strikes = 0;
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind == ENTITY_STRIKE && s->entities[i].team == TEAM_PLAYER) strikes++;
    CHECK(strikes >= 3);
    step_n(s, (SimInput){ 0 }, (int)spell_def(SPELL_LIGHTNING_STRIKE)->delay_ticks + 2);
    CHECK(find_entity(s, near1_id)->health < 100000);
    free(s);

    s = new_arena(110);
    Entity *target = frozen_target(s, FX_RATIO(15, 10));
    u32 target_id = target->id;
    i32 target_hp = target->health;
    sim_step(s, &strike);
    step_n(s, (SimInput){ 0 }, (int)TUNE_WEAVE_LOCK_TICKS);
    sim_step(s, &slam);
    CHECK(s->player.cast_weave == SPELL_WEAVE_THUNDERCLAP);
    CHECK(s->player.weave_chain == 2);
    {
        const SimEvent *wv = last_event_of(s, SIM_EVENT_WEAVE);
        CHECK(wv && wv->amount == SPELL_WEAVE_THUNDERCLAP);
    }
    CHECK(find_entity(s, target_id)->health < target_hp);
    free(s);
}

static void test_weave_summon_recipes(void)
{
    SimState *s = new_arena(111);
    Entity *victim = frozen_target(s, FX_RATIO(15, 10));
    victim->max_health = victim->health = 1;
    sim_apply_damage(s, victim, (Hit){ .amount = 1000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    CHECK(count_kind(s, ENTITY_CORPSE, TEAM_NEUTRAL) == 1);
    SimInput raise = { .buttons = BUTTON_SPELL_4 };
    SimInput burst = { .buttons = BUTTON_SPELL_5 };
    sim_step(s, &raise);
    CHECK(count_kind(s, ENTITY_MOB, TEAM_PLAYER) == 1);
    step_n(s, (SimInput){ 0 }, (int)TUNE_WEAVE_LOCK_TICKS);
    sim_step(s, &burst);
    CHECK(s->player.cast_weave == SPELL_WEAVE_BONEBLOOM);
    CHECK(count_kind(s, ENTITY_MOB, TEAM_PLAYER) == 2);
    free(s);

    s = new_arena(112);
    victim = frozen_target(s, FX_RATIO(15, 10));
    victim->max_health = victim->health = 1;
    sim_apply_damage(s, victim, (Hit){ .amount = 1000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    sim_step(s, &burst);
    CHECK(s->player.cast_weave == SPELL_WEAVE_NONE);
    step_n(s, (SimInput){ 0 }, (int)TUNE_WEAVE_LOCK_TICKS);
    sim_step(s, &raise);
    CHECK(s->player.cast_weave == SPELL_WEAVE_SOULARMY);
    CHECK(count_kind(s, ENTITY_MOB, TEAM_PLAYER) == 2);
    free(s);
}

static void test_starter_loadout_and_forge(void)
{
    SimState *s = new_sim(201);
    CHECK(s->player.slot_spell[0] == SPELL_GRAVE_BOLT && s->player.slot_spell[1] == SPELL_HEX_SLAM);
    CHECK(s->player.slot_spell[2] == SPELL_NONE && s->player.slot_spell[3] == SPELL_NONE && s->player.slot_spell[4] == SPELL_NONE);
    CHECK(s->player.crafted_count == 0);
    CHECK(sim_player_at_camp(s));
    s->player.gold = 1000;
    s->player.essence[DAMAGE_FIRE] = 10;
    s->player.genes[MOB_WOLF] = 6;
    s->player.rune_pouch[0] = srune(SRUNE_EMBER_SIGIL, 100);
    GeneratedSpell preview;
    u32 forge_cost = 0;
    CHECK(sim_forge_preview(s, SPELL_SHAPE_PROJECTILE, &preview, &forge_cost));
    CHECK(preview.present && preview.damage_type == DAMAGE_FIRE && preview.name[0] != '\0' && forge_cost == 10);
    CHECK(preview.gene == MOB_WOLF && preview.gene_power >= 2);
    CHECK(preview.projectile_speed > FX_RATIO(36, 60));
    CHECK(sim_forge_spell(s, SPELL_SHAPE_PROJECTILE));
    CHECK(s->player.slot_spell[2] == SPELL_GENERATED_ID(0));
    CHECK(s->player.crafted_spells[0].present && s->player.crafted_spells[0].damage_type == DAMAGE_FIRE);
    CHECK(s->player.rune_pouch[0].kind == SRUNE_NONE);
    CHECK(s->player.essence[DAMAGE_FIRE] == 10 - 2);
    CHECK(s->player.spells_forged == 1 && (s->player.discoveries & DISC_FORGED));
    Entity *target = frozen_target(s, FX_INT(6));
    (void)target;
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    bool fired = false;
    for (u32 i = 0; i < s->entity_count; ++i)
        fired |= s->entities[i].kind == ENTITY_PROJECTILE && s->entities[i].team == TEAM_PLAYER
              && s->entities[i].damage_type == DAMAGE_FIRE;
    CHECK(fired);
    free(s);
}

static void test_sigil_campaign_and_final_crypt(void)
{
    SimState *s = new_arena(202);
    s->world_stage = 1;   /* a Crypt Lord already fell: the king is the next rung */
    Entity *king = spawn_ahead(s, MOB_HOLLOW_KING, TEAM_MONSTER, FX_INT(4));
    king->damage = 0;
    sim_apply_damage(s, king, (Hit){ .amount = 1000000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    CHECK(s->player.campaign_won == 0 && s->world_stage == 2);   /* the run goes on up the ladder */
    CHECK(last_event_of(s, SIM_EVENT_WORLD_STAGE) != NULL && last_event_of(s, SIM_EVENT_VICTORY) == NULL);
    CHECK(s->player.discoveries & DISC_VICTORY);
    free(s);

    s = new_arena(203);
    Site crypt;
    CHECK(find_site(s->world_seed, SITE_CRYPT, &crypt));
    s->player.sigils = TUNE_SIGILS_REQUIRED;
    s->world_stage = 1;
    s->player.essence[DAMAGE_FIRE] = 99;
    s->player.perks_mask = (1u << PERK_VITALITY) | (1u << PERK_SWIFT);
    s->player.spells_forged = 2;
    put_player(s, world_crypt_front(&crypt));
    sim_step(s, &(SimInput){ 0 });
    CHECK(count_mob_kind(s, MOB_GRAVE_GUARD) >= 2);
    kill_monsters(s, MOB_NONE);
    put_player(s, world_crypt_stairs(&crypt));
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->dungeon.active && s->dungeon.final_crypt);
    CHECK(count_mob_kind(s, MOB_HOLLOW_KING) == 1 && count_mob_kind(s, MOB_CRYPT_LORD) == 0);
    {
        bool tuned = false;
        for (u32 i = 0; i < s->entity_count; ++i) {
            const Entity *e = &s->entities[i];
            if (e->kind == ENTITY_MOB && e->mob_kind == MOB_HOLLOW_KING)
                tuned = e->damage_type == DAMAGE_FIRE && e->max_health > 1500;
        }
        CHECK(tuned);
    }
    kill_monsters(s, MOB_HOLLOW_KING);
    CHECK(s->player.campaign_won == 0 && s->world_stage == 2 && s->player.sigils == TUNE_SIGILS_REQUIRED);
    free(s);
}

/* The ladder: bosses in turn raise the world stage, out of turn they do not,
 * lairs come from the seed alone, and the last boss wins the run. */
static void test_boss_ladder(void)
{
    SimState *s = new_arena(305);
    for (u32 tier = 2; tier < LADDER_TIERS; ++tier) {
        fx x0, z0, x1, z1;
        CHECK(ladder_find_lair(s->world_seed, tier, &x0, &z0) && ladder_find_lair(s->world_seed, tier, &x1, &z1));
        CHECK(x0 == x1 && z0 == z1);
        CHECK(v3fx_length_xz(v3fx(x0, 0, z0)) > FX_INT(100));    /* a journey, never the clearing */
    }
    fx rx, rz;
    CHECK(ladder_find_lair(s->world_seed, 2, &rx, &rz) && world_river_distance(s->world_seed, rx, rz) < WORLD_RIVER_HALF_WIDTH);
    CHECK(!ladder_find_lair(s->world_seed, 0, &rx, &rz));       /* crypt tiers have no lair */

    /* out of turn: loot, but the world does not move */
    Entity *troll = spawn_ahead(s, MOB_ELDER_TROLL, TEAM_MONSTER, FX_INT(5));
    troll->damage = 0;
    kill_monsters(s, MOB_ELDER_TROLL);
    CHECK(s->world_stage == 0 && !s->player.campaign_won);

    i32 ghoul_health_0 = spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, FX_INT(9))->max_health;
    kill_monsters(s, MOB_NONE);
    for (u32 tier = 0; tier < LADDER_TIERS; ++tier) {
        Entity *b = spawn_ahead(s, ladder_rung(tier)->boss, TEAM_MONSTER, FX_INT(6));
        CHECK(b != NULL);
        if (!b) break;
        b->damage = 0;
        kill_monsters(s, ladder_rung(tier)->boss);
        CHECK(s->world_stage == tier + 1);
        const SimEvent *ev = last_event_of(s, SIM_EVENT_WORLD_STAGE);
        CHECK(ev && ev->amount == (i32)(tier + 1) && ev->flags == ladder_rung(tier)->boss);
        sim_remove_flagged(s);
        if (tier == 2) CHECK(s->ladder_lair);   /* the Rot Mother waits in the blight */
    }
    CHECK(s->player.campaign_won == 1 && last_event_of(s, SIM_EVENT_VICTORY) != NULL);
    CHECK(s->ladder_lair == 0);
    i32 ghoul_health_6 = spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, FX_INT(9))->max_health;
    CHECK(ghoul_health_6 > ghoul_health_0 * 2);
    free(s);

    /* a lair's boss rises when the mage comes near, once */
    s = new_arena(306);
    s->next_spawn_tick = UINT32_MAX;
    ladder_set_stage(s, 3);
    CHECK(s->ladder_lair);
    put_player(s, v3fx(s->ladder_lair_x + FX_INT(20), 0, s->ladder_lair_z));
    for (int i = 0; i < 61; ++i) sim_step(s, &(SimInput){ 0 });
    CHECK(count_mob_kind(s, MOB_ROT_MOTHER) == 1);
    for (int i = 0; i < 61; ++i) sim_step(s, &(SimInput){ 0 });
    CHECK(count_mob_kind(s, MOB_ROT_MOTHER) == 1);
    free(s);
}

/* A slain boss wounds the land (scars.h): the same veins every time, harder
 * and richer inside, a pulse that burns whoever stands on a vein. */
static const WorldChange *only_scar(const SimState *s)
{
    return s->changes.count == 1 ? &s->changes.item[0] : NULL;
}

static void test_boss_scars(void)
{
    SimState *s = new_arena(311);
    s->next_spawn_tick = s->next_world_event_tick = UINT32_MAX;
    const u64 seed = s->world_seed;

    /* slain out in the wood: it grows from the spot, over SCAR_GROW_TICKS */
    fx lx = 0, lz = 0;
    CHECK(ladder_find_lair(seed, 5, &lx, &lz));
    ladder_set_stage(s, 5);
    put_player(s, v3fx(lx + FX_INT(60), 0, lz));
    Entity *boss = sim_spawn_mob(s, MOB_ELDER_TROLL, TEAM_MONSTER, v3fx(lx, 0, lz));
    CHECK(boss && s->changes.count == 0);
    kill_monsters(s, MOB_ELDER_TROLL);
    const WorldChange *scar = only_scar(s);
    CHECK(scar && scar->subtype == 5 && scar->since == WORLD_CHANGE_PENDING);
    u64 before = sim_hash(s);
    s->changes.item[0].x += 1;
    CHECK(sim_hash(s) != before);
    s->changes.item[0].x -= 1;
    kill_monsters(s, MOB_NONE);
    sim_step(s, &(SimInput){ 0 });
    CHECK(scar->since != WORLD_CHANGE_PENDING && last_event_of(s, SIM_EVENT_SCAR) != NULL);
    const Vec3fx heart = v3fx(scar->x, 0, scar->z), rim = v3fx(scar->x + FX_INT(40), 0, scar->z);
    CHECK(sim_scar_at(s, rim) == NULL && scar_pulse(scar, s->tick) < 0);
    s->tick = scar->since + SCAR_GROW_TICKS;
    CHECK(sim_scar_at(s, rim) == scar && sim_scar_at(s, v3fx_add(heart, v3fx(0, 0, FX_INT(100)))) == NULL);
    CHECK(sim_stage_at(s, rim) == s->world_stage + TUNE_SCAR_STAGES && sim_stage_at(s, v3fx(0, 0, 0)) == s->world_stage);

    /* the veins: many, all within reach, none under a road, the same again */
    static ScarTree first;
    first = *scar_tree(seed, scar);
    CHECK(first.count > 200);
    for (u32 i = 0; i < first.count; ++i) {
        const ScarVein *v = &first.vein[i];
        CHECK(v->path0 < v->path1 && v->path1 <= FX_ONE && v3fx_length_xz(v3fx(v->x1, 0, v->z1)) < FX_INT(100));
        CHECK(world_road_distance(seed, scar->x + v->x1, scar->z + v->z1) > ROAD_HALF_WIDTH);
    }
    WorldChange other = *scar;
    other.x += FX_ONE;
    CHECK(scar_tree(seed, &other)->vein[0].x1 != first.vein[0].x1);   /* throws the kept one out */
    const ScarTree *again = scar_tree(seed, scar);
    CHECK(again->count == first.count);
    for (u32 i = 0; i < first.count; ++i) CHECK(again->vein[i].x1 == first.vein[i].x1 && again->vein[i].z1 == first.vein[i].z1);

    /* tougher inside, corrupted, richer */
    Entity *in = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, rim);
    Entity *out = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, v3fx_add(heart, v3fx(0, 0, FX_INT(105))));
    CHECK(in && out && in->max_health > out->max_health && in->damage > out->damage);
    CHECK(sim_elite_threat(s, rim) > sim_elite_threat(s, v3fx(0, 0, 0)));
    kill_monsters(s, MOB_NONE);
    sim_remove_flagged(s);

    /* the pulse: on a vein it burns once per beat, a step beside it is safe */
    u32 at = first.count / 3;
    Vec3fx on = v3fx(scar->x + (first.vein[at].x0 + first.vein[at].x1) / 2, 0, scar->z + (first.vein[at].z0 + first.vein[at].z1) / 2);
    Vec3fx beside = on;
    fx path = 0;
    for (i32 k = 0; k < 64 && scar_vein_at(seed, scar, beside.x, beside.z, FX_HALF, &path); ++k)
        beside = v3fx_add(on, v3fx_scale(v3fx(fx_sin((Angle)(k * 8192)), 0, fx_cos((Angle)(k * 8192))), FX_INT(1 + k / 8)));
    CHECK(!scar_vein_at(seed, scar, beside.x, beside.z, FX_HALF, &path));
    for (int round = 0; round < 2; ++round) {
        put_player(s, round ? beside : on);
        Entity *ghoul = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, on);   /* held still: only the pulse matters */
        s->tick = scar->since + SCAR_GROW_TICKS + SCAR_PULSE_PERIOD - 1u;
        i32 health = sim_player(s)->health;
        u32 hits = 0, surged = 0;
        for (u32 i = 0; i < SCAR_PULSE_PERIOD; ++i) {
            s->entities[0].pos.x = (round ? beside : on).x;
            s->entities[0].pos.z = (round ? beside : on).z;
            if (ghoul) { ghoul->pos.x = on.x; ghoul->pos.z = on.z; ghoul->freeze_ticks = 60; ghoul->damage = 0; }
            sim_step(s, &(SimInput){ 0 });
            if (sim_player(s)->health < health) hits++;
            health = sim_player(s)->health;
            surged += ghoul && ghoul->surge_ticks == TUNE_SCAR_SURGE_TICKS;
        }
        CHECK(hits == (round ? 0u : 1u));
        CHECK(surged == 1u);
        kill_monsters(s, MOB_NONE);
        sim_remove_flagged(s);
    }
    free(s);

    /* slain below a crypt: the wound opens above, once somebody is there */
    s = new_arena(312);
    s->next_spawn_tick = UINT32_MAX;
    s->dungeon.active = 1;
    s->dungeon.cell_x = 3;
    s->dungeon.cell_z = -2;
    sim_add_scar(s, 0, v3fx(FX_INT(5), 0, FX_INT(5)));
    scar = only_scar(s);
    Site above = world_site(s->world_seed, 3, -2);
    CHECK(scar && scar->x == above.x && scar->z == above.z);
    sim_update_scars(s);
    CHECK(scar->since == WORLD_CHANGE_PENDING && sim_scar_at(s, v3fx(above.x, 0, above.z)) == NULL);
    s->dungeon.active = 0;
    sim_update_scars(s);
    CHECK(scar->since == s->tick);

    /* the camp stays sound, however near the boss fell */
    s->changes.count = 0;
    sim_add_scar(s, 1, v3fx(FX_INT(50), 0, 0));
    s->changes.item[0].since = 0;
    s->tick = SCAR_GROW_TICKS;
    CHECK(sim_scar_at(s, v3fx(0, 0, 0)) == NULL && sim_scar_at(s, v3fx(FX_INT(60), 0, 0)) == NULL);
    CHECK(sim_scar_at(s, v3fx(FX_INT(95), 0, 0)) != NULL);
    CHECK(!scar_vein_at(s->world_seed, scar, FX_INT(40), 0, FX_ONE, &path));
    free(s);
}

static void test_perks_camp_bounty_and_world_events(void)
{
    SimState *s = new_arena(204);
    s->tick = AGE_TICKS_PER_YEAR - 1;
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->player.perk_pending == 1);
    CHECK(s->player.perk_options[0] != PERK_NONE && s->player.perk_options[1] != PERK_NONE && s->player.perk_options[2] != PERK_NONE);
    CHECK(s->player.perk_options[0] != s->player.perk_options[1]
       && s->player.perk_options[1] != s->player.perk_options[2]
       && s->player.perk_options[0] != s->player.perk_options[2]);
    PerkId chosen = (PerkId)s->player.perk_options[0];
    sim_step(s, &(SimInput){ .command = CMD_CHOOSE_PERK, .command_arg = 0 });
    CHECK(s->player.perk_pending == 0 && (s->player.perks_mask & (1u << chosen)));

    s->player.gold = 1000;
    u32 cost = sim_camp_upgrade_cost(s, CAMP_WARD);
    CHECK(cost == PLAYER_CAMP_GOLD_BASE);
    sim_step(s, &(SimInput){ .command = CMD_CAMP_UPGRADE, .command_arg = CAMP_WARD });
    CHECK(s->player.camp_level[CAMP_WARD] == 1 && s->player.gold == 1000 - cost);

    s->player.bounty_kind = BOUNTY_NONE;
    s->next_bounty_tick = 0;
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->player.bounty_kind != BOUNTY_NONE);

    s->next_world_event_tick = 0;
    u32 tick_before = s->tick;
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->next_world_event_tick > tick_before);
    free(s);

    s = new_arena(205);
    WorldEncounter w;
    CHECK(find_world_encounter(s->world_seed, WORLD_ENCOUNTER_ELITE, &w));
    s->player.bounty_kind = BOUNTY_ELITE;
    s->player.bounty_subtype = WORLD_ENCOUNTER_ELITE;
    s->player.bounty_cell_x = w.cell_x;
    s->player.bounty_cell_z = w.cell_z;
    s->player.bounty_x = w.x;
    s->player.bounty_z = w.z;
    s->player.bounty_reward_gold = 77;
    s->player.bounty_expires_tick = s->tick + 6000;
    put_player(s, v3fx(w.x, 0, w.z));
    sim_step(s, &(SimInput){ 0 });
    CHECK(sim_encounter_state(s, w.cell_x, w.cell_z) == ENCOUNTER_STATE_ACTIVE);
    for (u32 i = 0; i < s->entity_count; ++i) {
        Entity *e = &s->entities[i];
        if (!e->encounter_active || e->encounter_x != w.cell_x || e->encounter_z != w.cell_z) continue;
        sim_apply_damage(s, e, (Hit){ .amount = 1000000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    }
    CHECK(sim_encounter_state(s, w.cell_x, w.cell_z) == ENCOUNTER_STATE_CLEARED);
    u32 gold_before = s->player.gold;
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->player.bounty_kind == BOUNTY_NONE && s->player.gold == gold_before + 77);
    free(s);
}

static void test_genes_and_sigil_memory(void)
{
    SimState *s = new_arena(206);
    Entity *wolf = spawn_ahead(s, MOB_WOLF, TEAM_MONSTER, FX_INT(4));
    wolf->damage = 0;
    sim_apply_damage(s, wolf, (Hit){ .amount = 1000000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    CHECK(s->player.genes[MOB_WOLF] >= 1);
    CHECK(s->player.essence[DAMAGE_PHYSICAL] >= 1);
    Entity *lord = spawn_ahead(s, MOB_CRYPT_LORD, TEAM_MONSTER, FX_INT(5));
    lord->damage = 0;
    sim_apply_damage(s, lord, (Hit){ .amount = 1000000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    CHECK(s->player.sigils == 1);
    CHECK(s->player.perks_mask & (1u << PERK_VITALITY));
    CHECK(s->player.genes[MOB_CRYPT_LORD] >= 3);
    free(s);
}

static void test_ds3_bosses(void)
{
    SimState *s = new_arena(301);
    Entity *p = &s->entities[s->player.entity_index];
    p->max_health = p->health = 10000;

    Entity *king = spawn_ahead(s, MOB_HOLLOW_KING, TEAM_MONSTER, FX_INT(6));
    CHECK(king->max_health >= 4800 && king->damage >= 46);

    /* Boss shrugs off freeze and stagger. */
    king->freeze_ticks = 120;
    king->stagger_ticks = 30;
    king->chill = 60;
    king->chill_ticks = 120;
    sim_step(s, &(SimInput){ 0 });
    CHECK(king->freeze_ticks == 0 && king->chill <= 20 && king->stagger_ticks <= 4);

    /* Dash i-frames cleanly negate boss damage. */
    s->player.dash_ticks_left = 4;
    i32 hp_before = sim_player(s)->health;
    sim_apply_damage(s, &s->entities[s->player.entity_index], (Hit){ .amount = 50, .team = TEAM_MONSTER, .type = DAMAGE_NECROTIC });
    CHECK(sim_player(s)->health == hp_before);
    s->player.dash_ticks_left = 0;

    /* Phase 2 triggers at <= 60% HP with phase transition armour. */
    king->health = king->max_health / 2;
    sim_step(s, &(SimInput){ 0 });
    CHECK(king->boss_phase == 1 && king->boss_move == BOSS_MOVE_PHASE);
    CHECK(last_event_of(s, SIM_EVENT_BOSS_PHASE) != NULL);
    i32 khp = king->health;
    sim_apply_damage(s, king, (Hit){ .amount = 400, .team = TEAM_PLAYER, .type = DAMAGE_LIGHTNING, .penetration = 100 });
    CHECK(khp - king->health < 200);

    /* Let the roar complete, then verify Phase 3 triggers at <= 25% HP. */
    step_n(s, (SimInput){ 0 }, 80);
    king->health = king->max_health / 5;
    sim_step(s, &(SimInput){ 0 });
    CHECK(king->boss_phase == 2 && king->boss_move == BOSS_MOVE_PHASE);

    /* Boss executes attacks (orbs/strikes/combos) deterministically. */
    step_n(s, (SimInput){ 0 }, 160);
    SimState *a = new_arena(302), *b = new_arena(302);
    spawn_ahead(a, MOB_CRYPT_LORD, TEAM_MONSTER, FX_INT(5));
    spawn_ahead(b, MOB_CRYPT_LORD, TEAM_MONSTER, FX_INT(5));
    step_n(a, (SimInput){ 0 }, 240);
    step_n(b, (SimInput){ 0 }, 240);
    CHECK(sim_hash(a) == sim_hash(b));
    free(a);
    free(b);
    free(s);
}

static void test_walk_and_sprint_speed(void)
{
    SimState *w = new_arena(303), *r = new_arena(303);
    step_n(w, (SimInput){ .move_z = 127 }, 40);
    step_n(r, (SimInput){ .move_z = 127, .buttons = BUTTON_SPRINT }, 40);
    fx wd = sim_distance_xz(sim_player(w)->pos, v3fx(0, 0, 0));
    fx rd = sim_distance_xz(sim_player(r)->pos, v3fx(0, 0, 0));
    CHECK(rd > wd + wd / 2);
    free(w);
    free(r);
}

static void test_jump(void)
{
    SimState *s = new_arena(304);
    fx ground_y = sim_player(s)->pos.y;
    CHECK(s->player.grounded == 1);

    /* Press Space to jump: leaves ground and climbs. */
    sim_step(s, &(SimInput){ .buttons = BUTTON_JUMP });
    CHECK(s->player.grounded == 0 && sim_player(s)->pos.y > ground_y);

    /* Double-pressing Space mid-air does not jump again. */
    fx peak = sim_player(s)->pos.y;
    sim_step(s, &(SimInput){ 0 });
    sim_step(s, &(SimInput){ .buttons = BUTTON_JUMP });
    for (int t = 0; t < 60; ++t) {
        sim_step(s, &(SimInput){ 0 });
        if (sim_player(s)->pos.y > peak) peak = sim_player(s)->pos.y;
    }
    CHECK(peak > ground_y + FX_RATIO(8, 10) && peak < ground_y + FX_INT(2));
    CHECK(s->player.grounded == 1 && sim_player(s)->pos.y == ground_y);
    free(s);
}

static void test_rivers(void)
{
    u64 seed = 12345;
    CHECK(world_river_distance(seed, 0, 0) > WORLD_RIVER_HALF_WIDTH);
    int wet = 0;
    for (i32 z = 16; z <= 96; z += 2) {
        fx rd = world_river_distance(seed, 0, FX_INT(z));
        if (rd < WORLD_RIVER_HALF_WIDTH && world_height(seed, 0, FX_INT(z)) < WORLD_WATER_LEVEL)
            wet++;
    }
    CHECK(wet >= 3);
}

static void test_water_interaction(void)
{
    SimState *s = new_sim(12345);
    /* Find a river spot near spawn, not below a bridge. */
    fx wx = 0, wz = 0;
    for (i32 x = 0; x <= 120 && wz == 0; x += 15)
        for (i32 z = 16; z <= 96 && wz == 0; z += 2) {
            if (world_river_distance(s->world_seed, FX_INT(x), FX_INT(z)) >= WORLD_RIVER_HALF_WIDTH || plots_near(s->world_seed, FX_INT(x), FX_INT(z), FX_INT(9))) continue;
            wx = FX_INT(x);
            wz = FX_INT(z + 4);   /* not at the very edge */
        }
    CHECK(wz != 0);
    Entity *a = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, v3fx(wx, 0, wz));
    Entity *b = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, v3fx(wx + FX_INT(2), 0, wz));
    CHECK(a && b && a->pos.y < WORLD_WATER_LEVEL && b->pos.y < WORLD_WATER_LEVEL);
    i32 hp_b = b->health;
    sim_apply_damage(s, a, (Hit){ .amount = 40, .team = TEAM_PLAYER, .type = DAMAGE_LIGHTNING, .penetration = 100 });
    CHECK(b->health < hp_b);
    CHECK(last_event_of(s, SIM_EVENT_ARC) != NULL);
    free(s);
}

static void test_dry_spawn_and_water_snake(void)
{
    /* Spawn clearing is 100% dry across 50 seeds. */
    for (u64 seed = 1; seed <= 50; ++seed) {
        u64 ws = rng_derive_seed(seed, "world");
        CHECK(world_height(ws, 0, 0) > WORLD_WATER_LEVEL);
        CHECK(world_river_distance(ws, 0, 0) > WORLD_RIVER_HALF_WIDTH);
    }

    /* Water Snake is a true DS3 boss with phase transition and CC immunity. */
    SimState *s = new_arena(305);
    Entity *ws = spawn_ahead(s, MOB_WATER_SNAKE, TEAM_MONSTER, FX_INT(4));
    CHECK(ws && mob_def(MOB_WATER_SNAKE)->boss == 1 && ws->max_health >= 2200);
    /* Ignores the player completely until attacked! */
    step_n(s, (SimInput){ 0 }, 30);
    CHECK(ws->target_id == 0 && ws->ai_state == AI_IDLE);
    /* Attacking provokes it immediately. */
    sim_apply_damage(s, ws, (Hit){ .amount = 10, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    sim_step(s, &(SimInput){ 0 });
    CHECK(ws->target_id == sim_player(s)->id);
    /* Shrugs off freeze/stagger and transitions into Phase 2. */
    ws->freeze_ticks = 90;
    ws->stagger_ticks = 25;
    ws->health = ws->max_health / 2;
    sim_step(s, &(SimInput){ 0 });
    CHECK(ws->freeze_ticks == 0 && ws->stagger_ticks == 0);
    CHECK(ws->boss_phase == 1 && ws->boss_move == BOSS_MOVE_PHASE);
    free(s);

    /* Confirm a Drowned Wyrm spawns in the nearby river during its campaign stage. */
    s = new_sim(12345);
    sim_init_stage(s, 12345, CAMPAIGN_STAGE_DROWNED_WYRM);
    step_n(s, (SimInput){ 0 }, (int)TUNE_SPAWN_FIRST_TICK + 2);
    CHECK(count_mob_kind(s, MOB_WATER_SNAKE) == 1);
    free(s);
}

/* The hunting Wyrm ploughs through trees: they are felled into the sim's
 * state, leave the collision, and it does not snag. Unhunted, it goes round. */
static void test_water_snake_fells_trees(void)
{
    SimState *s = new_arena(77);
    /* a tree on open ground far from the spawn clearing */
    WorldProp props[256];
    WorldProp tree = { 0 };
    i32 tcx = 0, tcz = 0;
    u32 tindex = 0;
    bool found = false;
    for (i32 cz = 2; cz < 8 && !found; ++cz) {
        u32 n = world_chunk_props(s->world_seed, 3, cz, props, 256);
        for (u32 i = 0; i < n && !found; ++i) {
            if (!world_prop_is_tree((PropKind)props[i].kind) || props[i].radius < FX_RATIO(3, 10)) continue;
            if (world_river_distance(s->world_seed, props[i].x, props[i].z) < FX_INT(20)) continue;
            tree = props[i]; tcx = 3; tcz = cz; tindex = i; found = true;
        }
    }
    CHECK(found);
    Entity *player = &s->entities[s->player.entity_index];
    player->pos = v3fx(tree.x, world_height(s->world_seed, tree.x, tree.z + FX_INT(18)), tree.z + FX_INT(18));
    Entity *ws = sim_spawn_mob(s, MOB_WATER_SNAKE, TEAM_MONSTER, v3fx(tree.x, 0, tree.z - FX_INT(7)));
    CHECK(ws != NULL);
    if (!ws) { free(s); return; }
    ws->pos = v3fx(tree.x, world_height(s->world_seed, tree.x, tree.z - FX_INT(7)), tree.z - FX_INT(7));
    CHECK(world_circle_blocked(s->world_seed, v3fx(tree.x, 0, tree.z), FX_RATIO(1, 10)));

    sim_apply_damage(s, ws, (Hit){ .amount = 10, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    bool felled = false, event = false;
    for (int t = 0; t < 240 && !felled; ++t) {
        sim_step(s, &(SimInput){ 0 });
        for (u32 i = 0; i < PG_MIN(s->felled.count, (u32)WORLD_MAX_FELLED); ++i)
            felled |= s->felled.trees[i].cx == tcx && s->felled.trees[i].cz == tcz && s->felled.trees[i].index == tindex;
    }
    for (u32 i = 0; i < SIM_MAX_EVENTS; ++i) event |= s->events[i].type == SIM_EVENT_TREE_FELLED;
    CHECK(felled && event);
    CHECK(!world_circle_blocked_felled(s->world_seed, v3fx(tree.x, 0, tree.z), FX_RATIO(1, 10), &s->felled, false));
    /* it keeps coming: past the trunk within a few seconds */
    for (int t = 0; t < 300 && ws->pos.z < tree.z + FX_INT(2); ++t) sim_step(s, &(SimInput){ 0 });
    CHECK(ws->pos.z >= tree.z + FX_INT(2) || ws->ai_state != AI_CHASE);

    free(s);
}

/* Three moods, one at a time: a burst from full to 10 % still passes the scream. */
static void test_water_snake_moods(void)
{
    SimState *s = new_arena(306);
    Entity *ws = spawn_ahead(s, MOB_WATER_SNAKE, TEAM_MONSTER, FX_INT(6));
    CHECK(ws && ws->max_health >= 6000);
    if (!ws) { free(s); return; }
    ws->health = ws->max_health / 10;
    sim_step(s, &(SimInput){ 0 });
    CHECK(ws->boss_phase == 1 && ws->boss_move == BOSS_MOVE_PHASE);
    step_n(s, (SimInput){ 0 }, 120);
    CHECK(ws->boss_phase == 2);
    free(s);
}

static void test_aethran_language(void)
{
    AethranProgram *program = NULL;
    AethranError error = { 0 };
    AethranResources resources = { 100 };
    SimState *s = new_sim(444);
    Entity *player = (Entity *)sim_player(s);
    player->health = 40;

    CHECK(aethran_compile("⟐ NARA'VEL\n⌑ KAEL { NARA < NARA_MAX }\n✧ VAER\n⟡", &program, &error) == AETHRAN_OK);
    CHECK(aethran_execute(program, s, &resources, &error) == AETHRAN_OK);
    CHECK(player->health == 40 && resources.energy == 100);
    aethran_free(program); program = NULL;

    CHECK(aethran_compile("⟐ RAK'VEL\n◇ AETH { RAK }\n△ VRA { SAETH RAK }\n✧ VAER\n⟡", &program, &error) == AETHRAN_OK);
    CHECK(program && aethran_cost(program) > 0);
    aethran_free(program); program = NULL;

    CHECK(aethran_compile("⟐ VRA'KETH\n△ VRA { NARA = NARA + 10 }\n✧ VAER\n⟡", &program, &error) == AETHRAN_ERR_SEMANTIC);
    CHECK(program == NULL);
    CHECK(player->health == 40 && resources.energy == 100);

    CHECK(aethran_compile("⟐ VRA'KETH\n△ VRA { KOR = KOR + 10 }\n✧ VAER\n⟡", &program, &error) == AETHRAN_ERR_SEMANTIC);
    CHECK(program == NULL);
    CHECK(player->health == 40 && resources.energy == 100);

    CHECK(aethran_compile("set player.health = player.health + 1", &program, &error) == AETHRAN_ERR_SEMANTIC);
    CHECK(aethran_compile("set NARA = NARA / 0", &program, &error) == AETHRAN_ERR_SEMANTIC);
    free(s);
}


/* ------------------------------------------------------------ new spells */

/* An arena with `spell` in slot 3 (key 1), nothing on cooldown. */
static SimState *new_spell_arena(u64 seed, SpellId spell)
{
    SimState *s = new_arena(seed);
    s->player.slot_spell[2] = (u16)spell;
    return s;
}

static Entity *spawn_at(SimState *s, MobKind kind, fx x, fx z)
{
    const Entity *p = sim_player(s);
    Entity *m = sim_spawn_mob(s, kind, TEAM_MONSTER, v3fx(p->pos.x + x, 0, p->pos.z + z));
    m->flags &= (u16)~ENTITY_FLAG_SOLID;
    m->damage = 0;
    m->max_health = m->health = 100000;
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t) m->resist[t] = 0;
    return m;
}

static bool saw_event(const SimState *s, SimEventType type)
{
    for (u32 i = 0; i < SIM_MAX_EVENTS; ++i) if (s->events[i].type == type) return true;
    return false;
}

static void test_umbral_rift(void)
{
    SimState *s = new_spell_arena(81, SPELL_UMBRAL_RIFT);
    Entity *g = spawn_at(s, MOB_TROLL, 0, FX_INT(7));
    u32 id = g->id;
    Vec3fx from = sim_player(s)->pos;
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    const Entity *p = sim_player(s);
    fx moved = v3fx_length_xz(v3fx_sub(p->pos, from));
    CHECK(moved > FX_INT(2) && moved <= spell_def(SPELL_UMBRAL_RIFT)->cast_range + FX_ONE);
    CHECK(saw_event(s, SIM_EVENT_BLINK));
    CHECK(s->player.spell_cooldown_left[2] > 0);
    /* landing beside the troll bursts on it */
    if (sim_distance_xz(p->pos, find_entity(s, id)->pos) < FX_INT(3)) CHECK(find_entity(s, id)->health < 100000);
    free(s);
}

static void test_rime_nova(void)
{
    SimState *s = new_spell_arena(82, SPELL_RIME_NOVA);
    Entity *a = spawn_at(s, MOB_GHOUL, FX_INT(2), 0), *b = spawn_at(s, MOB_GHOUL, 0, FX_INT(-3));
    Entity *far = spawn_at(s, MOB_GHOUL, FX_INT(9), 0);
    u32 ia = a->id, ib = b->id, ifar = far->id;
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    CHECK(find_entity(s, ia)->health < 100000 && find_entity(s, ib)->health < 100000);
    CHECK(find_entity(s, ifar)->health == 100000);
    CHECK(find_entity(s, ia)->chill == spell_def(SPELL_RIME_NOVA)->effect_percent && find_entity(s, ia)->chill_ticks > 0);
    CHECK(find_entity(s, ia)->freeze_ticks == 0);
    /* the second ring finds them chilled: they freeze */
    step_n(s, (SimInput){ 0 }, (int)s->player.spell_cooldown_left[2]);
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    CHECK(find_entity(s, ia)->freeze_ticks > 0 && find_entity(s, ib)->freeze_ticks > 0);
    CHECK(saw_event(s, SIM_EVENT_FREEZE) && saw_event(s, SIM_EVENT_NOVA));
    free(s);
}

static void test_hollow_maw(void)
{
    SimState *s = new_spell_arena(83, SPELL_HOLLOW_MAW);
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    CHECK(count_kind(s, ENTITY_ZONE, TEAM_PLAYER) == 1);
    const Entity *z = NULL;
    for (u32 i = 0; i < s->entity_count; ++i) if (s->entities[i].kind == ENTITY_ZONE) z = &s->entities[i];
    Vec3fx centre = z->pos;
    Entity *g = spawn_at(s, MOB_GHOUL, 0, 0);
    g->pos = v3fx(centre.x + FX_RATIO(35, 10), centre.y, centre.z);
    g->ai_state = AI_RECOVER;
    u32 id = g->id;
    fx before = sim_distance_xz(g->pos, centre);
    step_n(s, (SimInput){ 0 }, 40);
    const Entity *gg = find_entity(s, id);
    CHECK(sim_distance_xz(gg->pos, centre) < before);          /* dragged in */
    CHECK(gg->health < 100000);                                 /* gnawed */
    step_n(s, (SimInput){ 0 }, (int)spell_def(SPELL_HOLLOW_MAW)->effect_ticks);
    CHECK(count_kind(s, ENTITY_ZONE, TEAM_PLAYER) == 0);
    CHECK(saw_event(s, SIM_EVENT_MAW_COLLAPSE));
    free(s);
}

static void test_soul_siphon(void)
{
    SimState *s = new_spell_arena(84, SPELL_SOUL_SIPHON);
    Entity *p = &s->entities[s->player.entity_index];
    p->health = 40;
    u32 ids[3];
    for (int i = 0; i < 3; ++i) ids[i] = spawn_at(s, MOB_GHOUL, 0, FX_INT(3 + 3 * i))->id;
    Entity *aside = spawn_at(s, MOB_GHOUL, FX_INT(5), FX_INT(5));
    u32 aside_id = aside->id;
    step_n(s, (SimInput){ .buttons = BUTTON_SPELL_3 }, 40);
    for (int i = 0; i < 3; ++i) CHECK(find_entity(s, ids[i])->health < 100000);   /* it bores through */
    CHECK(find_entity(s, aside_id)->health == 100000);
    CHECK(sim_player(s)->health > 40);                                            /* and drinks */
    CHECK(saw_event(s, SIM_EVENT_BEAM));
    free(s);
}

static void test_ember_mantle(void)
{
    SimState *s = new_spell_arena(85, SPELL_EMBER_MANTLE);
    u32 id = spawn_at(s, MOB_GHOUL, FX_INT(2), 0)->id;
    ModifierList mods;
    character_modifiers(s, &mods);
    i32 plain = character_spell_stats(&mods, SPELL_GRAVE_BOLT).hit_damage;
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    CHECK(s->player.mantle_ticks > 0);
    character_modifiers(s, &mods);
    CHECK(character_spell_stats(&mods, SPELL_GRAVE_BOLT).hit_damage > plain);     /* stokes every spell */
    step_n(s, (SimInput){ 0 }, 70);
    CHECK(find_entity(s, id)->health < 100000);
    step_n(s, (SimInput){ 0 }, (int)spell_def(SPELL_EMBER_MANTLE)->effect_ticks);
    CHECK(s->player.mantle_ticks == 0);
    character_modifiers(s, &mods);
    CHECK(character_spell_stats(&mods, SPELL_GRAVE_BOLT).hit_damage == plain);
    free(s);
}

static void test_storm_totem(void)
{
    SimState *s = new_spell_arena(86, SPELL_STORM_TOTEM);
    sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    CHECK(count_kind(s, ENTITY_ZONE, TEAM_PLAYER) == 1);
    u32 id = spawn_at(s, MOB_GHOUL, FX_INT(2), FX_INT(4))->id;
    step_n(s, (SimInput){ 0 }, 80);
    CHECK(find_entity(s, id)->health < 100000);
    CHECK(saw_event(s, SIM_EVENT_TOTEM_ZAP));
    for (int i = 0; i < 3; ++i) {
        step_n(s, (SimInput){ 0 }, (int)s->player.spell_cooldown_left[2]);
        sim_step(s, &(SimInput){ .buttons = BUTTON_SPELL_3 });
    }
    CHECK(count_kind(s, ENTITY_ZONE, TEAM_PLAYER) == spell_def(SPELL_STORM_TOTEM)->summon_limit);
    free(s);
}

/* The new spells play the circle's runes: Chain arcs off a siphon, Splinter
 * splits a maw, and two runs with the same inputs stay in step. */
static void test_new_spells_with_runes(void)
{
    SimState *s = new_spell_arena(87, SPELL_SOUL_SIPHON);
    s->player.spell_runes[2][CIRCLE_CORE] = (SpellRune){ SRUNE_STORM_SIGIL, RARITY_BLUE, 100, 0 };
    s->player.spell_runes[2][1] = (SpellRune){ SRUNE_CHAIN, RARITY_VIOLET, 100, 0 };
    SpellDef def;
    spell_def_for_sim(s, SPELL_SOUL_SIPHON, &def);
    SpellEffects e;
    spellcraft_resolve_def(s->player.spell_runes[2], &def, &e);
    CHECK(e.chain_targets > 0 && e.element == DAMAGE_LIGHTNING);
    spawn_at(s, MOB_GHOUL, 0, FX_INT(4));
    u32 side = spawn_at(s, MOB_GHOUL, FX_INT(3), FX_INT(4))->id;    /* off the line, within arc range */
    step_n(s, (SimInput){ .buttons = BUTTON_SPELL_3 }, 20);
    CHECK(find_entity(s, side)->health < 100000);
    CHECK(saw_event(s, SIM_EVENT_ARC));

    CHECK(!spell_rune_fits(SRUNE_SPLINTER, SPELL_SOUL_SIPHON));
    CHECK(spell_rune_fits(SRUNE_DEEP_FREEZE, SPELL_RIME_NOVA));
    free(s);

    SimState *a = new_spell_arena(88, SPELL_HOLLOW_MAW), *b = new_spell_arena(88, SPELL_HOLLOW_MAW);
    for (int k = 0; k < 2; ++k) {
        SimState *t = k ? b : a;
        t->player.slot_spell[3] = SPELL_STORM_TOTEM;
        t->player.slot_spell[4] = SPELL_EMBER_MANTLE;
        for (int i = 0; i < 6; ++i) spawn_at(t, MOB_GHOUL, FX_INT(i - 3), FX_INT(5 + i));
    }
    for (int i = 0; i < 900; ++i) {
        SimInput in = { .yaw_delta = (i16)((i % 7) * 40 - 120), .buttons = (u16)(BUTTON_SPELL_3 | BUTTON_SPELL_4 | BUTTON_SPELL_5) };
        sim_step(a, &in);
        sim_step(b, &in);
    }
    CHECK(sim_hash(a) == sim_hash(b));
    free(a);
    free(b);
}

static void slay_elite(SimState *s, EliteRank rank)
{
    Entity *e = spawn_ahead(s, MOB_GHOUL, TEAM_MONSTER, FX_INT(6));
    e->elite = (u8)rank;
    sim_apply_damage(s, e, (Hit){ .amount = 1000000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    sim_remove_flagged(s);
}

static void test_spell_pages_and_learning(void)
{
    SimState *s = new_at_altar(89);
    PlayerState *ps = &s->player;
    ps->slot_spell[2] = ps->slot_spell[3] = ps->slot_spell[4] = SPELL_NONE;   /* a fresh run's loadout */
    CHECK(ps->known_spells == SPELL_KNOWN_START);
    CHECK(!sim_spell_known(s, SPELL_RIME_NOVA));

    /* unknown spells cannot be put in, and there is nothing to choose yet */
    command(s, CMD_ALTAR_SPELL, 2);
    command(s, CMD_ALTAR_LEARN, SPELL_RIME_NOVA);
    command(s, CMD_CHOOSE_SPELL, 0);
    CHECK(ps->slot_spell[2] == SPELL_NONE && ps->known_spells == SPELL_KNOWN_START);

    /* elites carry scraps; enough of them are a page, and a page is a choice */
    const u32 cost = spell_page_cost(ps);
    CHECK(cost > SCRAPS_CHAMPION);
    slay_elite(s, ELITE_CHAMPION);
    CHECK(ps->page_scraps == SCRAPS_CHAMPION && ps->spell_pages == 0 && !spell_offer_open(ps));
    sim_find_scraps(s, sim_player(s)->pos, cost - SCRAPS_CHAMPION);
    CHECK(ps->spell_pages == 1 && ps->page_scraps == 0 && ps->pages_waiting == 1 && spell_offer_open(ps));
    CHECK(ps->known_spells == SPELL_KNOWN_START);
    CHECK(spell_page_cost(ps) > cost);                        /* the next one takes more */
    for (int i = 0; i < SPELL_OFFER; ++i) {
        CHECK(ps->spell_options[i] != SPELL_NONE && !sim_spell_known(s, (SpellId)ps->spell_options[i]));
        CHECK(ps->spell_options[i] != ps->spell_options[(i + 1) % SPELL_OFFER]);
    }

    /* only the chosen one is learned, straight into the empty slot */
    const SpellId learned = (SpellId)ps->spell_options[1], passed = (SpellId)ps->spell_options[0];
    command(s, CMD_CHOOSE_SPELL, SPELL_OFFER);                /* no such choice */
    CHECK(ps->pages_waiting == 1);
    command(s, CMD_CHOOSE_SPELL, 1);
    CHECK(sim_spell_known(s, learned) && !sim_spell_known(s, passed) && ps->slot_spell[2] == (u16)learned);
    CHECK(ps->pages_waiting == 0 && !spell_offer_open(ps));
    CHECK(saw_event(s, SIM_EVENT_SPELL_LEARNED));

    /* the altar swaps a known spell in; slots trade places, circles and all */
    ps->spell_runes[0][CIRCLE_CORE] = (SpellRune){ SRUNE_GRAVE_SIGIL, RARITY_GREEN, 100, 0 };
    command(s, CMD_ALTAR_SPELL, 2);
    command(s, CMD_ALTAR_LEARN, SPELL_GRAVE_BOLT);
    CHECK(ps->slot_spell[2] == SPELL_GRAVE_BOLT && ps->slot_spell[0] == (u16)learned);
    CHECK(ps->spell_runes[2][CIRCLE_CORE].kind == SRUNE_GRAVE_SIGIL && ps->spell_runes[0][CIRCLE_CORE].kind == SRUNE_NONE);

    /* far from an altar nothing changes */
    Entity *p = &s->entities[ps->entity_index];
    p->pos.x += FX_INT(300);
    command(s, CMD_ALTAR_LEARN, SPELL_HEX_SLAM);
    CHECK(ps->slot_spell[2] == SPELL_GRAVE_BOLT);

    /* pages found while one waits are offered one after the other, and they
     * run out once every spell is known or on offer */
    for (int i = 0; i < SPELL_COUNT + 2; ++i) sim_find_page(s, p->pos);
    CHECK(ps->pages_waiting == SPELL_COUNT - 4 && ps->spell_pages == SPELL_COUNT - 3);
    CHECK(spell_page_cost(ps) == 0);
    slay_elite(s, ELITE_RARE);
    CHECK(ps->page_scraps == 0);
    for (int i = 0; i < SPELL_COUNT; ++i) command(s, CMD_CHOOSE_SPELL, 0);
    CHECK(ps->known_spells == SPELL_KNOWN_ALL && ps->pages_waiting == 0 && !spell_offer_open(ps));
    free(s);

    /* a ladder boss in turn carries a whole page, out of turn only scraps */
    s = new_arena(90);
    spawn_ahead(s, MOB_CRYPT_LORD, TEAM_MONSTER, FX_INT(6));
    kill_monsters(s, MOB_CRYPT_LORD);
    CHECK(s->player.spell_pages == 1 && s->player.pages_waiting == 1);
    CHECK(s->player.pages_bound == 0);
    sim_remove_flagged(s);
    spawn_ahead(s, MOB_CRYPT_LORD, TEAM_MONSTER, FX_INT(6));
    kill_monsters(s, MOB_CRYPT_LORD);
    CHECK(s->player.pages_bound == 1 && s->player.spell_pages == 2);
    free(s);
}

/* The way to the first boss: the ladder's light stands at a crypt, the same
 * for every run of a seed, and moves on once that crypt is done. */
static void test_light_leads_to_crypts(void)
{
    u32 found = 0;
    for (u64 seed = 500; seed < 520; ++seed) {
        SimState *s = new_sim(seed), *again = new_sim(seed);
        CHECK(s->ladder_lair == again->ladder_lair && s->ladder_lair_x == again->ladder_lair_x && s->ladder_lair_z == again->ladder_lair_z);
        Site crypt;
        if (s->ladder_lair && ladder_find_crypt(s, sim_player(s)->pos, &crypt)) {
            ++found;
            CHECK(crypt.kind == SITE_CRYPT && crypt.x == s->ladder_lair_x && crypt.z == s->ladder_lair_z);
            s->site_records[s->site_record_count++] = (SiteRecord){ crypt.cell_x, crypt.cell_z, SITE_FLAG_CLEARED, { 0 } };
            ladder_place_lair(s);
            CHECK(!s->ladder_lair || s->ladder_lair_x != crypt.x || s->ladder_lair_z != crypt.z);
        }
        free(s);
        free(again);
    }
    CHECK(found >= 19);
}

static u32 affix_count(u16 bits) { u32 n = 0; for (; bits; bits &= (u16)(bits - 1)) n++; return n; }

/* Elites: seeded rolls, more of them with threat, and each modifier doing its job. */
static void test_elite_modifiers(void)
{
    SimState *a = new_sim(7), *b = new_sim(7);
    u16 fa = sim_roll_elite_affixes(a, sim_player(a)->pos, ELITE_RARE, MOB_GHOUL), fb = sim_roll_elite_affixes(b, sim_player(b)->pos, ELITE_RARE, MOB_GHOUL);
    CHECK(fa == fb && affix_count(fa) == 2);
    CHECK(affix_count(sim_roll_elite_affixes(a, sim_player(a)->pos, ELITE_CHAMPION, MOB_GHOUL)) == 1);
    for (int i = 0; i < 200; ++i)   /* a wisp never rolls a bite or a blink */
        CHECK(!(sim_roll_elite_affixes(a, sim_player(a)->pos, ELITE_RARE, MOB_WISP) & ((1u << ELITE_AFFIX_VAMPIRIC) | (1u << ELITE_AFFIX_BLINKING))));

    u32 young = 0, old = 0;
    for (int i = 0; i < 2000; ++i) young += sim_roll_pack_rank(a, sim_player(a)->pos) != ELITE_NONE;
    b->tick = AGE_TICKS_PER_YEAR * 8u;
    for (int i = 0; i < 2000; ++i) old += sim_roll_pack_rank(b, sim_player(b)->pos) != ELITE_NONE;
    CHECK(young > 60 && young < 280);     /* about 8 % of packs at the start */
    CHECK(old > young * 3);
    CHECK(affix_count(sim_roll_elite_affixes(b, sim_player(b)->pos, ELITE_RARE, MOB_GHOUL)) == 4);

    const Entity *p = sim_player(a);
    Vec3fx far = v3fx_add(p->pos, v3fx(FX_INT(40), 0, 0));
    Entity *plain = sim_spawn_mob(a, MOB_GHOUL, TEAM_MONSTER, far);
    Entity *m = sim_spawn_mob(a, MOB_GHOUL, TEAM_MONSTER, far);
    sim_make_elite(a, m, ELITE_RARE, (1u << ELITE_AFFIX_SHIELDED) | (1u << ELITE_AFFIX_HASTED) | (1u << ELITE_AFFIX_VOLATILE));
    CHECK(m->max_health > plain->max_health * 2 && m->damage > plain->damage);
    CHECK(m->ward == m->ward_max && m->ward > 0);
    CHECK(sim_mob_windup_ticks(m) < sim_mob_windup_ticks(plain));

    /* the ward soaks the hit, then comes back when left alone */
    i32 health = m->health;
    Hit hit = { m->ward / 2, 0, TEAM_PLAYER, DAMAGE_PHYSICAL, 0, 0, 0 };
    sim_apply_damage(a, m, hit);
    CHECK(m->health == health && m->ward < m->ward_max);
    for (u32 t = 0; t < TUNE_ELITE_WARD_REGEN_DELAY + TUNE_ELITE_WARD_REGEN_TICKS + 2u; ++t) sim_update_elite(a, m);
    CHECK(m->ward == m->ward_max);

    /* Stalwart shrugs off ice */
    Entity *s = sim_spawn_mob(a, MOB_GHOUL, TEAM_MONSTER, far);
    sim_make_elite(a, s, ELITE_CHAMPION, 1u << ELITE_AFFIX_STALWART);
    s->freeze_ticks = 60;
    sim_update_elite(a, s);
    CHECK(s->freeze_ticks == 0);

    /* Volatile: a monster strike waits where it fell */
    u32 strikes = 0;
    sim_kill_mob(a, m);
    for (u32 i = 0; i < a->entity_count; ++i)
        strikes += a->entities[i].kind == ENTITY_STRIKE && a->entities[i].team == TEAM_MONSTER;
    CHECK(strikes == 1);
    free(a);
    free(b);
}

/* ------------------------------------------------------------------ relics */

static Item relic_item(RelicId id)
{
    Item it = { .present = 1, .slot = relic_def(id)->slot, .rarity = RARITY_VIOLET, .item_level = 1, .relic = (u8)id };
    return it;
}

static void test_relic_rolls(void)
{
    /* every relic belongs to a slot, and every slot offers two */
    u32 per_slot[ITEM_SLOT_COUNT] = { 0 };
    for (u32 r = 1; r < RELIC_COUNT; ++r) {
        CHECK(relic_def((RelicId)r)->slot < ITEM_SLOT_COUNT);
        CHECK(relic_def((RelicId)r)->name[0] && relic_def((RelicId)r)->rule[0]);
        per_slot[relic_def((RelicId)r)->slot]++;
    }
    for (int sl = 0; sl < ITEM_SLOT_COUNT; ++sl) CHECK(per_slot[sl] == 2);

    /* always: violet, a relic of its own slot, one affix fewer; same seed, same item */
    Rng a, b;
    rng_seed(&a, 77, 0);
    rng_seed(&b, 77, 0);
    u32 seen[RELIC_COUNT] = { 0 };
    for (int i = 0; i < 600; ++i) {
        Item x, y;
        item_generate_ex(&x, &a, 9, FX_ONE, RARITY_VIOLET, 100, ITEM_ANY_SLOT);
        item_generate_ex(&y, &b, 9, FX_ONE, RARITY_VIOLET, 100, ITEM_ANY_SLOT);
        CHECK(memcmp(&x, &y, sizeof x) == 0);
        CHECK(x.rarity == RARITY_VIOLET && x.relic != RELIC_NONE && relic_def((RelicId)x.relic)->slot == x.slot);
        CHECK(x.affix_count >= 3 && x.affix_count <= 4);
        seen[x.relic]++;
    }
    for (u32 r = 1; r < RELIC_COUNT; ++r) CHECK(seen[r] > 0);

    /* never: no relic at 0 %, and never on green or blue */
    for (int i = 0; i < 300; ++i) {
        Item x;
        item_generate_ex(&x, &a, 9, FX_ONE, RARITY_VIOLET, 0, ITEM_ANY_SLOT);
        CHECK(x.relic == RELIC_NONE);
        item_generate_ex(&x, &a, 9, FX_ONE, RARITY_GREEN, 100, ITEM_ANY_SLOT);
        if (x.rarity != RARITY_VIOLET) CHECK(x.relic == RELIC_NONE);
    }
}

static void test_relic_effects(void)
{
    Item eq[ITEM_SLOT_COUNT] = { 0 };
    SpellEffects e;
    const SpellDef *bolt = spell_def(SPELL_GRAVE_BOLT), *slam = spell_def(SPELL_HEX_SLAM);

    /* the Crown splits bolts, not cones */
    eq[ITEM_SLOT_HOOD] = relic_item(RELIC_CROWN_OF_SPLINTERS);
    e = (SpellEffects){ 0 }; relic_apply(eq, 0, bolt, false, &e);
    CHECK(e.splinters == RELIC_CROWN_SPLINTERS && e.splinter_damage == RELIC_CROWN_DAMAGE);
    e = (SpellEffects){ 0 }; relic_apply(eq, 0, slam, false, &e);
    CHECK(e.splinters == 0);

    /* the Lens melts every splinter into the main hit */
    eq[ITEM_SLOT_AMULET] = relic_item(RELIC_CONVERGING_LENS);
    e = (SpellEffects){ 0 }; relic_apply(eq, 0, bolt, false, &e);
    CHECK(e.splinters == 0 && e.more_damage == (i16)(RELIC_CROWN_SPLINTERS * RELIC_CROWN_DAMAGE * RELIC_LENS_EFFICIENCY / 100));

    /* the Coil arcs projectiles; a relic in the bag does nothing */
    Item none[ITEM_SLOT_COUNT] = { 0 };
    none[ITEM_SLOT_RING] = relic_item(RELIC_THUNDERBOUND_COIL);
    e = (SpellEffects){ 0 }; relic_apply(none, 0, bolt, false, &e);
    CHECK(e.chain_targets == RELIC_COIL_ARCS && e.chain_damage == RELIC_COIL_DAMAGE);
    none[ITEM_SLOT_RING].present = 0;
    e = (SpellEffects){ 0 }; relic_apply(none, 0, bolt, false, &e);
    CHECK(e.chain_targets == 0);

    /* Shadowstride only on the primary slot; Stillwater asks if the mage stands still */
    Item boots[ITEM_SLOT_COUNT] = { 0 };
    boots[ITEM_SLOT_BOOTS] = relic_item(RELIC_SHADOWSTRIDE);
    e = (SpellEffects){ 0 }; relic_apply(boots, 0, bolt, false, &e); CHECK(e.on_dash == 1);
    e = (SpellEffects){ 0 }; relic_apply(boots, 1, bolt, false, &e); CHECK(e.on_dash == 0);
    boots[ITEM_SLOT_BOOTS] = relic_item(RELIC_STILLWATER);
    e = (SpellEffects){ 0 }; relic_apply(boots, 0, bolt, true, &e);  CHECK(e.more_damage == RELIC_STILL_MORE);
    e = (SpellEffects){ 0 }; relic_apply(boots, 0, bolt, false, &e); CHECK(e.more_damage == RELIC_STILL_LESS);

    /* worn in the sim: the Covenant halves the cooldown shown and played */
    SimState *s = new_arena(5);
    ModifierList mods;
    character_modifiers(s, &mods);
    SpellStats plain = character_slot_stats(s, &mods, 0);
    s->player.equipped[ITEM_SLOT_AMULET] = relic_item(RELIC_SANGUINE_COVENANT);
    character_modifiers(s, &mods);
    SpellStats fast = character_slot_stats(s, &mods, 0);
    CHECK(fast.cooldown_ticks * 2 <= plain.cooldown_ticks + 1);
    free(s);
}

static u32 count_relic_events(const SimState *s, RelicId id, u32 since)
{
    u32 n = 0;
    for (u32 i = since; i < s->event_count; ++i) {
        const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
        if (ev->type == SIM_EVENT_RELIC && ev->amount == (i32)id) n++;
    }
    return n;
}

static void test_relic_casts(void)
{
    /* the Fourth Bell rings on every 4th cast of the slot and skips its cooldown */
    SimState *s = new_arena(12);
    s->player.equipped[ITEM_SLOT_STAFF] = relic_item(RELIC_FOURTH_BELL);
    u32 since = s->event_count, casts = 0;
    for (int t = 0; t < 60 * 8 && casts < 8; ++t) {
        u32 before = s->event_count;
        sim_step(s, &(SimInput){ .buttons = BUTTON_PRIMARY });
        for (u32 i = before; i < s->event_count; ++i) {
            const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
            if (ev->type != SIM_EVENT_CAST) continue;
            casts++;
            if (casts % RELIC_BELL_EVERY == 0) CHECK(s->player.spell_cooldown_left[0] == 0);
        }
    }
    CHECK(casts == 8 && count_relic_events(s, RELIC_FOURTH_BELL, since) == 2);
    free(s);

    /* the Covenant costs health, but never the last point */
    s = new_arena(13);
    s->player.equipped[ITEM_SLOT_AMULET] = relic_item(RELIC_SANGUINE_COVENANT);
    Entity *p = &s->entities[s->player.entity_index];
    i32 full = p->health;
    sim_step(s, &(SimInput){ .buttons = BUTTON_PRIMARY });
    CHECK(p->health < full);
    p->health = 1;
    step_n(s, (SimInput){ .buttons = BUTTON_PRIMARY }, 120);
    CHECK(p->health >= 1);
    free(s);

    /* the Shattered Mirror bursts around a crit */
    s = new_arena(14);
    s->player.equipped[ITEM_SLOT_RING] = relic_item(RELIC_SHATTERED_MIRROR);
    Entity *a = spawn_ahead(s, MOB_TROLL, TEAM_MONSTER, FX_INT(5));
    Entity *b = spawn_ahead(s, MOB_TROLL, TEAM_MONSTER, FX_INT(6));
    i32 b_before = b->health;
    Hit plain = { 50, 0, TEAM_PLAYER, DAMAGE_PHYSICAL, 0, 1, 0 };
    sim_craft_on_hit(s, a, plain, 50);
    CHECK(b->health == b_before);
    Hit crit = plain; crit.crit = 1;
    sim_craft_on_hit(s, a, crit, 50);
    CHECK(b->health < b_before);
    free(s);
}

static void test_loot_filter(void)
{
    SimState *s = new_arena(21);
    command(s, CMD_LOOT_FILTER, loot_filter_make(RARITY_BLUE, 1u << ITEM_SLOT_BOOTS));
    CHECK(loot_filter_min_rarity(s->player.loot_filter) == RARITY_BLUE);

    Item green = { .present = 1, .slot = ITEM_SLOT_RING, .rarity = RARITY_GREEN, .item_level = 1 };
    Item boots = { .present = 1, .slot = ITEM_SLOT_BOOTS, .rarity = RARITY_VIOLET, .item_level = 1 };
    Item blue  = { .present = 1, .slot = ITEM_SLOT_RING, .rarity = RARITY_BLUE, .item_level = 1 };
    Item relic = relic_item(RELIC_STILLWATER);   /* boots, but relics always pass */
    CHECK(!loot_filter_accepts(s->player.loot_filter, &green));
    CHECK(!loot_filter_accepts(s->player.loot_filter, &boots));
    CHECK(loot_filter_accepts(s->player.loot_filter, &blue));
    CHECK(loot_filter_accepts(s->player.loot_filter, &relic));

    const Item drops[4] = { green, boots, blue, relic };
    const Entity *p = sim_player(s);
    for (int i = 0; i < 4; ++i) {
        Entity *l = sim_spawn_entity(s, ENTITY_LOOT, p->pos);
        l->item = drops[i];
        l->radius = TUNE_LOOT_PICKUP_RADIUS;
        l->timer_ticks = TUNE_LOOT_LIFETIME_TICKS;
    }
    sim_step(s, &(SimInput){ 0 });
    u32 bagged = 0, lying = 0;
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i) bagged += s->player.bag[i].present;
    for (u32 i = 0; i < s->entity_count; ++i) lying += s->entities[i].kind == ENTITY_LOOT;
    CHECK(bagged == 2 && lying == 2);
    free(s);
}

static void put_at_settler(SimState *s, CampNpc npc)
{
    const CampSpot *sp = &s->camp.spot[npc];
    put_player(s, v3fx(sp->x + FX_INT(1), 0, sp->z));
}

/* A village lives (sim/village.h): its people find their way, do their work,
 * fall in and out with each other, and it all repeats exactly. */
/* A mage walks into a settlement and its people wake. */
static VillageState *visit(SimState *s, const Site *site)
{
    put_player(s, v3fx(site->x, sim_ground_at(s, site->x, site->z), site->z));
    s->tick -= s->tick % 30;
    village_update(s, s->event_count);
    for (u32 i = 0; i < VILLAGE_SLOTS; ++i) {
        VillageState *v = &s->villages.slot[i];
        if (village_lives(v) && v->awake && v->site.cell_x == site->cell_x && v->site.cell_z == site->cell_z) return v;
    }
    return NULL;
}

static bool settlement_of(const SimState *s, SiteKind kind, Site *out)
{
    for (i32 z = -5; z <= 5; ++z)
        for (i32 x = -5; x <= 5; ++x)
            if (village_in_cell(s->world_seed, x, z, out) && out->kind == kind) return true;
    return false;
}

static VillageState *visit_nearest(SimState *s)
{
    Site site;
    return village_nearest_to_start(s->world_seed, &site) ? visit(s, &site) : NULL;
}

static void test_village_plan(void)
{
    u32 found = 0;
    for (u64 seed = 1; seed <= 8; ++seed) {
        SimState *s = new_sim(seed);
        Site site;
        if (!settlement_of(s, seed <= 5 ? SITE_VILLAGE : SITE_TOWN, &site)) { free(s); continue; }
        const VillageState *v = visit(s, &site);
        CHECK(v != NULL);
        if (!v) { free(s); continue; }
        found++;
        const VillagePlan *plan = village_plan(s->world_seed, &v->site);
        CHECK(v->count >= 6 && plan->house_count >= 3 && village_places_of(plan, PLACE_GREEN) >= 2);
        /* from every place to every other one, never through a wall */
        for (u32 from = 0; from < plan->place_count; ++from)
            for (u32 to = 0; to < plan->place_count; ++to) {
                if (plan->place[from].door != from || plan->place[to].door != to) continue;   /* the doorsteps and the open */
                fx x = plan->place[from].x, z = plan->place[from].z;
                u32 legs = 0;
                while ((x != plan->place[to].x || z != plan->place[to].z) && legs < 200) {
                    fx nx, nz;
                    village_way(plan, to, x, z, &nx, &nz);
                    CHECK(village_open(plan, nx, nz));
                    x = nx; z = nz;
                    legs++;
                }
                CHECK(legs < 200);
            }
        /* and from the doorstep on, over floors and stairs, in short strides */
        for (u32 i = 0; i < plan->place_count; ++i) {
            const VillagePlace *at = &plan->place[i];
            CHECK(plan->place[at->door].door == at->door && (at->door == i) == (at->route_count == 0));
            for (u32 k = 0; k < at->route_count; ++k) {
                Vec3fx here = plan->route[at->route + k];
                fx floor = sim_floor_at(s, v3fx(here.x, here.y + FX_RATIO(3, 10), here.z));
                CHECK(fx_abs(floor - here.y) < FX_RATIO(3, 10));
                if (k > 0) CHECK(fx_abs(here.y - plan->route[at->route + k - 1].y) < FX_RATIO(4, 10));
            }
        }
        /* names are told apart, families live under one roof */
        for (u32 a = 0; a < v->count; ++a) {
            const Villager *p = &v->who[a];
            CHECK(p->home < plan->house_count);
            if (p->partner != VILLAGE_NOBODY) CHECK(v->who[p->partner].partner == a && v->who[p->partner].home == p->home);
            if (p->parent != VILLAGE_NOBODY) CHECK(v->who[p->parent].home == p->home && v->who[p->parent].age_at_start >= p->age_at_start + 18);
            CHECK(p->bed < plan->place_count && plan->place[p->bed].door == p->home);
            for (u32 b = 0; b < a; ++b) CHECK(v->who[b].bed != p->bed);
            for (u32 b = 0; b < a; ++b) CHECK(v->who[b].female != p->female || v->who[b].name % VILLAGE_NAMES != p->name % VILLAGE_NAMES);
        }
        free(s);
    }
    CHECK(found >= 6);
}

static void test_village_life(void)
{
    SimState *s = new_sim(4), *t = new_sim(4);
    VillageState *v = visit_nearest(s);
    CHECK(v != NULL && visit_nearest(t) != NULL);
    if (!v) { free(s); free(t); return; }
    const VillagePlan *plan = village_plan(s->world_seed, &v->site);
    fx last_x[VILLAGE_MAX_PEOPLE] = { 0 }, last_z[VILLAGE_MAX_PEOPLE] = { 0 };
    u8 walked[VILLAGE_MAX_PEOPLE] = { 0 };
    u32 worked = 0, slept = 0, still = 0, upstairs = 0, carried = 0, filled = 0, bought = 0, night = 0, abed = 0;
    for (u32 tick = 0; tick < 3u * VILLAGE_DAY_TICKS; ++tick) {   /* three days, the village alone: quick */
        village_update(s, s->event_count);
        village_update(t, t->event_count);
        s->tick++;
        t->tick++;
        for (u32 i = 0; i < v->count; ++i) {   /* somebody brought in what was made; somebody bought what they lacked */
            if (v->who[i].said_tick != s->tick - 1u) continue;
            filled += v->who[i].said == DEAL_SOLD && v->who[i].job != JOB_MERCHANT;
            bought += v->who[i].said == DEAL_BOUGHT && v->who[i].job != JOB_MERCHANT;
        }
        if (tick % 60 != 0) continue;
        bool small_hours = village_hour(s->tick) == 3;
        for (u32 i = 0; i < v->count; ++i) {
            const Villager *p = &v->who[i];
            carried += p->carry != CARRY_NONE && p->walking;
            if (small_hours && p->job != JOB_WATCH && p->job != JOB_CHILD && !p->gone) { night++; abed += p->deed == DEED_SLEEP; }
            if (villager_inside(p)) CHECK(fx_abs(sim_floor_at(s, v3fx(p->x, p->y + FX_RATIO(3, 10), p->z)) - p->y) < FX_RATIO(4, 10));
            else if (!village_open(plan, p->x, p->z)) {   /* a few steps between the doorstep and the open */
                bool at_door = false;
                for (u32 k = 0; k < plan->place_count; ++k) at_door |= plan->place[k].door == k && sim_distance_xz(v3fx(plan->place[k].x, 0, plan->place[k].z), v3fx(p->x, 0, p->z)) < FX_INT(6);
                CHECK(at_door);
            }
            worked += p->deed == DEED_WORK && p->there;
            slept += p->deed == DEED_SLEEP && p->there && p->room == p->bed;
            upstairs += villager_inside(p) && p->y > sim_ground_at(s, p->x, p->z) + FX_INT(2);
            still += p->walking && walked[i] && p->x == last_x[i] && p->z == last_z[i];
            walked[i] = p->walking;
            last_x[i] = p->x;
            last_z[i] = p->z;
        }
    }
    CHECK(worked > 0 && slept > 0 && upstairs > 0 && still < 5);
    CHECK(carried > 0 && filled > 0 && bought > 0 && night > 0 && abed * 10 >= night * 8);   /* the day has its order */
    CHECK(v->warm_talks > 0 && v->warm_talks + v->quarrels >= 6);   /* kin quarrel seldom, and the market takes its hours */
    CHECK(sim_hash(s) == sim_hash(t));
    v->likes[1][2]++;
    CHECK(sim_hash(s) != sim_hash(t));
    free(t);
    free(s);
}

/* The mage reads the notice board, close by only, and is done with it on walking off. */
static void put_at_board(SimState *s, const VillageState *v)
{
    fx bx, bz;
    Angle yaw;
    village_board_at(s, v, &bx, &bz, &yaw);
    put_player(s, v3fx(bx, 0, bz + FX_ONE));
}

static void test_village_mage(void)
{
    SimState *s = new_sim(4);
    VillageState *v = visit_nearest(s);
    CHECK(v != NULL);
    if (!v) { free(s); return; }
    u32 who = 0;
    fx bx, bz;
    Angle yaw;
    village_board_at(s, v, &bx, &bz, &yaw);
    put_player(s, v3fx(bx + FX_INT(40), 0, bz));
    command(s, CMD_VILLAGER, cmd_villager_arg(VILLAGE_OP_BOARD, 0));   /* far away */
    CHECK(!village_reads_board(s) && !village_board_in_reach(s));
    put_at_board(s, v);
    CHECK(village_board_in_reach(s));
    command(s, CMD_ERRAND, cmd_villager_arg(ERRAND_OP_TAKE, 0));        /* not reading yet */
    CHECK(s->villages.errand[0].kind == ERRAND_NONE);
    command(s, CMD_VILLAGER, cmd_villager_arg(VILLAGE_OP_BOARD, 0));
    CHECK(village_reads_board(s));
    command(s, CMD_VILLAGER, cmd_villager_arg(VILLAGE_OP_LEAVE, 0));
    CHECK(!village_reads_board(s));
    command(s, CMD_VILLAGER, cmd_villager_arg(VILLAGE_OP_BOARD, 0));
    put_player(s, v3fx(bx + FX_INT(9), 0, bz));
    for (int i = 0; i < 4; ++i) sim_step(s, &(SimInput){ 0 });
    CHECK(!village_reads_board(s));                                      /* walked off */

    /* a monster in the village: everybody near runs home; who kills it is thanked */
    const VillagePlace *door = &village_plan(s->world_seed, &v->site)->place[v->who[who].home];
    v->who[who].x = door->x;
    v->who[who].z = door->z;
    v->who[who].room = VILLAGE_NOBODY;
    v->who[who].deed = DEED_NONE;
    Entity *m = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, v3fx(v->who[who].x, sim_ground_at(s, v->who[who].x, v->who[who].z), v->who[who].z));
    u32 id = m->id;
    put_player(s, v3fx(v->site.x - FX_INT(70), 0, v->site.z));
    for (int i = 0; i < 40; ++i) sim_step(s, &(SimInput){ 0 });
    CHECK(v->who[who].deed == DEED_HIDE);
    i32 before = v->who[who].regard = 0;
    m = sim_find_entity(s, id);
    CHECK(m != NULL);
    u32 first = s->event_count;
    if (m) sim_apply_damage(s, m, (Hit){ .amount = 100000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
    village_update(s, first);
    CHECK(v->who[who].regard > before && v->who[who].memory[0].kind == MEMORY_RESCUE);
    free(s);
}

/* The books balance, scarcity is dear, plenty is cheap, the mage can trade,
 * and monsters slain round about bring the gatherers back to the woods. */
static void test_village_market(void)
{
    Market m;
    market_open(&m, 20, false);
    i32 money = m.chest, purse = 1000;
    CHECK(market_buy(&m, GOOD_GRAIN, 3, &purse) == 3 && purse == 1000 - 3 * m.price[GOOD_GRAIN]);
    i32 pay = 0;
    market_sell(&m, GOOD_WOOD, 2, &pay);
    CHECK(pay == 2 * (m.price[GOOD_WOOD] * 4 / 5));
    CHECK(m.chest + purse + pay == money + 1000);                    /* no Heller made or lost */
    Demand d = { { 0 } };
    for (int g = 0; g < GOOD_COUNT; ++g) d.per_day[g] = 10;
    m.stock[GOOD_TOOLS] = 0;
    m.stock[GOOD_ALE] = 200;
    for (int h = 0; h < 24; ++h) market_hour(&m, &d);
    CHECK(m.price[GOOD_TOOLS] > GOOD_BASE[GOOD_TOOLS] * 3 / 2 && m.price[GOOD_ALE] < GOOD_BASE[GOOD_ALE]);
    i32 merchant = 200;
    bool in = false;
    CHECK(market_trade_outside(&m, &merchant, &in) == GOOD_TOOLS && in);   /* the dearest is brought in */
    m.chest = 0;
    pay = 0;
    market_sell(&m, GOOD_GRAIN, 1, &pay);
    CHECK(pay == 0 && m.chest == 0);                                    /* an empty chest pays nothing */

    SimState *s = new_sim(4);
    VillageState *v = visit_nearest(s);
    CHECK(v != NULL);
    if (!v) { free(s); return; }
    s->next_spawn_tick = UINT32_MAX;
    s->player.gold = 100;
    i32 price = village_market_price(s, GOOD_WOOD), stock = village_market_stock(s, GOOD_WOOD);
    CHECK(price > 0 && stock > 0);
    CHECK(village_market_buy(s, GOOD_WOOD, 1) && s->player.gold == 100u - (u32)price && village_market_stock(s, GOOD_WOOD) == stock - 1);
    CHECK(!village_market_buy(s, GOOD_WOOD, 1000));
    u32 gold = s->player.gold;
    CHECK(village_market_sell(s, GOOD_IRON, 2) && s->player.gold > gold && v->market.stock[GOOD_IRON] >= 2);
    v->wild = 90;
    put_player(s, v3fx(v->site.x, 0, v->site.z));
    for (int k = 0; k < 6; ++k) {
        Entity *e = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, v3fx_add(sim_player(s)->pos, v3fx(FX_INT(30), 0, 0)));
        u32 first = s->event_count;
        sim_apply_damage(s, e, (Hit){ .amount = 100000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
        village_update(s, first);
    }
    CHECK(v->wild <= 90 - 6 * 7);
    u32 heads = 0, poor = 0;
    for (u32 i = 0; i < v->count; ++i) {
        if (village_household(v, i) != i) continue;
        heads++;
        poor += v->who[i].purse <= 0;
    }
    CHECK(heads >= 2 && poor < heads);
    free(s);
}

/* An errand: asked once a day, taken, done near the village, reported for
 * gold and a better name in the land. */
static void test_village_errand(void)
{
    SimState *s = new_sim(4);
    VillageState *v = visit_nearest(s);
    CHECK(v != NULL);
    if (!v) { free(s); return; }
    s->next_spawn_tick = UINT32_MAX;
    u32 who = VILLAGE_NOBODY;
    Errand offer;
    for (u32 i = 0; i < v->count && who == VILLAGE_NOBODY; ++i)
        if (v->who[i].job != JOB_CHILD && village_errand_offer(s, i, &offer)) who = i;
    CHECK(who != VILLAGE_NOBODY);
    if (who == VILLAGE_NOBODY) { free(s); return; }
    put_at_board(s, v);
    command(s, CMD_VILLAGER, cmd_villager_arg(VILLAGE_OP_BOARD, 0));
    command(s, CMD_ERRAND, cmd_villager_arg(ERRAND_OP_TAKE, who));
    const Errand *e = &s->villages.errand[0];
    ErrandRole role;
    CHECK(e->kind == offer.kind && e->step == ERRAND_AWAY && e->giver == who && e->gold == offer.gold);
    CHECK(village_errand_role(s, who, &role) == 0 && role == ERRAND_ROLE_WAITING && !village_errand_offer(s, who, &offer));
    fx gx, gz;
    village_errand_goal(e, &gx, &gz);
    CHECK(gx != 0 || gz != 0);

    /* made a hunt, so that it is done right here */
    Errand *hunt = &s->villages.errand[0];
    hunt->kind = ERRAND_HUNT;
    hunt->wanted = 2;
    hunt->count = 0;
    for (int k = 0; k < 2; ++k) {
        Entity *m = sim_spawn_mob(s, MOB_GHOUL, TEAM_MONSTER, v3fx_add(sim_player(s)->pos, v3fx(FX_INT(8), 0, 0)));
        u32 first = s->event_count;
        sim_apply_damage(s, m, (Hit){ .amount = 100000, .team = TEAM_PLAYER, .type = DAMAGE_PHYSICAL, .penetration = 100 });
        village_update(s, first);
    }
    CHECK(e->step == ERRAND_BACK && village_errand_role(s, who, &role) == 0 && role == ERRAND_ROLE_REPORT);
    u32 gold = s->player.gold = 0;
    i32 renown = village_renown(&s->villages, v->site.cell_x, v->site.cell_z);
    command(s, CMD_ERRAND, cmd_villager_arg(ERRAND_OP_SETTLE, who));
    CHECK(e->step == ERRAND_DONE && s->villages.errands_done == 1 && s->player.gold > gold);
    CHECK(village_renown(&s->villages, v->site.cell_x, v->site.cell_z) > renown && v->who[who].memory[0].kind == MEMORY_HELPED);
    free(s);
}

/* They doze when the mage is gone, and know them again afterwards; more
 * settlements than there are slots push out the one left the longest ago. */
static void test_village_absence(void)
{
    SimState *s = new_sim(2);
    VillageState *v = visit_nearest(s);
    CHECK(v != NULL);
    if (!v) { free(s); return; }
    const Site home = v->site;
    v->who[3].regard = 55;
    u8 name = v->who[3].name;
    fx x = v->who[3].x;
    put_player(s, v3fx(home.x + home.radius + FX_INT(400), 0, home.z));
    s->tick += 30;
    village_update(s, s->event_count);
    CHECK(!v->awake && !village_board_in_reach(s));
    for (u32 i = 0; i < 600; ++i) { s->tick++; village_update(s, s->event_count); }
    CHECK(v->who[3].x == x);
    s->tick += 20u * 60u * SIM_TICK_RATE;
    u32 before = v->warm_talks + v->quarrels + v->peaces;
    CHECK(visit(s, &home) == v && v->who[3].regard == 55 && v->warm_talks + v->quarrels + v->peaces > before);

    u32 seen = 0;
    for (i32 cz = -8; cz <= 8 && seen < VILLAGE_SLOTS + 2; ++cz)
        for (i32 cx = -8; cx <= 8 && seen < VILLAGE_SLOTS + 2; ++cx) {
            Site site;
            if (!village_in_cell(s->world_seed, cx, cz, &site) || (cx == home.cell_x && cz == home.cell_z)) continue;
            s->tick += 30;
            CHECK(visit(s, &site) != NULL);
            seen++;
        }
    CHECK(seen == VILLAGE_SLOTS + 2);
    s->tick += 30;
    v = visit(s, &home);   /* the same people, but they start afresh */
    CHECK(v != NULL && v->who[3].name == name && v->who[3].regard == 0);
    free(s);
}

static void test_camp_settlers(void)
{
    /* spots: inside the camp, apart from each other, off the roads, the same for the same seed */
    for (u64 seed = 1; seed <= 40; ++seed) {
        SimState *s = new_sim(seed);
        RoadSegment roads[ROAD_MAX_NEAR];
        u32 nr = world_roads_near(s->world_seed, 0, 0, roads, ROAD_MAX_NEAR);
        for (u32 n = 0; n < NPC_COUNT; ++n) {
            const CampSpot *a = &s->camp.spot[n];
            CHECK(v3fx_length_xz(v3fx(a->x, 0, a->z)) <= TUNE_CAMP_RADIUS);
            for (u32 k = 0; k < nr; ++k) CHECK(road_segment_distance(&roads[k], a->x, a->z) > ROAD_HALF_WIDTH);
            for (u32 m = n + 1; m < NPC_COUNT; ++m)
                CHECK(sim_distance_xz(v3fx(a->x, 0, a->z), v3fx(s->camp.spot[m].x, 0, s->camp.spot[m].z)) > FX_INT(3));
        }
        CHECK(s->camp.arrived == 0 && camp_npc_in_reach(s) < 0);
        SimState *t = new_sim(seed);
        CHECK(memcmp(s->camp.spot, t->camp.spot, sizeof s->camp.spot) == 0);
        free(t);
        free(s);
    }

    SimState *s = new_arena(77);
    s->player.gold = 5000;
    /* nobody comes before they are earned */
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->camp.arrived == 0);
    put_at_settler(s, NPC_PEDLAR);
    sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_BUY, 0) });
    CHECK(s->player.gold == 5000);

    /* the pedlar: the first elite brings her, with a full cart */
    s->player.elites_slain = 1;
    sim_step(s, &(SimInput){ 0 });
    CHECK(camp_npc_arrived(s, NPC_PEDLAR) && !camp_npc_arrived(s, NPC_RUNESMITH));
    CHECK(camp_npc_in_reach(s) == NPC_PEDLAR);
    for (u32 i = 0; i < CAMP_STOCK_SIZE; ++i) CHECK(s->camp.stock[i].present);
    Item wanted = s->camp.stock[1];
    u32 price = camp_buy_price(&wanted);
    sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_BUY, 1) });
    CHECK(s->player.gold == 5000 - price && (s->camp.stock_sold & 2u));
    int bag = -1;
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i) if (s->player.bag[i].present) bag = i;
    CHECK(bag >= 0 && memcmp(&s->player.bag[bag], &wanted, sizeof wanted) == 0);
    /* sold is sold; selling it back gives a fifth */
    sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_BUY, 1) });
    CHECK(s->player.gold == 5000 - price);
    sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_SELL, (u32)bag) });
    CHECK(!s->player.bag[bag].present && s->player.gold == 5000 - price + camp_sell_price(&wanted));
    /* she restocks when a Crypt Lord falls */
    u16 restocks = s->camp.restocks;
    s->player.crypt_lords_slain = 1;
    sim_step(s, &(SimInput){ 0 });
    CHECK(s->camp.restocks == restocks + 1 && s->camp.stock_sold == 0);
    /* which also brings the runesmith; out of reach, he does nothing */
    CHECK(camp_npc_arrived(s, NPC_RUNESMITH));
    s->player.rune_pouch[0] = (SpellRune){ SRUNE_CHAIN, RARITY_GREEN, 90, 0 };
    sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_REFINE, 0) });
    CHECK(s->player.rune_pouch[0].rarity == RARITY_GREEN);

    /* refine: green to blue, stronger; violet cannot go further */
    put_at_settler(s, NPC_RUNESMITH);
    u32 gold = s->player.gold, cost = camp_refine_cost(s, 0);
    sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_REFINE, 0) });
    CHECK(s->player.rune_pouch[0].rarity == RARITY_BLUE && s->player.rune_pouch[0].power > 90);
    CHECK(s->player.gold == gold - cost && s->camp.smith_works == 1);
    CHECK(camp_refine_cost(s, 0) > cost - 1);
    s->player.rune_pouch[0].rarity = RARITY_VIOLET;
    CHECK(camp_refine_cost(s, 0) == UINT32_MAX);
    /* reforge: another kind, same rarity and power */
    SpellRune before = s->player.rune_pouch[0];
    sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_REFORGE, 0) });
    CHECK(s->player.rune_pouch[0].kind != before.kind && s->player.rune_pouch[0].kind != SRUNE_NONE);
    CHECK(s->player.rune_pouch[0].rarity == before.rarity && s->player.rune_pouch[0].power == before.power);
    /* a poor mage gets nothing */
    s->player.gold = 3;
    before = s->player.rune_pouch[0];
    sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_REFORGE, 0) });
    CHECK(s->player.rune_pouch[0].kind == before.kind && s->player.gold == 3);

    /* the chronicler: a spell page brings him; a contract is a bounty now, with half again the gold */
    s->player.spell_pages = 1;
    s->player.bounty_kind = BOUNTY_NONE;
    s->next_bounty_tick = UINT32_MAX;
    sim_step(s, &(SimInput){ 0 });
    CHECK(camp_npc_arrived(s, NPC_CHRONICLER));
    put_at_settler(s, NPC_CHRONICLER);
    CHECK(camp_contract_available(s));
    sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_CONTRACT, 0) });
    CHECK(s->player.bounty_kind != BOUNTY_NONE && s->camp.contract_bonus == CAMP_CONTRACT_BONUS);
    CHECK(!camp_contract_available(s));
    /* on a running bounty his seal raises the gold, once, and renews the deadline */
    s->camp.contract_bonus = 0;
    s->player.bounty_reward_gold = 100;
    s->player.bounty_expires_tick = s->tick + 60;
    for (int i = 0; i < 2; ++i)
        sim_step(s, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_CONTRACT, 0) });
    CHECK(s->player.bounty_reward_gold == 150 && s->player.bounty_expires_tick > s->tick + 60);
    free(s);

    /* the same commands on the same seed give the same hash */
    u64 h[2];
    for (int run = 0; run < 2; ++run) {
        SimState *r = new_arena(78);
        r->player.gold = 900;
        r->player.elites_slain = 1;
        sim_step(r, &(SimInput){ 0 });
        put_at_settler(r, NPC_PEDLAR);
        sim_step(r, &(SimInput){ .command = CMD_CAMP_NPC, .command_arg = cmd_npc_arg(NPC_OP_BUY, 2) });
        h[run] = sim_hash(r);
        free(r);
    }
    CHECK(h[0] == h[1]);
}

int main(void)
{
    test_ds3_bosses();
    test_walk_and_sprint_speed();
    test_jump();
    test_rivers();
    test_water_interaction();
    test_dry_spawn_and_water_snake();
    test_water_snake_fells_trees();
    test_water_snake_moods();
    test_fixed_point();
    test_rng();
    test_same_inputs_same_state();
    test_seed_changes_world();
    test_grave_bolt_hits_dummy();
    test_bolt_bounces_off_ground();
    test_bolt_bounces_off_tree();
    test_hex_slam_cone();
    test_dummy_knockdown_and_respawn();
    test_stat_formula();
    test_age();
    test_item_generation();
    test_equip_and_runes();
    test_relic_rolls();
    test_relic_effects();
    test_relic_casts();
    test_loot_filter();
    test_loot_drop_and_pickup();
    test_world_generation();
    test_world_collision();
    test_golden_hash();
    test_golden_world();
    test_replay_round_trip();
    test_wyrm_stage_replay_round_trip();
    test_tampered_replay_is_caught();
    test_bad_files_rejected();
    test_frame_rate_independence();
    test_angle_from_xz();
    test_mob_hurts_and_kills_player();
    test_dash_dodges_windup();
    test_lightning_strike();
    test_raise_skeleton();
    test_corpse_explosion();
    test_spawner();
    test_elite_modifiers();
    test_resistances();
    test_corrupted_lands();
    test_camera_aim();
    test_spellcraft_resolve();
    test_spell_circle_fit();
    test_altars();
    test_echo_is_a_gift();
    test_altar_inscribe();
    test_debug_run();
    test_spell_rune_effects();
    test_spell_rune_casts();
    test_spell_runes_deterministic();
    test_roads_and_sites();
    test_dungeon_generation(SITE_CRYPT);
    test_dungeon_generation(SITE_CAVE);
    test_highlands();
    test_cliffs();
    test_blocks();
    test_blocks_never_trap();
    test_buildings_are_open();
    test_bodies_stay_out_of_walls();
    test_bridges();
    test_cave();
    test_crypt_and_dungeon();
    test_hex_slam_combo_and_finisher();
    test_dash_slash();
    test_bloodrush();
    test_encounter_lifecycle();
    test_biomes();
    test_spell_weave_table();
    test_weave_input_buffer_and_gravefire();
    test_weave_conduit_and_thunderclap();
    test_weave_summon_recipes();
    test_starter_loadout_and_forge();
    test_sigil_campaign_and_final_crypt();
    test_boss_ladder();
    test_boss_scars();
    test_aethran_language();
    test_perks_camp_bounty_and_world_events();
    test_genes_and_sigil_memory();
    test_umbral_rift();
    test_rime_nova();
    test_hollow_maw();
    test_soul_siphon();
    test_ember_mantle();
    test_storm_totem();
    test_new_spells_with_runes();
    test_spell_pages_and_learning();
    test_light_leads_to_crypts();
    test_camp_settlers();
    test_village_plan();
    test_village_life();
    test_village_mage();
    test_village_market();
    test_village_errand();
    test_village_absence();

    if (g_failures) {
        fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("all tests passed\n");
    return 0;
}
