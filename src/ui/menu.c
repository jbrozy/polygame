#include "menu.h"
#include "../sim/age.h"
#include "../sim/items.h"
#include "../sim/runes.h"
#include "ui.h"
#include "grimoire.h"
#include "coop_ui.h"
#include "../platform/save_path.h"
#ifdef __EMSCRIPTEN__
#include "../platform/web.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ------------------------------------------------------------------ look */

static const Color TEXT_LIGHT = { 226, 214, 186, 255 };
static const Color TEXT_DIM   = { 150, 140, 122, 255 };
static const Color TEXT_GLOW  = { 132, 230, 140, 255 };
static const Color TEXT_WARN  = { 230, 110, 90, 255 };
static const Color TEXT_OFF   = { 100, 94, 88, 255 };

/* ---------------------------------------------------------------- canvas */

/* The menus are laid out on a 640x360 art canvas, centred in the window and
 * drawn at the UI scale. A(x) and friends turn art pixels into screen pixels. */
typedef struct Canvas { int s, ox, oy; } Canvas;

static Canvas canvas(void)
{
    int s = ui_scale();
    return (Canvas){ s, (GetScreenWidth() - 640 * s) / 2, (GetScreenHeight() - 360 * s) / 2 };
}

static int ax(Canvas c, int x) { return c.ox + x * c.s; }
static int ay(Canvas c, int y) { return c.oy + y * c.s; }
static Rectangle arect(Canvas c, int x, int y, int w, int h)
{
    return (Rectangle){ (float)ax(c, x), (float)ay(c, y), (float)(w * c.s), (float)(h * c.s) };
}

static void text_centered(const UiArt *art, const char *t, int cx, int y, int size, Color col)
{
    ui_text(art, t, cx - ui_text_width(art, t, size) / 2, y, size, col);
}

static void text_right(const UiArt *art, const char *t, int right, int y, int size, Color col)
{
    ui_text(art, t, right - ui_text_width(art, t, size), y, size, col);
}

/* "182,440" */
static const char *thousands(u32 v)
{
    static char buf[4][32];
    static int which;
    char *out = buf[which++ & 3];
    char raw[16];
    snprintf(raw, sizeof raw, "%u", v);
    int len = (int)strlen(raw), o = 0;
    for (int i = 0; i < len; ++i) {
        if (i > 0 && (len - i) % 3 == 0) out[o++] = ',';
        out[o++] = raw[i];
    }
    out[o] = 0;
    return out;
}

static const char *format_ticks(u32 ticks)
{
    static char buf[2][32];
    static int which;
    char *out = buf[which++ & 1];
    u32 ms = sim_ticks_to_ms(ticks);
    u32 h = ms / 3600000u;
    if (h > 0) snprintf(out, 32, "%02u:%02u:%02u.%03u", h, (ms / 60000u) % 60u, (ms / 1000u) % 60u, ms % 1000u);
    else       snprintf(out, 32, "%02u:%02u.%03u", ms / 60000u, (ms / 1000u) % 60u, ms % 1000u);
    return out;
}

/* A title on a wooden plate, centred on the canvas. */
static void title_plate(const UiArt *art, Canvas c, const char *title, int y)
{
    int tw = ui_text_width(art, title, 2) / c.s;
    int w = tw + 52;
    ui_npatch(art, UI_TITLE_PLATE, 14, arect(c, 320 - w / 2, y, w, 30));
    text_centered(art, title, ax(c, 320), ay(c, y + 5), 2, TEXT_LIGHT);
}

/* Backdrops stretched over the whole window, also outside the canvas. */
static void overlay(const UiArt *art, UiTex t)
{
    ui_stretch(art, t, (Rectangle){ 0, 0, (float)GetScreenWidth(), (float)GetScreenHeight() }, WHITE);
}

/* -------------------------------------------------------------- widgets */

typedef struct Widget {
    bool hot;        /* under the mouse, or focused by keys */
    bool down;       /* mouse held on it */
    bool activated;  /* clicked, or Enter while focused */
} Widget;

/* Every interactive thing registers here in draw order; the order is also
 * the keyboard order. */
static Widget widget(Menu *m, Rectangle r, bool enabled)
{
    int id = m->widget_count++;
    Widget w = { 0 };
    Vector2 mouse = GetMousePosition();
    bool over = CheckCollisionPointRec(mouse, r);
    Vector2 d = GetMouseDelta();
    if (over && enabled && (d.x != 0 || d.y != 0 || IsMouseButtonPressed(MOUSE_BUTTON_LEFT))) {
        m->focus = id;
        m->keyboard = false;
    }
    if (!enabled) return w;
    w.hot = m->keyboard ? m->focus == id : over;
    w.down = over && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    w.activated = (over && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) || (m->focus == id && m->confirm);
    if (w.activated) m->sound = MENU_SOUND_CLICK;
    return w;
}

static bool focused(const Menu *m) { return m->focus == m->widget_count - 1; }

static void marker(const Menu *m, const UiArt *art, Canvas c, int x, int y)
{
    if (m->keyboard && focused(m)) ui_blit_frame(art, UI_MENU_MARKER, 4, ui_anim_frame(4), ax(c, x - 20), ay(c, y + 4), -1);
}

static bool button(Menu *m, const UiArt *art, Canvas c, int x, int y, int w, int h,
                   int icon, const char *label, bool enabled)
{
    Widget wd = widget(m, arect(c, x, y, w, h), enabled);
    UiTex t = !enabled ? UI_BUTTON_DISABLED : wd.down ? UI_BUTTON_PRESSED : wd.hot ? UI_BUTTON_HOVER : UI_BUTTON_NORMAL;
    ui_npatch(art, t, 7, arect(c, x, y, w, h));
    int press = wd.down ? 1 : 0;
    if (icon >= 0) ui_blit(art, (UiTex)icon, ax(c, x + 12), ay(c, y + 3 + press));
    int text_cx = icon >= 0 ? x + 18 + (w - 18) / 2 : x + w / 2;
    text_centered(art, label, ax(c, text_cx), ay(c, y + 7 + press), 1, enabled ? TEXT_LIGHT : TEXT_OFF);
    marker(m, art, c, x, y);
    return wd.activated;
}

/* A column of chained buttons as on the main and pause menus. */
static void chains(const UiArt *art, Canvas c, int x, int y, int w)
{
    ui_blit(art, UI_MENU_CHAIN, ax(c, x + 24), ay(c, y - 8));
    ui_blit(art, UI_MENU_CHAIN, ax(c, x + w - 31), ay(c, y - 8));
}

/* A line of text to type in. Click it, or move onto it with the keys. */
/* What was pasted this frame, or NULL. A browser hands it over by itself and
 * lets nobody look into the clipboard. */
static const char *pasted_text(void)
{
#ifdef __EMSCRIPTEN__
    return web_pasted_text();
#else
    bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    return ctrl && IsKeyPressed(KEY_V) ? GetClipboardText() : NULL;
#endif
}

