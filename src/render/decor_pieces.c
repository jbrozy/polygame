/* decor_pieces.c - small geometry for the forest floor and the glades:
 * forest models baked into a chunk mesh, leaning boxes, grass, leaves and
 * bones. Everything ends up in a MeshBuild; the vertex alpha carries how
 * much a vertex sways in the wind (0 = rooted). Render only. */
#include "decor_internal.h"
#include "fine_blocks.h"
#include "voxel.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>

/* mb_tri gives all three corners one colour and full alpha; decor wants a
 * colour (and a sway weight) per corner. */
static void put_tri(MeshBuild *mb, Vector3 a, Vector3 b, Vector3 c, Color ca, Color cb, Color cc)
{
    mb_tri(mb, a, b, c, ca);
    unsigned char *col = &mb->color[(mb->count - 3) * 4];
    Color cs[3] = { ca, cb, cc };
    for (int k = 0; k < 3; ++k) {
        col[k * 4 + 0] = cs[k].r;
        col[k * 4 + 1] = cs[k].g;
        col[k * 4 + 2] = cs[k].b;
        col[k * 4 + 3] = cs[k].a;
    }
}

static Color with_alpha(Color c, unsigned char a) { c.a = a; return c; }

static Color scale_color(Color c, float k)
{
    return (Color){ (u8)fminf(c.r * k, 255.0f), (u8)fminf(c.g * k, 255.0f), (u8)fminf(c.b * k, 255.0f), c.a };
}

/* local -> world: lean (pitch about x, then roll about z), turn by yaw, move. */
Vector3 place_point(Place p, Vector3 l)
{
    float cx = cosf(p.tilt_x), sx = sinf(p.tilt_x);
    Vector3 a = { l.x, l.y * cx - l.z * sx, l.y * sx + l.z * cx };
    float cz = cosf(p.tilt_z), sz = sinf(p.tilt_z);
    Vector3 t = { a.x * cz - a.y * sz, a.x * sz + a.y * cz, a.z };
    float cy = cosf(p.yaw), sy = sinf(p.yaw);
    return (Vector3){ p.base.x + t.x * cy + t.z * sy, p.base.y + t.y, p.base.z - t.x * sy + t.z * cy };
}

/* --------------------------------------------------------------- models */

void piece_model(MeshBuild *mb, const DecorBuild *b, PropKind kind, Place p, float scale, Color tint, float sway)
{
    if (!b->loaded[kind]) return;
    const Model *m = &b->models[kind];
    if (voxel_look()) {   /* blocks stand on the world's axes, or the shader could not cut them finer */
        p.yaw = roundf(p.yaw / (0.5f * PI)) * 0.5f * PI;
        p.tilt_x = p.tilt_z = 0.0f;
    }
    for (int mi = 0; mi < m->meshCount; ++mi) {
        const Mesh *mesh = &m->meshes[mi];
        if (!mesh->vertices) continue;
        int tris = mesh->triangleCount;
        for (int t = 0; t < tris; ++t) {
            Vector3 v[3];
            Color   c[3];
            for (int k = 0; k < 3; ++k) {
                int i = mesh->indices ? mesh->indices[t * 3 + k] : t * 3 + k;
                Vector3 l = { mesh->vertices[i * 3 + 0] * scale, mesh->vertices[i * 3 + 1] * scale, mesh->vertices[i * 3 + 2] * scale };
                v[k] = place_point(p, l);
                Color base = mesh->colors ? (Color){ mesh->colors[i * 4 + 0], mesh->colors[i * 4 + 1], mesh->colors[i * 4 + 2], 255 } : WHITE;
                c[k] = ColorTint(base, tint);
                c[k].a = (u8)(255.0f * sway * Clamp(l.y * 2.0f, 0.0f, 1.0f));
            }
            put_tri(mb, v[0], v[1], v[2], c[0], c[1], c[2]);
        }
    }
}

/* ---------------------------------------------------------------- boxes */

