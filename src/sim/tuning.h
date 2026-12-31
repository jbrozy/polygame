/* tuning.h - gameplay constants in one place.
 *
 * All values are fixed point and per tick (SIM_TICK_RATE ticks per second).
 * Changing any of them changes outcomes: bump SIM_VERSION in sim.h.
 * Spell numbers live in spells.c.
 */
#ifndef PG_TUNING_H
#define PG_TUNING_H

#include "../core/fixed.h"

#define TUNE_PLAYER_RADIUS        FX_RATIO(4, 10)
#define TUNE_PLAYER_HEIGHT        FX_RATIO(18, 10)
/* Slow deliberate walk by default; hold Shift to sprint, double-tap Shift to dash. */
#define TUNE_PLAYER_WALK_SPEED    FX_RATIO(30, 600)   /* 3.0 units per second; youth adds a tenth (age.c) */
#define TUNE_PLAYER_MAX_SPEED     FX_RATIO(58, 600)   /* 5.8 units per second: about as fast as a wolf */
#define TUNE_PLAYER_JUMP_SPEED    FX_RATIO(72, 600)   /* 7.2 m/s upward (~1.18 m peak) */
#define TUNE_PLAYER_GRAVITY       FX_RATIO(22, 3600)  /* 22 m/s^2 snappy hop gravity   */
#define TUNE_PLAYER_ACCEL         FX_RATIO(110, 3600) /* reaches max in ~3 ticks */
#define TUNE_PLAYER_FRICTION      FX_RATIO(70, 100)   /* velocity kept per tick with no input */
#define TUNE_PLAYER_STOP_SPEED    FX_RATIO(1, 600)
#define TUNE_PLAYER_CAST_HEIGHT   FX_RATIO(12, 10)    /* where projectiles leave the staff */

/* The ground is blocks (world_block_top). One block is a step, taken at full
 * speed. More is a wall: jumped (up to four blocks), or climbed by whoever
 * keeps pushing against it, so that there is no pit without a way out. */
#define TUNE_STEP_UP              WORLD_BLOCK
#define TUNE_STEP_DOWN            (2 * WORLD_BLOCK)   /* a deeper drop is a fall */
#define TUNE_FOOT_REACH           FX_RATIO(2, 10)     /* half the width of what stands on the blocks; less than one */
#define TUNE_BODY_SLIM            FX_RATIO(24, 100)   /* half the body when it squeezes: just through a gap of two blocks */
#define TUNE_SHOULDER_HEIGHT      (3 * WORLD_BLOCK)   /* above this a body keeps its full width off a wall */
#define TUNE_NECK_HEIGHT          (6 * WORLD_BLOCK)   /* the head above it is narrow: it slips past a beam */
#define TUNE_HEADROOM             (7 * WORLD_BLOCK)   /* what walks fits under a door this high */
#define TUNE_CLIMB_SPEED          FX_RATIO(25, 600)   /* 2.5 m/s up a wall */
#define TUNE_MOB_FALL_SPEED       FX_RATIO(15, 60)    /* 15 m/s: monsters keep no falling speed */
#define TUNE_VIEW_EASE            8                  /* the view makes up an eighth of its error a tick */
#define TUNE_VIEW_PACE            FX_RATIO(15, 100)   /* metres a tick: the most it rises or sinks with the land */
#define TUNE_VIEW_SNAP            FX_INT(2)           /* metres: more is a teleport */

#define TUNE_DASH_SPEED           FX_RATIO(24, 60)
#define TUNE_DASH_TICKS           8u
#define TUNE_DASH_COOLDOWN_TICKS  32u

/* Hex Slam chains and Bloodrush: short windows keep fights moving, while the
 * finisher and dash-slash give the player two different ways to commit. */
#define TUNE_COMBO_WINDOW_TICKS   50u
#define TUNE_WEAVE_LOCK_TICKS     4u
#define TUNE_WEAVE_WINDOW_TICKS   42u
#define TUNE_WEAVE_BUFFER_TICKS   22u
#define TUNE_WEAVE_COOLDOWN_PERCENT 80u
#define TUNE_FINISHER_STAGGER_TICKS 20u
#define TUNE_FINISHER_KNOCKBACK   FX_RATIO(18, 100)
#define TUNE_FINISHER_HEAL        8
#define TUNE_FURY_MAX_STACKS      5u
#define TUNE_FURY_WINDOW_TICKS    (60u * 5u)
#define TUNE_FURY_DAMAGE_PER_STACK 10
#define TUNE_FURY_SPEED_PER_STACK  4
#define TUNE_ENCOUNTER_WAKE_RADIUS FX_INT(6)
#define TUNE_SIGILS_REQUIRED      3u
#define TUNE_BOUNTY_DURATION_TICKS (60u * 210u)
#define TUNE_WORLD_EVENT_INTERVAL_TICKS (60u * 75u)
#define TUNE_CORRUPTION_SURGE_TICKS (60u * 30u)
#define TUNE_CAMP_RADIUS          FX_INT(8)
#define TUNE_FORGE_GOLD_BASE      90u
#define TUNE_FORGE_ESSENCE_COST   4u
#define TUNE_INFINITE_GOLD        0       /* 1: development mode, crafting and camp upgrades are free */

