"""Generates the puzzle stones in assets/puzzles.

    blender -b --factory-startup --python-exit-code 1 -P tools/gen_puzzle_assets.py

(or plain `python tools/gen_puzzle_assets.py` where the bpy module is
installed). Built from the same parts and baked the same way as the altars
(gen_altar_assets.py), so both sets read as one culture's work. Each piece
comes as two files:

    <name>.glb       stone, iron and bone
    <name>_glow.glb  what lights up, nearly white: the game tints it by state

Nothing here is lit from within when a puzzle is dark, so no light is baked.
"""
import math
import os
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_altar_assets as kit
from gen_altar_assets import BONE, IRON, STONE, STONE_DARK, STONE_WARM, WOOD_DEAD, Mesh, glyph, mix, polar

OUT = os.path.join(kit.ROOT, "assets", "puzzles")

GLOW = (255, 250, 240)
GLOW_EDGE = (214, 206, 200)
kit.RUNE = GLOW          # the parts carve in white here
kit.CRYSTAL = GLOW_EDGE
kit.CRYSTAL_CORE = GLOW
HOLLOW = (18, 15, 18)
OBSIDIAN = (30, 30, 40)

X, Z = (1, 0, 0), (0, 0, 1)


def foot(m, r, stones=5):
    """Sunk into the ground, with a few stones and moss round it, for slopes."""
    m.tube([(0, 0, -0.45), (0, 0, 0.0), (0, 0, 0.12)], [r * 1.02, r, r * 0.88], 8, STONE_DARK, 0.05, 0.6, cap=STONE_DARK)
    for _ in range(stones):
        s = m.u(0.06, 0.13)
        m.rock(polar(m.u(0, math.tau), r * m.u(1.0, 1.25), 0.0), (s, s * 0.8, s * 0.6), moss=0.6)


def disc(m, c, r, out, col, sides=12, glow=False):
    """A flat round plate looking along `out` (a unit vector on the ground plane)."""
    c, out = Vector(c), Vector(out)
    side = Vector((-out.y, out.x, 0))
    ring = [m.vert(c + side * math.cos(a) * r + Vector((0, 0, math.sin(a) * r))) for a in (math.tau * k / sides for k in range(sides))]
    mid = m.vert(c)
    for k in range(sides):
        m.tri(mid, ring[k], ring[(k + 1) % sides], col, 0.0, glow)
        m.tri(mid, ring[(k + 1) % sides], ring[k], col, 0.0, glow)


def band(m, c, r0, r1, out, segs, fill=0.8, glow=True):
    """A carved ring of short arcs on an upright face."""
    c, out = Vector(c), Vector(out)
    side = Vector((-out.y, out.x, 0))
    at = lambda a, r: m.vert(c + side * math.cos(a) * r + Vector((0, 0, math.sin(a) * r)))
    for i in range(segs):
        for j in range(3):
            a0, a1 = (math.tau * (i + fill * k / 3) / segs for k in (j, j + 1))
            q = [at(a0, r0), at(a1, r0), at(a1, r1), at(a0, r1)]
            m.quad(q[0], q[1], q[2], q[3], GLOW, glow=glow)
            m.quad(q[3], q[2], q[1], q[0], GLOW, glow=glow)


