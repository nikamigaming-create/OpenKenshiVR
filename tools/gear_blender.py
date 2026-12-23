# SPDX-License-Identifier: GPL-3.0-or-later
"""Original VR gear, modelled and baked in Blender. Run through build_gear.py.

blender -b --factory-startup -P tools/gear_blender.py -- <asset> <output.npz> [texture size]

Axes match the engine: +X right, +Y up, +Z toward the reader. One unit is the
width of the object, so object-space normals need no conversion. Materials
named live/skin/tabN carry engine meaning; everything else is baked.
"""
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
FONT = 'C:/Windows/Fonts/bahnschrift.ttf'
random.seed(7)
materials = {}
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


sockets = {}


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


TABS = (('BODY', 0x8C3423), ('SKILL', 0x2F6A60), ('SQUAD', 0x8A6B2C), ('TIME', 0x3F4F70),
        ('RIG', 0x5E4A6B), ('HELP', 0x4F5F35))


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


def plate(center, size, corner, depth, mat, segments=5, bevel=None, matrix=None):
    """Flat slab with round corners in XY and a softened rim."""
    w, h = size[0] / 2, size[1] / 2
    corner = min(corner, w * .999, h * .999)
    bevel = min(depth * .45, corner * .8) if bevel is None else bevel
    outline = []
    for sx, sy, start in ((1, 1, 0), (-1, 1, 1), (-1, -1, 2), (1, -1, 3)):
        for i in range(segments + 1):
            a = (start + i / segments) * math.pi / 2
            outline.append((sx * (w - corner), sy * (h - corner), math.cos(a), math.sin(a)))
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
        for i in range(1, len(lengths)):
            if s <= lengths[i]:
                f = (s - lengths[i - 1]) / max(1e-9, lengths[i] - lengths[i - 1])
                return path[i - 1].lerp(path[i], f)
        return path[-1]
    count = max(1, int(lengths[-1] / spacing))
    step = lengths[-1] / count
    for i in range(count):
        s = (i + .5) * step
        a, b = at(s - length / 2), at(s + length / 2)
        tube([a, a.lerp(b, .22) + lift, a.lerp(b, .78) + lift, b], radius, mat, sides=5)


def rounded_rect(cx, cy, w, h, r, z, segments=6):
    pts = []
    for sx, sy, start in ((1, 1, 0), (-1, 1, 1), (-1, -1, 2), (1, -1, 3)):
        for i in range(segments + 1):
            a = (start + i / segments) * math.pi / 2
            pts.append((cx + sx * (w / 2 - r) + r * math.cos(a), cy + sy * (h / 2 - r) + r * math.sin(a), z))
    pts.append(pts[0])
    return pts


def text(body, center, height, mat, depth=0.0006, matrix=None):
    curve = bpy.data.curves.new('label', 'FONT')
    curve.body = body
    curve.font = bpy.data.fonts.load(FONT, check_existing=True)
    curve.size = height
    curve.extrude = depth
    curve.resolution_u = 2
    curve.align_x, curve.align_y = 'CENTER', 'CENTER'
    obj = bpy.data.objects.new('label', curve)
    bpy.context.collection.objects.link(obj)
    bpy.context.view_layer.update()
    mesh = bpy.data.meshes.new_from_object(obj)
    bpy.data.objects.remove(obj)
    mesh.materials.clear()
    mesh.materials.append(materials[mat])
    place = Matrix.Translation(center) @ (matrix or Matrix.Identity(4))
    mesh.transform(place)
    obj = bpy.data.objects.new('label', mesh)
    bpy.context.collection.objects.link(obj)
    parts.append(obj)
    return obj


def buckle(center, size, mat='brass', matrix=None):
    c = Vector(center)
    turn = (matrix or Matrix.Identity(4))
    ring = [c + turn @ Vector(p) for p in rounded_rect(0, 0, size, size * .78, size * .18, 0, 4)[:-1]]
    tube(ring, size * .085, mat, sides=8, closed=True)
    tube([c + turn @ Vector((x * size, 0, z * size)) for x, z in ((-.5, .05), (-.1, .13), (.3, .12), (.53, .06))],
         size * .055, mat, sides=8)


