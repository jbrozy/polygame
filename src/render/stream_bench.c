/* stream_bench.c - flies a camera through the world and times how the
 * chunk streaming behaves: how long the view takes to fill after a cold
 * start, and the frame times while running and sprinting. Render only. */
#include "stream_bench.h"
#include "world_render.h"

#include <raylib.h>
#include <stdio.h>
#include <stdlib.h>

#define BENCH_MAX_FRAMES 4096

static int cmp_float(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

static Camera3D chase_camera(float x, float z, u64 seed)
{
    float ground = world_render_height(seed, x, z);
    Camera3D cam = { 0 };
    cam.target   = (Vector3){ x, ground + 1.6f, z };
    cam.position = (Vector3){ x - 6.2f, ground + 3.4f, z };
    cam.up       = (Vector3){ 0, 1, 0 };
    cam.fovy     = 65.0f;
    cam.projection = CAMERA_PERSPECTIVE;
    return cam;
}

/* Draws the world and returns the main-thread time it spent on chunks. */
static double build_ms(WorldRenderer *wr, u64 seed, Camera3D cam)
{
    world_render_draw(wr, seed, cam);
    return world_render_stream_ms(wr);
}

/* One stretch of the flight: frames at a fixed 60 Hz step, whatever the real frame time. */
static void run_leg(WorldRenderer *wr, u64 seed, const char *name, float *x, float speed, int frames)
{
    static float ms[BENCH_MAX_FRAMES];
    double total = 0.0;
    for (int f = 0; f < frames; ++f) {
        Camera3D cam = chase_camera(*x, 3.0f, seed);
        BeginDrawing();
        ClearBackground(BLACK);
        BeginMode3D(cam);
        ms[f] = (float)build_ms(wr, seed, cam);
        EndMode3D();
        EndDrawing();
        total += ms[f];
        *x += speed / 60.0f;
    }
    qsort(ms, (size_t)frames, sizeof ms[0], cmp_float);
    printf("%-10s %5.1f m/s  chunk work avg %6.2f ms  p50 %6.2f  p99 %6.2f  max %6.2f\n",
           name, speed, total / frames, ms[frames / 2], ms[frames * 99 / 100], ms[frames - 1]);
}

int stream_bench_run(u64 seed, int threads)
{
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(0);
    InitWindow(160, 90, "polygame bench");
    double t_create = GetTime();
    WorldRenderer *wr = world_render_create(threads);
    if (!wr) { CloseWindow(); return 1; }
    printf("renderer create %.1f ms, %s worker threads\n", (GetTime() - t_create) * 1000.0, threads > 0 ? TextFormat("%d", threads) : "auto");

    /* cold start: frames until every chunk in view is built */
    float x = 0.0f;
    double t0 = GetTime(), first = 0.0;
    int frames = 0;
    for (; frames < 2000; ++frames) {
        Camera3D cam = chase_camera(x, 3.0f, seed);
        BeginDrawing();
        ClearBackground(BLACK);
        BeginMode3D(cam);
        double f = build_ms(wr, seed, cam);
        EndMode3D();
        EndDrawing();
        if (frames == 0) first = f;
        if (world_render_missing(wr, seed, cam) == 0) break;
    }
    printf("cold start  first frame %.1f ms, view complete after %d frames / %.0f ms\n",
           first, frames + 1, (GetTime() - t0) * 1000.0);

    run_leg(wr, seed, "run", &x, 7.5f, 1200);
    run_leg(wr, seed, "sprint", &x, 30.0f, 600);

    world_render_destroy(wr);
    CloseWindow();
    return 0;
}
