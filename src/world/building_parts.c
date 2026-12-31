/* building_parts.c - windows, doors and furniture, drawn in text.
 *
 * A part is d pictures of w by h blocks, from its front to its back, each
 * picture from top to bottom. For windows and doors the first picture stands
 * one block in front of the wall. To add a part: draw it here, name it in
 * building_cut.h.
 *
 *   (space) leave what is there     .  air
 *   # stone   % dark stone   = pale stone   T timber   t dark timber
 *   P plank   p dark plank   g glass   R B stained glass   L lantern
 *   i iron    o gold   k coal   r b cloth   l linen   s straw   w water
 *   1 2 3 4 books   f flame   c candle   v V red, blue banner */
#include "building_cut.h"

static const Part PARTS[PART_COUNT] = {
    /* a pane with a cross bar, a sill in front */
    [PART_WINDOW] = { 5, 6, 2,
        "     "
        "     "
        "     "
        "     "
        "     "
        "ttttt"

        "ttttt"
        "tgtgt"
        "tgtgt"
        "ttttt"
        "tgtgt"
        "ttttt" },
    /* the same with shutters thrown open */
    [PART_WINDOW_SHUTTERS] = { 9, 6, 2,
        "         "
        "pp     pp"
        "PP     PP"
        "PP     PP"
        "pp     pp"
        "  ttttt  "

        "  ttttt  "
        "  tgtgt  "
        "  tgtgt  "
        "  ttttt  "
        "  tgtgt  "
        "  ttttt  " },
    /* a flower box under it */
    [PART_WINDOW_BOX] = { 6, 7, 2,
        "      "
        "      "
        "      "
        "      "
        "      "
        "rsrrsr"
        "tttttt"

        "tttttt"
        "tggggt"
        "tggggt"
        "tttttt"
        "tggggt"
        "tttttt"
        "      " },
    [PART_WINDOW_ARCHED] = { 6, 9, 2,
        "  ==  "
        " =  = "
        "=    ="
        "      "
        "      "
        "      "
        "      "
        "      "
        "======"

        " ==== "
        "==gg=="
        "=gggg="
        "=giig="
        "=gggg="
        "=gggg="
        "=giig="
        "=gggg="
        "======" },
    /* two lights and a round eye, for halls */
    [PART_WINDOW_TALL] = { 9, 20, 2,
        "   ===   "
        "  =   =  "
        " =     = "
        "=       ="
        "         " "         " "         " "         " "         " "         " "         " "         "
        "         " "         " "         " "         " "         " "         " "         "
        "========="

        "  =====  "
        " ==ggg== "
        "==ggggg=="
        "=ggg=ggg="
        "=gg===gg="
        "=ggg=ggg="
        "=ggg=ggg="
        "=iii=iii="
        "=ggg=ggg="
        "=ggg=ggg="
        "=ggg=ggg="
        "=iii=iii="
        "=ggg=ggg="
        "=ggg=ggg="
        "=ggg=ggg="
        "=iii=iii="
        "=ggg=ggg="
        "=ggg=ggg="
        "=ggg=ggg="
        "=========" },
    [PART_WINDOW_STAINED] = { 7, 16, 2,
        "   =   "
        "  = =  "
        " =   = "
        "=     ="
        "       " "       " "       " "       " "       " "       " "       " "       " "       " "       " "       "
        "======="

        "  ===  "
        " ==g== "
        "==gRg=="
        "=gRgRg="
        "=RgBgR="
        "=gBgBg="
        "=BgRgB="
        "=gRgRg="
        "=RgBgR="
        "=gBgBg="
        "=BgRgB="
        "=gRgRg="
        "=RgBgR="
        "=gBgBg="
        "=BgRgB="
        "=======" },
    [PART_SLIT] = { 3, 8, 1,
        "==="
        "=.="
        "=.="
        "=.="
        "=.="
        "=.="
        "=.="
        "===" },
    /* the leaf stands open, folded back into the room */
    [PART_DOOR] = { 8, 11, 7,
        "tttttttt"
        "t      t" "t      t" "t      t" "t      t" "t      t" "t      t" "t      t" "t      t" "t      t" "t      t"

        "tttttttt"
        "t......t" "t......t" "t......t" "t......t" "t......t" "t......t" "t......t" "t......t" "t......t" "t......t"

        "        "
        "i...... " "P...... " "P...... " "P...... " "P...... " "P...... " "P...... " "P...... " "i...... " "P...... "

        "        "
        "i...... " "p...... " "p...... " "p...... " "p...... " "p...... " "p...... " "p...... " "i...... " "p...... "

        "        "
        "i...... " "P...... " "P...... " "P...... " "P...... " "P...... " "P...... " "P...... " "i...... " "P...... "

        "        "
        "i...... " "p...... " "p...... " "p...... " "p...... " "p...... " "p...... " "p...... " "i...... " "p...... "

        "        "
        "i...... " "P...... " "P...... " "P...... " "P...... " "o...... " "P...... " "P...... " "i...... " "P...... " },
    /* a pointed arch through a wall two blocks thick */
    [PART_DOOR_STONE] = { 10, 13, 6,
        "   ====   "
        "  =    =  "
        " =      = "
        "=        ="
        "=        =" "=        =" "=        =" "=        =" "=        =" "=        =" "=        =" "=        =" "=        ="

        "   ====   "
        "  ==..==  "
        " ==....== "
        "==......=="
        "==......==" "==......==" "==......==" "==......==" "==......==" "==......==" "==......==" "==......==" "==......=="

        "   ====   "
        "  ==..==  "
        " ==....== "
        "==......=="
        "==......==" "==......==" "==......==" "==......==" "==......==" "==......==" "==......==" "==......==" "==......=="

        "          " "          "
        "  t....t  "
        "  P....P  "
        "  i....i  " "  P....P  " "  P....P  " "  P....P  " "  P....P  " "  P....P  " "  P....P  " "  i....i  " "  P....P  "

        "          " "          "
        "  t....t  "
        "  p....p  "
        "  i....i  " "  p....p  " "  p....p  " "  p....p  " "  p....p  " "  p....p  " "  p....p  " "  i....i  " "  p....p  "

        "          " "          "
        "  t....t  "
        "  P....P  "
        "  i....i  " "  P....P  " "  P....P  " "  P....P  " "  P....P  " "  P....P  " "  P....P  " "  i....i  " "  P....P  " },
    [PART_DOOR_DOUBLE] = { 16, 17, 7,
        "      ====      "
        "    ==    ==    "
        "   =        =   "
        "  =          =  "
        " =            = "
        "=              =" "=              =" "=              =" "=              =" "=              =" "=              ="
        "=              =" "=              =" "=              =" "=              =" "=              =" "=              ="

        "     ======     "
        "   ===....===   "
        "  ==........==  "
        " ==..........== "
        "==............=="
        "==............==" "==............==" "==............==" "==............==" "==............==" "==............=="
        "==............==" "==............==" "==............==" "==............==" "==............==" "==............=="

        "                "
        "       ..       "
        "    ........    "
        "   ..........   "
        "  t..........t  "
        "  P..........P  " "  i..........i  " "  P..........P  " "  P..........P  " "  P..........P  " "  P..........P  "
        "  P..........P  " "  P..........P  " "  P..........P  " "  i..........i  " "  P..........P  " "  P..........P  "

        "                "
        "       ..       "
        "    ........    "
        "   ..........   "
        "  t..........t  "
        "  p..........p  " "  i..........i  " "  p..........p  " "  p..........p  " "  p..........p  " "  p..........p  "
        "  p..........p  " "  p..........p  " "  p..........p  " "  i..........i  " "  p..........p  " "  p..........p  "

        "                "
        "       ..       "
        "    ........    "
        "   ..........   "
        "  t..........t  "
        "  P..........P  " "  i..........i  " "  P..........P  " "  P..........P  " "  P..........P  " "  P..........P  "
        "  P..........P  " "  P..........P  " "  P..........P  " "  i..........i  " "  P..........P  " "  P..........P  "

        "                " "       ..       " "    ........    " "   ..........   "
        "  t..........t  "
        "  p..........p  " "  i..........i  " "  p..........p  " "  p..........p  " "  p..........p  " "  p..........p  "
        "  p..........p  " "  p..........p  " "  p..........p  " "  i..........i  " "  p..........p  " "  p..........p  "

        "                " "       ..       " "    ........    " "   ..........   "
        "  t..........t  "
        "  P..........P  " "  i..........i  " "  P..........P  " "  P..........P  " "  o..........o  " "  P..........P  "
        "  P..........P  " "  P..........P  " "  P..........P  " "  i..........i  " "  P..........P  " "  P..........P  " },

    /* the foot of the bed looks to the front */
    [PART_BED] = { 5, 4, 9,
        "     " "t   t" "ttttt" "t   t"
        "     " "     " "rrrrr" "t   t"
        "     " "     " "rrrrr" "PPPPP"
        "     " "     " "rrrrr" "PPPPP"
        "     " "     " "rrrrr" "PPPPP"
        "     " "     " "lllll" "PPPPP"
        "     " "     " "lllll" "PPPPP"
        "     " " lll " "lllll" "PPPPP"
        "ttttt" "ttttt" "ttttt" "t   t" },
    [PART_TABLE] = { 7, 5, 5,
        "       " "       " "PPPPPPP" "t     t" "t     t"
        "       " "    l  " "PPPPPPP" "       " "       "
        "   c   " "   o   " "PPPPPPP" "       " "       "
        "       " " l     " "PPPPPPP" "       " "       "
        "       " "       " "PPPPPPP" "t     t" "t     t" },
    /* a long board with a bench on either side */
    [PART_BENCH_TABLE] = { 12, 5, 9,
        "            " "            " "            " "pppppppppppp" " t        t "
        "            " "            " "            " "pppppppppppp" " t        t "
        "            " "            " "            " "            " "            "
        "            " "  l     o   " "PPPPPPPPPPPP" " t        t " " t        t "
        "      c     " "      o     " "PPPPPPPPPPPP" "            " "            "
        "            " " o      l   " "PPPPPPPPPPPP" " t        t " " t        t "
        "            " "            " "            " "            " "            "
        "            " "            " "            " "pppppppppppp" " t        t "
        "            " "            " "            " "pppppppppppp" " t        t " },
    [PART_CHAIR] = { 3, 5, 3,
        "   " "   " "   " "PPP" "t t"
        "   " "   " "   " "PPP" "   "
        "ttt" "t t" "ttt" "PPP" "t t" },
    [PART_SHELF] = { 6, 8, 2,
        "      " "o  l o" "tttttt" "l oo l" "tttttt" "i l  o" "tttttt" "t    t"
        "tttttt" "t....t" "tttttt" "t....t" "tttttt" "t....t" "tttttt" "tttttt" },
    [PART_BOOKCASE] = { 8, 11, 2,
        "tttttttt"
        "t142.31t"
        "t142431t"
        "tttttttt"
        "t33121.t"
        "t331214t"
        "tttttttt"
        "t2.4413t"
        "t214413t"
        "tttttttt"
        "tttttttt"

        "tttttttt" "tttttttt" "tttttttt" "tttttttt" "tttttttt" "tttttttt" "tttttttt" "tttttttt" "tttttttt" "tttttttt" "tttttttt" },
    [PART_WARDROBE] = { 6, 9, 3,
        "tttttt" "tPttPt" "tPttPt" "tPttPt" "tPiiPt" "tPttPt" "tPttPt" "tPttPt" "t    t"
        "tttttt" "tttttt" "tttttt" "tttttt" "tttttt" "tttttt" "tttttt" "tttttt" "t    t"
        "tttttt" "tttttt" "tttttt" "tttttt" "tttttt" "tttttt" "tttttt" "tttttt" "t    t" },
    [PART_CHEST] = { 5, 3, 3,
        "iPPPi" "iPoPi" "iPPPi"
        "iPPPi" "iPPPi" "iPPPi"
        "iPPPi" "iPPPi" "iPPPi" },
    [PART_BARREL] = { 4, 5, 4,
        " PP " " ii " " PP " " ii " " PP "
        "PPPP" "iPPi" "PPPP" "iPPi" "PPPP"
        "PPPP" "iPPi" "PPPP" "iPPi" "PPPP"
        " PP " " ii " " PP " " ii " " PP " },
    [PART_CRATES] = { 7, 7, 4,
        "       " "       " "       " "       " "   tttt" "   tPPt" "   tttt"
        "       " "       " "       " "tttt   " "tPPtttt" "tPPttPt" "ttttttt"
        " ttt   " " tPt   " " ttt   " "ttttttt" "tPPtPPt" "tPPtPPt" "ttttttt"
        " ttt   " " tPt   " " ttt   " "ttttttt" "ttttttt" "ttttttt" "ttttttt" },
    /* the chimney breast goes on above it (chimney in houses.c) */
    [PART_HEARTH] = { 10, 9, 4,
        "          " "          " "tttttttttt" "          " "          " "          " "          " "          " "=        ="
        "==========" "==========" "==========" "==......==" "==......==" "==......==" "==......==" "==......==" "=========="
        "##########" "##########" "##......##" "##......##" "##......##" "##.f..f.##" "##.ffff.##" "##tftftt##" "##########"
        "##########" "##########" "##########" "##%%%%%%##" "##%%%%%%##" "##%%%%%%##" "##%%%%%%##" "##%%%%%%##" "##########" },
    [PART_FORGE] = { 10, 10, 6,
        "          " "          " "          " "          " "          " "          " "##########" "##########" "##########" "##########"
        "          " "          " "          " "          " "          " "          " "#kkfkfkk##" "##########" "##########" "##########"
        "##########" "#        #" "#        #" "#        #" "#        #" "#   f f  #" "#kffkffk##" "##########" "##########" "##########"
        "##########" "#        #" "#        #" "#        #" "#        #" "#    f   #" "#kfkffkk##" "##########" "##########" "##########"
        "##########" "#        #" "#        #" "#        #" "#        #" "#        #" "#kkkfkkk##" "##########" "##########" "##########"
        "##########" "##########" "##########" "##########" "##########" "##########" "##########" "##########" "##########" "##########" },
    [PART_ANVIL] = { 6, 4, 3,
        "      " "      " " tttt " " tttt "
        "iiiiii" " iiii " " tttt " " tttt "
        "      " "      " " tttt " " tttt " },
    /* an open book on a slanted desk */
    [PART_LECTERN] = { 5, 6, 3,
        "     " "l4 4l" "ttttt" "  t  " "  t  " " ttt "
        "llcll" "ttttt" "     " "  t  " "  t  " " ttt "
        "ttttt" "     " "     " "     " "     " "     " },
    [PART_DESK] = { 9, 5, 4,
        "         " "         " "PPPPPPPPP" "t       t" "t       t"
        "       c " "  ll   o " "PPPPPPPPP" "t       t" "t       t"
        "         " "  ll 12  " "PPPPPPPPP" "tPP   PPt" "tPP   PPt"
        "         " "3        " "PPPPPPPPP" "ttttttttt" "ttttttttt" },
    [PART_THRONE] = { 7, 13, 5,
        "       " "       " "       " "       " "       " "       " "       " "       " "o     o" "t     t" "t     t" "======="  "======="
        "       " "       " "       " "       " "       " "       " "       " "       " "t     t" "trrrrrt" "ttttttt" "=======" "======="
        "       " "       " "       " "       " "       " "       " "       " "       " "t     t" "trrrrrt" "ttttttt" "=======" "======="
        "       " "       " "       " "       " "       " "       " "       " "       " "t     t" "trrrrrt" "ttttttt" "=======" "======="
        "   o   " "  ooo  " "o ttt o" "ttttttt" "ttrrrtt" "ttrrrtt" "ttrrrtt" "ttrrrtt" "ttrrrtt" "ttttttt" "ttttttt" "=======" "=======" },
    [PART_ALTAR] = { 13, 9, 5,
        "             " "             " "             " "             " "             " "             " "             " "             " "============="
        "             " "             " "             " "             " "             " "lllllllllllll" "lllll   lllll" "=============" "============="
        "             " "             " "             " "  c       c  " "  o       o  " "=============" "=============" "=============" "============="
        "      o      " "      o      " "    ooooo    " "      o      " "      o      " "=============" "=============" "=============" "============="
        "             " "             " "             " "             " "             " "=============" "=============" "=============" "=============" },
    [PART_PEW] = { 11, 5, 4,
        "           " "           " "           " "PPPPPPPPPPP" "t         t"
        "           " "           " "           " "PPPPPPPPPPP" "t         t"
        "ttttttttttt" "PPPPPPPPPPP" "PPPPPPPPPPP" "PPPPPPPPPPP" "t         t"
        "           " "           " "           " "           " "           " },
    [PART_COUNTER] = { 16, 5, 3,
        "                " "PPPPPPPPPPPPPPPP" "tPPtPPtPPtPPtPPt" "tPPtPPtPPtPPtPPt" "tttttttttttttttt"
        " o  c  o     l  " "PPPPPPPPPPPPPPPP" "tttttttttttttttt" "tttttttttttttttt" "tttttttttttttttt"
        "                " "PPPPPPPPPPPPPPPP" "                " "                " "                " },
    [PART_CANDLESTICK] = { 3, 8, 3,
        "   " "   " "   " "   " "   " "   " "   " " i "
        "c c" "iii" " i " " i " " i " " i " " i " "iii"
        "   " "   " "   " "   " "   " "   " "   " " i " },
    [PART_SCONCE] = { 1, 3, 1, "f" "i" "i" },
    [PART_BANNER_RED]  = { 5, 12, 1, "ttttt" "vvvvv" "vvovv" "vooov" "vvovv" "vvovv" "vvovv" "vvvvv" "vvvvv" "vvvvv" "vv vv" "v   v" },
    [PART_BANNER_BLUE] = { 5, 12, 1, "ttttt" "VVVVV" "VoVoV" "VVoVV" "VoVoV" "VVVVV" "VVVVV" "VVVVV" "VVVVV" "VVVVV" "VV VV" "V   V" },
    /* hangs: its top is the beam */
    [PART_CHANDELIER] = { 9, 5, 9,
        "         " "         " "   c c   " "   iii   " "         "
        "         " "         " " c     c " " ii   ii " "         "
        "         " "         " "         " " i     i " "         "
        "         " "         " "c       c" "i   i   i" "         "
        "    i    " "    i    " "    i    " "i  iii  i" "    i    "
        "         " "         " "c       c" "i   i   i" "         "
        "         " "         " "         " " i     i " "         "
        "         " "         " " c     c " " ii   ii " "         "
        "         " "         " "   c c   " "   iii   " "         " },
    [PART_WASHTUB] = { 6, 3, 5,
        " PPPP " " iiii " " PPPP "
        "PwwwwP" "iPPPPi" "PPPPPP"
        "PwwwwP" "iPPPPi" "PPPPPP"
        "PwwwwP" "iPPPPi" "PPPPPP"
        " PPPP " " iiii " " PPPP " },
    [PART_HAY] = { 8, 4, 6,
        "        " "        " " sssss  " "sssssss "
        "        " "  sss   " "ssssssss" "ssssssss"
        "   ss   " " sssss  " "ssssssss" "ssssssss"
        "   s    " " ssssss " "ssssssss" "ssssssss"
        "        " "  ssss  " " sssssss" "ssssssss"
        "        " "        " "  ssss  " " ssssss " },
    [PART_WEAPON_RACK] = { 9, 9, 2,
        " i  i  i " " i  i  i " " i  i  i " " i iii i " "ttttttttt" " t  t  t " " t  t  t " " t  t  t " "ttttttttt"
        "t       t" "t       t" "t       t" "t       t" "ttttttttt" "t       t" "t       t" "t       t" "ttttttttt" },
    [PART_GLOBE] = { 5, 8, 5,
        "     " "     " " bbb " " bPb " " bbb " "     " "     " "     "
        "     " " bbb " "bbPPb" "bPPPb" "bbbbb" " bbb " "  t  " "     "
        "  o  " " bPb " "bbbbb" "bbPbb" "bbbbb" " bbb " " ttt " " ttt "
        "     " " bbb " "bbbbb" "bPbbb" "bPPbb" " bbb " "  t  " "     "
        "     " "     " " bbb " " bbb " " bbb " "     " "     " "     " },
    /* hangs over the street on an iron arm */
    [PART_SIGN] = { 1, 7, 7,
        " " " " "t" "P" "P" "t" " "
        "i" "i" "t" "P" "P" "t" " "
        "i" " " "t" "o" "o" "t" " "
        "i" " " "t" "o" "o" "t" " "
        "i" "i" "t" "P" "P" "t" " "
        "i" " " "t" "P" "P" "t" " "
        "i" "i" " " " " " " " " " " },
};

