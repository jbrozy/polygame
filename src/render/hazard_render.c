#include "hazard_render.h"
#include "figure_render.h"
#include "mesh_build.h"

#include <math.h>
#include <raymath.h>

typedef enum PartKind { PART_SPIKE, PART_RIB, PART_GRAVE, PART_SWORD, PART_SAC, PART_STONE, PART_ROCK, PART_ROOT, PART_SCALE, PART_BARK, PART_BELL, PART_COUNT } PartKind;

static struct { bool loaded; Model model[PART_COUNT]; FigurePart part[PART_COUNT]; } pieces;

/* ------------------------------------------------------------------ shapes */

/* A tapering, bending thing: `steps` boxes from the ground up, each shifted by
 * the bend (metres at the tip) and as thick as the taper leaves it. */
static void horn(MeshBuild *b, Vector3 foot, float tall, float thick, Vector2 bend, float curl, int steps, Color c)
{
    for (int i = 0; i < steps; ++i) {
        const float k = ((float)i + 0.5f) / (float)steps, w = thick * (1.0f - 0.82f * k * k), s = powf(k, curl);
        mb_box(b, (Vector3){ foot.x + bend.x * s, foot.y + tall * (float)i / (float)steps, foot.z + bend.y * s },
               0.3f * (float)i, w, w, tall / (float)steps * 1.12f, ColorBrightness(c, -0.22f + 0.26f * k));
    }
}