def bowl(seed):
    """An iron fire bowl on a stone post. Its glow is the fire."""
    m = Mesh(seed)
    foot(m, 0.42)
    m.block((-0.27, -0.27, 0.05), (0.27, 0.27, 0.72), STONE_WARM, 0.07, 0.02, 0.35, 0.05)
    m.block((-0.33, -0.33, 0.7), (0.33, 0.33, 0.82), STONE, 0.04, 0.015, 0.15)
    for k in range(4):   # iron claws hold the bowl
        a = math.pi / 4 + k * math.tau / 4
        m.tube([polar(a, 0.3, 0.8), polar(a, 0.42, 0.92), polar(a, 0.47, 1.12), polar(a, 0.41, 1.2)], [0.03, 0.03, 0.024, 0.0], 5, IRON)
    m.tube([(0, 0, 0.8), (0, 0, 0.86), (0, 0, 0.97), (0, 0, 1.08), (0, 0, 1.11)], [0.14, 0.28, 0.4, 0.45, 0.47], 12, IRON, 0.02)
    m.tube([(0, 0, 1.11), (0, 0, 1.09), (0, 0, 1.0)], [0.47, 0.42, 0.36], 12, mix(IRON, HOLLOW, 0.5), 0.02, cap=HOLLOW)
    for k in range(9):   # what is left of the wood
        a = k * 2.39996
        p = polar(a, m.u(0.05, 0.26), 1.02)
        d = polar(a + m.u(0.8, 2.2), m.u(0.1, 0.17), m.u(-0.02, 0.05))
        m.tube([p - d, p + d], [0.035, 0.028], 5, mix(WOOD_DEAD, HOLLOW, m.u(0.4, 0.8)), 0.1, cap=HOLLOW)
    # carved on all four sides: which way it faces never matters
    for k, a in enumerate((-math.pi / 2, 0, math.pi / 2, math.pi)):
        n = polar(a, 0.262)
        glyph(m, 3 + k, (n.x, n.y, 0.42), (-math.sin(a), math.cos(a), 0), Z, 0.2, width=0.03)
    fire, core = (255, 150, 58), (255, 226, 150)
    for k in range(13):
        a = k * 2.39996
        rr = 0.0 if k == 0 else m.u(0.1, 0.32)
        tall = 0.78 if k == 0 else m.u(0.26, 0.55) * (1.15 - rr)
        base = polar(a, rr, 1.02)
        lean = Vector((m.u(-0.07, 0.07), m.u(-0.07, 0.07), 0))
        w = 0.17 if k == 0 else m.u(0.07, 0.12)
        belly = [base + polar(a + i * math.tau / 5, w, tall * 0.28) for i in range(5)]
        m.hull([base + polar(a + i * math.tau / 5, w * 0.6, 0) for i in range(5)] + belly + [base + lean + Vector((0, 0, tall))],
               mix(fire, (230, 84, 34), m.u(0, 0.6)), glow=True)
        if k < 6:
            m.hull([base + polar(a + i * math.tau / 4, w * 1.03, tall * 0.2) for i in range(4)]
                   + [base + lean * 0.6 + Vector((0, 0, tall * 0.66)), base], core, glow=True)
    return m


def singer(seed):
    """A standing stone with a hollow face on either side. Eyes, mouth and a rune light up."""
    m = Mesh(seed)
    foot(m, 0.42)
    pts = []
    for z, rx, ry in ((-0.5, 0.4, 0.26), (0.1, 0.42, 0.28), (0.8, 0.38, 0.25), (1.35, 0.36, 0.23), (1.72, 0.2, 0.15)):
        for k in range(8):
            a = math.tau * k / 8 + m.u(-0.12, 0.12)
            pts.append(Vector((math.cos(a) * rx * m.u(0.92, 1.06), math.sin(a) * ry * m.u(0.94, 1.04), z + m.u(-0.04, 0.04))))
    m.hull(pts, STONE, moss=0.7)
    for s in (-1, 1):
        y = 0.29 * s
        out = (0, s, 0)
        # brow and lip stand out, eyes and mouth are holes
        m.hull([Vector((x, y * k, z)) for x in (-0.24, 0.24) for k in (0.7, 1.12) for z in (1.3, 1.38)], STONE_DARK, 0.3)
        m.hull([Vector((x, y * k, z)) for x, z in ((-0.04, 1.3), (0.04, 1.3), (0.075, 1.02), (-0.075, 1.02)) for k in (0.7, 1.14)], STONE, 0.1)
        for sx in (-1, 1):
            disc(m, (0.13 * sx, y * 1.02, 1.2), 0.075, out, HOLLOW, 9)
            disc(m, (0.13 * sx, y * 1.035, 1.2), 0.045, out, GLOW, 8, glow=True)
        disc(m, (0, y * 1.03, 0.84), 0.13, out, HOLLOW, 12)
        band(m, (0, y * 1.045, 0.84), 0.115, 0.145, out, 6, 0.9)
        disc(m, (0, y * 1.04, 0.84), 0.07, out, GLOW_EDGE, 9, glow=True)
        glyph(m, 4 + s, (0, y * 1.03, 0.42), (-s, 0, 0), Z, 0.24, width=0.034)
    return m


