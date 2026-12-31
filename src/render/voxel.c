#include "voxel.h"
#include "fine_props.h"
#include "../platform/jobs.h"

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif
#include <math.h>
#include <raymath.h>
#include <stdlib.h>
#include <string.h>

/* Light from the side the moon is on: tops bright, walls darker, each
 * direction its own shade, which is what makes a block read as one. */
#define SHADE_TOP    1.08f
#define SHADE_XP     0.86f
#define SHADE_XN     0.72f
#define SHADE_ZP     0.95f
#define SHADE_ZN     0.66f
#define SHADE_BOTTOM 0.50f

static Color shaded(Color c, float k)
{
    return (Color){ (unsigned char)fminf(c.r * k, 255.0f), (unsigned char)fminf(c.g * k, 255.0f),
                    (unsigned char)fminf(c.b * k, 255.0f), c.a };
}

/* ----------------------------------------------------------------- ground */

static void grid_place(const VoxelGround *g, float x, float z, int *i, int *j, float *u, float *v)
{
    float gx = Clamp((x - g->x0) / g->step + 1.0f, 0.0f, (float)g->side - 1.001f);
    float gz = Clamp((z - g->z0) / g->step + 1.0f, 0.0f, (float)g->side - 1.001f);
    *i = (int)gx;
    *j = (int)gz;
    *u = gx - (float)*i;
    *v = gz - (float)*j;
}

static float grid_height(const VoxelGround *g, float x, float z)
{
    int i, j;
    float u, v;
    grid_place(g, x, z, &i, &j, &u, &v);
    const float *h = &g->height[j * g->side + i];
    return Lerp(Lerp(h[0], h[1], u), Lerp(h[g->side], h[g->side + 1], u), v);
}

static Color grid_color(const VoxelGround *g, float x, float z)
{
    int i, j;
    float u, v;
    grid_place(g, x, z, &i, &j, &u, &v);
    const Color *c = &g->color[j * g->side + i];
    return ColorLerp(ColorLerp(c[0], c[1], u), ColorLerp(c[g->side], c[g->side + 1], u), v);
}

static void wall(const VoxelGround *g, VoxelQuad emit, void *to, Vector3 a, Vector3 b, float low, Vector3 normal, float shade)
{
    Vector3 p[4] = { a, { a.x, low, a.z }, { b.x, low, b.z }, b };
    Color ca = shaded(grid_color(g, a.x, a.z), shade), cb = shaded(grid_color(g, b.x, b.z), shade);
    Color c[4] = { ca, ca, cb, cb };
    emit(to, p, normal, c);
}

void voxel_ground(const VoxelGround *g, VoxelQuad emit, void *to)
{
    const int n = g->quads, w = n + 2;
    const int longest = (int)fmaxf(1.0f, fmaxf(4.0f, g->step) / g->cell);   /* colours change too fast for longer runs */
    int  *top = malloc((size_t)w * w * sizeof *top);
    bool *done = calloc((size_t)n * n, sizeof *done);
    if (!top || !done) { free(top); free(done); return; }
    #define TOP(i, j) top[((j) + 1) * w + (i) + 1]
    for (int j = -1; j <= n; ++j)
        for (int i = -1; i <= n; ++i)
            TOP(i, j) = g->level ? g->level[(j + 1) * w + i + 1]
                      : (int)floorf(grid_height(g, g->x0 + ((float)i + 0.5f) * g->cell, g->z0 + ((float)j + 0.5f) * g->cell) / g->rise + 0.5f);

    /* level ground: the largest rectangle each block can start */
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            if (done[j * n + i]) continue;
            int h = TOP(i, j), ie = i + 1, je = j + 1;
            while (ie < n && ie - i < longest && !done[j * n + ie] && TOP(ie, j) == h) ++ie;
            for (bool fits = true; je < n && je - j < longest; ++je) {
                for (int k = i; k < ie && fits; ++k) fits = !done[je * n + k] && TOP(k, je) == h;
                if (!fits) break;
            }
            for (int b = j; b < je; ++b) for (int a = i; a < ie; ++a) done[b * n + a] = true;
            float xa = g->x0 + (float)i * g->cell, xb = g->x0 + (float)ie * g->cell;
            float za = g->z0 + (float)j * g->cell, zb = g->z0 + (float)je * g->cell, y = (float)h * g->rise;
            Vector3 p[4] = { { xa, y, za }, { xa, y, zb }, { xb, y, zb }, { xb, y, za } };
            Color c[4];
            for (int k = 0; k < 4; ++k) c[k] = shaded(grid_color(g, p[k].x, p[k].z), SHADE_TOP);
            emit(to, p, (Vector3){ 0, 1, 0 }, c);
        }

    /* the walls between columns, seen from the lower one; equal ones in a row share a face */
    for (int axis = 0; axis < 2; ++axis)
        for (int line = 0; line <= n; ++line)
            for (int k = 0; k < n;) {
                int before = axis ? TOP(k, line - 1) : TOP(line - 1, k), after = axis ? TOP(k, line) : TOP(line, k);
                int e = k + 1;
                while (e < n && e - k < longest && (axis ? TOP(e, line - 1) : TOP(line - 1, e)) == before &&
                       (axis ? TOP(e, line) : TOP(line, e)) == after) ++e;
                float at = (axis ? g->z0 : g->x0) + (float)line * g->cell;
                float from = (axis ? g->x0 : g->z0) + (float)k * g->cell, until = (axis ? g->x0 : g->z0) + (float)e * g->cell;
                bool edge = line == 0 || line == n;
                /* an outer wall is this square's own: its neighbour draws the other side */
                bool faces_on = line > 0 && (after < before || (edge && g->skirt > 0.0f));     /* looks along +axis */
                bool faces_back = line < n && (before < after || (edge && g->skirt > 0.0f));
                float hi = (float)(faces_on ? before : after) * g->rise;
                float lo = fminf((float)(faces_on ? after : before) * g->rise, hi) - (edge ? g->skirt : 0.0f);
                k = e;
                if (!faces_on && !faces_back) continue;
                Vector3 a, b;
                if (axis == 0) { a = (Vector3){ at, hi, faces_on ? until : from }; b = (Vector3){ at, hi, faces_on ? from : until }; }
                else           { a = (Vector3){ faces_on ? from : until, hi, at }; b = (Vector3){ faces_on ? until : from, hi, at }; }
                Vector3 normal = { axis ? 0.0f : faces_on ? 1.0f : -1.0f, 0.0f, axis ? (faces_on ? 1.0f : -1.0f) : 0.0f };
                wall(g, emit, to, a, b, lo, normal, axis ? (faces_on ? SHADE_ZP : SHADE_ZN) : (faces_on ? SHADE_XP : SHADE_XN));
            }
    #undef TOP
    free(top);
    free(done);
}

/* ------------------------------------------------------------------- mesh */

typedef struct Build { float *pos, *normal, *uv; unsigned char *color; int count, cap; } Build;