static void build_piece(MeshBuild *b, PartKind piece)
{
    const Color BONE = { 176, 162, 126, 255 }, EARTH = { 58, 44, 32, 255 }, STONE = { 88, 86, 84, 255 }, IRON = { 92, 92, 98, 255 };
    const Color SAC = { 122, 78, 66, 255 }, VEIN = { 88, 26, 34, 255 }, PUS = { 150, 142, 62, 255 }, SLATE = { 58, 60, 74, 255 };
    const Color RUNE = { 148, 188, 240, 255 }, ROOT = { 74, 54, 36, 255 }, SCALE = { 30, 52, 50, 255 }, MOSS = { 62, 74, 34, 255 };
    switch (piece) {
    case PART_SPIKE:
        horn(b, (Vector3){ 0, -0.2f, 0 }, 2.1f, 0.16f, (Vector2){ 0.12f, 0.35f }, 1.8f, 14, BONE);
        for (int i = 0; i < 5; ++i) {
            const float a = 1.2566f * (float)i + 0.4f, t = 0.75f + 0.35f * (float)((i * 3) % 5) / 4.0f;
            horn(b, (Vector3){ sinf(a) * 0.38f, -0.2f, cosf(a) * 0.38f }, t, 0.10f, (Vector2){ sinf(a) * 0.45f, cosf(a) * 0.45f }, 1.5f, 8, BONE);
        }
        break;
    case PART_RIB:        /* leans in over whoever stands behind it (-z) */
        horn(b, (Vector3){ 0, -0.3f, 0.1f }, 3.0f, 0.17f, (Vector2){ 0, -1.3f }, 2.6f, 20, BONE);
        horn(b, (Vector3){ 0.1f, -0.2f, 0.2f }, 0.6f, 0.13f, (Vector2){ 0.25f, 0.2f }, 1.2f, 5, BONE);
        break;
    case PART_GRAVE: {
        for (int i = 0; i < 16; ++i) {      /* the earth heaped around an open hole */
            const float a = 2.0f * PI * (float)i / 16.0f;
            mb_box(b, (Vector3){ sinf(a) * 0.62f, -0.12f, cosf(a) * 0.98f }, a, 0.15f, 0.17f, 0.24f + 0.14f * (float)((i * 7) % 5) / 4.0f, ColorBrightness(EARTH, -0.1f * (float)(i % 3)));
        }
        mb_box(b, (Vector3){ 0, -0.1f, 0 }, 0, 0.9f, 0.55f, 0.13f, (Color){ 8, 7, 7, 255 });
        mb_box(b, (Vector3){ 0.04f, -0.1f, -1.22f }, 0.12f, 0.09f, 0.42f, 1.05f, STONE);
        mb_box(b, (Vector3){ 0.05f, 0.9f, -1.22f }, 0.12f, 0.08f, 0.31f, 0.18f, STONE);
        mb_box(b, (Vector3){ 0.06f, 1.05f, -1.22f }, 0.12f, 0.07f, 0.17f, 0.12f, STONE);
        mb_box(b, (Vector3){ 0.02f, 0.42f, -1.12f }, 0.12f, 0.02f, 0.05f, 0.42f, ColorBrightness(STONE, -0.6f));      /* a cross worn into it */
        mb_box(b, (Vector3){ 0.02f, 0.64f, -1.12f }, 0.12f, 0.02f, 0.16f, 0.09f, ColorBrightness(STONE, -0.6f));
        break;
    }
    case PART_SWORD:      /* point down at the origin: a great blade, notched and rusted */
        for (int i = 0; i < 12; ++i)
            mb_box(b, (Vector3){ 0, 0.13f * (float)i, 0 }, 0, 0.014f + 0.004f * (float)(i % 2), i == 0 ? 0.03f : i == 1 ? 0.06f : 0.085f - 0.012f * (float)(i % 3 == 1), 0.135f, i % 4 == 2 ? (Color){ 104, 72, 48, 255 } : IRON);
        mb_box(b, (Vector3){ 0, 1.55f, 0 }, 0, 0.035f, 0.30f, 0.07f, (Color){ 150, 118, 58, 255 });
        mb_box(b, (Vector3){ 0, 1.62f, 0 }, 0, 0.028f, 0.028f, 0.34f, (Color){ 52, 34, 26, 255 });
        mb_box(b, (Vector3){ 0, 1.95f, 0 }, 0.785f, 0.05f, 0.05f, 0.09f, (Color){ 150, 118, 58, 255 });
        break;
    case PART_SAC: {      /* wet skin over something that turns, held by veins */
        #define SAC_RADIUS(k) (0.62f * sqrtf(fmaxf(0.02f, sinf(PI * (0.16f + 0.80f * powf((k), 1.25f))))))
        for (int i = 0; i < 16; ++i) {
            const float k = (float)i / 16.0f;
            mb_cylinder(b, (Vector3){ 0.06f * sinf(k * 5.0f), 1.35f * k - 0.05f, 0.05f * cosf(k * 4.0f) }, SAC_RADIUS(k), SAC_RADIUS(k + 0.0625f), 0.095f, 12, ColorBrightness(SAC, 0.16f * k - 0.10f + 0.03f * (float)(i % 2)));
        }
        for (int i = 0; i < 7; ++i) for (int j = 0; j < 9; ++j) {      /* the veins climb over it */
            const float k = (float)j / 9.0f, a = 0.898f * (float)i + 0.5f * sinf(k * 4.0f + (float)i), r = SAC_RADIUS(k) + 0.01f;
            mb_box(b, (Vector3){ 0.06f * sinf(k * 5.0f) + sinf(a) * r, 1.35f * k - 0.05f, 0.05f * cosf(k * 4.0f) + cosf(a) * r }, a, 0.045f - 0.025f * k, 0.05f, 0.17f, ColorBrightness(VEIN, 0.1f * k));
        }
        for (int i = 0; i < 11; ++i) {                                /* blisters */
            const float k = 0.22f + 0.055f * (float)((i * 5) % 11), a = 2.4f * (float)i, r = SAC_RADIUS(k), w = 0.05f + 0.035f * (float)(i % 3);
            mb_box(b, (Vector3){ sinf(a) * r, 1.35f * k - w, cosf(a) * r }, a, w, w, 2.0f * w, ColorBrightness(PUS, -0.1f * (float)(i % 2)));
        }
        for (int i = 0; i < 6; ++i) {                                 /* and roots in the mud */
            const float a = 1.047f * (float)i;
            horn(b, (Vector3){ sinf(a) * 0.55f, -0.02f, cosf(a) * 0.55f }, 0.09f, 0.07f, (Vector2){ sinf(a) * 0.55f, cosf(a) * 0.55f }, 1.0f, 6, VEIN);
        }
        #undef SAC_RADIUS
        break;
    }
    case PART_STONE:
        for (int i = 0; i < 6; ++i)
            mb_box(b, (Vector3){ 0.05f * sinf((float)i * 1.9f), 0.36f * (float)i - 0.25f, 0.04f * cosf((float)i * 2.3f) }, 0.09f * (float)i, 0.24f - 0.018f * (float)i, 0.34f - 0.034f * (float)i, 0.38f, ColorBrightness(SLATE, -0.08f * (float)(i % 3)));
        for (int side = -1; side <= 1; side += 2) {      /* a crooked rune on either face */
            const float z = 0.235f * (float)side;
            mb_box(b, (Vector3){ 0.02f, 0.55f, z }, 0, 0.03f, 0.025f, 0.85f, RUNE);
            mb_box(b, (Vector3){ 0.09f, 1.12f, z }, 0, 0.03f, 0.08f, 0.05f, RUNE);
            mb_box(b, (Vector3){ -0.06f, 0.82f, z }, 0, 0.03f, 0.08f, 0.05f, RUNE);
        }
        break;
    case PART_ROCK:       /* centred on the origin: it tumbles */
        for (int i = 0; i < 9; ++i) {
            const float y = -1.0f + 2.0f * ((float)i + 0.5f) / 9.0f, r = sqrtf(1.0f - y * y);
            mb_cylinder(b, (Vector3){ 0, y - 0.115f, 0 }, r, r, 0.23f, 11, ColorBrightness(STONE, -0.3f));
        }
        for (int i = 0; i < 64; ++i) {      /* knobs and broken edges all over it */
            const float y = 1.0f - 2.0f * ((float)i + 0.5f) / 64.0f, r = sqrtf(1.0f - y * y), a = 2.39996f * (float)i;
            const float w = 0.15f + 0.05f * (float)((i * 7) % 5), h = 0.22f + 0.07f * (float)((i * 3) % 5), out = 0.90f + 0.05f * (float)((i * 11) % 4);
            mb_box(b, (Vector3){ sinf(a) * r * out, y * out - 0.5f * h, cosf(a) * r * out }, 0.35f * (float)(i % 5), w, w * 0.9f, h,
                   (i * 13) % 17 < 3 && y > -0.2f ? MOSS : ColorBrightness(STONE, 0.06f - 0.09f * (float)((i * 5) % 4)));
        }
        break;
    case PART_ROOT:       /* a claw of roots, closing */
        for (int i = 0; i < 5; ++i) {
            const float a = 1.2566f * (float)i, t = 0.8f + 0.45f * (float)((i * 2) % 5) / 4.0f;
            horn(b, (Vector3){ sinf(a) * 0.5f, -0.2f, cosf(a) * 0.5f }, t, 0.085f, (Vector2){ -sinf(a) * 0.40f, -cosf(a) * 0.40f }, 2.5f, 9, ROOT);
        }
        break;
    case PART_SCALE:      /* a length of the Wyrm's back, along x */
        for (int i = 0; i < 5; ++i) {
            const float k = 2.0f * (float)i / 4.0f - 1.0f, w = 0.46f * sqrtf(1.0f - 0.55f * k * k);
            mb_box(b, (Vector3){ 0, 0.42f * (k + 1.0f) - 0.25f, 0 }, 0.5f * PI, 0.62f, w, 0.23f, ColorBrightness(SCALE, 0.10f * k));
        }
        for (int i = 0; i < 3; ++i) mb_box(b, (Vector3){ 0.4f * (float)(i - 1), 0.66f, 0 }, 0.5f * PI, 0.09f, 0.05f, 0.22f, (Color){ 74, 96, 84, 255 });
        break;
    case PART_BARK:       /* a slab, its outside towards +z */
        for (int i = 0; i < 4; ++i)
            mb_box(b, (Vector3){ 0.26f * ((float)i - 1.5f), -0.04f * (float)((i * 3) % 4), 0 }, 0, 0.09f + 0.025f * (float)(i % 2), 0.12f, 1.35f - 0.12f * (float)((i * 5) % 4), ColorBrightness(ROOT, -0.12f * (float)(i % 2)));
        mb_box(b, (Vector3){ 0.1f, 0.75f, 0.09f }, 0, 0.05f, 0.24f, 0.22f, MOSS);
        break;
    case PART_BELL: {     /* hangs from the origin, cracked and green with age */
        static const float RADIUS[9] = { 0.86f, 0.76f, 0.69f, 0.64f, 0.60f, 0.57f, 0.53f, 0.44f, 0.26f };
        const Color BRONZE = { 112, 88, 48, 255 }, VERDIGRIS = { 66, 96, 78, 255 };
        for (int i = 0; i < 9; ++i) mb_cylinder(b, (Vector3){ 0, -1.65f + 0.15f * (float)i, 0 }, RADIUS[i], RADIUS[i] * 0.96f, 0.16f, 14, i == 1 || i == 6 ? ColorBrightness(BRONZE, 0.25f) : i % 3 == 2 ? VERDIGRIS : BRONZE);
        mb_box(b, (Vector3){ 0, -0.32f, 0 }, 0, 0.08f, 0.20f, 0.32f, BRONZE);
        mb_box(b, (Vector3){ 0, -1.95f, 0 }, 0.4f, 0.13f, 0.13f, 0.34f, (Color){ 40, 38, 40, 255 });      /* the clapper */
        mb_box(b, (Vector3){ 0.16f, -1.6f, 0.76f }, 0.2f, 0.02f, 0.05f, 0.7f, (Color){ 20, 16, 12, 255 });
        break;
    }
    default: break;
    }
}

