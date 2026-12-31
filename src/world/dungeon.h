/* dungeon.h - the crypt dungeons and caves under the forest.
 *
 * Every crypt (sites.h) has a dungeon below it: a grid of 2 m tiles with
 * rooms joined by corridors, generated from the crypt's layout seed. Room 0
 * holds the stairs back up and lies right under the crypt; the room furthest
 * from it is the boss's, with the portal out that opens when the boss dies.
 * Caves are made the same way, but as round caverns and winding tunnels.
 *
 * Like the forest, a dungeon is a pure function of (world seed, crypt), so a
 * seed always has the same dungeons. The sim keeps the generated map while
 * the mage is inside, purely as a cache. Any change here: bump SIM_VERSION.
 */
#ifndef PG_DUNGEON_H
#define PG_DUNGEON_H

#include "sites.h"

#define DUNGEON_TILES        48                  /* tiles per side: 96 m */
#define DUNGEON_TILE_SHIFT   1                   /* 2 m tiles */
#define DUNGEON_TILE_METRES  (1 << DUNGEON_TILE_SHIFT)
#define DUNGEON_MAX_ROOMS    10
#define DUNGEON_DEPTH        FX_INT(60)          /* floor below the crypt's ground */
#define DUNGEON_WALL_HEIGHT  FX_RATIO(35, 10)

typedef enum DungeonTile {
    TILE_WALL = 0,
    TILE_FLOOR,
    TILE_STAIRS,    /* back up to the crypt */
    TILE_PORTAL,    /* out, once the boss is dead */
} DungeonTile;

typedef struct DungeonRoom { u8 x, z, w, h; } DungeonRoom;   /* in tiles */

typedef struct DungeonMap {
    fx          origin_x, origin_z;   /* world position of tile (0, 0)'s corner */
    fx          floor_y;
    u8          room_count;
    u8          boss_room;
    u8          cave;                 /* caverns instead of a crypt's halls */
    DungeonRoom rooms[DUNGEON_MAX_ROOMS];
    u8          tiles[DUNGEON_TILES * DUNGEON_TILES];   /* DungeonTile, row by row */
} DungeonMap;

void dungeon_generate(u64 world_seed, const Site *crypt, DungeonMap *map);

/* Tile coordinates of a world position; may be outside the grid. */
static inline i32 dungeon_tile_coord(fx v, fx origin) { return (v - origin) >> (FX_SHIFT + DUNGEON_TILE_SHIFT); }

/* The tile under (x, z); everything outside the grid is wall. */
DungeonTile dungeon_tile(const DungeonMap *map, i32 tx, i32 tz);
DungeonTile dungeon_tile_at(const DungeonMap *map, fx x, fx z);

/* World position of a tile's centre, on the floor. */
Vec3fx dungeon_tile_centre(const DungeonMap *map, i32 tx, i32 tz);
Vec3fx dungeon_room_centre(const DungeonMap *map, u32 room);

/* Collision against the walls, like world_resolve_circle / world_circle_blocked. */
bool dungeon_resolve_circle(const DungeonMap *map, Vec3fx *pos, Vec3fx *vel, fx radius);
bool dungeon_circle_blocked(const DungeonMap *map, Vec3fx pos, fx radius);

/* True if nothing but floor lies on the line from a to b (sight, aim). */
bool dungeon_line_clear(const DungeonMap *map, Vec3fx a, Vec3fx b);

/* Breadth-first walking distance from one tile to every other, in tiles;
 * 0xFFFF where it cannot be reached. Monsters follow it downhill to the
 * mage around corners. */
#define DUNGEON_FAR 0xFFFFu
void dungeon_flow_field(const DungeonMap *map, i32 tx, i32 tz, u16 *dist);

#endif
