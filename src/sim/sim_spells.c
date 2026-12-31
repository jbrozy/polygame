/* sim_spells.c - the player's spells: reading the loadout, casting, and the
 * strikes that land a little later. What a spell does is chosen by its
 * SpellShape; its numbers come from spells.c through the stat layer. */
#include "sim_internal.h"
#include "tuning.h"

/* What a cast needs besides the spell's numbers: the loadout slot (its
 * spell runes ride on every hit) and what those runes resolved to. */
typedef struct Cast {
    SpellId id;
    SpellDef def;           /* base row, or the forged spell's generated row */
    u8      slot;           /* loadout slot + 1 */
    u8      combo_step;     /* Hex Slam chain position, 0 = not a chain cast */
    u8      dash_strike;    /* cast during the mage's dash */
    u8      weave;          /* SpellWeave recipe, 0 = plain cast */
    u8      weave_chain;    /* consecutive different spells in this weave */
    u8      echo;           /* an Echo, not the mage's own cast: see cast_echo */
    SpellEffects eff;
} Cast;

/* Rolls a crit and returns one hit of the player's spell. */
static Hit roll_hit(SimState *sim, const SpellStats *st, const Cast *c)
{
    i32 damage = st->hit_damage;
    u32 stacks = sim->player.fury_stacks;
    u32 dmg_pct = 100u + TUNE_FURY_DAMAGE_PER_STACK * stacks;
    if (sim->player.perks_mask & (1u << PERK_BLOODRUSH)) dmg_pct += stacks * 5u;
    if (c->slot != 0 && stacks > 0)
        damage = (i32)(((i64)damage * dmg_pct + 50) / 100);
    Hit hit = { damage, 0, TEAM_PLAYER, (u8)st->damage_type, st->penetration, c->slot, 0,
                (u8)sim->active_player };
    hit.flags = (u8)((c->combo_step == 3 ? HIT_FINISHER : 0) | (c->dash_strike ? HIT_DASH_SLASH : 0));
    if (rng_range(&sim->rng, 0, FX_ONE - 1) < st->crit_chance) {
        hit.crit   = 1;
        hit.amount = fx_to_int(fx_mul(FX_INT(hit.amount), st->crit_multiplier) + FX_HALF);
    }
    return hit;
}

/* Hits every foe of the hit's team whose footprint overlaps the circle. */
static void area_damage(SimState *sim, Vec3fx centre, fx radius, Hit hit)
{
    for (u32 i = 0; i < sim->entity_count; ++i) {  /* a kill may append a corpse: it is not hostile */
        Entity *t = &sim->entities[i];
        if (!sim_is_hostile((Team)hit.team, t)) continue;
        if (sim_distance_xz(t->pos, centre) > radius + t->radius) continue;
        sim_apply_damage(sim, t, hit);
    }
}

/* Is `to` inside the aim cone from `from`? Things very close always count. */
static bool in_aim_cone(Vec3fx from, Vec3fx dir, Vec3fx to, fx cone_cos, fx close)
{
    Vec3fx d = v3fx_sub(to, from);
    d.y = 0;
    fx dist = v3fx_length_xz(d);
    return dist <= close || v3fx_dot(v3fx_normalize_xz(d), dir) >= cone_cos;
}

/* -------------------------------------------------------------------- aim */

/* Where the crosshair points: the camera's centre ray, from the pivot beside
 * the mage's shoulder along the view direction, up to the first foe or the
 * ground. Marching in short steps keeps it simple and exact enough for
 * targets half a metre wide. */
typedef struct Aim {
    Vec3fx point;     /* what the ray hit, or its end */
    bool   hit;       /* hit a foe or the ground (not just ran out of range) */
} Aim;

static Vec3fx camera_dir(const SimState *sim)
{
    Angle pitch = (Angle)sim->camera_pitch;
    fx cp = fx_cos(pitch);
    return v3fx(fx_mul(fx_sin(sim->camera_yaw), cp), fx_sin(pitch), fx_mul(fx_cos(sim->camera_yaw), cp));
}

static Vec3fx camera_pivot(const SimState *sim, Vec3fx feet)
{
    fx side = sim->camera_shoulder * TUNE_CAMERA_SHOULDER;
    /* the mage's right is (-cos yaw, 0, sin yaw), see facing_offset in sim.c */
    const Vec3fx neck = v3fx(feet.x, sim->player.view_y + TUNE_CAMERA_PIVOT_HEIGHT, feet.z);
    const Vec3fx lean = v3fx(-fx_mul(fx_cos(sim->camera_yaw), side), 0, fx_mul(fx_sin(sim->camera_yaw), side));
    const i32 quarters = sim->dungeon.active ? 4 : plots_lean(sim->world_seed, neck, lean);
    return v3fx(neck.x + lean.x * quarters / 4, neck.y, neck.z + lean.z * quarters / 4);
}

static Aim aim_ray(const SimState *sim, Vec3fx feet)
{
    Vec3fx step = v3fx_scale(camera_dir(sim), TUNE_AIM_STEP);
    Vec3fx p = camera_pivot(sim, feet);
    Aim aim = { p, false };
    for (fx travelled = 0; travelled < TUNE_AIM_RANGE; travelled += TUNE_AIM_STEP) {
        p = v3fx_add(p, step);
        aim.point = p;
        for (u32 i = 0; i < sim->entity_count; ++i) {
            const Entity *t = &sim->entities[i];
            if (!sim_is_hostile(TEAM_PLAYER, t) || t->kind == ENTITY_PLAYER) continue;
            if (p.y < t->pos.y || p.y > t->pos.y + t->height) continue;
            if (sim_distance_xz(p, t->pos) > t->radius) continue;
            aim.hit = true;
            return aim;
        }
        fx ground = sim_land_at(sim, p.x, p.z);
        if (p.y <= ground) { aim.point.y = ground; aim.hit = true; return aim; }
        if (sim_wall_at(sim, p.x, p.z)) { aim.hit = true; return aim; }   /* dungeon rock */
        if (sim->dungeon.active) continue;
        /* people's walls are one block thick, less than a step: look half way
         * too, and stay on this side, where spells can land */
        const Vec3fx half = v3fx_sub(p, v3fx_scale(step, FX_HALF));
        if (sim_solid_at(sim, half)) { aim.point = v3fx_sub(p, step); aim.hit = true; return aim; }
        if (sim_solid_at(sim, p)) { aim.point = half; aim.hit = true; return aim; }
    }
    return aim;
}

/* The aim point pulled back along the ground to within `range` of `from`. */
static Vec3fx clamp_xz(Vec3fx from, Vec3fx to, fx range)
{
    Vec3fx d = v3fx_sub(to, from);
    d.y = 0;
    fx dist = v3fx_length_xz(d);
    if (dist <= range) return to;
    Vec3fx r = v3fx_add(from, v3fx_scale(v3fx_normalize_xz(d), range));
    r.y = to.y;
    return r;
}

/* ------------------------------------------------------------------ shapes */

/* Bolts leave the staff and fly at the aim point, so they cross the centre
 * ray exactly where the crosshair rests. */
