/* person_render.h - a person as alive as the mage: villagers, townsfolk and
 * the settlers of the camp.
 *
 * Somebody is put together from skinned pieces (assets/people): legs, a body,
 * something over it, arms, a face, hair, a beard, a hat, all on one skeleton
 * and painted as they are (figure_paint.h). They move as the mage does
 * (mage_render.h): clips made in the same way, blended by what they do and how
 * fast they walk, and on top springs for skirts, sleeves, hair and beards,
 * leans, a head that follows with its eyes, and feet that find the ground.
 *
 * The blocks are as small as the mage's, and the GPU bends them
 * (static_mesh_draw_skinned), so that a whole market can be full of them. In
 * the low-poly look the same pieces are drawn as facets. Presentation only. */
#ifndef PG_PERSON_RENDER_H
#define PG_PERSON_RENDER_H

#include "body_pose.h"
#include "cull.h"
#include "figure_paint.h"
#include "spring.h"
#include "static_mesh.h"

#define PERSON_BONES STATIC_MESH_BONES

/* ------------------------------------------------------------------ looks */

typedef enum PersonPiece {
    PIECE_NONE,
    LEGS_HOSE, LEGS_DRESS,
    BODY_TUNIC, BODY_DRESS, BODY_ROBE, BODY_COAT,
    OVER_BIB, OVER_APRON_M, OVER_APRON_W, OVER_TABARD, OVER_SHAWL, OVER_FUR, OVER_COWL,
    ARMS_SLEEVE, ARMS_SLEEVE_W, ARMS_ROLLED, ARMS_ROLLED_W, ARMS_WIDE, ARMS_MAIL,
    FACE_MAN, FACE_BROAD, FACE_LEAN, FACE_WOMAN, FACE_MATRON, FACE_CHILD, FACE_OLD,
    HAIR_SHORT, HAIR_TOUSLED, HAIR_LONG, HAIR_RING, HAIR_BRAID, HAIR_PLAITS, HAIR_BUN,
    BEARD_SHORT, BEARD_FULL, BEARD_LONG, BEARD_PLAIT,
    HAT_STRAW, HAT_FELT, HAT_CAP, HAT_HELMET, HAT_HOOD, HAT_SCARF, HAT_COIF,
    PIECE_COUNT
} PersonPiece;

typedef struct PersonLook {
    u8 legs, body, over[2], arms, face, hair, beard, hat;   /* PersonPiece each */
    FigurePaint paint;
} PersonLook;

typedef enum PersonTool {
    PERSON_TOOL_NONE, PERSON_TOOL_HOE, PERSON_TOOL_HAMMER, PERSON_TOOL_AXE, PERSON_TOOL_BASKET, PERSON_TOOL_BUCKET, PERSON_TOOL_SPEAR, PERSON_TOOL_STICK,
    PERSON_TOOL_LADLE, PERSON_TOOL_BOOK, PERSON_TOOL_QUILL, PERSON_TOOL_TONGS, PERSON_TOOL_COUNT
} PersonTool;

/* ----------------------------------------------------------------- motion */

typedef enum PersonClip {
    CLIP_IDLE, CLIP_AKIMBO, CLIP_FOLDED, CLIP_WALK, CLIP_RUN,
    CLIP_TALK, CLIP_LISTEN, CLIP_QUARREL, CLIP_SCORN, CLIP_WARM, CLIP_PEACE,
    CLIP_HOE, CLIP_CHOP, CLIP_HAMMER, CLIP_GATHER, CLIP_SCRUB, CLIP_PRAY, CLIP_BLESS, CLIP_READ, CLIP_WRITE, CLIP_STIR, CLIP_WEAVE, CLIP_CRY, CLIP_BECKON, CLIP_GUARD,
    CLIP_EAT, CLIP_DRINK, CLIP_DANCE, CLIP_COWER, CLIP_SLEEP,
    /* what the hands do while the legs do something else; CLIP_IDLE: nothing */
    CLIP_CARRY_SHOULDER, CLIP_CARRY_ARMS, CLIP_CARRY_PACK, CLIP_CARRY_SIDE, CLIP_CARRY_FRONT, CLIP_CARRY_STICK,
    CLIP_COUNT
} PersonClip;

/* What somebody does now, told anew every frame. */
typedef struct PersonAct {
    PersonClip clip;          /* standing; walking takes over with the speed */
    PersonClip hands;         /* one of CLIP_CARRY_* or CLIP_GUARD laid over it, or CLIP_IDLE */
    PersonTool tool, left;    /* in the right hand, in the left */
    Vector3    pos;           /* the ground they stand on, as the sim has it */
    float      yaw;           /* radians, 0 = +z */
    float      scale;         /* of a grown man; children have bigger heads for theirs */
    float      tempo;         /* of the clips, 1 = as made */
    float      stoop;         /* degrees an old back is bent */
    float      reel;          /* 0 sober .. 1 */
    bool       looks;         /* at `look_at` in the world, as far as the neck goes */
    Vector3    look_at;
    Ground     ground;        /* a NULL `height`: flat at pos.y */
    bool       hidden;        /* out of sight: only time passes */
    bool       near;          /* close enough for feet that find the ground and cloth that swings */
} PersonAct;

typedef struct PersonJob PersonJob;
typedef enum PersonPart { PERSON_BODY, PERSON_HEAD, PERSON_ARMS, PERSON_PARTS } PersonPart;
#define PERSON_CUTS 3

/* All zero is somebody new. */
typedef struct Person {
    /* clothes */
    PersonLook  look;
    StaticMesh *cut[PERSON_PARTS][PERSON_CUTS], *facets;
    PersonJob  *job[PERSON_PARTS];
    bool        tried[PERSON_PARTS][PERSON_CUTS], dressed;
    /* motion */
    bool        seen;               /* false: starts without a past */
    PersonClip  clip, hands;
    float       time, hands_time;   /* seconds into them */
    float       fade, hands_weight; /* 0..1 */
    float       stride, gait, run;
    Transform   from[PERSON_BONES]; /* the pose the last clip was left in */
    Transform   deed[PERSON_BONES]; /* this frame's, before walking and all else */
    Vector3     at, velocity;
    Spring2     yaw, body_y, pitch, roll;
    float       line;               /* what body_y is measured from */
    float       attention, look_yaw, look_pitch;   /* to what they look at */
    Tread       tread[2];
    ClothNode   skirt[8][2], sleeve[2], hair[2], beard[2];
    Matrix      bone[PERSON_BONES]; /* from the rest to the pose, in the space of the model */
    Matrix      world;
} Person;

typedef struct JobPool JobPool;
void person_render_load(JobPool *jobs);   /* after figure_render_setup */
void person_render_unload(void);          /* when everybody has been undressed */

/* Does nothing when they wear that already. */
void person_dress(Person *p, const PersonLook *look);
void person_undress(Person *p);

/* Advances the pose by dt seconds. `act` needs a scale and a tempo. */
void person_move(Person *p, const PersonAct *act, float time, float dt);
/* Not between figure_begin and figure_end. */
void person_draw(Person *p, const PersonAct *act, const Culler *culler);

/* Where something held has its origin, in the world, upright when they stand:
 * between both hands, on the right shoulder, on the back, in the right fist. */
typedef enum PersonHold { PERSON_HOLD_FIST, PERSON_HOLD_SHOULDER, PERSON_HOLD_ARMS, PERSON_HOLD_BACK } PersonHold;
Matrix  person_hold(const Person *p, PersonHold where);
Vector3 person_crown(const Person *p);    /* above the head */

#endif