def heart(seed):
    """The old head in the middle: a sunken stone skull that asks and hums."""
    m = Mesh(seed)
    m.tube([(0, 0, -0.4), (0, 0, 0.0), (0, 0, 0.1)], [0.66, 0.64, 0.58], 10, STONE_DARK, 0.04, 0.6, cap=STONE_DARK)
    pts = []
    for z, rx, ry in ((0.02, 0.46, 0.44), (0.35, 0.52, 0.5), (0.75, 0.56, 0.56), (1.05, 0.46, 0.48), (1.24, 0.24, 0.26)):
        for k in range(9):
            a = math.tau * k / 9 + m.u(-0.1, 0.1)
            pts.append(Vector((math.cos(a) * rx, math.sin(a) * ry, z)) * m.u(0.97, 1.03))
    m.hull(pts, STONE_WARM, moss=0.55)
    for k in range(3):   # three faces, so one always looks at you
        a = -math.pi / 2 + k * math.tau / 3
        n, side = polar(a, 1), polar(a + math.pi / 2, 1)
        at = lambda x, z, d: n * d + side * x + Vector((0, 0, z))
        m.hull([at(x, z, d) for x in (-0.3, 0.3) for z in (0.86, 0.95) for d in (0.42, 0.61)], STONE_DARK, 0.35)
        m.hull([at(x, z, d) for x, z in ((-0.04, 0.88), (0.04, 0.88), (0.08, 0.6), (-0.08, 0.6)) for d in (0.42, 0.62)], STONE_WARM, 0.1)
        for sx in (-1, 1):
            disc(m, at(0.16 * sx, 0.76, 0.585), 0.09, n, HOLLOW, 10)
            disc(m, at(0.16 * sx, 0.76, 0.592), 0.05, n, GLOW, 9, glow=True)
        for t in range(5):   # teeth, and light between them
            x = (t - 2) * 0.085
            m.block(at(0, 0.36, 0.0) + side * (x - 0.034) + n * 0.5 - Vector((0.03, 0.03, 0)),
                    at(0, 0.5, 0.0) + side * (x + 0.034) + n * 0.5 + Vector((0.03, 0.03, 0)), BONE if t % 2 else mix(BONE, STONE, 0.4), 0.012, 0.004)
        q = [m.vert(at(x, z, 0.515)) for x, z in ((-0.22, 0.33), (0.22, 0.33), (0.22, 0.53), (-0.22, 0.53))]
        m.quad(q[0], q[1], q[2], q[3], GLOW_EDGE, glow=True)
        m.quad(q[3], q[2], q[1], q[0], GLOW_EDGE, glow=True)
    kit.rune_ring(m, (0, 0, 0.1), 0.62, 12, 0.105)
    return m


def mirror(seed):
    """A polished slab in an iron frame on a round post. It lies along X and works on both sides."""
    m = Mesh(seed)
    foot(m, 0.42)
    m.tube([(0, 0, 0.08), (0, 0, 0.3), (0, 0, 0.52), (0, 0, 0.6)], [0.3, 0.24, 0.26, 0.32], 9, STONE_WARM, 0.03, 0.3, cap=STONE)
    m.tube([(0, 0, 0.6), (0, 0, 0.64)], [0.27, 0.27], 12, IRON, cap=IRON)
    lo, hi, w = 0.72, 1.56, 0.4
    m.hull([Vector((x, y, z)) for x in (-w, w) for y in (-0.028, 0.028) for z in (lo, hi)], OBSIDIAN)
    for sx in (-1, 1):   # the frame, with hooks at the top
        m.tube([(sx * 0.16, 0, 0.62), (sx * (w + 0.02), 0, lo - 0.02), (sx * (w + 0.03), 0, 1.1), (sx * (w + 0.01), 0, hi + 0.02),
                (sx * (w - 0.1), 0, hi + 0.14), (sx * (w - 0.17), 0, hi + 0.08)], [0.045, 0.045, 0.04, 0.036, 0.026, 0.0], 6, IRON)
    for z in (lo - 0.02, hi + 0.01):
        m.tube([(-w, 0, z), (0, 0, z + (0.02 if z > 1 else -0.02)), (w, 0, z)], [0.036, 0.042, 0.036], 6, IRON)
    m.bead((0, 0, hi + 0.06), 0.05, IRON)
    for s in (-1, 1):   # the sheen, in facets like cut stone
        y = 0.0295 * s
        grid = [[m.vert((x + (m.u(-0.05, 0.05) if 0 < i < 3 else 0), y, z + (m.u(-0.06, 0.06) if 0 < j < 3 else 0)))
                 for i, x in enumerate((-w + 0.05, -0.13, 0.13, w - 0.05))] for j, z in enumerate((lo + 0.05, 0.98, 1.28, hi - 0.05))]
        for j in range(3):
            for i in range(3):
                q = (grid[j][i], grid[j][i + 1], grid[j + 1][i + 1], grid[j + 1][i])
                q = q if s < 0 else q[::-1]
                m.quad(*q, mix(GLOW, (150, 160, 180), m.u(0, 0.7)), glow=True)
    return m


