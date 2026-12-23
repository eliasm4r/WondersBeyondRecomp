import re

from ppc.cfg import code_constants, find_jump_tables, find_labels
from ppc.emit import RAM_BASES, Emitter, function_name, label, u32

CR = 96
CTR = 104
CARRY = 105
LINK = 106
STACK = 1
CONSTANT_BASES = {2, 13}
FIRST_SAVED = 14


def bits(numbers):
    value = 0
    for number in numbers:
        value |= 1 << number
    return value


def members(mask):
    while mask:
        low = mask & -mask
        yield low.bit_length() - 1
        mask ^= low


SAVED = bits(range(14, 32)) | bits(range(46, 64)) | bits(range(78, 96))
NEVER_TRACKED = bits([STACK, 2, 13])
ACROSS_CALLS = bits(range(96)) & ~NEVER_TRACKED | 1 << (CR + 1)
ACROSS_TAILS = ACROSS_CALLS | bits(range(CR, CR + 8)) | 1 << CTR | 1 << CARRY
VOLATILE = bits([0, *range(3, 13)]) | bits(range(32, 46)) | bits(range(64, 78))
HOST_ARGUMENTS = bits(range(3, 11)) | bits(range(33, 41))
HOST_RESULTS = bits([3, 4, 33])
CALL_RESULTS = HOST_RESULTS | 1 << 65
EVERY_RESULT = bits([3, 33])

COPY_FUNCTIONS = {"memcpy", "memset", "__fill_mem"}
COPY_ARGUMENTS = bits([3, 4, 5])

FIELD_BITS = "lges"
TOKEN = re.compile(r"\b(?:r(\d+)|f(\d+)|p(\d+)|q(\d)([lges])|(ctr)|(carry)|(lr))\b")
ASSIGNED = re.compile(r"^(r\d+|f\d+|p\d+|q\d[lges]|ctr|carry|lr)\s*=(?!=)")
PAIR = re.compile(r"^wp::local::\w*pair\((f\d+), (p\d+), ")
QUANTIZED_LOAD = re.compile(r"^wp::local::load_quantized\(c, (f\d+), (p\d+), ")


def number_of(match):
    general, single, paired, field, _, counter, carry, _ = match.groups()
    if general is not None:
        return int(general)
    if single is not None:
        return 32 + int(single)
    if paired is not None:
        return 64 + int(paired)
    if field is not None:
        return CR + int(field)
    return CTR if counter else CARRY if carry else LINK


def number(token):
    return number_of(TOKEN.fullmatch(token))


def tokens(text):
    return {number_of(match) for match in TOKEN.finditer(text)}


def effects(lines):
    uses, defs = 0, 0
    fields = {}
    for line in lines:
        targets = []
        rest = line
        match = ASSIGNED.match(line)
        if match:
            targets = [match.group(1)]
            rest = line[match.end():]
        else:
            match = PAIR.match(line) or QUANTIZED_LOAD.match(line)
            if match:
                targets = list(match.groups())
                rest = line[match.end():]
        if "add_carry(carry" in rest or "sraw(carry" in rest or "sub_carry(carry" in rest:
            rest = rest.replace("(carry, ", "(", 1)
            targets.append("carry")
        uses |= bits(tokens(rest)) & ~defs
        for target in targets:
            register = number(target)
            if CR <= register < CR + 8:
                fields.setdefault(register, set()).add(target[-1])
                if len(fields[register]) < 4:
                    continue
            defs |= 1 << register
    for register, assigned in fields.items():
        if len(assigned) < 4:
            uses |= 1 << register
    return uses, defs


def field_bit(bit):
    return f"q{bit >> 2}{FIELD_BITS[bit & 3]}"


REGISTER = re.compile(r"\bc\.(r|f|ps1)\[(\d+)\]")
CR_GET = re.compile(r"wp::cr_get\(c, (\d+)\)")
CR_SET = re.compile(r"^wp::cr_set\(c, (\d+), (.*)\);$")
COMPARE = re.compile(r"^wp::compare_(signed|unsigned|float)\(c, (\d), ([^,]+), ([^,]+)\);$")
RECORD = re.compile(r"^wp::record\(c, ([^,]+)\);$")
MEMORY = re.compile(r"\bwp::((?:rd|wr)(?:f32|f64|8|16|32))\(")
BANK = re.compile(r"\b(r\d+) & 0x30000000u")
MTCRF = re.compile(r"^wp::mtcrf\(c, (0x[0-9a-f]+), ([^,]+)\);$")
CARRY_CALLS = re.compile(r"wp::(add_carry|add_extended|sub_carry|sub_extended|sraw)\(c, ")
PAIRED = re.compile(r"^wp::(ps_\w+)\(c, (.*)\);$")
QUANTIZED = re.compile(r"^wp::(load|store)_quantized\(c, (\d+), ea, (\d), (\d), q\);$")
PREFIX = {"r": "r", "f": "f", "ps1": "p"}


