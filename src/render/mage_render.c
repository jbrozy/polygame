#include "mage_render.h"
#include "body_pose.h"
#include "spring.h"
#include "voxel.h"
#include "../sim/age.h"
#include "../sim/character.h"
#include "../sim/spells.h"
#include "../sim/tuning.h"

#include <raymath.h>
#include <stdlib.h>
#include <string.h>

#define STAGE_COUNT 8
static const int STAGE_AGES[STAGE_COUNT] = { 16, 22, 30, 40, 50, 60, 72, 90 };

typedef MageClip Clip;
static const char *CLIP_NAMES[MAGE_CLIP_COUNT] = { "idle", "walk", "run", "dash", "jump", "cast_bolt", "slam", "hit", "death" };

/* Ground speeds the clips were authored for: at these the planted foot moves
 * exactly as fast as the ground under it, so nothing slides. Measured from the
 * foot bones (walk: 2 cm a frame, run: 10 cm a frame). */
#define WALK_SPEED   1.2f
#define RUN_SPEED    6.0f
#define LINE_LEAP    10.0f  /* metres per second: faster, and the ground under him is another one */
#define ACTION_BLEND_IN  2.5f  /* frames: attacks strike within a few frames */
#define ACTION_BLEND_OUT 6.0f

typedef struct BlocksJob {
    MageRenderer *owner;       /* NULL once it is gone; main thread only */
    Model         rest;        /* its own copy: the owner goes on ageing */
    float         age;
    MageOutfit    outfit;
    VoxelSkin    *made;
} BlocksJob;

typedef struct Stage {
    Model           model;
    ModelAnimation *anims;
    int             anim_count;
    int             clip[MAGE_CLIP_COUNT];  /* index into anims, -1 if missing */
} Stage;

/* A one-shot clip started on a sim tick: casts, dash, hit. */
typedef struct Action {
    Clip clip;
    i64  start_tick;   /* -1 = none */
    bool full_body;    /* dash and death take the legs too */
} Action;

/* One leg for the foot IK. */
typedef struct Leg {
    int        thigh, shin, foot;
    Quaternion tilt;      /* smoothed: turns the foot onto the slope under it */
    Tread      tread;     /* on blocks */
} Leg;

struct MageRenderer {
    Stage stages[STAGE_COUNT];
    Stage now;                 /* stage 0's copy, rewritten for the current age */
    float age;                 /* what `now` was blended for */
    VoxelSkin *blocks;         /* `now` in the voxel look, NULL until first drawn */
    float      blocks_age;     /* the age they were cut at: follows `age` year by year */
    MageOutfit blocks_outfit;
    MageOutfit outfit;         /* what he wears */
    Model      dressed;        /* `now` with the outfit on (mage_gear.h): the mesh is its own, all else borrowed */
    float      dressed_age;    /* -1: to be made anew */
    MageOutfit dressed_outfit;
    bool       dressed_blocks; /* made to be cut, and not on the GPU */
    struct BlocksJob *cutting; /* the next ones, being cut on a worker */
    JobPool   *jobs;

    Rig   rig;                 /* the skeleton's, except the staff hangs from the hand */
    int   hips, staff, staff_tip;
    int   spine, chest, neck, head;
    int   upperarm_r, forearm_r, upperarm_l, forearm_l;
    int   skirt_upper[8], skirt_lower[8];
    int   hat_1, hat_2, hair_1, hair_2, beard_1, beard_2;
    int   sleeve_l, sleeve_r;
    int   hand_r;
    bool  is_leg[256];
    Leg   legs[2];             /* left, right */

    /* Real-time spring-damper cloth state (presentation only) */
    ClothNode c_skirt_u[8], c_skirt_l[8];
    ClothNode c_hat_1, c_hat_2;
    ClothNode c_hair_1, c_hair_2;
    ClothNode c_beard_1, c_beard_2;
    ClothNode c_sleeve_l, c_sleeve_r;
    Vector3   prev_vel_local;
    bool      cloth_init;

    /* bone_count each. Raylib keeps poses in model space, so the procedural
     * layer works on `local` (relative to the parent) and is turned back
     * into model space afterwards: a bent spine then carries the arms. */
    Transform *pose, *base, *upper, *tmp, *anim, *local;
    ModelAnimation out;                     /* one-frame clip holding `pose` */
    Transform *out_frames[1];

    float idle_frame;          /* cosmetic clocks, in frames */
    float stride;              /* 0..1 through one walk/run cycle */
    float move_weight;         /* smoothed 0 = idle, 1 = moving */
    float run_blend;           /* smoothed 0 = slow walk, 1 = fast walk/sprint */
    float squash, squash_vel;
    bool  prev_grounded;
    float jump_frame;          /* driven by live jump arc while airborne */
    float yaw_smooth, yaw_vel;
    bool  yaw_init;
    float lean, lean_side;
    Action action;

    /* terrain reaction */
    Spring2 body_y;            /* world height of the pelvis line: lags steps, absorbs landings */
    float   body_line;         /* what body_y is measured from: 0, or the land where it is blocks */
    Spring2 slope_pitch, slope_roll;
    float   ik_weight;         /* 1 = feet on the ground, 0 = feet follow the clip (air, death) */
    float   anim_foot_rest;    /* ankle height of a planted foot in the clips */
};

/* ---------------------------------------------------------------- loading */

static bool load_stage(Stage *s, int age)
{
    const char *path = TextFormat("%sassets/character/mage_%d.glb", GetApplicationDirectory(), age);
    if (!FileExists(path)) { TraceLog(LOG_WARNING, "missing character %s, drawing a placeholder", path); return false; }
    s->model = LoadModel(path);
    s->anims = LoadModelAnimations(path, &s->anim_count);
    for (int c = 0; c < MAGE_CLIP_COUNT; ++c) {
        s->clip[c] = -1;
        for (int i = 0; i < s->anim_count; ++i)
            if (strcmp(s->anims[i].name, CLIP_NAMES[c]) == 0) s->clip[c] = i;
    }
    return s->model.meshCount == 1 && s->model.skeleton.boneCount > 0 && s->clip[MAGE_CLIP_IDLE] >= 0;
}

static void unload_stage(Stage *s)
{
    if (s->anims) UnloadModelAnimations(s->anims, s->anim_count);
    if (s->model.meshCount) UnloadModel(s->model);
    memset(s, 0, sizeof *s);
}

static bool leg_bone(const char *name)
{
    return strncmp(name, "thigh", 5) == 0 || strncmp(name, "shin", 4) == 0 || strncmp(name, "foot", 4) == 0 ||
           strncmp(name, "skirt", 5) == 0 || strcmp(name, "hips") == 0;
}

/* Every stage must match stage 0 vertex for vertex and clip for clip, or
 * blending them would tear the mesh. */
static bool stages_match(const MageRenderer *m)
{
    const Stage *r = &m->stages[0];
    for (int i = 1; i < STAGE_COUNT; ++i) {
        const Stage *s = &m->stages[i];
        if (s->model.meshes[0].vertexCount != r->model.meshes[0].vertexCount) return false;
        if (s->model.skeleton.boneCount != r->model.skeleton.boneCount) return false;
        if (s->anim_count != r->anim_count) return false;
        for (int c = 0; c < r->anim_count; ++c)
            if (s->anims[c].keyframeCount != r->anims[c].keyframeCount) return false;
    }
    return true;
}

static void set_age(MageRenderer *m, float age);

