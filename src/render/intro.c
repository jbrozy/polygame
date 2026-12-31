#include "intro.h"
#include "decor.h"
#include "intro_fx.h"
#include "tome.h"
#include "../sim/age.h"
#include "../world/world.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- script */

typedef enum Speaker { NARRATOR, MASTER, PUPIL } Speaker;

/* The camera, in stage coordinates: x along the line from the apprentice to
 * the master (screen right), y up, z away from the camp fire. It glides from
 * one end to the other in `seconds` and then hangs there. */
typedef struct Shot {
    Vector3 from, to;            /* the eye */
    Vector3 look_from, look_to;
    float   follow;              /* 0..1: how far the look follows the book instead */
    float   fov, seconds;
} Shot;

typedef struct Beat {
    Speaker     who;
    const char *text;            /* NULL: no words, the picture plays for shot.seconds */
    bool        spell;           /* the forgotten tongue: slow, green, trembling */
    Shot        shot;
} Beat;

static const char *const SPEAKER_NAMES[] = { "", "Meister Aldric", "Lehrling" };

/* What happens on stage hangs on these beats: keep them in step with SCRIPT. */
enum { BEAT_GIFT = 6, BEAT_SPELL = 9, BEAT_AWAKEN = 10, BEAT_ANCESTORS = 12, BEAT_SILENCE = 13 };

static const Beat SCRIPT[] = {
    { NARRATOR, "In der Nacht, in der Meister Aldric starb, roch der Wald nach nassem Laub und kaltem Kerzenwachs.", false,
      { { -2.6f, 3.6f, 9.0f }, { -0.9f, 1.7f, 5.4f }, { 0, 1.5f, 0 }, { 0, 0.75f, 0 }, 0, 45, 8 } },
    { MASTER, "Komm näher, Kind. Meine Augen sehen nur noch Schatten.", false,
      { { -0.95f, 1.35f, 2.00f }, { -0.60f, 1.20f, 1.85f }, { 0.95f, 0.92f, 0 }, { 0.95f, 0.92f, 0 }, 0, 42, 7 } },
    { PUPIL, "Ich bin hier, Meister. Sagt mir, was ich tun soll.", false,
      { { 0.85f, 1.05f, 1.90f }, { 0.60f, 1.10f, 1.75f }, { -1.0f, 1.34f, 0 }, { -1.0f, 1.36f, 0 }, 0, 42, 7 } },
    { MASTER, "Sechzig Winter habe ich diesen Wald gehütet. Ab heute hütest du ihn.", false,
      { { 0.5f, 1.0f, 4.9f }, { -0.3f, 1.1f, 4.4f }, { 0, 0.84f, 0 }, { 0, 0.84f, 0 }, 0, 45, 9 } },
    { PUPIL, "Ich bin nicht bereit. Ich kann nicht einmal eine Kerze entzünden.", false,
      { { 0.35f, 1.35f, 1.35f }, { 0.20f, 1.40f, 1.20f }, { -1.0f, 1.44f, 0 }, { -1.0f, 1.46f, 0 }, 0, 40, 7 } },
    { MASTER, "Niemand ist je bereit. Nimm das Buch. Und den Stab.", false,
      { { -0.30f, 1.35f, 1.35f }, { -0.15f, 1.20f, 1.15f }, { 0.78f, 0.62f, 0.05f }, { 0.70f, 0.60f, 0.05f }, 0, 42, 6 } },
    { NARRATOR, NULL, false,
      { { 1.3f, 0.65f, 2.1f }, { -0.45f, 1.35f, 2.5f }, { 0, 1.0f, 0 }, { -0.5f, 1.15f, 0 }, 0.75f, 42, 7.5f } },
    { PUPIL, "Das Buch ist verschlossen ... und der Stab ist kalt wie ein Grabstein.", false,
      { { 0.15f, 1.75f, 1.05f }, { 0.05f, 1.62f, 0.90f }, { -0.55f, 1.02f, 0.05f }, { -0.55f, 1.02f, 0.05f }, 0, 42, 7 } },
    { MASTER, "Sie gehorchen keinem, den sie nicht kennen. Hör gut zu. Ich habe nur noch Atem für einen Satz.", false,
      { { -0.55f, 1.05f, 1.35f }, { -0.15f, 1.00f, 1.05f }, { 0.95f, 0.82f, 0 }, { 0.95f, 0.86f, 0 }, 0, 40, 9 } },
    { MASTER, "Vael'thar ossun, keth varume ... ithra nol saveth.", true,
      { { -1.9f, 2.6f, 4.9f }, { 0.35f, 1.60f, 2.6f }, { 0, 0.75f, 0 }, { 0, 0.85f, 0 }, 0.40f, 45, 7 } },
    { NARRATOR, NULL, false,
      { { 0.3f, 0.75f, 3.2f }, { 0, 1.15f, 5.6f }, { 0, 1.45f, 0 }, { 0, 1.75f, 0 }, 0, 52, 5.5f } },
    { NARRATOR, "Das Siegel springt auf. Grünes Licht kriecht durch den Stab in deine Finger.", false,
      { { 0.9f, 1.0f, 2.5f }, { 0.6f, 1.2f, 2.2f }, { -0.75f, 1.20f, 0 }, { -0.75f, 1.25f, 0 }, 0, 45, 8 } },
    { NARRATOR, "Zwischen den Bäumen stehen alle, die das Buch vor dir getragen haben. Dann verneigen sie sich.", false,
      { { 0, 1.35f, 4.9f }, { 0, 1.55f, 4.3f }, { 0, 0.95f, -1.5f }, { 0, 0.95f, -1.5f }, 0, 55, 9 } },
    { NARRATOR, "Als du aufsiehst, ist dein Meister still. Der Wald aber wartet.", false,
      { { -2.5f, 2.10f, 1.5f }, { -3.1f, 2.45f, 2.1f }, { 1.2f, 0.25f, -0.1f }, { 1.6f, 0.35f, -0.2f }, 0, 50, 9 } },
};
#define BEAT_COUNT ((int)(sizeof SCRIPT / sizeof SCRIPT[0]))

