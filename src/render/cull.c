/* cull.c - see cull.h. */
#include "cull.h"
#include "../world/world.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>

#define SIDE       384                  /* cells of land along each side: 1.5 km */
#define SIDE_CHUNKS (SIDE / CULL_BLOCK_CELLS)
#define BINS       1440                 /* directions, a quarter of a degree each */
#define NEAR_STEPS 33                   /* 8, 12 .. 136 m, then every 8 m out to 704 m */
#define STEPS      (NEAR_STEPS + 71)
#define NO_LAND    -1e9f
#define TOO_CLOSE  12.0f                /* nothing this near is ever hidden by land */

/* A sample must speak for its whole direction: half a bin's width out at the
 * last step must fit into the margin that 'floor' has around every point. */
_Static_assert(704 * 22 < CULL_CELL_METRES / 2 * 7 * BINS, "bins too wide for the land cells");   /* pi = 22 / 7 */
_Static_assert(WORLD_CHUNK_METRES == CULL_CELL_METRES * CULL_BLOCK_CELLS, "a land block is one chunk");

struct Culler {
    bool    enabled, occlusion;
    Vector3 eye;
    Vector4 plane[6];              /* x, y, z point inwards; sees: n . p + w >= 0 */
    i32     first_x, first_z;      /* chunk of cell (0, 0) */
    float   low[SIDE * SIDE];      /* the lowest ground in each cell */
    float   floor[SIDE * SIDE];    /* the lowest of the four cells around each cell corner */
    float   reach[STEPS];          /* the distance of each step */
    int     bin_from, bin_count;   /* the directions in view */
    float   slope[BINS][STEPS];    /* steepest blocked line of sight up to each step, rise per metre */
};

void land_block_read(LandBlock *b, const float *height, int side, int first_x, int first_z, int step, float sink)
{
    for (int z = 0; z < CULL_BLOCK_CELLS; ++z)
        for (int x = 0; x < CULL_BLOCK_CELLS; ++x) {
            /* every grid point whose ground reaches into the cell */
            int i0 = x * CULL_CELL_METRES / step, i1 = ((x + 1) * CULL_CELL_METRES + step - 1) / step;
            int j0 = z * CULL_CELL_METRES / step, j1 = ((z + 1) * CULL_CELL_METRES + step - 1) / step;
            float low = 1e9f;
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) low = fminf(low, height[(first_z + j) * side + first_x + i]);
            b->low[z][x] = low - sink;
        }
}

Culler *culler_create(void)
{
    Culler *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->enabled = true;
    for (int s = 0; s < STEPS; ++s) c->reach[s] = s < NEAR_STEPS ? 8.0f + 4.0f * (float)s : 136.0f + 8.0f * (float)(s - NEAR_STEPS + 1);
    for (int i = 0; i < SIDE * SIDE; ++i) c->low[i] = c->floor[i] = NO_LAND;
    return c;
}

void culler_destroy(Culler *c) { free(c); }
void culler_enable(Culler *c, bool on) { c->enabled = on; }
bool culler_on(const Culler *c) { return c->enabled; }
Vector3 culler_eye(const Culler *c) { return c->eye; }

/* ------------------------------------------------------------------- land */

void culler_land_begin(Culler *c, i32 chunk_x, i32 chunk_z)
{
    c->first_x = chunk_x - SIDE_CHUNKS / 2;
    c->first_z = chunk_z - SIDE_CHUNKS / 2;
    for (int i = 0; i < SIDE * SIDE; ++i) c->low[i] = NO_LAND;
}

static float *land_row(Culler *c, i32 chunk_x, i32 chunk_z, int row)
{
    i32 x = chunk_x - c->first_x, z = chunk_z - c->first_z;
    if (x < 0 || z < 0 || x >= SIDE_CHUNKS || z >= SIDE_CHUNKS) return NULL;
    return &c->low[(z * CULL_BLOCK_CELLS + row) * SIDE + x * CULL_BLOCK_CELLS];
}

void culler_land_put(Culler *c, i32 chunk_x, i32 chunk_z, const LandBlock *b)
{
    for (int j = 0; j < CULL_BLOCK_CELLS; ++j) {
        float *row = land_row(c, chunk_x, chunk_z, j);
        if (!row) return;
        for (int i = 0; i < CULL_BLOCK_CELLS; ++i) row[i] = row[i] == NO_LAND ? b->low[j][i] : fminf(row[i], b->low[j][i]);
    }
}

