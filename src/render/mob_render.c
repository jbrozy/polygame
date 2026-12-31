#include "cull.h"
#include "mob_render.h"
#include "snake_pose.h"
#include "../sim/mobs.h"
#include "../sim/sim.h"
#include "../sim/spells.h"
#include "../sim/tuning.h"
#include "boss_fx.h"
#include "elite_render.h"
#include "voxel.h"
#include "../platform/jobs.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <raymath.h>

#define MAX_BONES 64
#define BLEND_IN_FRAMES 4.0f
#define BLOCKS_UNTIL 45.0f  /* metres, times the creature's scale: past this a block is smaller than a pixel or two */
#define NEAR_UNTIL   12.0f  /* metres: a creature as fine as this costs 0.15 ms to pose */
#define FAR_BLOCKS   2.2f   /* so its blocks grow this much, and a pose costs a fifth */
#define SNAKE_BLOCK  0.12f  /* before its scale of 2 */
#define SNAKE_TRAILS 4   /* the Drowned Wyrm, its corpse, and spares */

typedef enum MobClip {
    CLIP_IDLE, CLIP_MOVE, CLIP_WALK, CLIP_CHARGE, CLIP_ATTACK, CLIP_HIT, CLIP_DEATH, CLIP_RISE, CLIP_COUNT
} MobClip;

static const char *CLIP_NAMES[CLIP_COUNT] = { "idle", "move", "walk", "charge", "attack", "hit", "death", "rise" };

/* Per kind: the file, the ground speed each locomotion clip was made for
 * (assets/mobs/README.md) and the colour its eyes glow in the dark. */
typedef struct MobLook {
    const char *file;
    float move_speed, walk_speed, charge_speed;   /* m/s, 0 = no such clip */
    Color eyes;
    Color stand_in;                               /* body colour without a model */
    float scale;                                  /* 0 = as modelled */
    Color body;                                   /* tint over the model; alpha 0 = none */
} MobLook;

static const MobLook LOOKS[MOB_KIND_COUNT] = {
    [MOB_GHOUL]    = { "ghoul",    4.0f, 0.0f, 0.0f, { 200, 255, 120, 255 }, {  80,  90,  70, 255 } },
    [MOB_WOLF]     = { "wolf",     6.0f, 1.4f, 0.0f, { 255, 170,  60, 255 }, {  70,  66,  62, 255 } },
    [MOB_WISP]     = { "wisp",     4.5f, 0.0f, 0.0f, { 190, 120, 255, 255 }, { 150,  90, 230, 255 } },
    [MOB_BOAR]     = { "boar",     2.5f, 0.0f, 7.0f, { 255,  80,  50, 255 }, {  90,  62,  44, 255 } },
    [MOB_TROLL]    = { "troll",    1.8f, 0.0f, 0.0f, { 255, 200,  90, 255 }, {  70,  86,  58, 255 } },
    [MOB_SKELETON] = { "skeleton", 2.0f, 0.0f, 0.0f, { 120, 255, 140, 255 }, { 216, 205, 169, 255 } },
    /* the crypt's dwellers wear the skeleton and ghoul, aged and enlarged */
    [MOB_GRAVE_GUARD]  = { "skeleton", 2.0f, 0.0f, 0.0f, { 255, 90, 70, 255 },  { 170, 160, 140, 255 }, 1.0f,  { 190, 180, 165, 255 } },
    [MOB_BARROW_WIGHT] = { "ghoul",    4.0f, 0.0f, 0.0f, { 140, 200, 255, 255 }, { 120, 130, 140, 255 }, 1.3f,  { 165, 180, 200, 255 } },
    [MOB_CRYPT_LORD]   = { "skeleton", 2.0f, 0.0f, 0.0f, { 200, 110, 255, 255 }, { 150, 120, 170, 255 }, 1.7f,  { 175, 150, 200, 255 } },
    [MOB_HOLLOW_KING]  = { "skeleton", 2.0f, 0.0f, 0.0f, { 255, 190, 80, 255 }, { 170, 140, 190, 255 }, 2.05f, { 190, 160, 210, 255 } },
    [MOB_WATER_SNAKE]  = { "water_snake", 5.8f, 0.0f, 0.0f, { 255, 214, 130, 255 }, { 24, 32, 31, 255 }, 2.0f },
    /* the ladder's bosses and the later stages' monsters (sim/ladder.h) */
    [MOB_GRAVE_HOUND]  = { "wolf",     6.0f, 1.4f, 0.0f, { 140, 255, 150, 255 }, { 150, 146, 130, 255 }, 1.15f, { 175, 170, 150, 255 } },
    [MOB_STORM_WISP]   = { "wisp",     4.5f, 0.0f, 0.0f, { 160, 210, 255, 255 }, {  90, 140, 230, 255 }, 1.1f,  { 140, 190, 255, 255 } },
    [MOB_BARROW_TROLL] = { "troll",    1.8f, 0.0f, 0.0f, { 140, 255, 170, 255 }, {  96, 100, 104, 255 }, 1.08f, { 150, 156, 160, 255 } },
    [MOB_ROT_MOTHER]   = { "ghoul",    4.0f, 0.0f, 0.0f, { 190, 255,  80, 255 }, {  96, 120,  60, 255 }, 2.6f,  { 150, 175, 100, 255 } },
    [MOB_STORM_CRONE]  = { "wisp",     4.5f, 0.0f, 0.0f, { 220, 230, 255, 255 }, { 120,  90, 220, 255 }, 3.2f,  { 180, 150, 255, 255 } },
    [MOB_ELDER_TROLL]  = { "troll",    1.8f, 0.0f, 0.0f, { 255, 150,  60, 255 }, {  60,  62,  54, 255 }, 1.75f, { 120, 118, 104, 255 } },
    [MOB_STILLWALKER]  = { "stillwalker", 4.0f, 0.0f, 0.0f, { 226, 190, 104, 255 }, { 58, 48, 38, 255 } },
};

typedef struct MobModel {
    bool            loaded;
    Model           model;
    VoxelSkin      *blocks;             /* the voxel look (mob_render_prepare_voxels) */
    VoxelSkin      *near_blocks;        /* the same, as fine as the mage: up to NEAR_UNTIL; NULL in the browser */
    VoxelSkin      *far_blocks;         /* the same, cut coarser: past BLOCKS_UNTIL */
    ModelAnimation *anims;
    int             anim_count;
    int             clip[CLIP_COUNT];   /* index into anims, -1 if missing */
    int     bone_count;
    int     hips, eyes, core;         /* attachment bones, -1 if missing */
    int     spine, chest, neck, head, jaw;
    int     upperarm_r, forearm_r, hand_r, weapon;
    int     upperarm_l, forearm_l, hand_l;
    int     thigh_r, shin_r, thigh_l, shin_l;
    int     cape[3], loin[2];
    Vector3 weapon_tip, hand_tip[2];   /* the far end of each, seen from its bone (far_end) */
    int     mouth_bone;                /* the mouth, and the way it opens, seen from this bone */
    Vector3 mouth, gaze;
} MobModel;

struct MobRenderer {
    struct SkinCut *cuts;      /* while the voxels are being made */
    int       cuts_left;
    bool      blocks_made;
    Image     scale_image;     /* the snake's atlas, for its cut */
    JobPool  *jobs;
    MobModel  kinds[MOB_KIND_COUNT];
    const Feel *feel;
    Ground      ground;
    Shader    shader;          /* the fog shader the models wear */
    int       flash_loc;       /* its hitFlash uniform, -1 without one */
    Texture2D snake_scales;   /* the Drowned Wyrm's atlas (tools/gen_snake_texture.lua) */
    SnakeRig  snake_rig;
    SnakeTrail snake_trails[SNAKE_TRAILS];
    SnakePlace snake_place;   /* the snake being drawn: where its slither put it */
    Transform pose[MAX_BONES], layer[MAX_BONES];
    Transform *out_frames[1];
    float step_phase[SIM_MAX_ENTITIES];
    float last_time[SIM_MAX_ENTITIES];
    bool  step_init[SIM_MAX_ENTITIES];
    u8    boss_last_move[SIM_MAX_ENTITIES];  /* cosmetic: blends recovery follow-through */
    u8    boss_last_combo[SIM_MAX_ENTITIES];
    float boss_recover_max[SIM_MAX_ENTITIES];
    /* the Drowned Wyrm (render-side moods, all derived from sim state) */
    float snake_look[SIM_MAX_ENTITIES];       /* radians: where its head would rather be facing */
    u8    snake_flash[SIM_MAX_ENTITIES];      /* hit_flash_ticks last frame */
    float snake_hit_at[SIM_MAX_ENTITIES];     /* seconds, when it was last hurt */
    u8    snake_screamed[SIM_MAX_ENTITIES];   /* boss phase it last screamed at */
    float snake_scream_at[SIM_MAX_ENTITIES];  /* seconds, when its head snapped round */
    /* how far each stands above or below the smooth land (settle) */
    u32   settle_id[SIM_MAX_ENTITIES];
    float settle_at[SIM_MAX_ENTITIES], settle_by[SIM_MAX_ENTITIES];
    /* new monsters condense out of the mist, far ones sink back into it */
    u32   seen_id[SIM_MAX_ENTITIES];          /* entity id the slot last drew */
    float seen_at[SIM_MAX_ENTITIES];          /* seconds, when it was first drawn */
    Color veil;                               /* the fog colour they come out of */
    Vector3 eye;                              /* the camera this frame */
};

/* ---------------------------------------------------------------- loading */

static int find_bone(const Model *m, const char *name)
{
    for (int i = 0; i < (int)m->skeleton.boneCount; ++i) if (strcmp(m->skeleton.bones[i].name, name) == 0) return i;
    return -1;
}

/* A direction of the model at rest, as its bone sees it. */
static Vector3 to_bone(const Model *m, int bone, Vector3 d) { return Vector3RotateByQuaternion(d, QuaternionInvert(m->skeleton.bindPose[bone].rotation)); }

/* The vertex furthest from a bone that moves with it: a claw, a fang, the end
 * of a blade. In the bone's own space. */
static Vector3 far_end(const Model *m, int bone)
{
    Vector3 best = { 0 };
    if (bone < 0) return best;
    const Transform b = m->skeleton.bindPose[bone];
    for (int i = 0; i < m->meshCount; ++i) {
        const Mesh *mesh = &m->meshes[i];
        for (int k = 0; mesh->boneIndices && mesh->boneWeights && k < mesh->vertexCount; ++k) {
            bool mine = false;
            for (int j = 0; j < 4; ++j) mine |= mesh->boneIndices[4 * k + j] == bone && mesh->boneWeights[4 * k + j] > 0.5f;
            const Vector3 d = Vector3Subtract((Vector3){ mesh->vertices[3 * k], mesh->vertices[3 * k + 1], mesh->vertices[3 * k + 2] }, b.translation);
            if (mine && Vector3LengthSqr(d) > Vector3LengthSqr(best)) best = d;
        }
    }
    return to_bone(m, bone, best);
}

