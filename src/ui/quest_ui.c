#include "quest_ui.h"
#include "popup.h"
#include "ui.h"
#include "village_ui.h"
#include "../render/vfx.h"   /* puzzle_piece_color */
#include "../sim/altar.h"
#include "../sim/ladder.h"
#include "../world/sites.h"
#include "../world/world.h"

#include <math.h>
#include <raymath.h>
#include <stdio.h>
#include <string.h>

static const Color TEXT      = { 214, 202, 178, 255 };
static const Color TEXT_DIM  = { 150, 140, 122, 255 };
static const Color TEXT_GOOD = { 140, 226, 140, 255 };
static const Color TEXT_BAD  = { 226, 122, 100, 255 };

#define TRACKED_MAX  3
#define TRACKER_SECONDS 7.0f
#define NEAR_ENOUGH  14.0f   /* metres: no needle to a place in plain sight */

/* -------------------------------------------------- where a goal could be met
 *
 * Every tracked goal gets a needle to the nearest place that would do. The
 * candidates are the cells of one of the world's grids around the mage, and
 * placing a site or a puzzle is not free, so a search looks at a few cells
 * per frame and shows its result when it is through. */

typedef struct Search {
    int   quest, step;       /* what it is for; quest -1 = unused */
    u64   seed;
    i32   cell_x, cell_z;    /* where the scan began */
    int   next;
    bool  hit, best_hit;     /* the finished result; the running one */
    float x, z;
    float best_x, best_z, best_d;
} Search;

static Search searches[TRACKED_MAX];

#define LAND_CELL_SHIFT 6    /* 64 m: samples of biomes and corruption */

typedef struct Grid { int shift, reach, per_frame; } Grid;

static SiteKind site_kind_of(QuestLand land)
{
    switch (land) {
    case QUEST_LAND_RUIN:    return SITE_RUIN;
    case QUEST_LAND_CASTLE:  return SITE_CASTLE;
    case QUEST_LAND_CRYPT:
    case QUEST_LAND_DUNGEON: return SITE_CRYPT;
    case QUEST_LAND_VILLAGE: return SITE_VILLAGE;
    case QUEST_LAND_TOWN:    return SITE_TOWN;
    default:                 return SITE_NONE;
    }
}

/* Which grid to search for a goal; reach 0 = there is no place to point at. */
static Grid goal_grid(const QuestGoal *g)
{
    switch ((QuestVerb)g->verb) {
    case QUEST_SOLVE: return g->subject == PUZZLE_RIDDLE ? (Grid){ SITE_CELL_SHIFT, 3, 1 } : (Grid){ WORLD_ENCOUNTER_CELL_SHIFT, 7, 3 };
    case QUEST_CLEAR: return (Grid){ WORLD_ENCOUNTER_CELL_SHIFT, 5, 3 };
    case QUEST_VISIT:
        if (g->subject == QUEST_LAND_ALTAR || g->subject == QUEST_LAND_CAMP) return (Grid){ LAND_CELL_SHIFT, 1, 9 };
        if (site_kind_of((QuestLand)g->subject) != SITE_NONE) return (Grid){ SITE_CELL_SHIFT, 7, 2 };
        return (Grid){ LAND_CELL_SHIFT, 12, 12 };
    default: return (Grid){ 0 };
    }
}

static bool land_at(const SimState *sim, QuestLand land, fx x, fx z)
{
    CorruptionSample c;
    switch (land) {
    case QUEST_LAND_MOOR:     return world_biome(sim->world_seed, x, z) == WORLD_BIOME_MOOR;
    case QUEST_LAND_GROVE:    return world_biome(sim->world_seed, x, z) == WORLD_BIOME_GROVE;
    case QUEST_LAND_THICKET:  return world_biome(sim->world_seed, x, z) == WORLD_BIOME_THICKET;
    case QUEST_LAND_WOODLAND: return world_biome(sim->world_seed, x, z) == WORLD_BIOME_WOODLAND;
    case QUEST_LAND_BLIGHT:
    case QUEST_LAND_HEX:
        c = world_corruption(sim->world_seed, x, z);
        return c.kind == (land == QUEST_LAND_HEX ? CORRUPTION_HEX : CORRUPTION_BLIGHT) && c.strength > FX_HALF;
    default: return false;
    }
}