def compared(field, first, second, kind):
    if kind == "signed":
        first, second = f"static_cast<int32_t>({first})", f"static_cast<int32_t>({second})"
    unordered = f"std::isnan({first}) || std::isnan({second})" if kind == "float" else "false"
    return [
        f"q{field}l = {first} < {second};",
        f"q{field}g = {first} > {second};",
        f"q{field}e = {first} == {second};",
        f"q{field}s = {unordered};",
    ]


def paired_line(name, arguments):
    d, *rest = [value.strip() for value in arguments.split(",")]
    n = [int(value) if value.isdigit() else value for value in rest]
    single = "wp::local::single_pair"
    plain = "wp::local::pair"

    def out(function, high, low):
        return f"{function}(f{d}, p{d}, {high}, {low});"

    if name in ("ps_add", "ps_sub", "ps_div"):
        sign = {"ps_add": "+", "ps_sub": "-", "ps_div": "/"}[name]
        a, b = n
        return out(single, f"f{a} {sign} f{b}", f"p{a} {sign} p{b}")
    if name in ("ps_mul", "ps_muls0", "ps_muls1"):
        a, m = n
        first = f"p{m}" if name == "ps_muls1" else f"f{m}"
        second = f"f{m}" if name == "ps_muls0" else f"p{m}"
        return out(single, f"f{a} * wp::force25({first})", f"p{a} * wp::force25({second})")
    if name == "ps_madd":
        a, m, b, product, addend = n
        negate = "-" if product == "-1.0" else ""
        minus = "-" if (product == "-1.0") != (addend == "-1.0") else ""
        return out(single, f"{negate}wp::madd_single(f{a}, f{m}, {minus}f{b})", f"{negate}wp::madd_single(p{a}, p{m}, {minus}p{b})")
    if name in ("ps_madds0", "ps_madds1"):
        a, m, b = n
        factor = f"f{m}" if name == "ps_madds0" else f"p{m}"
        return out(single, f"wp::madd_single(f{a}, {factor}, f{b})", f"wp::madd_single(p{a}, {factor}, p{b})")
    if name == "ps_sum0":
        a, m, b = n
        return out(single, f"f{a} + p{b}", f"p{m}")
    if name == "ps_sum1":
        a, m, b = n
        return out(single, f"f{m}", f"f{a} + p{b}")
    if name == "ps_sel":
        a, m, b = n
        return out(plain, f"wp::fsel(f{a}, f{b}, f{m})", f"wp::fsel(p{a}, p{b}, p{m})")
    if name in ("ps_res", "ps_rsqrte"):
        function = "wp::reciprocal_estimate" if name == "ps_res" else "wp::reciprocal_sqrt_estimate"
        return out(single, f"{function}(f{n[0]})", f"{function}(p{n[0]})")
    if name == "ps_merge":
        a, b, high_a, high_b = n
        return out(plain, f"p{a}" if high_a == "true" else f"f{a}", f"p{b}" if high_b == "true" else f"f{b}")
    pattern = {"ps_mr": "{0}", "ps_neg": "-{0}", "ps_abs": "std::fabs({0})", "ps_nabs": "-std::fabs({0})"}[name]
    return out(plain, pattern.format(f"f{n[0]}"), pattern.format(f"p{n[0]}"))


def to_locals(line, ram):
    match = PAIRED.match(line)
    if match:
        return [paired_line(*match.groups())]
    match = QUANTIZED.match(line)
    if match:
        kind, register, single, index = match.groups()
        prefix = "wp::ram_" if ram else "wp::"
        if index != "0":
            return [f"wp::local::{kind}_quantized(c, f{register}, p{register}, ea, {single}, {index});"]
        if kind == "load":
            second = "1.0" if single == "1" else f"{prefix}rdf32(ea + 4)"
            return [f"wp::local::pair(f{register}, p{register}, {prefix}rdf32(ea), {second});"]
        if single == "1":
            return [f"{prefix}wrf32(ea, static_cast<float>(f{register}));"]
        if ram:
            return [f"{prefix}wrf32(ea, static_cast<float>(f{register}));", f"{prefix}wrf32(ea + 4, static_cast<float>(p{register}));"]
        return [f"wp::local::store_pair(ea, f{register}, p{register});"]
    line = REGISTER.sub(lambda m: PREFIX[m.group(1)] + m.group(2), line)
    line = re.sub(r"\bc\.ctr\b", "ctr", line)
    line = re.sub(r"\bc\.lr\b", "lr", line)
    line = CR_GET.sub(lambda m: field_bit(int(m.group(1))), line)
    match = CR_SET.match(line)
    if match:
        return [f"{field_bit(int(match.group(1)))} = {match.group(2)};"]
    match = COMPARE.match(line)
    if match:
        kind, field, first, second = match.groups()
        return compared(field, first, second, kind)
    match = RECORD.match(line)
    if match:
        return compared("0", match.group(1), "0", "signed")
    match = MTCRF.match(line)
    if match:
        mask, source = int(match.group(1), 16), match.group(2)
        return [f"q{field}{FIELD_BITS[bit]} = ({source} >> {31 - 4 * field - bit}) & 1;" for field in range(8) if mask & (0x80 >> field) for bit in range(4)]
    if "wp::mfcr(c)" in line:
        packed = " | ".join(f"(static_cast<uint32_t>(q{n >> 2}{FIELD_BITS[n & 3]}) << {31 - n})" for n in range(32))
        return [line.replace("wp::mfcr(c)", packed)]
    if line == "wp::update_cr1(c);":
        return [f"q1{FIELD_BITS[bit]} = (c.fpscr >> {31 - bit}) & 1;" for bit in range(4)]
    return [CARRY_CALLS.sub(r"wp::local::\1(carry, ", line)]