#define CHARS_PER_SECOND        45.0f
#define SPELL_CHARS_PER_SECOND  9.0f
#define FADE_SECONDS            1.2f

/* ----------------------------------------------------------------- state */

#define MAX_DEBRIS   64
#define ANCESTORS    6
#define WATCHERS     16          /* pairs of eyes in the wood */
#define NOT_YET      (-1.0f)
#define KNEELING     30.0f       /* frame of the death clip */

typedef struct Debris {          /* a link of a broken chain */
    Vector3    pos, vel, axis;
    Quaternion turn;
    float      spin;
} Debris;

/* Where the scene is played: between the camp fire and the crossroads. */
typedef struct Stage {
    Vector3 mid;                 /* on the ground, between the two */
    Vector3 right, out;          /* x and z of stage coordinates */
    Vector3 fire;
    bool    no_camp;             /* some seeds have no room for one: the intro lights its own fire */
    Vector3 pupil, master;       /* where they stand and kneel */
    float   pupil_yaw, master_yaw;
} Stage;

struct Intro {
    MageRenderer *master;        /* the renderer's elder; the ancestors borrow his body */
    Tome    *tome;
    IntroFx *efx;
    Stage    stage;

    int   beat;
    float beat_time;             /* seconds since the beat started */
    float line_time;             /* the same, run ahead when the line is completed early */
    float time;                  /* seconds since the intro started */
    float ending;                /* > 0: fading out */

    /* clocks of what happens on stage, in seconds; NOT_YET before it starts */
    float gift, awake, silence;
    float ritual;                /* 0..1 through the spell */
    float ancestors;             /* 0..1 how much of them there is */
    float death_frame;           /* the master's last moments */
    bool  landed, staff_given, fallen, eye_open, forest_awake;
    int   rings;                 /* of the circle, closed so far */
    bool  chain_broken[TOME_CHAINS];

    Debris debris[MAX_DEBRIS];
    int    debris_count;

    TomePose book;               /* this frame's */
    Vector3  staff_tip;

    IntroSound sounds[8];
    int        sound_count;
};

static const Color FOG   = { 14, 12, 18, 255 };
static const Color GLOW  = { 120, 255, 140, 255 };
static const Color LIGHT = { 226, 214, 186, 255 };
static const Color DIM   = { 170, 160, 140, 255 };

