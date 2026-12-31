/* altar_ui.c - the altar panel: a spell circle to fit runes into.
 *
 * Left: the five spells of the loadout and the rune pouch. Middle: the
 * chosen spell's circle, a stone plate with a core and three rings that
 * start empty. Runes are its puzzle pieces: each fits only some rings, and
 * its inner edges must match the outer edges below it (spellcraft.h). Right:
 * the scrying mirror (spell_preview.c) plays what the spell would do, and the
 * lines under it say what it does and whether the circle holds.
 *
 * Pick a rune up from the pouch (drag it, or click it to carry it), turn it
 * over with the right mouse button, the wheel or R, and drop it on a ring.
 * Right click on a fitted piece takes it back out. Like the character panel
 * it is immediate mode: every change is a SimCommand (CMD_ALTAR_*), and the
 * sim checks it again (in reach, the gold, the fit), so the panel can never
 * cheat. The flashes, sparks and glows are the panel's own and never touch
 * the sim.
 */
#include "ui.h"
#include "altar_ui.h"
#include "spell_preview.h"
#include "../sim/character.h"
#include "../sim/tuning.h"

#include <math.h>
#include <raymath.h>
#include <stdio.h>
#include <string.h>

static const Color TEXT      = { 214, 202, 178, 255 };
static const Color TEXT_DIM  = { 132, 122, 106, 255 };
static const Color TEXT_GOOD = { 140, 226, 140, 255 };
static const Color TEXT_BAD  = { 226, 122, 100, 255 };
static const Color TEXT_WARN = { 236, 190, 96, 255 };
static const Color SELECTED  = { 190, 120, 255, 255 };
static const Color BONE_INK  = { 226, 214, 186, 255 };

static const char *TYPE_NAMES[] = { "Element", "Form", "Trigger", "Bridge" };
static const char *RING_NAMES[CIRCLE_RING_COUNT] = { "Core", "Ring I", "Ring II", "Ring III" };

/* Art geometry: must match tools/gen_spellcircle_assets.lua. */
#define PLATE      224
#define PLATE_C    112.0f
#define CORE_R     22.0f
static const float BAND_R0[CIRCLE_RING_COUNT] = { 0.0f, 27.0f, 55.0f, 81.0f };
static const float BAND_R1[CIRCLE_RING_COUNT] = { 22.0f, 51.0f, 77.0f, 101.0f };
/* Radius of the gap above each ring, where its outer edges meet the next. */
static const float SEAM_R[CIRCLE_RING_COUNT] = { 24.5f, 53.0f, 79.0f, 0.0f };

/* Panel layout in art pixels (times ui_scale). */
#define PANEL_W 612
#define PANEL_H 322
#define FONT_PX 7     /* body text: 7 art px = 14 screen px at 2x */

/* ------------------------------------------------------------ panel state */

#define FX_MAX 48
typedef enum FxKind { FX_SNAP, FX_FIZZLE, FX_TWINKLE, FX_DUST } FxKind;
typedef struct Fx { FxKind kind; float born, x, y; Color tint; } Fx;

static struct {
    int   held;            /* pouch index being carried, -1 none */
    bool  held_flipped;
    bool  dragging;        /* the button is still down since the pick-up */
    Vector2 press_at;
    int   spell;           /* loadout slot shown last frame, -1 at first */
    SpellRune last[CIRCLE_SLOTS];
    u8    last_closed;
    Fx    fx[FX_MAX];
    int   fx_count;
    float ring_flash[CIRCLE_RING_COUNT];   /* time a ring last closed */
    float placed_at[CIRCLE_SLOTS];         /* time a piece settled in */
    char  message[96];     /* the last refusal, shown under the circle */
    Color message_color;
    float message_at;
    int   hint_slot;       /* slot the carried rune last chimed over, -1 none */
    struct { u8 sound; i8 variant; } sounds[16];   /* for main.c, then audio */
    int   sound_count;
    /* debug runs: what the pouch is refilled with */
    int   dbg_rarity, dbg_page, dbg_power;
    bool  book;            /* the spellbook is open over the circle */
} panel = { .held = -1, .spell = -1, .hint_slot = -1, .dbg_rarity = RARITY_VIOLET };

