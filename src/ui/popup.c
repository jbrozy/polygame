#include "popup.h"

#include <math.h>
#include <raymath.h>
#include <stdio.h>
#include <string.h>

#define SECONDS(s)      ((u32)((s) * (float)SIM_TICK_RATE))
#define FADE_IN         SECONDS(0.15f)
#define FADE_OUT        SECONDS(0.5f)

#define TOAST_MAX       12
#define TOAST_SHOWN     4
#define TOAST_HOLD      SECONDS(3.5f)
#define TOAST_HOLD_BUSY SECONDS(1.8f)    /* while others wait */

#define BANNER_MAX      6
#define BANNER_WIDTH    250              /* art pixels, the text inside */
#define BANNER_TOP      31
#define BANNER_READ     SECONDS(1.5f)

#define PROMPT_MAX      6
#define PEEK_HOLD       SECONDS(6.0f)
#define EVENT_FRESH     SECONDS(3.0f)

static const Color TEXT     = { 214, 202, 178, 255 };
static const Color TEXT_DIM = { 150, 140, 122, 255 };
static const Color CARD     = { 14, 11, 16, 200 };

typedef struct Toast {
    u64   key;
    char  text[112];
    Color color;
    u32   count, since;
    bool  up;
} Toast;

typedef struct Banner {
    char  head[64], title[112], text[224];
    Color color;
} Banner;

typedef struct Prompt {
    char  text[112];
    Color color;
    float alpha;
} Prompt;

static struct {
    u64    seed;
    u32    tick;          /* the sim's, last frame */
    u32    run;           /* counts runs: 0 is none yet */
    u32    clock;         /* ticks with a free view of the HUD; never goes back */
    u32    peek_since;
    bool   peek;
    Toast  toasts[TOAST_MAX];
    int    toast_count;
    Banner banners[BANNER_MAX];
    int    banner_count;
    u32    banner_since, banner_hold;
    int    banner_bottom;
    Prompt prompts[PROMPT_MAX];
    int    prompt_count;
} pop;

static float fade(u32 since, u32 hold)
{
    u32 age = pop.clock - since;
    if (age >= hold) return 0.0f;
    return Clamp(fminf((float)(age + 1u) / (float)FADE_IN, (float)(hold - age) / (float)FADE_OUT), 0.0f, 1.0f);
}

void popup_frame(const SimState *sim, bool covered)
{
    bool restarted = sim->tick + SECONDS(1.0f) < pop.tick || (sim->tick == 0 && pop.tick > 0);
    if (pop.run == 0 || pop.seed != sim->seed || restarted) {
        u32 run = pop.run + 1u;
        memset(&pop, 0, sizeof pop);
        pop.run = run;
        pop.seed = sim->seed;
    } else if (!covered && sim->tick > pop.tick) {
        pop.clock += sim->tick - pop.tick;
    }
    pop.tick = sim->tick;
    pop.prompt_count = 0;
    if (pop.peek && pop.clock - pop.peek_since >= PEEK_HOLD) pop.peek = false;
}

u64 popup_hash(const char *text)
{
    u64 h = 14695981039346656037ull;
    while (*text) h = (h ^ (unsigned char)*text++) * 1099511628211ull;
    return h;
}

/* ----------------------------------------------------------------- events */

const SimEvent *popup_next_event(const SimState *sim, EventCursor *cursor)
{
    if (cursor->run != pop.run) *cursor = (EventCursor){ .run = pop.run };
    if (cursor->seen > sim->event_count) cursor->seen = sim->event_count;
    if (sim->event_count - cursor->seen > SIM_MAX_EVENTS) cursor->seen = sim->event_count - SIM_MAX_EVENTS;
    while (cursor->seen < sim->event_count) {
        const SimEvent *ev = &sim->events[cursor->seen++ % SIM_MAX_EVENTS];
        if (sim->tick - ev->tick <= EVENT_FRESH) return ev;
    }
    return NULL;
}

/* ---------------------------------------------------------------- reveals */

void popup_peek(void)
{
    pop.peek = !pop.peek;
    pop.peek_since = pop.clock;
}