static float smooth01(float t) { t = Clamp(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

/* 0 before a, 1 after b, eased between. */
static float ramp(float t, float a, float b) { return smooth01((t - a) / (b - a)); }

static Vector3 on_stage(const Stage *s, Vector3 p)
{
    return (Vector3){ s->mid.x + s->right.x * p.x + s->out.x * p.z, s->mid.y + p.y, s->mid.z + s->right.z * p.x + s->out.z * p.z };
}

static Vector3 stage_dir(const Stage *s, Vector3 d)
{
    return (Vector3){ s->right.x * d.x + s->out.x * d.z, d.y, s->right.z * d.x + s->out.z * d.z };
}

/* How far the nearest tree, bush or boulder is from what the camera needs:
 * the ground the two stand on and the way from there to the lens. */
static float stage_room(const WorldProp *props, u32 n, Vector3 mid, Vector3 out)
{
    float room = 3.0f;
    for (u32 i = 0; i < n; ++i) {
        float dx = fx_to_float(props[i].x) - mid.x, dz = fx_to_float(props[i].z) - mid.z;
        float x = dx * out.z - dz * out.x, z = dx * out.x + dz * out.z;   /* in stage coordinates */
        float past_x = fmaxf(fabsf(x) - 1.4f, 0.0f), past_z = z < 0.0f ? fmaxf(-1.6f - z, 0.0f) : fmaxf(z - 4.2f, 0.0f);
        room = fminf(room, sqrtf(past_x * past_x + past_z * past_z) - fmaxf(fx_to_float(props[i].radius), 0.3f));
    }
    return room;
}

/* The stage goes near the fire, on the side of the crossroads, turned and
 * moved out until nothing stands in the picture. */
static void clear_stage(u64 seed, Stage *st, Vector3 out)
{
    enum { CHUNKS = 3 };
    static const float TURNS[] = { 0.0f, 0.3f, -0.3f, 0.6f, -0.6f, 0.9f, -0.9f };
    WorldProp *props = malloc(sizeof *props * CHUNKS * CHUNKS * WORLD_MAX_PROPS_PER_CHUNK);
    u32 n = 0;
    if (props)
        for (i32 cz = -1; cz <= 1; ++cz)
            for (i32 cx = -1; cx <= 1; ++cx) n += world_chunk_props(seed, cx, cz, props + n, WORLD_MAX_PROPS_PER_CHUNK);
    float best = -1e9f;
    for (float away = 2.1f; away < 6.0f; away += 0.5f)
        for (int i = 0; i < (int)(sizeof TURNS / sizeof TURNS[0]); ++i) {
            Vector3 dir = Vector3RotateByAxisAngle(out, (Vector3){ 0, 1, 0 }, TURNS[i]);
            Vector3 mid = Vector3Add(st->fire, Vector3Scale(dir, away));
            float score = 4.0f * fminf(stage_room(props, n, mid, dir), 0.7f) - 0.35f * away - 0.2f * fabsf(TURNS[i]);
            if (score > best) { best = score; st->mid = mid; st->out = dir; }
        }
    free(props);
}

static Stage make_stage(const SimState *s)
{
    Stage st = { 0 };
    DecorGlade camp = decor_glade_of_cell(s->world_seed, 0, 0);
    Vector3 out = { -camp.x, 0, -camp.z };
    if (camp.kind == 0 || Vector3Length(out) < 0.5f) {   /* no camp: where the run starts */
        st.no_camp = true;
        const Entity *player = sim_player(s);
        camp.x = fx_to_float(player->pos.x);
        camp.z = fx_to_float(player->pos.z) - 2.0f;
        out = (Vector3){ 0, 0, 1 };
    }
    st.fire = (Vector3){ camp.x, world_render_height(s->world_seed, camp.x, camp.z), camp.z };
    clear_stage(s->world_seed, &st, Vector3Normalize(out));
    st.right = (Vector3){ st.out.z, 0, -st.out.x };
    st.mid.y = world_render_height(s->world_seed, st.mid.x, st.mid.z);
    st.pupil  = on_stage(&st, (Vector3){ -1.0f, 0, 0 });
    st.master = on_stage(&st, (Vector3){ 1.0f, 0, 0 });
    st.pupil.y  = world_render_stand(s->world_seed, st.pupil.x, st.pupil.z);
    st.master.y = world_render_stand(s->world_seed, st.master.x, st.master.z);
    st.pupil_yaw  = atan2f(st.right.x, st.right.z);
    st.master_yaw = st.pupil_yaw + PI;
    return st;
}

Intro *intro_create(const Renderer *r, const Game *g, bool voxels)
{
    world_render_set_voxels(r->world, voxels);   /* before the stage is laid out: people stand on what is drawn */
    Intro *in = calloc(1, sizeof *in);
    if (!in) return NULL;
    Shader fog = world_render_fog_shader(r->world);
    Texture2D grit = world_render_grit_tex(r->world);
    in->stage  = make_stage(&g->curr);
    in->master = r->elder;
    in->tome   = tome_create(fog, grit);
    in->efx     = intro_fx_create(g->curr.world_seed, in->stage.mid);
    if (!in->master || !in->tome || !in->efx) { intro_destroy(in); return NULL; }
    in->gift = in->awake = in->silence = NOT_YET;
    in->death_frame = KNEELING;
    return in;
}

void intro_destroy(Intro *in)
{
    if (!in) return;
    tome_destroy(in->tome);
    intro_fx_destroy(in->efx);
    free(in);
}

/* ---------------------------------------------------------------- sounds */

static void sound(Intro *in, IntroSound s)
{
    if (in->sound_count < (int)(sizeof in->sounds / sizeof in->sounds[0])) in->sounds[in->sound_count++] = s;
}

IntroSound intro_take_sound(Intro *in)
{
    if (in->sound_count == 0) return INTRO_SOUND_NONE;
    IntroSound s = in->sounds[0];
    --in->sound_count;
    memmove(in->sounds, in->sounds + 1, sizeof in->sounds[0] * (size_t)in->sound_count);
    return s;
}

/* ------------------------------------------------------------------ text */

static int codepoint_count(const char *s)
{
    int n = 0, len = 0;
    while (*s) { GetCodepointNext(s, &len); s += len; ++n; }
    return n;
}

static float line_speed(const Beat *l) { return l->spell ? SPELL_CHARS_PER_SECOND : CHARS_PER_SECOND; }

static bool line_complete(const Intro *in)
{
    const Beat *l = &SCRIPT[in->beat];
    if (!l->text) return true;
    return in->line_time * line_speed(l) >= (float)codepoint_count(l->text);
}

/* Word-wrapped, typed-out text. The layout is made from the whole line, so
 * words do not jump to the next row while they are being typed. */
static void draw_typed(const UiArt *art, const Beat *l, int visible, int x, int y, int width, int size, float time)
{
    int s = ui_scale(), line_h = ui_text_height(art, size) + 3 * s;
    int cx = x, cy = y, shown = 0;
    const char *p = l->text;
    char glyph[8];
    while (*p && shown < visible) {
        /* measure the next word to decide on a line break */
        const char *w = p;
        while (*w == ' ') ++w;
        const char *e = w;
        while (*e && *e != ' ') ++e;
        char word[96];
        int wl = (int)(e - p) < (int)sizeof word - 1 ? (int)(e - p) : (int)sizeof word - 1;
        memcpy(word, p, (size_t)wl);
        word[wl] = 0;
        if (cx > x && cx + ui_text_width(art, word, size) > x + width) { cx = x; cy += line_h; p = w; }

        for (; p < e && shown < visible; ++shown) {
            int len = 0;
            int cp = GetCodepointNext(p, &len);
            memcpy(glyph, p, (size_t)len);
            glyph[len] = 0;
            p += len;
            Color c = l->who == NARRATOR ? DIM : LIGHT;
            int dy = 0;
            if (l->spell) {
                float k = 0.6f + 0.4f * sinf(time * 3.0f + (float)shown * 0.5f);
                c = ColorLerp((Color){ 60, 160, 80, 255 }, GLOW, k);
                dy = (int)lroundf(sinf(time * 4.0f + (float)shown * 0.7f) * (float)s);
            }
            if (cp != ' ' && l->spell) ui_text(art, glyph, cx + s, cy + dy + s, size, (Color){ 4, 14, 8, 255 });   /* it stands on the bare picture */
            if (cp != ' ') ui_text(art, glyph, cx, cy + dy, size, c);
            cx += ui_text_width(art, glyph, size);
        }
    }
}

/* ------------------------------------------------------------- the stage */

/* Where the book is, from its keyframes: in the master's hand, carried over
 * by nothing at all, in the apprentice's, hanging over the circle, and back. */
static const Vector3 BOOK_LAP = { 0.60f, 0.62f, 0.10f }, BOOK_HAND = { -0.56f, 1.06f, 0.10f };
static const Vector3 BOOK_ALOFT = { 0.0f, 1.62f, 0.05f }, BOOK_HANGING = { 0.0f, 1.42f, 0.05f };

static TomePlace blend_place(TomePlace a, TomePlace b, float k)
{
    return (TomePlace){ Vector3Lerp(a.pos, b.pos, k), QuaternionSlerp(a.turn, b.turn, k) };
}

static TomePlace place(const Stage *s, Vector3 at, Vector3 normal, Vector3 top)
{
    return (TomePlace){ on_stage(s, at), tome_facing(stage_dir(s, normal), stage_dir(s, top)) };
}

static void pose_book(Intro *in)
{
    const Stage *s = &in->stage;
    float t = in->time;
    const Vector3 up = { 0, 1, 0 };
    TomePlace lap     = place(s, BOOK_LAP, (Vector3){ -0.15f, 0.75f, 0.65f }, (Vector3){ 0, 0.65f, -0.75f });
    TomePlace aloft   = place(s, BOOK_ALOFT, (Vector3){ 0, 0.05f, 1 }, up);
    TomePlace hand    = place(s, BOOK_HAND, (Vector3){ 0.1f, 0.8f, 0.6f }, (Vector3){ 0, 0.6f, -0.8f });
    TomePlace hanging = place(s, BOOK_HANGING, (Vector3){ 0, 0.08f, 1 }, up);
    TomePlace open    = place(s, (Vector3){ 0, 1.30f, 0.05f }, (Vector3){ 0, 0.40f, 0.92f }, (Vector3){ 0, 0.92f, -0.40f });

    TomePose *b = &in->book;
    float g = in->gift;
    b->place = lap;
    if (g >= 0.0f) {
        b->place = blend_place(lap, aloft, ramp(g, 0.3f, 2.8f));
        if (g > 2.8f) b->place = blend_place(aloft, hand, ramp(g, 3.6f, 5.4f));
        /* one slow turn on the way, for the fire to run over the bronze */
        float spin = 2.0f * PI * ramp(g, 0.8f, 4.6f);
        b->place.turn = QuaternionMultiply(QuaternionFromAxisAngle(up, spin), b->place.turn);
        /* the weight of it: the hand gives way */
        if (g > 5.2f) b->place.pos.y -= 0.07f * expf(-(g - 5.2f) * 3.0f) * sinf(fminf((g - 5.2f) * 6.0f, PI));
    }
    if (in->ritual > 0.0f) {
        b->place = blend_place(hand, hanging, ramp(in->ritual, 0.0f, 0.22f));
        float shiver = 0.012f * in->ritual * (in->awake < 0.0f ? 1.0f : 0.0f);
        b->place.pos.x += shiver * sinf(t * 51.0f);
        b->place.pos.y += shiver * sinf(t * 43.0f) + 0.02f * sinf(t * 1.7f);
    }
    if (in->awake >= 0.0f) {
        TomePlace o = open;
        o.pos.y += 0.03f * sinf(t * 1.3f) + 0.25f * ramp(in->awake, 0.0f, 0.3f) * (1.0f - ramp(in->awake, 0.4f, 2.5f));
        b->place = blend_place(b->place, o, ramp(in->awake, 0.0f, 0.35f));
    }
    if (in->silence >= 0.0f) b->place = blend_place(b->place, hand, ramp(in->silence, 0.6f, 3.0f));

    b->open = in->awake < 0.0f ? 0.0f : ramp(in->awake, 0.05f, 0.40f);
    if (in->silence >= 0.0f) b->open *= 1.0f - ramp(in->silence, 1.4f, 2.6f);
    b->strain = in->awake < 0.0f ? smooth01(in->ritual * 4.0f) : 0.0f;
    if (g >= 0.0f && g < 5.2f && in->ritual <= 0.0f) b->strain = 0.15f * ramp(g, 0.0f, 0.5f) * (1.0f - ramp(g, 4.6f, 5.2f));
    for (int c = 0; c < TOME_CHAINS; ++c) b->chain[c] = in->chain_broken[c] ? 0.0f : 1.0f;
    b->eye = ramp(in->ritual, 0.72f, 0.80f);
    if (in->silence >= 0.0f) b->eye *= 0.6f;     /* it stays half awake */
    b->glow = in->awake < 0.0f ? 0.0f : 1.0f - 0.45f * ramp(in->awake, 3.0f, 6.0f);
    /* the leaves race, then turn one by one, then lie still */
    b->flutter = in->awake < 0.3f ? 0.0f : 38.0f * (1.0f - expf(-(in->awake - 0.3f) * 0.55f));
}

static void break_chain(Intro *in, int chain)
{
    if (in->chain_broken[chain]) return;
    in->chain_broken[chain] = true;
    for (int i = 0; i < tome_chain_links(chain) && in->debris_count < MAX_DEBRIS; ++i) {
        Vector3 at = tome_link_position(&in->book, chain, i);
        Vector3 away = Vector3Subtract(at, in->book.place.pos);
        Debris *d = &in->debris[in->debris_count++];
        d->pos = at;
        d->vel = Vector3Add(Vector3Scale(away, intro_fx_random(in->efx, 5.0f, 14.0f)),
                            (Vector3){ intro_fx_random(in->efx, -0.8f, 0.8f), intro_fx_random(in->efx, 0.5f, 2.5f), intro_fx_random(in->efx, -0.8f, 0.8f) });
        d->axis = Vector3Normalize((Vector3){ intro_fx_random(in->efx, -1, 1), intro_fx_random(in->efx, -1, 1), 0.3f });
        d->turn = QuaternionIdentity();
        d->spin = intro_fx_random(in->efx, 8.0f, 24.0f);
        if (i % 3 == 0) intro_fx_burst(in->efx, at, 2.0f, 5, INTRO_GREEN);
    }
    sound(in, INTRO_SOUND_CHAIN_SNAPS);
}

static void move_debris(Intro *in, u64 seed, float dt)
{
    for (int i = 0; i < in->debris_count; ++i) {
        Debris *d = &in->debris[i];
        if (d->spin == 0.0f) continue;           /* at rest */
        d->vel.y -= 9.8f * dt;
        d->pos = Vector3Add(d->pos, Vector3Scale(d->vel, dt));
        d->turn = QuaternionMultiply(QuaternionFromAxisAngle(d->axis, d->spin * dt), d->turn);
        float ground = world_render_height(seed, d->pos.x, d->pos.z) + 0.01f;
        if (d->pos.y > ground) continue;
        d->pos.y = ground;
        if (d->vel.y > -1.2f) { d->spin = 0.0f; d->turn = QuaternionFromAxisAngle((Vector3){ 0, 1, 0 }, (float)i); continue; }
        d->vel = (Vector3){ d->vel.x * 0.5f, -d->vel.y * 0.35f, d->vel.z * 0.5f };
        d->spin *= 0.5f;
    }
}

static const Color EMBER = { 255, 176, 84, 255 };

/* Moves every clock on and starts what is due. */
static void run_stage(Intro *in, const SimState *s, float dt)
{
    IntroFx *efx = in->efx;
    if (in->beat >= BEAT_GIFT && in->gift < 0.0f) { in->gift = 0.0f; sound(in, INTRO_SOUND_BOOK_RISES); sound(in, INTRO_SOUND_CHAINS); }
    if (in->beat > BEAT_GIFT && in->gift < 7.5f) in->gift = 7.5f;      /* skipped past it */
    if (in->gift >= 0.0f) in->gift += dt;
    if (in->gift >= 5.3f && !in->landed) { in->landed = true; sound(in, INTRO_SOUND_BOOK_LANDS); }
    if (in->gift >= 5.6f && !in->staff_given) { in->staff_given = true; sound(in, INTRO_SOUND_STAFF); }

    if (in->beat >= BEAT_SPELL) {
        if (in->ritual <= 0.0f) { sound(in, INTRO_SOUND_FIRE_DIES); intro_fx_smoke(efx, Vector3Add(in->stage.fire, (Vector3){ 0, 0.3f, 0 }), 16.0f); }
        /* the circle follows the words, but never jumps when the line is completed early */
        const Beat *l = &SCRIPT[BEAT_SPELL];
        float spoken = in->beat > BEAT_SPELL ? 1.0f : fminf(in->line_time * SPELL_CHARS_PER_SECOND / (float)codepoint_count(l->text), 1.0f);
        in->ritual = Clamp(in->ritual + fmaxf(fminf(spoken - in->ritual, 0.6f * dt), 0.0f), 0.001f, 1.0f);
        if (in->beat > BEAT_SPELL) in->ritual = 1.0f;
    }
    while (in->rings < 3 && in->ritual >= 0.32f * (float)(in->rings + 1)) sound(in, (IntroSound)(INTRO_SOUND_RING_1 + in->rings++));
    if (in->ritual >= 0.34f) break_chain(in, 0);
    if (in->ritual >= 0.66f) break_chain(in, 1);
    if (in->ritual >= 0.72f && !in->eye_open) { in->eye_open = true; sound(in, INTRO_SOUND_EYE_OPENS); }

    if (in->beat >= BEAT_AWAKEN) {
        if (in->awake < 0.0f) {
            in->awake = 0.0f;
            sound(in, INTRO_SOUND_BURST);
            intro_fx_burst(efx, in->book.place.pos, 7.0f, 260, INTRO_GREEN);
        }
        in->awake += dt;
    }
    if (in->beat == BEAT_ANCESTORS && in->ancestors <= 0.0f) sound(in, INTRO_SOUND_ANCESTORS);
    float there = in->beat == BEAT_ANCESTORS ? 1.0f : 0.0f;
    in->ancestors = Clamp(in->ancestors + (there > in->ancestors ? dt / 2.0f : -dt / 1.2f), 0.0f, 1.0f);

    if (in->beat >= BEAT_SILENCE) {
        in->silence = in->silence < 0.0f ? 0.0f : in->silence + dt;
        in->death_frame = fminf(in->death_frame + dt * 26.0f, 120.0f);
        if (in->death_frame > 80.0f && !in->fallen) { in->fallen = true; sound(in, INTRO_SOUND_MASTER_FALLS); }
        if (in->silence > 3.2f && !in->forest_awake) { in->forest_awake = true; sound(in, INTRO_SOUND_FOREST_WAKES); }
    }

    pose_book(in);

    /* what drifts, streams and flies, in particles a second */
    Vector3 book = in->book.place.pos;
    Vector3 heart = Vector3Add(in->stage.master, (Vector3){ 0, 0.7f, 0 });
    Vector3 grip = on_stage(&in->stage, (Vector3){ -0.75f, 1.15f, 0.25f });
    if (in->gift > 0.3f && in->gift < 5.2f) intro_fx_trail(efx, book, 0.25f, 45.0f * dt, in->gift < 3.0f ? EMBER : INTRO_GREEN);
    if (in->gift > 4.7f && in->gift < 6.2f) intro_fx_stream(efx, on_stage(&in->stage, (Vector3){ 0.75f, 1.0f, -0.3f }), grip, 90.0f * dt, INTRO_GREEN);
    if (in->ritual > 0.0f && in->awake < 0.0f) {
        intro_fx_gather(efx, book, 3.2f, (40.0f + 170.0f * in->ritual) * dt, INTRO_GREEN);
        intro_fx_stream(efx, heart, book, 50.0f * in->ritual * dt, INTRO_GREEN);    /* he pays with himself */
    }
    if (in->awake >= 0.0f && in->silence < 0.0f) {
        intro_fx_runes(efx, book, (in->awake < 3.5f ? 34.0f : 7.0f) * dt);
        intro_fx_trail(efx, book, 0.3f, (in->awake < 3.5f ? 80.0f : 18.0f) * dt, INTRO_GREEN);
    }
    if (in->silence > 1.6f && in->silence < 6.5f) intro_fx_stream(efx, Vector3Add(in->stage.master, (Vector3){ 0, 0.25f, 0 }), in->staff_tip, 28.0f * dt, (Color){ 190, 235, 255, 255 });
    intro_fx_update(efx, dt);
    move_debris(in, s->world_seed, dt);
}

/* ----------------------------------------------------------------- scene */

static Camera3D film(const Intro *in, const SimState *s, float shake)
{
    const Shot *shot = &SCRIPT[in->beat].shot;
    const Stage *st = &in->stage;
    float k = smooth01(in->beat_time / shot->seconds);
    k = 0.6f * k + 0.4f * Clamp(in->beat_time / shot->seconds, 0.0f, 1.0f);    /* already moving on the cut */
    float t = in->time;
    Camera3D cam = { .up = { 0, 1, 0 }, .fovy = shot->fov, .projection = CAMERA_PERSPECTIVE };
    cam.position = on_stage(st, Vector3Lerp(shot->from, shot->to, k));
    cam.target = Vector3Lerp(on_stage(st, Vector3Lerp(shot->look_from, shot->look_to, k)), in->book.place.pos, shot->follow);
    /* a held camera breathes */
    Vector3 sway = { 0.012f * sinf(t * 0.9f), 0.010f * sinf(t * 1.3f + 1.0f), 0.012f * cosf(t * 0.7f) };
    cam.position = Vector3Add(cam.position, sway);
    /* and it trembles with the ground */
    float quake = in->awake < 0.0f ? 0.010f * in->ritual * in->ritual : 0.11f * expf(-in->awake * 1.5f);
    quake *= shake;
    cam.target = Vector3Add(cam.target, (Vector3){ quake * sinf(t * 61.0f), quake * sinf(t * 53.0f + 2.0f), quake * sinf(t * 47.0f + 4.0f) });
    float ground = world_render_height(s->world_seed, cam.position.x, cam.position.z);
    if (cam.position.y < ground + 0.35f) cam.position.y = ground + 0.35f;
    return cam;
}

/* The world shader knows one light: the camp fire, until the spell takes it. */
static void light_stage(const Intro *in, Renderer *r)
{
    float t = in->time;
    float flicker = 0.86f + 0.09f * sinf(t * 11.0f) + 0.05f * sinf(t * 23.0f);
    if (in->ritual <= 0.0f) {
        world_render_set_light(r->world, Vector3Add(in->stage.fire, (Vector3){ 0, 0.6f, 0 }), (Vector3){ 1.5f, 0.78f, 0.34f }, 1.9f * flicker);
        return;
    }
    float strength = 1.1f * smooth01(in->ritual * 1.3f);
    if (in->awake >= 0.0f) strength = 1.1f + 2.6f * expf(-in->awake * 0.8f);
    if (in->silence >= 0.0f) strength = Lerp(1.1f, 0.7f, ramp(in->silence, 0.0f, 3.0f));
    world_render_set_light(r->world, in->book.place.pos, (Vector3){ 0.55f, 1.15f, 0.68f }, strength * (0.94f + 0.06f * flicker));
}

/* Both of them and the staff, which burns away in one hand and grows in the other. */
static void draw_actors(Intro *in, Renderer *r, const SimState *s)
{
    const Stage *st = &in->stage;
    /* flat against the back cover */
    Vector3 under = Vector3Subtract(in->book.place.pos, Vector3RotateByQuaternion((Vector3){ 0, 0.11f, 0 }, in->book.place.turn));
    float g = in->gift < 0.0f ? 0.0f : in->gift;

    MagePuppet old = { .age = ELDER_AGE, .clip = MAGE_CLIP_DEATH, .staff = 1.0f - ramp(g, 4.6f, 5.6f) };
    old.frame = in->silence >= 0.0f ? in->death_frame : KNEELING + 1.5f * sinf(in->time * 1.3f);
    old.hand[0] = g < 1.6f ? under : on_stage(st, (Vector3){ 0.35f, 1.0f, 0.15f });
    old.reach[0] = 1.0f - ramp(g, 1.2f, 2.6f);
    if (in->ritual > 0.0f && in->silence < 0.0f) {      /* the last words: he reaches for the book */
        old.hand[0] = in->book.place.pos;
        old.reach[0] = 0.9f * ramp(in->ritual, 0.05f, 0.3f) * (1.0f - 0.6f * ramp(in->awake, 0.0f, 0.5f));
    }
    world_render_set_detail(r->world, 0.72f, 0.40f);
    mage_render_draw_puppet(in->master, &old, st->master, st->master_yaw, WHITE);

    MagePuppet young = { .age = (float)age_from_ticks(s->tick).years, .clip = MAGE_CLIP_IDLE, .frame = in->time * 60.0f, .loop = true };
    young.staff = ramp(g, 5.4f, 6.4f);
    young.hand[0] = under;
    young.reach[0] = ramp(g, 3.4f, 4.8f);
    if (in->ritual > 0.0f) {
        young.hand[0] = on_stage(st, (Vector3){ -0.52f, 1.20f, -0.05f });    /* the hand it tore itself out of */
        young.reach[0] = 0.8f;
    }
    if (in->silence >= 0.0f) { young.hand[0] = Vector3Lerp(young.hand[0], under, ramp(in->silence, 1.8f, 3.0f)); young.reach[0] = 1.0f; }
    in->staff_tip = Vector3Add(st->pupil, (Vector3){ 0, 1.9f, 0 });
    if (r->mage) in->staff_tip = mage_render_draw_puppet(r->mage, &young, st->pupil, st->pupil_yaw, WHITE);
}

/* Those who carried the book before: grey light in the shape of old men. */
static void draw_ancestors(Intro *in, u64 seed, Camera3D cam)
{
    if (in->ancestors <= 0.0f) return;
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    for (int i = 0; i < ANCESTORS; ++i) {
        float a = -1.15f + 2.3f * (float)i / (ANCESTORS - 1), dist = i & 1 ? 4.4f : 3.7f;
        Vector3 p = on_stage(&in->stage, (Vector3){ sinf(a) * dist, 0, -0.4f - cosf(a) * dist * 0.75f });
        p.y = world_render_height(seed, p.x, p.z) + 0.10f + 0.05f * sinf(in->time * 0.8f + (float)i);
        float here = ramp(in->ancestors, 0.09f * (float)i, 0.09f * (float)i + 0.5f);
        /* the bow is the start of the death clip: down on their knees */
        float bow = ramp(in->beat_time, 4.2f + 0.15f * (float)i, 6.2f + 0.15f * (float)i);
        MagePuppet ghost = { .age = ELDER_AGE, .clip = MAGE_CLIP_DEATH, .frame = KNEELING * bow, .staff = 1.0f };
        Color c = { 96, 200, 140, (unsigned char)(150.0f * here * (0.85f + 0.15f * sinf(in->time * 2.0f + (float)i * 1.9f))) };
        Vector3 to = Vector3Subtract(in->stage.mid, p);
        mage_render_draw_puppet(in->master, &ghost, p, atan2f(to.x, to.z), c);
        rlDrawRenderBatchActive();
        intro_fx_glow(in->efx, cam, Vector3Add(p, (Vector3){ 0, 1.1f, 0 }), 2.6f, INTRO_GREEN, 0.14f * here);
    }
    EndBlendMode();
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

/* The wood looks back. */
static void draw_watchers(Intro *in, u64 seed, Camera3D cam)
{
    if (in->silence < 2.6f) return;
    for (int i = 0; i < WATCHERS; ++i) {
        float side = -7.5f + 15.0f * (float)((i * 7) % WATCHERS) / WATCHERS, far_off = 5.5f + (float)((i * 5) % 7) * 0.9f;
        Vector3 p = on_stage(&in->stage, (Vector3){ far_off, 0, side });
        p.y = world_render_height(seed, p.x, p.z) + 0.55f + 0.28f * (float)((i * 3) % 5);
        float open = ramp(in->silence, 2.8f + 0.22f * (float)i, 3.1f + 0.22f * (float)i);
        float blink = sinf(in->time * 0.9f + (float)i * 2.7f);
        if (blink > 0.985f) open *= 0.05f;
        intro_fx_eyes(in->efx, cam, p, open, i % 5 == 0 ? (Color){ 255, 90, 60, 255 } : (Color){ 220, 235, 130, 255 });
    }
}

static void draw_light(Intro *in, const SimState *s, Camera3D cam)
{
    IntroFx *efx = in->efx;
    float t = in->time;
    Vector3 book = in->book.place.pos;
    intro_fx_begin();
    if (in->ritual > 0.0f) {
        float ring[3];
        for (int i = 0; i < 3; ++i) ring[i] = Clamp((in->ritual - 0.32f * (float)i) / 0.32f, 0.0f, 1.0f);
        float fade = in->silence < 0.0f ? 1.0f : 1.0f - ramp(in->silence, 0.5f, 3.5f);
        float flare = in->awake < 0.0f ? 0.0f : 0.8f * expf(-in->awake);
        if (fade > 0.02f) intro_fx_circle(efx, ring, flare + fade - 1.0f, t);
        intro_fx_flame(efx, cam, Vector3Add(in->stage.fire, (Vector3){ 0, 0.15f, 0 }), 0.9f, INTRO_GREEN, ramp(in->ritual, 0.15f, 0.4f) * (0.25f + 0.75f * fade), t);
    }
    else if (in->stage.no_camp) intro_fx_flame(efx, cam, Vector3Add(in->stage.fire, (Vector3){ 0, 0.15f, 0 }), 0.7f, (Color){ 255, 132, 48, 255 }, 0.9f, t);
    /* light between hand and hand while the staff goes over */
    float pass = ramp(in->gift, 4.6f, 5.4f) * (1.0f - ramp(in->gift, 6.0f, 7.2f));
    intro_fx_glow(efx, cam, on_stage(&in->stage, (Vector3){ 0.75f, 1.0f, -0.3f }), 0.9f, INTRO_GREEN, 0.7f * pass * (1.0f - ramp(in->gift, 5.4f, 6.0f)));
    intro_fx_glow(efx, cam, on_stage(&in->stage, (Vector3){ -0.75f, 1.15f, 0.25f }), 0.9f, INTRO_GREEN, 0.7f * pass);

    if (in->awake >= 0.0f) {
        float a = in->awake, shine = ramp(a, 0.05f, 0.25f) * (1.0f - ramp(a, 3.2f, 5.5f));
        intro_fx_wave(efx, 0.4f + 8.5f * a, 1.0f - a / 1.2f);
        intro_fx_wave(efx, 0.4f + 6.0f * (a - 0.35f), a > 0.35f ? 0.6f - (a - 0.35f) / 1.8f : 0.0f);
        intro_fx_beam(efx, cam, book, 26.0f, shine, t);
        intro_fx_rays(efx, cam, book, 3.4f, shine, t);
        intro_fx_glow(efx, cam, book, 3.2f, INTRO_GREEN, 0.55f * shine);
        /* it jumps over to the staff, and the crystal answers */
        if (a > 0.7f && a < 3.0f && fmodf(a, 0.24f) < 0.15f)
            for (int i = 0; i < 2; ++i) intro_fx_arc(efx, cam, book, in->staff_tip, 0.9f);
        float crystal = ramp(a, 0.7f, 1.6f) * (0.8f + 0.2f * sinf(t * 3.0f));
        intro_fx_glow(efx, cam, in->staff_tip, 0.32f, (Color){ 225, 255, 225, 255 }, 0.8f * crystal);
        intro_fx_glow(efx, cam, in->staff_tip, 1.5f, INTRO_GREEN, 0.45f * crystal);
    }
    tome_draw_glow(in->tome, &in->book, cam, t);
    intro_fx_draw(efx, cam);
    draw_watchers(in, s->world_seed, cam);
    intro_fx_end();
}

static void draw_scene(Intro *in, Renderer *r, const Game *g, const HudInfo *hud)
{
    const SimState *s = &g->curr;
    Camera3D cam = film(in, s, hud->screen_shake);

    PostFxSettings effects = hud->postfx;
    effects.gloom = in->awake < 0.0f ? 0.25f + 0.45f * in->ritual : 0.45f;
    if (in->silence >= 0.0f) effects.gloom = 0.45f + 0.25f * ramp(in->silence, 0.0f, 4.0f);
    bool use_postfx = r->postfx && postfx_wanted(&effects);
    ClearBackground(FOG);
    if (use_postfx) postfx_begin_scene(r->postfx, &effects, FOG);
    BeginMode3D(cam);
    if (use_postfx) postfx_capture_camera(r->postfx, cam.position, in->stage.mid.y, cam.fovy);
    const Daylight light = daylight_timeless();
    world_render_set_daylight(r->world, &light);
    sky_draw(r->sky, cam, &light);
    light_stage(in, r);
    world_render_set_felled(r->world, NULL, 0.0f);
    world_render_set_scars(r->world, NULL, 0.0f);
    world_render_draw(r->world, s->world_seed, cam);

    draw_actors(in, r, s);
    world_render_set_detail(r->world, 2.2f, 0.35f);
    tome_draw(in->tome, &in->book, in->time);
    for (int i = 0; i < in->debris_count; ++i) tome_draw_link(in->tome, in->debris[i].pos, in->debris[i].turn);

    world_render_set_detail(r->world, 0.72f, 0.0f);
    draw_ancestors(in, s->world_seed, cam);
    if (in->ritual <= 0.0f) world_render_draw_glow(r->world, cam);   /* the camp fire, until the spell puts it out */
    draw_light(in, s, cam);
    world_render_set_lantern(r->world, in->stage.mid, 0.0f);
    EndMode3D();
    if (use_postfx) postfx_end_scene(r->postfx, &effects);
}

/* ------------------------------------------------------------- overlay */

static void draw_dialogue(const Intro *in, const UiArt *art)
{
    int s = ui_scale();
    int W = GetScreenWidth(), H = GetScreenHeight();
    int ox = (W - 640 * s) / 2, oy = (H - 360 * s) / 2;

    /* letterbox */
    int bar = (int)(28.0f * (float)s * smooth01(in->time / 1.5f)) + oy;
    DrawRectangle(0, 0, W, bar, BLACK);
    DrawRectangle(0, H - bar, W, bar, BLACK);

    const char *hint = "Leertaste: weiter    Esc: überspringen";
    ui_text(art, hint, ox + 570 * s - ui_text_width(art, hint, 1), oy + 334 * s, 1, (Color){ 120, 112, 100, 255 });

    const Beat *l = &SCRIPT[in->beat];
    if (!l->text) return;
    if (l->spell) {              /* no panel: the words hang in the air above the circle */
        int size = ui_text_width(art, l->text, 2) <= 600 * s ? 2 : 1;
        draw_typed(art, l, (int)(in->line_time * line_speed(l)), (W - ui_text_width(art, l->text, size)) / 2, oy + 300 * s, W, size, in->time);
        return;
    }
    Rectangle box = { (float)(ox + 70 * s), (float)(oy + 252 * s), (float)(500 * s), (float)(74 * s) };
    ui_npatch(art, UI_PANEL, 20, box);
    if (l->who != NARRATOR) {
        const char *name = SPEAKER_NAMES[l->who];
        int w = ui_text_width(art, name, 1) + 36 * s;
        Rectangle plate = { box.x + 16.0f * s, box.y - 14.0f * s, (float)w, 28.0f * s };
        ui_npatch(art, UI_TITLE_PLATE, 14, plate);
        ui_text(art, name, (int)plate.x + 18 * s, (int)plate.y + 9 * s, 1, l->who == MASTER ? GLOW : LIGHT);
    }
    int visible = (int)(in->line_time * line_speed(l));
    draw_typed(art, l, visible, (int)box.x + 22 * s, (int)box.y + 20 * s, (int)box.width - 44 * s, 1, in->time);

    if (line_complete(in) && ((int)(in->time * 2.0f)) % 2 == 0)
        ui_text(art, ">", (int)(box.x + box.width) - 22 * s, (int)(box.y + box.height) - 18 * s, 1, GLOW);
}

/* ---------------------------------------------------------------- frame */

static void next_beat(Intro *in)
{
    if (in->beat + 1 < BEAT_COUNT) {
        in->beat++;
        in->beat_time = in->line_time = 0.0f;
    } else {
        in->ending = 0.001f;
    }
}

bool intro_frame(Intro *in, Renderer *r, const Game *g, const HudInfo *hud, float dt)
{
    world_render_set_voxels(r->world, hud->voxels);
    in->time += dt;
    in->beat_time += dt;
    in->line_time += dt;

    bool pad = IsGamepadAvailable(0);
    bool skip = IsKeyPressed(KEY_ESCAPE) || (pad && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_MIDDLE_RIGHT));
    bool next = IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) ||
                IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || (pad && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    if (in->ending > 0.0f) {
        in->ending += dt;
    } else if (skip) {
        in->ending = 0.001f;
    } else if (next && in->time > 0.5f && (SCRIPT[in->beat].text || in->beat_time > 1.0f)) {   /* a hasty press does not cut a picture short */
        if (line_complete(in)) next_beat(in);
        else in->line_time = 1000.0f;            /* show the whole line */
    } else if (!SCRIPT[in->beat].text && in->beat_time >= SCRIPT[in->beat].shot.seconds) {
        next_beat(in);
    }

    run_stage(in, &g->curr, dt);
    draw_scene(in, r, g, hud);
    if (in->awake >= 0.0f && in->awake < 1.2f) {
        float flash = expf(-in->awake * 4.5f);
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), ColorAlpha((Color){ 200, 255, 210, 255 }, flash * 0.85f));
    }
    draw_dialogue(in, &r->ui);

    float black = fmaxf(1.0f - in->time / FADE_SECONDS, in->ending / FADE_SECONDS);
    if (black > 0.0f) DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), ColorAlpha(BLACK, fminf(black, 1.0f)));
    return in->ending < FADE_SECONDS;
}
