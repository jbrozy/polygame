#include "person_render.h"
#include "figure_render.h"
#include "../platform/jobs.h"

#include <math.h>
#include <raymath.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* From where on the blocks of the next cut do: a finer one is about a pixel wide. */
static const float CUT_FROM[PERSON_CUTS] = { 0.0f, 9.0f, 30.0f };
#define CUTS_AT_ONCE 8      /* in the making: the pool has a world to build too */
#define JOB_PRIORITY(cut) ((cut) == PERSON_CUTS - 1 ? 1 : 3)   /* nobody shows before their first one */

/* The clips are made for these speeds, like the mage's (metres a second). */
#define WALK_SPEED 1.2f
#define RUN_SPEED  6.0f
#define CLIP_RATE  60.0f    /* keyframes a second, as Raylib loads them */
#define CLIP_FADE  0.45f    /* seconds from one clip into the next */

static const char *const PIECE_FILES[PIECE_COUNT] = {
    NULL, "legs_hose", "legs_dress", "body_tunic", "body_dress", "body_robe", "body_coat",
    "over_bib", "over_apron_m", "over_apron_w", "over_tabard", "over_shawl", "over_fur", "over_cowl",
    "arms_sleeve", "arms_sleeve_w", "arms_rolled", "arms_rolled_w", "arms_wide", "arms_mail",
    "face_man", "face_broad", "face_lean", "face_woman", "face_matron", "face_child", "face_old",
    "hair_short", "hair_tousled", "hair_long", "hair_ring", "hair_braid", "hair_plaits", "hair_bun",
    "beard_short", "beard_full", "beard_long", "beard_plait",
    "hat_straw", "hat_felt", "hat_cap", "hat_helmet", "hat_hood", "hat_scarf", "hat_coif",
};
static const char *const TOOL_FILES[PERSON_TOOL_COUNT] = { NULL, "hoe", "hammer", "axe", "basket", "bucket", "spear", "stick", "ladle", "book", "quill", "tongs" };
static const char *const CLIP_NAMES[CLIP_COUNT] = {
    "idle", "akimbo", "folded", "walk", "run", "talk", "listen", "quarrel", "scorn", "warm", "peace",
    "hoe", "chop", "hammer", "gather", "scrub", "pray", "bless", "read", "write", "stir", "weave", "cry", "beckon", "guard",
    "eat", "drink", "dance", "cower", "sleep",
    "carry_shoulder", "carry_arms", "carry_pack", "carry_side", "carry_front", "carry_stick",
};

/* What the hands' clips take over: the right arm always. */
static const struct { bool left; float back, head; } HANDS[CLIP_COUNT] = {
    [CLIP_CARRY_SHOULDER] = { false, 0.8f, 0.8f }, [CLIP_CARRY_ARMS] = { true, 0.8f, 0.5f }, [CLIP_CARRY_PACK] = { true, 0.9f, 0.8f },
    [CLIP_CARRY_SIDE] = { false, 0.6f, 0.6f }, [CLIP_CARRY_FRONT] = { false, 0.0f, 0.0f }, [CLIP_CARRY_STICK] = { false, 0.5f, 0.3f }, [CLIP_GUARD] = { false, 0.0f, 0.0f },
};

typedef enum BoneGroup { GROUP_LEGS, GROUP_BACK, GROUP_HEAD, GROUP_ARM_L, GROUP_ARM_R } BoneGroup;

static struct {
    bool            loaded;
    JobPool        *jobs;
    int             in_work;
    double          last_cut;
    Model           piece[PIECE_COUNT];
    Model           tool_model[PERSON_TOOL_COUNT];
    FigurePart      tool[PERSON_TOOL_COUNT];
    Model           skeleton;
    ModelAnimation *anims;
    int             anim_count;
    const ModelAnimation *clip[CLIP_COUNT];
    Rig             rig;
    u8              group[PERSON_BONES];   /* BoneGroup */
    Matrix          unbind[PERSON_BONES];  /* from the model to the bone at rest */
    Transform       rest[PERSON_BONES];    /* in the space of the parent */
    Vector3         grip[2];               /* at rest: where the left and the right hand close */
    float           foot_rest;             /* the ankle's height */
    int root, hips, spine, chest, neck, head, tool_bone, hand[2], shoulder_r, sleeve[2], hair[2], beard[2], skirt[8][2];
    Limb leg[2];
} people;

/* ---------------------------------------------------------------- loading */

static Matrix matrix_of(Transform t)
{
    return MatrixMultiply(MatrixMultiply(MatrixScale(t.scale.x, t.scale.y, t.scale.z), QuaternionToMatrix(t.rotation)), MatrixTranslate(t.translation.x, t.translation.y, t.translation.z));
}

static BoneGroup group_of(const char *name)
{
    static const struct { const char *start; BoneGroup group; } OF[] = {
        { "spine", GROUP_BACK }, { "chest", GROUP_BACK }, { "neck", GROUP_HEAD }, { "head", GROUP_HEAD }, { "hair", GROUP_HEAD }, { "beard", GROUP_HEAD },
        { "upperarm.L", GROUP_ARM_L }, { "forearm.L", GROUP_ARM_L }, { "hand.L", GROUP_ARM_L }, { "fingers.L", GROUP_ARM_L }, { "sleeveL", GROUP_ARM_L },
        { "upperarm.R", GROUP_ARM_R }, { "forearm.R", GROUP_ARM_R }, { "hand.R", GROUP_ARM_R }, { "fingers.R", GROUP_ARM_R }, { "sleeveR", GROUP_ARM_R }, { "tool", GROUP_ARM_R },
    };
    for (size_t i = 0; i < sizeof OF / sizeof OF[0]; ++i) if (strncmp(name, OF[i].start, strlen(OF[i].start)) == 0) return OF[i].group;
    return GROUP_LEGS;
}

