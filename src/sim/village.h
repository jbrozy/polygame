/* village.h - villages and towns whose people live their own lives.
 *
 * Every settlement that is not deserted has inhabitants: about twenty in a
 * village, twice that in a town. They wake when a mage comes near and doze
 * when all are gone; what happened meanwhile is told in short when somebody
 * returns (pass_time). The last few settlements are remembered with all their
 * feelings, older ones start afresh with the same people.
 *
 * Nobody scripts them, but they keep a day. A bell rings the hours (the
 * forest is always dark, the bell is what they go by): they get up, eat,
 * work until noon and again until evening, then go to the tavern, to the
 * chapel, to their friends or home, and to bed. The watch walks its round
 * from gate to gate, half of it by night. Work is done in steps: the farmer
 * hoes and carries the sack to the store, the woodcutter brings his logs to
 * the carpenter, the washer fetches water for the houses and the innkeeper
 * brings a mug to whoever sits in the tavern. What they bring fills the
 * market, and they live from what they sell there (economy.h): a household
 * buys its grain, its firewood, its cloth, a plank for the roof and a new
 * tool when the old one breaks, and goes hungry when it cannot pay.
 *
 * Each of them is somebody: a home, a trade, a character, where they come
 * from, a habit that shapes their day (the drinker, the pious, the early
 * riser, the gossip) and a wish. Two who love each other marry, and the whole
 * village comes to the feast; somebody who wants away, or who has quarrelled
 * with too many, packs a bundle one evening and leaves by the gate.
 *
 * Company is where the stories come from. Two people meet, and how the talk
 * goes depends on what they think of each other, how alike they are, their
 * temper and whether there is enough to eat. It ends in a little more liking
 * or in a quarrel, both remember it, and next time they choose whom to look
 * for, and whom to avoid, by it.
 *
 * They notice the mages: who drove the monsters off, who casts spells among
 * their children, who walks into their house at night. What a mage does in
 * one settlement is told in the next (renown). And they ask for help:
 * errands that come out of who they are and where they live, a letter to a
 * neighbouring town, a son who went to the ruin and did not come back, wolves
 * at the fence, an old quarrel to settle. Some leave the mage a choice. They
 * do not talk to the mage: what they want is pinned to the notice board by
 * the well, with the market's prices, and so are their answers.
 *
 * Villagers are not entities: they cannot be hurt, they block nobody, and
 * nothing in the fight depends on them. Monsters scare them into their
 * houses.
 *
 * Everything here is sim state and follows the sim's rules (sim.h). Names,
 * words and gestures are presentation (ui/village_ui.c, render/
 * villager_render.c). Any change here changes outcomes: bump SIM_VERSION.
 */
#ifndef PG_VILLAGE_H
#define PG_VILLAGE_H

#include "../core/base.h"
#include "../core/fixed.h"
#include "../core/hash.h"
#include "../core/rng.h"
#include "../world/village_plan.h"
#include "economy.h"

#define VILLAGE_MAX_PEOPLE 48                  /* at most 64: cmd_villager_arg */
#define VILLAGE_SLOTS      8                   /* settlements remembered at a time */
#define VILLAGE_NAMES      48u                 /* `name % VILLAGE_NAMES` is unique in the settlement for each sex */
#define VILLAGE_WAKE       FX_INT(90)          /* a mage this close to its edge wakes a settlement */
#define VILLAGE_DOZE       FX_INT(130)         /* and further off than this lets it doze again */
#define VILLAGE_NOBODY     0xFFu
#define VILLAGE_REACH      FX_RATIO(25, 10)    /* the notice board to the mage: close enough to read */
#define VILLAGE_LEAVE      FX_RATIO(42, 10)    /* further off the reading is over */
#define VILLAGE_BOARD      0xFEu               /* VillageState.speaks_with: reads the notice board */
#define VILLAGE_FOE        (-30)               /* liking: from here on they avoid each other */
#define VILLAGE_FRIEND     35                  /* liking: from here on they are friends */
#define VILLAGE_ELDEST     254u                /* quests: whoever is the oldest of a settlement */

