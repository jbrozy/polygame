/* puzzle.h - puzzles in the forest: where they stand and how they are laid out.
 *
 * Like the altars, puzzles are never stored. Where one stands, what kind it
 * is and how its stones are set are pure functions of (world seed, place);
 * the sim keeps only what the mage did to the one puzzle that is awake
 * (PuzzleState in sim.h) and which ones are solved. The renderer asks the
 * same functions to draw them. The rules are in sim_puzzles.c.
 *
 * Five kinds:
 *   Braziers  a ring of fire bowls. A hit turns a bowl and both its
 *             neighbours over: burning goes out, cold catches fire. All must burn.
 *   Chant     four singing stones. They sing a row of notes, the mage strikes
 *             it back. Three rounds, each one note longer.
 *   Mirrors   a beam of light, a dark crystal and stones that turn an eighth
 *             with every hit. Lead the beam into the crystal.
 *   Seals     three seals, each answers to one damage type only and goes out
 *             again after a while. All three must glow at once.
 *   Riddle    a talking stone asks (the text comes from the quest book), four
 *             stones answer. One of them is right.
 *
 * Puzzles stand on hunting-ground clearings (WORLD_ENCOUNTER_PUZZLE) and, for
 * riddles, beside ruins and settlements.
 *
 * Any change here changes outcomes: bump SIM_VERSION.
 */
#ifndef PG_PUZZLE_H
#define PG_PUZZLE_H

#include "../core/base.h"
#include "../core/fixed.h"

typedef enum PuzzleKind {
    PUZZLE_NONE = 0,
    PUZZLE_BRAZIERS,
    PUZZLE_CHANT,
    PUZZLE_MIRRORS,
    PUZZLE_SEALS,
    PUZZLE_RIDDLE,
    PUZZLE_KIND_COUNT
} PuzzleKind;

typedef enum PuzzlePlace {
    PUZZLE_PLACE_ARENA = 0,   /* a clearing: cell = hunting-ground cell (64 m) */
    PUZZLE_PLACE_SITE,        /* beside a ruin or settlement: cell = site cell (128 m) */
} PuzzlePlace;

typedef struct PuzzleSite {
    u8    kind;             /* PuzzleKind, PUZZLE_NONE = no puzzle */
    u8    place;            /* PuzzlePlace */
    i32   cell_x, cell_z;
    fx    x, z;             /* centre; y comes from world_height */
    u64   seed;             /* its layout comes from this */
} PuzzleSite;

typedef enum PuzzlePieceKind {
    PIECE_BOWL = 0,
    PIECE_SINGER,
    PIECE_MIRROR,
    PIECE_SEAL,
    PIECE_ANSWER,
    PIECE_HEART,            /* the stone in the middle (chant, riddle): strike it to hear it again */
    PIECE_LAMP,             /* mirrors: where the beam comes from */
    PIECE_CRYSTAL,          /* mirrors: where it has to go */
} PuzzlePieceKind;

#define PUZZLE_MAX_PIECES   9
#define PUZZLE_GRID         5                      /* mirrors stand on a 5x5 grid */
#define PUZZLE_GRID_STEP    FX_RATIO(27, 10)
#define PUZZLE_CHANT_ROUNDS 3
#define PUZZLE_CHANT_FIRST  3                      /* notes in the first round */
#define PUZZLE_CHANT_MAX    (PUZZLE_CHANT_FIRST + PUZZLE_CHANT_ROUNDS - 1)
#define PUZZLE_ANSWERS      4
#define PUZZLE_BEAM_POINTS  16

typedef struct PuzzlePiece {
    u8 kind;                /* PuzzlePieceKind */
    u8 start;               /* its state before anyone touched it: lit, or a mirror's turn 0..3 */
    u8 goal;                /* its state once the puzzle is solved */
    u8 element;             /* seal: the DamageType it answers to */
    i8 gx, gz;              /* mirrors: grid cell */
    fx x, z;
    Angle yaw;              /* faces outwards; the grid's own turn for mirrors */
} PuzzlePiece;

typedef struct PuzzleLayout {
    u32 count;
    Angle yaw;
    PuzzlePiece piece[PUZZLE_MAX_PIECES];
} PuzzleLayout;

const char *puzzle_kind_key(PuzzleKind kind);     /* the word used in quest files */

/* The puzzle of one clearing or one site cell; kind is PUZZLE_NONE without. */
PuzzleSite puzzle_in_arena(u64 world_seed, i32 cell_x, i32 cell_z);
PuzzleSite puzzle_at_site(u64 world_seed, i32 cell_x, i32 cell_z);

/* The puzzle nearest to (x, z) within `range` (at most 60 m). */
bool puzzle_nearest(u64 world_seed, fx x, fx z, fx range, PuzzleSite *out);

void puzzle_layout(const PuzzleSite *site, PuzzleLayout *out);
fx   puzzle_piece_radius(PuzzlePieceKind kind);   /* what blocks the way; the models fit it */

/* Chant: the stones to strike, new for every attempt. The first
 * PUZZLE_CHANT_FIRST + round notes are played. */
void puzzle_chant_notes(const PuzzleSite *site, u32 attempt, u8 out[PUZZLE_CHANT_MAX]);

/* Riddle: which riddle of the book is asked and which answer each stone
 * carries (0 = the right one, 1..3 the wrong ones), new for every attempt. */
u32  puzzle_riddle(const PuzzleSite *site, u32 attempt, u32 riddle_count, u8 answer_of_stone[PUZZLE_ANSWERS]);

/* Mirrors: follows the beam. states[] is one turn (0..3) per piece. Writes
 * the corners as offsets from the centre in grid steps, first the lamp.
 * Returns true if the beam ends in the crystal. */
typedef struct PuzzleBeam { u32 count; i8 gx[PUZZLE_BEAM_POINTS], gz[PUZZLE_BEAM_POINTS]; } PuzzleBeam;
bool puzzle_beam(const PuzzleLayout *layout, const u8 *states, PuzzleBeam *out);
/* A grid cell in the world. */
void puzzle_grid_point(const PuzzleSite *site, const PuzzleLayout *layout, i32 gx, i32 gz, fx *x, fx *z);

#endif
