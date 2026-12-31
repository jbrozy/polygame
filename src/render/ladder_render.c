/* ladder_render.c - the boss ladder on screen (ladder_render.h). */
#include "ladder_render.h"
#include "world_render.h"
#include "../ui/ui_art.h"
#include "../sim/ladder.h"
#include "../sim/boss_moves.h"
#include "../world/dungeon.h"
#include "rlgl.h"
#include "raymath.h"
#include <math.h>

#define BEACON_HEIGHT     46.0f
#define BEACON_SEEN_FROM  420.0f   /* metres */

static Color lair_color(const SimState *s)
{
    const LadderRung *r = ladder_rung(s->world_stage);
    switch (r ? r->lair : LAIR_CRYPT) {
    case LAIR_RIVER:   return (Color){ 90, 200, 190, 255 };
    case LAIR_BLIGHT:  return (Color){ 150, 220, 70, 255 };
    case LAIR_HEX:     return (Color){ 170, 120, 255, 255 };
    case LAIR_THICKET: return (Color){ 255, 140, 60, 255 };
    default:           return (Color){ 255, 190, 80, 255 };
    }
}

void ladder_render_beacon(const SimState *s, Vector3 eye, float time)
{
    if (!s->ladder_lair || s->dungeon.active) return;
    Vector3 at = { fx_to_float(s->ladder_lair_x), 0.0f, fx_to_float(s->ladder_lair_z) };
    at.y = world_render_land(s->world_seed, at.x, at.z);
    float dist = Vector3Distance(at, eye);
    if (dist > BEACON_SEEN_FROM) return;
    Color c = lair_color(s);
    float pulse = 0.75f + 0.25f * sinf(time * 1.7f);
    /* additive and without depth writes, and first without the depth test: it
     * glows through the canopy, or nobody could follow it through a wood. Close
     * up the light in the open is enough. */
    const float through = 0.6f * Clamp((dist - 25.0f) / 30.0f, 0.0f, 1.0f);
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    if (through > 0.0f) {
        rlDisableDepthTest();
        DrawCylinder(at, 1.6f, 3.6f, BEACON_HEIGHT, 8, ColorAlpha(c, 0.16f * pulse * through));
        DrawCylinder(at, 0.45f, 0.9f, BEACON_HEIGHT * 1.1f, 6, ColorAlpha(c, 0.38f * pulse * through));
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }
    DrawCylinder(at, 1.6f, 3.6f, BEACON_HEIGHT, 8, ColorAlpha(c, 0.16f * pulse));
    DrawCylinder(at, 0.45f, 0.9f, BEACON_HEIGHT * 1.1f, 6, ColorAlpha(c, 0.38f * pulse));
    EndBlendMode();
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
    if (dist < 80.0f) {
        vfx_ground_ring(s->world_seed, at, 7.5f + 0.4f * pulse, 0.18f, ColorAlpha(c, 0.45f * pulse));
        vfx_ground_ring(s->world_seed, at, 4.0f, 0.10f, ColorAlpha(c, 0.30f));
    }
}

void ladder_render_map_marker(const SimState *s, Vector2 at, Rectangle area, int ui_scale)
{
    if (!s->ladder_lair) return;
    float m = 10.0f * (float)ui_scale;
    at.x = Clamp(at.x, area.x + m, area.x + area.width - m);
    at.y = Clamp(at.y, area.y + m, area.y + area.height - m);
    Color c = lair_color(s);
    float r = 5.0f * (float)ui_scale;
    DrawCircleV(at, r * 1.8f, ColorAlpha(c, 0.25f));
    DrawLineEx((Vector2){ at.x - r, at.y - r }, (Vector2){ at.x + r, at.y + r }, 2.0f * (float)ui_scale, BLACK);
    DrawLineEx((Vector2){ at.x - r, at.y + r }, (Vector2){ at.x + r, at.y - r }, 2.0f * (float)ui_scale, BLACK);
    DrawCircleLinesV(at, r * 1.8f, c);
    const LadderRung *rung = ladder_rung(s->world_stage);
    if (rung) {
        const char *name = mob_def(rung->boss)->name;
        int fs = 10 * ui_scale;
        ui_label(name, (int)at.x - ui_label_width(name, fs) / 2, (int)(at.y + r * 2.2f), fs, c);
    }
}