static void build_quad(void *to, const Vector3 p[4], Vector3 n, const Color c[4])
{
    static const int ORDER[6] = { 0, 1, 2, 0, 2, 3 };
    Build *b = to;
    if (b->count + 6 > b->cap) {
        int cap = b->cap ? b->cap * 2 : 3072;
        float *pos = realloc(b->pos, (size_t)cap * 3 * sizeof(float));
        if (pos) b->pos = pos;
        float *normal = realloc(b->normal, (size_t)cap * 3 * sizeof(float));
        if (normal) b->normal = normal;
        float *uv = realloc(b->uv, (size_t)cap * 2 * sizeof(float));
        if (uv) b->uv = uv;
        unsigned char *color = realloc(b->color, (size_t)cap * 4);
        if (color) b->color = color;
        if (!pos || !normal || !uv || !color) return;
        b->cap = cap;
    }
    for (int k = 0; k < 6; ++k) {
        int v = b->count++, q = ORDER[k];
        memcpy(&b->pos[v * 3], &p[q], 3 * sizeof(float));
        memcpy(&b->normal[v * 3], &n, 3 * sizeof(float));
        memcpy(&b->color[v * 4], &c[q], 4);
        b->uv[v * 2] = b->uv[v * 2 + 1] = -1.0f;
    }
}

static Mesh build_take(Build *b)
{
    Mesh m = { 0 };
    m.vertexCount = b->count;
    m.triangleCount = b->count / 3;
    m.vertices = b->pos;
    m.normals = b->normal;
    m.texcoords = b->uv;
    m.colors = b->color;
    return m;
}

Mesh voxel_ground_mesh(const VoxelGround *g)
{
    Build b = { 0 };
    voxel_ground(g, build_quad, &b);
    return build_take(&b);
}

/* ----------------------------------------------------------------- models */

#define NO_BONE 255

typedef struct Block {
    float         r, g, b, n;       /* summed colour; n = samples, 0 = empty, -1 = open air */
    unsigned char tile;             /* of the atlas, 0 without one */
    unsigned char stuff;            /* the alpha of the side last taken */
    unsigned char bone[4];          /* the skeleton's, strongest pull not necessarily first */
    float         pull[4];
    float         nx, ny, nz;       /* summed normals: which side of a surface is seen */
} Block;

/* The triangles that pass through each block, so that every side of a block can
 * look up the surface in front of it. Mixing what meets in a block makes mud: a
 * gold hem on a purple robe turns brown, an eye turns the face green. */
typedef struct Facet { Vector3 p[3], color[3], facing; unsigned char bone, stuff; } Facet;
typedef struct Link  { int facet, next; } Link;
typedef struct Facets {
    Facet *of;
    Link  *links;
    int   *first;                   /* for each block, -1 = none */
    int    count, link_count, link_cap;
} Facets;

typedef struct Grid {
    int    nx, ny, nz;
    float  ox, oy, oz, size;
    Block *blocks;                  /* one empty layer all round */
    struct Kinship *kin;            /* which bones belong together */
    Facets *facets;                 /* NULL: a block has one mixed colour */
} Grid;

static const int STEP[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
static const float SHADE[6] = { SHADE_XP, SHADE_XN, SHADE_TOP, SHADE_BOTTOM, SHADE_ZP, SHADE_ZN };
static const int FACE[6][4][3] = {   /* counter-clockwise from outside */
    { { 1, 0, 1 }, { 1, 0, 0 }, { 1, 1, 0 }, { 1, 1, 1 } }, { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 1 }, { 0, 1, 0 } },
    { { 0, 1, 0 }, { 0, 1, 1 }, { 1, 1, 1 }, { 1, 1, 0 } }, { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 1 }, { 0, 0, 1 } },
    { { 0, 0, 1 }, { 1, 0, 1 }, { 1, 1, 1 }, { 0, 1, 1 } }, { { 1, 0, 0 }, { 0, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 } },
};

static Block *grid_at(const Grid *g, int x, int y, int z) { return &g->blocks[(z * g->ny + y) * g->nx + x]; }

float voxel_model_size(const Model *m)
{
    BoundingBox b = GetModelBoundingBox(*m);
    Vector3 d = Vector3Subtract(b.max, b.min);
    return Clamp(fmaxf(d.y, fmaxf(d.x, d.z)) / 24.0f, 0.06f, 0.20f);
}

static void block_pull(Block *k, unsigned char bone, float pull)
{
    int weakest = 0;
    for (int i = 0; i < 4; ++i) {
        if (k->pull[i] > 0.0f && k->bone[i] == bone) { k->pull[i] += pull; return; }
        if (k->pull[i] < k->pull[weakest]) weakest = i;
    }
    if (k->pull[weakest] < pull) { k->bone[weakest] = bone; k->pull[weakest] = pull; }
}

static unsigned char strongest_bone(const Block *k)
{
    int best = 0;
    for (int i = 1; i < 4; ++i) if (k->pull[i] > k->pull[best]) best = i;
    return k->pull[best] > 0.0f ? k->bone[best] : NO_BONE;
}

/* Blocks hold together when their bones do; an arm that rests against the
 * hip does not. Bones belong together when they are kin or pull at the same
 * triangle, like the folds of a skirt. */
typedef struct Kinship { bool of[256][256]; } Kinship;

static bool bones_touch(const Grid *g, unsigned char a, unsigned char b)
{
    return a == b || a == NO_BONE || b == NO_BONE || g->kin->of[a][b];
}

static Kinship *kinship_create(const Model *m)
{
    Kinship *kin = calloc(1, sizeof *kin);
    if (!kin) return NULL;
    const int bones = (int)fminf((float)m->skeleton.boneCount, 256.0f);
    for (int a = 0; a < bones; ++a)
        for (int b = 0; b < bones; ++b) {
            int pa = m->skeleton.bones[a].parent, pb = m->skeleton.bones[b].parent;
            kin->of[a][b] = pa == b || pb == a || (pa >= 0 && pa == pb);
        }
    for (int i = 0; i < m->meshCount; ++i) {
        const Mesh *s = &m->meshes[i];
        for (int t = 0; t < s->triangleCount && s->boneIndices && s->boneWeights; ++t) {
            unsigned char pulls[12];
            int n = 0;
            for (int k = 0; k < 12; ++k) {
                int at = (s->indices ? s->indices[t * 3 + k / 4] : t * 3 + k / 4) * 4 + k % 4;
                if (s->boneWeights[at] > 0.05f) pulls[n++] = s->boneIndices[at];
            }
            for (int a = 0; a < n; ++a) for (int b = 0; b < n; ++b) kin->of[pulls[a]][pulls[b]] = true;
        }
    }
    return kin;
}

/* What the fog shader reads from the texture at uv, its 4 x 4 atlas included. */
static Vector3 texel(const Image *atlas, Vector2 uv, unsigned char *tile)
{
    float u = uv.x - floorf(uv.x), v = uv.y - floorf(uv.y);
    if (uv.x >= 16.0f) {
        int t = (int)floorf(uv.x / 16.0f) - 1;
        *tile = (unsigned char)t;
        u = ((float)(t % 4) + Clamp(u, 0.004f, 0.996f)) / 4.0f;
        v = ((float)(t / 4) + Clamp(v, 0.004f, 0.996f)) / 4.0f;
    }
    Color c = GetImageColor(*atlas, (int)(u * (float)(atlas->width - 1)), (int)(v * (float)(atlas->height - 1)));
    return (Vector3){ (float)c.r / 255.0f * 1.22f, (float)c.g / 255.0f * 1.22f, (float)c.b / 255.0f * 1.22f };
}

