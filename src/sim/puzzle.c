#include "puzzle.h"
#include "altar.h"
#include "stats.h"
#include "../core/hash.h"
#include "../core/rng.h"
#include "../world/world.h"
#include "../world/sites.h"

#include <string.h>

#define RING_RADIUS         FX_RATIO(55, 10)
#define SEAL_RADIUS         FX_INT(5)
#define ANSWER_RADIUS       FX_RATIO(38, 10)
#define RIDDLE_FREE_RADIUS  FX_RATIO(48, 10)   /* no trunk or wall this close to a riddle's centre */
#define RIDDLE_BEARINGS     8
#define ALTAR_GAP           FX_INT(9)
#define ENCOUNTER_GAP       FX_INT(6)
#define MIRROR_TRIES        200

static const char *const KIND_KEYS[PUZZLE_KIND_COUNT] = {
    [PUZZLE_NONE] = "none", [PUZZLE_BRAZIERS] = "braziers", [PUZZLE_CHANT] = "chant",
    [PUZZLE_MIRRORS] = "mirrors", [PUZZLE_SEALS] = "seals", [PUZZLE_RIDDLE] = "riddle",
};

const char *puzzle_kind_key(PuzzleKind kind) { return KIND_KEYS[kind < PUZZLE_KIND_COUNT ? kind : PUZZLE_NONE]; }

static u64 cell_seed(u64 world_seed, const char *stream, i32 cx, i32 cz)
{
    return rng_derive_seed(world_seed, stream) ^ cell_bits(cx, cz);
}

/* ------------------------------------------------------------------ places */

PuzzleSite puzzle_in_arena(u64 world_seed, i32 cx, i32 cz)
{
    PuzzleSite p = { 0 };
    if (world_encounter_candidate(world_seed, cx, cz).kind != WORLD_ENCOUNTER_PUZZLE) return p;
    WorldEncounter w = world_encounter(world_seed, cx, cz);
    if (w.kind != WORLD_ENCOUNTER_PUZZLE) return p;
    p.seed = cell_seed(world_seed, "puzzles", cx, cz);
    Rng r;
    rng_seed(&r, p.seed, 11);
    p.kind = (u8)rng_range(&r, PUZZLE_BRAZIERS, PUZZLE_SEALS);
    p.place = PUZZLE_PLACE_ARENA;
    p.cell_x = cx;
    p.cell_z = cz;
    p.x = w.x;
    p.z = w.z;
    return p;
}

/* Room for a riddle's five stones: free, dry, off the road, and not on top
 * of an altar or a hunting ground. */
static bool riddle_fits(u64 seed, fx x, fx z)
{
    if (world_river_distance(seed, x, z) < WORLD_RIVER_HALF_WIDTH + WORLD_BANK_WIDTH) return false;
    if (world_brook_distance(seed, x, z) < WORLD_BROOK_OUTER + RIDDLE_FREE_RADIUS) return false;
    if (world_road_distance(seed, x, z) < ROAD_HALF_WIDTH + RIDDLE_FREE_RADIUS) return false;
    Altar a;
    if (altar_within(seed, x, z, ALTAR_GAP, &a)) return false;
    i32 ex = world_encounter_coord(x), ez = world_encounter_coord(z);
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            WorldEncounter w = world_encounter_candidate(seed, ex + dx, ez + dz);
            if (w.kind != WORLD_ENCOUNTER_NONE && v3fx_length_xz(v3fx(x - w.x, 0, z - w.z)) < w.radius + ENCOUNTER_GAP) return false;
        }
    return !world_circle_blocked(seed, v3fx(x, 0, z), RIDDLE_FREE_RADIUS);
}

