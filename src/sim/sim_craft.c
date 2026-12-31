/* sim_craft.c - what spell runes do once a spell lands, and carving them
 * at an altar.
 *
 * A hit remembers the loadout slot that made it (Hit.slot). When it lands,
 * the slot's runes are resolved (spellcraft_resolve) and played here:
 * conditions on the target (shock, burn, chill, freeze), leech, arcs and
 * blasts, and on a kill Stormcall, Raise the Fallen and Pyre. Arcs and blasts
 * are secondary hits: they carry the runes' conditions but never arc or
 * blast again, so one cast always ends.
 */
#include "sim_internal.h"
#include "crafting.h"
#include "ladder.h"
#include "altar.h"
#include "tuning.h"
#include "../world/world.h"

#include <stdio.h>
#include <string.h>

#define CHAIN_MAX 8   /* the most targets one arc chain can visit */

void sim_slot_effects(const SimState *sim, u32 slot, SpellEffects *out)
{
    if (slot >= PLAYER_SPELL_SLOTS) { *out = (SpellEffects){ 0 }; return; }
    SpellDef def;
    spell_def_for_sim(sim, (SpellId)sim->player.slot_spell[slot], &def);
    spellcraft_resolve_def(sim->player.spell_runes[slot], &def, out);
    const Entity *p = sim_player(sim);
    armor_apply(sim->player.equipped, &def, out);
    relic_apply(sim->player.equipped, slot, &def, p->vel.x == 0 && p->vel.z == 0, out);
}

static bool crafted(const SimState *sim, Hit hit, SpellEffects *eff)
{
    if (hit.slot == 0 || hit.team != TEAM_PLAYER || (hit.flags & HIT_BURN)) return false;
    sim_slot_effects(sim, hit.slot - 1u, eff);
    return true;
}

static i32 percent_of(i32 amount, u32 percent) { return (i32)(((i64)amount * percent + 50) / 100); }

i32 sim_craft_hit_amount(const SimState *sim, const Entity *target, Hit hit)
{
    i32 amount = hit.amount;
    SpellEffects eff;
    if (crafted(sim, hit, &eff) && eff.ambush && target->health >= target->max_health)
        amount += percent_of(amount, eff.ambush);
    if (target->shock_ticks)  amount += percent_of(amount, target->shock);
    if (target->freeze_ticks) amount += percent_of(amount, target->frozen_more);
    return amount;
}

/* ------------------------------------------------------------- conditions */

static void ignite(Entity *t, i32 hit_amount, u32 percent, u8 seat)
{
    i32 pulse = percent_of(hit_amount, percent) / (i32)(SPELLCRAFT_BURN_TICKS / SPELLCRAFT_BURN_PULSE);
    pulse = PG_MAX(pulse, 1);
    if (pulse < t->burn_pulse && t->burn_ticks > 0) return;   /* a stronger fire is already burning */
    t->burn_pulse = pulse;
    t->burn_ticks = SPELLCRAFT_BURN_TICKS;
    t->burn_seat  = seat;
}

static void apply_conditions(SimState *sim, Entity *t, Hit hit, const SpellEffects *eff)
{
    if (eff->shock) {
        t->shock = (u8)PG_MAX(t->shock, PG_MIN(eff->shock, 200));
        t->shock_ticks = SPELLCRAFT_SHOCK_TICKS;
    }
    if (eff->ignite) ignite(t, hit.amount, eff->ignite, hit.seat);
    /* Deep Freeze uses up a slow that was already there, so the hit that
     * slows never freezes on its own: it takes two. Bosses cannot be frozen
     * solid — they shrug it off as a brief chill so they cannot be cheesed. */
    bool is_boss = t->kind == ENTITY_MOB && mob_def((MobKind)t->mob_kind)->boss;
    if (eff->freeze_ticks && t->chill_ticks > 0 && t->freeze_ticks == 0 && !is_boss) {
        t->freeze_ticks = eff->freeze_ticks;
        t->frozen_more  = eff->frozen_more_damage;
        t->chill_ticks  = 0;
        t->chill        = 0;
        t->vel          = v3fx(0, 0, 0);
        sim_push_event(sim, SIM_EVENT_FREEZE, t->pos, 0);
    } else if (eff->chill) {
        u32 cap = is_boss ? 20u : 80u;
        t->chill = (u8)PG_MAX(t->chill, PG_MIN(eff->chill, cap));
        t->chill_ticks = is_boss ? SPELLCRAFT_CHILL_TICKS / 2u : SPELLCRAFT_CHILL_TICKS;
    }
}

void sim_leech(SimState *sim, i32 dealt, u32 percent)
{
    Entity *p = &sim->entities[sim->player.entity_index];
    if (p->health <= 0) return;
    PlayerState *ps = &sim->player;
    ps->leech_carry += (fx)(((i64)FX_INT(dealt) * percent) / 100);
    i32 heal = fx_to_int(ps->leech_carry);
    ps->leech_carry -= FX_INT(heal);
    p->health = PG_MIN(p->health + heal, p->max_health);
}

/* ------------------------------------------------------------- arcs, blasts */

static bool in_list(const u32 *ids, u32 n, u32 id)
{
    for (u32 i = 0; i < n; ++i) if (ids[i] == id) return true;
    return false;
}

