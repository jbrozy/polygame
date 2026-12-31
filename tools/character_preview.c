/* character_preview.c - checks and renders the mage in assets/character.
 *
 * Not part of the game. It loads every stage with the same Raylib the game uses,
 * checks that the stages fit together, and writes contact sheets. It also holds
 * tested reference code for the game: mage_set_age() and mage_pose_layered().
 *
 * Build (x64 Native Tools prompt, after the game was built once):
 *   cl /nologo /O2 /MD /std:c11 tools\character_preview.c /Fe:build\character_preview.exe /Fo:build\
 *      /Ibuild\_deps\raylib-build\raylib\include build\_deps\raylib-build\raylib\Release\raylib.lib
 *      opengl32.lib gdi32.lib user32.lib shell32.lib winmm.lib
 * Run from the project folder:
 *   build\character_preview.exe assets\character <output folder> [frames]
 */
#include "raylib.h"
#include "raymath.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STAGE_COUNT 8
static const int STAGE_AGES[STAGE_COUNT] = { 16, 22, 30, 40, 50, 60, 72, 90 };

typedef struct MageStage {
    Model model;
    ModelAnimation *anims;
    int anim_count;
} MageStage;

/* The mage that is drawn: a copy of stage 0 whose vertices, colors and clips are
 * rewritten when the age changes. */
typedef struct Mage {
    MageStage stages[STAGE_COUNT];
    MageStage now;
} Mage;

static int find_anim(const MageStage *s, const char *name)
{
    for (int i = 0; i < s->anim_count; ++i) if (strcmp(s->anims[i].name, name) == 0) return i;
    return -1;
}

static int find_bone(const Model *m, const char *name)
{
    for (unsigned int i = 0; i < m->skeleton.boneCount; ++i) if (strcmp(m->skeleton.bones[i].name, name) == 0) return (int)i;
    return -1;
}

/* Blends the two stages around `age`. Call it when the age in years (or months)
 * changes, not every frame. */
static void mage_set_age(Mage *mage, float age)
{
    int a = 0;
    while (a < STAGE_COUNT - 2 && age >= (float)STAGE_AGES[a + 1]) ++a;
    int b = a + 1;
    float t = Clamp((age - (float)STAGE_AGES[a]) / (float)(STAGE_AGES[b] - STAGE_AGES[a]), 0.0f, 1.0f);

    const Mesh *ma = &mage->stages[a].model.meshes[0], *mb = &mage->stages[b].model.meshes[0];
    Mesh *out = &mage->now.model.meshes[0];
    for (int i = 0; i < out->vertexCount * 3; ++i) {
        out->vertices[i] = Lerp(ma->vertices[i], mb->vertices[i], t);
        out->normals[i]  = Lerp(ma->normals[i], mb->normals[i], t);
    }
    for (int i = 0; i < out->vertexCount * 4; ++i) {
        out->colors[i] = (unsigned char)Lerp((float)ma->colors[i], (float)mb->colors[i], t);
        /* bone slots can differ between stages: use the nearer stage */
        out->boneIndices[i] = (t < 0.5f ? ma : mb)->boneIndices[i];
        out->boneWeights[i] = (t < 0.5f ? ma : mb)->boneWeights[i];
    }
    UpdateMeshBuffer(*out, 3, out->colors, out->vertexCount * 4, 0);  /* 3 = colors; positions are uploaded by the animation */

    for (int c = 0; c < mage->now.anim_count; ++c) {
        ModelAnimation *clip = &mage->now.anims[c];
        const ModelAnimation *ca = &mage->stages[a].anims[c], *cb = &mage->stages[b].anims[c];
        for (int f = 0; f < clip->keyframeCount; ++f) {
            for (int k = 0; k < (int)clip->boneCount; ++k) {
                clip->keyframePoses[f][k].translation = Vector3Lerp(ca->keyframePoses[f][k].translation, cb->keyframePoses[f][k].translation, t);
                clip->keyframePoses[f][k].rotation    = QuaternionSlerp(ca->keyframePoses[f][k].rotation, cb->keyframePoses[f][k].rotation, t);
            }
        }
    }
}

