/* far_render.c - see far_render.h. */
#include "far_render.h"
#include "voxel.h"
#include "static_mesh.h"
#include "shader.h"
#include "world_render.h"
#include "vfx.h"
#include "../platform/jobs.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>
#include <string.h>

#define L0_RADIUS   6      /* chunks (Chebyshev) drawn at L0: out to about 200 m */
#define L0_BUILD    7      /* built one ring further, so walking never waits for them */
#define L1_RADIUS   5      /* 128 m cells drawn at L1: out to about 700 m */
#define L1_SHIFT    2      /* chunks per L1 cell side = 1 << L1_SHIFT */
#define L1_METRES   (WORLD_CHUNK_METRES << L1_SHIFT)
#define L1_CHUNKS   (1 << L1_SHIFT)
#define L0_SIDE     (2 * L0_BUILD + 1)
#define L1_SIDE     (2 * L1_RADIUS + 1)
#define L0_SLOTS    (L0_SIDE * L0_SIDE + 40)
#define L1_SLOTS    (L1_SIDE * L1_SIDE + 24)
#define L0_STEP     4      /* terrain grid, metres */
#define L1_STEP     8
#define L0_CLUSTER  0.45f  /* tree simplification: vertices closer than this merge */
#define L1_CLUSTER  1.40f
#define L0_MIN_DRAW M(60)  /* props drawn at least this far near by are worth baking */
#define L1_MIN_DRAW M(150)
#define SKIRT_L0    9.0f   /* skirts hang below tile edges and hide the seams between levels */
#define SKIRT_L1    22.0f
#define MAX_JOBS    32
/* the voxel look: blocks and the grid they are read from, metres */
#define L0_BLOCK      1.0f
#define L0_BLOCK_STEP 2
#define L1_BLOCK      2.0f
#define L1_BLOCK_RISE 1.0f
#define L1_BLOCK_STEP 4
#define L0_BLOCK_PROP 0.65f
#define L1_BLOCK_PROP 1.60f
#define PRIO_L0     6      /* after near terrain and decor rings 0..2 */
#define PRIO_L1     12

#define M(n) FX_INT(n)

/* ------------------------------------------------------------ proxies */

/* A forest model simplified for distance: flat triangles in model space. */
typedef struct Proxy {
    int     tris;
    float  *pos;     /* 9 floats a triangle */
    Color  *color;   /* one colour a triangle */
} Proxy;

typedef struct ClusterCell { i32 key[3]; float sum[3]; int n; int used; } ClusterCell;

static u32 cell_hash(const i32 k[3])
{
    u32 h = (u32)k[0] * 73856093u ^ (u32)k[1] * 19349663u ^ (u32)k[2] * 83492791u;
    return h ^ (h >> 15);
}

/* Index of the cell holding key, inserting it if absent (open addressing). */
static int cell_find(ClusterCell *cells, int cap, const i32 k[3])
{
    u32 i = cell_hash(k) & (u32)(cap - 1);
    for (;;) {
        ClusterCell *c = &cells[i];
        if (!c->used) { c->used = 1; memcpy(c->key, k, sizeof c->key); return (int)i; }
        if (c->key[0] == k[0] && c->key[1] == k[1] && c->key[2] == k[2]) return (int)i;
        i = (i + 1) & (u32)(cap - 1);
    }
}

/* Vertex clustering: snap every corner to the mean of its grid cell, drop
 * triangles that collapse. Crude, but it keeps the silhouette and colours of
 * a low-poly model, which is all a tree 150 m away needs. */
static Proxy make_proxy(const Model *m, float cell)
{
    Proxy p = { 0 };
    int total = 0;
    for (int mi = 0; mi < m->meshCount; ++mi) if (m->meshes[mi].vertices) total += m->meshes[mi].triangleCount;
    if (total == 0) return p;
    int cap = 1;
    while (cap < total * 6) cap <<= 1;
    ClusterCell *cells = calloc((size_t)cap, sizeof *cells);
    int *corner = malloc((size_t)total * 3 * sizeof *corner);
    Color *tri_col = malloc((size_t)total * sizeof *tri_col);
    if (!cells || !corner || !tri_col) { free(cells); free(corner); free(tri_col); return p; }

    int t_all = 0;
    for (int mi = 0; mi < m->meshCount; ++mi) {
        const Mesh *mesh = &m->meshes[mi];
        if (!mesh->vertices) continue;
        for (int t = 0; t < mesh->triangleCount; ++t, ++t_all) {
            int sum[3] = { 0, 0, 0 };
            for (int k = 0; k < 3; ++k) {
                int i = mesh->indices ? mesh->indices[t * 3 + k] : t * 3 + k;
                const float *v = &mesh->vertices[i * 3];
                i32 key[3] = { (i32)floorf(v[0] / cell), (i32)floorf(v[1] / cell), (i32)floorf(v[2] / cell) };
                int c = cell_find(cells, cap, key);
                cells[c].sum[0] += v[0]; cells[c].sum[1] += v[1]; cells[c].sum[2] += v[2];
                cells[c].n++;
                corner[t_all * 3 + k] = c;
                if (mesh->colors) for (int ch = 0; ch < 3; ++ch) sum[ch] += mesh->colors[i * 4 + ch];
                else for (int ch = 0; ch < 3; ++ch) sum[ch] += 255;
            }
            tri_col[t_all] = (Color){ (u8)(sum[0] / 3), (u8)(sum[1] / 3), (u8)(sum[2] / 3), 255 };
        }
    }

    p.pos = malloc((size_t)total * 9 * sizeof(float));
    p.color = malloc((size_t)total * sizeof(Color));
    if (!p.pos || !p.color) { free(p.pos); free(p.color); p = (Proxy){ 0 }; goto done; }
    for (int t = 0; t < total; ++t) {
        int a = corner[t * 3], b = corner[t * 3 + 1], c = corner[t * 3 + 2];
        if (a == b || b == c || a == c) continue;
        float *out = &p.pos[p.tris * 9];
        int ids[3] = { a, b, c };
        for (int k = 0; k < 3; ++k) {
            const ClusterCell *cc = &cells[ids[k]];
            for (int ax = 0; ax < 3; ++ax) out[k * 3 + ax] = cc->sum[ax] / (float)cc->n;
        }
        p.color[p.tris++] = tri_col[t];
    }
done:
    free(cells);
    free(corner);
    free(tri_col);
    return p;
}