/* The point of a triangle nearest to q, as shares of its corners. */
static Vector3 nearest_share(const Facet *t, Vector3 q)
{
    Vector3 ab = Vector3Subtract(t->p[1], t->p[0]), ac = Vector3Subtract(t->p[2], t->p[0]), aq = Vector3Subtract(q, t->p[0]);
    float bb = Vector3DotProduct(ab, ab), cc = Vector3DotProduct(ac, ac), bc = Vector3DotProduct(ab, ac);
    float qb = Vector3DotProduct(aq, ab), qc = Vector3DotProduct(aq, ac), det = bb * cc - bc * bc;
    if (det > 0.0f) {
        float v = (cc * qb - bc * qc) / det, w = (bb * qc - bc * qb) / det;
        if (v >= 0.0f && w >= 0.0f && v + w <= 1.0f) return (Vector3){ 1.0f - v - w, v, w };
    }
    Vector3 best = { 1.0f, 0.0f, 0.0f };
    float least = INFINITY;
    for (int k = 0; k < 3; ++k) {   /* outside: on one of its edges */
        Vector3 from = t->p[k], along = Vector3Subtract(t->p[(k + 1) % 3], from);
        float u = Clamp(Vector3DotProduct(Vector3Subtract(q, from), along) / fmaxf(Vector3DotProduct(along, along), 1e-12f), 0.0f, 1.0f);
        float d = Vector3DistanceSqr(q, Vector3Add(from, Vector3Scale(along, u)));
        if (d >= least) continue;
        least = d;
        float share[3] = { 0 };
        share[k] = 1.0f - u;
        share[(k + 1) % 3] = u;
        best = (Vector3){ share[0], share[1], share[2] };
    }
    return best;
}

static Vector3 mix(const Vector3 of[3], Vector3 share)
{
    return Vector3Add(Vector3Scale(of[0], share.x), Vector3Add(Vector3Scale(of[1], share.y), Vector3Scale(of[2], share.z)));
}

/* What side f of a block shows: the nearest surface that faces the air there,
 * the robe outside and its dark lining inside. Only surfaces that move with
 * 'bone' count: hair does not show the cape it lies on. */
static bool take_side(const Grid *g, Block *k, unsigned char bone, int x, int y, int z, int f)
{
    const Facets *l = g->facets;
    const Vector3 out = { (float)STEP[f][0] * g->size, (float)STEP[f][1] * g->size, (float)STEP[f][2] * g->size };
    const Vector3 middle = { g->ox + ((float)x + 0.5f) * g->size, g->oy + ((float)y + 0.5f) * g->size, g->oz + ((float)z + 0.5f) * g->size };
    const Vector3 q = Vector3Add(middle, Vector3Scale(out, 0.6f));     /* just in front of the side */
    const Vector3 eye = Vector3Add(middle, Vector3Scale(out, 0.9f));   /* past any surface that was drawn in by SLIM */
    float least = INFINITY;
    Vector3 color = { 0 };
    /* a thin sheet drawn in from both sides crosses itself: look all round */
    for (int n = 0; n < 27; ++n) {
        const int to[3] = { n % 3 - 1, n / 3 % 3 - 1, n / 9 - 1 };
        for (int i = l->first[grid_at(g, x + to[0], y + to[1], z + to[2]) - g->blocks]; i >= 0; i = l->links[i].next) {
            const Facet *t = &l->of[l->links[i].facet];
            if (Vector3DotProduct(Vector3Subtract(eye, t->p[0]), t->facing) <= 0.0f || !bones_touch(g, bone, t->bone)) continue;
            Vector3 share = nearest_share(t, q);
            float d = Vector3DistanceSqr(q, mix(t->p, share));
            if (d >= least) continue;
            least = d;
            color = mix(t->color, share);
            k->stuff = t->stuff;
        }
    }
    if (least == INFINITY) return false;
    k->r = color.x * k->n;
    k->g = color.y * k->n;
    k->b = color.z * k->n;
    return true;
}

static void remember_facet(Facets *l, int block, int facet)
{
    if (l->first[block] >= 0 && l->links[l->first[block]].facet == facet) return;
    if (l->link_count == l->link_cap) {
        int cap = l->link_cap ? l->link_cap * 2 : 16384;
        Link *links = realloc(l->links, (size_t)cap * sizeof *links);
        if (!links) return;
        l->links = links;
        l->link_cap = cap;
    }
    l->links[l->link_count] = (Link){ facet, l->first[block] };
    l->first[block] = l->link_count++;
}

/* A block is filled where the surface touches it, which makes everything half a
 * block fatter; figures are drawn in by this much of a block instead. */
#define SLIM 0.3f

/* Points strewn over a triangle, closer together than the blocks. */
static void fill_triangle(Grid *g, const Model *m, const Mesh *s, int t, const Image *atlas)
{
    int at[3];
    Vector3 p[3];
    Vector2 uv[3] = { 0 };
    float c[3][3];
    for (int k = 0; k < 3; ++k) {
        int i = at[k] = s->indices ? s->indices[t * 3 + k] : t * 3 + k;
        p[k] = Vector3Transform((Vector3){ s->vertices[i * 3], s->vertices[i * 3 + 1], s->vertices[i * 3 + 2] }, m->transform);
        if (s->texcoords) uv[k] = (Vector2){ s->texcoords[i * 2], s->texcoords[i * 2 + 1] };
        for (int ch = 0; ch < 3; ++ch) c[k][ch] = s->colors ? (float)s->colors[i * 4 + ch] : 160.0f;
    }
    bool textured = atlas && s->texcoords && uv[0].x >= 0.0f;
    bool skinned = s->boneIndices && s->boneWeights;
    Vector3 e1 = Vector3Subtract(p[1], p[0]), e2 = Vector3Subtract(p[2], p[0]);
    Vector3 facing = Vector3Normalize(Vector3CrossProduct(e1, e2));
    int steps = (int)(fmaxf(fmaxf(Vector3Length(e1), Vector3Length(e2)), Vector3Distance(p[1], p[2])) / (g->size * 0.6f)) + 1;
    Facets *l = g->facets;
    int facet = 0;
    if (l) {
        facet = l->count++;
        Facet *to = &l->of[facet];
        to->facing = facing;
        to->bone = NO_BONE;
        to->stuff = s->colors ? s->colors[at[0] * 4 + 3] : 255;
        float most = 0.0f;
        for (int k = 0; k < 12 && skinned; ++k) {
            float pull = s->boneWeights[at[k / 4] * 4 + k % 4];
            if (pull > most) { most = pull; to->bone = s->boneIndices[at[k / 4] * 4 + k % 4]; }
        }
        for (int k = 0; k < 3; ++k) {
            to->p[k] = p[k];
            to->color[k] = (Vector3){ c[k][0], c[k][1], c[k][2] };
        }
    }
    Vector3 drawn_in = Vector3Scale(facing, l ? -SLIM : 0.0f);   /* in blocks */
    for (int a = 0; a <= steps; ++a)
        for (int d = 0; d <= steps - a; ++d) {
            float u = (float)a / (float)steps, v = (float)d / (float)steps, share[3] = { 1.0f - u - v, u, v };
            Vector3 q = Vector3Add(p[0], Vector3Add(Vector3Scale(e1, u), Vector3Scale(e2, v)));
            float gx = (q.x - g->ox) / g->size, gy = (q.y - g->oy) / g->size, gz = (q.z - g->oz) / g->size;
            if (!(gx >= 0.0f && gy >= 0.0f && gz >= 0.0f && gx < (float)g->nx && gy < (float)g->ny && gz < (float)g->nz)) continue;
            if (l) remember_facet(l, (((int)gz * g->ny) + (int)gy) * g->nx + (int)gx, facet);
            Block *k = grid_at(g, (int)(gx + drawn_in.x), (int)(gy + drawn_in.y), (int)(gz + drawn_in.z));
            Vector3 tex = { 1.0f, 1.0f, 1.0f };
            if (textured) {
                /* a hair inside the triangle, so that no point reads the tile next door */
                float in = 0.98f, mid = (1.0f - in) / 3.0f;
                Vector2 w = { 0 };
                for (int j = 0; j < 3; ++j) w = Vector2Add(w, Vector2Scale(uv[j], share[j] * in + mid));
                tex = texel(atlas, w, &k->tile);
            }
            float red = (c[0][0] * share[0] + c[1][0] * share[1] + c[2][0] * share[2]) * tex.x;
            float green = (c[0][1] * share[0] + c[1][1] * share[1] + c[2][1] * share[2]) * tex.y;
            float blue = (c[0][2] * share[0] + c[1][2] * share[1] + c[2][2] * share[2]) * tex.z;
            k->r += red; k->g += green; k->b += blue;
            k->n += 1.0f;
            k->nx += facing.x; k->ny += facing.y; k->nz += facing.z;
            for (int j = 0; j < 3 && skinned; ++j)
                for (int b = 0; b < 4; ++b)
                    if (s->boneWeights[at[j] * 4 + b] * share[j] > 0.0f)
                        block_pull(k, s->boneIndices[at[j] * 4 + b], s->boneWeights[at[j] * 4 + b] * share[j]);
        }
}