MageRenderer *mage_render_create(void)
{
    MageRenderer *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    bool ok = true;
    for (int i = 0; i < STAGE_COUNT && ok; ++i) ok = load_stage(&m->stages[i], STAGE_AGES[i]);
    ok = ok && load_stage(&m->now, STAGE_AGES[0]) && stages_match(m);
    if (ok) {
        m->rig.count = (int)m->now.model.skeleton.boneCount;
        m->hips       = rig_bone(&m->now.model, "hips");
        m->staff      = rig_bone(&m->now.model, "staff");
        m->staff_tip  = rig_bone(&m->now.model, "staff_tip");
        m->spine      = rig_bone(&m->now.model, "spine");
        m->chest      = rig_bone(&m->now.model, "chest");
        m->neck       = rig_bone(&m->now.model, "neck");
        m->head       = rig_bone(&m->now.model, "head");
        m->upperarm_r = rig_bone(&m->now.model, "upperarm.R");
        m->forearm_r  = rig_bone(&m->now.model, "forearm.R");
        m->upperarm_l = rig_bone(&m->now.model, "upperarm.L");
        m->forearm_l  = rig_bone(&m->now.model, "forearm.L");
        m->hat_1      = rig_bone(&m->now.model, "hat_1");
        m->hat_2      = rig_bone(&m->now.model, "hat_2");
        m->hair_1     = rig_bone(&m->now.model, "hair_1");
        m->hair_2     = rig_bone(&m->now.model, "hair_2");
        m->beard_1    = rig_bone(&m->now.model, "beard_1");
        m->beard_2    = rig_bone(&m->now.model, "beard_2");
        m->sleeve_l   = rig_bone(&m->now.model, "sleeveL_1");
        m->sleeve_r   = rig_bone(&m->now.model, "sleeveR_1");
        m->hand_r     = rig_bone(&m->now.model, "hand.R");
        const char *side[2] = { "L", "R" };
        for (int i = 0; i < 2; ++i) {
            m->legs[i].thigh = rig_bone(&m->now.model, TextFormat("thigh.%s", side[i]));
            m->legs[i].shin  = rig_bone(&m->now.model, TextFormat("shin.%s", side[i]));
            m->legs[i].foot  = rig_bone(&m->now.model, TextFormat("foot.%s", side[i]));
            m->legs[i].tilt  = QuaternionIdentity();
        }
        for (int i = 0; i < 8; ++i) {
            m->skirt_upper[i] = rig_bone(&m->now.model, TextFormat("skirt%d_1", i));
            m->skirt_lower[i] = rig_bone(&m->now.model, TextFormat("skirt%d_2", i));
        }
        ok = m->hips >= 0 && m->rig.count <= 256;
        for (int i = 0; i < 2; ++i) ok = ok && m->legs[i].thigh >= 0 && m->legs[i].shin >= 0 && m->legs[i].foot >= 0;
    }
    if (!ok) { mage_render_destroy(m); return NULL; }

    for (int k = 0; k < m->rig.count; ++k) {
        m->is_leg[k] = leg_bone(m->now.model.skeleton.bones[k].name);
        m->rig.parent[k] = m->now.model.skeleton.bones[k].parent;
    }
    /* The staff's bone hangs from the root and the clips carry it along with
     * the hand. Hung from the hand, it stays in the grip when the procedural
     * layer moves the arm. */
    if (m->staff >= 0 && m->hand_r >= 0) m->rig.parent[m->staff] = m->hand_r;
    if (!rig_order(&m->rig)) { mage_render_destroy(m); return NULL; }

    m->pose  = calloc((size_t)m->rig.count * 6, sizeof(Transform));
    m->base  = m->pose + m->rig.count;
    m->upper = m->base + m->rig.count;
    m->tmp   = m->upper + m->rig.count;
    m->anim  = m->tmp + m->rig.count;
    m->local = m->anim + m->rig.count;
    m->out_frames[0] = m->pose;
    m->out = m->now.anims[m->now.clip[MAGE_CLIP_IDLE]];  /* borrow its skeleton info */
    m->out.keyframeCount = 1;
    m->out.keyframePoses = m->out_frames;

    m->anim_foot_rest = m->now.model.skeleton.bindPose[m->legs[0].foot].translation.y;
    m->action.start_tick = -1;
    m->prev_grounded = true;
    m->age = -1.0f;
    m->dressed_age = -1.0f;
    set_age(m, (float)STAGE_AGES[0]);
    return m;
}

void mage_render_set_material(MageRenderer *m, Shader shader, Texture2D grit)
{
    if (!m) return;
    for (int i = 0; i < m->now.model.materialCount; ++i) {
        m->now.model.materials[i].shader = shader;
        if (grit.id > 0) m->now.model.materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = grit;
    }
}

static void undress(MageRenderer *m)
{
    if (m->dressed.meshCount) { UnloadMesh(m->dressed.meshes[0]); MemFree(m->dressed.meshes); }
    m->dressed = (Model){ 0 };
    m->dressed_age = -1.0f;
}

void mage_render_destroy(MageRenderer *m)
{
    if (!m) return;
    for (int i = 0; i < STAGE_COUNT; ++i) unload_stage(&m->stages[i]);
    unload_stage(&m->now);
    undress(m);
    voxel_skin_free(m->blocks);
    if (m->cutting) m->cutting->owner = NULL;
    free(m->pose);
    free(m);
}

/* ------------------------------------------------------------------- ages */

/* Blends the two stages around `age` into `now`: vertices, colours and every
 * clip (the old move differently). Called when the month changes. */
static void set_age(MageRenderer *m, float age)
{
    int a = 0;
    while (a < STAGE_COUNT - 2 && age >= (float)STAGE_AGES[a + 1]) ++a;
    int b = a + 1;
    float t = Clamp((age - (float)STAGE_AGES[a]) / (float)(STAGE_AGES[b] - STAGE_AGES[a]), 0.0f, 1.0f);

    const Mesh *ma = &m->stages[a].model.meshes[0], *mb = &m->stages[b].model.meshes[0];
    Mesh *out = &m->now.model.meshes[0];
    for (int i = 0; i < out->vertexCount * 3; ++i) {
        out->vertices[i] = Lerp(ma->vertices[i], mb->vertices[i], t);
        out->normals[i]  = Lerp(ma->normals[i], mb->normals[i], t);
    }
    for (int i = 0; i < out->vertexCount * 4; ++i) {
        out->colors[i] = (unsigned char)Lerp((float)ma->colors[i], (float)mb->colors[i], t);
        out->boneIndices[i] = (t < 0.5f ? ma : mb)->boneIndices[i];  /* slots may differ: nearer stage */
        out->boneWeights[i] = (t < 0.5f ? ma : mb)->boneWeights[i];
    }
    UpdateMeshBuffer(*out, 3, out->colors, out->vertexCount * 4, 0);  /* 3 = colours; positions follow the pose */

    for (int c = 0; c < m->now.anim_count; ++c) {
        ModelAnimation *clip = &m->now.anims[c];
        const ModelAnimation *ca = &m->stages[a].anims[c], *cb = &m->stages[b].anims[c];
        for (int f = 0; f < clip->keyframeCount; ++f)
            for (int k = 0; k < (int)clip->boneCount; ++k) {
                clip->keyframePoses[f][k].translation = Vector3Lerp(ca->keyframePoses[f][k].translation, cb->keyframePoses[f][k].translation, t);
                clip->keyframePoses[f][k].rotation    = QuaternionSlerp(ca->keyframePoses[f][k].rotation, cb->keyframePoses[f][k].rotation, t);
            }
    }
    m->age = age;
}

/* ------------------------------------------------------------------ poses */

static void sample(const MageRenderer *m, Clip c, float frame, bool loop, Transform *out)
{
    int idx = m->now.clip[c] >= 0 ? m->now.clip[c] : m->now.clip[MAGE_CLIP_IDLE];
    pose_sample(&m->now.anims[idx], frame, loop, out, m->rig.count);
}