/* The same in blocks. */
static Proxy block_proxy(const Model *m, float size)
{
    Mesh b = voxel_merged_mesh(m, size, (VoxelMerge){ .tolerance = 16, .vary = VOXEL_VARY });
    Proxy p = { b.triangleCount, b.vertices, malloc((size_t)(b.triangleCount + 1) * sizeof(Color)) };
    for (int t = 0; p.color && t < b.triangleCount; ++t) p.color[t] = (Color){ b.colors[t * 12], b.colors[t * 12 + 1], b.colors[t * 12 + 2], 255 };
    if (!p.color) p.tris = 0;
    free(b.normals);
    free(b.texcoords);
    free(b.colors);
    return p;
}

/* ------------------------------------------------------------ tile mesh */

/* Grows the arrays of a Raylib mesh: position, normal, colour, uv (always
 * -1: untextured) and the 'anchor' in texcoords2, the ground point a
 * triangle belongs to, which lets a tile leave out the chunks that finer
 * levels draw (static_mesh.h sorts the triangles by it). */
typedef struct TileMesh {
    float *pos, *normal, *uv, *anchor;
    u8    *color;
    int    count, cap;
} TileMesh;

static bool tm_grow(TileMesh *m, int more)
{
    if (m->count + more <= m->cap) return true;
    int cap = m->cap ? m->cap * 2 : 4096;
    while (cap < m->count + more) cap *= 2;
    float *pos = realloc(m->pos, (size_t)cap * 3 * sizeof(float));
    if (pos) m->pos = pos;
    float *normal = realloc(m->normal, (size_t)cap * 3 * sizeof(float));
    if (normal) m->normal = normal;
    float *uv = realloc(m->uv, (size_t)cap * 2 * sizeof(float));
    if (uv) m->uv = uv;
    float *anchor = realloc(m->anchor, (size_t)cap * 2 * sizeof(float));
    if (anchor) m->anchor = anchor;
    u8 *color = realloc(m->color, (size_t)cap * 4);
    if (color) m->color = color;
    if (!pos || !normal || !uv || !anchor || !color) return false;
    m->cap = cap;
    return true;
}

static void tm_tri(TileMesh *m, Vector3 a, Vector3 b, Vector3 c, Color col, float ax, float az)
{
    if (!tm_grow(m, 3)) return;
    Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a)));
    Vector3 v[3] = { a, b, c };
    for (int k = 0; k < 3; ++k, ++m->count) {
        int i = m->count;
        memcpy(&m->pos[i * 3], &v[k], sizeof(Vector3));
        memcpy(&m->normal[i * 3], &n, sizeof(Vector3));
        m->uv[i * 2 + 0] = -1.0f; m->uv[i * 2 + 1] = -1.0f;
        m->anchor[i * 2 + 0] = ax; m->anchor[i * 2 + 1] = az;
        m->color[i * 4 + 0] = col.r; m->color[i * 4 + 1] = col.g; m->color[i * 4 + 2] = col.b; m->color[i * 4 + 3] = 255;
    }
}

static void tm_free(TileMesh *m)
{
    free(m->pos); free(m->normal); free(m->uv); free(m->anchor); free(m->color);
    memset(m, 0, sizeof *m);
}

/* Hands the arrays to a Raylib mesh (which frees them with MemFree = free). */
static Mesh tm_take(TileMesh *m)
{
    Mesh mesh = { 0 };
    if (m->count > 0) {
        mesh.vertexCount = m->count;
        mesh.triangleCount = m->count / 3;
        mesh.vertices = m->pos;
        mesh.normals = m->normal;
        mesh.texcoords = m->uv;
        mesh.texcoords2 = m->anchor;
        mesh.colors = m->color;
        memset(m, 0, sizeof *m);
    } else {
        tm_free(m);
    }
    return mesh;
}

/* ------------------------------------------------------------ the layer */

