/* world.h - the endless, seeded forest.
 *
 * The world is not stored anywhere. Terrain height and every tree, rock and
 * mushroom are pure functions of (world seed, position), computed with
 * integer math only. That gives three things at once:
 *   - endless: any chunk can be generated on demand, in any order;
 *   - reproducible: the same seed is the same forest on every machine, so
 *     seeds can be shared and raced;
 *   - cheap for the sim: collision asks "what is near me?" and regenerates
 *     the answer, no world state to save, hash or sync.
 *
 * Roads and sites (sites.h) keep their ground free of trees, and their
 * walls are part of the same collision queries.
 *
 * The renderer calls the very same functions and caches the results.
 * Any change here changes outcomes: bump SIM_VERSION.
 */
#ifndef PG_WORLD_H
#define PG_WORLD_H

#include "../core/base.h"
#include "../core/fixed.h"

#define WORLD_CHUNK_SHIFT        5                       /* 32 m chunks */
#define WORLD_CHUNK_METRES       (1 << WORLD_CHUNK_SHIFT)
#define WORLD_CELL_METRES        4                       /* one placement cell */
#define WORLD_CELLS_PER_SIDE     (WORLD_CHUNK_METRES / WORLD_CELL_METRES)
#define WORLD_CELL_PROPS_PER_CHUNK (WORLD_CELLS_PER_SIDE * WORLD_CELLS_PER_SIDE * 2)
#define WORLD_MAX_PROPS_PER_CHUNK (WORLD_CELL_PROPS_PER_CHUNK + 64)   /* + boulders and ferns of cascades */
#define WORLD_SPAWN_CLEARING     FX_INT(14)              /* no solid props this close to the origin */
#define WORLD_MAX_PROP_RADIUS    FX_INT(3)               /* largest scaled collision radius */

typedef enum PropKind {
    PROP_TREE_OAK_A, PROP_TREE_OAK_B, PROP_TREE_BEECH_A, PROP_TREE_BEECH_B,
    PROP_TREE_FIR_A, PROP_TREE_FIR_B, PROP_TREE_FIR_YOUNG, PROP_TREE_DEAD_A, PROP_TREE_DEAD_B,
    PROP_ROCK_SMALL, PROP_ROCK_MEDIUM, PROP_ROCK_BOULDER, PROP_ROCK_CLUSTER, PROP_ROCK_OUTCROP,
    PROP_RUNE_STONE,
    PROP_BUSH_A, PROP_BUSH_B, PROP_BRAMBLE, PROP_FERN_A, PROP_FERN_B, PROP_GRASS_A, PROP_GRASS_B,
    PROP_STUMP_CUT, PROP_STUMP_BROKEN, PROP_LOG_FALLEN, PROP_BRANCH_FALLEN,
    PROP_MUSHROOM_FLY_AGARIC, PROP_MUSHROOM_BOLETE, PROP_MUSHROOM_GLOW,
    PROP_TREE_SPOOKY_A, PROP_TREE_SPOOKY_B, PROP_TREE_SPOOKY_C, PROP_TREE_SPOOKY_EYES,
    PROP_ROCK_MOSSY_A, PROP_ROCK_MOSSY_B, PROP_ROCK_MOSSY_C,
    PROP_TREE_ANCIENT, PROP_TREE_ANCIENT_DARK, PROP_FLOWERS_A, PROP_FLOWERS_B, PROP_RUIN_COLUMNS,
    PROP_COUNT
} PropKind;

typedef struct PropDef {
    const char *model;        /* file name in assets/forest, without .glb */
    fx collision_radius;      /* at scale 1; 0 = walk through */
    fx height;                /* at scale 1, of what blocks the way */
    fx min_scale, max_scale;
    fx draw_distance;         /* small clutter is not drawn far away */
} PropDef;

typedef struct WorldProp {
    u16   kind;    /* PropKind */
    Angle yaw;
    fx    scale;
    fx    x, z;    /* y comes from world_height */
    fx    radius;  /* scaled collision radius, 0 = none */
} WorldProp;

const PropDef *prop_def(PropKind kind);

/* Corrupted land: blobs of blighted (green) or hexed (violet) forest, a few
 * dozen metres across, scattered from the world seed. The spawn clearing is
 * always clean. Corruption changes which monsters live there and what they
 * resist (sim_mobs.c), and kills most of the trees. */
typedef enum Corruption {
    CORRUPTION_NONE = 0,
    CORRUPTION_BLIGHT,   /* green: grave-rot, shrugs off necrotic magic  */
    CORRUPTION_HEX,      /* violet: a witch's curse, drinks lightning    */
    CORRUPTION_COUNT
} Corruption;

#define WORLD_CORRUPTION_CELL_SHIFT 7          /* one possible region per 128 m cell */
#define WORLD_CORRUPTION_SAFE_RADIUS FX_INT(70) /* no region reaches the spawn clearing */

