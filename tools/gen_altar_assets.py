"""Generates the rune altars in assets/altars.

    blender -b --factory-startup --python-exit-code 1 -P tools/gen_altar_assets.py

Same conventions as tools/gen_forest_assets.py: metres, origin on the ground,
one mesh and one material per file, light and occlusion baked into display
vertex colours. Each altar comes as two files:

    <name>.glb       the stone, wood, wax and bone
    <name>_glow.glb  the rune-light: carved glyphs, crystals, eyes and flames

so the game can pulse the glow on its own. The violet glow is also baked into
the stone around it, which makes the altars read as lit from within.
"""
import bpy
import bmesh
import math
import os
import random
from mathutils import Vector, noise
from mathutils.bvhtree import BVHTree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "altars")

# Palette, 0-255 display values, next to the forest set's ROCK and MOSS
STONE = (98, 94, 92)
STONE_DARK = (66, 62, 64)
STONE_WARM = (112, 98, 86)
MOSS = (64, 76, 40)
WAX = (196, 184, 150)
WAX_OLD = (150, 132, 104)
CLOTH = (88, 22, 30)
BONE = (196, 186, 156)
HORN = (118, 98, 78)
WOOD_DEAD = (78, 68, 60)
IRON = (52, 48, 50)
# glow parts are stored at full brightness; the game dims them with the pulse
RUNE = (206, 140, 255)
CRYSTAL = (168, 96, 255)
CRYSTAL_CORE = (220, 170, 255)
FLAME = (255, 176, 84)
FLAME_CORE = (255, 236, 170)
EYE = (190, 120, 255)
LIGHT = (170, 96, 255)    # what the glow throws on the stone

OCTA = ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1))

# Rune glyphs, strokes in a 1 x 1.6 box (x right, y up), loosely Elder Futhark.
GLYPHS = (
    ((0.0, 0.0, 0.0, 1.6), (0.0, 1.6, 0.8, 1.1), (0.0, 1.1, 0.8, 0.6)),          # ansuz
    ((0.0, 0.0, 0.0, 1.6), (0.0, 1.6, 0.8, 1.2), (0.8, 1.2, 0.0, 0.8)),          # thurisaz
    ((0.4, 0.0, 0.4, 1.6), (0.4, 1.0, 0.0, 1.5), (0.4, 1.0, 0.8, 1.5)),          # algiz
    ((0.0, 0.0, 0.0, 1.6), (0.8, 0.0, 0.8, 1.6), (0.0, 1.6, 0.8, 0.0)),          # hagalaz-ish
    ((0.0, 0.2, 0.8, 1.4), (0.8, 0.2, 0.0, 1.4)),                                # gebo
    ((0.4, 0.0, 0.4, 1.6), (0.0, 0.5, 0.8, 1.1)),                                # nauthiz
    ((0.0, 1.6, 0.8, 0.8), (0.8, 0.8, 0.0, 0.0), (0.0, 1.6, 0.0, 0.0)),          # kenaz, tall
    ((0.4, 0.0, 0.4, 1.6), (0.4, 1.6, 0.0, 1.1), (0.4, 1.6, 0.8, 1.1)),          # tiwaz
    ((0.0, 0.0, 0.4, 0.8), (0.4, 0.8, 0.8, 0.0), (0.4, 0.8, 0.4, 1.6)),          # inverted algiz
    ((0.0, 0.0, 0.0, 1.6), (0.0, 1.6, 0.8, 1.2), (0.8, 1.2, 0.0, 0.8), (0.0, 0.8, 0.8, 0.0)),  # raidho
)


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def polar(a, r, z=0.0):
    return Vector((math.cos(a) * r, math.sin(a) * r, z))