void hazard_render_load(Shader fog)
{
    for (int i = 0; i < PART_COUNT; ++i) {
        MeshBuild b = { 0 };
        build_piece(&b, (PartKind)i);
        pieces.model[i] = mb_finish(&b, fog);
        pieces.part[i]  = (FigurePart){ .facets = &pieces.model[i] };
    }
    pieces.loaded = true;
}

void hazard_render_unload(void)
{
    if (!pieces.loaded) return;
    for (int i = 0; i < PART_COUNT; ++i) {
        figure_part_free(&pieces.part[i]);
        UnloadModel(pieces.model[i]);
    }
    pieces.loaded = false;
}

/* ----------------------------------------------------------------- placing */

static float land(const Vfx *v, float x, float y, float z) { return vfx_land(v, x, y, z) - 0.06f; }
static float spring_out(float t) { return t <= 0.0f ? 0.0f : 1.0f - expf(-t * 22.0f) * cosf(t * 38.0f); }   /* up, past it, and back */

static Matrix stand(Vector3 at, float yaw, float scale)
{
    return MatrixMultiply(MatrixMultiply(MatrixScale(scale, scale, scale), MatrixRotateY(yaw)), MatrixTranslate(at.x, at.y, at.z));
}

static void put(PartKind piece, const Culler *culler, Matrix m, bool struck) { figure_draw(&pieces.part[piece], culler, m, struck ? (Color){ 255, 170, 150, 255 } : WHITE); }