static void lit_quad(MeshBuild *mb, Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 centre, Color col)
{
    Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a)));
    Vector3 face_mid = Vector3Scale(Vector3Add(Vector3Add(a, b), Vector3Add(c, d)), 0.25f);
    if (Vector3DotProduct(n, Vector3Subtract(face_mid, centre)) < 0.0f) {   /* wind it to face out */
        Vector3 t = b; b = d; d = t;
        n = Vector3Negate(n);
    }
    Color lit = with_alpha(mb_sunlit(col, n), 0);
    put_tri(mb, a, b, c, lit, lit, lit);
    put_tri(mb, a, c, d, lit, lit, lit);
}

void piece_box(MeshBuild *mb, Place p, Vector3 o, float hx, float hz, float h, float taper, Color c)
{
    Vector3 q[8];
    for (int i = 0; i < 4; ++i) {
        float sx = (i == 1 || i == 2) ? 1.0f : -1.0f, sz = (i >= 2) ? 1.0f : -1.0f;
        q[i]     = place_point(p, (Vector3){ o.x + sx * hx,         o.y,     o.z + sz * hz });
        q[i + 4] = place_point(p, (Vector3){ o.x + sx * hx * taper, o.y + h, o.z + sz * hz * taper });
    }
    Vector3 centre = place_point(p, (Vector3){ o.x, o.y + h * 0.5f, o.z });
    for (int s = 0; s < 4; ++s) {
        int a = s, b = (s + 1) % 4;
        lit_quad(mb, q[a], q[b], q[b + 4], q[a + 4], centre, c);
    }
    lit_quad(mb, q[4], q[5], q[6], q[7], centre, c);
}

void piece_panel(MeshBuild *mb, Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 inside, Color col, bool two_sided)
{
    lit_quad(mb, a, b, c, d, inside, col);
    if (two_sided) {   /* the inner face, in shadow */
        Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a)));
        Vector3 mid = Vector3Scale(Vector3Add(Vector3Add(a, b), Vector3Add(c, d)), 0.25f);
        Vector3 out = Vector3Add(mid, Vector3Scale(n, Vector3DotProduct(n, Vector3Subtract(mid, inside)) < 0.0f ? -1.0f : 1.0f));
        lit_quad(mb, a, b, c, d, out, scale_color(col, 0.55f));
    }
}

void piece_cylinder(MeshBuild *mb, Vector3 bottom, float r0, float r1, float height, int sides, Color c)
{
    int from = mb->count;
    mb_cylinder(mb, bottom, r0, r1, height, sides, c);
    for (int i = from; i < mb->count; ++i) mb->color[i * 4 + 3] = 0;
}

/* ---------------------------------------------------------------- grass */

/* An upright block of a blade: four walls and, where it is the end, a top; swaying more the higher it is. */
static void blade_block(MeshBuild *mb, Vector3 at, float half, float height, Color low, Color high, bool end)
{
    static const float SHADE[4] = { 0.95f, 0.86f, 0.66f, 0.72f };   /* +z, +x, -z, -x: the shades of voxel.c */
    static const float X[4] = { -1, 1, 1, -1 }, Z[4] = { 1, 1, -1, -1 };
    Vector3 p[4], q[4];
    for (int i = 0; i < 4; ++i) {
        p[i] = (Vector3){ at.x + X[i] * half, at.y, at.z + Z[i] * half };
        q[i] = (Vector3){ p[i].x, at.y + height, p[i].z };
    }
    for (int i = 0; i < 4; ++i) {
        int k = (i + 1) % 4;
        Color a = scale_color(low, SHADE[i]), b = scale_color(high, SHADE[i]);
        put_tri(mb, p[i], p[k], q[k], a, a, b);
        put_tri(mb, p[i], q[k], q[i], a, b, b);
    }
    if (!end) return;
    put_tri(mb, q[0], q[1], q[2], high, high, high);
    put_tri(mb, q[0], q[2], q[3], high, high, high);
}

/* The tuft in blocks as thick as the ground's: fewer blades; the tall ones are two blocks
 * that step aside as they lean. A block costs ten triangles, so few must do. */
