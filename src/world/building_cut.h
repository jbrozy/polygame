/* building_cut.h - the workbench of buildings.h: what houses.c, castle.c and
 * building_parts.c share. Nobody else includes it.
 *
 * Everything is built in local blocks: x to the right, y up from the floor
 * (0 is the first block of air), z towards the front. A Cut is a frame on the
 * grid; cut_side turns it so that any wall becomes the front, so a wall, a
 * window or a wardrobe is written once and set anywhere. */
#ifndef PG_BUILDING_CUT_H
#define PG_BUILDING_CUT_H

#include "buildings.h"
#include "../core/rng.h"

typedef struct Workshop {
    BlockGrid    *grid;        /* NULL: only the spots are wanted */
    BuildingSpot *spots;
    u32           spot_count, spot_max;
    Rng           rng;
    bool          lit;
    i32           climb;       /* Building.climb */
    const Building *of;
} Workshop;

typedef struct Cut {
    Workshop *shop;
    i32 gx, gy, gz;            /* grid cell of local (0, 0, 0) */
    i32 xx, xz, zx, zz;        /* grid steps for one step along x and z */
    i32 w, d;                  /* local size */
} Cut;

/* A smaller frame inside one, its corner at (x, y, z), turned. w and d are
 * its own size, before the turn. */
Cut  cut_part(const Cut *c, i32 x, i32 y, i32 z, i32 w, i32 d, int turn);
/* The same place seen from outside side 0 front, 1 right, 2 back, 3 left. */
Cut  cut_side(const Cut *c, int side);

void put(const Cut *c, i32 x, i32 y, i32 z, u8 block);
u8   look(const Cut *c, i32 x, i32 y, i32 z);
/* Up to but not including the second corner. */
void box(const Cut *c, i32 x0, i32 y0, i32 z0, i32 x1, i32 y1, i32 z1, u8 block);
/* The four walls of a box, 'thick' inwards. */
void walls(const Cut *c, i32 x0, i32 y0, i32 z0, i32 x1, i32 y1, i32 z1, i32 thick, u8 block);
void spot(const Cut *c, SpotKind kind, i32 x, i32 y, i32 z, int facing);   /* facing: 0 front, 1 right, 2 back, 3 left */

static inline i32 dice(const Cut *c, i32 lo, i32 hi) { return rng_range(&c->shop->rng, lo, hi); }
static inline bool chance(const Cut *c, i32 percent) { return dice(c, 0, 99) < percent; }

/* ---------------------------------------------------------- ready-made parts */

typedef enum PartId {
    PART_WINDOW, PART_WINDOW_SHUTTERS, PART_WINDOW_BOX, PART_WINDOW_ARCHED, PART_WINDOW_TALL, PART_WINDOW_STAINED,
    PART_SLIT, PART_DOOR, PART_DOOR_STONE, PART_DOOR_DOUBLE,
    PART_BED, PART_TABLE, PART_BENCH_TABLE, PART_CHAIR, PART_SHELF, PART_BOOKCASE, PART_WARDROBE, PART_CHEST, PART_BARREL,
    PART_CRATES, PART_HEARTH, PART_FORGE, PART_ANVIL, PART_LECTERN, PART_DESK, PART_THRONE, PART_ALTAR, PART_PEW, PART_COUNTER,
    PART_CANDLESTICK, PART_SCONCE, PART_BANNER_RED, PART_BANNER_BLUE, PART_CHANDELIER, PART_WASHTUB, PART_HAY,
    PART_WEAPON_RACK, PART_GLOBE, PART_SIGN,
    PART_COUNT
} PartId;

typedef struct Part { i8 w, h, d; const char *cells; } Part;

const Part *part_def(PartId id);
/* Sets a part with its lower left back corner at (x, y, z), its face towards
 * the front of c. */
void part(const Cut *c, PartId id, i32 x, i32 y, i32 z);
/* The same turned: 0 faces the front, 1 right, 2 back, 3 left. (x, z) stays
 * the corner with the smallest coordinates. */
void part_turned(const Cut *c, PartId id, i32 x, i32 y, i32 z, int turn);

/* ------------------------------------------------------------------ carpentry */

typedef struct Style {
    u8 stone, frame, infill, roof, floor;
    i8 rise, run;              /* pitch of the roof */
    PartId window;
} Style;

Style style_village(const Cut *c);
Style style_town(const Cut *c);
Style style_stone(const Cut *c);

/* A roof with its ridge along x over a body of c->w by c->d whose walls end at y. */
void gable_roof(const Cut *c, i32 y, i32 eaves, const Style *s, u8 gable);
void hip_roof(const Cut *c, i32 y, i32 eaves, i32 rise, i32 run, u8 block);
i32  roof_height(i32 depth, i32 eaves, i32 rise, i32 run);
/* Straight steps up along x from (x, y, z), 'wide' blocks in z, rising to
 * y + rise, and the hole in the floor above them. */
void stairs(const Cut *c, i32 x, i32 y, i32 z, i32 rise, i32 wide, u8 block);

/* ------------------------------------------------------------------ builders */

void build_cottage(const Cut *c);
void build_farmhouse(const Cut *c);
void build_townhouse(const Cut *c);
void build_tavern(const Cut *c);
void build_smithy(const Cut *c);
void build_library(const Cut *c);
void build_chapel(const Cut *c);
void build_barn(const Cut *c);
void build_well(const Cut *c);
void build_field(const Cut *c);

void build_town_wall(const Cut *c);
void build_town_gate(const Cut *c);
void build_town_tower(const Cut *c);
void build_castle(const Cut *c);

void build_bridge_stone(const Cut *c);
void build_bridge_covered(const Cut *c);
void build_bridge_timber(const Cut *c);
void build_bridge_slabs(const Cut *c);
void build_bridge_logs(const Cut *c);

/* The room (eaves included) a builder wants for a seed. */
typedef struct Size { i32 w, h, d; } Size;
Size house_size(BuildingKind kind, u32 seed);
Size castle_size(BuildingKind kind, u32 seed, i32 along);
Size bridge_size(BuildingKind kind, i32 along);   /* h: from the deck up */

#endif
