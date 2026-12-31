#include "cascade_render.h"
#include "shader.h"
#include "world_render.h"
#include "../world/cascade.h"
#include "../world/world.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>
#include <string.h>

/* The cascades (world/cascade.h), drawn as blocks. Render only: plain float
 * math on the cascade's numbers, details from its seed.
 *
 * Each cascade fills a block grid (VOX metres) in its own frame: s uphill,
 * t across, y up. The channel's bed and walls are the real ground turned into
 * stone blocks, so the steps are the terrain's own; every step gets a sill of
 * boulders. Then the water is poured in, doing what water does:
 *   - a pool fills its basin up to the lip it spills over, and no higher;
 *   - water leaves a lip only through the gaps between the sill stones, at
 *     the speed of a shallow overflow, and falls on a ballistic arc;
 *   - where the arc meets the step below it runs down the face, never uphill
 *     and never through stone, until it plunges into the pool below;
 *   - where it lands the pool boils white and throws up a little spray.
 * The shader makes each water block flicker, racing down the falls and
 * drifting slowly on the pools.
 *
 * Water vertex colour: r = foam, g = flow (0 still .. 1 falling), b = spray. */

#define VOX       (1.0f / 6.0f)
#define GRAVITY   9.81f
#define LIP_SPEED 1.1f    /* m/s: the overflow of a sill a hand's breadth deep */

static const char *FALLS_VS =
    "#version 330\n"
    "in vec3 vertexPosition;\n"
    "in vec3 vertexNormal;\n"
    "in vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "out vec3 fragPos;\n"
    "out vec3 fragNormal;\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "    fragPos = vertexPosition;\n"
    "    fragNormal = vertexNormal;\n"
    "    fragColor = vertexColor;\n"
    "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
    "}\n";

static const char *FALLS_FS =
    "#version 330\n"
    "in vec3 fragPos;\n"
    "in vec3 fragNormal;\n"
    "in vec4 fragColor;\n"
    "uniform float time;\n"
    "uniform vec3 viewPos;\n"
    "uniform vec3 fogColor;\n"
    "uniform float fogStart;\n"
    "uniform float fogEnd;\n"
    "out vec4 finalColor;\n"
    "float hash(vec3 p) { return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453); }\n"
    WORLD_FOG_GLSL
    DAYLIGHT_GLSL
    "void main() {\n"
    "    float foam = fragColor.r, flow = fragColor.g, spray = fragColor.b;\n"
    "    /* the block this face belongs to (world-space quarter metres) */\n"
    "    vec3 cell = floor((fragPos - fragNormal * 0.02) * 6.0);\n"
    "    float fall = hash(vec3(cell.x, cell.y + floor(time * 10.0), cell.z));\n"
    "    float still = hash(cell + vec3(0.0, 0.0, floor(time * 1.2 + hash(cell) * 4.0)));\n"
    "    float n = mix(still, fall, flow);\n"
    "    vec3 deep  = vec3(0.045, 0.07, 0.075);\n"
    "    vec3 blue  = vec3(0.19, 0.28, 0.29);\n"
    "    vec3 white = vec3(0.78, 0.83, 0.82);\n"
    "    float w = clamp(foam * 0.8 + step(0.7 - foam * 0.4 - flow * 0.15, n) * (0.03 + 0.75 * flow), 0.0, 1.0);\n"
    "    vec3 c = mix(mix(deep, blue, flow * 0.55 + n * (0.08 + 0.15 * flow)), white, w);\n"
    "    float side = abs(fragNormal.y) > 0.5 ? (fragNormal.y > 0.0 ? 1.0 : 0.55) : 0.78;\n"
    "    c = dayLit(c * side, 1.0);\n"
    "    float a = mix(0.82, 0.97, max(w, flow * 0.6));\n"
    "    if (spray > 0.5) a = 0.5 + 0.4 * step(0.5, hash(cell + floor(time * 6.0)));\n"
    "    float d = length(viewPos - fragPos);\n"
    "    float fog = worldFog(d);\n"
    "    fog = fog * fog * (3.0 - 2.0 * fog);\n"
    "    finalColor = vec4(mix(c, fogColor, fog), a);\n"
    "}\n";

Shader cascade_render_shader(void)
{
    Shader s = shader_load(FALLS_VS, FALLS_FS);
    float start = WORLD_RENDER_FOG_START, end = WORLD_RENDER_FOG_END;
    SetShaderValue(s, GetShaderLocation(s, "fogStart"), &start, SHADER_UNIFORM_FLOAT);
    SetShaderValue(s, GetShaderLocation(s, "fogEnd"), &end, SHADER_UNIFORM_FLOAT);
    return s;
}

void cascade_render_frame(Shader s, Camera3D cam, float time)
{
    float view[3] = { cam.position.x, cam.position.y, cam.position.z };
    SetShaderValue(s, GetShaderLocation(s, "viewPos"), view, SHADER_UNIFORM_VEC3);
    SetShaderValue(s, GetShaderLocation(s, "time"), &time, SHADER_UNIFORM_FLOAT);
}

/* ------------------------------------------------------------ builders */

typedef struct Builder {
    Mesh m;
    int  cap, v;
} Builder;