static Entity *nearest_foe(SimState *sim, Team team, Vec3fx from, fx range, const u32 *skip, u32 skip_count)
{
    Entity *best = NULL;
    fx best_dist = range;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *t = &sim->entities[i];
        if (!sim_is_hostile(team, t) || t->kind == ENTITY_PLAYER || t->kind == ENTITY_PUZZLE || in_list(skip, skip_count, t->id)) continue;
        fx d = sim_distance_xz(t->pos, from);
        if (d <= best_dist) { best = t; best_dist = d; }
    }
    return best;
}

static Hit secondary(Hit hit, u32 percent)
{
    hit.amount = PG_MAX(percent_of(hit.amount, percent), 1);
    hit.flags |= HIT_SECONDARY;
    hit.flags &= (u8)~(HIT_FINISHER | HIT_DASH_SLASH);
    return hit;
}

static void chain(SimState *sim, Entity *first, Hit hit, const SpellEffects *eff)
{
    u32 visited[CHAIN_MAX];
    u32 count = 0, arcs = PG_MIN((u32)eff->chain_targets, CHAIN_MAX - 1u);
    visited[count++] = first->id;
    Vec3fx from = first->pos;
    Hit arc = secondary(hit, eff->chain_damage);
    for (u32 i = 0; i < arcs; ++i) {
        Entity *next = nearest_foe(sim, (Team)hit.team, from, SPELLCRAFT_CHAIN_RANGE, visited, count);
        if (!next) break;
        visited[count++] = next->id;
        sim_push_arc(sim, from, next->pos, (DamageType)hit.type);
        from = next->pos;
        sim_apply_damage(sim, next, arc);
    }
}

static void blast(SimState *sim, Vec3fx at, fx radius, Hit hit, u32 skip_id)
{
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *t = &sim->entities[i];
        if (t->id == skip_id || !sim_is_hostile((Team)hit.team, t) || t->kind == ENTITY_PLAYER) continue;
        if (sim_distance_xz(t->pos, at) > radius + t->radius) continue;
        sim_apply_damage(sim, t, hit);
    }
}

static void apply_gene_on_hit(SimState *sim, Entity *target, Hit hit, i32 dealt)
{
    if (hit.slot == 0 || hit.team != TEAM_PLAYER || (hit.flags & (HIT_SECONDARY | HIT_BURN))) return;
    SpellId spell = (SpellId)sim->player.slot_spell[hit.slot - 1u];
    int gi = generated_index_for_id(spell);
    if (gi < 0 || !sim->player.crafted_spells[gi].present) return;
    MobKind gene = (MobKind)sim->player.crafted_spells[gi].gene;
    switch (gene) {
    case MOB_GHOUL:
        target->chill = (u8)PG_MAX(target->chill, 20u);
        target->chill_ticks = PG_MAX(target->chill_ticks, 120u);
        break;
    case MOB_WISP:
        target->shock = (u8)PG_MAX(target->shock, 15u);
        target->shock_ticks = PG_MAX(target->shock_ticks, 120u);
        break;
    case MOB_BOAR:
        if (target->kind == ENTITY_MOB) {
            Vec3fx away = v3fx_sub(target->pos, sim_player(sim)->pos);
            away.y = 0;
            target->vel = v3fx_scale(v3fx_normalize_xz(away), FX_RATIO(12, 100));
            target->stagger_ticks = PG_MAX(target->stagger_ticks, 8u);
        }
        break;
    case MOB_TROLL:
        target->chill = (u8)PG_MAX(target->chill, 35u);
        target->chill_ticks = PG_MAX(target->chill_ticks, 120u);
        target->stagger_ticks = PG_MAX(target->stagger_ticks, 6u);
        break;
    case MOB_SKELETON:
        if ((u32)rng_range(&sim->rng, 0, 99) < 12) {
            ModifierList mods;
            character_modifiers(sim, &mods);
            sim_raise_skeleton(sim, target->pos, sim_player(sim)->yaw, &mods);
        }
        break;
    case MOB_GRAVE_GUARD:
        sim_leech(sim, dealt, 5);
        break;
    case MOB_BARROW_WIGHT:
        sim_leech(sim, dealt, 10);
        target->chill = (u8)PG_MAX(target->chill, 15u);
        target->chill_ticks = PG_MAX(target->chill_ticks, 120u);
        break;
    case MOB_CRYPT_LORD:
        blast(sim, target->pos, FX_INT(2), secondary(hit, 25), target->id);
        break;
    case MOB_HOLLOW_KING:
        blast(sim, target->pos, FX_INT(2), secondary(hit, 40), target->id);
        break;
    default: break;
    }
}

void sim_craft_on_hit(SimState *sim, Entity *target, Hit hit, i32 dealt)
{
    if (hit.team == TEAM_PLAYER && !(hit.flags & HIT_BURN) && (sim->player.perks_mask & (1u << PERK_LEECH)))
        sim_leech(sim, dealt, 5);
    SpellEffects eff;
    if (!crafted(sim, hit, &eff)) return;

    apply_conditions(sim, target, hit, &eff);
    if (eff.leech) sim_leech(sim, dealt, eff.leech);
    apply_gene_on_hit(sim, target, hit, dealt);
    if (hit.flags & HIT_SECONDARY) return;

    /* the target's position and id are copied first: a blast may kill it */
    Vec3fx at = target->pos;
    u32 id = target->id;
    if (eff.chain_targets && eff.chain_damage) chain(sim, target, hit, &eff);
    if (hit.crit && relic_worn(sim->player.equipped, RELIC_SHATTERED_MIRROR)) {
        sim_push_event(sim, SIM_EVENT_RELIC, at, RELIC_SHATTERED_MIRROR);
        sim_push_event(sim, SIM_EVENT_DETONATE, at, RELIC_MIRROR_RADIUS);
        blast(sim, at, RELIC_MIRROR_RADIUS, secondary(hit, RELIC_MIRROR_DAMAGE), id);
    }
    if (eff.detonate_damage) {
        sim_push_event(sim, SIM_EVENT_DETONATE, at, eff.detonate_radius);
        blast(sim, at, eff.detonate_radius, secondary(hit, eff.detonate_damage), id);
    }
}