typedef struct FarTile {
    bool  used;
    u8    level;
    i32   x, z;          /* chunk (L0) or cell (L1) */
    u32   last_frame;
    StaticMesh *mesh;    /* NULL for a tile with nothing in it */
    LandBlock land[L1_CHUNKS * L1_CHUNKS];   /* its ground, chunk by chunk (L0: the first) */
} FarTile;

struct FarRender {
    Shader   shader;
    int      loc_view;
    Texture2D terrain_tex;
    Proxy    proxy[2][2][PROP_COUNT];   /* by look (1: voxels) and level */
    bool     voxels, stale;
    float    prop_dim, ground_dim;  /* the near textures' mean darkening, baked in */
    JobPool *jobs;
    u64      seed;
    u32      gen, frame, land_version;
    bool     l0_complete;           /* all of L0 is there, so L1 leaves its square out */
    i32      cx, cz;                /* the chunk in the middle, this frame */
    FarTile  l0[L0_SLOTS];
    FarTile  l1[L1_SLOTS];
    struct { u8 level; i32 x, z; } building[MAX_JOBS];
    int      building_count;
};

/* The world fog vertex shader. WebGL links only when it hands over all the
 * fragment shader reads. The far land never uses the own* ones. */
static const char *FAR_VS =
    "#version 330\n"
    "in vec3 vertexPosition;\n"
    "in vec2 vertexTexCoord;\n"
    "in vec3 vertexNormal;\n"
    "in vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "uniform mat4 matModel;\n"
    "out vec3 fragPos;\n"
    "out vec3 fragNormal;\n"
    "out vec2 fragTexCoord;\n"
    "out vec4 fragColor;\n"
    "out vec3 ownPos;\n"
    "out vec3 ownNormal;\n"
    "out vec3 ownEye;\n"
    "out float skyShare;\n"
    BLOCK_TONE_VS_GLSL
    "void main() {\n"
    "    blockTonePlace(vertexPosition, vertexNormal);\n"
    "    ownPos = ownNormal = ownEye = vec3(0.0);\n"
    "    skyShare = 1.0;\n"
    "    fragPos = vec3(matModel * vec4(vertexPosition, 1.0));\n"
    "    fragNormal = mat3(matModel) * vertexNormal;\n"
    "    fragTexCoord = vertexTexCoord;\n"
    "    fragColor = vertexColor;\n"
    "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
    "}\n";

/* Mean brightness of a texture (the near world multiplies by it). */
static float texture_mean(Texture2D t)
{
    if (t.id == 0) return 1.0f;
    Image img = LoadImageFromTexture(t);
    Color *px = LoadImageColors(img);
    double sum = 0.0;
    int n = img.width * img.height;
    for (int i = 0; i < n; ++i) sum += (px[i].r + px[i].g + px[i].b) / (3.0 * 255.0);
    UnloadImageColors(px);
    UnloadImage(img);
    return n > 0 ? (float)(sum / n) : 1.0f;
}

FarRender *far_render_create(const Model *props, const bool *loaded, const char *fog_fs,
                             Texture2D terrain_tex, JobPool *jobs)
{
    FarRender *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->jobs = jobs;
    f->terrain_tex = terrain_tex;
    f->shader = shader_load_as("FAR_LAND", FAR_VS, fog_fs);
    f->shader.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocation(f->shader, "matModel");
    f->loc_view = GetShaderLocation(f->shader, "viewPos");
    float start = WORLD_RENDER_FOG_START, end = WORLD_RENDER_FOG_END, zero = 0.0f;
    float flash[4] = { 0 }, lamp[3] = { 0 };
    SetShaderValue(f->shader, GetShaderLocation(f->shader, "fogStart"), &start, SHADER_UNIFORM_FLOAT);
    SetShaderValue(f->shader, GetShaderLocation(f->shader, "fogEnd"), &end, SHADER_UNIFORM_FLOAT);
    SetShaderValue(f->shader, GetShaderLocation(f->shader, "detailStrength"), &zero, SHADER_UNIFORM_FLOAT);
    SetShaderValue(f->shader, GetShaderLocation(f->shader, "lanternStrength"), &zero, SHADER_UNIFORM_FLOAT);
    SetShaderValue(f->shader, GetShaderLocation(f->shader, "lanternPos"), lamp, SHADER_UNIFORM_VEC3);
    SetShaderValue(f->shader, GetShaderLocation(f->shader, "hitFlash"), flash, SHADER_UNIFORM_VEC4);

    /* the near world multiplies props by the grit texture and the ground by
     * the terrain texture (world_render_set_detail); far away that averages out */
    f->ground_dim = 1.0f + (texture_mean(terrain_tex) * 1.18f - 1.0f) * 0.80f;
    f->prop_dim = f->ground_dim;

    for (int k = 0; k < PROP_COUNT; ++k) {
        if (!loaded[k]) continue;
        const PropDef *d = prop_def((PropKind)k);
        if (d->draw_distance >= L0_MIN_DRAW) {
            f->proxy[0][0][k] = make_proxy(&props[k], L0_CLUSTER);
            f->proxy[1][0][k] = block_proxy(&props[k], L0_BLOCK_PROP);
        }
        if (d->draw_distance >= L1_MIN_DRAW) {
            f->proxy[0][1][k] = make_proxy(&props[k], L1_CLUSTER);
            f->proxy[1][1][k] = block_proxy(&props[k], L1_BLOCK_PROP);
        }
    }
    return f;
}

