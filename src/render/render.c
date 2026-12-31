#include "render.h"
#include "../platform/jobs.h"
#include "frame_clock.h"
#include "altar_render.h"
#include "figure_render.h"
#include "npc_render.h"
#include "person_render.h"
#include "workbench.h"
#include "villager_render.h"
#include "villager_props.h"
#include "../ui/craft_ui.h"
#include "../ui/npc_ui.h"
#include "../ui/village_ui.h"
#include "puzzle_render.h"
#include "../ui/altar_ui.h"
#include "../ui/quest_ui.h"
#include "../ui/spell_offer.h"
#include "../ui/coop_ui.h"
#include "../ui/hud_notices.h"
#include "../ui/popup.h"
#include "../sim/party.h"
#include "../sim/altar.h"
#include "world_render.h"
#include "voxel.h"
#include "dungeon_render.h"
#include "ladder_render.h"
#include "scar_render.h"
#include "spell_fx.h"
#include "../sim/tuning.h"
#include "../sim/character.h"
#include "../world/plots.h"
#include "../world/sites.h"
#include "elite_render.h"
#include "hazard_render.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>

/* ------------------------------------------------------------ art direction */

/* Rustic and dark with a spooky undertone: cold near-black, warm stone,
 * sickly green magic. */
static Color   fog_now;     /* of the frame being drawn (daylight.h) */
static Vector3 light_now;
static const Color COLOR_ROBE       = { 52, 30, 66, 255 };
static const Color COLOR_HAT        = { 30, 20, 38, 255 };
static const Color COLOR_SKIN       = { 170, 150, 130, 255 };
static const Color COLOR_STAFF      = { 84, 58, 36, 255 };
static const Color COLOR_GLOW       = { 120, 255, 140, 255 };
static const Color COLOR_DUMMY      = { 120, 96, 62, 255 };
static const Color COLOR_BONE       = { 200, 190, 160, 255 };
static const Color COLOR_HUD        = { 200, 190, 170, 255 };
static const Color COLOR_HUD_DIM    = { 120, 112, 100, 255 };
static const Color COLOR_WARN       = { 230, 80, 60, 255 };
static const Color COLOR_DAMAGE     = { 235, 225, 190, 255 };
static const Color COLOR_CRIT       = { 255, 190, 80, 255 };
static const Color COLOR_ORB        = { 180, 100, 255, 255 };
static const Color COLOR_HURT       = { 255, 90, 70, 255 };

#define FOG_START WORLD_RENDER_FOG_START
#define FOG_END   WORLD_RENDER_FOG_END

/* Close and low behind the shoulder for a fast game; the view widens a
 * little during a dash to sell the speed. */
#define CAMERA_FOV      65.0f
#define CAMERA_DASH_FOV 7.0f

/* --------------------------------------------------------- interpolation */

static Vector3 lerp_pos(Vec3fx a, Vec3fx b, float t)
{
    return (Vector3){
        fx_to_float(a.x) + (fx_to_float(b.x) - fx_to_float(a.x)) * t,
        fx_to_float(a.y) + (fx_to_float(b.y) - fx_to_float(a.y)) * t,
        fx_to_float(a.z) + (fx_to_float(b.z) - fx_to_float(a.z)) * t,
    };
}

/* Shortest-path angle lerp: the signed 16-bit difference handles wrap-around. */
/* The ground under feet and bellies: the terrain as drawn, or a dungeon's
 * flat floor. */
static float terrain_ground(const void *ctx, float x, float y, float z, Vector3 *normal)
{
    const SimState *s = ctx;
    if (s->dungeon.active) {
        if (normal) *normal = (Vector3){ 0, 1, 0 };
        return fx_to_float(s->dungeon.map.floor_y);
    }
    return world_render_ride(s->world_seed, x, y, z, normal);
}

static float terrain_block_top(const void *ctx, float x, float y, float z)
{
    return world_render_tread(((const SimState *)ctx)->world_seed, x, y, z);
}

static Ground ground_of(const SimState *s)
{
    return (Ground){ .height = terrain_ground, .block_top = voxel_look() && !s->dungeon.active ? terrain_block_top : NULL, .ctx = s };
}

static float lerp_angle(Angle a, Angle b, float t)
{
    i16 diff = (i16)(u16)(b - a);
    return angle_to_radians(a) + angle_to_radians(1) * (float)diff * t;
}

/* Entities are only ever appended (with increasing ids) or removed in order,
 * so both arrays are sorted by id and one forward cursor finds matches. */
typedef struct PrevCursor { const SimState *prev; u32 index; } PrevCursor;

static const Entity *find_prev(PrevCursor *c, u32 id)
{
    while (c->index < c->prev->entity_count && c->prev->entities[c->index].id < id) c->index++;
    if (c->index < c->prev->entity_count && c->prev->entities[c->index].id == id)
        return &c->prev->entities[c->index];
    return NULL;
}

static Vector3 entity_pos(const Entity *prev, const Entity *curr, float t)
{
    return lerp_pos(prev ? prev->pos : curr->pos, curr->pos, t);
}

static Color hit_flashed(Color c, const Entity *e)
{
    if (e->hit_flash_ticks == 0) return c;
    return ColorLerp(c, WHITE, (float)e->hit_flash_ticks / (float)TUNE_HIT_FLASH_TICKS);
}

static Color fogged(Color c, Vector3 p, Vector3 eye)
{
    float d = Vector3Distance(p, eye);
    return ColorLerp(c, fog_now, world_render_fog_amount(d));
}

/* A plain thing outdoors, which no shader lights: DAYLIGHT_GLSL for one flat
 * colour, chosen as it looks by day. */
static u8 lit_channel(u8 c, float light)
{
    const float dull = 0.45f * (float)c / 255.0f;
    return (u8)(255.0f * dull * light / (1.0f + dull * fmaxf(light - 1.0f, 0.0f)));
}

static Color daylit(Color c, Vector3 p, Vector3 eye)
{
    return fogged((Color){ lit_channel(c.r, light_now.x), lit_channel(c.g, light_now.y), lit_channel(c.b, light_now.z), c.a }, p, eye);
}

/* --------------------------------------------------------------- drawing */

static void draw_skull(Vector3 at, float radius, Color c)
{
    if (voxel_look()) DrawCubeV(at, (Vector3){ radius * 1.6f, radius * 1.6f, radius * 1.6f }, c);
    else DrawSphereEx(at, radius, 4, 6, c);
}

static void draw_dummy(const Entity *e, Vector3 eye)
{
    Vector3 p = { fx_to_float(e->pos.x), fx_to_float(e->pos.y), fx_to_float(e->pos.z) };
    float h = fx_to_float(e->height);
    if (e->flags & ENTITY_FLAG_DOWNED) {
        /* knocked over: a sack and a skull lying in the dirt */
        DrawCubeV((Vector3){ p.x, p.y + 0.18f, p.z }, (Vector3){ 0.6f, 0.35f, 0.9f }, daylit(COLOR_DUMMY, p, eye));
        draw_skull((Vector3){ p.x, p.y + 0.2f, p.z + 0.65f }, 0.2f, daylit(COLOR_BONE, p, eye));
        return;
    }
    DrawCylinder(p, 0.06f, 0.06f, h * 0.6f, 4, daylit(COLOR_STAFF, p, eye));
    DrawCubeV((Vector3){ p.x, p.y + h * 0.7f, p.z }, (Vector3){ 0.6f, 0.6f, 0.35f }, daylit(hit_flashed(COLOR_DUMMY, e), p, eye));
    draw_skull((Vector3){ p.x, p.y + h * 1.12f, p.z }, 0.22f, daylit(hit_flashed(COLOR_BONE, e), p, eye));
}

/* The mage's own bolts are in spell_fx.c; a wisp's orb is a bright core and a
 * trail of embers. */
static void draw_projectile(Vfx *vfx, const SimState *sim, const Entity *e, Vector3 p, Vector3 vel_dir, float time)
{
    if (e->team != TEAM_MONSTER) {
        const SpellLook look = spell_look_entity(sim, e);
        spell_fx_bolt(vfx, &look, e->id, p, vel_dir, time);
        return;
    }
    Color c = COLOR_ORB;
    DrawSphereEx(p, 0.14f, 3, 6, ColorLerp(c, WHITE, 0.5f));
    DrawSphereEx(p, 0.3f, 3, 6, ColorAlpha(c, 0.25f));
    vfx_trail(vfx, p, vel_dir, true, c);
}

/* Where lightning or a boss sky-strike is about to land: a closing ring. */
static void draw_strike(Vfx *vfx, const SimState *sim, const Entity *e, float alpha)
{
    Vector3 p = { fx_to_float(e->pos.x), fx_to_float(e->pos.y), fx_to_float(e->pos.z) };
    if (e->team == TEAM_MONSTER) {
        float delay = 48.0f;
        float progress = Clamp(1.0f - ((float)e->timer_ticks - alpha) / delay, 0.0f, 1.0f);
        vfx_boss_strike_telegraph(vfx, p, fx_to_float(e->radius), progress);
        return;
    }
    SpellDef def;
    spell_def_for_sim(sim, (SpellId)e->spell, &def);
    float delay = (float)PG_MAX(def.delay_ticks, 1u);
    float progress = Clamp(1.0f - ((float)e->timer_ticks - alpha) / delay, 0.0f, 1.0f);
    vfx_strike_telegraph(vfx, p, fx_to_float(e->radius), progress,
                         spell_color((DamageType)e->damage_type));
}

/* A Hollow Maw (all effects) or a Storm Totem: a weathered standing stone,
 * five-sided and leaning a touch, with a storm rune band and a cracked
 * crystal crown. It shoulders out of the ground and sinks back when done. */
static void draw_zone(Vfx *vfx, const Entity *e, float alpha, float time)
{
    Vector3 p = { fx_to_float(e->pos.x), fx_to_float(e->pos.y), fx_to_float(e->pos.z) };
    const SpellDef *def = spell_def((SpellId)e->spell);
    float life = (float)PG_MAX(def->effect_ticks, 1u);
    float left = Clamp(((float)e->life_ticks - alpha) / life, 0.0f, 1.0f);
    vfx_zone(vfx, p, fx_to_float(e->radius), (SpellId)e->spell, left, time);
    if (def->zone_kind != SPELL_ZONE_TOTEM) return;

    float age = (1.0f - left) * life / (float)SIM_TICK_RATE;   /* seconds standing */
    float rise = Clamp(age / 0.18f, 0.0f, 1.0f);
    float sink = Clamp(left * life / 20.0f, 0.0f, 1.0f);
    float h = 1.7f * rise * sink;
    if (h <= 0.02f) return;
    float lean = 0.06f * sinf((float)e->id * 1.7f);
    Vector3 base = { p.x, p.y - 0.25f, p.z };
    Vector3 mid  = { p.x + lean * 0.5f, p.y + h * 0.55f, p.z + lean * 0.3f };
    Vector3 top  = { p.x + lean, p.y + h, p.z + lean * 0.6f };
    Color stone = { 74, 70, 78, 255 }, dark = { 42, 38, 46, 255 };
    DrawCylinderEx(base, mid, 0.42f, 0.34f, 5, stone);
    DrawCylinderEx(mid, top, 0.34f, 0.24f, 5, (Color){ 86, 82, 90, 255 });
    DrawCylinderWiresEx(base, top, 0.43f, 0.25f, 5, dark);
    DrawCylinderEx((Vector3){ base.x, p.y - 0.05f, base.z }, (Vector3){ base.x, p.y + 0.12f, base.z }, 0.62f, 0.5f, 6, dark);
    /* the rune band glows with each pulse */
    float pulse = 1.0f - Clamp(((float)e->timer_ticks - alpha) / 10.0f, 0.0f, 1.0f);
    float glow = 0.45f + 0.35f * sinf(time * 7.0f + (float)e->id) + 0.6f * pulse;
    Color storm = { 170, 210, 255, 255 };
    Vector3 b0 = Vector3Lerp(base, top, 0.58f), b1 = Vector3Lerp(base, top, 0.66f);
    DrawCylinderEx(b0, b1, 0.335f, 0.32f, 5, ColorAlpha(storm, Clamp(glow, 0.2f, 1.0f)));
    /* crystal crown: a little double pyramid */
    Vector3 c0 = Vector3Add(top, (Vector3){ 0.0f, 0.05f, 0.0f }), c1 = Vector3Add(top, (Vector3){ 0.0f, 0.32f, 0.0f });
    Vector3 c2 = Vector3Add(top, (Vector3){ 0.0f, 0.62f, 0.0f });
    DrawCylinderEx(c0, c1, 0.05f, 0.16f, 4, ColorAlpha((Color){ 200, 228, 255, 255 }, 0.95f));
    DrawCylinderEx(c1, c2, 0.16f, 0.0f, 4, ColorAlpha((Color){ 240, 250, 255, 255 }, 0.95f));
}

