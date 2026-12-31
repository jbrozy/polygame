#!/usr/bin/env python3
"""Pixel icons for crafting: assets/crafting/materials.png and accessories.png.

Each file is one strip of 24x24 frames in the order of MaterialId
(src/sim/materials.h) and AccessoryId (src/sim/accessories.h), without NONE.
Shapes are filled flat, shaded by hand with a light and a dark side, and get
their dark outline here, like the items in assets/ui.

    python3 tools/gen_craft_icons.py          (needs Pillow)
"""
import os
from PIL import Image, ImageDraw

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "crafting")
INK = (18, 14, 20, 255)

WOOD = ((74, 50, 34), (110, 76, 48), (150, 108, 68))
LEAF = ((40, 74, 40), (70, 120, 56), (124, 176, 84))
CLOTH = ((92, 40, 44), (140, 62, 60), (184, 96, 84))
IRON = ((58, 60, 72), (104, 108, 122), (170, 176, 186))
FUR = ((66, 50, 40), (110, 84, 62), (158, 126, 92))
BONE = ((130, 116, 90), (190, 176, 142), (232, 222, 194))
SHROUD = ((70, 78, 78), (120, 130, 124), (172, 180, 168))
WISP = ((30, 110, 100), (70, 200, 160), (200, 255, 226))
HIDE = ((52, 66, 48), (88, 106, 70), (134, 150, 100))
STORM = ((44, 60, 130), (90, 130, 220), (200, 226, 255))
ROT = ((70, 78, 20), (130, 140, 34), (204, 212, 80))
HEX = ((92, 60, 130), (160, 130, 200), (228, 214, 248))
GOLD = ((130, 78, 24), (206, 142, 44), (250, 214, 110))
SCALE = ((22, 72, 86), (38, 122, 130), (110, 200, 190))
FLESH = ((90, 22, 34), (156, 40, 48), (218, 92, 84))
FEATHER = ((34, 34, 62), (66, 68, 116), (130, 140, 206))
GLASS = ((60, 90, 96), (120, 160, 164), (220, 240, 240))


