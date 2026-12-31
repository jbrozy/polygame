#include "grimoire.h"
#include "ui.h"
#include "../render/decor.h"
#include "../world/sites.h"
#include "../sim/elites.h"
#include "../sim/relics.h"

#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ look */

static const Color TEXT_LIGHT = { 226, 214, 186, 255 };
static const Color TEXT_DIM   = { 150, 140, 122, 255 };
static const Color TEXT_GLOW  = { 132, 230, 140, 255 };
static const Color TEXT_OFF   = { 100, 94, 88, 255 };
static const Color INK_DARK   = { 18, 14, 20, 230 };
static const Color BAR_BACK   = { 40, 30, 44, 255 };
static const Color BAR_FILL   = { 110, 220, 120, 255 };
static const Color VARIANT[CORRUPTION_COUNT] = {
    { 200, 190, 160, 255 },   /* the plain forest */
    { 140, 230, 90, 255 },    /* blight */
    { 190, 110, 240, 255 },   /* hex */
};

/* The book is laid out on the menus' 640x360 art canvas. */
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
static bool over(Canvas c, int x, int y, int w, int h)
{
    return CheckCollisionPointRec(GetMousePosition(), arect(c, x, y, w, h));
}

/* Text cut to fit 'w' art pixels, with ".." when it had to be cut. */
static void text_fit(const UiArt *art, Canvas c, const char *t, int x, int y, int w, Color col)
{
    char buf[96];
    snprintf(buf, sizeof buf, "%s", t);
    int len = (int)strlen(buf);
    while (len > 2 && ui_text_width(art, buf, 1) > w * c.s) {
        buf[--len] = 0;
        buf[len - 1] = '.';
        buf[len - 2] = '.';
    }
    ui_text(art, buf, ax(c, x), ay(c, y), 1, col);
}

static void bar(Canvas c, int x, int y, int w, int h, GrimoireProgress p)
{
    DrawRectangleRec(arect(c, x, y, w, h), BAR_BACK);
    int fill = p.total > 0 ? w * p.done / p.total : 0;
    if (fill > 0) DrawRectangleRec(arect(c, x, y, fill, h), BAR_FILL);
}

/* --------------------------------------------------------------- entries */

typedef enum IconKind { ICON_NONE, ICON_TEX, ICON_RUNE, ICON_GLYPH } IconKind;

typedef struct Entry {
    char  name[40];
    char  line[64];      /* found: its record; not found: the hint */
    bool  known;
    u8    pips, pips_max;   /* partial progress: variants, bonus and milestone */
    u8    icon_kind;     /* IconKind */
    int   icon;          /* UiTex, SpellRuneKind, or the glyph's letter */
    Color tint;
    u8    pip_colors;    /* 1: pips are corruption-coloured (bestiary) */
    u8    pip_mask;      /* which pips are lit, when pip_colors */
    u8    pip_lands;     /* which pips exist, when pip_colors */
} Entry;

#define MAX_ENTRIES 48

/* One chapter's entries, and the tooltip of entry 'tip_index' (-1: none). */
typedef struct Page {
    Entry   e[MAX_ENTRIES];
    int     count;
    int     tip_index;
    Tooltip tip;
} Page;

static Entry *add(Page *p)
{
    if (p->count >= MAX_ENTRIES) return NULL;
    Entry *e = &p->e[p->count++];
    memset(e, 0, sizeof *e);
    return e;
}

static bool want_tip(const Page *p) { return p->tip_index == p->count - 1; }
static void tip(Page *p, Color c, const char *text) { ui_tip_add(&p->tip, c, text); }

static int bit_count(u32 bits)
{
    int n = 0;
    while (bits) { bits &= bits - 1; ++n; }
    return n;
}

static bool has_bit(u32 bits, u32 index) { return index < 32 && (bits & (1u << index)) != 0; }

/* ------------------------------------------------------------- chapters */

static void chapter_spells(Page *p, const LegacyBook *b)
{
    for (u32 id = SPELL_NONE + 1; id < SPELL_COUNT; ++id) {
        const SpellDef *d = spell_def((SpellId)id);
        Entry *e = add(p);
        if (!e) return;
        e->known = has_bit(b->spells, id) || (SPELL_KNOWN_START & SPELL_KNOWN_BIT(id));
        snprintf(e->name, sizeof e->name, "%s", d->name);
        snprintf(e->line, sizeof e->line, "%s", e->known ? damage_type_name(d->damage_type)
                                                         : "Taught by a spell page");
        e->icon_kind = ICON_TEX;
        e->icon = (int)ui_spell_icon((SpellId)id);
        if (want_tip(p)) {
            tip(p, TEXT_LIGHT, e->known ? d->name : "Unknown spell");
            if (e->known) tip(p, TEXT_DIM, d->text);
            tip(p, TEXT_DIM, "Elites and bosses always carry a spell page;");
            tip(p, TEXT_DIM, "trolls now and then.");
        }
    }
    static const char *const SHAPES[SPELL_SHAPE_FORGE_COUNT] = { "Bolt", "Cone", "Strike", "Minion", "Corpse Burst" };
    for (u32 shape = 0; shape < SPELL_SHAPE_FORGE_COUNT; ++shape) {
        Entry *e = add(p);
        if (!e) return;
        e->known = has_bit(b->forged_shapes, shape);
        snprintf(e->name, sizeof e->name, "Forged %s", SHAPES[shape]);
        snprintf(e->line, sizeof e->line, "%s", e->known ? "forged at an altar" : "Forge this shape at an altar");
        e->icon_kind = ICON_TEX;
        e->icon = UI_ICON_FORGED;
        if (want_tip(p)) {
            tip(p, TEXT_LIGHT, e->name);
            tip(p, TEXT_DIM, "Spell forging turns monster essence into a new spell.");
            int elements = bit_count(b->forged_elements);
            tip(p, TEXT_DIM, TextFormat("Elements forged so far: %d", elements));
        }
    }
}

static const char *const RUNE_TYPES[] = { "element", "form", "trigger", "bridge" };