Shader far_render_shader(const FarRender *f) { return f->shader; }

static void free_tile(FarTile *t)
{
    if (t->used) static_mesh_free(t->mesh);
    memset(t, 0, sizeof *t);
}

void far_render_destroy(FarRender *f)
{
    if (!f) return;
    for (int i = 0; i < L0_SLOTS; ++i) free_tile(&f->l0[i]);
    for (int i = 0; i < L1_SLOTS; ++i) free_tile(&f->l1[i]);
    for (int n = 0; n < 4; ++n)
        for (int k = 0; k < PROP_COUNT; ++k) { free(f->proxy[n >> 1][n & 1][k].pos); free(f->proxy[n >> 1][n & 1][k].color); }
    UnloadShader(f->shader);
    free(f);
}

/* ------------------------------------------------------------ baking */

typedef struct BlockSink { TileMesh *m; float x0, z0, size; } BlockSink;

typedef struct FarJob {
    FarRender *far;
    u32        gen;
    u64        seed;
    u8         level;
    bool       voxels;
    i32        x, z;
    StaticPack *pack;
    LandBlock  land[L1_CHUNKS * L1_CHUNKS];
} FarJob;

/* The ground of each chunk of a tile, out of the grid it was baked from. */
static void read_land(LandBlock *land, const float *h, int side, int border, float size, int step, float sink)
{
    const int chunks = (int)size / WORLD_CHUNK_METRES, points = WORLD_CHUNK_METRES / step;
    for (int j = 0; j < chunks; ++j)
        for (int i = 0; i < chunks; ++i)
            land_block_read(&land[j * chunks + i], h, side, border + i * points, border + j * points, step, sink);
}

static Color dim(Color c, float k)
{
    return (Color){ (u8)fminf(c.r * k, 255.0f), (u8)fminf(c.g * k, 255.0f), (u8)fminf(c.b * k, 255.0f), 255 };
}

/* Terrain of one tile: a grid at 'step', the river surface where the ground
 * dips below it, and skirts down from every edge. */
static void bake_ground(TileMesh *m, LandBlock *land, const FarRender *f, u64 seed, float x0, float z0, float size, int step, float skirt)
{
    const int q = (int)(size / (float)step), side = q + 1;
    float *h = malloc((size_t)side * side * sizeof *h);
    if (!h) return;
    for (int j = 0; j < side; ++j)
        for (int i = 0; i < side; ++i)
            h[j * side + i] = world_render_height(seed, x0 + (float)(i * step), z0 + (float)(j * step));
    read_land(land, h, side, 0, size, step, 0.0f);
    const float water = fx_to_float(WORLD_WATER_LEVEL);
    const Color WATER = { 30, 38, 44, 255 };
    #define P(i, j) ((Vector3){ x0 + (float)((i) * step), h[(j) * side + (i)], z0 + (float)((j) * step) })
    for (int j = 0; j < q; ++j)
        for (int i = 0; i < q; ++i) {
            Vector3 a = P(i, j), b = P(i + 1, j), c = P(i + 1, j + 1), d = P(i, j + 1);
            Vector3 tri[2][3] = { { a, d, c }, { a, c, b } };
            for (int t = 0; t < 2; ++t) {
                Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(tri[t][1], tri[t][0]), Vector3Subtract(tri[t][2], tri[t][0])));
                Vector3 mid = Vector3Scale(Vector3Add(Vector3Add(tri[t][0], tri[t][1]), tri[t][2]), 1.0f / 3.0f);
                Color col = dim(world_render_ground_color(seed, mid.x, mid.z, n), f->ground_dim);
                tm_tri(m, tri[t][0], tri[t][1], tri[t][2], col, mid.x, mid.z);
            }
            float low = fminf(fminf(a.y, b.y), fminf(c.y, d.y));
            if (low < water) {
                float cxm = x0 + ((float)i + 0.5f) * (float)step, czm = z0 + ((float)j + 0.5f) * (float)step;
                Vector3 wa = { a.x, water, a.z }, wb = { b.x, water, b.z }, wc = { c.x, water, c.z }, wd = { d.x, water, d.z };
                tm_tri(m, wa, wd, wc, WATER, cxm, czm);
                tm_tri(m, wa, wc, wb, WATER, cxm, czm);
            }
        }
    /* skirts: anchored just inside the edge, so they belong to this tile */
    for (int e = 0; e < 4; ++e)
        for (int s = 0; s < q; ++s) {
            int i0, j0, i1, j1;
            switch (e) {
            case 0:  i0 = s;     j0 = 0; i1 = s + 1; j1 = 0; break;
            case 1:  i0 = q;     j0 = s; i1 = q;     j1 = s + 1; break;
            case 2:  i0 = s + 1; j0 = q; i1 = s;     j1 = q; break;
            default: i0 = 0;     j0 = s + 1; i1 = 0; j1 = s; break;
            }
            Vector3 a = P(i0, j0), b = P(i1, j1);
            Vector3 a2 = { a.x, a.y - skirt, a.z }, b2 = { b.x, b.y - skirt, b.z };
            float mx = (a.x + b.x) * 0.5f, mz = (a.z + b.z) * 0.5f;
            float ax = Clamp(mx, x0 + 0.5f, x0 + size - 0.5f), az = Clamp(mz, z0 + 0.5f, z0 + size - 0.5f);
            Color col = dim(world_render_ground_color(seed, ax, az, (Vector3){ 0, 1, 0 }), f->ground_dim * 0.8f);
            tm_tri(m, a, b, b2, col, ax, az);
            tm_tri(m, a, b2, a2, col, ax, az);
        }
    #undef P
    free(h);
}