static void grow(Builder *b, int tris)
{
    if (b->v + tris * 3 <= b->cap) return;
    int cap = b->cap ? b->cap * 2 : 6144;
    while (cap < b->v + tris * 3) cap *= 2;
    b->m.vertices  = realloc(b->m.vertices,  (size_t)cap * 3 * sizeof(float));
    b->m.normals   = realloc(b->m.normals,   (size_t)cap * 3 * sizeof(float));
    b->m.texcoords = realloc(b->m.texcoords, (size_t)cap * 2 * sizeof(float));
    b->m.colors    = realloc(b->m.colors,    (size_t)cap * 4);
    b->cap = cap;
}

static void put(Builder *b, Vector3 p, Vector3 n, Color c)
{
    int i = b->v++;
    b->m.vertices[i * 3 + 0] = p.x;
    b->m.vertices[i * 3 + 1] = p.y;
    b->m.vertices[i * 3 + 2] = p.z;
    b->m.normals[i * 3 + 0] = n.x;
    b->m.normals[i * 3 + 1] = n.y;
    b->m.normals[i * 3 + 2] = n.z;
    b->m.texcoords[i * 2 + 0] = p.x;
    b->m.texcoords[i * 2 + 1] = p.z;
    b->m.colors[i * 4 + 0] = c.r;
    b->m.colors[i * 4 + 1] = c.g;
    b->m.colors[i * 4 + 2] = c.b;
    b->m.colors[i * 4 + 3] = c.a;
}

static Mesh finish(Builder *b, bool *has)
{
    *has = b->v > 0;
    if (!*has) return (Mesh){ 0 };
    b->m.vertexCount = b->v;
    b->m.triangleCount = b->v / 3;
    return b->m;
}

typedef struct Dice { u32 s; } Dice;
static float roll(Dice *d)
{
    d->s ^= d->s << 13; d->s ^= d->s >> 17; d->s ^= d->s << 5;
    return (float)(d->s & 0xFFFFFF) / 16777216.0f;
}
static float between(Dice *d, float a, float b) { return a + (b - a) * roll(d); }
static u32 cell_hash(int a, int b, int c)
{
    u32 h = (u32)a * 73856093u ^ (u32)b * 19349663u ^ (u32)c * 83492791u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return h;
}
static u8 c8(float v) { return (u8)Clamp(v, 0.0f, 255.0f); }
static float ff(fx v) { return fx_to_float(v); }

/* ---------------------------------------------------------------- grid */

enum { AIR = 0, ROCK, MOSS_ROCK, WATER, FALL, FOAM, SPRAY };

typedef struct Grid {
    int   ns, nt, ny;
    float s0, t0, y0;          /* the corner of cell (0, 0, 0) */
    float x, z, ux, uz;        /* the cascade's frame */
    u8   *cell;
    int  *top;                 /* per column: the ground's top block, -1 outside the cut */
} Grid;

static bool inside(const Grid *g, int i, int j, int k)
{
    return i >= 0 && j >= 0 && k >= 0 && i < g->ns && j < g->nt && k < g->ny;
}
static u8 get(const Grid *g, int i, int j, int k)
{
    return inside(g, i, j, k) ? g->cell[((size_t)k * g->nt + j) * g->ns + i] : AIR;
}
static void set(Grid *g, int i, int j, int k, u8 v)
{
    if (inside(g, i, j, k)) g->cell[((size_t)k * g->nt + j) * g->ns + i] = v;
}
static int column_top_k(const Grid *g, int i, int j)
{
    if (i < 0 || j < 0 || i >= g->ns || j >= g->nt) return -1;
    return g->top[j * g->ns + i];
}
static int si(const Grid *g, float s) { return (int)floorf((s - g->s0) / VOX); }
static int tj(const Grid *g, float t) { return (int)floorf((t - g->t0) / VOX); }
static int yk(const Grid *g, float y) { return (int)floorf((y - g->y0) / VOX); }
static float cs_of(const Grid *g, int i) { return g->s0 + ((float)i + 0.5f) * VOX; }
static float ct_of(const Grid *g, int j) { return g->t0 + ((float)j + 0.5f) * VOX; }
static bool solid(u8 c) { return c == ROCK || c == MOSS_ROCK; }
static bool wet(u8 c) { return c >= WATER && c <= FOAM; }

static Vector3 world_at(const Grid *g, float s, float t, float y)
{
    return (Vector3){ g->x + s * g->ux + t * g->uz, y, g->z + s * g->uz - t * g->ux };
}

/* The highest stone in a column, as a height (its top face). */
static float stone_top(const Grid *g, int i, int j)
{
    for (int k = g->ny - 1; k >= 0; --k)
        if (solid(get(g, i, j, k))) return g->y0 + (float)(k + 1) * VOX;
    return g->y0;
}

/* Stone blocks in a lumpy ellipsoid (centre and radii in the cascade frame). */
static void stone(Grid *g, Dice *d, float s, float t, float y, float rs, float rt, float ry)
{
    float bump = between(d, 0.0f, 6.0f);
    for (int k = yk(g, y - ry); k <= yk(g, y + ry); ++k)
        for (int j = tj(g, t - rt); j <= tj(g, t + rt); ++j)
            for (int i = si(g, s - rs); i <= si(g, s + rs); ++i) {
                float cs = cs_of(g, i), ct = ct_of(g, j), cy = g->y0 + ((float)k + 0.5f) * VOX;
                float ds = (cs - s) / rs, dt = (ct - t) / rt, dy = (cy - y) / ry;
                float r = 1.0f + 0.14f * sinf(cs * 3.1f + bump) * sinf(ct * 2.7f + cy * 1.9f + bump);
                if (dy > 0.55f) dy = 0.55f + (dy - 0.55f) * 1.8f;   /* worn flat on top */
                if (ds * ds + dt * dt + dy * dy < r * r) set(g, i, j, k, ROCK);
            }
}

