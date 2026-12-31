/* menu.h - the game's menus: main menu, seed entry, replays, pause, options
 * and the run summary, drawn with the pixel art in assets/ui.
 *
 * Immediate mode like the HUD: menu_frame draws the current screen and
 * returns what the player chose; main.c carries it out. The menus never touch
 * SimState. While a menu is open the simulation does not tick, so pausing
 * costs no run time and records nothing into the replay. Only a co-op run
 * goes on behind them, because the others keep playing.
 *
 * Everything works with mouse, keyboard (arrows, Enter, Esc) and gamepad
 * (d-pad, A, B). Layouts are in art pixels on a 640x360 canvas, centred and
 * drawn at the UI scale, as in assets/ui/README.md.
 */
#ifndef PG_MENU_H
#define PG_MENU_H

#include "../game/coop.h"
#include "../platform/settings.h"
#include "../platform/legacy_book.h"
#include "../replay/replay.h"
#include "../sim/sim.h"
#include "ui_art.h"

typedef enum MenuScreen {
    MENU_HIDDEN = 0,   /* playing */
    MENU_MAIN,
    MENU_SEED,
    MENU_REPLAYS,
    MENU_PAUSE,
    MENU_OPTIONS,
    MENU_SUMMARY,
    MENU_BOOK,
    MENU_ONLINE,       /* co-op: which server, which name */
    MENU_LOBBIES,      /* open a lobby or join one */
    MENU_LOBBY,        /* waiting for the others */
} MenuScreen;

typedef enum MenuAction {
    MENU_DO_NOTHING = 0,
    MENU_DO_CONTINUE,          /* back to the paused run */
    MENU_DO_NEW_RUN,           /* fresh random seed */
    MENU_DO_START_SEED,        /* seed in Menu.chosen_seed */
    MENU_DO_RESTART,           /* same seed again */
    MENU_DO_SAVE_REPLAY,
    MENU_DO_WATCH_REPLAY,      /* file in Menu.chosen_replay */
    MENU_DO_END_RUN,           /* pause -> main menu: main.c shows the summary */
    MENU_DO_QUIT,
    MENU_DO_CONNECT,           /* co-op: to Settings.server as Settings.player_name */
    MENU_DO_DISCONNECT,
    MENU_DO_REFRESH_LOBBIES,
    MENU_DO_CREATE_LOBBY,      /* Menu.lobby_players, Menu.lobby_open */
    MENU_DO_JOIN_LOBBY,        /* Settings.lobby_code */
    MENU_DO_LEAVE_LOBBY,
    MENU_DO_TOGGLE_READY,
    MENU_DO_START_LOBBY,
    MENU_DO_APPLY_SETTINGS,    /* Menu.settings changed: apply and save */
} MenuAction;

/* A sound the menu asks for this frame; main.c plays it. */
typedef enum MenuSound {
    MENU_SOUND_NONE,
    MENU_SOUND_MOVE,           /* focus moved */
    MENU_SOUND_CLICK,          /* something was activated */
    MENU_SOUND_BACK,           /* left the screen with Esc / Back */
} MenuSound;

/* What the menus need to know about the run in progress. */
typedef struct MenuRun {
    const SimState *sim;       /* NULL when there is no run */
    bool live;                 /* false while watching a replay */
    bool can_continue;         /* a paused run that is still alive */
    bool online;               /* a co-op run: it cannot be restarted or saved */
    const CoopView *coop;      /* the server and the lobby */
} MenuRun;

typedef struct ReplayEntry {
    char path[512];
    u64  seed;
    u32  ticks;
    long modified;             /* file time, for the date column */
    int  check;                /* 0 not checked, 1 valid, -1 desync */
    u32  damage;               /* from the check */
} ReplayEntry;

#define MENU_MAX_REPLAYS 256

typedef struct Menu {
    MenuScreen screen;
    MenuScreen options_back;   /* where Back in options goes */
    Settings   settings;
    MetaProfile profile;
    LegacyBook book;
    bool campaign_available;

    /* immediate-mode navigation */
    int  focus;
    int  widget_count, last_widget_count;
    bool keyboard;             /* last navigated with keys: show the marker */
    bool confirm, back, left, right;  /* this frame's key presses */
    bool fresh;                /* opened this frame: ignore the key that opened it */

    int  options_tab;          /* 0 graphics, 1 audio, 2 controls */
    MenuScreen book_back;      /* where Back in the Grimoire goes: main, pause, or the run */
    char seed_text[21];
    int  field;                /* the text field being typed into, a widget id, -1 = none */
    bool submit;               /* Enter was pressed in it */
    int  lobby_players;        /* choice for the next lobby: 0 = two players, 2 = four */
    bool lobby_open;           /* ... listed for everyone on the server */

    ReplayEntry *replays;
    int  replay_count, replay_selected, replay_scroll;

    /* the run summary */
    bool  summary_death;
    bool  summary_online;
    bool  summary_checked;
    ReplayVerifyResult summary_check;
    SimState *summary_sim;     /* copy of the final state */

    /* results for main.c */
    u64  chosen_seed;
    char chosen_replay[512];

    char   note[160];          /* short message at the bottom ("Saved ...") */
    double note_until;

    MenuSound sound;           /* set by menu_frame, for main.c */
} Menu;

void menu_init(Menu *m, Settings settings);
void menu_set_profile(Menu *m, const MetaProfile *profile);
void menu_set_legacy_book(Menu *m, const LegacyBook *book);
void menu_set_campaign_available(Menu *m, bool available);
void menu_free(Menu *m);

void menu_open(Menu *m, MenuScreen screen);
/* The run ended (death, or the player left it): show its summary. The
 * replay is re-simulated once here to award the validity seal. */
void menu_show_summary(Menu *m, const SimState *final_state, const Replay *recording, bool death);  /* recording NULL: a co-op run */
void menu_note(Menu *m, const char *text);

/* Screens that sit over the frozen game scene; the others have the painted
 * forest behind them. */
bool menu_over_scene(const Menu *m);

/* Draws the open screen (call between BeginDrawing and EndDrawing, after the
 * scene) and returns the player's choice. */
MenuAction menu_frame(Menu *m, const UiArt *art, const MenuRun *run);

/* Where replays are kept: replays/ next to the executable. */
const char *menu_replay_dir(void);

#endif
