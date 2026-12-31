"""Generates the camp settlers in assets/npcs (sim/camp_npc.h).

    blender -b --factory-startup --python-exit-code 1 -P tools/gen_npc_assets.py

Same conventions as tools/gen_altar_assets.py: metres, origin on the ground
between the feet, one mesh and one material per file, light and occlusion
baked into display vertex colours, no textures. Blender space here: Z up, the
settler looks along -Y (+Z in the .glb, the game's forward).

The settlers themselves are people like all others (tools/gen_people_assets.py,
src/render/person_look.c); here is what they stand among, two files each:

    <name>_place.glb  cart, anvil and hearth, lectern, seen from where they stand
    <name>_glow.glb   lantern, coals, candle flames and rune-light, stored at
                      full brightness so the game can make them flicker

The anvil and the lectern stand where the hammer and the quill of the clips
come down.
"""
import bpy
import bmesh
import math
import os
import random
from mathutils import Vector, noise
from mathutils.bvhtree import BVHTree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "npcs")

# Palette, 0-255 display values; muted like the forest, the mage and the villages
EYE = (28, 22, 24)
WOOD = (104, 76, 50)
WOOD_DARK = (70, 52, 38)
WOOD_OLD = (92, 84, 72)
IRON = (58, 56, 60)
IRON_DARK = (40, 38, 42)
STONE = (98, 94, 92)
STONE_DARK = (66, 62, 64)
LEATHER = (96, 64, 40)
ROPE = (158, 130, 84)
SACK = (132, 112, 82)
BONE = (206, 196, 166)
PAPER = (214, 200, 166)
WAX = (196, 184, 150)
MUD = (62, 50, 38)
# Grete's cloth
CLOTH_GREEN, CLOTH_BLUE, CLOTH_VIOLET = (70, 120, 64), (60, 82, 140), (104, 62, 138)   # the gear colours
# glow (full brightness; the game dims and flickers them)
FLAME = (255, 176, 84)
FLAME_CORE = (255, 236, 170)
EMBER = (255, 110, 40)
RUNE = (190, 120, 255)
FIRE_LIGHT = (255, 150, 70)
RUNE_LIGHT = (170, 96, 255)


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def polar(a, r, z=0.0):
    return Vector((math.cos(a) * r, math.sin(a) * r, z))


def fib_sphere(n):
    out = []
    for i in range(n):
        z = 1 - (2 * i + 1) / n
        out.append(polar(i * 2.39996, math.sqrt(1 - z * z), z))
    return out


