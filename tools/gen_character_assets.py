"""Generates the player mage in assets/character: one .glb per age stage.

    blender -b --factory-startup --python-exit-code 1 -P tools/gen_character_assets.py

Optional arguments after "--": stage ages to build, e.g. "-- 16 72".

Every stage has the same skeleton, the same vertices in the same order and the
same clips with the same length. Only positions, colors and poses differ, so the
game can blend between two stages. To keep that true, the age may change numbers
(sizes, colors, angles) but never the number or order of faces or random calls.

Blender space here: metres, Z up, the mage looks along -Y, so his right hand is
at -X. In the .glb that becomes Y up, looking along +Z.
"""
import bpy
import math
import os
import random
import sys
from mathutils import Matrix, Quaternion, Vector
from mathutils.bvhtree import BVHTree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "character")
STAGES = (16, 22, 30, 40, 50, 60, 72, 90)
FPS = 30  # Raylib resamples to 60

# Palette, 0-255 display values, same family as gen_forest_assets.py
ROBE_NEW, ROBE_OLD = (70, 42, 88), (78, 70, 80)
HAT_NEW, HAT_OLD = (50, 33, 64), (62, 55, 64)
TRIM_NEW, TRIM_OLD = (150, 112, 54), (104, 92, 70)
LINING = (40, 28, 44)
PATCH = (104, 78, 54)
PATCH_B = (76, 84, 58)
MUD = (62, 50, 38)
MOSS = (78, 94, 44)
TROUSER = (66, 58, 54)
LEATHER = (96, 64, 40)
LEATHER_DARK = (62, 44, 32)
ROPE = (158, 130, 84)
SKIN_NEW, SKIN_OLD = (224, 174, 140), (190, 170, 152)
HAIR_NEW, HAIR_GREY, HAIR_WHITE = (84, 52, 32), (150, 146, 142), (224, 222, 212)
BONE = (206, 196, 166)
WOOD = (110, 78, 50)
GLOW = (120, 255, 140)
GLOW_DIM = (44, 84, 56)
EYE = (30, 24, 28)


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def clamp(x, a=0.0, b=1.0):
    return max(a, min(b, x))


def curve(age, *pts):
    """Piecewise linear value over age."""
    if age <= pts[0][0]:
        return pts[0][1]
    for (a, x), (b, y) in zip(pts, pts[1:]):
        if age <= b:
            return x + (y - x) * (age - a) / (b - a)
    return pts[-1][1]


class Look:
    """Everything the age changes."""

    def __init__(self, age):
        c = lambda *p: curve(age, *p)
        self.age = age
        self.stoop = c((36, 0), (50, 0.3), (60, 0.5), (72, 0.75), (90, 1))
        self.wear = c((16, 0), (30, 0.12), (40, 0.28), (60, 0.62), (90, 1))
        self.build = c((16, 0.88), (24, 1), (45, 1.05), (72, 0.95), (90, 0.86))
        self.gaunt = c((16, 0), (40, 0.15), (60, 0.5), (90, 1))
        self.hair_len = c((16, 0.13), (30, 0.2), (50, 0.3), (72, 0.36), (90, 0.38))
        self.beard = c((16, 0), (20, 0), (22, 0.035), (30, 0.1), (40, 0.17), (50, 0.26), (60, 0.35), (72, 0.46), (90, 0.58))
        self.brow = c((16, 0.35), (40, 0.6), (90, 1.25))
        self.nose = c((16, 0.8), (40, 1), (90, 1.45))
        self.sag = c((16, 0), (30, 0.15), (60, 0.6), (90, 1))
        self.magic = c((16, 0), (90, 1))
        self.tomb = c((22, 0), (30, 1))      # grimoire on the belt
        self.charms = c((30, 0), (40, 1))    # bone charms
        self.moss = c((50, 0), (90, 1))
        self.white = c((56, 0), (74, 1))

    def hair(self, k):
        """Each strand (k in 0..1) greys at its own age, then all turn white."""
        grey = clamp((self.age - (33 + 22 * k)) / 8)
        return mix(mix(HAIR_NEW, HAIR_GREY, grey), HAIR_WHITE, self.white)


# ------------------------------------------------------------------ skeleton

# name: (parent, head, tail). S is +1 for the left side (+X), -1 for the right.
BONES = {
    "root": (None, (0, 0, 0), (0, 0, 0.2)),
    "hips": ("root", (0, 0.01, 0.93), (0, 0.01, 1.06)),
    "spine": ("hips", (0, 0.01, 1.06), (0, 0.01, 1.22)),
    "chest": ("spine", (0, 0.01, 1.22), (0, 0.015, 1.46)),
    "neck": ("chest", (0, 0.015, 1.46), (0, 0.0, 1.54)),
    "head": ("neck", (0, 0.0, 1.54), (0, 0.0, 1.78)),
}
for side, s in (("L", 1), ("R", -1)):
    BONES["upperarm." + side] = ("chest", (s * 0.185, 0.015, 1.41), (s * 0.335, 0.03, 1.19))
    BONES["forearm." + side] = ("upperarm." + side, (s * 0.335, 0.03, 1.19), (s * 0.465, -0.03, 0.99))
    BONES["hand." + side] = ("forearm." + side, (s * 0.465, -0.03, 0.99), (s * 0.515, -0.053, 0.913))
    BONES["thigh." + side] = ("hips", (s * 0.095, 0.0, 0.91), (s * 0.1, -0.012, 0.5))
    BONES["shin." + side] = ("thigh." + side, (s * 0.1, -0.012, 0.5), (s * 0.1, 0.01, 0.09))
    BONES["foot." + side] = ("shin." + side, (s * 0.1, 0.01, 0.09), (s * 0.1, -0.13, 0.03))

GRIP = Vector((-0.515, -0.053, 0.913))          # middle of the right fist
STAFF_BASE = Vector((GRIP.x, GRIP.y, 0.0))
STAFF_TIP = 1.9                                  # centre of the crystal along the staff
BONES["staff"] = ("root", tuple(STAFF_BASE), tuple(STAFF_BASE + Vector((0, 0, 1.7))))
BONES["staff_tip"] = ("staff", tuple(STAFF_BASE + Vector((0, 0, STAFF_TIP))), tuple(STAFF_BASE + Vector((0, 0, 2.02))))


def around(deg, rx, ry, z, y0=0.0):
    """Point on an ellipse; 0 degrees is the front, 90 is the mage's left."""
    a = math.radians(deg)
    return Vector((math.sin(a) * rx, y0 - math.cos(a) * ry, z))


def skirt_radius(z):
    return (curve(z, (0.1, 0.35), (0.45, 0.29), (0.6, 0.265), (0.85, 0.2), (1.02, 0.165)),
            curve(z, (0.1, 0.34), (0.45, 0.285), (0.6, 0.262), (0.85, 0.18), (1.02, 0.135)))


# Cloth and hair, moved by the simulation in bake_chains()
CHAINS = {}


def add_chain(name, parent, pts, k, damp, wind, legs=False):
    names = ["%s_%d" % (name, i + 1) for i in range(len(pts) - 1)]
    for i, n in enumerate(names):
        BONES[n] = (parent if i == 0 else names[i - 1], tuple(pts[i]), tuple(pts[i + 1]))
    CHAINS[name] = dict(parent=parent, bones=names, pts=[Vector(p) for p in pts], k=k, damp=damp, wind=wind, legs=legs)


SKIRT_N = 8
for i in range(SKIRT_N):
    deg = 22.5 + 45 * i
    add_chain("skirt%d" % i, "hips", [around(deg, *skirt_radius(z), z, 0.01) for z in (1.0, 0.58, 0.12)], 70, 6, 1.6, True)
add_chain("hat", "head", [(0, 0.03, 1.86), (0, 0.07, 2.03), (0, 0.15, 2.22)], 260, 7, 1.2)
add_chain("beard", "head", [(0, -0.12, 1.57), (0, -0.145, 1.38), (0, -0.15, 1.16)], 90, 7, 1.0)
add_chain("hair", "head", [(0, 0.11, 1.62), (0, 0.135, 1.43), (0, 0.15, 1.2)], 150, 9, 1.0)
add_chain("sleeveL", "forearm.L", [(0.43, 0.0, 1.03), (0.43, 0.04, 0.86)], 40, 4, 1.0)
add_chain("sleeveR", "forearm.R", [(-0.43, 0.0, 1.03), (-0.43, 0.04, 0.86)], 40, 4, 1.0)


# ------------------------------------------------------------------ geometry

