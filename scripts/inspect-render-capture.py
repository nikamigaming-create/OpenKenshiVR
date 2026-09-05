# SPDX-License-Identifier: GPL-3.0-or-later
#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Inspect private GPU diagnostic buffers; these are NOT submitted-eye images."""
import json
import pathlib
import sys
import numpy as np
from PIL import Image, ImageDraw

root = pathlib.Path(sys.argv[1])
formats = {27: (np.uint8, 4), 28: (np.uint8, 4), 29: (np.uint8, 4),
           87: (np.uint8, 4), 91: (np.uint8, 4), 10: (np.float16, 4),
           16: (np.float32, 2), 34: (np.float16, 2), 41: (np.float32, 1),
           39: (np.float32, 1), 54: (np.float16, 1), 56: (np.uint16, 1), 26: (np.uint32, 1)}
tiles = []
stats = []
metadata_files = [p for p in root.glob('*.json') if p.name.split('-')[0].isdigit()]
for meta in sorted(metadata_files, key=lambda p: (int(p.name.split('-')[0]), p.name)):
    info = json.loads(meta.read_text())
    raw = meta.with_suffix('.raw')
    if info['format'] not in formats or not raw.exists() or not meta.stem.endswith('-0'):
        continue
    dtype, channels = formats[info['format']]
    data = np.fromfile(raw, np.uint8).reshape(info['height'], info['row_pitch'])
    data = np.ascontiguousarray(data[:, :info['width'] * channels * np.dtype(dtype).itemsize])
    data = data.view(dtype).reshape(info['height'], info['width'], channels)
    if info['format'] == 26:  # Positive mini-floats: R11 G11 B10, bias 15.
        packed = data[:, :, 0]
        data = np.stack([((packed & 2047) << 4).astype(np.uint16).view(np.float16),
                         (((packed >> 11) & 2047) << 4).astype(np.uint16).view(np.float16),
                         (((packed >> 22) & 1023) << 5).astype(np.uint16).view(np.float16)], axis=2)
        channels = 3
    data = data.astype(np.float32)
    if dtype == np.uint8:
        data /= 255
    elif dtype == np.uint16:
        data /= 65535
    if info['format'] in (87, 91):
        data = data[:, :, [2, 1, 0, 3]]
    finite = data[np.isfinite(data)]
    stats.append({'name': meta.stem, **info,
                  'min': float(finite.min()) if finite.size else None,
                  'max': float(finite.max()) if finite.size else None,
                  'mean': float(finite.mean()) if finite.size else None,
                  'nonfinite': int((~np.isfinite(data)).sum())})
    rgb = data[:, :, :3] if channels >= 3 else np.repeat(data[:, :, :1], 3, axis=2)
    rgb = np.nan_to_num(rgb)
    img = Image.fromarray((np.clip(rgb, 0, 1) * 255).astype(np.uint8))
    img.save(meta.with_suffix('.png'))
    img.thumbnail((320, 180))
    tile = Image.new('RGB', (320, 210), '#242424')
    tile.paste(img, (0, 0))
    ImageDraw.Draw(tile).text((4, 184), meta.stem + f" fmt={info['format']}", fill='white')
    tiles.append(tile)
if tiles:
    sheet = Image.new('RGB', (1280, ((len(tiles) + 3) // 4) * 210), '#101010')
    for index, tile in enumerate(tiles):
        sheet.paste(tile, ((index % 4) * 320, (index // 4) * 210))
    sheet.save(root / 'intermediate-buffers.png')
(root / 'buffer-stats.json').write_text(json.dumps(stats, indent=2))
print(json.dumps({'directory': str(root), 'buffers': len(tiles), 'stats': stats}, indent=2))