static void chapter_runes(Page *p, const LegacyBook *b)
{
    for (u32 kind = SRUNE_NONE + 1; kind < SRUNE_KIND_COUNT; ++kind) {
        const SpellRuneDef *d = spell_rune_def((SpellRuneKind)kind);
        const char *group = d->group < GROUP_COUNT ? spell_rune_group_def((SpellRuneGroup)d->group)->name : "Bridge";
        const char *type = d->type < 4 ? RUNE_TYPES[d->type] : "rune";
        Entry *e = add(p);
        if (!e) return;
        e->known = has_bit(b->spell_runes, kind - 1u);
        snprintf(e->name, sizeof e->name, "%s", e->known ? d->name : "???");
        /* the shape and colour show even unfound: a clue what to hunt for */
        if (e->known)                   snprintf(e->line, sizeof e->line, "%s %s", group, type);
        else if (d->group >= GROUP_COUNT) snprintf(e->line, sizeof e->line, "A bridge stone, still unfound");
        else snprintf(e->line, sizeof e->line, "%s %s %s, still unfound", strchr("AEIOU", group[0]) ? "An" : "A", group, type);
        e->icon_kind = ICON_RUNE;
        e->icon = (int)kind;
        if (want_tip(p)) {
            tip(p, TEXT_LIGHT, e->known ? d->name : "Unknown rune");
            tip(p, d->group < GROUP_COUNT ? ui_spell_rune_group_color((SpellRuneGroup)d->group) : TEXT_DIM,
                d->group < GROUP_COUNT ? TextFormat("%s %s", group, type) : "Bridge stone");
            if (e->known) {
                char text[UI_TOOLTIP_LINE_LEN];
                snprintf(text, sizeof text, d->text, (int)d->value);
                tip(p, TEXT_DIM, text);
            } else {
                tip(p, TEXT_DIM, "Spell runes fall from monsters, more often");
                tip(p, TEXT_DIM, "from elites, bosses and corrupted land.");
            }
        }
    }
}

static void chapter_relics(Page *p, const LegacyBook *b)
{
    for (u32 id = RELIC_NONE + 1; id < RELIC_COUNT && id < 32; ++id) {
        const RelicDef *d = relic_def((RelicId)id);
        const char *slot = item_slot_name((ItemSlot)d->slot);
        Entry *e = add(p);
        if (!e) return;
        e->known = (b->relics & (1u << id)) != 0;
        snprintf(e->name, sizeof e->name, "%s", e->known ? d->name : "???");
        snprintf(e->line, sizeof e->line, e->known ? "%s relic" : "A violet %s may carry it", slot);
        e->icon_kind = ICON_TEX;
        e->icon = (int)(UI_ITEM_STAFF + d->slot);
        if (want_tip(p)) {
            tip(p, e->known ? ui_rarity_color(RARITY_VIOLET) : TEXT_LIGHT, e->known ? d->name : "Unknown relic");
            tip(p, TEXT_DIM, TextFormat("%s relic", slot));
            if (e->known) {
                tip(p, TEXT_LIGHT, d->rule);
                tip(p, TEXT_DIM, d->lore);
            } else {
                tip(p, TEXT_DIM, "Relics ride on violet items; later world stages");
                tip(p, TEXT_DIM, "make them more common.");
            }
        }
    }
}

/* The pair of base spells that makes a weave, for its hint. */
static bool weave_pair(SpellWeave w, SpellId *first, SpellId *second)
{
    for (u32 a = SPELL_NONE + 1; a < SPELL_COUNT; ++a)
        for (u32 c = SPELL_NONE + 1; c < SPELL_COUNT; ++c)
            if (a != c && spell_weave_between((SpellId)a, (SpellId)c) == w) {
                *first = (SpellId)a;
                *second = (SpellId)c;
                return true;
            }
    return false;
}

static void chapter_synergies(Page *p, const LegacyBook *b)
{
    for (u32 g = 0; g < GROUP_COUNT; ++g) {
        const SpellRuneGroupDef *d = spell_rune_group_def((SpellRuneGroup)g);
        bool bonus = has_bit(b->synergies, 2u * g), milestone = has_bit(b->synergies, 2u * g + 1u);
        Entry *e = add(p);
        if (!e) return;
        e->known = bonus;
        e->pips = (u8)(bonus + milestone);
        e->pips_max = 2;
        snprintf(e->name, sizeof e->name, "%s synergy", d->name);
        snprintf(e->line, sizeof e->line, "%s", milestone ? "bonus and milestone" : bonus ? "bonus - milestone at 3"
                                                : TextFormat("Two %s runes in one spell", d->name));
        e->icon_kind = ICON_GLYPH;
        e->icon = d->name[0];
        e->tint = ui_spell_rune_group_color((SpellRuneGroup)g);
        if (want_tip(p)) {
            tip(p, e->tint, e->name);
            tip(p, bonus ? TEXT_LIGHT : TEXT_OFF, TextFormat("%d runes: %s", SPELLCRAFT_BONUS_AT, bonus ? d->bonus_text : "???"));
            tip(p, milestone ? TEXT_LIGHT : TEXT_OFF, TextFormat("%d runes: %s", d->milestone_at, milestone ? d->milestone_text : "???"));
            tip(p, TEXT_DIM, "Fit the runes into one spell's circle at an altar.");
        }
    }
    for (u32 w = SPELL_WEAVE_NONE + 1; w < SPELL_WEAVE_COUNT; ++w) {
        Entry *e = add(p);
        if (!e) return;
        e->known = has_bit(b->weaves, w - 1u);
        snprintf(e->name, sizeof e->name, "%s", e->known ? spell_weave_name((SpellWeave)w) : "??? weave");
        SpellId first, second;
        bool pair = w != SPELL_WEAVE_FLOW && weave_pair((SpellWeave)w, &first, &second);
        if (pair) snprintf(e->line, sizeof e->line, "%s, then %s", spell_def(first)->name, spell_def(second)->name);
        else      snprintf(e->line, sizeof e->line, "Any two different spells");
        if (!e->known && pair && !(has_bit(b->spells, first) && has_bit(b->spells, second)))
            snprintf(e->line, sizeof e->line, "Needs two spells you may not know");
        e->icon_kind = ICON_GLYPH;
        e->icon = 'W';
        e->tint = (Color){ 230, 200, 120, 255 };
        if (want_tip(p)) {
            tip(p, TEXT_LIGHT, e->known ? spell_weave_name((SpellWeave)w) : "Unknown weave");
            tip(p, TEXT_DIM, pair ? TextFormat("Cast %s, then %s quickly.", spell_def(first)->name, spell_def(second)->name)
                                  : "Cast two different spells in quick succession.");
            tip(p, TEXT_DIM, TextFormat("Longest weave chain: %u", (unsigned)b->highest_weave_chain));
        }
    }
}

