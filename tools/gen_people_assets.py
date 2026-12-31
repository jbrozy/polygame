"""Generates the people in assets/people: villagers, townsfolk, camp settlers.

    blender -b --factory-startup --python-exit-code 1 -P tools/gen_people_assets.py

They are built like the mage: his skeleton, his way of making a body and his
way of animating it (tools/gen_character_assets.py, which this script
imports), without staff and hat, with fingers that close and a bone for what
they hold. The game puts a person together from skinned pieces that all hang
on that skeleton:

    legs_*  body_*  over_*  arms_*  face_*  hair_*  beard_*  hat_*   assets/people/<piece>.glb
    tool_*                                                           still, the grip at the origin
    clips                                                            the skeleton with every animation

A surface does not know its colour but what it is made of: the alpha of a
vertex is one of STUFF (src/render/figure_paint.h has the same list), and red,
green and blue are the light that falls on it. The game dyes it.

Optional arguments after "--": "clips" or "pieces" to make only those.
Blender space here: metres, Z up, the person looks along -Y, left is +X.
"""
import math
import multiprocessing
import os
import random
import sys

import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_character_assets as kit  # noqa: E402
from gen_character_assets import Body, around, blend, clamp, curve, foot_path, keyed, rot  # noqa: E402

OUT = os.path.join(kit.ROOT, "assets", "people")
FPS = kit.FPS

STUFF = ("PLAIN", "FACE", "SKIN", "HAIR", "BEARD", "BROW", "EYE", "IRIS", "LIP", "CLOTH", "TRIM", "LINING", "LINEN", "LEATHER", "DARK_LEATHER",
         "METAL", "GOLD", "STRAW", "HOSE", "BOOT", "FUR", "ROPE", "HOOD", "APRON", "TABARD", "WOOD", "PAPER", "MAIL", "SHAWL", "GREEN", "WATER")
S = {n: i + 1 for i, n in enumerate(STUFF)}

# ------------------------------------------------------------------ skeleton

for gone in ("staff", "staff_tip", "hat_1", "hat_2"):
    kit.BONES.pop(gone)
kit.CHAINS.pop("hat")
for side, s in (("L", 1), ("R", -1)):
    W, H = (Vector(kit.BONES["hand." + side][i]) for i in (1, 2))
    kit.BONES["fingers." + side] = ("hand." + side, tuple(H - (H - W) * 0.35), tuple(H + (H - W) * 0.75))
kit.BONES["tool"] = ("hand.R", tuple(kit.BONES["hand.R"][2]), tuple(Vector(kit.BONES["hand.R"][2]) + Vector((0, 0, 0.3))))
kit.REST.clear()
kit.REST.update({n: (Vector(h), Vector(t)) for n, (_, h, t) in kit.BONES.items()})
REST = kit.REST
GRIP = REST["tool"][0]


def cloth_weights(deg, z, top=0.97):
    """Hangs from the hips on the skirt chains; unlike the mage's robe it is closed in front."""
    if z > top:
        return torso_weights(z)
    x = ((deg - 22.5) / 45) % 8
    i, f = int(x), x - int(x)
    low = clamp((0.68 - z) / 0.2)
    hip = clamp((z - top + 0.19) / 0.19)
    out = {"hips": hip}
    for c, cw in ((i % 8, 1 - f), ((i + 1) % 8, f)):
        out["skirt%d_1" % c] = (1 - hip) * (1 - low) * cw
        out["skirt%d_2" % c] = (1 - hip) * low * cw
    return out


torso_weights = kit.torso_weights

# ------------------------------------------------------------------- bodies

# (z, half width, front, back)
MAN = ((0.95, 0.172, 0.140, 0.135), (1.06, 0.166, 0.138, 0.128), (1.17, 0.182, 0.145, 0.135), (1.29, 0.200, 0.150, 0.142), (1.385, 0.192, 0.128, 0.128),
       (1.44, 0.135, 0.092, 0.098), (1.485, 0.074, 0.066, 0.072))
WOMAN = ((0.95, 0.166, 0.130, 0.140), (1.05, 0.140, 0.112, 0.116), (1.13, 0.148, 0.122, 0.118), (1.24, 0.172, 0.158, 0.124), (1.32, 0.174, 0.146, 0.124), (1.39, 0.160, 0.106, 0.114),
         (1.44, 0.112, 0.080, 0.090), (1.485, 0.062, 0.056, 0.064))
SKIRTS = {  # (z, half width, depth)
    "tunic": ((0.99, 0.172, 0.142), (0.86, 0.196, 0.172), (0.72, 0.226, 0.206), (0.58, 0.246, 0.228)),
    "dress": ((0.99, 0.166, 0.142), (0.86, 0.206, 0.186), (0.62, 0.262, 0.246), (0.36, 0.304, 0.290), (0.10, 0.338, 0.326)),
    "robe": ((0.99, 0.178, 0.150), (0.84, 0.200, 0.176), (0.60, 0.232, 0.214), (0.34, 0.262, 0.250), (0.07, 0.292, 0.284)),
    "coat": ((0.99, 0.176, 0.146), (0.86, 0.204, 0.178), (0.66, 0.240, 0.220), (0.44, 0.272, 0.256)),
}


def between(rows, z):
    """The row of a table at a height, straight between its lines."""
    rows = sorted(rows)
    if z <= rows[0][0]:
        return rows[0][1:]
    for a, b in zip(rows, rows[1:]):
        if z <= b[0]:
            t = (z - a[0]) / (b[0] - a[0])
            return tuple(x + (y - x) * t for x, y in zip(a[1:], b[1:]))
    return rows[-1][1:]


def on_oval(deg, rx, front, back, z, y0=0.01):
    a = math.radians(deg)
    c = math.cos(a)
    return Vector((math.sin(a) * rx, y0 - c * (front if c > 0 else back), z))


class Shape:
    """Where the clothes of a body lie, for what is worn over them."""

    def __init__(self, torso, skirt):
        self.torso, self.skirt = torso, SKIRTS[skirt]

    def at(self, deg, z, out=0.0):
        if z >= 0.99:
            rx, fr, bk = between(self.torso, z)
        else:
            rx, fr = between(self.skirt, z)
            bk = fr
        return on_oval(deg, rx + out, fr + out, bk + out, z)

    def weights(self, deg, z):
        return cloth_weights(deg, z)


def torso(m, rows, n=12, stuff=S["CLOTH"]):
    rings = [[m.vert(on_oval(360 * (k + 0.5) / n, rx, fr, bk, z), torso_weights(z)) for k in range(n)] for z, rx, fr, bk in rows]
    m.skin(rings, stuff)


def skirt(m, kind, n=20, fold=0.06, open_front=False, hem="TRIM"):
    """Hanging cloth from the belt down, two-sided, in folds."""
    rows = SKIRTS[kind]
    degs = [10 + 340 * k / (n - 1) for k in range(n)] if open_front else [360 * k / n for k in range(n)]
    outer, inner = [], []
    for i, (z, rx, ry) in enumerate(rows):
        ro, ri = [], []
        for k, deg in enumerate(degs):
            f = 1 + (fold if k % 2 else -0.5 * fold) * clamp((0.99 - z) / 0.3)
            zz = z + (m.u(0, 0.018) if i == len(rows) - 1 else 0)
            w = cloth_weights(deg, zz)
            ro.append(m.vert(on_oval(deg, rx * f, ry * f, ry * f, zz), w))
            ri.append(m.vert(on_oval(deg, rx * f - 0.014, ry * f - 0.014, ry * f - 0.014, zz + 0.002), w))
        outer.append(ro)
        inner.append(ri)
    closed = not open_front
    m.skin(outer, S["CLOTH"], closed=closed, flip=True)
    m.skin(inner, S["LINING"], closed=closed)
    for k in range(n if closed else n - 1):
        j = (k + 1) % n
        m.quad(outer[-1][k], inner[-1][k], inner[-1][j], outer[-1][j], S[hem])
    if open_front:
        for a, b, o2, i2 in zip(outer, inner, outer[1:], inner[1:]):
            m.quad(a[0], o2[0], i2[0], b[0], S["TRIM"])
            m.quad(b[-1], i2[-1], o2[-1], a[-1], S["TRIM"])


def girdle(m, shape, z, half, out, stuff, n=12):
    """A belt: three rings, the middle one proud."""
    rings = [[m.vert(shape.at(360 * (k + 0.5) / n, zz, o), torso_weights(z)) for k in range(n)] for zz, o in ((z - half, out * 0.4), (z, out), (z + half, out * 0.4))]
    m.skin(rings, stuff)


def drape(m, shape, rows, stuff, cols=7, mid=0, edge=None, thick=0.012):
    """A sheet that lies on the clothes: an apron, one side of a tabard.
    rows: (z, half the width in degrees, how far it stands off)."""
    outer, inner = [], []
    for z, wide, off in rows:
        degs = [mid + wide * (2 * k / (cols - 1) - 1) for k in range(cols)]
        outer.append([m.vert(shape.at(d, z, off + thick), shape.weights(d, z)) for d in degs])
        inner.append([m.vert(shape.at(d, z, off), shape.weights(d, z)) for d in degs])
    m.skin(outer, lambda i, k: edge if edge and k in (0, cols - 2) else stuff, closed=False, flip=True)
    m.skin(inner, stuff, closed=False)
    for a, b, o2, i2 in zip(outer, inner, outer[1:], inner[1:]):
        m.quad(a[0], o2[0], i2[0], b[0], stuff)
        m.quad(b[-1], i2[-1], o2[-1], a[-1], stuff)
    for o, i, f in ((outer[0], inner[0], True), (outer[-1], inner[-1], False)):
        m.skin([o, i], stuff, closed=False, flip=f)


def neck(m, r=0.052):
    m.tube([(0, 0.012, 1.43), (0, 0.004, 1.57)], [r, r - 0.004], 7, ["chest", "head"], S["SKIN"], ends=False)


def pouch(m, shape, deg, size=1.0):
    p = shape.at(deg, 0.93, 0.03)
    w = {"hips": 0.65, "skirt%d_1" % (int(((deg - 22.5) / 45) % 8)): 0.35}
    m.box(p, (0.085 * size, 0.055 * size, 0.1 * size), w, S["LEATHER"], rot=(0, 0, deg), taper=0.78)
    m.box(p + Vector((0, 0, 0.035 * size)), (0.09 * size, 0.062 * size, 0.035 * size), w, S["DARK_LEATHER"], rot=(0, 0, deg))


def knife(m, shape, deg):
    p = shape.at(deg, 0.9, 0.022)
    w = {"hips": 0.6, "skirt%d_1" % (int(((deg - 22.5) / 45) % 8)): 0.4}
    m.box(p, (0.03, 0.022, 0.15), w, S["DARK_LEATHER"], rot=(0, 0, deg), taper=0.8)
    m.box(p + Vector((0, 0, 0.105)), (0.024, 0.022, 0.07), w, S["WOOD"], rot=(0, 0, deg))


def body_tunic():
    m, sh = Body(41), Shape(MAN, "tunic")
    torso(m, MAN)
    skirt(m, "tunic")
    girdle(m, sh, 1.0, 0.03, 0.022, S["LEATHER"])
    m.box((0.0, -0.172, 1.0), (0.055, 0.016, 0.062), "hips", S["METAL"])
    m.tube([(0.03, -0.17, 0.99), (0.055, -0.19, 0.86)], [0.012, 0.009], 4, {"hips": 0.6, "skirt0_1": 0.4}, S["LEATHER"])
    pouch(m, sh, 62)
    knife(m, sh, 292)
    collar = [[m.vert(on_oval(30 * k + 15, *r, z), "chest") for k in range(12)] for z, r in ((1.43, (0.135, 0.097, 0.104)), (1.475, (0.088, 0.078, 0.084)), (1.50, (0.076, 0.07, 0.076)))]
    m.skin(collar, S["TRIM"])
    neck(m, 0.056)
    return m


def body_dress():
    m, sh = Body(43), Shape(WOMAN, "dress")
    torso(m, WOMAN[:6])
    # the shift shows above the bodice
    top = [[m.vert(on_oval(30 * k + 15, *r, z), "chest") for k in range(12)] for z, r in ((1.37, (0.168, 0.118, 0.122)), (1.41, (0.146, 0.10, 0.108)), (1.445, (0.10, 0.078, 0.088)))]
    m.skin(top, S["LINEN"])
    chest = [[m.vert(on_oval(30 * k + 15, *r, z), "chest") for k in range(12)] for z, r in ((1.42, (0.11, 0.08, 0.09)), (1.475, (0.06, 0.056, 0.06)))]
    m.skin(chest, S["SKIN"])
    skirt(m, "dress", n=24)
    girdle(m, sh, 1.0, 0.026, 0.018, S["TRIM"])
    m.tube([(-0.045, -0.15, 1.0), (-0.055, -0.185, 0.82)], [0.012, 0.014], 4, {"hips": 0.5, "skirt7_1": 0.5}, S["TRIM"])
    m.tube([(-0.02, -0.15, 1.0), (-0.015, -0.19, 0.87)], [0.011, 0.013], 4, {"hips": 0.5, "skirt7_1": 0.5}, S["TRIM"])
    pouch(m, sh, 80, 0.85)
    # keys on a ring
    p = sh.at(285, 0.95, 0.02)
    for d in (-0.012, 0.012):
        m.tube([p + Vector((0, d, 0)), p + Vector((-0.012, d * 1.6, -0.1))], [0.007, 0.01], 3, {"hips": 0.5, "skirt5_1": 0.5}, S["METAL"])
    neck(m, 0.046)
    return m


