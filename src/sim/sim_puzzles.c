/* sim_puzzles.c - the rules of the puzzles (puzzle.h says where they stand).
 *
 * The puzzle near the mage wakes: its stones become entities, so spells aim
 * at them, bolts burst on them and nobody walks through them. A blow or the
 * interact button "touches" a stone, and what that does is all there is to a
 * puzzle. Every kind can be solved with the two spells a new mage knows,
 * except that one of the seals asks for an element from the altar.
 *
 * Walking away puts a puzzle back as it was; a solved one stays solved. A
 * wrong answer calls something out of the forest and asks something new.
 */
#include "sim_internal.h"
#include "ladder.h"
#include "../world/world.h"

#include <string.h>

#define WAKE_RADIUS        FX_INT(48)
#define SLEEP_RADIUS       FX_INT(62)
#define HANDOVER_RADIUS    FX_INT(20)   /* past this from the one awake, a nearer one may take over */
#define LOOK_TICKS         20u          /* how often to look for a puzzle nearby */
#define FIGHT_RADIUS       FX_INT(14)   /* the stones do not answer with a fight this close */
#define HEARING_RADIUS     FX_INT(14)   /* chant: they only sing to somebody */
#define INTERACT_REACH     FX_RATIO(17, 10)   /* from the mage's edge to the stone's */

#define STONE_HEIGHT       FX_RATIO(16, 10)
#define STONE_REST_TICKS   20u          /* one cast counts once, whatever it splits into */

#define SONG_LEAD_TICKS    40u
#define SONG_NOTE_TICKS    36u
#define SONG_LIT_TICKS     26u
#define SONG_PATIENCE      600u         /* nobody strikes a stone: they sing it again */
#define SEAL_BURN_TICKS    900u
#define CHANT_LOCK_TICKS   180u
#define RIDDLE_LOCK_TICKS  240u

#define REWARD_GOLD        90u
#define REWARD_GOLD_YEAR   15u

/* ---------------------------------------------------------------- records */

static bool same_site(const PuzzleSite *a, const PuzzleSite *b)
{
    return a->kind == b->kind && a->place == b->place && a->cell_x == b->cell_x && a->cell_z == b->cell_z;
}

bool sim_puzzle_solved(const SimState *sim, const PuzzleSite *site)
{
    u32 n = PG_MIN(sim->puzzle.solved_count, (u32)SIM_MAX_PUZZLE_RECORDS);
    for (u32 i = 0; i < n; ++i) {
        const PuzzleRecord *r = &sim->puzzle.records[i];
        if (r->place == site->place && r->cell_x == site->cell_x && r->cell_z == site->cell_z) return true;
    }
    return false;
}

/* ------------------------------------------------------- waking, sleeping */

static fx distance_to(const SimState *sim, const PuzzleSite *site)
{
    return sim_party_distance(sim, v3fx(site->x, 0, site->z));
}

/* The nearest puzzle to the first mage who has one in reach. */
static bool find_near(const SimState *sim, PuzzleSite *out)
{
    bool any = sim_party_alive(sim);
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        if (any && !sim_seat_alive(sim, seat)) continue;
        Vec3fx at = sim_seat_entity(sim, seat)->pos;
        if (puzzle_nearest(sim->world_seed, at.x, at.z, WAKE_RADIUS, out)) return true;
    }
    return false;
}

/* Forgets the puzzle that is awake, but not what was solved. */
static void send_to_sleep(SimState *sim)
{
    PuzzleState *p = &sim->puzzle;
    for (u32 i = 0; i < sim->entity_count; ++i)
        if (sim->entities[i].kind == ENTITY_PUZZLE) sim->entities[i].flags |= ENTITY_FLAG_REMOVE;
    p->site = (PuzzleSite){ 0 };
    p->solved = p->count = p->phase = p->round = p->step = p->asleep = 0;
    p->clock = 0;
    memset(p->piece, 0, sizeof p->piece);
    memset(p->rest, 0, sizeof p->rest);
    memset(p->glow, 0, sizeof p->glow);
}

static void wake(SimState *sim, const PuzzleSite *site)
{
    PuzzleState *p = &sim->puzzle;
    PuzzleLayout l;
    puzzle_layout(site, &l);
    if (sim->entity_count + l.count > SIM_MAX_ENTITIES) return;   /* no room now, try again soon */

    p->site   = *site;
    p->solved = sim_puzzle_solved(sim, site);
    p->count  = (u8)l.count;
    p->phase  = site->kind == PUZZLE_CHANT && !p->solved ? PUZZLE_PHASE_QUIET : PUZZLE_PHASE_OPEN;
    for (u32 i = 0; i < l.count; ++i) {
        const PuzzlePiece *piece = &l.piece[i];
        p->piece[i] = p->solved ? piece->goal : piece->start;
        Entity *e = sim_spawn_entity(sim, ENTITY_PUZZLE, v3fx(piece->x, sim_ground_at(sim, piece->x, piece->z), piece->z));
        e->flags    = ENTITY_FLAG_SOLID | ENTITY_FLAG_STATIC | ENTITY_FLAG_DAMAGEABLE;
        e->radius   = puzzle_piece_radius((PuzzlePieceKind)piece->kind);
        e->height   = STONE_HEIGHT;
        e->yaw      = piece->yaw;
        e->health   = e->max_health = 1;
        e->owner_id = i;
    }
}