static void load_kind(MobModel *k, const char *file)
{
    const char *path = TextFormat("%sassets/mobs/%s.glb", GetApplicationDirectory(), file);
    if (!FileExists(path)) { TraceLog(LOG_WARNING, "missing mob model %s, drawing a stand-in", path); return; }
    k->model = LoadModel(path);
    k->anims = LoadModelAnimations(path, &k->anim_count);
    for (int c = 0; c < CLIP_COUNT; ++c) {
        k->clip[c] = -1;
        for (int i = 0; i < k->anim_count; ++i)
            if (strcmp(k->anims[i].name, CLIP_NAMES[c]) == 0) k->clip[c] = i;
    }
    k->bone_count = (int)k->model.skeleton.boneCount;
    k->eyes = find_bone(&k->model, "eyes");
    k->core = find_bone(&k->model, "core");
    k->hips = find_bone(&k->model, "hips");
    if (k->hips < 0) k->hips = find_bone(&k->model, "root");
    if (k->hips < 0) k->hips = 0;
    k->spine      = find_bone(&k->model, "spine");
    k->chest      = find_bone(&k->model, "chest");
    k->neck       = find_bone(&k->model, "neck");
    k->head       = find_bone(&k->model, "head");
    k->jaw        = find_bone(&k->model, "jaw");
    k->upperarm_r = find_bone(&k->model, "upperarm.R");
    k->forearm_r  = find_bone(&k->model, "forearm.R");
    k->hand_r     = find_bone(&k->model, "hand.R");
    k->weapon     = find_bone(&k->model, "weapon");
    k->upperarm_l = find_bone(&k->model, "upperarm.L");
    k->forearm_l  = find_bone(&k->model, "forearm.L");
    k->hand_l     = find_bone(&k->model, "hand.L");
    k->thigh_r    = find_bone(&k->model, "thigh.R");
    k->shin_r     = find_bone(&k->model, "shin.R");
    k->thigh_l    = find_bone(&k->model, "thigh.L");
    k->shin_l     = find_bone(&k->model, "shin.L");
    k->cape[0]    = find_bone(&k->model, "cape_1");
    k->cape[1]    = find_bone(&k->model, "cape_2");
    k->cape[2]    = find_bone(&k->model, "cape_3");
    k->loin[0]    = find_bone(&k->model, "loin_1");
    k->loin[1]    = find_bone(&k->model, "loin_2");
    k->weapon_tip  = far_end(&k->model, k->weapon);
    k->hand_tip[0] = far_end(&k->model, k->hand_r);
    k->hand_tip[1] = far_end(&k->model, k->hand_l);
    const bool snake = find_bone(&k->model, "jaw_l") >= 0;      /* its jaws come apart: the mouth is measured from the head */
    k->mouth_bone = snake ? k->head : k->jaw;
    if (k->mouth_bone >= 0) {
        k->mouth = to_bone(&k->model, k->mouth_bone, snake ? (Vector3){ 0.0f, -0.55f, 0.85f } : (Vector3){ 0.0f, 0.0f, 0.12f });
        k->gaze  = to_bone(&k->model, k->mouth_bone, (Vector3){ 0.0f, 0.0f, 1.0f });
    }
    k->loaded = k->model.meshCount > 0 && k->bone_count > 0 && k->bone_count <= MAX_BONES && k->clip[CLIP_IDLE] >= 0;
    if (!k->loaded) TraceLog(LOG_WARNING, "mob model %s is not usable, drawing a stand-in", path);
}

MobRenderer *mob_render_create(void)
{
    MobRenderer *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    for (u32 i = 0; i < SIM_MAX_ENTITIES; ++i) m->snake_hit_at[i] = m->snake_scream_at[i] = -100.0f;
    for (int k = 1; k < MOB_KIND_COUNT; ++k) if (LOOKS[k].file) load_kind(&m->kinds[k], LOOKS[k].file);
    const char *scales_path = TextFormat("%sassets/textures/snake_scales.png", GetApplicationDirectory());
    if (FileExists(scales_path)) {
        m->snake_scales = LoadTexture(scales_path);
        SetTextureFilter(m->snake_scales, TEXTURE_FILTER_POINT);
        SetTextureWrap(m->snake_scales, TEXTURE_WRAP_REPEAT);
    }
    MobModel *snake = &m->kinds[MOB_WATER_SNAKE];
    if (snake->loaded && !snake_rig_init(&m->snake_rig, &snake->model)) {
        TraceLog(LOG_WARNING, "water_snake.glb lacks the snake bones, drawing a stand-in");
        snake->loaded = false;
    }
    return m;
}

void mob_render_set_feel(MobRenderer *m, const Feel *feel) { if (m) m->feel = feel; }
void mob_render_set_veil(MobRenderer *m, Color fog) { if (m) m->veil = fog; }
static void finish_blocks(MobRenderer *m);

void mob_render_set_eye(MobRenderer *m, Vector3 eye)
{
    if (!m) return;
    m->eye = eye;
    if (voxel_look() && !m->blocks_made) {
        mob_render_prepare_voxels(m);
        finish_blocks(m);
    }
}

#define VEIL_APPEAR_S  1.4f    /* a new monster takes this long to condense out of the mist */
#define VEIL_FAR_FROM  130.0f  /* monsters further than this fade back into it ... */
#define VEIL_FAR_TO    152.0f  /* ... and are gone at this, before the sim lets them go (160 m) */

/* 0 = drawn as it is, 1 = all mist. Render only. */
static float mob_veil(MobRenderer *m, const Entity *e, Vector3 pos, Vector3 eye, float time, bool corpse)
{
    if (corpse || e->team != TEAM_MONSTER) return 0.0f;
    u32 slot = e->id % SIM_MAX_ENTITIES;
    if (m->seen_id[slot] != e->id + 1u) { m->seen_id[slot] = e->id + 1u; m->seen_at[slot] = time; }
    float age = time - m->seen_at[slot];
    float k = Clamp(age / VEIL_APPEAR_S, 0.0f, 1.0f);
    float appear = 1.0f - k * k * (3.0f - 2.0f * k);
    float d = Clamp((Vector3Distance(pos, eye) - VEIL_FAR_FROM) / (VEIL_FAR_TO - VEIL_FAR_FROM), 0.0f, 1.0f);
    float away = mob_def((MobKind)e->mob_kind)->boss ? 0.0f : d * d * (3.0f - 2.0f * d);
    return fmaxf(appear, away);
}

/* The sim lifts monsters from block to block in jerks. Drawn, they ride along
 * the smooth land, on the mean height of the blocks under their stance, and
 * ease over the steps; in the low-poly look on the land itself. One on a wall
 * or in the air is where the sim has it. Returns the metres to move the body by. */
static float settle(MobRenderer *m, const Entity *e, Vector3 pos, float scale, float time)
{
    const Ground g = m->ground;
    if (!g.height) return 0.0f;
    const float reach = 0.3f * scale, land = g.height(g.ctx, pos.x, pos.y, pos.z, NULL);
    float want = pos.y - land;
    if (fabsf(want) < 0.6f) {
        want = 0.0f;
        if (g.block_top) {
            float mean = g.block_top(g.ctx, pos.x, pos.y, pos.z);
            for (int i = 0; i < 4; ++i)
                mean += g.block_top(g.ctx, pos.x + (i & 1 ? reach : -reach), pos.y, pos.z + (i & 2 ? reach : -reach));
            want = Clamp(mean / 5.0f - land, -0.25f, 0.25f);
        }
    }

    u32 slot = e->id % SIM_MAX_ENTITIES;
    float dt = time - m->settle_at[slot];
    m->settle_at[slot] = time;
    if (m->settle_id[slot] != e->id || dt < 0.0f || dt > 0.5f) m->settle_by[slot] = want;
    m->settle_id[slot] = e->id;
    m->settle_by[slot] += (want - m->settle_by[slot]) * (1.0f - expf(-dt * 14.0f));
    return land + m->settle_by[slot] - pos.y;
}

void mob_render_set_ground(MobRenderer *m, Ground ground) { if (m) m->ground = ground; }

void mob_render_set_material(MobRenderer *m, Shader shader, Texture2D grit)
{
    if (!m) return;
    m->shader = shader;
    m->flash_loc = GetShaderLocation(shader, "hitFlash");
    for (int k = 0; k < MOB_KIND_COUNT; ++k) {
        MobModel *mm = &m->kinds[k];
        if (!mm->loaded) continue;
        Texture2D tex = (k == MOB_WATER_SNAKE && m->snake_scales.id > 0) ? m->snake_scales : grit;
        for (int i = 0; i < mm->model.materialCount; ++i) {
            mm->model.materials[i].shader = shader;
            if (tex.id > 0) mm->model.materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = tex;
        }
    }
}

/* One figure on its way into blocks: cut on a worker, uploaded on the main thread. */
typedef struct SkinCut {
    MobRenderer *of;
    const Model *model;
    const Image *atlas;
    float        size;
    VoxelSkin   *made, **to;
} SkinCut;

static void skin_cut_run(void *data, int worker)
{
    (void)worker;
    SkinCut *c = data;
    c->made = voxel_skin_cut(c->model, c->size, c->atlas, NULL);
}

static void skin_cut_done(void *data)
{
    SkinCut *c = data;
    MobRenderer *m = c->of;
    if (c->made) voxel_skin_upload(c->made);
    *c->to = c->made;
    if (--m->cuts_left > 0) return;
    m->blocks_made = true;
    UnloadImage(m->scale_image);
    m->scale_image = (Image){ 0 };
}

static void finish_blocks(MobRenderer *m)
{
    if (!m->jobs || m->cuts_left == 0) return;
    jobs_wait_idle(m->jobs);
    jobs_collect(m->jobs, JOBS_CAPACITY);
}

/* Every creature, whether it is about or not: cut one by one they would each
 * cost a hitch in the middle of a fight. */
void mob_render_set_jobs(MobRenderer *m, JobPool *jobs) { if (m) m->jobs = jobs; }