def body_robe():
    m, sh = Body(47), Shape(MAN, "robe")
    torso(m, MAN)
    skirt(m, "robe", n=22, fold=0.075)
    girdle(m, sh, 1.01, 0.022, 0.024, S["ROPE"])
    m.box((0.02, -0.168, 1.01), (0.05, 0.035, 0.05), "hips", S["ROPE"], rot=(0, 20, 0))
    for x, ln in ((0.01, 0.34), (0.045, 0.27)):
        m.tube([(x, -0.176, 1.0), (x + 0.008, -0.205, 1.0 - ln * 0.6), (x + 0.012, -0.228, 1.0 - ln)], [0.011, 0.011, 0.017], 4,
               [{"hips": 0.7, "skirt0_1": 0.3}, {"skirt0_1": 0.5, "skirt7_1": 0.5}, {"skirt0_1": 0.5, "skirt7_1": 0.5}], S["ROPE"])
    # beads on the other side
    for i in range(7):
        p = sh.at(300 - i * 5, 0.98 - 0.045 * i, 0.02)
        m.box(p, (0.018, 0.018, 0.022), cloth_weights(300, p.z), S["WOOD"])
    m.box(sh.at(268, 0.66, 0.028), (0.014, 0.034, 0.056), cloth_weights(268, 0.66), S["GOLD"])
    collar = [[m.vert(on_oval(30 * k + 15, *r, z), "chest") for k in range(12)] for z, r in ((1.44, (0.13, 0.095, 0.1)), (1.505, (0.07, 0.067, 0.072)))]
    m.skin(collar, S["TRIM"])
    neck(m)
    return m


def body_coat():
    m, sh = Body(53), Shape(MAN, "coat")
    torso(m, MAN)
    skirt(m, "coat", n=20, open_front=True)
    drape(m, sh, ((1.42, 7, 0.004), (1.2, 7, 0.004), (1.03, 7, 0.004)), S["TRIM"], cols=3)
    girdle(m, sh, 1.0, 0.032, 0.022, S["DARK_LEATHER"])
    m.box((0.0, -0.174, 1.0), (0.062, 0.016, 0.066), "hips", S["GOLD"])
    pouch(m, sh, 55, 1.15)
    m.tube([sh.at(d, z, 0.012) for d, z in ((38, 1.36), (12, 1.28), (-12, 1.28), (-38, 1.36))], [0.013] * 4, 4, "chest", S["GOLD"])
    m.box(sh.at(0, 1.245, 0.018), (0.045, 0.014, 0.05), "chest", S["GOLD"], rot=(0, 45, 0))
    neck(m)
    return m


# --------------------------------------------------------- over the clothes

def strap(m, shape, x_deg, z0, stuff):
    """From the bib over the shoulder to the back."""
    for s in (1, -1):
        m.tube([shape.at(s * x_deg, z0, 0.02), shape.at(s * (x_deg + 6), 1.42, 0.022), Vector((s * 0.095, 0.02, 1.475)), shape.at(180 - s * (x_deg + 6), 1.41, 0.022), shape.at(180 - s * 12, 1.02, 0.024)],
               [(0.008, 0.017)] * 5, 4, "chest", stuff, ref=(0, -1, 0.3))


def over_bib():
    """The leather apron of a smith, up to the chest."""
    m, sh = Body(61), Shape(MAN, "tunic")
    drape(m, sh, ((1.34, 32, 0.016), (1.2, 40, 0.016), (1.04, 52, 0.03), (0.9, 52, 0.022), (0.72, 48, 0.02), (0.5, 44, 0.024), (0.40, 42, 0.026)), S["APRON"], cols=8, edge=S["DARK_LEATHER"])
    strap(m, sh, 30, 1.32, S["DARK_LEATHER"])
    girdle(m, sh, 1.045, 0.012, 0.036, S["DARK_LEATHER"])
    m.box(sh.at(24, 0.8, 0.046), (0.1, 0.018, 0.1), cloth_weights(24, 0.8), S["DARK_LEATHER"], rot=(0, 0, 24))
    for d in (17, 30):
        p = sh.at(d, 0.87, 0.052)
        m.tube([p - Vector((0, 0, 0.04)), p + Vector((0, 0, 0.06))], [0.008, 0.01], 4, cloth_weights(24, 0.8), S["METAL"] if d < 20 else S["WOOD"])
    return m


def over_apron_m():
    m, sh = Body(62), Shape(MAN, "tunic")
    drape(m, sh, ((1.04, 50, 0.026), (0.9, 54, 0.02), (0.72, 50, 0.018), (0.54, 46, 0.022)), S["APRON"], cols=8)
    girdle(m, sh, 1.045, 0.014, 0.034, S["APRON"])
    drape(m, sh, ((1.02, 9, 0.03), (0.84, 11, 0.034), (0.70, 10, 0.04)), S["LINEN"], cols=3, mid=68)   # a cloth over the belt
    return m


def over_apron_w():
    m, sh = Body(63), Shape(WOMAN, "dress")
    drape(m, sh, ((1.02, 40, 0.022), (0.88, 46, 0.016), (0.62, 44, 0.02), (0.38, 42, 0.022), (0.24, 40, 0.024)), S["APRON"], cols=8, edge=S["TRIM"])
    girdle(m, sh, 1.02, 0.015, 0.028, S["APRON"])
    for s in (1, -1):   # the bow behind
        m.tube([sh.at(180, 1.02, 0.03), sh.at(180 + s * 22, 1.03, 0.055), sh.at(180 + s * 8, 0.99, 0.04)], [0.012, 0.026, 0.01], 4, "hips", S["APRON"])
        m.tube([sh.at(180, 1.01, 0.03), sh.at(180 + s * 9, 0.76, 0.05)], [0.012, 0.018], 4, {"hips": 0.5, "skirt%d_1" % (3 if s > 0 else 4): 0.5}, S["APRON"])
    return m


def over_tabard():
    m, sh = Body(64), Shape(MAN, "tunic")
    for mid in (0, 180):
        drape(m, sh, ((1.45, 40, 0.012), (1.36, 42, 0.018), (1.2, 44, 0.018), (1.03, 48, 0.026), (0.86, 46, 0.018), (0.7, 45, 0.018), (0.55, 45, 0.02)), S["TABARD"], cols=9, mid=mid, edge=S["GOLD"])
    girdle(m, sh, 1.0, 0.03, 0.045, S["DARK_LEATHER"])
    m.box((0.0, -0.198, 1.0), (0.06, 0.016, 0.066), "hips", S["METAL"])
    for s in (1, -1):   # shoulder plates
        for i, (r, z) in enumerate(((0.088, 1.43), (0.1, 1.395), (0.105, 1.355))):
            c = Vector((s * (0.19 + 0.022 * i), 0.012, z))
            ring = [m.vert(c + Vector((s * math.cos(a) * r * 0.5, math.sin(a) * r, 0)), {"upperarm." + "LR"[s < 0]: 0.65, "chest": 0.35}) for a in (math.radians(x) for x in range(-90, 91, 30))]
            up = [m.vert(c + Vector((s * math.cos(a) * r * 0.2, math.sin(a) * r * 0.75, 0.042)), {"upperarm." + "LR"[s < 0]: 0.55, "chest": 0.45}) for a in (math.radians(x) for x in range(-90, 91, 30))]
            m.skin([ring, up], S["METAL"], closed=False, flip=s < 0)
            m.skin([ring, up], S["METAL"], closed=False, flip=s > 0)
    return m


def wrap(m, shape, rows, stuff, n=14, edge=None, tips=0.0, front=0.0):
    """Cloth round the shoulders. rows: (z, how far it stands off, the arm's share)."""
    outer, inner = [], []
    for i, (z, off, arm) in enumerate(rows):
        ro, ri = [], []
        for k in range(n):
            deg = 360 * (k + 0.5) / n
            sn, cs = math.sin(math.radians(deg)), math.cos(math.radians(deg))
            last = i == len(rows) - 1
            zz = z - (tips * (k % 2) if i >= len(rows) - 2 else 0) - front * max(0, cs) ** 2 * i / (len(rows) - 1) - 0.03 * max(0, -cs) * last
            share = clamp((abs(sn) - 0.55) / 0.45) * arm
            w = {"chest": 1 - share, "upperarm." + ("L" if deg < 180 else "R"): share}
            rx, fr, bk = between(shape.torso, min(zz, 1.485))
            rx = max(rx, curve(zz, (1.2, 0.25), (1.36, 0.225), (1.44, 0.14), (1.5, 0.07)))
            ro.append(m.vert(on_oval(deg, rx + off, fr + off, bk + off, zz), w))
            ri.append(m.vert(on_oval(deg, rx + off - 0.013, fr + off - 0.013, bk + off - 0.013, zz), w))
        outer.append(ro)
        inner.append(ri)
    m.skin(outer, lambda i, k: edge if edge and i == len(rows) - 2 else stuff, flip=True)
    m.skin(inner[1:], S["LINING"])
    for k in range(n):
        j = (k + 1) % n
        m.quad(outer[-1][k], inner[-1][k], inner[-1][j], outer[-1][j], edge or stuff)


def over_shawl():
    m, sh = Body(65), Shape(WOMAN, "dress")
    wrap(m, sh, ((1.49, 0.02, 0), (1.44, 0.03, 0.2), (1.35, 0.045, 0.5), (1.23, 0.045, 0.55), (1.19, 0.05, 0.55)), S["SHAWL"], edge=S["TRIM"], tips=0.02, front=0.07)
    m.box((0.0, -0.175, 1.3), (0.05, 0.05, 0.05), "chest", S["SHAWL"], rot=(0, 45, 0))
    for s in (1, -1):
        m.tube([(0, -0.18, 1.3), (s * 0.035, -0.195, 1.17)], [0.018, 0.03], 4, "chest", S["SHAWL"])
    return m


def over_fur():
    """The collar and the short cloak of somebody with money."""
    m, sh = Body(66), Shape(MAN, "coat")
    wrap(m, sh, ((1.48, 0.03, 0), (1.42, 0.045, 0.3), (1.3, 0.05, 0.5), (1.12, 0.055, 0.45), (1.07, 0.06, 0.45)), S["HOOD"], edge=S["FUR"])
    ring = [on_oval(d, 0.15, 0.13, 0.13, 1.44 - 0.05 * math.cos(math.radians(d)) * (abs(d - 180) > 90)) for d in range(0, 360, 30)]
    for a, b in zip(ring, ring[1:] + ring[:1]):
        m.tube([a, b], [0.045, 0.045], 6, "chest", S["FUR"], jitter=0.12)
    return m


def over_cowl():
    """A monk's hood, thrown back, on its shoulder cape."""
    m, sh = Body(67), Shape(MAN, "robe")
    wrap(m, sh, ((1.5, 0.03, 0), (1.45, 0.045, 0.2), (1.35, 0.045, 0.5), (1.25, 0.05, 0.5)), S["HOOD"], edge=S["TRIM"], front=0.05)
    ring = [on_oval(d, 0.115, 0.1, 0.12, 1.49 + 0.02 * math.cos(math.radians(d + 180))) for d in range(0, 360, 36)]
    for a, b in zip(ring, ring[1:] + ring[:1]):
        m.tube([a, b], [0.034, 0.034], 5, "chest", S["HOOD"], jitter=0.06)
    m.tube([(0, 0.1, 1.5), (0, 0.175, 1.46), (0, 0.19, 1.36), (0, 0.18, 1.27)], [0.07, 0.08, 0.055, 0.012], 7, ["chest"] * 4, S["HOOD"], ref=(1, 0, 0), jitter=0.05)
    return m


# --------------------------------------------------------------------- limbs

def legs(trousers):
    m = Body(71)
    for side, s in (("L", 1), ("R", -1)):
        th, sh, ft = "thigh." + side, "shin." + side, "foot." + side
        x = s * 0.1
        if trousers:
            m.tube([(x, 0.0, 0.24), (x, 0.012, 0.36), (x, -0.012, 0.5), (s * 0.097, -0.006, 0.7), (s * 0.088, 0.0, 0.96)], [0.056, 0.068, 0.066, 0.084, 0.098], 8,
                   [sh, sh, {th: 0.5, sh: 0.5}, th, {th: 0.45, "hips": 0.55}], S["HOSE"], jitter=0.03, ends=False)
        else:
            m.tube([(x, 0.0, 0.2), (x, 0.01, 0.36), (x, -0.01, 0.5), (s * 0.09, 0, 0.8)], [0.045, 0.054, 0.052, 0.07], 7, [sh, sh, {th: 0.5, sh: 0.5}, th], S["LINEN"], ends=False)
        k, top = (1.0, 0.34) if trousers else (0.86, 0.22)
        m.tube([(x, 0.014, 0.05), (x, 0.012, 0.13), (x, 0.004, top - 0.05), (x, 0.004, top)], [0.058 * k, 0.062 * k, 0.076 * k, 0.086 * k], 8, [{ft: 0.7, sh: 0.3}, {ft: 0.4, sh: 0.6}, sh, sh],
               lambda i, j: S["BOOT"] if i < 2 else S["DARK_LEATHER"], jitter=0.03, ends=False)
        m.tube([(x, 0.078, 0.042), (x, 0.02, 0.05), (x + s * 0.004, -0.08, 0.05), (x + s * 0.012, -0.165 * (0.5 + k / 2), 0.036)],
               [(0.042, 0.042), (0.056, 0.058 * k), (0.046, 0.056 * k), (0.026, 0.036 * k)], 6, ft, S["BOOT"], ref=(0, 0, 1), phase=math.pi / 6)
        m.box((x + s * 0.003, -0.045, 0.01), (0.105 * k, 0.225, 0.02), ft, S["DARK_LEATHER"])
    return m