/* Which lands a monster can be born in: the pips of its entry. */
static u8 mob_lands(const MobDef *d)
{
    u8 lands = 0;
    for (u32 c = 0; c < CORRUPTION_COUNT; ++c)
        if (d->spawn_weight[c]) lands |= (u8)(1u << c);
    return lands ? lands : 1u;   /* guardians and bosses: the land they keep */
}

static void mob_tip(Page *p, const LegacyBook *b, MobKind kind, bool known)
{
    const MobDef *d = mob_def(kind);
    tip(p, TEXT_LIGHT, known ? d->name : "Unknown creature");
    if (!known) return;
    tip(p, TEXT_DIM, TextFormat("Health %d   Blow %d %s", (int)d->health, (int)d->damage, damage_type_name(d->damage_type)));
    char res[UI_TOOLTIP_LINE_LEN] = "Resists:";
    bool any = false;
    for (u32 t = 0; t < DAMAGE_TYPE_COUNT; ++t) {
        if (!d->resist[t]) continue;
        size_t n = strlen(res);
        snprintf(res + n, sizeof res - n, " %s %+d%%", damage_type_name((DamageType)t), (int)d->resist[t]);
        any = true;
    }
    tip(p, TEXT_DIM, any ? res : "Resists: nothing");
    if (kind < BOOK_MAX_MOBS) tip(p, TEXT_LIGHT, TextFormat("Slain in all runs: %u", b->mob_kills[kind]));
    if (has_bit(b->genes, (u32)kind - 1u)) tip(p, TEXT_GLOW, "Trait studied: forged spells can inherit it.");
    u8 lands = mob_lands(d);
    u8 seen = kind < BOOK_MAX_MOBS ? b->mob_variants[kind] & lands : 0;
    if (!seen) seen = lands & (u8)-lands;   /* known from a kill alone: its usual land */
    for (u32 c = 0; c < CORRUPTION_COUNT && bit_count(lands) > 1; ++c) {
        if (!(lands & (1u << c))) continue;
        const char *prefix = c == CORRUPTION_NONE ? "Plain" : corruption_def((Corruption)c)->prefix;
        tip(p, seen & (1u << c) ? VARIANT[c] : TEXT_OFF, TextFormat("%s %s", prefix, seen & (1u << c) ? "- seen" : "- not seen yet"));
    }
}

static const char *mob_hint(const MobDef *d)
{
    if (d->guardian) return "Keeps watch at a crypt";
    if (d == mob_def(MOB_STILLWALKER)) return "Follows whoever lingers in the black woods, but never while looked at";
    if (d->min_years_lived > 0) return TextFormat("Roams from age %d on", 16 + (int)d->min_years_lived);
    if (!d->spawn_weight[CORRUPTION_NONE] && d->spawn_weight[CORRUPTION_BLIGHT]) return "Lives in the blight";
    if (!d->spawn_weight[CORRUPTION_NONE] && d->spawn_weight[CORRUPTION_HEX]) return "Lives in hexed land";
    return "Roams the forest";
}

static void chapter_bestiary(Page *p, const LegacyBook *b)
{
    for (u32 kind = MOB_NONE + 1; kind < MOB_KIND_COUNT && kind < BOOK_MAX_MOBS; ++kind) {
        const MobDef *d = mob_def((MobKind)kind);
        if (d->boss || kind == MOB_SKELETON) continue;   /* bosses have their chapter; skeletons are yours */
        Entry *e = add(p);
        if (!e) return;
        e->known = has_bit(b->mobs_seen, kind - 1u);
        e->pip_colors = 1;
        e->pip_lands = mob_lands(d);
        e->pip_mask = b->mob_variants[kind] & e->pip_lands;
        e->pips = (u8)bit_count(e->pip_mask);
        e->pips_max = (u8)bit_count(e->pip_lands);
        if (e->known && e->pips == 0) e->pips = 1, e->pip_mask = e->pip_lands & (u8)-e->pip_lands;  /* killed unseen */
        snprintf(e->name, sizeof e->name, "%s", e->known ? d->name : "???");
        if (e->known) snprintf(e->line, sizeof e->line, "Slain %u%s", b->mob_kills[kind],
                               has_bit(b->genes, kind - 1u) ? " - trait studied" : "");
        else          snprintf(e->line, sizeof e->line, "%s", mob_hint(d));
        e->icon_kind = ICON_GLYPH;
        e->icon = e->known ? d->name[0] : '?';
        e->tint = VARIANT[CORRUPTION_NONE];
        if (want_tip(p)) {
            mob_tip(p, b, (MobKind)kind, e->known);
            if (!e->known) tip(p, TEXT_DIM, mob_hint(d));
        }
    }
}

/* Elites (sim/elites.c): the two ranks and every modifier the mage has met. */
static const char *const AFFIX_TEXT[ELITE_AFFIX_COUNT] = {
    [ELITE_AFFIX_SHIELDED] = "A ward soaks hits first and comes back when left alone.",
    [ELITE_AFFIX_BLINKING] = "Tears through the dark to land beside its prey.",
    [ELITE_AFFIX_VAMPIRIC] = "Heals for part of every blow it lands.",
    [ELITE_AFFIX_VOLATILE] = "Bursts a moment after it dies: step away.",
    [ELITE_AFFIX_HASTED]   = "Runs faster, winds up and recovers sooner.",
    [ELITE_AFFIX_STALWART] = "Cannot be frozen or staggered, barely chilled.",
    [ELITE_AFFIX_WARDED]   = "Resists every damage type: penetration matters.",
    [ELITE_AFFIX_MENDING]  = "Pulses healing into the monsters around it.",
};

