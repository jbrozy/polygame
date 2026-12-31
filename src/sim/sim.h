/* sim.h - the deterministic game simulation.
 *
 * Contract:
 *   same seed + same SIM_VERSION + same sequence of SimInput
 *     => bit-identical SimState after every tick, on every machine.
 *
 * To keep that contract:
 *   - SimState is plain data: no pointers, no heap, copyable with '='.
 *   - Only integer / fixed-point math (see core/fixed.h). No float, no libm.
 *   - No wall clock, no OS calls, no global state. Time is sim->tick.
 *   - Randomness only from sim->rng (or Rngs stored inside SimState).
 *   - Entities are processed in array order, never in hash-map or pointer order.
 *   - Any change that alters outcomes bumps SIM_VERSION so old replays are
 *     rejected instead of silently desyncing.
 */
#ifndef PG_SIM_H
#define PG_SIM_H

#include "../core/base.h"
#include "../core/fixed.h"
#include "../core/rng.h"
#include "input.h"
#include "spells.h"
#include "items.h"
#include "runes.h"
#include "age.h"
#include "mobs.h"
#include "boss_moves.h"
#include "hazards.h"
#include "spellcraft.h"
#include "elites.h"
#include "dread.h"
#include "relics.h"
#include "camp_npc.h"
#include "materials.h"
#include "village.h"
#include "puzzle.h"
#include "quest_book.h"
#include "../world/changes.h"
#include "../world/dungeon.h"

#define SIM_VERSION    66u   /* 66: elites carry scraps of spell pages, a page is a choice of three (spell_pages.h), gold is limited, a light leads to the crypts, 65: the forest hunts who stays in it: dread, snares, hunts, the Stillwalker (dread.h), 64: no Echo rune (relic and armor set still echo), 63: an echo always comes and never costs the mage anything, 62: the mage walks and sprints slower, 61: a body has its whole width among walls, props and pieces end at their height, no trees in towers, 60: roads cross rivers on bridges (bridges.h), 59: every boss fights with moves of its own (boss_moves.h, hazards.h), 58: armor is crafted from what monsters drop, accessories (crafting.h, armor.h, accessories.h), 57: villages and towns trade: a market with prices, households with purses, merchants between settlements, gatherers kept from wild woods (economy.h); errands and the story on the notice board, 56: villagers keep a day, work in steps, marry, leave, ask for help, and tell the story (village.h), 55: people in every village and town, 54: a living village (village.h), 53: procedural buildings of solid blocks that people can walk into (buildings.h, plots.h), bigger towns, 52: slain ladder bosses leave scars in the land (scars.h), 51: the ground is solid blocks (world_block_top): steps, walls, climbing, 50: eroded mountain ranges, winding rivers with headwaters (rivers.h), 49: brooks run through valleys of their own, not up mountains, 48: mountains, plateaus and cliffs (highlands.h), climbing and falling, caves, 47: ruins, crypts and puzzles are the same whatever compiler built the game, 46: packs roam their own den in a wide 45-120 m ring and leave the mage alone until close, 45: packs made 40-54 m out and never in plain sight, gone at 110 m, 44: quests and puzzles, 43: brooks, gloomy and friendly woods, ancient trees and ruins, 42: camp settlers (camp_npc.h), 41: lairs always on open ground, 40: boss ladder and world stages */

typedef enum CampaignStage {
    CAMPAIGN_STAGE_CRYPT = 0,
    CAMPAIGN_STAGE_DROWNED_WYRM,
    CAMPAIGN_STAGE_COUNT
} CampaignStage;
#define SIM_TICK_RATE  60
#define SIM_MAX_ENTITIES 256
#define SIM_MAX_PLAYERS  4
#define SIM_SEAT_ALL     0xFFu
#define SIM_MAX_EVENTS   128  /* ring buffer of recent events, for UI feedback */

typedef enum EntityKind {
    ENTITY_NONE = 0,
    ENTITY_PLAYER,
    ENTITY_TRAINING_DUMMY,  /* takes damage, falls over, gets back up */
    ENTITY_PROJECTILE,
    ENTITY_LOOT,            /* an item or a spell rune lying on the ground */
    ENTITY_MOB,             /* a creature with AI: a monster, or a minion on the player's team */
    ENTITY_STRIKE,          /* a lightning strike about to land: telegraph, then area damage */
    ENTITY_CORPSE,          /* what a dead monster leaves behind, fuel for corpse magic */
    ENTITY_ZONE,            /* a Hollow Maw or a Storm Totem: lasts a while, pulses */
    ENTITY_PUZZLE,          /* a stone of the puzzle that is awake: owner_id = its piece index */
    ENTITY_HAZARD,          /* what a boss's move left in the arena (hazards.h) */
} EntityKind;

/* Who fights whom. Damage only flows between different teams, and monsters
 * only hunt the player's team; neutral things (dummies) are just in the way. */
typedef enum Team {
    TEAM_NEUTRAL = 0,
    TEAM_PLAYER,
    TEAM_MONSTER,
} Team;

typedef enum MobAiState {
    AI_IDLE = 0,    /* wanders near home, looking for targets */
    AI_CHASE,       /* closes in on (or keeps range from) its target */
    AI_WINDUP,      /* attack telegraph: the hit lands when the timer ends */
    AI_RECOVER,     /* after an attack, cannot act */
    AI_ACT,         /* bosses: a move that goes on after its windup (boss_moves.h) */
} MobAiState;