class Mesh:
    """Triangles in two sets, stone and glow, plus the lights the glow throws."""

    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.seed = seed
        self.v = []
        self.f = []       # stone: (a, b, c, color, moss)
        self.g = []       # glow:  (a, b, c, color)
        self.lights = []  # (position, color, reach)

    def u(self, a, b):
        return self.rng.uniform(a, b)

    def vert(self, p):
        self.v.append(Vector(p))
        return len(self.v) - 1

    def tri(self, a, b, c, col, moss=0.0, glow=False):
        if glow:
            self.g.append((a, b, c, col))
        else:
            self.f.append((a, b, c, col, moss))

    def quad(self, a, b, c, d, col, moss=0.0, glow=False):
        self.tri(a, b, c, col, moss, glow)
        self.tri(a, c, d, col, moss, glow)

    def hull(self, pts, col, moss=0.0, glow=False):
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
            self.tri(idx[a.index], idx[b.index], idx[c.index], col, moss, glow)
        bm.free()

    def tube(self, pts, radii, sides, col, jitter=0.0, moss=0.0, cap=None, glow=False):
        """Tapered tube along a polyline; a radius of 0 makes a point."""
        pts = [Vector(p) for p in pts]
        u = None
        rings = []
        phase = self.u(0, math.tau)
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
                          for a in (phase + math.tau * k / sides for k in range(sides))])
        for a, b in zip(rings, rings[1:]):
            for k in range(sides):
                n = (k + 1) % sides
                if len(b) == 1:
                    self.tri(a[k], a[n], b[0], col, moss, glow)
                elif len(a) == 1:
                    self.tri(a[0], b[n], b[k], col, moss, glow)
                else:
                    self.quad(a[k], a[n], b[n], b[k], col, moss, glow)
        if cap and len(rings[-1]) > 1:
            c = self.vert(pts[-1])
            for k in range(sides):
                self.tri(rings[-1][k], rings[-1][(k + 1) % sides], c, cap, 0.0, glow)
        return rings

    def block(self, lo, hi, col, chamfer=0.04, jitter=0.02, moss=0.0, taper=0.0, glow=False):
        """A chipped, chamfered stone block between two corners. taper shrinks the top."""
        lo, hi = Vector(lo), Vector(hi)
        pts = []
        for sx in (0, 1):
            for sy in (0, 1):
                for sz in (0, 1):
                    corner = Vector((hi.x if sx else lo.x, hi.y if sy else lo.y, hi.z if sz else lo.z))
                    inward = Vector((-1 if sx else 1, -1 if sy else 1, -1 if sz else 1))
                    if sz:
                        corner.x += inward.x * taper
                        corner.y += inward.y * taper
                    for axis in range(3):  # one point per face of the corner, cut back
                        p = corner.copy()
                        for other in range(3):
                            if other != axis:
                                p[other] += inward[other] * chamfer * self.u(0.6, 1.4)
                        pts.append(p + Vector((self.u(-jitter, jitter) for _ in range(3))))
        self.hull(pts, col, moss, glow)

    def bead(self, p, s, col, squash=1.0, glow=False):
        self.hull([Vector(p) + Vector((x * s, y * s, z * s * squash)) for x, y, z in OCTA], col, 0.0, glow)

    def rock(self, c, size, col=STONE, moss=0.0, n=20):
        pts = []
        turn = self.u(0, math.tau)
        for i in range(n):
            z = 1 - (2 * i + 1) / n
            d = polar(turn + i * 2.39996 + self.u(-0.35, 0.35), math.sqrt(1 - z * z), z + self.u(-0.12, 0.12))
            d = Vector([math.copysign(abs(x) ** 0.75, x) for x in d]) * self.u(0.86, 1.05)
            pts.append(Vector(c) + Vector((d.x * size[0], d.y * size[1], max(d.z, -0.5) * size[2])))
        self.hull(pts, mix(col, STONE_DARK, self.u(0, 0.35)), moss)

    def light(self, p, col=LIGHT, reach=1.6):
        self.lights.append((Vector(p), col, reach))


# ------------------------------------------------------------------- parts

def glyph(m, k, origin, right, up, size, width=0.022, lift=0.006):
    """Carves rune k into a face: thin glowing strokes standing just off it."""
    origin, right, up = Vector(origin), Vector(right).normalized(), Vector(up).normalized()
    out = right.cross(up)
    for x0, y0, x1, y1 in GLYPHS[k % len(GLYPHS)]:
        a = origin + right * (x0 - 0.4) * size + up * (y0 - 0.8) * size
        b = origin + right * (x1 - 0.4) * size + up * (y1 - 0.8) * size
        along = (b - a).normalized()
        side = along.cross(out).normalized() * width / 2
        a, b = a - along * width * 0.4, b + along * width * 0.4
        q = [m.vert(p + out * lift) for p in (a - side, b - side, b + side, a + side)]
        m.quad(q[0], q[1], q[2], q[3], RUNE, glow=True)
        m.quad(q[3], q[2], q[1], q[0], RUNE, glow=True)


def rune_band(m, start, k0, count, right, up, size, gap):
    right = Vector(right).normalized()
    for i in range(count):
        glyph(m, k0 + i, Vector(start) + right * i * (size * 0.8 + gap), right, up, size)