static void chapter_elites(Page *p, const LegacyBook *b)
{
    static const char *const RANK_TEXT[ELITE_RANK_COUNT] = {
        [ELITE_CHAMPION] = "A whole pack shares one or two modifiers.",
        [ELITE_RARE]     = "A single leader with two to four modifiers.",
    };
    for (u32 r = ELITE_NONE + 1; r < ELITE_RANK_COUNT; ++r) {
        Entry *e = add(p);
        if (!e) return;
        e->known = (b->elite_ranks & (1u << r)) != 0;
        snprintf(e->name, sizeof e->name, "%s", e->known ? elite_rank_name((EliteRank)r) : "??? elite");
        snprintf(e->line, sizeof e->line, "%s", e->known ? (r == ELITE_RARE ? "gold plate" : "blue plate")
                                                         : r == ELITE_RARE ? "Hunting grounds have a leader" : "Some packs come out marked");
        e->icon_kind = ICON_GLYPH;
        e->icon = e->known ? elite_rank_name((EliteRank)r)[0] : '?';
        e->tint = r == ELITE_RARE ? (Color){ 240, 200, 90, 255 } : (Color){ 120, 170, 255, 255 };
        if (want_tip(p)) {
            tip(p, e->tint, e->known ? elite_rank_name((EliteRank)r) : "Unknown elite rank");
            if (RANK_TEXT[r]) tip(p, TEXT_DIM, RANK_TEXT[r]);
        }
    }
    for (u32 a = 0; a < ELITE_AFFIX_COUNT; ++a) {
        const EliteAffixDef *d = elite_affix_def((EliteAffix)a);
        Entry *e = add(p);
        if (!e) return;
        e->known = (b->elite_affixes & (1u << a)) != 0;
        snprintf(e->name, sizeof e->name, "%s", e->known ? d->name : "??? modifier");
        if (e->known) snprintf(e->line, sizeof e->line, "elite modifier");
        else if (d->min_threat) snprintf(e->line, sizeof e->line, "Rolls at threat %u+", (unsigned)d->min_threat);
        else snprintf(e->line, sizeof e->line, "Any elite may carry it");
        e->icon_kind = ICON_GLYPH;
        e->icon = e->known ? d->name[0] : '?';
        e->tint = (Color){ d->r, d->g, d->b, 255 };
        if (want_tip(p)) {
            tip(p, e->known ? e->tint : TEXT_LIGHT, e->known ? d->name : "Unknown modifier");
            if (e->known && AFFIX_TEXT[a]) tip(p, TEXT_DIM, AFFIX_TEXT[a]);
            tip(p, TEXT_DIM, TextFormat("Threat = years lived + %u per world stage.", ELITE_THREAT_PER_STAGE));
            if (!e->known) tip(p, TEXT_DIM, TextFormat("First rolls at threat %u.", (unsigned)d->min_threat));
        }
    }
}

static const char *boss_hint(MobKind kind)
{
    switch (kind) {
    case MOB_CRYPT_LORD:  return "Waits at the bottom of a crypt";
    case MOB_HOLLOW_KING: return "Hold three sigils, then descend";
    case MOB_WATER_SNAKE: return "Lurks in the border rivers";
    default:              return "A greater foe waits out there";
    }
}

/* What it can do, two moves to a line. */
static void boss_moves_tip(Page *p, MobKind boss)
{
    const char *held = NULL;
    for (int k = BOSS_MOVE_PHASE + 1; k < BOSS_MOVE_COUNT; ++k) {
        const BossMoveDef *d = boss_move_def((BossMove)k);
        if (d->boss != boss) continue;
        if (!held) { held = d->name; continue; }
        tip(p, TEXT_LIGHT, TextFormat("%s, %s", held, d->name));
        held = NULL;
    }
    if (held) tip(p, TEXT_LIGHT, held);
}

static void chapter_bosses(Page *p, const LegacyBook *b)
{
    for (u32 kind = MOB_NONE + 1; kind < MOB_KIND_COUNT && kind < BOOK_MAX_MOBS; ++kind) {
        const MobDef *d = mob_def((MobKind)kind);
        if (!d->boss) continue;
        Entry *e = add(p);
        if (!e) return;
        u32 kills = b->mob_kills[kind];
        e->known = has_bit(b->mobs_seen, kind - 1u);
        e->pips = (u8)(e->known + (kills > 0));
        e->pips_max = 2;   /* faced, and slain */
        snprintf(e->name, sizeof e->name, "%s", e->known ? d->name : "???");
        if (kills) snprintf(e->line, sizeof e->line, "Slain %u time%s", kills, kills == 1 ? "" : "s");
        else       snprintf(e->line, sizeof e->line, "%s", e->known ? "Faced, never slain" : boss_hint((MobKind)kind));
        e->icon_kind = ICON_GLYPH;
        e->icon = e->known ? d->name[0] : '?';
        e->tint = (Color){ 230, 110, 90, 255 };
        if (want_tip(p)) {
            mob_tip(p, b, (MobKind)kind, e->known);
            tip(p, TEXT_DIM, boss_hint((MobKind)kind));
            if (e->known) boss_moves_tip(p, (MobKind)kind);
        }
    }
}

typedef struct PlaceDef { bool disc; u32 bit; const char *name; const char *found; const char *hint; } PlaceDef;

