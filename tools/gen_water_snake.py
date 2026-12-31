"""Generates the Drowned Wyrm, the river boss: assets/mobs/water_snake.glb (+ .blend).

    blender -b --factory-startup --python-exit-code 1 -P tools/gen_water_snake.py

A drowned serpent that has been rotting in the black water for a century and
did not notice: the flesh of the face has sloughed off the skull, the split
lower jaws hang open on a throat lined with rings of teeth, the cobra hood is
torn to ribs and rags, the belly of the reared neck has burst over the ribs,
and the hunters who tried before left their harpoons in it.

Conventions (as assets/mobs/README.md): metres, Y up, looks along +Z, origin on
the ground under the base of the reared neck. One mesh, one material, light and
ambient occlusion baked into vertex colours. UVs point into the 64x64 atlas
assets/textures/snake_scales.png (drawn by tools/gen_snake_texture.lua in
Aseprite); u < 0 means untextured (eyes, teeth, wood, iron).

Rest pose: the neck rears up 3.3 m, the body lies straight behind along -Z.
The game lays the ground body along the path the snake slithered and poses the
neck from the boss state (src/render/snake_pose.c), so the clips only matter
for the base, neck, head, jaws and hood. The tail_* bones are always overridden.

Clips (30 fps here, 60 Raylib frames per second in game):
  idle    6 s loop   sways, tastes the air, the hood ribs breathe
  move    2 s loop   head low and forward, hood folded
  attack  1.5 s      rears back, strikes at 0.73 s, recoils
  hit     0.8 s      recoils, jaws snap open
  death   3 s        the neck topples forward, head hits the ground, jaws gape
"""
import math
import os
import random

import bpy
from mathutils import Quaternion, Vector

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "mobs")
FPS = 30
SIDES = 12
TEX = 64.0  # atlas size in pixels
rng = random.Random(1347)

# ---------------------------------------------------------------- palette (sRGB 0..255)
# The fog shader multiplies by the atlas (x1.22) and mutes saturation by a third,
# so these sit a little brighter and more saturated than they read in game.
SKIN_BLACK = (16, 21, 20)
SKIN_DARK  = (27, 36, 32)
SKIN_SIDE  = (62, 72, 58)
SADDLE     = (10, 12, 13)
SADDLE_RIM = (86, 92, 70)
BELLY      = (146, 140, 120)
BELLY_DARK = (106, 100, 86)
BELLY_ROT  = (106, 116, 92)
BONE       = (190, 178, 148)
BONE_DARK  = (132, 120, 96)
FLESH      = (112, 30, 32)
FLESH_DARK = (58, 12, 16)
GULLET     = (30, 4, 8)
TOOTH      = (236, 228, 204)
TOOTH_ROOT = (150, 120, 96)
EYE        = (255, 238, 170)
EYE_HOT    = (255, 255, 236)
SOCKET     = (6, 4, 6)
MEMBRANE   = (78, 62, 68)
MEMBRANE_E = (120, 98, 96)
WOOD       = (64, 46, 32)
IRON       = (62, 58, 60)
RAG        = (70, 66, 54)

# atlas regions in pixels (x0, y0, x1, y1), see tools/gen_snake_texture.lua
R_SCALES = (0, 0, 32, 32)
R_BELLY = (32, 0, 64, 32)
R_BONE = (0, 32, 32, 64)
R_FLESH = (32, 32, 64, 64)
NO_UV = None


def lerp(a, b, t):
    return a + (b - a) * t


def smooth(t):
    t = max(0.0, min(1.0, t))
    return t * t * (3.0 - 2.0 * t)


def mixc(a, b, t):
    return tuple(lerp(a[i], b[i], t) for i in range(3))


def region_uv(region, s, t):
    """s, t in 0..1 inside a region (t down, like the image) -> Blender UV (v up)."""
    x0, y0, x1, y1 = region
    px = lerp(x0 + 0.5, x1 - 0.5, s)
    py = lerp(y0 + 0.5, y1 - 0.5, t)
    return (px / TEX, 1.0 - py / TEX)