typedef enum EntityFlag {
    ENTITY_FLAG_SOLID      = 1u << 0,  /* blocks movement and projectiles */
    ENTITY_FLAG_STATIC     = 1u << 1,  /* never moves                     */
    ENTITY_FLAG_DAMAGEABLE = 1u << 2,  /* can be hit by spells            */
    ENTITY_FLAG_DOWNED     = 1u << 3,  /* knocked out, waiting to respawn */
    ENTITY_FLAG_REMOVE     = 1u << 4,  /* removed at the end of the tick  */
} EntityFlag;

/* One fat struct for every kind keeps storage flat and iteration simple.
 * Fields a kind does not use stay zero. */
typedef struct Entity {
    u32    id;         /* unique for the whole run, never reused */
    u16    kind;       /* EntityKind */
    u16    flags;      /* EntityFlag bits */
    Vec3fx pos;
    Vec3fx vel;        /* units per tick */
    Vec3fx home;       /* where a respawning entity comes back */
    Angle  yaw;
    u16    hit_flash_ticks;
    fx     radius;
    fx     height;
    i32    health;
    i32    max_health;
    u32    timer_ticks;   /* projectile, loot, corpse: life left; dummy: until respawn;
                             mob: time left in its AI state; strike: until it lands;
                             zone: until its next pulse */
    u32    owner_id;      /* projectile: who cast or spat it */
    u16    spell;         /* projectile: SpellId that spawned it */
    u16    crit;          /* projectile: 1 if the hit was rolled as a crit at cast */
    i32    damage;        /* projectile, strike: snapshotted at cast; mob: per blow */
    u16    bounces;       /* projectile: times it has bounced */
    u8     team;          /* Team */
    u8     mob_kind;      /* mob, corpse: MobKind */
    u8     ai_state;      /* mob: MobAiState */
    u8     corruption;    /* mob, corpse: Corruption of the land it was born in */
    u8     damage_type;   /* projectile, strike, mob: DamageType of its hits */
    u8     penetration;   /* projectile, strike, mob: percent of resistance ignored */
    i8     resist[DAMAGE_TYPE_COUNT]; /* percent; the player's mirror their stats */
    u8     elite;         /* mob, corpse: EliteRank (elites.h), 0 = ordinary */
    u8     encounter_active; /* mob belongs to a seeded hunting ground */
    u16    affixes;       /* mob: EliteAffix bits (elites.h) */
    i32    encounter_x, encounter_z; /* hunting-ground cell, when active */
    i32    ward, ward_max; /* Shielded elite: soaks hits before health */
    u16    ward_idle;     /* ticks since the last hit, for the ward's return */
    u16    elite_timer;   /* elite: until the next blink or mending pulse */
    u32    target_id;     /* mob: who it is after, 0 = nobody */
    u32    life_ticks;    /* mob: minions crumble when it runs out; 0 = forever; zone: life left */
    Item   item;          /* loot: the item */
    SpellRune rune;       /* loot: a spell rune (then item.present is 0) */
    /* Spell runes ride on hits: projectiles, strikes and minions remember
     * the loadout slot that made them (slot + 1, 0 = none). */
    u8     cast_slot;
    u8     hit_flags;     /* HitFlag bits its hits carry */
    /* Conditions from spell runes (spellcraft.h) */
    u8     chill;         /* percent slower while chill_ticks run */
    u8     shock;         /* percent more damage taken while shock_ticks run */
    u16    chill_ticks;
    u16    shock_ticks;
    u16    freeze_ticks;  /* frozen: no AI, no movement */
    u16    stagger_ticks; /* finisher knockback: interrupts AI and moves the body */
    u16    frozen_more;   /* percent more damage taken while frozen */
    u16    burn_ticks;
    i32    burn_pulse;    /* fire damage every SPELLCRAFT_BURN_PULSE ticks */
    /* Boss phase and attack state (zero for non-bosses). */
    u8     boss_phase;     /* 0..2, see BossTemper; Stillwalker: StillwalkerState */
    u8     boss_move;      /* BossMove */
    u8     boss_combo;     /* times the move still repeats itself */
    u8     boss_last_move; /* previous special move, to avoid spam */
    u16    boss_cooldown;  /* ticks before the next special move; Stillwalker: ticks it was stared at */
    Angle  boss_aim_lock;  /* yaw locked late in windup (fair dodge window) */
    /* Co-op (party.h): 0 in a solo run. */
    u8     seat;           /* a mage: their seat; anything else: the mage it came from */
    u8     burn_seat;      /* who lit the fire */
    u16    hazard_arm;     /* hazard: ticks its warning takes, 0 once it is over (hazards.h) */
    u16    surge_ticks;    /* monster: a scar's pulse went through it, faster until this runs out (scars.h) */
} Entity;

#define PLAYER_SPELL_SLOTS 5   /* primary, secondary, keys 1-3 */
#define SPELL_OFFER        3   /* spells a page offers */
#define PLAYER_WEAVE_QUEUE 2   /* buffered next casts while the cadence is busy */
#define PLAYER_BAG_SIZE    20
#define PLAYER_CAMP_GOLD_BASE 60u

typedef enum CampUpgrade {
    CAMP_FORGE = 0,   /* cheaper, stronger forged spells */
    CAMP_WARD,        /* resistances */
    CAMP_REST,        /* faster recovery at camp */
    CAMP_COUNT
} CampUpgrade;