def rune_ring(m, c, r, segs, z):
    """A carved circle on a horizontal surface, broken into short arcs."""
    c = Vector(c)
    up = Vector((0, 0, 1))
    for i in range(segs):
        a0 = math.tau * (i + 0.12) / segs
        a1 = math.tau * (i + 0.88) / segs
        for r0, r1 in ((r - 0.012, r + 0.012),):
            for j in range(3):
                t0 = a0 + (a1 - a0) * j / 3
                t1 = a0 + (a1 - a0) * (j + 1) / 3
                q = [m.vert(c + polar(t, rr, z - c.z + 0.004)) for t, rr in ((t0, r0), (t1, r0), (t1, r1), (t0, r1))]
                m.quad(q[0], q[1], q[2], q[3], RUNE, glow=True)
        # a tick between the arcs, pointing in
        t = math.tau * i / segs
        q = [m.vert(c + polar(t + s, rr, z - c.z + 0.004)) for s, rr in ((-0.03, r * 0.72), (0.03, r * 0.72), (0.03, r), (-0.03, r))]
        m.quad(q[0], q[1], q[2], q[3], RUNE, glow=True)


def candle(m, p, h, r=0.035, lit=True, old=False):
    p = Vector(p)
    wax = WAX_OLD if old else WAX
    m.tube([p, p + Vector((0, 0, h * 0.7)), p + Vector((m.u(-0.004, 0.004), m.u(-0.004, 0.004), h))],
           [r * 1.05, r, r * 0.95], 6, wax, cap=mix(wax, (255, 255, 255), 0.15))
    for _ in range(int(h * 30)):  # drips
        a = m.u(0, math.tau)
        z = m.u(0.15, 0.95) * h
        m.bead(p + polar(a, r * 0.95, z), r * m.u(0.25, 0.45), wax, squash=2.2)
    m.bead(p, r * 1.7, wax, squash=0.35)  # the pool at its foot
    top = p + Vector((0, 0, h))
    m.tube([top, top + Vector((0, 0, 0.02))], [0.003, 0.003], 3, (30, 26, 24))
    if lit:
        f = top + Vector((0, 0, 0.02))
        m.hull([f + Vector((x * 0.018, y * 0.018, 0)) for x, y, _ in OCTA[:4]]
               + [f + Vector((0, 0, 0.075)), f + Vector((0, 0, -0.008))], FLAME, glow=True)
        m.bead(f + Vector((0, 0, 0.02)), 0.009, FLAME_CORE, squash=1.8, glow=True)
        m.light(f, FLAME, 0.9)


def candle_cluster(m, c, n, base_h):
    c = Vector(c)
    for i in range(n):
        a = m.u(0, math.tau)
        rr = 0 if i == 0 else m.u(0.05, 0.1)
        candle(m, c + polar(a, rr), base_h * (1.0 if i == 0 else m.u(0.4, 0.8)), m.u(0.026, 0.04), lit=m.rng.random() < 0.8)


def crystal(m, base, height, radius, tilt, sides=6, core=False):
    """A hexagonal prism with a pointed top, leaning by tilt (x, y)."""
    base = Vector(base)
    axis = Vector((tilt[0], tilt[1], 1)).normalized()
    u = axis.cross(Vector((1, 0, 0))).normalized()
    w = axis.cross(u)
    ph = m.u(0, math.tau)
    pts = []
    for k in range(sides):
        a = ph + math.tau * k / sides
        d = (u * math.cos(a) + w * math.sin(a)) * radius * m.u(0.85, 1.1)
        pts += [base + d * 0.8 - axis * 0.05, base + d + axis * height * 0.72]
    pts.append(base + axis * height)
    pts.append(base - axis * 0.06)
    m.hull(pts, CRYSTAL_CORE if core else CRYSTAL, glow=True)


def skull(m, p, s, facing, eyes=True):
    """A small human skull looking along facing (an angle in the ground plane)."""
    p = Vector(p)
    fwd = polar(facing, 1)
    side = polar(facing + math.pi / 2, 1)
    up = Vector((0, 0, 1))
    pts = []
    for i in range(18):
        z = 1 - (2 * i + 1) / 18
        d = polar(i * 2.39996, math.sqrt(1 - z * z), z)
        pts.append(p + (side * d.x * 0.85 + fwd * d.y * 1.05 + up * (d.z * 0.9 + 0.35)) * s)
    m.hull(pts, BONE)
    # face and jaw
    m.hull([p + (side * x + fwd * y + up * z) * s for x in (-0.55, 0.55) for y in (0.55, 0.95) for z in (-0.45, 0.15)], BONE)
    m.hull([p + (side * x + fwd * y + up * z) * s for x in (-0.42, 0.42) for y in (0.45, 0.85) for z in (-0.75, -0.5)],
           mix(BONE, STONE_DARK, 0.2))
    for sx in (-1, 1):
        e = p + (side * sx * 0.33 + fwd * 0.93 + up * 0.12) * s
        m.bead(e, s * 0.22, (24, 20, 24), squash=0.9)
        if eyes:
            m.bead(e + fwd * s * 0.12, s * 0.09, EYE, glow=True)
            m.light(e + fwd * 0.05, EYE, 0.5)


