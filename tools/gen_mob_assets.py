"""Generates the rigged, animated mobs in assets/mobs: one .glb per mob.

    blender -b --factory-startup --python-exit-code 1 -P tools/gen_mob_assets.py

Optional arguments after "--": mobs to build, e.g. "-- wolf troll". The README and
mobs.blend are only written when all mobs are built.

Same style as gen_character_assets.py: low poly, no textures, light and occlusion
baked into vertex colors. Blender space here: metres, Z up, every mob looks along
-Y, so its left side is +X. In the .glb that becomes Y up, looking along +Z.

Poses are dicts; a missing key means "as in the rest pose", which is also the stance:
    bone          (pitch, roll, yaw) in degrees, relative to the parent
    bone + "@"    (x, y, z) shift in metres, in parent space
    limb          (x, y, z, pitch, yaw, space) of the foot or wrist as an offset from
                  the rest pose. space 0 = fixed in the world, 1 = moves with the body
    "aim"         direction of the weapon in chest space
"""
import bpy
import math
import os
import random
import sys
import numpy as np
from mathutils import Euler, Matrix, Quaternion, Vector
from mathutils.bvhtree import BVHTree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "mobs")
FPS = 30  # Raylib resamples to 60

# Palette, 0-255 display values, same family as the forest and the mage
BLACK = (22, 19, 24)
BONE, BONE_DARK = (196, 186, 156), (138, 122, 94)
RUST, IRON = (106, 66, 46), (90, 90, 96)
WOOD, WOOD_DARK = (110, 78, 50), (66, 48, 36)
MOSS, MOSS_LIGHT = (78, 94, 44), (116, 128, 58)
LEATHER = (84, 58, 40)
RAG, RAG_DARK = (84, 54, 50), (54, 38, 42)
GLOW = (120, 255, 140)       # necromancy, same as the mage's magic
AMBER = (255, 176, 60)
PALE = (238, 240, 168)
WISP_HOT, WISP_MID, WISP_DEEP = (204, 242, 236), (92, 184, 204), (36, 88, 148)


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def clamp(x, a=0.0, b=1.0):
    return max(a, min(b, x))


def smooth(t):
    t = clamp(t)
    return t * t * (3 - 2 * t)


def wave(x):
    return math.sin(math.tau * x)


SIDES = (("L", 1), ("R", -1))


# ------------------------------------------------------------------ geometry

class Body:
    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.v, self.w = [], []
        self.f = []  # (a, b, c, color, glow)

    def u(self, a, b):
        return self.rng.uniform(a, b)

    def vert(self, p, w):
        self.v.append(Vector(p))
        self.w.append({w: 1.0} if isinstance(w, str) else {k: x for k, x in w.items() if x > 0.004})
        return len(self.v) - 1

    def tri(self, a, b, c, col, glow=False):
        self.f.append((a, b, c, col, glow))

    def quad(self, a, b, c, d, col, glow=False):
        if self.rng.random() < 0.5:
            self.tri(a, b, c, col, glow)
            self.tri(a, c, d, col, glow)
        else:
            self.tri(a, b, d, col, glow)
            self.tri(b, c, d, col, glow)

    def skin(self, rings, col, **kw):
        """Joins rings of vertex ids. Counter-clockwise rings along the travel
        direction face outwards. col may be a function (ring, side) -> color."""
        for i, (a, b) in enumerate(zip(rings, rings[1:])):
            for k in range(len(a)):
                j = (k + 1) % len(a)
                self.quad(a[k], a[j], b[j], b[k], col(i, k) if callable(col) else col, **kw)

    def cap(self, ring, p, w, col, flip=False, **kw):
        c = self.vert(p, w)
        for k in range(len(ring)):
            a, b = ring[k], ring[(k + 1) % len(ring)]
            self.tri(*((b, a, c) if flip else (a, b, c)), col(0, k) if callable(col) else col, **kw)

    def tube(self, pts, radii, sides, w, col, ref=(0, 1, 0), jitter=0.0, ends=True, phase=0.0, **kw):
        """Tube along pts. A radius is a number or (along ref, across)."""
        pts = [Vector(p) for p in pts]
        ws = list(w) if isinstance(w, (list, tuple)) else [w] * len(pts)
        rings = []
        for i, p in enumerate(pts):
            t = (pts[min(i + 1, len(pts) - 1)] - pts[max(i - 1, 0)]).normalized()
            u = Vector(ref)
            u = (u - t * u.dot(t)).normalized()
            x = t.cross(u)
            r = radii[i] if isinstance(radii[i], tuple) else (radii[i], radii[i])
            ring = []
            for k in range(sides):
                a = phase + math.tau * k / sides
                j = 1 + self.u(-jitter, jitter)
                ring.append(self.vert(p + (u * math.cos(a) * r[0] + x * math.sin(a) * r[1]) * j, ws[i]))
            rings.append(ring)
        self.skin(rings, col, **kw)
        if ends:
            self.cap(rings[0], pts[0], ws[0], col, flip=True, **kw)
            last = len(pts) - 2
            self.cap(rings[-1], pts[-1], ws[-1], (lambda i, k: col(last, k)) if callable(col) else col, **kw)
        return rings

    def spike(self, p, q, r, sides, w, col, ref=(0, 1, 0), tip_w=None, **kw):
        """Cone from p to q, open at the base because the base sits inside something."""
        p, q = Vector(p), Vector(q)
        t = (q - p).normalized()
        u = Vector(ref)
        u = (u - t * u.dot(t))
        u = u.normalized() if u.length > 1e-3 else t.orthogonal().normalized()
        x = t.cross(u)
        r = r if isinstance(r, tuple) else (r, r)
        ring = [self.vert(p + u * math.cos(math.tau * k / sides) * r[0] + x * math.sin(math.tau * k / sides) * r[1], w) for k in range(sides)]
        self.cap(ring, q, tip_w or w, col, **kw)

    def blob(self, c, size, sides, w, col, jitter=0.08, **kw):
        """Lumpy ellipsoid."""
        c, (x, y, z) = Vector(c), size
        self.tube([c + Vector((0, 0, h * z)) for h in (-0.98, -0.45, 0.35, 0.95)],
                  [(y * f, x * f) for f in (0.35, 0.92, 0.95, 0.35)], sides, w, col, jitter=jitter, **kw)

    def box(self, c, size, w, col, rot=(0, 0, 0), taper=1.0, **kw):
        m = Euler([math.radians(a) for a in rot]).to_matrix()
        c, (x, y, z) = Vector(c), (s / 2 for s in size)
        lo = [self.vert(c + m @ Vector(p), w) for p in ((-x, -y, -z), (x, -y, -z), (x, y, -z), (-x, y, -z))]
        hi = [self.vert(c + m @ Vector((p[0] * taper, p[1] * taper, z)), w) for p in ((-x, -y), (x, -y), (x, y), (-x, y))]
        self.skin([lo, hi], col, **kw)
        self.quad(lo[3], lo[2], lo[1], lo[0], col, **kw)
        self.quad(*hi, col, **kw)

    def rag(self, rows, ws, col, ragged=0.0):
        """Cloth seen from both sides. rows: lists of points, top to bottom."""
        ids = []
        for i, row in enumerate(rows):
            last = i == len(rows) - 1
            ids.append([self.vert(Vector(p) + Vector((0, 0, ragged * self.u(0, 1) * (1 if k % 2 else 0.2) if last else 0)), ws[i]) for k, p in enumerate(row)])
        for i, (a, b) in enumerate(zip(ids, ids[1:])):
            for k in range(len(a) - 1):
                c = col(i, k) if callable(col) else col
                self.quad(a[k], a[k + 1], b[k + 1], b[k], c)
                self.quad(a[k + 1], a[k], b[k], b[k + 1], mix(c, BLACK, 0.3))


def band(n, top, side, belly):
    """Color function for tubes whose side 0 is up."""
    def f(i, k):
        c = math.cos(math.tau * (k + 0.5) / n)
        return top if c > 0.5 else belly if c < -0.5 else side
    return f


def bake(m, reach):
    """One display color per face: soft light from above plus occlusion."""
    g = len(m.v)
    verts = m.v + [Vector(p) for p in ((-9, -9, 0), (9, -9, 0), (9, 9, 0), (-9, 9, 0))]
    bvh = BVHTree.FromPolygons(verts, [f[:3] for f in m.f] + [(g, g + 1, g + 2), (g, g + 2, g + 3)])
    rng = random.Random(77)
    dirs = []
    for i in range(64):
        z = 1 - (2 * i + 1) / 64
        r, a = math.sqrt(1 - z * z), i * 2.39996
        dirs.append(Vector((math.cos(a) * r, math.sin(a) * r, z)))
    key = Vector((-0.4, -0.35, 0.8)).normalized()
    out = []
    for a, b, c, col, glow in m.f:
        shade = rng.uniform(0.92, 1.08)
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
        ao = 1 - 0.68 * hits / total if total else 1.0
        k = (0.74 + 0.28 * n.z + 0.2 * max(0.0, n.dot(key))) * ao * shade
        out.append(mix((col[0] * k, col[1] * k, col[2] * k), (26, 24, 40), 0.2 * (1 - ao)))
    return out


# ------------------------------------------------------------------ rig maths

def rot(pitch=0.0, roll=0.0, yaw=0.0):
    """Degrees. Pitch + leans forward (a snout goes down, a heel goes up),
    roll + leans to the mob's left, yaw + turns to its left."""
    r = math.radians
    return Matrix.Rotation(r(yaw), 4, "Z") @ Matrix.Rotation(r(roll), 4, "Y") @ Matrix.Rotation(r(pitch), 4, "X")


def about(p, m):
    return Matrix.Translation(p) @ m @ Matrix.Translation(-p)


def frame_of(d, pole):
    d = d.normalized()
    p = pole - d * pole.dot(d)
    p = p.normalized() if p.length > 1e-6 else d.orthogonal().normalized()
    return Matrix((d.cross(p), d, p)).transposed().to_4x4()


class Mob:
    """Skeleton plus everything the exporter needs."""

    def __init__(self, name, title, radius, **info):
        self.name, self.title, self.radius, self.info = name, title, radius, info
        self.bones = {"root": (None, Vector((0, 0, 0)), Vector((0, 0, 0.2)))}
        self.limbs, self.limb_of = {}, {}
        self.chains, self.chained = {}, set()
        self.weapon = None
        self.base = {}
        self.clips = {}
        self.reach = 0.32

    def bone(self, name, parent, head, tail):
        self.bones[name] = (parent, Vector(head), Vector(tail))

    def limb(self, key, parent, names, pts, arm=False):
        """Two-bone IK with a foot or hand. pts: hip, knee, ankle, toe contact."""
        pts = [Vector(p) for p in pts]
        for i, n in enumerate(names):
            self.bone(n, parent if i == 0 else names[i - 1], pts[i], pts[i + 1])
            self.limb_of[n] = key
        line = (pts[2] - pts[0]).normalized()
        j = pts[1] - pts[0]
        self.limbs[key] = dict(parent=parent, names=names, pts=pts, pole=(j - line * j.dot(line)).normalized(), arm=arm)
        self.base[key] = (0, 0, 0, 0, 0, 1 if arm else 0)

    def chain(self, name, parent, pts, k=60, damp=6, wind=1.5):
        """Cloth, tail or hair, moved by a spring simulation."""
        pts = [Vector(p) for p in pts]
        names = ["%s_%d" % (name, i + 1) for i in range(len(pts) - 1)]
        for i, n in enumerate(names):
            self.bone(n, parent if i == 0 else names[i - 1], pts[i], pts[i + 1])
            self.chained.add(n)
        self.chains[name] = dict(parent=parent, bones=names, pts=pts, k=k, damp=damp, wind=wind)

    def eyes(self, p):
        """Own bone for the glow, so that death can pull it into the head."""
        self.bone("eyes", "core" if "core" in self.bones else "head", p, Vector(p) + Vector((0, -0.05, 0)))

    def pose(self, **kw):
        return {**self.base, **kw}

    def default(self, key):
        return self.base.get(key) or (0.0, 0.0, 0.0)

    def blend(self, a, b, t):
        return {k: tuple(x + (y - x) * t for x, y in zip(a.get(k, self.default(k)), b.get(k, self.default(k)))) for k in {**a, **b}}

    def add(self, p, **d):
        q = dict(p)
        for k, v in d.items():
            old = q.get(k, self.default(k))
            q[k] = tuple(a + b for a, b in zip(old, tuple(v) + (0,) * (len(old) - len(v))))
        return q

    def keyed(self, keys):
        """keys: (time, pose, ease into this key). 'out' starts fast, 'in' ends fast.
        The stance itself stands for the first pose of idle, so clips join up."""
        first = self.clips["idle"]["fn"](0)
        keys = [(k[0], first if k[1] is self.base else k[1], *k[2:]) for k in keys]

        def f(t):
            if t <= keys[0][0]:
                return keys[0][1]
            for (ta, a, *_), (tb, b, ease) in zip(keys, keys[1:]):
                if t <= tb:
                    x = (t - ta) / (tb - ta)
                    return self.blend(a, b, {"lin": x, "in": x * x, "out": 1 - (1 - x) ** 2, "soft": smooth(x)}[ease])
            return keys[-1][1]
        return f

    def solve(self, p):
        """Pose -> transform (rest to posed) of every bone that is not in a chain.
        Also returns how far planted feet were out of reach."""
        D, slip = {}, 0.0
        for n, (parent, h, t) in self.bones.items():
            if n in self.chained or n in D:
                continue
            P = D[parent] if parent else Matrix.Identity(4)
            if n in self.limb_of:
                slip = max(slip, self.solve_limb(D, self.limbs[self.limb_of[n]], p.get(self.limb_of[n], self.base[self.limb_of[n]])))
            elif n == self.weapon:
                at = P @ h
                d = D["chest"].to_3x3() @ Vector(p["aim"]).normalized()
                low = (self.info["weapon_r"] - at.z) / (t - h).length
                if d.z < low:  # the tip rests on the ground instead of going through it
                    d = Vector((d.x, d.y, 0)).normalized() * math.sqrt(max(0.0, 1 - min(low, 0.95) ** 2)) + Vector((0, 0, min(low, 0.95)))
                D[n] = Matrix.Translation(at) @ (t - h).rotation_difference(d).to_matrix().to_4x4() @ Matrix.Translation(-h)
            else:
                D[n] = P @ Matrix.Translation(Vector(p.get(n + "@", (0, 0, 0)))) @ about(h, rot(*p.get(n, (0, 0, 0))))
        return D, slip

    def solve_limb(self, D, l, v):
        P = D[l["parent"]]
        a, b, c, e = l["pts"]
        names = l["names"]
        x, y, z, pitch, yaw, space = v
        body = P.to_3x3()
        off = Vector((x, y, z))
        if l["arm"]:
            want = (c + off).lerp(P @ (c + off), space)
            want.z = max(want.z, self.info.get("hand_r", 0.06))
        else:
            q = Quaternion().slerp(P.to_quaternion(), space).to_matrix().to_4x4() @ rot(pitch, 0, yaw)
            toe = (e + off).lerp(P @ (e + off), space)
            heel = q.to_3x3() @ (c - e)
            toe.z = max(toe.z, 0.0, 0.04 - heel.z)
            want = toe + heel
        h0 = P @ a
        l1, l2 = (b - a).length, (c - b).length
        d = want - h0
        dist = clamp(d.length, abs(l1 - l2) + 0.01, (l1 + l2) * 0.998)
        d = d.normalized()
        pole = body @ l["pole"]
        side = pole - d * pole.dot(d)
        side = side.normalized() if side.length > 1e-4 else d.orthogonal().normalized()
        m = (l1 * l1 - l2 * l2 + dist * dist) / (2 * dist)
        joint = h0 + d * m + side * math.sqrt(max(0.0, l1 * l1 - m * m))
        end = h0 + d * dist
        for n, head, dirn, rh, rd in ((names[0], h0, joint - h0, a, b - a), (names[1], joint, end - joint, b, c - b)):
            r = frame_of(dirn, pole) @ frame_of(rd, l["pole"]).inverted()
            D[n] = Matrix.Translation(head) @ r @ Matrix.Translation(-rh)
        if l["arm"]:
            D[names[2]] = D[names[1]] @ about(c, rot(pitch, 0, yaw))
            tip = D[names[2]] @ e - end
            low = self.info.get("hand_r", 0.06) * 0.6 - end.z
            if tip.z < low and end.z > 0:  # a hand lies flat on the ground
                flat = Vector((tip.x, tip.y, max(low, tip.z * 0.2)))
                D[names[2]] = about(end, tip.rotation_difference(flat).to_matrix().to_4x4()) @ D[names[2]]
            return 0.0
        D[names[2]] = Matrix.Translation(end) @ q @ Matrix.Translation(-c)
        return (want - end).length if space < 0.5 else 0.0


def gait(u, speed, T, stance, lift, fold, centre=0.0):
    """Foot offset for one step cycle that does not slide at `speed`."""
    u %= 1.0
    ln = speed * stance * T
    if u < stance:
        f = u / stance
        off = clamp((f - 0.65) / 0.35)
        return (0, centre + ln * (f - 0.5), 0, fold * 0.6 * off * off, 0, 0)
    f = (u - stance) / (1 - stance)
    return (0, centre + ln * (0.5 - smooth(f)), lift * math.sin(math.pi * f),
            fold * (0.6 * (1 - f) ** 2 + 0.8 * math.sin(math.pi * f) * (1 - f)), 0, 0)


# ------------------------------------------------------------- four-legged mobs

QUAD_FEET = ("fl", "fr", "hl", "hr")


def quad_rig(mob, spine, front, hind):
    """spine: points hips, spine, chest, neck, head, nose. front/hind: leg points on the left."""
    for i, n in enumerate(("hips", "spine", "chest", "neck", "head")):
        mob.bone(n, ("root", "hips", "spine", "chest", "neck")[i], spine[i], spine[i + 1])
    for side, s in SIDES:
        flip = lambda pts: [(p[0] * s, p[1], p[2]) for p in pts]
        mob.limb("f" + side.lower(), "chest", ["upperarm." + side, "forearm." + side, "paw." + side], flip(front))
        mob.limb("h" + side.lower(), "hips", ["thigh." + side, "shin." + side, "foot." + side], flip(hind))