void culler_land_replace(Culler *c, i32 chunk_x, i32 chunk_z, const LandBlock *b)
{
    for (int j = 0; j < CULL_BLOCK_CELLS; ++j) {
        float *row = land_row(c, chunk_x, chunk_z, j);
        if (!row) return;
        for (int i = 0; i < CULL_BLOCK_CELLS; ++i) row[i] = b->low[j][i];
    }
}

/* floor[z][x] belongs to the corner between the cells x - 1, x and z - 1, z:
 * any point is within half a cell of a corner, so the four cells around the
 * nearest one reach at least half a cell past the point on every side. */
void culler_land_end(Culler *c)
{
    for (int z = 1; z < SIDE; ++z)
        for (int x = 1; x < SIDE; ++x) {
            const float *a = &c->low[(z - 1) * SIDE + x - 1], *b = a + SIDE;
            c->floor[z * SIDE + x] = fminf(fminf(a[0], a[1]), fminf(b[0], b[1]));
        }
}

/* ------------------------------------------------------------------- view */

static Vector4 plane_of(Matrix m, int row, float sign)
{
    const float r[4][4] = { { m.m0, m.m4, m.m8, m.m12 }, { m.m1, m.m5, m.m9, m.m13 }, { m.m2, m.m6, m.m10, m.m14 }, { m.m3, m.m7, m.m11, m.m15 } };
    return (Vector4){ r[3][0] + sign * r[row][0], r[3][1] + sign * r[row][1], r[3][2] + sign * r[row][2], r[3][3] + sign * r[row][3] };
}

bool view_has_sphere(Vector3 centre, float radius)
{
    Matrix m = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    for (int i = 0; i < 6; ++i) {
        Vector4 p = plane_of(m, i / 2, i & 1 ? -1.0f : 1.0f);
        if (p.x * centre.x + p.y * centre.y + p.z * centre.z + p.w < -radius * sqrtf(p.x * p.x + p.y * p.y + p.z * p.z)) return false;
    }
    return true;
}

static int wrap_bin(int b) { return ((b % BINS) + BINS) % BINS; }

/* The directions the screen covers, or all of them when the camera looks so
 * far up or down that they run together. */
static void find_bins(Culler *c, Matrix view, Matrix proj)
{
    c->bin_from = 0;
    c->bin_count = BINS;
    Vector2 look = { -view.m2, -view.m10 };   /* the view's -z axis on the ground */
    float len = Vector2Length(look), left = 0.0f, right = 0.0f;
    if (len < 0.01f) return;
    look = Vector2Scale(look, 1.0f / len);
    for (int k = 0; k < 4; ++k) {
        float x = (k & 1 ? 1.0f : -1.0f) / proj.m0, y = (k & 2 ? 1.0f : -1.0f) / proj.m5;
        Vector2 ray = { view.m0 * x + view.m1 * y - view.m2, view.m8 * x + view.m9 * y - view.m10 };
        float along = Vector2DotProduct(ray, look), across = look.x * ray.y - look.y * ray.x;
        if (along <= 0.05f) return;
        float a = atan2f(across, along);
        left = fminf(left, a);
        right = fmaxf(right, a);
    }
    const float bin = 2.0f * PI / (float)BINS;
    float middle = atan2f(look.y, look.x);
    c->bin_from = (int)floorf((middle + left) / bin) - 1;
    c->bin_count = (int)ceilf((middle + right) / bin) + 2 - c->bin_from;
    if (c->bin_count > BINS) c->bin_count = BINS;
}