class Mesh:
    """Triangles, plus glow and lights."""

    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.seed = seed
        self.v = []
        self.f = []       # (a, b, c, color)
        self.g = []       # glow: (a, b, c, color)
        self.lights = []  # (position, color, reach)

    def u(self, a, b):
        return self.rng.uniform(a, b)

    def vert(self, p):
        self.v.append(Vector(p))
        return len(self.v) - 1

    def tri(self, a, b, c, col, glow=False):
        if glow:
            self.g.append((a, b, c, col))
        else:
            self.f.append((a, b, c, col))

    def quad(self, a, b, c, d, col, glow=False):
        self.tri(a, b, c, col, glow)
        self.tri(a, c, d, col, glow)

    def hull(self, pts, col, glow=False):
        bm = bmesh.new()
        for p in pts:
            bm.verts.new(p)
        res = bmesh.ops.convex_hull(bm, input=bm.verts)
        junk = {g for g in res["geom_interior"] + res["geom_unused"] if isinstance(g, bmesh.types.BMVert)}
        bmesh.ops.delete(bm, geom=list(junk), context="VERTS")
        bmesh.ops.triangulate(bm, faces=bm.faces)
        bm.verts.index_update()
        mid = sum((v.co for v in bm.verts), Vector()) / len(bm.verts)
        idx = [self.vert(v.co) for v in bm.verts]
        for f in bm.faces:
            a, b, c = f.verts
            if (b.co - a.co).cross(c.co - a.co).dot(a.co - mid) < 0:
                b, c = c, b
            self.tri(idx[a.index], idx[b.index], idx[c.index], col, glow)
        bm.free()

    def tube(self, pts, radii, sides, col, cap=None, glow=False, jitter=0.0):
        """Tapered tube along a polyline; a radius of 0 makes a point."""
        pts = [Vector(p) for p in pts]
        u = None
        rings = []
        for i, p in enumerate(pts):
            t = (pts[min(i + 1, len(pts) - 1)] - pts[max(i - 1, 0)]).normalized()
            if u is None:
                u = t.cross(Vector((0.0, 1.0, 0.0) if abs(t.y) < 0.9 else (1.0, 0.0, 0.0)))
            u = (u - t * u.dot(t)).normalized()
            w = t.cross(u)
            if radii[i] <= 0:
                rings.append([self.vert(p)])
                continue
            rings.append([self.vert(p + (u * math.cos(a) + w * math.sin(a)) * radii[i] * (1 + self.u(-jitter, jitter)))
                          for a in (math.tau * k / sides for k in range(sides))])
        for a, b in zip(rings, rings[1:]):
            for k in range(sides):
                n = (k + 1) % sides
                if len(b) == 1:
                    self.tri(a[k], a[n], b[0], col, glow)
                elif len(a) == 1:
                    self.tri(a[0], b[n], b[k], col, glow)
                else:
                    self.quad(a[k], a[n], b[n], b[k], col, glow)
        if cap and len(rings[-1]) > 1:
            c = self.vert(pts[-1])
            for k in range(sides):
                self.tri(rings[-1][k], rings[-1][(k + 1) % sides], c, cap, glow)
        if cap and len(rings[0]) > 1:
            c = self.vert(pts[0])
            for k in range(sides):
                self.tri(rings[0][(k + 1) % sides], rings[0][k], c, cap, glow)
        return rings

    def loft(self, rings, sides, col, cap_top=None, cap_bottom=None, phase=0.0):
        """A body of horizontal ellipses: (z, rx, ry, cx, cy), bottom to top."""
        loops = []
        for z, rx, ry, cx, cy in rings:
            loops.append([self.vert((cx + math.cos(a) * rx, cy + math.sin(a) * ry, z))
                          for a in (phase + math.tau * k / sides for k in range(sides))])
        for a, b in zip(loops, loops[1:]):
            for k in range(sides):
                n = (k + 1) % sides
                self.quad(a[k], a[n], b[n], b[k], col)
        if cap_top:
            z, _, _, cx, cy = rings[-1]
            c = self.vert((cx, cy, z))
            for k in range(sides):
                self.tri(loops[-1][k], loops[-1][(k + 1) % sides], c, cap_top)
        if cap_bottom:
            z, _, _, cx, cy = rings[0]
            c = self.vert((cx, cy, z))
            for k in range(sides):
                self.tri(loops[0][(k + 1) % sides], loops[0][k], c, cap_bottom)

    def blob(self, c, r, col, n=18, keep=None, glow=False):
        """Ellipsoid hull; keep(d) can drop directions to make a cap."""
        pts = []
        for d in fib_sphere(n):
            if keep and not keep(d):
                continue
            pts.append(Vector(c) + Vector((d.x * r[0], d.y * r[1], d.z * r[2])))
        if keep:
            pts.append(Vector(c))
        self.hull(pts, col, glow)

    def box(self, lo, hi, col, chamfer=0.01, jitter=0.0, glow=False):
        lo, hi = Vector(lo), Vector(hi)
        pts = []
        for sx in (0, 1):
            for sy in (0, 1):
                for sz in (0, 1):
                    corner = Vector((hi.x if sx else lo.x, hi.y if sy else lo.y, hi.z if sz else lo.z))
                    inward = Vector((-1 if sx else 1, -1 if sy else 1, -1 if sz else 1))
                    for axis in range(3):
                        p = corner.copy()
                        for other in range(3):
                            if other != axis:
                                p[other] += inward[other] * chamfer
                        pts.append(p + Vector((self.u(-jitter, jitter) for _ in range(3))))
        self.hull(pts, col, glow)

    def slab(self, corners, thick, col):
        """A thin panel through four points (an apron, a page), thick along its normal."""
        c = [Vector(p) for p in corners]
        n = (c[1] - c[0]).cross(c[3] - c[0]).normalized() * thick * 0.5
        self.hull([p + n for p in c] + [p - n for p in c], col)

    def bead(self, p, s, col, glow=False):
        self.blob(p, (s, s, s), col, n=6, glow=glow)

    def light(self, p, col, reach):
        self.lights.append((Vector(p), col, reach))


# ------------------------------------------------------------------ pieces

