/* people_preview.c - the villagers and settlers without playing.
 *
 * Not part of the game. Built with it (target people_preview); run from the
 * build output folder so that it finds assets/:
 *   build\Release\people_preview.exe <output folder> looks [low-poly]
 *   build\Release\people_preview.exe <output folder> clips [low-poly]
 *   build\Release\people_preview.exe <output folder> film <clip number or -1: walking by>
 * looks: people of all trades from in front and behind, people_looks_N.png;
 * clips: every clip as a strip of six moments, people_clips_N.png;
 * film: 25 frames a second, film_NNN.png.
 */
#include "../src/platform/jobs.h"
#include "../src/render/figure_render.h"
#include "../src/render/person_look.h"
#include "../src/render/shader.h"

#include <raylib.h>
#include <raymath.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CELL_W 300
#define CELL_H 420
#define COLS   6
#define ROWS   2

/* The light is in the colours; a little more from above right, for the shape. */
static const char *VS = "#version 330\n"
    "in vec3 vertexPosition;\nin vec4 vertexNormal;\nin vec4 vertexColor;\nuniform mat4 mvp;\nuniform mat4 matModel;\nout vec4 fragColor;\nout vec3 fragNormal;\n"
    BLOCK_TONE_VS_GLSL SKIN_VS_GLSL
    "void main() {\n    blockTonePlace(vertexPosition, vertexNormal.xyz);\n    fragColor = vertexColor;\n    fragNormal = normalize(mat3(matModel) * skinnedTurn(vertexNormal.xyz));\n"
    "    gl_Position = mvp * vec4(skinned(vertexPosition), 1.0);\n}\n";
static const char *FS = "#version 330\n"
    "in vec4 fragColor;\nin vec3 fragNormal;\nout vec4 finalColor;\n" BLOCK_TONE_FS_GLSL
    "void main() { finalColor = vec4(fragColor.rgb * blockTone() * (0.82 + 0.34 * max(dot(fragNormal, normalize(vec3(-0.5, 0.7, 0.6))), 0.0)), 1.0); }\n";

static Culler *culler;
static RenderTexture2D cell;

typedef struct Sheet { RenderTexture2D to; int used, page; const char *dir, *name; } Sheet;

static void flush(Sheet *s)
{
    if (!s->used) return;
    Image i = LoadImageFromTexture(s->to.texture);
    ImageFlipVertical(&i);
    ExportImage(i, TextFormat("%s/people_%s_%d.png", s->dir, s->name, s->page++));
    UnloadImage(i);
    s->used = 0;
}

static void draw(Person *p, const PersonAct *a, float yaw, float distance, float high)
{
    Camera3D cam = { { a->pos.x + sinf(yaw * DEG2RAD) * distance, high + 0.45f, a->pos.z + cosf(yaw * DEG2RAD) * distance }, { a->pos.x, high, a->pos.z }, { 0, 1, 0 }, 40.0f, CAMERA_PERSPECTIVE };
    BeginTextureMode(cell);
    ClearBackground((Color){ 58, 62, 70, 255 });
    BeginMode3D(cam);
    culler_look(culler, cam.position, false);
    person_draw(p, a, culler);
    EndMode3D();
    EndTextureMode();
}

static void shoot(Sheet *s, Person *p, const PersonAct *a, float yaw, float distance, float high, const char *label)
{
    if (s->used == 0) { BeginTextureMode(s->to); ClearBackground((Color){ 58, 62, 70, 255 }); EndTextureMode(); }
    for (int i = 0; i < 2 * PERSON_CUTS; ++i) { draw(p, a, yaw, distance, high); figure_render_wait(); }   /* the cuts are made one after the other */
    BeginTextureMode(s->to);
    const float x = (float)(s->used % COLS * CELL_W), y = (float)(s->used / COLS * CELL_H);
    SetTextureFilter(cell.texture, TEXTURE_FILTER_BILINEAR);
    DrawTexturePro(cell.texture, (Rectangle){ 0, 0, CELL_W * 2, -CELL_H * 2 }, (Rectangle){ x, y, CELL_W, CELL_H }, (Vector2){ 0 }, 0, WHITE);
    if (label[0]) DrawText(label, (int)x + 8, (int)y + 8, 16, RAYWHITE);
    EndTextureMode();
    if (++s->used == COLS * ROWS) flush(s);
}

