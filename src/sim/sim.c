#include "sim_internal.h"
#include "spell_pages.h"
#include "crafting.h"
#include "ladder.h"
#include "tuning.h"
#include "../core/hash.h"
#include "../world/world.h"
#include "../world/sites.h"
#include "altar.h"
#include "aethran.h"

#include <string.h>

/* Tick order (keep it fixed, outcomes depend on it):
 *   0. menu command (equip, socket, ...), then build the modifier list
 *   1. player intent: camera, movement, dash
 *   2. player spells: may spawn projectiles, strikes, minions, or hit at once
 *   3. sites (sim_sites.c): crypt guardians, into and out of dungeons;
 *      then the monster spawner (sim_mobs.c), only in the open forest;
 *      then the puzzle near the mage (sim_puzzles.c)
 *   4. every entity in array order: move, collide (entities, then the
 *      forest from world.h or the dungeon's walls), follow the ground, AI, timers
 *   5. remove entities flagged ENTITY_FLAG_REMOVE (order preserving)
 *   6. quests (sim_quests.c) read what happened from this tick's events
 *   7. tick++
 * Entities spawned during step 4 are appended and update in the same tick.
 */

/* ----------------------------------------------------------------- events */

void sim_push_event_flags(SimState *sim, SimEventType type, Vec3fx pos, i32 amount, u16 flags)
{
    SimEvent *ev = &sim->events[sim->event_count % SIM_MAX_EVENTS];
    memset(ev, 0, sizeof *ev);
    ev->tick   = sim->tick;
    ev->type   = (u16)type;
    ev->pos    = pos;
    ev->amount = amount;
    ev->flags  = flags;
    ev->seat   = (u8)sim->active_player;
    sim->event_count++;
}

void sim_push_event(SimState *sim, SimEventType type, Vec3fx pos, i32 amount)
{
    sim_push_event_flags(sim, type, pos, amount, 0);
}

void sim_push_arc(SimState *sim, Vec3fx from, Vec3fx to, DamageType type)
{
    sim_push_event(sim, SIM_EVENT_ARC, to, (i32)type);
    sim->events[(sim->event_count - 1) % SIM_MAX_EVENTS].pos2 = from;
}

/* ---------------------------------------------------------------- entities */

Entity *sim_spawn_entity(SimState *sim, EntityKind kind, Vec3fx pos)
{
    if (sim->entity_count >= SIM_MAX_ENTITIES) return NULL;  /* full: caller skips the spawn */
    Entity *e = &sim->entities[sim->entity_count++];
    memset(e, 0, sizeof *e);
    e->id   = sim->next_entity_id++;
    e->kind = (u16)kind;
    e->pos  = pos;
    e->home = pos;
    e->seat = (u8)sim->active_player;
    return e;
}

Entity *sim_find_entity(SimState *sim, u32 id)
{
    if (id == 0) return NULL;
    for (u32 i = 0; i < sim->entity_count; ++i)
        if (sim->entities[i].id == id) return &sim->entities[i];
    return NULL;
}

fx sim_ground_at(const SimState *sim, fx x, fx z)
{
    return sim->dungeon.active ? sim->dungeon.map.floor_y : plots_ground(sim->world_seed, x, z, TUNE_HEADROOM);
}

fx sim_floor_at(const SimState *sim, Vec3fx at)
{
    return sim->dungeon.active ? sim->dungeon.map.floor_y : plots_floor(sim->world_seed, at.x, at.y + TUNE_STEP_UP, at.z);
}

bool sim_resolve_terrain(SimState *sim, Vec3fx *pos, Vec3fx *vel, fx radius)
{
    if (sim->dungeon.active) return dungeon_resolve_circle(&sim->dungeon.map, pos, vel, radius);
    return world_resolve_circle_felled(sim->world_seed, pos, vel, radius, &sim->felled);
}

/* Training dummies stand on a ring in the spawn clearing. */
static void place_training_dummies(SimState *sim)
{
    Rng layout;
    rng_seed(&layout, rng_derive_seed(sim->seed, "dummy-layout"), 1);

    for (int i = 0; i < TUNE_DUMMY_COUNT; ++i) {
        Angle a = (Angle)(i * (ANGLE_FULL_TURN / TUNE_DUMMY_COUNT) + rng_range(&layout, 0, ANGLE_QUARTER / 4));
        fx r = TUNE_DUMMY_RING_MIN + rng_range(&layout, 0, TUNE_DUMMY_RING_MAX - TUNE_DUMMY_RING_MIN);
        fx x = fx_mul(fx_sin(a), r), z = fx_mul(fx_cos(a), r);
        Entity *e = sim_spawn_entity(sim, ENTITY_TRAINING_DUMMY, v3fx(x, sim_ground_at(sim, x, z), z));
        if (!e) return;
        e->flags      = ENTITY_FLAG_SOLID | ENTITY_FLAG_DAMAGEABLE;
        e->radius     = FX_RATIO(5, 10);
        e->height     = FX_RATIO(16, 10);
        e->yaw        = (Angle)(a + ANGLE_FULL_TURN / 2);  /* facing the centre */
        e->max_health = TUNE_DUMMY_HEALTH;
        e->health     = TUNE_DUMMY_HEALTH;
    }
}

static void place_river_wyrm(SimState *sim)
{
    /* Wait quietly during the first 6 s; spawn right in the nearby river on the
     * first spawner tick (handled inside sim_update_spawner). */
    (void)sim;
}

/* The mage of the active seat, with the kit every run starts with. The first
 * stands on the crossroads, the others around them. */
static void place_mage(SimState *sim)
{
    u32 seat = sim->active_player;
    Vec3fx at = seat == 0 ? v3fx(0, 0, 0) : v3fx_scale(sim_forward((Angle)((seat - 1u) * (ANGLE_FULL_TURN / 3))), FX_RATIO(16, 10));
    Entity *player = sim_spawn_entity(sim, ENTITY_PLAYER, v3fx(at.x, sim_ground_at(sim, at.x, at.z), at.z));
    player->flags      = ENTITY_FLAG_SOLID | ENTITY_FLAG_DAMAGEABLE;
    player->team       = TEAM_PLAYER;
    player->radius     = TUNE_PLAYER_RADIUS;
    player->height     = TUNE_PLAYER_HEIGHT;
    player->max_health = 100;
    player->health     = 100;
    sim->camera_pitch    = (i16)TUNE_CAMERA_PITCH_START;
    sim->camera_shoulder = 1;
    sim->player.entity_index  = seat;
    sim->player.grounded      = 1;
    sim->player.view_y        = player->pos.y;
    sim->player.slot_spell[0] = SPELL_GRAVE_BOLT;
    sim->player.slot_spell[1] = SPELL_HEX_SLAM;
    sim->player.slot_spell[2] = SPELL_NONE;
    sim->player.slot_spell[3] = SPELL_NONE;
    sim->player.slot_spell[4] = SPELL_NONE;
    sim->player.known_spells  = SPELL_KNOWN_START;
    /* A new run starts with a small crafting kit so the first altar visit can
     * teach the skill loop immediately instead of requiring a lucky drop. */
    sim->player.gold = TUNE_INFINITE_GOLD ? UINT32_MAX : 150;
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t) sim->player.essence[t] = 12;
    sim->player.rune_pouch[0] = (SpellRune){ SRUNE_EMBER_SIGIL,  RARITY_BLUE, 100 };
    sim->player.rune_pouch[1] = (SpellRune){ SRUNE_CHAIN,        RARITY_GREEN, 100 };
    sim->player.rune_pouch[2] = (SpellRune){ SRUNE_DETONATE,     RARITY_GREEN, 100 };
    sim->player.rune_pouch[3] = (SpellRune){ SRUNE_PYRE,         RARITY_BLUE,  100 };
    sim->player.rune_pouch[4] = (SpellRune){ SRUNE_STORM_SIGIL,  RARITY_BLUE,  100 };
    sim->player.rune_pouch[5] = (SpellRune){ SRUNE_STORMCALL,    RARITY_GREEN, 100 };
    sim->player.rune_pouch[6] = (SpellRune){ SRUNE_RIME_SIGIL,   RARITY_GREEN, 100 };
    sim->player.rune_pouch[7] = (SpellRune){ SRUNE_SPLINTER,     RARITY_GREEN, 100 };
    sim->player.aethran_energy = 100;

    /* Every run starts with a green staff rolled from the seed. */
    Rng starter;
    rng_seed(&starter, rng_derive_seed(sim->seed, "starter-gear"), 2);
    Item staff;
    do { item_generate(&staff, &starter, 1, 0); } while (staff.slot != ITEM_SLOT_STAFF);
    staff.rarity = RARITY_GREEN;
    sim->player.equipped[ITEM_SLOT_STAFF] = staff;
}

void sim_init_party(SimState *sim, u64 seed, CampaignStage stage, u32 players)
{
    memset(sim, 0, sizeof *sim);
    sim->version = SIM_VERSION;
    sim->seed    = seed;
    sim->world_seed = rng_derive_seed(seed, "world");
    sim->campaign_stage = (u8)stage;
    sim->next_entity_id = 1;
    rng_seed(&sim->rng, rng_derive_seed(seed, "sim"), 0);
    rng_seed(&sim->spawn_rng, rng_derive_seed(seed, "spawns"), 3);
    sim->next_spawn_tick = TUNE_SPAWN_FIRST_TICK;
    sim->next_bounty_tick = 60u * 20u;
    sim->next_world_event_tick = 60u * 45u;

    sim->player_count = PG_CLAMP(players, 1u, (u32)SIM_MAX_PLAYERS);
    for (u32 seat = 0; seat < sim->player_count; ++seat) { sim_select_player(sim, seat); place_mage(sim); }
    sim_select_player(sim, 0);
    ladder_place_lair(sim);

    place_training_dummies(sim);
    place_river_wyrm(sim);
    camp_npc_init(sim);   /* after the dummies: the settlers stand clear of them */
    sim_init_quests(sim);
    village_init(sim);
}

void sim_init_stage(SimState *sim, u64 seed, CampaignStage stage)
{
    sim_init_party(sim, seed, stage, 1);
}

void sim_init(SimState *sim, u64 seed)
{
    sim_init_stage(sim, seed, CAMPAIGN_STAGE_CRYPT);
}

const Entity *sim_player(const SimState *sim)
{
    return &sim->entities[sim->player.entity_index];
}

/* ------------------------------------------------------------------ damage */

void sim_drop_loot(SimState *sim, Vec3fx pos, u32 percent)
{
    sim_drop_loot_min(sim, pos, percent, RARITY_GREEN);
}

/* Violet drops carry a relic more often as the world grows darker. */
static u32 relic_percent(const SimState *sim, Vec3fx pos)
{
    return RELIC_BASE_PERCENT + RELIC_PERCENT_PER_STAGE * sim_stage_at(sim, pos);
}

static void drop_item(SimState *sim, Vec3fx pos, Rarity min_rarity, u32 relic_pct, u32 slot_mask)
{
    ModifierList mods;
    character_modifiers(sim, &mods);
    fx rarity_bonus = character_stat(&mods, STAT_ITEM_RARITY);
    /* Item level climbs with age: the longer the run, the better the loot. */
    u32 ilvl = 1 + age_years_lived(sim->tick) * TUNE_ITEM_LEVELS_PER_YEAR + (u32)rng_range(&sim->rng, 0, 2);
    u32 stage = sim_stage_at(sim, pos);
    ilvl += ladder_item_levels(stage);   /* and with every boss of the ladder, more in their scars */
    rarity_bonus = (fx)((i64)rarity_bonus * ladder_rarity_percent(stage) / 100);

    Entity *loot = sim_spawn_entity(sim, ENTITY_LOOT, v3fx(pos.x, sim_floor_at(sim, pos), pos.z));
    if (!loot) return;
    item_generate_ex(&loot->item, &sim->rng, ilvl, rarity_bonus, min_rarity, relic_pct, slot_mask);
    loot->radius      = TUNE_LOOT_PICKUP_RADIUS;
    loot->timer_ticks = TUNE_LOOT_LIFETIME_TICKS;
    loot->yaw         = (Angle)rng_range(&sim->rng, 0, ANGLE_FULL_TURN - 1);
    sim_push_event_flags(sim, SIM_EVENT_LOOT_DROP, pos, loot->item.rarity,
                         loot->item.relic ? SIM_EVENT_FLAG_RELIC : 0);
}

