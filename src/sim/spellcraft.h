/* spellcraft.h - spell runes, fitted into a spell's circle at an altar.
 *
 * Character runes (runes.h) shape the whole mage. Spell runes shape one
 * spell. Each of the five loadout slots has a spell circle: a core and three
 * rings around it, empty until the mage fills them (spellcircle, below).
 * A rune is a puzzle piece: it fits only some rings, and its edges must
 * match the edges of the pieces it rests on. Spell runes drop from monsters
 * with a rarity and a rolled power, and are fitted at an altar for gold
 * (altar.h, the CMD_ALTAR_* commands).
 *
 * A rune belongs to one of five synergy groups (bridge stones to none) and
 * is an element, a form, a trigger or a bridge. Two runes of one group in a
 * spell give the group's bonus, three its milestone. Everything a circle does
 * is resolved into one plain SpellEffects struct (spellcraft_resolve), which
 * the sim plays and the altar shows, so the tooltip can never lie.
 *
 * Every value here changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_SPELLCRAFT_H
#define PG_SPELLCRAFT_H

#include "../core/rng.h"
#include "stats.h"
#include "items.h"
#include "spells.h"

typedef enum SpellRuneGroup {
    GROUP_STORM,       /* lightning: arcs, shocks, more hits       */
    GROUP_NECROMANCY,  /* death: drains, the dead rise             */
    GROUP_EMBER,       /* fire: burns and blasts                   */
    GROUP_FROST,       /* cold: slows, splinters, freezes          */
    GROUP_SHADOW,      /* movement: dash casts, haste, ambush      */
    GROUP_COUNT,
    GROUP_NONE = GROUP_COUNT   /* bridge stones belong to no group */
} SpellRuneGroup;

typedef enum SpellRuneType {
    SRUNE_TYPE_ELEMENT,  /* converts the damage type, adds a condition */
    SRUNE_TYPE_FORM,     /* changes how the spell plays               */
    SRUNE_TYPE_TRIGGER,  /* fires on an event: a kill, a dash, a hit  */
    SRUNE_TYPE_BRIDGE,   /* a plain stone that joins edges, small bonus */
} SpellRuneType;

typedef enum SpellRuneKind {
    SRUNE_NONE = 0,
    SRUNE_STORM_SIGIL, SRUNE_CHAIN,  SRUNE_STORMCALL,
    SRUNE_GRAVE_SIGIL, SRUNE_RAISE_FALLEN,
    SRUNE_EMBER_SIGIL, SRUNE_DETONATE, SRUNE_PYRE,
    SRUNE_RIME_SIGIL,  SRUNE_SPLINTER, SRUNE_DEEP_FREEZE,
    SRUNE_SHADOWSTEP,  SRUNE_HASTE,  SRUNE_AMBUSH,
    SRUNE_FORCE_STONE, SRUNE_FOCUS_STONE, SRUNE_FLOW_STONE,
    SRUNE_KIND_COUNT
} SpellRuneKind;

/* One rune: what it is, how rare, how strong. Power scales the rune's main
 * number (100 = the table value); it rises with the mage's age, uncapped. */
typedef struct SpellRune {
    u8  kind;        /* SpellRuneKind, 0 = empty */
    u8  rarity;      /* Rarity */
    u16 power;       /* percent */
    u8  flipped;     /* in a circle: mirrored, left and right edges swap */
} SpellRune;

typedef struct SpellRuneDef {
    const char *name;
    const char *text;      /* what it does, %d is its main number at this power */
    u8  group;             /* SpellRuneGroup */
    u8  type;              /* SpellRuneType  */
    u8  element;           /* element runes: the DamageType they convert to */
    u16 shape_mask;        /* bit per SpellShape it fits; 0 = every spell */
    i16 value;             /* main number at power 100, percent (or ticks, see text) */
    i16 cast_speed;        /* percent "more" cast speed, negative: the price of the slot */
    u8  ring_mask;         /* bit per circle ring it fits (CIRCLE_RING_*) */
    u8  edge_in[2];        /* CircleEdge on its inner side: left, right   */
    u8  edge_out[2];       /* CircleEdge on its outer side: left, right   */
} SpellRuneDef;

typedef struct SpellRuneGroupDef {
    const char *name;
    const char *bonus_text;      /* two runes of the group */
    const char *milestone_text;  /* milestone_at runes of the group */
    u8 milestone_at;             /* as many as the group has to give a spell, three at most */
} SpellRuneGroupDef;

#define SPELLCRAFT_POUCH_SIZE 16
#define SPELLCRAFT_BONUS_AT 2