/* The props of one chunk, as proxies, each anchored at its foot. */
static void bake_props(TileMesh *m, const FarRender *f, u64 seed, i32 cx, i32 cz, bool voxels, int level)
{
    WorldProp props[WORLD_MAX_PROPS_PER_CHUNK];
    u32 n = world_chunk_props(seed, cx, cz, props, WORLD_MAX_PROPS_PER_CHUNK);
    for (u32 i = 0; i < n; ++i) {
        const WorldProp *p = &props[i];
        const Proxy *px = &f->proxy[voxels][level][p->kind];
        if (px->tris == 0) continue;
        float x = fx_to_float(p->x), z = fx_to_float(p->z);
        float y = world_render_height(seed, x, z);
        float s = fx_to_float(p->scale), a = angle_to_radians(p->yaw);
        float ca = cosf(a), sa = sinf(a);
        CorruptionSample cs = world_corruption(seed, p->x, p->z);
        Color tint = WHITE;
        if (cs.kind != CORRUPTION_NONE) {
            Color sick = ColorLerp(WHITE, corruption_color((Corruption)cs.kind, true), 0.35f);
            tint = ColorLerp(WHITE, ColorTint(sick, (Color){ 170, 170, 170, 255 }), fx_to_float(cs.strength));
        }
        for (int t = 0; t < px->tris; ++t) {
            Vector3 v[3];
            for (int k = 0; k < 3; ++k) {
                const float *l = &px->pos[t * 9 + k * 3];
                float lx = l[0] * s, ly = l[1] * s, lz = l[2] * s;
                /* DrawModelEx's turn about +Y */
                v[k] = (Vector3){ x + lx * ca + lz * sa, y + ly, z - lx * sa + lz * ca };
            }
            tm_tri(m, v[0], v[1], v[2], dim(ColorTint(px->color[t], tint), f->prop_dim), x, z);
        }
    }
}

/* The same tile as blocks (voxel.h). */
static void block_quad(void *to, const Vector3 p[4], Vector3 n, const Color c[4])
{
    (void)n;   /* the normal follows from the winding */
    BlockSink *s = to;
    float ax = Clamp((p[0].x + p[2].x) * 0.5f, s->x0 + 0.5f, s->x0 + s->size - 0.5f);
    float az = Clamp((p[0].z + p[2].z) * 0.5f, s->z0 + 0.5f, s->z0 + s->size - 0.5f);
    Color mean = ColorLerp(c[0], c[2], 0.5f);
    tm_tri(s->m, p[0], p[1], p[2], mean, ax, az);
    tm_tri(s->m, p[0], p[2], p[3], mean, ax, az);
}

static void bake_blocks(TileMesh *m, LandBlock *land, const FarRender *f, u64 seed, float x0, float z0, float size, int step, float cell, float rise, float skirt)
{
    const int side = (int)(size / (float)step) + 3;
    float *h = malloc((size_t)side * side * sizeof *h);
    Color *c = malloc((size_t)side * side * sizeof *c);
    if (h && c) {
        for (int j = 0; j < side; ++j)
            for (int i = 0; i < side; ++i) h[j * side + i] = world_render_height(seed, x0 + (float)((i - 1) * step), z0 + (float)((j - 1) * step));
        for (int j = 0; j < side; ++j)
            for (int i = 0; i < side; ++i) {
                int w = i ? i - 1 : i, e = i < side - 1 ? i + 1 : i, n = j ? j - 1 : j, s = j < side - 1 ? j + 1 : j;
                Vector3 up = Vector3Normalize((Vector3){ (h[j * side + w] - h[j * side + e]) / (float)((e - w) * step), 1.0f,
                                                         (h[n * side + i] - h[s * side + i]) / (float)((s - n) * step) });
                c[j * side + i] = dim(world_render_ground_color(seed, x0 + (float)((i - 1) * step), z0 + (float)((j - 1) * step), up), f->ground_dim);
            }
        read_land(land, h, side, 1, size, step, 0.5f * rise);
        BlockSink sink = { m, x0, z0, size };
        voxel_ground(&(VoxelGround){ .x0 = x0, .z0 = z0, .cell = cell, .rise = rise, .quads = (int)(size / cell),
                                     .step = (float)step, .side = side, .height = h, .color = c, .skirt = skirt }, block_quad, &sink);
        const float water = fx_to_float(WORLD_WATER_LEVEL);
        const Color WATER = { 30, 38, 44, 255 };
        for (int j = 1; j < side - 2; ++j)
            for (int i = 1; i < side - 2; ++i) {
                float low = fminf(fminf(h[j * side + i], h[j * side + i + 1]), fminf(h[(j + 1) * side + i], h[(j + 1) * side + i + 1]));
                if (low >= water) continue;
                float xa = x0 + (float)((i - 1) * step), za = z0 + (float)((j - 1) * step), xb = xa + (float)step, zb = za + (float)step;
                Vector3 p[4] = { { xa, water, za }, { xa, water, zb }, { xb, water, zb }, { xb, water, za } };
                Color cs[4] = { WATER, WATER, WATER, WATER };
                block_quad(&sink, p, (Vector3){ 0, 1, 0 }, cs);
            }
    }
    free(h);
    free(c);
}

