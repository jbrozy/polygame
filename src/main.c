/* main.c - entry point. Parses the command line, then runs either the
 * windowed game or a headless replay verification. */
#include "game/game.h"
#include "game/quest_file.h"
#include "game/coop.h"
#include "sim/party.h"
#include "platform/platform_input.h"
#include "render/render.h"
#include "render/intro.h"
#include "platform/settings.h"
#include "platform/save_path.h"
#include "audio/audio.h"
#include "ui/menu.h"
#include "ui/altar_ui.h"
#include "ui/spell_offer.h"
#include "ui/popup.h"
#include "ui/grimoire.h"
#include "render/stream_bench.h"
#include "render/view_bench.h"
#include "render/frame_clock.h"
#include "sim/aethran.h"
#include "sim/ladder.h"
#include "world/plots.h"
#include "sim/sim_internal.h"   /* --demo-shots only: a pack to fight */

#include <raylib.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "platform/web.h"
#endif

typedef struct Options {
    u64         seed;
    bool        seed_given;
    const char *play_path;    /* --play FILE   : watch a replay       */
    const char *verify_path;  /* --verify FILE : headless check, exit */
    const char *quest_path;   /* --check-quests FILE : read a quest file, report, exit */
    bool        bench;        /* --bench : time chunk streaming, print, exit */
    bool        bench_view;   /* --bench-view : what a frame costs in five places, print, exit */
    int         threads;      /* --threads N : chunk building threads for --bench (0 = one per core) */
    const char *shot_path;    /* --screenshot FILE : save a frame after 2 s, exit (bug reports, checks) */
    const char *demo_dir;     /* --demo-shots DIR : a scripted fight, frame bursts saved as PNGs, exit */
    const char *boss_dir;     /* --boss-shots DIR N : every boss move once (N: BossMove N and its boss's later ones), frames saved, exit */
    int         boss_move;
    const char *dread_dir;    /* --dread-shots DIR N : what the forest does to who stays in it (sim/dread.h), act N of 3 or 0 for all, frames saved, exit */
    int         dread_first;
    const char *spell_dir;    /* --spell-shots DIR : each newer spell cast at a pack, frames saved, exit */
    bool        debug_all;    /* --debug-all : runs start with every spell, ring, rune and socket open */
    bool        low_poly;     /* --low-poly: this look whatever the settings say */
    bool        shot_at;      /* --shot-at X Z YAW : dev, with --screenshot: stand there and look that way */
    float       shot_x, shot_z, shot_yaw;
    const char *join_address; /* --join ADDRESS CODE : straight into a lobby or back into its run */
    const char *join_code;
    const char *host_address; /* --host ADDRESS N : open a lobby, start once N players are ready */
    int         host_players;
    const char *player_name;  /* --name NAME */
    bool        bench_game;   /* --bench-game : time whole frames of a run, then quit */
    bool        bot;          /* --bot : a crude bot plays, to try co-op alone */
    const char *day_dir;      /* --day-shots DIR : with --shot-at, one place at ten hours of the day, exit */
    int         shot_after;   /* --shot-after N : --screenshot after N frames in a run */
} Options;

#define FILM_GRAIN_STRENGTH 0.07f   /* subtle: felt more than seen */

static void print_usage(void)
{
    printf("usage: polygame [--seed N] [--play FILE] [--verify FILE]\n"
           "  (no options)   open the main menu\n"
           "  --seed N       skip the menu and start a run with this seed (same seed, same world)\n"
           "  --play FILE    watch a recorded replay\n"
           "  --verify FILE  re-simulate a replay without a window and print the result\n"
           "  --check-quests FILE  read a quest file and say what is wrong with it\n"
           "  --join ADDRESS CODE  join this lobby on a server at once (- : the first open one)\n"
           "  --host ADDRESS N     open a lobby there and start once N players are ready\n"
           "  --name NAME    with --join and --host: the player's name (default: the last one used)\n"
           "  --bot          dev: a bot plays\n"
           "  --low-poly     draw the land and the forest in facets, not blocks (also in the options)\n"
           "  --shot-after N dev, with --screenshot: count N frames of a run instead of two seconds\n"
           "  --screenshot FILE  save a screenshot after two seconds and quit\n"
           "  --shot-at X Z YAW  dev, with --screenshot: put the mage at (X, Z) facing YAW degrees\n"
           "  --day-shots DIR    dev, with --shot-at: that place at ten hours of the day\n"
           "  --demo-shots DIR   dev: a bot fights a pack, frame bursts of the hits go to DIR\n"
           "  --spell-shots DIR  dev: a bot casts each of the six newer spells at a pack, frames go to DIR\n"
           "  --dread-shots DIR N dev: films the forest's malice, frames go to DIR\n"
           "  --boss-shots DIR N dev: films the moves of the boss that owns move N (0: all bosses), frames go to DIR\n"
           "  --debug-all    debug runs: all spells, rings, runes and sockets open, nothing consumed,\n"
           "                 never saved as a replay (Shift+F12 toggles it in game)\n"
           "  --bench        fly through the world and print chunk streaming timings\n"
           "  --bench-view   print what a frame of the world costs (triangles, draw calls, CPU, GPU)\n"
           "  --bench-game   let a bot play at 1920x1080 and print where the time of a frame goes\n"
           "  --threads N    with --bench: chunk building threads (default: one per core)\n");
}

static bool parse_options(int argc, char **argv, Options *o)
{
    memset(o, 0, sizeof *o);
    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        bool has_value = i + 1 < argc;
        if (strcmp(a, "--seed") == 0 && has_value) {
            o->seed = strtoull(argv[++i], NULL, 10);
            o->seed_given = true;
        } else if (strcmp(a, "--play") == 0 && has_value) {
            o->play_path = argv[++i];
        } else if (strcmp(a, "--screenshot") == 0 && has_value) {
            o->shot_path = argv[++i];
        } else if (strcmp(a, "--spell-shots") == 0 && has_value) {
            o->spell_dir = argv[++i];
        } else if (strcmp(a, "--dread-shots") == 0 && i + 2 < argc) {
            o->dread_dir = argv[++i];
            o->dread_first = atoi(argv[++i]);
        } else if (strcmp(a, "--boss-shots") == 0 && i + 2 < argc) {
            o->boss_dir = argv[++i];
            o->boss_move = atoi(argv[++i]);
        } else if (strcmp(a, "--day-shots") == 0 && has_value) {
            o->day_dir = argv[++i];
        } else if (strcmp(a, "--demo-shots") == 0 && has_value) {
            o->demo_dir = argv[++i];
        } else if (strcmp(a, "--shot-at") == 0 && i + 3 < argc) {
            o->shot_at = true;
            o->shot_x = (float)atof(argv[++i]);
            o->shot_z = (float)atof(argv[++i]);
            o->shot_yaw = (float)atof(argv[++i]);
        } else if (strcmp(a, "--join") == 0 && i + 2 < argc) {
            o->join_address = argv[++i];
            o->join_code = argv[++i];
        } else if (strcmp(a, "--host") == 0 && i + 2 < argc) {
            o->host_address = argv[++i];
            o->host_players = atoi(argv[++i]);
            if (o->host_players < 1 || o->host_players > SIM_MAX_PLAYERS) return false;
        } else if (strcmp(a, "--name") == 0 && has_value) {
            o->player_name = argv[++i];
        } else if (strcmp(a, "--low-poly") == 0) {
            o->low_poly = true;
        } else if (strcmp(a, "--bot") == 0) {
            o->bot = true;
        } else if (strcmp(a, "--shot-after") == 0 && has_value) {
            o->shot_after = atoi(argv[++i]);
        } else if (strcmp(a, "--debug-all") == 0) {
            o->debug_all = true;
        } else if (strcmp(a, "--bench-view") == 0) {
            o->bench_view = true;
        } else if (strcmp(a, "--bench-game") == 0) {
            o->bench_game = o->bot = true;
        } else if (strcmp(a, "--bench") == 0) {
            o->bench = true;
        } else if (strcmp(a, "--threads") == 0 && has_value) {
            o->threads = atoi(argv[++i]);
        } else if (strcmp(a, "--verify") == 0 && has_value) {
            o->verify_path = argv[++i];
        } else if (strcmp(a, "--check-quests") == 0 && has_value) {
            o->quest_path = argv[++i];
        } else {
            return false;
        }
    }
    return true;
}

/* A fresh seed for a new run. Taken from the clock here, outside the sim, and
 * stored in the replay, so the run itself stays fully reproducible. */
static u64 fresh_seed(void)
{
    return (u64)time(NULL) ^ ((u64)clock() << 32);
}

typedef struct Campaign { u64 seed; u8 stage; bool active; } Campaign;

static Campaign campaign_load(const char *path)
{
    Campaign c = { 0 }; FILE *f = fopen(path, "r");
    if (!f) return c;
    unsigned long long seed = 0; unsigned stage = 0;
    if (fscanf(f, "seed = %llu\nstage = %u", &seed, &stage) == 2 && stage < CAMPAIGN_STAGE_COUNT)
        c = (Campaign){ (u64)seed, (u8)stage, true };
    fclose(f); return c;
}

static void campaign_save(const Campaign *c, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "seed = %llu\nstage = %u\n", (unsigned long long)c->seed, c->stage);
    fclose(f);
}

/* --demo-shots: a crude bot for looking at combat feel without a player.
 * It turns to the nearest foe (or training dummy), walks in, slams up close
 * and throws bolts from range. Input only, so the sim is the real one. */
static FrameInput demo_bot_input(const SimState *s, u32 frame)
{
    FrameInput in = { 0 };
    const Entity *p = sim_player(s);
    const Entity *best = NULL;
    float best_d = 1e9f;
    for (int pass = 0; pass < 2 && !best; ++pass) {
        for (u32 i = 0; i < s->entity_count; ++i) {
            const Entity *e = &s->entities[i];
            bool want = pass == 0 ? (e->kind == ENTITY_MOB && e->team == TEAM_MONSTER && e->health > 0)
                                  : (e->kind == ENTITY_TRAINING_DUMMY && !(e->flags & ENTITY_FLAG_DOWNED));
            if (!want) continue;
            float dx = fx_to_float(e->pos.x - p->pos.x), dz = fx_to_float(e->pos.z - p->pos.z);
            float d = sqrtf(dx * dx + dz * dz);
            if (pass == 0 && d > 30.0f) continue;
            if (d < best_d) { best_d = d; best = e; }
        }
    }
    if (!best) { in.move_z = SIM_INPUT_AXIS_MAX; in.yaw_delta = 120; return in; }
    float dx = fx_to_float(best->pos.x - p->pos.x), dz = fx_to_float(best->pos.z - p->pos.z);
    float want = atan2f(dx, dz);                       /* forward is (sin, cos) */
    float have = angle_to_radians(s->camera_yaw);
    float diff = remainderf(want - have, 2.0f * PI);
    float turn = diff * (65536.0f / (2.0f * PI)) * 0.35f;
    in.yaw_delta = (i32)(turn > 2500.0f ? 2500.0f : turn < -2500.0f ? -2500.0f : turn);
    in.move_z = best_d > 2.4f ? SIM_INPUT_AXIS_MAX : 0;
    bool facing = fabsf(diff) < 0.35f;
    if (facing && best_d < 3.2f) in.buttons = (frame / 6u) % 2u ? BUTTON_SECONDARY : 0;   /* tap to chain the combo */
    else if (facing && best_d < 16.0f) in.buttons = (frame / 5u) % 2u ? BUTTON_PRIMARY : 0;
    return in;
}