def hand(m, side, s):
    """A palm, three fingers on a bone of their own, a thumb."""
    ha, fi = "hand." + side, "fingers." + side
    W, H = REST[ha]
    d = (H - W).normalized()
    front = Vector((0, -1, 0))
    front = (front - d * front.dot(d)).normalized()
    palm = d.cross(front) * -s    # towards the body: the way the fingers close
    m.tube([W - d * 0.012, W + d * 0.03, W + d * 0.068], [(0.027, 0.024), (0.042, 0.024), (0.043, 0.021)], 6, [ha, ha, {ha: 0.6, fi: 0.4}], S["SKIN"], ref=front)
    for k, (o, ln) in enumerate(((0.027, 0.066), (0.0, 0.074), (-0.027, 0.062))):
        r = W + d * 0.058 + front * o
        m.tube([r, r + d * ln * 0.55 + palm * 0.004, r + d * ln + palm * 0.014], [0.0145, 0.0135, 0.009], 4, fi, S["SKIN"], ref=front)
    m.tube([W + d * 0.014 + front * 0.03, W + d * 0.05 + front * 0.054 + palm * 0.012, W + d * 0.076 + front * 0.052 + palm * 0.026], [0.016, 0.015, 0.009], 4, ha, S["SKIN"], ref=front)


def arms(kind):
    m = Body(73)
    for side, s in (("L", 1), ("R", -1)):
        ua, fa, sl = "upperarm." + side, "forearm." + side, "sleeve%s_1" % side
        A, E = REST[ua][0], REST[fa][0]
        W = REST["hand." + side][0]
        d = (W - E).normalized()
        thin = 0.88 if kind.endswith("_w") else 1.0
        wide = kind == "wide"
        down = Vector((0, 0, -1))
        down = (down - d * down.dot(d)).normalized()
        cloth = S["MAIL"] if kind == "mail" else S["CLOTH"]
        puff = 1.22 if kind == "rolled_w" else 1.0
        pts = [A + Vector((-s * 0.06, 0, 0.004)), A + Vector((s * 0.005, 0, 0.004)), A.lerp(E, 0.35), A.lerp(E, 0.75), E]
        rad = [0.07 * thin, 0.082 * thin, 0.073 * thin * puff, 0.066 * thin * puff, 0.061 * thin]
        wts = [{"chest": 0.75, ua: 0.25}, {"chest": 0.3, ua: 0.7}, ua, {ua: 0.85, fa: 0.15}, {ua: 0.5, fa: 0.5}]
        rolled = kind.startswith("rolled")
        if rolled:
            pts.append(E + d * 0.05)
            rad.append(0.058 * thin)
            wts.append({ua: 0.2, fa: 0.8})
        elif wide:
            pts += [E.lerp(W, 0.55), W - d * 0.02]
            rad += [0.078, 0.092]
            wts += [fa, fa]
        else:
            pts += [E.lerp(W, 0.5), W - d * 0.02]
            rad += [0.052 * thin, 0.043 * thin]
            wts += [fa, fa]
        n, rings = 8, []
        side_v = d.cross(down)
        for i, (p, r, w) in enumerate(zip(pts, rad, wts)):
            t = d if i > 4 else (E - A).normalized()
            u = (down - t * down.dot(t)).normalized()
            x = t.cross(u)
            ring = []
            for k in range(n):
                a = math.tau * k / n
                hang = max(0.0, math.cos(a)) * (0.09, 0.15)[i - 5] if wide and i > 4 else 0.0
                f = clamp(hang / 0.12) * 0.85
                q = p + (u * math.cos(a) + x * math.sin(a)) * r * (1 + m.u(-0.03, 0.03)) + down * hang
                ring.append(m.vert(q, {fa: 1 - f, sl: f} if f else w))
            rings.append(ring)
        m.skin(rings, lambda i, k: S["TRIM"] if wide and i == len(rings) - 2 else cloth)
        m.cap(rings[0], pts[0], wts[0], cloth, flip=True)
        end = pts[-1]
        if wide:   # one looks into the sleeve
            throat = [m.vert(E.lerp(W, 0.45) + (down * math.cos(math.tau * k / n) + side_v * math.sin(math.tau * k / n)) * 0.05, fa) for k in range(n)]
            m.skin([rings[-1], throat], S["LINING"])
            m.cap(throat, E.lerp(W, 0.42), fa, S["LINING"])
        else:      # a cuff, or the roll of the sleeve
            r = rad[-1]
            col = S["DARK_LEATHER"] if kind == "mail" else S["LINEN"] if rolled else S["TRIM"]
            a, b = (end - d * 0.03, end + d * 0.014)
            if kind == "mail":
                a = E.lerp(W, 0.35)
            m.tube([a, a.lerp(b, 0.5), b], [r + (0.012 if kind != "mail" else 0.016), r + 0.015, r + 0.008], 8, fa if not rolled else {ua: 0.2, fa: 0.8}, col, ref=down)
        m.tube([E + d * 0.0, E.lerp(W, 0.35), E.lerp(W, 0.75), W], [0.044 * thin, 0.049 * thin, 0.037 * thin, 0.029 * thin], 7, fa, S["SKIN"], ref=down, ends=False)
        hand(m, side, s)
    return m


# --------------------------------------------------------------------- heads

def face(wide=1.0, jaw=1.0, nose=1.0, brow=1.0, gaunt=0.0, eye=1.0, lips=0.0, chin=1.0):
    m = Body(81)
    kw = dict(lift=0.45)
    rows = (  # z, half width, front, back
        (1.530, 0.044 * jaw, 0.100 * chin, 0.030), (1.565, 0.074 * jaw, 0.114 * (0.5 + chin / 2), 0.075), (1.612, (0.092 - 0.012 * gaunt) * wide, 0.116, 0.104), (1.665, 0.104 * wide, 0.118, 0.124),
        (1.715, 0.106 * wide, 0.116, 0.130), (1.765, 0.094 * wide, 0.098, 0.116), (1.805, 0.056 * wide, 0.058, 0.072))
    n = 12
    rings = [[m.vert(on_oval(360 * (k + 0.5) / n, wd, fr, bk, z, 0.0), "head") for k in range(n)] for z, wd, fr, bk in rows]
    front = lambda k: k in (0, 1, 2, n - 1, n - 2, n - 3)
    m.skin(rings, lambda i, k: S["FACE"] if front(k) else S["SKIN"], **kw)
    m.cap(rings[0], (0, -0.03, 1.524), "head", S["FACE"], flip=True, **kw)
    m.cap(rings[-1], (0, 0.004, 1.82), "head", S["SKIN"], **kw)
    tip = m.vert((0, -0.115 - 0.04 * nose, 1.642 - 0.012 * nose), "head")
    top, lf, rt, bt = (m.vert(p, "head") for p in ((0, -0.106, 1.698), (0.019 * nose, -0.106, 1.634), (-0.019 * nose, -0.106, 1.634), (0, -0.104, 1.624 - 0.008 * nose)))
    for a, b in ((top, rt), (rt, bt), (bt, lf), (lf, top)):
        m.tri(a, b, tip, S["FACE"], **kw)
    for s in (1, -1):
        x = s * 0.042
        m.box((x, -0.106, 1.683), (0.036, 0.018, 0.018 * eye), "head", S["EYE"], rot=(0, 0, s * 12), **kw)
        m.box((x - s * 0.004, -0.112, 1.683), (0.016, 0.012, 0.017 * eye), "head", S["IRIS"], rot=(0, 0, s * 12), **kw)
        m.tube([(s * 0.013, -0.117, 1.702 - 0.002 * brow), (s * 0.044, -0.119 - 0.003 * brow, 1.711), (s * 0.076, -0.096, 1.703)], [0.005 * brow + 0.002, 0.009 * brow, 0.004 * brow], 4, "head", S["BROW"], ref=(0, 0, 1), **kw)
        # ears
        m.box((s * 0.104 * wide, 0.012, 1.672), (0.02, 0.036, 0.052), "head", S["SKIN"], rot=(0, s * 8, s * -18), taper=1.15, **kw)
    m.box((0, -0.108 - 0.004 * lips, 1.594), (0.044 + 0.004 * lips, 0.014, 0.010 + 0.006 * lips), "head", S["LIP"], **kw)
    return m


def shell(m, rows, stuff, n=16, w="head", y0=0.0, cap=None, **kw):
    """Hair or cloth on the skull, open towards the face.
    rows: (z, half width, front, back, degrees left open on each side of the face)."""
    outer, inner = [], []
    for z, wd, fr, bk, gap in rows:
        degs = [gap + (360 - 2 * gap) * k / (n - 1) for k in range(n)]
        ww = w(z) if callable(w) else w
        outer.append([m.vert(on_oval(d, wd * (1 + m.u(-0.02, 0.02)), fr, bk, z, y0), ww) for d in degs])
        inner.append([m.vert(on_oval(d, wd - 0.014, fr - 0.014, bk - 0.014, z, y0), ww) for d in degs])
    m.skin(outer, stuff, closed=False, flip=True, **kw)
    m.skin(inner, stuff, closed=False, **kw)
    m.skin([outer[-1], inner[-1]], stuff, closed=False, **kw)
    for a, b, o2, i2 in zip(outer, inner, outer[1:], inner[1:]):
        m.quad(a[0], o2[0], i2[0], b[0], stuff, **kw)
        m.quad(b[-1], i2[-1], o2[-1], a[-1], stuff, **kw)
    if cap:
        m.cap(outer[0], cap, "head", stuff, **kw)


def lock(m, pts, rad, stuff, wts, ref, jitter=0.1):
    m.tube(list(reversed([Vector(p) for p in pts])), list(reversed(rad)), 5, list(reversed(wts)), stuff, ref=ref, jitter=jitter, lift=0.15)


def hair_weights(z, chain="hair"):
    b1, b2 = clamp((1.6 - z) / 0.12), clamp((1.46 - z) / 0.12)
    return {"head": 1 - b1, chain + "_1": b1 * (1 - b2), chain + "_2": b1 * b2}


def locks(m, length, degs, out=0.0, stuff=S["HAIR"], top=1.75):
    for i, deg in enumerate(degs):
        ln = length * (0.85 + 0.3 * m.u(0, 1))
        pts, rad, wts = [], [], []
        for j, f in enumerate((0.0, 0.5, 1.0)):
            z = top - (0.05 + ln) * f
            o = kit.over_mantle(z) * 0.86
            p = around(deg, max(0.108 + 0.01 * f, o) + out * f, max(0.122 + 0.012 * f, o + 0.012) + out * f, z)
            pts.append(p)
            rad.append(((0.02, 0.028, 0.006)[j], (0.036, 0.042, 0.012)[j]))
            wts.append(hair_weights(z))
        lock(m, pts, rad, stuff, wts, around(deg, 1, 1, 0))


CROWN = ((1.832, 0.05, 0.05, 0.062, 0), (1.808, 0.086, 0.088, 0.104, 0), (1.77, 0.108, 0.114, 0.132, 8))


def hair_short():
    m = Body(91)
    shell(m, CROWN + ((1.74, 0.115, 0.118, 0.142, 44), (1.69, 0.117, 0.12, 0.146, 78), (1.64, 0.11, 0.11, 0.138, 100), (1.585, 0.09, 0.09, 0.116, 118)), S["HAIR"], cap=(0, 0.0, 1.842))
    for i in range(6):   # a fringe that falls to one side
        x = -0.075 + 0.028 * i
        m.tube([(x + 0.012, -0.086, 1.80), (x, -0.124, 1.765), (x - 0.014, -0.128, 1.735 + 0.004 * i)], [0.02, 0.02, 0.007], 4, "head", S["HAIR"], jitter=0.1)
    return m


def hair_tousled():
    m = Body(92)
    shell(m, CROWN + ((1.74, 0.116, 0.118, 0.142, 50), (1.68, 0.117, 0.12, 0.146, 80), (1.61, 0.106, 0.1, 0.134, 104)), S["HAIR"], cap=(0, 0.0, 1.842))
    for i in range(18):
        a, z = m.u(0, 360), m.u(1.74, 1.83)
        r = 0.115 * math.sqrt(max(0.05, 1 - ((z - 1.72) / 0.13) ** 2))
        p = around(a, r, r * 1.12, z)
        m.tube([p, p + around(a + 40, 0.03, 0.03, 0.02)], [0.024, 0.004], 4, "head", S["HAIR"], jitter=0.15)
    locks(m, 0.1, (100, 130, 160, 200, 230, 260))
    return m


def hair_long():
    m = Body(93)
    shell(m, CROWN + ((1.74, 0.116, 0.118, 0.142, 48), (1.68, 0.118, 0.12, 0.146, 76)), S["HAIR"], cap=(0, 0.0, 1.842))
    locks(m, 0.27, [78 + 204 * i / 8 for i in range(9)])
    return m


def hair_ring():
    """What is left to a bald man."""
    m = Body(94)
    shell(m, ((1.725, 0.114, 0.1, 0.138, 88), (1.69, 0.118, 0.1, 0.144, 86), (1.635, 0.112, 0.1, 0.138, 98), (1.585, 0.092, 0.09, 0.118, 118)), S["HAIR"])
    return m


