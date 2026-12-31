#include "quest_book.h"
#include "items.h"
#include "mobs.h"
#include "puzzle.h"
#include "village.h"
#include "../core/hash.h"
#include "../world/world.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static QuestBook books[2];      /* the current book and the one being read */
static int       current;

static const QuestRiddle SPARE_RIDDLE = {
    "Ich folge dir bei Tag und fliehe vor der Nacht. Wer bin ich?",
    { "Dein Schatten", "Ein Wolf", "Der Wind", "Der Mond" },
};

/* ------------------------------------------------------------------- words */

typedef struct Word { const char *name; u8 value; } Word;

static const Word PREY[]   = { { "any", QUEST_PREY_ANY }, { "elite", QUEST_PREY_ELITE }, { "boss", QUEST_PREY_BOSS }, { NULL, 0 } };
static const Word LANDS[]  = {
    { "ruin", QUEST_LAND_RUIN }, { "castle", QUEST_LAND_CASTLE }, { "crypt", QUEST_LAND_CRYPT },
    { "village", QUEST_LAND_VILLAGE }, { "town", QUEST_LAND_TOWN }, { "moor", QUEST_LAND_MOOR },
    { "grove", QUEST_LAND_GROVE }, { "woodland", QUEST_LAND_WOODLAND }, { "thicket", QUEST_LAND_THICKET },
    { "blight", QUEST_LAND_BLIGHT }, { "hex", QUEST_LAND_HEX }, { "altar", QUEST_LAND_ALTAR },
    { "camp", QUEST_LAND_CAMP }, { "dungeon", QUEST_LAND_DUNGEON }, { NULL, 0 } };
static const Word GROUNDS[] = { { "any", 0 }, { "pack", WORLD_ENCOUNTER_PACK }, { "elite", WORLD_ENCOUNTER_ELITE }, { NULL, 0 } };
static const Word CRAFTS[] = { { "spell", QUEST_CRAFT_SPELL }, { "rune", QUEST_CRAFT_RUNE }, { NULL, 0 } };
static const Word COINS[]  = { { "gold", 0 }, { NULL, 0 } };
static const Word MARKS[]  = { { "age", QUEST_MARK_AGE }, { "stage", QUEST_MARK_STAGE }, { NULL, 0 } };
static const Word FOLK[] = {
    { "any", QUEST_TALK_ANY }, { "eldest", VILLAGE_ELDEST }, { "elder", VILLAGE_ELDEST },
    { "farmer", JOB_FARMER }, { "carpenter", JOB_CARPENTER }, { "woodcutter", JOB_WOODCUTTER }, { "herbalist", JOB_HERBALIST },
    { "watch", JOB_WATCH }, { "priest", JOB_PRIEST }, { "washer", JOB_WASHER }, { "retired", JOB_ELDER },
    { "smith", JOB_SMITH }, { "innkeeper", JOB_INNKEEPER }, { "librarian", JOB_LIBRARIAN }, { "merchant", JOB_MERCHANT },
    { "weaver", JOB_WEAVER }, { NULL, 0 } };
static const Word RARITIES[] = { { "green", RARITY_GREEN }, { "blue", RARITY_BLUE }, { "violet", RARITY_VIOLET }, { NULL, 0 } };

/* verb -> its subjects; kill and solve also know the monsters and puzzles by name */
static const struct { const char *name; QuestVerb verb; const Word *subjects; const char *what; } VERBS[] = {
    { "kill",  QUEST_KILL,  PREY,    "monster" },
    { "solve", QUEST_SOLVE, NULL,    "puzzle" },
    { "visit", QUEST_VISIT, LANDS,   "place" },
    { "clear", QUEST_CLEAR, GROUNDS, "hunting ground" },
    { "craft", QUEST_CRAFT, CRAFTS,  "thing to craft" },
    { "earn",  QUEST_EARN,  COINS,   "thing to earn" },
    { "reach", QUEST_REACH, MARKS,   "thing to reach" },
    { "talk",  QUEST_TALK,  FOLK,    "kind of villager" },
};

