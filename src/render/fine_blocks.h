/* fine_blocks.h - the small blocks a building is made of, for the world's
 * fragment shader (world_render.c).
 *
 * The simulation builds houses from blocks of 25 cm. Cut into small ones a
 * house would have many times the faces, so these are worked out per pixel
 * instead: BUILT_PER_BLOCK of them along every edge of a big one. The patterns
 * are laid out in fourteenths of a big block, FINE_PER_BLOCK, and a small
 * block shows what lies at its middle. What a big block is made of says how deep
 * each small one lies (masonry with its joints, planks, straw, shingles) and
 * the eye's ray is followed through them, so near by they hide each other as
 * real ones do. Further off the relief is flat, then the pattern is averaged,
 * then it is gone: it never flickers.
 *
 * block_mesh.c writes the Block of a face into the alpha of its colour, with
 * FINE_UPRIGHT where the grain runs up the face. The GLSL below knows the
 * blocks by number; block_mesh.c checks that they still mean the same. */
#ifndef PG_FINE_BLOCKS_H
#define PG_FINE_BLOCKS_H

#define FINE_PER_BLOCK 14
/* THE size of the ground's blocks, and of trees, rocks and bushes: how many go
 * along 25 cm. 14 is the mage's 1.8 cm, 7 is 3.6 cm, 5 is 5 cm, 3 is 8.3 cm.
 * Everything follows this one number: patterns, banks, cuts, grass. */
#ifndef LAND_PER_BLOCK
#define LAND_PER_BLOCK 3
#endif
#define LAND_BLOCK     (0.25f / LAND_PER_BLOCK)
/* And of everything built: walls, roofs, floors. Near the ground's, so that a
 * house belongs to the land it stands on, and still fine enough for joints. */
#ifndef BUILT_PER_BLOCK
#define BUILT_PER_BLOCK 5
#endif
#define FINE_TEXT_(x)  #x
#define FINE_TEXT(x)   FINE_TEXT_(x)
#define FINE_UPRIGHT   64    /* a bit in the alpha, above every Block */

/* A wall's lowest row of blocks, where it stands on level ground: earth and
 * moss have crept up it, see fineFoot. */
#define FINE_FOOT        128

/* The ground is no Block; it is what its colour says, see fineGround. */
#define FINE_GROUND_TOP  56
#define FINE_GROUND_SIDE 57
/* 58 to 62 are the stuffs of single things, see fine_props.h. */

/* The browser gets the pattern flat, one look at it for each pixel, and looks
 * in one single place. Windows turns WebGL shaders into Direct3D ones, copies
 * a function into every place that calls it and unrolls the walk into the
 * small blocks: with ten calls of fineAt the game stood at "Loading" for
 * minutes. So fineShape only notes there what to look up, and fineLate, once
 * at the end of main, does it. */
#ifdef __EMSCRIPTEN__
#define FINE_NOTE_GLSL \
    "ivec2 fineCell = ivec2(0);\n" \
    "int fineStuff = -1;\n"                /* -1: nothing noted */ \
    "float fineFade = 0.0, fineWeight = 1.0;\n" \
    "vec3 fineNote(ivec2 c, int m, float fade) { fineCell = c; fineStuff = m; fineFade = fade; return vec3(1.0); }\n"
#define FINE_LATE_GLSL \
    "vec3 fineLate() {\n" \
    "    if (fineStuff < 0) return vec3(1.0);\n" \
    "#ifdef FAR_LAND\n"                    /* nothing out there has a pattern */ \
    "    return vec3(1.0);\n" \
    "#else\n" \
    "    return mix(vec3(1.0), mix(fineAt(fineCell, fineStuff).rgb, vec3(0.94), fineFade), fineWeight);\n" \
    "#endif\n" \
    "}\n"
#define FINE_FLAT_GLSL "    return fineNote(ivec2(floor(q)), m, smoothstep(0.6, 2.5, wide));\n#if 0\n"
#define FINE_FLAT_END_GLSL "#endif\n"
#define FINE_WEIGHT_GLSL "            fineWeight = fine;\n"
#else
#define FINE_NOTE_GLSL \
    "vec4 fineAt(ivec2 c, int m);\n" \
    "vec3 fineNote(ivec2 c, int m, float fade) { return mix(fineAt(c, m).rgb, vec3(0.94), fade); }\n"
#define FINE_LATE_GLSL "vec3 fineLate() { return vec3(1.0); }\n"
#define FINE_FLAT_GLSL ""
#define FINE_FLAT_END_GLSL ""
#define FINE_WEIGHT_GLSL ""
#endif

