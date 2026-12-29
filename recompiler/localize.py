"""Keeps guest registers in local variables inside translated functions that call nothing.

The translated code reads and writes every guest register through the Cpu structure. A function that calls no other
function can copy the registers it uses into locals, work on those, and copy them back when it returns or polls for
interrupts; the compiler then keeps them in processor registers. The register save and restore helpers of the guest
compiler (_savegpr_N, _restgpr_N) are written out in place first, since most larger functions call only those.

Floating point registers known to hold single precision values are computed with in single precision, which gives the same
results without the conversions, in every function. Loops that only count (the guest's cache flushes) become one step.

Comparison results that are only read by the function that made them stay in local variables too, one per relation, so that a
comparison and its branch become the two instructions they were in the guest.

Memory accesses relative to the stack pointer or the small data areas skip the check for device registers, and writes to
the graphics pipe go straight to it.

--hot names a text file with one address per line: functions that ran often in a recording from the console. The linker
puts them next to each other, so that the processor finds more of them in its caches.

--calls names a CSV file (return_address,target): calls through a pointer that nearly always reached the same function in a
recording from the console. They compare the pointer with it and call it directly, which needs no table and tells the
processor where it goes.

--native names a CSV file (address,name) of guest functions with a native version: bool wp::game::name(Cpu&), which returns
false to leave the call to the translated function.

python3 recompiler/localize.py --game game/game.toml [--native FILE] [--hot FILE] [--calls FILE] OUTPUT_FOLDER generated/dol/*.cpp
"""
import argparse
import collections
import csv
import re
import tomllib
from pathlib import Path

FUNCTION = re.compile(r"^void (f_[0-9a-f]{8})\(wp::Cpu& c\) \{\n(.*?)^\}\n", re.M | re.S)
CALL = re.compile(r"^( *)(?:(f_[0-9a-f]{8})\(c\)|wp::call\(c, [^;]*\));$", re.M)
FIELD = re.compile(r"\bc\.(?:(?:r|f|ps1|cr)\[\d+\]|lr\b|ctr\b|fpscr\b|xer_(?:so|ov|ca|byte_count)\b)")
RESUME = re.compile(r"^    if \(wp::g_resume_address != 0\).*?^    \}\n", re.M | re.S)
INDIRECT = re.compile(r"^( *c\.lr = (0x[0-9a-f]{8})u;\n)( *)wp::call\(c, c\.ctr\);\n", re.M)
SHORTEST = 1500

MEMORY = {"rd8", "rd16", "rd32", "rd64", "wr8", "wr16", "wr32", "wr64", "rd16_reversed", "rd32_reversed", "wr16_reversed", "wr32_reversed",
          "rdf32", "rdf64", "wrf32", "wrf64", "dcbz"}
VALUES = {"rotl", "mulhw", "mulhwu", "divw", "divwu", "cntlzw", "slw", "srw", "sign_extend8", "sign_extend16", "round_single"}
CARRY = {"sraw", "add_carry", "add_extended", "sub_carry", "sub_extended"}
CONDITION = {"record", "cr_get", "cr_set", "mfcr", "mtcrf", "compare_signed", "compare_unsigned"}
FLOAT = {"force25", "madd_single", "fused_multiply_add", "convert_to_int", "fsel", "reciprocal_estimate", "reciprocal_sqrt_estimate", "compare_float"}
PAIRED = {"ps_add", "ps_sub", "ps_mul", "ps_div", "ps_muls0", "ps_muls1", "ps_madd", "ps_madds0", "ps_madds1", "ps_sum0", "ps_sum1", "ps_sel",
          "ps_merge", "ps_mr", "ps_neg", "ps_abs", "ps_nabs"}