class Body:
    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.v, self.w = [], []
        self.f = []  # (a, b, c, color, glow, lift)

    def u(self, a, b):
        return self.rng.uniform(a, b)

    def vert(self, p, w):
        if isinstance(w, str):
            w = {w: 1.0}
        self.v.append(Vector(p))
        self.w.append({k: x for k, x in w.items() if x > 0.004})
        return len(self.v) - 1

    def tri(self, a, b, c, col, glow=0.0, lift=0.0):
        self.f.append((a, b, c, col, glow, lift))

    def quad(self, a, b, c, d, col, glow=0.0, lift=0.0):
        if self.rng.random() < 0.5:
            self.tri(a, b, c, col, glow, lift)
            self.tri(a, c, d, col, glow, lift)
        else:
            self.tri(a, b, d, col, glow, lift)
            self.tri(b, c, d, col, glow, lift)

    def skin(self, rings, col, closed=True, flip=False, **kw):
        """Joins rings of vertex ids. Counter-clockwise rings along the travel
        direction face outwards. col may be a function (ring, side) -> color."""
        for i, (a, b) in enumerate(zip(rings, rings[1:])):
            n = len(a)
            for k in range(n if closed else n - 1):
                j = (k + 1) % n
                c = col(i, k) if callable(col) else col
                if flip:
                    self.quad(a[j], a[k], b[k], b[j], c, **kw)
                else:
                    self.quad(a[k], a[j], b[j], b[k], c, **kw)

    def cap(self, ring, p, w, col, flip=False, **kw):
        c = self.vert(p, w)
        n = len(ring)
        for k in range(n):
            a, b = ring[k], ring[(k + 1) % n]
            self.tri(*((b, a, c) if flip else (a, b, c)), col(0, k) if callable(col) else col, **kw)

    def tube(self, pts, radii, sides, w, col, ref=(0, 1, 0), jitter=0.0, ends=True, phase=0.0, **kw):
        """Tube along pts. A radius is a number or (along ref, across)."""
        pts = [Vector(p) for p in pts]
        rings = []
        for i, p in enumerate(pts):
            t = (pts[min(i + 1, len(pts) - 1)] - pts[max(i - 1, 0)]).normalized()
            u = Vector(ref)
            u = (u - t * u.dot(t)).normalized()
            x = t.cross(u)
            r = radii[i] if isinstance(radii[i], tuple) else (radii[i], radii[i])
            ww = w[i] if isinstance(w, (list, tuple)) else w
            ring = []
            for k in range(sides):
                a = phase + math.tau * k / sides
                j = 1 + self.u(-jitter, jitter)
                ring.append(self.vert(p + (u * math.cos(a) * r[0] + x * math.sin(a) * r[1]) * j, ww))
            rings.append(ring)
        self.skin(rings, col, **kw)
        if ends:
            self.cap(rings[0], pts[0], w[0] if isinstance(w, (list, tuple)) else w, col, flip=True, **kw)
            self.cap(rings[-1], pts[-1], w[-1] if isinstance(w, (list, tuple)) else w, col, **kw)
        return rings

    def box(self, c, size, w, col, rot=(0, 0, 0), taper=1.0, **kw):
        from mathutils import Euler
        m = Euler([math.radians(a) for a in rot]).to_matrix()
        c, (x, y, z) = Vector(c), (s / 2 for s in size)
        lo = [self.vert(c + m @ Vector(p), w) for p in ((-x, -y, -z), (x, -y, -z), (x, y, -z), (-x, y, -z))]
        hi = [self.vert(c + m @ Vector((p[0] * taper, p[1] * taper, z)), w) for p in ((-x, -y), (x, -y), (x, y), (-x, y))]
        self.skin([lo, hi], col, **kw)
        self.quad(lo[3], lo[2], lo[1], lo[0], col, **kw)
        self.quad(*hi, col, **kw)


def skirt_weights(deg, z):
    if z > 0.97:
        return {"hips": 1.0}
    x = clamp((deg - 22.5) / 45, 0, SKIRT_N - 1)
    i = min(int(x), SKIRT_N - 2)
    f = x - i
    low = clamp((0.68 - z) / 0.2)
    hip = clamp((z - 0.78) / 0.19)
    out = {"hips": hip}
    for c, cw in ((i, 1 - f), (i + 1, f)):
        out["skirt%d_1" % c] = (1 - hip) * (1 - low) * cw
        out["skirt%d_2" % c] = (1 - hip) * low * cw
    return out


def torso_weights(z):
    a = clamp((z - 1.0) / 0.1)
    b = clamp((z - 1.16) / 0.12)
    return {"hips": 1 - a, "spine": a * (1 - b), "chest": a * b}


def over_mantle(z):
    """How far front and back hair must stand out to lie on the mantle."""
    return curve(z, (1.1, 0.185), (1.26, 0.225), (1.35, 0.2), (1.43, 0.168), (1.5, 0.1), (1.53, 0.0))


def build_legs(m, L):
    for side, s in (("L", 1), ("R", -1)):
        th, sh, ft = "thigh." + side, "shin." + side, "foot." + side
        x = s * 0.1
        m.tube([(x, 0.0, 0.25), (x, -0.012, 0.5), (s * 0.09, 0.0, 0.95)],
               [0.062, 0.068 + 0.006 * L.gaunt, 0.092 * L.build], 5,
               [sh, {th: 0.5, sh: 0.5}, {th: 0.5, "hips": 0.5}], TROUSER, jitter=0.05, ends=False)
        # boots: shaft with a folded cuff, then a foot with a turned-up toe
        leather = mix(LEATHER, MUD, 0.5 * L.wear)
        m.tube([(x, 0.012, 0.06), (x, 0.0, 0.28), (x, 0.0, 0.36)],
               [0.06, 0.08, 0.096], 5, [{ft: 0.6, sh: 0.4}, sh, sh],
               lambda i, k: LEATHER_DARK if i > 0 else leather, jitter=0.04, ends=False)
        m.tube([(x, 0.075, 0.045), (x, -0.03, 0.05), (x + s * 0.01, -0.2, 0.05)],
               [(0.045, 0.045), (0.056, 0.06), (0.022, 0.034)], 4, ft,
               lambda i, k: leather, ref=(0, 0, 1), phase=math.pi / 4)


def build_skirt(m, L):
    robe = mix(ROBE_NEW, ROBE_OLD, L.wear)
    trim = mix(TRIM_NEW, TRIM_OLD, L.wear)
    cols = 11
    zs = (1.03, 0.82, 0.52, 0.22, 0.11)
    degs = [13 + 334 * k / (cols - 1) for k in range(cols)]
    tat = [m.u(0, 1) for _ in range(cols)]
    fade = [[m.u(0, 1) for _ in range(cols)] for _ in zs]
    patch = {(2, 2): PATCH, (6, 1): PATCH_B, (8, 2): PATCH, (4, 2): PATCH_B}
    patch_age = {(2, 2): 0.25, (6, 1): 0.5, (8, 2): 0.7, (4, 2): 0.9}
    outer, inner = [], []
    for i, z in enumerate(zs):
        ro, ri = [], []
        for k, deg in enumerate(degs):
            zz = z
            if i >= 3:  # the hem frays and lifts with wear
                zz += L.wear * (0.2 * tat[k] ** 2 + 0.14 * (k % 2)) * (1.0 if i > 3 else 0.5)
            rx, ry = skirt_radius(zz)
            fold = 1 + (0.07 if k % 2 else -0.02) * clamp((1.03 - z) / 0.4)
            sc = (0.94 + 0.06 * L.build) * fold
            w = skirt_weights(deg, zz)
            ro.append(m.vert(around(deg, rx * sc, ry * sc, zz, 0.01), w))
            ri.append(m.vert(around(deg, rx * sc - 0.014, ry * sc - 0.014, zz + 0.002, 0.01), w))
        outer.append(ro)
        inner.append(ri)

    def col(i, k):
        c = mix(robe, (0, 0, 0), 0.12 * (k % 2))
        c = mix(c, ROBE_OLD, 0.5 * L.wear * fade[i][k])
        if i == 3:
            c = mix(trim, robe, 0.75 * L.wear * fade[i][k])
        if (k, i) in patch and L.wear > patch_age[(k, i)]:
            c = patch[(k, i)]
        dirt = clamp((i - 1) / 2) * (0.2 + 0.55 * L.wear)
        c = mix(c, MUD, dirt * (0.5 + 0.5 * fade[i][k]))
        return mix(c, MOSS, 0.7 * L.moss * clamp((i - 1) / 2) * (fade[i][k] > 0.55))

    # rings run top to bottom, so the outside is the flipped side
    m.skin(outer, col, closed=False, flip=True)
    m.skin(inner, LINING, closed=False)
    for k in range(cols - 1):
        m.quad(outer[-1][k], inner[-1][k], inner[-1][k + 1], outer[-1][k + 1], LINING)
    for a, b, o2, i2 in zip(outer, inner, outer[1:], inner[1:]):  # front edges
        m.quad(a[0], o2[0], i2[0], b[0], trim)
        m.quad(b[-1], i2[-1], o2[-1], a[-1], trim)


def build_torso(m, L):
    robe = mix(ROBE_NEW, ROBE_OLD, L.wear)
    b = L.build
    rows = ((1.0, 0.172, 0.142), (1.09, 0.168 * b, 0.137 * b), (1.24, 0.182 * b, 0.137 * b), (1.35, 0.195 * b, 0.138 * b), (1.49, 0.08, 0.08))
    rings = [[m.vert(around(45 * k + 22.5, rx, ry, z, 0.01), torso_weights(z)) for k in range(8)] for z, rx, ry in rows]
    tone = [m.u(0, 0.2) for _ in range(60)]
    m.skin(rings, lambda i, k: mix(mix(LEATHER, TRIM_OLD, 0.3) if k == 7 and i < 2 else robe, (0, 0, 0), tone[i * 8 + k]))
    # rope belt with a knot, a pouch, then trophies that come with age
    belt = [[m.vert(around(45 * k + 22.5, 0.168 + r, 0.138 + r, z, 0.01), "hips") for k in range(8)] for z, r in ((1.015, 0.014), (1.045, 0.034), (1.075, 0.014))]
    m.skin(belt, lambda i, k: mix(ROPE, (0, 0, 0), 0.18 * ((i + k) % 2)))
    m.box((0.02, -0.15, 1.045), (0.05, 0.035, 0.055), "hips", ROPE, rot=(0, 20, 0))
    for dx, ln in ((0.005, 0.2), (0.035, 0.15)):
        m.tube([(dx, -0.16, 1.03), (dx + 0.01, -0.185, 1.03 - ln)], [0.011, 0.016], 3, {"hips": 0.5, "skirt0_1": 0.25, "skirt7_1": 0.25}, ROPE)
    m.box((0.165, -0.07, 0.975), (0.085, 0.06, 0.1), {"hips": 0.6, "skirt1_1": 0.4}, LEATHER, rot=(0, 0, 60), taper=0.8)
    t = max(L.tomb, 0.01)  # grimoire on the right hip, towards the back
    c = around(245, 0.215, 0.19, 0.95)
    m.box(c, (0.15 * t, 0.05 * t, 0.2 * t), {"hips": 0.6, "skirt5_1": 0.4}, mix(LEATHER_DARK, (70, 26, 30), 0.5), rot=(0, 8, 245))
    m.box(c, (0.135 * t, 0.034 * t, 0.207 * t), {"hips": 0.6, "skirt5_1": 0.4}, BONE, rot=(0, 8, 245))
    t = max(L.charms, 0.01)
    for i, deg in enumerate((118, 134, 150)):
        p = around(deg, 0.205, 0.17, 1.0)
        ln = (0.12, 0.16, 0.1)[i] * t
        w = {"hips": 0.5, "skirt%d_1" % (2 if i < 2 else 3): 0.5}
        m.tube([p, p - Vector((0, 0, ln))], [0.007 * t] * 2, 3, w, ROPE, ends=False)
        if i == 1:  # raven skull
            q = p - Vector((0, 0, ln + 0.03 * t))
            m.box(q, (0.05 * t, 0.05 * t, 0.05 * t), w, BONE, rot=(0, 0, deg))
            m.tube([q, q + Vector((math.sin(math.radians(deg)) * 0.03, -math.cos(math.radians(deg)) * 0.03, -0.075)) * t],
                   [0.02 * t, 0.002 * t], 3, w, BONE, ends=False)
        else:
            m.tube([p - Vector((0.02 * t, 0, ln)), p - Vector((-0.02 * t, 0, ln + 0.05 * t))], [0.013 * t, 0.009 * t], 3, w, BONE)