#define TUNE_DUMMY_HEALTH         120
#define TUNE_DUMMY_RESPAWN_TICKS  180u
#define TUNE_HIT_FLASH_TICKS      8u

#define TUNE_LOOT_DROP_PERCENT    70
#define TUNE_TRINKET_PERCENT      40u             /* of a monster's loot_percent: a staff, ring or amulet */
#define TUNE_LOOT_PICKUP_RADIUS   FX_RATIO(5, 10)
#define TUNE_LOOT_LIFETIME_TICKS  (60u * 90u)     /* 90 seconds on the ground */
#define TUNE_ITEM_LEVELS_PER_YEAR 2u

/* Bolts bounce off trees, rocks and hillsides. Each bounce keeps 70 % of the
 * speed and 80 % of the damage; a bounced bolt has lost its lift and falls.
 * It fizzles below the minimum speed or after the last bounce. */
#define TUNE_BOLT_RESTITUTION     FX_RATIO(70, 100)
#define TUNE_BOLT_BOUNCE_DAMAGE_PERCENT 80
#define TUNE_BOLT_MAX_BOUNCES     4u
#define TUNE_BOLT_MIN_SPEED       FX_RATIO(12, 100)   /* 7.2 m/s */
#define TUNE_BOLT_GRAVITY         FX_RATIO(98, 36000) /* 9.8 m/s^2 */

#define TUNE_DUMMY_COUNT          6
#define TUNE_DUMMY_RING_MIN       FX_INT(6)           /* dummies stand in the spawn clearing */
#define TUNE_DUMMY_RING_MAX       FX_INT(11)

#define TUNE_PLAYER_REGEN_TICKS   45u                 /* +1 health every 0.75 s */

/* Monsters come in packs from the dark around the player. The forest gets
 * busier and its creatures tougher as the mage grows older. Creature stats
 * are in mobs.c. */
/* The camera rig is part of the sim, because spells fly where the crosshair
 * in the middle of the screen points. The camera orbits a pivot beside the
 * mage's shoulder; the centre ray starts at that pivot and runs along the
 * view direction (yaw and pitch). The renderer places its camera on the
 * same ray, so what is under the crosshair is what gets hit. */
#define TUNE_CAMERA_DISTANCE     FX_RATIO(46, 10)   /* eye behind the pivot, along the ray */
#define TUNE_CAMERA_PIVOT_HEIGHT FX_RATIO(17, 10)   /* pivot above the mage's feet */
#define TUNE_CAMERA_SHOULDER     FX_RATIO(8, 10)    /* pivot beside the mage */
#define TUNE_CAMERA_PITCH_START  (-ANGLE_DEGREES(10))
#define TUNE_CAMERA_PITCH_MIN    (-ANGLE_DEGREES(55)) /* looking down */
#define TUNE_CAMERA_PITCH_MAX    ANGLE_DEGREES(35)
#define TUNE_AIM_RANGE           FX_INT(40)          /* the aim ray gives up this far out */
#define TUNE_AIM_STEP            FX_RATIO(4, 10)
#define TUNE_AIM_SNAP            FX_RATIO(25, 10)    /* lightning and corpses snap to a target this close to the aim point */