def hair_braid():
    m = Body(95)
    shell(m, CROWN + ((1.735, 0.114, 0.117, 0.142, 50), (1.68, 0.114, 0.116, 0.144, 82), (1.62, 0.1, 0.1, 0.136, 108)), S["HAIR"], cap=(0, 0.0, 1.842))
    pts = [(0, 0.125, 1.64), (0.004, 0.158, 1.56), (0, 0.168, 1.47), (0.004, 0.172, 1.38), (0, 0.17, 1.29), (0.0, 0.165, 1.2)]
    for i, (a, b) in enumerate(zip(pts, pts[1:])):
        a, b = Vector(a), Vector(b)
        m.tube([a, a.lerp(b, 0.5), b], [0.02, 0.04 - 0.004 * i, 0.019], 6, hair_weights((a.z + b.z) / 2), S["HAIR"], jitter=0.08)
    m.tube([(0, 0.165, 1.215), (0, 0.165, 1.19)], [0.026, 0.026], 6, hair_weights(1.2), S["TRIM"])
    m.tube([(0, 0.165, 1.19), (0, 0.162, 1.13)], [0.022, 0.008], 5, hair_weights(1.15), S["HAIR"])
    for s in (1, -1):   # strands beside the face
        m.tube([(s * 0.1, -0.05, 1.74), (s * 0.112, -0.058, 1.67), (s * 0.1, -0.06, 1.59)], [0.018, 0.018, 0.005], 4, "head", S["HAIR"], jitter=0.1)
    return m


def hair_plaits():
    """Two plaits over the shoulders, for the young."""
    m = Body(96)
    shell(m, CROWN + ((1.735, 0.115, 0.117, 0.142, 44), (1.68, 0.116, 0.118, 0.144, 78), (1.62, 0.1, 0.1, 0.13, 100)), S["HAIR"], cap=(0, 0.0, 1.842))
    for s in (1, -1):
        pts = [(s * 0.108, -0.005, 1.62), (s * 0.132, -0.045, 1.53), (s * 0.13, -0.12, 1.44), (s * 0.12, -0.172, 1.35), (s * 0.115, -0.182, 1.26)]
        for i, (a, b) in enumerate(zip(pts, pts[1:])):
            a, b = Vector(a), Vector(b)
            m.tube([a, a.lerp(b, 0.5), b], [0.018, 0.033, 0.018], 6, hair_weights((a.z + b.z) / 2, "beard"), S["HAIR"], jitter=0.08)
        m.tube([Vector(pts[-1]) + Vector((0, 0, 0.012)), Vector(pts[-1]) - Vector((0, 0, 0.014))], [0.024, 0.024], 6, hair_weights(1.26, "beard"), S["TRIM"])
        m.tube([pts[-1], Vector(pts[-1]) - Vector((0, 0, 0.06))], [0.018, 0.006], 5, hair_weights(1.22, "beard"), S["HAIR"])
    return m


def hair_bun():
    m = Body(97)
    shell(m, CROWN + ((1.735, 0.113, 0.116, 0.14, 48), (1.68, 0.113, 0.116, 0.142, 82), (1.615, 0.098, 0.1, 0.13, 108)), S["HAIR"], cap=(0, 0.0, 1.842))
    m.tube([(0, 0.13, 1.745), (0, 0.165, 1.755), (0, 0.2, 1.76), (0, 0.215, 1.762)], [0.03, 0.056, 0.05, 0.02], 8, "head", S["HAIR"], ref=(1, 0, 0), jitter=0.05)
    m.tube([(-0.075, 0.172, 1.79), (0.07, 0.178, 1.735)], [0.007, 0.007], 4, "head", S["WOOD"])
    return m


def beard(length, thick=1.0, plait=False):
    m = Body(101)
    t = clamp(length / 0.1) * thick
    for x, dep, part in ((-0.05, 0.012, 0.72), (0.05, 0.012, 0.78), (0.0, -0.01, 1.0)):
        ln = length * part
        pts, rad, wts = [], [], []
        for j, f in enumerate((0.0, 0.45, 1.0)):
            z = 1.585 + (0.015 if x else 0.0) - 0.012 - (ln + 0.028 * t) * f
            y = min(-0.085 + dep - 0.03 * t * min(1, f * 3) - 0.015 * f, -kit.over_mantle(z) * 0.93 - 0.006)
            pts.append((x * (1 - 0.62 * f * clamp(length * 4)), y, z))
            rad.append(((0.006 + 0.032 * t) * (0.8, 1, 0.1)[j], (0.006 + 0.046 * t) * (0.85, 1, 0.1)[j]))
            b1, b2 = clamp((1.56 - z) / 0.1), clamp((1.42 - z) / 0.12)
            wts.append({"head": 1 - b1, "beard_1": b1 * (1 - b2), "beard_2": b1 * b2})
        lock(m, pts, rad, S["BEARD"], wts, (0, 1, 0), 0.08)
    for s in (1, -1):   # cheeks and moustache
        m.tube([(s * 0.098, -0.03, 1.665), (s * 0.09, -0.06, 1.61), (s * 0.05, -0.1, 1.565)], [0.01, 0.022 * (0.6 + 0.4 * t), 0.024 * (0.6 + 0.4 * t)], 5, "head", S["BEARD"], jitter=0.06, lift=0.3)
        m.tube([(s * 0.003, -0.122, 1.616), (s * 0.034, -0.12, 1.606), (s * (0.052 + 0.02 * t), -0.1, 1.592 - 0.05 * clamp(length * 3))], [0.011, 0.012 + 0.003 * t, 0.004], 4, "head", S["BEARD"], ref=(0, 0, 1), lift=0.4)
    if plait:
        for z in (1.40, 1.31):
            m.tube([(0, -0.178, z + 0.014), (0, -0.18, z - 0.014)], [0.036, 0.034], 7, {"beard_1": 0.4, "beard_2": 0.6}, S["METAL"])
    return m


# ---------------------------------------------------------------------- hats

def brim(m, z, r0, r1, stuff, droop=0.02, n=16, under=None, wave=0.012):
    top, bot = [], []
    for i, r in enumerate((r0, (r0 + r1) / 2, r1)):
        rt, rb = [], []
        for k in range(n):
            p = around(360 * k / n, r, r * 1.05, z - droop * (i / 2) ** 2 + (m.u(-wave, wave) if i else 0), 0.004)
            rt.append(m.vert(p + Vector((0, 0, 0.012)), "head"))
            rb.append(m.vert(p - Vector((0, 0, 0.008)), "head"))
        top.append(rt)
        bot.append(rb)
    m.skin(top, stuff, flip=True)
    m.skin(bot, under or stuff)
    m.skin([top[-1], bot[-1]], stuff, flip=True)


def crown(m, rows, stuff, n=14, top=None, w="head"):
    """rows: (z, half width, front, back), from below."""
    rings = [[m.vert(on_oval(360 * (k + 0.5) / n, wd, fr, bk, z, 0.0), w) for k in range(n)] for z, wd, fr, bk in rows]
    m.skin(rings, stuff)
    m.cap(rings[-1], top or (0, 0, rows[-1][0] + 0.01), w, stuff if not callable(stuff) else stuff(9, 0))


def hat_straw():
    m = Body(111)
    brim(m, 1.765, 0.11, 0.265, S["STRAW"], 0.045, 18, wave=0.016)
    crown(m, ((1.76, 0.122, 0.128, 0.146), (1.80, 0.12, 0.126, 0.142), (1.865, 0.105, 0.11, 0.122), (1.89, 0.07, 0.075, 0.08)), lambda i, k: S["TRIM"] if i == 0 else S["STRAW"])
    return m


def hat_felt():
    """A crushed felt hat with a feather."""
    m = Body(112)
    brim(m, 1.765, 0.11, 0.21, S["HOOD"], 0.0, 16, wave=0.02)
    crown(m, ((1.76, 0.122, 0.128, 0.146), (1.79, 0.121, 0.127, 0.144), (1.865, 0.108, 0.118, 0.126), (1.90, 0.07, 0.09, 0.08)), lambda i, k: S["LEATHER"] if i == 0 else S["HOOD"], top=(0, 0.01, 1.885))
    m.tube([(-0.12, 0.0, 1.78), (-0.15, 0.05, 1.88), (-0.145, 0.12, 1.95)], [(0.008, 0.012), (0.006, 0.03), (0.003, 0.006)], 4, "head", S["TRIM"], ref=(1, 0, 0))
    return m


def hat_cap():
    """A cap with fur round it."""
    m = Body(113)
    crown(m, ((1.755, 0.126, 0.132, 0.15), (1.82, 0.124, 0.13, 0.146), (1.88, 0.09, 0.1, 0.1)), S["HOOD"], top=(0, 0.02, 1.885))
    ring = [on_oval(d, 0.124, 0.13, 0.148, 1.765 + (0.012 if d % 45 else 0), 0) for d in range(0, 360, 24)]
    for a, b in zip(ring, ring[1:] + ring[:1]):
        m.tube([a, b], [0.024, 0.024], 5, "head", S["FUR"], jitter=0.12)
    return m


def hat_helmet():
    """A kettle hat over a mail coif."""
    m = Body(114)
    weights = lambda z: {"head": clamp((z - 1.44) / 0.1), "chest": 1 - clamp((z - 1.44) / 0.1)}
    shell(m, ((1.78, 0.116, 0.122, 0.142, 20), (1.72, 0.12, 0.124, 0.146, 50), (1.64, 0.118, 0.122, 0.142, 52), (1.57, 0.108, 0.124, 0.13, 40), (1.52, 0.1, 0.125, 0.12, 4), (1.46, 0.135, 0.125, 0.13, 2), (1.40, 0.18, 0.15, 0.15, 2)),
          S["MAIL"], w=weights, n=18)
    brim(m, 1.77, 0.115, 0.205, S["METAL"], 0.04, 16, wave=0.003)
    crown(m, ((1.765, 0.13, 0.136, 0.154), (1.80, 0.127, 0.133, 0.15), (1.865, 0.1, 0.106, 0.115), (1.90, 0.045, 0.048, 0.05)), lambda i, k: S["GOLD"] if i == 0 else S["METAL"])
    m.box((0, 0.0, 1.875), (0.016, 0.2, 0.05), "head", S["METAL"], taper=0.5)
    return m


def hat_hood():
    m = Body(115)
    w = lambda z: {"head": clamp((z - 1.44) / 0.12), "chest": 1 - clamp((z - 1.44) / 0.12)}
    shell(m, ((1.872, 0.05, 0.06, 0.08, 4), (1.84, 0.1, 0.112, 0.13, 10), (1.78, 0.132, 0.142, 0.168, 26), (1.70, 0.14, 0.142, 0.176, 42), (1.62, 0.134, 0.138, 0.168, 42), (1.55, 0.122, 0.132, 0.15, 30), (1.49, 0.13, 0.128, 0.145, 12)),
          S["HOOD"], w=w, n=18, cap=(0, 0.01, 1.885))
    m.tube([(0, 0.13, 1.82), (0, 0.19, 1.77), (0, 0.205, 1.68)], [0.05, 0.035, 0.008], 6, ["head", {"head": 0.6, "hair_1": 0.4}, "hair_1"], S["HOOD"], ref=(1, 0, 0))
    return m


def hat_scarf():
    m = Body(116)
    shell(m, ((1.846, 0.05, 0.05, 0.062, 0), (1.82, 0.09, 0.092, 0.108, 0), (1.775, 0.114, 0.12, 0.138, 10), (1.74, 0.12, 0.122, 0.148, 52), (1.68, 0.12, 0.12, 0.15, 72), (1.61, 0.112, 0.11, 0.144, 78), (1.555, 0.092, 0.1, 0.124, 60)),
          S["SHAWL"], cap=(0, 0, 1.856), n=18)
    m.box((0, -0.095, 1.518), (0.045, 0.04, 0.036), "head", S["SHAWL"], rot=(0, 45, 0))
    for s in (1, -1):
        m.tube([(0, -0.1, 1.52), (s * 0.03, -0.128, 1.45)], [0.013, 0.022], 4, {"head": 0.4, "beard_1": 0.6}, S["SHAWL"])
    m.tube([(0, 0.13, 1.64), (0, 0.175, 1.55), (0, 0.18, 1.42)], [0.07, 0.05, 0.012], 6, ["head", "hair_1", "hair_2"], S["SHAWL"], ref=(1, 0, 0))
    return m


def hat_coif():
    """A linen cap, tied under the chin."""
    m = Body(117)
    shell(m, ((1.846, 0.05, 0.05, 0.062, 0), (1.82, 0.09, 0.092, 0.108, 0), (1.775, 0.114, 0.12, 0.138, 12), (1.74, 0.12, 0.122, 0.148, 54), (1.68, 0.12, 0.12, 0.15, 78), (1.615, 0.112, 0.11, 0.142, 92)), S["LINEN"], cap=(0, 0, 1.856), n=18)
    for s in (1, -1):
        m.tube([(s * 0.108, -0.02, 1.63), (s * 0.07, -0.075, 1.535), (0, -0.1, 1.515)], [0.009, 0.009, 0.011], 4, "head", S["LINEN"])
    return m


# --------------------------------------------------------------------- tools

def shaft(m, a, b, r=0.016, stuff="WOOD", bend=0.006):
    mid = [(0, 0, a + (b - a) * t) for t in (0, 0.33, 0.66, 1)]
    m.tube([Vector(p) + Vector((m.u(-bend, bend), m.u(-bend, bend), 0)) for p in mid], [r, r * 1.12, r, r * 1.05], 6, "tool", S[stuff], jitter=0.06)