def build_mantle(m, L):
    robe = mix(mix(ROBE_NEW, ROBE_OLD, L.wear), (20, 10, 26), 0.35)
    trim = mix(TRIM_NEW, TRIM_OLD, L.wear)
    b = 0.5 + 0.5 * L.build
    n = 10
    rows = ((1.505, 0.1, 0.095), (1.43, 0.222 * b, 0.162), (1.31, 0.285 * b, 0.208), (1.265, 0.295 * b, 0.216))
    tat = [m.u(0, 1) for _ in range(n)]
    tone = [m.u(0, 1) for _ in range(6 * n)]
    outer, inner = [], []
    for i, (z, rx, ry) in enumerate(rows):
        ro, ri = [], []
        for k in range(n):
            deg = 360 * (k + 0.5) / n
            zz = z
            if i >= 2:
                zz -= (0.05 if k % 2 else 0.0) + 0.04 * (math.cos(math.radians(deg)) < -0.5)
                zz += L.wear * 0.07 * tat[k]
            arm = clamp((abs(math.sin(math.radians(deg))) - 0.6) / 0.4) * clamp(i / 2) * 0.55
            w = {"chest": 1 - arm, ("upperarm.L" if deg < 180 else "upperarm.R"): arm}
            fold = 1 + (0.03 if k % 2 else -0.03) * (i > 1)
            ro.append(m.vert(around(deg, rx * fold, ry * fold, zz, 0.01), w))
            ri.append(m.vert(around(deg, rx * fold - 0.012, ry * fold - 0.012, zz, 0.01), w))
        outer.append(ro)
        inner.append(ri)

    def col(i, k):
        c = mix(robe, ROBE_OLD, 0.45 * L.wear * tone[i * n + k])
        if i == 2:
            c = mix(trim, robe, 0.6 * L.wear * tone[i * n + k])
        return mix(c, MOSS, 0.75 * L.moss * (i <= 1) * (tone[i * n + k] > 0.45))

    m.skin(outer, col, flip=True)
    m.skin(inner[1:], LINING)
    for k in range(n):
        j = (k + 1) % n
        m.quad(outer[-1][k], inner[-1][k], inner[-1][j], outer[-1][j], LINING)
    # clasp, and a rune on the back that brightens with the years
    g = mix(GLOW_DIM, GLOW, clamp(0.25 + L.magic))
    m.box((0, -0.135, 1.455), (0.05, 0.03, 0.05), "chest", g, rot=(20, 45, 0), glow=1.0)
    strips = [((0, z0), (0, z1)) for z0, z1 in ((0.94, 0.82), (0.82, 0.67), (0.67, 0.52), (0.52, 0.45))]
    strips += [((0, 0.92), (0.085, 0.83)), ((0, 0.81), (0.085, 0.72)), ((0, 0.62), (-0.08, 0.7)), ((0, 0.52), (-0.08, 0.6))]
    wd = 0.011 + 0.007 * L.magic
    for (x0, z0), (x1, z1) in strips:
        d = Vector((x1 - x0, z1 - z0)).normalized()
        px, pz = -d.y * wd, d.x * wd
        pts, wts = [], []
        for x, z in ((x0 + px, z0 + pz), (x1 + px, z1 + pz), (x1 - px, z1 - pz), (x0 - px, z0 - pz)):
            rx, ry = skirt_radius(z)
            deg = 180 - math.degrees(math.asin(x / (rx * 1.08)))
            pts.append(around(deg, rx * 1.09 + 0.004, ry * 1.09 + 0.004, z, 0.01))
            wts.append(skirt_weights(deg, z))
        ids = [m.vert(p, w) for p, w in zip(pts, wts)]
        m.tri(ids[0], ids[1], ids[2], g, glow=1.0)
        m.tri(ids[0], ids[2], ids[3], g, glow=1.0)


def build_arms(m, L):
    robe = mix(ROBE_NEW, ROBE_OLD, L.wear)
    trim = mix(TRIM_NEW, TRIM_OLD, L.wear)
    skin = mix(SKIN_NEW, SKIN_OLD, L.gaunt)
    for side, s in (("L", 1), ("R", -1)):
        ua, fa, ha, sl = "upperarm." + side, "forearm." + side, "hand." + side, "sleeve%s_1" % side
        A, E, W, H = (Vector(p) for p in (BONES[ua][1], BONES[fa][1], BONES[ha][1], BONES[ha][2]))
        d = (W - E).normalized()
        b = L.build
        pts = [A + Vector((-s * 0.05, 0, 0.0)), A.lerp(E, 0.3), E, W - d * 0.035, W + d * 0.0]
        rad = [0.078 * b, 0.082 * b, 0.07 * b, 0.1, 0.11]
        wts = [{"chest": 0.6, ua: 0.4}, ua, {ua: 0.5, fa: 0.5}, fa, fa]
        down = Vector((0, 0, -1))
        down = (down - d * down.dot(d)).normalized()
        side_v = d.cross(down)
        rings, n = [], 6
        for i, (p, r, w) in enumerate(zip(pts, rad, wts)):
            t = d if i > 2 else (E - A).normalized()
            u = (down - t * down.dot(t)).normalized()
            x = t.cross(u)
            ring = []
            for k in range(n):
                a = math.tau * k / n
                hang = max(0.0, math.cos(a)) * (0.0, 0, 0, 0.12, 0.15)[i]
                q = p + (u * math.cos(a) + x * math.sin(a)) * r * (1 + m.u(-0.03, 0.03)) + down * hang
                if i == 4:
                    q -= d * 0.05 * L.wear * m.u(0, 1) * (k % 2)
                f = clamp(hang / 0.12) * 0.85
                ring.append(m.vert(q, {fa: 1 - f, sl: f} if i > 2 else w))
            rings.append(ring)
        elbow_patch = L.wear > 0.45
        m.skin(rings, lambda i, k: trim if i == 3 else (PATCH if elbow_patch and i == 2 and k in (2, 3) else mix(robe, (0, 0, 0), 0.1 * (k % 2))))
        throat = [m.vert(E.lerp(W, 0.6) + (down * math.cos(math.tau * k / n) + side_v * math.sin(math.tau * k / n)) * 0.05, fa) for k in range(n)]
        m.skin([rings[-1], throat], LINING)
        m.cap(throat, E.lerp(W, 0.55), fa, LINING)
        # forearm, then a hand: the right one is a fist around the staff
        thin = 1 - 0.22 * L.gaunt
        m.tube([E.lerp(W, 0.5), W], [0.036 * thin, 0.03 * thin], 4, fa, skin, ends=False)
        if side == "R":
            m.tube([W - d * 0.01, W + d * 0.05, W + d * 0.125], [0.03, (0.052, 0.046), (0.036, 0.034)], 5, ha, skin, ref=(0, 0, 1), jitter=0.05)
        else:
            ln = 1 + 0.25 * L.gaunt
            m.tube([W - d * 0.01, W + d * 0.045, W + d * 0.1], [(0.026, 0.028), (0.044, 0.026), (0.04, 0.02)], 4, ha, skin, ref=(0, 1, 0), phase=math.pi / 4)
            for y in (-0.014, 0.014):  # two blocky fingers and a thumb
                root = W + d * 0.09 + Vector((0, y, 0))
                m.tube([root, root + d * 0.075 * ln + Vector((-0.02, 0, 0))], [0.017, 0.008], 3, ha, skin)
            m.tube([W + d * 0.03 + Vector((0, -0.03, 0)), W + d * 0.085 + Vector((-0.02, -0.065, 0))], [0.017, 0.009], 3, ha, skin)


