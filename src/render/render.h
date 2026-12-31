/* render.h - draws the game. Reads simulation state, never writes it.
 *
 * Everything here may use float freely: nothing flows back into the sim, so
 * rendering differences between machines can never cause a desync. */
#ifndef PG_RENDER_H
#define PG_RENDER_H

#include "dread_render.h"
#include "../game/game.h"
#include "../game/coop.h"
#include "../ui/ui.h"
#include "world_render.h"
#include "postfx.h"
#include "sky.h"
#include "mage_render.h"
#include "mob_render.h"
#include "vfx.h"
#include "feel.h"
#include "explore_map.h"

#define HUD_BOARD 100      /* HudInfo.show_npc: the notice board of the settlement (sim/village.h) */

typedef struct HudInfo {
    const char *status_line;   /* short message, e.g. "Replay saved" */
    bool        show_help;      /* F1: keys and figures of the run */
    bool        picture;        /* nothing but the boss bar: --boss-shots */
    bool        show_character_panel;
    bool        show_map;
    bool        show_journal;          /* the quest journal (quest_ui.h) */
    bool        show_altar;            /* the altar panel (spell crafting) */
    bool        show_craft;            /* crafting and the material pouch (craft_ui.h) */
    bool        show_aethran;
    int         show_npc;              /* who is being talked to: CampNpc + 1, HUD_BOARD, 0 = nobody */
    char        aethran_text[128];
    char        aethran_feedback[160];
    char        aethran_history[3][96];
    u8          aethran_history_count;
    u32         aethran_energy;
    bool        aethran_preview_valid;
    bool        aethran_preview_has_action;
    u8          aethran_preview_shape;
    u32         aethran_preview_cost;
    u32         aethran_preview_depth;
    bool        aethran_preview_guarded;
    u8          aethran_builder_shape;
    bool        aethran_builder_guarded;
    u8          aethran_ring_outer;
    u8          aethran_ring_middle;
    u8          aethran_ring_inner;
    u8          aethran_essence;
    PostFxSettings postfx;
    float       light_hour;            /* dev: draw the light of this hour; 0: of the run's own clock */
    bool        voxels;                /* the land in blocks, else in facets */
    bool        reflections;           /* rivers mirror the scene (draws it a second time) */
    float       screen_shake;          /* 0..1, camera shake and kicks */
    const CoopView *coop;              /* the server and who is with us; NULL offline */
} HudInfo;

/* Everything the renderer owns on the GPU. Create after InitWindow. */
#define ELDER_AGE 90.0f

typedef struct Renderer {
    WorldRenderer *world;
    PostFx        *postfx;
    Sky           *sky;
    MageRenderer  *mage;   /* NULL when the character assets are missing */
    MageRenderer  *elder;  /* the dying master of the intro */
    MageRenderer  *companions[SIM_MAX_PLAYERS];   /* by seat, loaded when first seen */
    SimState      *seat_view;                     /* scratch: the run as a companion's seat sees it */
    MobRenderer   *mobs;
    Vfx           *vfx;
    Feel          *feel;   /* hit-stop, shake, hit reactions */
    ExploreMap    *map;
    UiArt          ui;
    float          shoulder;  /* -1..1, follows the sim's camera_shoulder smoothly */
    bool           prepared;  /* renderer_prepare has handed out its work */
    bool           mage_posed;/* the mage has been drawn, so the mirror can draw them again */
    float          gloom;     /* how dark the woods around the mage are, eased (world_gloom) */
    float          scar_depth;   /* how much of a scar's colour the mist has taken on, eased */
    Color          scar_mist;
    DreadRender    dread;        /* the forest's malice: eyes, mist, the side a hunt comes from */
} Renderer;

Renderer *renderer_create(void);
void      renderer_destroy(Renderer *r);

/* Call in every frame of the menu: gets the forest, creatures, mages and stones ready in
 * the background, so that a run starts without a wait. Costs a few ms at most, and
 * next to nothing once it is done. */
void      renderer_prepare(Renderer *r, bool voxels);

/* Draws a frame. Returns the command clicked in the character panel, if any. */
UiCommand render_frame(Renderer *r, const Game *g, const HudInfo *hud);

/* Scales the frame time fed to the sim: 0 while a hit-stop holds the world. */
float renderer_time_scale(const Renderer *r);

#endif