static bool load_skeleton(void)
{
    const char *path = TextFormat("%sassets/people/clips.glb", GetApplicationDirectory());
    if (!FileExists(path)) return false;
    people.skeleton = LoadModel(path);
    people.anims = LoadModelAnimations(path, &people.anim_count);
    const Model *m = &people.skeleton;
    if (m->skeleton.boneCount != PERSON_BONES) return false;
    for (int c = 0; c < CLIP_COUNT; ++c) {
        for (int i = 0; i < people.anim_count; ++i) if (strcmp(people.anims[i].name, CLIP_NAMES[c]) == 0) people.clip[c] = &people.anims[i];
        if (!people.clip[c]) { TraceLog(LOG_WARNING, "people: no clip %s", CLIP_NAMES[c]); return false; }
    }
    people.rig.count = PERSON_BONES;
    for (int k = 0; k < PERSON_BONES; ++k) {
        people.rig.parent[k] = m->skeleton.bones[k].parent;
        people.group[k] = (u8)group_of(m->skeleton.bones[k].name);
        people.unbind[k] = MatrixInvert(matrix_of(m->skeleton.bindPose[k]));
    }
    if (!rig_order(&people.rig)) return false;
    pose_to_local(&people.rig, m->skeleton.bindPose, people.rest);

    char name[24];
    bool ok = true;
#define BONE(field, ...) do { snprintf(name, sizeof name, __VA_ARGS__); people.field = rig_bone(m, name); ok &= people.field >= 0; } while (0)
    BONE(root, "root"); BONE(hips, "hips"); BONE(spine, "spine"); BONE(chest, "chest"); BONE(neck, "neck"); BONE(head, "head"); BONE(tool_bone, "tool"); BONE(shoulder_r, "upperarm.R");
    for (int i = 0; i < 2; ++i) {
        const char side = i ? 'R' : 'L';
        BONE(leg[i].upper, "thigh.%c", side); BONE(leg[i].lower, "shin.%c", side); BONE(leg[i].end, "foot.%c", side);
        BONE(hand[i], "hand.%c", side); BONE(sleeve[i], "sleeve%c_1", side); BONE(hair[i], "hair_%d", i + 1); BONE(beard[i], "beard_%d", i + 1);
    }
    for (int i = 0; i < 16; ++i) BONE(skirt[i / 2][i % 2], "skirt%d_%d", i / 2, i % 2 + 1);
#undef BONE
    if (!ok) return false;
    /* the tool's bone sits in the right grip; the left one mirrors it */
    people.grip[1] = m->skeleton.bindPose[people.tool_bone].translation;
    people.grip[0] = (Vector3){ -people.grip[1].x, people.grip[1].y, people.grip[1].z };
    people.foot_rest = m->skeleton.bindPose[people.leg[0].end].translation.y;
    return true;
}

/* The colours of loose triangles, painted as the blocks would be. */
static void paint_facets(const float *vertices, unsigned char *colors, int count, const FigurePaint *paint)
{
    for (int v = 0; v + 2 < count; v += 3) {
        const Vector3 *p = (const Vector3 *)&vertices[v * 3];
        const Vector3 normal = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(p[1], p[0]), Vector3Subtract(p[2], p[0])));
        Vector3 c = { colors[v * 4], colors[v * 4 + 1], colors[v * 4 + 2] };
        figure_paint_side(paint, colors[v * 4 + 3], Vector3Scale(Vector3Add(p[0], Vector3Add(p[1], p[2])), 1.0f / 3.0f), normal, &c);
        for (int k = 0; k < 3; ++k) {
            unsigned char *to = &colors[(v + k) * 4];
            to[0] = (unsigned char)Clamp(c.x, 0.0f, 255.0f); to[1] = (unsigned char)Clamp(c.y, 0.0f, 255.0f); to[2] = (unsigned char)Clamp(c.z, 0.0f, 255.0f); to[3] = 255;
        }
    }
}

/* Loose triangles, so that every facet has one colour. */
static Mesh loose(const Model *from, int meshes)
{
    int n = 0;
    for (int i = 0; i < meshes; ++i) n += from->meshes[i].triangleCount * 3;
    Mesh m = { .vertexCount = n, .triangleCount = n / 3 };
    m.vertices = malloc((size_t)n * 3 * sizeof(float));
    m.normals = malloc((size_t)n * 3 * sizeof(float));
    m.colors = malloc((size_t)n * 4);
    m.boneIndices = calloc((size_t)n * 4, 1);
    m.boneWeights = calloc((size_t)n * 4, sizeof(float));
    if (!m.vertices || !m.normals || !m.colors || !m.boneIndices || !m.boneWeights) { free(m.vertices); free(m.normals); free(m.colors); free(m.boneIndices); free(m.boneWeights); return (Mesh){ 0 }; }
    int v = 0;
    for (int i = 0; i < meshes; ++i) {
        const Mesh *s = &from->meshes[i];
        for (int k = 0; k < s->triangleCount * 3; ++k, ++v) {
            const int at = s->indices ? s->indices[k] : k;
            memcpy(&m.vertices[v * 3], &s->vertices[at * 3], 3 * sizeof(float));
            memcpy(&m.normals[v * 3], &s->normals[at * 3], 3 * sizeof(float));
            memcpy(&m.colors[v * 4], &s->colors[at * 4], 4);
            if (!s->boneIndices) continue;
            memcpy(&m.boneIndices[v * 4], &s->boneIndices[at * 4], 4);
            memcpy(&m.boneWeights[v * 4], &s->boneWeights[at * 4], 4 * sizeof(float));
        }
    }
    return m;
}

