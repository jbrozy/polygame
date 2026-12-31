#include "tome.h"
#include "mesh_build.h"
#include "voxel.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>

/* The book's own space: x from the spine to the fore edge, y out of the
 * front cover, z towards the foot of the page. The origin is the hinge, in
 * the middle of the thickness. Each half (a board with its block of pages) is
 * modelled lying open; shut, the left half swings over onto the right one. */

#define BOARD       0.016f
#define PAGES       0.042f                  /* one half's block */
#define HALF        (BOARD + PAGES)
#define PAGE_W      (TOME_WIDTH - 0.018f)
#define PAGE_H      (TOME_HEIGHT - 0.03f)
#define LEAF_STEPS  6
#define LEAVES      7                       /* in the air at once while it flutters */
#define LEAF_TOTAL  28                      /* turned before it lies still */

#define LINK_PITCH  0.037f
#define LINK_LONG   0.027f                  /* half length of a link's ring */
#define LINK_WIDE   0.015f
#define LINK_THICK  0.0055f
#define CHAIN_GAP   0.012f                  /* the chain lies this far off the leather */

static const Color LEATHER = { 66, 32, 26, 255 };
static const Color SPINE   = { 44, 23, 20, 255 };
static const Color BRONZE  = { 134, 98, 50, 255 };
static const Color IRON    = { 112, 114, 122, 255 };
static const Color PAPER   = { 206, 188, 142, 255 };
static const Color SOCKET  = { 24, 18, 20, 255 };
static const Color LID     = { 98, 60, 50, 255 };
static const Color RUNE    = { 110, 255, 140, 255 };

typedef struct Part { Mesh mesh, blocks; } Part;   /* the same thing in both looks */

struct Tome {
    Material  material;
    Part      left, right, spine, link;
    Part      socket, ball, lid;            /* the eye, around its own middle */
    Part      bar, lid_half, leaf;          /* in blocks only: a link on edge, the eye half open, a strip of a page */
    Texture2D dot;
};
#define PART_COUNT   10
#define ALL_PARTS(t) { &(t)->left, &(t)->right, &(t)->spine, &(t)->link, &(t)->socket, &(t)->ball, &(t)->lid, &(t)->bar, &(t)->lid_half, &(t)->leaf }

/* -------------------------------------------------------------- building */

/* An axis-aligned box from its corners, lit like the rest of the world. */
static void box(MeshBuild *b, Vector3 lo, Vector3 hi, Color c)
{
    Vector3 p[8];
    for (int i = 0; i < 8; ++i) p[i] = (Vector3){ i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z };
    mb_quad(b, p[2], p[6], p[7], p[3], mb_sunlit(c, (Vector3){ 0, 1, 0 }));
    mb_quad(b, p[0], p[1], p[5], p[4], mb_sunlit(c, (Vector3){ 0, 0.9f, 0.3f }));    /* the cover is seen most: light it too */
    mb_quad(b, p[4], p[5], p[7], p[6], mb_sunlit(c, (Vector3){ 0, 0, 1 }));
    mb_quad(b, p[0], p[2], p[3], p[1], mb_sunlit(c, (Vector3){ 0, 0, -1 }));
    mb_quad(b, p[1], p[3], p[7], p[5], mb_sunlit(c, (Vector3){ 1, 0, 0 }));
    mb_quad(b, p[0], p[4], p[6], p[2], mb_sunlit(c, (Vector3){ -1, 0, 0 }));
}

/* Boxes given for the right half; the left one is its mirror image. */
static void half_box(MeshBuild *b, float side, float x0, float x1, float y0, float y1, float z0, float z1, Color c)
{
    float a = side * x0, d = side * x1;
    box(b, (Vector3){ fminf(a, d), y0, z0 }, (Vector3){ fmaxf(a, d), y1, z1 }, c);
}