/* Does the cell hold a place for this goal, and where? */
static bool goal_place(const SimState *sim, const QuestGoal *g, const QuestProgress *p, i32 cx, i32 cz, fx *x, fx *z)
{
    u64 seed = sim->world_seed;
    if (g->verb == QUEST_SOLVE) {
        PuzzleSite site = g->subject == PUZZLE_RIDDLE ? puzzle_at_site(seed, cx, cz) : puzzle_in_arena(seed, cx, cz);
        if (site.kind == PUZZLE_NONE || (g->subject != PUZZLE_NONE && g->subject != site.kind)) return false;
        *x = site.x;
        *z = site.z;
        return !sim_puzzle_solved(sim, &site);
    }
    if (g->verb == QUEST_CLEAR) {
        WorldEncounter e = world_encounter(seed, cx, cz);
        if (e.kind == WORLD_ENCOUNTER_NONE || e.kind == WORLD_ENCOUNTER_PUZZLE || (g->subject != 0 && g->subject != e.kind)) return false;
        *x = e.x;
        *z = e.z;
        return sim_encounter_state(sim, cx, cz) != ENCOUNTER_STATE_CLEARED;
    }
    QuestLand land = (QuestLand)g->subject;
    if (land == QUEST_LAND_CAMP) { *x = *z = 0; return true; }
    if (land == QUEST_LAND_ALTAR) {
        Altar a;
        const Entity *mage = sim_player(sim);
        if (!altar_nearest(seed, mage->pos.x, mage->pos.z, &a)) return false;
        *x = a.x;
        *z = a.z;
        return true;
    }
    SiteKind kind = site_kind_of(land);
    if (kind != SITE_NONE) {
        Site s = world_site(seed, cx, cz);
        if (s.kind != kind || (p->marked && p->mark_x == cx && p->mark_z == cz)) return false;
        *x = s.x;
        *z = s.z;
        return true;
    }
    *x = (cx << (FX_SHIFT + LAND_CELL_SHIFT)) + FX_INT(32);
    *z = (cz << (FX_SHIFT + LAND_CELL_SHIFT)) + FX_INT(32);
    return land_at(sim, land, *x, *z);
}

static void search_step(Search *f, const SimState *sim, int quest)
{
    const QuestProgress *p = &sim->quests.quest[quest];
    const QuestGoal *g = &quest_book()->quests[quest].goals[p->step];
    if (f->quest != quest || f->step != p->step || f->seed != sim->seed)
        *f = (Search){ .quest = quest, .step = p->step, .seed = sim->seed };
    Grid grid = goal_grid(g);
    if (grid.reach == 0 || sim->dungeon.active) { f->hit = false; f->next = 0; return; }
    if (g->verb == QUEST_VISIT && site_kind_of((QuestLand)g->subject) == SITE_CRYPT && ladder_leads_below(sim) && sim->ladder_lair) {
        f->hit = true;   /* where the ladder's light stands: one crypt to look for, not two */
        f->x = fx_to_float(sim->ladder_lair_x);
        f->z = fx_to_float(sim->ladder_lair_z);
        return;
    }

    Vec3fx at = sim_player(sim)->pos;
    if (f->next == 0) {
        f->cell_x = at.x >> (FX_SHIFT + grid.shift);
        f->cell_z = at.z >> (FX_SHIFT + grid.shift);
        f->best_hit = false;
    }
    int side = 2 * grid.reach + 1;
    for (int k = 0; k < grid.per_frame && f->next < side * side; ++k, ++f->next) {
        fx x, z;
        if (!goal_place(sim, g, p, f->cell_x + f->next % side - grid.reach, f->cell_z + f->next / side - grid.reach, &x, &z)) continue;
        float dx = fx_to_float(x - at.x), dz = fx_to_float(z - at.z), d = dx * dx + dz * dz;
        if (f->best_hit && d >= f->best_d) continue;
        f->best_hit = true;
        f->best_d = d;
        f->best_x = fx_to_float(x);
        f->best_z = fx_to_float(z);
    }
    if (f->next < side * side) return;
    f->next = 0;   /* and again: the mage walks on, places get used up */
    f->hit = f->best_hit;
    f->x = f->best_x;
    f->z = f->best_z;
}

/* ---------------------------------------------------------------- tracker */

