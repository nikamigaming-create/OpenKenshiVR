# SPDX-License-Identifier: GPL-3.0-or-later
"""Original VR gear, modelled and baked in Blender. Run through build_gear.py.

blender -b --factory-startup -P tools/gear_blender.py -- <asset> <output.npz> [texture size]

Axes match the engine: +X right, +Y up, +Z toward the reader. One unit is the
width of the object, so object-space normals need no conversion. Materials
named live/skin/tabN carry engine meaning; everything else is baked.
"""
from bisect import bisect_left
import math
import random
import sys
import time

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

TAU = 2 * math.pi
START = time.time()
random.seed(7)
materials = {}
sockets = {}  # Shader outputs that the baker reads, by material name.
parts = []


# ---------------------------------------------------------------- materials
def material(name, color, dark, light, rough, metal=0.0, scale=30.0, bump=0.25, kind='noise', wear=0.5):
    """Two-tone procedural finish with edge wear. Keeps sockets for baking."""
    if name in materials:
        return materials[name]
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    tree = mat.node_tree
    nodes, links = tree.nodes, tree.links
    nodes.clear()
    out = nodes.new('ShaderNodeOutputMaterial')
    bsdf = nodes.new('ShaderNodeBsdfPrincipled')
    coord = nodes.new('ShaderNodeTexCoord')
    mapping = nodes.new('ShaderNodeMapping')
    links.new(coord.outputs['Object'], mapping.inputs['Vector'])

    def noise(size, detail=6.0, roughness=0.6):
        n = nodes.new('ShaderNodeTexNoise')
        n.inputs['Scale'].default_value = size
        n.inputs['Detail'].default_value = detail
        n.inputs['Roughness'].default_value = roughness
        links.new(mapping.outputs['Vector'], n.inputs['Vector'])
        return n.outputs[0]

    def mix(a, b, factor):
        m = nodes.new('ShaderNodeMix')
        m.data_type = 'RGBA'
        links.new(factor, m.inputs[0])
        for socket, value in ((m.inputs[6], a), (m.inputs[7], b)):
            if isinstance(value, tuple):
                socket.default_value = (*value, 1)
            else:
                links.new(value, socket)
        return m.outputs[2]

    def ramp(value, low, high):
        r = nodes.new('ShaderNodeMapRange')
        r.inputs['From Min'].default_value = low
        r.inputs['From Max'].default_value = high
        links.new(value, r.inputs['Value'])
        return r.outputs[0]

    if kind == 'wood':
        mapping.inputs['Scale'].default_value = (1.0, 9.0, 9.0)
    if kind == 'brushed':
        mapping.inputs['Scale'].default_value = (1.0, 5.0, 1.0)
    broad = ramp(noise(scale * 0.13, 3), 0.32, 0.68)
    fine = noise(scale, 8, 0.65)
    tone = mix(dark, color, broad)
    grain = ramp(fine, 0.36, 0.62)
    tone = mix(tone, mix(color, light, grain), ramp(noise(scale * 0.5, 5), 0.42, 0.75))
    # Convex edges lose their dye first. Works on any topology.
    edge = nodes.new('ShaderNodeAmbientOcclusion')
    edge.inside = True
    edge.samples = 8
    edge.inputs['Distance'].default_value = 0.012
    worn = ramp(edge.outputs['AO'], 0.92, 0.55)
    scratch = nodes.new('ShaderNodeMath')
    scratch.operation = 'MULTIPLY'
    links.new(worn, scratch.inputs[0])
    links.new(ramp(noise(scale * 0.7, 6, 0.7), 0.35, 0.60), scratch.inputs[1])
    amount = nodes.new('ShaderNodeMath')
    amount.operation = 'MULTIPLY'
    amount.use_clamp = True
    amount.inputs[1].default_value = wear
    links.new(scratch.outputs[0], amount.inputs[0])
    tone = mix(tone, light, amount.outputs[0])

    height = fine
    if kind == 'leather':
        cell = nodes.new('ShaderNodeTexVoronoi')
        cell.feature = 'DISTANCE_TO_EDGE'
        cell.inputs['Scale'].default_value = scale * 2.6
        links.new(mapping.outputs['Vector'], cell.inputs['Vector'])
        height = ramp(cell.outputs[0], 0.0, 0.22)
    elif kind in ('cloth', 'paperedge'):
        wave = nodes.new('ShaderNodeTexWave')
        wave.bands_direction = 'Z' if kind == 'paperedge' else 'DIAGONAL'
        wave.inputs['Scale'].default_value = scale * (4.0 if kind == 'paperedge' else 1.6)
        wave.inputs['Distortion'].default_value = 1.2
        links.new(mapping.outputs['Vector'], wave.inputs['Vector'])
        height = wave.outputs[1]
        tone = mix(tone, dark, ramp(height, 0.75, -0.9))
    node = nodes.new('ShaderNodeBump')
    node.inputs['Strength'].default_value = bump
    node.inputs['Distance'].default_value = 0.0022
    links.new(height, node.inputs['Height'])
    second = nodes.new('ShaderNodeBump')
    second.inputs['Strength'].default_value = bump * 0.7
    second.inputs['Distance'].default_value = 0.004
    links.new(noise(scale * 0.35, 4), second.inputs['Height'])
    links.new(node.outputs[0], second.inputs['Normal'])
    links.new(second.outputs[0], bsdf.inputs['Normal'])

    shade = nodes.new('ShaderNodeMapRange')
    shade.inputs['To Min'].default_value = max(0.05, rough - 0.14)
    shade.inputs['To Max'].default_value = min(1.0, rough + 0.12)
    links.new(fine, shade.inputs['Value'])
    links.new(shade.outputs[0], bsdf.inputs['Roughness'])
    links.new(tone, bsdf.inputs['Base Color'])
    bsdf.inputs['Metallic'].default_value = metal
    links.new(bsdf.outputs[0], out.inputs['Surface'])
    pack = nodes.new('ShaderNodeCombineColor')
    links.new(shade.outputs[0], pack.inputs[0])
    pack.inputs[1].default_value = metal
    emit = nodes.new('ShaderNodeEmission')
    materials[name] = mat
    mat['gear'] = True
    sockets[name] = dict(out=out, bsdf=bsdf, emit=emit, color=tone, data=pack.outputs[0])
    return mat


def stage(label):
    print(f'STAGE {time.time() - START:6.1f}s {label}', flush=True)


def plain(name):
    """Engine-interpreted surface: live art, or the forearm depth mask."""
    if name not in materials:
        materials[name] = bpy.data.materials.new(name)
        materials[name].use_nodes = True
    return materials[name]


def rgb(code):
    """sRGB hex to linear."""
    def lin(c):
        c /= 255
        return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
    return tuple(lin((code >> s) & 255) for s in (16, 8, 0))


def finishes(scale=1.0):
    def make(name, c, d, l, *a, **k):
        k['scale'] = k.get('scale', 30) * scale
        return material(name, rgb(c), rgb(d), rgb(l), *a, **k)
    make('hide', 0x6B4229, 0x38200F, 0xA87B50, 0.62, scale=34, bump=0.55, kind='leather', wear=0.75)
    make('suede', 0x8A5A38, 0x553018, 0xC09365, 0.80, scale=46, bump=0.35, kind='leather', wear=0.6)
    make('dark', 0x33251C, 0x1A120D, 0x6B503A, 0.66, scale=38, bump=0.5, kind='leather', wear=0.7)
    make('brass', 0x9C7A43, 0x4C3818, 0xE2C07C, 0.38, 1.0, scale=44, bump=0.16, wear=0.95)
    make('iron', 0x57524C, 0x2A2420, 0x9F9688, 0.50, 1.0, scale=40, bump=0.28, wear=0.9)
    make('rust', 0x6A4A36, 0x33211A, 0x9A7A60, 0.72, 0.65, scale=36, bump=0.45, wear=0.6)
    make('paper', 0xD9C49A, 0xB79A6A, 0xEBDCB8, 0.92, scale=22, bump=0.12, wear=0.15)
    make('sheets', 0xC6AE82, 0x8E7449, 0xE6D4AB, 0.93, scale=40, bump=0.6, kind='paperedge', wear=0.1)
    make('thread', 0xC9AF80, 0x8B7348, 0xE9D7AE, 0.88, scale=90, bump=0.4, wear=0.3)
    make('canvas', 0x857555, 0x584C35, 0xB3A27C, 0.95, scale=52, bump=0.55, kind='cloth', wear=0.35)
    make('khaki', 0x6F6A4C, 0x47432D, 0x9C956F, 0.95, scale=52, bump=0.55, kind='cloth', wear=0.35)
    make('wrap', 0xA18B67, 0x6D5B3F, 0xCDB992, 0.96, scale=58, bump=0.6, kind='cloth', wear=0.3)
    make('wood', 0x6E4B2E, 0x3A2413, 0xA57C52, 0.74, scale=16, bump=0.5, kind='wood', wear=0.7)
    make('ribbon', 0x8E2A1C, 0x551309, 0xBE5540, 0.70, scale=60, bump=0.35, kind='cloth', wear=0.3)
    make('ink', 0xF0E2BE, 0xD8C595, 0xFFF4D6, 0.85, scale=60, bump=0.1, wear=0.0)


