#!/usr/bin/env python3
"""Carries the addresses this project uses from the European version of the game to the American one.

    python3 tools/carry_version.py <dtk> <European main.dol> <American main.dol> report
    python3 tools/carry_version.py <dtk> <European main.dol> <American main.dol> carry
    python3 tools/carry_version.py <dtk> <European main.dol> <American main.dol> counts <European localized code> <American localized code>

<dtk> is decomp-toolkit (https://github.com/encounter/decomp-toolkit), version 1.8.4 like for the function list. It takes both programs
apart and names every address the code refers to. Two functions are the same here if all their instructions are, constants and
offsets included, and only the addresses they refer to differ. What a pair of them refers to in the same place is the same thing in both
versions; all these references have to agree with each other, or nothing is carried over.

carry makes everything in game/usa from what the European version has: the lists in analysis/, addresses.h and the addresses in game.toml.
It also looks through the code both versions share; an address in there has to be the same in both. It stops at an address it has no proof
for. A busy function or a direct call that has no counterpart is left out and named: these lists are only about speed.

counts makes switch/training-usa.bin from switch/training.bin (tools/training.py), where the names of the translated functions contain
their addresses. The localized code is what a build makes in game/localized."""
import argparse
import bisect
import collections
import csv
import difflib
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "recompiler"))

import dol as dol_module
import training

INSTRUCTION = re.compile(r"/\* ([0-9A-F]{8}) [0-9A-F]{8}  ([0-9A-F ]{11}) \*/\t(.*)")
OPERAND = re.compile(r'("[^"]+"|\.L_[0-9A-F]{8}|[A-Za-z_@$][\w.$@]*?)(\+0x[0-9a-fA-F]+)?(@ha|@h|@l|@sda21)?(?=[,()\s]|$)')
SYMBOL = re.compile(r"(\S+) = (\S*?):?0x([0-9A-Fa-f]+); // type:(\w+)(?: size:0x([0-9A-Fa-f]+))?")
ADDRESS = re.compile(r"\b(0x|f_)(8[0-9a-fA-F]{7})(?![0-9a-fA-F])")
# What native functions reach by its distance from one of the two registers that point to the small data areas.
DISTANCE = re.compile(r"(c\.r\[(?P<register>2|13)\] \+ |\b(?P<name>k\w+) = |\blayout\.(?P<field>aux_return)\[\d\] = )(?P<number>-?0x[0-9a-fA-F]+)")
DISTANCES = {"kMatrixZero": 2, "kMatrixOne": 2, "kLightWritten": 2, "kReverbZero": 2, "kReverbOne": 2, "kLateScale": 2, "kCrosstalkScale": 2,
             "kObjectManager": 13, "kManager": 13, "kClampTable": 13, "aux_return": 13}
DISTANCES_BACK = {"kManagerOffset": 13, "kReactionSystem": 13, "kRemoteConnected": 13, "kBackMaskOffset": 2, "kConfirmMaskOffset": 2}
ADDRESSES = """// Where the American version of the game (S2LE01) has what this project's own code uses: all that differs between the versions.
// Made from game/eur/addresses.h by tools/carry_version.py; do not change it by hand.
"""
TRANSLATED = re.compile(r"^((?:static |\[\[[^\]]*\]\] )*[\w:]+) ((?:t|f|f_hooked|t_hooked)_([0-9a-f]{8})\w*)\((.*?)\) \{\n((?s:.*?))^\}", re.M)
ADDRESS_IN_NAME = re.compile(r"[0-9a-f]{8}")
MENTIONED = re.compile(r"\b(?:t|f|f_hooked|t_hooked)_[0-9a-f]{8}\w*")
PARAMETERS = {"uint32_t": "j", "double": "d", "wp::Cpu&": "RN2wp3CpuE"}
Translated = collections.namedtuple("Translated", "name address kind label uses")
PLACE = "game/CMakeFiles/pokepark2_code.dir/localized/"
BAND = 250  # How far apart, counted in functions, two versions of a function may be in their lists.

Instruction = collections.namedtuple("Instruction", "address text references")
Object = collections.namedtuple("Object", "address size section")