/* Water goes into an empty cell only: it never passes through stone. */
static void pour(Grid *g, int i, int j, int k, u8 kind)
{
    if (!inside(g, i, j, k)) return;
    u8 c = get(g, i, j, k);
    if (solid(c)) return;
    if (c == AIR || kind == FOAM || (kind == FALL && c == WATER)) set(g, i, j, k, kind);
}

/* ---------------------------------------------------------- the cascade */

typedef struct Plunge { float s, t, w, y; } Plunge;

static void fill(Grid *g, u64 seed, const Cascade *c, Dice *d)
{
    float hw = ff(c->half_width);
    float wall = hw + ff(CASCADE_BANK) + 0.5f;

    /* The ground of the channel and its walls as blocks. A column's top
     * block covers the highest of its corners, so the smooth ground stays
     * hidden under the stone. */
    float *corner = malloc((size_t)(g->ns + 1) * (g->nt + 1) * sizeof(float));
    if (!corner) return;
    for (int j = 0; j <= g->nt; ++j)
        for (int i = 0; i <= g->ns; ++i) {
            Vector3 p = world_at(g, g->s0 + (float)i * VOX, g->t0 + (float)j * VOX, 0.0f);
            corner[j * (g->ns + 1) + i] = world_render_height(seed, p.x, p.z);
        }
    for (int j = 0; j < g->nt; ++j)
        for (int i = 0; i < g->ns; ++i) {
            g->top[j * g->ns + i] = -1;
            float t = ct_of(g, j), s = cs_of(g, i);
            /* a ragged edge, so the stone does not end in a straight line */
            float rag = (float)(cell_hash(i / 4, j / 4, 7) & 3u) * 0.25f + (float)(cell_hash(i, j, 9) & 1u) * VOX;
            if (fabsf(t) > wall - rag || s < -0.5f || s > ff(c->length) + 3.0f - rag) continue;
            float h = fmaxf(fmaxf(corner[j * (g->ns + 1) + i], corner[j * (g->ns + 1) + i + 1]),
                            fmaxf(corner[(j + 1) * (g->ns + 1) + i], corner[(j + 1) * (g->ns + 1) + i + 1]));
            int kt = (int)ceilf((h - g->y0) / VOX) - 1;
            if (kt >= g->ny) kt = g->ny - 1;
            g->top[j * g->ns + i] = kt;
            for (int k = 0; k <= kt; ++k) set(g, i, j, k, ROCK);
        }
    free(corner);

    /* The bed under the water. A riser of the ground is a smooth ramp; in
     * stone it breaks into ledges about half a metre high, each tread level
     * with the top of its ledge. A pool's basin is at least two blocks deep. */
    for (u32 step = 1; step <= c->steps; ++step) {
        float lip = ff(c->rise_end[step]), foot = ff(c->rise_start[step]);
        float top = ff(c->level[step]), bot = ff(c->level[step - 1]);
        float run = lip - foot, drop = top - bot;
        int sub = (int)fmaxf(2.0f, roundf(drop / 0.5f));
        float edge_jitter = between(d, 0.0f, 1.0f);
        for (int i = si(g, foot); i <= si(g, lip); ++i) {
            float s = cs_of(g, i);
            if (s <= foot || s > lip) continue;
            for (int j = 0; j < g->nt; ++j) {
                float t = ct_of(g, j);
                if (fabsf(t) > hw + 0.75f || column_top_k(g, i, j) < 0) continue;
                /* the ledges' edges wander a block or so across the channel */
                float wobble = 0.12f * run * sinf(t * 1.7f + edge_jitter * 6.0f + (float)step);
                float frac = Clamp((s - foot + wobble) / run, 0.0f, 1.0f);
                float tread = bot + ceilf(frac * (float)sub) / (float)sub * drop;
                int kt = (int)roundf((tread - g->y0) / VOX) - 1;
                if (kt >= g->ny) kt = g->ny - 1;
                for (int k = 0; k <= kt; ++k) set(g, i, j, k, ROCK);
                if (kt > g->top[j * g->ns + i]) g->top[j * g->ns + i] = kt;
            }
        }
    }
    for (u32 step = 0; step <= c->steps; ++step) {
        float s0 = step == 0 ? 0.5f : ff(c->rise_end[step]) + 0.3f;
        float s1 = step == c->steps ? ff(c->length) + 0.5f : ff(c->rise_start[step + 1]) - 0.1f;
        int floor_k = yk(g, ff(c->level[step]) - 0.45f);
        for (int i = si(g, s0); i <= si(g, s1); ++i)
            for (int j = 0; j < g->nt; ++j) {
                float t = ct_of(g, j);
                if (fabsf(t) > hw - 0.25f + 0.3f * sinf(cs_of(g, i) * 1.3f + (float)step) || column_top_k(g, i, j) < 0) continue;
                for (int k = floor_k; k < g->ny; ++k) set(g, i, j, k, AIR);
                if (g->top[j * g->ns + i] >= floor_k) g->top[j * g->ns + i] = floor_k - 1;
            }
    }

    Plunge plunge[48];
    int plunges = 0;
    for (u32 step = 1; step <= c->steps; ++step) {
        float lip = ff(c->rise_end[step]), foot = ff(c->rise_start[step]);
        float top = ff(c->level[step]), bot = ff(c->level[step - 1]);
        float run = lip - foot;

        /* the sill: boulders across the channel; the water finds the gaps */
        int stones = 3 + (int)(roll(d) * 2.0f);
        float span = 2.0f * hw + 1.0f, slot = span / (float)stones;
        float gaps[6], gap_w[6];
        int gap_count = 0;
        float prev_edge = -1e9f;
        for (int n = 0; n < stones; ++n) {
            float t = -hw - 0.5f + slot * ((float)n + 0.5f) + between(d, -0.08f, 0.08f) * slot;
            float rt = slot * between(d, 0.24f, 0.32f), ry = between(d, 0.40f, 0.6f);
            float rs = between(d, 0.45f, 0.7f);
            stone(g, d, lip - rs * 0.3f, t, top + ry * between(d, 0.2f, 0.45f), rs, rt, ry);
            if (n > 0 && gap_count < 6) {
                gaps[gap_count] = 0.5f * (prev_edge + (t - rt));
                gap_w[gap_count] = fmaxf((t - rt) - prev_edge - 0.1f, VOX * 2.0f);
                ++gap_count;
            }
            prev_edge = t + rt;
        }
        /* a stone or two on the face for the water to break on */
        for (int n = 0; n < 2; ++n)
            stone(g, d, foot + run * between(d, 0.25f, 0.65f), between(d, -hw, hw), bot + run * 0.3f,
                  between(d, 0.3f, 0.45f), between(d, 0.3f, 0.45f), between(d, 0.25f, 0.4f));

        /* the falls: out of each gap on a ballistic arc, then down the face */
        for (int n = 0; n < gap_count; ++n) {
            if (n > 0 && roll(d) < 0.15f) continue;
            float t = gaps[n], width = gap_w[n];
            int j0 = tj(g, t - width * 0.5f), j1 = tj(g, t + width * 0.5f);
            /* per column: the surface, and where and how high it last left the stone */
            float level[64], from_s[64], from_y[64];
            bool alive[64];
            float end_s = foot;
            if (j1 - j0 >= 64) j1 = j0 + 63;
            for (int j = j0; j <= j1; ++j) {
                level[j - j0] = top + VOX; from_s[j - j0] = lip; from_y[j - j0] = top + VOX; alive[j - j0] = true;
            }
            for (int i = si(g, lip); i >= si(g, foot - 1.0f) && i >= 0; --i) {
                float s = cs_of(g, i);
                bool any = false;
                for (int j = j0; j <= j1; ++j) {
                    int q = j - j0;
                    if (!alive[q]) continue;
                    float bed = stone_top(g, i, j);
                    if (bed > level[q] + 0.05f) { alive[q] = false; continue; }   /* water does not climb */
                    float dt = fmaxf(from_s[q] - s, 0.0f) / LIP_SPEED;
                    float arc = from_y[q] - 0.5f * GRAVITY * dt * dt;
                    float rest = bed + VOX * 0.5f;
                    float y = fminf(fmaxf(arc, rest), level[q]);
                    bool landed = y <= rest + 0.001f;
                    if (landed && from_y[q] - y > 0.3f) pour(g, i, j, yk(g, y), FOAM);   /* it lands hard */
                    if (landed) { from_s[q] = s; from_y[q] = y; }                     /* runs on, leaves again at the next edge */
                    float prev = level[q];
                    level[q] = y;
                    if (y < bot + VOX * 0.5f) { alive[q] = false; end_s = fminf(end_s, s); y = bot + VOX * 0.5f; }
                    else any = true;
                    /* the whole height it passed through this block: a falling sheet, no gaps */
                    for (int k = yk(g, y - 0.12f); k <= yk(g, fmaxf(prev, y + 0.1f)); ++k) pour(g, i, j, k, FALL);
                }
                if (!any) break;
            }
            if (plunges < 48) plunge[plunges++] = (Plunge){ end_s, t, width, bot };
        }

        /* the pool below this fall fills its basin to the brim of its own lip */
        if (step > 1) {
            float s0 = ff(c->rise_end[step - 1]) - 0.6f, s1 = foot + 0.6f;
            for (int i = si(g, s0); i <= si(g, s1); ++i)
                for (int j = 0; j < g->nt; ++j)
                    if (column_top_k(g, i, j) >= 0)
                        for (int k = 0; k < yk(g, bot); ++k) pour(g, i, j, k, WATER);
        }
    }
    /* the top pool, brimming from the spring */
    {
        float s0 = ff(c->rise_end[c->steps]) - 0.6f, s1 = ff(c->length) + 1.0f, lvl = ff(c->level[c->steps]);
        for (int i = si(g, s0); i <= si(g, s1); ++i)
            for (int j = 0; j < g->nt; ++j)
                for (int k = 0; k < yk(g, lvl); ++k)
                    if (column_top_k(g, i, j) >= 0) pour(g, i, j, k, WATER);
        if (plunges < 48) plunge[plunges++] = (Plunge){ ff(c->length) + 0.3f, 0.0f, 0.5f, lvl };
    }
    /* white water where each fall lands, spray above it */
    for (int p = 0; p < plunges; ++p) {
        const Plunge *q = &plunge[p];
        float r = q->w * 0.7f + 0.45f;
        int ks = yk(g, q->y) - 1;
        for (int j = tj(g, q->t - r * 1.6f); j <= tj(g, q->t + r * 1.6f); ++j)
            for (int i = si(g, q->s - r * 1.8f); i <= si(g, q->s + r); ++i) {
                float ds = cs_of(g, i) - q->s, dtt = ct_of(g, j) - q->t;
                float dist = sqrtf(ds * ds + dtt * dtt);
                float chance = 1.0f - dist / (r * 1.7f);
                if (chance <= 0.0f || roll(d) > chance * 1.4f) continue;
                for (int k = ks - 1; k <= ks; ++k)
                    if (wet(get(g, i, j, k))) set(g, i, j, k, FOAM);
                if (dist < r * 0.8f && roll(d) < 0.3f && wet(get(g, i, j, ks))) pour(g, i, j, ks + 1 + (int)(roll(d) * 2.5f), SPRAY);
            }
    }

    /* moss on stone the water does not reach */
    for (int k = 0; k + 1 < g->ny; ++k)
        for (int j = 0; j < g->nt; ++j)
            for (int i = 0; i < g->ns; ++i) {
                if (get(g, i, j, k) != ROCK || get(g, i, j, k + 1) != AIR) continue;
                bool damp = false;
                for (int dj = -1; dj <= 1 && !damp; ++dj)
                    for (int di = -1; di <= 1 && !damp; ++di)
                        for (int dk = 0; dk <= 2 && !damp; ++dk)
                            damp = wet(get(g, i + di, j + dj, k + dk)) || get(g, i + di, j + dj, k + dk) == FALL;
                if (!damp && (cell_hash(i, j, k) & 7u) < 6u) set(g, i, j, k, MOSS_ROCK);
            }
}