/* --spell-shots: one act per spell. Each act puts the spell in slot 1, sets a
 * fresh pack down ahead, walks into its reach and casts it once (the siphon
 * is held). Dev only: it writes the run's state directly, in a debug run that
 * is never saved. */
#define SPELL_ACT_FRAMES 200
#define SPELL_WARMUP     240u
static const SpellId SPELL_SHOT_SPELLS[] = {
    SPELL_UMBRAL_RIFT, SPELL_RIME_NOVA, SPELL_HOLLOW_MAW, SPELL_SOUL_SIPHON, SPELL_EMBER_MANTLE, SPELL_STORM_TOTEM,
};
#define SPELL_SHOT_COUNT (int)(sizeof SPELL_SHOT_SPELLS / sizeof SPELL_SHOT_SPELLS[0])

static fx fx_of(float v) { return FX_RATIO((i64)(v * 1024.0f), 1024); }

static void spell_act_setup(SimState *s, int act)
{
    for (u32 i = 0; i < s->entity_count; ++i) {   /* the last pack and its zones go */
        Entity *e = &s->entities[i];
        if ((e->kind == ENTITY_MOB && e->team == TEAM_MONSTER) || e->kind == ENTITY_ZONE || e->kind == ENTITY_HAZARD) e->flags |= ENTITY_FLAG_REMOVE;
    }
    s->player.slot_spell[0] = (u16)SPELL_SHOT_SPELLS[act];
    s->player.spell_cooldown_left[0] = 0;
    s->player.mantle_ticks = 0;
    Entity *p = &s->entities[s->player.entity_index];
    p->health = p->max_health;
    float yaw = angle_to_radians(s->camera_yaw);
    float fxv = sinf(yaw), fzv = cosf(yaw), rxv = cosf(yaw), rzv = -sinf(yaw);
    static const MobKind pack[] = { MOB_GHOUL, MOB_SKELETON, MOB_GHOUL, MOB_WOLF, MOB_GHOUL };
    for (int i = 0; i < 5; ++i) {
        float side = (float)(i % 3 - 1) * 2.2f, ahead = 11.0f + (float)(i / 3) * 2.5f;
        fx x = p->pos.x + fx_of(fxv * ahead + rxv * side), z = p->pos.z + fx_of(fzv * ahead + rzv * side);
        Entity *m = sim_spawn_mob(s, pack[i], TEAM_MONSTER, v3fx(x, sim_ground_at(s, x, z), z));
        if (m) { m->damage = 1; m->max_health = m->health = 90; }   /* harmless, and some of them fall */
    }
}

static FrameInput spell_bot_input(const SimState *s, u32 act_frame)
{
    FrameInput in = { 0 };
    SpellId id = (SpellId)s->player.slot_spell[0];
    const Entity *p = sim_player(s);
    const Entity *best = NULL;
    float best_d = 1e9f;
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || e->health <= 0 || (e->flags & ENTITY_FLAG_REMOVE)) continue;
        float dx = fx_to_float(e->pos.x - p->pos.x), dz = fx_to_float(e->pos.z - p->pos.z);
        float d = sqrtf(dx * dx + dz * dz);
        if (d < best_d) { best_d = d; best = e; }
    }
    if (!best) return in;
    float dx = fx_to_float(best->pos.x - p->pos.x), dz = fx_to_float(best->pos.z - p->pos.z);
    float diff = remainderf(atan2f(dx, dz) - angle_to_radians(s->camera_yaw), 2.0f * PI);
    float turn = diff * (65536.0f / (2.0f * PI)) * 0.35f;
    in.yaw_delta = (i32)(turn > 2500.0f ? 2500.0f : turn < -2500.0f ? -2500.0f : turn);
    float reach = id == SPELL_RIME_NOVA ? 3.0f : id == SPELL_UMBRAL_RIFT ? 7.0f : id == SPELL_EMBER_MANTLE ? 6.0f : 8.5f;
    bool cast_now = act_frame >= 50 && act_frame < 54;
    if (id == SPELL_SOUL_SIPHON) cast_now = act_frame >= 50 && act_frame < 130;
    if (id == SPELL_EMBER_MANTLE && act_frame >= 60) reach = 1.2f;   /* lit: walk in among them */
    in.move_z = best_d > reach && !(cast_now && id != SPELL_EMBER_MANTLE) ? SIM_INPUT_AXIS_MAX / 2 : 0;
    if (cast_now) in.buttons = BUTTON_PRIMARY;
    return in;
}

/* --boss-shots: one boss on open ground, one move after the other, each in the
 * last phase that boss reaches. The mage stands still and does not die. */
#define BOSS_SHOT_EVERY 12u     /* ticks between two pictures */
#define BOSS_WARMUP     60u     /* frames for the land around the arena to come up */
static struct { int move; u32 boss_id, from, until, next; } boss_act;

static void boss_act_setup(SimState *s, int move)
{
    const BossMoveDef *d = boss_move_def((BossMove)move);
    const u32 phase = boss_temper(d->boss)->third_phase ? 2u : 1u;
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind != ENTITY_PLAYER) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
    Entity *p = &s->entities[s->player.entity_index];
    const fx x = 0, z = 0, away = FX_RATIO(d->boss == MOB_WATER_SNAKE ? 130 : move == LORD_REAP || move == KING_SWORDPLAY || move == MOTHER_RAKE ? 45 : 80, 10);
    p->pos = v3fx(x, sim_ground_at(s, x, z), z);
    s->camera_yaw = p->yaw = 0;
    s->next_spawn_tick = UINT32_MAX;
    const fx bx = x - away / 5, bz = z + away;      /* beside the mage on screen, not behind them */
    Entity *m = sim_spawn_mob(s, d->boss, TEAM_MONSTER, v3fx(bx, sim_ground_at(s, bx, bz), bz));
    if (!m) return;
    m->target_id = p->id;
    m->boss_cooldown = 10000;
    if (move == LORD_MARROW_FEAST) for (int i = -1; i <= 1; i += 2)
        sim_spawn_mob(s, MOB_GRAVE_GUARD, TEAM_MONSTER, v3fx(x + FX_INT(4 * i), p->pos.y, z + away));
    sim_boss_force(s, m, (BossMove)move, phase);
    boss_act.boss_id = m->id;
    boss_act.from = boss_act.next = s->tick;
    boss_act.until = s->tick + m->timer_ticks + PG_MIN(d->act, 200u) + 150u;
}

/* Before each frame's ticks. False: every move has been shown. */
static bool boss_act_run(SimState *s, int first, bool warming)
{
    Entity *p = &s->entities[s->player.entity_index];
    p->health = p->max_health;
    if (warming) { p->pos = v3fx(0, sim_ground_at(s, 0, 0), 0); return true; }
    Entity *m = sim_find_entity(s, boss_act.boss_id);
    if (m && m->ai_state == AI_RECOVER) m->timer_ticks = 30;      /* it rests until the curtain */
    if (boss_act.move && s->tick < boss_act.until) return true;
    boss_act.move = boss_act.move ? boss_act.move + 1 : first ? first : BOSS_MOVE_PHASE + 1;
    if (boss_act.move >= BOSS_MOVE_COUNT || (first && boss_move_def((BossMove)boss_act.move)->boss != boss_move_def((BossMove)first)->boss)) return false;
    boss_act_setup(s, boss_act.move);
    return true;
}

/* --dread-shots: a mage in the black woods. Roots reach for them, a hunt
 * announces itself and comes, a Stillwalker is caught walking. */
#define DREAD_SHOT_EVERY 10u
static const u32 DREAD_ACT_TICKS[] = { 220, 500, 400 };
static struct { int act; u32 from, next; } dread_act = { .act = -1 };

static Vec3fx black_wood(const SimState *s)      /* the nearest place that is dark enough, away from roads */
{
    for (i32 r = 160; r < 900; r += 20) for (i32 k = 0; k < 24; ++k) {
        const Vec3fx way = sim_forward((Angle)(k * 2730));
        const fx x = way.x * r, z = way.z * r;
        const Vec3fx at = v3fx(x, sim_ground_at(s, x, z), z);
        if (world_gloom(s->world_seed, x, z) > FX_RATIO(85, 100) && !sim_on_safe_ground(s, at) && at.y > WORLD_WATER_LEVEL + FX_ONE) return at;
    }
    return sim_player(s)->pos;
}