def tool_hoe():
    m = Body(121)
    shaft(m, -0.62, 0.78)
    m.box((0, -0.03, 0.77), (0.036, 0.075, 0.036), "tool", S["METAL"])
    m.box((0, -0.10, 0.70), (0.16, 0.02, 0.15), "tool", S["METAL"], rot=(-28, 0, 0), taper=0.8)
    return m


def tool_hammer():
    m = Body(122)
    shaft(m, -0.09, 0.27, 0.015)
    m.box((0, 0.0, 0.28), (0.062, 0.15, 0.064), "tool", S["METAL"])
    m.box((0, -0.078, 0.28), (0.074, 0.02, 0.076), "tool", S["METAL"])
    return m


def tool_axe():
    m = Body(123)
    shaft(m, -0.34, 0.46, 0.017)
    m.box((0, 0.005, 0.42), (0.042, 0.075, 0.075), "tool", S["METAL"])
    ids = [m.vert(p, "tool") for p in ((-0.014, -0.03, 0.45), (0.014, -0.03, 0.45), (0.014, -0.03, 0.39), (-0.014, -0.03, 0.39), (0, -0.15, 0.50), (0, -0.165, 0.42), (0, -0.15, 0.33))]
    a, b, c, d, e, f, g = ids
    for t in ((a, d, e), (d, f, e), (d, g, f), (b, e, c), (c, e, f), (c, f, g), (a, e, b), (d, c, g)):
        m.tri(*t, S["METAL"])
    return m


def tool_basket():
    m = Body(124)
    rows = ((-0.34, 0.095), (-0.24, 0.135), (-0.15, 0.15))
    rings = [[m.vert(around(36 * k, r, r * 0.85, z), "tool") for k in range(10)] for z, r in rows]
    m.skin(rings, lambda i, k: S["STRAW"])
    m.cap(rings[0], (0, 0, -0.34), "tool", S["STRAW"], flip=True)
    m.cap(rings[-1], (0, 0, -0.10), "tool", S["GREEN"])
    for i in range(7):
        a = 51 * i
        m.tube([around(a, 0.05, 0.05, -0.13), around(a + 20, 0.09, 0.08, -0.06)], [0.026, 0.006], 4, "tool", S["GREEN"], jitter=0.2)
    m.tube([(0, -0.127, -0.15), (0, -0.1, -0.05), (0, 0, 0.0), (0, 0.1, -0.05), (0, 0.127, -0.15)], [0.012] * 5, 5, "tool", S["WOOD"], ref=(1, 0, 0))
    return m


def tool_bucket():
    m = Body(125)
    rings = [[m.vert(around(36 * k, r, r, z), "tool") for k in range(10)] for z, r in ((-0.42, 0.10), (-0.18, 0.125))]
    m.skin(rings, S["WOOD"])
    m.cap(rings[0], (0, 0, -0.42), "tool", S["WOOD"], flip=True)
    m.cap(rings[-1], (0, 0, -0.2), "tool", S["WATER"])
    for z, r in ((-0.38, 0.106), (-0.23, 0.123)):
        m.skin([[m.vert(around(36 * k, r + 0.004, r + 0.004, zz), "tool") for k in range(10)] for zz in (z - 0.012, z + 0.012)], S["METAL"])
    m.tube([(0, -0.125, -0.19), (0, -0.09, -0.05), (0, 0, 0.0), (0, 0.09, -0.05), (0, 0.125, -0.19)], [0.007] * 5, 4, "tool", S["METAL"], ref=(1, 0, 0))
    return m


def tool_spear():
    m = Body(126)
    shaft(m, -1.12, 0.88, 0.016, bend=0.004)
    m.tube([(0, 0, 0.84), (0, 0, 0.93)], [0.022, 0.02], 6, "tool", S["DARK_LEATHER"])
    m.tube([(0, 0, 0.9), (0, 0, 0.98), (0, 0, 1.16)], [(0.02, 0.012), (0.012, 0.045), (0.003, 0.003)], 4, "tool", S["METAL"])
    return m


def tool_stick():
    m = Body(127)
    shaft(m, -0.92, 0.10, 0.015, bend=0.016)
    m.tube([(0, 0.0, 0.08), (0, -0.03, 0.12), (0, -0.075, 0.105)], [0.018, 0.02, 0.015], 5, "tool", S["WOOD"], ref=(1, 0, 0), jitter=0.1)
    return m


def tool_ladle():
    m = Body(128)
    shaft(m, -0.08, 0.40, 0.010, bend=0.002)
    m.box((0, -0.025, 0.42), (0.065, 0.07, 0.045), "tool", S["WOOD"], taper=1.1)
    return m


def tool_book():
    """Open, on the left hand: its spine lies along the tool's Y."""
    m = Body(129)
    for s in (1, -1):
        m.box((s * 0.076, 0, 0.012), (0.15, 0.2, 0.012), "tool", S["LEATHER"], rot=(0, -s * 14, 0))
        m.box((s * 0.07, 0, 0.032), (0.132, 0.18, 0.024), "tool", S["PAPER"], rot=(0, -s * 14, 0), taper=0.96)
    return m


def tool_quill():
    m = Body(130)
    m.tube([(0, 0, -0.07), (0, 0.004, 0.02), (0, 0.02, 0.2)], [0.003, 0.008, 0.02], 4, "tool", S["PAPER"], ref=(1, 0, 0))
    return m


def tool_tongs():
    m = Body(131)
    for s in (1, -1):
        m.tube([(s * 0.018, 0, -0.1), (s * 0.012, 0, 0.12), (-s * 0.022, 0, 0.3), (-s * 0.006, 0, 0.4)], [0.008] * 4, 4, "tool", S["METAL"])
    return m


# -------------------------------------------------------------------- pieces

def pieces():
    yield "legs_hose", legs(True)
    yield "legs_dress", legs(False)
    yield "body_tunic", body_tunic()
    yield "body_dress", body_dress()
    yield "body_robe", body_robe()
    yield "body_coat", body_coat()
    for f in (over_bib, over_apron_m, over_apron_w, over_tabard, over_shawl, over_fur, over_cowl):
        yield f.__name__, f()
    for k in ("sleeve", "sleeve_w", "rolled", "rolled_w", "wide", "mail"):
        yield "arms_" + k, arms(k)
    yield "face_man", face()
    yield "face_broad", face(wide=1.08, jaw=1.28, nose=1.25, brow=1.35, chin=1.06)
    yield "face_lean", face(wide=0.95, jaw=0.9, nose=1.35, brow=1.0, gaunt=1.0)
    yield "face_woman", face(wide=0.95, jaw=0.86, nose=0.72, brow=0.55, eye=1.2, lips=1.0, chin=0.96)
    yield "face_matron", face(wide=1.04, jaw=1.08, nose=0.95, brow=0.65, eye=1.05, lips=0.7)
    yield "face_child", face(wide=1.02, jaw=0.96, nose=0.5, brow=0.45, eye=1.4, lips=0.3, chin=0.9)
    yield "face_old", face(wide=0.98, jaw=0.95, nose=1.5, brow=1.25, gaunt=1.4, eye=0.85)
    for f in (hair_short, hair_tousled, hair_long, hair_ring, hair_braid, hair_plaits, hair_bun):
        yield f.__name__, f()
    yield "beard_short", beard(0.05, 0.9)
    yield "beard_full", beard(0.14)
    yield "beard_long", beard(0.3)
    yield "beard_plait", beard(0.27, 1.15, True)
    for f in (hat_straw, hat_felt, hat_cap, hat_helmet, hat_hood, hat_scarf, hat_coif):
        yield f.__name__, f()


def tools():
    for f in (tool_hoe, tool_hammer, tool_axe, tool_basket, tool_bucket, tool_spear, tool_stick, tool_ladle, tool_book, tool_quill, tool_tongs):
        yield f.__name__, f()


def bake(m, figure):
    """The light on each face, as the mage has it: soft from above, less in corners. `figure`: also lies in the shade of a whole body."""
    verts, faces = list(m.v), [f[:3] for f in m.f]
    for o in figure:
        faces += [tuple(i + len(verts) for i in f[:3]) for f in o.f]
        verts += o.v
    bvh = BVHTree.FromPolygons(verts, faces)
    reach, rng = 0.3, random.Random(77)
    dirs = []
    for i in range(64):
        z = 1 - (2 * i + 1) / 64
        r, a = math.sqrt(1 - z * z), i * 2.39996
        dirs.append(Vector((math.cos(a) * r, math.sin(a) * r, z)))
    key = Vector((-0.4, -0.35, 0.8)).normalized()
    out = []
    for a, b, c, stuff, glow, lift in m.f:
        pa, pb, pc = m.v[a], m.v[b], m.v[c]
        n = (pb - pa).cross(pc - pa)
        n = n.normalized() if n.length > 1e-12 else Vector((0, 0, 1))
        p = (pa + pb + pc) / 3 + n * 0.004
        hits = total = 0.0
        for d in dirs:
            w = d.dot(n)
            if w <= 0.05:
                continue
            total += w
            hit = bvh.ray_cast(p, d, reach)
            if hit[0] is not None:
                hits += w * (1 - 0.7 * hit[3] / reach)
        ao = 1 - (0.62 * (1 - lift)) * hits / total if total else 1.0
        out.append(clamp((0.7 + 0.28 * n.z + 0.2 * max(0.0, n.dot(key))) * ao * rng.uniform(0.95, 1.05) * 0.86))
    return out


# ----------------------------------------------------------------- animation

# A pose, in degrees and metres:
#   hp hips offset, hr hips / sp spine / hd head as (pitch, roll, yaw)
#   fl fr ankle (x, y, z, toe pitch, toe yaw)
#   lh rh hand from its shoulder; lw rw which way the elbow points, 0 = down and back, 1 = out to the side
#   lb rb wrist bent, lc rc fingers closed 0..1
#   td the tool's direction, tt how far it is turned about itself
#   lt 1: the left hand holds the tool as well, `lg` metres along it from the right hand
BASE = dict(hp=(0, 0, -0.02), hr=(0, 0, 0), sp=(2, 0, 0), hd=(0, 0, 0),
            fl=(0.115, -0.03, 0.09, 0, 12), fr=(-0.115, 0.03, 0.09, 0, -14),
            lh=(0.075, -0.045, -0.50), rh=(-0.075, -0.04, -0.50), lw=(0.25,), rw=(0.25,), lb=(12,), rb=(12,), lc=(0.35,), rc=(0.35,),
            td=(0, -1, 0.25), tt=(0,), lt=(0,), lg=(0.3,))


def pose(**d):
    """BASE with parts of it replaced."""
    p = dict(BASE)
    p.update({k: v if isinstance(v, tuple) else (v,) for k, v in d.items()})
    return p


def plus(p, **d):
    q = dict(p)
    for k, v in d.items():
        q[k] = tuple(a + b for a, b in zip(q[k], v if isinstance(v, tuple) else (v,)))
    return q


def solve(p):
    """Pose -> transform (rest to posed) of every bone that is not cloth."""
    D = {"root": Matrix.Identity(4)}
    D["hips"] = Matrix.Translation(Vector(p["hp"])) @ kit.about(REST["hips"][0], rot(*p["hr"]))
    sp, hd = p["sp"], p["hd"]
    D["spine"] = D["hips"] @ kit.about(REST["spine"][0], rot(*(x * 0.45 for x in sp)))
    D["chest"] = D["spine"] @ kit.about(REST["chest"][0], rot(*(x * 0.55 for x in sp)))
    D["neck"] = D["chest"] @ kit.about(REST["neck"][0], rot(*(x * 0.45 for x in hd)))
    D["head"] = D["neck"] @ kit.about(REST["head"][0], rot(*(x * 0.55 for x in hd)))
    body = D["hips"].to_3x3()
    for side, s, key in (("L", 1, "fl"), ("R", -1, "fr")):
        x, y, z, pitch, yaw = p[key]
        pole = body @ Vector((s * 0.22, -1, 0)) if p["hp"][2] > -0.6 else Vector((s * 0.2, -0.3, -1))
        h = D["hips"] @ REST["thigh." + side][0]
        a, b, end = kit.limb(h, "thigh." + side, "shin." + side, REST["foot." + side][0], Vector((x, y, z)), pole, Vector((0, -1, 0)))
        D["thigh." + side], D["shin." + side] = a, b
        D["foot." + side] = Matrix.Translation(end) @ rot(pitch, 0, yaw) @ Matrix.Translation(-REST["foot." + side][0])
    chest = D["chest"].to_3x3()
    grip = td = None
    for side, s, h, w, bend, curl in (("R", -1, "rh", "rw", "rb", "rc"), ("L", 1, "lh", "lw", "lb", "lc")):
        ua, fa, ha, fi = "upperarm." + side, "forearm." + side, "hand." + side, "fingers." + side
        sh = D["chest"] @ REST[ua][0]
        target = sh + Vector(p[h])
        if side == "L" and p["lt"][0] > 0:
            target = target.lerp(grip + td * p["lg"][0], clamp(p["lt"][0]))
        out = p[w][0]
        a, b, end = kit.limb(sh, ua, fa, REST[ha][1], target, chest @ Vector((s * (0.25 + out), 1 - 0.8 * out, -0.5 + 0.3 * out)), Vector((s * 0.3, 1, 0)))
        D[ua], D[fa] = a, b
        D[ha] = b @ kit.about(REST[ha][0], rot(0, -s * p[bend][0], 0))
        axis = (REST[ha][1] - REST[ha][0]).normalized().cross(Vector((0, 0, -1))).normalized()   # across the palm
        D[fi] = D[ha] @ kit.about(REST[fi][0], Matrix.Rotation(math.radians(95) * p[curl][0], 4, axis))
        if side == "R":
            grip, td = D[ha] @ REST[ha][1], Vector(p["td"]).normalized()
    # the tool: z along `td`, its front (-y) down when it points ahead. It turns
    # about the line across the body, so it can swing up over the shoulder and back.
    side = Vector((1, 0, 0)) - td * td.x
    side = side.normalized() if side.length > 0.2 else td.cross(Vector((0, 0, 1))).normalized()
    front = side.cross(td)
    front = front if front.dot(Vector((0, -td.z, td.y))) > 0 else -front
    r = Matrix((-front.cross(td), -front, td)).transposed()
    r = r if r.determinant() > 0 else Matrix((front.cross(td), -front, td)).transposed()
    D["tool"] = Matrix.Translation(grip) @ (r @ Matrix.Rotation(math.radians(p["tt"][0]), 3, "Z")).to_4x4() @ Matrix.Translation(-GRIP)
    return D