/* Turns a direction about the vertical axis. */
static Vec3fx rotate_y(Vec3fx v, Angle a)
{
    fx s = fx_sin(a), c = fx_cos(a);
    return v3fx(fx_mul(v.x, c) + fx_mul(v.z, s), v.y, fx_mul(v.z, c) - fx_mul(v.x, s));
}

static Hit scaled_hit(Hit hit, u32 percent)
{
    hit.amount = PG_MAX((i32)(((i64)hit.amount * percent + 50) / 100), 1);
    return hit;
}

static Hit secondary_hit(Hit hit, u32 percent)
{
    hit.amount = PG_MAX((i32)(((i64)hit.amount * percent + 50) / 100), 1);
    hit.flags = (u8)(((hit.flags & (u8)~(HIT_FINISHER | HIT_DASH_SLASH)) | HIT_SECONDARY));
    return hit;
}

static fx percent_multiplier(u32 percent)
{
    return FX_INT((i32)percent) / 100;
}

/* Hex Slam's chain and cross-spell weaves change both shape and numbers.
 * Any different-spell weave also refunds part of the second spell's cooldown. */
static void apply_cast_style(SpellStats *st, const Cast *c)
{
    if (c->id == SPELL_HEX_SLAM) {
        u32 damage = 100, reach = 100, extra_cooldown = 0;
        if (c->combo_step == 2) { damage += 15; reach += 10; }
        if (c->combo_step == 3) { damage += 75; reach += 35; extra_cooldown += 16; }
        if (c->dash_strike)     { damage += 50; reach += 40; extra_cooldown += 8; }
        st->hit_damage = PG_MAX((i32)(((i64)st->hit_damage * damage + 50) / 100), 1);
        st->reach = fx_mul(st->reach, percent_multiplier(reach));
        st->cooldown_ticks += extra_cooldown;
    }

    u32 damage = 0, reach = 0;
    switch ((SpellWeave)c->weave) {
    case SPELL_WEAVE_FLOW:        damage = 12; break;
    case SPELL_WEAVE_GRAVEFIRE:   damage = 40; reach = 25; break;
    case SPELL_WEAVE_CONDUIT:     damage = 25; reach = 30; break;
    case SPELL_WEAVE_THUNDERCLAP: damage = 35; break;
    case SPELL_WEAVE_BONEBLOOM:   damage = 50; reach = 50; break;
    case SPELL_WEAVE_SOULARMY:    damage = 25; break;
    default: break;
    }
    if (damage) st->hit_damage = PG_MAX((i32)(((i64)st->hit_damage * (100 + damage) + 50) / 100), 1);
    if (reach) st->reach = fx_mul(st->reach, percent_multiplier(100 + reach));
    if (c->weave != SPELL_WEAVE_NONE)
        st->cooldown_ticks = PG_MAX((st->cooldown_ticks * TUNE_WEAVE_COOLDOWN_PERCENT) / 100u, 1u);
}

static void spawn_bolt(SimState *sim, Vec3fx start, Vec3fx dir, const SpellDef *def, const SpellStats *st,
                       Hit hit, u32 caster_id, const Cast *c)
{
    Entity *p = sim_spawn_projectile(sim, start, v3fx_scale(dir, st->projectile_speed), def->projectile_radius,
                                     def->projectile_life_ticks, hit, caster_id, c->id);
    if (p) p->cast_slot = c->slot;
}

static bool cast_projectile(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st,
                            const Cast *c, Vec3fx dir, const Aim *aim)
{
    fx offset = caster->radius + def->projectile_radius + FX_RATIO(1, 10);
    Vec3fx start = v3fx_add(caster->pos, v3fx_scale(dir, offset));
    start.y = caster->pos.y + TUNE_PLAYER_CAST_HEIGHT;
    Vec3fx to_aim = v3fx_sub(aim->point, start);
    if (v3fx_length(to_aim) > FX_HALF) dir = v3fx_normalize(to_aim);

    u32 caster_id = caster->id;  /* spawning may move the array: keep ids, not pointers */
    Hit hit = roll_hit(sim, st, c);
    spawn_bolt(sim, start, dir, def, st, hit, caster_id, c);
    /* Splinter: more bolts fanned out to either side, sharing the crit roll */
    for (u32 i = 0; i < c->eff.splinters; ++i) {
        i32 side = (i & 1) ? -1 : 1, step = (i32)(i / 2 + 1);
        Vec3fx d = rotate_y(dir, (Angle)(side * step * SPELLCRAFT_SPLINTER_ANGLE));
        spawn_bolt(sim, start, d, def, st, scaled_hit(hit, c->eff.splinter_damage), caster_id, c);
    }
    return true;
}

static bool cast_cone(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st, const Cast *c,
                      Vec3fx dir)
{
    bool spin = c->combo_step == 3;
    bool gravefire = c->weave == SPELL_WEAVE_GRAVEFIRE;
    bool thunderclap = c->weave == SPELL_WEAVE_THUNDERCLAP;
    bool hit_any = false;
    fx cone_cos = def->cone_cos;
    if (c->combo_step == 2) cone_cos = FX_RATIO(35, 100);
    if (c->dash_strike) cone_cos = FX_RATIO(25, 100);
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *t = &sim->entities[i];
        if (!sim_is_hostile(TEAM_PLAYER, t)) continue;
        fx touching = caster->radius + t->radius;
        if (sim_distance_xz(t->pos, caster->pos) > touching + st->reach) continue;
        /* targets pressed against the caster are always hit, whatever the angle */
        if (!spin && !in_aim_cone(caster->pos, dir, t->pos, cone_cos, touching)) continue;

        Vec3fx hit_pos = t->pos;
        hit_any = true;
        sim_apply_damage(sim, t, roll_hit(sim, st, c));
        if (gravefire) {
            Hit burst = secondary_hit(roll_hit(sim, st, c), 35);
            burst.type = DAMAGE_NECROTIC;
            area_damage(sim, hit_pos, FX_INT(2), burst);
        }
        if (spin && t->kind == ENTITY_MOB && t->team == TEAM_MONSTER && sim_is_alive_target(t)
            && !mob_def((MobKind)t->mob_kind)->boss) {
            Vec3fx away = v3fx_sub(t->pos, caster->pos);
            away.y = 0;
            if (v3fx_length_xz(away) == 0) away = dir;
            t->vel = v3fx_scale(v3fx_normalize_xz(away), TUNE_FINISHER_KNOCKBACK);
            t->stagger_ticks = TUNE_FINISHER_STAGGER_TICKS;
            t->ai_state = AI_RECOVER;
            t->timer_ticks = 0;
        }
    }
    if (thunderclap && hit_any) {
        Hit nova = secondary_hit(roll_hit(sim, st, c), 35);
        nova.type = DAMAGE_LIGHTNING;
        area_damage(sim, caster->pos, st->reach + FX_INT(1), nova);
    }
    return true;
}

