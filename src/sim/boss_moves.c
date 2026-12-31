/* boss_moves.c - the tables of boss_moves.h. */
#include "boss_moves.h"

#define M(tenths) FX_RATIO(tenths, 10)   /* metres in tenths */

static const BossMoveDef MOVES[BOSS_MOVE_COUNT] = {
    /*                        name                 whose            pose                first near far   windup            recover          repeats    act  reach */
    [BOSS_MOVE_NONE]       = { "",                 MOB_NONE,        BOSS_POSE_SWEEP,    0,  0,  0, { 30, 30, 30 }, { 20, 20, 20 }, { 0, 0, 0 },   0, M(20)  },
    [BOSS_MOVE_PHASE]      = { "",                 MOB_NONE,        BOSS_POSE_ROAR,     0,  0,  0, { 42, 42, 42 }, { 18, 18, 18 }, { 0, 0, 0 },   0, M(65)  },

    [LORD_REAP]            = { "Grave Reap",       MOB_CRYPT_LORD,  BOSS_POSE_SWEEP,    0, 20,  0, { 32, 27, 27 }, { 26, 20, 20 }, { 0, 1, 1 },   0, M(50)  },
    [LORD_BONE_SPINE]      = { "Bone Spine",       MOB_CRYPT_LORD,  BOSS_POSE_OVERHEAD, 0, 25, 40, { 36, 30, 30 }, { 24, 20, 20 }, { 0, 0, 0 },   0, M(20)  },
    [LORD_BONE_CAGE]       = { "Cage of Ribs",     MOB_CRYPT_LORD,  BOSS_POSE_RAISE,    0, 25, 30, { 34, 28, 28 }, { 24, 18, 18 }, { 0, 0, 0 },   0, M(20)  },
    [LORD_OPEN_GRAVES]     = { "Open Graves",      MOB_CRYPT_LORD,  BOSS_POSE_CHANT,    0, 15, 20, { 38, 34, 34 }, { 20, 18, 18 }, { 0, 0, 0 },   0, M(20)  },
    [LORD_MARROW_FEAST]    = { "Marrow Feast",     MOB_CRYPT_LORD,  BOSS_POSE_SPREAD,   0, 45, 45, { 36, 32, 32 }, { 30, 26, 26 }, { 0, 0, 0 }, 120, M(20)  },

    [KING_SWORDPLAY]       = { "Royal Cut",        MOB_HOLLOW_KING, BOSS_POSE_CHAIN,    0, 20,  0, { 22, 19, 16 }, { 30, 24, 20 }, { 2, 2, 3 },   0, M(42)  },
    [KING_ORDER]           = { "Kneel. Do Not Move", MOB_HOLLOW_KING, BOSS_POSE_COMMAND, 0, 20, 20, { 30, 26, 24 }, { 70, 118, 166 }, { 0, 0, 0 }, 0, M(20) },
    [KING_CROWN_OF_BLADES] = { "Crown of Blades",  MOB_HOLLOW_KING, BOSS_POSE_RAISE,    0, 20, 30, { 30, 26, 22 }, { 24, 20, 16 }, { 0, 0, 0 },   0, M(20)  },
    [KING_HOLLOW_COURT]    = { "The Hollow Court", MOB_HOLLOW_KING, BOSS_POSE_SPREAD,   0, 25, 25, { 30, 26, 22 }, { 24, 20, 16 }, { 0, 0, 0 },   0, M(20)  },
    [KING_UNSEEN_STEP]     = { "Unseen Step",      MOB_HOLLOW_KING, BOSS_POSE_THRUST,   0, 15, 35, { 52, 48, 44 }, { 30, 24, 20 }, { 0, 0, 1 },   0, M(40)  },

    [WYRM_JAWS]            = { "Jaws",             MOB_WATER_SNAKE, BOSS_POSE_CHAIN,    0, 45, 10, { 20, 16, 13 }, { 18, 14, 11 }, { 0, 2, 3 },   0, M(64)  },
    [WYRM_BLACK_TIDE]      = { "Black Tide",       MOB_WATER_SNAKE, BOSS_POSE_OVERHEAD, 0, 20, 45, { 34, 28, 24 }, { 20, 16, 12 }, { 0, 0, 0 },   0, M(20)  },
    [WYRM_WHIRLPOOL]       = { "Whirlpool",        MOB_WATER_SNAKE, BOSS_POSE_RAISE,    1, 25, 30, { 30, 26, 22 }, { 16, 14, 12 }, { 0, 0, 0 },   0, M(20)  },
    [WYRM_DROWNING_JET]    = { "Drowning Jet",     MOB_WATER_SNAKE, BOSS_POSE_RETCH,    0, 20, 35, { 36, 30, 26 }, { 24, 20, 16 }, { 0, 0, 0 },  72, M(150) },
    [WYRM_COIL]            = { "Coil",             MOB_WATER_SNAKE, BOSS_POSE_SPREAD,   1, 30, 25, { 28, 24, 20 }, { 18, 14, 12 }, { 0, 0, 0 },   0, M(20)  },

    [MOTHER_RAKE]          = { "Rake",             MOB_ROT_MOTHER,  BOSS_POSE_CHAIN,    0, 15,  0, { 26, 22, 22 }, { 28, 22, 22 }, { 1, 2, 2 },   0, M(42)  },
    [MOTHER_BROOD_SACS]    = { "Brood Sacs",       MOB_ROT_MOTHER,  BOSS_POSE_BRACE,    0, 25, 20, { 40, 34, 34 }, { 26, 22, 22 }, { 0, 0, 0 },   0, M(30)  },
    [MOTHER_SPORE_RAIN]    = { "Spore Rain",       MOB_ROT_MOTHER,  BOSS_POSE_HURL,     0, 15, 30, { 32, 28, 28 }, { 22, 18, 18 }, { 0, 0, 0 },   0, M(20)  },
    [MOTHER_BILE_SPEW]     = { "Bile Spew",        MOB_ROT_MOTHER,  BOSS_POSE_RETCH,    0, 30, 15, { 38, 32, 32 }, { 30, 26, 26 }, { 0, 0, 0 },   0, M(85)  },
    [MOTHER_CORD]          = { "The Cord",         MOB_ROT_MOTHER,  BOSS_POSE_THRUST,   0, 20, 25, { 32, 28, 28 }, { 20, 16, 16 }, { 0, 0, 0 },   0, M(20)  },
    [MOTHER_FLIES]         = { "Carrion Flies",    MOB_ROT_MOTHER,  BOSS_POSE_SPREAD,   1, 20, 30, { 32, 28, 28 }, { 22, 18, 18 }, { 0, 0, 0 },   0, M(20)  },

    [CRONE_LASH]           = { "Storm Lash",       MOB_STORM_CRONE, BOSS_POSE_SWEEP,    0, 15, 15, { 34, 28, 28 }, { 26, 20, 20 }, { 0, 1, 1 },   0, M(160) },
    [CRONE_STORM_MARK]     = { "Storm Mark",       MOB_STORM_CRONE, BOSS_POSE_RAISE,    0, 25, 35, { 28, 24, 24 }, { 22, 18, 18 }, { 0, 0, 0 },   0, M(20)  },
    [CRONE_HEX_STONES]     = { "Hex Stones",       MOB_STORM_CRONE, BOSS_POSE_CHANT,    0, 20, 25, { 34, 30, 30 }, { 26, 22, 22 }, { 0, 0, 0 },   0, M(20)  },
    [CRONE_WITCH_WINDS]    = { "Witch Winds",      MOB_STORM_CRONE, BOSS_POSE_SPREAD,   0, 20, 25, { 32, 28, 28 }, { 24, 20, 20 }, { 0, 0, 0 },   0, M(20)  },
    [CRONE_STORM_RIDE]     = { "Storm Ride",       MOB_STORM_CRONE, BOSS_POSE_OVERHEAD, 0, 40,  0, { 22, 18, 18 }, { 26, 20, 20 }, { 0, 0, 0 },   0, M(32)  },
    [CRONE_GALE]           = { "Gale",             MOB_STORM_CRONE, BOSS_POSE_SPREAD,   0, 40,  0, { 24, 20, 20 }, { 22, 18, 18 }, { 0, 0, 0 },   0, M(80)  },

    [TROLL_CLUB]           = { "Splitting Blow",   MOB_ELDER_TROLL, BOSS_POSE_OVERHEAD, 0, 20,  0, { 44, 38, 32 }, { 36, 30, 24 }, { 0, 0, 1 },   0, M(75)  },
    [TROLL_EARTHBREAKER]   = { "Earthbreaker",     MOB_ELDER_TROLL, BOSS_POSE_STOMP,    0, 30, 20, { 40, 34, 30 }, { 40, 34, 30 }, { 0, 0, 0 },   0, M(30)  },
    [TROLL_BOULDER]        = { "Hurled Rock",      MOB_ELDER_TROLL, BOSS_POSE_HURL,     0, 10, 40, { 42, 36, 32 }, { 30, 24, 20 }, { 0, 0, 1 },   0, M(20)  },
    [TROLL_ROOTGRASP]      = { "Rootgrasp",        MOB_ELDER_TROLL, BOSS_POSE_BRACE,    1, 25, 25, { 34, 30, 26 }, { 30, 26, 22 }, { 0, 0, 0 },   0, M(20)  },
    [TROLL_RAMPAGE]        = { "Rampage",          MOB_ELDER_TROLL, BOSS_POSE_THRUST,   0, 15, 40, { 48, 42, 36 }, { 90, 80, 70 }, { 0, 0, 1 },  84, M(26)  },
    [TROLL_BARKSKIN]       = { "Barkskin",         MOB_ELDER_TROLL, BOSS_POSE_BRACE,    1, 20, 15, { 36, 34, 32 }, { 30, 30, 30 }, { 0, 0, 0 }, 420, M(90)  },
};