class Operation:
    __slots__ = ("address", "lines", "kept", "uses", "defs", "test", "action", "target", "index", "available", "dropped")

    def __init__(self, address, index):
        self.address = address
        self.index = index
        self.lines = []
        self.kept = []
        self.uses = self.defs = 0
        self.test = ""
        self.action = None
        self.target = None
        self.available = 0
        self.dropped = False


class Helpers:
    def __init__(self, names):
        found = {name: address for address, name in names.items()}
        self.ranges = []
        for name, first, save, size in (("__save_gpr", 14, True, 4), ("__restore_gpr", 14, False, 4), ("__save_fpr", 46, True, 8), ("__restore_fpr", 46, False, 8)):
            if name in found:
                self.ranges.append((found[name], first, save, size))

    def find(self, target):
        for base, first, save, size in self.ranges:
            if target is not None and base <= target < base + 18 * 4:
                step = (target - base) // 4
                return [(first + k, -size * (18 - k)) for k in range(step, 18)], save
        return None


class Function:
    def __init__(self, start, instrs, labels, tables, entries, context):
        self.start = start
        self.instrs = instrs
        self.end = start + 4 * len(instrs)
        self.labels = labels
        self.tables = tables
        self.entries = entries
        self.context = context
        self.emitter = Emitter(self.start, self.end, entries, tables, context.save_context, context.set_jump)
        self.position = {instr.addr: index for index, instr in enumerate(instrs)}
        self.operations = [self.operation(instr, index) for index, instr in enumerate(instrs)]
        fields = 0
        for op in self.operations:
            fields |= op.defs
        for op, instr in zip(self.operations, instrs):
            if instr.mn == "mfcr":
                op.uses &= fields
        self.legacy = self.needs_registers()
        self.live_in = 0
        self.results = 0
        self.clobbers = 0
        self.preserved = 0
        self.fall = context.successor(self.end, instrs[-1], entries)
        self.drop_saves()
        self.compress()

    def operation(self, instr, index):
        op = Operation(instr.addr, index)
        name = instr.mn
        emitter = self.emitter
        if name == "ori" and instr.rs == instr.ra and instr.uimm == 0:
            return op
        if instr.word == 0 or name is None or name == "rfi":
            op.kept = [] if instr.word == 0 else emitter.emit(instr)
            op.lines = op.kept
            return op
        if name in ("b", "bc", "bclr", "bcctr"):
            if name != "b":
                prelude, test = emitter.condition(instr)
                op.lines = ["ctr = ctr - 1;"] if prelude else []
                op.test = to_locals(test, False)[0] if test else ""
            if name in ("b", "bc"):
                target = instr.target
                if instr.lk and target == instr.addr + 4:
                    op.lines.append(f"lr = {u32(target)};")
                    op.test = ""
                elif instr.lk:
                    op.action, op.target = "call", target
                elif emitter.inside(target):
                    op.action, op.target = "goto", target
                else:
                    op.action, op.target = "tail", target
            elif name == "bclr":
                op.action = "call" if instr.lk else "return"
                op.lines += ["ea = lr;"] if instr.lk else []
            elif instr.lk:
                op.action = "call"
                op.lines.append("ea = ctr;")
            elif instr.addr in self.tables:
                op.action = "switch"
            else:
                op.action = "tail"
                op.lines.append("ea = ctr;")
        else:
            ram = instr.ra in RAM_BASES and name in ("psq_l", "psq_lu", "psq_st", "psq_stu")
            if name in ("lmw", "stmw"):
                first = instr.rt
                access = "ram_" if instr.ra in RAM_BASES else ""
                op.lines = [f"ea = {to_locals(emitter.effective_address(instr, False), False)[0]};"]
                for k in range(first, 32):
                    place = f"ea + {4 * (k - first)}"
                    op.lines.append(f"r{k} = wp::{access}rd32({place});" if name == "lmw" else f"wp::{access}wr32({place}, r{k});")
            else:
                for line in emitter.emit(instr):
                    op.lines += to_locals(line, ram)
        op.uses, op.defs = effects(op.lines)
        op.uses |= bits(tokens(op.test)) & ~op.defs
        if op.action == "switch":
            op.uses |= 1 << CTR
        return op

    def needs_registers(self):
        for op, instr in zip(self.operations, self.instrs):
            if instr.mn is None and instr.word or instr.mn == "rfi":
                return True
            if op.action == "call" and op.target is not None and op.target in (self.context.save_context, self.context.set_jump):
                return True
            if op.defs & bits(CONSTANT_BASES):
                return True
            if instr.mn in ("mfspr", "mtspr") and instr.spr == 1:
                return True
            if instr.mn in ("stwcx.", "lwarx", "mcrf", "mcrfs", "sc"):
                return True
        return False

    def successors(self, index):
        op = self.operations[index]
        following = []
        if op.action == "goto":
            following.append(self.position[op.target])
        elif op.action == "switch":
            following += [self.position[t] for t in set(self.tables[op.address]) if t in self.position]
        if op.action in (None, "call") or op.test:
            following.append(index + 1)
        return following

    def leaves(self, index):
        op = self.operations[index]
        if op.action in ("return", "tail"):
            return True
        if op.action == "switch":
            return any(t not in self.position for t in self.tables[op.address])
        return index + 1 == len(self.operations) and op.action != "goto"

    def drop_saves(self):
        count = len(self.operations)
        states = [None] * count
        entry = ({STACK: ("s", 0)}, SAVED | 1 << LINK, None, frozenset())
        pending = [(0, entry)]
        saves, restores, broken = {}, {}, set()
        while pending:
            index, incoming = pending.pop()
            if index >= count:
                continue
            old = states[index]
            if old is not None:
                values = {k: v for k, v in old[0].items() if incoming[0].get(k) == v}
                merged = (values, old[1] & incoming[1], old[2] if old[2] == incoming[2] else None, old[3] & incoming[3])
                if merged == old:
                    continue
                incoming = merged
            states[index] = incoming
            outgoing = self.step(index, incoming, None, None, None)
            for following in self.successors(index):
                pending.append((following, outgoing))
        exits = SAVED | 1 << LINK
        for index, state in enumerate(states):
            if state is None:
                continue
            outgoing = self.step(index, state, saves, restores, broken)
            if self.leaves(index):
                exits &= outgoing[1]
        written = 0
        for op in self.operations:
            written |= op.defs
        for index, op in enumerate(self.operations):
            helper = self.context.helpers.find(op.target) if op.action == "call" else None
            if helper and not helper[1]:
                written |= bits(r for r, _ in helper[0])
                written |= bits(r + 32 for r, _ in helper[0] if r >= 32)
        self.preserved = exits & SAVED
        droppable = {r for r in saves if exits >> r & 1 and r not in broken}
        changed = True
        while changed:
            changed = False
            for groups in (saves, restores):
                owners = {}
                for register, places in groups.items():
                    for place in places:
                        owners.setdefault(place, set()).add(register)
                for registers in owners.values():
                    if registers & droppable and not registers <= droppable:
                        droppable -= registers
                        changed = True
        for groups in (saves, restores):
            for register, places in groups.items():
                if register in droppable:
                    for place in places:
                        self.operations[place].dropped = True
        for op in self.operations:
            if op.dropped:
                op.uses = op.defs = 0
        self.undefined = bits(r for r in droppable if r != LINK) | bits(r + 32 for r in droppable if 46 <= r < 64)
        self.links = LINK not in droppable and any(instr.mn == "mfspr" and instr.spr == 8 for instr in self.instrs)

    def step(self, index, state, saves, restores, broken):
        op, instr = self.operations[index], self.instrs[index]
        values, original, chain, slots = state
        values = dict(values)
        name = instr.mn

        def address():
            if name in ("psq_stx", "psq_lx", "stfdx", "lfdx"):
                base, extra = values.get(instr.ra), values.get(instr.rb)
                if base and extra and base[0] in "st" and extra[0] == "k":
                    return base[0], base[1] + extra[1]
                return None
            base = values.get(instr.ra) if instr.ra else None
            if not base or base[0] not in "st":
                return None
            displacement = instr.q_d if name in ("psq_st", "psq_l") else instr.simm
            return base[0], base[1] + displacement

        def save(registers):
            nonlocal slots
            for register, slot in registers:
                if original >> register & 1:
                    slots |= {(slot, register)}
                    if saves is not None:
                        saves.setdefault(register, set()).add(index)

        def restore(registers):
            nonlocal original
            for register, slot in registers:
                if (slot, register) in slots:
                    original |= 1 << register
                    if restores is not None:
                        restores.setdefault(register, set()).add(index)
                else:
                    original &= ~(1 << register)

        if broken is not None and any(v == ("l", 0) and op.uses >> r & 1 for r, v in values.items()) and name != "stw" and not (name == "mtspr" and instr.spr == 8):
            broken.add(LINK)
        helper = self.context.helpers.find(op.target) if op.action == "call" else None
        if helper:
            original &= ~(1 << LINK)
            base = values.get(11)
            registers, saving = helper
            if base and base[0] in "st":
                (save if saving else restore)([(r, (base[0], base[1] + offset)) for r, offset in registers])
            elif not saving:
                original &= ~bits(r for r, _ in registers)
            return values, original, chain, slots
        slot = address() if name in ("stw", "stmw", "stfd", "psq_st", "psq_stx", "stfdx", "lwz", "lmw", "lfd", "psq_l", "psq_lx", "lfdx") else None
        updates = {}
        handled = 0
        if slot and name == "stw":
            if values.get(instr.rs) == ("l", 0):
                save([(LINK, slot)])
            elif instr.rs >= FIRST_SAVED:
                save([(instr.rs, slot)])
        elif slot and name == "stmw":
            save([(r, (slot[0], slot[1] + 4 * (r - instr.rs))) for r in range(max(instr.rs, 14), 32)] if instr.rs >= 14 else [])
        elif slot and name in ("stfd", "stfdx", "psq_st", "psq_stx") and instr.rs >= FIRST_SAVED:
            kind = "p" if name.startswith("psq") else "d"
            save([(32 + instr.rs, (kind, *slot))])
        elif slot and name == "lwz":
            if (slot, LINK) in slots:
                updates[instr.rt] = ("l", 0)
                if restores is not None:
                    restores.setdefault(LINK, set()).add(index)
            elif instr.rt >= FIRST_SAVED:
                restore([(instr.rt, slot)])
                handled = 1 << instr.rt
            elif instr.simm == 0 and values.get(instr.ra) == values.get(STACK) and chain:
                updates[instr.rt] = chain
            elif broken is not None:
                broken |= {r for s, r in slots if s == slot}
        elif slot and name == "lmw":
            restore([(r, (slot[0], slot[1] + 4 * (r - instr.rt))) for r in range(max(instr.rt, 14), 32)])
            handled = bits(range(max(instr.rt, 14), 32))
        elif slot and name in ("lfd", "lfdx", "psq_l", "psq_lx") and instr.rt >= FIRST_SAVED:
            kind = "p" if name.startswith("psq") else "d"
            restore([(32 + instr.rt, (kind, *slot))])
            handled = bits([32 + instr.rt, 64 + instr.rt])
        if name == "stwu" and instr.ra == STACK and values.get(STACK):
            chain = values[STACK]
            updates[STACK] = (chain[0], chain[1] + instr.simm)
        elif name == "stwux" and instr.ra == STACK and values.get(STACK):
            chain = values[STACK]
            extra = values.get(instr.rb)
            updates[STACK] = (chain[0], chain[1] + extra[1]) if extra and extra[0] == "k" else ("t", 0)
        elif name == "addi":
            base = values.get(instr.ra) if instr.ra else ("k", 0)
            if base and base[0] in "stk":
                updates[instr.rd] = (base[0], base[1] + instr.simm)
        elif name == "addis" and instr.ra == 0:
            updates[instr.rd] = ("k", instr.simm << 16)
        elif name == "ori":
            base = values.get(instr.rs)
            if base and base[0] == "k":
                updates[instr.ra] = ("k", base[1] | instr.uimm)
        elif name == "or" and instr.rs == instr.rb and values.get(instr.rs):
            updates[instr.ra] = values[instr.rs]
        elif name == "mfspr" and instr.spr == 8 and original >> LINK & 1:
            updates[instr.rd] = ("l", 0)
            if saves is not None:
                saves.setdefault(LINK, set()).add(index)
        if name == "mtspr" and instr.spr == 8:
            if values.get(instr.rs) == ("l", 0):
                original |= 1 << LINK
                if restores is not None:
                    restores.setdefault(LINK, set()).add(index)
            else:
                original &= ~(1 << LINK)
        elif op.action == "call":
            original &= ~(1 << LINK)
            for register in (0, *range(3, 13)):
                values.pop(register, None)
        written = op.defs & ~handled & SAVED
        written |= (written >> 32) & bits(range(46, 64))
        original &= ~written
        for register in members(op.defs & bits(range(32))):
            values.pop(register, None)
        values.update(updates)
        return values, original, chain, slots

    def compress(self):
        self.items = []
        starts = {self.position[a] for a in self.labels if a in self.position}
        current = None
        for index, op in enumerate(self.operations):
            if index in starts:
                current = None
            if op.dropped:
                if current is None:
                    current = [index, 0, 0, None]
                    self.items.append(current)
                continue
            if op.action is None:
                if current is None:
                    current = [index, 0, 0, None]
                    self.items.append(current)
                current[1] |= op.uses & ~current[2]
                current[2] |= op.defs
            else:
                self.items.append([index, op.uses, op.defs, op])
                current = None
        self.item_at = {item[0]: number for number, item in enumerate(self.items)}
        self.callees = {op.target for op in self.operations if op.action in ("call", "tail") and op.target is not None and not op.dropped}
        for op in self.operations:
            if op.action == "switch":
                self.callees |= {t for t in self.tables[op.address] if t not in self.position}
        if self.fall is not None:
            self.callees.add(self.fall)
        self.live = [0] * len(self.items)
        self.find_available()

    def item_of(self, address):
        return self.item_at[self.position[address]]

    def passed(self, target):
        return self.context.arguments(target) & ACROSS_TAILS | self.results & self.clobbers & ~self.context.changed(target)

    def solve(self):
        context = self.context
        live = self.live
        last = len(self.items) - 1
        end = self.passed(self.fall) if self.fall is not None else self.results & self.clobbers
        while True:
            changed = False
            for number in range(last, -1, -1):
                index, uses, defs, op = self.items[number]
                after = live[number + 1] if number < last else end
                if op is not None:
                    after = self.before(op, after)
                value = (after & ~defs | uses) & ~NEVER_TRACKED
                if value != live[number]:
                    live[number] = value
                    changed = True
            if not changed:
                return live[0] & ~self.undefined

    def before(self, op, after):
        context = self.context
        if op.action == "goto":
            taken = self.live[self.item_of(op.target)]
        elif op.action == "return":
            taken = self.results & self.clobbers
        elif op.action == "tail":
            taken = self.passed(op.target)
        elif op.action == "switch":
            taken = 0
            for target in set(self.tables[op.address]):
                if target in self.position:
                    taken |= self.live[self.item_of(target)]
                else:
                    taken |= self.passed(target)
        else:
            reloaded = after & self.returned(op.target)
            taken = after & ~reloaded & ~(1 << LINK) | self.given(op)
        return taken | after if op.test else taken

    def given(self, op):
        arguments = self.context.arguments(op.target) & self.context.across(op.target)
        return arguments & op.available if self.context.opaque(op.target) else arguments

    def returned(self, target):
        if self.context.helpers.find(target):
            return self.context.changed(target) & ACROSS_CALLS
        return self.context.changed(target) & CALL_RESULTS

    def find_available(self):
        everything = (1 << 107) - 1
        incoming = [0] * len(self.items)
        pending = [(0, everything)]
        while pending:
            number, value = pending.pop()
            if number >= len(self.items) or value | incoming[number] == incoming[number] and value:
                continue
            incoming[number] |= value
            index, uses, defs, op = self.items[number]
            after = incoming[number] | defs
            if op is None:
                pending.append((number + 1, after))
                continue
            op.available = after
            if op.action == "goto":
                pending.append((self.item_of(op.target), after))
            elif op.action == "switch":
                pending += [(self.item_of(t), after) for t in set(self.tables[op.address]) if t in self.position]
            if op.action == "call":
                pending.append((number + 1, after & ~VOLATILE | CALL_RESULTS))
            if op.test:
                pending.append((number + 1, after))

    def update_written(self):
        written = 0
        for index, uses, defs, op in self.items:
            written |= defs
            if op is not None and op.action in ("call", "tail"):
                written |= self.returned(op.target) if op.action == "call" else self.context.changed(op.target)
            elif op is not None and op.action == "switch":
                for target in self.tables[op.address]:
                    if target not in self.position:
                        written |= self.context.changed(target)
        if self.fall is not None:
            written |= self.context.changed(self.fall)
        self.written = written
        kept = self.preserved | (self.preserved & bits(range(46, 64))) << 32
        return written & ~kept & ACROSS_TAILS

    def demands(self):
        last = len(self.items) - 1
        for number, (index, uses, defs, op) in enumerate(self.items):
            if op is None:
                continue
            if op.action == "call":
                after = self.live[number + 1] if number < last else self.passed(self.fall) if self.fall is not None else 0
                yield op.target, after & self.returned(op.target)
            elif op.action == "tail":
                yield op.target, self.results & self.context.changed(op.target)
            elif op.action == "switch":
                for target in set(self.tables[op.address]):
                    if target not in self.position:
                        yield target, self.results & self.context.changed(target)
        if self.fall is not None:
            yield self.fall, self.results & self.context.changed(self.fall)


