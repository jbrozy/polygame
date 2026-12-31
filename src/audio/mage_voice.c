#include "mage_voice.h"
#include "../sim/age.h"
#include "../sim/items.h"
#include "../sim/mobs.h"
#include "../sim/spells.h"

#include <math.h>
#include <raylib.h>
#include <stdlib.h>

/* ------------------------------------------------------------- the tables */

typedef enum Line {
    LINE_NONE,
    LINE_BOLT, LINE_SLAM, LINE_FINISHER,
    LINE_LIGHTNING, LINE_SKELETON, LINE_CORPSE, LINE_RIFT, LINE_NOVA, LINE_MAW,
    LINE_SIPHON, LINE_MANTLE, LINE_TOTEM, LINE_FORGED,
    LINE_DASH, LINE_JUMP, LINE_HURT, LINE_WOUND, LINE_DEATH,
    LINE_AWE, LINE_TRIUMPH, LINE_WEARY, LINE_YEAR,
    LINE_COUNT
} Line;

/* A line of a higher rank cuts off a lower one; an equal one waits its turn
 * by not being said at all. */
enum { RANK_GRUNT, RANK_SPELL, RANK_PAIN, RANK_SHOUT, RANK_DEATH };

#define MAX_TAKES 4

/* Files <name>_0.ogg ..; how loud, how often (0..1) it is said when it could
 * be, and the least seconds before it is said again. The two basic attacks
 * come several times a second: most of them must stay silent. */
static const struct { const char *name; u8 takes, rank; float gain, chance, gap; } LINES[LINE_COUNT] = {
    [LINE_NONE]      = { NULL,        0, 0,           0.00f, 0.00f,  0.0f },
    [LINE_BOLT]      = { "bolt",      3, RANK_GRUNT,  0.42f, 0.22f,  2.4f },
    [LINE_SLAM]      = { "slam",      3, RANK_GRUNT,  0.45f, 0.40f,  0.9f },
    [LINE_FINISHER]  = { "finisher",  2, RANK_SHOUT,  0.75f, 0.60f,  4.0f },
    [LINE_LIGHTNING] = { "lightning", 2, RANK_SPELL,  0.60f, 0.55f,  3.0f },
    [LINE_SKELETON]  = { "skeleton",  2, RANK_SPELL,  0.62f, 0.80f,  3.0f },
    [LINE_CORPSE]    = { "corpse",    1, RANK_SPELL,  0.62f, 0.50f,  3.5f },
    [LINE_RIFT]      = { "rift",      1, RANK_SPELL,  0.58f, 0.70f,  3.0f },
    [LINE_NOVA]      = { "nova",      1, RANK_SPELL,  0.65f, 0.80f,  3.0f },
    [LINE_MAW]       = { "maw",       1, RANK_SPELL,  0.65f, 0.90f,  4.0f },
    [LINE_SIPHON]    = { "siphon",    1, RANK_SPELL,  0.45f, 1.00f,  8.0f },   /* cast 7 times a second */
    [LINE_MANTLE]    = { "mantle",    1, RANK_SPELL,  0.68f, 1.00f,  5.0f },
    [LINE_TOTEM]     = { "totem",     1, RANK_SPELL,  0.65f, 0.90f,  4.0f },
    [LINE_FORGED]    = { "forged",    1, RANK_SPELL,  0.62f, 0.50f,  3.0f },
    [LINE_DASH]      = { "dash",      3, RANK_GRUNT,  0.32f, 0.55f,  1.0f },
    [LINE_JUMP]      = { "jump",      2, RANK_GRUNT,  0.28f, 0.45f,  1.5f },
    [LINE_HURT]      = { "hurt",      4, RANK_PAIN,   0.60f, 0.75f,  0.7f },
    [LINE_WOUND]     = { "wound",     3, RANK_SHOUT,  0.78f, 1.00f,  1.2f },
    [LINE_DEATH]     = { "death",     2, RANK_DEATH,  0.90f, 1.00f,  2.0f },
    [LINE_AWE]       = { "awe",       2, RANK_GRUNT,  0.55f, 1.00f, 12.0f },
    [LINE_TRIUMPH]   = { "triumph",   1, RANK_SHOUT,  0.80f, 1.00f, 10.0f },
    [LINE_WEARY]     = { "weary",     2, RANK_GRUNT,  0.42f, 1.00f,  9.0f },
    [LINE_YEAR]      = { "year",      1, RANK_GRUNT,  0.45f, 1.00f, 30.0f },
};

