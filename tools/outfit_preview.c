/* outfit_preview.c - the mage in everything he can wear, on contact sheets.
 *
 * Not part of the game. Built with it (target outfit_preview); run from the
 * build output folder so that it finds assets/:
 *   build\Release\outfit_preview.exe <output folder> [age] [low-poly]
 * Writes outfit_sets_N.png (every armor set from behind and in front),
 * outfit_relics.png, outfit_rarities.png and outfit_accessories_N.png, and
 * prints how large each outfit is and how long it takes to cut.
 */
#include "../src/render/mage_render.h"
#include "../src/render/voxel.h"
#include "../src/sim/armor.h"
#include "../src/sim/relics.h"

#include <raylib.h>
#include <raymath.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CELL_W 300
#define CELL_H 420
#define COLS   6
#define ROWS   2

typedef struct Sheet { RenderTexture2D to; int used, page; const char *dir, *name; } Sheet;

static SimState sim;
static int age = 16;

static void flush(Sheet *s)
{
    if (!s->used) return;
    Image i = LoadImageFromTexture(s->to.texture);
    ImageFlipVertical(&i);
    ExportImage(i, TextFormat("%s/outfit_%s_%d.png", s->dir, s->name, s->page++));
    UnloadImage(i);
    s->used = 0;
}

/* One picture from `yaw` degrees: 0 = in front. */
static void shoot(Sheet *s, MageRenderer *m, float yaw, float stride, const char *label)
{
    Camera3D cam = { { sinf(yaw * DEG2RAD) * 3.4f, 1.9f, cosf(yaw * DEG2RAD) * 3.4f }, { 0, 1.14f, 0 }, { 0, 1, 0 }, 42.0f, CAMERA_PERSPECTIVE };
    if (s->used == 0) { BeginTextureMode(s->to); ClearBackground((Color){ 58, 62, 70, 255 }); EndTextureMode(); }
    static RenderTexture2D cell;
    if (!cell.id) cell = LoadRenderTexture(CELL_W * 2, CELL_H * 2);
    Entity *e = (Entity *)sim_player(&sim);
    e->vel = (Vec3fx){ 0, 0, FX_RATIO((i32)(stride * 100.0f), 6000) };
    BeginTextureMode(cell);
    BeginMode3D(cam);
    for (int f = 0; f < 40; ++f) {
        ClearBackground((Color){ 58, 62, 70, 255 });
        mage_render_draw(m, &sim, 1.0f, f ? 0.016f : 0.0f, (Vector3){ 0 }, 0.0f, (MageGround){ 0 }, WHITE);
    }
    EndMode3D();
    EndTextureMode();
    BeginTextureMode(s->to);
    const float x = (float)(s->used % COLS * CELL_W), y = (float)(s->used / COLS * CELL_H);
    SetTextureFilter(cell.texture, TEXTURE_FILTER_BILINEAR);
    DrawTexturePro(cell.texture, (Rectangle){ 0, 0, CELL_W * 2, -CELL_H * 2 }, (Rectangle){ x, y, CELL_W, CELL_H }, (Vector2){ 0 }, 0, WHITE);
    if (label[0]) DrawText(label, (int)x + 8, (int)y + 8, 16, RAYWHITE);
    EndTextureMode();
    if (++s->used == COLS * ROWS) flush(s);
}

static void wear(ItemSlot slot, Rarity r, ArmorSet set, RelicId relic)
{
    sim.player.equipped[slot] = (Item){ .present = 1, .slot = (u8)slot, .rarity = (u8)r, .item_level = 1, .armor = (u8)set, .relic = (u8)relic };
}

static void strip(void)
{
    memset(sim.player.equipped, 0, sizeof sim.player.equipped);
    memset(sim.player.accessories, 0, sizeof sim.player.accessories);
}