/* The villages' day: six minutes, 24 hours of 15 seconds. A run begins in
 * the morning. */
#define VILLAGE_DAY_TICKS  (6u * 60u * 60u)
#define VILLAGE_HOUR_TICKS (VILLAGE_DAY_TICKS / 24u)
#define VILLAGE_DAWN       7u
static inline u32 village_hour(u32 tick) { return (tick / VILLAGE_HOUR_TICKS + VILLAGE_DAWN) % 24u; }
static inline u32 village_day(u32 tick)  { return (tick / VILLAGE_HOUR_TICKS + VILLAGE_DAWN) / 24u; }

typedef enum VillageJob {
    JOB_CHILD = 0, JOB_FARMER, JOB_CARPENTER, JOB_WOODCUTTER, JOB_HERBALIST,
    JOB_WATCH, JOB_PRIEST, JOB_WASHER, JOB_ELDER,
    JOB_SMITH, JOB_INNKEEPER, JOB_LIBRARIAN, JOB_MERCHANT, JOB_WEAVER,
    JOB_COUNT
} VillageJob;

typedef enum VillageNeed { NEED_FOOD = 0, NEED_SLEEP, NEED_WORK, NEED_COMPANY, NEED_COUNT } VillageNeed;
#define VILLAGE_NEED_MAX 1000

typedef enum VillageTrait { TRAIT_TEMPER = 0, TRAIT_WARMTH, TRAIT_DILIGENCE, TRAIT_COURAGE, TRAIT_COUNT } VillageTrait;

typedef enum VillageDeed {
    DEED_NONE = 0,     /* makes up their mind */
    DEED_EAT,          /* at the table at home, or by the fire */
    DEED_SLEEP,        /* in their own bed */
    DEED_WORK,         /* at their trade's place */
    DEED_STROLL,       /* children play, everyone else takes the air */
    DEED_TALK,         /* with `with`: whoever is there first waits */
    DEED_HIDE,         /* beside their bed, monsters are about */
    DEED_CARRY,        /* takes `carry` to the place: the store, the carpenter, a guest */
    DEED_PRAY,         /* at the altar */
    DEED_DRINK,        /* at a table in the tavern */
    DEED_FEAST,        /* a wedding: everybody gathers */
    DEED_LEAVE,        /* to the gate, with a bundle, for good */
    DEED_BUY,          /* at the market, the anvil, the yard: `trade`, then carries it home */
    DEED_COUNT
} VillageDeed;

/* Chosen once and kept until reached, so that nobody dithers between two. */
typedef enum VillageWay { WAY_NONE = 0, WAY_CORNER, WAY_GOAL, WAY_DOOR } VillageWay;

/* What they have in their hands. */
typedef enum Carry {
    CARRY_NONE = 0, CARRY_GRAIN, CARRY_WOOD, CARRY_HERBS, CARRY_WATER, CARRY_MUG, CARRY_PLANKS, CARRY_BUNDLE,
    CARRY_CLOTH, CARRY_TOOLS,
    CARRY_COUNT
} Carry;

/* A habit that shapes their day. */
typedef enum Quirk {
    QUIRK_DRINKER = 0, QUIRK_PIOUS, QUIRK_GOSSIP, QUIRK_EARLY, QUIRK_OWL, QUIRK_LAZY,
    QUIRK_SUPERSTITIOUS, QUIRK_MISER, QUIRK_SINGER, QUIRK_FEARLESS, QUIRK_GRIEVING, QUIRK_CURIOUS,
    QUIRK_COUNT
} Quirk;

/* Where they come from. */
typedef enum Origin {
    ORIGIN_BORN = 0, ORIGIN_BORDER, ORIGIN_SOLDIER, ORIGIN_TOWN, ORIGIN_RUNAWAY, ORIGIN_WIDOW,
    ORIGIN_FOUNDLING, ORIGIN_PILGRIM,
    ORIGIN_COUNT
} Origin;