class Program:
    def __init__(self, dtk, path, folder):
        self.dol = dol_module.load(path)
        folder.mkdir()
        (folder / "main.dol").write_bytes(Path(path).read_bytes())
        (folder / "config.yml").write_text("object: main.dol\nsymbols: symbols.txt\nsplits: splits.txt\n")
        subprocess.run([str(Path(dtk).resolve()), "dol", "split", "config.yml", "out"], cwd=folder, check=True, stdout=subprocess.DEVNULL)
        self.symbols = {}
        self.listed = {}
        self.objects = []
        for line in (folder / "symbols.txt").read_text().splitlines():
            if match := SYMBOL.match(line):
                address, size = int(match[3], 16), int(match[5] or "0", 16)
                self.symbols[match[1]] = address
                if match[4] == "function":
                    self.listed[address] = size
                elif match[4] == "object":
                    self.objects.append(Object(address, size, match[2]))
        self.objects.sort()
        self.functions = {}
        for file in sorted((folder / "out" / "asm").glob("*.s")):
            self.read(file)
        self.starts = sorted(self.functions)

    def read(self, file):
        current = None
        for line in file.read_text().splitlines():
            if line.startswith(".fn "):
                current = []
            elif line.startswith(".endfn"):
                if current:
                    self.functions[current[0].address] = current
                current = None
            elif current is not None and (match := INSTRUCTION.match(line)):
                current.append(self.instruction(int(match[1], 16), match[3].split(" /*")[0].rstrip()))

    def instruction(self, address, text):
        references = []

        def replace(match):
            name = match[1].strip('"')
            if name.startswith(".L_"):
                target = int(name[3:], 16)
            elif name in self.symbols:
                target = self.symbols[name]
            elif re.search(r"_8[0-9A-F]{7}$", name):  # Several things of the same name get their address added.
                target = int(name[-8:], 16)
            else:
                return match[0]
            references.append((match[3] or "", target + int(match[2] or "0", 16)))
            return "#" + (match[3] or "")

        name, _, operands = text.partition(" ")
        return Instruction(address, name + " " + OPERAND.sub(replace, operands), tuple(references))

    def end(self, start):
        return start + 4 * len(self.functions[start])

    def small_data(self):
        """Where registers 2 and 13 point, from __init_registers."""
        found = {}
        for at in range(self.symbols["__init_registers"], self.symbols["__init_registers"] + 0x100, 8):
            high, low = struct.unpack(">2I", self.bytes_at(at + 4, 8))  # lis and ori
            register = high >> 21 & 31
            if high >> 26 == 15 and low >> 26 == 24 and register in (2, 13) and low >> 21 & 31 == register:
                found[register] = (high & 0xFFFF) << 16 | low & 0xFFFF
        if len(found) != 2:
            raise SystemExit("__init_registers does not look as expected")
        return found

    def around(self, address):
        """The function an address lies in, or None."""
        index = bisect.bisect_right(self.starts, address) - 1
        return self.starts[index] if index >= 0 and address < self.end(self.starts[index]) else None

    def shape(self, start):
        """Everything about a function that is not an address elsewhere."""
        end = self.end(start)
        return tuple((i.text, tuple(target - start for kind, target in i.references if not kind and start <= target < end)) for i in self.functions[start])

    def object_at(self, address):
        index = bisect.bisect_right(self.objects, (address, float("inf"), "")) - 1
        found = self.objects[index] if index >= 0 else None
        return found if found and found.address <= address < found.address + max(found.size, 1) else None

    def bytes_at(self, address, size):
        for section in self.dol.sections:
            if section.address <= address and address + size <= section.address + section.size:
                offset = section.file_offset + address - section.address
                return self.dol.data[offset:offset + size]
        return None

    def holds(self, address):
        """Whether a number can be an address in the program or its variables."""
        first = min(section.address for section in self.dol.sections)
        last = max([section.address + section.size for section in self.dol.sections] + [self.dol.bss_address + self.dol.bss_size])
        return first <= address < last


def pair(one, other):
    """The same functions in both programs: the common ones in the order of the addresses, the longest list there is."""
    a, b = one.starts, other.starts
    left = [hash(one.shape(start)) for start in a]
    right = [hash(other.shape(start)) for start in b]
    width = 2 * BAND + 1
    before = [0] * (width + 2)
    steps = []
    for i, shape in enumerate(left):
        now = [0] * (width + 2)
        step = bytearray(width + 2)
        weight = len(one.functions[a[i]]) + 1
        for k in range(width):
            j = i + k - BAND
            best, way = (before[k + 2], 1) if before[k + 2] >= now[k] else (now[k], 2)
            if 0 <= j < len(b) and right[j] == shape and before[k + 1] + weight >= best:
                best, way = before[k + 1] + weight, 3
            now[k + 1], step[k + 1] = best, way
        before = now
        steps.append(step)
    pairs = {}
    i, k = len(a) - 1, min(len(b) - len(a) + BAND, width - 1)
    while i >= 0 and 0 <= k < width:
        way = steps[i][k + 1]
        if way == 3:
            pairs[a[i]] = b[i + k - BAND]
        if way in (1, 3):
            i -= 1
        if way == 1:
            k += 1
        elif way == 2:
            k -= 1
        elif way == 0:
            break
    return pairs


