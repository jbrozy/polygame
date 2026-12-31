/* legacy_book.h - persistent collection knowledge carried between runs.
 *
 * The book is presentation/profile data only. It observes completed live
 * simulation states but never changes SimState, commands, seeds, or replays.
 * The Grimoire (ui/grimoire.h) is how the player reads it.
 */
#ifndef PG_LEGACY_BOOK_H
#define PG_LEGACY_BOOK_H

#include "../sim/sim.h"

/* Places the sim does not mark as discoveries: sites the mage stood in and
 * the glades people left in the forest (render/glades.c). */
typedef enum BookPlace {
    BOOK_PLACE_RUIN = 0,
    BOOK_PLACE_CASTLE,
    BOOK_PLACE_CRYPT,
    BOOK_PLACE_VILLAGE,
    BOOK_PLACE_TOWN,
    BOOK_PLACE_DESERTED,      /* a settlement whose people are gone */
    BOOK_PLACE_CAMP,
    BOOK_PLACE_SHRINE,
    BOOK_PLACE_STONES,
    BOOK_PLACE_GRAVES,
    BOOK_PLACE_GIBBET,
    BOOK_PLACE_CAVE,
    BOOK_PLACE_COUNT
} BookPlace;

#define BOOK_MAX_MOBS        32   /* MobKind capacity of the bestiary */
#define BOOK_MAX_SETTLEMENTS 48   /* the travel log keeps the first ones */
#define BOOK_NAME_LEN        24

typedef struct BookSettlement {
    char name[BOOK_NAME_LEN];
    u8   kind;       /* SiteKind: village or town */
    u8   deserted;
} BookSettlement;

typedef struct LegacyBook {
    u32 discoveries;
    u32 spell_runes;
    u32 genes;
    u32 weaves;
    u32 forged_shapes;
    u32 forged_elements;
    u8  highest_weave_chain;
    u8  highest_world_stage;
    u32 spells;                        /* bit per base SpellId ever known */
    u32 synergies;                     /* bit 2g: group g's bonus, 2g+1: its milestone */
    u32 places;                        /* bit per BookPlace */
    u32 mobs_seen;                     /* bit per MobKind - 1 */
    u8  mob_variants[BOOK_MAX_MOBS];   /* Corruption bits seen, by MobKind */
    u32 mob_kills[BOOK_MAX_MOBS];      /* every run together, by MobKind */
    u16 elite_affixes;                 /* EliteAffix bits met (elites.h) */
    u8  elite_ranks;                   /* EliteRank bits met */
    u32 relics;                        /* bit per RelicId held (relics.h) */
    u32 settlement_count;
    BookSettlement settlements[BOOK_MAX_SETTLEMENTS];

    /* Not saved: where observing the current run's events stopped, so a kill
     * is counted once however often the same state is observed. */
    u64 run_seed;
    u32 run_tick;
    u32 run_event_cursor;
} LegacyBook;

LegacyBook legacy_book_default(void);
LegacyBook legacy_book_load(const char *path);
bool       legacy_book_save(const LegacyBook *book, const char *path);

/* Merge knowledge visible in a live state. Safe to call every frame. */
void legacy_book_observe(LegacyBook *book, const SimState *sim);
void legacy_book_note_place(LegacyBook *book, BookPlace place);

/* True when the two books hold different knowledge (the cursor is ignored). */
bool legacy_book_differs(const LegacyBook *a, const LegacyBook *b);

int legacy_book_discovery_count(const LegacyBook *book);
int legacy_book_rune_count(const LegacyBook *book);
int legacy_book_gene_count(const LegacyBook *book);
int legacy_book_weave_count(const LegacyBook *book);
int legacy_book_shape_count(const LegacyBook *book);

#endif
