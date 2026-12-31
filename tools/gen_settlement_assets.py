"""Generates the low-poly settlement building blocks in assets/settlement.

    blender -b --factory-startup --python-exit-code 1 -P tools/gen_settlement_assets.py

Units are metres, the origin sits on the ground in the middle of the footprint,
and the door faces -Y in Blender (+Z in the .glb, the game's "forward"). Each
model is built to the footprint listed for it in src/world/sites.c (MODELS):
width along X, depth along Y. Keep the two in step.

Textures come from one pixel-art atlas drawn in Aseprite
(tools/gen_settlement_textures.lua -> assets/textures/settlement.png): 4 x 4
tiles of 32 px. A vertex's U carries its tile: U = 16 * (tile + 1) + u, where
u and V repeat inside the tile (the game's fog shader does the wrapping). Light
and ambient occlusion are baked into grey vertex colours, as for the forest.
"""
import bpy
import math
import os
import random
from mathutils import Vector
from mathutils.bvhtree import BVHTree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "settlement")

# Atlas tiles (row-major in the 4 x 4 atlas) and how many metres one repeat covers.
PLASTER, TIMBER, THATCH, SHINGLE, PLANKS, FIELDSTONE, ASHLAR, WINDOW_LIT, \
    WINDOW_DARK, DOOR, CLOTH, HAY, CHAR, IRON, ROOFTILE, MOSS = range(16)
TILE_M = {PLASTER: 2.0, TIMBER: 1.0, THATCH: 1.5, SHINGLE: 1.5, PLANKS: 1.5, FIELDSTONE: 1.5,
          ASHLAR: 2.0, CLOTH: 1.5, HAY: 1.0, CHAR: 1.0, IRON: 0.5, ROOFTILE: 1.5, MOSS: 1.5,
          WINDOW_LIT: 1.0, WINDOW_DARK: 1.0, DOOR: 1.0}
Z = Vector((0, 0, 1))