static int clip_last_frame(const MageRenderer *m, Clip c)
{
    int idx = m->now.clip[c];
    return idx >= 0 ? m->now.anims[idx].keyframeCount - 1 : 0;
}

/* Upper body from `upper`, legs from `base`, blended in by `w`. The upper
 * body is moved onto the hips of the legs so the two halves stay joined. */
static void layer_upper(MageRenderer *m, Transform *pose, const Transform *upper, float w)
{
    Vector3 shift = Vector3Subtract(pose[m->hips].translation, upper[m->hips].translation);
    for (int k = 0; k < m->rig.count; ++k) {
        if (m->is_leg[k]) continue;
        Transform u = upper[k];
        u.translation = Vector3Add(u.translation, shift);
        pose[k].translation = Vector3Lerp(pose[k].translation, u.translation, w);
        pose[k].rotation    = QuaternionSlerp(pose[k].rotation, u.rotation, w);
    }
}

static float ease_out_back(float t)
{
    t = Clamp(t, 0.0f, 1.0f);
    float c = 1.70158f;
    float u = t - 1.0f;
    return 1.0f + (c + 1.0f) * u * u * u + c * u * u;
}

static void rotate_bone(MageRenderer *m, int bone, Quaternion q) { pose_turn(&m->rig, m->anim, m->local, bone, q); }

/* Simulates the mage's robe panels, hanging sleeves, hat tip, hair and beard
 * as coupled spring-damper chains driven by velocity, acceleration, turns,
 * vertical airflow, footsteps and a drifting overcast wind. */
static void update_fabric(MageRenderer *m, const SimState *curr, const Entity *player,
                          float dt, float yaw, float speed, float vy, bool grounded,
                          float stride_phase, float t)
{
    (void)speed;
    Vector3 vel_w = { fx_to_float(player->vel.x) * (float)SIM_TICK_RATE, vy,
                      fx_to_float(player->vel.z) * (float)SIM_TICK_RATE };
    Vector3 fwd   = { sinf(yaw), 0.0f, cosf(yaw) };
    Vector3 right = { -cosf(yaw), 0.0f, sinf(yaw) };
    Vector3 vl = { Vector3DotProduct(vel_w, right), vel_w.y, Vector3DotProduct(vel_w, fwd) };

    Vector3 acc = { 0 };
    if (m->cloth_init && dt > 0.0005f) {
        acc.x = Clamp((vl.x - m->prev_vel_local.x) / dt, -30.0f, 30.0f);
        acc.y = Clamp((vl.y - m->prev_vel_local.y) / dt, -35.0f, 35.0f);
        acc.z = Clamp((vl.z - m->prev_vel_local.z) / dt, -30.0f, 30.0f);
    }
    m->prev_vel_local = vl;
    m->cloth_init = true;

    /* Overcast breeze drifting in world space so idle robes breathe naturally. */
    float gust = 0.55f + 0.45f * sinf(t * 0.85f) * cosf(t * 0.37f);
    float wind_a = 0.65f + 0.45f * sinf(t * 0.23f) - yaw;
    float wind_x = sinf(wind_a) * (3.2f + 4.8f * gust);
    float wind_z = cosf(wind_a) * (3.2f + 4.8f * gust);

    float dash_k = curr->player.dash_ticks_left > 0
                 ? (float)curr->player.dash_ticks_left / (float)TUNE_DASH_TICKS : 0.0f;
    float air_flare = grounded ? 0.0f : Clamp(-vy * 2.8f + 9.0f, -6.0f, 26.0f);
    float spin_flare = fabsf(m->yaw_vel) * 2.6f;

    /* Local inertia drags cloth opposite velocity and acceleration. */
    float drag_x = -vl.z * 2.4f - acc.z * 0.45f - dash_k * 16.0f;
    float drag_z =  vl.x * 2.2f + acc.x * 0.40f + m->yaw_vel * 2.6f;

    /* 8 radial robe panels with hip -> hem whip-crack coupling. */
    for (int i = 0; i < 8; ++i) {
        float theta = (float)i * (2.0f * PI / 8.0f);
        float ox = sinf(theta), oz = cosf(theta);  /* panel outward direction */
        float ripple = sinf(t * (2.8f + 1.8f * m->run_blend) + theta * 2.0f) * (2.4f + 3.2f * gust);
        float leg_kick = fabsf(sinf(stride_phase + oz * 1.1f)) * (3.5f + 6.0f * m->run_blend) * m->move_weight;
        float outward = air_flare + spin_flare + leg_kick + fmaxf(ripple, 0.0f) * 0.7f;

        /* Clamp inward fold so front fabric stays over the legs cleanly. */
        float tx_u = drag_x + wind_z * 0.65f + oz * outward * 0.55f + ripple * oz * 0.45f;
        float tz_u = drag_z + wind_x * 0.65f - ox * outward * 0.55f - ripple * ox * 0.45f;
        cloth_step(&m->c_skirt_u[i], tx_u, tz_u, 58.0f, 7.2f, 34.0f, dt);

        /* Lower hem follows upper panel with softer spring & whip overshoot. */
        float tx_l = m->c_skirt_u[i].x * 0.92f + drag_x * 0.55f + wind_z * 0.95f + oz * outward * 0.85f + ripple * oz * 0.8f;
        float tz_l = m->c_skirt_u[i].z * 0.92f + drag_z * 0.55f + wind_x * 0.95f - ox * outward * 0.85f - ripple * ox * 0.8f;
        cloth_step(&m->c_skirt_l[i], tx_l, tz_l, 34.0f, 5.0f, 46.0f, dt);

        cloth_bend(&m->rig, m->anim, m->local, m->skirt_upper[i], &m->c_skirt_u[i], NULL);
        cloth_bend(&m->rig, m->anim, m->local, m->skirt_lower[i], &m->c_skirt_l[i], &m->c_skirt_u[i]);
    }

    /* Hanging sleeves react to movement, wind, casting snap, and air rush. */
    float cast_k = curr->player.cast_anim_ticks > 0 ? 1.0f : 0.0f;
    float sl_x = drag_x * 0.65f + wind_z * 0.5f - cast_k * 10.0f - air_flare * 0.5f;
    cloth_step(&m->c_sleeve_l, sl_x, drag_z * 0.6f + wind_x * 0.45f + 6.0f * (grounded ? 0.0f : 1.0f), 46.0f, 6.2f, 36.0f, dt);
    cloth_step(&m->c_sleeve_r, sl_x - cast_k * 6.0f, drag_z * 0.6f + wind_x * 0.45f - 6.0f * (grounded ? 0.0f : 1.0f), 46.0f, 6.2f, 36.0f, dt);
    cloth_bend(&m->rig, m->anim, m->local, m->sleeve_l, &m->c_sleeve_l, NULL);
    cloth_bend(&m->rig, m->anim, m->local, m->sleeve_r, &m->c_sleeve_r, NULL);

    /* Floppy 2-stage wizard hat tip: heavy velvet feel, bobs on landing & turns. */
    float hat_bob = Clamp(-acc.y * 0.35f, -14.0f, 14.0f) + sinf(stride_phase * 2.0f) * (1.8f + 3.2f * m->run_blend) * m->move_weight;
    float h1x = drag_x * 0.72f + wind_z * 0.7f + hat_bob * 0.6f;
    float h1z = drag_z * 0.72f + wind_x * 0.7f - m->yaw_vel * 2.2f;
    cloth_step(&m->c_hat_1, h1x, h1z, 48.0f, 5.8f, 30.0f, dt);
    cloth_step(&m->c_hat_2, m->c_hat_1.x * 1.15f + wind_z * 0.9f + hat_bob,
               m->c_hat_1.z * 1.15f + wind_x * 0.9f - m->yaw_vel * 3.0f, 26.0f, 4.2f, 44.0f, dt);
    cloth_bend(&m->rig, m->anim, m->local, m->hat_1, &m->c_hat_1, NULL);
    cloth_bend(&m->rig, m->anim, m->local, m->hat_2, &m->c_hat_2, &m->c_hat_1);

    /* Hair & beard: lighter, quicker follow-through chains. */
    cloth_step(&m->c_hair_1, drag_x * 0.55f + wind_z * 0.8f - vy * 1.4f, drag_z * 0.6f + wind_x * 0.8f, 64.0f, 7.0f, 28.0f, dt);
    cloth_step(&m->c_hair_2, m->c_hair_1.x * 1.1f + wind_z * 1.0f, m->c_hair_1.z * 1.1f + wind_x * 1.0f, 38.0f, 5.2f, 38.0f, dt);
    cloth_bend(&m->rig, m->anim, m->local, m->hair_1, &m->c_hair_1, NULL);
    cloth_bend(&m->rig, m->anim, m->local, m->hair_2, &m->c_hair_2, &m->c_hair_1);

    cloth_step(&m->c_beard_1, drag_x * 0.45f + wind_z * 0.6f - vy * 1.0f, drag_z * 0.5f + wind_x * 0.6f, 72.0f, 7.5f, 24.0f, dt);
    cloth_step(&m->c_beard_2, m->c_beard_1.x * 1.1f + wind_z * 0.85f, m->c_beard_1.z * 1.1f + wind_x * 0.85f, 42.0f, 5.8f, 34.0f, dt);
    cloth_bend(&m->rig, m->anim, m->local, m->beard_1, &m->c_beard_1, NULL);
    cloth_bend(&m->rig, m->anim, m->local, m->beard_2, &m->c_beard_2, &m->c_beard_1);
}