static Mesh build_half(float side)
{
    MeshBuild b = { 0 };
    const float hz = TOME_HEIGHT * 0.5f, y0 = -HALF;
    half_box(&b, side, 0.0f, TOME_WIDTH, y0, y0 + BOARD, -hz, hz, LEATHER);
    /* a raised frame on the outside of the board */
    const float in = 0.036f, w = 0.008f, up = 0.004f;
    half_box(&b, side, in, TOME_WIDTH - in, y0 - up, y0, -hz + in, -hz + in + w, SPINE);
    half_box(&b, side, in, TOME_WIDTH - in, y0 - up, y0, hz - in - w, hz - in, SPINE);
    half_box(&b, side, in, in + w, y0 - up, y0, -hz + in, hz - in, SPINE);
    half_box(&b, side, TOME_WIDTH - in - w, TOME_WIDTH - in, y0 - up, y0, -hz + in, hz - in, SPINE);
    /* bronze on the corners, folded round the edge, and a stud in each */
    const float k = 0.055f, lip = 0.004f;
    for (int i = 0; i < 4; ++i) {
        float x = i & 1 ? TOME_WIDTH - k : 0.012f, z = i & 2 ? hz - k : -hz;
        float out_x = i & 1 ? lip : 0.0f;
        half_box(&b, side, x, x + k + out_x, y0 - 0.006f, y0 + BOARD + 0.002f, z - (i & 2 ? 0.0f : lip), z + k + (i & 2 ? lip : 0.0f), BRONZE);
        half_box(&b, side, x + 0.021f, x + 0.034f, y0 - 0.014f, y0 - 0.006f, z + 0.021f, z + 0.034f, ColorBrightness(BRONZE, 0.25f));
    }
    /* the pages: uneven gatherings, darker with every reading hand */
    const int layers = 5;
    for (int i = 0; i < layers; ++i) {
        float t0 = y0 + BOARD + PAGES * (float)i / (float)layers, t1 = y0 + BOARD + PAGES * (float)(i + 1) / (float)layers;
        float cut = 0.004f * (float)((i * 7) % 3);
        half_box(&b, side, 0.0f, PAGE_W - cut, t0, t1, -PAGE_H * 0.5f + cut * 0.5f, PAGE_H * 0.5f - cut * 0.5f, ColorBrightness(PAPER, i & 1 ? -0.12f : 0.0f));
    }
    /* two columns of faded writing on the page that shows */
    for (int row = 0; row < 11; ++row) {
        float z = -PAGE_H * 0.5f + 0.04f + (float)row * 0.027f;
        float len = 0.12f + 0.06f * (float)((row * 5 + (side > 0.0f ? 2 : 0)) % 4) / 3.0f;
        half_box(&b, side, 0.035f, 0.035f + len, 0.0f, 0.0006f, z, z + 0.006f, (Color){ 96, 74, 50, 255 });
    }
    return mb_take_mesh(&b);
}

static Mesh build_spine(void)
{
    MeshBuild b = { 0 };
    const float hz = TOME_HEIGHT * 0.5f;
    /* hangs below the hinge; the rounded back in three facets */
    box(&b, (Vector3){ -HALF, -0.014f, -hz }, (Vector3){ HALF, -0.002f, hz }, SPINE);
    box(&b, (Vector3){ -HALF * 0.7f, -0.022f, -hz }, (Vector3){ HALF * 0.7f, -0.014f, hz }, SPINE);
    for (int i = 0; i < 4; ++i) {
        float z = -hz + TOME_HEIGHT * (0.14f + 0.24f * (float)i);
        box(&b, (Vector3){ -HALF * 0.8f, -0.030f, z - 0.007f }, (Vector3){ HALF * 0.8f, -0.012f, z + 0.007f }, BRONZE);
    }
    return mb_take_mesh(&b);
}

/* An oval ring in the x-z plane, long along z, four-sided in section. */
static Mesh build_link(void)
{
    enum { SEG = 8 };
    MeshBuild b = { 0 };
    Vector3 p[SEG][4], n[SEG][4];
    for (int i = 0; i < SEG; ++i) {
        float a = 2.0f * PI * (float)i / SEG;
        Vector3 out = Vector3Normalize((Vector3){ sinf(a) * LINK_LONG, 0, cosf(a) * LINK_WIDE });
        Vector3 mid = { sinf(a) * (LINK_WIDE - LINK_THICK), 0, cosf(a) * (LINK_LONG - LINK_THICK) };
        for (int k = 0; k < 4; ++k) {
            float s = 2.0f * PI * (float)k / 4.0f + PI / 4.0f;
            n[i][k] = Vector3Add(Vector3Scale(out, cosf(s)), (Vector3){ 0, sinf(s), 0 });
            p[i][k] = Vector3Add(mid, Vector3Scale(n[i][k], LINK_THICK));
        }
    }
    for (int i = 0; i < SEG; ++i)
        for (int k = 0; k < 4; ++k) {
            int j = (i + 1) % SEG, l = (k + 1) % 4;
            Vector3 face = Vector3Normalize(Vector3Add(n[i][k], n[j][l]));
            mb_quad(&b, p[i][k], p[i][l], p[j][l], p[j][k], mb_sunlit(IRON, face));
        }
    return mb_take_mesh(&b);
}

/* The eye looks along +y. An almond, `wide` along x. */
#define EYE_WIDE 0.062f
#define EYE_TALL 0.040f

static Vector3 almond(float a, float scale, float y)
{
    float s = sinf(a), c = cosf(a);
    return (Vector3){ s * EYE_WIDE * scale, y, c * EYE_TALL * scale * (0.55f + 0.45f * fabsf(c)) };
}

