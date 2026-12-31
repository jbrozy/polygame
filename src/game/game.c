#include "game.h"
#include "quest_file.h"
#include "../sim/party.h"
#include "../sim/tuning.h"

#include <stdlib.h>
#include <string.h>

#define TICK_SECONDS (1.0 / SIM_TICK_RATE)

Game *game_create(void)
{
    Game *g = calloc(1, sizeof *g);
    return g;
}

void game_destroy(Game *g)
{
    if (!g) return;
    replay_free(&g->replay);
    free(g);
}

static void reset_clock(Game *g)
{
    g->prev = g->curr;
    g->accumulator = 0.0;
    g->pending_yaw = 0;
    g->pending_pitch = 0;
    g->pending_buttons = 0;
    g->pending_command = CMD_NONE;
    g->pending_command_arg = 0;
    g->pending_aethran_source[0] = 0;
    g->playback_cursor = 0;
    g->playback_desync = false;
    g->playback_desync_tick = 0;
    g->turn_ahead = 0;
    g->tilt_ahead = 0;
}

static void reset_common(Game *g, u64 seed, CampaignStage stage)
{
    sim_init_stage(&g->curr, seed, stage);
    if (g->mode == GAME_MODE_LIVE && g->debug) sim_enable_debug(&g->curr);
    reset_clock(g);
}

bool game_load_quests(Game *g)
{
    g->quest_error[0] = 0;
    return !g->quest_path[0] || quest_file_load(g->quest_path, g->quest_error, sizeof g->quest_error);
}

void game_start_live(Game *g, u64 seed)
{
    game_start_live_stage(g, seed, CAMPAIGN_STAGE_CRYPT);
}

void game_start_live_stage(Game *g, u64 seed, CampaignStage stage)
{
    game_load_quests(g);   /* an edited quest file shows with the next run; a broken one keeps the old quests */
    g->mode = GAME_MODE_LIVE;
    reset_common(g, seed, stage);
    replay_begin_stage(&g->replay, seed, stage);
    g->replay.debug = g->debug;
}

void game_enable_debug(Game *g)
{
    if (g->mode != GAME_MODE_LIVE) return;
    sim_enable_debug(&g->curr);
    sim_enable_debug(&g->prev);
    g->replay.debug = true;
}

void game_start_playback(Game *g, Replay *replay)
{
    replay_free(&g->replay);
    g->replay = *replay;
    memset(replay, 0, sizeof *replay);
    g->mode = GAME_MODE_PLAYBACK;
    reset_common(g, g->replay.seed, (CampaignStage)g->replay.campaign_stage);
}

bool game_playback_finished(const Game *g)
{
    return g->mode == GAME_MODE_PLAYBACK && g->playback_cursor >= g->replay.input_count;
}

/* Builds the input for one tick. Turning and button taps gathered since the
 * last tick are consumed by the first tick that runs, so turn speed does not
 * depend on frame rate and a tap shorter than a tick still registers. */
static SimInput take_tick_input(Game *g, const FrameInput *in)
{
    SimInput s = { 0 };
    s.move_x    = in->move_x;
    s.move_z    = in->move_z;
    s.buttons   = (u16)(in->buttons | g->pending_buttons);
    s.yaw_delta = (i16)PG_CLAMP(g->pending_yaw, INT16_MIN, INT16_MAX);
    s.pitch_delta = (i16)PG_CLAMP(g->pending_pitch, INT16_MIN, INT16_MAX);
    s.command     = g->pending_command;
    s.command_arg = g->pending_command_arg;
    memcpy(s.aethran_source, g->pending_aethran_source, sizeof s.aethran_source);
    g->pending_yaw = 0;
    g->pending_pitch = 0;
    g->pending_buttons = 0;
    g->pending_command = CMD_NONE;
    g->pending_command_arg = 0;
    g->pending_aethran_source[0] = 0;
    return s;
}

static void run_tick(Game *g, const SimInput *input)
{
    g->prev = g->curr;
    sim_step(&g->curr, input);
}

static void tick_live(Game *g, const FrameInput *frame)
{
    SimInput in = take_tick_input(g, frame);
    run_tick(g, &in);
    replay_record(&g->replay, &in, &g->curr);
}

static void tick_playback(Game *g)
{
    if (game_playback_finished(g)) return;
    run_tick(g, &g->replay.inputs[g->playback_cursor++]);

    if (!g->playback_desync && g->curr.tick % REPLAY_CHECKPOINT_INTERVAL == 0) {
        u32 k = g->curr.tick / REPLAY_CHECKPOINT_INTERVAL - 1;
        if (k < g->replay.checkpoint_count && g->replay.checkpoints[k] != sim_hash(&g->curr)) {
            g->playback_desync = true;
            g->playback_desync_tick = g->curr.tick;
        }
    }
}

static void gather_command(Game *g, const FrameInput *input)
{
    /* one command per tick; a newer click replaces one not yet consumed */
    if (input->command == CMD_NONE) return;
    g->pending_command = input->command;
    g->pending_command_arg = input->command_arg;
    if (input->command == CMD_AETHRAN_CAST)
        memcpy(g->pending_aethran_source, input->aethran_source, sizeof g->pending_aethran_source);
}