static void apply_procedural(MageRenderer *m, const SimState *curr, const Entity *player,
                             float dt, float alpha, float speed, float yaw)
{
    float t = (float)curr->tick / 60.0f + alpha / 60.0f;
    float dash_amt = curr->player.dash_ticks_left > 0
        ? (float)curr->player.dash_ticks_left / (float)TUNE_DASH_TICKS : 0.0f;
    float breath = sinf(t * 1.65f) + 0.35f * sinf(t * 4.3f);
    float breath_w = 1.0f - m->move_weight * 0.55f;

    /* hips: breathing sway at rest, forward lean and lateral sway in motion */
    Transform *hips = &m->local[m->hips];
    hips->translation.y += breath * 0.008f * breath_w;
    hips->translation.x += sinf(t * 3.1f) * 0.006f * m->move_weight;
    hips->rotation = QuaternionMultiply(quat_axis(0, 1, 0, breath * 1.1f * breath_w), hips->rotation);
    hips->rotation = QuaternionMultiply(quat_axis(1, 0, 0, m->lean * 3.0f), hips->rotation);
    hips->rotation = QuaternionMultiply(quat_axis(0, 0, 1, m->lean_side * 4.0f), hips->rotation);

    float stride_phase = m->stride * 2.0f * PI;
    float bob_amp = Lerp(0.018f, 0.044f, m->run_blend);
    float step_bob = fabsf(sinf(stride_phase)) * bob_amp * m->move_weight
                   + sinf(stride_phase * 2.0f) * Lerp(0.005f, 0.014f, m->run_blend) * m->move_weight;
    float dash_bob = dash_amt * 0.05f;
    hips->translation.y += step_bob - dash_bob;
    /* subtle torso roll on slow walk, athletic forward pump on Shift sprint */
    hips->rotation = QuaternionMultiply(quat_axis(1, 0, 0, m->run_blend * 3.0f * m->move_weight), hips->rotation);
    hips->rotation = QuaternionMultiply(quat_axis(0, 1, 0, sinf(stride_phase) * Lerp(2.0f, 5.5f, m->run_blend) * m->move_weight), hips->rotation);

    /* squash and stretch: a spring settles dash compression, jump takeoff,
     * landing thud and run extension */
    bool grounded = curr->player.grounded != 0;
    float vy = fx_to_float(player->vel.y) * (float)SIM_TICK_RATE;
    float air_amt = grounded ? 0.0f : 1.0f;
    if (m->prev_grounded && !grounded) m->squash_vel += 1.6f;     /* upward takeoff stretch */
    else if (!m->prev_grounded && grounded) m->squash_vel -= 2.4f;/* weighted landing squash */
    m->prev_grounded = grounded;

    float squash_target = -dash_amt * 0.10f + m->move_weight * Clamp((speed - WALK_SPEED) / RUN_SPEED, 0.0f, 1.0f) * 0.05f
                        + breath * 0.006f * breath_w + (grounded ? 0.0f : Clamp(vy * 0.015f, -0.06f, 0.08f));
    if (dt > 0.0f) {
        m->squash_vel += (squash_target - m->squash) * 90.0f * dt;
        m->squash_vel *= expf(-10.0f * dt);
        m->squash += m->squash_vel * dt;
    }

    /* counter-twist and gaze stabilisation: chest lags the hips, head stays level */
    rotate_bone(m, m->spine, quat_axis(0, 1, 0, -m->yaw_vel * 1.4f));
    rotate_bone(m, m->chest, quat_axis(0, 1, 0, -m->yaw_vel * 2.2f + breath * 0.7f));
    rotate_bone(m, m->chest, quat_axis(1, 0, 0, m->lean * 2.0f));
    rotate_bone(m, m->neck, quat_axis(1, 0, 0, -m->lean * 3.0f));
    rotate_bone(m, m->neck, quat_axis(0, 0, 1, -m->lean_side * 3.0f));
    rotate_bone(m, m->head, quat_axis(0, 1, 0, -m->yaw_vel * 0.8f));

    /* real-time cloth simulation across robe panels, sleeves, hat tip, hair & beard */
    update_fabric(m, curr, player, dt, yaw, speed, vy, grounded, stride_phase, t);
    if (air_amt > 0.0f) {
        /* Velocity-driven procedural jump layer on top of the Blender clip:
         * takeoff pitch/reach, apex float, falling brace, banked drift,
         * and counter-balancing staff & off-hand. */
        float v_norm = Clamp(vy / 7.2f, -1.2f, 1.2f);
        float pitch  = Lerp(10.0f, -12.0f, Clamp((v_norm + 1.0f) * 0.5f, 0.0f, 1.0f));
        float bank   = Clamp(m->lean_side * 10.0f, -12.0f, 12.0f);
        float lift   = (1.0f - fabsf(v_norm)) * 0.045f; /* gentle hang-time float at apex */
        float flutter = sinf(t * 22.0f) * (0.4f + 0.6f * Clamp(-v_norm, 0.0f, 1.0f));
        hips->translation.y += lift;
        hips->rotation = QuaternionMultiply(quat_axis(1, 0, 0, pitch), hips->rotation);
        hips->rotation = QuaternionMultiply(quat_axis(0, 0, 1, bank), hips->rotation);
        rotate_bone(m, m->spine, quat_axis(1, 0, 0, pitch * 0.45f));
        rotate_bone(m, m->chest, quat_axis(1, 0, 0, -pitch * 0.35f + flutter * 1.2f));
        rotate_bone(m, m->head,  quat_axis(1, 0, 0, -pitch * 0.55f));
        rotate_bone(m, m->upperarm_r, quat_axis(1, 0, 0, Clamp(-v_norm * 14.0f, -16.0f, 18.0f)));
        rotate_bone(m, m->forearm_r,  quat_axis(1, 0, 0, -12.0f + flutter * 1.8f));
        rotate_bone(m, m->staff,      quat_axis(1, 0, 0, Clamp(-v_norm * 12.0f, -16.0f, 16.0f)));
        rotate_bone(m, m->upperarm_l, quat_axis(0, 0, 1, 14.0f + Clamp(-v_norm * 16.0f, 0.0f, 18.0f)));
        rotate_bone(m, m->forearm_l,  quat_axis(1, 0, 0, -18.0f + flutter * 2.0f));
    }

    /* cast anticipation and follow-through: wind back, strike, springy settle */
    const PlayerState *ps = &curr->player;
    if (ps->cast_anim_ticks > 0 && m->action.start_tick >= 0 && m->action.clip != MAGE_CLIP_DASH) {
        float age = (float)((i64)curr->tick - m->action.start_tick) - 1.0f + alpha;
        float last = (float)clip_last_frame(m, m->action.clip);
        float p = last > 0.0f ? Clamp(age / last, 0.0f, 1.0f) : 0.0f;
        float follow = p > 0.45f ? ease_out_back(Clamp((p - 0.45f) / 0.55f, 0.0f, 1.0f)) : 0.0f;
        float settle = expf(-6.0f * fmaxf(age - last * 0.45f, 0.0f) / 60.0f);
        float wind = p < 0.45f ? sinf(p / 0.45f * PI) : 0.0f;
        hips->rotation = QuaternionMultiply(quat_axis(1, 0, 0, follow * settle * 4.0f - wind * 2.0f), hips->rotation);
        rotate_bone(m, m->chest, quat_axis(1, 0, 0, -wind * 3.0f + follow * settle * 3.0f));
        rotate_bone(m, m->forearm_r, quat_axis(1, 0, 0, wind * 6.0f - follow * settle * 5.0f));
        rotate_bone(m, m->staff, quat_axis(1, 0, 0, wind * 4.0f - follow * settle * 4.0f - m->yaw_vel * 1.5f));
        rotate_bone(m, m->hat_1, quat_axis(1, 0, 0, follow * settle * 6.0f - wind * 2.0f));
    }
    (void)player;
}