static Mesh build_socket(void)
{
    MeshBuild b = { 0 };
    enum { SEG = 16 };
    for (int i = 0; i < SEG; ++i) {
        float a = 2.0f * PI * (float)i / SEG, d = 2.0f * PI * (float)(i + 1) / SEG;
        Vector3 n = { sinf(a), 0.6f, cosf(a) };
        Color rim = mb_sunlit(i & 1 ? BRONZE : ColorBrightness(BRONZE, -0.15f), Vector3Normalize(n));
        mb_quad(&b, almond(a, 1.45f, 0.0f), almond(d, 1.45f, 0.0f), almond(d, 1.25f, 0.016f), almond(a, 1.25f, 0.016f), rim);
        mb_quad(&b, almond(a, 1.25f, 0.016f), almond(d, 1.25f, 0.016f), almond(d, 1.0f, 0.004f), almond(a, 1.0f, 0.004f), ColorBrightness(rim, -0.3f));
        mb_tri(&b, (Vector3){ 0, 0.004f, 0 }, almond(a, 1.0f, 0.004f), almond(d, 1.0f, 0.004f), SOCKET);
    }
    return mb_take_mesh(&b);
}

/* A domed half of the almond, closing down from -z. */
static Mesh build_lid(void)
{
    MeshBuild b = { 0 };
    enum { SEG = 8 };
    for (int i = 0; i < SEG; ++i) {
        float a = PI * 0.5f + PI * (float)i / SEG, d = PI * 0.5f + PI * (float)(i + 1) / SEG;
        Vector3 a0 = almond(a, 1.0f, 0.006f), d0 = almond(d, 1.0f, 0.006f);
        Vector3 a1 = { a0.x, 0.006f + 0.016f * (1.0f - fabsf(sinf(a)) * 0.6f), 0.0f }, d1 = { d0.x, 0.006f + 0.016f * (1.0f - fabsf(sinf(d)) * 0.6f), 0.0f };
        mb_quad(&b, a0, d0, d1, a1, mb_sunlit(i & 1 ? LID : ColorBrightness(LID, -0.12f), (Vector3){ 0, 0.9f, -0.4f }));
    }
    return mb_take_mesh(&b);
}

/* The eyeball: a flat dome, iris and slit pupil towards +y. */
static Mesh build_ball(void)
{
    MeshBuild b = { 0 };
    enum { SEG = 12 };
    static const float R[4] = { 0.030f, 0.021f, 0.013f, 0.0f }, Y[4] = { 0.004f, 0.012f, 0.015f, 0.017f };
    static const Color C[3] = { { 196, 190, 150, 255 }, { 90, 235, 110, 255 }, { 190, 255, 160, 255 } };
    for (int k = 0; k < 3; ++k)
        for (int i = 0; i < SEG; ++i) {
            float a = 2.0f * PI * (float)i / SEG, d = 2.0f * PI * (float)(i + 1) / SEG;
            Vector3 p0 = { sinf(a) * R[k], Y[k], cosf(a) * R[k] }, p1 = { sinf(d) * R[k], Y[k], cosf(d) * R[k] };
            Vector3 q0 = { sinf(a) * R[k + 1], Y[k + 1], cosf(a) * R[k + 1] }, q1 = { sinf(d) * R[k + 1], Y[k + 1], cosf(d) * R[k + 1] };
            Color c = ColorBrightness(C[k], i & 1 ? -0.1f : 0.0f);
            if (R[k + 1] > 0.0f) mb_quad(&b, p0, p1, q1, q0, c);
            else mb_tri(&b, p0, p1, q0, c);
        }
    mb_quad(&b, (Vector3){ -0.004f, 0.0185f, 0 }, (Vector3){ 0, 0.0165f, 0.019f }, (Vector3){ 0.004f, 0.0185f, 0 }, (Vector3){ 0, 0.0165f, -0.019f }, (Color){ 6, 10, 6, 255 });
    return mb_take_mesh(&b);
}

/* ---------------------------------------------------------------- blocks */

/* The voxel look: every part laid out by hand in blocks as large as the
 * mage's own (FIGURE_BLOCK). Cut from the facets above, a book fifteen blocks
 * wide would lose its frame, its corners and its eye. */

#define CELL FIGURE_BLOCK
#define COLS 15                             /* of the cover, spine to fore edge */
#define ROWS 21

typedef struct Grid { int nx, ny, nz; Color at[ROWS + 1][4][COLS + 1]; } Grid;   /* alpha 0 = no block */

static bool filled(const Grid *g, int x, int y, int z)
{
    return x >= 0 && y >= 0 && z >= 0 && x < g->nx && y < g->ny && z < g->nz && g->at[z][y][x].a > 0;
}

