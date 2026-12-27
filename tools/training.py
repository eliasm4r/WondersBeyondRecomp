#!/usr/bin/env python3
"""The counts of a training build (WP_TRAINING=collect): which code of the game runs often.

    python3 tools/training.py pack logs/training-<name>.bin <folder of the training build> [switch/training.bin]
    python3 tools/training.py unpack switch/training.bin <output folder> <version of the compiler>

The console writes one file with the counters of every source file, each after the name it had on the computer that built
it. pack keeps those that counted anything, named by their place in the build folder. CMake calls unpack for
WP_TRAINING=use: the compiler wants a file for each source file, with # for every / in its name, and it refuses counts from
any other version than its own. Between two versions of the same number (16.1 and 16.2) only that mark differs. Whether the
counts fit is decided function by function in any case."""
import argparse
import hashlib
import struct
import zlib
from pathlib import Path

FILE_NAME = 0x6763666E  # "gcfn"
DATA = 0x67636461  # "gcda"
SUMMARY = 0xA1000000
MARK = b"WPTRAIN1"
# What the console does not write: how many runs were counted, and the highest count. Without them the compiler does not use
# the counts at all and does not say so. With them it takes for busy whatever ran at least a ten thousandth of the highest
# count. The real one comes from a loop that waits and would make nearly everything idle. This one asks for a hundred times in
# five minutes: the counts are from one area, and what is rare there may be busy in another.
RUNS = 1
HIGHEST = 1_000_000


def word(data, at):
    return struct.unpack_from("<I", data, at)[0]


def split(data):
    """Yields (name, counts file, whether anything was counted)."""
    at = 0
    while at < len(data):
        if word(data, at) != FILE_NAME:
            raise SystemExit(f"no file name at byte {at}: the file is damaged")
        length = word(data, at + 8)  # After the magic number and the version of the compiler.
        name = data[at + 12:at + 12 + length].split(b"\0")[0].decode()
        at += 12 + length
        start = at
        if word(data, at) != DATA:
            raise SystemExit(f"{name}: no counts")
        at += 16  # Magic number, version, stamp, checksum.
        counted = False
        while tag := word(data, at):
            size = struct.unpack_from("<i", data, at + 4)[0]
            at += 8
            if size > 0:  # A negative size stands for that many zeros, which are not stored.
                counted = counted or (tag >> 16) == 0x01A1 and any(data[at:at + size])
                at += size
        at += 4
        yield name, data[start:at], counted


def pack(options):
    prefix = str(options.build.resolve()) + "/"
    parts = []
    empty = 0
    for name, counts, counted in split(options.counts.read_bytes()):
        if not name.startswith(prefix):
            raise SystemExit(f"{name} does not come from {prefix}")
        if not counted:
            empty += 1
            continue
        path = name[len(prefix):].encode()
        parts.append(struct.pack("<II", len(path), len(counts)) + path + counts)
    if not parts:
        raise SystemExit("nothing was counted")
    options.output.write_bytes(MARK + zlib.compress(b"".join(parts), 9))
    print(f"{options.output}: {len(parts)} files with counts, {options.output.stat().st_size // 1024} KB; {empty} without any")


def compiler_of(file):
    """The first number of the compiler's version that a packed file of counts fits, for example 16."""
    data = zlib.decompress(file.read_bytes()[len(MARK):])
    version = data[8 + word(data, 0):][4:8][::-1].decode()  # B61* for 16.1
    return (ord(version[0]) - ord("A")) * 10 + int(version[1])


def unpack(options):
    packed = options.packed.read_bytes()
    if not packed.startswith(MARK):
        raise SystemExit(f"{options.packed} is not a file of counts")
    data = zlib.decompress(packed[len(MARK):])
    major, minor = (int(number) for number in options.version.split(".")[:2])
    version = f"{chr(ord('A') + major // 10)}{major % 10}{minor}*".encode()[::-1]
    options.output.mkdir(parents=True, exist_ok=True)
    at = 0
    names = set()
    everything = hashlib.sha256()
    while at < len(data):
        name_size, size = struct.unpack_from("<II", data, at)
        at += 8
        name = data[at:at + name_size].decode().replace("/", "#")
        counts = data[at + name_size:at + name_size + size]
        at += name_size + size
        if counts[6:8] != version[2:]:
            raise SystemExit(f"the counts come from version {counts[4:8][::-1].decode()} of the compiler, not {options.version}")
        summary = b"" if word(counts, 16) == SUMMARY else struct.pack("<IiII", SUMMARY, 8, RUNS, HIGHEST)
        counts = counts[:4] + version + counts[8:16] + summary + counts[16:]
        target = options.output / name
        names.add(name)
        everything.update(name.encode() + counts)
        if not target.exists() or target.read_bytes() != counts:
            target.write_bytes(counts)
    for old in options.output.glob("*.gcda"):
        if old.name not in names:
            old.unlink()
    stamp = options.output / "stamp"  # Everything compiled with the counts depends on it.
    if not stamp.exists() or stamp.read_text() != everything.hexdigest():
        stamp.write_text(everything.hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(required=True)
    command = commands.add_parser("pack")
    command.add_argument("counts", type=Path)
    command.add_argument("build", type=Path)
    command.add_argument("output", type=Path, nargs="?", default=Path(__file__).resolve().parent.parent / "switch" / "training.bin")
    command.set_defaults(run=pack)
    command = commands.add_parser("unpack")
    command.add_argument("packed", type=Path)
    command.add_argument("output", type=Path)
    command.add_argument("version")
    command.set_defaults(run=unpack)
    options = parser.parse_args()
    options.run(options)


if __name__ == "__main__":
    main()
