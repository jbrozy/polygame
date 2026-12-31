/* sim_internal.h - helpers shared by the simulation's own files.
 *
 * The sim is split by topic: sim.c (tick loop, player, projectiles, hash),
 * sim_spells.c (casting) and sim_mobs.c (monsters, minions, corpses). They
 * all work on the same SimState with these helpers. Nothing outside src/sim
 * includes this header.
 */
#ifndef PG_SIM_INTERNAL_H
#define PG_SIM_INTERNAL_H

#include "sim.h"
#include "character.h"
#include "party.h"
#include "scars.h"
#include "../world/plots.h"

/* sim.c */
void    sim_push_event_flags(SimState *sim, SimEventType type, Vec3fx pos, i32 amount, u16 flags);
void    sim_push_event(SimState *sim, SimEventType type, Vec3fx pos, i32 amount);
void    sim_push_arc(SimState *sim, Vec3fx from, Vec3fx to, DamageType type);
Entity *sim_spawn_entity(SimState *sim, EntityKind kind, Vec3fx pos);  /* NULL when full */
Entity *sim_find_entity(SimState *sim, u32 id);                        /* NULL when gone */
/* Where something new stands at (x, z): on the land, on the ground floor of a
 * house, or on the dungeon's floor while below. */
fx      sim_ground_at(const SimState *sim, fx x, fx z);
/* The floor under something at 'at', which may be upstairs or one step lower. */
fx      sim_floor_at(const SimState *sim, Vec3fx at);
fx      sim_land_at(const SimState *sim, fx x, fx z);       /* the ground without what is built on it */
bool    sim_solid_at(const SimState *sim, Vec3fx at);       /* dungeon rock, or a block of a building */
bool    sim_has_room(const SimState *sim, Vec3fx at);       /* for someone upright, give or take a step */
/* Pushes a circle out of the forest's trunks and walls, or the dungeon's rock. */
bool    sim_resolve_terrain(SimState *sim, Vec3fx *pos, Vec3fx *vel, fx radius);
void    sim_remove_flagged(SimState *sim);  /* now, order preserving; the player stays at index 0 */
void    sim_move_and_collide(SimState *sim, Entity *e);
void    sim_drop_loot(SimState *sim, Vec3fx pos, u32 percent);
/* What an ordinary monster has on it: never armor, that is crafted (crafting.h). */
void    sim_drop_trinket(SimState *sim, Vec3fx pos, u32 percent);
/* sim_drop_loot with a rarity floor (elites, bosses): RARITY_GREEN = same roll. */
void    sim_drop_loot_min(SimState *sim, Vec3fx pos, u32 percent, Rarity min_rarity);
/* A violet item that always carries a relic (bosses). */
void    sim_drop_relic(SimState *sim, Vec3fx pos);
void    sim_drop_spell_rune(SimState *sim, Vec3fx pos, u32 percent);
void    sim_update_objectives(SimState *sim);

/* sim_accessories.c: the rules of worn accessories that need more than a stat */
void    sim_accessory_struck(SimState *sim, Entity *mage, i32 amount);   /* thorns, the bottled storm */
bool    sim_accessory_deadly(SimState *sim, Entity *mage);               /* true: the mage lives on */
void    sim_accessory_kill(SimState *sim);
void    sim_accessory_dash(SimState *sim);                               /* every tick of a dash */

/* One blow, before the target's resistance. */
typedef enum HitFlag {
    HIT_SECONDARY = 1u << 0,  /* an arc or a blast: does not arc or blast again */
    HIT_BURN      = 1u << 1,  /* a burn pulse: no spell rune effects at all */
    HIT_FINISHER  = 1u << 2,  /* Hex Slam's third hit: heal on a kill */
    HIT_DASH_SLASH= 1u << 3,  /* Hex Slam cast while dashing */
    HIT_LINGERING = 1u << 4,  /* a pulse of something left burning (zones, the mantle) */
} HitFlag;