QUANTIZED = {"load_quantized", "store_quantized"}
KNOWN_PLACE = {"rd8", "rd16", "rd32", "rd64", "wr8", "wr16", "wr32", "wr64", "rdf32", "rdf64", "wrf32", "wrf64"}
KNOWN = MEMORY | VALUES | CARRY | CONDITION | FLOAT | PAIRED | QUANTIZED
# These round their results to single precision; the other paired instructions pass values on.
ROUNDED = PAIRED - {"ps_sel", "ps_merge", "ps_mr", "ps_neg", "ps_abs", "ps_nabs"}
# These have a version for registers that all hold single precision values (ps_add_single and so on in wp/cpu.h).
IN_SINGLE = {"ps_add", "ps_sub", "ps_mul", "ps_muls0", "ps_muls1", "ps_madd", "ps_madds0", "ps_madds1"}
DIRECT = re.compile(r"\[\[likely\]\] (f_[0-9a-f]{8})\(c\); else wp::call\(")
COUNTING = re.compile(r"^(L_\w+):\n *c\.r\[(\d+)\] = c\.r\[\2\] \+ (0x[0-9a-f]+u);\n *c\.ctr--;\n *if \(c\.ctr != 0\) \{\n *WP_POLL\(c\);\n *goto \1;\n *\}\n", re.M)

PRELUDE = """#define WP_LOCAL_POLL do { if (--::wp::g_poll_counter == 0) [[unlikely]] { WP_LOCAL_STORE; ::wp::poll_interrupts(wp_cpu); WP_LOCAL_LOAD; } } while (0)
"""


def registers(body):
    """Every guest register the code touches, directly or through a helper."""
    found = {match[0][2:] for match in FIELD.finditer(body)}
    for name, argument in re.findall(r"wp::(\w+)\(c(?:, (\d+))?", body):
        if name == "record":
            found |= {"cr[0]", "xer_so"}
        elif name.startswith("compare_"):
            found |= {f"cr[{int(argument)}]", "xer_so"}
        elif name in ("cr_get", "cr_set"):
            found.add(f"cr[{int(argument) >> 2}]")
        elif name in ("mfcr", "mtcrf"):
            found |= {f"cr[{i}]" for i in range(8)}
        elif name in CARRY:
            found.add("xer_ca")
        if name == "compare_float":
            found.add("fpscr")
    for name, arguments in re.findall(r"wp::(\w+)\(c((?:, [\w.-]+)*)", body):
        numbers = re.findall(r", (\d+)(?=,|$)", arguments)
        if name in PAIRED or name in QUANTIZED:
            for number in numbers[:1] if name in QUANTIZED else numbers:
                found |= {f"f[{number}]", f"ps1[{number}]"}
    return sorted(found)


ACCESS = re.compile(r"( *ea = c\.r\[(1|2|11|13)\] \+ 0x[0-9a-f]+u;\n[^\n]*\bwp::)(rdf?|wrf?)(8|16|32|64)\(ea\b")
PIPE = re.compile(r"( *ea = c\.r\[\d+\] \+ 0xffff8000u;\n *wp::)(wrf?)(8|16|32)\(ea,")
STACK_POINTER = re.compile(r"c\.r\[1\] = (?!ea;|c\.r\[1\] \+ 0x|c\.r\[1[01]\] \| c\.r\[1[01]\];|c\.r\[1[01]\] \+ 0x)")


def known_places(body, helper=False):
    """Marks the accesses whose address is known to be in memory, or the graphics pipe."""
    bases = {"1"} if not STACK_POINTER.search(body) else set()
    bases |= {base for base in ("2", "13") if f"c.r[{base}] = " not in body}
    if helper:
        bases.add("11") # The register save and restore helpers get the end of the stack frame there.
    body = ACCESS.sub(lambda match: f"{match[1]}{match[3]}{match[4]}_ram(ea" if match[2] in bases else match[0], body)
    return PIPE.sub(r"\1\2\3_fifo(ea,", body)


PLACE = re.compile(r"( *ea = c\.r\[(\d+)\] \+ (0x[0-9a-f]+)u;\n(?! *for \()[^\n]*\bwp::)((?:rd|rdf|wr|wrf)(?:8|16|32|64)(?:_ram)?)\(ea\b")