def quad_legs(m, mob, front, hind, n, upper, lower, foot, size):
    """front/hind: radii (root, joint, ankle, foot); the root is (along Y, across)."""
    for side, s in SIDES:
        for names, rad, lift in ((("upperarm.", "forearm.", "paw."), front, 0.05), (("thigh.", "shin.", "foot."), hind, 0.06)):
            a, b, c = (x + side for x in names)
            (p0, p1, p2, p3) = mob.limbs[mob.limb_of[a]]["pts"]
            body = "chest" if rad is front else "hips"
            m.tube([p0 + Vector((-0.02 * s, 0, lift)), p0.lerp(p1, 0.55), p1, p1.lerp(p2, 0.55), p2], [rad[0], rad[1], rad[2], rad[3], rad[4]], n,
                   [{body: 0.6, a: 0.4}, a, {a: 0.5, b: 0.5}, b, {b: 0.5, c: 0.5}],
                   lambda i, k: upper if i < 2 else lower, jitter=0.05)
            m.tube([p2, p3 + Vector((0, 0.02, size[2]))], [rad[4], rad[4] * 1.1], n, [{b: 0.5, c: 0.5}, c], lower, ends=False)
            m.box(p3 + Vector((0, 0.02 - size[1] * 0.18, size[2] / 2)), size, c, foot, taper=0.78)


def quad_death(mob, lie, height, side=1, dip=22):
    """Front legs give way, then it falls on its side. lie: half width of the body."""
    buckle = mob.pose(**{"hips@": (0, -0.05, -0.12 * height), "hips": (12, 5 * side, 0), "chest": (6, 0, 0), "neck": (dip, 0, 12 * side), "head": (dip * 0.45, 0, 0),
                         "jaw": (18, 0, 0), "fl": (0.02, 0.14, 0, 45, 0, 0), "fr": (-0.02, 0.1, 0, 40, 0, 0)})
    tip = mob.pose(**{"hips@": (0.1 * side, -0.04, -0.45 * height), "hips": (8, 48 * side, 0), "neck": (dip * 0.8, 12 * side, 8), "head": (8, 0, 0), "jaw": (12, 0, 0),
                      "fl": (0, 0.1, 0.05, 50, 0, 0.5), "fr": (0, 0.06, 0.05, 45, 0, 0.5), "hl": (0, 0, 0, 10, 0, 0.5), "hr": (0, 0, 0, 10, 0, 0.5)})
    down = mob.pose(**{"eyes@": (0, 0.12, -0.05), "hips@": (0.2 * side, 0, lie - height), "hips": (0, 88 * side, 0), "neck": (14, 8 * side, 0), "head": (6, 6 * side, 0), "jaw": (14, 0, 0),
                       "fl": (0, 0.12, 0.1, 40, 0, 1), "fr": (0, -0.02, 0.06, 30, 0, 1), "hl": (0, -0.08, 0.06, 20, 0, 1), "hr": (0, 0.1, 0.02, 25, 0, 1)})
    bump = mob.add(down, **{"hips@": (0, 0, 0.035), "neck": (-6, 0, 0)})
    R = mob.base
    return dict(secs=1.6, fn=mob.keyed([(0, R), (0.2, buckle, "out"), (0.4, mob.add(buckle, hips=(3, 2 * side, 0)), "lin"), (0.62, tip, "in"), (0.8, down, "lin"),
                                        (0.9, bump, "out"), (1.02, down, "in"), (1.6, down, "lin")]))


def make_wolf():
    mob = Mob("wolf", "Wolf", 0.45)
    quad_rig(mob, [(0, 0.40, 0.80), (0, 0.12, 0.81), (0, -0.14, 0.82), (0, -0.42, 0.88), (0, -0.66, 1.02), (0, -1.0, 0.98)],
             [(0.12, -0.36, 0.72), (0.14, -0.25, 0.49), (0.14, -0.33, 0.16), (0.14, -0.38, 0.0)],
             [(0.11, 0.40, 0.74), (0.14, 0.28, 0.50), (0.14, 0.54, 0.27), (0.14, 0.45, 0.0)])
    mob.bone("jaw", "head", (0, -0.74, 0.975), (0, -0.96, 0.93))
    mob.eyes((0, -0.85, 1.058))
    tail = [(0, 0.52, 0.84), (0, 0.68, 0.72), (0, 0.80, 0.54), (0, 0.86, 0.34)]
    mob.chain("tail", "hips", tail, k=90, damp=6, wind=1.6)

    fur, dark, light = (82, 76, 78), (46, 43, 50), (128, 116, 104)
    m = mob.body = Body(11)
    rows = [(0.57, 0.80, 0.07, 0.06, "hips"), (0.46, 0.80, 0.155, 0.125, "hips"), (0.22, 0.81, 0.145, 0.12, {"hips": 0.5, "spine": 0.5}),
            (0.0, 0.81, 0.15, 0.125, "spine"), (-0.2, 0.79, 0.23, 0.17, {"spine": 0.4, "chest": 0.6}), (-0.38, 0.81, 0.245, 0.185, "chest"),
            (-0.52, 0.90, 0.185, 0.145, {"chest": 0.5, "neck": 0.5}), (-0.64, 0.99, 0.14, 0.12, "neck"), (-0.72, 1.03, 0.1, 0.09, "head")]
    m.tube([(0, r[0], r[1]) for r in rows], [(r[2], r[3]) for r in rows], 8, [r[4] for r in rows], band(8, dark, fur, light), ref=(0, 0, 1), jitter=0.05)
    quad_legs(m, mob, ((0.16, 0.085), (0.11, 0.075), 0.07, 0.052, 0.044), ((0.18, 0.10), (0.15, 0.09), 0.085, 0.05, 0.042), 5, fur, mix(fur, dark, 0.35), mix(fur, light, 0.45), (0.12, 0.18, 0.075))
    # hackles and ruff: the pointed outline makes it a wolf and not a dog
    for i, y in enumerate((0.30, 0.14, -0.02, -0.17, -0.31, -0.44, -0.56)):
        z = 0.94 + 0.045 * i * (i > 1) * 0.6 + 0.02
        b = "hips" if y > 0.2 else "spine" if y > -0.1 else "chest" if y > -0.4 else "neck"
        ln = 0.12 + 0.02 * i
        m.spike((0, y, z - 0.05), (m.u(-0.02, 0.02), y + ln, z + 0.05 + 0.008 * i), (0.09, 0.05), 4, b, mix(dark, BLACK, 0.3 * (i % 2)))
    for s in (1, -1):
        for i, (a, y, z, ln) in enumerate(((0.35, -0.60, 1.03, 0.17), (1.1, -0.58, 0.98, 0.2), (1.9, -0.55, 0.92, 0.2), (2.7, -0.50, 0.85, 0.18))):
            d = Vector((math.sin(a) * s, 0, math.cos(a)))
            p = Vector((0, y, z - 0.02)) + Vector((d.x * 0.10, 0, d.z * 0.13))
            m.spike(p, p + d * 0.085 + Vector((0, ln, -0.04)), (0.06, 0.06), 4, {"neck": 0.7, "chest": 0.3}, (dark, fur, mix(fur, light, 0.5), light)[i])
    # head
    rows = [(-0.68, 1.04, 0.095, 0.09), (-0.77, 1.05, 0.10, 0.10), (-0.845, 1.03, 0.072, 0.068), (-0.97, 1.0, 0.042, 0.042), (-1.015, 0.998, 0.03, 0.032)]
    m.tube([(0, r[0], r[1]) for r in rows], [(r[2], r[3]) for r in rows], 6, "head", lambda i, k: dark if k in (0, 5) and i < 3 else light if i == 0 else fur, ref=(0, 0, 1), jitter=0.03)
    m.box((0, -1.02, 1.015), (0.045, 0.03, 0.035), "head", BLACK)
    m.tube([(0, -0.73, 0.965), (0, -0.85, 0.952), (0, -0.975, 0.945)], [(0.03, 0.055), (0.022, 0.042), (0.012, 0.022)], 5, "jaw", mix(fur, light, 0.6), ref=(0, 0, 1))
    m.box((0, -0.86, 0.972), (0.05, 0.16, 0.012), "jaw", (110, 44, 44))
    for s in (1, -1):
        m.spike((s * 0.055, -0.74, 1.10), (s * 0.085, -0.68, 1.27), (0.045, 0.028), 4, "head", dark)
        m.spike((s * 0.075, -0.71, 1.02), (s * 0.15, -0.60, 0.95), (0.05, 0.03), 4, "head", light)
        m.box((s * 0.056, -0.852, 1.058), (0.03, 0.03, 0.02), "eyes", AMBER, rot=(0, s * 24, s * 30), glow=True)
        for y, ln in ((-0.965, 0.055), (-0.90, 0.032)):
            m.spike((s * 0.03, y, 0.985), (s * 0.031, y, 0.985 - ln), 0.011, 3, "head", BONE)
        m.spike((s * 0.02, -0.945, 0.95), (s * 0.023, -0.95, 0.995), 0.009, 3, "jaw", BONE)
    m.tube(tail, [(0.04, 0.04), (0.08, 0.07), (0.075, 0.065), (0.008, 0.008)], 5, ["hips", {"tail_1": 0.5, "tail_2": 0.5}, {"tail_2": 0.5, "tail_3": 0.5}, "tail_3"],
           lambda i, k: dark if i == 2 else fur, jitter=0.1)

    R = mob.base = {**mob.base, "hips@": (0, 0, -0.03), "neck": (14, 0, 0), "head": (-6, 0, 0), "jaw": (4, 0, 0)}

    def idle(t):
        u = t / 3.0
        return mob.add(R, **{"hips@": (0.01 * wave(u), 0, 0.006 * wave(u * 2)), "chest": (1.2 * wave(u * 2), 0.8 * wave(u), 0), "neck": (-1.5 * wave(u * 2), 0, 7 * wave(u)),
                             "head": (1.5 * wave(u * 2 + 0.1), 5 * wave(u), 5 * wave(u + 0.1)), "jaw": (4 + 4 * wave(u * 2 + 0.2), 0, 0)})
    mob.clips["idle"] = dict(secs=3.0, loop=True, fn=idle, wind=0.3, note="head low, growls and watches")

    def gallop(t, speed=6.0, T=0.4333):
        u = t / T
        g = lambda ph, c: gait(u + ph, speed, T, 0.25, 0.17, 70, c)
        return mob.add(R, **{"hips@": (0, 0, -0.05 + 0.045 * wave(u + 0.02)), "hips": (9 * wave(u + 0.62), 0, 0), "spine": (-9 * wave(u + 0.72), 0, 0), "chest": (-7 * wave(u + 0.72), 0, 0),
                             "neck": (-6 + 8 * wave(u + 0.68), 0, 0), "head": (2 + 5 * wave(u + 0.6), 0, 0), "jaw": (10 + 5 * wave(u), 0, 0),
                             "hl": g(0, -0.10), "hr": g(0.90, -0.10), "fl": g(0.52, 0.02), "fr": g(0.40, 0.02)})
    mob.clips["move"] = dict(secs=0.4333, loop=True, fn=gallop, wind=6, speed=6.0, note="gallop")

    def walk(t, speed=1.4, T=0.8):
        u = t / T
        g = lambda ph: gait(u + ph, speed, T, 0.6, 0.09, 45)
        return mob.add(R, **{"hips@": (0.01 * wave(u), 0, -0.045 + 0.008 * wave(u * 2)), "hips": (0, 2 * wave(u), 3 * wave(u + 0.2)), "chest": (0, -2 * wave(u), -4 * wave(u + 0.2)),
                             "neck": (6 + 3 * wave(u * 2 + 0.3), 0, 2 * wave(u)), "hl": g(0), "fl": g(0.75), "hr": g(0.5), "fr": g(0.25)})
    mob.clips["walk"] = dict(secs=0.8, loop=True, fn=walk, wind=1.4, speed=1.4, note="prowls, for wandering and circling")

    crouch = mob.add(R, **{"hips@": (0, 0.12, -0.13), "hips": (4, 0, 0), "chest": (4, 0, 0), "neck": (10, 0, 0), "head": (-18, 0, 0), "jaw": (6, 0, 0)})
    leap = mob.add(R, **{"hips@": (0, -0.42, 0.02), "hips": (-14, 0, 0), "chest": (-4, 0, 0), "neck": (-12, 0, 0), "head": (-8, 0, 0), "jaw": (38, 0, 0),
                         "fl": (0.02, -0.42, 0.34, 35), "fr": (-0.02, -0.34, 0.3, 45), "hl": (0, 0.0, 0.0, 30), "hr": (0, 0.04, 0.0, 34)})
    snap = mob.add(R, **{"hips@": (0, -0.58, -0.06), "hips": (2, 0, 0), "neck": (14, 8, 6), "head": (8, 14, 4), "jaw": (-4, 0, 0),
                         "fl": (0.02, -0.56, 0.02, 0), "fr": (-0.02, -0.48, 0.0, 0), "hl": (0, -0.12, 0, 40), "hr": (0, -0.06, 0, 40)})
    back = mob.add(R, **{"hips@": (0, -0.25, -0.05), "neck": (8, 0, 0), "fl": (0, -0.3, 0.08, 20), "fr": (0, -0.25, 0), "hl": (0, -0.1, 0), "hr": (0, -0.05, 0.05, 15)})
    mob.clips["attack"] = dict(secs=1.1, strike=0.5333, note="crouches, leaps 0.6 m forward and bites", fn=mob.keyed([
        (0, R), (0.28, crouch, "soft"), (0.4, mob.add(crouch, **{"hips@": (0, 0.02, -0.02)}), "lin"), (0.5, leap, "in"), (0.5333, snap, "lin"),
        (0.62, mob.add(snap, neck=(0, -14, -14), head=(0, -22, -6)), "soft"), (0.72, mob.add(snap, neck=(0, 2, 4)), "soft"), (0.88, back, "soft"), (1.1, R, "soft")]))
    flinch = mob.add(R, **{"hips@": (0.05, 0.12, -0.07), "hips": (-4, 8, -6), "chest": (-8, 4, -8), "neck": (-26, 0, -22), "head": (14, -14, -10), "jaw": (22, 0, 0)})
    mob.clips["hit"] = dict(secs=0.4, note="flinch", fn=mob.keyed([(0, R), (0.0667, flinch, "out"), (0.1667, mob.add(flinch, neck=(6, 0, 4)), "soft"), (0.4, R, "soft")]))
    mob.clips["death"] = dict(quad_death(mob, 0.17, 0.80), note="falls on its left side")
    return mob