static void copy_text(const char *text)
{
#ifdef __EMSCRIPTEN__
    web_copy_text(text);
#else
    SetClipboardText(text);
#endif
}

static void text_field(Menu *m, const UiArt *art, Canvas c, int x, int y, int w, char *text, int cap, const char *hint, bool upper)
{
    Rectangle r = arect(c, x, y, w, 26);
    Widget wd = widget(m, r, true);
    int id = m->widget_count - 1;
    if (wd.activated || (m->keyboard && m->focus == id)) m->field = id;
    else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && m->field == id && !CheckCollisionPointRec(GetMousePosition(), r)) m->field = -1;
    if (m->keyboard && m->focus != id && m->field == id) m->field = -1;
    bool typing = m->field == id;

    if (typing) {
        int len = (int)strlen(text);
        const char *paste = pasted_text();
        for (;;) {
            int ch = paste ? (*paste ? (unsigned char)*paste++ : 0) : GetCharPressed();
            if (!ch) break;
            if (upper && ch >= 'a' && ch <= 'z') ch -= 32;
            bool fits = upper ? (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') : ch >= 32 && ch <= 126;
            if (fits && len < cap - 1) { text[len++] = (char)ch; text[len] = 0; }
        }
        if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && len > 0) text[--len] = 0;
    }
    ui_npatch(art, typing ? UI_FIELD_FOCUS : UI_FIELD_NORMAL, 6, r);
    if (text[0]) ui_text(art, text, ax(c, x + 8), ay(c, y + 8), 1, TEXT_LIGHT);
    else if (!typing) ui_text(art, hint, ax(c, x + 8), ay(c, y + 8), 1, TEXT_OFF);
    if (typing && ((int)(GetTime() * 2.0)) % 2 == 0)
        DrawRectangle(ax(c, x + 8) + ui_text_width(art, text, 1) + c.s, ay(c, y + 7), c.s, 12 * c.s, TEXT_LIGHT);
}

/* An options row: label, optional second line, and its control on the right. */
static Widget option_row(Menu *m, const UiArt *art, Canvas c, int y, const char *label, const char *sub, bool enabled)
{
    Rectangle r = arect(c, 132, y - 4, 376, sub ? 26 : 21);
    Widget w = widget(m, r, enabled);
    if (w.hot) {
        DrawRectangleRec(r, (Color){ 60, 34, 78, 190 });
        DrawRectangle((int)r.x, (int)r.y, 2 * c.s, (int)r.height, (Color){ 110, 220, 120, 255 });
    }
    ui_text(art, label, ax(c, 144), ay(c, y), 1, enabled ? TEXT_LIGHT : TEXT_OFF);
    if (sub) ui_text(art, sub, ax(c, 144), ay(c, y + 12), 1, enabled ? TEXT_DIM : TEXT_OFF);
    return w;
}

static bool toggle_row(Menu *m, const UiArt *art, Canvas c, int y, const char *label, const char *sub, bool *value)
{
    Widget w = option_row(m, art, c, y, label, sub, true);
    UiTex t = *value ? (w.hot ? UI_TOGGLE_ON_HOVER : UI_TOGGLE_ON) : (w.hot ? UI_TOGGLE_OFF_HOVER : UI_TOGGLE_OFF);
    ui_blit(art, t, ax(c, 462), ay(c, y + (sub ? 4 : -1)));
    bool flip = w.activated || (focused(m) && m->keyboard && (m->left || m->right));
    if (flip) *value = !*value;
    return flip;
}

/* Left/right arrows around a value with several choices, as far apart as the longest needs. */
static bool choice_row(Menu *m, const UiArt *art, Canvas c, int y, const char *label,
                       int *value, int count, const char *const *names)
{
    Widget w = option_row(m, art, c, y, label, NULL, true);
    int room = 46;
    for (int i = 0; i < count; ++i) {
        int need = ui_text_width(art, names[i], 1) / c.s + 10;
        if (need > room) room = need;
    }
    Rectangle left = arect(c, 480 - room - 14, y - 2, 14, 16), right = arect(c, 480, y - 2, 14, 16);
    Vector2 mouse = GetMousePosition();
    bool over_l = CheckCollisionPointRec(mouse, left), over_r = CheckCollisionPointRec(mouse, right);
    ui_blit(art, over_l ? UI_ARROW_LEFT_HOVER : UI_ARROW_LEFT, (int)left.x, (int)left.y);
    ui_blit(art, over_r ? UI_ARROW_RIGHT_HOVER : UI_ARROW_RIGHT, (int)right.x, (int)right.y);
    text_centered(art, names[*value], ax(c, 480 - room / 2), ay(c, y), 1, TEXT_LIGHT);
    int step = 0;
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) step = over_l ? -1 : over_r ? 1 : 0;
    if (w.hot && m->keyboard) step = m->left ? -1 : m->right ? 1 : m->confirm ? 1 : step;
    if (!step) return false;
    *value = (*value + step + count) % count;
    return true;
}

/* A slider from lo to hi. Dragging, clicking the track and left/right work. */
static bool slider_row(Menu *m, const UiArt *art, Canvas c, int y, const char *label, int *value, int lo, int hi, bool enabled)
{
    Widget w = option_row(m, art, c, y, label, NULL, enabled);
    const int x0 = 240, width = 200;
    Rectangle track = arect(c, x0, y, width, 10);
    ui_npatch(art, UI_SLIDER_TRACK, 4, track);
    float t = (float)(*value - lo) / (float)(hi - lo);
    int fill = (int)((float)(width - 4) * t);
    if (enabled && fill > 0) ui_stretch(art, UI_SLIDER_FILL, arect(c, x0 + 2, y + 3, fill, 4), WHITE);
    UiTex knob = w.hot ? UI_SLIDER_KNOB_HOVER : UI_SLIDER_KNOB;
    if (enabled) ui_blit(art, knob, ax(c, x0 + 2 + fill - 7), ay(c, y - 4));
    text_right(art, TextFormat("%d", *value), ax(c, 500), ay(c, y), 1, enabled ? TEXT_LIGHT : TEXT_OFF);
    if (!enabled) return false;

    int old = *value;
    Rectangle grab = { track.x - 8.0f * c.s, track.y - 6.0f * c.s, track.width + 16.0f * c.s, track.height + 12.0f * c.s };
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(GetMousePosition(), grab)) {
        float k = (GetMousePosition().x - track.x - 2.0f * c.s) / ((float)(width - 4) * c.s);
        k = k < 0 ? 0 : k > 1 ? 1 : k;
        *value = lo + (int)lroundf(k * (float)(hi - lo));
    }
    if (w.hot && m->keyboard) *value += m->right ? 1 : m->left ? -1 : 0;
    if (*value < lo) *value = lo;
    if (*value > hi) *value = hi;
    return *value != old;
}

/* ---------------------------------------------------------------- state */

const char *menu_replay_dir(void)
{
    return save_path("replays");
}