/* Is this about the puzzle the mage stands before? */
static bool at_hand(const SimState *sim, const QuestGoal *g)
{
    const PuzzleState *z = &sim->puzzle;
    return g->verb == QUEST_SOLVE && z->site.kind != PUZZLE_NONE && !z->solved && (g->subject == PUZZLE_NONE || g->subject == z->site.kind);
}

/* The quests worth showing: those about the puzzle at hand first, then in order. */
static int pick_tracked(const SimState *sim, int out[TRACKED_MAX], int *active)
{
    const QuestBook *book = quest_book();
    int n = 0;
    *active = 0;
    for (int pass = 0; pass < 2; ++pass)
        for (u32 i = 0; i < book->quest_count; ++i) {
            const QuestProgress *p = &sim->quests.quest[i];
            if (p->status != QUEST_ACTIVE) continue;
            const QuestGoal *g = &book->quests[i].goals[p->step];
            if (at_hand(sim, g) != (pass == 0)) continue;
            ++*active;
            if (n < TRACKED_MAX) out[n++] = (int)i;
        }
    return n;
}

static const char *goal_count_text(const QuestGoal *g, const QuestProgress *p)
{
    if (g->count <= 1) return "";
    return TextFormat(" (%u/%u)", (unsigned)p->count, (unsigned)g->count);
}

/* Title, goal and the way there, right-aligned. Returns the y below. */
static int tracker_entry(const UiArt *art, const char *title, const char *goal, bool placed, float dx, float dz, float look, int y, float a)
{
    const int s = ui_scale(), right = GetScreenWidth() - 10 * s;
    ui_text_shadowed(art, title, right - ui_text_width(art, title, 1), y, 1, ColorAlpha(UI_GOLD, a));
    y = ui_text_block(art, goal, right, y + ui_line_height(art), 172 * s, UI_ALIGN_RIGHT, ColorAlpha(TEXT, a));
    const float d = sqrtf(dx * dx + dz * dz);
    if (placed && d >= NEAR_ENOUGH) {
        const char *far_text = TextFormat("%d m", (int)(d / 5.0f + 0.5f) * 5);
        const int w = ui_text_width(art, far_text, 1);
        ui_text_shadowed(art, far_text, right - w, y, 1, ColorAlpha(TEXT_DIM, a));
        ui_needle(right - w - 9 * s, y + ui_text_height(art, 1) / 2, atan2f(dx, -dz) - look, ColorAlpha(UI_GOLD, a));
        y += ui_line_height(art);
    }
    return y + 5 * s;
}

/* Each goal shows for a while when it moves on, then leaves the view free. */
static void draw_tracker(const UiArt *art, const SimState *sim, Camera3D cam, const int *tracked, int n, int active, int y)
{
    static Reveal quest_shown[QUEST_MAX], errand_shown[VILLAGE_ERRANDS], more_shown;
    const Vector3 ahead = Vector3Subtract(cam.target, cam.position);
    const float look = atan2f(ahead.x, -ahead.z);
    const float x = fx_to_float(sim_player(sim)->pos.x), z = fx_to_float(sim_player(sim)->pos.z);

    for (int i = 0; i < n; ++i) {
        const QuestDef *q = &quest_book()->quests[tracked[i]];
        const QuestProgress *p = &sim->quests.quest[tracked[i]];
        const QuestGoal *g = &q->goals[p->step];
        const float a = popup_reveal(&quest_shown[tracked[i]], (u64)p->step << 32 | p->count, TRACKER_SECONDS, REVEAL_SILENT);
        if (a <= 0.0f) continue;
        const Search *f = &searches[i];
        const bool here = at_hand(sim, g);
        char goal[QUEST_LINE_LEN + 32];
        snprintf(goal, sizeof goal, "%s%s", g->text, goal_count_text(g, p));
        y = tracker_entry(art, q->title, goal, f->hit || here, (here ? fx_to_float(sim->puzzle.site.x) : f->x) - x,
                          (here ? fx_to_float(sim->puzzle.site.z) : f->z) - z, look, y, a);
    }
    /* the villagers' errands, the newest first */
    int errands = 0;
    for (int k = VILLAGE_ERRANDS - 1; k >= 0 && n + errands < TRACKED_MAX + 1; --k) {
        const Errand *e = &sim->villages.errand[k];
        if (e->kind == ERRAND_NONE || e->step >= ERRAND_DONE) continue;
        ++errands;
        char title[96], goal[160];
        ui_errand_title(sim, e, title, sizeof title);
        const float a = popup_reveal(&errand_shown[k], popup_hash(title) + e->step, TRACKER_SECONDS, REVEAL_SILENT);
        if (a <= 0.0f) continue;
        ui_errand_goal(sim, e, goal, sizeof goal);
        fx gx, gz;
        village_errand_goal(e, &gx, &gz);
        y = tracker_entry(art, title, goal, true, fx_to_float(gx) - x, fx_to_float(gz) - z, look, y, a);
    }
    const float a = popup_reveal(&more_shown, 0, TRACKER_SECONDS, REVEAL_SILENT);   /* only when the player asks (H) */
    const char *more = TextFormat("noch %d im Tagebuch", active - n);
    if (a > 0.0f && active > n) ui_text_shadowed(art, more, GetScreenWidth() - 10 * ui_scale() - ui_text_width(art, more, 1), y, 1, ColorAlpha(TEXT_DIM, a));
}