class Map:
    def __init__(self, one, other):
        self.one, self.other = one, other
        self.same = pair(one, other)
        for start, counterpart in self.same.items():
            if one.shape(start) != other.shape(counterpart):
                raise SystemExit(f"{start:#x} and {counterpart:#x} are not the same after all")
        self.changed = self.neighbours()
        self.targets = collections.defaultdict(collections.Counter)
        for start, counterpart in self.same.items():
            end = one.end(start)
            for x, y in zip(one.functions[start], other.functions[counterpart]):
                for (kind, target), (_, there) in zip(x.references, y.references):
                    if kind or not start <= target < end:
                        self.targets[target][there] += 1
        unsure = [hex(target) for target, there in self.targets.items() if len(there) > 1]
        unsure += [hex(target) for target, there in self.targets.items() if target in self.same and self.same[target] not in there]
        if unsure:
            raise SystemExit(f"{len(unsure)} addresses have more than one counterpart: {', '.join(unsure[:10])}")
        self.known = {target: next(iter(there)) for target, there in self.targets.items()}
        self.order = sorted(target for target in self.known if one.object_at(target))

    def neighbours(self):
        """Functions that differ, between the same neighbours in both programs and of the same size."""
        firsts = sorted(self.same)
        seconds = [self.same[start] for start in firsts]
        groups = collections.defaultdict(lambda: ([], []))
        for start in self.one.starts:
            if start not in self.same:
                groups[bisect.bisect(firsts, start)][0].append(start)
        taken = set(seconds)
        for start in self.other.starts:
            if start not in taken:
                groups[bisect.bisect(seconds, start)][1].append(start)
        self.unpaired = []
        changed = {}
        for left, right in groups.values():
            if len(left) == len(right) and all(len(self.one.functions[x]) == len(self.other.functions[y]) for x, y in zip(left, right)):
                changed.update(zip(left, right))
            else:
                self.unpaired.append((left, right))
        return changed

    def code(self, address):
        start = self.one.around(address)
        return self.same[start] + address - start if start in self.same else None

    def data(self, address):
        if address in self.known:
            return self.known[address]
        thing = self.one.object_at(address)
        if not thing:
            return None
        if thing.address in self.known:
            base = self.known[thing.address]
        else:
            # Nothing in the code names it, only a table does. Its neighbours have to be equally far away on both sides and the contents the same.
            index = bisect.bisect(self.order, thing.address)
            around = {self.known[target] - target for target in self.order[max(index - 3, 0):index + 3]}
            contents = self.one.bytes_at(thing.address, thing.size)
            if len(around) != 1 or contents is None:
                return None
            base = thing.address + around.pop()
            if self.other.bytes_at(base, thing.size) != contents:
                return None
        there = self.other.object_at(base)
        return base + address - thing.address if there == Object(base, thing.size, thing.section) else None

    def find(self, address):
        return self.code(address) if self.one.around(address) is not None else self.data(address)


def report(mapping):
    one, other = mapping.one, mapping.other
    total = sum(map(len, one.functions.values()))
    same = sum(len(one.functions[start]) for start in mapping.same)
    print(f"functions {len(one.listed)} and {len(other.listed)}, instructions {total} and {sum(map(len, other.functions.values()))}")
    print(f"the same but for addresses: {same / total:.2%} of the instructions; {len(mapping.known)} addresses they refer to, no contradiction")
    groups = [([start], [there]) for start, there in mapping.changed.items()] + mapping.unpaired
    for left, right in sorted(groups):
        print("differs:", " ".join(map(hex, left)) or "nothing", "->", " ".join(map(hex, right)) or "nothing")
        x = [i for start in left for i in one.functions[start]]
        y = [i for start in right for i in other.functions[start]]
        for way, a, b, c, d in difflib.SequenceMatcher(None, [i.text for i in x], [i.text for i in y], autojunk=False).get_opcodes():
            if way != "equal":
                for sign, part in (("-", x[a:b]), ("+", y[c:d])):
                    for i in part:
                        print(f"    {sign} {i.address:08x} {i.text} {' '.join(hex(target) for _, target in i.references)}".rstrip())


