/* find_quests.h - loads the quest book for the server and its client.
 *
 * Quests change how a run plays out, so both need the very file the game
 * has. sim_fingerprint() covers it: other quests, other fingerprint.
 */
#ifndef PGS_FIND_QUESTS_H
#define PGS_FIND_QUESTS_H

#include "core/base.h"

/* Loads `path`, or if it is NULL the first quests.txt in the usual places.
 * Says on stderr what went wrong. */
bool find_quests(const char *path);

#endif