/* What they want most. */
typedef enum Wish {
    WISH_NONE = 0,
    WISH_LOVE,         /* wish_who: the one they would marry */
    WISH_LOST,         /* somebody of theirs went into the woods */
    WISH_SAFE,         /* the monsters gone from the fences */
    WISH_WORD,         /* a word with somebody in the next town */
    WISH_PEACE,        /* an end to their quarrel */
    WISH_AWAY,         /* to see the world, or just to be gone */
    WISH_RICH,
    WISH_LETTERS,      /* to read */
    WISH_COUNT
} Wish;

/* What they called out at bark_tick, for all to hear. */
typedef enum Bark {
    BARK_NONE = 0,
    BARK_SPELL,        /* a mage cast a spell among them */
    BARK_INTRUDER,     /* a mage in their house at night */
    BARK_VISITOR,      /* by day: what can I do for you? */
    BARK_THANKS,       /* the monsters are gone, and they saw who did it */
    BARK_WEDDING,
    BARK_FAREWELL,     /* leaves for good */
    BARK_SERVED,       /* a mug, at last */
    BARK_COUNT
} Bark;

typedef enum NewsKind { NEWS_NONE = 0, NEWS_WEDDING, NEWS_LEFT, NEWS_HELPED, NEWS_TRADE, NEWS_COUNT } NewsKind;

typedef struct VillageNews {
    u8  kind;          /* NewsKind */
    u8  a, b;          /* villagers, or VILLAGE_NOBODY; NEWS_TRADE: b is the Good */
    u32 tick;
    i32 cell_x, cell_z;   /* NEWS_TRADE: the other settlement */
} VillageNews;

/* What a trade was, for the words over their heads; and why they carry something. */
typedef enum Deal {
    DEAL_NONE = 0,
    DEAL_SELL,         /* carrying: to the market */
    DEAL_HOME,         /* carrying: bought, on the way home */
    DEAL_BOUGHT,       /* said: so many, please */
    DEAL_PRICE,        /* said, by whoever sells there: that makes so much */
    DEAL_DEAR,         /* said: they could not pay */
    DEAL_GONE,         /* said: sold out */
    DEAL_SOLD,         /* said: brought it in, got so much */
    DEAL_WAGE,         /* said: the chest paid, or could not */
    DEAL_COUNT
} Deal;

#define VILLAGE_NEWS 4

typedef enum TalkTone { TALK_PLAIN = 0, TALK_WARM, TALK_QUARREL, TALK_PEACE } TalkTone;

typedef enum MemoryKind {
    MEMORY_NONE = 0,
    MEMORY_WARM,       /* a good talk with `who` */
    MEMORY_QUARREL,    /* fell out with `who` */
    MEMORY_PEACE,      /* made up with `who` */
    MEMORY_FRIGHT,     /* hid from monsters */
    MEMORY_RESCUE,     /* a mage drove them off */
    MEMORY_GIFT,       /* a mage gave gold */
    MEMORY_HUNGER,     /* went home to an empty larder */
    MEMORY_WEDDING,    /* married `who` */
    MEMORY_INTRUDER,   /* a mage in the house at night */
    MEMORY_SPELL,      /* a mage cast spells in the village */
    MEMORY_HELPED,     /* a mage did what they asked */
    MEMORY_LEFT,       /* `who` left the village */
    MEMORY_KIND_COUNT
} MemoryKind;

typedef struct VillageMemory {
    u8  kind;          /* MemoryKind */
    u8  who;           /* a villager, or VILLAGE_NOBODY */
    u32 tick;
} VillageMemory;

#define VILLAGE_MEMORIES 4