static void far_job_run(void *data, int worker)
{
    (void)worker;
    FarJob *j = (FarJob *)data;
    TileMesh m = { 0 };
    StaticGrid grid;
    if (j->level == 0) {
        float x0 = (float)(j->x * WORLD_CHUNK_METRES), z0 = (float)(j->z * WORLD_CHUNK_METRES);
        if (j->voxels) bake_blocks(&m, j->land, j->far, j->seed, x0, z0, (float)WORLD_CHUNK_METRES, L0_BLOCK_STEP, L0_BLOCK, L0_BLOCK, SKIRT_L0);
        else bake_ground(&m, j->land, j->far, j->seed, x0, z0, (float)WORLD_CHUNK_METRES, L0_STEP, SKIRT_L0);
        bake_props(&m, j->far, j->seed, j->x, j->z, j->voxels, 0);
        grid = (StaticGrid){ .x0 = x0, .z0 = z0, .size = (float)WORLD_CHUNK_METRES, .cells = 1 };
    } else {
        float x0 = (float)(j->x * L1_METRES), z0 = (float)(j->z * L1_METRES);
        if (j->voxels) bake_blocks(&m, j->land, j->far, j->seed, x0, z0, (float)L1_METRES, L1_BLOCK_STEP, L1_BLOCK, L1_BLOCK_RISE, SKIRT_L1);
        else bake_ground(&m, j->land, j->far, j->seed, x0, z0, (float)L1_METRES, L1_STEP, SKIRT_L1);
        for (int dz = 0; dz < (1 << L1_SHIFT); ++dz)
            for (int dx = 0; dx < (1 << L1_SHIFT); ++dx)
                bake_props(&m, j->far, j->seed, (j->x << L1_SHIFT) + dx, (j->z << L1_SHIFT) + dz, j->voxels, 1);
        grid = (StaticGrid){ .x0 = x0, .z0 = z0, .size = (float)WORLD_CHUNK_METRES, .cells = L1_CHUNKS };
    }
    Mesh mesh = tm_take(&m);
    j->pack = static_mesh_pack(&mesh, grid);
}

static FarTile *find_tile(FarRender *f, int level, i32 x, i32 z)
{
    FarTile *tiles = level ? f->l1 : f->l0;
    int n = level ? L1_SLOTS : L0_SLOTS;
    for (int i = 0; i < n; ++i)
        if (tiles[i].used && tiles[i].x == x && tiles[i].z == z) return &tiles[i];
    return NULL;
}

/* Main thread, from jobs_collect: upload into the least recently used slot. */
static void far_job_done(void *data)
{
    FarJob *j = (FarJob *)data;
    FarRender *f = j->far;
    for (int i = 0; i < f->building_count; ++i)
        if (f->building[i].level == j->level && f->building[i].x == j->x && f->building[i].z == j->z) {
            f->building[i] = f->building[--f->building_count];
            break;
        }
    if (j->gen != f->gen || find_tile(f, j->level, j->x, j->z)) {
        static_mesh_discard(j->pack);
        free(j);
        return;
    }
    FarTile *tiles = j->level ? f->l1 : f->l0;
    int n = j->level ? L1_SLOTS : L0_SLOTS;
    FarTile *t = &tiles[0];
    for (int i = 0; i < n; ++i) {
        if (!tiles[i].used) { t = &tiles[i]; break; }
        if (tiles[i].last_frame < t->last_frame) t = &tiles[i];
    }
    free_tile(t);
    *t = (FarTile){ .used = true, .level = j->level, .x = j->x, .z = j->z, .last_frame = f->frame };
    t->mesh = static_mesh_upload(j->pack);
    memcpy(t->land, j->land, sizeof t->land);
    f->land_version++;
    free(j);
}

static void request(FarRender *f, u64 seed, int level, i32 x, i32 z, int priority)
{
    if (!f->jobs || f->building_count >= MAX_JOBS) return;
    for (int i = 0; i < f->building_count; ++i)
        if (f->building[i].level == level && f->building[i].x == x && f->building[i].z == z) return;
    FarJob *j = calloc(1, sizeof *j);
    if (!j) return;
    *j = (FarJob){ .far = f, .gen = f->gen, .seed = seed, .level = (u8)level, .voxels = f->voxels, .x = x, .z = z };
    if (!jobs_submit(f->jobs, priority, far_job_run, far_job_done, j)) { free(j); return; }
    f->building[f->building_count].level = (u8)level;
    f->building[f->building_count].x = x;
    f->building[f->building_count].z = z;
    f->building_count++;
}