/* ------------------------------------------------------------------ co-op */

/* What another mage picks up, learns or chooses is their own business. */
static bool private_event(const SimEvent *ev)
{
    switch ((SimEventType)ev->type) {
    case SIM_EVENT_HEAL: return !(ev->flags & SIM_EVENT_FLAG_REVIVED);
    case SIM_EVENT_LOOT_PICKUP: case SIM_EVENT_RUNE_PICKUP: case SIM_EVENT_AGE_UP:
    case SIM_EVENT_INSCRIBE:    case SIM_EVENT_FORGE:       case SIM_EVENT_SPELL_LEARNED:
    case SIM_EVENT_FURY:        case SIM_EVENT_WEAVE:       case SIM_EVENT_RELIC:
    case SIM_EVENT_SIGIL:       case SIM_EVENT_PERK:        case SIM_EVENT_VICTORY:
    case SIM_EVENT_BOUNTY:      case SIM_EVENT_CAMP:        case SIM_EVENT_NPC_TRADE:
    case SIM_EVENT_MATERIAL:    case SIM_EVENT_MATERIAL_TRADE: case SIM_EVENT_CRAFT:
    case SIM_EVENT_SPELL_PAGE: return true;
    default: return false;
    }
}

static void look_at_shared(Game *g)
{
    g->curr = g->shared;
    sim_select_player(&g->curr, g->seat);
    for (u32 i = 0; i < SIM_MAX_EVENTS; ++i) {
        SimEvent *ev = &g->curr.events[i];
        if (!sim_event_mine(&g->curr, ev) && private_event(ev)) ev->type = SIM_EVENT_NONE;
    }
}

void game_start_online(Game *g, u64 seed, CampaignStage stage, u32 players, u32 seat)
{
    replay_free(&g->replay);
    g->mode = GAME_MODE_ONLINE;
    g->seat = seat;
    sim_init_party(&g->shared, seed, stage, players);
    look_at_shared(g);
    reset_clock(g);
}

void game_online_gather(Game *g, const FrameInput *input)
{
    g->pending_yaw += input->yaw_delta;
    g->turn_ahead  += input->yaw_delta;
    /* stop at the limits here, or the sim's clamp would swallow a turn that
     * turn_ahead still counts */
    i32 pitch = g->curr.camera_pitch + g->tilt_ahead;
    i32 tilt = PG_CLAMP(pitch + input->pitch_delta, TUNE_CAMERA_PITCH_MIN, TUNE_CAMERA_PITCH_MAX) - pitch;
    g->pending_pitch += tilt;
    g->tilt_ahead    += tilt;
    g->pending_buttons |= input->buttons;
    gather_command(g, input);
}

/* The server may add up a few inputs that arrive late. Turns this small still
 * fit into one input then, and the rest follows with the next tick. */
#define ONLINE_TURN_MAX 4000

SimInput game_online_input(Game *g, const FrameInput *input)
{
    /* the fallen may look around, but their mage only turns once it stands again */
    bool turns = sim_player(&g->curr)->health > 0;
    i32 yaw = g->pending_yaw, pitch = g->pending_pitch;
    g->pending_yaw   = turns ? PG_CLAMP(yaw, -ONLINE_TURN_MAX, ONLINE_TURN_MAX) : 0;
    g->pending_pitch = turns ? PG_CLAMP(pitch, -ONLINE_TURN_MAX, ONLINE_TURN_MAX) : 0;
    SimInput in = take_tick_input(g, input);
    g->pending_yaw   = yaw - in.yaw_delta;
    g->pending_pitch = pitch - in.pitch_delta;
    return in;
}

void game_online_tick(Game *g, const SimInput *inputs)
{
    g->prev = g->curr;
    sim_step(&g->shared, inputs);
    g->turn_ahead -= inputs[g->seat].yaw_delta;
    g->tilt_ahead -= inputs[g->seat].pitch_delta;
    look_at_shared(g);
}

void game_online_forget_turns(Game *g)
{
    g->turn_ahead = g->tilt_ahead = 0;
    g->pending_yaw = g->pending_pitch = 0;
    g->pending_buttons = 0;
}

/* ------------------------------------------------------------------ frames */

void game_advance(Game *g, double frame_seconds, const FrameInput *input)
{
    g->accumulator += frame_seconds;
    if (g->accumulator > GAME_MAX_TICKS_PER_FRAME * TICK_SECONDS)
        g->accumulator = GAME_MAX_TICKS_PER_FRAME * TICK_SECONDS;

    if (g->mode == GAME_MODE_LIVE) {
        g->pending_yaw += input->yaw_delta;
        g->pending_pitch += input->pitch_delta;
        g->pending_buttons |= input->buttons;
        gather_command(g, input);
    }

    while (g->accumulator >= TICK_SECONDS) {
        g->accumulator -= TICK_SECONDS;
        if (g->mode == GAME_MODE_LIVE) tick_live(g, input);
        else                           tick_playback(g);
    }
}

float game_interpolation_alpha(const Game *g)
{
    return (float)(g->accumulator / TICK_SECONDS);
}