static bool dread_act_run(SimState *s, int only, bool warming, FrameInput *in)
{
    static Vec3fx wood;
    static u32 still;
    Entity *p = &s->entities[s->player.entity_index];
    p->health = p->max_health;
    s->next_spawn_tick = UINT32_MAX;
    if (warming) {
        if (!wood.x && !wood.z) wood = black_wood(s);
        p->pos = wood;
        s->player.dread = DREAD_STIRRED + 20;
        return true;
    }
    if (dread_act.act < 0 || s->tick - dread_act.from >= DREAD_ACT_TICKS[dread_act.act]) {
        if (only && dread_act.act >= 0) return false;
        dread_act.act = only ? only - 1 : dread_act.act + 1;
        if (dread_act.act >= (int)(sizeof DREAD_ACT_TICKS / sizeof DREAD_ACT_TICKS[0])) return false;
        dread_act.from = dread_act.next = s->tick;
        for (u32 i = 0; i < s->entity_count; ++i) if (s->entities[i].kind != ENTITY_PLAYER) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
        s->player.dread_stage = DREAD_STAGE_STIRRED;
        s->player.dread = DREAD_STIRRED + 20;
        s->player.snare_ticks = dread_act.act == 0 ? 60 : 10000;
        if (dread_act.act == 1) { s->player.hunt_ticks = 110; s->player.hunt_yaw = (Angle)(s->camera_yaw + ANGLE_FULL_TURN / 24); }
        if (dread_act.act == 2) {
            const Vec3fx at = v3fx_add(p->pos, v3fx_scale(sim_forward((Angle)(s->camera_yaw - ANGLE_FULL_TURN / 40)), FX_INT(15)));
            Entity *m = sim_spawn_mob(s, MOB_STILLWALKER, TEAM_MONSTER, v3fx(at.x, sim_ground_at(s, at.x, at.z), at.z));
            if (m) { m->target_id = p->id; m->ai_state = AI_CHASE; still = m->id; }
        }
    }
    const u32 t = s->tick - dread_act.from;
    if (dread_act.act == 0) in->move_z = SIM_INPUT_AXIS_MAX / 2;
    if (dread_act.act == 2) {      /* look away for two moments, then back */
        const Entity *m = sim_find_entity(s, still);
        const bool away = (t > 60 && t < 130) || (t > 210 && t < 250);
        if (m) s->camera_yaw = (Angle)(angle_from_xz(m->pos.x - p->pos.x, m->pos.z - p->pos.z) + ANGLE_FULL_TURN / 40 + (away ? ANGLE_FULL_TURN / 3 : 0));
    }
    return true;
}

/* True when the latest tick had a hit worth filming: a crit, a kill or a slam. */
static bool demo_big_moment(const SimState *s)
{
    u32 first = s->event_count > SIM_MAX_EVENTS ? s->event_count - SIM_MAX_EVENTS : 0;
    for (u32 i = first; i < s->event_count; ++i) {
        const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
        if (ev->tick + 1u < s->tick) continue;
        if (ev->type == SIM_EVENT_MOB_DEATH) return true;
        if (ev->type == SIM_EVENT_DAMAGE && !(ev->flags & SIM_EVENT_FLAG_PLAYER)) return true;
    }
    return false;
}

/* The quests lie next to the game with the other assets. */
static void quest_file_path(char *out, size_t size)
{
    snprintf(out, size, "%sassets/quests/quests.txt", GetApplicationDirectory());
}

/* --check-quests: for whoever writes quests, without starting the game. */
static int run_check_quests(const char *path)
{
    char error[192];
    if (!quest_file_load(path, error, sizeof error)) {
        fprintf(stderr, "%s: %s\n", path, error);
        return 1;
    }
    printf("%s: %u quests, %u riddles, no mistakes\n", path, quest_book()->quest_count, quest_book()->riddle_count);
    return 0;
}

static int run_verify(const char *path)
{
    char quests[512], error[192];
    quest_file_path(quests, sizeof quests);
    if (!quest_file_load(quests, error, sizeof error)) fprintf(stderr, "%s: %s\n", quests, error);
    Replay r = { 0 };
    ReplayError err = replay_load(&r, path);
    if (err != REPLAY_OK) {
        fprintf(stderr, "%s: %s\n", path, replay_error_string(err));
        return 2;
    }
    ReplayVerifyResult v = replay_verify(&r);
    u32 ms = sim_ticks_to_ms(v.ticks);
    printf("seed        %llu\n", (unsigned long long)r.seed);
    printf("ticks       %u\n", v.ticks);
    printf("game time   %02u:%02u.%03u\n", ms / 60000u, (ms / 1000u) % 60u, ms % 1000u);
    printf("final hash  %016llx\n", (unsigned long long)v.final_hash);
    if (v.ok) printf("result      VALID\n");
    else      printf("result      DESYNC at tick %u\n", v.desync_tick);
    replay_free(&r);
    return v.ok ? 0 : 1;
}

static bool load_into_playback(Game *g, const char *path, char *status, size_t status_size)
{
    Replay r = { 0 };
    ReplayError err = replay_load(&r, path);
    if (err != REPLAY_OK) {
        snprintf(status, status_size, "Could not load %s: %s", GetFileName(path), replay_error_string(err));
        return false;
    }
    game_start_playback(g, &r);
    snprintf(status, status_size, "Watching %s", GetFileName(path));
    return true;
}

/* Saves the run into replays/, named by seed and date so they sort. */
static bool save_replay(const Game *g, char *saved_path, size_t size, char *status, size_t status_size)
{
    const char *dir = menu_replay_dir();
    if (!DirectoryExists(dir)) MakeDirectory(dir);
    char stamp[32];
    time_t now = time(NULL);
    strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", localtime(&now));
    snprintf(saved_path, size, "%s/seed_%llu_%s.pgr", dir, (unsigned long long)g->curr.seed, stamp);
    ReplayError err = replay_save(&g->replay, saved_path);
    if (err == REPLAY_OK) snprintf(status, status_size, "Saved replays/%s", GetFileName(saved_path));
    else                  snprintf(status, status_size, "Save failed: %s", replay_error_string(err));
    return err == REPLAY_OK;
}

static void apply_settings(const Settings *s, HudInfo *hud, InputSettings *input)
{
    hud->postfx.ambient_occlusion = s->ambient_occlusion;
    hud->postfx.fxaa = s->fxaa;
    hud->postfx.mist = s->mist;
    hud->postfx.tone = (ToneMap)s->tone_map;
    hud->voxels = s->voxels;
    hud->reflections = s->reflections;
    input->mouse_sensitivity = (float)s->mouse_speed;
    hud->screen_shake = (float)s->screen_shake / 100.0f;
    ui_set_scale_override(s->ui_scale);
#ifndef __EMSCRIPTEN__   /* in a browser both are the browser's business */
    if (IsWindowFullscreen() != s->fullscreen) ToggleFullscreen();
    if (s->vsync) SetWindowState(FLAG_VSYNC_HINT); else ClearWindowState(FLAG_VSYNC_HINT);
#endif
}

static void record_profile(MetaProfile *p, const char *path, LegacyBook *book, const char *book_path,
                           Menu *m, const SimState *s, bool won, bool death, bool *recorded)
{
    if (!p || *recorded) return;
    if (s->debug_unlocks) { *recorded = true; return; }   /* debug runs never count */
    u32 unlocked = meta_record_run(p, s, won, death);
    meta_save(p, path);
    menu_set_profile(m, p);
    legacy_book_observe(book, s);
    legacy_book_save(book, book_path);
    menu_set_legacy_book(m, book);
    *recorded = true;
    if (unlocked) {
        for (int i = 0; i < META_TITLE_COUNT; ++i) {
            if (!(unlocked & (1u << i))) continue;
            char buf[128];
            snprintf(buf, sizeof buf, "New title: %s", meta_title_name(i));
            menu_note(m, buf);
            break;
        }
    }
}

/* Menus get the (drawn) wand cursor; play gets a captured mouse unless the
 * player freed it with Tab or opened the character panel. */
static int cursor_state = -1;

static void update_cursor(bool menu_open, const HudInfo *hud, const InputSettings *input)
{
    int want = menu_open || hud->show_character_panel || hud->show_altar || hud->show_craft || hud->show_npc ? 1 : input->mouse_captured ? 0 : 2;
    if (want == cursor_state) return;
    cursor_state = want;
    if (want == 0) DisableCursor();
    else if (want == 1) { EnableCursor(); HideCursor(); }
    else { EnableCursor(); ShowCursor(); }
}

static void resume_play(HudInfo *hud, InputSettings *input)
{
    hud->show_character_panel = false;
    hud->show_altar = false;
    hud->show_craft = false;
    hud->show_npc = 0;
    hud->show_map = false;
    hud->show_journal = false;
    input->mouse_captured = true;
    cursor_state = -1;   /* force GLFW to re-apply cursor capture */
}

static void aethran_backspace(char *text)
{
    size_t len = strlen(text);
    if (!len) return;
    do { --len; } while (len && ((unsigned char)text[len] & 0xc0) == 0x80);
    text[len] = 0;
}

static void aethran_build_formula(HudInfo *hud, int shape, bool guarded)
{
    static const char *const forms[] = { "RAK", "VOR", "THYR", "NETH", "MOR" };
    static const char *const names[] = { "BOLT", "CONE", "STRIKE", "SUMMON", "BURST" };
    if (shape < 0 || shape >= (int)(sizeof forms / sizeof forms[0])) return;
    hud->aethran_builder_shape = (u8)shape;
    hud->aethran_builder_guarded = guarded;
    if (guarded) {
        snprintf(hud->aethran_text, sizeof hud->aethran_text,
                 "⟐ %s\n◇ AETH { %s }\n△ VRA { SAETH %s }\n⌑ KAEL { NARA < NARA_MAX ∧ KOR > 0 }\n✧ VAER\n⟡",
                 names[shape], forms[shape], forms[shape]);
    } else {
        snprintf(hud->aethran_text, sizeof hud->aethran_text,
                 "⟐ %s\n◇ AETH { %s }\n△ VRA { SAETH %s }\n✧ VAER\n⟡",
                 names[shape], forms[shape], forms[shape]);
    }
    hud->aethran_feedback[0] = 0;
    hud->aethran_preview_valid = false;
}

static void aethran_build_ring_formula(HudInfo *hud)
{
    static const char *const forms[] = { "RAK", "VOR", "THYR", "NETH", "MOR" };
    static const char *const names[] = { "BOLT", "CONE", "STRIKE", "SUMMON", "BURST" };
    static const char *const essence[] = { "IRON", "GRAVE", "STORM", "EMBER", "RIME" };
    int shape = ((int)hud->aethran_ring_inner + 2 * (int)hud->aethran_ring_middle + (int)hud->aethran_essence) % 5;
    bool guarded = ((hud->aethran_ring_outer + hud->aethran_ring_middle) & 1u) != 0;
    hud->aethran_builder_shape = (u8)shape;
    hud->aethran_builder_guarded = guarded;
    if (guarded) {
        snprintf(hud->aethran_text, sizeof hud->aethran_text,
                 "⟐ %s_%s_O%u_M%u_I%u\n◇ AETH { %s }\n△ VRA { SAETH %s }\n⌑ KAEL { NARA < NARA_MAX ∧ KOR > 0 }\n✧ VAER\n⟡",
                 essence[hud->aethran_essence], names[shape], hud->aethran_ring_outer, hud->aethran_ring_middle,
                 hud->aethran_ring_inner, forms[shape], forms[shape]);
    } else {
        snprintf(hud->aethran_text, sizeof hud->aethran_text,
                 "⟐ %s_%s_O%u_M%u_I%u\n◇ AETH { %s }\n△ VRA { SAETH %s }\n✧ VAER\n⟡",
                 essence[hud->aethran_essence], names[shape], hud->aethran_ring_outer, hud->aethran_ring_middle,
                 hud->aethran_ring_inner, forms[shape], forms[shape]);
    }
    hud->aethran_feedback[0] = 0;
    hud->aethran_preview_valid = false;
}