static void put_sword(const Culler *culler, Vector3 at, Vector3 point)
{
    const Matrix turn = QuaternionToMatrix(QuaternionFromVector3ToVector3((Vector3){ 0, -1, 0 }, Vector3Normalize(point)));
    put(PART_SWORD, culler, MatrixMultiply(MatrixMultiply(MatrixTranslate(0, -0.8f, 0), turn), MatrixTranslate(at.x, at.y, at.z)), false);
}

static void draw_coil(const Entity *z, const HazardView *h, const Vfx *v, const Culler *culler, float time)
{
    const float r = fx_to_float(hazard_ring_radius(z)), rise = h->armed ? 1.0f : h->arming;
    const int n = (int)Clamp(2.0f * PI * r / 1.0f, 12.0f, 48.0f);
    for (int i = 0; i < n; ++i) {
        const float a = 2.0f * PI * (float)i / (float)n + time * 0.9f;      /* it slides along itself */
        Vector3 p = { h->pos.x + sinf(a) * r, 0, h->pos.z + cosf(a) * r };
        p.y = land(v, p.x, h->pos.y, p.z) - 0.75f * (1.0f - rise) + 0.10f * sinf(a * 5.0f + time * 6.0f);
        put(PART_SCALE, culler, stand(p, a, 1.0f), false);
    }
}

