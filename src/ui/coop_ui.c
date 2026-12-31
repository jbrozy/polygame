#include "coop_ui.h"
#include "ui_art.h"
#include "../sim/party.h"

#include <math.h>
#include <raymath.h>

static const Color TEXT_LIGHT = { 226, 214, 186, 255 };
static const Color TEXT_DIM   = { 150, 140, 122, 255 };
static const Color TEXT_WARN  = { 230, 110, 90, 255 };
static const Color TEXT_GLOW  = { 132, 230, 140, 255 };

#define TAG_HEIGHT_M 2.35f

Color coop_seat_color(u32 seat)
{
    static const Color colors[SIM_MAX_PLAYERS] = {
        { 236, 190, 92, 255 }, { 116, 206, 232, 255 }, { 232, 130, 160, 255 }, { 158, 220, 110, 255 },
    };
    return colors[seat % SIM_MAX_PLAYERS];
}

static void text(const char *t, int x, int y, int size, Color c)
{
    ui_label(t, x + 1, y + 1, size, ColorAlpha(BLACK, 0.8f * (float)c.a / 255.0f));
    ui_label(t, x, y, size, c);
}

static void text_centered(const char *t, int cx, int y, int size, Color c) { text(t, cx - ui_label_width(t, size) / 2, y, size, c); }

static void bar(int x, int y, int w, int h, float fraction, Color c)
{
    DrawRectangle(x - 1, y - 1, w + 2, h + 2, ColorAlpha(BLACK, 0.7f));
    DrawRectangle(x, y, (int)((float)w * Clamp(fraction, 0.0f, 1.0f)), h, c);
}

static const char *seat_name(const CoopView *v, u32 seat)
{
    return seat < v->seat_count && v->seats[seat].name[0] ? v->seats[seat].name : "?";
}

static float health(const Entity *e) { return e->max_health > 0 ? (float)e->health / (float)e->max_health : 0.0f; }
static float rising(const SimState *s, u32 seat) { return (float)sim_seat(s, seat)->revive_ticks / (float)PARTY_REVIVE_TICKS; }

static float distance_to(const SimState *s, u32 seat)
{
    return fx_to_float(v3fx_length_xz(v3fx_sub(sim_seat_entity(s, seat)->pos, sim_player(s)->pos)));
}

static void name_tag(const CoopView *v, const SimState *prev, const SimState *curr, u32 seat, float t, Camera3D cam)
{
    const Entity *a = sim_seat_entity(prev, seat), *b = sim_seat_entity(curr, seat);
    Vector3 at = { Lerp(fx_to_float(a->pos.x), fx_to_float(b->pos.x), t), Lerp(fx_to_float(a->pos.y), fx_to_float(b->pos.y), t),
                   Lerp(fx_to_float(a->pos.z), fx_to_float(b->pos.z), t) };
    bool fallen = b->health <= 0;
    at.y += fallen ? 1.0f : TAG_HEIGHT_M;
    Vector3 view = Vector3Subtract(cam.target, cam.position);
    if (Vector3DotProduct(Vector3Subtract(at, cam.position), view) <= 0.1f) return;   /* behind us */
    Vector2 p = GetWorldToScreen(at, cam);
    int x = (int)p.x, y = (int)p.y;
    text_centered(seat_name(v, seat), x, y - 26, 18, coop_seat_color(seat));
    if (!fallen) { bar(x - 30, y - 5, 60, 4, health(b), coop_seat_color(seat)); return; }
    bar(x - 30, y - 5, 60, 4, rising(curr, seat), TEXT_GLOW);
    text_centered(distance_to(curr, seat) < 4.0f ? "stand close to raise" : "fallen", x, y + 4, 16, TEXT_WARN);
}

/* One line per companion on the left edge: an arrow to them, name, distance, health. */
static void companion_line(const CoopView *v, const SimState *s, u32 seat, int x, int y)
{
    const Entity *me = sim_player(s), *e = sim_seat_entity(s, seat);
    float dx = fx_to_float(e->pos.x - me->pos.x), dz = fx_to_float(e->pos.z - me->pos.z);
    Color c = coop_seat_color(seat);
    /* screen up is where the camera looks; +yaw turns left (render.c) */
    float turn = angle_to_radians(s->camera_yaw) - atan2f(dx, dz);
    DrawPoly((Vector2){ (float)x + 8.0f, (float)y + 9.0f }, 3, 7.0f, turn * RAD2DEG - 90.0f, c);
    const char *name = seat_name(v, seat);
    text(name, x + 22, y, 18, c);
    int after = x + 30 + ui_label_width(name, 18);
    if (seat < v->seat_count && !v->seats[seat].connected) text("disconnected", after, y + 2, 14, TEXT_WARN);
    else if (e->health <= 0)                               text("fallen", after, y + 2, 14, TEXT_WARN);
    else text(TextFormat("%d m", (int)(distance_to(s, seat) + 0.5f)), after, y + 2, 14, TEXT_DIM);
    bar(x + 22, y + 21, 110, 5, e->health > 0 ? health(e) : rising(s, seat), e->health > 0 ? c : TEXT_GLOW);
}

void coop_ui_draw(const CoopView *v, const SimState *prev, const SimState *curr, float t, Camera3D cam)
{
    if (!v || v->place != COOP_RUN) return;
    int sw = GetScreenWidth(), sh = GetScreenHeight();

    int y = sh / 2 - 20;
    for (u32 seat = 0; seat < curr->player_count; ++seat) {
        if (seat == curr->active_player) continue;
        name_tag(v, prev, curr, seat, t, cam);
        companion_line(v, curr, seat, 20, y);
        y += 36;
    }

    if (sim_player(curr)->health <= 0) {
        float k = rising(curr, curr->active_player);
        text_centered("You have fallen", sw / 2, sh * 11 / 20, 34, TEXT_WARN);
        text_centered(k > 0.0f ? "A companion is raising you" : "A companion can raise you by standing beside you", sw / 2, sh * 11 / 20 + 42, 20, TEXT_LIGHT);
        if (k > 0.0f) bar(sw / 2 - 90, sh * 11 / 20 + 72, 180, 6, k, TEXT_GLOW);
    } else if (sim_party_waiting(curr)) {
        text_centered("The stairs wait until your companions are here", sw / 2, sh * 3 / 4 + 28, 20, TEXT_GLOW);
    }

    if (v->link != COOP_LINK_UP)
        text_centered("Connection lost. Coming back into the run...", sw / 2, 172, 22, TEXT_WARN);
    else if (v->catching_up)
        text_centered(TextFormat("Catching up with the others  %u%%", v->catch_up_percent), sw / 2, 172, 22, TEXT_GLOW);
    if (v->desync)
        text_centered(TextFormat("Out of sync since tick %u: the players no longer see the same run", v->desync_tick), sw / 2, 200, 18, TEXT_WARN);
}
