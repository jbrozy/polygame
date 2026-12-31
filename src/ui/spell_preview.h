/* spell_preview.h - the scrying mirror beside the spell circle.
 *
 * Plays what a spell would do, built from its parts: the form gives the
 * motion (bolt, cone, strike, minion, burst), the element the colour and the
 * particles, every rune its own beat (arcs, blasts, echoes, a skeleton
 * rising from the fallen). Nothing is a recorded clip: each frame is a pure
 * function of the spell and the time, so any circle the player builds has
 * its animation. Purely visual, it reads the same SpellEffects the sim plays.
 */
#ifndef PG_SPELL_PREVIEW_H
#define PG_SPELL_PREVIEW_H

#include "ui_art.h"
#include "../sim/spellcraft.h"

typedef struct SpellPreview {
    SpellShape   shape;
    DamageType   element;
    SpellEffects eff;
    i32          hit_damage;
    float        strike_delay;   /* seconds, for strikes */
    u8           zone_kind;      /* SpellZoneKind, for zones */
    bool         valid;          /* false: the circle does not hold, the cast breaks */
    bool         empty;          /* no spell in this slot */
} SpellPreview;

/* Size of the mirror in art pixels (the scry_frame texture). */
#define SPELL_PREVIEW_W 200
#define SPELL_PREVIEW_H 150

/* Draws the framed mirror with its top-left at (x, y), at UI scale s. */
void spell_preview_draw(const UiArt *art, int x, int y, int s, const SpellPreview *p, float time);

Color spell_preview_element_color(DamageType element);

#endif