#define BLADE fminf(LAND_BLOCK, 0.045f)   /* metres */
static void block_tuft(MeshBuild *mb, DRng *r, Vector3 base, int blades, float height, Color root, Color tip)
{
    for (int i = 0; i < (blades * 4 + 3) / 5; ++i) {
        float a = drng_range(r, 0.0f, 2.0f * PI), off = drng_range(r, 0.02f, 0.13f);
        float half = drng_range(r, 0.5f, 0.75f) * BLADE, h = height * drng_range(r, 0.55f, 1.2f);
        Vector3 at = { base.x + cosf(a) * off, base.y - 0.05f, base.z + sinf(a) * off };
        Color c0 = with_alpha(scale_color(root, drng_range(r, 0.85f, 1.1f)), 0);
        Color c1 = with_alpha(scale_color(tip, drng_range(r, 0.85f, 1.15f)), 255);
        Color mid = { (u8)((c0.r + c1.r) / 2), (u8)((c0.g + c1.g) / 2), (u8)((c0.b + c1.b) / 2), 128 };
        float knee = h * drng_range(r, 0.45f, 0.65f), aside = BLADE;
        if (h < 0.3f) { blade_block(mb, at, half, h + 0.05f, c0, c1, true); continue; }
        blade_block(mb, at, half, knee + 0.05f, c0, mid, false);
        Vector3 up = { at.x + cosf(a) * aside, base.y + knee, at.z + sinf(a) * aside };
        blade_block(mb, up, half * 0.8f, h - knee, mid, c1, true);
    }
}

void piece_tuft(MeshBuild *mb, DRng *r, Vector3 base, int blades, float height, Color root, Color tip)
{
    if (voxel_look()) { block_tuft(mb, r, base, blades, height, root, tip); return; }
    for (int i = 0; i < blades; ++i) {
        float a = drng_range(r, 0.0f, 2.0f * PI);
        float off = drng_range(r, 0.0f, 0.09f);
        Vector3 at = { base.x + cosf(a) * off, base.y - 0.03f, base.z + sinf(a) * off };
        float face = drng_range(r, 0.0f, 2.0f * PI);
        float w = drng_range(r, 0.03f, 0.055f), h = height * drng_range(r, 0.55f, 1.2f);
        float lean = h * drng_range(r, 0.15f, 0.45f);
        Vector3 side = { cosf(face) * w, 0, sinf(face) * w };
        Vector3 left = Vector3Subtract(at, side), right = Vector3Add(at, side);
        Vector3 top = { at.x + cosf(a) * lean, at.y + h, at.z + sinf(a) * lean };
        Color c0 = with_alpha(scale_color(root, drng_range(r, 0.85f, 1.1f)), 0);
        Color c1 = with_alpha(scale_color(tip, drng_range(r, 0.85f, 1.15f)), 255);
        put_tri(mb, left, right, top, c0, c0, c1);   /* both sides: no backface to cull */
        put_tri(mb, right, left, top, c0, c0, c1);
    }
}

void piece_leaf(MeshBuild *mb, DRng *r, Vector3 at, float size, Color c)
{
    float a = drng_range(r, 0.0f, 2.0f * PI);
    if (voxel_look()) {   /* a flat square on the grid of the ground */
        Color flat = with_alpha(scale_color(c, drng_range(r, 0.75f, 1.15f)), 0);
        float y = at.y + 0.03f + drng_range(r, 0.0f, 0.02f), s = size * 0.55f;
        Vector3 q[4] = { { at.x - s, y, at.z - s }, { at.x - s, y, at.z + s }, { at.x + s, y, at.z + s }, { at.x + s, y, at.z - s } };
        put_tri(mb, q[0], q[1], q[2], flat, flat, flat);
        put_tri(mb, q[0], q[2], q[3], flat, flat, flat);
        return;
    }
    Vector3 p[3];
    for (int k = 0; k < 3; ++k) {
        float ak = a + (float)k * 2.1f + drng_range(r, -0.3f, 0.3f);
        float rk = size * (k == 0 ? 1.0f : drng_range(r, 0.45f, 0.7f));
        p[k] = (Vector3){ at.x + cosf(ak) * rk, at.y + 0.03f + drng_range(r, 0.0f, 0.02f), at.z + sinf(ak) * rk };
    }
    Color col = with_alpha(scale_color(c, drng_range(r, 0.75f, 1.15f)), 0);
    Vector3 n = Vector3CrossProduct(Vector3Subtract(p[1], p[0]), Vector3Subtract(p[2], p[0]));
    if (n.y > 0.0f) put_tri(mb, p[0], p[1], p[2], col, col, col);
    else            put_tri(mb, p[0], p[2], p[1], col, col, col);
}

