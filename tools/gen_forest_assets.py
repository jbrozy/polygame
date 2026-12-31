"""Generates the low-poly forest assets in assets/forest.

    blender -b --factory-startup --python-exit-code 1 -P tools/gen_forest_assets.py

Units are metres, the origin sits on the ground, and each asset is one mesh with
one material. Light and ambient occlusion are baked into the vertex colors, so
the models look right with Raylib's default (unlit) shader. The colors are
stored as display values, because Raylib does not convert them from linear.
"""
import bpy
import bmesh
import math
import os
import random
from mathutils import Vector, noise
from mathutils.bvhtree import BVHTree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "forest")

# Palette, 0-255 display values, tuned against COLOR_FOG and COLOR_STONE in render.c
BARK_OAK = (84, 66, 50)
BARK_BEECH = (104, 100, 92)
BARK_FIR = (74, 54, 44)
BARK_DEAD = (92, 86, 82)
LEAF_OAK = (82, 92, 44)
LEAF_BEECH = (138, 80, 38)
NEEDLE = (46, 76, 62)
LEAF_BUSH = (66, 84, 46)
FERN = (74, 100, 48)
GRASS = (98, 102, 58)
MOSS = (70, 80, 42)
ROCK = (104, 98, 94)
SANDSTONE = (124, 84, 70)
WOOD = (150, 114, 72)
WOOD_DARK = (102, 72, 46)
CAP_RED = (168, 38, 28)
CAP_BROWN = (122, 74, 40)
SHELF = (170, 128, 78)
BONE = (200, 190, 160)
GLOW = (120, 255, 140)
BERRY = (120, 24, 34)

PETAL_WHITE = (206, 200, 178)
PETAL_YELLOW = (196, 164, 64)
PETAL_BLUE = (92, 104, 168)
PETAL_PINK = (170, 102, 128)
STONE_OLD = (128, 124, 112)
IVY = (54, 76, 40)

OCTA = ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1))


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def polar(a, r, z=0.0):
    return Vector((math.cos(a) * r, math.sin(a) * r, z))


class Mesh:
    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.seed = seed
        self.v = []
        self.f = []  # (a, b, c, color, moss, glow)

    def u(self, a, b):
        return self.rng.uniform(a, b)

    def vert(self, p):
        self.v.append(Vector(p))
        return len(self.v) - 1

    def tri(self, a, b, c, col, moss=0.0, glow=False):
        self.f.append((a, b, c, col, moss, glow))

    def quad(self, a, b, c, d, col, moss=0.0, glow=False):
        if self.rng.random() < 0.5:
            self.tri(a, b, c, col, moss, glow)
            self.tri(a, c, d, col, moss, glow)
        else:
            self.tri(a, b, d, col, moss, glow)
            self.tri(b, c, d, col, moss, glow)

    def tube(self, pts, radii, sides, col, jitter=0.0, flare=None, moss=0.0, cap_end=None, cap_start=None):
        """Tapered tube. A final radius of 0 makes a point."""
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
            ring = []
            for k in range(sides):
                a = phase + math.tau * k / sides
                r = radii[i] * (1 + self.u(-jitter, jitter))
                if flare:
                    r *= flare(i, a)
                ring.append(self.vert(p + (u * math.cos(a) + w * math.sin(a)) * r))
            rings.append(ring)
        for a, b in zip(rings, rings[1:]):
            for k in range(sides):
                n = (k + 1) % sides
                if len(b) == 1:
                    self.tri(a[k], a[n], b[0], col, moss)
                else:
                    self.quad(a[k], a[n], b[n], b[k], col, moss)
        if cap_end:
            c = self.vert(pts[-1])
            for k in range(sides):
                self.tri(rings[-1][k], rings[-1][(k + 1) % sides], c, cap_end)
        if cap_start:
            c = self.vert(pts[0])
            for k in range(sides):
                self.tri(rings[0][(k + 1) % sides], rings[0][k], c, cap_start)
        return rings

    def blobs(self, items, col, jitter=0.16, detail=2, var=0.12):
        """Faceted ellipsoids; faces buried inside a neighbour are dropped."""
        items = [(Vector(c), Vector(r)) for c, r in items]
        for i, (c, r) in enumerate(items):
            bm = bmesh.new()
            bmesh.ops.create_icosphere(bm, subdivisions=detail, radius=1.0)
            tone = mix(col, (0, 0, 0) if self.rng.random() < 0.5 else (150, 120, 60), self.u(0, var))
            pos = []
            for v in bm.verts:
                d = v.co * (1 + self.u(-jitter, jitter))
                if d.z < -0.45:
                    d.z = -0.45 + (d.z + 0.45) * 0.35
                pos.append(c + Vector((d.x * r.x, d.y * r.y, d.z * r.z)))
            idx = [self.vert(p) for p in pos]
            for f in bm.faces:
                tri = [v.index for v in f.verts]
                buried = any(
                    all(sum(((pos[k][x] - c2[x]) / (r2[x] * 0.6)) ** 2 for x in range(3)) < 1
                        and pos[k].z > c2.z - r2.z * 0.3 for k in tri)
                    for j, (c2, r2) in enumerate(items) if j != i)
                if not buried:
                    self.tri(*(idx[k] for k in tri), tone)
            bm.free()

    def hull(self, pts, col, moss=0.0):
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
            self.tri(idx[a.index], idx[b.index], idx[c.index], col, moss)
        bm.free()

    def bead(self, p, s, col, squash=1.0):
        self.hull([Vector(p) + Vector((x * s, y * s, z * s * squash)) for x, y, z in OCTA], col)

    def rock(self, c, size, col=ROCK, moss=0.0, n=22):
        pts = []
        turn = self.u(0, math.tau)
        for i in range(n):
            z = 1 - (2 * i + 1) / n
            d = polar(turn + i * 2.39996 + self.u(-0.35, 0.35), math.sqrt(1 - z * z), z + self.u(-0.12, 0.12))
            # squaring the sphere a little gives broken slabs instead of balls
            d = Vector([math.copysign(abs(x) ** 0.75, x) for x in d]) * self.u(0.84, 1.06)
            pts.append(Vector(c) + Vector((d.x * size[0], d.y * size[1], max(d.z, -0.45) * size[2])))
        self.hull(pts, mix(col, (60, 54, 56), self.u(0, 0.35)), moss)


# ------------------------------------------------------------------- parts

def trunk(m, height, r0, r1, sides, col, bend=0.3, steps=6, roots=5, moss=0.5, base=-0.15):
    """Bent trunk with a root flare. Returns its centre line."""
    ph = m.u(0, math.tau)
    pts, radii = [], []
    for i in range(steps + 1):
        t = i / steps
        off = polar(ph + t * 2.4, bend * math.sin(t * math.pi * 0.8) * (0.4 + t))
        pts.append(Vector((off.x, off.y, base + (height - base) * t ** 1.25)))
        radii.append(r0 + (r1 - r0) * t ** 0.8)
    radii[0] *= 1.45
    m.tube(pts, radii, sides, col, jitter=0.08, moss=moss)
    a0 = m.u(0, math.tau)
    for k in range(roots):
        a = a0 + math.tau * k / roots + m.u(-0.25, 0.25)
        m.tube([polar(a, r0 * 0.5, r0 * 1.5), polar(a, r0 * 1.35, r0 * 0.5),
                polar(a + m.u(-0.25, 0.25), r0 * m.u(2.3, 3.4), -0.08)],
               [r0 * 0.42, r0 * 0.34, 0], 4, col, 0.1, moss=moss)
    return pts


