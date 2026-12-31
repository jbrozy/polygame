#include "dread_render.h"
#include "world_render.h"

#include <math.h>
#include <raymath.h>

static const Color WATCHER = { 226, 190, 104, 255 };   /* tallow light, no colour of a spell */
static const Color HUNTER  = { 214, 74, 44, 255 };

#define EYES_NEAR     15.0f   /* metres: they open this far off ... */
#define EYES_FAR      28.0f
#define EYES_FLEE     10.0f   /* ... and close when the mage comes this near */
#define GAZE_COS      0.978f  /* about 12 degrees off the middle of the picture: seen */

static float ease(float from, float to, float per_second, float dt) { return from + (to - from) * fminf(1.0f, per_second * dt); }

static bool hunt_announced(const SimState *s) { return s->player.hunt_ticks > 0 && !s->dungeon.active; }

/* ----------------------------------------------------------------- the eyes */

static void open_eyes(DreadRender *d, Vfx *v, const SimState *s, Camera3D cam)
{
    const Entity *mage = sim_player(s);
    const bool hunts = hunt_announced(s);
    for (int i = 0; i < DREAD_EYES; ++i) {
        if (d->eyes[i].life > 0.0f) continue;
        const float view = angle_to_radians(s->camera_yaw), side = vfx_random(v, 0.0f, 1.0f) < 0.5f ? -1.0f : 1.0f;
        const float yaw = hunts ? angle_to_radians(s->player.hunt_yaw) + vfx_random(v, -0.35f, 0.35f)
                                : view + side * vfx_random(v, 0.30f, 0.85f);      /* at the edge of the picture, or just outside it */
        const float dist = vfx_random(v, EYES_NEAR, EYES_FAR);
        Vector3 at = { fx_to_float(mage->pos.x) + sinf(yaw) * dist, 0.0f, fx_to_float(mage->pos.z) + cosf(yaw) * dist };
        at.y = world_render_ride(s->world_seed, at.x, fx_to_float(mage->pos.y), at.z, NULL) + (hunts ? 0.85f : vfx_random(v, 0.6f, 2.3f));
        const Vector3 to = Vector3Normalize(Vector3Subtract(cam.position, at));
        d->eyes[i].at    = at;
        d->eyes[i].side  = Vector3Normalize(Vector3CrossProduct(to, (Vector3){ 0, 1, 0 }));
        d->eyes[i].open  = d->eyes[i].age = 0.0f;
        d->eyes[i].life  = vfx_random(v, 3.5f, 8.0f);
        d->eyes[i].hunts = hunts;
        return;
    }
}

void dread_render_eyes(DreadRender *d, Vfx *v, const SimState *s, Camera3D cam, float dt)
{
    const bool awake = !s->dungeon.active && (s->player.dread_stage >= DREAD_STAGE_NOTICED || hunt_announced(s));
    if (awake && (d->next -= dt) <= 0.0f) {
        open_eyes(d, v, s, cam);
        d->next = hunt_announced(s) ? 0.7f : vfx_random(v, 1.5f, 5.0f) * (s->player.dread_stage >= DREAD_STAGE_STIRRED ? 0.6f : 1.0f);
    }
    const Vector3 view = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    for (int i = 0; i < DREAD_EYES; ++i) {
        if (d->eyes[i].life <= 0.0f) continue;
        const Vector3 to = Vector3Subtract(d->eyes[i].at, cam.position);
        const bool seen = Vector3DotProduct(Vector3Normalize(to), view) > GAZE_COS || Vector3Length(to) < EYES_FLEE;
        d->eyes[i].age += dt;
        if (seen && d->eyes[i].age > 0.6f) d->eyes[i].life = fminf(d->eyes[i].life, d->eyes[i].age);   /* looked at: they close */
        const bool closing = !awake || d->eyes[i].age >= d->eyes[i].life;
        d->eyes[i].open = Clamp(d->eyes[i].open + (closing ? -5.0f : 1.6f) * dt, 0.0f, 1.0f);
        if (closing && d->eyes[i].open <= 0.0f) { d->eyes[i].life = 0.0f; continue; }
        const float beat = fmodf(d->eyes[i].age + 1.7f * (float)i, 3.1f), blink = beat < 0.16f ? fabsf(beat - 0.08f) / 0.08f : 1.0f;
        const float lit = d->eyes[i].open * blink;
        const Color c = d->eyes[i].hunts ? HUNTER : WATCHER;
        for (int e = -1; e <= 1; e += 2) {
            const Vector3 at = Vector3Add(d->eyes[i].at, Vector3Scale(d->eyes[i].side, 0.16f * (float)e));
            vfx_spot(v, at, 0.17f, ColorAlpha(ColorLerp(c, WHITE, 0.35f), 0.95f * lit));
            vfx_spot(v, at, 0.70f, ColorAlpha(c, 0.42f * lit));
        }
    }
}

