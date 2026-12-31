/* static_mesh.c - see static_mesh.h. */
#include "static_mesh.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>
#include <string.h>

typedef struct Vertex {
    float pos[3];
    i8    normal[4];   /* the fourth: the share of skylight */
    u8    color[4];
} Vertex;
_Static_assert(sizeof(Vertex) == 20, "packed vertex");

/* Of a body that moves, in a buffer of its own. */
typedef struct Hang { u8 bone[4], pull[4]; } Hang;

#define MAX_CELLS     16
#define FACINGS       11      /* up, down, eight ways round, any way */
#define FACE_UP       0
#define FACE_DOWN     1
#define FACE_ROUND    2
#define FACE_ANY      10
#define BATCH_FACES   16383   /* faces 16-bit indices can reach */
#define SMALL_GAP     256     /* hidden faces cheaper to draw than to skip with another call */

/* Faces first .. first + count that share a cell and a facing. */
typedef struct Part {
    BoundingBox box;
    int first, count;
    u8  cell, facing;
} Part;

typedef struct Geometry {
    int         corners;      /* 4: block faces, drawn with the shared indices; 3: loose triangles */
    int         faces;
    float       tones[2];     /* StaticGrid.block, .vary */
    BoundingBox box;
    int         part_count;
    Part        parts[MAX_CELLS * FACINGS];
} Geometry;

struct StaticPack { Geometry g; Vertex *vertices; Hang *hangs; };   /* hangs: NULL without bones */
struct StaticMesh { Geometry g; unsigned vbo, hang_vbo; int batch_count; unsigned vao[]; };

/* ---------------------------------------------------------------- packing */

/* Every six vertices the two triangles 0 1 2, 0 2 3 of one face? */
static bool made_of_quads(const Mesh *m)
{
    if (m->vertexCount % 6) return false;
    static const int TWIN[2][2] = { { 0, 3 }, { 2, 4 } };
    for (int v = 0; v < m->vertexCount; v += 6)
        for (int k = 0; k < 2; ++k) {
            int a = v + TWIN[k][0], b = v + TWIN[k][1];
            if (memcmp(&m->vertices[a * 3], &m->vertices[b * 3], 3 * sizeof(float)) ||
                memcmp(&m->colors[a * 4], &m->colors[b * 4], 4) ||
                Vector3DistanceSqr(*(Vector3 *)&m->normals[a * 3], *(Vector3 *)&m->normals[b * 3]) > 1e-4f) return false;
        }
    return true;
}

/* The way round (45 degrees each) or up and down. What leans is 'any'. */
static int facing_of(const float *n)
{
    if (n[1] > 0.999f) return FACE_UP;
    if (n[1] < -0.999f) return FACE_DOWN;
    if (fabsf(n[1]) > 0.02f || n[0] * n[0] + n[2] * n[2] < 0.5f) return FACE_ANY;
    return FACE_ROUND + (((int)floorf(atan2f(n[2], n[0]) / (0.25f * PI) + 0.5f)) & 7);
}

static int cell_of(const Mesh *m, int v, int corners, StaticGrid g)
{
    if (g.cells <= 1) return 0;
    float x = 0.0f, z = 0.0f;
    if (m->texcoords2) {
        x = m->texcoords2[v * 2];
        z = m->texcoords2[v * 2 + 1];
    } else {
        for (int k = 0; k < corners; ++k) { x += m->vertices[(v + k) * 3] / (float)corners; z += m->vertices[(v + k) * 3 + 2] / (float)corners; }
    }
    int i = PG_CLAMP((int)floorf((x - g.x0) / g.size), 0, g.cells - 1), j = PG_CLAMP((int)floorf((z - g.z0) / g.size), 0, g.cells - 1);
    return j * g.cells + i;
}

static BoundingBox nothing(void) { return (BoundingBox){ { 1e9f, 1e9f, 1e9f }, { -1e9f, -1e9f, -1e9f } }; }