void person_render_load(JobPool *jobs)
{
    people.jobs = jobs;
    bool ok = load_skeleton();
    for (int i = 1; i < PIECE_COUNT && ok; ++i) {
        const char *path = TextFormat("%sassets/people/%s.glb", GetApplicationDirectory(), PIECE_FILES[i]);
        ok = FileExists(path);
        if (!ok) { TraceLog(LOG_WARNING, "missing model %s", path); break; }
        people.piece[i] = LoadModel(path);
        ok = people.piece[i].meshCount == 1 && people.piece[i].skeleton.boneCount == PERSON_BONES && people.piece[i].meshes[0].colors;
    }
    const FigurePaint plain = figure_paint_of(1, GARB_PLAIN, false, 30);
    for (int i = 1; i < PERSON_TOOL_COUNT && ok; ++i) {
        ok = figure_load(&people.tool_model[i], TextFormat("people/tool_%s.glb", TOOL_FILES[i]));
        Mesh *m = ok ? &people.tool_model[i].meshes[0] : NULL;
        if (!m || m->vertexCount != m->triangleCount * 3 || !m->colors) continue;   /* loose triangles, as made */
        paint_facets(m->vertices, m->colors, m->vertexCount, &plain);
        UpdateMeshBuffer(*m, 3, m->colors, m->vertexCount * 4, 0);
        people.tool[i].facets = &people.tool_model[i];
    }
    people.loaded = ok;
    if (!ok) TraceLog(LOG_WARNING, "people: models missing, drawing placeholders");
}

void person_render_unload(void)
{
    figure_render_wait();
    for (int i = 1; i < PIECE_COUNT; ++i) if (people.piece[i].meshCount) UnloadModel(people.piece[i]);
    for (int i = 1; i < PERSON_TOOL_COUNT; ++i) { figure_part_free(&people.tool[i]); if (people.tool_model[i].meshCount) UnloadModel(people.tool_model[i]); }
    if (people.anims) UnloadModelAnimations(people.anims, people.anim_count);
    if (people.skeleton.meshCount) UnloadModel(people.skeleton);
    memset(&people, 0, sizeof people);
}

/* ---------------------------------------------------------------- clothes */

struct PersonJob {
    Person     *person;     /* NULL: they have changed, or are gone */
    PersonPart  part;
    int         cut;
    Model       model;      /* the pieces, borrowed */
    Mesh        meshes[4];
    FigurePaint paint;
    StaticPack *pack;
};

static void put_on(Model *m, u8 piece) { if (piece) m->meshes[m->meshCount++] = people.piece[piece].meshes[0]; }

/* The pieces of a part as one model of up to four meshes. */
static Model model_of(const PersonLook *l, PersonPart part, Mesh meshes[4])
{
    Model m = { .transform = MatrixIdentity(), .meshes = meshes, .skeleton = people.skeleton.skeleton };
    switch (part) {
    case PERSON_BODY: put_on(&m, l->legs); put_on(&m, l->body); put_on(&m, l->over[0]); put_on(&m, l->over[1]); break;
    case PERSON_HEAD: put_on(&m, l->face); put_on(&m, l->hair); put_on(&m, l->beard); put_on(&m, l->hat); break;
    default:          put_on(&m, l->arms); break;
    }
    return m;
}

static void job_run(void *data, int worker)
{
    (void)worker;
    PersonJob *j = data;
    j->model.meshes = j->meshes;
    const float block = FIGURE_BLOCK * (float)(1 << j->cut);
    Mesh mesh = voxel_person_mesh(&j->model, block, &(VoxelPaint){ figure_paint_side, &j->paint });
    j->pack = static_mesh_pack(&mesh, (StaticGrid){ .cells = 1, .block = block, .vary = VOXEL_VARY_FIGURE });
}

static void job_done(void *data)
{
    PersonJob *j = data;
    people.in_work--;
    if (j->person) {
        j->person->job[j->part] = NULL;
        j->person->cut[j->part][j->cut] = static_mesh_upload(j->pack);
    } else static_mesh_discard(j->pack);
    free(j);
}

