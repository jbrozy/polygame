#include "audio.h"
#include "mage_voice.h"
#include "../sim/party.h"
#include "../sim/altar.h"
#include "../sim/character.h"
#include "../sim/spellcraft.h"
#include "../sim/accessories.h"
#include "../sim/mobs.h"
#include "../world/world.h"
#include "../world/highlands.h"
#include "../render/daylight.h"

#include <math.h>
#include <raylib.h>
#include <raymath.h>
#include <stdlib.h>

/* ------------------------------------------------------------- the table */

typedef enum SfxId {
    SFX_NONE,
    SFX_CAST_GRAVE_BOLT, SFX_CAST_HEX_SLAM, SFX_CAST_LIGHTNING, SFX_LIGHTNING_STRIKE,
    SFX_RAISE_SKELETON, SFX_CORPSE_EXPLOSION, SFX_BOLT_POP, SFX_ORB_POP, SFX_BOUNCE,
    SFX_HIT_0, SFX_HIT_1, SFX_HIT_2, SFX_HIT_CRIT, SFX_HIT_PLAYER, SFX_BODY_FALL,
    SFX_DASH,
    SFX_STEP_FOREST_0, SFX_STEP_FOREST_1, SFX_STEP_FOREST_2, SFX_STEP_FOREST_3,
    SFX_STEP_STONE_0, SFX_STEP_STONE_1, SFX_STEP_STONE_2, SFX_STEP_STONE_3,
    SFX_AGE_UP, SFX_PLAYER_DEATH,
    SFX_LOOT_GREEN, SFX_LOOT_BLUE, SFX_LOOT_VIOLET, SFX_LOOT_PICKUP,
    SFX_GHOUL_ATTACK, SFX_GHOUL_DEATH, SFX_WOLF_ATTACK, SFX_WOLF_DEATH,
    SFX_WISP_ATTACK, SFX_WISP_DEATH, SFX_BOAR_ATTACK, SFX_BOAR_DEATH,
    SFX_TROLL_ATTACK, SFX_TROLL_DEATH, SFX_SKELETON_ATTACK, SFX_SKELETON_DEATH,
    SFX_GUARD_ATTACK, SFX_GUARD_DEATH, SFX_WIGHT_ATTACK, SFX_WIGHT_DEATH,
    SFX_LORD_ATTACK, SFX_LORD_DEATH,
    SFX_SNAKE_HISS, SFX_SNAKE_GURGLE, SFX_SNAKE_SLITHER_0, SFX_SNAKE_SLITHER_1,
    SFX_SNAKE_WINDUP, SFX_SNAKE_STRIKE, SFX_SNAKE_HURT, SFX_SNAKE_EXHALE, SFX_SNAKE_SCREAM, SFX_SNAKE_CLICK, SFX_SNAKE_DEATH, SFX_TREE_FALL,
    SFX_GUARDS_RISE, SFX_DESCEND, SFX_ASCEND, SFX_PORTAL_OPEN,
    SFX_GOLD, SFX_RUNE_PICKUP, SFX_INSCRIBE, SFX_ARC, SFX_DETONATE, SFX_FREEZE,
    SFX_UI_MOVE, SFX_UI_CLICK, SFX_UI_BACK,
    /* magic: element layers, element hit tails, the altar and its circle, ambience */
    SFX_ELEM_PHYSICAL, SFX_ELEM_GRAVE, SFX_ELEM_STORM, SFX_ELEM_EMBER, SFX_ELEM_RIME,   /* DamageType order */
    SFX_HIT_GRAVE, SFX_HIT_STORM, SFX_HIT_EMBER, SFX_HIT_RIME,                          /* DamageType order, no physical */
    SFX_ALTAR_OPEN, SFX_ALTAR_CLOSE, SFX_RUNE_LIFT, SFX_RUNE_TURN, SFX_RUNE_RETURN,
    SFX_RUNE_SET_STORM, SFX_RUNE_SET_NECRO, SFX_RUNE_SET_EMBER, SFX_RUNE_SET_FROST,      /* SpellRuneGroup order */
    SFX_RUNE_SET_SHADOW, SFX_RUNE_SET_BRIDGE,
    SFX_RUNE_REMOVE, SFX_RUNE_REFUSE, SFX_RUNE_DISCARD, SFX_FIT_HINT, SFX_FIT_HINT_TURNED,
    SFX_SPELL_SELECT, SFX_RING_CLOSE_1, SFX_RING_CLOSE_2, SFX_RING_CLOSE_3,
    SFX_HEAL, SFX_FORGE, SFX_FURY,
    SFX_AMB_CHIME_0, SFX_AMB_CHIME_1, SFX_AMB_CHIME_2, SFX_AMB_WISP, SFX_AMB_WHISPER, SFX_AMB_RESONANCE,
    /* critters and wood, scattered round the player by critters() */
    SFX_AMB_CROW_0, SFX_AMB_CROW_1, SFX_AMB_OWL_0, SFX_AMB_OWL_1,
    SFX_AMB_BRANCH_0, SFX_AMB_BRANCH_1, SFX_AMB_BRANCH_2, SFX_AMB_CREAK_0, SFX_AMB_CREAK_1,
    SFX_AMB_RUSTLE_0, SFX_AMB_RUSTLE_1, SFX_AMB_WOLF_HOWL,
    /* game feel: layered under and over the hits that should land hard */
    SFX_IMPACT_SUB, SFX_CRIT_SHING, SFX_KILL_POP, SFX_FINISHER_BOOM,
    /* the six newer spells and spell pages */
    SFX_UMBRAL_RIFT, SFX_RIME_NOVA, SFX_MAW_OPEN, SFX_MAW_PULSE, SFX_MAW_COLLAPSE, SFX_SIPHON_PULSE,
    SFX_MANTLE_IGNITE, SFX_MANTLE_BURN, SFX_TOTEM_RAISE, SFX_TOTEM_ZAP, SFX_SPELL_LEARNED,
    /* puzzles */
    SFX_STONE_SING_0, SFX_STONE_SING_1, SFX_STONE_SING_2, SFX_STONE_SING_3,
    SFX_BOWL_LIGHT, SFX_BOWL_OUT, SFX_MIRROR_TURN, SFX_PUZZLE_WRONG, SFX_PUZZLE_SOLVED,
    /* the bosses' own moves (BOSS_SOUNDS, HAZARD_SOUNDS) */
    SFX_LORD_CHANT, SFX_LORD_SCYTHE, SFX_BONE_BURST, SFX_BONE_BREAK, SFX_MARROW_DRINK, SFX_KING_COMMAND,
    SFX_KING_TOLL, SFX_BLADE_HANG, SFX_BLADE_LOOSE, SFX_COURT_CHARGE, SFX_UNSEEN_STEP, SFX_WYRM_TIDE,
    SFX_WYRM_JET, SFX_WYRM_COIL, SFX_WYRM_MAELSTROM, SFX_WYRM_GEYSER, SFX_MOTHER_HEAVE, SFX_MOTHER_SPEW,
    SFX_MOTHER_SAC, SFX_MOTHER_HATCH, SFX_MOTHER_SPORES, SFX_MOTHER_FLIES, SFX_MOTHER_CORD, SFX_CORD_TEAR,
    SFX_CRONE_CACKLE, SFX_CRONE_CURSE, SFX_HEX_STONE, SFX_CRONE_GALE, SFX_CRONE_WHIRL, SFX_TROLL_HEAVE,
    SFX_TROLL_CHARGE, SFX_TROLL_QUAKE, SFX_ROCK_CRASH, SFX_ROOT_BURST, SFX_BARK_GROW, SFX_BARK_BREAK,
    /* the forest's malice (sim/dread.h) */
    SFX_DREAD_NOTICE, SFX_DREAD_HEART, SFX_DREAD_HOWL, SFX_STILL_STEP_0, SFX_STILL_STEP_1, SFX_STILL_WAKE, SFX_STILL_ATTACK, SFX_STILL_DEATH,
    SFX_COUNT
} SfxId;

/* File (assets/audio/sfx/<name>.wav), loudness, pitch wobble, and the least
 * time between two starts so a burst of hits does not become a wall. The
 * generator peaks every file at the same level; the mix lives here. */