void sim_drop_loot_min(SimState *sim, Vec3fx pos, u32 percent, Rarity min_rarity)
{
    if ((u32)rng_range(&sim->rng, 0, 99) >= percent) return;
    drop_item(sim, pos, min_rarity, relic_percent(sim, pos), ITEM_ANY_SLOT);
}

void sim_drop_trinket(SimState *sim, Vec3fx pos, u32 percent)
{
    if ((u32)rng_range(&sim->rng, 0, 99) >= percent) return;
    drop_item(sim, pos, RARITY_GREEN, relic_percent(sim, pos), ITEM_ANY_SLOT & ~ITEM_ARMOR);
}

void sim_drop_relic(SimState *sim, Vec3fx pos)
{
    drop_item(sim, pos, RARITY_VIOLET, 100u, ITEM_ANY_SLOT);
}

void sim_drop_spell_rune(SimState *sim, Vec3fx pos, u32 percent)
{
    if ((u32)rng_range(&sim->rng, 0, 99) >= percent) return;

    ModifierList mods;
    character_modifiers(sim, &mods);
    /* a little to the side, so it does not hide under an item drop */
    Vec3fx at = v3fx(pos.x + FX_RATIO(6, 10), pos.y, pos.z);
    at.y = sim_floor_at(sim, at);
    Entity *loot = sim_spawn_entity(sim, ENTITY_LOOT, at);
    if (!loot) return;
    spell_rune_generate(&loot->rune, &sim->rng, age_years_lived(sim->tick), character_stat(&mods, STAT_ITEM_RARITY));
    loot->radius      = TUNE_LOOT_PICKUP_RADIUS;
    loot->timer_ticks = TUNE_LOOT_LIFETIME_TICKS;
    sim_push_event(sim, SIM_EVENT_LOOT_DROP, at, loot->rune.rarity);
}

static void knock_down_dummy(SimState *sim, Entity *dummy)
{
    dummy->health = 0;
    dummy->flags  = (u16)((dummy->flags | ENTITY_FLAG_DOWNED) & ~ENTITY_FLAG_SOLID);
    dummy->timer_ticks = TUNE_DUMMY_RESPAWN_TICKS;
    sim_push_event(sim, SIM_EVENT_KNOCKDOWN, dummy->pos, 0);
    sim_drop_trinket(sim, dummy->pos, TUNE_LOOT_DROP_PERCENT);
}

i32 sim_resisted_damage(const Entity *target, Hit hit)
{
    i32 res = hit.type < DAMAGE_TYPE_COUNT ? target->resist[hit.type] : 0;
    if (res > 0) res = PG_MAX(res - (i32)hit.penetration, 0);  /* penetration cuts through, never below 0 */
    i32 effective = PG_CLAMP(res, -100, MOB_RESIST_MAX);
    i32 amount = (i32)(((i64)hit.amount * (100 - effective)) / 100);
    return PG_MAX(amount, 1);
}

static void bloodrush_hurt(SimState *sim)
{
    PlayerState *ps = &sim->player;
    if (ps->fury_stacks == 0) return;
    ps->fury_stacks--;
    if (ps->fury_stacks == 0) ps->fury_ticks_left = 0;
}

static u32 fury_max_stacks(const SimState *sim)
{
    return TUNE_FURY_MAX_STACKS + ((sim->player.perks_mask & (1u << PERK_BLOODRUSH)) ? 2u : 0u);
}

static void bloodrush_kill(SimState *sim, const Entity *target, Hit hit)
{
    if (target->kind != ENTITY_MOB || target->team != TEAM_MONSTER || hit.team != TEAM_PLAYER) return;
    PlayerState *ps = &sim->player;
    ps->fury_stacks = (u8)PG_MIN((u32)ps->fury_stacks + 1u, fury_max_stacks(sim));
    ps->fury_ticks_left = TUNE_FURY_WINDOW_TICKS;
    ps->best_fury = PG_MAX(ps->best_fury, (u32)ps->fury_stacks);
    sim_push_event(sim, SIM_EVENT_FURY, target->pos, (i32)ps->fury_stacks);

    if (!(hit.flags & HIT_FINISHER)) return;
    Entity *player = &sim->entities[ps->entity_index];
    if (player->health <= 0) return;
    i32 heal = TUNE_FINISHER_HEAL + 2 * (i32)ps->fury_stacks;
    i32 before = player->health;
    player->health = PG_MIN(player->health + heal, player->max_health);
    if (player->health > before)
        sim_push_event(sim, SIM_EVENT_HEAL, player->pos, player->health - before);
}

static void apply_damage(SimState *sim, Entity *target, Hit hit)
{
    if (!sim_is_alive_target(target) || target->health <= 0) return;  /* already dying this tick */

    if (target->kind == ENTITY_PUZZLE) { sim_puzzle_hit(sim, target, hit); return; }   /* stones answer, they do not break */

    bool is_player = target->kind == ENTITY_PLAYER;
    if (is_player && sim->debug_invincible) return;
    /* Crisp dodge-roll i-frames: dashing through a swing, slam or orb avoids it. */
    if (is_player && hit.team != TEAM_PLAYER && sim->player.dash_ticks_left > 0) return;
    /* Phase transition armour: you cannot skip a boss phase during its roar. */
    if (target->kind == ENTITY_MOB && mob_def((MobKind)target->mob_kind)->boss
        && target->ai_state == AI_WINDUP && target->boss_move == BOSS_MOVE_PHASE) {
        hit.amount = PG_MAX(hit.amount / 4, 1);
    }
    hit.amount = sim_craft_hit_amount(sim, target, hit);   /* Ambush, shock, frozen */
    i32 amount = sim_stillwalker_bark(target, hit, sim_resisted_damage(target, hit));
    i32 soaked = target->kind == ENTITY_MOB && target->ward_max > 0 ? sim_elite_absorb(sim, target, amount) : 0;
    target->health -= amount - soaked;
    target->hit_flash_ticks = TUNE_HIT_FLASH_TICKS;
    u32 flags = (hit.crit ? SIM_EVENT_FLAG_CRIT : 0) | (is_player ? SIM_EVENT_FLAG_PLAYER : 0)
              | ((u32)hit.type << SIM_EVENT_TYPE_SHIFT);
    if (amount * 2 <= hit.amount || soaked * 2 >= amount) flags |= SIM_EVENT_FLAG_RESISTED;
    else if (amount > hit.amount) flags |= SIM_EVENT_FLAG_WEAK;
    sim_push_event_flags(sim, SIM_EVENT_DAMAGE, target->pos, amount, (u16)flags);

    if (hit.team == TEAM_PLAYER) sim->player.damage_dealt += (u32)amount;
    sim_craft_on_hit(sim, target, hit, amount);
    /* Water conducts lightning: wet foes nearby take a conducted shock arc. */
    if (!sim->dungeon.active && hit.type == DAMAGE_LIGHTNING && !(hit.flags & HIT_SECONDARY)
        && target->pos.y < WORLD_WATER_LEVEL - FX_RATIO(8, 100)) {
        Hit arc = hit;
        arc.amount = PG_MAX(hit.amount * 45 / 100, 1);
        arc.flags |= HIT_SECONDARY;
        int zapped = 0;
        for (u32 i = 0; i < sim->entity_count && zapped < 3; ++i) {
            Entity *o = &sim->entities[i];
            if (o == target || !sim_is_hostile((Team)hit.team, o) || o->kind == ENTITY_TRAINING_DUMMY) continue;
            if (o->pos.y >= WORLD_WATER_LEVEL - FX_RATIO(8, 100)) continue;
            if (sim_distance_xz(o->pos, target->pos) > FX_INT(4)) continue;
            sim_push_arc(sim, target->pos, o->pos, DAMAGE_LIGHTNING);
            sim_apply_damage(sim, o, arc);
            zapped++;
        }
    }
    if (is_player && hit.team != TEAM_PLAYER) {
        bloodrush_hurt(sim);
        sim_accessory_struck(sim, target, amount);
        if (target->health <= 0 && sim_accessory_deadly(sim, target)) return;
    }
    if (target->health > 0) return;

    bloodrush_kill(sim, target, hit);
    Vec3fx at = target->pos;
    switch ((EntityKind)target->kind) {
    case ENTITY_TRAINING_DUMMY:
        knock_down_dummy(sim, target);
        sim_craft_on_kill(sim, at, hit);
        break;
    case ENTITY_MOB:
        if (hit.team == TEAM_PLAYER) sim_accessory_kill(sim);
        sim_kill_mob(sim, target);
        sim_craft_on_kill(sim, at, hit);
        break;
    case ENTITY_HAZARD:
        sim_hazard_destroyed(sim, target);
        break;
    case ENTITY_PLAYER:
        /* Alone, the run is over. The body stays where it fell, the game
         * shows the summary, and the world keeps ticking around it. In a
         * party a companion can raise the fallen (party.c). */
        target->health = 0;
        target->vel    = v3fx(0, 0, 0);
        target->flags  = (u16)(target->flags & ~ENTITY_FLAG_DAMAGEABLE);
        sim_push_event(sim, SIM_EVENT_PLAYER_DEATH, target->pos, 0);
        break;
    default:
        break;
    }
}

void sim_apply_damage(SimState *sim, Entity *target, Hit hit)
{
    u32 before = sim->active_player;   /* the mage who hits or is hit has the say */
    if (hit.team == TEAM_PLAYER) sim_select_player(sim, hit.seat);
    else if (target->kind == ENTITY_PLAYER) sim_select_player(sim, target->seat);
    apply_damage(sim, target, hit);
    sim_select_player(sim, before);
}

Entity *sim_spawn_projectile(SimState *sim, Vec3fx pos, Vec3fx vel, fx radius, u32 life_ticks,
                             Hit hit, u32 owner_id, SpellId spell)
{
    Entity *p = sim_spawn_entity(sim, ENTITY_PROJECTILE, pos);
    if (!p) return NULL;
    p->vel         = vel;
    p->radius      = radius;
    p->timer_ticks = life_ticks;
    p->damage      = hit.amount;
    p->crit        = hit.crit;
    p->team        = hit.team;
    p->damage_type = hit.type;
    p->penetration = hit.penetration;
    p->seat        = hit.seat;
    p->owner_id    = owner_id;
    p->spell       = (u16)spell;
    return p;
}

/* ------------------------------------------------------------------ player */

/* Camera-relative wish direction on the ground plane, length <= 1. */
static Vec3fx wish_direction(Angle camera_yaw, const SimInput *in)
{
    fx sx = FX_RATIO(in->move_x, SIM_INPUT_AXIS_MAX);
    fx sz = FX_RATIO(in->move_z, SIM_INPUT_AXIS_MAX);
    fx s = fx_sin(camera_yaw);
    fx c = fx_cos(camera_yaw);
    /* forward = (sin, 0, cos), right = (-cos, 0, sin) */
    Vec3fx dir = v3fx(fx_mul(sz, s) - fx_mul(sx, c), 0, fx_mul(sz, c) + fx_mul(sx, s));
    if (v3fx_length_xz(dir) > FX_ONE) dir = v3fx_normalize_xz(dir);  /* diagonals are not faster */
    return dir;
}

static int sign_i8(i8 v) { return (v > 0) - (v < 0); }

/* Yaw offset from the camera for each of the 8 input directions.
 * Indexed [move_z sign + 1][move_x sign + 1]. Right is camera_yaw - quarter turn. */