def at_offsets(body):
    """Gives the accesses their register and offset instead of the sum, see ram_at() in wp/memory.h."""
    def split(match):
        offset = int(match[3], 16)
        return f"{match[1]}{match[4]}_at(c.r[{match[2]}], {offset - (offset >> 31 << 32)}"
    return PLACE.sub(split, body)


SOURCE = r"c\.(?:f|ps1)\[\d+\]"
ASSIGNED = re.compile(r"(c\.(?:f|ps1)\[\d+\]) = (.*);")
PASSED_ON = re.compile(rf"-?(?:std::fabs\()?({SOURCE})\)?")
ROUNDED_RESULT = re.compile(rf"wp::round_single\(({SOURCE}) ([-+*/]) (?:({SOURCE})|wp::force25\(({SOURCE})\))\)")
FORCED = re.compile(rf"wp::force25\(({SOURCE})\)")
MULTIPLY_ADD = re.compile(rf"wp::round_single\((-?)wp::madd_single\(({SOURCE}), ({SOURCE}), (-?)({SOURCE})\)\)")
PAIRED_CALL = re.compile(r"wp::(ps_\w+)\(c, \d+((?:, [\w.-]+)*)\);")


def halves(arguments):
    """The registers named by the arguments of a paired instruction, both halves of each."""
    return {f"c.{half}[{number}]" for number in re.findall(r", (\d+)(?=,|$)", arguments) for half in ("f", "ps1")}


KEPT_FLOATS = frozenset(f"c.{half}[{number}]" for number in range(14, 32) for half in ("f", "ps1"))


def after(line, single, kept):
    """The registers known to be single precision after a line, given those before it."""
    if kept and (CALLED.search(line) or line.startswith("WP_POLL")):
        return single & KEPT_FLOATS if CALLED.search(line) else single
    if re.search(r"\bf_\w+\(|\bsetjmp", line) or {re.sub("_(?:ram|fifo)$", "", name) for name in re.findall(r"\bwp::(\w+)\(", line)} - KNOWN:
        return frozenset() # Another function may leave anything in the registers.
    assigned = ASSIGNED.fullmatch(line)
    if assigned:
        target, value = assigned.groups()
        passed = PASSED_ON.fullmatch(value)
        known = value.startswith(("wp::rdf32(", "wp::rdf32_ram(", "wp::round_single(")) or (passed is not None and passed[1] in single)
        return single | {target} if known else single - {target}
    call = re.fullmatch(r"wp::(\w+)\(c, (\d+)((?:, [\w.-]+)*)\);", line)
    if call and (call[1] in PAIRED or call[1] == "load_quantized"):
        targets = {f"c.f[{call[2]}]", f"c.ps1[{call[2]}]"}
        known = call[1] == "load_quantized" or call[1] in ROUNDED or halves(call[3]) <= single
        return single | targets if known else single - targets
    if re.search(rf"{SOURCE} = ", line) or (call and call[1] not in KNOWN):
        return frozenset()
    return single


CALLED = re.compile(r"\bf_\w+\(c\)|\bwp::call\(c, ")


def in_single_precision(body, kept=False):
    """Finds which registers hold single precision values at every line, then leaves out conversions that change nothing.
    kept: the registers are locals (recompiler/lift.py), so a call changes none of those the callee has to keep."""
    lines = [line.strip() for line in body.splitlines()]
    arriving = {}
    changed = True
    while changed:
        changed = False
        single = frozenset()
        states = []
        for line in lines:
            label = re.fullmatch(r"(\w+):", line)
            if label:
                single = single & arriving.get(label[1], single)
            states.append(single)
            single = after(line, single, kept)
            for target in re.findall(r"goto (\w+);", line):
                merged = arriving.get(target, single) & single
                if merged != arriving.get(target):
                    arriving[target] = merged
                    changed = True
    out = []
    for line, single in zip(body.splitlines(), states):
        def simpler(match):
            left, operation, right = match[1], match[2], match[3] or match[4]
            if left not in single or right not in single:
                return match[0]
            return f"static_cast<double>(static_cast<float>({left}) {operation} static_cast<float>({right}))"

        def fused(match):
            if not {match[2], match[3], match[5]} <= single:
                return match[0]
            return (f"static_cast<double>({match[1]}wp::madd_float(static_cast<float>({match[2]}), static_cast<float>({match[3]}), "
                    f"{match[4]}static_cast<float>({match[5]})))")

        def paired(match):
            if match[1] not in IN_SINGLE or not halves(match[2]) <= single:
                return match[0]
            return match[0].replace(match[1], match[1] + "_single", 1)
        line = PAIRED_CALL.sub(paired, MULTIPLY_ADD.sub(fused, ROUNDED_RESULT.sub(simpler, line)))
        out.append(FORCED.sub(lambda match: match[1] if match[1] in single else match[0], line))
    return "\n".join(out) + "\n"


