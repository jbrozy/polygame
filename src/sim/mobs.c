#include "mobs.h"

/* Sizes come from assets/mobs/README.md, and each windup is the frame in
 * which the model's attack clip lands its blow, so what the player sees and
 * when the sim deals the damage agree to the tick. */

/* Speed in tenths of a metre per second, converted to units per tick: MPS(34) is 3.4 m/s. */
#define MPS(tenths) FX_RATIO(tenths, 600)

static const MobDef MOBS[MOB_KIND_COUNT] = {
    [MOB_NONE] = { .name = "None" },

    [MOB_GHOUL] = {
        .name = "Ghoul", .health = 70, .damage = 9,
        .radius = FX_RATIO(40, 100), .height = FX_RATIO(179, 100),
        .speed = MPS(34), .wander_speed = MPS(8),
        .aggro_range = FX_INT(14), .attack_range = FX_RATIO(60, 100),
        .windup_ticks = 26, .recover_ticks = 34,
        .damage_type = DAMAGE_PHYSICAL, .resist = { 0, 25, 0 },
        .pack_min = 2, .pack_max = 4, .spawn_weight = { 10, 8, 3 }, .min_years_lived = 0, .loot_percent = 35,
        .rune_percent = 6, .gold = 3,
    },
    [MOB_WOLF] = {
        .name = "Wolf", .health = 38, .damage = 6,
        .radius = FX_RATIO(45, 100), .height = FX_RATIO(120, 100),
        .speed = MPS(56), .wander_speed = MPS(12),
        .aggro_range = FX_INT(18), .attack_range = FX_RATIO(60, 100),
        .windup_ticks = 32, .recover_ticks = 34,
        .damage_type = DAMAGE_PHYSICAL, .resist = { 0, 0, 0 },
        .pack_min = 3, .pack_max = 5, .spawn_weight = { 7, 2, 8 }, .min_years_lived = 0, .loot_percent = 20,
        .rune_percent = 4, .gold = 2,
    },
    [MOB_WISP] = {
        .name = "Will-o'-wisp", .health = 30, .damage = 8,
        .radius = FX_RATIO(30, 100), .height = FX_RATIO(179, 100),
        .speed = MPS(30), .wander_speed = MPS(10),
        .aggro_range = FX_INT(16), .attack_range = FX_INT(11), .keep_distance = FX_INT(6),
        .projectile_speed = MPS(90),
        .windup_ticks = 34, .recover_ticks = 60,
        .damage_type = DAMAGE_NECROTIC, .resist = { 50, 0, -25 },
        .pack_min = 1, .pack_max = 3, .spawn_weight = { 6, 8, 6 }, .min_years_lived = 1, .loot_percent = 40,
        .rune_percent = 8, .gold = 4,
    },
    [MOB_BOAR] = {
        .name = "Boar", .health = 90, .damage = 13,
        .radius = FX_RATIO(50, 100), .height = FX_RATIO(119, 100),
        .speed = MPS(64), .wander_speed = MPS(10),
        .aggro_range = FX_INT(13), .attack_range = FX_RATIO(50, 100),
        .windup_ticks = 38, .recover_ticks = 40,
        .damage_type = DAMAGE_PHYSICAL, .resist = { 10, 0, 0 },
        .pack_min = 1, .pack_max = 2, .spawn_weight = { 5, 0, 4 }, .min_years_lived = 1, .loot_percent = 45,
        .rune_percent = 8, .gold = 5,
    },
    [MOB_TROLL] = {
        .name = "Troll", .health = 320, .damage = 26,
        .radius = FX_RATIO(95, 100), .height = FX_RATIO(325, 100),
        .speed = MPS(24), .wander_speed = MPS(6),
        .aggro_range = FX_INT(14), .attack_range = FX_RATIO(160, 100),
        .windup_ticks = 46, .recover_ticks = 54,
        .damage_type = DAMAGE_PHYSICAL, .resist = { 25, 0, 0 },
        .pack_min = 1, .pack_max = 1, .spawn_weight = { 3, 2, 4 }, .min_years_lived = 2, .loot_percent = 95,
        .rune_percent = 40, .gold = 20,
    },
    [MOB_SKELETON] = {
        .name = "Skeleton", .health = 60,       /* damage comes from Raise Skeleton */
        .radius = FX_RATIO(35, 100), .height = FX_RATIO(189, 100),
        .speed = MPS(40), .wander_speed = MPS(40),
        .aggro_range = FX_INT(14), .attack_range = FX_RATIO(80, 100),
        .windup_ticks = 30, .recover_ticks = 36,
        .resist = { 0, 50, 0 },
    },

    /* Crypt dwellers (sim_sites.c): never in the open forest's packs. They
     * reuse the skeleton and ghoul models, scaled (render/mob_render.c), so
     * their windups keep those clips' hit frames. */
    [MOB_GRAVE_GUARD] = {
        .name = "Grave Guard", .health = 95, .damage = 9,
        .radius = FX_RATIO(35, 100), .height = FX_RATIO(189, 100),
        .speed = MPS(36), .wander_speed = MPS(10),
        .aggro_range = FX_INT(13), .attack_range = FX_RATIO(80, 100),
        .windup_ticks = 30, .recover_ticks = 36,
        .damage_type = DAMAGE_PHYSICAL, .resist = { 10, 50, 0 },
        .loot_percent = 40, .guardian = 1, .rune_percent = 15, .gold = 6,
    },
    [MOB_BARROW_WIGHT] = {
        .name = "Barrow Wight", .health = 260, .damage = 16,
        .radius = FX_RATIO(52, 100), .height = FX_RATIO(232, 100),
        .speed = MPS(32), .wander_speed = MPS(8),
        .aggro_range = FX_INT(15), .attack_range = FX_RATIO(80, 100),
        .windup_ticks = 26, .recover_ticks = 34,
        .damage_type = DAMAGE_NECROTIC, .resist = { 20, 60, -20 },
        .loot_percent = 90, .guardian = 1, .rune_percent = 30, .gold = 15,
    },
    [MOB_CRYPT_LORD] = {
        .name = "Crypt Lord", .health = 2600, .damage = 38,
        .radius = FX_RATIO(65, 100), .height = FX_RATIO(321, 100),
        .speed = MPS(48), .wander_speed = MPS(10),
        .aggro_range = FX_INT(22), .attack_range = FX_RATIO(210, 100),
        .windup_ticks = 26, .recover_ticks = 28,
        .damage_type = DAMAGE_NECROTIC, .resist = { 35, 65, 15 },
        .loot_percent = 100, .guardian = 1, .boss = 1, .rune_percent = 100, .gold = 120,
    },
    [MOB_HOLLOW_KING] = {
        .name = "Hollow King", .health = 4800, .damage = 46,
        .radius = FX_RATIO(75, 100), .height = FX_RATIO(370, 100),
        .speed = MPS(56), .wander_speed = MPS(10),
        .aggro_range = FX_INT(26), .attack_range = FX_RATIO(240, 100),
        .windup_ticks = 22, .recover_ticks = 24,
        .damage_type = DAMAGE_NECROTIC, .resist = { 40, 70, 20 },
        .loot_percent = 100, .guardian = 1, .boss = 1, .rune_percent = 100, .gold = 300,
    },
    [MOB_WATER_SNAKE] = {
        .name = "Drowned Wyrm", .health = 6400, .damage = 54,
        .radius = FX_RATIO(105, 100), .height = FX_RATIO(360, 100),
        .speed = MPS(82), .wander_speed = MPS(16),
        .aggro_range = FX_INT(42), .attack_range = FX_RATIO(380, 100),
        .windup_ticks = 18, .recover_ticks = 14,
        .damage_type = DAMAGE_LIGHTNING, .resist = { 40, 55, 70 },
        .loot_percent = 100, .boss = 1, .rune_percent = 100, .gold = 450,
    },

    /* What later world stages bring (ladder.h). They wear the wolf, wisp and
     * troll, recoloured and resized (render/mob_render.c), so their windups
     * keep those clips' hit frames. */
    [MOB_GRAVE_HOUND] = {
        .name = "Grave Hound", .health = 52, .damage = 9,
        .radius = FX_RATIO(48, 100), .height = FX_RATIO(135, 100),
        .speed = MPS(60), .wander_speed = MPS(12),
        .aggro_range = FX_INT(20), .attack_range = FX_RATIO(60, 100),
        .windup_ticks = 32, .recover_ticks = 30,
        .damage_type = DAMAGE_NECROTIC, .resist = { 0, 40, -15 },
        .pack_min = 3, .pack_max = 5, .spawn_weight = { 6, 7, 4 }, .min_world_stage = 1, .loot_percent = 28,
        .rune_percent = 6, .gold = 4,
    },
    [MOB_STORM_WISP] = {
        .name = "Storm Wisp", .health = 46, .damage = 12,
        .radius = FX_RATIO(32, 100), .height = FX_RATIO(179, 100),
        .speed = MPS(36), .wander_speed = MPS(12),
        .aggro_range = FX_INT(18), .attack_range = FX_INT(12), .keep_distance = FX_INT(7),
        .projectile_speed = MPS(120),
        .windup_ticks = 34, .recover_ticks = 48,
        .damage_type = DAMAGE_LIGHTNING, .resist = { 40, -20, 60 },
        .pack_min = 2, .pack_max = 3, .spawn_weight = { 4, 2, 8 }, .min_world_stage = 3, .loot_percent = 45,
        .rune_percent = 10, .gold = 6,
    },
    [MOB_BARROW_TROLL] = {
        .name = "Barrow Troll", .health = 520, .damage = 34,
        .radius = FX_RATIO(100, 100), .height = FX_RATIO(345, 100),
        .speed = MPS(28), .wander_speed = MPS(6),
        .aggro_range = FX_INT(15), .attack_range = FX_RATIO(170, 100),
        .windup_ticks = 46, .recover_ticks = 48,
        .damage_type = DAMAGE_NECROTIC, .resist = { 30, 50, -10 },
        .pack_min = 1, .pack_max = 1, .spawn_weight = { 3, 4, 3 }, .min_world_stage = 5, .loot_percent = 100,
        .rune_percent = 50, .gold = 30,
    },
    [MOB_ROT_MOTHER] = {
        .name = "Rot Mother", .health = 5200, .damage = 44,
        .radius = FX_RATIO(100, 100), .height = FX_RATIO(465, 100),
        .speed = MPS(46), .wander_speed = MPS(8),
        .aggro_range = FX_INT(26), .attack_range = FX_RATIO(220, 100),
        .windup_ticks = 26, .recover_ticks = 28,
        .damage_type = DAMAGE_NECROTIC, .resist = { 30, 75, -15 },
        .loot_percent = 100, .boss = 1, .rune_percent = 100, .gold = 520,
    },
    [MOB_STORM_CRONE] = {
        .name = "Storm Crone", .health = 4800, .damage = 40,
        .radius = FX_RATIO(90, 100), .height = FX_RATIO(420, 100),
        .speed = MPS(52), .wander_speed = MPS(10),
        .aggro_range = FX_INT(30), .attack_range = FX_INT(7),   /* she fights from afar (sim_mobs.c) */
        .projectile_speed = MPS(110),
        .windup_ticks = 34, .recover_ticks = 30,
        .damage_type = DAMAGE_LIGHTNING, .resist = { 35, -10, 75 },
        .loot_percent = 100, .boss = 1, .rune_percent = 100, .gold = 600,
    },
    [MOB_ELDER_TROLL] = {
        .name = "Elder Troll", .health = 7000, .damage = 58,
        .radius = FX_RATIO(150, 100), .height = FX_RATIO(570, 100),
        .speed = MPS(44), .wander_speed = MPS(6),
        .aggro_range = FX_INT(28), .attack_range = FX_RATIO(260, 100),
        .windup_ticks = 46, .recover_ticks = 40,
        .damage_type = DAMAGE_PHYSICAL, .resist = { 45, 25, 25 },
        .loot_percent = 100, .boss = 1, .rune_percent = 100, .gold = 800,
    },

    /* Never in a pack: the forest sends it (dread.c). Unseen it is faster than
     * a sprinting mage, so turning round is the only way to stop it. */
    [MOB_STILLWALKER] = {
        .name = "Stillwalker", .health = 230, .damage = 24,
        .radius = FX_RATIO(50, 100), .height = FX_RATIO(290, 100),
        .speed = MPS(66), .wander_speed = MPS(20),
        .aggro_range = FX_INT(26), .attack_range = FX_RATIO(130, 100),
        .windup_ticks = 48, .recover_ticks = 60,
        .damage_type = DAMAGE_PHYSICAL, .resist = { 15, 20, 10, -60, 0 },
        .loot_percent = 100, .rune_percent = 45, .gold = 25,
    },
};

/* Blight rots flesh and feeds on death magic; the hex is a storm-witch's
 * curse that drinks lightning. Each land rewards a different build. */
static const CorruptionDef CORRUPTIONS[CORRUPTION_COUNT] = {
    [CORRUPTION_NONE]   = { "",          DAMAGE_PHYSICAL,  {  0,   0,   0 }, 100, 100,  0, 0, 100 },
    [CORRUPTION_BLIGHT] = { "Blighted",  DAMAGE_NECROTIC,  { 10,  75, -30 }, 140, 120, 15, 5, 150 },
    [CORRUPTION_HEX]    = { "Hexed",     DAMAGE_LIGHTNING, { 20, -30,  75 }, 140, 120, 15, 5, 150 },
};

const CorruptionDef *corruption_def(Corruption land)
{
    if ((u32)land >= CORRUPTION_COUNT) land = CORRUPTION_NONE;
    return &CORRUPTIONS[land];
}

const MobDef *mob_def(MobKind kind)
{
    if ((u32)kind >= MOB_KIND_COUNT) kind = MOB_NONE;
    return &MOBS[kind];
}