def along(pts, t):
    x = min(max(t, 0), 0.9999) * (len(pts) - 1)
    i = int(x)
    return pts[i].lerp(pts[i + 1], x - i)


def limb(m, start, direction, length, radius, col, kink=0.35, steps=3, sides=5, lift=0.1):
    d = Vector(direction).normalized()
    p = Vector(start)
    pts, radii = [p.copy()], [radius]
    for i in range(steps):
        d = (d + Vector((m.u(-kink, kink), m.u(-kink, kink), m.u(-kink, kink) + lift))).normalized()
        p = p + d * (length / steps)
        pts.append(p.copy())
        radii.append(0 if i == steps - 1 else radius * (1 - 0.7 * (i + 1) / steps))
    m.tube(pts, radii, sides, col, 0.08)
    return pts


def claw(m, start, direction, length, radius, col, depth, sides=5):
    """Bare branch that keeps forking."""
    pts = limb(m, start, direction, length, radius, col, kink=0.5, sides=sides, lift=0.12)
    if depth <= 0:
        return
    for t in (0.45, 0.75):
        d = (pts[-1] - pts[0]).normalized()
        side = d.cross(Vector((m.u(-1, 1), m.u(-1, 1), m.u(-1, 1)))).normalized()
        claw(m, along(pts, t), d * 0.6 + side * 0.8 + Vector((0, 0, 0.15)),
             length * m.u(0.45, 0.62), radius * 0.45, col, depth - 1, max(3, sides - 1))


def mushroom(m, p, h, r, cap, stem=BONE, lean=0.15, dots=0, glow=False, dome=0.6):
    p = Vector(p)
    top = p + Vector((m.u(-lean, lean) * h, m.u(-lean, lean) * h, h))
    m.tube([p - Vector((0, 0, 0.04)), p.lerp(top, 0.5), top], [r * 0.36, r * 0.24, r * 0.2], 5, stem, 0.06)
    n = 7
    a0 = m.u(0, math.tau)
    under = m.vert(top + Vector((0, 0, r * 0.12)))
    rim = [m.vert(top + polar(a0 + math.tau * k / n, r * m.u(0.93, 1.07), -r * 0.12)) for k in range(n)]
    mid = [m.vert(top + polar(a0 + math.tau * k / n, r * 0.72, r * dome * 0.6)) for k in range(n)]
    tip = m.vert(top + Vector((0, 0, r * dome)))
    gill = mix(cap, BONE, 0.55)
    for k in range(n):
        j = (k + 1) % n
        m.tri(under, rim[j], rim[k], gill, 0, glow)
        m.quad(rim[k], rim[j], mid[j], mid[k], cap, 0, glow)
        m.tri(mid[k], mid[j], tip, cap, 0, glow)
    for k in range(dots):
        a = a0 + math.tau * k * 0.381
        e = 0.35 + 0.45 * ((k * 0.618) % 1)
        m.bead(top + polar(a, r * e * 0.95, r * dome * (1 - 0.4 * e / 0.72 if e < 0.72 else 0.6 - 2.1 * (e - 0.72))), r * m.u(0.09, 0.14), BONE, 0.6)


def shelf_fungus(m, p, outward, r):
    """Half-disc bracket growing out of wood."""
    p = Vector(p)
    o = Vector(outward).normalized()
    s = o.cross(Vector((0, 0, 1))).normalized()
    pts = [p + s * math.cos(math.pi * k / 5) * r + o * math.sin(math.pi * k / 5) * r for k in range(6)]
    pts += [p + Vector((0, 0, r * 0.45)) + o * r * 0.3, p - o * r * 0.3, p - Vector((0, 0, r * 0.25))]
    m.hull(pts, SHELF)


# ------------------------------------------------------------------ assets

def oak(seed, height, spread, boughs):
    m = Mesh(seed)
    pts = trunk(m, height * 0.55, 0.46, 0.26, 8, BARK_OAK, bend=0.4, roots=6, moss=0.7)
    a0 = m.u(0, math.tau)
    crown = [(pts[-1] + Vector((0, 0, height * 0.2)), (spread * 0.48, spread * 0.46, height * 0.15))]
    for k in range(3):
        r = spread * m.u(0.28, 0.36)
        crown.append((pts[-1] + polar(a0 + 2.1 * k, spread * 0.3, height * m.u(0.24, 0.33)), (r, r, r * 0.7)))
    for k in range(boughs):
        a = a0 + math.tau * k / boughs + m.u(-0.3, 0.3)
        b = limb(m, along(pts, m.u(0.72, 0.97)), polar(a, 1, m.u(0.35, 0.8)), spread * m.u(0.6, 0.8),
                 0.2, BARK_OAK, kink=0.4, lift=0.15)
        r = spread * m.u(0.32, 0.46)
        crown.append((b[-1] + Vector((0, 0, r * 0.25)), (r, r * m.u(0.85, 1.1), r * 0.68)))
        if k % 2 == 0:
            r *= 0.75
            crown.append((b[2] + Vector((m.u(-.4, .4), m.u(-.4, .4), height * 0.17)), (r, r, r * 0.75)))
    # one dead bough keeps it from looking friendly
    claw(m, along(pts, 0.62), polar(a0 + 0.5, 1, 0.25), spread * 0.5, 0.12, BARK_DEAD, 1)
    m.blobs(crown, LEAF_OAK, 0.17)
    return m


def beech(seed, height, spread):
    m = Mesh(seed)
    pts = trunk(m, height * 0.72, 0.34, 0.14, 8, BARK_BEECH, bend=0.22, steps=7, roots=5, moss=0.35)
    a = m.u(0, math.tau)
    crown = [(along(pts, 0.9), (spread * 0.4, spread * 0.4, height * 0.13))]
    for k in range(5):  # upper crown, narrowing to the top
        r = spread * (0.4 - 0.045 * k) * m.u(0.9, 1.1)
        crown.append((pts[-1] + polar(a + 2.2 * k, spread * (0.3 - 0.06 * k), height * (0.02 + 0.055 * k)),
                      (r, r, r * 0.9)))
    for k in range(7):
        a += 2.4
        up = k / 6
        b = limb(m, along(pts, 0.62 + 0.36 * up), polar(a, 1, 0.9), spread * (0.85 - 0.45 * up), 0.1,
                 BARK_BEECH, kink=0.2, lift=0.2, sides=4)
        r = spread * (0.42 - 0.14 * up) * m.u(0.9, 1.1)
        crown.append((b[-1], (r, r, r * 0.95)))
    m.blobs(crown, LEAF_BEECH, 0.16)
    return m