CR_READ = re.compile(r"wp::cr_get\(c, (\d+)\)")
CR_WRITE = re.compile(r"wp::cr_set\(c, (\d+), (.*)\);")
CR_COMPARE = re.compile(r"wp::compare_(signed|unsigned|float)\(c, (\d+), ")
CR_ALL = re.compile(r"c\.r\[(\d+)\] = wp::mfcr\(c\);")
RELATION = ("lt", "gt", "eq")
EVERY_BIT = 0xFFFFFFFF


def bit_taken(lines, at):
    """The condition bit that is taken from the whole register read at a line, or None if more is done with it."""
    register = CR_ALL.fullmatch(lines[at])[1]
    for line in lines[at + 1:]:
        if f"c.r[{register}]" in line:
            taken = re.fullmatch(rf"c\.r\[{register}\] = wp::rotl\(c\.r\[{register}\], (\d+)\) & 0x1u;", line)
            return int(taken[1]) - 1 if taken else None
        if "goto" in line or "return" in line or line.endswith(":") or CALL.match(line) or "WP_POLL" in line:
            return None
    return None


def comparison_fields(lines):
    """Condition fields the function sets, and those it reads at a place where it may not have set them since it started,
    resumed or called another function."""
    arriving = {}
    written = set()
    changed = True
    while changed:
        changed = False
        foreign = set()
        known = 0
        blocks = []
        for at, line in enumerate(lines):
            label = re.fullmatch(r"(\w+):", line)
            if label:
                known &= arriving.get(label[1], EVERY_BIT)
                continue
            if line == "}":
                known &= blocks.pop()
                continue
            read = {int(bit) for bit in CR_READ.findall(line)}
            if "wp::mfcr(" in line:
                taken = bit_taken(lines, at) if CR_ALL.fullmatch(line) else None
                read |= set(range(32)) if taken is None else {taken}
            # The fourth bit (summary overflow) has no local version.
            foreign |= {bit >> 2 for bit in read if not known >> bit & 1 or bit & 3 == 3}
            one = CR_WRITE.search(line)
            compare = CR_COMPARE.search(line)
            if one:
                known |= 1 << int(one[1])
                written.add(int(one[1]) >> 2)
                if int(one[1]) & 3 == 3:
                    foreign.add(int(one[1]) >> 2)
            elif compare or "wp::record(" in line:
                field = int(compare[2]) if compare else 0
                known |= 15 << 4 * field
                written.add(field)
            elif re.search(r"\bf_\w+\(|\bsetjmp", line) or {re.sub(r"_(?:ram|fifo)$|(ps_\w+)_single$", r"\1", name) for name in re.findall(r"\bwp::(\w+)\(", line)} - KNOWN - {"mfcr", "madd_float"}:
                known = 0
            elif "wp::mtcrf(" in line:
                foreign |= set(range(8))
            if line.endswith("{"):
                blocks.append(known)
            for target in re.findall(r"goto (\w+);", line):
                merged = arriving.get(target, EVERY_BIT) & known
                if merged != arriving.get(target):
                    arriving[target] = merged
                    changed = True
            if re.match(r"goto \w+;|return;|\{ WP_LOCAL_STORE; return; \}", line):
                known = EVERY_BIT # Nothing continues from here to the next line, except around a block.
    return written, foreign