static const struct { const char *name; float gain, wobble, gap; } SFX_DEFS[SFX_COUNT] = {
    [SFX_NONE]             = { NULL,               0.00f, 0.00f, 0.00f },
    [SFX_CAST_GRAVE_BOLT]  = { "cast_grave_bolt",  0.55f, 0.04f, 0.00f },
    [SFX_CAST_HEX_SLAM]    = { "cast_hex_slam",    0.75f, 0.04f, 0.00f },
    [SFX_CAST_LIGHTNING]   = { "cast_lightning",   0.45f, 0.03f, 0.00f },
    [SFX_LIGHTNING_STRIKE] = { "lightning_strike", 0.95f, 0.05f, 0.05f },
    [SFX_RAISE_SKELETON]   = { "raise_skeleton",   0.70f, 0.03f, 0.10f },
    [SFX_CORPSE_EXPLOSION] = { "corpse_explosion", 0.90f, 0.05f, 0.05f },
    [SFX_BOLT_POP]         = { "bolt_pop",         0.45f, 0.06f, 0.03f },
    [SFX_ORB_POP]          = { "orb_pop",          0.40f, 0.06f, 0.03f },
    [SFX_BOUNCE]           = { "bounce",           0.30f, 0.08f, 0.03f },
    [SFX_HIT_0]            = { "hit_0",            0.45f, 0.08f, 0.05f },
    [SFX_HIT_1]            = { "hit_1",            0.45f, 0.08f, 0.05f },
    [SFX_HIT_2]            = { "hit_2",            0.45f, 0.08f, 0.05f },
    [SFX_HIT_CRIT]         = { "hit_crit",         0.55f, 0.05f, 0.05f },
    [SFX_HIT_PLAYER]       = { "hit_player",       0.75f, 0.06f, 0.10f },
    [SFX_BODY_FALL]        = { "body_fall",        0.50f, 0.08f, 0.05f },
    [SFX_DASH]             = { "dash",             0.40f, 0.06f, 0.00f },
    [SFX_STEP_FOREST_0]    = { "step_forest_0",    0.16f, 0.10f, 0.00f },
    [SFX_STEP_FOREST_1]    = { "step_forest_1",    0.16f, 0.10f, 0.00f },
    [SFX_STEP_FOREST_2]    = { "step_forest_2",    0.16f, 0.10f, 0.00f },
    [SFX_STEP_FOREST_3]    = { "step_forest_3",    0.16f, 0.10f, 0.00f },
    [SFX_STEP_STONE_0]     = { "step_stone_0",     0.18f, 0.08f, 0.00f },
    [SFX_STEP_STONE_1]     = { "step_stone_1",     0.18f, 0.08f, 0.00f },
    [SFX_STEP_STONE_2]     = { "step_stone_2",     0.18f, 0.08f, 0.00f },
    [SFX_STEP_STONE_3]     = { "step_stone_3",     0.18f, 0.08f, 0.00f },
    [SFX_AGE_UP]           = { "age_up",           0.60f, 0.00f, 0.50f },
    [SFX_PLAYER_DEATH]     = { "player_death",     0.85f, 0.00f, 1.00f },
    [SFX_LOOT_GREEN]       = { "loot_green",       0.40f, 0.02f, 0.05f },
    [SFX_LOOT_BLUE]        = { "loot_blue",        0.50f, 0.02f, 0.05f },
    [SFX_LOOT_VIOLET]      = { "loot_violet",      0.65f, 0.00f, 0.05f },
    [SFX_LOOT_PICKUP]      = { "loot_pickup",      0.40f, 0.03f, 0.05f },
    [SFX_GHOUL_ATTACK]     = { "ghoul_attack",     0.55f, 0.08f, 0.08f },
    [SFX_GHOUL_DEATH]      = { "ghoul_death",      0.60f, 0.08f, 0.08f },
    [SFX_WOLF_ATTACK]      = { "wolf_attack",      0.50f, 0.08f, 0.08f },
    [SFX_WOLF_DEATH]       = { "wolf_death",       0.50f, 0.06f, 0.08f },
    [SFX_WISP_ATTACK]      = { "wisp_attack",      0.35f, 0.08f, 0.08f },
    [SFX_WISP_DEATH]       = { "wisp_death",       0.50f, 0.05f, 0.08f },
    [SFX_BOAR_ATTACK]      = { "boar_attack",      0.55f, 0.08f, 0.08f },
    [SFX_BOAR_DEATH]       = { "boar_death",       0.55f, 0.06f, 0.08f },
    [SFX_TROLL_ATTACK]     = { "troll_attack",     0.80f, 0.05f, 0.10f },
    [SFX_TROLL_DEATH]      = { "troll_death",      0.85f, 0.04f, 0.10f },
    [SFX_SKELETON_ATTACK]  = { "skeleton_attack",  0.30f, 0.08f, 0.08f },
    [SFX_SKELETON_DEATH]   = { "skeleton_death",   0.45f, 0.06f, 0.08f },
    [SFX_GUARD_ATTACK]     = { "guard_attack",     0.50f, 0.06f, 0.08f },
    [SFX_GUARD_DEATH]      = { "guard_death",      0.55f, 0.06f, 0.08f },
    [SFX_WIGHT_ATTACK]     = { "wight_attack",     0.65f, 0.05f, 0.10f },
    [SFX_WIGHT_DEATH]      = { "wight_death",      0.70f, 0.04f, 0.10f },
    [SFX_LORD_ATTACK]      = { "lord_attack",      0.90f, 0.03f, 0.20f },
    [SFX_LORD_DEATH]       = { "lord_death",       1.00f, 0.00f, 1.00f },
    [SFX_SNAKE_HISS]       = { "snake_hiss",       0.80f, 0.06f, 1.00f },
    [SFX_SNAKE_GURGLE]     = { "snake_gurgle",     0.85f, 0.06f, 1.00f },
    [SFX_SNAKE_SLITHER_0]  = { "snake_slither_0",  0.55f, 0.10f, 0.30f },
    [SFX_SNAKE_SLITHER_1]  = { "snake_slither_1",  0.55f, 0.10f, 0.30f },
    [SFX_SNAKE_WINDUP]     = { "snake_windup",     0.85f, 0.04f, 0.30f },
    [SFX_SNAKE_STRIKE]     = { "snake_strike",     1.00f, 0.04f, 0.25f },
    [SFX_SNAKE_HURT]       = { "snake_hurt",       0.75f, 0.06f, 4.00f },   /* it rarely bothers */
    [SFX_SNAKE_EXHALE]     = { "snake_exhale",     1.00f, 0.00f, 3.00f },
    [SFX_SNAKE_SCREAM]     = { "snake_scream",     1.00f, 0.00f, 3.00f },
    [SFX_SNAKE_CLICK]      = { "snake_click",      0.85f, 0.05f, 2.00f },
    [SFX_SNAKE_DEATH]      = { "snake_death",      1.00f, 0.00f, 2.00f },
    [SFX_TREE_FALL]        = { "tree_fall",        0.95f, 0.08f, 0.15f },
    [SFX_GUARDS_RISE]      = { "guards_rise",      0.80f, 0.00f, 0.50f },
    [SFX_DESCEND]          = { "descend",          0.75f, 0.00f, 0.50f },
    [SFX_ASCEND]           = { "ascend",           0.65f, 0.00f, 0.50f },
    [SFX_PORTAL_OPEN]      = { "portal_open",      0.75f, 0.00f, 0.50f },
    [SFX_GOLD]             = { "gold",             0.35f, 0.06f, 0.06f },
    [SFX_RUNE_PICKUP]      = { "rune_pickup",      0.50f, 0.02f, 0.05f },
    [SFX_INSCRIBE]         = { "inscribe",         0.65f, 0.00f, 0.30f },
    [SFX_ARC]              = { "arc",              0.35f, 0.10f, 0.04f },
    [SFX_DETONATE]         = { "detonate",         0.60f, 0.06f, 0.05f },
    [SFX_FREEZE]           = { "freeze",           0.45f, 0.06f, 0.06f },
    [SFX_UI_MOVE]          = { "ui_move",          0.25f, 0.03f, 0.03f },
    [SFX_UI_CLICK]         = { "ui_click",         0.45f, 0.03f, 0.03f },
    [SFX_UI_BACK]          = { "ui_back",          0.40f, 0.03f, 0.03f },
    [SFX_ELEM_PHYSICAL]    = { "elem_physical",    0.22f, 0.04f, 0.00f },
    [SFX_ELEM_GRAVE]       = { "elem_grave",       0.30f, 0.04f, 0.00f },
    [SFX_ELEM_STORM]       = { "elem_storm",       0.30f, 0.04f, 0.00f },
    [SFX_ELEM_EMBER]       = { "elem_ember",       0.32f, 0.04f, 0.00f },
    [SFX_ELEM_RIME]        = { "elem_rime",        0.30f, 0.04f, 0.00f },
    [SFX_HIT_GRAVE]        = { "hit_grave",        0.22f, 0.10f, 0.07f },
    [SFX_HIT_STORM]        = { "hit_storm",        0.22f, 0.10f, 0.07f },
    [SFX_HIT_EMBER]        = { "hit_ember",        0.24f, 0.10f, 0.07f },
    [SFX_HIT_RIME]         = { "hit_rime",         0.22f, 0.10f, 0.07f },
    [SFX_ALTAR_OPEN]       = { "altar_open",       0.55f, 0.00f, 0.30f },
    [SFX_ALTAR_CLOSE]      = { "altar_close",      0.40f, 0.00f, 0.30f },
    [SFX_RUNE_LIFT]        = { "rune_lift",        0.40f, 0.04f, 0.05f },
    [SFX_RUNE_TURN]        = { "rune_turn",        0.40f, 0.05f, 0.04f },
    [SFX_RUNE_RETURN]      = { "rune_return",      0.30f, 0.04f, 0.05f },
    [SFX_RUNE_SET_STORM]   = { "rune_set_storm",   0.55f, 0.01f, 0.05f },
    [SFX_RUNE_SET_NECRO]   = { "rune_set_necromancy", 0.55f, 0.01f, 0.05f },
    [SFX_RUNE_SET_EMBER]   = { "rune_set_ember",   0.55f, 0.01f, 0.05f },
    [SFX_RUNE_SET_FROST]   = { "rune_set_frost",   0.55f, 0.01f, 0.05f },
    [SFX_RUNE_SET_SHADOW]  = { "rune_set_shadow",  0.55f, 0.01f, 0.05f },
    [SFX_RUNE_SET_BRIDGE]  = { "rune_set_bridge",  0.50f, 0.01f, 0.05f },
    [SFX_RUNE_REMOVE]      = { "rune_remove",      0.45f, 0.03f, 0.05f },
    [SFX_RUNE_REFUSE]      = { "rune_refuse",      0.45f, 0.03f, 0.10f },
    [SFX_RUNE_DISCARD]     = { "rune_discard",     0.45f, 0.03f, 0.10f },
    [SFX_FIT_HINT]         = { "fit_hint",         0.16f, 0.01f, 0.06f },
    [SFX_FIT_HINT_TURNED]  = { "fit_hint_turned",  0.14f, 0.01f, 0.06f },
    [SFX_SPELL_SELECT]     = { "spell_select",     0.35f, 0.02f, 0.05f },
    [SFX_RING_CLOSE_1]     = { "ring_close_1",     0.65f, 0.00f, 0.30f },
    [SFX_RING_CLOSE_2]     = { "ring_close_2",     0.70f, 0.00f, 0.30f },
    [SFX_RING_CLOSE_3]     = { "ring_close_3",     0.80f, 0.00f, 0.30f },
    [SFX_HEAL]             = { "heal",             0.40f, 0.03f, 0.25f },
    [SFX_FORGE]            = { "forge",            0.75f, 0.00f, 0.50f },
    [SFX_FURY]             = { "fury",             0.40f, 0.05f, 0.10f },
    [SFX_AMB_CHIME_0]      = { "amb_chime_0",      0.20f, 0.03f, 4.00f },
    [SFX_AMB_CHIME_1]      = { "amb_chime_1",      0.20f, 0.03f, 4.00f },
    [SFX_AMB_CHIME_2]      = { "amb_chime_2",      0.18f, 0.03f, 4.00f },
    [SFX_AMB_WISP]         = { "amb_wisp",         0.20f, 0.05f, 4.00f },
    [SFX_AMB_WHISPER]      = { "amb_whisper",      0.24f, 0.05f, 4.00f },
    [SFX_AMB_RESONANCE]    = { "amb_resonance",    0.26f, 0.02f, 6.00f },
    [SFX_AMB_CROW_0]       = { "amb_crow_0",       0.30f, 0.06f, 6.00f },
    [SFX_AMB_CROW_1]       = { "amb_crow_1",       0.30f, 0.06f, 6.00f },
    [SFX_AMB_OWL_0]        = { "amb_owl_0",        0.28f, 0.04f, 8.00f },
    [SFX_AMB_OWL_1]        = { "amb_owl_1",        0.28f, 0.04f, 8.00f },
    [SFX_AMB_BRANCH_0]     = { "amb_branch_0",     0.32f, 0.10f, 2.00f },
    [SFX_AMB_BRANCH_1]     = { "amb_branch_1",     0.32f, 0.10f, 2.00f },
    [SFX_AMB_BRANCH_2]     = { "amb_branch_2",     0.32f, 0.10f, 2.00f },
    [SFX_AMB_CREAK_0]      = { "amb_creak_0",      0.26f, 0.08f, 3.00f },
    [SFX_AMB_CREAK_1]      = { "amb_creak_1",      0.26f, 0.08f, 3.00f },
    [SFX_AMB_RUSTLE_0]     = { "amb_rustle_0",     0.22f, 0.10f, 2.00f },
    [SFX_AMB_RUSTLE_1]     = { "amb_rustle_1",     0.22f, 0.10f, 2.00f },
    [SFX_AMB_WOLF_HOWL]    = { "amb_wolf_howl",    0.30f, 0.05f, 30.0f },
    [SFX_IMPACT_SUB]       = { "impact_sub",       0.70f, 0.06f, 0.06f },
    [SFX_CRIT_SHING]       = { "crit_shing",       0.42f, 0.05f, 0.05f },
    [SFX_UMBRAL_RIFT]      = { "umbral_rift",      0.80f, 0.04f, 0.20f },
    [SFX_RIME_NOVA]        = { "rime_nova",        0.80f, 0.03f, 0.20f },
    [SFX_MAW_OPEN]         = { "maw_open",         0.75f, 0.03f, 0.20f },
    [SFX_MAW_PULSE]        = { "maw_pulse",        0.45f, 0.06f, 0.15f },
    [SFX_MAW_COLLAPSE]     = { "maw_collapse",     0.85f, 0.03f, 0.20f },
    [SFX_SIPHON_PULSE]     = { "siphon_pulse",     0.22f, 0.05f, 0.11f },
    [SFX_MANTLE_IGNITE]    = { "mantle_ignite",    0.80f, 0.02f, 0.30f },
    [SFX_MANTLE_BURN]      = { "mantle_burn",      0.30f, 0.08f, 0.20f },
    [SFX_TOTEM_RAISE]      = { "totem_raise",      0.75f, 0.03f, 0.20f },
    [SFX_TOTEM_ZAP]        = { "totem_zap",        0.45f, 0.08f, 0.06f },
    [SFX_SPELL_LEARNED]    = { "spell_learned",    0.85f, 0.00f, 1.00f },
    [SFX_KILL_POP]         = { "kill_pop",         0.60f, 0.08f, 0.05f },
    [SFX_FINISHER_BOOM]    = { "finisher_boom",    0.80f, 0.03f, 0.20f },
    [SFX_STONE_SING_0]     = { "stone_sing_0",     0.80f, 0.00f, 0.05f },   /* never wobbles: it is the puzzle */
    [SFX_STONE_SING_1]     = { "stone_sing_1",     0.80f, 0.00f, 0.05f },
    [SFX_STONE_SING_2]     = { "stone_sing_2",     0.80f, 0.00f, 0.05f },
    [SFX_STONE_SING_3]     = { "stone_sing_3",     0.80f, 0.00f, 0.05f },
    [SFX_BOWL_LIGHT]       = { "bowl_light",       0.55f, 0.05f, 0.05f },
    [SFX_BOWL_OUT]         = { "bowl_out",         0.45f, 0.05f, 0.05f },
    [SFX_MIRROR_TURN]      = { "mirror_turn",      0.60f, 0.04f, 0.05f },
    [SFX_PUZZLE_WRONG]     = { "puzzle_wrong",     0.80f, 0.00f, 0.50f },
    [SFX_PUZZLE_SOLVED]    = { "puzzle_solved",    0.90f, 0.00f, 0.50f },
    [SFX_LORD_CHANT]         = { "lord_chant",      0.70f, 0.05f, 0.20f },
    [SFX_LORD_SCYTHE]        = { "lord_scythe",     0.75f, 0.05f, 0.20f },
    [SFX_BONE_BURST]         = { "bone_burst",      0.60f, 0.05f, 0.05f },
    [SFX_BONE_BREAK]         = { "bone_break",      0.60f, 0.05f, 0.05f },
    [SFX_MARROW_DRINK]       = { "marrow_drink",    0.70f, 0.05f, 0.20f },
    [SFX_KING_COMMAND]       = { "king_command",    0.95f, 0.05f, 0.20f },
    [SFX_KING_TOLL]          = { "king_toll",       1.00f, 0.05f, 0.30f },
    [SFX_BLADE_HANG]         = { "blade_hang",      0.60f, 0.05f, 0.20f },
    [SFX_BLADE_LOOSE]        = { "blade_loose",     0.60f, 0.05f, 0.05f },
    [SFX_COURT_CHARGE]       = { "court_charge",    0.60f, 0.05f, 0.08f },
    [SFX_UNSEEN_STEP]        = { "unseen_step",     0.85f, 0.05f, 0.20f },
    [SFX_WYRM_TIDE]          = { "wyrm_tide",       0.90f, 0.05f, 0.20f },
    [SFX_WYRM_JET]           = { "wyrm_jet",        0.95f, 0.05f, 0.20f },
    [SFX_WYRM_COIL]          = { "wyrm_coil",       0.85f, 0.05f, 0.20f },
    [SFX_WYRM_MAELSTROM]     = { "wyrm_maelstrom",  0.80f, 0.05f, 0.20f },
    [SFX_WYRM_GEYSER]        = { "wyrm_geyser",     0.95f, 0.05f, 0.20f },
    [SFX_MOTHER_HEAVE]       = { "mother_heave",    0.75f, 0.05f, 0.20f },
    [SFX_MOTHER_SPEW]        = { "mother_spew",     0.90f, 0.05f, 0.20f },
    [SFX_MOTHER_SAC]         = { "mother_sac",      0.55f, 0.05f, 0.12f },
    [SFX_MOTHER_HATCH]       = { "mother_hatch",    0.65f, 0.05f, 0.20f },
    [SFX_MOTHER_SPORES]      = { "mother_spores",   0.50f, 0.05f, 0.20f },
    [SFX_MOTHER_FLIES]       = { "mother_flies",    0.60f, 0.05f, 0.20f },
    [SFX_MOTHER_CORD]        = { "mother_cord",     0.75f, 0.05f, 0.20f },
    [SFX_CORD_TEAR]          = { "cord_tear",       0.70f, 0.05f, 0.20f },
    [SFX_CRONE_CACKLE]       = { "crone_cackle",    0.70f, 0.05f, 0.20f },
    [SFX_CRONE_CURSE]        = { "crone_curse",     0.70f, 0.05f, 0.20f },
    [SFX_HEX_STONE]          = { "hex_stone",       0.55f, 0.05f, 0.15f },
    [SFX_CRONE_GALE]         = { "crone_gale",      0.85f, 0.05f, 0.20f },
    [SFX_CRONE_WHIRL]        = { "crone_whirl",     0.60f, 0.05f, 0.20f },
    [SFX_TROLL_HEAVE]        = { "troll_heave",     0.75f, 0.05f, 0.20f },
    [SFX_TROLL_CHARGE]       = { "troll_charge",    0.95f, 0.05f, 0.20f },
    [SFX_TROLL_QUAKE]        = { "troll_quake",     1.00f, 0.05f, 0.20f },
    [SFX_ROCK_CRASH]         = { "rock_crash",      0.95f, 0.05f, 0.20f },
    [SFX_ROOT_BURST]         = { "root_burst",      0.70f, 0.05f, 0.20f },
    [SFX_BARK_GROW]          = { "bark_grow",       0.85f, 0.05f, 0.20f },
    [SFX_BARK_BREAK]         = { "bark_break",      0.95f, 0.05f, 0.20f },
    [SFX_DREAD_NOTICE]      = { "dread_notice",     0.62f, 0.02f, 4.00f },
    [SFX_DREAD_HEART]       = { "dread_heart",      0.40f, 0.02f, 0.30f },
    [SFX_DREAD_HOWL]        = { "dread_howl",       0.85f, 0.03f, 2.00f },
    [SFX_STILL_STEP_0]      = { "still_step_0",     0.75f, 0.07f, 0.12f },
    [SFX_STILL_STEP_1]      = { "still_step_1",     0.75f, 0.07f, 0.12f },
    [SFX_STILL_WAKE]        = { "still_wake",       0.75f, 0.04f, 1.00f },
    [SFX_STILL_ATTACK]      = { "still_attack",     0.80f, 0.05f, 0.20f },
    [SFX_STILL_DEATH]       = { "still_death",      0.85f, 0.04f, 0.20f },
};

