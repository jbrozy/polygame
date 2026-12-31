#include "mesh_build.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>
#include <string.h>

Color mb_sunlit(Color c, Vector3 n)
{
    Vector3 sun = Vector3Normalize((Vector3){ 0.4f, 0.85f, 0.3f });
    float shade = 0.6f + 0.4f * fmaxf(Vector3DotProduct(n, sun), 0.0f);
    return (Color){ (unsigned char)(c.r * shade), (unsigned char)(c.g * shade), (unsigned char)(c.b * shade), c.a };
}

static void grow(MeshBuild *b, int more)
{
    if (b->count + more <= b->cap) return;
    int cap = b->cap ? b->cap * 2 : 1024;
    while (cap < b->count + more) cap *= 2;
    b->pos    = realloc(b->pos, (size_t)cap * 3 * sizeof(float));
    b->normal = realloc(b->normal, (size_t)cap * 3 * sizeof(float));
    b->color  = realloc(b->color, (size_t)cap * 4);
    if (b->uv) b->uv = realloc(b->uv, (size_t)cap * 2 * sizeof(float));
    b->cap = cap;
}

static void no_uv(MeshBuild *b, int from, int to)
{
    if (!b->uv) return;
    for (int i = from; i < to; ++i) b->uv[i * 2] = b->uv[i * 2 + 1] = -1.0f;
}

void mb_tri_uv(MeshBuild *b, const Vector3 p[3], Vector3 n, const Vector2 uv[3], const Color c[3])
{
    if (!b->uv) {
        b->uv = malloc((size_t)(b->cap > 0 ? b->cap : 1) * 2 * sizeof(float));
        no_uv(b, 0, b->count);
    }
    grow(b, 3);
    for (int k = 0; k < 3; ++k, ++b->count) {
        memcpy(&b->pos[b->count * 3], &p[k], sizeof(Vector3));
        memcpy(&b->normal[b->count * 3], &n, sizeof(Vector3));
        b->uv[b->count * 2 + 0] = uv[k].x;
        b->uv[b->count * 2 + 1] = uv[k].y;
        b->color[b->count * 4 + 0] = c[k].r;
        b->color[b->count * 4 + 1] = c[k].g;
        b->color[b->count * 4 + 2] = c[k].b;
        b->color[b->count * 4 + 3] = 255;
    }
}

void mb_tri(MeshBuild *b, Vector3 a, Vector3 c1, Vector3 c2, Color c)
{
    grow(b, 3);
    Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(c1, a), Vector3Subtract(c2, a)));
    Vector3 v[3] = { a, c1, c2 };
    for (int k = 0; k < 3; ++k, ++b->count) {
        memcpy(&b->pos[b->count * 3], &v[k], sizeof(Vector3));
        memcpy(&b->normal[b->count * 3], &n, sizeof(Vector3));
        b->color[b->count * 4 + 0] = c.r;
        b->color[b->count * 4 + 1] = c.g;
        b->color[b->count * 4 + 2] = c.b;
        b->color[b->count * 4 + 3] = 255;
    }
    no_uv(b, b->count - 3, b->count);
}

void mb_quad(MeshBuild *b, Vector3 a, Vector3 c1, Vector3 c2, Vector3 c3, Color c)
{
    mb_tri(b, a, c1, c2, c);
    mb_tri(b, a, c2, c3, c);
}

/* A stone's face: lit by the sun, a touch lighter or darker each. */
static Color face(Color c, Vector3 n, int k)
{
    static const float VARY[6] = { 1.0f, 0.93f, 1.05f, 0.96f, 1.08f, 0.9f };
    Color s = mb_sunlit(c, n);
    float v = VARY[k % 6];
    return (Color){ (unsigned char)fminf(s.r * v, 255.0f), (unsigned char)fminf(s.g * v, 255.0f), (unsigned char)fminf(s.b * v, 255.0f), 255 };
}