/* The foe nearest `at`, within `snap` of it and `range` of the caster. */
static const Entity *foe_near(const SimState *sim, Vec3fx caster, Vec3fx at, fx snap, fx range)
{
    const Entity *best = NULL;
    fx best_dist = snap;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *t = &sim->entities[i];
        if (!sim_is_hostile(TEAM_PLAYER, t) || sim_distance_xz(t->pos, caster) > range) continue;
        fx dist = sim_distance_xz(t->pos, at);
        if (dist < best_dist) { best = t; best_dist = dist; }
    }
    return best;
}

/* Lightning lands where the crosshair points, snapping to a foe close to
 * it. Aimed at the sky or beyond its range, it seeks the nearest foe in the
 * aim cone, or lands at half range ahead. It strikes after a short delay, so
 * the telegraph is fair to both sides of a future PvP. */
static bool spawn_strike(SimState *sim, Vec3fx at, fx radius, u32 delay, Hit hit, SpellId spell)
{
    at.y = sim_floor_at(sim, at);
    Entity *strike = sim_spawn_entity(sim, ENTITY_STRIKE, at);
    if (!strike) return false;
    strike->radius      = radius;
    strike->timer_ticks = delay;
    strike->damage      = hit.amount;
    strike->crit        = hit.crit;
    strike->team        = hit.team;
    strike->damage_type = hit.type;
    strike->penetration = hit.penetration;
    strike->cast_slot   = hit.slot;
    strike->spell       = (u16)spell;
    return true;
}

static bool cast_strike(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st, const Cast *c,
                        Vec3fx dir, const Aim *aim)
{
    Vec3fx target = v3fx_add(caster->pos, v3fx_scale(dir, def->cast_range / 2));
    bool aimed = aim->hit && sim_distance_xz(aim->point, caster->pos) <= def->cast_range;
    const Entity *snapped = aimed ? foe_near(sim, caster->pos, aim->point, TUNE_AIM_SNAP, def->cast_range) : NULL;
    u32 snapped_id = snapped ? snapped->id : 0;
    if (snapped) {
        target = snapped->pos;
    } else if (aimed) {
        target = aim->point;
    } else {
        fx best = def->cast_range;
        for (u32 i = 0; i < sim->entity_count; ++i) {
            const Entity *t = &sim->entities[i];
            if (!sim_is_hostile(TEAM_PLAYER, t)) continue;
            fx dist = sim_distance_xz(t->pos, caster->pos);
            if (dist >= best || !in_aim_cone(caster->pos, dir, t->pos, def->cone_cos, 0)) continue;
            best = dist;
            target = t->pos;
        }
    }

    Hit hit = roll_hit(sim, st, c);
    if (!spawn_strike(sim, target, st->reach, def->delay_ticks, hit, c->id)) return false;
    /* Splinter: more strikes beside the first, across the aim */
    Vec3fx across = v3fx(-dir.z, 0, dir.x);
    for (u32 i = 0; i < c->eff.splinters; ++i) {
        i32 side = (i & 1) ? -1 : 1, step = (i32)(i / 2 + 1);
        Vec3fx at = v3fx_add(target, v3fx_scale(across, side * step * SPELLCRAFT_SPLINTER_OFFSET));
        spawn_strike(sim, at, st->reach, def->delay_ticks, scaled_hit(hit, c->eff.splinter_damage), c->id);
    }
    if (c->weave == SPELL_WEAVE_CONDUIT) {
        u32 chosen[2] = { 0, 0 }, chosen_count = 0;
        for (u32 k = 0; k < 2; ++k) {
            const Entity *next = NULL;
            fx best = FX_INT(8);
            for (u32 i = 0; i < sim->entity_count; ++i) {
                const Entity *t = &sim->entities[i];
                if (!sim_is_hostile(TEAM_PLAYER, t) || t->id == snapped_id) continue;
                bool used = false;
                for (u32 j = 0; j < chosen_count; ++j) used = used || chosen[j] == t->id;
                if (used) continue;
                fx d = sim_distance_xz(t->pos, target);
                if (d < best) { best = d; next = t; }
            }
            if (!next) break;
            chosen[chosen_count++] = next->id;
            Vec3fx at = next->pos;
            Hit chain_hit = secondary_hit(scaled_hit(hit, 60), 100);
            spawn_strike(sim, at, st->reach, def->delay_ticks, chain_hit, c->id);
            sim_push_arc(sim, target, at, (DamageType)hit.type);
        }
    }
    return true;
}

/* A skeleton claws its way up at `at`. At the limit, the oldest one (first
 * in array order) crumbles to make room. Its blows carry `slot`'s runes. */
static Entity *summon(SimState *sim, const SpellDef *def, const SpellStats *st, Vec3fx at, Angle yaw, u8 slot)
{
    Entity *oldest = NULL;
    u32 count = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *e = &sim->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_PLAYER || e->mob_kind != def->summon_kind
            || e->seat != sim->active_player) continue;
        if (e->flags & ENTITY_FLAG_REMOVE) continue;
        if (!oldest) oldest = e;
        count++;
    }
    if (count >= def->summon_limit && oldest) sim_kill_mob(sim, oldest);

    Entity *m = sim_spawn_mob(sim, (MobKind)def->summon_kind, TEAM_PLAYER, at);
    if (!m) return NULL;
    if (sim_has_room(sim, at)) m->pos.y = sim_floor_at(sim, at);   /* on the mage's own floor */
    m->damage      = st->hit_damage;        /* minion damage scales with the build */
    m->damage_type = (u8)st->damage_type;
    m->penetration = st->penetration;
    m->cast_slot   = slot;
    m->life_ticks  = def->summon_life_ticks;
    m->yaw         = yaw;
    sim_push_event(sim, SIM_EVENT_SUMMON, m->pos, 0);
    return m;
}

static bool cast_summon(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st, const Cast *c,
                        Vec3fx dir)
{
    const MobDef *md = mob_def((MobKind)def->summon_kind);
    Vec3fx at = v3fx_add(caster->pos, v3fx_scale(dir, caster->radius + md->radius + FX_RATIO(4, 10)));
    if (!summon(sim, def, st, at, caster->yaw, c->slot)) return false;
    if (c->weave == SPELL_WEAVE_SOULARMY) {
        Vec3fx side = v3fx(-dir.z, 0, dir.x);
        Vec3fx second = v3fx_sub(at, v3fx_scale(side, fx_mul(md->radius, FX_RATIO(24, 10))));
        summon(sim, def, st, second, caster->yaw, c->slot);
    }
    return true;
}

/* Raise the Fallen: a plain skeleton, as Raise Skeleton would make it. */
Entity *sim_raise_skeleton(SimState *sim, Vec3fx at, Angle yaw, const ModifierList *mods)
{
    SpellStats st = character_spell_stats(mods, SPELL_RAISE_SKELETON);
    return summon(sim, spell_def(SPELL_RAISE_SKELETON), &st, at, yaw, 0);
}

/* The corpse nearest the crosshair's spot on the ground bursts (the aim
 * point pulled back into cast range); failing that, the nearest one inside
 * the aim cone. Big monsters make big explosions. */