static Angle facing_offset(const SimInput *in)
{
    static const i32 OFFSETS[3][3] = {
        /* x: -1                       0                    +1 */
        { ANGLE_QUARTER * 3 / 2,  ANGLE_FULL_TURN / 2, -ANGLE_QUARTER * 3 / 2 }, /* back    */
        { ANGLE_QUARTER,          0,                   -ANGLE_QUARTER         }, /* none    */
        { ANGLE_QUARTER / 2,      0,                   -ANGLE_QUARTER / 2     }, /* forward */
    };
    return (Angle)OFFSETS[sign_i8(in->move_z) + 1][sign_i8(in->move_x) + 1];
}

static void update_player_movement(SimState *sim, const SimInput *in, const ModifierList *mods)
{
    PlayerState *ps = &sim->player;
    Entity *e = &sim->entities[ps->entity_index];

    u16 pressed = (u16)(in->buttons & ~ps->prev_buttons);
    ps->pressed_buttons = pressed;
    ps->prev_buttons = in->buttons;
    ps->dash_started = 0;

    sim->camera_yaw = (Angle)(sim->camera_yaw + in->yaw_delta);
    sim->camera_pitch = (i16)PG_CLAMP((i32)sim->camera_pitch + in->pitch_delta, TUNE_CAMERA_PITCH_MIN, TUNE_CAMERA_PITCH_MAX);
    if (pressed & BUTTON_SHOULDER) sim->camera_shoulder = (i8)-sim->camera_shoulder;
    Vec3fx wish = wish_direction(sim->camera_yaw, in);

    if (ps->dash_cooldown_left > 0) ps->dash_cooldown_left--;

    const AccessoryEffects worn = accessory_effects(ps->accessories);
    if (ps->storm_ticks > 0)  ps->storm_ticks--;
    if (ps->breath_ticks > 0) ps->breath_ticks--;
    if (ps->slow_ticks > 0)   ps->slow_ticks--;
    const bool held = ps->held_ticks > 0;
    if (held) ps->held_ticks--;

    if (ps->grounded) ps->air_jumps_used = 0;
    if ((pressed & BUTTON_JUMP) && !held && (ps->grounded || ps->air_jumps_used < worn.air_jumps)) {
        if (!ps->grounded) {
            ps->air_jumps_used++;
            sim_push_event(sim, SIM_EVENT_ACCESSORY, e->pos, ACCESSORY_BOTTLED_WISP);
        }
        e->vel.y = TUNE_PLAYER_JUMP_SPEED;
        ps->grounded = 0;
    }
    if (!ps->grounded) {
        e->vel.y -= TUNE_PLAYER_GRAVITY;
        if (worn.glide && input_held(in, BUTTON_JUMP)) e->vel.y = PG_MAX(e->vel.y, -ACCESSORY_GLIDE_SPEED);
    }

    if ((pressed & BUTTON_DASH) && ps->dash_cooldown_left == 0) {
        Vec3fx dir = v3fx_length_xz(wish) > 0 ? v3fx_normalize_xz(wish) : sim_forward(e->yaw);
        fx vy = e->vel.y;
        e->vel = v3fx_scale(dir, TUNE_DASH_SPEED);
        e->vel.y = vy;
        ps->dash_ticks_left    = TUNE_DASH_TICKS;
        ps->dash_cooldown_left = TUNE_DASH_COOLDOWN_TICKS * (100u - worn.dash_quicker) / 100u;
        ps->dash_started       = 1;
        ps->held_ticks         = 0;
        ps->dash_attack_used   = 0;
    }

    if (ps->dash_ticks_left > 0) {
        ps->dash_ticks_left--;  /* dash keeps its horizontal velocity; no steering */
    } else if (!held && v3fx_length_xz(wish) > 0) {
        fx move_speed = character_stat(mods, STAT_MOVE_SPEED);
        if (ps->fury_stacks > 0) {
            i32 per_stack = TUNE_FURY_SPEED_PER_STACK + ((ps->perks_mask & (1u << PERK_BLOODRUSH)) ? 2 : 0);
            fx fury_speed = FX_ONE + (FX_INT(per_stack) * (i32)ps->fury_stacks) / 100;
            move_speed = fx_mul(move_speed, fury_speed);
        }
        fx vy = e->vel.y;
        e->vel = v3fx_add(e->vel, v3fx_scale(wish, fx_mul(TUNE_PLAYER_ACCEL, move_speed)));
        e->vel.y = 0;
        fx speed = v3fx_length_xz(e->vel);
        fx base_max = input_held(in, BUTTON_SPRINT) ? TUNE_PLAYER_MAX_SPEED : TUNE_PLAYER_WALK_SPEED;
        /* Subtle wading drag while walking through river shallows. */
        if (!sim->dungeon.active && ps->grounded && e->pos.y < WORLD_WATER_LEVEL - FX_RATIO(15, 100))
            base_max = fx_mul(base_max, FX_RATIO(82, 100));
        if (ps->slow_ticks > 0) base_max = base_max * (100 - ps->slow_percent) / 100;
        fx max_speed = fx_mul(fx_mul(base_max, move_speed), v3fx_length_xz(wish));
        if (speed > max_speed) e->vel = v3fx_scale(v3fx_normalize_xz(e->vel), max_speed);
        e->vel.y = vy;
    } else {
        fx vy = e->vel.y;
        e->vel = v3fx_scale(e->vel, TUNE_PLAYER_FRICTION);
        e->vel.y = 0;
        /* Snap tiny speeds to zero: rounding towards -inf would otherwise
         * leave a creeping -1 ulp velocity forever. */
        if (v3fx_length_xz(e->vel) < TUNE_PLAYER_STOP_SPEED) e->vel = v3fx(0, 0, 0);
        e->vel.y = vy;
    }

    /* Face where the player is steering, relative to the camera, unless a
     * cast is playing: then keep facing the aim. Eight-way facing from the
     * input signs avoids atan2, which has no exact integer form. */
    if ((in->move_x != 0 || in->move_z != 0) && ps->cast_anim_ticks == 0) {
        e->yaw = (Angle)(sim->camera_yaw + facing_offset(in));
    }
}

/* --------------------------------------------------------------- movement */

/* The slope of the smooth land, central differences 25 cm apart: bolts skip
 * off a hillside, not off the side of each block. */
static Vec3fx ground_normal(const SimState *sim, fx x, fx z)
{
    const fx e = FX_RATIO(1, 4);
    if (sim->dungeon.active) return v3fx(0, FX_ONE, 0);
    fx dx = world_height(sim->world_seed, x - e, z) - world_height(sim->world_seed, x + e, z);
    fx dz = world_height(sim->world_seed, x, z - e) - world_height(sim->world_seed, x, z + e);
    return v3fx_normalize(v3fx(dx, 2 * e, dz));
}

/* A walk over the blocks from where an entity stands. */
typedef struct Walk {
    const SimState *sim;
    fx   x, y, z;
    fx   reach;               /* the highest block it can stand on next */
    fx   shut_x, shut_z;      /* the way that cliffs refused; walls people built cannot be climbed */
    fx   wide;                /* half the body at the shoulders */
    bool grounded;            /* follows a step down with its head, too */
    bool held;                /* a block is in the body already: let it out */
} Walk;

static fx floor_near(const Walk *w, fx x, fx z) { return plots_floor(w->sim->world_seed, x, w->reach, z); }

static void step_onto(Walk *w, fx floor)
{
    w->y = PG_MAX(w->y, floor);
    w->reach = PG_MAX(w->reach, w->y + TUNE_STEP_UP);
}

static bool is_open(const Walk *w, fx x, fx z)
{
    const fx floor = floor_near(w, x, z);
    const fx feet = w->grounded && w->y - floor <= TUNE_STEP_DOWN ? floor : PG_MAX(floor, w->y);
    return floor <= w->reach && plots_ceiling(w->sim->world_seed, x, floor, z) - feet >= TUNE_HEADROOM;
}

/* The feet are a point on the land, but a body has a width, and what people
 * built is met with all of it: nobody walks along a wall with one arm inside,
 * or through an arrow slit. `up` lifts the hem over steps still to come. */
static bool slim_fits(const Walk *w, fx x, fx z, fx y, fx up)
{
    return !plots_box_solid(w->sim->world_seed, x, z, TUNE_BODY_SLIM, y + TUNE_STEP_UP + up, y + TUNE_NECK_HEIGHT);
}

/* Room for the body d further on from (x, z)? It keeps its shoulders off a wall, and
 * turns them only where the way goes on behind a narrow place. */
static bool body_fits(const Walk *w, fx x, fx z, bool turned, fx d, fx y, fx up)
{
    if (w->held) return true;
    if (turned) z += d; else x += d;
    if (!slim_fits(w, x, z, y, up)) return false;
    if (!plots_box_solid(w->sim->world_seed, x, z, w->wide, y + TUNE_SHOULDER_HEIGHT, y + TUNE_NECK_HEIGHT)) return true;
    for (i32 k = 1; k <= 2; ++k) {
        const fx on = d > 0 ? k * WORLD_BLOCK : -k * WORLD_BLOCK;
        if (!slim_fits(w, turned ? x : x + on, turned ? z + on : z, y, up + k * WORLD_BLOCK)) return false;
    }
    return true;
}

/* What carries the feet: the block under their middle, or one they still overlap. */
static fx footing(const Walk *w)
{
    fx top = floor_near(w, w->x, w->z);
    for (int k = 0; k < 4; ++k) {
        static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
        fx t = floor_near(w, w->x + DX[k] * TUNE_FOOT_REACH, w->z + DZ[k] * TUNE_FOOT_REACH);
        if (t > top && t <= w->y) top = t;
    }
    return top;
}

/* Moves by d along x, or along z when `turned`; `drift` is the way along the
 * other axis. A wall that ends a block or two off to the side is slid around:
 * walls that run askew are cut into many such corners, and doors have posts. */
static void walk_axis(Walk *w, bool turned, fx d, fx drift)
{
    if (d == 0) return;
    const fx toe = d > 0 ? TUNE_FOOT_REACH : -TUNE_FOOT_REACH, ahead = d + toe;
    fx *along = turned ? &w->z : &w->x, *across = turned ? &w->x : &w->z;
    #define OPEN(a, c) (turned ? is_open(w, w->x + (c), w->z + (a)) : is_open(w, w->x + (a), w->z + (c)))
    const bool cliff = world_block_top(w->sim->world_seed, turned ? w->x : w->x + ahead, turned ? w->z + ahead : w->z) > w->reach;
    for (int k = 0; k < (cliff ? 1 : 4); ++k) {   /* all of it, or part: right up to the wall */
        const fx part = d / (1 << k), front = part + toe;
        if (part == 0 || !OPEN(front, 0) || !OPEN(part, 0)) continue;   /* a post is thinner than a stride */
        const fx step = turned ? floor_near(w, w->x, w->z + front) : floor_near(w, w->x + front, w->z);
        if (!body_fits(w, w->x, w->z, turned, part, PG_MAX(w->y, step), 0)) continue;
        *along += part;
        step_onto(w, step);
        return;
    }
    for (int k = 0; k < 4; ++k) {
        const i32 side = k & 1 ? -1 : 1, blocks = 1 + k / 2;
        if (cliff && blocks > 1) break;
        if (drift * side < 0 && (cliff || 4 * fx_abs(drift) > fx_abs(d))) continue;
        const fx slide = side * fx_abs(d), past = side * blocks * WORLD_BLOCK;
        if (!OPEN(ahead, past) || !OPEN(0, slide + side * TUNE_FOOT_REACH)) continue;
        if (w->held && blocks > 1) break;
        if (!body_fits(w, turned ? w->x + past : w->x, turned ? w->z : w->z + past, turned, d, w->y, WORLD_BLOCK)) continue;
        if (!w->held && !slim_fits(w, turned ? w->x + slide : w->x, turned ? w->z : w->z + slide, w->y, 0)) continue;
        *across += slide;
        step_onto(w, floor_near(w, w->x, w->z));
        return;
    }
    #undef OPEN
    if (!cliff) return;
    if (turned) w->shut_z += d; else w->shut_x += d;
}