/* ---------------------------------------------------------------- mesh */

/* How high a stone block really reaches, in blocks: a dry top block is a
 * slab worn down a little, in patches, so the stone does not read as a grid. */
static float slab_top(const Grid *g, int i, int j, int k)
{
    if (!solid(get(g, i, j, k)) || get(g, i, j, k + 1) != AIR) return 1.0f;
    for (int dj = -1; dj <= 1; ++dj)
        for (int di = -1; di <= 1; ++di)
            if (get(g, i + di, j + dj, k + 1) >= WATER || get(g, i + di, j + dj, k) >= WATER) return 1.0f;
    u32 h = cell_hash(i / 2, j / 2, k), e = cell_hash(i, j, k);
    return 1.0f - 0.18f * (float)(h & 3u) - 0.1f * (float)((e >> 5) & 1u);
}

static const int DIRS[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };

/* One face of block (i, j, k) toward DIRS[dir] (s, t, y order). */
static void face(Builder *b, const Grid *g, int i, int j, int k, int dir, float lo, float hi, Color col)
{
    static const float F[6][4][3] = {
        { { 1, 0, 0 }, { 1, 1, 0 }, { 1, 1, 1 }, { 1, 0, 1 } },
        { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 1 }, { 0, 1, 0 } },
        { { 0, 1, 0 }, { 0, 1, 1 }, { 1, 1, 1 }, { 1, 1, 0 } },
        { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 1 }, { 0, 0, 1 } },
        { { 0, 0, 1 }, { 1, 0, 1 }, { 1, 1, 1 }, { 0, 1, 1 } },
        { { 0, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 }, { 1, 0, 0 } },
    };
    Vector3 p[4];
    for (int v = 0; v < 4; ++v)
        p[v] = world_at(g, g->s0 + ((float)i + F[dir][v][0]) * VOX, g->t0 + ((float)j + F[dir][v][1]) * VOX,
                        g->y0 + ((float)k + (F[dir][v][2] > 0.5f ? hi : lo)) * VOX);
    Vector3 out = Vector3Subtract(world_at(g, (float)DIRS[dir][0], (float)DIRS[dir][1], (float)DIRS[dir][2]),
                                  world_at(g, 0.0f, 0.0f, 0.0f));
    Vector3 n = Vector3Normalize(out);
    Vector3 tri = Vector3CrossProduct(Vector3Subtract(p[1], p[0]), Vector3Subtract(p[2], p[0]));
    if (Vector3DotProduct(tri, n) < 0.0f) { Vector3 tmp = p[1]; p[1] = p[3]; p[3] = tmp; }
    grow(b, 2);
    put(b, p[0], n, col); put(b, p[1], n, col); put(b, p[2], n, col);
    put(b, p[0], n, col); put(b, p[2], n, col); put(b, p[3], n, col);
}

