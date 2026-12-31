#include "person_look.h"

static u32 pick(u32 seed, u32 what, u32 n)
{
    u32 h = seed * 2654435761u + what * 104729u;
    h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12;
    return (h ^ h >> 16) % n;
}
#define ONE_OF(what, ...) ((const u8[]){ __VA_ARGS__ })[pick(seed, what, (u32)sizeof((const u8[]){ __VA_ARGS__ }))]

static FigureGarb garb_of(VillageJob job, bool female)
{
    switch (job) {
    case JOB_SMITH: case JOB_CARPENTER:    return GARB_APRON_LEATHER;
    case JOB_INNKEEPER: case JOB_WEAVER:   return GARB_APRON_LINEN;
    case JOB_WASHER:                       return female ? GARB_APRON_LINEN : GARB_ROLLED;
    case JOB_WATCH:                        return GARB_TABARD;
    case JOB_PRIEST: case JOB_LIBRARIAN:   return GARB_ROBE;
    case JOB_MERCHANT:                     return GARB_RICH;
    case JOB_WOODCUTTER:                   return GARB_ROLLED;
    default:                               return GARB_PLAIN;
    }
}

static void face_and_hair(PersonLook *l, bool female, u32 age, u32 seed)
{
    if (age < 15) {
        l->face = FACE_CHILD;
        l->hair = female ? ONE_OF(1, HAIR_PLAITS, HAIR_BRAID, HAIR_LONG) : ONE_OF(1, HAIR_TOUSLED, HAIR_SHORT, HAIR_TOUSLED);
        return;
    }
    if (female) {
        l->face = age >= 60 ? FACE_OLD : age >= 38 ? ONE_OF(2, FACE_MATRON, FACE_WOMAN) : ONE_OF(2, FACE_WOMAN, FACE_WOMAN, FACE_MATRON);
        l->hair = age >= 50 ? HAIR_BUN : ONE_OF(1, HAIR_BRAID, HAIR_LONG, HAIR_BUN, HAIR_PLAITS, HAIR_BRAID);
        return;
    }
    l->face = age >= 60 ? FACE_OLD : ONE_OF(2, FACE_MAN, FACE_BROAD, FACE_LEAN);
    l->hair = age >= 48 ? ONE_OF(1, HAIR_RING, HAIR_SHORT, HAIR_LONG) : ONE_OF(1, HAIR_SHORT, HAIR_TOUSLED, HAIR_SHORT, HAIR_LONG);
    if (age >= 22) l->beard = age >= 58 ? ONE_OF(3, BEARD_FULL, BEARD_LONG, BEARD_SHORT, PIECE_NONE) : ONE_OF(3, PIECE_NONE, BEARD_SHORT, BEARD_FULL, PIECE_NONE, BEARD_SHORT);
}