/* `lo` is the corner the grid counts from; side -1 mirrors it along x. */
static Mesh grid_mesh(const Grid *g, Vector3 lo, float side)
{
    MeshBuild b = { 0 };
    for (int z = 0; z < g->nz; ++z)
        for (int y = 0; y < g->ny; ++y)
            for (int x = 0; x < g->nx; ++x) {
                if (!filled(g, x, y, z)) continue;
                const float x0 = side * (lo.x + (float)x * CELL), x1 = x0 + side * CELL;
                const Vector3 a = { fminf(x0, x1), lo.y + (float)y * CELL, lo.z + (float)z * CELL }, d = { a.x + CELL, a.y + CELL, a.z + CELL };
                const float grain = 0.10f * sinf((float)(x * 37 + y * 91 + z * 53) * 1.7f);
                const Color c = ColorBrightness(g->at[z][y][x], grain);
                const int right = side > 0.0f ? 1 : -1;
                if (!filled(g, x, y + 1, z)) mb_quad(&b, (Vector3){ a.x, d.y, a.z }, (Vector3){ a.x, d.y, d.z }, d, (Vector3){ d.x, d.y, a.z }, mb_sunlit(c, (Vector3){ 0, 1, 0 }));
                if (!filled(g, x, y - 1, z)) mb_quad(&b, a, (Vector3){ d.x, a.y, a.z }, (Vector3){ d.x, a.y, d.z }, (Vector3){ a.x, a.y, d.z }, mb_sunlit(c, (Vector3){ 0, 0.9f, 0.3f }));
                if (!filled(g, x, y, z + 1)) mb_quad(&b, (Vector3){ a.x, a.y, d.z }, (Vector3){ d.x, a.y, d.z }, d, (Vector3){ a.x, d.y, d.z }, mb_sunlit(c, (Vector3){ 0, 0, 1 }));
                if (!filled(g, x, y, z - 1)) mb_quad(&b, a, (Vector3){ a.x, d.y, a.z }, (Vector3){ d.x, d.y, a.z }, (Vector3){ d.x, a.y, a.z }, mb_sunlit(c, (Vector3){ 0, 0, -1 }));
                if (!filled(g, x + right, y, z)) mb_quad(&b, (Vector3){ d.x, a.y, a.z }, (Vector3){ d.x, d.y, a.z }, d, (Vector3){ d.x, a.y, d.z }, mb_sunlit(c, (Vector3){ 1, 0, 0 }));
                if (!filled(g, x - right, y, z)) mb_quad(&b, a, (Vector3){ a.x, a.y, d.z }, (Vector3){ a.x, d.y, d.z }, (Vector3){ a.x, d.y, a.z }, mb_sunlit(c, (Vector3){ -1, 0, 0 }));
            }
    return mb_take_mesh(&b);
}

/* From the outside in: corners and studs, the board, two layers of pages. */
static Mesh blocks_half(float side)
{
    Grid g = { .nx = COLS, .ny = 4, .nz = ROWS };
    for (int z = 0; z < ROWS; ++z)
        for (int x = 0; x < COLS; ++x) {
            const int ex = x < COLS - 1 - x ? x : COLS - 1 - x, ez = z < ROWS - 1 - z ? z : ROWS - 1 - z;   /* blocks to the nearest edge */
            if (ex < 3 && ez < 3 && ex + ez < 4) g.at[z][0][x] = ex == 1 && ez == 1 ? ColorBrightness(BRONZE, 0.35f) : BRONZE;
            g.at[z][1][x] = (ex == 1 || ez == 1) ? SPINE : LEATHER;
            if (x == COLS - 1 || ez == 0) continue;
            g.at[z][2][x] = ColorBrightness(PAPER, -0.16f);
            const bool line = z > 2 && z < ROWS - 3 && z % 2 == 1 && x > 1 && x < 9 + (z * 5 + (side > 0.0f ? 2 : 0)) % 4 && (x * 7 + z * 3) % 5 != 0;
            g.at[z][3][x] = line ? (Color){ 128, 104, 72, 255 } : PAPER;
        }
    return grid_mesh(&g, (Vector3){ 0, -4.0f * CELL, -0.5f * ROWS * CELL }, side);
}

static Mesh blocks_spine(void)
{
    Grid g = { .nx = 6, .ny = 2, .nz = ROWS };
    for (int z = 0; z < ROWS; ++z)
        for (int x = 0; x < 6; ++x) {
            const bool band = z % 5 == 3;
            g.at[z][1][x] = SPINE;
            if (x > 0 && x < 5) g.at[z][0][x] = band ? BRONZE : SPINE;
        }
    return grid_mesh(&g, (Vector3){ -3.0f * CELL, -2.0f * CELL - 0.002f, -0.5f * ROWS * CELL }, 1.0f);
}

/* A picture of one layer: a letter is a colour, a dot is nothing. */
static Mesh blocks_picture(const char *const *rows, int nz, float y)
{
    Grid g = { .ny = 1, .nz = nz };
    for (int z = 0; z < nz; ++z)
        for (int x = 0; rows[z][x]; ++x) {
            if (x >= g.nx) g.nx = x + 1;
            switch (rows[z][x]) {
            case 'B': g.at[z][0][x] = BRONZE; break;
            case 'b': g.at[z][0][x] = ColorBrightness(BRONZE, 0.25f); break;
            case 'I': g.at[z][0][x] = IRON; break;
            case 'i': g.at[z][0][x] = ColorBrightness(IRON, -0.3f); break;
            case 'W': g.at[z][0][x] = (Color){ 196, 190, 150, 255 }; break;
            case 'G': g.at[z][0][x] = (Color){ 90, 235, 110, 255 }; break;
            case 'g': g.at[z][0][x] = (Color){ 60, 170, 80, 255 }; break;
            case 'K': g.at[z][0][x] = (Color){ 6, 10, 6, 255 }; break;
            case 'L': g.at[z][0][x] = LID; break;
            case 'l': g.at[z][0][x] = ColorBrightness(LID, -0.45f); break;
            case 'P': g.at[z][0][x] = PAPER; break;
            default: break;
            }
        }
    return grid_mesh(&g, (Vector3){ -0.5f * (float)g.nx * CELL, y, -0.5f * (float)nz * CELL }, 1.0f);
}