static void look_around(SimState *sim)
{
    PuzzleState *p = &sim->puzzle;
    fx away = 0;
    if (p->site.kind != PUZZLE_NONE) {
        away = distance_to(sim, &p->site);
        if (away <= HANDOVER_RADIUS) return;
        if (away > SLEEP_RADIUS) send_to_sleep(sim);
    }
    PuzzleSite near;
    if (!find_near(sim, &near)) return;
    if (p->site.kind != PUZZLE_NONE) {
        if (same_site(&near, &p->site)) return;
        send_to_sleep(sim);
    }
    wake(sim, &near);
}

/* ------------------------------------------------------ solved, and wrong */

static void push(SimState *sim, PuzzleEvent what, u32 piece, Vec3fx at)
{
    sim_push_event_flags(sim, SIM_EVENT_PUZZLE, at, sim->puzzle.site.kind, (u16)((u32)what | piece << 8));
}

static Vec3fx centre_of(const SimState *sim)
{
    const PuzzleSite *s = &sim->puzzle.site;
    return v3fx(s->x, sim_ground_at(sim, s->x, s->z), s->z);
}

static void solve(SimState *sim)
{
    PuzzleState *p = &sim->puzzle;
    PuzzleLayout l;
    puzzle_layout(&p->site, &l);
    p->solved = 1;
    p->phase  = PUZZLE_PHASE_OPEN;
    p->clock  = 0;
    for (u32 i = 0; i < p->count; ++i) { p->piece[i] = l.piece[i].goal; p->glow[i] = 0; }
    p->records[p->solved_count++ % SIM_MAX_PUZZLE_RECORDS] = (PuzzleRecord){ p->site.place, p->site.cell_x, p->site.cell_z };

    /* what the stones kept lies on the mage's side of the middle */
    Vec3fx centre = centre_of(sim);
    Vec3fx way = v3fx_normalize_xz(v3fx(sim_player(sim)->pos.x - centre.x, 0, sim_player(sim)->pos.z - centre.z));
    Vec3fx at = v3fx_add(centre, v3fx_scale(way, FX_INT(2)));
    push(sim, PUZZLE_EVENT_SOLVED, 0, centre);
    u32 gold = (REWARD_GOLD + REWARD_GOLD_YEAR * age_years_lived(sim->tick)) * ladder_gold_percent(sim->world_stage) / 100;
    sim_share_gold(sim, centre, gold);
    sim_drop_loot_min(sim, at, 100, RARITY_BLUE);
    sim_drop_spell_rune(sim, at, 100);
}

/* Something in the forest heard that. */
static void wrong(SimState *sim, u32 piece, u32 lock_ticks)
{
    PuzzleState *p = &sim->puzzle;
    Vec3fx centre = centre_of(sim);
    p->attempt++;
    p->phase = PUZZLE_PHASE_LOCKED;
    p->clock = lock_ticks;
    p->round = p->step = 0;
    push(sim, PUZZLE_EVENT_WRONG, piece, centre);
    for (int i = 0; i < 2; ++i) {
        Vec3fx at = v3fx_add(centre, v3fx_scale(sim_forward((Angle)rng_range(&sim->spawn_rng, 0, ANGLE_FULL_TURN - 1)), FX_INT(11)));
        world_resolve_circle(sim->world_seed, &at, NULL, FX_ONE);
        Entity *m = sim_spawn_mob(sim, MOB_GHOUL, TEAM_MONSTER, at);
        if (!m) return;
        m->target_id = sim_player(sim)->id;
        m->ai_state  = AI_CHASE;
        m->yaw       = angle_from_xz(sim_player(sim)->pos.x - at.x, sim_player(sim)->pos.z - at.z);
    }
}

/* -------------------------------------------------------------- the kinds */

static bool all_lit(const PuzzleState *p)
{
    for (u32 i = 0; i < p->count; ++i) if (!p->piece[i]) return false;
    return true;
}

static void touch_bowl(SimState *sim, u32 i)
{
    PuzzleState *p = &sim->puzzle;
    u32 n = p->count;
    p->piece[i] ^= 1u;
    p->piece[(i + 1) % n] ^= 1u;
    p->piece[(i + n - 1) % n] ^= 1u;
    if (all_lit(p)) solve(sim);
}

