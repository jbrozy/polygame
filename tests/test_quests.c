/* Tests for the quest book, the quests' progress and the puzzles.
 * Run: ctest, or the polygame_quest_tests executable directly. */
#include "../src/sim/sim_internal.h"   /* white-box: hits and spawns directly */
#include "../src/sim/quest_book.h"
#include "../src/sim/village.h"
#include "../src/sim/puzzle.h"
#include "../src/game/quest_file.h"
#include "../src/replay/replay.h"
#include "../src/world/world.h"
#include "../src/world/sites.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); g_failures++; } \
} while (0)

#define SEED 42u

static SimState *new_sim(u64 seed)
{
    SimState *s = malloc(sizeof *s);
    if (!s) abort();
    sim_init(s, seed);
    return s;
}

static void load_book(const char *text)
{
    char error[160];
    if (!quest_book_parse(text, error, sizeof error)) { fprintf(stderr, "book: %s\n", error); CHECK(!"the test's book must parse"); }
}

/* ----------------------------------------------------------------- the book */

static void expect_error(const char *text, const char *start)
{
    char error[160] = "";
    u64 before = quest_book()->hash;
    CHECK(!quest_book_parse(text, error, sizeof error));
    if (strncmp(error, start, strlen(start)) != 0) {
        fprintf(stderr, "got '%s', expected '%s...'\n", error, start);
        CHECK(!"wrong message");
    }
    CHECK(quest_book()->hash == before);   /* a broken file changes nothing */
}

static void test_book_parses(void)
{
    load_book("\xEF\xBB\xBF# a comment, saved by Notepad\r\n"
              "quest first\r\n title Der Anfang\r\n\r\n text Ein Satz.  \n text Noch einer.\n"
              " goal kill grave_guard 3 : Drei Wachen\n reward item blue 2\n reward gold 40\n"
              "quest second\n title Danach\n start after FIRST\n start age 20\n goal visit moor : Ins Moor\n"
              "riddle\n text Wer?\n answer Ich\n wrong Du\n wrong Er\n wrong Sie\n");
    const QuestBook *b = quest_book();
    CHECK(b->quest_count == 2 && b->riddle_count == 1);
    const QuestDef *q = &b->quests[0];
    CHECK(strcmp(q->text, "Ein Satz. Noch einer.") == 0);
    CHECK(q->goal_count == 1 && q->goals[0].verb == QUEST_KILL && q->goals[0].subject == MOB_GRAVE_GUARD && q->goals[0].count == 3);
    CHECK(q->items == 2 && q->item_rarity == RARITY_BLUE && q->gold == 40);
    CHECK(b->quests[1].after_count == 1 && b->quests[1].after[0] == 0 && b->quests[1].min_age == 20);
    CHECK(b->quests[1].goals[0].count == 1);
    CHECK(quest_book_find("second") == 1 && quest_book_find("third") == -1);

    /* words are free to change, rules are not */
    u64 hash = b->hash;
    load_book("quest first\n title Anders\n goal kill graveguard 3 : Neu\n reward item blue 2\n reward gold 40\n"
              "quest second\n title X\n start age 20\n start after first\n goal visit moor 1 : Y\n");
    CHECK(quest_book()->hash == hash);
    load_book("quest first\n title Anders\n goal kill graveguard 4 : Neu\n");
    CHECK(quest_book()->hash != hash);
    quest_book_clear();
    CHECK(quest_book()->quest_count == 0 && quest_book()->riddle_count == 1);
}

static void test_book_names_the_line(void)
{
    expect_error("quest a\n title A\n goal kil wolf 3 : x\n", "line 3: 'kil' is not a kind of goal");
    expect_error("quest a\n title A\n goal kill wulf 3 : x\n", "line 3: 'wulf' is not a monster");
    expect_error("quest a\n title A\n goal kill wolf drei : x\n", "line 3: 'drei' should be a number");
    expect_error("quest a\n title A\n goal kill wolf 3\n", "line 3: a goal needs");
    expect_error("quest a\n title A\n\n\n goul kill wolf : x\n", "line 5: 'goul' does not belong in a quest");
    expect_error("quest a\n goal kill wolf : x\n", "line 2: the quest 'a' above has no title");
    expect_error("quest a\n title A\n", "line 2: the quest 'a' above has no goal");
    expect_error("title A\n", "line 1: 'title' stands outside");
    expect_error("quest a\n title A\n start after b\n goal kill wolf : x\n", "line 3: there is no quest 'b'");
    expect_error("quest a\n title A\n start after b\n goal kill wolf : x\n"
                 "quest b\n title B\n start after a\n goal kill wolf : x\n", "line 3: 'a' can never start");
    expect_error("quest a\n title A\n goal kill wolf : x\nquest A\n", "line 4: there is already a quest");
    expect_error("riddle\n text A\n answer B\n wrong C\n", "line 4: the riddle above needs");
}