static bool cast_corpse(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st, const Cast *cast,
                        Vec3fx dir, const Aim *aim)
{
    Vec3fx spot = clamp_xz(caster->pos, aim->point, def->cast_range);
    Entity *corpse = NULL, *in_cone = NULL;
    fx best_spot = TUNE_AIM_SNAP * 2, best_cone = def->cast_range;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *c = &sim->entities[i];
        if (c->kind != ENTITY_CORPSE || (c->flags & ENTITY_FLAG_REMOVE)) continue;
        fx dist = sim_distance_xz(c->pos, caster->pos);
        if (dist > def->cast_range) continue;
        fx from_spot = sim_distance_xz(c->pos, spot);
        if (from_spot < best_spot) { best_spot = from_spot; corpse = c; }
        if (dist < best_cone && in_aim_cone(caster->pos, dir, c->pos, FX_HALF, FX_INT(2))) { best_cone = dist; in_cone = c; }
    }
    if (!corpse) corpse = in_cone;
    if (!corpse) return false;  /* nothing to burst: no cast, no cooldown */

    Hit hit = roll_hit(sim, st, cast);
    hit.amount += corpse->max_health * (i32)def->corpse_health_percent / 100;
    Vec3fx at = corpse->pos;
    Angle caster_yaw = caster->yaw;
    corpse->flags |= ENTITY_FLAG_REMOVE;
    sim_push_event_flags(sim, SIM_EVENT_CORPSE_EXPLOSION, at, st->reach, sim_event_spell_flags(hit.type, hit.slot));
    area_damage(sim, at, st->reach, hit);
    if (cast->weave == SPELL_WEAVE_BONEBLOOM) {
        ModifierList mods;
        character_modifiers(sim, &mods);
        sim_raise_skeleton(sim, at, caster_yaw, &mods);
    }
    return true;
}


/* ------------------------------------------------------------ newer shapes */

/* Umbral Rift: the mage steps through the dark to the crosshair, at most
 * cast_range away, stopping short of dungeon rock. Shadow bursts where they
 * left and where they land; a foe caught at both ends is hit twice. */
static bool cast_blink(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st, const Cast *c,
                       Vec3fx dir, const Aim *aim)
{
    Vec3fx from = caster->pos;
    if (c->echo) {                             /* the shadow bursts again, the mage stays */
        sim_push_event(sim, SIM_EVENT_BLINK, from, st->reach);
        sim->events[(sim->event_count - 1u) % SIM_MAX_EVENTS].pos2 = from;
        area_damage(sim, from, st->reach, roll_hit(sim, st, c));
        return true;
    }
    Vec3fx target = aim->hit ? clamp_xz(from, aim->point, def->cast_range)
                             : v3fx_add(from, v3fx_scale(dir, def->cast_range));
    Vec3fx d = v3fx_sub(target, from);
    d.y = 0;
    fx dist = v3fx_length_xz(d);
    if (dist < FX_ONE) {                       /* aimed at its own feet: a short hop forward */
        d = dir;
        dist = FX_ONE;
    }
    Vec3fx way = v3fx_normalize_xz(d);
    Vec3fx at = from;
    bool blocked = false;
    for (fx t = TUNE_AIM_STEP; t <= dist; t += TUNE_AIM_STEP) {
        Vec3fx p = v3fx_add(from, v3fx_scale(way, t));
        p.y = at.y;
        if (!sim_has_room(sim, v3fx_sub(p, v3fx_scale(way, TUNE_AIM_STEP / 2))) || !sim_has_room(sim, p)) { blocked = true; break; }
        p.y = sim_floor_at(sim, p);
        at = p;
    }
    Vec3fx end = v3fx_add(from, v3fx_scale(way, dist)), still = v3fx(0, 0, 0);
    end.y = at.y;
    if (!blocked && sim_has_room(sim, end)) at = end;
    end = at;
    sim_resolve_terrain(sim, &end, &still, caster->radius);
    if (sim_has_room(sim, end)) at = end;
    at.y = sim_floor_at(sim, at);

    Hit hit = roll_hit(sim, st, c);
    Entity *player = &sim->entities[sim->player.entity_index];
    player->pos = at;
    player->vel = v3fx(0, 0, 0);
    sim_push_event(sim, SIM_EVENT_BLINK, at, st->reach);
    sim->events[(sim->event_count - 1u) % SIM_MAX_EVENTS].pos2 = from;
    area_damage(sim, from, st->reach, hit);
    area_damage(sim, at, st->reach, hit);
    return true;
}

/* Rime Nova: a ring of frost around the mage. It chills what it touches;
 * whatever was chilled already freezes solid (bosses only shiver). */
static bool cast_nova(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st, const Cast *c)
{
    Vec3fx centre = caster->pos;
    fx reach = caster->radius + st->reach;
    sim_push_event(sim, SIM_EVENT_NOVA, centre, reach);
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *t = &sim->entities[i];
        if (!sim_is_hostile(TEAM_PLAYER, t)) continue;
        if (sim_distance_xz(t->pos, centre) > reach + t->radius) continue;
        bool was_chilled = t->chill_ticks > 0 || t->freeze_ticks > 0;
        sim_apply_damage(sim, t, roll_hit(sim, st, c));
        if (!sim_is_alive_target(t) || t->kind == ENTITY_PUZZLE) continue;
        bool boss = t->kind == ENTITY_MOB && mob_def((MobKind)t->mob_kind)->boss;
        if (was_chilled && !boss && def->freeze_ticks) {
            if (t->freeze_ticks < def->freeze_ticks) t->freeze_ticks = def->freeze_ticks;
            t->chill_ticks = 0;
            t->chill = 0;
            t->vel = v3fx(0, 0, 0);
            sim_push_event(sim, SIM_EVENT_FREEZE, t->pos, 0);
        } else {
            u32 cap = boss ? 20u : 80u;
            t->chill = (u8)PG_MAX((u32)t->chill, PG_MIN((u32)def->effect_percent, cap));
            u16 ticks = (u16)(boss ? SPELLCRAFT_CHILL_TICKS / 2u : SPELLCRAFT_CHILL_TICKS);
            if (t->chill_ticks < ticks) t->chill_ticks = ticks;
        }
    }
    return true;
}

/* Hollow Maw and Storm Totem: a zone entity at the crosshair (pulled back
 * into cast range), carrying the cast's hit. sim_update_zone plays it. */
static bool spawn_zone(SimState *sim, Vec3fx at, const SpellDef *def, fx radius, Hit hit, SpellId spell)
{
    at.y = sim_floor_at(sim, at);
    Entity *z = sim_spawn_entity(sim, ENTITY_ZONE, at);
    if (!z) return false;
    z->radius      = radius;
    z->height      = FX_RATIO(18, 10);
    z->timer_ticks = def->zone_kind == SPELL_ZONE_TOTEM ? def->pulse_ticks / 2u : def->pulse_ticks;
    z->life_ticks  = def->effect_ticks;
    z->damage      = hit.amount;
    z->crit        = hit.crit;
    z->team        = hit.team;
    z->damage_type = hit.type;
    z->penetration = hit.penetration;
    z->cast_slot   = hit.slot;
    z->spell       = (u16)spell;
    sim_push_event_flags(sim, SIM_EVENT_ZONE_OPEN, at, (i32)spell, (u16)fx_to_int(radius * 10));
    return true;
}

