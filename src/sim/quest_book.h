/* quest_book.h - the quests and riddles of the game, read from a text file.
 *
 * Quests are data: assets/quests/quests.txt holds them, one block of plain
 * words per quest (docs/quests.md explains every word). This header is that
 * file after parsing. The rules that move quests along are in sim_quests.c
 * and know nothing about any single quest.
 *
 * There is one book for the whole process, like the spell table. It may only
 * change between runs. Everything in it that can change a run's outcome goes
 * into quest_book_hash(), which is part of the sim's state and of every
 * replay, so a replay made with other quests is refused instead of drifting.
 * Titles and texts are left out of the hash: fixing a typo breaks no replay.
 *
 * Pure text -> data: no files here (game/quest_file.c reads them).
 */
#ifndef PG_QUEST_BOOK_H
#define PG_QUEST_BOOK_H

#include "../core/base.h"

#define QUEST_MAX           64
#define QUEST_MAX_GOALS     8
#define QUEST_MAX_AFTER     3
#define QUEST_RIDDLE_MAX    64
#define QUEST_KEY_LEN       32
#define QUEST_LINE_LEN      96
#define QUEST_TEXT_LEN      320

/* What a goal asks for. Each verb has its own list of subjects. */
typedef enum QuestVerb {
    QUEST_KILL = 0,   /* subject: a MobKind, or one of QuestPrey */
    QUEST_SOLVE,      /* subject: a PuzzleKind, 0 = any */
    QUEST_VISIT,      /* subject: QuestLand; the same spot counts once in a row */
    QUEST_CLEAR,      /* subject: a WorldEncounterKind (hunting grounds), 0 = any */
    QUEST_CRAFT,      /* subject: QuestCraft */
    QUEST_EARN,       /* gold */
    QUEST_REACH,      /* subject: QuestMark; count is the value to reach */
    QUEST_TALK,       /* subject: a VillageJob, VILLAGE_ELDEST or QUEST_TALK_ANY: speak with such a villager */
    QUEST_VERB_COUNT
} QuestVerb;

#define QUEST_TALK_ANY 255u
#define QUEST_BY_NOBODY 255u   /* QuestDef.by_villager: no villager hands it out */

typedef enum QuestPrey { QUEST_PREY_ANY = 200, QUEST_PREY_ELITE, QUEST_PREY_BOSS } QuestPrey;

typedef enum QuestLand {
    QUEST_LAND_RUIN = 0, QUEST_LAND_CASTLE, QUEST_LAND_CRYPT, QUEST_LAND_VILLAGE, QUEST_LAND_TOWN,
    QUEST_LAND_MOOR, QUEST_LAND_GROVE, QUEST_LAND_WOODLAND, QUEST_LAND_THICKET,
    QUEST_LAND_BLIGHT, QUEST_LAND_HEX, QUEST_LAND_ALTAR, QUEST_LAND_CAMP, QUEST_LAND_DUNGEON,
    QUEST_LAND_COUNT
} QuestLand;

typedef enum QuestCraft { QUEST_CRAFT_SPELL = 0, QUEST_CRAFT_RUNE } QuestCraft;   /* forge one, carve one */
typedef enum QuestMark { QUEST_MARK_AGE = 0, QUEST_MARK_STAGE } QuestMark;

typedef struct QuestGoal {
    u8   verb;       /* QuestVerb */
    u8   subject;
    u16  count;      /* at least 1 */
    char text[QUEST_LINE_LEN];
    char say[QUEST_TEXT_LEN];   /* talk: what the villager tells; may be empty */
} QuestGoal;

#define QUEST_NEAR_NONE 255u

typedef struct QuestDef {
    char key[QUEST_KEY_LEN];
    char title[QUEST_LINE_LEN];
    char from[QUEST_LINE_LEN];     /* who asks; may be empty */
    char text[QUEST_TEXT_LEN];
    char done[QUEST_TEXT_LEN];     /* said at the end */
    /* it starts once all of these hold */
    u8   after[QUEST_MAX_AFTER];   /* indices of quests to finish first */
    u8   after_count;
    u8   min_age, min_stage;       /* 0 = no matter */
    u8   near_puzzle;              /* PuzzleKind, 0 = any, QUEST_NEAR_NONE = no matter */
    u8   by_hand;                  /* an NPC hands it out; the rest says from when on */
    u8   by_villager;              /* a villager of this trade (or VILLAGE_ELDEST) hands it out, QUEST_BY_NOBODY: none */
    /* steps, one after the other */
    u8   goal_count;
    QuestGoal goals[QUEST_MAX_GOALS];
    /* and what it pays */
    u32  gold;
    u8   items, item_rarity;       /* item_rarity: Rarity, the least they are */
    u8   runes, relics;
} QuestDef;

typedef struct QuestRiddle {
    char text[QUEST_TEXT_LEN];
    char answer[4][QUEST_LINE_LEN];   /* [0] is right, the rest are wrong */
} QuestRiddle;

typedef struct QuestBook {
    u32 quest_count, riddle_count;    /* there is always at least one riddle */
    u64 hash;
    QuestDef quests[QUEST_MAX];
    QuestRiddle riddles[QUEST_RIDDLE_MAX];
} QuestBook;

/* The current book. Before anything is loaded: no quests, one riddle. */
const QuestBook *quest_book(void);
int quest_book_find(const char *key);     /* index of a quest by its short name, -1 if there is none */

/* Reads a book from text and makes it the current one. On a mistake the
 * current book stays, and `error` says which line and what is wrong. */
bool quest_book_parse(const char *text, char *error, u32 error_size);
void quest_book_clear(void);

#endif