def build_head(m, L):
    skin = mix(SKIN_NEW, SKIN_OLD, L.gaunt)
    g = L.gaunt
    kw = dict(lift=0.45)
    m.tube([(0, 0.012, 1.45), (0, 0.004, 1.57)], [0.055, 0.052], 5, ["chest", "head"], skin, ends=False)
    rows = (  # z, half width, front, back
        (1.532, 0.046, 0.104, 0.035), (1.605, 0.096 - 0.016 * g, 0.122, 0.1), (1.69, 0.108, 0.124, 0.13), (1.8, 0.07, 0.08, 0.09))
    rings = []
    for z, wd, fr, bk in rows:
        ring = []
        for k in range(8):
            a = math.radians(45 * k + 22.5)
            c = math.cos(a)
            ring.append(m.vert((math.sin(a) * wd, -c * (fr if c > 0 else bk), z), "head"))
        rings.append(ring)
    cheek = mix(skin, (150, 90, 80) if g < 0.3 else (120, 96, 92), 0.25 + 0.2 * g)
    stubble = mix(skin, L.hair(0.3), 0.35 * clamp((L.age - 17) / 6))
    m.skin(rings, lambda i, k: (stubble if i == 0 and k not in (3, 4) else cheek if i == 1 and k in (0, 6) else skin), **kw)
    m.cap(rings[0], (0, -0.03, 1.528), "head", stubble, flip=True, **kw)
    n = L.nose
    tip = m.vert((0, -0.117 - 0.046 * n, 1.648 - 0.022 * n), "head")
    top, lf, rt, bt = (m.vert(p, "head") for p in ((0, -0.112, 1.702), (0.02 * n, -0.11, 1.64), (-0.02 * n, -0.11, 1.64), (0, -0.108, 1.63 - 0.012 * n)))
    nose = mix(skin, (190, 110, 96), 0.25)
    for a, b in ((top, rt), (rt, bt), (bt, lf), (lf, top)):
        m.tri(a, b, tip, nose, **kw)
    glow = mix((90, 130, 96), GLOW, clamp(0.2 + L.magic))
    for s in (1, -1):
        x = s * 0.043
        m.box((x, -0.113, 1.688), (0.034, 0.014, 0.019 - 0.005 * g), "head", EYE, rot=(0, s * 8, s * 14), **kw)
        m.box((x - s * 0.002, -0.119, 1.688), (0.014, 0.01, 0.014), "head", glow, rot=(0, 45, s * 14), glow=1.0)
        br = L.brow
        m.tube([(s * 0.014, -0.122, 1.704), (s * 0.044, -0.125 - 0.008 * br, 1.715), (s * 0.078 + s * 0.02 * max(0, br - 0.7), -0.1, 1.71 + 0.012 * max(0, br - 0.7))],
               [0.007 * br + 0.002, 0.012 * br, 0.004 * br], 3, "head", L.hair(0.5), ref=(0, 0, 1), **kw)
        # moustache, hidden inside the face until it grows
        t = clamp(L.beard / 0.17)
        q = 0.02 * (1 - t)
        m.tube([(s * 0.004, -0.128 + q, 1.618), (s * 0.035, -0.128 + q, 1.606), (s * (0.05 + 0.03 * t), -0.1 + q, 1.6 - 0.09 * t * (0.4 + g))],
               [0.005 + 0.009 * t, 0.004 + 0.013 * t, 0.002], 3, "head", L.hair(0.35 + 0.1 * s), ref=(0, 0, 1), **kw)

    # beard: three overlapping locks, all inside the chin at 16
    for i, (x, dep, part) in enumerate(((-0.05, 0.012, 0.7), (0.05, 0.012, 0.76), (0.0, -0.012, 1.0))):
        ln = L.beard * part
        t = clamp(L.beard / 0.1)
        top_z = 1.585 + (0.015 if i < 2 else 0.0)
        pts, rad, wts = [], [], []
        for j, f in enumerate((0.0, 0.45, 1.0)):
            z = top_z - 0.012 - (ln + 0.028 * t) * f
            y = -0.085 + dep - 0.03 * t * min(1, f * 3) - 0.015 * f
            y = min(y, -over_mantle(z) - 0.012)
            pts.append((x * (1 - 0.62 * f * clamp(L.beard * 4)), y, z))
            rad.append(((0.006 + 0.032 * t) * (0.8, 1, 0.1)[j], (0.006 + 0.046 * t) * (0.85, 1, 0.1)[j]))
            b1, b2 = clamp((1.56 - z) / 0.1), clamp((1.42 - z) / 0.12)
            wts.append({"head": 1 - b1, "beard_1": b1 * (1 - b2), "beard_2": b1 * b2})
        m.tube([Vector(p) for p in reversed(pts)], list(reversed(rad)), 4, list(reversed(wts)), L.hair((0.3, 0.75, 0.12)[i]), jitter=0.08, lift=0.25)

    # hair: locks around the sides and back, growing down from under the hat
    for i in range(7):
        deg = 76 + 208 * i / 6
        ln = L.hair_len * (0.85 + 0.3 * m.u(0, 1)) * (0.8 if i in (0, 6) else 1)
        k = m.u(0, 1)
        pts, rad, wts = [], [], []
        for j, f in enumerate((0.0, 0.5, 1.0)):
            z = 1.735 - (0.06 + ln) * f
            out = over_mantle(z) + 0.012
            p = around(deg, max(0.1 + 0.02 * min(1, f * 2) + 0.035 * f * L.hair_len * 2, out * 0.95), max(0.122 + 0.018 * min(1, f * 2) + 0.06 * f * L.hair_len * 2, out), z)
            pts.append(p)
            rad.append(((0.024, 0.03, 0.005)[j], (0.052, 0.06 - 0.008 * g, 0.01)[j]))
            b1, b2 = clamp((1.6 - z) / 0.12), clamp((1.46 - z) / 0.12)
            wts.append({"head": 1 - b1, "hair_1": b1 * (1 - b2), "hair_2": b1 * b2})
        radial = around(deg, 1, 1, 0)
        m.tube(list(reversed(pts)), list(reversed(rad)), 4, list(reversed(wts)), L.hair(k), ref=radial, jitter=0.1, lift=0.15)


def build_hat(m, L):
    hat = mix(HAT_NEW, HAT_OLD, L.wear)
    trim = mix(TRIM_NEW, TRIM_OLD, L.wear)
    s = L.sag
    n = 9
    top, bot = [], []
    for i, r in enumerate((0.105, 0.3)):
        rt, rb = [], []
        for k in range(n):
            deg = 360 * k / n
            wob = m.u(-1, 1)
            droop = (0.0, 0.035)[i] + (0.0, 0.075)[i] * s * (0.55 - 0.45 * math.cos(math.radians(deg)) + 0.3 * abs(math.sin(math.radians(deg)))) + (0, 0.01 + 0.022 * s)[i] * wob
            notch = 1 - (0.1 * s * max(0.0, wob) if i == 1 else 0)
            p = around(deg, r * notch, r * 1.06 * notch, 1.765 - droop + 0.03 * (i == 1) * math.cos(math.radians(deg)) * (1 - s), 0.012)
            rt.append(m.vert(p + Vector((0, 0, 0.011)), "head"))
            rb.append(m.vert(p - Vector((0, 0, 0.006)), "head"))
        top.append(rt)
        bot.append(rb)
    tone = [m.u(0, 1) for _ in range(6 * n)]
    col = lambda i, k: mix(mix(hat, ROBE_OLD, 0.4 * L.wear * tone[i * n + k]), MOSS, 0.6 * L.moss * (tone[i * n + k] > 0.75))
    m.skin(top, col, flip=True)
    m.skin(bot, mix(hat, (0, 0, 0), 0.35))
    for k in range(n):
        j = (k + 1) % n
        m.quad(top[-1][k], bot[-1][k], bot[-1][j], top[-1][j], mix(trim, hat, 0.5))
    # crooked cone: folds over and crumples with age
    rows = ((1.765, 0.0, 0.0, 0.128), (1.815, 0.0, 0.004, 0.126), (1.96 - 0.015 * s, 0.01 + 0.008 * s, 0.04 + 0.015 * s, 0.086 + 0.01 * s),
            (2.16 - 0.15 * s, 0.03 + 0.06 * s, 0.135 + 0.065 * s, 0.028))
    cone = []
    for i, (z, x, y, r) in enumerate(rows):
        w = [{"head": 1}, {"head": 1}, {"head": 0.2, "hat_1": 0.8}, {"hat_2": 1}][i]
        tilt = 0.08 * i
        cone.append([m.vert(Vector((x, 0.012 + y, z)) + around(60 * k + 30 * (i > 1), r, r * 1.05, 0) * (1 + m.u(-0.05, 0.05) * (0.4 + s)) + Vector((0, 0, math.cos(math.radians(60 * k)) * r * tilt)), w) for k in range(6)])
    m.skin(cone, lambda i, k: trim if i == 0 else (PATCH if (i, k) == (1, 2) and L.wear > 0.2 else PATCH_B if (i, k) == (2, 4) and L.wear > 0.6 else col(i, k)))
    m.cap(cone[-1], (0.035 + 0.1 * s, 0.2 + 0.1 * s, 2.23 - 0.27 * s), "hat_2", col)
    m.box((0, -0.123, 1.795), (0.05, 0.016, 0.045), "head", TRIM_NEW, rot=(0, 0, 0))


def build_staff(m, L):
    B = STAFF_BASE
    g = L.magic
    at = lambda x, y, z: B + Vector((x, y, z))
    bend = [(0.0, 0.0), (0.014, 0.004), (0.0, 0.0), (-0.018, 0.01), (0.0, 0.0)]
    zs = (0.0, 0.5, 1.1, 1.5, 1.77)
    k = 0.4 + 0.9 * g
    tone = [m.u(0, 0.25) for _ in range(60)]
    wood = lambda i, j: mix(mix(WOOD, LEATHER_DARK, tone[(i * 5 + j) % 60] + 0.35 * g), MOSS, 0.6 * L.moss * (tone[(i * 5 + j) % 60] > 0.17))
    m.tube([at(x * k, y * k, z) for (x, y), z in zip(bend, zs)],
           [0.018, 0.022 + 0.003 * g, 0.022, 0.025 + 0.008 * g, 0.036 + 0.014 * g], 5, "staff", wood, jitter=0.1)
    m.tube([at(0, 0, 1.0), at(0, 0, 1.24)], [0.029, 0.029], 5, "staff", LEATHER_DARK, ends=False)
    # claw of roots around the crystal
    for i in range(3):
        a = math.tau * i / 3 + 0.4
        d = Vector((math.cos(a), math.sin(a), 0))
        r = 0.062 + 0.034 * g
        hi = 0.2 + 0.12 * g + 0.04 * (i % 2)
        c = B + Vector((0, 0, 1.74))
        m.tube([c, c + d * r * 1.2 + Vector((0, 0, hi * 0.5)), c + d * r * (0.5 + 0.25 * g) + Vector((0, 0, hi))],
               [0.02 + 0.005 * g, 0.017 + 0.006 * g, 0.002], 3, "staff", wood, ends=False)
    # twigs that sprout along the shaft
    for i, (z, a) in enumerate(((1.5, 1.0), (0.8, 3.6))):
        t = max(0.02, clamp(g * 1.6 - 0.25 * i))
        d = Vector((math.cos(a), math.sin(a), 0))
        c = at(0, 0, z)
        m.tube([c, c + (d * 0.07 + Vector((0, 0, 0.11))) * t], [0.015 * t, 0.002], 3, "staff", wood, ends=False)
    # crystal
    r = 0.05 + 0.028 * g
    c = B + Vector((0, 0, STAFF_TIP))
    ring = [m.vert(c + Vector((math.cos(math.tau * j / 4) * r, math.sin(math.tau * j / 4) * r, 0.01 * (j % 2))), "staff_tip") for j in range(4)]
    cr = lambda i, j: mix(GLOW, (226, 255, 214) if j % 2 else (60, 190, 100), 0.45)
    m.cap(ring, c + Vector((0, 0, r * 1.7)), "staff_tip", cr, glow=1.0)
    m.cap(ring, c - Vector((0, 0, r * 1.5)), "staff_tip", cr, flip=True, glow=1.0)