static bool cast_zone(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st, const Cast *c,
                      Vec3fx dir, const Aim *aim)
{
    Vec3fx at = aim->hit ? clamp_xz(caster->pos, aim->point, def->cast_range)
                         : v3fx_add(caster->pos, v3fx_scale(dir, def->cast_range / 2));
    if (sim_solid_at(sim, at)) {               /* aimed into rock: open it in front of the mage */
        at = v3fx_add(caster->pos, v3fx_scale(dir, caster->radius + FX_ONE));
    }
    if (def->zone_kind == SPELL_ZONE_TOTEM && def->summon_limit) {
        /* the oldest totem of this spell crumbles when one too many stands */
        Entity *oldest = NULL;
        u32 count = 0;
        for (u32 i = 0; i < sim->entity_count; ++i) {
            Entity *e = &sim->entities[i];
            if (e->kind != ENTITY_ZONE || e->spell != (u16)c->id || (e->flags & ENTITY_FLAG_REMOVE)) continue;
            if (!oldest) oldest = e;
            count++;
        }
        if (count >= def->summon_limit && oldest) oldest->flags |= ENTITY_FLAG_REMOVE;
    }
    Hit hit = roll_hit(sim, st, c);
    if (!spawn_zone(sim, at, def, st->reach, hit, c->id)) return false;
    /* Splinter: more zones beside the first, across the aim */
    Vec3fx across = v3fx(-dir.z, 0, dir.x);
    for (u32 i = 0; i < c->eff.splinters; ++i) {
        i32 side = (i & 1) ? -1 : 1, step = (i32)(i / 2 + 1);
        Vec3fx p = v3fx_add(at, v3fx_scale(across, side * step * SPELLCRAFT_SPLINTER_OFFSET));
        spawn_zone(sim, p, def, st->reach, scaled_hit(hit, c->eff.splinter_damage), c->id);
    }
    return true;
}

/* Soul Siphon: a line of soul-light from the staff, through every foe on it
 * up to the first dungeon rock. Held, it pulses every few ticks. */
static bool cast_beam(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st, const Cast *c,
                      Vec3fx dir, const Aim *aim)
{
    Vec3fx start = v3fx_add(caster->pos, v3fx_scale(dir, caster->radius + FX_RATIO(3, 10)));
    start.y = caster->pos.y + TUNE_PLAYER_CAST_HEIGHT;
    Vec3fx to_aim = v3fx_sub(aim->point, start);
    to_aim.y = 0;
    Vec3fx way = v3fx_length_xz(to_aim) > FX_HALF ? v3fx_normalize_xz(to_aim) : dir;
    fx length = st->reach;
    for (fx t = TUNE_AIM_STEP; t <= length; t += TUNE_AIM_STEP) {
        Vec3fx p = v3fx_add(start, v3fx_scale(way, t));
        if (sim_solid_at(sim, p) || sim_solid_at(sim, v3fx_sub(p, v3fx_scale(way, TUNE_AIM_STEP / 2)))) { length = t; break; }
    }
    Vec3fx end = v3fx_add(start, v3fx_scale(way, length));

    Hit hit = roll_hit(sim, st, c);
    i32 drained = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *t = &sim->entities[i];
        if (!sim_is_hostile(TEAM_PLAYER, t)) continue;
        Vec3fx rel = v3fx_sub(t->pos, start);
        rel.y = 0;
        fx along = v3fx_dot(rel, way);
        if (along < -t->radius || along > length + t->radius) continue;
        fx off = fx_mul(rel.x, way.z) - fx_mul(rel.z, way.x);
        if (off < 0) off = -off;
        if (off > def->width + t->radius) continue;
        i32 before = t->health;
        sim_apply_damage(sim, t, hit);
        drained += before - PG_MAX(t->health, 0);
    }
    if (drained > 0 && def->effect_percent) sim_leech(sim, drained, def->effect_percent);
    sim_push_event(sim, SIM_EVENT_BEAM, end, (i32)hit.type);
    sim->events[(sim->event_count - 1u) % SIM_MAX_EVENTS].pos2 = start;
    return true;
}

/* Ember Mantle: the mage catches fire. The burn's hit is snapshotted now;
 * sim_update_mantle plays the pulses. Casting it again relights it; an echo
 * feeds the fire that burns already. */
static bool cast_aura(SimState *sim, const Entity *caster, const SpellDef *def, const SpellStats *st, const Cast *c)
{
    PlayerState *ps = &sim->player;
    Hit hit = roll_hit(sim, st, c);
    if (c->echo && ps->mantle_ticks > 0) {
        ps->mantle_damage += hit.amount;
        return true;
    }
    ps->mantle_ticks       = def->effect_ticks;
    ps->mantle_period      = PG_MAX(def->pulse_ticks, 1u);
    ps->mantle_pulse_ticks = 1;                /* the first burn goes off at once */
    ps->mantle_damage      = hit.amount;
    ps->mantle_radius      = caster->radius + st->reach;
    ps->mantle_more        = def->effect_percent;
    ps->mantle_crit        = hit.crit;
    ps->mantle_type        = hit.type;
    ps->mantle_penetration = hit.penetration;
    ps->mantle_slot        = hit.slot;
    sim_push_event_flags(sim, SIM_EVENT_MANTLE, caster->pos, 0, (u16)fx_to_int(ps->mantle_radius * 10));
    return true;
}

/* -------------------------------------------------------------------- cast */