/* What a boss is heard doing: as it winds a move up, and as the move lands. */
static const struct { SfxId windup, land; } BOSS_SOUNDS[BOSS_MOVE_COUNT] = {
    [LORD_REAP]            = { SFX_NONE,         SFX_LORD_SCYTHE },
    [LORD_BONE_SPINE]      = { SFX_LORD_CHANT,   SFX_LORD_ATTACK },
    [LORD_BONE_CAGE]       = { SFX_LORD_CHANT,   SFX_BONE_BREAK },
    [LORD_OPEN_GRAVES]     = { SFX_LORD_CHANT,   SFX_GUARDS_RISE },
    [LORD_MARROW_FEAST]    = { SFX_LORD_CHANT,   SFX_NONE },
    [KING_SWORDPLAY]       = { SFX_NONE,         SFX_WIGHT_ATTACK },
    [KING_ORDER]           = { SFX_KING_COMMAND, SFX_NONE },
    [KING_CROWN_OF_BLADES] = { SFX_NONE,         SFX_BLADE_HANG },
    [KING_HOLLOW_COURT]    = { SFX_NONE,         SFX_AMB_WHISPER },
    [KING_UNSEEN_STEP]     = { SFX_NONE,         SFX_WIGHT_ATTACK },
    [WYRM_JAWS]            = { SFX_SNAKE_WINDUP, SFX_SNAKE_STRIKE },
    [WYRM_BLACK_TIDE]      = { SFX_SNAKE_WINDUP, SFX_NONE },
    [WYRM_WHIRLPOOL]       = { SFX_SNAKE_GURGLE, SFX_NONE },
    [WYRM_DROWNING_JET]    = { SFX_SNAKE_GURGLE, SFX_WYRM_JET },
    [WYRM_COIL]            = { SFX_SNAKE_HISS,   SFX_NONE },
    [MOTHER_RAKE]          = { SFX_NONE,         SFX_GHOUL_ATTACK },
    [MOTHER_BROOD_SACS]    = { SFX_MOTHER_HEAVE, SFX_MOTHER_SAC },
    [MOTHER_SPORE_RAIN]    = { SFX_MOTHER_HEAVE, SFX_NONE },
    [MOTHER_BILE_SPEW]     = { SFX_MOTHER_HEAVE, SFX_MOTHER_SPEW },
    [MOTHER_CORD]          = { SFX_NONE,         SFX_MOTHER_SAC },
    [MOTHER_FLIES]         = { SFX_MOTHER_HEAVE, SFX_NONE },
    [CRONE_LASH]           = { SFX_CRONE_CURSE,  SFX_TOTEM_ZAP },
    [CRONE_STORM_MARK]     = { SFX_CRONE_CACKLE, SFX_NONE },
    [CRONE_HEX_STONES]     = { SFX_CRONE_CURSE,  SFX_NONE },
    [CRONE_WITCH_WINDS]    = { SFX_CRONE_CURSE,  SFX_NONE },
    [CRONE_STORM_RIDE]     = { SFX_CRONE_CACKLE, SFX_NONE },
    [CRONE_GALE]           = { SFX_NONE,         SFX_NONE },
    [TROLL_CLUB]           = { SFX_TROLL_HEAVE,  SFX_TROLL_ATTACK },
    [TROLL_EARTHBREAKER]   = { SFX_TROLL_HEAVE,  SFX_TROLL_QUAKE },
    [TROLL_BOULDER]        = { SFX_TROLL_HEAVE,  SFX_NONE },
    [TROLL_ROOTGRASP]      = { SFX_BARK_GROW,    SFX_NONE },
    [TROLL_RAMPAGE]        = { SFX_TROLL_CHARGE, SFX_NONE },
    [TROLL_BARKSKIN]       = { SFX_BARK_GROW,    SFX_NONE },
};

/* What it leaves behind, by HazardEvent: struck, pulse, ended, broken. */
static const SfxId HAZARD_SOUNDS[HAZARD_KIND_COUNT][4] = {
    [HAZARD_BONE_SPIKE]  = { SFX_BONE_BURST,       SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_BONE_RIB]    = { SFX_BONE_BURST,       SFX_NONE,        SFX_NONE,         SFX_BONE_BREAK },
    [HAZARD_GRAVE]       = { SFX_RAISE_SKELETON,   SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_ORDER]       = { SFX_NONE,             SFX_KING_TOLL,   SFX_NONE,         SFX_NONE },
    [HAZARD_SPECTRE]     = { SFX_COURT_CHARGE,     SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_BLADE]       = { SFX_BLADE_LOOSE,      SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_CINDER]      = { SFX_MANTLE_IGNITE,    SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_WHIRLPOOL]   = { SFX_WYRM_MAELSTROM,   SFX_NONE,        SFX_WYRM_GEYSER,  SFX_NONE },
    [HAZARD_TIDE]        = { SFX_WYRM_TIDE,        SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_COIL]        = { SFX_WYRM_COIL,        SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_EGG]         = { SFX_NONE,             SFX_NONE,        SFX_MOTHER_HATCH, SFX_MOTHER_SAC },
    [HAZARD_SPORES]      = { SFX_MOTHER_SPORES,    SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_BILE]        = { SFX_NONE,             SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_CORD]        = { SFX_MOTHER_CORD,      SFX_NONE,        SFX_CORD_TEAR,    SFX_NONE },
    [HAZARD_FLIES]       = { SFX_MOTHER_FLIES,     SFX_NONE,        SFX_NONE,         SFX_MOTHER_SAC },
    [HAZARD_STORM_MARK]  = { SFX_LIGHTNING_STRIKE, SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_HEX_STONE]   = { SFX_HEX_STONE,        SFX_NONE,        SFX_NONE,         SFX_ROCK_CRASH },
    [HAZARD_HEX_SEAL]    = { SFX_LIGHTNING_STRIKE, SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_WHIRLWIND]   = { SFX_CRONE_WHIRL,      SFX_CRONE_GALE,  SFX_NONE,         SFX_NONE },
    [HAZARD_GUST]        = { SFX_CRONE_GALE,       SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_QUAKE]       = { SFX_TROLL_QUAKE,      SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_BOULDER]     = { SFX_ROCK_CRASH,       SFX_NONE,        SFX_ROCK_CRASH,   SFX_NONE },
    [HAZARD_ROOTS]       = { SFX_ROOT_BURST,       SFX_NONE,        SFX_NONE,         SFX_NONE },
    [HAZARD_SNARE]       = { SFX_ROOT_BURST,       SFX_NONE,        SFX_NONE,         SFX_NONE },
};

/* MobKind -> its voice. A kind left out stays silent. */
static const struct { SfxId attack, death; } MOB_SOUNDS[MOB_KIND_COUNT] = {
    [MOB_GHOUL]        = { SFX_GHOUL_ATTACK, SFX_GHOUL_DEATH },
    [MOB_WOLF]         = { SFX_WOLF_ATTACK, SFX_WOLF_DEATH },
    [MOB_WISP]         = { SFX_WISP_ATTACK, SFX_WISP_DEATH },
    [MOB_BOAR]         = { SFX_BOAR_ATTACK, SFX_BOAR_DEATH },
    [MOB_TROLL]        = { SFX_TROLL_ATTACK, SFX_TROLL_DEATH },
    [MOB_SKELETON]     = { SFX_SKELETON_ATTACK, SFX_SKELETON_DEATH },
    [MOB_GRAVE_GUARD]  = { SFX_GUARD_ATTACK, SFX_GUARD_DEATH },
    [MOB_BARROW_WIGHT] = { SFX_WIGHT_ATTACK, SFX_WIGHT_DEATH },
    [MOB_CRYPT_LORD]   = { SFX_LORD_ATTACK, SFX_LORD_DEATH },
    [MOB_HOLLOW_KING]  = { SFX_LORD_ATTACK, SFX_LORD_DEATH },
    [MOB_WATER_SNAKE]  = { SFX_SNAKE_STRIKE, SFX_SNAKE_DEATH },
    [MOB_GRAVE_HOUND]  = { SFX_WOLF_ATTACK, SFX_WOLF_DEATH },
    [MOB_STORM_WISP]   = { SFX_WISP_ATTACK, SFX_WISP_DEATH },
    [MOB_BARROW_TROLL] = { SFX_TROLL_ATTACK, SFX_TROLL_DEATH },
    [MOB_ROT_MOTHER]   = { SFX_LORD_ATTACK, SFX_LORD_DEATH },
    [MOB_STORM_CRONE]  = { SFX_WISP_ATTACK, SFX_LORD_DEATH },
    [MOB_ELDER_TROLL]  = { SFX_TROLL_ATTACK, SFX_TROLL_DEATH },
    [MOB_STILLWALKER]  = { SFX_STILL_ATTACK, SFX_STILL_DEATH },
};

/* Ambience beds: long loops of a place, blended by where the mage stands.
 * They ride the effects slider, not the music one. */
typedef enum BedId { BED_FOREST_NIGHT, BED_FOREST_DEEP, BED_MOUNTAIN, BED_CAVE, BED_CORRUPTED, BED_COUNT } BedId;
static const char *const BED_NAMES[BED_COUNT] = { "forest_night", "forest_deep", "mountain", "cave", "corrupted" };

typedef enum TrackId { TRACK_MENU, TRACK_FOREST, TRACK_CRYPT, TRACK_COMBAT, TRACK_COUNT } TrackId;
static const char *const TRACK_NAMES[TRACK_COUNT] = { "menu", "forest", "crypt", "combat" };

/* ------------------------------------------------------------- tuning */

