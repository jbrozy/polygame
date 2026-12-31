/* view_bench.c - see view_bench.h. The counts come from OpenGL itself: the
 * driver's draw functions are wrapped, so nothing in the renderer has to
 * keep books. Desktop only (a browser gives no access to them). */
#include "view_bench.h"
#include "world_render.h"
#include "../world/highlands.h"
#include "../world/sites.h"

#include <math.h>
#include <raylib.h>
#include <stdio.h>
#include <stdlib.h>

#define BENCH_WIDTH  1280
#define BENCH_HEIGHT 720
#define BENCH_TURNS  8       /* directions looked in at each place */
#define BENCH_FRAMES 5       /* frames a direction; the median counts */
#define BENCH_FILL   4000    /* frames to wait for the view to be built */

typedef struct Cost { double cpu_ms, gpu_ms, triangles, calls; } Cost;

Vector2 view_bench_settlement(u64 seed)
{
    for (int ring = 1; ring < 24; ++ring)
        for (int dz = -ring; dz <= ring; ++dz)
            for (int dx = -ring; dx <= ring; ++dx) {
                if (abs(dx) != ring && abs(dz) != ring) continue;
                Site s = world_site(seed, dx, dz);
                if (site_is_settlement(&s)) return (Vector2){ fx_to_float(s.x), fx_to_float(s.z) + 3.0f };
            }
    return (Vector2){ 0.0f, 3.0f };
}

#ifndef __EMSCRIPTEN__

#if defined(_WIN32)
#define GL_CALL __stdcall
#else
#define GL_CALL
#endif

/* Raylib's loaded OpenGL functions (external/glad.h). */
extern void (GL_CALL *glad_glDrawArrays)(unsigned mode, int first, int count);
extern void (GL_CALL *glad_glDrawElements)(unsigned mode, int count, unsigned type, const void *indices);
extern void (GL_CALL *glad_glDrawArraysInstanced)(unsigned mode, int first, int count, int instances);
extern void (GL_CALL *glad_glDrawElementsInstanced)(unsigned mode, int count, unsigned type, const void *indices, int instances);
extern void (GL_CALL *glad_glGenQueries)(int n, unsigned *ids);
extern void (GL_CALL *glad_glBeginQuery)(unsigned target, unsigned id);
extern void (GL_CALL *glad_glEndQuery)(unsigned target);
extern void (GL_CALL *glad_glGetQueryObjectui64v)(unsigned id, unsigned name, unsigned long long *out);

#define GL_TRIANGLES_    0x0004
#define GL_TIME_ELAPSED_ 0x88BF
#define GL_QUERY_RESULT_ 0x8866

static void (GL_CALL *real_arrays)(unsigned, int, int);
static void (GL_CALL *real_elements)(unsigned, int, unsigned, const void *);
static void (GL_CALL *real_arrays_instanced)(unsigned, int, int, int);
static void (GL_CALL *real_elements_instanced)(unsigned, int, unsigned, const void *, int);
static double   triangles, calls;
static bool     mirror;     /* rivers reflect */
static unsigned timer;

static void count_draw(unsigned mode, double vertices)
{
    calls += 1.0;
    if (mode == GL_TRIANGLES_) triangles += vertices / 3.0;
}
static void GL_CALL count_arrays(unsigned mode, int first, int count)
{
    count_draw(mode, count);
    real_arrays(mode, first, count);
}
static void GL_CALL count_elements(unsigned mode, int count, unsigned type, const void *indices)
{
    count_draw(mode, count);
    real_elements(mode, count, type, indices);
}
static void GL_CALL count_arrays_instanced(unsigned mode, int first, int count, int instances)
{
    count_draw(mode, (double)count * instances);
    real_arrays_instanced(mode, first, count, instances);
}
static void GL_CALL count_elements_instanced(unsigned mode, int count, unsigned type, const void *indices, int instances)
{
    count_draw(mode, (double)count * instances);
    real_elements_instanced(mode, count, type, indices, instances);
}

static void counters_install(void)
{
    real_arrays = glad_glDrawArrays;                       glad_glDrawArrays = count_arrays;
    real_elements = glad_glDrawElements;                   glad_glDrawElements = count_elements;
    real_arrays_instanced = glad_glDrawArraysInstanced;    glad_glDrawArraysInstanced = count_arrays_instanced;
    real_elements_instanced = glad_glDrawElementsInstanced; glad_glDrawElementsInstanced = count_elements_instanced;
    glad_glGenQueries(1, &timer);
}

