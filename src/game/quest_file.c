#include "quest_file.h"
#include "../sim/quest_book.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QUEST_FILE_MAX (256 * 1024)

bool quest_file_load(const char *path, char *error, u32 error_size)
{
    error[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(error, error_size, "cannot open the file"); return false; }
    char *text = malloc(QUEST_FILE_MAX + 1);
    size_t n = text ? fread(text, 1, QUEST_FILE_MAX + 1, f) : 0;
    fclose(f);
    if (!text || n > QUEST_FILE_MAX) {
        snprintf(error, error_size, "the file is larger than %d KB", QUEST_FILE_MAX / 1024);
        free(text);
        return false;
    }
    text[n] = 0;
    bool ok = quest_book_parse(text, error, error_size);
    free(text);
    return ok;
}