static const BossTemper TEMPERS[] = {
    /*  basic           lock third  at %      rest, near          rest, far          speed %            casts from */
    { LORD_REAP,        12u, 0u,  55u,  0u, { 100,  80,  80 }, { 120,  95,  95 }, { 100, 118, 118 }, FX_INT(18) },
    { KING_SWORDPLAY,   12u, 1u,  60u, 25u, {  95,  75,  60 }, { 120,  95,  75 }, { 100, 118, 132 }, FX_INT(20) },
    { WYRM_JAWS,         7u, 1u,  55u, 20u, { 110,  60,  40 }, { 120,  70,  45 }, { 108, 128, 142 }, FX_INT(30) },
    { MOTHER_RAKE,      12u, 0u,  55u,  0u, { 100,  80,  80 }, { 120,  90,  90 }, { 100, 118, 118 }, FX_INT(18) },
    { CRONE_LASH,       12u, 0u,  55u,  0u, {  90,  70,  70 }, { 100,  80,  80 }, { 100, 118, 118 }, FX_INT(20) },
    { TROLL_CLUB,       12u, 1u,  60u, 25u, { 110,  90,  75 }, { 130, 105,  85 }, { 100, 118, 132 }, FX_INT(22) },
};

const BossMoveDef *boss_move_def(BossMove move)
{
    if ((u32)move >= BOSS_MOVE_COUNT) move = BOSS_MOVE_NONE;
    return &MOVES[move];
}

const BossTemper *boss_temper(MobKind boss)
{
    switch (boss) {
    case MOB_HOLLOW_KING: return &TEMPERS[1];
    case MOB_WATER_SNAKE: return &TEMPERS[2];
    case MOB_ROT_MOTHER:  return &TEMPERS[3];
    case MOB_STORM_CRONE: return &TEMPERS[4];
    case MOB_ELDER_TROLL: return &TEMPERS[5];
    default:              return &TEMPERS[0];
    }
}