/* What the mage calls out for each spell; forged ones share a word. */
static const u8 SPELL_LINE[SPELL_COUNT] = {
    [SPELL_GRAVE_BOLT]       = LINE_BOLT,
    [SPELL_HEX_SLAM]         = LINE_SLAM,
    [SPELL_LIGHTNING_STRIKE] = LINE_LIGHTNING,
    [SPELL_RAISE_SKELETON]   = LINE_SKELETON,
    [SPELL_CORPSE_EXPLOSION] = LINE_CORPSE,
    [SPELL_UMBRAL_RIFT]      = LINE_RIFT,
    [SPELL_RIME_NOVA]        = LINE_NOVA,
    [SPELL_HOLLOW_MAW]       = LINE_MAW,
    [SPELL_SOUL_SIPHON]      = LINE_SIPHON,
    [SPELL_EMBER_MANTLE]     = LINE_MANTLE,
    [SPELL_STORM_TOTEM]      = LINE_TOTEM,
};

/* The recorded ages and how high each speaks, in Hz: AGES in gen_voice.py. */
static const struct { float age, pitch; } STAGES[] = {
    { 16, 152 }, { 22, 130 }, { 30, 115 }, { 40, 106 }, { 50, 102 }, { 60, 106 }, { 72, 117 }, { 90, 134 },
};
#define STAGE_COUNT (int)(sizeof STAGES / sizeof STAGES[0])

/* ------------------------------------------------------------- tuning */

#define GRUNT_REST_S    0.35f   /* breath between a line and the next grunt */
#define PITCH_WOBBLE    0.025f  /* no two shouts are quite alike */
#define SCRATCH_SHARE   0.015f  /* hits below this share of full health go unanswered */
#define WOUND_SHARE     0.16f   /* and from here on they hurt badly */
#define WEARY_SHARE     0.30f   /* health below which the mage can be heard struggling */
#define JUMP_SPEED      0.08f   /* metres per tick upwards: a jump, not a climb */

typedef struct Take {
    Sound sound;
    int   stage;     /* index into STAGES, -1 = nothing loaded */
} Take;

struct MageVoice {
    Take   take[LINE_COUNT][MAX_TAKES];
    float  since[LINE_COUNT];        /* seconds since it was last said */
    u8     last_take[LINE_COUNT];
    int    load_line, load_take;     /* where the search for outdated takes goes on */

    Line   speaking;                 /* LINE_NONE when silent */
    Sound  mouth;                    /* the sound it is said with */
    float  silence;                  /* seconds since the last line ended */

    Line   later;                    /* said when `later_in` runs out */
    float  later_in;

    float  age, gain;
    u32    prev_dash_ticks;
    bool   prev_grounded;
    u32    rng;
};

/* ------------------------------------------------------------- helpers */

static float frand(MageVoice *v)   /* 0..1, xorshift: local and throwaway */
{
    v->rng ^= v->rng << 13;
    v->rng ^= v->rng >> 17;
    v->rng ^= v->rng << 5;
    return (float)(v->rng >> 8) / 16777216.0f;
}

static float age_in_years(u32 tick)
{
    return (float)AGE_START_YEARS + (float)tick / (float)AGE_TICKS_PER_YEAR;
}

static int nearest_stage(float age)
{
    int best = 0;
    for (int i = 1; i < STAGE_COUNT; ++i)
        if (fabsf(STAGES[i].age - age) < fabsf(STAGES[best].age - age)) best = i;
    return best;
}

