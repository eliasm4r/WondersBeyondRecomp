import struct
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "recompiler"))
import lz11

ARCHIVE_MAGIC = 0x55AA382D
PICTURE_MAGIC = 0x0020AF30
BLOCKS = {0: (8, 8), 1: (8, 4), 2: (8, 4), 3: (4, 4), 4: (4, 4), 5: (4, 4), 6: (4, 4), 8: (8, 8), 9: (8, 4), 14: (8, 8)}


def archive_files(path):
    data = path.read_bytes()
    if data[0] == 0x11:
        data = lz11.decompress(data)
    if struct.unpack_from(">I", data)[0] != ARCHIVE_MAGIC:
        raise ValueError(f"{path} is not an archive")
    count = struct.unpack_from(">I", data, 0x28)[0]
    names = 0x20 + count * 12
    files = {}
    for i in range(1, count):
        head, start, size = struct.unpack_from(">3I", data, 0x20 + i * 12)
        if head >> 24 == 0:
            at = names + (head & 0xFFFFFF)
            files[data[at:data.index(b"\0", at)].decode()] = data[start:start + size]
    return files


def rgb565(v):
    r, g, b = v >> 11, v >> 5 & 63, v & 31
    return r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2, 255


def rgb5a3(v):
    if v & 0x8000:
        return tuple((v >> s & 31) << 3 | (v >> s & 31) >> 2 for s in (10, 5, 0)) + (255,)
    a = v >> 12 & 7
    return tuple((v >> s & 15) * 17 for s in (8, 4, 0)) + (a << 5 | a << 2 | a >> 1,)


def grey(v, a=255):
    return v, v, v, a


COLORS = {0: lambda v: grey(v & 255, v >> 8), 1: rgb565, 2: rgb5a3}


def compressed_block(data, at):
    first, second, bits = struct.unpack_from(">HHI", data, at)
    a, b = rgb565(first), rgb565(second)
    if first > second:
        colors = [a, b, tuple((5 * p + 3 * q) >> 3 for p, q in zip(a, b)), tuple((3 * p + 5 * q) >> 3 for p, q in zip(a, b))]
    else:
        middle = tuple((p + q) >> 1 for p, q in zip(a, b))
        colors = [a, b, middle, middle[:3] + (0,)]
    return [colors[bits >> (30 - 2 * i) & 3] for i in range(16)]


def picture(data, index=0):
    magic, count, table = struct.unpack_from(">3I", data)
    if magic != PICTURE_MAGIC or index >= count:
        raise ValueError("not a picture")
    header, colors = struct.unpack_from(">2I", data, table + 8 * index)
    height, width, kind, start = struct.unpack_from(">HHII", data, header)
    if kind not in BLOCKS:
        raise ValueError(f"picture format {kind}")
    palette = []
    if colors:
        entries, _, how, at = struct.unpack_from(">HHII", data, colors)
        palette = [COLORS[how](v) for v in struct.unpack_from(f">{entries}H", data, at)]
    across, down = BLOCKS[kind]
    size = 64 if kind == 6 else 32
    pixels = [(0, 0, 0, 0)] * (width * height)
    at = start
    for top in range(0, height, down):
        for left in range(0, width, across):
            if kind in (0, 8):
                values = [v for byte in data[at:at + size] for v in (byte >> 4, byte & 15)]
                cells = [grey(v * 17, v * 17) if kind == 0 else palette[v] for v in values]
            elif kind in (1, 9):
                cells = [grey(v, v) if kind == 1 else palette[v] for v in data[at:at + size]]
            elif kind == 2:
                cells = [grey((v & 15) * 17, (v >> 4) * 17) for v in data[at:at + size]]
            elif kind == 6:
                block = data[at:at + size]
                cells = [(block[2 * i + 1], block[32 + 2 * i], block[33 + 2 * i], block[2 * i]) for i in range(16)]
            elif kind == 14:
                cells = [None] * 64
                for part in range(4):
                    for i, color in enumerate(compressed_block(data, at + 8 * part)):
                        cells[(part // 2 * 4 + i // 4) * 8 + part % 2 * 4 + i % 4] = color
            else:
                cells = [COLORS[kind - 3](v) for v in struct.unpack_from(">16H", data, at)]
            at += size
            for i, color in enumerate(cells):
                x, y = left + i % across, top + i // across
                if x < width and y < height:
                    pixels[y * width + x] = color
    result = Image.new("RGBA", (width, height))
    result.putdata(pixels)
    return result
