/* tone_map.h - the colour corrections a player can choose from.
 *
 * Kept apart from postfx.h because the settings store the choice and must not
 * depend on raylib. The numbers are written to settings.cfg: append only.
 */
#ifndef PG_TONE_MAP_H
#define PG_TONE_MAP_H

typedef enum ToneMap {
    TONE_OFF = 0,          /* colours as drawn, cut off at full brightness */
    TONE_REINHARD,         /* soft and flat: highlights never reach white */
    TONE_REINHARD_WHITE,   /* the same with a white point: bright lights do */
    TONE_FILMIC,           /* John Hable's film curve (Uncharted 2) */
    TONE_ACES,             /* strong contrast, deep shadows */
    TONE_AGX,              /* like camera film: bright colours fade to white */
    TONE_NEUTRAL,          /* colours as drawn, only the highlights are rolled off */
    TONE_COUNT
} ToneMap;

#endif