/* Squash and stretch of the upper body, in model space after the hierarchy
 * is resolved: positions scale around the hips too, so the torso shortens as
 * one piece instead of each bone shrinking on its own joint. */
static void apply_squash(MageRenderer *m)
{
    float squash = Clamp(m->squash, -0.18f, 0.18f);
    float sy  = Clamp(1.0f + squash, 0.88f, 1.12f);
    float sxz = Clamp(1.0f - squash * 0.55f, 0.90f, 1.08f);
    Vector3 s = { sxz, sy, sxz };
    Vector3 pivot = m->pose[m->hips].translation;
    for (int k = 0; k < m->rig.count; ++k) {
        if (m->is_leg[k]) continue;
        Vector3 d = Vector3Subtract(m->pose[k].translation, pivot);
        m->pose[k].translation = Vector3Add(pivot, Vector3Multiply(d, s));
        m->pose[k].scale = Vector3Multiply(m->pose[k].scale, s);
    }
}

/* ---------------------------------------------------------------- terrain */

/* Where the terrain is under the mage, sampled once a frame. */
typedef struct GroundProbe {
    float   centre;        /* under the origin */
    Vector3 normal;        /* under the origin */
    float   foot[2];       /* under each animated foot */
    Vector3 foot_normal[2];
    bool    blocks;        /* the ground is steps: */
    float   sole[2];       /* no foot may be lower than this */
} GroundProbe;

static GroundProbe probe_ground(MageRenderer *m, MageGround g, Vector3 pos, float yaw, float dt)
{
    GroundProbe p = { .blocks = g.block_top != NULL };
    p.centre = ground_height(g, pos.x, pos.y, pos.z, &p.normal);
    const float level = fminf(pos.y, p.centre + 0.5f * TREAD_REACH);   /* in a leap the feet still look for the ground */
    for (int i = 0; i < 2; ++i) {
        Vector3 f = Vector3RotateByAxisAngle(m->anim[m->legs[i].foot].translation, (Vector3){ 0, 1, 0 }, yaw);
        if (p.blocks) {
            float lift = m->anim[m->legs[i].foot].translation.y - m->anim_foot_rest;
            p.foot[i] = tread_step(&m->legs[i].tread, g, (Vector2){ pos.x + f.x, pos.z + f.z }, level, yaw, lift, p.centre, dt, &p.sole[i]);
            p.foot_normal[i] = (Vector3){ 0, 1, 0 };
        } else {
            m->legs[i].tread.on = false;
            p.foot[i] = ground_height(g, pos.x + f.x, pos.y, pos.z + f.z, &p.foot_normal[i]);
        }
    }
    return p;
}

/* The body's answer to the ground: the pelvis sinks so the lower foot can
 * reach, lags behind steps and absorbs landings (a spring on its height), and
 * the torso leans into climbs and stays upright across a side slope.
 * Works on m->local before it goes back to model space. */
static void react_to_ground(MageRenderer *m, const GroundProbe *g, const SimState *curr, const Entity *player,
                            Vector3 pos, float yaw, float dt)
{
    bool grounded = curr->player.grounded != 0;
    bool alive = player->health > 0;
    float vy = fx_to_float(player->vel.y) * (float)SIM_TICK_RATE;

    float ik_target = grounded && alive ? 1.0f : 0.0f;
    m->ik_weight += (ik_target - m->ik_weight) * Clamp(dt * 16.0f, 0.0f, 1.0f);

    /* pelvis line: the visible ground under the origin, lowered for the lower foot */
    float lowest = fminf(g->foot[0], g->foot[1]) - g->centre;
    float target = g->centre + Clamp(lowest, -0.45f, 0.0f) * m->ik_weight;
    /* blocks: he stands on the lower of the two his feet are on, which may be
     * higher than the land, and climbs with the foot that follows */
    if (g->blocks) target = g->centre + Clamp(lowest, -0.45f, 0.3f);
    /* the spring carries his height above this line: on blocks the land, so
     * that he takes each step softly and still does not lag behind a climb */
    const float line = g->blocks ? g->centre : 0.0f;
    if (!grounded) m->body_y.y += m->body_line - line;   /* in the air the land below does not carry him */
    else if (fabsf(line - m->body_line) > LINE_LEAP * dt && fabsf(line - m->body_line) < 2.0f * TREAD_REACH)
        m->body_y.y += m->body_line - line;   /* onto another floor: a doorstep, the end of a bridge */
    m->body_line = line;
    if (!grounded || !m->body_y.init || fabsf(target - line - m->body_y.y) > 2.5f) {
        /* airborne (or teleported): ride the sim exactly, and keep its speed,
         * so the landing spring starts with the fall's momentum */
        if (!grounded) {
            /* all but exactly: a climb goes from block to block in jerks */
            float at = pos.y - line, was = m->body_y.y + vy * dt;
            bool follows = m->body_y.init && fabsf(at - was) < 0.6f;
            spring2_reset(&m->body_y, follows ? was + (at - was) * (1.0f - expf(-dt * 20.0f)) : at, vy);
        }
        else           spring2_reset(&m->body_y, target - line, 0.0f);
    } else if (g->blocks) {
        spring2(&m->body_y, target - line, dt, 3.0f, 0.7f, 0.0f);
    } else {
        spring2(&m->body_y, target, dt, 4.0f, 0.55f, 1.0f);
    }
    float shift = Clamp(m->body_y.y + line - pos.y, -0.6f, 0.4f);
    m->local[m->rig.order[0]].translation.y += shift;

    /* slope under the origin, in the mage's frame: + = uphill ahead / to the right */
    Vector3 n = g->normal;
    float ny = fmaxf(n.y, 0.2f);
    Vector3 fwd = { sinf(yaw), 0.0f, cosf(yaw) }, right = { -cosf(yaw), 0.0f, sinf(yaw) };
    float grade_fwd  = -(n.x * fwd.x + n.z * fwd.z) / ny;
    float grade_side = -(n.x * right.x + n.z * right.z) / ny;
    float w = m->ik_weight;
    float pitch = Clamp(grade_fwd, -1.0f, 1.0f) * (5.0f + 9.0f * m->move_weight) * w;
    float roll  = Clamp(grade_side, -1.0f, 1.0f) * 7.0f * w;
    pitch = spring2(&m->slope_pitch, pitch, dt, 2.0f, 0.8f, 0.0f);
    roll  = spring2(&m->slope_roll, roll, dt, 2.0f, 0.8f, 0.0f);
    /* uphill: the whole body leans in, the head looks up the slope;
     * across a slope: the pelvis follows the ground, the chest stays upright */
    rotate_bone(m, m->spine, quat_axis(1, 0, 0, pitch));
    rotate_bone(m, m->neck,  quat_axis(1, 0, 0, -pitch * 0.5f));
    rotate_bone(m, m->hips,  quat_axis(0, 0, 1, -roll));
    rotate_bone(m, m->spine, quat_axis(0, 0, 1, roll));
}