/* The white of the eye lies level with the leather, the rim stands on it. */
static Mesh blocks_socket(void)
{
    static const char *const RIM[2][5] = {
        { "..BbBbB..", ".BB...BB.", "bB.....Bb", ".BB...BB.", "..BbBbB.." },
        { ".........", "...WWW...", "..WWWWW..", "...WWW...", "........." } };
    Grid g = { .nx = 9, .ny = 2, .nz = 5 };
    for (int z = 0; z < 5; ++z)
        for (int x = 0; x < 9; ++x) {
            const char rim = RIM[0][z][x];
            if (rim != '.') g.at[z][1][x] = rim == 'b' ? ColorBrightness(BRONZE, 0.25f) : BRONZE;
            if (RIM[1][z][x] == 'W') g.at[z][0][x] = (Color){ 196, 190, 150, 255 };
        }
    return grid_mesh(&g, (Vector3){ -4.5f * CELL, -CELL, -2.5f * CELL }, 1.0f);
}

static void build_blocks(Tome *t)
{
    static const char *const RING[] = { "IiI", "I.I", "IiI" }, *const BAR[] = { "i", "I", "i" };
    static const char *const BALL[] = { "GKG", "gKg", "GKG" };
    static const char *const SHUT[] = { "..LLL..", ".lllll.", "..LLL.." }, *const HALF_SHUT[] = { "..LLL..", ".......", "..LLL.." };
    static const char *const LEAF[] = { "P", "P", "P", "P", "P", "P", "P", "P", "P", "P", "P", "P", "P", "P", "P", "P", "P", "P", "P" };
    t->left.blocks     = blocks_half(-1.0f);
    t->right.blocks    = blocks_half(1.0f);
    t->spine.blocks    = blocks_spine();
    t->socket.blocks   = blocks_socket();
    t->link.blocks     = blocks_picture(RING, 3, -0.5f * CELL);
    t->bar.blocks      = blocks_picture(BAR, 3, -0.25f * CELL);
    t->ball.blocks     = blocks_picture(BALL, 3, -0.006f);
    t->lid.blocks      = blocks_picture(SHUT, 3, -0.003f);
    t->lid_half.blocks = blocks_picture(HALF_SHUT, 3, -0.003f);
    t->leaf.blocks     = blocks_picture(LEAF, 19, 0.0f);
}

static const Mesh *mesh_of(const Part *p) { return voxel_look() ? &p->blocks : &p->mesh; }

Tome *tome_create(Shader shader, Texture2D grit)
{
    Tome *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->left.mesh   = build_half(-1.0f);
    t->right.mesh  = build_half(1.0f);
    t->spine.mesh  = build_spine();
    t->link.mesh   = build_link();
    t->socket.mesh = build_socket();
    t->ball.mesh   = build_ball();
    t->lid.mesh    = build_lid();
    build_blocks(t);
    Part *parts[] = ALL_PARTS(t);
    for (int i = 0; i < PART_COUNT; ++i) {
        if (parts[i]->mesh.vertexCount > 0) UploadMesh(&parts[i]->mesh, false);
        UploadMesh(&parts[i]->blocks, false);
    }
    t->material = LoadMaterialDefault();
    t->material.shader = shader;
    if (grit.id > 0) t->material.maps[MATERIAL_MAP_DIFFUSE].texture = grit;
    Image img = GenImageGradientRadial(64, 64, 0.0f, WHITE, BLANK);
    t->dot = LoadTextureFromImage(img);
    UnloadImage(img);
    return t;
}

void tome_destroy(Tome *t)
{
    if (!t) return;
    Part *parts[] = ALL_PARTS(t);
    for (int i = 0; i < PART_COUNT; ++i) {
        if (parts[i]->mesh.vertexCount > 0) UnloadMesh(parts[i]->mesh);
        UnloadMesh(parts[i]->blocks);
    }
    MemFree(t->material.maps);   /* the shader and the texture are borrowed */
    UnloadTexture(t->dot);
    free(t);
}

/* ---------------------------------------------------------------- posing */

Quaternion tome_facing(Vector3 normal, Vector3 top)
{
    Vector3 y = Vector3Normalize(normal);
    Vector3 x = Vector3Normalize(Vector3CrossProduct(top, y));
    Vector3 z = Vector3CrossProduct(x, y);
    Matrix m = { x.x, y.x, z.x, 0, x.y, y.y, z.y, 0, x.z, y.z, z.z, 0, 0, 0, 0, 1 };
    return QuaternionNormalize(QuaternionFromMatrix(m));
}