# ------------------------------------------------------------------- journal
def book():
    """Open field journal, 1.0 wide with 2/3 page height."""
    finishes()
    for i, (_, code) in enumerate(TABS):
        base = rgb(code)
        material(f'tab{i + 1}', base, tuple(c * .45 for c in base), tuple(min(1, c * 2.2 + .05) for c in base),
                 0.75, scale=60, bump=0.45, kind='cloth', wear=0.45)
    half = 1 / 3

    def rise(t):  # page height above the gutter, t from 0 at the spine
        return .004 + .030 * math.sin(math.pi * min(1, math.sqrt(t) * .985))
    for s in (-1, 1):
        tilt = Matrix.Rotation(-s * .035, 4, 'Y')
        plate((s * .283, 0, -.047), (.53, .735), .030, .020, 'hide', 7, matrix=tilt)
        plate((s * .283, 0, -.0355), (.492, .70), .018, .006, 'suede', 5, matrix=tilt)
        edge = rounded_rect(s * .283, 0, .512, .717, .024, -.0345)
        stitches([(x, y, z + (x - s * .283) * s * .035) for x, y, z in edge], .0165, .0105, .0017, lift=(0, 0, .0014))
        # Page block: the stack follows the same swell as the reading surface.
        for layer in range(4):
            inset = .004 * layer
            drop = .0085 * layer

            def side(u, v, d=drop, n=inset, sign=s):
                x = .006 + (.494 - n * .4) * u
                y = half + .006 - n * .5
                q = v * 4
                yy = y if q <= 1 else y - 2 * y * (q - 1) if q <= 2 else -y if q <= 3 else -y
                return (sign * x, yy, rise(u) - .0012 - d - (.0085 if q in (0, 3) else 0))
            top = half + .005 - inset * .5
            for yy, turn in ((top, s > 0), (-top, s < 0)):
                surface(26, 1, 'sheets', lambda u, v, y=yy, d=drop, n=inset, sign=s:
                        (sign * (.004 + (.495 - n) * u), y, rise(u) - .001 - d - v * .0086), flip=turn)
            far = .499 - inset
            surface(1, 14, 'sheets', lambda u, v, x=far, d=drop, y=top, sign=s:
                    (sign * x, -y + 2 * y * v, rise(1) - .001 - d - u * .0086), flip=s < 0)
        # Loose second sheet peeking out of the block.
        surface(18, 6, 'paper', lambda u, v, sign=s: (sign * (.01 + .496 * u), -half - .008 + (2 * half + .013) * v,
                rise(u) - .0024 + .0006 * math.sin(9 * v + 4 * u)), flip=s < 0)
        # Brass corner protectors with rivets.
        for t in (-1, 1):
            c = Vector((s * .522, t * .341, -.047))
            plate(c, (.052, .052), .012, .0275, 'brass', 4)
            for dx, dy in ((.012, .012), (-.012, .012), (.012, -.012)):
                dome(c + Vector((s * dx, t * dy, .0137)), .0034, .0024, 'iron', sides=10, rings=3)
    # Reading surface. The gutter shares one normalized art sheet.
    surface(56, 10, 'live', lambda u, v: (u - .5, half - 2 * half * v, rise(abs(2 * u - 1))),
            uv=lambda u, v: (u, v), flip=True)
    # Spine with raised bands, sewn signatures and head caps.
    surface(16, 24, 'hide', lambda u, v: (.034 * math.cos(math.pi * u), -.367 + .734 * v,
            -.050 - .021 * math.sin(math.pi * u)), flip=False)
    for y in (-.25, -.125, 0, .125, .25):
        tube([(.036 * math.cos(math.pi * i / 10), y, -.052 - .022 * math.sin(math.pi * i / 10)) for i in range(11)],
             .0055, 'dark', sides=7)
    for i in range(9):
        y = -.28 + i * .07
        tube([(0, y - .017, .0045), (.0012, y - .008, .0068), (-.0012, y + .008, .0068), (0, y + .017, .0045)], .0016, 'thread', sides=6)
    # Six dyed index tabs. Their colour and lettering are part of the object.
    for i, (label, _) in enumerate(TABS):
        x = -.405 + i * .162
        z = rise(abs(2 * x)) - .012
        plate((x, half + .034, z), (.139, .085), .013, .0062, f'tab{i + 1}', 5)
        stitches([(x - .058, half + .0665, z + .0032), (x + .058, half + .0665, z + .0032)], .0125, .008, .0012, lift=(0, 0, .0009))
        text(label, (x, half + .040, z + .0036), .029, 'ink')
    # Ribbon falls over the page edge and below the cover.
    # It lies in the gutter, clear of the words on both pages.
    ribbon = [(.004, half + .004, .006), (.006, .20, .0175), (.007, 0, .019), (.006, -.22, .0185), (.008, -half - .004, .012),
              (.012, -half - .030, -.004), (.020, -half - .075, -.016), (.014, -half - .118, -.018)]

    def ribbon_point(u, v):
        s = u * (len(ribbon) - 1)
        i = min(int(s), len(ribbon) - 2)
        p = Vector(ribbon[i]).lerp(Vector(ribbon[i + 1]), s - i)
        notch = .010 * (1 - abs(2 * v - 1)) if u == 1 else 0
        return p + Vector(((v - .5) * .017, notch, .0012))
    surface(35, 4, 'ribbon', ribbon_point)
    # Pencil in two sewn loops on the outer edge.
    px = .566
    tube([(px, -.205, -.036), (px, .150, -.036)], .0085, 'wood', sides=6)
    tube([(px, .150, -.036), (px, .176, -.036), (px, .184, -.036)], lambda t: .0092 if t < .9 else .006, 'brass', sides=12)
    tube([(px, -.205, -.036), (px, -.236, -.036)], lambda t: .0085 * (1 - .86 * t) + .0005, 'paper', sides=6)
    tube([(px, -.234, -.036), (px, -.243, -.036)], lambda t: .0017 * (1 - .8 * t) + .0002, 'dark', sides=6)
    for y in (-.10, .07):
        tube([(px - .018 + .0285 * (1 - math.cos(TAU * i / 14)) / 2 * 1.2, y, -.036 + .0118 * math.sin(TAU * i / 14)) for i in range(14)],
             .0042, 'suede', sides=6, closed=True)
    # Closing strap hangs open from the left board.
    surface(22, 5, 'dark', lambda u, v: (-.535 - .070 * math.sin(u * math.pi * .55), -.026 + .052 * v,
            -.052 + .042 * math.sin(u * 2.6) - .012 * u), flip=True)
    buckle((-.602, 0, -.026), .064, 'brass', Matrix.Rotation(.45, 4, 'Y'))