#define VOICES            4      /* copies of each sound that can overlap */
#define HEAR_FULL_M       3.0f   /* full volume this close */
#define HEAR_HALF_M       9.0f   /* half volume this much further */
#define HEAR_MAX_M       48.0f   /* silent beyond */
#define STRIDE_M          2.1f   /* distance between footsteps */
#define COMBAT_RANGE_M   28.0f   /* monsters this close and awake raise the drums */
#define COMBAT_FULL       3.0f   /* threat that brings them in fully */
#define FADE_SCENE_S      2.5f   /* forest <-> crypt <-> menu crossfade */
#define FADE_COMBAT_IN_S  1.2f
#define FADE_COMBAT_OUT_S 6.0f   /* the fight lingers a little after it ends */
#define SNAKE_HEAR_M     40.0f   /* the Drowned Wyrm is heard this far off */
#define SNAKE_SLITHER_M   3.4f
#define SNAKE_SCREAM_AT  0.8f    /* how far through its PHASE windup the head snaps (snake_pose.h) */   /* its body drags this far between sounds */
#define AMBIENT_GAP_S     9.0f   /* least time between two far chimes or whispers */
#define AMBIENT_SPREAD_S 12.0f   /* plus up to this much */
#define ALTAR_HUM_M      18.0f   /* an altar's hum is heard this far off */
#define ALTAR_HUM_FULL_M  2.5f
#define BED_GAIN          0.55f  /* the beds under everything else */
#define BED_FADE_S        3.0f   /* walking from one place into another */
#define BED_SAMPLE_S      0.25f  /* how often the land under the mage is looked up */
#define BED_COMBAT_DUCK   0.45f  /* a fight pushes the woods back this far */
#define MOUNTAIN_FROM_M  25.0f   /* high ground where the wind starts to take over */
#define MOUNTAIN_FULL_M  65.0f
#define CRITTER_GAP_S     3.5f   /* least time between two creaks, crows or owls */
#define CRITTER_SPREAD_S  7.0f
#define CRITTER_NEAR_M   10.0f   /* they sound from this far ... */
#define CRITTER_FAR_M    38.0f   /* ... to this far away */
#define HUSH_BEDS         0.85f  /* a forest that hunts goes quiet: this much of the beds ... */
#define HUSH_MUSIC        0.60f  /* ... and of the music is gone at full dread */
#define HEART_SLOW_S      1.45f  /* the mage's heart, when the roots stir ... */
#define HEART_FAST_S      0.72f  /* ... and when something has their scent */
#define STILL_STRIDE_M    1.9f   /* a Stillwalker's step: what tells you it is coming */
#define STILL_HEAR_M     30.0f
#define PAUSED_LEVEL      0.45f
#define DEAD_LEVEL        0.35f

struct Audio {
    bool  ready;
    Sound sfx[SFX_COUNT][VOICES];   /* [0] owns the samples, the rest are aliases */
    u8    next_voice[SFX_COUNT];
    double last_start[SFX_COUNT];
    u32   slam_tick;                 /* the latest Hex Slam: its hits get the heavy layer */
    u32   siphon_tick;               /* the latest Soul Siphon pulse: its hits stay quiet */

    Music track[TRACK_COUNT];
    bool  track_loaded[TRACK_COUNT];
    bool  track_playing[TRACK_COUNT];
    float level[TRACK_COUNT];       /* current fade, 0..1 */
    float combat;                   /* smoothed threat, 0..1 */

    float master, music, effects, voice;   /* 0..1 */
    MageVoice *mage;                /* what the mage says; may be NULL */

    /* where the ears are: the player, facing the camera's way */
    Vector3 ear, right;
    bool  elsewhere;                 /* the event being heard is a companion's own ... */
    Vec3fx elsewhere_at;             /* ... so what would sound in our ears sounds over there */

    /* event reading, as in vfx.c */
    u64 run_seed;
    u32 last_tick, last_event_count;
    bool seen_run;

    /* footsteps */
    float stride_left;
    u32   prev_dash_ticks;
    int   last_step;

    /* the Drowned Wyrm's own noises, which no sim event carries */
    struct {
        u32   id;            /* the snake being listened to, 0 = none */
        u16   hit_flash;
        Vector3 at;
        float slither_left;  /* metres until the next drag of its body */
        float idle_left;     /* seconds until it hisses or gurgles again */
        float hurt_left;     /* > 0: seconds until it grumbles at a hit, late */
        float scream_left;   /* > 0: the world has gone quiet, the scream is coming */
        float hush;          /* 0..1: how far music and new sounds are pulled down */
        u8    screamed;      /* the boss phase it last screamed for */
    } snake;

    float hush;                      /* 0..1: how quiet the forest has gone (sim/dread.h) */
    float heart_left;                /* seconds until the next heartbeat */
    float still_left;                /* metres until the nearest Stillwalker's next step */

    float night;                     /* 0 day .. 1 (daylight.h) */
    float ambient_left;              /* seconds until the next far chime or whisper */

    /* beds and critters: the place itself */
    Music bed[BED_COUNT];
    bool  bed_loaded[BED_COUNT], bed_playing[BED_COUNT];
    float bed_level[BED_COUNT], bed_target[BED_COUNT];
    float bed_sample_left;           /* seconds until the land is looked up again */
    float critter_left;              /* seconds until the next crow, owl or creak */
    float gloom;                     /* of the last sample, 0..1: picks the critters */
    double altar_ui_at;              /* when the altar panel last made a sound */

    /* the hum of the nearest altar, a loop faded by distance */
    Music hum;
    bool  hum_loaded, hum_playing;
    float hum_level, hum_pan;

    u32 rng;
};

/* ------------------------------------------------------------- helpers */

static float frand(Audio *a)   /* 0..1, xorshift: local and throwaway */
{
    a->rng ^= a->rng << 13;
    a->rng ^= a->rng >> 17;
    a->rng ^= a->rng << 5;
    return (float)(a->rng >> 8) / 16777216.0f;
}

static float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

static Vector3 to_vec(Vec3fx p) { return (Vector3){ fx_to_float(p.x), fx_to_float(p.y), fx_to_float(p.z) }; }

/* Starts a sound. gain 0..1 on top of the table's, pan -1 left .. 1 right. */
static void start_sound(Audio *a, SfxId id, float gain, float pan)
{
    if (!a->ready || id == SFX_NONE || id >= SFX_COUNT || gain <= 0.001f || !IsSoundValid(a->sfx[id][0])) return;
    double now = GetTime();
    if (now - a->last_start[id] < SFX_DEFS[id].gap) return;
    a->last_start[id] = now;
    Sound s = a->sfx[id][a->next_voice[id]];
    a->next_voice[id] = (u8)((a->next_voice[id] + 1) % VOICES);
    if (id != SFX_SNAKE_SCREAM) gain *= 1.0f - 0.9f * a->snake.hush;
    SetSoundVolume(s, gain * SFX_DEFS[id].gain * a->effects);
    SetSoundPan(s, pan);
    SetSoundPitch(s, 1.0f + SFX_DEFS[id].wobble * (frand(a) * 2.0f - 1.0f));
    PlaySound(s);
}

/* A sound from somewhere in the world: quieter with distance, panned by
 * where it is relative to the camera. */
static void play_from(Audio *a, SfxId id, float loudness, Vec3fx where)
{
    Vector3 p = to_vec(where);
    float dx = p.x - a->ear.x, dz = p.z - a->ear.z, dy = p.y - a->ear.y;
    float dist = sqrtf(dx * dx + dy * dy + dz * dz);
    if (dist > HEAR_MAX_M) return;
    float gain = 1.0f / (1.0f + fmaxf(0.0f, dist - HEAR_FULL_M) / HEAR_HALF_M);
    gain *= clamp01((HEAR_MAX_M - dist) / 8.0f);              /* no pop at the edge */
    float flat = sqrtf(dx * dx + dz * dz);
    float pan = flat > 0.01f ? (dx * a->right.x + dz * a->right.z) / flat : 0.0f;
    pan *= 0.75f * clamp01(flat / HEAR_FULL_M);               /* near things sit in the middle */
    start_sound(a, id, loudness * gain, pan);
}

static void play_at(Audio *a, SfxId id, Vec3fx where) { play_from(a, id, 1.0f, where); }

/* A sound of the mage itself, or of no place at all. */
static void play(Audio *a, SfxId id, float gain, float pan)
{
    if (a->elsewhere) play_from(a, id, gain, a->elsewhere_at);
    else              start_sound(a, id, gain, pan);
}

static void approach(float *v, float target, float up_s, float down_s, float dt);

static SfxId pick(Audio *a, SfxId first, int count)
{
    return (SfxId)(first + (int)(frand(a) * (float)count) % count);
}

/* ------------------------------------------------------------- lifetime */

/* .wav, or .ogg where the download has to be small (web/release.sh). */
static const char *sfx_path(const char *dir, const char *name)
{
    const char *path = TextFormat("%sassets/audio/sfx/%s.wav", dir, name);
    return FileExists(path) ? path : TextFormat("%sassets/audio/sfx/%s.ogg", dir, name);
}

Audio *audio_create(void)
{
    Audio *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->rng = 0x9E3779B9u;
    a->master = a->music = a->effects = a->voice = 1.0f;
    a->stride_left = STRIDE_M * 0.5f;
    a->ambient_left = AMBIENT_GAP_S;
    a->critter_left = CRITTER_GAP_S;
    a->altar_ui_at = -10.0;
    for (int i = 0; i < SFX_COUNT; ++i) a->last_start[i] = -10.0;

    InitAudioDevice();
    a->ready = IsAudioDeviceReady();
    if (!a->ready) {
        TraceLog(LOG_WARNING, "AUDIO: no sound device, playing silent");
        return a;
    }
    const char *dir = GetApplicationDirectory();
    for (int i = SFX_NONE + 1; i < SFX_COUNT; ++i) {
        const char *path = sfx_path(dir, SFX_DEFS[i].name);
        if (!FileExists(path)) { TraceLog(LOG_WARNING, "AUDIO: missing %s", path); continue; }
        a->sfx[i][0] = LoadSound(path);
        if (!IsSoundValid(a->sfx[i][0])) { TraceLog(LOG_WARNING, "AUDIO: could not load %s", path); continue; }
        for (int v = 1; v < VOICES; ++v) a->sfx[i][v] = LoadSoundAlias(a->sfx[i][0]);
    }
    for (int t = 0; t < TRACK_COUNT; ++t) {
        const char *path = TextFormat("%sassets/audio/music/%s.ogg", dir, TRACK_NAMES[t]);
        if (!FileExists(path)) path = TextFormat("%sassets/audio/music/%s.wav", dir, TRACK_NAMES[t]);
        if (!FileExists(path)) { TraceLog(LOG_WARNING, "AUDIO: missing music %s", TRACK_NAMES[t]); continue; }
        a->track[t] = LoadMusicStream(path);
        a->track_loaded[t] = IsMusicValid(a->track[t]);
        if (a->track_loaded[t]) a->track[t].looping = true;
    }
    for (int b = 0; b < BED_COUNT; ++b) {
        const char *path = TextFormat("%sassets/audio/ambience/%s.ogg", dir, BED_NAMES[b]);
        if (!FileExists(path)) path = TextFormat("%sassets/audio/ambience/%s.wav", dir, BED_NAMES[b]);
        if (!FileExists(path)) { TraceLog(LOG_WARNING, "AUDIO: missing ambience %s", BED_NAMES[b]); continue; }
        a->bed[b] = LoadMusicStream(path);
        a->bed_loaded[b] = IsMusicValid(a->bed[b]);
        if (a->bed_loaded[b]) a->bed[b].looping = true;
    }
    const char *hum = sfx_path(dir, "loop_altar");
    if (FileExists(hum)) {
        a->hum = LoadMusicStream(hum);
        a->hum_loaded = IsMusicValid(a->hum);
        if (a->hum_loaded) a->hum.looping = true;
    }
    a->mage = mage_voice_create();
    return a;
}

void audio_destroy(Audio *a)
{
    if (!a) return;
    if (a->ready) {
        for (int i = SFX_NONE + 1; i < SFX_COUNT; ++i) {
            if (!IsSoundValid(a->sfx[i][0])) continue;
            for (int v = 1; v < VOICES; ++v) UnloadSoundAlias(a->sfx[i][v]);
            UnloadSound(a->sfx[i][0]);
        }
        for (int t = 0; t < TRACK_COUNT; ++t)
            if (a->track_loaded[t]) UnloadMusicStream(a->track[t]);
        if (a->hum_loaded) UnloadMusicStream(a->hum);
        for (int b = 0; b < BED_COUNT; ++b)
            if (a->bed_loaded[b]) UnloadMusicStream(a->bed[b]);
        mage_voice_destroy(a->mage);
        CloseAudioDevice();
    }
    free(a);
}

void audio_set_volume(Audio *a, int master, int music, int effects, int voice)
{
    if (!a) return;
    /* sliders are linear to the eye; ears hear in decibels */
    a->master  = powf(clamp01((float)master  / 100.0f), 1.7f);
    a->music   = powf(clamp01((float)music   / 100.0f), 1.7f);
    a->effects = powf(clamp01((float)effects / 100.0f), 1.7f);
    a->voice   = powf(clamp01((float)voice   / 100.0f), 1.7f);
    if (a->ready) SetMasterVolume(a->master);
}

