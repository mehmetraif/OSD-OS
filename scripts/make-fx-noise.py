#!/usr/bin/env python3
"""The background effects' noise (assets/images/fx-noise.png), made here.

The clouds, the seas, the nebula, the aurora and the stardust (shaders/bg-*.frag)
are made of noise, which worked out for every pixel of every frame would cost
a Raspberry Pi's GPU more than it has. They read it from this picture, which
repeats without a seam:

- red: a value of its own at every pixel. A shader reads it between the pixels
  as value noise in the plane;
- green: red's, taken from a fixed step to the side (STEP). Read together the
  two are two slices, one above the other, of a noise in space: a shader steps
  on by STEP for every slice up (noise3() in shaders/bg-clouds.frag);
- blue: a few octaves of value noise added up (fbm), which one reading gives.

Run it again after changing the numbers below; it needs Python 3 alone, and
writes the file in place.

    python3 scripts/make-fx-noise.py
"""
import os
import random
import struct
import zlib

SIZE = 128
# How far to the side a slice's next one lies, as the shaders step.
STEP = (37, 17)
# Cells across the picture of blue's first octave, doubled at each next one.
CELLS = 4
OCTAVES = 5
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "assets", "images", "fx-noise.png")


def smooth(t):
    return t * t * (3 - 2 * t)


def fbm(rng):
    """The octaves added up, tiling, stretched to the whole of 0 to 1."""
    out = [[0.0] * SIZE for _ in range(SIZE)]
    for octave in range(OCTAVES):
        cells, weight = CELLS << octave, 0.5 ** octave
        grid = [[rng.random() for _ in range(cells)] for _ in range(cells)]
        for y in range(SIZE):
            fy = y * cells / SIZE
            iy, ty = int(fy), smooth(fy % 1)
            above, below = grid[iy % cells], grid[(iy + 1) % cells]
            for x in range(SIZE):
                fx = x * cells / SIZE
                ix, tx = int(fx), smooth(fx % 1)
                left, right = ix % cells, (ix + 1) % cells
                top = above[left] + (above[right] - above[left]) * tx
                bottom = below[left] + (below[right] - below[left]) * tx
                out[y][x] += weight * (top + (bottom - top) * ty)
    low = min(min(row) for row in out)
    high = max(max(row) for row in out)
    return [[(v - low) / (high - low) for v in row] for row in out]


def chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))


def main():
    rng = random.Random(240)
    red = [[rng.randrange(256) for _ in range(SIZE)] for _ in range(SIZE)]
    blue = fbm(rng)
    rows = bytearray()
    for y in range(SIZE):
        rows.append(0)
        for x in range(SIZE):
            rows += bytes((red[y][x], red[(y + STEP[1]) % SIZE][(x + STEP[0]) % SIZE], round(blue[y][x] * 255)))
    with open(OUT, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n")
        out.write(chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0)))
        out.write(chunk(b"IDAT", zlib.compress(bytes(rows), 9)))
        out.write(chunk(b"IEND", b""))


if __name__ == "__main__":
    main()