void sim_craft_on_kill(SimState *sim, Vec3fx at, Hit hit)
{
    SpellEffects eff;
    if (!crafted(sim, hit, &eff)) return;

    if (eff.stormcall_damage) {
        Entity *t = nearest_foe(sim, (Team)hit.team, at, SPELLCRAFT_STORMCALL_RANGE, NULL, 0);
        if (t) {
            Hit bolt = secondary(hit, eff.stormcall_damage);
            bolt.type = DAMAGE_LIGHTNING;
            sim_push_arc(sim, at, t->pos, DAMAGE_LIGHTNING);
            sim_push_event_flags(sim, SIM_EVENT_STRIKE, t->pos, FX_RATIO(6, 10), sim_event_spell_flags(bolt.type, bolt.slot));
            sim_apply_damage(sim, t, bolt);
        }
    }
    if (eff.raise_chance && (u32)rng_range(&sim->rng, 0, 99) < eff.raise_chance) {
        ModifierList mods;
        character_modifiers(sim, &mods);
        sim_raise_skeleton(sim, at, sim_player(sim)->yaw, &mods);
    }
    if (eff.pyre_damage) {
        for (u32 i = 0; i < sim->entity_count; ++i) {
            Entity *t = &sim->entities[i];
            if (!sim_is_hostile((Team)hit.team, t) || t->kind == ENTITY_PLAYER || t->kind == ENTITY_PUZZLE) continue;
            if (sim_distance_xz(t->pos, at) > SPELLCRAFT_PYRE_RADIUS + t->radius) continue;
            ignite(t, hit.amount, eff.pyre_damage, hit.seat);
        }
    }
}

bool sim_player_at_camp(const SimState *sim)
{
    const Entity *p = sim_player(sim);
    return p->health > 0 && !sim->dungeon.active
        && v3fx_length_xz(v3fx(p->pos.x, 0, p->pos.z)) <= TUNE_CAMP_RADIUS;
}

bool sim_player_at_altar(const SimState *sim)
{
    const Entity *p = sim_player(sim);
    if (sim->debug_unlocks) return p->health > 0;   /* debug runs carve anywhere */
    return p->health > 0 && !sim->dungeon.active
        && (altar_in_reach(sim->world_seed, p->pos.x, p->pos.z) || sim_player_at_camp(sim));
}

bool sim_update_conditions(SimState *sim, Entity *e)
{
    if (e->shock_ticks > 0 && --e->shock_ticks == 0) e->shock = 0;
    if (e->chill_ticks > 0 && --e->chill_ticks == 0) e->chill = 0;
    if (e->freeze_ticks > 0 && --e->freeze_ticks == 0) e->frozen_more = 0;
    if (e->burn_ticks > 0) {
        e->burn_ticks--;
        if (e->burn_ticks % SPELLCRAFT_BURN_PULSE == 0) {
            Hit burn = { e->burn_pulse, 0, TEAM_PLAYER, DAMAGE_FIRE, 0, 0, HIT_BURN, e->burn_seat };
            if (e->burn_ticks == 0) e->burn_pulse = 0;
            sim_apply_damage(sim, e, burn);
        }
    }
    return !(e->flags & ENTITY_FLAG_REMOVE) && !(e->flags & ENTITY_FLAG_DOWNED);
}

/* ------------------------------------------------------------------ altar */

/* Every change at an altar (fitting a piece, taking one out) is a rebuild:
 * it costs gold, more each time. False when the mage cannot pay. */
static bool pay_rebuild(const SimState *sim, PlayerState *ps, u32 spell_slot)
{
    if (sim->debug_unlocks) return true;   /* debug runs: every change is free */
    u32 cost = spellcraft_rebuild_cost(ps->rebuilds[spell_slot]);
    if (ps->gold != UINT32_MAX && ps->gold < cost) return false;
    if (ps->gold != UINT32_MAX) ps->gold -= cost;
    ps->rebuilds[spell_slot]++;
    return true;
}

static SpellRune *free_pouch_space(PlayerState *ps)
{
    for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i)
        if (!ps->rune_pouch[i].kind) return &ps->rune_pouch[i];
    return NULL;
}

/* --------------------------------------------------------- the loadout */

bool sim_spell_known(const SimState *sim, SpellId id)
{
    if (id == SPELL_NONE) return false;
    if (spell_id_is_generated(id)) return sim->player.crafted_spells[generated_index_for_id(id)].present != 0;
    if ((u32)id >= SPELL_COUNT) return false;
    return sim->debug_unlocks || (sim->player.known_spells & SPELL_KNOWN_BIT(id)) != 0;
}

/* CMD_ALTAR_LEARN: puts a known spell into the slot the altar works on. If
 * it already sits in another slot, the two slots trade places, circles and
 * all, so a built spell keeps its runes. A spell swapped in starts on its
 * full cooldown, so swapping is no way to skip one. */