def brazier(m, p, r, h):
    """An iron fire bowl on three legs, burning with rune-fire."""
    p = Vector(p)
    for k in range(3):
        a = k * math.tau / 3 + 0.5
        m.tube([p + polar(a, r * 1.15, 0), p + polar(a, r * 0.8, h * 0.5), p + polar(a, r * 0.55, h)],
               [0.018, 0.016, 0.014], 4, IRON)
    top = p + Vector((0, 0, h))
    m.tube([top - Vector((0, 0, 0.1)), top - Vector((0, 0, 0.06)), top, top + Vector((0, 0, 0.02))],
           [r * 0.3, r * 0.75, r, r * 1.05], 8, IRON, 0.03, cap=(20, 14, 22))
    for k in range(4):  # coals
        m.bead(top + polar(k * 1.7, r * 0.45, 0.025), r * 0.25, (60, 30, 70))
    for k in range(7):  # flame tongues
        a = k * 2.39996
        rr = 0 if k == 0 else r * m.u(0.35, 0.7)
        base = top + polar(a, rr, 0.02)
        tall = (0.42 if k == 0 else m.u(0.15, 0.28))
        tip = base + Vector((m.u(-0.04, 0.04), m.u(-0.04, 0.04), tall))
        wid = r * (0.4 if k == 0 else 0.25)
        m.hull([base + polar(a + i * math.tau / 4, wid, 0) for i in range(4)] + [tip], CRYSTAL if k else CRYSTAL_CORE, glow=True)
    m.light(top + Vector((0, 0, 0.2)), LIGHT, 2.0)


def bones(m, c, n, spread):
    c = Vector(c)
    for _ in range(n):
        a = m.u(0, math.tau)
        mid = c + polar(m.u(0, math.tau), m.u(0, spread))
        half = polar(a, m.u(0.08, 0.16))
        r = m.u(0.012, 0.02)
        m.tube([mid - half, mid + half], [r, r], 5, BONE)
        for end in (mid - half, mid + half):
            m.bead(end, r * 1.8, BONE, squash=0.8)


def cloth(m, x0, x1, y_back, y_front, top, drop, col=CLOTH):
    """A tattered runner over the slab, hanging down the front."""
    cols = 5
    rows = [(y_back, top), (y_front - 0.01, top), (y_front - 0.025, top - 0.04)]
    rows += [(y_front - 0.03 - 0.015 * t, top - 0.04 - drop * t) for t in (0.35, 0.7, 1.0)]
    grid = []
    for ri, (y, z) in enumerate(rows):
        line = []
        for ci in range(cols + 1):
            x = x0 + (x1 - x0) * ci / cols
            zz = z
            if ri == len(rows) - 1:
                zz -= m.u(0, drop * 0.45)  # ragged hem
            line.append(m.vert((x + m.u(-0.01, 0.01), y + (m.u(-0.012, 0.012) if ri > 2 else 0), zz)))
        grid.append(line)
    tones = [mix(col, (40, 10, 16), m.u(0, 0.25)) for _ in range(cols)]
    for ri, (a, b) in enumerate(zip(grid, grid[1:])):
        for ci in range(cols):
            tone = mix(tones[ci], (30, 8, 12), ri * 0.08)
            m.quad(b[ci], b[ci + 1], a[ci + 1], a[ci], tone)


def dais(m, r_low, r_high):
    """Two worn octagonal steps of separate slabs, sunk into the ground."""
    for ring, (r0, r1, z0, z1) in enumerate(((r_high * 0.98, r_low, -0.35, 0.12), (0.0, r_high, 0.0, 0.28))):
        n = 8
        for i in range(n):
            if ring == 0 and m.rng.random() < 0.12:
                continue  # a slab long gone
            a0 = math.tau * i / n + 0.02
            a1 = math.tau * (i + 1) / n - 0.02
            top = z1 - m.u(0, 0.05)
            pts = []
            for a in (a0, a1):
                for r in (r0 * 0.98 if r0 else 0.0, r1 * m.u(0.96, 1.03)):
                    for z, shrink in ((z0, 1.0), (top, 0.97)):
                        pts.append(polar(a, r * shrink, z) + Vector((m.u(-0.015, 0.015), m.u(-0.015, 0.015), 0)))
            m.hull(pts, mix(STONE, STONE_DARK, m.u(0.1, 0.5)), moss=0.55 if ring == 0 else 0.3)
    # rubble round the foot
    for _ in range(9):
        a = m.u(0, math.tau)
        s = m.u(0.08, 0.2)
        m.rock(polar(a, r_low + m.u(0.05, 0.4), 0.0), (s, s * 0.8, s * 0.6), moss=0.5)