/* Below ground: along the walking distance to the boss's room, seen as far as
 * the walls allow. */
static bool way_below(const SimState *s, float *x, float *z)
{
    static u16 dist[DUNGEON_TILES * DUNGEON_TILES];
    static u64 of_seed;
    static i32 of_x, of_z;
    static bool known;
    const DungeonState *d = &s->dungeon;
    const DungeonMap *map = &d->map;
    if (map->cave) return false;
    const Vec3fx goal = dungeon_room_centre(map, map->boss_room), at = sim_player(s)->pos;
    if (!known || of_seed != s->world_seed || of_x != d->cell_x || of_z != d->cell_z) {
        dungeon_flow_field(map, dungeon_tile_coord(goal.x, map->origin_x), dungeon_tile_coord(goal.z, map->origin_z), dist);
        known = true;
        of_seed = s->world_seed;
        of_x = d->cell_x;
        of_z = d->cell_z;
    }
    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    i32 tx = dungeon_tile_coord(at.x, map->origin_x), tz = dungeon_tile_coord(at.z, map->origin_z);
    Vec3fx seen = goal;
    for (int step = 0; step < DUNGEON_TILES * 4; ++step) {
        i32 best = -1;
        u16 here = dungeon_tile(map, tx, tz) == TILE_WALL ? DUNGEON_FAR : dist[tz * DUNGEON_TILES + tx];
        for (i32 k = 0; k < 4; ++k) {
            const i32 nx = tx + DX[k], nz = tz + DZ[k];
            if (dungeon_tile(map, nx, nz) == TILE_WALL || dist[nz * DUNGEON_TILES + nx] >= here) continue;
            here = dist[nz * DUNGEON_TILES + nx];
            best = k;
        }
        if (best < 0) break;
        tx += DX[best];
        tz += DZ[best];
        const Vec3fx tile = dungeon_tile_centre(map, tx, tz);
        if (step > 0 && !dungeon_line_clear(map, at, tile)) break;
        seen = tile;
    }
    *x = fx_to_float(seen.x);
    *z = fx_to_float(seen.z);
    return true;
}

bool ladder_way(const SimState *s, float *x, float *z)
{
    if (s->player.campaign_won) return false;
    if (s->dungeon.active) return way_below(s, x, z);
    *x = fx_to_float(s->ladder_lair_x);
    *z = fx_to_float(s->ladder_lair_z);
    return s->ladder_lair != 0;
}

/* One step at a time: the light, the guardians, the stairs, the boss. */
static const char *crypt_objective(const SimState *s, const LadderRung *r)
{
    const bool lord = r->boss == MOB_CRYPT_LORD || s->player.sigils < 3;
    const char *who = lord ? "CRYPT LORD" : "HOLLOW KING";
    const char *stage = TextFormat("STAGE %u/%u - SIGILS %u/3", (unsigned)s->world_stage, WORLD_STAGE_MAX, (unsigned)s->player.sigils);
    if (s->dungeon.active) {
        if (s->dungeon.map.cave) return stage;
        if (s->dungeon.boss_dead) return TextFormat("%s - step into the portal", stage);
        return TextFormat("%s - SLAY THE %s in the last room", stage, who);
    }
    if (!s->ladder_lair) return TextFormat("%s - find a crypt", stage);
    const fx far_off = v3fx_length_xz(v3fx_sub(sim_player(s)->pos, v3fx(s->ladder_lair_x, 0, s->ladder_lair_z)));
    if (far_off > FX_INT(28)) return TextFormat("%s - follow the light", stage);
    const Site crypt = world_site(s->world_seed, world_site_cell(s->ladder_lair_x), world_site_cell(s->ladder_lair_z));
    return sim_crypt_guarded(s, &crypt) ? TextFormat("%s - slay the guardians at the door", stage)
                                        : TextFormat("%s - the crypt is open: walk down the stairs", stage);
}