typedef struct Hit {
    i32 amount;
    u8  crit;         /* 1 if rolled as a crit */
    u8  team;         /* Team of the attacker */
    u8  type;         /* DamageType */
    u8  penetration;  /* percent of the target's resistance ignored */
    u8  slot;         /* loadout slot + 1 whose spell runes ride on the hit, 0 = none */
    u8  flags;        /* HitFlag */
    u8  seat;         /* the mage behind it, for TEAM_PLAYER */
} Hit;

/* The hit a projectile, strike or mob carries. */
static inline Hit sim_entity_hit(const Entity *e)
{
    return (Hit){ e->damage, (u8)(e->crit != 0), e->team, e->damage_type, e->penetration, e->cast_slot, e->hit_flags, e->seat };
}

Entity *sim_spawn_projectile(SimState *sim, Vec3fx pos, Vec3fx vel, fx radius, u32 life_ticks,
                             Hit hit, u32 owner_id, SpellId spell);
/* Damage after resistance. Penetration lowers a positive resistance, at
 * most to 0; the result is clamped to -100..90 % and the damage is never
 * below 1. */
i32     sim_resisted_damage(const Entity *target, Hit hit);
/* Deals damage and handles what follows: knockdowns, deaths, loot, corpses. */
void    sim_apply_damage(SimState *sim, Entity *target, Hit hit);

static inline Vec3fx sim_forward(Angle yaw) { return v3fx(fx_sin(yaw), 0, fx_cos(yaw)); }

static inline bool sim_is_alive_target(const Entity *e)
{
    return (e->flags & ENTITY_FLAG_DAMAGEABLE) && !(e->flags & (ENTITY_FLAG_DOWNED | ENTITY_FLAG_REMOVE));
}

/* Can something on `team` hurt `e`? */
static inline bool sim_is_hostile(Team team, const Entity *e)
{
    return sim_is_alive_target(e) && e->team != team;
}

static inline fx sim_distance_xz(Vec3fx a, Vec3fx b) { return v3fx_length_xz(v3fx_sub(a, b)); }

static inline bool sim_player_alive(const SimState *sim) { return sim_player(sim)->health > 0; }

/* party.c */
static inline SimEvent *sim_last_event(SimState *sim) { return &sim->events[(sim->event_count - 1u) % SIM_MAX_EVENTS]; }
PlayerState *sim_seat_mut(SimState *sim, u32 seat);
bool sim_seat_alive(const SimState *sim, u32 seat);
fx   sim_party_distance(const SimState *sim, Vec3fx at);   /* to the nearest mage still standing */
void sim_select_nearest(SimState *sim, Vec3fx at);
void sim_select_someone(SimState *sim);                    /* a mage still standing, by turns */
void sim_share_gold(SimState *sim, Vec3fx at, u32 gold);   /* to every mage, one event */
bool sim_party_gathered(SimState *sim, Vec3fx at);         /* may the stairs at `at` take everyone? */
void sim_update_fallen(SimState *sim);

/* sim_spells.c */
void sim_update_player_spells(SimState *sim, const SimInput *in, const ModifierList *mods);
void sim_update_strike(SimState *sim, Entity *strike);
void sim_update_zone(SimState *sim, Entity *zone);     /* Hollow Maw, Storm Totem */
void sim_update_mantle(SimState *sim);                 /* Ember Mantle's burns */

/* Raises a skeleton for the player in front of `at`, facing `yaw`. */
Entity *sim_raise_skeleton(SimState *sim, Vec3fx at, Angle yaw, const ModifierList *mods);

/* sim_craft.c: what spell runes do once a spell hits */
/* The resolved spell runes of a loadout slot. */
void sim_slot_effects(const SimState *sim, u32 slot, SpellEffects *out);
/* Hit damage after the target's conditions and the hit's runes (Ambush,
 * shock, frozen), before resistance. */