typedef struct CorruptionSample {
    u8 kind;        /* Corruption */
    fx strength;    /* 0 at the edge .. 1 in the heart */
} CorruptionSample;

CorruptionSample world_corruption(u64 world_seed, fx x, fx z);

/* Broad, seeded land types. They change tree cover, ground clutter and the
 * colour of the terrain, while corruption remains a separate layer. */
typedef enum WorldBiome {
    WORLD_BIOME_MOOR = 0,     /* open, rocky ground with long sight lines */
    WORLD_BIOME_GROVE,        /* bright deciduous clearings */
    WORLD_BIOME_WOODLAND,     /* the ordinary mixed forest */
    WORLD_BIOME_THICKET,      /* close conifers, brambles and ambushes */
    WORLD_BIOME_COUNT
} WorldBiome;

WorldBiome world_biome(u64 world_seed, fx x, fx z);

/* How thick the woods are, approximately 0.12 .. 0.95 (for the map). */
fx  world_forest_density(u64 world_seed, fx x, fx z);

/* Hunting grounds are fixed arenas in the seeded world. They are separate
 * from ruins and crypts: walking into one wakes a pack, and clearing it is
 * remembered by the simulation (sim_mobs.c). */
#define WORLD_ENCOUNTER_CELL_SHIFT  6                 /* 64 m cells */
#define WORLD_ENCOUNTER_CELL_METRES (1 << WORLD_ENCOUNTER_CELL_SHIFT)
#define WORLD_ENCOUNTER_SAFE_RADIUS FX_INT(85)

typedef enum WorldEncounterKind {
    WORLD_ENCOUNTER_NONE = 0,
    WORLD_ENCOUNTER_PACK,
    WORLD_ENCOUNTER_ELITE,
    WORLD_ENCOUNTER_PUZZLE,       /* no pack: old stones with a puzzle (sim/puzzle.h) */
    WORLD_ENCOUNTER_KIND_COUNT
} WorldEncounterKind;

typedef struct WorldEncounter {
    u8  kind;                 /* WorldEncounterKind */
    i32 cell_x, cell_z;
    fx  x, z;                 /* arena centre */
    fx  radius;               /* clear ground around the centre */
} WorldEncounter;

static inline i32 world_encounter_coord(fx v) { return v >> (FX_SHIFT + WORLD_ENCOUNTER_CELL_SHIFT); }

/* Where a cell's arena would be and what the seed wants there, before
 * anything about the ground is known (hashes only). */
WorldEncounter world_encounter_spot(u64 world_seed, i32 cell_x, i32 cell_z);
WorldEncounter world_encounter_candidate(u64 world_seed, i32 cell_x, i32 cell_z);
WorldEncounter world_encounter(u64 world_seed, i32 cell_x, i32 cell_z);

/* Ground height in metres at (x, z): hills, the mountains of
 * highlands.h, and meandering river valleys carved cleanly
 * below WORLD_WATER_LEVEL. */
#define WORLD_WATER_LEVEL       (-FX_RATIO(18, 10))  /* -1.8 m water surface */
#define WORLD_RIVER_HALF_WIDTH  FX_RATIO(55, 10)     /* ~11 m wide rivers */
#define WORLD_BANK_WIDTH        FX_INT(7)            /* wet shingle & reed bank */
fx  world_river_distance(u64 world_seed, fx x, fx z);
fx  world_height(u64 world_seed, fx x, fx z);
/* The same before anybody built here: without the level ground under
 * buildings (plots.h). What stands where is decided on this. */
fx  world_height_unbuilt(u64 world_seed, fx x, fx z);

/* The solid ground: that land cut into columns WORLD_BLOCK wide whose tops
 * are whole blocks. Everything that walks, falls or flies meets these, and
 * the voxel look draws the same ones. A column's height is that of the land
 * at its middle, read between the points of the metre grid. */
#define WORLD_BLOCK             FX_RATIO(1, 4)
#define WORLD_BLOCKS_PER_METRE  4
fx  world_block_top(u64 world_seed, fx x, fx z);
/* The same from the land at the four corners of the square metre a column
 * stands in; (i, j) is its place in there, 0..3. In blocks. */
i32 world_block_level(fx h00, fx h10, fx h01, fx h11, i32 i, i32 j);

/* Brooks: narrow streams that wind through the forest between the rivers,
 * in long stretches that rise from a spring and sink away again. Their bed
 * follows the land, a little below it, so they run downhill wherever the land
 * does and tumble over terrace steps. */
