#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
"""Reproduce the bounded source-reference comparisons in geometry-audit.json.

Optional audit dependency: svgelements==1.9.6. This is not needed to build Qbitra.
Styling, clipping, filters and rendered-pixel equality are outside this check.
"""

import hashlib
import io
import json
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET

try:
    from svgelements import Arc, Close, Line, Path as SvgPath, Shape, SVG
except ImportError:
    sys.exit('Install the optional audit dependency: python -m pip install svgelements==1.9.6')

ROOT = Path(__file__).resolve().parents[1]


def geometry(data):
    kinds, points = [], []
    for shape in SVG.parse(io.BytesIO(data), on_error='raise').elements():
        if not isinstance(shape, Shape):
            continue
        for segment in SvgPath(shape):
            if isinstance(segment, (Close, Line)) and segment.start == segment.end:
                continue
            kinds.append('Line' if isinstance(segment, Close) else type(segment).__name__)
            if isinstance(segment, Arc):
                values = [segment.point(t) for t in (0.25, 0.5, 0.75, 1)]
            else:
                values = [getattr(segment, name) for name in ('control1', 'control2', 'control', 'end')
                          if hasattr(segment, name)]
            points.extend((point.x, point.y) for point in values)
    return kinds, points


def check(record):
    target = (ROOT / record['target']).read_bytes()
    mode = record['mode']
    if mode == 'original-primitives':
        allowed = {'svg', 'path', 'circle', 'rect', 'line', 'polyline', 'polygon', 'ellipse', 'g'}
        if any(node.tag.rsplit('}', 1)[-1] not in allowed for node in ET.fromstring(target).iter()):
            raise ValueError('Unexpected element in primitive construction')
        return
    if mode == 'generated-ico':
        reserved, kind, count = struct.unpack_from('<HHH', target)
        if (reserved, kind, count) != (0, 1, 9):
            raise ValueError('Unexpected ICO frame inventory')
        for i, size in enumerate((16, 20, 24, 32, 40, 48, 64, 128, 256)):
            width, height, _, _, planes, depth, length, offset = struct.unpack_from('<BBBBHHII', target, 6 + 16 * i)
            if (width or 256, height or 256, planes, depth) != (size, size, 1, 32):
                raise ValueError('Unexpected ICO frame dimensions')
            if offset + length > len(target) or target[offset:offset + 8] != b'\x89PNG\r\n\x1a\n':
                raise ValueError('Invalid PNG-compressed ICO frame')
        return
    source = (ROOT / record['source_file']).read_bytes()
    if hashlib.sha256(source).hexdigest() != record['source_sha256']:
        raise ValueError('Source reference hash changed')
    if mode == 'recolor-only':
        for old, new in record['recolors'].items():
            source = source.replace(old.encode(), new.encode())
        if source != target:
            raise ValueError('Recolored source bytes differ')
        return
    if mode == 'pinned-source-adaptation':
        # These adaptations retain the original primitive attributes and path
        # strings. The shield has one explicitly recorded primitive cutout.
        tags = {'path', 'rect', 'line', 'polyline', 'polygon', 'circle', 'ellipse'}
        def shapes(data):
            return [n for n in ET.fromstring(data).iter() if n.tag.rsplit('}', 1)[-1] in tags]
        a, b = shapes(source), shapes(target)
        if len(a) != len(b):
            raise ValueError('Source adaptation shape count differs')
        for old, new in zip(a, b):
            if old.tag != new.tag:
                raise ValueError('Source adaptation shape type differs')
            for key, value in old.attrib.items():
                if key in {'style', 'fill', 'stroke', 'stroke-width'}:
                    continue
                expected = value + record.get('extra_path_suffix', '') if key == 'd' else value
                if new.get(key) != expected:
                    raise ValueError('Source geometry changed: ' + key)
        return
    if mode != 'affine-segments':
        raise ValueError('Unknown comparison mode: ' + mode)
    a, b = geometry(source), geometry(target)
    if a[0] != b[0] or len(a[1]) != len(b[1]) or not a[1]:
        raise ValueError('Source segment structure differs')
    transform = record['affine_xy']
    delta = max(abs(p[axis] * transform[axis][0] + transform[axis][1] - q[axis])
                for p, q in zip(a[1], b[1]) for axis in (0, 1))
    if delta > record['tolerance']:
        raise ValueError(f'Coordinate delta {delta} exceeds {record["tolerance"]}')


def main():
    audit = json.loads((ROOT / 'third_party/artwork/geometry-audit.json').read_text(encoding='utf-8'))
    for record in audit['files']:
        try:
            check(record)
        except (OSError, ValueError, KeyError, ET.ParseError, struct.error) as error:
            sys.exit(record['target'] + ': ' + str(error))
    print(f'Artwork source-reference checks passed: {len(audit["files"])} files. '
          'Historical download versions and excluded rendering properties are not certified.')


if __name__ == '__main__':
    main()