/* -------------------------------------------------------------- the picture */

/* Is anything after the mage? Then the mist stays up: what comes must be seen. */
static bool is_hunted(const SimState *s)
{
    const Entity *mage = sim_player(s);
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || e->target_id != mage->id) continue;
        if (hypotf(fx_to_float(e->pos.x - mage->pos.x), fx_to_float(e->pos.z - mage->pos.z)) < 45.0f) return true;
    }
    return false;
}

float dread_render_mist(DreadRender *d, const SimState *s, float dt)
{
    const PlayerState *ps = &s->player;
    const float full = s->dungeon.active ? 0.0f : ps->hunt_ticks > 0 || is_hunted(s) ? 1.0f : Clamp(((float)ps->dread - 0.5f * DREAD_NOTICED) / (DREAD_FULL - 0.5f * DREAD_NOTICED), 0.0f, 1.0f);
    d->dread = ease(d->dread, full, 0.7f, dt);
    d->pulse = hunt_announced(s) ? d->pulse + dt : 0.0f;
    return d->dread;
}

void dread_render_screen(const DreadRender *d, const SimState *s)
{
    if (!hunt_announced(s)) return;
    /* straight behind is the lower edge, to the right the right one (right is (-cos, sin) of the view) */
    const float off = angle_to_radians((Angle)(s->camera_yaw - s->player.hunt_yaw));
    const float w = (float)GetScreenWidth(), h = (float)GetScreenHeight();
    const float x = sinf(off), y = -cosf(off), far = 1.0f / fmaxf(fmaxf(fabsf(x), fabsf(y)), 0.01f);
    const Vector2 at = { 0.5f * w * (1.0f + x * far), 0.5f * h * (1.0f + y * far) };
    const float beat = 0.62f + 0.38f * powf(0.5f + 0.5f * cosf(d->pulse * 5.2f), 3.0f), in = Clamp(d->pulse * 2.0f, 0.0f, 1.0f);
    BeginBlendMode(BLEND_ADDITIVE);
    DrawCircleGradient(at, 0.95f * h, ColorAlpha(HUNTER, 0.22f * beat * in), BLANK);
    DrawCircleGradient(at, 0.50f * h, ColorAlpha(HUNTER, 0.16f * beat * in), BLANK);
    EndBlendMode();
}

const char *dread_line(DreadEvent what)
{
    switch (what) {
    case DREAD_EVENT_NOTICED:     return "The wood has noticed you";
    case DREAD_EVENT_STIRRED:     return "Roots stir under your feet. Roads and camps are safe";
    case DREAD_EVENT_SCENT:       return "Something has your scent. Reach a road, or stand and fight";
    case DREAD_EVENT_HUNT:        return "The hunt is upon you";
    case DREAD_EVENT_SHAKEN:      return "They lose your trail";
    case DREAD_EVENT_STILLWALKER: return "One of the trees is following you. Do not look away";
    default:                      return NULL;
    }
}