void menu_init(Menu *m, Settings settings)
{
    memset(m, 0, sizeof *m);
    m->settings = settings;
    m->options_back = MENU_MAIN;
    m->field = -1;
    m->lobby_players = 2;
    m->lobby_open = true;
    m->replays = calloc(MENU_MAX_REPLAYS, sizeof *m->replays);
    m->summary_sim = malloc(sizeof *m->summary_sim);
}

void menu_set_profile(Menu *m, const MetaProfile *profile)
{
    if (profile) m->profile = *profile;
}

void menu_set_legacy_book(Menu *m, const LegacyBook *book)
{
    if (book) m->book = *book;
}

void menu_set_campaign_available(Menu *m, bool available) { m->campaign_available = available; }

void menu_free(Menu *m)
{
    free(m->replays);
    free(m->summary_sim);
    memset(m, 0, sizeof *m);
}

void menu_note(Menu *m, const char *text)
{
    snprintf(m->note, sizeof m->note, "%s", text);
    m->note_until = GetTime() + 3.0;
}

static int newest_first(const void *a, const void *b)
{
    long ma = ((const ReplayEntry *)a)->modified, mb = ((const ReplayEntry *)b)->modified;
    return (mb > ma) - (mb < ma);
}

/* Reads the headers of every replay in the folder. Files from an older rule
 * set are skipped: they cannot be watched with this version. */
static void scan_replays(Menu *m)
{
    m->replay_count = 0;
    m->replay_selected = -1;
    m->replay_scroll = 0;
    if (!m->replays || !DirectoryExists(menu_replay_dir())) return;
    FilePathList files = LoadDirectoryFilesEx(menu_replay_dir(), ".pgr", false);
    for (unsigned int i = 0; i < files.count && m->replay_count < MENU_MAX_REPLAYS; ++i) {
        Replay r = { 0 };
        if (replay_load(&r, files.paths[i]) != REPLAY_OK) continue;
        ReplayEntry *e = &m->replays[m->replay_count++];
        memset(e, 0, sizeof *e);
        snprintf(e->path, sizeof e->path, "%s", files.paths[i]);
        e->seed = r.seed;
        e->ticks = r.input_count;
        e->modified = GetFileModTime(files.paths[i]);
        replay_free(&r);
    }
    UnloadDirectoryFiles(files);
    qsort(m->replays, (size_t)m->replay_count, sizeof *m->replays, newest_first);
    if (m->replay_count > 0) m->replay_selected = 0;
}

/* Re-simulates the selected replay once, for its seal. */
static void check_replay(ReplayEntry *e)
{
    if (e->check != 0) return;
    Replay r = { 0 };
    if (replay_load(&r, e->path) != REPLAY_OK) { e->check = -1; return; }
    ReplayVerifyResult v = replay_verify(&r);
    e->check = v.ok ? 1 : -1;
    e->damage = v.damage_dealt;
    replay_free(&r);
}

void menu_open(Menu *m, MenuScreen screen)
{
    if (screen == MENU_OPTIONS && m->screen != MENU_OPTIONS) m->options_back = m->screen == MENU_PAUSE ? MENU_PAUSE : MENU_MAIN;
    if (screen == MENU_BOOK && m->screen != MENU_BOOK) m->book_back = m->screen;
    if (screen == MENU_REPLAYS) scan_replays(m);
    m->screen = screen;
    m->fresh = true;
    m->focus = 0;
    m->last_widget_count = 0;
    m->field = -1;
}

void menu_show_summary(Menu *m, const SimState *final_state, const Replay *recording, bool death)
{
    if (m->summary_sim) memcpy(m->summary_sim, final_state, sizeof *final_state);
    m->summary_death = death;
    m->summary_checked = recording != NULL;
    m->summary_online = recording == NULL;
    if (recording) m->summary_check = replay_verify(recording);
    menu_open(m, MENU_SUMMARY);
}

bool menu_over_scene(const Menu *m)
{
    if (m->screen == MENU_OPTIONS) return m->options_back == MENU_PAUSE;
    if (m->screen == MENU_BOOK) return m->book_back != MENU_MAIN;
    return m->screen == MENU_PAUSE || m->screen == MENU_SUMMARY;
}

/* ------------------------------------------------------------- backdrop */

/* The painted forest of the main menu. Layers drift with the mouse, nearer
 * ones more; they are drawn 3 % larger than the window so no edge shows. */
typedef struct Backdrop { float k, bx, by, mx, my; } Backdrop;

static void layer(const UiArt *art, Backdrop b, UiTex t, float depth, float y_art)
{
    Rectangle r = { b.bx - b.mx * depth * b.k, b.by + y_art * b.k - b.my * depth * 0.5f * b.k,
                    (float)art->tex[t].width * b.k, (float)art->tex[t].height * b.k };
    ui_stretch(art, t, r, WHITE);
}

static void forest_backdrop(const UiArt *art)
{
    float W = (float)GetScreenWidth(), H = (float)GetScreenHeight();
    float k = fmaxf(W / 640.0f, H / 360.0f) * 1.03f;
    float bx = (W - 640.0f * k) / 2.0f, by = (H - 360.0f * k) / 2.0f;
    Vector2 mouse = GetMousePosition();
    float mx = W > 0 ? (mouse.x / W - 0.5f) * 2.0f : 0.0f;
    float my = H > 0 ? (mouse.y / H - 0.5f) * 2.0f : 0.0f;
    mx = fmaxf(-1.0f, fminf(1.0f, mx));
    my = fmaxf(-1.0f, fminf(1.0f, my));
    float t = (float)GetTime();
    Backdrop b = { k, bx, by, mx, my };

    layer(art, b, UI_MENU_BG_SKY, 1.0f, 0);
    layer(art, b, UI_MENU_BG_FAR, 2.5f, 0);
    /* mist strips repeat sideways: draw each twice, scrolling */
    for (int strip = 0; strip < 2; ++strip) {
        float speed = strip ? 9.0f : 4.0f, y_art = strip ? 262.0f : 214.0f, depth = strip ? 6.0f : 3.0f;
        float shift = fmodf(t * speed, 640.0f);
        for (int copy = 0; copy < 2; ++copy) {
            Rectangle r = { bx + (copy * 640.0f - shift) * k - mx * depth * k, by + y_art * k - my * depth * 0.5f * k,
                            640.0f * k, 72.0f * k };
            ui_stretch(art, UI_MENU_BG_MIST, r, WHITE);
        }
        if (strip == 0) {
            layer(art, b, UI_MENU_BG_MID, 4.0f, 0);
            /* the mage stands on the middle hill and moves with it */
            const Texture2D *mage = &art->tex[UI_MENU_MAGE];
            if (mage->id) {
                int fw = mage->width / 4;
                Rectangle src = { (float)(fw * ui_anim_frame(4)), 0, (float)fw, (float)mage->height };
                Rectangle dst = { bx + 450.0f * k - mx * 4.0f * k, by + 166.0f * k - my * 2.0f * k,
                                  (float)fw * k, (float)mage->height * k };
                DrawTexturePro(*mage, src, dst, (Vector2){ 0, 0 }, 0.0f, WHITE);
            }
        }
    }
    layer(art, b, UI_MENU_BG_NEAR, 8.0f, 0);
}