# --------------------------------------------------------------------- slate
def slate():
    """Parley board: a salvaged frame holding one sheet. 1.0 x 0.7."""
    finishes()
    w, h = .5, .35
    for y in (-.262, -.131, 0, .131, .262):
        rbox((0, y, -.030), (.985, .1285, .016), .004, 'wood', 2)
    for s in (-1, 1):
        rbox((s * (w + .012), 0, -.012), (.052, .80, .050), .010, 'wood', 3,
             matrix=Matrix.Rotation(math.pi / 2, 4, 'Z') @ Matrix.Diagonal((.80 / .052, .052 / .80, 1, 1)))
        rbox((0, s * (h + .012), -.010), (1.115, .050, .046), .010, 'wood', 3)
        rbox((s * .25, 0, -.046), (.055, .74, .018), .005, 'wood', 2)
    # Forged corner straps wrap both rails.
    for sx in (-1, 1):
        for sy in (-1, 1):
            c = Vector((sx * (w + .010), sy * (h + .010), .0145))
            plate(c + Vector((-sx * .036, 0, 0)), (.128, .040), .010, .006, 'rust', 4)
            plate(c + Vector((0, -sy * .036, .0004)), (.040, .128), .010, .006, 'rust', 4)
            for d in ((0, 0), (-sx * .040, 0), (-sx * .083, 0), (0, -sy * .040), (0, -sy * .083)):
                dome(c + Vector((*d, .003)), .0074, .0052, 'iron', sides=12, rings=4)

    def sheet(u, v):
        x, y = -.470 + .940 * u, .326 - .652 * v
        curl = abs(2 * u - 1) ** 9 * .010 + abs(2 * v - 1) ** 9 * .009
        return x, y, -.0175 + curl + .0016 * math.sin(7 * u + 3 * v)
    surface(44, 32, 'live', sheet, uv=lambda u, v: (u, v), flip=True)
    # Deckled underlay sheets give the page a visible thickness.
    for layer, (dx, dy, turn) in enumerate(((.006, -.004, .010), (-.007, .005, -.014))):
        def under(u, v, dx=dx, dy=dy, t=turn, z=-.0196 - .0016 * layer):
            x, y = -.474 + .948 * u, .330 - .660 * v
            r = .0022 * math.sin(41 * u + layer) * (v in (0, 1)) + .0022 * math.sin(37 * v) * (u in (0, 1))
            return x + dx - t * y + r, y + dy + t * x + r, z
        surface(40, 28, 'paper', under, flip=True)
    for x, y in ((-.448, .303), (.448, .303), (-.448, -.303), (.448, -.303)):
        dome((x, y, -.0135), .0098, .0062, 'brass', sides=14, rings=4)
    # Riveted iron clip and a sewn grip at the top, where a hand takes it.
    plate((0, h + .006, .016), (.300, .074), .014, .010, 'iron', 6)
    tube([(-.128, h - .030, .018), (.128, h - .030, .018)], .0078, 'iron', sides=12)
    for x in (-.120, 0, .120):
        dome((x, h + .010, .0205), .0105, .0068, 'brass', sides=16, rings=4)
    arc = [(.150 * math.cos(math.pi * i / 24), h + .036 + .092 * math.sin(math.pi * i / 24), -.004) for i in range(25)]
    tube(arc, .0125, 'hide', sides=12)
    for i in range(6, 19):
        a, b = Vector(arc[i]), Vector(arc[i + 1])
        d = (b - a).normalized()
        n = Vector((-d.y, d.x, 0))
        c = (a + b) / 2
        tube([c + (n * math.cos(TAU * k / 10) + Vector((0, 0, 1)) * math.sin(TAU * k / 10)) * .0138 + d * (.0075 * k / 10) for k in range(10)],
             .0030, 'wrap', sides=5, closed=True)
    for s in (-1, 1):
        plate((s * .150, h + .030, -.004), (.046, .056), .010, .034, 'dark', 4)
        dome((s * .150, h + .034, .0132), .0082, .0050, 'brass', sides=12, rings=3)
    # Rope lashings and trinkets on the side rails.
    for s in (-1, 1):
        for y in (-.17, .13):
            for k in range(5):
                yy = y + k * .0125
                tube([(s * (w + .012) + .0310 * math.cos(TAU * i / 14), yy + .003 * math.sin(TAU * i / 14 + k), -.012 + .0300 * math.sin(TAU * i / 14))
                      for i in range(14)], .0063, 'wrap', sides=6, closed=True)
    cord = [(.524, -.170, .020), (.556, -.200, .020), (.566, -.245, .014), (.563, -.285, .012)]
    tube(cord, .0030, 'thread', sides=6)
    lathe((.563, -.312, .012), [(.0001, .004), (.012, .004), (.020, .003), (.024, 0), (.020, -.003), (.012, -.004), (.0001, -.004)], 'brass', sides=24)
    # Bevelled shadow gap round the sheet reads as depth at grazing angles.
    for s in (-1, 1):
        tube([(-.480, s * .3345, -.016), (.480, s * .3345, -.016)], .0046, 'dark', sides=6)
        tube([(s * .4825, -.333, -.016), (s * .4825, .333, -.016)], .0046, 'dark', sides=6)