typedef struct Villager {
    u8    home;                /* a house of the plan */
    u8    job;                 /* VillageJob */
    u8    female;
    u8    name;                /* a pick from the name list (ui/village_ui.c) */
    u8    look;                /* a pick of hair, hat and cloth (render) */
    u8    age_at_start;        /* years when the run began */
    u8    bed;                 /* a place of the plan, their own */
    u8    partner, parent;     /* villagers, or VILLAGE_NOBODY; the other parent is the parent's partner */
    u8    trait[TRAIT_COUNT];  /* 0..255 */
    u8    quirk, origin, wish;  /* Quirk, Origin, Wish */
    u8    wish_who;            /* whom the wish is about, or VILLAGE_NOBODY */
    u8    gone;                /* 1: has left the settlement for good */
    i16   need[NEED_COUNT];    /* 0..VILLAGE_NEED_MAX */

    u8    deed;                /* VillageDeed */
    u8    place;               /* of the plan, where the deed is done */
    u8    there;               /* 1: has arrived */
    u8    with;                /* DEED_TALK: the other one */
    u8    tone;                /* DEED_TALK: TalkTone, decided when both are there */
    u8    held;                /* 1: a mage is speaking with them */
    u8    carry;               /* Carry */
    u8    round;               /* the watch: the gate of their round; the washer: the house to bring water to */
    u8    bark;                /* Bark, called out at bark_tick */
    u32   bark_tick;
    u32   asked_day;           /* village_day + 1 of the last errand they gave, 0: none yet */
    u32   until_tick;          /* the deed ends; while walking: gives up */

    fx    x, y, z;             /* y counts only in a building: in the open they stand on the ground */
    Angle yaw;
    u8    room;                /* the place whose route they are on, or VILLAGE_NOBODY: in the open */
    u16   step;                /* the next point of that route on the way in */
    u8    walking;             /* moved this tick */
    u8    way;                 /* VillageWay: what way_x, way_z are */
    fx    way_x, way_z;        /* walks straight to here */

    i8    regard;              /* what they think of the mages, -100..100 */
    u32   next_gift_tick;      /* favours count once in a while only */
    u32   next_peace_tick;
    VillageMemory memory[VILLAGE_MEMORIES];   /* the newest first */

    /* the household's books are kept by its head (village_household): money,
     * meals at home and how many days the wood, the cloth, the roof and the
     * herbs last; a worker's tool is their own */
    i32   purse;               /* Heller */
    u8    pantry;              /* meals */
    u8    fuel, cloth, roof, cure;
    u8    tool;                /* uses left */
    u8    trade;               /* Good bought or brought, or GOOD_NONE */
    u8    deal, deal_n;        /* Deal while carrying, and how many */
    u8    said, said_n;        /* Deal, said at said_tick */
    i16   said_price;
    u32   said_tick;
} Villager;

typedef struct VillageState {
    Site     site;             /* kind SITE_NONE: an empty slot */
    u8       awake;
    u32      dozing_since;     /* while not awake */
    Rng      rng;
    u32      count;
    Market   market;           /* economy.h */
    u8       wild;             /* 0..100: how dangerous the woods round about are; gatherers stay out */
    u32      fright_tick;      /* the last time monsters were seen */
    u32      quarrels, warm_talks, peaces;                      /* this run */
    u32      weddings, departures;
    u8       hour;             /* the bell last rung, 24: not yet */
    u8       feast_place, bride, groom;                         /* while feast_until lies ahead */
    u32      feast_until;
    u32      scold_tick;       /* the last time a mage was told off here */
    VillageNews news[VILLAGE_NEWS];                             /* the newest first */
    u8       speaks_with[4];   /* per seat: VILLAGE_BOARD, or VILLAGE_NOBODY */
    Villager who[VILLAGE_MAX_PEOPLE];
    i8       likes[VILLAGE_MAX_PEOPLE][VILLAGE_MAX_PEOPLE];     /* [a][b]: what a thinks of b, -100..100 */
} VillageState;

/* ---------------------------------------------------------------- renown
 *
 * What the people of a settlement think of the mages, from what they saw and
 * heard: villagers who meet a mage for the first time start from it. Kept for
 * more settlements than are remembered whole. Half of all a settlement learns
 * is told in every other one (fame). */
#define VILLAGE_RENOWNS 16

