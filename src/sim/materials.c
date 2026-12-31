#include "materials.h"
#include "accessories.h"
#include "economy.h"
#include "elites.h"
#include "items.h"

static const MaterialDef MATERIALS[MATERIAL_COUNT] = {
    [MATERIAL_NONE]          = { "", "", RARITY_GREEN, -1 },
    [MATERIAL_WOOD]          = { "Holz",            "Holzfäller, auf dem Markt",             RARITY_GREEN,  GOOD_WOOD },
    [MATERIAL_HERBS]         = { "Kräuter",         "Kräutersammler, auf dem Markt",         RARITY_GREEN,  GOOD_HERBS },
    [MATERIAL_CLOTH]         = { "Tuch",            "Weber, auf dem Markt",                  RARITY_GREEN,  GOOD_CLOTH },
    [MATERIAL_TOOLS]         = { "Werkzeug",        "Schmied, auf dem Markt",                RARITY_GREEN,  GOOD_TOOLS },
    [MATERIAL_IRON]          = { "Eisen",           "Grabwachen, auf dem Markt",             RARITY_GREEN,  GOOD_IRON },
    [MATERIAL_PELT]          = { "Fell",            "Wölfe und Keiler, auf dem Markt",       RARITY_GREEN,  GOOD_PELTS },
    [MATERIAL_BONE]          = { "Knochen",         "Ghule, Grabwachen, Grabhunde",          RARITY_GREEN,  -1 },
    [MATERIAL_GRAVECLOTH]    = { "Leichentuch",     "Ghule und Grabunholde",                 RARITY_GREEN,  -1 },
    [MATERIAL_WISPLIGHT]     = { "Irrlichtglut",    "Irrlichter",                            RARITY_BLUE,   -1 },
    [MATERIAL_TROLLHIDE]     = { "Trollhaut",       "Trolle",                                RARITY_BLUE,   -1 },
    [MATERIAL_STORMGLASS]    = { "Sturmglas",       "Sturmirrlichter",                       RARITY_BLUE,   -1 },
    [MATERIAL_ROT_RESIN]     = { "Faulharz",        "Monster aus der Fäule",                 RARITY_BLUE,   -1 },
    [MATERIAL_HEX_SILVER]    = { "Hexensilber",     "Monster aus dem Hexenwald",             RARITY_BLUE,   -1 },
    [MATERIAL_LORD_BONE]     = { "Fürstenknochen",  "Gruftfürsten",                          RARITY_VIOLET, -1 },
    [MATERIAL_KING_SHARD]    = { "Kronsplitter",    "der Hohle König",                       RARITY_VIOLET, -1 },
    [MATERIAL_WYRM_SCALE]    = { "Lindwurmschuppe", "der Ertrunkene Lindwurm",               RARITY_VIOLET, -1 },
    [MATERIAL_ROT_HEART]     = { "Faulherz",        "die Rottmutter",                        RARITY_VIOLET, -1 },
    [MATERIAL_CRONE_FEATHER] = { "Sturmfeder",      "die Sturmhexe",                         RARITY_VIOLET, -1 },
    [MATERIAL_TROLL_HEART]   = { "Urtrollherz",     "der Urtroll",                           RARITY_VIOLET, -1 },
};

