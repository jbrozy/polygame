/* settings.h - player preferences, kept in settings.cfg next to the game.
 *
 * Only presentation and comfort: graphics toggles, window, UI size, mouse
 * speed. Nothing here reaches the simulation except through recorded input
 * (mouse speed scales the turn the player makes, which the replay stores),
 * so settings can never make two runs of the same replay differ.
 */
#ifndef PG_SETTINGS_H
#define PG_SETTINGS_H

#include <stdbool.h>

#include "../render/tone_map.h"
#include "../sim/sim.h"

#define SETTINGS_MOUSE_SPEED_MIN 1
#define SETTINGS_MOUSE_SPEED_MAX 30
#define SETTINGS_UI_SCALE_MAX    4    /* 0 = automatic */

typedef struct Settings {
    bool ambient_occlusion;
    bool fxaa;
    bool mist;
    bool film_grain;
    int  tone_map;      /* ToneMap: the colour correction */
    bool voxels;        /* the land and the forest in small blocks; off: low-poly facets */
    bool reflections;   /* rivers mirror the scene */
    bool fullscreen;
    bool vsync;
    int  ui_scale;      /* 0 = automatic, else 1..SETTINGS_UI_SCALE_MAX */
    int  mouse_speed;   /* SETTINGS_MOUSE_SPEED_MIN..MAX, binary angle units per pixel */
    int  volume_master; /* 0..100 */
    int  volume_music;
    int  volume_effects;
    int  volume_voice;  /* the mage's voice */
    bool story_intro;   /* play the intro before a new run */
    int  screen_shake;  /* 0..100: camera shake and kicks on hits */
    char server[128];     /* co-op: the last server, name and lobby (game/coop.h) */
    char player_name[21];
    char lobby_code[7];
} Settings;

Settings settings_default(void);
/* Missing file or unknown keys fall back to the defaults. */
Settings settings_load(const char *path);
bool     settings_save(const Settings *s, const char *path);

typedef enum MetaTitle {
    META_TITLE_FIRST_BLOOD = 0,
    META_TITLE_HUNTER,
    META_TITLE_CRYPT_BREAKER,
    META_TITLE_SIGIL_BEARER,
    META_TITLE_KINGSLAYER,
    META_TITLE_WORLDWALKER,
    META_TITLE_CORRUPTION_SURVIVOR,
    META_TITLE_SPELLWRIGHT,
    META_TITLE_COUNT
} MetaTitle;

typedef struct MetaProfile {
    u32 runs, victories, deaths;
    u32 crypt_lords, elites, grounds;
    u32 best_kills, best_fury;
    u32 discoveries;
    u32 spells_forged;
    u32 titles_mask;
} MetaProfile;

MetaProfile meta_default(void);
MetaProfile meta_load(const char *path);
bool        meta_save(const MetaProfile *p, const char *path);
u32         meta_record_run(MetaProfile *p, const SimState *s, bool won, bool death);
const char *meta_title_name(int title);
int         meta_title_count(u32 mask);

#endif
