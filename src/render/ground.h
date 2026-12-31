/* ground.h - the surface creatures stand on, as the renderer sees it.
 *
 * Feet and bellies should meet the terrain the player sees: the drawn
 * triangles (world_render_ground), its blocks, a bridge or the floor of a house,
 * or a dungeon's floor. Render code asks
 * through this so it never needs to know which one it is standing on.
 */
#ifndef PG_GROUND_H
#define PG_GROUND_H

#include <raylib.h>

typedef struct Ground {
    /* `y` is always the height of the body that asks: under a bridge and in a
     * house there is more than one floor.
     * Height at a world point; writes the surface normal when `normal` is not NULL */
    float      (*height)(const void *ctx, float x, float y, float z, Vector3 *normal);
    /* In the voxel look: the top of the block at that point, which is what a
     * foot treads on. `height` is still the smooth land, for slopes. NULL
     * where the ground is drawn as it is. */
    float      (*block_top)(const void *ctx, float x, float y, float z);
    const void *ctx;
} Ground;

/* A NULL `height` is flat ground at `y`. */
static inline float ground_height(Ground g, float x, float y, float z, Vector3 *normal)
{
    if (!g.height) {
        if (normal) *normal = (Vector3){ 0.0f, 1.0f, 0.0f };
        return y;
    }
    return g.height(g.ctx, x, y, z, normal);
}

#endif