def lantern(m, base, height):
    """A pole with a hanging lantern; the flame is glow and lights the cart."""
    b = Vector(base)
    m.tube([b, b + Vector((0, 0, height))], [0.03, 0.025], 5, WOOD_DARK)
    top = b + Vector((0, 0, height))
    arm_end = top + Vector((0, -0.32, -0.02))
    m.tube([top, arm_end], [0.018, 0.018], 4, WOOD_DARK)
    hang = arm_end + Vector((0, 0, -0.18))
    m.tube([arm_end, hang], [0.006, 0.006], 3, IRON)
    m.box(hang + Vector((-0.07, -0.07, -0.02)), hang + Vector((0.07, 0.07, 0.01)), IRON_DARK)
    m.box(hang + Vector((-0.07, -0.07, -0.22)), hang + Vector((0.07, 0.07, -0.2)), IRON_DARK)
    for sx in (-1, 1):
        for sy in (-1, 1):
            p = hang + Vector((sx * 0.065, sy * 0.065, 0))
            m.tube([p, p + Vector((0, 0, -0.21))], [0.008, 0.008], 3, IRON_DARK)
    flame = hang + Vector((0, 0, -0.12))
    m.blob(flame, (0.035, 0.035, 0.06), FLAME, n=10, glow=True)
    m.blob(flame + Vector((0, 0, -0.01)), (0.018, 0.018, 0.03), FLAME_CORE, n=6, glow=True)
    m.light(flame, FIRE_LIGHT, 2.6)


def candle(m, base, h=0.12, r=0.022):
    b = Vector(base)
    m.tube([b, b + Vector((0, 0, h))], [r, r * 0.9], 6, WAX, cap=WAX)
    m.blob(b + Vector((0, 0, h + 0.03)), (0.012, 0.012, 0.03), FLAME, n=8, glow=True)
    m.light(b + Vector((0, 0, h + 0.04)), FIRE_LIGHT, 1.3)


def sack(m, c, s, col=SACK):
    c = Vector(c)
    m.blob(c, (0.18 * s, 0.15 * s, 0.2 * s), col, n=14)
    m.tube([c + Vector((0, 0, 0.17 * s)), c + Vector((0, 0, 0.27 * s))], [0.05 * s, 0.07 * s], 5, col)
    m.tube([c + Vector((0, 0, 0.19 * s)), c + Vector((0, 0, 0.21 * s))], [0.055 * s, 0.055 * s], 5, ROPE)


def barrel(m, c, h=0.55, r=0.2):
    c = Vector(c)
    m.loft([(c.z, r * 0.85, r * 0.85, c.x, c.y), (c.z + h * 0.5, r, r, c.x, c.y), (c.z + h, r * 0.85, r * 0.85, c.x, c.y)],
           10, WOOD, cap_top=WOOD_DARK, cap_bottom=WOOD_DARK)
    for z in (0.12, 0.88):
        rr = r * (0.88 + 0.1 * (1 - abs(z - 0.5) * 2))
        m.loft([(c.z + h * z - 0.02, rr + 0.006, rr + 0.006, c.x, c.y), (c.z + h * z + 0.02, rr + 0.006, rr + 0.006, c.x, c.y)], 10, IRON)


def book(m, lo, hi, col):
    m.box(lo, hi, col, chamfer=0.006)
    lo, hi = Vector(lo), Vector(hi)
    m.box((lo.x + 0.008, lo.y - 0.002, lo.z + 0.008), (hi.x - 0.004, hi.y - 0.008, hi.z - 0.008), PAPER, chamfer=0.002)


# ---------------------------------------------------------------- settlers