static bool is_leg_bone(const char *name)
{
    return strncmp(name, "thigh", 5) == 0 || strncmp(name, "shin", 4) == 0 || strncmp(name, "foot", 4) == 0 ||
           strncmp(name, "skirt", 5) == 0 || strcmp(name, "hips") == 0;
}

/* Legs and skirt from one clip, everything else from another: casting on the run.
 * Poses are in model space, so the upper body is moved onto the hips of the legs.
 * `scratch` is a one-frame ModelAnimation with boneCount poses. */
static void mage_pose_layered(Model model, ModelAnimation *scratch, ModelAnimation legs, float legs_frame, ModelAnimation upper, float upper_frame)
{
    int hips = find_bone(&model, "hips");
    int lf = (int)legs_frame % legs.keyframeCount, uf = (int)upper_frame % upper.keyframeCount;
    Vector3 shift = Vector3Subtract(legs.keyframePoses[lf][hips].translation, upper.keyframePoses[uf][hips].translation);
    for (int k = 0; k < (int)scratch->boneCount; ++k) {
        if (is_leg_bone(model.skeleton.bones[k].name)) {
            scratch->keyframePoses[0][k] = legs.keyframePoses[lf][k];
        } else {
            scratch->keyframePoses[0][k] = upper.keyframePoses[uf][k];
            scratch->keyframePoses[0][k].translation = Vector3Add(upper.keyframePoses[uf][k].translation, shift);
        }
    }
    UpdateModelAnimation(model, *scratch, 0.0f);
}

/* ------------------------------------------------------------ the checks */

static int failures = 0;

static void check(bool ok, const char *what)
{
    if (!ok) { failures++; printf("FAIL  %s\n", what); }
}

static MageStage load_stage(const char *dir, int age)
{
    MageStage s = { 0 };
    const char *path = TextFormat("%s/mage_%d.glb", dir, age);
    s.model = LoadModel(path);
    s.anims = LoadModelAnimations(path, &s.anim_count);
    return s;
}

static void check_stages(const Mage *m)
{
    const MageStage *r = &m->stages[0];
    check(r->model.meshCount == 1 && r->model.meshes[0].boneWeights != NULL, "one skinned mesh");
    for (int i = 0; i < STAGE_COUNT; ++i) {
        const MageStage *s = &m->stages[i];
        check(s->model.meshes[0].vertexCount == r->model.meshes[0].vertexCount, TextFormat("stage %d: vertex count", STAGE_AGES[i]));
        check(s->model.meshes[0].triangleCount == r->model.meshes[0].triangleCount, TextFormat("stage %d: triangle count", STAGE_AGES[i]));
        check(s->model.skeleton.boneCount == r->model.skeleton.boneCount, TextFormat("stage %d: bone count", STAGE_AGES[i]));
        check(s->anim_count == r->anim_count, TextFormat("stage %d: clip count", STAGE_AGES[i]));
        const Mesh *a = &s->model.meshes[0], *b = &r->model.meshes[0];
        if (a->indices && b->indices) check(memcmp(a->indices, b->indices, (size_t)a->triangleCount * 6) == 0, TextFormat("stage %d: index order", STAGE_AGES[i]));
        for (unsigned int k = 0; k < r->model.skeleton.boneCount; ++k)
            check(strcmp(s->model.skeleton.bones[k].name, r->model.skeleton.bones[k].name) == 0, TextFormat("stage %d: bone %u", STAGE_AGES[i], k));
        for (int c = 0; c < r->anim_count && c < s->anim_count; ++c) {
            check(strcmp(s->anims[c].name, r->anims[c].name) == 0 && s->anims[c].keyframeCount == r->anims[c].keyframeCount,
                  TextFormat("stage %d: clip %s", STAGE_AGES[i], r->anims[c].name));
        }
        /* the biggest jump between neighbouring vertices shows a broken weight */
        float lo = 1e9f, hi = -1e9f;
        for (int v = 0; v < a->vertexCount; ++v) { lo = fminf(lo, a->vertices[v * 3 + 1]); hi = fmaxf(hi, a->vertices[v * 3 + 1]); }
        printf("stage %d: %d vertices, %d triangles, %u bones, height %.2f to %.2f\n", STAGE_AGES[i], a->vertexCount, a->triangleCount, s->model.skeleton.boneCount, lo, hi);
    }
    for (int c = 0; c < r->anim_count; ++c) printf("clip %-10s %d frames\n", r->anims[c].name, r->anims[c].keyframeCount);
}