/* "Grave Guard", "grave_guard" and "graveguard" are the same word. */
static bool same_word(const char *a, const char *b)
{
    for (;;) {
        while (*a && !((*a >= 'a' && *a <= 'z') || (*a >= 'A' && *a <= 'Z') || (*a >= '0' && *a <= '9'))) a++;
        while (*b && !((*b >= 'a' && *b <= 'z') || (*b >= 'A' && *b <= 'Z') || (*b >= '0' && *b <= '9'))) b++;
        char ca = (char)(*a >= 'A' && *a <= 'Z' ? *a + 32 : *a), cb = (char)(*b >= 'A' && *b <= 'Z' ? *b + 32 : *b);
        if (ca != cb) return false;
        if (!ca) return true;
        a++; b++;
    }
}

static bool find_word(const Word *list, const char *name, u8 *value)
{
    for (; list && list->name; ++list)
        if (same_word(list->name, name)) { *value = list->value; return true; }
    return false;
}

static bool find_puzzle(const char *name, u8 *value)
{
    if (same_word(name, "any")) { *value = PUZZLE_NONE; return true; }
    for (int k = PUZZLE_NONE + 1; k < PUZZLE_KIND_COUNT; ++k)
        if (same_word(puzzle_kind_key((PuzzleKind)k), name)) { *value = (u8)k; return true; }
    return false;
}

static bool find_subject(QuestVerb verb, const Word *list, const char *name, u8 *value)
{
    if (find_word(list, name, value)) return true;
    if (verb == QUEST_SOLVE) return find_puzzle(name, value);
    if (verb != QUEST_KILL) return false;
    for (int k = MOB_NONE + 1; k < MOB_KIND_COUNT; ++k)
        if (same_word(mob_def((MobKind)k)->name, name)) { *value = (u8)k; return true; }
    return false;
}

/* ------------------------------------------------------------------ parser */

typedef struct Parser {
    QuestBook   *book;
    QuestDef    *quest;      /* the block being read: one of these, or neither */
    QuestRiddle *riddle;
    u32          wrong;      /* wrong answers read for the riddle */
    u32          line;
    char        *error;
    u32          error_size;
    /* `start after` may name a quest further down: resolved at the end */
    struct { u8 quest; u32 line; char key[QUEST_KEY_LEN]; } after[QUEST_MAX * QUEST_MAX_AFTER];
    u32          after_count;
} Parser;

static bool fail(Parser *p, const char *format, ...)
{
    if (!p->error || !p->error_size) return false;
    int n = snprintf(p->error, p->error_size, "line %u: ", p->line);
    if (n < 0 || (u32)n >= p->error_size) return false;
    va_list args;
    va_start(args, format);
    vsnprintf(p->error + n, p->error_size - (u32)n, format, args);
    va_end(args);
    return false;
}

/* Takes the next word off *rest. An empty word at the end of the line. */
static void next_word(char **rest, char *out, u32 size)
{
    char *s = *rest;
    while (*s == ' ' || *s == '\t') s++;
    u32 n = 0;
    for (; *s && *s != ' ' && *s != '\t'; ++s) if (n + 1 < size) out[n++] = *s;
    out[n] = 0;
    while (*s == ' ' || *s == '\t') s++;
    *rest = s;
}

/* An optional number: `fallback` when the line ends here. */
static bool next_number(Parser *p, char **rest, u32 lo, u32 hi, u32 fallback, u32 *out)
{
    char word[QUEST_KEY_LEN], *end;
    next_word(rest, word, sizeof word);
    if (!word[0]) { *out = fallback; return true; }
    unsigned long v = strtoul(word, &end, 10);
    if (word[0] < '0' || word[0] > '9' || *end || v < lo || v > hi)
        return fail(p, "'%s' should be a number from %u to %u", word, lo, hi);
    *out = (u32)v;
    return true;
}

static bool no_more(Parser *p, const char *rest)
{
    return *rest ? fail(p, "too many words: '%s'", rest) : true;
}

/* Long texts may take several lines; they are joined with a space. */
static bool append_text(Parser *p, char *to, u32 size, const char *text)
{
    size_t have = strlen(to), more = strlen(text);
    if (have + more + 2 > size) return fail(p, "text too long (at most %u bytes)", size - 1);
    if (have) to[have++] = ' ';
    memcpy(to + have, text, more + 1);
    return true;
}

static bool set_line(Parser *p, char to[QUEST_LINE_LEN], const char *text)
{
    if (!*text) return fail(p, "this line needs a text");
    to[0] = 0;
    return append_text(p, to, QUEST_LINE_LEN, text);
}