void audio_ui(Audio *a, UiSound sound)
{
    if (!a) return;
    static const SfxId ids[] = { [UI_SOUND_MOVE] = SFX_UI_MOVE, [UI_SOUND_CLICK] = SFX_UI_CLICK, [UI_SOUND_BACK] = SFX_UI_BACK };
    play(a, ids[sound], 1.0f, 0.0f);
}

void audio_altar(Audio *a, AltarSound sound, int variant)
{
    if (!a || !a->ready) return;
    a->altar_ui_at = GetTime();
    switch (sound) {
    case ALTAR_SOUND_NONE:     break;
    case ALTAR_SOUND_OPEN:     play(a, SFX_ALTAR_OPEN, 1.0f, 0.0f); break;
    case ALTAR_SOUND_CLOSE:    play(a, SFX_ALTAR_CLOSE, 1.0f, 0.0f); break;
    case ALTAR_SOUND_LIFT:     play(a, SFX_RUNE_LIFT, 1.0f, 0.0f); break;
    case ALTAR_SOUND_TURN:     play(a, SFX_RUNE_TURN, 1.0f, 0.0f); break;
    case ALTAR_SOUND_RETURN:   play(a, SFX_RUNE_RETURN, 1.0f, 0.0f); break;
    case ALTAR_SOUND_SET:
        play(a, variant >= 0 && variant < GROUP_COUNT ? (SfxId)(SFX_RUNE_SET_STORM + variant) : SFX_RUNE_SET_BRIDGE, 1.0f, 0.0f);
        break;
    case ALTAR_SOUND_REMOVE:   play(a, SFX_RUNE_REMOVE, 1.0f, 0.0f); break;
    case ALTAR_SOUND_REFUSE:   play(a, SFX_RUNE_REFUSE, 1.0f, 0.0f); break;
    case ALTAR_SOUND_DISCARD:  play(a, SFX_RUNE_DISCARD, 1.0f, 0.0f); break;
    case ALTAR_SOUND_FIT_HINT: play(a, variant ? SFX_FIT_HINT_TURNED : SFX_FIT_HINT, 1.0f, 0.0f); break;
    case ALTAR_SOUND_SPELL:    play(a, SFX_SPELL_SELECT, 1.0f, 0.0f); break;
    case ALTAR_SOUND_RING_CLOSED:
        if (variant >= 1 && variant <= 3) play(a, (SfxId)(SFX_RING_CLOSE_1 + variant - 1), 1.0f, 0.0f);
        break;
    }
}

/* The story intro borrows the spells' and the altar's sounds, layered. */
void audio_intro(Audio *a, IntroSound sound)
{
    if (!a || !a->ready) return;
    static const struct { SfxId id[3]; float gain; } CUES[INTRO_SOUND_COUNT] = {
        [INTRO_SOUND_BOOK_RISES]    = { { SFX_ALTAR_OPEN, SFX_AMB_RESONANCE }, 1.0f },
        [INTRO_SOUND_CHAINS]        = { { SFX_SKELETON_ATTACK, SFX_RUNE_TURN }, 0.7f },
        [INTRO_SOUND_BOOK_LANDS]    = { { SFX_RUNE_SET_BRIDGE, SFX_IMPACT_SUB }, 0.8f },
        [INTRO_SOUND_STAFF]         = { { SFX_RUNE_SET_NECRO, SFX_AMB_CHIME_0 }, 1.0f },
        [INTRO_SOUND_FIRE_DIES]     = { { SFX_BOWL_OUT, SFX_AMB_WHISPER }, 1.0f },
        [INTRO_SOUND_RING_1]        = { { SFX_RING_CLOSE_1 }, 1.0f },
        [INTRO_SOUND_RING_2]        = { { SFX_RING_CLOSE_2 }, 1.0f },
        [INTRO_SOUND_RING_3]        = { { SFX_RING_CLOSE_3 }, 1.0f },
        [INTRO_SOUND_CHAIN_SNAPS]   = { { SFX_CRIT_SHING, SFX_HIT_CRIT, SFX_IMPACT_SUB }, 1.0f },
        [INTRO_SOUND_EYE_OPENS]     = { { SFX_MAW_OPEN, SFX_AMB_WHISPER }, 0.9f },
        [INTRO_SOUND_BURST]         = { { SFX_FINISHER_BOOM, SFX_SPELL_LEARNED, SFX_LIGHTNING_STRIKE }, 1.0f },
        [INTRO_SOUND_ANCESTORS]     = { { SFX_GUARDS_RISE, SFX_AMB_WHISPER }, 0.7f },
        [INTRO_SOUND_MASTER_FALLS]  = { { SFX_BODY_FALL }, 0.8f },
        [INTRO_SOUND_FOREST_WAKES]  = { { SFX_AMB_WISP, SFX_AMB_WHISPER, SFX_AMB_RESONANCE }, 1.0f },
    };
    for (int i = 0; i < 3; ++i) play(a, CUES[sound].id[i], CUES[sound].gain, 0.0f);
}

/* ------------------------------------------------------------- events */

/* The element a player spell is cast in: its circle's sigil, else its own. */
static DamageType cast_element(const SimState *s, u32 seat, SpellId spell)
{
    if (seat >= s->player_count || (seat != s->active_player && spell >= SPELL_COUNT)) return DAMAGE_TYPE_COUNT;
    const PlayerState *ps = sim_seat(s, seat);
    for (u32 i = 0; i < PLAYER_SPELL_SLOTS; ++i) {
        if (ps->slot_spell[i] != spell) continue;
        SpellDef def;
        spell_def_for_sim(s, spell, &def);
        return circle_element(ps->spell_runes[i], &def);
    }
    return DAMAGE_TYPE_COUNT;
}

/* A forged spell sounds like its shape, and like its element on top. */
static void forged_cast(Audio *a, const SimState *s, const SimEvent *ev)
{
    const PlayerState *ps = ev->seat < s->player_count ? sim_seat(s, ev->seat) : &s->player;
    const GeneratedSpell *g = &ps->crafted_spells[generated_index_for_id((SpellId)ev->amount)];
    DamageType t = (DamageType)g->damage_type;
    for (u32 i = 0; i < PLAYER_SPELL_SLOTS; ++i) {
        if (ps->slot_spell[i] != (u16)ev->amount) continue;
        SpellDef def;
        generated_to_def(g, &def);
        t = circle_element(ps->spell_runes[i], &def);
    }
    const float weight = 0.8f + 0.1f * (float)g->tier;
    switch ((SpellShape)g->shape) {
    case SPELL_SHAPE_PROJECTILE: play(a, SFX_CAST_GRAVE_BOLT, weight, 0.0f); break;
    case SPELL_SHAPE_CONE:       play(a, SFX_CAST_HEX_SLAM, weight, 0.0f); a->slam_tick = ev->tick; break;
    case SPELL_SHAPE_STRIKE:     play(a, SFX_CAST_LIGHTNING, t == DAMAGE_LIGHTNING ? weight : 0.5f * weight, 0.0f); break;
    default:                     play(a, SFX_CAST_GRAVE_BOLT, 0.7f * weight, 0.0f); break;
    }
    play(a, (SfxId)(SFX_ELEM_PHYSICAL + t), 1.0f, 0.0f);
    if (t != DAMAGE_PHYSICAL) play(a, (SfxId)(SFX_HIT_GRAVE + t - DAMAGE_NECROTIC), 1.3f, 0.0f);
    if (g->tier >= 2) play(a, SFX_IMPACT_SUB, 0.25f * (float)g->tier, 0.0f);
}

/* Where a mage's strike lands; lightning has a clap of its own. */
static void strike_lands(Audio *a, const SimEvent *ev)
{
    if (!(ev->flags & SIM_EVENT_SLOT_MASK)) { play_at(a, SFX_LIGHTNING_STRIKE, ev->pos); return; }
    switch (sim_event_damage_type(ev->flags)) {
    case DAMAGE_FIRE:      play_at(a, SFX_DETONATE, ev->pos); play_at(a, SFX_HIT_EMBER, ev->pos); break;
    case DAMAGE_COLD:      play_at(a, SFX_FREEZE, ev->pos); play_at(a, SFX_IMPACT_SUB, ev->pos); break;
    case DAMAGE_NECROTIC:  play_at(a, SFX_CORPSE_EXPLOSION, ev->pos); play_at(a, SFX_HIT_GRAVE, ev->pos); break;
    case DAMAGE_PHYSICAL:  play_at(a, SFX_CAST_HEX_SLAM, ev->pos); play_at(a, SFX_IMPACT_SUB, ev->pos); break;
    default:               play_at(a, SFX_LIGHTNING_STRIKE, ev->pos); break;
    }
}

static void puzzle_event(Audio *a, const SimState *s, const SimEvent *ev)
{
    u32 piece = ev->flags >> 8;
    switch ((PuzzleEvent)(ev->flags & 0xFFu)) {
    case PUZZLE_EVENT_TOUCH:
        if (ev->amount == PUZZLE_MIRRORS)       play_at(a, SFX_MIRROR_TURN, ev->pos);
        else if (ev->amount == PUZZLE_SEALS)    play_at(a, SFX_RING_CLOSE_1, ev->pos);
        else if (ev->amount == PUZZLE_BRAZIERS) play_at(a, piece < PUZZLE_MAX_PIECES && s->puzzle.piece[piece] ? SFX_BOWL_LIGHT : SFX_BOWL_OUT, ev->pos);
        else                                    play_at(a, SFX_RUNE_LIFT, ev->pos);
        break;
    case PUZZLE_EVENT_NOTE:   if (piece < 4) play_at(a, (SfxId)(SFX_STONE_SING_0 + (int)piece), ev->pos); break;
    case PUZZLE_EVENT_ROUND:  play_at(a, SFX_RING_CLOSE_2, ev->pos); break;
    case PUZZLE_EVENT_FADE:   play_at(a, SFX_BOWL_OUT, ev->pos); break;
    case PUZZLE_EVENT_DEAF:   play_at(a, SFX_RUNE_REFUSE, ev->pos); break;
    case PUZZLE_EVENT_WRONG:  play_at(a, SFX_PUZZLE_WRONG, ev->pos); break;
    case PUZZLE_EVENT_SOLVED: play(a, SFX_PUZZLE_SOLVED, 1.0f, 0.0f); break;
    }
}

static void boss_event(Audio *a, const SimEvent *ev)
{
    if (ev->amount <= BOSS_MOVE_NONE || ev->amount >= BOSS_MOVE_COUNT) return;
    switch ((BossEvent)ev->flags) {
    case BOSS_EVENT_WINDUP: play_at(a, BOSS_SOUNDS[ev->amount].windup, ev->pos); break;
    case BOSS_EVENT_STEP:   play_at(a, ev->amount == CRONE_STORM_RIDE ? SFX_LIGHTNING_STRIKE : SFX_UNSEEN_STEP, ev->pos); break;
    case BOSS_EVENT_DRAIN:  play_at(a, SFX_MARROW_DRINK, ev->pos); break;
    case BOSS_EVENT_BROKEN: play_at(a, SFX_BARK_BREAK, ev->pos); play_at(a, SFX_TROLL_HEAVE, ev->pos); break;
    case BOSS_EVENT_BURST:  play_at(a, SFX_BARK_BREAK, ev->pos); play_at(a, SFX_FINISHER_BOOM, ev->pos); break;
    case BOSS_EVENT_CRASH:  play_at(a, SFX_ROCK_CRASH, ev->pos); play_at(a, SFX_TROLL_HEAVE, ev->pos); break;
    }
}

/* The roar into a new phase. The Wyrm times its own (snake_voice). */
static SfxId boss_roar(MobKind boss)
{
    switch (boss) {
    case MOB_CRYPT_LORD:  return SFX_LORD_ATTACK;
    case MOB_HOLLOW_KING: return SFX_KING_COMMAND;
    case MOB_ROT_MOTHER:  return SFX_MOTHER_SPEW;
    case MOB_STORM_CRONE: return SFX_CRONE_CACKLE;
    case MOB_ELDER_TROLL: return SFX_TROLL_CHARGE;
    default:              return SFX_NONE;
    }
}

/* The forest's malice: told by ear first, and from where it comes. */
static void dread_event(Audio *a, DreadEvent what, Vec3fx at)
{
    switch (what) {
    case DREAD_EVENT_NOTICED:     play(a, SFX_DREAD_NOTICE, 1.0f, 0.0f); break;
    case DREAD_EVENT_STIRRED:     play(a, SFX_BARK_GROW, 0.8f, 0.0f); break;
    case DREAD_EVENT_SCENT:       play_from(a, SFX_DREAD_HOWL, 4.0f, at); break;      /* 34 m off, and meant to be heard */
    case DREAD_EVENT_HUNT:        play(a, SFX_GUARDS_RISE, 0.6f, 0.0f); break;
    case DREAD_EVENT_SHAKEN:      play(a, SFX_AMB_OWL_0, 1.6f, 0.4f); break;          /* the wood breathes out */
    case DREAD_EVENT_STILLWALKER: play_from(a, SFX_STILL_WAKE, 2.0f, at); break;
    case DREAD_EVENT_HELD:        play_from(a, SFX_AMB_CREAK_0, 1.6f, at); break;
    case DREAD_EVENT_RESTLESS:    play_from(a, SFX_STILL_WAKE, 1.6f, at); break;
    }
}

