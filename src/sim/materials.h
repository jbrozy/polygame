/* materials.h - what crafting is made of, and which monster carries it.
 *
 * A material is a number in the mage's pouch: no bag space, no walking back.
 * It comes from three places:
 *
 *   monsters   every kind has its own drops (material_drops): wolves carry
 *              pelts, trolls hide. Whoever wants a set knows what to hunt.
 *   the land   what grows up in the blight or the hex carries its mark.
 *   markets    wood, herbs, cloth, tools, iron and pelts are goods of the
 *              villages (economy.h). Wood, cloth and tools come from nowhere
 *              else, so what a village makes decides what the mage can craft.
 *
 * Every value changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_MATERIALS_H
#define PG_MATERIALS_H

#include "../core/base.h"
#include "../world/world.h"
#include "mobs.h"

typedef enum MaterialId {
    MATERIAL_NONE = 0,
    /* goods of the villages' markets */
    MATERIAL_WOOD, MATERIAL_HERBS, MATERIAL_CLOTH, MATERIAL_TOOLS, MATERIAL_IRON, MATERIAL_PELT,
    /* monsters only */
    MATERIAL_BONE, MATERIAL_GRAVECLOTH, MATERIAL_WISPLIGHT, MATERIAL_TROLLHIDE, MATERIAL_STORMGLASS,
    MATERIAL_ROT_RESIN, MATERIAL_HEX_SILVER,          /* corrupted land */
    MATERIAL_LORD_BONE, MATERIAL_KING_SHARD, MATERIAL_WYRM_SCALE,   /* bosses */
    MATERIAL_ROT_HEART, MATERIAL_CRONE_FEATHER, MATERIAL_TROLL_HEART,
    MATERIAL_COUNT
} MaterialId;

#define MATERIAL_PILE_MAX 999u

typedef struct MaterialDef {
    const char *name;     /* German, like everything about crafting outside an item's own text */
    const char *source;   /* where to look for it */
    u8 rarity;            /* Rarity, for its colour */
    i8 good;              /* Good a market trades it as, -1 = no market knows it */
} MaterialDef;

typedef struct MaterialDrop {
    u8 material;          /* MaterialId */
    u8 percent;
    u8 min, max;
} MaterialDrop;

#define MATERIAL_DROPS_MAX 3

typedef struct MobDrops {
    MaterialDrop material[MATERIAL_DROPS_MAX];
    u8  accessory;            /* AccessoryId this kind alone carries, 0 = none */
    u16 accessory_permille;   /* before the elite bonus */
} MobDrops;

const MaterialDef *material_def(MaterialId id);
const MobDrops    *mob_drops(MobKind kind);
/* What the land itself adds to its monsters. */
MaterialDrop       land_drop(Corruption land);

/* Elites carry more: a multiplier on counts and on the accessory's chance. */
u32 material_elite_factor(u32 elite_rank);

#endif