static void grow(BoundingBox *b, Vector3 p)
{
    b->min = Vector3Min(b->min, p);
    b->max = Vector3Max(b->max, p);
}

static void free_arrays(Mesh *m)
{
    free(m->vertices); free(m->normals); free(m->texcoords); free(m->texcoords2); free(m->colors);
    free(m->boneIndices); free(m->boneWeights);
    *m = (Mesh){ 0 };
}

/* Four shares in 255ths that add up to 255, or a body would come apart. */
static Hang hang_of(const Mesh *m, int v)
{
    Hang h = { 0 };
    int left = 255, most = 0;
    for (int b = 0; b < 4; ++b) {
        h.bone[b] = m->boneIndices[v * 4 + b];
        h.pull[b] = (u8)PG_CLAMP((int)(m->boneWeights[v * 4 + b] * 255.0f + 0.5f), 0, left);
        left -= h.pull[b];
        if (h.pull[b] > h.pull[most]) most = b;
    }
    h.pull[most] = (u8)(h.pull[most] + left);
    return h;
}

StaticPack *static_mesh_pack(Mesh *m, StaticGrid grid)
{
    StaticPack *p = m->vertexCount > 0 ? calloc(1, sizeof *p) : NULL;
    if (!p) { free_arrays(m); return NULL; }
    Geometry *g = &p->g;
    bool quads = made_of_quads(m);
    const int stride = quads ? 6 : 3;
    g->tones[0] = grid.block;
    g->tones[1] = grid.vary;
    g->corners = quads ? 4 : 3;
    g->faces = m->vertexCount / stride;
    u8 *bucket = malloc((size_t)g->faces);
    p->vertices = malloc((size_t)g->faces * (size_t)g->corners * sizeof(Vertex));
    const bool bones = m->boneIndices && m->boneWeights;
    if (bones) p->hangs = malloc((size_t)g->faces * (size_t)g->corners * sizeof(Hang));
    if (!bucket || !p->vertices || (bones && !p->hangs)) { free(bucket); static_mesh_discard(p); free_arrays(m); return NULL; }

    /* count, then place: by facing first, so that the cells of one facing lie together */
    int count[MAX_CELLS * FACINGS] = { 0 }, part_of[MAX_CELLS * FACINGS], next[MAX_CELLS * FACINGS];
    for (int f = 0; f < g->faces; ++f) {
        int v = f * stride;
        bucket[f] = (u8)((bones ? FACE_ANY : facing_of(&m->normals[v * 3])) * MAX_CELLS + cell_of(m, v, stride, grid));
        count[bucket[f]]++;
    }
    g->box = nothing();
    for (int b = 0, first = 0; b < MAX_CELLS * FACINGS; ++b) {
        if (!count[b]) continue;
        part_of[b] = g->part_count;
        g->parts[g->part_count++] = (Part){ nothing(), first, count[b], (u8)(b % MAX_CELLS), (u8)(b / MAX_CELLS) };
        next[b] = first;
        first += count[b];
    }
    static const int CORNER[4] = { 0, 1, 2, 5 };
    for (int f = 0; f < g->faces; ++f) {
        Part *part = &g->parts[part_of[bucket[f]]];
        Vertex *out = &p->vertices[next[bucket[f]]++ * g->corners];
        for (int k = 0; k < g->corners; ++k, ++out) {
            int v = f * stride + CORNER[k];
            memcpy(out->pos, &m->vertices[v * 3], sizeof out->pos);
            for (int a = 0; a < 3; ++a) out->normal[a] = (i8)lroundf(Clamp(m->normals[v * 3 + a], -1.0f, 1.0f) * 127.0f);
            out->normal[3] = grid.lamps && m->texcoords ? (i8)lroundf(Clamp(m->texcoords[v * 2], 0.0f, 1.0f) * 127.0f) : 127;
            memcpy(out->color, &m->colors[v * 4], sizeof out->color);
            if (bones) p->hangs[out - p->vertices] = hang_of(m, v);
            grow(&part->box, (Vector3){ out->pos[0], out->pos[1], out->pos[2] });
        }
    }
    for (int i = 0; i < g->part_count; ++i) { grow(&g->box, g->parts[i].box.min); grow(&g->box, g->parts[i].box.max); }
    free(bucket);
    free_arrays(m);
    return p;
}

