/* figure_render.h - still things people hold and work at: tools, a bench, an
 * anvil. A FigurePart is a still .glb that the renderer moves as a whole.
 *
 * In the voxel look it is cut into blocks as small as the mage's
 * (FIGURE_BLOCK, voxel.h), and into blocks two and four times that size for
 * further away, where a block would be less than a pixel. A cut is made on
 * the job pool when first wanted; until then the part shows the cut it has, or
 * the facets. The blocks are StaticMeshes: only the GPU has them. People
 * themselves bend (person_render.h). */
#ifndef PG_FIGURE_RENDER_H
#define PG_FIGURE_RENDER_H

#include "cull.h"
#include "static_mesh.h"

#include <raylib.h>

#define FIGURE_CUTS 3

typedef struct JobPool JobPool;
typedef struct FigureJob FigureJob;

typedef struct FigurePart {
    const Model *facets;             /* borrowed */
    float        swell;              /* metres its blocks grow, for a light set into something */
    StaticMesh  *cut[FIGURE_CUTS];
    FigureJob   *job;                /* at most one at a time */
    bool         tried[FIGURE_CUTS];
} FigurePart;

/* Once, before anything is drawn. The pool may be NULL. */
void figure_render_setup(Shader fog, Texture2D grit, JobPool *jobs);

/* A model from assets/ with the figures' material. False: missing. */
bool figure_load(Model *m, const char *path_in_assets);
/* Lets every cut in the making finish: before models are unloaded. */
void figure_render_wait(void);

/* Frees the cuts; the part may be used again with other facets or paint. */
void figure_part_free(FigurePart *p);
/* Has the pool make the cut that is wanted at this distance. True: it is there. */
bool figure_part_ready(FigurePart *p, float distance);

/* Between begin and end nothing else may draw. `culler` knows the eye.
 * `world` may move, turn and scale evenly. */
void figure_begin(void);
/* The same for StaticMeshes of one's own, whichever look is on; ends with static_mesh_end. */
void figure_begin_meshes(void);
void figure_end(void);
void figure_draw(FigurePart *p, const Culler *culler, Matrix world, Color tint);

#endif