/* Marks the air outside, so that no face is made inside a closed shape. The
 * flood runs on a byte for each block: the blocks themselves are too big to
 * wander through (a tree has hundreds of thousands). */
static bool flood_air(Grid *g)
{
    enum { UNSEEN, AIR, FULL };
    const int cells = g->nx * g->ny * g->nz, reach[3] = { 1, g->nx, g->nx * g->ny };
    int *stack = malloc((size_t)cells * sizeof *stack), depth = 0;
    unsigned char *is = malloc((size_t)cells);
    if (!stack || !is) { free(stack); free(is); return false; }
    for (int i = 0; i < cells; ++i) is[i] = g->blocks[i].n != 0.0f ? FULL : UNSEEN;
    stack[depth++] = 0;
    is[0] = AIR;
    while (depth > 0) {
        const int at = stack[--depth];
        const int on[3] = { at % g->nx, at / g->nx % g->ny, at / reach[2] }, size[3] = { g->nx, g->ny, g->nz };
        for (int axis = 0; axis < 3; ++axis) {
            const int back = at - reach[axis], ahead = at + reach[axis];
            if (on[axis] > 0 && is[back] == UNSEEN) { is[back] = AIR; stack[depth++] = back; }
            if (on[axis] < size[axis] - 1 && is[ahead] == UNSEEN) { is[ahead] = AIR; stack[depth++] = ahead; }
        }
    }
    for (int i = 0; i < cells; ++i) if (is[i] == AIR) g->blocks[i].n = -1.0f;
    free(stack);
    free(is);
    return true;
}

static void grid_free(Grid *g)
{
    free(g->blocks);
    free(g->kin);
    if (g->facets) {
        free(g->facets->of);
        free(g->facets->links);
        free(g->facets->first);
        free(g->facets);
    }
}

static Facets *facets_create(const Model *m, size_t blocks)
{
    size_t count = 0;
    for (int i = 0; i < m->meshCount; ++i) count += (size_t)m->meshes[i].triangleCount;
    Facets *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    l->of = malloc(count * sizeof *l->of + 1);
    l->first = malloc(blocks * sizeof *l->first);
    if (!l->of || !l->first) { free(l->of); free(l->first); free(l); return NULL; }
    for (size_t i = 0; i < blocks; ++i) l->first[i] = -1;
    return l;
}

/* Where hair lies on a cape a block holds some of both. It goes with the
 * stronger one: half way between them it would be torn out of either. */
static void choose_sides(Grid *g)
{
    for (int i = 0; i < g->nx * g->ny * g->nz; ++i) {
        Block *k = &g->blocks[i];
        unsigned char bone = strongest_bone(k);
        for (int b = 0; b < 4; ++b) if (k->pull[b] > 0.0f && !bones_touch(g, bone, k->bone[b])) k->pull[b] = 0.0f;
    }
}

static bool grid_fill(Grid *g, const Model *m, float size, const Image *atlas, bool sides)
{
    BoundingBox box = GetModelBoundingBox(*m);
    *g = (Grid){ .size = size };
    g->nx = (int)((box.max.x - box.min.x) / size) + 4;
    g->ny = (int)((box.max.y - box.min.y) / size) + 4;
    g->nz = (int)((box.max.z - box.min.z) / size) + 4;
    /* on the grid of the model's own origin */
    g->ox = (floorf(box.min.x / size) - 1.0f) * size;
    g->oy = (floorf(box.min.y / size) - 1.0f) * size;
    g->oz = (floorf(box.min.z / size) - 1.0f) * size;
    g->blocks = calloc((size_t)g->nx * g->ny * g->nz, sizeof *g->blocks);
    g->kin = kinship_create(m);
    if (!g->blocks || !g->kin) { grid_free(g); return false; }
    if (sides) g->facets = facets_create(m, (size_t)g->nx * g->ny * g->nz);
    for (int mi = 0; mi < m->meshCount; ++mi)
        for (int t = 0; t < m->meshes[mi].triangleCount && m->meshes[mi].vertices; ++t) fill_triangle(g, m, &m->meshes[mi], t, atlas);
    if (g->facets) choose_sides(g);
    if (flood_air(g)) return true;
    grid_free(g);
    return false;
}

/* The block's own colour, lighter or darker by up to 'vary': enough to tell
 * neighbours apart, less where a figure must read from a distance. */
#define VARY_THING    VOXEL_VARY
#define VARY_CREATURE VOXEL_VARY_FIGURE
#define SHADE_CREATURE 0.55f   /* of SHADE: round shapes are all steps */
static float block_tone(int x, int y, int z, float vary)
{
    unsigned h = (unsigned)x * 73856093u ^ (unsigned)y * 19349663u ^ (unsigned)z * 83492791u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return 1.0f - vary + 2.0f * vary * (float)(h & 255u) / 255.0f;
}

static Color block_color(const Block *k, int x, int y, int z, float vary)
{
    float tone = block_tone(x, y, z, vary) / k->n;
    return (Color){ (unsigned char)fminf(k->r * tone, 255.0f), (unsigned char)fminf(k->g * tone, 255.0f),
                    (unsigned char)fminf(k->b * tone, 255.0f), 255 };
}

static Vector3 grid_corner(const Grid *g, int x, int y, int z, const int c[3])
{
    return (Vector3){ g->ox + (float)(x + c[0]) * g->size, g->oy + (float)(y + c[1]) * g->size, g->oz + (float)(z + c[2]) * g->size };
}

static void put_face(Build *b, const Grid *g, int x, int y, int z, int f, Color c)
{
    Vector3 p[4];
    for (int q = 0; q < 4; ++q) p[q] = grid_corner(g, x, y, z, FACE[f][q]);
    build_quad(b, p, (Vector3){ (float)STEP[f][0], (float)STEP[f][1], (float)STEP[f][2] }, (Color[4]){ c, c, c, c });
}