float popup_reveal(Reveal *r, u64 value, float seconds, RevealStart start)
{
    if (r->run != pop.run) {
        *r = (Reveal){ .run = pop.run, .since = pop.clock, .value = value, .on = start == REVEAL_AT_START };
    } else if (r->value != value) {
        bool up = r->on && fade(r->since, SECONDS(seconds)) > 0.0f;
        r->value = value;
        r->since = up && pop.clock >= FADE_IN ? pop.clock - FADE_IN : pop.clock;   /* no second fade-in */
        r->on = true;
    }
    float a = r->on ? fade(r->since, SECONDS(seconds)) : 0.0f;
    return pop.peek ? fmaxf(a, fade(pop.peek_since, PEEK_HOLD)) : a;
}

bool popup_reveal_again(Reveal *r, float seconds)
{
    if (pop.peek || (r->run == pop.run && r->on && fade(r->since, SECONDS(seconds)) > 0.0f)) return false;
    r->run = pop.run;
    r->since = pop.clock;
    r->on = true;
    return true;
}

/* ----------------------------------------------------------------- toasts */

static void toast_drop(int i)
{
    memmove(&pop.toasts[i], &pop.toasts[i + 1], sizeof pop.toasts[0] * (size_t)(--pop.toast_count - i));
}

void popup_toast(const char *key, const char *text, Color c)
{
    u64 id = popup_hash(key ? key : text);
    for (int i = 0; i < pop.toast_count; ++i) {
        Toast *t = &pop.toasts[i];
        if (t->key != id) continue;
        t->count++;
        t->color = c;
        snprintf(t->text, sizeof t->text, "%s", text);
        if (t->up) t->since = pop.clock >= FADE_IN ? pop.clock - FADE_IN : 0;
        return;
    }
    if (pop.toast_count == TOAST_MAX) toast_drop(0);
    Toast *t = &pop.toasts[pop.toast_count++];
    *t = (Toast){ .key = id, .color = c, .count = 1 };
    snprintf(t->text, sizeof t->text, "%s", text);
}

static void draw_toasts(const UiArt *art, int x, int y)
{
    const u32 hold = pop.toast_count > TOAST_SHOWN ? TOAST_HOLD_BUSY : TOAST_HOLD;
    const int s = ui_scale(), h = ui_text_height(art, 1) + 6 * s;
    for (int i = 0; i < pop.toast_count && i < TOAST_SHOWN; ++i) {
        Toast *t = &pop.toasts[i];
        if (!t->up) { t->up = true; t->since = pop.clock; }
        float a = fade(t->since, hold);
        if (a <= 0.0f) { toast_drop(i--); continue; }
        const char *text = t->count > 1 ? TextFormat("%s  x%u", t->text, (unsigned)t->count) : t->text;
        float in = Clamp((float)(pop.clock - t->since) / (float)FADE_IN, 0.0f, 1.0f);
        int left = x - (int)((1.0f - in) * 12.0f * (float)s), w = ui_text_width(art, text, 1) + 13 * s;
        DrawRectangle(left, y, w, h, ColorAlpha(CARD, a * (float)CARD.a / 255.0f));
        DrawRectangle(left, y, 2 * s, h, ColorAlpha(t->color, a));
        ui_text(art, text, left + 7 * s, y + 3 * s, 1, ColorAlpha(t->color, a));
        y += h + 2 * s;
    }
}

/* ----------------------------------------------------------------- banner */

void popup_banner(PopupRank rank, const char *head, const char *title, const char *text, Color c)
{
    int at = pop.banner_count;
    if (rank == POPUP_URGENT && at > 0) at = pop.banner_hold == 0 || pop.clock - pop.banner_since < BANNER_READ ? 0 : 1;   /* nobody could read that yet: it comes again */
    if (at == BANNER_MAX) return;
    if (pop.banner_count == BANNER_MAX) pop.banner_count--;
    memmove(&pop.banners[at + 1], &pop.banners[at], sizeof pop.banners[0] * (size_t)(pop.banner_count - at));
    pop.banner_count++;
    Banner *b = &pop.banners[at];
    *b = (Banner){ .color = c };
    snprintf(b->head, sizeof b->head, "%s", head ? head : "");
    snprintf(b->title, sizeof b->title, "%s", title);
    snprintf(b->text, sizeof b->text, "%s", text ? text : "");
    if (at == 0) { pop.banner_since = pop.clock; pop.banner_hold = 0; }
    if (at == 1 && rank == POPUP_URGENT) {   /* the one before fades now */
        u32 now = pop.clock - pop.banner_since + FADE_OUT / 2u;
        if (pop.banner_hold == 0 || pop.banner_hold > now) pop.banner_hold = now;
    }
}