# ---------------------------------------------------------------- mesh builder
class Mesh:
    """Flat-shaded triangle soup in game space (Y up, +Z forward)."""

    def __init__(self):
        self.v = []      # Vector
        self.w = []      # [(bone, weight)]
        self.f = []      # (a, b, c, colour, uvs or None, ao)

    def vert(self, p, w):
        self.v.append(Vector(p))
        self.w.append(w if isinstance(w, list) else [(w, 1.0)])
        return len(self.v) - 1

    def tri(self, a, b, c, col, uvs=None, ao=1.0, inside=None):
        """inside: a point the face must look away from (fixes the winding)."""
        if inside is not None:
            pa, pb, pc = self.v[a], self.v[b], self.v[c]
            n = (pb - pa).cross(pc - pa)
            if n.dot((pa + pb + pc) / 3.0 - Vector(inside)) < 0.0:
                b, c = c, b
                if uvs:
                    uvs = (uvs[0], uvs[2], uvs[1])
        self.f.append((a, b, c, col, uvs, ao))

    def quad(self, a, b, c, d, col, region=NO_UV, ao=1.0, inside=None):
        """a b c d around the quad. With a region the quad gets the whole tile."""
        uv = [region_uv(region, s, t) for s, t in ((0, 1), (1, 1), (1, 0), (0, 0))] if region else None
        self.tri(a, b, c, col, (uv[0], uv[1], uv[2]) if uv else None, ao, inside)
        self.tri(a, c, d, col, (uv[0], uv[2], uv[3]) if uv else None, ao, inside)

    def planar(self, ids, col, region, both=False, density=96.0, inside=None):
        """Fan polygon with UVs projected on its own plane, fit into a region."""
        pts = [self.v[i] for i in ids]
        n = (pts[1] - pts[0]).cross(pts[2] - pts[0])
        if n.length < 1e-9:
            return
        n.normalize()
        ax = (pts[1] - pts[0]).normalized()
        ay = n.cross(ax)
        loc = [((p - pts[0]).dot(ax), (p - pts[0]).dot(ay)) for p in pts]
        mx = min(l[0] for l in loc)
        my = min(l[1] for l in loc)
        ext = max(max(l[0] for l in loc) - mx, max(l[1] for l in loc) - my, 1e-4)
        k = min(density / 32.0, 1.0 / ext)  # atlas pixels per metre, shrunk to fit
        uv = [region_uv(region, (l[0] - mx) * k, (l[1] - my) * k) for l in loc] if region else None
        for i in range(1, len(ids) - 1):
            self.tri(ids[0], ids[i], ids[i + 1], col, (uv[0], uv[i], uv[i + 1]) if uv else None, 1.0, inside)
            if both:
                self.tri(ids[0], ids[i + 1], ids[i], col, (uv[0], uv[i + 1], uv[i]) if uv else None, 1.0)

    def cone(self, base, tip, r, sides, w_base, w_tip, col, region=NO_UV, col_tip=None, flat=1.0):
        """A spike, tooth, rib or horn. flat < 1 squashes it sideways into a blade."""
        base, tip = Vector(base), Vector(tip)
        d = (tip - base).normalized()
        up = Vector((0, 1, 0)) if abs(d.y) < 0.9 else Vector((1, 0, 0))
        x = d.cross(up).normalized()
        y = d.cross(x).normalized()
        ring = []
        for i in range(sides):
            a = 2 * math.pi * (i + 0.5) / sides
            ring.append(self.vert(base + (x * math.cos(a) * flat + y * math.sin(a)) * r, w_base))
        t = self.vert(tip, w_tip)
        inside = base - d * 0.001
        uvs = (region_uv(region, 0.1, 0.95), region_uv(region, 0.9, 0.95), region_uv(region, 0.5, 0.05)) if region else None
        for i in range(sides):
            self.tri(ring[i], ring[(i + 1) % sides], t, col_tip or col, uvs, 1.0, inside=inside)
        return ring

    def blob(self, c, r, w, col, squash=(1, 1, 1), sides=5, ao=1.0):
        """Low-poly lump: barnacle, eye, socket."""
        c = Vector(c)
        top = self.vert(c + Vector((0, r * squash[1], 0)), w)
        bot = self.vert(c - Vector((0, r * squash[1] * 0.6, 0)), w)
        ring = []
        for i in range(sides):
            a = 2 * math.pi * i / sides + rng.random() * 0.3
            ring.append(self.vert(c + Vector((math.cos(a) * r * squash[0], 0, math.sin(a) * r * squash[2])), w))
        for i in range(sides):
            j = (i + 1) % sides
            self.tri(ring[i], ring[j], top, col, None, ao, inside=c)
            self.tri(ring[j], ring[i], bot, col, None, 0.7 * ao, inside=c)


# ---------------------------------------------------------------- the body line
def bezier(p0, p1, p2, p3, t):
    u = 1.0 - t
    return p0 * u * u * u + p1 * 3 * u * u * t + p2 * 3 * u * t * t + p3 * t * t * t


GROUND_LEN = 10.4                 # metres of body lying behind the base
BASE = Vector((0.0, 0.45, 0.0))   # where the neck leaves the ground; the origin is below it
NECK_A = [BASE, Vector((0, 0.47, 0.72)), Vector((0, 1.20, 0.58)), Vector((0, 1.90, 0.26))]
NECK_B = [Vector((0, 1.90, 0.26)), Vector((0, 2.62, -0.06)), Vector((0, 3.22, 0.18)), Vector((0, 3.27, 0.78))]
HEAD_BASE = NECK_B[3]
HEAD_PITCH = math.radians(10.0)   # nose down


def radius_at(h):
    """Body radius by distance h from the head (metres)."""
    table = [(0.0, 0.25), (0.35, 0.27), (1.2, 0.30), (2.6, 0.37), (3.6, 0.42), (5.5, 0.46),
             (8.0, 0.42), (10.5, 0.30), (12.5, 0.15), (14.2, 0.035)]
    for (h0, r0), (h1, r1) in zip(table, table[1:]):
        if h <= h1:
            return lerp(r0, r1, (h - h0) / (h1 - h0))
    return table[-1][1]


def hood_at(h):
    """0..1 flare of the hood by distance from the head."""
    if h < 0.25 or h > 2.1:
        return 0.0
    return math.sin(math.pi * (h - 0.25) / 1.85) ** 0.8


def arc_lengths(pts):
    arc = [0.0]
    for a, b in zip(pts, pts[1:]):
        arc.append(arc[-1] + (b - a).length)
    return arc


def build_line():
    """Centre line from the tail tip to the back of the head."""
    pts = [Vector((0, 0.0, -GROUND_LEN + GROUND_LEN * i / 60)) for i in range(60)]
    pts += [bezier(*NECK_A, i / 24) for i in range(24)]
    pts += [bezier(*NECK_B, i / 24) for i in range(25)]
    total = arc_lengths(pts)[-1]
    arc = arc_lengths(pts)
    for i in range(60):  # the ground body rests on its belly and rises into the base
        p = pts[i]
        k = smooth((-p.z + 0.02) / 0.6)
        p.y = radius_at(total - arc[i]) * 0.80 * k + BASE.y * (1 - k)
    return pts, arc_lengths(pts)


LINE, ARC = build_line()
TOTAL = ARC[-1]
S_BASE = ARC[60]
SIDE = Vector((1, 0, 0))


def line_at(s):
    s = max(0.0, min(TOTAL, s))
    for i in range(len(ARC) - 1):
        if ARC[i + 1] >= s:
            t = (s - ARC[i]) / max(ARC[i + 1] - ARC[i], 1e-9)
            return LINE[i].lerp(LINE[i + 1], t), (LINE[i + 1] - LINE[i]).normalized()
    return LINE[-1].copy(), (LINE[-1] - LINE[-2]).normalized()


def frame_at(s):
    """Point, tangent (towards the head) and dorsal direction. The line is planar,
    so the side axis is always +X and the frames cannot twist."""
    p, t = line_at(s)
    return p, t, t.cross(SIDE).normalized()


def head_pt(x, y, z):
    """Head space (x side, y up, z forward from the back of the skull) -> game space."""
    c, s = math.cos(HEAD_PITCH), math.sin(HEAD_PITCH)
    return HEAD_BASE + Vector((x, y * c - z * s, y * s + z * c))