static void test_shipped_book(void)
{
    char error[160];
    if (!quest_file_load(PG_QUEST_FILE, error, sizeof error)) fprintf(stderr, "quests.txt: %s\n", error);
    CHECK(error[0] == 0);
    CHECK(quest_book()->quest_count >= 10 && quest_book()->riddle_count >= 12);
    CHECK(!quest_file_load("no such file", error, sizeof error) && error[0]);
    quest_book_clear();
}

/* -------------------------------------------------------------- the layouts */

static void test_puzzle_layouts(void)
{
    for (u32 n = 0; n < 400; ++n) {
        PuzzleSite s = { PUZZLE_BRAZIERS, PUZZLE_PLACE_ARENA, 0, 0, FX_INT(10), FX_INT(-5), 1000u + n };
        PuzzleLayout l;

        /* bowls: never solved or one blow away, and some set of blows lights them all */
        puzzle_layout(&s, &l);
        CHECK(l.count == 5 || l.count == 7);
        u32 full = (1u << l.count) - 1u, lit = 0, fewest = 99;
        for (u32 i = 0; i < l.count; ++i) lit |= (u32)l.piece[i].start << i;
        for (u32 blows = 0; blows <= full; ++blows) {
            u32 state = lit, count = 0;
            for (u32 i = 0; i < l.count; ++i) {
                if (!((blows >> i) & 1u)) continue;
                state ^= 1u << i | 1u << ((i + 1) % l.count) | 1u << ((i + l.count - 1) % l.count);
                count++;
            }
            if (state == full && count < fewest) fewest = count;
        }
        CHECK(fewest >= 2 && fewest < 99);

        /* mirrors: dark at first, and the noted turns lead the beam home */
        s.kind = PUZZLE_MIRRORS;
        puzzle_layout(&s, &l);
        u8 start[PUZZLE_MAX_PIECES], goal[PUZZLE_MAX_PIECES];
        u32 lamps = 0, crystals = 0;
        for (u32 i = 0; i < l.count; ++i) {
            start[i] = l.piece[i].start;
            goal[i]  = l.piece[i].goal;
            lamps    += l.piece[i].kind == PIECE_LAMP;
            crystals += l.piece[i].kind == PIECE_CRYSTAL;
            for (u32 k = 0; k < i; ++k) CHECK(l.piece[i].gx != l.piece[k].gx || l.piece[i].gz != l.piece[k].gz);
        }
        PuzzleBeam beam;
        CHECK(l.piece[0].kind == PIECE_LAMP && lamps == 1 && crystals == 1);
        CHECK(!puzzle_beam(&l, start, &beam));
        CHECK(puzzle_beam(&l, goal, &beam));

        /* seals: two spells are enough */
        s.kind = PUZZLE_SEALS;
        puzzle_layout(&s, &l);
        CHECK(l.count == 3);
        CHECK(l.piece[2].element == l.piece[0].element || l.piece[2].element == l.piece[1].element);

        /* riddles: every answer once, and a wrong one asks something else */
        s.kind = PUZZLE_RIDDLE;
        u8 a[PUZZLE_ANSWERS];
        u32 seen = 0, first = puzzle_riddle(&s, 0, 16, a);
        for (int i = 0; i < PUZZLE_ANSWERS; ++i) seen |= 1u << a[i];
        CHECK(seen == 15u && first < 16 && puzzle_riddle(&s, 1, 16, a) != first);
    }
}