static void mesh_grid(const Grid *g, Builder *rocks, Builder *water)
{
    for (int k = 0; k < g->ny; ++k)
        for (int j = 0; j < g->nt; ++j)
            for (int i = 0; i < g->ns; ++i) {
                u8 c = get(g, i, j, k);
                if (c == AIR) continue;
                u32 h = cell_hash(i, j, k);
                int own_top = column_top_k(g, i, j);
                for (int dir = 0; dir < 6; ++dir) {
                    int ni = i + DIRS[dir][0], nj = j + DIRS[dir][1], nk = k + DIRS[dir][2];
                    u8 nb = get(g, ni, nj, nk);
                    if (solid(c)) {
                        float hi = slab_top(g, i, j, k), lo = 0.0f;
                        if (dir == 5) continue;
                        if (solid(nb)) {
                            /* two dry tops of different height: the step between them */
                            if (dir == 4) continue;
                            float nh = slab_top(g, ni, nj, nk);
                            if (nh >= hi - 1e-4f) continue;
                            lo = nh;
                        }
                        /* beside the cut the real ground carries on: show only the top rim */
                        if (dir < 4 && column_top_k(g, ni, nj) < 0 && k < own_top) continue;
                        /* stone in beds: each layer a little different, patches within it */
                        int wy = (int)floorf((g->y0 + (float)k * VOX) / VOX);
                        u32 bed = cell_hash(0, wy / 2, 11), patch = cell_hash(i / 3, j / 3, wy / 2);
                        float tone = (float)(bed & 15u) * 0.9f - 7.0f + (float)(patch & 7u) - 3.5f + (float)(h & 3u) - 1.5f;
                        float warm = (float)((bed >> 4) & 3u) * 1.5f;
                        Color col = { c8(82 + tone + warm), c8(81 + tone), c8(77 + tone - warm), 255 };
                        if (((h >> 12) & 15u) == 0 && dir != 4) col = (Color){ c8(48 + tone), c8(47 + tone), c8(45 + tone), 255 };  /* a crack */
                        if (c == MOSS_ROCK && dir == 4)
                            col = (Color){ c8(50 + tone), c8(70 + tone * 1.2f), c8(30 + tone * 0.5f), 255 };
                        else if (c == MOSS_ROCK && (((h >> 8) & 3u) == 0 || (dir < 4 && ((h >> 10) & 1u))))
                            col = (Color){ c8(58 + tone), c8(68 + tone), 44, 255 };
                        if (wet(nb) || nb == FALL || wet(get(g, i, j, k + 1)))
                            col = (Color){ c8(38 + tone * 0.6f), c8(42 + tone * 0.6f), c8(40 + tone * 0.6f), 255 };
                        float lit = dir == 4 ? 1.0f : (dir < 2 ? 0.66f : 0.74f) + 0.06f * (float)((h >> 4) & 1u);
                        col = (Color){ c8(col.r * lit), c8(col.g * lit), c8(col.b * lit), 255 };
                        face(rocks, g, i, j, k, dir, lo, hi, col);
                    } else {
                        if (nb != AIR) continue;   /* water shows only toward the air */
                        if (dir == 5 && c == WATER) continue;
                        float foam = (c == FOAM || c == SPRAY) ? 1.0f : 0.0f;
                        float flow = c == FALL ? 1.0f : c == SPRAY ? 0.6f : 0.0f;
                        if (c == FALL && (h & 3u) == 0) foam = 0.45f;
                        Color col = { c8(foam * 255.0f), c8(flow * 255.0f), (u8)(c == SPRAY ? 255 : 0), 255 };
                        face(water, g, i, j, k, dir, 0.0f, 1.0f, col);
                    }
                }
            }
}