def fir(seed, height, spread, layers, bare):
    m = Mesh(seed)
    k0 = height / 12
    pts = trunk(m, height * 0.93, 0.3 * k0 ** 0.7, 0.04, 6, BARK_FIR, bend=0.12 * k0, steps=5, roots=4, moss=0.3)
    for i in range(layers):
        t = i / (layers - 1)
        R = spread * (1 - t) ** 0.85 + spread * 0.14
        z = height * (bare + (0.86 - bare) * t)
        tall = height * (0.86 - bare) / layers * 1.9 + height * 0.02
        c = along(pts, (z / (height * 0.93)) ** 0.8)
        n = 9 if t < 0.6 else 7
        tilt = polar(m.u(0, math.tau), 0.06 * R)
        apex = m.vert((c.x, c.y, z + tall))
        under = m.vert((c.x, c.y, z + tall * 0.25))
        a0 = m.u(0, math.tau)
        rim = []
        for k in range(2 * n):
            tip = k % 2 == 0
            q = polar(a0 + math.pi * k / n, R * (m.u(0.82, 1.15) if tip else m.u(0.52, 0.64)))
            drop = -0.2 * R * m.u(0.6, 1.4) if tip else tall * 0.2
            rim.append(m.vert((c.x + q.x, c.y + q.y, z + drop + q.dot(tilt))))
        col = mix(NEEDLE, (70, 84, 52), m.u(0, 0.35))
        for k in range(2 * n):
            j = (k + 1) % (2 * n)
            m.tri(apex, rim[k], rim[j], col)
            m.tri(under, rim[j], rim[k], mix(col, BARK_FIR, 0.45))
    if bare > 0.15:  # dead twigs on the shaded lower trunk
        for _ in range(7):
            limb(m, (0, 0, m.u(0.35, 1.0) * bare * height), polar(m.u(0, math.tau), 1, -0.15),
                 spread * m.u(0.3, 0.55), 0.045, BARK_DEAD, 0.25, 2, 3, -0.1)
    return m


def dead_tree(seed, height, lean, forks):
    m = Mesh(seed)
    pts = trunk(m, height * 0.62, 0.36, 0.17, 7, BARK_DEAD, bend=lean, roots=6, moss=0.25)
    a = m.u(0, math.tau)
    for k in range(forks):
        a += 2.4 + m.u(-0.3, 0.3)
        claw(m, along(pts, 0.5 + 0.48 * k / (forks - 1)), polar(a, 1, m.u(0.4, 0.9)),
             height * m.u(0.26, 0.4), 0.13, BARK_DEAD, 2 if k % 2 else 1)
    claw(m, pts[-1] - Vector((0, 0, 0.1)), polar(a + 1, 0.3, 1), height * 0.4, 0.165, BARK_DEAD, 2)
    return m


BARK_GRIM = (58, 50, 48)
BEARD = (112, 120, 98)   # pale hanging lichen
HOLLOW = (14, 11, 14)
GRANITE = (92, 92, 90)


def gnarled_trunk(m, height, r0, r1, twist, lean, steps=9):
    """A trunk that writhes as it climbs: big sideways swings, knotted radius."""
    pts, radii = [], []
    ph = m.u(0, math.tau)
    dx = polar(m.u(0, math.tau), 1)
    for i in range(steps + 1):
        t = i / steps
        swing = polar(ph + t * twist, 0.35 * math.sin(t * math.pi) * (0.5 + t))
        p = Vector((swing.x + dx.x * lean * t * t, swing.y + dx.y * lean * t * t, -0.15 + (height + 0.15) * t))
        pts.append(p)
        knot = 1.18 if i in (2, 5) else 1.0
        radii.append((r0 + (r1 - r0) * t ** 0.7) * knot)
    radii[0] *= 1.6
    return pts, radii


def raised_roots(m, r0, n, col, arch=0.35):
    a0 = m.u(0, math.tau)
    for k in range(n):
        a = a0 + math.tau * k / n + m.u(-0.3, 0.3)
        far = r0 * m.u(3.2, 4.6)
        m.tube([polar(a, r0 * 0.4, r0 * 1.8), polar(a, r0 * 1.4, r0 * 0.9 + arch), polar(a + 0.1, far * 0.7, arch * 0.6),
                polar(a + m.u(-0.3, 0.3), far, -0.12)],
               [r0 * 0.45, r0 * 0.36, r0 * 0.22, 0], 5, col, 0.12, moss=0.6)


def face(m, centre, outward, scale, glow=False):
    """Two sunken eyes under a heavy brow and a gaping mouth, on a trunk."""
    out = Vector(outward).normalized()
    side = out.cross(Vector((0, 0, 1))).normalized()
    up = Vector((0, 0, 1))
    c = Vector(centre)
    for s in (-1, 1):
        eye = c + side * (0.13 * scale * s) + up * 0.12 * scale
        m.hull([eye + out * 0.045 * scale + side * x * 0.075 * scale + up * z * 0.055 * scale
                for x, z in ((-1, 0), (1, 0.4), (0.6, -0.9), (-0.7, -0.6), (0, 1))] + [eye - out * 0.06 * scale],
               (60, 200, 110) if glow else HOLLOW)
        m.bead(eye + out * 0.04 * scale + up * 0.085 * scale + side * 0.03 * s * scale, 0.065 * scale, BARK_GRIM, 0.45)
    mouth = c - up * 0.2 * scale
    m.hull([mouth + out * 0.045 * scale + side * x * scale + up * z * scale
            for x, z in ((-0.1, 0.03), (0.11, 0.05), (0.06, -0.16), (-0.05, -0.2), (0.0, -0.08), (-0.11, -0.06))]
           + [mouth - out * 0.07 * scale], HOLLOW)


def spooky_gnarled(seed, height, glow):
    """Old split oak, writhing, with a face in its bark and claws for boughs."""
    m = Mesh(seed)
    pts, radii = gnarled_trunk(m, height * 0.5, 0.55, 0.3, 3.4, 0.5)
    m.tube(pts, radii, 9, BARK_GRIM, jitter=0.12, moss=0.55)
    raised_roots(m, 0.55, 6, BARK_GRIM)
    # the trunk splits in two crooked leaders
    a = m.u(0, math.tau)
    for k in range(2):
        d = polar(a + math.pi * k, 0.7, 1.0)
        top = limb(m, pts[-1] - Vector((0, 0, 0.2)), d, height * 0.42, 0.28, BARK_GRIM, kink=0.45, steps=4, sides=7)
        for j in range(3):
            claw(m, along(top, 0.35 + 0.3 * j), polar(a + math.pi * k + m.u(-1.4, 1.4), 1, m.u(-0.35, 0.3)),
                 height * m.u(0.25, 0.38), 0.11, BARK_GRIM, 2)
    # low boughs that reach out and down like arms
    for k in range(3):
        ang = a + 1.3 + 2.1 * k
        claw(m, along(pts, m.u(0.45, 0.7)), polar(ang, 1, -0.25), height * m.u(0.3, 0.4), 0.14, BARK_GRIM, 1)
    fa = a + math.pi / 2
    t = 0.4
    face(m, along(pts, t) + polar(fa, radii[int(t * (len(radii) - 1))] * 0.95), polar(fa, 1), 2.4, glow)
    for _ in range(3):
        shelf_fungus(m, along(pts, m.u(0.15, 0.6)) + polar(fa + m.u(1.5, 4.5), 0.5), polar(fa + 3, 1), m.u(0.1, 0.16))
    return m