static bool cast_spell(SimState *sim, const SpellStats *st, const Cast *c)
{
    const SpellDef *def = &c->def;
    const Entity *caster = &sim->entities[sim->player.entity_index];
    Aim aim = aim_ray(sim, caster->pos);

    /* face the aim point; the shoulder offset makes that a little inwards
     * of the camera's yaw, more so the closer the point */
    Angle yaw = sim->camera_yaw;
    Vec3fx to_aim = v3fx_sub(aim.point, caster->pos);
    if (v3fx_length_xz(to_aim) > FX_ONE) yaw = angle_from_xz(to_aim.x, to_aim.z);
    Vec3fx dir = sim_forward(yaw);

    bool cast = false;
    switch (def->shape) {
    case SPELL_SHAPE_PROJECTILE: cast = cast_projectile(sim, caster, def, st, c, dir, &aim); break;
    case SPELL_SHAPE_CONE:       cast = cast_cone(sim, caster, def, st, c, dir);            break;
    case SPELL_SHAPE_STRIKE:     cast = cast_strike(sim, caster, def, st, c, dir, &aim);    break;
    case SPELL_SHAPE_SUMMON:     cast = cast_summon(sim, caster, def, st, c, dir);          break;
    case SPELL_SHAPE_CORPSE:     cast = cast_corpse(sim, caster, def, st, c, dir, &aim);    break;
    case SPELL_SHAPE_BLINK:      cast = cast_blink(sim, caster, def, st, c, dir, &aim);     break;
    case SPELL_SHAPE_NOVA:       cast = cast_nova(sim, caster, def, st, c);                 break;
    case SPELL_SHAPE_ZONE:       cast = cast_zone(sim, caster, def, st, c, dir, &aim);      break;
    case SPELL_SHAPE_BEAM:       cast = cast_beam(sim, caster, def, st, c, dir, &aim);      break;
    case SPELL_SHAPE_AURA:       cast = cast_aura(sim, caster, def, st, c);                 break;
    case SPELL_SHAPE_COUNT:      break;
    }
    if (!cast) return false;

    PlayerState *ps = &sim->player;
    Entity *player = &sim->entities[ps->entity_index];
    if (!c->echo) {                            /* an echo leaves the mage's hands alone */
        player->yaw = yaw;
        ps->last_cast_spell = (u16)c->id;
        ps->cast_anim_ticks = def->cast_anim_ticks;
        ps->cast_combo = c->combo_step;
        ps->cast_dash = c->dash_strike;
        ps->cast_weave = c->weave;
    }
    if (c->eff.haste) { ps->haste = c->eff.haste; ps->haste_ticks = SPELLCRAFT_HASTE_TICKS; }
    u16 flags = (u16)((c->combo_step == 3 ? SIM_EVENT_FLAG_FINISHER : 0) |
                      (c->dash_strike ? SIM_EVENT_FLAG_DASH_SLASH : 0) |
                      (ps->fury_stacks > 0 ? SIM_EVENT_FLAG_BLOODRUSH : 0) |
                      (c->weave != SPELL_WEAVE_NONE ? SIM_EVENT_FLAG_WEAVE : 0));
    sim_push_event_flags(sim, SIM_EVENT_CAST, player->pos, (i32)c->id, flags);
    if (c->weave != SPELL_WEAVE_NONE)
        sim_push_event_flags(sim, SIM_EVENT_WEAVE, player->pos, (i32)c->weave, (u16)c->weave_chain);
    return true;
}

static SpellStats slot_stats(const SimState *sim, const ModifierList *mods, Cast *c, u32 slot)
{
    c->id   = (SpellId)sim->player.slot_spell[slot];
    spell_def_for_sim(sim, c->id, &c->def);
    c->slot = (u8)(slot + 1);
    c->combo_step = 0;
    c->dash_strike = 0;
    c->weave = SPELL_WEAVE_NONE;
    c->weave_chain = 0;
    c->echo = 0;
    sim_slot_effects(sim, slot, &c->eff);
    return character_crafted_stats_for_def(mods, &c->def, &c->eff);
}

static u8 next_combo_step(const PlayerState *ps)
{
    if (ps->combo_ticks_left == 0 || ps->combo_step == 0 || ps->combo_step >= 3) return 1;
    return (u8)(ps->combo_step + 1);
}

static void weave_remove_at(PlayerState *ps, u32 index)
{
    if (index >= ps->weave_count) return;
    for (u32 i = index + 1; i < ps->weave_count; ++i) {
        ps->weave_queue[i - 1] = ps->weave_queue[i];
        ps->weave_queue_ticks[i - 1] = ps->weave_queue_ticks[i];
    }
    if (ps->weave_count > 0) {
        ps->weave_count--;
        ps->weave_queue[ps->weave_count] = 0;
        ps->weave_queue_ticks[ps->weave_count] = 0;
    }
}

static void weave_pop_front(PlayerState *ps)
{
    if (ps->weave_count > 0) weave_remove_at(ps, 0);
}

static void weave_remove_slot(PlayerState *ps, u32 slot)
{
    u8 entry = (u8)(slot + 1u);
    for (u32 i = 0; i < ps->weave_count; ++i) {
        if (ps->weave_queue[i] != entry) continue;
        weave_remove_at(ps, i);
        return;
    }
}

static void weave_enqueue(PlayerState *ps, u32 slot)
{
    u8 entry = (u8)(slot + 1u);
    for (u32 i = 0; i < ps->weave_count; ++i) {
        if (ps->weave_queue[i] != entry) continue;
        ps->weave_queue_ticks[i] = TUNE_WEAVE_BUFFER_TICKS;
        return;
    }
    if (ps->weave_count >= PLAYER_WEAVE_QUEUE) weave_remove_at(ps, 0);
    u32 i = ps->weave_count++;
    ps->weave_queue[i] = entry;
    ps->weave_queue_ticks[i] = TUNE_WEAVE_BUFFER_TICKS;
}

static void weave_age_queue(PlayerState *ps)
{
    for (u32 i = 0; i < ps->weave_count;) {
        if (ps->weave_queue_ticks[i] > 0) ps->weave_queue_ticks[i]--;
        if (ps->weave_queue_ticks[i] == 0) weave_remove_at(ps, i);
        else i++;
    }
}

/* Would one more of what this spell calls (skeletons, totems) make the
 * oldest crumble? */
static bool summons_full(const SimState *sim, const Cast *c)
{
    if (!c->def.summon_limit) return false;
    bool totem = c->def.shape == SPELL_SHAPE_ZONE;
    u32 count = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->flags & ENTITY_FLAG_REMOVE) continue;
        if (totem) count += e->kind == ENTITY_ZONE && e->spell == (u16)c->id;
        else       count += e->kind == ENTITY_MOB && e->team == TEAM_PLAYER && e->mob_kind == c->def.summon_kind
                            && e->seat == sim->active_player;
    }
    return count >= c->def.summon_limit;
}

/* The echo of a slot's last cast goes off. It is a gift, so it never takes
 * anything: it does not turn, move or interrupt the mage, does not echo again
 * and never replaces a full-strength skeleton, totem or mantle with its own
 * weaker one. */
static void cast_echo(SimState *sim, const ModifierList *mods, u32 slot)
{
    PlayerState *ps = &sim->player;
    ps->echo_ticks[slot] = 0;
    Cast c;
    SpellStats st = slot_stats(sim, mods, &c, slot);
    c.echo = 1;
    c.eff.echo_damage = 0;
    if (summons_full(sim, &c)) return;
    st.hit_damage = PG_MAX((i32)(((i64)st.hit_damage * ps->echo_damage[slot] + 50) / 100), 1);
    cast_spell(sim, &st, &c);
}

/* A full cast from a slot: the spell, its echo queued, its cooldown spent,
 * its weave recipe resolved and the short cast cadence started. */