static const char *const JOBS[] = { "child", "farmer", "carpenter", "woodcutter", "herbalist", "watch", "priest", "washer", "elder", "smith", "innkeeper", "librarian", "merchant", "weaver" };
static PersonAct plain(PersonClip clip) { return (PersonAct){ .clip = clip, .hands = CLIP_IDLE, .scale = 1.0f, .tempo = 1.0f, .near = true }; }

static void looks(Sheet *s)
{
    static Person p;
    for (int n = 0; n < NPC_COUNT + 2 * JOB_COUNT; ++n) {
        const int job = (n - NPC_COUNT) / 2;
        const bool settler = n < NPC_COUNT, female = (n - NPC_COUNT) % 2 == 1;
        const u32 age = job == JOB_CHILD ? 9 : job == JOB_ELDER ? 70 : 20 + (u32)n * 13 % 40;
        PersonLook l = settler ? person_look_settler((CampNpc)n) : person_look_villager((VillageJob)job, female, age, (u32)n * 7919u + 5u);
        PersonAct a = plain(CLIP_IDLE);
        if (job == JOB_CHILD && !settler) a.scale = 0.75f;
        person_dress(&p, &l);
        p.seen = false;
        for (int f = 0; f < 4; ++f) person_move(&p, &a, 1.0f, 0.016f);
        shoot(s, &p, &a, 25.0f, 3.3f * a.scale, 0.98f * a.scale, settler ? "settler" : JOBS[job]);
        shoot(s, &p, &a, n % 3 ? 155.0f : -8.0f, n % 3 ? 3.3f * a.scale : 1.25f, (n % 3 ? 0.98f : 1.58f) * a.scale, "");
    }
    flush(s);
    person_undress(&p);
}

/* Who shows a clip, and with what in their hands. */
static const struct { PersonClip clip; PersonTool tool, left; VillageJob job; bool female; } SHOWN[] = {
    { CLIP_IDLE, 0, 0, JOB_FARMER, false }, { CLIP_AKIMBO, 0, 0, JOB_INNKEEPER, true }, { CLIP_FOLDED, 0, 0, JOB_MERCHANT, false }, { CLIP_WALK, 0, 0, JOB_WEAVER, true }, { CLIP_RUN, 0, 0, JOB_CARPENTER, false },
    { CLIP_TALK, 0, 0, JOB_WEAVER, true }, { CLIP_LISTEN, 0, 0, JOB_FARMER, false }, { CLIP_QUARREL, 0, 0, JOB_INNKEEPER, false }, { CLIP_SCORN, 0, 0, JOB_WASHER, true }, { CLIP_WARM, 0, 0, JOB_MERCHANT, false }, { CLIP_PEACE, 0, 0, JOB_CARPENTER, false },
    { CLIP_HOE, PERSON_TOOL_HOE, 0, JOB_FARMER, false }, { CLIP_CHOP, PERSON_TOOL_AXE, 0, JOB_WOODCUTTER, false }, { CLIP_HAMMER, PERSON_TOOL_HAMMER, PERSON_TOOL_TONGS, JOB_SMITH, false }, { CLIP_GATHER, PERSON_TOOL_BASKET, 0, JOB_HERBALIST, true },
    { CLIP_SCRUB, 0, 0, JOB_WASHER, true }, { CLIP_PRAY, 0, 0, JOB_FARMER, false }, { CLIP_BLESS, 0, 0, JOB_PRIEST, false }, { CLIP_READ, 0, PERSON_TOOL_BOOK, JOB_LIBRARIAN, false }, { CLIP_WRITE, PERSON_TOOL_QUILL, 0, JOB_LIBRARIAN, false },
    { CLIP_STIR, PERSON_TOOL_LADLE, 0, JOB_INNKEEPER, true }, { CLIP_WEAVE, 0, 0, JOB_WEAVER, true }, { CLIP_CRY, 0, 0, JOB_MERCHANT, false }, { CLIP_BECKON, 0, 0, JOB_MERCHANT, true }, { CLIP_GUARD, PERSON_TOOL_SPEAR, 0, JOB_WATCH, false },
    { CLIP_EAT, 0, 0, JOB_FARMER, true }, { CLIP_DRINK, 0, 0, JOB_WOODCUTTER, false }, { CLIP_DANCE, 0, 0, JOB_WEAVER, true }, { CLIP_COWER, 0, 0, JOB_FARMER, false }, { CLIP_SLEEP, 0, 0, JOB_CARPENTER, false },
    { CLIP_CARRY_SHOULDER, 0, 0, JOB_FARMER, false }, { CLIP_CARRY_ARMS, 0, 0, JOB_WEAVER, true }, { CLIP_CARRY_PACK, 0, 0, JOB_MERCHANT, false }, { CLIP_CARRY_SIDE, PERSON_TOOL_BUCKET, 0, JOB_WASHER, true }, { CLIP_CARRY_STICK, PERSON_TOOL_STICK, 0, JOB_ELDER, false },
    { CLIP_GUARD, PERSON_TOOL_SPEAR, 0, JOB_WATCH, true },
};
#define SHOWN_COUNT ((int)(sizeof SHOWN / sizeof SHOWN[0]))