/* An item on the ground: a bobbing, spinning gem in its rarity colour with a
 * light pillar so good drops are visible from afar. */
/* A spell rune on the ground: a slowly turning stone with a glowing mark. */
static void draw_rune_loot(const Entity *e, Vector3 eye, float time)
{
    Vector3 p = { fx_to_float(e->pos.x), fx_to_float(e->pos.y), fx_to_float(e->pos.z) };
    Color c = ui_rarity_color((Rarity)e->rune.rarity);
    Color mark = ui_spell_rune_group_color((SpellRuneGroup)spell_rune_def((SpellRuneKind)e->rune.kind)->group);
    float bob = p.y + 0.3f + 0.06f * sinf(time * 2.0f + (float)e->id);
    float beam = e->rune.rarity == RARITY_VIOLET ? 4.0f : (e->rune.rarity == RARITY_BLUE ? 2.5f : 1.2f);
    DrawCylinder(p, 0.04f, 0.1f, beam, 5, ColorAlpha(mark, 0.18f));
    float a = time * 1.2f + (float)e->id;
    Vector3 axis = { cosf(a) * 0.12f, 0.0f, sinf(a) * 0.12f };
    DrawCylinderEx(Vector3Subtract((Vector3){ p.x, bob, p.z }, axis), Vector3Add((Vector3){ p.x, bob, p.z }, axis),
                   0.2f, 0.2f, 6, fogged((Color){ 70, 66, 62, 255 }, p, eye));
    DrawSphereEx(Vector3Add((Vector3){ p.x, bob, p.z }, Vector3Scale(axis, 1.15f)), 0.07f, 3, 4, mark);
    DrawSphereEx(Vector3Subtract((Vector3){ p.x, bob, p.z }, Vector3Scale(axis, 1.15f)), 0.07f, 3, 4, c);
}

/* Items the loot filter leaves lying shrink to a dull chip without a pillar;
 * relics get a tall gold pillar and a slow ring, visible across a clearing. */
static void draw_loot(const Entity *e, Vector3 eye, float time, u8 loot_filter)
{
    if (e->rune.kind != SRUNE_NONE) { draw_rune_loot(e, eye, time); return; }
    Vector3 p = { fx_to_float(e->pos.x), fx_to_float(e->pos.y), fx_to_float(e->pos.z) };
    Color c = ui_rarity_color((Rarity)e->item.rarity);
    if (!loot_filter_accepts(loot_filter, &e->item)) {
        Color dull = fogged(ColorAlpha(ColorBrightness(c, -0.55f), 0.8f), p, eye);
        DrawCylinder((Vector3){ p.x, p.y + 0.12f, p.z }, 0.0f, 0.09f, 0.11f, 4, dull);
        DrawCylinder((Vector3){ p.x, p.y + 0.01f, p.z }, 0.09f, 0.0f, 0.11f, 4, dull);
        return;
    }
    float bob = p.y + 0.35f + 0.08f * sinf(time * 2.5f + (float)e->id);
    float beam = e->item.rarity == RARITY_VIOLET ? 4.0f : (e->item.rarity == RARITY_BLUE ? 2.5f : 1.2f);
    if (e->item.relic) {
        Color gold = ui_relic_color();
        DrawCylinder(p, 0.07f, 0.2f, 7.0f, 6, ColorAlpha(gold, 0.16f));
        DrawCylinder(p, 0.02f, 0.06f, 7.0f, 4, ColorAlpha(c, 0.35f));
        float a = time * 1.4f + (float)e->id;
        for (int k = 0; k < 6; ++k) {   /* a ring of six sparks turning around the gem */
            float ang = a + (float)k * (2.0f * PI / 6.0f);
            Vector3 q = { p.x + cosf(ang) * 0.42f, bob + 0.06f * sinf(a * 2.0f + (float)k), p.z + sinf(ang) * 0.42f };
            DrawSphereEx(q, 0.045f, 3, 4, fogged(gold, p, eye));
        }
        DrawCylinder((Vector3){ p.x, bob, p.z }, 0.0f, 0.24f, 0.3f, 4, fogged(gold, p, eye));
        DrawCylinder((Vector3){ p.x, bob - 0.3f, p.z }, 0.24f, 0.0f, 0.3f, 4, fogged(c, p, eye));
        return;
    }
    DrawCylinder(p, 0.05f, 0.12f, beam, 5, ColorAlpha(c, 0.15f));
    DrawCylinder((Vector3){ p.x, bob, p.z }, 0.0f, 0.18f, 0.22f, 4, fogged(c, p, eye));
    DrawCylinder((Vector3){ p.x, bob - 0.22f, p.z }, 0.18f, 0.0f, 0.22f, 4, fogged(c, p, eye));
}

/* Ground fan showing where Hex Slam hit, fading over the cast animation. */
static void draw_cone(Vector3 origin, float yaw, float reach, float half_angle, float strength)
{
    const int segments = 12;
    Color c = ColorAlpha(COLOR_GLOW, 0.35f * strength);
    Vector3 o = { origin.x, origin.y + 0.08f, origin.z };
    for (int i = 0; i < segments; ++i) {
        float a0 = yaw - half_angle + (2.0f * half_angle) * (float)i / (float)segments;
        float a1 = yaw - half_angle + (2.0f * half_angle) * (float)(i + 1) / (float)segments;
        Vector3 v0 = { o.x + sinf(a0) * reach, o.y, o.z + cosf(a0) * reach };
        Vector3 v1 = { o.x + sinf(a1) * reach, o.y, o.z + cosf(a1) * reach };
        DrawTriangle3D(o, v0, v1, c);  /* both windings: visible from above either way */
        DrawTriangle3D(o, v1, v0, c);
    }
}

/* The light in the staff's crystal, brighter while casting. */
static void draw_staff_glow(Vector3 tip, float time, float cast, Color light)
{
    float pulse = 0.8f + 0.2f * sinf(time * 3.0f) + 0.8f * cast;   /* cosmetic only: wall clock is fine here */
    DrawSphereEx(tip, 0.05f * pulse, 6, 8, ColorAlpha(light, 0.5f));
    DrawSphereEx(tip, 0.12f * pulse, 6, 8, ColorAlpha(light, 0.12f));
}

/* Stand-in when assets/character is missing. */
static void draw_mage(Vector3 p, float yaw, float time, float cast)
{
    Vector3 fwd   = { sinf(yaw), 0.0f, cosf(yaw) };
    Vector3 right = { -cosf(yaw), 0.0f, sinf(yaw) };

    DrawCylinder(p, 0.18f, 0.42f, 1.25f, 7, COLOR_ROBE);                                  /* robe */
    DrawSphereEx((Vector3){ p.x, p.y + 1.42f, p.z }, 0.2f, 4, 7, COLOR_SKIN);             /* head */
    DrawCylinder((Vector3){ p.x, p.y + 1.52f, p.z }, 0.42f, 0.42f, 0.04f, 8, COLOR_HAT);  /* brim */
    DrawCylinder((Vector3){ p.x, p.y + 1.55f, p.z }, 0.0f, 0.22f, 0.6f, 6, COLOR_HAT);    /* hat  */

    Vector3 hand = Vector3Add(p, Vector3Add(Vector3Scale(right, 0.45f), Vector3Scale(fwd, 0.15f)));
    /* while casting the staff leans forward, towards the aim */
    Vector3 staff_top = Vector3Add((Vector3){ hand.x, p.y + 1.9f, hand.z }, Vector3Scale(fwd, 0.5f * cast));
    DrawCylinderEx((Vector3){ hand.x, p.y, hand.z }, staff_top, 0.035f, 0.03f, 5, COLOR_STAFF);

    draw_staff_glow(staff_top, time, cast, COLOR_GLOW);
}

/* Will-o'-the-wisps drifting around the player. Cosmetic only. */
static void draw_wisps(Vector3 around, Vector3 eye, float time)
{
    for (int i = 0; i < 12; ++i) {
        float a = time * 0.15f + i * 0.52f;
        float r = 9.0f + 7.0f * sinf(i * 1.7f);
        Vector3 p = { around.x + cosf(a) * r, around.y + 1.5f + 0.6f * sinf(time + i), around.z + sinf(a) * r };
        DrawSphereEx(p, 0.07f, 2, 4, fogged(ColorAlpha(COLOR_GLOW, 0.7f), p, eye));
    }
}

/* -------------------------------------------------------------------- HUD */

#define MIRROR_MOB_RANGE 45.0f   /* metres: a creature's skin costs the CPU as much here as in the scene */

/* The river's mirror image: sky, forest, creatures and the mages drawn again
 * from below the water plane, before the scene itself. The mages keep the pose
 * of the frame before. Particles, loot and spell shapes stay out; they are
 * small, short-lived and would cost a second simulation of the vfx. */
static void draw_reflection(Renderer *r, const SimState *prev, const SimState *curr, float t,
                            Camera3D cam, Vector3 player_pos, float player_yaw, float time, const Daylight *light)
{
    Camera3D m = world_render_begin_reflection(r->world, cam);
    sky_draw(r->sky, m, light);
    world_render_draw_reflection(r->world, curr->world_seed, m);
    PrevCursor cursor = { prev, 0 };
    for (u32 i = 0; i < curr->entity_count; ++i) {
        const Entity *e = &curr->entities[i];
        const Entity *before = find_prev(&cursor, e->id);
        if (e->kind == ENTITY_MOB || e->kind == ENTITY_CORPSE) {
            if (Vector3Distance(entity_pos(before, e, t), cam.position) > MIRROR_MOB_RANGE) continue;
            if (e->mob_kind == MOB_WATER_SNAKE) world_render_set_detail(r->world, 1.0f, 0.0f);
            else world_render_set_detail(r->world, 0.72f, 0.45f);
            mob_render_draw(r->mobs, NULL, before, e, t, WHITE, time);
        } else if (e->kind == ENTITY_PLAYER) {
            world_render_set_detail(r->world, 0.72f, 0.40f);
            if (e->seat != curr->active_player) {
                Vector3 pos = entity_pos(before, e, t);
                if (r->companions[e->seat] && Vector3Distance(pos, cam.position) <= MIRROR_MOB_RANGE)
                    mage_render_redraw(r->companions[e->seat], pos, lerp_angle(before ? before->yaw : e->yaw, e->yaw, t), WHITE);
            } else if (!r->mage) draw_mage(player_pos, player_yaw, time, 0.0f);
            else if (r->mage_posed) mage_render_redraw(r->mage, player_pos, player_yaw, WHITE);
        }
    }
    world_render_draw_glow(r->world, m);
    world_render_end_reflection(r->world);
}