static bool cast_from_slot_styled(SimState *sim, const ModifierList *mods, u32 slot, u8 combo_step, u8 dash_strike)
{
    PlayerState *ps = &sim->player;
    Cast c;
    SpellStats st = slot_stats(sim, mods, &c, slot);
    c.combo_step = combo_step;
    c.dash_strike = dash_strike;
    SpellWeave w = SPELL_WEAVE_NONE;
    u32 chain = 1;
    if (ps->weave_ticks_left > 0 && ps->weave_last_spell != SPELL_NONE && ps->weave_last_spell != c.id) {
        w = spell_weave_between((SpellId)ps->weave_last_spell, c.id);
        if (w == SPELL_WEAVE_FLOW) {
            SpellDef prev;
            spell_def_for_sim(sim, (SpellId)ps->weave_last_spell, &prev);
            if (prev.shape == SPELL_SHAPE_PROJECTILE && c.def.shape == SPELL_SHAPE_CONE) w = SPELL_WEAVE_GRAVEFIRE;
            else if (prev.shape == SPELL_SHAPE_CONE && c.def.shape == SPELL_SHAPE_STRIKE) w = SPELL_WEAVE_CONDUIT;
            else if (prev.shape == SPELL_SHAPE_STRIKE && c.def.shape == SPELL_SHAPE_CONE) w = SPELL_WEAVE_THUNDERCLAP;
            else if (prev.shape == SPELL_SHAPE_SUMMON && c.def.shape == SPELL_SHAPE_CORPSE) w = SPELL_WEAVE_BONEBLOOM;
            else if (prev.shape == SPELL_SHAPE_CORPSE && c.def.shape == SPELL_SHAPE_SUMMON) w = SPELL_WEAVE_SOULARMY;
        }
        chain = PG_MIN((u32)ps->weave_chain + 1u, 9u);
    }
    c.weave = (u8)w;
    c.weave_chain = (u8)chain;
    apply_cast_style(&st, &c);
    /* The Fourth Bell: every RELIC_BELL_EVERY-th cast of a slot rings. */
    bool bell = relic_worn(ps->equipped, RELIC_FOURTH_BELL) && ps->relic_bell[slot] + 1u >= RELIC_BELL_EVERY;
    if (bell) st.hit_damage = (i32)(((i64)st.hit_damage * (100 + RELIC_BELL_MORE) + 50) / 100);
    if (ps->echo_ticks[slot] > 0) cast_echo(sim, mods, slot);   /* cast early (bell, dash): the last echo is not lost */
    if (!cast_spell(sim, &st, &c)) return false;
    ps->cast_lock_ticks = TUNE_WEAVE_LOCK_TICKS;
    ps->spell_cooldown_left[slot] = bell ? 0 : st.cooldown_ticks;
    if (relic_worn(ps->equipped, RELIC_FOURTH_BELL)) {
        ps->relic_bell[slot] = bell ? 0 : (u8)(ps->relic_bell[slot] + 1u);
        if (bell) sim_push_event(sim, SIM_EVENT_RELIC, sim_player(sim)->pos, RELIC_FOURTH_BELL);
    }
    if (relic_worn(ps->equipped, RELIC_SANGUINE_COVENANT)) {
        /* blood for speed: it can bring the mage low, never kill */
        Entity *player = &sim->entities[ps->entity_index];
        i32 price = PG_MAX(player->max_health * (i32)RELIC_COVENANT_HEALTH / 100, 1);
        player->health = PG_MAX(player->health - price, 1);
        sim_push_event(sim, SIM_EVENT_RELIC, player->pos, RELIC_SANGUINE_COVENANT);
    }
    ps->weave_last_spell = (u8)c.id;
    ps->weave_ticks_left = TUNE_WEAVE_WINDOW_TICKS;
    ps->weave_chain = (u8)chain;
    if (c.id == SPELL_HEX_SLAM && combo_step != 0) {
        if (combo_step == 3) {
            ps->combo_step = 0;
            ps->combo_ticks_left = 0;
        } else {
            ps->combo_step = combo_step;
            ps->combo_ticks_left = TUNE_COMBO_WINDOW_TICKS;
        }
    }
    if (c.eff.echo_damage) {
        /* half way to the next cast at the latest, or a held button would
         * start the wait anew each time and the echo never come */
        ps->echo_ticks[slot]  = PG_CLAMP(st.cooldown_ticks / 2u, 1u, SPELLCRAFT_ECHO_TICKS);
        ps->echo_damage[slot] = c.eff.echo_damage;
    }
    return true;
}

static bool cast_from_slot(SimState *sim, const ModifierList *mods, u32 slot)
{
    return cast_from_slot_styled(sim, mods, slot, 0, 0);
}

void sim_update_player_spells(SimState *sim, const SimInput *in, const ModifierList *mods)
{
    static const InputButton SLOT_BUTTON[PLAYER_SPELL_SLOTS] = {
        BUTTON_PRIMARY, BUTTON_SECONDARY, BUTTON_SPELL_3, BUTTON_SPELL_4, BUTTON_SPELL_5,
    };
    PlayerState *ps = &sim->player;

    if (ps->cast_anim_ticks > 0) ps->cast_anim_ticks--;
    if (ps->haste_ticks > 0 && --ps->haste_ticks == 0) ps->haste = 0;
    sim_update_mantle(sim);
    for (int s = 0; s < PLAYER_SPELL_SLOTS; ++s)
        if (ps->spell_cooldown_left[s] > 0) ps->spell_cooldown_left[s]--;
    if (ps->cast_lock_ticks > 0) ps->cast_lock_ticks--;
    if (ps->combo_ticks_left > 0 && --ps->combo_ticks_left == 0) ps->combo_step = 0;
    if (ps->fury_ticks_left > 0 && --ps->fury_ticks_left == 0) ps->fury_stacks = 0;
    if (ps->weave_ticks_left > 0 && --ps->weave_ticks_left == 0) {
        ps->weave_last_spell = SPELL_NONE;
        ps->weave_chain = 0;
    }
    weave_age_queue(ps);
    for (u32 s = 0; s < PLAYER_SPELL_SLOTS; ++s)
        if ((ps->pressed_buttons & SLOT_BUTTON[s]) && ps->slot_spell[s] != SPELL_NONE)
            weave_enqueue(ps, s);

    /* Echoes go off on their own, dash or not. */
    for (u32 s = 0; s < PLAYER_SPELL_SLOTS; ++s)
        if (ps->echo_ticks[s] > 0 && --ps->echo_ticks[s] == 0) cast_echo(sim, mods, s);

    /* Shadowstep: the dash itself casts. */
    if (ps->dash_started) {
        for (u32 s = 0; s < PLAYER_SPELL_SLOTS; ++s) {
            SpellEffects eff;
            sim_slot_effects(sim, s, &eff);
            if (!eff.on_dash || (ps->spell_cooldown_left[s] > 0 && !eff.on_dash_ignores_cooldown)) continue;
            if (cast_from_slot(sim, mods, s)) weave_remove_slot(ps, s);
        }
    }

    /* A dash can carry one Hex Slam. It uses the same chain and weave
     * windows, but has longer reach and a wider arc; other spells wait. */
    if (ps->dash_ticks_left > 0) {
        if (!ps->dash_attack_used && ps->cast_lock_ticks == 0) {
            for (u32 s = 0; s < PLAYER_SPELL_SLOTS; ++s) {
                if (ps->slot_spell[s] != SPELL_HEX_SLAM || !input_held(in, SLOT_BUTTON[s]) || ps->spell_cooldown_left[s] > 0) continue;
                if (cast_from_slot_styled(sim, mods, s, next_combo_step(ps), 1)) {
                    ps->dash_attack_used = 1;
                    weave_remove_slot(ps, s);
                    break;
                }
            }
        }
        return;
    }

    if (ps->cast_lock_ticks > 0) return;

    /* Buffered presses are cast in the order the player made them, even if
     * they arrived during the previous spell's cast. */
    while (ps->weave_count > 0) {
        u8 entry = ps->weave_queue[0];
        u32 slot = entry > 0 ? (u32)(entry - 1u) : (u32)PLAYER_SPELL_SLOTS;
        if (slot >= PLAYER_SPELL_SLOTS || ps->slot_spell[slot] == SPELL_NONE) {
            weave_pop_front(ps);
            continue;
        }
        if (ps->spell_cooldown_left[slot] > 0) break;
        weave_pop_front(ps);
        u8 combo = ps->slot_spell[slot] == SPELL_HEX_SLAM ? next_combo_step(ps) : 0;
        if (cast_from_slot_styled(sim, mods, slot, combo, 0)) return;
    }
    if (ps->weave_count > 0) return;

    /* Holding a button casts whenever its spell is ready. One cast per tick;
     * the lowest ready slot wins. A spell that finds nothing to work on
     * (Corpse Explosion with no corpse) costs nothing and lets the next try. */
    for (u32 s = 0; s < PLAYER_SPELL_SLOTS; ++s) {
        if (ps->slot_spell[s] == SPELL_NONE || !input_held(in, SLOT_BUTTON[s]) || ps->spell_cooldown_left[s] > 0) continue;
        u8 combo = ps->slot_spell[s] == SPELL_HEX_SLAM ? next_combo_step(ps) : 0;
        if (cast_from_slot_styled(sim, mods, s, combo, 0)) break;
    }
}