class M:
    """A model as polygons, each with its atlas tile; 'fit' stretches the tile
    over the whole face once (doors, windows) instead of repeating it."""

    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.seed = seed
        self.v = []
        self.f = []  # (vertex indices, tile, fit)

    def u(self, a, b):
        return self.rng.uniform(a, b)

    def poly(self, pts, tile, out, fit=False):
        pts = [Vector(p) for p in pts]
        n = Vector((0, 0, 0))
        for i, a in enumerate(pts):
            b = pts[(i + 1) % len(pts)]
            n += Vector(((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)))
        if n.dot(Vector(out)) < 0:
            pts.reverse()
        base = len(self.v)
        self.v.extend(pts)
        self.f.append((list(range(base, base + len(pts))), tile, fit))

    def obox(self, c, ax, ay, az, hx, hy, hz, tile, top=None, bottom=False, sides=True):
        """Box around centre c with unit axes ax, ay, az and half sizes."""
        c, ax, ay, az = Vector(c), Vector(ax), Vector(ay), Vector(az)

        def p(i, j, k):
            return c + ax * (hx * i) + ay * (hy * j) + az * (hz * k)

        if sides:
            self.poly([p(1, -1, -1), p(1, 1, -1), p(1, 1, 1), p(1, -1, 1)], tile, ax)
            self.poly([p(-1, -1, -1), p(-1, 1, -1), p(-1, 1, 1), p(-1, -1, 1)], tile, -ax)
            self.poly([p(-1, 1, -1), p(1, 1, -1), p(1, 1, 1), p(-1, 1, 1)], tile, ay)
            self.poly([p(-1, -1, -1), p(1, -1, -1), p(1, -1, 1), p(-1, -1, 1)], tile, -ay)
        if top is not False:
            self.poly([p(-1, -1, 1), p(1, -1, 1), p(1, 1, 1), p(-1, 1, 1)], tile if top is None else top, az)
        if bottom:
            self.poly([p(-1, -1, -1), p(1, -1, -1), p(1, 1, -1), p(-1, 1, -1)], tile, -az)

    def box(self, x0, y0, z0, x1, y1, z1, tile, top=None, sides=True):
        self.obox(((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2), (1, 0, 0), (0, 1, 0), (0, 0, 1),
                  (x1 - x0) / 2, (y1 - y0) / 2, (z1 - z0) / 2, tile, top, sides=sides)

    def beam(self, a, b, size, tile=TIMBER, up=Z):
        """A square beam from a to b."""
        a, b = Vector(a), Vector(b)
        ax = (b - a).normalized()
        side = ax.cross(up)
        if side.length < 1e-4:
            side = ax.cross(Vector((1, 0, 0)))
        side.normalize()
        az = side.cross(ax).normalized()
        self.obox((a + b) / 2, ax, side, az, (b - a).length / 2, size / 2, size / 2, tile, None, True)

    def cyl(self, c, r0, r1, z0, z1, sides, tile, top=None, phase=0.0):
        c = Vector(c)
        ring = [(math.cos(phase + math.tau * k / sides), math.sin(phase + math.tau * k / sides)) for k in range(sides)]
        for k in range(sides):
            a, b = ring[k], ring[(k + 1) % sides]
            mid = Vector(((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, 0))
            pts = [c + Vector((a[0] * r0, a[1] * r0, z0)), c + Vector((b[0] * r0, b[1] * r0, z0))]
            if r1 > 0:
                pts += [c + Vector((b[0] * r1, b[1] * r1, z1)), c + Vector((a[0] * r1, a[1] * r1, z1))]
            else:
                pts += [c + Vector((0, 0, z1))]
            self.poly(pts, tile, mid + Vector((0, 0, 0.3 if r1 < r0 else 0)))
        if top is not False and r1 > 0:
            self.poly([c + Vector((x * r1, y * r1, z1)) for x, y in ring], tile if top is None else top, Z)

    def wheel(self, c, r, thick, sides, tile):
        """A disc standing up, its axle along X."""
        c = Vector(c)
        ring = [Vector((0, math.cos(math.tau * k / sides) * r, math.sin(math.tau * k / sides) * r)) for k in range(sides)]
        for s in (-1, 1):
            self.poly([c + p + Vector((s * thick / 2, 0, 0)) for p in ring], tile, (s, 0, 0))
        for k in range(sides):
            a, b = ring[k], ring[(k + 1) % sides]
            self.poly([c + a + Vector((-thick / 2, 0, 0)), c + b + Vector((-thick / 2, 0, 0)),
                       c + b + Vector((thick / 2, 0, 0)), c + a + Vector((thick / 2, 0, 0))], tile, (a + b) / 2)

    def face_quad(self, x, y, w, h, z0, n, tile, fit=True, off=0.035):
        """A flat rectangle on a wall: centred at (x, y), facing normal n (axis-aligned)."""
        n = Vector(n)
        t = Z.cross(n).normalized() if abs(n.z) < 0.9 else Vector((1, 0, 0))
        c = Vector((x, y, 0)) + n * off
        pts = [c + t * (-w / 2) + Z * z0, c + t * (w / 2) + Z * z0, c + t * (w / 2) + Z * (z0 + h), c + t * (-w / 2) + Z * (z0 + h)]
        self.poly(pts, tile, n, fit)


# ------------------------------------------------------------ house parts

def plinth(m, w, d, top=0.45, tile=FIELDSTONE):
    m.box(-w / 2 - 0.12, -d / 2 - 0.12, -2.0, w / 2 + 0.12, d / 2 + 0.12, top, tile)


def framed_walls(m, w, d, z0, z1, wall=PLASTER, frame=TIMBER, braces=True, posts=()):
    """Plaster walls with a timber frame standing slightly proud of them."""
    m.box(-w / 2, -d / 2, z0, w / 2, d / 2, z1, wall, top=False)
    if frame is None:
        return
    s, o = 0.2, 0.04
    for x in (-w / 2, w / 2):
        for y in (-d / 2, d / 2):
            m.box(x - s / 2 - (o if x < 0 else -o), y - s / 2 - (o if y < 0 else -o), z0,
                  x + s / 2 - (o if x < 0 else -o), y + s / 2 - (o if y < 0 else -o), z1, frame)
    for z in (z0 + 0.1, z1 - 0.1):   # sill and top plate
        m.box(-w / 2 - o, -d / 2 - o, z - 0.1, w / 2 + o, -d / 2 + 0.05, z + 0.1, frame)
        m.box(-w / 2 - o, d / 2 - 0.05, z - 0.1, w / 2 + o, d / 2 + o, z + 0.1, frame)
        m.box(-w / 2 - o, -d / 2 - o, z - 0.1, -w / 2 + 0.05, d / 2 + o, z + 0.1, frame)
        m.box(w / 2 - 0.05, -d / 2 - o, z - 0.1, w / 2 + o, d / 2 + o, z + 0.1, frame)
    for x in posts:   # posts on front and back
        for y in (-d / 2 - o, d / 2 + o):
            m.box(x - 0.09, y - 0.05, z0, x + 0.09, y + 0.05, z1, frame)
    if braces:   # diagonal braces on the side walls, in a mirrored K
        for x in (-w / 2 - o, w / 2 + o):
            for sy in (-1, 1):
                a = Vector((x, sy * (d / 2 - 0.15), z0 + 0.2))
                b = Vector((x, sy * 0.25, z1 - 0.2))
                m.beam(a, b, 0.14, frame, up=Vector((1, 0, 0)))


def gable_roof(m, length, span, eave, ridge, along_x, over_len=0.4, over_span=0.5, thick=0.3,
               tile=THATCH, under=TIMBER, gable=PLASTER, gable_frame=TIMBER):
    """A pitched roof: ridge along X (along_x) or Y, with gable walls under it."""
    def P(a, b, z):
        return Vector((a, b, z)) if along_x else Vector((b, a, z))

    L, S = length / 2 + over_len, span / 2 + over_span
    drop = (ridge - eave) / (span / 2) * over_span
    ez = eave - drop
    for s in (-1, 1):
        lo = [P(-L, s * S, ez), P(L, s * S, ez)]
        hi = [P(L, 0, ridge), P(-L, 0, ridge)]
        out = P(0, s * 1.0, (span / 2) / (ridge - eave) if ridge > eave else 1)
        m.poly([lo[0], lo[1], hi[0] + Vector((0, 0, thick)), hi[1] + Vector((0, 0, thick))], tile, out)
        lo_up = [p + Vector((0, 0, thick)) for p in lo]
        m.poly([lo[0], lo[1], lo_up[1], lo_up[0]], under, P(0, s, 0))                # eave edge
        m.poly([lo[0], lo[1], hi[0], hi[1]], under, P(0, -s, -1))                     # underside
        for e in (-1, 1):                                                            # verge edges
            m.poly([P(e * L, s * S, ez), P(e * L, 0, ridge), P(e * L, 0, ridge + thick), P(e * L, s * S, ez + thick)],
                   under, P(e, 0, 0))
    for e in (-1, 1):   # gable triangles
        g = length / 2
        m.poly([P(e * g, -span / 2, eave), P(e * g, span / 2, eave), P(e * g, 0, ridge)], gable, P(e, 0, 0))
        if gable_frame is not None:
            m.beam(P(e * (g + 0.04), 0, eave), P(e * (g + 0.04), 0, ridge - 0.1), 0.16, gable_frame)
            m.beam(P(e * (g + 0.04), -span / 2 + 0.2, eave + 0.1), P(e * (g + 0.04), span / 2 - 0.2, eave + 0.1), 0.16, gable_frame)


def windows(m, items, tile=WINDOW_LIT):
    """items: (x, y, normal, width, height, bottom); a timber sill under each."""
    for x, y, n, w, h, z in items:
        m.face_quad(x, y, w, h, z, n, tile)
        n = Vector(n)
        t = Z.cross(n).normalized()
        c = Vector((x, y, z - 0.06)) + n * 0.08
        m.obox(c, t, n, Z, w / 2 + 0.1, 0.08, 0.06, TIMBER)


# ------------------------------------------------------------ models

def cottage():
    m = M(11)
    w, d = 6.0, 5.0
    plinth(m, w, d)
    framed_walls(m, w, d, 0.45, 2.9, posts=(-0.75, 0.75))
    m.face_quad(0, -d / 2, 1.0, 1.9, 0.45, (0, -1, 0), DOOR, off=0.05)
    windows(m, [(-2.0, -d / 2, (0, -1, 0), 0.7, 0.7, 1.45), (2.0, -d / 2, (0, -1, 0), 0.7, 0.7, 1.45),
                (-1.6, d / 2, (0, 1, 0), 0.7, 0.7, 1.45), (w / 2, 0.0, (1, 0, 0), 0.6, 0.6, 1.5),
                (-w / 2, 0.0, (-1, 0, 0), 0.6, 0.6, 1.5)])
    gable_roof(m, w, d, 2.9, 5.5, True, thick=0.38)
    m.box(1.7, 0.4, 3.2, 2.4, 1.1, 6.2, FIELDSTONE)   # chimney
    return m


def longhouse():
    m = M(12)
    w, d = 10.0, 6.0
    plinth(m, w, d)
    framed_walls(m, w, d, 0.45, 2.6, posts=(-3.2, -1.2, 1.2, 3.4))
    m.face_quad(-2.2, -d / 2, 1.0, 1.8, 0.45, (0, -1, 0), DOOR, off=0.05)
    m.face_quad(2.3, -d / 2, 2.0, 1.95, 0.45, (0, -1, 0), DOOR, off=0.05)   # the barn door
    windows(m, [(-4.2, -d / 2, (0, -1, 0), 0.7, 0.6, 1.4), (-0.2, -d / 2, (0, -1, 0), 0.7, 0.6, 1.4),
                (-2.5, d / 2, (0, 1, 0), 0.7, 0.6, 1.4), (2.5, d / 2, (0, 1, 0), 0.7, 0.6, 1.4),
                (-w / 2, 0.0, (-1, 0, 0), 0.6, 0.6, 1.4)])
    gable_roof(m, w, d, 2.6, 5.6, True, thick=0.38, over_len=0.5)
    m.box(-3.6, -0.3, 3.5, -2.9, 0.4, 6.0, FIELDSTONE)
    return m


def townhouse():
    m = M(13)
    w, d = 6.0, 7.0
    plinth(m, w, d, top=0.4, tile=ASHLAR)
    m.box(-w / 2, -d / 2, 0.4, w / 2, d / 2, 3.2, ASHLAR, top=False)            # stone ground floor
    m.box(-w / 2 - 0.1, -d / 2 - 0.5, 3.05, w / 2 + 0.1, d / 2 + 0.1, 3.3, TIMBER)  # floor beams of the jetty
    # the jettied upper floor reaches 0.4 m over the street
    m.box(-w / 2, -d / 2 - 0.4, 3.3, w / 2, d / 2, 6.1, PLASTER, top=False)
    o = 0.04
    for x in (-w / 2, -1.0, 1.0, w / 2):
        m.box(x - 0.1, -d / 2 - 0.4 - o, 3.3, x + 0.1, -d / 2 - 0.3, 6.1, TIMBER)
    m.box(-w / 2, -d / 2 - 0.4 - o, 4.65, w / 2, -d / 2 - 0.3, 4.8, TIMBER)
    for sx in (-1, 1):
        m.beam((sx * w / 2, -d / 2 - 0.4 - o, 3.4), (sx * 1.1, -d / 2 - 0.4 - o, 4.6), 0.13, TIMBER, up=Vector((0, 1, 0)))
        m.beam((sx * (w / 2 + o), -d / 2, 3.4), (sx * (w / 2 + o), d / 2, 6.0), 0.14, TIMBER, up=Vector((1, 0, 0)))
    m.face_quad(-1.2, -d / 2, 1.1, 2.1, 0.4, (0, -1, 0), DOOR, off=0.05)
    windows(m, [(1.5, -d / 2, (0, -1, 0), 1.0, 0.9, 1.4),
                (-2.0, -d / 2 - 0.4, (0, -1, 0), 0.75, 0.95, 5.0), (0.0, -d / 2 - 0.4, (0, -1, 0), 0.75, 0.95, 5.0),
                (2.0, -d / 2 - 0.4, (0, -1, 0), 0.75, 0.95, 5.0), (0.0, -d / 2 - 0.4, (0, -1, 0), 0.6, 0.6, 3.75),
                (w / 2, -1.5, (1, 0, 0), 0.7, 0.9, 4.5), (w / 2, 1.5, (1, 0, 0), 0.7, 0.9, 4.5),
                (-w / 2, -1.5, (-1, 0, 0), 0.7, 0.9, 4.5), (-w / 2, 1.5, (-1, 0, 0), 0.7, 0.9, 4.5),
                (0.0, d / 2, (0, 1, 0), 0.8, 0.8, 4.5)])
    # gable to the street: the ridge runs along Y; the front gable sits over the jetty
    gable_roof(m, d + 0.4, w, 6.1, 9.4, False, over_len=0.35, over_span=0.45, thick=0.32, tile=ROOFTILE)
    m.face_quad(0.0, -d / 2 - 0.65, 0.6, 0.8, 7.0, (0, -1, 0), WINDOW_LIT, off=0.08)
    m.box(1.2, 1.5, 8.0, 1.9, 2.2, 9.9, FIELDSTONE)
    return m


def house_ruin():
    m = M(14)
    w, d = 6.0, 5.0
    plinth(m, w, d)
    rng = m.rng
    t = 0.28

    def wall(a0, a1, fixed, along_x, gaps):
        a = a0
        while a < a1 - 0.01:
            b = min(a + rng.uniform(0.45, 0.8), a1)
            mid = (a + b) / 2
            if not any(g0 < mid < g1 for g0, g1 in gaps):
                h = rng.uniform(0.7, 2.7) if rng.random() < 0.8 else rng.uniform(0.2, 0.6)
                if along_x:
                    m.box(a, fixed - t / 2, 0.45, b, fixed + t / 2, 0.45 + h, PLASTER, top=CHAR)
                else:
                    m.box(fixed - t / 2, a, 0.45, fixed + t / 2, b, 0.45 + h, PLASTER, top=CHAR)
                if h > 1.4 and rng.random() < 0.5:   # soot on the top
                    if along_x:
                        m.box(a - 0.01, fixed - t / 2 - 0.02, 0.45 + h - 0.5, b + 0.01, fixed + t / 2 + 0.02, 0.45 + h, CHAR, top=CHAR)
                    else:
                        m.box(fixed - t / 2 - 0.02, a - 0.01, 0.45 + h - 0.5, fixed + t / 2 + 0.02, b + 0.01, 0.45 + h, CHAR, top=CHAR)
            a = b

    wall(-w / 2, w / 2, -d / 2, True, [(-0.6, 0.6)])
    wall(-w / 2, w / 2, d / 2, True, [(1.0, 1.8)])
    wall(-d / 2, d / 2, -w / 2, False, [])
    wall(-d / 2, d / 2, w / 2, False, [(-0.5, 0.4)])
    for x, y, h in ((-w / 2, -d / 2, 2.9), (w / 2, -d / 2, 1.6), (w / 2, d / 2, 3.1), (-w / 2, d / 2, 2.2)):
        m.box(x - 0.13, y - 0.13, 0.45, x + 0.13, y + 0.13, 0.45 + h, CHAR)
    m.beam((-w / 2, d / 2, 3.2), (0.4, 0.2, 0.5), 0.2, CHAR)          # fallen rafters
    m.beam((w / 2, d / 2, 3.5), (1.5, -1.2, 0.5), 0.2, CHAR)
    m.beam((-2.5, -1.8, 0.55), (1.6, -0.6, 0.55), 0.22, CHAR)
    m.box(1.7, 0.4, 0.45, 2.4, 1.1, 4.8, FIELDSTONE)                    # the chimney still stands
    for _ in range(5):   # rubble
        x, y = rng.uniform(-2.3, 2.3), rng.uniform(-1.8, 1.8)
        s = rng.uniform(0.25, 0.5)
        m.box(x - s, y - s * 0.7, 0.4, x + s, y + s * 0.7, 0.45 + s * 0.6, FIELDSTONE)
    return m


def chapel():
    m = M(15)
    w, d = 8.0, 14.0
    m.box(-w / 2 - 0.15, -d / 2 - 0.15, -2.0, w / 2 + 0.15, d / 2 + 0.15, 0.4, FIELDSTONE)
    m.box(-w / 2, -d / 2, 0.4, w / 2, d / 2, 6.0, ASHLAR, top=False)
    gable_roof(m, d, w, 6.0, 10.4, False, over_len=0.3, over_span=0.4, thick=0.3, tile=SHINGLE,
               gable=ASHLAR, gable_frame=None)
    for y in (-3.0, 0.0, 3.0, 6.0):   # buttresses and tall windows between them
        for sx in (-1, 1):
            m.box(sx * w / 2 - 0.35, y - 0.35, 0.4, sx * w / 2 + 0.35, y + 0.35, 4.2, ASHLAR)
            if y < 6.0:
                m.face_quad(sx * w / 2, y + 1.5, 0.7, 1.9, 2.4, (sx, 0, 0), WINDOW_LIT)
    m.face_quad(0.0, d / 2, 1.2, 1.2, 6.8, (0, 1, 0), WINDOW_LIT)
    # the bell tower over the door
    tw, ty0, ty1 = 3.4, -d / 2 - 0.2, -d / 2 + 3.2
    m.box(-tw / 2, ty0, 0.4, tw / 2, ty1, 13.0, ASHLAR)
    m.box(-tw / 2 - 0.15, ty0 - 0.15, 12.6, tw / 2 + 0.15, ty1 + 0.15, 13.0, ASHLAR)
    cy = (ty0 + ty1) / 2
    for n, (x, y) in (((0, -1, 0), (0, ty0)), ((0, 1, 0), (0, ty1)), ((1, 0, 0), (tw / 2, cy)), ((-1, 0, 0), (-tw / 2, cy))):
        m.face_quad(x, y, 1.0, 1.4, 10.8, n, WINDOW_DARK)
    m.face_quad(0.0, ty0, 1.4, 2.6, 0.4, (0, -1, 0), DOOR, off=0.05)
    m.face_quad(0.0, ty0, 0.6, 0.9, 6.0, (0, -1, 0), WINDOW_LIT)
    m.cyl((0, cy, 0), tw * 0.74, 0.0, 13.0, 19.0, 4, SHINGLE, phase=math.pi / 4)
    m.beam((0, cy, 18.6), (0, cy, 19.0 + 0.0), 0.08, IRON)
    return m


def well():
    m = M(16)
    m.cyl((0, 0, 0), 1.1, 1.1, -0.5, 0.85, 8, FIELDSTONE, top=False)
    m.cyl((0, 0, 0), 0.8, 0.8, 0.85, 0.35, 8, FIELDSTONE, top=False)       # inside of the ring
    ring_top = [(math.cos(math.tau * k / 8), math.sin(math.tau * k / 8)) for k in range(8)]
    for k in range(8):
        a, b = ring_top[k], ring_top[(k + 1) % 8]
        m.poly([(a[0] * 0.8, a[1] * 0.8, 0.85), (b[0] * 0.8, b[1] * 0.8, 0.85), (b[0] * 1.1, b[1] * 1.1, 0.85), (a[0] * 1.1, a[1] * 1.1, 0.85)], FIELDSTONE, Z)
    m.poly([(x * 0.8, y * 0.8, 0.4) for x, y in ring_top], CHAR, Z)            # dark water
    for x in (-0.95, 0.95):
        m.box(x - 0.09, -0.09, 0.85, x + 0.09, 0.09, 2.3, TIMBER)
    m.beam((-1.05, 0, 1.75), (1.05, 0, 1.75), 0.12, TIMBER)
    m.beam((0.2, 0, 1.75), (0.2, 0, 1.25), 0.03, IRON)
    m.box(0.05, -0.15, 0.95, 0.35, 0.15, 1.25, PLANKS)                         # bucket
    gable_roof(m, 2.1, 1.4, 2.25, 2.55, True, over_len=0.15, over_span=0.25, thick=0.1, tile=SHINGLE,
               gable=PLANKS, gable_frame=None)
    return m


def stall():
    m = M(17)
    m.box(-1.5, -1.0, 0.0, 1.5, -0.55, 1.0, PLANKS, top=TIMBER)
    for x in (-1.45, 1.45):
        m.box(x - 0.06, -1.0, 0.0, x + 0.06, -0.88, 2.05, TIMBER)
        m.box(x - 0.06, 0.88, 0.0, x + 0.06, 1.0, 2.45, TIMBER)
    for s in (0, 1):   # cloth canopy, both faces, sagging a little
        z = 0.0 if s else -0.02
        pts = [(-1.65, -1.3, 2.0 + z), (1.65, -1.3, 2.0 + z), (1.65, 1.05, 2.5 + z), (-1.65, 1.05, 2.5 + z)]
        m.poly(pts, CLOTH, (0, -0.2, 1) if s else (0, 0.2, -1))
    m.box(-1.1, -0.95, 1.0, -0.5, -0.6, 1.3, PLANKS)                            # wares
    m.box(0.3, -0.95, 1.0, 0.8, -0.62, 1.2, HAY)
    m.cyl((0.5, 0.4, 0), 0.25, 0.25, 0.0, 0.6, 6, PLANKS)
    return m


def wall_piece():
    m = M(18)
    t, L = 0.8, 2.0
    m.box(-t, -L, -2.0, t, L, 4.9, ASHLAR, top=ASHLAR)
    m.box(-t - 0.05, -L, -2.0, t + 0.05, L, 0.5, FIELDSTONE, top=MOSS)       # mossy footing
    for sx in (-1, 1):
        for y in (-1.0, 1.0):
            x0, x1 = (t - 0.35, t) if sx > 0 else (-t, -t + 0.35)
            m.box(x0, y - 0.5, 4.9, x1, y + 0.5, 5.8, ASHLAR)
    return m


def tower():
    m = M(19)
    m.cyl((0, 0, 0), 2.75, 2.6, -2.0, 8.5, 10, ASHLAR, top=False)
    m.cyl((0, 0, 0), 2.6, 2.9, 8.5, 9.1, 10, ASHLAR, top=TIMBER)
    m.cyl((0, 0, 0), 3.1, 0.0, 9.0, 13.0, 10, SHINGLE)
    m.cyl((0, 0, 0), 2.85, 2.85, -0.1, 0.7, 10, FIELDSTONE, top=False)
    for k in range(4):
        a = math.tau * k / 4 + 0.3
        n = (math.cos(a), math.sin(a), 0)
        c = Vector(n) * 2.62
        t = Z.cross(Vector(n)).normalized()
        for z in (3.5, 6.5):
            m.poly([c + t * -0.18 + Z * z, c + t * 0.18 + Z * z, c + t * 0.18 + Z * (z + 1.1), c + t * -0.18 + Z * (z + 1.1)],
                   WINDOW_DARK, n, True)
    return m


def fence():
    m = M(20)
    for y in (-0.95, 0.95):
        m.box(-0.07, y - 0.07, -0.2, 0.07, y + 0.07, 1.1, TIMBER)
    for z in (0.3, 0.6, 0.9):
        m.box(-0.03, -1.0, z - 0.09, 0.03, 1.0, z + 0.09, PLANKS)
    return m


def barrels():
    m = M(21)
    for x, y, r, h in ((-0.35, -0.3, 0.38, 0.95), (0.4, -0.2, 0.36, 0.9), (0.0, 0.42, 0.34, 1.05)):
        m.cyl((x, y, 0), r, r * 1.08, 0.0, h / 2, 8, PLANKS, top=False)
        m.cyl((x, y, 0), r * 1.08, r, h / 2, h, 8, PLANKS, top=PLANKS)
        for z in (0.15, h - 0.2):
            m.cyl((x, y, 0), r * 1.07 + 0.01, r * 1.07 + 0.01, z, z + 0.06, 8, IRON, top=False)
    return m


def crates():
    m = M(22)
    m.box(-0.7, -0.7, 0.0, 0.0, 0.0, 0.7, PLANKS)
    m.box(0.02, -0.6, 0.0, 0.7, 0.1, 0.65, PLANKS)
    m.obox((-0.3, -0.3, 0.95), (0.96, 0.28, 0), (-0.28, 0.96, 0), Z, 0.25, 0.25, 0.25, PLANKS)
    m.box(-0.5, 0.15, 0.0, 0.1, 0.7, 0.45, PLANKS)
    return m


def hay():
    m = M(23)
    m.box(-1.0, -0.7, 0.0, -0.05, 0.6, 0.6, HAY)
    m.box(0.05, -0.6, 0.0, 1.0, 0.7, 0.6, HAY)
    m.obox((-0.1, 0.0, 0.9), (0.98, 0.2, 0), (-0.2, 0.98, 0), Z, 0.48, 0.62, 0.3, HAY)
    return m


def cart():
    m = M(24)
    m.box(-0.8, -1.2, 0.55, 0.8, 1.4, 0.7, PLANKS)
    for x in (-0.8, 0.8):
        m.box(x - 0.04, -1.2, 0.7, x + 0.04, 1.4, 1.05, PLANKS)
    m.box(-0.8, 1.36, 0.7, 0.8, 1.44, 1.05, PLANKS)
    for x in (-0.95, 0.95):
        m.wheel((x, 0.2, 0.6), 0.6, 0.1, 10, PLANKS)
    m.beam((-0.95, 0.2, 0.6), (0.95, 0.2, 0.6), 0.1, TIMBER)
    m.beam((-0.25, -1.2, 0.6), (-0.15, -2.0, 0.3), 0.09, TIMBER)
    m.beam((0.25, -1.2, 0.6), (0.15, -2.0, 0.3), 0.09, TIMBER)
    m.obox((-0.2, 0.6, 0.95), (1, 0, 0), (0, 1, 0), Z, 0.3, 0.4, 0.25, CLOTH)   # sacks
    m.obox((0.35, 0.1, 0.92), (0.9, 0.4, 0), (-0.4, 0.9, 0), Z, 0.25, 0.3, 0.22, HAY)
    return m


def lantern():
    m = M(25)
    m.box(-0.08, -0.08, -0.2, 0.08, 0.08, 3.0, TIMBER)
    m.beam((0, 0, 2.85), (0.55, 0, 2.85), 0.08, TIMBER)
    m.beam((0.5, 0, 2.85), (0.5, 0, 2.65), 0.02, IRON)
    m.box(0.36, -0.14, 2.15, 0.64, 0.14, 2.17, IRON)
    for n, (x, y) in (((1, 0, 0), (0.64, 0)), ((-1, 0, 0), (0.36, 0)), ((0, 1, 0), (0.5, 0.14)), ((0, -1, 0), (0.5, -0.14))):
        m.face_quad(x, y, 0.28, 0.45, 2.17, n, WINDOW_LIT, off=0.0)
    m.cyl((0.5, 0, 0), 0.22, 0.0, 2.62, 2.85, 4, IRON, phase=math.pi / 4)
    m.box(-0.1, -0.1, 3.0, 0.1, 0.1, 3.2, IRON)
    return m


def gallows():
    m = M(26)
    m.box(-1.4, -0.6, 0.0, 1.4, 0.6, 0.5, PLANKS, top=PLANKS)
    m.box(-0.35, -0.3, 0.5, 0.45, 0.3, 0.52, CHAR)                                # the trapdoor
    for x in (-1.3, 1.3):
        m.box(x - 0.13, -0.13, 0.0, x + 0.13, 0.13, 4.0, TIMBER)
        m.beam((x, 0, 3.1), (x * 0.55, 0, 3.85), 0.12, TIMBER, up=Vector((0, 1, 0)))
    m.box(-1.55, -0.14, 3.8, 1.55, 0.14, 4.1, TIMBER)
    m.box(-0.13, -0.13, 4.1, 0.13, 0.13, 4.2, IRON)
    m.box(0.04, -0.02, 2.55, 0.08, 0.02, 3.8, CHAR)                               # rope and noose
    m.box(-0.04, -0.12, 2.3, 0.16, 0.12, 2.55, CHAR, top=False)
    return m


def scarecrow():
    m = M(27)
    m.box(-0.05, -0.05, -0.3, 0.05, 0.05, 1.7, TIMBER)
    m.beam((-0.7, 0, 1.45), (0.7, 0, 1.45), 0.07, TIMBER)
    m.box(-0.28, -0.16, 0.85, 0.28, 0.16, 1.55, CLOTH)
    m.box(-0.7, -0.12, 1.32, -0.28, 0.12, 1.52, CLOTH)
    m.box(0.28, -0.12, 1.32, 0.65, 0.12, 1.52, CLOTH)
    m.box(-0.08, -0.1, 0.55, 0.08, 0.1, 0.85, CLOTH)                              # tatters
    m.obox((0, 0, 1.75), (0.95, 0.3, 0), (-0.3, 0.95, 0), Z, 0.17, 0.15, 0.18, HAY)  # sack head, askew
    m.cyl((0, 0, 0), 0.3, 0.3, 1.9, 1.93, 8, CHAR)
    m.cyl((0.02, 0, 0), 0.16, 0.0, 1.93, 2.12, 6, CHAR)
    return m


# name: (builder, width, depth, height) -- must match MODELS in src/world/sites.c
ASSETS = {
    "cottage": (cottage, 6, 5, 6.2),
    "longhouse": (longhouse, 10, 6, 6.0),
    "townhouse": (townhouse, 6, 7, 9.8),
    "house_ruin": (house_ruin, 6, 5, 4.8),
    "chapel": (chapel, 8, 14, 19),
    "well": (well, 2.2, 2.2, 2.8),
    "stall": (stall, 3, 2, 2.6),
    "wall": (wall_piece, 1.6, 4, 5.8),
    "tower": (tower, 5.2, 5.2, 13),
    "fence": (fence, 0.3, 2, 1.1),
    "barrels": (barrels, 1.6, 1.6, 1.1),
    "crates": (crates, 1.4, 1.4, 1.2),
    "hay": (hay, 2, 1.4, 1.2),
    "cart": (cart, 1.8, 3.2, 1.4),
    "lantern": (lantern, 0.5, 0.5, 3.2),
    "gallows": (gallows, 3, 1.2, 4.2),
    "scarecrow": (scarecrow, 1.4, 0.4, 2.1),
}


# ----------------------------------------------------------- bake and export

def face_normal(m, idx):
    n = Vector((0, 0, 0))
    pts = [m.v[i] for i in idx]
    for i, a in enumerate(pts):
        b = pts[(i + 1) % len(pts)]
        n += Vector(((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)))
    return n.normalized() if n.length > 1e-9 else Vector((0, 0, 1))


def face_uv(m, idx, tile, fit):
    n = face_normal(m, idx)
    t = Z.cross(n) if abs(n.z) < 0.9 else Vector((1, 0, 0))
    t.normalize()
    b = n.cross(t).normalized()
    raw = [(m.v[i].dot(t), m.v[i].dot(b)) for i in idx]
    if fit:
        u0, u1 = min(p[0] for p in raw), max(p[0] for p in raw)
        w0, w1 = min(p[1] for p in raw), max(p[1] for p in raw)
        loc = [(0.02 + 0.96 * (p[0] - u0) / max(u1 - u0, 1e-6), 0.02 + 0.96 * (p[1] - w0) / max(w1 - w0, 1e-6)) for p in raw]
    else:
        s = TILE_M[tile]
        loc = [(p[0] / s, p[1] / s) for p in raw]
        du, dw = math.floor(min(p[0] for p in loc)), math.floor(min(p[1] for p in loc))
        loc = [(p[0] - du, p[1] - dw) for p in loc]
        assert max(p[0] for p in loc) < 15.9, "face too wide for its tile"
    # glTF flips V on export: store 1 + w (repeating) or w (fit) so the image's up is the world's up
    return [(16.0 * (tile + 1) + u, (w if fit else 1.0 + w)) for u, w in loc]


def bake(m):
    """One grey per face: sky light from above and occlusion."""
    tris, owner = [], []
    for fi, (idx, _, _) in enumerate(m.f):
        for k in range(1, len(idx) - 1):
            tris.append((idx[0], idx[k], idx[k + 1]))
            owner.append(fi)
    g = len(m.v)
    verts = m.v + [Vector(p) for p in ((-60, -60, 0), (60, -60, 0), (60, 60, 0), (-60, 60, 0))]
    bvh = BVHTree.FromPolygons(verts, tris + [(g, g + 1, g + 2), (g, g + 2, g + 3)])
    height = max(v.z for v in m.v)
    reach = min(3.0, max(0.5, height * 0.3))
    rng = random.Random(m.seed * 7 + 1)
    dirs = []
    for i in range(40):
        z = 1 - (2 * i + 1) / 40
        r = math.sqrt(1 - z * z)
        dirs.append(Vector((math.cos(i * 2.39996) * r, math.sin(i * 2.39996) * r, z)))
    key = Vector((-0.45, -0.55, 0.7)).normalized()
    out = []
    for idx, tile, _ in m.f:
        n = face_normal(m, idx)
        mid = sum((m.v[i] for i in idx), Vector()) / len(idx)
        p = Vector((mid.x, mid.y, max(mid.z, 0.02))) + n * 0.02
        hits = total = 0.0
        for d in dirs:
            w = d.dot(n)
            if w <= 0.05:
                continue
            total += w
            hit = bvh.ray_cast(p, d, reach)
            if hit[0] is not None:
                hits += w * (1 - 0.6 * hit[3] / reach)
        ao = 1 - 0.45 * hits / total if total else 1.0
        k = (0.74 + 0.22 * n.z + 0.14 * max(0.0, n.dot(key))) * ao * rng.uniform(0.95, 1.05)
        if tile in (WINDOW_LIT,):
            k = 1.0   # light from inside
        if mid.z < 0.6 and tile not in (WINDOW_LIT,):
            k *= 0.85 + 0.25 * max(0.0, mid.z) # damp, dark footings
        g = min(1.0, k)
        out.append((g, g * 0.98, g * 0.95))
    return out


def make_material(name):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (1, 1, 1, 1)
    bsdf.inputs["Roughness"].default_value = 1.0
    return mat


def to_object(name, m, mat):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in m.v], [], [f[0] for f in m.f])
    uv = me.uv_layers.new(name="UVMap")
    col = me.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
    colors = bake(m)
    for poly, (idx, tile, fit), c in zip(me.polygons, m.f, colors):
        uvs = face_uv(m, idx, tile, fit)
        # from_pydata keeps the vertex order of each face
        lookup = {vi: uvs[k] for k, vi in enumerate(idx)}
        for li in poly.loop_indices:
            vi = me.loops[li].vertex_index
            uv.data[li].uv = lookup[vi]
            col.data[li].color = (*c, 1.0)
    me.color_attributes.active_color = col
    me.materials.append(mat)
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


