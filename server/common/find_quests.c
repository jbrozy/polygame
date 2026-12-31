#include "find_quests.h"

#include <stdio.h>

#include "game/quest_file.h"

static const char *const PLACES[] = {
    "quests.txt",
    "assets/quests/quests.txt",
    "/usr/local/share/polygame/quests.txt",
    "/usr/share/polygame/quests.txt",
};

static bool exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

bool find_quests(const char *path)
{
    for (u32 i = 0; !path && i < ARRAY_COUNT(PLACES); ++i)
        if (exists(PLACES[i])) path = PLACES[i];
    if (!path) {
        fprintf(stderr, "quests.txt not found, name it with --quests FILE (in the game: assets/quests/quests.txt)\n");
        return false;
    }
    char error[256];
    if (quest_file_load(path, error, sizeof error)) return true;
    fprintf(stderr, "%s: %s\n", path, error);
    return false;
}