void sim_altar_learn(SimState *sim, u32 arg)
{
    PlayerState *ps = &sim->player;
    u32 slot = ps->altar_spell;
    SpellId id = (SpellId)arg;
    if (slot >= PLAYER_SPELL_SLOTS || !sim_spell_known(sim, id) || !sim_player_at_altar(sim)) return;
    if (ps->slot_spell[slot] == (u16)id) return;
    SpellDef def;
    spell_def_for_sim(sim, id, &def);
    for (u32 other = 0; other < PLAYER_SPELL_SLOTS; ++other) {
        if (other == slot || ps->slot_spell[other] != (u16)id) continue;
        u16 sp = ps->slot_spell[slot];
        ps->slot_spell[slot] = ps->slot_spell[other];
        ps->slot_spell[other] = sp;
        SpellRune tmp[CIRCLE_SLOTS];
        memcpy(tmp, ps->spell_runes[slot], sizeof tmp);
        memcpy(ps->spell_runes[slot], ps->spell_runes[other], sizeof tmp);
        memcpy(ps->spell_runes[other], tmp, sizeof tmp);
        u16 rb = ps->rebuilds[slot]; ps->rebuilds[slot] = ps->rebuilds[other]; ps->rebuilds[other] = rb;
        u32 cd = ps->spell_cooldown_left[slot];
        ps->spell_cooldown_left[slot] = ps->spell_cooldown_left[other];
        ps->spell_cooldown_left[other] = cd;
        ps->echo_ticks[slot] = ps->echo_ticks[other] = 0;
        sim_push_event(sim, SIM_EVENT_INSCRIBE, sim_player(sim)->pos, (i32)slot);
        return;
    }
    ps->slot_spell[slot] = (u16)id;
    ps->spell_cooldown_left[slot] = def.cooldown_ticks;
    ps->echo_ticks[slot] = 0;
    sim_push_event(sim, SIM_EVENT_INSCRIBE, sim_player(sim)->pos, (i32)slot);
}

void sim_altar_inscribe(SimState *sim, u32 arg, bool flipped)
{
    PlayerState *ps = &sim->player;
    const Entity *p = sim_player(sim);
    u32 spell_slot = ps->altar_spell, circle_slot = arg >> 4, pouch = arg & 15u;
    if (spell_slot >= PLAYER_SPELL_SLOTS || circle_slot >= CIRCLE_SLOTS || pouch >= SPELLCRAFT_POUCH_SIZE) return;
    if (!sim_player_at_altar(sim)) return;   /* no carving from afar */

    SpellRune *circle = ps->spell_runes[spell_slot];
    SpellRune piece = ps->rune_pouch[pouch];
    piece.flipped = flipped ? 1u : 0u;
    SpellDef def;
    spell_def_for_sim(sim, (SpellId)ps->slot_spell[spell_slot], &def);
    if (circle_check_place(circle, &def, sim_open_rings(sim), circle_slot, piece).fit != FIT_OK) return;
    if (!pay_rebuild(sim, ps, spell_slot)) return;

    /* a piece it replaces goes back into the pouch, in the place it came from;
     * a debug run keeps the pouch as it is, an endless supply */
    SpellRune old = circle[circle_slot];
    old.flipped = 0;
    circle[circle_slot] = piece;
    if (!sim->debug_unlocks) ps->rune_pouch[pouch] = old;
    sim_push_event(sim, SIM_EVENT_INSCRIBE, p->pos, (i32)spell_slot);
}

void sim_altar_remove(SimState *sim, u32 circle_slot)
{
    PlayerState *ps = &sim->player;
    const Entity *p = sim_player(sim);
    u32 spell_slot = ps->altar_spell;
    if (spell_slot >= PLAYER_SPELL_SLOTS || circle_slot >= CIRCLE_SLOTS) return;
    if (!sim_player_at_altar(sim)) return;
    SpellRune *circle = ps->spell_runes[spell_slot];
    if (circle_check_remove(circle, circle_slot).fit != FIT_OK) return;
    if (sim->debug_unlocks) {                /* debug: the piece simply goes */
        circle[circle_slot] = (SpellRune){ 0 };
        sim_push_event(sim, SIM_EVENT_INSCRIBE, p->pos, (i32)spell_slot);
        return;
    }
    SpellRune *space = free_pouch_space(ps);
    if (!space) return;                      /* a full pouch keeps the piece in the circle */
    if (!pay_rebuild(sim, ps, spell_slot)) return;
    *space = circle[circle_slot];
    space->flipped = 0;
    circle[circle_slot] = (SpellRune){ 0 };
    sim_push_event(sim, SIM_EVENT_INSCRIBE, p->pos, (i32)spell_slot);
}

/* ------------------------------------------------------------ debug runs */

u32 sim_open_rings(const SimState *sim)
{
    return sim->debug_unlocks ? CIRCLE_RING_COUNT : circle_open_rings(sim->tick);
}

u32 sim_rune_sockets(const SimState *sim)
{
    return sim->debug_unlocks ? AGE_MAX_RUNE_SOCKETS : age_rune_sockets(sim->tick);
}

/* Page 0: the four sigils and the ten other group runes, then two stones;
 * page 1: the three bridge stones. */