# ---------------------------------------------------------------- bones
N_TAIL = 13


def build_bones():
    """name -> (parent, head, tail) in game space, plus the skin segments along the line."""
    bones = {"root": (None, Vector((0, 0, 0)), Vector((0, 0.3, 0)))}
    edges = [lerp(0.0, S_BASE, i / N_TAIL) for i in range(N_TAIL + 1)]
    s_neck = S_BASE + 0.40
    neck_edges = [lerp(s_neck, TOTAL, i / 4) for i in range(5)]

    segs = []  # (bone, s0, s1) from the tail tip to the head
    for i in range(N_TAIL):
        segs.append(("tail_%02d" % (N_TAIL - 1 - i), edges[i], edges[i + 1]))
    segs.append(("base", S_BASE, s_neck))
    for i in range(4):
        segs.append(("neck_%d" % i, neck_edges[i], neck_edges[i + 1]))

    bones["base"] = ("root", line_at(S_BASE)[0], line_at(s_neck)[0])
    prev = "base"
    for k in range(N_TAIL):  # tail_00 next to the base, tail_12 at the tip; bones point down the tail
        bones["tail_%02d" % k] = (prev, line_at(edges[N_TAIL - k])[0], line_at(edges[N_TAIL - 1 - k])[0])
        prev = "tail_%02d" % k
    prev = "base"
    for i in range(4):
        bones["neck_%d" % i] = (prev, line_at(neck_edges[i])[0], line_at(neck_edges[i + 1])[0])
        prev = "neck_%d" % i
    bones["head"] = ("neck_3", head_pt(0, 0, 0), head_pt(0, 0, 1.15))
    bones["jaw_l"] = ("head", head_pt(0.24, -0.10, 0.06), head_pt(0.11, -0.12, 1.02))
    bones["jaw_r"] = ("head", head_pt(-0.24, -0.10, 0.06), head_pt(-0.11, -0.12, 1.02))
    bones["eye_l"] = ("head", head_pt(0.36, 0.13, 0.58), head_pt(0.36, 0.13, 0.68))  # glow attachment
    bones["eye_r"] = ("head", head_pt(-0.36, 0.13, 0.58), head_pt(-0.36, 0.13, 0.68))
    p = line_at(TOTAL - 1.05)[0]
    bones["hood_l"] = ("neck_3", p + SIDE * 0.25, p + SIDE * 1.1)
    bones["hood_r"] = ("neck_3", p - SIDE * 0.25, p - SIDE * 1.1)
    return bones, segs


BONES, SEGS = build_bones()


def body_weights(s):
    """Blend the two nearest skin segments around each joint."""
    span = 0.35
    for j, (name, s0, s1) in enumerate(SEGS):
        if s <= s1 or j == len(SEGS) - 1:
            t = (s - s0) / max(s1 - s0, 1e-6)
            if t < span and j > 0:
                w = 0.5 * (1.0 - t / span)
                return [(name, 1.0 - w), (SEGS[j - 1][0], w)]
            if t > 1.0 - span and j < len(SEGS) - 1:
                w = 0.5 * (1.0 - (1.0 - t) / span)
                return [(name, 1.0 - w), (SEGS[j + 1][0], w)]
            return [(name, 1.0)]
    return [(SEGS[-1][0], 1.0)]


# ---------------------------------------------------------------- body
def ring_point(s, k, extra=1.0):
    """Vertex k of the cross-section at s. k = 0 is the top of the back, 6 the belly."""
    p, t, dorsal = frame_at(s)
    h = TOTAL - s
    r = radius_at(h) * extra
    hood = hood_at(h)
    th = 2 * math.pi * k / SIDES
    sx, cy = math.sin(th), math.cos(th)
    wx = 1.06 + hood * 1.25
    y = cy * r
    if cy < 0.0:
        y *= 0.70             # flat belly
    if k == 0:
        y *= 1.14             # keel along the spine
    y *= 1.0 - 0.38 * hood
    if 0.3 < h < 3.0 and abs(sx) > 0.7:
        wx *= 0.93 + 0.07 * math.cos(h * 9.0)  # starved: skin sinks between the ribs
    return p + SIDE * (sx * r * wx) + dorsal * y


def build_body(m):
    step = 0.27
    n = int(TOTAL / step)
    stations = [TOTAL * i / n for i in range(n + 1)]
    stations[-1] = TOTAL - 0.02
    rings = [[m.vert(ring_point(s, k), body_weights(s)) for k in range(SIDES)] for s in stations]
    tip = m.vert(line_at(0.0)[0] + Vector((0, 0, -0.12)), body_weights(0.0))

    for i in range(len(rings) - 1):
        s = stations[i]
        h = TOTAL - s
        centre = line_at(s + step * 0.5)[0]
        saddle = (s / 0.95) % 1.0
        for k in range(SIDES):
            kn = (k + 1) % SIDES
            a, b, c, d = rings[i][k], rings[i][kn], rings[i + 1][kn], rings[i + 1][k]
            noise = rng.random()
            if 4 <= k <= 7:
                col = BELLY if i % 2 == 0 else BELLY_DARK
                if noise < 0.18:
                    col = BELLY_ROT
                region = R_BELLY
                # the reared belly burst open: a raw gash with ragged edges
                if 0.85 < h < 2.55 and (5 <= k <= 6 or noise < 0.35):
                    col = FLESH_DARK if noise < 0.7 else FLESH
                    region = R_FLESH
            else:
                top = 1.0 - min(k + 0.5, SIDES - k - 0.5) / 4.0   # 1 on the spine, 0 at the flank
                col = mixc(SKIN_SIDE, SKIN_DARK, max(top, 0.0))
                if noise < 0.25:
                    col = mixc(col, SKIN_BLACK, 0.6)
                if top > 0.1 and saddle < 0.42:  # dark saddles with pale rims, like a viper's
                    col = SADDLE if 0.08 < saddle < 0.34 else SADDLE_RIM
                region = R_SCALES
                if noise > 0.965 and h > 3.0:      # sloughed skin, raw patches
                    col, region = FLESH_DARK, R_FLESH
            m.quad(a, b, c, d, col, region, inside=centre)
    centre = line_at(0.1)[0]
    for k in range(SIDES):
        m.tri(rings[0][(k + 1) % SIDES], rings[0][k], tip, SKIN_DARK, None, 1.0, inside=centre + Vector((0, 0, 0.2)))
    return stations