def pedlar():
    """Grete, the pedlar: her handcart behind her."""
    m = Mesh(11)
    # the handcart behind her
    cy = 0.95
    m.box((-0.62, cy - 0.42, 0.5), (0.62, cy + 0.42, 0.58), WOOD)
    for sx in (-1, 1):
        m.box((sx * 0.62 - 0.03, cy - 0.42, 0.58), (sx * 0.62 + 0.03, cy + 0.42, 0.78), WOOD_DARK)
        m.tube([(sx * 0.7, cy, 0.36), (sx * 0.66, cy, 0.36)], [0.36, 0.36], 12, WOOD_DARK, cap=WOOD)
        m.tube([(sx * 0.72, cy, 0.36), (sx * 0.64, cy, 0.36)], [0.06, 0.06], 6, IRON, cap=IRON)
    m.box((-0.62, cy + 0.39, 0.58), (0.62, cy + 0.45, 0.78), WOOD_DARK)
    for sx in (-1, 1):   # the shafts, resting on the ground
        m.tube([(sx * 0.35, cy + 0.42, 0.54), (sx * 0.38, cy + 1.45, 0.05)], [0.035, 0.03], 5, WOOD)
    barrel(m, (-0.36, cy + 0.12, 0.58), 0.5, 0.18)
    m.box((0.02, cy - 0.05, 0.58), (0.4, cy + 0.32, 0.86), WOOD_OLD, chamfer=0.015)
    sack(m, (0.36, cy - 0.22, 0.76), 0.9)
    for i, col in enumerate((CLOTH_GREEN, CLOTH_BLUE, CLOTH_VIOLET)):   # bolts of cloth: the gear colours
        y = cy - 0.3 + i * 0.13
        m.tube([(-0.5, y, 0.66), (-0.05, y, 0.66)], [0.06, 0.06], 7, col, cap=mix(col, (0, 0, 0), 0.3))
    for i in range(3):   # pots hanging from the side
        x = -0.4 + i * 0.32
        m.tube([(x, cy - 0.45, 0.78), (x, cy - 0.47, 0.66)], [0.005, 0.005], 3, ROPE)
        m.loft([(0.53, 0.05, 0.05, x, cy - 0.47), (0.6, 0.07, 0.07, x, cy - 0.47), (0.66, 0.06, 0.06, x, cy - 0.47)], 7, IRON, cap_bottom=IRON)
    lantern(m, (0.62, cy - 0.38, 0.78), 1.2)
    sack(m, (-0.55, 0.3, 0.16), 0.95, mix(SACK, MUD, 0.2))
    m.box((0.38, 0.22, 0.0), (0.7, 0.52, 0.3), WOOD_OLD, chamfer=0.02)   # a crate on the ground
    m.blob((0.54, 0.37, 0.33), (0.09, 0.09, 0.05), (150, 56, 40), n=10)  # apples on it
    m.blob((0.48, 0.32, 0.35), (0.04, 0.04, 0.04), (150, 120, 50), n=8)
    return m