void static_mesh_discard(StaticPack *p)
{
    if (!p) return;
    free(p->vertices);
    free(p->hangs);
    free(p);
}

/* ---------------------------------------------------------------- the GPU */

/* 0 1 2, 0 2 3 for every face a batch can hold; all meshes share it and it
 * lives as long as the window. */
static unsigned face_indices(void)
{
    static unsigned id;
    if (id) return id;
    u16 *index = malloc(BATCH_FACES * 6 * sizeof *index);
    if (!index) return 0;
    static const u16 CORNER[6] = { 0, 1, 2, 0, 2, 3 };
    for (int f = 0; f < BATCH_FACES; ++f)
        for (int k = 0; k < 6; ++k) index[f * 6 + k] = (u16)(f * 4 + CORNER[k]);
    id = rlLoadVertexBufferElement(index, BATCH_FACES * 6 * (int)sizeof *index, false);
    free(index);
    return id;
}

StaticMesh *static_mesh_upload(StaticPack *p)
{
    if (!p) return NULL;
    int batches = p->g.corners == 4 ? (p->g.faces + BATCH_FACES - 1) / BATCH_FACES : 1;
    rlDisableVertexArray();   /* binding an index buffer would change it */
    unsigned indices = face_indices();
    StaticMesh *m = calloc(1, sizeof *m + (size_t)batches * sizeof m->vao[0]);
    if (!m || !indices) { free(m); static_mesh_discard(p); return NULL; }
    m->g = p->g;
    m->batch_count = batches;
    m->vbo = rlLoadVertexBuffer(p->vertices, p->g.faces * p->g.corners * (int)sizeof(Vertex), false);
    if (p->hangs) m->hang_vbo = rlLoadVertexBuffer(p->hangs, p->g.faces * p->g.corners * (int)sizeof(Hang), false);
    for (int b = 0; b < batches; ++b) {   /* the same buffer, seen from each batch's first face */
        int at = b * BATCH_FACES * 4 * (int)sizeof(Vertex);
        m->vao[b] = rlLoadVertexArray();
        rlEnableVertexArray(m->vao[b]);
        rlEnableVertexBuffer(m->vbo);
        rlSetVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION, 3, RL_FLOAT, false, sizeof(Vertex), at);
        rlEnableVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION);
        rlSetVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_NORMAL, 4, 0x1400 /* GL_BYTE */, true, sizeof(Vertex), at + (int)offsetof(Vertex, normal));
        rlEnableVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_NORMAL);
        rlSetVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR, 4, RL_UNSIGNED_BYTE, true, sizeof(Vertex), at + (int)offsetof(Vertex, color));
        rlEnableVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR);
        if (m->hang_vbo) {
            at = b * BATCH_FACES * 4 * (int)sizeof(Hang);
            rlEnableVertexBuffer(m->hang_vbo);
            rlSetVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_BONEINDICES, 4, RL_UNSIGNED_BYTE, false, sizeof(Hang), at + (int)offsetof(Hang, bone));
            rlEnableVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_BONEINDICES);
            rlSetVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_BONEWEIGHTS, 4, RL_UNSIGNED_BYTE, true, sizeof(Hang), at + (int)offsetof(Hang, pull));
            rlEnableVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_BONEWEIGHTS);
        }
        if (p->g.corners == 4) rlEnableVertexBufferElement(indices);
    }
    rlDisableVertexArray();
    rlDisableVertexBuffer();
    static_mesh_discard(p);
    return m;
}

void static_mesh_free(StaticMesh *m)
{
    if (!m) return;
    for (int b = 0; b < m->batch_count; ++b) rlUnloadVertexArray(m->vao[b]);
    rlUnloadVertexBuffer(m->vbo);
    if (m->hang_vbo) rlUnloadVertexBuffer(m->hang_vbo);
    free(m);
}