/* ------------------------------------------------------------ drawing */

static i32 floor_div(i32 a, i32 shift) { return a >> shift; }   /* arithmetic shift floors */

/* True if the square lies wholly behind the camera, or out of reach. */
static bool square_hidden(float x0, float z0, float size, Camera3D cam, float reach)
{
    Vector3 look = Vector3Subtract(cam.target, cam.position);
    float dx = fmaxf(fmaxf(x0 - cam.position.x, cam.position.x - (x0 + size)), 0.0f);
    float dz = fmaxf(fmaxf(z0 - cam.position.z, cam.position.z - (z0 + size)), 0.0f);
    if (dx * dx + dz * dz > reach * reach) return true;
    if (dx * dx + dz * dz < 1.0f) return false;   /* the camera stands in it */
    for (int k = 0; k < 4; ++k) {
        float x = x0 + ((k & 1) ? size : 0.0f), z = z0 + ((k >> 1) ? size : 0.0f);
        if ((x - cam.position.x) * look.x + (z - cam.position.z) * look.z > 0.0f) return false;
    }
    return true;
}

static bool near_drawn(const FarNearMask *near, i32 cx, i32 cz)
{
    i32 dx = cx - near->cx, dz = cz - near->cz;
    if (abs(dx) > FAR_NEAR_CHUNKS || abs(dz) > FAR_NEAR_CHUNKS) return false;
    return near->drawn[dz + FAR_NEAR_CHUNKS][dx + FAR_NEAR_CHUNKS];
}

void far_render_set_voxels(FarRender *f, bool on)
{
    if (f->voxels == on) return;
    f->voxels = on;
    f->stale = true;
}

/* Bit (z * L1_CHUNKS + x): the chunk of this cell lies in the square that
 * finer levels draw. */
static u32 chunks_inside(i32 x, i32 z, i32 ccx, i32 ccz, i32 r)
{
    u32 inside = 0;
    for (i32 j = 0; j < L1_CHUNKS; ++j)
        for (i32 i = 0; i < L1_CHUNKS; ++i)
            if (abs((x << L1_SHIFT) + i - ccx) <= r && abs((z << L1_SHIFT) + j - ccz) <= r) inside |= 1u << (j * L1_CHUNKS + i);
    return inside;
}

/* How far that square reaches, in chunks; -1: nowhere, L1 draws it all. */
static i32 finer_radius(FarRender *f, const FarNearMask *near)
{
    if (f->l0_complete) return L0_RADIUS;
    /* a new run, a portal: show the coarse world until the finer one fills */
    for (i32 dz = -FAR_NEAR_CHUNKS; dz <= FAR_NEAR_CHUNKS; ++dz)
        for (i32 dx = -FAR_NEAR_CHUNKS; dx <= FAR_NEAR_CHUNKS; ++dx)
            if (!near_drawn(near, near->cx + dx, near->cz + dz) && !find_tile(f, 0, near->cx + dx, near->cz + dz)) return -1;
    return FAR_NEAR_CHUNKS;
}

#define ALL_CHUNKS ((1u << (L1_CHUNKS * L1_CHUNKS)) - 1u)

void far_render_update(FarRender *f, u64 seed, const FarNearMask *near)
{
    if (f->seed != seed || f->stale) {
        f->stale = false;
        for (int i = 0; i < L0_SLOTS; ++i) free_tile(&f->l0[i]);
        for (int i = 0; i < L1_SLOTS; ++i) free_tile(&f->l1[i]);
        f->seed = seed;
        f->gen++;
        f->land_version++;
        f->building_count = 0;
    }
    f->frame++;
    f->cx = near->cx;
    f->cz = near->cz;

    /* L0: is the whole square ready? Then L1 leaves it out; if not (a new run,
     * a portal) L1 covers everything but the near chunks until it is. */
    bool complete = true;
    for (i32 dz = -L0_BUILD; dz <= L0_BUILD; ++dz)
        for (i32 dx = -L0_BUILD; dx <= L0_BUILD; ++dx) {
            i32 cx = near->cx + dx, cz = near->cz + dz;
            int ring = abs(dx) > abs(dz) ? abs(dx) : abs(dz);
            FarTile *t = find_tile(f, 0, cx, cz);
            if (t) { t->last_frame = f->frame; continue; }   /* kept, drawn or not */
            if (ring <= L0_RADIUS && !near_drawn(near, cx, cz)) complete = false;
            request(f, seed, 0, cx, cz, PRIO_L0 + (ring > L0_RADIUS));
        }
    if (complete != f->l0_complete) f->land_version++;
    f->l0_complete = complete;

    i32 gx = floor_div(near->cx, L1_SHIFT), gz = floor_div(near->cz, L1_SHIFT), r = finer_radius(f, near);
    for (i32 dz = -L1_RADIUS; dz <= L1_RADIUS; ++dz)
        for (i32 dx = -L1_RADIUS; dx <= L1_RADIUS; ++dx) {
            if (chunks_inside(gx + dx, gz + dz, near->cx, near->cz, r) == ALL_CHUNKS) continue;
            FarTile *t = find_tile(f, 1, gx + dx, gz + dz);
            if (t) { t->last_frame = f->frame; continue; }
            int ring = abs(dx) > abs(dz) ? abs(dx) : abs(dz);
            request(f, seed, 1, gx + dx, gz + dz, PRIO_L1 + ring);
        }
}