def local_comparisons(body):
    """Moves the comparison results that no other function reads to local variables. Returns their declarations and the code."""
    if "wp::compare_" not in body and "wp::record(" not in body and "wp::cr_set(" not in body:
        return "", body
    lines = [line.strip() for line in body.splitlines()]
    written, foreign = comparison_fields(lines)
    if foreign - {1} and foreign != set(range(8)): # All of them when it saves or restores the whole register.
        raise SystemExit(f"a comparison result is read outside the function that made it:\n{body[:2000]}")
    fields = written - foreign
    if any(4 <= int(write[1]) < 8 for write in CR_WRITE.finditer(body)):
        fields.discard(1) # Tells a function with a variable number of arguments whether some are floating point.

    def value(match):
        bit = int(match[1])
        return f"wp_cr{bit >> 2}.{RELATION[bit & 3]}" if bit >> 2 in fields else match[0]

    out = []
    for at, line in enumerate(body.splitlines()):
        if "wp::" in line:
            line = CR_COMPARE.sub(lambda match: f"wp::compare_{match[1]}(wp_cr{match[2]}, " if int(match[2]) in fields else match[0], line)
            if 0 in fields:
                line = line.replace("wp::record(c, ", "wp::record(wp_cr0, ")
            line = CR_READ.sub(value, line)
            line = CR_WRITE.sub(lambda match: f"wp_cr{int(match[1]) >> 2}.{RELATION[int(match[1]) & 3]} = {match[2]};" if int(match[1]) >> 2 in fields else match[0], line)
            if CR_ALL.fullmatch(lines[at]):
                taken = bit_taken(lines, at)
                if taken is not None and taken >> 2 in fields:
                    line = line.replace("wp::mfcr(c)", f"wp_cr{taken >> 2}.{RELATION[taken & 3]} ? {0x80000000 >> taken:#x}u : 0u")
        out.append(line)
    return "".join(f"    wp::Condition wp_cr{field};\n" for field in sorted(fields)), "\n".join(out) + "\n"