/* --------------------------------------------------------------- screens */

static MenuAction screen_main(Menu *m, const UiArt *art, Canvas c, const MenuRun *run)
{
    forest_backdrop(art);
    ui_blit_frame(art, UI_MENU_LOGO, 4, ui_anim_frame(4), ax(c, 34), ay(c, 10), -1);
    ui_blit(art, UI_MENU_BEAM, ax(c, 76), ay(c, 98));

    static const struct { int icon; const char *label; MenuAction action; } items[] = {
        { UI_MI_CONTINUE, "Continue",   MENU_DO_CONTINUE },
        { UI_MI_NEW_RUN,  "New Run",    MENU_DO_NEW_RUN },
        { UI_MI_SEED,     "Enter Seed", MENU_DO_NOTHING },
        { UI_MI_AGE,      "Play Together", MENU_DO_NOTHING },
        { UI_MI_REPLAYS,  "Replays",    MENU_DO_NOTHING },
        { UI_MI_RUNES,    "Grimoire",   MENU_DO_NOTHING },
        { UI_MI_OPTIONS,  "Options",    MENU_DO_NOTHING },
#ifndef __EMSCRIPTEN__   /* there one closes the tab */
        { UI_MI_QUIT,     "Quit",       MENU_DO_QUIT },
#endif
    };
    MenuAction act = MENU_DO_NOTHING;
    for (int i = 0; i < (int)ARRAY_COUNT(items); ++i) {
        int y = 118 + 30 * i;
        chains(art, c, 80, y, 152);
        bool enabled = i != 0 || run->can_continue || m->campaign_available;
        const char *label = i == 0 && !run->can_continue && m->campaign_available ? "Continue Campaign" : items[i].label;
        if (!button(m, art, c, 80, y, 152, 24, items[i].icon, label, enabled)) continue;
        if (i == 2) { m->seed_text[0] = 0; menu_open(m, MENU_SEED); }
        else if (i == 3) menu_open(m, MENU_ONLINE);
        else if (i == 4) menu_open(m, MENU_REPLAYS);
        else if (i == 5) menu_open(m, MENU_BOOK);
        else if (i == 6) menu_open(m, MENU_OPTIONS);
        else act = items[i].action;
    }
    return act;
}

static u64 random_seed(void) { return (u64)time(NULL) * 2654435761ull ^ (u64)(GetTime() * 1e6); }

static MenuAction screen_seed(Menu *m, const UiArt *art, Canvas c)
{
    forest_backdrop(art);
    overlay(art, UI_OVERLAY_PAUSE);
    ui_npatch(art, UI_PANEL, 20, arect(c, 170, 100, 300, 160));
    title_plate(art, c, "Enter Seed", 88);
    text_centered(art, "Same seed, same forest, same loot.", ax(c, 320), ay(c, 130), 1, TEXT_DIM);

    /* digits only: a seed is a u64 */
    int len = (int)strlen(m->seed_text);
    for (int ch = GetCharPressed(); ch; ch = GetCharPressed())
        if (ch >= '0' && ch <= '9' && len < 20) { m->seed_text[len++] = (char)ch; m->seed_text[len] = 0; }
    if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && len > 0) m->seed_text[--len] = 0;

    ui_npatch(art, UI_FIELD_FOCUS, 6, arect(c, 206, 150, 196, 26));
    ui_text(art, m->seed_text, ax(c, 214), ay(c, 158), 1, TEXT_LIGHT);
    if (((int)(GetTime() * 2.0)) % 2 == 0) {
        int cx = ax(c, 214) + ui_text_width(art, m->seed_text, 1) + c.s;
        DrawRectangle(cx, ay(c, 157), c.s, 12 * c.s, TEXT_LIGHT);
    }
    if (len == 0) ui_text(art, "empty = random seed", ax(c, 218), ay(c, 158), 1, TEXT_OFF);

    if (button(m, art, c, 408, 150, 28, 26, -1, "", true))
        snprintf(m->seed_text, sizeof m->seed_text, "%llu", (unsigned long long)(random_seed() % 10000000000ull));
    ui_blit(art, UI_MI_DICE, ax(c, 413), ay(c, 154));

    if (button(m, art, c, 200, 204, 108, 24, -1, "Back", true) || m->back) menu_open(m, MENU_MAIN);
    bool begin = button(m, art, c, 330, 204, 108, 24, UI_MI_NEW_RUN, "Begin", true);
    if (begin || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) {
        m->chosen_seed = m->seed_text[0] ? strtoull(m->seed_text, NULL, 10) : random_seed();
        return MENU_DO_START_SEED;
    }
    return MENU_DO_NOTHING;
}

/* ---------------------------------------------------------- co-op screens */

static void coop_message(const UiArt *art, Canvas c, const CoopView *v, int y)
{
    if (v->message[0]) text_centered(art, v->message, ax(c, 320), ay(c, y), 1, TEXT_WARN);
}

static MenuAction screen_online(Menu *m, const UiArt *art, Canvas c, const CoopView *v)
{
    forest_backdrop(art);
    overlay(art, UI_OVERLAY_PAUSE);
    ui_npatch(art, UI_PANEL, 20, arect(c, 130, 76, 380, 208));
    title_plate(art, c, "Play Together", 64);
    bool dialing = v->link != COOP_LINK_DOWN;

    ui_text(art, "Server", ax(c, 160), ay(c, 112), 1, TEXT_DIM);
    text_field(m, art, c, 240, 104, 240, m->settings.server, sizeof m->settings.server, "address or address:port", false);
    ui_text(art, "Your name", ax(c, 160), ay(c, 148), 1, TEXT_DIM);
    text_field(m, art, c, 240, 140, 240, m->settings.player_name, sizeof m->settings.player_name, "2 to 20 characters", false);
    if (dialing) text_centered(art, "Connecting...", ax(c, 320), ay(c, 186), 1, TEXT_GLOW);
    else         coop_message(art, c, v, 186);
    text_centered(art, "Everyone needs the same version of the game as the server.", ax(c, 320), ay(c, 206), 1, TEXT_OFF);

    if (button(m, art, c, 180, 232, 120, 24, -1, dialing ? "Cancel" : "Back", true) || m->back) {
        if (!dialing) menu_open(m, MENU_MAIN);
        return MENU_DO_DISCONNECT;
    }
    bool go = button(m, art, c, 340, 232, 120, 24, UI_MI_CONTINUE, "Connect", !dialing);
    if (!dialing && (go || m->submit)) return MENU_DO_CONNECT;
    return MENU_DO_NOTHING;
}