def build_ribs(m, stations):
    """Pale ribs across the burst belly of the reared neck."""
    for s in stations[:-1]:
        h = TOTAL - s
        if not 0.8 < h < 2.6:
            continue
        w = body_weights(s)
        pts = [ring_point(s, k, 1.06) for k in (4, 5, 6, 7, 8)]
        for j in range(len(pts) - 1):
            m.cone(pts[j], pts[j + 1], 0.045, 4, w, w, BONE, R_BONE)
            m.cone(pts[j + 1], pts[j], 0.045, 4, w, w, BONE, R_BONE)


def build_spines(m):
    """Broken bone spines down the back, longest behind the head."""
    s, i = 0.6, 0
    while s < TOTAL - 0.3:
        h = TOTAL - s
        p, t, dorsal = frame_at(s)
        r = radius_at(h)
        broken = rng.random() < 0.3
        length = (0.22 + 0.55 * smooth(1.0 - h / 9.0)) * (0.45 if broken else 1.0) * (1.25 if i % 2 == 0 else 0.8)
        base = p + dorsal * r * 1.08
        tip = base + dorsal * length - t * length * 0.55
        w = body_weights(s)
        m.cone(base, tip, 0.035 + 0.03 * r, 4, w, w, BONE_DARK, R_BONE, col_tip=BONE)
        s += 0.42 if h < 4.0 else 0.55
        i += 1


def build_growths(m):
    """Barnacles, leeches and rot on the flanks."""
    for _ in range(46):
        s = rng.uniform(1.0, TOTAL - 1.2)
        p = ring_point(s, rng.choice([1, 2, 3, 9, 10, 11]))
        col = rng.choice([BONE_DARK, (78, 74, 62), (50, 58, 44), RAG])
        m.blob(p, rng.uniform(0.04, 0.085), body_weights(s), col, squash=(1, rng.uniform(0.6, 1.4), 1))


def build_harpoons(m):
    """The hunters who tried before."""
    for s, k, length, lean in ((3.0, 2, 1.25, 0.25), (6.2, 10, 1.05, -0.4), (8.1, 1, 0.9, 0.2), (TOTAL - 2.4, 3, 1.15, 0.5)):
        p, t, dorsal = frame_at(s)
        q = ring_point(s, k, 0.75)
        d = ((q - p).normalized() + t * lean + Vector((0, 0.35, 0))).normalized()
        w = body_weights(s)
        tip = q + d * length
        m.cone(q - d * 0.1, tip, 0.025, 4, w, w, WOOD)
        m.cone(tip + d * 0.02, q - d * 0.1, 0.025, 4, w, w, WOOD)
        rag = [m.vert(tip - d * 0.15, w), m.vert(tip - d * 0.45, w),
               m.vert(tip - d * 0.40 + Vector((0, -0.42, 0)) + t * 0.06, w), m.vert(tip - d * 0.22 + Vector((0, -0.30, 0)), w)]
        m.planar(rag, RAG, NO_UV, both=True)
        m.cone(q + d * 0.05, q - d * 0.18, 0.06, 4, w, w, IRON, flat=0.35)


def build_hood(m):
    """Torn cobra hood: long neck ribs fanning sideways with rags of skin between."""
    for side, bone in ((1, "hood_l"), (-1, "hood_r")):
        roots, tips = [], []
        hs = [0.42, 0.75, 1.08, 1.42, 1.78]
        for j, h in enumerate(hs):
            s = TOTAL - h
            p, t, dorsal = frame_at(s)
            root = ring_point(s, 3 if side > 0 else 9)
            # fanned in the frontal plane like a cobra's, upper ribs up and out, lower ones down,
            # cupped a little forward around the head
            span = 0.70 + 0.65 * math.sin(math.pi * (j + 0.5) / len(hs))
            fan = math.radians(lerp(42.0, -34.0, j / (len(hs) - 1)))
            tip = root + (SIDE * side * math.cos(fan) + Vector((0, math.sin(fan), 0))) * span + Vector((0, 0, 0.22))
            wr = body_weights(s)
            m.cone(root, tip, 0.04, 4, wr, [(bone, 1.0)], BONE_DARK, R_BONE, col_tip=BONE)
            roots.append((root, wr))
            tips.append(tip)
        for j in range(len(hs) - 1):
            (ra, wa), (rb, wb) = roots[j], roots[j + 1]
            ta, tb = tips[j], tips[j + 1]
            torn = rng.random()
            fa = 0.98 if torn > 0.3 else 0.55
            fb = 0.96 if torn < 0.7 else 0.45
            ia, ib = m.vert(ra, wa), m.vert(rb, wb)
            ja_p, jb_p = ra.lerp(ta, fa), rb.lerp(tb, fb)
            mid_p = ra.lerp(ta, 0.5).lerp(rb.lerp(tb, 0.5), 0.5) + Vector((0, -0.06, 0))
            ja = m.vert(ja_p, [(bone, 0.8), (wa[0][0], 0.2)])
            jb = m.vert(jb_p, [(bone, 0.8), (wb[0][0], 0.2)])
            mid = m.vert(mid_p, [(bone, 0.5), (wa[0][0], 0.5)])
            col = MEMBRANE if j % 2 == 0 else MEMBRANE_E
            m.planar([ia, ja, mid], col, R_FLESH, both=True)
            m.planar([ia, mid, ib], MEMBRANE, R_FLESH, both=True)
            m.planar([ib, mid, jb], col, R_FLESH, both=True)
            # the outer edge, torn into a ragged notch
            notch = m.vert(ja_p.lerp(jb_p, 0.5).lerp(mid_p, 0.25 + 0.4 * torn), [(bone, 0.9), (wa[0][0], 0.1)])
            m.planar([ja, notch, mid], MEMBRANE, R_FLESH, both=True)
            m.planar([notch, jb, mid], col, R_FLESH, both=True)
            if torn > 0.4:  # a strip of skin hanging off the torn edge
                e0 = ra.lerp(ta, fa * 0.8)
                strip = [m.vert(e0, bone), m.vert(e0 + Vector((0, 0, 0.07)), bone),
                         m.vert(e0 + Vector((0.02 * side, -0.38 - 0.2 * torn, 0.03)), bone)]
                m.planar(strip, MEMBRANE_E, NO_UV, both=True)