static void touch_mirror(SimState *sim, u32 i)
{
    PuzzleState *p = &sim->puzzle;
    PuzzleLayout l;
    PuzzleBeam beam;
    puzzle_layout(&p->site, &l);
    p->piece[i] = (u8)((p->piece[i] + 1) & 3);
    if (puzzle_beam(&l, p->piece, &beam)) solve(sim);
}

static void start_song(SimState *sim)
{
    PuzzleState *p = &sim->puzzle;
    p->phase = PUZZLE_PHASE_SONG;
    p->step  = 0;
    p->clock = SONG_LEAD_TICKS + (PUZZLE_CHANT_FIRST + p->round) * SONG_NOTE_TICKS;
    memset(p->piece, 0, sizeof p->piece);
    memset(p->glow, 0, sizeof p->glow);
}

static void sing(SimState *sim, u32 stone, u16 ticks, Vec3fx at)
{
    sim->puzzle.piece[stone] = 1;
    sim->puzzle.glow[stone]  = ticks;
    push(sim, PUZZLE_EVENT_NOTE, stone, at);
}

static void touch_singer(SimState *sim, u32 i, Vec3fx at)
{
    PuzzleState *p = &sim->puzzle;
    u8 notes[PUZZLE_CHANT_MAX];
    if (p->phase != PUZZLE_PHASE_OPEN) return;
    puzzle_chant_notes(&p->site, p->attempt, notes);
    sing(sim, i, STONE_REST_TICKS, at);
    if (notes[p->step] != i) { wrong(sim, i, CHANT_LOCK_TICKS); return; }
    p->step++;
    p->clock = SONG_PATIENCE;
    if (p->step < PUZZLE_CHANT_FIRST + p->round) return;
    p->round++;
    if (p->round == PUZZLE_CHANT_ROUNDS) { solve(sim); return; }
    push(sim, PUZZLE_EVENT_ROUND, i, centre_of(sim));
    start_song(sim);
}

static void touch_answer(SimState *sim, u32 i)
{
    PuzzleState *p = &sim->puzzle;
    u8 answers[PUZZLE_ANSWERS];
    puzzle_riddle(&p->site, p->attempt, quest_book()->riddle_count, answers);
    if (answers[i] == 0) solve(sim);
    else wrong(sim, i, RIDDLE_LOCK_TICKS);
}

/* A spell hit stone `i`, or a hand touched it (type DAMAGE_TYPE_COUNT). */
static void touch(SimState *sim, u32 i, Vec3fx at, u32 type)
{
    PuzzleState *p = &sim->puzzle;
    if (p->solved || p->asleep || p->phase == PUZZLE_PHASE_LOCKED || p->rest[i] || !sim_player_alive(sim)) return;
    p->rest[i] = STONE_REST_TICKS;

    switch ((PuzzleKind)p->site.kind) {
    case PUZZLE_BRAZIERS:
        push(sim, PUZZLE_EVENT_TOUCH, i, at);
        touch_bowl(sim, i);
        break;
    case PUZZLE_MIRRORS: {
        PuzzleLayout l;
        puzzle_layout(&p->site, &l);
        if (l.piece[i].kind != PIECE_MIRROR) break;
        push(sim, PUZZLE_EVENT_TOUCH, i, at);
        touch_mirror(sim, i);
        break;
    }
    case PUZZLE_SEALS: {
        PuzzleLayout l;
        puzzle_layout(&p->site, &l);
        if (type != l.piece[i].element) { push(sim, PUZZLE_EVENT_DEAF, i, at); break; }
        push(sim, PUZZLE_EVENT_TOUCH, i, at);
        p->piece[i] = 1;
        p->glow[i]  = SEAL_BURN_TICKS;
        if (all_lit(p)) solve(sim);
        break;
    }
    case PUZZLE_CHANT:
        if (i < 4) touch_singer(sim, i, at);
        else if (p->phase != PUZZLE_PHASE_SONG) start_song(sim);   /* the heart: once more */
        break;
    case PUZZLE_RIDDLE:
        if (i < PUZZLE_ANSWERS) touch_answer(sim, i);
        break;
    case PUZZLE_NONE:
    case PUZZLE_KIND_COUNT:
        break;
    }
}

void sim_puzzle_hit(SimState *sim, Entity *stone, Hit hit)
{
    if (hit.team != TEAM_PLAYER || (hit.flags & HIT_BURN) || stone->owner_id >= sim->puzzle.count) return;
    /* aftermath only counts for the seals, where any fire is fire */
    if ((hit.flags & (HIT_SECONDARY | HIT_LINGERING)) && sim->puzzle.site.kind != PUZZLE_SEALS) return;
    touch(sim, stone->owner_id, stone->pos, hit.type);
}

