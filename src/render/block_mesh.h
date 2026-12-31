/* block_mesh.h - a building's blocks (world/buildings.h) as a lit mesh.
 *
 * Light is worked out per block and baked into the colours: the night sky
 * falls in from above and creeps through doors and windows, and flames,
 * candles and lanterns shed a warm light that walls stop. Rooms without
 * either are dark. Faces that share a colour are merged. Render only. */
#ifndef PG_BLOCK_MESH_H
#define PG_BLOCK_MESH_H

#include "../world/buildings.h"

#include <raylib.h>

typedef enum BlockDetail {
    BLOCKS_ALL,       /* rooms and furniture too */
    BLOCKS_OUTSIDE,   /* only what the sky reaches */
    BLOCKS_FAR,       /* and 2 x 2 x 2 blocks joined into one */
    BLOCKS_DETAILS
} BlockDetail;

/* Any thread. Unindexed, two triangles a face, in metres of the world, CPU
 * memory only. `on_ground`: it stands on level ground, as all but bridges do. */
Mesh block_mesh(const BlockGrid *grid, BlockDetail detail, bool on_ground);

#endif