sin = lambda x: math.sin(math.tau * x)
cos = lambda x: math.cos(math.tau * x)


def bump(x, a, b):
    """0 outside of a..b, 1 in the middle."""
    return math.sin(math.pi * clamp((x - a) / (b - a))) ** 2


def hold(x, a, b, c, d):
    """Rises a..b, stays, falls c..d."""
    f = clamp((x - a) / (b - a)) * (1 - clamp((x - c) / (d - c)))
    return f * f * (3 - 2 * f)


def clips():
    """name: (seconds, pose function, wind). All of them are loops."""
    out = {}

    def alive(p, u, breaths=2, k=1.0):
        """Breath and a slow shift of weight, under everything they do."""
        b, s = sin(u * breaths), sin(u)
        return plus(p, hp=(0.010 * s * k, 0, 0.004 * b - 0.002), hr=(0, -0.9 * s * k, 0), sp=(1.1 * b, 0.9 * s * k, 0), hd=(-0.8 * b, 0, 0),
                    lh=(0.004 * b, -0.004 * s, 0.006 * b), rh=(-0.004 * b, 0.004 * s, 0.006 * b))

    # ---- standing about
    rest = pose()

    def idle(t):
        u = t / 6
        p = alive(rest, u, 3)
        shift = hold(u, 0.35, 0.45, 0.8, 0.92)      # onto one leg, the other knee goes soft
        p = plus(p, hp=(-0.032 * shift, 0, -0.012 * shift), hr=(0, 3.5 * shift, 5 * shift), sp=(0, -4 * shift, -4 * shift), fl=(0.012 * shift, -0.05 * shift, 0.008 * shift, 6 * shift, 8 * shift))
        itch = hold(u, 0.12, 0.17, 0.25, 0.31)      # rubs the neck
        scratch = itch * sin(t * 2.6)
        return plus(p, hd=(-3 * itch, 5 * itch, 14 * math.sin(math.tau * u) ** 3), rh=(0.02 * itch, -0.10 * itch + 0.012 * scratch, 0.66 * itch + 0.015 * scratch), rw=0.75 * itch, rb=30 * itch, rc=0.25 * itch)
    out["idle"] = (6, idle, 0.4)

    akimbo = pose(lh=(0.075, -0.07, -0.385), rh=(-0.075, -0.07, -0.385), lw=1.3, rw=1.3, lb=-35, rb=-35, lc=0.8, rc=0.8, fl=(0.15, -0.05, 0.09, 0, 20), fr=(-0.14, 0.02, 0.09, 0, -18), sp=(-3, 0, 0))
    out["akimbo"] = (5, lambda t: plus(alive(akimbo, t / 5), hd=(-2, 0, 16 * sin(t / 5) ** 3), hr=(0, 1.6 * sin(t / 5), 4 * sin(t / 5))), 0.4)

    folded = pose(lh=(-0.155, -0.215, -0.245), rh=(0.150, -0.245, -0.215), lw=0.7, rw=0.7, lb=10, rb=10, lc=0.5, rc=0.55, sp=(-2, 0, 0), fl=(0.13, -0.06, 0.09, 0, 18), fr=(-0.12, 0.03, 0.09, 0, -16))
    out["folded"] = (5, lambda t: plus(alive(folded, t / 5), hd=(2, 0, -14 * sin(t / 5) ** 3)), 0.4)

    # ---- on their way
    def walk(t):
        u = t
        ln, st = 0.72, 0.6
        fl = foot_path(u, st, ln, 0.07, -0.02, 0.1, 0)
        fr = foot_path(u + 0.5, st, ln, 0.07, -0.02, 0.1, 0)
        c = cos(u)
        bob = -0.018 * cos(2 * u - 0.2)
        return dict(plus(rest, hp=(0.018 * sin(u + 0.05), 0, bob - 0.012), hr=(3, 2.2 * sin(u), 7 * c), sp=(2, -1.5 * sin(u), -13 * c), hd=(-3, 0, 5 * c),
                         lh=(0.005, 0.19 * c * -1 * -1, 0.035 * abs(c)), rh=(-0.005, -0.19 * c, 0.035 * abs(c)), lb=-6 * c, rb=6 * c),
                    fl=(0.085, *fl, 7), fr=(-0.085, *fr, -7))
    out["walk"] = (1.0, walk, 1.2)

    def run(t):
        T = 16 / 30
        u = t / T
        ln, st = 0.86, 0.27
        fl = foot_path(u, st, ln, 0.25, 0.04, 0.13, 0.16)
        fr = foot_path(u + 0.5, st, ln, 0.25, 0.04, 0.13, 0.16)
        c = cos(u)
        bob = -0.035 * cos(2 * u - 0.27)
        return pose(hp=(0, 0, bob - 0.04), hr=(9, 2.5 * sin(u), 12 * c), sp=(13, 0, -25 * c), hd=(-15, 0, 10 * c), fl=(0.08, *fl, 3), fr=(-0.08, *fr, -3),
                    lh=(0.03, -0.12 + 0.27 * c, -0.24 - 0.05 * c), rh=(-0.03, -0.12 - 0.27 * c, -0.24 + 0.05 * c), lw=0.1, rw=0.1, lc=0.9, rc=0.9)
    out["run"] = (16 / 30, run, 4.0)

    # ---- talk
    chat = pose(fl=(0.12, -0.06, 0.09, 0, 14), fr=(-0.12, 0.03, 0.09, 0, -14))

    def talk(t):
        u = t / 5
        a, b = hold(u, 0.02, 0.1, 0.34, 0.44), hold(u, 0.42, 0.52, 0.86, 0.96)
        beat = sin(t * 1.4)
        p = alive(chat, u, 2, 0.6)
        p = plus(p, rh=(0.02 * a - 0.04 * b, -0.27 * a - 0.24 * b, (0.24 + 0.05 * beat) * a + (0.26 + 0.035 * beat) * b), rb=(-22 * a - 30 * b), rc=(-0.25 * a - 0.2 * b), rw=0.25 * b,
                 lh=(0.03 * b, -0.23 * b, (0.23 - 0.04 * beat) * b), lb=-30 * b, lc=-0.25 * b, lw=0.25 * b)
        return plus(p, hd=(3 * sin(t * 0.8) + 4 * bump(u, 0.45, 0.6), 4 * sin(u), 6 * a - 5 * b), sp=(3 * a, 0, 7 * a - 4 * b), hp=(0, -0.012 * a, 0))
    out["talk"] = (5, talk, 0.4)

    def listen(t):
        u = t / 4
        p = alive(blend(chat, folded, 0.0), u, 2, 1.3)
        chin = hold(u, 0.3, 0.42, 0.78, 0.9)
        nod = 7 * bump(u, 0.1, 0.18) + 6 * bump(u, 0.18, 0.27) + 5 * bump(u, 0.9, 1.0)
        return plus(p, hd=(nod + 2 * chin, 6 * chin, 0), rh=(0.145 * chin, -0.175 * chin, 0.52 * chin), rw=0.3 * chin, rc=0.35 * chin, rb=8 * chin,
                    lh=(-0.12 * chin, -0.17 * chin, 0.24 * chin), lw=0.4 * chin)
    out["listen"] = (4, listen, 0.4)

    fists = pose(sp=(9, 0, 0), hd=(-7, 0, 0), hp=(0, -0.05, -0.03), fl=(0.12, -0.17, 0.09, 0, 8), fr=(-0.13, 0.11, 0.09, 0, -22), lh=(0.07, -0.04, -0.46), lc=1.0)

    def quarrel(t):
        u = t / 3
        jab = abs(sin(t * 1.5)) ** 0.6
        fling = hold(u, 0.62, 0.7, 0.84, 0.95)
        p = plus(fists, sp=(4 * jab, 0, 10 * jab - 22 * fling), hd=(3 * sin(t * 3), 3 * sin(t * 2), -8 * jab + 16 * fling))
        a = dict(p, rh=(0.03, -0.34 - 0.13 * jab, 0.02 + 0.05 * jab), rw=(0.35,), rc=(0.75,), rb=(0,))
        b = dict(p, rh=(-0.32, -0.26, 0.06), lh=(0.32, -0.24, -0.02), rw=(0.6,), lw=(0.6,), rc=(0.0,), lc=(0.0,), rb=(-25,), lb=(-25,))
        return blend(a, b, fling)
    out["quarrel"] = (3, quarrel, 0.6)

    def scorn(t):
        u = t / 4
        away = hold(u, 0.3, 0.4, 0.75, 0.88)
        p = plus(alive(folded, u, 3), sp=(-5, 0, 10 * away), hd=(-6, 4 * away, 34 * away + 5 * sin(t) * (1 - away)), hr=(0, 0, 6 * away), hp=(0, 0.03, 0))
        return plus(p, fr=(0, 0, 0.0, -14 * abs(sin(t * 1.0)) ** 3 * (1 - away), 0))      # the foot taps
    out["scorn"] = (4, scorn, 0.5)

    def warm(t):
        u = t / 4
        laugh = hold(u, 0.05, 0.15, 0.42, 0.55)
        heart = hold(u, 0.55, 0.66, 0.86, 0.97)
        ha = sin(t * 3.5)
        p = alive(chat, u, 2, 0.7)
        return plus(p, sp=(-7 * laugh + 1.6 * ha * laugh + 6 * heart, 0, 0), hd=(-12 * laugh + 2 * ha * laugh + 6 * heart, 5 * heart, 0), hp=(0, 0, 0.006 * ha * laugh),
                    lh=(-0.10 * laugh, -0.16 * laugh, (0.22 + 0.008 * ha) * laugh), lw=0.8 * laugh, lc=-0.1 * laugh,
                    rh=(0.17 * heart - 0.03 * laugh, -0.165 * heart - 0.22 * laugh, 0.36 * heart + 0.24 * laugh), rw=0.7 * heart, rc=-0.2 * heart, rb=(-10 * laugh))
    out["warm"] = (4, warm, 0.4)

    def peace(t):
        shake = sin(t * 2) * hold(t / 3, 0.2, 0.3, 0.7, 0.85)
        p = alive(chat, t / 3, 1, 0.4)
        return plus(dict(p, fl=(0.12, -0.14, 0.09, 0, 8)), hp=(0, -0.05, -0.01), sp=(9, 0, 8), hd=(-3 + 2 * shake, 0, -4), rh=(0.08, -0.40, 0.29 + 0.035 * shake), rw=0.0, rc=0.25, rb=-12)
    out["peace"] = (3, peace, 0.4)

    # ---- trades
    two = dict(lt=1.0, lc=1.0, rc=1.0, lb=0, rb=0)
    wide_stand = dict(fl=(0.15, -0.22, 0.09, 0, 10), fr=(-0.15, 0.16, 0.09, 0, -26))
    h_up = pose(sp=(-4, 0, -12), hr=(0, 0, -8), hd=(6, 0, 14), hp=(0, 0.05, -0.03), rh=(0.02, -0.26, 0.03), td=(0.06, -0.50, 0.95), lg=-0.42, rw=0.5, lw=0.5, **wide_stand, **two)
    h_hit = pose(sp=(33, 0, 8), hr=(16, 0, 6), hd=(-14, 0, -6), hp=(0, 0.07, -0.13), rh=(0.12, -0.31, -0.33), td=(0.03, -0.80, -0.56), lg=-0.42, rw=0.4, lw=0.4, **wide_stand, **two)
    h_pull = plus(h_hit, sp=(-6, 0, -6), hp=(0, 0.05, 0.02), rh=(-0.02, 0.15, 0.05), td=(0, 0.02, 0.05))
    out["hoe"] = (2.4, lambda t: keyed([(0, h_up, ""), (0.22, plus(h_up, sp=(-3, 0, -2), rh=(0, 0.01, 0.03)), "out"), (0.55, h_hit, "in"), (0.68, plus(h_hit, hp=(0, 0, 0.008)), "out"),
                                        (1.25, h_pull, "soft"), (1.55, plus(h_pull, sp=(-3, 0, 0)), "soft"), (2.4, h_up, "soft")], t), 0.6)

    c_up = pose(sp=(-10, 6, -34), hr=(-2, 0, -16), hd=(8, 0, 40), hp=(-0.02, 0.05, -0.05), rh=(0.02, -0.12, 0.22), td=(-0.25, 0.75, 0.75), lg=-0.26, rw=0.8, lw=0.4, **wide_stand, **two)
    c_hit = pose(sp=(30, 0, 12), hr=(14, 0, 10), hd=(-10, 0, -10), hp=(0, 0.02, -0.17), rh=(0.13, -0.42, -0.22), td=(0.05, -1, -0.30), lg=-0.26, rw=0.3, lw=0.3, **wide_stand, **two)
    out["chop"] = (2.1, lambda t: keyed([(0, c_up, ""), (0.2, plus(c_up, sp=(-3, 0, -4)), "out"), (0.45, c_hit, "in"), (0.53, plus(c_hit, rh=(0, 0, 0.012), hp=(0, 0, 0.008)), "out"), (0.95, plus(c_hit, sp=(-5, 0, 0), hd=(-3, 0, 0)), "soft"),
                                         (1.35, plus(c_hit, sp=(-16, 0, -8), rh=(-0.03, 0.10, 0.10), td=(0, 0.1, 0.5), hp=(0, 0.02, 0.07)), "soft"), (2.1, c_up, "soft")], t), 0.6)

    at_anvil = dict(fl=(0.15, -0.12, 0.09, 0, 16), fr=(-0.15, 0.08, 0.09, 0, -20), lh=(0.03, -0.33, -0.31), lc=1.0, rc=1.0, lb=-8, rb=0, lw=0.35)
    a_up = pose(sp=(6, 0, -16), hr=(3, 0, -5), hd=(12, 0, 12), hp=(0, 0, -0.03), rh=(-0.07, -0.13, 0.13), td=(0.10, -0.35, 1), rw=0.55, **at_anvil)
    a_hit = pose(sp=(20, 0, 8), hr=(7, 0, 4), hd=(9, 0, -8), hp=(0, 0, -0.06), rh=(0.13, -0.38, -0.27), td=(0.16, -1, -0.10), rw=0.3, **at_anvil)
    tap = plus(a_hit, rh=(0, 0.02, 0.09), td=(0, 0.1, 0.35), sp=(-3, 0, -2))
    out["hammer"] = (2.2, lambda t: keyed([(0, a_up, ""), (0.10, plus(a_up, rh=(0, 0.02, 0.03)), "out"), (0.27, a_hit, "in"), (0.36, tap, "out"), (0.48, a_hit, "in"), (0.56, tap, "out"),
                                           (0.95, a_up, "soft"), (1.05, plus(a_up, rh=(0, 0.02, 0.03)), "out"), (1.22, a_hit, "in"), (1.32, tap, "out"), (1.6, plus(tap, hd=(6, 8, 6), lh=(0.0, 0.02, 0.05)), "soft"), (2.2, a_up, "soft")], t), 0.4)

    # kneels on one knee and gathers
    k_low = pose(hp=(0, 0.02, -0.44), hr=(16, 0, 0), sp=(26, 0, 0), hd=(2, 0, 0), fl=(0.13, -0.24, 0.09, 0, 10), fr=(-0.12, 0.36, 0.17, 58, -6), rh=(0.02, -0.30, -0.30), lh=(0.06, -0.40, -0.40), lw=0.4, rw=0.3)
    k_basket = dict(rh=(-0.10, -0.12, -0.40), rc=(1.0,), td=(0, 0, 1))
    pick = lambda **d: dict(plus(k_low, **d), **k_basket)

    def gather(t):
        u = t / 4
        r1, r2 = hold(u, 0.02, 0.14, 0.20, 0.30), hold(u, 0.48, 0.60, 0.66, 0.76)
        put = hold(u, 0.24, 0.34, 0.38, 0.47) + hold(u, 0.72, 0.82, 0.86, 0.96)
        grab = hold(u, 0.12, 0.17, 0.34, 0.38) + hold(u, 0.58, 0.63, 0.82, 0.86)
        look = hold(u, 0.86, 0.90, 0.95, 0.99)
        return pick(sp=(9 * r1 + 9 * r2, 0, -8 * r1 + 9 * r2 - 13 * put), lh=(0.10 * r1 - 0.06 * r2 - 0.24 * put, -0.08 * (r1 + r2) + 0.17 * put, -0.10 * (r1 + r2) + 0.06 * put), lc=0.55 * grab - 0.15,
                    hd=(4 * (r1 + r2) - 22 * look, 0, -4 * r1 + 5 * r2 + 14 * put + 10 * look), lw=-0.2 * put)
    out["gather"] = (4, gather, 0.4)

    # kneels on both and scrubs cloth on a board
    s_low = pose(hp=(0, 0.10, -0.46), hr=(12, 0, 0), sp=(28, 0, 0), hd=(4, 0, 0), fl=(0.13, 0.44, 0.16, 60, 4), fr=(-0.13, 0.44, 0.16, 60, -4), lh=(-0.07, -0.33, -0.40), rh=(0.07, -0.33, -0.40), lw=0.45, rw=0.45, lc=0.9, rc=0.9)

    def scrub(t):
        u = t / 4
        wring = hold(u, 0.62, 0.70, 0.88, 0.97)
        go = sin(t * 1.75) * (1 - wring)
        tw = sin(t * 1.0) * wring
        return plus(s_low, sp=(5 * go - 14 * wring, 0, 0), hp=(0, -0.03 * go, 0.01 * go), lh=(-0.02 * wring, -0.09 * go, 0.04 * go + 0.17 * wring), rh=(0.02 * wring, -0.09 * go, 0.04 * go + 0.17 * wring),
                    lb=30 * tw, rb=-30 * tw, hd=(-2 * go - 2 * wring, 0, 4 * sin(u)))
    out["scrub"] = (4, scrub, 0.3)

    kneel = pose(hp=(0, 0.10, -0.455), hr=(2, 0, 0), sp=(8, 0, 0), hd=(20, 0, 0), fl=(0.11, 0.44, 0.16, 60, 4), fr=(-0.11, 0.44, 0.16, 60, -4), lh=(-0.165, -0.24, -0.10), rh=(0.165, -0.24, -0.10), lw=0.25, rw=0.25, lb=-28, rb=-28, lc=0.05, rc=0.05)
    out["pray"] = (6, lambda t: plus(kneel, sp=(1.6 * sin(t / 3) + 9 * hold(t / 6, 0.55, 0.68, 0.8, 0.93), 0, 0), hd=(1.2 * sin(t / 3) + 8 * hold(t / 6, 0.55, 0.68, 0.8, 0.93), 0, 0), hp=(0, 0, 0.004 * sin(t / 3))), 0.2)

    def bless(t):
        u = t / 6
        up = hold(u, 0.05, 0.22, 0.45, 0.6)
        sign = hold(u, 0.6, 0.68, 0.9, 0.98)
        x, y = 0.09 * sin((u - 0.68) * 5) * sign, 0.09 * cos((u - 0.68) * 5) * sign
        p = alive(pose(lh=(-0.05, -0.25, -0.28), lc=0.2, lw=0.4, rh=(0.05, -0.25, -0.28), rc=0.2, rw=0.4), u, 2, 0.6)
        return plus(p, lh=(0.24 * up, -0.14 * up, 0.42 * up), rh=(-0.24 * up + x, -0.14 * up - 0.18 * sign, 0.42 * up + 0.28 * sign + y), lb=-34 * up, rb=(-34 * up - 10 * sign), hd=(-13 * up + 5 * sign, 0, 0), sp=(-5 * up + 3 * sign, 0, 0), lc=-0.15 * up, rc=-0.1 * up)
    out["bless"] = (6, bless, 0.4)

    def read(t):   # the book lies on the left hand, the right turns the leaves
        u = t / 6
        turn, line = hold(u, 0.74, 0.80, 0.88, 0.94), (u * 6) % 1.0
        p = alive(pose(lh=(-0.13, -0.25, -0.17), lb=-10, lc=0.15, lw=0.2, rh=(0.09, -0.29, -0.15), rb=-20, rc=0.45, rw=0.4, sp=(4, 0, 0), hd=(21, 0, 0)), u, 2, 0.8)
        return plus(p, rh=(0.05 * line * (1 - turn) + 0.10 * turn * sin((u - 0.74) * 5), 0, 0.045 * turn), hd=(-0.4 * line, 0, 5 * line - 2.5))
    out["read"] = (6, read, 0.2)

    def write(t):   # at a lectern: along the line, back, now and then to the ink
        u = t / 6
        line, ink = (u * 5) % 1.0, hold(u, 0.80, 0.86, 0.92, 0.985)
        p = alive(pose(rh=(0.0, -0.36, -0.20), rb=-14, rc=0.85, rw=0.35, lh=(-0.05, -0.33, -0.23), lc=0.05, lb=-10, lw=0.4, sp=(12, 0, 0), hd=(20, 0, 0), td=(-0.25, 0.35, 1)), u, 2, 0.5)
        w = 1 - ink
        return plus(p, rh=((0.10 * line + 0.005 * sin(t * 5)) * w - 0.04 * ink, 0.006 * sin(t * 4.0) * w - 0.05 * ink, 0.006 * sin(t * 6) * w + 0.07 * ink), hd=(-4 * ink, 0, (5 * line - 2) * w - 8 * ink))
    out["write"] = (6, write, 0.2)

    def stir(t):
        u = t / 4
        taste = hold(u, 0.62, 0.72, 0.82, 0.92)
        w = 1 - taste
        a, b = 0.075 * sin(t * 0.75), 0.06 * cos(t * 0.75)
        p = pose(sp=(13, 0, 4), hd=(13, 0, -3), rh=(0.10, -0.31, -0.19), rw=0.55, rc=1.0, rb=10, td=(0.05, -0.45, -1), lh=(0.045, -0.10, -0.38), lw=1.2, lb=-30, lc=0.7, fl=(0.13, -0.09, 0.09, 0, 14), fr=(-0.13, 0.06, 0.09, 0, -16))
        return plus(p, rh=(a * w + 0.05 * taste, b * w + 0.08 * taste, 0.30 * taste), td=(a * 1.2 * w - 0.2 * taste, b * w + 0.2 * taste, 1.35 * taste), sp=(-7 * taste, 2 * sin(t * 0.75) * w, 3 * sin(t * 0.75) * w), hd=(-8 * taste, 6 * taste, 0))
    out["stir"] = (4, stir, 0.3)

    def weave(t):
        u = t / 2.4
        s, c = sin(u), cos(u)
        beat = max(0.0, sin(2 * u + 0.25)) ** 3
        p = pose(sp=(9, 0, 0), hd=(14, 0, 0), lh=(0.0, -0.34, -0.17), rh=(0.0, -0.34, -0.17), lw=0.5, rw=0.5, lc=0.6, rc=0.6, fl=(0.12, -0.10, 0.09, 0, 8), fr=(-0.12, 0.03, 0.09, 0, -10))
        return plus(p, lh=(-0.09 * s, 0.10 * beat, 0.03 * s), rh=(-0.09 * s, 0.10 * beat, -0.03 * s), sp=(-3 * beat, 0, 5 * s), hd=(0, 0, -9 * s), lc=0.4 * s, rc=-0.4 * s, fl=(0, 0, 0.0, -9 * max(0, c), 0))
    out["weave"] = (2.4, weave, 0.3)

    def cry(t):   # hands to the mouth, then an arm over the wares
        u = t / 5
        call, show = hold(u, 0.04, 0.12, 0.34, 0.42), hold(u, 0.44, 0.56, 0.84, 0.96)
        p = alive(chat, u, 2, 0.8)
        return plus(p, rh=(0.12 * call - 0.12 * show, -0.17 * call - 0.34 * show, 0.55 * call + (0.27 + 0.02 * sin(t)) * show), lh=(-0.10 * call, -0.17 * call - 0.02, 0.53 * call), rw=0.35 * call, lw=0.4 * call, rb=(-10 * call - 34 * show), rc=-0.25 * show,
                    sp=(-7 * call + 4 * show, 0, -14 * show), hd=(-9 * call, 0, 9 * sin(u * 2) * call + 8 * show), hp=(0, -0.02 * call, 0))
    out["cry"] = (5, cry, 0.4)

    def beckon(t):
        u = t / 5
        wave = hold(u, 0.10, 0.20, 0.46, 0.56)
        flick = sin(t * 2.0)
        p = alive(pose(lh=(0.075, -0.07, -0.385), lw=1.3, lb=-35, lc=0.8, fl=(0.13, -0.06, 0.09, 0, 18), fr=(-0.12, 0.03, 0.09, 0, -14)), u, 2)
        return plus(p, rh=(-0.05 * wave, -0.27 * wave, (0.38 + 0.03 * flick) * wave), rb=(-14 + 26 * flick) * wave, rc=(0.1 + 0.4 * flick) * wave, sp=(4 * wave, 0, 5 * wave), hd=(3 * wave, 6 * wave, 11 * sin(u) ** 3 * (1 - wave)))
    out["beckon"] = (5, beckon, 0.4)

    on_guard = pose(rh=(-0.13, -0.24, -0.22), rw=0.5, rc=1.0, rb=0, td=(-0.02, 0.0, 1), lh=(0.06, -0.06, -0.40), lw=1.0, lb=-20, lc=0.9, sp=(-3, 0, 0), fl=(0.14, -0.05, 0.09, 0, 18), fr=(-0.13, 0.03, 0.09, 0, -18))

    def guard(t):
        u = t / 6
        shift = hold(u, 0.45, 0.55, 0.85, 0.95)
        return plus(alive(on_guard, u, 2, 0.8), hd=(0, 0, 38 * math.sin(math.tau * u) ** 3 if u < 0.5 else 30 * math.sin(math.tau * u) ** 3), hp=(0.028 * shift, 0, -0.01 * shift), hr=(0, -3 * shift, 0), sp=(0, 3 * shift, 0))
    out["guard"] = (6, guard, 0.5)

    # ---- table and tavern
    def eat(t):
        u = t / 4
        bite = hold(u, 0.18, 0.32, 0.40, 0.52)
        chew = sin(t * 2) * hold(u, 0.42, 0.5, 0.9, 1.0)
        p = alive(pose(lh=(-0.05, -0.27, -0.22), lb=-20, lc=0.35, lw=0.35, rh=(0.05, -0.28, -0.20), rc=0.8, rw=0.4, sp=(6, 0, 0), hd=(8, 0, 0)), u, 2, 0.6)
        return plus(p, rh=(0.09 * bite, 0.08 * bite, 0.33 * bite), rb=16 * bite, hd=(6 * bite + 1.6 * chew, 0, 5 * sin(u) * (1 - bite)), sp=(4 * bite, 0, 0))
    out["eat"] = (4, eat, 0.2)

    def drink(t):
        u = t / 5
        sip = hold(u, 0.25, 0.38, 0.52, 0.64)
        wipe = hold(u, 0.66, 0.72, 0.78, 0.86)
        p = alive(pose(rh=(0.0, -0.27, -0.20), rc=1.0, rw=0.3, td=(0, 0, 1), lh=(0.075, -0.07, -0.385), lw=1.3, lb=-35, lc=0.8, sp=(-2, 0, 0), fl=(0.14, -0.06, 0.09, 0, 18), fr=(-0.13, 0.03, 0.09, 0, -18)), u, 2, 1.3)
        return plus(p, rh=(0.12 * sip, 0.03 * sip, 0.40 * sip), rw=0.5 * sip, td=(0.1 * sip, 0.75 * sip, 0), hd=(-17 * sip, 0, 7 * sin(u)), sp=(-6 * sip, 0, 0),
                    lh=(-0.17 * wipe, -0.10 * wipe, 0.52 * wipe), lw=-0.5 * wipe)
    out["drink"] = (5, drink, 0.3)

    def dance(t):
        T = 2.0
        u = t / T
        hop = abs(sin(u * 2))
        s, c = sin(u), cos(u)
        step = lambda side: (side * 0.12 + 0.05 * s, -0.05 - 0.12 * max(0, side * s), 0.09 + 0.17 * max(0, side * s) ** 1.5, 16 * max(0, side * s), side * 14)
        return pose(hp=(0.05 * s, 0, -0.055 + 0.045 * hop), hr=(2, 5 * s, 16 * c), sp=(-3, -7 * s, -10 * c), hd=(-6, 7 * s, 4 * c), fl=step(1), fr=step(-1),
                    lh=(0.22, -0.13, 0.33 + 0.10 * s), rh=(-0.22, -0.13, 0.33 - 0.10 * s), lw=0.9, rw=0.9, lb=-20 + 20 * c, rb=-20 - 20 * c, lc=0.15 + 0.7 * hop, rc=0.15 + 0.7 * hop)
    out["dance"] = (2.0, dance, 0.8)

    # ---- afraid
    low = pose(hp=(0, 0.09, -0.40), hr=(20, 0, 0), sp=(38, 0, 0), hd=(16, 0, 0), fl=(0.12, -0.14, 0.09, 0, 6), fr=(-0.12, 0.14, 0.12, 24, -8), lh=(-0.05, -0.17, 0.17), rh=(0.05, -0.17, 0.17), lw=0.9, rw=0.9, lb=20, rb=20, lc=0.45, rc=0.45)

    def cower(t):
        u = t / 3
        sh = sin(t * 7) * (0.6 + 0.4 * sin(u))
        peek = hold(u, 0.55, 0.62, 0.74, 0.8)
        return plus(low, hp=(0.003 * sh, 0, 0.003 * sin(t * 9) + 0.02 * peek), sp=(0.8 * sh - 6 * peek, 0, 0.6 * sh), hd=(0.8 * sh - 26 * peek, 0, 14 * peek), lh=(0.004 * sh, -0.02 * peek, 0.004 * sh - 0.04 * peek), rh=(0.004 * sh, -0.02 * peek, 0.004 * sh))
    out["cower"] = (3, cower, 0.3)

    # ---- lying in bed, on the back; the ground is the mattress
    bed = pose(hp=(0, 0.02, -0.80), hr=(-90, 0, 0), sp=(3, 0, 0), hd=(9, 0, 0), fl=(0.10, -0.80, 0.17, -78, 8), fr=(-0.10, -0.78, 0.17, -78, -8), lh=(-0.12, -0.33, 0.13), rh=(0.13, -0.28, 0.14), lw=0.6, rw=0.6, lc=0.3, rc=0.3)

    def sleep(t):
        b = sin(t / 5)
        return plus(bed, sp=(1.6 * b, 0, 0), lh=(0, 0, 0.012 * b), rh=(0, 0, 0.012 * b), hd=(-1.0 * b, 0, 9))
    out["sleep"] = (5, sleep, 0)

    # ---- with their hands full: taken from the hips up, over a walk or a stand
    sway = lambda t: sin(t / 2)
    out["carry_shoulder"] = (2, lambda t: plus(pose(rh=(0.03, -0.09, 0.14), rw=0.9, rb=20, rc=0.7, sp=(3, -7, 0), hd=(0, 8, 9), lh=(0.12, -0.05, -0.46)), lh=(0.01 * sway(t), 0.05 * sway(t), 0), sp=(0, 1.5 * sway(t), 0)), 0.4)
    out["carry_arms"] = (2, lambda t: plus(pose(lh=(-0.06, -0.33, -0.27), rh=(0.06, -0.33, -0.27), lw=0.35, rw=0.35, lb=-24, rb=-24, lc=0.5, rc=0.5, sp=(-8, 0, 0), hd=(5, 0, 0)), lh=(0, 0, 0.006 * sway(t)), rh=(0, 0, 0.006 * sway(t)), sp=(0, 1.2 * sway(t), 0)), 0.4)
    out["carry_pack"] = (2, lambda t: plus(pose(lh=(-0.035, -0.17, -0.12), rh=(0.035, -0.17, -0.12), lw=0.35, rw=0.35, lc=1.0, rc=1.0, sp=(17, 0, 0), hd=(-8, 0, 0)), sp=(1 * sway(t), 1.5 * sway(t), 0)), 0.4)
    out["carry_side"] = (2, lambda t: plus(pose(rh=(-0.12, -0.02, -0.50), rc=1.0, rb=6, td=(0, 0, 1), lh=(0.24, -0.02, -0.42), lw=0.6, sp=(1, 7, 0), hd=(0, -5, 0)), sp=(0, 1.6 * sway(t), 0), lh=(0.02 * sway(t), 0, 0)), 0.4)
    out["carry_front"] = (2, lambda t: plus(pose(rh=(0.0, -0.30, -0.22), rc=1.0, rb=0, rw=0.2, td=(0, 0, 1), sp=(1, 0, 3)), rh=(0, 0, 0.008 * sway(t)), lh=(0, 0.04 * sway(t), 0)), 0.4)
    out["carry_stick"] = (1, lambda t: plus(pose(rh=(-0.13, -0.24, -0.24), rc=1.0, rb=0, rw=0.4, td=(-0.05, -0.12, 1)), rh=(0, 0.10 * cos(t), 0.035 * max(0, sin(t))), td=(0, 0.22 * cos(t), 0), lh=(0, -0.12 * cos(t), 0.015), sp=(5, 0, 5 * cos(t))), 0.4)
    return out