TABS = (('BODY', 0x6E2C1C), ('SKILL', 0x4A3823), ('SQUAD', 0x7C5A22), ('TIME', 0x3B3A33),
        ('RIG', 0x57342A), ('HELP', 0x45472A))


# ----------------------------------------------------------------- geometry
def add(bm, mat, smooth=True):
    mesh = bpy.data.meshes.new('part')
    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(materials[mat])
    for poly in mesh.polygons:
        poly.use_smooth = smooth
    obj = bpy.data.objects.new('part', mesh)
    bpy.context.collection.objects.link(obj)
    parts.append(obj)
    return obj


def rbox(center, size, radius, mat, segments=3, matrix=None, jitter=0.0):
    """Box with rounded edges; optional small hand-made irregularity."""
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1)
    bmesh.ops.scale(bm, vec=size, verts=bm.verts)
    radius = min(radius, min(size) * 0.49)
    bmesh.ops.bevel(bm, geom=bm.edges[:] + bm.verts[:], offset=radius, segments=segments,
                    profile=0.5, affect='EDGES', clamp_overlap=True)
    if jitter:
        for v in bm.verts:
            v.co += Vector([(random.random() - .5) * jitter for _ in range(3)])
    if matrix is not None:
        bmesh.ops.transform(bm, matrix=matrix, verts=bm.verts)
    bmesh.ops.translate(bm, vec=center, verts=bm.verts)
    return add(bm, mat)


def round_corners(segments):
    """Outline steps anticlockwise from +X: corner signs, then the arc's direction."""
    for sx, sy, start in ((1, 1, 0), (-1, 1, 1), (-1, -1, 2), (1, -1, 3)):
        for i in range(segments + 1):
            a = (start + i / segments) * math.pi / 2
            yield sx, sy, math.cos(a), math.sin(a)


def plate(center, size, corner, depth, mat, segments=5, bevel=None, matrix=None):
    """Flat slab with round corners in XY and a softened rim."""
    w, h = size[0] / 2, size[1] / 2
    corner = min(corner, w * .999, h * .999)
    bevel = min(depth * .45, corner * .8) if bevel is None else bevel
    outline = [(sx * (w - corner), sy * (h - corner), ca, sa) for sx, sy, ca, sa in round_corners(segments)]
    levels = []
    for i in range(4):
        a = i / 3 * math.pi / 2
        levels.append((corner - bevel + bevel * math.sin(a), -depth / 2 + bevel * (1 - math.cos(a))))
    levels += [(r, -z) for r, z in reversed(levels)]
    bm = bmesh.new()
    rings = [[bm.verts.new((cx + r * ca, cy + r * sa, z)) for cx, cy, ca, sa in outline] for r, z in levels]
    n = len(outline)
    for a, b in zip(rings, rings[1:]):
        for i in range(n):
            bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i]))
    bm.faces.new(list(reversed(rings[0])))
    bm.faces.new(rings[-1])
    if matrix is not None:
        bmesh.ops.transform(bm, matrix=matrix, verts=bm.verts)
    bmesh.ops.translate(bm, vec=center, verts=bm.verts)
    return add(bm, mat)


def surface(nx, ny, mat, point, uv=None, flip=False, closed_v=False):
    """Parametric patch. uv(u,v) supplies live art coordinates."""
    bm = bmesh.new()
    grid = [[bm.verts.new(point(i / nx, j / ny)) for j in range(ny if closed_v else ny + 1)] for i in range(nx + 1)]
    layer = bm.loops.layers.uv.new('live')
    for i in range(nx):
        for j in range(ny):
            k = (j + 1) % len(grid[0]) if closed_v else j + 1
            loop = [(grid[i][j], i, j), (grid[i + 1][j], i + 1, j), (grid[i + 1][k], i + 1, j + 1), (grid[i][k], i, j + 1)]
            if flip:
                loop.reverse()
            try:
                face = bm.faces.new([v for v, _, _ in loop])
            except ValueError:
                continue
            for corner, (_, a, b) in zip(face.loops, loop):
                corner[layer].uv = uv(a / nx, b / ny) if uv else (0, 0)
    return add(bm, mat)


def tube(path, radius, mat, sides=8, closed=False, squash=1.0, caps=True):
    path = [Vector(p) for p in path]
    bm = bmesh.new()
    rings = []
    normal = None
    count = len(path)
    for i, p in enumerate(path):
        a = path[(i - 1) % count] if closed or i else p
        b = path[(i + 1) % count] if closed or i + 1 < count else p
        along = (b - a).normalized()
        if normal is None:
            helper = Vector((0, 0, 1)) if abs(along.z) < .9 else Vector((1, 0, 0))
            normal = along.cross(helper).normalized()
        normal = (normal - along * normal.dot(along)).normalized()
        other = along.cross(normal)
        r = radius(i / max(1, count - 1)) if callable(radius) else radius
        rings.append([bm.verts.new(p + normal * (r * math.cos(TAU * k / sides)) + other * (squash * r * math.sin(TAU * k / sides)))
                      for k in range(sides)])
    pairs = list(zip(rings, rings[1:])) + ([(rings[-1], rings[0])] if closed else [])
    for a, b in pairs:
        for k in range(sides):
            bm.faces.new((a[k], a[(k + 1) % sides], b[(k + 1) % sides], b[k]))
    if caps and not closed:
        bm.faces.new(list(reversed(rings[0])))
        bm.faces.new(rings[-1])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    return add(bm, mat)


def dome(center, radius, height, mat, normal=(0, 0, 1), sides=16, rings=4, squash=1.0):
    """Rivet, knob or lens."""
    turn = Vector((0, 0, 1)).rotation_difference(Vector(normal).normalized()).to_matrix().to_4x4()

    def point(u, v):
        a, r = TAU * v, radius * math.sin(u * math.pi / 2)
        return Vector(center) + turn @ Vector((r * math.cos(a), r * math.sin(a) * squash, height * math.cos(u * math.pi / 2)))
    return surface(rings, sides, mat, point, closed_v=True)


def lathe(center, profile, mat, normal=(0, 0, 1), sides=40):
    """Turned hardware from (radius, height) pairs, listed inside to outside."""
    turn = Vector((0, 0, 1)).rotation_difference(Vector(normal).normalized()).to_matrix().to_4x4()
    n = len(profile) - 1

    def point(u, v):
        r, z = profile[round(u * n)]
        a = TAU * v
        return Vector(center) + turn @ Vector((r * math.cos(a), r * math.sin(a), z))
    return surface(n, sides, mat, point, closed_v=True)


def stitches(path, spacing, length, radius, mat='thread', lift=(0, 0, 0)):
    """Saddle stitches along a polyline."""
    path = [Vector(p) for p in path]
    lift = Vector(lift)
    lengths = [0]
    for a, b in zip(path, path[1:]):
        lengths.append(lengths[-1] + (b - a).length)

    def at(s):
        s = min(max(s, 0), lengths[-1])
        i = max(1, bisect_left(lengths, s))
        f = (s - lengths[i - 1]) / max(1e-9, lengths[i] - lengths[i - 1])
        return path[i - 1].lerp(path[i], f)
    count = max(1, int(lengths[-1] / spacing))
    step = lengths[-1] / count
    for i in range(count):
        s = (i + .5) * step
        a, b = at(s - length / 2), at(s + length / 2)
        tube([a, a.lerp(b, .22) + lift, a.lerp(b, .78) + lift, b], radius, mat, sides=5)


def rounded_rect(cx, cy, w, h, r, z, segments=6):
    """Closed path: the last point repeats the first."""
    pts = [(cx + sx * (w / 2 - r) + r * ca, cy + sy * (h / 2 - r) + r * sa, z) for sx, sy, ca, sa in round_corners(segments)]
    return pts + pts[:1]