def spooky_weeping(seed, height):
    """Tall leaning dead tree whose limbs droop, hung with pale lichen beards."""
    m = Mesh(seed)
    pts, radii = gnarled_trunk(m, height * 0.7, 0.38, 0.12, 2.2, 1.3, steps=8)
    m.tube(pts, radii, 7, BARK_GRIM, jitter=0.1, moss=0.35)
    raised_roots(m, 0.38, 5, BARK_GRIM, 0.25)
    a = m.u(0, math.tau)
    for k in range(7):
        a += 2.4 + m.u(-0.3, 0.3)
        start = along(pts, 0.45 + 0.5 * k / 6)
        p = Vector(start)
        d = polar(a, 1, 0.5)
        line, rr = [p.copy()], [0.1]
        for i in range(5):  # out, then sagging down
            d = (d + Vector((m.u(-0.2, 0.2), m.u(-0.2, 0.2), -0.32))).normalized()
            p = p + d * height * 0.09
            line.append(p.copy())
            rr.append(0 if i == 4 else 0.1 * (1 - 0.18 * (i + 1)))
        m.tube(line, rr, 4, BARK_GRIM, 0.08)
        for i in (1, 2, 3):
            if m.rng.random() < 0.8:
                top = line[i]
                ln = m.u(0.5, 1.4)
                m.tube([top, top + Vector((m.u(-.08, .08), m.u(-.08, .08), -ln * 0.5)),
                        top + Vector((m.u(-.12, .12), m.u(-.12, .12), -ln))], [0.05, 0.035, 0], 3, BEARD)
    claw(m, pts[-1], polar(a, 0.3, 1), height * 0.3, 0.1, BARK_GRIM, 2)
    return m


def spooky_crooked(seed, height):
    """Low tree bent almost flat, as if something pressed it down, roots clawing out."""
    m = Mesh(seed)
    dirv = polar(m.u(0, math.tau), 1)
    pts = [Vector((0, 0, -0.15)), Vector((0, 0, 0.7)), dirv * 0.6 + Vector((0, 0, 1.35)), dirv * 1.6 + Vector((0, 0, 1.75)),
           dirv * 2.7 + Vector((0, 0, 1.85)), dirv * 3.4 + Vector((0, 0, 2.3)), dirv * 3.6 + Vector((0, 0, height))]
    radii = [0.78, 0.46, 0.42, 0.4, 0.34, 0.27, 0.16]
    m.tube(pts, radii, 8, BARK_GRIM, jitter=0.13, moss=0.8)
    raised_roots(m, 0.5, 7, BARK_GRIM, 0.45)
    side = dirv.cross(Vector((0, 0, 1)))
    for k in range(4):
        claw(m, along(pts, 0.55 + 0.13 * k), side * (1 if k % 2 else -1) + Vector((0, 0, m.u(0.3, 0.9))),
             height * m.u(0.35, 0.5), 0.12, BARK_GRIM, 2)
    claw(m, pts[-1], (0, 0, 1), height * 0.35, 0.13, BARK_GRIM, 2)
    face(m, pts[1] + Vector((0, 0, 0.35)) - dirv * 0.46, -dirv, 2.0)
    for _ in range(4):
        shelf_fungus(m, along(pts, m.u(0.3, 0.6)) + side * 0.3, side, m.u(0.08, 0.14))
    return m


def mossy_boulders(seed, items):
    """Rounded granite boulders deep in moss, as in a Black Forest stream bed."""
    m = Mesh(seed)
    for c, size in items:
        m.rock(c, size, mix(GRANITE, ROCK, m.u(0, 0.5)), moss=1.0, n=30)
    return m


def rocks(seed, *items):
    """items: (centre, size, moss)"""
    m = Mesh(seed)
    for c, size, moss in items:
        m.rock(c, size, moss=moss)
    return m


def outcrop(seed):
    """Stacked weathered sandstone slabs, as found in the Palatinate and the Vosges."""
    m = Mesh(seed)
    x = y = z = 0.0
    for i in range(5):
        h = m.u(0.42, 0.7)
        s = 1.75 - 0.2 * i + (0.35 if i == 3 else 0)
        pts = []
        for k in range(9):
            a = math.tau * k / 9 + m.u(-0.2, 0.2)
            for zz, k2 in ((z - 0.12, m.u(0.84, 0.96)), (z + h * 0.5, m.u(0.98, 1.08)), (z + h, m.u(0.82, 0.95))):
                q = polar(a, s * k2)
                pts.append(Vector((x + q.x * 1.15, y + q.y * 0.85, zz + m.u(-0.04, 0.04))))
        m.hull(pts, mix(SANDSTONE, ROCK, m.u(0.1, 0.6)), moss=0.55)
        z += h
        x += m.u(-0.2, 0.2)
        y += m.u(-0.16, 0.16)
    m.rock((1.9, -0.9, 0.12), (0.5, 0.42, 0.4), mix(SANDSTONE, ROCK, 0.3), 0.5)
    m.rock((-1.7, -1.1, 0.08), (0.34, 0.4, 0.26), mix(SANDSTONE, ROCK, 0.4), 0.3)
    return m


# Strokes on a 1 x 2 cell: Kenaz, Ansuz, Laguz
RUNES = [
    [((0.8, 2), (0.2, 1)), ((0.2, 1), (0.8, 0))],
    [((0.2, 0), (0.2, 2)), ((0.2, 2), (0.85, 1.5)), ((0.2, 1.35), (0.85, 0.85))],
    [((0.3, 0), (0.3, 2)), ((0.3, 2), (0.85, 1.35))],
]