BoundingBox static_mesh_bounds(const StaticMesh *m) { return m->g.box; }

/* ---------------------------------------------------------------- drawing */

static struct { Shader shader; Matrix view_proj; int loc_tones, loc_boned, loc_bones; float tones[2]; } drawing;

static void set_tones(const float tones[2])
{
    if (drawing.loc_tones < 0 || !memcmp(tones, drawing.tones, sizeof drawing.tones)) return;
    memcpy(drawing.tones, tones, sizeof drawing.tones);
    rlSetUniform(drawing.loc_tones, tones, SHADER_UNIFORM_VEC2, 1);
}

static void set_place(Matrix transform, Color tint)
{
    const int *loc = drawing.shader.locs;
    float color[4] = { tint.r / 255.0f, tint.g / 255.0f, tint.b / 255.0f, tint.a / 255.0f };
    if (loc[SHADER_LOC_COLOR_DIFFUSE] >= 0) rlSetUniform(loc[SHADER_LOC_COLOR_DIFFUSE], color, SHADER_UNIFORM_VEC4, 1);
    if (loc[SHADER_LOC_MATRIX_MODEL] >= 0) rlSetUniformMatrix(loc[SHADER_LOC_MATRIX_MODEL], transform);
    rlSetUniformMatrix(loc[SHADER_LOC_MATRIX_MVP], MatrixMultiply(transform, drawing.view_proj));
}

void static_mesh_begin(Shader shader, Texture2D texture)
{
    if (drawing.shader.id != shader.id) {
        drawing.loc_tones = GetShaderLocation(shader, "blockTones");
        drawing.loc_boned = GetShaderLocation(shader, "boned");
        drawing.loc_bones = GetShaderLocation(shader, "boneRows");
    }
    drawing.shader = shader;
    drawing.view_proj = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    rlEnableShader(shader.id);
    int slot = 0;
    float untextured[2] = { -1.0f, -1.0f };
    rlActiveTextureSlot(slot);
    rlEnableTexture(texture.id > 0 ? texture.id : rlGetTextureIdDefault());
    if (shader.locs[SHADER_LOC_MAP_DIFFUSE] >= 0) rlSetUniform(shader.locs[SHADER_LOC_MAP_DIFFUSE], &slot, SHADER_UNIFORM_INT, 1);
    /* the packed vertex has no texture coordinates: the shader reads these */
    rlSetVertexAttributeDefault(RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD, untextured, SHADER_ATTRIB_VEC2, 2);
}

void static_mesh_end(void)
{
    set_tones((float[2]){ 0.0f, 0.0f });   /* what others draw with this shader has none */
    float none[2] = { 0.0f, 0.0f };
    rlSetVertexAttributeDefault(RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD, none, SHADER_ATTRIB_VEC2, 2);
    rlDisableVertexArray();
    rlDisableTexture();
    rlDisableShader();
}

static void draw_faces(const StaticMesh *m, int first, int count)
{
    if (m->g.corners == 3) {
        rlEnableVertexArray(m->vao[0]);
        rlDrawVertexArray(first * 3, count * 3);
        return;
    }
    while (count > 0) {
        int batch = first / BATCH_FACES, at = first - batch * BATCH_FACES, n = PG_MIN(count, BATCH_FACES - at);
        rlEnableVertexArray(m->vao[batch]);
        rlDrawVertexArrayElements(at * 6, n * 6, 0);
        first += n;
        count -= n;
    }
}