/* ----------------------------------------------------------------- strikes */

void sim_update_strike(SimState *sim, Entity *strike)
{
    if (strike->timer_ticks > 0 && --strike->timer_ticks > 0) return;
    sim_push_event_flags(sim, SIM_EVENT_STRIKE, strike->pos, strike->radius, sim_event_spell_flags(strike->damage_type, strike->cast_slot));
    area_damage(sim, strike->pos, strike->radius, sim_entity_hit(strike));
    strike->flags |= ENTITY_FLAG_REMOVE;
}

/* ------------------------------------------------------------------- zones */

static Hit zone_hit(const Entity *z, u32 percent)
{
    Hit hit = sim_entity_hit(z);
    hit.amount = PG_MAX((i32)(((i64)hit.amount * percent + 50) / 100), 1);
    hit.flags |= HIT_LINGERING;
    return hit;
}

/* The maw drags every foe in reach towards its centre (bosses are too heavy),
 * gnaws at them on each pulse and collapses on them when it closes. The
 * totem hurls lightning at the nearest foe in reach on each pulse. */
void sim_update_zone(SimState *sim, Entity *z)
{
    const SpellDef *def = spell_def((SpellId)z->spell);
    if (def->zone_kind == SPELL_ZONE_MAW) {
        fx reach = z->radius + FX_ONE;
        for (u32 i = 0; i < sim->entity_count; ++i) {
            Entity *t = &sim->entities[i];
            if (!sim_is_hostile((Team)z->team, t) || t->kind != ENTITY_MOB) continue;
            if (mob_def((MobKind)t->mob_kind)->boss) continue;
            Vec3fx d = v3fx_sub(z->pos, t->pos);
            d.y = 0;
            fx dist = v3fx_length_xz(d);
            if (dist > reach + t->radius || dist <= FX_RATIO(3, 10)) continue;
            fx step = PG_MIN(def->pull, dist - FX_RATIO(3, 10));
            Vec3fx p = v3fx_add(t->pos, v3fx_scale(v3fx_normalize_xz(d), step));
            Vec3fx vel = t->vel;
            sim_resolve_terrain(sim, &p, &vel, t->radius);
            if (!sim_has_room(sim, p)) continue;   /* a wall is between */
            t->pos.x = p.x;
            t->pos.z = p.z;
        }
    }

    if (z->timer_ticks > 0 && --z->timer_ticks == 0) {
        z->timer_ticks = PG_MAX(def->pulse_ticks, 1u);
        if (def->zone_kind == SPELL_ZONE_MAW) {
            sim_push_event(sim, SIM_EVENT_ZONE_PULSE, z->pos, z->radius);
            area_damage(sim, z->pos, z->radius, zone_hit(z, 100));
        } else {
            Entity *best = NULL;
            fx best_dist = z->radius;
            for (u32 i = 0; i < sim->entity_count; ++i) {
                Entity *t = &sim->entities[i];
                if (!sim_is_hostile((Team)z->team, t) || t->kind == ENTITY_PLAYER || t->kind == ENTITY_PUZZLE) continue;
                fx d = sim_distance_xz(t->pos, z->pos);
                if (d <= best_dist) { best = t; best_dist = d; }
            }
            if (best) {
                Vec3fx top = z->pos;
                top.y += z->height;
                sim_push_event(sim, SIM_EVENT_TOTEM_ZAP, best->pos, (i32)z->damage_type);
                sim->events[(sim->event_count - 1u) % SIM_MAX_EVENTS].pos2 = top;
                sim_apply_damage(sim, best, zone_hit(z, 100));
            }
        }
    }

    if (z->life_ticks > 0 && --z->life_ticks > 0) return;
    if (def->zone_kind == SPELL_ZONE_MAW) {
        sim_push_event(sim, SIM_EVENT_MAW_COLLAPSE, z->pos, z->radius);
        area_damage(sim, z->pos, z->radius, zone_hit(z, def->effect_percent));
    }
    z->flags |= ENTITY_FLAG_REMOVE;
}

/* Ember Mantle burns around the mage on every pulse while it lasts. */
void sim_update_mantle(SimState *sim)
{
    PlayerState *ps = &sim->player;
    if (ps->mantle_ticks == 0) return;
    const Entity *p = &sim->entities[ps->entity_index];
    if (ps->mantle_pulse_ticks > 0 && --ps->mantle_pulse_ticks == 0) {
        ps->mantle_pulse_ticks = ps->mantle_period;
        Hit hit = { ps->mantle_damage, ps->mantle_crit, TEAM_PLAYER, ps->mantle_type, ps->mantle_penetration,
                    ps->mantle_slot, HIT_LINGERING, (u8)sim->active_player };
        Vec3fx at = p->pos;
        sim_push_event_flags(sim, SIM_EVENT_MANTLE, at, 1, (u16)fx_to_int(ps->mantle_radius * 10));
        area_damage(sim, at, ps->mantle_radius, hit);
    }
    if (--ps->mantle_ticks == 0) {
        ps->mantle_pulse_ticks = 0;
        sim_push_event_flags(sim, SIM_EVENT_MANTLE, sim->entities[ps->entity_index].pos, 2,
                             (u16)fx_to_int(ps->mantle_radius * 10));
    }
}
