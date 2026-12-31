/* game.h - owns the simulation and drives it at a fixed tick rate.
 *
 * The frame rate and the tick rate are independent. Each rendered frame the
 * game runs zero or more 60 Hz ticks, then the renderer interpolates between
 * the last two states. A 30 fps and a 240 fps player therefore play exactly
 * the same game, which is what makes runs comparable.
 *
 * A co-op run (GAME_MODE_ONLINE) is the exception: the server's clock makes
 * the ticks, and coop.h feeds them in as they arrive.
 *
 * No Raylib in here: this layer must also run headless (verification, tests,
 * a future dedicated server).
 */
#ifndef PG_GAME_H
#define PG_GAME_H

#include "../core/base.h"
#include "../sim/sim.h"
#include "../replay/replay.h"

/* If a frame takes longer than this many ticks, the game slows down instead
 * of trying to catch up forever. In-game time is unaffected. */
#define GAME_MAX_TICKS_PER_FRAME 8

typedef enum GameMode {
    GAME_MODE_LIVE,      /* player input drives the sim and is recorded */
    GAME_MODE_PLAYBACK,  /* inputs come from a loaded replay           */
    GAME_MODE_ONLINE,    /* a co-op run: everyone's inputs come from the server */
} GameMode;

/* Input gathered by the platform during one rendered frame. */
typedef struct FrameInput {
    i8  move_x, move_z;
    i32 yaw_delta;   /* accumulated over the frame, binary angle units */
    i32 pitch_delta; /* likewise, up is positive */
    u16 buttons;
    u8  command;      /* SimCommand from a menu click, CMD_NONE if none */
    u8  command_arg;
    char aethran_source[AETHRAN_SOURCE_MAX];
} FrameInput;

typedef struct Game {
    GameMode mode;
    SimState prev;   /* state before the latest tick, for interpolation */
    SimState curr;
    double   accumulator;
    /* Input that arrived in frames that ran no tick (high frame rates).
     * Carried to the next tick so no mouse movement or tap is ever lost. */
    i32      pending_yaw;
    i32      pending_pitch;
    u16      pending_buttons;
    u8       pending_command;
    u8       pending_command_arg;
    char      pending_aethran_source[AETHRAN_SOURCE_MAX];
    Replay   replay;            /* being recorded (live) or played (playback) */
    u32      playback_cursor;
    bool     playback_desync;   /* a checkpoint hash did not match */
    u32      playback_desync_tick;
    char     quest_path[512];   /* read anew for every live run; empty: keep the current book */
    char     quest_error[192];  /* why the last read failed, or empty */
    bool     debug;             /* live runs start as debug runs (sim_enable_debug) */
    /* A co-op run. `shared` is the same on every player's PC; prev and curr
     * are what this seat sees of it: their own mage in curr.player, and none
     * of the others' private events. */
    SimState shared;
    u32      seat;
    /* Turns made here that are not in curr yet: the renderer adds them, so
     * the view follows the mouse at once however far away the server is. */
    i32      turn_ahead, tilt_ahead;
} Game;

Game *game_create(void);
void  game_destroy(Game *g);

void  game_start_live(Game *g, u64 seed);
void  game_start_live_stage(Game *g, u64 seed, CampaignStage stage);
/* Reads quest_path. Runs do it themselves; replays need it done once before. */
bool  game_load_quests(Game *g);
/* Takes ownership of the replay's buffers. */
void  game_start_playback(Game *g, Replay *replay);
/* Turns the live run into a debug run now; it is no longer saved as a replay. */
void  game_enable_debug(Game *g);

void  game_advance(Game *g, double frame_seconds, const FrameInput *input);

/* Co-op. The quests must be read (game_load_quests) before the first run on
 * a server and stay the same after that. */
void     game_start_online(Game *g, u64 seed, CampaignStage stage, u32 players, u32 seat);
void     game_online_gather(Game *g, const FrameInput *input);      /* once per frame */
SimInput game_online_input(Game *g, const FrameInput *input);      /* this mage's input for the next tick */
void     game_online_tick(Game *g, const SimInput *inputs);        /* one input per seat, from the server */
/* The connection is new: what was on its way is lost. */
void     game_online_forget_turns(Game *g);

/* 0..1, how far between prev and curr the current frame is. */
float game_interpolation_alpha(const Game *g);
bool  game_playback_finished(const Game *g);

#endif