README = """# Settlement assets

Building blocks for the procedural villages and towns (src/world/sites.c).
Generated by `tools/gen_settlement_assets.py`; change the script and run it
again instead of editing the files:

```
blender -b --factory-startup --python-exit-code 1 -P tools/gen_settlement_assets.py
```

- Units are metres, Y is up in the `.glb` files, the origin is on the ground in
  the middle of the footprint, and the door faces +Z (the game's forward).
- Each model is built to the footprint in `MODELS` in src/world/sites.c, so the
  sim's collision boxes and the drawn walls agree.
- Texture: `assets/textures/settlement.png`, a 4 x 4 atlas of 32 px tiles drawn
  by `tools/gen_settlement_textures.lua` in Aseprite. U = 16 * (tile + 1) + u;
  the fog shader wraps u and V inside the tile.
- Light and occlusion are baked into grey vertex colours.
- `settlement_assets.blend` holds the whole set for viewing in Blender.

| File (`.glb`) | Triangles | Footprint (m) | Height (m) |
| --- | --- | --- | --- |
"""


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0
    os.makedirs(OUT, exist_ok=True)
    mat = make_material("settlement")
    rows, objs = [], []
    for name, (build, w, d, h) in ASSETS.items():
        m = build()
        ob = to_object(name, m, mat)
        bpy.ops.object.select_all(action="DESELECT")
        ob.select_set(True)
        bpy.context.view_layer.objects.active = ob
        bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, name + ".glb"), export_format="GLB",
                                  use_selection=True, export_yup=True, export_animations=False,
                                  export_vertex_color="ACTIVE", export_texcoords=True)
        tris = sum(len(idx) - 2 for idx, _, _ in m.f)
        top = max(v.z for v in m.v)
        print("ASSET %-12s %5d tris  %.2f x %.2f x %.2f (nominal %.1f x %.1f x %.1f)" %
              (name, tris, ob.dimensions.x, ob.dimensions.y, top, w, d, h))
        rows.append("| `%s` | %d | %.1f x %.1f | %.1f |\n" % (name, tris, w, d, h))
        objs.append(ob)
    x = 0.0
    for ob in objs:
        wdt = max(ob.dimensions.x, 1.0)
        ob.location = (x + wdt / 2, 0, 0)
        x += wdt + 2.0
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "settlement_assets.blend"), compress=True)
    with open(os.path.join(OUT, "README.md"), "w", newline="\n") as f:
        f.write(README + "".join(rows))


main()