static const PlaceDef PLACES[] = {
    { true,  DISC_BIOME_MOOR,     "Moor",           "open, rocky ground",         "Seek open, rocky ground" },
    { true,  DISC_BIOME_GROVE,    "Grove",          "bright broad-leaf woods",    "Follow bright broad-leaf woods" },
    { true,  DISC_BIOME_WOODLAND, "Woodland",       "the mixed forest",           "Walk beneath mixed boughs" },
    { true,  DISC_BIOME_THICKET,  "Thicket",        "close conifers",             "Push into close conifers" },
    { true,  DISC_BLIGHT,         "Blight",         "green grave-rot",            "Find sickly green land" },
    { true,  DISC_HEX,            "Hex",            "a violet curse",             "Find violet-cursed land" },
    { false, BOOK_PLACE_RUIN,     "Ruin",           "broken chapel walls",        "Leave the road at a cart track" },
    { false, BOOK_PLACE_CASTLE,   "Castle",         "a breached curtain wall",    "Towers rise above the trees" },
    { false, BOOK_PLACE_CRYPT,    "Crypt",          "a mausoleum, guarded",       "Grave guards keep its door" },
    { false, BOOK_PLACE_CAVE,     "Cave",           "a dark mouth in a crag",     "Cold air blows from the rocks" },
    { true,  DISC_DUNGEON,        "Crypt Depths",   "the dark below",             "Take the stairs in a crypt" },
    { true,  DISC_GROUND,         "Hunting Ground", "a bone-totem arena",         "Follow a bone totem" },
    { true,  DISC_ELITE,          "Elite Hunt",     "a marked champion fell",     "Slay a marked champion" },
    { false, BOOK_PLACE_CAMP,     "Cold Camp",      "ashes and bedrolls",         "Someone slept between the trees" },
    { false, BOOK_PLACE_SHRINE,   "Wayside Shrine", "candles for the lost",       "Candles burn in the woods" },
    { false, BOOK_PLACE_STONES,   "Standing Stones","a ring of old stones",       "Old stones stand in a ring" },
    { false, BOOK_PLACE_GRAVES,   "Lost Graveyard", "forgotten headstones",       "Headstones under the moss" },
    { false, BOOK_PLACE_GIBBET,   "Gibbet",         "a cage on a crossbeam",      "Crows circle a crossbeam" },
};

static void chapter_places(Page *p, const LegacyBook *b)
{
    for (int i = 0; i < (int)ARRAY_COUNT(PLACES); ++i) {
        const PlaceDef *d = &PLACES[i];
        Entry *e = add(p);
        if (!e) return;
        e->known = d->disc ? (b->discoveries & d->bit) != 0 : has_bit(b->places, d->bit);
        snprintf(e->name, sizeof e->name, "%s", e->known ? d->name : "???");
        snprintf(e->line, sizeof e->line, "%s", e->known ? d->found : d->hint);
        e->icon_kind = ICON_GLYPH;
        e->icon = e->known ? d->name[0] : '?';
        e->tint = d->disc && (d->bit == DISC_BLIGHT) ? VARIANT[CORRUPTION_BLIGHT]
                : d->disc && (d->bit == DISC_HEX) ? VARIANT[CORRUPTION_HEX] : (Color){ 170, 200, 150, 255 };
        if (want_tip(p)) {
            tip(p, TEXT_LIGHT, e->known ? d->name : "Unknown place");
            tip(p, TEXT_DIM, e->known ? d->found : d->hint);
        }
    }
}

static void chapter_settlements(Page *p, const LegacyBook *b)
{
    static const struct { u32 place; const char *name; const char *found; const char *hint; } KINDS[] = {
        { BOOK_PLACE_VILLAGE,  "Village",           "cottages along the roads",  "Follow a road to a crossroads" },
        { BOOK_PLACE_TOWN,     "Walled Town",       "a market behind walls",     "Gate towers stand on the roads" },
        { BOOK_PLACE_DESERTED, "Deserted Place",    "dark windows, burnt roofs", "Not every village still lives" },
    };
    for (int i = 0; i < (int)ARRAY_COUNT(KINDS); ++i) {
        Entry *e = add(p);
        if (!e) return;
        e->known = has_bit(b->places, KINDS[i].place);
        snprintf(e->name, sizeof e->name, "%s", e->known ? KINDS[i].name : "???");
        snprintf(e->line, sizeof e->line, "%s", e->known ? KINDS[i].found : KINDS[i].hint);
        e->icon_kind = ICON_GLYPH;
        e->icon = e->known ? KINDS[i].name[0] : '?';
        e->tint = (Color){ 230, 190, 120, 255 };
        if (want_tip(p)) {
            tip(p, TEXT_LIGHT, e->known ? KINDS[i].name : "Unknown settlement");
            tip(p, TEXT_DIM, e->known ? KINDS[i].found : KINDS[i].hint);
            tip(p, TEXT_DIM, "Every settlement you enter goes into the travel log.");
        }
    }
}

static void collect(Page *p, const LegacyBook *b, GrimoireChapter chapter, int tip_index)
{
    p->count = 0;
    p->tip_index = tip_index;
    p->tip.count = 0;
    switch (chapter) {
    case GRIMOIRE_SPELLS:      chapter_spells(p, b); break;
    case GRIMOIRE_RUNES:       chapter_runes(p, b); break;
    case GRIMOIRE_RELICS:      chapter_relics(p, b); break;
    case GRIMOIRE_SYNERGIES:   chapter_synergies(p, b); break;
    case GRIMOIRE_BESTIARY:    chapter_bestiary(p, b); chapter_elites(p, b); break;
    case GRIMOIRE_BOSSES:      chapter_bosses(p, b); break;
    case GRIMOIRE_PLACES:      chapter_places(p, b); break;
    case GRIMOIRE_SETTLEMENTS: chapter_settlements(p, b); break;
    case GRIMOIRE_CHAPTER_COUNT: break;
    }
}

static const char *const CHAPTER_NAMES[GRIMOIRE_CHAPTER_COUNT] = {
    "Spells", "Runes", "Relics", "Synergies", "Bestiary", "Bosses", "Places", "Settlements",
};

/* Pages are big; one scratch page serves the screen, the progress and the toasts. */
static Page scratch_page, scratch_before;

static GrimoireProgress page_progress(const Page *p)
{
    GrimoireProgress r = { 0, 0 };
    for (int i = 0; i < p->count; ++i) {
        const Entry *e = &p->e[i];
        r.total += e->pips_max ? e->pips_max : 1;
        r.done  += e->pips_max ? e->pips : e->known;
    }
    return r;
}

GrimoireProgress grimoire_progress(const LegacyBook *book, GrimoireChapter chapter)
{
    collect(&scratch_page, book, chapter, -1);
    return page_progress(&scratch_page);
}