Mesh voxel_textured_mesh(const Model *m, float size, const Image *atlas)
{
    Grid g;
    Build b = { 0 };
    if (!grid_fill(&g, m, size, atlas, false)) return build_take(&b);
    for (int z = 1; z < g.nz - 1; ++z)
        for (int y = 1; y < g.ny - 1; ++y)
            for (int x = 1; x < g.nx - 1; ++x) {
                const Block *k = grid_at(&g, x, y, z);
                if (k->n <= 0.0f) continue;
                Color c = block_color(k, x, y, z, VARY_THING);
                for (int f = 0; f < 6; ++f) {
                    if (grid_at(&g, x + STEP[f][0], y + STEP[f][1], z + STEP[f][2])->n >= 0.0f) continue;
                    int from = b.count;
                    put_face(&b, &g, x, y, z, f, shaded(c, SHADE[f]));
                    for (int v = from; v < b.count; ++v) b.uv[v * 2] = -1.0f - (float)k->tile;
                }
            }
    grid_free(&g);
    return build_take(&b);
}

/* ------------------------------------------------------- greedy meshing */

/* The colour of each side of each block, alpha 0 where there is nothing to
 * draw: six for a block, in the order of STEP. */
static Color *sides_create(const Grid *g) { return calloc((size_t)g->nx * g->ny * g->nz * 6, sizeof(Color)); }

static bool near_in_color(Color a, Color b, int tolerance)
{
    return b.a && abs(a.r - b.r) <= tolerance && abs(a.g - b.g) <= tolerance && abs(a.b - b.b) <= tolerance;
}

/* Every corner a hair outwards: where a long edge meets the corners of short
 * ones the rounding of the GPU would leave holes of a pixel. */
#define OVERLAP 0.01f

/* Joins the sides into the largest rectangles each one can start, each in the
 * mean colour of what it covers. Clears 'sides'. */
static void put_merged(Build *b, const Grid *g, Color *sides, VoxelMerge how, float shade)
{
    const int dim[3] = { g->nx, g->ny, g->nz }, step[3] = { 6, 6 * g->nx, 6 * g->nx * g->ny };
    const float origin[3] = { g->ox, g->oy, g->oz };
    for (int f = 0; f < 6; ++f) {
        const int axis = f / 2, u = axis == 0 ? 2 : 0, v = axis == 1 ? 2 : 1;
        for (int layer = 1; layer < dim[axis] - 1; ++layer)
            for (int j = 1; j < dim[v] - 1; ++j)
                for (int i = 1; i < dim[u] - 1; ++i) {
                    Color *first = &sides[layer * step[axis] + j * step[v] + i * step[u] + f];
                    if (!first->a) continue;
                    const Color like = *first;
                    int at[3], limit = how.longest > 0 ? how.longest : dim[u] + dim[v];
                    at[axis] = layer; at[u] = i; at[v] = j;
                    if (hypotf(g->ox + (float)at[0] * g->size, g->oz + (float)at[2] * g->size) < how.stem) limit *= 3;
                    int w = 1, h = 1;
                    while (w < limit && near_in_color(like, first[w * step[u]], how.tolerance)) ++w;   /* the outermost layer is empty and ends every run */
                    for (; h < limit; ++h) {
                        int n = 0;
                        while (n < w && near_in_color(like, first[h * step[v] + n * step[u]], how.tolerance)) ++n;
                        if (n < w) break;
                    }
                    int sum[3] = { 0, 0, 0 };
                    for (int y = 0; y < h; ++y)
                        for (int x = 0; x < w; ++x) {
                            Color *c = &first[y * step[v] + x * step[u]];
                            sum[0] += c->r; sum[1] += c->g; sum[2] += c->b;
                            c->a = 0;
                        }
                    const float tone = block_tone(at[0], at[1], at[2], how.vary) / (float)(w * h);
                    const Color mean = { (unsigned char)fminf((float)sum[0] * tone, 255.0f), (unsigned char)fminf((float)sum[1] * tone, 255.0f),
                                         (unsigned char)fminf((float)sum[2] * tone, 255.0f), 255 }, lit = shaded(mean, shade < 1.0f ? Lerp(1.0f, SHADE[f], shade) : SHADE[f]);
                    Vector3 p[4];
                    for (int q = 0; q < 4; ++q) {
                        float *to = (float *)&p[q];
                        to[axis] = origin[axis] + (float)(layer + FACE[f][q][axis]) * g->size;
                        to[u] = origin[u] + ((float)i + (FACE[f][q][u] ? (float)w + OVERLAP : -OVERLAP)) * g->size;
                        to[v] = origin[v] + ((float)j + (FACE[f][q][v] ? (float)h + OVERLAP : -OVERLAP)) * g->size;
                    }
                    build_quad(b, p, (Vector3){ (float)STEP[f][0], (float)STEP[f][1], (float)STEP[f][2] }, (Color[4]){ lit, lit, lit, lit });
                }
    }
}

/* The mixed colour of a block without a shade of its own. */
static Color plain_color(const Block *k)
{
    return (Color){ (unsigned char)fminf(k->r / k->n, 255.0f), (unsigned char)fminf(k->g / k->n, 255.0f), (unsigned char)fminf(k->b / k->n, 255.0f), 255 };
}

Mesh voxel_merged_mesh(const Model *m, float size, VoxelMerge how)
{
    Grid g;
    Build b = { 0 };
    if (!grid_fill(&g, m, size, NULL, false)) return build_take(&b);
    Color *sides = sides_create(&g);
    for (int z = 1; z < g.nz - 1 && sides; ++z)
        for (int y = 1; y < g.ny - 1; ++y)
            for (int x = 1; x < g.nx - 1; ++x) {
                const Block *k = grid_at(&g, x, y, z);
                if (k->n <= 0.0f) continue;
                for (int f = 0; f < 6; ++f)
                    if (grid_at(&g, x + STEP[f][0], y + STEP[f][1], z + STEP[f][2])->n < 0.0f) sides[((z * g.ny + y) * g.nx + x) * 6 + f] = plain_color(k);
            }
    if (sides) put_merged(&b, &g, sides, how, 1.0f);
    free(sides);
    grid_free(&g);
    return build_take(&b);
}

Mesh voxel_model_mesh(const Model *m, float size) { return voxel_textured_mesh(m, size, NULL); }

static Vector3 block_middle(const Grid *g, int x, int y, int z)
{
    return (Vector3){ g->ox + ((float)x + 0.5f) * g->size, g->oy + ((float)y + 0.5f) * g->size, g->oz + ((float)z + 0.5f) * g->size };
}

Mesh voxel_figure_mesh(const Model *m, float size, const VoxelPaint *paint)
{
    Grid g;
    Build b = { 0 };
    if (!grid_fill(&g, m, size, NULL, true)) return build_take(&b);
    Color *sides = sides_create(&g);
    for (int z = 1; z < g.nz - 1 && sides; ++z)
        for (int y = 1; y < g.ny - 1; ++y)
            for (int x = 1; x < g.nx - 1; ++x) {
                Block *k = grid_at(&g, x, y, z);
                if (k->n <= 0.0f) continue;
                for (int f = 0; f < 6; ++f) {
                    if (grid_at(&g, x + STEP[f][0], y + STEP[f][1], z + STEP[f][2])->n >= 0.0f) continue;
                    if (g.facets) take_side(&g, k, NO_BONE, x, y, z, f);
                    if (paint) {
                        Vector3 c = { k->r / k->n, k->g / k->n, k->b / k->n };
                        paint->side(paint->data, k->stuff, block_middle(&g, x, y, z), (Vector3){ (float)STEP[f][0], (float)STEP[f][1], (float)STEP[f][2] }, &c);
                        k->r = c.x * k->n; k->g = c.y * k->n; k->b = c.z * k->n;
                    }
                    sides[((z * g.ny + y) * g.nx + x) * 6 + f] = plain_color(k);
                }
            }
    if (sides) put_merged(&b, &g, sides, (VoxelMerge){ .tolerance = 3 }, SHADE_CREATURE);
    free(sides);
    grid_free(&g);
    return build_take(&b);
}