const Part *part_def(PartId id) { return &PARTS[id]; }

static u8 block_of(char c, bool lit, bool awake)
{
    switch (c) {
    case '.': return BLOCK_AIR;
    case '#': return BLOCK_STONE;
    case '%': return BLOCK_STONE_DARK;
    case '=': return BLOCK_STONE_PALE;
    case 'T': return BLOCK_TIMBER;
    case 't': return BLOCK_TIMBER_DARK;
    case 'P': return BLOCK_PLANK;
    case 'p': return BLOCK_PLANK_DARK;
    case 'g': return awake ? BLOCK_GLASS_LIT : BLOCK_GLASS;
    case 'R': return BLOCK_GLASS_RED;
    case 'B': return BLOCK_GLASS_BLUE;
    case 'L': return BLOCK_LANTERN;
    case 'i': return BLOCK_IRON;
    case 'o': return BLOCK_GOLD;
    case 'k': return BLOCK_COAL;
    case 'r': return BLOCK_CLOTH_RED;
    case 'b': return BLOCK_CLOTH_BLUE;
    case 'l': return BLOCK_LINEN;
    case 's': return BLOCK_STRAW;
    case 'w': return BLOCK_WATER;
    case '1': return BLOCK_BOOK_RED;
    case '2': return BLOCK_BOOK_GREEN;
    case '3': return BLOCK_BOOK_BLUE;
    case '4': return BLOCK_BOOK_BROWN;
    case 'f': return lit ? BLOCK_FLAME : BLOCK_AIR;
    case 'c': return lit ? BLOCK_CANDLE : BLOCK_AIR;
    case 'v': return BLOCK_BANNER_RED;
    case 'V': return BLOCK_BANNER_BLUE;
    default:  return BLOCK_NONE;
    }
}

void part_turned(const Cut *c, PartId id, i32 x, i32 y, i32 z, int turn)
{
    const Part *p = &PARTS[id];
    const Cut f = cut_part(c, x, y, z, p->w, p->d, turn);
    const char *s = p->cells;
    /* somebody sits up behind this window; decided by its place, so no dice are thrown */
    const u32 place = (u32)(f.gx * 73 + f.gy * 179 + f.gz * 283) * 0x9E3779B1u;
    const bool awake = c->shop->lit && place >> 24 < 130;
    for (i32 k = p->d - 1; k >= 0; --k)        /* drawn from the front */
        for (i32 j = p->h - 1; j >= 0; --j)    /* and from the top */
            for (i32 i = 0; i < p->w; ++i, ++s) {
                u8 b = block_of(*s, c->shop->lit, awake);
                if (b != BLOCK_NONE) put(&f, i, j, k, b);
            }
}

void part(const Cut *c, PartId id, i32 x, i32 y, i32 z) { part_turned(c, id, x, y, z, 0); }