static void draw_one(const SimState *s, const Entity *z, const HazardView *h, const Vfx *v, const Culler *culler, float time)
{
    const bool struck = z->hit_flash_ticks > 0;
    const float ground = land(v, h->pos.x, h->pos.y, h->pos.z), sink = Clamp(h->left * 4.0f, 0.0f, 1.0f);
    const Vector3 at = { h->pos.x, ground, h->pos.z };
    switch ((HazardKind)z->spell) {
    case HAZARD_BONE_SPIKE:
        if (!h->armed) break;
        put(PART_SPIKE, culler, stand((Vector3){ at.x, ground - 2.0f * (1.0f - spring_out(h->age) * sink), at.z }, h->yaw + (float)(z->id % 7u), h->radius > 2.0f ? 1.4f : 1.0f), false);
        for (int i = 0; h->radius > 2.0f && i < 6; ++i) {      /* the floor of the cage */
            const float a = 1.047f * (float)i, x = at.x + sinf(a) * 1.7f, y = at.z + cosf(a) * 1.7f;
            put(PART_SPIKE, culler, stand((Vector3){ x, land(v, x, h->pos.y, y) - 2.0f * (1.0f - spring_out(h->age - 0.02f * (float)i) * sink), y }, a, 0.9f), false);
        }
        break;
    case HAZARD_BONE_RIB: {
        const float rise = h->armed ? sink : h->arming * h->arming;
        put(PART_RIB, culler, stand((Vector3){ at.x, ground - 2.8f * (1.0f - rise), at.z }, h->yaw, 1.0f), struck);
        break;
    }
    case HAZARD_GRAVE: {
        const float rise = h->armed ? sink : Clamp(h->arming * 2.5f, 0.0f, 1.0f), shake = h->armed ? 0.0f : 0.03f * h->arming * sinf(time * 47.0f);
        put(PART_GRAVE, culler, stand((Vector3){ at.x + shake, ground - 1.2f * (1.0f - rise), at.z }, h->yaw, 1.0f), false);
        break;
    }
    case HAZARD_BLADE: {   /* they turn on their prey before they fly */
        const Entity *prey = NULL;
        for (u32 i = 0; i < s->entity_count; ++i) if (s->entities[i].id == z->target_id) prey = &s->entities[i];
        Vector3 aim = { 0, -1, 0 };
        if (prey) aim = Vector3Normalize(Vector3Subtract((Vector3){ fx_to_float(prey->pos.x), fx_to_float(prey->pos.y) + 0.9f, fx_to_float(prey->pos.z) }, h->pos));
        const float k = Clamp((h->arming - 0.55f) / 0.3f, 0.0f, 1.0f);
        put_sword(culler, h->pos, Vector3Lerp((Vector3){ 0, -1, 0 }, aim, k * k * (3.0f - 2.0f * k)));
        break;
    }
    case HAZARD_EGG: {
        const float grow = h->armed ? 1.0f : 0.2f + 0.8f * h->arming, late = h->armed ? Clamp(1.0f - h->left / 1.6f, 0.0f, 1.0f) : 0.0f;
        put(PART_SAC, culler, stand(at, h->yaw, grow * (1.0f + (0.03f + 0.07f * late) * sinf(time * (3.0f + 16.0f * late)))), struck);
        break;
    }
    case HAZARD_HEX_STONE:
        put(PART_STONE, culler, stand((Vector3){ at.x, ground - 2.2f * (1.0f - (h->armed ? sink : Clamp(h->arming * 1.6f, 0.0f, 1.0f))), at.z }, h->yaw, 1.0f), struck);
        break;
    case HAZARD_BOULDER: {
        Vector3 p = { at.x, ground + 1.1f, at.z };
        float spin = time * 6.0f;
        if (!h->armed) {
            const BossBody *b = vfx_body(v, MOB_ELDER_TROLL, h->home);
            const Vector3 thrown = b ? Vector3Lerp(b->hand[0], b->hand[1], 0.5f) : h->home;
            p = Vector3Lerp(h->arming < 0.25f ? Vector3Lerp(thrown, h->home, 4.0f * h->arming) : h->home, p, h->arming);
            p.y += 5.0f * sinf(h->arming * PI) * (1.0f - 0.4f * h->arming);
        } else spin = 9.5f * h->age / 1.1f;
        put(PART_ROCK, culler, MatrixMultiply(MatrixMultiply(MatrixRotateX(spin), MatrixRotateY(h->yaw)), MatrixTranslate(p.x, p.y, p.z)), false);
        break;
    }
    case HAZARD_ROOTS: {
        if (!h->armed) break;
        const int n = 9;
        for (int i = 0; i < n; ++i) {
            const Vector3 q = Vector3Lerp(h->pos, h->home, ((float)i + 1.2f) / ((float)n + 0.7f));
            const float up = spring_out(h->age - 0.012f * (float)i) * sink;
            put(PART_ROOT, culler, stand((Vector3){ q.x, land(v, q.x, q.y, q.z) - 1.2f * (1.0f - up), q.z }, (float)i * 1.9f + (float)z->id, 1.0f), false);
        }
        break;
    }
    case HAZARD_SNARE:     /* the first crooked fingers show in the warning, then the fist closes */
        if (!figure_part_ready(&pieces.part[PART_ROOT], 0.0f)) break;
        for (int i = 0; i < 6; ++i) {
            const float a = 1.047f * (float)i + (float)(z->id % 7u), r = i ? 0.72f * h->radius : 0.0f;
            const float x = at.x + sinf(a) * r, y = at.z + cosf(a) * r;
            const float up = h->armed ? 0.25f + 0.75f * spring_out(h->age - 0.012f * (float)i) * sink : 0.25f * h->arming * h->arming;
            put(PART_ROOT, culler, stand((Vector3){ x, land(v, x, h->pos.y, y) - 1.25f * (1.0f - up * sink), y }, a, i ? 0.8f : 1.0f), false);
        }
        break;
    case HAZARD_ORDER: {   /* it comes down over his crown, and swings into each toll */
        const float p = h->armed ? 1.0f : h->arming, swing = 0.5f * p * cosf(PI * 2.0f * hazard_toll(z, h));
        put(PART_BELL, culler, MatrixMultiply(MatrixMultiply(MatrixRotateX(swing), MatrixRotateY(h->yaw)), MatrixTranslate(h->pos.x, h->pos.y + 5.5f + 3.0f * (1.0f - p) * (1.0f - p), h->pos.z)), false);
        break;
    }
    case HAZARD_COIL: draw_coil(z, h, v, culler, time); break;
    default: break;
    }
}

