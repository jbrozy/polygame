#include "snake_pose.h"
#include "../sim/sim.h"   /* BossMove */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raymath.h>

#define TRAIL_STEP 0.25f
#define MAX_BEND   (58.0f * DEG2RAD)   /* between neighbouring tail bones */

/* The slither, in model metres (times the render scale in the world): at
 * full speed one wave every 5 m, swinging 0.55 m to either side. That keeps
 * the bend between bones well inside MAX_BEND. */
#define WAVE_LENGTH    5.0f
#define WAVE_AMP       0.55f
#define WAVE_FULL      3.0f    /* m/s: from here on the full width */
#define WAVE_SETTLE    4.0f    /* m travelled to change width by 63 % */
#define WAVE_HEADING   0.6f    /* share of the wave's turn the body's base takes */
#define BANK_SHARE     0.8f    /* how far a bone rolls to lie flat on a side slope */

/* ------------------------------------------------------------------ rig */

static int find(const Model *m, const char *name)
{
    for (int i = 0; i < (int)m->skeleton.boneCount; ++i)
        if (strcmp(m->skeleton.bones[i].name, name) == 0) return i;
    return -1;
}

bool snake_rig_init(SnakeRig *rig, const Model *model)
{
    memset(rig, 0, sizeof *rig);
    int n = (int)model->skeleton.boneCount;
    if (n <= 0 || n > SNAKE_MAX_BONES) return false;
    rig->bone_count = n;

    bool placed[SNAKE_MAX_BONES] = { 0 };
    for (int count = 0; count < n;) {
        int before = count;
        for (int i = 0; i < n; ++i) {
            int p = model->skeleton.bones[i].parent;
            if (!placed[i] && (p < 0 || placed[p])) { placed[i] = true; rig->order[count++] = i; }
        }
        if (count == before) return false;   /* a cycle: not a skeleton */
    }

    rig->base = find(model, "base");
    rig->head = find(model, "head");
    rig->jaw_l = find(model, "jaw_l");
    rig->jaw_r = find(model, "jaw_r");
    rig->hood_l = find(model, "hood_l");
    rig->hood_r = find(model, "hood_r");
    rig->eye_l = find(model, "eye_l");
    rig->eye_r = find(model, "eye_r");
    bool ok = rig->base >= 0 && rig->head >= 0 && rig->jaw_l >= 0 && rig->jaw_r >= 0
           && rig->hood_l >= 0 && rig->hood_r >= 0 && rig->eye_l >= 0 && rig->eye_r >= 0;
    char name[16];
    for (int i = 0; i < SNAKE_NECK_BONES; ++i) {
        snprintf(name, sizeof name, "neck_%d", i);
        rig->neck[i] = find(model, name);
        ok = ok && rig->neck[i] >= 0;
    }
    for (int i = 0; i < SNAKE_TAIL_BONES; ++i) {
        snprintf(name, sizeof name, "tail_%02d", i);
        rig->tail[i] = find(model, name);
        ok = ok && rig->tail[i] >= 0;
    }
    if (!ok) return false;

    const Transform *bind = model->skeleton.bindPose;
    for (int i = 0; i + 1 < SNAKE_TAIL_BONES; ++i)
        rig->tail_len[i] = Vector3Distance(bind[rig->tail[i]].translation, bind[rig->tail[i + 1]].translation);
    rig->tail_len[SNAKE_TAIL_BONES - 1] = rig->tail_len[SNAKE_TAIL_BONES - 2];
    rig->ok = true;
    return true;
}

/* ---------------------------------------------------------------- trail */

static float dist_xz(Vector3 a, Vector3 b)
{
    float dx = a.x - b.x, dz = a.z - b.z;
    return sqrtf(dx * dx + dz * dz);
}