typedef struct Renown { i32 cell_x, cell_z; i16 value; u8 used; } Renown;

/* --------------------------------------------------------------- errands */

typedef enum ErrandKind {
    ERRAND_NONE = 0,
    ERRAND_HUNT,       /* slay `wanted` monsters near the settlement */
    ERRAND_LETTER,     /* to the watch of the settlement in to_x, to_z; secret: Letter */
    ERRAND_LOST,       /* `about` (Kin) of the giver went to the site in to_x, to_z; secret: Found */
    ERRAND_PEACE,      /* tell `about`, a villager of the giver's settlement, that they want to make up */
    ERRAND_GROUND,     /* clear the hunting ground in encounter cell to_x, to_z */
    ERRAND_KIND_COUNT
} ErrandKind;

typedef enum ErrandStep { ERRAND_AWAY = 0, ERRAND_BACK, ERRAND_DONE, ERRAND_FAILED } ErrandStep;
typedef enum Letter { LETTER_NEWS = 0, LETTER_DEBT, LETTER_LOVE, LETTER_COUNT } Letter;
typedef enum Found { FOUND_DEAD = 0, FOUND_HERMIT, FOUND_HAT, FOUND_COUNT } Found;
typedef enum Kin { KIN_CHILD = 0, KIN_SIBLING, KIN_PARTNER, KIN_COUNT } Kin;

/* How it ended, for the words: ERRAND_OUTCOME_* */
typedef enum ErrandOutcome {
    ERRAND_OUTCOME_NONE = 0,
    ERRAND_OUTCOME_KIND,       /* peace: talked round */
    ERRAND_OUTCOME_THREAT,     /* peace: frightened into it */
    ERRAND_OUTCOME_REFUSED,    /* peace: would not hear of it */
    ERRAND_OUTCOME_TRUTH,      /* lost: told how it was */
    ERRAND_OUTCOME_KEPT,       /* lost: kept what was found and said nothing */
} ErrandOutcome;

typedef struct Errand {
    u8  kind;          /* ErrandKind, ERRAND_NONE: a free entry */
    u8  step;          /* ErrandStep */
    u8  giver;         /* in the settlement of cell_x, cell_z */
    u8  giver_name, giver_female;   /* to name them when nobody remembers the settlement */
    u8  about;         /* see ErrandKind */
    u8  about_name, about_female;
    u8  secret;        /* see ErrandKind */
    u8  outcome;       /* ErrandOutcome */
    u16 count, wanted;
    i32 cell_x, cell_z;
    fx  home_x, home_z;   /* the giver's settlement */
    i32 to_x, to_z;
    fx  at_x, at_z;       /* where the work lies */
    u32 gold;
    u32 tick;          /* when it was given */
} Errand;

#define VILLAGE_ERRANDS 6

typedef struct Villages {
    VillageState slot[VILLAGE_SLOTS];
    Renown       renown[VILLAGE_RENOWNS];
    i16          fame;                    /* told everywhere */
    Errand       errand[VILLAGE_ERRANDS];
    u32          errands_done;
} Villages;

/* What a CMD_VILLAGER asks for: arg = (VillageOp << 6) | villager, of the
 * settlement the mage is in (village_here). */
typedef enum VillageOp {
    VILLAGE_OP_BOARD = 0,      /* the mage reads the notice board */
    VILLAGE_OP_LEAVE,          /* and is done with it */
    VILLAGE_OP_READ,           /* reads the note of villager `who` (quests: goal talk) */
    VILLAGE_OP_COUNT
} VillageOp;

static inline u8 cmd_villager_arg(u32 op, u32 villager) { return (u8)((op << 6) | (villager & 63u)); }

/* What a CMD_ERRAND asks for, with cmd_villager_arg; only at the notice board. */
typedef enum ErrandOp {
    ERRAND_OP_TAKE = 0,        /* take on what they ask (village_errand_offer) */
    ERRAND_OP_SETTLE,          /* do the part they have in an errand: deliver, plead, report */
    ERRAND_OP_OTHER,           /* the other way: threaten instead of plead, keep what was found */
    ERRAND_OP_STORY,           /* take on the quest of the book they have to tell (sim_quest_offered_by) */
    ERRAND_OP_COUNT
} ErrandOp;

