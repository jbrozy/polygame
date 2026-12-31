/* party.h - one to four mages in the same run.
 *
 * Nearly all of the sim is written about "the mage": sim->player, the camera
 * angles and sim_player(). That stays true with several of them. One seat is
 * active at a time and lives in those fields; the others are parked. Whoever
 * works on something that concerns a certain mage selects that mage first:
 *
 *   - a mage's own input, spells, missiles, minions and burns: their seat
 *   - a monster or a piece of loot: the nearest mage still standing
 *   - the run's progress (sigils, spell pages, kill gold): every seat in turn
 *
 * A run with one player never switches, and its outcomes are the same as
 * before there were seats. After sim_step seat 0 is active; the game selects
 * the seat of the person at this PC, so render, UI and audio keep reading
 * sim->player. sim_hash does not depend on which seat is active.
 *
 * The mages are entities 0 .. player_count - 1 for the whole run.
 *
 * Changing anything here changes co-op outcomes: bump SIM_VERSION.
 */
#ifndef PG_PARTY_H
#define PG_PARTY_H

#include "sim.h"

#define PARTY_REVIVE_TICKS   180u            /* a companion kneels this long to raise the fallen */
#define PARTY_REVIVE_REACH   FX_RATIO(22, 10)
#define PARTY_REVIVE_HEALTH  40              /* percent */
#define PARTY_GATHER_RADIUS  FX_INT(14)      /* stairs take the party once all are this close ... */
#define PARTY_GATHER_TICKS   (60u * 8u)      /* ... or after someone has waited on them this long */

/* What each mage after the first adds, in percent of the solo value. */
#define PARTY_HEALTH_PER_MAGE  60
#define PARTY_CAP_PER_MAGE     50

void sim_init_party(SimState *sim, u64 seed, CampaignStage stage, u32 players);

/* Makes `seat` the one in sim->player. Out of range: does nothing. */
void sim_select_player(SimState *sim, u32 seat);

typedef struct PlayerSeatView {
    Angle camera_yaw;
    i16   camera_pitch;
    i8    camera_shoulder;
} PlayerSeatView;

/* Any seat, active or not. */
const PlayerState *sim_seat(const SimState *sim, u32 seat);
PlayerSeatView     sim_seat_view(const SimState *sim, u32 seat);   /* camera angles */
static inline const Entity *sim_seat_entity(const SimState *sim, u32 seat) { return &sim->entities[seat]; }

/* Did this happen to the active mage, or to everyone? Always true in a solo run. */
static inline bool sim_event_mine(const SimState *sim, const SimEvent *ev)
{
    return ev->seat == sim->active_player || ev->seat == SIM_SEAT_ALL;
}

bool sim_party_alive(const SimState *sim);          /* someone still stands */
bool sim_party_waiting(const SimState *sim);        /* someone stands on stairs, others are missing */

#endif
