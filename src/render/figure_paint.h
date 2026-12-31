/* figure_paint.h - what makes one of the people look like nobody else.
 *
 * The pieces in assets/people (tools/gen_people_assets.py) know what each of
 * their surfaces is made of and how much light falls on it, but no colour.
 * Everybody gets dyes of their own, and every block is painted with them: a
 * face with stubble, freckles and the marks of age, strands of hair, woven and
 * patched cloth, stitched hems, stains, soot and mud. All of it follows from
 * the seed of a person. Presentation only. */
#ifndef PG_FIGURE_PAINT_H
#define PG_FIGURE_PAINT_H

#include "voxel.h"
#include "../core/base.h"

/* The alpha of a vertex. The same list as STUFF in the generator. */
typedef enum FigureStuff {
    MADE_PLAIN = 1, MADE_FACE, MADE_SKIN, MADE_HAIR, MADE_BEARD, MADE_BROW, MADE_EYE, MADE_IRIS, MADE_LIP, MADE_CLOTH, MADE_TRIM, MADE_LINING, MADE_LINEN,
    MADE_LEATHER, MADE_DARK_LEATHER, MADE_METAL, MADE_GOLD, MADE_STRAW, MADE_HOSE, MADE_BOOT, MADE_FUR, MADE_ROPE, MADE_HOOD, MADE_APRON, MADE_TABARD,
    MADE_WOOD, MADE_PAPER, MADE_MAIL, MADE_SHAWL, MADE_GREEN, MADE_WATER
} FigureStuff;

/* The clothes of a trade. */
typedef enum FigureGarb {
    GARB_PLAIN = 0, GARB_APRON_LEATHER, GARB_APRON_LINEN, GARB_TABARD, GARB_ROBE, GARB_RICH, GARB_ROLLED, GARB_COUNT
} FigureGarb;

typedef struct Dye { u8 r, g, b; } Dye;

/* Bytes only, so that two can be compared with memcmp. */
typedef struct FigurePaint {
    Dye skin, hair, eyes, cloth, trim, shawl, hood, apron, hose;
    u8  garb;        /* FigureGarb */
    u8  weave;       /* how the cloth is patterned */
    u8  female, beard;
    u8  age;         /* years */
    u8  soot;        /* 1: works at a fire */
    u8  seed[4];     /* the person: patches, scars, stains */
} FigurePaint;

/* Dyes as a person of that seed would have them; change what is known better. */
FigurePaint figure_paint_of(u32 seed, FigureGarb garb, bool female, u32 age);

/* A VoxelPaint.side with a FigurePaint as its data. */
void figure_paint_side(const void *paint, unsigned char stuff, Vector3 at, Vector3 normal, Vector3 *color);

#endif