/* Book space to the world. Shut, the book turns about its middle rather than its spine. */
static Matrix book_matrix(const TomePose *p)
{
    Matrix centre = MatrixTranslate(-TOME_WIDTH * 0.5f * (1.0f - p->open), 0, 0);
    Matrix turn = QuaternionToMatrix(p->place.turn);
    return MatrixMultiply(MatrixMultiply(centre, turn), MatrixTranslate(p->place.pos.x, p->place.pos.y, p->place.pos.z));
}

/* The left half and everything on the front cover, about the hinge. */
static Matrix cover_matrix(const TomePose *p)
{
    return MatrixMultiply(MatrixRotateZ(-(1.0f - p->open) * PI), book_matrix(p));
}

/* The eye sits on the outside of the front cover: below it when it lies open. */
static Matrix eye_matrix(const TomePose *p)
{
    Matrix flip = MatrixRotateZ(PI);
    Matrix at = MatrixTranslate(-TOME_WIDTH * 0.5f, -HALF, 0);
    return MatrixMultiply(MatrixMultiply(flip, at), cover_matrix(p));
}

/* ---------------------------------------------------------------- chains */

/* A chain is a rounded rectangle round the shut book. */
static float loop_side(int chain) { return (chain == 0 ? TOME_WIDTH + 0.02f : TOME_HEIGHT) + 2.0f * CHAIN_GAP; }
#define LOOP_THICK (2.0f * HALF + 2.0f * CHAIN_GAP)

int tome_chain_links(int chain)
{
    return (int)lroundf(2.0f * (loop_side(chain) + LOOP_THICK) / LINK_PITCH);
}

static Vector3 loop_point(int chain, float s, Vector3 *along)
{
    float a = loop_side(chain), b = LOOP_THICK;
    float u, y, du = 0, dy = 0;
    s = fmodf(s, 2.0f * (a + b));
    if (s < a)              { u = -a * 0.5f + s;             y = b * 0.5f;                     du = 1; }
    else if (s < a + b)     { u = a * 0.5f;                  y = b * 0.5f - (s - a);           dy = -1; }
    else if (s < 2 * a + b) { u = a * 0.5f - (s - a - b);    y = -b * 0.5f;                    du = -1; }
    else                    { u = -a * 0.5f;                 y = -b * 0.5f + (s - 2 * a - b);  dy = 1; }
    if (chain == 0) { *along = (Vector3){ du, dy, 0 }; return (Vector3){ TOME_WIDTH * 0.5f - 0.005f + u, y, 0 }; }
    *along = (Vector3){ 0, dy, du };
    return (Vector3){ TOME_WIDTH * 0.5f, y, u };
}

Vector3 tome_link_position(const TomePose *pose, int chain, int i)
{
    Vector3 along;
    float pitch = 2.0f * (loop_side(chain) + LOOP_THICK) / (float)tome_chain_links(chain);
    return Vector3Transform(loop_point(chain, (float)i * pitch, &along), book_matrix(pose));
}

static void draw_chain(const Tome *t, const TomePose *p, int chain, float time)
{
    Matrix book = book_matrix(p);
    int n = tome_chain_links(chain);
    float pitch = 2.0f * (loop_side(chain) + LOOP_THICK) / (float)n;
    for (int i = 0; i < n; ++i) {
        Vector3 along;
        Vector3 at = loop_point(chain, (float)i * pitch, &along);
        Vector3 out = Vector3Subtract(at, (Vector3){ TOME_WIDTH * 0.5f, 0, chain == 0 ? 0 : at.z });
        float rattle = p->strain * 0.007f * sinf(time * 47.0f + (float)i * 2.3f);
        at = Vector3Add(at, Vector3Scale(Vector3Normalize(out), rattle + 0.004f * p->strain + (voxel_look() ? 0.008f : 0.0f)));
        Matrix m = QuaternionToMatrix(QuaternionFromVector3ToVector3((Vector3){ 0, 0, 1 }, along));
        if (along.z < -0.9f) m = MatrixRotateY(PI);   /* the opposite vector has no shortest arc */
        const float roll = voxel_look() ? 0.0f : i & 1 ? 0.8f : -0.8f;
        m = MatrixMultiply(MatrixRotateZ(roll + rattle * 30.0f), m);
        m = MatrixMultiply(m, MatrixTranslate(at.x, at.y, at.z));
        DrawMesh(voxel_look() && (i & 1) ? t->bar.blocks : *mesh_of(&t->link), t->material, MatrixMultiply(m, book));
    }
}

void tome_draw_link(const Tome *t, Vector3 pos, Quaternion turn)
{
    DrawMesh(*mesh_of(&t->link), t->material, MatrixMultiply(QuaternionToMatrix(turn), MatrixTranslate(pos.x, pos.y, pos.z)));
}