/* goal <verb> <subject> [count] : <what the journal says> */
static bool parse_goal(Parser *p, char *rest)
{
    QuestDef *q = p->quest;
    if (q->goal_count >= QUEST_MAX_GOALS) return fail(p, "a quest has at most %d goals", QUEST_MAX_GOALS);
    QuestGoal *g = &q->goals[q->goal_count];
    char *text = strchr(rest, ':');
    if (!text) return fail(p, "a goal needs ': ' and a text for the journal");
    *text++ = 0;
    while (*text == ' ' || *text == '\t') text++;

    char verb[QUEST_KEY_LEN], subject[QUEST_KEY_LEN];
    next_word(&rest, verb, sizeof verb);
    next_word(&rest, subject, sizeof subject);
    for (u32 i = 0; i < ARRAY_COUNT(VERBS); ++i) {
        if (!same_word(VERBS[i].name, verb)) continue;
        u32 count;
        if (!find_subject(VERBS[i].verb, VERBS[i].subjects, subject, &g->subject))
            return fail(p, "'%s' is not a %s", subject, VERBS[i].what);
        if (!next_number(p, &rest, 1, 65535, 1, &count) || !no_more(p, rest)) return false;
        g->verb = (u8)VERBS[i].verb;
        g->count = (u16)count;
        q->goal_count++;
        return set_line(p, g->text, text);
    }
    return fail(p, "'%s' is not a kind of goal (kill, solve, visit, clear, craft, earn, reach, talk)", verb);
}

/* start after <quest> | age <n> | stage <n> | near <puzzle> | npc | villager <trade> */
static bool parse_start(Parser *p, char *rest)
{
    QuestDef *q = p->quest;
    char word[QUEST_KEY_LEN], arg[QUEST_KEY_LEN];
    u32 n = 0;
    next_word(&rest, word, sizeof word);
    if (same_word(word, "npc")) { q->by_hand = 1; return no_more(p, rest); }
    if (same_word(word, "villager")) {
        next_word(&rest, arg, sizeof arg);
        if (!find_word(FOLK, arg, &q->by_villager) || q->by_villager == QUEST_TALK_ANY) return fail(p, "'%s' is not a kind of villager", arg);
        return no_more(p, rest);
    }
    if (same_word(word, "age") || same_word(word, "stage")) {
        if (!next_number(p, &rest, 1, 250, 1, &n)) return false;
        if (same_word(word, "age")) q->min_age = (u8)n; else q->min_stage = (u8)n;
        return no_more(p, rest);
    }
    next_word(&rest, arg, sizeof arg);
    if (same_word(word, "near"))
        return find_puzzle(arg, &q->near_puzzle) ? no_more(p, rest) : fail(p, "'%s' is not a puzzle", arg);
    if (!same_word(word, "after")) return fail(p, "'%s' is not a way to start (after, age, stage, near, npc, villager)", word);
    if (q->after_count >= QUEST_MAX_AFTER) return fail(p, "at most %d 'start after' lines", QUEST_MAX_AFTER);
    q->after_count++;
    p->after[p->after_count].quest = (u8)(q - p->book->quests);
    p->after[p->after_count].line = p->line;
    memcpy(p->after[p->after_count].key, arg, sizeof arg);
    p->after_count++;
    return no_more(p, rest);
}

/* reward gold <n> | item <rarity> [n] | rune [n] | relic [n] */
static bool parse_reward(Parser *p, char *rest)
{
    QuestDef *q = p->quest;
    char word[QUEST_KEY_LEN], rarity[QUEST_KEY_LEN];
    u32 n = 0;
    next_word(&rest, word, sizeof word);
    if (same_word(word, "gold")) {
        if (!next_number(p, &rest, 1, 60000, 50, &n)) return false;
        q->gold = n;
    } else if (same_word(word, "rune") || same_word(word, "relic")) {
        if (!next_number(p, &rest, 1, 5, 1, &n)) return false;
        if (same_word(word, "rune")) q->runes = (u8)n; else q->relics = (u8)n;
    } else if (same_word(word, "item")) {
        next_word(&rest, rarity, sizeof rarity);
        if (!find_word(RARITIES, rarity, &q->item_rarity)) return fail(p, "'%s' is not a rarity (green, blue, violet)", rarity);
        if (!next_number(p, &rest, 1, 5, 1, &n)) return false;
        q->items = (u8)n;
    } else {
        return fail(p, "'%s' is not a reward (gold, item, rune, relic)", word);
    }
    return no_more(p, rest);
}

