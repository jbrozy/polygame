#include "fine_props.h"
#include "fine_blocks.h"
#include "voxel.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>

#define SMALL LAND_BLOCK

float fine_size(float size) { return size < 0.75f * SMALL ? size : fmaxf(1.0f, roundf(size / SMALL)) * SMALL; }

/* The models have one colour a corner and nothing that says bark or leaf, but
 * nothing brown is a leaf, except on a beech in autumn, whose bark is grey. */
FineStuff fine_prop_stuff(PropKind kind, Color c)
{
    const int r = c.r, g = c.g, b = c.b, top = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const bool shines = top > 190;   /* eyes, runes, caps that glow */
    switch (kind) {
    case PROP_TREE_BEECH_A: case PROP_TREE_BEECH_B:
        return r * 5 > b * 8 ? STUFF_LEAVES : STUFF_BARK;
    case PROP_TREE_OAK_A: case PROP_TREE_OAK_B: case PROP_TREE_ANCIENT: case PROP_TREE_ANCIENT_DARK:
        return g >= r ? STUFF_LEAVES : STUFF_BARK;
    case PROP_TREE_FIR_A: case PROP_TREE_FIR_B: case PROP_TREE_FIR_YOUNG:
    case PROP_BUSH_A: case PROP_BUSH_B: case PROP_BRAMBLE: case PROP_FERN_A: case PROP_FERN_B:
        return r * 10 > g * 12 ? STUFF_BARK : STUFF_LEAVES;
    case PROP_TREE_DEAD_A: case PROP_TREE_DEAD_B: case PROP_TREE_SPOOKY_A: case PROP_TREE_SPOOKY_B:
    case PROP_TREE_SPOOKY_C: case PROP_TREE_SPOOKY_EYES:
    case PROP_STUMP_CUT: case PROP_STUMP_BROKEN: case PROP_LOG_FALLEN: case PROP_BRANCH_FALLEN:
        return shines ? STUFF_PLAIN : STUFF_BARK;
    case PROP_ROCK_SMALL: case PROP_ROCK_MEDIUM: case PROP_ROCK_BOULDER: case PROP_ROCK_CLUSTER: case PROP_ROCK_OUTCROP:
    case PROP_ROCK_MOSSY_A: case PROP_ROCK_MOSSY_B: case PROP_ROCK_MOSSY_C: case PROP_RUNE_STONE: case PROP_RUIN_COLUMNS:
        return shines ? STUFF_PLAIN : STUFF_STONE;
    default:
        return STUFF_PLAIN;
    }
}

static bool divides(float size) { return size > 0.99f * SMALL; }

void fine_prop_tag(Mesh *m, PropKind kind, float size)
{
    for (int v = 0; v < m->vertexCount && m->colors && divides(size); ++v) {
        unsigned char *c = &m->colors[v * 4];
        c[3] = (unsigned char)fine_prop_stuff(kind, (Color){ c[0], c[1], c[2], 255 });
    }
}

void fine_tag(Mesh *m, FineStuff all, float size)
{
    for (int v = 0; v < m->vertexCount && m->colors && divides(size); ++v) m->colors[v * 4 + 3] = (unsigned char)all;
}

/* -------------------------------------------------------------- near cuts */

typedef struct Cut {
    FineProps  *of;
    PropKind    kind;
    StaticPack *pack;
    StaticMesh *mesh;
    bool        asked;
} Cut;

struct FineProps {
    const Model *facets;
    const bool  *loaded;
    FineMerge    how;
    JobPool     *jobs;
    Cut          cut[PROP_COUNT];
};

/* Metres: a sheet of faces grows with the square of what
 * the thing measures, and trees are nearly all surface. */
static float edge_of(const Model *m)
{
    const BoundingBox b = GetModelBoundingBox(*m);
    const Vector3 d = Vector3Subtract(b.max, b.min);
    const float most = fmaxf(d.x, fmaxf(d.y, d.z));
    const float cut = most < 1.5f ? 0.018f : most < 3.0f ? 0.036f : most < 5.0f ? 0.054f : most < 12.95f ? 0.072f : 0.090f;
    return fine_size(fmaxf(cut, fminf(SMALL, voxel_model_size(m))));
}

static void cut_run(void *data, int worker)
{
    (void)worker;
    Cut *c = data;
    const Model *facets = &c->of->facets[c->kind];
    const float size = edge_of(facets);
    Mesh m = voxel_merged_mesh(facets, size, c->of->how(c->kind, size));
    fine_prop_tag(&m, c->kind, size);
    c->pack = static_mesh_pack(&m, (StaticGrid){ .cells = 1, .block = size, .vary = VOXEL_VARY });
}

static void cut_done(void *data)
{
    Cut *c = data;
    c->mesh = static_mesh_upload(c->pack);
    c->pack = NULL;
}

FineProps *fine_props_create(const Model *facets, const bool *loaded, FineMerge how, JobPool *jobs)
{
    FineProps *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->facets = facets;
    f->loaded = loaded;
    f->how = how;
    f->jobs = jobs;
    for (int k = 0; k < PROP_COUNT; ++k) f->cut[k] = (Cut){ .of = f, .kind = (PropKind)k };
    return f;
}

void fine_props_destroy(FineProps *f)
{
    if (!f) return;
    for (int k = 0; k < PROP_COUNT; ++k) {
        if (f->cut[k].pack) static_mesh_discard(f->cut[k].pack);
        if (f->cut[k].mesh) static_mesh_free(f->cut[k].mesh);
    }
    free(f);
}

const StaticMesh *fine_props_get(FineProps *f, PropKind kind)
{
#ifdef __EMSCRIPTEN__
    (void)f; (void)kind;
    return NULL;
#else
    enum { PRIORITY = 4 };   /* the ground and its props come first */
    if (!f || !f->jobs || !f->loaded[kind]) return NULL;
    Cut *c = &f->cut[kind];
    if (!c->asked) c->asked = jobs_submit(f->jobs, PRIORITY, cut_run, cut_done, c);
    return c->mesh;
#endif
}