# Capital letters as strokes of a flat brush, in a box one unit high.
LETTERS = {
    'A': (((0, 0), (.28, 1)), ((.24, 1), (.58, 0)), ((.12, .34), (.46, .36))),
    'B': (((.04, 0), (.04, 1)), ((0, .98), (.38, .97), (.50, .84), (.46, .62), (.05, .53)),
          ((.05, .53), (.44, .48), (.58, .30), (.50, .06), (0, .02))),
    'D': (((.04, 0), (.04, 1)), ((0, .98), (.34, .94), (.56, .70), (.56, .32), (.36, .05), (0, .02))),
    'E': (((.04, 0), (.04, 1)), ((0, .97), (.50, 1)), ((.04, .52), (.40, .54)), ((0, .02), (.52, .04))),
    'G': (((.54, .84), (.34, 1), (.10, .86), (.02, .50), (.12, .14), (.34, 0), (.55, .12), (.55, .44)), ((.32, .43), (.62, .45))),
    'H': (((.04, 0), (.04, 1)), ((.54, 0), (.54, 1)), ((.04, .50), (.54, .53))),
    'I': (((.06, 0), (.06, 1)),),
    'K': (((.04, 0), (.04, 1)), ((.52, 1), (.06, .44)), ((.20, .58), (.58, 0))),
    'L': (((.04, 1), (.04, 0)), ((0, .03), (.48, .05))),
    'M': (((.04, 0), (.08, 1)), ((.08, 1), (.36, .34)), ((.36, .34), (.64, 1)), ((.64, 1), (.70, 0))),
    'O': (((.30, 1), (.08, .82), (.02, .48), (.12, .14), (.32, 0), (.54, .16), (.60, .52), (.50, .86), (.27, 1)),),
    'P': (((.04, 0), (.04, 1)), ((0, .98), (.40, .96), (.56, .78), (.48, .52), (.05, .44))),
    'Q': (((.30, 1), (.08, .82), (.02, .48), (.12, .14), (.32, 0), (.54, .16), (.60, .52), (.50, .86), (.27, 1)), ((.36, .28), (.66, -.10))),
    'R': (((.04, 0), (.04, 1)), ((0, .98), (.40, .96), (.54, .78), (.46, .56), (.05, .48)), ((.24, .50), (.58, 0))),
    'S': (((.50, .88), (.28, 1), (.06, .84), (.12, .60), (.42, .42), (.50, .18), (.28, 0), (0, .12)),),
    'T': (((0, .97), (.58, 1)), ((.30, .98), (.28, 0))),
    'U': (((.04, 1), (.04, .28), (.18, .02), (.40, .02), (.54, .28), (.54, 1)),),
    'Y': (((0, 1), (.28, .50)), ((.56, 1), (.28, .50), (.26, 0))),
}


def brush_stroke(points, width, mat):
    """Paint runs thick where the brush lands and thins as it lifts."""
    points = [Vector(p) for p in points]
    ends = [2 * points[0] - points[1]] + points + [2 * points[-1] - points[-2]]
    wobble = random.uniform(0, TAU)

    def at(u):
        s = min(u * (len(points) - 1), len(points) - 1.0001)
        i = int(s)
        t = s - i
        a, b, c, d = ends[i:i + 4]
        # A curve through every point, tightened so that corners stay corners.
        return b + (c - a) * .3 * t + (3 * (c - b) - .6 * (c - a) - .3 * (d - b)) * t * t \
            + (2 * (b - c) + .3 * (c - a) + .3 * (d - b)) * t ** 3

    def edge(u, v):
        along = at(min(u + .01, 1)) - at(max(u - .01, 0))
        across = Vector((-along.y, along.x, 0)).normalized()
        load = (1.12 - .34 * u) * min(1, .55 + 9 * u, .35 + 7 * (1 - u))
        return at(u) + across * (v - .5) * width * (load + .07 * math.sin(wobble + u * 23 + v * 5))
    surface(8 * (len(points) - 1), 2, mat, edge)


def lettering(word, center, height, mat):
    """Painted by hand: no two letters sit quite alike."""
    gap = .24
    widths = [max(x for stroke in LETTERS[c] for x, _ in stroke) for c in word]
    x = -(sum(widths) + gap * (len(word) - 1)) / 2
    for c, width in zip(word, widths):
        lean, drop = random.uniform(-.04, .04), random.uniform(-.03, .03)
        for n, stroke in enumerate(LETTERS[c]):
            brush_stroke([(center[0] + (x + px + lean * py) * height, center[1] + (py - .5 + drop) * height, center[2] + n * .00006)
                          for px, py in stroke], .19 * height, mat)
        x += width + gap


def buckle(center, size, mat='brass', matrix=None):
    c = Vector(center)
    turn = (matrix or Matrix.Identity(4))
    ring = [c + turn @ Vector(p) for p in rounded_rect(0, 0, size, size * .78, size * .18, 0, 4)[:-1]]
    tube(ring, size * .085, mat, sides=8, closed=True)
    tube([c + turn @ Vector((x * size, 0, z * size)) for x, z in ((-.5, .05), (-.1, .13), (.3, .12), (.53, .06))],
         size * .055, mat, sides=8)


# ------------------------------------------------------------------- journal
PAGE_HALF = 1 / 3
BOARD = -.100  # The covers lie this far below the open pages.


def page_rise(t):
    """Page height above the gutter, t from 0 at the spine."""
    return .004 + .030 * math.sin(math.pi * min(1, math.sqrt(t) * .985))


def cover_board(s):
    tilt = Matrix.Rotation(-s * .035, 4, 'Y')
    slope = lambda points: [(x, y, z + (x - s * .290) * s * .035) for x, y, z in points]
    plate((s * .290, 0, BOARD), (.548, .772), .034, .032, 'hide', 7, bevel=.010, matrix=tilt)
    plate((s * .286, 0, BOARD + .0170), (.492, .715), .018, .007, 'suede', 5, matrix=tilt)
    # The hide is turned over the boards into a fat roll.
    tube(slope(rounded_rect(s * .290, 0, .540, .764, .034, BOARD + .012)[:-1]), .0135, 'hide', sides=10, closed=True)
    stitches(slope(rounded_rect(s * .290, 0, .512, .736, .024, BOARD + .0195)), .0235, .0145, .0029, lift=(0, 0, .0022))


def page_block(s):
    """One side's sheets. s is -1 for the left page and 1 for the right."""
    # The stack follows the same swell as the reading surface.
    for layer in range(7):
        inset = .0035 * layer
        drop = .0113 * layer
        top = PAGE_HALF + .005 - inset * .5
        for yy, turn in ((top, s > 0), (-top, s < 0)):
            surface(26, 1, 'sheets', lambda u, v:
                    (s * (.004 + (.495 - inset) * u), yy, page_rise(u) - .001 - drop - v * .0114), flip=turn)
        far = .499 - inset
        surface(1, 14, 'sheets', lambda u, v:
                (s * far, -top + 2 * top * v, page_rise(1) - .001 - drop - u * .0114), flip=s < 0)
    # Loose second sheet peeking out of the block.
    surface(18, 6, 'paper', lambda u, v: (s * (.01 + .496 * u), -PAGE_HALF - .008 + (2 * PAGE_HALF + .013) * v,
            page_rise(u) - .0024 + .0006 * math.sin(9 * v + 4 * u)), flip=s < 0)


def brass_corners(s):
    for t in (-1, 1):
        c = Vector((s * .530, t * .352, BOARD + .003))
        plate(c, (.076, .076), .016, .050, 'brass', 4)
        for dx, dy in ((.019, .019), (-.019, .019), (.019, -.019)):
            dome(c + Vector((s * dx, t * dy, .0248)), .0062, .0046, 'iron', sides=10, rings=3)


def reading_surface():
    # The gutter shares one normalized art sheet.
    surface(56, 10, 'live', lambda u, v: (u - .5, PAGE_HALF - 2 * PAGE_HALF * v, page_rise(abs(2 * u - 1))),
            uv=lambda u, v: (u, v), flip=True)


def spine():
    """Raised bands and sewn signatures."""
    surface(16, 24, 'hide', lambda u, v: (.034 * math.cos(math.pi * u), -.386 + .772 * v,
            BOARD - .004 - .030 * math.sin(math.pi * u)), flip=False)
    for y in (-.25, -.125, 0, .125, .25):
        tube([(.037 * math.cos(math.pi * i / 10), y, BOARD - .006 - .031 * math.sin(math.pi * i / 10)) for i in range(11)],
             .0095, 'dark', sides=7)
    for i in range(9):
        y = -.28 + i * .07
        tube([(0, y - .017, .0045), (.0012, y - .008, .0068), (-.0012, y + .008, .0068), (0, y + .017, .0045)], .0016, 'thread', sides=6)


def index_tabs():
    """Six dyed tabs. Their colour and lettering are part of the object."""
    for i, (label, _) in enumerate(TABS):
        x = -.405 + i * .162
        # Tucked under the paper, which is lower at one of its edges.
        z = min(page_rise(abs(2 * (x + side * .0695))) for side in (-1, 1)) - .008
        plate((x, PAGE_HALF + .034, z), (.139, .085), .013, .0110, f'tab{i + 1}', 5)
        stitches([(x - .058, PAGE_HALF + .0665, z + .0056), (x + .058, PAGE_HALF + .0665, z + .0056)], .0160, .0102, .0019, lift=(0, 0, .0014))
        lettering(label, (x, PAGE_HALF + .036, z + .0060), .028, 'ink')


def ribbon_marker():
    """Falls over the page edge and below the cover."""
    # It lies in the gutter, clear of the words on both pages.
    ribbon = [(.004, PAGE_HALF + .004, .006), (.006, .20, .0175), (.007, 0, .019), (.006, -.22, .0185), (.008, -PAGE_HALF - .004, .012),
              (.012, -PAGE_HALF - .030, -.030), (.020, -PAGE_HALF - .078, -.066), (.014, -PAGE_HALF - .126, -.074)]

    def ribbon_point(u, v):
        s = u * (len(ribbon) - 1)
        i = min(int(s), len(ribbon) - 2)
        p = Vector(ribbon[i]).lerp(Vector(ribbon[i + 1]), s - i)
        notch = .010 * (1 - abs(2 * v - 1)) if u == 1 else 0
        return p + Vector(((v - .5) * .022, notch, .0012))
    surface(35, 4, 'ribbon', ribbon_point)


