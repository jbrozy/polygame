#include "body_pose.h"

#include <raymath.h>
#include <string.h>

#define TREAD_LIFT   0.03f  /* metres above its rest: higher, and the foot is in its swing */
#define TREAD_SLIDE  0.03f  /* metres a planted foot may slide before it looks for its block again */
#define TREAD_AHEAD  0.08f  /* seconds a swinging foot looks ahead */
#define TREAD_RISE   30.0f  /* per second */
#define TREAD_FALL   30.0f

int rig_bone(const Model *m, const char *name)
{
    for (int i = 0; i < (int)m->skeleton.boneCount; ++i) if (strcmp(m->skeleton.bones[i].name, name) == 0) return i;
    return -1;
}

bool rig_order(Rig *r)
{
    bool placed[RIG_MAX_BONES] = { false };
    int n = 0;
    while (n < r->count) {
        int before = n;
        for (int k = 0; k < r->count; ++k) {
            int p = r->parent[k];
            if (!placed[k] && (p < 0 || placed[p])) { placed[k] = true; r->order[n++] = k; }
        }
        if (n == before) return false;
    }
    return true;
}

void pose_blend(Transform *out, const Transform *a, const Transform *b, float t, int bones)
{
    for (int k = 0; k < bones; ++k) {
        out[k].translation = Vector3Lerp(a[k].translation, b[k].translation, t);
        out[k].rotation    = QuaternionSlerp(a[k].rotation, b[k].rotation, t);
        out[k].scale       = Vector3Lerp(a[k].scale, b[k].scale, t);
    }
}

void pose_sample(const ModelAnimation *clip, float frame, bool loop, Transform *out, int bones)
{
    int last = clip->keyframeCount - 1;
    if (last <= 0) { memcpy(out, clip->keyframePoses[0], sizeof(Transform) * (size_t)bones); return; }
    frame = loop ? fmodf(fmaxf(frame, 0.0f), (float)last) : Clamp(frame, 0.0f, (float)last);
    int f0 = (int)frame, f1 = f0 < last ? f0 + 1 : last;
    pose_blend(out, clip->keyframePoses[f0], clip->keyframePoses[f1], frame - (float)f0, bones);
}

Quaternion quat_axis(float x, float y, float z, float deg)
{
    return QuaternionFromAxisAngle(Vector3Normalize((Vector3){ x, y, z }), deg * DEG2RAD);
}

/* Model space <-> parent space. Scale is carried along but the clips keep
 * it at 1. */
void pose_to_local(const Rig *r, const Transform *model, Transform *local)
{
    for (int k = 0; k < r->count; ++k) {
        int p = r->parent[k];
        if (p < 0) { local[k] = model[k]; continue; }
        Quaternion inv = QuaternionInvert(model[p].rotation);
        Vector3 d = Vector3RotateByQuaternion(Vector3Subtract(model[k].translation, model[p].translation), inv);
        local[k].translation = Vector3Divide(d, model[p].scale);
        local[k].rotation    = QuaternionNormalize(QuaternionMultiply(inv, model[k].rotation));
        local[k].scale       = Vector3Divide(model[k].scale, model[p].scale);
    }
}

void pose_to_model(const Rig *r, const Transform *local, Transform *model)
{
    for (int i = 0; i < r->count; ++i) {
        int k = r->order[i], p = r->parent[k];
        if (p < 0) { model[k] = local[k]; continue; }
        Vector3 d = Vector3RotateByQuaternion(Vector3Multiply(local[k].translation, model[p].scale), model[p].rotation);
        model[k].translation = Vector3Add(model[p].translation, d);
        model[k].rotation    = QuaternionNormalize(QuaternionMultiply(model[p].rotation, local[k].rotation));
        model[k].scale       = Vector3Multiply(model[p].scale, local[k].scale);
    }
}

void pose_turn(const Rig *r, const Transform *model, Transform *local, int bone, Quaternion q)
{
    if (bone < 0) return;
    int p = r->parent[bone];
    if (p >= 0) {
        Quaternion pr = model[p].rotation;
        q = QuaternionMultiply(QuaternionInvert(pr), QuaternionMultiply(q, pr));
    }
    local[bone].rotation = QuaternionMultiply(q, local[bone].rotation);
}

void cloth_step(ClothNode *n, float tx, float tz, float stiffness, float damping, float max_deg, float dt)
{
    if (dt <= 0.0f) return;
    float h = Clamp(dt, 0.0f, 0.05f);
    int steps = h > 0.016f ? 2 : 1;
    float sdt = h / (float)steps;
    for (int s = 0; s < steps; ++s) {
        float ax = (tx - n->x) * stiffness - n->vx * damping;
        float az = (tz - n->z) * stiffness - n->vz * damping;
        n->vx += ax * sdt;
        n->vz += az * sdt;
        n->x = Clamp(n->x + n->vx * sdt, -max_deg, max_deg);
        n->z = Clamp(n->z + n->vz * sdt, -max_deg, max_deg);
    }
}