/* Everything a spell's runes add up to. Percent values are whole percents;
 * 0 means the effect is off. Filled only by spellcraft_resolve. */
typedef struct SpellEffects {
    u8  has_element;
    u8  element;            /* DamageType */
    u8  group_count[GROUP_COUNT];
    u8  rings_closed;       /* bit per ring whose every segment is filled */
    i16 more_cast_speed;    /* percent more cast speed, usually negative */
    i16 more_damage;        /* percent more damage (Force stones, a closed inner ring) */
    i16 crit_chance;        /* flat percent */
    /* element conditions */
    u16 shock;              /* hits: target takes this % more damage for SPELLCRAFT_SHOCK_TICKS */
    u16 leech;              /* % of damage dealt heals the mage */
    u16 ignite;             /* % of the hit burns over SPELLCRAFT_BURN_TICKS */
    u16 chill;              /* % slow for SPELLCRAFT_CHILL_TICKS */
    /* forms */
    u8  chain_targets;
    u16 chain_damage;       /* % of the hit per arc */
    u16 echo_damage;        /* % of the hit for the echo cast */
    u16 detonate_damage;    /* % of the hit to others near the target */
    fx  detonate_radius;
    u8  splinters;          /* extra projectiles or strikes */
    u16 splinter_damage;
    u16 haste;              /* % more move speed after a cast */
    u16 ambush;             /* % more damage against foes at full health */
    /* triggers */
    u16 stormcall_damage;   /* on kill: lightning into the next foe */
    u16 raise_chance;       /* on kill: % chance a skeleton rises */
    u16 pyre_damage;        /* on kill: % of the hit burns foes around the dead */
    u16 freeze_ticks;       /* on hit against a chilled foe */
    u16 frozen_more_damage; /* frost milestone: frozen foes take this % more */
    u8  on_dash;            /* Shadowstep: dashing casts the spell */
    u8  on_dash_ignores_cooldown;
} SpellEffects;

#define SPELLCRAFT_SHOCK_TICKS   120u
#define SPELLCRAFT_BURN_TICKS    120u
#define SPELLCRAFT_BURN_PULSE    30u     /* a burn deals its damage in 4 pulses */
#define SPELLCRAFT_CHILL_TICKS   120u
#define SPELLCRAFT_HASTE_TICKS   90u
#define SPELLCRAFT_ECHO_TICKS    24u     /* at most; fast spells echo half way to the next cast */
#define SPELLCRAFT_CHAIN_RANGE   FX_INT(6)
#define SPELLCRAFT_STORMCALL_RANGE FX_INT(8)
#define SPELLCRAFT_PYRE_RADIUS   FX_INT(3)
#define SPELLCRAFT_SPLINTER_ANGLE ANGLE_DEGREES(12)
#define SPELLCRAFT_SPLINTER_OFFSET FX_RATIO(25, 10)

const SpellRuneDef      *spell_rune_def(SpellRuneKind kind);
const SpellRuneGroupDef *spell_rune_group_def(SpellRuneGroup group);

/* The rune's main number at its power, as shown and as played. */
i32  spell_rune_value(const SpellRune *rune);
bool spell_rune_fits(SpellRuneKind kind, SpellId spell);
bool spell_rune_fits_def(SpellRuneKind kind, const SpellDef *def);


/* Gold for the next change to a spell that has been rebuilt `rebuilds` times. */
u32  spellcraft_rebuild_cost(u32 rebuilds);

/* A random rune dropped at this age. */
void spell_rune_generate(SpellRune *out, Rng *rng, u32 years_lived, fx rarity_bonus);
/* One rarity up (a runesmith's work, camp_npc.c): the power moves up with it,
 * keeping its place in the range and what age has added. Violet stays violet. */
void spell_rune_promote(SpellRune *rune);

/* ------------------------------------------------------------ the circle
 *
 * Slot 0 is the core. Ring I (slots 1-3) has three segments of 120 degrees,
 * segment i centred on core port i (0 degrees is up, angles go clockwise).
 * Ring II (slots 4-6) is turned by 60 degrees: segment j bridges the right
 * half of Ring I segment j and the left half of segment j+1. Ring III
 * (slots 7-12) has six segments of 60 degrees, two on each Ring II segment.
 *
 * Every piece has a left and a right edge on its inner and outer side. A
 * piece fits when each of its inner edges matches the outer edge below it.
 * The core's outer edges are its three ports, given by its element: the
 * spell's own element while the core is empty, a sigil's once it holds one.
 * Blue runes have a star (fits anything) as their left inner edge, violet
 * runes on both. The circle is built from the core out, so every piece in
 * it is powered; a piece that something rests on cannot be taken out.
 */