static PuzzleSite search_site(u64 world_seed, i32 cx, i32 cz)
{
    PuzzleSite p = { 0 };
    Site s = world_site(world_seed, cx, cz);
    if (s.kind != SITE_RUIN && !site_is_settlement(&s)) return p;
    u64 seed = cell_seed(world_seed, "riddles", cx, cz);
    Rng r;
    rng_seed(&r, seed, 12);
    Angle first = (Angle)rng_range(&r, 0, ANGLE_FULL_TURN - 1);
    for (fx gap = FX_INT(7); gap <= FX_INT(13); gap += FX_INT(6)) {
        for (i32 k = 0; k < RIDDLE_BEARINGS; ++k) {
            Angle a = (Angle)(first + k * (ANGLE_FULL_TURN / RIDDLE_BEARINGS));
            fx x = s.x + fx_mul(fx_sin(a), s.radius + gap), z = s.z + fx_mul(fx_cos(a), s.radius + gap);
            if (!riddle_fits(world_seed, x, z)) continue;
            p = (PuzzleSite){ PUZZLE_RIDDLE, PUZZLE_PLACE_SITE, cx, cz, x, z, seed };
            return p;
        }
    }
    return p;   /* too thick around these walls: nobody talks here */
}

/* Finding the free spot takes milliseconds where the forest is thick, and the
 * sim and the renderer keep asking for the same few cells: remember them. */
PuzzleSite puzzle_at_site(u64 world_seed, i32 cx, i32 cz)
{
    static PG_TLS struct { u64 seed; i32 cx, cz; bool used; PuzzleSite site; } cache[8][8];
    int row = cz & 7, col = cx & 7;
    if (!cache[row][col].used || cache[row][col].seed != world_seed || cache[row][col].cx != cx || cache[row][col].cz != cz) {
        cache[row][col].site = search_site(world_seed, cx, cz);
        cache[row][col].seed = world_seed;
        cache[row][col].cx = cx;
        cache[row][col].cz = cz;
        cache[row][col].used = true;
    }
    return cache[row][col].site;
}

bool puzzle_nearest(u64 world_seed, fx x, fx z, fx range, PuzzleSite *out)
{
    fx best = range;
    bool found = false;
    i32 ex = world_encounter_coord(x), ez = world_encounter_coord(z);
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            /* the candidate is cheap, the full check is not */
            WorldEncounter w = world_encounter_candidate(world_seed, ex + dx, ez + dz);
            if (w.kind != WORLD_ENCOUNTER_PUZZLE) continue;
            fx d = v3fx_length_xz(v3fx(x - w.x, 0, z - w.z));
            if (d > best) continue;
            PuzzleSite p = puzzle_in_arena(world_seed, ex + dx, ez + dz);
            if (p.kind == PUZZLE_NONE) continue;
            *out = p; best = d; found = true;
        }
    i32 sx = world_site_cell(x), sz = world_site_cell(z);
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            Site s = world_site(world_seed, sx + dx, sz + dz);
            if (s.kind == SITE_NONE) continue;
            if (v3fx_length_xz(v3fx(x - s.x, 0, z - s.z)) > s.radius + FX_INT(13) + best) continue;
            PuzzleSite p = puzzle_at_site(world_seed, sx + dx, sz + dz);
            if (p.kind == PUZZLE_NONE) continue;
            fx d = v3fx_length_xz(v3fx(x - p.x, 0, z - p.z));
            if (d > best) continue;
            *out = p; best = d; found = true;
        }
    return found;
}

/* ----------------------------------------------------------------- layouts */

static PuzzlePiece *add_piece(PuzzleLayout *l, PuzzlePieceKind kind, fx x, fx z, Angle yaw)
{
    PuzzlePiece *p = &l->piece[l->count++];
    *p = (PuzzlePiece){ .kind = (u8)kind, .x = x, .z = z, .yaw = yaw };
    return p;
}

/* `n` pieces in a ring, facing outwards. */
static void ring(const PuzzleSite *s, PuzzleLayout *l, PuzzlePieceKind kind, u32 n, fx radius)
{
    for (u32 i = 0; i < n; ++i) {
        Angle a = (Angle)(l->yaw + i * (ANGLE_FULL_TURN / n));
        add_piece(l, kind, s->x + fx_mul(fx_sin(a), radius), s->z + fx_mul(fx_cos(a), radius), a);
    }
}