/* Do all faces of the part look away, wherever in the box they are? */
static bool looks_away(const Part *p, Vector3 eye)
{
    if (p->facing == FACE_ANY) return false;
    if (p->facing == FACE_UP) return eye.y < p->box.min.y;
    if (p->facing == FACE_DOWN) return eye.y > p->box.max.y;
    /* the normals lie within half a step of the middle, and a little for the packing */
    float middle = (float)(p->facing - FACE_ROUND) * 0.25f * PI;
    for (int side = -1; side <= 1; side += 2) {
        float a = middle + (float)side * (0.125f * PI + 0.02f), nx = cosf(a), nz = sinf(a);
        float x = nx > 0.0f ? p->box.min.x : p->box.max.x, z = nz > 0.0f ? p->box.min.z : p->box.max.z;
        if ((eye.x - x) * nx + (eye.z - z) * nz > 0.0f) return false;
    }
    return true;
}

/* Draws the parts of the cells in 'seen' that face the eye, in as few calls
 * as they lie together in. 'fill': small hidden gaps may be drawn along. */
static void draw_parts(const StaticMesh *m, const Culler *c, Vector3 eye, u32 seen, bool fill)
{
    const int most = fill ? SMALL_GAP : 0;
    int first = 0, count = 0;     /* the run of faces not drawn yet */
    for (int i = 0; i < m->g.part_count; ++i) {
        const Part *p = &m->g.parts[i];
        if (!((seen >> p->cell) & 1u) || (culler_on(c) && looks_away(p, eye))) continue;
        int gap = p->first - (first + count);
        if (count > 0 && gap <= most) { count += gap + p->count; continue; }
        if (count > 0) draw_faces(m, first, count);
        first = p->first;
        count = p->count;
    }
    if (count > 0) draw_faces(m, first, count);
}

void static_mesh_draw(const StaticMesh *m, const Culler *c, u32 skip)
{
    if (!m || !culler_sees(c, m->g.box)) return;
    /* a cell's parts share their fate, so the culler is asked once a cell */
    u32 seen = 0;
    BoundingBox cell[MAX_CELLS];
    for (int i = 0; i < MAX_CELLS; ++i) cell[i] = nothing();
    for (int i = 0; i < m->g.part_count; ++i) {
        const Part *p = &m->g.parts[i];
        grow(&cell[p->cell], p->box.min);
        grow(&cell[p->cell], p->box.max);
        seen |= 1u << p->cell;
    }
    for (int i = 0; i < MAX_CELLS; ++i)
        if (((skip >> i) & 1u) || (((seen >> i) & 1u) && !culler_sees(c, cell[i]))) seen &= ~(1u << i);

    if (!seen) return;
    set_place(MatrixIdentity(), WHITE);
    set_tones(m->g.tones);
    draw_parts(m, c, culler_eye(c), seen, skip == 0);
}

void static_mesh_draw_at(const StaticMesh *m, const Culler *c, Matrix transform, Color tint)
{
    if (!m) return;
    set_place(transform, tint);
    set_tones(m->g.tones);
    draw_parts(m, c, Vector3Transform(culler_eye(c), MatrixInvert(transform)), ~0u, true);
}

void static_mesh_pose(const Matrix *bones)
{
    float rows[STATIC_MESH_BONES * 3][4];
    for (int i = 0; i < STATIC_MESH_BONES; ++i) {
        const Matrix *b = &bones[i];
        const float r[3][4] = { { b->m0, b->m4, b->m8, b->m12 }, { b->m1, b->m5, b->m9, b->m13 }, { b->m2, b->m6, b->m10, b->m14 } };
        memcpy(rows[i * 3], r, sizeof r);
    }
    if (drawing.loc_bones >= 0) rlSetUniform(drawing.loc_bones, rows, SHADER_UNIFORM_VEC4, STATIC_MESH_BONES * 3);
}

void static_mesh_draw_skinned(const StaticMesh *m, Matrix transform, Color tint)
{
    if (!m || drawing.loc_boned < 0) return;
    const float on = 1.0f, off = 0.0f;
    set_place(transform, tint);
    set_tones(m->g.tones);
    rlSetUniform(drawing.loc_boned, &on, SHADER_UNIFORM_FLOAT, 1);
    draw_faces(m, 0, m->g.faces);
    rlSetUniform(drawing.loc_boned, &off, SHADER_UNIFORM_FLOAT, 1);   /* what others draw stands still */
}