static const u8 DEBUG_PAGES[DEBUG_POUCH_PAGES][SPELLCRAFT_POUCH_SIZE] = {
    { SRUNE_STORM_SIGIL, SRUNE_GRAVE_SIGIL, SRUNE_EMBER_SIGIL, SRUNE_RIME_SIGIL,
      SRUNE_CHAIN, SRUNE_SPLINTER, SRUNE_AMBUSH,
      SRUNE_DETONATE, SRUNE_HASTE, SRUNE_DEEP_FREEZE, SRUNE_STORMCALL,
      SRUNE_RAISE_FALLEN, SRUNE_PYRE, SRUNE_SHADOWSTEP, SRUNE_FORCE_STONE, SRUNE_FOCUS_STONE },
    { SRUNE_FORCE_STONE, SRUNE_FOCUS_STONE, SRUNE_FLOW_STONE },
};

static void debug_fill_pouch(PlayerState *ps, u32 param)
{
    u32 rarity = PG_MIN(param & 3u, (u32)RARITY_VIOLET), page = (param >> 2) & 1u;
    u16 power = DEBUG_POWER[(param >> 3) & 3u];
    for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i) {
        u8 kind = DEBUG_PAGES[page][i];
        ps->rune_pouch[i] = kind ? (SpellRune){ kind, (u8)rarity, power, 0 } : (SpellRune){ 0 };
    }
}

/* Fills every empty slot of the altar's spell, core first, ring by ring. Each
 * slot takes the first rune that fits (as it is or turned over), at the asked
 * rarity, else blue, else violet; a violet piece has stars on both inner edges
 * and always fits, so the circle always closes. In order, runes of the core
 * sigil's group come first (resonance, milestone), bridge stones last; random
 * shuffles everything, from the seed and the tick. */
static void debug_fill_circle(SimState *sim, u32 param)
{
    PlayerState *ps = &sim->player;
    u32 spell_slot = ps->altar_spell;
    if (spell_slot >= PLAYER_SPELL_SLOTS || ps->slot_spell[spell_slot] == SPELL_NONE) return;
    bool random = param & 1u;
    u32 rarity = PG_MIN((param >> 1) & 3u, (u32)RARITY_VIOLET);
    u16 power = DEBUG_POWER[(param >> 3) & 3u];
    SpellRune *circle = ps->spell_runes[spell_slot];
    SpellDef def;
    spell_def_for_sim(sim, (SpellId)ps->slot_spell[spell_slot], &def);
    Rng rng;
    rng_seed(&rng, rng_derive_seed(sim->seed ^ ((u64)sim->tick << 24), "debug-fill"), spell_slot);

    for (u32 slot = 0; slot < CIRCLE_SLOTS; ++slot) {
        if (circle[slot].kind) continue;
        u8 order[SRUNE_KIND_COUNT];
        u32 n = 0;
        u8 core_group = circle[CIRCLE_CORE].kind ? spell_rune_def((SpellRuneKind)circle[CIRCLE_CORE].kind)->group : GROUP_NONE;
        for (int pass = 0; pass < 3; ++pass)          /* core group, other groups, stones */
            for (u32 k = SRUNE_NONE + 1; k < SRUNE_KIND_COUNT; ++k) {
                u8 g = spell_rune_def((SpellRuneKind)k)->group;
                int want = g == GROUP_NONE ? 2 : g == core_group ? 0 : 1;
                if (random ? pass == 0 : want == pass) order[n++] = (u8)k;
            }
        if (random)
            for (u32 i = n - 1; i > 0; --i) {
                u32 j = (u32)rng_range(&rng, 0, (i32)i);
                u8 t = order[i]; order[i] = order[j]; order[j] = t;
            }
        bool placed = false;
        for (u32 r = rarity; r <= RARITY_VIOLET && !placed; ++r)
            for (u32 i = 0; i < n && !placed; ++i)
                for (u8 flip = 0; flip < 2 && !placed; ++flip) {
                    SpellRune piece = { order[i], (u8)r, power, flip };
                    if (circle_check_place(circle, &def, CIRCLE_RING_COUNT, slot, piece).fit != FIT_OK) continue;
                    circle[slot] = piece;
                    placed = true;
                }
    }
    sim_push_event(sim, SIM_EVENT_INSCRIBE, sim_player(sim)->pos, (i32)spell_slot);
}

/* Sets a boss down for a look at it: the Drowned Wyrm in the nearest river
 * (it lives there), anything else 14 m in front of the camera. MOB_NONE
 * clears them all away again. */
static void debug_spawn_boss(SimState *sim, MobKind kind)
{
    if (kind == MOB_NONE) {
        for (u32 i = 0; i < sim->entity_count; ++i) {
            Entity *e = &sim->entities[i];
            if (e->kind == ENTITY_MOB && e->team == TEAM_MONSTER && mob_def((MobKind)e->mob_kind)->boss)
                e->flags |= ENTITY_FLAG_REMOVE;
        }
        return;
    }
    if (kind >= MOB_KIND_COUNT || !mob_def(kind)->boss) return;

    const Entity *p = sim_player(sim);
    Vec3fx at = v3fx_add(p->pos, v3fx_scale(sim_forward(sim->camera_yaw), FX_INT(14)));
    if (kind == MOB_WATER_SNAKE && !sim->dungeon.active) {
        bool found = false;   /* rings outwards, 4 m apart, 32 bearings each */
        for (i32 r = 8; r <= 120 && !found; r += 4) {
            for (u32 k = 0; k < 32u && !found; ++k) {
                Vec3fx q = v3fx_add(p->pos, v3fx_scale(sim_forward((Angle)(sim->camera_yaw + k * (ANGLE_FULL_TURN / 32u))), FX_INT(r)));
                if (world_river_distance(sim->world_seed, q.x, q.z) < WORLD_RIVER_HALF_WIDTH / 2) { at = q; found = true; }
            }
        }
    }
    sim_resolve_terrain(sim, &at, NULL, mob_def(kind)->radius);
    at.y = sim_ground_at(sim, at.x, at.z);
    Entity *m = sim_spawn_mob(sim, kind, TEAM_MONSTER, at);
    if (m) m->yaw = angle_from_xz(p->pos.x - at.x, p->pos.z - at.z);
}