static void make(Person *p, PersonPart part, int cut)
{
    if (p->job[part] || p->tried[part][cut] || people.in_work >= CUTS_AT_ONCE) return;
    if (!people.jobs && GetTime() - people.last_cut < 0.03) return;   /* the browser cuts between two frames: one at a time */
    PersonJob *j = calloc(1, sizeof *j);
    if (!j) return;
    *j = (PersonJob){ .person = p, .part = part, .cut = cut, .paint = p->look.paint };
    j->model = model_of(&p->look, part, j->meshes);
    p->job[part] = j;
    p->tried[part][cut] = true;
    people.in_work++;
    if (!people.jobs) {
        job_run(j, 0);
        job_done(j);
        people.last_cut = GetTime();
    } else if (!jobs_submit(people.jobs, JOB_PRIORITY(cut), job_run, job_done, j)) {   /* full: again next frame */
        p->job[part] = NULL;
        p->tried[part][cut] = false;
        people.in_work--;
        free(j);
    }
}

void person_undress(Person *p)
{
    for (int part = 0; part < PERSON_PARTS; ++part) {
        if (p->job[part]) p->job[part]->person = NULL;
        p->job[part] = NULL;
        for (int c = 0; c < PERSON_CUTS; ++c) {
            if (p->cut[part][c]) static_mesh_free(p->cut[part][c]);
            p->cut[part][c] = NULL;
            p->tried[part][c] = false;
        }
    }
    if (p->facets) static_mesh_free(p->facets);
    p->facets = NULL;
    p->dressed = false;
}

void person_dress(Person *p, const PersonLook *look)
{
    if (p->dressed && memcmp(&p->look, look, sizeof *look) == 0) return;
    person_undress(p);
    p->look = *look;
    p->dressed = true;
}

/* ----------------------------------------------------------------- motion */