class Localizer:
    def __init__(self, sources, native, hot, calls, save_restore):
        self.native = native
        self.hot = hot
        self.calls = calls
        self.helpers = {match[1]: known_places(match[2], True) for text in sources for match in FUNCTION.finditer(text) if int(match[1][2:], 16) in save_restore}
        self.counts = collections.Counter()

    def helper(self, name):
        """The body of a save or restore helper: for the integer registers, one step that handles two at a time."""
        lines = self.expanded(name)
        first = 32 - len(lines) // 2 if lines else 32
        for pattern, step in ((r"wp::wr32_ram(ea, c.r[{}]);", "save_registers"), (r"c.r[{}] = wp::rd32_ram(ea);", "restore_registers")):
            expected = [text for i in range(first, 32) for text in (f"ea = c.r[11] + {4 * (i - 32) & 0xFFFFFFFF:#x}u;", pattern.format(i))]
            if lines and lines == expected:
                self.counts["register helpers"] += 1
                return f"    wp::{step}<{first}>(c);\n"
        return self.helpers[name]

    def direct_calls(self, body):
        """Calls through a pointer that reached one function in a recording: compared with it first, then called directly."""
        def direct(match):
            target = self.calls.get(int(match[2], 16))
            if target is None:
                return match[0]
            self.counts["direct calls"] += 1
            return f"{match[1]}{match[3]}if (c.ctr == {target:#x}u) [[likely]] f_{target:08x}(c); else wp::call(c, c.ctr);\n"
        return INDIRECT.sub(direct, body)

    def expanded(self, name):
        """The statements of a save or restore helper, following it into the next one, or None."""
        lines = []
        for _ in range(40):
            body = self.helpers.get(name)
            if body is None or re.search(r"goto|g_resume|WP_POLL|wp::call", body):
                return None
            name = None
            for line in body.splitlines():
                line = line.strip()
                following = re.fullmatch(r"(f_[0-9a-f]{8})\(c\);", line)
                if following:
                    name = following[1]
                elif line and line != "return;" and not line.startswith(("WP_ENTER", "[[maybe_unused]]")):
                    lines.append(line)
            if name is None:
                return lines
        return None

    def written_out(self, call):
        lines = self.expanded(call[2]) if call[2] else None
        return call[0] if lines is None else "\n".join(call[1] + line for line in lines)

    def convert(self, match):
        """Every function has line numbers of its own: the compiler only accepts counts (WP_TRAINING) for a function whose file
        and line are the same as before, and those would change with the folder of the build and with every other function."""
        return f'#line 1 "{match[1]}"\n' + self.marked(match)

    def marked(self, match):
        text = at_offsets(self.direct_calls(self.converted(match)))
        if match[1] in self.hot:
            self.counts["hot"] += 1
            text = f"[[gnu::hot]] void {match[1]}(wp::Cpu&);\n{text}"
        native = self.native.get(match[1])
        if native is None:
            return text
        self.counts["native"] += 1
        translated = text.replace(f"void {match[1]}(wp::Cpu& ", f"void {match[1]}_translated(wp::Cpu& ", 1)
        return (f"namespace wp::game {{ bool {native}(Cpu& c); }}\n{translated}"
                f"void {match[1]}(wp::Cpu& c) {{\n    if (!wp::game::{native}(c)) {match[1]}_translated(c);\n}}\n")

    def unmoved(self, name, body):
        """The function with its registers left in the Cpu structure."""
        if "c.f[" in body or "wp::ps_" in body:
            body = in_single_precision(body)
        conditions, body = local_comparisons(body)
        return f"void {name}(wp::Cpu& c) {{\n{conditions}{body}}}\n"

    def converted(self, match):
        name = match[1]
        original = COUNTING.sub(lambda loop: f"    c.r[{loop[2]}] = c.r[{loop[2]}] + {loop[3]} * c.ctr;\n    c.ctr = 0;\n", match[2])
        self.counts["counting loops"] += original != match[2]
        if name in self.helpers:
            return f"void {name}(wp::Cpu& c) {{\n{self.helper(name)}}}\n"
        original = known_places(original)
        body = CALL.sub(self.written_out, original)
        resumes = RESUME.search(body)
        if resumes:
            body = body.replace(resumes[0], "")
        rest = FIELD.sub("", body)
        if (CALL.search(body) or {re.sub("_(?:ram|fifo)$", "", helper) for helper in re.findall(r"wp::(\w+)", body)} - KNOWN or re.search(r"\bc\.|\bf_\w+\(|\bsetjmp", rest) or
                re.search(r"[(,] ?c\)", re.sub(r"wp::\w+\(c\)|WP_POLL\(c\)", "", rest))):
            self.counts["left as they are"] += 1
            return self.unmoved(name, original)
        if "goto L_" not in body and len(body) < SHORTEST:
            self.counts["too short to gain"] += 1
            return self.unmoved(name, original)
        self.counts["converted"] += 1
        conditions, body = local_comparisons(body)
        used = registers(body)
        if "c.f[" in body or "wp::ps_" in body:
            body = in_single_precision(body)
        # Nothing in these functions changes the quantization settings.
        settings = sorted(set(re.findall(r"wp::(?:load|store)_quantized\(c, \d+, \w+, \d+, (\d+), \w+\)", body)))
        body = re.sub(r"wp::(load|store)_quantized\(c, (\d+, \w+, \d+, (\d+), \w+\))", r"wp::\1_quantized(wp_cpu, c, wp_gqr\3, \2", body)
        load = " ".join([f"c.{field} = wp_cpu.{field};" for field in used] + [f"wp_gqr{i} = wp_cpu.spr[wp::kSprGqr0 + {i}];" for i in settings])
        store = " ".join(f"wp_cpu.{field} = c.{field};" for field in used)
        body = body.replace("WP_POLL(c);", "WP_LOCAL_POLL;")
        body = re.sub(r"\breturn;", "{ WP_LOCAL_STORE; return; }", body)
        if not re.search(r"return; \}\s*$", body):
            body += "    WP_LOCAL_STORE;\n"
        before = entry = ""
        if resumes:
            before = f"static void {name}_resumed(wp::Cpu& c) {{\n{original}}}\n"
            entry = f"    if (wp::g_resume_address != 0) [[unlikely]] {{ {name}_resumed(wp_cpu); return; }}\n"
        quantizers = "".join(f"    uint32_t wp_gqr{i};\n" for i in settings)
        return (f"{before}#define WP_LOCAL_LOAD do {{ {load} }} while (0)\n#define WP_LOCAL_STORE do {{ {store} }} while (0)\n"
                f"void {name}(wp::Cpu& wp_cpu) {{\n{entry}    wp::Cpu c;\n{conditions}{quantizers}    WP_LOCAL_LOAD;\n{body}}}\n#undef WP_LOCAL_LOAD\n#undef WP_LOCAL_STORE\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", type=Path, required=True, help="the game.toml of the version of the game")
    parser.add_argument("--native", type=Path)
    parser.add_argument("--hot", type=Path)
    parser.add_argument("--calls", type=Path)
    parser.add_argument("--dol", type=Path)
    parser.add_argument("--host", type=Path, nargs="*", default=[])
    parser.add_argument("--other", type=Path, nargs="*", default=[], help="folders in there that are about another version of the game")
    parser.add_argument("output", type=Path)
    parser.add_argument("sources", type=Path, nargs="+")
    options = parser.parse_args()
    settings = tomllib.loads(options.game.read_text(encoding="utf-8"))["recompiler"]
    texts = {path: path.read_text() for path in options.sources}
    native = {}
    if options.native:
        with open(options.native, newline="") as handle:
            native = {f"f_{int(row['address'], 16):08x}": row["name"] for row in csv.DictReader(handle)}
    hot = {f"f_{int(line, 16):08x}" for line in options.hot.read_text().split()} if options.hot else set()
    calls = {}
    if options.calls:
        with open(options.calls, newline="") as handle:
            calls = {int(row["return_address"], 16): int(row["target"], 16) for row in csv.DictReader(handle)}
        known = {int(match[1][2:], 16) for text in texts.values() for match in FUNCTION.finditer(text)}
        calls = {site: target for site, target in calls.items() if target in known}
    localizer = Localizer(texts.values(), native, hot, calls, range(*settings["save_restore"]))
    options.output.mkdir(parents=True, exist_ok=True)
    writer = None
    if options.dol:
        import dol
        import lift
        host = {int(value, 16) for folder in options.host for path in sorted(folder.rglob("*")) if path.suffix in (".cpp", ".h") and not any(part.startswith("extracted") for part in path.relative_to(folder).parts) and not any(path.is_relative_to(other) for other in options.other)
                for value in re.findall(r"0x(80[0-9a-fA-F]{6})\b", path.read_text(errors="replace"))}
        program = lift.Program(texts, localizer, dol.load(options.dol), host, {f"f_{address:08x}" for address in settings["quantizer_writers"]})
        writer = lift.Writer(program)

    def convert(match):
        function = writer.program.functions.get(match[1]) if writer else None
        if function and function.lifted:
            return writer.write(function)
        return localizer.convert(match) if FUNCTION.fullmatch(match[0]) else match[0]

    for path, text in texts.items():
        body = (lift.FUNCTION if writer else FUNCTION).sub(convert, text)
        targets = sorted(set(DIRECT.findall(body)))
        declared = "namespace wp { struct Cpu; }\n" + "".join(f"void {target}(wp::Cpu&);\n" for target in targets) if targets else ""
        if writer and FUNCTION.search(text):
            # After the headers: the declarations use their types.
            place = body.index("\nvoid ") + 1
            body = body[:place] + writer.declarations(path) + body[place:]
        result = PRELUDE + declared + body
        target = options.output / path.name
        if not target.exists() or target.read_text() != result:
            target.write_text(result)
    print("guest registers in locals:", ", ".join(f"{count} {what}" for what, count in localizer.counts.items()))
    if writer:
        print("functions with parameters:", ", ".join(f"{count} {what}" for what, count in writer.counts.items()))


if __name__ == "__main__":
    main()
