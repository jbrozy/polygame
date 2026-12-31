#include "building_render.h"
#include "block_mesh.h"
#include "static_mesh.h"
#include "../platform/jobs.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>

#define MAX_SETS     160     /* two for every cell in view (site_render.c) */
#define MAX_JOBS     4       /* meshes in the making at once: the ground comes first */
#define JOB_PRIORITY 4
#define KEEP_FACTOR  1.35f   /* a mesh is dropped this much further off than it is wanted */

/* Up to how far away each detail is wanted, in metres from the walls. */
static const float REACH[BLOCKS_DETAILS] = {
    [BLOCKS_ALL] = 26.0f, [BLOCKS_OUTSIDE] = 110.0f, [BLOCKS_FAR] = BUILDING_VIEW_METRES,
};

typedef struct View {
    Building    b;
    BoundingBox box;
    StaticMesh *mesh[BLOCKS_DETAILS];
    bool        tried[BLOCKS_DETAILS];   /* built or being built; an empty mesh stays NULL */
} View;

typedef struct Set { u32 id, count; View *view; } Set;

struct BuildingRenderer {
    JobPool *jobs;
    Set      set[MAX_SETS];
    u32      next_id;
    int      in_work;
    float    stream_ms;
};

typedef struct Job {
    BuildingRenderer *r;
    u32         set, index;
    Building    b;
    BlockDetail detail;
    StaticPack *pack;
} Job;

static float metres(i32 blocks) { return (float)blocks * 0.25f; }

BuildingRenderer *building_render_create(JobPool *jobs)
{
    BuildingRenderer *r = calloc(1, sizeof *r);
    if (r) r->jobs = jobs;
    return r;
}

static Set *find_set(BuildingRenderer *r, u32 id)
{
    for (int i = 0; i < MAX_SETS; ++i) if (id && r->set[i].id == id) return &r->set[i];
    return NULL;
}

static void drop_mesh(View *v, int detail)
{
    if (v->mesh[detail]) static_mesh_free(v->mesh[detail]);
    v->mesh[detail] = NULL;
    v->tried[detail] = false;
}

void building_render_remove(BuildingRenderer *r, u32 id)
{
    Set *s = find_set(r, id);
    if (!s) return;
    for (u32 i = 0; i < s->count; ++i)
        for (int d = 0; d < BLOCKS_DETAILS; ++d) drop_mesh(&s->view[i], d);
    free(s->view);
    *s = (Set){ 0 };
}

void building_render_destroy(BuildingRenderer *r)
{
    if (!r) return;
    for (int i = 0; i < MAX_SETS; ++i) building_render_remove(r, r->set[i].id);
    free(r);
}

u32 building_render_add(BuildingRenderer *r, const Building *buildings, u32 count)
{
    Set *s = NULL;
    for (int i = 0; i < MAX_SETS && !s; ++i) if (r->set[i].id == 0) s = &r->set[i];
    if (!s || count == 0) return 0;
    View *view = calloc(count, sizeof *view);
    if (!view) return 0;
    for (u32 i = 0; i < count; ++i) {
        const Building *b = &buildings[i];
        view[i].b = *b;
        view[i].box = (BoundingBox){ { metres(b->x), metres(b->y - 3), metres(b->z) },
                                     { metres(b->x + building_size_x(b)), metres(b->y + b->height), metres(b->z + building_size_z(b)) } };
    }
    if (++r->next_id == 0) r->next_id = 1;
    *s = (Set){ r->next_id, count, view };
    return s->id;
}

/* ---------------------------------------------------------------- building */

static void job_run(void *data, int worker)
{
    (void)worker;
    Job *j = data;
    BlockGrid g;
    if (!building_cut(&j->b, &g)) return;
    Mesh mesh = block_mesh(&g, j->detail, !building_is_bridge(j->b.kind));
    /* a castle is drawn in parts, so that its far side can be left out */
    const int cells = g.w > 120 || g.d > 120 ? 4 : 1;
    j->pack = static_mesh_pack(&mesh, (StaticGrid){ .x0 = metres(g.x), .z0 = metres(g.z), .size = metres(g.w > g.d ? g.w : g.d) / (float)cells, .cells = cells, .lamps = true });
    block_grid_free(&g);
}

static void job_done(void *data)
{
    Job *j = data;
    j->r->in_work--;
    const Set *s = find_set(j->r, j->set);
    if (!j->pack) { free(j); return; }
    if (s && s->view[j->index].tried[j->detail]) s->view[j->index].mesh[j->detail] = static_mesh_upload(j->pack);
    else static_mesh_discard(j->pack);   /* out of reach again */
    free(j);
}