/* What a boss holds or wears while a move lasts. */
static void draw_worn(const SimState *prev, const Entity *m, const Vfx *v, const Culler *culler, float alpha, float time)
{
    const bool lifts = m->ai_state == AI_WINDUP && m->boss_move == TROLL_BOULDER;
    const bool bark  = m->ai_state == AI_ACT && m->boss_move == TROLL_BARKSKIN;
    if (!lifts && !bark) return;
    const HazardView h = hazard_view(prev, m, alpha);      /* it knows where between two ticks a thing is */
    const float tall = fx_to_float(m->height);
    if (lifts) {
        const float total = (float)sim_mob_windup_ticks(m), p = 1.0f - Clamp(((float)m->timer_ticks - alpha) / total, 0.0f, 1.0f);
        const float k = Clamp((p - 0.25f) / 0.4f, 0.0f, 1.0f);
        const float yaw = angle_to_radians(m->yaw);
        const BossBody *b = vfx_body(v, (MobKind)m->mob_kind, h.pos);
        const Vector3 low = { h.pos.x + sinf(yaw) * 1.6f, h.pos.y - 1.0f, h.pos.z + cosf(yaw) * 1.6f };
        const Vector3 held = b ? Vector3Lerp(b->hand[0], b->hand[1], 0.5f) : (Vector3){ h.pos.x, h.pos.y + tall, h.pos.z };
        const Vector3 at = Vector3Lerp(low, (Vector3){ held.x, held.y + 0.7f, held.z }, k);
        put(PART_ROCK, culler, stand(at, yaw, 1.0f), false);
        return;
    }
    const float left = m->ward_max > 0 ? (float)m->ward / (float)m->ward_max : 0.0f;
    const int slabs = 18, whole = (int)ceilf(left * (float)slabs);
    for (int i = 0; i < whole; ++i) {      /* fewer slabs the closer it is to breaking */
        const int row = i % 3, col = i / 3;
        const float a = 2.0f * PI * ((float)col + 0.33f * (float)row) / 6.0f + time * 0.25f, r = 1.55f + 0.05f * sinf(time * 3.0f + (float)i) - 0.22f * (float)row;
        put(PART_BARK, culler, stand((Vector3){ h.pos.x + sinf(a) * r, h.pos.y + 0.5f + 1.35f * (float)row, h.pos.z + cosf(a) * r }, a, 1.0f), m->hit_flash_ticks > 0);
    }
}

/* A spike stands for less than half a second: its voxels have to be there before
 * it is. So the first move of a boss has all of the pieces made. */
static void carve_ahead(void)
{
    for (int i = 0; i < PART_COUNT; ++i) figure_part_ready(&pieces.part[i], 0.0f);
}

void hazard_render_draw(const SimState *prev, const SimState *s, const Vfx *v, const Culler *culler, float alpha, float time)
{
    if (!pieces.loaded) return;
    figure_begin();
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind == ENTITY_HAZARD) {
            const HazardView h = hazard_view(prev, e, alpha);
            draw_one(s, e, &h, v, culler, time);
        } else if (e->kind == ENTITY_MOB) {
            if (e->boss_move) carve_ahead();
            draw_worn(prev, e, v, culler, alpha, time);
        }
        else if (hazard_is_blade(e)) {
            const HazardView h = hazard_view(prev, e, alpha);
            put_sword(culler, h.pos, (Vector3){ fx_to_float(e->vel.x), fx_to_float(e->vel.y), fx_to_float(e->vel.z) });
        }
    }
    figure_end();
}