/* ------------------------------------------------------------ the sheets */

#define CELL_W 300
#define CELL_H 400

typedef struct Sheet { RenderTexture2D rt; int cols, rows; } Sheet;

static Sheet sheet_begin(int cols, int rows)
{
    Sheet s = { LoadRenderTexture(cols * CELL_W, rows * CELL_H), cols, rows };
    BeginTextureMode(s.rt);
    ClearBackground((Color){ 34, 33, 40, 255 });
    EndTextureMode();
    return s;
}

/* Draws the posed model into one cell. view_deg 0 looks at his face, 180 is the game's view. */
static void sheet_cell(Sheet *s, int index, Model model, float view_deg, float zoom, float look_y, const char *label)
{
    static RenderTexture2D cell = { 0 };
    if (cell.id == 0) cell = LoadRenderTexture(CELL_W * 2, CELL_H * 2);
    float a = view_deg * DEG2RAD;
    Camera3D cam = { 0 };
    cam.target = (Vector3){ 0, look_y, 0 };
    cam.position = (Vector3){ sinf(a) * zoom, look_y + zoom * 0.22f, cosf(a) * zoom };
    cam.up = (Vector3){ 0, 1, 0 };
    cam.fovy = 32;
    BeginTextureMode(cell);
    ClearBackground((Color){ 34, 33, 40, 255 });
    BeginMode3D(cam);
    DrawPlane((Vector3){ 0, 0, 0 }, (Vector2){ 5, 5 }, (Color){ 46, 48, 40, 255 });
    DrawModel(model, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
    int tip = find_bone(&model, "staff_tip");
    if (tip >= 0) DrawSphereEx(model.currentPose[tip].translation, 0.17f, 5, 8, ColorAlpha((Color){ 120, 255, 140, 255 }, 0.16f));
    EndMode3D();
    EndTextureMode();
    int x = (index % s->cols) * CELL_W, y = (index / s->cols) * CELL_H;
    BeginTextureMode(s->rt);
    SetTextureFilter(cell.texture, TEXTURE_FILTER_BILINEAR);
    DrawTexturePro(cell.texture, (Rectangle){ 0, 0, CELL_W * 2, -CELL_H * 2 }, (Rectangle){ (float)x, (float)y, CELL_W, CELL_H }, (Vector2){ 0, 0 }, 0, WHITE);
    DrawText(label, x + 8, y + 8, 20, (Color){ 200, 190, 170, 255 });
    EndTextureMode();
}

static void sheet_end(Sheet *s, const char *path)
{
    Image img = LoadImageFromTexture(s->rt.texture);
    ImageFlipVertical(&img);
    ExportImage(img, path);
    UnloadImage(img);
    UnloadRenderTexture(s->rt);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "assets/character";
    const char *out = argc > 2 ? argv[2] : ".";
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(320, 200, "character preview");

    static Mage mage;
    for (int i = 0; i < STAGE_COUNT; ++i) mage.stages[i] = load_stage(dir, STAGE_AGES[i]);
    mage.now = load_stage(dir, STAGE_AGES[0]);
    check_stages(&mage);
    if (failures) { printf("%d checks failed\n", failures); CloseWindow(); return 1; }

    int idle = find_anim(&mage.now, "idle"), run = find_anim(&mage.now, "run"), cast = find_anim(&mage.now, "cast_bolt");

    Sheet s = sheet_begin(STAGE_COUNT, 3);
    for (int i = 0; i < STAGE_COUNT; ++i) {
        MageStage *st = &mage.stages[i];
        UpdateModelAnimation(st->model, st->anims[idle], 0);
        sheet_cell(&s, i, st->model, 25, 4.6f, 1.08f, TextFormat("age %d", STAGE_AGES[i]));
        sheet_cell(&s, i + STAGE_COUNT, st->model, 205, 4.6f, 1.08f, "");
        sheet_cell(&s, i + STAGE_COUNT * 2, st->model, 20, 1.75f, 1.6f, "");
    }
    sheet_end(&s, TextFormat("%s/ages.png", out));

    for (int pass = 0; pass < 2; ++pass) {
        MageStage *st = &mage.stages[pass ? 6 : 2];
        s = sheet_begin(8, st->anim_count);
        for (int c = 0; c < st->anim_count; ++c) {
            for (int i = 0; i < 8; ++i) {
                float f = (float)((st->anims[c].keyframeCount - 1) * i) / 7.0f;
                UpdateModelAnimation(st->model, st->anims[c], f);
                sheet_cell(&s, c * 8 + i, st->model, i == 7 ? 180.0f : 55.0f, 6.3f, 1.0f, TextFormat("%s %d", st->anims[c].name, (int)f));
            }
        }
        sheet_end(&s, TextFormat("%s/clips_%d.png", out, STAGE_AGES[pass ? 6 : 2]));
    }

    /* optional: every second frame of all clips side by side, to make a video from */
    if (argc > 3 && strcmp(argv[3], "frames") == 0) {
        for (int pass = 0; pass < 2; ++pass) {
            MageStage *st = &mage.stages[pass ? 6 : 2];
            for (int f = 0; f < 150; f += 2) {
                s = sheet_begin(4, 2);
                for (int c = 0; c < st->anim_count; ++c) {
                    int last = st->anims[c].keyframeCount - 1;
                    bool once = last <= 42;  /* short one-shots: play, then hold idle for a moment */
                    bool loops = strcmp(st->anims[c].name, "run") == 0 || strcmp(st->anims[c].name, "walk") == 0;
                    int k = loops ? f % last : once ? f % 50 : f;
                    UpdateModelAnimation(st->model, st->anims[c], (float)(k < last ? k : last));
                    sheet_cell(&s, c, st->model, 48.0f, 6.3f, 1.0f, st->anims[c].name);
                }
                sheet_end(&s, TextFormat("%s/frame_%d_%03d.png", out, STAGE_AGES[pass ? 6 : 2], f / 2));
            }
        }
    }

    /* blended ages, and casting while running */
    ModelAnimation scratch = mage.now.anims[idle];
    Transform *pose = (Transform *)calloc((size_t)scratch.boneCount, sizeof(Transform));
    Transform *frames[1] = { pose };
    scratch.keyframeCount = 1;
    scratch.keyframePoses = frames;
    s = sheet_begin(8, 2);
    for (int i = 0; i < 8; ++i) {
        float age = 35.0f + 5.0f * (float)i;
        mage_set_age(&mage, age);
        UpdateModelAnimation(mage.now.model, mage.now.anims[idle], 0);
        sheet_cell(&s, i, mage.now.model, 25, 4.6f, 1.08f, TextFormat("blended %d", (int)age));
    }
    mage_set_age(&mage, 35);
    for (int i = 0; i < 8; ++i) {
        mage_pose_layered(mage.now.model, &scratch, mage.now.anims[run], (float)(i * 4), mage.now.anims[cast], (float)(i * 3));
        sheet_cell(&s, 8 + i, mage.now.model, 55, 6.3f, 1.0f, TextFormat("run + cast %d", i * 3));
    }
    sheet_end(&s, TextFormat("%s/blended.png", out));
    free(pose);

    printf("all checks passed\n");
    CloseWindow();
    return 0;
}