#define FINE_GLSL \
    "const float LAND = " FINE_TEXT(LAND_PER_BLOCK) ".0, BUILT = " FINE_TEXT(BUILT_PER_BLOCK) ".0;\n" \
    "const int LINE = (14 + " FINE_TEXT(BUILT_PER_BLOCK) " - 1) / " FINE_TEXT(BUILT_PER_BLOCK) ";\n"   /* a joint is one block wide, whatever its size */ \
    "float fineGreen = 0.0, fineRock = 0.0;\n"   /* how much of the ground is grown over, or stone */ \
    "uniform float fineBlocks;\n"        /* small blocks per metre; 0: not a building */ \
    FINE_NOTE_GLSL \
    "uint fineHash(ivec2 c, int k) {\n" \
    "    uint h = uint(c.x) * 73856093u ^ uint(c.y) * 19349663u ^ uint(k) * 83492791u;\n" \
    "    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;\n" \
    "    return h;\n" \
    "}\n" \
    "float fineRnd(ivec2 c, int k) { return float(fineHash(c, k) & 1023u) / 1023.0; }\n" \
    "int fineDiv(int a, int b) { return int(floor((float(a) + 0.5) / float(b))); }\n"   /* whole-number division is slow to translate and to run */ \
    /* Nothing here was built with a level: a slow noise, 0..1, `wide` blocks to
     * a hill, bends courses, wears walls hollow and says where plaster fell. */ \
    "float fineSlow(ivec2 c, ivec2 wide, int k) {\n" \
    "    ivec2 n = ivec2(fineDiv(c.x, wide.x), fineDiv(c.y, wide.y));\n" \
    "    vec2 t = (vec2(c - n * wide) + 0.5) / vec2(wide); t = t * t * (3.0 - 2.0 * t);\n" \
    "    return mix(mix(fineRnd(n, k), fineRnd(n + ivec2(1, 0), k), t.x), mix(fineRnd(n + ivec2(0, 1), k), fineRnd(n + ivec2(1, 1), k), t.x), t.y);\n" \
    "}\n" \
    /* Rows of `tall` small blocks, cut into lengths about `wide`, every row on
     * its own: the brick, and where in it this one lies. */ \
    "void fineCourse(ivec2 c, int tall, int wide, out ivec2 brick, out ivec2 at, out int len) {\n" \
    "    int row = fineDiv(c.y, tall);\n" \
    "    int x = c.x + int(fineHash(ivec2(row, 7), 1) % uint(wide));\n" \
    "    int n = fineDiv(x, wide);\n" \
    "    int here = n * wide + int(fineHash(ivec2(n, row), 2) % uint(wide / 3 + 1));\n" \
    "    if (x < here) { n -= 1; here = n * wide + int(fineHash(ivec2(n, row), 2) % uint(wide / 3 + 1)); }\n" \
    "    int next = (n + 1) * wide + int(fineHash(ivec2(n + 1, row), 2) % uint(wide / 3 + 1));\n" \
    "    brick = ivec2(n, row);\n" \
    "    at = ivec2(x - here, c.y - row * tall);\n" \
    "    len = next - here;\n" \
    "}\n" \
    /* rgb: what the colour of the big block is multiplied with; a: how many
     * small blocks deep this one lies */ \
    "vec4 fineAt(ivec2 c, int m) {\n" \
    "    bool upright = m >= 64;\n" \
    "    m &= 63;\n" \
    "    bool land = m >= 56 && m != 61;\n" \
    "    if (m != 61) c = ivec2(floor((vec2(c) + 0.5) * (14.0 / (land ? LAND : BUILT))));\n"   /* the patterns are drawn for 14; larger blocks each show one spot of them */ \
    "    float grain = fineRnd(c, 3), tone = 0.93 + 0.14 * grain, deep = 0.0;\n" \
    "    vec3 tint = vec3(1.0);\n" \
    "    ivec2 b, at; int len;\n" \
    /* where the plaster has come off, brick shows, and some still hangs on the brick */ \
    "    if (m >= 11 && m <= 15) {\n" \
    "        float hold = fineSlow(c, ivec2(23, 17), 30) + 0.45 * fineSlow(c, ivec2(6, 5), 31);\n" \
    "        if (m < 15 && hold > 1.10) { m = 15; tint = vec3(0.66, 0.46, 0.42); deep = 1.0; }\n" \
    "        else if (m < 15 && hold > 1.05) tint = vec3(0.70);\n" \
    "        else if (m == 15 && hold < 0.52) { m = 11; tint = vec3(1.42, 2.0, 2.15); }\n" \
    "    }\n" \
    "    vec3 under = tint; float sunk = deep; deep = 0.0;\n" \
    "    if (m < 2 || m == 26 || m == 38 || m == 40) {\n"               /* small shapes of their own, and water */ \
    "    } else if (m <= 6 || m == 15) {\n"                                 /* stone in courses, cobble, brick */ \
    "        int tall = m == 15 ? max(4, 2 * LINE) : m == 6 ? (LINE == 1 ? 7 : LINE == 2 ? 10 : 14) : LINE == 1 ? 14 : 28, wide = m == 15 ? 4 + 4 * LINE : m == 6 ? 7 + 4 * LINE : LINE == 1 ? 22 : 34;\n" \
    "        c.y += int(6.0 * fineSlow(c, ivec2(47, 90), 32));\n"         /* no course runs level */ \
    "        fineCourse(c, tall, wide, b, at, len);\n" \
    "        float own = fineRnd(b, 4);\n" \
    "        if (m < 6 && own < 0.45) {\n"                       /* some stones are two thin ones */ \
    "            tall /= 2; b.y = b.y * 2 + 9000 + (at.y >= tall ? 1 : 0); at.y = at.y % tall; own = fineRnd(b, 5);\n" \
    "        }\n" \
    "        bool joint = at.x < LINE || at.y < LINE;\n" \
    "        bool corner = LINE == 1 && (at.x == 1 || at.x == len - 1) && (at.y == 1 || at.y == tall - 1);\n" \
    "        bool rim = LINE > 1 || at.x == 1 || at.y == 1 || at.x == len - 1 || at.y == tall - 1;\n" \
    "        tint = vec3(0.70 + 0.50 * own);\n" \
    "        tint = mix(tint, tint * vec3(1.08, 1.0, 0.90), fineRnd(b, 6));\n" \
    "        if (joint || (corner && m != 15)) { deep = m == 15 ? 1.0 : 2.0; tint = vec3(m == 15 ? 0.95 : 0.62); }\n" \
    "        else if (m != 15) deep = rim && grain < 0.55 ? 1.0 : grain > 0.94 ? 1.0 : 0.0;\n" \
    "        float lost = fineRnd(b, 33);\n" \
    "        if (!joint && lost < 0.05) { deep = 3.0; tint *= 0.55; }\n"           /* fallen out */ \
    "        else if (!joint && lost < 0.30) deep += 1.0;\n"                       /* set back */ \
    "        if (m == 5 && fineRnd(ivec2(fineDiv(c.x, max(3, LINE)), fineDiv(c.y, max(2, LINE))), 8) < 0.45) { tint *= vec3(0.86, 1.10, 0.66); deep = max(deep - 1.0, 0.0); }\n" \
    "    } else if (m <= 10) {\n"                                       /* beams and boards, the grain along them */ \
    "        ivec2 g = upright ? c.yx : c;\n"                           /* g.x runs along the grain */ \
    "        int board = m >= 9 ? 7 : 14, n = fineDiv(g.y, board), y = g.y - n * board;\n" \
    "        float line = fineRnd(ivec2(fineDiv(g.x + int(fineHash(ivec2(g.y, n), 1) % 11u), 11), g.y), 9);\n" \
    "        tint = vec3(0.78 + 0.40 * line);\n" \
    "        deep = line < 0.16 ? 1.0 : 0.0;\n" \
    "        if (m >= 9) {\n" \
    "            tint *= 0.86 + 0.28 * fineRnd(ivec2(n, 3), 10);\n" \
    "            if (y < LINE && (LINE < 4 || (n & 1) == 0)) { deep = 2.0; tint *= 0.6; }\n" \
    "            int e = g.x + int(fineHash(ivec2(n, 5), 1) % 70u), k = e - fineDiv(e, 70) * 70;\n" \
    "            if (k < LINE) { deep = 2.0; tint *= 0.6; }\n" \
    "            else if (LINE == 1 && (k == 2 || k == 68) && (y == 2 || y == 5)) { tint = vec3(0.45, 0.45, 0.5); deep = 0.0; }\n"   /* nails */ \
    "        } else if ((y < LINE || LINE == 1 && y == 13) && fineSlow(ivec2(g.x, n), ivec2(9, 1), 34) < 0.45) { deep = 3.0; tint *= 0.55; }\n"   /* hewn by hand */ \
    "        else if (fineSlow(g, ivec2(40, 3), 35) > 0.80) { deep = 2.0; tint *= 0.5; }\n"                        /* split along the grain */ \
    "        else if (fineRnd(ivec2(fineDiv(g.x, 9), fineDiv(g.y, 5)), 11) < 0.07) { tint *= 0.62; deep = 1.0; }\n"   /* knots */ \
    "    } else if (m <= 14) {\n"                                       /* plaster: trowel marks, pits, a crack */ \
    "        float broad = fineRnd(ivec2(fineDiv(c.x + 2 * fineDiv(c.y, 3), 9), fineDiv(c.y, 3)), 12);\n" \
    "        tint = vec3(0.92 + 0.13 * broad);\n" \
    "        deep = floor(2.6 * fineSlow(c, ivec2(31, 25), 36));\n"                 /* bellied and hollow */ \
    "        float patchy = fineRnd(ivec2(fineDiv(c.x, 5), fineDiv(c.y, 4)), 13);\n" \
    "        if (patchy < 0.10 && grain < 0.75) { deep += 1.0; tint *= 0.80; }\n" \
    "        int cx = c.x - fineDiv(c.x, 61) * 61, wander = int(fineHash(ivec2(fineDiv(c.x, 61), fineDiv(c.y, 4)), 14) % 5u);\n" \
    "        if (cx >= 20 + wander && cx < 20 + wander + LINE && fineRnd(ivec2(fineDiv(c.x, 61), fineDiv(c.y, 40)), 15) < 0.55) { deep += 1.0; tint *= 0.5; }\n" \
    "    } else if (m <= 17 || m == 33 || m == 48) {\n"                            /* thatch and straw: stalks, bound in rows */ \
    "        ivec2 g = m == 33 && !upright ? c.yx : c;\n" \
    "        g.y += int(9.0 * fineSlow(g, ivec2(37, 60), 37)) + int(fineHash(ivec2(g.x, 1), 1) % 6u);\n" \
    "        int row = fineDiv(g.y, 14);\n" \
    "        float stalk = fineRnd(ivec2(g.x, row), 16);\n" \
    "        tint = vec3(0.62 + 0.62 * stalk);\n" \
    "        tint = mix(tint, tint * vec3(1.12, 1.02, 0.78), fineRnd(ivec2(g.x, row), 17));\n" \
    "        deep = floor(stalk * 2.99);\n" \
    "        deep = 2.0 - deep;\n" \
    "        int y = g.y - row * 14;\n" \
    "        if (y < LINE) { deep = 3.0; tint *= 0.55; }\n" \
    "        float thin = fineSlow(g, ivec2(19, 26), 38);\n" \
    "        if (thin > 0.80) { tint *= 0.58; deep = min(deep + 1.0, 3.0); }\n"    /* rotten through */ \
    "        else if (thin < 0.16) tint *= vec3(1.22, 1.16, 1.0);\n"               /* mended not long ago */ \
    "    } else if (m <= 21 || m == 49) {\n"                                       /* slates and tiles, each lapping over the next */ \
    "        c.y += int(5.0 * fineSlow(c, ivec2(43, 70), 39));\n" \
    "        c.y += int(fineHash(ivec2(fineDiv(c.x + (fineDiv(c.y, 7) & 1) * 4, 8), fineDiv(c.y, 7)), 40) % 9u) / 7;\n"   /* slipped */ \
    "        int row = fineDiv(c.y, 7), x = c.x + (row & 1) * 4, n = fineDiv(x, 8);\n" \
    "        ivec2 l = ivec2(x - n * 8, c.y - row * 7);\n" \
    "        float own = fineRnd(ivec2(n, row), 18);\n" \
    "        tint = vec3(0.62 + 0.62 * own);\n" \
    "        deep = l.y >= 5 ? 2.0 : l.y >= 2 ? 1.0 : 0.0;\n" \
    "        if (l.x < LINE) { deep = min(deep + 1.0, 3.0); tint *= 0.6; }\n" \
    "        if (LINE == 1 && l.y == 0 && (l.x == 1 || l.x == 7 || own < 0.12)) { deep = 2.0; tint *= 0.7; }\n" \
    "        float gone = fineSlow(ivec2(n, row), ivec2(5, 4), 41);\n" \
    "        if (gone > 0.80 && own > 0.25 || own > 0.985) { deep = 3.0; tint = (l.y == 3 ? 0.35 : 0.62) * vec3(1.0, 0.80, 0.62); }\n"   /* laths */ \
    "    } else if (m <= 25) {\n"                                       /* panes in lead */ \
    "        int p = c.x + c.y, q = c.x - c.y;\n" \
    "        ivec2 g = c - ivec2(fineDiv(c.x, 14), fineDiv(c.y, 14)) * 14;\n" \
    "        bool lead = LINE == 1 ? p - fineDiv(p, 7) * 7 == 0 || q - fineDiv(q, 7) * 7 == 0 : min(g.x, g.y) < LINE;\n" \
    "        float pane = fineRnd(ivec2(fineDiv(p, 7), fineDiv(q, 7)), 19);\n" \
    "        tint = lead ? vec3(0.30) : vec3(0.82 + 0.34 * pane);\n" \
    "        deep = lead ? 0.0 : 1.0;\n" \
    "        tone = 0.98 + 0.04 * grain;\n" \
    "    } else if (m == 27 || m == 28) {\n"                            /* iron and gold: hammered */ \
    "        tint = vec3(0.86 + 0.28 * fineRnd(ivec2(fineDiv(c.x, 3), fineDiv(c.y, 3)), 20));\n" \
    "    } else if (m == 29) {\n"                                       /* coal in lumps */ \
    "        float lump = fineRnd(ivec2(fineDiv(c.x, 3), fineDiv(c.y, 3)), 21);\n" \
    "        tint = vec3(0.6 + 0.9 * lump); deep = floor(lump * 2.99);\n" \
    "    } else if (m <= 32 || m == 42 || m == 43) {\n"                 /* woven: folds and threads */ \
    "        float fold = sin(float(c.x) * 0.55 + 2.0 * fineRnd(ivec2(fineDiv(c.y, 28), 2), 22));\n" \
    "        tint = vec3(0.92 + 0.10 * fold + (((c.x + c.y) & 1) == 0 ? 0.04 : -0.04));\n" \
    "        deep = fold < -0.75 ? 1.0 : 0.0;\n" \
    "    } else if (m <= 37) {\n"                                       /* a shelf of books, no two alike */ \
    "        int shelf = fineDiv(c.y, 14), n = fineDiv(c.x, 4), x = c.x - n * 4, y = c.y - shelf * 14;\n" \
    "        float own = fineRnd(ivec2(n, shelf), 23), tall = 9.0 + floor(4.0 * fineRnd(ivec2(n, shelf), 24));\n" \
    "        tint = mix(vec3(0.55 + 0.75 * own), vec3(1.5, 0.75, 0.6) * (0.6 + 0.4 * own), step(0.7, fineRnd(ivec2(n, shelf), 25)));\n" \
    "        deep = own < 0.3 ? 1.0 : 0.0;\n" \
    "        if (x == 0 || float(y) >= tall) { deep = 3.0; tint = vec3(0.25); }\n" \
    "        else if (y == 0) { deep = 2.0; tint = vec3(0.4); }\n" \
    "        else if (y == 3 || float(y) == tall - 2.0) tint = own > 0.45 ? vec3(1.7, 1.45, 0.8) : tint * 0.7;\n" \
    "    } else if (m == 56 || m == 57 || m == 60) {\n" \
    "        float clump = 0.65 * fineSlow(c, ivec2(11, 9), 60) + 0.35 * fineRnd(ivec2(fineDiv(c.x, 2), fineDiv(c.y, 2)), 61);\n" \
    "        bool sod = m == 57 && c.y - fineDiv(c.y, 14) * 14 >= 10 + int(fineHash(ivec2(c.x, 3), 62) % 4u);\n"    /* turf hangs over the edge */ \
    "        if (clump < fineGreen && (m != 57 || sod)) {\n"                                                         /* moss and short grass */ \
    "            float blade = fineRnd(c, 63);\n" \
    "            tint = vec3(0.70 + 0.62 * blade) * vec3(0.96, 1.10, 0.78); deep = blade > 0.62 ? 0.0 : 1.0;\n" \
    "        } else if (fineSlow(c, ivec2(17, 14), 64) < fineRock) {\n"                                               /* rock, split into slabs */ \
    "            float bed = fineSlow(c, ivec2(43, 19), 65) + 0.30 * fineSlow(c, ivec2(9, 7), 66);\n" \
    "            float shelf = bed * 7.0, own = fineRnd(ivec2(int(floor(shelf)), 5), 73);\n"                         /* beds that lie over each other */ \
    "            tint = vec3(0.80 + 0.26 * own + 0.16 * fineRnd(ivec2(fineDiv(c.x, 2), c.y), 74)); deep = floor(own * 2.99);\n" \
    "            if (fract(shelf) < 0.10 && fineSlow(c, ivec2(23, 21), 75) > 0.42) { deep = 3.0; tint = vec3(0.66); }\n"  /* a crack that comes and goes */ \
    "        } else {\n"                                                                                             /* earth: crumbs, pebbles, litter */ \
    "            ivec2 p = ivec2(fineDiv(c.x, 3), fineDiv(c.y, 2));\n" \
    "            float stone = fineRnd(p, 67), crumb = fineRnd(ivec2(fineDiv(c.x + (c.y & 1), 2), c.y), 68);\n" \
    "            tint = vec3(0.74 + 0.40 * crumb); deep = 1.0 + floor(crumb * 1.99);\n" \
    "            if (m == 57) tint *= 0.80 + 0.28 * fineRnd(ivec2(fineDiv(c.x, 40), fineDiv(c.y, 3)), 69);\n" \
    "            if (stone > 1.02 - 0.12 * fineSlow(c, ivec2(37, 33), 70)) { tint = vec3(1.16, 1.20, 1.28) * (0.80 + 0.35 * crumb); deep = 0.0; }\n" \
    "            else if (m == 56 && grain > 1.03 - 0.05 * fineSlow(c, ivec2(53, 47), 71)) { tint = mix(vec3(1.55, 1.12, 0.66), vec3(0.62, 0.50, 0.42), fineRnd(c, 72)); deep = 0.0; }\n" \
    "        }\n" \
    "    } else if (m == 58) {\n"                                       /* bark: ribs that run up, and the cracks between */ \
    "        if (0.65 * fineSlow(c, ivec2(9, 13), 80) + 0.35 * fineRnd(ivec2(fineDiv(c.x, 2), fineDiv(c.y, 2)), 81) < fineGreen) {\n" \
    "            tint = vec3(0.70 + 0.55 * grain); deep = floor(grain * 1.99);\n"                                    /* moss */ \
    "        } else {\n" \
    "            c.x += int(5.0 * fineSlow(c, ivec2(17, 29), 82));\n" \
    "            int rib = fineDiv(c.x, 4);\n" \
    "            float own = fineRnd(ivec2(rib, fineDiv(c.y + int(fineHash(ivec2(rib, 5), 83) % 17u), 17)), 84);\n" \
    "            tint = vec3(0.80 + 0.36 * own + 0.14 * (grain - 0.5)); deep = floor(own * 1.99);\n" \
    "            if (c.x - rib * 4 == 0 && fineRnd(ivec2(rib, fineDiv(c.y, 6)), 85) > 0.25) { deep = 3.0; tint = vec3(0.62); }\n" \
    "        }\n" \
    "    } else if (m == 59) {\n"                                       /* leaves, one over the other, and gaps between twigs */ \
    "        ivec2 leaf = ivec2(fineDiv(c.x + (fineDiv(c.y, 2) & 1), 2), fineDiv(c.y, 2));\n" \
    "        float own = 0.6 * fineRnd(leaf, 86) + 0.4 * grain;\n" \
    "        tint = vec3(0.62 + 0.80 * own); deep = floor((1.0 - own) * 2.99);\n" \
    "        if (0.7 * fineSlow(c, ivec2(6, 5), 87) + 0.3 * fineRnd(leaf, 88) > 0.68) { tint = vec3(0.42); deep = 3.0; }\n" \
    "    } else if (m == 61 || m == 62) {\n"                            /* hide and fur; caps, petals and all else */ \
    "        float tuft = fineRnd(ivec2(c.x, fineDiv(c.y + (c.x & 1), 2)), 89);\n" \
    "        tint = vec3(0.84 + 0.24 * tuft + 0.10 * (grain - 0.5));\n" \
    "    } else if (m == 39) {\n"                                       /* dug earth */ \
    "        float lump = fineRnd(ivec2(fineDiv(c.x, 2), fineDiv(c.y, 2)), 26);\n" \
    "        tint = vec3(0.72 + 0.5 * lump); deep = floor(lump * 2.99);\n" \
    "    }\n" \
    "    deep = min(deep + sunk, 3.0);\n" \
    "    vec3 lit = tint * under * tone * (1.0 - 0.10 * deep);\n" \
    "    return vec4(lit, m == 61 ? deep : deep * (land ? LAND : BUILT) / 14.0);\n" \
    "}\n" \
    /* Years of rain: runs down the walls, soot, green damp. Seen from afar too. */ \
    "vec3 fineAge(vec2 q, int axis, int m) {\n" \
    "    if (m < 2 || m >= 22 && m < 48) return vec3(1.0);\n" \
    "    ivec2 c = ivec2((floor(q * BUILT / 14.0) + 0.5) * 14.0 / BUILT);\n" \
    "    float patch_ = 0.6 * fineSlow(c, ivec2(97, 71), 50) + 0.4 * fineSlow(c, ivec2(29, 23), 51);\n" \
    "    vec3 t = vec3(0.70 + 0.52 * patch_);\n" \
    "    if (axis != 1) t *= 1.0 - 0.34 * smoothstep(0.62, 0.85, fineSlow(c, ivec2(5, 73), 52));\n" \
    "    return mix(t, t * vec3(0.80, 1.0, 0.66), 0.8 * smoothstep(0.66, 0.86, fineSlow(c, ivec2(61, 53), 53)));\n" \
    "}\n" \
    /* The colour at a point of a face, seen from viewPos. */ \
    "vec3 fineShape(vec3 at, vec3 normal, vec3 eye, int m) {\n" \
    "    vec3 a = abs(normal);\n" \
    "    int axis = a.x > 0.5 ? 0 : a.y > 0.5 ? 1 : 2;\n" \
    "    at -= normal * 0.001;\n" \
    "    vec3 ray = at - eye;\n" \
    "    vec2 q = (axis == 0 ? at.zy : axis == 1 ? at.xz : at.xy) * ((m & 63) >= 56 && (m & 63) != 61 ? 4.0 * LAND : 4.0 * BUILT);\n" \
    "    vec2 along = axis == 0 ? ray.zy : axis == 1 ? ray.xz : ray.xy;\n" \
    "    vec2 fx = dFdx(q), fy = dFdy(q);\n" \
    "    float wide = max(length(fx), length(fy));\n"                   /* small blocks to a pixel */ \
    "    if (wide > 5.0) return vec3(0.94);\n" \
    /* roofs climb in steps one small block deep: tread and riser are one straw or slate */ \
    "    if (axis == 1 && (((m & 63) >= 16 && (m & 63) <= 21) || (m & 63) >= 48 && (m & 63) < 56)) {\n" \
    "        ivec2 on = ivec2(int(floor(m >= 64 ? q.y : q.x)), int(floor(at.y * 4.0 * BUILT)));\n" \
    "        return fineNote(on, m & 63, smoothstep(0.6, 2.5, wide));\n" \
    "    }\n" \
    FINE_FLAT_GLSL \
    "    if (wide > 0.45) {\n"                                          /* too small to stand out: a mean of four */ \
    "        vec3 sum = fineAt(ivec2(floor(q + 0.25 * fx + 0.25 * fy)), m).rgb + fineAt(ivec2(floor(q - 0.25 * fx + 0.25 * fy)), m).rgb\n" \
    "                 + fineAt(ivec2(floor(q + 0.25 * fx - 0.25 * fy)), m).rgb + fineAt(ivec2(floor(q - 0.25 * fx - 0.25 * fy)), m).rgb;\n" \
    "        return mix(sum * 0.25, vec3(0.94), smoothstep(2.0, 5.0, wide));\n" \
    "    }\n" \
    "    vec2 go = along / max(abs(axis == 0 ? ray.x : axis == 1 ? ray.y : ray.z), 0.0001);\n"   /* sideways for every block inwards */ \
    "    ivec2 cell = ivec2(floor(q)), step_ = ivec2(sign(go));\n" \
    "    vec2 each = 1.0 / max(abs(go), vec2(0.0001));\n" \
    "    vec2 next = (vec2(cell) + max(vec2(step_), 0.0) - q) / (go + vec2(equal(go, vec2(0.0))));\n" \
    "    next = max(next, vec2(0.0)) + 10.0 * vec2(equal(go, vec2(0.0)));\n" \
    "    float in_ = 0.0, side = 1.0;\n" \
    "    vec4 look = fineAt(cell, m);\n" \
    "    for (int i = 0; i < 12; ++i) {\n" \
    "        float out_ = min(next.x, next.y);\n" \
    "        if (out_ >= look.a) break;\n"                              /* down onto its front */ \
    "        bool x = next.x < next.y;\n" \
    "        if (x) { cell.x += step_.x; next.x += each.x; } else { cell.y += step_.y; next.y += each.y; }\n" \
    "        in_ = out_;\n" \
    "        look = fineAt(cell, m);\n" \
    "        side = 1.0;\n" \
    "        if (in_ > look.a) {\n"                                     /* against its flank */ \
    "            side = x ? (step_.x > 0 ? 0.74 : 0.88) : axis == 1 ? (step_.y > 0 ? 0.70 : 0.92) : (step_.y > 0 ? 0.58 : 1.16);\n" \
    "            break;\n" \
    "        }\n" \
    "    }\n" \
    "    return look.rgb * mix(side, 1.0, smoothstep(0.25, 0.45, wide));\n" \
    FINE_FLAT_END_GLSL \
    "}\n" \
    /* The ground, whose colour tells what grows there. */ \
    "vec3 fineGround(vec3 at, vec3 normal, vec3 eye, vec3 c, bool bank) {\n" \
    "    float bright = max(max(c.r, max(c.g, c.b)), 0.001);\n" \
    "    fineGreen = clamp((c.g - max(c.r, c.b)) / bright * 5.0 + 0.45, 0.0, 1.0);\n" \
    "    fineRock = clamp(1.0 - (bright - min(c.r, min(c.g, c.b))) / bright * 4.5, 0.0, 1.0);\n" \
    "    fineRock = max(fineRock, abs(normal.y) > 0.5 ? 0.0 : 0.30) * (1.0 - smoothstep(0.45, 0.60, bright));\n"   /* snow is smooth */ \
    /* a bank is small blocks already: each has the colour of its top on every side */ \
    "    if (bank) return fineNote(ivec2(floor((at - normal * 0.008).xz * 4.0 * LAND)), 56, 0.0) * (abs(normal.y) > 0.5 ? 1.0 : 0.94);\n" \
    "    return fineShape(at, normal, eye, abs(normal.y) > 0.5 ? 56 : 57);\n" \
    "}\n" \
    /* A thing of a known stuff (fine_props.h), in its own space, where its
     * blocks stand straight. A creature bends, so its faces bring `uv`. */ \
    "vec3 fineThing(vec3 at, vec3 normal, vec3 eye, vec2 uv, vec3 c, int m) {\n" \
    "    if (m == 61) {\n" \
    "        float wide = max(length(dFdx(uv)), length(dFdy(uv)));\n" \
    "        return fineNote(ivec2(floor(uv)), m, smoothstep(0.5, 1.6, wide));\n" \
    "    }\n" \
    "    fineGreen = clamp((c.g - max(c.r, c.b)) / max(max(c.r, max(c.g, c.b)), 0.001) * 4.0 + 0.10, 0.0, 1.0);\n" \
    "    fineRock = 2.0;\n" \
    "    return fineShape(at, normal, eye, m);\n" \
    "}\n" \
    "vec3 fineLook(vec3 at, vec3 normal, vec3 eye, int m) {\n" \
    "    vec3 a = abs(normal);\n" \
    "    int axis = a.x > 0.5 ? 0 : a.y > 0.5 ? 1 : 2;\n" \
    "    int k = m & 63;\n" \
    "    bool roof = axis == 1 && (k >= 16 && k <= 21 || k >= 48);\n" \
    "    vec2 q = roof ? vec2(m >= 64 ? at.z : at.x, at.y - 0.001) : axis == 0 ? at.zy : axis == 1 ? at.xz : at.xy;\n" \
    "    return fineShape(at, normal, eye, m) * fineAge(q * fineBlocks, roof ? 0 : axis, k);\n" \
    "}\n" \
    /* What the lowest 25 cm of a wall are made of: up to a ragged edge it is the
     * ground they stand in, and over that they are damp. */ \
    "vec3 fineFoot(vec3 c, vec3 at, vec3 normal, inout int m) {\n" \
    "    if (m < 128) return c;\n" \
    "    m -= 128;\n" \
    "    at -= normal * 0.001;\n" \
    "    int along = int(floor((abs(normal.x) > 0.5 ? at.z : at.x) * 4.0 * BUILT)), up = int(floor(fract(at.y * 4.0) * BUILT));\n" \
    "    float edge = 0.4 + (BUILT - 1.0) * fineSlow(ivec2(along, 0), ivec2(11, 1), 90) * (0.6 + 0.6 * fineRnd(ivec2(fineDiv(along, 2), 1), 91));\n" \
    "    if (float(up) < edge) {\n" \
    "        m = 39;\n" \
    "        return mix(vec3(0.27, 0.24, 0.18), vec3(0.25, 0.30, 0.16), step(0.5, fineRnd(ivec2(fineDiv(along, 2), up), 92))) * (0.7 + 0.3 * dot(c, vec3(1.0)));\n" \
    "    }\n" \
    "    return c * mix(vec3(0.66, 0.74, 0.58), vec3(0.94), (float(up) + 0.5) / BUILT);\n" \
    "}\n" \
    FINE_LATE_GLSL

#endif
