/* bridge_preview.c - takes pictures of the bridges of a seed.
 *
 * Not part of the game. Built with the game (target bridge_preview); run from
 * the build output folder so it finds assets/:
 *   bridge_preview <output folder> <seed> [cells around the spawn] [index] [views, of "brf"]
 *   bridge_preview --list <seed> [cells]
 * Each bridge is taken from the bank, from its road, and from further off. */
#include "../src/core/rng.h"
#include "../src/render/world_render.h"
#include "../src/world/bridges.h"
#include "../src/world/world.h"

#include <math.h>
#include <raylib.h>
#include <rlgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST 256

static const char *NAME[] = { "stone", "covered", "timber", "slabs", "logs" };

static u32 collect(u64 seed, i32 cells, Building *out)
{
    u32 n = 0;
    for (i32 r = 0; r <= cells; ++r)
        for (i32 z = -r; z <= r; ++z)
            for (i32 x = -r; x <= r; ++x)
                if ((abs(x) == r || abs(z) == r) && n + CELL_MAX_BRIDGES <= MOST) n += world_bridges(seed, x, z, out + n, CELL_MAX_BRIDGES);
    return n;
}

static void take(WorldRenderer *wr, u64 seed, Vector3 eye, Vector3 at, const char *path)
{
    const Camera3D cam = { .position = eye, .target = at, .up = { 0, 1, 0 }, .fovy = 60.0f, .projection = CAMERA_PERSPECTIVE };
    bool ready = false;
    Texture2D scene = { 0 };
    for (int f = 0, still = 0; still < 3 && f < 3000; ++f) {   /* only a corner is drawn until everything is there */
        BeginDrawing();
        if (!ready) BeginScissorMode(0, 0, 8, 8);
        ClearBackground((Color){ 18, 21, 26, 255 });
        BeginMode3D(cam);
        world_render_draw(wr, seed, cam);
        EndMode3D();
        if (!ready) EndScissorMode();
        if (ready) {   /* the river, over a copy of what lies below it */
            rlDrawRenderBatchActive();
            if (!still) { Image below = LoadImageFromScreen(); ImageFlipVertical(&below); scene = LoadTextureFromImage(below); UnloadImage(below); }
            BeginMode3D(cam);
            world_render_draw_water(wr, seed, cam, scene, (Vector2){ (float)GetScreenWidth(), (float)GetScreenHeight() });
            EndMode3D();
        }
        EndDrawing();
        if (ready) ++still;
        else ready = f > 12 && !world_render_missing(wr, seed, cam);
    }
    Image shot = LoadImageFromScreen();
    ExportImage(shot, path);
    UnloadImage(shot);
    UnloadTexture(scene);
}

int main(int argc, char **argv)
{
    if (argc < 3) { printf("bridge_preview <folder>|--list <seed> [cells] [index]\n"); return 1; }
    const u64 seed = rng_derive_seed((u64)strtoull(argv[2], NULL, 10), "world");
    static Building b[MOST];
    const u32 n = collect(seed, argc > 3 ? atoi(argv[3]) : 6, b);
    const bool list = strcmp(argv[1], "--list") == 0;
    WorldRenderer *wr = NULL;
    if (!list) {
        SetConfigFlags(FLAG_MSAA_4X_HINT);
        InitWindow(960, 540, "bridge preview");
        wr = world_render_create(0);
        world_render_set_voxels(wr, true);
    }
    for (u32 i = 0; i < n; ++i) {
        const Building *k = &b[i];
        const float x = (float)(k->x * 2 + building_size_x(k)) * 0.125f, z = (float)(k->z * 2 + building_size_z(k)) * 0.125f;
        const float y = (float)(k->y + k->deck) * 0.25f, half = (float)k->depth * 0.125f;
        const char *views = argc > 5 ? argv[5] : "brf";   /* bank, road, far */
        if (argc > 4 && (u32)atoi(argv[4]) != i) continue;
        printf("%3u %-8s at %6.0f %6.0f  %4.1f m, decay %3d%s\n", i, NAME[k->kind - BUILD_BRIDGE_STONE], x, z, half * 2.0f, k->decay, k->lit ? ", lit" : "");
        if (list) continue;
        const Vector3 along = k->turn & 1 ? (Vector3){ 1, 0, 0 } : (Vector3){ 0, 0, 1 }, side = { along.z, 0, along.x };
        #define FROM(a, s, up) (Vector3){ x + along.x * (a) + side.x * (s), y + (up), z + along.z * (a) + side.z * (s) }
        if (strchr(views, 'b')) take(wr, seed, FROM(-half * 0.75f, half * 0.75f + 5.0f, 1.6f), FROM(half * 0.1f, 0, 0), TextFormat("%s/b%03u_bank.png", argv[1], i));
        if (strchr(views, 'r')) take(wr, seed, FROM(-half - 6.0f, 1.0f, 2.2f), FROM(half, 0, 0.5f), TextFormat("%s/b%03u_road.png", argv[1], i));
        if (strchr(views, 'f')) take(wr, seed, FROM(half + 9.0f, -half - 11.0f, 9.0f), FROM(0, 0, 0), TextFormat("%s/b%03u_far.png", argv[1], i));
    }
    if (wr) { world_render_destroy(wr); CloseWindow(); }
    return 0;
}