void mob_render_prepare_voxels(MobRenderer *m)
{
    enum { CUTS = 3, PRIORITY = 1 };   /* the forest comes first */
    if (!m || m->blocks_made || m->cuts) return;
    m->cuts = calloc(MOB_KIND_COUNT * CUTS, sizeof *m->cuts);
    if (!m->cuts) return;
    m->scale_image = LoadImageFromTexture(m->snake_scales);
    int n = 0;
    for (int k = 0; k < MOB_KIND_COUNT; ++k) {
        MobModel *mm = &m->kinds[k];
        if (!mm->loaded) continue;
        BoundingBox b = GetModelBoundingBox(mm->model);
        float size = Clamp((b.max.y - b.min.y) / 32.0f, 0.045f, 0.1f);
        if (k == MOB_WATER_SNAKE) {
            m->cuts[n++] = (SkinCut){ m, &mm->model, m->scale_image.data ? &m->scale_image : NULL, SNAKE_BLOCK, NULL, &mm->blocks };
            continue;
        }
        m->cuts[n++] = (SkinCut){ m, &mm->model, NULL, size, NULL, &mm->blocks };
#ifndef __EMSCRIPTEN__
        m->cuts[n++] = (SkinCut){ m, &mm->model, NULL, b.max.y - b.min.y < 2.5f ? FIGURE_BLOCK : 2.0f * FIGURE_BLOCK, NULL, &mm->near_blocks };
#endif
        m->cuts[n++] = (SkinCut){ m, &mm->model, NULL, size * FAR_BLOCKS, NULL, &mm->far_blocks };
    }
    m->cuts_left = n;
    if (n == 0) { m->blocks_made = true; UnloadImage(m->scale_image); }
    for (int i = 0; i < n; ++i) {
        if (m->jobs && jobs_submit(m->jobs, PRIORITY, skin_cut_run, skin_cut_done, &m->cuts[i])) continue;
        skin_cut_run(&m->cuts[i], 0);
        skin_cut_done(&m->cuts[i]);
    }
}

void mob_render_destroy(MobRenderer *m)
{
    if (!m) return;
    finish_blocks(m);
    free(m->cuts);
    if (m->snake_scales.id > 0) UnloadTexture(m->snake_scales);
    for (int k = 0; k < MOB_KIND_COUNT; ++k) {
        MobModel *mm = &m->kinds[k];
        if (mm->anims) UnloadModelAnimations(mm->anims, mm->anim_count);
        if (mm->model.meshCount) UnloadModel(mm->model);
        voxel_skin_free(mm->blocks);
        voxel_skin_free(mm->near_blocks);
        voxel_skin_free(mm->far_blocks);
    }
    free(m);
}

/* --------------------------------------------------------------- sampling */

static bool has_clip(const MobModel *k, MobClip c) { return k->clip[c] >= 0; }

static int last_frame(const MobModel *k, MobClip c)
{
    return has_clip(k, c) ? k->anims[k->clip[c]].keyframeCount - 1 : 0;
}

static void blend(Transform *out, const Transform *a, const Transform *b, float t, int n)
{
    for (int i = 0; i < n; ++i) {
        out[i].translation = Vector3Lerp(a[i].translation, b[i].translation, t);
        out[i].rotation    = QuaternionSlerp(a[i].rotation, b[i].rotation, t);
        out[i].scale       = Vector3Lerp(a[i].scale, b[i].scale, t);
    }
}

/* Loops wrap on the last frame, which repeats the first; one-shots clamp. */
static void sample(const MobModel *k, MobClip c, float frame, bool loop, Transform *out)
{
    const ModelAnimation *anim = &k->anims[has_clip(k, c) ? k->clip[c] : k->clip[CLIP_IDLE]];
    int last = anim->keyframeCount - 1;
    if (last <= 0) { memcpy(out, anim->keyframePoses[0], sizeof(Transform) * (size_t)k->bone_count); return; }
    frame = loop ? fmodf(fmaxf(frame, 0.0f), (float)last) : Clamp(frame, 0.0f, (float)last);
    int f0 = (int)frame, f1 = f0 < last ? f0 + 1 : last;
    blend(out, anim->keyframePoses[f0], anim->keyframePoses[f1], frame - (float)f0, k->bone_count);
}

/* Locomotion: idle when standing; moving clips are sampled by travelled
 * distance (a per-entity cycle phase), so feet keep pace when speed changes
 * instead of sliding with the wall clock. */
static void locomotion(MobRenderer *m, const MobModel *k, const MobLook *look, float speed, float time, float phase, float idle_phase)
{
    float idle_frame = time * 60.0f + idle_phase * 97.0f;
    sample(k, CLIP_IDLE, idle_frame, true, m->pose);
    if (speed < 0.05f) return;

    MobClip clip = CLIP_MOVE;
    if (look->walk_speed > 0.0f && has_clip(k, CLIP_WALK) && speed < (look->walk_speed + look->move_speed) * 0.5f) {
        clip = CLIP_WALK;
    } else if (look->charge_speed > 0.0f && has_clip(k, CLIP_CHARGE) && speed > (look->move_speed + look->charge_speed) * 0.5f) {
        clip = CLIP_CHARGE;
    }
    sample(k, clip, phase * (float)last_frame(k, clip), true, m->layer);
    blend(m->pose, m->pose, m->layer, Clamp(speed / 0.6f, 0.0f, 1.0f), k->bone_count);
}

/* A one-shot on top of the current pose, faded in over a few frames. */
static void one_shot(MobRenderer *m, const MobModel *k, MobClip c, float frame, float weight)
{
    if (!has_clip(k, c) || weight <= 0.0f) return;
    sample(k, c, frame, false, m->layer);
    float w = weight * Clamp((frame + 1.0f) / BLEND_IN_FRAMES, 0.0f, 1.0f);
    blend(m->pose, m->pose, m->layer, w, k->bone_count);
}

static Quaternion q_axis(float x, float y, float z, float deg)
{
    if (fabsf(deg) < 0.001f) return QuaternionIdentity();
    return QuaternionFromAxisAngle(Vector3Normalize((Vector3){ x, y, z }), deg * DEG2RAD);
}

static void rot_b(Transform *pose, const MobModel *k, int bone, float x, float y, float z, float deg)
{
    if (bone < 0 || bone >= k->bone_count || fabsf(deg) < 0.001f) return;
    pose[bone].rotation = QuaternionMultiply(q_axis(x, y, z, deg), pose[bone].rotation);
}