def make_boar():
    mob = Mob("boar", "Wild boar", 0.5)
    quad_rig(mob, [(0, 0.40, 0.66), (0, 0.14, 0.67), (0, -0.14, 0.70), (0, -0.44, 0.76), (0, -0.58, 0.74), (0, -1.05, 0.50)],
             [(0.15, -0.34, 0.52), (0.17, -0.23, 0.36), (0.17, -0.31, 0.13), (0.17, -0.34, 0.0)],
             [(0.13, 0.42, 0.55), (0.17, 0.30, 0.37), (0.16, 0.50, 0.20), (0.16, 0.44, 0.0)])
    mob.bone("jaw", "head", (0, -0.74, 0.55), (0, -1.0, 0.43))
    mob.eyes((0, -0.785, 0.735))
    tail = [(0, 0.60, 0.74), (0, 0.70, 0.64), (0, 0.72, 0.50)]
    mob.chain("tail", "hips", tail, k=80, damp=4, wind=1.2)

    hide, dark, belly = (92, 68, 52), (54, 41, 38), (112, 88, 68)
    m = mob.body = Body(23)
    rows = [(0.62, 0.68, 0.09, 0.08, "hips"), (0.50, 0.68, 0.21, 0.17, "hips"), (0.22, 0.66, 0.255, 0.21, {"hips": 0.5, "spine": 0.5}), (-0.06, 0.69, 0.285, 0.235, {"spine": 0.7, "chest": 0.3}),
            (-0.30, 0.74, 0.315, 0.235, "chest"), (-0.48, 0.76, 0.26, 0.20, {"chest": 0.6, "neck": 0.4}), (-0.62, 0.74, 0.19, 0.16, {"neck": 0.5, "head": 0.5})]
    base = band(8, dark, hide, belly)
    moss = {(2, 0), (3, 7), (3, 0), (4, 7), (1, 0)}
    m.tube([(0, r[0], r[1]) for r in rows], [(r[2], r[3]) for r in rows], 8, [r[4] for r in rows],
           lambda i, k: mix(base(i, k), MOSS, 0.65) if (i, k) in moss else base(i, k), ref=(0, 0, 1), jitter=0.05)
    quad_legs(m, mob, ((0.14, 0.09), (0.10, 0.075), 0.065, 0.045, 0.038), ((0.18, 0.1), (0.13, 0.09), 0.07, 0.046, 0.036), 5, hide, dark, BLACK, (0.085, 0.12, 0.07))
    for i, y in enumerate((0.34, 0.2, 0.06, -0.07, -0.19, -0.30, -0.41, -0.52, -0.62)):
        z = (0.90, 0.91, 0.93, 0.96, 1.0, 1.04, 1.03, 0.97, 0.89)[i]
        b = "hips" if y > 0.25 else "spine" if y > -0.1 else "chest" if y > -0.45 else "neck" if y > -0.55 else "head"
        hi = 0.06 + 0.09 * math.sin(math.pi * clamp((i + 1) / 10))
        m.spike((0, y, z - 0.06), (m.u(-0.03, 0.03), y + 0.12, z + hi), (0.085, 0.035), 4, b, BLACK if i % 2 else dark)
    # wedge head with a snout disc
    rows = [(-0.56, 0.76, 0.18, 0.15), (-0.72, 0.70, 0.145, 0.125), (-0.88, 0.60, 0.092, 0.08), (-1.04, 0.515, 0.062, 0.06)]
    m.tube([(0, r[0], r[1]) for r in rows], [(r[2], r[3]) for r in rows], 6, "head", lambda i, k: dark if k in (0, 5) else hide, ref=(0, 0, 1), jitter=0.04)
    m.box((0, -1.07, 0.50), (0.12, 0.04, 0.115), "head", (138, 92, 84), rot=(28, 0, 0))
    for s in (1, -1):
        m.box((s * 0.026, -1.092, 0.496), (0.02, 0.012, 0.03), "head", BLACK, rot=(28, 0, 0))
    m.tube([(0, -0.72, 0.565), (0, -0.88, 0.49), (0, -1.0, 0.44)], [(0.05, 0.075), (0.036, 0.055), (0.02, 0.035)], 5, "jaw", mix(hide, belly, 0.5), ref=(0, 0, 1))
    for s in (1, -1):
        m.tube([(s * 0.035, -0.93, 0.47), (s * 0.11, -0.97, 0.50), (s * 0.135, -0.98, 0.60), (s * 0.10, -0.96, 0.70)], [0.024, 0.026, 0.02, 0.002], 4, "jaw", BONE, ends=False)
        m.spike((s * 0.05, -0.86, 0.56), (s * 0.115, -0.88, 0.64), 0.018, 3, "head", BONE)
        m.spike((s * 0.09, -0.64, 0.86), (s * 0.19, -0.58, 1.02), (0.03, 0.06), 4, "head", dark)
        m.box((s * 0.098, -0.785, 0.735), (0.025, 0.035, 0.026), "eyes", (255, 84, 48), rot=(20, 0, s * 18), glow=True)
        m.spike((s * 0.1, -0.68, 0.62), (s * 0.17, -0.58, 0.48), (0.06, 0.03), 4, "head", hide)
    # an old arrow that never killed it
    p, q = Vector((0.16, 0.02, 0.84)), Vector((0.40, 0.14, 1.08))
    m.tube([p, q], [0.011, 0.011], 3, "spine", WOOD)
    d = (q - p).normalized()
    m.rag([[q - d * 0.1 + Vector((0.03, -0.03, 0.02)), q - d * 0.1 - Vector((0.03, -0.03, 0.02))], [q + Vector((0.03, -0.03, 0.02)), q - Vector((0.03, -0.03, 0.02))]], ["spine"] * 2, BONE_DARK)
    m.tube(tail, [0.022, 0.016, 0.035], 3, ["hips", {"tail_1": 0.5, "tail_2": 0.5}, "tail_2"], dark)

    R = mob.base = {**mob.base, "neck": (4, 0, 0)}

    def idle(t):
        u = t / 3.0
        snort = max(0.0, wave(u * 2 + 0.3)) ** 4
        return mob.add(R, **{"hips@": (0.008 * wave(u), 0, 0.005 * wave(u * 2)), "chest": (1.0 * wave(u * 2), 0, 0), "neck": (3 * wave(u) + 5 * snort, 0, 5 * wave(u + 0.2)),
                             "head": (-4 * snort, 3 * wave(u), 3 * wave(u)), "jaw": (3 + 3 * snort, 0, 0)})
    mob.clips["idle"] = dict(secs=3.0, loop=True, fn=idle, wind=0.3, note="snorts and sniffs the ground")

    def trot(t, speed=2.5, T=0.4333):
        u = t / T
        g = lambda ph: gait(u + ph, speed, T, 0.42, 0.11, 55)
        return mob.add(R, **{"hips@": (0, 0, -0.045 + 0.018 * wave(u * 2 + 0.1)), "hips": (1.5 * wave(u * 2), 1.5 * wave(u), 2 * wave(u)), "chest": (-1.5 * wave(u * 2), -1.5 * wave(u), -3 * wave(u)),
                             "neck": (4 * wave(u * 2 + 0.3), 0, 0), "jaw": (4, 0, 0), "hl": g(0), "fr": g(0.02), "hr": g(0.5), "fl": g(0.52)})
    mob.clips["move"] = dict(secs=0.4333, loop=True, fn=trot, wind=2.5, speed=2.5, note="trot")

    def charge(t, speed=7.0, T=0.3333):
        u = t / T
        g = lambda ph, c: gait(u + ph, speed, T, 0.2, 0.13, 70, c)
        return mob.add(R, **{"hips@": (0, 0, -0.04 + 0.04 * wave(u)), "hips": (4 + 7 * wave(u + 0.62), 0, 0), "spine": (-5 * wave(u + 0.72), 0, 0), "chest": (-5 * wave(u + 0.72), 0, 0),
                             "neck": (12 + 5 * wave(u + 0.68), 0, 0), "head": (6, 0, 0), "jaw": (8, 0, 0), "hl": g(0, -0.06), "hr": g(0.9, -0.06), "fl": g(0.52, 0), "fr": g(0.42, 0)})
    mob.clips["charge"] = dict(secs=0.3333, loop=True, fn=charge, wind=7, speed=7.0, note="gallop with the tusks down, for a rush")

    low = mob.add(R, **{"hips@": (0, 0.12, -0.05), "hips": (6, 0, 0), "chest": (6, 0, 0), "neck": (20, 0, -10), "head": (12, 0, -6)})
    scrape = mob.add(low, fl=(0, 0.11, 0.03, 45))
    gore = mob.add(R, **{"hips@": (0, -0.34, -0.04), "hips": (4, 0, 0), "neck": (14, 0, 4), "head": (6, 10, 4), "fl": (0, -0.34, 0.02), "fr": (0, -0.24, 0), "hl": (0, 0.02, 0, 40), "hr": (0, -0.1, 0, 30)})
    toss = mob.add(R, **{"hips@": (0, -0.40, 0.0), "hips": (-5, 0, 0), "chest": (-6, 0, 4), "neck": (-30, -12, 16), "head": (-16, -18, 8), "jaw": (8, 0, 0),
                         "fl": (0, -0.34, 0.0), "fr": (0, -0.24, 0), "hl": (0, -0.05, 0, 30), "hr": (0, -0.14, 0, 20)})
    back = mob.add(R, **{"hips@": (0, -0.18, -0.03), "fl": (0, -0.2, 0.07, 20), "fr": (0, -0.14, 0), "hl": (0, -0.04, 0.0), "hr": (0, -0.08, 0.05, 20)})
    mob.clips["attack"] = dict(secs=1.2, strike=0.6333, note="scrapes the ground, lunges 0.4 m and rips the tusks up", fn=mob.keyed([
        (0, R), (0.2, low, "soft"), (0.3, mob.add(low, fl=(0, -0.08, 0.08, 10)), "soft"), (0.42, scrape, "in"), (0.5, low, "soft"), (0.6, gore, "in"), (0.7, toss, "out"),
        (0.82, mob.add(toss, neck=(4, 0, -4)), "soft"), (1.0, back, "soft"), (1.2, R, "soft")]))
    flinch = mob.add(R, **{"hips@": (0.04, 0.09, -0.04), "hips": (-3, 6, -5), "chest": (-5, 3, -6), "neck": (-16, 0, -16), "head": (6, -10, -8), "jaw": (22, 0, 0)})
    mob.clips["hit"] = dict(secs=0.4, note="flinch", fn=mob.keyed([(0, R), (0.0667, flinch, "out"), (0.1667, mob.add(flinch, neck=(4, 0, 4)), "soft"), (0.4, R, "soft")]))
    mob.clips["death"] = dict(quad_death(mob, 0.23, 0.66, side=-1, dip=-8), note="falls on its right side")
    return mob


# -------------------------------------------------------------- two-legged mobs

def biped_rig(mob, spine, arm, leg):
    """spine: points hips, spine, chest, neck, head, crown; neck may start off the chest's end."""
    for i, n in enumerate(("hips", "spine", "chest", "neck", "head")):
        mob.bone(n, ("root", "hips", "spine", "chest", "neck")[i], spine[i], spine[i + 1])
    for side, s in SIDES:
        flip = lambda pts: [(p[0] * s, p[1], p[2]) for p in pts]
        mob.limb("a" + side.lower(), "chest", ["upperarm." + side, "forearm." + side, "hand." + side], flip(arm), arm=True)
        mob.limb("l" + side.lower(), "hips", ["thigh." + side, "shin." + side, "foot." + side], flip(leg))


def biped_fall(mob, hip, lie, kneel, t):
    """Sinks to the knees, then falls on the face. hip: height of the hips, t: seconds."""
    R = mob.base
    jolt = mob.add(R, **{"hips@": (0, 0.04 * hip, -0.06 * hip), "chest": (-14, 5, 8), "neck": (-12, 0, 8), "al": (0.1, -0.1, 0.12), "ar": (-0.1, -0.1, 0.12)})
    knees = mob.add(R, **{"hips@": (0, 0.04 * hip, -kneel), "hips": (4, 0, 0), "spine": (10, 4, 0), "chest": (12, 0, 4), "neck": (14, 4, 0), "head": (12, 0, 0), "jaw": (10, 0, 0),
                          "ll": (0.02, 0.46 * hip, 0.05, 62, 0), "lr": (-0.02, 0.50 * hip, 0.05, 62, 0), "al": (0.02, 0.02, -0.1), "ar": (-0.02, 0.02, -0.1)})
    tip = mob.add(R, **{"hips@": (0, -0.06 * hip, -(kneel + hip - lie) / 2), "hips": (42, 0, 2), "spine": (8, 0, 0), "chest": (6, 0, 4), "neck": (0, 4, 8),
                        "ll": (0.02, 0.4 * hip, 0.05, 75, 0, 0.4), "lr": (-0.02, 0.44 * hip, 0.05, 75, 0, 0.4), "al": (0.1, -0.2, 0.2), "ar": (-0.1, -0.2, 0.2)})
    # stretched out, so that no knee or elbow ends up in the ground
    down = mob.add(R, **{"eyes@": (0, 0.06 * hip + 0.02, 0), "hips@": (0, -0.25 * hip, lie - hip), "hips": (86, 0, 4), "spine": (-14, 0, 0), "chest": (-10, 0, 4), "neck": (-26, 8, 14), "head": (-16, 6, 14), "jaw": (12, 0, 0),
                         "ll": (0.10 * hip, 0.1 * hip, -0.3 * hip, 60, 8, 1), "lr": (-0.06 * hip, 0.1 * hip, -0.16 * hip, 60, -10, 1), "al": (0.12 * hip, -0.45 * hip, 1.5 * hip), "ar": (-0.35 * hip, -0.4 * hip, 0.3 * hip)})
    if mob.weapon:
        down["aim"] = (-0.45, -0.25, 1.0)
    return dict(secs=t, fn=mob.keyed([(0, R), (0.07 * t, jolt, "out"), (0.13 * t, jolt, "soft"), (0.32 * t, knees, "in"), (0.48 * t, mob.add(knees, chest=(5, 3, 0)), "soft"), (0.6 * t, tip, "in"),
                                      (0.68 * t, down, "lin"), (0.72 * t, mob.add(down, **{"hips@": (0, 0, 0.02 * hip)}), "out"), (0.77 * t, down, "in"), (t, down, "lin")]))


def collapse(mob, secs, seed):
    """The magic is gone: every bone drops on its own and stays lying as a heap."""
    def track(start):
        rng = random.Random(seed)
        n = round(secs * FPS) + 1
        out = [dict() for _ in range(n)]
        for b, (parent, h, t) in mob.bones.items():
            if b in mob.chained:
                continue
            if b == "root":
                for f in range(n):
                    out[f][b] = Matrix.Identity(4)
                continue
            mid = (h + t) / 2
            big = {"chest": 0.15, "head": 0.1, "hips": 0.07}.get(b, 0.03)
            if b == "head":
                mid = Vector((0, -0.02, 1.68))
            c0, q0 = start[b] @ mid, start[b].to_quaternion()
            axis = (q0 @ (t - h)).normalized()
            a = rng.uniform(0, math.tau)
            flat = Vector((math.cos(a), math.sin(a), 0))
            if b == "head":  # the skull rolls to a stop looking ahead
                q1 = Euler((math.radians(-16), math.radians(24), math.radians(20))).to_quaternion()
            elif b == "chest":
                q1 = Euler((math.radians(78), 0, math.radians(-25))).to_quaternion()
            else:
                q1 = axis.rotation_difference(flat) @ q0
            side = Vector((c0.x, c0.y, 0))
            end = side * rng.uniform(0.7, 1.3) + Vector((rng.uniform(-0.16, 0.16), rng.uniform(-0.22, 0.14), 0))
            if b == "head":
                end = Vector((0.12, -0.42, 0))
            if b == mob.weapon:
                end = Vector((-0.52, -0.3, 0))
                q1 = axis.rotation_difference(Vector((0.35, -1, 0)).normalized()) @ q0
            end.z = big
            wait = 0.1 + 0.16 * clamp((c0.z - 0.1) / 1.6) + rng.uniform(0, 0.05)
            fall = math.sqrt(max(0.02, 2 * (c0.z - big) / 9.0))
            for f in range(n):
                s = f / FPS - wait
                if s <= 0:
                    c, q = c0 + Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), 0)) * (0.006 if f else 0), q0
                else:
                    x = clamp(s / (fall + 0.22))
                    c = c0.lerp(end, 1 - (1 - x) ** 2)
                    if s < fall:
                        c.z = max(big, c0.z - 4.5 * s * s)
                    else:
                        hop = clamp((s - fall) / 0.22)
                        c.z = big + 0.22 * fall * 4 * hop * (1 - hop) * 0.6
                    q = q0.slerp(q1, smooth(x))
                out[f][b] = Matrix.Translation(c) @ q.to_matrix().to_4x4() @ Matrix.Translation(-mid)
                if b == "eyes":
                    out[f][b] = out[f]["head"] @ Matrix.Translation((0, 0.06 * smooth(f / FPS / 0.5), 0))
        return out
    return track