# ---------------------------------------------------------------------- cuff
def cuff():
    """Right forearm bracer. The left one is its mirror image in the engine."""
    finishes(1.5)
    side = 1

    def radius(x):
        return .258 + .088 * side * x

    def polar(x, a, lift):
        r = radius(x) + lift
        return Vector((x, r * math.sin(a), r * math.cos(a)))

    def band(x1, x2, a, b, mat, n=2, sides=72):
        surface(n, sides, mat, lambda u, v: polar(x1 + u * (x2 - x1), TAU * v, a + (b - a) * u), closed_v=True, flip=x1 < x2)
    band(-.500, .500, .004, .004, 'hide', 12, 60)
    # Overlapping hardened plates front and back carry the instruments.
    for roll in (0, math.pi):
        def shell(u, v, r=roll, edge=0.0):
            x, a = -.478 + .956 * u, (v - .5) * 1.78
            rim = min(u, 1 - u, .55 * v, .55 * (1 - v))
            return polar(x, r + a, .0055 + .0105 * min(1, max(0, rim) / .018) + edge)
        surface(30, 26, 'suede' if roll else 'dark', shell, flip=True)
        path = [polar(-.462 + .924 * i / 30, roll + .80, .018) for i in range(31)]
        stitches(path, .0215, .0135, .0024, lift=polar(0, roll + .8, 0).normalized() * .0016)
        path = [polar(-.462 + .924 * i / 30, roll - .80, .018) for i in range(31)]
        stitches(path, .0215, .0135, .0024, lift=polar(0, roll - .8, 0).normalized() * .0016)
    # Two instrument housings. The crystal itself is live art in the engine.
    for x in (-.2344, .2344):
        z = radius(x) + .046  # Clears the arm plate at the wide edge of the taper.
        lathe((x, 0, z), [(.182, .004), (.186, .012), (.194, .0155), (.203, .012), (.208, .002), (.212, -.018), (.219, -.024), (.225, -.045), (.214, -.105)], 'brass', sides=44)
        for i in range(8):
            a = TAU * (i + .5) / 8
            dome((x + .2155 * math.cos(a), .2155 * math.sin(a), z - .0165), .0082, .0072, 'iron', sides=10, rings=3)
        lathe((x, 0, z), [(.172, -.006), (.182, .004)], 'iron', sides=44)

        def lens(u, v, cx=x, cz=z):
            a, r = TAU * v, .1765 * u
            return cx + r * math.cos(a), r * math.sin(a), cz - .006 + .012 * (1 - u * u)
        surface(5, 40, 'live', lens, uv=lambda u, v, cx=x: (cx + .5 + .1765 * u * math.cos(TAU * v),
                (214 - 960 * .1765 * u * math.sin(TAU * v)) / 864))
    # Knurled winder on each housing.
    for x in (-.2344, .2344):
        for i in range(18):
            a = TAU * i / 18
            y = .232
            rbox((x + .0165 * math.cos(a), y, radius(x) + .012 + .0165 * math.sin(a)), (.0040, .020, .0040), .001, 'brass', 1)
        tube([(x, .214, radius(x) + .012), (x, .243, radius(x) + .012)], .0165, 'brass', sides=18)
    # Four pressed seals on the inside of the arm.
    for i in range(4):
        x = (132 + 232 * i) / 960 - .5
        z = -(radius(x) + .030)
        lathe((x, 0, z), [(.0885, .002), (.0915, .009), (.0975, .0105), (.1030, .008), (.1065, -.002), (.1080, -.024), (.1040, -.060)], 'brass', normal=(0, 0, -1), sides=30)

        def seal(u, v, cx=x, cz=z):
            a, r = TAU * v, .0890 * u
            return cx + r * math.cos(a), r * math.sin(a), cz - .0095 + .0075 * u * u
        surface(3, 30, 'live', seal, uv=lambda u, v, cx=x: (cx + .5 + .0890 * u * math.cos(TAU * v),
                (606 + 960 * .0890 * u * math.sin(TAU * v)) / 864), flip=True)
    # Straps pass between the instruments and buckle at the side.
    for x, wide in ((0, .058), (-.452, .044), (.452, .044)):
        surface(3, 60, 'hide', lambda u, v, c=x, w=wide: polar(c + (u - .5) * w, TAU * v,
                .0185 + .0055 * math.sin(math.pi * u)), closed_v=True, flip=True)
        for s in (-1, 1):
            tube([polar(x + s * wide * .5, TAU * i / 48, .0165) for i in range(48)], .0042, 'dark', sides=5, closed=True)
        for a in (1.571, -1.571):
            c = polar(x, a, .030)
            buckle(c, wide * 1.35, 'brass', Matrix.Rotation(-a, 4, 'X'))
            for k in range(1, 4):
                q = polar(x, a + math.copysign(.12 * k + .08, a), .0245)
                dome(q, .0052, .0030, 'iron', normal=q - Vector((x, 0, 0)), sides=8, rings=3)
    # Cross-lacing down both seams.
    for a in (1.571, -1.571):
        for i in range(11):
            x = -.40 + i * .08
            if min(abs(x), abs(abs(x) - .452)) < .034:
                continue
            for s in (-1, 1):
                tube([polar(x + (t / 6 - .5) * .070, a + s * (t / 6 - .5) * .46, .013 + .008 * math.sin(math.pi * t / 6) + .003 * s) for t in range(7)],
                     .0058, 'thread', sides=6)
                dome(polar(x - .036, a + s * .245, .012), .0082, .0040, 'brass', normal=polar(0, a + s * .245, 0), sides=10, rings=3)
    # Rolled rims and a cloth wrap compress onto the arm at either end.
    for s in (-1, 1):
        tube([polar(s * .508, TAU * i / 54, .006) for i in range(54)], .0165, 'dark', sides=7, closed=True)
        tube([polar(s * .536, TAU * i / 54, .003) for i in range(54)], .0085, 'brass', sides=6, closed=True)
        for layer in range(3):
            tube([polar(s * (.556 + .021 * layer + .005 * math.sin(3 * TAU * i / 54 + layer)), TAU * i / 54,
                        -.007 - .0055 * layer + .0024 * math.sin(5 * TAU * i / 54 + 2 * layer)) for i in range(54)],
                 .0150, 'wrap', sides=6, closed=True, squash=.72)
        reach = .242 if s == side else .09
        surface(1, 64, 'skin', lambda u, v, sg=s, r=reach: Vector((sg * (.556 + u * r), *polar(sg * .557, TAU * v, -.024 - .006 * u)[1:])))
        surface(1, 64, 'skin', lambda u, v, sg=s, r=reach: Vector((sg * (.556 + r), *(polar(sg * .557, TAU * v, -.030) * max(u, .001))[1:])))