static MenuAction screen_lobbies(Menu *m, const UiArt *art, Canvas c, const CoopView *v)
{
    static const char *const counts[] = { "2", "3", "4" };
    forest_backdrop(art);
    overlay(art, UI_OVERLAY_PAUSE);
    ui_npatch(art, UI_PANEL, 20, arect(c, 100, 34, 440, 300));
    title_plate(art, c, "Lobbies", 22);
    MenuAction act = MENU_DO_NOTHING;

    ui_text(art, "Open lobbies", ax(c, 128), ay(c, 64), 1, TEXT_DIM);
    const int rows = 4;
    for (int i = 0; i < rows && i < (int)v->list_count; ++i) {
        const CoopListing *l = &v->list[i];
        int y = 80 + 22 * i;
        Rectangle r = arect(c, 122, y, 396, 20);
        Widget w = widget(m, r, true);
        DrawRectangleRec(r, w.hot ? (Color){ 60, 34, 78, 190 } : (Color){ 30, 24, 34, 150 });
        ui_text(art, l->host, ax(c, 132), ay(c, y + 5), 1, TEXT_LIGHT);
        text_right(art, TextFormat("%u / %u players", l->players, l->max_players), ax(c, 420), ay(c, y + 5), 1, TEXT_DIM);
        text_right(art, l->code, ax(c, 508), ay(c, y + 5), 1, TEXT_GLOW);
        if (w.activated) {
            snprintf(m->settings.lobby_code, sizeof m->settings.lobby_code, "%s", l->code);
            act = MENU_DO_JOIN_LOBBY;
        }
    }
    if (v->list_count == 0) ui_text(art, "None right now. Open one, or enter a friend's code.", ax(c, 132), ay(c, 90), 1, TEXT_OFF);
    if ((int)v->list_count > rows) ui_text(art, TextFormat("and %d more", (int)v->list_count - rows), ax(c, 132), ay(c, 170), 1, TEXT_OFF);

    ui_text(art, "Code", ax(c, 144), ay(c, 192), 1, TEXT_DIM);
    text_field(m, art, c, 190, 184, 110, m->settings.lobby_code, sizeof m->settings.lobby_code, "ABC234", true);
    bool join = button(m, art, c, 312, 185, 90, 24, -1, "Join", strlen(m->settings.lobby_code) == NET_CODE_LEN);
    if (join || m->submit) act = MENU_DO_JOIN_LOBBY;

    choice_row(m, art, c, 220, "Players in a new lobby", &m->lobby_players, 3, counts);
    toggle_row(m, art, c, 246, "Show it to everyone on the server", NULL, &m->lobby_open);
    coop_message(art, c, v, 272);

    if (button(m, art, c, 122, 292, 110, 24, -1, "Disconnect", true) || m->back) act = MENU_DO_DISCONNECT;
    if (button(m, art, c, 250, 292, 110, 24, -1, "Refresh", true)) act = MENU_DO_REFRESH_LOBBIES;
    if (button(m, art, c, 378, 292, 140, 24, UI_MI_NEW_RUN, "Open Lobby", true)) act = MENU_DO_CREATE_LOBBY;
    return act;
}

static MenuAction screen_lobby(Menu *m, const UiArt *art, Canvas c, const CoopView *v)
{
    forest_backdrop(art);
    overlay(art, UI_OVERLAY_PAUSE);
    ui_npatch(art, UI_PANEL, 20, arect(c, 140, 54, 360, 252));
    title_plate(art, c, "Lobby", 42);
    text_centered(art, "Code for your friends", ax(c, 320), ay(c, 82), 1, TEXT_DIM);
    text_centered(art, v->code, ax(c, 320), ay(c, 94), 3, TEXT_GLOW);
    if (button(m, art, c, 410, 94, 66, 24, -1, "Copy", true)) { copy_text(v->code); menu_note(m, "Code copied"); }

    for (u32 i = 0; i < v->max_players && i < SIM_MAX_PLAYERS; ++i) {
        int y = 136 + 26 * (int)i;
        DrawRectangleRec(arect(c, 162, y, 316, 22), (Color){ 30, 24, 34, 170 });
        if (i >= v->seat_count) { ui_text(art, "free", ax(c, 184), ay(c, y + 6), 1, TEXT_OFF); continue; }
        DrawRectangleRec(arect(c, 168, y + 6, 8, 10), coop_seat_color(i));
        ui_text(art, v->seats[i].name, ax(c, 184), ay(c, y + 6), 1, i == v->seat ? TEXT_LIGHT : TEXT_DIM);
        text_right(art, i == 0 ? "host" : v->seats[i].ready ? "ready" : "not ready", ax(c, 468), ay(c, y + 6), 1,
                   i == 0 || v->seats[i].ready ? TEXT_GLOW : TEXT_WARN);
    }
    if (v->message[0]) coop_message(art, c, v, 246);
    else text_centered(art, v->seat != 0 ? "The host starts once everyone is ready." :
                            coop_can_start(v) ? "You can start." : "Waiting for everyone to be ready.", ax(c, 320), ay(c, 246), 1, TEXT_DIM);

    MenuAction act = MENU_DO_NOTHING;
    if (button(m, art, c, 180, 266, 120, 24, -1, "Leave", true) || m->back) act = MENU_DO_LEAVE_LOBBY;
    if (v->seat == 0) {
        if (button(m, art, c, 340, 266, 120, 24, UI_MI_NEW_RUN, "Start", coop_can_start(v))) act = MENU_DO_START_LOBBY;
    } else if (button(m, art, c, 340, 266, 120, 24, -1, v->seats[v->seat].ready ? "Not Ready" : "Ready", true)) {
        act = MENU_DO_TOGGLE_READY;
    }
    return act;
}

/* The server decides which of these screens is right. */
static void follow_coop(Menu *m, const CoopView *v)
{
    if (m->screen != MENU_ONLINE && m->screen != MENU_LOBBIES && m->screen != MENU_LOBBY) return;
    MenuScreen want = v->place == COOP_LOBBY ? MENU_LOBBY : v->place == COOP_BROWSING ? MENU_LOBBIES : MENU_ONLINE;
    if (want != m->screen) menu_open(m, want);
}

