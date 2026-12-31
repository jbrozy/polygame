#include "villager_props.h"
#include "figure_render.h"
#include "mesh_build.h"

#include <math.h>
#include <raymath.h>

/* Water and herbs are missing: the bucket and the basket are tools (person_render.h). */
static const PersonHold HOLDS[CARRY_COUNT] = {
    [CARRY_GRAIN]  = PERSON_HOLD_SHOULDER, [CARRY_PLANKS] = PERSON_HOLD_SHOULDER, [CARRY_WOOD] = PERSON_HOLD_ARMS, [CARRY_CLOTH] = PERSON_HOLD_ARMS,
    [CARRY_BUNDLE] = PERSON_HOLD_BACK,     [CARRY_MUG]    = PERSON_HOLD_FIST,     [CARRY_TOOLS] = PERSON_HOLD_FIST,
};

static struct { bool loaded; Model model[CARRY_COUNT]; FigurePart part[CARRY_COUNT]; Model board_model; FigurePart board; } props;

/* The notice board by the well: two crooked posts, a weathered board under
 * a little roof, slips pinned all over it. Its foot is at the origin, its
 * face looks along +z. */
static Model build_board(Shader fog)
{
    MeshBuild b = { 0 };
    const Color POST = { 70, 52, 38, 255 }, BOARD = { 104, 80, 56, 255 }, ROOF = { 58, 46, 40, 255 }, PAPER = { 206, 194, 160, 255 }, OLD = { 168, 152, 116, 255 };
    /* mb_box: the middle of the bottom, a turn, half the length along x, half the width along z, the height */
    mb_box(&b, (Vector3){ -0.62f, 0.0f, 0 }, 0.03f, 0.05f, 0.05f, 1.9f, POST);
    mb_box(&b, (Vector3){ 0.6f, 0.0f, 0.01f }, -0.04f, 0.05f, 0.05f, 1.86f, POST);
    mb_box(&b, (Vector3){ 0, 1.05f, 0.04f }, 0.0f, 0.6f, 0.025f, 0.72f, BOARD);
    mb_box(&b, (Vector3){ 0.03f, 1.86f, 0.0f }, 0.04f, 0.74f, 0.16f, 0.04f, ROOF);
    static const float SLIP[][4] = { { -0.36f, 1.44f, 0.12f, 0.2f }, { -0.1f, 1.46f, 0.1f, 0.24f }, { 0.22f, 1.42f, 0.13f, 0.18f },
                                     { -0.3f, 1.12f, 0.1f, 0.26f }, { 0.04f, 1.16f, 0.12f, 0.2f }, { 0.36f, 1.1f, 0.09f, 0.24f } };
    for (int k = 0; k < 6; ++k)
        mb_box(&b, (Vector3){ SLIP[k][0], SLIP[k][1], 0.068f }, 0.0f, SLIP[k][2], 0.004f, SLIP[k][3], k % 3 == 1 ? OLD : PAPER);
    return mb_finish(&b, fog);
}