static const char *AETHRAN_PRESETS[] = {
    "⟐ RAK'VEL\n◇ AETH { RAK }\n△ VRA { SAETH RAK }\n⌑ KAEL { NARA < NARA_MAX ∧ KOR > 0 }\n✧ VAER\n⟡",
    "⟐ VOR'KETH\n◇ AETH { VOR }\n△ VRA { SAETH VOR }\n⌑ KAEL { NARA < NARA_MAX ∨ KOR > 0 }\n✧ VAER\n⟡",
    "⟐ THYR'VAEL\n◇ AETH { THYR }\n△ VRA { SAETH THYR }\n⌑ KAEL { NARA_MAX > NARA ∧ KOR > 0 }\n✧ VAER\n⟡",
};

static void aethran_load_preset(HudInfo *hud, int index)
{
    if (index < 0 || index >= (int)(sizeof AETHRAN_PRESETS / sizeof AETHRAN_PRESETS[0])) return;
    snprintf(hud->aethran_text, sizeof hud->aethran_text, "%s", AETHRAN_PRESETS[index]);
    hud->aethran_feedback[0] = 0;
    hud->aethran_preview_valid = false;
    hud->aethran_builder_shape = (u8)index;
    hud->aethran_builder_guarded = true;
}

/* --host and --join: does what the player would click in the online menus. */
static MenuAction coop_autopilot(const Options *opt, Menu *m, const CoopView *v)
{
    static bool connected, entered;
    if (v->place == COOP_NOWHERE && !connected) {
        connected = true;
        snprintf(m->settings.server, sizeof m->settings.server, "%s", opt->host_address ? opt->host_address : opt->join_address);
        if (opt->player_name) snprintf(m->settings.player_name, sizeof m->settings.player_name, "%s", opt->player_name);
        return MENU_DO_CONNECT;
    }
    if (v->place == COOP_BROWSING && !entered) {
        if (opt->host_address) { entered = true; m->lobby_players = PG_MAX(opt->host_players - 2, 0); return MENU_DO_CREATE_LOBBY; }
        const char *code = strcmp(opt->join_code, "-") != 0 ? opt->join_code : v->list_count ? v->list[0].code : NULL;
        if (!code) {
            static double asked;
            if (GetTime() - asked < 0.5) return MENU_DO_NOTHING;
            asked = GetTime();
            return MENU_DO_REFRESH_LOBBIES;
        }
        entered = true;
        snprintf(m->settings.lobby_code, sizeof m->settings.lobby_code, "%s", code);
        return MENU_DO_JOIN_LOBBY;
    }
    static double acted;
    if (v->place != COOP_LOBBY || GetTime() - acted < 0.5) return MENU_DO_NOTHING;
    acted = GetTime();
    if (v->seat != 0) return v->seats[v->seat].ready ? MENU_DO_NOTHING : MENU_DO_TOGGLE_READY;
    return (int)v->seat_count >= opt->host_players && coop_can_start(v) ? MENU_DO_START_LOBBY : MENU_DO_NOTHING;
}

/* Everything the windowed game keeps from one frame to the next. */
typedef struct App {
    const Options *opt;
    char        settings_file[512], profile_file[512], book_file[512], campaign_file[512];
    MetaProfile profile;
    LegacyBook  book;
    Campaign    campaign;
    Renderer   *renderer;
    Game       *g;
    Menu        menu;
    Coop       *coop;
    const CoopView *online;
    Audio      *audio;
    char        status[256];
    char        last_saved[512];
    InputSettings input;
    HudInfo     hud;
    bool        has_run;
    bool        summary_shown;     /* for the current run's death */
    bool        profile_recorded;
    UiCommand   clicked;           /* in a panel, for the next tick */
    u32         frames;
    u32         frames_talking;    /* since a talk with a villager began */
    Intro      *intro;             /* the story intro, before the first tick of a new run */
#ifdef __EMSCRIPTEN__
    bool        mouse_was_locked;
#endif
    double      coop_clock;         /* when the co-op run last moved on */
    CoopEvent   unseen_event;       /* happened while the page was hidden */
} App;

static void app_close(App *app)
{
    intro_destroy(app->intro);
    coop_destroy(app->coop);
    menu_free(&app->menu);
    audio_destroy(app->audio);
    renderer_destroy(app->renderer);
    game_destroy(app->g);
    CloseWindow();
}

static bool app_open(App *app, const Options *opt)
{
    app->opt = opt;
    snprintf(app->settings_file, sizeof app->settings_file, "%s", save_path("settings.cfg"));
    snprintf(app->profile_file, sizeof app->profile_file, "%s", save_path("profile.cfg"));
    snprintf(app->book_file, sizeof app->book_file, "%s", save_path("legacy_book.cfg"));
    snprintf(app->campaign_file, sizeof app->campaign_file, "%s", save_path("campaign.cfg"));
    Settings settings = settings_load(app->settings_file);
    if (opt->bench_game) settings.vsync = false;
#ifdef __EMSCRIPTEN__
    if (!settings.server[0]) web_server_address(settings.server, sizeof settings.server);
#endif
    app->profile = meta_load(app->profile_file);
    app->book = legacy_book_load(app->book_file);
    app->campaign = campaign_load(app->campaign_file);

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | (settings.vsync ? FLAG_VSYNC_HINT : 0));
    InitWindow(1280, 720, "Polygame");
    SetExitKey(KEY_NULL);   /* Esc pauses; Quit is in the menu */
    app->renderer = renderer_create();

    app->g = game_create();
    menu_init(&app->menu, settings);
    menu_set_profile(&app->menu, &app->profile);
    menu_set_legacy_book(&app->menu, &app->book);
    menu_set_campaign_available(&app->menu, app->campaign.active);
    if (!app->g || !app->renderer || !app->menu.replays) {
        app_close(app);
        return false;
    }

    app->coop = coop_create(save_path("player.key"));
    if (!app->coop) { app_close(app); return false; }
    app->online = coop_view(app->coop);

    app->audio = audio_create();   /* silent if there is no sound device */
    app->g->debug = opt->debug_all;

    quest_file_path(app->g->quest_path, sizeof app->g->quest_path);
    game_load_quests(app->g);   /* replays check it; live runs read it again */

    app->input = (InputSettings){ .mouse_sensitivity = 12.0f, .mouse_captured = true };
    app->hud = (HudInfo){
        .status_line = app->status,
        .aethran_energy = 100,
        .coop = app->online,
        .postfx = { .ambient_occlusion = true, .mist = true, .fxaa = true, .mist_color = { 34, 38, 42, 255 } },
    };
    if (opt->low_poly) app->menu.settings.voxels = false;
    if (opt->boss_dir || opt->dread_dir) app->menu.settings.reflections = app->menu.settings.film_grain = false;
    apply_settings(&app->menu.settings, &app->hud, &app->input);

    /* The game opens on the main menu. --seed and --play go straight in. */
    if (opt->play_path) app->has_run = load_into_playback(app->g, opt->play_path, app->status, sizeof app->status);
    if (!app->has_run && opt->seed_given) { game_start_live(app->g, opt->seed); app->has_run = true; }
    if (!app->has_run && (opt->spell_dir || opt->boss_dir || opt->dread_dir)) {
        if (opt->spell_dir) SetWindowSize(1920, 1080);
        game_start_live(app->g, 7);
        sim_enable_debug(&app->g->curr);
        app->has_run = true;
        app->hud.show_help = false;
        app->hud.picture = opt->boss_dir || opt->dread_dir;
        app->g->prev = app->g->curr;
    }
    if (!app->has_run && opt->bench_game) {
        SetWindowSize(1920, 1080);
        game_start_live(app->g, 7);
        game_enable_debug(app->g);   /* nothing of it is kept */
        app->has_run = true;
        frame_clock_start();
        printf("Measuring, this takes about a minute. The window closes by itself.\n");
        fflush(stdout);
    }
    if (!app->has_run && opt->demo_dir) {
        /* a throwaway run with a pack set down in front of the mage */
        game_start_live(app->g, 7);
        app->has_run = true;
        app->hud.show_help = false;
        static const MobKind pack[] = { MOB_GHOUL, MOB_WOLF, MOB_SKELETON, MOB_GHOUL, MOB_TROLL, MOB_BOAR, MOB_WISP, MOB_GHOUL };
        const Entity *p = sim_player(&app->g->curr);
        for (int i = 0; i < (int)(sizeof pack / sizeof pack[0]); ++i) {
            fx x = p->pos.x + FX_INT(-6 + (i % 4) * 4), z = p->pos.z + FX_INT(9 + (i / 4) * 5);
            sim_spawn_mob(&app->g->curr, pack[i], TEAM_MONSTER, v3fx(x, sim_ground_at(&app->g->curr, x, z), z));
        }
        app->g->prev = app->g->curr;
    }
    menu_open(&app->menu, app->has_run ? MENU_HIDDEN : MENU_MAIN);
    return true;
}

#ifdef __EMSCRIPTEN__
/* A browser takes the captured mouse back whenever it likes: on Esc, which the
 * game then never sees, and when the tab loses the focus. Both mean pause.
 * Capturing it can be refused as well; the next click asks again. */
static void app_follow_browser_mouse(App *app)
{
    bool wanted = cursor_state == 0, locked = web_mouse_locked();
    if (wanted && !locked && app->mouse_was_locked && app->menu.screen == MENU_HIDDEN) {
        app->hud.show_map = false;
        menu_open(&app->menu, MENU_PAUSE);
    } else if (wanted && !locked && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        DisableCursor();
    }
    app->mouse_was_locked = wanted && locked;
}
#endif

/* Real time since the last call, not the frame time: on the web the run also
 * moves on between two pictures. */
static double app_coop_seconds(App *app)
{
    double now = GetTime(), seconds = now - app->coop_clock;
    app->coop_clock = now;
    return seconds;
}

/* A talk with a settler, or the notice board of a settlement (HudInfo.show_npc).
 * The sim is told about the board: who reads it may take on what hangs there. */
static void begin_talk(App *app, int npc)
{
    app->hud.show_npc = npc;
    app->frames_talking = 0;
    if (npc == HUD_BOARD) app->clicked = (UiCommand){ CMD_VILLAGER, cmd_villager_arg(VILLAGE_OP_BOARD, 0) };
}