static void handle_event(Audio *a, const SimState *s, const SimEvent *ev)
{
    switch (ev->type) {
    case SIM_EVENT_NONE: break;
    case SIM_EVENT_DAMAGE:
        if (ev->amount <= 0) break;
        if (ev->flags & SIM_EVENT_FLAG_PLAYER) { play(a, SFX_HIT_PLAYER, 1.0f, 0.0f); break; }
        if (ev->tick == a->siphon_tick && !(ev->flags & SIM_EVENT_FLAG_CRIT)) break;   /* the beam's hum is enough */
        play_at(a, (ev->flags & SIM_EVENT_FLAG_CRIT) ? SFX_HIT_CRIT : pick(a, SFX_HIT_0, 3), ev->pos);
        if (ev->flags & SIM_EVENT_FLAG_CRIT) {   /* a crit cracks and rings, with weight under it */
            play_at(a, SFX_CRIT_SHING, ev->pos);
            play_at(a, SFX_IMPACT_SUB, ev->pos);
        } else if (ev->tick == a->slam_tick) {   /* a slam connecting thuds, a bolt only snaps */
            play_at(a, SFX_IMPACT_SUB, ev->pos);
        }
        {   /* a glint of the element on top: frost tinkles, fire spits, storms crackle */
            DamageType t = sim_event_damage_type(ev->flags);
            if (t != DAMAGE_PHYSICAL && t < DAMAGE_TYPE_COUNT) play_at(a, (SfxId)(SFX_HIT_GRAVE + t - DAMAGE_NECROTIC), ev->pos);
        }
        break;
    case SIM_EVENT_CAST:
        if (spell_id_is_generated((SpellId)ev->amount)) { forged_cast(a, s, ev); break; }
        {   /* every cast carries its element's colour: a choir, glass, embers or sparks */
            DamageType t = cast_element(s, ev->seat, (SpellId)ev->amount);
            if (t < DAMAGE_TYPE_COUNT) play(a, (SfxId)(SFX_ELEM_PHYSICAL + t), 1.0f, 0.0f);
        }
        switch ((SpellId)ev->amount) {
        case SPELL_GRAVE_BOLT:       play(a, SFX_CAST_GRAVE_BOLT, 1.0f, 0.0f); break;
        case SPELL_HEX_SLAM:
            play(a, SFX_CAST_HEX_SLAM, 1.0f, 0.0f);
            a->slam_tick = ev->tick;
            if (ev->flags & SIM_EVENT_FLAG_FINISHER) { play(a, SFX_DETONATE, 0.55f, 0.0f); play(a, SFX_FINISHER_BOOM, 1.0f, 0.0f); }
            if (ev->flags & SIM_EVENT_FLAG_DASH_SLASH) play(a, SFX_DASH, 0.75f, 0.0f);
            break;
        case SPELL_LIGHTNING_STRIKE: play(a, SFX_CAST_LIGHTNING, 1.0f, 0.0f); break;
        case SPELL_UMBRAL_RIFT:      play(a, SFX_UMBRAL_RIFT, 1.0f, 0.0f); a->slam_tick = ev->tick; break;
        case SPELL_RIME_NOVA:        play(a, SFX_RIME_NOVA, 1.0f, 0.0f); a->slam_tick = ev->tick; break;
        case SPELL_SOUL_SIPHON:      play(a, SFX_SIPHON_PULSE, 1.0f, 0.0f); a->siphon_tick = ev->tick; break;
        case SPELL_EMBER_MANTLE:     play(a, SFX_MANTLE_IGNITE, 1.0f, 0.0f); break;
        default: break;   /* the others sound where they land (SUMMON, CORPSE_EXPLOSION) */
        }
        break;
    case SIM_EVENT_KNOCKDOWN:         play_at(a, SFX_BODY_FALL, ev->pos); break;
    case SIM_EVENT_PROJECTILE_POP:
        play_at(a, ev->amount == TEAM_PLAYER ? SFX_BOLT_POP : SFX_ORB_POP, ev->pos);
        if (ev->amount == TEAM_PLAYER && sim_event_damage_type(ev->flags) > DAMAGE_NECROTIC)   /* the plain pop is grave-light's */
            play_at(a, (SfxId)(SFX_HIT_GRAVE + sim_event_damage_type(ev->flags) - DAMAGE_NECROTIC), ev->pos);
        break;
    case SIM_EVENT_PROJECTILE_BOUNCE: play_at(a, SFX_BOUNCE, ev->pos); break;
    case SIM_EVENT_LOOT_DROP:
        play_at(a, ev->amount == RARITY_VIOLET ? SFX_LOOT_VIOLET : ev->amount == RARITY_BLUE ? SFX_LOOT_BLUE : SFX_LOOT_GREEN, ev->pos);
        if (ev->flags & SIM_EVENT_FLAG_RELIC) play_at(a, SFX_SPELL_LEARNED, ev->pos);
        break;
    case SIM_EVENT_RELIC:
        switch ((RelicId)ev->amount) {
        case RELIC_FOURTH_BELL:       play(a, SFX_RING_CLOSE_3, 0.8f, 0.0f); break;
        case RELIC_SANGUINE_COVENANT: play(a, SFX_HIT_PLAYER, 0.25f, 0.0f); break;
        case RELIC_SHATTERED_MIRROR:  play_at(a, SFX_CRIT_SHING, ev->pos); break;
        default: break;
        }
        break;
    case SIM_EVENT_LOOT_PICKUP:       play(a, SFX_LOOT_PICKUP, 1.0f, 0.0f); break;
    case SIM_EVENT_AGE_UP:            play(a, SFX_AGE_UP, 1.0f, 0.0f); break;
    case SIM_EVENT_STRIKE:            strike_lands(a, ev); break;
    case SIM_EVENT_SUMMON:            play_at(a, SFX_RAISE_SKELETON, ev->pos); break;
    case SIM_EVENT_CORPSE_EXPLOSION:  play_at(a, SFX_CORPSE_EXPLOSION, ev->pos); break;
    case SIM_EVENT_MOB_ATTACK:
        if (ev->flags > BOSS_MOVE_PHASE && ev->flags < BOSS_MOVE_COUNT) play_at(a, BOSS_SOUNDS[ev->flags].land, ev->pos);
        else if (ev->amount > 0 && ev->amount < MOB_KIND_COUNT) play_at(a, MOB_SOUNDS[ev->amount].attack, ev->pos);
        break;
    case SIM_EVENT_BOSS:              boss_event(a, ev); break;
    case SIM_EVENT_HAZARD:
        if ((u32)ev->amount < HAZARD_KIND_COUNT && ev->flags < 4u) play_at(a, HAZARD_SOUNDS[ev->amount][ev->flags], ev->pos);
        break;
    case SIM_EVENT_MOB_DEATH:
        if (ev->amount > 0 && ev->amount < MOB_KIND_COUNT) {
            play_at(a, MOB_SOUNDS[ev->amount].death, ev->pos);
            play_at(a, SFX_KILL_POP, ev->pos);   /* the burst, under the creature's last cry */
            if (mob_def((MobKind)ev->amount)->boss) play(a, SFX_FINISHER_BOOM, 1.0f, 0.0f);
        }
        break;
    case SIM_EVENT_PLAYER_DEATH:      play(a, SFX_PLAYER_DEATH, 1.0f, 0.0f); break;
    case SIM_EVENT_DREAD:             if (sim_event_mine(s, ev)) dread_event(a, (DreadEvent)ev->amount, ev->pos); break;
    case SIM_EVENT_GUARDS_RISE:       play_at(a, SFX_GUARDS_RISE, ev->pos); break;
    case SIM_EVENT_DESCEND:           play(a, SFX_DESCEND, 1.0f, 0.0f); break;
    case SIM_EVENT_ASCEND:            play(a, SFX_ASCEND, 1.0f, 0.0f); break;
    case SIM_EVENT_PORTAL_OPEN:       play_at(a, SFX_PORTAL_OPEN, ev->pos); break;
    case SIM_EVENT_GOLD:              play(a, SFX_GOLD, 1.0f, 0.0f); break;
    case SIM_EVENT_RUNE_PICKUP:       play(a, SFX_RUNE_PICKUP, 1.0f, 0.0f); break;
    case SIM_EVENT_INSCRIBE:   /* the panel already chimed for it; a replay has no panel */
        if (GetTime() - a->altar_ui_at > 0.6) play(a, SFX_INSCRIBE, 1.0f, 0.0f);
        break;
    case SIM_EVENT_ARC:               play_at(a, SFX_ARC, ev->pos); break;
    case SIM_EVENT_DETONATE:          play_at(a, SFX_DETONATE, ev->pos); break;
    case SIM_EVENT_FREEZE:            play_at(a, SFX_FREEZE, ev->pos); break;
    case SIM_EVENT_ENCOUNTER:         play_at(a, SFX_GUARDS_RISE, ev->pos); break;
    case SIM_EVENT_ENCOUNTER_CLEARED: play_at(a, SFX_PORTAL_OPEN, ev->pos); break;
    case SIM_EVENT_FURY:              play(a, SFX_FURY, 0.55f + 0.08f * (float)ev->amount, 0.0f); break;
    case SIM_EVENT_HEAL:              play(a, SFX_HEAL, 1.0f, 0.0f); break;
    case SIM_EVENT_WEAVE:
        switch ((SpellWeave)ev->amount) {
        case SPELL_WEAVE_GRAVEFIRE:   play(a, SFX_DETONATE, 0.50f, 0.0f); break;
        case SPELL_WEAVE_BONEBLOOM:
        case SPELL_WEAVE_SOULARMY:    play(a, SFX_RAISE_SKELETON, 0.55f, 0.0f); break;
        case SPELL_WEAVE_FLOW:        play(a, SFX_RUNE_PICKUP, 0.38f, 0.0f); break;
        default:                      play(a, SFX_ARC, 0.70f, 0.0f); break;
        }
        break;
    case SIM_EVENT_SIGIL:             play(a, SFX_PORTAL_OPEN, 0.85f, 0.0f); break;
    case SIM_EVENT_VICTORY:           play(a, SFX_PORTAL_OPEN, 1.0f, 0.0f); play(a, SFX_AGE_UP, 0.8f, 0.0f); break;
    case SIM_EVENT_BOUNTY:            play(a, ev->flags ? SFX_GOLD : SFX_RUNE_PICKUP, ev->flags ? 0.8f : 0.45f, 0.0f); break;
    case SIM_EVENT_PERK:              play(a, SFX_AGE_UP, 0.65f, 0.0f); break;
    case SIM_EVENT_CAMP:              play(a, SFX_INSCRIBE, 0.65f, 0.0f); break;
    case SIM_EVENT_NPC_ARRIVED:       play(a, SFX_LOOT_VIOLET, 0.6f, 0.0f); break;
    case SIM_EVENT_PUZZLE:            puzzle_event(a, s, ev); break;
    case SIM_EVENT_QUEST:
        play(a, ev->flags == QUEST_EVENT_DONE ? SFX_SPELL_LEARNED : ev->flags == QUEST_EVENT_STEP ? SFX_RING_CLOSE_1 : SFX_ALTAR_OPEN, 0.7f, 0.0f);
        break;
    case SIM_EVENT_NPC_TRADE:         play(a, ev->amount == NPC_OP_REFINE || ev->amount == NPC_OP_REFORGE ? SFX_FORGE : SFX_GOLD, 0.7f, 0.0f); break;
    case SIM_EVENT_FORGE:             play(a, SFX_FORGE, 1.0f, 0.0f); break;
    case SIM_EVENT_CRAFT:             play(a, SFX_FORGE, 0.8f, 0.0f); break;
    case SIM_EVENT_MATERIAL:          play(a, SFX_LOOT_PICKUP, 0.35f, 0.0f); break;
    case SIM_EVENT_MATERIAL_TRADE:    play(a, SFX_GOLD, 0.7f, 0.0f); break;
    case SIM_EVENT_ACCESSORY:
        switch ((AccessoryId)ev->amount) {
        case ACCESSORY_BOTTLED_WISP:  play_at(a, SFX_DASH, ev->pos); break;
        case ACCESSORY_BOTTLED_STORM: play_at(a, SFX_ARC, ev->pos); break;
        case ACCESSORY_LAST_BREATH:   play_at(a, SFX_PORTAL_OPEN, ev->pos); break;
        case ACCESSORY_RAMMING_TUSK:  play_at(a, SFX_KILL_POP, ev->pos); break;
        default: break;   /* thorns: the blow is loud enough */
        }
        break;
    case SIM_EVENT_BOSS_PHASE:
        /* Waking, it only breathes out. At half health it goes quiet... and
         * screams when its head snaps round (snake_pose.c, the PHASE move). */
        if (ev->flags == MOB_WATER_SNAKE && ev->amount == 0) play_at(a, SFX_SNAKE_EXHALE, ev->pos);
        else play_at(a, boss_roar((MobKind)ev->flags), ev->pos);
        /* phase 1+: snake_voice() times the scream from the snake's own state */
        break;
    case SIM_EVENT_SCAR:              /* the earth tears, then groans */
        play(a, SFX_FINISHER_BOOM, 1.0f, 0.0f);
        play(a, SFX_TREE_FALL, 0.8f, 0.0f);
        play(a, SFX_MAW_OPEN, 1.0f, 0.0f);
        break;
    case SIM_EVENT_SCAR_PULSE:        if (sim_scar_at(s, sim_player(s)->pos)) play(a, SFX_MAW_PULSE, 0.45f, 0.0f); break;
    case SIM_EVENT_TREE_FELLED:       play_at(a, SFX_TREE_FALL, ev->pos); break;
    case SIM_EVENT_BLINK:             break;   /* the cast already tore the dark open */
    case SIM_EVENT_NOVA:              break;   /* likewise */
    case SIM_EVENT_ZONE_OPEN:         play_at(a, ev->amount == SPELL_STORM_TOTEM ? SFX_TOTEM_RAISE : SFX_MAW_OPEN, ev->pos); break;
    case SIM_EVENT_ZONE_PULSE:        play_at(a, SFX_MAW_PULSE, ev->pos); break;
    case SIM_EVENT_MAW_COLLAPSE:      play_at(a, SFX_MAW_COLLAPSE, ev->pos); break;
    case SIM_EVENT_BEAM:              break;   /* each pulse hums with the cast */
    case SIM_EVENT_MANTLE:            if (ev->amount == 1) play(a, SFX_MANTLE_BURN, 1.0f, 0.0f); break;
    case SIM_EVENT_TOTEM_ZAP:         play_at(a, SFX_TOTEM_ZAP, ev->pos); break;
    case SIM_EVENT_SPELL_LEARNED:     play(a, SFX_SPELL_LEARNED, 1.0f, 0.0f); break;
    case SIM_EVENT_SPELL_PAGE:        play(a, ev->flags ? SFX_RUNE_PICKUP : SFX_ALTAR_OPEN, ev->flags ? 0.6f : 1.0f, 0.0f); break;
    case SIM_EVENT_ELITE:
        switch ((EliteAffix)ev->amount) {
        case ELITE_AFFIX_BLINKING: play_at(a, SFX_UMBRAL_RIFT, ev->pos); break;
        case ELITE_AFFIX_SHIELDED: play_at(a, SFX_FREEZE, ev->pos); break;
        case ELITE_AFFIX_VOLATILE: play_at(a, SFX_MAW_OPEN, ev->pos); break;
        case ELITE_AFFIX_MENDING:  play_at(a, SFX_HEAL, ev->pos); break;
        default: break;   /* a vampire's bite rides on the hit's own sound */
        }
        break;
    case SIM_EVENT_WORLD_EVENT:       play(a, ev->amount == 2 ? SFX_FREEZE : SFX_GUARDS_RISE, 0.65f, 0.0f); break;
    default: break;   /* an event added later is silent until it gets a sound here */
    }
}

