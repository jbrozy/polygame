/* buildings.h - houses, towers and castles made of blocks, from a seed.
 *
 * A Building says what stands where: its purpose, its place on the world's
 * block grid (WORLD_BLOCK, the same blocks the ground is made of), which way
 * its door faces, how far it has decayed, and a seed. building_cut turns that
 * into blocks. The renderer draws those blocks and the simulation walks on
 * them, so every room that can be seen can be entered.
 *
 * How a building comes about (houses.c, castle.c):
 *   1. a plan from the seed: storeys, rooms, roof, materials;
 *   2. walls, floors, stairs and roofs as plain boxes;
 *   3. ready-made parts let into them: windows, doors, furniture. The parts
 *      are small drawings in text (building_parts.c), so a new window needs
 *      no code;
 *   4. weather, on every one of them: plaster comes off, stones crack and grow
 *      moss, ivy climbs, roofs sag and lose their slates;
 *   5. decay, on the deserted ones: walls crumble from the top, floors fall in.
 *
 * Nothing is stored. The same Building gives the same blocks on every
 * machine: integers only. Any change here: bump SIM_VERSION.
 */
#ifndef PG_BUILDINGS_H
#define PG_BUILDINGS_H

#include "../core/base.h"
#include "../core/fixed.h"

typedef enum Block {
    BLOCK_NONE = 0,        /* nothing was built here: the land shows */
    BLOCK_AIR,             /* a room: kept free of land */
    /* solid */
    BLOCK_STONE, BLOCK_STONE_DARK, BLOCK_STONE_PALE, BLOCK_STONE_MOSSY, BLOCK_COBBLE,
    BLOCK_TIMBER, BLOCK_TIMBER_DARK, BLOCK_PLANK, BLOCK_PLANK_DARK,
    BLOCK_PLASTER, BLOCK_PLASTER_OCHRE, BLOCK_PLASTER_GREY, BLOCK_PLASTER_STAINED, BLOCK_BRICK,
    BLOCK_THATCH, BLOCK_THATCH_OLD, BLOCK_SLATE, BLOCK_SLATE_WORN, BLOCK_TILE, BLOCK_TILE_WORN,
    BLOCK_GLASS, BLOCK_GLASS_LIT, BLOCK_GLASS_RED, BLOCK_GLASS_BLUE, BLOCK_LANTERN,
    BLOCK_IRON, BLOCK_GOLD, BLOCK_COAL,
    BLOCK_CLOTH_RED, BLOCK_CLOTH_BLUE, BLOCK_LINEN, BLOCK_STRAW,
    BLOCK_BOOK_RED, BLOCK_BOOK_GREEN, BLOCK_BOOK_BLUE, BLOCK_BOOK_BROWN,
    BLOCK_WATER, BLOCK_SOIL,
    /* walked through */
    BLOCK_FLAME, BLOCK_CANDLE, BLOCK_BANNER_RED, BLOCK_BANNER_BLUE, BLOCK_COBWEB, BLOCK_IVY,
    BLOCK_CROP, BLOCK_CROP_RIPE,
    BLOCK_COUNT
} Block;

static inline bool block_is_solid(u8 b) { return b >= BLOCK_STONE && b < BLOCK_FLAME; }

typedef enum BuildingKind {
    BUILD_COTTAGE, BUILD_FARMHOUSE, BUILD_TOWNHOUSE, BUILD_TAVERN, BUILD_SMITHY,
    BUILD_LIBRARY, BUILD_CHAPEL, BUILD_BARN, BUILD_WELL, BUILD_FIELD,
    BUILD_TOWN_WALL, BUILD_TOWN_GATE, BUILD_TOWN_TOWER,
    BUILD_CASTLE,
    BUILD_BRIDGE_STONE, BUILD_BRIDGE_COVERED, BUILD_BRIDGE_TIMBER, BUILD_BRIDGE_SLABS, BUILD_BRIDGE_LOGS,
    BUILD_KIND_COUNT
} BuildingKind;

