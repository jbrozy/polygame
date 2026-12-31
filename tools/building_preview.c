/* building_preview.c - draws buildings alone, to judge the generator without
 * playing. Not part of the game (target building_preview):
 *   building_preview <kind 0..12> <seed> <out.png> [yaw pitch distance [cut]] [decay]
 * 'cut' takes everything above that many blocks off, to look into the rooms. */
#include "../src/render/block_mesh.h"

#include <math.h>
#include <raylib.h>
#include <rlgl.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc < 4) return 1;
    float yaw = argc > 4 ? (float)atof(argv[4]) : 0.6f, pitch = argc > 5 ? (float)atof(argv[5]) : 0.45f, far = argc > 6 ? (float)atof(argv[6]) : 1.0f;
    int cut = argc > 7 ? atoi(argv[7]) : 0;
    Building b = { .kind = (u8)atoi(argv[1]), .seed = (u32)atoi(argv[2]), .lit = 1, .y = 0 };
    if (argc > 8) { b.decay = (u8)atoi(argv[8]); b.lit = b.decay == 0; }
    building_measure(&b, 48);
    b.x = -building_size_x(&b) / 2;
    b.z = -building_size_z(&b) / 2;
    BlockGrid g;
    if (!building_cut(&b, &g)) return 1;
    SetConfigFlags(FLAG_MSAA_4X_HINT);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(1280, 800, "building");
    if (cut) for (int i = (cut + BUILD_CELLAR) * g.w * g.d; i < g.w * g.d * g.h; ++i) g.cell[i] = BLOCK_NONE;
    double t0 = GetTime();
    Mesh m = block_mesh(&g, getenv("DETAIL") ? (BlockDetail)atoi(getenv("DETAIL")) : BLOCKS_ALL, true);
    printf("%d x %d x %d blocks, %d triangles, %.0f ms\n", g.w, g.h, g.d, m.triangleCount, (GetTime() - t0) * 1000.0);
    UploadMesh(&m, false);
    Material mat = LoadMaterialDefault();
    float size = fmaxf(fmaxf((float)g.w, (float)g.d), (float)b.height) * 0.25f * 1.35f * far;
    Vector3 target = { 0, (float)(cut ? cut : b.height) * 0.1f, 0 };
    Camera3D cam = { .target = target, .up = { 0, 1, 0 }, .fovy = 45, .projection = CAMERA_PERSPECTIVE };
    cam.position = (Vector3){ target.x + sinf(yaw) * cosf(pitch) * size, target.y + sinf(pitch) * size, target.z + cosf(yaw) * cosf(pitch) * size };
    for (int k = 0; k < 2; ++k) {
        BeginDrawing();
        ClearBackground((Color){ 58, 66, 82, 255 });
        BeginMode3D(cam);
        DrawPlane((Vector3){ 0, -0.26f, 0 }, (Vector2){ 400, 400 }, (Color){ 58, 70, 46, 255 });
        DrawMesh(m, mat, (Matrix){ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 });
        EndMode3D();
        EndDrawing();
    }
    Image shot = LoadImageFromScreen();
    ExportImage(shot, argv[3]);
    CloseWindow();
    return 0;
}