Mesh voxel_surface_mesh(const Mesh *s, float size, float floor_y)
{
    enum { SIDE = 64 };   /* blocks: a whole dungeon at once would be a big grid of mostly nothing */
    Build b = { 0 };
    Model one = { .transform = MatrixIdentity(), .meshCount = 1, .meshes = (Mesh *)s };
    BoundingBox box = GetModelBoundingBox(one);
    float span = SIDE * size;
    Grid g = { .nx = SIDE + 2, .ny = (int)((box.max.y - box.min.y) / size) + 4, .nz = SIDE + 2, .size = size };
    const float top = floor_y + 0.01f * size;   /* a hair above: the floor itself falls into the block below */
    g.oy = top + (floorf((box.min.y - top) / size) - 1.0f) * size;
    size_t cells = (size_t)g.nx * g.ny * g.nz;
    g.blocks = malloc(cells * sizeof *g.blocks);
    for (float z0 = floorf(box.min.z / span) * span; g.blocks && z0 < box.max.z; z0 += span)
        for (float x0 = floorf(box.min.x / span) * span; x0 < box.max.x; x0 += span) {
            /* one row of the neighbours all round, to know which faces they cover */
            g.ox = x0 - size;
            g.oz = z0 - size;
            memset(g.blocks, 0, cells * sizeof *g.blocks);
            bool any = false;
            for (int t = 0; t < s->triangleCount; ++t) {
                const float *v = &s->vertices[t * 9];
                if (fmaxf(v[0], fmaxf(v[3], v[6])) < g.ox || fminf(v[0], fminf(v[3], v[6])) > x0 + span + size ||
                    fmaxf(v[2], fmaxf(v[5], v[8])) < g.oz || fminf(v[2], fminf(v[5], v[8])) > z0 + span + size) continue;
                fill_triangle(&g, &one, s, t, NULL);
                any = true;
            }
            for (int z = 1; any && z <= SIDE; ++z)
                for (int y = 1; y < g.ny - 1; ++y)
                    for (int x = 1; x <= SIDE; ++x) {
                        const Block *k = grid_at(&g, x, y, z);
                        if (k->n <= 0.0f) continue;
                        Color c = block_color(k, x, y, z, VARY_THING);
                        for (int f = 0; f < 6; ++f) {
                            if (grid_at(&g, x + STEP[f][0], y + STEP[f][1], z + STEP[f][2])->n > 0.0f) continue;
                            float seen = k->nx * (float)STEP[f][0] + k->ny * (float)STEP[f][1] + k->nz * (float)STEP[f][2];
                            if (seen < -0.35f * k->n) continue;   /* the back of the rock */
                            put_face(&b, &g, x, y, z, f, shaded(c, SHADE[f]));
                        }
                    }
        }
    grid_free(&g);
    return build_take(&b);
}

/* ------------------------------------------------------------- both looks */

static bool look_on;

void voxel_look_set(bool on) { look_on = on; }
bool voxel_look(void)        { return look_on; }

/* The stone or the light of a thing, in blocks of the same size; 'swell'
 * pushes the light's blocks out of the stone they share a place with. Any thread. */
static Mesh look_mesh(const LookModel *l)
{
    Model still = l->facets;
    still.transform = MatrixIdentity();   /* callers place the thing with it */
    const float size = l->size > 0.0f ? l->size : voxel_model_size(&l->facets);
    Mesh mesh = voxel_model_mesh(&still, size);
    if (l->stuff) fine_tag(&mesh, l->stuff, size);
    for (int i = 0; i < mesh.vertexCount * 3; ++i) mesh.vertices[i] += mesh.normals[i] * l->swell;
    return mesh;
}

static Model model_of(const Model *facets, Mesh mesh)
{
    if (mesh.vertexCount == 0) return *facets;
    UploadMesh(&mesh, false);
    Model blocks = LoadModelFromMesh(mesh);
    for (int i = 0; i < blocks.materialCount && facets->materialCount > 0; ++i) {
        blocks.materials[i].shader = facets->materials[0].shader;
        blocks.materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = facets->materials[0].maps[MATERIAL_MAP_DIFFUSE].texture;
    }
    return blocks;
}

typedef struct LookCut {
    LookModel *of;
    LookModel  from;   /* a copy: the thing may be drawn, and placed, meanwhile */
    Mesh       mesh;
} LookCut;

static void look_cut_run(void *data, int worker)
{
    (void)worker;
    LookCut *c = data;
    c->mesh = look_mesh(&c->from);
}

static void look_cut_done(void *data)
{
    LookCut *c = data;
    LookModel *l = c->of;
    l->cut = NULL;
    if (l->blocks.meshCount == 0) l->blocks = model_of(&l->facets, c->mesh);
    else UnloadMesh(c->mesh);   /* it was drawn before this was ready */
    free(c);
}

void look_model_prepare(LookModel *l, JobPool *jobs)
{
    enum { PRIORITY = 1 };
    if (!jobs || l->cut || l->blocks.meshCount || l->facets.meshCount == 0) return;
    LookCut *c = calloc(1, sizeof *c);
    if (!c) return;
    *c = (LookCut){ .of = l, .from = *l };
    if (jobs_submit(jobs, PRIORITY, look_cut_run, look_cut_done, c)) l->cut = c;
    else free(c);
}

Model *look_model(LookModel *l)
{
    if (!look_on || l->facets.meshCount == 0) return &l->facets;
    if (l->blocks.meshCount == 0) l->blocks = model_of(&l->facets, look_mesh(l));
    return &l->blocks;
}

void look_model_unload(LookModel *l)
{
    if (l->blocks.meshCount && l->blocks.meshes != l->facets.meshes) UnloadModel(l->blocks);
    if (l->facets.meshCount) UnloadModel(l->facets);
    *l = (LookModel){ 0 };
}

/* -------------------------------------------------------------- creatures */

/* A corner of a block, hung on up to four bones. */
typedef struct Joint {
    Vector3       rest;
    unsigned char bone[4];
    float         pull[4];
} Joint;

/* Four vertices and two triangles for each face; indices are 16 bits wide,
 * so a finely cut figure takes more than one mesh. */
#define FACES_PER_MESH (65535 / 4)
#define MAX_MESHES     4

struct VoxelSkin {
    Mesh     meshes[MAX_MESHES];
    int      mesh_count;
    Joint   *joints;
    int      joint_count;
    int     *joint_of;    /* for each vertex, through all meshes */
    Vector4 *moved;       /* where the pose puts each joint; w means nothing */
};

