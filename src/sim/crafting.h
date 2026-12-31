/* crafting.h - the recipes, and making things from them.
 *
 * A recipe is a number: first the armor pieces (set by set, hood, robe,
 * boots), then the accessories that can be made. Armor and simple
 * accessories cost materials, combined ones two accessories from the bag as
 * well. The mage works at the workbench in the camp or at the anvil of a
 * village's or town's smithy; the recipes themselves can be read anywhere.
 *
 * Every piece is made at the item level the run has reached and rolls its
 * affixes anew, so an old set can be made again, better, for as long as the
 * run lasts.
 *
 * Any change here changes outcomes: bump SIM_VERSION.
 */
#ifndef PG_CRAFTING_H
#define PG_CRAFTING_H

#include "accessories.h"
#include "armor.h"
#include "materials.h"

#define CRAFT_COST_MAX   4
#define CRAFT_BENCH_REACH FX_INT(3)   /* bench or anvil to mage */
#define ARMOR_RECIPES    ((ARMOR_SET_COUNT - 1) * ARMOR_PIECES)

typedef struct Recipe {
    u8 armor, slot;          /* ArmorSet and ItemSlot, or ... */
    u8 accessory;            /* ... AccessoryId */
    struct { u8 material, count; } cost[CRAFT_COST_MAX];
    u8 part[2];              /* AccessoryIds used up, 0 = none */
} Recipe;

typedef enum CraftCheck {
    CRAFT_OK = 0,
    CRAFT_NO_BENCH,          /* nowhere near a workbench or an anvil */
    CRAFT_NO_MATERIALS,
    CRAFT_NO_PART,           /* one of the two accessories is not in the bag */
    CRAFT_BAG_FULL,
} CraftCheck;

struct SimState;

u32        recipe_count(void);
bool       recipe_get(u32 index, Recipe *out);
CraftCheck sim_craft_check(const struct SimState *sim, u32 recipe);
bool       sim_at_workbench(const struct SimState *sim);

/* The item level things are made at now: as deep as the run has come. */
u32        sim_craft_item_level(const struct SimState *sim);

/* CMD_CRAFT */
bool sim_craft_item(struct SimState *sim, u32 recipe);
/* CMD_BUY_MATERIAL, CMD_SELL_MATERIAL: arg = cmd_material_arg(material, count) */
void sim_trade_material(struct SimState *sim, u32 arg, bool buy);
static inline u8 cmd_material_arg(u32 material, u32 count) { return (u8)(((count - 1u) << 5) | (material & 31u)); }

/* What a slain monster leaves for every mage of the party. */
void sim_drop_materials(struct SimState *sim, MobKind kind, Corruption land, u32 elite_rank, Vec3fx at);
void sim_drop_accessory(struct SimState *sim, Vec3fx at, AccessoryId id);

/* How many accessories the mage may wear now. */
u32  sim_accessory_slots(const struct SimState *sim);

#endif
