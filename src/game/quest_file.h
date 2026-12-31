/* quest_file.h - reads the quest book from disk (sim/quest_book.h parses it).
 *
 * The sim itself never touches files, so this lives with the game loop.
 */
#ifndef PG_QUEST_FILE_H
#define PG_QUEST_FILE_H

#include "../core/base.h"

/* Makes the quests in `path` the current book. On a mistake the book stays
 * as it was and `error` says what is wrong and in which line. Only call it
 * between runs: a run is played with the book it started with. */
bool quest_file_load(const char *path, char *error, u32 error_size);

#endif