/* Plants the feet: each foot keeps its clip height above the ground under
 * it, and turns onto that slope while it stands. Model space, last step. */
static void plant_feet(MageRenderer *m, const GroundProbe *g, Vector3 pos, float yaw, float dt)
{
    if (m->ik_weight < 0.001f) return;
    const Vector3 up = { 0, 1, 0 };
    for (int i = 0; i < 2; ++i) {
        Leg *leg = &m->legs[i];
        const Transform *clip_foot = &m->anim[leg->foot];
        Vector3 target = clip_foot->translation;
        target.y += g->foot[i] - pos.y;
        if (g->blocks) target.y = fmaxf(target.y, m->anim_foot_rest + g->sole[i] - pos.y);
        target = Vector3Lerp(m->pose[leg->foot].translation, target, m->ik_weight);
        solve_limb(m->pose, (Limb){ leg->thigh, leg->shin, leg->foot }, target);

        /* tilt onto the slope while near the ground, level again in the swing */
        Vector3 n = Vector3RotateByAxisAngle(g->foot_normal[i], up, -yaw);
        if (n.y < 0.8f) n = Vector3Normalize((Vector3){ n.x, 0.8f, n.z });  /* at most ~37 degrees */
        float lift = clip_foot->translation.y - m->anim_foot_rest;
        float plant = 1.0f - Clamp(lift / 0.12f, 0.0f, 1.0f);
        Quaternion tilt = QuaternionSlerp(QuaternionIdentity(), QuaternionFromVector3ToVector3(up, n), plant);
        leg->tilt = QuaternionSlerp(leg->tilt, tilt, Clamp(dt * 14.0f, 0.0f, 1.0f));
        Quaternion want = QuaternionMultiply(leg->tilt, clip_foot->rotation);
        m->pose[leg->foot].rotation = QuaternionSlerp(m->pose[leg->foot].rotation, want, m->ik_weight);
    }
}

/* -------------------------------------------------------- reading the sim */

/* Starts a one-shot when the sim shows a new one. The start tick is worked
 * out from the counters, so a replay seek or a skipped frame still lines up. */
static void start_action(MageRenderer *m, Clip clip, i64 start_tick, bool full_body)
{
    if (m->action.start_tick == start_tick && m->action.clip == clip) return;
    m->action = (Action){ clip, start_tick, full_body };
}

static void read_actions(MageRenderer *m, const SimState *s, const Entity *player)
{
    const PlayerState *ps = &s->player;
    i64 tick = (i64)s->tick;

    if (player->health <= 0) {
        if (m->action.clip != MAGE_CLIP_DEATH) start_action(m, MAGE_CLIP_DEATH, tick, true);
        return;
    }
    if (m->action.clip == MAGE_CLIP_DEATH) m->action.start_tick = -1;  /* restarted run */

    if (ps->dash_ticks_left > 0)
        start_action(m, MAGE_CLIP_DASH, tick - (i64)(TUNE_DASH_TICKS - ps->dash_ticks_left), true);

    SpellDef def_tmp;
    spell_def_for_sim(s, (SpellId)ps->last_cast_spell, &def_tmp);
    const SpellDef *def = &def_tmp;
    if (ps->cast_anim_ticks > 0 && def->cast_anim_ticks > 0) {
        bool ground = def->shape == SPELL_SHAPE_CONE || def->shape == SPELL_SHAPE_NOVA ||
                      def->shape == SPELL_SHAPE_AURA || def->shape == SPELL_SHAPE_BLINK;
        Clip c = ground ? MAGE_CLIP_SLAM : MAGE_CLIP_CAST_BOLT;
        i64 start = tick - (i64)(def->cast_anim_ticks - ps->cast_anim_ticks);
        /* a held beam keeps its pose instead of restarting it on every pulse */
        bool held_beam = def->shape == SPELL_SHAPE_BEAM && m->action.clip == c && start - m->action.start_tick < 16;
        if (!held_beam && !(m->action.clip == MAGE_CLIP_DASH && start < m->action.start_tick)) start_action(m, c, start, false);
    }

    if (player->hit_flash_ticks == TUNE_HIT_FLASH_TICKS && m->action.start_tick < tick)
        start_action(m, MAGE_CLIP_HIT, tick, false);

    if (m->action.start_tick > tick) m->action.start_tick = -1;  /* replay went back in time */
}

/* ------------------------------------------------------------------- draw */

static void *copy_of(const void *from, size_t size)
{
    void *to = malloc(size);
    if (to) memcpy(to, from, size);
    return to;
}

static void blocks_job_free(BlocksJob *j)
{
    Mesh *mesh = j->rest.meshes;
    if (mesh) { free(mesh->vertices); free(mesh->colors); free(mesh->indices); free(mesh->boneIndices); free(mesh->boneWeights); }
    free(mesh);
    free(j->rest.skeleton.bones);
    free(j);
}

static void blocks_job_run(void *data, int worker)
{
    BlocksJob *j = data;
    (void)worker;
    j->made = voxel_skin_cut(&j->rest, FIGURE_BLOCK, NULL, mage_gear_weave);
}

/* Main thread, from jobs_collect. */
static void blocks_job_done(void *data)
{
    BlocksJob *j = data;
    if (j->owner) {
        j->owner->cutting = NULL;
        j->owner->blocks_age = j->age;
        j->owner->blocks_outfit = j->outfit;
        if (j->made) {
            voxel_skin_free(j->owner->blocks);
            voxel_skin_upload(j->made);
            j->owner->blocks = j->made;
        }
    } else voxel_skin_free(j->made);
    blocks_job_free(j);
}

/* `now` in the outfit, for the blocks or to be drawn itself. The alpha of its
 * colours says what it is woven from, which only the cut understands. */
static const Model *dress(MageRenderer *m, bool for_blocks)
{
    if (m->dressed.meshCount && m->dressed_age == m->age && m->dressed_blocks == for_blocks && memcmp(&m->dressed_outfit, &m->outfit, sizeof m->outfit) == 0) return &m->dressed;
    undress(m);
    Mesh mesh = mage_gear_dress(&m->now.model, &m->outfit);
    Mesh *own = mesh.vertexCount > 0 ? MemAlloc(sizeof *own) : NULL;
    if (!own) return &m->now.model;
    if (!for_blocks) {
        for (int v = 0; v < mesh.vertexCount; ++v) mesh.colors[v * 4 + 3] = 255;
        UploadMesh(&mesh, true);
    }
    *own = mesh;
    m->dressed = m->now.model;
    m->dressed.meshes = own;
    m->dressed_age = m->age;
    m->dressed_outfit = m->outfit;
    m->dressed_blocks = for_blocks;
    return &m->dressed;
}