def pencil():
    """Held in two sewn loops on the outer edge."""
    px, pz = .590, BOARD + .012
    tube([(px, -.205, pz), (px, .150, pz)], .0125, 'wood', sides=6)
    tube([(px, .150, pz), (px, .176, pz), (px, .184, pz)], lambda t: .0135 if t < .9 else .009, 'brass', sides=12)
    tube([(px, -.205, pz), (px, -.236, pz)], lambda t: .0125 * (1 - .86 * t) + .0005, 'paper', sides=6)
    tube([(px, -.234, pz), (px, -.243, pz)], lambda t: .0025 * (1 - .8 * t) + .0002, 'dark', sides=6)
    for y in (-.10, .07):
        tube([(px - .018 + .0400 * (1 - math.cos(TAU * i / 14)) / 2 * 1.2, y, pz + .0165 * math.sin(TAU * i / 14)) for i in range(14)],
             .0062, 'suede', sides=6, closed=True)


def closing_strap():
    """Hangs open from the left board."""
    surface(22, 5, 'dark', lambda u, v: (-.550 - .070 * math.sin(u * math.pi * .55), -.035 + .070 * v,
            BOARD - .004 + .042 * math.sin(u * 2.6) - .012 * u), flip=True)
    buckle((-.618, 0, BOARD + .024), .088, 'brass', Matrix.Rotation(.45, 4, 'Y'))


def book():
    """Open field journal, 1.0 wide with 2/3 page height."""
    finishes()
    for i, (_, code) in enumerate(TABS):
        base = rgb(code)
        material(f'tab{i + 1}', base, tuple(c * .45 for c in base), tuple(min(1, c * 2.2 + .05) for c in base),
                 0.75, scale=60, bump=0.45, kind='cloth', wear=0.45)
    for s in (-1, 1):
        cover_board(s)
        page_block(s)
        brass_corners(s)
    reading_surface()
    spine()
    index_tabs()
    ribbon_marker()
    pencil()
    closing_strap()


# --------------------------------------------------------------------- slate
SLATE_W, SLATE_H = .5, .35  # Half extents of the sheet's opening.


def slate_frame():
    for y in (-.262, -.131, 0, .131, .262):
        rbox((0, y, -.030), (.985, .1285, .016), .004, 'wood', 2)
    for s in (-1, 1):
        rbox((s * (SLATE_W + .012), 0, -.012), (.052, .80, .050), .010, 'wood', 3,
             matrix=Matrix.Rotation(math.pi / 2, 4, 'Z') @ Matrix.Diagonal((.80 / .052, .052 / .80, 1, 1)))
        rbox((0, s * (SLATE_H + .012), -.010), (1.115, .050, .046), .010, 'wood', 3)
        rbox((s * .25, 0, -.046), (.055, .74, .018), .005, 'wood', 2)


def corner_straps():
    """Forged straps wrap both rails."""
    for sx in (-1, 1):
        for sy in (-1, 1):
            c = Vector((sx * (SLATE_W + .010), sy * (SLATE_H + .010), .0145))
            plate(c + Vector((-sx * .036, 0, 0)), (.128, .040), .010, .006, 'rust', 4)
            plate(c + Vector((0, -sy * .036, .0004)), (.040, .128), .010, .006, 'rust', 4)
            for d in ((0, 0), (-sx * .040, 0), (-sx * .083, 0), (0, -sy * .040), (0, -sy * .083)):
                dome(c + Vector((*d, .003)), .0074, .0052, 'iron', sides=12, rings=4)


def slate_sheet():
    def sheet(u, v):
        x, y = -.470 + .940 * u, .326 - .652 * v
        curl = abs(2 * u - 1) ** 9 * .010 + abs(2 * v - 1) ** 9 * .009
        return x, y, -.0175 + curl + .0016 * math.sin(7 * u + 3 * v)
    surface(44, 32, 'live', sheet, uv=lambda u, v: (u, v), flip=True)
    # Deckled underlay sheets give the page a visible thickness.
    for layer, (dx, dy, turn) in enumerate(((.006, -.004, .010), (-.007, .005, -.014))):
        def under(u, v):
            x, y = -.474 + .948 * u, .330 - .660 * v
            r = .0022 * math.sin(41 * u + layer) * (v in (0, 1)) + .0022 * math.sin(37 * v) * (u in (0, 1))
            return x + dx - turn * y + r, y + dy + turn * x + r, -.0196 - .0016 * layer
        surface(40, 28, 'paper', under, flip=True)
    for x, y in ((-.448, .303), (.448, .303), (-.448, -.303), (.448, -.303)):
        dome((x, y, -.0135), .0098, .0062, 'brass', sides=14, rings=4)


def slate_grip():
    """Riveted iron clip and a sewn grip at the top, where a hand takes it."""
    plate((0, SLATE_H + .006, .016), (.300, .074), .014, .010, 'iron', 6)
    tube([(-.128, SLATE_H - .030, .018), (.128, SLATE_H - .030, .018)], .0078, 'iron', sides=12)
    for x in (-.120, 0, .120):
        dome((x, SLATE_H + .010, .0205), .0105, .0068, 'brass', sides=16, rings=4)
    arc = [(.150 * math.cos(math.pi * i / 24), SLATE_H + .036 + .092 * math.sin(math.pi * i / 24), -.004) for i in range(25)]
    tube(arc, .0125, 'hide', sides=12)
    for i in range(6, 19):
        a, b = Vector(arc[i]), Vector(arc[i + 1])
        d = (b - a).normalized()
        n = Vector((-d.y, d.x, 0))
        c = (a + b) / 2
        tube([c + (n * math.cos(TAU * k / 10) + Vector((0, 0, 1)) * math.sin(TAU * k / 10)) * .0138 + d * (.0075 * k / 10) for k in range(10)],
             .0030, 'wrap', sides=5, closed=True)
    for s in (-1, 1):
        plate((s * .150, SLATE_H + .030, -.004), (.046, .056), .010, .034, 'dark', 4)
        dome((s * .150, SLATE_H + .034, .0132), .0082, .0050, 'brass', sides=12, rings=3)


def slate_trinkets():
    """Rope lashings and a hung token on the side rails."""
    for s in (-1, 1):
        for y in (-.17, .13):
            for k in range(5):
                yy = y + k * .0125
                tube([(s * (SLATE_W + .012) + .0310 * math.cos(TAU * i / 14), yy + .003 * math.sin(TAU * i / 14 + k), -.012 + .0300 * math.sin(TAU * i / 14))
                      for i in range(14)], .0063, 'wrap', sides=6, closed=True)
    cord = [(.524, -.170, .020), (.556, -.200, .020), (.566, -.245, .014), (.563, -.285, .012)]
    tube(cord, .0030, 'thread', sides=6)
    lathe((.563, -.312, .012), [(.0001, .004), (.012, .004), (.020, .003), (.024, 0), (.020, -.003), (.012, -.004), (.0001, -.004)], 'brass', sides=24)


def shadow_gap():
    """A bevel round the sheet reads as depth at grazing angles."""
    for s in (-1, 1):
        tube([(-.480, s * .3345, -.016), (.480, s * .3345, -.016)], .0046, 'dark', sides=6)
        tube([(s * .4825, -.333, -.016), (s * .4825, .333, -.016)], .0046, 'dark', sides=6)


def slate():
    """Parley board: a salvaged frame holding one sheet. 1.0 x 0.7."""
    finishes()
    slate_frame()
    corner_straps()
    slate_sheet()
    slate_grip()
    slate_trinkets()
    shadow_gap()


# -------------------------------------------------------------------- bracer
# A board which folds out over the inside of either forearm. The arm runs
# along x, and the back of the board lies at z = 0.
BRACER_HALF = .190
GAUGES = ((-.325, 255), (.003, 705))  # Middle, and that of its art in pixels
GAUGE_SIZE = .128 / (.1765 * 960)  # Board units to a pixel of the dials' art
SEAL_SIZE = .0600 / (.0890 * 960)


def live_disc(x, y, z, bulge, art, scale, radius):
    """Round window on the live art, which is 960 by 864 pixels."""
    def point(u, v):
        a, r = TAU * v, radius * scale * u
        return x + r * math.cos(a), y + r * math.sin(a), z + bulge * (1 - u * u)
    surface(5, 40, 'live', point, uv=lambda u, v: ((art[0] + radius * u * math.cos(TAU * v)) / 960,
            (art[1] - radius * u * math.sin(TAU * v)) / 864))


def bracer_board():
    """Two layers of saddle leather in a riveted iron frame."""
    plate((0, 0, .012), (1.0, 2 * BRACER_HALF), .046, .024, 'hide', 8, bevel=.008)
    plate((0, 0, .030), (.952, 2 * BRACER_HALF - .048), .034, .016, 'dark', 7)
    stitches(rounded_rect(0, 0, .976, 2 * BRACER_HALF - .024, .040, .0245, 7), .0215, .0135, .0024, lift=(0, 0, .0016))
    tube(rounded_rect(0, 0, 1.002, 2 * BRACER_HALF + .002, .047, .012, 8)[:-1], .0095, 'iron', sides=8, closed=True)
    for sx in (-1, 1):
        for sy in (-1, 1):
            c = Vector((sx * .475, sy * (BRACER_HALF - .025), .0300))
            plate(c, (.056, .056), .014, .024, 'brass', 5)
            dome(c + Vector((sx * .005, sy * .005, .0115)), .0105, .0080, 'iron', sides=14, rings=4)