/* Starts from the solved ring and turns a few bowls over, so there is always
 * a way back: the same bowls again. Never starts solved, and never one hit away. */
static void layout_braziers(PuzzleLayout *l, const PuzzleSite *s, Rng *r)
{
    u32 n = rng_range(r, 0, 2) == 0 ? 7 : 5;   /* not divisible by 3: every start can be solved */
    ring(s, l, PIECE_BOWL, n, RING_RADIUS);
    u32 presses = 0, count = 0;
    while (count < 2 || presses == (1u << n) - 1u) {
        presses = (u32)rng_range(r, 1, (i32)(1u << n) - 1);
        count = 0;
        for (u32 i = 0; i < n; ++i) count += (presses >> i) & 1u;
    }
    for (u32 i = 0; i < n; ++i) {
        u32 flips = ((presses >> i) & 1u) + ((presses >> ((i + 1) % n)) & 1u) + ((presses >> ((i + n - 1) % n)) & 1u);
        l->piece[i].start = (u8)((1u + flips) & 1u);
        l->piece[i].goal  = 1;
    }
}

/* One plain element and one the mage has to carve or forge, one of them twice:
 * two spells are always enough. */
static void layout_seals(PuzzleLayout *l, const PuzzleSite *s, Rng *r)
{
    static const u8 PLAIN[] = { DAMAGE_PHYSICAL, DAMAGE_NECROTIC };
    static const u8 CARVED[] = { DAMAGE_FIRE, DAMAGE_COLD, DAMAGE_LIGHTNING };
    ring(s, l, PIECE_SEAL, 3, SEAL_RADIUS);
    for (u32 i = 0; i < 3; ++i) l->piece[i].goal = 1;
    u8 plain = PLAIN[rng_range(r, 0, 1)], carved = CARVED[rng_range(r, 0, 2)];
    l->piece[0].element = plain;
    l->piece[1].element = carved;
    l->piece[2].element = rng_range(r, 0, 1) ? plain : carved;
}

/* Beam directions on the grid, turning left from +x. */
static const i8 DIR_X[4] = { 1, 0, -1, 0 }, DIR_Z[4] = { 0, 1, 0, -1 };

/* What a mirror does to a beam: the new direction, or -1 where it ends.
 * Turn 0 lies along x, 1 is '/', 2 lies along z, 3 is '\'. A beam that runs
 * along a mirror passes its edge; one that meets it flat goes nowhere. */
static int reflect(int dir, u8 turn)
{
    static const i8 SLASH[4] = { 1, 0, 3, 2 }, BACKSLASH[4] = { 3, 2, 1, 0 };
    switch (turn & 3u) {
    case 1: return SLASH[dir];
    case 3: return BACKSLASH[dir];
    case 0: return (dir & 1) ? -1 : dir;
    default: return (dir & 1) ? dir : -1;
    }
}

static const PuzzlePiece *piece_on(const PuzzleLayout *l, i32 gx, i32 gz, u32 *index)
{
    for (u32 i = 0; i < l->count; ++i)
        if (l->piece[i].gx == gx && l->piece[i].gz == gz) { *index = i; return &l->piece[i]; }
    return NULL;
}

bool puzzle_beam(const PuzzleLayout *l, const u8 *states, PuzzleBeam *out)
{
    i32 x = l->piece[0].gx, z = l->piece[0].gz;   /* the lamp is always piece 0 and shines along +x */
    int dir = 0;
    out->count = 0;
    out->gx[out->count] = (i8)x; out->gz[out->count++] = (i8)z;
    while (out->count < PUZZLE_BEAM_POINTS) {
        u32 index = 0;
        const PuzzlePiece *hit = NULL;
        do {
            x += DIR_X[dir]; z += DIR_Z[dir];
            hit = piece_on(l, x, z, &index);
        } while (!hit && x >= 0 && x < PUZZLE_GRID && z >= 0 && z < PUZZLE_GRID);
        out->gx[out->count] = (i8)x; out->gz[out->count++] = (i8)z;
        if (!hit) return false;                       /* out into the forest */
        if (hit->kind == PIECE_CRYSTAL) return true;
        if (hit->kind != PIECE_MIRROR) return false;  /* back into the lamp */
        dir = reflect(dir, states[index]);
        if (dir < 0) return false;
    }
    return false;   /* round and round */
}