static bool cut_on_worker(MageRenderer *m)
{
    BlocksJob *j = m->jobs ? calloc(1, sizeof *j) : NULL;
    if (!j) return false;
    const Model *now = dress(m, true);
    const Mesh *from = &now->meshes[0];
    size_t n = (size_t)from->vertexCount;
    *j = (BlocksJob){ .owner = m, .age = m->age, .outfit = m->outfit };
    j->rest.transform = now->transform;
    j->rest.meshCount = 1;
    j->rest.meshes = calloc(1, sizeof(Mesh));
    j->rest.skeleton.boneCount = now->skeleton.boneCount;
    j->rest.skeleton.bones = copy_of(now->skeleton.bones, (size_t)now->skeleton.boneCount * sizeof *now->skeleton.bones);
    Mesh *to = j->rest.meshes;
    bool ok = to && j->rest.skeleton.bones;
    if (ok) {
        to->vertexCount = from->vertexCount;
        to->triangleCount = from->triangleCount;
        to->vertices = copy_of(from->vertices, n * 3 * sizeof(float));
        to->colors = copy_of(from->colors, n * 4);
        to->boneIndices = copy_of(from->boneIndices, n * 4);
        to->boneWeights = copy_of(from->boneWeights, n * 4 * sizeof(float));
        if (from->indices) to->indices = copy_of(from->indices, (size_t)from->triangleCount * 3 * sizeof(unsigned short));
        ok = to->vertices && to->colors && to->boneIndices && to->boneWeights && (to->indices || !from->indices);
    }
    if (!ok || !jobs_submit(m->jobs, 1, blocks_job_run, blocks_job_done, j)) { blocks_job_free(j); return false; }
    m->cutting = j;
    return true;
}

/* A month changes too little to see; a year is worth new blocks, and so is
 * every change of clothes. */
static void refresh_blocks(MageRenderer *m)
{
    if ((m->cutting && m->blocks) || (m->blocks && fabsf(m->age - m->blocks_age) < 0.99f && memcmp(&m->outfit, &m->blocks_outfit, sizeof m->outfit) == 0)) return;
    if (m->blocks && cut_on_worker(m)) return;
    voxel_skin_free(m->blocks);
    m->blocks = voxel_skin_cut(dress(m, true), FIGURE_BLOCK, NULL, mage_gear_weave);
    if (m->blocks) voxel_skin_upload(m->blocks);
    m->blocks_age = m->age;
    m->blocks_outfit = m->outfit;
}

/* Skins the mesh with m->pose. */
static void skin_pose(MageRenderer *m)
{
    if (voxel_look()) refresh_blocks(m);
    Model bones = voxel_look() ? m->now.model : *dress(m, false);
    if (voxel_look() && m->blocks) bones.meshCount = 0;   /* only the bones: the facets are not drawn */
    UpdateModelAnimation(bones, m->out, 0.0f);
    if (voxel_look() && m->blocks) voxel_skin_pose(m->blocks, &m->now.model);
}

/* Draws the mage as last skinned. Returns the staff crystal. */
static Vector3 draw_skinned(MageRenderer *m, Vector3 pos, float yaw, Color tint)
{
    if (voxel_look() && m->blocks) voxel_skin_draw(m->blocks, &m->now.model, pos, yaw, (Vector3){ 1, 1, 1 }, tint);
    else DrawModelEx(!voxel_look() && m->dressed.meshCount && !m->dressed_blocks ? m->dressed : m->now.model, pos, (Vector3){ 0, 1, 0 }, yaw * RAD2DEG, (Vector3){ 1, 1, 1 }, tint);
    if (m->staff_tip < 0) return (Vector3){ pos.x, pos.y + 1.9f, pos.z };
    Vector3 tip = m->now.model.currentPose[m->staff_tip].translation;
    return Vector3Add(pos, Vector3RotateByAxisAngle(tip, (Vector3){ 0, 1, 0 }, yaw));
}