/* Whoever falls past a floor in this tick still lands on it. */
static fx walk_reach(Vec3fx from, Vec3fx to) { return PG_MAX(from.y, to.y + TUNE_STEP_UP); }

/* Somebody pushed, thrown or landed into the side of a wall: out of it again,
 * the shortest way, a little every tick. */
static void ease_out(Walk *w)
{
    const fx pace = FX_RATIO(4, 100);
    if (slim_fits(w, w->x, w->z, w->y, 0)) return;
    for (fx far = pace; far <= TUNE_BODY_SLIM + pace; far += pace)
        for (int k = 0; k < 8; ++k) {
            static const i32 DX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, DZ[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
            if (!slim_fits(w, w->x + DX[k] * far, w->z + DZ[k] * far, w->y, 0)) continue;
            if (!is_open(w, w->x + DX[k] * pace, w->z + DZ[k] * pace)) continue;
            w->x += DX[k] * pace;
            w->z += DZ[k] * pace;
            return;
        }
}

/* From `from` to e->pos over the blocks. Returns true when a wall is in the
 * way and the entity pushes against it rather than along it. */
static bool walk_blocks(const SimState *sim, Entity *e, Vec3fx from)
{
    const Vec3fx way = v3fx(e->pos.x - from.x, 0, e->pos.z - from.z);
    Walk w = { .sim = sim, .x = from.x, .y = e->pos.y, .z = from.z, .reach = walk_reach(from, e->pos),
               .grounded = e->kind != ENTITY_PLAYER || sim->player.grounded,
               .wide = PG_CLAMP(e->radius * 9 / 10, TUNE_BODY_SLIM, FX_RATIO(6, 10)) };
    w.held = !slim_fits(&w, w.x, w.z, w.y, 0);
    const i32 steps = 1 + PG_MAX(fx_abs(way.x), fx_abs(way.z)) / TUNE_FOOT_REACH;
    for (i32 i = 0; i < steps; ++i) {
        fx dx = way.x * (i + 1) / steps - way.x * i / steps, dz = way.z * (i + 1) / steps - way.z * i / steps;
        walk_axis(&w, false, dx, dz);
        walk_axis(&w, true, dz, dx);
    }
    ease_out(&w);
    e->pos = v3fx(w.x, w.y, w.z);
    fx shut = v3fx_length_xz(v3fx(w.shut_x, 0, w.shut_z));
    return shut > 0 && shut >= fx_mul(v3fx_length_xz(way), FX_RATIO(3, 4));
}

/* Up, down or on: what the blocks under the feet do to a mage ... */
static void stand_mage(SimState *sim, Entity *e, fx ground, bool wall)
{
    PlayerState *ps = &sim->player;
    if (wall) {   /* hand over hand; gravity takes its share before the next step */
        ps->grounded = 0;
        const fx climb = TUNE_CLIMB_SPEED * (100 + accessory_effects(ps->accessories).climb) / 100;
        e->vel.y = PG_MAX(e->vel.y, climb + TUNE_PLAYER_GRAVITY);
    } else if (ps->grounded) {
        if (e->pos.y - ground <= TUNE_STEP_DOWN) { e->pos.y = ground; return; }
        ps->grounded = 0;
        e->vel.y = 0;
    }
    if (e->pos.y > ground) return;
    e->pos.y = ground;
    if (e->vel.y > 0) return;
    e->vel.y = 0;
    ps->grounded = 1;
}

/* ... and to a monster, whose height is all it knows about climbing and falling. */
static void stand_mob(Entity *e, fx ground, bool wall)
{
    if (wall) e->pos.y = PG_MAX(e->pos.y, ground) + TUNE_CLIMB_SPEED;
    else if (e->pos.y - ground <= TUNE_STEP_DOWN) e->pos.y = ground;
    else e->pos.y = PG_MAX(e->pos.y - TUNE_MOB_FALL_SPEED, ground);
}

/* The camera and the crosshair ride on the smooth land while the mage walks,
 * and on the feet in the air, so that no step shakes the aim. */
static fx view_line(const SimState *sim, Vec3fx pos, bool grounded)
{
    if (sim->dungeon.active || !grounded) return pos.y;
    const fx land = world_height(sim->world_seed, pos.x, pos.z);
    if (pos.y > land + 2 * WORLD_BLOCK) return pos.y;   /* upstairs */
    return PG_CLAMP(land, pos.y - 2 * WORLD_BLOCK, pos.y + 2 * WORLD_BLOCK);
}

static void follow_view(SimState *sim, const Entity *e, Vec3fx from)
{
    PlayerState *ps = &sim->player;
    fx line = view_line(sim, e->pos, ps->grounded);
    /* at the pace of the slope or the jump, so that it does not lag; what a
     * block adds to that is made up slowly */
    if (!ps->grounded) ps->view_y += e->vel.y;
    else ps->view_y += PG_CLAMP(line - view_line(sim, from, true), -TUNE_VIEW_PACE, TUNE_VIEW_PACE);
    fx off = line - ps->view_y;
    ps->view_y = fx_abs(off) > TUNE_VIEW_SNAP ? line : ps->view_y + off / TUNE_VIEW_EASE;
}

/* On a bridge, a stair or an upper floor, not on the land. */
static bool on_built_floor(const SimState *sim, Vec3fx at)
{
    return plots_floor(sim->world_seed, at.x, at.y + TUNE_STEP_UP, at.z) > world_block_top(sim->world_seed, at.x, at.z) + WORLD_BLOCK;
}

void sim_move_and_collide(SimState *sim, Entity *e)
{
    const Vec3fx from = e->pos;
    e->pos = v3fx_add(e->pos, e->vel);
    if (e->vel.y > 0 && !sim->dungeon.active) {   /* a jump ends under the ceiling */
        fx highest = e->pos.y;
        for (int k = 0; k < 5; ++k) {   /* the middle of the head and its corners, unless a step beside the feet is all there is */
            const fx side = k < 4 ? TUNE_BODY_SLIM - 1 : 0;
            const fx over = plots_ceiling(sim->world_seed, from.x + (k & 1 ? side : -side), from.y, from.z + (k & 2 ? side : -side)) - TUNE_HEADROOM;
            if (k == 4) highest = PG_MIN(highest, PG_MAX(over, from.y));
            else if (over >= from.y) highest = PG_MIN(highest, over);
        }
        if (e->pos.y > highest) { e->pos.y = highest; e->vel.y = 0; }
    }

    /* Push out of solid neighbours, in array order (deterministic). */
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *o = &sim->entities[i];
        if (o == e || !(o->flags & ENTITY_FLAG_SOLID)) continue;
        if (e->kind == ENTITY_PLAYER && o->kind == ENTITY_PLAYER) continue;   /* mages never block each other */
        if (e->team == TEAM_MONSTER && o->kind == ENTITY_HAZARD) continue;    /* nor a cage the one who raised it */
        if (e->ai_state == AI_ACT && o->kind != ENTITY_HAZARD) continue;      /* nobody stops a rampage */
        Vec3fx d = v3fx_sub(e->pos, o->pos);
        d.y = 0;
        fx min_dist = e->radius + o->radius;
        fx dist = v3fx_length_xz(d);
        if (dist >= min_dist) continue;
        Vec3fx n = dist > 0 ? v3fx_normalize_xz(d) : v3fx(FX_ONE, 0, 0);
        e->pos = v3fx_add(e->pos, v3fx_scale(n, min_dist - dist));
        /* remove the velocity component going into the obstacle (slide) */
        fx into = v3fx_dot(e->vel, n);
        if (into < 0) e->vel = v3fx_sub(e->vel, v3fx_scale(n, into));
    }

    /* trees, rocks and walls of the generated world, or the dungeon's rock */
    if (sim->dungeon.active || !on_built_floor(sim, e->pos)) sim_resolve_terrain(sim, &e->pos, &e->vel, e->radius);
    else world_resolve_circle_above(sim->world_seed, &e->pos, &e->vel, e->radius, &sim->felled);
    bool wall = !sim->dungeon.active && walk_blocks(sim, e, from);
    fx ground = sim->dungeon.active ? sim->dungeon.map.floor_y
                                    : footing(&(Walk){ .sim = sim, .x = e->pos.x, .y = e->pos.y, .z = e->pos.z,
                                                      .reach = walk_reach(from, e->pos) });
    if (e->kind == ENTITY_PLAYER) stand_mage(sim, e, ground, wall);
    else                          stand_mob(e, ground, wall);
}

/* The altar stone blocks the mage (monsters slip past it: asking for
 * altars on every monster step would cost more than it is worth). */
static void collide_with_altar(SimState *sim, Entity *e)
{
    Altar a;
    fx min_dist = ALTAR_RADIUS + e->radius;
    if (sim->dungeon.active || !altar_within(sim->world_seed, e->pos.x, e->pos.z, min_dist, &a)) return;
    Vec3fx d = v3fx(e->pos.x - a.x, 0, e->pos.z - a.z);
    fx dist = v3fx_length_xz(d);
    Vec3fx n = dist > 0 ? v3fx_normalize_xz(d) : v3fx(FX_ONE, 0, 0);
    e->pos.x = a.x + fx_mul(n.x, min_dist);
    e->pos.z = a.z + fx_mul(n.z, min_dist);
    fx into = v3fx_dot(e->vel, n);
    if (into < 0) e->vel = v3fx_sub(e->vel, v3fx_scale(n, into));
    if (sim->player.grounded) e->pos.y = sim_floor_at(sim, e->pos);
}

/* Reflects the velocity about the surface normal and takes the bounce's
 * toll. Returns false when the bolt is spent and should fizzle. */
static bool bounce_projectile(SimState *sim, Entity *p, Vec3fx n)
{
    fx into = v3fx_dot(p->vel, n);
    if (into >= 0) return true;  /* already leaving the surface */
    p->vel    = v3fx_scale(v3fx_sub(p->vel, v3fx_scale(n, 2 * into)), TUNE_BOLT_RESTITUTION);
    p->damage = (i32)(((i64)p->damage * TUNE_BOLT_BOUNCE_DAMAGE_PERCENT + 50) / 100);
    p->bounces++;
    sim_push_event_flags(sim, SIM_EVENT_PROJECTILE_BOUNCE, p->pos, 0, sim_event_spell_flags(p->damage_type, p->cast_slot));
    return p->bounces <= TUNE_BOLT_MAX_BOUNCES && v3fx_length(p->vel) >= TUNE_BOLT_MIN_SPEED;
}

/* Only the grave bolt bounces; monster orbs burst on whatever they touch. */
static bool bounces(const Entity *p) { return p->spell == SPELL_GRAVE_BOLT; }

/* The side of a building's block that a bolt from `from` to `to` ran into. */
static Vec3fx wall_normal(const SimState *sim, Vec3fx from, Vec3fx to)
{
    const Vec3fx d = v3fx_sub(to, from);
    if (d.x != 0 && !sim_solid_at(sim, v3fx(from.x, to.y, to.z))) return v3fx(d.x > 0 ? -FX_ONE : FX_ONE, 0, 0);
    if (d.z != 0 && !sim_solid_at(sim, v3fx(to.x, to.y, from.z))) return v3fx(0, 0, d.z > 0 ? -FX_ONE : FX_ONE);
    return v3fx(0, d.y > 0 ? -FX_ONE : FX_ONE, 0);
}