/* ---------------------------------------------------------------- bones */

static Vector3 sv(Vector3 v, float s) { return Vector3Scale(v, s); }

void piece_skull(MeshBuild *mb, Place p, float s, Color bone)
{
    const Color hollow = { 22, 18, 16, 255 };
    piece_box(mb, p, sv((Vector3){ 0, 0.0f, -0.01f }, s), 0.085f * s, 0.105f * s, 0.15f * s, 0.75f, bone);   /* cranium */
    piece_box(mb, p, sv((Vector3){ 0, 0.0f, 0.085f }, s), 0.06f * s, 0.04f * s, 0.07f * s, 0.85f, scale_color(bone, 0.9f));  /* jaw */
    for (int e = -1; e <= 1; e += 2)   /* the eyes: two dark hollows */
        piece_box(mb, p, sv((Vector3){ 0.035f * (float)e, 0.065f, 0.088f }, s), 0.022f * s, 0.012f * s, 0.032f * s, 1.0f, hollow);
}

void piece_long_bone(MeshBuild *mb, Place p, float len, Color bone)
{
    piece_box(mb, p, (Vector3){ 0, 0, 0 }, 0.022f, len * 0.5f, 0.04f, 1.0f, bone);
    for (int e = -1; e <= 1; e += 2)
        piece_box(mb, p, (Vector3){ 0, 0, len * 0.5f * (float)e }, 0.042f, 0.03f, 0.055f, 0.9f, scale_color(bone, 1.05f));
}

void piece_ribs(MeshBuild *mb, Place p, float s, Color bone)
{
    piece_box(mb, p, (Vector3){ 0, 0, 0 }, 0.03f * s, 0.26f * s, 0.05f * s, 1.0f, bone);   /* the spine */
    for (int i = 0; i < 4; ++i) {
        float z = (-0.17f + 0.11f * (float)i) * s;
        for (int side = -1; side <= 1; side += 2) {
            Place out = { place_point(p, (Vector3){ 0.02f * s * (float)side, 0.04f * s, z }), p.yaw, 0.0f, -1.1f * (float)side };
            float len = (0.16f - 0.015f * (float)abs(i - 1)) * s;
            piece_box(mb, out, (Vector3){ 0, 0, 0 }, 0.012f * s, 0.012f * s, len, 1.0f, bone);
            Place down = { place_point(out, (Vector3){ 0, len, 0 }), p.yaw, 0.0f, -2.3f * (float)side };
            piece_box(mb, down, (Vector3){ 0, 0, 0 }, 0.011f * s, 0.011f * s, len * 0.8f, 1.0f, scale_color(bone, 0.92f));
        }
    }
}

void piece_bone_scatter(MeshBuild *mb, const DecorBuild *b, DRng *r, float x, float z, float spread, int count)
{
    static const Color BONE = { 176, 166, 140, 255 };
    for (int i = 0; i < count; ++i) {
        float a = drng_range(r, 0.0f, 2.0f * PI), d = spread * sqrtf(drng_f(r));
        float bx = x + cosf(a) * d, bz = z + sinf(a) * d;
        Color c = scale_color(BONE, drng_range(r, 0.7f, 1.0f));
        Place p = { { bx, decor_ground(b, bx, bz) - 0.01f, bz }, drng_range(r, 0.0f, 2.0f * PI), drng_range(r, -0.2f, 0.2f), drng_range(r, -0.2f, 0.2f) };
        int pick = drng_int(r, 10);
        if (pick < 2)      piece_skull(mb, p, drng_range(r, 0.9f, 1.1f), c);
        else if (pick < 3) piece_ribs(mb, p, drng_range(r, 0.9f, 1.1f), c);
        else               piece_long_bone(mb, p, drng_range(r, 0.25f, 0.45f), c);
    }
}