static void end_talk(App *app)
{
    int npc = app->hud.show_npc;
    app->hud.show_npc = 0;
    if (npc == HUD_BOARD) app->clicked = (UiCommand){ CMD_VILLAGER, cmd_villager_arg(VILLAGE_OP_LEAVE, 0) };
}

/* One frame. False when the game should close. */
/* --bench-game: the mage stands in for a player at a few places of the world,
 * a while to let each be built, then a while on the clock. */
static bool bench_game(App *app)
{
    enum { BUILD_SECONDS = 6, MEASURE_SECONDS = 5 };
    static const struct { const char *name; int x, z; } PLACES[] = {
        { "camp", 0, 3 }, { "forest", 200, 120 }, { "hunting grounds", -350, 260 }, { "far out", 700, -500 },
        { "settlement", 0, 0 },   /* where that is depends on the world */
    };
    static int place = -1;
    static double since;
    static bool measuring;
    double now = GetTime();
    Entity *me = &app->g->curr.entities[app->g->curr.player.entity_index];
    me->health = me->max_health;
    if (place < 0 || (measuring && now - since > MEASURE_SECONDS)) {
        if (place >= 0) frame_clock_print(PLACES[place].name);
        if (++place == (int)(sizeof PLACES / sizeof PLACES[0])) return false;
        int x = PLACES[place].x, z = PLACES[place].z;
        if (strcmp(PLACES[place].name, "settlement") == 0) {
            Vector2 middle = view_bench_settlement(app->g->curr.world_seed);
            x = (int)middle.x;
            z = (int)middle.y;
        }
        me->pos.x = FX_INT(x);
        me->pos.z = FX_INT(z);
        me->pos.y = world_height(app->g->curr.world_seed, me->pos.x, me->pos.z) + FX_ONE;
        app->g->prev = app->g->curr;
        since = now;
        measuring = false;
    } else if (!measuring && now - since > BUILD_SECONDS) {
        if (place == 0) printf("%d x %d\n", GetRenderWidth(), GetRenderHeight());
        fflush(stdout);
        frame_clock_restart();
        since = now;
        measuring = true;
    }
    return true;
}