/* Damage numbers float up from recent hits. Purely derived from sim events. */
static void draw_damage_numbers(const SimState *s, Camera3D cam, float t)
{
    const u32 show_ticks = 45;
    u32 first = s->event_count > SIM_MAX_EVENTS ? s->event_count - SIM_MAX_EVENTS : 0;
    for (u32 i = first; i < s->event_count; ++i) {
        const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
        if (ev->type == SIM_EVENT_GOLD) {
            float age = (float)(s->tick - ev->tick) + t;
            if (age > (float)show_ticks) continue;
            float k = age / (float)show_ticks;
            Vector3 world = { fx_to_float(ev->pos.x), 1.4f + k * 1.0f, fx_to_float(ev->pos.z) };
            if (Vector3DotProduct(Vector3Subtract(world, cam.position), Vector3Subtract(cam.target, cam.position)) <= 0.0f) continue;
            Vector2 sp = GetWorldToScreen(world, cam);
            const char *txt = TextFormat("+%d gold", ev->amount);
            ui_label(txt, (int)sp.x - ui_label_width(txt, 16) / 2, (int)sp.y, 16, ColorAlpha(UI_GOLD, 1.0f - k));
            continue;
        }
        if (ev->type != SIM_EVENT_DAMAGE) continue;
        bool crit = (ev->flags & SIM_EVENT_FLAG_CRIT) != 0;
        float life = crit ? 60.0f : (float)show_ticks;
        float age = (float)(s->tick - ev->tick) + t;
        if (age > life) continue;

        /* Each number pops in big and settles (crits overshoot hard and
         * shiver), rises on an ease-out and drifts to its own side so a
         * burst of hits fans out instead of piling up. */
        float k = age / life;
        float rise = 1.0f - (1.0f - k) * (1.0f - k);
        u32 h = (ev->tick * 2654435761u) ^ (i * 40503u);
        float side = (float)((h >> 9) & 0xFF) / 127.5f - 1.0f;
        Vector3 world = { fx_to_float(ev->pos.x), fx_to_float(ev->pos.y) + 2.0f + rise * 1.1f, fx_to_float(ev->pos.z) };
        if (Vector3DotProduct(Vector3Subtract(world, cam.position),
                              Vector3Subtract(cam.target, cam.position)) <= 0.0f) continue;  /* behind camera */
        Vector2 sp = GetWorldToScreen(world, cam);
        /* the type's colour, and a hint at how it went down: "resisted"
         * numbers are small and grey, weaknesses big */
        bool resisted = (ev->flags & SIM_EVENT_FLAG_RESISTED) != 0, weak = (ev->flags & SIM_EVENT_FLAG_WEAK) != 0;
        const char *txt = TextFormat(crit ? "%d!" : weak ? "%d+" : "%d", ev->amount);
        float base = crit ? 32.0f : weak ? 24.0f : resisted ? 16.0f : 20.0f;
        float pop = (crit ? 1.3f : weak ? 0.6f : 0.4f) * expf(-age * (crit ? 0.32f : 0.5f));
        int size = (int)(base * (1.0f + pop));
        float x = sp.x + side * 46.0f * rise;
        if (crit && age < 12.0f) x += sinf(age * 2.7f) * 4.0f * (1.0f - age / 12.0f);
        DamageType type = sim_event_damage_type(ev->flags);
        Color c = type == DAMAGE_PHYSICAL ? COLOR_DAMAGE : ColorLerp(COLOR_DAMAGE, damage_type_color(type), 0.7f);
        if (crit) c = age < 3.0f ? WHITE : COLOR_CRIT;   /* a white-hot frame, then gold */
        if (resisted) c = ColorLerp(c, GRAY, 0.6f);
        if (ev->flags & SIM_EVENT_FLAG_PLAYER) c = COLOR_HURT;
        float alpha = k < 0.65f ? 1.0f : 1.0f - (k - 0.65f) / 0.35f;
        int tx = (int)x - ui_label_width(txt, size) / 2, ty = (int)sp.y - size / 2;
        int o = size >= 30 ? 2 : 1;   /* a dark rim keeps it readable on bright sparks */
        Color rim = ColorAlpha(BLACK, 0.7f * alpha);
        ui_label(txt, tx - o, ty, size, rim); ui_label(txt, tx + o, ty, size, rim);
        ui_label(txt, tx, ty - o, size, rim); ui_label(txt, tx, ty + o + 1, size, rim);
        ui_label(txt, tx, ty, size, ColorAlpha(c, alpha));
    }
}

/* What a crypt nearby (or the dungeon the mage is in) asks of the player,
 * centred low on the screen. Read from the sim, never written. */
static const char *site_hint(const SimState *s)
{
    if (s->dungeon.active)
        return s->dungeon.map.cave ? (s->dungeon.boss_dead ? "Step into the portal to return, or walk back to the daylight"
                                                          : "Something large breathes in the deepest cavern") :
               s->dungeon.boss_dead ? "Step into the portal to return, or take the stairs" :
               s->dungeon.final_crypt ? "Somewhere below, the Hollow King waits" : "Somewhere below, the Crypt Lord waits";
    const Entity *p = sim_player(s);
    i32 pcx = world_site_cell(p->pos.x), pcz = world_site_cell(p->pos.z);
    for (i32 cz = pcz - 1; cz <= pcz + 1; ++cz) {
        for (i32 cx = pcx - 1; cx <= pcx + 1; ++cx) {
            Site site = world_site(s->world_seed, cx, cz);
            if (!site_has_depths(&site) || v3fx_length_xz(v3fx_sub(p->pos, v3fx(site.x, 0, site.z))) > FX_INT(22)) continue;
            const SiteRecord *r = sim_site_record(s, cx, cz);
            if (site.kind == SITE_CAVE)
                return r && (r->flags & SITE_FLAG_CLEARED) ? "The cave is empty now. Rock has come down inside"
                                                          : "A cave. Cold air comes out of the dark. Walk in to explore it";
            if (r && (r->flags & SITE_FLAG_CLEARED)) return "The crypt lies sealed and silent";
            if (sim_crypt_guarded(s, &site)) return "A crypt. Its guardians bar the way";
            return "The crypt stands open. Step onto the stairs to descend";
        }
    }
    /* inside a village or town: its name */
    for (i32 cz = pcz - 1; cz <= pcz + 1; ++cz) {
        for (i32 cx = pcx - 1; cx <= pcx + 1; ++cx) {
            Site site = world_site(s->world_seed, cx, cz);
            if (!site_is_settlement(&site) || v3fx_length_xz(v3fx_sub(p->pos, v3fx(site.x, 0, site.z))) > site.radius) continue;
            static char line[96];
            char name[40];
            world_settlement_name(&site, name, sizeof name);
            bool deserted = world_settlement_deserted(&site);
            snprintf(line, sizeof line, site.kind == SITE_TOWN ? (deserted ? "%s, a town of the dead" : "The town of %s")
                                                              : (deserted ? "%s, deserted" : "The village of %s"), name);
            return line;
        }
    }
    return NULL;
}

/* A crypt's door: a red seal while its guardians stand, a pale light once
 * the way down is open, nothing when it is cleared. */
static void draw_crypt_doors(const SimState *s, Vector3 eye, float time)
{
    const Entity *p = sim_player(s);
    i32 pcx = world_site_cell(p->pos.x), pcz = world_site_cell(p->pos.z);
    for (i32 cz = pcz - 1; cz <= pcz + 1; ++cz) {
        for (i32 cx = pcx - 1; cx <= pcx + 1; ++cx) {
            Site site = world_site(s->world_seed, cx, cz);
            if (site.kind != SITE_CRYPT) continue;
            const SiteRecord *r = sim_site_record(s, cx, cz);
            if (r && (r->flags & SITE_FLAG_CLEARED)) continue;
            Vec3fx st = world_crypt_stairs(&site);
            Vector3 at = { fx_to_float(st.x), 0.0f, fx_to_float(st.z) };
            at.y = world_render_land(s->world_seed, at.x, at.z);
            if (Vector3Distance(at, eye) > FOG_END) continue;
            bool sealed = !r || sim_crypt_guarded(s, &site);
            Color c = sealed ? COLOR_WARN : COLOR_GLOW;
            float pulse = 0.75f + 0.25f * sinf(time * (sealed ? 5.0f : 2.0f));
            BeginBlendMode(BLEND_ADDITIVE);
            DrawCylinder(at, 1.1f, sealed ? 1.1f : 0.5f, sealed ? 0.06f : 2.6f, 12, ColorAlpha(c, (sealed ? 0.35f : 0.18f) * pulse));
            DrawSphereEx((Vector3){ at.x, at.y + 0.6f, at.z }, 0.25f * pulse, 4, 6, ColorAlpha(c, 0.5f));
            EndBlendMode();
        }
    }
}

/* Whether a hunting ground fits its cell takes many looks at the land, and
 * the answer never changes: the cells around the mage are remembered. */
static WorldEncounter hunting_ground(u64 seed, i32 cx, i32 cz)
{
    enum { SIDE = 8 };
    typedef struct { bool known; u64 seed; i32 cx, cz; WorldEncounter ground; } Entry;
    static Entry cache[SIDE][SIDE];
    Entry *e = &cache[cz & (SIDE - 1)][cx & (SIDE - 1)];
    if (!e->known || e->seed != seed || e->cx != cx || e->cz != cz)
        *e = (Entry){ true, seed, cx, cz, world_encounter(seed, cx, cz) };
    return e->ground;
}

/* Seeded hunting grounds are visible before they wake: a trodden ring and a
 * bone totem, red for an elite, amber for a pack, green once cleared. */
static void draw_hunting_grounds(const SimState *s, Vector3 eye, float time)
{
    const Entity *p = sim_player(s);
    i32 pcx = world_encounter_coord(p->pos.x), pcz = world_encounter_coord(p->pos.z);
    for (i32 cz = pcz - 2; cz <= pcz + 2; ++cz) {
        for (i32 cx = pcx - 2; cx <= pcx + 2; ++cx) {
            WorldEncounter w = hunting_ground(s->world_seed, cx, cz);
            if (w.kind == WORLD_ENCOUNTER_NONE || w.kind == WORLD_ENCOUNTER_PUZZLE) continue;
            Vector3 at = { fx_to_float(w.x), 0.0f, fx_to_float(w.z) };
            at.y = world_render_land(s->world_seed, at.x, at.z);
            if (Vector3Distance(at, eye) > FOG_END) continue;
            u8 state = sim_encounter_state(s, cx, cz);
            Color c = state == ENCOUNTER_STATE_CLEARED ? COLOR_GLOW :
                      w.kind == WORLD_ENCOUNTER_ELITE ? COLOR_WARN : UI_GOLD;
            float pulse = 0.7f + 0.3f * sinf(time * 2.5f + (float)(cx + cz));
            float alpha = state == ENCOUNTER_STATE_CLEARED ? 0.12f : state == ENCOUNTER_STATE_ACTIVE ? 0.42f : 0.22f;
            vfx_ground_ring(s->world_seed, at, fx_to_float(w.radius), 0.14f, ColorAlpha(c, alpha * pulse));
            Color stone = daylit((Color){ 74, 68, 58, 255 }, at, eye);
            DrawCylinder(at, 0.22f, 0.32f, 1.1f, 5, stone);
            DrawSphereEx((Vector3){ at.x, at.y + 1.25f, at.z }, 0.18f * pulse, 4, 6, ColorAlpha(c, 0.65f));
            if (state == ENCOUNTER_STATE_ACTIVE)
                vfx_ground_ring(s->world_seed, at, 1.4f + 0.2f * pulse, 0.08f, ColorAlpha(c, 0.5f));
        }
    }
}