typedef enum PerkId {
    PERK_NONE = 0,
    PERK_VITALITY,
    PERK_SWIFT,
    PERK_POTENCY,
    PERK_HASTE,
    PERK_CRIT,
    PERK_REACH,
    PERK_GREED,
    PERK_WARD,
    PERK_LEECH,
    PERK_BLOODRUSH,
    PERK_COUNT
} PerkId;

typedef enum BountyKind {
    BOUNTY_NONE = 0,
    BOUNTY_ELITE,
    BOUNTY_CRYPT,
    BOUNTY_DESCEND,
    BOUNTY_CORRUPTION,
    BOUNTY_KIND_COUNT
} BountyKind;

#define DISC_BIOME_MOOR    (1u << 0)
#define DISC_BIOME_GROVE   (1u << 1)
#define DISC_BIOME_WOODLAND (1u << 2)
#define DISC_BIOME_THICKET (1u << 3)
#define DISC_BLIGHT        (1u << 4)
#define DISC_HEX           (1u << 5)
#define DISC_DUNGEON       (1u << 6)
#define DISC_SIGIL         (1u << 7)
#define DISC_VICTORY       (1u << 8)
#define DISC_FORGED        (1u << 9)
#define DISC_ELITE         (1u << 10)
#define DISC_GROUND        (1u << 11)

typedef struct PlayerState {
    u32 entity_index;
    u32 dash_ticks_left;     /* >0 while dashing */
    u32 dash_cooldown_left;  /* >0 while dash is recharging */
    u8  grounded;            /* 1 while standing on terrain/floor, 0 airborne */
    fx  view_y;              /* the feet as the camera sees them: steps smoothed out (sim.c, follow_view) */
    u8  dash_attack_used;    /* one dash-slash per dash */
    u8  combo_step;          /* last Hex Slam in the current chain, 0..3 */
    u32 combo_ticks_left;    /* chain window; casting another spell does not break it */
    u8  cast_combo;          /* style of the current cast animation, for renderer */
    u8  cast_dash;           /* current cast was a dash-slash */
    u8  cast_weave;          /* SpellWeave recipe of the current cast animation */
    u32 cast_lock_ticks;     /* short global cadence between direct casts */
    u8  weave_queue[PLAYER_WEAVE_QUEUE];       /* slot + 1, front first */
    u8  weave_queue_ticks[PLAYER_WEAVE_QUEUE]; /* input buffer time left */
    u8  weave_count;         /* entries in weave_queue */
    u8  weave_last_spell;    /* SpellId of the previous direct cast */
    u32 weave_ticks_left;    /* cross-spell priming window */
    u8  weave_chain;         /* consecutive different spells, 1..9 */
    u8  fury_stacks;         /* Bloodrush: 0..TUNE_FURY_MAX_STACKS */
    u32 fury_ticks_left;     /* Bloodrush expires after a short out-of-combat window */
    u32 best_fury;           /* highest Bloodrush stack count this run */
    u16 prev_buttons;        /* for edge detection: pressed this tick */
    u16 pressed_buttons;     /* buttons newly pressed this tick */
    u16 last_cast_spell;     /* SpellId, for the cast animation */
    u32 cast_anim_ticks;
    u16 slot_spell[PLAYER_SPELL_SLOTS];          /* the loadout: SpellId per slot */
    u32 spell_cooldown_left[PLAYER_SPELL_SLOTS];
    u32 damage_dealt;        /* whole run, by the player and their minions */
    u32 kills;               /* monsters slain, for the summary */
    Item equipped[ITEM_SLOT_COUNT];
    Item bag[PLAYER_BAG_SIZE];
    u8   rune_sockets[AGE_MAX_RUNE_SOCKETS];   /* RuneId per socket */
    /* spell crafting (spellcraft.h, altar.h) */
    u32  gold;
    u32  aethran_energy;
    SpellRune spell_runes[PLAYER_SPELL_SLOTS][CIRCLE_SLOTS];  /* each spell's circle: core, rings I-III */
    u16  rebuilds[PLAYER_SPELL_SLOTS];        /* changes made to each spell: the next costs more */
    SpellRune rune_pouch[SPELLCRAFT_POUCH_SIZE];
    u8   altar_spell;        /* loadout slot the altar is working on */
    u8   dash_started;       /* 1 on the tick a dash begins (Shadowstep) */
    u16  haste;              /* Umbral Haste: percent more move speed ... */
    u32  haste_ticks;        /* ... while this runs */
    u32  echo_ticks[PLAYER_SPELL_SLOTS];   /* Tolling Hood, Hollow set: the spell casts again when it reaches 0 */
    u16  echo_damage[PLAYER_SPELL_SLOTS];  /* percent of the hit the echo deals */
    fx   leech_carry;        /* fractions of a health point leeched so far */
    /* base spells the mage knows (SPELL_KNOWN_BIT): spell pages add more */
    u32  known_spells;
    u32  spell_pages;        /* whole pages found this run (spell_pages.h) */
    u16  page_scraps;        /* towards the next one */
    u8   pages_bound;        /* pages put together from scraps: the next takes more */
    u8   pages_waiting;      /* found, spell not chosen yet */
    u8   spell_options[SPELL_OFFER];   /* SpellId on offer, the first is SPELL_NONE when nothing is */
    /* Ember Mantle: a buff that burns around the mage (spells.c) */
    u32  mantle_ticks;       /* time left, 0 = off */
    u32  mantle_pulse_ticks; /* until the next burn */
    u32  mantle_period;      /* ticks between burns */
    i32  mantle_damage;      /* each burn, snapshotted at cast */
    fx   mantle_radius;
    u16  mantle_more;        /* percent more damage for every spell while it burns */
    u8   mantle_crit;
    u8   mantle_type;        /* DamageType */
    u8   mantle_penetration;
    u8   mantle_slot;        /* loadout slot + 1: its runes ride on each burn */
    /* campaign, progression and discoveries */
    u8   sigils;             /* Crypt Lord sigils, 0..3 */
    u8   campaign_won;       /* the Hollow King has fallen */
    u32  crypt_lords_slain;
    u32  elites_slain;
    u32  grounds_cleared;
    u32  discoveries;        /* DISC_* bits earned this run */
    u32  perks_mask;         /* owned PerkId bits */
    u8   perk_options[3];    /* PerkId choices on offer */
    u8   perk_pending;
    u8   camp_level[CAMP_COUNT];
    u32  essence[DAMAGE_TYPE_COUNT];  /* monster essence, by damage type */
    u32  genes[MOB_KIND_COUNT];       /* learned monster traits, by MobKind */
    GeneratedSpell crafted_spells[SPELL_GENERATED_COUNT];
    u8   crafted_count;
    u8   spells_forged;
    u8   bounty_kind;        /* BountyKind */
    u8   bounty_subtype;     /* corruption kind or encounter kind */
    i32  bounty_cell_x, bounty_cell_z;
    fx   bounty_x, bounty_z;
    u32  bounty_expires_tick;
    u32  bounty_reward_gold;
    /* relics (relics.h) and the loot filter (items.h) */
    u8   loot_filter;        /* loot_filter_make bits, 0 = pick up everything */
    u8   relic_bell[PLAYER_SPELL_SLOTS];  /* Fourth Bell: casts of each slot since it last rang */
    /* crafting (materials.h, crafting.h) and accessories (accessories.h) */
    u16  materials[MATERIAL_COUNT];
    Item accessories[ACCESSORY_SLOTS];
    u8   air_jumps_used;     /* since the mage last stood on something */
    u32  storm_ticks;        /* until a bottled storm answers again */
    u32  breath_ticks;       /* until a last breath can be drawn again */
    u16  slow_ticks;         /* standing in something that slows ... */
    u8   slow_percent;       /* ... by this much (hazards.h) */
    u8   held_ticks;         /* held in place: no step, no jump; a dash tears loose */
    u32  revive_ticks;       /* fallen in co-op: how long a companion has knelt here */
    /* what the forest thinks of this mage (dread.h) */
    u16  dread;              /* 0..DREAD_FULL */
    u8   dread_stage;        /* DreadStage */
    Angle hunt_yaw;          /* where the hunt comes from, seen from the mage */
    u32  hunt_ticks;         /* until it is here, 0 = none is on its way */
    u32  snare_ticks;        /* until roots may reach up again */
} PlayerState;