static float smooth01(float t)
{
    t = Clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* The Hollow King's unseen step: he thins out until he is gone, and stands
 * behind you as suddenly. */
static float step_veil(const Entity *e, float alpha)
{
    const float left = (float)e->timer_ticks - alpha, gone = 24.0f;      /* STEP_ARRIVE in sim_bosses.c */
    return left > gone ? smooth01(1.0f - (left - gone) / ((float)sim_mob_windup_ticks(e) - gone)) : smooth01(1.0f - (gone - left) / 7.0f);
}

static float ease_in_pow(float t, float p)
{
    t = Clamp(t, 0.0f, 1.0f);
    return powf(t, p);
}

static float ease_out_pow(float t, float p)
{
    t = Clamp(t, 0.0f, 1.0f);
    return 1.0f - powf(1.0f - t, p);
}

/* Complex multi-bone procedural animation layered over the boss rig so every
 * Dark Souls 3 move reads unmistakably from body weight, weapon arc, jaw,
 * limbs, and cape physics. */
static void apply_boss_procedural(MobRenderer *m, const MobModel *k, const Entity *e,
                                  u32 slot, float alpha, float time, float speed)
{
    u8 phase = e->boss_phase;
    float p_amp = 1.0f + 0.14f * (float)phase;
    float ph_t = time * (1.8f + 0.45f * (float)phase) + (float)(e->id % 13u) * 0.7f;
    float breath = sinf(ph_t) + 0.25f * sinf(ph_t * 2.3f);

    /* Menacing idle/stalking presence across spine, shoulders, head and jaw. */
    Transform *hips = (k->hips >= 0 && k->hips < k->bone_count) ? &m->pose[k->hips] : NULL;
    if (hips) {
        hips->translation.y += breath * 0.025f * p_amp;
        rot_b(m->pose, k, k->hips, 0, 1, 0, sinf(ph_t * 0.5f) * 3.5f * p_amp);
        rot_b(m->pose, k, k->spine, 1, 0, 0, 4.0f * p_amp + breath * 2.0f);
        rot_b(m->pose, k, k->chest, 1, 0, 0, 3.0f + breath * 2.8f * p_amp);
        rot_b(m->pose, k, k->chest, 0, 0, 1, sinf(ph_t * 0.7f) * 2.5f * p_amp);
        rot_b(m->pose, k, k->neck, 1, 0, 0, -4.0f - breath * 1.4f);
        rot_b(m->pose, k, k->head, 0, 1, 0, sinf(ph_t * 0.8f) * 4.5f);
        rot_b(m->pose, k, k->jaw, 1, 0, 0, (4.0f + 5.0f * (float)phase) + fmaxf(breath, 0.0f) * 7.0f);
        rot_b(m->pose, k, k->upperarm_r, 0, 0, 1, -8.0f - 4.0f * (float)phase);
        rot_b(m->pose, k, k->upperarm_l, 0, 0, 1, 6.0f + 3.0f * (float)phase);
    }

    /* Locomotion weight: leaning stalk forward as speed climbs. */
    float move_k = Clamp(speed / 5.0f, 0.0f, 1.3f);
    if (move_k > 0.05f) {
        rot_b(m->pose, k, k->spine, 1, 0, 0, 8.0f * move_k);
        rot_b(m->pose, k, k->chest, 1, 0, 0, 6.0f * move_k);
        rot_b(m->pose, k, k->head, 1, 0, 0, -10.0f * move_k);
    }

    /* Determine whether we are driving an active windup or decaying recovery. */
    float cape_whip = 0.0f;
    float shake = 0.0f;
    if (e->ai_state == AI_WINDUP || e->ai_state == AI_ACT || e->ai_state == AI_RECOVER) {
        BossMove mv;
        u8 combo_parity;
        float p;        /* 0..1 progress through windup */
        float env = 1.0f; /* 1 during windup, fades during recover */
        if (e->ai_state == AI_WINDUP) {
            u32 total = sim_mob_windup_ticks(e);
            p = total > 0 ? Clamp(((float)(total > e->timer_ticks ? total - e->timer_ticks : 0) + alpha) / (float)total, 0.0f, 1.0f) : 1.0f;
            mv = (BossMove)e->boss_move;
            combo_parity = e->boss_combo;
            m->boss_last_move[slot] = e->boss_move;
            m->boss_last_combo[slot] = e->boss_combo;
            m->boss_recover_max[slot] = 0.0f;
        } else if (e->ai_state == AI_ACT) {      /* the end of the windup, held for as long as the move goes on */
            p = 1.0f;
            mv = (BossMove)e->boss_move;
            combo_parity = 0;
            m->boss_recover_max[slot] = 0.0f;
        } else {
            if (m->boss_recover_max[slot] < (float)e->timer_ticks)
                m->boss_recover_max[slot] = fmaxf((float)e->timer_ticks, 18.0f);
            float r = Clamp(((float)e->timer_ticks - alpha) / fmaxf(m->boss_recover_max[slot], 1.0f), 0.0f, 1.0f);
            p = 1.0f;
            env = smooth01(r);
            mv = (BossMove)m->boss_last_move[slot];
            combo_parity = m->boss_last_combo[slot];
        }

        float hip_y = 0.0f, hip_z = 0.0f, hip_sx = 1.0f, hip_sy = 1.0f;
        float spine_x = 0, spine_y = 0, spine_z = 0;
        float chest_x = 0, chest_y = 0, chest_z = 0;
        float head_x = 0, head_y = 0, jaw_x = 0;
        float ua_rx = 0, ua_ry = 0, ua_rz = 0, fa_rx = 0, wep_x = 0, wep_z = 0;
        float ua_lx = 0, ua_ly = 0, ua_lz = 0, fa_lx = 0;
        float tl_x = 0, tr_x = 0, sl_x = 0, sr_x = 0;

        const BossPose pose = boss_move_def(mv)->pose;
        switch (pose) {
        case BOSS_POSE_SWEEP:
        case BOSS_POSE_CHAIN: {
            float side = (combo_parity & 1) ? -1.0f : 1.0f;
            /* Classic DS3 windup -> brief terrifying hold -> explosive snap. */
            float coil = smooth01(p / 0.65f);
            float snap = p > 0.78f ? ease_out_pow((p - 0.78f) / 0.22f, 2.5f) : 0.0f;
            if (p > 0.62f && p <= 0.80f) shake = 1.8f;
            float arc = (coil * (1.0f - snap) * -1.0f + snap * 1.35f) * side;

            hip_y  = -0.10f * coil + 0.04f * snap;
            hip_z  = 0.14f * snap;
            hip_sy = 1.0f - 0.06f * coil + 0.04f * snap;
            hip_sx = 1.0f + 0.04f * coil;
            spine_y = arc * 26.0f;
            spine_x = -8.0f * coil + 20.0f * snap;
            chest_y = arc * 42.0f;
            chest_x = -12.0f * coil + 22.0f * snap;
            chest_z = arc * -8.0f;
            head_y  = -arc * 32.0f;
            jaw_x   = 18.0f * coil + 26.0f * snap;

            ua_rx = -48.0f * coil * (1.0f - snap) + 52.0f * snap;
            ua_ry = arc * 52.0f;
            ua_rz = -36.0f * side * coil + 24.0f * side * snap;
            fa_rx = -28.0f * coil * (1.0f - snap) + 12.0f * snap;
            wep_x = -22.0f * coil + 44.0f * snap;
            wep_z = 26.0f * arc;

            ua_lx = -18.0f * coil + 30.0f * snap;
            ua_ly = -arc * 35.0f;
            ua_lz = 22.0f * side * coil - 12.0f * side * snap;
            fa_lx = -32.0f * coil;
            cape_whip = 35.0f * snap + 10.0f * coil;
            break;
        }
        case BOSS_POSE_THRUST: {
            float crouch = smooth01(p / 0.58f);
            float rush   = p > 0.68f ? ease_in_pow((p - 0.68f) / 0.32f, 1.6f) : 0.0f;
            if (p > 0.55f && p <= 0.72f) shake = 2.4f;

            hip_y  = -0.26f * crouch - 0.12f * rush;
            hip_z  = -0.10f * crouch + 0.34f * rush;
            hip_sy = 1.0f - 0.12f * crouch;
            hip_sx = 1.0f + 0.08f * crouch;
            spine_x = 22.0f * crouch + 16.0f * rush;
            chest_x = 18.0f * crouch + 18.0f * rush;
            chest_y = -24.0f * crouch * (1.0f - rush) + 12.0f * rush;
            head_x  = -28.0f * crouch - 16.0f * rush;
            jaw_x   = 18.0f * crouch + 24.0f * rush;

            /* Weapon cocked back like a javelin, then driven straight through. */
            ua_rx = 32.0f * crouch * (1.0f - rush) - 78.0f * rush;
            ua_rz = -22.0f * crouch * (1.0f - rush);
            fa_rx = -48.0f * crouch * (1.0f - rush) + 12.0f * rush;
            wep_x = -68.0f * crouch * (1.0f - rush) - 80.0f * rush;

            ua_lx = 36.0f * crouch + 24.0f * rush;
            ua_lz = 24.0f;
            fa_lx = -25.0f;
            tl_x  = 34.0f * rush;
            tr_x  = -38.0f * rush;
            sl_x  = 22.0f * rush;
            sr_x  = 26.0f * rush;
            cape_whip = 58.0f * rush + 14.0f * crouch;
            break;
        }
        case BOSS_POSE_OVERHEAD: {
            float hoist = smooth01(p / 0.68f);
            float drop  = p > 0.78f ? ease_in_pow((p - 0.78f) / 0.22f, 2.2f) : 0.0f;
            if (p > 0.64f && p <= 0.80f) shake = 2.6f;

            hip_y  = 0.30f * hoist * (1.0f - drop) - 0.38f * drop;
            hip_z  = 0.20f * drop;
            hip_sy = 1.0f + 0.12f * hoist * (1.0f - drop) - 0.18f * drop;
            hip_sx = 1.0f - 0.05f * hoist * (1.0f - drop) + 0.12f * drop;
            spine_x = -18.0f * hoist * (1.0f - drop) + 34.0f * drop;
            chest_x = -20.0f * hoist * (1.0f - drop) + 36.0f * drop;
            head_x  = -28.0f * hoist * (1.0f - drop) + 22.0f * drop;
            jaw_x   = 34.0f * hoist;

            ua_rx = -118.0f * hoist * (1.0f - drop) + 52.0f * drop;
            ua_lx = -114.0f * hoist * (1.0f - drop) + 46.0f * drop;
            ua_rz = -12.0f * hoist;
            ua_lz = 12.0f * hoist;
            fa_rx = -22.0f * hoist * (1.0f - drop) + 18.0f * drop;
            fa_lx = -26.0f * hoist * (1.0f - drop) + 18.0f * drop;
            wep_x = -26.0f * hoist * (1.0f - drop) + 74.0f * drop;
            tr_x  = -24.0f * drop;
            tl_x  = -24.0f * drop;
            sr_x  = 30.0f * drop;
            sl_x  = 30.0f * drop;
            cape_whip = 24.0f * hoist + 64.0f * drop;
            break;
        }
        case BOSS_POSE_RAISE: {
            float raise = smooth01(p / 0.65f);
            float call  = p > 0.78f ? ease_out_pow((p - 0.78f) / 0.22f, 2.0f) : 0.0f;
            shake = 2.0f * raise;
            spine_x = -14.0f * raise * (1.0f - call) + 14.0f * call;
            chest_x = -16.0f * raise * (1.0f - call) + 16.0f * call;
            head_x  = -32.0f * raise * (1.0f - call) + 10.0f * call;
            jaw_x   = 30.0f * raise;
            ua_lx = -125.0f * raise * (1.0f - call) - 24.0f * call;
            ua_lz = 20.0f * raise;
            fa_lx = -16.0f * raise;
            ua_rx = -58.0f * raise;
            ua_rz = -26.0f * raise;
            wep_x = -40.0f * raise;
            cape_whip = 32.0f * raise;
            break;
        }
        case BOSS_POSE_SPREAD: {
            float draw  = smooth01(p / 0.68f);
            float burst = p > 0.76f ? ease_out_pow((p - 0.76f) / 0.24f, 2.5f) : 0.0f;
            shake = 2.4f * draw * (1.0f - burst);
            hip_y   = -0.18f * draw * (1.0f - burst) + 0.08f * burst;
            spine_x = 24.0f * draw * (1.0f - burst) - 20.0f * burst;
            chest_x = 20.0f * draw * (1.0f - burst) - 22.0f * burst;
            head_x  = 18.0f * draw * (1.0f - burst) - 24.0f * burst;
            jaw_x   = 34.0f * burst;
            ua_rx = -40.0f * draw * (1.0f - burst) - 18.0f * burst;
            ua_lx = -40.0f * draw * (1.0f - burst) - 18.0f * burst;
            ua_rz = 48.0f * draw * (1.0f - burst) - 72.0f * burst;
            ua_lz = -48.0f * draw * (1.0f - burst) + 72.0f * burst;
            fa_rx = -58.0f * draw * (1.0f - burst);
            fa_lx = -58.0f * draw * (1.0f - burst);
            cape_whip = 68.0f * burst + 10.0f * draw;
            break;
        }
        case BOSS_POSE_CHANT: {
            float chant = smooth01(p);
            shake = 1.6f * sinf(p * PI);
            hip_y   = -0.06f * sinf(p * PI);
            spine_x = 18.0f * (1.0f - chant) - 12.0f * chant;
            chest_x = 12.0f * sinf(p * PI * 2.0f);
            head_x  = -22.0f * chant;
            jaw_x   = 26.0f * sinf(p * PI);
            ua_rx = -72.0f * chant;
            ua_lx = -72.0f * chant;
            ua_rz = -18.0f * chant;
            ua_lz = 18.0f * chant;
            fa_rx = -28.0f * chant;
            fa_lx = -28.0f * chant;
            wep_x = -35.0f * chant;
            cape_whip = 26.0f * chant;
            break;
        }
        case BOSS_POSE_ROAR: {
            /* Fall to a trembling kneel, then erupt skyward in a DS3 roar. */
            float kneel = smooth01(p / 0.50f);
            float roar  = p > 0.54f ? ease_out_pow((p - 0.54f) / 0.30f, 2.2f) : 0.0f;
            float settle = p > 0.86f ? smooth01((p - 0.86f) / 0.14f) : 0.0f;
            float r = roar * (1.0f - settle * 0.6f);
            shake = 4.0f * (p < 0.86f ? (0.4f + 0.6f * kneel) : 0.2f);

            hip_y   = -0.38f * kneel * (1.0f - roar) + 0.12f * r;
            hip_sy  = 1.0f - 0.14f * kneel * (1.0f - roar) + 0.10f * r;
            hip_sx  = 1.0f + 0.08f * kneel * (1.0f - roar) - 0.04f * r;
            spine_x = 28.0f * kneel * (1.0f - roar) - 24.0f * r;
            chest_x = 26.0f * kneel * (1.0f - roar) - 28.0f * r;
            head_x  = 24.0f * kneel * (1.0f - roar) - 34.0f * r;
            jaw_x   = 44.0f * r + 10.0f * kneel;
            ua_rx = -32.0f * kneel * (1.0f - roar) - 36.0f * r;
            ua_lx = -32.0f * kneel * (1.0f - roar) - 36.0f * r;
            ua_rz = 42.0f * kneel * (1.0f - roar) - 82.0f * r;
            ua_lz = -42.0f * kneel * (1.0f - roar) + 82.0f * r;
            fa_rx = -50.0f * kneel * (1.0f - roar);
            fa_lx = -50.0f * kneel * (1.0f - roar);
            wep_x = -24.0f * r;
            cape_whip = 80.0f * r + 18.0f * kneel;
            break;
        }
        case BOSS_POSE_STOMP: {        /* a knee drawn up to the chest, then all of its weight at once */
            float lift = smooth01(p / 0.66f);
            float drop = p > 0.80f ? ease_in_pow((p - 0.80f) / 0.20f, 2.4f) : 0.0f, up = lift * (1.0f - drop);
            shake   = 2.0f * up;
            hip_y   = 0.16f * up - 0.34f * drop;
            hip_sy  = 1.0f + 0.08f * up - 0.16f * drop;
            hip_sx  = 1.0f + 0.12f * drop;
            spine_x = -12.0f * up + 26.0f * drop;
            spine_z = 10.0f * up;
            chest_x = -10.0f * up + 24.0f * drop;
            head_x  = 14.0f * up - 10.0f * drop;
            jaw_x   = 16.0f * up + 34.0f * drop;
            tr_x    = -82.0f * up - 10.0f * drop;
            sr_x    = 70.0f * up + 20.0f * drop;
            sl_x    = 10.0f * up + 26.0f * drop;
            tl_x    = -18.0f * drop;
            ua_rx = -30.0f * up + 24.0f * drop;  ua_rz = -44.0f * up - 18.0f * drop;
            ua_lx = -30.0f * up + 24.0f * drop;  ua_lz = 44.0f * up + 18.0f * drop;
            cape_whip = 18.0f * up + 60.0f * drop;
            break;
        }
        case BOSS_POSE_HURL: {         /* down for it, up over the head, and away */
            float stoop = smooth01(p / 0.30f), hoist = smooth01((p - 0.28f) / 0.36f);
            float fling = p > 0.80f ? ease_out_pow((p - 0.80f) / 0.20f, 2.0f) : 0.0f, low = stoop * (1.0f - hoist), high = hoist * (1.0f - fling);
            shake   = 1.6f * high;
            hip_y   = -0.30f * low + 0.06f * high - 0.08f * fling;
            hip_z   = -0.08f * high + 0.22f * fling;
            spine_x = 38.0f * low - 16.0f * high + 30.0f * fling;
            chest_x = 34.0f * low - 18.0f * high + 32.0f * fling;
            head_x  = -20.0f * low - 10.0f * high + 4.0f * fling;
            jaw_x   = 10.0f * high + 34.0f * fling;
            ua_rx = -40.0f * low - 148.0f * high - 48.0f * fling;
            ua_lx = -40.0f * low - 148.0f * high - 48.0f * fling;
            ua_rz = -10.0f * high;  ua_lz = 10.0f * high;
            fa_rx = -20.0f * low - 34.0f * high - 6.0f * fling;
            fa_lx = -20.0f * low - 34.0f * high - 6.0f * fling;
            tl_x  = -26.0f * low + 18.0f * fling;  tr_x = -26.0f * low - 22.0f * fling;
            sl_x  = 40.0f * low;  sr_x = 40.0f * low + 14.0f * fling;
            wep_x = -30.0f * high;
            cape_whip = 14.0f * high + 52.0f * fling;
            break;
        }
        case BOSS_POSE_RETCH: {        /* it swells, heaves twice, and lets go */
            float swell = smooth01(p / 0.7f), heave = p < 0.78f ? sinf(p * 22.0f) * swell : 0.0f;
            float spew = p > 0.78f ? ease_out_pow((p - 0.78f) / 0.22f, 2.2f) : 0.0f, held = swell * (1.0f - spew);
            shake   = 2.6f * held + 2.0f * spew;
            hip_y   = -0.10f * held - 0.14f * spew;
            hip_sx  = 1.0f + 0.10f * held + 0.03f * heave;
            spine_x = -20.0f * held + 5.0f * heave + 36.0f * spew;
            chest_x = -24.0f * held + 8.0f * heave + 30.0f * spew;
            head_x  = -26.0f * held + 9.0f * heave - 24.0f * spew;
            jaw_x   = 12.0f * held + 58.0f * spew;
            ua_rx = 26.0f * held + 44.0f * spew;  ua_rz = -26.0f * held - 40.0f * spew;
            ua_lx = 26.0f * held + 44.0f * spew;  ua_lz = 26.0f * held + 40.0f * spew;
            fa_rx = -46.0f * held;  fa_lx = -46.0f * held;
            sl_x = sr_x = 22.0f * spew;  tl_x = tr_x = -16.0f * spew;
            cape_whip = 30.0f * spew;
            break;
        }
        case BOSS_POSE_COMMAND: {      /* no flourish: upright, one arm out, the palm turned down */
            float rise = smooth01(p / 0.45f), press = smooth01((p - 0.72f) / 0.28f);
            hip_y   = 0.06f * rise;
            spine_x = -8.0f * rise;
            chest_x = -10.0f * rise;
            head_x  = 10.0f * rise + 6.0f * press;      /* down his nose */
            ua_lx = -96.0f * rise + 34.0f * press;
            ua_lz = 12.0f * rise;
            fa_lx = -8.0f * rise;
            ua_rx = -24.0f * rise;  ua_rz = -10.0f * rise;
            fa_rx = -44.0f * rise;
            wep_x = 46.0f * rise;                       /* the blade stands before him */
            cape_whip = 8.0f * rise;
            break;
        }
        case BOSS_POSE_BRACE: {        /* it folds in on itself and strains */
            float fold = smooth01(p / 0.6f), strain = p > 0.5f ? smooth01((p - 0.5f) / 0.5f) : 0.0f;
            shake   = 3.2f * strain;
            hip_y   = -0.30f * fold;
            hip_sy  = 1.0f - 0.10f * fold + 0.02f * sinf(time * 11.0f) * strain;
            hip_sx  = 1.0f + 0.10f * fold;
            spine_x = 26.0f * fold;
            chest_x = 28.0f * fold;
            head_x  = 14.0f * fold - 8.0f * strain;
            jaw_x   = 22.0f * strain;
            ua_rx = -52.0f * fold;  ua_ry = 34.0f * fold;  ua_rz = 26.0f * fold;
            ua_lx = -52.0f * fold;  ua_ly = -34.0f * fold; ua_lz = -26.0f * fold;
            fa_rx = -88.0f * fold;  fa_lx = -88.0f * fold;
            tl_x = tr_x = -34.0f * fold;  sl_x = sr_x = 50.0f * fold;
            cape_whip = 6.0f * fold;
            break;
        }
        }
        if (e->ai_state == AI_ACT && mv == TROLL_RAMPAGE) {      /* the clip runs, the rest goes head first */
            tl_x = tr_x = sl_x = sr_x = 0.0f;
            hip_y = -0.18f;  hip_z = 0.0f;
            spine_x = 34.0f; chest_x = 30.0f; chest_y = 0.0f; head_x = -30.0f; jaw_x = 40.0f;
            ua_rx = 34.0f; ua_lx = 34.0f; ua_rz = -34.0f; ua_lz = 34.0f; fa_rx = fa_lx = -30.0f;
            wep_x = 20.0f; shake = 3.0f; cape_whip = 60.0f;
        }

        if (shake > 0.0f) {
            float jitter = sinf(time * 73.0f) * cosf(time * 41.0f) * shake;
            chest_z += jitter;
            head_y  += jitter * 1.4f;
        }
        if (hips) {
            hips->translation.y += hip_y * env;
            hips->translation.z += hip_z * env;
            hips->scale.x *= Lerp(1.0f, hip_sx, env);
            hips->scale.z *= Lerp(1.0f, hip_sx, env);
            hips->scale.y *= Lerp(1.0f, hip_sy, env);
        }
        rot_b(m->pose, k, k->spine, 1, 0, 0, spine_x * env);
        rot_b(m->pose, k, k->spine, 0, 1, 0, spine_y * env);
        rot_b(m->pose, k, k->spine, 0, 0, 1, spine_z * env);
        rot_b(m->pose, k, k->chest, 1, 0, 0, chest_x * env);
        rot_b(m->pose, k, k->chest, 0, 1, 0, chest_y * env);
        rot_b(m->pose, k, k->chest, 0, 0, 1, chest_z * env);
        rot_b(m->pose, k, k->head,  1, 0, 0, head_x * env);
        rot_b(m->pose, k, k->head,  0, 1, 0, head_y * env);
        rot_b(m->pose, k, k->jaw,   1, 0, 0, jaw_x * env);
        rot_b(m->pose, k, k->upperarm_r, 1, 0, 0, ua_rx * env);
        rot_b(m->pose, k, k->upperarm_r, 0, 1, 0, ua_ry * env);
        rot_b(m->pose, k, k->upperarm_r, 0, 0, 1, ua_rz * env);
        rot_b(m->pose, k, k->forearm_r,  1, 0, 0, fa_rx * env);
        rot_b(m->pose, k, k->weapon,     1, 0, 0, wep_x * env);
        rot_b(m->pose, k, k->weapon,     0, 0, 1, wep_z * env);
        rot_b(m->pose, k, k->upperarm_l, 1, 0, 0, ua_lx * env);
        rot_b(m->pose, k, k->upperarm_l, 0, 1, 0, ua_ly * env);
        rot_b(m->pose, k, k->upperarm_l, 0, 0, 1, ua_lz * env);
        rot_b(m->pose, k, k->forearm_l,  1, 0, 0, fa_lx * env);
        rot_b(m->pose, k, k->thigh_l, 1, 0, 0, tl_x * env);
        rot_b(m->pose, k, k->thigh_r, 1, 0, 0, tr_x * env);
        rot_b(m->pose, k, k->shin_l,  1, 0, 0, sl_x * env);
        rot_b(m->pose, k, k->shin_r,  1, 0, 0, sr_x * env);
        cape_whip *= env;
    }

    /* Dynamic cape and loincloth physics reacting to phase wind, speed, and attacks. */
    float wind_speed = 3.2f + 2.0f * (float)phase;
    float base_billow = 10.0f * move_k + 8.0f * (float)phase + cape_whip;
    for (int i = 0; i < 3; ++i) {
        float w = (float)(i + 1) / 3.0f;
        float flutter = sinf(time * wind_speed - (float)i * 0.9f + (float)(e->id % 7u)) * (7.0f + 5.0f * (float)phase);
        float sway = cosf(time * (wind_speed * 0.6f) - (float)i * 0.7f) * (5.0f + 4.0f * (float)phase);
        rot_b(m->pose, k, k->cape[i], 1, 0, 0, base_billow * (0.45f + 0.35f * w) + flutter * w);
        rot_b(m->pose, k, k->cape[i], 0, 0, 1, sway * w);
    }
    for (int i = 0; i < 2; ++i) {
        float w = (float)(i + 1) / 2.0f;
        float flutter = sinf(time * (wind_speed * 1.1f) - (float)i * 0.8f) * (5.0f + 4.0f * (float)phase);
        rot_b(m->pose, k, k->loin[i], 1, 0, 0, (base_billow * 0.35f) * w + flutter * w);
    }
}

/* The Drowned Wyrm: the clips pose the neck, its path lays out the body and
 * the boss move bends the neck on top (snake_pose.c). */
static float wrap_pi(float a)
{
    while (a > PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}

#define SNAKE_LOOK_TURN    0.6f    /* rad/s: how fast the head comes round, unhurried */
#define SNAKE_LOOK_STRIKE  5.0f    /* rad/s: during a windup it aims true */
#define SNAKE_LOOK_MAX_LAG 1.2f    /* rad: the most the head trails the body */

static void pose_snake(MobRenderer *m, const MobModel *k, const Entity *e, Vector3 pos, float yaw,
                       float scale, float alpha, float time, float dt, float speed, bool dead)
{
    SnakeTrail *trail = &m->snake_trails[e->id % SNAKE_TRAILS];
    snake_trail_follow(trail, e->id, pos, yaw);
    u32 slot = e->id % SIM_MAX_ENTITIES;

    /* The head turns to its prey last, and grudgingly; the body has already
     * turned. A windup brings it round so the telegraph points true, and the
     * scream snaps it round at once. `yaw` is the body's heading on its wave;
     * the look follows the sim's heading, so the head holds its line while
     * the body swings beneath it. */
    float turn = m->snake_place.turn;
    yaw -= turn;
    bool phase_move = !dead && e->ai_state == AI_WINDUP && e->boss_move == BOSS_MOVE_PHASE;
    float lag = wrap_pi(m->snake_look[slot] - yaw);
    if (fabsf(lag) > SNAKE_LOOK_MAX_LAG * 1.5f) lag = 0.0f;   /* a fresh snake */
    float rate = e->ai_state == AI_WINDUP || e->ai_state == AI_ACT ? SNAKE_LOOK_STRIKE : SNAKE_LOOK_TURN;
    float step = rate * dt;
    lag = lag > 0.0f ? fmaxf(0.0f, lag - step) : fminf(0.0f, lag + step);
    lag = Clamp(lag, -SNAKE_LOOK_MAX_LAG, SNAKE_LOOK_MAX_LAG);

    /* hurt: remembered, so the reaction can come late (snake_pose.c) */
    if (e->hit_flash_ticks > m->snake_flash[slot]) m->snake_hit_at[slot] = time;
    if (dt > 0.0f) m->snake_flash[slot] = (u8)e->hit_flash_ticks;
    if (m->snake_hit_at[slot] > time) m->snake_hit_at[slot] = -100.0f;    /* a rewind or a new run */

    SnakeMotion mo = {
        .pos = pos, .yaw = yaw + turn, .scale = scale, .time = time + (float)(e->id % 13u), .speed = speed,
        .move = -1, .side = 1, .phase = e->boss_phase, .dead = dead,
        .hit_age = time - m->snake_hit_at[slot],
        .ground = m->ground,
    };
    if (!dead && e->ai_state == AI_WINDUP) {
        u32 total = sim_mob_windup_ticks(e);
        float done = (float)(total > e->timer_ticks ? total - e->timer_ticks : 0) + alpha;
        mo.progress = total > 0 ? Clamp(done / (float)total, 0.0f, 1.0f) : 1.0f;
        mo.weight = 1.0f;
        mo.move = e->boss_move;
        mo.side = (e->boss_combo & 1) ? -1 : 1;
        m->boss_last_move[slot] = e->boss_move;
        m->boss_last_combo[slot] = e->boss_combo;
        m->boss_recover_max[slot] = 0.0f;
    } else if (!dead && e->ai_state == AI_ACT) {
        mo.progress = mo.weight = 1.0f;
        mo.move = e->boss_move;
        m->boss_recover_max[slot] = 0.0f;
    } else if (!dead && e->ai_state == AI_RECOVER) {
        if (m->boss_recover_max[slot] < (float)e->timer_ticks)
            m->boss_recover_max[slot] = fmaxf((float)e->timer_ticks, 18.0f);
        mo.progress = 1.0f;
        mo.weight = smooth01(((float)e->timer_ticks - alpha) / fmaxf(m->boss_recover_max[slot], 1.0f));
        mo.move = m->boss_last_move[slot];
        mo.side = (m->boss_last_combo[slot] & 1) ? -1 : 1;
    }
    if (phase_move && e->boss_phase == 1 && mo.progress >= SNAKE_SCREAM_AT) {
        lag = 0.0f;
        if (m->snake_screamed[slot] != e->boss_phase) {
            m->snake_screamed[slot] = e->boss_phase;
            m->snake_scream_at[slot] = time;
        }
    }
    if (m->snake_scream_at[slot] > time) m->snake_scream_at[slot] = -100.0f;
    if (dt > 0.0f || dead) m->snake_look[slot] = wrap_pi(yaw + lag);
    mo.head_lag = (turn - lag) * RAD2DEG;
    snake_pose(&m->snake_rig, &k->model, trail, &mo, m->pose);
}

/* Builds the pose for a living creature from its sim state. */
static bool is_held(const Entity *e) { return e->mob_kind == MOB_STILLWALKER && e->boss_phase == STILLWALKER_HELD; }

/* A Stillwalker's eyes are nearly out while it is stared at, so that it passes
 * for a tree, and kindle in the last second before it walks all the same. */
static float still_eyes(const Entity *e, float time)
{
    if (!is_held(e)) return e->boss_phase == STILLWALKER_RESTLESS ? 2.0f : 1.4f;
    const float late = Clamp(((float)e->boss_cooldown - (float)(TUNE_STILLWALKER_PATIENCE - 75u)) / 75.0f, 0.0f, 1.0f);
    return 0.12f + 1.7f * late * late * (0.75f + 0.25f * sinf(time * 31.0f));
}

static void pose_mob(MobRenderer *m, const MobModel *k, const MobLook *look, const Entity *e,
                     Vector3 world_pos, float world_yaw, float alpha, float time)
{
    const MobDef *d = mob_def((MobKind)e->mob_kind);
    float speed = Vector2Length((Vector2){ fx_to_float(e->vel.x), fx_to_float(e->vel.z) }) * (float)SIM_TICK_RATE;
    if (look->scale > 0.0f) speed /= look->scale;   /* longer legs, slower stride */
    float idle_phase = (float)(e->id % 17u) / 17.0f;   /* packs do not breathe in lockstep */

    /* distance-based stride phase: advance by metres travelled this frame */
    u32 slot = e->id % SIM_MAX_ENTITIES;
    if (!m->step_init[slot] || time < m->last_time[slot] - 0.001f) {
        m->step_phase[slot] = idle_phase;
        m->last_time[slot] = time;
        m->step_init[slot] = true;
    }
    float dt = Clamp(time - m->last_time[slot], 0.0f, 0.1f);
    m->last_time[slot] = time;
    float cycle_dist = 1.0f;
    if (look->walk_speed > 0.0f && has_clip(k, CLIP_WALK) && speed < (look->walk_speed + look->move_speed) * 0.5f)
        cycle_dist = look->walk_speed * (float)last_frame(k, CLIP_WALK) / 60.0f;
    else if (look->charge_speed > 0.0f && has_clip(k, CLIP_CHARGE) && speed > (look->move_speed + look->charge_speed) * 0.5f)
        cycle_dist = look->charge_speed * (float)last_frame(k, CLIP_CHARGE) / 60.0f;
    else if (look->move_speed > 0.0f)
        cycle_dist = look->move_speed * (float)last_frame(k, CLIP_MOVE) / 60.0f;
    if (cycle_dist < 0.05f) cycle_dist = 0.05f;
    m->step_phase[slot] = fmodf(m->step_phase[slot] + speed * dt / cycle_dist, 1.0f);

    if (is_held(e)) {      /* caught in mid-stride: not a breath, not a flinch */
        sample(k, CLIP_MOVE, m->step_phase[slot] * (float)last_frame(k, CLIP_MOVE), true, m->pose);
        return;
    }
    locomotion(m, k, look, speed, time, m->step_phase[slot], idle_phase);

    if (e->mob_kind == MOB_WATER_SNAKE) {   /* no flinch: a hit is answered late (snake_pose.c) */
        pose_snake(m, k, e, world_pos, world_yaw, look->scale > 0.0f ? look->scale : 1.0f, alpha, time, dt, speed, false);
        return;
    }

    /* The windup is matched to the clip's run-up to its hit frame (mobs.c);
     * bosses use per-move windups scaled to their attack animation. */
    if (e->ai_state == AI_WINDUP) {
        u32 total = sim_mob_windup_ticks(e);
        float elapsed = (float)(total > e->timer_ticks ? total - e->timer_ticks : 0) + alpha;
        if (d->boss && total > 0 && d->windup_ticks > 0)
            elapsed = elapsed * (float)d->windup_ticks / (float)total;
        one_shot(m, k, CLIP_ATTACK, elapsed, 1.0f);
    } else if (e->ai_state == AI_RECOVER) {
        float frame = (float)d->windup_ticks + (float)(d->recover_ticks - e->timer_ticks) + alpha;
        float left = (float)last_frame(k, CLIP_ATTACK) - frame;
        one_shot(m, k, CLIP_ATTACK, frame, Clamp(left / 8.0f, 0.0f, 1.0f));  /* fade out at the end */
    } else if (e->hit_flash_ticks > 0) {
        float frame = ((float)(TUNE_HIT_FLASH_TICKS - e->hit_flash_ticks) + alpha) * 3.0f;
        one_shot(m, k, CLIP_HIT, frame, 0.8f);
    }

    /* procedural weight: windup crouch, hit flinch, stagger tilt, idle breath */
    if (k->hips >= 0 && k->hips < k->bone_count) {
        Transform *hips = &m->pose[k->hips];
        float sy = 1.0f, sxz = 1.0f, lean_deg = 0.0f, push = 0.0f;
        if (e->ai_state == AI_WINDUP && d->windup_ticks > 0) {
            u32 total = sim_mob_windup_ticks(e);
            float p = total > 0 ? Clamp(((float)(total > e->timer_ticks ? total - e->timer_ticks : 0) + alpha) / (float)total, 0.0f, 1.0f) : 0.0f;
            float crouch = sinf(p * PI * 0.5f);
            sy = 1.0f - 0.10f * crouch;
            sxz = 1.0f + 0.05f * crouch;
            lean_deg = 7.0f * crouch;
            push = 0.06f * crouch;
        }
        if (e->hit_flash_ticks > 0) {
            float p = Clamp((float)e->hit_flash_ticks / (float)TUNE_HIT_FLASH_TICKS, 0.0f, 1.0f);
            sy *= 1.0f - 0.08f * p;
            lean_deg -= 10.0f * p;
            push -= 0.14f * p;
        }
        if (e->stagger_ticks > 0) {
            float p = Clamp((float)e->stagger_ticks / 20.0f, 0.0f, 1.0f);
            sy *= 1.0f - 0.06f * p;
            lean_deg -= 12.0f * p;
            push -= 0.10f * p;
        }
        if (e->ai_state == AI_IDLE) {
            float br = sinf(time * 1.8f + idle_phase * 40.0f);
            sy *= 1.0f + 0.012f * br;
        }
        hips->scale.x *= sxz;
        hips->scale.z *= sxz;
        hips->scale.y *= sy;
        hips->translation.z += push;
        hips->rotation = QuaternionMultiply(
            QuaternionFromAxisAngle((Vector3){ 1, 0, 0 }, lean_deg * DEG2RAD), hips->rotation);
    }

    if (d->boss) apply_boss_procedural(m, k, e, slot, alpha, time, speed);

    /* a freshly raised skeleton assembles itself from the heap */
    if (e->team == TEAM_PLAYER && e->life_ticks > 0) {
        float elapsed = (float)(spell_def(SPELL_RAISE_SKELETON)->summon_life_ticks - e->life_ticks) + alpha;
        if (elapsed < (float)last_frame(k, CLIP_RISE)) {
            sample(k, CLIP_RISE, elapsed, false, m->pose);
        }
    }
}

/* ------------------------------------------------------------------- draw */

static Vector3 to_v3(Vec3fx p) { return (Vector3){ fx_to_float(p.x), fx_to_float(p.y), fx_to_float(p.z) }; }

static float lerp_yaw(Angle a, Angle b, float t)
{
    i16 diff = (i16)(u16)(b - a);
    return angle_to_radians(a) + angle_to_radians(1) * (float)diff * t;
}

static Vector3 bone_world(const MobModel *k, int bone, Vector3 pos, float yaw, float scale)
{
    Vector3 local = Vector3Scale(k->model.currentPose[bone].translation, scale);
    return Vector3Add(pos, Vector3RotateByAxisAngle(local, (Vector3){ 0, 1, 0 }, yaw));
}

/* The far end of a limb as it is posed now. */
static Vector3 end_world(const MobModel *k, int bone, Vector3 end, Vector3 pos, float yaw, float scale)
{
    const Vector3 off = Vector3Scale(Vector3RotateByQuaternion(end, k->model.currentPose[bone].rotation), scale);
    return Vector3Add(bone_world(k, bone, pos, yaw, scale), Vector3RotateByAxisAngle(off, (Vector3){ 0, 1, 0 }, yaw));
}

/* Where an attack can leave from. Without a pose (out of the picture, no
 * model) it is guessed from the size. */
static BossBody boss_body(const MobModel *k, const Entity *e, Vector3 pos, float yaw, float scale, float time, bool posed)
{
    const float tall = fx_to_float(e->height), wide = fx_to_float(e->radius);
    const Vector3 ahead = { sinf(yaw), 0.0f, cosf(yaw) }, side = { ahead.z, 0.0f, -ahead.x };
    const Vector3 front = Vector3Add(pos, Vector3Add(Vector3Scale(ahead, wide), (Vector3){ 0, 0.75f * tall, 0 }));
    BossBody b = {
        .id = e->id, .kind = (MobKind)e->mob_kind, .seen = time, .scale = tall / 1.8f, .foot = pos, .mouth = front, .gaze = ahead,
        .chest = Vector3Add(pos, (Vector3){ 0, 0.62f * tall, 0 }),
        .hand = { Vector3Subtract(front, Vector3Scale(side, wide)), Vector3Add(front, Vector3Scale(side, wide)) }, .grip = front, .tip = front,
    };
    if (!posed) return b;
    if (k->mouth_bone >= 0) {
        b.mouth = end_world(k, k->mouth_bone, k->mouth, pos, yaw, scale);
        b.gaze  = Vector3Normalize(Vector3Subtract(end_world(k, k->mouth_bone, k->gaze, pos, yaw, scale), bone_world(k, k->mouth_bone, pos, yaw, scale)));
    }
    if (e->mob_kind == MOB_WATER_SNAKE) b.chest = b.hand[0] = b.hand[1] = b.mouth;      /* all it has */
    if (k->core >= 0)  b.chest = bone_world(k, k->core, pos, yaw, scale);
    if (k->chest >= 0) b.chest = bone_world(k, k->chest, pos, yaw, scale);
    if (k->hand_r >= 0) b.hand[0] = end_world(k, k->hand_r, k->hand_tip[0], pos, yaw, scale);
    if (k->hand_l >= 0) b.hand[1] = end_world(k, k->hand_l, k->hand_tip[1], pos, yaw, scale);
    if (k->weapon >= 0 && Vector3LengthSqr(k->weapon_tip) > 0.0f) {
        b.armed = true;
        b.grip = bone_world(k, k->weapon, pos, yaw, scale);
        b.tip  = end_world(k, k->weapon, k->weapon_tip, pos, yaw, scale);
    }
    return b;
}

static float windup_progress(const Entity *e, float alpha)
{
    const u32 total = sim_mob_windup_ticks(e);
    return total > 0 ? Clamp(((float)(total > e->timer_ticks ? total - e->timer_ticks : 0) + alpha) / (float)total, 0.0f, 1.0f) : 1.0f;
}

/* The light and the warnings of what a boss is doing, once it is known where
 * its mouth and hands are. Seen or not: a warning on the ground reaches further
 * than the body. */
static void boss_show(MobRenderer *m, const MobModel *k, Vfx *vfx, const Entity *e, Vector3 pos, float yaw, float scale, float alpha, float time, bool posed)
{
    const u32 slot = e->id % SIM_MAX_ENTITIES;
    const BossBody body = boss_body(k, e, pos, yaw, scale, time, posed);
    vfx_keep_body(vfx, &body);
    if (e->ai_state == AI_WINDUP) boss_fx_windup(vfx, e, &body, windup_progress(e, alpha), time);
    else if (e->ai_state == AI_ACT) boss_fx_act(vfx, e, &body, alpha, time);
    else if (e->ai_state == AI_RECOVER)
        boss_fx_after(vfx, e, (BossMove)m->boss_last_move[slot], &body, Clamp(((float)e->timer_ticks - alpha) / fmaxf(m->boss_recover_max[slot], 1.0f), 0.0f, 1.0f), time);
}

static void draw_eyes(Vector3 at, Color c, float strength)
{
    BeginBlendMode(BLEND_ADDITIVE);
    DrawSphereEx(at, 0.05f, 4, 6, ColorAlpha(c, 0.9f * strength));
    DrawSphereEx(at, 0.13f, 4, 6, ColorAlpha(c, 0.25f * strength));
    EndBlendMode();
}

static void draw_stand_in(const Entity *e, const MobLook *look, Vector3 p, float yaw, Color tint, bool lying)
{
    float h = fx_to_float(e->height > 0 ? e->height : FX_ONE), r = fx_to_float(e->radius);
    Color c = ColorTint(look->stand_in, tint);
    if (lying) {
        Vector3 fwd = { sinf(yaw), 0, cosf(yaw) };
        DrawCylinderEx(p, Vector3Add(p, Vector3Scale(fwd, h * 0.8f)), r * 0.7f, r * 0.5f, 6, c);
        return;
    }
    DrawCylinder(p, r * 0.6f, r, h * 0.75f, 6, c);
    DrawSphereEx((Vector3){ p.x + sinf(yaw) * r * 0.4f, p.y + h * 0.85f, p.z + cosf(yaw) * r * 0.4f }, r * 0.45f, 4, 6, c);
}

void mob_render_draw(MobRenderer *m, Vfx *vfx, const Entity *prev, const Entity *e, float alpha,
                     Color tint, float time)
{
    MobKind kind = (MobKind)e->mob_kind;
    if ((u32)kind >= MOB_KIND_COUNT || kind == MOB_NONE) return;
    const MobLook *look = &LOOKS[kind];
    const MobModel *k = &m->kinds[kind];
    bool corpse = e->kind == ENTITY_CORPSE;
    float scale = look->scale > 0.0f ? look->scale : 1.0f;
    if (look->body.a) tint = ColorTint(tint, look->body);

    Vector3 pos = Vector3Lerp(to_v3(prev ? prev->pos : e->pos), to_v3(e->pos), alpha);
    float yaw = lerp_yaw(prev ? prev->yaw : e->yaw, e->yaw, alpha);
    /* the Wyrm lays its body on the land itself, a wisp touches nothing */
    if (kind != MOB_WATER_SNAKE && kind != MOB_WISP) pos.y += settle(m, e, pos, scale, time);

    /* The hit lands: the body is knocked back a hand's width and eases
     * home, squashes and springs, shivers while the world holds, and flares
     * white, then in the colour of what struck it. All render-side. */
    FeelHit hit = { 0 };
    bool struck = !corpse && vfx && m->feel && feel_hit_for(m->feel, e->id, &hit);
    float squash_y = 1.0f, squash_xz = 1.0f;
    Vector4 glare = { 0 };
    if (struck) {
        const MobDef *hd = mob_def(kind);
        float heft = hd->boss ? 0.3f : (scale > 1.2f ? 0.6f : 1.0f);   /* big things barely budge */
        float out = hit.age < 0.03f ? hit.age / 0.03f : expf(-(hit.age - 0.03f) * 8.0f);
        pos = Vector3Add(pos, Vector3Scale(hit.dir, (0.08f + 0.20f * hit.power) * heft * out));
        if (hit.frozen) {
            float j = sinf(time * 95.0f) * 0.045f * fminf(hit.power, 1.3f) * heft;
            pos.x += -hit.dir.z * j;
            pos.z += hit.dir.x * j;
        }
        float sq = expf(-hit.age * 13.0f) * cosf(hit.age * 34.0f) * 0.17f * fminf(hit.power, 1.3f);
        squash_y = 1.0f - sq;
        squash_xz = 1.0f + sq * 0.55f;
        float white = hit.crit ? 0.11f : 0.06f, tail = hit.crit ? 0.22f : 0.15f;
        if (hit.age < tail) {
            float fade = hit.age < white ? 1.0f : 1.0f - (hit.age - white) / (tail - white);
            Color c = hit.age < white ? WHITE : ColorLerp(WHITE, hit.color, 0.75f);
            float strength = (hit.age < white ? 0.85f : 0.55f) * fade;
            glare = (Vector4){ c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, strength };
        }
    }

    /* The Drowned Wyrm lies on the ground as drawn and slithers: its body is
     * drawn swung aside from the sim position by the wave (snake_pose.h). */
    if (kind == MOB_WATER_SNAKE) {
        float speed = corpse ? 0.0f : Vector2Length((Vector2){ fx_to_float(e->vel.x), fx_to_float(e->vel.z) }) * (float)SIM_TICK_RATE;
        m->snake_place = snake_slither(&m->snake_trails[e->id % SNAKE_TRAILS], e->id, pos, yaw, speed, scale, m->ground);
        pos = m->snake_place.pos;
        yaw = m->snake_place.yaw;
    }

    if (corpse && e->timer_ticks < 60) pos.y -= (1.0f - (float)e->timer_ticks / 60.0f) * 0.8f;  /* sinks away */
    if (!corpse && e->hit_flash_ticks > 0)
        tint = ColorTint(tint, ColorLerp(WHITE, (Color){ 255, 150, 140, 255 }, (float)e->hit_flash_ticks / TUNE_HIT_FLASH_TICKS));
    if (!corpse && e->team == TEAM_PLAYER) tint = ColorTint(tint, (Color){ 215, 255, 220, 255 });  /* bound by grave-light */

    /* born in corrupted land: the flesh takes the colour of the rot, the
     * eyes burn with it, and a haze rises off the body */
    Corruption land = (Corruption)e->corruption;
    Color eyes = look->eyes;
    if (land != CORRUPTION_NONE) {
        tint = ColorTint(tint, ColorLerp(WHITE, corruption_color(land, true), 0.45f));
        eyes = corruption_color(land, true);
        if (!corpse && vfx) vfx_corrupt_aura(vfx, pos, fx_to_float(e->height), land);
    }
    if (e->elite) {
        eyes = elite_rank_color((EliteRank)e->elite);
        tint = ColorTint(tint, ColorLerp(WHITE, eyes, 0.22f));
        if (!corpse) elite_render_aura(vfx, e, pos, time);
    }

    /* spell rune conditions: ice locks the body, frost pales it */
    if (!corpse) {
        if (e->freeze_ticks > 0)     tint = ColorTint(tint, (Color){ 170, 220, 255, 255 });
        else if (e->chill_ticks > 0) tint = ColorTint(tint, (Color){ 200, 230, 255, 255 });
        if (vfx) vfx_conditions(vfx, pos, fx_to_float(e->height), e);
    }

    /* the telegraph a player learns to read: claws on the ground, boss arcs,
     * shockwaves and lunge lanes, or a wisp's light swelling */
    const MobDef *d = mob_def(kind);
    if (!corpse && d->boss && e->boss_phase > 0) {
        bool king = kind == MOB_HOLLOW_KING;
        Color phase_tint = (king && e->boss_phase >= 2) ? (Color){ 255, 130, 80, 255 }
                         : king ? (Color){ 255, 200, 120, 255 }
                         : kind == MOB_ROT_MOTHER  ? (Color){ 170, 255, 90, 255 }
                         : kind == MOB_STORM_CRONE ? (Color){ 150, 200, 255, 255 }
                         : kind == MOB_ELDER_TROLL ? (Color){ 255, 140, 70, 255 }
                                : (Color){ 210, 130, 255, 255 };
        tint = ColorTint(tint, ColorLerp(WHITE, phase_tint, e->boss_phase >= 2 ? 0.6f : 0.35f));
        eyes = phase_tint;
        if (vfx) vfx_boss_aura(vfx, pos, fx_to_float(e->height), e->boss_phase, king && e->boss_phase >= 2 ? eyes : boss_colors(kind).light);
    }
    if (vfx && !corpse && !d->boss && e->ai_state == AI_WINDUP && e->team == TEAM_MONSTER) {
        if (d->keep_distance > 0) vfx_wisp_glow(vfx, (Vector3){ pos.x, pos.y + 1.2f, pos.z });
        else vfx_windup(vfx, pos, yaw, fx_to_float(d->attack_range + e->radius) + 0.6f, windup_progress(e, alpha));
    }

    const bool shows = vfx && !corpse && d->boss;
    if (!k->loaded) {
        if (shows) boss_show(m, k, vfx, e, pos, yaw, scale, alpha, time, false);
        draw_stand_in(e, look, pos, yaw, tint, corpse);
        return;
    }

    if (corpse) {
        float frame = (float)(TUNE_CORPSE_LIFETIME_TICKS - e->timer_ticks) + alpha;
        sample(k, CLIP_DEATH, frame, false, m->pose);
        if (kind == MOB_WATER_SNAKE) pose_snake(m, k, e, pos, yaw, scale, alpha, time, 0.0f, 0.0f, true);
    } else {
        pose_mob(m, k, look, e, pos, yaw, alpha, time);
    }

    /* Out of the picture: its state above has moved on, but bending the body
     * is the dear part. The Wyrm is too long for a sphere, a wisp's light
     * reaches back into the picture. */
    float tall = fx_to_float(e->height);
    if (kind != MOB_WATER_SNAKE && kind != MOB_WISP && !view_has_sphere((Vector3){ pos.x, pos.y + 0.5f * tall, pos.z }, 2.0f + 2.5f * tall)) {
        mob_veil(m, e, pos, m->eye, time, corpse);
        if (shows) boss_show(m, k, vfx, e, pos, yaw, scale, alpha, time, false);
        return;
    }

    ModelAnimation out = k->anims[k->clip[CLIP_IDLE]];  /* borrow its skeleton */
    m->out_frames[0] = m->pose;
    out.keyframeCount = 1;
    out.keyframePoses = m->out_frames;
    const float away = Vector3Distance(pos, m->eye);
    VoxelSkin *blocks = !voxel_look() ? NULL : away < NEAR_UNTIL * scale && k->near_blocks ? k->near_blocks : away < BLOCKS_UNTIL * scale ? k->blocks : k->far_blocks;
    Model bones = k->model;
    if (blocks) bones.meshCount = 0;   /* only the bones: the facets are not drawn */
    UpdateModelAnimation(bones, out, 0.0f);
    if (shows) boss_show(m, k, vfx, e, pos, yaw, scale, alpha, time, true);
    float veil = mob_veil(m, e, pos, m->eye, time, corpse);
    if (!corpse && e->ai_state == AI_WINDUP && e->boss_move == KING_UNSEEN_STEP) veil = fmaxf(veil, step_veil(e, alpha));
    if (veil >= 0.999f) return;
    if (glare.w <= 0.0f && veil > 0.0f)
        glare = (Vector4){ m->veil.r / 255.0f, m->veil.g / 255.0f, m->veil.b / 255.0f, veil };
    bool flaring = glare.w > 0.0f && m->flash_loc >= 0;
    if (flaring) SetShaderValue(m->shader, m->flash_loc, &glare, SHADER_UNIFORM_VEC4);
    Vector3 grown = { scale * squash_xz, scale * squash_y, scale * squash_xz };
    if (blocks) {
        voxel_skin_pose(blocks, &k->model);
        voxel_skin_draw(blocks, &k->model, pos, yaw, grown, tint);
    } else DrawModelEx(k->model, pos, (Vector3){ 0, 1, 0 }, yaw * RAD2DEG, grown, tint);
    if (flaring) { Vector4 none = { 0 }; SetShaderValue(m->shader, m->flash_loc, &none, SHADER_UNIFORM_VEC4); }

    if (corpse) return;
    if (k->eyes >= 0 && kind == MOB_STILLWALKER && vfx) {      /* embers deep in the wood, soft from close by too */
        const Vector3 mid = bone_world(k, k->eyes, pos, yaw, scale);
        const float lit = (1.0f - veil) * still_eyes(e, time);
        for (int side = -1; side <= 1; side += 2) {
            const Vector3 at = { mid.x + cosf(yaw) * 0.08f * (float)side, mid.y, mid.z - sinf(yaw) * 0.08f * (float)side };
            vfx_spot(vfx, at, 0.11f, ColorAlpha(ColorLerp(eyes, WHITE, 0.3f), fminf(0.75f * lit, 1.0f)));
            vfx_spot(vfx, at, 0.45f, ColorAlpha(eyes, fminf(0.22f * lit, 1.0f)));
        }
    } else if (k->eyes >= 0) draw_eyes(bone_world(k, k->eyes, pos, yaw, scale), eyes,
                                (1.0f - veil) * (d->boss ? (1.4f + 0.6f * (float)e->boss_phase)
                                          : (e->elite ? 1.8f : land != CORRUPTION_NONE ? 1.4f : 1.0f)));
    if (kind == MOB_WATER_SNAKE) {
        /* a cluster of six eyes in each socket: one wide, cold burn over all of
         * them, that flares white-hot when it screams */
        u32 slot = e->id % SIM_MAX_ENTITIES;
        float since = time - m->snake_scream_at[slot];
        float flare = since >= 0.0f && since < 3.0f ? expf(-since * 1.4f) : 0.0f;
        float glow = 0.55f + 0.2f * (float)e->boss_phase + 0.1f * sinf(time * 3.1f) + 1.2f * flare;
        Color burn = ColorLerp(eyes, WHITE, 0.6f * flare);
        float size = scale / 1.5f * (1.0f + 1.5f * flare);
        BeginBlendMode(BLEND_ADDITIVE);
        for (int s = 0; s < 2; ++s) {
            Vector3 at = bone_world(k, s ? m->snake_rig.eye_r : m->snake_rig.eye_l, pos, yaw, scale);
            DrawSphereEx(at, 0.06f * size, 4, 6, ColorAlpha(burn, fminf(glow, 1.0f)));
            DrawSphereEx(at, 0.18f * size, 4, 6, ColorAlpha(burn, fminf(glow * 0.25f, 1.0f)));
        }
        /* the lure dangling before its jaws (gen_water_snake.py LURE: 2.9 x the eyes'
         * midpoint in head space): a cold, slow pulse that keeps drawing you in */
        Vector3 head = bone_world(k, m->snake_rig.head, pos, yaw, scale);
        Vector3 eyes_mid = Vector3Scale(Vector3Add(bone_world(k, m->snake_rig.eye_l, pos, yaw, scale),
                                                   bone_world(k, m->snake_rig.eye_r, pos, yaw, scale)), 0.5f);
        Vector3 lure = Vector3Add(head, Vector3Scale(Vector3Subtract(eyes_mid, head), 2.9f));
        float pulse = 0.45f + 0.35f * (0.5f + 0.5f * sinf(time * 1.3f)) + flare;
        Color cold = { 190, 255, 225, 255 };
        DrawSphereEx(lure, 0.09f * scale / 1.5f, 5, 7, ColorAlpha(cold, fminf(pulse, 1.0f)));
        DrawSphereEx(lure, 0.30f * scale / 1.5f, 5, 7, ColorAlpha(cold, fminf(pulse * 0.18f, 1.0f)));
        EndBlendMode();
        if (vfx) vfx_boss_aura(vfx, pos, fx_to_float(e->height) * 1.4f, (u8)(e->boss_phase + 1u), boss_colors(kind).light);
    }
    if (kind == MOB_WISP && k->core >= 0) {
        Vector3 core = bone_world(k, k->core, pos, yaw, scale);
        if (vfx) vfx_wisp_glow(vfx, core);
        draw_eyes(core, eyes, 0.8f);
    }
}

float mob_render_scare(const MobRenderer *m, float time)
{
    float best = 0.0f;
    for (u32 i = 0; i < SIM_MAX_ENTITIES; ++i) {
        float since = time - m->snake_scream_at[i];
        if (since >= 0.0f && since < 2.5f) best = fmaxf(best, expf(-since * 2.2f));
    }
    return best;
}