def make_skeleton():
    mob = Mob("skeleton", "Skeleton", 0.35, weapon_r=0.02)
    biped_rig(mob, [(0, 0.02, 0.93), (0, 0.03, 1.03), (0, 0.04, 1.18), (0, 0.02, 1.46), (0, 0.0, 1.56), (0, -0.01, 1.8)],
              [(0.19, 0.02, 1.42), (0.27, 0.07, 1.16), (0.27, -0.10, 0.95), (0.27, -0.16, 0.86)],
              [(0.095, 0.02, 0.92), (0.12, -0.04, 0.50), (0.12, 0.05, 0.09), (0.125, -0.08, 0.0)])
    mob.bone("jaw", "head", (0, -0.03, 1.60), (0, -0.10, 1.56))
    mob.eyes((0, -0.11, 1.70))
    grip = mob.limbs["ar"]["pts"][2] + Vector((0, -0.055, -0.07))
    aim = Vector((-0.05, -0.85, -0.42)).normalized()
    mob.bone("weapon", "hand.R", grip, grip + aim * 0.9)
    mob.weapon = "weapon"
    mob.base["aim"] = tuple(aim)
    cape = [(0, 0.10, 1.44), (0, 0.19, 1.16), (0, 0.23, 0.88), (0, 0.25, 0.62)]
    mob.chain("cape", "chest", cape, k=45, damp=5, wind=1.8)
    loin = [(0, -0.09, 0.96), (0, -0.13, 0.76), (0, -0.14, 0.56)]
    mob.chain("loin", "hips", loin, k=50, damp=5, wind=1.6)

    m = mob.body = Body(5)
    dirty = lambda i, k: BONE if (i + k) % 3 else mix(BONE, BONE_DARK, 0.6)
    # pelvis and spine: every part hangs on one bone only, so the heap can fall apart
    for s in (1, -1):
        m.tube([(s * 0.02, 0.05, 0.95), (s * 0.10, 0.03, 1.02), (s * 0.135, -0.03, 1.0), (s * 0.09, -0.05, 0.90)], [(0.03, 0.05), (0.022, 0.06), (0.02, 0.045), 0.025], 4, "hips", dirty)
    m.box((0, 0.05, 0.94), (0.08, 0.05, 0.12), "hips", BONE_DARK, taper=0.7)
    for z, y, b in ((1.04, 0.045, "spine"), (1.10, 0.05, "spine"), (1.16, 0.055, "spine"), (1.23, 0.06, "chest"), (1.31, 0.06, "chest"), (1.39, 0.05, "chest"), (1.48, 0.025, "neck"), (1.54, 0.015, "neck")):
        m.box((0, y, z), (0.062, 0.055, 0.045), b, BONE if b != "neck" else BONE_DARK, rot=(m.u(-8, 8), 0, 0))
        m.spike((0, y + 0.02, z), (0, y + 0.07, z - 0.02), 0.016, 3, b, BONE_DARK)
    for i, z in enumerate((1.42, 1.35, 1.28, 1.21)):
        w = (0.125, 0.152, 0.155, 0.135)[i]
        for s in (1, -1):
            pts = [(0, 0.065, z), (s * w, 0.05, z - 0.01), (s * w * 1.02, -0.06, z - 0.04), (s * 0.035, -0.115, z - 0.045)]
            if i == 2 and s > 0:
                pts = pts[:3]  # a broken rib
            m.tube(pts, [0.016, 0.019, 0.018, 0.012][:len(pts)], 3, "chest", dirty, ref=(0, 0, 1))
    m.box((0, -0.115, 1.32), (0.05, 0.022, 0.2), "chest", BONE, taper=1.3)
    for s in (1, -1):
        m.tube([(s * 0.02, -0.10, 1.44), (s * 0.11, -0.06, 1.465), (s * 0.19, 0.01, 1.45)], [0.016, 0.014, 0.026], 4, "chest", BONE)
        m.box((s * 0.11, 0.085, 1.37), (0.10, 0.018, 0.13), "chest", BONE_DARK, rot=(0, s * 14, s * -10), taper=1.25)
    # skull
    rows = [(1.605, 0.05, 0.075, 0.035), (1.66, 0.066, 0.10, 0.075), (1.73, 0.083, 0.10, 0.105), (1.80, 0.066, 0.07, 0.085)]
    rings = []
    for z, wd, fr, bk in rows:
        ring = []
        for k in range(8):
            a = math.radians(45 * k + 22.5)
            c = math.cos(a)
            ring.append(m.vert((math.sin(a) * wd, -c * (fr if c > 0 else bk) - 0.01, z), "head"))
        rings.append(ring)
    m.skin(rings, lambda i, k: BONE if i else mix(BONE, BONE_DARK, 0.5))
    m.cap(rings[0], (0, 0, 1.60), "head", BONE_DARK, flip=True)
    m.cap(rings[-1], (0, 0.0, 1.825), "head", BONE)
    for s in (1, -1):
        m.box((s * 0.036, -0.10, 1.70), (0.042, 0.03, 0.042), "head", BLACK, rot=(0, s * 10, s * 16))
        m.box((s * 0.036, -0.113, 1.698), (0.018, 0.014, 0.018), "eyes", GLOW, rot=(0, 45, s * 14), glow=True)
        m.box((s * 0.052, -0.07, 1.655), (0.02, 0.05, 0.022), "head", BONE)
    m.spike((0, -0.10, 1.64), (0, -0.105, 1.685), (0.014, 0.018), 3, "head", BLACK)
    for x in (-0.027, -0.009, 0.009, 0.027):
        m.box((x, -0.083, 1.597), (0.013, 0.012, 0.024), "head", BONE)
    m.box((0, -0.06, 1.553), (0.085, 0.085, 0.032), "jaw", BONE, taper=1.1)
    for s in (1, -1):
        m.box((s * 0.047, -0.015, 1.585), (0.014, 0.035, 0.065), "jaw", BONE_DARK, rot=(-20, 0, 0))
    for x in (-0.024, -0.008, 0.008, 0.024):
        m.box((x, -0.094, 1.576), (0.012, 0.011, 0.02), "jaw", BONE)
    # dented helmet with a nose guard
    tilt = about(Vector((0, 0, 1.76)), rot(-5, 6, 0))
    iron = lambda i, k: RUST if (i * 3 + k) % 5 == 0 else mix(IRON, RUST, 0.15 + 0.2 * ((i + k) % 2))
    hat = [(0.100, 1.735), (0.106, 1.765), (0.092, 1.83), (0.05, 1.89)]
    rings = [[m.vert(tilt @ Vector((math.cos(math.tau * k / 8) * r, math.sin(math.tau * k / 8) * r * 1.17 * (0.86 if (i, k) == (2, 1) else 1), z)), "head") for k in range(8)] for i, (r, z) in enumerate(hat)]
    m.skin(rings, lambda i, k: mix(RUST, BLACK, 0.35) if i == 0 else iron(i, k))
    m.cap(rings[-1], tilt @ Vector((0, 0.01, 1.935)), "head", IRON)
    m.box(tilt @ Vector((0, -0.124, 1.705)), (0.022, 0.014, 0.085), "head", mix(IRON, RUST, 0.4), taper=1.3)
    # limbs: shafts with knobs
    for side, s in SIDES:
        for key, r in (("a", 0.02), ("l", 0.027)):
            p = mob.limbs[key + side.lower()]["pts"]
            names = mob.limbs[key + side.lower()]["names"]
            for j in range(2):
                a, b = p[j], p[j + 1]
                m.tube([a.lerp(b, f) for f in (0.02, 0.12, 0.5, 0.88, 0.98)], [r * 1.5, r * 1.15, r * 0.85, r * 1.1, r * 1.55], 4, names[j], dirty, jitter=0.1)
                if j:  # the second bone of forearm and shin
                    o = Vector((s * 0.026, 0.012, 0))
                    m.tube([a.lerp(b, 0.1) + o, a.lerp(b, 0.9) + o], [r * 0.6, r * 0.6], 3, names[j], BONE_DARK, ends=False)
        hand, w = mob.limbs["a" + side.lower()]["pts"][2], "hand." + side
        d = Vector((0, -0.55, -0.83))
        m.box(hand + d * 0.04, (0.055, 0.045, 0.06), w, BONE)
        for x in (-0.02, 0.0, 0.02):
            a = hand + d * 0.06 + Vector((x, 0, 0))
            curl = Vector((-s * 0.01, 0.055, -0.02)) if s < 0 else Vector((0, -0.005, -0.05))
            m.tube([a, a + d * 0.04, a + d * 0.045 + curl], [0.011, 0.011, 0.005], 3, w, BONE, ends=False)
        ankle, toe = mob.limbs["l" + side.lower()]["pts"][2:]
        m.tube([ankle + Vector((0, 0.05, -0.055)), ankle + Vector((0, -0.02, -0.03)), toe + Vector((0, -0.07, 0.02))], [0.028, (0.034, 0.035), (0.016, 0.048)], 4, "foot." + side, dirty, ref=(0, 0, 1))
    m.tube([(0.165, 0.02, 1.50), (0.23, 0.025, 1.475), (0.295, 0.04, 1.38)], [0.05, 0.085, 0.10], 6, {"upperarm.L": 1.0}, iron, jitter=0.06)
    # sword
    up = mob.bones["weapon"][1]
    flat = Vector((1, 0, 0))
    edge = aim.cross(flat).normalized()
    m.tube([up - aim * 0.09, up + aim * 0.07], [0.016, 0.016], 4, "weapon", LEATHER)
    m.box(up - aim * 0.105, (0.04, 0.04, 0.04), "weapon", RUST)
    m.tube([up + aim * 0.08 - edge * 0.11, up + aim * 0.08 + edge * 0.11], [0.016, 0.02], 4, "weapon", RUST, ref=(1, 0, 0))
    blade = [(0.08, 0.034), (0.30, 0.032), (0.36, 0.022), (0.42, 0.031), (0.70, 0.028), (0.84, 0.003)]
    m.tube([up + aim * a for a, _ in blade], [(0.008, w) for _, w in blade], 4, "weapon", lambda i, k: RUST if (i * 2 + k) % 5 == 0 else mix(IRON, (150, 150, 150), 0.35), ref=(1, 0, 0))
    # rags
    cols = (-0.15, -0.05, 0.05, 0.15)
    m.rag([[(x * f, p[1] + abs(x) * -0.25 * g, p[2] + m.u(-0.01, 0.01)) for x in cols] for p, f, g in zip(cape, (0.85, 1.1, 1.2, 1.1), (1, 1, 0.6, 0.4))],
          ["chest", {"cape_1": 0.5, "cape_2": 0.5}, {"cape_2": 0.5, "cape_3": 0.5}, "cape_3"], lambda i, k: mix(RAG, RAG_DARK, 0.3 * ((i + k) % 3)), ragged=0.2)
    m.rag([[(x, p[1], p[2]) for x in (-0.09, 0.0, 0.085)] for p in loin], ["hips", {"loin_1": 0.5, "loin_2": 0.5}, "loin_2"], lambda i, k: mix(RAG, RAG_DARK, 0.5 * (k % 2)), ragged=0.14)
    m.tube([(0, -0.1, 0.975), (0.14, -0.03, 0.985), (0.13, 0.06, 0.975), (0, 0.095, 0.965), (-0.13, 0.06, 0.975), (-0.14, -0.03, 0.985), (0, -0.1, 0.975)], [0.018] * 7, 3, "hips", LEATHER, ref=(0, 0, 1), ends=False)

    R = mob.base = {**mob.base, "spine": (4, 0, 0), "chest": (5, 0, 0), "neck": (6, 0, 0), "head": (-8, 5, 0), "hips@": (0, 0, -0.02), "ll": (0.02, -0.06, 0, 0, 10, 0), "lr": (-0.02, 0.08, 0, 0, -12, 0)}

    def idle(t):
        u = t / 3.0
        chat = max(0.0, wave(u)) ** 6 * abs(wave(u * 9))
        return mob.add(R, **{"hips@": (0.012 * wave(u), 0, 0.004 * wave(u * 2)), "spine": (0, 1.5 * wave(u), 0), "chest": (1.5 * wave(u * 2), 0, 3 * wave(u)), "head": (2 * wave(u * 2), 5 * wave(u + 0.15), 6 * wave(u)),
                             "jaw": (3 + 14 * chat, 0, 0), "al": (0.008 * wave(u), 0.015 * wave(u + 0.2), 0), "ar": (0, 0.01 * wave(u), 0.006 * wave(u * 2)), "aim": (0, 0, 0.05 * wave(u))})
    mob.clips["idle"] = dict(secs=3.0, loop=True, fn=idle, wind=0.4, note="sways, the jaw chatters")

    def move(t, speed=2.0, T=0.6667):
        u = t / T
        g = lambda ph: gait(u + ph, speed, T, 0.54, 0.12, 45, -0.02)
        c = math.cos(math.tau * u)
        return mob.add(R, **{"hips@": (0.015 * wave(u), 0, -0.035 + 0.018 * wave(u * 2 - 0.1)), "hips": (4, 2 * wave(u), 7 * c), "spine": (4, 0, 0), "chest": (3, -3 * wave(u), -12 * c),
                                  "head": (-8, 4 * wave(u), 5 * c), "jaw": (5 + 4 * wave(u * 2), 0, 0), "al": (0.02, -0.04 + 0.16 * -c, 0.05), "ar": (0, -0.04 + 0.06 * c, 0.06), "aim": (0, 0, 0.35),
                                  "ll": tuple(a - b for a, b in zip(g(0), (0, -0.06, 0, 0, 0, 0))), "lr": tuple(a - b for a, b in zip(g(0.5), (0, 0.08, 0, 0, 0, 0)))})
    mob.clips["move"] = dict(secs=0.6667, loop=True, fn=move, wind=2.0, speed=2.0, note="jerky march")

    up_ = mob.add(R, **{"hips@": (0, 0.06, 0.0), "spine": (-4, 0, -6), "chest": (-10, -4, -20), "neck": (4, 0, 12), "head": (4, 0, 12), "jaw": (12, 0, 0), "ar": (0.02, 0.12, 0.72), "al": (0.06, -0.2, 0.25)})
    up_["aim"] = (0.1, 0.75, 0.65)
    cut = mob.add(R, **{"hips@": (0, -0.14, -0.1), "hips": (6, 0, 8), "spine": (8, 0, 6), "chest": (12, 4, 18), "neck": (-8, 0, -10), "head": (-8, 0, -10), "ar": (0.16, -0.30, 0.22), "al": (0.08, 0.2, 0.1),
                        "ll": (0, 0.12, 0, 30), "lr": (0, -0.34, 0, 0, 8)})
    cut["aim"] = (0.12, -0.95, -0.1)
    low = mob.add(cut, **{"chest": (8, 4, 12), "ar": (0.16, 0.06, -0.14)})
    low["aim"] = (0.3, -0.85, -0.45)
    mob.clips["attack"] = dict(secs=1.1, strike=0.5, note="overhead cut with the sword, reaches about 1.4 m", fn=mob.keyed([
        (0, R), (0.28, up_, "soft"), (0.4, mob.add(up_, chest=(-3, 0, -3)), "lin"), (0.5, cut, "in"), (0.58, low, "out"), (0.72, low, "lin"), (1.1, R, "soft")]))
    flinch = mob.add(R, **{"hips@": (0, 0.1, -0.05), "spine": (-8, 4, 8), "chest": (-14, 6, 12), "neck": (-14, 0, 10), "head": (-16, -14, 16), "jaw": (22, 0, 0), "al": (0.1, -0.12, 0.2), "ar": (-0.08, -0.05, 0.12), "lr": (0, 0.12, 0)})
    mob.clips["hit"] = dict(secs=0.4, note="flinch, the skull is knocked aside", fn=mob.keyed([(0, R), (0.0667, flinch, "out"), (0.1667, mob.add(flinch, head=(6, 6, -6)), "soft"), (0.4, R, "soft")]))
    mob.clips["death"] = dict(secs=1.3, track=collapse(mob, 1.3, 4), note="falls apart into a heap of bones")
    mob.clips["rise"] = dict(secs=1.3, reverse="death", note="the heap puts itself together, for summoning; ends in `idle`")
    return mob