GrimoireProgress grimoire_total(const LegacyBook *book)
{
    GrimoireProgress t = { 0, 0 };
    for (int ch = 0; ch < GRIMOIRE_CHAPTER_COUNT; ++ch) {
        GrimoireProgress p = grimoire_progress(book, (GrimoireChapter)ch);
        t.done += p.done;
        t.total += p.total;
    }
    return t;
}

/* --------------------------------------------------------------- screen */

#define ROW_H      23
#define ROWS       8
#define GRID_X     214
#define GRID_Y     106
#define COL_W      178

static struct {
    int chapter;
    int scroll;   /* in rows */
} view;

static void draw_icon(const UiArt *art, Canvas c, const Entry *e, int x, int y)
{
    Rectangle r = arect(c, x, y, 18, 18);
    DrawRectangleRec(r, INK_DARK);
    switch ((IconKind)e->icon_kind) {
    case ICON_TEX: {
        /* spell icons are 24 art pixels: drawn at three quarters */
        UiTex t = (UiTex)e->icon;
        const Texture2D *tex = &art->tex[t];
        if (tex->id) {
            Rectangle src = { 0, 0, (float)tex->width, (float)tex->height };
            DrawTexturePro(*tex, src, r, (Vector2){ 0, 0 }, 0, e->known ? WHITE : (Color){ 40, 36, 40, 255 });
        }
    } break;
    case ICON_RUNE:
        if (e->known) ui_spell_rune_icon((SpellRuneKind)e->icon, (int)r.x, (int)r.y, (int)r.width);
        else {
            const SpellRuneDef *d = spell_rune_def((SpellRuneKind)e->icon);
            Color g = d->group < GROUP_COUNT ? ui_spell_rune_group_color((SpellRuneGroup)d->group) : TEXT_DIM;
            int sides = d->type == SRUNE_TYPE_ELEMENT ? 4 : d->type == SRUNE_TYPE_FORM ? 6 : 3;
            Vector2 centre = { r.x + r.width / 2, r.y + r.height / 2 };
            DrawPolyLinesEx(centre, sides, r.width * 0.42f, d->type == SRUNE_TYPE_TRIGGER ? -90.0f : 0.0f, (float)c.s, ColorAlpha(g, 0.45f));
        }
        break;
    case ICON_GLYPH: {
        char mark[2] = { (char)e->icon, 0 };
        Color col = e->known ? e->tint : TEXT_OFF;
        DrawRectangleLinesEx(r, (float)c.s, ColorAlpha(col, 0.55f));
        ui_text(art, mark, (int)(r.x + r.width / 2) - ui_text_width(art, mark, 1) / 2, ay(c, y + 4), 1, col);
    } break;
    case ICON_NONE: break;
    }
}

static void draw_pips(Canvas c, const Entry *e, int right, int y)
{
    if (!e->pips_max) return;
    int x = right - e->pips_max * 6;
    if (e->pip_colors) {
        for (u32 land = 0; land < CORRUPTION_COUNT; ++land) {
            if (!(e->pip_lands & (1u << land))) continue;
            bool lit = (e->pip_mask & (1u << land)) != 0;
            DrawRectangleRec(arect(c, x, y, 4, 4), lit ? VARIANT[land] : BAR_BACK);
            x += 6;
        }
        return;
    }
    for (int i = 0; i < e->pips_max; ++i, x += 6)
        DrawRectangleRec(arect(c, x, y, 4, 4), i < e->pips ? BAR_FILL : BAR_BACK);
}

static void draw_entry(const UiArt *art, Canvas c, const Entry *e, int x, int y, bool hot)
{
    if (hot) ui_stretch(art, UI_ROW_HOVER, arect(c, x - 2, y - 2, COL_W - 4, ROW_H - 1), WHITE);
    draw_icon(art, c, e, x, y);
    text_fit(art, c, e->name, x + 23, y - 1, COL_W - 58, e->known ? TEXT_LIGHT : TEXT_OFF);
    text_fit(art, c, e->line, x + 23, y + 10, COL_W - 30, e->known ? TEXT_GLOW : TEXT_DIM);
    draw_pips(c, e, x + COL_W - 8, y + 2);
}

static void draw_travel_log(const UiArt *art, Canvas c, const LegacyBook *b, int y)
{
    ui_text(art, TextFormat("Travel log - %u settlements entered", b->settlement_count), ax(c, GRID_X), ay(c, y), 1, TEXT_LIGHT);
    y += 16;
    if (b->settlement_count == 0) {
        ui_text(art, "No names yet. Roads lead to crossroads, and", ax(c, GRID_X), ay(c, y), 1, TEXT_DIM);
        ui_text(art, "crossroads to the people of the border.", ax(c, GRID_X), ay(c, y + 12), 1, TEXT_DIM);
        return;
    }
    const int per_col = 7, cols = 3, col_w = 118;
    int first = view.scroll * cols;
    for (int i = first; i < (int)b->settlement_count && i < first + per_col * cols; ++i) {
        const BookSettlement *s = &b->settlements[i];
        int k = i - first, x = GRID_X + (k / per_col) * col_w, yy = y + (k % per_col) * 13;
        Color col = s->deserted ? TEXT_DIM : s->kind == SITE_TOWN ? (Color){ 240, 200, 90, 255 } : TEXT_LIGHT;
        text_fit(art, c, TextFormat("%s%s", s->name, s->deserted ? " (empty)" : ""), x, yy, col_w - 6, col);
    }
}