def rune_stone(seed):
    m = Mesh(seed)
    pts = []
    for z, w, d in ((-0.2, 0.56, 0.36), (0.8, 0.55, 0.34), (1.7, 0.46, 0.29), (2.25, 0.28, 0.2)):
        for sx in (-1, 1):
            for sy in (-1, 1):
                j = 0.015 if sy < 0 else 0.07  # the front (-y) stays nearly flat so the carving reads
                pts.append((sx * w + m.u(-.05, .05) + z * 0.05, sy * d + m.u(-j, j), z + m.u(-.07, .07)))
            pts.append((sx * (w + 0.1) + z * 0.05, m.u(-0.06, 0.06), z * 0.97))
    m.hull(pts, ROCK, moss=0.5)
    bvh = BVHTree.FromPolygons(m.v, [f[:3] for f in m.f])

    def on_face(p):
        hit, n, _, _ = bvh.ray_cast(Vector((p.x, -5, p.z)), Vector((0, 1, 0)))
        return hit + n * 0.012

    s = 0.2
    for i, strokes in enumerate(RUNES):
        ox, oz = -0.08 - 0.03 * i, 1.5 - 0.5 * i
        for (x0, z0), (x1, z1) in strokes:
            p = Vector((ox + x0 * s, 0, oz + z0 * s))
            q = Vector((ox + x1 * s, 0, oz + z1 * s))
            side = (q - p).normalized().cross(Vector((0, 1, 0))) * 0.019
            for k in range(3):
                a, b = p.lerp(q, k / 3), p.lerp(q, (k + 1) / 3)
                idx = [m.vert(on_face(w)) for w in (a - side, a + side, b + side, b - side)]
                if (m.v[idx[1]] - m.v[idx[0]]).cross(m.v[idx[2]] - m.v[idx[0]]).y > 0:
                    idx.reverse()
                m.quad(*idx, GLOW, 0, True)
    m.rock((0.62, -0.3, 0.02), (0.22, 0.2, 0.16), moss=0.6)
    m.rock((-0.6, 0.25, 0.02), (0.26, 0.2, 0.2), moss=0.6)
    return m


def bush(seed, n, spread, h, berries=0):
    m = Mesh(seed)
    items = [((0, 0, h * 0.4), (spread * 0.62, spread * 0.6, h * 0.55))]
    a0 = m.u(0, math.tau)
    for k in range(n):
        r = spread * m.u(0.36, 0.5)
        items.append((polar(a0 + math.tau * k / n + m.u(-0.3, 0.3), spread * 0.6, h * m.u(0.16, 0.3)),
                      (r, r, h * m.u(0.32, 0.48))))
    m.blobs(items, LEAF_BUSH, 0.2)
    bvh = BVHTree.FromPolygons(m.v, [f[:3] for f in m.f])
    for _ in range(n):
        limb(m, (0, 0, h * 0.4), polar(m.u(0, math.tau), 0.7, 1), h * m.u(0.75, 1.0), 0.03, BARK_OAK, 0.3, 2, 3)
    for _ in range(berries):
        o = polar(m.u(0, math.tau), spread * 3, h * m.u(0.5, 1.6))
        hit = bvh.ray_cast(o, (Vector((0, 0, h * 0.4)) - o).normalized())[0]
        if hit:
            m.bead(hit, 0.045, BERRY)
    return m


def bramble(seed):
    m = Mesh(seed)
    for k in range(8):
        a = math.tau * k / 8 + m.u(-0.3, 0.3)
        s = polar(m.u(0, math.tau), 0.2)
        L, H = m.u(0.7, 1.15), m.u(0.5, 0.95)
        turn = m.u(-0.7, 0.7)
        arc = [s + polar(a + turn * t, L * t, H * math.sin(math.pi * min(t * 0.93 + 0.02, 1)) - 0.03)
               for t in (0, 0.2, 0.4, 0.6, 0.8, 1)]
        m.tube(arc, [0.035, 0.032, 0.028, 0.022, 0.016, 0], 4, (88, 52, 48), 0.1)
        for t in (0.25, 0.42, 0.58, 0.75):
            p = along(arc, t)
            d = Vector((m.u(-1, 1), m.u(-1, 1), m.u(0, 1))).normalized()
            m.tube([p, p + d * 0.11], [0.018, 0], 3, BONE)
            if m.rng.random() < 0.7:
                r = m.u(0.07, 0.12)
                m.blobs([(p - d * 0.05, (r, r, r * 0.6))], LEAF_BUSH, 0.25, 1)
    return m


def fern(seed, n, size):
    m = Mesh(seed)
    steps = 8
    for k in range(n):
        a = math.tau * k / n + m.u(-0.22, 0.22)
        L = size * m.u(0.8, 1.1)
        out, side = polar(a, 1), polar(a + math.pi / 2, 1)
        col = mix(FERN, (120, 84, 40), m.u(0, 0.4))
        dark = mix(col, (30, 36, 24), 0.35)
        spine, left, right = [], [], []
        for i in range(steps + 1):
            t = i / steps
            p = out * (L * (0.06 + 0.94 * t)) + Vector((0, 0, L * (1.75 * t - 1.35 * t * t) + 0.02))
            w = L * 0.2 * math.sin(math.pi * min(1, 0.12 + 0.88 * t)) * (1.0 if i % 2 else 0.4)
            back = out * (w * 0.35) - Vector((0, 0, w * 0.3))
            spine.append(m.vert(p))
            left.append(m.vert(p + side * w + back))
            right.append(m.vert(p - side * w + back))
        for i in range(steps):
            for q in ((spine[i], spine[i + 1], left[i + 1], left[i]),
                      (right[i], right[i + 1], spine[i + 1], spine[i])):
                for x, y, z in ((q[0], q[1], q[2]), (q[0], q[2], q[3])):
                    m.tri(x, y, z, col)
                    # Raylib culls back faces, so the underside needs its own triangles
                    under = [m.vert(m.v[w] - Vector((0, 0, 0.004))) for w in (x, z, y)]
                    m.tri(*under, dark)
    return m


def grass(seed, n, h, spread):
    m = Mesh(seed)
    for _ in range(n):
        a = m.u(0, math.tau)
        p = polar(a, spread * math.sqrt(m.u(0, 1)), -0.03)
        out = polar(a + m.u(-0.6, 0.6), 1)
        L, droop = h * m.u(0.6, 1.1), m.u(0.4, 1.1)
        m.tube([p, p + out * L * 0.22 * droop + Vector((0, 0, L * 0.6)),
                p + out * L * 0.75 * droop + Vector((0, 0, L * (1 - 0.35 * droop)))],
               [0.022, 0.017, 0], 3, mix(GRASS, (120, 96, 54), m.u(0, 0.6)))
    return m