static void build_cascade(u64 seed, Builder *water, Builder *rocks, const Cascade *c)
{
    Grid g = { 0 };
    float hw = ff(c->half_width), wall = hw + ff(CASCADE_BANK) + 0.5f;
    g.x = ff(c->x); g.z = ff(c->z); g.ux = ff(c->ux); g.uz = ff(c->uz);
    g.s0 = -1.0f;
    g.t0 = -wall - VOX;
    g.y0 = floorf((ff(c->level[0]) - 1.5f) / VOX) * VOX;
    g.ns = (int)ceilf((ff(c->length) + 3.5f - g.s0) / VOX);
    g.nt = (int)ceilf((2.0f * wall + 2.0f * VOX) / VOX);
    g.ny = (int)ceilf((ff(c->level[c->steps]) + 5.0f - g.y0) / VOX);
    g.cell = calloc((size_t)g.ns * g.nt * g.ny, 1);
    g.top = malloc((size_t)g.ns * g.nt * sizeof(int));
    if (g.cell && g.top) {
        Dice d = { c->seed | 1u };
        fill(&g, seed, c, &d);
        mesh_grid(&g, rocks, water);
    }
    free(g.cell);
    free(g.top);
}

/* ------------------------------------------------------------- brooks */

/* A brook's water in blocks, like the rest. Each block of surface lies at the
 * brook's level where it passes (its bed on the centre line plus a hand of
 * water), rounded to whole blocks, so where the land falls the water steps
 * down: each step a little fall, white where it lands. The tops go to the
 * world's water shader, which carries them downstream; the falling faces and
 * the white water to the cascades'. */
#define BROOK_VOX 6

static void brook_top(Builder *b, float x0, float z0, float x1, float z1, float y, float depth, float fdx, float fdz, float speed)
{
    Color col = { c8(depth * 140.0f), c8(127.5f + fdx * 127.0f), c8(127.5f + fdz * 127.0f), c8(speed * 255.0f) };
    Vector3 n = { 0, 1, 0 };
    grow(b, 2);
    put(b, (Vector3){ x0, y, z0 }, n, col); put(b, (Vector3){ x0, y, z1 }, n, col); put(b, (Vector3){ x1, y, z0 }, n, col);
    put(b, (Vector3){ x1, y, z0 }, n, col); put(b, (Vector3){ x0, y, z1 }, n, col); put(b, (Vector3){ x1, y, z1 }, n, col);
}

