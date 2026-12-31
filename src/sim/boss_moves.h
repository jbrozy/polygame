/* boss_moves.h - what each boss can do, as data.
 *
 * Every boss fights with moves of its own; no move belongs to two of them.
 * A move is a row in a table (boss_moves.c): whose it is, when it may be
 * picked, how long its warning and its aftermath last. What it does when the
 * warning ends is one case in sim_bosses.c, and what it leaves lying about
 * is a hazard (hazards.h).
 *
 *   Crypt Lord     bones and graves: the ground is his
 *   Hollow King    orders, ghosts and royal blades: he fights with a court
 *   Drowned Wyrm   water: it pushes, pulls and encircles
 *   Rot Mother     brood, spores, bile: the arena fills up
 *   Storm Crone    lightning and wind, from afar
 *   Elder Troll    earth, stone, roots and his own weight
 *
 * Every value changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_BOSS_MOVES_H
#define PG_BOSS_MOVES_H

#include "../core/fixed.h"
#include "mobs.h"

typedef enum BossMove {
    BOSS_MOVE_NONE = 0,
    BOSS_MOVE_PHASE,           /* the roar between two phases; what it does depends on the boss */

    LORD_REAP,                 /* a scythe-wide sweep that misses whoever stands at his feet */
    LORD_BONE_SPINE,           /* a row of spikes breaks out of the ground towards the mage */
    LORD_BONE_CAGE,            /* ribs close around the mage; one gap, and the floor is next */
    LORD_OPEN_GRAVES,          /* hands hold on to feet, then the dead climb out */
    LORD_MARROW_FEAST,         /* he drinks his own guards to heal: kill them first */

    KING_SWORDPLAY,            /* three measured cuts */
    KING_ORDER,                /* "Kneel": whoever moves when the bell tolls is struck */
    KING_CROWN_OF_BLADES,      /* swords hang above him and fly one by one */
    KING_HOLLOW_COURT,         /* his ghosts charge through the mage from several sides */
    KING_UNSEEN_STEP,          /* gone, and behind the mage */

    WYRM_JAWS,                 /* snaps shut in front of it, and again */
    WYRM_BLACK_TIDE,           /* a wave rolls out: jump it or be carried off */
    WYRM_WHIRLPOOL,            /* drags everyone to its middle, then bursts */
    WYRM_DROWNING_JET,         /* a jet of water sweeps across the arena */
    WYRM_COIL,                 /* a ring closes in: dash out before it shuts */

    MOTHER_RAKE,               /* claws that drip bile */
    MOTHER_BROOD_SACS,         /* sacs that hatch unless they are burst */
    MOTHER_SPORE_RAIN,         /* clouds of spores that drift after the mage */
    MOTHER_BILE_SPEW,          /* a cone of bile that stays on the ground */
    MOTHER_CORD,               /* a cord to the mage that feeds her until it tears */
    MOTHER_FLIES,              /* a swarm that hunts, and can be killed */

    CRONE_LASH,                /* a whip of lightning, straight and far */
    CRONE_STORM_MARK,          /* the storm follows the mage, then falls */
    CRONE_HEX_STONES,          /* three stones, a fence of lightning, and the sky in between */
    CRONE_WITCH_WINDS,         /* whirlwinds that wander and throw people up */
    CRONE_STORM_RIDE,          /* she rides a bolt away and leaves it behind */
    CRONE_GALE,                /* blows everyone off her hem */

    TROLL_CLUB,                /* one blow straight ahead that splits the ground */
    TROLL_EARTHBREAKER,        /* rings run through the earth: jump them */
    TROLL_BOULDER,             /* a rock that lands and keeps rolling */
    TROLL_ROOTGRASP,           /* roots break out in spokes and hold on */
    TROLL_RAMPAGE,             /* runs through mage and forest alike, and is dazed after */
    TROLL_BARKSKIN,            /* bark grows over him: break it, or it bursts */

    BOSS_MOVE_COUNT
} BossMove;

/* How the body moves while a move winds up (render/mob_render.c, snake_pose.c). */
typedef enum BossPose {
    BOSS_POSE_SWEEP = 0,       /* a wide cut from the side */
    BOSS_POSE_CHAIN,           /* the same, alternating sides */
    BOSS_POSE_THRUST,          /* crouches, then drives forward */
    BOSS_POSE_OVERHEAD,        /* lifts everything it has and lets it fall */
    BOSS_POSE_RAISE,           /* one arm calls something down or up */
    BOSS_POSE_SPREAD,          /* draws in, then flings the arms wide */
    BOSS_POSE_CHANT,           /* stands and calls */
    BOSS_POSE_ROAR,            /* kneels, then roars */
    BOSS_POSE_STOMP,           /* one leg up, and down */
    BOSS_POSE_HURL,            /* a two-handed throw over the head */
    BOSS_POSE_RETCH,           /* bends back, then empties itself forward */
    BOSS_POSE_COMMAND,         /* upright and still, one arm pointing */
    BOSS_POSE_BRACE,           /* arms crossed, head down */
} BossPose;

#define BOSS_PHASES 3

typedef struct BossMoveDef {
    const char *name;          /* shown under the boss's bar while it winds up */
    u8  boss;                  /* MobKind; MOB_NONE for the roar all of them share */
    u8  pose;                  /* BossPose */
    u8  min_phase;             /* first phase it is used in */
    u8  near_weight, far_weight;   /* chance against the boss's other moves, by distance */
    u8  windup[BOSS_PHASES];   /* ticks of warning */
    u8  recover[BOSS_PHASES];  /* ticks of standing open afterwards */
    u8  repeats[BOSS_PHASES];  /* times it follows itself up */
    u16 act;                   /* ticks it goes on for after the warning, 0 = lands at once */
    fx  reach;                 /* metres from the boss's middle the first blow covers */
} BossMoveDef;

/* What sets the bosses' temper apart, beside their moves. */
typedef struct BossTemper {
    u8  basic;                 /* BossMove between two special ones, up close */
    u8  aim_lock;              /* ticks before the blow when it stops turning after the mage */
    u8  third_phase;           /* 1: has a third phase */
    u8  phase_two, phase_three;    /* percent of health at which they begin */
    u8  rest_near[BOSS_PHASES], rest_far[BOSS_PHASES];   /* ticks between special moves */
    u16 speed_percent[BOSS_PHASES];
    fx  cast_range;            /* how far off it still starts a move, edge to edge */
} BossTemper;

const BossMoveDef *boss_move_def(BossMove move);      /* never NULL */
const BossTemper  *boss_temper(MobKind boss);         /* never NULL */

#endif
