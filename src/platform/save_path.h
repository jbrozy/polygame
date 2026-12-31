/* save_path.h - where the game keeps what it writes: settings, profile,
 * replays, the player key. Next to the executable; in a browser under /save,
 * which the page keeps in the browser's own storage (web/shell.html). */
#ifndef PG_SAVE_PATH_H
#define PG_SAVE_PATH_H

#include <raylib.h>

/* A temporary string like TextFormat's: copy it to keep it. */
static inline const char *save_path(const char *name)
{
#ifdef __EMSCRIPTEN__
    return TextFormat("/save/%s", name);
#else
    return TextFormat("%s%s", GetApplicationDirectory(), name);
#endif
}

#endif