/* A boss carries enough of its trophy for a whole set (armor.c). */
static const MobDrops DROPS[MOB_KIND_COUNT] = {
    [MOB_GHOUL]        = { { { MATERIAL_BONE, 60, 1, 2 }, { MATERIAL_GRAVECLOTH, 35, 1, 1 } }, ACCESSORY_GHOULS_HEART, 15 },
    [MOB_WOLF]         = { { { MATERIAL_PELT, 70, 1, 2 } }, ACCESSORY_PACK_FANG, 15 },
    [MOB_WISP]         = { { { MATERIAL_WISPLIGHT, 80, 1, 2 } }, ACCESSORY_BOTTLED_WISP, 30 },
    [MOB_BOAR]         = { { { MATERIAL_PELT, 90, 2, 3 }, { MATERIAL_BONE, 40, 1, 1 } }, ACCESSORY_RAMMING_TUSK, 40 },
    [MOB_TROLL]        = { { { MATERIAL_TROLLHIDE, 100, 3, 5 }, { MATERIAL_BONE, 60, 2, 3 } }, ACCESSORY_TROLL_BLOOD, 80 },
    [MOB_GRAVE_GUARD]  = { { { MATERIAL_BONE, 80, 1, 3 }, { MATERIAL_IRON, 60, 1, 2 } }, ACCESSORY_GRAVE_PENNY, 30 },
    [MOB_BARROW_WIGHT] = { { { MATERIAL_GRAVECLOTH, 100, 2, 4 }, { MATERIAL_IRON, 50, 1, 2 } }, ACCESSORY_GRAVE_PENNY, 80 },
    [MOB_GRAVE_HOUND]  = { { { MATERIAL_BONE, 70, 1, 2 }, { MATERIAL_PELT, 30, 1, 1 } }, ACCESSORY_PACK_FANG, 20 },
    [MOB_STORM_WISP]   = { { { MATERIAL_STORMGLASS, 80, 1, 2 }, { MATERIAL_WISPLIGHT, 40, 1, 2 } }, ACCESSORY_BOTTLED_STORM, 40 },
    [MOB_BARROW_TROLL] = { { { MATERIAL_TROLLHIDE, 100, 4, 7 }, { MATERIAL_GRAVECLOTH, 60, 2, 3 } }, ACCESSORY_TROLL_BLOOD, 120 },
    [MOB_CRYPT_LORD]   = { { { MATERIAL_LORD_BONE, 100, 3, 4 }, { MATERIAL_IRON, 100, 4, 6 } }, ACCESSORY_LAST_BREATH, 250 },
    [MOB_HOLLOW_KING]  = { { { MATERIAL_KING_SHARD, 100, 8, 8 }, { MATERIAL_LORD_BONE, 100, 4, 6 } }, ACCESSORY_LAST_BREATH, 500 },
    [MOB_WATER_SNAKE]  = { { { MATERIAL_WYRM_SCALE, 100, 8, 8 } }, 0, 0 },
    [MOB_ROT_MOTHER]   = { { { MATERIAL_ROT_HEART, 100, 8, 8 }, { MATERIAL_ROT_RESIN, 100, 8, 12 } }, 0, 0 },
    [MOB_STORM_CRONE]  = { { { MATERIAL_CRONE_FEATHER, 100, 8, 8 }, { MATERIAL_HEX_SILVER, 100, 8, 12 } }, ACCESSORY_BOTTLED_STORM, 500 },
    [MOB_STILLWALKER]  = { { { MATERIAL_WOOD, 100, 3, 5 }, { MATERIAL_WISPLIGHT, 100, 1, 2 } }, 0, 0 },
    [MOB_ELDER_TROLL]  = { { { MATERIAL_TROLL_HEART, 100, 8, 8 }, { MATERIAL_TROLLHIDE, 100, 10, 14 } }, ACCESSORY_TROLL_BLOOD, 500 },
};

const MaterialDef *material_def(MaterialId id)
{
    if ((u32)id >= MATERIAL_COUNT) id = MATERIAL_NONE;
    return &MATERIALS[id];
}

const MobDrops *mob_drops(MobKind kind)
{
    if ((u32)kind >= MOB_KIND_COUNT) kind = MOB_NONE;
    return &DROPS[kind];
}

MaterialDrop land_drop(Corruption land)
{
    switch (land) {
    case CORRUPTION_BLIGHT: return (MaterialDrop){ MATERIAL_ROT_RESIN, 45, 1, 2 };
    case CORRUPTION_HEX:    return (MaterialDrop){ MATERIAL_HEX_SILVER, 45, 1, 2 };
    default:                return (MaterialDrop){ MATERIAL_NONE, 0, 0, 0 };
    }
}

u32 material_elite_factor(u32 elite_rank)
{
    return elite_rank == ELITE_RARE ? 4u : elite_rank ? 2u : 1u;
}