def runesmith():
    """Bertolt, the runesmith: the anvil under his hammer, the hearth behind him."""
    m = Mesh(23)
    # the anvil on its stump, under the hammer
    ax, ay = 0.22, -0.64
    m.loft([(0.0, 0.24, 0.22, ax, ay), (0.62, 0.2, 0.19, ax, ay), (0.70, 0.21, 0.2, ax, ay)], 9, WOOD_DARK, cap_top=WOOD)
    m.box((ax - 0.1, ay - 0.08, 0.70), (ax + 0.1, ay + 0.08, 0.80), IRON_DARK)
    m.box((ax - 0.06, ay - 0.05, 0.80), (ax + 0.06, ay + 0.05, 1.00), IRON_DARK)
    m.box((ax - 0.2, ay - 0.09, 1.00), (ax + 0.16, ay + 0.09, 0.98), IRON, chamfer=0.015)
    m.hull([Vector((ax - 0.2, ay - 0.06, 0.90)), Vector((ax - 0.2, ay + 0.06, 0.90)), Vector((ax - 0.2, ay - 0.07, 0.98)),
            Vector((ax - 0.2, ay + 0.07, 0.98)), Vector((ax - 0.38, ay, 0.97))], IRON)   # the horn
    m.box((ax - 0.04, ay - 0.03, 0.98), (ax + 0.06, ay + 0.03, 1.00), mix(RUNE, IRON, 0.65))   # a rune blank on it
    # the hearth behind him: fieldstone, a bed of coals, a hood
    hx, hy = 0.05, 0.85
    for i in range(14):
        a = i / 14 * math.tau
        p = Vector((hx + math.cos(a) * 0.45, hy + math.sin(a) * 0.34, 0.0))
        m.box(p + Vector((-0.1, -0.09, 0)), p + Vector((0.1, 0.09, m.u(0.52, 0.62))), mix(STONE, STONE_DARK, m.u(0, 0.6)),
              chamfer=0.03, jitter=0.015)
    m.box((hx - 0.4, hy - 0.3, 0.0), (hx + 0.4, hy + 0.3, 0.48), STONE_DARK, chamfer=0.03)
    for i in range(9):
        p = Vector((hx + m.u(-0.25, 0.25), hy + m.u(-0.18, 0.18), 0.5))
        m.blob(p, (0.07, 0.06, 0.04), EMBER if i % 3 else FLAME, n=6, glow=True)
    m.light((hx, hy, 0.65), FIRE_LIGHT, 2.4)
    for sx in (-1, 1):
        m.tube([(hx + sx * 0.38, hy + 0.25, 0.55), (hx + sx * 0.3, hy + 0.2, 1.45)], [0.03, 0.03], 5, IRON_DARK)
    m.hull([Vector((hx - 0.45, hy - 0.2, 1.4)), Vector((hx + 0.45, hy - 0.2, 1.4)), Vector((hx - 0.45, hy + 0.35, 1.4)),
            Vector((hx + 0.45, hy + 0.35, 1.4)), Vector((hx - 0.12, hy + 0.12, 1.95)), Vector((hx + 0.12, hy + 0.12, 1.95)),
            Vector((hx - 0.12, hy + 0.28, 1.95)), Vector((hx + 0.12, hy + 0.28, 1.95))], IRON_DARK)
    m.tube([(hx, hy + 0.2, 1.95), (hx, hy + 0.2, 2.45)], [0.1, 0.09], 6, IRON_DARK)
    # bellows beside it
    m.hull([Vector((hx + 0.5, hy - 0.1, 0.25)), Vector((hx + 0.95, hy - 0.2, 0.28)), Vector((hx + 0.95, hy + 0.2, 0.28)),
            Vector((hx + 0.5, hy + 0.1, 0.35)), Vector((hx + 0.95, hy, 0.48))], LEATHER)
    # a rack of rune stones that hum in the dark
    rx, ry = -0.85, 0.45
    for sx in (-1, 1):
        m.tube([(rx + sx * 0.32, ry, 0.0), (rx + sx * 0.32, ry, 1.25)], [0.035, 0.03], 5, WOOD_DARK)
    m.tube([(rx - 0.36, ry, 1.2), (rx + 0.36, ry, 1.2)], [0.03, 0.03], 5, WOOD_DARK)
    for i in range(3):
        x = rx - 0.2 + i * 0.2
        m.tube([(x, ry, 1.18), (x, ry, 0.98)], [0.004, 0.004], 3, ROPE)
        s = Vector((x, ry, 0.9))
        m.box(s + Vector((-0.06, -0.03, -0.08)), s + Vector((0.06, 0.03, 0.08)), STONE_DARK, chamfer=0.02, jitter=0.008)
        m.box(s + Vector((-0.012, -0.036, -0.05)), s + Vector((0.012, -0.03, 0.05)), RUNE, chamfer=0.0, glow=True)
        m.light(s + Vector((0, -0.08, 0)), RUNE_LIGHT, 0.6)
    barrel(m, (-0.95, -0.15, 0.0), 0.45, 0.2)   # the quench tub
    m.loft([(0.44, 0.17, 0.17, -0.95, -0.15), (0.445, 0.17, 0.17, -0.95, -0.15)], 10, (40, 46, 52), cap_top=(44, 52, 60))
    return m