def build_body(L):
    m = Body(1616)
    for part in (build_legs, build_skirt, build_torso, build_mantle, build_arms, build_head, build_hat, build_staff):
        before = len(m.f)
        part(m, L)
        if L.age == STAGES[0]:
            print("PART %-13s %4d tris" % (part.__name__[6:], len(m.f) - before))
    return m


def bake(m):
    """One display color per face: soft light from above plus occlusion."""
    g = len(m.v)
    verts = m.v + [Vector(p) for p in ((-9, -9, 0), (9, -9, 0), (9, 9, 0), (-9, 9, 0))]
    bvh = BVHTree.FromPolygons(verts, [f[:3] for f in m.f] + [(g, g + 1, g + 2), (g, g + 2, g + 3)])
    reach = 0.32
    rng = random.Random(77)
    dirs = []
    for i in range(64):
        z = 1 - (2 * i + 1) / 64
        r, a = math.sqrt(1 - z * z), i * 2.39996
        dirs.append(Vector((math.cos(a) * r, math.sin(a) * r, z)))
    key = Vector((-0.4, -0.35, 0.8)).normalized()
    out = []
    for a, b, c, col, glow, lift in m.f:
        shade = rng.uniform(0.94, 1.06)
        if glow:
            out.append(tuple(x * shade for x in col))
            continue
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
        ao = 1 - (0.72 * (1 - lift)) * hits / total if total else 1.0
        k = (0.7 + 0.28 * n.z + 0.2 * max(0.0, n.dot(key))) * ao * shade
        out.append(mix((col[0] * k, col[1] * k, col[2] * k), (26, 24, 40), 0.2 * (1 - ao)))
    return out


# ----------------------------------------------------------------- animation

def rot(pitch=0.0, roll=0.0, yaw=0.0):
    """Degrees. Pitch + leans forward, roll + leans left, yaw + turns left."""
    r = math.radians
    return Matrix.Rotation(r(yaw), 4, "Z") @ Matrix.Rotation(r(roll), 4, "Y") @ Matrix.Rotation(r(pitch), 4, "X")


def about(p, m):
    return Matrix.Translation(p) @ m @ Matrix.Translation(-p)


def frame_of(d, pole):
    d = d.normalized()
    p = pole - d * pole.dot(d)
    p = p.normalized() if p.length > 1e-6 else d.orthogonal().normalized()
    x = d.cross(p)
    return Matrix((x, d, p)).transposed().to_4x4()


REST = {n: (Vector(h), Vector(t)) for n, (_, h, t) in BONES.items()}


def limb(h0, upper, lower, end, target, pole, pole_rest):
    """Two-bone IK. Returns the transforms of both bones and the reached end."""
    a, b, c = REST[upper][0], REST[lower][0], end
    l1, l2 = (b - a).length, (c - b).length
    d = target - h0
    dist = clamp(d.length, abs(l1 - l2) + 0.01, (l1 + l2) * 0.998)
    d = d.normalized()
    p = (pole - d * pole.dot(d)).normalized()
    x = (l1 * l1 - l2 * l2 + dist * dist) / (2 * dist)
    joint = h0 + d * x + p * math.sqrt(max(0.0, l1 * l1 - x * x))
    reached = h0 + d * dist
    # Both bones turn about the axis of the elbow. The pole itself will not do:
    # a bone that swings past it would turn over within a frame.
    axis = d.cross(p)
    res = []
    for head, dirn, rh, rd in ((h0, joint - h0, a, b - a), (joint, reached - joint, b, c - b)):
        r = frame_of(dirn, axis.cross(dirn)) @ frame_of(rd, pole_rest).inverted()
        res.append(Matrix.Translation(head) @ r @ Matrix.Translation(-rh))
    return res[0], res[1], reached


# The pose the mage returns to. Angles in degrees, positions in metres.
#   hp hips offset, hr hips / sp spine / hd head as (pitch, roll, yaw)
#   fl fr ankle (x, y, z, toe pitch, toe yaw); lh left hand from the shoulder
#   sg staff grip, sd staff direction, gs grip distance from the staff's foot
#   lw left wrist bend, ab 1 = grip is fixed in the world, 0 = moves with a stoop
BASE = dict(hp=(0, 0, -0.025), hr=(0, 0, 0), sp=(3, 0, 0), hd=(0, 0, 0),
            fl=(0.13, -0.04, 0.09, 0, 14), fr=(-0.13, 0.05, 0.09, 0, -16),
            lh=(0.13, -0.1, -0.46), lw=(10,), sg=(-0.36, -0.24, 1.1), sd=(0.0, 0.03, 1), gs=(1.1,), ab=(1,))


def ready(L, **over):
    p = dict(BASE)
    p.update(over)
    s = L.stoop
    add = lambda k, *d: p.__setitem__(k, tuple(a + b for a, b in zip(p[k], d)))
    add("sp", 34 * s, 0, 0)
    add("hd", -25 * s, 0, 0)
    add("hp", 0, 0.05 * s, -0.045 * s)
    return p


def blend(a, b, t):
    return {k: tuple(x + (y - x) * t for x, y in zip(a[k], b[k])) for k in a}


def keyed(keys, t):
    """keys: (time, pose, ease into this key). 'out' starts fast, 'in' ends fast."""
    if t <= keys[0][0]:
        return keys[0][1]
    for (ta, a, _), (tb, b, ease) in zip(keys, keys[1:]):
        if t <= tb:
            f = (t - ta) / (tb - ta)
            f = {"lin": f, "in": f * f, "out": 1 - (1 - f) ** 2, "soft": f * f * (3 - 2 * f)}[ease]
            return blend(a, b, f)
    return keys[-1][1]


def solve(p, L):
    """Pose parameters -> transform (rest to posed) of every bone that is not cloth."""
    D = {"root": Matrix.Identity(4)}
    D["hips"] = Matrix.Translation(Vector(p["hp"])) @ about(REST["hips"][0], rot(*p["hr"]))
    sp, hd = p["sp"], p["hd"]
    D["spine"] = D["hips"] @ about(REST["spine"][0], rot(*(x * 0.45 for x in sp)))
    D["chest"] = D["spine"] @ about(REST["chest"][0], rot(*(x * 0.55 for x in sp)))
    D["neck"] = D["chest"] @ about(REST["neck"][0], rot(*(x * 0.45 for x in hd)))
    D["head"] = D["neck"] @ about(REST["head"][0], rot(*(x * 0.55 for x in hd)))
    body = D["hips"].to_3x3()
    for side, s, key in (("L", 1, "fl"), ("R", -1, "fr")):
        x, y, z, pitch, yaw = p[key]
        pole = body @ Vector((s * 0.22, -1, 0)) if p["hp"][2] > -0.6 else Vector((s * 0.2, -0.3, -1))
        h = D["hips"] @ REST["thigh." + side][0]
        a, b, end = limb(h, "thigh." + side, "shin." + side, REST["foot." + side][0], Vector((x, y, z)), pole, Vector((0, -1, 0)))
        D["thigh." + side], D["shin." + side] = a, b
        D["foot." + side] = Matrix.Translation(end) @ rot(pitch, 0, yaw) @ Matrix.Translation(-REST["foot." + side][0])
    chest = D["chest"].to_3x3()
    # left arm
    sh = D["chest"] @ REST["upperarm.L"][0]
    a, b, _ = limb(sh, "upperarm.L", "forearm.L", REST["hand.L"][1], sh + Vector(p["lh"]), chest @ Vector((0.55, 1, -0.35)), Vector((0.3, 1, 0)))
    D["upperarm.L"], D["forearm.L"] = a, b
    D["hand.L"] = b @ about(REST["hand.L"][0], rot(0, -p["lw"][0], 0))
    # right arm follows the staff
    sh = D["chest"] @ REST["upperarm.R"][0]
    grip = Vector(p["sg"])
    if p["ab"][0] < 1:
        straight = solve_shoulder(L)
        grip += (straight - REST["upperarm.R"][0]) * (1 - p["ab"][0])
    a, b, end = limb(sh, "upperarm.R", "forearm.R", REST["hand.R"][1], grip, chest @ Vector((-0.6, 1, -0.45)), Vector((-0.3, 1, 0)))
    D["upperarm.R"], D["forearm.R"], D["hand.R"] = a, b, b
    slip = (grip - end).length
    d = Vector(p["sd"]).normalized()
    r = Vector((0, 0, 1)).rotation_difference(d).to_matrix().to_4x4()
    along = p["gs"][0]
    if d.z > 0.05:
        along = min(along, end.z / d.z)  # the hand slides down rather than push the staff into the ground
    D["staff"] = Matrix.Translation(end) @ r @ Matrix.Translation(-(STAFF_BASE + Vector((0, 0, along))))
    D["staff_tip"] = D["staff"]
    return D, slip


_shoulder = {}


def solve_shoulder(L):
    """Right shoulder in the standing pose, so free grips sink with the stoop."""
    if L.age not in _shoulder:
        D, _ = solve(ready(L, ab=(1,)), L)
        _shoulder[L.age] = D["chest"] @ REST["upperarm.R"][0]
    return _shoulder[L.age]


def foot_path(ph, stance, length, lift, centre, heel, kick):
    """Ankle (y, z, pitch) over one step cycle, ground contact at phase 0."""
    ph %= 1.0
    if ph < stance:
        f = ph / stance
        off = clamp((f - 0.6) / 0.4)
        return centre + length * (f - 0.5), 0.09 + heel * off * off, 55 * off * off * (heel / 0.12) - 14 * clamp(1 - f * 5)
    f = (ph - stance) / (1 - stance)
    e = f * f * (3 - 2 * f)
    y = centre + length * (0.5 - e) + kick * math.sin(math.pi * f) * (1 - f)
    z = 0.09 + heel * (1 - f) ** 2 + lift * math.sin(math.pi * min(1, f * 1.08)) ** 1.0 * (1 - 0.45 * f)
    return y, z, (55 * heel / 0.12) * (1 - f) ** 2 - 14 * f * f