# ---------------------------------------------------------------------- pack
SPINE = 700 / 1600 - .5
FLAP = .34906585


def pack():
    """Travel pack around the live lining. Lining units are 1600 per width."""
    finishes()

    def put(x, y, z):
        return Vector((x / 1600 - .5, (560 - y) / 1600, z / 1600))
    k = 1 / 1600

    def on_flap(first):
        turn = Matrix.Translation((SPINE, 0, 0)) @ Matrix.Rotation(FLAP, 4, 'Y') @ Matrix.Translation((-SPINE, 0, 0))
        for obj in parts[first:]:
            obj.data.transform(turn)
    # Main body: soft canvas volume that bulges between the leather binding.
    cx, cy = (1165) * k - .5, 0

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
        return cx + (.291 + swell + fold) * x * shrink, cy + (.374 + swell + fold) * y * shrink, -.022 - .235 * depth
    surface(26, 120, 'khaki', bag, closed_v=True)
    surface(8, 120, 'khaki', lambda u, v: Vector(bag(1, v)).lerp(Vector((cx, cy, -.262)), u) + Vector((0, 0, -.010 * math.sin(u * math.pi / 2))), closed_v=True)
    # Leather mouth: padded roll plus piping around the open compartment.
    mouth = rounded_rect(cx, cy, .565, .722, .030, .014, 7)[:-1]
    tube(mouth, .0200, 'hide', sides=12, closed=True)
    tube(rounded_rect(cx, cy, .604, .761, .040, .004, 7)[:-1], .0090, 'suede', sides=8, closed=True)
    outer = rounded_rect(cx, cy, .582, .739, .034, .0315, 7)
    stitches(outer, .0185, .0115, .0019, lift=(0, 0, .0016))
    surface(3, 4 * 8, 'dark', lambda u, v: Vector(rounded_rect(cx, cy, .535 + .02 * u, .690 + .02 * u, .012, .0, 7)[int(v * 32) % 32]) + Vector((0, 0, -.006 + .016 * u)), closed_v=True)
    # Fold-out leaf for worn equipment, hinged on brass at the spine.
    first = len(parts)
    fx = 344 * k - .5
    plate((fx, 0, -.0215), (.462, .738), .030, .032, 'hide', 8)
    plate((fx, 0, -.0060), (.428, .702), .018, .008, 'dark', 6)
    stitches(rounded_rect(fx, 0, .446, .721, .024, -.0055), .0175, .0110, .0019, lift=(0, 0, .0016))
    tube(rounded_rect(fx, 0, .462, .738, .030, -.0215, 7)[:-1], .0072, 'suede', sides=7, closed=True)
    for sy in (-1, 1):
        c = put(26, 560 - sy * 578, -28)
        plate(c, (.060, .060), .014, .040, 'brass', 5)
        for dx, dy in ((.014, .014), (-.014, .014), (.014, -.014)):
            dome(c + Vector((-dx, sy * dy, .020)), .0040, .0028, 'iron', sides=10, rings=3)
    on_flap(first)
    for y in (-.255, -.03, .195):
        tube([(SPINE + .0015, y, .0005), (SPINE + .0015, y + .082, .0005)], .0092, 'brass', sides=14)
        for i in range(5):
            yy = y + .008 + i * .0165
            tube([(SPINE + .0015 + .0098 * math.cos(TAU * j / 12), yy, .0005 + .0098 * math.sin(TAU * j / 12)) for j in range(12)], .0020, 'iron', sides=5, closed=True)
        for s in (-1, 1):
            plate((SPINE + s * .0185, y + .041, -.0055), (.028, .070), .006, .005, 'brass', 4, matrix=Matrix.Rotation(FLAP if s < 0 else 0, 4, 'Y'))
    # Bedroll strapped above the mouth.
    roll = Vector((cx, .412, -.080))
    surface(30, 48, 'canvas', lambda u, v: roll + Vector(((u - .5) * .640, *(Vector((math.sin(TAU * v), math.cos(TAU * v))) *
            (.066 + .0028 * math.sin(5 * TAU * v + 6 * u) + .0045 * math.sin(math.pi * 4 * u) ** 2)))), closed_v=True, flip=True)
    for s in (-1, 1):
        spiral = [roll + Vector((s * .3215, (.064 - .0600 * i / 90) * math.sin(TAU * i / 26), (.064 - .0600 * i / 90) * math.cos(TAU * i / 26))) for i in range(91)]
        tube(spiral, .0050, 'canvas', sides=6)
        surface(4, 40, 'wrap', lambda u, v, sg=s: roll + Vector((sg * .3185, .065 * u * math.sin(TAU * v), .065 * u * math.cos(TAU * v))), closed_v=True)
    for s in (-1, 1):
        x = cx + s * .185
        surface(4, 48, 'hide', lambda u, v, c=x: Vector((c + (u - .5) * .050, roll.y + (.0755 + .003 * math.sin(math.pi * u)) * math.sin(TAU * v),
                roll.z + (.0755 + .003 * math.sin(math.pi * u)) * math.cos(TAU * v))), closed_v=True, flip=True)
        for e in (-1, 1):
            tube([(x + e * .0255, roll.y + .0762 * math.sin(TAU * i / 40), roll.z + .0762 * math.cos(TAU * i / 40)) for i in range(40)], .0032, 'suede', sides=5, closed=True)
        surface(16, 4, 'hide', lambda u, v, c=x: Vector((c + (v - .5) * .046, .352 - .010 * u + .062 * (1 - u), .0355 + .0045 * math.sin(math.pi * u) - .046 * (1 - u) ** 2)), flip=True)
        buckle((x, .372, .034), .058, 'brass')
    # Bellows pocket on the right flank with flap, strap and lacing.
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
    # Side grab loops exactly follow the interactive curve in pack.hpp.
    for hand in (0, 1):
        hx, hy, hz = (1715, 625, 58) if hand else (-74, 625, 58)

        def loop(t):
            lift = min(1, abs(2 * t - 1)) ** 4
            return put(hx + (-76 if hand else 76) * lift, hy - (t - .5) * 434, hz - lift * 56)
        first = len(parts)
        tube([loop(i / 28) for i in range(29)], .0185, 'hide', sides=12)
        for i in range(15):
            c, d = loop(.24 + i * .0372), (loop(.25 + i * .0372) - loop(.23 + i * .0372)).normalized()
            a = d.cross(Vector((0, 0, 1))).normalized()
            b = d.cross(a)
            tube([c + (a * math.cos(TAU * j / 12) + b * math.sin(TAU * j / 12)) * .0196 for j in range(12)], .0048, 'wrap', sides=6, closed=True)
        for t in (0, 1):
            c = loop(t)
            plate(c + Vector((0, 0, -.008)), (.044, .054), .010, .020, 'dark', 5)
            dome(c + Vector((0, 0, .003)), .0095, .0060, 'brass', sides=14, rings=4)
        if not hand:
            on_flap(first)
    # Shoulder straps and padded back panel, seen when the pack is turned.
    for s in (-1, 1):
        x = cx + s * .165
        surface(30, 6, 'hide', lambda u, v, c=x, sg=s: Vector((c + sg * .034 * math.sin(math.pi * u) + (v - .5) * .072, .335 - .640 * u,
                -.268 - .150 * math.sin(math.pi * u) ** .8 - .008 * math.sin(math.pi * v))))
        for e in (-1, 1):
            tube([(x + s * .034 * math.sin(math.pi * i / 30) + e * .036, .335 - .640 * i / 30, -.268 - .150 * math.sin(math.pi * i / 30) ** .8) for i in range(31)], .0048, 'suede', sides=6)
        buckle((x + s * .016, -.215, -.352), .072, 'brass', Matrix.Rotation(-.9, 4, 'X'))
        for y in (.315, -.300):
            plate((x, y, -.262), (.092, .060), .012, .018, 'dark', 5)
    for i in range(5):
        y = -.250 + i * .125
        rbox((cx, y, -.262), (.250, .104, .026), .012, 'canvas', 3)
    # Hung tin cup and rope coil keep the silhouette from reading as a box.
    cup = put(1640, 1080, -170)
    lathe(cup, [(.0001, -.046), (.033, -.044), (.0375, .003), (.0405, .002), (.038, .000), (.034, -.048), (.030, -.052), (.0001, -.052)], 'iron', normal=(.35, -.9, .25), sides=28)
    tube([cup + Vector((.040 + .020 * math.sin(math.pi * i / 10), .012 - .040 * i / 10, .012)) for i in range(11)], .0032, 'iron', sides=6)
    for i in range(6):
        c = put(724, 1010, -210) + Vector((-.012, 0, 0))
        r = .046 - .0012 * i
        tube([c + Vector((-.004 * i, r * math.sin(TAU * j / 28), 1.35 * r * math.cos(TAU * j / 28))) for j in range(28)], .0064, 'thread', sides=6, closed=True)