bool grimoire_draw(const UiArt *art, const LegacyBook *book, GrimoireKeys keys)
{
    Canvas c = canvas();
    ui_npatch(art, UI_PANEL, 20, arect(c, 56, 34, 528, 296));
    {   /* title plate */
        const char *title = "Grimoire";
        int w = ui_text_width(art, title, 2) / c.s + 52;
        ui_npatch(art, UI_TITLE_PLATE, 14, arect(c, 320 - w / 2, 20, w, 30));
        ui_text(art, title, ax(c, 320) - ui_text_width(art, title, 2) / 2, ay(c, 25), 2, TEXT_LIGHT);
    }
    const char *motto = "What one apprentice learns, every apprentice after knows.";
    ui_text(art, motto, ax(c, 320) - ui_text_width(art, motto, 1) / 2, ay(c, 58), 1, TEXT_DIM);

    if (keys.left)  view.chapter = (view.chapter + GRIMOIRE_CHAPTER_COUNT - 1) % GRIMOIRE_CHAPTER_COUNT, view.scroll = 0;
    if (keys.right) view.chapter = (view.chapter + 1) % GRIMOIRE_CHAPTER_COUNT, view.scroll = 0;
    if (IsKeyPressed(KEY_UP)) view.chapter = (view.chapter + GRIMOIRE_CHAPTER_COUNT - 1) % GRIMOIRE_CHAPTER_COUNT, view.scroll = 0;
    if (IsKeyPressed(KEY_DOWN)) view.chapter = (view.chapter + 1) % GRIMOIRE_CHAPTER_COUNT, view.scroll = 0;
    if (view.chapter < 0 || view.chapter >= GRIMOIRE_CHAPTER_COUNT) view.chapter = 0;

    /* the index: one row per chapter, with what is known of it */
    for (int ch = 0; ch < GRIMOIRE_CHAPTER_COUNT; ++ch) {
        int y = 78 + ch * 27;
        bool hot = over(c, 70, y, 128, 25), sel = ch == view.chapter;
        ui_npatch(art, sel ? UI_LIST_ROW_SELECTED : hot ? UI_LIST_ROW_HOVER : UI_LIST_ROW, 4, arect(c, 70, y, 128, 25));
        GrimoireProgress pr = grimoire_progress(book, (GrimoireChapter)ch);
        ui_text(art, CHAPTER_NAMES[ch], ax(c, 78), ay(c, y + 4), 1, sel || hot ? TEXT_LIGHT : TEXT_DIM);
        const char *count = TextFormat("%d/%d", pr.done, pr.total);
        ui_text(art, count, ax(c, 191) - ui_text_width(art, count, 1), ay(c, y + 4), 1, pr.done == pr.total ? TEXT_GLOW : TEXT_DIM);
        bar(c, 78, y + 16, 113, 3, pr);
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !sel) { view.chapter = ch; view.scroll = 0; }
    }
    DrawRectangleRec(arect(c, 205, 78, 1, 238), (Color){ 90, 70, 60, 160 });

    /* the page: entries in two columns, the hovered one explained */
    GrimoireChapter chapter = (GrimoireChapter)view.chapter;
    collect(&scratch_page, book, chapter, -1);
    GrimoireProgress pr = page_progress(&scratch_page);
    ui_text(art, CHAPTER_NAMES[chapter], ax(c, GRID_X), ay(c, 80), 1, TEXT_LIGHT);
    {
        const char *pct = TextFormat("%d of %d known", pr.done, pr.total);
        ui_text(art, pct, ax(c, 568) - ui_text_width(art, pct, 1), ay(c, 80), 1, TEXT_DIM);
        bar(c, GRID_X, 93, 354, 3, pr);
    }

    int rows_shown = chapter == GRIMOIRE_SETTLEMENTS ? 2 : ROWS;
    int rows = (scratch_page.count + 1) / 2;
    int max_scroll = rows > rows_shown ? rows - rows_shown : 0;
    if (chapter == GRIMOIRE_SETTLEMENTS) {
        int log_rows = ((int)book->settlement_count + 2) / 3;
        max_scroll = log_rows > 7 ? log_rows - 7 : 0;
    }
    float wheel = GetMouseWheelMove();
    if (over(c, GRID_X, GRID_Y, 360, ROWS * ROW_H) && wheel != 0) view.scroll += wheel < 0 ? 1 : -1;
    if (IsKeyPressed(KEY_PAGE_DOWN)) view.scroll += rows_shown;
    if (IsKeyPressed(KEY_PAGE_UP))   view.scroll -= rows_shown;
    if (view.scroll > max_scroll) view.scroll = max_scroll;
    if (view.scroll < 0) view.scroll = 0;

    int entry_scroll = chapter == GRIMOIRE_SETTLEMENTS ? 0 : view.scroll;
    int hot_index = -1;
    for (int i = entry_scroll * 2; i < scratch_page.count && i < (entry_scroll + rows_shown) * 2; ++i) {
        int k = i - entry_scroll * 2;
        int x = GRID_X + (k % 2) * COL_W, y = GRID_Y + (k / 2) * ROW_H;
        bool hot = over(c, x - 2, y - 2, COL_W - 4, ROW_H - 1);
        if (hot) hot_index = i;
        draw_entry(art, c, &scratch_page.e[i], x, y, hot);
    }
    if (chapter == GRIMOIRE_SETTLEMENTS) draw_travel_log(art, c, book, GRID_Y + 2 * ROW_H + 8);
    if (max_scroll > 0) {
        const char *more = TextFormat("%s scroll %d/%d", view.scroll < max_scroll ? "v" : "^", view.scroll + 1, max_scroll + 1);
        ui_text(art, more, ax(c, 568) - ui_text_width(art, more, 1), ay(c, GRID_Y + ROWS * ROW_H + 1), 1, TEXT_DIM);
    }

    /* the whole book */
    GrimoireProgress total = grimoire_total(book);
    int pct = total.total ? total.done * 100 / total.total : 0;
    const char *line = TextFormat("The whole Grimoire: %d of %d  (%d%%)", total.done, total.total, pct);
    ui_text(art, line, ax(c, 72), ay(c, 300), 1, TEXT_LIGHT);
    bar(c, 72, 313, 300, 4, total);
#ifdef SIM_HAS_WORLD_STAGE
    if (book->highest_world_stage)
        ui_text(art, TextFormat("Highest world stage: %u", (unsigned)book->highest_world_stage), ax(c, 72), ay(c, 284), 1, TEXT_DIM);