const char *ladder_lesson(const SimState *s, const Entity *boss)
{
    if (boss->mob_kind != MOB_CRYPT_LORD || s->world_stage != 0) return NULL;
    if (boss->ai_state != AI_WINDUP && boss->ai_state != AI_ACT) return NULL;
    switch ((BossMove)boss->boss_move) {
    case LORD_REAP:         return "Step right up to his feet, or dash out of reach";
    case LORD_BONE_SPINE:   return "Spikes run straight at you: step aside";
    case LORD_BONE_CAGE:    return "Out through the gap, or break a rib";
    case LORD_OPEN_GRAVES:  return "Off the graves before the hands close";
    case LORD_MARROW_FEAST: return "He drinks his guards to heal: kill them first";
    default:                return NULL;
    }
}

const char *ladder_objective(const SimState *s)
{
    const LadderRung *r = ladder_rung(s->world_stage);
    if (!r || s->player.campaign_won) return NULL;
    if (r->lair == LAIR_CRYPT) return crypt_objective(s, r);
    const char *name = mob_def(r->boss)->name;
    char upper[48];
    int i = 0;
    for (; name[i] && i < (int)sizeof upper - 1; ++i) upper[i] = (name[i] >= 'a' && name[i] <= 'z') ? (char)(name[i] - 32) : name[i];
    upper[i] = 0;
    return TextFormat("STAGE %u/%u - SLAY THE %s", (unsigned)s->world_stage, WORLD_STAGE_MAX, upper);
}

const char *ladder_boss_title(const Entity *boss)
{
    switch ((MobKind)boss->mob_kind) {
    case MOB_ROT_MOTHER:  return boss->boss_phase >= 1 ? "ROT MOTHER, BROODING"     : "ROT MOTHER";
    case MOB_STORM_CRONE: return boss->boss_phase >= 1 ? "STORM CRONE, UNWEATHERED" : "STORM CRONE";
    case MOB_ELDER_TROLL: return boss->boss_phase >= 2 ? "ELDER TROLL, ASHEN CROWN"
                               : boss->boss_phase == 1 ? "ELDER TROLL, AWAKE"       : "ELDER TROLL";
    default:              return mob_def((MobKind)boss->mob_kind)->name;
    }
}

const char *ladder_phase_line(MobKind kind, i32 phase)
{
    switch (kind) {
    case MOB_ROT_MOTHER:  return "THE ROT MOTHER CALLS HER BROOD";
    case MOB_STORM_CRONE: return "THE STORM CRONE TEARS THE SKY OPEN";
    case MOB_ELDER_TROLL: return phase >= 2 ? "THE ELDER TROLL TAKES THE ASHEN CROWN" : "THE ELDER TROLL RISES TO ITS FULL HEIGHT";
    default:              return "THE CRYPT LORD REKINDLES";
    }
}

const char *ladder_stage_omen(u32 stage)
{
    const LadderRung *fallen = stage > 0 ? ladder_rung(stage - 1u) : NULL;
    return fallen ? fallen->omen : NULL;
}

Color ladder_mist_color(Color base, u32 stage)
{
    /* each stage pulls the mist a little toward a sick, bruised green-violet */
    static const Color FAR = { 58, 52, 66, 255 };
    float k = 0.11f * (float)PG_MIN(stage, WORLD_STAGE_MAX);
    return ColorLerp(base, FAR, k);
}

void ladder_render_motes(Vfx *v, const SimState *s, Vector3 around)
{
    if (s->dungeon.active || s->world_stage < 3) return;
    float k = 0.12f * (float)(s->world_stage - 2u);
    vfx_corruption_motes(v, around, s->world_stage >= 5 ? CORRUPTION_HEX : CORRUPTION_BLIGHT, k);
}