def make_ghoul():
    mob = Mob("ghoul", "Forest ghoul", 0.4)
    biped_rig(mob, [(0, 0.08, 0.84), (0, 0.11, 0.95), (0, 0.06, 1.14), (0, -0.12, 1.30), (0, -0.24, 1.36), (0, -0.44, 1.46)],
              [(0.20, -0.06, 1.27), (0.35, 0.10, 0.96), (0.32, -0.20, 0.66), (0.31, -0.27, 0.50)],
              [(0.11, 0.07, 0.83), (0.20, -0.13, 0.50), (0.17, 0.14, 0.14), (0.19, -0.06, 0.0)])
    mob.bone("jaw", "head", (0, -0.30, 1.33), (0, -0.43, 1.25))
    mob.eyes((0, -0.43, 1.452))
    mane = [(0, 0.06, 1.33), (0, 0.17, 1.12), (0, 0.22, 0.88)]
    mob.chain("mane", "chest", mane, k=50, damp=5, wind=1.6)
    loin = [(0, -0.03, 0.90), (0, -0.09, 0.70), (0, -0.09, 0.50)]
    mob.chain("loin", "hips", loin, k=50, damp=5, wind=1.6)

    skin, dark, pale = (116, 122, 98), (70, 76, 64), (150, 150, 120)
    m = mob.body = Body(31)
    rows = [(0.07, 0.80, 0.10, 0.12, "hips"), (0.09, 0.90, 0.105, 0.125, "hips"), (0.08, 1.01, 0.08, 0.10, "spine"), (0.03, 1.13, 0.115, 0.145, {"spine": 0.4, "chest": 0.6}),
            (-0.05, 1.25, 0.15, 0.185, "chest"), (-0.14, 1.33, 0.11, 0.13, "chest"), (-0.23, 1.36, 0.065, 0.065, "neck"), (-0.30, 1.38, 0.06, 0.06, "head")]
    def torso(i, k):  # side 0 is the back; stripes stand in for ribs
        front = k in (3, 4)
        c = mix(skin, pale, 0.5) if front else skin if k in (2, 5) else dark
        return mix(c, BLACK, 0.35) if i == 3 and k in (1, 2, 5, 6) else c
    m.tube([(0, r[0], r[1]) for r in rows], [(r[2], r[3]) for r in rows], 8, [r[4] for r in rows], torso, jitter=0.05)
    for s in (1, -1):  # ribs press through the skin
        for i, (y, z, w) in enumerate(((-0.02, 1.235, 0.188), (0.01, 1.175, 0.165), (0.04, 1.115, 0.142))):
            m.tube([(s * w * 0.75, y + 0.095, z + 0.03), (s * w, y + 0.0, z), (s * w * 0.55, y - 0.115, z - 0.035)], [0.008, 0.018, 0.008], 3, "chest" if i < 2 else {"chest": 0.5, "spine": 0.5}, pale, ref=(0, 0, 1), ends=False)
    for i, (y, z, b) in enumerate(((0.17, 0.90, "hips"), (0.155, 0.99, "spine"), (0.145, 1.08, "spine"), (0.12, 1.18, "chest"), (0.06, 1.28, "chest"), (-0.01, 1.36, "chest"))):
        m.spike((0, y - 0.02, z), (0, y + 0.065, z + 0.045), 0.028, 4, b, pale if i % 2 else dark)
    # roots and moss have grown into it
    for pts, r in (([(0.10, 0.04, 1.30), (0.17, 0.16, 1.50), (0.12, 0.20, 1.68), (0.20, 0.27, 1.82)], 0.034), ([(0.14, 0.14, 1.46), (0.27, 0.16, 1.58), (0.30, 0.22, 1.70)], 0.02),
                   ([(-0.08, 0.05, 1.31), (-0.15, 0.19, 1.45), (-0.26, 0.22, 1.60)], 0.03), ([(-0.14, 0.18, 1.43), (-0.10, 0.28, 1.56), (-0.14, 0.31, 1.68)], 0.018)):
        m.tube(pts, [r * (1 - 0.9 * i / (len(pts) - 1)) for i in range(len(pts))], 4, "chest", lambda i, k: WOOD_DARK if (i + k) % 2 else WOOD, jitter=0.1, ends=False)
    m.blob((0.12, 0.02, 1.335), (0.12, 0.11, 0.05), 6, "chest", MOSS)
    m.blob((-0.13, 0.0, 1.33), (0.11, 0.10, 0.045), 6, "chest", MOSS_LIGHT)
    cols = (-0.15, -0.05, 0.05, 0.15)
    m.rag([[(x * f, p[1], p[2]) for x in cols] for p, f in zip(mane, (1, 1.1, 0.9))], ["chest", {"mane_1": 0.5, "mane_2": 0.5}, "mane_2"], lambda i, k: (MOSS, WOOD_DARK, MOSS)[k] if i else mix(MOSS, BLACK, 0.2), ragged=0.22)
    m.rag([[(x, p[1], p[2]) for x in (-0.11, 0.0, 0.11)] for p in loin], ["hips", {"loin_1": 0.5, "loin_2": 0.5}, "loin_2"], lambda i, k: mix(RAG_DARK, WOOD_DARK, 0.5 * k), ragged=0.16)
    # head: long skull, mouth too wide, eyes deep in the sockets
    rows = [(-0.21, 1.42, 0.07, 0.065), (-0.27, 1.45, 0.10, 0.09), (-0.36, 1.45, 0.095, 0.085), (-0.44, 1.40, 0.06, 0.06), (-0.475, 1.375, 0.035, 0.045)]
    m.tube([(0, r[0], r[1]) for r in rows], [(r[2], r[3]) for r in rows], 6, "head", lambda i, k: dark if i == 0 else mix(skin, pale, 0.55 if i > 1 else 0.15), ref=(0, 0, 1), jitter=0.04)
    m.tube([(0, -0.29, 1.335), (0, -0.39, 1.295), (0, -0.465, 1.285)], [(0.03, 0.07), (0.024, 0.062), (0.014, 0.04)], 5, "jaw", mix(skin, dark, 0.3), ref=(0, 0, 1))
    m.box((0, -0.385, 1.335), (0.09, 0.14, 0.04), "head", (64, 22, 28))
    for s in (1, -1):
        m.box((s * 0.05, -0.418, 1.455), (0.044, 0.05, 0.036), "head", BLACK, rot=(24, s * 14, s * 30))
        m.box((s * 0.054, -0.437, 1.452), (0.018, 0.022, 0.018), "eyes", PALE, rot=(24, 45, s * 30), glow=True)
        m.spike((s * 0.07, -0.29, 1.46), (s * 0.20, -0.19, 1.53), (0.04, 0.02), 4, "head", skin)
        for i, (x, y) in enumerate(((0.014, -0.468), (0.038, -0.452), (0.054, -0.41), (0.06, -0.365))):
            m.spike((s * x, y, 1.35), (s * x, y - 0.004, 1.298 - 0.008 * (i % 2)), 0.010, 3, "head", BONE)
        for x, y in ((0.026, -0.452), (0.05, -0.395)):
            m.spike((s * x, y, 1.295), (s * x, y - 0.004, 1.345), 0.010, 3, "jaw", BONE)
    for side, s in SIDES:
        (p0, p1, p2, p3), (a, b, c) = mob.limbs["a" + side.lower()]["pts"], mob.limbs["a" + side.lower()]["names"]
        m.tube([p0 + Vector((-s * 0.07, 0, 0.02)), p0, p0.lerp(p1, 0.5), p1, p1.lerp(p2, 0.35), p2], [0.07, 0.078, 0.046, 0.046, 0.05, 0.032], 5,
               [{"chest": 0.7, a: 0.3}, {"chest": 0.3, a: 0.7}, a, {a: 0.5, b: 0.5}, b, {b: 0.6, c: 0.4}], lambda i, k: skin if i < 3 else mix(skin, dark, 0.5), jitter=0.06)
        m.spike(p1 + Vector((0, 0.01, 0)), p1 + Vector((s * 0.03, 0.10, 0.05)), 0.028, 3, {a: 0.5, b: 0.5}, pale)
        d = (p3 - p2).normalized()
        m.tube([p2, p2 + d * 0.06, p2 + d * 0.12], [0.032, (0.03, 0.058), (0.022, 0.05)], 5, c, dark)
        for x, bend in ((-0.045, -0.015), (-0.012, 0.0), (0.024, 0.01), (s * -0.055, s * -0.05)):
            q = p2 + d * (0.10 if abs(bend) < 0.04 else 0.05) + Vector((x, 0, 0))
            e = q + d * 0.085 + Vector((bend, -0.015, 0))
            m.tube([q, e], [0.015, 0.013], 3, c, dark, ends=False)
            m.spike(e - d * 0.01, e + d * 0.085 + Vector((0, 0.035, 0)), 0.015, 3, c, BLACK)
        (p0, p1, p2, p3), (a, b, c) = mob.limbs["l" + side.lower()]["pts"], mob.limbs["l" + side.lower()]["names"]
        m.tube([p0 + Vector((-s * 0.02, 0, 0.05)), p0.lerp(p1, 0.5), p1, p1.lerp(p2, 0.4), p2], [0.09, 0.072, 0.052, 0.05, 0.034], 5,
               [{"hips": 0.6, a: 0.4}, a, {a: 0.5, b: 0.5}, b, {b: 0.5, c: 0.5}], lambda i, k: skin if i < 2 else mix(skin, dark, 0.6), jitter=0.06)
        m.tube([p2 + Vector((0, 0.03, -0.02)), p2.lerp(p3, 0.5) + Vector((0, 0, 0.015)), p3 + Vector((0, -0.02, 0.03))], [0.034, (0.034, 0.04), (0.028, 0.06)], 5, [{b: 0.4, c: 0.6}, c, c], dark, ref=(0, 0, 1))
        for x in (-0.04, 0.0, 0.04):
            m.spike(p3 + Vector((x, -0.02, 0.03)), p3 + Vector((x * 1.4, -0.12, 0.006)), 0.018, 3, c, BLACK)

    R = mob.base = {**mob.base, "hips@": (0, 0, -0.03), "ll": (0.03, -0.1, 0, 0, 10, 0), "lr": (-0.03, 0.1, 0, 0, -14, 0)}

    def idle(t):
        u = t / 2.6667
        twitch = max(0.0, wave(u + 0.1)) ** 12
        return mob.add(R, **{"hips@": (0.015 * wave(u), 0, 0.01 * wave(u * 2)), "spine": (2 * wave(u * 2), 2 * wave(u), 0), "chest": (2.5 * wave(u * 2 + 0.05), 0, 4 * wave(u)), "head": (-2 * wave(u * 2), 6 * wave(u) + 22 * twitch, 10 * wave(u + 0.2)),
                             "jaw": (6 + 5 * wave(u * 2), 0, 0), "al": (0.01 * wave(u), 0.03 * wave(u + 0.3), 0.02 * wave(u * 2)), "ar": (0, 0.03 * wave(u + 0.8), 0.02 * wave(u * 2 + 0.2))})
    mob.clips["idle"] = dict(secs=2.6667, loop=True, fn=idle, wind=0.4, note="heavy breath, the head twitches")

    def move(t, speed=4.0, T=0.5333):
        u = t / T
        sub = lambda g, d: (g[0], g[1] + d, *g[2:])
        g = lambda ph: gait(u + ph, speed, T, 0.34, 0.18, 70, -0.02)
        c = math.cos(math.tau * u)
        return mob.add(R, **{"hips@": (0, 0, -0.05 + 0.035 * wave(u * 2 - 0.02)), "hips": (14, 4 * wave(u), 10 * c), "spine": (8, 0, -5 * c), "chest": (4, -4 * wave(u), -14 * c), "neck": (-12, 0, 5 * c), "head": (-14, 0, 5 * c),
                             "jaw": (14, 0, 0), "al": (0.04, -0.12 - 0.30 * c, 0.16 - 0.12 * c), "ar": (-0.04, -0.12 + 0.30 * c, 0.16 + 0.12 * c), "ll": sub(g(0), 0.1), "lr": sub(g(0.5), -0.1)})
    mob.clips["move"] = dict(secs=0.5333, loop=True, fn=move, wind=4.0, speed=4.0, note="hunched, loping run")

    rear = mob.add(R, **{"hips@": (0, 0.08, 0.02), "hips": (-8, 0, 0), "spine": (-12, 0, 0), "chest": (-16, 0, 0), "neck": (6, 0, 0), "head": (8, 0, 0), "jaw": (30, 0, 0), "al": (0.16, 0.02, 0.85), "ar": (-0.16, 0.02, 0.85)})
    rake = mob.add(R, **{"hips@": (0, -0.22, -0.12), "hips": (14, 0, 0), "spine": (12, 0, 0), "chest": (14, 0, 0), "neck": (-20, 0, 0), "head": (-18, 0, 0), "jaw": (34, 0, 0), "al": (-0.12, -0.42, 0.42), "ar": (0.12, -0.42, 0.42),
                         "ll": (0, -0.28, 0), "lr": (0, 0, 0, 35)})
    rip = mob.add(rake, **{"chest": (8, 0, 0), "al": (-0.12, 0.28, -0.40), "ar": (0.12, 0.28, -0.40)})
    mob.clips["attack"] = dict(secs=1.0, strike=0.4333, note="rears up and rakes with both claws, reaches about 1.2 m", fn=mob.keyed([
        (0, R), (0.24, rear, "soft"), (0.34, mob.add(rear, chest=(-3, 0, 0)), "lin"), (0.4333, rake, "in"), (0.52, rip, "out"), (0.64, rip, "lin"), (1.0, R, "soft")]))
    flinch = mob.add(R, **{"hips@": (0.02, 0.12, -0.05), "spine": (-10, 6, 8), "chest": (-18, 6, 16), "neck": (-10, 0, 12), "head": (-10, -18, 18), "jaw": (30, 0, 0), "al": (0.06, -0.12, 0.35), "ar": (-0.12, 0.05, 0.2), "lr": (0, 0.1, 0)})
    mob.clips["hit"] = dict(secs=0.4, note="flinch", fn=mob.keyed([(0, R), (0.0667, flinch, "out"), (0.1667, mob.add(flinch, chest=(4, 0, -4)), "soft"), (0.4, R, "soft")]))
    mob.clips["death"] = dict(biped_fall(mob, 0.84, 0.07, 0.36, 1.6), note="sinks to its knees and falls on its face")
    under = mob.add(R, **{"hips@": (0, 0.05, -2.0), "spine": (-8, 0, 0), "chest": (-8, 0, 0), "neck": (-6, 0, 0), "al": (-0.1, -0.1, 1.2), "ar": (0.1, -0.1, 1.2), "ll": (0, 0, 0, 30, 0, 1), "lr": (0, 0, 0, 30, 0, 1)})
    claw = mob.add(under, **{"hips@": (0, 0, 0.55)})
    grab = mob.add(claw, **{"hips@": (0, 0, 0.15), "al": (0.05, -0.2, -0.75, 0, 0, -1), "ar": (-0.05, -0.2, -0.75, 0, 0, -1)})
    grab["al"], grab["ar"] = (0.05, -0.25, -0.55, 0, 0, 0), (-0.05, -0.25, -0.55, 0, 0, 0)
    heave = mob.add(R, **{"hips@": (0, 0.12, -0.55), "hips": (20, 0, 0), "spine": (14, 0, 0), "chest": (10, 0, 0), "neck": (-20, 0, 0), "head": (-20, 0, 0), "jaw": (30, 0, 0)})
    heave["al"], heave["ar"] = grab["al"], grab["ar"]
    heave["ll"], heave["lr"] = (0.03, 0.0, 0.0, 40, 10, 0.2), (-0.03, 0.2, 0.0, 60, -14, 0.2)
    mob.clips["rise"] = dict(secs=1.8, note="claws its way out of the ground; starts fully below it and ends in `idle`", fn=mob.keyed([
        (0, under), (0.35, claw, "out"), (0.5, claw, "lin"), (0.7, grab, "soft"), (0.8, grab, "lin"), (1.2, heave, "soft"), (1.35, mob.add(heave, head=(-8, 0, 0)), "soft"), (1.8, R, "soft")]))
    return mob


