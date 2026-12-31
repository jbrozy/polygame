/* settlement_preview.c - flies the camera to a village and a town of a seed
 * and saves screenshots, to check settlements without playing.
 *
 * Not part of the game. Built with the game (target settlement_preview); run
 * from the build output folder so it finds assets/:
 *   build\Release\settlement_preview.exe <output folder> [seed]
 * or, for one view: <out.png> <seed> <x> <height above ground> <z> <yaw> <pitch> [low-poly]
 * Writes settle_village_N.png, settle_town_N.png and settle_castle_N.png.
 */
#include "../src/core/rng.h"
#include "../src/world/world.h"
#include "../src/world/sites.h"
#include "../src/render/world_render.h"

#include <math.h>
#include <raylib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool find_site(u64 seed, SiteKind kind, Site *out)
{
    for (i32 r = 1; r < 16; ++r)
        for (i32 cz = -r; cz <= r; ++cz)
            for (i32 cx = -r; cx <= r; ++cx) {
                if ((cx < 0 ? -cx : cx) != r && (cz < 0 ? -cz : cz) != r) continue;
                Site s = world_site(seed, cx, cz);
                if (s.kind == kind) { *out = s; return true; }
            }
    return false;
}

static void views(WorldRenderer *wr, u64 seed, const Site *s, const char *dir, const char *tag)
{
    float cx = fx_to_float(s->x), cz = fx_to_float(s->z), r = fx_to_float(s->radius);
    char name[40];
    world_settlement_name(s, name, sizeof name);
    printf("%s '%s' at %.0f %.0f%s\n", tag, name, cx, cz, world_settlement_deserted(s) ? " (deserted)" : "");
    const float angles[3] = { 0.6f, 2.6f, 4.4f };
    for (int v = 0; v < 4; ++v) {
        Camera3D cam = { 0 };
        cam.up = (Vector3){ 0, 1, 0 };
        cam.fovy = 55.0f;
        cam.projection = CAMERA_PERSPECTIVE;
        float gy = world_render_height(seed, cx, cz);
        if (v < 3) {   /* from the street, at head height a little above */
            float a = angles[v], d = r * 0.55f;
            cam.position = (Vector3){ cx + sinf(a) * d, gy + 5.0f, cz + cosf(a) * d };
            cam.target = (Vector3){ cx, gy + 2.5f, cz };
        } else {       /* from above */
            cam.position = (Vector3){ cx + r * 0.9f, gy + r * 1.1f, cz + r * 0.9f };
            cam.target = (Vector3){ cx, gy, cz };
        }
        for (int f = 0; f < 20 || (f < 2000 && world_render_missing(wr, seed, cam)); ++f) {
            BeginDrawing();
            ClearBackground((Color){ 18, 21, 26, 255 });
            BeginMode3D(cam);
            world_render_draw(wr, seed, cam);
            EndMode3D();
            EndDrawing();
        }
        TakeScreenshot(TextFormat("%s/settle_%s_%d.png", dir, tag, v));
    }
}

/* One picture: the eye 'up' metres over the land at (x, z), looking along yaw (degrees). */
static int one_view(char **a, bool blocks)
{
    const u64 seed = rng_derive_seed((u64)strtoull(a[2], NULL, 10), "world");
    const float x = (float)atof(a[3]), up = (float)atof(a[4]), z = (float)atof(a[5]);
    const float yaw = (float)atof(a[6]) * DEG2RAD, pitch = (float)atof(a[7]) * DEG2RAD;
    SetConfigFlags(FLAG_MSAA_4X_HINT);
    InitWindow(1280, 720, "settlement preview");
    WorldRenderer *wr = world_render_create(0);
    world_render_set_voxels(wr, blocks);
    Camera3D cam = { .up = { 0, 1, 0 }, .fovy = 62.0f, .projection = CAMERA_PERSPECTIVE };
    cam.position = (Vector3){ x, world_render_height(seed, x, z) + up, z };
    cam.target = (Vector3){ x + sinf(yaw) * cosf(pitch), cam.position.y + sinf(pitch), z + cosf(yaw) * cosf(pitch) };
    for (int f = 0; f < 20 || (f < 3000 && world_render_missing(wr, seed, cam)); ++f) {
        BeginDrawing();
        ClearBackground((Color){ 18, 21, 26, 255 });
        BeginMode3D(cam);
        world_render_draw(wr, seed, cam);
        EndMode3D();
        EndDrawing();
    }
    Image shot = LoadImageFromScreen();
    ExportImage(shot, a[1]);
    world_render_destroy(wr);
    CloseWindow();
    return 0;
}