typedef enum CircleEdge {
    EDGE_NONE = 0,
    EDGE_THORN,   /* a spike          */
    EDGE_ARC,     /* a round tab      */
    EDGE_TOOTH,   /* a square tooth   */
    EDGE_WAVE,    /* a wavy tongue    */
    EDGE_STAR,    /* fits every edge  */
    EDGE_COUNT
} CircleEdge;

enum { CIRCLE_RING_CORE, CIRCLE_RING_INNER, CIRCLE_RING_MIDDLE, CIRCLE_RING_OUTER, CIRCLE_RING_COUNT };
#define CIRCLE_RING_BIT(r) (u8)(1u << (r))

#define CIRCLE_SLOTS 13
#define CIRCLE_CORE  0

typedef enum CircleFit {
    FIT_OK = 0,
    FIT_EMPTY_PIECE,    /* nothing to place                              */
    FIT_LOCKED,         /* the ring opens later in life                  */
    FIT_WRONG_RING,     /* the piece does not belong in this ring        */
    FIT_WRONG_SHAPE,    /* the piece does not work with this spell       */
    FIT_TWICE,          /* the spell already has this rune               */
    FIT_NOTHING_BELOW,  /* a segment it rests on is still empty          */
    FIT_EDGE_BELOW,     /* an inner edge does not match the piece below  */
    FIT_EDGE_ABOVE,     /* a piece above would no longer fit its edge     */
    FIT_HOLDS_PIECES,   /* removing: something rests on it               */
} CircleFit;

/* Why a piece fits or not, and which edges met where. */
typedef struct CircleCheck {
    CircleFit fit;
    u8 at_slot;     /* the slot whose edge failed, for EDGE_ and NOTHING_ */
    u8 needed;      /* CircleEdge the slot offers */
    u8 offered;     /* CircleEdge the piece brings */
} CircleCheck;

u32  circle_ring_of(u32 slot);
u32  circle_ring_first(u32 ring);
u32  circle_ring_size(u32 ring);
/* Where a slot sits, in degrees clockwise from up: its start and its span. */
void circle_slot_arc(u32 slot, i32 *start_deg, i32 *span_deg);
/* The slots below a slot (one or two), or above it (up to three). */
u32  circle_below(u32 slot, u8 out[2]);
u32  circle_above(u32 slot, u8 out[3]);

/* Rings open with age: the core and Ring I from the start, Ring II at
 * 6 years lived, Ring III at 15. */
u32  circle_open_rings(u32 tick);                /* 2, 3 or 4 (core counts) */
u32  circle_ticks_until_next_ring(u32 tick);     /* 0 when all are open */

/* The element a circle gives its spell: the core sigil's, else the spell's own. */
DamageType circle_element(const SpellRune *circle, const SpellDef *def);
/* The core's three port edges for an element. */
void circle_core_ports(DamageType element, u8 out[3]);
/* A placed piece's edges, after rarity stars and mirroring. */
void circle_piece_edges(const SpellRune *piece, u8 in[2], u8 out[2]);
/* The edge a slot offers on the outer side of one of its halves (0 left,
 * 1 right); the core has three ports instead of halves. */
u8   circle_outer_edge(const SpellRune *circle, const SpellDef *def, u32 slot, u32 half);
bool circle_edges_match(u8 a, u8 b);

/* Could `piece` go into `slot` (replacing what is there)? */
CircleCheck circle_check_place(const SpellRune *circle, const SpellDef *def, u32 open_rings,
                               u32 slot, SpellRune piece);
CircleCheck circle_check_remove(const SpellRune *circle, u32 slot);
/* Which pieces of a circle carry power (connected to the core by matching
 * edges). Pieces placed by the altar always do; resolve skips the rest. */
void circle_powered(const SpellRune *circle, const SpellDef *def, bool out[CIRCLE_SLOTS]);
bool circle_ring_closed(const SpellRune *circle, u32 ring);
/* Resonance: a piece resting only on pieces of its own group (the core
 * counts with its sigil) works at 125 %. */
bool circle_resonant(const SpellRune *circle, u32 slot);

const char *circle_edge_name(CircleEdge e);
const char *circle_fit_text(CircleFit fit);

/* Adds up a spell's circle (CIRCLE_SLOTS runes). */
void spellcraft_resolve(const SpellRune *circle, SpellId spell, SpellEffects *out);
void spellcraft_resolve_def(const SpellRune *circle, const SpellDef *def, SpellEffects *out);

#endif
