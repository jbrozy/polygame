/* grimoire.h - the Grimoire of discoveries: the legacy book, read.
 *
 * Eight chapters (spells, runes, relics, synergies, bestiary, bosses,
 * places, settlements) list everything the mage can find. An entry not yet found
 * shows its hint; a found one its record, and a tooltip with the details.
 * Each chapter and the whole book show how much is known.
 *
 * Presentation only, like the book it reads: nothing here touches SimState,
 * so it has no effect on replays or SIM_VERSION.
 */
#ifndef PG_GRIMOIRE_H
#define PG_GRIMOIRE_H

#include "../platform/legacy_book.h"
#include "ui_art.h"

typedef enum GrimoireChapter {
    GRIMOIRE_SPELLS = 0,
    GRIMOIRE_RUNES,
    GRIMOIRE_RELICS,
    GRIMOIRE_SYNERGIES,
    GRIMOIRE_BESTIARY,
    GRIMOIRE_BOSSES,
    GRIMOIRE_PLACES,
    GRIMOIRE_SETTLEMENTS,
    GRIMOIRE_CHAPTER_COUNT
} GrimoireChapter;

typedef struct GrimoireProgress { int done, total; } GrimoireProgress;

GrimoireProgress grimoire_progress(const LegacyBook *book, GrimoireChapter chapter);
GrimoireProgress grimoire_total(const LegacyBook *book);

/* Key presses the menu read this frame. */
typedef struct GrimoireKeys { bool back, left, right; } GrimoireKeys;

/* Draws the open book on the 640x360 menu canvas. Returns true when the
 * player closes it (Back or Esc). */
bool grimoire_draw(const UiArt *art, const LegacyBook *book, GrimoireKeys keys);

/* During a live run: folds the state into the book, notes the glades the
 * mage walks through and queues a toast for every new entry. Returns true
 * when the book learned something worth saving. */
bool grimoire_observe(LegacyBook *book, const SimState *sim);

/* The "New in the Grimoire" toasts, over the HUD. */
void grimoire_draw_toasts(const UiArt *art);

#endif