/* Counts what a wide sweep of the world holds, and finds one of each kind. */
static bool find_puzzle_of(u64 world_seed, PuzzleKind kind, PuzzleSite *out)
{
    for (i32 r = 0; r < 40; ++r)
        for (i32 z = -r; z <= r; ++z)
            for (i32 x = -r; x <= r; ++x) {
                if (PG_MAX(abs(x), abs(z)) != r) continue;
                *out = kind == PUZZLE_RIDDLE ? puzzle_at_site(world_seed, x, z) : puzzle_in_arena(world_seed, x, z);
                if (out->kind == kind) return true;
            }
    return false;
}

static void test_puzzle_places(void)
{
    u32 arenas = 0, riddles = 0;
    for (u64 seed = 1; seed <= 3; ++seed) {
        u64 w = rng_derive_seed(seed, "world");
        for (i32 z = -8; z < 8; ++z)
            for (i32 x = -8; x < 8; ++x) {
                PuzzleSite p = puzzle_in_arena(w, x, z);
                if (p.kind != PUZZLE_NONE) {
                    arenas++;
                    PuzzleSite again;
                    CHECK(puzzle_nearest(w, p.x, p.z, FX_INT(30), &again) && again.cell_x == x && again.cell_z == z);
                    PuzzleLayout l;
                    puzzle_layout(&p, &l);
                    for (u32 i = 0; i < l.count; ++i)
                        CHECK(!world_circle_blocked(w, v3fx(l.piece[i].x, 0, l.piece[i].z), FX_RATIO(4, 10)));
                }
            }
        for (i32 z = -4; z < 4; ++z)
            for (i32 x = -4; x < 4; ++x) riddles += puzzle_at_site(w, x, z).kind == PUZZLE_RIDDLE;
    }
    printf("puzzles in 3 worlds of 1 km2: %u in clearings, %u riddles\n", arenas, riddles);
    CHECK(arenas >= 15 && riddles >= 5);
}

/* ------------------------------------------------------------- the rules */

static void set_mage(SimState *s, fx x, fx z)
{
    Entity *e = &s->entities[s->player.entity_index];
    e->pos = v3fx(x, sim_ground_at(s, x, z), z);
}

static void rest(SimState *s, u32 ticks)
{
    SimInput none = { 0 };
    while (ticks--) {
        /* no pack may disturb the stones, unless a test wants it */
        for (u32 i = 0; i < s->entity_count; ++i)
            if (s->entities[i].kind == ENTITY_MOB) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
        sim_step(s, &none);
    }
}

static void strike(SimState *s, u32 piece, DamageType type)
{
    for (u32 i = 0; i < s->entity_count; ++i) {
        Entity *e = &s->entities[i];
        if (e->kind != ENTITY_PUZZLE || e->owner_id != piece) continue;
        sim_apply_damage(s, e, (Hit){ 10, 0, TEAM_PLAYER, (u8)type, 0, 0, 0 });
        return;
    }
    CHECK(!"no such stone");
}

/* A fresh run, standing a little beside a puzzle of this kind. */
static SimState *at_puzzle(PuzzleKind kind, PuzzleLayout *l)
{
    SimState *s = new_sim(SEED);
    PuzzleSite p;
    CHECK(find_puzzle_of(s->world_seed, kind, &p));
    set_mage(s, p.x + FX_RATIO(12, 10), p.z + FX_RATIO(13, 10));
    rest(s, 21);
    CHECK(s->puzzle.site.kind == kind && !s->puzzle.solved);
    puzzle_layout(&s->puzzle.site, l);
    CHECK(s->puzzle.count == l->count);
    return s;
}

static u32 count_loot(const SimState *s)
{
    u32 n = 0;
    for (u32 i = 0; i < s->entity_count; ++i) n += s->entities[i].kind == ENTITY_LOOT;
    return n;
}

static void check_solved(SimState *s)
{
    CHECK(s->puzzle.solved && s->puzzle.solved_count == 1);
    u32 drops = 0;   /* the mage may already have picked them up */
    for (u32 i = 0; i < PG_MIN(s->event_count, SIM_MAX_EVENTS); ++i) drops += s->events[i].type == SIM_EVENT_LOOT_DROP;
    CHECK(drops >= 2);           /* an item and a rune */
    CHECK(sim_puzzle_solved(s, &s->puzzle.site));
    PuzzleSite p = s->puzzle.site;
    /* gone, forgotten, and still solved on return */
    set_mage(s, p.x + FX_INT(400), p.z);
    rest(s, 25);
    CHECK(s->puzzle.site.kind == PUZZLE_NONE || s->puzzle.site.cell_x != p.cell_x || s->puzzle.site.place != p.place);
    set_mage(s, p.x + FX_INT(8), p.z);
    rest(s, 45);
    CHECK(s->puzzle.site.kind == p.kind && s->puzzle.solved && s->puzzle.solved_count == 1);
    free(s);
}