/* The stage, and the scar of the boss that would have fallen for it, 30 m
 * ahead. The camp heals every wound, so near it the scar opens further out. */
static void debug_set_stage(SimState *sim, u32 stage)
{
    ladder_set_stage(sim, stage);
    if (sim->world_stage == 0) { sim->changes.count = 0; return; }
    Vec3fx ahead = sim_forward(sim->camera_yaw), at = sim_player(sim)->pos;
    do at = v3fx_add(at, v3fx_scale(ahead, FX_INT(30)));
    while (v3fx_length_xz(at) < FX_INT(110));
    sim_add_scar(sim, sim->world_stage - 1u, at);
}

void sim_debug_command(SimState *sim, u32 arg)
{
    PlayerState *ps = &sim->player;
    u32 op = arg >> 5, param = arg & 31u;
    if (op == DEBUG_OP_POUCH) debug_fill_pouch(ps, param);
    else if (op == DEBUG_OP_CLEAR && ps->altar_spell < PLAYER_SPELL_SLOTS) {
        memset(ps->spell_runes[ps->altar_spell], 0, sizeof ps->spell_runes[ps->altar_spell]);
        sim_push_event(sim, SIM_EVENT_INSCRIBE, sim_player(sim)->pos, (i32)ps->altar_spell);
    }
    else if (op == DEBUG_OP_FILL) debug_fill_circle(sim, param);
    else if (op == DEBUG_OP_SPAWN) debug_spawn_boss(sim, (MobKind)param);
    else if (op == DEBUG_OP_STAGE) debug_set_stage(sim, param);
    else if (op == DEBUG_OP_ELITE) sim_debug_spawn_elite(sim, param);
    else if (op == DEBUG_OP_INVINCIBLE) sim->debug_invincible = param != 0;
}

void sim_enable_debug(SimState *sim)
{
    PlayerState *ps = &sim->player;
    sim->debug_unlocks = 1;
    ps->gold = UINT32_MAX;
    ps->known_spells = SPELL_KNOWN_ALL;
    ps->pages_waiting = 0;
    memset(ps->spell_options, 0, sizeof ps->spell_options);
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t) ps->essence[t] = PG_MAX(ps->essence[t], 999u);
    /* every base spell in the loadout: missing ones go into empty slots */
    for (u32 id = SPELL_NONE + 1; id < SPELL_COUNT; ++id) {
        bool have = false;
        for (u32 i = 0; i < PLAYER_SPELL_SLOTS; ++i) have |= ps->slot_spell[i] == id;
        for (u32 i = 0; i < PLAYER_SPELL_SLOTS && !have; ++i)
            if (ps->slot_spell[i] == SPELL_NONE) { ps->slot_spell[i] = (u16)id; have = true; }
    }
    debug_fill_pouch(ps, RARITY_VIOLET);
}

/* ------------------------------------------------------------------ forging */

static i32 forge_scale_i32(i32 v, u32 percent)
{
    return PG_MAX((i32)(((i64)v * percent + 50) / 100), 1);
}

static fx forge_scale_fx(fx v, u32 percent)
{
    return fx_mul(v, FX_INT((i32)percent) / 100);
}

static int forge_first_free_crafted(const SimState *sim)
{
    for (int i = 0; i < SPELL_GENERATED_COUNT; ++i)
        if (!sim->player.crafted_spells[i].present) return i;
    return -1;
}

static int forge_first_empty_slot(const SimState *sim)
{
    for (int i = 0; i < PLAYER_SPELL_SLOTS; ++i)
        if (sim->player.slot_spell[i] == SPELL_NONE) return i;
    return -1;
}

static DamageType forge_element(const SimState *sim, int *rune_index)
{
    const PlayerState *ps = &sim->player;
    if (rune_index) *rune_index = -1;
    for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i) {
        const SpellRune *r = &ps->rune_pouch[i];
        if (r->kind == SRUNE_NONE) continue;
        const SpellRuneDef *d = spell_rune_def((SpellRuneKind)r->kind);
        if (d->type != SRUNE_TYPE_ELEMENT) continue;
        if (rune_index) *rune_index = i;
        return (DamageType)d->element;
    }
    DamageType best = DAMAGE_PHYSICAL;
    u32 best_amt = 0;
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t) {
        if (ps->essence[t] > best_amt) { best_amt = ps->essence[t]; best = (DamageType)t; }
    }
    return best;
}

static MobKind forge_dominant_gene(const SimState *sim, u32 *power_out)
{
    MobKind best = MOB_NONE;
    u32 best_amt = 0;
    for (int k = MOB_GHOUL; k < MOB_KIND_COUNT; ++k) {
        if (sim->player.genes[k] > best_amt) { best_amt = sim->player.genes[k]; best = (MobKind)k; }
    }
    if (power_out) *power_out = best_amt;
    return best_amt >= 2 ? best : MOB_NONE;
}