def chronicler():
    """Brother Anselm: a lectern to write at by candlelight."""
    m = Mesh(37)
    # the lectern in front of him
    lx, ly = -0.05, -0.51
    m.tube([(lx, ly, 0.0), (lx, ly, 1.0)], [0.06, 0.05], 6, WOOD_DARK)
    for i in range(3):
        a = i / 3 * math.tau + 0.4
        m.tube([(lx, ly, 0.12), (lx + math.cos(a) * 0.28, ly + math.sin(a) * 0.28, 0.0)], [0.03, 0.025], 4, WOOD_DARK)
    m.slab([(lx - 0.28, ly - 0.2, 1.18), (lx + 0.28, ly - 0.2, 1.18), (lx + 0.28, ly + 0.14, 1.02), (lx - 0.28, ly + 0.14, 1.02)], 0.03, WOOD)
    m.slab([(lx - 0.25, ly - 0.17, 1.19), (lx - 0.01, ly - 0.17, 1.185), (lx - 0.01, ly + 0.11, 1.05), (lx - 0.25, ly + 0.11, 1.055)], 0.012, PAPER)
    m.slab([(lx + 0.01, ly - 0.17, 1.185), (lx + 0.25, ly - 0.17, 1.19), (lx + 0.25, ly + 0.11, 1.055), (lx + 0.01, ly + 0.11, 1.05)], 0.012, PAPER)
    for i in range(5):   # lines of writing
        z = 1.062 + i * 0.022
        y = ly + 0.075 - i * 0.045
        for x0 in (lx - 0.22, lx + 0.04):
            m.slab([(x0, y, z + 0.012), (x0 + 0.17, y, z + 0.012), (x0 + 0.17, y - 0.008, z + 0.016), (x0, y - 0.008, z + 0.016)], 0.004, (60, 46, 40))
    candle(m, (lx + 0.24, ly - 0.16, 1.17), 0.1, 0.02)
    # books and a skull at his side, a chest behind
    bx, by = 0.55, -0.1
    cols = ((70, 34, 30), (42, 52, 44), (60, 50, 70), (86, 70, 46))
    z = 0.0
    for i, c in enumerate(cols):
        h = m.u(0.05, 0.08)
        t = m.u(-0.2, 0.2)
        dx, dy = math.cos(t) * 0.16, math.sin(t) * 0.12
        book(m, (bx - 0.16, by - 0.12, z), (bx + 0.16, by + 0.12, z + h), c)
        z += h
    m.blob((bx, by, z + 0.08), (0.075, 0.09, 0.08), BONE, n=16)
    for sx in (-1, 1):
        m.bead((bx + sx * 0.03, by - 0.08, z + 0.09), 0.018, EYE)
    m.box((bx - 0.04, by - 0.09, z + 0.0), (bx + 0.04, by - 0.03, z + 0.04), BONE)
    candle(m, (bx, by, z + 0.15), 0.08, 0.018)
    m.box((-0.5, 0.45, 0.0), (0.4, 0.9, 0.42), WOOD_OLD, chamfer=0.02)   # chest
    m.box((-0.52, 0.43, 0.4), (0.42, 0.92, 0.48), WOOD_DARK, chamfer=0.02)
    for x in (-0.35, 0.25):
        m.box((x - 0.02, 0.42, 0.0), (x + 0.02, 0.93, 0.49), IRON)
    candle(m, (-0.2, 0.7, 0.48), 0.14, 0.025)
    candle(m, (-0.05, 0.65, 0.48), 0.09, 0.02)
    m.box((-0.95, 0.0, 0.0), (-0.7, 0.3, 0.05), (34, 30, 30))   # a slate on the ground
    return m


SETTLERS = {"pedlar": pedlar, "runesmith": runesmith, "chronicler": chronicler}


# ------------------------------------------------------------------- bake

def bake(m):
    """One display colour per face: sky light, occlusion (all of it and the ground), and the fire's light."""
    g = len(m.v)
    verts = m.v + [Vector(p) for p in ((-40, -40, 0), (40, -40, 0), (40, 40, 0), (-40, 40, 0))]
    bvh = BVHTree.FromPolygons(verts, [f[:3] for f in m.f] + [(g, g + 1, g + 2), (g, g + 2, g + 3)])
    reach = 0.6
    rng = random.Random(m.seed * 7 + 1)
    dirs = fib_sphere(40)
    key = Vector((-0.45, -0.55, 0.7)).normalized()
    out = []
    for a, b, c, col in m.f:
        pa, pb, pc = m.v[a], m.v[b], m.v[c]
        n = (pb - pa).cross(pc - pa)
        n = n.normalized() if n.length > 1e-12 else Vector((0, 0, 1))
        mid = (pa + pb + pc) / 3
        p = Vector((mid.x, mid.y, max(mid.z, 0.01))) + n * 0.004
        hits = total = 0.0
        for d in dirs:
            w = d.dot(n)
            if w <= 0.05:
                continue
            total += w
            hit = bvh.ray_cast(p, d, reach)
            if hit[0] is not None:
                hits += w * (1 - 0.6 * hit[3] / reach)
        ao = 1 - 0.7 * hits / total if total else 1.0
        k = (0.62 + 0.32 * n.z + 0.22 * max(0.0, n.dot(key))) * ao * rng.uniform(0.95, 1.05)
        lit = [x * k for x in col]
        for lp, lc, lr in m.lights:
            to = lp - mid
            dist = to.length
            if dist > lr:
                continue
            facing = max(0.0, n.dot(to / max(dist, 1e-6))) * 0.8 + 0.2
            if dist > 0.1 and bvh.ray_cast(p, to / dist, dist - 0.05)[0] is not None:
                facing *= 0.3
            t = (1 - dist / lr) ** 2 * facing * 0.6
            lit = [x + (y - x) * t * 0.55 + y * t * 0.2 for x, y in zip(lit, lc)]
        out.append(mix(lit, (26, 22, 30), 0.25 * (1 - ao)))
    return out