#define WORLD_BROOK_HALF_WIDTH  FX_RATIO(12, 10)     /* the wet bed */
#define WORLD_BROOK_OUTER       FX_RATIO(36, 10)     /* bed and banks */
#define WORLD_BROOK_WATER_DEPTH FX_RATIO(3, 10)      /* above the bed at the centre line */
typedef struct BrookSample {
    fx dist;       /* from the centre line, metres */
    fx strength;   /* 0: no brook here .. 1: full depth */
    fx cx, cz;     /* the nearest centre-line point */
    fx dx, dz;     /* the brook's direction there (unit; not yet downhill) */
} BrookSample;
BrookSample world_brook(u64 world_seed, fx x, fx z);
/* Conservative: false only if no brook comes near the rectangle. */
bool world_brook_in_rect(u64 world_seed, fx x0, fx z0, fx x1, fx z1);
/* The lane the land keeps open for a brook, water or not: 0 where there is
 * none, else how far it has opened, and the metres to it (at most reach). */
fx world_brook_lane(u64 world_seed, fx x, fx z, fx reach, fx *distance);
/* Distance to a brook's centre line, or a kilometre where there is none. */
fx  world_brook_distance(u64 world_seed, fx x, fx z);

/* How dark and old the forest is here: 0 the friendly groves and meadows,
 * 1 the deep black woods where nothing sings. Corruption adds to it. */
fx  world_gloom(u64 world_seed, fx x, fx z);

/* Height before cascades reshape it (cascade.c checks their ground). */
fx  world_height_uncascaded(u64 world_seed, fx x, fx z);

/* The height difference across a circle: its middle and four points around
 * it. Tells level ground from a hillside. */
fx  world_ground_rise(u64 world_seed, fx x, fx z, fx radius);

/* Chunk index that contains a coordinate (floor division). */
static inline i32 world_chunk_coord(fx v) { return v >> (FX_SHIFT + WORLD_CHUNK_SHIFT); }

/* Fills 'out' with every prop of one chunk, always in the same order.
 * Returns the number written. */
u32 world_chunk_props(u64 world_seed, i32 cx, i32 cz, WorldProp *out, u32 max);

/* The circle queries know what stands on the land as endless columns: trees,
 * rocks, the pieces of sites. Buildings are solid block by block instead, with
 * rooms and storeys, and answer in plots.h; world_circle_blocked, which looks
 * for free ground to put something on, keeps clear of them altogether. */

/* Pushes a circle out of solid props and removes velocity into them.
 * Returns true if it touched anything. */
bool world_resolve_circle(u64 world_seed, Vec3fx *pos, Vec3fx *vel, fx radius);

/* True if a circle overlaps a solid prop (used by projectiles). */
bool world_circle_blocked(u64 world_seed, Vec3fx pos, fx radius);

/* Felled trees. The forest is a pure function of the seed; the trees that
 * something heavy ploughed through are the only state, kept by the sim
 * (SimState.felled, hashed). A tree is named by its chunk and its place in
 * world_chunk_props' order. The list is a ring: past WORLD_MAX_FELLED the
 * oldest tree stands again, by then far behind the run. */
#define WORLD_MAX_FELLED 256

typedef struct FelledTree {
    i32   cx, cz;
    u16   index;
    Angle fall_yaw;    /* the way it went down */
    u32   tick;        /* when */
} FelledTree;

typedef struct WorldFelled {
    u32        count;  /* total ever felled; slot = count % WORLD_MAX_FELLED */
    FelledTree trees[WORLD_MAX_FELLED];
} WorldFelled;

typedef struct WorldPropRef {
    i32       cx, cz;
    u16       index;
    WorldProp prop;
} WorldPropRef;

static inline bool world_prop_is_tree(PropKind k)
{
    return k <= PROP_TREE_DEAD_B || (k >= PROP_TREE_SPOOKY_A && k <= PROP_TREE_SPOOKY_EYES) ||
           k == PROP_TREE_ANCIENT || k == PROP_TREE_ANCIENT_DARK;
}

/* Bit i of mask (128 bits) set: prop i of chunk (cx, cz) is felled. */
void world_felled_mask(const WorldFelled *felled, i32 cx, i32 cz, u64 mask[2]);

/* The collision queries above, with felled trees gone. ignore_trees also
 * looks past the standing ones (something that will knock them down). */
bool world_resolve_circle_felled(u64 world_seed, Vec3fx *pos, Vec3fx *vel, fx radius, const WorldFelled *felled);
/* What ends below pos->y is passed over: a bolt above a fence, a mage on a
 * bridge above a rock. */
bool world_resolve_circle_above(u64 world_seed, Vec3fx *pos, Vec3fx *vel, fx radius, const WorldFelled *felled);
bool world_circle_blocked_felled(u64 world_seed, Vec3fx pos, fx radius, const WorldFelled *felled, bool ignore_trees);

/* Standing trees whose trunk overlaps a circle, in a fixed order. */
u32 world_trees_in_circle(u64 world_seed, fx x, fx z, fx radius, const WorldFelled *felled,
                          WorldPropRef *out, u32 max);

#endif