void snake_trail_follow(SnakeTrail *t, unsigned id, Vector3 pos, float yaw)
{
    if (t->id == id && dist_xz(pos, t->pt[t->newest]) < 8.0f) {
        if (dist_xz(pos, t->pt[t->newest]) >= TRAIL_STEP) {
            t->newest = (t->newest + 1) % SNAKE_TRAIL_POINTS;
            t->pt[t->newest] = pos;
        }
        return;
    }
    /* new snake (or it jumped): lay the body out behind it in a lazy S */
    Vector3 back = { -sinf(yaw), 0.0f, -cosf(yaw) };
    Vector3 right = { -back.z, 0.0f, back.x };
    t->id = id;
    t->newest = SNAKE_TRAIL_POINTS - 1;
    for (int i = 0; i < SNAKE_TRAIL_POINTS; ++i) {
        float d = (float)i * TRAIL_STEP;
        float side = sinf(d * 0.55f) * 0.9f * fminf(d / 3.0f, 1.0f);
        t->pt[SNAKE_TRAIL_POINTS - 1 - i] = Vector3Add(pos, Vector3Add(Vector3Scale(back, d), Vector3Scale(right, side)));
    }
}

SnakePlace snake_slither(SnakeTrail *t, unsigned id, Vector3 pos, float yaw, float speed,
                         float scale, Ground ground)
{
    Vector2 at = { pos.x, pos.z };
    float moved = Vector2Distance(at, t->last);
    if (t->id != id || moved > 8.0f) {   /* a new snake, or it jumped: start straight */
        t->travelled = 0.0f;
        t->amp = 0.0f;
        moved = 0.0f;
    }
    t->last = at;
    t->travelled += moved;

    float wave_len = WAVE_LENGTH * scale;
    float want = WAVE_AMP * scale * Clamp(speed / WAVE_FULL, 0.0f, 1.0f);
    t->amp += (want - t->amp) * (1.0f - expf(-moved / WAVE_SETTLE));

    float k = 2.0f * PI / wave_len;
    float phase = fmodf(t->travelled, wave_len) * k;
    float side = t->amp * sinf(phase);
    float turn = atanf(t->amp * k * cosf(phase)) * WAVE_HEADING;   /* the slope of the curve */

    SnakePlace p;
    p.pos = (Vector3){ pos.x + cosf(yaw) * side, pos.y, pos.z - sinf(yaw) * side };
    p.pos.y = ground_height(ground, p.pos.x, pos.y, p.pos.z, NULL);
    p.yaw = yaw + turn;
    p.turn = turn;
    return p;
}

/* The point `dist` metres back along the path, starting at `from`. */
static Vector3 trail_at(const SnakeTrail *t, Vector3 from, float dist)
{
    float walked = 0.0f;
    Vector3 prev = from, before = from;
    int idx = t->newest;
    for (int step = 0; step < SNAKE_TRAIL_POINTS; ++step) {
        Vector3 p = t->pt[idx];
        float d = dist_xz(prev, p);
        if (d > 1e-4f) {
            if (walked + d >= dist) return Vector3Lerp(prev, p, (dist - walked) / d);
            walked += d;
            before = prev;
            prev = p;
        }
        idx = (idx + SNAKE_TRAIL_POINTS - 1) % SNAKE_TRAIL_POINTS;
    }
    /* ran out of path: carry on straight */
    Vector3 dir = Vector3Subtract(prev, before);
    dir.y = 0.0f;
    if (Vector3Length(dir) < 1e-4f) return prev;
    return Vector3Add(prev, Vector3Scale(Vector3Normalize(dir), dist - walked));
}

/* ---------------------------------------------------------------- moves */

/* Degrees and metres added on top of the clip. */
typedef struct NeckDelta {
    float pitch[SNAKE_NECK_BONES], yaw[SNAKE_NECK_BONES];
    float head_pitch, head_yaw, head_roll;
    float jaw_open, jaw_spread, hood;
    float lift, push;   /* the base, metres up and forward */
} NeckDelta;