/* A mage who is not the active one (party.h). */
typedef struct PlayerSeat {
    PlayerState state;
    Angle camera_yaw;
    i16   camera_pitch;
    i8    camera_shoulder;
} PlayerSeat;

typedef enum SimEventType {
    SIM_EVENT_NONE = 0,
    SIM_EVENT_DAMAGE,      /* amount = damage dealt at pos           */
    SIM_EVENT_CAST,        /* amount = SpellId cast by the player    */
    SIM_EVENT_KNOCKDOWN,   /* a dummy went down at pos               */
    SIM_EVENT_PROJECTILE_POP, /* a projectile burst at pos, amount = its Team, flags = sim_event_spell_flags */
    SIM_EVENT_PROJECTILE_BOUNCE, /* a projectile bounced at pos, flags = sim_event_spell_flags */
    SIM_EVENT_LOOT_DROP,   /* amount = Rarity                        */
    SIM_EVENT_LOOT_PICKUP, /* amount = Rarity                        */
    SIM_EVENT_AGE_UP,      /* amount = new age in years              */
    SIM_EVENT_STRIKE,      /* a strike landed at pos, amount = radius (fx), flags = sim_event_spell_flags */
    SIM_EVENT_SUMMON,      /* a skeleton rose at pos                 */
    SIM_EVENT_CORPSE_EXPLOSION, /* at pos, amount = radius (fx)      */
    SIM_EVENT_MOB_ATTACK,  /* a mob's attack landed or fired, amount = MobKind */
    SIM_EVENT_MOB_DEATH,   /* amount = MobKind                       */
    SIM_EVENT_PLAYER_DEATH,
    SIM_EVENT_GOLD,        /* amount = gold gained at pos            */
    SIM_EVENT_RUNE_PICKUP, /* a spell rune went into the pouch, amount = Rarity */
    SIM_EVENT_INSCRIBE,    /* a spell was rebuilt at an altar, amount = loadout slot */
    SIM_EVENT_ARC,         /* a hit arced from pos2 to pos, amount = DamageType */
    SIM_EVENT_DETONATE,    /* a hit exploded at pos, amount = radius (fx) */
    SIM_EVENT_FREEZE,      /* a foe froze at pos                     */
    SIM_EVENT_GUARDS_RISE, /* a crypt's guardians woke at pos         */
    SIM_EVENT_DESCEND,     /* the mage went down into a crypt's dungeon */
    SIM_EVENT_ASCEND,      /* and came back out at pos                */
    SIM_EVENT_PORTAL_OPEN, /* the dungeon's boss fell, the way out at pos opened */
    SIM_EVENT_ENCOUNTER,   /* a hunting ground woke, amount = WorldEncounterKind */
    SIM_EVENT_ENCOUNTER_CLEARED, /* its whole pack fell, amount = WorldEncounterKind */
    SIM_EVENT_FURY,        /* Bloodrush gained a stack, amount = stacks */
    SIM_EVENT_HEAL,        /* a finisher restored health, amount = health */
    SIM_EVENT_WEAVE,       /* cross-spell combo, amount = SpellWeave, flags = chain count */
    SIM_EVENT_SIGIL,       /* a Crypt Lord sigil, amount = sigils held */
    SIM_EVENT_VICTORY,     /* the Hollow King fell */
    SIM_EVENT_BOUNTY,      /* bounty completed/new, flags = reward gold */
    SIM_EVENT_PERK,        /* a perk was chosen, amount = PerkId */
    SIM_EVENT_CAMP,        /* a camp upgrade, amount = CampUpgrade | level << 8 */
    SIM_EVENT_FORGE,       /* a procedural spell was forged */
    SIM_EVENT_WORLD_EVENT, /* roaming elite, raid, or corruption surge */
    SIM_EVENT_BOSS_PHASE,  /* boss entered phase amount (1 or 2), flags = MobKind */
    SIM_EVENT_TREE_FELLED, /* a tree at pos went down, amount = PropKind, flags = fall yaw (Angle) */
    SIM_EVENT_BLINK,       /* Umbral Rift: the mage left pos2 and arrived at pos, amount = burst radius (fx) */
    SIM_EVENT_NOVA,        /* Rime Nova burst at pos, amount = radius (fx) */
    SIM_EVENT_ZONE_OPEN,   /* a zone opened at pos, amount = SpellId, flags = radius in tenths of a unit */
    SIM_EVENT_ZONE_PULSE,  /* a Hollow Maw gnawed at pos, amount = radius (fx) */
    SIM_EVENT_MAW_COLLAPSE,/* a Hollow Maw collapsed at pos, amount = radius (fx) */
    SIM_EVENT_BEAM,        /* Soul Siphon from pos2 to pos, amount = DamageType */
    SIM_EVENT_MANTLE,      /* Ember Mantle at pos: amount 0 = lit, 1 = a burn, 2 = went out; flags = radius in tenths */
    SIM_EVENT_TOTEM_ZAP,   /* a Storm Totem at pos2 hurled lightning at pos, amount = DamageType */
    SIM_EVENT_SPELL_LEARNED, /* a spell page taught a spell, amount = SpellId */
    SIM_EVENT_WORLD_STAGE, /* a ladder boss fell: amount = the new world stage, flags = its MobKind (ladder.h) */
    SIM_EVENT_ELITE,       /* an elite modifier fired at pos, amount = EliteAffix, flags = ELITE_EVENT_*;
                              a blink came from pos2 */
    SIM_EVENT_RELIC,       /* a relic acted at pos (a bell rang, a mirror burst, blood was paid), amount = RelicId */
    SIM_EVENT_NPC_ARRIVED, /* a settler came to the camp, amount = CampNpc, pos = where they stand */
    SIM_EVENT_NPC_TRADE,   /* a settler served the mage, amount = NpcOp, flags = CampNpc */
    SIM_EVENT_PUZZLE,      /* amount = PuzzleKind, flags = PuzzleEvent | piece << 8, at that piece or the centre */
    SIM_EVENT_QUEST,       /* amount = index in the quest book, flags = QuestEvent */
    SIM_EVENT_SCAR,        /* a slain boss's scar starts to grow around pos, amount = its ladder tier */
    SIM_EVENT_SCAR_PULSE,  /* its heart at pos beats: a pulse runs out along the veins, amount = tier */
    SIM_EVENT_VILLAGE_TALK, /* two villagers start to talk at pos, amount = one of them, flags = TalkTone (village.h) */
    SIM_EVENT_VILLAGE_SPEAK, /* a mage spoke with a villager, amount = VillageJob, flags = 1 if the eldest there */
    SIM_EVENT_VILLAGE_LIFE,  /* a wedding or a farewell at pos, amount = NewsKind, flags = the villager */
    SIM_EVENT_ERRAND,        /* amount = entry of Villages.errand, flags = ErrandStep it has reached */
    SIM_EVENT_MATERIAL,      /* a mage got a material from the dead at pos, amount = MaterialId, flags = how many */
    SIM_EVENT_MATERIAL_TRADE,/* bought (flags = how many) or sold (0) at a market, amount = MaterialId */
    SIM_EVENT_CRAFT,         /* a thing was made, amount = recipe (crafting.h), flags = Rarity */
    SIM_EVENT_ACCESSORY,     /* an accessory acted at pos, amount = AccessoryId whose rule it was */
    SIM_EVENT_BOSS,          /* amount = BossMove, flags = BossEvent, pos = the boss, pos2 = see BossEvent */
    SIM_EVENT_HAZARD,        /* amount = HazardKind, flags = HazardEvent, pos and pos2 = the hazard's pos and home */
    SIM_EVENT_DREAD,         /* amount = DreadEvent, pos = see there */
    SIM_EVENT_SPELL_PAGE,    /* scraps of a page at pos, amount = held now, flags = needed; flags 0: a whole page, amount = waiting */
} SimEventType;