def make_troll():
    mob = Mob("troll", "Moss troll (elite)", 0.95, weapon_r=0.3, hand_r=0.25)
    biped_rig(mob, [(0, 0.10, 1.30), (0, 0.14, 1.52), (0, 0.10, 1.85), (0, -0.22, 2.30), (0, -0.42, 2.34), (0, -0.78, 2.52)],
              [(0.60, -0.02, 2.24), (0.90, 0.12, 1.66), (0.84, -0.18, 1.10), (0.82, -0.30, 0.82)],
              [(0.29, 0.10, 1.26), (0.40, -0.10, 0.72), (0.38, 0.10, 0.22), (0.42, -0.16, 0.0)])
    mob.bone("jaw", "head", (0, -0.50, 2.22), (0, -0.78, 2.12))
    mob.eyes((0, -0.79, 2.468))
    wrist, tipv = mob.limbs["ar"]["pts"][2:]
    grip = wrist + (tipv - wrist) * 0.62
    aim = Vector((-0.10, -0.80, -0.36)).normalized()
    mob.bone("weapon", "hand.R", grip, grip + aim * 1.4)
    mob.weapon = "weapon"
    mob.base["aim"] = tuple(aim)
    beard = [(0, -0.72, 2.12), (0, -0.74, 1.92), (0, -0.72, 1.68)]
    mob.chain("beard", "jaw", beard, k=70, damp=6, wind=1.2)
    cloak = [(0, 0.46, 2.22), (0, 0.60, 1.82), (0, 0.60, 1.38)]
    mob.chain("cloak", "chest", cloak, k=45, damp=6, wind=1.0)
    loin = [(0, -0.28, 1.36), (0, -0.36, 1.06), (0, -0.34, 0.74)]
    mob.chain("loin", "hips", loin, k=45, damp=6, wind=1.0)
    mob.reach = 0.55

    hide, dark, pale = (104, 96, 82), (66, 62, 58), (136, 124, 100)
    m = mob.body = Body(43)
    rows = [(0.10, 1.16, 0.24, 0.30, "hips"), (0.11, 1.36, 0.33, 0.42, "hips"), (0.06, 1.62, 0.43, 0.50, {"hips": 0.3, "spine": 0.7}), (0.05, 1.88, 0.42, 0.52, {"spine": 0.5, "chest": 0.5}),
            (0.05, 2.16, 0.42, 0.62, "chest"), (0.04, 2.42, 0.36, 0.54, "chest"), (0.05, 2.62, 0.18, 0.28, "chest")]
    def torso(i, k):  # side 0 is the back
        c = pale if k in (4, 5) and 0 < i < 4 else hide if k in (3, 4, 5, 6) else dark
        return (MOSS, MOSS_LIGHT, mix(MOSS, dark, 0.4))[(i * 3 + k) % 3] if i >= 4 or (i == 3 and k in (0, 1, 8, 9)) else c
    m.tube([(0, r[0], r[1]) for r in rows], [(r[2], r[3]) for r in rows], 10, [r[4] for r in rows], torso, jitter=0.06)
    # shoulders like mossy boulders
    for side, s in SIDES:
        w = {"chest": 0.5, "upperarm." + side: 0.5}
        m.blob((s * 0.60, 0.0, 2.36), (0.27, 0.30, 0.20), 7, w, lambda i, k: MOSS_LIGHT if i == 2 else MOSS if i == 1 else dark, jitter=0.12)
        for k in range(5):
            a = math.radians(20 + 36 * k)
            p = Vector((s * (0.60 + 0.23 * math.sin(a)), -0.25 * math.cos(a), 2.31))
            m.spike(p, p + Vector((s * 0.05 * math.sin(a), -0.03 * math.cos(a), -m.u(0.2, 0.38))), (0.07, 0.07), 3, w, MOSS if k % 2 else MOSS_LIGHT)
    # what grows on a troll that sat still for a century: a young fir, fungi, glowing caps
    base = Vector((0.12, 0.22, 2.5))
    m.tube([base, base + Vector((0.04, 0.10, 0.75))], [0.04, 0.012], 4, "chest", WOOD_DARK, ends=False)
    for z, r, h in ((0.16, 0.24, 0.28), (0.34, 0.185, 0.26), (0.52, 0.13, 0.28)):
        c = base + Vector((0.04 * z / 0.75, 0.10 * z / 0.75, z))
        ring = [m.vert(c + Vector((math.cos(math.tau * k / 7) * r * m.u(0.85, 1.15), math.sin(math.tau * k / 7) * r * m.u(0.85, 1.15), -0.05)), "chest") for k in range(7)]
        m.cap(ring, c + Vector((0.01, 0.02, h)), "chest", lambda i, k: (44, 66, 46) if k % 2 else (56, 80, 50))
        m.cap(ring, c, "chest", (30, 42, 34), flip=True)
    for x, y, z, r in ((-0.22, 0.28, 2.56, 0.085), (-0.34, 0.20, 2.50, 0.06), (-0.14, 0.40, 2.44, 0.055), (0.50, 0.16, 2.55, 0.07), (-0.60, 0.1, 2.54, 0.065)):
        p = Vector((x, y, z))
        b = "chest" if abs(x) < 0.45 else {"chest": 0.5, "upperarm." + ("L" if x > 0 else "R"): 0.5}
        m.tube([p - Vector((0, 0, 0.06)), p + Vector((0, 0.01, 0.09))], [r * 0.3, r * 0.26], 4, b, BONE, ends=False)
        ring = [m.vert(p + Vector((math.cos(math.tau * k / 6) * r, math.sin(math.tau * k / 6) * r, 0.08)), b) for k in range(6)]
        m.cap(ring, p + Vector((0, 0.01, 0.08 + r * 0.9)), b, mix(GLOW, (40, 120, 80), 0.25), glow=True)
        m.cap(ring, p + Vector((0, 0, 0.085)), b, mix(GLOW, BLACK, 0.5), flip=True, glow=True)
    cols = (-0.42, -0.21, 0.0, 0.21, 0.42)
    m.rag([[(x * f, p[1] - abs(x) * 0.3, p[2]) for x in cols] for p, f in zip(cloak, (1.0, 1.05, 0.9))], ["chest", {"cloak_1": 0.5, "cloak_2": 0.5}, "cloak_2"],
          lambda i, k: (MOSS, MOSS_LIGHT, mix(MOSS, WOOD_DARK, 0.5))[(i * 2 + k) % 3], ragged=0.45)
    m.rag([[(x, p[1], p[2]) for x in (-0.24, -0.08, 0.08, 0.24)] for p in loin], ["hips", {"loin_1": 0.5, "loin_2": 0.5}, "loin_2"], lambda i, k: mix(LEATHER, RAG_DARK, 0.4 * (k % 2)), ragged=0.22)
    m.tube([(0, -0.27, 1.38), (0.30, -0.14, 1.38), (0.42, 0.12, 1.38), (0.26, 0.40, 1.38), (0, 0.46, 1.38), (-0.26, 0.40, 1.38), (-0.42, 0.12, 1.38), (-0.30, -0.14, 1.38), (0, -0.27, 1.38)], [0.04] * 9, 4, "hips", WOOD, ref=(0, 0, 1), ends=False)
    m.blob((0.22, -0.28, 1.28), (0.075, 0.08, 0.085), 6, "hips", BONE)  # a skull on the belt
    for x in (0.19, 0.25):
        m.box((x, -0.36, 1.29), (0.035, 0.02, 0.035), "hips", BLACK)
    # head, set low between the shoulders
    rows = [(-0.28, 2.40, 0.20, 0.20), (-0.44, 2.45, 0.235, 0.235), (-0.62, 2.43, 0.215, 0.22), (-0.76, 2.36, 0.14, 0.17)]
    m.tube([(0, r[0], r[1]) for r in rows], [(r[2], r[3]) for r in rows], 8, ["neck", "head", "head", "head"], lambda i, k: MOSS if k in (0, 7) and i < 2 else hide if i else dark, ref=(0, 0, 1), jitter=0.05)
    m.tube([(0, -0.46, 2.22), (0, -0.66, 2.16), (0, -0.80, 2.17)], [(0.09, 0.18), (0.085, 0.175), (0.05, 0.12)], 6, "jaw", mix(hide, pale, 0.4), ref=(0, 0, 1))
    m.box((0, -0.66, 2.245), (0.25, 0.22, 0.05), "head", (58, 26, 28))
    m.tube([(0, -0.74, 2.50), (0, -0.87, 2.42), (0, -0.90, 2.33)], [0.05, (0.085, 0.085), (0.05, 0.07)], 6, "head", mix(hide, (150, 90, 74), 0.45), ref=(0, 1, 0), jitter=0.05)
    m.box((0, -0.735, 2.535), (0.36, 0.09, 0.075), "head", dark, rot=(14, 0, 0), taper=0.85)
    for s in (1, -1):
        m.box((s * 0.095, -0.762, 2.468), (0.075, 0.05, 0.045), "head", BLACK, rot=(8, 0, s * 12))
        m.box((s * 0.095, -0.79, 2.468), (0.034, 0.02, 0.034), "eyes", AMBER, rot=(0, 45, s * 10), glow=True)
        m.tube([(s * 0.10, -0.74, 2.17), (s * 0.135, -0.80, 2.27), (s * 0.125, -0.78, 2.38)], [0.032, 0.028, 0.003], 4, "jaw", BONE, ends=False)
        m.spike((s * 0.19, -0.48, 2.46), (s * 0.46, -0.34, 2.54), (0.09, 0.035), 4, "head", hide)
    for x in (-0.05, 0.0, 0.05):
        m.spike((x, -0.775, 2.20), (x, -0.785, 2.255), 0.018, 3, "jaw", BONE)
    for x, ln, r in ((-0.11, 0.7, 0.05), (0.0, 1.0, 0.065), (0.11, 0.8, 0.05)):
        pts = [Vector((x, p[1] + 0.02 * (x == 0), p[2])) for p in beard]
        end = pts[0].lerp(pts[2], ln)
        m.tube([end, pts[1], pts[0] + Vector((0, 0.04, 0.03))], [0.006, r, r * 1.1], 4, ["beard_2", {"beard_1": 0.5, "beard_2": 0.5}, "jaw"], MOSS_LIGHT if x else MOSS, jitter=0.1)
    # arms and legs
    for side, s in SIDES:
        (p0, p1, p2, p3), (a, b, c) = mob.limbs["a" + side.lower()]["pts"], mob.limbs["a" + side.lower()]["names"]
        m.tube([p0 + Vector((-s * 0.12, 0, 0.0)), p0.lerp(p1, 0.35), p1, p1.lerp(p2, 0.4), p2], [0.22, 0.20, 0.155, 0.205, 0.13], 7,
               [{"chest": 0.5, a: 0.5}, a, {a: 0.5, b: 0.5}, b, {b: 0.6, c: 0.4}], lambda i, k: MOSS if i == 2 and k in (0, 1) else hide if (i + k) % 3 else mix(hide, dark, 0.5), jitter=0.07)
        m.spike(p1 + Vector((0, 0.06, 0)), p1 + Vector((s * 0.05, 0.28, 0.08)), 0.08, 4, {a: 0.5, b: 0.5}, dark)
        d = (p3 - p2).normalized()
        m.tube([p2, p2 + d * 0.12, p2 + d * 0.27], [0.125, (0.14, 0.17), (0.12, 0.15)], 6, c, mix(hide, dark, 0.4), jitter=0.05)
        for x in (-0.10, 0.0, 0.10):
            q = p2 + d * 0.24 + Vector((x, -0.04, 0))
            curl = Vector((0, 0.16, 0.0)) if s < 0 else Vector((0, 0.04, -0.06))
            m.tube([q, q + d * 0.14, q + d * 0.17 + curl], [0.055, 0.052, 0.03], 4, c, dark)
        m.tube([p2 + d * 0.1 + Vector((-s * 0.14, -0.03, 0)), p2 + d * 0.24 + Vector((-s * 0.20, -0.11, 0))], [0.055, 0.035], 4, c, dark)
        (p0, p1, p2, p3), (a, b, c) = mob.limbs["l" + side.lower()]["pts"], mob.limbs["l" + side.lower()]["names"]
        m.tube([p0 + Vector((-s * 0.04, 0, 0.08)), p0.lerp(p1, 0.45), p1, p1.lerp(p2, 0.45), p2], [0.25, 0.225, 0.165, 0.175, 0.14], 7,
               [{"hips": 0.6, a: 0.4}, a, {a: 0.5, b: 0.5}, b, {b: 0.5, c: 0.5}], lambda i, k: hide if (i + k) % 3 else mix(hide, dark, 0.5), jitter=0.07)
        m.tube([p2 + Vector((0, 0.12, -0.10)), p2 + Vector((0, -0.04, -0.06)), p3 + Vector((0, -0.10, 0.08))], [(0.10, 0.12), (0.15, 0.16), (0.075, 0.19)], 6, [{b: 0.3, c: 0.7}, c, c], dark, ref=(0, 0, 1))
        for x in (-0.12, 0.0, 0.12):
            m.box(p3 + Vector((x, -0.15, 0.045)), (0.10, 0.14, 0.09), c, mix(dark, BLACK, 0.3), taper=0.75)
    # club: a torn-out young oak with a stone wedged into it
    up = mob.bones["weapon"][1]
    side_v = aim.cross(Vector((1, 0, 0))).normalized()
    m.tube([up - aim * 0.32, up + aim * 0.25, up + aim * 0.8, up + aim * 1.2, up + aim * 1.45], [0.06, 0.075, 0.135, 0.215, 0.17], 7, "weapon", lambda i, k: MOSS if i == 2 and k < 2 else WOOD if (i + k) % 2 else WOOD_DARK, ref=(1, 0, 0), jitter=0.1)
    for f, v in ((1.0, (0.28, 0.0)), (1.15, (-0.2, 0.22)), (1.28, (0.08, -0.28)), (0.72, (-0.22, -0.08))):
        q = up + aim * f
        m.spike(q, q + (Vector((v[0], 0, 0)) + side_v * v[1]) * 1.35 + aim * 0.1, 0.07, 4, "weapon", WOOD_DARK)
    m.blob(up + aim * 1.3 + Vector((0.10, 0, 0.09)), (0.18, 0.16, 0.16), 6, "weapon", (112, 110, 108), jitter=0.15)

    R = mob.base = {**mob.base, "hips@": (0, 0, -0.05), "ll": (0.04, -0.12, 0, 0, 10, 0), "lr": (-0.04, 0.14, 0, 0, -14, 0)}

    def idle(t):
        u = t / 4.0
        return mob.add(R, **{"hips@": (0.03 * wave(u), 0, 0.015 * wave(u * 2)), "hips": (0, 1.2 * wave(u), 0), "spine": (1.5 * wave(u * 2), 0, 0), "chest": (2.2 * wave(u * 2 + 0.08), 0, 3 * wave(u)), "neck": (-1.5 * wave(u * 2), 0, 6 * wave(u + 0.1)),
                             "head": (0, 3 * wave(u), 7 * wave(u + 0.15)), "jaw": (3 + 3 * wave(u * 2), 0, 0), "al": (0.02 * wave(u), 0.03 * wave(u + 0.2), 0.03 * wave(u * 2)), "ar": (0, 0.02 * wave(u), 0.025 * wave(u * 2))})
    mob.clips["idle"] = dict(secs=4.0, loop=True, fn=idle, wind=0.3, note="slow, deep breath")

    def move(t, speed=1.8, T=1.2):
        u = t / T
        sub = lambda g, d: (g[0], g[1] + d, *g[2:])
        g = lambda ph: gait(u + ph, speed, T, 0.58, 0.22, 35, -0.04)
        c = math.cos(math.tau * u)
        return mob.add(R, **{"hips@": (0.07 * wave(u), 0, -0.09 + 0.045 * wave(u * 2 - 0.1)), "hips": (5, 4 * wave(u), 8 * c), "spine": (4, -2 * wave(u), 0), "chest": (4, -4 * wave(u), -13 * c), "neck": (-6, 0, 4 * c), "head": (-4, 3 * wave(u), 4 * c),
                             "al": (0.02, -0.05 - 0.34 * c, 0.06 + 0.04 * wave(u)), "ar": (-0.04, -0.05 + 0.20 * c, 0.16), "aim": (0, 0, 0.12 + 0.1 * c), "ll": sub(g(0), 0.12), "lr": sub(g(0.5), -0.14)})
    mob.clips["move"] = dict(secs=1.2, loop=True, fn=move, wind=1.8, speed=1.8, note="heavy stomp; the left foot lands at frame 0, the right one at 36")

    wind_ = mob.add(R, **{"hips@": (-0.08, 0.06, -0.06), "hips": (0, -3, -16), "spine": (0, 0, -16), "chest": (-4, -6, -30), "neck": (0, 0, 24), "head": (0, 0, 22), "jaw": (8, 0, 0), "ar": (-0.25, 0.42, 0.72), "al": (0.0, -0.5, 0.5)})
    wind_["aim"] = (-0.75, 0.6, 0.35)
    sweep = mob.add(R, **{"hips@": (0.02, -0.18, -0.14), "hips": (6, 0, 10), "spine": (6, 0, 12), "chest": (10, 0, 16), "neck": (-6, 0, -14), "head": (-4, 0, -14), "jaw": (22, 0, 0), "ar": (0.30, -0.70, 0.45), "al": (0.12, 0.35, 0.3),
                          "lr": (0, -0.35, 0, 0, 10), "ll": (0, 0.12, 0, 20)})
    sweep["aim"] = (-0.12, -1.0, -0.12)
    through = mob.add(sweep, **{"hips": (0, 2, 10), "spine": (0, 0, 10), "chest": (0, 4, 20), "ar": (0.45, 0.2, 0.05)})
    through["aim"] = (0.85, -0.55, -0.05)
    mob.clips["attack"] = dict(secs=1.6, strike=0.7667, note="wide sweep from its right to its left, reaches about 2.8 m", fn=mob.keyed([
        (0, R), (0.45, wind_, "soft"), (0.62, mob.add(wind_, chest=(0, 0, -5)), "lin"), (0.7667, sweep, "in"), (0.88, through, "out"), (1.05, mob.add(through, chest=(0, 0, 3)), "lin"), (1.6, R, "soft")]))
    high = mob.add(R, **{"hips@": (0, 0.14, 0.02), "hips": (-6, 0, 0), "spine": (-12, 0, 0), "chest": (-18, 0, 0), "neck": (10, 0, 0), "head": (10, 0, 0), "jaw": (26, 0, 0), "ar": (0.34, -0.05, 1.75), "al": (-0.30, -0.1, 1.65)})
    high["aim"] = (0.08, 0.75, 0.65)
    smash = mob.add(R, **{"hips@": (0, -0.16, -0.34), "hips": (16, 0, 0), "spine": (18, 0, 0), "chest": (20, 0, 0), "neck": (-22, 0, 0), "head": (-16, 0, 0), "jaw": (14, 0, 0), "ar": (0.50, -0.62, 0.25), "al": (-0.45, -0.62, 0.25),
                          "ll": (0.04, -0.3, 0), "lr": (-0.04, -0.06, 0, 15)})
    smash["aim"] = (0.1, -0.95, 0.12)
    mob.clips["slam"] = dict(secs=2.0, strike=0.9, note="two-handed blow on the ground 2 to 2.5 m ahead, for a shockwave", fn=mob.keyed([
        (0, R), (0.55, high, "soft"), (0.75, mob.add(high, chest=(-4, 0, 0)), "lin"), (0.9, smash, "in"), (0.97, mob.add(smash, **{"hips@": (0, 0, 0.05), "chest": (-3, 0, 0)}), "out"), (1.07, smash, "in"), (1.35, smash, "lin"), (2.0, R, "soft")]))
    flinch = mob.add(R, **{"hips@": (0.02, 0.1, -0.05), "spine": (-4, 3, 5), "chest": (-8, 4, 10), "neck": (-8, 0, 10), "head": (-8, -10, 12), "jaw": (20, 0, 0), "al": (0.08, -0.12, 0.2), "ar": (-0.05, 0.05, 0.1)})
    mob.clips["hit"] = dict(secs=0.5, note="small flinch, it barely cares", fn=mob.keyed([(0, R), (0.1, flinch, "out"), (0.2, mob.add(flinch, chest=(2, 0, -3)), "soft"), (0.5, R, "soft")]))
    mob.clips["death"] = dict(biped_fall(mob, 1.30, 0.26, 0.56, 2.6), note="knees at frame 50, hits the ground at frame 106, good for a camera shake")
    return mob


# ------------------------------------------------------------------ the wisp