# ---------------------------------------------------------------- altars

def altar_body(m, w, d, h, z0, slab_w, slab_d, slab_h, split=False):
    """The block and its overhanging slab. Returns the slab's top height."""
    if split:
        m.block((-w / 2, -d / 2, z0), (-0.03, d / 2, z0 + h), STONE_WARM, 0.05, 0.025, 0.35, 0.03)
        m.block((0.03, -d / 2, z0), (w / 2, d / 2, z0 + h * 0.96), STONE_WARM, 0.05, 0.025, 0.35, 0.03)
    else:
        m.block((-w / 2, -d / 2, z0), (w / 2, d / 2, z0 + h), STONE_WARM, 0.05, 0.02, 0.3, 0.04)
    # a plinth course at the foot
    m.block((-w / 2 - 0.06, -d / 2 - 0.06, z0 - 0.02), (w / 2 + 0.06, d / 2 + 0.06, z0 + 0.12), STONE_DARK, 0.03, 0.015, 0.6)
    top = z0 + h
    if split:  # the slab broke; one half slipped
        m.block((-slab_w / 2, -slab_d / 2, top), (-0.04, slab_d / 2, top + slab_h), STONE, 0.035, 0.015, 0.2)
        m.hull([p + Vector((0, 0, 0.06 * (p.x - 0.05))) for p in
                (Vector((x, y, z)) for x in (0.05, slab_w / 2) for y in (-slab_d / 2, slab_d / 2) for z in (top - 0.03, top + slab_h - 0.03))],
               STONE, 0.2)
    else:
        m.block((-slab_w / 2, -slab_d / 2, top), (slab_w / 2, slab_d / 2, top + slab_h), STONE, 0.035, 0.012, 0.2)
        # a chip out of one corner
        m.rock((slab_w / 2 - 0.05, -slab_d / 2 - 0.15, 0.03), (0.07, 0.06, 0.05))
    # carved runes on the front and both sides
    count = 5
    size = 0.15
    span = count * size * 0.8 + (count - 1) * 0.06
    zr = z0 + h * 0.55
    rune_band(m, (-span / 2 + size * 0.4, -d / 2 - 0.004, zr), m.rng.randrange(10), count, (1, 0, 0), (0, 0, 1), size, 0.06)
    rune_band(m, (w / 2 + 0.004, -0.17, zr), m.rng.randrange(10), 3, (0, 1, 0), (0, 0, 1), 0.13, 0.05)
    rune_band(m, (-w / 2 - 0.004, 0.17, zr), m.rng.randrange(10), 3, (0, -1, 0), (0, 0, 1), 0.13, 0.05)
    # a carved line framing the band
    for zz in (zr - 0.15, zr + 0.15):
        q = [m.vert(p) for p in ((-span / 2 - 0.05, -d / 2 - 0.004, zz - 0.008), (span / 2 + 0.05, -d / 2 - 0.004, zz - 0.008),
                                 (span / 2 + 0.05, -d / 2 - 0.004, zz + 0.008), (-span / 2 - 0.05, -d / 2 - 0.004, zz + 0.008))]
        m.quad(q[3], q[2], q[1], q[0], RUNE, glow=True)
    m.light((0, -d / 2 - 0.15, zr), RUNE, 0.7)
    return top + slab_h