/* --stats: how many pieces and houses settlements of a few seeds get */
static int stats(void)
{
    for (u64 k = 0; k < 8; ++k) {
        u64 seed = rng_derive_seed(42u + k, "world");
        for (int kind = SITE_VILLAGE; kind <= SITE_TOWN; ++kind) {
            Site s;
            if (!find_site(seed, (SiteKind)kind, &s)) continue;
            const SiteLayout *l = world_site_layout(seed, &s);
            u32 houses = 0;
            for (u32 i = 0; i < l->building_count; ++i) houses += l->buildings[i].kind < BUILD_WELL;
            printf("%-7s %3u pieces %2u houses\n", kind == SITE_TOWN ? "town" : "village", l->piece_count, houses);
        }
    }
    /* where collision time goes: the props of a chunk, a site, a whole query */
    u64 seed = 77;
    static WorldProp props[WORLD_MAX_PROPS_PER_CHUNK];
    double t0 = (double)clock() / CLOCKS_PER_SEC;
    for (int i = 0; i < 2000; ++i) world_chunk_props(seed, i, i / 3, props, WORLD_MAX_PROPS_PER_CHUNK);
    double t1 = (double)clock() / CLOCKS_PER_SEC;
    for (int i = 0; i < 2000; ++i) world_site(seed, i / 30, i / 90);
    double t2 = (double)clock() / CLOCKS_PER_SEC;
    for (int i = 0; i < 2000; ++i) { Vec3fx p = v3fx(FX_INT(i), 0, FX_INT(i / 3)); world_resolve_circle(seed, &p, NULL, FX_RATIO(4, 10)); }
    double t3 = (double)clock() / CLOCKS_PER_SEC;
    RoadSegment rs[ROAD_MAX_NEAR];
    double t4 = (double)clock() / CLOCKS_PER_SEC;
    for (int i = 0; i < 2000; ++i) world_roads_near(seed, i / 30, i / 90, rs, ROAD_MAX_NEAR);
    double t5 = (double)clock() / CLOCKS_PER_SEC;
    volatile fx sink = 0;
    for (int i = 0; i < 20000; ++i) sink += world_height(seed, FX_INT(i), FX_INT(i / 3));
    double t6 = (double)clock() / CLOCKS_PER_SEC;
    printf("roads_near %.4f ms, height x10 %.4f ms\n", (t5 - t4) / 2, (t6 - t5) / 2);
    printf("chunk props %.4f ms, site %.4f ms, query %.4f ms\n", (t1 - t0) / 2, (t2 - t1) / 2, (t3 - t2) / 2);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--stats") == 0) return stats();
    if (argc > 7) return one_view(argv, argc == 8);
    const char *dir = argc > 1 ? argv[1] : ".";
    u64 seed = rng_derive_seed(argc > 2 ? (u64)strtoull(argv[2], NULL, 10) : 42u, "world");
    SetConfigFlags(FLAG_MSAA_4X_HINT);
    InitWindow(1280, 720, "settlement preview");
    SetTargetFPS(0);
    WorldRenderer *wr = world_render_create(0);
    Site village, town, castle;
    if (find_site(seed, SITE_VILLAGE, &village)) views(wr, seed, &village, dir, "village");
    if (find_site(seed, SITE_TOWN, &town)) views(wr, seed, &town, dir, "town");
    if (find_site(seed, SITE_CASTLE, &castle)) views(wr, seed, &castle, dir, "castle");
    world_render_destroy(wr);
    CloseWindow();
    return 0;
}
