#!/usr/bin/env python3
"""Converts the PPM files of tests/preview.c to PNG with the standard library only: ppm2png.py <file.ppm>..."""
import struct
import sys
import zlib
from pathlib import Path


def read_ppm(path):
    data = path.read_bytes()
    fields, at = [], 0
    while len(fields) < 4:
        while data[at:at + 1].isspace():
            at += 1
        start = at
        while not data[at:at + 1].isspace():
            at += 1
        fields.append(data[start:at])
    if fields[0] != b'P6' or fields[3] != b'255':
        raise ValueError(f'{path}: not a binary 8-bit PPM')
    width, height = int(fields[1]), int(fields[2])
    pixels = data[at + 1:at + 1 + width * height * 3]
    if len(pixels) != width * height * 3:
        raise ValueError(f'{path}: truncated')
    return width, height, pixels


def chunk(kind, body):
    return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body) & 0xFFFFFFFF)


def write_png(path, width, height, pixels):
    stride = width * 3
    raw = b''.join(b'\x00' + pixels[y * stride:(y + 1) * stride] for y in range(height))
    png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')
    path.write_bytes(png)


def main(args):
    if not args:
        print(__doc__, file=sys.stderr)
        return 2
    for name in args:
        source = Path(name)
        width, height, pixels = read_ppm(source)
        write_png(source.with_suffix('.png'), width, height, pixels)
        source.unlink()
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