static float now(void) { return (float)GetTime(); }
static float clamp_f(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void fx_spawn(FxKind kind, float x, float y, Color tint)
{
    if (panel.fx_count >= FX_MAX) {   /* drop the oldest */
        memmove(&panel.fx[0], &panel.fx[1], sizeof panel.fx[0] * (FX_MAX - 1));
        panel.fx_count = FX_MAX - 1;
    }
    panel.fx[panel.fx_count++] = (Fx){ kind, now(), x, y, tint };
}

static void sound(AltarSound what, int variant)
{
    if (panel.sound_count >= (int)(sizeof panel.sounds / sizeof panel.sounds[0])) return;
    panel.sounds[panel.sound_count].sound = (u8)what;
    panel.sounds[panel.sound_count].variant = (i8)variant;
    panel.sound_count++;
}

AltarSound ui_altar_take_sound(int *variant)
{
    if (panel.sound_count == 0) return ALTAR_SOUND_NONE;
    AltarSound what = (AltarSound)panel.sounds[0].sound;
    *variant = panel.sounds[0].variant;
    memmove(&panel.sounds[0], &panel.sounds[1], sizeof panel.sounds[0] * (size_t)(--panel.sound_count));
    return what;
}

static void say(const char *text, Color c)
{
    snprintf(panel.message, sizeof panel.message, "%s", text);
    panel.message_color = c;
    panel.message_at = now();
}

/* ------------------------------------------------------------- geometry */

typedef struct Plate { int x, y, s; } Plate;   /* top-left on screen, scale */

static Vector2 plate_point(const Plate *pl, float deg, float r)
{
    float a = deg * DEG2RAD;
    return (Vector2){ (float)pl->x + (PLATE_C + sinf(a) * r) * pl->s, (float)pl->y + (PLATE_C - cosf(a) * r) * pl->s };
}

static Vector2 slot_centre(const Plate *pl, u32 slot)
{
    if (slot == CIRCLE_CORE) return plate_point(pl, 0, 0);
    i32 start, span;
    circle_slot_arc(slot, &start, &span);
    u32 ring = circle_ring_of(slot);
    return plate_point(pl, (float)start + (float)span * 0.5f, (BAND_R0[ring] + BAND_R1[ring]) * 0.5f);
}

/* The circle slot under a screen point, or -1. */
static int slot_at(const Plate *pl, Vector2 m)
{
    float dx = (m.x - (float)pl->x) / pl->s - PLATE_C, dy = (m.y - (float)pl->y) / pl->s - PLATE_C;
    float r = sqrtf(dx * dx + dy * dy);
    float deg = fmodf(atan2f(dx, -dy) * RAD2DEG + 360.0f, 360.0f);
    if (r <= CORE_R + 1.5f) return CIRCLE_CORE;
    for (u32 ring = CIRCLE_RING_INNER; ring < CIRCLE_RING_COUNT; ++ring) {
        if (r < BAND_R0[ring] - 2.0f || r > BAND_R1[ring] + 2.0f) continue;
        u32 first = circle_ring_first(ring), n = circle_ring_size(ring);
        for (u32 i = 0; i < n; ++i) {
            i32 start, span;
            circle_slot_arc(first + i, &start, &span);
            float off = fmodf(deg - (float)start + 720.0f, 360.0f);
            if (off < (float)span) return (int)(first + i);
        }
    }
    return -1;
}

/* Where the outer edge of a slot's half (or a core port) sits: in the gap
 * above the slot's ring. */
static Vector2 seam_point(const Plate *pl, u32 slot, u32 half)
{
    u32 ring = circle_ring_of(slot);
    if (ring == CIRCLE_RING_CORE) return plate_point(pl, (float)half * 120.0f, SEAM_R[0]);
    i32 start, span;
    circle_slot_arc(slot, &start, &span);
    return plate_point(pl, (float)start + (float)span * (half ? 0.75f : 0.25f), SEAM_R[ring]);
}

/* ---------------------------------------------------------------- drawing */

static void draw_edge(const UiArt *art, int s, u8 edge, Vector2 at, Color tint)
{
    const Texture2D *tex = &art->tex[UI_CIRCLE_EDGES];
    if (edge >= EDGE_COUNT) return;
    if (!tex->id) { DrawCircleV(at, 3.0f * s, tint); return; }
    Rectangle src = { (float)(edge * 11), 0, 11, 11 };
    Rectangle dst = { at.x - 5.5f * s, at.y - 5.5f * s, 11.0f * s, 11.0f * s };
    DrawTexturePro(*tex, src, dst, (Vector2){ 0, 0 }, 0.0f, tint);
}

static void draw_layer(const UiArt *art, UiTex t, const Plate *pl, Color tint)
{
    const Texture2D *tex = &art->tex[t];
    if (!tex->id) return;
    DrawTextureEx(*tex, (Vector2){ (float)pl->x, (float)pl->y }, 0.0f, (float)pl->s, tint);
}

static void draw_strip(const UiArt *art, UiTex t, int frames, int frame, Vector2 centre, int s, Color tint)
{
    const Texture2D *tex = &art->tex[t];
    if (!tex->id || frame < 0 || frame >= frames) return;
    float fw = (float)(tex->width / frames), fh = (float)tex->height;
    Rectangle src = { fw * (float)frame, 0, fw, fh };
    Rectangle dst = { centre.x - fw * 0.5f * s, centre.y - fh * 0.5f * s, fw * s, fh * s };
    DrawTexturePro(*tex, src, dst, (Vector2){ 0, 0 }, 0.0f, tint);
}

static Color group_color(const SpellRune *r)
{
    const SpellRuneDef *d = spell_rune_def((SpellRuneKind)r->kind);
    if (d->group >= GROUP_COUNT) return BONE_INK;
    return ui_spell_rune_group_color((SpellRuneGroup)d->group);
}

/* The carved mark of a rune: its shape by type, its first letter, no frame. */
static void rune_mark(const SpellRune *r, Vector2 c, float size, float alpha)
{
    const SpellRuneDef *d = spell_rune_def((SpellRuneKind)r->kind);
    Color col = ColorAlpha(group_color(r), alpha);
    float rad = size * 0.5f;
    if (d->type == SRUNE_TYPE_BRIDGE) DrawCircleLinesV(c, rad, col);
    else {
        int sides = d->type == SRUNE_TYPE_ELEMENT ? 4 : d->type == SRUNE_TYPE_FORM ? 6 : 3;
        float rot = d->type == SRUNE_TYPE_TRIGGER ? -90.0f : 0.0f;
        DrawPoly(c, sides, rad, rot, ColorAlpha(col, 0.18f * alpha));
        DrawPolyLinesEx(c, sides, rad, rot, size / 12.0f, col);
    }
    char mark[2] = { d->name[0], 0 };
    int fs = (int)(size * 0.55f);
    ui_label(mark, (int)c.x - ui_label_width(mark, fs) / 2 + 1, (int)c.y - fs / 2 + 1, fs, ColorAlpha(BLACK, alpha));
    ui_label(mark, (int)c.x - ui_label_width(mark, fs) / 2, (int)c.y - fs / 2, fs, col);
}

static void rune_tip(Tooltip *t, const SpellRune *r)
{
    const SpellRuneDef *d = spell_rune_def((SpellRuneKind)r->kind);
    ui_tip_add(t, ui_rarity_color((Rarity)r->rarity), TextFormat("%s  (%s %s)", d->name, rarity_name((Rarity)r->rarity),
                                                                 TYPE_NAMES[d->type]));
    if (d->group < GROUP_COUNT)
        ui_tip_add(t, ui_spell_rune_group_color((SpellRuneGroup)d->group),
                   TextFormat("%s group, power %u%%", spell_rune_group_def((SpellRuneGroup)d->group)->name, r->power));
    else
        ui_tip_add(t, BONE_INK, TextFormat("bridge stone, power %u%%", r->power));
    ui_tip_add(t, TEXT, TextFormat(d->text, spell_rune_value(r)));
    if (d->cast_speed) ui_tip_add(t, TEXT_BAD, TextFormat("%d%% cast speed", d->cast_speed));
    char rings[48] = "";
    for (u32 ring = 0; ring < CIRCLE_RING_COUNT; ++ring)
        if (d->ring_mask & CIRCLE_RING_BIT(ring))
            snprintf(rings + strlen(rings), sizeof rings - strlen(rings), "%s%s", rings[0] ? ", " : "", RING_NAMES[ring]);
    ui_tip_add(t, TEXT_DIM, TextFormat("fits: %s", rings));
}

/* What a spell's runes add up to, one line each. */
static int describe(const SpellEffects *e, char lines[][UI_TOOLTIP_LINE_LEN], int max)
{
    int n = 0;
#define LINE(...) do { if (n < max) snprintf(lines[n++], UI_TOOLTIP_LINE_LEN, __VA_ARGS__); } while (0)
    if (e->more_damage)      LINE("%+d%% damage", e->more_damage);
    if (e->shock)            LINE("Hits shock: +%u%% damage taken", e->shock);
    if (e->leech)            LINE("Leeches %u%% of damage as health", e->leech);
    if (e->ignite)           LINE("Hits burn for %u%% over 2 s", e->ignite);
    if (e->chill)            LINE("Hits slow by %u%%", e->chill);
    if (e->freeze_ticks)     LINE("Freezes slowed foes for %.1f s", (float)e->freeze_ticks / SIM_TICK_RATE);
    if (e->frozen_more_damage) LINE("Frozen foes take %u%% more", e->frozen_more_damage);
    if (e->chain_targets)    LINE("Arcs to %u foes for %u%%", e->chain_targets, e->chain_damage);
    if (e->echo_damage)      LINE("Casts again by itself for %u%%", e->echo_damage);
    if (e->detonate_damage)  LINE("Explodes for %u%% in %.1f m", e->detonate_damage, fx_to_float(e->detonate_radius));
    if (e->splinters)        LINE("%u splinters for %u%% each", e->splinters, e->splinter_damage);
    if (e->haste)            LINE("Casting: %u%% more move speed", e->haste);
    if (e->ambush)           LINE("%u%% more vs. unhurt foes", e->ambush);
    if (e->stormcall_damage) LINE("Kills call lightning: %u%%", e->stormcall_damage);
    if (e->raise_chance)     LINE("Kills raise a skeleton: %u%%", e->raise_chance);
    if (e->pyre_damage)      LINE("Kills set foes alight: %u%%", e->pyre_damage);
    if (e->on_dash)          LINE(e->on_dash_ignores_cooldown ? "Dash casts it, always" : "Dash casts it when ready");
    if (e->crit_chance)      LINE("%+d%% crit chance", e->crit_chance);
#undef LINE
    return n;
}

static void body(const char *text, int x, int y, int s, Color c) { ui_label(text, x, y, FONT_PX * s, c); }

/* Body text within max_w: one size smaller if it must, else cut with "..". */
static void body_fit(const char *text, int x, int y, int s, int max_w, Color c)
{
    int size = FONT_PX * s;
    if (ui_label_width(text, size) > max_w) size = (FONT_PX - 1) * s;
    if (ui_label_width(text, size) <= max_w) { ui_label(text, x, y + (FONT_PX * s - size) / 2, size, c); return; }
    char cut[UI_TOOLTIP_LINE_LEN];
    snprintf(cut, sizeof cut, "%s", text);
    for (size_t len = strlen(cut); len > 0; --len) {
        cut[len] = 0;
        if (ui_label_width(TextFormat("%s..", cut), size) <= max_w) break;
    }
    ui_label(TextFormat("%s..", cut), x, y + (FONT_PX * s - size) / 2, size, c);
}

/* ------------------------------------------------------------ the circle */

typedef struct CircleView {
    const SpellRune *circle;
    const SpellDef  *def;
    u32   open_rings;
    bool  powered[CIRCLE_SLOTS];
    SpellRune held;        /* kind 0 when nothing is carried */
    int   hover_slot;
    CircleCheck hover_fit;
    bool  hover_fits_flipped;
} CircleView;

static void draw_circle(const UiArt *art, const Plate *pl, const CircleView *v, u8 rings_closed)
{
    float t = now();
    int s = pl->s;
    /* the plate, its rim glint running */
    const Texture2D *plate = &art->tex[UI_CIRCLE_PLATE];
    if (plate->id) {
        int frame = (int)(t * 1000.0f / 160.0f) % 8;
        Rectangle src = { (float)(frame * PLATE), 0, PLATE, PLATE };
        DrawTexturePro(*plate, src, (Rectangle){ (float)pl->x, (float)pl->y, (float)PLATE * s, (float)PLATE * s },
                       (Vector2){ 0, 0 }, 0.0f, WHITE);
    } else {
        DrawCircleV(plate_point(pl, 0, 0), 110.0f * s, (Color){ 30, 28, 34, 255 });
    }

    /* locked rings lie under a veil of dust */
    for (u32 ring = CIRCLE_RING_INNER; ring < CIRCLE_RING_COUNT; ++ring) {
        if (ring < v->open_rings) continue;
        DrawRing(plate_point(pl, 0, 0), BAND_R0[ring] * s - s, BAND_R1[ring] * s + s, 0, 360, 72, ColorAlpha((Color){ 8, 7, 10, 255 }, 0.72f));
    }

    /* the core's essence turns at the centre, coloured by the element */
    DamageType element = circle_element(v->circle, v->def);
    Color ink = spell_preview_element_color(element);
    draw_strip(art, UI_CIRCLE_FX_CORE, 8, (int)(t * 1000.0f / 110.0f) % 8, plate_point(pl, 0, 0), s,
               ColorAlpha(ink, v->circle[CIRCLE_CORE].kind ? 0.95f : 0.45f));

    /* fit hints while a rune is carried: where it fits, where only turned over */
    if (v->held.kind) {
        for (u32 slot = 0; slot < CIRCLE_SLOTS; ++slot) {
            SpellRune as_is = v->held, flipped = v->held;
            as_is.flipped = v->held.flipped;
            flipped.flipped = !v->held.flipped;
            bool fits = circle_check_place(v->circle, v->def, v->open_rings, slot, as_is).fit == FIT_OK;
            bool turn = !fits && circle_check_place(v->circle, v->def, v->open_rings, slot, flipped).fit == FIT_OK;
            if (!fits && !turn) continue;
            float pulse = 0.35f + 0.2f * sinf(t * 6.0f + (float)slot);
            draw_layer(art, (UiTex)(UI_CIRCLE_PIECE_0 + slot), pl, ColorAlpha(fits ? TEXT_GOOD : TEXT_WARN, pulse));
        }
    }

    /* the fitted pieces: stone, then the inlay lit from the core outward */
    for (u32 slot = 0; slot < CIRCLE_SLOTS; ++slot) {
        const SpellRune *r = &v->circle[slot];
        if (!r->kind) continue;
        float settle = clamp_f(1.0f - (t - panel.placed_at[slot]) / 0.25f, 0.0f, 1.0f);
        Color stone = v->powered[slot] ? WHITE : (Color){ 150, 120, 120, 255 };
        draw_layer(art, (UiTex)(UI_CIRCLE_PIECE_0 + slot), pl, stone);
        u32 ring = circle_ring_of(slot);
        float wave = 0.5f + 0.5f * sinf(t * 2.4f - (float)ring * 0.9f);
        bool resonant = circle_resonant(v->circle, slot);
        float glow = v->powered[slot] ? 0.55f + 0.35f * wave : 0.15f;
        if (resonant) glow = 0.75f + 0.25f * wave;
        if (rings_closed & CIRCLE_RING_BIT(ring)) glow = fminf(glow + 0.15f, 1.0f);
        draw_layer(art, (UiTex)(UI_CIRCLE_INLAY_0 + slot), pl, ColorAlpha(group_color(r), fminf(glow + settle, 1.0f)));
        if (settle > 0.0f) draw_layer(art, (UiTex)(UI_CIRCLE_PIECE_0 + slot), pl, ColorAlpha(WHITE, settle * 0.6f));
        Vector2 c = slot_centre(pl, slot);
        rune_mark(r, c, (slot == CIRCLE_CORE ? 15.0f : 13.0f) * s, v->powered[slot] ? 1.0f : 0.5f);
        if (r->flipped) ui_label("~", (int)c.x + 7 * s, (int)c.y - 9 * s, 6 * s, ColorAlpha(BONE_INK, 0.8f));
    }

    /* the edges: what each piece (and the core) offers to the ring above */
    for (u32 slot = 0; slot < CIRCLE_SLOTS; ++slot) {
        u32 ring = circle_ring_of(slot);
        if (ring + 1 >= CIRCLE_RING_COUNT || ring + 1 >= v->open_rings) continue;
        if (slot != CIRCLE_CORE && !v->circle[slot].kind) continue;
        u32 halves = slot == CIRCLE_CORE ? 3u : 2u;
        for (u32 h = 0; h < halves; ++h) {
            u8 e = circle_outer_edge(v->circle, v->def, slot, h);
            draw_edge(art, s, e, seam_point(pl, slot, h), ColorAlpha(WHITE, 0.92f));
        }
    }

    /* the carried rune over the slot under the cursor: a ghost of the
     * piece, its inner edges green where they meet, red where they do not */
    if (v->held.kind && v->hover_slot >= 0) {
        u32 slot = (u32)v->hover_slot;
        bool ok = v->hover_fit.fit == FIT_OK;
        draw_layer(art, (UiTex)(UI_CIRCLE_PIECE_0 + slot), pl, ColorAlpha(ok ? WHITE : (Color){ 255, 120, 110, 255 }, 0.55f));
        draw_layer(art, (UiTex)(UI_CIRCLE_INLAY_0 + slot), pl, ColorAlpha(group_color(&v->held), 0.8f));
        rune_mark(&v->held, slot_centre(pl, slot), 13.0f * s, 0.9f);
        if (slot != CIRCLE_CORE) {
            u8 in[2], out[2];
            circle_piece_edges(&v->held, in, out);
            u8 below[2];
            u32 n = circle_below(slot, below);
            u32 ring = circle_ring_of(slot);
            for (u32 w = 0; w < n; ++w) {
                /* the half (or port) this inner edge rests on */
                u32 half = ring == CIRCLE_RING_INNER ? slot - 1u
                         : ring == CIRCLE_RING_MIDDLE ? (w ? 0u : 1u)
                         : (slot - circle_ring_first(ring)) % 2u;
                u8 offered = circle_outer_edge(v->circle, v->def, below[w], half);
                bool match = (below[w] == CIRCLE_CORE || v->circle[below[w]].kind) && circle_edges_match(offered, in[w]);
                Vector2 seam = seam_point(pl, below[w], half);
                Vector2 centre = plate_point(pl, 0, 0);
                Vector2 dir = Vector2Normalize((Vector2){ seam.x - centre.x, seam.y - centre.y });
                Vector2 mine = { seam.x + dir.x * 9.0f * s, seam.y + dir.y * 9.0f * s };
                DrawCircleV(mine, 6.5f * s, ColorAlpha((Color){ 12, 10, 14, 255 }, 0.9f));
                DrawCircleLinesV(mine, 6.5f * s, match ? TEXT_GOOD : TEXT_BAD);
                draw_edge(art, s, in[w], mine, match ? TEXT_GOOD : TEXT_BAD);
            }
        }
    }

    /* panel effects: snaps, fizzles, the twinkle of a closing ring */
    int keep = 0;
    for (int i = 0; i < panel.fx_count; ++i) {
        Fx *f = &panel.fx[i];
        float age = t - f->born;
        Vector2 c = { f->x, f->y };
        bool alive = true;
        switch (f->kind) {
        case FX_SNAP:    alive = age < 0.48f; draw_strip(art, UI_CIRCLE_FX_SNAP, 8, (int)(age / 0.06f), c, s, f->tint); break;
        case FX_FIZZLE:  alive = age < 0.42f; draw_strip(art, UI_CIRCLE_FX_FIZZLE, 6, (int)(age / 0.07f), c, s, WHITE); break;
        case FX_TWINKLE: alive = age < 0.48f; if (age >= 0.0f) draw_strip(art, UI_CIRCLE_FX_TWINKLE, 6, (int)(age / 0.08f), c, s, f->tint); break;
        case FX_DUST:    alive = age < 0.42f; draw_strip(art, UI_CIRCLE_FX_FIZZLE, 6, (int)(age / 0.07f), c, s, ColorAlpha(GRAY, 0.6f)); break;
        }
        if (alive || age < 0.0f) panel.fx[keep++] = *f;
    }
    panel.fx_count = keep;

    /* a closing ring sends a wave of light around itself */
    for (u32 ring = CIRCLE_RING_INNER; ring < CIRCLE_RING_COUNT; ++ring) {
        float age = t - panel.ring_flash[ring];
        if (panel.ring_flash[ring] <= 0.0f || age > 0.8f) continue;
        float a = 1.0f - age / 0.8f;
        float mid = (BAND_R0[ring] + BAND_R1[ring]) * 0.5f;
        DrawRing(plate_point(pl, 0, 0), (mid - 2.0f - age * 10.0f) * s, (mid + 2.0f + age * 10.0f) * s, 0, 360, 96,
                 ColorAlpha(ink, 0.35f * a));
    }
}

/* -------------------------------------------------------- change effects */

/* Compares the circle with last frame's and celebrates what changed. */
static void notice_changes(const Plate *pl, u32 spell_slot, const SpellRune *circle, u8 closed)
{
    float t = now();
    if (panel.spell != (int)spell_slot) {
        if (panel.spell >= 0) sound(ALTAR_SOUND_SPELL, 0);
        panel.spell = (int)spell_slot;
        memcpy(panel.last, circle, sizeof panel.last);
        panel.last_closed = closed;
        for (u32 i = 0; i < CIRCLE_SLOTS; ++i) panel.placed_at[i] = -10.0f;
        return;
    }
    for (u32 slot = 0; slot < CIRCLE_SLOTS; ++slot) {
        const SpellRune *a = &panel.last[slot], *b = &circle[slot];
        if (a->kind == b->kind && a->power == b->power && a->flipped == b->flipped) continue;
        Vector2 c = slot_centre(pl, slot);
        if (b->kind) {
            fx_spawn(FX_SNAP, c.x, c.y, group_color(b));
            panel.placed_at[slot] = t;
            const SpellRuneDef *d = spell_rune_def((SpellRuneKind)b->kind);
            sound(ALTAR_SOUND_SET, d ? d->group : GROUP_NONE);
        } else {
            fx_spawn(FX_DUST, c.x, c.y, WHITE);
            sound(ALTAR_SOUND_REMOVE, 0);
        }
    }
    for (u32 ring = CIRCLE_RING_INNER; ring < CIRCLE_RING_COUNT; ++ring) {
        u8 bit = CIRCLE_RING_BIT(ring);
        if (!(closed & bit) || (panel.last_closed & bit)) continue;
        panel.ring_flash[ring] = t;
        sound(ALTAR_SOUND_RING_CLOSED, (int)ring);
        float mid = (BAND_R0[ring] + BAND_R1[ring]) * 0.5f;
        for (int k = 0; k < 10; ++k) {
            Vector2 p = plate_point(pl, (float)k * 36.0f + 10.0f, mid + (float)((k * 7) % 5) - 2.0f);
            Fx f = { FX_TWINKLE, t + 0.04f * (float)k, p.x, p.y, WHITE };
            if (panel.fx_count < FX_MAX) panel.fx[panel.fx_count++] = f;
        }
        say(TextFormat("%s closes: %s", RING_NAMES[ring],
                       ring == CIRCLE_RING_INNER ? "15% more damage" : ring == CIRCLE_RING_MIDDLE ? "15% more cast speed" : "+10% crit chance"),
            TEXT_GOOD);
    }
    memcpy(panel.last, circle, sizeof panel.last);
    panel.last_closed = closed;
}

/* ------------------------------------------------------------- the panel */

/* Where the panel puts the plate for this window. */
static Plate panel_plate(void)
{
    int s = ui_scale();
    int pw = PANEL_W * s, ph = PANEL_H * s;
    int px = (GetScreenWidth() - pw) / 2, py = (GetScreenHeight() - ph) / 2;
    if (py < 4 * s) py = 4 * s;
    return (Plate){ px + 160 * s, py + 34 * s, s };
}

void ui_altar_debug_book(bool open) { panel.book = open; }

void ui_altar_debug_hold(int pouch, bool flipped)
{
    panel.held = pouch;
    panel.held_flipped = flipped;
    panel.dragging = false;
}

Vector2 ui_altar_slot_point(u32 circle_slot)
{
    Plate pl = panel_plate();
    return slot_centre(&pl, circle_slot);
}

/* Debug buttons 3-5 work on the shown spell's circle: nothing to do on an empty slot. */
static bool empty_spell_slot(const PlayerState *ps, u32 spell_slot, int button)
{
    return button >= 3 && ps->slot_spell[spell_slot] == SPELL_NONE;
}

static void reason(char *out, size_t len, CircleCheck c)
{
    if (c.fit == FIT_EDGE_BELOW || c.fit == FIT_EDGE_ABOVE)
        snprintf(out, len, "%s: wants %s, has %s", circle_fit_text(c.fit),
                 circle_edge_name((CircleEdge)c.needed), circle_edge_name((CircleEdge)c.offered));
    else
        snprintf(out, len, "%s", circle_fit_text(c.fit));
}

static void forge_buttons(const UiArt *art, const SimState *sim, const ModifierList *mods, int x, int y, int s,
                          Tooltip *tip, bool left, UiCommand *cmd)
{
    static const char *const SHAPE_LABELS[SPELL_SHAPE_COUNT] = { "Bolt", "Cone", "Strike", "Minion", "Burst" };
    static const char *const SHAPE_HELP[SPELL_SHAPE_COUNT] = {
        "ranged projectile", "close-range area", "delayed area strike", "summoned creature", "corpse explosion"
    };
    const PlayerState *ps = &sim->player;
    ui_text(art, "This slot holds no spell", x, y, 1, TEXT);
    body("Forge one: essence, land and biome shape it.", x, y + 16 * s, s, TEXT_DIM);
    body(TextFormat("Essence  P%u N%u L%u F%u C%u", ps->essence[DAMAGE_PHYSICAL], ps->essence[DAMAGE_NECROTIC],
                    ps->essence[DAMAGE_LIGHTNING], ps->essence[DAMAGE_FIRE], ps->essence[DAMAGE_COLD]),
         x, y + 26 * s, s, TEXT_DIM);
    int bw = 46 * s, bh = 16 * s;
    for (int shape = 0; shape < SPELL_SHAPE_FORGE_COUNT; ++shape) {
        int bx = x + (shape % 3) * (bw + 4 * s), by = y + 40 * s + (shape / 3) * (bh + 4 * s);
        bool hov = ui_hovered(bx, by, bw, bh);
        ui_stretch(art, UI_ROW_HOVER, (Rectangle){ (float)bx, (float)by, (float)bw, (float)bh }, hov ? WHITE : ColorAlpha(WHITE, 0.35f));
        body(SHAPE_LABELS[shape], bx + 5 * s, by + 4 * s, s, hov ? TEXT : TEXT_DIM);
        if (!hov) continue;
        GeneratedSpell g;
        u32 forge_cost = 0;
        if (sim_forge_preview(sim, (u32)shape, &g, &forge_cost)) {
            SpellDef gdef;
            generated_to_def(&g, &gdef);
            SpellStats gst = character_spell_stats_for_def(mods, &gdef);
            ui_tip_add(tip, TEXT, g.name);
            ui_tip_add(tip, TEXT_DIM, SHAPE_HELP[shape]);
            ui_tip_add(tip, TEXT_DIM, TextFormat("%s T%d  hit %d  every %.2fs", damage_type_name(gst.damage_type), (int)g.tier,
                                                 gst.hit_damage, (float)gst.cooldown_ticks / SIM_TICK_RATE));
            ui_tip_add(tip, UI_GOLD, TextFormat("click: forge for %u gold + %u essence", forge_cost,
                                                ps->spells_forged == 0 ? 2u : TUNE_FORGE_ESSENCE_COST));
            if (left) *cmd = (UiCommand){ CMD_FORGE_SPELL, (u8)shape };
        } else {
            ui_tip_add(tip, TEXT_BAD, "Needs an empty slot, gold and essence");
            ui_tip_add(tip, TEXT_DIM, "Kills drop essence by damage type");
        }
    }
}

static const char *shape_word(SpellShape shape)
{
    static const char *const W[SPELL_SHAPE_COUNT] = {
        "Bolt", "Cone", "Strike", "Minion", "Corpse burst", "Blink", "Nova", "Zone", "Beam", "Aura",
    };
    return (u32)shape < SPELL_SHAPE_COUNT ? W[shape] : "?";
}

/* The spellbook: every spell the mage can put into the shown slot. Known
 * spells are bright and click into the slot (slots trade places if it sits
 * in another one); unknown ones are dim, waiting for a spell page. */
static void spellbook(const UiArt *art, const SimState *sim, const ModifierList *mods, u32 spell_slot, int x, int y,
                      int s, Tooltip *tip, bool left, UiCommand *cmd)
{
    const PlayerState *ps = &sim->player;
    SpellId ids[SPELL_COUNT + SPELL_GENERATED_COUNT];
    u32 n = 0;
    for (u32 id = SPELL_NONE + 1; id < SPELL_COUNT; ++id) ids[n++] = (SpellId)id;
    for (u32 i = 0; i < SPELL_GENERATED_COUNT; ++i)
        if (ps->crafted_spells[i].present) ids[n++] = SPELL_GENERATED_ID(i);
    int cw = 110 * s, rh = 18 * s;
    for (u32 i = 0; i < n; ++i) {
        SpellId id = ids[i];
        bool known = sim_spell_known(sim, id);
        int bx = x + (int)(i % 2) * (cw + 4 * s), by = y + (int)(i / 2) * (rh + 2 * s);
        bool hov = ui_hovered(bx, by, cw, rh);
        u32 in_slot = PLAYER_SPELL_SLOTS;
        for (u32 k = 0; k < PLAYER_SPELL_SLOTS; ++k) if (ps->slot_spell[k] == (u16)id) in_slot = k;
        bool here = in_slot == spell_slot;
        ui_stretch(art, UI_ROW_HOVER, (Rectangle){ (float)bx, (float)by, (float)cw, (float)rh },
                   here ? ColorAlpha(SELECTED, 0.6f) : hov && known ? WHITE : ColorAlpha(WHITE, 0.25f));
        Color ink = !known ? ColorAlpha(TEXT_DIM, 0.6f) : here ? SELECTED : hov ? TEXT : TEXT_DIM;
        ui_stretch(art, ui_spell_icon_for_sim(sim, id), (Rectangle){ (float)bx + s, (float)by + 2 * s, 14.0f * s, 14.0f * s },
                   known ? WHITE : ColorAlpha((Color){ 60, 50, 70, 255 }, 0.9f));
        body(known ? sim_spell_name(sim, id) : "? ? ?", bx + 18 * s, by + 2 * s, s, ink);
        if (known && in_slot < PLAYER_SPELL_SLOTS)
            body(here ? "in this slot" : TextFormat("in slot %u", in_slot + 1), bx + 18 * s, by + 10 * s, s, TEXT_DIM);
        if (!hov) continue;
        if (!known) {
            ui_tip_add(tip, TEXT, "An unknown spell");
            ui_tip_add(tip, TEXT_DIM, "Spell pages teach it: elites and bosses carry one, trolls now and then");
            continue;
        }
        SpellDef def;
        spell_def_for_sim(sim, id, &def);
        SpellStats st = character_spell_stats_for_def(mods, &def);
        ui_tip_add(tip, TEXT, sim_spell_name(sim, id));
        if (def.text) ui_tip_add(tip, TEXT_DIM, def.text);
        ui_tip_add(tip, TEXT_DIM, TextFormat("%s, %s  hit %d  every %.2f s", shape_word(def.shape),
                                             damage_type_name(st.damage_type), st.hit_damage,
                                             (float)st.cooldown_ticks / SIM_TICK_RATE));
        if (here) continue;
        ui_tip_add(tip, UI_GOLD, in_slot < PLAYER_SPELL_SLOTS ? "click: swap the two slots, circles and all"
                                                              : "click: put it in this slot (the circle stays)");
        if (left) {
            *cmd = (UiCommand){ CMD_ALTAR_LEARN, (u8)id };
            panel.book = false;
            sound(ALTAR_SOUND_SPELL, 0);
        }
    }
}

UiCommand ui_altar_panel(const UiArt *art, const SimState *sim)
{
    UiCommand cmd = { CMD_NONE, 0 };
    Tooltip tip = { 0 };
    const PlayerState *ps = &sim->player;
    Vector2 mouse = GetMousePosition();
    bool left = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    bool released = IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
    bool right = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    int s = ui_scale();

    u32 spell_slot = ps->altar_spell < PLAYER_SPELL_SLOTS ? ps->altar_spell : 0;
    SpellId spell = (SpellId)ps->slot_spell[spell_slot];
    const SpellRune *circle = ps->spell_runes[spell_slot];
    u32 cost = spellcraft_rebuild_cost(ps->rebuilds[spell_slot]);
    bool debug = sim->debug_unlocks != 0;
    if (debug) cost = 0;
    bool afford = debug || ps->gold == UINT32_MAX || ps->gold >= cost;
    u32 open_rings = sim_open_rings(sim);

    ModifierList mods;
    character_modifiers(sim, &mods);
    SpellDef def;
    spell_def_for_sim(sim, spell, &def);
    SpellEffects eff;
    spellcraft_resolve_def(circle, &def, &eff);

    int pw = PANEL_W * s, ph = PANEL_H * s;
    Plate pl = panel_plate();
    int px = pl.x - 160 * s, py = pl.y - 34 * s;
    ui_npatch(art, UI_PANEL, 20, (Rectangle){ (float)px, (float)py, (float)pw, (float)ph });
    ui_blit(art, UI_PANEL_CREST, px + pw / 2 - 32 * s, py - 12 * s);

    notice_changes(&pl, spell_slot, circle, eff.rings_closed);

    if (panel.held >= 0 && (panel.held >= SPELLCRAFT_POUCH_SIZE || !ps->rune_pouch[panel.held].kind)) panel.held = -1;
    SpellRune held = { 0 };
    if (panel.held >= 0) { held = ps->rune_pouch[panel.held]; held.flipped = panel.held_flipped ? 1u : 0u; }

    /* turning the carried rune over */
    if (panel.held >= 0 && (right || IsKeyPressed(KEY_R) || GetMouseWheelMove() != 0.0f)) {
        panel.held_flipped = !panel.held_flipped;
        held.flipped = panel.held_flipped ? 1u : 0u;
        right = false;
        sound(ALTAR_SOUND_TURN, 0);
        panel.hint_slot = -1;   /* chime again if it fits the other way */
    }

    /* ------------------------------------------------ left: spells, pouch */
    int x = px + 12 * s, y = py + 10 * s, w = 140 * s;
    ui_heading(art, x, y, "Spells");
    body(ps->gold == UINT32_MAX ? "INF gold" : TextFormat("%u gold", ps->gold), x + 92 * s, y + 3 * s, s, UI_GOLD);
    y += 18 * s;
    for (u32 i = 0; i < PLAYER_SPELL_SLOTS; ++i) {
        SpellId id = (SpellId)ps->slot_spell[i];
        int rh = 19 * s;
        bool hov = ui_hovered(x, y, w, rh), sel = i == spell_slot;
        if (hov || sel) ui_stretch(art, UI_ROW_HOVER, (Rectangle){ (float)x - 2 * s, (float)y, (float)w + 4 * s, (float)rh },
                                   sel ? ColorAlpha(SELECTED, 0.8f) : WHITE);
        if (id != SPELL_NONE)
            ui_stretch(art, ui_spell_icon_for_sim(sim, id), (Rectangle){ (float)x + s, (float)y + 2 * s, 15.0f * s, 15.0f * s }, WHITE);
        body(id == SPELL_NONE ? "(empty slot)" : sim_spell_name(sim, id), x + 20 * s, y + 2 * s, s, sel ? SELECTED : id == SPELL_NONE ? TEXT_DIM : TEXT);
        u32 filled = 0;
        for (u32 r = 0; r < CIRCLE_SLOTS; ++r) filled += ps->spell_runes[i][r].kind != 0;
        body(TextFormat("%u/%u pieces", filled, CIRCLE_SLOTS), x + 20 * s, y + 10 * s, s, TEXT_DIM);
        if (hov) {
            ui_tip_add(&tip, TEXT, id == SPELL_NONE ? "empty slot" : sim_spell_name(sim, id));
            if (!debug) ui_tip_add(&tip, TEXT_DIM, TextFormat("rebuilt %u times, next change %u gold", ps->rebuilds[i],
                                                              spellcraft_rebuild_cost(ps->rebuilds[i])));
            if (left && !sel) { cmd = (UiCommand){ CMD_ALTAR_SPELL, (u8)i }; left = false; }
        }
        y += rh + s;
    }

    y += 6 * s;
    ui_heading(art, x, y, debug ? "Rune pouch (endless)" : "Rune pouch");
    y += 16 * s;
    int tile = 28 * s, gap = 3 * s, step = tile + gap;
    int hovered_pouch = -1;
    for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i) {
        const SpellRune *rune = &ps->rune_pouch[i];
        int tx = x + (i % 4) * step, ty = y + (i / 4) * step;
        bool hov = ui_hovered(tx, ty, tile, tile);
        bool carried = i == panel.held;
        ui_slot_tile(art, rune->kind ? ui_rarity_frame((Rarity)rune->rarity) : UI_SLOT_EMPTY, UI_SLOT_EMPTY, false, tx, ty,
                     hov && rune->kind);
        if (!rune->kind) continue;
        if (!carried) rune_mark(rune, (Vector2){ (float)tx + tile * 0.5f, (float)ty + tile * 0.5f }, 18.0f * s, 1.0f);
        else DrawRectangle(tx + 2 * s, ty + 2 * s, tile - 4 * s, tile - 4 * s, ColorAlpha(BLACK, 0.5f));
        if (!hov) continue;
        hovered_pouch = i;
        if (panel.held < 0) {
            rune_tip(&tip, rune);
            ui_tip_add(&tip, TEXT_DIM, "drag it onto the circle, or click to carry it");
            ui_tip_add(&tip, TEXT_DIM, "shift + right click: throw it away");
            if (right && shift) { cmd = (UiCommand){ CMD_DISCARD_SPELL_RUNE, (u8)i }; sound(ALTAR_SOUND_DISCARD, 0); }
        }
        if (left && panel.held < 0) {
            panel.held = i;
            panel.held_flipped = false;
            panel.dragging = true;
            panel.press_at = mouse;
            held = *rune;
            held.flipped = 0;
            left = false;
            sound(ALTAR_SOUND_LIFT, 0);
        }
    }
    y += 4 * step + 4 * s;
    if (debug) {
        /* debug runs: refill the pouch with any rune, fill or empty the circle */
        static const char *const RARITY_LABEL[3] = { "Green", "Blue", "Violet" };
        static const char *const PAGE_LABEL[DEBUG_POUCH_PAGES] = { "Runes", "Stones" };
        const char *labels[6] = {
            RARITY_LABEL[panel.dbg_rarity], PAGE_LABEL[panel.dbg_page], TextFormat("%u%%", DEBUG_POWER[panel.dbg_power]),
            "Fill", "Random", "Clear",
        };
        static const char *const HELP[6] = {
            "rarity of the pouch: blue has one star edge, violet two (fits anything)",
            "pouch page: sigils and group runes, or the bridge stones",
            "power of the pouch runes (100% = table values)",
            "fill every empty slot: the core's group first, then the rest",
            "fill every empty slot with random runes that fit",
            "take every piece out of this circle",
        };
        int bw = 44 * s, bh = 12 * s;
        for (int b = 0; b < 6; ++b) {
            int bx = x + (b % 3) * (bw + 3 * s), by = y + (b / 3) * (bh + 2 * s);
            bool hov = ui_hovered(bx, by, bw, bh);
            ui_stretch(art, UI_ROW_HOVER, (Rectangle){ (float)bx, (float)by, (float)bw, (float)bh },
                       hov ? WHITE : ColorAlpha(WHITE, b < 3 ? 0.55f : 0.35f));
            Color c = b == 0 ? ui_rarity_color((Rarity)panel.dbg_rarity) : hov ? TEXT : TEXT_DIM;
            body(labels[b], bx + 4 * s, by + 3 * s, s, c);
            if (!hov || panel.held >= 0) continue;
            ui_tip_add(&tip, TEXT, HELP[b]);
            if (!left || empty_spell_slot(ps, spell_slot, b)) continue;
            left = false;
            u32 pouch_param = 0;
            if (b == 0) panel.dbg_rarity = (panel.dbg_rarity + 1) % 3;
            if (b == 1) panel.dbg_page = (panel.dbg_page + 1) % DEBUG_POUCH_PAGES;
            if (b == 2) panel.dbg_power = (panel.dbg_power + 1) % DEBUG_POWER_STEPS;
            pouch_param = (u32)panel.dbg_rarity | (u32)panel.dbg_page << 2 | (u32)panel.dbg_power << 3;
            if (b < 3) cmd = (UiCommand){ CMD_DEBUG, cmd_debug_arg(DEBUG_OP_POUCH, pouch_param) };
            else if (b == 5) cmd = (UiCommand){ CMD_DEBUG, cmd_debug_arg(DEBUG_OP_CLEAR, 0) };
            else cmd = (UiCommand){ CMD_DEBUG, cmd_debug_arg(DEBUG_OP_FILL, (b == 4 ? 1u : 0u) | (u32)panel.dbg_rarity << 1
                                                                            | (u32)panel.dbg_power << 3) };
            sound(b < 3 ? ALTAR_SOUND_LIFT : ALTAR_SOUND_RETURN, 0);
        }
    } else {
        body("Drag or click a rune to carry it.", x, y, s, TEXT_DIM);
        body("Right click: turn it over.", x, y + 9 * s, s, TEXT_DIM);
        body("Right click a fitted piece: take it out.", x, y + 18 * s, s, TEXT_DIM);
    }

    /* ----------------------------------------------------- middle: circle */
    CircleView view = { circle, &def, open_rings, { false }, held, -1, { FIT_OK, 0, 0, 0 }, false };
    circle_powered(circle, &def, view.powered);
    bool empty_spell = spell == SPELL_NONE;
    int hover_slot = empty_spell || panel.book ? -1 : slot_at(&pl, mouse);
    view.hover_slot = hover_slot;
    if (hover_slot >= 0 && held.kind) {
        view.hover_fit = circle_check_place(circle, &def, open_rings, (u32)hover_slot, held);
        SpellRune other = held;
        other.flipped = !held.flipped;
        view.hover_fits_flipped = circle_check_place(circle, &def, open_rings, (u32)hover_slot, other).fit == FIT_OK;
    }
    /* a soft glass note when the carried rune comes over a ring it fits */
    if (!held.kind || hover_slot < 0) panel.hint_slot = -1;
    else if (hover_slot != panel.hint_slot) {
        panel.hint_slot = hover_slot;
        if (view.hover_fit.fit == FIT_OK) sound(ALTAR_SOUND_FIT_HINT, 0);
        else if (view.hover_fits_flipped) sound(ALTAR_SOUND_FIT_HINT, 1);
    }

    bool book = panel.book || empty_spell;
    ui_heading(art, pl.x, py + 10 * s, book ? "Spellbook" : TextFormat("Circle of %s", sim_spell_name(sim, spell)));
    {   /* the spellbook button, at the end of the heading */
        int bw = 46 * s, bh = 12 * s, bx = pl.x + 178 * s, by = py + 10 * s;
        bool hov = ui_hovered(bx, by, bw, bh);
        if (!empty_spell) {
            ui_stretch(art, UI_ROW_HOVER, (Rectangle){ (float)bx, (float)by, (float)bw, (float)bh },
                       hov || panel.book ? WHITE : ColorAlpha(WHITE, 0.45f));
            body(panel.book ? "Circle" : "Spells", bx + 8 * s, by + 3 * s, s, hov ? TEXT : UI_GOLD);
            if (hov) {
                ui_tip_add(&tip, TEXT, panel.book ? "Back to the circle" : "Spellbook");
                if (!panel.book) ui_tip_add(&tip, TEXT_DIM, "choose which spell this slot holds");
                if (left && panel.held < 0) { panel.book = !panel.book; left = false; sound(ALTAR_SOUND_SPELL, 0); }
            }
        }
    }
    if (book) {
        DrawCircleV(plate_point(&pl, 0, 0), 110.0f * s, ColorAlpha(BLACK, 0.35f));
        int bx = pl.x + 4 * s, by = pl.y + 14 * s;
        if (empty_spell) {
            forge_buttons(art, sim, &mods, pl.x + 30 * s, pl.y + 10 * s, s, &tip, left, &cmd);
            by = pl.y + 100 * s;
            body("or take a spell you know:", bx, by - 12 * s, s, TEXT_DIM);
        } else {
            body("Choose the spell this slot holds:", bx, by - 12 * s, s, TEXT_DIM);
        }
        spellbook(art, sim, &mods, spell_slot, bx, by, s, &tip, left, &cmd);
    } else {
        draw_circle(art, &pl, &view, eff.rings_closed);
    }

    /* drop, place, take out */
    bool drop_now = panel.held >= 0 && ((released && panel.dragging && Vector2Distance(mouse, panel.press_at) > 6.0f * s) ||
                                        (left && !panel.dragging));
    if (released) panel.dragging = false;
    if (drop_now) {
        if (hover_slot >= 0) {
            if (view.hover_fit.fit != FIT_OK) {
                char why[96];
                reason(why, sizeof why, view.hover_fit);
                say(view.hover_fits_flipped ? "it fits turned over: right click or R" : why, view.hover_fits_flipped ? TEXT_WARN : TEXT_BAD);
                fx_spawn(FX_FIZZLE, mouse.x, mouse.y, WHITE);
                sound(ALTAR_SOUND_REFUSE, 0);
            } else if (!afford) {
                say(TextFormat("not enough gold: %u needed", cost), TEXT_BAD);
                fx_spawn(FX_FIZZLE, mouse.x, mouse.y, WHITE);
                sound(ALTAR_SOUND_REFUSE, 0);
            } else {
                cmd = (UiCommand){ held.flipped ? CMD_ALTAR_INSCRIBE_FLIPPED : CMD_ALTAR_INSCRIBE,
                                   cmd_inscribe_arg((u32)hover_slot, (u32)panel.held) };
                panel.message[0] = 0;
                panel.held = -1;
            }
        } else if (hovered_pouch < 0 || hovered_pouch != panel.held) {
            panel.held = -1;   /* dropped beside the circle: back into the pouch */
            sound(ALTAR_SOUND_RETURN, 0);
        }
    }
    if (!empty_spell && panel.held < 0 && hover_slot >= 0) {
        const SpellRune *r = &circle[hover_slot];
        u32 ring = circle_ring_of((u32)hover_slot);
        if (r->kind) {
            rune_tip(&tip, r);
            if (!view.powered[hover_slot]) ui_tip_add(&tip, TEXT_BAD, "no power reaches it: its edges do not meet");
            if (circle_resonant(circle, (u32)hover_slot)) ui_tip_add(&tip, TEXT_GOOD, "resonant: rests on its own group, 125%");
            CircleCheck out = circle_check_remove(circle, (u32)hover_slot);
            if (out.fit != FIT_OK) ui_tip_add(&tip, TEXT_DIM, circle_fit_text(out.fit));
            else {
                ui_tip_add(&tip, afford ? TEXT_DIM : TEXT_BAD, debug ? "right click: take it out"
                                                              : TextFormat("right click: take it out (%u gold)", cost));
                if (right && afford) cmd = (UiCommand){ CMD_ALTAR_REMOVE, (u8)hover_slot };
            }
        } else if (hover_slot == CIRCLE_CORE) {
            ui_tip_add(&tip, TEXT, "The core");
            ui_tip_add(&tip, TEXT_DIM, TextFormat("%s by nature: a sigil changes its element and ports",
                                                   damage_type_name(def.damage_type)));
        } else {
            ui_tip_add(&tip, TEXT, TextFormat("%s, empty", RING_NAMES[ring]));
            if (ring >= open_rings)
                ui_tip_add(&tip, TEXT_DIM, TextFormat("opens at %u years lived", ring == CIRCLE_RING_MIDDLE ? 6u : 15u));
            else ui_tip_add(&tip, TEXT_DIM, "match the edges shown below it");
        }
    }

    /* under the circle: the rings, then the last word on a fit */
    int sy = pl.y + PLATE * s + 4 * s;
    for (u32 ring = CIRCLE_RING_INNER; ring < CIRCLE_RING_COUNT; ++ring) {
        u32 first = circle_ring_first(ring), n = circle_ring_size(ring), filled = 0;
        for (u32 i = 0; i < n; ++i) filled += circle[first + i].kind != 0;
        int rx = pl.x + (int)(ring - 1) * 76 * s;
        Color c = ring >= open_rings ? TEXT_DIM : (eff.rings_closed & CIRCLE_RING_BIT(ring)) ? TEXT_GOOD : TEXT;
        body(ring >= open_rings ? TextFormat("%s: locked", RING_NAMES[ring]) : TextFormat("%s %u/%u%s", RING_NAMES[ring], filled, n,
             (eff.rings_closed & CIRCLE_RING_BIT(ring)) ? " closed" : ""), rx, sy, s, c);
    }
    sy += 10 * s;
    if (held.kind && hover_slot >= 0 && !empty_spell) {
        char why[96];
        reason(why, sizeof why, view.hover_fit);
        bool ok = view.hover_fit.fit == FIT_OK;
        body(ok ? (debug ? "fits: release to set it" : TextFormat("fits: release to set it for %u gold", cost))
                : view.hover_fits_flipped ? "fits turned over: right click, wheel or R" : why,
             pl.x, sy, s, ok ? TEXT_GOOD : view.hover_fits_flipped ? TEXT_WARN : TEXT_BAD);
    } else if (panel.message[0] && now() - panel.message_at < 4.0f) {
        body(panel.message, pl.x, sy, s, panel.message_color);
    } else if (debug) {
        body("debug run: changes are free, the pouch never runs out", pl.x, sy, s, TEXT_WARN);
    } else {
        body(TextFormat("next change: %u gold", cost), pl.x, sy, s, afford ? UI_GOLD : TEXT_BAD);
    }

    /* ------------------------------------------------ right: the mirror */
    int rx = px + 396 * s, ry = py + 10 * s;
    ui_heading(art, rx, ry, "Scrying mirror");
    ry += 16 * s;

    /* the preview shows the circle as it would be with the carried rune */
    SpellRune trial[CIRCLE_SLOTS];
    memcpy(trial, circle, sizeof trial);
    bool trying = held.kind && hover_slot >= 0 && !empty_spell;
    bool holds = true;
    if (trying) {
        holds = view.hover_fit.fit == FIT_OK;
        if (holds) trial[hover_slot] = held;
    }
    SpellEffects trial_eff;
    spellcraft_resolve_def(trial, &def, &trial_eff);
    SpellStats now_st = character_crafted_stats_for_def(&mods, &def, &eff);
    SpellStats st = character_crafted_stats_for_def(&mods, &def, &trial_eff);

    SpellPreview preview = {
        .shape = def.shape, .element = st.damage_type, .eff = trial_eff, .hit_damage = st.hit_damage,
        .strike_delay = (float)def.delay_ticks / SIM_TICK_RATE, .zone_kind = def.zone_kind, .valid = holds, .empty = empty_spell,
    };
    spell_preview_draw(art, rx, ry, s, &preview, now());
    ry += SPELL_PREVIEW_H * s + 4 * s;

    if (!empty_spell) {
        if (trying) body(holds ? "with this rune the circle holds" : "with this rune the circle breaks", rx, ry, s, holds ? TEXT_GOOD : TEXT_BAD);
        else body("the circle holds: every piece has power", rx, ry, s, TEXT_GOOD);
        ry += 10 * s;
        float dps = fx_to_float(st.average_dps), dps0 = fx_to_float(now_st.average_dps);
        body(TextFormat("%s  hit %d  every %.2f s", damage_type_name(st.damage_type), st.hit_damage,
                        (float)st.cooldown_ticks / SIM_TICK_RATE), rx, ry, s, TEXT);
        Color dc = dps > dps0 + 0.05f ? TEXT_GOOD : dps < dps0 - 0.05f ? TEXT_BAD : TEXT;
        const char *rate = trying && holds && fabsf(dps - dps0) > 0.05f ? TextFormat("%.1f dps (%+.1f)", dps, dps - dps0) : TextFormat("%.1f dps", dps);
        body(rate, rx + 206 * s - ui_label_width(rate, FONT_PX * s), ry, s, dc);
        ry += 10 * s;
        /* two columns; a line too long for its column is set smaller, the
         * last cell says how many more there are (all of them on hover) */
        char lines[24][UI_TOOLTIP_LINE_LEN];
        int n = describe(&trial_eff, lines, 24);
        const int cells = 18, col_w = 102 * s;
        int shown = n <= cells ? n : cells - 1;
        for (int i = 0; i < shown; ++i) body_fit(lines[i], rx + (i % 2) * 104 * s, ry + (i / 2) * 9 * s, s, col_w, TEXT);
        if (shown < n) {
            int mx = rx + (shown % 2) * 104 * s, my = ry + (shown / 2) * 9 * s;
            body_fit(TextFormat("+%d more (hover)", n - shown), mx, my, s, col_w, TEXT_WARN);
            if (ui_hovered(mx, my, col_w, 9 * s))
                for (int i = shown; i < n; ++i) ui_tip_add(&tip, TEXT, lines[i]);
        }
        ry += ((PG_MIN(n, cells) + 1) / 2) * 9 * s + 2 * s;
        for (int g = 0; g < GROUP_COUNT; ++g) {
            u32 c = trial_eff.group_count[g];
            if (c < SPELLCRAFT_BONUS_AT) continue;
            const SpellRuneGroupDef *gd = spell_rune_group_def((SpellRuneGroup)g);
            body(TextFormat("%s %u/%u: %s", gd->name, c, gd->milestone_at, c >= gd->milestone_at ? gd->milestone_text : gd->bonus_text),
                 rx, ry, s, ui_spell_rune_group_color((SpellRuneGroup)g));
            ry += 9 * s;
        }
    }

    /* the carried rune follows the cursor, with its edges */
    if (panel.held >= 0) {
        Vector2 c = { mouse.x + 10.0f * s, mouse.y + 10.0f * s };
        DrawCircleV(c, 11.0f * s, ColorAlpha((Color){ 20, 18, 24, 255 }, 0.85f));
        DrawCircleLinesV(c, 11.0f * s, ui_rarity_color((Rarity)held.rarity));
        rune_mark(&held, c, 14.0f * s, 1.0f);
        u8 in[2], out[2];
        circle_piece_edges(&held, in, out);
        draw_edge(art, s, in[0], (Vector2){ c.x - 7.0f * s, c.y + 14.0f * s }, WHITE);
        draw_edge(art, s, in[1], (Vector2){ c.x + 7.0f * s, c.y + 14.0f * s }, WHITE);
        if (out[0] || out[1]) {
            draw_edge(art, s, out[0], (Vector2){ c.x - 7.0f * s, c.y - 14.0f * s }, ColorAlpha(WHITE, 0.7f));
            draw_edge(art, s, out[1], (Vector2){ c.x + 7.0f * s, c.y - 14.0f * s }, ColorAlpha(WHITE, 0.7f));
        }
        if (held.flipped) ui_label("turned", (int)c.x + 13 * s, (int)c.y - 3 * s, 6 * s, TEXT_WARN);
    } else {
        ui_tip_draw(art, &tip);
    }
    return cmd;
}
