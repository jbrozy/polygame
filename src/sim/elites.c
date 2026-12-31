/* elites.c - elite ranks, modifier rolls and what each modifier does.
 *
 * sim_mobs.c decides where packs appear; this file decides whether a pack is
 * elite, rolls its modifiers, and runs them: the ward, the blink, the mending
 * pulse, the vampire's bite and the volatile burst. Modifiers are bits on the
 * entity (Entity.affixes), so a mob is still one plain row of data.
 */
#include "sim_internal.h"
#include "elites.h"
#include "tuning.h"

static const EliteAffixDef AFFIXES[ELITE_AFFIX_COUNT] = {
    [ELITE_AFFIX_SHIELDED] = { "Shielded", 120, 190, 255, 10, 0 },
    [ELITE_AFFIX_BLINKING] = { "Blinking", 190, 120, 255,  8, 0 },
    [ELITE_AFFIX_VAMPIRIC] = { "Vampiric", 230,  60,  70,  8, 2 },
    [ELITE_AFFIX_VOLATILE] = { "Volatile", 255, 140,  40,  8, 0 },
    [ELITE_AFFIX_HASTED]   = { "Hasted",   255, 235, 120, 10, 0 },
    [ELITE_AFFIX_STALWART] = { "Stalwart", 200, 175, 140,  7, 3 },
    [ELITE_AFFIX_WARDED]   = { "Warded",   160, 230, 210,  7, 4 },
    [ELITE_AFFIX_MENDING]  = { "Mending",  120, 240, 130,  6, 2 },
};

const EliteAffixDef *elite_affix_def(EliteAffix affix)
{
    return &AFFIXES[(u32)affix < ELITE_AFFIX_COUNT ? affix : 0];
}

const char *elite_rank_name(EliteRank rank)
{
    switch (rank) {
    case ELITE_CHAMPION: return "Champion";
    case ELITE_RARE:     return "Rare";
    default:             return "";
    }
}

/* ------------------------------------------------------------------ rolls */

u32 sim_elite_threat(const SimState *sim, Vec3fx at)
{
    return age_years_lived(sim->tick) + ELITE_THREAT_PER_STAGE * sim_stage_at(sim, at);
}

/* How strong each modifier is, in percent of its base. */
static i32 potency(u32 threat)
{
    return (i32)PG_MIN(100u + TUNE_ELITE_POTENCY_PER_THREAT * threat, TUNE_ELITE_POTENCY_MAX);
}

EliteRank sim_roll_pack_rank(SimState *sim, Vec3fx at)
{
    u32 threat = sim_elite_threat(sim, at);
    u32 rare     = PG_MIN(TUNE_ELITE_RARE_PERCENT + TUNE_ELITE_RARE_PER_THREAT * threat, TUNE_ELITE_RARE_MAX);
    u32 champion = PG_MIN(TUNE_ELITE_CHAMPION_PERCENT + TUNE_ELITE_CHAMPION_PER_THREAT * threat, TUNE_ELITE_CHAMPION_MAX);
    u32 roll = (u32)rng_range(&sim->spawn_rng, 0, 99);
    if (roll < rare) return ELITE_RARE;
    if (roll < rare + champion) return ELITE_CHAMPION;
    return ELITE_NONE;
}

static bool affix_fits(EliteAffix a, MobKind kind)
{
    const MobDef *d = mob_def(kind);
    bool ranged = d->keep_distance > 0;
    /* a wisp's bite is an orb and it wants distance, not a blink to the face */
    if (ranged && (a == ELITE_AFFIX_VAMPIRIC || a == ELITE_AFFIX_BLINKING)) return false;
    return true;
}