/* Plays what the sim wrote since last time. A new run, a restart or a replay
 * jump starts over silently instead of replaying old events. */
static void read_events(Audio *a, const SimState *s)
{
    bool restarted = !a->seen_run || s->seed != a->run_seed || s->tick < a->last_tick || s->event_count < a->last_event_count;
    if (restarted) {
        a->seen_run = true;
        a->run_seed = s->seed;
        a->last_event_count = s->event_count;
        a->prev_dash_ticks = 0;
        a->stride_left = STRIDE_M * 0.5f;
        mage_voice_reset(a->mage);
    }
    u32 first = a->last_event_count;
    if (s->event_count - first > SIM_MAX_EVENTS) first = s->event_count - SIM_MAX_EVENTS;
    for (u32 i = first; i < s->event_count; ++i) {
        const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
        if (s->tick - ev->tick > 30) continue;  /* stale: a long pause or a fast-forward */
        bool mine = sim_event_mine(s, ev);
        a->elsewhere = !mine && (ev->type == SIM_EVENT_CAST || ev->type == SIM_EVENT_DAMAGE ||
                                 ev->type == SIM_EVENT_MANTLE || ev->type == SIM_EVENT_PLAYER_DEATH);
        a->elsewhere_at = ev->pos;
        handle_event(a, s, ev);
        a->elsewhere = false;
        if (mine) mage_voice_event(a->mage, s, ev);
    }
    a->last_event_count = s->event_count;
}

/* Footsteps by distance walked in sim ticks, so they keep time with the run
 * (and stop when it stops); a dash is a whoosh, not steps. */
static void footsteps(Audio *a, const SimState *s, u32 ticks)
{
    const Entity *p = sim_player(s);
    u32 dash = s->player.dash_ticks_left;
    if (dash > 0 && a->prev_dash_ticks == 0) play(a, SFX_DASH, 1.0f, 0.0f);
    a->prev_dash_ticks = dash;
    if (dash > 0 || p->health <= 0 || ticks == 0 || ticks > 10) return;

    float vx = fx_to_float(p->vel.x), vz = fx_to_float(p->vel.z);
    a->stride_left -= sqrtf(vx * vx + vz * vz) * (float)ticks;
    if (a->stride_left > 0.0f) return;
    a->stride_left += STRIDE_M;
    if (a->stride_left < 0.0f) a->stride_left = STRIDE_M;

    SfxId first = s->dungeon.active ? SFX_STEP_STONE_0 : SFX_STEP_FOREST_0;
    int step;
    do step = (int)(frand(a) * 4.0f) & 3; while (step == a->last_step);   /* never the same twice */
    a->last_step = step;
    play(a, (SfxId)(first + step), 1.0f, 0.0f);
}

/* The Drowned Wyrm breathes, gurgles and drags itself about whether or not
 * anything happens: watch the nearest one and voice what it does. */
static void snake_voice(Audio *a, const SimState *s, float dt)
{
    const Entity *snake = NULL;
    float best = SNAKE_HEAR_M * SNAKE_HEAR_M;
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind != ENTITY_MOB || e->mob_kind != MOB_WATER_SNAKE || e->health <= 0) continue;
        Vector3 q = to_vec(e->pos);
        float dx = q.x - a->ear.x, dz = q.z - a->ear.z;
        if (dx * dx + dz * dz < best) { best = dx * dx + dz * dz; snake = e; }
    }
    if (!snake) { a->snake.id = 0; return; }

    Vector3 at = to_vec(snake->pos);
    if (snake->id != a->snake.id) {
        a->snake.id = snake->id;
        a->snake.hit_flash = snake->hit_flash_ticks;
        a->snake.at = at;
        a->snake.slither_left = 1.0f;
        a->snake.idle_left = 1.0f + 2.0f * frand(a);
        a->snake.hurt_left = 0.0f;
        a->snake.screamed = snake->boss_phase;   /* met mid-fight: that phase's scream is over */
        return;
    }
    /* a hit is answered late, if at all: it takes its time to be annoyed */
    if (snake->hit_flash_ticks > a->snake.hit_flash && a->snake.hurt_left <= 0.0f) a->snake.hurt_left = 0.55f;
    if (a->snake.hurt_left > 0.0f && (a->snake.hurt_left -= dt) <= 0.0f) play_at(a, SFX_SNAKE_HURT, snake->pos);
    a->snake.hit_flash = snake->hit_flash_ticks;

    /* Half dead, it starts its PHASE move: everything goes quiet, and the
     * scream lands with the snap of its head, wherever the windup is now. */
    if (snake->boss_phase > a->snake.screamed && snake->ai_state == AI_WINDUP && snake->boss_move == BOSS_MOVE_PHASE) {
        a->snake.screamed = snake->boss_phase;
        if (snake->boss_phase >= 2) {   /* the last mood comes with no scream, only one long breath */
            play_at(a, SFX_SNAKE_EXHALE, snake->pos);
            return;
        }
        u32 total = sim_mob_windup_ticks(snake);
        float snap_in = (float)snake->timer_ticks - (float)total * (1.0f - SNAKE_SCREAM_AT);
        a->snake.scream_left = fmaxf(snap_in, 1.0f) / (float)SIM_TICK_RATE;
        TraceLog(LOG_INFO, "AUDIO: the Drowned Wyrm goes quiet (phase %d), screams in %.2f s",
                 (int)snake->boss_phase, a->snake.scream_left);
    }

    float dx = at.x - a->snake.at.x, dz = at.z - a->snake.at.z;
    a->snake.at = at;
    a->snake.slither_left -= fminf(sqrtf(dx * dx + dz * dz), 2.0f);
    if (a->snake.slither_left <= 0.0f) {
        a->snake.slither_left = SNAKE_SLITHER_M * (0.8f + 0.4f * frand(a));
        play_at(a, pick(a, SFX_SNAKE_SLITHER_0, 2), snake->pos);
    }

    a->snake.idle_left -= dt;
    if (a->snake.idle_left <= 0.0f && snake->ai_state != AI_WINDUP) {
        a->snake.idle_left = 4.0f + 5.0f * frand(a);
        float roll = frand(a);
        SfxId voice = roll < 0.35f ? SFX_SNAKE_CLICK : roll < 0.65f ? SFX_SNAKE_GURGLE : SFX_SNAKE_HISS;
        play_at(a, voice, snake->pos);
    }
}

/* Now and then, far off: a glass chime, a wisp singing, a whisper under the
 * stones. Only when nothing is fighting, so the world feels haunted, not busy. */
static void ambience(Audio *a, AudioScene scene, float dt)
{
    if ((a->ambient_left -= dt) > 0.0f) return;
    a->ambient_left = AMBIENT_GAP_S + AMBIENT_SPREAD_S * frand(a);
    if (a->combat > 0.25f || a->snake.hush > 0.05f) return;
    static const SfxId forest[] = { SFX_AMB_CHIME_0, SFX_AMB_CHIME_1, SFX_AMB_CHIME_2, SFX_AMB_WISP, SFX_AMB_WISP, SFX_AMB_WHISPER };
    static const SfxId crypt[]  = { SFX_AMB_WHISPER, SFX_AMB_WHISPER, SFX_AMB_RESONANCE, SFX_AMB_CHIME_2, SFX_AMB_RESONANCE };
    const SfxId *set = scene == AUDIO_SCENE_CRYPT ? crypt : forest;
    int n = scene == AUDIO_SCENE_CRYPT ? (int)(sizeof crypt / sizeof crypt[0]) : (int)(sizeof forest / sizeof forest[0]);
    SfxId id = set[(int)(frand(a) * (float)n) % n];
    play(a, id, 0.6f + 0.4f * frand(a), (frand(a) * 2.0f - 1.0f) * 0.8f);
}

/* Which beds the ground under the mage asks for. Down below it is the cave;
 * up high the wind; in the woods the night, which falls silent where the
 * forest is old and black (world_gloom); corruption throbs on top. */
/* What the sim does not say in events: the forest falling silent, the heart
 * of who is afraid, and the steps of a Stillwalker behind them. */
static void dread_voice(Audio *a, const SimState *s, float dt)
{
    const PlayerState *ps = &s->player;
    const Entity *mage = sim_player(s);
    const bool out = !s->dungeon.active && mage->health > 0;
    const float full = !out ? 0.0f : ps->hunt_ticks > 0 ? 1.0f : clamp01(((float)ps->dread - 0.6f * DREAD_NOTICED) / (DREAD_STIRRED - 0.6f * DREAD_NOTICED));
    approach(&a->hush, full, 2.5f, 4.0f, dt);

    if (out && (ps->hunt_ticks > 0 || ps->dread_stage >= DREAD_STAGE_STIRRED)) {
        if ((a->heart_left -= dt) <= 0.0f) {
            play(a, SFX_DREAD_HEART, ps->hunt_ticks > 0 ? 1.0f : 0.6f, 0.0f);
            a->heart_left = ps->hunt_ticks > 0 ? HEART_FAST_S : HEART_SLOW_S;
        }
    } else a->heart_left = 0.0f;

    const Entity *near = NULL;
    float near_d = STILL_HEAR_M;
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind != ENTITY_MOB || e->mob_kind != MOB_STILLWALKER) continue;
        const float d = Vector3Distance(to_vec(e->pos), a->ear);
        if (d < near_d) { near_d = d; near = e; }
    }
    if (!near) return;
    const float vx = fx_to_float(near->vel.x), vz = fx_to_float(near->vel.z);
    if ((a->still_left -= sqrtf(vx * vx + vz * vz) * (float)SIM_TICK_RATE * dt) > 0.0f) return;
    a->still_left = STILL_STRIDE_M;
    play_from(a, frand(a) < 0.5f ? SFX_STILL_STEP_0 : SFX_STILL_STEP_1, 1.6f, near->pos);
}