/* An upright face of a fall from top down to bottom, along the edge (ax, az)-(bx, bz), facing out. */
static void brook_fall(Builder *b, float ax, float az, float bx, float bz, float top, float bottom, Vector3 out, float foam)
{
    Color col = { c8(foam * 255.0f), 255, 0, 255 };
    Vector3 p0 = { ax, bottom, az }, p1 = { bx, bottom, bz }, p2 = { bx, top, bz }, p3 = { ax, top, az };
    Vector3 tri = Vector3CrossProduct(Vector3Subtract(p1, p0), Vector3Subtract(p2, p0));
    if (Vector3DotProduct(tri, out) < 0.0f) { Vector3 t = p1; p1 = p3; p3 = t; }
    grow(b, 2);
    put(b, p0, out, col); put(b, p1, out, col); put(b, p2, out, col);
    put(b, p0, out, col); put(b, p2, out, col); put(b, p3, out, col);
}

static void brook_build(u64 seed, i32 cx, i32 cz, Builder *falls, Builder *tops)
{
    const int n = WORLD_CHUNK_METRES * BROOK_VOX;
    const float bs = 1.0f / (float)BROOK_VOX;
    const float x0 = (float)(cx * WORLD_CHUNK_METRES), z0 = (float)(cz * WORLD_CHUNK_METRES);
    if (!world_brook_in_rect(seed, FX_INT(cx * WORLD_CHUNK_METRES), FX_INT(cz * WORLD_CHUNK_METRES),
                             FX_INT((cx + 1) * WORLD_CHUNK_METRES), FX_INT((cz + 1) * WORLD_CHUNK_METRES))) return;

    /* which metre squares a brook bed touches at all */
    const int m = WORLD_CHUNK_METRES + 1;
    bool near[(WORLD_CHUNK_METRES + 1) * (WORLD_CHUNK_METRES + 1)];
    bool any = false;
    for (int j = 0; j < m; ++j)
        for (int i = 0; i < m; ++i) {
            BrookSample b = world_brook(seed, FX_INT(cx * WORLD_CHUNK_METRES + i), FX_INT(cz * WORLD_CHUNK_METRES + j));
            near[j * m + i] = b.strength > FX_RATIO(1, 10) && b.dist < WORLD_BROOK_HALF_WIDTH + FX_INT(2);
            any |= near[j * m + i];
        }
    if (!any) return;

    float *top = malloc((size_t)n * n * sizeof(float));
    float *ground = malloc((size_t)n * n * sizeof(float));
    float *dir = malloc((size_t)n * n * 2 * sizeof(float));
    if (!top || !ground || !dir) { free(top); free(ground); free(dir); return; }
    for (int k = 0; k < n * n; ++k) top[k] = -1e9f;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            int mi = i / BROOK_VOX, mj = j / BROOK_VOX;
            if (!near[mj * m + mi] && !near[mj * m + mi + 1] && !near[(mj + 1) * m + mi] && !near[(mj + 1) * m + mi + 1]) continue;
            float x = x0 + ((float)i + 0.5f) * bs, z = z0 + ((float)j + 0.5f) * bs;
            BrookSample b = world_brook(seed, (fx)lroundf(x * FX_ONE), (fx)lroundf(z * FX_ONE));
            if (b.strength <= FX_RATIO(1, 10) || b.dist > WORLD_BROOK_HALF_WIDTH + FX_ONE) continue;
            float level = ff(world_height(seed, b.cx, b.cz)) + ff(fx_mul(WORLD_BROOK_WATER_DEPTH, b.strength));
            float g = world_render_height(seed, x, z);
            float q = floorf(level * (float)BROOK_VOX + 0.5f) / (float)BROOK_VOX;
            if (q <= g + 0.03f) continue;
            top[j * n + i] = q;
            ground[j * n + i] = g;
            dir[(j * n + i) * 2 + 0] = ff(b.dx);
            dir[(j * n + i) * 2 + 1] = ff(b.dz);
        }

    static const int NB[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            float t = top[j * n + i];
            if (t < -1e8f) continue;
            float xa = x0 + (float)i * bs, za = z0 + (float)j * bs;
            float dx = dir[(j * n + i) * 2], dz = dir[(j * n + i) * 2 + 1];
            /* downhill along the brook: toward the lower water a few blocks on */
            int si = (int)lroundf(dx * 3.0f), sj = (int)lroundf(dz * 3.0f);
            float ahead = -1e9f, behind = -1e9f;
            if (i + si >= 0 && i + si < n && j + sj >= 0 && j + sj < n) ahead = top[(j + sj) * n + i + si];
            if (i - si >= 0 && i - si < n && j - sj >= 0 && j - sj < n) behind = top[(j - sj) * n + i - si];
            if (ahead > -1e8f && behind > -1e8f && ahead > behind) { dx = -dx; dz = -dz; }
            else if (ahead < -1e8f && behind > -1e8f && behind < t) { dx = -dx; dz = -dz; }

            /* steps down to a neighbour: an upright sheet of falling water */
            bool landing = false;
            for (int k = 0; k < 4; ++k) {
                int ni = i + NB[k][0], nj = j + NB[k][1];
                if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
                float nt = top[nj * n + ni];
                if (nt > t + 1.5f * bs) landing = true;    /* a real fall comes down onto this block */
                if (nt < -1e8f || nt > t - 0.5f * bs) continue;
                float ex0, ez0, ex1, ez1;
                if (k == 0)      { ex0 = xa + bs; ez0 = za; ex1 = xa + bs; ez1 = za + bs; }
                else if (k == 1) { ex0 = xa;      ez0 = za; ex1 = xa;      ez1 = za + bs; }
                else if (k == 2) { ex0 = xa; ez0 = za + bs; ex1 = xa + bs; ez1 = za + bs; }
                else             { ex0 = xa; ez0 = za;      ex1 = xa + bs; ez1 = za; }
                Vector3 out = { (float)NB[k][0], 0, (float)NB[k][1] };
                if (t - nt > 1.5f * bs)   /* a drop worth the name: falling white water */
                    brook_fall(falls, ex0, ez0, ex1, ez1, t, nt, out, (cell_hash(i, j, k) & 3u) == 0 ? 0.6f : 0.0f);
                else {                    /* a riffle: the water just steps down, smooth */
                    float depth = 0.22f + (t - ground[j * n + i]) * 0.8f;
                    Color col = { c8(depth * 140.0f), c8(127.5f + dx * 127.0f), c8(127.5f + dz * 127.0f), c8(0.8f * 255.0f) };
                    Vector3 p0 = { ex0, nt, ez0 }, p1 = { ex1, nt, ez1 }, p2 = { ex1, t, ez1 }, p3 = { ex0, t, ez0 };
                    Vector3 tri = Vector3CrossProduct(Vector3Subtract(p1, p0), Vector3Subtract(p2, p0));
                    if (Vector3DotProduct(tri, out) < 0.0f) { Vector3 q = p1; p1 = p3; p3 = q; }
                    grow(tops, 2);
                    put(tops, p0, out, col); put(tops, p1, out, col); put(tops, p2, out, col);
                    put(tops, p0, out, col); put(tops, p2, out, col); put(tops, p3, out, col);
                }
            }
            if (landing && (cell_hash(i, j, 7) & 1u)) {
                /* white water where a fall lands: a foam block in the falls' style */
                Color col = { 255, 0, 0, 255 };
                Vector3 up = { 0, 1, 0 };
                float y = t + 0.01f;
                grow(falls, 2);
                put(falls, (Vector3){ xa, y, za }, up, col); put(falls, (Vector3){ xa, y, za + bs }, up, col); put(falls, (Vector3){ xa + bs, y, za }, up, col);
                put(falls, (Vector3){ xa + bs, y, za }, up, col); put(falls, (Vector3){ xa, y, za + bs }, up, col); put(falls, (Vector3){ xa + bs, y, za + bs }, up, col);
            }
            /* the river shader foams its shallow shore: a brook is all shore,
             * so it is told the water is a little deeper than it is */
            brook_top(tops, xa, za, xa + bs, za + bs, t, 0.22f + (t - ground[j * n + i]) * 0.8f, dx, dz, 0.55f);
        }
    free(top);
    free(ground);
    free(dir);
}