i32  sim_craft_hit_amount(const SimState *sim, const Entity *target, Hit hit);
/* Heals the mage by `percent` of `dealt`, keeping the fractions. */
void sim_leech(SimState *sim, i32 dealt, u32 percent);
/* After a hit landed for `dealt`: conditions, leech, arcs and blasts. */
void sim_craft_on_hit(SimState *sim, Entity *target, Hit hit, i32 dealt);
/* After a hit killed a monster at `at`: Stormcall, Raise the Fallen, Pyre. */
void sim_craft_on_kill(SimState *sim, Vec3fx at, Hit hit);
/* Burns, chills, freezes and shocks wear off; burns deal their pulses.
 * Returns false if the entity died of its burns. */
bool sim_update_conditions(SimState *sim, Entity *e);
bool sim_player_at_camp(const SimState *sim);
bool sim_forge_preview(const SimState *sim, u32 shape, GeneratedSpell *out, u32 *cost);
bool sim_forge_spell(SimState *sim, u32 shape);
void sim_bounty_on_kill(SimState *sim, const Entity *mob);
/* CMD_ALTAR_INSCRIBE: carves a rune into the spell the altar works on. */
void sim_altar_inscribe(SimState *sim, u32 arg, bool flipped);
/* CMD_ALTAR_REMOVE: takes a piece out of the circle, back into the pouch. */
void sim_altar_remove(SimState *sim, u32 circle_slot);
/* Spell pages (elites, bosses, sometimes trolls) teach unknown base spells. */
/* CMD_ALTAR_LEARN: a known spell into the altar's slot (or the slots trade). */
void sim_altar_learn(SimState *sim, u32 arg);
/* CMD_DEBUG, debug runs only (sim_enable_debug). */
void sim_debug_command(SimState *sim, u32 arg);

/* sim_sites.c */
void    sim_update_sites(SimState *sim);
bool    sim_wall_at(const SimState *sim, fx x, fx z);            /* dungeon rock; never in the forest */
bool    sim_can_see(const SimState *sim, Vec3fx a, Vec3fx b);    /* no dungeon rock in between */
/* Where to walk next on the way to 'to': 'to' itself in sight, else one tile
 * along the dungeon's walking distance to the mage. */
Vec3fx  sim_path_point(const SimState *sim, Vec3fx from, Vec3fx to);
void    sim_boss_slain(SimState *sim, Vec3fx at);
void    sim_keeper_slain(SimState *sim, u32 mob_id, Vec3fx at);   /* no effect unless it kept a cave */

/* sim_mobs.c */
void    sim_update_spawner(SimState *sim);
void    sim_update_world_events(SimState *sim);
void    sim_update_mob(SimState *sim, Entity *mob);
void    sim_update_corpse(Entity *corpse);
/* Spawns a creature of `kind` for `team`, scaled for the current age. */
Entity *sim_spawn_mob(SimState *sim, MobKind kind, Team team, Vec3fx pos);
/* Twists a freshly spawned monster with its land's corruption. */
void    sim_corrupt_mob(Entity *mob, Corruption land);
/* The land a pack is born in, scars included. */
Corruption sim_land_kind(const SimState *sim, Vec3fx pos);
/* Called by sim_apply_damage when a mob's health reaches zero. */
void    sim_kill_mob(SimState *sim, Entity *mob);

/* The parts of the AI that bosses share with everything else. */
Entity *sim_find_prey(SimState *sim, const Entity *mob, Vec3fx from, fx range);
fx      sim_edge_distance(const Entity *a, const Entity *b);
void    sim_face(Entity *mob, Vec3fx towards);
void    sim_walk(const SimState *sim, Entity *mob, Vec3fx towards, fx speed);   /* around corners, never through */
void    sim_fell_trees(SimState *sim, const Entity *mob);                       /* every trunk it touches */