static void test_braziers(void)
{
    PuzzleLayout l;
    SimState *s = at_puzzle(PUZZLE_BRAZIERS, &l);
    strike(s, 0, DAMAGE_PHYSICAL);
    CHECK(s->puzzle.piece[0] == (l.piece[0].start ^ 1) && s->puzzle.piece[1] == (l.piece[1].start ^ 1));
    strike(s, 0, DAMAGE_PHYSICAL);   /* the same cast: counts once */
    CHECK(s->puzzle.piece[0] == (l.piece[0].start ^ 1));
    rest(s, 21);
    strike(s, 0, DAMAGE_PHYSICAL);
    CHECK(s->puzzle.piece[0] == l.piece[0].start);
    /* aftermath and foes do not count */
    rest(s, 21);
    for (u32 i = 0; i < s->entity_count; ++i) {
        if (s->entities[i].kind != ENTITY_PUZZLE) continue;
        sim_apply_damage(s, &s->entities[i], (Hit){ 10, 0, TEAM_PLAYER, DAMAGE_FIRE, 0, 0, HIT_SECONDARY });
        sim_apply_damage(s, &s->entities[i], (Hit){ 10, 0, TEAM_MONSTER, DAMAGE_FIRE, 0, 0, 0 });
    }
    for (u32 i = 0; i < l.count; ++i) CHECK(s->puzzle.piece[i] == l.piece[i].start);

    u32 full = (1u << l.count) - 1u;
    for (u32 blows = 0; blows <= full; ++blows) {
        u32 state = 0;
        for (u32 i = 0; i < l.count; ++i) state |= (u32)l.piece[i].start << i;
        for (u32 i = 0; i < l.count; ++i)
            if ((blows >> i) & 1u) state ^= 1u << i | 1u << ((i + 1) % l.count) | 1u << ((i + l.count - 1) % l.count);
        if (state != full) continue;
        for (u32 i = 0; i < l.count; ++i) if ((blows >> i) & 1u) strike(s, i, DAMAGE_PHYSICAL);
        break;
    }
    check_solved(s);
}

static void test_mirrors(void)
{
    PuzzleLayout l;
    SimState *s = at_puzzle(PUZZLE_MIRRORS, &l);
    for (u32 i = 0; i < l.count && !s->puzzle.solved; ++i)
        for (int k = 0; k < 4 && l.piece[i].kind == PIECE_MIRROR && s->puzzle.piece[i] != l.piece[i].goal && !s->puzzle.solved; ++k) {
            strike(s, i, DAMAGE_NECROTIC);
            rest(s, 21);
        }
    check_solved(s);
}

static void test_seals(void)
{
    PuzzleLayout l;
    SimState *s = at_puzzle(PUZZLE_SEALS, &l);
    strike(s, 0, (DamageType)((l.piece[0].element + 1) % DAMAGE_TYPE_COUNT));
    CHECK(!s->puzzle.piece[0]);
    rest(s, 21);
    strike(s, 0, (DamageType)l.piece[0].element);
    CHECK(s->puzzle.piece[0] == 1);
    rest(s, 901);
    CHECK(!s->puzzle.piece[0]);   /* burnt out */
    for (u32 i = 0; i < 3; ++i) { strike(s, i, (DamageType)l.piece[i].element); rest(s, 60); }
    check_solved(s);
}

static void wait_for_song(SimState *s)
{
    for (int i = 0; i < 600 && s->puzzle.phase != PUZZLE_PHASE_SONG; ++i) rest(s, 1);
    for (int i = 0; i < 600 && s->puzzle.phase == PUZZLE_PHASE_SONG; ++i) rest(s, 1);
    CHECK(s->puzzle.phase == PUZZLE_PHASE_OPEN);
}

