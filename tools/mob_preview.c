/* mob_preview.c - checks and renders the mobs in assets/mobs.
 *
 * Not part of the game. It loads every mob with the same Raylib the game uses,
 * checks the clips, and writes one contact sheet per mob plus a line-up with the mage.
 *
 * Build (x64 Native Tools prompt, after the game was built once):
 *   cl /nologo /O2 /MD /std:c11 tools\mob_preview.c /Fe:build\mob_preview.exe /Fo:build\
 *      /Ibuild\_deps\raylib-build\raylib\include build\_deps\raylib-build\raylib\Release\raylib.lib
 *      opengl32.lib gdi32.lib user32.lib shell32.lib winmm.lib
 * Run from the project folder:
 *   build\mob_preview.exe <output folder> [frames] [mob ...]
 * With "frames" it also writes every second frame of all clips, to make a video from.
 */
#include "raylib.h"
#include "raymath.h"

#include <stdio.h>
#include <string.h>

#define MOB_COUNT 7
static const char *MOBS[MOB_COUNT] = { "wolf", "boar", "skeleton", "ghoul", "wisp", "troll", "stillwalker" };
static const char *NEEDED[] = { "idle", "move", "attack", "hit", "death" };

#define CELL 320
#define COLS 8
static const Color BACK = { 34, 33, 40, 255 };
static int failures = 0;

static int find_anim(const ModelAnimation *anims, int count, const char *name)
{
    for (int i = 0; i < count; ++i) if (strcmp(anims[i].name, name) == 0) return i;
    return -1;
}

static BoundingBox posed_bounds(Model m)
{
    BoundingBox b = { { 1e9f, 1e9f, 1e9f }, { -1e9f, -1e9f, -1e9f } };
    const float *v = m.meshes[0].animVertices ? m.meshes[0].animVertices : m.meshes[0].vertices;
    for (int i = 0; i < m.meshes[0].vertexCount; ++i) {
        Vector3 p = { v[i * 3], v[i * 3 + 1], v[i * 3 + 2] };
        b.min = Vector3Min(b.min, p);
        b.max = Vector3Max(b.max, p);
    }
    return b;
}