int sim_puzzle_in_reach(const SimState *sim)
{
    const PuzzleState *p = &sim->puzzle;
    if (p->site.kind == PUZZLE_NONE || p->site.kind == PUZZLE_SEALS || p->solved || !sim_player_alive(sim)) return -1;
    const Entity *mage = sim_player(sim);
    fx best = INTERACT_REACH;
    int found = -1;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind != ENTITY_PUZZLE || (e->flags & ENTITY_FLAG_REMOVE)) continue;
        fx gap = sim_distance_xz(e->pos, mage->pos) - e->radius - mage->radius;
        if (gap <= best) { best = gap; found = (int)e->owner_id; }
    }
    return found;
}

/* ------------------------------------------------------------------- tick */

static bool fight_nearby(const SimState *sim)
{
    Vec3fx centre = v3fx(sim->puzzle.site.x, 0, sim->puzzle.site.z);
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind == ENTITY_MOB && e->team == TEAM_MONSTER && e->ai_state != AI_IDLE && sim_is_alive_target(e)
            && sim_distance_xz(e->pos, centre) < FIGHT_RADIUS) return true;
    }
    return false;
}

static Vec3fx stone_pos(const SimState *sim, u32 piece)
{
    for (u32 i = 0; i < sim->entity_count; ++i)
        if (sim->entities[i].kind == ENTITY_PUZZLE && sim->entities[i].owner_id == piece) return sim->entities[i].pos;
    return centre_of(sim);
}

static void run_song(SimState *sim)
{
    PuzzleState *p = &sim->puzzle;
    u32 length = PUZZLE_CHANT_FIRST + p->round;
    u32 sung = length * SONG_NOTE_TICKS;
    if (p->clock <= sung && p->clock > 0 && (sung - p->clock) % SONG_NOTE_TICKS == 0) {
        u8 notes[PUZZLE_CHANT_MAX];
        puzzle_chant_notes(&p->site, p->attempt, notes);
        u32 stone = notes[(sung - p->clock) / SONG_NOTE_TICKS];
        sing(sim, stone, SONG_LIT_TICKS, stone_pos(sim, stone));
    }
    if (p->clock > 0) { p->clock--; return; }
    p->phase = PUZZLE_PHASE_OPEN;
    p->clock = SONG_PATIENCE;
}

static void run_clock(SimState *sim)
{
    PuzzleState *p = &sim->puzzle;
    bool chant = p->site.kind == PUZZLE_CHANT;
    bool heard = chant && distance_to(sim, &p->site) <= HEARING_RADIUS;
    switch ((PuzzlePhase)p->phase) {
    case PUZZLE_PHASE_QUIET:
        if (heard) start_song(sim);
        break;
    case PUZZLE_PHASE_SONG:
        run_song(sim);
        break;
    case PUZZLE_PHASE_LOCKED:
        if (p->clock > 0 && --p->clock == 0) p->phase = chant ? PUZZLE_PHASE_QUIET : PUZZLE_PHASE_OPEN;
        break;
    case PUZZLE_PHASE_OPEN:
        if (chant && p->clock > 0 && --p->clock == 0) p->phase = PUZZLE_PHASE_QUIET;
        break;
    }
}

static void fade(SimState *sim)
{
    PuzzleState *p = &sim->puzzle;
    for (u32 i = 0; i < p->count; ++i) {
        if (p->rest[i]) p->rest[i]--;
        if (!p->glow[i] || --p->glow[i]) continue;
        p->piece[i] = 0;
        if (p->site.kind == PUZZLE_SEALS) push(sim, PUZZLE_EVENT_FADE, i, stone_pos(sim, i));
    }
}

void sim_update_puzzles(SimState *sim)
{
    PuzzleState *p = &sim->puzzle;
    if (sim->dungeon.active) {
        if (p->site.kind != PUZZLE_NONE) send_to_sleep(sim);
        return;
    }
    if (sim->tick % LOOK_TICKS == 0) look_around(sim);
    if (p->site.kind == PUZZLE_NONE || p->solved) return;

    p->asleep = fight_nearby(sim);
    if (p->asleep && p->phase != PUZZLE_PHASE_LOCKED) {
        /* a song cannot be followed in a fight: it starts over afterwards */
        if (p->phase == PUZZLE_PHASE_SONG) p->phase = PUZZLE_PHASE_QUIET;
        return;
    }
    fade(sim);
    run_clock(sim);
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        sim_select_player(sim, seat);
        if (!(sim->player.pressed_buttons & BUTTON_INTERACT)) continue;
        int i = sim_puzzle_in_reach(sim);
        if (i >= 0) touch(sim, (u32)i, stone_pos(sim, (u32)i), DAMAGE_TYPE_COUNT);
    }
}