# ---------------------------------------------------------------- head
def build_head(m):
    """Skull half bared, deep sockets with a cluster of eyes, needle teeth, split jaws."""
    H = head_pt
    wh = "head"
    # upper skull: sections from the back of the skull to the snout: z, half width, top, palate
    secs = [(0.00, 0.27, 0.17, -0.06), (0.22, 0.38, 0.25, -0.09), (0.48, 0.40, 0.27, -0.09),
            (0.78, 0.30, 0.18, -0.08), (1.02, 0.18, 0.11, -0.06), (1.16, 0.08, 0.05, -0.04)]
    rings = []
    for z, hw, top, pal in secs:
        pts = [(0.0, top * 1.06), (hw * 0.55, top * 0.95), (hw, top * 0.45), (hw * 1.02, 0.0),
               (hw * 0.80, pal), (0.0, pal * 0.6), (-hw * 0.80, pal), (-hw * 1.02, 0.0),
               (-hw, top * 0.45), (-hw * 0.55, top * 0.95)]
        rings.append([m.vert(H(x, y, z), wh) for x, y in pts])
    centre = H(0, 0.06, 0.55)
    n = len(rings[0])
    for i in range(len(rings) - 1):
        z = secs[i][0]
        for k in range(n):
            kn = (k + 1) % n
            if k in (4, 5):                       # palate
                col, reg, ao = (GULLET if z < 0.3 else FLESH_DARK), R_FLESH, 0.7
            elif k in (2, 7) and 0.2 < z < 0.7:   # deep black sockets
                col, reg, ao = SOCKET, NO_UV, 1.0
            elif k in (8, 9, 0, 1) and z > 0.15:  # the bared skull
                col, reg, ao = (BONE_DARK if (i + k) % 3 else BONE), R_BONE, 1.0
            elif z > 0.6 and k in (2, 7):
                col, reg, ao = BONE_DARK, R_BONE, 1.0
            else:
                col, reg, ao = (SKIN_DARK if (i + k) % 2 else SKIN_BLACK), R_SCALES, 1.0
                if rng.random() < 0.3:
                    col, reg = FLESH_DARK, R_FLESH  # torn edge where the skin let go
            m.quad(rings[i][k], rings[i][kn], rings[i + 1][kn], rings[i + 1][k], col, reg, ao, inside=centre)
    tip = m.vert(H(0, 0.0, 1.24), wh)
    back = m.vert(H(0, 0.04, -0.06), wh)
    for k in range(n):
        kn = (k + 1) % n
        m.tri(rings[-1][k], rings[-1][kn], tip, BONE, None, 1.0, inside=centre)
        m.tri(rings[0][kn], rings[0][k], back, SKIN_BLACK, None, 0.6, inside=centre)

    for sx in (1, -1):
        m.blob(H(0.07 * sx, 0.07, 1.10), 0.03, wh, SOCKET)  # nostril pits
        # brow ridges: bone hooks sweeping back over the eyes
        m.cone(H(0.30 * sx, 0.22, 0.62), H(0.50 * sx, 0.52, -0.25), 0.08, 5, wh, wh, BONE_DARK, R_BONE, col_tip=BONE)
        m.cone(H(0.20 * sx, 0.26, 0.30), H(0.30 * sx, 0.62, -0.55), 0.065, 4, wh, wh, BONE_DARK, R_BONE, col_tip=BONE)
        m.cone(H(0.36 * sx, 0.10, 0.20), H(0.62 * sx, 0.06, -0.40), 0.05, 4, wh, wh, BONE_DARK, R_BONE, col_tip=BONE)
    m.cone(H(0, 0.27, 0.40), H(0, 0.55, -0.15), 0.06, 4, wh, wh, BONE_DARK, R_BONE, col_tip=BONE)

    # sockets: black pits, each holding a cluster of six eyes
    eyes = [(0.36, 0.13, 0.58, 0.050), (0.39, 0.10, 0.44, 0.038), (0.33, 0.19, 0.42, 0.032),
            (0.40, 0.05, 0.30, 0.028), (0.30, 0.20, 0.66, 0.026), (0.36, 0.20, 0.28, 0.022)]
    for sx in (1, -1):
        for x, y, z, r in eyes:
            m.blob(H(x * sx, y, z), r, wh, EYE_HOT if r > 0.04 else EYE, squash=(0.9, 0.9, 1.0))

    # upper teeth: two huge recurved fangs, a row of needles, palate rows pointing down the throat
    for sx in (1, -1):
        root, mid, tip = H(0.11 * sx, -0.05, 0.98), H(0.12 * sx, -0.32, 0.93), H(0.10 * sx, -0.50, 0.80)
        m.cone(root, mid, 0.045, 5, wh, wh, TOOTH_ROOT, col_tip=TOOTH)
        m.cone(mid + (root - mid) * 0.08, tip, 0.032, 5, wh, wh, TOOTH)
        for j in range(7):
            z = 0.84 - j * 0.11
            x = (0.31 if z < 0.5 else 0.31 - (z - 0.5) * 0.4) * sx
            L = 0.16 + 0.06 * rng.random()
            m.cone(H(x, -0.05, z), H(x * 0.97, -0.05 - L, z - 0.04), 0.018, 3, wh, wh, TOOTH)
        for j in range(6):
            z = 0.75 - j * 0.11
            m.cone(H(0.10 * sx, -0.07, z), H(0.09 * sx, -0.16, z - 0.07), 0.012, 3, wh, wh, TOOTH)

    # throat: a funnel of red flesh with two rings of inward teeth, like a lamprey
    throat = []
    for k in range(8):
        a = 2 * math.pi * k / 8
        throat.append(m.vert(H(math.cos(a) * 0.17, -0.16 + math.sin(a) * 0.13, 0.12), wh))
    deep = m.vert(H(0, -0.18, -0.30), wh)
    for k in range(8):
        m.tri(throat[k], throat[(k + 1) % 8], deep, GULLET, None, 0.4, inside=H(0, -0.16, 0.5))
    for ring_z, ring_r, L, off in ((0.12, 0.15, 0.10, 0.0), (0.02, 0.11, 0.08, 0.5)):
        for k in range(9):
            a = 2 * math.pi * (k + off) / 9
            base = H(math.cos(a) * ring_r, -0.16 + math.sin(a) * ring_r * 0.8, ring_z)
            tip = H(math.cos(a) * ring_r * 0.35, -0.16 + math.sin(a) * ring_r * 0.3, ring_z - L)
            m.cone(base, tip, 0.016, 3, wh, wh, TOOTH)

    # forked tongue, black-red, lolling out of the throat
    t0, t1, t2 = H(0, -0.20, 0.10), H(0, -0.27, 0.70), H(0, -0.40, 1.15)
    for a, b, r in ((t0, t1, 0.035), (t1, t2, 0.025)):
        m.cone(a, b, r, 4, wh, wh, FLESH_DARK, flat=0.45)
        m.cone(b, a, r, 4, wh, wh, FLESH_DARK, flat=0.45)
    for sx in (1, -1):
        m.cone(t2, H(0.09 * sx, -0.52, 1.42), 0.016, 3, wh, wh, FLESH)

    # split lower jaws: each mandible hangs on its own hinge
    for sx, bone in ((1, "jaw_l"), (-1, "jaw_r")):
        prof = [(0.06, 0.27, 0.12), (0.35, 0.25, 0.12), (0.70, 0.18, 0.10), (1.02, 0.10, 0.07)]
        sec = []
        for z, x, h in prof:
            xo = x * sx
            pts = [(xo + 0.05 * sx, -0.10), (xo - 0.06 * sx, -0.10), (xo - 0.05 * sx, -0.10 - h), (xo + 0.04 * sx, -0.10 - h * 1.1)]
            sec.append([m.vert(H(px, py, z), bone) for px, py in pts])
        jc = H(0.18 * sx, -0.16, 0.5)
        for i in range(len(sec) - 1):
            for k in range(4):
                kn = (k + 1) % 4
                if k == 0:
                    col, reg = FLESH, R_FLESH       # gum
                elif (i + k) % 2:
                    col, reg = BONE_DARK, R_BONE
                else:
                    col, reg = SKIN_BLACK, R_SCALES
                m.quad(sec[i][k], sec[i][kn], sec[i + 1][kn], sec[i + 1][k], col, reg, inside=jc)
        for cap, z0, x0 in ((sec[0], 0.0, prof[0][1]), (sec[-1], 1.1, prof[-1][1])):
            cc = m.vert(H(x0 * sx, -0.16, z0), bone)
            for k in range(4):
                m.tri(cap[k], cap[(k + 1) % 4], cc, SKIN_BLACK, None, 0.8, inside=jc)
        for j in range(8):  # lower teeth, a crooked row pointing up and inward
            z = 0.95 - j * 0.11
            x = lerp(0.10, 0.26, smooth((1.0 - z) / 0.8)) * sx
            L = 0.12 + 0.07 * rng.random() + (0.10 if j == 0 else 0.0)
            m.cone(H(x, -0.10, z), H(x * 0.85, -0.10 + L, z + 0.03), 0.016, 3, bone, bone, TOOTH)
        for z in (0.30, 0.62):  # ropes of rotten skin and slime hanging off the jaw
            rope = [m.vert(H(0.22 * sx, -0.21, z), bone), m.vert(H(0.22 * sx, -0.21, z + 0.09), bone),
                    m.vert(H(0.20 * sx, -0.62 - rng.random() * 0.3, z + 0.03), bone)]
            m.planar(rope, MEMBRANE_E, NO_UV, both=True)