def gauges():
    """Two instrument housings. The crystal itself is live art in the engine."""
    for x, art in GAUGES:
        lathe((x, 0, .078), [(.128, .002), (.131, .008), (.137, .0115), (.144, .009), (.148, .001), (.151, -.013), (.157, -.018), (.161, -.034), (.156, -.052)], 'brass', sides=52)
        lathe((x, 0, .078), [(.121, -.006), (.128, .002)], 'iron', sides=52)
        for i in range(10):
            a = TAU * (i + .5) / 10
            dome((x + .1545 * math.cos(a), .1545 * math.sin(a), .0635), .0062, .0056, 'iron', sides=10, rings=3)
        live_disc(x, 0, .0725, .0085, (art, 214), GAUGE_SIZE, .1765 * 960)


def seals():
    """Four pressed buttons, large enough for a thumb, in reading order."""
    for i in range(4):
        x, y = .252 + .148 * (i % 2), .0760 * (1 - 2 * (i // 2))
        lathe((x, y, .064), [(.0595, .001), (.0615, .007), (.0650, .0085), (.0685, .006), (.0705, -.002), (.0715, -.018), (.0690, -.034)], 'brass', sides=34)
        live_disc(x, y, .0600, -.0035, (132 + 232 * i, 606), SEAL_SIZE, .0890 * 960)


def bracer_hinge():
    """The edge that it folds out on, and a pull on the other one."""
    y = -(BRACER_HALF + .012)
    tube([(-.440, y, .010), (.440, y, .010)], .0085, 'iron', sides=12)
    for i in range(9):
        x = -.400 + i * .100
        tube([(x - .036, y, .010), (x + .036, y, .010)], .0155, 'brass', sides=16)
        for e in (-1, 1):
            tube([(x + e * .033, y + .0165 * math.cos(TAU * k / 14), .010 + .0165 * math.sin(TAU * k / 14)) for k in range(14)], .0024, 'iron', sides=5, closed=True)
    plate((-.161, BRACER_HALF + .006, .026), (.088, .070), .024, .012, 'suede', 7)
    dome((-.161, BRACER_HALF + .014, .031), .0125, .0080, 'brass', sides=16, rings=4)


def bracer():
    """Worn on both arms. Dials and keys share one face."""
    finishes(1.5)
    bracer_board()
    gauges()
    seals()
    bracer_hinge()


# ---------------------------------------------------------------------- pack
SPINE = 700 / 1600 - .5
FLAP = .34906585
WELL_X = 1165 / 1600 - .5  # Middle of the open compartment.
LEAF_X = 344 / 1600 - .5  # Middle of the fold-out leaf.


def put(x, y, z):
    """Lining units, 1600 to the width, as in pack.hpp."""
    return Vector((x / 1600 - .5, (560 - y) / 1600, z / 1600))


def fold_leaf(first):
    """Turn every part added since index first about the spine."""
    turn = Matrix.Translation((SPINE, 0, 0)) @ Matrix.Rotation(FLAP, 4, 'Y') @ Matrix.Translation((-SPINE, 0, 0))
    for obj in parts[first:]:
        obj.data.transform(turn)


def grab_loop(right, t):
    """The interactive curve in pack.hpp, which both containers' handles follow."""
    x, inward = (1715, -76) if right else (-74, 76)
    lift = min(1, abs(2 * t - 1)) ** 4
    return put(x + inward * lift, 625 - (t - .5) * 434, 58 - lift * 56)


def pack_bag():
    """Soft canvas volume that bulges between the leather binding."""
    def bag(u, v):
        a = TAU * v
        n = 5.0
        c, s = math.cos(a), math.sin(a)
        x = math.copysign(abs(c) ** (2 / n), c)
        y = math.copysign(abs(s) ** (2 / n), s)
        depth = u ** .85
        swell = math.sin(math.pi * min(1, depth * 1.02)) * .030
        shrink = 1 - .42 * max(0, (depth - .72) / .28) ** 2.2
        fold = .0045 * math.sin(9 * a + 14 * depth) * math.sin(math.pi * depth)
        return WELL_X + (.291 + swell + fold) * x * shrink, (.374 + swell + fold) * y * shrink, -.022 - .235 * depth
    surface(26, 120, 'khaki', bag, closed_v=True)
    surface(8, 120, 'khaki', lambda u, v: Vector(bag(1, v)).lerp(Vector((WELL_X, 0, -.262)), u) + Vector((0, 0, -.010 * math.sin(u * math.pi / 2))), closed_v=True)


def pack_mouth():
    """Padded leather roll plus piping around the open compartment."""
    mouth = rounded_rect(WELL_X, 0, .573, .730, .034, .015, 7)[:-1]
    tube(mouth, .0265, 'hide', sides=12, closed=True)
    tube(rounded_rect(WELL_X, 0, .622, .779, .046, .002, 7)[:-1], .0125, 'suede', sides=8, closed=True)
    outer = rounded_rect(WELL_X, 0, .590, .747, .040, .0375, 7)
    stitches(outer, .0265, .0165, .0031, lift=(0, 0, .0024))
    surface(3, 32, 'dark', lambda u, v: Vector(rounded_rect(WELL_X, 0, .535 + .02 * u, .690 + .02 * u, .012, .0, 7)[int(v * 32) % 32]) + Vector((0, 0, -.006 + .016 * u)), closed_v=True)


def pack_leaf():
    """Fold-out leaf for worn equipment."""
    first = len(parts)
    plate((LEAF_X, 0, -.0215), (.462, .738), .030, .040, 'hide', 8, bevel=.012)
    plate((LEAF_X, 0, -.0060), (.428, .702), .018, .008, 'dark', 6)
    stitches(rounded_rect(LEAF_X, 0, .444, .719, .024, -.0025), .0255, .0160, .0030, lift=(0, 0, .0022))
    tube(rounded_rect(LEAF_X, 0, .462, .738, .030, -.0215, 7)[:-1], .0125, 'suede', sides=8, closed=True)
    for sy in (-1, 1):
        c = put(26, 560 - sy * 578, -28)
        plate(c, (.080, .080), .018, .056, 'brass', 5)
        for dx, dy in ((.020, .020), (-.020, .020), (.020, -.020)):
            dome(c + Vector((-dx, sy * dy, .0278)), .0066, .0048, 'iron', sides=10, rings=3)
    fold_leaf(first)


def pack_hinges():
    for y in (-.255, -.03, .195):
        tube([(SPINE + .0015, y, .0005), (SPINE + .0015, y + .082, .0005)], .0125, 'brass', sides=14)
        for i in range(5):
            yy = y + .008 + i * .0165
            tube([(SPINE + .0015 + .0132 * math.cos(TAU * j / 12), yy, .0005 + .0132 * math.sin(TAU * j / 12)) for j in range(12)], .0028, 'iron', sides=5, closed=True)
        for s in (-1, 1):
            plate((SPINE + s * .0185, y + .041, -.0055), (.028, .070), .006, .005, 'brass', 4, matrix=Matrix.Rotation(FLAP if s < 0 else 0, 4, 'Y'))


def bedroll():
    """Strapped above the mouth."""
    roll = Vector((WELL_X, .412, -.080))
    surface(30, 48, 'canvas', lambda u, v: roll + Vector(((u - .5) * .640, *(Vector((math.sin(TAU * v), math.cos(TAU * v))) *
            (.066 + .0028 * math.sin(5 * TAU * v + 6 * u) + .0045 * math.sin(math.pi * 4 * u) ** 2)))), closed_v=True, flip=True)
    for s in (-1, 1):
        spiral = [roll + Vector((s * .3215, (.064 - .0600 * i / 90) * math.sin(TAU * i / 26), (.064 - .0600 * i / 90) * math.cos(TAU * i / 26))) for i in range(91)]
        tube(spiral, .0050, 'canvas', sides=6)
        surface(4, 40, 'wrap', lambda u, v: roll + Vector((s * .3185, .065 * u * math.sin(TAU * v), .065 * u * math.cos(TAU * v))), closed_v=True)
    for s in (-1, 1):
        x = WELL_X + s * .185
        surface(4, 48, 'hide', lambda u, v: Vector((x + (u - .5) * .060, roll.y + (.0755 + .003 * math.sin(math.pi * u)) * math.sin(TAU * v),
                roll.z + (.0755 + .003 * math.sin(math.pi * u)) * math.cos(TAU * v))), closed_v=True, flip=True)
        for e in (-1, 1):
            tube([(x + e * .0305, roll.y + .0762 * math.sin(TAU * i / 40), roll.z + .0762 * math.cos(TAU * i / 40)) for i in range(40)], .0032, 'suede', sides=5, closed=True)
        surface(16, 4, 'hide', lambda u, v: Vector((x + (v - .5) * .058, .352 - .010 * u + .062 * (1 - u), .0435 + .0045 * math.sin(math.pi * u) - .046 * (1 - u) ** 2)), flip=True)
        buckle((x, .374, .042), .080, 'brass')


def flank_pocket():
    """Bellows pocket on the right with flap, strap and lacing."""
    px = put(1690, 660, 0)
    rbox(px + Vector((.006, 0, -.098)), (.120, .335, .160), .040, 'canvas', 5)
    for i in range(5):
        tube(rounded_rect(px.x + .006, px.y, .122, .337, .040, -.160 + .029 * i, 5)[:-1], .0052, 'khaki', sides=6, closed=True)
    plate(px + Vector((.008, .092, -.010)), (.134, .160), .034, .020, 'hide', 7)
    stitches(rounded_rect(px.x + .008, px.y + .092, .116, .142, .028, .0005), .0150, .0095, .0017, lift=(0, 0, .0014))
    plate(px + Vector((.008, -.020, .002)), (.032, .180), .012, .010, 'dark', 5)
    buckle(px + Vector((.008, .022, .012)), .052, 'brass')
    for i in range(4):
        dome(px + Vector((.008, -.045 - .017 * i, .0068)), .0028, .0016, 'iron', sides=8, rings=2)


def leather_handles():
    for right in (False, True):
        def loop(t):
            return grab_loop(right, t)
        first = len(parts)
        tube([loop(i / 28) for i in range(29)], .0225, 'hide', sides=12)
        for i in range(15):
            c, d = loop(.24 + i * .0372), (loop(.25 + i * .0372) - loop(.23 + i * .0372)).normalized()
            a = d.cross(Vector((0, 0, 1))).normalized()
            b = d.cross(a)
            tube([c + (a * math.cos(TAU * j / 12) + b * math.sin(TAU * j / 12)) * .0238 for j in range(12)], .0062, 'wrap', sides=6, closed=True)
        for t in (0, 1):
            c = loop(t)
            plate(c + Vector((0, 0, -.008)), (.056, .068), .012, .026, 'dark', 5)
            dome(c + Vector((0, 0, .005)), .0130, .0085, 'brass', sides=14, rings=4)
        if not right:
            fold_leaf(first)


def pack_harness():
    """Shoulder straps and padded back panel, seen when the pack is turned."""
    for s in (-1, 1):
        x = WELL_X + s * .165
        surface(30, 6, 'hide', lambda u, v: Vector((x + s * .034 * math.sin(math.pi * u) + (v - .5) * .072, .335 - .640 * u,
                -.268 - .150 * math.sin(math.pi * u) ** .8 - .008 * math.sin(math.pi * v))))
        for e in (-1, 1):
            tube([(x + s * .034 * math.sin(math.pi * i / 30) + e * .036, .335 - .640 * i / 30, -.268 - .150 * math.sin(math.pi * i / 30) ** .8) for i in range(31)], .0048, 'suede', sides=6)
        buckle((x + s * .016, -.215, -.352), .072, 'brass', Matrix.Rotation(-.9, 4, 'X'))
        for y in (.315, -.300):
            plate((x, y, -.262), (.092, .060), .012, .018, 'dark', 5)
    for i in range(5):
        y = -.250 + i * .125
        rbox((WELL_X, y, -.262), (.250, .104, .026), .012, 'canvas', 3)


def hung_tools():
    """Tin cup and rope coil keep the silhouette from reading as a box."""
    cup = put(1640, 1080, -170)
    lathe(cup, [(.0001, -.046), (.033, -.044), (.0375, .003), (.0405, .002), (.038, .000), (.034, -.048), (.030, -.052), (.0001, -.052)], 'iron', normal=(.35, -.9, .25), sides=28)
    tube([cup + Vector((.040 + .020 * math.sin(math.pi * i / 10), .012 - .040 * i / 10, .012)) for i in range(11)], .0032, 'iron', sides=6)
    for i in range(6):
        c = put(724, 1010, -210) + Vector((-.012, 0, 0))
        r = .046 - .0012 * i
        tube([c + Vector((-.004 * i, r * math.sin(TAU * j / 28), 1.35 * r * math.cos(TAU * j / 28))) for j in range(28)], .0064, 'thread', sides=6, closed=True)


def pack():
    """Travel pack around the live lining."""
    finishes()
    pack_bag()
    pack_mouth()
    pack_leaf()
    pack_hinges()
    bedroll()
    flank_pocket()
    leather_handles()
    pack_harness()
    hung_tools()


CASE_W, CASE_H, WALL = .565, .722, .030
WALL_X, WALL_Y = CASE_W / 2 + .021, CASE_H / 2 + .021


def rivet(x, y, z, mat, r):
    dome(Vector((x, y, z)), r, r * .62, mat, sides=10, rings=3)


def case_boards():
    """Every plank is separate, so gaps and edges catch light."""
    deep = .215
    for i in range(4):
        z = .010 - deep * (i + .5) / 4
        for sx in (-1, 1):
            rbox((WELL_X + sx * WALL_X, 0, z), (WALL, CASE_H + .070, deep / 4 - .0022), .0045, 'wood', 2, jitter=.0012)
        for sy in (-1, 1):
            rbox((WELL_X, sy * WALL_Y, z), (CASE_W + .012, WALL, deep / 4 - .0022), .0045, 'wood', 2, jitter=.0012)
    for i in range(6):
        rbox((WELL_X + (i - 2.5) * (CASE_W + .06) / 6, 0, -.212), ((CASE_W + .06) / 6 - .0025, CASE_H + .066, .020), .004, 'wood', 2, jitter=.0012)


def case_rim():
    """Mitred front rim with a worn iron lip against the lining."""
    for sx in (-1, 1):
        rbox((WELL_X + sx * WALL_X, 0, .016), (.038, CASE_H + .082, .018), .005, 'wood', 3)
    for sy in (-1, 1):
        rbox((WELL_X, sy * WALL_Y, .016), (CASE_W + .004, .038, .018), .005, 'wood', 3)
    tube(rounded_rect(WELL_X, 0, CASE_W - .004, CASE_H - .004, .010, .0235, 4)[:-1], .0052, 'iron', sides=7, closed=True)


def case_bands():
    """Iron bands run right round the box, with a nailed plate on each corner."""
    for y in (-.235, .235):
        for sx in (-1, 1):
            plate((WELL_X + sx * (WALL_X + .0165), y, -.098), (.006, .046), .003, .222, 'rust', 3)
            for i in range(4):
                rivet(WELL_X + sx * (WALL_X + .008), y + .012 * (-1) ** i, .0265 if i == 0 else .0262, 'iron', .0046)
        plate((WELL_X, y, -.2235), (CASE_W + .10, .046), .004, .006, 'rust', 3)
    for sx in (-1, 1):
        for sy in (-1, 1):
            c = Vector((WELL_X + sx * (WALL_X - .006), sy * (WALL_Y - .006), .0205))
            plate(c, (.074, .074), .010, .011, 'iron', 4)
            for dx, dy in ((.022, .022), (-.022, .022), (.022, -.022)):
                rivet(c.x + sx * dx, c.y + sy * dy, .0265, 'brass', .0056)


def case_lid():
    """A framed panel hinged at the spine, holding the bill or the pockets."""
    first = len(parts)
    for i in range(5):
        rbox((LEAF_X + (i - 2) * .0925, 0, -.0225), (.0905, .742, .024), .004, 'wood', 2, jitter=.001)
    for sx in (-1, 1):
        rbox((LEAF_X + sx * .2235, 0, -.0095), (.022, .752, .024), .005, 'wood', 3)
    for sy in (-1, 1):
        rbox((LEAF_X, sy * .3650, -.0095), (.462, .022, .024), .005, 'wood', 3)
    tube(rounded_rect(LEAF_X, 0, .425, .706, .008, .0010, 4)[:-1], .0036, 'iron', sides=6, closed=True)
    for sy in (-1, 1):
        for sx in (-1, 1):
            c = Vector((LEAF_X + sx * .2140, sy * .3560, .0025))
            plate(c, (.052, .052), .008, .007, 'brass', 4)
            rivet(c.x + sx * .010, c.y + sy * .010, .0058, 'iron', .0046)
        plate((LEAF_X, sy * .235, -.0365), (.470, .040), .004, .006, 'rust', 3)
    fold_leaf(first)


def case_hinges():
    for y in (-.270, -.02, .230):
        tube([(SPINE + .0015, y, .0005), (SPINE + .0015, y + .078, .0005)], .0090, 'iron', sides=14)
        for i in range(4):
            yy = y + .012 + i * .018
            tube([(SPINE + .0015 + .0096 * math.cos(TAU * j / 12), yy, .0005 + .0096 * math.sin(TAU * j / 12)) for j in range(12)],
                 .0018, 'rust', sides=5, closed=True)
        for s in (-1, 1):
            plate((SPINE + s * .0185, y + .039, -.0050), (.028, .062), .005, .005, 'rust', 4,
                  matrix=Matrix.Rotation(FLAP if s < 0 else 0, 4, 'Y'))


def rope_handles():
    for right in (False, True):
        def loop(t):
            return grab_loop(right, t)

        first = len(parts)
        for strand in range(3):
            path = []
            for i in range(97):
                t = i / 96
                d = (loop(min(1, t + .01)) - loop(max(0, t - .01))).normalized()
                a = d.cross(Vector((0, 0, 1))).normalized()
                b = d.cross(a)
                angle = TAU * (strand / 3 + 7 * t)
                path.append(loop(t) + (a * math.cos(angle) + b * math.sin(angle)) * .0088)
            tube(path, .0100, 'wrap', sides=8)
        for t in (0, 1):
            c = loop(t)
            tube([c + Vector((.021 * math.cos(TAU * j / 20), .021 * math.sin(TAU * j / 20), -.002)) for j in range(20)],
                 .0052, 'iron', sides=8, closed=True)
            plate(c + Vector((0, 0, -.014)), (.052, .060), .008, .014, 'rust', 4)
            for dy in (-1, 1):
                rivet(c.x, c.y + dy * .022, -.006, 'iron', .0044)
        if not right:
            fold_leaf(first)


def case_fittings():
    """Top edge: hasp and padlock left open, a carrying bar, and a coin purse."""
    top = WALL_Y + WALL / 2
    for s in (-1, 1):
        plate((WELL_X + s * .115, top + .004, -.090), (.034, .010), .003, .060, 'iron', 3)
    bar = [Vector((WELL_X + .115 * math.cos(math.pi * (1 - i / 24)), top + .006 + .052 * math.sin(math.pi * i / 24) ** .5, -.090)) for i in range(25)]
    tube(bar, .0078, 'iron', sides=10)
    tube(bar[6:19], .0118, 'hide', sides=12)
    hasp = Vector((WELL_X + .225, top - .020, .030))
    plate(hasp, (.034, .078), .006, .006, 'iron', 4)
    tube([hasp + Vector((.013 * math.cos(math.pi * i / 12), -.030 + .022 * math.sin(math.pi * i / 12), .006)) for i in range(13)], .0034, 'brass', sides=7)
    rbox(hasp + Vector((0, -.048, .007)), (.036, .032, .014), .005, 'brass', 3)
    rivet(hasp.x, hasp.y - .050, hasp.z + .0145, 'dark', .0040)
    purse = Vector((WELL_X - .235, top + .030, -.070))
    lathe(purse, [(.0001, -.034), (.026, -.032), (.040, -.014), (.041, .004), (.030, .022), (.014, .032), (.012, .037), (.020, .046), (.017, .047)],
          'suede', normal=(0, 1, .12), sides=30)
    tube([purse + Vector((.0145 * math.cos(TAU * j / 16), .035, .0145 * math.sin(TAU * j / 16) + .004)) for j in range(16)], .0030, 'thread', sides=6, closed=True)


def case():
    """Merchant's folding strongbox around the same live lining as the pack."""
    finishes()
    case_boards()
    case_rim()
    case_bands()
    case_lid()
    case_hinges()
    rope_handles()
    case_fittings()


# ------------------------------------------------------------------- baking
# ----------------------------------------------------------------------- map
MAP_H = .35  # Half the sheet's height


def map_backing():
    """Thick hide under the paper, with a rolled and stitched border."""
    plate((0, 0, -.017), (1.050, .752), .020, .022, 'hide', 6, bevel=.007)
    frame = rounded_rect(0, 0, 1.026, .728, .016, -.004)
    tube(frame[:-1], .0105, 'suede', sides=8, closed=True)
    stitches(rounded_rect(0, 0, 1.026, .728, .016, .0060), .0235, .0145, .0029, lift=(0, 0, .0022))


def map_rollers():
    """A turned pole at either end. The sheet is laced onto it."""
    for s in (-1, 1):
        x = s * .556
        tube([(x, -.40, -.020), (x, .40, -.020)], .0225, 'wood', sides=18)
        surface(14, 3, 'suede', lambda u, v: (x - s * (.0255 * math.sin(u * math.pi) + .034 * (1 - u) * (u < .35)),
                -.345 + .690 * v, -.020 + .0255 * math.cos(u * math.pi)), flip=s < 0)
        for y in (-1, 1):
            lathe((x, y * .398, -.020), [(.0001, .052), (.010, .051), (.016, .044), (.013, .034), (.020, .028), (.027, .022),
                                         (.027, .012), (.024, .006), (.0245, -.004)], 'brass', normal=(0, y, 0), sides=24)
        for i in range(9):
            y = -.300 + i * .075
            tube([(x - s * .040, y - .010, .003), (x - s * .022, y - .004, .009), (x, y + .002, .0075), (x + s * .022, y + .008, -.012)],
                 .0042, 'dark', sides=6)


def map_weights():
    """Iron corners keep it flat."""
    for sx in (-1, 1):
        for sy in (-1, 1):
            c = (sx * .497, sy * .347, .004)
            plate(c, (.052, .052), .010, .012, 'iron', 4, matrix=Matrix.Rotation(math.pi / 4, 4, 'Z'))
            dome((c[0], c[1], c[2] + .005), .0115, .0100, 'brass', sides=16)


PIECE = .24  # Height of a carved piece in the file. The engine sets it down at any size.


def piece_base(x, ring):
    lathe((x, 0, 0), [(.0001, .030), (.050, .030), (.060, .027), (.066, .020), (.068, .010), (.066, .001), (.0001, 0)], 'wood', sides=28)
    lathe((x, 0, 0), [(.0655, .021), (.0715, .019), (.0720, .010), (.0700, .007), (.0660, .007)], ring, sides=28)


def cloak(x, mat, folds, lean=0.0):
    """A hanging garment, cut with a knife rather than sewn."""
    def cut(u, v):
        a = TAU * v
        z = .028 + .122 * (1 - u)
        r = .019 + .029 * u ** .8 + .0058 * u * (1 if math.sin(folds * a) > 0 else -1) * abs(math.sin(folds * a)) ** .5
        return x + r * math.cos(a) * 1.08, r * math.sin(a) * .90 + lean * (1 - u), z
    surface(9, folds * 6, mat, cut, closed_v=True)


def carved_head(x, y, z, r=.0185):
    surface(6, 12, 'bone', lambda u, v: (x + r * math.sin(u * math.pi) * math.cos(TAU * v), y + r * 1.05 * math.sin(u * math.pi) * math.sin(TAU * v),
            z + r * 1.15 * math.cos(u * math.pi)), closed_v=True)
    rbox((x, y - r * .95, z - .001), (.007, .009, .010), .002, 'bone', 2)


def wanderer(x):
    """You: straw hat, long coat and a blade across the back. Faces -Y."""
    piece_base(x, 'brass')
    cloak(x, 'redpaint', 7, lean=-.004)
    plate((x, -.001, .149), (.060, .036), .014, .020, 'suede', 4)
    lathe((x, -.002, .160), [(.0145, 0), (.020, .006), (.017, .014), (.010, .017)], 'hide', sides=16)
    carved_head(x, -.004, .186)
    for k in range(3):
        r = .058 - .0165 * k
        lathe((x, -.003, .1945 + .0120 * k), [(r, 0), (r + .001, .0035), (r - .018, .0140), (max(.0001, r - .026), .0172)], 'straw', sides=26)
    dome((x, -.003, .2300), .0055, .0060, 'straw', sides=10)
    tube([(x - .046, .032, .196), (x + .034, .036, .062)], .0050, 'dark', sides=8, squash=.6)
    tube([(x - .072, .031, .2395), (x - .049, .032, .201)], .0044, 'wrap', sides=8)
    lathe((x - .0475, .032, .1985), [(.0001, .002), (.0120, .002), (.0120, -.002), (.0001, -.002)], 'brass', normal=(-.51, -.02, .86), sides=14)
    tube([(x - .027, -.012, .146), (x + .003, -.0265, .112), (x + .026, -.022, .084)], .0036, 'dark', sides=6, squash=.6)


def companion(x):
    """One of yours: hood, bedroll and spear."""
    piece_base(x, 'iron')
    cloak(x, 'greypaint', 6)
    plate((x, .001, .146), (.064, .040), .016, .020, 'dustpaint', 4)
    carved_head(x, -.007, .176, .0165)
    surface(9, 16, 'dustpaint', lambda u, v: (x + (.0245 - .006 * u * u) * math.sin(min(1, u * 1.12 + .02) * 2.2) * math.sin(math.pi * (1.56 * v - .78)),
            .001 + (.0245 - .005 * u) * math.sin(min(1, u * 1.12 + .02) * 2.2) * math.cos(math.pi * (1.56 * v - .78)), .1835 + .0270 * math.cos(u * 2.3)))
    tube([(x - .036, .030, .134), (x + .036, .030, .134)], .0125, 'wrap', sides=12)
    for s in (-1, 1):
        tube([(x + s * .020 + .0140 * 0, .030 + .0138 * math.cos(TAU * i / 12), .134 + .0138 * math.sin(TAU * i / 12)) for i in range(12)], .0024, 'dark', sides=6, closed=True)
    rbox((x, .034, .104), (.046, .024, .040), .007, 'hide', 3)
    tube([(x + .050, -.012, .024), (x + .047, -.010, .222)], .0040, 'wood', sides=8)
    tube([(x + .047, -.010, .214), (x + .0468, -.010, .226), (x + .0465, -.010, .252)], lambda t: .0088 * (1 - t) ** .7 + .0004 if t > .3 else .0055, 'iron', sides=4, squash=.45)
    tube([(x + .030, -.004, .140), (x + .046, -.020, .124), (x + .048, -.014, .118)], .0060, 'dustpaint', sides=8)


def flag(x):
    """Where somebody is bound: a nail with a strip of cloth."""
    tube([(x, 0, -.010), (x, 0, .200)], lambda t: .0016 + .0052 * min(1, t * 4), 'iron', sides=8)
    dome((x, 0, .198), .0115, .0085, 'iron', sides=12)

    def cloth(u, v):
        tear = .010 * math.sin(v * 21) * (u == 1)
        return x + .004 + .098 * u + tear, .012 * math.sin(u * 5.2 + v) * u, .186 - .066 * v - .016 * u * u + .004 * math.sin(6 * u)
    surface(16, 7, 'pennant', cloth)


def block(x, y, w, d, h, turn, roof):
    """A house, sawn from an offcut."""
    m = Matrix.Rotation(turn, 4, 'Z')
    rbox((x, y, h / 2), (w, d, h), .0040, 'clay', 2, matrix=m, jitter=.0014)
    if roof == 'dome':
        dome((x, y, h - .001), min(w, d) * .43, min(w, d) * .36, 'clay', sides=14)
    else:
        rbox((x, y, h + .003), (w * 1.10, d * 1.10, .0085), .0028, 'wood', 2, matrix=m)
    front = m @ Vector((0, -d / 2 - .0002, 0))
    rbox((x + front.x, y + front.y, .0125), (.0115, .0034, .0250), .0012, 'dark', 2, matrix=m)


def town(x):
    lathe((x, 0, 0), [(.0001, .008), (.096, .008), (.103, .005), (.105, -.004)], 'clay', sides=30)
    block(x - .012, .018, .050, .046, .098, .10, 'flat')
    block(x - .010, .018, .028, .026, .136, .10, 'dome')
    block(x + .044, .006, .040, .036, .054, -.22, 'dome')
    block(x - .060, -.014, .036, .040, .046, .34, 'flat')
    block(x + .018, -.050, .046, .030, .036, .06, 'flat')
    block(x + .052, .052, .030, .030, .042, .5, 'dome')
    block(x - .046, .054, .034, .030, .038, -.3, 'dome')


def hamlet(x):
    lathe((x, 0, 0), [(.0001, .007), (.058, .007), (.064, .004), (.066, -.004)], 'clay', sides=24)
    block(x - .012, .010, .046, .042, .046, .18, 'dome')
    block(x + .030, -.020, .028, .026, .030, -.35, 'flat')
    tube([(x + .034, .026, .004), (x + .035, .026, .082)], .0036, 'wood', sides=7)


PIECES = (wanderer, companion, flag, town, hamlet)


def world_map():
    """Backing of the campaign map, 1.0 x 0.7, and the pieces which stand on
    it, in a row off to its right. The engine lays the paper and the land."""
    finishes()
    material('bone', rgb(0xCDB98F), rgb(0x7E6238), rgb(0xEBDDB8), .55, scale=40, bump=.22, wear=.6)
    material('straw', rgb(0xB08B4C), rgb(0x604420), rgb(0xDDBE7D), .86, scale=170, bump=.5, kind='cloth', wear=.6)
    # Paint chipped down to the wood by years of handling.
    bare = rgb(0xB4895A)
    material('redpaint', rgb(0x7C2818), rgb(0x3C100A), bare, .62, scale=46, bump=.24, wear=1.0)
    material('greypaint', rgb(0x4B5340), rgb(0x23281D), bare, .66, scale=46, bump=.24, wear=1.0)
    material('dustpaint', rgb(0x8C7A58), rgb(0x4A3D28), bare, .66, scale=46, bump=.24, wear=.9)
    material('pennant', rgb(0x8E2417), rgb(0x4A100A), rgb(0xB9603F), .9, scale=150, bump=.3, kind='cloth', wear=.4)
    material('clay', rgb(0xC2A479), rgb(0x6E5232), rgb(0xE8D3AB), .82, scale=36, bump=.5, wear=.85)
    map_backing()
    map_rollers()
    map_weights()
    for i, piece in enumerate(PIECES):
        piece(1.0 + .5 * i)


def finished(obj):
    """True for baked parts; the engine draws the others itself."""
    return obj.data.materials[0].get('gear', False)


def join_finished():
    bpy.ops.object.select_all(action='DESELECT')
    baked = [o for o in parts if finished(o)]
    for o in baked:
        for layer in list(o.data.uv_layers):
            o.data.uv_layers.remove(layer)
        o.select_set(True)
    bpy.context.view_layer.objects.active = baked[0]
    bpy.ops.object.join()
    body = bpy.context.view_layer.objects.active
    stage(f'joined {len(body.data.polygons)} faces')
    return body


def unwrap(body, size):
    body.data.uv_layers.new(name='atlas')
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(62), island_margin=1.6 / size, area_weight=0.2, scale_to_bounds=False)
    bpy.ops.uv.select_all(action='SELECT')
    bpy.ops.uv.average_islands_scale()
    bpy.ops.uv.pack_islands(margin=2.2 / size, rotate=True)
    bpy.ops.object.mode_set(mode='OBJECT')
    stage('unwrapped')


def route(mat, key):
    """Emit one intermediate value, or with no key restore the lit surface."""
    s, links = sockets[mat.name], mat.node_tree.links
    if key is None:
        links.new(s['bsdf'].outputs[0], s['out'].inputs['Surface'])
    else:
        links.new(s[key], s['emit'].inputs['Color'])
        links.new(s['emit'].outputs[0], s['out'].inputs['Surface'])


def render_maps(body, size):
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'  # Quick at these sizes and independent of GPU load.
    scene.cycles.use_denoising = False
    scene.world = scene.world or bpy.data.worlds.new('world')
    scene.world.light_settings.distance = .09
    image = bpy.data.images.new('bake', size, size, alpha=False, float_buffer=True)
    image.colorspace_settings.name = 'Non-Color'
    for mat in body.data.materials:
        node = mat.node_tree.nodes.new('ShaderNodeTexImage')
        node.image = image
        mat.node_tree.nodes.active = node

    def run(kind, samples, key=None, **options):
        for mat in body.data.materials:
            route(mat, key)
        scene.cycles.samples = samples
        bpy.ops.object.bake(type=kind, margin=6, use_clear=True, **options)
        stage(f'baked {kind} {key}')
        data = np.empty(size * size * 4, dtype=np.float32)
        image.pixels.foreach_get(data)
        return data.reshape(size, size, 4)[::-1, :, :3].copy()  # top row first
    return dict(color=run('EMIT', 12, 'color'), data=run('EMIT', 4, 'data'),
                normal=run('NORMAL', 6, normal_space='OBJECT'), shade=run('AO', 40)[:, :, :1])


def fetch(collection, attribute, width, dtype):
    data = np.empty(len(collection) * width, dtype)
    collection.foreach_get(attribute, data)
    return data.reshape(-1, width) if width > 1 else data


def triangles(obj):
    """Corner points, corner UVs and one material name for each triangle."""
    mesh = obj.data
    mesh.calc_loop_triangles()
    loops = fetch(mesh.loop_triangles, 'loops', 3, np.int32)
    points = fetch(mesh.vertices, 'co', 3, np.float32)[fetch(mesh.loops, 'vertex_index', 1, np.int32)[loops]]
    layer = mesh.uv_layers.get('atlas' if finished(obj) else 'live')
    coords = fetch(layer.data, 'uv', 2, np.float32)[loops] if layer else np.zeros((len(loops), 3, 2), np.float32)
    if finished(obj):
        coords[..., 1] = 1 - coords[..., 1]
    names = np.array([m.name for m in mesh.materials])[fetch(mesh.loop_triangles, 'material_index', 1, np.int32)]
    return points, coords, names


def bake(name, output, size):
    engine = [o for o in parts if not finished(o)]
    body = join_finished()
    unwrap(body, size)
    maps = render_maps(body, size)
    points, coords, names = map(np.concatenate, zip(*(triangles(o) for o in [body] + engine)))
    np.savez(output, points=points, coords=coords, names=names.astype('U16'), **maps)
    counts = {str(k): int(n) for k, n in zip(*np.unique(names, return_counts=True))}
    print(f'GEAR {name}: {len(points)} triangles, {size}px', counts)


def main():
    name, output, *rest = sys.argv[sys.argv.index('--') + 1:]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    if name not in BUILDERS:
        raise SystemExit('Unknown asset ' + name)
    plain('live')
    BUILDERS[name]()
    stage('modelled')
    bake(name, output, int(rest[0]) if rest else 2048)


BUILDERS = {'book': book, 'slate': slate, 'bracer': bracer, 'pack': pack, 'case': case, 'map': world_map}
if __name__ == '__main__':
    main()