u16 sim_roll_elite_affixes(SimState *sim, Vec3fx at, EliteRank rank, MobKind kind)
{
    u32 threat = sim_elite_threat(sim, at);
    u32 count = rank == ELITE_RARE ? 2u + threat / TUNE_ELITE_RARE_THREAT_PER_AFFIX
                                   : 1u + threat / TUNE_ELITE_CHAMPION_THREAT_PER_AFFIX;
    count = PG_MIN(count, rank == ELITE_RARE ? TUNE_ELITE_RARE_MAX_AFFIXES : TUNE_ELITE_CHAMPION_MAX_AFFIXES);

    u16 bits = 0;
    for (u32 n = 0; n < count; ++n) {
        i32 total = 0;
        for (u32 a = 0; a < ELITE_AFFIX_COUNT; ++a)
            if (!(bits & (1u << a)) && threat >= AFFIXES[a].min_threat && affix_fits((EliteAffix)a, kind))
                total += AFFIXES[a].weight;
        if (total == 0) break;
        i32 roll = rng_range(&sim->spawn_rng, 0, total - 1);
        for (u32 a = 0; a < ELITE_AFFIX_COUNT; ++a) {
            if ((bits & (1u << a)) || threat < AFFIXES[a].min_threat || !affix_fits((EliteAffix)a, kind)) continue;
            if (roll < AFFIXES[a].weight) { bits |= (u16)(1u << a); break; }
            roll -= AFFIXES[a].weight;
        }
    }
    return bits;
}

static bool has(const Entity *m, EliteAffix a) { return (m->affixes & (1u << a)) != 0; }

void sim_make_elite(SimState *sim, Entity *m, EliteRank rank, u16 affixes)
{
    if (rank == ELITE_NONE) return;
    u32 threat = sim_elite_threat(sim, m->pos);
    bool rare = rank == ELITE_RARE;
    i32 health_pct = (rare ? TUNE_ELITE_RARE_HEALTH : TUNE_ELITE_CHAMPION_HEALTH) + (i32)(TUNE_ELITE_HEALTH_PER_THREAT * threat);
    i32 damage_pct = (rare ? TUNE_ELITE_RARE_DAMAGE : TUNE_ELITE_CHAMPION_DAMAGE) + (i32)(TUNE_ELITE_DAMAGE_PER_THREAT * threat);
    fx  size = rare ? FX_RATIO(122, 100) : FX_RATIO(110, 100);

    m->elite   = (u8)rank;
    m->affixes = affixes;
    if (has(m, ELITE_AFFIX_STALWART)) health_pct += 25;
    m->max_health = PG_MAX((i32)((i64)m->max_health * health_pct / 100), 1);
    m->health     = m->max_health;
    m->damage     = PG_MAX((i32)((i64)m->damage * damage_pct / 100), 1);
    m->radius     = fx_mul(m->radius, size);
    m->height     = fx_mul(m->height, size);
    if (has(m, ELITE_AFFIX_WARDED)) {
        i32 add = TUNE_ELITE_WARDED_RESIST * potency(threat) / 100;
        for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t)
            m->resist[t] = (i8)PG_CLAMP(m->resist[t] + add, -100, MOB_RESIST_MAX);
    }
    if (has(m, ELITE_AFFIX_SHIELDED)) {
        m->ward_max = PG_MAX((i32)((i64)m->max_health * TUNE_ELITE_WARD_PERCENT * potency(threat) / 10000), 1);
        m->ward     = m->ward_max;
    }
    /* stagger the timers so a champion pack does not blink and mend in unison */
    m->elite_timer = (u16)rng_range(&sim->spawn_rng, 30, 90);
}

/* --------------------------------------------------------------- behaviour */

fx sim_elite_speed(const Entity *m, fx speed)
{
    if (has(m, ELITE_AFFIX_HASTED)) speed = fx_mul(speed, FX_RATIO(100 + TUNE_ELITE_HASTE_SPEED, 100));
    return m->surge_ticks ? fx_mul(speed, FX_RATIO(100 + TUNE_SCAR_SURGE_SPEED, 100)) : speed;
}

u32 sim_elite_ticks(const Entity *m, u32 ticks)
{
    if (has(m, ELITE_AFFIX_HASTED)) ticks = PG_MAX(ticks * (100u - TUNE_ELITE_HASTE_QUICKER) / 100u, 1u);
    return m->surge_ticks ? PG_MAX(ticks * (100u - TUNE_SCAR_SURGE_QUICKER) / 100u, 1u) : ticks;
}

i32 sim_elite_absorb(SimState *sim, Entity *m, i32 amount)
{
    m->ward_idle = 0;
    if (m->ward <= 0 || amount <= 0) return 0;
    i32 soaked = PG_MIN(m->ward, amount);
    m->ward -= soaked;
    if (m->ward == 0) sim_push_event_flags(sim, SIM_EVENT_ELITE, m->pos, ELITE_AFFIX_SHIELDED, ELITE_EVENT_BREAK);
    return soaked;
}