def altar_crystal(seed):
    """The rune altar: a stepped dais, carved block, and a violet crystal cluster in a stone bowl."""
    m = Mesh(seed)
    dais(m, 1.5, 1.05)
    top = altar_body(m, 1.2, 0.7, 0.78, 0.28, 1.45, 0.92, 0.14)
    rune_ring(m, (0, 0.02, top), 0.33, 8, top)
    # the bowl
    m.tube([(0, 0.02, top), (0, 0.02, top + 0.05), (0, 0.02, top + 0.12), (0, 0.02, top + 0.16)],
           [0.14, 0.1, 0.19, 0.2], 8, STONE_DARK, 0.01, cap=(28, 22, 34))
    crystal(m, (0, 0.02, top + 0.12), 0.62, 0.075, (0.04, 0.02), core=True)
    for i in range(5):
        a = i * 1.26 + 0.3
        crystal(m, polar(a, 0.08, top + 0.14) + Vector((0, 0.02, 0)), m.u(0.18, 0.34), m.u(0.03, 0.05), (math.cos(a) * 0.45, math.sin(a) * 0.45))
    m.light((0, 0.02, top + 0.45), LIGHT, 2.2)
    candle_cluster(m, (-0.58, -0.3, top), 3, 0.24)
    candle_cluster(m, (0.6, 0.3, top), 3, 0.2)
    skull(m, (0.5, -0.24, top), 0.13, -math.pi / 2 - 0.4)
    cloth(m, -0.48, -0.2, 0.15, -0.46, top + 0.006, 0.42)
    # tall candles on the step, two each side
    for sx in (-1, 1):
        for k, (x, y) in enumerate(((0.82, -0.62), (0.98, -0.25))):
            candle(m, (sx * x, y, 0.28), 0.32 + 0.12 * k, 0.045, old=True)
    return m


def altar_bone(seed):
    """A darker altar of stacked rough stones, a brazier of rune-fire on it, skulls and bones."""
    m = Mesh(seed)
    dais(m, 1.45, 1.0)
    # the block: rough stones stacked in courses instead of one cut stone
    z = 0.28
    for course, hgt in enumerate((0.26, 0.24, 0.24)):
        x = -0.6
        while x < 0.6:
            wdt = min(m.u(0.28, 0.45), 0.6 - x)
            m.block((x + 0.01, -0.36, z), (x + wdt - 0.01, 0.36, z + hgt - 0.01),
                    mix(STONE, STONE_DARK, m.u(0.2, 0.7)), 0.05, 0.025, 0.4)
            x += wdt
        z += hgt
    top = z
    m.block((-0.72, -0.48, top), (0.72, 0.48, top + 0.12), STONE_DARK, 0.04, 0.02, 0.25)
    top += 0.12
    for i, x in enumerate((-0.42, -0.14, 0.14, 0.42)):
        glyph(m, 3 + i, (x, -0.37, 0.28 + 0.38), (1, 0, 0), (0, 0, 1), 0.16)
    m.light((0, -0.5, 0.65), RUNE, 0.8)
    rune_ring(m, (0, 0.1, top), 0.3, 6, top)
    brazier(m, (0, 0.1, top), 0.2, 0.3)
    skull(m, (-0.12, -0.28, top), 0.12, -math.pi / 2 + 0.2)
    skull(m, (0.13, -0.3, top), 0.11, -math.pi / 2 - 0.3)
    skull(m, (0.0, -0.27, top + 0.14), 0.1, -math.pi / 2, eyes=False)
    bones(m, (0.4, -0.15, top + 0.015), 5, 0.12)
    bones(m, (-0.45, 0.2, top + 0.015), 3, 0.08)
    skull(m, (-0.45, -0.22, top), 0.085, -math.pi / 2 + 0.5, eyes=False)
    candle_cluster(m, (0.55, 0.3, top), 4, 0.22)
    candle_cluster(m, (-0.6, -0.05, top), 2, 0.16)
    # an iron chain draped over the front
    pts = [Vector((-0.55 + 1.1 * t, -0.49 - 0.02 * math.sin(t * math.pi), top - 0.02 - 0.28 * math.sin(t * math.pi))) for t in (i / 12 for i in range(13))]
    for a, b in zip(pts, pts[1:]):
        m.tube([a, b], [0.014, 0.014], 4, IRON)
    for sx in (-1, 1):
        candle(m, (sx * 0.85, -0.6, 0.28), 0.4, 0.045, old=True)
        bones(m, (sx * 0.9, -0.2, 0.29), 2, 0.1)
    return m