class Context:
    def __init__(self, dol, bodies, entries, replacements, hooks, names, save_context, set_jump, host_text, stats):
        self.entries = set(entries)
        self.save_context = save_context
        self.set_jump = set_jump
        self.replacements = replacements
        self.hooks = hooks
        self.helpers = Helpers(names)
        self.indirect_arguments = HOST_ARGUMENTS
        self.odd_results = 0
        self.functions = {}
        host = {int(value, 16) for value in re.findall(r"0x(80[0-4][0-9a-fA-F]{5})\b", host_text)}
        named = {address for address, name in names.items() if f'"{name}"' in host_text}
        taken = self.taken(dol, bodies)
        self.indirect = {a for a in self.entries if a in taken or a in host or a in named or a in hooks}
        for start in entries:
            if start in replacements:
                continue
            instrs = bodies[start]
            tables, unresolved = find_jump_tables(instrs, dol)
            stats["jump_tables"] += len(tables)
            stats["unresolved_jumps"] += unresolved
            labels = find_labels(instrs, start, start + 4 * len(instrs), tables)
            self.functions[start] = Function(start, instrs, labels, tables, self.entries, self)
        self.bases = self.find_bases(bodies)

    def taken(self, dol, bodies):
        found = set()
        for section in dol.sections:
            data = section.executable
            if data:
                continue
            for offset in range(0, section.size - 3, 4):
                found.add(dol.word_at(section.address + offset))
        for instrs in bodies.values():
            found |= code_constants(instrs)
        return found

    def find_bases(self, bodies):
        bases = {}
        for instrs in bodies.values():
            for first, second in zip(instrs, instrs[1:]):
                if first.mn == "addis" and first.ra == 0 and first.rd in CONSTANT_BASES and second.mn == "ori" and second.ra == second.rs == first.rd:
                    bases.setdefault(first.rd, (first.simm << 16 | second.uimm) & 0xFFFFFFFF)
        return bases

    def successor(self, end, last, entries):
        if last.mn == "b" and not last.lk:
            return None
        if last.mn in ("bclr", "bcctr") and last.bo == 20 and not last.lk or last.mn == "rfi":
            return None
        return end if end in entries else None

    def opaque(self, target):
        return target is None or target in self.hooks or target in self.replacements or target not in self.functions

    def arguments(self, target):
        if target is None:
            return self.indirect_arguments
        if target in self.functions and target not in self.hooks:
            return self.functions[target].live_in
        if self.replacements.get(target) in COPY_FUNCTIONS:
            return COPY_ARGUMENTS
        own = self.functions[target].live_in if target in self.functions else 0
        return HOST_ARGUMENTS | own

    def changed(self, target):
        if self.opaque(target):
            return VOLATILE
        return self.functions[target].clobbers

    def across(self, target):
        return ACROSS_CALLS if target is not None and self.helpers.find(target) else ACROSS_CALLS & ~SAVED

    def solve(self):
        for start, function in self.functions.items():
            function.results = HOST_RESULTS if start in self.indirect else EVERY_RESULT
            function.written = 0
        callers = {}
        for start, function in self.functions.items():
            for callee in function.callees:
                callers.setdefault(callee, set()).add(start)
        pending = set(self.functions)
        while pending:
            following = set()
            for start in sorted(pending):
                function = self.functions[start]
                clobbers = function.update_written()
                if clobbers != function.clobbers:
                    function.clobbers = clobbers
                    following |= callers.get(start, set())
            pending = following
        pending = set(self.functions)
        while pending:
            following = set()
            for start in sorted(pending, reverse=True):
                function = self.functions[start]
                live_in = function.solve()
                if live_in != function.live_in:
                    function.live_in = live_in
                    following.add(start)
                    following |= callers.get(start, set())
                for target, wanted in function.demands():
                    if target is None:
                        self.odd_results |= wanted & ~HOST_RESULTS
                    elif target in self.functions and wanted & ~self.functions[target].results:
                        self.functions[target].results |= wanted
                        following.add(target)
            pending = following