def shade_glow(m):
    rng = random.Random(m.seed * 11 + 3)
    out = []
    for a, b, c, col in m.g:
        pa, pb, pc = m.v[a], m.v[b], m.v[c]
        n = (pb - pa).cross(pc - pa)
        n = n.normalized() if n.length > 1e-12 else Vector((0, 0, 1))
        k = 0.8 + 0.2 * abs(n.z)
        out.append(tuple(x * k * rng.uniform(0.94, 1.0) for x in col))
    return out


def make_material(name, show_colors, emissive=False):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (1, 1, 1, 1)
    bsdf.inputs["Roughness"].default_value = 1.0
    if show_colors:
        attr = nt.nodes.new("ShaderNodeVertexColor")
        attr.layer_name = "Color"
        gamma = nt.nodes.new("ShaderNodeGamma")
        gamma.inputs[1].default_value = 2.2
        nt.links.new(attr.outputs[0], gamma.inputs[0])
        nt.links.new(gamma.outputs[0], bsdf.inputs["Base Color"])
        if emissive:
            nt.links.new(gamma.outputs[0], bsdf.inputs["Emission Color"])
            bsdf.inputs["Emission Strength"].default_value = 2.0
    return mat


def to_object(name, verts, tris, colors, mat):
    used = sorted({i for t in tris for i in t})
    remap = {old: new for new, old in enumerate(used)}
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(verts[i]) for i in used], [], [tuple(remap[i] for i in t) for t in tris])
    layer = me.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
    for poly, c in zip(me.polygons, colors):
        for li in poly.loop_indices:
            layer.data[li].color = (*(min(1.0, max(0.0, x / 255)) for x in c), 1.0)
    me.color_attributes.active_color = layer
    me.materials.append(mat)
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


def export(ob, path):
    bpy.ops.object.select_all(action="DESELECT")
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_yup=True,
                              export_animations=False, export_vertex_color="ACTIVE", export_texcoords=False)


README = """# Camp settlers

Where the people who settle at the spawn camp work (src/sim/camp_npc.h), drawn
by `src/render/npc_render.c`. They themselves are in `assets/people`.
Generated by `tools/gen_npc_assets.py`; change the script and run it again
instead of editing the files:

```
blender -b --factory-startup --python-exit-code 1 -P tools/gen_npc_assets.py
```

- Metres, Y up; the settler stands at the origin and looks along +Z.
- Two files per settler: `_place` (cart, anvil and hearth, lectern) and
  `_glow` (flames, coals, rune-light at full brightness, dimmed and flickered
  by the game).
- Display vertex colours, light and occlusion baked in, no textures.
- `npcs.blend` holds the set for viewing in Blender.

| Settler | Triangles (place + glow) |
| --- | --- |
"""


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0
    os.makedirs(OUT, exist_ok=True)
    view, glow_view = make_material("npc_view", True), make_material("npc_glow_view", True, True)
    plain = make_material("npc", False)
    rows = []
    for i, (name, build) in enumerate(SETTLERS.items()):
        m = build()
        for part, tris, colors, shown in (("place", m.f, bake(m), view), ("glow", m.g, shade_glow(m), glow_view)):
            ob = to_object("%s_%s" % (name, part), m.v, [f[:3] for f in tris], colors, plain)
            export(ob, os.path.join(OUT, ob.name + ".glb"))
            ob.data.materials[0] = shown
            ob.location.x = i * 2.6
        print("SETTLER %-11s %d + %d tris" % (name, len(m.f), len(m.g)))
        rows.append("| `%s` | %d + %d |\n" % (name, len(m.f), len(m.g)))
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "npcs.blend"), compress=True)
    with open(os.path.join(OUT, "README.md"), "w", newline="\n") as f:
        f.write(README + "".join(rows))


if __name__ == "__main__":
    main()