Vector3 mage_render_draw(MageRenderer *m, const SimState *curr, float alpha, float dt,
                         Vector3 pos, float yaw, MageGround ground, Color tint)
{
    const Entity *player = sim_player(curr);

    Age age = age_from_ticks(curr->tick);
    float years = (float)age.years + (float)age.months / 12.0f;
    if (fabsf(years - m->age) >= 1.0f / 12.0f - 0.001f) set_age(m, years);

    m->outfit = mage_outfit_of(curr->player.equipped, curr->player.accessories);
    read_actions(m, curr, player);

    /* locomotion: idle, slow walk and fast walk/sprint share one stride phase,
     * so blending between them never makes the feet skip */
    float speed = Vector2Length((Vector2){ fx_to_float(player->vel.x), fx_to_float(player->vel.z) }) * (float)SIM_TICK_RATE;
    /* walk and run share the phase, and the stride length is blended with
     * the poses, so every mix keeps the planted foot still on the ground */
    float target_run = Clamp((speed - WALK_SPEED) / (RUN_SPEED - WALK_SPEED), 0.0f, 1.0f);
    m->run_blend += (target_run - m->run_blend) * Clamp(dt * 10.0f, 0.0f, 1.0f);
    float run_w = m->run_blend;
    float target_move = Clamp(speed / 0.8f, 0.0f, 1.0f);
    m->move_weight += (target_move - m->move_weight) * Clamp(dt * 12.0f, 0.0f, 1.0f);
    float walk_period = (float)clip_last_frame(m, MAGE_CLIP_WALK) / 60.0f * WALK_SPEED / fmaxf(speed, 0.4f);
    float run_period  = (float)clip_last_frame(m, MAGE_CLIP_RUN)  / 60.0f * RUN_SPEED  / fmaxf(speed, 0.4f);
    float period = Lerp(walk_period, run_period, run_w);
    if (period > 0.0f) m->stride = fmodf(m->stride + dt / period, 1.0f);
    m->idle_frame += dt * 60.0f;

    sample(m, MAGE_CLIP_IDLE, m->idle_frame, true, m->base);
    if (m->move_weight > 0.001f) {
        sample(m, MAGE_CLIP_WALK, m->stride * (float)clip_last_frame(m, MAGE_CLIP_WALK), true, m->upper);
        sample(m, MAGE_CLIP_RUN,  m->stride * (float)clip_last_frame(m, MAGE_CLIP_RUN),  true, m->tmp);
        pose_blend(m->upper, m->upper, m->tmp, run_w, m->rig.count);
        pose_blend(m->base, m->base, m->upper, m->move_weight, m->rig.count);
    }
    memcpy(m->pose, m->base, sizeof(Transform) * (size_t)m->rig.count);

    /* one-shots on top: full body for dash, jump and death, upper body for the rest */
    bool has_jump = m->now.clip[MAGE_CLIP_JUMP] >= 0;
    if (has_jump && curr->player.dash_ticks_left == 0 && player->health > 0) {
        float last_j = (float)clip_last_frame(m, MAGE_CLIP_JUMP);
        if (!curr->player.grounded) {
            /* Map vertical velocity cleanly across the Blender jump arc:
             * takeoff (frame 2) -> apex (frame ~9) -> falling brace (frame ~15). */
            float vy = fx_to_float(player->vel.y) * (float)SIM_TICK_RATE;
            float u = Clamp(1.0f - (vy + 7.2f) / 14.4f, 0.0f, 1.0f);
            float target_f = Lerp(2.0f, last_j * 0.72f, u);
            m->jump_frame = m->prev_grounded ? 1.0f : Lerp(m->jump_frame, target_f, Clamp(dt * 18.0f, 0.0f, 1.0f));
            sample(m, MAGE_CLIP_JUMP, m->jump_frame, false, m->upper);
            float w = Clamp((m->jump_frame + 1.0f) / 2.5f, 0.0f, 1.0f);
            pose_blend(m->pose, m->pose, m->upper, w, m->rig.count);
        } else if (m->jump_frame > 0.0f && m->jump_frame < last_j) {
            /* Play landing absorb straight through into the ready pose. */
            if (m->jump_frame < last_j * 0.76f) m->jump_frame = last_j * 0.76f;
            m->jump_frame += dt * 32.0f;
            if (m->jump_frame >= last_j) {
                m->jump_frame = 0.0f;
            } else {
                sample(m, MAGE_CLIP_JUMP, m->jump_frame, false, m->upper);
                float w = Clamp((last_j - m->jump_frame) / 4.0f, 0.0f, 1.0f);
                pose_blend(m->pose, m->pose, m->upper, w, m->rig.count);
            }
        }
    } else if (curr->player.grounded) {
        m->jump_frame = 0.0f;
    }

    if (m->action.start_tick >= 0) {
        float frame = (float)((i64)curr->tick - m->action.start_tick) - 1.0f + alpha;
        int last = clip_last_frame(m, m->action.clip);
        bool hold = m->action.clip == MAGE_CLIP_DEATH;
        if (frame > (float)last && !hold) {
            m->action.start_tick = -1;
        } else {
            sample(m, m->action.clip, frame, false, m->upper);
            float w = Clamp((frame + 1.0f) / ACTION_BLEND_IN, 0.0f, 1.0f);
            if (!hold) w = fminf(w, Clamp(((float)last - frame) / ACTION_BLEND_OUT, 0.0f, 1.0f));
            if (m->action.full_body || m->move_weight < 0.3f) pose_blend(m->pose, m->pose, m->upper, w, m->rig.count);
            else layer_upper(m, m->pose, m->upper, w);
        }
    }

    /* procedural secondary motion on top of the authored clips */
    {
        if (!m->yaw_init) { m->yaw_smooth = yaw; m->yaw_init = true; }
        float dyaw = yaw - m->yaw_smooth;
        while (dyaw > PI) dyaw -= 2.0f * PI;
        while (dyaw < -PI) dyaw += 2.0f * PI;
        float target_vel = dt > 0.0001f ? Clamp(dyaw / dt, -6.0f, 6.0f) : 0.0f;
        m->yaw_vel += (target_vel - m->yaw_vel) * Clamp(dt * 10.0f, 0.0f, 1.0f);
        m->yaw_smooth += dyaw * Clamp(dt * 14.0f, 0.0f, 1.0f);
        float lean_target = Clamp(speed / RUN_SPEED, 0.0f, 1.2f);
        m->lean += (lean_target - m->lean) * Clamp(dt * 6.0f, 0.0f, 1.0f);
        Vector3 vel = { fx_to_float(player->vel.x), 0, fx_to_float(player->vel.z) };
        Vector3 right = { -cosf(yaw), 0, sinf(yaw) };
        float side = Clamp(Vector3DotProduct(vel, right) * (float)SIM_TICK_RATE / RUN_SPEED, -1.0f, 1.0f);
        m->lean_side += (side - m->lean_side) * Clamp(dt * 6.0f, 0.0f, 1.0f);
    }

    /* The clips are blended. Keep that pose for the feet, then bend the
     * hierarchy: secondary motion and the body's answer to the ground. */
    memcpy(m->anim, m->pose, sizeof(Transform) * (size_t)m->rig.count);
    pose_to_local(&m->rig, m->pose, m->local);
    GroundProbe g = probe_ground(m, ground, pos, yaw, dt);
    apply_procedural(m, curr, player, dt, alpha, speed, yaw);
    react_to_ground(m, &g, curr, player, pos, yaw, dt);
    pose_to_model(&m->rig, m->local, m->pose);
    apply_squash(m);
    plant_feet(m, &g, pos, yaw, dt);

    skin_pose(m);
    return draw_skinned(m, pos, yaw, tint);
}

Vector3 mage_render_redraw(MageRenderer *m, Vector3 pos, float yaw, Color tint)
{
    return draw_skinned(m, pos, yaw, tint);
}

/* Bends one arm of m->pose until the hand is `weight` of the way to `target`
 * (model space); sleeve, hand and staff follow. */
static void reach(MageRenderer *m, Limb arm, Vector3 target, float weight)
{
    if (weight <= 0.0f || arm.upper < 0 || arm.lower < 0 || arm.end < 0) return;
    pose_to_local(&m->rig, m->pose, m->local);
    memcpy(m->tmp, m->pose, sizeof(Transform) * (size_t)m->rig.count);
    solve_limb(m->tmp, arm, Vector3Lerp(m->pose[arm.end].translation, target, fminf(weight, 1.0f)));
    int shoulder = m->rig.parent[arm.upper];
    if (shoulder < 0) return;
    m->local[arm.upper].rotation = QuaternionNormalize(QuaternionMultiply(QuaternionInvert(m->tmp[shoulder].rotation), m->tmp[arm.upper].rotation));
    m->local[arm.lower].rotation = QuaternionNormalize(QuaternionMultiply(QuaternionInvert(m->tmp[arm.upper].rotation), m->tmp[arm.lower].rotation));
    pose_to_model(&m->rig, m->local, m->pose);
}

Vector3 mage_render_draw_puppet(MageRenderer *m, const MagePuppet *p, Vector3 pos, float yaw, Color tint)
{
    if (fabsf(p->age - m->age) > 0.01f) set_age(m, p->age);
    m->outfit = (MageOutfit){ 0 };
    sample(m, p->clip, p->frame, p->loop, m->pose);
    const Limb arms[2] = { { m->upperarm_l, m->forearm_l, rig_bone(&m->now.model, "hand.L") }, { m->upperarm_r, m->forearm_r, m->hand_r } };
    for (int i = 0; i < 2; ++i)
        reach(m, arms[i], Vector3RotateByAxisAngle(Vector3Subtract(p->hand[i], pos), (Vector3){ 0, 1, 0 }, -yaw), p->reach[i]);
    /* the staff's vertices hang on these two bones: scaled down they fold into the hand */
    float grown = Clamp(p->staff, 0.0f, 1.0f);
    if (grown < 1.0f && m->staff >= 0 && m->staff_tip >= 0 && m->hand_r >= 0) {
        Vector3 grip = m->pose[m->hand_r].translation;
        int bones[2] = { m->staff, m->staff_tip };
        for (int i = 0; i < 2; ++i) {
            m->pose[bones[i]].translation = Vector3Lerp(grip, m->pose[bones[i]].translation, grown);
            m->pose[bones[i]].scale = (Vector3){ grown, grown, grown };
        }
    }
    skin_pose(m);
    return draw_skinned(m, pos, yaw, tint);
}

void mage_render_set_jobs(MageRenderer *m, JobPool *jobs) { m->jobs = jobs; }

void mage_render_prepare_voxels(MageRenderer *m, float age)
{
    if (!m || m->blocks || m->cutting) return;
    if (fabsf(age - m->age) > 0.01f) set_age(m, age);
    cut_on_worker(m);
}

Color mage_render_light(const MageRenderer *m) { return mage_gear_light(&m->outfit); }

int mage_render_clip_frames(const MageRenderer *m, MageClip clip) { return clip_last_frame(m, clip) + 1; }