def altar_ruin(seed):
    """An old altar split by a dead root, a crystal hanging over it in its own light."""
    m = Mesh(seed)
    dais(m, 1.5, 1.05)
    top = altar_body(m, 1.15, 0.7, 0.72, 0.28, 1.4, 0.9, 0.13, split=True)
    # the dead root that cracked it, coming up behind and over
    for k in range(3):
        a = 1.2 + k * 0.5
        pts = [polar(a, 1.4, -0.1), polar(a + 0.1, 0.9, 0.35), polar(a + 0.3, 0.5, top + 0.06),
               polar(a + 0.6, 0.15, top + 0.04), polar(a + 0.9, 0.35, 0.55)]
        m.tube(pts, [0.09, 0.07, 0.05, 0.035, 0.0], 5, WOOD_DEAD, 0.1, moss=0.4)
    # the crystal, floating, with shards circling it
    c = Vector((0, 0, top + 0.55))
    crystal(m, c - Vector((0, 0, 0.18)), 0.42, 0.08, (0, 0), core=True)
    m.hull([c - Vector((0, 0, 0.18)) + polar(i * math.tau / 6, 0.065, 0) for i in range(6)] + [c - Vector((0, 0, 0.36))], CRYSTAL_CORE, glow=True)
    for i in range(6):
        a = i * math.tau / 6
        crystal(m, c + polar(a, 0.3, m.u(-0.1, 0.1)), m.u(0.07, 0.12), 0.022, (math.cos(a) * 0.6, math.sin(a) * 0.6))
    m.light(c, LIGHT, 2.4)
    rune_ring(m, (-0.35, 0, top), 0.2, 5, top)
    candle_cluster(m, (-0.55, -0.28, top), 3, 0.16)
    m.rock((0.95, -0.7, 0.3), (0.16, 0.13, 0.1), moss=0.6)
    for sx, h in ((-1, 0.26), (1, 0.18)):
        candle(m, (sx * 0.9, -0.5, 0.28), h, 0.05, lit=sx < 0, old=True)
    return m


def menhir(seed):
    """A leaning standing stone with one glowing rune. Its foot goes deep, for slopes."""
    m = Mesh(seed)
    pts = []
    for z, rx, ry in ((-0.5, 0.32, 0.2), (0.0, 0.34, 0.22), (0.7, 0.3, 0.2), (1.35, 0.25, 0.17), (1.7, 0.12, 0.12)):
        for k in range(7):
            a = math.tau * k / 7 + m.u(-0.2, 0.2)
            pts.append(Vector((math.cos(a) * rx * m.u(0.85, 1.1), math.sin(a) * ry * m.u(0.85, 1.1), z + m.u(-0.05, 0.05))))
    m.hull(pts, STONE, moss=0.7)
    glyph(m, m.rng.randrange(10), (0, -0.215, 0.95), (1, 0, 0), (0, 0.06, 1), 0.3, width=0.035)
    m.light((0, -0.4, 0.95), RUNE, 0.7)
    for _ in range(4):
        s = m.u(0.06, 0.14)
        m.rock(polar(m.u(0, math.tau), m.u(0.35, 0.6), 0.0), (s, s, s * 0.7), moss=0.6)
    return m


ASSETS = {
    # name: (builder, collision radius in sim/altar.h, 0 = walk through)
    "altar_crystal": (lambda: altar_crystal(301), 0.9),
    "altar_bone": (lambda: altar_bone(307), 0.9),
    "altar_ruin": (lambda: altar_ruin(311), 0.9),
    "altar_menhir": (lambda: menhir(317), 0),
}


# ----------------------------------------------------------- bake and export

def bake(m):
    """One display colour per stone face: tint, moss, sky light, occlusion, and glow light."""
    g = len(m.v)
    verts = m.v + [Vector(p) for p in ((-40, -40, 0), (40, -40, 0), (40, 40, 0), (-40, 40, 0))]
    bvh = BVHTree.FromPolygons(verts, [f[:3] for f in m.f] + [(g, g + 1, g + 2), (g, g + 2, g + 3)])
    reach = 0.8
    rng = random.Random(m.seed * 7 + 1)
    dirs = []
    for i in range(48):
        z = 1 - (2 * i + 1) / 48
        dirs.append(polar(i * 2.39996, math.sqrt(1 - z * z), z))
    key = Vector((-0.45, -0.55, 0.7)).normalized()
    out = []
    for a, b, c, col, moss in m.f:
        pa, pb, pc = m.v[a], m.v[b], m.v[c]
        n = (pb - pa).cross(pc - pa)
        n = n.normalized() if n.length > 1e-12 else Vector((0, 0, 1))
        mid = (pa + pb + pc) / 3
        if moss > 0 and n.z > 0.15:
            k = n.z * 0.9 + noise.noise(mid * 2.3 + Vector((m.seed, 0, 0))) * 0.9 - (0.95 - moss * 0.75)
            col = mix(col, MOSS, max(0.0, min(1.0, k * 3)) * 0.85)
        p = Vector((mid.x, mid.y, max(mid.z, 0.01))) + n * 0.005
        hits = total = 0.0
        for d in dirs:
            w = d.dot(n)
            if w <= 0.05:
                continue
            total += w
            hit = bvh.ray_cast(p, d, reach)
            if hit[0] is not None:
                hits += w * (1 - 0.6 * hit[3] / reach)
        ao = 1 - 0.75 * hits / total if total else 1.0
        k = (0.6 + 0.34 * n.z + 0.2 * max(0.0, n.dot(key))) * ao * rng.uniform(0.93, 1.07)
        lit = [x * k for x in col]
        for lp, lc, lr in m.lights:
            to = lp - mid
            dist = to.length
            if dist > lr:
                continue
            facing = max(0.0, n.dot(to / max(dist, 1e-6))) * 0.8 + 0.2
            if dist > 0.1 and bvh.ray_cast(p, to / dist, dist - 0.05)[0] is not None:
                facing *= 0.25  # the stone in between keeps most of it off
            t = (1 - dist / lr) ** 2 * facing * 0.55
            lit = [x + (y - x) * t * 0.6 + y * t * 0.25 for x, y in zip(lit, lc)]
        out.append(mix(lit, (26, 24, 40), 0.22 * (1 - ao)))
    return out


