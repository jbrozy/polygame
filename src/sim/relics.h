/* relics.h - violet items with a will of their own.
 *
 * Affixes make a spell bigger; a relic makes it different. A violet item
 * can carry one relic (Item.relic): a fixed rule that changes how spells
 * behave, the way a spell rune does, but for every spell the mage casts.
 * Relics fold into the same SpellEffects the altar resolves (relic_apply),
 * so they stack with spell runes and with each other: a Crown of Splinters
 * adds splinters, a Converging Lens melts every splinter into the main hit.
 * The few that need more than SpellEffects (a counter, a health price, an
 * explosion on crits) are asked for by name with relic_worn.
 *
 * Each relic belongs to one item slot, so the mage wears at most one per
 * slot and every slot offers a choice of two. A relic item rolls one affix
 * fewer than a plain violet item: the rule is the price.
 *
 * Every value here changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_RELICS_H
#define PG_RELICS_H

#include "../core/rng.h"
#include "items.h"
#include "spellcraft.h"

typedef enum RelicId {
    RELIC_NONE = 0,
    RELIC_FOURTH_BELL,       /* staff:  every 4th cast of a spell hits twice as hard, no cooldown */
    RELIC_RIMECALL_ROD,      /* staff:  lightning chills, chilled foes freeze           */
    RELIC_TOLLING_HOOD,      /* hood:   every spell echoes, casting is slower           */
    RELIC_CROWN_OF_SPLINTERS,/* hood:   bolts, strikes and zones split                  */
    RELIC_PYREKEEPER_SHROUD, /* robe:   kills spread fire, area spells ignite           */
    RELIC_GRAVEWARDEN_SHROUD,/* robe:   necrotic kills raise the dead, necrotic hits leech */
    RELIC_SHADOWSTRIDE,      /* boots:  dashing casts the primary spell                 */
    RELIC_STILLWATER,        /* boots:  standing still hits harder, moving hits softer  */
    RELIC_THUNDERBOUND_COIL, /* ring:   projectiles arc to more foes                    */
    RELIC_SHATTERED_MIRROR,  /* ring:   crits burst around the target                   */
    RELIC_SANGUINE_COVENANT, /* amulet: spells recharge twice as fast, casting costs health */
    RELIC_CONVERGING_LENS,   /* amulet: splinters melt into the main hit (applied last) */
    RELIC_COUNT
} RelicId;

typedef struct RelicDef {
    const char *name;
    const char *rule;   /* what it does, one line */
    const char *lore;   /* a line of flavour */
    u8 slot;            /* ItemSlot it rolls on */
} RelicDef;

/* The numbers, shared by the sim and the tooltips. */
#define RELIC_BELL_EVERY          4u    /* Fourth Bell: the 4th cast rings          */
#define RELIC_BELL_MORE           100u  /* ... and deals this % more damage         */
#define RELIC_RIME_CHILL          30u
#define RELIC_RIME_FREEZE_TICKS   45u
#define RELIC_TOLL_ECHO           40u   /* Tolling Hood: echo at this % ...         */
#define RELIC_TOLL_CAST_SPEED     (-20) /* ... for this % more cast speed           */
#define RELIC_CROWN_SPLINTERS     2u
#define RELIC_CROWN_DAMAGE        55u
#define RELIC_PYRE_DAMAGE         40u
#define RELIC_PYRE_IGNITE         25u
#define RELIC_GRAVE_RAISE         30u
#define RELIC_GRAVE_LEECH         4u
#define RELIC_STILL_MORE          40
#define RELIC_STILL_LESS          (-15)
#define RELIC_COIL_ARCS           2u
#define RELIC_COIL_DAMAGE         45u
#define RELIC_MIRROR_DAMAGE       60u   /* Shattered Mirror: % of the crit ...      */
#define RELIC_MIRROR_RADIUS       FX_RATIO(25, 10)   /* ... to foes this close     */
#define RELIC_COVENANT_CAST_SPEED 100   /* % more cast speed: cooldowns halve       */
#define RELIC_COVENANT_HEALTH     3u    /* % of max health per cast, never below 1  */
#define RELIC_LENS_EFFICIENCY     75u   /* % of the splinters' damage kept          */

/* Chance in percent that a violet drop carries a relic, before world stage. */
#define RELIC_BASE_PERCENT        20u
#define RELIC_PERCENT_PER_STAGE   5u

const RelicDef *relic_def(RelicId id);

/* A relic for this item slot, picked evenly among the slot's relics. */
RelicId relic_roll(Rng *rng, ItemSlot slot);

/* Is the relic on the item worn in its slot? */
bool relic_worn(const Item equipped[ITEM_SLOT_COUNT], RelicId id);

/* What the worn relics do to the spell in a loadout slot. `still` is true
 * while the mage stands still (Stillwater). Called after spellcraft_resolve. */
void relic_apply(const Item equipped[ITEM_SLOT_COUNT], u32 loadout_slot, const SpellDef *def,
                 bool still, SpellEffects *eff);

#endif