def make_stillwalker():
    """A dead tree that has learned to stand like a man. Upright and thin, arms to the knees, a crown of branches."""
    mob = Mob("stillwalker", "Stillwalker", 0.5)
    biped_rig(mob, [(0, 0.03, 1.44), (0, 0.05, 1.64), (0, 0.04, 1.92), (0, -0.04, 2.20), (0, -0.09, 2.30), (0, -0.16, 2.58)],
              [(0.23, 0.0, 2.10), (0.38, 0.12, 1.52), (0.32, -0.06, 0.98), (0.31, -0.12, 0.74)],
              [(0.12, 0.03, 1.42), (0.19, -0.11, 0.78), (0.15, 0.08, 0.12), (0.17, -0.12, 0.0)])
    mob.bone("jaw", "head", (0, -0.12, 2.32), (0, -0.23, 2.22))
    mob.eyes((0, -0.245, 2.44))
    moss = [(0, 0.12, 2.10), (0, 0.17, 1.80), (0, 0.17, 1.46)]
    mob.chain("mane", "chest", moss, k=45, damp=5, wind=1.6)

    bark, deep, grey, pith = (74, 60, 46), (38, 31, 27), (112, 102, 88), (150, 128, 92)
    m = mob.body = Body(64)
    grain = lambda i, k: deep if (i * 2 + k) % 5 == 0 else grey if (i + k * 3) % 7 == 0 else bark
    # the trunk: narrow, twisted, hollow where a belly would be
    rows = [(0.03, 1.36, 0.10, 0.13, "hips"), (0.04, 1.48, 0.10, 0.14, "hips"), (0.07, 1.62, 0.065, 0.085, "spine"), (0.07, 1.76, 0.07, 0.09, "spine"),
            (0.04, 1.90, 0.11, 0.15, {"spine": 0.4, "chest": 0.6}), (0.01, 2.05, 0.13, 0.20, "chest"), (-0.01, 2.16, 0.10, 0.17, "chest"), (-0.05, 2.24, 0.06, 0.07, "neck"), (-0.09, 2.32, 0.055, 0.06, "head")]
    m.tube([(0.015 * math.sin(k * 1.7), r[0], r[1]) for k, r in enumerate(rows)], [(r[2], r[3]) for r in rows], 8, [r[4] for r in rows], grain, jitter=0.10)
    for s in (1, -1):  # broken ribs of bark around the hollow
        for i, (y, z, w) in enumerate(((0.0, 2.02, 0.21), (0.01, 1.92, 0.19), (0.03, 1.82, 0.155))):
            m.tube([(s * w * 0.7, y + 0.10, z + 0.05), (s * w, y, z), (s * w * 0.5, y - 0.15, z - 0.05)], [0.012, 0.024, 0.008], 4, "chest" if i < 2 else {"chest": 0.5, "spine": 0.5}, grey if i == 1 else bark, ref=(0, 0, 1), ends=False)
    m.box((0, -0.06, 1.86), (0.13, 0.08, 0.22), {"chest": 0.6, "spine": 0.4}, BLACK)
    m.rag([[(x * f, p[1], p[2]) for x in (-0.18, -0.06, 0.06, 0.18)] for p, f in zip(moss, (1, 1.0, 0.7))], ["chest", {"mane_1": 0.5, "mane_2": 0.5}, "mane_2"], lambda i, k: MOSS if (i + k) % 2 else mix(MOSS, BLACK, 0.35), ragged=0.30)
    m.blob((0.17, 0.01, 2.17), (0.10, 0.10, 0.05), 6, "chest", MOSS)
    m.blob((-0.16, 0.02, 2.16), (0.12, 0.10, 0.045), 6, "chest", mix(MOSS, BLACK, 0.25))
    # the face: a long knot of wood, a split for a mouth, two holes
    rows = [(-0.06, 2.62, 0.05, 0.045), (-0.10, 2.56, 0.085, 0.08), (-0.14, 2.46, 0.10, 0.092), (-0.15, 2.36, 0.085, 0.07), (-0.15, 2.29, 0.05, 0.045)]
    m.tube([(0, r[0], r[1]) for r in rows], [(r[2], r[3]) for r in rows], 7, "head", lambda i, k: grey if (i + k) % 3 == 0 else bark, jitter=0.07)
    m.tube([(0, -0.13, 2.32), (0, -0.20, 2.27), (0, -0.215, 2.20)], [(0.04, 0.05), (0.035, 0.045), (0.015, 0.02)], 5, "jaw", deep, ref=(0, 1, 0))
    m.box((0, -0.215, 2.33), (0.075, 0.04, 0.05), "head", BLACK)
    for s in (1, -1):
        m.box((s * 0.045, -0.225, 2.445), (0.045, 0.05, 0.065), "head", BLACK, rot=(0, s * 10, s * 16))
        m.box((s * 0.046, -0.240, 2.44), (0.018, 0.02, 0.026), "eyes", PALE, rot=(0, s * 10, s * 16), glow=True)
        for i in range(3):
            m.spike((s * (0.012 + 0.018 * i), -0.232, 2.352), (s * (0.012 + 0.018 * i), -0.236, 2.312 - 0.008 * (i % 2)), 0.007, 3, "head", pith)
    # the crown: two uneven boughs that fork and fork again
    def bough(p, d, r, n, seed):
        rng = random.Random(seed)
        pts, w = [Vector(p)], [r]
        d = Vector(d).normalized()
        for i in range(n):
            d = (d + Vector((rng.uniform(-0.35, 0.35), rng.uniform(-0.2, 0.3), rng.uniform(0.0, 0.35)))).normalized()
            pts.append(pts[-1] + d * 0.12)
            w.append(r * (1 - (i + 1) / (n + 0.35)))
        m.tube(pts, w, 4, "head", grain, jitter=0.12, ends=False)
        if n > 2:
            for i in range(1, n, 1 if n > 4 else 2):
                side = Vector((rng.uniform(0.5, 1.0) * (1 if (i + seed) % 2 else -1), rng.uniform(-0.5, 0.4), rng.uniform(0.1, 0.8)))
                bough(pts[i], side, w[i] * 0.75, max(2, n - i - 1), seed * 7 + i)
    bough((0.05, -0.06, 2.56), (0.75, 0.15, 0.7), 0.034, 5, 3)
    bough((-0.05, -0.06, 2.56), (-0.85, 0.1, 0.5), 0.036, 6, 8)
    for x, y, z, dx, dz, b in ((0.10, 0.10, 2.12, 0.22, 0.30, "chest"), (-0.09, 0.10, 2.08, -0.26, 0.22, "chest"), (0.05, 0.13, 1.92, 0.10, 0.20, "chest"), (-0.08, 0.10, 1.52, -0.16, 0.10, "hips")):
        m.tube([(x, y, z), (x + dx * 0.5, y + 0.10, z + dz * 0.45), (x + dx, y + 0.12, z + dz)], [0.028, 0.018, 0.004], 4, b, grain, jitter=0.1, ends=False)
    for side, s in SIDES:
        (p0, p1, p2, p3), (a, b, c) = mob.limbs["a" + side.lower()]["pts"], mob.limbs["a" + side.lower()]["names"]
        m.tube([p0 + Vector((-s * 0.09, 0, 0.0)), p0, p0.lerp(p1, 0.5) + Vector((0, 0.015, 0)), p1, p1.lerp(p2, 0.4), p2], [0.06, 0.062, 0.040, 0.050, 0.038, 0.030], 6,
               [{"chest": 0.7, a: 0.3}, {"chest": 0.3, a: 0.7}, a, {a: 0.5, b: 0.5}, b, {b: 0.6, c: 0.4}], grain, jitter=0.12)
        m.spike(p1, p1 + Vector((s * 0.06, 0.17, 0.09)), 0.024, 4, {a: 0.5, b: 0.5}, deep)
        m.spike(p0.lerp(p1, 0.4), p0.lerp(p1, 0.4) + Vector((s * 0.15, 0.04, 0.12)), 0.016, 3, a, bark)
        d = (p3 - p2).normalized()
        m.blob(p2 + d * 0.03, (0.045, 0.03, 0.05), 5, c, deep)
        for x, bend, ln in ((-0.040, -0.035, 0.22), (-0.013, -0.008, 0.27), (0.014, 0.012, 0.25), (0.040, 0.04, 0.20), (s * -0.05, s * -0.10, 0.13)):  # twigs for fingers
            q = p2 + d * 0.05 + Vector((x, 0, 0))
            e = q + d * ln * 0.5 + Vector((bend, -0.03, 0))
            m.tube([q, e], [0.014, 0.012], 4, c, deep, ends=False)
            m.spike(e - d * 0.01, e + d * ln * 0.5 + Vector((bend * 0.3, 0.03, 0)), 0.013, 3, c, deep)
        (p0, p1, p2, p3), (a, b, c) = mob.limbs["l" + side.lower()]["pts"], mob.limbs["l" + side.lower()]["names"]
        m.tube([p0 + Vector((-s * 0.02, 0, 0.06)), p0.lerp(p1, 0.5), p1, p1.lerp(p2, 0.45), p2], [0.088, 0.066, 0.062, 0.046, 0.045], 6,
               [{"hips": 0.6, a: 0.4}, a, {a: 0.5, b: 0.5}, b, {b: 0.5, c: 0.5}], grain, jitter=0.12)
        m.spike(p1, p1 + Vector((s * 0.05, -0.12, 0.10)), 0.026, 4, {a: 0.5, b: 0.5}, bark)
        m.blob(p2 + Vector((0, -0.02, -0.03)), (0.06, 0.07, 0.05), 6, c, bark)
        for x, y in ((-0.12, -0.10), (0.0, -0.17), (0.11, -0.09), (0.09, 0.10), (-0.09, 0.11)):  # roots for toes
            q = Vector((p2.x + x * 0.3, p2.y - 0.02 + y * 0.3, 0.09))
            m.tube([q, Vector((p2.x + x * 0.8, p2.y - 0.04 + y * 0.8, 0.045)), Vector((p2.x + x * 1.4, p2.y - 0.04 + y * 1.5, 0.012))], [0.034, 0.022, 0.006], 4, c, deep, ref=(0, 0, 1), ends=False)

    R = mob.base = {**mob.base, "chest": (4, 0, 0), "head": (6, 9, 0), "ll": (0.0, -0.08, 0, 0, 8, 0), "lr": (0.0, 0.08, 0, 0, -10, 0)}

    def idle(t):  # wind in dry wood, no breath
        u = t / 4.0
        return mob.add(R, **{"spine": (0.4 * wave(u), 0.5 * wave(u + 0.2), 0), "chest": (0.3 * wave(u + 0.1), 0.6 * wave(u), 0), "head": (0, 0.8 * wave(u + 0.4), 0), "al": (0, 0.012 * wave(u + 0.1), 0), "ar": (0, 0.012 * wave(u + 0.6), 0)})
    mob.clips["idle"] = dict(secs=4.0, loop=True, fn=idle, wind=0.4, note="stands like a tree, only the wind moves it")

    def move(t, speed=4.0, T=0.8):
        u = t / T
        g = lambda ph: gait(u + ph, speed, T, 0.32, 0.26, 50, -0.02)
        c = math.cos(math.tau * u)
        return mob.add(R, **{"hips@": (0, 0, -0.10 + 0.03 * wave(u * 2)), "hips": (5, 3 * wave(u), 7 * c), "spine": (5, 0, -3 * c), "chest": (6, -3 * wave(u), -8 * c), "neck": (-8, 0, 3 * c), "head": (-8, 10 * wave(u), 0),
                             "jaw": (10, 0, 0), "al": (0.10, -0.42 - 0.10 * c, 0.55 - 0.08 * c), "ar": (-0.10, -0.42 + 0.10 * c, 0.55 + 0.08 * c), "ll": g(0), "lr": g(0.5)})
    mob.clips["move"] = dict(secs=0.8, loop=True, fn=move, wind=3.0, speed=4.0, note="long strides, the hands already reaching")

    rear = mob.add(R, **{"hips@": (0, 0.12, 0.0), "hips": (-6, 0, 0), "spine": (-10, 0, 0), "chest": (-14, 0, 0), "neck": (6, 0, 0), "head": (4, 14, 0), "jaw": (38, 0, 0), "al": (0.30, -0.05, 1.55), "ar": (-0.30, -0.05, 1.55)})
    fall = mob.add(R, **{"hips@": (0, -0.34, -0.26), "hips": (18, 0, 0), "spine": (16, 0, 0), "chest": (20, 0, 0), "neck": (-22, 0, 0), "head": (-18, 0, 0), "jaw": (40, 0, 0), "al": (-0.08, -0.85, 0.15), "ar": (0.08, -0.85, 0.15), "ll": (0, -0.42, 0), "lr": (0, 0, 0, 30)})
    rest = mob.add(fall, **{"chest": (8, 0, 0), "al": (0.0, 0.25, -0.55), "ar": (0.0, 0.25, -0.55)})
    mob.clips["attack"] = dict(secs=1.8, strike=0.8, note="raises both arms over its crown and brings them down, reaches about 1.8 m", fn=mob.keyed([
        (0, R), (0.42, rear, "soft"), (0.68, mob.add(rear, chest=(-4, 0, 0)), "lin"), (0.8, fall, "in"), (0.92, rest, "out"), (1.25, rest, "lin"), (1.8, R, "soft")]))
    flinch = mob.add(R, **{"hips@": (0.02, 0.08, -0.03), "spine": (-6, 4, 5), "chest": (-10, 4, 9), "head": (-8, -10, 8), "jaw": (22, 0, 0), "al": (0.05, -0.1, 0.2), "ar": (-0.08, 0.05, 0.12)})
    mob.clips["hit"] = dict(secs=0.4, note="flinch", fn=mob.keyed([(0, R), (0.0667, flinch, "out"), (0.1667, flinch, "soft"), (0.4, R, "soft")]))
    mob.clips["death"] = dict(biped_fall(mob, 1.44, 0.12, 0.62, 1.9), note="goes down like a felled tree")
    return mob


def make_wisp():
    mob = Mob("wisp", "Will-o'-the-wisp", 0.3)
    C = Vector((0, 0, 1.25))
    mob.bone("core", "root", C, C + Vector((0, 0, 0.2)))
    mob.bone("jaw", "core", C + Vector((0, -0.02, -0.07)), C + Vector((0, -0.12, -0.12)))
    mob.eyes(C + Vector((0, -0.11, 0.02)))
    mob.bone("flame", "core", C, C + Vector((0, 0.05, 0.1)))
    mob.bone("orbit", "core", C, C + Vector((0, 0, 0.1)))
    N = 5
    shard = [Vector((math.cos(math.tau * i / N) * 0.36, math.sin(math.tau * i / N) * 0.36, 1.22 + 0.05 * (-1) ** i)) for i in range(N)]
    for i, p in enumerate(shard):
        mob.bone("shard_%d" % i, "orbit", p, p + Vector((0, 0, 0.08)))
    at = lambda x, y, z: C + Vector((x, y, z))
    top = [at(0, 0.02, 0.06), at(0.0, 0.06, 0.27), at(0.0, 0.10, 0.50)]
    mob.chain("top", "core", top, k=55, damp=4, wind=3.0)
    tail = [at(0, 0.02, -0.08), at(0, 0.05, -0.34), at(0, 0.10, -0.58), at(0, 0.16, -0.80)]
    mob.chain("tail", "core", tail, k=40, damp=4, wind=3.0)
    for side, s in SIDES:
        mob.chain("lick" + side, "core", [at(s * 0.08, 0.03, 0.02), at(s * 0.20, 0.08, 0.14), at(s * 0.20, 0.12, 0.34)], k=50, damp=4, wind=3.0)

    m = mob.body = Body(8)
    g = dict(glow=True)
    # a small charred skull in a cold flame
    ash, ash2 = (70, 92, 112), (40, 54, 78)
    rows = [(-0.075, 0.052, 0.08, 0.05), (0.0, 0.085, 0.115, 0.09), (0.07, 0.092, 0.105, 0.11), (0.13, 0.06, 0.06, 0.075)]
    rings = []
    for z, wd, fr, bk in rows:
        ring = []
        for k in range(8):
            a = math.radians(45 * k + 22.5)
            c = math.cos(a)
            ring.append(m.vert(at(math.sin(a) * wd, -c * (fr if c > 0 else bk), z), "core"))
        rings.append(ring)
    m.skin(rings, lambda i, k: ash if (i + k) % 3 else ash2)
    m.cap(rings[0], at(0, 0, -0.08), "core", ash2, flip=True)
    m.cap(rings[-1], at(0, 0, 0.15), "core", ash)
    for s in (1, -1):
        m.box(at(s * 0.042, -0.108, 0.022), (0.052, 0.03, 0.05), "eyes", WISP_DEEP, rot=(0, s * -16, s * 16), **g)
        m.box(at(s * 0.042, -0.121, 0.02), (0.026, 0.016, 0.026), "eyes", WISP_HOT, rot=(0, 45, s * 14), **g)
    m.spike(at(0, -0.108, -0.045), at(0, -0.112, -0.008), (0.012, 0.018), 3, "core", WISP_HOT, **g)
    m.box(at(0, -0.055, -0.115), (0.085, 0.085, 0.035), "jaw", ash2, taper=1.15)
    for x in (-0.026, 0.0, 0.026):
        m.spike(at(x, -0.09, -0.07), at(x, -0.093, -0.10), 0.011, 3, "core", WISP_HOT, **g)
    # flame: an open collar of tongues behind and around the face
    def tongue(p, q, e, r, chain, col, inner):
        k2 = {chain + "_1": 0.5, chain + "_2": 0.5}
        m.tube([p, p.lerp(q, 0.55), q, q.lerp(e, 0.5) + Vector((0.012, -0.015, 0)), e], [r * 0.7, r, r * 0.85, r * 0.45, 0.003], 5, ["flame", {"flame": 0.5, chain + "_1": 0.5}, k2, chain + "_2", chain + "_2"],
               lambda i, k: (inner, mix(inner, col, 0.6), col, mix(col, WISP_DEEP, 0.6))[i], jitter=0.14, **g)
    tongue(at(0, 0.05, 0.06), at(0, 0.08, 0.27), at(0.02, 0.11, 0.54), 0.105, "top", WISP_MID, mix(WISP_HOT, WISP_MID, 0.3))
    for s, side in ((1, "L"), (-1, "R")):
        tongue(at(s * 0.065, 0.05, 0.02), at(s * 0.135, 0.08, 0.19), at(s * 0.09, 0.12, 0.43), 0.07, "lick" + side, WISP_MID, mix(WISP_HOT, WISP_MID, 0.5))
        tongue(at(s * 0.07, 0.06, -0.04), at(s * 0.20, 0.09, 0.08), at(s * 0.23, 0.13, 0.27), 0.052, "lick" + side, WISP_DEEP, WISP_MID)
    m.tube([at(0, 0.06, 0.0), at(0, 0.06, -0.14), at(0, 0.055, -0.34), at(0, 0.10, -0.58), at(0, 0.16, -0.82)], [0.095, 0.115, 0.085, 0.05, 0.003], 6,
           ["flame", "flame", {"tail_1": 0.5, "tail_2": 0.5}, {"tail_2": 0.5, "tail_3": 0.5}, "tail_3"], lambda i, k: (WISP_HOT, WISP_MID, WISP_MID, WISP_DEEP)[i] if k % 2 else (WISP_MID, WISP_MID, WISP_DEEP, WISP_DEEP)[i], jitter=0.12, **g)
    for i, p in enumerate(shard):
        r = 0.032 + 0.008 * (i % 2)
        ring = [m.vert(p + Vector((math.cos(math.tau * j / 4) * r, math.sin(math.tau * j / 4) * r, 0)), "shard_%d" % i) for j in range(4)]
        c = lambda a, j: WISP_HOT if j % 2 else WISP_MID
        m.cap(ring, p + Vector((0, 0, r * 2.4)), "shard_%d" % i, c, **g)
        m.cap(ring, p - Vector((0, 0, r * 2.0)), "shard_%d" % i, c, flip=True, **g)

    step = 360.0 / N  # the shards look alike, so a turn by one place closes the loop
    R = mob.pose()

    def hover(u, turns, amp=0.05):
        return {"core@": (0.03 * wave(u), 0, amp * wave(u * 2)), "core": (3 * wave(u * 2 + 0.2), 4 * wave(u), 6 * wave(u + 0.2)), "orbit": (0, 0, turns * step * u), "jaw": (6 + 5 * wave(u * 2), 0, 0)}

    def idle(t):
        return mob.add(R, **hover(t / 2.0, 1))
    mob.clips["idle"] = dict(secs=2.0, loop=True, fn=idle, wind=0.0, note="floats and bobs, the shards circle")

    def move(t):
        u = t / 1.0
        return mob.add(R, **{**hover(u, 1, 0.04), "core": (16 + 3 * wave(u), 8 * wave(u), 0)})
    mob.clips["move"] = dict(secs=1.0, loop=True, fn=move, wind=4.5, speed=4.5, note="leans forward, the flame streams back")

    start = idle(0)
    gather = mob.add(R, **{"core@": (0, 0.22, 0.10), "core": (-22, 0, 0), "jaw": (34, 0, 0), "orbit": (70, 0, 150)})
    fire = mob.add(R, **{"core@": (0, -0.30, -0.02), "core": (20, 0, 0), "jaw": (46, 0, 0), "orbit": (70, 0, 330)})
    for i, p in enumerate(shard):  # pulled in, then thrown outwards into a ring
        d = p - C
        gather["shard_%d@" % i] = tuple(-d * 0.45)
        fire["shard_%d@" % i] = tuple(d * 0.35)
    rest = mob.add(start, orbit=(0, 0, 5 * step))
    mob.clips["attack"] = dict(secs=1.1, strike=0.5667, note="gathers the shards and spits; the bone `jaw` is where a bolt starts", fn=mob.keyed([
        (0, start), (0.34, gather, "soft"), (0.48, mob.add(gather, orbit=(0, 0, 60)), "lin"), (0.5667, fire, "in"), (0.66, mob.add(fire, **{"core@": (0, 0.1, 0.02)}), "out"), (1.1, rest, "soft")]))
    flinch = mob.add(R, **{"core@": (0.06, 0.24, 0.04), "core": (-20, 14, 24), "jaw": (36, 0, 0), "orbit": (20, 0, 40)})
    for i, p in enumerate(shard):
        flinch["shard_%d@" % i] = tuple((p - C) * 0.5)
    mob.clips["hit"] = dict(secs=0.4, note="knocked back, the shards scatter", fn=mob.keyed([(0, start), (0.0667, flinch, "out"), (0.1667, mob.add(flinch, core=(6, -8, -8)), "soft"), (0.4, mob.add(start, orbit=(0, 0, step)), "soft")]))

    def death(start_D):
        n = round(1.4 * FPS) + 1
        out = []
        for f in range(n):
            t = f / FPS
            D, _ = mob.solve(start)
            up = 0.12 * math.sin(math.pi * clamp(t / 0.36)) if t < 0.36 else 0.0
            fall = clamp((t - 0.3) / 0.46)
            z = -1.13 * fall * fall + up
            hop = clamp((t - 0.76) / 0.2)
            z += 0.22 * hop * (1 - hop)
            spin = smooth((t - 0.3) / 0.66)
            D["core"] = Matrix.Translation((0, -0.16 * spin, z)) @ about(C, rot(-14 * spin, 28 * spin, 34 * spin))
            D["jaw"] = D["core"] @ about(mob.bones["jaw"][1], rot(26 * smooth(t / 0.2) * (1 - 0.6 * spin), 0, 0))
            D["eyes"] = D["core"] @ Matrix.Translation((0, 0.075 * spin, 0))
            D["flame"] = D["core"] @ about(C + Vector((0, 0.03, 0.02)), Matrix.Scale(1 - 0.97 * smooth((t - 0.3) / 0.5), 4))
            D["orbit"] = D["core"]
            for i, p in enumerate(shard):
                d = (p - C).normalized()
                s = max(0.0, t - 0.1 - 0.05 * i)
                q = p + Vector((d.x, d.y, 0)) * 0.5 * (1 - math.exp(-3 * s)) + Vector((0, 0, 0.9 * s - 4.5 * s * s))
                q.z = max(q.z, 0.03)
                D["shard_%d" % i] = Matrix.Translation(q) @ rot(80 * smooth(s / 0.5), 0, 200 * smooth(s / 0.6)) @ Matrix.Translation(-p)
            out.append(D)
        return out
    mob.clips["death"] = dict(secs=1.4, track=death, snuff=(0.3, 0.8), note="the flame goes out, the skull drops and stays")
    mob.clips = {k: mob.clips[k] for k in ("idle", "move", "attack", "hit", "death")}
    return mob