/* sim_bosses.c: called by sim_update_mob for a boss */
#define BOSS_ADDS_MAX 4u
void    sim_boss_force(SimState *sim, Entity *boss, BossMove move, u32 phase);   /* tests and --boss-shots: this one, now */
void    sim_boss_begin_tick(SimState *sim, Entity *boss);                  /* immunities, the change of phase */
void    sim_boss_chase(SimState *sim, Entity *boss, Entity *target);
void    sim_boss_windup(SimState *sim, Entity *boss, Entity *target);      /* target may be NULL here and below */
void    sim_boss_act(SimState *sim, Entity *boss, Entity *target);
u32     sim_boss_windup_ticks(const Entity *boss);
u32     sim_boss_adds(const SimState *sim, Vec3fx around);                 /* lesser monsters near the fight */

/* hazards.c */
Entity *sim_spawn_hazard(SimState *sim, const Entity *boss, HazardKind kind, Vec3fx at, Angle yaw);   /* may be NULL; a boss without an id: nobody's, it dies with no one */
void    hazard_delay(Entity *hazard, u32 ticks);      /* another warning than its table says */
void    sim_update_hazard(SimState *sim, Entity *hazard);
void    sim_hazard_destroyed(SimState *sim, Entity *hazard);               /* sim_apply_damage: its health is gone */
u32     sim_count_hazards(const SimState *sim, const Entity *boss, HazardKind kind);
fx      sim_segment_distance(Vec3fx p, Vec3fx a, Vec3fx b);                /* on the ground plane */

/* sim_puzzles.c */
void    sim_update_puzzles(SimState *sim);
void    sim_puzzle_hit(SimState *sim, Entity *stone, Hit hit);   /* sim_apply_damage hands it over */

/* sim_quests.c */
void    sim_init_quests(SimState *sim);
void    sim_update_quests(SimState *sim, u32 first_event);       /* reads this tick's events */

/* dread.c */
void    sim_update_dread(SimState *sim);                    /* every mage's, in the open */
void    sim_ease_dread(SimState *sim, u32 by);              /* the active mage's */
bool    sim_on_safe_ground(const SimState *sim, Vec3fx at); /* a road, the camp, a settlement */
bool    sim_stillwalker_held(SimState *sim, Entity *mob);   /* once a tick: does a gaze keep it from walking? */
i32     sim_stillwalker_bark(const Entity *mob, Hit hit, i32 amount);   /* what is left of `amount` */

/* elites.c */
u32       sim_elite_threat(const SimState *sim, Vec3fx at);    /* years lived + the world stage there */
EliteRank sim_roll_pack_rank(SimState *sim, Vec3fx at);        /* is a fresh pack elite? */
u16       sim_roll_elite_affixes(SimState *sim, Vec3fx at, EliteRank rank, MobKind kind);
/* Raises a freshly spawned mob to `rank` with these EliteAffix bits. */
void      sim_make_elite(SimState *sim, Entity *mob, EliteRank rank, u16 affixes);
fx        sim_elite_speed(const Entity *mob, fx speed);   /* Hasted, or a scar's surge */
u32       sim_elite_ticks(const Entity *mob, u32 ticks);  /* the same for windups and recoveries */
/* Shielded: how much of `amount` the ward soaks. Any hit resets its regrowth. */
i32       sim_elite_absorb(SimState *sim, Entity *mob, i32 amount);
void      sim_elite_on_blow(SimState *sim, Entity *mob, i32 dealt);  /* Vampiric */
void      sim_update_elite(SimState *sim, Entity *mob);   /* ward, mending, Stalwart */
bool      sim_elite_blink(SimState *sim, Entity *mob, const Entity *target, fx gap);
void      sim_elite_on_death(SimState *sim, const Entity *mob, Vec3fx at);  /* Volatile, loot */
void      sim_debug_spawn_elite(SimState *sim, u32 param);

#endif
