# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the original VR gear with Blender and pack it for the renderer.

python tools/build_gear.py [asset ...] [--size 2048] [--blender PATH]

Writes build/Release/gear/<asset>.okg. Assets are generated output: the model
source is tools/gear_blender.py. Without them the plugin uses built-in shapes.
"""
import argparse
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ('book', 'slate', 'cuff', 'pack', 'case')
# Mesh Y is stored in units of panel height, as in gear_mesh.hpp.
ASPECT = {'book': 1440 / 960, 'slate': 1400 / 980, 'cuff': 2.25, 'pack': 1600 / 1120, 'case': 1600 / 1120}
MAGIC = b'OKG1'


def find_blender(explicit=None):
    choices = [explicit, os.environ.get('BLENDER'), shutil.which('blender'),
               'D:/SteamLibrary/steamapps/common/Blender/blender.exe',
               'C:/Program Files (x86)/Steam/steamapps/common/Blender/blender.exe']
    choices += sorted(map(str, Path('C:/Program Files/Blender Foundation').glob('*/blender.exe')), reverse=True)
    for path in choices:
        if path and Path(path).is_file():
            return str(path)
    raise SystemExit('Blender was not found. Pass --blender PATH.')


def srgb(linear):
    linear = np.clip(linear, 0, 1)
    return np.where(linear <= .0031308, linear * 12.92, 1.055 * linear ** (1 / 2.4) - .055)


def morton(points):
    """Spatial order keeps the ray-test batches compact."""
    center = points.mean(1)
    low, high = center.min(0), center.max(0)
    cell = ((center - low) / np.maximum(high - low, 1e-6) * 1023).astype(np.uint64)
    code = np.zeros(len(cell), np.uint64)
    for bit in range(10):
        for axis in range(3):
            code |= ((cell[:, axis] >> np.uint64(bit)) & np.uint64(1)) << np.uint64(3 * bit + axis)
    return np.argsort(code, kind='stable')


def tag(name):
    if name == 'live':
        return 0
    if name == 'skin':
        return 1
    if name.startswith('tab') and name[3:].isdigit():
        return 240 + int(name[3:])
    return 247


def mip_chain(rgba):
    """BC3 levels down to 4x4, averaged in float."""
    out = []
    level = rgba.astype(np.float32)
    while True:
        image = Image.fromarray(np.clip(level + .5, 0, 255).astype(np.uint8), 'RGBA')
        data = io.BytesIO()
        image.save(data, 'DDS', pixel_format='DXT5')
        out.append(data.getvalue()[128:])
        if level.shape[0] <= 4:
            return out
        level = (level[::2, ::2] + level[1::2, ::2] + level[::2, 1::2] + level[1::2, 1::2]) / 4


def pack(name, source, destination):
    with np.load(source) as raw:
        points, coords, names = raw['points'], raw['coords'], raw['names']
        color, data, normal, shade = raw['color'], raw['data'], raw['normal'], raw['shade']
    if not (np.isfinite(points).all() and np.isfinite(coords).all()):
        raise ValueError(name + ': non-finite geometry')
    order = morton(points)
    points, coords, names = points[order], coords[order], names[order]
    count = len(points) * 3
    vertex = np.zeros(count, dtype=[('p', '<f4', 3), ('uv', '<f4', 2), ('c', '<u4'), ('m', '<f4', 2)])
    p = points.reshape(-1, 3) * np.array([1, ASPECT[name], 1], np.float32)
    vertex['p'] = p
    tags = np.repeat(np.array([tag(n) for n in names], np.uint32), 3)
    vertex['c'] = (tags << 24) | np.where(tags > 1, 0xffffff, 0).astype(np.uint32)
    flat = coords.reshape(-1, 2)
    live = tags == 0
    vertex['uv'][live] = flat[live]
    vertex['m'][~live] = flat[~live]
    size = color.shape[0]
    occlusion = np.clip(shade, 0, 1) ** .85
    albedo = np.concatenate([srgb(color * (.22 + .78 * occlusion)), np.clip(data[..., :1], 0, 1)], -1) * 255
    surface = np.concatenate([np.clip(normal, 0, 1), np.clip(data[..., 1:2], 0, 1)], -1) * 255
    first, second = mip_chain(albedo), mip_chain(surface)
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_suffix('.tmp')
    with temporary.open('wb') as out:
        out.write(struct.pack('<4s4I', MAGIC, count, size, len(first), 0))
        out.write(vertex.tobytes())
        for level in first + second:
            out.write(level)
    temporary.replace(destination)
    print(f'{destination.name}: {count // 3} triangles, {size}px, {destination.stat().st_size / 1e6:.1f} MB')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('assets', nargs='*')
    parser.add_argument('--size', type=int, choices=(512, 1024, 2048), default=2048)
    parser.add_argument('--blender')
    parser.add_argument('--output', type=Path, default=ROOT / 'build' / 'Release' / 'gear')
    args = parser.parse_args()
    unknown = set(args.assets) - set(ASSETS)
    if unknown:
        parser.error('unknown asset: ' + ', '.join(sorted(unknown)))
    blender = find_blender(args.blender)
    with tempfile.TemporaryDirectory(prefix='okvr-gear-') as scratch:
        for name in args.assets or ASSETS:
            raw = Path(scratch) / (name + '.npz')
            run = subprocess.run([blender, '-b', '-t', str(max(1, (os.cpu_count() or 2) // 2)), '--factory-startup', '-P', str(ROOT / 'tools' / 'gear_blender.py'),
                                  '--', name, str(raw), str(args.size)], capture_output=True, text=True, errors='replace')
            if run.returncode or not raw.is_file():
                sys.stderr.write(run.stdout[-3000:] + run.stderr[-3000:])
                raise SystemExit(f'Blender could not build {name}')
            print(next((line for line in run.stdout.splitlines() if line.startswith('GEAR ')), name))
            pack(name, raw, args.output / (name + '.okg'))
            raw.unlink()


if __name__ == '__main__':
    main()
