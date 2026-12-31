/* mage_gear.h - what the mage wears, on the mage.
 *
 * The body is one skinned mesh (assets/character), and its triangles come in a
 * fixed order: legs, skirt, torso, mantle, arms, head, hat, staff. Dressing
 * makes a new mesh from it: cloth takes the dyes of the piece worn, a hat may
 * give way to a hood, and shoulders, horns, wings and charms are sewn on as
 * more triangles that hang from the same bones. The voxel look then cuts that
 * mesh into blocks as it would the bare one, so gear bends, sways and is
 * exactly as fine as the mage.
 *
 *   the shape and the cloth   say which set or relic it is
 *   the trim                  says how rare it is: green, blue, violet, and
 *                             the rarer, the more stitches in it shine
 *   accessories               each has a place of its own on belt, back,
 *                             shoulder or arm, so any five fit together
 *
 * What a surface is woven from travels in the alpha of its vertex colour
 * (255 = nothing special) and is painted block by block while cutting.
 *
 * Presentation only: reads items, never changes a run.
 */
#ifndef PG_MAGE_GEAR_H
#define PG_MAGE_GEAR_H

#include "../sim/accessories.h"
#include "../sim/items.h"

#include <raylib.h>

/* Bytes only, so that two outfits compare with memcmp. */
typedef struct MageGarment { u8 worn, rarity, armor, relic; } MageGarment;
typedef struct MageOutfit {
    MageGarment slot[ITEM_SLOT_COUNT];
    u8          accessory[ACCESSORY_COUNT];   /* 1 = worn */
} MageOutfit;

MageOutfit mage_outfit_of(const Item equipped[ITEM_SLOT_COUNT], const Item accessories[ACCESSORY_SLOTS]);

/* The mesh of `bare` (one mesh, at rest, any age) with the outfit on: CPU
 * memory, unindexed, three vertices a triangle, for UnloadMesh. No vertices if
 * the body is not the one this was written for. */
Mesh  mage_gear_dress(const Model *bare, const MageOutfit *outfit);

/* A VoxelWeave (voxel.h) for the cut of a dressed mesh. */
void  mage_gear_weave(unsigned char stuff, Vector3 at, Vector3 normal, Vector3 *color);

/* The light of the staff's crystal. */
Color mage_gear_light(const MageOutfit *outfit);

#endif