/* The corner's pull is the mean of the blocks around it that belong together. */
static Joint make_joint(const Grid *g, int x, int y, int z, const int c[3], unsigned char bone)
{
    Block sum = { 0 };
    for (int i = 0; i < 8; ++i) {
        const Block *k = grid_at(g, x + c[0] - (i & 1), y + c[1] - (i >> 1 & 1), z + c[2] - (i >> 2));
        if (k->n <= 0.0f || !bones_touch(g, bone, strongest_bone(k))) continue;
        for (int b = 0; b < 4; ++b) if (k->pull[b] > 0.0f) block_pull(&sum, k->bone[b], k->pull[b] / k->n);
    }
    Joint j = { .rest = grid_corner(g, x, y, z, c) };
    float all = 0.0f;
    for (int b = 0; b < 4; ++b) all += sum.pull[b];
    for (int b = 0; b < 4; ++b) if (sum.pull[b] < all * 0.08f) sum.pull[b] = 0.0f;   /* cheaper to pose, and nobody sees it */
    all = 0.0f;
    for (int b = 0; b < 4; ++b) all += sum.pull[b];
    if (all <= 0.0f) { j.pull[0] = 1.0f; return j; }
    int n = 0;   /* the bones that pull come first */
    for (int b = 0; b < 4; ++b) if (sum.pull[b] > 0.0f) { j.bone[n] = sum.bone[b]; j.pull[n++] = sum.pull[b] / all; }
    return j;
}

/* Corners shared by blocks of one bone are one joint: 'first' and 'next'
 * chain the joints that lie on one grid point. */
typedef struct JointList { int *first, *next; unsigned char *bone; } JointList;

static int find_joint(VoxelSkin *s, JointList *l, const Grid *g, int x, int y, int z, const int c[3], unsigned char bone)
{
    int at = ((z + c[2]) * g->ny + y + c[1]) * g->nx + x + c[0];
    for (int i = l->first[at]; i >= 0; i = l->next[i]) if (l->bone[i] == bone) return i;
    int i = s->joint_count++;
    s->joints[i] = make_joint(g, x, y, z, c, bone);
    l->bone[i] = bone;
    l->next[i] = l->first[at];
    l->first[at] = i;
    return i;
}

static bool open_face(const Grid *g, const Block *k, int x, int y, int z, int f)
{
    const Block *o = grid_at(g, x + STEP[f][0], y + STEP[f][1], z + STEP[f][2]);
    return o->n < 0.0f || (o->n > 0.0f && !bones_touch(g, strongest_bone(k), strongest_bone(o)));
}

static int count_faces(const Grid *g)
{
    int faces = 0;
    for (int z = 1; z < g->nz - 1; ++z)
        for (int y = 1; y < g->ny - 1; ++y)
            for (int x = 1; x < g->nx - 1; ++x) {
                const Block *k = grid_at(g, x, y, z);
                for (int f = 0; f < 6 && k->n > 0.0f; ++f) faces += open_face(g, k, x, y, z, f);
            }
    return faces;
}

static bool make_mesh(Mesh *m, int faces)
{
    size_t v = (size_t)faces * 4;
    m->vertexCount = faces * 4;
    m->triangleCount = faces * 2;
    m->vertices = calloc(v * 3, sizeof(float));
    m->normals = calloc(v * 3, sizeof(float));
    m->texcoords = calloc(v * 2, sizeof(float));
    m->colors = calloc(v * 4, 1);
    m->indices = calloc((size_t)faces * 6, sizeof(unsigned short));
    return m->vertices && m->normals && m->texcoords && m->colors && m->indices;
}

/* `small`: how many of the shader's small blocks go along an edge. A creature
 * bends, so each of its faces says itself where on it a small block lies. */
