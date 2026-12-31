/* tome.h - the master's grimoire: a heavy, chained book with an eye in its
 * cover, for the story intro.
 *
 * Built in code from mesh_build pieces and posed every frame: the cover
 * swings on its spine, loose leaves turn, two chains hold it shut and fly
 * off link by link, the eye on the cover opens and looks around.
 * Presentation only. */
#ifndef PG_TOME_H
#define PG_TOME_H

#include <raylib.h>

#define TOME_WIDTH   0.27f   /* spine to fore edge, metres */
#define TOME_HEIGHT  0.38f
#define TOME_CHAINS  2       /* 0 runs across the cover, 1 along it */

typedef struct Tome Tome;

/* Where the book is and which way it faces. `pos` is the middle of the closed
 * book, and the gutter between the pages of the open one. */
typedef struct TomePlace {
    Vector3    pos;
    Quaternion turn;
} TomePlace;

typedef struct TomePose {
    TomePlace place;
    float open;                  /* 0 shut .. 1 lying flat open */
    float flutter;               /* > 0: leaves turning; counts up in leaves,
                                    past 35 the last one has landed */
    float chain[TOME_CHAINS];    /* 1 tight .. 0 gone */
    float strain;                /* 0..1: the chains rattle and glow */
    float eye;                   /* 0 shut .. 1 wide open */
    float glow;                  /* 0..1: runes on the pages, light in the gutter */
} TomePose;

/* `shader` and `grit` as for the other models (world_render_fog_shader). */
Tome *tome_create(Shader shader, Texture2D grit);
void  tome_destroy(Tome *t);

/* A book whose cover (or open pages) faces along `normal`, its head towards `top`. */
Quaternion tome_facing(Vector3 normal, Vector3 top);

/* Inside BeginMode3D: the book itself, then its light with the other glow. */
void tome_draw(const Tome *t, const TomePose *pose, float time);
void tome_draw_glow(const Tome *t, const TomePose *pose, Camera3D cam, float time);

/* The middle of link i of a chain in the world, to scatter it when it breaks. */
int     tome_chain_links(int chain);
Vector3 tome_link_position(const TomePose *pose, int chain, int i);
/* One loose link, tumbling. */
void    tome_draw_link(const Tome *t, Vector3 pos, Quaternion turn);

#endif