void cloth_bend(const Rig *r, const Transform *model, Transform *local, int bone, const ClothNode *n, const ClothNode *above)
{
    float x = n->x - (above ? above->x : 0.0f);
    float z = n->z - (above ? above->z : 0.0f);
    if (fabsf(x) > 0.01f) pose_turn(r, model, local, bone, quat_axis(1, 0, 0, x));
    if (fabsf(z) > 0.01f) pose_turn(r, model, local, bone, quat_axis(0, 0, 1, z));
}

void solve_limb(Transform *pose, Limb limb, Vector3 target)
{
    Vector3 a = pose[limb.upper].translation, b = pose[limb.lower].translation, c = pose[limb.end].translation;
    float la = Vector3Distance(a, b), lb = Vector3Distance(b, c);
    if (la < 1e-4f || lb < 1e-4f) return;
    Vector3 to = Vector3Subtract(target, a);
    float len = Vector3Length(to);
    if (len < 1e-4f) return;
    Vector3 dir = Vector3Scale(to, 1.0f / len);
    float d = Clamp(len, fabsf(la - lb) + 1e-3f, la + lb - 1e-3f);

    /* bend plane: where the knee points now, plus a nudge forward so a
     * straight leg still picks the right side */
    Vector3 hint = Vector3Add(Vector3Subtract(b, a), (Vector3){ 0.0f, 0.0f, 0.02f });
    Vector3 bend = Vector3Subtract(hint, Vector3Scale(dir, Vector3DotProduct(hint, dir)));
    if (Vector3Length(bend) < 1e-5f) return;
    bend = Vector3Normalize(bend);

    float ca = Clamp((la * la + d * d - lb * lb) / (2.0f * la * d), -1.0f, 1.0f);
    Vector3 knee = Vector3Add(a, Vector3Add(Vector3Scale(dir, la * ca), Vector3Scale(bend, la * sqrtf(1.0f - ca * ca))));
    Vector3 ankle = Vector3Add(a, Vector3Scale(dir, d));

    Quaternion qa = QuaternionFromVector3ToVector3(Vector3Normalize(Vector3Subtract(b, a)), Vector3Normalize(Vector3Subtract(knee, a)));
    Vector3 shin_now = Vector3RotateByQuaternion(Vector3Subtract(c, b), qa);
    Quaternion qb = QuaternionFromVector3ToVector3(Vector3Normalize(shin_now), Vector3Normalize(Vector3Subtract(ankle, knee)));

    pose[limb.upper].rotation = QuaternionNormalize(QuaternionMultiply(qa, pose[limb.upper].rotation));
    pose[limb.lower].translation = knee;
    pose[limb.lower].rotation = QuaternionNormalize(QuaternionMultiply(qb, QuaternionMultiply(qa, pose[limb.lower].rotation)));
    pose[limb.end].translation = ankle;
}

/* The highest block a foot at `at` touches, heel to toe. */
static float block_under_sole(Ground g, Vector2 at, float y, float yaw)
{
    const float heel = -0.05f, ball = 0.12f;
    return fmaxf(g.block_top(g.ctx, at.x + sinf(yaw) * heel, y, at.y + cosf(yaw) * heel),
                 g.block_top(g.ctx, at.x + sinf(yaw) * ball, y, at.y + cosf(yaw) * ball));
}

float tread_step(Tread *f, Ground g, Vector2 at, float y, float yaw, float lift, float centre, float dt, float *sole)
{
    Vector2 way = Vector2Subtract(at, f->at);
    if (!f->on || Vector2Length(way) > 1.5f) {
        f->on = false;
        way = (Vector2){ 0 };
    }
    f->at = at;
    if (!f->on || lift > TREAD_LIFT || Vector2Distance(at, f->spot) > TREAD_SLIDE) f->spot = at;
    *sole = Clamp(block_under_sole(g, f->spot, y, yaw), centre - TREAD_REACH, centre + TREAD_REACH);

    float aim = *sole;
    if (dt > 0.0f && lift > TREAD_LIFT)
        for (int k = 1; k <= 3; ++k)
            aim = fmaxf(aim, block_under_sole(g, Vector2Add(at, Vector2Scale(way, TREAD_AHEAD * (float)k / 3.0f / dt)), y, yaw));
    aim = fminf(aim, centre + TREAD_REACH);
    if (!f->on) f->height = aim;
    f->on = true;
    f->height += (aim - f->height) * (1.0f - expf(-dt * (aim > f->height ? TREAD_RISE : TREAD_FALL)));
    return f->height;
}