def shade_glow(m):
    """Glow parts are unlit, but facets keep a little shading so crystals read as cut."""
    rng = random.Random(m.seed * 11 + 3)
    out = []
    for a, b, c, col in m.g:
        pa, pb, pc = m.v[a], m.v[b], m.v[c]
        n = (pb - pa).cross(pc - pa)
        n = n.normalized() if n.length > 1e-12 else Vector((0, 0, 1))
        k = 0.78 + 0.22 * abs(n.z) + 0.12 * max(0.0, n.dot(Vector((-0.5, -0.6, 0.6)).normalized()))
        out.append(tuple(x * k * rng.uniform(0.94, 1.0) for x in col))
    return out


def make_material(name, show_colors, emissive=False):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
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


README = """# Altar assets

The rune altars where spells are carved (sim/altar.h), drawn by
`src/render/altar_render.c`. Generated by `tools/gen_altar_assets.py`; change the
script and run it again instead of editing the files:

```
blender -b --factory-startup --python-exit-code 1 -P tools/gen_altar_assets.py
```

- Same conventions as `assets/forest`: metres, Y up, origin on the ground, one
  mesh and one material per file, display vertex colours, no textures.
- Each model comes in two files. `<name>.glb` is the stone (light, occlusion
  and the violet glow around the crystals are baked in). `<name>_glow.glb` is
  the rune-light: carved glyphs, crystals, eyes and candle flames, stored at
  full brightness so the game can dim it to make it pulse.
- The dais is sunk 0.35 m into the ground and the menhir 0.5 m, so they sit
  on slopes without floating.
- The carved front of each model faces +Z in the game.
- `altars.blend` holds the set for viewing in Blender.

| File (`.glb`) | Triangles (stone + glow) | Footprint (m) | Height (m) | Collision radius (m) |
| --- | --- | --- | --- | --- |
"""


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0
    os.makedirs(OUT, exist_ok=True)
    view, glow_view = make_material("altar_view", True), make_material("altar_glow_view", True, True)
    plain = make_material("altar", False)
    rows, objs = [], []
    for name, (build, radius) in ASSETS.items():
        m = build()
        stone = to_object(name, m.v, [f[:3] for f in m.f], bake(m), plain)
        glow = to_object(name + "_glow", m.v, [f[:3] for f in m.g], shade_glow(m), plain)
        export(stone, os.path.join(OUT, name + ".glb"))
        export(glow, os.path.join(OUT, name + "_glow.glb"))
        height = max(v.z for v in m.v)
        row = (name, len(m.f), len(m.g), stone.dimensions.x, stone.dimensions.y, height)
        print("ASSET %-16s %5d + %4d tris  %.2f x %.2f x %.2f" % row)
        rows.append("| `%s` | %d + %d | %.1f x %.1f | %.1f | %s |\n" % (*row, radius or "none"))
        stone.data.materials[0] = view
        glow.data.materials[0] = glow_view
        glow.parent = stone
        objs.append(stone)
    x = 0.0
    for ob in objs:
        w = max(ob.dimensions.x, 1.0)
        ob.location = (x + w / 2, 0, 0)
        x += w + 1.0
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "altars.blend"), compress=True)
    with open(os.path.join(OUT, "README.md"), "w", newline="\n") as f:
        f.write(README + "".join(rows))


if __name__ == "__main__":   # gen_puzzle_assets.py borrows the parts above
    main()