static void test_chant(void)
{
    PuzzleLayout l;
    SimState *s = at_puzzle(PUZZLE_CHANT, &l);
    u8 notes[PUZZLE_CHANT_MAX], other[PUZZLE_CHANT_MAX];
    wait_for_song(s);
    puzzle_chant_notes(&s->puzzle.site, s->puzzle.attempt, notes);
    strike(s, (notes[0] + 1u) & 3u, DAMAGE_PHYSICAL);
    CHECK(s->puzzle.phase == PUZZLE_PHASE_LOCKED && s->puzzle.attempt == 1);
    u32 foes = 0;
    for (u32 i = 0; i < s->entity_count; ++i) foes += s->entities[i].kind == ENTITY_MOB && s->entities[i].mob_kind == MOB_GHOUL;
    CHECK(foes == 2);
    puzzle_chant_notes(&s->puzzle.site, s->puzzle.attempt, other);
    for (u32 round = 0; round < PUZZLE_CHANT_ROUNDS; ++round) {
        wait_for_song(s);
        for (u32 k = 0; k < PUZZLE_CHANT_FIRST + round; ++k) { strike(s, other[k], DAMAGE_PHYSICAL); rest(s, 21); }
        CHECK(s->puzzle.round == round + 1);
    }
    check_solved(s);
}

static void test_riddle_and_hand(void)
{
    PuzzleLayout l;
    SimState *s = at_puzzle(PUZZLE_RIDDLE, &l);
    u8 answers[PUZZLE_ANSWERS];
    puzzle_riddle(&s->puzzle.site, 0, quest_book()->riddle_count, answers);
    for (u32 i = 0; i < PUZZLE_ANSWERS; ++i) if (answers[i] == 1) { strike(s, i, DAMAGE_PHYSICAL); break; }
    CHECK(s->puzzle.phase == PUZZLE_PHASE_LOCKED && !s->puzzle.solved);
    rest(s, 245);
    CHECK(s->puzzle.phase == PUZZLE_PHASE_OPEN);
    /* this time by hand: walk up to the right stone and press the button */
    puzzle_riddle(&s->puzzle.site, 1, quest_book()->riddle_count, answers);
    u32 right = 0;
    while (answers[right] != 0) right++;
    const PuzzlePiece *stone = &l.piece[right];
    set_mage(s, stone->x + fx_mul(fx_sin(stone->yaw), FX_RATIO(15, 10)), stone->z + fx_mul(fx_cos(stone->yaw), FX_RATIO(15, 10)));
    CHECK(sim_puzzle_in_reach(s) == (int)right);
    SimInput press = { .buttons = BUTTON_INTERACT };
    sim_step(s, &press);
    check_solved(s);
}

static void test_fight_silences_stones(void)
{
    PuzzleLayout l;
    SimState *s = at_puzzle(PUZZLE_BRAZIERS, &l);
    Entity *m = sim_spawn_mob(s, MOB_TROLL, TEAM_MONSTER, v3fx_add(sim_player(s)->pos, v3fx(FX_INT(6), 0, 0)));
    m->target_id = sim_player(s)->id;
    m->ai_state = AI_CHASE;
    SimInput none = { 0 };
    sim_step(s, &none);
    CHECK(s->puzzle.asleep);
    strike(s, 0, DAMAGE_PHYSICAL);
    CHECK(s->puzzle.piece[0] == l.piece[0].start);
    free(s);
}

/* ------------------------------------------------------------------ quests */

static void slay(SimState *s, MobKind kind)
{
    Vec3fx at = v3fx_add(sim_player(s)->pos, v3fx(FX_INT(7), 0, 0));
    Entity *m = sim_spawn_mob(s, kind, TEAM_MONSTER, at);
    CHECK(m != NULL);
    m->health = 1;
    m->burn_ticks = 60;      /* dies within its own update, like most foes */
    m->burn_pulse = 1000;
    SimInput none = { 0 };
    for (int i = 0; i < 70; ++i) {
        s->entities[0].health = s->entities[0].max_health;
        sim_step(s, &none);
    }
}