#define TUNE_SPAWN_FIRST_TICK     (60u * 6u)          /* six quiet seconds at the start */
#define TUNE_SPAWN_INTERVAL_TICKS (60u * 3u)
#define TUNE_SPAWN_DISTANCE_MIN   FX_INT(45)          /* packs live in a wide ring around the party ... */
#define TUNE_SPAWN_DISTANCE_MAX   FX_INT(120)         /* ... spread evenly over its area */
#define TUNE_SPAWN_HIDDEN_CONE    ANGLE_DEGREES(45)   /* never made in plain sight: not within this of the view ... */
#define TUNE_SPAWN_HIDDEN_REACH   FX_INT(75)          /* ... closer than this; further out the mist hides it */
#define TUNE_CORRUPT_PACK_STRENGTH FX_RATIO(35, 100) /* packs this deep in corrupted land are corrupted */
#define TUNE_SPAWN_CAP_BASE       14u                 /* monsters alive at once ... */
#define TUNE_SPAWN_CAP_PER_YEAR   3u                  /* ... plus this per year lived */
#define TUNE_SPAWN_CAP_MAX        40u
#define TUNE_DESPAWN_DISTANCE     FX_INT(160)         /* left behind: gone once the mist has hidden them */
/* Plain monsters barely grow with age; elites (elites.h) carry the difficulty. */
#define TUNE_MOB_HEALTH_PERCENT_PER_YEAR 5
#define TUNE_MOB_DAMAGE_PERCENT_PER_YEAR 5
#define TUNE_MOB_LEASH_FACTOR     2                   /* a chasing mob gives up at aggro range x this */
#define TUNE_MOB_HIT_LEEWAY       FX_RATIO(3, 10)     /* reach added when a windup ends */
#define TUNE_MOB_ORB_RADIUS       FX_RATIO(25, 100)
#define TUNE_MOB_ORB_LIFE_TICKS   120u
#define TUNE_MOB_WANDER_TICKS     90u                 /* idle mobs pick a new stroll this often */
#define TUNE_MOB_ROAM_RADIUS      FX_INT(10)          /* ... and keep within this of their den */
#define TUNE_CORPSE_LIFETIME_TICKS (60u * 12u)
#define TUNE_GOLD_PERCENT_PER_YEAR 15                 /* monsters carry more gold as the mage ages */

#define TUNE_TROLL_PAGE_PERCENT  20u   /* a troll carries a scrap of a spell page this often (spell_pages.h) */
#define TUNE_FIRST_LORD_HEALTH   65    /* percent: the Crypt Lord of world stage 0 is the one people learn on ... */
#define TUNE_FIRST_LORD_DAMAGE   75

/* Elites (elites.h). Threat = years lived + 3 x world stage. Percentages of a pack. */
#define TUNE_ELITE_CHAMPION_PERCENT     5u
#define TUNE_ELITE_CHAMPION_PER_THREAT  2u
#define TUNE_ELITE_CHAMPION_MAX         30u
#define TUNE_ELITE_RARE_PERCENT         3u
#define TUNE_ELITE_RARE_PER_THREAT      2u
#define TUNE_ELITE_RARE_MAX             25u
#define TUNE_ELITE_CHAMPION_THREAT_PER_AFFIX 6u   /* one modifier, a second from threat 6 */
#define TUNE_ELITE_RARE_THREAT_PER_AFFIX     4u   /* two modifiers, +1 every 4 threat */
#define TUNE_ELITE_CHAMPION_MAX_AFFIXES 2u
#define TUNE_ELITE_RARE_MAX_AFFIXES     4u
#define TUNE_ELITE_CHAMPION_HEALTH      170       /* percent of the plain monster */
#define TUNE_ELITE_RARE_HEALTH          260
#define TUNE_ELITE_HEALTH_PER_THREAT    10u       /* more percent per threat */
#define TUNE_ELITE_CHAMPION_DAMAGE      115
#define TUNE_ELITE_RARE_DAMAGE          130
#define TUNE_ELITE_DAMAGE_PER_THREAT    4u
#define TUNE_ELITE_POTENCY_PER_THREAT   8u        /* modifier strength, percent per threat */
#define TUNE_ELITE_POTENCY_MAX          300u
#define TUNE_ELITE_WARD_PERCENT         35        /* ward = this % of max health */
#define TUNE_ELITE_WARD_REGEN_DELAY     (60u * 4u)
#define TUNE_ELITE_WARD_REGEN_TICKS     60        /* empty to full once it starts */
#define TUNE_ELITE_BLINK_MIN_GAP        FX_INT(5)
#define TUNE_ELITE_BLINK_LAND           FX_RATIO(12, 10)
#define TUNE_ELITE_BLINK_PERIOD         (60u * 4u)
#define TUNE_ELITE_BLINK_DAZE           18u
#define TUNE_ELITE_VAMPIRIC_PERCENT     60        /* of each blow, healed */
#define TUNE_ELITE_VOLATILE_RADIUS      FX_RATIO(28, 10)
#define TUNE_ELITE_VOLATILE_DAMAGE      200       /* percent of its blow */
#define TUNE_ELITE_VOLATILE_DELAY       50u
#define TUNE_ELITE_HASTE_SPEED          35        /* percent faster */
#define TUNE_ELITE_HASTE_QUICKER        25u       /* percent shorter windup and recovery */
#define TUNE_ELITE_STALWART_CHILL       20
#define TUNE_ELITE_WARDED_RESIST        30        /* added to every resistance */
#define TUNE_ELITE_MEND_PERIOD          120u
#define TUNE_ELITE_MEND_PERCENT         5         /* of max health, every pulse */
#define TUNE_ELITE_MEND_RADIUS          FX_INT(7)
#define TUNE_ELITE_CHAMPION_ITEM_PERCENT 60u      /* a blue-or-better item */
#define TUNE_ELITE_RARE_VIOLET_PERCENT  25u
#define TUNE_ELITE_VIOLET_PER_AFFIX     10u