def case():
    """Merchant's folding strongbox around the same live lining as the pack."""
    finishes()
    k = 1 / 1600
    cx, w, h = 1165 * k - .5, .565, .722

    def on_flap(first):
        turn = Matrix.Translation((SPINE, 0, 0)) @ Matrix.Rotation(FLAP, 4, 'Y') @ Matrix.Translation((-SPINE, 0, 0))
        for obj in parts[first:]:
            obj.data.transform(turn)

    def rivet(x, y, z, mat='iron', r=.0052):
        dome(Vector((x, y, z)), r, r * .62, mat, sides=10, rings=3)
    # Boarded walls. Every plank is separate, so gaps and edges catch light.
    ox, oy, wall, deep = w / 2 + .021, h / 2 + .021, .030, .215
    for i in range(4):
        z = .010 - deep * (i + .5) / 4
        for sx in (-1, 1):
            rbox((cx + sx * ox, 0, z), (wall, h + .070, deep / 4 - .0022), .0045, 'wood', 2, jitter=.0012)
        for sy in (-1, 1):
            rbox((cx, sy * oy, z), (w + .012, wall, deep / 4 - .0022), .0045, 'wood', 2, jitter=.0012)
    for i in range(6):
        rbox((cx + (i - 2.5) * (w + .06) / 6, 0, -.212), ((w + .06) / 6 - .0025, h + .066, .020), .004, 'wood', 2, jitter=.0012)
    # Mitred front rim with a worn iron lip against the lining.
    for sx in (-1, 1):
        rbox((cx + sx * ox, 0, .016), (.038, h + .082, .018), .005, 'wood', 3)
    for sy in (-1, 1):
        rbox((cx, sy * oy, .016), (w + .004, .038, .018), .005, 'wood', 3)
    tube(rounded_rect(cx, 0, w - .004, h - .004, .010, .0235, 4)[:-1], .0052, 'iron', sides=7, closed=True)
    # Iron bands run right round the box and are nailed through each board.
    for y in (-.235, .235):
        for sx in (-1, 1):
            plate((cx + sx * (ox + .0165), y, -.098), (.006, .046), .003, .222, 'rust', 3)
            for i in range(4):
                rivet(cx + sx * (ox + .008), y + .012 * (-1) ** i, .0265 if i == 0 else .0262, 'iron', .0046)
        plate((cx, y, -.2235), (w + .10, .046), .004, .006, 'rust', 3)
    for sx in (-1, 1):
        for sy in (-1, 1):
            c = Vector((cx + sx * (ox - .006), sy * (oy - .006), .0205))
            plate(c, (.074, .074), .010, .011, 'iron', 4)
            for dx, dy in ((.022, .022), (-.022, .022), (.022, -.022)):
                rivet(c.x + sx * dx, c.y + sy * dy, .0265, 'brass', .0056)
    # Lid: a framed panel hinged at the spine, holding the bill or the pockets.
    first = len(parts)
    fx = 344 * k - .5
    for i in range(5):
        rbox((fx + (i - 2) * .0925, 0, -.0225), (.0905, .742, .024), .004, 'wood', 2, jitter=.001)
    for sx in (-1, 1):
        rbox((fx + sx * .2235, 0, -.0095), (.022, .752, .024), .005, 'wood', 3)
    for sy in (-1, 1):
        rbox((fx, sy * .3650, -.0095), (.462, .022, .024), .005, 'wood', 3)
    tube(rounded_rect(fx, 0, .425, .706, .008, .0010, 4)[:-1], .0036, 'iron', sides=6, closed=True)
    for sy in (-1, 1):
        for sx in (-1, 1):
            c = Vector((fx + sx * .2140, sy * .3560, .0025))
            plate(c, (.052, .052), .008, .007, 'brass', 4)
            rivet(c.x + sx * .010, c.y + sy * .010, .0058, 'iron', .0046)
        plate((fx, sy * .235, -.0365), (.470, .040), .004, .006, 'rust', 3)
    on_flap(first)
    # Strap hinges.
    for y in (-.270, -.02, .230):
        tube([(SPINE + .0015, y, .0005), (SPINE + .0015, y + .078, .0005)], .0090, 'iron', sides=14)
        for i in range(4):
            yy = y + .012 + i * .018
            tube([(SPINE + .0015 + .0096 * math.cos(TAU * j / 12), yy, .0005 + .0096 * math.sin(TAU * j / 12)) for j in range(12)],
                 .0018, 'rust', sides=5, closed=True)
        for s in (-1, 1):
            plate((SPINE + s * .0185, y + .039, -.0050), (.028, .062), .005, .005, 'rust', 4,
                  matrix=Matrix.Rotation(FLAP if s < 0 else 0, 4, 'Y'))
    # Rope loops exactly follow the interactive curve in pack.hpp.
    def put(x, y, z):
        return Vector((x / 1600 - .5, (560 - y) / 1600, z / 1600))
    for hand in (0, 1):
        hx, hy, hz = (1715, 625, 58) if hand else (-74, 625, 58)

        def loop(t):
            lift = min(1, abs(2 * t - 1)) ** 4
            return put(hx + (-76 if hand else 76) * lift, hy - (t - .5) * 434, hz - lift * 56)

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
        if not hand:
            on_flap(first)
    # Top edge: hasp and padlock left open, a carrying bar, and a coin purse.
    top = oy + wall / 2
    for s in (-1, 1):
        plate((cx + s * .115, top + .004, -.090), (.034, .010), .003, .060, 'iron', 3)
    bar = [Vector((cx + .115 * math.cos(math.pi * (1 - i / 24)), top + .006 + .052 * math.sin(math.pi * i / 24) ** .5, -.090)) for i in range(25)]
    tube(bar, .0078, 'iron', sides=10)
    tube(bar[6:19], .0118, 'hide', sides=12)
    hasp = Vector((cx + .225, top - .020, .030))
    plate(hasp, (.034, .078), .006, .006, 'iron', 4)
    tube([hasp + Vector((.013 * math.cos(math.pi * i / 12), -.030 + .022 * math.sin(math.pi * i / 12), .006)) for i in range(13)], .0034, 'brass', sides=7)
    rbox(hasp + Vector((0, -.048, .007)), (.036, .032, .014), .005, 'brass', 3)
    rivet(hasp.x, hasp.y - .050, hasp.z + .0145, 'dark', .0040)
    purse = Vector((cx - .235, top + .030, -.070))
    lathe(purse, [(.0001, -.034), (.026, -.032), (.040, -.014), (.041, .004), (.030, .022), (.014, .032), (.012, .037), (.020, .046), (.017, .047)],
          'suede', normal=(0, 1, .12), sides=30)
    tube([purse + Vector((.0145 * math.cos(TAU * j / 16), .035, .0145 * math.sin(TAU * j / 16) + .004)) for j in range(16)], .0030, 'thread', sides=6, closed=True)