void mb_box(MeshBuild *b, Vector3 bottom, float yaw, float half_length, float half_width, float height, Color c)
{
    Vector3 f = { sinf(yaw) * half_length, 0, cosf(yaw) * half_length };
    Vector3 r = { -cosf(yaw) * half_width, 0, sinf(yaw) * half_width };
    Vector3 up = { 0, height, 0 };
    /* corners, bottom then top: back-left, back-right, front-right, front-left */
    Vector3 p[8];
    p[0] = Vector3Subtract(Vector3Subtract(bottom, f), r);
    p[1] = Vector3Add(Vector3Subtract(bottom, f), r);
    p[2] = Vector3Add(Vector3Add(bottom, f), r);
    p[3] = Vector3Subtract(Vector3Add(bottom, f), r);
    for (int i = 0; i < 4; ++i) p[i + 4] = Vector3Add(p[i], up);
    int seed = (int)(fabsf(bottom.x) * 7.0f + fabsf(bottom.z) * 13.0f);
    static const int SIDES[4][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 } };
    for (int s = 0; s < 4; ++s) {
        Vector3 a = p[SIDES[s][0]], d = p[SIDES[s][1]];
        Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(d, a), up));
        Vector3 out = Vector3Subtract(Vector3Scale(Vector3Add(a, d), 0.5f), bottom);
        /* wind so the face looks outward, whatever the handedness of f and r */
        if (Vector3DotProduct(n, out) > 0.0f) mb_quad(b, a, Vector3Add(a, up), Vector3Add(d, up), d, face(c, n, seed + s));
        else mb_quad(b, a, d, Vector3Add(d, up), Vector3Add(a, up), face(c, Vector3Negate(n), seed + s));
    }
    Vector3 n_up = { 0, 1, 0 };
    Color top = face(c, n_up, seed + 4);
    /* the top faces up: pick the winding by its normal */
    Vector3 tn = Vector3CrossProduct(Vector3Subtract(p[5], p[4]), Vector3Subtract(p[6], p[4]));
    if (tn.y > 0.0f) mb_quad(b, p[4], p[5], p[6], p[7], top);
    else mb_quad(b, p[4], p[7], p[6], p[5], top);
}

void mb_cylinder(MeshBuild *b, Vector3 bottom, float r0, float r1, float height, int sides, Color c)
{
    Vector3 top = { bottom.x, bottom.y + height, bottom.z };
    for (int i = 0; i < sides; ++i) {
        float a0 = 2.0f * PI * (float)i / (float)sides, a1 = 2.0f * PI * (float)(i + 1) / (float)sides;
        Vector3 b0 = { bottom.x + sinf(a0) * r0, bottom.y, bottom.z + cosf(a0) * r0 };
        Vector3 b1 = { bottom.x + sinf(a1) * r0, bottom.y, bottom.z + cosf(a1) * r0 };
        Vector3 t0 = { top.x + sinf(a0) * r1, top.y, top.z + cosf(a0) * r1 };
        Vector3 t1 = { top.x + sinf(a1) * r1, top.y, top.z + cosf(a1) * r1 };
        Vector3 n = Vector3Normalize((Vector3){ sinf((a0 + a1) * 0.5f), 0, cosf((a0 + a1) * 0.5f) });
        mb_quad(b, b0, b1, t1, t0, face(c, n, i));
        if (r1 > 0.0f) mb_tri(b, top, t0, t1, face(c, (Vector3){ 0, 1, 0 }, 4));
    }
}

Mesh mb_take_mesh(MeshBuild *b)
{
    Mesh mesh = { 0 };
    if (b->count > 0) {
        mesh.vertexCount   = b->count;
        mesh.triangleCount = b->count / 3;
        mesh.vertices  = MemAlloc((unsigned int)(b->count * 3 * sizeof(float)));
        mesh.normals   = MemAlloc((unsigned int)(b->count * 3 * sizeof(float)));
        mesh.texcoords = MemAlloc((unsigned int)(b->count * 2 * sizeof(float)));
        mesh.colors    = MemAlloc((unsigned int)(b->count * 4));
        memcpy(mesh.vertices, b->pos, (size_t)b->count * 3 * sizeof(float));
        memcpy(mesh.normals, b->normal, (size_t)b->count * 3 * sizeof(float));
        memcpy(mesh.colors, b->color, (size_t)b->count * 4);
        if (b->uv) memcpy(mesh.texcoords, b->uv, (size_t)b->count * 2 * sizeof(float));
    }
    free(b->uv);
    free(b->pos);
    free(b->normal);
    free(b->color);
    memset(b, 0, sizeof *b);
    return mesh;
}

Model mb_upload(Mesh mesh, Shader shader)
{
    Model model = { 0 };
    if (mesh.vertexCount > 0) {
        UploadMesh(&mesh, false);
        model = LoadModelFromMesh(mesh);
        for (int i = 0; i < model.materialCount; ++i) model.materials[i].shader = shader;
    }
    return model;
}

Model mb_upload_static(Mesh *mesh, Shader shader)
{
    Model model = mb_upload(*mesh, shader);
    if (!model.meshCount) return model;
    Mesh *m = &model.meshes[0];
    mb_free_mesh(mesh);   /* the same arrays */
    m->vertices = m->normals = m->texcoords = NULL;
    m->colors = NULL;
    return model;
}

void mb_free_mesh(Mesh *mesh)
{
    MemFree(mesh->vertices);
    MemFree(mesh->normals);
    MemFree(mesh->texcoords);
    MemFree(mesh->colors);
    memset(mesh, 0, sizeof *mesh);
}

Model mb_finish(MeshBuild *b, Shader shader)
{
    return mb_upload(mb_take_mesh(b), shader);
}
