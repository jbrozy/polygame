/* village_plan.h - a village or town as its people know it: where they live,
 * where there is work, and how to walk there without bumping into a house.
 *
 * Like everything in src/world a plan is a pure function of (world seed,
 * site). It is worked out from the site's buildings and pieces (sites.h) and
 * the solid things around them, and kept in a small per-thread cache, because
 * the villagers ask for it many times a tick. Working one out takes a tenth of
 * a second or more, so the game has a worker thread do it while the mage is
 * still far off (village_plan_make, village_plan_adopt). Whether that was in
 * time changes nothing but the frame rate: the plan is the same.
 *
 * A place is a spot to stand on with a direction to face. Behind each place in
 * the open lies a map of the village that says, for every half metre, which
 * way to step to get there, so walking costs a look-up and nobody gets stuck.
 * A place inside a building has a doorstep and a route from there: points to
 * walk through in straight lines, over floors and stairs.
 *
 * Any change here changes where villagers go: bump SIM_VERSION.
 */
#ifndef PG_VILLAGE_PLAN_H
#define PG_VILLAGE_PLAN_H

#include "../core/base.h"
#include "../core/fixed.h"
#include "sites.h"

typedef enum PlaceKind {
    PLACE_HOME = 0,   /* the doorstep of a house with beds, facing out */
    PLACE_DOOR,       /* the doorstep of any other building, the edge of a field */
    /* in a building, or on a field: reached over its doorstep */
    PLACE_BED,        /* beside it, one per sleeper */
    PLACE_TABLE, PLACE_HEARTH, PLACE_COUNTER, PLACE_ANVIL, PLACE_LECTERN, PLACE_ALTAR,
    PLACE_FIELD,
    /* in the open */
    PLACE_WELL,
    PLACE_STALL,      /* behind a market stall, facing the buyers */
    PLACE_YARD,       /* barrels, crates, a cart: something to mend */
    PLACE_GATE,       /* where a road leaves the village, facing out */
    PLACE_EDGE,       /* the edge of the wood, facing the trees */
    PLACE_GREEN,      /* open ground round the crossroads, to meet and talk */
    PLACE_KIND_COUNT
} PlaceKind;

typedef struct VillagePlace {
    u8    kind;       /* PlaceKind */
    u8    door;       /* the place of its doorstep; a place in the open is its own */
    Angle yaw;        /* which way somebody standing here looks */
    fx    x, y, z;    /* y counts only behind a doorstep */
    u16   route;      /* VillagePlan.route[route ..]: from the doorstep to here */
    u16   route_count;
} VillagePlace;

#define VILLAGE_MAX_PLACES 240                 /* a place is a byte in the sim, 255 is none */
#define VILLAGE_MAX_ROUTE  12000
#define VILLAGE_TILE       FX_HALF

typedef struct VillagePlan {
    Site         site;
    fx           x0, z0;                       /* corner of tile (0, 0) */
    i32          side;                         /* tiles along each edge */
    u32          house_count;                  /* place[0 .. house_count - 1] are the homes */
    u32          place_count;
    u32          route_points;
    VillagePlace place[VILLAGE_MAX_PLACES];
    Vec3fx       route[VILLAGE_MAX_ROUTE];
} VillagePlan;

/* The plan of a settlement. Valid until this thread has asked for several others. */
const VillagePlan *village_plan(u64 world_seed, const Site *site);

/* The same, prepared elsewhere: make it on any thread, then adopt it on the
 * one that will ask for it, which owns it from then on. */
typedef struct PlanCache PlanCache;
PlanCache *village_plan_make(u64 world_seed, const Site *site);
void       village_plan_adopt(PlanCache *made);
bool       village_plan_known(u64 world_seed, const Site *site);   /* to this thread */

/* Somebody can stand here. */
bool village_open(const VillagePlan *plan, fx x, fx z);

/* Somebody can walk from one point straight to the other. */
bool village_clear(const VillagePlan *plan, fx x0, fx z0, fx x1, fx z1);

/* Where to walk next, in a straight line, to get from (x, z) in the open to a
 * place in the open. */
void village_way(const VillagePlan *plan, u32 place, fx x, fx z, fx *out_x, fx *out_z);

/* Of a kind of place, how many there are, and the n-th of them (-1: none). */
u32  village_places_of(const VillagePlan *plan, PlaceKind kind);
int  village_place_of(const VillagePlan *plan, PlaceKind kind, u32 n);

/* From a point of a building one can step over to the route of another place
 * in it without going back to the door: the next point of that route, or -1. */
int  village_join(const VillagePlan *plan, u32 place, Vec3fx at);

/* The settlement people live in at a site cell, if there is one. */
bool village_in_cell(u64 world_seed, i32 cell_x, i32 cell_z, Site *out);

/* The one nearest to the start of the run. False: there is none near enough. */
bool village_nearest_to_start(u64 world_seed, Site *out);

#endif