/* The forest's malice (dread.h). Dread runs from 0 to DREAD_FULL (1000). */
#define TUNE_DREAD_PERIOD               30u       /* ticks between two looks around */
#define TUNE_DREAD_GLOOM                FX_RATIO(25, 100)  /* woods lighter than this are friendly */
#define TUNE_DREAD_GROW                 4         /* a look, at the edge of the dark: full after two minutes ... */
#define TUNE_DREAD_GROW_BLACK           8         /* ... and this much more in the blackest woods: 42 seconds */
#define TUNE_DREAD_PER_STAGE            8         /* percent more per world stage */
#define TUNE_DREAD_EASE                 45        /* a look, on safe ground: gone after 11 s */
#define TUNE_DREAD_EASE_WOODS           4         /* a look, in friendly woods */
#define TUNE_DREAD_FIGHT                FX_INT(18)          /* a hunter this close: nothing is added */
#define TUNE_DREAD_KILL                 40u       /* every monster slain; elites three times that */
#define TUNE_DREAD_SLACK                120       /* so far below a threshold before it counts again */
#define TUNE_DREAD_AFTER_HUNT           100u
#define TUNE_DREAD_CAMP_RADIUS          FX_INT(25)
#define TUNE_DREAD_ROADSIDE             FX_RATIO(15, 10)
#define TUNE_HUNT_WARNING_TICKS         (60u * 8u)
#define TUNE_HUNT_DISTANCE              FX_INT(34)
#define TUNE_HUNT_TURN                  ANGLE_DEGREES(110)  /* either way from straight behind */
#define TUNE_HUNT_SPREAD                ANGLE_DEGREES(9)
#define TUNE_HUNT_PACK                  3u
#define TUNE_HUNT_YEARS_PER_WOLF        2u
#define TUNE_HUNT_PACK_MAX              6u
#define TUNE_SNARE_DAMAGE               7
#define TUNE_SNARE_DAMAGE_PER_YEAR      1
#define TUNE_SNARE_FIRST_TICKS          90u
#define TUNE_SNARE_GAP_TICKS            (60u * 6u)
#define TUNE_SNARE_GAP_SPREAD           (60 * 5)
#define TUNE_STILLWALKER_GLOOM          FX_RATIO(55, 100)   /* it lives in woods this dark */
#define TUNE_STILLWALKER_DISTANCE       FX_INT(26)
#define TUNE_STILLWALKER_SIGHT          FX_INT(45)          /* further off a gaze does not reach it */
#define TUNE_STILLWALKER_CONE           ANGLE_DEGREES(50)   /* half the picture's width */
#define TUNE_STILLWALKER_PATIENCE       300u      /* ticks a gaze holds it ... */
#define TUNE_STILLWALKER_RESTLESS       90u       /* ... before it walks this long, at half its speed */
#define TUNE_STILLWALKER_BARK           35        /* percent of a blow that gets through while it stands */

/* Boss scars (scars.h). Inside one everything counts as this many world
 * stages later: health, damage, elites, item level, rarity and gold. */
#define TUNE_SCAR_STAGES                2u
#define TUNE_SCAR_EDGE                  FX_RATIO(35, 100)  /* how wounded the land must be to count as inside */
#define TUNE_SCAR_PULSE_DAMAGE          12        /* percent of the mage's health, standing on a vein */
#define TUNE_SCAR_PULSE_HEIGHT          FX_RATIO(3, 10)    /* a jump clears it */
#define TUNE_SCAR_SURGE_TICKS           180u      /* a monster on a vein is faster this long */
#define TUNE_SCAR_SURGE_SPEED           30        /* percent */
#define TUNE_SCAR_SURGE_QUICKER         20u       /* percent shorter windup and recovery */

#endif