# ----------------------------------------------------------------- simulation

def bake_chains(mob, track, loop, wind, start, settle, snuff=None):
    """Simulates tails, hair and cloth over a list of solved frames, in place.
    One-shots begin with the points of idle; with `settle` they also end there."""
    sub, n = 8, len(track)
    dt = 1.0 / FPS / sub
    period = n - 1
    cycles = max(3, math.ceil(4 * FPS / period)) if loop else 1
    rec = {}
    for cname, c in mob.chains.items():
        P = [D[c["parent"]] for D in track] if c["parent"] in track[0] else None
        pos = [p.copy() for p in start[cname]] if start else [P[0] @ p for p in c["pts"]]
        vel = [Vector() for _ in pos]
        lens = [(b - a).length for a, b in zip(c["pts"], c["pts"][1:])]
        frames = {}
        for f in range(period * cycles):
            i = f % period
            if not loop or f >= period * (cycles - 1):
                frames[i] = [p.copy() for p in pos]
            for q in range(sub):
                a = (q + 1) / sub
                tgt = [(P[i] @ p).lerp(P[i + 1] @ p, a) for p in c["pts"]]
                up = max(0.0, P[i][2][2])  # cloth of a lying body goes limp
                pos[0] = tgt[0]
                for x in range(1, len(pos)):
                    old = pos[x].copy()
                    acc = (tgt[x] - pos[x]) * c["k"] * (0.08 + 0.92 * up) - vel[x] * c["damp"] + Vector((0, wind, 0)) * c["wind"]
                    acc.z -= 8.0 * (1 - up)
                    vel[x] += acc * dt
                    new = pos[x] + vel[x] * dt
                    new.z = max(new.z, 0.03 if old.z > 0 else -9)
                    new = pos[x - 1] + (new - pos[x - 1]).normalized() * lens[x - 1]
                    vel[x] = (new - old) / dt
                    if vel[x].length > 7:
                        vel[x] *= 7 / vel[x].length
                    pos[x] = new
        frames[period] = frames[0] if loop else [p.copy() for p in pos]
        if loop:
            gap = max((a - b).length for a, b in zip(pos, frames[0]))
            assert gap < 0.02, "%s: %s did not settle into a loop (%.3f)" % (mob.name, cname, gap)
        if settle:
            for f in range(n):
                t = smooth((f - period + 8) / 8)
                frames[f] = [a.lerp(b, t) for a, b in zip(frames[f], start[cname])]
        rec[cname] = frames
        for i in range(n):
            base = P[i].to_3x3()
            head = frames[i][0]
            out = smooth((i / FPS - snuff[0]) / (snuff[1] - snuff[0])) if snuff else 0.0
            for x, name in enumerate(c["bones"]):
                rd = base @ (c["pts"][x + 1] - c["pts"][x])
                d = frames[i][x + 1] - head
                r = rd.rotation_difference(d).to_matrix()
                D = Matrix.Translation(head) @ (r @ base).to_4x4() @ Matrix.Translation(-c["pts"][x])
                if out:  # a dying flame is drawn into the skull
                    D = P[i] @ about(c["pts"][0], Matrix.Scale(1 - 0.97 * out, 4)) @ P[i].inverted() @ D
                track[i][name] = D
                head = head + d.normalized() * rd.length
    return {cn: fr[0] for cn, fr in rec.items()}


def rest_on_ground(mob, track):
    """Lifts a falling body that would sink into the ground. Hands, jaw and weapon
    do not count: they look after themselves or may dig in a little."""
    skip = mob.chained | {"hand.L", "hand.R", "forearm.L", "forearm.R", "jaw", "eyes", "weapon"}
    solid = [(p, w) for p, w in zip(mob.body.v, mob.body.w) if not skip & set(w)]
    top = 0.0
    for D in track:
        low = min(sum(x * (D[b] @ p).z for b, x in w.items()) / sum(w.values()) for p, w in solid)
        up = max(0.0, -0.04 - low)
        top = max(top, up)
        for b in D:
            D[b] = Matrix.Translation((0, 0, up)) @ D[b]
    print("LIFT %s by up to %.3f" % (mob.name, top))


def build_tracks(mob):
    tracks, start, first = {}, None, None
    for name, c in mob.clips.items():
        n = round(c["secs"] * FPS) + 1
        loop = c.get("loop", False)
        slip = 0.0
        if "reverse" in c:
            tracks[name] = list(reversed(tracks[c["reverse"]]))
            continue
        if "track" in c:
            track = c["track"](first)
        else:
            track = []
            for f in range(n):
                D, s = mob.solve(c["fn"]((f % (n - 1) if loop else f) / FPS))
                slip = max(slip, s)
                track.append(D)
        if first is None:
            first = dict(track[0])
        if name == "death" and "fn" in c:
            rest_on_ground(mob, track)
        begin = start
        if name == "rise":  # starts elsewhere, so the chains cannot begin in idle
            begin = {cn: [track[0][ch["parent"]] @ p for p in ch["pts"]] for cn, ch in mob.chains.items()}
        st = bake_chains(mob, track, loop, c.get("wind", 0.0), None if loop else begin, not loop and name not in ("death", "rise"), c.get("snuff"))
        if name == "idle":
            start = st
        elif name == "rise":
            blend_chain_end(mob, track, tracks["idle"][0])
        if not loop and name not in ("death",):
            off = max((track[-1][b].translation - tracks["idle"][0][b].translation).length for b in track[-1] if not b.startswith(("shard", "orbit")))
            assert off < 0.01, "%s %s does not end in idle: %.3f" % (mob.name, name, off)
        tracks[name] = track
        c["slip"] = slip
    return tracks


def blend_chain_end(mob, track, target):
    n = len(track)
    for c in mob.chains.values():
        for f in range(n - 10, n):
            t = smooth((f - (n - 11)) / 10)
            P, T = track[f][c["parent"]], target[c["parent"]]
            for b in c["bones"]:
                a, e = P.inverted() @ track[f][b], T.inverted() @ target[b]
                q = a.to_quaternion().slerp(e.to_quaternion(), t)
                track[f][b] = P @ (Matrix.Translation(a.translation.lerp(e.translation, t)) @ q.to_matrix().to_4x4())


# -------------------------------------------------------------------- export

def make_material(show_colors):
    mat = bpy.data.materials.new("mob_view" if show_colors else "mob")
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


def make_rig(mob):
    arm = bpy.data.armatures.new(mob.name)
    ob = bpy.data.objects.new(mob.name, arm)
    bpy.context.scene.collection.objects.link(ob)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.object.mode_set(mode="EDIT")
    for n, (parent, h, t) in mob.bones.items():
        b = arm.edit_bones.new(n)
        b.head, b.tail = h, t
        if parent:
            b.parent = arm.edit_bones[parent]
    bpy.ops.object.mode_set(mode="OBJECT")
    for pb in ob.pose.bones:
        pb.rotation_mode = "QUATERNION"
    return ob


def make_mesh(mob, rig, mat):
    m = mob.body
    corners = [i for f in m.f for i in f[:3]]
    me = bpy.data.meshes.new(mob.name)
    me.from_pydata([tuple(m.v[i]) for i in corners], [], [(i, i + 1, i + 2) for i in range(0, len(corners), 3)])
    layer = me.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
    for i, c in enumerate(bake(m, mob.reach)):
        for k in range(3):
            layer.data[i * 3 + k].color = (*(clamp(x / 255) for x in c), 1.0)
    me.color_attributes.active_color = layer
    me.materials.append(mat)
    ob = bpy.data.objects.new(mob.name + "_mesh", me)
    bpy.context.scene.collection.objects.link(ob)
    groups = {n: ob.vertex_groups.new(name=n) for n in mob.bones}
    for vi, src in enumerate(corners):
        w = sorted(m.w[src].items(), key=lambda x: -x[1])[:4]
        total = sum(x for _, x in w)
        for n, x in w:
            groups[n].add([vi], x / total, "REPLACE")
    ob.parent = rig
    ob.modifiers.new("Armature", "ARMATURE").object = rig
    return ob


def make_clip(mob, rig, name, track):
    rig.animation_data_create()
    act = bpy.data.actions.new(name)
    act.use_fake_user = True
    rig.animation_data.action = act
    rest = {b.name: b.matrix_local.copy() for b in rig.data.bones}
    for n, (parent, _, _) in mob.bones.items():
        local = (rest[parent].inverted() @ rest[n] if parent else rest[n]).inverted()
        pb = rig.pose.bones[n]
        keys = []
        for D in track:
            G = D[n] @ rest[n]
            loc, q, sc = (local @ ((D[parent] @ rest[parent]).inverted() @ G if parent else G)).decompose()
            if keys and keys[-1][1].dot(q) < 0:
                q.negate()
            keys.append((loc, q, sc))
        paths = ["rotation_quaternion"]
        if any(k[0].length > 1e-4 for k in keys):
            paths.append("location")
        if any(abs(x - 1) > 1e-3 for k in keys for x in k[2]):
            paths.append("scale")
        for f, (pb.location, pb.rotation_quaternion, pb.scale) in enumerate(keys):
            for p in paths:
                pb.keyframe_insert(p, frame=f)
    for pb in rig.pose.bones:  # nothing may leak into the next clip
        pb.location, pb.rotation_quaternion, pb.scale = (0, 0, 0), (1, 0, 0, 0), (1, 1, 1)
    rig.animation_data.action = None


def extents(mob, track):
    """Lowest and highest point and the bounds of the skinned mesh, per frame."""
    names = list(mob.bones)
    v = np.array([(*p, 1.0) for p in mob.body.v])
    w = np.zeros((len(v), len(names)))
    for i, d in enumerate(mob.body.w):
        for n, x in d.items():
            w[i, names.index(n)] = x
    w /= w.sum(axis=1, keepdims=True)
    lo, hi = [], []
    for D in track:
        mats = np.array([np.array(D[n]) for n in names])
        p = np.einsum("vb,bij,vj->vi", w, mats, v)[:, :3]
        lo.append(p.min(axis=0))
        hi.append(p.max(axis=0))
    return np.array(lo), np.array(hi)


README = """# Mobs

Low-poly, rigged and animated mobs. Generated by `tools/gen_mob_assets.py`; change the
script and run it again instead of editing the files, or they will be overwritten:

```
blender -b --factory-startup --python-exit-code 1 -P tools/gen_mob_assets.py
```

- Metres, Y up, origin on the ground below the body. They look along +Z, like the mage.
- One mesh and one material per file, no textures. Light and ambient occlusion are in the
  vertex colors, so Raylib's default shader is enough; pass the fog color as tint.
- Every mob has the clips `idle`, `move`, `attack`, `hit` and `death`. Some have more.
- `tools/mob_preview.c` loads them with Raylib, checks them and renders contact sheets.

The collision radius is a suggestion for a circle around the origin.

| File (`.glb`) | Mob | Triangles | Bones | Width x length (m) | Height (m) | Collision radius (m) |
| --- | --- | --- | --- | --- | --- | --- |
%(mobs)s
Width, length and height are those of the first frame of `idle`.

## Animations

Frames are Raylib frames at 60 per second, the same as simulation ticks. Find clips by
name (`anim.name`), not by index.

%(clips)s
- Loops repeat their first frame at the end: use `fmodf(frame, anim.keyframeCount - 1)`.
- Speed: the ground speed in m/s at which the feet do not slide. For another speed, play
  the clip faster or slower by the same factor.
- Hits at: the frame in which the blow lands, so the frame for dealing damage. Everything
  before it is the wind-up the player can react to.
- One-shots: clamp to `keyframeCount - 1`. They start and end in the first pose of `idle`,
  except `death`, which holds its last frame, and `rise`, which only ends there.
- No clip moves the origin. Leaps and lunges move the body inside the clip and come back.

## Attachment points

After an update, `model.currentPose[i].translation` is the place of bone `i` in model
space, for glows, trails and where bolts start.

| Bone | Mobs | Place |
| --- | --- | --- |
| `eyes` | all | between the eyes, for their glow; sinks into the head in `death` |
| `head` | all but the wisp | base of the skull, for damage numbers |
| `core` | wisp | middle of the skull, for its light |
| `jaw` | all | hinge of the jaw, for bites and spit |
| `weapon` | skeleton, troll | grip; the weapon points along the bone's own Y axis |

```c
Model wolf = LoadModel("assets/mobs/wolf.glb");
int count = 0;
ModelAnimation *anims = LoadModelAnimations("assets/mobs/wolf.glb", &count);
UpdateModelAnimation(wolf, anims[move], fmodf(frame, (float)(anims[move].keyframeCount - 1)));
DrawModelEx(wolf, pos, (Vector3){ 0, 1, 0 }, yaw * RAD2DEG, (Vector3){ 1, 1, 1 }, fogged(WHITE, pos, eye));
```

Raylib skins on the CPU, so every mob on screen costs one `UpdateModelAnimation`. Mobs that
share a `Model` have to be updated and drawn one after the other.

`mobs.blend` holds all mobs side by side for viewing in Blender, without the clips.
"""

MAKERS = dict(wolf=make_wolf, boar=make_boar, skeleton=make_skeleton, ghoul=make_ghoul, wisp=make_wisp, troll=make_troll, stillwalker=make_stillwalker)


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0  # no .blend1 backups
    scene = bpy.context.scene
    scene.render.fps, scene.render.fps_base = FPS, 1.0
    os.makedirs(OUT, exist_ok=True)
    view, plain = make_material(True), make_material(False)
    table, sections, rigs = "", "", []
    for name in args or MAKERS:
        mob = MAKERS[name]()
        tracks = build_tracks(mob)
        for a in list(bpy.data.actions):
            bpy.data.actions.remove(a)
        rig = make_rig(mob)
        mesh = make_mesh(mob, rig, plain)
        rows = ""
        for cname, track in tracks.items():
            c = mob.clips[cname]
            lo, hi = extents(mob, track)
            make_clip(mob, rig, cname, track)
            if cname == "idle":
                size = hi[0] - lo[0]
                top = hi[0][2]
            print("CLIP %-8s %-7s %3d frames  feet off by %.3f  lowest %.3f (frame %d)  last frame top %.2f" %
                  (name, cname, len(track), c.get("slip", 0), lo[:, 2].min(), lo[:, 2].argmin(), hi[-1][2]))
            rows += "| `%s` | %d | %s | %s | %s | %s |\n" % (cname, (len(track) - 1) * 2 + 1, "loop" if c.get("loop") else "once", c.get("speed", ""),
                                                          round(c["strike"] * 60) if "strike" in c else "", c["note"])
        scene.frame_set(0)
        bpy.ops.object.select_all(action="DESELECT")
        rig.select_set(True)
        mesh.select_set(True)
        bpy.context.view_layer.objects.active = rig
        bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, name + ".glb"), export_format="GLB", use_selection=True,
                                  export_yup=True, export_animations=True, export_animation_mode="ACTIONS", export_force_sampling=True,
                                  export_rest_position_armature=True, export_skins=True, export_influence_nb=4, export_def_bones=False,
                                  export_vertex_color="ACTIVE", export_texcoords=False, export_morph=False)
        print("MOB %-8s %d tris, %d bones, %.2f x %.2f x %.2f m" % (name, len(mob.body.f), len(mob.bones), size[0], size[1], top))
        table += "| `%s` | %s | %d | %d | %.1f x %.1f | %.2f | %.2f |\n" % (name, mob.title, len(mob.body.f), len(mob.bones), size[0], size[1], top, mob.radius)
        sections += "### %s (`%s.glb`)\n\n| Clip | Frames | Plays | Speed | Hits at | Notes |\n| --- | --- | --- | --- | --- | --- |\n%s\n" % (mob.title, name, rows)
        mesh.data.materials[0] = view
        rigs.append(rig)
    if args:
        return
    for i, ob in enumerate(rigs):
        ob.location.x = i * 2.0
    for a in list(bpy.data.actions):
        bpy.data.actions.remove(a)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "mobs.blend"), compress=True)
    with open(os.path.join(OUT, "README.md"), "w", newline="\n", encoding="utf-8") as f:
        f.write(README % dict(mobs=table, clips=sections))


main()