static bool app_frame(App *app)
{
    if (app->opt->bench_game && !bench_game(app)) return false;
    frame_clock_begin();
#ifdef __EMSCRIPTEN__
    app_follow_browser_mouse(app);
#endif
    if (app->intro) {
        /* the sim waits: the run timer starts when the intro is over */
        update_cursor(true, &app->hud, &app->input);
        audio_set_volume(app->audio, app->menu.settings.volume_master, app->menu.settings.volume_music, app->menu.settings.volume_effects, app->menu.settings.volume_voice);
        audio_update(app->audio, NULL, AUDIO_SCENE_MENU, false, GetFrameTime());
        BeginDrawing();
        bool more = intro_frame(app->intro, app->renderer, app->g, &app->hud, fminf(GetFrameTime(), 0.1f));
        if (app->menu.settings.film_grain) postfx_grain(app->renderer->postfx, FILM_GRAIN_STRENGTH);
        EndDrawing();
        for (IntroSound sfx; (sfx = intro_take_sound(app->intro)) != INTRO_SOUND_NONE;) audio_intro(app->audio, sfx);
        if (!more) { intro_destroy(app->intro); app->intro = NULL; }
        if (app->opt->shot_path && ++app->frames == 120) { TakeScreenshot(app->opt->shot_path); return false; }
        return true;
    }
    bool in_coop = app->has_run && app->g->mode == GAME_MODE_ONLINE;
    bool playing = app->menu.screen == MENU_HIDDEN;
    if (playing || app->hud.show_aethran) {
        /* meta controls: outside the simulation, never recorded */
        bool at_altar = sim_player_at_altar(&app->g->curr);
        /* who is within reach: a settler, else a villager; 0 = nobody (Hud.show_npc) */
        int near_npc = camp_npc_in_reach(&app->g->curr) + 1;
        if (!near_npc && village_board_in_reach(&app->g->curr)) near_npc = HUD_BOARD;
        if (app->hud.show_npc == HUD_BOARD) near_npc = village_reads_board(&app->g->curr) || app->frames_talking < 60 ? HUD_BOARD : 0;
        app->frames_talking++;
        if (IsKeyPressed(KEY_ESCAPE) && app->hud.show_npc) {
            end_talk(app);   /* Esc ends the talk before it pauses */
            app->input.mouse_captured = true;
            cursor_state = -1;
        } else if (IsKeyPressed(KEY_ESCAPE) && app->hud.show_altar) {
            app->hud.show_altar = false;   /* Esc leaves the altar before it pauses */
            app->input.mouse_captured = true;
            cursor_state = -1;
        } else if (IsKeyPressed(KEY_ESCAPE) && app->hud.show_craft) {
            app->hud.show_craft = false;
            app->input.mouse_captured = true;
            cursor_state = -1;
        } else if (IsKeyPressed(KEY_ESCAPE) && app->hud.show_aethran) {
            app->hud.show_aethran = false;
            app->input.mouse_captured = true;
            cursor_state = -1;
        } else if (IsKeyPressed(KEY_ESCAPE) && app->hud.show_character_panel) {
            app->hud.show_character_panel = false;   /* Esc closes the panel and restores mouse/spells */
            app->input.mouse_captured = true;
            cursor_state = -1;
        } else if (IsKeyPressed(KEY_ESCAPE)) {
            app->hud.show_character_panel = false;
            app->hud.show_altar = false;
            app->hud.show_craft = false;
            app->hud.show_map = false;
            menu_open(&app->menu, MENU_PAUSE);
        }
        if (IsKeyPressed(KEY_TAB) && !app->hud.show_character_panel && !app->hud.show_altar && !app->hud.show_craft) app->input.mouse_captured = !app->input.mouse_captured;
        if (IsKeyPressed(KEY_C)) {
            app->hud.show_character_panel = !app->hud.show_character_panel;
            app->hud.show_altar = false;
            app->hud.show_craft = false;
            end_talk(app);
            app->input.mouse_captured = !app->hud.show_character_panel;
        }
        if (IsKeyPressed(KEY_B) && !app->hud.show_aethran) {   /* there, letters are typed */
            app->hud.show_craft = !app->hud.show_craft;
            app->hud.show_character_panel = false;
            app->hud.show_altar = false;
            end_talk(app);
            app->input.mouse_captured = !app->hud.show_craft;
        }
        if (IsKeyPressed(KEY_E)) {
            app->hud.show_aethran = !app->hud.show_aethran;
            app->hud.show_character_panel = false;
            app->hud.show_altar = false;
            app->hud.show_craft = false;
            end_talk(app);
            if (app->hud.show_aethran && !app->hud.aethran_text[0]) aethran_load_preset(&app->hud, 0);
            app->hud.aethran_feedback[0] = 0;
            app->hud.aethran_preview_valid = false;
            app->input.mouse_captured = !app->hud.show_aethran;
            cursor_state = -1;
        }
        if (app->hud.show_aethran) {
            if (IsKeyPressed(KEY_ONE)) aethran_build_formula(&app->hud, 0, true);
            else if (IsKeyPressed(KEY_TWO)) aethran_build_formula(&app->hud, 1, true);
            else if (IsKeyPressed(KEY_THREE)) aethran_build_formula(&app->hud, 2, true);
            else if (IsKeyPressed(KEY_FOUR)) aethran_build_formula(&app->hud, 3, true);
            else if (IsKeyPressed(KEY_FIVE)) aethran_build_formula(&app->hud, 4, true);
            int panel_scale = ui_scale();
            int panel_w = 590 * panel_scale, panel_h = 330 * panel_scale;
            int panel_x = (GetScreenWidth() - panel_w) / 2, panel_y = (GetScreenHeight() - panel_h) / 2;
            if (panel_y < 84) panel_y = 84;
            Vector2 mouse = GetMousePosition();
            int ring_cx = panel_x + 194 * panel_scale, ring_cy = panel_y + 134 * panel_scale;
            float dx = mouse.x - ring_cx, dy = mouse.y - ring_cy;
            float distance = sqrtf(dx * dx + dy * dy) / panel_scale;
            int ring = distance > 36.0f ? 0 : distance > 24.0f ? 1 : distance > 10.0f ? 2 : -1;
            float wheel = GetMouseWheelMove();
            if (ring >= 0 && (wheel != 0.0f || IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))) {
                int direction = wheel > 0.0f || IsMouseButtonPressed(MOUSE_BUTTON_LEFT) ? 1 : -1;
                if (ring == 0) app->hud.aethran_ring_outer = (u8)((app->hud.aethran_ring_outer + direction + 4) % 4);
                if (ring == 1) app->hud.aethran_ring_middle = (u8)((app->hud.aethran_ring_middle + direction + 4) % 4);
                if (ring == 2) app->hud.aethran_ring_inner = (u8)((app->hud.aethran_ring_inner + direction + 4) % 4);
                aethran_build_ring_formula(&app->hud);
            }
            if (ring < 0 && distance <= 10.0f && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                app->hud.aethran_essence = (u8)((app->hud.aethran_essence + 1) % 5);
                aethran_build_ring_formula(&app->hud);
            }
            int len = (int)strlen(app->hud.aethran_text);
            for (int ch = GetCharPressed(); ch && len < (int)sizeof app->hud.aethran_text - 1; ch = GetCharPressed())
                if (ch >= 32 && ch <= 126) app->hud.aethran_text[len++] = (char)ch;
            app->hud.aethran_text[len] = 0;
            if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && len > 0)
                aethran_backspace(app->hud.aethran_text);
            if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_F10)) {
                bool cast = IsKeyPressed(KEY_F10);
                AethranProgram *program = NULL;
                AethranError error = { 0 };
                AethranStatus result = aethran_compile(app->hud.aethran_text, &program, &error);
                if (result == AETHRAN_OK)
                    snprintf(app->hud.aethran_feedback, sizeof app->hud.aethran_feedback, "VALID // cost %u energy // preview ready", aethran_cost(program));
                else
                    snprintf(app->hud.aethran_feedback, sizeof app->hud.aethran_feedback, "%s at %u: %s", aethran_status_string(result), error.offset, error.message);
                app->hud.aethran_preview_valid = result == AETHRAN_OK;
                if (app->hud.aethran_preview_valid) {
                    AethranPreview preview;
                    aethran_preview(program, &preview);
                    app->hud.aethran_preview_has_action = preview.has_action;
                    app->hud.aethran_preview_shape = preview.spell_shape;
                    app->hud.aethran_preview_cost = preview.cost;
                    app->hud.aethran_preview_depth = preview.depth;
                    app->hud.aethran_preview_guarded = preview.has_guard;
                }
                for (int h = 2; h > 0; --h) snprintf(app->hud.aethran_history[h], sizeof app->hud.aethran_history[h], "%s", app->hud.aethran_history[h - 1]);
                snprintf(app->hud.aethran_history[0], sizeof app->hud.aethran_history[0], "%s", app->hud.aethran_feedback);
                if (app->hud.aethran_history_count < 3) app->hud.aethran_history_count++;
                if (cast && result == AETHRAN_OK) {
                    app->clicked = (UiCommand){ CMD_AETHRAN_CAST, 0 };
                    app->hud.show_aethran = false;
                    app->input.mouse_captured = true;
                    cursor_state = -1;
                }
                aethran_free(program);
            }
        }
        if (IsKeyPressed(KEY_F) && !app->hud.show_altar && (app->hud.show_npc || near_npc)) {
            if (app->hud.show_npc) end_talk(app);   /* settlers and villagers come before the altar */
            else begin_talk(app, near_npc);
            app->hud.show_character_panel = false;
            app->hud.show_craft = false;
            app->hud.show_aethran = false;
            app->input.mouse_captured = !app->hud.show_npc;
        } else if (IsKeyPressed(KEY_F) && (app->hud.show_altar || at_altar)) {
            app->hud.show_altar = !app->hud.show_altar;
            app->hud.show_character_panel = false;
            app->hud.show_craft = false;
            app->input.mouse_captured = !app->hud.show_altar;
        }
        if (app->hud.show_npc && near_npc != app->hud.show_npc) {   /* walked off, or fell */
            app->hud.show_npc = 0;
            app->input.mouse_captured = true;
        }
        if (app->hud.show_altar && !at_altar) {   /* walked off, or fell */
            app->hud.show_altar = false;
            app->input.mouse_captured = true;
        }
        if (IsKeyPressed(KEY_M)) { app->hud.show_map = !app->hud.show_map; app->hud.show_journal = false; }
        if (IsKeyPressed(KEY_J)) { app->hud.show_journal = !app->hud.show_journal; app->hud.show_map = false; }
        if (IsKeyPressed(KEY_G) && !app->hud.show_aethran) {   /* the Grimoire, over the paused run */
            app->hud.show_character_panel = false;
            app->hud.show_altar = false;
            app->hud.show_craft = false;
            app->hud.show_map = false;
            app->hud.show_journal = false;
            menu_open(&app->menu, MENU_BOOK);
        }
        if (IsKeyPressed(KEY_F1)) app->hud.show_help = !app->hud.show_help;
        if (IsKeyPressed(KEY_H) && !app->hud.show_aethran) popup_peek();
        bool fx_changed = false;
        if (IsKeyPressed(KEY_F6)) { app->menu.settings.ambient_occlusion = !app->menu.settings.ambient_occlusion; fx_changed = true; }
        if (IsKeyPressed(KEY_F7)) { app->menu.settings.fxaa = !app->menu.settings.fxaa; fx_changed = true; }
        if (IsKeyPressed(KEY_F8)) { app->menu.settings.mist = !app->menu.settings.mist; fx_changed = true; }
        if (fx_changed) { apply_settings(&app->menu.settings, &app->hud, &app->input); settings_save(&app->menu.settings, app->settings_file); }
        if (IsKeyPressed(KEY_F2) && !in_coop) {
            if (app->g->mode == GAME_MODE_LIVE && app->has_run)
                record_profile(&app->profile, app->profile_file, &app->book, app->book_file, &app->menu, &app->g->curr,
                                app->g->curr.player.campaign_won, sim_player(&app->g->curr)->health <= 0, &app->profile_recorded);
            game_start_live(app->g, app->g->curr.seed);
            app->summary_shown = false;
            app->profile_recorded = false;
            resume_play(&app->hud, &app->input);
            snprintf(app->status, sizeof app->status, "Run restarted");
        }
        if (IsKeyPressed(KEY_F3) && !in_coop) {
            if (app->g->mode == GAME_MODE_LIVE && app->has_run)
                record_profile(&app->profile, app->profile_file, &app->book, app->book_file, &app->menu, &app->g->curr,
                                app->g->curr.player.campaign_won, sim_player(&app->g->curr)->health <= 0, &app->profile_recorded);
            game_start_live(app->g, fresh_seed());
            app->summary_shown = false;
            app->profile_recorded = false;
            resume_play(&app->hud, &app->input);
            snprintf(app->status, sizeof app->status, "New run");
        }
        if (IsKeyPressed(KEY_F5) && app->g->mode == GAME_MODE_LIVE)
            save_replay(app->g, app->last_saved, sizeof app->last_saved, app->status, sizeof app->status);
        if (IsKeyPressed(KEY_F9) && app->last_saved[0] && !in_coop) load_into_playback(app->g, app->last_saved, app->status, sizeof app->status);
        if (IsKeyPressed(KEY_F12) && !in_coop && (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT))) {
            /* debug: everything open now and for the next runs; again: next runs are normal */
            app->g->debug = !app->g->debug;
            if (app->g->debug && app->has_run) game_enable_debug(app->g);
            snprintf(app->status, sizeof app->status, app->g->debug ? "Debug run: everything unlocked, no replay is saved"
                                                     : "Debug off: the next run is a normal run");
        }
        if (app->g->curr.debug_unlocks && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL))) {
            /* debug: Ctrl+I invincible on/off, Ctrl+L an elite pack, Ctrl+7/8/9 set a boss down, Ctrl+0 clears them away */
            static const struct { KeyboardKey key; MobKind kind; } BOSS_KEYS[] = {
                { KEY_SEVEN, MOB_WATER_SNAKE }, { KEY_EIGHT, MOB_CRYPT_LORD },
                { KEY_NINE, MOB_HOLLOW_KING }, { KEY_ZERO, MOB_NONE },
            };
            if (IsKeyPressed(KEY_I)) {
                bool on = !app->g->curr.debug_invincible;
                app->clicked = (UiCommand){ CMD_DEBUG, cmd_debug_arg(DEBUG_OP_INVINCIBLE, on) };
                snprintf(app->status, sizeof app->status, on ? "Debug: invincible" : "Debug: you can be hurt again");
            }
            if (IsKeyPressed(KEY_L)) {   /* Ctrl+L: a rare and two champions with rolled modifiers */
                app->clicked = (UiCommand){ CMD_DEBUG, cmd_debug_arg(DEBUG_OP_ELITE, 31u) };
                snprintf(app->status, sizeof app->status, "Debug: elite pack spawned");
            }
            /* with Shift: the ladder's new bosses, and Shift+0 the next world stage */
            static const struct { KeyboardKey key; MobKind kind; } LADDER_KEYS[] = {
                { KEY_SEVEN, MOB_ROT_MOTHER }, { KEY_EIGHT, MOB_STORM_CRONE }, { KEY_NINE, MOB_ELDER_TROLL },
            };
            bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            if (shift && IsKeyPressed(KEY_ZERO)) {
                u32 next = (sim_world_stage(&app->g->curr) + 1u) % (WORLD_STAGE_MAX + 1u);
                app->clicked = (UiCommand){ CMD_DEBUG, cmd_debug_arg(DEBUG_OP_STAGE, next) };
                snprintf(app->status, sizeof app->status, "Debug: world stage %u - %s", (unsigned)next, world_stage_name(next));
            }
            for (int i = 0; i < 3 && shift; ++i)
                if (IsKeyPressed(LADDER_KEYS[i].key)) {
                    app->clicked = (UiCommand){ CMD_DEBUG, cmd_debug_arg(DEBUG_OP_SPAWN, (u32)LADDER_KEYS[i].kind) };
                    snprintf(app->status, sizeof app->status, "Debug: %s spawned", mob_def(LADDER_KEYS[i].kind)->name);
                }
            for (int i = 0; i < 4 && !shift; ++i)
                if (IsKeyPressed(BOSS_KEYS[i].key)) {
                    app->clicked = (UiCommand){ CMD_DEBUG, cmd_debug_arg(DEBUG_OP_SPAWN, (u32)BOSS_KEYS[i].kind) };
                    snprintf(app->status, sizeof app->status, BOSS_KEYS[i].kind == MOB_NONE ? "Debug: bosses cleared"
                             : "Debug: %s spawned", mob_def(BOSS_KEYS[i].kind)->name);
                }
        }
        if (app->clicked.command == CMD_NONE && !app->hud.show_aethran) app->clicked = ui_choice_key(&app->g->curr);
    }
    playing = app->menu.screen == MENU_HIDDEN && !app->hud.show_character_panel && !app->hud.show_altar && !app->hud.show_craft && !app->hud.show_aethran && !app->hud.show_npc;
    update_cursor(!playing, &app->hud, &app->input);

    /* Inventory, altar, ÆTHRAN and menus pause the sim. A panel command
     * still gets one normal sim tick so it is validated and recorded.
     * A co-op run goes on for the others whatever is open here. */
    FrameInput coop_input = { 0 };
    if (in_coop) {
        if (playing) coop_input = app->opt->bot ? demo_bot_input(&app->g->curr, app->frames) : platform_gather_input(&app->input);
        coop_input.command     = app->clicked.command;
        coop_input.command_arg = app->clicked.arg;
        if (app->clicked.command == CMD_AETHRAN_CAST)
            memcpy(coop_input.aethran_source, app->hud.aethran_text, sizeof coop_input.aethran_source);
    }
    CoopEvent coop_event = coop_update(app->coop, app->g, app_coop_seconds(app), &coop_input);
    if (coop_event == COOP_NOTHING) coop_event = app->unseen_event;
    app->unseen_event = COOP_NOTHING;
    if (coop_event == COOP_RUN_STARTED) {
        in_coop = app->has_run = true;
        playing = true;
        app->summary_shown = false;
        app->profile_recorded = false;
        snprintf(app->menu.settings.lobby_code, sizeof app->menu.settings.lobby_code, "%s", app->online->code);   /* the way back after a crash */
        settings_save(&app->menu.settings, app->settings_file);
        snprintf(app->status, sizeof app->status, "Lobby %s", app->online->code);
        resume_play(&app->hud, &app->input);
        menu_open(&app->menu, MENU_HIDDEN);
    } else if (in_coop) {
        app->hud.aethran_energy = app->g->curr.player.aethran_energy;
        if (grimoire_observe(&app->book, &app->g->curr)) {
            legacy_book_save(&app->book, app->book_file);
            menu_set_legacy_book(&app->menu, &app->book);
        }
        bool won = app->g->curr.player.campaign_won != 0, all_fallen = !sim_party_alive(&app->g->curr);
        if (!app->summary_shown && !app->online->catching_up && (won || all_fallen || coop_event == COOP_RUN_LOST)) {
            app->summary_shown = true;
            record_profile(&app->profile, app->profile_file, &app->book, app->book_file, &app->menu, &app->g->curr, won, all_fallen, &app->profile_recorded);
            if (coop_event == COOP_RUN_LOST) menu_note(&app->menu, app->online->message);
            coop_disconnect(app->coop);
            menu_show_summary(&app->menu, &app->g->curr, NULL, all_fallen);
        }
    } else if (playing) {
        FrameInput frame = app->opt->demo_dir || app->opt->bot ? demo_bot_input(&app->g->curr, app->frames) : platform_gather_input(&app->input);
        if (app->opt->spell_dir) {   /* a warm-up first, while shaders and textures settle */
            u32 af = app->frames < SPELL_WARMUP ? 0 : app->frames - SPELL_WARMUP;
            static int set_act = -1;   /* by act, not by an exact frame: a paused frame never skips one */
            if (app->frames >= SPELL_WARMUP && (int)(af / SPELL_ACT_FRAMES) != set_act && af / SPELL_ACT_FRAMES < (u32)SPELL_SHOT_COUNT) {
                set_act = (int)(af / SPELL_ACT_FRAMES);
                spell_act_setup(&app->g->curr, set_act);
                app->g->prev = app->g->curr;
            }
            frame = app->frames < SPELL_WARMUP ? (FrameInput){ 0 } : spell_bot_input(&app->g->curr, af % SPELL_ACT_FRAMES);
        }
        if (app->opt->dread_dir) {
            frame = (FrameInput){ 0 };
            if (!dread_act_run(&app->g->curr, app->opt->dread_first, app->frames < BOSS_WARMUP, &frame)) return false;
        }
        if (app->opt->boss_dir) {
            frame = (FrameInput){ 0 };
            if (!boss_act_run(&app->g->curr, app->opt->boss_move, app->frames < BOSS_WARMUP)) return false;
        }
        frame.command     = app->clicked.command;   /* click from last frame's panel */
        frame.command_arg = app->clicked.arg;
        if (frame.command == CMD_AETHRAN_CAST)
            memcpy(frame.aethran_source, app->hud.aethran_text, sizeof frame.aethran_source);
        /* a hit-stop holds the wall clock, never a tick's input (feel.h) */
        game_advance(app->g, GetFrameTime() * renderer_time_scale(app->renderer), &frame);
        app->hud.aethran_energy = app->g->curr.player.aethran_energy;
        if (app->g->mode == GAME_MODE_LIVE && !app->g->curr.debug_unlocks && grimoire_observe(&app->book, &app->g->curr)) {
            legacy_book_save(&app->book, app->book_file);   /* a new entry survives a crash or Alt+F4 */
            menu_set_legacy_book(&app->menu, &app->book);
        }
        if (app->g->mode == GAME_MODE_LIVE && sim_player(&app->g->curr)->health <= 0 && !app->summary_shown) {
            app->summary_shown = true;
            record_profile(&app->profile, app->profile_file, &app->book, app->book_file, &app->menu, &app->g->curr, false, true, &app->profile_recorded);
            menu_show_summary(&app->menu, &app->g->curr, &app->g->replay, true);
        } else if (app->g->mode == GAME_MODE_LIVE && app->g->curr.player.campaign_won && !app->summary_shown) {
            app->summary_shown = true;
            if (!app->g->curr.debug_unlocks && app->campaign.active && app->campaign.seed == app->g->curr.seed && app->campaign.stage == app->g->curr.campaign_stage &&
                app->campaign.stage + 1u < CAMPAIGN_STAGE_COUNT) {
                app->campaign.stage++;
                campaign_save(&app->campaign, app->campaign_file);
            }
            record_profile(&app->profile, app->profile_file, &app->book, app->book_file, &app->menu, &app->g->curr, true, false, &app->profile_recorded);
            menu_show_summary(&app->menu, &app->g->curr, &app->g->replay, false);
        }
    } else if (app->clicked.command != CMD_NONE && app->has_run && app->g->mode == GAME_MODE_LIVE) {
        FrameInput frame = { 0 };
        frame.command = app->clicked.command;
        frame.command_arg = app->clicked.arg;
        if (frame.command == CMD_AETHRAN_CAST)
            memcpy(frame.aethran_source, app->hud.aethran_text, sizeof frame.aethran_source);
        game_advance( app->g, 1.0 / SIM_TICK_RATE, &frame);
        app->hud.aethran_energy = app->g->curr.player.aethran_energy;
    }

    /* sound follows what is on screen: the hearth in the menus, the
     * run's place (and its fights) behind the pause screen */
    /* (an open panel, altar or character, keeps the run's place) */
    AudioScene scene = !app->has_run || (!playing && app->menu.screen != MENU_HIDDEN && !menu_over_scene(&app->menu)) ? AUDIO_SCENE_MENU
                     : app->g->curr.dungeon.active ? AUDIO_SCENE_CRYPT : AUDIO_SCENE_FOREST;
    frame_clock_end_of(FRAME_SIM);
    audio_set_volume(app->audio, app->menu.settings.volume_master, app->menu.settings.volume_music, app->menu.settings.volume_effects, app->menu.settings.volume_voice);
    audio_update(app->audio, scene == AUDIO_SCENE_MENU ? NULL : &app->g->curr, scene, !playing && !(in_coop && !app->summary_shown), GetFrameTime());
    frame_clock_end_of(FRAME_SOUND);

    BeginDrawing();
    app->clicked = (UiCommand){ CMD_NONE, 0 };
    if (app->has_run && (playing || app->hud.show_character_panel || app->hud.show_altar || app->hud.show_craft || app->hud.show_aethran || app->hud.show_npc || menu_over_scene(&app->menu))) {
        UiCommand cmd = render_frame(app->renderer, app->g, &app->hud);
        if (playing || app->hud.show_character_panel || app->hud.show_altar || app->hud.show_craft || app->hud.show_npc) app->clicked = cmd;
        if (app->menu.screen == MENU_HIDDEN && !app->hud.picture) grimoire_draw_toasts(&app->renderer->ui);
        if (app->g->curr.debug_unlocks && app->g->mode == GAME_MODE_LIVE && !app->hud.picture) {   /* never mistaken for a real run */
            const char *tag = app->g->curr.debug_invincible ? "DEBUG RUN - everything unlocked, not saved - INVINCIBLE"
                                                            : "DEBUG RUN - everything unlocked, not saved";
            const int s = ui_scale(), fs = 7 * s, x = GetScreenWidth() - ui_label_width(tag, fs) - 10 * s;
            if (!app->hud.show_help) ui_label(tag, x, 8 * s, fs, (Color){ 236, 150, 70, 255 });
            const char *keys[] = {
                "Ctrl+I  invincible", "Ctrl+L  elites", "Ctrl+7  Wyrm", "Ctrl+8  Crypt Lord", "Ctrl+9  Hollow King", "Ctrl+0  clear",
                "Ctrl+Shift+7  Rot Mother", "Ctrl+Shift+8  Storm Crone", "Ctrl+Shift+9  Elder Troll",
                TextFormat("Ctrl+Shift+0  world stage (%u)", (unsigned)sim_world_stage(&app->g->curr)),
            };
            const int n = !app->hud.show_help ? 0 : (int)(sizeof keys / sizeof keys[0]), row = fs + 3 * s, top = 150 * s;
            if (n > 0) DrawRectangle(7 * s, top - 3 * s, 130 * s, n * row + 4 * s, ColorAlpha(BLACK, 0.6f));
            for (int i = 0; i < n; ++i) ui_label(keys[i], 10 * s, top + i * row, fs, (Color){ 236, 150, 70, 255 });
        }
    } else {
        ClearBackground(BLACK);
        renderer_prepare(app->renderer, app->hud.voxels);
    }
    MenuRun run = {
        .sim = app->has_run ? &app->g->curr : NULL,
        .live = app->has_run && app->g->mode == GAME_MODE_LIVE,
        .can_continue = app->has_run && !in_coop && sim_player(&app->g->curr)->health > 0,
        .online = in_coop,
        .coop = app->online,
    };
    MenuAction action = menu_frame(&app->menu, &app->renderer->ui, &run);
    if (action == MENU_DO_NOTHING && !in_coop && (app->opt->host_address || app->opt->join_address)) action = coop_autopilot(app->opt, &app->menu, app->online);
    if (app->menu.sound == MENU_SOUND_MOVE)  audio_ui(app->audio, UI_SOUND_MOVE);
    if (app->menu.sound == MENU_SOUND_CLICK) audio_ui(app->audio, UI_SOUND_CLICK);
    if (app->menu.sound == MENU_SOUND_BACK)  audio_ui(app->audio, UI_SOUND_BACK);
    {   /* the altar: opening, closing, and what the circle puzzle did this frame */
        static bool altar_was_open = false;
        if (app->hud.show_altar != altar_was_open) audio_altar(app->audio, app->hud.show_altar ? ALTAR_SOUND_OPEN : ALTAR_SOUND_CLOSE, 0);
        altar_was_open = app->hud.show_altar;
        int variant;
        for (AltarSound sfx; (sfx = ui_altar_take_sound(&variant)) != ALTAR_SOUND_NONE;) audio_altar(app->audio, sfx, variant);
    }
    if (app->menu.settings.film_grain) postfx_grain(app->renderer->postfx, FILM_GRAIN_STRENGTH);
    frame_clock_end_of(FRAME_HUD);
    EndDrawing();
    frame_clock_end_of(FRAME_PRESENT);

    switch (action) {
    case MENU_DO_NOTHING: break;
    case MENU_DO_CONTINUE:
        if (app->has_run) {
            resume_play(&app->hud, &app->input);
            menu_open(&app->menu, MENU_HIDDEN);
        } else if (app->campaign.active) {
            game_start_live_stage(app->g, app->campaign.seed, (CampaignStage)app->campaign.stage);
            app->has_run = true; app->summary_shown = false; app->profile_recorded = false;
            resume_play(&app->hud, &app->input); menu_open(&app->menu, MENU_HIDDEN);
        }
        break;
    case MENU_DO_NEW_RUN:
    case MENU_DO_START_SEED:
    case MENU_DO_RESTART: {
        u64 seed = action == MENU_DO_NEW_RUN ? fresh_seed()
                 : action == MENU_DO_START_SEED ? app->menu.chosen_seed : app->g->curr.seed;
        if (action == MENU_DO_NEW_RUN) {
            app->campaign = (Campaign){ seed, CAMPAIGN_STAGE_CRYPT, true };
            campaign_save(&app->campaign, app->campaign_file);
            menu_set_campaign_available(&app->menu, true);
        }
        game_start_live_stage(app->g, seed, action == MENU_DO_NEW_RUN ? CAMPAIGN_STAGE_CRYPT : (CampaignStage)app->g->curr.campaign_stage);
        app->has_run = true;
        app->summary_shown = false;
        app->profile_recorded = false;
        resume_play(&app->hud, &app->input);
        app->status[0] = 0;
        menu_open(&app->menu, MENU_HIDDEN);
        /* a new story starts with the intro; Restart is for retries */
        if (action != MENU_DO_RESTART && app->menu.settings.story_intro && !app->opt->shot_at) app->intro = intro_create(app->renderer, app->g, app->menu.settings.voxels);
        break;
    }
    case MENU_DO_SAVE_REPLAY:
        if (app->has_run && app->g->mode == GAME_MODE_LIVE) {
            save_replay(app->g, app->last_saved, sizeof app->last_saved, app->status, sizeof app->status);
            menu_note(&app->menu, app->status);
        }
        break;
    case MENU_DO_WATCH_REPLAY:
        if (load_into_playback(app->g, app->menu.chosen_replay, app->status, sizeof app->status)) {
            app->has_run = true;
            app->summary_shown = true;   /* a replay never shows the death summary */
            resume_play(&app->hud, &app->input);
            menu_open(&app->menu, MENU_HIDDEN);
        } else {
            menu_note(&app->menu, app->status);
        }
        break;
    case MENU_DO_CONNECT:
        settings_save(&app->menu.settings, app->settings_file);
        game_load_quests(app->g);   /* the server compares them; a co-op run does not read them again */
        coop_connect(app->coop, app->menu.settings.server, app->menu.settings.player_name);
        break;
    case MENU_DO_DISCONNECT:      coop_disconnect(app->coop); break;
    case MENU_DO_REFRESH_LOBBIES: coop_refresh(app->coop); break;
    case MENU_DO_CREATE_LOBBY:    coop_create_lobby(app->coop, (u32)app->menu.lobby_players + 2u, app->menu.lobby_open); break;
    case MENU_DO_JOIN_LOBBY:      coop_join_lobby(app->coop, app->menu.settings.lobby_code); break;
    case MENU_DO_LEAVE_LOBBY:     coop_leave_lobby(app->coop); break;
    case MENU_DO_TOGGLE_READY:    coop_set_ready(app->coop, !app->online->seats[app->online->seat].ready); break;
    case MENU_DO_START_LOBBY:     coop_start_run(app->coop); break;
    case MENU_DO_END_RUN:
        if (in_coop) {
            record_profile(&app->profile, app->profile_file, &app->book, app->book_file, &app->menu, &app->g->curr,
                           app->g->curr.player.campaign_won, sim_player(&app->g->curr)->health <= 0, &app->profile_recorded);
            app->summary_shown = true;
            coop_disconnect(app->coop);
            menu_show_summary(&app->menu, &app->g->curr, NULL, false);
            break;
        }
        if (app->has_run && app->g->mode == GAME_MODE_LIVE) {
            record_profile(&app->profile, app->profile_file, &app->book, app->book_file, &app->menu, &app->g->curr,
                            app->g->curr.player.campaign_won, sim_player(&app->g->curr)->health <= 0, &app->profile_recorded);
            menu_show_summary(&app->menu, &app->g->curr, &app->g->replay, false);
        }
        else menu_open(&app->menu, MENU_MAIN);
        break;
    case MENU_DO_QUIT: return false;
    case MENU_DO_APPLY_SETTINGS:
        apply_settings(&app->menu.settings, &app->hud, &app->input);
        cursor_state = -1;
        settings_save(&app->menu.settings, app->settings_file);
        break;
    }

    /* a co-op run ends with its summary: there is no going back to it from the main menu */
    if (app->has_run && app->g->mode == GAME_MODE_ONLINE && app->online->place != COOP_RUN && app->menu.screen == MENU_MAIN) app->has_run = false;

    if (app->opt->shot_at && app->has_run && app->frames < 119 && !app->g->curr.dungeon.active) {
        app->hud.show_help = false;
        /* dev only: never part of a recorded run's outcome */
        Entity *me = &app->g->curr.entities[app->g->curr.player.entity_index];
        me->pos.x = (fx)lroundf(app->opt->shot_x * FX_ONE);
        me->pos.z = (fx)lroundf(app->opt->shot_z * FX_ONE);
        me->pos.y = sim_ground_at(&app->g->curr, me->pos.x, me->pos.z);
        plots_deck(app->g->curr.world_seed, me->pos.x, me->pos.z, &me->pos.y);
        app->g->curr.camera_yaw = (Angle)lroundf(app->opt->shot_yaw / 360.0f * (float)ANGLE_FULL_TURN);
        if (app->opt->day_dir) app->g->curr.camera_pitch = (i16)(ANGLE_FULL_TURN / 60);   /* some sky, too */
        app->g->prev = app->g->curr;
    }
    if (app->opt->shot_path && (!app->opt->shot_after || app->has_run) && ++app->frames == (app->opt->shot_after ? (u32)app->opt->shot_after : 120u)) {
        TakeScreenshot(app->opt->shot_path);
        return false;
    }
    if (app->opt->day_dir && app->has_run) {   /* two seconds for the land to come up, then two frames an hour */
        static const float HOURS[] = { 7.0f, 9.0f, 12.0f, 16.0f, 18.0f, 19.5f, 20.5f, 23.0f, 3.0f, 5.5f };
        const u32 f = app->frames++, n = f < 120u ? 0u : (f - 120u) / 2u;
        if (n >= sizeof HOURS / sizeof HOURS[0]) return false;
        if (f >= 120u && f % 2u) TakeScreenshot(TextFormat("%s/h%04d.png", app->opt->day_dir, (int)(HOURS[n] * 100.0f)));
        app->hud.light_hour = HOURS[f >= 120u && f % 2u && n + 1u < sizeof HOURS / sizeof HOURS[0] ? n + 1u : n];
        app->hud.picture = true;
    }
    if (app->opt->spell_dir) {   /* frames of each act, from just before the cast */
        u32 af = app->frames < SPELL_WARMUP ? 0 : app->frames - SPELL_WARMUP;
        u32 act = af / SPELL_ACT_FRAMES, f = app->frames < SPELL_WARMUP ? 0 : af % SPELL_ACT_FRAMES;
        static Image held[45];   /* kept in memory during an act so the frame rate holds */
        ++app->frames;
        if (act >= (u32)SPELL_SHOT_COUNT) return false;
        if (f >= 44 && f < 44 + 135 && (f - 44) % 3 == 0) held[(f - 44) / 3] = LoadImageFromScreen();
        if (f == 44 + 135) for (int k = 0; k < 45; ++k) {
            ExportImage(held[k], TextFormat("%s/s%d_%03d.png", app->opt->spell_dir, (int)act, k));
            UnloadImage(held[k]);
        }
    }
    if (app->opt->boss_dir && ++app->frames > BOSS_WARMUP && boss_act.move && app->g->curr.tick >= boss_act.next) {
        boss_act.next = app->g->curr.tick + BOSS_SHOT_EVERY;
        TakeScreenshot(TextFormat("%s/m%02d_%03u.png", app->opt->boss_dir, boss_act.move, app->g->curr.tick - boss_act.from));
    }
    if (app->opt->dread_dir && ++app->frames > BOSS_WARMUP && dread_act.act >= 0 && app->g->curr.tick >= dread_act.next) {
        dread_act.next = app->g->curr.tick + DREAD_SHOT_EVERY;
        TakeScreenshot(TextFormat("%s/d%d_%03u.png", app->opt->dread_dir, dread_act.act, app->g->curr.tick - dread_act.from));
    }
    if (app->opt->demo_dir) {   /* bursts of frames after the first hits; quits after a minute */
        static int burst = 0, burst_frame = -1, cooldown = 0, saved = 0;
        ++app->frames;
        if (cooldown > 0) --cooldown;
        if (burst_frame < 0 && cooldown == 0 && burst < 6 && app->frames > 60 && demo_big_moment(&app->g->curr)) burst_frame = 0;
        static Image held[45];   /* kept in memory during a burst so the frame rate holds */
        if (burst_frame >= 0) {
            held[burst_frame] = LoadImageFromScreen();
            ++saved;
            if (++burst_frame >= 45) {
                for (int k = 0; k < 45; ++k) {
                    ImageResize(&held[k], held[k].width / 2, held[k].height / 2);
                    ExportImage(held[k], TextFormat("%s/b%d_%03d.png", app->opt->demo_dir, burst, k));
                    UnloadImage(held[k]);
                }
                burst_frame = -1; ++burst; cooldown = 90;
            }
        }
        if (burst >= 6 || app->frames > 60u * 90u) return false;
    }
    return true;
}

