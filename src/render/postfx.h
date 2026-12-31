/* postfx.h - screen-space effects applied after the 3D scene is drawn.
 *
 *   scene (colour + depth) -> ambient occlusion -> composite (AO blur,
 *   ground mist, colour correction) -> FXAA -> screen, then the HUD is drawn on top, untouched.
 *
 * Each effect can be switched off at runtime. Purely visual: nothing here can
 * influence the simulation.
 */
#ifndef PG_POSTFX_H
#define PG_POSTFX_H

#include <raylib.h>
#include <stdbool.h>

#include "tone_map.h"

typedef struct PostFxSettings {
    bool  ambient_occlusion;
    bool  mist;
    bool  fxaa;
    ToneMap tone;  /* colour correction, see tone_map.h */
    Color mist_color;
    float gloom;   /* 0 friendly woods .. 1 the black forest: thicker mist, less light */
    float dread;   /* 0 .. 1 the forest is awake: tall, pale mist that shapes stand out against */
} PostFxSettings;

typedef struct PostFx PostFx;

PostFx *postfx_create(void);
void    postfx_destroy(PostFx *p);

/* Whether any effect is on; if not, the scene can go straight to the screen. */
bool postfx_wanted(const PostFxSettings *s);

/* Wrap the 3D scene. Call begin before BeginMode3D and end after EndMode3D,
 * all inside BeginDrawing. capture_camera must be called inside BeginMode3D;
 * fovy is the camera's vertical field of view in degrees (the AO pass
 * reconstructs view-space positions from depth and needs the true angle).
 * With a colour correction the scene is drawn in half floats, so that lights
 * brighter than white keep their shape for the curve to work on. */
void postfx_begin_scene(PostFx *p, const PostFxSettings *s, Color clear);
void postfx_capture_camera(PostFx *p, Vector3 camera_pos, float ground_height, float fovy_deg);
/* Snapshots the opaque scene colour (outside BeginMode3D) for water refraction. */
void      postfx_grab_refract(PostFx *p);
Texture2D postfx_refract_texture(const PostFx *p);
void      postfx_end_scene(PostFx *p, const PostFxSettings *s);

/* Film grain over everything drawn so far, HUD and menus included: call it
 * last, just before EndDrawing. strength 0 draws nothing. */
void postfx_grain(PostFx *p, float strength);

#endif