/* Moves one sub-step and bounces off props, walls and the ground. */
static bool move_projectile(SimState *sim, Entity *p, fx fraction)
{
    const Vec3fx from = p->pos;
    p->pos = v3fx_add(p->pos, v3fx_scale(p->vel, fraction));
    if (!sim->dungeon.active && sim_solid_at(sim, p->pos)) {
        const Vec3fx n = wall_normal(sim, from, p->pos);
        p->pos = from;
        return bounces(p) && bounce_projectile(sim, p, n);
    }

    Vec3fx before = p->pos;
    if (sim->dungeon.active ? sim_resolve_terrain(sim, &p->pos, NULL, p->radius)
                            : world_resolve_circle_above(sim->world_seed, &p->pos, NULL, p->radius, &sim->felled)) {
        Vec3fx n = v3fx_normalize_xz(v3fx_sub(p->pos, before));
        if (n.x == 0 && n.z == 0) n = v3fx_normalize_xz(v3fx_sub(v3fx(0, 0, 0), p->vel));
        if (!bounces(p) || !bounce_projectile(sim, p, n)) return false;
    }

    fx ground = sim_land_at(sim, p->pos.x, p->pos.z);   /* the blocks of a building were asked above */
    if (ground > p->pos.y - p->radius) {
        p->pos.y = ground + p->radius;
        if (!bounces(p) || !bounce_projectile(sim, p, ground_normal(sim, p->pos.x, p->pos.z))) return false;
    }
    return true;
}

static void pop_projectile(SimState *sim, Entity *p)
{
    sim_push_event_flags(sim, SIM_EVENT_PROJECTILE_POP, p->pos, p->team, sim_event_spell_flags(p->damage_type, p->cast_slot));
    p->flags |= ENTITY_FLAG_REMOVE;
}

static void update_projectile(SimState *sim, Entity *p)
{
    if (p->timer_ticks == 0) { p->flags |= ENTITY_FLAG_REMOVE; return; }
    p->timer_ticks--;
    if (p->bounces > 0) p->vel.y -= TUNE_BOLT_GRAVITY;  /* fresh bolts fly level */

    /* Sub-steps no longer than the bolt's radius, so it cannot pass through
     * a trunk or the far side of a ridge in one tick. */
    fx speed = v3fx_length(p->vel);
    i32 steps = 1 + fx_div(speed, p->radius) / FX_ONE;
    if (steps > 4) steps = 4;
    fx fraction = FX_ONE / steps;
    for (i32 i = 0; i < steps; ++i) {
        if (!move_projectile(sim, p, i == steps - 1 ? FX_ONE - fraction * (steps - 1) : fraction)) {
            pop_projectile(sim, p);
            return;
        }
    }

    /* First thing touched in array order gets hit. Projectiles fly through
     * their own side, so bolts pass the player's skeletons. */
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *o = &sim->entities[i];
        if (o == p || o->id == p->owner_id || o->kind == ENTITY_PROJECTILE) continue;
        if (o->team != TEAM_NEUTRAL && o->team == p->team) continue;
        bool blocks = (o->flags & ENTITY_FLAG_SOLID) || sim_is_alive_target(o);
        if (!blocks) continue;
        if (p->pos.y + p->radius < o->pos.y || p->pos.y - p->radius > o->pos.y + o->height) continue;
        Vec3fx d = v3fx_sub(p->pos, o->pos);
        d.y = 0;
        if (v3fx_length_xz(d) >= p->radius + o->radius) continue;

        if (sim_is_hostile((Team)p->team, o)) sim_apply_damage(sim, o, sim_entity_hit(p));
        pop_projectile(sim, p);
        return;
    }
}

static void update_dummy(SimState *sim, Entity *e)
{
    if (e->hit_flash_ticks > 0) e->hit_flash_ticks--;
    if (!(e->flags & ENTITY_FLAG_DOWNED)) { sim_update_conditions(sim, e); return; }
    e->burn_ticks = e->chill_ticks = e->shock_ticks = e->freeze_ticks = 0;  /* gets up clean */
    e->burn_pulse = 0;
    e->chill = e->shock = 0;
    e->frozen_more = 0;
    if (e->timer_ticks > 0 && --e->timer_ticks > 0) return;

    e->flags  = (u16)((e->flags & ~ENTITY_FLAG_DOWNED) | ENTITY_FLAG_SOLID);
    e->health = e->max_health;
    e->pos    = e->home;
}

static Item *first_free_bag_slot(PlayerState *ps)
{
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i)
        if (!ps->bag[i].present) return &ps->bag[i];
    return NULL;
}

/* A lodestone only pulls what would be picked up. */
static bool has_room_for(SimState *sim, const Entity *loot)
{
    if (loot->rune.kind == SRUNE_NONE)
        return loot_filter_accepts(sim->player.loot_filter, &loot->item) && first_free_bag_slot(&sim->player);
    for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i)
        if (sim->player.rune_pouch[i].kind == SRUNE_NONE) return true;
    return false;
}

static void update_loot(SimState *sim, Entity *loot)
{
    if (loot->timer_ticks == 0 || --loot->timer_ticks == 0) { loot->flags |= ENTITY_FLAG_REMOVE; return; }

    const Entity *player = sim_player(sim);
    Vec3fx d = v3fx_sub(loot->pos, player->pos);
    if (fx_abs(d.y) > FX_INT(4)) return;   /* loot left up in the forest while the mage is below */
    d.y = 0;
    const fx far = v3fx_length_xz(d);
    if (far >= loot->radius + player->radius) {
        if (sim_player_alive(sim) && far <= FX_INT(accessory_effects(sim->player.accessories).magnet) && has_room_for(sim, loot)) {
            loot->pos = v3fx_sub(loot->pos, v3fx_scale(v3fx_normalize_xz(d), PG_MIN(ACCESSORY_MAGNET_SPEED, far)));
            loot->pos.y = sim_floor_at(sim, v3fx(loot->pos.x, player->pos.y, loot->pos.z));
        }
        return;
    }

    if (loot->rune.kind != SRUNE_NONE) {
        SpellRune *pouch = sim->player.rune_pouch;
        for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i) {
            if (pouch[i].kind != SRUNE_NONE) continue;
            pouch[i] = loot->rune;
            sim_push_event(sim, SIM_EVENT_RUNE_PICKUP, loot->pos, loot->rune.rarity);
            loot->flags |= ENTITY_FLAG_REMOVE;
            return;
        }
        return;  /* pouch full: it stays on the ground */
    }

    if (!loot_filter_accepts(sim->player.loot_filter, &loot->item)) return;  /* filtered: left lying */
    Item *space = first_free_bag_slot(&sim->player);
    if (!space) return;  /* bag full: it stays on the ground */
    *space = loot->item;
    sim_push_event(sim, SIM_EVENT_LOOT_PICKUP, loot->pos, loot->item.rarity);
    loot->flags |= ENTITY_FLAG_REMOVE;
}

/* --------------------------------------------------------------- progression */

const char *perk_name(PerkId perk)
{
    switch (perk) {
    case PERK_VITALITY: return "Vitality";
    case PERK_SWIFT: return "Swift";
    case PERK_POTENCY: return "Potency";
    case PERK_HASTE: return "Haste";
    case PERK_CRIT: return "Deadeye";
    case PERK_REACH: return "Reach";
    case PERK_GREED: return "Greed";
    case PERK_WARD: return "Ward";
    case PERK_LEECH: return "Lifedrinker";
    case PERK_BLOODRUSH: return "Bloodrush Mastery";
    default: return "None";
    }
}

const char *perk_text(PerkId perk)
{
    switch (perk) {
    case PERK_VITALITY: return "+18 max health";
    case PERK_SWIFT: return "+8% move speed";
    case PERK_POTENCY: return "+12% damage";
    case PERK_HASTE: return "+10% cast speed";
    case PERK_CRIT: return "+6% crit chance";
    case PERK_REACH: return "+12% spell area";
    case PERK_GREED: return "+15% item rarity";
    case PERK_WARD: return "+5% all resistances";
    case PERK_LEECH: return "Hits leech 5% as health";
    case PERK_BLOODRUSH: return "Bloodrush holds 2 more stacks";
    default: return "";
    }
}

const char *camp_upgrade_name(u32 upgrade)
{
    switch ((CampUpgrade)upgrade) {
    case CAMP_FORGE: return "Forge";
    case CAMP_WARD: return "Ward";
    case CAMP_REST: return "Rest";
    default: return "Camp";
    }
}

static void sim_generate_perk_choices(SimState *sim)
{
    PlayerState *ps = &sim->player;
    if (ps->perk_pending) return;
    u32 years = age_years_lived(sim->tick);
    Rng r;
    rng_seed(&r, rng_derive_seed(sim->seed, "perks") ^ (years * 0x9E3779B9u), years + 7u);
    PerkId pool[PERK_COUNT];
    int n = 0;
    for (PerkId id = PERK_VITALITY; id < PERK_COUNT; ++id)
        if (!(ps->perks_mask & (1u << id))) pool[n++] = id;
    ps->perk_options[0] = ps->perk_options[1] = ps->perk_options[2] = PERK_NONE;
    int chosen = 0;
    for (int i = 0; i < 3 && i < n; ++i) {
        int pick = rng_range(&r, 0, n - 1 - i);
        ps->perk_options[i] = (u8)pool[pick];
        pool[pick] = pool[n - 1 - i];
        chosen++;
    }
    ps->perk_pending = chosen > 0 ? 1u : 0u;
}

static void sim_choose_perk(SimState *sim, u32 choice)
{
    PlayerState *ps = &sim->player;
    if (!ps->perk_pending || choice >= 3) return;
    PerkId id = (PerkId)ps->perk_options[choice];
    if (id > PERK_NONE && id < PERK_COUNT && !(ps->perks_mask & (1u << id))) {
        ps->perks_mask |= 1u << id;
        sim_push_event(sim, SIM_EVENT_PERK, sim_player(sim)->pos, (i32)id);
    }
    ps->perk_pending = 0;
    ps->perk_options[0] = ps->perk_options[1] = ps->perk_options[2] = PERK_NONE;
}

u32 sim_camp_upgrade_cost(const SimState *sim, u32 upgrade)
{
    if (upgrade >= CAMP_COUNT) return UINT32_MAX;
    u32 lvl = sim->player.camp_level[upgrade];
    if (lvl >= 3) return UINT32_MAX;
    return PLAYER_CAMP_GOLD_BASE * (lvl + 1u) * (lvl + 2u) / 2u;
}

static void sim_camp_upgrade(SimState *sim, u32 upgrade)
{
    PlayerState *ps = &sim->player;
    if (upgrade >= CAMP_COUNT || !sim_player_at_camp(sim)) return;
    u32 cost = sim_camp_upgrade_cost(sim, upgrade);
    if (cost == UINT32_MAX || (ps->gold != UINT32_MAX && ps->gold < cost)) return;
    if (ps->gold != UINT32_MAX) ps->gold -= cost;
    u32 lvl = ++ps->camp_level[upgrade];
    sim_push_event(sim, SIM_EVENT_CAMP, sim_player(sim)->pos, (i32)(upgrade | (lvl << 8)));
}

static void record_discoveries(SimState *sim)
{
    PlayerState *ps = &sim->player;
    if (sim->dungeon.active) {
        ps->discoveries |= DISC_DUNGEON;
        return;
    }
    const Entity *p = sim_player(sim);
    switch (world_biome(sim->world_seed, p->pos.x, p->pos.z)) {
    case WORLD_BIOME_MOOR: ps->discoveries |= DISC_BIOME_MOOR; break;
    case WORLD_BIOME_GROVE: ps->discoveries |= DISC_BIOME_GROVE; break;
    case WORLD_BIOME_THICKET: ps->discoveries |= DISC_BIOME_THICKET; break;
    default: ps->discoveries |= DISC_BIOME_WOODLAND; break;
    }
    CorruptionSample c = world_corruption(sim->world_seed, p->pos.x, p->pos.z);
    if (c.strength >= TUNE_CORRUPT_PACK_STRENGTH) {
        if (c.kind == CORRUPTION_BLIGHT) ps->discoveries |= DISC_BLIGHT;
        if (c.kind == CORRUPTION_HEX) ps->discoveries |= DISC_HEX;
    }
}