static MageRenderer *fresh(MageRenderer *m, const char *what)
{
    MageOutfit o = mage_outfit_of(sim.player.equipped, sim.player.accessories);
    if (!m) m = mage_render_create();
    if (!m) { fprintf(stderr, "no assets\n"); exit(1); }
    Model bare = LoadModel(TextFormat("%sassets/character/mage_%d.glb", GetApplicationDirectory(), age));
    double t0 = GetTime();
    Mesh mesh = mage_gear_dress(&bare, &o);
    double t1 = GetTime();
    Model dressed = bare;
    dressed.meshes = &mesh;
    VoxelSkin *s = voxel_skin_cut(&dressed, FIGURE_BLOCK, NULL, mage_gear_weave);
    double t2 = GetTime();
    printf("%-24s %5d triangles, sewn in %.1f ms, cut in %.0f ms, %d blocks' sides\n", what, mesh.triangleCount, (t1 - t0) * 1e3, (t2 - t1) * 1e3, voxel_skin_sides(s));
    voxel_skin_free(s);
    UnloadMesh(mesh);
    UnloadModel(bare);
    return m;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: outfit_preview <output folder> [age] [low-poly]\n"); return 1; }
    if (argc > 2) age = atoi(argv[2]);
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(640, 480, "outfits");
    voxel_look_set(!(argc > 3 && strcmp(argv[3], "low-poly") == 0));
    sim_init(&sim, 1);
    sim.tick = 0;
    while ((int)age_from_ticks(sim.tick).years < age) sim.tick += 600;
    Sheet sheet = { LoadRenderTexture(CELL_W * COLS, CELL_H * ROWS), 0, 0, argv[1], "sets" };
    MageRenderer *m = NULL;

    strip();
    m = fresh(m, "nothing");
    shoot(&sheet, m, 160, 0, "nothing");
    shoot(&sheet, m, 20, 0, "nothing");
    for (int set = 1; set < ARMOR_SET_COUNT; ++set) {
        for (int s = ITEM_SLOT_HOOD; s <= ITEM_SLOT_BOOTS; ++s) wear((ItemSlot)s, (Rarity)armor_set_def((ArmorSet)set)->rarity, (ArmorSet)set, RELIC_NONE);
        fresh(m, armor_set_def((ArmorSet)set)->name);
        shoot(&sheet, m, 160, 0, armor_set_def((ArmorSet)set)->name);
        shoot(&sheet, m, 20, 0, "");
    }
    flush(&sheet);

    sheet.name = "rarities"; sheet.page = 0;
    for (int r = 0; r < RARITY_COUNT; ++r) {
        strip();
        for (int s = 0; s < ITEM_SLOT_COUNT; ++s) wear((ItemSlot)s, (Rarity)r, ARMOR_NONE, RELIC_NONE);
        fresh(m, rarity_name((Rarity)r));
        shoot(&sheet, m, 160, 0, rarity_name((Rarity)r));
        shoot(&sheet, m, 20, 0, "all six slots");
    }
    for (int r = 0; r < RARITY_COUNT; ++r) {
        strip();
        for (int s = ITEM_SLOT_HOOD; s <= ITEM_SLOT_BOOTS; ++s) wear((ItemSlot)s, (Rarity)r, ARMOR_WOLFPELT, RELIC_NONE);
        shoot(&sheet, m, 160, 0, TextFormat("Wolfpelt %s", rarity_name((Rarity)r)));
        shoot(&sheet, m, 160, 5.8f, "running");
    }
    flush(&sheet);

    sheet.name = "relics"; sheet.page = 0;
    for (int id = 1; id < RELIC_COUNT; ++id) {
        strip();
        wear((ItemSlot)relic_def((RelicId)id)->slot, RARITY_VIOLET, ARMOR_NONE, (RelicId)id);
        shoot(&sheet, m, relic_def((RelicId)id)->slot >= ITEM_SLOT_RING ? 30.0f : 155.0f, 0, relic_def((RelicId)id)->name);
    }
    flush(&sheet);

    sheet.name = "accessories"; sheet.page = 0;
    strip();
    for (int id = 1; id < ACCESSORY_COUNT; ++id) {
        sim.player.accessories[0] = (Item){ .present = 1, .slot = ITEM_SLOT_ACCESSORY, .accessory = (u8)id };
        shoot(&sheet, m, 150, 0, accessory_def((AccessoryId)id)->name);
    }
    static const u8 MOST[ACCESSORY_SLOTS] = { ACCESSORY_STORMWINGS, ACCESSORY_THUNDERBRAMBLE, ACCESSORY_HOARDERS_CHAIN, ACCESSORY_HUNTSMANS_KIT, ACCESSORY_OLD_WOOD_HEART };
    for (int i = 0; i < ACCESSORY_SLOTS; ++i) sim.player.accessories[i] = (Item){ .present = 1, .slot = ITEM_SLOT_ACCESSORY, .accessory = MOST[i] };
    for (int s = 0; s < ITEM_SLOT_COUNT; ++s) wear((ItemSlot)s, RARITY_VIOLET, s >= ITEM_SLOT_HOOD && s <= ITEM_SLOT_BOOTS ? ARMOR_STORMCRONE : ARMOR_NONE, RELIC_NONE);
    fresh(m, "the most there is");
    shoot(&sheet, m, 160, 0, "the most there is");
    shoot(&sheet, m, 20, 0, "");
    shoot(&sheet, m, 160, 5.8f, "running");
    flush(&sheet);

    mage_render_destroy(m);
    CloseWindow();
    return 0;
}