static void draw_camp_graves(const SimState *s, Vector3 eye)
{
    if (s->dungeon.active) return;
    const PlayerState *ps = &s->player;
    u32 marks = ps->grounds_cleared + ps->crypt_lords_slain;
    if (ps->campaign_won) marks += 2;
    if (!marks) return;
    for (u32 i = 0; i < marks && i < 12; ++i) {
        float a = 0.7f + (float)i * 0.85f;
        float r = 5.5f + (float)(i % 4) * 1.4f;
        Vector3 at = { sinf(a) * r, 0, cosf(a) * r };
        at.y = world_render_land(s->world_seed, at.x, at.z);
        if (Vector3Distance(at, eye) > FOG_END) continue;
        bool tall = i % 3 == 0;
        Color stone = daylit((Color){ 96, 90, 82, 255 }, at, eye);
        if (tall) DrawCubeV(Vector3Add(at, (Vector3){ 0, 0.65f, 0 }), (Vector3){ 0.32f, 1.3f, 0.18f }, stone);
        else DrawCubeV(Vector3Add(at, (Vector3){ 0, 0.28f, 0 }), (Vector3){ 0.42f, 0.55f, 0.22f }, stone);
        if (ps->campaign_won && i == 0)
            DrawSphereEx(Vector3Add(at, (Vector3){ 0, 1.45f, 0 }), 0.10f, 4, 6, fogged(COLOR_CRIT, at, eye));
    }
}

static const char *bounty_label(BountyKind kind)
{
    switch (kind) {
    case BOUNTY_ELITE: return "Destroy the elite pack";
    case BOUNTY_CRYPT: return "Slay the Crypt Lord";
    case BOUNTY_DESCEND: return "Descend the marked crypt";
    case BOUNTY_CORRUPTION: return "Kill corrupted foe";
    default: return "";
    }
}

/* Dark Souls 3 style boss bar across the lower screen when engaging a Lord. */
static bool draw_boss_bar(const SimState *s, int sw, int sh)
{
    static u32 tracked_id = 0;
    static float trail_ratio = 1.0f;

    const Entity *player = sim_player(s);
    const Entity *boss = NULL;
    fx best_dist = FX_INT(36);
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || e->health <= 0 || (e->flags & ENTITY_FLAG_REMOVE)) continue;
        if (!mob_def((MobKind)e->mob_kind)->boss) continue;
        /* Keep the Drowned Wyrm silent until the player provokes it. */
        if (e->mob_kind == MOB_WATER_SNAKE && e->target_id == 0 && e->health >= e->max_health) continue;
        fx d = v3fx_length_xz(v3fx_sub(e->pos, player->pos));
        if (d <= best_dist || (s->dungeon.active && !boss)) {
            best_dist = d;
            boss = e;
        }
    }
    if (!boss || boss->max_health <= 0) { tracked_id = 0; return false; }

    float ratio = Clamp((float)boss->health / (float)boss->max_health, 0.0f, 1.0f);
    if (boss->id != tracked_id) { tracked_id = boss->id; trail_ratio = ratio; }
    else if (trail_ratio > ratio) trail_ratio = fmaxf(ratio, trail_ratio - GetFrameTime() * 0.45f);
    else trail_ratio = ratio;

    bool king = boss->mob_kind == MOB_HOLLOW_KING;
    bool snake = boss->mob_kind == MOB_WATER_SNAKE;
    const char *title = snake
        ? (boss->boss_phase >= 1 ? "DROWNED WYRM, ABYSSAL MAW" : "DROWNED WYRM")
        : king
        ? (boss->boss_phase >= 2 ? "HOLLOW KING, LORD OF CINDER"
         : boss->boss_phase == 1 ? "HOLLOW KING, UNBOUND"
                                 : "HOLLOW KING")
        : boss->mob_kind != MOB_CRYPT_LORD ? ladder_boss_title(boss)
        : (boss->boss_phase >= 1 ? "CRYPT LORD, REKINDLED" : "CRYPT LORD");

    int bar_w = PG_MIN(sw - 220, 660);
    int bar_h = 14;
    int bx = (sw - bar_w) / 2;
    int by = sh - 72 * ui_scale() - 22;

    int tw = ui_label_width(title, 20);
    ui_label(title, sw / 2 - tw / 2 + 1, by - 25, 20, BLACK);
    ui_label(title, sw / 2 - tw / 2, by - 26, 20,
             (king && boss->boss_phase >= 2) ? COLOR_CRIT : (boss->boss_phase >= 1 ? COLOR_ORB : COLOR_HUD));

    DrawRectangle(bx - 3, by - 3, bar_w + 6, bar_h + 6, ColorAlpha((Color){ 10, 8, 12, 255 }, 0.9f));
    DrawRectangleLines(bx - 3, by - 3, bar_w + 6, bar_h + 6, (Color){ 120, 102, 74, 255 });
    DrawRectangle(bx, by, bar_w, bar_h, (Color){ 28, 14, 16, 255 });
    DrawRectangle(bx, by, (int)(bar_w * trail_ratio), bar_h, (Color){ 220, 180, 95, 255 });
    Color fill = (king && boss->boss_phase >= 2) ? (Color){ 235, 90, 35, 255 }
               : boss->boss_phase >= 1 ? (Color){ 175, 42, 78, 255 }
                                       : (Color){ 165, 28, 32, 255 };
    DrawRectangle(bx, by, (int)(bar_w * ratio), bar_h, fill);
    DrawRectangle(bx, by, (int)(bar_w * ratio), 4, ColorBrightness(fill, 0.25f));

    /* where its next phases wait */
    const BossTemper *temper = boss_temper((MobKind)boss->mob_kind);
    DrawRectangle(bx + bar_w * temper->phase_two / 100, by - 2, 2, bar_h + 4, ColorAlpha(COLOR_CRIT, 0.75f));
    if (temper->third_phase) DrawRectangle(bx + bar_w * temper->phase_three / 100, by - 2, 2, bar_h + 4, ColorAlpha(COLOR_CRIT, 0.75f));

    /* what it is up to: a name to remember a move by */
    static const char *move_name = "";
    static float move_shown = 0.0f;
    const bool busy = boss->ai_state == AI_WINDUP || boss->ai_state == AI_ACT;
    if (busy) { move_name = boss_move_def((BossMove)boss->boss_move)->name; move_shown = 1.0f; }
    else move_shown = fmaxf(0.0f, move_shown - GetFrameTime() * 1.6f);
    if (move_shown > 0.0f) {
        const int x = sw / 2 - ui_label_width(move_name, 18) / 2, y = by - 48;
        ui_label(move_name, x + 1, y + 1, 18, ColorAlpha(BLACK, move_shown));
        ui_label(move_name, x, y, 18, ColorAlpha(boss_colors((MobKind)boss->mob_kind).light, move_shown));
        const char *lesson = ladder_lesson(s, boss);
        if (lesson) {
            const int lx = sw / 2 - ui_label_width(lesson, 20) / 2;
            ui_label(lesson, lx + 1, y - 25, 20, BLACK);
            ui_label(lesson, lx, y - 26, 20, COLOR_HUD);
        }
    }

    const char *hp_txt = TextFormat("%d / %d", boss->health, boss->max_health);
    ui_label(hp_txt, bx + bar_w - ui_label_width(hp_txt, 14), by - 22, 14, COLOR_HUD_DIM);
    return true;
}

static void draw_aethran_preview(const UiArt *art, const HudInfo *hud, int x, int y, int s)
{
    const Color ink = (Color){ 92, 205, 157, 255 };
    int cx = x + 20 * s, cy = y + 22 * s;
    ui_text(art, "PREVIEW", x, y, 1, (Color){ 241, 199, 91, 255 });
    if (!hud->aethran_preview_valid) {
        ui_text(art, "VERIFY a formula with ENTER", x, y + 18 * s, 1, (Color){ 130, 130, 145, 255 });
        return;
    }
    if (!hud->aethran_preview_has_action) {
        ui_text(art, "CONDITION CHECK // no state change", x + 42 * s, y + 10 * s, 1,
                (Color){ 215, 244, 215, 255 });
        ui_text(art, TextFormat("cost %u energy // depth %u", hud->aethran_preview_cost, hud->aethran_preview_depth),
                x + 42 * s, y + 27 * s, 1, (Color){ 145, 190, 167, 255 });
        return;
    }
    DrawCircle(cx, cy, (float)(12 * s), ColorAlpha(ink, 0.18f));
    DrawCircleLines(cx, cy, (float)(12 * s), ink);
    switch (hud->aethran_preview_shape) {
    case SPELL_SHAPE_PROJECTILE:
        DrawLineEx((Vector2){ (float)(cx - 8 * s), (float)(cy + 7 * s) },
                   (Vector2){ (float)(cx + 8 * s), (float)(cy - 7 * s) }, (float)(2 * s), ink);
        break;
    case SPELL_SHAPE_CONE:
        DrawTriangle((Vector2){ (float)(cx - 8 * s), (float)(cy - 8 * s) },
                     (Vector2){ (float)(cx - 8 * s), (float)(cy + 8 * s) },
                   (Vector2){ (float)(cx + 9 * s), (float)cy }, ink);
        break;
    case SPELL_SHAPE_STRIKE:
        DrawLineEx((Vector2){ (float)cx, (float)(cy - 9 * s) },
                   (Vector2){ (float)cx, (float)(cy + 9 * s) }, (float)(2 * s), ink);
        DrawLineEx((Vector2){ (float)(cx - 9 * s), (float)cy },
                   (Vector2){ (float)(cx + 9 * s), (float)cy }, (float)(2 * s), ink);
        break;
    case SPELL_SHAPE_SUMMON:
        DrawCircle(cx, cy - 3 * s, (float)(5 * s), ink);
        DrawRectangle(cx - 7 * s, cy + 3 * s, 14 * s, 7 * s, ink);
        break;
    case SPELL_SHAPE_CORPSE:
        DrawCircleLines(cx, cy, (float)(7 * s), ink);
        DrawLineEx((Vector2){ (float)(cx - 8 * s), (float)(cy - 8 * s) },
                   (Vector2){ (float)(cx + 8 * s), (float)(cy + 8 * s) }, (float)(2 * s), ink);
        break;
    default:
        break;
    }
    static const char *const names[SPELL_SHAPE_COUNT] = { "Bolt", "Cone", "Strike", "Minion", "Burst" };
    const char *guard = hud->aethran_preview_guarded ? "when condition is true" : "always executes";
    ui_text(art, TextFormat("%s // %s", names[hud->aethran_preview_shape], guard), x + 42 * s, y + 10 * s, 1,
            (Color){ 215, 244, 215, 255 });
    ui_text(art, TextFormat("cost %u energy // depth %u", hud->aethran_preview_cost, hud->aethran_preview_depth),
            x + 42 * s, y + 27 * s, 1, (Color){ 145, 190, 167, 255 });
}