def seal(seed):
    """An upright millstone of a seal, carved with a ring of runes on both sides."""
    m = Mesh(seed)
    foot(m, 0.5)
    m.block((-0.42, -0.2, 0.04), (0.42, 0.2, 0.3), STONE_WARM, 0.05, 0.02, 0.45, 0.02)
    c, r, half = 0.92, 0.62, 0.11
    rim = [[Vector((math.cos(a) * r * k, y, c + math.sin(a) * r * k)) for a in (math.tau * i / 16 for i in range(16))]
           for y, k in ((-half, 0.95), (-half * 0.6, 1.0), (half * 0.6, 1.0), (half, 0.95))]
    m.hull([p * 1.0 + Vector((m.u(-0.01, 0.01), 0, m.u(-0.01, 0.01))) for ring in rim for p in ring], STONE, moss=0.55)
    for s in (-1, 1):
        y, out = half * 1.02 * s, (0, s, 0)
        disc(m, (0, y, c), 0.27, out, mix(STONE_DARK, HOLLOW, 0.5), 14)
        band(m, (0, y * 1.01, c), 0.5, 0.53, out, 12, 0.86)
        band(m, (0, y * 1.01, c), 0.27, 0.3, out, 6, 0.9)
        for k in range(8):
            a = math.tau * k / 8
            up = Vector((math.cos(a), 0, math.sin(a)))
            glyph(m, k, Vector((0, y * 1.005, c)) + up * 0.4, up.cross(Vector((0, s, 0))), up, 0.12, width=0.02)
        # the lock itself: a star of three strokes
        for k in range(3):
            a = math.pi * k / 3 + math.pi / 2
            d = Vector((math.cos(a), 0, math.sin(a))) * 0.19
            w = Vector((-d.z, 0, d.x)).normalized() * 0.02
            o = Vector((0, y * 1.025, c))
            q = [m.vert(p) for p in (o - d - w, o + d - w, o + d + w, o - d + w)]
            m.quad(q[0], q[1], q[2], q[3], GLOW, glow=True)
            m.quad(q[3], q[2], q[1], q[0], GLOW, glow=True)
    return m


def answer(seed):
    """A leaning tablet that holds one answer; the words float above it in the game."""
    m = Mesh(seed)
    foot(m, 0.36, 4)
    pts = []
    for z, w, d in ((-0.4, 0.32, 0.15), (0.2, 0.34, 0.15), (0.85, 0.36, 0.13), (1.12, 0.3, 0.12), (1.26, 0.12, 0.09)):
        pts += [Vector((sx * w * m.u(0.95, 1.05), sy * d * m.u(0.95, 1.05), z)) for sx in (-1, 1) for sy in (-1, 1)]
    m.hull(pts, STONE_WARM, moss=0.6)
    for s in (-1, 1):
        y = 0.152 * s
        band(m, (0, y, 0.78), 0.21, 0.235, (0, s, 0), 8, 0.84)
        glyph(m, 6 + s, (0, y, 0.78), (-s, 0, 0), Z, 0.2, width=0.032)
        for k in range(3):   # lines of worn writing
            z = 0.42 - k * 0.09
            q = [m.vert((x, y * 1.02, zz)) for x, zz in ((-0.2 + 0.03 * k, z), (0.2 - 0.05 * k, z), (0.2 - 0.05 * k, z + 0.02), (-0.2 + 0.03 * k, z + 0.02))]
            m.quad(q[0], q[1], q[2], q[3], GLOW_EDGE, glow=True)
            m.quad(q[3], q[2], q[1], q[0], GLOW_EDGE, glow=True)
    return m


def lamp(seed):
    """A hooded iron lantern on a post. Its mouth looks along the front (+Z in the game)."""
    m = Mesh(seed)
    foot(m, 0.4)
    m.block((-0.24, -0.24, 0.05), (0.24, 0.24, 0.76), STONE_WARM, 0.06, 0.02, 0.35, 0.05)
    m.block((-0.3, -0.3, 0.74), (0.3, 0.3, 0.85), STONE, 0.04, 0.015, 0.15)
    for sx in (-1, 1):
        for sy in (-1, 1):
            m.tube([(sx * 0.2, sy * 0.2, 0.84), (sx * 0.21, sy * 0.21, 1.36)], [0.026, 0.026], 5, IRON)
    m.hull([Vector((sx * 0.27, sy * 0.27, 1.35)) for sx in (-1, 1) for sy in (-1, 1)]
           + [Vector((sx * 0.1, sy * 0.1, 1.6)) for sx in (-1, 1) for sy in (-1, 1)], IRON)
    m.tube([(0, 0, 1.6), (0, 0, 1.66), (0, 0, 1.72)], [0.05, 0.07, 0.0], 6, IRON)
    for x0, y0, x1, y1 in ((-0.2, 0.2, 0.2, 0.2), (-0.2, -0.2, -0.2, 0.2), (0.2, -0.2, 0.2, 0.2)):   # shut on three sides
        m.hull([Vector((x, y, z)) + Vector((dx, dy, 0)) for x, y in ((x0, y0), (x1, y1)) for z in (0.86, 1.34) for dx, dy in ((0.008, 0.008), (-0.008, -0.008))],
               mix(IRON, HOLLOW, 0.3))
    disc(m, (0, -0.235, 1.1), 0.2, (0, -1, 0), IRON, 12)
    kit.crystal(m, (0, 0, 0.92), 0.36, 0.11, (0, 0), core=True)
    disc(m, (0, -0.243, 1.1), 0.145, (0, -1, 0), GLOW, 12, glow=True)
    return m