/* ---------------------------------------------------------------- banners */

static void reward_text(const QuestDef *q, char *out, size_t size)
{
    static const char *const RARITY[RARITY_COUNT] = { "grün", "blau", "violett" };
    size_t n = 0;
    out[0] = 0;
#define ADD(...) do { n += (size_t)snprintf(out + n, size - n, __VA_ARGS__); if (n >= size) return; } while (0)
    if (q->gold)       ADD("%u Gold", (unsigned)q->gold);
    if (q->items == 1) ADD("%s1 Fund (mind. %s)", n ? ", " : "", RARITY[q->item_rarity]);
    if (q->items > 1)  ADD("%s%u Funde (mind. %s)", n ? ", " : "", (unsigned)q->items, RARITY[q->item_rarity]);
    if (q->runes)      ADD("%s%u %s", n ? ", " : "", (unsigned)q->runes, q->runes == 1 ? "Rune" : "Runen");
    if (q->relics)     ADD("%s%u %s", n ? ", " : "", (unsigned)q->relics, q->relics == 1 ? "Relikt" : "Relikte");
#undef ADD
}

/* An errand moved on: taken, half done, done or lost. */
static void errand_banner(const SimState *sim, const SimEvent *ev)
{
    if (ev->amount < 0 || ev->amount >= VILLAGE_ERRANDS) return;
    const Errand *e = &sim->villages.errand[ev->amount];
    const ErrandStep step = (ErrandStep)ev->flags;
    char title[96], goal[160];
    ui_errand_title(sim, e, title, sizeof title);
    ui_errand_goal(sim, e, goal, sizeof goal);
    popup_banner(POPUP_WAITS, step == ERRAND_AWAY ? "Neuer Auftrag" : step == ERRAND_BACK ? "Weiter" : step == ERRAND_DONE ? "Auftrag erledigt" : "Auftrag gescheitert",
                 title, goal, step == ERRAND_DONE ? TEXT_GOOD : step == ERRAND_FAILED ? TEXT_BAD : UI_GOLD);
}

/* The banner says what to do or what it paid; the story is in the journal. */
static void quest_banner(const SimState *sim, const SimEvent *ev)
{
    if (ev->amount < 0 || (u32)ev->amount >= quest_book()->quest_count) return;
    const QuestDef *q = &quest_book()->quests[ev->amount];
    const u8 step = sim->quests.quest[ev->amount].step;
    char pay[160];
    reward_text(q, pay, sizeof pay);
    switch ((QuestEvent)ev->flags) {
    case QUEST_EVENT_STARTED: popup_banner(POPUP_WAITS, "Neue Quest", q->title, q->goals[0].text, UI_GOLD); break;
    case QUEST_EVENT_DONE:    popup_banner(POPUP_WAITS, "Quest geschafft", q->title, pay, TEXT_GOOD); break;
    default:                  popup_banner(POPUP_WAITS, q->title, q->goals[step < q->goal_count ? step : 0].text, NULL, UI_GOLD); break;
    }
}