def clips(L):
    """name: (seconds, loop, ground speed, pose function, wind)"""
    s = L.stoop
    R = ready(L)
    sin = lambda x: math.sin(math.tau * x)
    out = {}

    def with_(p, **d):
        q = dict(p)
        for k, v in d.items():
            q[k] = tuple(a + b for a, b in zip(q[k], v))
        return q

    def idle(t):
        u = t / 4.0
        br, sway = sin(u * 2), sin(u)
        shake = s * 0.8 * sin(u * 26)  # old hands tremble
        look = 13 * math.sin(math.tau * u) ** 3
        return with_(R, hp=(0.012 * sway, 0, 0.004 * br - 0.003), sp=(1.3 * br + 1.5 * s * br, 0.8 * sway, 0), hr=(0, -0.8 * sway, 0),
                     hd=(-0.8 * br, 0, look + shake), lh=(0.008 * br, -0.012 * sway, 0.008 * br + 0.004 * shake),
                     sd=(0.006 * sway, 0.006 * br, 0))
    out["idle"] = (4.0, True, 0, idle, 0)

    def walk(t):
        u = t / 1.0
        ln, st = 0.72, 0.6
        fl = foot_path(u, st, ln, 0.07 - 0.03 * s, -0.02, 0.1, 0)
        fr = foot_path(u + 0.5, st, ln, 0.07 - 0.04 * s, -0.02, 0.1, 0)
        # the staff steps with the left foot
        ph = (u + 0.04) % 1.0
        planted = ph < st
        f = ph / st if planted else (ph - st) / (1 - st)
        by = -0.12 + (ln * (f - 0.5) if planted else ln * (0.5 - f * f * (3 - 2 * f)))
        bz = 0 if planted else 0.1 * math.sin(math.pi * f)
        base = Vector((-0.34, by, bz))
        tip = Vector((-0.31, -0.36 - 0.1 * s + 0.25 * (by + 0.12), 1.72 + bz))
        d = (tip - base).normalized()
        grip = base + d * 1.12
        bob = -0.018 * math.cos(math.tau * (2 * u - 0.2))
        return dict(with_(R, hp=(0.018 * sin(u + 0.05), 0, bob - 0.01), hr=(3, 2.0 * sin(u), 7 * math.cos(math.tau * u)),
                          sp=(3, 3 * s * sin(u), -11 * math.cos(math.tau * u)), hd=(-3, 0, 4 * math.cos(math.tau * u)),
                          lh=(0, 0.2 * math.cos(math.tau * u) * -1, 0.03 * abs(sin(u)))),
                    fl=(0.1, *fl, 8), fr=(-0.1, *fr, -8), sg=tuple(grip), sd=tuple(d), gs=(1.12,))
    out["walk"] = (1.0, True, 1.2, walk, 1.2)

    def run(t):
        T = 16 / 30
        u = t / T
        ln, st = 0.86, 0.27
        lift = 0.27 - 0.1 * s
        fl = foot_path(u, st, ln, lift, 0.04, 0.13, 0.16)
        fr = foot_path(u + 0.5, st, ln, lift - 0.04 * s, 0.04, 0.13, 0.16)
        c = math.cos(math.tau * u)
        bob = -0.035 * math.cos(math.tau * (2 * u - 0.27))
        p = ready(L, ab=(0,))
        return dict(with_(p, hp=(0, 0, bob - 0.04), hr=(9, 2.5 * sin(u), 12 * c), sp=(12 - 4 * s, 0, -24 * c), hd=(-15, 0, 10 * c),
                          lh=(0.02, -0.12 - 0.26 * c, 0.16 - 0.08 * c)),
                    fl=(0.08, *fl, 3), fr=(-0.08, *fr, -3), lw=(25,), gs=(1.0,),
                    sg=(-0.37 + 0.02 * c, -0.16 + 0.11 * c, 1.03 + 0.03 * sin(2 * u)), sd=(0.12, -0.72 + 0.05 * c, 0.72))
    out["run"] = (16 / 30, True, 6.0, run, 6.0)

    free = ready(L, ab=(0,))
    K = lambda **d: with_(free, **d)
    end = R

    glide = dict(K(hp=(0, -0.06, -0.2), hr=(20, 0, 0), sp=(22 - 10 * s, 0, -8), hd=(-30, 0, 4), lh=(0.12, 0.5, 0.2)),
                 fl=(0.1, -0.36, 0.1, -8, 4), fr=(-0.1, 0.46, 0.2, 52, -4), lw=(0,), sg=(-0.42, 0.13, 1.1), sd=(0.12, -0.9, 0.2), gs=(1.05,))
    out["dash"] = (24 / 60, False, 18.0, lambda t: keyed([
        (0, blend(R, glide, 0.55), ""), (2 / 30, glide, "out"), (5 / 30, with_(glide, hp=(0, 0.02, 0.03)), "lin"), (12 / 30, end, "soft")], t),
        lambda t: 16.0 * clamp((0.2 - t) / 0.06))

    # jump: coiled crouch, explosive launch, tucked apex, descending brace, landing absorb
    j_crouch = dict(K(hp=(0, -0.04, -0.15), hr=(14, 0, 0), sp=(16, 0, 0), hd=(-14, 0, 0), lh=(0.14, 0.22, 0.14)),
                    fl=(0.12, -0.12, 0.08, 12, 4), fr=(-0.12, 0.06, 0.08, 10, -4), sg=(-0.44, 0.22, 1.02), sd=(0.14, -0.6, 0.7), lw=(0,), gs=(1.0,))
    j_launch = dict(K(hp=(0, 0.05, 0.08), hr=(-6, 0, 4), sp=(-8, 0, -6), hd=(6, 0, 4), lh=(-0.16, -0.26, 0.46)),
                    fl=(0.12, -0.28, 0.14, -18, 6), fr=(-0.11, 0.20, 0.30, 18, -4), sg=(-0.40, 0.26, 1.32), sd=(0.10, -0.78, 0.62), lw=(10,), gs=(1.08,))
    j_apex   = dict(K(hp=(0, 0.02, 0.06), hr=(8, 0, 2), sp=(10, 0, -4), hd=(-10, 0, 2), lh=(-0.22, -0.10, 0.38)),
                    fl=(0.13, -0.18, 0.34, 14, 8), fr=(-0.12, 0.24, 0.24, 24, -6), sg=(-0.44, 0.18, 1.24), sd=(0.12, -0.82, 0.56), lw=(16,), gs=(1.02,))
    j_fall   = dict(K(hp=(0, -0.02, 0.01), hr=(-4, 0, -2), sp=(-4, 0, 4), hd=(8, 0, -2), lh=(-0.26, 0.04, 0.32)),
                    fl=(0.13, -0.10, 0.14, 8, 8), fr=(-0.13, 0.12, 0.10, 6, -8), sg=(-0.42, -0.04, 1.28), sd=(0.12, -0.68, 0.72), lw=(12,), gs=(1.0,))
    j_land   = dict(K(hp=(0, -0.06, -0.14), hr=(18, 0, 0), sp=(20, 0, 0), hd=(-18, 0, 0), lh=(0.16, 0.18, 0.16)),
                    fl=(0.14, -0.12, 0.10, 12, 6), fr=(-0.14, 0.08, 0.10, 10, -6), sg=(-0.40, 0.08, 0.98), sd=(0.12, -0.65, 0.76), lw=(0,), gs=(1.02,))
    out["jump"] = (44 / 60, False, 0, lambda t: keyed([
        (0, blend(R, j_crouch, 0.65), ""), (3 / 30, j_launch, "out"), (8 / 30, j_apex, "soft"),
        (14 / 30, j_fall, "soft"), (18 / 30, j_land, "in"), (22 / 30, end, "soft")], t),
        lambda t: -6.0 if t < 0.2 else 14.0 if t < 0.56 else 0.0)

    wind_up = dict(K(hp=(0, 0.04, -0.03), hr=(0, 0, -14), sp=(-5, 0, -20), hd=(4, 0, 30), lh=(0.08, -0.36, 0.28)),
                   sg=(-0.4, -0.02, 1.28), sd=(0.05, -0.45, 0.9), lw=(-20,))
    thrust = dict(K(hp=(0, -0.09, -0.07), hr=(5, 0, 14), sp=(8, 0, 26), hd=(-8, 0, -36), lh=(0.26, 0.26, 0.14)),
                  fl=(0.14, 0.14, 0.11, 10, 24), fr=(-0.12, -0.27, 0.09, 0, -4), sg=(-0.22, -0.52, 1.24), sd=(0.12, -1, 0.12), lw=(-30,), gs=(1.15,))
    kick = with_(thrust, sg=(-0.02, 0.1, 0.05), sd=(0, 0, 0.22), sp=(-5, 0, -4), hp=(0, 0.03, 0.01))
    out["cast_bolt"] = (24 / 60, False, 0, lambda t: keyed([
        (0, wind_up, ""), (2 / 30, thrust, "in"), (4 / 30, kick, "out"), (6 / 30, kick, "lin"), (12 / 30, end, "soft")], t), 0)

    raise_ = dict(K(hp=(0, 0.05, 0.0), hr=(-4, 0, -8), sp=(-14, 0, -12), hd=(8, 0, 16), lh=(-0.02, -0.2, 0.42)),
                  sg=(-0.2, -0.12, 1.78), sd=(0.15, 0.75, 0.75), lw=(-20,), gs=(0.95,))
    smash = dict(K(hp=(0, -0.2, -0.24), hr=(16, 0, 8), sp=(34 - 14 * s, 0, 10), hd=(-30 + 8 * s, 0, -12), lh=(0.34, 0.2, 0.2)),
                 fl=(0.15, 0.34, 0.17, 42, 10), fr=(-0.13, -0.42, 0.09, 0, -6), sg=(-0.16, -0.68, 0.8), sd=(0.12, -1, -0.85), lw=(-20,), gs=(1.05,))
    out["slam"] = (42 / 60, False, 0, lambda t: keyed([
        (0, raise_, ""), (1 / 30, with_(raise_, sp=(-3, 0, 0)), "out"), (4 / 30, smash, "in"), (5 / 30, with_(smash, hp=(0, 0, -0.03), sd=(0, 0, 0.06)), "out"),
        (10 / 30, with_(smash, hp=(0, 0.02, 0.01)), "soft"), (21 / 30, end, "soft")], t), 0)

    flinch = dict(K(hp=(-0.04, 0.17, -0.1), hr=(-10, -5, 14), sp=(-26, -10, 20), hd=(24, -12, 16), lh=(0.2, -0.3, 0.4)),
                  fl=(0.13, -0.04, 0.09, -8, 14), fr=(-0.14, 0.2, 0.09, 0, -20), sg=(-0.44, -0.06, 1.2), sd=(-0.3, 0.3, 1), lw=(-30,))
    out["hit"] = (24 / 60, False, 0, lambda t: keyed([
        (0, blend(R, flinch, 0.5), ""), (2 / 30, flinch, "out"), (4 / 30, with_(flinch, sp=(6, 0, -4)), "soft"), (12 / 30, end, "soft")], t), 0)

    # death: struck, sinks to the knees along the staff, falls on his face
    d1 = dict(K(hp=(0, 0.06, -0.06), hr=(-6, 0, 6), sp=(-12, 4, 8), hd=(16, 0, 8), lh=(0.0, -0.22, 0.02)), sg=(-0.36, -0.26, 1.2), sd=(0.02, 0.05, 1))
    d2 = dict(K(hp=(0, 0.08, -0.41), hr=(4, 0, 0), sp=(22, 3, 0), hd=(18, 0, 0), lh=(-0.12, -0.26, -0.1)),
              fl=(0.12, 0.42, 0.2, 62, 4), fr=(-0.12, 0.44, 0.2, 62, -4), sg=(-0.3, -0.34, 1.0), sd=(0.06, 0.08, 1), gs=(1.0,))
    d3 = dict(d2, sp=(26, 5, 4), hd=(26, 4, 0), hp=(0, 0.07, -0.42), sd=(-0.1, 0.0, 1))
    d4 = dict(BASE, hp=(0.02, -0.12, -0.77), hr=(83, 0, 4), sp=(4, 0, 4), hd=(-14, 10, 34), lh=(0.16, -0.36, -0.08), lw=(0,),
              fl=(0.15, 0.62, 0.1, 158, 16), fr=(-0.13, 0.68, 0.1, 160, -20), sg=(-0.5, -0.72, 0.075), sd=(-0.35, -1, 0.0), gs=(0.95,), ab=(1,))
    d35 = dict(blend(d3, d4, 0.5), sg=(-0.44, -0.62, 0.62), sd=(-0.35, -0.6, 0.75), hp=(0.01, 0.0, -0.5), hr=(40, 0, 2))
    out["death"] = (60 / 30, False, 0, lambda t: keyed([
        (0, blend(R, d1, 0.4), ""), (4 / 30, d1, "out"), (9 / 30, d1, "soft"), (19 / 30, d2, "in"), (31 / 30, d3, "soft"),
        (38 / 30, d35, "in"), (43 / 30, d4, "lin"), (45 / 30, with_(d4, hp=(0, 0, 0.012)), "out"), (47 / 30, d4, "in"), (60 / 30, d4, "lin")], t), 0)
    return out