static void put_skin_face(Mesh *m, int face, const Vector3 corner[4], int f, Color lit, int small)
{
    static const int UV[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    const int from[2] = { face % 61 * 8, face % 67 * 8 };   /* no two alike side by side */
    if (small > 1) lit.a = STUFF_SKIN;
    static const int ORDER[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; ++i) m->indices[face * 6 + i] = (unsigned short)(face * 4 + ORDER[i]);
    for (int q = 0; q < 4; ++q) {
        int v = face * 4 + q;
        memcpy(&m->vertices[v * 3], &corner[q], 3 * sizeof(float));
        for (int i = 0; i < 3; ++i) m->normals[v * 3 + i] = (float)STEP[f][i];
        for (int i = 0; i < 2; ++i) m->texcoords[v * 2 + i] = small > 1 ? (float)(from[i] + UV[q][i] * small) : -1.0f;
        memcpy(&m->colors[v * 4], &lit, 4);
    }
}

VoxelSkin *voxel_skin_cut(const Model *m, float size, const Image *atlas, VoxelWeave weave)
{
    Grid g;
    int faces;
    for (;; size *= 1.1f) {
        if (!grid_fill(&g, m, size, atlas, atlas == NULL)) return NULL;
        faces = count_faces(&g);
        if (faces <= FACES_PER_MESH * MAX_MESHES) break;
        grid_free(&g);
    }
    VoxelSkin *s = calloc(1, sizeof *s);
    size_t cells = (size_t)g.nx * g.ny * g.nz, corners = (size_t)faces * 4;
    JointList l = { malloc(cells * sizeof(int)), malloc(corners * sizeof(int) + 1), malloc(corners + 1) };
    bool ok = faces > 0 && s && l.first && l.next && l.bone;
    if (ok) {
        s->joints = malloc(corners * sizeof *s->joints);
        s->joint_of = malloc(corners * sizeof *s->joint_of);
        s->mesh_count = (faces + FACES_PER_MESH - 1) / FACES_PER_MESH;
        ok = s->joints && s->joint_of;
        for (int i = 0; i < s->mesh_count; ++i) ok &= make_mesh(&s->meshes[i], (int)fminf((float)(faces - i * FACES_PER_MESH), FACES_PER_MESH));
    }
    for (size_t i = 0; i < cells && ok; ++i) l.first[i] = -1;
    int face = 0;
    for (int z = 1; z < g.nz - 1 && ok; ++z)
        for (int y = 1; y < g.ny - 1; ++y)
            for (int x = 1; x < g.nx - 1; ++x) {
                Block *k = grid_at(&g, x, y, z);
                if (k->n <= 0.0f) continue;
                for (int f = 0; f < 6; ++f) {
                    if (!open_face(&g, k, x, y, z, f)) continue;
                    Vector3 corner[4];
                    for (int q = 0; q < 4; ++q) {
                        int j = find_joint(s, &l, &g, x, y, z, FACE[f][q], strongest_bone(k));
                        s->joint_of[face * 4 + q] = j;
                        corner[q] = s->joints[j].rest;
                    }
                    if (g.facets && !take_side(&g, k, strongest_bone(k), x, y, z, f)) take_side(&g, k, NO_BONE, x, y, z, f);
                    if (g.facets && weave) {
                        Vector3 c = { k->r / k->n, k->g / k->n, k->b / k->n };
                        weave(k->stuff, block_middle(&g, x, y, z), (Vector3){ (float)STEP[f][0], (float)STEP[f][1], (float)STEP[f][2] }, &c);
                        k->r = c.x * k->n; k->g = c.y * k->n; k->b = c.z * k->n;
                    }
                    put_skin_face(&s->meshes[face / FACES_PER_MESH], face % FACES_PER_MESH, corner, f,
                                  shaded(block_color(k, x, y, z, VARY_CREATURE), Lerp(1.0f, SHADE[f], SHADE_CREATURE)), (int)roundf(size / FIGURE_BLOCK));
                    ++face;
                }
            }
    free(l.first); free(l.next); free(l.bone);
    grid_free(&g);
    if (ok) {
        s->moved = malloc((size_t)s->joint_count * sizeof *s->moved);
        ok = s->moved != NULL;
    }
    if (!ok) { voxel_skin_free(s); return NULL; }
    return s;
}

Mesh voxel_person_mesh(const Model *m, float size, const VoxelPaint *paint)
{
    Grid g;
    Build b = { 0 };
    if (!grid_fill(&g, m, size, NULL, true)) return (Mesh){ 0 };
    const int faces = count_faces(&g);
    const size_t cells = (size_t)g.nx * g.ny * g.nz, corners = (size_t)faces * 4;
    VoxelSkin s = { .joints = malloc(corners * sizeof(Joint) + 1) };
    JointList l = { malloc(cells * sizeof(int)), malloc(corners * sizeof(int) + 1), malloc(corners + 1) };
    unsigned char *bone = malloc((size_t)faces * 6 * 4 + 1);
    float *pull = malloc((size_t)faces * 6 * 4 * sizeof(float) + 1);
    const bool ok = s.joints && l.first && l.next && l.bone && bone && pull && g.facets;
    for (size_t i = 0; i < cells && ok; ++i) l.first[i] = -1;
    for (int z = 1; z < g.nz - 1 && ok; ++z)
        for (int y = 1; y < g.ny - 1; ++y)
            for (int x = 1; x < g.nx - 1; ++x) {
                Block *k = grid_at(&g, x, y, z);
                if (k->n <= 0.0f) continue;
                const unsigned char of = strongest_bone(k);
                for (int f = 0; f < 6; ++f) {
                    if (!open_face(&g, k, x, y, z, f)) continue;
                    const Vector3 normal = { (float)STEP[f][0], (float)STEP[f][1], (float)STEP[f][2] };
                    if (!take_side(&g, k, of, x, y, z, f)) take_side(&g, k, NO_BONE, x, y, z, f);
                    Vector3 c = { k->r / k->n, k->g / k->n, k->b / k->n };
                    paint->side(paint->data, k->stuff, block_middle(&g, x, y, z), normal, &c);
                    k->r = c.x * k->n; k->g = c.y * k->n; k->b = c.z * k->n;
                    static const int ORDER[6] = { 0, 1, 2, 0, 2, 3 };
                    Joint hung[4];
                    for (int q = 0; q < 4; ++q) hung[q] = s.joints[find_joint(&s, &l, &g, x, y, z, FACE[f][q], of)];
                    for (int i = 0; i < 6 && b.count / 6 < faces; ++i) {
                        memcpy(&bone[(b.count + i) * 4], hung[ORDER[i]].bone, 4);
                        memcpy(&pull[(b.count + i) * 4], hung[ORDER[i]].pull, 4 * sizeof(float));
                    }
                    put_face(&b, &g, x, y, z, f, shaded(plain_color(k), Lerp(1.0f, SHADE[f], SHADE_CREATURE)));
                }
            }
    free(s.joints); free(l.first); free(l.next); free(l.bone);
    grid_free(&g);
    Mesh mesh = build_take(&b);
    mesh.boneIndices = bone;
    mesh.boneWeights = pull;
    return mesh;
}

void voxel_skin_upload(VoxelSkin *s)
{
    for (int i = 0; i < s->mesh_count; ++i) UploadMesh(&s->meshes[i], true);
}

VoxelSkin *voxel_skin_create(const Model *m, float size, const Image *atlas)
{
    VoxelSkin *s = voxel_skin_cut(m, size, atlas, NULL);
    if (s) voxel_skin_upload(s);
    return s;
}

void voxel_skin_free(VoxelSkin *s)
{
    if (!s) return;
    for (int i = 0; i < s->mesh_count; ++i) UnloadMesh(s->meshes[i]);
    free(s->joints);
    free(s->joint_of);
    free(s->moved);
    free(s);
}

int voxel_skin_sides(const VoxelSkin *s)
{
    int sides = 0;
    for (int i = 0; s && i < s->mesh_count; ++i) sides += s->meshes[i].triangleCount / 2;
    return sides;
}

/* The mage alone has some 40000 joints to move in every frame, so where the
 * processor can take four numbers at a time it does. */
#if defined(__SSE2__) || defined(_M_X64)
static void move_joints(const Joint *j, int count, const Matrix *bones, Vector4 *moved)
{
    enum { MAX_BONES = 256 };   /* a joint names its bones in a byte */
    __m128 axis[MAX_BONES][4];  /* the columns of each bone's matrix, set when first asked for */
    unsigned char known[MAX_BONES] = { 0 };
    for (int i = 0; i < count; ++i, ++j) {
        const __m128 x = _mm_set1_ps(j->rest.x), y = _mm_set1_ps(j->rest.y), z = _mm_set1_ps(j->rest.z);
        __m128 at = _mm_setzero_ps();
        for (int b = 0; b < 4 && j->pull[b] > 0.0f; ++b) {
            const int k = j->bone[b];
            __m128 *a = axis[k];
            if (!known[k]) {
                const Matrix *t = &bones[k];
                a[0] = _mm_setr_ps(t->m0, t->m1, t->m2, 0.0f);
                a[1] = _mm_setr_ps(t->m4, t->m5, t->m6, 0.0f);
                a[2] = _mm_setr_ps(t->m8, t->m9, t->m10, 0.0f);
                a[3] = _mm_setr_ps(t->m12, t->m13, t->m14, 0.0f);
                known[k] = 1;
            }
            __m128 p = _mm_add_ps(_mm_add_ps(_mm_mul_ps(a[0], x), _mm_mul_ps(a[1], y)), _mm_add_ps(_mm_mul_ps(a[2], z), a[3]));
            at = _mm_add_ps(at, _mm_mul_ps(p, _mm_set1_ps(j->pull[b])));
        }
        _mm_storeu_ps(&moved[i].x, at);
    }
}
#else
static void move_joints(const Joint *j, int count, const Matrix *bones, Vector4 *moved)
{
    for (int i = 0; i < count; ++i, ++j) {
        const float x = j->rest.x, y = j->rest.y, z = j->rest.z;
        Vector4 at = { 0 };
        for (int b = 0; b < 4 && j->pull[b] > 0.0f; ++b) {
            const float p = j->pull[b];
            const Matrix *t = &bones[j->bone[b]];
            at.x += p * (t->m0 * x + t->m4 * y + t->m8 * z + t->m12);
            at.y += p * (t->m1 * x + t->m5 * y + t->m9 * z + t->m13);
            at.z += p * (t->m2 * x + t->m6 * y + t->m10 * z + t->m14);
        }
        moved[i] = at;
    }
}
#endif

void voxel_skin_pose(VoxelSkin *s, const Model *posed)
{
    move_joints(s->joints, s->joint_count, posed->boneMatrices, s->moved);
    const int *joint = s->joint_of;
    for (int i = 0; i < s->mesh_count; ++i) {
        Mesh *m = &s->meshes[i];
        float *to = m->vertices;
        for (int v = 0; v < m->vertexCount; ++v, to += 3) {
            const Vector4 *from = &s->moved[*joint++];
            to[0] = from->x;
            to[1] = from->y;
            to[2] = from->z;
        }
        UpdateMeshBuffer(*m, 0, m->vertices, m->vertexCount * 3 * (int)sizeof(float), 0);
    }
}

void voxel_skin_draw(VoxelSkin *s, const Model *posed, Vector3 pos, float yaw, Vector3 scale, Color tint)
{
    int material[MAX_MESHES] = { 0 };
    Model blocks = { .transform = posed->transform, .meshCount = s->mesh_count, .materialCount = posed->materialCount,
                     .meshes = s->meshes, .materials = posed->materials, .meshMaterial = material };
    for (int i = 0; i < s->mesh_count && posed->meshMaterial; ++i) material[i] = posed->meshMaterial[0];
    DrawModelEx(blocks, pos, (Vector3){ 0, 1, 0 }, yaw * RAD2DEG, scale, tint);
}