static void test_quest_progress(void)
{
    load_book("quest one\n title 1\n goal kill wolf 2 : a\n goal visit camp 1 : b\n reward gold 25\n reward item blue 1\n reward rune 2\n"
              "quest two\n title 2\n start after one\n goal kill any 1 : c\n"
              "quest three\n title 3\n start age 17\n goal kill any 1 : d\n"
              "quest four\n title 4\n start npc\n goal kill any 1 : e\n");
    SimState *s = new_sim(SEED);
    s->next_spawn_tick = UINT32_MAX;
    rest(s, 1);
    QuestProgress *q = s->quests.quest;
    CHECK(q[0].status == QUEST_ACTIVE && q[1].status == QUEST_WAITING && q[2].status == QUEST_WAITING && q[3].status == QUEST_WAITING);
    slay(s, MOB_GHOUL);
    CHECK(q[0].count == 0);
    slay(s, MOB_WOLF);
    CHECK(q[0].count == 1 && q[0].step == 0);
    CHECK(sim_quest_start(s, 3) && !sim_quest_start(s, 3) && !sim_quest_start(s, 9));
    u32 loot = count_loot(s);
    slay(s, MOB_WOLF);
    CHECK(q[3].status == QUEST_DONE);
    CHECK(q[0].status == QUEST_DONE && count_loot(s) >= loot);   /* the camp is where it stands: done at once */
    rest(s, 31);
    CHECK(q[1].status == QUEST_ACTIVE && q[2].status == QUEST_WAITING);
    free(s);
    quest_book_clear();
}

/* A settler has one quest on offer at a time, and it waits to be taken. */
static void test_quest_on_offer(void)
{
    load_book("quest one\n title 1\n start npc\n start age 17\n goal kill any 1 : a\n"
              "quest two\n title 2\n start npc\n goal kill any 1 : b\n"
              "quest three\n title 3\n start npc\n start after two\n goal kill any 1 : c\n");
    SimState *s = new_sim(SEED);
    s->next_spawn_tick = UINT32_MAX;
    rest(s, 40);
    CHECK(sim_quest_offered(s) == 1);
    CHECK(!camp_npc_command(s, cmd_npc_arg(NPC_OP_QUEST, 0)));   /* nobody is there to ask */
    s->camp.arrived = 1u << NPC_CHRONICLER;
    Entity *mage = &s->entities[s->player.entity_index];
    mage->pos.x = s->camp.spot[NPC_CHRONICLER].x + FX_ONE;
    mage->pos.z = s->camp.spot[NPC_CHRONICLER].z;
    CHECK(camp_npc_in_reach(s) == NPC_CHRONICLER);
    CHECK(camp_npc_command(s, cmd_npc_arg(NPC_OP_QUEST, 0)));
    CHECK(s->quests.quest[1].status == QUEST_ACTIVE && sim_quest_offered(s) == -1);
    slay(s, MOB_GHOUL);
    CHECK(s->quests.quest[1].status == QUEST_DONE && sim_quest_offered(s) == 2);
    free(s);
    quest_book_clear();
}

/* A story told by villagers: offered by a trade, never by itself; a talk
 * goal moves on when the mage speaks with the right one, and says its line. */
static void test_villager_story(void)
{
    expect_error("quest a\n title A\n goal kill any 1 : x\n say Hallo\n", "line 4: 'say' belongs");
    expect_error("quest a\n title A\n start villager dragon\n goal kill any 1 : x\n", "line 3: 'dragon' is not a kind of villager");
    load_book("quest tale\n title T\n start villager priest\n goal talk smith : a\n say Ketten.\n say Fuer etwas ohne Hals.\n goal kill any 1 : b\n"
              "quest old\n title O\n start villager eldest\n goal talk eldest : c\n");
    const QuestBook *b = quest_book();
    CHECK(b->quests[0].by_villager == JOB_PRIEST && b->quests[0].goals[0].verb == QUEST_TALK && b->quests[0].goals[0].subject == JOB_SMITH);
    CHECK(strcmp(b->quests[0].goals[0].say, "Ketten. Fuer etwas ohne Hals.") == 0 && b->quests[1].by_villager == VILLAGE_ELDEST);
    SimState *s = new_sim(SEED);
    s->next_spawn_tick = UINT32_MAX;
    rest(s, 40);
    CHECK(s->quests.quest[0].status == QUEST_WAITING && s->quests.quest[1].status == QUEST_WAITING);   /* nobody told it yet */
    CHECK(sim_quest_offered_by(s, JOB_PRIEST, false) == 0 && sim_quest_offered_by(s, JOB_SMITH, false) < 0);
    CHECK(sim_quest_offered_by(s, JOB_FARMER, true) == 1 && sim_quest_offered_by(s, JOB_FARMER, false) < 0);
    CHECK(sim_quest_start(s, 0));
    u32 first = s->event_count;
    sim_push_event_flags(s, SIM_EVENT_VILLAGE_SPEAK, sim_player(s)->pos, JOB_PRIEST, 0);
    sim_update_quests(s, first);
    CHECK(s->quests.quest[0].step == 0);
    first = s->event_count;
    sim_push_event_flags(s, SIM_EVENT_VILLAGE_SPEAK, sim_player(s)->pos, JOB_SMITH, 0);
    sim_update_quests(s, first);
    CHECK(s->quests.quest[0].step == 1 && s->quests.said == (0u << 8 | 0u) && s->quests.said_tick == s->tick);
    free(s);
    quest_book_clear();
}