static void grid_piece(PuzzleLayout *l, PuzzlePieceKind kind, i32 gx, i32 gz, u8 turn)
{
    PuzzlePiece *p = add_piece(l, kind, 0, 0, l->yaw);
    p->gx = (i8)gx;
    p->gz = (i8)gz;
    p->start = p->goal = turn;
}

/* Walks a beam through an empty grid and sets a mirror at every corner. */
static bool try_mirror_path(PuzzleLayout *l, Rng *r, u32 corners, u32 *walked)
{
    l->count = 0;
    i32 x = 0, z = rng_range(r, 0, PUZZLE_GRID - 1);
    int dir = 0;
    grid_piece(l, PIECE_LAMP, x, z, 0);
    *walked = 1u << (z * PUZZLE_GRID + x);
    for (u32 leg = 0; leg <= corners; ++leg) {
        i32 steps = rng_range(r, 1, PUZZLE_GRID - 1);
        for (i32 k = 1; k <= steps; ++k) {
            u32 index;
            x += DIR_X[dir]; z += DIR_Z[dir];
            if (x < 0 || x >= PUZZLE_GRID || z < 0 || z >= PUZZLE_GRID || piece_on(l, x, z, &index)) return false;
            u32 bit = 1u << (z * PUZZLE_GRID + x);
            if (k == steps && (*walked & bit)) return false;   /* a stone here would cut the earlier beam */
            *walked |= bit;
        }
        if (leg == corners) { grid_piece(l, PIECE_CRYSTAL, x, z, 0); return true; }
        u8 turn = rng_range(r, 0, 1) ? 1 : 3;
        grid_piece(l, PIECE_MIRROR, x, z, turn);
        dir = reflect(dir, turn);
    }
    return false;
}

static void layout_mirrors(PuzzleLayout *l, const PuzzleSite *s, Rng *r)
{
    u32 corners = (u32)rng_range(r, 3, 5), walked = 0;
    bool ok = false;
    for (int i = 0; i < MIRROR_TRIES && !ok; ++i) ok = try_mirror_path(l, r, corners, &walked);
    if (!ok) {   /* practically never: a plain U */
        l->count = 0;
        grid_piece(l, PIECE_LAMP, 0, 0, 0);
        grid_piece(l, PIECE_MIRROR, 4, 0, 1);
        grid_piece(l, PIECE_MIRROR, 4, 4, 3);
        grid_piece(l, PIECE_CRYSTAL, 0, 4, 0);
        walked = 0x1F8421Fu;
    }
    for (u32 decoys = 0, tries = 0; decoys < 2 && tries < 40; ++tries) {   /* stones that only look useful */
        i32 cell = rng_range(r, 0, PUZZLE_GRID * PUZZLE_GRID - 1);
        if (walked & (1u << cell)) continue;
        walked |= 1u << cell;
        grid_piece(l, PIECE_MIRROR, cell % PUZZLE_GRID, cell / PUZZLE_GRID, 0);
        decoys++;
    }
    u8 states[PUZZLE_MAX_PIECES];
    for (u32 i = 0; i < l->count; ++i) {
        PuzzlePiece *p = &l->piece[i];
        if (p->kind == PIECE_MIRROR) p->start = (u8)((p->start + rng_range(r, 1, 3)) & 3);
        states[i] = p->start;
        puzzle_grid_point(s, l, p->gx, p->gz, &p->x, &p->z);
    }
    PuzzleBeam beam;
    if (puzzle_beam(l, states, &beam)) l->piece[1].start = (u8)((l->piece[1].start + 1) & 3);   /* another way in: close it */
}