void cascade_render_build(u64 seed, i32 cx, i32 cz, Mesh *water, bool *has_water, Mesh *rocks, bool *has_rocks,
                          Mesh *brook, bool *has_brook)
{
    Builder bw = { 0 }, br = { 0 }, bb = { 0 };
    brook_build(seed, cx, cz, &bw, &bb);
    *brook = finish(&bb, has_brook);
    Cascade list[CASCADE_MAX_NEAR];
    fx half = FX_INT(WORLD_CHUNK_METRES / 2);
    u32 n = world_cascades_near(seed, FX_INT(cx * WORLD_CHUNK_METRES) + half, FX_INT(cz * WORLD_CHUNK_METRES) + half,
                                FX_INT(24), list, CASCADE_MAX_NEAR);
    for (u32 i = 0; i < n; ++i) {
        /* each cascade is drawn once, by the chunk holding its foot */
        if (world_chunk_coord(list[i].x) != cx || world_chunk_coord(list[i].z) != cz) continue;
        build_cascade(seed, &bw, &br, &list[i]);
    }
    *water = finish(&bw, has_water);
    *rocks = finish(&br, has_rocks);
}

bool cascade_render_any_near(u64 seed, i32 cx, i32 cz)
{
    Cascade list[CASCADE_MAX_NEAR];
    fx half = FX_INT(WORLD_CHUNK_METRES / 2);
    if (world_cascades_near(seed, FX_INT(cx * WORLD_CHUNK_METRES) + half, FX_INT(cz * WORLD_CHUNK_METRES) + half,
                            FX_INT(24), list, CASCADE_MAX_NEAR) > 0) return true;
    /* brooks too: their beds are narrower than the coarse grid */
    return world_brook_in_rect(seed, FX_INT(cx * WORLD_CHUNK_METRES), FX_INT(cz * WORLD_CHUNK_METRES),
                               FX_INT((cx + 1) * WORLD_CHUNK_METRES), FX_INT((cz + 1) * WORLD_CHUNK_METRES));
}