static float smooth01(float t)
{
    t = Clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static float ease_in(float t, float p)  { return powf(Clamp(t, 0.0f, 1.0f), p); }
static float ease_out(float t, float p) { return 1.0f - powf(1.0f - Clamp(t, 0.0f, 1.0f), p); }

static void set4(float *dst, float a, float b, float c, float d, float k)
{
    dst[0] += a * k; dst[1] += b * k; dst[2] += c * k; dst[3] += d * k;
}

/* It has nowhere to be. A slow, heavy sway, the head hanging a little low
 * and drifting off to look at nothing in particular, the hood folded, and
 * now and then a long, wide yawn. Nothing about it is watching you. */
static void living(NeckDelta *n, const SnakeMotion *mo)
{
    float t = mo->time;
    float calm = mo->move >= 0 ? 1.0f - mo->weight : 1.0f;    /* a move takes over */
    float sway = mo->move == BOSS_MOVE_PHASE ? 1.0f - 0.9f * mo->weight : 1.0f;   /* before the scream: stillness */
    for (int i = 0; i < SNAKE_NECK_BONES; ++i) n->yaw[i] += sinf(t * 0.45f - (float)i * 0.55f) * 5.0f * sway;
    n->pitch[1] += sinf(t * 0.31f) * 2.5f * sway;
    float gaze = sinf(t * 0.13f + 1.1f) * 0.7f + sinf(t * 0.29f) * 0.3f;
    n->head_yaw += gaze * 18.0f * calm;
    n->head_roll += sinf(t * 0.21f) * 6.0f * calm;
    n->pitch[0] += 4.0f * calm;
    n->head_pitch += 7.0f * calm;
    n->hood += -0.35f + 0.08f * sinf(t * 0.5f) + 0.15f * (float)mo->phase;

    float c = fmodf(t + 7.0f, 19.0f);
    float yawn = c < 3.4f ? sinf(c / 3.4f * PI) : 0.0f;
    yawn *= yawn * calm * Clamp(1.0f - mo->speed * 0.4f, 0.0f, 1.0f);   /* not on the move */
    n->jaw_open += 58.0f * yawn;
    n->jaw_spread += 20.0f * yawn;
    n->head_pitch -= 16.0f * yawn;
    n->pitch[2] -= 6.0f * yawn;

    /* Every so often, while it is still bored, it studies you: the head comes
     * round, tilts like a dog's at an odd little noise, and drifts off again. */
    float c2 = fmodf(t + 3.0f, 11.0f);
    float study = c2 < 4.5f ? sinf(c2 / 4.5f * PI) : 0.0f;
    study = smooth01(study) * calm * (mo->phase == 0 ? 1.0f : 0.0f);
    n->head_roll += 26.0f * study;
    n->head_pitch += 8.0f * study;
    n->head_yaw -= gaze * 18.0f * study;

    /* The head lags the body: it turns to you last, and grudgingly. */
    static const float SHARE[SNAKE_NECK_BONES] = { 0.10f, 0.15f, 0.2f, 0.2f };
    float lag = mo->head_lag * (1.0f - 0.8f * study);
    for (int i = 0; i < SNAKE_NECK_BONES; ++i) n->yaw[i] += lag * SHARE[i];
    n->head_yaw += lag * 0.35f;

    /* Hurt, it does nothing at first. Half a second later the head draws
     * back and tilts, the hood half opens, as if it had only just noticed. */
    float h = mo->hit_age;
    float r = smooth01((h - 0.45f) / 0.7f) * (1.0f - smooth01((h - 1.6f) / 1.2f));
    n->pitch[1] -= 6.0f * r;
    n->pitch[2] -= 4.0f * r;
    n->head_pitch -= 8.0f * r;
    n->head_roll += 12.0f * r * sinf(h * 1.7f);
    n->hood += 0.5f * r;
    n->jaw_open += 10.0f * r;
}

/* The moves are telegraphed by a slow, unbothered draw-back, then executed
 * quickly and without fuss: no display, no warning cry. */
static void boss_move(NeckDelta *n, const SnakeMotion *mo)
{
    float p = mo->progress, w = mo->weight, t = mo->time;
    switch (boss_move_def((BossMove)mo->move)->pose) {
    case BOSS_POSE_SWEEP:
    case BOSS_POSE_CHAIN: {          /* leans to one side, then swings the head across */
        float coil = smooth01(p / 0.62f);
        float snap = p > 0.74f ? ease_out((p - 0.74f) / 0.26f, 2.3f) : 0.0f;
        float arc = (-0.75f * coil * (1.0f - snap) + snap * 1.25f) * (float)mo->side;
        set4(n->yaw, 14.0f, 18.0f, 14.0f, 8.0f, arc * w);
        set4(n->pitch, -6.0f, -9.0f, -4.0f, 0.0f, coil * (1.0f - snap) * w);
        set4(n->pitch, 18.0f, 16.0f, 8.0f, -6.0f, snap * w);
        n->head_pitch -= 10.0f * snap * w;
        n->jaw_open += (8.0f * coil + 40.0f * snap) * w;
        n->jaw_spread += 14.0f * snap * w;
        n->hood += 0.25f * coil * w;
        break;
    }
    case BOSS_POSE_THRUST: {          /* draws back, lazily, then strikes */
        float back = smooth01(p / 0.60f);
        float dart = p > 0.68f ? ease_in((p - 0.68f) / 0.32f, 1.5f) : 0.0f;
        set4(n->pitch, -9.0f, -16.0f, -10.0f, 6.0f, back * (1.0f - dart) * w);
        set4(n->pitch, 26.0f, 20.0f, 10.0f, -8.0f, dart * w);
        n->head_pitch += (12.0f * back * (1.0f - dart) - 30.0f * dart) * w;
        n->push += (-0.2f * back + 0.9f * dart) * w;
        n->jaw_open += (12.0f * back + 55.0f * dart) * w;
        n->jaw_spread += 18.0f * dart * w;
        n->hood += 0.35f * back * w;
        break;
    }
    case BOSS_POSE_OVERHEAD: {           /* rises, then lets the whole neck fall */
        float rise = smooth01(p / 0.68f);
        float slam = p > 0.76f ? ease_in((p - 0.76f) / 0.24f, 2.2f) : 0.0f;
        set4(n->pitch, -18.0f, -16.0f, -8.0f, 4.0f, rise * (1.0f - slam) * w);
        set4(n->pitch, 40.0f, 34.0f, 22.0f, -8.0f, slam * w);
        n->lift += 0.5f * rise * (1.0f - slam) * w;
        n->head_pitch += (-14.0f * rise * (1.0f - slam) + 10.0f * slam) * w;
        n->jaw_open += 20.0f * rise * w;
        n->hood += 0.5f * rise * w;
        break;
    }
    case BOSS_POSE_SPREAD: {         /* sinks its neck to the ground and draws a slow, wide circle: the coil answers */
        float low = smooth01(p / 0.5f), a = p * 2.0f * PI;
        set4(n->pitch, 16.0f, 14.0f, 6.0f, -10.0f, low * w);
        set4(n->yaw, 16.0f, 18.0f, 14.0f, 8.0f, sinf(a) * low * w);
        n->head_pitch -= 12.0f * low * w;
        n->head_roll += 20.0f * sinf(a) * low * w;
        n->hood += 0.3f * low * w;
        break;
    }
    case BOSS_POSE_RETCH: {          /* the throat fills, then the jaws unhinge and stay open while it pours */
        float fill = smooth01(p / 0.72f);
        float pour = p > 0.76f ? ease_out((p - 0.76f) / 0.24f, 2.0f) : 0.0f;
        set4(n->pitch, -12.0f, -14.0f, -6.0f, 4.0f, fill * (1.0f - pour) * w);
        set4(n->pitch, 14.0f, 12.0f, 4.0f, -6.0f, pour * w);
        n->head_pitch += (-14.0f * fill * (1.0f - pour) - 6.0f * pour + 1.5f * sinf(t * 40.0f) * pour) * w;
        n->jaw_open += (18.0f * fill + 52.0f * pour) * w;
        n->jaw_spread += (10.0f * fill + 22.0f * pour) * w;
        n->hood += 0.6f * fill * w;
        break;
    }
    case BOSS_POSE_CHANT: {          /* lifts its head and spits, almost as an afterthought */
        float rear = smooth01(p / 0.72f);
        float spit = p > 0.76f ? ease_out((p - 0.76f) / 0.24f, 2.0f) : 0.0f;
        set4(n->pitch, -12.0f, -14.0f, -6.0f, 4.0f, rear * (1.0f - spit) * w);
        set4(n->pitch, 10.0f, 10.0f, 4.0f, -4.0f, spit * w);
        n->head_pitch += (-14.0f * rear + 8.0f * spit) * w;
        n->jaw_open += (22.0f * rear + 30.0f * spit) * w;
        n->jaw_spread += 14.0f * rear * w;
        n->hood += 0.6f * rear * w;
        break;
    }
    case BOSS_POSE_RAISE: {        /* a slow sway while the sky does the work */
        float spiral = smooth01(p);
        set4(n->yaw, 10.0f, 14.0f, 12.0f, 8.0f, sinf(t * 2.2f) * spiral * w);
        set4(n->pitch, -10.0f, -14.0f, -6.0f, 0.0f, spiral * w);
        n->head_pitch -= 18.0f * spiral * w;
        n->jaw_open += 30.0f * spiral * w;
        n->hood += 0.6f * spiral * w;
        break;
    }
    case BOSS_POSE_ROAR: {
        if (mo->phase >= 2) {          /* the last mood: no scream, it simply rises to its full height */
            float rise = smooth01(p / 0.85f);
            set4(n->pitch, -14.0f, -18.0f, -10.0f, 8.0f, rise * w);
            n->head_pitch += 12.0f * rise * w;        /* looking down at you */
            n->jaw_open += 35.0f * rise * w;
            n->jaw_spread += 20.0f * rise * w;
            n->hood += 1.6f * rise * w;
            n->lift += 0.8f * rise * w;
            break;
        }
        /* Half dead, it finally stops being bored. It sinks and goes utterly
         * still... then the head whips round and up, the hood bursts open,
         * the jaws unhinge all the way, and it screams. */
        float sink = smooth01(p / 0.5f);
        float snap = p > SNAKE_SCREAM_AT ? ease_out((p - SNAKE_SCREAM_AT) / 0.07f, 3.0f) : 0.0f;
        float hold = 1.0f - snap;
        set4(n->pitch, 14.0f, 12.0f, 6.0f, -2.0f, sink * hold * w);
        set4(n->pitch, -20.0f, -24.0f, -10.0f, 10.0f, snap * w);
        n->head_pitch += (14.0f * sink * hold - 30.0f * snap) * w;
        n->head_yaw += sinf(t * 38.0f) * 5.0f * snap * w;                 /* shaking with it */
        n->head_roll += sinf(t * 29.0f) * 4.0f * snap * w;
        n->jaw_open += (4.0f * sink * hold + 80.0f * snap) * w;
        n->jaw_spread += 36.0f * snap * w;
        n->hood += (-0.4f * sink * hold + 2.0f * snap) * w;
        n->lift += 0.6f * snap * w;
        break;
    }
    }
}

/* ---------------------------------------------------------------- pose */

static Transform compose(Transform parent, Transform local)
{
    Transform out;
    out.translation = Vector3Add(parent.translation, Vector3RotateByQuaternion(local.translation, parent.rotation));
    out.rotation = QuaternionNormalize(QuaternionMultiply(parent.rotation, local.rotation));
    out.scale = (Vector3){ 1.0f, 1.0f, 1.0f };
    return out;
}

static Transform relative(Transform parent, Transform child)
{
    Quaternion inv = QuaternionInvert(parent.rotation);
    Transform out;
    out.translation = Vector3RotateByQuaternion(Vector3Subtract(child.translation, parent.translation), inv);
    out.rotation = QuaternionMultiply(inv, child.rotation);
    out.scale = (Vector3){ 1.0f, 1.0f, 1.0f };
    return out;
}

/* Turns bone `b` (and, through the rebuild, everything below it) about
 * model-space axes carried along by how far its parent has turned from rest,
 * so "pitch forward" still means forward for a neck that already swung aside. */
static void turn(Transform *pose, const Transform *bind, int parent, int b, float pitch, float yaw, float roll)
{
    Quaternion carried = QuaternionMultiply(pose[parent].rotation, QuaternionInvert(bind[parent].rotation));
    Quaternion q = QuaternionIdentity();
    if (yaw != 0.0f)   q = QuaternionMultiply(q, QuaternionFromAxisAngle(Vector3RotateByQuaternion((Vector3){ 0, 1, 0 }, carried), yaw * DEG2RAD));
    if (pitch != 0.0f) q = QuaternionMultiply(q, QuaternionFromAxisAngle(Vector3RotateByQuaternion((Vector3){ 1, 0, 0 }, carried), pitch * DEG2RAD));
    if (roll != 0.0f)  q = QuaternionMultiply(q, QuaternionFromAxisAngle(Vector3RotateByQuaternion((Vector3){ 0, 0, 1 }, carried), roll * DEG2RAD));
    pose[b].rotation = QuaternionNormalize(QuaternionMultiply(q, pose[b].rotation));
}

/* The drawn ground under a model-space point, as a model-space height, and
 * its normal turned into model space. */
static float ground_below(const SnakeMotion *mo, Vector3 at, Vector3 *normal)
{
    float c = cosf(mo->yaw), s = sinf(mo->yaw);
    float x = mo->pos.x + (c * at.x + s * at.z) * mo->scale;
    float z = mo->pos.z + (-s * at.x + c * at.z) * mo->scale;
    Vector3 n;
    float h = ground_height(mo->ground, x, mo->pos.y, z, &n);
    *normal = (Vector3){ c * n.x - s * n.z, n.y, s * n.x + c * n.z };
    return (h - mo->pos.y) / mo->scale;
}

/* Lays the body along the trail, on the ground as drawn: each bone reaches
 * for the path, rests its belly on the terrain under its end and its middle
 * (so it bridges a dip and never cuts through a ridge), and rolls to lie flat
 * across a side slope. */
static void place_tail(const SnakeRig *rig, const Model *model, const SnakeTrail *trail,
                       const SnakeMotion *mo, Transform *pose)
{
    const Transform *bind = model->skeleton.bindPose;
    float c = cosf(mo->yaw), s = sinf(mo->yaw), inv_scale = 1.0f / mo->scale;
    float still = 1.0f - Clamp(mo->speed / 1.5f, 0.0f, 1.0f);
    if (mo->dead) still = 0.0f;

    Vector3 cur = pose[rig->tail[0]].translation;   /* the base of the neck */
    Vector3 prev_dir = { 0.0f, 0.0f, -1.0f };
    float along = 0.0f;
    for (int k = 0; k < SNAKE_TAIL_BONES; ++k) {
        int b = rig->tail[k];
        float len = rig->tail_len[k];
        along += len;

        /* where the path says the end of this bone lies, in model space */
        Vector3 w = Vector3Subtract(trail_at(trail, mo->pos, along * mo->scale), mo->pos);
        Vector3 target = { (c * w.x - s * w.z) * inv_scale, 0.0f, (s * w.x + c * w.z) * inv_scale };
        target.x += sinf(mo->time * 1.1f - along * 0.8f) * 0.22f * smooth01(along / 2.0f) * still;  /* breathing coil */

        /* resting on the ground: at its end, and high enough at its middle */
        float rest_y = k + 1 < SNAKE_TAIL_BONES ? bind[rig->tail[k + 1]].translation.y : 0.06f;
        Vector3 n_end, n_mid;
        float g_end = ground_below(mo, target, &n_end);
        float g_mid = ground_below(mo, Vector3Lerp(cur, target, 0.5f), &n_mid);
        target.y = fmaxf(g_end + rest_y, 2.0f * (g_mid + rest_y) - cur.y);

        /* never fold back on itself: limit the bend against the previous bone */
        Vector3 dir = Vector3Subtract(target, cur);
        if (Vector3Length(dir) < 1e-4f) dir = prev_dir;
        dir = Vector3Normalize(dir);
        float flat = sqrtf(dir.x * dir.x + dir.z * dir.z);
        if (flat > 1e-4f) {
            float a_prev = atan2f(prev_dir.x, prev_dir.z);
            float a = atan2f(dir.x, dir.z);
            float bend = a - a_prev;
            while (bend > PI)  bend -= 2.0f * PI;
            while (bend < -PI) bend += 2.0f * PI;
            a = a_prev + Clamp(bend, -MAX_BEND, MAX_BEND);
            dir = (Vector3){ sinf(a) * flat, dir.y, cosf(a) * flat };
        }

        /* aim the bone, then roll it about itself so its belly faces the slope */
        Vector3 rest_end = k + 1 < SNAKE_TAIL_BONES ? bind[rig->tail[k + 1]].translation
                         : Vector3Add(bind[b].translation, Vector3Subtract(bind[b].translation, bind[rig->tail[k - 1]].translation));
        Vector3 rest_dir = Vector3Normalize(Vector3Subtract(rest_end, bind[b].translation));
        Quaternion aim = QuaternionFromVector3ToVector3(rest_dir, dir);
        Vector3 up = Vector3RotateByQuaternion((Vector3){ 0.0f, 1.0f, 0.0f }, aim);
        Vector3 normal = Vector3Normalize(Vector3Add(n_end, n_mid));
        Vector3 want = Vector3Subtract(normal, Vector3Scale(dir, Vector3DotProduct(normal, dir)));
        float roll = atan2f(Vector3DotProduct(Vector3CrossProduct(up, want), dir), Vector3DotProduct(up, want));
        Quaternion bank = QuaternionFromAxisAngle(dir, roll * BANK_SHARE);

        pose[b].translation = cur;
        pose[b].rotation = QuaternionNormalize(QuaternionMultiply(QuaternionMultiply(bank, aim), bind[b].rotation));
        pose[b].scale = (Vector3){ 1.0f, 1.0f, 1.0f };
        cur = Vector3Add(cur, Vector3Scale(dir, len));
        prev_dir = dir;
    }
}

void snake_pose(const SnakeRig *rig, const Model *model, const SnakeTrail *trail,
                const SnakeMotion *mo, Transform *pose)
{
    if (!rig->ok) return;
    const Transform *bind = model->skeleton.bindPose;
    const BoneInfo *bones = model->skeleton.bones;

    NeckDelta n = { 0 };
    if (!mo->dead) {
        living(&n, mo);
        if (mo->move >= 0 && mo->weight > 0.0f) boss_move(&n, mo);
    }

    /* clip pose -> parent-relative, so turning a joint carries what hangs below it */
    Transform local[SNAKE_MAX_BONES];
    for (int i = 0; i < rig->bone_count; ++i) {
        int p = bones[i].parent;
        local[i] = p >= 0 ? relative(pose[p], pose[i]) : pose[i];
    }

    for (int o = 0; o < rig->bone_count; ++o) {
        int b = rig->order[o];
        int p = bones[b].parent;
        if (p < 0) continue;   /* the root keeps its clip pose */
        pose[b] = compose(pose[p], local[b]);
        if (b == rig->base) {
            pose[b].translation.y += n.lift;
            pose[b].translation.z += n.push;
        }
        for (int i = 0; i < SNAKE_NECK_BONES; ++i)
            if (b == rig->neck[i]) turn(pose, bind, p, b, n.pitch[i], n.yaw[i], 0.0f);
        if (b == rig->head)   turn(pose, bind, p, b, n.head_pitch, n.head_yaw, n.head_roll);
        if (b == rig->jaw_l)  turn(pose, bind, p, b, n.jaw_open, n.jaw_spread, 0.0f);
        if (b == rig->jaw_r)  turn(pose, bind, p, b, n.jaw_open, -n.jaw_spread, 0.0f);
        if (b == rig->hood_l) turn(pose, bind, p, b, 0.0f, -14.0f * n.hood, -10.0f * n.hood);
        if (b == rig->hood_r) turn(pose, bind, p, b, 0.0f, 14.0f * n.hood, 10.0f * n.hood);
    }

    place_tail(rig, model, trail, mo, pose);
}
