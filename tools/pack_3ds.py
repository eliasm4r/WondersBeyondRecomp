import struct
import sys
from pathlib import Path

MAGIC = b"PP2PAK1\n"
UNIT = 32
SKIPPED = ("Movie/",)


def disc_files(fst):
    count = struct.unpack_from(">I", fst, 8)[0]
    names = count * 12
    folders = [("", count)]
    for index in range(1, count):
        while index >= folders[-1][1] and len(folders) > 1:
            folders.pop()
        kind_name, first, second = struct.unpack_from(">III", fst, index * 12)
        start = names + (kind_name & 0xFFFFFF)
        name = fst[start:fst.index(b"\0", start)].decode("shift_jis")
        if kind_name >> 24:
            folders.append((folders[-1][0] + name + "/", second))
        else:
            yield folders[-1][0] + name, first, second


def pack(extracted, output):
    files = [entry for entry in disc_files((extracted / "sys" / "fst.bin").read_bytes()) if entry[2] and not entry[0].startswith(SKIPPED)]
    files.sort(key=lambda entry: entry[1])
    at = -(-(len(MAGIC) + 4 + 8 * len(files)) // UNIT)
    table = []
    for _, offset, size in files:
        table.append(struct.pack(">II", offset, at))
        at += -(-size // UNIT)
    with open(output, "wb") as out:
        out.write(MAGIC + struct.pack(">I", len(files)) + b"".join(table))
        for path, _, size in files:
            data = (extracted / "files" / path).read_bytes()
            if len(data) != size:
                sys.exit(f"{path}: {len(data)} bytes, the disc says {size}")
            out.write(b"\0" * (-out.tell() % UNIT) + data)
    print(f"{len(files)} files, {out_size(output)} MB")


def out_size(path):
    return round(path.stat().st_size / 1e6)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: pack_3ds.py <extracted disc> <sd>/pokepark2/game/extracted/files.pak")
    pack(Path(sys.argv[1]), Path(sys.argv[2]))