def crystal(seed):
    """The dark crystal the beam has to reach, held by a stone claw."""
    m = Mesh(seed)
    foot(m, 0.42)
    m.tube([(0, 0, 0.05), (0, 0, 0.35), (0, 0, 0.6)], [0.32, 0.24, 0.3], 8, STONE_WARM, 0.04, 0.35, cap=STONE_DARK)
    for k in range(5):
        a = k * math.tau / 5 + 0.3
        m.tube([polar(a, 0.22, 0.5), polar(a, 0.38, 0.72), polar(a, 0.36, 0.98), polar(a, 0.22, 1.16)], [0.085, 0.075, 0.05, 0.0], 5, STONE_DARK, 0.08)
    kit.crystal(m, (0, 0, 0.62), 0.98, 0.17, (0.03, 0.02), core=True)
    for k in range(6):
        a = k * 1.13
        kit.crystal(m, polar(a, 0.13, 0.62), m.u(0.28, 0.5), m.u(0.05, 0.08), (math.cos(a) * 0.5, math.sin(a) * 0.5))
    return m


ASSETS = {   # name: (builder, collision radius in sim/puzzle.c)
    "bowl": (lambda: bowl(401), 0.50),
    "singer": (lambda: singer(409), 0.48),
    "mirror": (lambda: mirror(419), 0.45),
    "seal": (lambda: seal(421), 0.55),
    "answer": (lambda: answer(431), 0.42),
    "heart": (lambda: heart(433), 0.65),
    "lamp": (lambda: lamp(439), 0.45),
    "crystal": (lambda: crystal(443), 0.45),
}

README = """# Puzzle assets

The stones of the puzzles (sim/puzzle.h), drawn by `src/render/puzzle_render.c`.
Generated by `tools/gen_puzzle_assets.py`; change the script and run it again
instead of editing the files:

```
blender -b --factory-startup --python-exit-code 1 -P tools/gen_puzzle_assets.py
```

- Same conventions as `assets/altars`: metres, Y up, origin on the ground, sunk
  0.4 m deep for slopes, one mesh and one material per file, display vertex
  colours, no textures.
- `<name>.glb` is the stone. `<name>_glow.glb` is what lights up: nearly white,
  so the game can tint it, dim it or leave it out (the bowl's is its fire, in
  its own colours).
- The front faces +Z in the game. The mirror's slab lies along X.
- `puzzles.blend` holds the set for viewing in Blender.

| File (`.glb`) | Triangles (stone + glow) | Footprint (m) | Height (m) | Collision radius (m) |
| --- | --- | --- | --- | --- |
"""


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0
    os.makedirs(OUT, exist_ok=True)
    view, glow_view = kit.make_material("puzzle_view", True), kit.make_material("puzzle_glow_view", True, True)
    plain = kit.make_material("puzzle", False)
    rows, x = [], 0.0
    for name, (build, radius) in ASSETS.items():
        m = build()
        stone = kit.to_object(name, m.v, [f[:3] for f in m.f], kit.bake(m), plain)
        glow = kit.to_object(name + "_glow", m.v, [f[:3] for f in m.g], kit.shade_glow(m), plain)
        kit.export(stone, os.path.join(OUT, name + ".glb"))
        kit.export(glow, os.path.join(OUT, name + "_glow.glb"))
        row = (name, len(m.f), len(m.g), stone.dimensions.x, stone.dimensions.y, max(v.z for v in m.v))
        print("ASSET %-10s %5d + %4d tris  %.2f x %.2f x %.2f" % row)
        rows.append("| `%s` | %d + %d | %.1f x %.1f | %.1f | %.2f |\n" % (*row, radius))
        stone.data.materials[0], glow.data.materials[0] = view, glow_view
        glow.parent = stone
        stone.location = (x, 0, 0)
        x += 2.0
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "puzzles.blend"), compress=True)
    with open(os.path.join(OUT, "README.md"), "w", newline="\n") as f:
        f.write(README + "".join(rows))


if __name__ == "__main__":
    main()