def rows(path):
    with open(path, newline="") as handle:
        return list(csv.DictReader(handle))


def write(path, header, lines):
    path.write_text("\n".join([header] + lines) + "\n")
    print(f"{path.name}: {len(lines)}")


def carry(mapping):
    missing = []

    def proven(address, where):
        found = mapping.find(address)
        if found is None:
            missing.append(f"{address:#x} ({where})")
            return address
        return found

    lists = ROOT / "game" / "analysis"
    output = ROOT / "game" / "usa" / "analysis"
    write(output / "dol_functions.csv", "address,size", [f"{address:#010x},{size}" for address, size in sorted(mapping.other.listed.items())])
    for name in ("symbols.csv", "hook_functions.csv", "native_functions.csv"):
        write(output / name, "address,name", [f"{proven(int(row['address'], 16), name):#010x},{row['name']}" for row in rows(lists / name)])

    left_out = []
    busy = []
    for word in (lists / "hot_functions.txt").read_text().split():
        found = mapping.code(int(word, 16)) or mapping.changed.get(int(word, 16))
        busy.append(f"{found:08x}") if found else left_out.append(word)
    (output / "hot_functions.txt").write_text("\n".join(busy) + "\n")
    print(f"hot_functions.txt: {len(busy)}, without a counterpart: {' '.join(left_out) or 'none'}")
    left_out = []
    calls = []
    for row in rows(lists / "direct_calls.csv"):
        found = [mapping.code(int(row[key], 16)) for key in ("return_address", "target")]
        calls.append("{:#010x},{:#010x}".format(*found)) if all(found) else left_out.append(row["return_address"])
    write(output / "direct_calls.csv", "return_address,target", calls)
    print(f"  without a counterpart: {' '.join(left_out) or 'none'}")

    programs = []
    for row in rows(lists / "dsp_ucode.csv"):
        offset, size = int(row["dol_offset"], 16), int(row["size"], 16)
        contents = mapping.one.dol.data[offset:offset + size]
        if mapping.other.dol.data.count(contents) != 1:
            missing.append(f"the sound program {row['name']}")
        programs.append(f"{row['name']},{mapping.other.dol.data.find(contents):x},{row['size']},{row['checksum']}")
    write(output / "dsp_ucode.csv", "name,dol_offset,size,checksum", programs)

    here, there = mapping.one.small_data(), mapping.other.small_data()

    def carried(text, where):
        def replace(match):
            address = int(match[2], 16)
            if not mapping.one.holds(address):
                return match[0]
            found = f"{proven(address, where):x}"
            return match[1] + (found.upper() if match[2] != match[2].lower() else found)

        def replace_distance(match):
            name = match["name"] or match["field"]
            register = int(match["register"] or DISTANCES.get(name) or DISTANCES_BACK.get(name) or 0)
            if not register:
                return match[0]
            sign = -1 if name in DISTANCES_BACK else 1
            number = int(match["number"], 16)
            distance = sign * (number - (1 << 32) if number >= 1 << 31 else number)
            found = sign * (proven(here[register] + distance, where) - there[register])
            word = f"{found & 0xFFFFFFFF:08x}" if number >= 1 << 31 else f"{abs(found):x}"
            return match[1] + ("-" if found < 0 and number < 1 << 31 else "") + "0x" + (word.upper() if re.search("[A-F]", match["number"]) else word)

        return DISTANCE.sub(replace_distance, ADDRESS.sub(replace, text))

    text = carried((ROOT / "game" / "eur" / "addresses.h").read_text(encoding="utf-8"), "addresses.h")
    text = re.sub(r"(?:^//.*\n)+(?=namespace)", lambda match: ADDRESSES, text, count=1, flags=re.M)
    (ROOT / "game" / "usa" / "addresses.h").write_text(text, encoding="utf-8")
    # The American file keeps the lines above the first heading: its name and disc.
    file = ROOT / "game" / "usa" / "game.toml"
    names = file.read_text(encoding="utf-8").partition("\n[")[0]
    file.write_text(names + "\n[" + carried((ROOT / "game" / "game.toml").read_text(encoding="utf-8").partition("\n[")[2], "game.toml"), encoding="utf-8")
    different = []
    for file in sorted([*(ROOT / "game").glob("*.cpp"), *(ROOT / "game").glob("*.h")]):
        for number, line in enumerate(file.read_text(encoding="utf-8").splitlines(), 1):
            code = line.partition("//")[0]
            if carried(code, file.name) != code:
                different.append(f"{file.name}:{number}: {code.strip()}")
    if missing:
        raise SystemExit("no proof for: " + ", ".join(missing))
    if different:
        raise SystemExit("not the same in both versions, so these belong into game/eur/addresses.h:\n" + "\n".join(different))