/* Draws the world once and, with 'cost', waits for the GPU to say how long it took. */
static void draw_world(WorldRenderer *wr, u64 seed, Camera3D cam, Cost *cost)
{
    BeginDrawing();
    ClearBackground(BLACK);
    if (cost) glad_glBeginQuery(GL_TIME_ELAPSED_, timer);
    triangles = calls = 0.0;
    double start = GetTime();
    if (mirror && world_render_reflection_wanted(wr, seed, cam)) {
        world_render_draw_reflection(wr, seed, world_render_begin_reflection(wr, cam));
        world_render_end_reflection(wr);
    }
    BeginMode3D(cam);
    world_render_draw(wr, seed, cam);
    world_render_draw_water(wr, seed, cam, (Texture2D){ 0 }, (Vector2){ BENCH_WIDTH, BENCH_HEIGHT });
    if (cost) {
        *cost = (Cost){ (GetTime() - start) * 1000.0, 0.0, triangles, calls };
        glad_glEndQuery(GL_TIME_ELAPSED_);
        unsigned long long ns = 0;
        glad_glGetQueryObjectui64v(timer, GL_QUERY_RESULT_, &ns);
        cost->gpu_ms = (double)ns / 1e6;
    }
    EndMode3D();
    EndDrawing();
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static Camera3D chase_camera(u64 seed, Vector2 at, float yaw)
{
    float ground = world_render_height(seed, at.x, at.y), dx = sinf(yaw), dz = cosf(yaw), back = 6.2f;
    Camera3D cam = { .target = { at.x, ground + 1.6f, at.y }, .up = { 0, 1, 0 }, .fovy = 65.0f, .projection = CAMERA_PERSPECTIVE };
    /* as in the game: a slope behind the mage pulls the camera in */
    for (; back > 1.0f; back -= 0.2f)
        if (ground + 3.4f >= world_render_height(seed, at.x - dx * back, at.y - dz * back) + 0.4f) break;
    cam.position = (Vector3){ at.x - dx * back, ground + 3.4f, at.y - dz * back };
    return cam;
}

/* The nearest spot to the spawn whose mountain range lies between lo and hi. */
static Vector2 find_range(u64 seed, float lo, float hi)
{
    for (int ring = 8; ring < 160; ++ring)
        for (int k = 0; k < ring * 8; ++k) {
            float a = 2.0f * PI * (float)k / (float)(ring * 8);
            Vector2 p = { cosf(a) * (float)ring * 32.0f, sinf(a) * (float)ring * 32.0f };
            float range = fx_to_float(highlands_range(seed, (fx)lroundf(p.x * FX_ONE), (fx)lroundf(p.y * FX_ONE)));
            if (range >= lo && range <= hi) return p;
        }
    return (Vector2){ 0.0f, 3.0f };
}

/* The bank of the river nearest to the spawn. */
static Vector2 find_river(u64 seed)
{
    for (float r = 0.0f; r < 1000.0f; r += 4.0f)
        for (int k = 0; k < 64; ++k) {
            float a = 2.0f * PI * (float)k / 64.0f;
            Vector2 p = { cosf(a) * r, sinf(a) * r };
            float d = fx_to_float(world_river_distance(seed, (fx)lroundf(p.x * FX_ONE), (fx)lroundf(p.y * FX_ONE)));
            if (d > 6.5f && d < 8.5f) return p;
        }
    return (Vector2){ 0.0f, 3.0f };
}

/* One turn on the spot; the mean of the directions' medians. */
static Cost turn(WorldRenderer *wr, u64 seed, Vector2 at)
{
    Cost mean = { 0 };
    for (int d = 0; d < BENCH_TURNS; ++d) {
        Camera3D cam = chase_camera(seed, at, 2.0f * PI * (float)d / BENCH_TURNS);
        for (int f = 0; f < BENCH_FILL; ++f) {
            draw_world(wr, seed, cam, NULL);
            if (world_render_missing(wr, seed, cam) == 0) break;
        }
        Cost c = { 0 };
        double cpu[BENCH_FRAMES], gpu[BENCH_FRAMES];
        draw_world(wr, seed, cam, NULL);
        for (int f = 0; f < BENCH_FRAMES; ++f) {
            draw_world(wr, seed, cam, &c);
            cpu[f] = c.cpu_ms;
            gpu[f] = c.gpu_ms;
        }
        qsort(cpu, BENCH_FRAMES, sizeof cpu[0], cmp_double);
        qsort(gpu, BENCH_FRAMES, sizeof gpu[0], cmp_double);
        mean.cpu_ms += cpu[BENCH_FRAMES / 2] / BENCH_TURNS;
        mean.gpu_ms += gpu[BENCH_FRAMES / 2] / BENCH_TURNS;
        mean.triangles += c.triangles / BENCH_TURNS;
        mean.calls += c.calls / BENCH_TURNS;
    }
    return mean;
}

int view_bench_run(u64 seed, int threads)
{
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(0);
    InitWindow(BENCH_WIDTH, BENCH_HEIGHT, "polygame bench");
    WorldRenderer *wr = world_render_create(threads);
    if (!wr) { CloseWindow(); return 1; }
    counters_install();
    world_render_set_voxels(wr, true);
    const struct { const char *name; Vector2 at; } PLACES[] = {
        { "forest", { 0.0f, 3.0f } },
        { "foothills", find_range(seed, 0.25f, 0.45f) },
        { "mountain", find_range(seed, 0.75f, 1.0f) },
        { "settlement", view_bench_settlement(seed) },
        { "river", find_river(seed) },
    };
    printf("%-11s %-8s %11s %6s %8s %8s\n", "place", "drawn", "triangles", "calls", "cpu ms", "gpu ms");
    for (int p = 0; p < (int)(sizeof PLACES / sizeof PLACES[0]); ++p) {
        static const char *const DRAWN[] = { "all", "culled", "mirror" };   /* mirror: culled, and rivers reflect */
        for (int d = 0; d < 3; ++d) {
            world_render_set_culling(wr, d > 0);
            mirror = d == 2;
            Cost c = turn(wr, seed, PLACES[p].at);
            printf("%-11s %-8s %11.0f %6.0f %8.2f %8.2f\n", PLACES[p].name, DRAWN[d], c.triangles, c.calls, c.cpu_ms, c.gpu_ms);
            fflush(stdout);
        }
    }
    world_render_destroy(wr);
    CloseWindow();
    return 0;
}

#else

int view_bench_run(u64 seed, int threads)
{
    (void)seed; (void)threads;
    printf("--bench-view needs the desktop build\n");
    return 1;
}

#endif