def stump(seed, cut, r=0.42, h=0.6, fungi=False):
    m = Mesh(seed)
    sides = 10
    ph = m.u(0, math.tau)
    rings = m.tube([(0, 0, -0.1), (0, 0, h * 0.3), (0, 0, h)], [r * 1.5, r * 1.1, r], sides, BARK_OAK, 0.05,
                   lambda i, a: 1 + (0.22, 0.08, 0.02)[i] * math.sin(5 * a + ph), moss=0.6)
    top = rings[-1]
    floor = h + 0.02 if cut else h * 0.65
    inner = [m.vert((m.v[v].x * 0.84, m.v[v].y * 0.84, floor)) for v in top]
    core = [m.vert((m.v[v].x * 0.42, m.v[v].y * 0.42, floor)) for v in top]
    mid = m.vert((0, 0, floor))
    if not cut:
        for k, v in enumerate(top):
            m.v[v].z += (0.45 if k % 3 == 0 else 0.1) * h * m.u(0.6, 1.8)
    for k in range(sides):
        j = (k + 1) % sides
        m.quad(top[k], top[j], inner[j], inner[k], WOOD_DARK)
        m.quad(inner[k], inner[j], core[j], core[k], WOOD if cut else WOOD_DARK)
        m.tri(core[k], core[j], mid, mix(WOOD, WOOD_DARK, 0.5 if cut else 1))
    for k in range(5):
        a = math.tau * k / 5 + m.u(-0.3, 0.3)
        m.tube([polar(a, r * 0.7, h * 0.4), polar(a, r * 1.6, 0.1), polar(a + m.u(-.3, .3), r * m.u(2.2, 3), -0.08)],
               [r * 0.34, r * 0.26, 0], 4, BARK_OAK, 0.1, moss=0.6)
    if fungi:
        for k, up in enumerate((0.35, 0.7, 0.5, 0.85)):
            a = 0.5 + k * 0.42
            shelf_fungus(m, polar(a, r * 1.04, h * up), polar(a, 1), m.u(0.1, 0.17))
        for k in range(3):
            mushroom(m, polar(3.4 + k * 0.45, r * m.u(1.75, 2.1)), m.u(0.12, 0.2), m.u(0.06, 0.09), CAP_BROWN)
    return m


def log(seed):
    m = Mesh(seed)
    m.tube([(-1.7, 0, 0.27), (-0.8, 0.06, 0.29), (0.1, 0.0, 0.28), (1.0, -0.08, 0.25), (1.65, -0.04, 0.22)],
           [0.33, 0.31, 0.3, 0.27, 0.25], 8, BARK_OAK, 0.07, moss=1.0, cap_end=WOOD, cap_start=WOOD_DARK)
    limb(m, (-0.5, 0.1, 0.42), (0.35, 0.6, 1), 0.65, 0.1, BARK_OAK, 0.2, 2, 5)
    limb(m, (0.7, -0.15, 0.3), (0.4, -1, 0.5), 0.8, 0.08, BARK_OAK, 0.3, 3, 4)
    for x, r in ((-1.2, 0.14), (-0.95, 0.1), (0.25, 0.12)):
        shelf_fungus(m, (x, -0.27, m.u(0.3, 0.42)), (0, -1, 0), r)
    return m


def branch(seed):
    m = Mesh(seed)
    p = limb(m, (-0.8, 0, 0.05), (1, 0.1, 0.02), 1.7, 0.06, BARK_DEAD, 0.14, 4, 5, 0.0)
    for t, s in ((0.35, 1), (0.55, -1), (0.72, 1)):
        limb(m, along(p, t), (0.8, s, 0.12), m.u(0.35, 0.6), 0.032, BARK_DEAD, 0.25, 2, 3, 0.0)
    return m


def mushrooms(seed, items, **style):
    """items: (x, y, height, cap radius)"""
    m = Mesh(seed)
    for x, y, h, r in items:
        mushroom(m, (x, y, 0), h, r, **style)
    return m



def ancient_oak(seed, height, spread, dark=False):
    """A tree older than the roads: a trunk two arms can't reach round,
    buttress roots, great mossy limbs and a crown like a hill of leaves.
    Dark, it has lost most of its leaves and hangs with grey beards."""
    m = Mesh(seed)
    bark = BARK_GRIM if dark else mix(BARK_OAK, BARK_GRIM, 0.35)
    pts, radii = gnarled_trunk(m, height * 0.42, 1.25, 0.72, 1.6, 0.3, steps=8)
    m.tube(pts, radii, 12, bark, jitter=0.1, moss=0.85)
    raised_roots(m, 1.1, 8, bark, 0.55)
    a0 = m.u(0, math.tau)
    crown = []
    for k in range(7):
        a = a0 + math.tau * k / 7 + m.u(-0.25, 0.25)
        b = limb(m, along(pts, m.u(0.6, 0.98)), polar(a, 1, m.u(0.15, 0.55)), spread * m.u(0.62, 0.85),
                 m.u(0.34, 0.46), bark, kink=0.32, steps=4, sides=7, lift=0.1)
        if dark:
            claw(m, b[-2], polar(a + m.u(-0.6, 0.6), 1, 0.4), spread * 0.35, 0.12, bark, 2)
            for i in (1, 2, 3):
                top = b[i]
                ln = m.u(0.8, 2.2)
                m.tube([top, top + Vector((m.u(-.1, .1), m.u(-.1, .1), -ln * 0.5)),
                        top + Vector((m.u(-.15, .15), m.u(-.15, .15), -ln))], [0.07, 0.05, 0], 3, BEARD)
            if m.rng.random() < 0.6:
                r = spread * 0.22
                crown.append((b[-1] + Vector((0, 0, r * 0.2)), (r, r, r * 0.6)))
        else:
            r = spread * m.u(0.34, 0.44)
            crown.append((b[-1] + Vector((0, 0, r * 0.3)), (r, r * m.u(0.85, 1.1), r * 0.62)))
            r2 = r * 0.8
            crown.append((b[2] + Vector((m.u(-.6, .6), m.u(-.6, .6), height * 0.14)), (r2, r2, r2 * 0.7)))
    if not dark:
        crown.append((pts[-1] + Vector((0, 0, height * 0.22)), (spread * 0.5, spread * 0.5, height * 0.16)))
    fa = a0 + 0.9
    for _ in range(5):
        shelf_fungus(m, along(pts, m.u(0.08, 0.5)) + polar(fa + m.u(-1.2, 1.2), 1.0), polar(fa, 1), m.u(0.16, 0.26))
    # a hollow at the foot, big enough for a fox
    m.hull([along(pts, 0.06) + polar(fa + 2.4, 1.05) + Vector((x * 0.28, y * 0.12, z * 0.42))
            for x, y, z in ((-1, 0, 0), (1, 0, 0), (0, 0, 1), (-0.6, 0, -0.4), (0.6, 0, -0.4), (0, 1, 0))], HOLLOW)
    if crown:
        m.blobs(crown, mix(LEAF_OAK, NEEDLE, 0.45 if dark else 0.15), 0.18)
    return m