typedef enum BossEvent {
    BOSS_EVENT_WINDUP = 0,   /* a move starts */
    BOSS_EVENT_STEP,         /* the boss vanished at pos2 and stands at pos */
    BOSS_EVENT_DRAIN,        /* a guard at pos2 gave its marrow */
    BOSS_EVENT_BROKEN,       /* the bark broke */
    BOSS_EVENT_BURST,        /* the bark burst by itself */
    BOSS_EVENT_CRASH,        /* a rampage ended at something harder */
} BossEvent;

typedef enum HazardEvent {
    HAZARD_EVENT_STRUCK = 0, /* its warning is over */
    HAZARD_EVENT_PULSE,      /* the order tolled, the whirlwind threw somebody */
    HAZARD_EVENT_ENDED,      /* it hatched, burst, shut or tore by itself */
    HAZARD_EVENT_BROKEN,     /* somebody destroyed it */
} HazardEvent;

#define SIM_EVENT_FLAG_CRIT      1u
#define SIM_EVENT_FLAG_PLAYER    2u   /* damage: the player was the one hurt */
#define SIM_EVENT_FLAG_RESISTED  4u   /* damage: half or more was resisted */
#define SIM_EVENT_FLAG_WEAK      8u   /* damage: the target is weak to it */
#define SIM_EVENT_FLAG_FINISHER  (1u << 8)  /* cast: 360 degree Hex Slam finisher */
#define SIM_EVENT_FLAG_DASH_SLASH (1u << 9) /* cast: Hex Slam during a dash */
#define SIM_EVENT_FLAG_BLOODRUSH (1u << 10) /* cast: empowered by Bloodrush */
#define SIM_EVENT_FLAG_WEAVE     (1u << 11) /* cast: part of a cross-spell weave */
#define ELITE_EVENT_BREAK        1u   /* elite: the ward broke */
#define SIM_EVENT_FLAG_RELIC     (1u << 12) /* loot drop: the item carries a relic */
#define SIM_EVENT_FLAG_REVIVED   (1u << 13) /* heal: a companion raised the fallen (party.h) */
#define SIM_EVENT_TYPE_SHIFT     4    /* damage: DamageType in bits 4..6 */