/* view 0 looks at the face, 180 is the back. `span` is the visible height in metres. */
static void draw_cell(RenderTexture2D sheet, int col, int row, Model model, float view, float span, float look_y, const char *label)
{
    static RenderTexture2D cell = { 0 };
    if (cell.id == 0) {
        cell = LoadRenderTexture(CELL * 2, CELL * 2);
        SetTextureFilter(cell.texture, TEXTURE_FILTER_BILINEAR);
    }
    float a = view * DEG2RAD, dist = span / (2.0f * tanf(15.0f * DEG2RAD));
    Camera3D cam = { 0 };
    cam.target = (Vector3){ 0, look_y, 0 };
    cam.position = (Vector3){ sinf(a) * dist, look_y + dist * 0.22f, cosf(a) * dist };
    cam.up = (Vector3){ 0, 1, 0 };
    cam.fovy = 30;
    BeginTextureMode(cell);
    ClearBackground(BACK);
    BeginMode3D(cam);
    DrawPlane((Vector3){ 0, 0, 0 }, (Vector2){ span * 1.5f, span * 1.5f }, (Color){ 46, 48, 40, 255 });
    DrawModel(model, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
    EndMode3D();
    EndTextureMode();
    BeginTextureMode(sheet);
    DrawTexturePro(cell.texture, (Rectangle){ 0, 0, CELL * 2, -CELL * 2 }, (Rectangle){ (float)(col * CELL), (float)(row * CELL), CELL, CELL }, (Vector2){ 0, 0 }, 0, WHITE);
    DrawText(label, col * CELL + 8, row * CELL + 8, 20, (Color){ 200, 190, 170, 255 });
    EndTextureMode();
}

static RenderTexture2D sheet_begin(int cols, int rows)
{
    RenderTexture2D rt = LoadRenderTexture(cols * CELL, rows * CELL);
    BeginTextureMode(rt);
    ClearBackground(BACK);
    EndTextureMode();
    return rt;
}

static void sheet_end(RenderTexture2D rt, const char *path)
{
    Image img = LoadImageFromTexture(rt.texture);
    ImageFlipVertical(&img);
    ExportImage(img, path);
    UnloadImage(img);
    UnloadRenderTexture(rt);
}

static void check_mob(const char *name, Model m, const ModelAnimation *anims, int count)
{
    if (m.meshCount != 1 || m.meshes[0].boneWeights == NULL) { failures++; printf("FAIL  %s: expected one skinned mesh\n", name); }
    for (int i = 0; i < (int)(sizeof NEEDED / sizeof *NEEDED); ++i)
        if (find_anim(anims, count, NEEDED[i]) < 0) { failures++; printf("FAIL  %s: clip %s is missing\n", name, NEEDED[i]); }
    printf("%-9s %5d triangles, %2u bones, clips:", name, m.meshes[0].triangleCount, m.skeleton.boneCount);
    for (int c = 0; c < count; ++c) {
        printf(" %s %d", anims[c].name, anims[c].keyframeCount);
        if (anims[c].boneCount != m.skeleton.boneCount) { failures++; printf(" FAIL bone count"); }
    }
    printf("\n");
}

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : ".";
    bool frames = argc > 2 && strcmp(argv[2], "frames") == 0;
    int first = frames ? 3 : 2;
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(320, 200, "mob preview");

    Model models[MOB_COUNT] = { 0 };
    for (int i = 0; i < MOB_COUNT; ++i) {
        const char *name = MOBS[i];
        bool wanted = argc <= first;
        for (int k = first; k < argc; ++k) wanted = wanted || strcmp(argv[k], name) == 0;
        if (!wanted) continue;
        char path[256];
        snprintf(path, sizeof path, "assets/mobs/%s.glb", name);
        if (!FileExists(path)) { failures++; printf("FAIL  %s is missing\n", path); continue; }
        Model m = models[i] = LoadModel(path);
        int count = 0;
        ModelAnimation *anims = LoadModelAnimations(path, &count);
        check_mob(name, m, anims, count);
        int idle = find_anim(anims, count, "idle");
        if (idle < 0) continue;
        UpdateModelAnimation(m, anims[idle], 0);
        BoundingBox b = posed_bounds(m);
        float h = b.max.y, len = fmaxf(b.max.z - b.min.z, b.max.x - b.min.x);
        float span = fmaxf(h * 1.25f, len * 1.15f);

        RenderTexture2D s = sheet_begin(COLS, count + 2);
        const float views[6] = { 0, 35, 90, 145, 180, 300 };
        for (int v = 0; v < 6; ++v) draw_cell(s, v, 0, m, views[v], span, h * 0.5f, v ? "" : name);
        draw_cell(s, 6, 0, m, 25, span * 0.5f, h * 0.8f, "");
        draw_cell(s, 7, 0, m, 75, span * 0.5f, h * 0.8f, "");
        for (int c = 0; c < count; ++c) {
            for (int k = 0; k < COLS; ++k) {
                float f = (float)((anims[c].keyframeCount - 1) * k) / (float)(COLS - 1);
                UpdateModelAnimation(m, anims[c], f);
                draw_cell(s, k, c + 1, m, 60, span * 1.3f, h * 0.5f, TextFormat("%s %d", anims[c].name, (int)f));
            }
        }
        /* last row: how it lies there when dead, then the same frame of the attack from four sides */
        int death = find_anim(anims, count, "death"), attack = find_anim(anims, count, "attack");
        for (int k = 0; k < COLS && death >= 0 && attack >= 0; ++k) {
            bool dead = k < 4;
            float f = dead ? (float)(anims[death].keyframeCount - 1) : (float)(int)((float)anims[attack].keyframeCount * 0.48f);
            UpdateModelAnimation(m, anims[dead ? death : attack], f);
            draw_cell(s, k, count + 1, m, (float)(20 + 90 * (k % 4)), span * (dead ? 0.9f : 1.2f), h * (dead ? 0.12f : 0.45f), dead ? "dead" : TextFormat("attack %d", (int)f));
        }
        sheet_end(s, TextFormat("%s/%s.png", out, name));

        if (frames) {
            for (int f = 0; f < 240; f += 2) {
                s = sheet_begin(4, 2);
                for (int c = 0; c < count && c < 8; ++c) {
                    int last = anims[c].keyframeCount - 1;
                    bool loops = strcmp(anims[c].name, "idle") == 0 || strcmp(anims[c].name, "move") == 0 || strcmp(anims[c].name, "walk") == 0 || strcmp(anims[c].name, "charge") == 0;
                    int k = loops ? f % last : f % 240 < last ? f : last;
                    if (strcmp(anims[c].name, "hit") == 0) k = f % 60 < last ? f % 60 : last;
                    if (strcmp(anims[c].name, "attack") == 0) k = f % 120 < last ? f % 120 : last;
                    UpdateModelAnimation(m, anims[c], (float)k);
                    draw_cell(s, c % 4, c / 4, m, 50, span * 1.45f, h * 0.5f, anims[c].name);
                }
                sheet_end(s, TextFormat("%s/frame_%s_%03d.png", out, name, f / 2));
            }
        }
        UpdateModelAnimation(m, anims[idle], 0);
    }

    if (argc <= first) {
        /* line-up with the mage for scale */
        Model mage = LoadModel("assets/character/mage_30.glb");
        int count = 0;
        ModelAnimation *anims = LoadModelAnimations("assets/character/mage_30.glb", &count);
        int idle = find_anim(anims, count, "idle");
        if (idle >= 0) UpdateModelAnimation(mage, anims[idle], 0);
        const float xs[MOB_COUNT] = { -3.0f, -4.5f, 1.2f, 2.5f, -1.4f, 4.7f, 6.6f };
        RenderTexture2D rt = LoadRenderTexture(3200, 1200);
        Camera3D cam = { { 0.2f, 2.2f, 13.5f }, { 0.2f, 1.35f, 0 }, { 0, 1, 0 }, 18, CAMERA_PERSPECTIVE };
        BeginTextureMode(rt);
        ClearBackground(BACK);
        BeginMode3D(cam);
        DrawPlane((Vector3){ 0, 0, 0 }, (Vector2){ 40, 14 }, (Color){ 46, 48, 40, 255 });
        for (int i = 0; i < MOB_COUNT; ++i)
            if (models[i].meshCount) DrawModelEx(models[i], (Vector3){ xs[i], 0, 0 }, (Vector3){ 0, 1, 0 }, i < 2 ? 50.0f : 18.0f, (Vector3){ 1, 1, 1 }, WHITE);
        DrawModelEx(mage, (Vector3){ -0.1f, 0, 0 }, (Vector3){ 0, 1, 0 }, 10, (Vector3){ 1, 1, 1 }, WHITE);
        EndMode3D();
        EndTextureMode();
        Image img = LoadImageFromTexture(rt.texture);
        ImageFlipVertical(&img);
        ImageResize(&img, 1600, 600);
        ExportImage(img, TextFormat("%s/lineup.png", out));
        UnloadImage(img);
    }

    if (failures) printf("%d checks failed\n", failures);
    else printf("all checks passed\n");
    CloseWindow();
    return failures ? 1 : 0;
}