/* ---------------------------------------------------------------- leaves */

static float smooth(float t) { t = Clamp(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

/* A loose leaf on its way from the right page to the left: k 0..1. It bends
 * as the air holds its edge back. */
static void leaf_points(float k, Vector3 out[LEAF_STEPS + 1])
{
    float swing = smooth(k) * PI, bend = 1.1f * sinf(k * PI);
    Vector3 p = { 0, 0.001f, 0 };
    out[0] = p;
    for (int i = 0; i < LEAF_STEPS; ++i) {
        float a = Clamp(swing - bend * ((float)i / LEAF_STEPS - 0.25f), 0.01f, PI - 0.01f);
        p.x += cosf(a) * PAGE_W / LEAF_STEPS;
        p.y += sinf(a) * PAGE_W / LEAF_STEPS;
        out[i + 1] = p;
    }
}

/* The same leaves as strips of blocks, one block thick, on the book's own grid. */
static void draw_leaf_blocks(const Tome *t, const TomePose *p, float light)
{
    const Matrix book = book_matrix(p);
    Color *tint = &t->material.maps[MATERIAL_MAP_DIFFUSE].color;
    *tint = ColorLerp(WHITE, (Color){ 190, 255, 180, 255 }, 0.7f * light);
    for (int n = (int)fmaxf(0.0f, p->flutter - LEAVES + 1.0f); n < LEAF_TOTAL && (float)n < p->flutter; ++n) {
        const float k = (p->flutter - (float)n) / LEAVES;
        if (k >= 1.0f) continue;
        Vector3 e[LEAF_STEPS + 1];
        leaf_points(k, e);
        int px = 1000, py = 1000;
        for (int i = 0; i < LEAF_STEPS * 6; ++i) {
            const Vector3 at = Vector3Lerp(e[i / 6], e[i / 6 + 1], (float)(i % 6) / 6.0f);
            const int x = (int)floorf(at.x / CELL), y = (int)floorf(at.y / CELL);
            if (x == px && y == py) continue;
            px = x; py = y;
            DrawMesh(t->leaf.blocks, t->material, MatrixMultiply(MatrixTranslate(((float)x + 0.5f) * CELL, (float)y * CELL + 0.001f, 0), book));
        }
    }
    *tint = WHITE;
}

static void draw_leaves(const Tome *t, const TomePose *p, float light)
{
    if (p->flutter <= 0.0f || p->open < 0.5f) return;
    if (voxel_look()) { draw_leaf_blocks(t, p, light); return; }
    rlPushMatrix();
    rlMultMatrixf(MatrixToFloat(book_matrix(p)));
    rlDisableBackfaceCulling();
    rlBegin(RL_TRIANGLES);
    /* leaf n lifts off when flutter reaches n and lands LEAVES later */
    for (int n = (int)fmaxf(0.0f, p->flutter - LEAVES + 1.0f); n < LEAF_TOTAL && (float)n < p->flutter; ++n) {
        float k = (p->flutter - (float)n) / LEAVES;
        if (k >= 1.0f) continue;
        Vector3 e[LEAF_STEPS + 1];
        leaf_points(k, e);
        for (int i = 0; i < LEAF_STEPS; ++i) {
            float slope = fabsf(e[i + 1].x - e[i].x) / (PAGE_W / LEAF_STEPS);
            Color c = ColorBrightness(ColorLerp(PAPER, (Color){ 190, 235, 180, 255 }, 0.7f * light), -0.45f + 0.3f * slope + 0.3f * light);
            Vector3 a = { e[i].x, e[i].y, -PAGE_H * 0.5f }, b = { e[i].x, e[i].y, PAGE_H * 0.5f };
            Vector3 d = { e[i + 1].x, e[i + 1].y, -PAGE_H * 0.5f }, f = { e[i + 1].x, e[i + 1].y, PAGE_H * 0.5f };
            rlColor4ub(c.r, c.g, c.b, 255);
            rlVertex3f(a.x, a.y, a.z); rlVertex3f(b.x, b.y, b.z); rlVertex3f(f.x, f.y, f.z);
            rlVertex3f(a.x, a.y, a.z); rlVertex3f(f.x, f.y, f.z); rlVertex3f(d.x, d.y, d.z);
        }
    }
    rlEnd();
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    rlPopMatrix();
}

/* ------------------------------------------------------------------ draw */

void tome_draw(const Tome *t, const TomePose *p, float time)
{
    Matrix book = book_matrix(p), cover = cover_matrix(p);
    rlDrawRenderBatchActive();
    DrawMesh(*mesh_of(&t->right), t->material, book);
    DrawMesh(*mesh_of(&t->left), t->material, cover);
    /* the spine turns half as far as the cover */
    Matrix spine = MatrixMultiply(MatrixRotateZ(-(1.0f - p->open) * PI * 0.5f), book);
    if (p->open > 0.0f) spine = MatrixMultiply(MatrixTranslate(0, -(HALF - 0.016f) * p->open, 0), spine);
    DrawMesh(*mesh_of(&t->spine), t->material, spine);

    Matrix eye = eye_matrix(p);
    DrawMesh(*mesh_of(&t->socket), t->material, eye);
    /* it searches in little jumps, like an eye does */
    float step = floorf(time * 1.7f);
    float look_x = 0.012f * sinf(step * 12.9f) * p->eye, look_z = 0.004f * sinf(step * 7.3f) * p->eye;
    if (voxel_look()) { look_x = roundf(look_x / 0.012f) * CELL; look_z = 0.0f; }   /* from block to block */
    DrawMesh(*mesh_of(&t->ball), t->material, MatrixMultiply(MatrixTranslate(look_x, -0.014f * (1.0f - smooth(p->eye)), look_z), eye));
    /* the lids flatten towards their corners as they open */
    float lid = 1.0f - 0.93f * smooth(p->eye);
    if (voxel_look() && p->eye < 0.75f) DrawMesh(p->eye < 0.25f ? t->lid.blocks : t->lid_half.blocks, t->material, eye);
    for (int i = 0; i < 2 && !voxel_look(); ++i) {
        Matrix m = MatrixMultiply(MatrixTranslate(0, 0, EYE_TALL), MatrixMultiply(MatrixScale(1, 1, lid), MatrixTranslate(0, 0.004f, -EYE_TALL)));
        if (i) m = MatrixMultiply(m, MatrixRotateY(PI));
        DrawMesh(t->lid.mesh, t->material, MatrixMultiply(m, eye));
    }
    for (int c = 0; c < TOME_CHAINS; ++c)
        if (p->chain[c] > 0.0f) draw_chain(t, p, c, time);
    draw_leaves(t, p, p->glow);
}

static void glow(const Tome *t, Camera3D cam, Vector3 at, float size, Color c, float strength)
{
    if (strength > 0.0f) DrawBillboard(cam, t->dot, at, size, ColorAlpha(c, Clamp(strength, 0.0f, 1.0f)));
}

void tome_draw_glow(const Tome *t, const TomePose *p, Camera3D cam, float time)
{
    Matrix book = book_matrix(p);
    float flicker = 0.88f + 0.12f * sinf(time * 13.0f);
    if (p->eye > 0.0f && p->open < 0.5f) {
        Vector3 at = Vector3Transform((Vector3){ 0, 0.02f, 0 }, eye_matrix(p));
        glow(t, cam, at, 0.12f, RUNE, 0.5f * p->eye * flicker);
        glow(t, cam, at, 0.55f, RUNE, 0.35f * p->eye * flicker);
    }
    if (p->strain > 0.0f)   /* the links run hot where they bite */
        for (int c = 0; c < TOME_CHAINS; ++c)
            for (int i = 0; p->chain[c] > 0.0f && i < tome_chain_links(c); ++i)
                glow(t, cam, tome_link_position(p, c, i), 0.07f, RUNE, 0.4f * p->strain * (0.6f + 0.4f * sinf(time * 9.0f + (float)i * 0.9f)));
    if (p->glow <= 0.0f || p->open < 0.3f) return;

    /* the writing burns on both pages, row after row */
    rlPushMatrix();
    rlMultMatrixf(MatrixToFloat(book));
    rlDisableBackfaceCulling();
    rlBegin(RL_TRIANGLES);
    for (int side = 0; side < 2; ++side)
        for (int row = 0; row < 11; ++row)
            for (int k = 0; k < 9; ++k) {
                float x = 0.036f + (float)k * 0.021f, z = -PAGE_H * 0.5f + 0.034f + (float)row * 0.027f;
                if (side == 0) x = -x - 0.014f;
                unsigned h = (unsigned)(row * 31 + k * 17 + side * 7);
                float on = p->glow * (0.55f + 0.45f * sinf(time * 3.0f + (float)row * 0.8f + (float)k * 0.35f));
                float w = 0.004f + 0.003f * (float)(h % 4), tall = 0.012f;
                rlColor4ub(RUNE.r, RUNE.g, RUNE.b, (unsigned char)(200.0f * on));
                rlVertex3f(x, 0.004f, z); rlVertex3f(x, 0.004f, z + tall); rlVertex3f(x + w, 0.004f, z + (h & 1 ? tall : 0.0f));
                rlVertex3f(x + w, 0.004f, z + tall * 0.5f); rlVertex3f(x, 0.004f, z + tall * 0.3f); rlVertex3f(x + w + 0.003f, 0.004f, z + tall);
            }
    rlEnd();
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    rlPopMatrix();
    glow(t, cam, Vector3Transform((Vector3){ 0, 0.05f, 0 }, book), 0.9f, RUNE, 0.5f * p->glow * flicker);
    glow(t, cam, Vector3Transform((Vector3){ 0, 0.03f, 0 }, book), 0.35f, (Color){ 220, 255, 220, 255 }, 0.55f * p->glow);
}
