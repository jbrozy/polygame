/* ladder.h - the boss ladder and the world stage.
 *
 * Six bosses stand in a fixed order. Each one slain in its turn raises the
 * world stage by one (SimState.world_stage, 0..WORLD_STAGE_MAX), and the
 * world answers: tougher and new monsters, corruption that bleeds further,
 * better loot, and the lair of the next boss. A boss out of turn (a debug
 * spawn, a second Crypt Lord) still drops its loot but moves nothing.
 *
 *   tier 0  Crypt Lord     below any crypt              -> stage 1
 *   tier 1  Hollow King    below a crypt, three sigils  -> stage 2
 *   tier 2  Drowned Wyrm   lair in a river              -> stage 3
 *   tier 3  Rot Mother     lair deep in the blight      -> stage 4
 *   tier 4  Storm Crone    lair deep in the hex         -> stage 5
 *   tier 5  Elder Troll    lair in the thicket          -> stage 6, the run is won
 *
 * Lairs in the open are pure functions of (world seed, tier): the same seed puts every
 * boss in the same place on every machine. The sim keeps the current lair
 * as a cache (hashed, so a desync there shows at once).
 *
 * Every number here changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_LADDER_H
#define PG_LADDER_H

#include "../core/fixed.h"
#include "mobs.h"
#include "../world/sites.h"

#define WORLD_STAGE_MAX   6u
#define LADDER_TIERS      WORLD_STAGE_MAX

typedef enum LairKind {
    LAIR_CRYPT = 0,   /* fought below a crypt (sim_sites.c): the lair is the crypt to go to */
    LAIR_RIVER,
    LAIR_BLIGHT,
    LAIR_HEX,
    LAIR_THICKET,
} LairKind;

typedef struct LadderRung {
    MobKind     boss;
    LairKind    lair;
    const char *stage_name;   /* what the world becomes once it falls */
    const char *omen;         /* one line when the stage rises */
} LadderRung;

struct SimState;

const LadderRung *ladder_rung(u32 tier);         /* NULL past the last tier */
int  ladder_tier_of(MobKind kind);               /* -1 if not on the ladder */
const char *world_stage_name(u32 stage);         /* stage 0 is "The Quiet Wood" */

/* Where the boss of this tier waits in the open. False for crypt tiers.
 * Searches outwards from a seeded anchor for the right land with room to
 * fight, then for any dry, open ground; the anchor is the last resort. */
bool ladder_find_lair(u64 world_seed, u32 tier, fx *x, fx *z);

/* The crypt to go to while the ladder's boss waits below one: the nearest to
 * `from` this run has not cleared, by a road if there is one. False if there is
 * none within CRYPT_SEARCH_CELLS. */
bool ladder_find_crypt(const struct SimState *sim, Vec3fx from, Site *out);
/* Does the ladder lead below a crypt now? Then the lair is that crypt. */
bool ladder_leads_below(const struct SimState *sim);

/* What the stage does to the world, in percent (100 = stage 0). */
u32  ladder_health_percent(u32 stage);
u32  ladder_damage_percent(u32 stage);
u32  ladder_gold_percent(u32 stage);
u32  ladder_rarity_percent(u32 stage);   /* scales blue and violet drop weight */
u32  ladder_item_levels(u32 stage);      /* added to every drop's item level */
u32  ladder_spawn_cap_bonus(u32 stage);  /* more monsters alive at once */
i32  ladder_corruption_bonus(u32 stage); /* percent added to corruption strength for packs */

/* Sim hooks (sim_mobs.c, sim_craft.c) */
void ladder_on_boss_slain(struct SimState *sim, MobKind kind, Vec3fx at);
void ladder_update(struct SimState *sim);          /* wakes the lair boss when the mage comes near */
void ladder_place_lair(struct SimState *sim);      /* where to go next; again once a crypt is cleared */
void ladder_set_stage(struct SimState *sim, u32 stage);   /* also moves the lair; debug and tests */

#endif
