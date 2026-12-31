/* fine_props.h - trees, rocks, bushes, altars and creatures in blocks as small
 * as the mage's (FIGURE_BLOCK).
 *
 * Two things together make them. Near the camera a prop is cut again, into
 * blocks of one to five small ones, as fine as its size allows: a mushroom
 * all the way, an oak not, or it would have a million faces. What is still
 * too coarse gets its small blocks from the shader (fineThing in
 * fine_blocks.h), like a house. For that every face says in the alpha of its
 * colour what it is made of.
 *
 * Cuts are made on the job pool when a prop first comes near, one for each
 * kind; until then the coarser one stands in. The browser has no workers and
 * keeps the coarser ones. */
#ifndef PG_FINE_PROPS_H
#define PG_FINE_PROPS_H

#include "static_mesh.h"
#include "voxel.h"
#include "../platform/jobs.h"
#include "../world/world.h"

#include <raylib.h>

/* What a face is made of. The numbers are the shader's (fineAt). */
typedef enum FineStuff {
    STUFF_BARK = 58, STUFF_LEAVES = 59, STUFF_STONE = 60, STUFF_SKIN = 61, STUFF_PLAIN = 62,
} FineStuff;

FineStuff fine_prop_stuff(PropKind kind, Color c);
/* Writes what a prop's faces are made of into a mesh in CPU memory, cut in
 * blocks of `size`. Those smaller than LAND_BLOCK have nothing to divide. */
void  fine_prop_tag(Mesh *m, PropKind kind, float size);
void  fine_tag(Mesh *m, FineStuff all, float size);
/* `size` in whole small blocks, so that theirs and the shader's edges meet. */
float fine_size(float size);

#define FINE_PROPS_REACH 13.0f   /* metres */

typedef struct FineProps FineProps;
/* `how`: which faces of a prop may be joined; any thread. */
typedef VoxelMerge (*FineMerge)(PropKind kind, float size);
FineProps *fine_props_create(const Model *facets, const bool *loaded, FineMerge how, JobPool *jobs);
/* After the pool is idle. */
void       fine_props_destroy(FineProps *f);
/* The near cut of a kind, or NULL while there is none; asks for it. */
const StaticMesh *fine_props_get(FineProps *f, PropKind kind);

#endif