static bool parse_riddle_line(Parser *p, const char *word, const char *rest)
{
    QuestRiddle *r = p->riddle;
    if (same_word(word, "text"))   return append_text(p, r->text, sizeof r->text, rest);
    if (same_word(word, "answer")) return set_line(p, r->answer[0], rest);
    if (same_word(word, "wrong")) {
        if (p->wrong >= 3) return fail(p, "a riddle has exactly 3 wrong answers");
        return set_line(p, r->answer[++p->wrong], rest);
    }
    return fail(p, "'%s' does not belong in a riddle (text, answer, wrong)", word);
}

static bool parse_quest_line(Parser *p, const char *word, char *rest)
{
    QuestDef *q = p->quest;
    if (same_word(word, "title"))  return set_line(p, q->title, rest);
    if (same_word(word, "from"))   return set_line(p, q->from, rest);
    if (same_word(word, "text"))   return append_text(p, q->text, sizeof q->text, rest);
    if (same_word(word, "done"))   return append_text(p, q->done, sizeof q->done, rest);
    if (same_word(word, "start"))  return parse_start(p, rest);
    if (same_word(word, "goal"))   return parse_goal(p, rest);
    if (same_word(word, "say")) {
        QuestGoal *g = q->goal_count ? &q->goals[q->goal_count - 1] : NULL;
        if (!g || g->verb != QUEST_TALK) return fail(p, "'say' belongs right under a 'goal talk' line");
        return append_text(p, g->say, sizeof g->say, rest);
    }
    if (same_word(word, "reward")) return parse_reward(p, rest);
    return fail(p, "'%s' does not belong in a quest (title, from, text, start, goal, say, reward, done)", word);
}

/* The block that just ended must be whole. */
static bool close_block(Parser *p)
{
    if (p->quest && !p->quest->title[0]) return fail(p, "the quest '%s' above has no title", p->quest->key);
    if (p->quest && !p->quest->goal_count) return fail(p, "the quest '%s' above has no goal", p->quest->key);
    if (p->riddle && (!p->riddle->text[0] || !p->riddle->answer[0][0] || p->wrong != 3))
        return fail(p, "the riddle above needs a text, an answer and 3 wrong ones");
    p->quest = NULL;
    p->riddle = NULL;
    return true;
}

static bool open_quest(Parser *p, char *rest)
{
    QuestBook *b = p->book;
    char key[QUEST_KEY_LEN];
    next_word(&rest, key, sizeof key);
    if (!key[0]) return fail(p, "a quest needs a short name: quest my_quest");
    if (b->quest_count >= QUEST_MAX) return fail(p, "more than %d quests", QUEST_MAX);
    for (u32 i = 0; i < b->quest_count; ++i)
        if (same_word(b->quests[i].key, key)) return fail(p, "there is already a quest '%s'", key);
    p->quest = &b->quests[b->quest_count++];
    memcpy(p->quest->key, key, sizeof key);
    p->quest->near_puzzle = QUEST_NEAR_NONE;
    p->quest->by_villager = QUEST_BY_NOBODY;
    return no_more(p, rest);
}

static bool open_riddle(Parser *p, const char *rest)
{
    QuestBook *b = p->book;
    if (b->riddle_count >= QUEST_RIDDLE_MAX) return fail(p, "more than %d riddles", QUEST_RIDDLE_MAX);
    p->riddle = &b->riddles[b->riddle_count++];
    p->wrong = 0;
    return no_more(p, rest);
}

static bool resolve_after(Parser *p)
{
    QuestBook *b = p->book;
    for (u32 i = 0; i < b->quest_count; ++i) b->quests[i].after_count = 0;
    for (u32 k = 0; k < p->after_count; ++k) {
        QuestDef *q = &b->quests[p->after[k].quest];
        u32 i = 0;
        while (i < b->quest_count && !same_word(b->quests[i].key, p->after[k].key)) i++;
        p->line = p->after[k].line;
        if (i == b->quest_count) return fail(p, "there is no quest '%s'", p->after[k].key);
        if (&b->quests[i] == q) return fail(p, "a quest cannot wait for itself");
        q->after[q->after_count++] = (u8)i;
    }
    return true;
}