static void draw_aethran_panel(const UiArt *art, const HudInfo *hud)
{
    int s = ui_scale(), sw = GetScreenWidth(), sh = GetScreenHeight();
    int w = 590 * s, h = 330 * s, x = (sw - w) / 2, y = (sh - h) / 2;
    DrawRectangle(x, y, w, h, (Color){ 20, 18, 24, 248 });
    ui_npatch(art, UI_PANEL, 20, (Rectangle){ (float)x, (float)y, (float)w, (float)h });
    ui_blit(art, UI_AETHRAN_FOCUS, x + 20 * s, y + 16 * s);
    const char *title = "AETHRAN / FORMULA DESK";
    ui_text(art, title, x + 58 * s, y + 14 * s, 2, (Color){ 215, 244, 215, 255 });
    ui_text(art, "INSCRIBE  /  VERIFY  /  RELEASE", x + 60 * s, y + 36 * s, 1, (Color){ 145, 190, 167, 255 });
    ui_text(art, "E", x + w - 36 * s, y + 18 * s, 1, (Color){ 241, 199, 91, 255 });
    ui_text(art, "CLOSE", x + w - 58 * s, y + 34 * s, 1, (Color){ 145, 135, 125, 255 });

    int lx = x + 18 * s, ly = y + 62 * s, lw = 352 * s;
    ui_text(art, "INSCRIPTION", lx, ly, 1, (Color){ 241, 199, 91, 255 });
    ui_text(art, "hybrid glyph + transliteration", lx + 92 * s, ly, 1, (Color){ 130, 130, 145, 255 });
    ui_npatch(art, UI_FIELD_FOCUS, 6, (Rectangle){ (float)lx, (float)(ly + 18 * s), (float)lw, (float)(108 * s) });
    int ring_cx = lx + 176 * s, ring_cy = ly + 72 * s;
    ui_blit_rotated(art, UI_AETHRAN_RING_OUTER, ring_cx, ring_cy, s,
                   hud->aethran_ring_outer * 90.0f + hud->aethran_ring_middle * 8.0f + hud->aethran_ring_inner * 15.0f);
    ui_blit_rotated(art, UI_AETHRAN_RING_MIDDLE, ring_cx, ring_cy, s,
                   hud->aethran_ring_middle * 90.0f + hud->aethran_ring_inner * 22.5f);
    ui_blit_rotated(art, UI_AETHRAN_RING_INNER, ring_cx, ring_cy, s, hud->aethran_ring_inner * 90.0f);
    ui_blit(art, UI_AETHRAN_ESSENCE, ring_cx - 16 * s, ring_cy - 16 * s);
    static const char *const essence_names[] = { "IRON", "GRAVE", "STORM", "EMBER", "RIME" };
    ui_text(art, TextFormat("ESSENCE  %s", essence_names[hud->aethran_essence]), lx + 12 * s, ly + 120 * s, 1,
            (Color){ 241, 199, 91, 255 });
    ui_text(art, "wheel/click ring: rotate  //  click core: change essence", lx + 12 * s, ly + 134 * s, 1,
            (Color){ 145, 190, 167, 255 });
    ui_text(art, "F10  RELEASE", lx, ly + 151 * s, 1, (Color){ 241, 199, 91, 255 });
    ui_text(art, "ENTER  VERIFY", lx + 104 * s, ly + 151 * s, 1, (Color){ 174, 206, 186, 255 });
    ui_text(art, "keys 1-5: forms", lx + 212 * s, ly + 151 * s, 1, (Color){ 145, 145, 150, 255 });

    int rx = x + 386 * s, rw = 186 * s, ry = y + 62 * s;
    ui_npatch(art, UI_FIELD_NORMAL, 6, (Rectangle){ (float)rx, (float)ry, (float)rw, (float)(162 * s) });
    ui_text(art, "LEXICON", rx + 12 * s, ry + 10 * s, 1, (Color){ 241, 199, 91, 255 });
    ui_text(art, "NARA", rx + 12 * s, ry + 34 * s, 1, (Color){ 215, 244, 215, 255 });
    ui_text(art, "life essence", rx + 70 * s, ry + 34 * s, 1, (Color){ 145, 145, 150, 255 });
    ui_text(art, "NARA_MAX", rx + 12 * s, ry + 52 * s, 1, (Color){ 215, 244, 215, 255 });
    ui_text(art, "upper bound", rx + 70 * s, ry + 52 * s, 1, (Color){ 145, 145, 150, 255 });
    ui_text(art, "KOR", rx + 12 * s, ry + 70 * s, 1, (Color){ 215, 244, 215, 255 });
    ui_text(art, "currency", rx + 70 * s, ry + 70 * s, 1, (Color){ 145, 145, 150, 255 });
    ui_text(art, "VRA", rx + 12 * s, ry + 94 * s, 1, (Color){ 241, 199, 91, 255 });
    ui_text(art, "transform", rx + 70 * s, ry + 94 * s, 1, (Color){ 145, 145, 150, 255 });
    ui_text(art, "KAEL", rx + 12 * s, ry + 112 * s, 1, (Color){ 241, 199, 91, 255 });
    ui_text(art, "condition", rx + 70 * s, ry + 112 * s, 1, (Color){ 145, 145, 150, 255 });
    ui_text(art, "VAER", rx + 12 * s, ry + 130 * s, 1, (Color){ 241, 199, 91, 255 });
    ui_text(art, "result", rx + 70 * s, ry + 130 * s, 1, (Color){ 145, 145, 150, 255 });

    ui_text(art, "STATUS", lx, y + 222 * s, 1, (Color){ 241, 199, 91, 255 });
    ui_text(art, hud->aethran_feedback[0] ? hud->aethran_feedback : "Awaiting verification...",
            lx + 58 * s, y + 222 * s, 1, hud->aethran_feedback[0] ? (Color){ 215, 244, 215, 255 } : (Color){ 145, 145, 150, 255 });
    ui_text(art, TextFormat("ENERGY  %u / 100", (unsigned)hud->aethran_energy), lx, y + 246 * s, 1, (Color){ 215, 244, 215, 255 });
    DrawRectangle(lx + 104 * s, y + 249 * s, 190 * s, 6 * s, (Color){ 50, 45, 54, 255 });
    DrawRectangle(lx + 104 * s, y + 249 * s, (int)(190.0f * PG_CLAMP(hud->aethran_energy, 0u, 100u) / 100.0f) * s, 6 * s, (Color){ 92, 205, 157, 255 });
    ui_blit(art, UI_AETHRAN_GLYPH, lx + 310 * s, y + 238 * s);
    ui_text(art, "BUILD A SPELL", rx, y + 234 * s, 1, (Color){ 241, 199, 91, 255 });
    static const char *const forms[] = { "RAK", "VOR", "THYR", "NETH", "MOR" };
    for (int i = 0; i < 5; ++i) {
        int bx = rx + i * 36 * s, by = y + 250 * s;
        bool selected = i == hud->aethran_builder_shape;
        DrawRectangle(bx, by, 33 * s, 18 * s, selected ? (Color){ 92, 205, 157, 255 } : (Color){ 50, 45, 54, 255 });
        ui_text(art, forms[i], bx + 5 * s, by + 3 * s, 1,
                selected ? (Color){ 20, 18, 24, 255 } : (Color){ 174, 206, 186, 255 });
    }
    DrawRectangle(rx, y + 274 * s, rw, 18 * s,
                  hud->aethran_builder_guarded ? (Color){ 92, 65, 110, 255 } : (Color){ 50, 45, 54, 255 });
    ui_text(art, hud->aethran_builder_guarded ? "GUARD: HEALTH + GOLD" : "GUARD: ALWAYS",
            rx + 7 * s, y + 277 * s, 1, (Color){ 215, 244, 215, 255 });
    for (u32 i = 0; i < hud->aethran_history_count && i < 2; ++i)
        ui_text(art, hud->aethran_history[i], rx, y + (298 + (int)i * 14) * s, 1,
                i == 0 ? (Color){ 184, 242, 162, 255 } : (Color){ 130, 125, 115, 255 });
    draw_aethran_preview(art, hud, lx, y + 274 * s, s);
}

/* The way to the next boss: a needle and the distance stay, the words come
 * when the goal changes. The bounty follows the same rule. */
static void draw_goal(const UiArt *art, const SimState *s, Camera3D cam)
{
    static Reveal objective_shown, bounty_shown;
    const PlayerState *ps = &s->player;
    const int u = ui_scale(), cx = GetScreenWidth() / 2;
    const Entity *p = sim_player(s);
    int y = 6 * u;
    float gx, gz;
    if (!ps->campaign_won && s->campaign_stage == CAMPAIGN_STAGE_CRYPT && ladder_way(s, &gx, &gz)) {
        const Vector3 ahead = Vector3Subtract(cam.target, cam.position);
        const float dx = gx - fx_to_float(p->pos.x), dz = gz - fx_to_float(p->pos.z);
        const char *far_text = TextFormat("%d m", (int)(sqrtf(dx * dx + dz * dz) + 0.5f));
        const int w = ui_text_width(art, far_text, 1) + 14 * u;
        ui_needle(cx - w / 2 + 5 * u, y + ui_text_height(art, 1) / 2, atan2f(dx, -dz) - atan2f(ahead.x, -ahead.z), COLOR_CRIT);
        ui_text_shadowed(art, far_text, cx - w / 2 + 14 * u, y, 1, COLOR_CRIT);
    }
    y += ui_line_height(art);
    const char *objective = ps->campaign_won ? NULL : s->campaign_stage == CAMPAIGN_STAGE_DROWNED_WYRM ? "SLAY THE DROWNED WYRM" : ladder_objective(s);
    char goal[128];
    snprintf(goal, sizeof goal, "%s", objective ? objective : "");
    float a = popup_reveal(&objective_shown, popup_hash(goal), 8.0f, REVEAL_AT_START);
    if (goal[0] && a > 0.0f) {
        ui_text_shadowed(art, goal, cx - ui_text_width(art, goal, 1) / 2, y, 1, ColorAlpha(COLOR_CRIT, a));
        y += ui_line_height(art);
    }
    a = popup_reveal(&bounty_shown, ps->bounty_kind == BOUNTY_NONE ? 0 : (u64)ps->bounty_kind << 62 ^ (u64)(u32)ps->bounty_x << 32 ^ (u32)ps->bounty_z, 6.0f, REVEAL_SILENT);
    if (ps->bounty_kind != BOUNTY_NONE && a > 0.0f) {
        const float dist = fx_to_float(v3fx_length_xz(v3fx_sub(p->pos, v3fx(ps->bounty_x, 0, ps->bounty_z))));
        const char *bounty = TextFormat("Bounty: %s (%d m)", bounty_label((BountyKind)ps->bounty_kind), (int)(dist + 0.5f));
        ui_text_shadowed(art, bounty, cx - ui_text_width(art, bounty, 1) / 2, y, 1, ColorAlpha(UI_GOLD, a));
    }
}

/* What the last casts add up to, over the crosshair while it lasts. */
static void draw_combo(const UiArt *art, const PlayerState *ps)
{
    const bool finisher = ps->cast_anim_ticks > 0 && ps->cast_combo == 3;
    char text[64] = "";
    Color c = COLOR_CRIT;
    if (ps->cast_anim_ticks > 0 && ps->cast_weave != SPELL_WEAVE_NONE)
        snprintf(text, sizeof text, "%s x%u", spell_weave_name((SpellWeave)ps->cast_weave), (unsigned)ps->weave_chain);
    else if (finisher) snprintf(text, sizeof text, "Finisher");
    else if (ps->combo_ticks_left > 0) { snprintf(text, sizeof text, "%u/3", (unsigned)ps->combo_step); c = COLOR_GLOW; }
    else if (ps->weave_ticks_left > 0 && ps->weave_chain >= 2) { snprintf(text, sizeof text, "x%u", (unsigned)ps->weave_chain); c = COLOR_GLOW; }
    if (text[0]) ui_text_shadowed(art, text, (GetScreenWidth() - ui_text_width(art, text, 1)) / 2, GetScreenHeight() / 2 - 34 * ui_scale(), 1, c);
}