static inline bool building_is_bridge(u8 kind) { return kind >= BUILD_BRIDGE_STONE && kind <= BUILD_BRIDGE_LOGS; }

/* Blocks a building reaches below its floor, into the slope. */
#define BUILD_CELLAR 12

typedef struct Building {
    u8  kind;          /* BuildingKind */
    u8  turn;          /* quarter turns: the front faces +z, +x, -z, -x */
    u8  decay;         /* 0 lived in .. 255 a heap of stones */
    u8  lit;           /* somebody is home: fires and candles burn */
    u16 number;        /* its place in the site's list: a stable name */
    u16 width, depth;  /* blocks, across the front and back from it, eaves included */
    u16 height;        /* blocks above the floor */
    i16 climb;         /* a town wall goes up the hill: blocks it rises from its left
                        * end to its right end, seen from outside. A bridge: blocks it
                        * rises towards larger x or z. Else 0 */
    u16 deck;          /* a bridge: blocks from y up to the deck at its lower-coordinate end; else 0 */
    i32 x, y, z;       /* the corner with the smallest x and z; y is where feet stand
                        * on the ground floor, just above the water under a bridge. In
                        * blocks of the world */
    u32 seed;
} Building;

static inline i32 building_size_x(const Building *b) { return b->turn & 1 ? b->depth : b->width; }
static inline i32 building_size_z(const Building *b) { return b->turn & 1 ? b->width : b->depth; }

/* Sets width, depth and height for its kind and seed. 'along' is the length
 * of a town wall in blocks, else 0; its climb must be set before. A bridge
 * keeps its depth, and its height counts from the deck. */
void building_measure(Building *b, i32 along);

/* The blocks: cell[((y * d) + z) * w + x], turned as they stand in the world. */
typedef struct BlockGrid {
    i32 x, y, z;       /* of the first cell, in blocks of the world */
    i32 w, h, d;
    u8 *cell;          /* Block */
} BlockGrid;

/* Allocates grid->cell (free with block_grid_free). False: out of memory. */
bool building_cut(const Building *b, BlockGrid *grid);
void block_grid_free(BlockGrid *grid);
static inline u8 block_grid_at(const BlockGrid *g, i32 x, i32 y, i32 z)   /* grid coordinates */
{
    if (x < 0 || y < 0 || z < 0 || x >= g->w || y >= g->h || z >= g->d) return BLOCK_NONE;
    return g->cell[(y * g->d + z) * g->w + x];
}

/* A bridge runs along its depth. Where feet stand on it, 'along' blocks from
 * the end with the smaller x or z: blocks above y. Never more than a step from
 * one block to the next. */
i32 bridge_deck(const Building *b, i32 along);

/* ------------------------------------------------------- places to stand */

typedef enum SpotKind {
    SPOT_DOORSTEP,     /* outside, in front of the door: always the first */
    SPOT_BED, SPOT_TABLE, SPOT_COUNTER, SPOT_LECTERN, SPOT_HEARTH, SPOT_ANVIL,
    SPOT_ALTAR, SPOT_THRONE, SPOT_GUARD, SPOT_WELL, SPOT_FIELD,
    SPOT_KIND_COUNT
} SpotKind;

typedef struct BuildingSpot {
    u8    kind;        /* SpotKind */
    Angle yaw;         /* which way somebody standing here looks */
    fx    x, y, z;     /* metres in the world, on the floor */
} BuildingSpot;

#define BUILDING_MAX_SPOTS 48
/* The spots of a building, always in the same order. Those that decay has
 * taken are left out. One SPOT_BED per sleeper. */
u32 building_spots(const Building *b, BuildingSpot *out, u32 max);

/* building_cut and building_spots in one, for a building that is not decayed:
 * a third of the work. */
bool building_cut_with_spots(const Building *b, BlockGrid *grid, BuildingSpot *spots, u32 max, u32 *count);

/* A way on foot between two places of one building, over floors and stairs,
 * as a few points to walk to in straight lines. 0: there is none. */
u32 building_path(const BlockGrid *grid, Vec3fx from, Vec3fx to, Vec3fx *out, u32 max);

#endif