static void test_solving_moves_quests(void)
{
    load_book("quest near\n title N\n start near seals\n goal solve seals 1 : a\n"
              "quest far\n title F\n start near chant\n goal solve any 1 : b\n");
    PuzzleLayout l;
    SimState *s = at_puzzle(PUZZLE_SEALS, &l);
    rest(s, 31);
    CHECK(s->quests.quest[0].status == QUEST_ACTIVE && s->quests.quest[1].status == QUEST_WAITING);
    /* solved by a spell in flight, so inside the tick */
    for (u32 i = 0; i < 2; ++i) strike(s, i, (DamageType)l.piece[i].element);
    const PuzzlePiece *last = &l.piece[2];
    Vec3fx at = v3fx(last->x, sim_ground_at(s, last->x, last->z) + FX_ONE, last->z);
    sim_spawn_projectile(s, at, v3fx(0, 0, 0), FX_RATIO(2, 10), 10, (Hit){ 5, 0, TEAM_PLAYER, last->element, 0, 0, 0 }, 0, SPELL_GRAVE_BOLT);
    rest(s, 1);
    CHECK(s->puzzle.solved && s->quests.quest[0].status == QUEST_DONE);
    free(s);
    quest_book_clear();
}

/* A run through a puzzle's clearing with the shipped quests: two sims agree
 * tick for tick, the replay verifies, and other quests are refused. */
static void test_replay_knows_its_quests(void)
{
    char error[160];
    CHECK(quest_file_load(PG_QUEST_FILE, error, sizeof error));
    const char *path = "quest_replay_test.pgr";
    SimState *a = new_sim(7), *b = new_sim(7);
    Replay r = { 0 }, loaded = { 0 };
    replay_begin(&r, 7);
    Rng rng;
    rng_seed(&rng, 5, 5);
    for (u32 i = 0; i < 3600; ++i) {
        SimInput in = { .move_z = 127, .yaw_delta = (i16)rng_range(&rng, -300, 300),
                        .buttons = (u16)((i % 40 == 0 ? BUTTON_PRIMARY : 0) | (i % 90 == 0 ? BUTTON_INTERACT : 0) | BUTTON_SPRINT) };
        sim_step(a, &in);
        sim_step(b, &in);
        replay_record(&r, &in, a);
        if (sim_hash(a) != sim_hash(b)) { CHECK(!"diverged"); break; }
    }
    CHECK(a->quests.quest[0].status != QUEST_WAITING);
    CHECK(replay_save(&r, path) == REPLAY_OK);
    CHECK(replay_load(&loaded, path) == REPLAY_OK);
    CHECK(replay_verify(&loaded).ok);
    quest_book_clear();
    CHECK(replay_load(&loaded, path) == REPLAY_ERR_QUESTS);
    remove(path);
    replay_free(&r);
    replay_free(&loaded);
    free(a);
    free(b);
}

int main(void)
{
    test_book_parses();
    test_book_names_the_line();
    test_shipped_book();
    test_puzzle_layouts();
    test_puzzle_places();
    test_braziers();
    test_mirrors();
    test_seals();
    test_chant();
    test_riddle_and_hand();
    test_fight_silences_stones();
    test_quest_progress();
    test_quest_on_offer();
    test_villager_story();
    test_solving_moves_quests();
    test_replay_knows_its_quests();

    if (g_failures) {
        fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("all quest and puzzle tests passed\n");
    return 0;
}