typedef enum PuzzleEvent {
    PUZZLE_EVENT_TOUCH = 0,  /* a stone changed: a bowl turned over, a mirror turned, a seal lit */
    PUZZLE_EVENT_NOTE,       /* a singing stone sounds */
    PUZZLE_EVENT_ROUND,      /* chant: a round is done, the next is longer */
    PUZZLE_EVENT_FADE,       /* a seal burnt out */
    PUZZLE_EVENT_DEAF,       /* hit, but not with what it answers to */
    PUZZLE_EVENT_WRONG,      /* wrong note or answer */
    PUZZLE_EVENT_SOLVED,
} PuzzleEvent;

typedef enum QuestEvent { QUEST_EVENT_STARTED = 0, QUEST_EVENT_STEP, QUEST_EVENT_DONE } QuestEvent;

static inline DamageType sim_event_damage_type(u16 flags) { return (DamageType)((flags >> SIM_EVENT_TYPE_SHIFT) & 7u); }

/* Bolts and strikes: what they were made of and the loadout slot + 1 they came
 * from (0: none). For the picture and the sound only; events are not hashed. */
#define SIM_EVENT_SLOT_MASK 7u
static inline u16 sim_event_spell_flags(u8 damage_type, u8 cast_slot) { return (u16)((u32)damage_type << SIM_EVENT_TYPE_SHIFT | (cast_slot & SIM_EVENT_SLOT_MASK)); }

/* Events let the renderer show feedback (damage numbers, flashes, sounds
 * later) without the sim knowing anything about presentation. */
typedef struct SimEvent {
    u32    tick;
    u16    type;    /* SimEventType */
    u16    flags;   /* SIM_EVENT_FLAG_* */
    Vec3fx pos;
    Vec3fx pos2;    /* arcs: where it came from */
    i32    amount;
    u8     seat;    /* the mage it happened to or who caused it (party.h), or SIM_SEAT_ALL */
} SimEvent;

/* What the run remembers about the sites it has met (sites.h): whether a
 * crypt's guardians are up, and whether its dungeon has been cleared. The
 * sites themselves come from the seed; only what the mage did is state. */
typedef enum SiteFlag {
    SITE_FLAG_GUARDED = 1u << 0,   /* guardians raised, until the mage wanders off */
    SITE_FLAG_CLEARED = 1u << 1,   /* the boss is dead: the crypt stays sealed   */
} SiteFlag;

typedef struct SiteRecord {
    i32 cell_x, cell_z;
    u8  flags;   /* SiteFlag */
    u8  pad_[3];
} SiteRecord;

#define SIM_MAX_SITE_RECORDS 32   /* the oldest is forgotten when full */

typedef enum EncounterState {
    ENCOUNTER_STATE_NONE = 0,
    ENCOUNTER_STATE_ACTIVE,
    ENCOUNTER_STATE_CLEARED
} EncounterState;