# -------------------------------------------------------------------- export

def track_of(name):
    """Every frame of a clip, cloth and hair moved along. For a worker process."""
    secs, fn, wind = clips()[name]
    n = round(secs * FPS) + 1
    track = [solve(fn(f % (n - 1) / FPS)) for f in range(n)]
    if name == "sleep":
        track = [dict(D) for D in track]
    kit.bake_chains(track, True, wind)
    for D in track:
        for b in ("beard_1", "beard_2", "hair_1", "hair_2"):
            D.setdefault(b, D["head"])
    return name, [{k: tuple(tuple(r) for r in m) for k, m in D.items()} for D in track]


def export(path, objects, animated):
    bpy.ops.object.select_all(action="DESELECT")
    for ob in objects:
        ob.select_set(True)
    bpy.context.view_layer.objects.active = objects[0]
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_yup=True, export_animations=animated, export_animation_mode="ACTIONS",
                              export_force_sampling=True, export_rest_position_armature=True, export_skins=True, export_influence_nb=4, export_def_bones=False,
                              export_vertex_color="ACTIVE", export_texcoords=False, export_morph=False)


def to_mesh(name, m, light, rig, mat):
    verts = [tuple(m.v[i]) for f in m.f for i in f[:3]]
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], [(i, i + 1, i + 2) for i in range(0, len(verts), 3)])
    layer = me.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
    for i, (f, k) in enumerate(zip(m.f, light)):
        for c in range(3):
            layer.data[i * 3 + c].color = (k, k, k, (f[3] + 0.4) / 255.0)   # the loader rounds down
    me.color_attributes.active_color = layer
    me.materials.append(mat)
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    if rig:
        groups = {n: ob.vertex_groups.new(name=n) for n in kit.BONES}
        for vi, src in enumerate(i for f in m.f for i in f[:3]):
            w = sorted(m.w[src].items(), key=lambda x: -x[1])[:4]
            total = sum(x for _, x in w)
            for n, x in w:
                groups[n].add([vi], x / total, "REPLACE")
        ob.parent = rig
        ob.modifiers.new("Armature", "ARMATURE").object = rig
    return ob