#endif

    bool close = keys.back;
    {   /* Back */
        int bx = 484, by = 300, bw = 84, bh = 22;
        bool hot = over(c, bx, by, bw, bh), down = hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        ui_npatch(art, down ? UI_BUTTON_PRESSED : hot ? UI_BUTTON_HOVER : UI_BUTTON_NORMAL, 7, arect(c, bx, by, bw, bh));
        const char *t = "Back";
        ui_text(art, t, ax(c, bx + bw / 2) - ui_text_width(art, t, 1) / 2, ay(c, by + 7 + (down ? 1 : 0)), 1, TEXT_LIGHT);
        if (hot && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) close = true;
    }

    if (hot_index >= 0) {
        collect(&scratch_page, book, chapter, hot_index);
        ui_tip_draw(art, &scratch_page.tip);
    }
    return close;
}

/* --------------------------------------------------------------- toasts */

#define TOAST_MAX     4
#define TOAST_SECONDS 4.5

static struct {
    char   chapter[24];
    char   text[48];
    double until;
} toasts[TOAST_MAX];

static void toast(const char *chapter, const char *text)
{
    int slot = 0;
    for (int i = 0; i < TOAST_MAX; ++i)
        if (toasts[i].until < toasts[slot].until) slot = i;   /* the oldest goes */
    snprintf(toasts[slot].chapter, sizeof toasts[slot].chapter, "%s", chapter ? chapter : "");
    snprintf(toasts[slot].text, sizeof toasts[slot].text, "%s", text);
    toasts[slot].until = GetTime() + TOAST_SECONDS;
}

/* A toast for every entry that is new or gained a pip; a flood of them
 * (the first look at an old book) becomes one toast. */
static void announce(const LegacyBook *before, const LegacyBook *after)
{
    struct { const char *chapter; char text[48]; } news[TOAST_MAX];
    int count = 0;
    for (int ch = 0; ch < GRIMOIRE_CHAPTER_COUNT; ++ch) {
        collect(&scratch_before, before, (GrimoireChapter)ch, -1);
        collect(&scratch_page, after, (GrimoireChapter)ch, -1);
        for (int i = 0; i < scratch_page.count && i < scratch_before.count; ++i) {
            const Entry *a = &scratch_before.e[i], *b = &scratch_page.e[i];
            bool fresh = b->known && !a->known, more = b->known && b->pips > a->pips;
            if (!fresh && !more) continue;
            if (count < TOAST_MAX) {
                news[count].chapter = CHAPTER_NAMES[ch];
                if (fresh) snprintf(news[count].text, sizeof news[count].text, "%s", b->name);
                else       snprintf(news[count].text, sizeof news[count].text, "%s (%d/%d)", b->name, b->pips, b->pips_max);
            }
            ++count;
        }
    }
    for (u32 i = before->settlement_count; i < after->settlement_count && i < BOOK_MAX_SETTLEMENTS; ++i, ++count)
        if (count < TOAST_MAX) {
            news[count].chapter = "Travel log";
            snprintf(news[count].text, sizeof news[count].text, "%s", after->settlements[i].name);
        }
    if (count > 3) { toast(NULL, TextFormat("%d new entries in the Grimoire", count)); return; }
    for (int i = 0; i < count; ++i) toast(news[i].chapter, news[i].text);
}

/* Glades are presentation (render/glades.c), so the book hears of them here. */
static void observe_glade(LegacyBook *book, const SimState *sim)
{
    static u64 seed;
    static i32 gx = 0x7FFFFFFF, gz;
    static DecorGlade glade;
    const Entity *me = sim_player(sim);
    if (!me || sim->dungeon.active) return;
    float x = fx_to_float(me->pos.x), z = fx_to_float(me->pos.z);
    i32 cx = decor_glade_cell(x), cz = decor_glade_cell(z);
    if (cx != gx || cz != gz || seed != sim->world_seed) {
        gx = cx; gz = cz; seed = sim->world_seed;
        glade = decor_glade_of_cell(seed, gx, gz);
    }
    if (glade.kind <= 0) return;
    float dx = x - glade.x, dz = z - glade.z, reach = glade.radius + 3.0f;
    if (dx * dx + dz * dz > reach * reach) return;
    static const BookPlace PLACE[] = { BOOK_PLACE_COUNT, BOOK_PLACE_CAMP, BOOK_PLACE_SHRINE, BOOK_PLACE_STONES,
                                       BOOK_PLACE_GRAVES, BOOK_PLACE_GIBBET };
    if (glade.kind < (int)ARRAY_COUNT(PLACE)) legacy_book_note_place(book, PLACE[glade.kind]);
}

bool grimoire_observe(LegacyBook *book, const SimState *sim)
{
    static LegacyBook before;
    before = *book;
    legacy_book_observe(book, sim);
    observe_glade(book, sim);
    if (!legacy_book_differs(&before, book)) return false;
    announce(&before, book);
    return true;
}

void grimoire_draw_toasts(const UiArt *art)
{
    int s = ui_scale();
    double now = GetTime();
    int y = GetScreenHeight() - 120 * s;   /* above the action bar, clear of the help text */
    for (int i = 0; i < TOAST_MAX; ++i) {
        if (toasts[i].until <= now) continue;
        double left = toasts[i].until - now;
        float a = left < 0.6 ? (float)(left / 0.6) : 1.0f;
        const char *head = toasts[i].chapter[0] ? TextFormat("New in the Grimoire - %s", toasts[i].chapter) : "New in the Grimoire";
        int w = (ui_text_width(art, head, 1) > ui_text_width(art, toasts[i].text, 1) ? ui_text_width(art, head, 1)
                                                                                     : ui_text_width(art, toasts[i].text, 1)) + 20 * s;
        int x = GetScreenWidth() - w - 12 * s;
        DrawRectangle(x, y, w, 28 * s, ColorAlpha(INK_DARK, 0.85f * a));
        DrawRectangle(x, y, 2 * s, 28 * s, ColorAlpha(BAR_FILL, a));
        ui_text(art, head, x + 10 * s, y + 3 * s, 1, ColorAlpha(TEXT_DIM, a));
        ui_text(art, toasts[i].text, x + 10 * s, y + 15 * s, 1, ColorAlpha(TEXT_LIGHT, a));
        y -= 32 * s;
    }
}
