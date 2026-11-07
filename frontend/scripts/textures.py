#!/usr/bin/env python3
"""Paints the block textures of the site into public/textures, the output is committed."""
import pathlib
import random
import struct
import zlib

OUT = pathlib.Path(__file__).parent.parent / "public" / "textures"
SIZE = 16


def png(path, width, height, pixels):
    raw = bytearray()

    for y in range(height):
        raw.append(0)
        for x in range(width):
            raw.extend(pixels[y][x])

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def speckle(palette, weights, seed, width=SIZE, height=SIZE):
    rng = random.Random(seed)

    return [[(*rng.choices(palette, weights)[0], 255) for _ in range(width)] for _ in range(height)]


def block(name, palette, weights, seed):
    png(OUT / f"{name}.png", SIZE, SIZE, speckle(palette, weights, seed))


GRASS = [(106, 170, 72), (92, 152, 60), (120, 186, 84), (80, 136, 54)]
GRASS_WEIGHTS = [5, 4, 2, 1]
DIRT = [(128, 88, 58), (112, 76, 50), (142, 100, 68), (98, 66, 44)]
DIRT_WEIGHTS = [5, 4, 2, 1]
STONE = [(124, 126, 130), (112, 114, 118), (136, 138, 142), (100, 102, 106)]
STONE_WEIGHTS = [5, 4, 2, 1]

block("grass", GRASS, GRASS_WEIGHTS, 1)
block("dirt", DIRT, DIRT_WEIGHTS, 2)
block("stone", STONE, STONE_WEIGHTS, 3)