# ---------------------------------------------------------------- silhouette
LURE = (0.0, 0.377, 1.682)   # head space; = 2.9 x the eye bones' midpoint, so mob_render.c can find it


def chain(m, pts, r0, r1, w, col, col_tip=None):
    """A thin bent rod through pts, tapering from r0 to r1."""
    for i in range(len(pts) - 1):
        r = lerp(r0, r1, i / max(1, len(pts) - 2))
        m.cone(pts[i], pts[i + 1], r, 4, w, w, col, col_tip=col_tip if i == len(pts) - 2 else None)
        m.cone(pts[i + 1], pts[i], r * 0.9, 4, w, w, col)


def build_lure(m):
    """A drowned thing's lantern: a bone stalk arching out of the skull, a pale
    bulb dangling in front of the jaws. Prey swims towards the light."""
    H = head_pt
    stalk = [H(0, 0.27, 0.36), H(0, 0.62, 0.55), H(0, 0.86, 0.95), H(0, 0.82, 1.32), H(0, 0.62, 1.60), H(0, 0.46, 1.68)]
    chain(m, stalk, 0.035, 0.016, "head", BONE_DARK, col_tip=BONE)
    m.blob(H(*LURE), 0.075, "head", EYE_HOT, squash=(1.0, 1.25, 1.0), sides=6)
    for k in range(3):   # torn skin hanging off the stalk
        z = 0.7 + 0.28 * k
        flap = [m.vert(H(0, 0.80 - 0.05 * k, z), "head"), m.vert(H(0, 0.82 - 0.05 * k, z + 0.12), "head"),
                m.vert(H(0.02, 0.48 - 0.1 * rng.random(), z + 0.05), "head")]
        m.planar(flap, MEMBRANE_E, NO_UV, both=True)


def build_barbels(m):
    """Long catfish whiskers off the mandibles and the snout, hanging and curling:
    the first thing you see of it through the mist."""
    H = head_pt
    for sx, bone in ((1, "jaw_l"), (-1, "jaw_r")):
        for z0, length, flare in ((0.88, 2.1, 0.30), (0.55, 1.5, 0.42)):
            pts = []
            for i in range(7):
                t = i / 6
                pts.append(H(sx * (0.24 + flare * t + 0.08 * math.sin(t * 5.0)), -0.20 - length * t * 0.85,
                             z0 - length * 0.45 * t * t + 0.18 * math.sin(t * 3.0)))
            chain(m, pts, 0.03, 0.01, bone, SKIN_DARK, col_tip=MEMBRANE_E)
    for sx in (1, -1):   # two from the snout, swept back along the jaw line
        pts = [H(0.09 * sx, -0.02, 1.08), H(0.30 * sx, -0.18, 1.18), H(0.55 * sx, -0.48, 1.0),
               H(0.70 * sx, -0.95, 0.70), H(0.72 * sx, -1.35, 0.35)]
        chain(m, pts, 0.025, 0.01, "head", SKIN_DARK, col_tip=MEMBRANE_E)