void sim_elite_on_blow(SimState *sim, Entity *m, i32 dealt)
{
    if (!has(m, ELITE_AFFIX_VAMPIRIC) || dealt <= 0 || m->health <= 0) return;
    i32 heal = PG_MAX((i32)((i64)dealt * TUNE_ELITE_VAMPIRIC_PERCENT * potency(sim_elite_threat(sim, m->pos)) / 10000), 1);
    heal = PG_MIN(heal, m->max_health - m->health);
    if (heal <= 0) return;
    m->health += heal;
    sim_push_event_flags(sim, SIM_EVENT_ELITE, m->pos, ELITE_AFFIX_VAMPIRIC, 0);
}

static void mend(SimState *sim, Entity *m)
{
    i32 pct = TUNE_ELITE_MEND_PERCENT * potency(sim_elite_threat(sim, m->pos)) / 100;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *o = &sim->entities[i];
        if (o->kind != ENTITY_MOB || o->team != TEAM_MONSTER || !sim_is_alive_target(o)) continue;
        if (mob_def((MobKind)o->mob_kind)->boss) continue;
        if (sim_distance_xz(o->pos, m->pos) > TUNE_ELITE_MEND_RADIUS) continue;
        i32 heal = PG_MAX((i32)((i64)o->max_health * pct / 100), 1);
        o->health = PG_MIN(o->health + heal, o->max_health);
    }
    sim_push_event_flags(sim, SIM_EVENT_ELITE, m->pos, ELITE_AFFIX_MENDING, 0);
}

void sim_update_elite(SimState *sim, Entity *m)
{
    if (!m->elite) return;
    if (has(m, ELITE_AFFIX_STALWART)) {
        m->freeze_ticks = 0;
        m->frozen_more = 0;
        m->stagger_ticks = 0;
        if (m->chill > TUNE_ELITE_STALWART_CHILL) m->chill = TUNE_ELITE_STALWART_CHILL;
    }
    if (m->ward_max > 0 && m->ward < m->ward_max) {
        if (m->ward_idle < TUNE_ELITE_WARD_REGEN_DELAY) m->ward_idle++;
        else m->ward = PG_MIN(m->ward + PG_MAX(m->ward_max / TUNE_ELITE_WARD_REGEN_TICKS, 1), m->ward_max);
    }
    if (m->elite_timer > 0) m->elite_timer--;
    if (m->elite_timer == 0 && has(m, ELITE_AFFIX_MENDING) && m->target_id != 0) {
        m->elite_timer = TUNE_ELITE_MEND_PERIOD;
        mend(sim, m);
    }
}

/* Lands beside the prey, a little in front of it, when it has drifted out of
 * reach. The arrival is a normal chase: the windup still has to play out, so
 * a blink is a warning, not a free hit. */
bool sim_elite_blink(SimState *sim, Entity *m, const Entity *target, fx gap)
{
    if (!has(m, ELITE_AFFIX_BLINKING) || m->elite_timer > 0 || gap < TUNE_ELITE_BLINK_MIN_GAP) return false;
    if (sim->dungeon.active && !sim_can_see(sim, m->pos, target->pos)) return false;
    Angle around = (Angle)(angle_from_xz(m->pos.x - target->pos.x, m->pos.z - target->pos.z)
                           + rng_range(&sim->spawn_rng, -ANGLE_DEGREES(70), ANGLE_DEGREES(70)));
    Vec3fx to = v3fx_add(target->pos, v3fx_scale(sim_forward(around), target->radius + m->radius + TUNE_ELITE_BLINK_LAND));
    sim_resolve_terrain(sim, &to, NULL, m->radius);
    to.y = sim_floor_at(sim, to);
    Vec3fx from = m->pos;
    m->pos = to;
    m->vel = v3fx(0, 0, 0);
    m->yaw = angle_from_xz(target->pos.x - to.x, target->pos.z - to.z);
    m->elite_timer = (u16)PG_MAX((i32)TUNE_ELITE_BLINK_PERIOD - (i32)(sim_elite_threat(sim, to) * 4u), 90);
    m->ai_state = AI_RECOVER;            /* a short daze after the jump: the dodge window */
    m->timer_ticks = TUNE_ELITE_BLINK_DAZE;
    SimEvent *ev = &sim->events[sim->event_count % SIM_MAX_EVENTS];
    sim_push_event_flags(sim, SIM_EVENT_ELITE, to, ELITE_AFFIX_BLINKING, 0);
    ev->pos2 = from;
    return true;
}