static Model build(Carry c, Shader fog)
{
    MeshBuild b = { 0 };
    const Color SACK = { 168, 146, 102, 255 }, BARK = { 92, 66, 44, 255 }, WOOD = { 150, 112, 70, 255 };
    const Color IRON = { 70, 70, 74, 255 }, OAK = { 118, 84, 52, 255 }, CLOTH = { 120, 70, 54, 255 }, STRAP = { 60, 44, 34, 255 };
    switch (c) {
    case CARRY_GRAIN: { /* a fat sack that sags over the shoulder, tied behind */
        static const float RING[7][3] = { { -0.19f, 0.07f, 0.09f }, { -0.15f, 0.10f, 0.15f }, { -0.09f, 0.12f, 0.19f }, { -0.02f, 0.125f, 0.20f }, { 0.05f, 0.11f, 0.17f }, { 0.10f, 0.08f, 0.12f }, { 0.13f, 0.05f, 0.07f } };   /* foot, half width, half length */
        for (int k = 0; k < 6; ++k) {
            const float h = RING[k + 1][0] - RING[k][0];
            const Color c = ColorBrightness(SACK, -0.34f + 0.05f * (float)k + (k & 1 ? 0.03f : 0.0f));
            mb_box(&b, (Vector3){ 0, RING[k][0], 0 }, 0.0f, RING[k][2] * 0.72f, RING[k][1], h, c);
            mb_box(&b, (Vector3){ 0, RING[k][0], 0 }, 0.0f, RING[k][2], RING[k][1] * 0.72f, h, ColorBrightness(c, -0.06f));
        }
        mb_box(&b, (Vector3){ 0, -0.06f, -0.22f }, 0.0f, 0.03f, 0.035f, 0.08f, STRAP);
        mb_box(&b, (Vector3){ 0, -0.08f, -0.27f }, 0.0f, 0.03f, 0.06f, 0.12f, ColorBrightness(SACK, -0.22f));
        break;
    }
    case CARRY_WOOD:    /* three logs across the arms */
        for (int k = 0; k < 3; ++k) {
            float y = (float)(k / 2) * 0.09f, x = (float)(k % 2) * 0.1f - 0.05f + (k == 2 ? 0.05f : 0.0f);
            mb_box(&b, (Vector3){ x, y, 0 }, 0.5f * PI + 0.08f * (float)k, 0.28f, 0.045f, 0.09f, k == 1 ? WOOD : BARK);
        }
        break;
    case CARRY_MUG:     /* held upright in the fist */
        mb_box(&b, (Vector3){ 0, -0.06f, 0.03f }, 0.0f, 0.04f, 0.04f, 0.1f, OAK);
        mb_box(&b, (Vector3){ 0, 0.035f, 0.03f }, 0.0f, 0.032f, 0.032f, 0.01f, (Color){ 230, 214, 170, 255 });   /* the head on the beer */
        break;
    case CARRY_PLANKS:  /* two planks over the shoulder, along the way */
        mb_box(&b, (Vector3){ 0, 0.0f, 0 }, 0.0f, 0.9f, 0.1f, 0.025f, WOOD);
        mb_box(&b, (Vector3){ 0, 0.025f, 0.02f }, 0.03f, 0.85f, 0.1f, 0.025f, (Color){ 138, 102, 64, 255 });
        break;
    case CARRY_CLOTH:   /* a rolled bolt of cloth in both arms */
        mb_box(&b, (Vector3){ 0, 0.02f, 0 }, 0.5f * PI, 0.3f, 0.08f, 0.08f, (Color){ 104, 112, 138, 255 });
        mb_box(&b, (Vector3){ 0.16f, 0.02f, 0 }, 0.5f * PI, 0.02f, 0.085f, 0.085f, (Color){ 84, 90, 112, 255 });
        break;
    case CARRY_TOOLS:   /* a new hoe or axe head and a haft, in the fist */
        mb_box(&b, (Vector3){ 0, -0.05f, 0.04f }, 0.0f, 0.018f, 0.018f, 0.42f, OAK);
        mb_box(&b, (Vector3){ 0, 0.36f, 0.08f }, 0.0f, 0.02f, 0.07f, 0.05f, IRON);
        break;
    case CARRY_BUNDLE:  /* everything they own, on the back: a roll over a pack, strapped */
        for (int k = 0; k < 4; ++k) {
            const float in = k == 0 || k == 3 ? 0.03f : 0.0f;
            mb_box(&b, (Vector3){ 0, -0.24f + 0.09f * (float)k, 0 }, 0.0f, 0.10f - in * 0.7f, 0.17f - in, 0.09f, ColorBrightness(CLOTH, k & 1 ? -0.18f : -0.26f));
        }
        mb_box(&b, (Vector3){ 0, 0.13f, 0 }, 0.0f, 0.065f, 0.22f, 0.13f, ColorBrightness(SACK, -0.38f));
        mb_box(&b, (Vector3){ 0, 0.15f, 0 }, 0.0f, 0.045f, 0.225f, 0.14f, ColorBrightness(SACK, -0.3f));
        for (int k = -1; k <= 1; k += 2) mb_box(&b, (Vector3){ 0.1f * (float)k, -0.25f, 0 }, 0.0f, 0.108f, 0.014f, 0.53f, STRAP);
        break;
    default: break;
    }
    return mb_finish(&b, fog);
}

void villager_props_load(Shader fog)
{
    for (int c = CARRY_NONE + 1; c < CARRY_COUNT; ++c) {
        if (c == CARRY_WATER || c == CARRY_HERBS) continue;
        props.model[c] = build((Carry)c, fog);
        props.part[c] = (FigurePart){ .facets = &props.model[c] };
    }
    props.board_model = build_board(fog);
    props.board = (FigurePart){ .facets = &props.board_model };
    props.loaded = true;
}

void villager_props_unload(void)
{
    if (!props.loaded) return;
    for (int c = CARRY_NONE + 1; c < CARRY_COUNT; ++c) { figure_part_free(&props.part[c]); if (props.model[c].meshCount) UnloadModel(props.model[c]); }
    figure_part_free(&props.board);
    UnloadModel(props.board_model);
    props.loaded = false;
}

void villager_props_draw(const Person *who, Carry carry, const Culler *culler)
{
    if (!props.loaded || !props.part[carry].facets) return;
    figure_begin();
    figure_draw(&props.part[carry], culler, person_hold(who, HOLDS[carry]), WHITE);
    figure_end();
}

void villager_props_draw_board(const Culler *culler, Matrix world)
{
    if (!props.loaded) return;
    figure_begin();
    figure_draw(&props.board, culler, world, WHITE);
    figure_end();
}