/* For a few seconds after they change: gold and page scraps. Bloodrush while
 * it lasts, at column_x like the toasts. Returns the y where those begin. */
static int draw_run_stats(const UiArt *art, const PlayerState *ps, int y, int column_x)
{
    static Reveal gold_shown, page_shown;
    const int u = ui_scale(), x = 10 * u;
    float a = popup_reveal(&gold_shown, ps->gold, 4.0f, REVEAL_SILENT);
    if (a > 0.0f) ui_text_shadowed(art, ps->gold == UINT32_MAX ? "unlimited gold" : TextFormat("%u gold", (unsigned)ps->gold), x, y, 1, ColorAlpha(UI_GOLD, a));
    a = popup_reveal(&page_shown, (u64)ps->page_scraps << 32 | ps->pages_waiting, 5.0f, REVEAL_SILENT);
    ui_page_progress(art, ps, column_x > x ? column_x : x + 84 * u, y, a);
    y += ui_line_height(art) + 4 * u;
    if (ps->fury_stacks > 0) {
        ui_text_shadowed(art, "Bloodrush", column_x, y, 1, COLOR_CRIT);
        const int left = column_x + ui_text_width(art, "Bloodrush", 1) + 6 * u;
        for (u32 i = 0; i < TUNE_FURY_MAX_STACKS; ++i)
            DrawRectangle(left + (int)i * 9 * u, y + 4 * u, 7 * u, 3 * u, i < ps->fury_stacks ? COLOR_CRIT : COLOR_HUD_DIM);
        y += ui_line_height(art) + 2 * u;
    }
    return y;
}

/* F1: the keys, and what only a runner or a developer wants to know. */
static void draw_help(const UiArt *art, const Game *g, const HudInfo *hud)
{
    static const struct { const char *key, *what; } KEYS[] = {
        { "WASD", "move" }, { "Space", "jump" }, { "Shift", "sprint, twice: dash" },
        { "LMB", "Grave Bolt" }, { "RMB", "Hex Slam, chain three" }, { "1 2 3", "spells" },
        { "F", "altar, camp, puzzle" }, { "C  B", "character, crafting" }, { "M  J  G", "map, quests, book" },
        { "H", "show goals and gold" }, { "Esc  F1", "pause, this window" },
        { "F2  F3", "same seed, new seed" }, { "F5  F9", "save replay, watch it" }, { "F6 F7 F8", "AO, FXAA, mist" },
    };
    const SimState *s = &g->curr;
    const float seconds = (float)s->tick / (float)SIM_TICK_RATE;
    char facts[4][64];
    snprintf(facts[0], sizeof facts[0], "damage %u   dps %.1f", (unsigned)s->player.damage_dealt, seconds > 0.0f ? (float)s->player.damage_dealt / seconds : 0.0f);
    snprintf(facts[1], sizeof facts[1], "tick %u", (unsigned)s->tick);
    snprintf(facts[2], sizeof facts[2], "hash %016llx", (unsigned long long)sim_hash(s));
    if (g->mode == GAME_MODE_ONLINE && hud->coop) snprintf(facts[3], sizeof facts[3], "%d fps   lobby %s   %u ms", GetFPS(), hud->coop->code, (unsigned)hud->coop->ping_ms);
    else snprintf(facts[3], sizeof facts[3], "%d fps", GetFPS());

    const int u = ui_scale(), row = ui_text_height(art, 1) + u;
    const int keys = (int)ARRAY_COUNT(KEYS), n = (int)ARRAY_COUNT(facts);
    const int w = 180 * u, h = (keys + n) * row + 24 * u, x = GetScreenWidth() - w - 8 * u, top = 30 * u;
    ui_npatch(art, UI_TOOLTIP, 6, (Rectangle){ (float)x, (float)top, (float)w, (float)h });
    int y = top + 9 * u;
    for (int i = 0; i < keys; ++i, y += row) {
        ui_text(art, KEYS[i].key, x + 9 * u, y, 1, UI_GOLD);
        ui_text(art, KEYS[i].what, x + 62 * u, y, 1, COLOR_HUD);
    }
    y += 6 * u;
    for (int i = 0; i < n; ++i, y += row) ui_text(art, facts[i], x + 9 * u, y, 1, COLOR_HUD_DIM);
}

static void draw_hud(const Renderer *r, const Game *g, const HudInfo *hud, Camera3D cam, float t)
{
    const SimState *s = &g->curr;
    const PlayerState *ps = &s->player;
    const UiArt *art = &r->ui;
    const int u = ui_scale(), sw = GetScreenWidth(), sh = GetScreenHeight();

    if (hud->picture) { draw_boss_bar(s, sw, sh); return; }
    const bool covered = hud->show_character_panel || hud->show_altar || hud->show_craft || hud->show_aethran || hud->show_npc || hud->show_map || hud->show_journal;
    popup_frame(s, covered);
    hud_notices(s, hud->status_line);
    ui_npc_notices(s);
    elite_render_plates(s, cam);
    draw_damage_numbers(s, cam, t);

    int left_x = 10 * u, left_y = ui_health_bar(art, s, 12, 12) + 3 * u;
    if (g->mode == GAME_MODE_PLAYBACK) {
        const char *mode = game_playback_finished(g) ? "REPLAY END" : "REPLAY";
        ui_text_shadowed(art, mode, sw - 10 * u - ui_text_width(art, mode, 1), 8 * u, 1, COLOR_GLOW);
    }
    if (g->playback_desync) {
        const char *d = TextFormat("DESYNC at tick %u", g->playback_desync_tick);
        ui_text_shadowed(art, d, sw - 10 * u - ui_text_width(art, d, 1), 22 * u, 1, COLOR_WARN);
    }
    ui_action_bar(art, s);

    if (!covered) {
        const int choices_y = ui_choices(art, s);
        if (choices_y < left_y + 100 * u) left_x += UI_CHOICES_WIDTH * u;   /* the corner is full: what comes up goes beside it */
        ui_material_notices(art, s, choices_y);
        left_y = draw_run_stats(art, ps, left_y, left_x);
        if (g->quest_error[0]) {   /* somebody is writing quests: say what is wrong with the file */
            ui_text_shadowed(art, TextFormat("quests.txt: %s", g->quest_error), left_x, left_y, 1, COLOR_WARN);
            left_y += ui_line_height(art);
        }
        draw_goal(art, s, cam);
        draw_combo(art, ps);
        ui_crosshair(art);  /* spells fire where the camera looks */
        const bool boss_shown = draw_boss_bar(s, sw, sh);

        ui_village_words(art, s, cam, (float)GetTime());
        if (boss_shown) { }   /* his bar and his moves stand where the prompts would */
        else if (camp_npc_in_reach(s) >= 0) ui_npc_prompt(s);
        else if (sim_player_at_altar(s)) popup_prompt("Carve runes, forge spells", altar_glow_color(), 1.0f);
        else ui_village_prompt(s);   /* the notice board: villagers are not spoken to, they live among themselves */
        if (!boss_shown) ui_craft_prompt(s);

        static Reveal place_shown;   /* where the mage has come to, told once */
        const char *place = boss_shown ? NULL : site_hint(s);
        const float a = popup_reveal(&place_shown, place ? popup_hash(place) : 0, 5.0f, REVEAL_AT_START);
        if (place) popup_prompt(place, COLOR_HUD, a);
    }
    if (hud->show_help && !covered) draw_help(art, g, hud);
    if (g->mode == GAME_MODE_ONLINE) coop_ui_draw(hud->coop, &g->prev, s, t, cam);
    quest_ui_hud(art, s, cam, (QuestHud){ .top = 34 * u, .tracker = !covered && !hud->show_help, .words = !covered });
    if (!covered) popup_draw(art, left_x, left_y);
}

/* ------------------------------------------------------------------ frame */

Renderer *renderer_create(void)
{
    Renderer *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->world  = world_render_create(0);
    r->sky    = sky_create();
    r->mage   = mage_render_create();  /* NULL without assets: the placeholder mage is drawn */
    r->elder  = mage_render_create();
    r->mobs   = mob_render_create();
    r->vfx    = vfx_create();
    r->feel   = feel_create();
    r->map    = explore_map_create();
    r->shoulder = 1.0f;
    r->postfx = postfx_create();
    ui_art_load(&r->ui);
    if (!r->world || !r->postfx || !r->sky || !r->mobs || !r->vfx || !r->feel || !r->map) { renderer_destroy(r); return NULL; }
    Shader world_fog = world_render_fog_shader(r->world);
    Texture2D grit = world_render_grit_tex(r->world);
    altar_render_load(world_fog, grit);
    figure_render_setup(world_fog, grit, world_render_jobs(r->world));
    person_render_load(world_render_jobs(r->world));
    npc_render_load();
    villager_props_load(world_fog);
    workbench_load(world_fog);
    hazard_render_load(world_fog);
    puzzle_render_load(world_fog, grit);
    MageRenderer *mages[] = { r->mage, r->elder };
    for (int i = 0; i < 2; ++i) {
        if (!mages[i]) continue;
        mage_render_set_material(mages[i], world_fog, grit);
        mage_render_set_jobs(mages[i], world_render_jobs(r->world));
    }
    if (r->mobs) mob_render_set_material(r->mobs, world_fog, grit);
    mob_render_set_jobs(r->mobs, world_render_jobs(r->world));
    mob_render_set_feel(r->mobs, r->feel);
    return r;
}

void renderer_prepare(Renderer *r, bool voxels)
{
    if (!voxels) return;
    JobPool *jobs = world_render_jobs(r->world);
    if (!r->prepared) {
        r->prepared = true;
        world_render_prepare_voxels(r->world);
        mage_render_prepare_voxels(r->mage, (float)age_from_ticks(0).years);
        mage_render_prepare_voxels(r->elder, ELDER_AGE);
        altar_render_prepare(jobs);
        mob_render_prepare_voxels(r->mobs);
        puzzle_render_prepare(jobs);
    }
    const double until = GetTime() + 0.004;
    while (jobs && jobs_collect(jobs, 1) && GetTime() < until) {}
}

void renderer_destroy(Renderer *r)
{
    if (!r) return;
    JobPool *jobs = r->world ? world_render_jobs(r->world) : NULL;
    if (jobs) {   /* cuts still out read the models that go now */
        jobs_wait_idle(jobs);
        jobs_collect(jobs, JOBS_CAPACITY);
    }
    ui_art_unload(&r->ui);
    altar_render_unload();
    npc_render_unload();
    workbench_unload();
    hazard_render_unload();
    villager_render_unload();
    person_render_unload();
    puzzle_render_unload();
    postfx_destroy(r->postfx);
    sky_destroy(r->sky);
    mage_render_destroy(r->mage);
    mage_render_destroy(r->elder);
    mob_render_destroy(r->mobs);
    for (u32 i = 0; i < SIM_MAX_PLAYERS; ++i) mage_render_destroy(r->companions[i]);
    free(r->seat_view);
    vfx_destroy(r->vfx);
    feel_destroy(r->feel);
    explore_map_destroy(r->map);
    world_render_destroy(r->world);
    free(r);
}

float renderer_time_scale(const Renderer *r)
{
    return r ? feel_time_scale(r->feel) : 1.0f;
}