/* Walks in a circle where the clip is one of walking or carrying. */
static void step(Person *p, PersonAct *a, int n, int frame, float dt)
{
    const PersonClip clip = SHOWN[n].clip;
    const bool carries = clip >= CLIP_CARRY_SHOULDER || n == SHOWN_COUNT - 1, goes = carries || clip == CLIP_WALK || clip == CLIP_RUN;
    *a = plain(goes ? CLIP_IDLE : clip);
    a->tool = SHOWN[n].tool;
    a->left = SHOWN[n].left;
    if (carries) a->hands = clip;
    if (clip == CLIP_SLEEP) a->pos.y = 0.5f;
    if (goes) a->pos.z = (clip == CLIP_RUN ? 4.5f : 1.3f) * (float)frame * dt;
    person_move(p, a, (float)frame * dt, dt);
}

static void clips(Sheet *s)
{
    static Person p;
    for (int n = 0; n < SHOWN_COUNT; ++n) {
        PersonLook l = person_look_villager(SHOWN[n].job, SHOWN[n].female, SHOWN[n].job == JOB_ELDER ? 70 : 34, (u32)n * 977u + 3u);
        person_dress(&p, &l);
        memset((char *)&p + offsetof(Person, seen), 0, sizeof p - offsetof(Person, seen));
        PersonAct a;
        const float times[6] = { 0.6f, 1.0f, 1.4f, 1.9f, 2.6f, 3.5f };
        int f = 0;
        for (int k = 0; k < 6; ++k) {
            for (; (float)f / 30.0f < times[k]; ++f) step(&p, &a, n, f, 1.0f / 30.0f);
            shoot(s, &p, &a, k < 4 ? 35.0f : -50.0f, 3.9f, 0.95f, k ? "" : TextFormat("clip %d", (int)SHOWN[n].clip));
        }
    }
    flush(s);
    person_undress(&p);
}

static void film(const char *dir, int clip)
{
    static Person p;
    int n = 0;
    while (n < SHOWN_COUNT - 1 && (int)SHOWN[n].clip != clip) ++n;
    PersonLook l = person_look_villager(SHOWN[n].job, SHOWN[n].female, SHOWN[n].job == JOB_ELDER ? 70 : 34, (u32)n * 977u + 3u);
    person_dress(&p, &l);
    PersonAct a;
    for (int f = 0; f < 150; ++f) {
        step(&p, &a, n, f, 0.04f);
        for (int i = 0; i < (f ? 1 : 2 * PERSON_CUTS); ++i) { draw(&p, &a, 40.0f, 3.9f, 0.95f); figure_render_wait(); }
        Image i = LoadImageFromTexture(cell.texture);
        ImageFlipVertical(&i);
        ImageResize(&i, CELL_W, CELL_H);
        ExportImage(i, TextFormat("%s/film_%03d.png", dir, f));
        UnloadImage(i);
    }
    person_undress(&p);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: people_preview <output folder> looks|clips|film [low-poly | clip number]\n"); return 1; }
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(640, 480, "people");
    voxel_look_set(!(argc > 3 && strcmp(argv[3], "low-poly") == 0));
    Shader shader = shader_load(VS, FS);
    JobPool *jobs = jobs_create(3);
    figure_render_setup(shader, (Texture2D){ 0 }, jobs);
    person_render_load(jobs);
    culler = culler_create();
    cell = LoadRenderTexture(CELL_W * 2, CELL_H * 2);
    Sheet sheet = { LoadRenderTexture(CELL_W * COLS, CELL_H * ROWS), 0, 0, argv[1], argv[2] };
    if (strcmp(argv[2], "looks") == 0) looks(&sheet);
    else if (strcmp(argv[2], "clips") == 0) clips(&sheet);
    else film(argv[1], argc > 3 ? atoi(argv[3]) : 0);
    person_render_unload();
    jobs_destroy(jobs);
    CloseWindow();
    return 0;
}