static MenuAction screen_replays(Menu *m, const UiArt *art, Canvas c)
{
    forest_backdrop(art);
    overlay(art, UI_OVERLAY_PAUSE);
    ui_npatch(art, UI_PANEL, 20, arect(c, 110, 40, 420, 290));
    title_plate(art, c, "Replays", 28);

    const int rows = 5;
    if (m->replay_count == 0) {
        text_centered(art, "No replays yet.", ax(c, 320), ay(c, 120), 1, TEXT_LIGHT);
        text_centered(art, "Save one from the pause menu (Esc) or with F5.", ax(c, 320), ay(c, 136), 1, TEXT_DIM);
    }
    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f) m->replay_scroll -= (int)wheel;
    int max_scroll = m->replay_count > rows ? m->replay_count - rows : 0;
    if (m->replay_scroll > max_scroll) m->replay_scroll = max_scroll;
    if (m->replay_scroll < 0) m->replay_scroll = 0;

    for (int i = 0; i < rows && m->replay_scroll + i < m->replay_count; ++i) {
        int idx = m->replay_scroll + i;
        ReplayEntry *e = &m->replays[idx];
        int y = 74 + 32 * i;
        Widget w = widget(m, arect(c, 136, y, 350, 28), true);
        if (w.activated) m->replay_selected = idx;
        UiTex t = idx == m->replay_selected ? UI_LIST_ROW_SELECTED : w.hot ? UI_LIST_ROW_HOVER : UI_LIST_ROW;
        ui_npatch(art, t, 5, arect(c, 136, y, 350, 28));
        ui_blit(art, UI_MI_REPLAYS, ax(c, 146), ay(c, y + 5));
        ui_text(art, TextFormat("Seed %llu", (unsigned long long)e->seed), ax(c, 170), ay(c, y + 9), 1, TEXT_LIGHT);
        char date[32] = "";
        time_t mt = (time_t)e->modified;
        struct tm *lt = localtime(&mt);
        if (lt) strftime(date, sizeof date, "%d %b %Y", lt);
        text_centered(art, date, ax(c, 330), ay(c, y + 9), 1, TEXT_DIM);
        text_right(art, format_ticks(e->ticks), ax(c, 474), ay(c, y + 9), 1, TEXT_GLOW);
    }
    /* scroll bar */
    ui_npatch(art, UI_SCROLL_TRACK, 3, arect(c, 492, 74, 10, 156));
    if (m->replay_count > 0) {
        int thumb_h = m->replay_count > rows ? 156 * rows / m->replay_count : 156;
        if (thumb_h < 16) thumb_h = 16;
        int thumb_y = max_scroll ? 74 + (156 - thumb_h) * m->replay_scroll / max_scroll : 74;
        ui_npatch(art, UI_SCROLL_THUMB, 5, arect(c, 492, thumb_y, 10, thumb_h));
    }

    ReplayEntry *sel = m->replay_selected >= 0 ? &m->replays[m->replay_selected] : NULL;
    if (sel) {
        check_replay(sel);
        bool ok = sel->check > 0;
        ui_blit(art, ok ? UI_SEAL_VALID : UI_SEAL_DESYNC, ax(c, 140), ay(c, 238));
        ui_text(art, ok ? "Checked: valid run" : "Checked: does not match", ax(c, 174), ay(c, 246), 1, ok ? TEXT_GLOW : TEXT_WARN);
        Age age = age_from_ticks(sel->ticks);
        ui_text(art, TextFormat("Age %u, %s damage", age.years, thousands(sel->damage)), ax(c, 174), ay(c, 258), 1, TEXT_DIM);
    }

    if (button(m, art, c, 300, 284, 88, 24, -1, "Back", true) || m->back) menu_open(m, MENU_MAIN);
    if (button(m, art, c, 396, 284, 104, 24, UI_MI_CONTINUE, "Watch", sel != NULL) && sel) {
        snprintf(m->chosen_replay, sizeof m->chosen_replay, "%s", sel->path);
        return MENU_DO_WATCH_REPLAY;
    }
    return MENU_DO_NOTHING;
}

static MenuAction screen_pause(Menu *m, const UiArt *art, Canvas c, const MenuRun *run)
{
    overlay(art, UI_OVERLAY_PAUSE);
    title_plate(art, c, run->online ? "The run goes on" : "Paused", 40);
    MenuAction act = MENU_DO_NOTHING;
    static const struct { int icon; const char *label; } items[] = {
        { UI_MI_CONTINUE, "Continue" }, { UI_MI_RESTART, "Restart Run" }, { UI_MI_SAVE, "Save Replay" },
        { UI_MI_RUNES, "Grimoire" }, { UI_MI_OPTIONS, "Options" }, { UI_MI_MAIN_MENU, "Main Menu" },
    };
    for (int i = 0; i < (int)ARRAY_COUNT(items); ++i) {
        int y = 100 + 30 * i;
        chains(art, c, 244, y, 152);
        bool enabled = i == 1 ? !run->online : i != 2 || run->live;   /* a watched replay is already saved */
        const char *label = i == 5 && run->online ? "Leave the Others" : items[i].label;
        if (!button(m, art, c, 244, y, 152, 24, items[i].icon, label, enabled)) continue;
        switch (i) {
        case 0: act = MENU_DO_CONTINUE; break;
        case 1: act = MENU_DO_RESTART; break;
        case 2: act = MENU_DO_SAVE_REPLAY; break;
        case 3: menu_open(m, MENU_BOOK); break;
        case 4: menu_open(m, MENU_OPTIONS); break;
        case 5: act = MENU_DO_END_RUN; break;
        }
    }
    if (m->back) act = MENU_DO_CONTINUE;
    return act;
}