static void clear_bounty(SimState *sim)
{
    PlayerState *ps = &sim->player;
    ps->bounty_kind = BOUNTY_NONE;
    ps->bounty_subtype = 0;
    ps->bounty_cell_x = ps->bounty_cell_z = 0;
    ps->bounty_x = ps->bounty_z = 0;
    ps->bounty_expires_tick = 0;
    ps->bounty_reward_gold = 0;
    sim->camp.contract_bonus = 0;   /* a contract covers one bounty, won or lost */
}

static void set_bounty(SimState *sim, BountyKind kind, u8 subtype, fx x, fx z, i32 cell_x, i32 cell_z, u32 reward)
{
    PlayerState *ps = &sim->player;
    ps->bounty_kind = (u8)kind;
    ps->bounty_subtype = subtype;
    ps->bounty_x = x;
    ps->bounty_z = z;
    ps->bounty_cell_x = cell_x;
    ps->bounty_cell_z = cell_z;
    ps->bounty_expires_tick = sim->tick + TUNE_BOUNTY_DURATION_TICKS;
    ps->bounty_reward_gold = reward + reward * sim->camp.contract_bonus / 100u;   /* Anselm's contract */
    sim_push_event_flags(sim, SIM_EVENT_BOUNTY, v3fx(x, sim_ground_at(sim, x, z), z), (i32)kind, 0);
}

static void complete_bounty(SimState *sim)
{
    PlayerState *ps = &sim->player;
    if (ps->bounty_kind == BOUNTY_NONE) return;
    u8 kind = ps->bounty_kind;
    u32 reward = ps->bounty_reward_gold;
    if (ps->gold != UINT32_MAX) ps->gold += reward;
    sim_push_event_flags(sim, SIM_EVENT_BOUNTY, sim_player(sim)->pos, (i32)kind, (u16)PG_MIN(reward, 0xFFFFu));
    if (kind == BOUNTY_ELITE) sim_drop_spell_rune(sim, sim_player(sim)->pos, 100u);
    else if (kind == BOUNTY_CRYPT) sim_drop_spell_rune(sim, sim_player(sim)->pos, 70u);
    clear_bounty(sim);
    sim->next_bounty_tick = sim->tick + 60u * 5u;
}

void sim_bounty_on_kill(SimState *sim, const Entity *mob)
{
    PlayerState *ps = &sim->player;
    if (ps->bounty_kind != BOUNTY_CORRUPTION || mob->corruption != ps->bounty_subtype) return;
    if (sim_distance_xz(mob->pos, v3fx(ps->bounty_x, 0, ps->bounty_z)) <= FX_INT(80))
        complete_bounty(sim);
}

void sim_update_objectives(SimState *sim)
{
    PlayerState *ps = &sim->player;
    record_discoveries(sim);
    if (ps->campaign_won) return;
    if (ps->bounty_kind != BOUNTY_NONE) {
        if (sim->tick > ps->bounty_expires_tick) {
            clear_bounty(sim);
            sim->next_bounty_tick = sim->tick + 60u;
            return;
        }
        bool done = false;
        switch ((BountyKind)ps->bounty_kind) {
        case BOUNTY_ELITE:
            done = sim_encounter_state(sim, ps->bounty_cell_x, ps->bounty_cell_z) == ENCOUNTER_STATE_CLEARED;
            break;
        case BOUNTY_CRYPT: {
            const SiteRecord *r = sim_site_record(sim, ps->bounty_cell_x, ps->bounty_cell_z);
            done = r && (r->flags & SITE_FLAG_CLEARED);
            break;
        }
        case BOUNTY_DESCEND:
            done = sim->dungeon.active && sim->dungeon.cell_x == ps->bounty_cell_x && sim->dungeon.cell_z == ps->bounty_cell_z;
            break;
        default: break;
        }
        if (done) complete_bounty(sim);
        return;
    }
    if (sim->tick < sim->next_bounty_tick || !sim_player_alive(sim) || sim->dungeon.active) return;
    const Entity *p = sim_player(sim);
    fx best = FX_INT(180);
    WorldEncounter best_enc = { 0 };
    bool found_enc = false;
    i32 ecx = world_encounter_coord(p->pos.x), ecz = world_encounter_coord(p->pos.z);
    for (i32 dz = -4; dz <= 4; ++dz) {
        for (i32 dx = -4; dx <= 4; ++dx) {
            WorldEncounter cand = world_encounter_candidate(sim->world_seed, ecx + dx, ecz + dz);
            if (cand.kind != WORLD_ENCOUNTER_ELITE) continue;
            if (sim_encounter_state(sim, ecx + dx, ecz + dz) == ENCOUNTER_STATE_CLEARED) continue;
            WorldEncounter w = world_encounter(sim->world_seed, ecx + dx, ecz + dz);
            if (w.kind != WORLD_ENCOUNTER_ELITE) continue;
            fx d = sim_distance_xz(p->pos, v3fx(w.x, 0, w.z));
            if (d < best) { best = d; best_enc = w; found_enc = true; }
        }
    }
    if (found_enc) {
        set_bounty(sim, BOUNTY_ELITE, (u8)WORLD_ENCOUNTER_ELITE, best_enc.x, best_enc.z,
                   best_enc.cell_x, best_enc.cell_z, 130u);
        return;
    }
    best = FX_INT(220);
    Site best_site = { 0 };
    bool found_site = false;
    i32 scx = world_site_cell(p->pos.x), scz = world_site_cell(p->pos.z);
    for (i32 dz = -2; dz <= 2; ++dz) {
        for (i32 dx = -2; dx <= 2; ++dx) {
            Site s = world_site(sim->world_seed, scx + dx, scz + dz);
            if (s.kind != SITE_CRYPT) continue;
            const SiteRecord *r = sim_site_record(sim, scx + dx, scz + dz);
            if (r && (r->flags & SITE_FLAG_CLEARED)) continue;
            fx d = sim_distance_xz(p->pos, v3fx(s.x, 0, s.z));
            if (!found_site || d < best) { best = d; best_site = s; found_site = true; }
        }
    }
    if (found_site) {
        bool descend = ps->sigils < TUNE_SIGILS_REQUIRED && ((sim->tick / TUNE_BOUNTY_DURATION_TICKS) + ps->kills) % 2u == 0;
        set_bounty(sim, descend ? BOUNTY_DESCEND : BOUNTY_CRYPT, descend ? 0u : 1u,
                   best_site.x, best_site.z, best_site.cell_x, best_site.cell_z,
                   ps->sigils >= TUNE_SIGILS_REQUIRED ? 160u : 110u);
        return;
    }
    best = FX_INT(200);
    fx bx = 0, bz = 0;
    u8 bkind = CORRUPTION_NONE;
    bool found_corr = false;
    for (i32 oz = -160; oz <= 160; oz += 16) {
        for (i32 ox = -160; ox <= 160; ox += 16) {
            fx x = p->pos.x + FX_INT(ox), z = p->pos.z + FX_INT(oz);
            CorruptionSample cs = world_corruption(sim->world_seed, x, z);
            if (cs.kind == CORRUPTION_NONE || cs.strength < FX_RATIO(75, 100)) continue;
            fx d = sim_distance_xz(p->pos, v3fx(x, 0, z));
            if (!found_corr || d < best) { best = d; bx = x; bz = z; bkind = cs.kind; found_corr = true; }
        }
    }
    if (found_corr) {
        set_bounty(sim, BOUNTY_CORRUPTION, bkind, bx, bz,
                   world_encounter_coord(bx), world_encounter_coord(bz), 80u);
        return;
    }
    sim->next_bounty_tick = sim->tick + 60u * 5u;
}

/* --------------------------------------------------------------- commands */

/* Into the first free place. Worn already, or no place left: it stays in the bag. */
static void wear_accessory(SimState *sim, Item *bagged)
{
    PlayerState *ps = &sim->player;
    if (accessory_worn(ps->accessories, (AccessoryId)bagged->accessory)) return;
    for (u32 i = 0; i < sim_accessory_slots(sim); ++i) {
        if (ps->accessories[i].present) continue;
        ps->accessories[i] = *bagged;
        *bagged = (Item){ 0 };
        return;
    }
}

static void take_off(PlayerState *ps, Item *worn)
{
    Item *space = worn->present ? first_free_bag_slot(ps) : NULL;
    if (!space) return;
    *space = *worn;
    *worn  = (Item){ 0 };
}

static void handle_command(SimState *sim, const SimInput *in)
{
    PlayerState *ps = &sim->player;
    u32 arg = in->command_arg;

    switch ((SimCommand)in->command) {
    case CMD_NONE:
        break;
    case CMD_EQUIP:
        if (arg < PLAYER_BAG_SIZE && ps->bag[arg].present && ps->bag[arg].slot == ITEM_SLOT_ACCESSORY) {
            wear_accessory(sim, &ps->bag[arg]);
        } else if (arg < PLAYER_BAG_SIZE && ps->bag[arg].present) {
            Item *slot = &ps->equipped[ps->bag[arg].slot];
            Item tmp = *slot;      /* swap: the old item goes back into the bag */
            *slot = ps->bag[arg];
            ps->bag[arg] = tmp;
        }
        break;
    case CMD_UNEQUIP:
        if (arg < ITEM_SLOT_COUNT) take_off(ps, &ps->equipped[arg]);
        else if (arg < ITEM_SLOT_COUNT + ACCESSORY_SLOTS) take_off(ps, &ps->accessories[arg - ITEM_SLOT_COUNT]);
        break;
    case CMD_DISCARD:
        if (arg < PLAYER_BAG_SIZE) ps->bag[arg] = (Item){ 0 };
        break;
    case CMD_LOOT_FILTER:
        ps->loot_filter = (u8)arg;
        break;
    case CMD_SOCKET_RUNE: {
        u32 socket = arg >> 4, rune = arg & 0xF;
        if (socket >= sim_rune_sockets(sim) || rune == RUNE_NONE || rune >= RUNE_COUNT) break;
        /* each rune can be socketed once: move it if it is already elsewhere */
        for (u32 i = 0; i < AGE_MAX_RUNE_SOCKETS; ++i)
            if (ps->rune_sockets[i] == rune) ps->rune_sockets[i] = RUNE_NONE;
        ps->rune_sockets[socket] = (u8)rune;
        break;
    }
    case CMD_UNSOCKET_RUNE:
        if (arg < AGE_MAX_RUNE_SOCKETS) ps->rune_sockets[arg] = RUNE_NONE;
        break;
    case CMD_ALTAR_SPELL:
        if (arg < PLAYER_SPELL_SLOTS) ps->altar_spell = (u8)arg;
        break;
    case CMD_ALTAR_INSCRIBE:
        sim_altar_inscribe(sim, arg, false);
        break;
    case CMD_ALTAR_INSCRIBE_FLIPPED:
        sim_altar_inscribe(sim, arg, true);
        break;
    case CMD_ALTAR_REMOVE:
        sim_altar_remove(sim, arg);
        break;
    case CMD_DISCARD_SPELL_RUNE:
        if (arg < SPELLCRAFT_POUCH_SIZE) ps->rune_pouch[arg] = (SpellRune){ 0 };
        break;
    case CMD_CHOOSE_PERK:
        sim_choose_perk(sim, arg);
        break;
    case CMD_CAMP_UPGRADE:
        sim_camp_upgrade(sim, arg);
        break;
    case CMD_FORGE_SPELL:
        sim_forge_spell(sim, arg);
        break;
    case CMD_DEBUG:
        if (sim->debug_unlocks) sim_debug_command(sim, arg);
        break;
    case CMD_ALTAR_LEARN:
        sim_altar_learn(sim, arg);
        break;
    case CMD_VILLAGER:
        village_command(sim, arg);
        break;
    case CMD_ERRAND:
        village_errand_command(sim, arg);
        break;
    case CMD_CRAFT:
        sim_craft_item(sim, arg);
        break;
    case CMD_BUY_MATERIAL:
    case CMD_SELL_MATERIAL:
        sim_trade_material(sim, arg, in->command == CMD_BUY_MATERIAL);
        break;
    case CMD_CHOOSE_SPELL:
        sim_choose_spell(sim, arg);
        break;
    case CMD_CAMP_NPC:
        camp_npc_command(sim, arg);
        break;
    case CMD_AETHRAN_CAST: {
        AethranProgram *program = NULL;
        AethranError error = { 0 };
        if (aethran_compile(in->aethran_source, &program, &error) == AETHRAN_OK) {
            AethranResources resources = { sim->player.aethran_energy };
            if (aethran_execute(program, sim, &resources, &error) == AETHRAN_OK)
                sim->player.aethran_energy = resources.energy;
        }
        aethran_free(program);
        break;
    }
    }
}

