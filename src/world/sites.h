/* sites.h - roads, ruins, castles and crypt entrances, all from the seed.
 *
 * The land is cut into 128 m site cells. Every cell has one road node at a
 * jittered spot; a road may join it to the node east and south of it, so the
 * roads form a loose, wobbly net with dead ends, like old cart tracks. The
 * spawn clearing is always a crossroads: its node sits at the origin and all
 * four roads out of it exist.
 *
 * Some cells also hold a site a little off their node, its gate facing the
 * node, with a short track leading to it:
 *   - a ruin: what is left of a chapel, a farm or a tower;
 *   - a castle: curtain walls, towers, a keep and a yard full of houses, some
 *     still held, others deserted for a century. It takes the largest place
 *     its cell has, and cells beside it stay clear of it;
 *   - a crypt: a mausoleum over stairs into a dungeon, guarded (sim_sites.c);
 *   - a cave: a dark mouth in a crag of its own (highlands.c), leading down
 *     into caverns. Nobody guards it.
 *
 * Settlements sit right on a crossroads instead, and grow along its roads
 * (settlements.c):
 *   - a village: cottages, farms and barns facing the roads, a well on the
 *     green, and what trades it can feed: tavern, smithy, library, chapel;
 *   - a town: taller houses, a market, a library, a chapel and a gallows
 *     inside a wall that follows the hill, a gate where each road comes in.
 * They stand on the land as it is: every house has its own level (plots.h).
 * All four roads out of a settlement exist, no two settlements are
 * neighbours, and ruins, castles and crypts keep clear of them. Some
 * settlements are deserted: dark windows, burnt houses, broken walls.
 *
 * Like the forest, none of this is stored. Sites and their wall pieces are
 * pure functions of (world seed, cell), so the sim and the renderer agree,
 * and nothing needs saving or hashing. Any change here: bump SIM_VERSION.
 */
#ifndef PG_SITES_H
#define PG_SITES_H

#include "buildings.h"

#define SITE_CELL_SHIFT     7                    /* 128 m cells */
#define SITE_CELL_METRES    (1 << SITE_CELL_SHIFT)
#define SITE_SAFE_RADIUS    FX_INT(90)           /* no site this close to the spawn */
#define SITE_MAX_RADIUS     FX_INT(66)           /* the largest footprint (a town) */
#define SITE_MAX_PIECES     160
#define SITE_MAX_BUILDINGS  80
#define ROAD_HALF_WIDTH     FX_RATIO(21, 10)     /* roads are a little over 4 m wide */
#define ROAD_FAR            FX_INT(16)           /* distances never report more */

typedef enum SiteKind {
    SITE_NONE = 0,
    SITE_RUIN,
    SITE_CASTLE,
    SITE_CRYPT,
    SITE_VILLAGE,
    SITE_TOWN,
    SITE_CAVE,
    SITE_KIND_COUNT
} SiteKind;

typedef struct Site {
    u8    kind;          /* SiteKind */
    i32   cell_x, cell_z;
    fx    x, z;          /* centre */
    Angle yaw;           /* the gate faces along (sin yaw, cos yaw) */
    fx    radius;        /* footprint: no trees inside */
    u32   layout_seed;   /* walls, breaches and towers come from it */
} Site;

static inline bool site_is_settlement(const Site *s) { return s->kind == SITE_VILLAGE || s->kind == SITE_TOWN; }

/* Something lies below it (dungeon.h). */
static inline bool site_has_depths(const Site *s) { return s->kind == SITE_CRYPT || s->kind == SITE_CAVE; }

/* A deserted settlement: its people are gone (dark windows, burnt houses). */
bool world_settlement_deserted(const Site *s);

/* A settlement's name, e.g. "Grauweiler" or "Saint-Morvaux", from its
 * layout seed. Writes at most 'size' bytes including the terminator. */
void world_settlement_name(const Site *s, char *out, u32 size);

static inline i32 world_site_cell(fx v) { return v >> (FX_SHIFT + SITE_CELL_SHIFT); }

/* The site of one cell; kind is SITE_NONE for an empty cell. */
/* True for a site up in the mountains, where no road leads. */
bool world_site_in_wilds(u64 world_seed, const Site *site);
Site world_site(u64 world_seed, i32 cell_x, i32 cell_z);

/* Where the way down lies (a crypt's stairs inside the mausoleum, the dark
 * end of a cave's mouth), and the spot in front of it where the mage comes
 * back out. */
Vec3fx world_crypt_stairs(const Site *crypt);
Vec3fx world_crypt_front(const Site *crypt);

/* A cave's way in: a slot this wide, cut this deep into its crag. */
#define CAVE_SLOT_HALF_WIDTH FX_RATIO(17, 10)
#define CAVE_SLOT_DEPTH      FX_INT(7)
/* The land keeps this much clear of the way in; the rock fills the gap. */
#define CAVE_SLOT_MARGIN     FX_RATIO(13, 10)

/* ---------------------------------------------------- buildings and pieces */

/* A site is laid out as buildings (buildings.h), made of the land's own
 * blocks, and as pieces: the small things between them, and the old stones of
 * crypts and caves, which are plain shapes turned any way. */