static float pitch_at(float age)
{
    if (age <= STAGES[0].age) return STAGES[0].pitch;
    for (int i = 1; i < STAGE_COUNT; ++i) {
        if (age > STAGES[i].age) continue;
        float u = (age - STAGES[i - 1].age) / (STAGES[i].age - STAGES[i - 1].age);
        return STAGES[i - 1].pitch + (STAGES[i].pitch - STAGES[i - 1].pitch) * u;
    }
    return STAGES[STAGE_COUNT - 1].pitch;
}

/* ------------------------------------------------------------- the takes */

static void load_take(MageVoice *v, Line line, int k, int stage)
{
    Take *t = &v->take[line][k];
    const char *path = TextFormat("%sassets/audio/voice/%d/%s_%d.ogg", GetApplicationDirectory(),
                                  (int)STAGES[stage].age, LINES[line].name, k);
    if (IsSoundValid(t->sound)) UnloadSound(t->sound);
    t->sound = (Sound){ 0 };
    t->stage = stage;   /* also when missing: it is not looked for again */
    if (FileExists(path)) t->sound = LoadSound(path);
    else TraceLog(LOG_WARNING, "VOICE: missing %s", path);
}

/* The voice is a different set of files every few years. They are swapped one
 * per frame, so growing older never costs a frame; until its turn a take
 * keeps its old sound, bent to the right pitch. */
static void refresh_one_take(MageVoice *v)
{
    int stage = nearest_stage(v->age);
    for (int tries = 0; tries < LINE_COUNT * MAX_TAKES; ++tries) {
        int line = v->load_line, k = v->load_take;
        if (++v->load_take == MAX_TAKES) { v->load_take = 0; v->load_line = (v->load_line + 1) % LINE_COUNT; }
        if (k >= LINES[line].takes || v->take[line][k].stage == stage) continue;
        if (v->speaking == (Line)line) continue;   /* not while it is on his lips */
        load_take(v, (Line)line, k, stage);
        return;
    }
}

/* ------------------------------------------------------------- speaking */

static void say(MageVoice *v, Line line)
{
    if (line == LINE_NONE || LINES[line].takes == 0) return;
    if (v->since[line] < LINES[line].gap || frand(v) >= LINES[line].chance) return;
    if (v->speaking != LINE_NONE && LINES[line].rank <= LINES[v->speaking].rank) return;
    if (LINES[line].rank == RANK_GRUNT && v->silence < GRUNT_REST_S) return;

    int n = LINES[line].takes;
    int k = (int)(frand(v) * (float)n) % n;
    if (n > 1 && k == v->last_take[line]) k = (k + 1) % n;   /* never the same twice */
    const Take *t = &v->take[line][k];
    if (!IsSoundValid(t->sound)) return;

    if (v->speaking != LINE_NONE) StopSound(v->mouth);
    float bend = pitch_at(v->age) / STAGES[t->stage].pitch;
    SetSoundPitch(t->sound, bend * (1.0f + PITCH_WOBBLE * (frand(v) * 2.0f - 1.0f)));
    SetSoundVolume(t->sound, LINES[line].gain * v->gain);
    PlaySound(t->sound);
    v->mouth = t->sound;
    v->speaking = line;
    v->last_take[line] = (u8)k;
    v->since[line] = 0.0f;
    v->silence = 0.0f;
}

/* A remark that waits for the noise it is about to pass. */
static void say_later(MageVoice *v, Line line, float seconds)
{
    if (v->later != LINE_NONE && LINES[v->later].rank > LINES[line].rank) return;
    v->later = line;
    v->later_in = seconds;
}