def calm(dirs, rest, cone, loop, step=32):
    """Keeps a cloth link within `cone` degrees of where it was sewn to hang, and
    from whipping round faster than the eye can follow (degrees a frame)."""
    def near(d, to, most):
        a = math.degrees(to.angle(d, 0.0))
        return d if a <= most else (Matrix.Rotation(math.radians(most), 3, to.cross(d)) @ to if a < 179.9 else to).normalized()
    n = len(dirs)
    for i in range(n):
        dirs[i] = near(dirs[i], rest, cone)
    if loop:
        for i in range(1, 3 * n):   # the last frame is the first
            dirs[i % (n - 1)] = near(dirs[i % (n - 1)], dirs[(i - 1) % (n - 1)], step)
        dirs[-1] = dirs[0].copy()
        return
    for i in range(n - 2, -1, -1):   # it has to end on the pose it rests in
        dirs[i] = near(dirs[i], dirs[i + 1], step)


def bake_chains(track, loop, wind, rest_at=None):
    """Simulates cloth and hair over a list of solved frames, in place. rest_at
    gives chain points (from idle) that a one-shot has to end on. Returns the
    chain points of the first frame."""
    sub = 10
    dt = 1.0 / FPS / sub
    n = len(track)
    period = n - 1
    legs_rest = [(side, [REST[b + side][0] for b in ("thigh.", "shin.", "foot.")]) for side in ("L", "R")]
    cycles = max(3, math.ceil(5 * FPS / period)) if loop else 1
    rec = {}
    for cname, c in CHAINS.items():
        pos = [track[0][c["parent"]] @ p for p in c["pts"]]
        vel = [Vector() for _ in pos]
        lens = [(b - a).length for a, b in zip(c["pts"], c["pts"][1:])]
        out_rest = Vector((c["pts"][-1].x, c["pts"][-1].y - 0.01, 0)).normalized()
        out = rec[cname] = {}
        for f in range(0 if loop else -30, period * cycles):
            i = max(0, f) % period
            j = i + 1 if f >= 0 else i
            air = wind(max(0, f) / FPS) if callable(wind) else wind
            if f >= 0 and (not loop or f >= period * (cycles - 1)):
                out[i] = [p.copy() for p in pos]
            for q in range(sub):
                a = (q + 1) / sub
                P0, P1 = track[i][c["parent"]], track[j][c["parent"]]
                tgt = [(P0 @ p).lerp(P1 @ p, a) for p in c["pts"]]
                up = max(0.0, P0[2][2])  # cloth of a lying body goes limp
                k = c["k"] * (0.06 + 0.94 * up)
                pos[0] = tgt[0]
                legs = []
                if c["legs"]:
                    outv = ((P0.to_3x3() @ out_rest).lerp(P1.to_3x3() @ out_rest, a)).normalized()
                    side = outv.cross(Vector((0, 0, 1)))
                    side = side.normalized() if side.length > 1e-4 else Vector((1, 0, 0))
                    if up > 0.5:
                        for nm, rs in legs_rest:
                            ph, pk, pa = ((track[i][b + nm] @ r).lerp(track[j][b + nm] @ r, a) for b, r in zip(("thigh.", "shin.", "foot."), rs))
                            legs += [ph.lerp(pk, x / 5) for x in range(1, 6)] + [pk.lerp(pa, x / 5) for x in range(1, 6)]
                for x in range(1, len(pos)):
                    old = pos[x].copy()
                    acc = (tgt[x] - pos[x]) * k - vel[x] * c["damp"]
                    acc += (Vector((0, air, 0)) - vel[x] * 0.3) * c["wind"]
                    acc.z -= 4.0 + 5.0 * (1 - up)
                    vel[x] += acc * dt
                    new = pos[x] + vel[x] * dt
                    push = Vector()
                    for l in legs:
                        lat, dz = (new - l).dot(side), new.z - l.z
                        if abs(lat) < 0.19 and abs(dz) < 0.16:
                            need = 0.17 * (1 - (lat / 0.19) ** 2) * (1 - (dz / 0.16) ** 2) ** 0.5
                            gap = need - (new + push - l).dot(outv)
                            if gap > 0:
                                push += outv * min(gap, 0.5)
                    if cname in ("hair", "beard"):  # stay on top of the mantle
                        C = track[i]["chest"].lerp(track[j]["chest"], a)
                        local = C.inverted_safe() @ new
                        s = 1 if cname == "hair" else -1
                        gap = over_mantle(local.z) + 0.015 - s * (local.y - 0.01)
                        if gap > 0 and over_mantle(local.z) > 0:
                            push = C.to_3x3() @ Vector((0, s * min(gap, 0.3), 0))
                    new += push
                    new.z = max(new.z, 0.03)
                    new = pos[x - 1] + (new - pos[x - 1]).normalized() * lens[x - 1]
                    vel[x] = (new - old - push) / dt  # legs move the cloth but do not throw it
                    if vel[x].length > 6:
                        vel[x] *= 6 / vel[x].length
                    pos[x] = new
        out[period] = out[0] if loop else [p.copy() for p in pos]
    if loop:
        jump = max((a - b).length for cn, c in rec.items() for a, b in zip(c[0], c[1]))
        assert jump < 0.4, "cloth did not settle into a loop"
    # neighbouring skirt chains pull on each other
    for _ in range(2):
        old = {i: rec["skirt%d" % i] for i in range(SKIRT_N)}
        off = {i: {f: [p - track[f]["hips"] @ r for p, r in zip(ps, CHAINS["skirt%d" % i]["pts"])] for f, ps in old[i].items()} for i in old}
        for i in old:
            near = [x for x in (i - 1, i + 1) if 0 <= x < SKIRT_N]
            rec["skirt%d" % i] = {f: [track[f]["hips"] @ r + o * 0.5 + sum((off[x][f][j] for x in near), Vector()) * (0.5 / len(near))
                                      for j, (r, o) in enumerate(zip(CHAINS["skirt%d" % i]["pts"], off[i][f]))] for f in old[i]}
    if rest_at:
        for cn in rec:
            for f in range(n):
                t = clamp((f - (n - 1) + 6) / 6)
                t = t * t * (3 - 2 * t)
                rec[cn][f] = [a.lerp(b, t) for a, b in zip(rec[cn][f], rest_at[cn])]
    # A link takes the shortest turn from where it hangs on average in this clip,
    # not from the rest pose: it may swing up opposite to that, where the
    # shortest turn jumps from one side to the other.
    for cname, c in CHAINS.items():
        heads = [rec[cname][i][0] for i in range(n)]
        for x, name in enumerate(c["bones"]):
            rest = (c["pts"][x + 1] - c["pts"][x]).normalized()
            bases = [track[i][c["parent"]].to_3x3() for i in range(n)]
            dirs = [(b.inverted() @ (rec[cname][i][x + 1] - heads[i])).normalized() for i, b in enumerate(bases)]
            calm(dirs, rest, 70 if cname == "hat" else 180, loop)
            mean = sum(dirs, Vector()) / n
            mean = mean.normalized() if mean.length > 0.1 else rest
            calm(dirs, mean, 110, loop)
            to_mean = rest.rotation_difference(mean).to_matrix()
            for i, base in enumerate(bases):
                turn = mean.rotation_difference(dirs[i]).to_matrix() @ to_mean
                track[i][name] = Matrix.Translation(heads[i]) @ (base @ turn).to_4x4() @ Matrix.Translation(-c["pts"][x])
                heads[i] = heads[i] + (base @ dirs[i]) * (c["pts"][x + 1] - c["pts"][x]).length
    return {cn: c[0] for cn, c in rec.items()}


# -------------------------------------------------------------------- export

