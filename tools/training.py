#!/usr/bin/env python3
"""The counts of a training build (WP_TRAINING=collect): which code of the game runs often.

    python3 tools/training.py pack logs/training-<name>.bin <folder of the training build> [switch/training.bin]
    python3 tools/training.py unpack switch/training.bin <output folder> <version of the compiler> [<folder of the source>]

The console writes one file with the counters of every source file, each after the name it had on the computer that built
it. pack keeps those that counted anything, named by their place in the build folder. CMake calls unpack for
WP_TRAINING=use: the compiler wants a file for each source file, with # for every / in its name, and it refuses counts from
any other version than its own. Between two versions of the same number (16.1 and 16.2) only that mark differs. Whether the
counts fit is decided function by function in any case.

The compiler finds a function's counts by a label made from its name. For a function that only its own file can call, the name of that
file goes into the label too, with the folder the source is in. pack keeps the names of these functions, which the compiler lists in a
.gcno file next to each object, and unpack makes the labels for the folder the source is in now."""
import argparse
import hashlib
import struct
import zlib
from pathlib import Path

FILE_NAME = 0x6763666E  # "gcfn"
DATA = 0x67636461  # "gcda"
SUMMARY = 0xA1000000
MARK = b"WPTRAIN1"
FUNCTION = 0x01000000
NAMES = "names"  # One line for each function whose label depends on the folder: file of counts, label, source file, name.
# What the console does not write: how many runs were counted, and the highest count. Without them the compiler does not use
# the counts at all and does not say so. With them it takes for busy whatever ran at least a ten thousandth of the highest
# count. The real one comes from a loop that waits and would make nearly everything idle. This one asks for a hundred times in
# five minutes: the counts are from one area, and what is rare there may be busy in another.
RUNS = 1
HIGHEST = 1_000_000


def word(data, at):
    return struct.unpack_from("<I", data, at)[0]


def checksum(text, value=0):
    """The compiler's: CRC-32 with the highest bit first, over the text and the zero behind it."""
    for byte in text.encode() + b"\0":
        value ^= byte << 24
        for _ in range(8):
            value = (value << 1 ^ 0x04C11DB7 if value & 0x80000000 else value << 1) & 0xFFFFFFFF
    return value


def label(name, source=None, place=None):
    """How the compiler finds the counts of a function; with its source file and the file of counts if only that file can call it."""
    value = checksum(place, checksum(name, checksum(source))) if source else checksum(name)
    return value & 0x7FFFFFFF or 1


def records(counts):
    """Yields (where the function's record is, where the next one is) for each function in a file of counts."""
    at = 28 if word(counts, 16) == SUMMARY else 16
    start = None
    while tag := word(counts, at):
        size = max(struct.unpack_from("<i", counts, at + 4)[0], 0)
        if tag == FUNCTION:
            if start is not None:
                yield start, at
            start = at if size else None
        at += 8 + size
    if start is not None:
        yield start, at


def listed(file):
    """Yields (label, source file, name) for each function in a .gcno file."""
    data = file.read_bytes()

    def text(at):
        length = word(data, at)
        return data[at + 4:at + 4 + length].split(b"\0")[0].decode(), at + 4 + length

    _, at = text(16)
    at += 4
    while at + 8 <= len(data):
        tag, size = word(data, at), word(data, at + 4)
        if tag == FUNCTION and size:
            name, after = text(at + 20)
            yield word(data, at + 8), text(after + 4)[0], name
        at += 8 + size


def names_in(folder, place, counts, root):
    """The lines about one file of counts, from the .gcno file in the folder of the build."""
    file = folder / (place + ".gcno")
    if not file.is_file():
        return []
    wanted = {word(counts, start + 8) for start, _ in records(counts)}
    lines = []
    for found, source, name in listed(file):
        if found in wanted and source.startswith(root + "/") and found == label(name, source, place) != label(name):
            lines.append(f"{place}\t{found:08x}\t{source[len(root) + 1:]}\t{name}")
    return lines


def relabel(counts, place, lines, root):
    known = {}
    for line in lines:
        where, found, source, name = line.split("\t")
        if where == place:
            known[int(found, 16)] = label(name, f"{root}/{source}", place)
    counts = bytearray(counts)
    for start, _ in records(counts):
        if new := known.get(word(counts, start + 8)):
            struct.pack_into("<I", counts, start + 8, new)
    return bytes(counts)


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
    root = str(Path(__file__).resolve().parent.parent)
    files = {}
    names = []
    empty = 0
    for name, counts, counted in split(options.counts.read_bytes()):
        if not name.startswith(prefix):
            raise SystemExit(f"{name} does not come from {prefix}")
        if not counted:
            empty += 1
            continue
        files[name[len(prefix):]] = counts
        names += names_in(options.build, name[len(prefix):].removesuffix(".gcda"), counts, root)
    if not files:
        raise SystemExit("nothing was counted")
    write_packed(options.output, files, names)
    print(f"{options.output}: {len(files)} files with counts, {len(names)} names, {options.output.stat().st_size // 1024} KB; {empty} without any")


def packed_files(file):
    """The files of counts in a packed file by name, and the lines about functions whose label depends on the folder."""
    packed = file.read_bytes()
    if not packed.startswith(MARK):
        raise SystemExit(f"{file} is not a file of counts")
    data = zlib.decompress(packed[len(MARK):])
    files = {}
    at = 0
    while at < len(data):
        name_size, size = struct.unpack_from("<II", data, at)
        at += 8 + name_size + size
        files[data[at - size - name_size:at - size].decode()] = data[at - size:at]
    return files, files.pop(NAMES, b"").decode().splitlines()


def write_packed(file, files, names):
    listing = {**files, NAMES: "\n".join(names).encode()}
    file.write_bytes(MARK + zlib.compress(b"".join(struct.pack("<II", len(name.encode()), len(data)) + name.encode() + data for name, data in listing.items()), 9))


def compiler_of(file):
    """The first number of the compiler's version that a packed file of counts fits, for example 16."""
    data = zlib.decompress(file.read_bytes()[len(MARK):])
    version = data[8 + word(data, 0):][4:8][::-1].decode()  # B61* for 16.1
    return (ord(version[0]) - ord("A")) * 10 + int(version[1])


def unpack(options):
    files, lines = packed_files(options.packed)
    major, minor = (int(number) for number in options.version.split(".")[:2])
    version = f"{chr(ord('A') + major // 10)}{major % 10}{minor}*".encode()[::-1]
    options.output.mkdir(parents=True, exist_ok=True)
    names = set()
    everything = hashlib.sha256()
    for path, counts in files.items():
        name = path.replace("/", "#")
        if options.source:
            counts = relabel(counts, path.removesuffix(".gcda"), lines, options.source.rstrip("/"))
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
    command.add_argument("source", nargs="?")
    command.set_defaults(run=unpack)
    options = parser.parse_args()
    options.run(options)


if __name__ == "__main__":
    main()