/* Quests that wait for each other in a ring would never start. */
static bool check_rings(Parser *p)
{
    const QuestBook *b = p->book;
    bool open[QUEST_MAX] = { 0 };
    for (u32 pass = 0; pass < b->quest_count; ++pass)
        for (u32 i = 0; i < b->quest_count; ++i) {
            open[i] = true;
            for (u32 k = 0; k < b->quests[i].after_count; ++k) open[i] = open[i] && open[b->quests[i].after[k]];
        }
    for (u32 k = 0; k < p->after_count; ++k)
        if (!open[p->after[k].quest]) {
            p->line = p->after[k].line;
            return fail(p, "'%s' can never start: these quests wait for each other", b->quests[p->after[k].quest].key);
        }
    return true;
}

static u64 hash_book(const QuestBook *b)
{
    Hasher h;
    hasher_init(&h);
    hasher_u32(&h, b->quest_count);
    hasher_u32(&h, b->riddle_count);   /* which stone is right does not depend on the words */
    for (u32 i = 0; i < b->quest_count; ++i) {
        const QuestDef *q = &b->quests[i];
        hasher_u8(&h, q->after_count);
        for (u32 k = 0; k < q->after_count; ++k) hasher_u8(&h, q->after[k]);
        hasher_u8(&h, q->min_age);
        hasher_u8(&h, q->min_stage);
        hasher_u8(&h, q->near_puzzle);
        hasher_u8(&h, q->by_hand);
        hasher_u8(&h, q->by_villager);
        hasher_u8(&h, q->goal_count);
        for (u32 k = 0; k < q->goal_count; ++k) {
            hasher_u8(&h, q->goals[k].verb);
            hasher_u8(&h, q->goals[k].subject);
            hasher_u16(&h, q->goals[k].count);
        }
        hasher_u32(&h, q->gold);
        hasher_u8(&h, q->items);
        hasher_u8(&h, q->item_rarity);
        hasher_u8(&h, q->runes);
        hasher_u8(&h, q->relics);
    }
    return hasher_finish(&h);
}

static bool parse_line(Parser *p, char *line)
{
    char word[QUEST_KEY_LEN];
    next_word(&line, word, sizeof word);
    if (!word[0] || word[0] == '#') return true;
    if (same_word(word, "quest"))  return close_block(p) && open_quest(p, line);
    if (same_word(word, "riddle")) return close_block(p) && open_riddle(p, line);
    if (p->quest)  return parse_quest_line(p, word, line);
    if (p->riddle) return parse_riddle_line(p, word, line);
    return fail(p, "'%s' stands outside: start with 'quest <name>' or 'riddle'", word);
}

bool quest_book_parse(const char *text, char *error, u32 error_size)
{
    static Parser p;   /* large; books are read one at a time, between runs */
    memset(&p, 0, sizeof p);
    p.book = &books[1 - current];
    p.error = error;
    p.error_size = error_size;
    memset(p.book, 0, sizeof *p.book);
    if (error && error_size) error[0] = 0;

    if (memcmp(text, "\xEF\xBB\xBF", PG_MIN(strlen(text), 3)) == 0 && strlen(text) >= 3) text += 3;   /* Notepad's BOM */
    while (*text) {
        char line[512];
        size_t len = strcspn(text, "\r\n");
        p.line++;
        if (len >= sizeof line) return fail(&p, "line too long");
        memcpy(line, text, len);
        line[len] = 0;
        while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t')) line[--len] = 0;
        if (!parse_line(&p, line)) return false;
        text += strcspn(text, "\r\n");
        if (text[0] == '\r' && text[1] == '\n') text += 2;
        else if (*text) text++;
    }
    if (!close_block(&p) || !resolve_after(&p) || !check_rings(&p)) return false;
    if (p.book->riddle_count == 0) p.book->riddles[p.book->riddle_count++] = SPARE_RIDDLE;
    p.book->hash = hash_book(p.book);
    current = 1 - current;
    return true;
}

int quest_book_find(const char *key)
{
    const QuestBook *b = quest_book();
    for (u32 i = 0; i < b->quest_count; ++i) if (same_word(b->quests[i].key, key)) return (int)i;
    return -1;
}

void quest_book_clear(void) { quest_book_parse("", NULL, 0); }

const QuestBook *quest_book(void)
{
    if (books[current].riddle_count == 0) quest_book_clear();   /* nothing read yet */
    return &books[current];
}