/* Max health follows the stats. A full-health player stays full when it grows. */
/* Copies the stats that monsters' hits read onto the player's entity, so
 * sim_apply_damage treats the player like any other target. */
static void sync_player_stats(SimState *sim, const ModifierList *mods)
{
    Entity *e = &sim->entities[sim->player.entity_index];
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t) {
        fx res = character_stat(mods, damage_type_res_stat((DamageType)t));
        e->resist[t] = (i8)fx_to_int(fx_mul(res, FX_INT(100)) + FX_HALF);
    }

    i32 new_max = fx_to_int(character_stat(mods, STAT_MAX_HEALTH));
    bool was_full = e->health >= e->max_health;
    e->max_health = new_max;
    if (e->health <= 0) return;  /* the dead stay dead */
    if (was_full || e->health > new_max) e->health = new_max;
    if (sim->tick % TUNE_PLAYER_REGEN_TICKS == 0 && e->health < e->max_health) {
        e->health = PG_MIN(e->health + 1 + accessory_effects(sim->player.accessories).regen, e->max_health);
        u8 rest = sim->player.camp_level[CAMP_REST];
        if (rest && sim_player_at_camp(sim)) e->health = PG_MIN(e->health + rest, e->max_health);
    }
}

void sim_remove_flagged(SimState *sim)
{
    u32 write = 0;
    for (u32 read = 0; read < sim->entity_count; ++read) {
        if (sim->entities[read].flags & ENTITY_FLAG_REMOVE) continue;
        if (write != read) sim->entities[write] = sim->entities[read];
        write++;
    }
    /* clear the tail so stale data can never leak into a hash or a reuse */
    memset(&sim->entities[write], 0, (sim->entity_count - write) * sizeof sim->entities[0]);
    sim->entity_count = write;
}

/* -------------------------------------------------------------------- step */

static void step_mage(SimState *sim, const SimInput *input)
{
    handle_command(sim, input);

    ModifierList mods;
    character_modifiers(sim, &mods);
    sync_player_stats(sim, &mods);

    if (sim_player_alive(sim)) {
        update_player_movement(sim, input, &mods);
        if (sim->player.dash_ticks_left > 0) sim_accessory_dash(sim);
        sim_update_player_spells(sim, input, &mods);
    }
}

void sim_step(SimState *sim, const SimInput *inputs)
{
    u32 first_event = sim->event_count;
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        sim_select_player(sim, seat);
        step_mage(sim, &inputs[seat]);
    }
    sim_update_fallen(sim);
    sim_update_sites(sim);
    sim_update_scars(sim);
    if (!sim->dungeon.active) {
        sim_update_spawner(sim);
        sim_update_dread(sim);
    }
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        sim_select_player(sim, seat);
        sim_update_objectives(sim);
    }
    sim_select_player(sim, 0);
    camp_npc_update(sim);
    sim_update_puzzles(sim);

    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *e = &sim->entities[i];
        if (e->team == TEAM_PLAYER) sim_select_player(sim, e->seat);
        else if (e->kind == ENTITY_MOB || e->kind == ENTITY_LOOT) sim_select_nearest(sim, e->pos);
        switch ((EntityKind)e->kind) {
        case ENTITY_PROJECTILE:
            update_projectile(sim, e);
            break;
        case ENTITY_TRAINING_DUMMY:
            update_dummy(sim, e);
            break;
        case ENTITY_PLAYER: {
            if (e->hit_flash_ticks > 0) e->hit_flash_ticks--;
            Vec3fx from = e->pos;
            if (e->vel.x != 0 || e->vel.y != 0 || e->vel.z != 0 || !sim->player.grounded) {
                sim_move_and_collide(sim, e);
                collide_with_altar(sim, e);
            }
            follow_view(sim, e, from);
            break;
        }
        case ENTITY_LOOT:
            update_loot(sim, e);
            break;
        case ENTITY_MOB:
            sim_update_mob(sim, e);
            break;
        case ENTITY_STRIKE:
            sim_update_strike(sim, e);
            break;
        case ENTITY_ZONE:
            sim_update_zone(sim, e);
            break;
        case ENTITY_HAZARD:
            sim_update_hazard(sim, e);
            break;
        case ENTITY_CORPSE:
            sim_update_corpse(e);
            break;
        case ENTITY_PUZZLE:
        case ENTITY_NONE:
            break;
        }
    }

    sim_remove_flagged(sim);
    sim_select_player(sim, 0);
    sim_update_quests(sim, first_event);
    village_update(sim, first_event);
    sim->tick++;
    if (sim->tick % AGE_TICKS_PER_YEAR == 0) {
        for (u32 seat = 0; seat < sim->player_count; ++seat) {
            sim_select_player(sim, seat);
            sim_push_event(sim, SIM_EVENT_AGE_UP, sim_player(sim)->pos, (i32)age_from_ticks(sim->tick).years);
            sim_generate_perk_choices(sim);
        }
        sim_select_player(sim, 0);
    }
}

/* -------------------------------------------------------------------- hash */

static void hash_vec(Hasher *h, Vec3fx v) { hasher_i32(h, v.x); hasher_i32(h, v.y); hasher_i32(h, v.z); }

static void hash_item(Hasher *h, const Item *it)
{
    hasher_u8(h, it->present);
    if (!it->present) return;
    hasher_u8(h, it->slot);
    hasher_u8(h, it->rarity);
    hasher_u8(h, it->affix_count);
    hasher_u32(h, it->item_level);
    hasher_u8(h, it->relic);
    hasher_u8(h, it->armor);
    hasher_u8(h, it->accessory);
    for (u32 i = 0; i < it->affix_count; ++i) {
        hasher_u16(h, it->affixes[i].affix);
        hasher_i32(h, it->affixes[i].value);
    }
}

static void hash_rune(Hasher *h, const SpellRune *r)
{
    hasher_u8(h, r->kind);
    hasher_u8(h, r->rarity);
    hasher_u16(h, r->power);
    hasher_u8(h, r->flipped);
}

static void hash_entity(Hasher *h, const Entity *e)
{
    hasher_u32(h, e->id);
    hasher_u16(h, e->kind);
    hasher_u16(h, e->flags);
    hash_vec(h, e->pos);
    hash_vec(h, e->vel);
    hash_vec(h, e->home);
    hasher_u16(h, e->yaw);
    hasher_u16(h, e->hit_flash_ticks);
    hasher_i32(h, e->radius);
    hasher_i32(h, e->height);
    hasher_i32(h, e->health);
    hasher_i32(h, e->max_health);
    hasher_u32(h, e->timer_ticks);
    hasher_u32(h, e->owner_id);
    hasher_u16(h, e->spell);
    hasher_u16(h, e->crit);
    hasher_i32(h, e->damage);
    hasher_u16(h, e->bounces);
    hasher_u8(h, e->team);
    hasher_u8(h, e->mob_kind);
    hasher_u8(h, e->ai_state);
    hasher_u8(h, e->corruption);
    hasher_u8(h, e->damage_type);
    hasher_u8(h, e->penetration);
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t) hasher_u8(h, (u8)e->resist[t]);
    hasher_u8(h, e->elite);
    hasher_u8(h, e->encounter_active);
    hasher_i32(h, e->encounter_x);
    hasher_i32(h, e->encounter_z);
    hasher_u16(h, e->affixes);
    hasher_i32(h, e->ward);
    hasher_i32(h, e->ward_max);
    hasher_u16(h, e->ward_idle);
    hasher_u16(h, e->elite_timer);
    hasher_u32(h, e->target_id);
    hasher_u32(h, e->life_ticks);
    hash_item(h, &e->item);
    hash_rune(h, &e->rune);
    hasher_u8(h, e->cast_slot);
    hasher_u8(h, e->hit_flags);
    hasher_u8(h, e->chill);
    hasher_u8(h, e->shock);
    hasher_u16(h, e->chill_ticks);
    hasher_u16(h, e->shock_ticks);
    hasher_u16(h, e->freeze_ticks);
    hasher_u16(h, e->stagger_ticks);
    hasher_u16(h, e->frozen_more);
    hasher_u16(h, e->burn_ticks);
    hasher_i32(h, e->burn_pulse);
    hasher_u8(h, e->boss_phase);
    hasher_u8(h, e->boss_move);
    hasher_u8(h, e->boss_combo);
    hasher_u8(h, e->boss_last_move);
    hasher_u16(h, e->boss_cooldown);
    hasher_u16(h, e->boss_aim_lock);
    hasher_u16(h, e->hazard_arm);
    hasher_u16(h, e->surge_ticks);
}

static void hash_generated_spell(Hasher *h, const GeneratedSpell *g)
{
    hasher_u8(h, g->present);
    for (int i = 0; i < 36; ++i) hasher_u8(h, (u8)g->name[i]);
    hasher_u8(h, g->shape);
    hasher_u8(h, g->damage_type);
    hasher_u8(h, g->tier);
    hasher_u8(h, g->gene);
    hasher_u8(h, g->gene_power);
    hasher_i32(h, g->damage);
    hasher_u32(h, g->cooldown_ticks);
    hasher_u32(h, g->cast_anim_ticks);
    hasher_i32(h, g->range);
    hasher_i32(h, g->cast_range);
    hasher_i32(h, g->cone_cos);
    hasher_i32(h, g->projectile_speed);
    hasher_i32(h, g->projectile_radius);
    hasher_u32(h, g->projectile_life_ticks);
    hasher_u32(h, g->delay_ticks);
    hasher_u32(h, g->summon_life_ticks);
    hasher_u32(h, g->summon_limit);
    hasher_u16(h, g->summon_kind);
    hasher_u16(h, g->corpse_health_percent);
}

static void hash_puzzle(Hasher *h, const PuzzleState *p)
{
    hasher_u8(h, p->site.kind);   /* the rest of the site follows from its cell */
    hasher_u8(h, p->site.place);
    hasher_i32(h, p->site.cell_x);
    hasher_i32(h, p->site.cell_z);
    hasher_u8(h, p->solved);
    hasher_u8(h, p->count);
    hasher_u8(h, p->phase);
    hasher_u8(h, p->round);
    hasher_u8(h, p->step);
    hasher_u8(h, p->asleep);
    hasher_u32(h, p->clock);
    for (u32 i = 0; i < p->count; ++i) {
        hasher_u8(h, p->piece[i]);
        hasher_u16(h, p->rest[i]);
        hasher_u16(h, p->glow[i]);
    }
    hasher_u32(h, p->attempt);
    hasher_u32(h, p->solved_count);
    for (u32 i = 0; i < PG_MIN(p->solved_count, (u32)SIM_MAX_PUZZLE_RECORDS); ++i) {
        hasher_u8(h, p->records[i].place);
        hasher_i32(h, p->records[i].cell_x);
        hasher_i32(h, p->records[i].cell_z);
    }
}