static float wrap_pi(float a)
{
    while (a > PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}

static float smooth01(float t) { t = Clamp(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
static float toward(float from, float to, float most) { return from + Clamp(to - from, -most, most); }

static float last_frame(PersonClip c) { return (float)(people.clip[c]->keyframeCount - 1); }
static void  sample(PersonClip c, float frame, Transform *out) { pose_sample(people.clip[c], frame, true, out, PERSON_BONES); }

/* The heading, the speed and the leans that come of them: a start leans
 * forwards, a stop back, a turn inwards. */
static float move_body(Person *p, const PersonAct *a, float dt)
{
    Vector3 v = { 0 };
    if (p->seen && dt > 0.0f) v = (Vector3){ (a->pos.x - p->at.x) / dt, 0.0f, (a->pos.z - p->at.z) / dt };
    if (Vector3Length(v) > 8.0f || a->clip == CLIP_SLEEP) v = (Vector3){ 0 };   /* a slot used again, rolling into bed: no lunge */
    const float was = Vector3Length(p->velocity);
    p->velocity = Vector3Lerp(p->velocity, v, Clamp(dt * 8.0f, 0.0f, 1.0f));
    const float speed = Vector3Length(p->velocity), speed_up = dt > 0.0f ? (speed - was) / dt : 0.0f;

    float want = a->yaw;
    if (p->yaw.init) want = p->yaw.y + wrap_pi(want - p->yaw.y);   /* the short way round */
    spring2(&p->yaw, want, dt, speed > 0.3f ? 1.3f : 0.9f, 0.85f, 0.0f);
    const bool lies = p->clip == CLIP_SLEEP;
    spring2(&p->pitch, lies ? 0.0f : Clamp(speed_up * 3.0f, -7.0f, 8.0f), dt, 1.8f, 0.55f, 0.0f);
    spring2(&p->roll, lies ? 0.0f : Clamp(-p->yaw.v * speed * 2.2f, -8.0f, 8.0f), dt, 1.5f, 0.6f, 0.0f);
    return speed / a->scale;
}

/* What they do, and on the way there the walk that belongs to the speed. */
static void pose_clips(Person *p, const PersonAct *a, float speed, float dt, Transform *pose)
{
    Transform walk[PERSON_BONES], run[PERSON_BONES];
    if (a->clip != p->clip) {
        memcpy(p->from, p->deed, sizeof p->from);
        p->clip = a->clip;
        p->time = p->fade = 0.0f;
    }
    p->time += dt * a->tempo;
    p->fade = fminf(p->fade + dt / CLIP_FADE, 1.0f);
    sample(p->clip, p->time * CLIP_RATE, p->deed);
    if (p->fade < 1.0f) pose_blend(p->deed, p->from, p->deed, smooth01(p->fade), PERSON_BONES);

    /* walk and run share the phase, and the stride's length is blended with
     * the poses, so every mix keeps the planted foot still on the ground */
    p->gait += (Clamp(speed / 0.6f, 0.0f, 1.0f) - p->gait) * Clamp(dt * 9.0f, 0.0f, 1.0f);
    p->run += (Clamp((speed - WALK_SPEED * 1.25f) / (RUN_SPEED - WALK_SPEED * 1.25f), 0.0f, 1.0f) - p->run) * Clamp(dt * 8.0f, 0.0f, 1.0f);
    const float cycle = Lerp(last_frame(CLIP_WALK) * WALK_SPEED, last_frame(CLIP_RUN) * RUN_SPEED, p->run) / CLIP_RATE;
    p->stride = fmodf(p->stride + fmaxf(speed, 0.35f * p->gait) * dt / cycle, 1.0f);
    if (p->gait < 0.002f) { memcpy(pose, p->deed, sizeof p->deed); return; }
    sample(CLIP_WALK, p->stride * last_frame(CLIP_WALK), walk);
    if (p->run > 0.001f) {
        sample(CLIP_RUN, p->stride * last_frame(CLIP_RUN), run);
        pose_blend(walk, walk, run, p->run, PERSON_BONES);
    }
    pose_blend(pose, p->deed, walk, p->gait, PERSON_BONES);
}

/* A load, a stick or a spear keeps its hand whatever the rest does. */
static void lay_hands(Person *p, const PersonAct *a, float dt, Transform *local)
{
    if (p->hands != a->hands) {   /* first let go of the last thing */
        p->hands_weight = toward(p->hands_weight, 0.0f, dt * 5.0f);
        if (p->hands_weight <= 0.0f || p->hands == CLIP_IDLE) { p->hands = a->hands; p->hands_time = p->hands_weight = 0.0f; }
    } else p->hands_weight = toward(p->hands_weight, p->hands == CLIP_IDLE ? 0.0f : 1.0f, dt * 4.0f);
    if (p->hands == CLIP_IDLE || p->hands_weight <= 0.0f) return;
    p->hands_time += dt;
    Transform held[PERSON_BONES], held_local[PERSON_BONES];
    sample(p->hands, p->hands == CLIP_CARRY_STICK ? p->stride * last_frame(p->hands) : p->hands_time * CLIP_RATE, held);
    pose_to_local(&people.rig, held, held_local);
    const float w = smooth01(p->hands_weight);
    const float share[] = { [GROUP_LEGS] = 0.0f, [GROUP_BACK] = HANDS[p->hands].back, [GROUP_HEAD] = HANDS[p->hands].head, [GROUP_ARM_L] = HANDS[p->hands].left, [GROUP_ARM_R] = 1.0f };
    for (int k = 0; k < PERSON_BONES; ++k) {
        const float t = share[people.group[k]] * w;
        if (t <= 0.0f) continue;
        local[k].rotation = QuaternionSlerp(local[k].rotation, held_local[k].rotation, t);
        local[k].translation = Vector3Lerp(local[k].translation, held_local[k].translation, t);
    }
}

/* How far (degrees) the legs hold the skirt out in front of `round`: the
 * thighs its upper half, the shins the lower one. */
static void skirt_on_legs(const Transform *model, float round, float out[2])
{
    const Quaternion level = QuaternionInvert(model[people.hips].rotation);
    const float ox = sinf(round), oz = cosf(round);
    out[0] = out[1] = 0.0f;
    for (int i = 0; i < 2; ++i) {
        const Vector3 knee = Vector3RotateByQuaternion(Vector3Subtract(model[people.leg[i].lower].translation, model[people.leg[i].upper].translation), level);
        const Vector3 foot = Vector3RotateByQuaternion(Vector3Subtract(model[people.leg[i].end].translation, model[people.leg[i].upper].translation), level);
        out[0] = fmaxf(out[0], atan2f(knee.x * ox + knee.z * oz, fmaxf(-knee.y, 0.08f)) * RAD2DEG - 14.0f);
        out[1] = fmaxf(out[1], atan2f(foot.x * ox + foot.z * oz + 0.05f, fmaxf(-foot.y, 0.20f)) * RAD2DEG - 12.0f);
    }
    out[0] = fminf(out[0], 38.0f);   /* kneeling clips lay the skirt out themselves */
    out[1] = Clamp(out[1], out[0] * 0.9f, 32.0f + out[0] * 0.2f);   /* cloth does not curl in under a knee */
}

/* Skirts, sleeves, hair and beards on springs, as the mage's (mage_render.c
 * update_fabric). The clips carry what walking and wind do to them already;
 * this is what the clips cannot know: starts, stops, turns and gusts. */
static void move_cloth(Person *p, const PersonAct *a, const Transform *model, Transform *local, Vector3 was, float time, float dt)
{
    const float yaw = p->yaw.y;
    const Vector3 forward = { sinf(yaw), 0.0f, cosf(yaw) }, right = { -cosf(yaw), 0.0f, sinf(yaw) };
    Vector3 push = dt > 0.0005f ? Vector3Scale(Vector3Subtract(p->velocity, was), 1.0f / dt) : (Vector3){ 0 };
    const float ahead = Clamp(Vector3DotProduct(push, forward), -20.0f, 20.0f), aside = Clamp(Vector3DotProduct(push, right), -20.0f, 20.0f);
    const float gust = 0.5f + 0.5f * sinf(time * 0.85f + p->at.x) * cosf(time * 0.37f + p->at.z), from = 0.65f + 0.45f * sinf(time * 0.23f) - yaw;
    const float blows = a->ground.height ? 1.5f + 4.5f * gust : 0.4f, wind_x = sinf(from) * blows, wind_z = cosf(from) * blows;   /* hardly any indoors */
    const float turn = Clamp(p->yaw.v, -5.0f, 5.0f);
    const float drag_x = -ahead * 1.1f - p->run * 9.0f, drag_z = aside * 1.0f + turn * 3.0f, spin = fabsf(turn) * 2.4f;

#define BEND(bone, node, above) cloth_bend(&people.rig, model, local, bone, node, above)
    for (int i = 0; i < 8; ++i) {
        const float round = (float)i * (2.0f * PI / 8.0f), ox = sinf(round), oz = cosf(round);
        const float ripple = sinf(time * 2.8f + round * 2.0f + p->at.x) * (0.8f + 2.0f * gust), out = spin + fmaxf(ripple, 0.0f);
        ClothNode *n = p->skirt[i];
        cloth_step(&n[0], drag_x + wind_z * 0.5f + oz * out * 0.5f, drag_z + wind_x * 0.5f - ox * out * 0.5f, 58.0f, 7.2f, 26.0f, dt);
        cloth_step(&n[1], n[0].x + drag_x * 0.5f + wind_z * 0.8f + oz * out * 0.8f, n[0].z + drag_z * 0.5f + wind_x * 0.8f - ox * out * 0.8f, 34.0f, 5.0f, 38.0f, dt);
        float legs[2];   /* the springs know nothing of them */
        ClothNode held[2] = { n[0], n[1] };
        skirt_on_legs(model, round + PI / 8.0f, legs);
        const float hx = -cosf(round + PI / 8.0f), hz = sinf(round + PI / 8.0f);   /* outwards */
        for (int k = 0; k < 2; ++k) {
            const float more = legs[k] - fmaxf(n[k].x * hx + n[k].z * hz, 0.0f);
            if (more > 0.0f) { held[k].x += hx * more; held[k].z += hz * more; }
        }
        BEND(people.skirt[i][0], &held[0], NULL);
        BEND(people.skirt[i][1], &held[1], &held[0]);
    }
    for (int i = 0; i < 2; ++i) {
        cloth_step(&p->sleeve[i], drag_x * 0.6f + wind_z * 0.4f, drag_z * 0.6f + wind_x * 0.4f, 46.0f, 6.2f, 30.0f, dt);
        BEND(people.sleeve[i], &p->sleeve[i], NULL);
    }
    ClothNode *chain[2] = { p->hair, p->beard };
    const int *bones[2] = { people.hair, people.beard };
    for (int i = 0; i < 2; ++i) {
        cloth_step(&chain[i][0], drag_x * 0.5f + wind_z * 0.5f, drag_z * 0.6f + wind_x * 0.5f, 64.0f, 7.0f, 22.0f, dt);
        cloth_step(&chain[i][1], chain[i][0].x * 1.1f + wind_z * 0.7f, chain[i][0].z * 1.1f + wind_x * 0.7f, 38.0f, 5.2f, 32.0f, dt);
        BEND(bones[i][0], &chain[i][0], NULL);
        BEND(bones[i][1], &chain[i][1], &chain[i][0]);
    }
#undef BEND
}

/* The head follows with its eyes; it takes back what the clip does with it. */
static void turn_head(Person *p, const PersonAct *a, const Transform *model, Transform *local, float dt)
{
    float yaw = 0.0f, pitch = 0.0f;
    bool sees = a->looks;
    if (sees) {
        const Vector3 to = Vector3Subtract(a->look_at, (Vector3){ p->at.x, p->at.y + 1.6f * a->scale, p->at.z });
        yaw = wrap_pi(atan2f(to.x, to.z) - p->yaw.y);
        pitch = Clamp(-atan2f(to.y, hypotf(to.x, to.z)), -0.6f, 0.5f);
        sees = fabsf(yaw) < 1.9f;   /* nobody looks through the back of their head */
        yaw = Clamp(yaw, -1.2f, 1.2f);
    }
    const float ease = Clamp(dt * 4.5f, 0.0f, 1.0f);
    p->attention += ((sees ? 1.0f : 0.0f) - p->attention) * ease;
    p->look_yaw += ((sees ? yaw : 0.0f) - p->look_yaw) * ease;
    p->look_pitch += ((sees ? pitch : 0.0f) - p->look_pitch) * ease;
    if (p->attention < 0.002f) return;
    local[people.neck].rotation = QuaternionSlerp(local[people.neck].rotation, people.rest[people.neck].rotation, p->attention * 0.7f);
    local[people.head].rotation = QuaternionSlerp(local[people.head].rotation, people.rest[people.head].rotation, p->attention * 0.7f);
    const struct { int bone; float share; } CHAIN[3] = { { people.chest, 0.18f }, { people.neck, 0.32f }, { people.head, 0.50f } };
    for (int i = 0; i < 3; ++i) {
        pose_turn(&people.rig, model, local, CHAIN[i].bone, quat_axis(1, 0, 0, p->look_pitch * RAD2DEG * CHAIN[i].share));
        pose_turn(&people.rig, model, local, CHAIN[i].bone, quat_axis(0, 1, 0, p->look_yaw * RAD2DEG * CHAIN[i].share));
    }
}

/* Where the body stands and, for each foot, the ground under it: the pelvis
 * sinks until the lower foot reaches, and takes steps softly. */
static void find_ground(Person *p, const PersonAct *a, const Transform *pose, float dt, float under[2])
{
    const bool probes = a->near && a->ground.height;
    const float line = probes ? ground_height(a->ground, a->pos.x, a->pos.y, a->pos.z, NULL) : a->pos.y;
    under[0] = under[1] = line;
    float sole[2] = { line, line };
    for (int i = 0; i < 2; ++i) {
        if (!probes) { p->tread[i].on = false; continue; }
        const Vector3 foot = Vector3Scale(Vector3RotateByAxisAngle(pose[people.leg[i].end].translation, (Vector3){ 0, 1, 0 }, p->yaw.y), a->scale);
        const float lift = pose[people.leg[i].end].translation.y - people.foot_rest;
        under[i] = a->ground.block_top ? tread_step(&p->tread[i], a->ground, (Vector2){ a->pos.x + foot.x, a->pos.z + foot.z }, a->pos.y, p->yaw.y, lift, line, dt, &sole[i])
                                       : ground_height(a->ground, a->pos.x + foot.x, a->pos.y, a->pos.z + foot.z, NULL);
        under[i] = fmaxf(under[i], a->ground.block_top ? sole[i] : under[i]);
    }
    const float rise = Clamp(fminf(under[0], under[1]) - line, -0.45f, 0.3f), jump = line - p->line;
    if (fabsf(jump) > 10.0f * dt) p->body_y.y -= jump;   /* onto another floor */
    p->line = line;
    if (!p->seen || fabsf(rise - p->body_y.y) > 1.0f) spring2_reset(&p->body_y, rise, 0.0f);
    spring2(&p->body_y, rise, dt, 3.0f, 0.7f, 0.0f);
    p->at = (Vector3){ a->pos.x, line + p->body_y.y, a->pos.z };
}

void person_move(Person *p, const PersonAct *a, float time, float dt)
{
    if (!people.loaded) { p->at = a->pos; p->seen = true; return; }
    if (!p->seen) {   /* no two begin alike */
        p->clip = a->clip;
        p->hands = a->hands;
        p->hands_weight = p->fade = 1.0f;
        p->hands_time = p->gait = p->run = 0.0f;
        p->time = fabsf(fmodf(a->pos.x * 7.3f + a->pos.z * 3.1f, 40.0f));
        p->velocity = (Vector3){ 0 };
        p->yaw.init = p->pitch.init = p->roll.init = false;
        p->tread[0].on = p->tread[1].on = false;
        p->line = a->pos.y;
        memset(p->skirt, 0, sizeof p->skirt); memset(p->sleeve, 0, sizeof p->sleeve); memset(p->hair, 0, sizeof p->hair); memset(p->beard, 0, sizeof p->beard);
    }
    Transform pose[PERSON_BONES], local[PERSON_BONES], feet[2];
    const Vector3 was = p->velocity;
    const float speed = move_body(p, a, dt);
    if (a->hidden) {
        p->time += dt * a->tempo;
        p->stride = fmodf(p->stride + speed * dt / WALK_SPEED, 1.0f);
        p->at = a->pos;
        p->seen = true;
        return;
    }
    pose_clips(p, a, speed, dt, pose);
    for (int i = 0; i < 2; ++i) feet[i] = pose[people.leg[i].end];
    float under[2];
    find_ground(p, a, pose, dt, under);

    /* bend the hierarchy: a bent back carries the arms */
    const Rig *rig = &people.rig;
    pose_to_local(rig, pose, local);
    lay_hands(p, a, dt, local);
    const float idle = 1.0f - p->gait, reel = a->reel * (0.5f + 0.5f * p->gait);
    pose_turn(rig, pose, local, people.hips, quat_axis(1, 0, 0, p->pitch.y + 3.5f * reel * sinf(time * 0.7f + a->pos.x * 0.1f)));
    pose_turn(rig, pose, local, people.hips, quat_axis(0, 0, 1, p->roll.y + 7.0f * reel * sinf(time * 1.1f)));
    pose_turn(rig, pose, local, people.spine, quat_axis(1, 0, 0, a->stoop * 0.6f));
    pose_turn(rig, pose, local, people.chest, quat_axis(1, 0, 0, a->stoop * 0.4f));
    pose_turn(rig, pose, local, people.neck, quat_axis(1, 0, 0, -a->stoop * 0.6f - p->pitch.y * 0.6f));
    pose_turn(rig, pose, local, people.neck, quat_axis(0, 0, 1, -p->roll.y * 0.6f));
    pose_turn(rig, pose, local, people.chest, quat_axis(0, 1, 0, Clamp(p->yaw.v, -4.0f, 4.0f) * 1.8f * idle));   /* a turn starts at the shoulders */
    turn_head(p, a, pose, local, dt);
    if (a->near && a->clip != CLIP_SLEEP) move_cloth(p, a, pose, local, was, time, dt);
    const float child = 1.0f + 0.55f * Clamp(1.0f - a->scale, 0.0f, 0.5f) * (a->scale < 0.86f);
    local[people.head].scale = (Vector3){ child, child, child };
    pose_to_model(rig, local, pose);

    for (int i = 0; i < 2; ++i) {   /* the feet stay where the clip has them, on the ground that is there */
        Vector3 target = feet[i].translation;
        target.y += (under[i] - p->at.y) / a->scale;
        solve_limb(pose, people.leg[i], target);
        pose[people.leg[i].end].rotation = feet[i].rotation;
    }
    for (int k = 0; k < PERSON_BONES; ++k) p->bone[k] = MatrixMultiply(people.unbind[k], matrix_of(pose[k]));
    p->world = MatrixMultiply(MatrixMultiply(MatrixScale(a->scale, a->scale, a->scale), MatrixRotateY(p->yaw.y)), MatrixTranslate(p->at.x, p->at.y, p->at.z));
    p->seen = true;
}

/* ---------------------------------------------------------------- drawing */

static Vector3 joint(const Person *p, int bone, Vector3 at_rest) { return Vector3Transform(at_rest, MatrixMultiply(p->bone[bone], p->world)); }
static Vector3 rest_of(int bone) { return people.skeleton.skeleton.bindPose[bone].translation; }

/* The cut to show, and the making of a better one. */
static const StaticMesh *blocks_of(Person *p, PersonPart part, float distance)
{
    if (!people.jobs) distance *= 1.8f;
    int want = PERSON_CUTS - 1;
    while (want > 0 && distance < CUT_FROM[want]) --want;
    for (int c = 0; c < want; ++c)   /* fine cuts are big: only who is near keeps them */
        if (p->cut[part][c] && p->cut[part][want] && distance > CUT_FROM[c + 1] * 1.5f) {
            static_mesh_free(p->cut[part][c]);
            p->cut[part][c] = NULL;
            p->tried[part][c] = false;
        }
    const StaticMesh *m = p->cut[part][want];
    for (int c = 0; c < PERSON_CUTS && !m; ++c) m = p->cut[part][c];
    make(p, part, m ? want : PERSON_CUTS - 1);   /* a coarse one is there at once */
    return m;
}

static void draw_tool(PersonTool tool, const Culler *culler, Matrix at)
{
    if (tool == PERSON_TOOL_NONE || !people.tool[tool].facets) return;
    figure_begin();
    figure_draw(&people.tool[tool], culler, at, WHITE);
    figure_end();
}

void person_draw(Person *p, const PersonAct *a, const Culler *culler)
{
    if (!people.loaded || !p->dressed) { DrawCylinder(a->pos, 0.2f, 0.3f, 1.7f * a->scale, 6, (Color){ 110, 90, 70, 255 }); return; }
    const Vector3 at = { p->world.m12, p->world.m13, p->world.m14 };
    const float reach = 1.3f * a->scale;
    if (!culler_sees(culler, (BoundingBox){ { at.x - reach, at.y - 0.3f, at.z - reach }, { at.x + reach, at.y + 2.3f * a->scale, at.z + reach } })) return;
    const float distance = Vector3Distance(culler_eye(culler), at);

    if (!voxel_look() && !p->facets) {
        Mesh meshes[12];
        Model all = { .meshes = meshes };
        for (int part = 0; part < PERSON_PARTS; ++part) all.meshCount += model_of(&p->look, (PersonPart)part, &meshes[all.meshCount]).meshCount;
        Mesh m = loose(&all, all.meshCount);
        paint_facets(m.vertices, m.colors, m.vertexCount, &p->look.paint);
        p->facets = static_mesh_upload(static_mesh_pack(&m, (StaticGrid){ .cells = 1 }));
    }
    figure_begin_meshes();
    static_mesh_pose(p->bone);
    if (!voxel_look()) static_mesh_draw_skinned(p->facets, p->world, WHITE);
    else for (int part = 0; part < PERSON_PARTS; ++part) static_mesh_draw_skinned(blocks_of(p, (PersonPart)part, distance), p->world, WHITE);
    static_mesh_end();

    const Vector3 grip = people.grip[1];
    draw_tool(a->tool, culler, MatrixMultiply(MatrixMultiply(MatrixTranslate(grip.x, grip.y, grip.z), p->bone[people.tool_bone]), p->world));
    if (a->left != PERSON_TOOL_NONE) {   /* a book lies open towards the reader, tongs point ahead */
        const Vector3 hand = Vector3Transform(people.grip[0], p->bone[people.hand[0]]);
        const Matrix turn = a->left == PERSON_TOOL_BOOK ? MatrixMultiply(MatrixRotateX(-0.6f), MatrixTranslate(-0.02f, 0.03f, 0.02f)) : MatrixRotateX(1.7f);
        draw_tool(a->left, culler, MatrixMultiply(MatrixMultiply(turn, MatrixTranslate(hand.x, hand.y, hand.z)), p->world));
    }
}

Matrix person_hold(const Person *p, PersonHold where)
{
    if (!people.loaded) return MatrixTranslate(p->at.x, p->at.y + 1.0f, p->at.z);
    const Matrix upright = { p->world.m0, p->world.m4, p->world.m8, 0, p->world.m1, p->world.m5, p->world.m9, 0, p->world.m2, p->world.m6, p->world.m10, 0, 0, 0, 0, 1 };
    const Vector3 right = joint(p, people.tool_bone, people.grip[1]), left = joint(p, people.hand[0], people.grip[0]);
    Vector3 at = right;
    if (where == PERSON_HOLD_BACK) return MatrixMultiply(MatrixMultiply(MatrixTranslate(0.0f, 1.36f, -0.27f), p->bone[people.chest]), p->world);
    if (where == PERSON_HOLD_SHOULDER) at = Vector3Add(joint(p, people.shoulder_r, rest_of(people.shoulder_r)), Vector3Transform((Vector3){ -0.11f, 0.17f, 0.0f }, upright));
    if (where == PERSON_HOLD_ARMS) at = Vector3Add(Vector3Lerp(right, left, 0.5f), (Vector3){ 0, 0.05f, 0 });
    return MatrixMultiply(upright, MatrixTranslate(at.x, at.y, at.z));
}

Vector3 person_crown(const Person *p)
{
    if (!people.loaded) return (Vector3){ p->at.x, p->at.y + 1.9f, p->at.z };
    Vector3 head = joint(p, people.head, Vector3Add(rest_of(people.head), (Vector3){ 0, 0.3f, 0 }));
    return (Vector3){ head.x, head.y + 0.12f, head.z };
}