# ------------------------------------------------------------------- baking
def bake(name, output, size):
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'  # Quick at these sizes and independent of GPU load.
    scene.cycles.use_denoising = False
    if scene.world is None:
        scene.world = bpy.data.worlds.new('world')
    engine = [o for o in parts if not o.data.materials[0].get('gear')]
    baked = [o for o in parts if o.data.materials[0].get('gear')]
    bpy.ops.object.select_all(action='DESELECT')
    for o in baked:
        for layer in list(o.data.uv_layers):
            o.data.uv_layers.remove(layer)
        o.select_set(True)
    bpy.context.view_layer.objects.active = baked[0]
    bpy.ops.object.join()
    body = bpy.context.view_layer.objects.active
    for o in engine:
        o.hide_render = o.data.materials[0].name == 'skin'
    body.data.uv_layers.new(name='atlas')
    stage(f'joined {len(body.data.polygons)} faces')
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(62), island_margin=1.6 / size, area_weight=0.2, scale_to_bounds=False)
    stage('projected')
    bpy.ops.uv.select_all(action='SELECT')
    bpy.ops.uv.average_islands_scale()
    bpy.ops.uv.pack_islands(margin=2.2 / size, rotate=True)
    bpy.ops.object.mode_set(mode='OBJECT')

    stage('unwrapped')
    image = bpy.data.images.new('bake', size, size, alpha=False, float_buffer=True)
    image.colorspace_settings.name = 'Non-Color'
    for mat in body.data.materials:
        node = mat.node_tree.nodes.new('ShaderNodeTexImage')
        node.image = image
        mat.node_tree.nodes.active = node

    def route(key):
        for mat in body.data.materials:
            s, links = sockets[mat.name], mat.node_tree.links
            if key is None:
                links.new(s['bsdf'].outputs[0], s['out'].inputs['Surface'])
            else:
                links.new(s[key], s['emit'].inputs['Color'])
                links.new(s['emit'].outputs[0], s['out'].inputs['Surface'])

    def run(kind, samples, key=None, **options):
        route(key)
        scene.cycles.samples = samples
        bpy.ops.object.bake(type=kind, margin=6, use_clear=True, **options)
        stage(f'baked {kind} {key}')
        data = np.empty(size * size * 4, dtype=np.float32)
        image.pixels.foreach_get(data)
        return data.reshape(size, size, 4)[::-1, :, :3].copy()  # top row first
    color = run('EMIT', 12, 'color')
    data = run('EMIT', 4, 'data')
    normal = run('NORMAL', 6, None, normal_space='OBJECT')
    scene.world.light_settings.distance = .09
    shade = run('AO', 40, None)[:, :, :1]

    def triangles(obj, live):
        mesh = obj.data
        mesh.calc_loop_triangles()
        n = len(mesh.loop_triangles)
        loops = np.empty(n * 3, np.int32)
        mesh.loop_triangles.foreach_get('loops', loops)
        owner = np.empty(n, np.int32)
        mesh.loop_triangles.foreach_get('material_index', owner)
        corner = np.empty(len(mesh.loops), np.int32)
        mesh.loops.foreach_get('vertex_index', corner)
        co = np.empty(len(mesh.vertices) * 3, np.float32)
        mesh.vertices.foreach_get('co', co)
        uv = np.zeros((len(mesh.loops), 2), np.float32)
        layer = mesh.uv_layers.get('live' if live else 'atlas')
        if layer:
            flat = np.empty(len(mesh.loops) * 2, np.float32)
            layer.data.foreach_get('uv', flat)
            uv = flat.reshape(-1, 2)
        points = co.reshape(-1, 3)[corner[loops]].reshape(n, 3, 3)
        coords = uv[loops].reshape(n, 3, 2)
        if not live:
            coords = np.stack([coords[..., 0], 1 - coords[..., 1]], -1)
        names = np.array([m.name for m in mesh.materials])[owner]
        return points, coords, names
    groups = [triangles(body, False)] + [triangles(o, True) for o in engine]
    points, coords, names = (np.concatenate([g[i] for g in groups]) for i in range(3))
    np.savez(output, points=points, coords=coords, names=names.astype('U16'),
             color=color, data=data, normal=normal, shade=shade)
    counts = {str(k): int((names == k).sum()) for k in sorted(set(names))}
    print(f'GEAR {name}: {len(points)} triangles, {size}px', counts)


def main():
    name, output, *rest = sys.argv[sys.argv.index('--') + 1:]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    if name not in BUILDERS:
        raise SystemExit('Unknown asset ' + name)
    plain('live')
    plain('skin')
    BUILDERS[name]()
    stage('modelled')
    bake(name, output, int(rest[0]) if rest else 2048)


BUILDERS = {'book': book, 'slate': slate, 'cuff': cuff, 'pack': pack, 'case': case}
if __name__ == '__main__':
    main()