#ifdef __EMSCRIPTEN__
static void web_unseen_frame(void *arg)
{
    App *app = arg;
    CoopEvent event = coop_update(app->coop, app->g, app_coop_seconds(app), &(FrameInput){ 0 });
    if (event != COOP_NOTHING) app->unseen_event = event;
}

static void web_frame(void *app)
{
    static bool shown;
    app_frame(app);   /* there is no closing a web page from within */
    web_frame_drawn();
    if (!shown) { shown = true; web_ready(); }
}
#endif

static int run_windowed(const Options *opt)
{
    static App app;
    if (!app_open(&app, opt)) return 1;
#ifdef __EMSCRIPTEN__
    web_run_unseen(web_unseen_frame, &app);
    emscripten_set_main_loop_arg(web_frame, &app, 0, true);   /* the browser calls; this never returns */
#endif
    while (!WindowShouldClose() && app_frame(&app)) {}
    app_close(&app);
    return 0;
}

int main(int argc, char **argv)
{
    static Options opt;   /* static: in a browser the game outlives main */
    if (!parse_options(argc, argv, &opt)) {
        print_usage();
        return 2;
    }
    if (opt.verify_path) return run_verify(opt.verify_path);
    if (opt.quest_path) return run_check_quests(opt.quest_path);
    if (opt.bench_view) return view_bench_run(opt.seed_given ? opt.seed : 12345u, opt.threads);
    if (opt.bench) return stream_bench_run(opt.seed_given ? opt.seed : 12345u, opt.threads);
    return run_windowed(&opt);
}
