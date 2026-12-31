/* cull.h - decides what of the world is worth sending to the GPU.
 *
 * Two questions about a box in the world: does it lie in the camera's view
 * at all, and does the land in front of it hide it? The second one is the
 * occlusion test. The land is a height field, so it needs no GPU: from the
 * eye outwards, every direction (a quarter of a degree wide) keeps the
 * steepest line of sight that the ground met so far has blocked. A box whose
 * top stays below that line in all its directions cannot be seen.
 *
 * It never guesses: ground counts with its lowest point per cell, so a box
 * is only ever left out when no pixel of it could show. The answer is for
 * this very frame (nothing pops in late), and the same in a browser.
 */
#ifndef PG_CULL_H
#define PG_CULL_H

#include "../core/base.h"

#include <raylib.h>

#define CULL_CELL_METRES 4      /* cells of the ground the test looks at */
#define CULL_BLOCK_CELLS 8      /* cells along the side of a 32 m chunk */

/* The lowest drawn ground in each 4 m cell of a chunk, [z][x]. */
typedef struct LandBlock { float low[CULL_BLOCK_CELLS][CULL_BLOCK_CELLS]; } LandBlock;

/* Reads a chunk's block out of a grid of ground heights 'step' metres apart
 * (1, 2, 4 or 8), where point (first_x, first_z) is the chunk's corner.
 * 'sink': how far the drawn ground may lie below the grid (half a block). */
void land_block_read(LandBlock *b, const float *height, int side, int first_x, int first_z, int step, float sink);

typedef struct Culler Culler;

Culler *culler_create(void);
void    culler_destroy(Culler *c);
/* Off: every box counts as visible (to compare, and for the benchmark). */
void    culler_enable(Culler *c, bool on);

/* The ground that hides things. Between begin and end, put every chunk whose
 * ground is drawn; ground never put hides nothing. It stays until the next
 * begin, so it only has to be told again when it changed. */
void culler_land_begin(Culler *c, i32 chunk_x, i32 chunk_z);   /* the chunk in the middle */
void culler_land_put(Culler *c, i32 chunk_x, i32 chunk_z, const LandBlock *b);      /* put twice: the lower counts */
void culler_land_replace(Culler *c, i32 chunk_x, i32 chunk_z, const LandBlock *b);
void culler_land_end(Culler *c);

/* Once a frame, inside BeginMode3D: takes the camera's matrices from Raylib.
 * Without 'occlusion' only the view counts (a mirrored camera sees the land
 * from below). */
void culler_look(Culler *c, Vector3 eye, bool occlusion);
/* The same through a window: only this part of the screen matters (corners of
 * the whole one: -1, -1 and 1, 1). Without occlusion. */
void culler_look_through(Culler *c, Vector3 eye, Rectangle window);

/* False: no pixel of the box can be seen. */
bool culler_sees(const Culler *c, BoundingBox box);
Vector3 culler_eye(const Culler *c);
bool culler_on(const Culler *c);

/* The view alone, without a culler: false when no pixel of the sphere lies on
 * the screen. Inside BeginMode3D. */
bool view_has_sphere(Vector3 centre, float radius);

#endif
