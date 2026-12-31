/* items.h - gear: green, blue and violet items with rolled affixes.
 *
 * An item is a base slot, a rarity, an item level and a few affixes. Affixes
 * are rows in a table (items.c): which stat they touch, how, which slots can
 * roll them, and how their range grows with item level. Item level has no cap,
 * so gear keeps getting better as long as the run goes on.
 *
 * Items are plain data and live inside SimState (bag, equipment, loot on the
 * ground). They are generated only from an Rng in SimState, so drops are part
 * of the deterministic run: same seed and inputs, same loot.
 */
#ifndef PG_ITEMS_H
#define PG_ITEMS_H

#include "../core/base.h"
#include "../core/rng.h"
#include "stats.h"

typedef enum ItemSlot {
    ITEM_SLOT_STAFF,
    ITEM_SLOT_HOOD,
    ITEM_SLOT_ROBE,
    ITEM_SLOT_BOOTS,
    ITEM_SLOT_RING,
    ITEM_SLOT_AMULET,
    ITEM_SLOT_COUNT,
    ITEM_SLOT_ACCESSORY = ITEM_SLOT_COUNT   /* worn beside the gear, not in a slot of it (accessories.h) */
} ItemSlot;

#define ACCESSORY_SLOTS 5   /* places to wear one; sim_accessory_slots says how many are open */

typedef enum Rarity {
    RARITY_GREEN,
    RARITY_BLUE,
    RARITY_VIOLET,
    RARITY_COUNT
} Rarity;

typedef enum AffixId {
    AFFIX_NONE = 0,
    AFFIX_FLAT_HEALTH,
    AFFIX_INC_HEALTH,
    AFFIX_INC_MOVE_SPEED,
    AFFIX_INC_DAMAGE,
    AFFIX_INC_PROJECTILE_DAMAGE,
    AFFIX_INC_MELEE_DAMAGE,
    AFFIX_INC_AREA_DAMAGE,
    AFFIX_FLAT_DAMAGE,
    AFFIX_INC_CAST_SPEED,
    AFFIX_FLAT_CRIT_CHANCE,
    AFFIX_FLAT_CRIT_MULTIPLIER,
    AFFIX_INC_PROJECTILE_SPEED,
    AFFIX_INC_AREA,
    AFFIX_INC_ITEM_RARITY,
    AFFIX_INC_MINION_DAMAGE,
    AFFIX_INC_PHYSICAL_DAMAGE,
    AFFIX_INC_NECROTIC_DAMAGE,
    AFFIX_INC_LIGHTNING_DAMAGE,
    AFFIX_RES_PHYSICAL,
    AFFIX_RES_NECROTIC,
    AFFIX_RES_LIGHTNING,
    AFFIX_PENETRATION,
    AFFIX_COUNT
} AffixId;

#define ITEM_MAX_AFFIXES 5

typedef struct ItemAffix {
    u16 affix;   /* AffixId */
    u16 pad_;
    fx  value;
} ItemAffix;

typedef struct Item {
    u8  present;      /* 0 = empty slot */
    u8  slot;         /* ItemSlot */
    u8  rarity;       /* Rarity   */
    u8  affix_count;
    u32 item_level;
    u8  relic;        /* RelicId (relics.h), violet items only; 0 = none */
    u8  armor;        /* ArmorSet (armor.h) of a crafted hood, robe or boots; 0 = none */
    u8  accessory;    /* AccessoryId (accessories.h), with slot ITEM_SLOT_ACCESSORY; 0 = none */
    u8  pad_;
    ItemAffix affixes[ITEM_MAX_AFFIXES];
} Item;

typedef struct AffixDef {
    const char *text;       /* printf format for the value, e.g. "+%d Max Health" */
    u8  stat;               /* StatId */
    u8  op;                 /* ModOp  */
    u16 required_tags;
    u16 slot_mask;          /* bit per ItemSlot that may roll it */
    u16 weight;
    fx  min, max;           /* range at item level 1 */
    fx  growth;             /* range grows by this fraction per item level */
    bool percent;           /* display value * 100 */
} AffixDef;

const AffixDef *affix_def(AffixId id);
const char *item_slot_name(ItemSlot slot);
const char *rarity_name(Rarity r);

/* rarity_bonus is the STAT_ITEM_RARITY multiplier (1.0 = none). */
void item_generate(Item *out, Rng *rng, u32 item_level, fx rarity_bonus);
/* Same, but the rolled rarity is raised to at least min_rarity (elites,
 * bosses). With RARITY_GREEN it rolls exactly like item_generate. */
void item_generate_min(Item *out, Rng *rng, u32 item_level, fx rarity_bonus, Rarity min_rarity);
/* The full roll: a violet item carries a relic relic_percent of the time
 * (100 = always). item_generate_min uses RELIC_BASE_PERCENT. slot_mask: bit
 * per ItemSlot it may be. */
#define ITEM_ANY_SLOT  ((1u << ITEM_SLOT_COUNT) - 1u)
#define ITEM_ARMOR     ((1u << ITEM_SLOT_HOOD) | (1u << ITEM_SLOT_ROBE) | (1u << ITEM_SLOT_BOOTS))
void item_generate_ex(Item *out, Rng *rng, u32 item_level, fx rarity_bonus, Rarity min_rarity, u32 relic_percent, u32 slot_mask);
/* Adds up to `count` affixes, rolled as for an item of `as_slot`. */
void item_roll_affixes(Item *item, Rng *rng, ItemSlot as_slot, u32 count);

/* The loot filter (PlayerState.loot_filter): bits 0-1 the lowest rarity the
 * mage picks up, bits 2-7 one bit per ItemSlot to leave lying. Relics are
 * always picked up. Filtered items stay on the ground and fade out. */
#define LOOT_FILTER_RARITY_MASK 3u
#define LOOT_FILTER_SLOT_SHIFT  2u
static inline u8 loot_filter_make(Rarity min_rarity, u32 skip_slots)
{
    return (u8)(((u32)min_rarity & LOOT_FILTER_RARITY_MASK) | ((skip_slots & 63u) << LOOT_FILTER_SLOT_SHIFT));
}
static inline Rarity loot_filter_min_rarity(u8 filter) { return (Rarity)PG_MIN(filter & LOOT_FILTER_RARITY_MASK, (u32)RARITY_VIOLET); }
static inline bool loot_filter_skips_slot(u8 filter, ItemSlot slot) { return (filter >> (LOOT_FILTER_SLOT_SHIFT + slot)) & 1u; }
static inline bool loot_filter_accepts(u8 filter, const Item *item)
{
    if (!item->present) return false;
    if (item->relic) return true;
    return item->rarity >= loot_filter_min_rarity(filter) && !loot_filter_skips_slot(filter, (ItemSlot)item->slot);
}
void item_add_modifiers(const Item *item, ModifierList *list);

#endif
