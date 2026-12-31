#include "figure_render.h"
#include "voxel.h"
#include "../platform/jobs.h"

#include <raymath.h>
#include <stdlib.h>

/* From where on a block of the finer cut is about a pixel wide. */
static const float CUT_FROM[FIGURE_CUTS] = { 0.0f, 16.0f, 40.0f };

struct FigureJob {
    FigurePart *part;     /* NULL: nobody wants it any more */
    Model       facets;
    float       swell;
    int         cut;
    StaticPack *pack;
};

#define MAX_JOBS     16   /* cuts in the making at once: the pool has a world to build too */
#define JOB_PRIORITY 3

static struct { Shader fog; Texture2D grit; JobPool *jobs; int in_work; } figures;

void figure_render_setup(Shader fog, Texture2D grit, JobPool *jobs)
{
    figures.fog = fog;
    figures.grit = grit;
    figures.jobs = jobs;
}

bool figure_load(Model *m, const char *path_in_assets)
{
    /* the build copies assets/ next to the executable */
    const char *path = TextFormat("%sassets/%s", GetApplicationDirectory(), path_in_assets);
    if (!FileExists(path)) { TraceLog(LOG_WARNING, "missing model %s", path); return false; }
    *m = LoadModel(path);
    for (int i = 0; i < m->materialCount; ++i) {
        m->materials[i].shader = figures.fog;
        if (figures.grit.id > 0) m->materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = figures.grit;
    }
    return m->meshCount > 0;
}

void figure_render_wait(void)
{
    if (!figures.jobs) return;
    jobs_wait_idle(figures.jobs);
    jobs_collect(figures.jobs, JOBS_CAPACITY);   /* where there are no threads this runs them */
}

/* ---------------------------------------------------------------- cutting */

static void job_run(void *data, int worker)
{
    (void)worker;
    FigureJob *j = data;
    const float block = FIGURE_BLOCK * (float)(1 << j->cut);
    Mesh mesh = voxel_figure_mesh(&j->facets, block, NULL);
    for (int i = 0; i < mesh.vertexCount * 3; ++i) mesh.vertices[i] += mesh.normals[i] * j->swell;
    j->pack = static_mesh_pack(&mesh, (StaticGrid){ .cells = 1, .block = block, .vary = VOXEL_VARY_FIGURE });
}

static void job_done(void *data)
{
    FigureJob *j = data;
    figures.in_work--;
    if (j->part) {
        j->part->job = NULL;
        j->part->cut[j->cut] = static_mesh_upload(j->pack);
    } else static_mesh_discard(j->pack);
    free(j);
}

static void make(FigurePart *p, int cut)
{
    if (p->job || p->tried[cut] || figures.in_work >= MAX_JOBS) return;
    FigureJob *j = calloc(1, sizeof *j);
    if (!j) return;
    *j = (FigureJob){ .part = p, .facets = *p->facets, .swell = p->swell, .cut = cut };
    j->facets.transform = MatrixIdentity();
    p->job = j;
    p->tried[cut] = true;
    figures.in_work++;
    if (!figures.jobs) {
        job_run(j, 0);
        job_done(j);
    } else if (!jobs_submit(figures.jobs, JOB_PRIORITY, job_run, job_done, j)) {   /* full: again next frame */
        p->job = NULL;
        p->tried[cut] = false;
        figures.in_work--;
        free(j);
    }
}

void figure_part_free(FigurePart *p)
{
    if (p->job) p->job->part = NULL;
    for (int i = 0; i < FIGURE_CUTS; ++i) {
        if (p->cut[i]) static_mesh_free(p->cut[i]);
        p->cut[i] = NULL;
        p->tried[i] = false;
    }
    p->job = NULL;
}

static int cut_at(float distance)
{
    int cut = FIGURE_CUTS - 1;
    while (cut > 0 && distance < CUT_FROM[cut]) --cut;
    return cut;
}

bool figure_part_ready(FigurePart *p, float distance)
{
    if (!voxel_look()) return true;
    const int cut = cut_at(distance);
    make(p, cut);
    return p->cut[cut] != NULL || (p->tried[cut] && !p->job);
}

/* ---------------------------------------------------------------- drawing */

void figure_begin(void) { if (voxel_look()) static_mesh_begin(figures.fog, figures.grit); }
void figure_begin_meshes(void) { static_mesh_begin(figures.fog, figures.grit); }
void figure_end(void)   { if (voxel_look()) static_mesh_end(); }

void figure_draw(FigurePart *p, const Culler *culler, Matrix world, Color tint)
{
    if (!p->facets || p->facets->meshCount == 0) return;
    if (!voxel_look()) {
        Model m = *p->facets;
        m.transform = world;
        DrawModel(m, (Vector3){ 0 }, 1.0f, tint);
        return;
    }
    const float distance = Vector3Distance(culler_eye(culler), (Vector3){ world.m12, world.m13, world.m14 });
    const StaticMesh *m = NULL;
    const int want = cut_at(distance);
    figure_part_ready(p, distance);
    for (int k = 0; k < FIGURE_CUTS && !m; ++k) m = p->cut[(want + k) % FIGURE_CUTS];
    if (m) static_mesh_draw_at(m, culler, world, tint);
}