static void read_banners(const SimState *sim)
{
    static EventCursor cursor;
    for (const SimEvent *ev; (ev = popup_next_event(sim, &cursor)) != NULL;) {
        if (ev->type == SIM_EVENT_ERRAND) errand_banner(sim, ev);
        if (ev->type == SIM_EVENT_QUEST)  quest_banner(sim, ev);
    }
}

/* ------------------------------------------------------- words at a puzzle */

#define WORDS_RADIUS  15.0f
#define WORDS_WIDTH   320      /* art pixels */
#define RULES_SECONDS 12.0     /* how long the rules stay up */

static const char *const ELEMENT[DAMAGE_TYPE_COUNT] = { "Körperlich", "Nekrotisch", "Blitz", "Feuer", "Kälte" };

/* The plates drawn so far this frame: a later one moves up out of their way. */
typedef struct Plates { Rectangle rect[PUZZLE_MAX_PIECES]; int count; } Plates;

/* A small plate with text over a point in the world. */
static void draw_label(const UiArt *art, Plates *plates, Camera3D cam, Vector3 at, const char *text, const char *below, Color c)
{
    Vector3 to = Vector3Subtract(at, cam.position);
    if (Vector3DotProduct(to, Vector3Subtract(cam.target, cam.position)) <= 0.0f) return;
    Vector2 p = GetWorldToScreen(at, cam);
    int s = ui_scale(), w = ui_text_width(art, text, 1), h = ui_text_height(art, 1);
    if (below && ui_text_width(art, below, 1) > w) w = ui_text_width(art, below, 1);
    int x = (int)p.x, y = (int)p.y;
    Rectangle plate = { (float)(x - w / 2 - 4 * s), (float)(y - 2 * s), (float)(w + 8 * s), (float)(h * (below ? 2 : 1) + (below ? 6 : 4) * s) };
    for (int i = 0; i < plates->count; ++i)
        if (CheckCollisionRecs(plate, plates->rect[i])) { plate.y = plates->rect[i].y - plate.height - (float)s; i = -1; }
    if (plate.y < (float)popup_banner_bottom()) return;   /* somebody is telling a quest there */
    if (plates->count < PUZZLE_MAX_PIECES) plates->rect[plates->count++] = plate;
    y = (int)plate.y + 2 * s;
    DrawRectangleRec(plate, (Color){ 12, 10, 14, 170 });
    ui_text(art, text, x - ui_text_width(art, text, 1) / 2, y, 1, c);
    if (below) ui_text(art, below, x - ui_text_width(art, below, 1) / 2, y + h + 2 * s, 1, TEXT_DIM);
}

static Vector3 over_stone(const SimState *sim, const PuzzlePiece *p, float up)
{
    return (Vector3){ fx_to_float(p->x), fx_to_float(world_height(sim->world_seed, p->x, p->z)) + up, fx_to_float(p->z) };
}

/* What the puzzle asks for, and how far along it is. */
static const char *puzzle_words(const PuzzleState *z, char *progress, size_t size)
{
    progress[0] = 0;
    u32 lit = 0;
    switch ((PuzzleKind)z->site.kind) {
    case PUZZLE_BRAZIERS:
        for (u32 i = 0; i < z->count; ++i) lit += z->piece[i] ? 1u : 0u;
        snprintf(progress, size, "%u von %u brennen", lit, (unsigned)z->count);
        return "Ein Treffer wendet eine Schale und ihre beiden Nachbarn. Alle müssen zugleich brennen.";
    case PUZZLE_CHANT:
        if (z->phase == PUZZLE_PHASE_SONG) snprintf(progress, size, "Runde %u von %d: hör zu", z->round + 1u, PUZZLE_CHANT_ROUNDS);
        else snprintf(progress, size, "Runde %u von %d: Ton %u von %u", z->round + 1u, PUZZLE_CHANT_ROUNDS, z->step + 1u, (unsigned)(PUZZLE_CHANT_FIRST + z->round));
        return "Merk dir das Lied und schlage die Steine in derselben Reihenfolge an. Der Stein in der Mitte singt es noch einmal.";
    case PUZZLE_MIRRORS:
        return "Jeder Treffer dreht einen Spiegel ein Stück weiter. Führe das Licht in den Kristall.";
    case PUZZLE_SEALS:
        for (u32 i = 0; i < z->count; ++i) lit += z->piece[i] ? 1u : 0u;
        snprintf(progress, size, "%u von %u leuchten", lit, (unsigned)z->count);
        return "Jedes Siegel hört nur auf seine Schadensart und erlischt bald wieder. Alle drei müssen zugleich leuchten.";
    default:
        return "";
    }
}