u32 far_render_land_version(const FarRender *f) { return f->land_version; }

void far_render_land(const FarRender *f, Culler *c)
{
    for (int i = 0; i < L1_SLOTS; ++i) {
        const FarTile *t = &f->l1[i];
        if (!t->used || t->last_frame != f->frame) continue;
        for (int k = 0; k < L1_CHUNKS * L1_CHUNKS; ++k)
            culler_land_put(c, (t->x << L1_SHIFT) + k % L1_CHUNKS, (t->z << L1_SHIFT) + k / L1_CHUNKS, &t->land[k]);
    }
    for (int i = 0; i < L0_SLOTS; ++i) {
        const FarTile *t = &f->l0[i];
        if (!t->used || t->last_frame != f->frame) continue;
        /* until L0 is complete only its innermost tiles are drawn */
        if (!f->l0_complete && (abs(t->x - f->cx) > FAR_NEAR_CHUNKS || abs(t->z - f->cz) > FAR_NEAR_CHUNKS)) continue;
        culler_land_put(c, t->x, t->z, &t->land[0]);
    }
}

void far_render_draw(FarRender *f, Camera3D cam, const FarNearMask *near, const Culler *c, float reach)
{
    float view[3] = { cam.position.x, cam.position.y, cam.position.z };
    SetShaderValue(f->shader, f->loc_view, view, SHADER_UNIFORM_VEC3);
    const i32 C = WORLD_CHUNK_METRES, ccx = near->cx, ccz = near->cz;

    static_mesh_begin(f->shader, (Texture2D){ 0 });
    const i32 l0 = f->l0_complete ? L0_RADIUS : FAR_NEAR_CHUNKS;
    for (i32 ring = 0; ring <= l0; ++ring)      /* nearest first: what it covers is never shaded */
        for (i32 dz = -ring; dz <= ring; ++dz)
            for (i32 dx = -ring; dx <= ring; dx += abs(dz) == ring ? 1 : 2 * ring) {
                i32 cx = ccx + dx, cz = ccz + dz;
                if (near_drawn(near, cx, cz)) continue;
                FarTile *t = find_tile(f, 0, cx, cz);
                if (t && !square_hidden((float)(cx * C), (float)(cz * C), (float)C, cam, reach)) static_mesh_draw(t->mesh, c, 0);
            }

    i32 gx = floor_div(ccx, L1_SHIFT), gz = floor_div(ccz, L1_SHIFT), r = finer_radius(f, near);
    for (i32 ring = 0; ring <= L1_RADIUS; ++ring)
        for (i32 dz = -ring; dz <= ring; ++dz)
            for (i32 dx = -ring; dx <= ring; dx += abs(dz) == ring ? 1 : 2 * ring) {
                i32 x = gx + dx, z = gz + dz;
                u32 finer = chunks_inside(x, z, ccx, ccz, r);
                FarTile *t = finer == ALL_CHUNKS ? NULL : find_tile(f, 1, x, z);
                if (t && !square_hidden((float)(x * L1_METRES), (float)(z * L1_METRES), (float)L1_METRES, cam, reach)) static_mesh_draw(t->mesh, c, finer);
            }
    static_mesh_end();
}

int far_render_missing(const FarRender *f, u64 seed, Camera3D cam)
{
    if (f->seed != seed || f->stale) return 1;
    FarRender *mf = (FarRender *)f;
    i32 ccx = (i32)floorf(cam.target.x / (float)WORLD_CHUNK_METRES), ccz = (i32)floorf(cam.target.z / (float)WORLD_CHUNK_METRES);
    int missing = 0;
    for (i32 dz = -L0_RADIUS; dz <= L0_RADIUS; ++dz)
        for (i32 dx = -L0_RADIUS; dx <= L0_RADIUS; ++dx)
            if ((abs(dx) > FAR_NEAR_CHUNKS || abs(dz) > FAR_NEAR_CHUNKS) && !find_tile(mf, 0, ccx + dx, ccz + dz)) ++missing;
    const i32 C = WORLD_CHUNK_METRES;
    float hole[4] = { (float)((ccx - L0_RADIUS) * C), (float)((ccz - L0_RADIUS) * C),
                      (float)((ccx + L0_RADIUS + 1) * C), (float)((ccz + L0_RADIUS + 1) * C) };
    i32 gx = floor_div(ccx, L1_SHIFT), gz = floor_div(ccz, L1_SHIFT);
    for (i32 dz = -L1_RADIUS; dz <= L1_RADIUS; ++dz)
        for (i32 dx = -L1_RADIUS; dx <= L1_RADIUS; ++dx) {
            float x0 = (float)((gx + dx) * L1_METRES), z0 = (float)((gz + dz) * L1_METRES);
            if (x0 >= hole[0] && z0 >= hole[1] && x0 + L1_METRES <= hole[2] && z0 + L1_METRES <= hole[3]) continue;
            if (!find_tile(mf, 1, gx + dx, gz + dz)) ++missing;
        }
    return missing;
}
