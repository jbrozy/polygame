/* input.h - the only thing that flows from the player into the simulation.
 *
 * One SimInput is consumed per tick. It is already quantised to integers, so
 * a recorded stream of SimInputs replays the run exactly. The platform layer
 * builds it from keyboard, mouse or gamepad; the sim never sees devices.
 */
#ifndef PG_INPUT_H
#define PG_INPUT_H

#include "../core/base.h"

typedef enum InputButton {
    BUTTON_DASH     = 1u << 0,
    BUTTON_PRIMARY  = 1u << 1,  /* spell slot 1 (left mouse)  */
    BUTTON_SECONDARY= 1u << 2,  /* spell slot 2 (right mouse) */
    BUTTON_INTERACT = 1u << 3,
    BUTTON_SPELL_3  = 1u << 4,  /* spell slots 3-5 (keys 1, 2, 3) */
    BUTTON_SPELL_4  = 1u << 5,
    BUTTON_SPELL_5  = 1u << 6,
    BUTTON_SHOULDER = 1u << 7,  /* swap the camera to the other shoulder */
    BUTTON_SPRINT   = 1u << 8,  /* hold Shift for fast walk / sprint */
    BUTTON_JUMP     = 1u << 9,  /* Space to jump */
} InputButton;

/* Discrete actions from menus. At most one per tick; recorded like any input,
 * so equipping gear mid-run replays exactly. */
typedef enum SimCommand {
    CMD_NONE = 0,
    CMD_EQUIP,          /* arg: bag index -> swaps into its slot; an accessory goes to a free place */
    CMD_UNEQUIP,        /* arg: ItemSlot, or ITEM_SLOT_COUNT + accessory place -> first free bag space */
    CMD_DISCARD,        /* arg: bag index                             */
    CMD_SOCKET_RUNE,    /* arg: (socket << 4) | RuneId                */
    CMD_UNSOCKET_RUNE,  /* arg: socket                                */
    CMD_ALTAR_SPELL,    /* arg: loadout slot the altar works on       */
    CMD_ALTAR_INSCRIBE, /* arg: (circle slot << 4) | pouch index: fit a piece as it is */
    CMD_DISCARD_SPELL_RUNE, /* arg: pouch index                        */
    CMD_CHOOSE_PERK,    /* arg: choice index 0..2                      */
    CMD_CAMP_UPGRADE,   /* arg: CampUpgrade                            */
    CMD_FORGE_SPELL,    /* arg: SpellShape                             */
    CMD_AETHRAN_CAST,   /* source: deterministic AETHRAN construction   */
    CMD_ALTAR_INSCRIBE_FLIPPED, /* arg as CMD_ALTAR_INSCRIBE: fit it mirrored */
    CMD_ALTAR_REMOVE,   /* arg: circle slot -> the piece goes back to the pouch */
    CMD_DEBUG,          /* debug runs only: arg = (DebugOp << 5) | param */
    CMD_ALTAR_LEARN,    /* arg: SpellId -> into the altar's slot (slots trade if it is in another) */
    CMD_LOOT_FILTER,    /* arg: loot_filter_make bits (items.h) */
    CMD_CAMP_NPC,       /* arg: cmd_npc_arg(NpcOp, param), camp_npc.h: a settler's service */
    CMD_VILLAGER,       /* arg: cmd_villager_arg(VillageOp, villager), village.h */
    CMD_ERRAND,         /* arg: cmd_villager_arg(ErrandOp, villager), village.h */
    CMD_CRAFT,          /* arg: recipe (crafting.h), at a workbench */
    CMD_BUY_MATERIAL,   /* arg: cmd_material_arg(material, count), at a settlement's market */
    CMD_SELL_MATERIAL,  /* the same, the other way */
    CMD_CHOOSE_SPELL,   /* arg: choice index 0..2, spell_pages.h */
} SimCommand;

/* CMD_DEBUG operations. Ignored unless the run is a debug run. */
typedef enum DebugOp {
    DEBUG_OP_POUCH = 0,  /* param: rarity (bits 0-1) | page (bit 2) | power step (bits 3-4) */
    DEBUG_OP_CLEAR = 1,  /* empty the circle of the altar's spell */
    DEBUG_OP_FILL  = 2,  /* param: random (bit 0) | rarity (bits 1-2) | power step (bits 3-4) */
    DEBUG_OP_SPAWN = 3,  /* param: a boss MobKind -> set down near the mage; MOB_NONE: every boss goes */
    DEBUG_OP_ELITE = 4,  /* param: EliteAffix forced on an elite pack, or 31 for rolled ones */
    DEBUG_OP_STAGE = 5,  /* param: world stage 0..6 -> set it and move the lair (ladder.h) */
    DEBUG_OP_INVINCIBLE = 6,  /* param: 1 nothing hurts the mage, 0 back to normal */
} DebugOp;

#define DEBUG_POUCH_PAGES 2
#define DEBUG_POWER_STEPS 4
static const u16 DEBUG_POWER[DEBUG_POWER_STEPS] = { 100, 125, 160, 250 };

#define AETHRAN_SOURCE_MAX 128u

static inline u8 cmd_socket_arg(u32 socket, u32 rune) { return (u8)((socket << 4) | (rune & 0xF)); }
static inline u8 cmd_inscribe_arg(u32 circle_slot, u32 pouch) { return (u8)((circle_slot << 4) | (pouch & 15u)); }
static inline u8 cmd_debug_arg(u32 op, u32 param) { return (u8)((op << 5) | (param & 31u)); }

typedef struct SimInput {
    i8  move_x;      /* -127..127, strafe right is positive          */
    i8  move_z;      /* -127..127, forward is positive               */
    i16 yaw_delta;   /* camera turn this tick, in binary angle units */
    i16 pitch_delta; /* camera tilt this tick, up is positive        */
    u16 buttons;     /* InputButton bits held this tick              */
    u8  command;     /* SimCommand */
    u8  command_arg;
    char aethran_source[AETHRAN_SOURCE_MAX];
} SimInput;

#define SIM_INPUT_AXIS_MAX 127

static inline bool input_held(const SimInput *in, InputButton b) { return (in->buttons & b) != 0; }

#endif