def build_neck_fin(m):
    """A ragged black fin webbed between the neck spines."""
    s = S_BASE + 0.6
    while s < TOTAL - 1.25:
        p0, t0, d0 = frame_at(s)
        p1, t1, d1 = frame_at(s + 0.32)
        r0, r1 = radius_at(TOTAL - s), radius_at(TOTAL - s - 0.32)
        h0 = 0.35 + 0.35 * smooth((s - S_BASE) / (TOTAL - S_BASE)) + 0.15 * rng.random()
        h1 = h0 * (0.55 if rng.random() < 0.35 else 0.95)   # torn notches
        w0, w1 = body_weights(s), body_weights(s + 0.32)
        a = m.vert(p0 + d0 * r0 * 1.02, w0)
        b = m.vert(p1 + d1 * r1 * 1.02, w1)
        c = m.vert(p1 + d1 * (r1 + h1) - t1 * 0.12, w1)
        d = m.vert(p0 + d0 * (r0 + h0) - t0 * 0.12, w0)
        for ids in ((a, b, c, d),):
            m.planar(list(ids), MEMBRANE, NO_UV, both=True)
        s += 0.32


# ---------------------------------------------------------------- bake + objects
LIGHT = Vector((0.35, 0.80, 0.45)).normalized()   # moon, high and in front
RIM = Vector((-0.3, 0.25, -0.92)).normalized()     # cold back light for the silhouette


def bake(m):
    out = []
    for a, b, c, col, uvs, ao in m.f:
        pa, pb, pc = m.v[a], m.v[b], m.v[c]
        n = (pb - pa).cross(pc - pa)
        n = n.normalized() if n.length > 1e-12 else Vector((0, 1, 0))
        y = (pa.y + pb.y + pc.y) / 3.0
        lit = 0.42 + 0.48 * max(n.dot(LIGHT), 0.0) + 0.08 * (1.0 + n.y) + 0.22 * max(n.dot(RIM), 0.0) ** 2
        shade = lit * (0.62 + 0.38 * smooth(y / 0.5)) * ao   # belly and low flanks sit in the mud
        if col in (EYE, EYE_HOT):
            shade = 1.0
        elif col == TOOTH:
            shade = max(shade, 0.85)
        out.append(tuple(min(255.0, ch * shade) for ch in col))
    return out


def to_blender(p):
    return Vector((p.x, -p.z, p.y))


def make_rig():
    arm = bpy.data.armatures.new("water_snake")
    ob = bpy.data.objects.new("water_snake", arm)
    bpy.context.scene.collection.objects.link(ob)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.object.mode_set(mode="EDIT")
    for name, (parent, h, t) in BONES.items():
        b = arm.edit_bones.new(name)
        b.head, b.tail = to_blender(h), to_blender(t)
        if parent:
            b.parent = arm.edit_bones[parent]
    bpy.ops.object.mode_set(mode="OBJECT")
    for pb in ob.pose.bones:
        pb.rotation_mode = "QUATERNION"
    return ob


def make_mesh(m, rig):
    corners = [i for f in m.f for i in f[:3]]
    me = bpy.data.meshes.new("water_snake")
    me.from_pydata([tuple(to_blender(m.v[i])) for i in corners], [],
                   [(i, i + 1, i + 2) for i in range(0, len(corners), 3)])
    cols = bake(m)
    layer = me.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
    uv = me.uv_layers.new(name="UVMap")
    for fi, f in enumerate(m.f):
        for k in range(3):
            layer.data[fi * 3 + k].color = (*(x / 255.0 for x in cols[fi]), 1.0)
            uv.data[fi * 3 + k].uv = f[4][k] if f[4] else (-1.0, -1.0)
    me.color_attributes.active_color = layer
    mat = bpy.data.materials.new("water_snake")
    mat.use_nodes = True
    mat.use_backface_culling = True
    me.materials.append(mat)
    ob = bpy.data.objects.new("water_snake_mesh", me)
    bpy.context.scene.collection.objects.link(ob)
    groups = {n: ob.vertex_groups.new(name=n) for n in BONES}
    for vi, src in enumerate(corners):
        for bone, w in m.w[src]:
            groups[bone].add([vi], w, "ADD")
    ob.parent = rig
    ob.modifiers.new("Armature", "ARMATURE").object = rig
    return ob, len(m.f)


# ---------------------------------------------------------------- animation
def rot(rig, bone, pitch=0.0, yaw=0.0, roll=0.0):
    """Degrees about game axes at the bone: pitch +X (forward and down), yaw +Y, roll +Z."""
    rest = rig.data.bones[bone].matrix_local.to_3x3().inverted()
    q = Quaternion()
    for axis, deg in (((0, 1, 0), yaw), ((1, 0, 0), pitch), ((0, 0, 1), roll)):
        if deg:
            q = q @ Quaternion((rest @ to_blender(Vector(axis))).normalized(), math.radians(deg))
    return q


def make_clip(rig, name, secs, pose):
    act = bpy.data.actions.new(name)
    rig.animation_data_create()
    rig.animation_data.action = act
    frames = round(secs * FPS) + 1
    for f in range(frames):
        t = f / FPS
        for pb in rig.pose.bones:
            pb.rotation_quaternion = Quaternion()
            pb.location = (0, 0, 0)
        for bone, q in pose(rig, t).items():
            rig.pose.bones[bone].rotation_quaternion = q
        for pb in rig.pose.bones:
            pb.keyframe_insert("rotation_quaternion", frame=f)
            pb.keyframe_insert("location", frame=f)
    act.use_fake_user = True
    return frames


def jaws(rig, open_deg, spread_deg):
    return {"jaw_l": rot(rig, "jaw_l", pitch=open_deg, yaw=spread_deg),
            "jaw_r": rot(rig, "jaw_r", pitch=open_deg, yaw=-spread_deg)}