static void draw_puzzle_words(const UiArt *art, const SimState *sim, Camera3D cam)
{
    static const char *const TITLE[PUZZLE_KIND_COUNT] = { "", "Feuerkreis", "Lied der Steine", "Weg des Lichts", "Drei Siegel", "Der Stein fragt" };
    const PuzzleState *z = &sim->puzzle;
    if (z->site.kind == PUZZLE_NONE || z->solved || sim->dungeon.active) return;
    const Entity *mage = sim_player(sim);
    float dx = fx_to_float(z->site.x - mage->pos.x), dz = fx_to_float(z->site.z - mage->pos.z);
    if (dx * dx + dz * dz > WORDS_RADIUS * WORDS_RADIUS) return;

    PuzzleLayout l;
    puzzle_layout(&z->site, &l);
    const QuestBook *book = quest_book();
    u8 answer_of[PUZZLE_ANSWERS] = { 0 };
    const QuestRiddle *riddle = NULL;
    if (z->site.kind == PUZZLE_RIDDLE) riddle = &book->riddles[puzzle_riddle(&z->site, z->attempt, book->riddle_count, answer_of)];

    bool quiet = z->asleep || z->phase == PUZZLE_PHASE_LOCKED;
    u32 order[PUZZLE_MAX_PIECES];   /* the nearest first: its label keeps its place */
    float far[PUZZLE_MAX_PIECES];
    for (u32 i = 0; i < l.count; ++i) {
        float d = Vector3DistanceSqr(over_stone(sim, &l.piece[i], 0.0f), cam.position);
        u32 k = i;
        for (; k > 0 && far[k - 1] > d; --k) { far[k] = far[k - 1]; order[k] = order[k - 1]; }
        far[k] = d;
        order[k] = i;
    }
    Plates plates = { 0 };
    for (u32 k = 0; k < l.count; ++k) {
        u32 i = order[k];
        const PuzzlePiece *p = &l.piece[i];
        if (p->kind == PIECE_ANSWER && riddle && !quiet)
            draw_label(art, &plates, cam, over_stone(sim, p, 2.15f), riddle->answer[answer_of[i]], NULL, TEXT);
        if (p->kind == PIECE_SEAL)
            draw_label(art, &plates, cam, over_stone(sim, p, 2.35f), ELEMENT[p->element],
                       z->piece[i] ? TextFormat("noch %u s", (z->glow[i] + SIM_TICK_RATE - 1u) / SIM_TICK_RATE) : NULL,
                       puzzle_piece_color(PUZZLE_SEALS, i, p->element));
    }

    char progress[64];
    const char *words = puzzle_words(z, progress, sizeof progress);
    Color c = TEXT;
    if (z->asleep) {
        words = "Die Steine schweigen, solange in der Nähe gekämpft wird.";
        progress[0] = 0;
        c = TEXT_DIM;
    } else if (z->phase == PUZZLE_PHASE_LOCKED) {
        words = z->site.kind == PUZZLE_RIDDLE ? "Falsch. Der Wald hat es gehört. Gleich stellt der Stein eine neue Frage."
                                              : "Falscher Ton. Der Wald hat es gehört. Gleich beginnt ein neues Lied.";
        c = TEXT_BAD;
        progress[0] = 0;
    } else if (riddle) {
        words = riddle->text;
    }
    /* the rules are read once; after that they would only be in the way */
    static struct { i32 cell_x, cell_z; u8 kind; double since; } read;
    if (read.kind != z->site.kind || read.cell_x != z->site.cell_x || read.cell_z != z->site.cell_z) {
        read.kind = z->site.kind;
        read.cell_x = z->site.cell_x;
        read.cell_z = z->site.cell_z;
        read.since = GetTime();
    }
    bool rules = !riddle && !quiet;
    float a = rules ? Clamp((float)(read.since + RULES_SECONDS - GetTime()), 0.0f, 1.0f) : 1.0f;

    int s = ui_scale(), lh = ui_line_height(art), cx = GetScreenWidth() / 2;
    int y = GetScreenHeight() - (sim->player.perk_pending ? 84 : 68) * s;
    if (!quiet && sim_puzzle_in_reach(sim) >= 0) {
        const char *touch = "Berühren, oder triff den Stein mit einem Zauber";
        y -= lh;
        ui_text_shadowed(art, touch, cx - ui_text_width(art, touch, 1) / 2, y, 1, TEXT_DIM);
    }
    if (a > 0.0f) {
        y -= ui_text_block_height(art, words, WORDS_WIDTH * s);
        ui_text_block(art, words, cx, y, WORDS_WIDTH * s, UI_ALIGN_CENTRE, ColorAlpha(c, a));
    }
    y -= lh;
    const char *title = TITLE[z->site.kind];
    if (!progress[0]) {
        ui_text_shadowed(art, title, cx - ui_text_width(art, title, 1) / 2, y, 1, UI_GOLD);
        return;
    }
    int gap = 10 * s, x = cx - (ui_text_width(art, title, 1) + gap + ui_text_width(art, progress, 1)) / 2;
    ui_text_shadowed(art, title, x, y, 1, UI_GOLD);
    ui_text_shadowed(art, progress, x + ui_text_width(art, title, 1) + gap, y, 1, puzzle_piece_color((PuzzleKind)z->site.kind, 4, DAMAGE_NECROTIC));
}

