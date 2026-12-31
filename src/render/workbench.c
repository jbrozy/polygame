#include "workbench.h"
#include "figure_render.h"
#include "mesh_build.h"
#include "world_render.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>

/* +z faces the middle of the camp, like the settlers. */
static struct { bool loaded; Model model; FigurePart part; } bench;

static const Vector3 FLAME = { -0.62f, 1.03f, -0.12f };

static Model build(Shader fog)
{
    const Color WOOD = { 104, 76, 50, 255 }, SCAR = { 82, 58, 38, 255 }, BEAM = { 66, 48, 34, 255 }, IRON = { 74, 76, 82, 255 };
    const Color CLOTH = { 120, 44, 40, 255 }, HIDE = { 128, 98, 66, 255 }, WAX = { 206, 192, 150, 255 }, STUMP = { 88, 66, 46, 255 };
    const float ACROSS = 0.5f * PI;   /* long side along x */
    MeshBuild b = { 0 };
    /* the top: three planks, one shifted, one worn low */
    mb_box(&b, (Vector3){ 0.00f, 0.80f, 0.22f }, ACROSS, 0.86f, 0.115f, 0.07f, WOOD);
    mb_box(&b, (Vector3){ 0.05f, 0.80f, -0.01f }, ACROSS + 0.02f, 0.84f, 0.115f, 0.06f, SCAR);
    mb_box(&b, (Vector3){ -0.03f, 0.80f, -0.24f }, ACROSS, 0.87f, 0.11f, 0.07f, WOOD);
    /* trestles, not quite straight */
    for (int k = 0; k < 4; ++k) {
        const float x = k & 1 ? 0.68f : -0.68f, z = k & 2 ? 0.26f : -0.26f;
        mb_box(&b, (Vector3){ x, -0.15f, z }, 0.1f * (float)k, 0.05f, 0.05f, 0.95f, BEAM);
    }
    mb_box(&b, (Vector3){ 0.0f, 0.22f, 0.0f }, ACROSS + 0.03f, 0.72f, 0.05f, 0.08f, BEAM);
    /* a shelf's worth of wood and a rolled hide below */
    mb_box(&b, (Vector3){ -0.25f, 0.30f, 0.05f }, ACROSS, 0.34f, 0.12f, 0.09f, STUMP);
    mb_box(&b, (Vector3){ 0.35f, 0.30f, 0.0f }, ACROSS - 0.2f, 0.24f, 0.1f, 0.15f, HIDE);
    /* on it: a vice, a hammer, cut cloth, a pelt hanging over the edge */
    mb_box(&b, (Vector3){ 0.62f, 0.87f, 0.18f }, 0.0f, 0.13f, 0.06f, 0.13f, IRON);
    mb_box(&b, (Vector3){ 0.62f, 0.93f, 0.33f }, 0.0f, 0.03f, 0.14f, 0.03f, IRON);
    mb_box(&b, (Vector3){ 0.18f, 0.87f, 0.0f }, 0.9f, 0.19f, 0.02f, 0.035f, STUMP);
    mb_box(&b, (Vector3){ 0.33f, 0.87f, 0.12f }, 0.9f + ACROSS, 0.07f, 0.035f, 0.06f, IRON);
    mb_box(&b, (Vector3){ -0.22f, 0.87f, -0.08f }, 0.25f, 0.2f, 0.17f, 0.03f, CLOTH);
    mb_box(&b, (Vector3){ -0.35f, 0.55f, 0.35f }, ACROSS, 0.17f, 0.015f, 0.33f, HIDE);
    /* the candle, in its own wax */
    mb_box(&b, (Vector3){ FLAME.x, 0.87f, FLAME.z }, 0.3f, 0.05f, 0.05f, 0.015f, WAX);
    mb_box(&b, (Vector3){ FLAME.x, 0.87f, FLAME.z }, 0.0f, 0.022f, 0.022f, 0.12f, WAX);
    /* the anvil on its stump */
    mb_cylinder(&b, (Vector3){ 1.35f, -0.12f, 0.1f }, 0.25f, 0.21f, 0.6f, 9, STUMP);
    mb_box(&b, (Vector3){ 1.35f, 0.48f, 0.1f }, 0.35f, 0.14f, 0.09f, 0.07f, IRON);
    mb_box(&b, (Vector3){ 1.35f, 0.55f, 0.1f }, 0.35f, 0.09f, 0.06f, 0.08f, IRON);
    mb_box(&b, (Vector3){ 1.35f, 0.63f, 0.1f }, 0.35f, 0.24f, 0.09f, 0.1f, IRON);
    mb_box(&b, (Vector3){ 1.45f, 0.65f, 0.37f }, 0.35f, 0.08f, 0.045f, 0.06f, IRON);   /* its horn */
    return mb_finish(&b, fog);
}

void workbench_load(Shader fog)
{
    bench.model  = build(fog);
    bench.part   = (FigurePart){ .facets = &bench.model };
    bench.loaded = true;
}

void workbench_unload(void)
{
    if (!bench.loaded) return;
    figure_part_free(&bench.part);
    UnloadModel(bench.model);
    bench.loaded = false;
}

static bool in_view(const SimState *s, Camera3D cam, Matrix *world)
{
    if (s->dungeon.active || !bench.loaded) return false;
    const CampSpot *spot = &s->camp.spot[CAMP_SPOT_BENCH];
    const float x = fx_to_float(spot->x), z = fx_to_float(spot->z);
    const Vector3 at = { x, world_render_stand(s->world_seed, x, z), z };
    *world = MatrixMultiply(MatrixRotateY(angle_to_radians(spot->yaw)), MatrixTranslate(at.x, at.y, at.z));
    return Vector3Distance(at, cam.position) <= WORLD_RENDER_FOG_END;
}

void workbench_draw(const SimState *s, Camera3D cam, const Culler *culler)
{
    Matrix world;
    if (!in_view(s, cam, &world)) return;
    figure_begin();
    figure_draw(&bench.part, culler, world, WHITE);
    figure_end();
}

void workbench_draw_glow(const SimState *s, Camera3D cam, float time)
{
    Matrix world;
    if (!in_view(s, cam, &world)) return;
    const Vector3 at = Vector3Transform(FLAME, world);
    const Color fire = { 255, 178, 84, 255 };
    const float k = 0.85f + 0.1f * sinf(time * 10.0f) + 0.05f * sinf(time * 25.0f);
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    DrawSphereEx(at, 0.022f, 5, 6, ColorAlpha(fire, 0.95f));
    DrawSphereEx(at, 0.09f * k, 6, 8, ColorAlpha(fire, 0.28f * k));
    DrawSphereEx(at, 0.32f * k, 6, 8, ColorAlpha(fire, 0.09f * k));
    rlEnableDepthMask();
    EndBlendMode();
}