def flowers(seed, n, spread, palette):
    """A tuft of meadow flowers among grass."""
    m = Mesh(seed)
    for _ in range(n):
        p = polar(m.u(0, math.tau), spread * math.sqrt(m.u(0, 1)))
        h = m.u(0.18, 0.42)
        top = p + Vector((m.u(-0.05, 0.05), m.u(-0.05, 0.05), h))
        m.tube([p - Vector((0, 0, 0.03)), top], [0.012, 0.008], 3, GRASS)
        col = palette[m.rng.randrange(len(palette))]
        a0 = m.u(0, math.tau)
        c = m.vert(top + Vector((0, 0, 0.012)))
        petals = [m.vert(top + polar(a0 + math.tau * k / 5, m.u(0.04, 0.065), m.u(-0.01, 0.015))) for k in range(5)]
        for k in range(5):
            m.tri(c, petals[k], petals[(k + 1) % 5], col)
            m.tri(c, petals[(k + 1) % 5], petals[k], col)
        m.bead(top + Vector((0, 0, 0.015)), 0.018, PETAL_YELLOW if col != PETAL_YELLOW else (150, 90, 40))
    for _ in range(n // 2):
        p = polar(m.u(0, math.tau), spread * math.sqrt(m.u(0, 1)))
        m.tube([p, p + Vector((m.u(-0.06, 0.06), m.u(-0.06, 0.06), m.u(0.2, 0.32)))], [0.02, 0], 3, GRASS)
    return m


def ruin(seed):
    """What is left of an old hall of the first kings: two broken columns on a
    worn plinth, a fallen drum and a lintel stone, ivy and moss over all."""
    m = Mesh(seed)
    for k, (x, h) in enumerate(((-1.3, 3.4), (1.3, 1.9))):
        for z0 in (0.0, 0.25):
            pass
        # plinth block
        m.hull([Vector((x + sx * 0.55 + m.u(-.03, .03), sy * 0.55 + m.u(-.03, .03), z)) for sx in (-1, 1) for sy in (-1, 1)
                for z in (-0.2, 0.32)], STONE_OLD, moss=0.7)
        # fluted drums, each a little off the last
        z, off = 0.32, Vector((x, 0, 0))
        while z < h:
            dh = m.u(0.55, 0.8)
            top = min(h, z + dh)
            r = 0.38 - 0.02 * (z / 3)
            ring = []
            for zz in (z, top):
                for j in range(10):
                    a = math.tau * j / 10
                    rr = r * (0.92 if j % 2 else 1.0)
                    ring.append(off + polar(a, rr, zz))
            if top >= h:  # broken top: a jagged slant
                ring = [p if p.z < top - 0.01 else p - Vector((0, 0, m.u(0, 0.45))) for p in ring]
            m.hull(ring, mix(STONE_OLD, ROCK, m.u(0, 0.4)), moss=0.55)
            off += Vector((m.u(-0.04, 0.04), m.u(-0.04, 0.04), 0))
            z = top
        # ivy climbing the column
        p = Vector((x + 0.36, 0.1, 0.1))
        line, rr = [p.copy()], []
        for i in range(6):
            a = 0.6 * i
            line.append(Vector((x + math.cos(a) * 0.4, math.sin(a) * 0.4, 0.1 + (h - 0.4) * (i + 1) / 6)))
        m.tube(line, [0.05] * (len(line) - 1) + [0], 4, IVY)
        for q in line[1:-1]:
            m.blobs([(q, (0.22, 0.22, 0.16))], IVY, 0.25, detail=1)
    # the fallen lintel, carved with a worn band, and a toppled drum
    m.hull([Vector((x, y, z)) for x in (-1.2, 1.4) for y in (1.1, 1.7) for z in (0.0, 0.5)], mix(STONE_OLD, ROCK, 0.2), moss=0.8)
    drum = []
    for zz in (-0.35, 0.35):
        for j in range(10):
            a = math.tau * j / 10
            drum.append(Vector((0.4 + zz, -1.5 + math.cos(a) * 0.35, 0.33 + math.sin(a) * 0.35)))
    m.hull(drum, STONE_OLD, moss=0.7)
    m.rock((-2.2, -0.9, 0.05), (0.4, 0.35, 0.3), STONE_OLD, 0.6)
    return m

ASSETS = {
    # name: (builder, suggested collision radius, 0 = walk through)
    "tree_oak_a": (lambda: oak(11, 8.5, 3.1, 6), 0.6),
    "tree_oak_b": (lambda: oak(24, 7.2, 3.6, 7), 0.6),
    "tree_beech_a": (lambda: beech(31, 11.5, 2.6), 0.45),
    "tree_beech_b": (lambda: beech(37, 9.5, 2.3), 0.45),
    "tree_fir_a": (lambda: fir(41, 12.5, 2.3, 8, 0.26), 0.4),
    "tree_fir_b": (lambda: fir(45, 10.0, 2.1, 7, 0.16), 0.35),
    "tree_fir_young": (lambda: fir(49, 3.6, 1.05, 5, 0.06), 0.3),
    "tree_dead_a": (lambda: dead_tree(52, 7.0, 0.5, 5), 0.5),
    "tree_dead_b": (lambda: dead_tree(58, 5.2, 0.9, 4), 0.5),
    "tree_spooky_a": (lambda: spooky_gnarled(130, 9.0, False), 0.7),
    "tree_spooky_b": (lambda: spooky_weeping(133, 9.5), 0.45),
    "tree_spooky_c": (lambda: spooky_crooked(136, 5.0), 0.7),
    "rock_mossy_a": (lambda: mossy_boulders(140, [((0, 0, 0.5), (1.6, 1.35, 1.25)), ((1.35, 0.7, 0.2), (0.7, 0.6, 0.55))]), 1.5),
    "rock_mossy_b": (lambda: mossy_boulders(143, [((0, 0, 0.25), (1.25, 1.05, 0.8))]), 1.15),
    "rock_mossy_c": (lambda: mossy_boulders(146, [((0, 0, 0.6), (2.0, 1.6, 1.6)), ((-0.4, 0.3, 1.9), (1.1, 1.0, 0.8)),
                                                   ((1.7, -0.6, 0.15), (0.6, 0.55, 0.45))]), 1.9),
    "tree_spooky_eyes": (lambda: spooky_gnarled(150, 8.0, True), 0.7),
    "tree_ancient": (lambda: ancient_oak(160, 17.0, 7.5), 1.5),
    "tree_ancient_dark": (lambda: ancient_oak(166, 23.0, 8.0, True), 1.5),
    "flowers_a": (lambda: flowers(170, 14, 0.5, (PETAL_WHITE, PETAL_WHITE, PETAL_YELLOW)), 0),
    "flowers_b": (lambda: flowers(173, 11, 0.45, (PETAL_BLUE, PETAL_PINK, PETAL_WHITE)), 0),
    "ruin_columns": (lambda: ruin(176), 1.4),
    "rock_small": (lambda: rocks(61, ((0, 0, 0.06), (0.34, 0.28, 0.24), 0.1)), 0),
    "rock_medium": (lambda: rocks(64, ((0, 0, 0.15), (0.75, 0.6, 0.6), 0.4)), 0.7),
    "rock_boulder": (lambda: rocks(67, ((0, 0, 0.34), (1.5, 1.2, 1.35), 0.7)), 1.4),
    "rock_cluster": (lambda: rocks(70, ((0, 0, 0.2), (0.75, 0.6, 0.65), 0.7), ((0.85, 0.3, 0.1), (0.42, 0.5, 0.36), 0.4),
                                   ((-0.6, 0.65, 0.08), (0.36, 0.3, 0.27), 0.4), ((0.3, -0.75, 0.05), (0.26, 0.3, 0.2), 0.1),
                                   ((-0.8, -0.4, 0.03), (0.17, 0.14, 0.13), 0)), 0.9),
    "rock_outcrop": (lambda: outcrop(73), 1.9),
    "rune_stone": (lambda: rune_stone(76), 0.6),
    "bush_a": (lambda: bush(81, 5, 0.85, 1.0), 0),
    "bush_b": (lambda: bush(84, 4, 0.6, 0.75, 14), 0),
    "bramble": (lambda: bramble(87), 0),
    "fern_a": (lambda: fern(90, 9, 0.85), 0),
    "fern_b": (lambda: fern(93, 6, 0.55), 0),
    "grass_a": (lambda: grass(96, 18, 0.5, 0.25), 0),
    "grass_b": (lambda: grass(99, 10, 0.35, 0.14), 0),
    "stump_cut": (lambda: stump(102, True), 0.5),
    "stump_broken": (lambda: stump(105, False, 0.4, 0.8, True), 0.5),
    "log_fallen": (lambda: log(108), 0),
    "branch_fallen": (lambda: branch(111), 0),
    "mushroom_fly_agaric": (lambda: mushrooms(114, [(0, 0, 0.3, 0.17), (0.2, 0.1, 0.19, 0.11), (-0.12, 0.17, 0.12, 0.07)],
                                              cap=CAP_RED, dots=8), 0),
    "mushroom_bolete": (lambda: mushrooms(117, [(0, 0, 0.2, 0.15), (0.19, -0.06, 0.13, 0.1)],
                                          cap=CAP_BROWN, dome=0.75), 0),
    "mushroom_glow": (lambda: mushrooms(120, [(0, 0, 0.36, 0.13), (0.16, 0.06, 0.24, 0.09), (-0.13, 0.1, 0.28, 0.1),
                                              (0.04, -0.17, 0.17, 0.07), (-0.16, -0.1, 0.12, 0.05)],
                                        cap=GLOW, stem=(94, 130, 104), dome=0.95, glow=True), 0),
}


# ----------------------------------------------------------- bake and export

def bake(m):
    """One display color per face: base tint, moss, sky light and occlusion."""
    g = len(m.v)
    verts = m.v + [Vector(p) for p in ((-40, -40, 0), (40, -40, 0), (40, 40, 0), (-40, 40, 0))]
    bvh = BVHTree.FromPolygons(verts, [f[:3] for f in m.f] + [(g, g + 1, g + 2), (g, g + 2, g + 3)])
    reach = min(2.5, max(0.35, max(v.z for v in m.v) * 0.3))
    rng = random.Random(m.seed * 7 + 1)
    dirs = []
    for i in range(48):  # even spread over the sphere
        z = 1 - (2 * i + 1) / 48
        dirs.append(polar(i * 2.39996, math.sqrt(1 - z * z), z))
    key = Vector((-0.45, -0.55, 0.7)).normalized()
    out = []
    for a, b, c, col, moss, glow in m.f:
        if glow:
            out.append(mix(col, (40, 150, 80), rng.uniform(0, 0.3)))
            continue
        pa, pb, pc = m.v[a], m.v[b], m.v[c]
        n = (pb - pa).cross(pc - pa).normalized()
        mid = (pa + pb + pc) / 3
        if moss > 0 and n.z > 0.15:
            k = n.z * 0.9 + noise.noise(mid * 1.7 + Vector((m.seed, 0, 0))) * 0.9 - (0.95 - moss * 0.75)
            col = mix(col, MOSS, max(0.0, min(1.0, k * 3)) * 0.85)
        p = Vector((mid.x, mid.y, max(mid.z, 0.01))) + n * 0.01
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
        # mostly light from above, so models can be turned freely in the game
        k = (0.62 + 0.34 * n.z + 0.2 * max(0.0, n.dot(key))) * ao * rng.uniform(0.93, 1.07)
        out.append(mix((col[0] * k, col[1] * k, col[2] * k), (26, 24, 40), 0.22 * (1 - ao)))
    return out


def make_material(name, show_colors):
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
    return mat


def to_object(name, m, mat):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in m.v], [], [f[:3] for f in m.f])
    layer = me.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
    for poly, c in zip(me.polygons, bake(m)):
        for li in poly.loop_indices:
            layer.data[li].color = (*(min(1.0, max(0.0, x / 255)) for x in c), 1.0)
    me.color_attributes.active_color = layer
    me.materials.append(mat)
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


