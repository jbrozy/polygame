/* voxel.h - the voxel look: the same world, drawn as small blocks.
 *
 * Render only, but the ground near by shows the very columns the simulation
 * walks on (world_block_top, drawn by voxel_ground), and the models of the forest are
 * filled into a grid of blocks once, when they are loaded (voxel_model).
 * Faces between blocks are never made, and flat runs of blocks share one
 * rectangle; the fog shader gives every block of the ground its own shade.
 */
#ifndef PG_VOXEL_H
#define PG_VOXEL_H

#include <raylib.h>
#include <stdbool.h>

#define VOXEL_NEAR   0.25f    /* metres: the ground around the mage */
#define FIGURE_BLOCK 0.018f   /* metres: people and what they hold, all alike */

/* A square of ground: 'quads' columns of 'cell' metres each way, starting at
 * (x0, z0). Heights and colours are read at grid points that lie 'step'
 * metres apart and run straight between them; both grids start one point
 * outside the square, so neighbouring squares meet. */
typedef struct VoxelGround {
    float        x0, z0;
    float        cell, rise;         /* column width and the height of a block */
    int          quads;
    float        step;
    int          side;               /* points per row of both grids */
    const int   *level;              /* the columns' heights in blocks, one more all round, or NULL: from `height` */
    const float *height;
    const Color *color;
    float        skirt;              /* how far the outer walls reach below their neighbours */
} VoxelGround;

typedef void (*VoxelQuad)(void *to, const Vector3 corner[4], Vector3 normal, const Color color[4]);
void voxel_ground(const VoxelGround *g, VoxelQuad emit, void *to);

/* voxel_ground as a mesh in CPU memory. */
Mesh voxel_ground_mesh(const VoxelGround *g);

/* A model's shape and vertex colours in blocks of 'size' metres; CPU memory,
 * three vertices a triangle, no texture coordinates (-1). */
Mesh voxel_model_mesh(const Model *m, float size);
/* The same with neighbouring faces of nearly one colour joined into rectangles
 * (greedy meshing). The blocks' own shades would keep them apart, so they are
 * left to the shader: pack the mesh with .block = size and .vary. */
typedef struct VoxelMerge {
    int   tolerance;   /* how far a face's red, green or blue may be from the first one's, of 255 */
    int   longest;     /* blocks along a side, 0 = no limit; wind bends every corner, so what sways needs short ones */
    float stem;        /* metres around the model's middle that hardly sway: three times as long there */
    float vary;        /* a shade of its own for each rectangle, for meshes baked into others */
} VoxelMerge;
#define VOXEL_VARY        0.14f   /* what StaticGrid.vary should be for a thing */
#define VOXEL_VARY_FIGURE 0.05f   /* and for a person */
Mesh voxel_merged_mesh(const Model *m, float size, VoxelMerge how);
/* The size that suits a model: small things get small blocks. */
float voxel_model_size(const Model *m);
/* The same with its texture baked into the blocks' colours. u is -1 - tile
 * for a block that lies on a tile of the 4 x 4 atlas (world_render.c). */
Mesh voxel_textured_mesh(const Model *m, float size, const Image *atlas);

/* A surface seen from its front only, such as a cave from within, in blocks.
 * An unindexed mesh in CPU memory; the back faces of its blocks are left out.
 * The blocks are stacked so that a floor at height floor_y is the top of one. */
Mesh voxel_surface_mesh(const Mesh *surface, float size, float floor_y);

/* Which look is on, for everything that keeps both. Main thread. */
void voxel_look_set(bool on);
bool voxel_look(void);

/* A part of a person (body, head, arm, tool) in blocks of `size`: every side
 * takes the colour of the surface in front of it, as with a VoxelSkin. `paint`
 * may change it: `side` colours one side of a block (0..255 each); `stuff` is
 * the alpha of the surface there. Positions are the middle of the block, in model space.
 * Any thread, CPU memory. Joined like voxel_merged_mesh: pack with
 * .block = size and .vary = VOXEL_VARY_FIGURE. */
typedef struct VoxelPaint {
    void (*side)(const void *data, unsigned char stuff, Vector3 at, Vector3 normal, Vector3 *color);
    const void *data;
} VoxelPaint;
Mesh voxel_figure_mesh(const Model *m, float size, const VoxelPaint *paint);
/* The same for a model with bones: its blocks hang on them like those of a
 * VoxelSkin (boneIndices, boneWeights), and the GPU moves them (static_mesh.h).
 * Its meshes are one body: what lies under something else is left out. */
Mesh voxel_person_mesh(const Model *m, float size, const VoxelPaint *paint);

/* A still model in both looks; the blocks are made when first drawn. Fill in
 * 'facets', with its materials set, and leave the rest 0 or choose. */
typedef struct LookModel {
    Model facets, blocks;
    float size;     /* of the blocks, 0 = as suits the model */
    int   stuff;    /* a FineStuff (fine_props.h): the shader cuts the blocks finer. 0 = plain */
    float swell;    /* metres the blocks grow: a light set into a stone needs some */
    struct LookCut *cut;   /* on its way (look_model_prepare) */
} LookModel;

typedef struct JobPool JobPool;

/* Makes the blocks on a worker ahead of the first draw, which would otherwise
 * stop for them. No job may be running when the model is unloaded. */
void   look_model_prepare(LookModel *l, JobPool *jobs);

Model *look_model(LookModel *l);
void   look_model_unload(LookModel *l);

/* A creature in blocks: built from the model at rest, then every block's
 * corners follow the bones. 'posed' is that model after its bones were set
 * (UpdateModelAnimation); its first material is used. A pose is worked out
 * once and may be drawn many times. Cutting a fine figure takes a tenth of a
 * second: voxel_skin_cut may run on a worker, voxel_skin_upload finishes it on
 * the main thread; voxel_skin_create does both. */
typedef struct VoxelSkin VoxelSkin;
/* May change the colour (0..255 each) of one side of a block. `stuff` is the
 * alpha of the surface there, `at` the middle of the block at rest. NULL: as
 * modelled. Without an atlas only. Any thread. */
typedef void (*VoxelWeave)(unsigned char stuff, Vector3 at, Vector3 normal, Vector3 *color);
VoxelSkin *voxel_skin_create(const Model *m, float size, const Image *atlas);
VoxelSkin *voxel_skin_cut(const Model *m, float size, const Image *atlas, VoxelWeave weave);
void       voxel_skin_upload(VoxelSkin *s);
void       voxel_skin_free(VoxelSkin *s);
int        voxel_skin_sides(const VoxelSkin *s);   /* how many squares it is drawn with */
void       voxel_skin_pose(VoxelSkin *s, const Model *posed);
void       voxel_skin_draw(VoxelSkin *s, const Model *posed, Vector3 pos, float yaw, Vector3 scale, Color tint);

#endif