bool sim_forge_preview(const SimState *sim, u32 shape_arg, GeneratedSpell *out, u32 *cost_out)
{
    if (!out || shape_arg >= SPELL_SHAPE_FORGE_COUNT || !sim_player_at_altar(sim)) return false;
    const PlayerState *ps = &sim->player;
    if (forge_first_free_crafted(sim) < 0 || forge_first_empty_slot(sim) < 0) return false;
    int rune_idx = -1;
    DamageType elem = forge_element(sim, &rune_idx);
    u32 essence_needed = ps->spells_forged == 0 ? 2u : TUNE_FORGE_ESSENCE_COST;
    if (ps->essence[elem] < essence_needed) return false;
    u32 gene_power = 0;
    MobKind gene = forge_dominant_gene(sim, &gene_power);

    u32 tier = 0;
    if (ps->elites_slain >= 3 || ps->crypt_lords_slain >= 1) tier++;
    if (ps->essence[elem] >= 12) tier++;
    if (age_years_lived(sim->tick) >= 6) tier++;
    if (rune_idx >= 0 && ps->rune_pouch[rune_idx].rarity == RARITY_VIOLET) tier++;
    if (gene_power >= 8) tier++;
    if (tier > 3) tier = 3;

    const Entity *player = sim_player(sim);
    CorruptionSample cs = world_corruption(sim->world_seed, player->pos.x, player->pos.z);
    Corruption land = cs.strength >= TUNE_CORRUPT_PACK_STRENGTH ? (Corruption)cs.kind : CORRUPTION_NONE;
    WorldBiome biome = world_biome(sim->world_seed, player->pos.x, player->pos.z);

    memset(out, 0, sizeof *out);
    out->present = 1;
    out->shape = (u8)shape_arg;
    out->damage_type = (u8)elem;
    out->tier = (u8)tier;
    out->gene = (u8)gene;
    out->gene_power = (u8)PG_MIN(gene_power, 255u);
    switch ((SpellShape)shape_arg) {
    case SPELL_SHAPE_PROJECTILE:
        out->damage = 22 + (i32)tier * 3;
        out->cooldown_ticks = 16 + tier * 2;
        out->cast_anim_ticks = 8;
        out->projectile_speed = FX_RATIO(36 + (i32)tier * 2, 60);
        out->projectile_radius = FX_RATIO(22, 100);
        out->projectile_life_ticks = 58;
        break;
    case SPELL_SHAPE_CONE:
        out->damage = 36 + (i32)tier * 5;
        out->cooldown_ticks = 34 + tier * 3;
        out->cast_anim_ticks = 10;
        out->range = FX_RATIO(230 + (i32)tier * 15, 100);
        out->cone_cos = FX_RATIO(55 - (i32)tier * 4, 100);
        break;
    case SPELL_SHAPE_STRIKE:
        out->damage = 48 + (i32)tier * 7;
        out->cooldown_ticks = 56 + tier * 4;
        out->cast_anim_ticks = 10;
        out->range = FX_RATIO(175 + (i32)tier * 12, 100);
        out->cast_range = FX_INT(14);
        out->cone_cos = FX_RATIO(80, 100);
        out->delay_ticks = 18 + tier;
        break;
    case SPELL_SHAPE_SUMMON:
        out->damage = 12 + (i32)tier * 2;
        out->cooldown_ticks = 72;
        out->cast_anim_ticks = 10;
        out->summon_life_ticks = 60u * (18u + tier * 3u);
        out->summon_limit = PG_MIN(2u + tier, 4u);
        out->summon_kind = MOB_SKELETON;
        break;
    case SPELL_SHAPE_CORPSE:
        out->damage = 32 + (i32)tier * 5;
        out->cooldown_ticks = 34 + tier * 2;
        out->cast_anim_ticks = 8;
        out->range = FX_RATIO(290 + (i32)tier * 20, 100);
        out->cast_range = FX_INT(16);
        out->corpse_health_percent = (u16)(12 + tier * 3);
        break;
    }

    if (land == CORRUPTION_BLIGHT && elem == DAMAGE_NECROTIC) out->damage = forge_scale_i32(out->damage, 115);
    if (land == CORRUPTION_HEX && elem == DAMAGE_LIGHTNING) {
        out->damage = forge_scale_i32(out->damage, 115);
        out->cooldown_ticks = PG_MAX(out->cooldown_ticks * 90u / 100u, 1u);
    }
    if (biome == WORLD_BIOME_MOOR && (SpellShape)shape_arg == SPELL_SHAPE_PROJECTILE) {
        out->projectile_speed = forge_scale_fx(out->projectile_speed, 115);
        out->projectile_life_ticks = out->projectile_life_ticks * 115u / 100u;
    }
    if (biome == WORLD_BIOME_THICKET && (SpellShape)shape_arg == SPELL_SHAPE_CONE) {
        out->range = forge_scale_fx(out->range, 115);
        out->damage = forge_scale_i32(out->damage, 110);
    }
    if (biome == WORLD_BIOME_GROVE && (SpellShape)shape_arg == SPELL_SHAPE_SUMMON)
        out->summon_life_ticks = out->summon_life_ticks * 125u / 100u;
    if (biome == WORLD_BIOME_GROVE && (SpellShape)shape_arg == SPELL_SHAPE_CORPSE)
        out->range = forge_scale_fx(out->range, 115);

    switch (gene) {
    case MOB_WOLF:
        if ((SpellShape)shape_arg == SPELL_SHAPE_PROJECTILE) {
            out->projectile_speed = forge_scale_fx(out->projectile_speed, 135);
            out->projectile_life_ticks = out->projectile_life_ticks * 95u / 100u;
        }
        break;
    case MOB_BOAR:
        if ((SpellShape)shape_arg == SPELL_SHAPE_CONE) {
            out->range = forge_scale_fx(out->range, 115);
            out->damage = forge_scale_i32(out->damage, 110);
        }
        break;
    case MOB_TROLL:
        if ((SpellShape)shape_arg == SPELL_SHAPE_STRIKE || (SpellShape)shape_arg == SPELL_SHAPE_CONE) {
            out->range = forge_scale_fx(out->range, 120);
            out->cooldown_ticks = out->cooldown_ticks * 110u / 100u;
        }
        break;
    case MOB_WISP:
        out->damage = forge_scale_i32(out->damage, 105);
        out->cooldown_ticks = PG_MAX(out->cooldown_ticks * 90u / 100u, 1u);
        break;
    case MOB_SKELETON:
        if ((SpellShape)shape_arg == SPELL_SHAPE_SUMMON) {
            out->summon_life_ticks = out->summon_life_ticks * 125u / 100u;
            out->summon_limit = PG_MIN(out->summon_limit + 1u, 5u);
        }
        break;
    case MOB_GHOUL:
        if ((SpellShape)shape_arg == SPELL_SHAPE_CORPSE) out->corpse_health_percent = (u16)PG_MIN(out->corpse_health_percent + 5u, 40u);
        else out->damage = forge_scale_i32(out->damage, 105);
        break;
    case MOB_GRAVE_GUARD:
    case MOB_BARROW_WIGHT:
        out->damage = forge_scale_i32(out->damage, 110);
        break;
    case MOB_CRYPT_LORD:
    case MOB_HOLLOW_KING:
        out->damage = forge_scale_i32(out->damage, 125);
        out->cooldown_ticks = out->cooldown_ticks * 110u / 100u;
        break;
    default: break;
    }

    u32 cost = 90u + tier * 75u;
    u32 discount = (u32)ps->camp_level[CAMP_FORGE] * 20u;
    if (discount > 60u) discount = 60u;
    cost = cost * (100u - discount) / 100u;
    if (cost < 25u) cost = 25u;
    if (ps->spells_forged == 0) cost = 10u;
    if (cost_out) *cost_out = cost;
    if (ps->gold < cost) return false;

    static const char *const ELEM_PREFIX[DAMAGE_TYPE_COUNT] = { "Iron", "Grave", "Storm", "Ember", "Rime" };
    static const char *const GENE_WORD[MOB_KIND_COUNT] = { "", "Ghoul", "Wolf", "Wisp", "Boar", "Troll", "Bone", "Oath", "Wight", "Lord", "King",
        "Wyrm", "Hound", "Tempest", "Barrow", "Brood", "Crone", "Elder", "Still" };
    static const char *const SHAPE_NOUN[SPELL_SHAPE_COUNT] = { "Lance", "Brand", "Sigil", "Thrall", "Bloom" };
    static const char *const TIER_SUFFIX[4] = { "", " Minor", " Major", " Prime" };
    const char *prefix = land == CORRUPTION_BLIGHT ? "Blight" : land == CORRUPTION_HEX ? "Hex" : ELEM_PREFIX[elem];
    if (gene != MOB_NONE)
        snprintf(out->name, sizeof out->name, "%s %s %s%s", prefix, GENE_WORD[gene], SHAPE_NOUN[shape_arg], TIER_SUFFIX[tier]);
    else
        snprintf(out->name, sizeof out->name, "%s %s%s", prefix, SHAPE_NOUN[shape_arg], TIER_SUFFIX[tier]);
    return true;
}