/* What a villager has to do with an errand now. */
typedef enum ErrandRole {
    ERRAND_ROLE_NONE = 0,
    ERRAND_ROLE_WAITING,       /* gave it, it is not done yet */
    ERRAND_ROLE_REPORT,        /* gave it, it is done: tell them */
    ERRAND_ROLE_RECIPIENT,     /* the letter is for them */
    ERRAND_ROLE_FOE,           /* the one the giver wants to make up with */
} ErrandRole;

struct SimState;

void village_init(struct SimState *sim);
void village_update(struct SimState *sim, u32 first_event);   /* once per tick; reads this tick's events */
bool village_command(struct SimState *sim, u32 arg);          /* for the active seat */
void village_hash(Hasher *h, const Villages *all);

/* The settlement the active mage is in or just outside of, or NULL. */
const VillageState *village_here(const struct SimState *sim);

static inline bool village_lives(const VillageState *v) { return v->site.kind != SITE_NONE; }

/* In a house or on a field, not in the open. */
static inline bool villager_inside(const Villager *p) { return p->room != VILLAGE_NOBODY; }
/* Where their feet are. */
Vec3fx villager_at(const struct SimState *sim, const Villager *p);

/* The notice board of a settlement: beside the well, else on the green. */
void village_board_at(const struct SimState *sim, const VillageState *v, fx *x, fx *z, Angle *yaw);
/* The active mage could read the notice board of village_here now. */
bool village_board_in_reach(const struct SimState *sim);
/* The active mage is reading it. */
bool village_reads_board(const struct SimState *sim);

/* The mage at the market of village_here: a unit's price to a buyer, the
 * stock, -1 without a market. Buying takes sim->player.gold (UINT32_MAX:
 * endless), selling pays from the common chest, as much as is in it; both
 * book only the market and the gold, false when nothing came of it.
 * Whoever calls them books the mage's own bag. */
i32  village_market_price(const struct SimState *sim, Good g);
i32  village_market_stock(const struct SimState *sim, Good g);
bool village_market_buy(struct SimState *sim, Good g, i32 n);
bool village_market_sell(struct SimState *sim, Good g, i32 n);
/* The active mage stands within `reach` of a place of that kind
 * (PLACE_ANVIL: the forge) of village_here. */
bool village_mage_at(const struct SimState *sim, PlaceKind kind, fx reach);

/* Whose books a villager's household is kept in: a child's parents, the
 * first of a couple, or themselves. */
u32  village_household(const VillageState *v, u32 who);

u32  villager_age(const struct SimState *sim, const Villager *p);
/* Whom they like best or least, or -1 if there is nobody they feel for. */
int  village_friend_of(const VillageState *v, u32 who);
int  village_foe_of(const VillageState *v, u32 who);
bool village_related(const VillageState *v, u32 a, u32 b);    /* partners, parent and child, siblings */
bool village_is_eldest(const VillageState *v, u32 who);

/* Renown of a settlement as its people would greet a mage, -100..100. */
i32  village_renown(const Villages *all, i32 cell_x, i32 cell_z);

/* What a villager of village_here would ask a mage to do, false: nothing. */
bool village_errand_offer(const struct SimState *sim, u32 who, Errand *out);
/* The errand a villager of village_here plays a part in, or -1. */
int  village_errand_role(const struct SimState *sim, u32 who, ErrandRole *role);
bool village_errand_command(struct SimState *sim, u32 arg);
/* The settlement an errand is about and the cell of its giver: settled,
 * or NULL when nobody there is remembered. */
const VillageState *village_of_cell(const struct SimState *sim, i32 cell_x, i32 cell_z);
/* Where a mage should go for it next. */
void village_errand_goal(const Errand *e, fx *x, fx *z);

#endif
