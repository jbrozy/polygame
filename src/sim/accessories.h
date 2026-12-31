/* accessories.h - trinkets that change what the mage can do.
 *
 * Armor makes numbers, an accessory makes a difference: a second jump, a
 * dash that tramples, a life in reserve. The mage has places for a few of
 * them (sim_accessory_slots: more open as the run goes on) and wears each
 * kind once. Which ones to leave out is the build.
 *
 *   found      a kind of monster carries one of its own, rarely (materials.c)
 *   crafted    from materials at a workbench (crafting.c)
 *   combined   two accessories into one that does both and a little more:
 *              the way to fit more than the places allow
 *
 * An accessory is an Item with slot ITEM_SLOT_ACCESSORY: it lies in the bag,
 * drops and is sold like gear, and rolls one affix of an amulet.
 *
 * What all worn ones do together is folded into one AccessoryEffects. The
 * same rule twice (a part and its combination) does not add up.
 *
 * Every value here changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_ACCESSORIES_H
#define PG_ACCESSORIES_H

#include "../core/rng.h"
#include "items.h"

typedef enum AccessoryId {
    ACCESSORY_NONE = 0,
    /* found */
    ACCESSORY_PACK_FANG,       /* wolves: the dash comes back sooner            */
    ACCESSORY_BOTTLED_WISP,    /* wisps: a second jump in the air               */
    ACCESSORY_RAMMING_TUSK,    /* boars: the dash tramples                      */
    ACCESSORY_TROLL_BLOOD,     /* trolls: wounds close quickly                  */
    ACCESSORY_GHOULS_HEART,    /* ghouls: kills heal                            */
    ACCESSORY_GRAVE_PENNY,     /* grave guards: more materials and gold         */
    ACCESSORY_BOTTLED_STORM,   /* storm wisps: being struck calls lightning     */
    ACCESSORY_LAST_BREATH,     /* crypt lords: survives one deadly blow         */
    /* crafted */
    ACCESSORY_MOTH_MANTLE,     /* glide while the jump button is held           */
    ACCESSORY_CLIMBING_CLAWS,  /* walls at twice the pace                       */
    ACCESSORY_LODESTONE,       /* loot comes to the mage                        */
    ACCESSORY_BRAMBLE_BAND,    /* blows tear at whoever stands close            */
    ACCESSORY_BONE_WHISTLE,    /* stronger minions                              */
    /* combined */
    ACCESSORY_STORMWINGS,      /* bottled wisp + moth mantle                    */
    ACCESSORY_HUNTSMANS_KIT,   /* pack fang + climbing claws                    */
    ACCESSORY_OLD_WOOD_HEART,  /* troll blood + ghoul's heart                   */
    ACCESSORY_THUNDERBRAMBLE,  /* bramble band + bottled storm                  */
    ACCESSORY_HOARDERS_CHAIN,  /* lodestone + grave penny                       */
    ACCESSORY_COUNT
} AccessoryId;

typedef struct AccessoryEffects {
    u8 air_jumps;        /* jumps left once off the ground            */
    u8 glide;            /* holding jump slows the fall               */
    u8 climb;            /* percent faster up a wall                  */
    u8 dash_quicker;     /* percent shorter dash recharge             */
    u8 trample;          /* dash: percent of the primary spell's hit  */
    u8 regen;            /* more health per regeneration tick         */
    u8 kill_heal;        /* percent of max health per kill            */
    u8 thorns;           /* percent of a blow, back at those close by */
    u8 storm;            /* percent of the primary spell's hit        */
    u8 magnet;           /* metres loot is drawn from                 */
    u8 more_materials;   /* percent                                   */
    u8 more_gold;        /* percent                                   */
    u8 last_breath;      /* percent of max health left                */
} AccessoryEffects;

#define ACCESSORY_MODS_MAX 2

typedef struct AccessoryMod {
    u8  stat, op;        /* StatId, ModOp */
    u16 tags;
    i32 percent;         /* hundredths; for a flat stat hundredths of a point too */
} AccessoryMod;

typedef struct AccessoryDef {
    const char *name;
    const char *rule;    /* what it does, one line */
    const char *lore;
    u8  rarity;          /* Rarity */
    AccessoryEffects effects;
    AccessoryMod mods[ACCESSORY_MODS_MAX];
} AccessoryDef;

#define ACCESSORY_THORNS_RADIUS   FX_RATIO(25, 10)
#define ACCESSORY_STORM_RADIUS    FX_INT(5)
#define ACCESSORY_STORM_TICKS     (60u * 4u)     /* a bottled storm gathers again */
#define ACCESSORY_BREATH_TICKS    (60u * 240u)   /* a last breath is drawn again  */
#define ACCESSORY_GLIDE_SPEED     FX_RATIO(18, 600)   /* 1.8 m/s down */
#define ACCESSORY_MAGNET_SPEED    FX_RATIO(14, 60)    /* 14 m/s towards the mage */

const AccessoryDef *accessory_def(AccessoryId id);
void accessory_generate(Item *out, Rng *rng, AccessoryId id, u32 item_level);

/* What the worn accessories do together: the strongest of each rule. */
AccessoryEffects accessory_effects(const Item worn[ACCESSORY_SLOTS]);
bool accessory_worn(const Item worn[ACCESSORY_SLOTS], AccessoryId id);
void accessory_add_modifiers(const Item *item, ModifierList *list);

#endif