static MenuAction screen_options(Menu *m, const UiArt *art, Canvas c)
{
    if (m->options_back == MENU_MAIN) forest_backdrop(art);
    overlay(art, UI_OVERLAY_PAUSE);
    title_plate(art, c, "Options", 8);
    ui_npatch(art, UI_PANEL, 20, arect(c, 110, 62, 420, 268));

    static const struct { int icon; const char *label; } tabs[] = {
        { UI_MI_GRAPHICS, "Graphics" }, { UI_MI_AUDIO, "Audio" }, { UI_MI_CONTROLS, "Controls" },
    };
    for (int i = 0; i < 3; ++i) {
        int x = 136 + 124 * i;
        bool active = m->options_tab == i;
        Widget w = widget(m, arect(c, x, 42, 120, 26), true);
        if (w.activated) m->options_tab = i;
        ui_npatch(art, active ? UI_TAB_ACTIVE : UI_TAB_NORMAL, 6, arect(c, x, active ? 42 : 44, 120, active ? 26 : 24));
        ui_blit(art, (UiTex)tabs[i].icon, ax(c, x + 12), ay(c, 46));
        text_centered(art, tabs[i].label, ax(c, x + 68), ay(c, 51), 1, active || w.hot ? TEXT_LIGHT : TEXT_DIM);
        if (w.hot && m->keyboard && (m->left || m->right)) m->options_tab = (m->options_tab + (m->right ? 1 : 2)) % 3;
    }

    Settings *s = &m->settings;
    bool changed = false;
    if (m->options_tab == 0) {
        static const char *const scales[] = { "Auto", "1x", "2x", "3x", "4x" };
        static const char *const tones[TONE_COUNT] = {
            [TONE_OFF] = "Off", [TONE_REINHARD] = "Reinhard", [TONE_REINHARD_WHITE] = "Reinhard, white point",
            [TONE_FILMIC] = "Filmic", [TONE_ACES] = "ACES", [TONE_AGX] = "AgX", [TONE_NEUTRAL] = "Neutral",
        };
        changed |= toggle_row(m, art, c, 74, "Ambient occlusion", "Soft shadows in corners", &s->ambient_occlusion);
        changed |= toggle_row(m, art, c, 100, "Ground mist", "Low fog between the trees", &s->mist);
        changed |= toggle_row(m, art, c, 126, "Anti-aliasing (FXAA)", NULL, &s->fxaa);
        changed |= toggle_row(m, art, c, 147, "Film grain", NULL, &s->film_grain);
        changed |= choice_row(m, art, c, 168, "Color correction", &s->tone_map, TONE_COUNT, tones);
#ifdef __EMSCRIPTEN__
        ui_text(art, "F11 switches the browser to full screen.", ax(c, 144), ay(c, 194), 1, TEXT_DIM);
#else
        changed |= toggle_row(m, art, c, 189, "Fullscreen", NULL, &s->fullscreen);
        changed |= toggle_row(m, art, c, 210, "VSync", NULL, &s->vsync);
#endif
        changed |= toggle_row(m, art, c, 231, "Voxel world", NULL, &s->voxels);
        changed |= toggle_row(m, art, c, 252, "Water reflections", NULL, &s->reflections);
        changed |= choice_row(m, art, c, 273, "Interface size", &s->ui_scale, SETTINGS_UI_SCALE_MAX + 1, scales);
    } else if (m->options_tab == 1) {
        changed |= slider_row(m, art, c, 86, "Master", &s->volume_master, 0, 100, true);
        changed |= slider_row(m, art, c, 114, "Music", &s->volume_music, 0, 100, true);
        changed |= slider_row(m, art, c, 142, "Effects", &s->volume_effects, 0, 100, true);
        changed |= slider_row(m, art, c, 170, "Voice", &s->volume_voice, 0, 100, true);
        ui_blit(art, UI_DIVIDER, ax(c, 260), ay(c, 200));
        changed |= slider_row(m, art, c, 220, "Screen shake", &s->screen_shake, 0, 100, true);
    } else {
        static const struct { const char *label; const char *keys[4]; int mouse; } binds[] = {
            { "Move", { "W", "A", "S", "D" }, -1 },  { "Jump", { "Space" }, -1 },
            { "Sprint", { "Shift" }, -1 },           { "Dash", { "2xShift" }, -1 },
            { "Swap shoulder", { "V" }, -1 },        { "Map", { "M" }, -1 },
            { "Character", { "C" }, -1 },            { "Free mouse", { "Tab" }, -1 },
            { "Grave Bolt", { 0 }, UI_MOUSE_LEFT },  { "Hex Slam", { 0 }, UI_MOUSE_RIGHT },
            { "Lightning", { "1" }, -1 },            { "Skeleton", { "2" }, -1 },
            { "Explosion", { "3" }, -1 },            { "Pause", { "Esc" }, -1 },
        };
        enum { ROWS = 7 };
        for (int i = 0; i < (int)ARRAY_COUNT(binds); ++i) {
            int col = i / ROWS, row = i % ROWS;
            int x = col ? 330 : 144, right = col ? 496 : 310, y = 80 + 19 * row;
            ui_text(art, binds[i].label, ax(c, x), ay(c, y), 1, TEXT_LIGHT);
            if (binds[i].mouse >= 0) { ui_blit(art, (UiTex)binds[i].mouse, ax(c, right - 18), ay(c, y - 5)); continue; }
            for (int k = 3; k >= 0; --k) {
                const char *key = binds[i].keys[k];
                if (!key) continue;
                int w = ui_text_width(art, key, 1) / c.s + 10;
                if (w < 20) w = 20;
                ui_npatch(art, UI_KEYCAP, 6, arect(c, right - w, y - 4, w, 18));
                text_centered(art, key, ax(c, right - w / 2), ay(c, y), 1, TEXT_LIGHT);
                right -= w + 4;
            }
        }
        ui_blit(art, UI_DIVIDER, ax(c, 260), ay(c, 214));
        changed |= slider_row(m, art, c, 234, "Mouse speed", &s->mouse_speed,
                              SETTINGS_MOUSE_SPEED_MIN, SETTINGS_MOUSE_SPEED_MAX, true);
        changed |= toggle_row(m, art, c, 260, "Story intro", NULL, &s->story_intro);
    }

    if (button(m, art, c, 272, 290, 96, 24, -1, "Back", true) || m->back) menu_open(m, m->options_back);
    return changed ? MENU_DO_APPLY_SETTINGS : MENU_DO_NOTHING;
}

static MenuAction screen_book(Menu *m, const UiArt *art, Canvas c)
{
    (void)c;
    if (m->book_back == MENU_MAIN) forest_backdrop(art);
    overlay(art, UI_OVERLAY_PAUSE);
    GrimoireKeys keys = { m->back, m->left, m->right };
    if (!grimoire_draw(art, &m->book, keys)) return MENU_DO_NOTHING;
    if (m->book_back == MENU_HIDDEN) return MENU_DO_CONTINUE;   /* opened with G during the run */
    menu_open(m, m->book_back);
    return MENU_DO_NOTHING;
}

static UiTex slot_frame(const Item *it)
{
    if (!it->present) return UI_SLOT_EMPTY;
    return it->rarity == RARITY_VIOLET ? UI_SLOT_VIOLET : it->rarity == RARITY_BLUE ? UI_SLOT_BLUE : UI_SLOT_GREEN;
}