def storage(register):
    if register < 32:
        return f"c.r[{register}]", f"r{register}"
    if register < 64:
        return f"c.f[{register - 32}]", f"f{register - 32}"
    if register < 96:
        return f"c.ps1[{register - 64}]", f"p{register - 64}"
    return {CTR: ("c.ctr", "ctr"), CARRY: ("c.xer_ca", "carry"), LINK: ("c.lr", "lr")}[register]


def spill(register):
    if CR <= register < CR + 8:
        n = register - CR
        return f"c.cr[{n}] = static_cast<uint8_t>(q{n}l << 3 | q{n}g << 2 | q{n}e << 1 | q{n}s);"
    place, name = storage(register)
    return f"{place} = {name};"


def reload(register):
    if CR <= register < CR + 8:
        n = register - CR
        return " ".join(f"q{n}{FIELD_BITS[k]} = c.cr[{n}] >> {3 - k} & 1;" for k in range(4))
    place, name = storage(register)
    return f"{name} = {place};"


class Writer:
    def __init__(self, function, own_name, bases):
        self.function = function
        self.context = function.context
        self.own_name = own_name
        self.bases = bases
        self.guarded = 0
        self.seen = 0

    def call_text(self, op, live_after, link):
        context = self.context
        given = self.function.given(op)
        target = op.target
        self.guarded |= given & SAVED & ~self.function.clobbers
        parts = [spill(r) for r in members(given)]
        self.seen |= given
        if context.opaque(target) or context.functions[target].legacy or context.functions[target].links:
            parts.append(f"c.lr = {u32(link)};")
        parts.append("wp::call(c, ea);" if target is None else self.statement(target))
        if target in context.functions and context.functions[target].legacy:
            parts.append("r1 = c.r[1];")
        back = live_after & self.function.returned(target)
        self.guarded |= back & SAVED & ~self.function.clobbers
        self.seen |= back
        parts += [reload(r) for r in members(back)]
        return parts

    def statement(self, target):
        if target in self.context.entries:
            return f"{function_name(target)}(c);"
        return f"wp::call(c, {u32(target)});"

    def leave_text(self, target=None, tail=False):
        function = self.function
        kept = function.results & function.clobbers
        if tail:
            kept = function.passed(target)
            self.guarded |= kept & SAVED & ~function.clobbers
        self.seen |= kept
        parts = [spill(r) for r in members(kept & ~NEVER_TRACKED)]
        if tail:
            parts.append("wp::call(c, ea);" if target is None else self.statement(target))
        return parts + ["@return;"]

    def render(self):
        function = self.function
        body = []
        live_after = self.live_after()
        for index, op in enumerate(function.operations):
            if op.address in function.labels:
                body.append(f"{label(op.address)}:;")
            if op.dropped:
                continue
            body += op.lines
            if op.defs & 1 << STACK:
                body.append("c.r[1] = r1;")
            self.seen |= op.uses | op.defs
            if op.action is None:
                continue
            if op.action == "goto":
                parts = ["WP_POLL(c);"] if op.target <= op.address else []
                parts.append(f"goto {label(op.target)};")
            elif op.action == "call":
                parts = self.call_text(op, live_after[index], op.address + 4)
            elif op.action == "tail":
                parts = self.leave_text(op.target, True)
            elif op.action == "return":
                parts = self.leave_text()
            else:
                parts = ["switch (ctr) {"]
                for target in sorted(set(function.tables[op.address])):
                    if target in function.position:
                        parts.append(f"case {u32(target)}: goto {label(target)};")
                    else:
                        parts.append(f"case {u32(target)}: " + " ".join(self.leave_text(target, True)))
                parts += ["default: wp::unresolved_jump(c, ctr);", "}"]
            body += [f"if ({op.test}) {{", *parts, "}"] if op.test else parts
        if function.fall is not None:
            body += self.leave_text(function.fall, True)
        elif function.leaves(len(function.operations) - 1) and function.operations[-1].action not in ("return", "tail"):
            body += self.leave_text()
        return self.finish(body)

    def live_after(self):
        function = self.function
        result = {}
        last = len(function.items) - 1
        for number, (index, _, _, op) in enumerate(function.items):
            if op is not None and op.action == "call":
                result[op.index] = function.live[number + 1] if number < last else function.passed(function.fall) if function.fall is not None else 0
        return result

    def finish(self, body):
        function = self.function
        text = "\n".join(body)
        used = {number_of(match) for match in TOKEN.finditer(text)}
        guarded = sorted(members(self.guarded))
        restore = " ".join(f"{storage(r)[0]} = k{r};" for r in guarded)
        head = [f"void {self.own_name}(wp::Cpu& c) {{", f"    WP_ENTER({u32(function.start)});", "    [[maybe_unused]] uint32_t ea = 0;", "    [[maybe_unused]] uint32_t q = 0;"]
        for register in guarded:
            kind = "uint32_t" if register < 32 else "double"
            head.append(f"    const {kind} k{register} = {storage(register)[0]};")
        for register in sorted(used):
            loaded = function.live_in >> register & 1 or register == STACK
            if register in CONSTANT_BASES:
                head.append(f"    [[maybe_unused]] constexpr uint32_t r{register} = {u32(self.bases[register])};")
            elif CR <= register < CR + 8:
                n = register - CR
                head.append(f"    [[maybe_unused]] bool q{n}l = false, q{n}g = false, q{n}e = false, q{n}s = false;")
                if loaded:
                    head.append("    " + reload(register))
            else:
                place, name = storage(register)
                kind = "uint8_t" if register == CARRY else "uint32_t" if register < 32 or register >= CR else "double"
                head.append(f"    [[maybe_unused]] {kind} {name} = {place if loaded else 0};")
        body = [BANK.sub(r"wp::local::memory_bank(\1)", MEMORY.sub(r"wp::local::\1(", line)) for line in body]
        lines = [line.replace("@return;", (restore + " " if restore else "") + "return;") for line in body]
        return head + ["    " + line for line in lines] + ["}"]