bool sim_forge_spell(SimState *sim, u32 shape_arg)
{
    GeneratedSpell g;
    u32 cost = 0;
    if (!sim_forge_preview(sim, shape_arg, &g, &cost)) return false;
    PlayerState *ps = &sim->player;
    const Entity *p = sim_player(sim);
    int rune_idx = -1;
    (void)forge_element(sim, &rune_idx);
    int idx = forge_first_free_crafted(sim);
    int slot = forge_first_empty_slot(sim);
    if (idx < 0 || slot < 0) return false;
    u32 essence_needed = ps->spells_forged == 0 ? 2u : TUNE_FORGE_ESSENCE_COST;
    if (ps->essence[g.damage_type] < essence_needed || (ps->gold != UINT32_MAX && ps->gold < cost)) return false;
    if (rune_idx >= 0) ps->rune_pouch[rune_idx] = (SpellRune){ 0 };
    ps->essence[g.damage_type] -= essence_needed;
    if (ps->gold != UINT32_MAX) ps->gold -= cost;
    ps->crafted_spells[idx] = g;
    ps->crafted_count = 0;
    for (int i = 0; i < SPELL_GENERATED_COUNT; ++i)
        if (ps->crafted_spells[i].present) ps->crafted_count++;
    ps->slot_spell[slot] = (u16)SPELL_GENERATED_ID(idx);
    ps->spell_cooldown_left[slot] = 0;
    ps->altar_spell = (u8)slot;
    ps->spells_forged++;
    ps->discoveries |= DISC_FORGED;
    sim_push_event(sim, SIM_EVENT_FORGE, p->pos, (i32)SPELL_GENERATED_ID(idx));
    return true;
}