class Icon:
    def __init__(self):
        self.im = Image.new("RGBA", (24, 24), (0, 0, 0, 0))
        self.d = ImageDraw.Draw(self.im)

    def poly(self, c, *p): self.d.polygon(list(p), fill=c + (255,)); return self
    def line(self, c, *p, w=1): self.d.line(list(p), fill=c + (255,), width=w); return self
    def disc(self, c, x0, y0, x1, y1): self.d.ellipse((x0, y0, x1, y1), fill=c + (255,)); return self
    def ring(self, c, x0, y0, x1, y1, w=2): self.d.ellipse((x0, y0, x1, y1), outline=c + (255,), width=w); return self
    def arc(self, c, x0, y0, x1, y1, a, b, w=1): self.d.arc((x0, y0, x1, y1), a, b, fill=c + (255,), width=w); return self
    def box(self, c, x0, y0, x1, y1): self.d.rectangle((x0, y0, x1, y1), fill=c + (255,)); return self
    def dots(self, c, *p):
        for q in p: self.im.putpixel(q, c + (255,))
        return self

    def outlined(self):
        src, out = self.im.load(), self.im.copy()
        dst = out.load()
        for y in range(24):
            for x in range(24):
                if src[x, y][3]: continue
                if any(0 <= x + dx < 24 and 0 <= y + dy < 24 and src[x + dx, y + dy][3] for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                    dst[x, y] = INK
        return out


def bottle(i, glow):
    i.box(WOOD[1], 10, 3, 13, 5).box(GLASS[1], 10, 6, 13, 9)
    i.disc(GLASS[0], 5, 8, 18, 21).disc(glow[0], 6, 9, 17, 20)
    return i.line(GLASS[2], (7, 13), (7, 16)).dots(GLASS[2], (8, 11), (9, 10))


def feather(i, c):
    i.poly(c[1], (18, 3), (20, 8), (15, 15), (8, 18), (7, 14), (12, 7)).poly(c[0], (20, 8), (15, 15), (8, 18), (14, 10))
    i.line(c[2], (18, 4), (4, 20)).dots(INK[:3], (11, 9), (16, 13), (13, 15))
    return i


def heart(i, c):
    i.disc(c[0], 4, 5, 13, 14).disc(c[0], 11, 5, 20, 14).poly(c[0], (4, 11), (20, 11), (12, 21))
    i.disc(c[1], 5, 5, 12, 12).disc(c[1], 12, 5, 18, 12).poly(c[1], (6, 11), (17, 11), (12, 18))
    return i.dots(c[2], (7, 7), (8, 6), (7, 8), (14, 7), (15, 6))


def fang(i, c, x=0):
    return i.poly(c[1], (8 + x, 5), (15 + x, 5), (13 + x, 14), (9 + x, 21)).poly(c[2], (8 + x, 5), (11 + x, 5), (10 + x, 15), (9 + x, 20))


def shard(i, c):
    i.poly(c[1], (12, 2), (17, 8), (15, 21), (8, 18), (6, 9)).poly(c[2], (12, 2), (11, 12), (8, 18), (6, 9))
    return i.poly(c[0], (17, 8), (15, 21), (12, 13))


def bolt(i, c, x=0, y=0):
    return i.poly(c, (13 + x, 7 + y), (8 + x, 14 + y), (11 + x, 14 + y), (9 + x, 20 + y), (15 + x, 12 + y), (12 + x, 12 + y))


# ------------------------------------------------------------------ materials

def wood(i):
    for x, y in ((3, 13), (11, 13), (7, 6)):
        i.disc(WOOD[0], x, y, x + 9, y + 7).disc(WOOD[2], x + 1, y + 1, x + 8, y + 6).disc(WOOD[1], x + 3, y + 2, x + 6, y + 5)
    return i

def herbs(i):
    i.line(LEAF[0], (12, 21), (12, 6), w=2).line(LEAF[0], (12, 18), (6, 10)).line(LEAF[0], (12, 18), (18, 10))
    for x, y in ((9, 3), (3, 7), (15, 7), (5, 12), (14, 12)):
        i.disc(LEAF[1], x, y, x + 5, y + 5).dots(LEAF[2], (x + 1, y + 2), (x + 2, y + 1))
    return i.box(WOOD[2], 10, 17, 14, 18)

def cloth(i):
    i.box(CLOTH[1], 4, 7, 18, 18).box(CLOTH[0], 4, 15, 18, 18).box(CLOTH[2], 4, 7, 18, 9)
    return i.disc(CLOTH[0], 15, 7, 21, 18).disc(CLOTH[2], 16, 9, 20, 16).disc(CLOTH[0], 17, 11, 19, 14)

def tools(i):
    i.line(WOOD[1], (6, 20), (15, 8), w=3).poly(IRON[1], (9, 5), (13, 2), (21, 8), (18, 12))
    return i.poly(IRON[2], (9, 5), (13, 2), (17, 5), (14, 8))

def iron(i):
    for x, y in ((3, 13), (10, 13), (6, 6)):
        i.poly(IRON[1], (x + 2, y), (x + 9, y), (x + 11, y + 6), (x, y + 6)).box(IRON[2], x + 2, y, x + 9, y + 1).line(IRON[0], (x, y + 6), (x + 11, y + 6))
    return i

def pelt(i):
    i.poly(FUR[1], (8, 3), (16, 3), (17, 7), (21, 6), (19, 11), (18, 15), (21, 20), (15, 18), (12, 21), (9, 18), (3, 20), (6, 15), (5, 11), (3, 6), (7, 7))
    i.poly(FUR[2], (9, 5), (13, 5), (12, 15), (8, 13)).line(FUR[0], (15, 7), (16, 15))
    return i.dots(FUR[0], (9, 8), (11, 11), (9, 14), (13, 17))

def bone(i):
    i.line(BONE[1], (7, 17), (17, 7), w=4).disc(BONE[2], 3, 14, 8, 19).disc(BONE[1], 6, 17, 10, 21).disc(BONE[2], 14, 3, 18, 7).disc(BONE[1], 17, 6, 21, 10)
    return i.line(BONE[2], (8, 15), (15, 8))

def gravecloth(i):
    i.poly(SHROUD[1], (5, 3), (19, 5), (18, 20), (15, 17), (13, 21), (10, 17), (7, 20), (5, 14))
    i.poly(SHROUD[2], (5, 3), (12, 4), (9, 14), (5, 13))
    return i.line(SHROUD[0], (13, 7), (12, 16)).line(SHROUD[0], (16, 8), (15, 13)).dots(INK[:3], (9, 11), (15, 15))

def wisplight(i):
    i.disc(WISP[0], 5, 8, 18, 21).poly(WISP[0], (6, 13), (10, 2), (12, 8), (15, 4), (17, 13)).disc(WISP[1], 7, 10, 16, 19)
    return i.poly(WISP[1], (8, 13), (10, 6), (13, 12)).disc(WISP[2], 9, 13, 14, 18)

def trollhide(i):
    i.poly(HIDE[1], (4, 5), (12, 3), (20, 6), (19, 13), (21, 19), (12, 20), (4, 18), (6, 12)).poly(HIDE[2], (5, 6), (12, 4), (11, 11), (7, 12))
    return i.disc(HIDE[0], 13, 8, 16, 11).disc(HIDE[0], 8, 14, 10, 16).disc(HIDE[0], 15, 14, 17, 16).disc(HIDE[2], 12, 14, 13, 15)

def stormglass(i):
    shard(i, STORM); return bolt(i, (255, 246, 180), 0, -1)

def rot_resin(i):
    i.poly(ROT[0], (9, 3), (14, 3), (19, 14), (17, 20), (12, 21), (6, 20), (4, 14)).poly(ROT[1], (9, 5), (13, 5), (16, 14), (14, 18), (8, 18), (6, 14))
    return i.disc(ROT[2], 7, 11, 10, 15).dots(ROT[2], (12, 8), (13, 16)).dots(INK[:3], (12, 13), (13, 13), (12, 14))

def hex_silver(i):
    i.poly(HEX[0], (12, 2), (20, 7), (20, 16), (12, 21), (4, 16), (4, 7)).poly(HEX[1], (12, 4), (18, 8), (18, 15), (12, 19), (6, 15), (6, 8))
    return i.poly(HEX[2], (12, 4), (6, 8), (6, 13)).poly(HEX[0], (12, 8), (16, 14), (8, 14)).dots(HEX[2], (12, 11), (12, 12))

def lord_bone(i):
    i.disc(BONE[1], 5, 5, 18, 16).box(BONE[1], 8, 14, 15, 19).disc(BONE[2], 6, 6, 13, 12)
    i.box(INK[:3], 8, 10, 10, 12).box(INK[:3], 13, 10, 15, 12).line(INK[:3], (10, 17), (10, 19)).line(INK[:3], (13, 17), (13, 19))
    return i.poly(GOLD[1], (5, 7), (5, 2), (8, 5), (12, 1), (15, 5), (18, 2), (18, 7)).line(GOLD[2], (6, 6), (17, 6))

def king_shard(i):
    i.poly(GOLD[1], (4, 19), (3, 7), (8, 12), (12, 3), (14, 12), (20, 9), (15, 20)).poly(GOLD[2], (4, 17), (4, 9), (8, 14), (11, 7), (11, 16))
    return i.disc(HEX[1], 9, 14, 12, 17).dots(HEX[2], (10, 15)).line(GOLD[0], (5, 19), (15, 19))

def wyrm_scale(i):
    i.poly(SCALE[1], (12, 2), (20, 8), (18, 16), (12, 22), (6, 16), (4, 8)).poly(SCALE[2], (12, 2), (4, 8), (6, 15), (11, 11)).poly(SCALE[0], (20, 8), (18, 16), (12, 22), (13, 12))
    return i.line(SCALE[0], (12, 6), (12, 18))

def rot_heart(i):
    heart(i, ROT); return i.dots(FLESH[1], (10, 12), (11, 13), (14, 11), (13, 15)).line(LEAF[0], (12, 2), (12, 6), w=2)

def crone_feather(i): return feather(i, FEATHER)

def troll_heart(i):
    heart(i, FLESH); return i.line(LEAF[1], (12, 6), (10, 11)).line(LEAF[1], (10, 11), (13, 16)).line(LEAF[1], (10, 11), (7, 13)).box(LEAF[0], 11, 2, 13, 5)


# ---------------------------------------------------------------- accessories

def pack_fang(i):
    fang(i, BONE); return i.arc(WOOD[2], 3, -6, 20, 9, 10, 170, 2).box(IRON[1], 8, 5, 15, 7).line(IRON[2], (8, 5), (15, 5))

def bottled_wisp(i):
    bottle(i, WISP); return i.disc(WISP[1], 8, 11, 15, 18).disc(WISP[2], 10, 13, 13, 16)

def ramming_tusk(i):
    i.arc(BONE[1], 2, -4, 20, 19, 0, 120, 5).arc(BONE[2], 3, -3, 19, 18, 10, 110, 2)
    return i.poly(IRON[1], (3, 12), (10, 14), (9, 21), (3, 19)).line(IRON[2], (4, 13), (9, 14)).dots(IRON[0], (5, 17), (7, 18))

def troll_blood(i):
    i.box(WOOD[1], 9, 2, 14, 4).box(GLASS[1], 8, 5, 15, 20).box(LEAF[1], 9, 10, 14, 19).box(LEAF[2], 9, 10, 14, 11)
    return i.line(GLASS[2], (9, 6), (9, 17)).dots(LEAF[2], (12, 14), (13, 17)).dots(FLESH[1], (12, 16))

def ghouls_heart(i):
    heart(i, FLESH); return i.box(BONE[2], 8, 11, 9, 13).box(BONE[2], 11, 11, 12, 13).box(BONE[2], 14, 11, 15, 13).line(INK[:3], (7, 10), (16, 10))

def grave_penny(i):
    i.disc(GOLD[0], 3, 3, 20, 20).disc(GOLD[1], 4, 3, 19, 18).ring(GOLD[2], 5, 4, 18, 17, 1)
    return i.disc(GOLD[0], 8, 7, 15, 13).box(GOLD[0], 10, 12, 13, 15).dots(GOLD[2], (10, 10), (13, 10))

def bottled_storm(i):
    bottle(i, STORM); return bolt(i, (255, 246, 180))

def last_breath(i):
    shard(i, HEX); return i.disc(BONE[2], 8, 8, 14, 13).box(BONE[2], 9, 12, 13, 15).dots(INK[:3], (10, 10), (12, 10), (10, 11), (12, 11), (11, 14))

def moth_mantle(i):
    for m in (0, 1):
        f = lambda *p: [(23 - x, y) if m else (x, y) for x, y in p]
        i.poly(FUR[1], *f((11, 8), (2, 3), (1, 10), (5, 13), (4, 19), (8, 20), (11, 14))).poly(FUR[2], *f((9, 8), (3, 5), (3, 9), (6, 11)))
        i.dots(GOLD[2], *f((5, 8), (6, 16))).dots(INK[:3], *f((4, 8), (6, 8)))
    return i.box(FUR[0], 11, 6, 12, 18)

def climbing_claws(i):
    i.box(WOOD[1], 4, 14, 19, 18).line(WOOD[2], (4, 14), (19, 14))
    for x in (5, 10, 15):
        i.poly(IRON[1], (x, 13), (x + 3, 13), (x + 3, 7), (x + 1, 2)).line(IRON[2], (x + 1, 4), (x + 1, 12))
    return i.box(IRON[0], 10, 15, 13, 17)

def lodestone(i):
    i.arc(IRON[0], 4, 3, 19, 19, 180, 360, 5).box(IRON[0], 4, 11, 8, 19).box(IRON[0], 15, 11, 19, 19).arc(IRON[1], 5, 4, 18, 18, 180, 300, 2)
    return i.box(FLESH[1], 4, 16, 8, 19).box(FLESH[1], 15, 16, 19, 19).dots(STORM[2], (11, 14), (12, 17), (11, 20))

def bramble_band(i):
    i.ring(WOOD[1], 4, 4, 19, 19, 3).arc(WOOD[2], 4, 4, 19, 19, 180, 290, 1)
    for a, b in (((6, 5), (3, 2)), ((17, 5), (20, 2)), ((6, 18), (3, 21)), ((17, 18), (20, 21)), ((11, 4), (11, 1)), ((4, 13), (1, 13)), ((13, 19), (13, 22))):
        i.line(BONE[2], a, b)
    return i.disc(LEAF[1], 14, 9, 18, 13)

def bone_whistle(i):
    i.poly(BONE[1], (3, 17), (17, 4), (21, 8), (7, 21)).line(BONE[2], (4, 16), (17, 5), w=2).disc(INK[:3], 10, 11, 12, 13).disc(INK[:3], 14, 7, 16, 9)
    return i.line(FLESH[1], (5, 18), (3, 8)).line(FLESH[1], (3, 8), (8, 4))

def stormwings(i):
    for m in (0, 1):
        f = lambda *p: [(23 - x, y) if m else (x, y) for x, y in p]
        i.poly(STORM[1], *f((10, 10), (1, 2), (2, 9), (4, 13), (6, 17), (10, 18))).poly(STORM[2], *f((9, 10), (3, 5), (4, 9)))
        i.line(STORM[0], *f((10, 14), (4, 11)))
    return i.disc(WISP[0], 8, 9, 15, 17).disc(WISP[2], 10, 11, 13, 14)

def huntsmans_kit(i):
    i.poly(WOOD[1], (4, 9), (19, 9), (20, 20), (3, 20)).line(WOOD[2], (4, 9), (19, 9)).box(IRON[2], 10, 12, 13, 15)
    for x in (6, 15):
        i.poly(IRON[1], (x, 8), (x + 2, 8), (x + 1, 2))
    return i.poly(BONE[2], (10, 8), (13, 8), (12, 2)).line(FUR[0], (4, 17), (19, 17))

def old_wood_heart(i):
    heart(i, LEAF); return i.line(WOOD[0], (12, 19), (12, 8), w=2).line(WOOD[0], (12, 13), (8, 9)).line(WOOD[0], (12, 12), (16, 8)).dots(FLESH[2], (12, 10), (13, 10), (12, 11))

def thunderbramble(i):
    bramble_band(i); return bolt(i, (170, 210, 255), 0, -2).dots((255, 255, 255), (11, 11), (12, 10))

def hoarders_chain(i):
    i.arc(GOLD[1], 3, -5, 20, 14, 0, 180, 2)
    for x, y in ((3, 6), (7, 11), (15, 11), (19, 6)): i.dots(GOLD[2], (x, y))
    i.disc(GOLD[0], 7, 10, 16, 20).disc(GOLD[1], 7, 9, 16, 18)
    return i.disc(IRON[0], 10, 11, 13, 16).dots(STORM[2], (11, 12))


MATERIALS = [wood, herbs, cloth, tools, iron, pelt, bone, gravecloth, wisplight, trollhide, stormglass, rot_resin, hex_silver,
             lord_bone, king_shard, wyrm_scale, rot_heart, crone_feather, troll_heart]
ACCESSORIES = [pack_fang, bottled_wisp, ramming_tusk, troll_blood, ghouls_heart, grave_penny, bottled_storm, last_breath,
               moth_mantle, climbing_claws, lodestone, bramble_band, bone_whistle,
               stormwings, huntsmans_kit, old_wood_heart, thunderbramble, hoarders_chain]


def strip(draws, name):
    im = Image.new("RGBA", (24 * len(draws), 24), (0, 0, 0, 0))
    for n, draw in enumerate(draws):
        icon = Icon()
        draw(icon)
        im.paste(icon.outlined(), (24 * n, 0))
    im.save(os.path.join(OUT, name))


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    strip(MATERIALS, "materials.png")
    strip(ACCESSORIES, "accessories.png")