PersonLook person_look_villager(VillageJob job, bool female, u32 age, u32 seed)
{
    const FigureGarb garb = garb_of(job, female);
    const bool grown = age >= 15;
    PersonLook l = {
        .legs = female ? LEGS_DRESS : LEGS_HOSE, .body = female ? BODY_DRESS : BODY_TUNIC,
        .arms = female ? ONE_OF(4, ARMS_SLEEVE_W, ARMS_ROLLED_W) : ONE_OF(4, ARMS_SLEEVE, ARMS_SLEEVE, ARMS_ROLLED),
    };
    face_and_hair(&l, female, age, seed);
    switch (job) {
    case JOB_SMITH:
        l.over[0] = OVER_BIB; l.arms = female ? ARMS_ROLLED_W : ARMS_ROLLED;
        if (!female && age >= 22) { l.beard = ONE_OF(3, BEARD_FULL, BEARD_PLAIT, BEARD_SHORT); l.hair = ONE_OF(1, HAIR_RING, HAIR_SHORT); }
        break;
    case JOB_CARPENTER:  l.over[0] = OVER_BIB; if (!female) l.hat = ONE_OF(5, PIECE_NONE, HAT_FELT, PIECE_NONE); break;
    case JOB_INNKEEPER:  l.over[0] = female ? OVER_APRON_W : OVER_APRON_M; l.arms = female ? ARMS_ROLLED_W : ARMS_ROLLED; if (female) l.hat = ONE_OF(5, HAT_COIF, PIECE_NONE); break;
    case JOB_WEAVER:     l.over[0] = female ? OVER_APRON_W : OVER_APRON_M; if (female) l.hat = ONE_OF(5, HAT_SCARF, PIECE_NONE, HAT_COIF); break;
    case JOB_WASHER:     if (female) { l.over[0] = OVER_APRON_W; l.hat = ONE_OF(5, HAT_COIF, HAT_SCARF); } l.arms = female ? ARMS_ROLLED_W : ARMS_ROLLED; break;
    case JOB_WOODCUTTER: l.arms = female ? ARMS_ROLLED_W : ARMS_ROLLED; l.hat = ONE_OF(5, HAT_CAP, HAT_FELT, HAT_CAP, PIECE_NONE); break;
    case JOB_FARMER:     l.hat = female ? ONE_OF(5, HAT_SCARF, HAT_STRAW) : ONE_OF(5, HAT_STRAW, HAT_STRAW, HAT_FELT); break;
    case JOB_HERBALIST:  l.over[0] = female ? OVER_SHAWL : PIECE_NONE; l.hat = female ? ONE_OF(5, PIECE_NONE, HAT_SCARF) : HAT_HOOD; break;
    case JOB_WATCH:
        l.legs = LEGS_HOSE; l.body = BODY_TUNIC; l.over[0] = OVER_TABARD; l.arms = ARMS_MAIL; l.hat = HAT_HELMET; l.hair = PIECE_NONE;
        break;
    case JOB_PRIEST:     l.legs = LEGS_DRESS; l.body = BODY_ROBE; l.arms = ARMS_WIDE; l.over[0] = OVER_COWL; l.hat = ONE_OF(5, HAT_HOOD, PIECE_NONE); break;
    case JOB_LIBRARIAN:  l.legs = LEGS_DRESS; l.body = BODY_ROBE; l.arms = ARMS_WIDE; l.over[0] = OVER_COWL; if (!female) l.hair = HAIR_RING; break;
    case JOB_MERCHANT:   if (!female) l.body = BODY_COAT; l.over[0] = OVER_FUR; l.hat = ONE_OF(5, HAT_CAP, HAT_FELT, PIECE_NONE); break;
    case JOB_ELDER:      if (!female) { l.body = BODY_COAT; l.beard = ONE_OF(3, BEARD_LONG, BEARD_FULL); } l.over[0] = female ? OVER_SHAWL : PIECE_NONE; break;
    default:             break;
    }
    if (grown && female && garb == GARB_PLAIN && !l.hat && age >= 50) l.hat = ONE_OF(6, HAT_SCARF, HAT_COIF);
    if (grown && female && garb == GARB_PLAIN && !l.over[0]) l.over[0] = ONE_OF(7, OVER_APRON_W, OVER_SHAWL, PIECE_NONE);
    if (l.hat == HAT_HOOD || l.hat == HAT_HELMET) l.hair = PIECE_NONE;
    l.paint = figure_paint_of(seed, garb, female, age / 4 * 4);
    l.paint.beard = l.beard != PIECE_NONE;
    l.paint.soot = job == JOB_SMITH;
    return l;
}

PersonLook person_look_settler(CampNpc who)
{
    PersonLook l;
    switch (who) {
    case NPC_PEDLAR:      /* Grete: stout, a red scarf, her best apron */
        l = (PersonLook){ LEGS_DRESS, BODY_DRESS, { OVER_APRON_W, OVER_SHAWL }, ARMS_SLEEVE_W, FACE_MATRON, HAIR_BUN, PIECE_NONE, HAT_SCARF, figure_paint_of(3, GARB_PLAIN, true, 52) };
        l.paint.cloth = (Dye){ 78, 92, 62 }; l.paint.trim = (Dye){ 150, 112, 48 }; l.paint.shawl = (Dye){ 142, 54, 44 }; l.paint.hair = (Dye){ 138, 128, 116 };
        l.paint.apron = (Dye){ 190, 176, 146 };
        l.paint.weave = 1;
        break;
    case NPC_RUNESMITH:   /* Bertolt: bald, iron rings in a rust-red beard */
        l = (PersonLook){ LEGS_HOSE, BODY_TUNIC, { OVER_BIB, PIECE_NONE }, ARMS_ROLLED, FACE_BROAD, HAIR_RING, BEARD_PLAIT, PIECE_NONE, figure_paint_of(12, GARB_APRON_LEATHER, false, 44) };
        l.paint.cloth = (Dye){ 128, 112, 90 }; l.paint.hair = (Dye){ 150, 84, 46 }; l.paint.trim = (Dye){ 90, 70, 104 };
        l.paint.beard = l.paint.soot = 1;
        l.paint.weave = 5;
        break;
    default:              /* Brother Anselm: thin, pale, ink on everything */
        l = (PersonLook){ LEGS_DRESS, BODY_ROBE, { OVER_COWL, PIECE_NONE }, ARMS_WIDE, FACE_OLD, HAIR_RING, BEARD_SHORT, PIECE_NONE, figure_paint_of(7, GARB_ROBE, false, 60) };
        l.paint.cloth = (Dye){ 74, 62, 60 }; l.paint.hood = (Dye){ 62, 52, 52 }; l.paint.trim = (Dye){ 168, 144, 98 }; l.paint.skin = (Dye){ 196, 162, 136 }; l.paint.hair = (Dye){ 104, 98, 92 };
        l.paint.beard = 1;
        break;
    }
    return l;
}