/* --------------------------------------------------------------------- hud */

void quest_ui_hud(const UiArt *art, const SimState *sim, Camera3D cam, QuestHud show)
{
    int tracked[TRACKED_MAX], active;
    int n = pick_tracked(sim, tracked, &active);
    for (int i = 0; i < n; ++i) search_step(&searches[i], sim, tracked[i]);
    read_banners(sim);
    if (show.words) draw_puzzle_words(art, sim, cam);
    if (show.tracker) draw_tracker(art, sim, cam, tracked, n, active, show.top);
}

/* ----------------------------------------------------------------- journal */

/* One quest: title, story, its steps so far. Returns the y below. */
static int journal_quest(const UiArt *art, const SimState *sim, int quest, int x, int y, int width)
{
    const QuestDef *q = &quest_book()->quests[quest];
    const QuestProgress *p = &sim->quests.quest[quest];
    bool done = p->status == QUEST_DONE;
    int s = ui_scale(), lh = ui_line_height(art);
    ui_text(art, q->title, x, y, 1, done ? TEXT : UI_GOLD);
    y += lh;
    if (q->from[0]) { ui_text(art, q->from, x, y, 1, TEXT_DIM); y += lh; }
    if (done) return ui_text_block(art, q->done, x, y, width, UI_ALIGN_LEFT, TEXT_DIM) + 8 * s;

    y = ui_text_block(art, q->text, x, y, width, UI_ALIGN_LEFT, TEXT_DIM);
    for (int k = 0; k <= p->step; ++k) {   /* what comes later stays a surprise */
        bool now = k == p->step;
        DrawRectangle(x + 2 * s, y + 3 * s, 4 * s, 4 * s, now ? UI_GOLD : TEXT_GOOD);
        const char *line = now ? TextFormat("%s%s", q->goals[k].text, goal_count_text(&q->goals[k], p)) : q->goals[k].text;
        y = ui_text_block(art, line, x + 12 * s, y, width - 12 * s, UI_ALIGN_LEFT, now ? TEXT : TEXT_GOOD);
    }
    char pay[160];
    reward_text(q, pay, sizeof pay);
    if (pay[0]) { ui_text(art, TextFormat("Lohn: %s", pay), x, y, 1, TEXT_DIM); y += lh; }
    return y + 8 * s;
}