typedef enum PieceKind {
    PIECE_WALL,      /* box: half_length along yaw, half_width across */
    PIECE_TOWER,     /* round: half_width is the radius */
    PIECE_PILLAR,    /* round */
    PIECE_RUBBLE,    /* a low heap of stones, walk-over */
    PIECE_LINTEL,    /* box resting on pillars, high enough to walk under */
    PIECE_STAIRS,    /* the dark way down in a crypt, walk-over */
    PIECE_GRAVE,     /* box: a small headstone */
    /* settlement pieces: 'variant' is the SettleModel drawn for them */
    PIECE_BUILDING,  /* box: stalls, fences, carts */
    PIECE_POST,      /* round: lantern posts, barrels */
    PIECE_CLUTTER,   /* walk-over: hay, scarecrows */
    /* cave pieces */
    PIECE_ROCK,      /* box: living rock beside the way in */
    PIECE_VAULT,     /* the rock roof over it and the dark below, walk-under */
} PieceKind;

/* What stands about in settlements (assets/settlement, made in Blender by
 * tools/gen_settlement_assets.py). Every model is built to the footprint in
 * settle_model_size, so the sim's boxes and the drawn walls agree. */
typedef enum SettleModel {
    SM_STALL, SM_FENCE, SM_BARRELS, SM_CRATES, SM_HAY, SM_CART, SM_LANTERN, SM_GALLOWS, SM_SCARECROW,
    SM_COUNT
} SettleModel;

typedef struct SettleModelSize {
    const char *file;     /* in assets/settlement, without .glb */
    fx width, depth;      /* footprint: across, and along the facing (round: width = diameter) */
    fx height;
} SettleModelSize;

const SettleModelSize *settle_model_size(SettleModel m);

typedef struct SitePiece {
    u8    kind;      /* PieceKind */
    Angle yaw;
    fx    x, z;
    fx    half_length, half_width;
    fx    base, height;  /* bottom above the ground at (x, z), and height */
    u8    variant;       /* SettleModel for settlement pieces, else 0 */
} SitePiece;

/* Only these block movement and projectiles (as infinitely tall columns). */
static inline bool piece_is_solid(const SitePiece *p)
{
    return p->kind == PIECE_WALL || p->kind == PIECE_TOWER || p->kind == PIECE_PILLAR ||
           p->kind == PIECE_BUILDING || p->kind == PIECE_POST || p->kind == PIECE_ROCK || p->kind == PIECE_GRAVE;
}

/* Solid boxes; the other solid pieces are round (radius half_width). */
static inline bool piece_is_box(const SitePiece *p)
{
    return p->kind == PIECE_WALL || p->kind == PIECE_BUILDING || p->kind == PIECE_ROCK || p->kind == PIECE_GRAVE;
}

typedef struct SiteLayout {
    u32       piece_count, building_count;
    SitePiece pieces[SITE_MAX_PIECES];
    Building  buildings[SITE_MAX_BUILDINGS];   /* number is the place in here */
} SiteLayout;

/* What stands on a site, always in the same order. Pieces a road runs through
 * have crumbled away, so roads are never blocked. From a small per-thread
 * cache: collision asks for the same town many times a tick. Valid until the
 * next call on this thread. */
const SiteLayout *world_site_layout(u64 world_seed, const Site *site);

/* Only the buildings, copied out. */
u32 world_site_buildings(u64 world_seed, const Site *site, Building *out, u32 max);

/* ------------------------------------------------------------------ roads */

/* Whose bridge it is, where a road has one. */
typedef enum RoadBridge {
    BRIDGE_NONE = 0,
    BRIDGE_FORSAKEN,     /* the settlement it led to is deserted */
    BRIDGE_OF_THE_ROAD,  /* nobody lives near */
    BRIDGE_OF_VILLAGE,
    BRIDGE_OF_TOWN,
} RoadBridge;

typedef struct RoadSegment {
    fx  ax, az, bx, bz;
    u32 wobble_seed;   /* bends the straight line by a few metres */
    u8  bridge;        /* RoadBridge: this stretch lies on a bridge (bridges.h) */
} RoadSegment;

#define ROAD_MAX_NEAR 96

/* Every road segment that can pass through site cell (cell_x, cell_z),
 * tracks to sites included, in a fixed order. */
u32 world_roads_near(u64 world_seed, i32 cell_x, i32 cell_z, RoadSegment *out, u32 max);

/* The same, and every road that comes within ROAD_AROUND of the cell. */
#define ROAD_AROUND     FX_INT(64)
#define ROAD_MAX_AROUND 160
u32 world_roads_around(u64 world_seed, i32 cell_x, i32 cell_z, RoadSegment *out, u32 max);

/* A road never strays further than this from the line between its ends. */
#define ROAD_MAX_BEND FX_INT(5)

/* Distance from (x, z) to the centre line of one segment, at most ROAD_FAR,
 * or at most 'limit'. */
fx  road_segment_distance(const RoadSegment *road, fx x, fx z);
fx  road_segment_distance_within(const RoadSegment *road, fx x, fx z, fx limit);

/* Distance to the nearest road centre line, at most ROAD_FAR. */
fx  world_road_distance(u64 world_seed, fx x, fx z);

#endif