/* -------------------------------------------------------------------- death */

void sim_elite_on_death(SimState *sim, const Entity *m, Vec3fx at)
{
    if (!m->elite) return;
    u32 threat = sim_elite_threat(sim, at);
    if (has(m, ELITE_AFFIX_VOLATILE)) {
        Vec3fx p = v3fx(at.x, sim_floor_at(sim, at), at.z);
        Entity *st = sim_spawn_entity(sim, ENTITY_STRIKE, p);
        if (st) {
            st->team        = TEAM_MONSTER;
            st->owner_id    = m->id;
            st->radius      = fx_mul(TUNE_ELITE_VOLATILE_RADIUS, FX_RATIO(m->elite == ELITE_RARE ? 120 : 100, 100));
            st->damage      = PG_MAX((i32)((i64)m->damage * TUNE_ELITE_VOLATILE_DAMAGE * potency(threat) / 10000), 1);
            st->damage_type = m->damage_type;
            st->timer_ticks = TUNE_ELITE_VOLATILE_DELAY;
            sim_push_event_flags(sim, SIM_EVENT_ELITE, p, ELITE_AFFIX_VOLATILE, 0);
        }
    }

    /* Better loot: a sure item of at least blue, and a rare's chance at a
     * violet, both better the more modifiers it carried. */
    u32 mods = 0;
    for (u32 a = 0; a < ELITE_AFFIX_COUNT; ++a) mods += (m->affixes >> a) & 1u;
    if (m->elite == ELITE_RARE) {
        sim_drop_loot_min(sim, at, 100u, RARITY_BLUE);
        u32 violet = PG_MIN(TUNE_ELITE_RARE_VIOLET_PERCENT + mods * TUNE_ELITE_VIOLET_PER_AFFIX + threat, 100u);
        sim_drop_loot_min(sim, at, violet, RARITY_VIOLET);
        sim_drop_spell_rune(sim, at, PG_MIN(40u + mods * 10u, 100u));
    } else {
        sim_drop_loot_min(sim, at, PG_MIN(TUNE_ELITE_CHAMPION_ITEM_PERCENT + mods * 10u, 100u), RARITY_BLUE);
    }
}

/* ------------------------------------------------------------------- debug */

/* A rare and two champions 10 m in front of the camera. param < affix count
 * forces that modifier on all three; anything else rolls them as usual. */
void sim_debug_spawn_elite(SimState *sim, u32 param)
{
    static const MobKind KINDS[] = { MOB_GHOUL, MOB_WOLF, MOB_BOAR, MOB_GHOUL };
    const Entity *p = sim_player(sim);
    Vec3fx centre = v3fx_add(p->pos, v3fx_scale(sim_forward(sim->camera_yaw), FX_INT(10)));
    MobKind kind = KINDS[sim->tick % ARRAY_COUNT(KINDS)];
    for (u32 k = 0; k < 3u; ++k) {
        Vec3fx at = v3fx_add(centre, v3fx_scale(sim_forward((Angle)(sim->camera_yaw + ANGLE_DEGREES(90) * (i32)k)), FX_INT(k ? 2 : 0)));
        sim_resolve_terrain(sim, &at, NULL, mob_def(kind)->radius);
        Entity *m = sim_spawn_mob(sim, kind, TEAM_MONSTER, at);
        if (!m) return;
        EliteRank rank = k == 0 ? ELITE_RARE : ELITE_CHAMPION;
        u16 bits = param < ELITE_AFFIX_COUNT ? (u16)(1u << param) : 0;
        if (rank == ELITE_RARE || bits == 0) bits |= sim_roll_elite_affixes(sim, at, rank, kind);
        sim_make_elite(sim, m, rank, bits);
        m->yaw = angle_from_xz(p->pos.x - at.x, p->pos.z - at.z);
    }
}