void puzzle_grid_point(const PuzzleSite *s, const PuzzleLayout *l, i32 gx, i32 gz, fx *x, fx *z)
{
    fx lx = (gx - PUZZLE_GRID / 2) * PUZZLE_GRID_STEP, lz = (gz - PUZZLE_GRID / 2) * PUZZLE_GRID_STEP;
    fx sn = fx_sin(l->yaw), cs = fx_cos(l->yaw);
    *x = s->x + fx_mul(lx, cs) + fx_mul(lz, sn);
    *z = s->z + fx_mul(lz, cs) - fx_mul(lx, sn);
}

void puzzle_layout(const PuzzleSite *s, PuzzleLayout *l)
{
    memset(l, 0, sizeof *l);
    Rng r;
    rng_seed(&r, s->seed, 13);
    l->yaw = (Angle)rng_range(&r, 0, ANGLE_FULL_TURN - 1);
    switch ((PuzzleKind)s->kind) {
    case PUZZLE_BRAZIERS: layout_braziers(l, s, &r); break;
    case PUZZLE_CHANT:
        ring(s, l, PIECE_SINGER, 4, RING_RADIUS);
        add_piece(l, PIECE_HEART, s->x, s->z, l->yaw);
        break;
    case PUZZLE_MIRRORS:  layout_mirrors(l, s, &r); break;
    case PUZZLE_SEALS:    layout_seals(l, s, &r); break;
    case PUZZLE_RIDDLE:
        ring(s, l, PIECE_ANSWER, PUZZLE_ANSWERS, ANSWER_RADIUS);
        add_piece(l, PIECE_HEART, s->x, s->z, l->yaw);
        break;
    case PUZZLE_NONE:
    case PUZZLE_KIND_COUNT: break;
    }
}

fx puzzle_piece_radius(PuzzlePieceKind kind)
{
    switch (kind) {
    case PIECE_BOWL:    return FX_RATIO(50, 100);
    case PIECE_SINGER:  return FX_RATIO(48, 100);
    case PIECE_MIRROR:  return FX_RATIO(45, 100);
    case PIECE_SEAL:    return FX_RATIO(55, 100);
    case PIECE_ANSWER:  return FX_RATIO(42, 100);
    case PIECE_HEART:   return FX_RATIO(65, 100);
    case PIECE_LAMP:    return FX_RATIO(45, 100);
    case PIECE_CRYSTAL: return FX_RATIO(45, 100);
    }
    return FX_HALF;
}

/* ---------------------------------------------------------------- attempts */

void puzzle_chant_notes(const PuzzleSite *s, u32 attempt, u8 out[PUZZLE_CHANT_MAX])
{
    Rng r;
    rng_seed(&r, s->seed + attempt * 0x9E3779B9u, 14);
    for (int i = 0; i < PUZZLE_CHANT_MAX; ++i) {
        out[i] = (u8)rng_range(&r, 0, 3);
        /* never three of the same in a row: that is counting, not listening */
        if (i >= 2 && out[i] == out[i - 1] && out[i] == out[i - 2]) out[i] = (u8)((out[i] + 1) & 3);
    }
}

u32 puzzle_riddle(const PuzzleSite *s, u32 attempt, u32 riddle_count, u8 answer_of_stone[PUZZLE_ANSWERS])
{
    Rng r;
    rng_seed(&r, s->seed, 15);
    u32 riddle = (rng_next(&r) + attempt) % PG_MAX(riddle_count, 1u);   /* a wrong answer: the next one */
    rng_seed(&r, s->seed + attempt * 0x9E3779B9u, 16);
    for (int i = 0; i < PUZZLE_ANSWERS; ++i) answer_of_stone[i] = (u8)i;
    for (int i = PUZZLE_ANSWERS - 1; i > 0; --i) {
        int k = rng_range(&r, 0, i);
        u8 t = answer_of_stone[i]; answer_of_stone[i] = answer_of_stone[k]; answer_of_stone[k] = t;
    }
    return riddle;
}
