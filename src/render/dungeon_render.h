/* dungeon_render.h - draws the crypt dungeon the mage is in.
 *
 * The shaped tile map becomes one baked cave mesh: irregular flagged floors,
 * bulging multi-band rock walls under a low faceted stone ceiling, corner
 * pillars, stalagmites/stalactites and glowing growths. Collision stays on
 * the 2 m tile grid; the surface detail is render-only geometry. Torch and
 * glow light is baked into the vertex colours. Owned by world_render.c. */
#ifndef PG_DUNGEON_RENDER_H
#define PG_DUNGEON_RENDER_H

#include "../sim/sim.h"

#include <raylib.h>

typedef struct DungeonRenderer DungeonRenderer;

DungeonRenderer *dungeon_render_create(Shader fog, Texture2D stone_tex, Texture2D rock_tex);
void             dungeon_render_destroy(DungeonRenderer *dr);

/* Call inside BeginMode3D while sim->dungeon.active. */
void dungeon_render_draw(DungeonRenderer *dr, const DungeonState *d, Camera3D cam, float time);

/* True if the tile under (x, z) is rock, for the camera. */
bool dungeon_render_wall_at(const DungeonState *d, float x, float z);

#endif