/* The active mage of s: the body, the staff's light, and the spell they are casting. */
static void draw_seat(Renderer *r, MageRenderer *body, const SimState *s, const Entity *before, float t, float time)
{
    const PlayerState *ps = &s->player;
    const Entity *e = sim_player(s);
    Vector3 pos = entity_pos(before, e, t);
    float yaw = lerp_angle(before ? before->yaw : e->yaw, e->yaw, t);
    SpellDef spell;
    spell_def_for_sim(s, (SpellId)ps->last_cast_spell, &spell);
    float cast = spell.cast_anim_ticks ? Clamp(((float)ps->cast_anim_ticks - t) / (float)spell.cast_anim_ticks, 0.0f, 1.0f) : 0.0f;

    if (body) {
        Vector3 tip = mage_render_draw(body, s, t, GetFrameTime(), pos, yaw, ground_of(s), WHITE);
        draw_staff_glow(tip, time, cast, mage_render_light(body));
    } else {
        draw_mage(pos, yaw, time, cast);
    }
    if (ps->mantle_ticks > 0) {
        float total = (float)PG_MAX(spell_def(SPELL_EMBER_MANTLE)->effect_ticks, 1u);
        vfx_mantle(r->vfx, pos, fx_to_float(ps->mantle_radius), ((float)ps->mantle_ticks - t) / total, time);
    }
    if (spell.shape == SPELL_SHAPE_CONE && cast > 0.0f) {
        float reach_mult = 1.0f;
        float half_angle = acosf(fx_to_float(spell.cone_cos));
        if (ps->cast_combo == 2) { reach_mult += 0.10f; half_angle = acosf(0.35f); }
        if (ps->cast_combo == 3) { reach_mult += 0.35f; half_angle = PI; }
        if (ps->cast_dash) { reach_mult += 0.40f; if (ps->cast_combo != 3) half_angle = acosf(0.25f); }
        if (ps->cast_weave == SPELL_WEAVE_GRAVEFIRE) reach_mult += 0.25f;
        float reach = fx_to_float(spell.range) * reach_mult + fx_to_float(e->radius);
        draw_cone(pos, angle_to_radians(e->yaw), reach, half_angle, cast);
    }
}

/* Every companion has a mage of their own, because cloth, stride and feet
 * carry over from frame to frame. */
static void draw_companion(Renderer *r, const SimState *s, const Entity *before, u32 seat, float t, float time)
{
    if (!r->seat_view) r->seat_view = malloc(sizeof *r->seat_view);
    if (!r->seat_view) return;
    if (r->mage && !r->companions[seat]) {
        r->companions[seat] = mage_render_create();
        if (r->companions[seat]) {
            mage_render_set_material(r->companions[seat], world_render_fog_shader(r->world), world_render_grit_tex(r->world));
            mage_render_set_jobs(r->companions[seat], world_render_jobs(r->world));
        }
    }
    *r->seat_view = *s;
    sim_select_player(r->seat_view, seat);
    draw_seat(r, r->companions[seat], r->seat_view, before, t, time);
}

static Vec3fx to_world(Vector3 v) { return v3fx((fx)(v.x * (float)FX_ONE), (fx)(v.y * (float)FX_ONE), (fx)(v.z * (float)FX_ONE)); }

/* How far the camera can go back from 'pivot' until a wall, a floor or a roof
 * is in its way, at most 'distance'. Looks a little below the eye too: a table
 * or a bench there would fill the lower half of the picture. */
static float room_behind(u64 seed, Vector3 pivot, Vector3 view, float distance)
{
    const float step = 0.1f, margin = 0.22f;   /* the near plane must not cut into the wall */
    if (!plots_near(seed, to_world(pivot).x, to_world(pivot).z, (fx)((distance + 1.0f) * (float)FX_ONE))) return distance;
    for (float d = step; d < distance + margin; d += step) {
        const Vector3 at = Vector3Subtract(pivot, Vector3Scale(view, d));
        if (plots_solid(seed, to_world(at)) || plots_solid(seed, to_world((Vector3){ at.x, at.y - 0.35f, at.z }))) return fmaxf(d - margin, 0.05f);
    }
    return distance;
}