static void start(BuildingRenderer *r, u32 set, u32 index, View *v, BlockDetail detail)
{
    Job *j = calloc(1, sizeof *j);
    if (!j) return;
    *j = (Job){ .r = r, .set = set, .index = index, .b = v->b, .detail = detail };
    r->in_work++;
    v->tried[detail] = true;
    if (!r->jobs) {
        const double t0 = GetTime();
        job_run(j, 0);
        job_done(j);
        r->stream_ms += (float)((GetTime() - t0) * 1000.0);
    } else if (!jobs_submit(r->jobs, JOB_PRIORITY, job_run, job_done, j)) {
        r->in_work--;
        v->tried[detail] = false;
        free(j);
    }
}

static float distance_to(BoundingBox b, Vector3 eye)
{
    const float dx = fmaxf(fmaxf(b.min.x - eye.x, eye.x - b.max.x), 0.0f);
    const float dy = fmaxf(fmaxf(b.min.y - eye.y, eye.y - b.max.y), 0.0f);
    const float dz = fmaxf(fmaxf(b.min.z - eye.z, eye.z - b.max.z), 0.0f);
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* BLOCKS_DETAILS: too far away to be seen at all. */
static int detail_at(float distance)
{
    int d = 0;
    while (d < BLOCKS_DETAILS && distance > REACH[d]) ++d;
    return d;
}

static bool drawable(const View *v)
{
    for (int d = 0; d < BLOCKS_DETAILS; ++d) if (v->mesh[d]) return true;
    return false;
}

void building_render_update(BuildingRenderer *r, Vector3 eye)
{
    r->stream_ms = 0.0f;
    for (int k = 0; k < MAX_SETS; ++k)
        for (u32 i = 0; i < r->set[k].count; ++i) {
            View *v = &r->set[k].view[i];
            const float distance = distance_to(v->box, eye);
            const int want = detail_at(distance);
            for (int d = 0; d < BLOCKS_DETAILS; ++d) {
                const bool spare = distance > REACH[d] * KEEP_FACTOR || (d > want + 1 && want < BLOCKS_DETAILS && v->mesh[want]);
                if (v->mesh[d] && spare) drop_mesh(v, d);
            }
        }
    while (r->in_work < MAX_JOBS) {   /* the nearest that lacks its mesh; first of all something to show */
        View *next = NULL;
        u32 set = 0, index = 0;
        int detail = 0;
        float least = 1.0e9f;
        for (int k = 0; k < MAX_SETS; ++k)
            for (u32 i = 0; i < r->set[k].count; ++i) {
                View *v = &r->set[k].view[i];
                float distance = distance_to(v->box, eye);
                int want = detail_at(distance);
                if (want == BLOCKS_DETAILS || v->tried[want]) continue;
                if (drawable(v)) distance += REACH[BLOCKS_OUTSIDE] / 2.0f;
                if (distance >= least) continue;
                next = v; set = r->set[k].id; index = i; detail = want; least = distance;
            }
        if (!next) return;
        start(r, set, index, next, (BlockDetail)detail);
        if (!r->jobs || !next->tried[detail]) return;
    }
}

void building_render_draw(const BuildingRenderer *r, Vector3 eye, const Culler *culler)
{
    for (int k = 0; k < MAX_SETS; ++k)
        for (u32 i = 0; i < r->set[k].count; ++i) {
            const View *v = &r->set[k].view[i];
            const int want = detail_at(distance_to(v->box, eye));
            if (want == BLOCKS_DETAILS || !culler_sees(culler, v->box)) continue;
            const StaticMesh *m = v->mesh[want];
            for (int d = 0; d < BLOCKS_DETAILS && !m; ++d) m = v->mesh[d];
            if (m) static_mesh_draw(m, culler, 0);
        }
}

int building_render_missing(const BuildingRenderer *r, Vector3 eye)
{
    int n = 0;
    for (int k = 0; k < MAX_SETS; ++k)
        for (u32 i = 0; i < r->set[k].count; ++i) {
            const View *v = &r->set[k].view[i];
            const int want = detail_at(distance_to(v->box, eye));
            n += want < BLOCKS_DETAILS && !v->mesh[want];
        }
    return n;
}

float building_render_stream_ms(const BuildingRenderer *r) { return r->stream_ms; }
