/* camp_npc.h - the people who settle at the spawn camp as the run goes on.
 *
 * Three wanderers come to the camp, each when the mage has earned it, and
 * each offers a service:
 *
 *   Grete, the pedlar      arrives after the first elite or hunting ground
 *                          (or 30 kills); sells a small stock of gear and
 *                          buys what the mage does not need. She restocks
 *                          every few minutes and after every boss.
 *   Bertolt, the runesmith arrives after the first Crypt Lord falls;
 *                          refines a spell rune to the next rarity, or
 *                          reforges it into another kind of rune.
 *   Brother Anselm         arrives with the first spell page or the first
 *                          dungeon; puts his seal on a bounty: half again
 *                          its gold and a fresh deadline, or a new bounty
 *                          at once when none is running. He also hands out
 *                          the quests marked 'start npc' (quest_book.h).
 *
 * Everything here is sim state and follows the sim's rules (sim.h): where
 * they stand, their stock and their prices come from the seed and from what
 * the mage did, never from the clock. Any change here changes outcomes:
 * bump SIM_VERSION. Names and dialogue are presentation (ui/npc_ui.c).
 */
#ifndef PG_CAMP_NPC_H
#define PG_CAMP_NPC_H

#include "../core/base.h"
#include "../core/fixed.h"
#include "../core/hash.h"
#include "items.h"

typedef enum CampNpc {
    NPC_PEDLAR = 0,
    NPC_RUNESMITH,
    NPC_CHRONICLER,
    NPC_COUNT
} CampNpc;

/* What a CMD_CAMP_NPC asks for: arg = (NpcOp << 5) | param. */
typedef enum NpcOp {
    NPC_OP_BUY = 0,    /* param: stock slot             */
    NPC_OP_SELL,       /* param: bag index              */
    NPC_OP_REFINE,     /* param: rune pouch index       */
    NPC_OP_REFORGE,    /* param: rune pouch index       */
    NPC_OP_CONTRACT,   /* param: unused                 */
    NPC_OP_QUEST,      /* param: unused; takes the quest on offer (sim_quest_offered) */
    NPC_OP_COUNT
} NpcOp;

static inline u8 cmd_npc_arg(u32 op, u32 param) { return (u8)((op << 5) | (param & 31u)); }

#define CAMP_STOCK_SIZE       4
#define CAMP_NPC_REACH        FX_RATIO(27, 10)   /* centre to mage: close enough to talk */
#define CAMP_RESTOCK_TICKS    (60u * 60u * 4u)   /* the pedlar's cart comes round again */
#define CAMP_CONTRACT_BONUS   50u                /* percent more gold for a contracted bounty */

/* Where a settler stands: a pure function of the seed (camp_npc_spots), kept
 * in the state as a cache. Not hashed. */
typedef struct CampSpot {
    fx    x, z;
    Angle yaw;     /* faces the middle of the camp */
} CampSpot;

enum { CAMP_SPOT_BENCH = NPC_COUNT, CAMP_SPOT_COUNT };   /* after the settlers' own: the workbench (crafting.h) */

typedef struct CampState {
    u8   arrived;          /* bit per CampNpc */
    u8   stock_sold;       /* bit per stock slot already bought */
    u8   contract_bonus;   /* percent extra gold on the running bounty */
    u8   bosses_seen;      /* bosses felled at the last restock */
    u16  restocks;         /* how often the pedlar has filled her cart */
    u16  smith_works;      /* runes refined or reforged: each costs more than the last */
    u32  next_restock_tick;
    Item stock[CAMP_STOCK_SIZE];
    CampSpot spot[CAMP_SPOT_COUNT];
} CampState;

struct SimState;

void camp_npc_init(struct SimState *sim);     /* after the dummies are placed */
void camp_npc_update(struct SimState *sim);   /* once per tick: arrivals, restocks */
bool camp_npc_command(struct SimState *sim, u32 arg);
void camp_npc_hash(Hasher *h, const CampState *camp);

/* The settler within reach of the mage, or -1. Only those who have arrived. */
int  camp_npc_in_reach(const struct SimState *sim);
bool camp_npc_arrived(const struct SimState *sim, CampNpc npc);

/* Prices in gold. UINT32_MAX: not possible (a violet rune cannot be refined). */
u32  camp_buy_price(const Item *item);
u32  camp_sell_price(const Item *item);
u32  camp_refine_cost(const struct SimState *sim, u32 pouch_index);
u32  camp_reforge_cost(const struct SimState *sim, u32 pouch_index);
/* Can Anselm seal a bounty now: one seal per bounty. */
bool camp_contract_available(const struct SimState *sim);

#endif