UiCommand render_frame(Renderer *r, const Game *g, const HudInfo *hud)
{
    WorldRenderer *world = r->world;
    PostFx *postfx = r->postfx;
    world_render_set_voxels(world, hud->voxels);
    float t = game_interpolation_alpha(g);
    const SimState *prev = &g->prev;
    const SimState *curr = &g->curr;

    const Entity *pp = sim_player(prev);
    const Entity *pc = sim_player(curr);
    Vector3 player_pos = lerp_pos(pp->pos, pc->pos, t);
    float view_y = Lerp(fx_to_float(prev->player.view_y), fx_to_float(curr->player.view_y), t);
    float cam_yaw = lerp_angle(prev->camera_yaw, curr->camera_yaw, t);
    float cam_pitch = angle_to_radians(1) * ((float)prev->camera_pitch + (float)(curr->camera_pitch - prev->camera_pitch) * t);

    if (g->mode == GAME_MODE_ONLINE) {   /* the mouse is felt at once; the sim gets there a moment later */
        cam_yaw = angle_to_radians((Angle)(curr->camera_yaw + g->turn_ahead));
        cam_pitch = angle_to_radians(1) * (float)PG_CLAMP(curr->camera_pitch + g->tilt_ahead, TUNE_CAMERA_PITCH_MIN, TUNE_CAMERA_PITCH_MAX);
    }

    /* Over the shoulder, on the sim's aim ray (tuning.h): the pivot sits
     * beside the mage, the eye behind it along the view direction, so the
     * centre of the screen is exactly where spells go. The shoulder swap
     * glides instead of jumping. */
    float shoulder_goal = (float)curr->camera_shoulder;
    if (!curr->dungeon.active) {   /* a wall beside the mage, as the sim's aim sees it */
        const float side = fx_to_float(TUNE_CAMERA_SHOULDER) * shoulder_goal;
        const Vector3 neck = { player_pos.x, view_y + fx_to_float(TUNE_CAMERA_PIVOT_HEIGHT), player_pos.z };
        const float open = (float)plots_lean(curr->world_seed, to_world(neck), to_world((Vector3){ -cosf(cam_yaw) * side, 0.0f, sinf(cam_yaw) * side })) / 4.0f;
        shoulder_goal *= open;
        if (fabsf(r->shoulder) > open) r->shoulder = r->shoulder > 0.0f ? open : -open;   /* never through it */
    }
    r->shoulder += (shoulder_goal - r->shoulder) * fminf(1.0f, GetFrameTime() * 10.0f);
    Vector3 view = { sinf(cam_yaw) * cosf(cam_pitch), sinf(cam_pitch), cosf(cam_yaw) * cosf(cam_pitch) };
    Vector3 right = { -cosf(cam_yaw), 0.0f, sinf(cam_yaw) };
    Vector3 pivot = Vector3Add((Vector3){ player_pos.x, view_y + fx_to_float(TUNE_CAMERA_PIVOT_HEIGHT), player_pos.z },
                               Vector3Scale(right, fx_to_float(TUNE_CAMERA_SHOULDER) * r->shoulder));

    if (!curr->dungeon.active && plots_solid(curr->world_seed, to_world(pivot))) {   /* as the sim's aim does */
        pivot.x = player_pos.x;
        pivot.z = player_pos.z;
    }

    Camera3D cam = { 0 };
    cam.target = pivot;
    /* a hillside behind the mage pulls the camera in along the ray, which
     * keeps the crosshair true; lifting it would bend the ray */
    bool below = curr->dungeon.active != 0;
    float distance = fx_to_float(TUNE_CAMERA_DISTANCE);
    if (!below) distance = room_behind(curr->world_seed, pivot, view, distance);
    for (;;) {
        cam.position = Vector3Subtract(pivot, Vector3Scale(view, distance));
        if (distance <= 1.0f) break;
        if (below) {
            /* in the dungeon the rock pulls it in the same way */
            bool clear = cam.position.y >= fx_to_float(curr->dungeon.map.floor_y) + 0.4f;
            for (int k = 0; k < 4 && clear; ++k)
                clear = !dungeon_render_wall_at(&curr->dungeon, cam.position.x + (k & 1 ? 0.35f : -0.35f), cam.position.z + (k & 2 ? 0.35f : -0.35f));
            if (clear) break;
        } else {
            /* the whole ray, not only its end: a crag may stand between */
            bool clear = true;
            for (float d = distance; d > 1.0f && clear; d -= 0.6f) {
                Vector3 at = Vector3Subtract(pivot, Vector3Scale(view, d));
                clear = at.y >= world_render_land(curr->world_seed, at.x, at.z) + 0.4f;
            }
            if (clear) break;
        }
        distance -= 0.2f;
    }
    cam.up = (Vector3){ 0.0f, 1.0f, 0.0f };
    float dash = curr->player.dash_ticks_left > 0 ? (float)curr->player.dash_ticks_left / (float)TUNE_DASH_TICKS : 0.0f;
    cam.fovy = CAMERA_FOV + CAMERA_DASH_FOV * sinf(dash * PI);
    cam.projection = CAMERA_PERSPECTIVE;

    float time = (float)GetTime();
    /* The Drowned Wyrm's scream: the view jolts and punches in, then settles.
     * Render-side only, so aim and replays are untouched. */
    float scare = r->mobs ? mob_render_scare(r->mobs, time) : 0.0f;
    if (scare > 0.001f) {
        Vector3 jolt = { sinf(time * 61.0f) + 0.5f * sinf(time * 97.0f), sinf(time * 73.0f + 1.3f) * 0.8f,
                         sinf(time * 53.0f + 2.1f) };
        jolt = Vector3Scale(jolt, 0.16f * scare);
        cam.position = Vector3Add(cam.position, jolt);
        cam.target = Vector3Add(cam.target, Vector3Scale(jolt, 0.6f));
        cam.fovy -= 12.0f * scare * scare;   /* a punch in, towards it */
    }
    if (r->mobs) mob_render_set_ground(r->mobs, ground_of(curr));
    vfx_read_events(r->vfx, curr);
    vfx_update(r->vfx, GetFrameTime());
    /* hit-stop, shake and kicks: render-side, the aim ray is the sim's */
    feel_read_events(r->feel, curr);
    feel_update(r->feel, GetFrameTime());
    feel_set_intensity(r->feel, hud->screen_shake);
    feel_apply_camera(r->feel, &cam);

    /* Interactive water: wading ripples, landing/dash splashes, and spell impacts. */
    if (!below) {
        float wy = fx_to_float(WORLD_WATER_LEVEL);
        static bool prev_air = false;
        static float wade_cd = 0.0f;
        static float mob_wade_cd = 0.0f;
        static u32 last_water_ev = 0;
        wade_cd = fmaxf(0.0f, wade_cd - GetFrameTime());
        mob_wade_cd = fmaxf(0.0f, mob_wade_cd - GetFrameTime());
        if (curr->event_count < last_water_ev) last_water_ev = curr->event_count;
        u32 ev_first = last_water_ev;
        if (curr->event_count - ev_first > SIM_MAX_EVENTS) ev_first = curr->event_count - SIM_MAX_EVENTS;
        for (u32 i = ev_first; i < curr->event_count; ++i) {
            const SimEvent *ev = &curr->events[i % SIM_MAX_EVENTS];
            if (ev->type == SIM_EVENT_STRIKE || ev->type == SIM_EVENT_PROJECTILE_POP
                || ev->type == SIM_EVENT_CORPSE_EXPLOSION || ev->type == SIM_EVENT_DETONATE) {
                Vector3 ep = { fx_to_float(ev->pos.x), fx_to_float(ev->pos.y), fx_to_float(ev->pos.z) };
                if (world_render_height(curr->world_seed, ep.x, ep.z) < wy - 0.05f && ep.y < wy + 2.2f) {
                    float pw = ev->type == SIM_EVENT_PROJECTILE_POP ? 0.45f : 1.0f;
                    world_render_add_ripple(world, ep, pw * 1.15f);
                    vfx_water_splash(r->vfx, ep, pw);
                }
            }
        }
        last_water_ev = curr->event_count;

        bool air = curr->player.grounded == 0;
        float pground = world_render_land(curr->world_seed, player_pos.x, player_pos.z);
        world_render_floor(curr->world_seed, player_pos.x, player_pos.y + 0.25f, player_pos.z, &pground);   /* dry on a bridge */
        bool in_water = pground < wy - 0.08f && player_pos.y < wy + 0.35f;
        float pspeed = Vector2Length((Vector2){ fx_to_float(pc->vel.x), fx_to_float(pc->vel.z) }) * (float)SIM_TICK_RATE;
        if (in_water && ((prev_air && !air) || curr->player.dash_started)) {
            world_render_add_ripple(world, player_pos, 1.3f);
            vfx_water_splash(r->vfx, player_pos, 1.0f);
            wade_cd = 0.22f;
        } else if (in_water && !air && pspeed > 0.5f && wade_cd <= 0.0f) {
            float pw = Clamp(pspeed / 7.5f, 0.25f, 0.85f);
            world_render_add_ripple(world, player_pos, pw);
            vfx_water_splash(r->vfx, player_pos, pw * 0.65f);
            wade_cd = Lerp(0.32f, 0.14f, pw);
        }
        prev_air = air;

        if (mob_wade_cd <= 0.0f) {
            for (u32 i = 0; i < curr->entity_count; ++i) {
                const Entity *e = &curr->entities[i];
                if (e->kind != ENTITY_MOB) continue;
                Vector3 mp = { fx_to_float(e->pos.x), fx_to_float(e->pos.y), fx_to_float(e->pos.z) };
                if (mp.y >= wy - 0.08f) continue;
                float ms = Vector2Length((Vector2){ fx_to_float(e->vel.x), fx_to_float(e->vel.z) }) * (float)SIM_TICK_RATE;
                if (ms > 0.4f) {
                    world_render_add_ripple(world, mp, Clamp(ms / 6.0f, 0.25f, 0.7f));
                    vfx_water_splash(r->vfx, mp, 0.3f);
                    mob_wade_cd = 0.20f;
                    break;
                }
            }
        }
    }
    const PostFxSettings *effects = &hud->postfx;
    bool use_postfx = postfx && postfx_wanted(effects);

    const FxLights fx_lights = vfx_lights(r->vfx, cam.position);
    world_render_set_fx_lights(world, &fx_lights);
    /* below ground it is always the same dark */
    const Daylight light = below ? daylight_timeless() : daylight_at(hud->light_hour > 0.0f ? hud->light_hour : daylight_hour(curr, t));
    fog_now = light.fog;
    light_now = light.light;
    world_render_set_daylight(world, &light);
    mob_render_set_veil(r->mobs, light.fog);
    if (!below) {
        world_render_set_lantern(world, pivot, light.lantern);
        world_render_set_felled(world, &curr->felled, (float)curr->tick + t);
        world_render_set_scars(world, curr, t);
        if (hud->reflections && world_render_reflection_wanted(world, curr->world_seed, cam))
            draw_reflection(r, prev, curr, t, cam, player_pos, lerp_angle(pp->yaw, pc->yaw, t), time, &light);
    }

    frame_clock_end_of(FRAME_MIRROR);

    ClearBackground(light.fog);
    if (use_postfx) postfx_begin_scene(postfx, effects, light.fog);
    BeginMode3D(cam);
    if (use_postfx) postfx_capture_camera(postfx, cam.position, player_pos.y, cam.fovy);
    if (below) {
        world_render_set_lantern(world, pivot, 1.5f);   /* the staff lights the way */
        world_render_draw_dungeon(world, &curr->dungeon, cam, time);
    } else {
        sky_draw(r->sky, cam, &light);
        world_render_draw(world, curr->world_seed, cam);
        draw_crypt_doors(curr, cam.position, time);
        draw_hunting_grounds(curr, cam.position, time);
        ladder_render_beacon(curr, cam.position, time);
        draw_camp_graves(curr, cam.position);
        altar_render_draw(curr->world_seed, cam, player_pos, r->vfx, time);
        npc_render_draw(curr, cam, world_render_culler(world), player_pos, hud->show_npc - 1, time, GetFrameTime());
        workbench_draw(curr, cam, world_render_culler(world));
        villager_render_prepare(world_render_jobs(r->world), curr);
        villager_render_draw(prev, curr, t, cam, world_render_culler(world), player_pos, time, GetFrameTime());
        puzzle_render_draw(curr, cam, r->vfx, time);
    }
    frame_clock_end_of(FRAME_WORLD);

    mob_render_set_eye(r->mobs, cam.position);
    PrevCursor cursor = { prev, 0 };
    for (u32 i = 0; i < curr->entity_count; ++i) {
        const Entity *e = &curr->entities[i];
        const Entity *before = find_prev(&cursor, e->id);
        switch ((EntityKind)e->kind) {
        case ENTITY_LOOT:           draw_loot(e, cam.position, time, curr->player.loot_filter); break;
        case ENTITY_TRAINING_DUMMY:
            draw_dummy(e, cam.position);
            if (!(e->flags & ENTITY_FLAG_DOWNED)) vfx_conditions(r->vfx, entity_pos(before, e, t), fx_to_float(e->height), e);
            break;
        case ENTITY_PROJECTILE: {
            if (hazard_is_blade(e)) break;
            Vector3 dir = Vector3Normalize((Vector3){ fx_to_float(e->vel.x), fx_to_float(e->vel.y), fx_to_float(e->vel.z) });
            draw_projectile(r->vfx, curr, e, entity_pos(before, e, t), dir, time);
            break;
        }
        case ENTITY_MOB:
        case ENTITY_CORPSE: {
            Vector3 p = entity_pos(before, e, t);
            if (Vector3Distance(p, cam.position) > FOG_END) break;  /* lost in the mist anyway */
            if (e->mob_kind == MOB_WATER_SNAKE) world_render_set_detail(world, 1.0f, 0.0f);
            else world_render_set_detail(world, 0.72f, 0.45f);
            mob_render_draw(r->mobs, r->vfx, before, e, t, WHITE, time);
            if (e->surge_ticks > 0) {
                const WorldChange *scar = sim_scar_at(curr, e->pos);
                vfx_surge(r->vfx, p, fx_to_float(e->height), scar ? scar_color(scar->subtype, true) : COLOR_CRIT);
            }
            break;
        }
        case ENTITY_STRIKE:
             draw_strike(r->vfx, curr, e, t);
            break;
        case ENTITY_ZONE:
            draw_zone(r->vfx, e, t, time);
            break;
        case ENTITY_PLAYER:
            world_render_set_detail(world, 0.72f, 0.40f);
            if (e->seat == curr->active_player) { draw_seat(r, r->mage, curr, before, t, time); r->mage_posed = true; }
            else if (Vector3Distance(entity_pos(before, e, t), cam.position) <= FOG_END) draw_companion(r, curr, before, e->seat, t, time);
            break;
        case ENTITY_PUZZLE:   /* puzzle_render_draw drew it with the rest of its puzzle */
        case ENTITY_HAZARD:   /* all of them at once, below */
        case ENTITY_NONE: break;
        }
    }
    hazard_render_draw(prev, curr, r->vfx, world_render_culler(world), t, time);
    boss_fx_hazards(r->vfx, prev, curr, t, time);
    frame_clock_end_of(FRAME_FIGURES);
    if (!below) {
        Texture2D refr = { 0 };
        bool refract = use_postfx && world_render_water_visible(world);   /* a copy of the whole picture */
        rlDrawRenderBatchActive();   /* loot and effects so far lie under the water */
        if (refract) {
            EndMode3D();
            postfx_grab_refract(postfx);
            refr = postfx_refract_texture(postfx);
            BeginMode3D(cam);
        }
        Vector2 res = { (float)GetRenderWidth(), (float)GetRenderHeight() };
        world_render_draw_water(world, curr->world_seed, cam, refr, res);
        draw_wisps(player_pos, cam.position, time);
        world_render_draw_glow(world, cam);
        npc_render_draw_glow(curr, cam, time);
        workbench_draw_glow(curr, cam, time);
        CorruptionSample here = world_corruption(curr->world_seed, pc->pos.x, pc->pos.z);
        vfx_corruption_motes(r->vfx, player_pos, (Corruption)here.kind, fx_to_float(here.strength));
        ladder_render_motes(r->vfx, curr, player_pos);
        scar_render_motes(r->vfx, curr, player_pos);
        dread_render_eyes(&r->dread, r->vfx, curr, cam, GetFrameTime());
    }
    vfx_draw(r->vfx, cam);
    EndMode3D();
    frame_clock_end_of(FRAME_EFFECTS);
    if (use_postfx) {
        PostFxSettings staged = *effects;   /* the mist of a world further along the ladder */
        staged.mist_color = ladder_mist_color(light.mist, curr->world_stage);
        /* and of a scar, in the colour of its veins */
        const WorldChange *scar = below ? NULL : sim_scar_at(curr, pc->pos);
        if (scar) r->scar_mist = ColorLerp(BLACK, scar_color(scar->subtype, false), 0.45f);
        r->scar_depth += ((scar ? 0.35f : 0.0f) - r->scar_depth) * fminf(1.0f, GetFrameTime() * 0.8f);
        staged.mist_color = ColorLerp(staged.mist_color, r->scar_mist, r->scar_depth);
        /* the woods close in and darken as the mage walks into the old forest */
        float gloom_here = fx_to_float(world_gloom(curr->world_seed, pc->pos.x, pc->pos.z));
        r->gloom += (gloom_here - r->gloom) * fminf(1.0f, GetFrameTime() * 0.8f);
        staged.gloom = r->gloom;
        staged.dread = dread_render_mist(&r->dread, curr, GetFrameTime());
        postfx_end_scene(postfx, &staged);
    }
    frame_clock_end_of(FRAME_POSTFX);
    vfx_draw_screen(r->vfx);
    feel_draw_screen(r->feel);
    dread_render_screen(&r->dread, curr);
    draw_hud(r, g, hud, cam, t);
    UiCommand cmd = { CMD_NONE, 0 };
    explore_map_update(r->map, curr);
    if (hud->show_map && !hud->show_character_panel && !hud->show_altar && !hud->show_craft && !hud->show_aethran) explore_map_draw(r->map, &r->ui, curr);
    if (hud->show_journal && !hud->show_character_panel && !hud->show_altar && !hud->show_craft && !hud->show_aethran && !hud->show_npc) quest_ui_journal(&r->ui, curr);
    if (hud->show_character_panel) {
        cmd = ui_character_panel(&r->ui, curr);
        ui_cursor(&r->ui);
    } else if (hud->show_altar) {
        cmd = ui_altar_panel(&r->ui, curr);
        ui_cursor(&r->ui);
    } else if (hud->show_craft) {
        cmd = ui_craft_panel(&r->ui, curr);
        ui_cursor(&r->ui);
    } else if (hud->show_aethran) {
        draw_aethran_panel(&r->ui, hud);
        ui_cursor(&r->ui);
    } else if (hud->show_npc == HUD_BOARD) {
        cmd = ui_village_board(&r->ui, curr, (float)GetTime());
        ui_cursor(&r->ui);
    } else if (hud->show_npc) {
        cmd = ui_npc_panel(&r->ui, curr, (CampNpc)(hud->show_npc - 1), (float)GetTime());
        ui_cursor(&r->ui);
    }
    if (!hud->show_npc) { ui_npc_panel_closed(); ui_village_board_closed(); }
    return cmd;
}