typedef struct EncounterRecord {
    i32 cell_x, cell_z;
    u8  state;      /* EncounterState */
    u8  kind;       /* WorldEncounterKind */
    u8  pad_[2];
} EncounterRecord;

#define SIM_MAX_ENCOUNTER_RECORDS 32

typedef struct DungeonState {
    u8  active;      /* the mage is down in a dungeon */
    u8  boss_dead;   /* the portal out is open */
    u8  armed;       /* stepped off the stairs since arriving, so they lead back up */
    u8  final_crypt; /* sigils complete: the Hollow King waits below */
    u32 keeper_id;   /* whose death opens the way out of a cave; 0 in a crypt */
    i32 cell_x, cell_z;   /* the crypt or cave above */
    /* Pure functions of the crypt and the mage's tile, kept here as caches
     * so collision and the AI need not rebuild them. Not hashed. */
    DungeonMap map;
    u16 flow[DUNGEON_TILES * DUNGEON_TILES];   /* walking distance to the mage */
} DungeonState;

/* The puzzle near the mage (puzzle.h). Only one is awake at a time and has
 * stones that can be hit; all others are only drawn. Walking away puts it
 * back as it was. Rules in sim_puzzles.c. */
typedef enum PuzzlePhase {
    PUZZLE_PHASE_OPEN = 0,   /* the stones answer */
    PUZZLE_PHASE_QUIET,      /* chant: waits for the mage to come close */
    PUZZLE_PHASE_SONG,       /* chant: the stones sing, `clock` runs down */
    PUZZLE_PHASE_LOCKED,     /* a wrong answer: nothing works until `clock` is 0 */
} PuzzlePhase;

typedef struct PuzzleRecord { u8 place; i32 cell_x, cell_z; } PuzzleRecord;

#define SIM_MAX_PUZZLE_RECORDS 64   /* the oldest is forgotten when full */

typedef struct PuzzleState {
    PuzzleSite site;         /* kind PUZZLE_NONE: none is awake */
    u8  solved;
    u8  count;               /* stones */
    u8  phase;               /* PuzzlePhase */
    u8  round, step;         /* chant: rounds done, notes struck in this one */
    u8  asleep;              /* a fight is on beside it: the stones do not answer */
    u32 clock;
    u8  piece[PUZZLE_MAX_PIECES];   /* lit, or a mirror's turn 0..3 */
    u16 rest[PUZZLE_MAX_PIECES];    /* ticks until it can be hit again */
    u16 glow[PUZZLE_MAX_PIECES];    /* ticks until it goes dark again (seals, singing stones) */
    u32 attempt;             /* wrong answers this run: every one asks something new */
    u32 solved_count;        /* this run; the records below are a ring */
    PuzzleRecord records[SIM_MAX_PUZZLE_RECORDS];
} PuzzleState;

/* How far each quest of the book has come (quest_book.h, sim_quests.c). */
typedef enum QuestStatus { QUEST_WAITING = 0, QUEST_ACTIVE, QUEST_DONE } QuestStatus;

typedef struct QuestProgress {
    u8  status;              /* QuestStatus */
    u8  step;                /* index of the current goal */
    u8  marked;              /* visit goals: the last spot counted is mark_x/z */
    u16 count;               /* towards the current goal */
    i32 mark_x, mark_z;
} QuestProgress;

typedef struct QuestLog {
    u64 book_hash;           /* the quest book this run is played with */
    u32 elites_seen;         /* player.elites_slain when it was last looked at */
    u16 said;                /* (quest << 8) | goal: the talk goal done last, at said_tick (its words) */
    u32 said_tick;
    QuestProgress quest[QUEST_MAX];
} QuestLog;

typedef struct SimState {
    u32    version;
    u64    seed;
    u64    world_seed;       /* derived from seed; terrain and forest come from it */
    u8     campaign_stage;   /* replay-owned objective and boss placement */
    u8     world_stage;      /* ladder bosses slain in turn this run, 0..WORLD_STAGE_MAX (ladder.h) */
    u8     ladder_lair;      /* 1: the current tier's boss waits, in the open or below a crypt, at: */
    fx     ladder_lair_x, ladder_lair_z;   /* where to go next: a cache of ladder_find_lair or ladder_find_crypt, hashed */
    u32    tick;
    Rng    rng;
    Rng    spawn_rng;        /* monster packs only, so crit rolls never reshuffle spawns */
    u32    next_spawn_tick;
    u32    next_bounty_tick;
    u32    next_world_event_tick;
    u32    corruption_surge_ticks;
    Angle  camera_yaw;       /* part of the sim: movement and aim are camera relative */
    i16    camera_pitch;     /* binary angle, up is positive, clamped to the tuning limits */
    i8     camera_shoulder;  /* +1: the camera looks over the right shoulder, -1: the left */
    u8     debug_unlocks;    /* 1: a debug run, everything open and free (sim_enable_debug) */
    u8     debug_invincible; /* 1: no hit reaches the mage (DEBUG_OP_INVINCIBLE), debug runs only */
    u32    next_entity_id;
    u32    entity_count;
    PlayerState player;      /* the active seat's mage (party.h) */
    u32    player_count;     /* 1 in a solo run */
    u32    active_player;    /* not hashed: who is active is bookkeeping */
    u32    gather_ticks;     /* a mage waits on stairs for the others */
    PlayerSeat parked[SIM_MAX_PLAYERS];   /* the active seat's entry is stale */
    Entity entities[SIM_MAX_ENTITIES];
    SimEvent events[SIM_MAX_EVENTS];
    u32    event_count;      /* total ever written; index = count % SIM_MAX_EVENTS */
    u32    site_record_count;  /* total ever written; index = count % SIM_MAX_SITE_RECORDS */
    SiteRecord site_records[SIM_MAX_SITE_RECORDS];
    u32    encounter_record_count;
    EncounterRecord encounter_records[SIM_MAX_ENCOUNTER_RECORDS];
    DungeonState dungeon;
    WorldFelled felled;      /* trees the Drowned Wyrm ploughed through */
    WorldChanges changes;    /* what else this run did to the world for good */
    CampState camp;          /* who has settled at the camp, and what they offer */
    PuzzleState puzzle;
    QuestLog quests;
    Villages    villages;    /* the settlements whose people are or were near a mage */
} SimState;

