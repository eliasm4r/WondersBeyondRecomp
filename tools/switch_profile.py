"""Summarises samples-*.bin from a Switch 1 performance diagnostic: python tools/switch_profile.py samples.bin matching.elf"""
import argparse
import bisect
import collections
import struct
import subprocess

RECORD = struct.Struct("<IBBBB10i")
MAGIC = b"WPSAMP1\n"
THREADS = ("game", "graphics")


def load_symbols(nm, elf):
    symbols = []
    for line in subprocess.run([nm, "-C", "--defined-only", elf], check=True, capture_output=True, text=True).stdout.splitlines():
        address, kind, name = line.split(" ", 2)
        if kind in "tTwW":
            symbols.append((int(address, 16), name.replace("(anonymous namespace)::", "").split("(")[0]))
    symbols.sort()
    return symbols


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("samples")
    parser.add_argument("elf")
    parser.add_argument("--nm", default="/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm")
    parser.add_argument("--start", type=float, default=0, help="first second kept")
    parser.add_argument("--end", type=float, default=1e9)
    parser.add_argument("--top", type=int, default=25)
    options = parser.parse_args()

    symbols = load_symbols(options.nm, options.elf)
    addresses = [address for address, _ in symbols]
    anchor = next(address for address, name in symbols if name == "wp_switch_profiler_anchor")

    def name_of(offset, is_return):
        index = bisect.bisect_right(addresses, anchor + offset - (4 if is_return else 0)) - 1
        return symbols[index][1] if index >= 0 else "?"

    with open(options.samples, "rb") as file:
        data = file.read()
    if not data.startswith(MAGIC):
        raise SystemExit("not a sample file")
    body = data[len(MAGIC):]
    body = body[:len(body) // RECORD.size * RECORD.size]

    leaf = collections.defaultdict(collections.Counter)
    inside = collections.defaultdict(collections.Counter)
    stacks = collections.defaultdict(collections.Counter)
    totals = collections.Counter()
    for ms, thread, boosted, count, _, *frames in RECORD.iter_unpack(body):
        if not options.start <= ms / 1000 <= options.end or count == 0:
            continue
        names = [name_of(offset, i > 0) for i, offset in enumerate(frames[:count])]
        totals[thread, boosted] += 1
        leaf[thread][names[0]] += 1
        # The link register repeats the caller or is stale, so only the walked frames count as callers.
        chain = [names[0]] + names[2:]
        inside[thread].update(set(chain))
        stacks[thread][" < ".join(chain[:7])] += 1

    for thread, label in enumerate(THREADS):
        total = totals[thread, 0] + totals[thread, 1]
        print(f"== {label} thread: {total} samples ({totals[thread, 1]} boosted)")
        for title, table in (("innermost function", leaf), ("function and what it calls", inside), ("stack", stacks)):
            print(f"-- by {title}")
            for name, hits in table[thread].most_common(options.top):
                print(f"  {100 * hits / total:5.1f}%  {name}")


if __name__ == "__main__":
    main()