int popup_banner_bottom(void) { return pop.banner_bottom; }

static void draw_banner(const UiArt *art)
{
    pop.banner_bottom = 0;
    if (pop.banner_count == 0) return;
    const Banner *b = &pop.banners[0];
    if (pop.banner_hold == 0) pop.banner_hold = SECONDS((b->text[0] ? 5.0f : 3.5f) * (pop.banner_count > 1 ? 0.7f : 1.0f));   /* longer to read, longer up */
    float a = fade(pop.banner_since, pop.banner_hold);
    if (a <= 0.0f) {
        memmove(pop.banners, pop.banners + 1, sizeof pop.banners[0] * (size_t)--pop.banner_count);
        pop.banner_since = pop.clock;
        pop.banner_hold = 0;
        return;
    }
    const int s = ui_scale(), pad = 8 * s, most = BANNER_WIDTH * s, cx = GetScreenWidth() / 2;
    const int size = ui_text_width(art, b->title, 2) <= most ? 2 : 1, th = ui_text_height(art, size) + 2 * s;
    const int text_h = ui_text_block_height(art, b->text, most);
    int w = PG_MAX(ui_text_width(art, b->title, size), ui_text_width(art, b->head, 1));
    w = PG_MAX(w, PG_MIN(ui_text_width(art, b->text, 1), most)) + 2 * pad + 8 * s;
    int h = 2 * pad + th + text_h + (b->head[0] ? ui_line_height(art) : 0);
    w += (2 * s - w % (2 * s)) % (2 * s);   /* whole art pixels keep the frame crisp */
    h += (s - h % s) % s;
    float in = Clamp((float)(pop.clock - pop.banner_since) / (float)FADE_IN, 0.0f, 1.0f);
    int y = (BANNER_TOP - (int)((1.0f - in) * 8.0f)) * s;
    pop.banner_bottom = y + h + 2 * s;
    ui_npatch_tinted(art, UI_TOOLTIP, 6, (Rectangle){ (float)(cx - w / 2), (float)y, (float)w, (float)h }, ColorAlpha(WHITE, a));
    y += pad;
    if (b->head[0]) {
        ui_text(art, b->head, cx - ui_text_width(art, b->head, 1) / 2, y, 1, ColorAlpha(TEXT_DIM, a));
        y += ui_line_height(art);
    }
    ui_text_shadowed(art, b->title, cx - ui_text_width(art, b->title, size) / 2, y, size, ColorAlpha(b->color, a));
    ui_text_block(art, b->text, cx, y + th, most, UI_ALIGN_CENTRE, ColorAlpha(TEXT, a));
}

/* ---------------------------------------------------------------- prompts */

void popup_prompt(const char *text, Color c, float alpha)
{
    if (pop.prompt_count == PROMPT_MAX || alpha <= 0.0f) return;
    Prompt *p = &pop.prompts[pop.prompt_count++];
    snprintf(p->text, sizeof p->text, "%s", text);
    p->color = c;
    p->alpha = alpha;
}

static void draw_prompts(const UiArt *art)
{
    const int s = ui_scale(), h = 20 * s;
    int y = GetScreenHeight() - 98 * s;
    for (int i = 0; i < pop.prompt_count; ++i, y -= h + 2 * s) {
        const Prompt *p = &pop.prompts[i];
        const int w = ui_text_width(art, p->text, 1) + 12 * s, x = (GetScreenWidth() - w) / 2;
        DrawRectangle(x, y, w, h, ColorAlpha(CARD, p->alpha * 0.72f));
        ui_text(art, p->text, x + 6 * s, y + (h - ui_text_height(art, 1)) / 2, 1, ColorAlpha(p->color, p->alpha));
    }
}

void popup_draw(const UiArt *art, int x, int y)
{
    draw_toasts(art, x, y);
    draw_prompts(art);
    draw_banner(art);
}