static void hash_quests(Hasher *h, const QuestLog *log)
{
    hasher_u64(h, log->book_hash);
    hasher_u32(h, log->elites_seen);
    hasher_u16(h, log->said);
    hasher_u32(h, log->said_tick);
    for (u32 i = 0; i < QUEST_MAX; ++i) {
        const QuestProgress *q = &log->quest[i];
        if (q->status == QUEST_WAITING) continue;
        hasher_u8(h, (u8)i);
        hasher_u8(h, q->status);
        hasher_u8(h, q->step);
        hasher_u8(h, q->marked);
        hasher_u16(h, q->count);
        hasher_i32(h, q->mark_x);
        hasher_i32(h, q->mark_z);
    }
}

static void hash_view(Hasher *h, PlayerSeatView v)
{
    hasher_u16(h, v.camera_yaw);
    hasher_u16(h, (u16)v.camera_pitch);
    hasher_u8(h, (u8)v.camera_shoulder);
}

static void hash_player(Hasher *h, const PlayerState *ps)
{
    hasher_u32(h, ps->entity_index);
    hasher_u32(h, ps->dash_ticks_left);
    hasher_u32(h, ps->dash_cooldown_left);
    hasher_u8(h, ps->grounded);
    hasher_i32(h, ps->view_y);
    hasher_u8(h, ps->dash_attack_used);
    hasher_u8(h, ps->combo_step);
    hasher_u32(h, ps->combo_ticks_left);
    hasher_u8(h, ps->cast_combo);
    hasher_u8(h, ps->cast_dash);
    hasher_u8(h, ps->cast_weave);
    hasher_u32(h, ps->cast_lock_ticks);
    for (int i = 0; i < PLAYER_WEAVE_QUEUE; ++i) {
        hasher_u8(h, ps->weave_queue[i]);
        hasher_u8(h, ps->weave_queue_ticks[i]);
    }
    hasher_u8(h, ps->weave_count);
    hasher_u8(h, ps->weave_last_spell);
    hasher_u32(h, ps->weave_ticks_left);
    hasher_u8(h, ps->weave_chain);
    hasher_u8(h, ps->fury_stacks);
    hasher_u32(h, ps->fury_ticks_left);
    hasher_u32(h, ps->best_fury);
    hasher_u16(h, ps->prev_buttons);
    hasher_u16(h, ps->pressed_buttons);
    hasher_u16(h, ps->last_cast_spell);
    hasher_u32(h, ps->cast_anim_ticks);
    for (int s = 0; s < PLAYER_SPELL_SLOTS; ++s) {
        hasher_u16(h, ps->slot_spell[s]);
        hasher_u32(h, ps->spell_cooldown_left[s]);
    }
    hasher_u32(h, ps->damage_dealt);
    hasher_u32(h, ps->kills);
    for (int i = 0; i < ITEM_SLOT_COUNT; ++i) hash_item(h, &ps->equipped[i]);
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i) hash_item(h, &ps->bag[i]);
    for (u32 i = 0; i < AGE_MAX_RUNE_SOCKETS; ++i) hasher_u8(h, ps->rune_sockets[i]);
    hasher_u32(h, ps->gold);
    hasher_u32(h, ps->aethran_energy);
    for (int s = 0; s < PLAYER_SPELL_SLOTS; ++s) {
        for (int r = 0; r < CIRCLE_SLOTS; ++r) hash_rune(h, &ps->spell_runes[s][r]);
        hasher_u16(h, ps->rebuilds[s]);
        hasher_u32(h, ps->echo_ticks[s]);
        hasher_u16(h, ps->echo_damage[s]);
    }
    for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i) hash_rune(h, &ps->rune_pouch[i]);
    hasher_u8(h, ps->altar_spell);
    hasher_u8(h, ps->dash_started);
    hasher_u16(h, ps->haste);
    hasher_u32(h, ps->haste_ticks);
    hasher_i32(h, ps->leech_carry);
    hasher_u32(h, ps->known_spells);
    hasher_u32(h, ps->spell_pages);
    hasher_u16(h, ps->page_scraps);
    hasher_u8(h, ps->pages_bound);
    hasher_u8(h, ps->pages_waiting);
    for (int i = 0; i < SPELL_OFFER; ++i) hasher_u8(h, ps->spell_options[i]);
    hasher_u32(h, ps->mantle_ticks);
    hasher_u32(h, ps->mantle_pulse_ticks);
    hasher_u32(h, ps->mantle_period);
    hasher_i32(h, ps->mantle_damage);
    hasher_i32(h, ps->mantle_radius);
    hasher_u16(h, ps->mantle_more);
    hasher_u8(h, ps->mantle_crit);
    hasher_u8(h, ps->mantle_type);
    hasher_u8(h, ps->mantle_penetration);
    hasher_u8(h, ps->mantle_slot);
    hasher_u8(h, ps->sigils);
    hasher_u8(h, ps->campaign_won);
    hasher_u32(h, ps->crypt_lords_slain);
    hasher_u32(h, ps->elites_slain);
    hasher_u32(h, ps->grounds_cleared);
    hasher_u32(h, ps->discoveries);
    hasher_u32(h, ps->perks_mask);
    for (int i = 0; i < 3; ++i) hasher_u8(h, ps->perk_options[i]);
    hasher_u8(h, ps->perk_pending);
    for (int i = 0; i < CAMP_COUNT; ++i) hasher_u8(h, ps->camp_level[i]);
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t) hasher_u32(h, ps->essence[t]);
    for (int t = 0; t < MOB_KIND_COUNT; ++t) hasher_u32(h, ps->genes[t]);
    for (int i = 0; i < SPELL_GENERATED_COUNT; ++i) hash_generated_spell(h, &ps->crafted_spells[i]);
    hasher_u8(h, ps->crafted_count);
    hasher_u8(h, ps->spells_forged);
    hasher_u8(h, ps->bounty_kind);
    hasher_u8(h, ps->bounty_subtype);
    hasher_i32(h, ps->bounty_cell_x);
    hasher_i32(h, ps->bounty_cell_z);
    hasher_i32(h, ps->bounty_x);
    hasher_i32(h, ps->bounty_z);
    hasher_u32(h, ps->bounty_expires_tick);
    hasher_u32(h, ps->bounty_reward_gold);
    hasher_u8(h, ps->loot_filter);
    for (int s = 0; s < PLAYER_SPELL_SLOTS; ++s) hasher_u8(h, ps->relic_bell[s]);
    for (int i = 0; i < MATERIAL_COUNT; ++i) hasher_u16(h, ps->materials[i]);
    for (int i = 0; i < ACCESSORY_SLOTS; ++i) hash_item(h, &ps->accessories[i]);
    hasher_u8(h, ps->air_jumps_used);
    hasher_u32(h, ps->storm_ticks);
    hasher_u32(h, ps->breath_ticks);
    hasher_u16(h, ps->slow_ticks);
    hasher_u8(h, ps->slow_percent);
    hasher_u8(h, ps->held_ticks);
    hasher_u16(h, ps->dread);
    hasher_u8(h, ps->dread_stage);
    hasher_u16(h, ps->hunt_yaw);
    hasher_u32(h, ps->hunt_ticks);
    hasher_u32(h, ps->snare_ticks);
}

/* Everything only co-op has. A solo run never gets here and keeps its hashes. */
static void hash_party(Hasher *h, const SimState *sim)
{
    hasher_u32(h, sim->player_count);
    hasher_u32(h, sim->gather_ticks);
    for (u32 s = 0; s < sim->player_count; ++s) {
        hasher_u32(h, sim_seat(sim, s)->revive_ticks);
        if (s == 0) continue;   /* the first mage is hashed as in a solo run */
        hash_view(h, sim_seat_view(sim, s));
        hash_player(h, sim_seat(sim, s));
    }
    for (u32 i = 0; i < sim->entity_count; ++i) {
        hasher_u8(h, sim->entities[i].seat);
        hasher_u8(h, sim->entities[i].burn_seat);
    }
}

u64 sim_hash(const SimState *sim)
{
    Hasher h;
    hasher_init(&h);
    hasher_u32(&h, sim->version);
    hasher_u64(&h, sim->seed);
    hasher_u8(&h, sim->campaign_stage);
    hasher_u8(&h, sim->world_stage);
    hasher_u8(&h, sim->ladder_lair);
    hasher_i32(&h, sim->ladder_lair_x);
    hasher_i32(&h, sim->ladder_lair_z);
    hasher_u64(&h, sim->world_seed);
    hasher_u32(&h, sim->tick);
    hasher_u64(&h, sim->rng.state);
    hasher_u64(&h, sim->rng.inc);
    hasher_u64(&h, sim->spawn_rng.state);
    hasher_u64(&h, sim->spawn_rng.inc);
    hasher_u32(&h, sim->next_spawn_tick);
    hasher_u32(&h, sim->next_bounty_tick);
    hasher_u32(&h, sim->next_world_event_tick);
    hasher_u32(&h, sim->corruption_surge_ticks);
    hash_view(&h, sim_seat_view(sim, 0));
    if (sim->debug_unlocks) hasher_u8(&h, sim->debug_unlocks);   /* normal runs keep their hashes */
    if (sim->debug_invincible) hasher_u8(&h, sim->debug_invincible);
    hasher_u32(&h, sim->next_entity_id);
    hasher_u32(&h, sim->entity_count);

    hash_player(&h, sim_seat(sim, 0));
    camp_npc_hash(&h, &sim->camp);
    for (u32 i = 0; i < CAMP_STOCK_SIZE; ++i) hash_item(&h, &sim->camp.stock[i]);

    hasher_u32(&h, sim->site_record_count);
    for (u32 i = 0; i < PG_MIN(sim->site_record_count, SIM_MAX_SITE_RECORDS); ++i) {
        hasher_i32(&h, sim->site_records[i].cell_x);
        hasher_i32(&h, sim->site_records[i].cell_z);
        hasher_u8(&h, sim->site_records[i].flags);
    }
    hasher_u32(&h, sim->encounter_record_count);
    for (u32 i = 0; i < PG_MIN(sim->encounter_record_count, SIM_MAX_ENCOUNTER_RECORDS); ++i) {
        hasher_i32(&h, sim->encounter_records[i].cell_x);
        hasher_i32(&h, sim->encounter_records[i].cell_z);
        hasher_u8(&h, sim->encounter_records[i].state);
        hasher_u8(&h, sim->encounter_records[i].kind);
    }
    hasher_u32(&h, sim->felled.count);
    for (u32 i = 0; i < PG_MIN(sim->felled.count, (u32)WORLD_MAX_FELLED); ++i) {
        const FelledTree *t = &sim->felled.trees[i];
        hasher_i32(&h, t->cx);
        hasher_i32(&h, t->cz);
        hasher_u16(&h, t->index);
        hasher_u16(&h, t->fall_yaw);
        hasher_u32(&h, t->tick);
    }
    hasher_u32(&h, sim->changes.count);
    for (u32 i = 0; i < sim->changes.count; ++i) {
        const WorldChange *c = &sim->changes.item[i];
        hasher_u8(&h, c->kind);
        hasher_u8(&h, c->subtype);
        hasher_i32(&h, c->x);
        hasher_i32(&h, c->z);
        hasher_u32(&h, c->since);
    }
    /* the dungeon map and flow field follow from these and the mage's tile */
    hasher_u8(&h, sim->dungeon.active);
    hasher_u8(&h, sim->dungeon.boss_dead);
    hasher_u8(&h, sim->dungeon.armed);
    hasher_u8(&h, sim->dungeon.final_crypt);
    hasher_u32(&h, sim->dungeon.keeper_id);
    hasher_i32(&h, sim->dungeon.cell_x);
    hasher_i32(&h, sim->dungeon.cell_z);

    hash_puzzle(&h, &sim->puzzle);
    hash_quests(&h, &sim->quests);
    village_hash(&h, &sim->villages);

    for (u32 i = 0; i < sim->entity_count; ++i) hash_entity(&h, &sim->entities[i]);
    if (sim->player_count > 1) hash_party(&h, sim);

    /* Events are presentation feedback and are fully derived from the state
     * above, so they are left out of the hash on purpose. */
    return hasher_finish(&h);
}