def hood(rig, flare):
    return {"hood_l": rot(rig, "hood_l", yaw=-14 * flare, roll=-10 * flare),
            "hood_r": rot(rig, "hood_r", yaw=14 * flare, roll=10 * flare)}


def ease(t, a, b):
    return smooth((t - a) / (b - a))


def pose_idle(rig, t):
    w = 2 * math.pi * t / 6.0
    p = {"neck_0": rot(rig, "neck_0", pitch=2 * math.sin(w), yaw=6 * math.sin(w)),
         "neck_1": rot(rig, "neck_1", pitch=-3 * math.sin(w + 1), yaw=-5 * math.sin(w + 0.6)),
         "neck_2": rot(rig, "neck_2", pitch=3 * math.sin(2 * w), yaw=-4 * math.sin(w + 1.2)),
         "neck_3": rot(rig, "neck_3", yaw=5 * math.sin(w + 2.0)),
         "head": rot(rig, "head", pitch=4 * math.sin(3 * w), roll=6 * math.sin(w + 0.4), yaw=4 * math.sin(2 * w))}
    p.update(jaws(rig, 20 + 8 * math.sin(3 * w), 5 + 3 * math.sin(2 * w)))
    p.update(hood(rig, 0.15 * math.sin(3 * w)))
    return p


def pose_move(rig, t):
    w = 2 * math.pi * t / 2.0
    p = {"neck_0": rot(rig, "neck_0", pitch=16, yaw=9 * math.sin(w)),
         "neck_1": rot(rig, "neck_1", pitch=10, yaw=-7 * math.sin(w + 0.8)),
         "neck_2": rot(rig, "neck_2", pitch=-6, yaw=-5 * math.sin(w + 1.6)),
         "neck_3": rot(rig, "neck_3", pitch=-8),
         "head": rot(rig, "head", pitch=-6, yaw=4 * math.sin(w + 2.4))}
    p.update(jaws(rig, 12, 3))
    p.update(hood(rig, -0.6))
    return p


def pose_attack(rig, t):
    coil = ease(t, 0.0, 0.55) * (1 - ease(t, 0.62, 0.73))
    strike = ease(t, 0.60, 0.73) * (1 - ease(t, 0.95, 1.5))
    p = {"neck_0": rot(rig, "neck_0", pitch=-14 * coil + 30 * strike),
         "neck_1": rot(rig, "neck_1", pitch=-22 * coil + 24 * strike),
         "neck_2": rot(rig, "neck_2", pitch=-10 * coil + 12 * strike),
         "neck_3": rot(rig, "neck_3", pitch=10 * coil - 8 * strike),
         "head": rot(rig, "head", pitch=14 * coil - 22 * strike)}
    p.update(jaws(rig, 18 + 30 * coil + 46 * strike, 6 + 16 * coil + 10 * strike))
    p.update(hood(rig, coil + 0.4 * strike))
    return p


def pose_hit(rig, t):
    k = math.sin(math.pi * min(1.0, t / 0.8))
    p = {"neck_1": rot(rig, "neck_1", pitch=-16 * k, yaw=10 * k),
         "neck_2": rot(rig, "neck_2", pitch=-8 * k, yaw=-14 * k),
         "head": rot(rig, "head", pitch=-14 * k, roll=18 * k)}
    p.update(jaws(rig, 18 + 40 * k, 4 + 18 * k))
    p.update(hood(rig, k))
    return p


def pose_death(rig, t):
    k = ease(t, 0.25, 1.35) ** 1.6 - math.sin(math.pi * ease(t, 1.35, 1.75)) * 0.12
    twitch = math.sin(t * 40) * 3 * ease(t, 1.7, 2.0) * (1 - ease(t, 2.2, 3.0))
    gape = ease(t, 0.1, 1.2)
    p = {"base": rot(rig, "base", pitch=20 * k, roll=-10 * k),
         "neck_0": rot(rig, "neck_0", pitch=34 * k, yaw=10 * k),
         "neck_1": rot(rig, "neck_1", pitch=30 * k, yaw=8 * k),
         "neck_2": rot(rig, "neck_2", pitch=16 * k),
         "neck_3": rot(rig, "neck_3", pitch=-12 * k),
         "head": rot(rig, "head", pitch=-18 * k + twitch, roll=-38 * k)}
    p.update(jaws(rig, 18 + 40 * gape, 6 + 20 * gape))
    p.update(hood(rig, 1.0 - 1.6 * k))
    return p


# ---------------------------------------------------------------- main
def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0
    bpy.context.scene.render.fps = FPS

    m = Mesh()
    stations = build_body(m)
    build_ribs(m, stations)
    build_spines(m)
    build_growths(m)
    build_harpoons(m)
    build_hood(m)
    build_head(m)
    build_lure(m)
    build_barbels(m)
    build_neck_fin(m)

    rig = make_rig()
    mesh, tris = make_mesh(m, rig)
    clips = [(name, make_clip(rig, name, secs, fn)) for name, secs, fn in (
        ("idle", 6.0, pose_idle), ("move", 2.0, pose_move), ("attack", 1.5, pose_attack),
        ("hit", 0.8, pose_hit), ("death", 3.0, pose_death))]
    rig.animation_data.action = bpy.data.actions["idle"]

    os.makedirs(OUT, exist_ok=True)
    bpy.ops.object.select_all(action="DESELECT")
    rig.select_set(True)
    mesh.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, "water_snake.glb"), export_format="GLB", use_selection=True,
                              export_yup=True, export_animations=True, export_animation_mode="ACTIONS",
                              export_force_sampling=True, export_rest_position_armature=True,
                              export_skins=True, export_influence_nb=4, export_def_bones=False,
                              export_vertex_color="ACTIVE", export_texcoords=True, export_morph=False)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "water_snake.blend"))
    xs, ys, zs = [v.x for v in m.v], [v.y for v in m.v], [v.z for v in m.v]
    print("WATER_SNAKE %d tris, %d bones, %.1f x %.1f m, %.2f m high, clips %s" % (
        tris, len(BONES), max(xs) - min(xs), max(zs) - min(zs), max(ys), clips))


if __name__ == "__main__":
    main()