/* An errand from a villager: who asked, what they asked, how it went. */
static int journal_errand(const UiArt *art, const SimState *sim, const Errand *e, int x, int y, int width)
{
    int s = ui_scale(), lh = ui_line_height(art);
    bool open = e->step < ERRAND_DONE;
    char title[96], goal[160], town[40];
    ui_errand_title(sim, e, title, sizeof title);
    ui_errand_goal(sim, e, goal, sizeof goal);
    Site home = world_site(sim->world_seed, e->cell_x, e->cell_z);
    if (site_is_settlement(&home)) world_settlement_name(&home, town, sizeof town);
    else snprintf(town, sizeof town, "?");
    ui_text(art, title, x, y, 1, open ? UI_GOLD : TEXT);
    y += lh;
    ui_text(art, TextFormat("Auftrag aus %s", town), x, y, 1, TEXT_DIM);
    y += lh;
    if (open) DrawRectangle(x + 2 * s, y + 3 * s, 4 * s, 4 * s, UI_GOLD);
    y = ui_text_block(art, goal, x + (open ? 12 * s : 0), y, width - (open ? 12 * s : 0), UI_ALIGN_LEFT, open ? TEXT : e->step == ERRAND_FAILED ? TEXT_BAD : TEXT_DIM);
    if (open && e->gold) { ui_text(art, TextFormat("Lohn: %u Gold", (unsigned)e->gold), x, y, 1, TEXT_DIM); y += lh; }
    return y + 8 * s;
}

static int journal_column(const UiArt *art, const SimState *sim, QuestStatus status, const char *none, Rectangle area, int scroll)
{
    int top = (int)area.y - scroll, y = top;
    for (u32 i = 0; i < quest_book()->quest_count; ++i)
        if (sim->quests.quest[i].status == status) y = journal_quest(art, sim, (int)i, (int)area.x, y, (int)area.width);
    for (int k = VILLAGE_ERRANDS - 1; k >= 0; --k) {
        const Errand *e = &sim->villages.errand[k];
        if (e->kind != ERRAND_NONE && (e->step < ERRAND_DONE) == (status == QUEST_ACTIVE)) y = journal_errand(art, sim, e, (int)area.x, y, (int)area.width);
    }
    if (y == top) ui_text_block(art, none, (int)area.x, y, (int)area.width, UI_ALIGN_LEFT, TEXT_DIM);
    return y - top;
}

void quest_ui_journal(const UiArt *art, const SimState *sim)
{
    static float scroll;
    int s = ui_scale(), sw = GetScreenWidth(), sh = GetScreenHeight();
    DrawRectangle(0, 0, sw, sh, ColorAlpha(BLACK, 0.6f));
    int pw = PG_MIN(sw - 40 * s, 560 * s), ph = sh - 40 * s, px = (sw - pw) / 2, py = (sh - ph) / 2;
    ui_npatch(art, UI_PANEL, 20, (Rectangle){ (float)px, (float)py, (float)pw, (float)ph });

    int inset = 22 * s, gap = 24 * s, column = (pw - 2 * inset - gap) / 2;
    int x = px + inset, y = py + 18 * s;
    u32 done = 0;
    for (u32 i = 0; i < quest_book()->quest_count; ++i) done += sim->quests.quest[i].status == QUEST_DONE ? 1u : 0u;
    ui_text(art, "Tagebuch", x, y, 2, UI_GOLD);
    const char *tally = TextFormat("Quests: %u von %u   Aufträge: %u   Rätsel: %u", (unsigned)done, (unsigned)quest_book()->quest_count, (unsigned)sim->villages.errands_done, (unsigned)sim->puzzle.solved_count);
    ui_text(art, tally, px + pw - inset - ui_text_width(art, tally, 1), y + 8 * s, 1, TEXT_DIM);
    y += 32 * s;
    ui_text(art, "Offen", x, y, 1, TEXT);
    ui_text(art, "Geschafft", x + column + gap, y, 1, TEXT);
    y += 16 * s;

    Rectangle left = { (float)x, (float)y, (float)column, (float)(py + ph - 38 * s - y) };
    Rectangle right = left;
    right.x += (float)(column + gap);
    BeginScissorMode((int)left.x, (int)left.y, (int)(right.x + right.width - left.x), (int)left.height);
    int tall = journal_column(art, sim, QUEST_ACTIVE, "Gerade ruft dich nichts. Geh tiefer in den Wald.", left, (int)scroll);
    int tall_done = journal_column(art, sim, QUEST_DONE, "Noch nichts.", right, (int)scroll);
    EndScissorMode();
    float most = (float)PG_MAX(tall, tall_done) - left.height;
    scroll = Clamp(scroll - GetMouseWheelMove() * 24.0f * (float)s, 0.0f, most > 0.0f ? most : 0.0f);
    if (most > 0.0f) ui_text(art, "Mausrad blättert", x, py + ph - 28 * s, 1, TEXT_DIM);
}