def make_material(show_colors):
    mat = bpy.data.materials.new("mage_view" if show_colors else "mage")
    mat.use_nodes = True
    mat.use_backface_culling = True
    nt = mat.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (1, 1, 1, 1)
    bsdf.inputs["Roughness"].default_value = 1.0
    bsdf.inputs["Metallic"].default_value = 0.0
    if show_colors:
        attr = nt.nodes.new("ShaderNodeVertexColor")
        attr.layer_name = "Color"
        gamma = nt.nodes.new("ShaderNodeGamma")  # display value -> linear
        gamma.inputs[1].default_value = 2.2
        nt.links.new(attr.outputs[0], gamma.inputs[0])
        nt.links.new(gamma.outputs[0], bsdf.inputs["Base Color"])
    return mat


def make_rig(name):
    arm = bpy.data.armatures.new(name)
    ob = bpy.data.objects.new(name, arm)
    bpy.context.scene.collection.objects.link(ob)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.object.mode_set(mode="EDIT")
    for n, (parent, h, t) in BONES.items():
        b = arm.edit_bones.new(n)
        b.head, b.tail = h, t
        if parent:
            b.parent = arm.edit_bones[parent]
    bpy.ops.object.mode_set(mode="OBJECT")
    for pb in ob.pose.bones:
        pb.rotation_mode = "QUATERNION"
    return ob


def make_mesh(name, m, rig, mat):
    # every triangle owns its corners, so all stages export the same vertex order
    verts = [tuple(m.v[i]) for f in m.f for i in f[:3]]
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], [(i, i + 1, i + 2) for i in range(0, len(verts), 3)])
    layer = me.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
    for i, c in enumerate(bake(m)):
        rgba = (*(clamp(x / 255) for x in c), 1.0)
        for k in range(3):
            layer.data[i * 3 + k].color = rgba
    me.color_attributes.active_color = layer
    me.materials.append(mat)
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    groups = {n: ob.vertex_groups.new(name=n) for n in BONES}
    for vi, src in enumerate(i for f in m.f for i in f[:3]):
        w = sorted(m.w[src].items(), key=lambda x: -x[1])[:4]
        total = sum(x for _, x in w)
        for n, x in w:
            groups[n].add([vi], x / total, "REPLACE")
    ob.parent = rig
    ob.modifiers.new("Armature", "ARMATURE").object = rig
    return ob


def make_clip(rig, name, track):
    rig.animation_data_create()
    act = bpy.data.actions.new(name)
    act.use_fake_user = True
    rig.animation_data.action = act
    rest = {b.name: b.matrix_local.copy() for b in rig.data.bones}
    local = {n: (rest[p].inverted() @ rest[n] if p else rest[n]).inverted() for n, (p, _, _) in BONES.items()}
    last = {}
    for f, D in enumerate(track):
        for n, (parent, _, _) in BONES.items():
            pb = rig.pose.bones[n]
            G = D[n] @ rest[n]
            basis = local[n] @ ((D[parent] @ rest[parent]).inverted() @ G if parent else G)
            loc, q, _ = basis.decompose()
            if n in last and last[n].dot(q) < 0:
                q.negate()
            last[n] = q
            pb.rotation_quaternion = q
            pb.keyframe_insert("rotation_quaternion", frame=f)
            if n in ("hips", "staff") or loc.length > 1e-4:
                pb.location = loc
                pb.keyframe_insert("location", frame=f)
    for pb in rig.pose.bones:  # nothing may leak into the next clip
        pb.location = (0, 0, 0)
        pb.rotation_quaternion = (1, 0, 0, 0)
    rig.animation_data.action = None


README = """# Mage (player character)

Low-poly mage in %(n)d age stages, with a skeleton and %(c)d animations. Generated by
`tools/gen_character_assets.py`; change the script and run it again instead of
editing the files, or they will be overwritten:

```
blender -b --factory-startup --python-exit-code 1 -P tools/gen_character_assets.py
```

- Metres, Y up, origin on the ground between the feet. He looks along +Z, so
  `yaw` from the simulation can be used directly as the rotation around Y.
- The staff is in his right hand. Top of the head %(h).2f m, tip of the hat about 2.2 m.
- One mesh and one material per file, no textures. Light and ambient occlusion are in
  the vertex colors, so Raylib's default shader is enough; pass the fog color as tint.
- %(t)d triangles, %(b)d bones. Raylib animates it on the CPU with the default shader.

## Age stages

| File | Use from age | What changes |
| --- | --- | --- |
| `mage_16.glb` | 16 | apprentice: smooth face, brown hair, crisp robe, plain staff |
| `mage_22.glb` | 22 | first stubble and chin beard |
| `mage_30.glb` | 30 | short beard, longer hair, grimoire on the belt |
| `mage_40.glb` | 40 | first grey strands, full beard, bone charms, first patches |
| `mage_50.glb` | 50 | mostly grey, starts to stoop, robe fades |
| `mage_60.glb` | 60 | long grey beard, frayed hem, moss, gnarled staff |
| `mage_72.glb` | 72 | white hair, bent back, torn robe |
| `mage_90.glb` | 90 and older | ancient: beard to the belt, deep stoop, trembling, brightest runes |

The eyes, the rune on his back and the crystal grow brighter and bigger with age,
because the magic does too.

All stages have the same skeleton, the same vertices in the same order, and clips of
the same length. So the game can also blend two stages and let him age a little every
year instead of in %(n)d jumps. `mage_set_age()` in `tools/character_preview.c` does that.

## Animations

Frames are Raylib frames at 60 per second, the same as simulation ticks. Find clips by
name (`anim.name`), not by index.

| Clip | Frames | Plays | Notes |
| --- | --- | --- | --- |
%(clips)s
- Loops repeat their first frame at the end: use `fmodf(frame, anim.keyframeCount - 1)`.
- One-shots: clamp to `keyframeCount - 1`. All of them except `death` end in the first
  pose of `idle`.
- The simulation applies a spell on the tick it is cast, so the attacks start wound up and
  strike within a few frames. Blend into them over 2 to 3 frames, not longer.
- Attacks while moving: take the legs from `run` and the rest from the attack.
  `mage_pose_layered()` in `tools/character_preview.c` does that.
- The bone `staff_tip` is the middle of the crystal. After an update,
  `model.currentPose[i].translation` is its place in model space, for the glow and for
  where the bolt starts.

```c
Model mage = LoadModel("assets/character/mage_16.glb");
int count = 0;
ModelAnimation *anims = LoadModelAnimations("assets/character/mage_16.glb", &count);
UpdateModelAnimation(mage, anims[run], fmodf(frame, (float)(anims[run].keyframeCount - 1)));
DrawModelEx(mage, pos, (Vector3){ 0, 1, 0 }, yaw * RAD2DEG, (Vector3){ 1, 1, 1 }, fogged(WHITE, pos, eye));
```

`mage.blend` holds all stages for viewing in Blender, with the clips of the oldest stage.
"""

NOTES = {
    "idle": "breathes, looks around; the old lean on the staff and tremble",
    "walk": "matches 1.2 m/s; scale the speed with the ground speed",
    "run": "matches 6 m/s, the normal move speed; scale it the same way",
    "dash": "low glide for the 9 ticks of the dash, then recovers",
    "jump": "anticipation crouch, launch stretch, tucked apex, fall brace, landing absorb",
    "cast_bolt": "Grave Bolt: the staff thrusts at frame 4",
    "slam": "Hex Slam: the staff hits the ground at frame 8",
    "hit": "flinch",
    "death": "knees at frame 38, on the ground at frame 86; hold the last frame",
}


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    ages = [int(a) for a in args] or list(STAGES)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0  # no .blend1 backups
    scene = bpy.context.scene
    scene.render.fps, scene.render.fps_base = FPS, 1.0
    os.makedirs(OUT, exist_ok=True)
    view, plain = make_material(True), make_material(False)
    objs, tris, rows = [], 0, []
    for age in ages:
        L = Look(age)
        m = build_body(L)
        tris = len(m.f)
        for a in list(bpy.data.actions):
            bpy.data.actions.remove(a)
        rig = make_rig("mage_%d" % age)
        mesh = make_mesh("mage_%d_mesh" % age, m, rig, plain)
        rows, settled = [], None
        for name, (secs, loop, speed, pose, wind) in clips(L).items():
            n = round(secs * FPS) + 1
            track, worst = [], 0.0
            for f in range(n):
                D, slip = solve(pose((f % (n - 1) if loop else f) / FPS), L)
                worst = max(worst, slip)
                track.append(D)
            first = bake_chains(track, loop, wind, None if loop or name == "death" else settled)
            settled = settled or first  # idle comes first
            make_clip(rig, name, track)
            low = min((D[b] @ REST[b][i]).z for D in track for b in ("foot.L", "foot.R", "staff", "head") for i in (0, 1))
            print("CLIP %d %-10s %3d frames, grip off by %.3f, lowest point %.3f" % (age, name, n, worst, low))
            rows.append("| `%s` | %d | %s | %s |\n" % (name, (n - 1) * 2 + 1, "loop" if loop else "once", NOTES[name]))
        scene.frame_set(0)
        bpy.ops.object.select_all(action="DESELECT")
        rig.select_set(True)
        mesh.select_set(True)
        bpy.context.view_layer.objects.active = rig
        bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, "mage_%d.glb" % age), export_format="GLB", use_selection=True,
                                  export_yup=True, export_animations=True, export_animation_mode="ACTIONS", export_force_sampling=True,
                                  export_rest_position_armature=True, export_skins=True, export_influence_nb=4, export_def_bones=False,
                                  export_vertex_color="ACTIVE", export_texcoords=False, export_morph=False)
        print("STAGE %d: %d tris, %d bones" % (age, tris, len(BONES)))
        mesh.data.materials[0] = view
        objs.append(rig)
    if args:
        return
    for i, ob in enumerate(objs):
        ob.location.x = i * 1.5
    # the clips of the last stage stay in the file, assigned to nobody
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "mage.blend"), compress=True)
    with open(os.path.join(OUT, "README.md"), "w", newline="\n") as f:
        f.write(README % dict(n=len(STAGES), c=len(rows), h=1.81, t=tris, b=len(BONES), clips="".join(rows)))


if __name__ == "__main__":
    main()