def translated(folder):
    """The functions of the translated code by file."""
    found = {}
    for file in sorted(folder.glob("dol_*.cpp")):
        functions = []
        for words, name, address, parameters, body in TRANSLATED.findall(file.read_text()):
            kinds = "".join(PARAMETERS[re.sub(r"\[\[.*?\]\] ", "", each.strip()).split(" ")[0]] for each in parameters.split(",") if each) or "v"
            static = "static " in words
            full = f"_Z{'L' if static else ''}{len(name)}{name}{kinds}"
            # The translated code gives each function a file name of its own (#line), so that the label does not depend on where it is.
            found_by = training.label(full, name, PLACE + file.stem) if static else training.label(full)
            functions.append(Translated(name, int(address, 16), (words, kinds), found_by, set(MENTIONED.findall(body))))
        found[file.stem] = functions
    return found


def counts(mapping, options):
    files, names = training.packed_files(ROOT / "switch" / "training.bin")
    ours, theirs = translated(options.source), translated(options.target)
    back = {there: here for here, there in {**mapping.same, **mapping.changed}.items()}
    kinds = {function.name: function.kind for functions in ours.values() for function in functions}

    def name_there(function):
        start = mapping.other.around(function.address)  # The recompiler makes functions of its own out of some parts.
        here = back[start] + function.address - start if start in back else None
        return function.name.replace(f"{function.address:08x}", f"{here:08x}") if here else None

    # Which branches of a function the compiler counts depends on what it knows about the functions called there. It is not the same in both
    # versions if the recompiler took a number for the address of a function in one of them, or if the function itself is another one. What
    # it puts into its callers before counting are small functions, so that two steps are enough.
    other = {function.name for functions in theirs.values() for function in functions if kinds.get(name_there(function)) != function.kind or mapping.one.around(int(ADDRESS_IN_NAME.search(name_there(function))[0], 16)) in mapping.changed}
    for _ in range(2):
        other |= {function.name for functions in theirs.values() for function in functions if function.uses & other}
    known = {}
    shared = {}
    for stem, functions in ours.items():
        data = files.pop(f"{PLACE}{stem}.gcda", None)
        if data is None:
            continue
        labels = {function.label: function for function in functions}
        shared[stem] = [data[:16]]
        for start, end in training.records(data):
            function = labels.get(training.word(data, start + 8))
            if function:
                known[function.name] = data[start:end]
            else:
                shared[stem].append(data[start:end])  # From a header.
    start = next(iter(shared.values()))[0]
    used = 0
    for stem, functions in theirs.items():
        head, *parts = shared.get(stem, [start])
        for function in functions:
            data = known.get(name_there(function))
            if data and function.name not in other:
                parts.append(data[:8] + struct.pack("<I", function.label) + data[12:])
                used += 1
        if parts:
            files[f"{PLACE}{stem}.gcda"] = head + b"".join(parts) + bytes(4)
    output = ROOT / "switch" / "training-usa.bin"
    training.write_packed(output, files, names)
    print(f"counts of {used} functions of {len(known)}, {len(files)} files: {output}; {len(other)} functions are left out as different")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("dtk")
    parser.add_argument("one", type=Path)
    parser.add_argument("other", type=Path)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("report")
    commands.add_parser("carry")
    command = commands.add_parser("counts")
    command.add_argument("source", type=Path)
    command.add_argument("target", type=Path)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        mapping = Map(Program(options.dtk, options.one, Path(folder) / "one"), Program(options.dtk, options.other, Path(folder) / "other"))
    if options.command == "report":
        report(mapping)
    elif options.command == "carry":
        carry(mapping)
    else:
        counts(mapping, options)


if __name__ == "__main__":
    main()