/* Boss scars (scars.h): the scar whose wounded land lies at `pos`, NULL in
 * sound land and in a dungeon; and the world stage as it counts there. */
const WorldChange *sim_scar_at(const SimState *sim, Vec3fx pos);
u32 sim_stage_at(const SimState *sim, Vec3fx pos);

/* How far the world has turned: every ladder boss slain raises it by one.
 * Spawns, corruption and loot read it (ladder.h). */
#define SIM_HAS_WORLD_STAGE 1
static inline u32 sim_world_stage(const SimState *sim) { return sim->world_stage; }

void sim_init(SimState *sim, u64 seed);
void sim_init_stage(SimState *sim, u64 seed, CampaignStage stage);

/* Debug runs, for testing every spell and rune combination: all five spells
 * in the loadout, every ring of the circle and every rune socket open,
 * infinite gold, the altar works anywhere, and fitting a rune takes nothing
 * from the pouch (CMD_DEBUG refills it with any rune at any rarity). A debug
 * run is never saved as a replay and never counts for the profile. The flag
 * is hashed only when set, so normal runs keep their hashes. */
void sim_enable_debug(SimState *sim);
u32  sim_open_rings(const SimState *sim);    /* circle_open_rings, or all of them */
u32  sim_rune_sockets(const SimState *sim);  /* age_rune_sockets, or all of them */
/* Can this spell go into the loadout: a base spell the mage knows (all of
 * them in a debug run) or a forged spell that exists. */
bool sim_spell_known(const SimState *sim, SpellId id);
/* One tick. `inputs` holds one input per player, by seat. */
void sim_step(SimState *sim, const SimInput *inputs);

/* Hash of everything that affects future ticks. Equal hashes on two machines
 * mean the runs are still in sync; the first differing tick pinpoints a desync. */
u64  sim_hash(const SimState *sim);

const Entity *sim_player(const SimState *sim);

/* Close enough to an altar to carve spell runes (never in a dungeon). */
bool sim_player_at_altar(const SimState *sim);
bool sim_player_at_camp(const SimState *sim);
bool sim_forge_preview(const SimState *sim, u32 shape, GeneratedSpell *out, u32 *cost);
u32 sim_camp_upgrade_cost(const SimState *sim, u32 upgrade);
const char *perk_name(PerkId perk);
const char *perk_text(PerkId perk);
const char *camp_upgrade_name(u32 upgrade);

/* Puzzles (sim_puzzles.c) */
bool sim_puzzle_solved(const SimState *sim, const PuzzleSite *site);
/* The stone the interact button would touch now: a piece index, or -1. */
int  sim_puzzle_in_reach(const SimState *sim);

/* Quests (sim_quests.c). An NPC hands out a quest marked `start npc` with
 * sim_quest_start; false if it runs, is done or does not exist. The one on
 * offer is the first of them whose other start conditions hold, -1 if none. */
bool sim_quest_start(SimState *sim, u32 quest);
int  sim_quest_offered(const SimState *sim);
/* The quest of the book a villager of that trade (or VILLAGE_ELDEST) has to
 * tell, `start villager`, -1 if none. */
int  sim_quest_offered_by(const SimState *sim, u32 job, bool eldest);

/* What the run knows about a site cell; NULL if the mage has not met it. */
const SiteRecord *sim_site_record(const SimState *sim, i32 cell_x, i32 cell_z);
/* State of a seeded hunting ground: NONE, ACTIVE or CLEARED. */
u8 sim_encounter_state(const SimState *sim, i32 cell_x, i32 cell_z);
/* True while a crypt's guardians still stand near it. */
bool sim_crypt_guarded(const SimState *sim, const Site *crypt);

/* Total windup duration of a mob's current attack (varies per boss move/phase). */
u32 sim_mob_windup_ticks(const Entity *m);
/* Where a boss's move that goes on points right now (the jet sweeps). */
Angle sim_boss_act_yaw(const Entity *boss);

/* The boss ladder's world stage (0 = start). Until that lands, elites see 0. */
#ifndef SIM_HAS_WORLD_STAGE
static inline u32 sim_world_stage(const SimState *sim) { (void)sim; return 0; }
#endif

/* In-game time. Speedrun timing uses ticks, never wall-clock time, so lag or
 * a slow PC cannot change a run's time. */
static inline u32 sim_ticks_to_ms(u32 ticks) { return (u32)(((u64)ticks * 1000u) / SIM_TICK_RATE); }

#endif