void mage_voice_event(MageVoice *v, const SimState *s, const SimEvent *ev)
{
    if (!v) return;
    switch (ev->type) {
    case SIM_EVENT_CAST:
        if (ev->flags & SIM_EVENT_FLAG_FINISHER) { say(v, LINE_FINISHER); break; }
        say(v, ev->amount > 0 && ev->amount < SPELL_COUNT ? (Line)SPELL_LINE[ev->amount] : LINE_FORGED);
        break;
    case SIM_EVENT_DAMAGE: {
        if (!(ev->flags & SIM_EVENT_FLAG_PLAYER) || ev->amount <= 0) break;
        const Entity *p = sim_player(s);
        if (p->health <= 0) break;   /* the death cry says it */
        float share = (float)ev->amount / (float)PG_MAX(p->max_health, 1);
        if (share >= WOUND_SHARE)        say(v, LINE_WOUND);
        else if (share >= SCRATCH_SHARE) say(v, LINE_HURT);
        break;
    }
    case SIM_EVENT_PLAYER_DEATH:  v->later = LINE_NONE; say(v, LINE_DEATH); break;
    case SIM_EVENT_LOOT_PICKUP:   if (ev->amount == RARITY_VIOLET) say_later(v, LINE_AWE, 0.5f); break;
    case SIM_EVENT_SPELL_LEARNED: say_later(v, LINE_AWE, 0.9f); break;
    case SIM_EVENT_AGE_UP:        say_later(v, LINE_YEAR, 1.4f); break;
    case SIM_EVENT_MOB_DEATH:
        if (ev->amount > 0 && ev->amount < MOB_KIND_COUNT && mob_def((MobKind)ev->amount)->boss) say_later(v, LINE_TRIUMPH, 1.5f);
        break;
    default: break;
    }
}

void mage_voice_update(MageVoice *v, const SimState *s, float gain, float dt)
{
    if (!v) return;
    v->age = age_in_years(s->tick);
    v->gain = gain;
    for (int i = 0; i < LINE_COUNT; ++i) v->since[i] += dt;
    if (v->speaking != LINE_NONE && !IsSoundPlaying(v->mouth)) v->speaking = LINE_NONE;
    if (v->speaking == LINE_NONE) v->silence += dt;
    else SetSoundVolume(v->mouth, LINES[v->speaking].gain * gain);
    refresh_one_take(v);

    const Entity *p = sim_player(s);
    bool alive = p->health > 0;
    u32 dash = s->player.dash_ticks_left;
    bool grounded = s->player.grounded != 0;
    if (alive && dash > 0 && v->prev_dash_ticks == 0) say(v, LINE_DASH);
    else if (alive && v->prev_grounded && !grounded && dash == 0 && fx_to_float(p->vel.y) > JUMP_SPEED) say(v, LINE_JUMP);
    v->prev_dash_ticks = dash;
    v->prev_grounded = grounded;

    if (v->later != LINE_NONE && (v->later_in -= dt) <= 0.0f) {
        Line line = v->later;
        v->later = LINE_NONE;
        if (alive) say(v, line);
    }
    /* Asked for every frame it could be said: LINE_WEARY's gap paces it. */
    if (alive && (float)p->health < WEARY_SHARE * (float)p->max_health && v->silence > 2.0f) say(v, LINE_WEARY);
}

/* ------------------------------------------------------------- lifetime */

void mage_voice_reset(MageVoice *v)
{
    if (!v) return;
    if (v->speaking != LINE_NONE) StopSound(v->mouth);
    v->speaking = v->later = LINE_NONE;
    v->silence = 10.0f;
    v->prev_dash_ticks = 0;
    v->prev_grounded = false;
    for (int i = 0; i < LINE_COUNT; ++i) v->since[i] = 100.0f;
}

MageVoice *mage_voice_create(void)
{
    MageVoice *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->rng = 0x51F15EEDu;
    v->age = (float)AGE_START_YEARS;
    for (int i = 0; i < LINE_COUNT; ++i)
        for (int k = 0; k < LINES[i].takes; ++k) load_take(v, (Line)i, k, 0);
    mage_voice_reset(v);
    return v;
}

void mage_voice_destroy(MageVoice *v)
{
    if (!v) return;
    for (int i = 0; i < LINE_COUNT; ++i)
        for (int k = 0; k < LINES[i].takes; ++k)
            if (IsSoundValid(v->take[i][k].sound)) UnloadSound(v->take[i][k].sound);
    free(v);
}