README = """# People

Villagers, townsfolk and the settlers of the camp: the pieces they are put
together from and the clips they move by. Generated by
`tools/gen_people_assets.py`; change the script and run it again instead of
editing the files:

```
blender -b --factory-startup --python-exit-code 1 -P tools/gen_people_assets.py
```

- Metres, Y up, origin on the ground between the feet, looking along +Z.
- `legs_`, `body_`, `over_`, `arms_`, `face_`, `hair_`, `beard_`, `hat_`:
  skinned to one skeleton of %d bones, the mage's without staff and hat, with
  `fingers.L`, `fingers.R` and `tool`. The game (src/render/person_render.c)
  chooses the pieces, dyes them and joins them.
- `tool_`: still, the grip at the origin, the shaft along +Y, the edge
  towards +Z. Held by the bone `tool`.
- Vertex colours: alpha says what a surface is made of (FigureStuff in
  src/render/figure_paint.h), red, green and blue are the light on it.
- `clips.glb`: the skeleton and every clip, all of them loops. `walk` matches
  1.2 m/s and `run` 6 m/s, as the mage's do. `carry_` clips are meant from the
  hips up. In `sleep` the ground is the mattress.

| Piece | Triangles |
| --- | --- |
%s
| Clip | Seconds |
| --- | --- |
%s"""


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    names = list(clips())
    tracks = {}
    if "pieces" not in args:   # before Blender starts threads of its own
        with multiprocessing.get_context("fork").Pool() as pool:
            for name, track in pool.imap_unordered(track_of, names):
                tracks[name] = [{k: Matrix(m) for k, m in D.items()} for D in track]
                low_z = min((D[b] @ REST[b][i]).z for D in tracks[name] for b in ("foot.L", "foot.R", "hand.L", "hand.R", "head") for i in (0, 1))
                print("CLIP %-14s %3d frames, lowest point %.3f" % (name, len(track), low_z))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps, scene.render.fps_base = FPS, 1.0
    os.makedirs(OUT, exist_ok=True)
    mat = kit.make_material(False)
    rig = kit.make_rig("person")
    rows = []
    if "clips" not in args:
        made = dict(pieces())
        shade = {"body_dress": ("body_dress", "legs_dress", "arms_sleeve_w", "face_woman"), "body_robe": ("body_robe", "arms_wide", "face_man")}
        plain = ("body_tunic", "legs_hose", "arms_sleeve", "face_man")
        for name, m in made.items():
            wearer = shade["body_dress"] if name in ("legs_dress", "over_apron_w", "over_shawl", "arms_sleeve_w", "arms_rolled_w", "face_woman", "face_matron") else shade.get(name, plain)
            kind = name.split("_")[0]
            light = bake(m, [made[o] for o in wearer if o.split("_")[0] != kind])
            ob = to_mesh(name, m, light, rig, mat)
            export(os.path.join(OUT, name + ".glb"), [rig, ob], False)
            bpy.data.objects.remove(ob)
            rows.append("| `%s` | %d |\n" % (name, len(m.f)))
        for name, m in tools():
            ob = to_mesh(name, m, bake(m, []), None, mat)
            export(os.path.join(OUT, name + ".glb"), [ob], False)
            bpy.data.objects.remove(ob)
            rows.append("| `%s` | %d |\n" % (name, len(m.f)))
    if tracks:
        for name in names:
            kit.make_clip(rig, name, tracks[name])
        m = Body(1)
        m.box((0, 0, 1), (0.1, 0.1, 0.1), "hips", S["PLAIN"])
        ob = to_mesh("clips", m, [1.0] * len(m.f), rig, mat)
        export(os.path.join(OUT, "clips.glb"), [rig, ob], True)
    if not args:
        with open(os.path.join(OUT, "README.md"), "w", newline="\n") as f:
            f.write(README % (len(kit.BONES), "".join(rows), "".join("| `%s` | %.1f |\n" % (n, c[0]) for n, c in clips().items())))
    print("PEOPLE %d pieces, %d clips, %d bones" % (len(rows), len(tracks), len(kit.BONES)))


if __name__ == "__main__":
    main()