static MenuAction screen_summary(Menu *m, const UiArt *art, Canvas c)
{
    const SimState *s = m->summary_sim;
    overlay(art, m->summary_death ? UI_OVERLAY_DEATH : UI_OVERLAY_PAUSE);
    ui_npatch(art, UI_PANEL, 20, arect(c, 76, 44, 488, 284));
    title_plate(art, c, s->player.campaign_won ? (s->campaign_stage == CAMPAIGN_STAGE_DROWNED_WYRM ? "The Drowned Wyrm is slain" : "The Elder Troll has fallen") :
                        m->summary_death ? "Your light has gone out" : "The run is over", 22);

    Age age = age_from_ticks(s->tick);
    ui_blit_frame(art, UI_SUMMARY_HEADSTONE, 4, ui_anim_frame(4), ax(c, 102), ay(c, 76), -1);
    text_centered(art, "Age", ax(c, 102 + 22 + 27), ay(c, 76 + 30), 1, TEXT_LIGHT);
    text_centered(art, TextFormat("%u", age.years), ax(c, 102 + 22 + 27), ay(c, 76 + 41), 2, TEXT_LIGHT);

    float seconds = (float)s->tick / (float)SIM_TICK_RATE;
    u32 dmg = s->player.damage_dealt;
    const struct { int icon; const char *label; const char *value; } stats[] = {
        { UI_MI_TIME,   "Time",         format_ticks(s->tick) },
        { UI_MI_AGE,    "Monsters slain", thousands(s->player.kills) },  /* the age is on the headstone */
        { UI_MI_DAMAGE, "Damage dealt", thousands(dmg) },
        { UI_MI_DPS,    "Average dps",  TextFormat("%.1f", seconds > 0 ? (float)dmg / seconds : 0.0f) },
        { UI_MI_SEED,   "Seed",         TextFormat("%llu", (unsigned long long)s->seed) },
    };
    for (int i = 0; i < 5; ++i) {
        int y = 72 + 23 * i;
        ui_blit(art, (UiTex)stats[i].icon, ax(c, 232), ay(c, y - 4));
        ui_text(art, stats[i].label, ax(c, 258), ay(c, y), 1, TEXT_LIGHT);
        text_right(art, stats[i].value, ax(c, 530), ay(c, y), 1, TEXT_LIGHT);
    }
    if (m->profile.runs) {
        const char *line = TextFormat("Sigils %u/3 - Victories %u - Titles %d",
                                      (unsigned)s->player.sigils, (unsigned)m->profile.victories,
                                      meta_title_count(m->profile.titles_mask));
        text_centered(art, line, ax(c, 320), ay(c, 176), 1, TEXT_LIGHT);
    }
    ui_blit(art, UI_DIVIDER, ax(c, 295), ay(c, 186));

    ui_blit(art, UI_MI_GEAR, ax(c, 232), ay(c, 209));
    for (int i = 0; i < ITEM_SLOT_COUNT; ++i) {
        const Item *it = &s->player.equipped[i];
        int x = 258 + 32 * i;
        ui_blit(art, slot_frame(it), ax(c, x), ay(c, 204));
        if (it->present) ui_blit(art, (UiTex)(UI_ITEM_STAFF + i), ax(c, x + 2), ay(c, 206));
    }
    ui_blit(art, UI_MI_RUNES, ax(c, 232), ay(c, 241));
    u32 open = sim_rune_sockets(s);
    for (int i = 0; i < (int)AGE_MAX_RUNE_SOCKETS; ++i) {
        int x = 258 + 32 * i;
        u8 rune = s->player.rune_sockets[i];
        ui_blit(art, (u32)i < open ? UI_SOCKET_EMPTY : UI_SOCKET_LOCKED, ax(c, x), ay(c, 236));
        if ((u32)i < open && rune != RUNE_NONE) ui_blit(art, (UiTex)(UI_RUNE_EMBER + rune - RUNE_EMBER), ax(c, x + 2), ay(c, 238));
    }
    if (m->summary_checked) {
        bool ok = m->summary_check.ok;
        ui_blit(art, ok ? UI_SEAL_VALID : UI_SEAL_DESYNC, ax(c, 478), ay(c, 216));
        text_centered(art, ok ? "valid" : "desync", ax(c, 492), ay(c, 252), 1, ok ? TEXT_GLOW : TEXT_WARN);
    }

    MenuAction act = MENU_DO_NOTHING;
    if (button(m, art, c, 100, 280, 104, 24, UI_MI_NEW_RUN, "New Run", !m->summary_online))  act = MENU_DO_NEW_RUN;
    if (button(m, art, c, 212, 280, 110, 24, UI_MI_RESTART, "Same Seed", !m->summary_online)) act = MENU_DO_RESTART;
    if (button(m, art, c, 330, 280, 116, 24, UI_MI_SAVE, "Save Replay", m->summary_checked)) act = MENU_DO_SAVE_REPLAY;
    if (button(m, art, c, 454, 280, 84, 24, UI_MI_MAIN_MENU, "Menu", true) || m->back) menu_open(m, MENU_MAIN);
    return act;
}

/* ---------------------------------------------------------------- frame */

static void read_navigation(Menu *m)
{
    bool pad = IsGamepadAvailable(0);
    bool up    = IsKeyPressed(KEY_UP)   || IsKeyPressedRepeat(KEY_UP)   || (pad && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_LEFT_FACE_UP));
    bool down  = IsKeyPressed(KEY_DOWN) || IsKeyPressedRepeat(KEY_DOWN) || (pad && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_LEFT_FACE_DOWN));
    m->left    = IsKeyPressed(KEY_LEFT) || IsKeyPressedRepeat(KEY_LEFT) || (pad && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_LEFT_FACE_LEFT));
    m->right   = IsKeyPressed(KEY_RIGHT) || IsKeyPressedRepeat(KEY_RIGHT) || (pad && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_LEFT_FACE_RIGHT));
    m->confirm = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || (pad && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    m->back    = IsKeyPressed(KEY_ESCAPE) || (pad && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT));

    if (m->fresh) { m->fresh = false; m->left = m->right = m->confirm = m->back = false; return; }
    int n = m->last_widget_count;
    if ((up || down || m->left || m->right || m->confirm) && !m->keyboard) { m->keyboard = true; if (up || down) return; }
    if (n > 0 && (up || down)) m->focus = (m->focus + (down ? 1 : n - 1)) % n;
}

MenuAction menu_frame(Menu *m, const UiArt *art, const MenuRun *run)
{
    m->sound = MENU_SOUND_NONE;
    if (m->screen == MENU_HIDDEN) return MENU_DO_NOTHING;
    read_navigation(m);
    follow_coop(m, run->coop);
    m->submit = m->confirm && m->field >= 0;   /* Enter in a text field means the screen's main button */
    if (m->submit) m->confirm = false;
    m->widget_count = 0;
    Canvas c = canvas();
    MenuScreen shown = m->screen;
    int focus_before = m->focus;

    MenuAction act = MENU_DO_NOTHING;
    switch (m->screen) {
    case MENU_MAIN:    act = screen_main(m, art, c, run); break;
    case MENU_SEED:    act = screen_seed(m, art, c); break;
    case MENU_REPLAYS: act = screen_replays(m, art, c); break;
    case MENU_PAUSE:   act = screen_pause(m, art, c, run); break;
    case MENU_OPTIONS: act = screen_options(m, art, c); break;
    case MENU_SUMMARY: act = screen_summary(m, art, c); break;
    case MENU_BOOK:    act = screen_book(m, art, c); break;
    case MENU_ONLINE:  act = screen_online(m, art, c, run->coop); break;
    case MENU_LOBBIES: act = screen_lobbies(m, art, c, run->coop); break;
    case MENU_LOBBY:   act = screen_lobby(m, art, c, run->coop); break;
    case MENU_HIDDEN:  break;
    }
    if (m->screen == shown) m->last_widget_count = m->widget_count;
    if (m->focus >= m->last_widget_count && m->last_widget_count > 0) m->focus = m->last_widget_count - 1;
    if (m->sound == MENU_SOUND_NONE) {
        if (m->back && m->screen != shown) m->sound = MENU_SOUND_BACK;
        else if (m->screen == shown && m->focus != focus_before) m->sound = MENU_SOUND_MOVE;
    }

    if (m->note[0] && GetTime() < m->note_until)
        text_centered(art, m->note, GetScreenWidth() / 2, GetScreenHeight() - 16 * c.s, 1, TEXT_GLOW);
    ui_cursor(art);
    return act;
}