static void sweep(Culler *c)
{
    const float x0 = (float)(c->first_x * WORLD_CHUNK_METRES), z0 = (float)(c->first_z * WORLD_CHUNK_METRES);
    const float ex = (c->eye.x - x0) / CULL_CELL_METRES + 0.5f, ez = (c->eye.z - z0) / CULL_CELL_METRES + 0.5f;
    for (int k = 0; k < c->bin_count; ++k) {
        int bin = wrap_bin(c->bin_from + k);
        float a = (float)bin * 2.0f * PI / (float)BINS;
        float dx = cosf(a) / CULL_CELL_METRES, dz = sinf(a) / CULL_CELL_METRES, steepest = NO_LAND;
        for (int s = 0; s < STEPS; ++s) {
            float d = c->reach[s];
            int x = (int)(ex + dx * d), z = (int)(ez + dz * d);   /* the nearest cell corner; what rounds to 0 is not asked */
            if (x > 0 && z > 0 && x < SIDE && z < SIDE) steepest = fmaxf(steepest, (c->floor[z * SIDE + x] - c->eye.y) / d);
            c->slope[bin][s] = steepest;
        }
    }
}

void culler_look(Culler *c, Vector3 eye, bool occlusion)
{
    Matrix view = rlGetMatrixModelview(), proj = rlGetMatrixProjection(), m = MatrixMultiply(view, proj);
    for (int i = 0; i < 6; ++i) c->plane[i] = plane_of(m, i / 2, i & 1 ? -1.0f : 1.0f);
    c->eye = eye;
    c->occlusion = occlusion;
    if (!c->enabled || !occlusion) return;
    find_bins(c, view, proj);
    sweep(c);
}

void culler_look_through(Culler *c, Vector3 eye, Rectangle window)
{
    /* stretch the window over the whole screen, then as ever */
    Matrix stretch = MatrixIdentity();
    stretch.m0 = 2.0f / window.width;
    stretch.m5 = 2.0f / window.height;
    stretch.m12 = -(2.0f * window.x + window.width) / window.width;
    stretch.m13 = -(2.0f * window.y + window.height) / window.height;
    Matrix m = MatrixMultiply(MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()), stretch);
    for (int i = 0; i < 6; ++i) c->plane[i] = plane_of(m, i / 2, i & 1 ? -1.0f : 1.0f);
    c->eye = eye;
    c->occlusion = false;
}

/* ---------------------------------------------------------------- queries */

static bool behind_land(const Culler *c, BoundingBox b)
{
    float nx = Clamp(c->eye.x, b.min.x, b.max.x) - c->eye.x, nz = Clamp(c->eye.z, b.min.z, b.max.z) - c->eye.z;
    float near = sqrtf(nx * nx + nz * nz);
    if (near < TOO_CLOSE) return false;
    int s = near < 136.0f ? (int)((near - 8.0f) / 4.0f) : PG_MIN(NEAR_STEPS - 1 + (int)((near - 136.0f) / 8.0f), STEPS - 1);

    float cx = (b.min.x + b.max.x) * 0.5f - c->eye.x, cz = (b.min.z + b.max.z) * 0.5f - c->eye.z;
    float middle = atan2f(cz, cx), left = 0.0f, right = 0.0f, far2 = 0.0f;
    for (int k = 0; k < 4; ++k) {
        float x = (k & 1 ? b.max.x : b.min.x) - c->eye.x, z = (k & 2 ? b.max.z : b.min.z) - c->eye.z;
        float a = atan2f(cx * z - cz * x, cx * x + cz * z);
        left = fminf(left, a);
        right = fmaxf(right, a);
        far2 = fmaxf(far2, x * x + z * z);
    }
    float rise = b.max.y - c->eye.y;
    float top = rise > 0.0f ? rise / near : rise / sqrtf(far2);

    const float bin = 2.0f * PI / (float)BINS;
    int from = (int)floorf((middle + left) / bin + 0.5f), until = (int)floorf((middle + right) / bin + 0.5f);
    for (int k = from; k <= until; ++k) {
        int i = wrap_bin(k);
        if (wrap_bin(i - c->bin_from) >= c->bin_count) continue;   /* beside the screen */
        if (c->slope[i][s] <= top) return false;
    }
    return true;
}

bool culler_sees(const Culler *c, BoundingBox b)
{
    if (!c->enabled) return true;
    for (int i = 0; i < 6; ++i) {
        Vector4 p = c->plane[i];
        float d = p.x * (p.x > 0.0f ? b.max.x : b.min.x) + p.y * (p.y > 0.0f ? b.max.y : b.min.y) + p.z * (p.z > 0.0f ? b.max.z : b.min.z) + p.w;
        if (d < 0.0f) return false;
    }
    return !c->occlusion || !behind_land(c, b);
}
