#include "npc_render.h"
#include "figure_render.h"
#include "person_look.h"
#include "world_render.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <string.h>

/* ------------------------------------------------------------------ models */

typedef enum NpcPart { PART_PLACE, PART_GLOW, PART_COUNT } NpcPart;

static const char *const NPC_FILES[NPC_COUNT] = { "pedlar", "runesmith", "chronicler" };
static const char *const PART_FILES[PART_COUNT] = { "place", "glow" };

/* Where their flames and rune-light sit, for the halos; w = 1 fire, 0 rune. */
typedef struct Halo { Vector3 at; float size; bool fire; } Halo;
static const Halo HALOS[NPC_COUNT][4] = {
    [NPC_PEDLAR]     = { { { 0.62f, 1.66f, -0.25f }, 0.55f, true } },
    [NPC_RUNESMITH]  = { { { 0.05f, 0.58f, -0.85f }, 0.75f, true }, { { -0.85f, 0.9f, -0.45f }, 0.45f, false } },
    [NPC_CHRONICLER] = { { { 0.19f, 1.31f, 0.67f }, 0.3f, true }, { { -0.2f, 0.64f, -0.7f }, 0.3f, true },
                         { { -0.05f, 0.6f, -0.65f }, 0.25f, true } },
};

static const Color FIRE = { 255, 160, 70, 255 };
static const Color RUNE = { 190, 120, 255, 255 };

static struct {
    bool       loaded;
    Model      model[NPC_COUNT][PART_COUNT];
    FigurePart part[NPC_COUNT][PART_COUNT];
    Person     person[NPC_COUNT];
} npcs;

void npc_render_load(void)
{
    bool ok = true;
    for (int n = 0; n < NPC_COUNT; ++n) {
        for (int p = 0; p < PART_COUNT; ++p) {
            ok &= figure_load(&npcs.model[n][p], TextFormat("npcs/%s_%s.glb", NPC_FILES[n], PART_FILES[p]));
            npcs.part[n][p] = (FigurePart){ .facets = &npcs.model[n][p], .swell = p == PART_GLOW ? 0.004f : 0.0f };
        }
        const PersonLook look = person_look_settler((CampNpc)n);
        person_dress(&npcs.person[n], &look);
    }
    npcs.loaded = ok;
    if (!ok) TraceLog(LOG_WARNING, "settler models missing");
}

void npc_render_unload(void)
{
    figure_render_wait();
    for (int n = 0; n < NPC_COUNT; ++n) {
        person_undress(&npcs.person[n]);
        for (int p = 0; p < PART_COUNT; ++p) {
            figure_part_free(&npcs.part[n][p]);
            if (npcs.model[n][p].meshCount) UnloadModel(npcs.model[n][p]);
        }
    }
    memset(&npcs, 0, sizeof npcs);
}

/* ------------------------------------------------------------------- deeds */

static float wrap_pi(float a)
{
    while (a > PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}

/* What each does all day, and with what; for a talk they stop. */
static PersonAct work_of(CampNpc npc, bool talks, float time)
{
    PersonAct a = { .hands = CLIP_IDLE, .scale = 1.0f, .tempo = 1.0f };
    switch (npc) {
    case NPC_RUNESMITH:
        a.clip = CLIP_HAMMER;
        a.tool = PERSON_TOOL_HAMMER;
        a.left = talks ? PERSON_TOOL_NONE : PERSON_TOOL_TONGS;
        a.scale = 1.06f;
        if (talks) a.hands = CLIP_CARRY_SIDE;
        break;
    case NPC_CHRONICLER:
        a.clip = CLIP_WRITE;
        a.tool = talks ? PERSON_TOOL_NONE : PERSON_TOOL_QUILL;
        a.stoop = 6.0f;
        break;
    default:   /* now and then she beckons */
        a.clip = fmodf(time, 11.0f) < 4.0f ? CLIP_BECKON : CLIP_AKIMBO;
        a.scale = 0.95f;
        break;
    }
    if (talks) a.clip = fmodf(time, 7.0f) < 5.0f ? CLIP_TALK : CLIP_LISTEN;
    return a;
}

static Vector3 spot_position(const SimState *s, CampNpc n)
{
    const CampSpot *sp = &s->camp.spot[n];
    float x = fx_to_float(sp->x), z = fx_to_float(sp->z);
    return (Vector3){ x, world_render_stand(s->world_seed, x, z), z };
}

void npc_render_draw(const SimState *s, Camera3D cam, const Culler *culler, Vector3 player, int talking, float time, float dt)
{
    if (s->dungeon.active) return;
    for (int n = 0; n < NPC_COUNT; ++n) {
        if (!camp_npc_arrived(s, (CampNpc)n)) continue;
        Vector3 at = spot_position(s, (CampNpc)n);
        if (Vector3Distance(at, cam.position) > WORLD_RENDER_FOG_END) continue;
        const float yaw = angle_to_radians(s->camp.spot[n].yaw);
        const Matrix world = MatrixMultiply(MatrixRotateY(yaw), MatrixTranslate(at.x, at.y, at.z));

        /* they look up when the mage comes close, and turn from their work to talk */
        const float dx = player.x - at.x, dz = player.z - at.z;
        PersonAct act = work_of((CampNpc)n, talking == n, time);
        act.pos = at;
        act.yaw = yaw + (talking == n ? Clamp(wrap_pi(atan2f(dx, dz) - yaw), -0.7f, 0.7f) : 0.0f);
        act.looks = talking == n || dx * dx + dz * dz < 49.0f;
        act.look_at = (Vector3){ player.x, player.y + 1.6f, player.z };
        act.near = Vector3Distance(at, cam.position) < 25.0f;
        Person *p = &npcs.person[n];
        person_move(p, &act, time, dt);
        person_draw(p, &act, culler);

        if (!npcs.loaded) continue;
        figure_begin();
        figure_draw(&npcs.part[n][PART_PLACE], culler, world, WHITE);
        const float flicker = 0.82f + 0.1f * sinf(time * 9.0f + (float)n) + 0.08f * sinf(time * 23.0f + (float)n * 3.0f);
        figure_draw(&npcs.part[n][PART_GLOW], culler, world, ColorBrightness(WHITE, flicker - 1.0f));
        figure_end();
    }
}

void npc_render_draw_glow(const SimState *s, Camera3D cam, float time)
{
    if (s->dungeon.active) return;
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    for (int n = 0; n < NPC_COUNT; ++n) {
        if (!camp_npc_arrived(s, (CampNpc)n)) continue;
        Vector3 at = spot_position(s, (CampNpc)n);
        if (Vector3Distance(at, cam.position) > WORLD_RENDER_FOG_END) continue;
        Matrix world = MatrixMultiply(MatrixRotateY(angle_to_radians(s->camp.spot[n].yaw)), MatrixTranslate(at.x, at.y, at.z));
        for (int i = 0; i < 4; ++i) {
            const Halo *h = &HALOS[n][i];
            if (h->size <= 0.0f) continue;
            Vector3 p = Vector3Transform(h->at, world);
            float k = h->fire ? 0.85f + 0.1f * sinf(time * 11.0f + (float)i) + 0.05f * sinf(time * 27.0f)
                              : 0.75f + 0.25f * sinf(time * 1.7f + (float)n);
            Color c = h->fire ? FIRE : RUNE;
            DrawSphereEx(p, h->size * 0.35f * k, 6, 8, ColorAlpha(c, 0.10f * k));
            DrawSphereEx(p, h->size * 0.12f * k, 5, 6, ColorAlpha(c, 0.22f * k));
        }
    }
    rlEnableDepthMask();
    EndBlendMode();
}