static void bed_targets(Audio *a, const SimState *s)
{
    for (int b = 0; b < BED_COUNT; ++b) a->bed_target[b] = 0.0f;
    if (s->dungeon.active) {
        a->bed_target[BED_CAVE] = s->dungeon.map.cave ? 1.0f : 0.6f;   /* a crypt's music has its own drips */
        a->gloom = 1.0f;
        return;
    }
    const Entity *p = sim_player(s);
    float high = fx_to_float(highlands_height(s->world_seed, p->pos.x, p->pos.z));
    float mountain = clamp01((high - MOUNTAIN_FROM_M) / (MOUNTAIN_FULL_M - MOUNTAIN_FROM_M));
    float gloom = clamp01(fx_to_float(world_gloom(s->world_seed, p->pos.x, p->pos.z)));
    CorruptionSample cor = world_corruption(s->world_seed, p->pos.x, p->pos.z);
    a->gloom = gloom;
    a->bed_target[BED_MOUNTAIN]     = mountain;
    a->night = daylight_at(daylight_hour(s, 0.0f)).night;
    a->bed_target[BED_FOREST_NIGHT] = (1.0f - mountain) * (1.0f - gloom) * (0.5f + 0.5f * a->night);   /* by day the woods are quieter */
    a->bed_target[BED_FOREST_DEEP]  = (1.0f - mountain) * gloom;
    a->bed_target[BED_CORRUPTED]    = cor.kind != 0 ? clamp01(fx_to_float(cor.strength) * 1.5f) : 0.0f;
    if (sim_scar_at(s, p->pos)) a->bed_target[BED_CORRUPTED] = 1.0f;
}

static void beds_update(Audio *a, const SimState *s, AudioScene scene, bool paused, bool dead, float dt)
{
    if (s && scene != AUDIO_SCENE_MENU) {
        if ((a->bed_sample_left -= dt) <= 0.0f) { a->bed_sample_left = BED_SAMPLE_S; bed_targets(a, s); }
    } else {
        for (int b = 0; b < BED_COUNT; ++b) a->bed_target[b] = 0.0f;
        a->bed_sample_left = 0.0f;
    }
    float over = (paused ? PAUSED_LEVEL : 1.0f) * (dead ? DEAD_LEVEL : 1.0f)
               * (1.0f - BED_COMBAT_DUCK * a->combat) * (1.0f - 0.95f * a->snake.hush) * (1.0f - HUSH_BEDS * a->hush);
    for (int b = 0; b < BED_COUNT; ++b) {
        if (!a->bed_loaded[b]) continue;
        approach(&a->bed_level[b], a->bed_target[b], BED_FADE_S, BED_FADE_S, dt);
        if (a->bed_level[b] > 0.0f && !a->bed_playing[b]) {
            PlayMusicStream(a->bed[b]);
            SeekMusicStream(a->bed[b], frand(a) * GetMusicTimeLength(a->bed[b]));   /* never the same opening */
            a->bed_playing[b] = true;
        }
        if (a->bed_level[b] <= 0.0f && a->bed_playing[b]) { StopMusicStream(a->bed[b]); a->bed_playing[b] = false; }
        if (!a->bed_playing[b]) continue;
        SetMusicVolume(a->bed[b], BED_GAIN * a->bed_level[b] * over * a->effects);
        UpdateMusicStream(a->bed[b]);
    }
}

/* A crow, an owl, a branch snapping in the dark: somewhere around the mage,
 * panned to where it is, quieter the further off. Above the woods there are
 * only the wind and, very rarely, a wolf. */
static void critters(Audio *a, const SimState *s, float dt)
{
    if ((a->critter_left -= dt) > 0.0f) return;
    a->critter_left = CRITTER_GAP_S + CRITTER_SPREAD_S * frand(a);
    if (s->dungeon.active || a->combat > 0.25f || a->snake.hush > 0.05f) return;
    if (a->hush > 0.3f) {      /* nothing that lives makes a sound now, only the wood does */
        play(a, frand(a) < 0.5f ? SFX_AMB_CREAK_0 : SFX_AMB_CREAK_1, 0.5f, (frand(a) * 2.0f - 1.0f) * 0.85f);
        return;
    }
    float forest = a->bed_level[BED_FOREST_NIGHT] + a->bed_level[BED_FOREST_DEEP];
    if (frand(a) > forest + 0.08f) return;                      /* bare heights: mostly nothing */
    static const SfxId night[] = {   /* the living woods */
        SFX_AMB_RUSTLE_0, SFX_AMB_RUSTLE_1, SFX_AMB_BRANCH_0, SFX_AMB_BRANCH_1, SFX_AMB_OWL_0, SFX_AMB_OWL_1,
        SFX_AMB_CROW_0, SFX_AMB_CREAK_0, SFX_AMB_RUSTLE_0, SFX_AMB_BRANCH_2,
    };
    static const SfxId deep[] = {    /* the old black woods: wood groans, things move, nothing sings */
        SFX_AMB_CREAK_0, SFX_AMB_CREAK_1, SFX_AMB_BRANCH_0, SFX_AMB_BRANCH_1, SFX_AMB_BRANCH_2,
        SFX_AMB_CROW_1, SFX_AMB_CREAK_1, SFX_AMB_RUSTLE_1,
    };
    SfxId id;
    if (a->night > 0.5f && frand(a) < 0.04f) id = SFX_AMB_WOLF_HOWL;
    else if (frand(a) < a->gloom) id = deep[(int)(frand(a) * (float)ARRAY_COUNT(deep)) % (int)ARRAY_COUNT(deep)];
    else id = night[(int)(frand(a) * (float)ARRAY_COUNT(night)) % (int)ARRAY_COUNT(night)];
    if (a->night < 0.5f && (id == SFX_AMB_OWL_0 || id == SFX_AMB_OWL_1)) id = SFX_AMB_CROW_0;   /* the owls sleep by day */
    float dist = CRITTER_NEAR_M + (CRITTER_FAR_M - CRITTER_NEAR_M) * frand(a);
    float gain = 1.0f / (1.0f + fmaxf(0.0f, dist - HEAR_FULL_M) / HEAR_HALF_M);
    play(a, id, gain * 1.8f, (frand(a) * 2.0f - 1.0f) * 0.85f);
}

/* The nearest altar sings to itself: a low glassy chord, louder as you come. */
static void altar_hum(Audio *a, const SimState *s, AudioScene scene, float dt)
{
    if (!a->hum_loaded) return;
    float target = 0.0f;
    if (s && scene == AUDIO_SCENE_FOREST && !s->dungeon.active) {
        const Entity *p = sim_player(s);
        Altar alt;
        if (altar_nearest(s->world_seed, p->pos.x, p->pos.z, &alt)) {
            float dx = fx_to_float(alt.x) - a->ear.x, dz = fx_to_float(alt.z) - a->ear.z;
            float d = sqrtf(dx * dx + dz * dz);
            if (d < ALTAR_HUM_M) {
                float u = clamp01((ALTAR_HUM_M - d) / (ALTAR_HUM_M - ALTAR_HUM_FULL_M));
                target = u * u;
                float pan = d > 0.01f ? (dx * a->right.x + dz * a->right.z) / d : 0.0f;
                a->hum_pan = pan * 0.6f * clamp01(d / 4.0f);
            }
        }
    }
    approach(&a->hum_level, target, 0.8f, 1.5f, dt);
    if (a->hum_level > 0.0f && !a->hum_playing) { PlayMusicStream(a->hum); a->hum_playing = true; }
    if (a->hum_level <= 0.0f && a->hum_playing) { StopMusicStream(a->hum); a->hum_playing = false; }
    if (!a->hum_playing) return;
    SetMusicVolume(a->hum, 0.35f * a->hum_level * a->effects * (1.0f - 0.9f * a->snake.hush));
    SetMusicPan(a->hum, a->hum_pan);
    UpdateMusicStream(a->hum);
}

/* How much fight is going on near the player, 0..1. */
static float threat(const SimState *s)
{
    const Entity *p = sim_player(s);
    if (p->health <= 0) return 0.0f;
    Vector3 me = to_vec(p->pos);
    float sum = 0.0f;
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || e->health <= 0 || e->ai_state == AI_IDLE) continue;
        Vector3 q = to_vec(e->pos);
        float dx = q.x - me.x, dz = q.z - me.z;
        if (dx * dx + dz * dz > COMBAT_RANGE_M * COMBAT_RANGE_M) continue;
        sum += e->mob_kind == MOB_CRYPT_LORD || e->mob_kind == MOB_WATER_SNAKE ? 3.0f : e->mob_kind == MOB_TROLL ? 1.5f : 1.0f;
    }
    return clamp01(sum / COMBAT_FULL);
}

/* ------------------------------------------------------------- music */

static void approach(float *v, float target, float up_s, float down_s, float dt)
{
    float step = dt / (target > *v ? up_s : down_s);
    *v = target > *v ? fminf(target, *v + step) : fmaxf(target, *v - step);
}

static void start_track(Audio *a, TrackId t)
{
    if (!a->track_loaded[t] || a->track_playing[t]) return;
    PlayMusicStream(a->track[t]);
    /* forest, crypt and combat share one tempo and length: join in step */
    if (t != TRACK_MENU)
        for (int o = TRACK_FOREST; o <= TRACK_COMBAT; ++o)
            if (o != (int)t && a->track_playing[o]) { SeekMusicStream(a->track[t], GetMusicTimePlayed(a->track[o])); break; }
    a->track_playing[t] = true;
}

static void stop_track(Audio *a, TrackId t)
{
    if (!a->track_playing[t]) return;
    StopMusicStream(a->track[t]);
    a->track_playing[t] = false;
}

static void update_music(Audio *a, AudioScene scene, bool paused, bool dead, float dt)
{
    float target[TRACK_COUNT] = { 0 };
    float explore = dead ? DEAD_LEVEL : paused ? PAUSED_LEVEL : 1.0f;
    switch (scene) {
    case AUDIO_SCENE_MENU:   target[TRACK_MENU] = 1.0f; break;
    case AUDIO_SCENE_FOREST: target[TRACK_FOREST] = explore; break;
    case AUDIO_SCENE_CRYPT:  target[TRACK_CRYPT] = explore; break;
    }
    if (scene != AUDIO_SCENE_MENU) target[TRACK_COMBAT] = a->combat * (paused ? PAUSED_LEVEL : 1.0f);

    for (int t = 0; t < TRACK_COUNT; ++t) {
        if (t == TRACK_COMBAT) a->level[t] = target[t];   /* already smoothed */
        else approach(&a->level[t], target[t], FADE_SCENE_S, FADE_SCENE_S, dt);
    }
    /* combat keeps running under forest or crypt, silent, so it is always in step */
    bool gameplay = a->level[TRACK_FOREST] > 0.0f || a->level[TRACK_CRYPT] > 0.0f;
    for (int t = 0; t < TRACK_COUNT; ++t) {
        bool want = t == TRACK_COMBAT ? gameplay : a->level[t] > 0.0f;
        if (want) start_track(a, (TrackId)t);
        else stop_track(a, (TrackId)t);
        if (!a->track_playing[t]) continue;
        SetMusicVolume(a->track[t], a->level[t] * a->music * (1.0f - 0.92f * a->snake.hush) * (t == TRACK_FOREST ? 1.0f - HUSH_MUSIC * a->hush : 1.0f));
        UpdateMusicStream(a->track[t]);
    }
}

void audio_update(Audio *a, const SimState *sim, AudioScene scene, bool paused, float dt)
{
    if (!a || !a->ready) return;
    dt = fminf(dt, 0.1f);
    bool dead = false;
    float danger = 0.0f;
    if (sim && scene != AUDIO_SCENE_MENU) {
        const Entity *p = sim_player(sim);
        float yaw = angle_to_radians(sim->camera_yaw);
        a->ear = to_vec(p->pos);
        a->right = (Vector3){ -cosf(yaw), 0.0f, sinf(yaw) };   /* as render.c */
        u32 ticks = a->seen_run && sim->seed == a->run_seed && sim->tick >= a->last_tick ? sim->tick - a->last_tick : 0;
        read_events(a, sim);
        if (!paused) {
            footsteps(a, sim, ticks);
            snake_voice(a, sim, dt);
            dread_voice(a, sim, dt);
            mage_voice_update(a->mage, sim, a->voice * (1.0f - 0.9f * a->snake.hush), dt);
            if (a->snake.scream_left > 0.0f) {
                approach(&a->snake.hush, 1.0f, 0.2f, 0.2f, dt);           /* the forest holds its breath */
                if ((a->snake.scream_left -= dt) <= 0.0f) {
                    TraceLog(LOG_INFO, "AUDIO: the Drowned Wyrm screams (loaded: %d)", IsSoundValid(a->sfx[SFX_SNAKE_SCREAM][0]));
                    play(a, SFX_SNAKE_SCREAM, 1.0f, 0.0f);
                    a->snake.hush = 1.0f;
                }
            } else {
                approach(&a->snake.hush, 0.0f, 2.2f, 2.2f, dt);           /* and slowly comes back */
            }
        }
        a->last_tick = sim->tick;
        dead = p->health <= 0;
        danger = threat(sim);
    } else {
        a->seen_run = false;   /* coming back to a run starts fresh */
    }
    approach(&a->combat, danger, FADE_COMBAT_IN_S, FADE_COMBAT_OUT_S, paused ? 0.0f : dt);
    if (sim && scene != AUDIO_SCENE_MENU && !paused && !dead) { ambience(a, scene, dt); critters(a, sim, dt); }
    beds_update(a, scene == AUDIO_SCENE_MENU ? NULL : sim, scene, paused, dead, dt);
    altar_hum(a, scene == AUDIO_SCENE_MENU ? NULL : sim, scene, dt);
    update_music(a, scene, paused, dead, dt);
}