README = """# Forest assets

Low-poly forest set. Generated by `tools/gen_forest_assets.py`; change the script
and run it again instead of editing the files, or they will be overwritten:

```
blender -b --factory-startup --python-exit-code 1 -P tools/gen_forest_assets.py
```

- Units are metres, Y is up in the `.glb` files, and the origin is on the ground.
- Every file is one mesh with one material and no textures.
- Light and ambient occlusion are baked into the vertex colors, so Raylib's
  default shader is enough. Pass the fog color as the tint: `fogged(WHITE, pos, eye)`.
- The light is mostly from above, so models can be turned and scaled freely.
- Raylib uses the colors as they are. Viewers that treat them as linear, as the
  glTF standard says, show them too bright.
- `forest_assets.blend` holds the whole set for viewing in Blender.

```c
Model oak = LoadModel("assets/forest/tree_oak_a.glb");
DrawModelEx(oak, pos, (Vector3){ 0, 1, 0 }, angle, (Vector3){ 1, 1, 1 }, fogged(WHITE, pos, eye));
```

The collision radius is a suggestion; "none" means the player can walk through.

| File (`.glb`) | Triangles | Footprint (m) | Height (m) | Collision radius (m) |
| --- | --- | --- | --- | --- |
"""


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0  # no .blend1 backups
    os.makedirs(OUT, exist_ok=True)
    view, plain = make_material("forest_view", True), make_material("forest", False)
    rows, objs = [], []
    for name, (build, radius) in ASSETS.items():
        m = build()
        ob = to_object(name, m, plain)
        bpy.ops.object.select_all(action="DESELECT")
        ob.select_set(True)
        bpy.context.view_layer.objects.active = ob
        bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, name + ".glb"), export_format="GLB",
                                  use_selection=True, export_yup=True, export_animations=False,
                                  export_vertex_color="ACTIVE", export_texcoords=False)
        row = (name, len(m.f), ob.dimensions.x, ob.dimensions.y, max(v.z for v in m.v))
        print("ASSET %-22s %5d tris  %.2f x %.2f x %.2f" % row)
        rows.append("| `%s` | %d | %.1f x %.1f | %.1f | %s |\n" % (*row, radius or "none"))
        ob.data.materials[0] = view
        objs.append(ob)
    x = y = 0.0
    for i, ob in enumerate(objs):
        w = max(ob.dimensions.x, 1.0)
        ob.location = (x + w / 2, y, 0)
        x += w + 1.0
        if i in (12, 21, 26):
            x, y = 0.0, y - 8.0
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "forest_assets.blend"), compress=True)
    with open(os.path.join(OUT, "README.md"), "w", newline="\n") as f:
        f.write(README + "".join(rows))


main()
