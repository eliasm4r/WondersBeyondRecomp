"""Turns translated functions into ordinary C++ functions with parameters, a return value and local variables.

The translated code keeps the guest's registers in the Cpu structure (wp::g_state), which is how functions hand values to each
other. This works out over the whole program what every function reads from its caller and what its callers read afterwards,
and writes

    uint32_t t_80012340(uint32_t a1, uint32_t a3, double af1)

for f_80012340 where that is possible. Its registers are locals, so the compiler keeps them in processor registers. What only
served the guest's own calling convention goes: registers 14 to 31 are not copied to the guest's stack and back, the return
address and the link to the caller's frame are not stored, and there is no way in at a return address (g_resume_address).

f_80012340(Cpu&) remains, for calls through pointers and from the host: it takes the values from Cpu and calls t_80012340.

A function is left alone (it keeps its registers in Cpu) when it does not follow the guest's calling convention, when it calls
one of those, when it has a hook, a replacement or a native version, or when it contains something not known here.

Values travel in four ways, and all of them come out of one analysis:

  RI   registers a function reads from its caller: its parameters
  MI   registers it hands on to a call through a pointer without touching them, as a method does that only looks up another
       object. Nobody knows whether that call reads them. The caller leaves them in Cpu if it has set them
  LV   registers callers read after the call. One is the return value, the others are left in Cpu
  LM   registers that have to be in Cpu after the call, because a call through a pointer that follows may read them

A call through a pointer follows the calling convention: it may read r3 to r10 and f1 to f8 if they were set, and gives r3, r4
and f1 back. Calls from one translated function to another are exact and rest on no convention.
"""
import collections
import functools
import re
import struct

import localize

R1 = 1 << 1


def r(n):
    return 1 << n


def f(n):
    return 1 << (32 + n)


def p(n):
    return 1 << (64 + n)


CA, CTR, LR = 1 << 96, 1 << 97, 1 << 98
VOLATILE = sum(r(n) for n in (0, *range(3, 13))) | sum(f(n) | p(n) for n in range(14)) | CA | CTR
KEPT_WHOLE = sum(r(n) | f(n) for n in range(14, 32))
KEPT = KEPT_WHOLE | sum(p(n) for n in range(14, 32))
INTEGER_ARGUMENTS = range(3, 11)
FLOAT_ARGUMENTS = range(1, 9)
RESULTS = r(3) | r(4) | f(1)
PASSABLE = VOLATILE & ~(CA | CTR)

TOKEN = re.compile(r"\bc\.(?:(r|f|ps1)\[(\d+)\]|(xer_ca|ctr|lr)\b)")
BASE = {"r": 0, "f": 32, "ps1": 64}
SINGLE = {"xer_ca": CA, "ctr": CTR, "lr": LR}
ALLOWED = localize.CARRY | localize.CONDITION | localize.PAIRED | localize.QUANTIZED | {"compare_float", "call", "unresolved_jump"}
NAME = r"f_(?:hooked_)?[0-9a-f]{8}"
FUNCTION = re.compile(rf"^void ({NAME})\(wp::Cpu& c\) \{{\n(.*?)^\}}\n", re.M | re.S)
RESUMED = re.compile(r"^R_\w+:\n", re.M)
EACH = re.compile(r"^( *)for \(uint32_t k = (\d+); k < 32; k\+\+\) \{ (.*) ea \+= 4; \}$")


def tokens(text):
    mask = 0
    for bank, number, single in TOKEN.findall(text):
        mask |= SINGLE[single] if single else 1 << (BASE[bank] + int(number))
    return mask


def paired(name, numbers):
    """What a paired single instruction reads: numbers are target, then sources, in the order of wp/cpu.h."""
    if name in ("ps_mr", "ps_neg", "ps_abs", "ps_nabs", "ps_res", "ps_rsqrte"):
        return f(numbers[1]) | p(numbers[1])
    if name in ("ps_muls0", "ps_madds0"):
        rest = [numbers[1], *numbers[3:]]
        return f(numbers[2]) | functools.reduce(lambda mask, n: mask | f(n) | p(n), rest, 0)
    if name in ("ps_muls1", "ps_madds1"):
        rest = [numbers[1], *numbers[3:]]
        return p(numbers[2]) | functools.reduce(lambda mask, n: mask | f(n) | p(n), rest, 0)
    if name == "ps_sum0":
        return f(numbers[1]) | p(numbers[2]) | p(numbers[3])
    if name == "ps_sum1":
        return f(numbers[1]) | f(numbers[2]) | p(numbers[3])
    return functools.reduce(lambda mask, n: mask | f(n) | p(n), numbers[1:], 0)


@functools.lru_cache(maxsize=None)
def effect(line):
    """(registers read, registers written, whether the line is something not known here) of a line without a jump or call."""
    left = line
    use = define = 0
    odd = False
    assigned = re.match(r"c\.(?:(r|f|ps1)\[(\d+)\]|(ctr|lr)) = (.*)$", line)
    if assigned:
        define = SINGLE[assigned[3]] if assigned[3] else 1 << (BASE[assigned[1]] + int(assigned[2]))
        left = assigned[4]
    elif line == "c.ctr--;":
        return CTR, CTR, False
    for name, arguments in re.findall(r"\bwp::(\w+)\(c(?=[,)])((?:, [\w.-]+)*)", left):
        numbers = [int(n) for n in re.findall(r", (\d+)(?=,|$)", arguments)]
        if name in localize.PAIRED:
            if name == "ps_merge":
                both = re.findall(r"true|false", arguments)
                use |= (p if both[0] == "true" else f)(numbers[1]) | (p if both[1] == "true" else f)(numbers[2])
            else:
                use |= paired(name, numbers)
            define |= f(numbers[0]) | p(numbers[0])
        elif name == "load_quantized":
            define |= f(numbers[0]) | p(numbers[0])
        elif name == "store_quantized":
            use |= f(numbers[0]) | (0 if numbers[1] else p(numbers[0]))
        elif name in localize.CARRY:
            define |= CA
            if name in ("add_extended", "sub_extended"):
                use |= CA
        elif name not in ALLOWED:
            odd = True
    use |= tokens(left)
    rest = re.sub(r"\bwp::\w+\(c(?=[,)])", "", TOKEN.sub("", line))
    rest = re.sub(r"\bc\.(?:msr|fpscr|spr\[\d+\]|sr\[\d+\])", "", rest)
    if re.search(r"\bc\b", rest) or re.search(r"\b(?:setjmp|wp_jump|hook|handler)\b", rest):
        odd = True
    return use, define, odd


class Node:
    """A stretch of lines without a jump, or one call, return or look for interrupts."""
    __slots__ = ("kind", "use", "define", "target", "expected", "first", "last", "next", "entry", "own", "result", "live", "memory", "stored")

    def __init__(self, kind, first):
        self.kind = kind
        self.use = self.define = 0
        self.target = self.expected = None
        self.first = first
        self.last = first
        self.next = []
        # What reaches this node: values from the function's caller, values set here, results of the last call.
        self.entry = self.own = self.result = 0
        self.live = self.memory = 0     # Registers read later on, in locals and in Cpu.
        self.stored = 0                 # Registers a call needs in Cpu that this function has set.


class Function:
    def __init__(self, name, file, text):
        self.name = name
        self.address = name[-8:]
        self.file = file
        self.text = text                # As generated.
        self.lines = []
        self.nodes = []
        self.odd = None                 # Why it cannot be lifted, whatever it calls.
        self.breaks = False             # Its callers cannot be lifted either.
        self.lifted = False
        self.opaque = False             # What it reads is not known: a hook, a replacement or a native version.
        self.reads = 0                  # RI
        self.passes = 0                 # MI
        self.wanted = 0                 # LV
        self.kept = 0                   # LM
        self.writes = 0
        self.taken = False              # Its address is used, so calls through pointers may reach it.
        self.callers = set()
        self.dropped = set()            # Lines that only saved or restored registers.
        self.replaced = {}
        self.primary = 0
        self.unset = 0
        self.unruly = 0                 # Registers it reads after a call although they are not for results.

    def results(self):
        """The registers that count as results of a call in this function. What it leaves in others is of no meaning."""
        return RESULTS | p(1) | self.unruly

    def returns(self):
        return (self.wanted | self.kept) & self.primary


GOTO = re.compile(r"goto (\w+);")
CASE_CALL = re.compile(rf"case 0x[0-9a-f]+u: ({NAME})\(c\); return;")
CALLED = re.compile(rf"({NAME})\(c\);")
CALL_POINTER = re.compile(r"wp::call\(c, (.*)\);")


def build(function, expected):
    """Splits the lines into nodes and links them."""
    nodes = function.nodes
    lines = function.lines
    labels = {}
    pending = []                        # (node, label)
    blocks = []                         # Conditions whose block is still open.
    current = None
    falls = []                          # Nodes that continue with whatever comes next.
    link = None

    def begin(kind, at):
        nonlocal falls
        node = Node(kind, at)
        index = len(nodes)
        nodes.append(node)
        for before in falls:
            before.next.append(index)
        falls = [node]
        return node

    def straight(at):
        nonlocal current
        if current is None:
            current = begin("lines", at)
        current.last = at
        return current

    for at, line in enumerate(lines):
        if not line or line.startswith(("[[maybe_unused]]", "WP_ENTER")):
            continue
        if line.endswith(":") and line[:2] == "L_":
            current = None
            labels[line[:-1]] = len(nodes)
            begin("label", at)
            continue
        called = CALLED.fullmatch(line)
        pointer = None if called else CALL_POINTER.fullmatch(line)
        if called or pointer:
            current = None
            node = begin("call", at)
            if called:
                node.target = called[1]
            else:
                node.use = tokens(pointer[1])
                node.expected = expected.get(link)
            current = None
            link = None
            continue
        if line == "WP_POLL(c);":
            node = begin("poll", at)
            node.use = R1
            current = None
            continue
        if line == "return;":
            current = None
            begin("return", at)
            falls = []
            continue
        if line == "}":
            current = None
            opened = blocks.pop()
            if opened is not None:
                falls = falls + [opened]
            continue
        jump = GOTO.search(line)
        if line.startswith("switch ("):
            node = straight(at)
            node.use |= effect(line)[0] & ~node.define
            current = None
            blocks.append(None)
            switch = node
            falls = []
            continue
        if line.startswith("case "):
            tail = CASE_CALL.fullmatch(line)
            if tail:
                falls = [switch]
                node = begin("call", at)
                node.target = tail[1]
                node = begin("return", at)
                falls = []
            elif jump:
                pending.append((switch, jump[1]))
            else:
                function.odd = f"case: {line}"
            current = None
            continue
        if line.startswith("default:"):
            continue
        if line.startswith("if ("):
            node = straight(at)
            use, _, odd = effect(line)
            node.use |= use & ~node.define
            if odd:
                function.odd = function.odd or f"line: {line}"
            current = None
            if line.endswith("{"):
                blocks.append(node)
            elif jump:
                pending.append((node, jump[1]))
            elif line.endswith(" return;"):
                left = begin("return", at)
                falls = [node]
                assert left
            else:
                function.odd = function.odd or f"line: {line}"
            continue
        if jump:
            if line != jump[0]:
                function.odd = function.odd or f"line: {line}"
            pending.append((straight(at), jump[1]))
            current = None
            falls = []
            continue
        use, define, odd = effect(line)
        if odd:
            function.odd = function.odd or f"line: {line}"
            use |= PASSABLE
        node = straight(at)
        node.use |= use & ~node.define
        node.define |= define
        constant = re.fullmatch(r"c\.lr = (0x[0-9a-f]+)u;", line)
        if constant:
            link = int(constant[1], 16)
    if falls:                           # The end of a function without a return.
        begin("return", len(lines))
    for node, label in pending:
        if label not in labels:
            function.odd = function.odd or f"no label {label}"
            continue
        node.next.append(labels[label])


STEP = [(re.compile(pattern), name) for pattern, name in (
    (r"ea = c\.r\[(\d+)\] \+ (0x[0-9a-f]+)u;", "place"),
    (r"ea = .*;", "place unknown"),
    (r"c\.r\[(\d+)\] = c\.r\[(\d+)\] \+ (0x[0-9a-f]+)u;", "add"),
    (r"c\.r\[(\d+)\] = ea;", "take place"),
    (r"c\.r\[(\d+)\] = c\.r\[(\d+)\] \| c\.r\[\2\];", "copy"),
    (r"c\.r\[(\d+)\] = c\.lr;", "from link"),
    (r"c\.lr = c\.r\[(\d+)\];", "to link"),
    (r"wp::wr32(?:_ram)?\(ea, c\.r\[(\d+)\]\);", "store"),
    (r"c\.r\[(\d+)\] = wp::rd32(?:_ram)?\(ea\);", "load"),
    (r"wp::wrf64(?:_ram)?\(ea, c\.f\[(\d+)\]\);", "store double"),
    (r"c\.f\[(\d+)\] = wp::rdf64(?:_ram)?\(ea\);", "load double"),
    (r"wp::store_quantized\(c, (\d+), ea, (0), (\d+), q\);", "store pair"),
    (r"wp::load_quantized\(c, (\d+), ea, (0), (\d+), q\);", "load pair"),
    (r"wp::\w*wrf?(8|16|32|64)\w*\(ea.*", "store other"))]


@functools.lru_cache(maxsize=None)
def step(line):
    for pattern, name in STEP:
        match = pattern.fullmatch(line)
        if match:
            return name, tuple(int(group, 16) if group.startswith("0x") else int(group) for group in match.groups())
    return "other", ()


def signed(value):
    return value - (value >> 31 << 32)


class Frame:
    """What is known about the guest's stack at one place of a function."""
    __slots__ = ("untouched", "places", "slots", "link", "place")

    def __init__(self, untouched, places, slots, link, place):
        self.untouched = untouched      # Kept registers that still hold what the caller had in them.
        self.places = places            # Registers that hold the stack pointer the function started with plus so much.
        self.slots = slots              # What was saved where, relative to that stack pointer.
        self.link = link                # Whether r0 holds the return address.
        self.place = place

    def copy(self):
        return Frame(self.untouched, dict(self.places), dict(self.slots), self.link, self.place)

    def join(self, other):
        """Keeps what holds on both ways. True if that is less than before."""
        untouched = self.untouched & other.untouched
        places = {k: v for k, v in self.places.items() if other.places.get(k) == v}
        slots = {k: v for k, v in self.slots.items() if other.slots.get(k) == v}
        link = self.link and other.link
        changed = untouched != self.untouched or len(places) != len(self.places) or len(slots) != len(self.slots) or link != self.link
        self.untouched, self.places, self.slots, self.link = untouched, places, slots, link
        return changed


class Break(Exception):
    """The function does not follow the calling convention."""


def follow(function, frame, node, final):
    """Takes the frame through a node. In the final round it notes the lines that go, and raises Break where the rules are broken."""
    lines = function.lines

    def broken(why):
        if final:
            raise Break(f"{why}: {lines[at] if at < len(lines) else ''}")

    if node.kind in ("call", "poll", "return", "label"):
        at = node.first
        if node.kind == "call":
            for number in [n for n in frame.places if n != 1 and n < 13]:
                del frame.places[number]
            frame.link = False
            frame.place = None
            if node.use & frame.untouched:
                broken("reads a register of its caller")
        elif node.kind == "return":
            if frame.untouched & KEPT_WHOLE != KEPT_WHOLE:
                broken("does not put back a register")
            if frame.places.get(1) != 0:
                broken("does not put back the stack pointer")
        return
    for at in range(node.first, node.last + 1):
        line = lines[at]
        if not line:
            continue
        name, numbers = step(line)
        if name == "place":
            base = frame.places.get(numbers[0])
            if r(numbers[0]) & frame.untouched:
                broken("reads a register of its caller")
            frame.place = None if base is None else base + signed(numbers[1])
            continue
        if name == "place unknown":
            if tokens(line) & frame.untouched:
                broken("reads a register of its caller")
            frame.place = None
            continue
        use, define, _ = effect(line) if not line.startswith(("if (", "switch", "goto")) else (effect(line)[0], 0, False)
        if name == "store":
            number = numbers[0]
            if frame.place is None:
                if use & frame.untouched:
                    broken("saves a register at an unknown place")
                if number == 0 and frame.link:
                    broken("saves the return address at an unknown place")
                continue
            for slot in [s for s in frame.slots if frame.place - 8 < s < frame.place + 4]:
                if slot + (8 if isinstance(frame.slots[slot], int) and frame.slots[slot] >= 1 << 32 else 4) > frame.place:
                    del frame.slots[slot]
            if number >= 14 and r(number) & frame.untouched:
                frame.slots[frame.place] = r(number)
                if final:
                    function.dropped.add(at)
            elif number == 0 and frame.link:
                frame.slots[frame.place] = LR
                if final:
                    function.dropped.add(at)
            elif number == 1 and frame.places.get(1) is not None:
                frame.slots[frame.place] = ("stack", frame.places[1])
                if final and frame.place < frame.places[1]:
                    function.dropped.add(at)
            continue
        if name == "load":
            number = numbers[0]
            saved = None if frame.place is None else frame.slots.get(frame.place)
            stands = frame.places.pop(number, None)
            if number == 0:
                frame.link = False
            if saved is None:
                frame.untouched &= ~r(number)
            elif isinstance(saved, tuple):
                if number != 1 or stands is None:
                    broken("reads the link between the stack frames")
                elif final:
                    function.replaced[at] = f"c.r[1] = c.r[1] + {saved[1] - stands & 0xFFFFFFFF:#x}u;"
                frame.places[number] = saved[1]
            elif saved == LR:
                if number != 0:
                    broken("reads its return address")
                frame.link = True
                if final:
                    function.dropped.add(at)
            elif saved == r(number):
                frame.untouched |= saved
                if final:
                    function.dropped.add(at)
            else:
                broken("reads a saved register")
                frame.untouched &= ~r(number)
            continue
        if name in ("store double", "store pair"):
            number = numbers[0]
            whole = f(number) if name == "store double" else p(number)
            if frame.place is not None:
                for slot in [s for s in frame.slots if frame.place - 8 < s < frame.place + 8]:
                    if slot + (8 if isinstance(frame.slots[slot], int) and frame.slots[slot] >= 1 << 32 else 4) > frame.place:
                        del frame.slots[slot]
            if number >= 14 and whole & frame.untouched:
                if frame.place is None:
                    broken("saves a register at an unknown place")
                    continue
                frame.slots[frame.place] = whole
                if final:
                    function.dropped.add(at)
            elif use & frame.untouched & ~p(number):
                broken("reads a register of its caller")
            continue
        if name in ("load double", "load pair"):
            number = numbers[0]
            whole = f(number) if name == "load double" else p(number)
            saved = None if frame.place is None else frame.slots.get(frame.place)
            if saved == whole and number >= 14:
                frame.untouched |= whole | f(number)
                if final:
                    function.dropped.add(at)
            else:
                if saved is not None:
                    broken("reads a saved register")
                frame.untouched &= ~define
            continue
        if name == "store other" and frame.place is not None:
            for slot in [s for s in frame.slots if frame.place - 8 < s < frame.place + numbers[0] // 8]:
                if slot + (8 if isinstance(frame.slots[slot], int) and frame.slots[slot] >= 1 << 32 else 4) > frame.place:
                    del frame.slots[slot]
        if use & frame.untouched:
            broken("reads a register of its caller")
        if name == "to link" and numbers[0] == 0 and frame.link:
            if final:
                function.dropped.add(at)
            continue
        if name == "from link":
            frame.places.pop(numbers[0], None)
            if numbers[0] != 0:
                broken("keeps its return address")
            frame.link = True
            if final:
                function.dropped.add(at)
            continue
        place = None
        if name == "add" and numbers[1] in frame.places:
            place = frame.places[numbers[1]] + signed(numbers[2])
        elif name == "take place":
            place = frame.place
        elif name == "copy":
            place = frame.places.get(numbers[1])
            if numbers[1] == 0 and frame.link:
                broken("copies its return address")
        if frame.link and use & r(0):
            broken("reads its return address")
        if define & r(0):
            frame.link = False
        for number in [n for n in frame.places if define & r(n)]:
            del frame.places[number]
        if place is not None:
            frame.places[numbers[0]] = place
        elif define & R1:
            broken("moves the stack pointer")
        frame.untouched &= ~define


def check_convention(function):
    """Finds the lines that save and restore registers. Raises Break if the function does not follow the calling convention."""
    if not any("c.r[1] =" in line or re.search(r"c\.(?:r|f|ps1)\[(?:1[4-9]|2\d|3[01])\]", line) or "c.lr" in line for line in function.lines):
        return
    nodes = function.nodes
    before = {0: Frame(KEPT, {1: 0}, {}, False, None)}
    waiting = [0]
    rounds = 0
    while waiting:
        rounds += 1
        if rounds > 40 * len(nodes) + 1000:
            raise Break("does not settle")
        index = waiting.pop()
        frame = before[index].copy()
        follow(function, frame, nodes[index], False)
        for following in nodes[index].next:
            if following not in before:
                before[following] = frame.copy()
                waiting.append(following)
            elif before[following].join(frame):
                waiting.append(following)
    for index, frame in before.items():
        follow(function, frame.copy(), nodes[index], True)
    for node in nodes: # Without the lines that go.
        if node.kind == "lines":
            node.use = node.define = 0
            for at in range(node.first, node.last + 1):
                if function.lines[at] and at not in function.dropped:
                    use, define, _ = effect(function.replaced.get(at, function.lines[at]))
                    node.use |= use & ~node.define
                    node.define |= define


def spread(start, neighbours, visit):
    """Visits functions until none changes any more. visit returns the functions that have to be looked at again."""
    waiting = collections.deque(start)
    inside = set(waiting)
    while waiting:
        item = waiting.popleft()
        inside.discard(item)
        for other in visit(item):
            if other not in inside:
                inside.add(other)
                waiting.append(other)


class Program:
    def __init__(self, sources, localizer, dol, host_addresses):
        self.localizer = localizer
        self.functions = {}
        self.dol = dol
        self.odd = collections.Counter()
        self.unusual_results = []
        self.constants = {}
        for file, text in sources.items():
            for match in FUNCTION.finditer(text):
                if match[1] not in localizer.helpers or localizer.expanded(match[1]) is None:
                    self.functions[match[1]] = Function(match[1], file, match[2])
        self.find_small_data()
        for function in self.functions.values():
            self.read(function)
        self.find_taken(host_addresses)
        self.classify()
        self.find_writes()
        self.find_values()

    def find_small_data(self):
        """The two registers that point to the small data areas and never change."""
        both = [rf"c\.r\[{number}\] = (0x[0-9a-f]+)u;\n *c\.r\[{number}\] = c\.r\[{number}\] \| (0x[0-9a-f]+)u;" for number in (2, 13)]
        found = {match.groups() for function in self.functions.values() for match in re.finditer(r"\n *".join(both), function.text)}
        if len(found) != 1:
            raise SystemExit(f"the pointers to the small data areas are not set exactly once: {found}")
        values = [int(value, 16) for value in found.pop()]
        self.constants = {2: values[0] | values[1], 13: values[2] | values[3]}

    def read(self, function):
        text = function.text
        body = localize.COUNTING.sub(lambda loop: f"    c.r[{loop[2]}] = c.r[{loop[2]}] + {loop[3]} * c.ctr;\n    c.ctr = 0;\n", text)
        body = localize.known_places(body)
        body = localize.CALL.sub(self.localizer.written_out, body)
        body = localize.RESUME.sub("", body)
        body = RESUMED.sub("", body)
        lines = []
        previous = ""
        for line in body.splitlines():
            line = line.strip()
            each = EACH.match(line)
            place = re.fullmatch(r"ea = c\.r\[(\d+)\] \+ (0x[0-9a-f]+)u;", previous) if each else None
            if each and place and int(place[1]) < int(each[2]):
                for number in range(int(each[2]), 32):
                    lines.append(f"ea = c.r[{place[1]}] + {int(place[2], 16) + 4 * (number - int(each[2])) & 0xFFFFFFFF:#x}u;")
                    lines.append(each[3].strip().replace("c.r[k]", f"c.r[{number}]"))
                    if place[1] == "1":
                        lines[-1] = lines[-1].replace("32(ea", "32_ram(ea")
            else:
                if each:
                    function.odd = f"line: {line}"
                # The guest compiler aligns loops with an instruction that changes nothing.
                lines.append("" if re.fullmatch(r"c\.r\[(\d+)\] = c\.r\[\1\] \| 0x0u;", line) else line)
            previous = line
        function.lines = lines
        if function.name[2:3] != "h" and re.search(r"^\s*(?:hook|handler)\(c", text, re.M):
            function.opaque = True
            function.odd = "hook or replacement"
        if function.name in self.localizer.native:
            function.opaque = True
            function.odd = "native version"
        if re.search(r"c\.r\[(?:2|13)\] = |wp::mtcrf\(|c\.fpscr \|= ", text):
            function.odd = function.odd or "sets a register for the whole program"
        build(function, self.localizer.calls)
        if not function.odd and "wp::cr_get(c, 6)" in text and 1 in localize.comparison_fields(lines)[1]:
            # It stores every register that may hold an argument, and callers set only some of them.
            function.opaque = True
            function.odd = "variable number of arguments"
        if "wp::mfcr(" in text and not function.odd:
            stripped = [line for line in lines]
            if any("wp::mfcr(" in line and (not localize.CR_ALL.fullmatch(line) or localize.bit_taken(stripped, at) is None) for at, line in enumerate(stripped)):
                function.odd = "reads all comparison results"

    def find_taken(self, host_addresses):
        """Functions whose address appears in the data, is put together in the code, or is known to the host."""
        known = {int(name[-8:], 16) for name in self.functions}
        found = set(host_addresses) & known
        for section in self.dol.sections:
            if not section.executable:
                data = self.dol.section_bytes(section)
                found |= known.intersection(struct.unpack(f">{len(data) // 4}I", data[:len(data) // 4 * 4]))
        high = re.compile(r"c\.r\[(\d+)\] = (0x[0-9a-f]+)u;")
        low = re.compile(r"c\.r\[(\d+)\] = c\.r\[(\d+)\] [+|] (0x[0-9a-f]+)u;")
        for function in self.functions.values():
            upper = {}
            for line in function.lines:
                match = high.fullmatch(line)
                if match:
                    upper.setdefault(match[1], set()).add(int(match[2], 16))
                    continue
                match = low.fullmatch(line)
                if match:
                    found |= known.intersection((value + int(match[3], 16)) & 0xFFFFFFFF for value in upper.get(match[2], ()))
                    if match[2] in upper: # The sum may be the start of another one.
                        upper.setdefault(match[1], set()).update({(value + int(match[3], 16)) & 0xFFFFFFFF for value in upper[match[2]]} if match[1] != match[2] else ())
        for function in self.functions.values():
            if int(function.address, 16) in found or function.name.startswith("f_hooked"):
                function.taken = True

    def targets(self, node):
        return [self.functions[name] for name in ([node.target] if node.target else [f"f_{node.expected:08x}"] if node.expected else []) if name in self.functions]

    def classify(self):
        for function in self.functions.values():
            for node in function.nodes:
                if node.kind == "call":
                    if node.target and node.target not in self.functions:
                        function.odd = function.odd or f"calls {node.target}"
                        function.breaks = True
                    for target in self.targets(node):
                        target.callers.add(function.name)
            if function.opaque:
                continue
            try:
                check_convention(function)
            except Break as reason:
                function.dropped.clear()
                function.replaced.clear()
                function.odd = function.odd or str(reason).split(":")[0]
                function.breaks = True
        for function in self.functions.values():
            if function.odd:
                continue
            broken = [node.target for node in function.nodes if node.kind == "call" and node.target and self.functions[node.target].breaks]
            if broken:
                function.odd = "calls a function that does not follow the calling convention"
        for function in self.functions.values():
            function.lifted = function.odd is None

    def find_writes(self):
        """Volatile registers a function may change, also through what it calls."""
        for function in self.functions.values():
            for node in function.nodes:
                function.writes |= node.define
                if node.kind == "call" and (node.target is None or node.target not in self.functions):
                    function.writes |= VOLATILE
            if function.opaque or not function.lifted and "line" in (function.odd or ""):
                function.writes |= VOLATILE
            function.writes &= VOLATILE

        def visit(name):
            function = self.functions[name]
            again = []
            for caller in function.callers:
                other = self.functions[caller]
                if function.writes & ~other.writes:
                    other.writes |= function.writes
                    again.append(caller)
            return again
        spread(self.functions, None, visit)
        for function in self.functions.values():
            self.find_sources(function)

    def find_sources(self, function):
        """Where the values that reach every node come from."""
        nodes = function.nodes
        if not nodes:
            return
        nodes[0].entry = VOLATILE
        waiting = [0]
        seen = {0}
        while waiting:
            index = waiting.pop()
            node = nodes[index]
            if node.kind == "call":
                target = self.functions.get(node.target) if node.target else None
                entry, own, result = 0, 0, RESULTS & (target.writes if target else VOLATILE)
            else:
                entry, own, result = node.entry & ~node.define, node.own | node.define & VOLATILE, node.result & ~node.define
            for following in node.next:
                other = nodes[following]
                if following not in seen or entry & ~other.entry or own & ~other.own or result & ~other.result:
                    seen.add(following)
                    other.entry |= entry
                    other.own |= own
                    other.result |= result
                    waiting.append(following)
        for index in seen:
            node = nodes[index]
            if node.kind == "lines":
                function.unruly |= node.use & VOLATILE & ~(node.entry | node.own | node.result)

    @staticmethod
    def arguments(node):
        """The registers a call through a pointer may read: those that hold a value and stand in a row, as arguments do."""
        holds = node.entry | node.own | node.result
        mask = 0
        missing = 0
        for number in INTEGER_ARGUMENTS:
            if holds & r(number):
                mask |= r(number)
                missing = 0
            else:
                missing += 1 # One is left out in front of a 64-bit argument.
                if missing == 2:
                    break
        for number in FLOAT_ARGUMENTS:
            if not holds & f(number):
                break
            mask |= f(number) | p(number) & holds
        return mask

    def needs_of(self, target, node):
        if target.opaque:
            return R1, self.arguments(node) | (0 if "variable" in target.odd else target.reads & ~R1 | target.passes)
        if target.lifted:
            return target.reads, target.passes
        return R1, target.reads & ~R1 | target.passes

    def needs(self, node):
        """(registers a call reads as parameters, registers it needs in Cpu) as known so far."""
        values = memory = 0
        for target in self.targets(node):
            more, needed = self.needs_of(target, node)
            values |= more
            memory |= needed
        if node.target is None:
            memory |= self.arguments(node)
            values |= R1
        return values, memory

    def analyse(self, function):
        """One round over a function: what it reads and what it wants from others. Returns the functions to look at again."""
        again = set()
        nodes = function.nodes
        waiting = list(range(len(nodes)))
        before = {}
        needs = {}
        previous = [[] for _ in nodes]
        for index, node in enumerate(nodes):
            for following in node.next:
                previous[following].append(index)
        inside = set(waiting)
        while waiting:
            index = waiting.pop()
            inside.discard(index)
            node = nodes[index]
            live = memory = 0
            for following in node.next:
                values = before.get(following)
                if values:
                    live |= values[0]
                    memory |= values[1]
            node.live, node.memory = live, memory
            if node.kind == "return":
                wanted = function.wanted | function.kept
                rest = wanted & ~function.primary
                live = wanted & function.primary | rest & node.own
                memory = rest & ~node.own & (node.entry | node.result)
            elif node.kind == "call":
                if index not in needs:
                    needs[index] = self.needs(node)
                values, in_memory = needs[index]
                # What this function has set goes to Cpu at the call. What comes from its caller or an earlier call is there already.
                node.stored = in_memory & node.own
                there = in_memory & ~node.own & (node.entry | node.result)
                # What the last call left in a register that is not for results is nothing a caller hands on.
                values &= node.entry | node.own | node.result | ~VOLATILE
                live = live & ~VOLATILE | values | node.stored | node.use
                memory = there
            else:
                live = live & ~node.define | node.use
                memory &= ~node.define
            if before.get(index) != (live, memory):
                before[index] = (live, memory)
                for other in previous[index]:
                    if other not in inside:
                        inside.add(other)
                        waiting.append(other)
        for node in nodes:
            if node.kind != "call":
                continue
            wanted = node.live & function.results()
            for target in self.targets(node):
                kept = node.memory & target.writes
                missing = wanted & ~target.wanted
                if missing or kept & ~target.kept:
                    target.wanted |= wanted
                    target.kept |= kept
                    again.add(target.name)
        reads, passes = before.get(0, (0, 0))
        # A kept register that seems to be read before it is set: on a way the compiler knew nobody takes.
        function.unset = reads & KEPT
        reads &= VOLATILE | R1
        if reads & ~function.reads or passes & ~function.passes:
            function.reads |= reads
            function.passes |= passes
            again |= function.callers
        return again

    def find_values(self):
        hooks = {name.replace("hooked_", ""): name for name in self.functions if name.startswith("f_hooked")}
        for function in self.functions.values():
            if function.taken:
                function.wanted |= RESULTS & function.writes
            function.primary = r(3)

        def visit(name):
            function = self.functions[name]
            again = self.analyse(function) if not (function.opaque and function.name in hooks) else set()
            if function.name in hooks: # A hook hands on to the function behind it.
                behind = self.functions[hooks[function.name]]
                if behind.reads & ~function.reads or behind.passes & ~function.passes:
                    function.reads |= behind.reads
                    function.passes |= behind.passes
                    again |= function.callers
                if function.wanted & ~behind.wanted or function.kept & ~behind.kept:
                    behind.wanted |= function.wanted
                    behind.kept |= function.kept
                    again.add(behind.name)
            elif function.name.startswith("f_hooked"):
                front = self.functions["f_" + function.address]
                if function.reads & ~front.reads or function.passes & ~front.passes:
                    again.add(front.name)
            return again

        for _ in range(8):
            spread(self.functions, None, visit)
            wrong = [function for function in self.functions.values() if function.lifted and (function.reads | function.wanted) & ~(PASSABLE | R1)]
            if not wrong:
                break
            for function in wrong:
                function.lifted = False
                function.odd = "hands on more than ordinary registers: " + " ".join(names((function.reads | function.wanted) & ~(PASSABLE | R1)))
        else:
            raise SystemExit("lift.py: the analysis does not settle")
        # The value most callers want is the one returned; the others go through Cpu.
        votes = collections.defaultdict(collections.Counter)
        for function in self.functions.values():
            for node in function.nodes:
                if node.kind == "call":
                    for target in self.targets(node):
                        for one in (r(3), f(1)):
                            if node.live & one:
                                votes[target.name][one] += 1
                    if node.target is None and node.live & VOLATILE & ~RESULTS:
                        self.unusual_results.append((function.name, function.lines[node.first], node.live & VOLATILE & ~RESULTS))
        for function in self.functions.values():
            choice = votes[function.name]
            function.primary = f(1) if choice[f(1)] > choice[r(3)] else r(3)
        spread(self.functions, None, visit)


REGISTER = [f"r[{n}]" for n in range(32)] + [f"f[{n}]" for n in range(32)] + [f"ps1[{n}]" for n in range(32)] + ["xer_ca", "ctr", "lr"]
PARAMETER = [f"a{n}" for n in range(32)] + [f"af{n}" for n in range(32)] + [f"ap{n}" for n in range(32)]
CONSTANT = re.compile(r"wp::rdf(32|64)_ram_at\(c\.r\[(2)\], (-?\d+)\)")
COMPARISON = re.compile(r"\bwp::(compare_\w+|cr_get|cr_set|record)\(c, ")
QUANTIZED = re.compile(r"\bwp::(load|store)_quantized\(c, (\d+, \w+, \d+, (\d+), \w+\))")
WHOLE = re.compile(r"\bc\.(msr|fpscr|spr\[|sr\[)")
FLOAT_LOADED = re.compile(r"c\.f\[(\d+)\] = wp::rdf(32|64(?!\())((?:_ram)?(?:_at)?|_fixed)\((.*)\);")
FLOAT_STORED = re.compile(r"wp::wrf(32|64(?!\())((?:_ram)?(?:_at)?|_fixed)\((.*), (static_cast<float>\()?c\.f\[(\d+)\]\)?\);")
FLOAT_CONSTANT = re.compile(r"c\.f\[(\d+)\] = wp::float_constant\(0x([0-9a-f]{8})u\);")
PLAIN_PAIR = re.compile(r"^( *ea = c\.r\[(\d+)\] \+ (0x[0-9a-f]+)u;\n) *wp::(load|store)_quantized\(wp::g_state, c, 0u, (\d+), ea, ([01]), 0, q\);$", re.M)
PACKED = re.compile(r"^( *ea = c\.r\[(\d+)\] \+ (0x[0-9a-f]+)u;\n) *wp::(load|store)_quantized\(wp::g_state, c, wp::g_state\.spr\[wp::kSprGqr0 \+ ([2-7])\], (\d+), ea, ([01]), \5, q\);$", re.M)
HALF_AT = re.compile(r"wp::(load|store)_half_at\(c, (\d+), c\.r\[(\d+)\], (-?\d+)\);")
PACKED_AT = re.compile(r"wp::(load|store)_packed_at<(\d), (true|false)>\(wp::g_state, c, (\d+), c\.r\[(\d+)\], (-?\d+)\);")
ACCESS_AT = re.compile(r"\bwp::((?:rd|wr)f?(?:8|16|32|64)(?:_raw)?)(?:_ram)?_at\(c\.r\[(\d+)\], (-?\d+)")
WORD_CHANGED = re.compile(r"\bc\.r\[(\w+)\] (?:=|[-+|&^]=)|\bc\.r\[(\w+)\](?:\+\+|--)")
FLOAT_CHANGED = re.compile(r"\bc\.f\[(\d+)\] = |\bwp::(?:ps_\w+|load_quantized|load_pair_at|load_half_at|load_packed_at<\d, [\w, ]+>)\((?:wp::g_state, )?c, (?:wp::g_state\.spr\[[^]]*\], |0u, )?(\d+)")
COUNTED = re.compile(r"c\.r\[(\d+)\] = c\.r\[(\d+)\] \+ 0x([0-9a-f]+)u;")
JUMP = re.compile(r"\bgoto (L_\w+);")
# Sets up the floating point registers, and the restart of a program under a debugger, which the game never does.
QUANTIZER_WRITERS = {"f_8028d620", "f_8040f740"}

PRELUDE = """#include "matrix_direct.h"
#define WP_LIFTED_POLL do { if (--::wp::g_poll_counter == 0) [[unlikely]] { ::wp::g_state.r[1] = c.r[1]; ::wp::poll_interrupts(::wp::g_state); } } while (0)
"""


# Native versions that take their arguments as parameters (game/matrix_direct.h) and give nothing back, with the registers.
DIRECT_NATIVES = {"matrix_copy": (3, 4), "matrix_identity": (3,), "matrix_to_rotation": (3, 4), "matrix_concat": (3, 4, 5), "matrix_transform_point": (3, 4, 5)}


def copies_of_floats(lines):
    """A value that is loaded and stored again goes the way of an integer: the shape it has in memory is kept beside it.
    Only looks from one label to the next."""
    source, needed, stores = {}, {}, {}
    for at, line in enumerate(lines):
        stored = FLOAT_STORED.fullmatch(line)
        if stored and bool(stored[4]) == (stored[1] == "32") and source.get(stored[5], (None,))[0] == stored[1]:
            stores[at] = source[stored[5]][1]
            if isinstance(stores[at], int):
                needed[stores[at]] = stored[1]
        elif re.fullmatch(r"L_\w+:|case .*|default:.*", line):
            source.clear()
        for changed in FLOAT_CHANGED.finditer(line):
            source.pop(changed[1] or changed[2], None)
        loaded = FLOAT_LOADED.fullmatch(line)
        if loaded:
            source[loaded[1]] = loaded[2], at
        constant = FLOAT_CONSTANT.fullmatch(line)
        if constant: # Constants are written in the order of the game's memory at once.
            source[constant[1]] = "32", f"0x{bytes.fromhex(constant[2])[::-1].hex()}u"
    names = {at: f"raw{number}" for number, at in enumerate(sorted(needed))}
    out = []
    for at, line in enumerate(lines):
        if at in names:
            register, size, kind, place = FLOAT_LOADED.fullmatch(line).groups()
            out.append(f"{names[at]} = wp::rd{size}_raw{kind}({place});")
            line = f"c.f[{register}] = wp::{'float' if size == '32' else 'double'}_of_raw({names[at]});"
        elif at in stores:
            size, kind, place = FLOAT_STORED.fullmatch(line).groups()[:3]
            line = f"wp::wr{size}_raw{kind}({place}, {names.get(stores[at], stores[at])});"
        out.append(line)
    return [f"[[maybe_unused]] uint{needed[at]}_t {name};" for at, name in names.items()], out, len(stores)


def known_addresses(lines, start):
    """Accesses whose register holds an address written in the code before, or one on the function's own stack: the compiler
    then sees which of them meet in the same place. start: registers the whole program keeps."""
    known = dict(start)
    out = []
    number = 0

    def fixed(match):
        nonlocal number
        base = known.get(int(match[2]))
        if base is None:
            return match[0]
        if isinstance(base, tuple):
            number += 1
            return f"wp::{match[1]}_ram_at(c.r[1], {base[0] + int(match[3])}"
        address = (base + int(match[3])) & 0xFFFFFFFF
        if not (0x80000000 <= address < 0x81800000 or 0x90000000 <= address < 0x94000000):
            return match[0]
        number += 1
        return f"wp::{match[1]}_fixed({address:#x}u"

    for line in lines:
        if re.fullmatch(r"L_\w+:|case .*|default:.*", line):
            known = dict(start)
        line = ACCESS_AT.sub(fixed, line)
        half = HALF_AT.fullmatch(line)
        if half and int(half[3]) in known:
            place = fixed(re.match(r"(rdf32|wrf32)\((\d+), (-?\d+)", f"{'rdf32' if half[1] == 'load' else 'wrf32'}({half[3]}, {half[4]}"))
            if place.startswith("wp::"):
                line = f"c.f[{half[2]}] = {place});" if half[1] == "load" else f"{place}, static_cast<float>(c.f[{half[2]}]));"
                if half[1] == "load":
                    out.append(line)
                    line = f"c.ps1[{half[2]}] = 1.0;"
        packed = PACKED_AT.fullmatch(line)
        if packed and isinstance(known.get(int(packed[5])), tuple):
            line = f"wp::{packed[1]}_packed_at<{packed[2]}, {packed[3]}, true>(wp::g_state, c, {packed[4]}, c.r[1], {known[int(packed[5])][0] + int(packed[6])});"
        value = None
        assigned = re.fullmatch(r"c\.r\[(\d+)\] = (?:c\.r\[(\d+)\] ([+|]) )?(?:0x([0-9a-f]+)u|c\.r\[(\d+)\]);", line)
        if assigned:
            number_of = lambda group: known.get(int(assigned[group])) if assigned[group] else None
            right = int(assigned[4], 16) if assigned[4] else number_of(5)
            left = number_of(2)
            if not assigned[2]:
                value = right
            elif assigned[2] == "1" and assigned[3] == "+" and isinstance(right, int) and assigned[1] != "1":
                value = signed(right),
            elif isinstance(left, tuple):
                if isinstance(right, int) and assigned[3] == "+":
                    value = left[0] + signed(right),
                elif assigned[2] == assigned[5]:
                    value = left
            elif isinstance(left, int) and isinstance(right, int):
                value = (left + right if assigned[3] == "+" else left | right) & 0xFFFFFFFF
        for changed in WORD_CHANGED.finditer(line):
            name = changed[1] or changed[2]
            if name == "1":
                known = {register: place for register, place in known.items() if not isinstance(place, tuple)}
            elif name.isdigit():
                known.pop(int(name), None)
            else:
                known = dict(start)
        if value is not None:
            known[int(assigned[1])] = value
        out.append(line)
    return out, number


def ends_by_itself(lines, first, last):
    """Whether the loop from the label at first to the jump back at last has a register that goes one way with every round
    and decides about the next one, and calls nothing. It then needs no look at the interrupts: they wait until it is done."""
    inside = lines[first + 1:last]
    if any(re.search(r"\b[ft]_[0-9a-f]{8}\(|\bwp::call\(|WP_LIFTED_POLL|\bgoto R_|\bcase\b|_fifo\(", line) for line in inside):
        return False
    labels = {line[:-1]: first + 1 + at for at, line in enumerate(inside) if line.startswith("L_")}

    def always(at):
        """Whether no jump inside the loop leads past the line."""
        return not any(first < start < at < labels.get(target, 0) for start, target in jumps)

    jumps = [(first + 1 + at, jump[1]) for at, line in enumerate(inside) for jump in JUMP.finditer(line)]
    condition = lines[last - 1]
    if condition == "if (c.ctr != 0) {":
        changes = [at for at in range(first + 1, last - 1) if "c.ctr" in lines[at]]
        return len(changes) == 1 and lines[changes[0]] == "c.ctr--;" and always(changes[0])
    field = re.fullmatch(r"if \((!?)(wp_cr\d)\.(lt|gt|eq)\) \{", condition)
    if not field:
        return False
    compared = next((at for at in range(last - 2, first, -1) if re.search(rf"\(?{field[2]}\b", lines[at])), None)
    if compared is None or not always(compared):
        return False
    test = re.fullmatch(r"wp::compare_(?:un)?signed\(\w+, c\.r\[(\d+)\], (.*)\);", lines[compared])
    if not test:
        return False
    for number in re.findall(r"c\.r\[(\d+)\]", f"c.r[{test[1]}] {test[2]}"):
        changes = [at for at in range(first + 1, last) if re.match(rf"c\.r\[{number}\] = ", lines[at])]
        step = COUNTED.fullmatch(lines[changes[0]]) if len(changes) == 1 else None
        if step and step[2] == number and always(changes[0]) and int(step[3], 16) in (*range(1, 65), *range((1 << 32) - 64, 1 << 32)):
            return True
    return False


def bits(mask):
    return [n for n in range(99) if mask >> n & 1]


def lifted_name(function):
    return "t" + function.name[1:]


def signature(function, parameters=True):
    kind = "void" if not function.returns() else "uint32_t" if function.primary < 1 << 32 else "double"
    values = ", ".join(("uint32_t" if n < 32 else "double") + (" " + PARAMETER[n] if parameters else "") for n in bits(function.reads))
    return f"{kind} {lifted_name(function)}({values})"


class Writer:
    """Writes the lifted functions."""

    def __init__(self, program):
        self.program = program
        self.constants = self.find_constants()
        self.check_quantizers()
        self.counts = collections.Counter()
        self.local = set()
        for function in program.functions.values():
            if function.lifted and all(program.functions[caller].file == function.file or not program.functions[caller].lifted for caller in function.callers):
                self.local.add(function.name)

    def find_constants(self):
        """The section of small constants, unless something is written there."""
        base = self.program.constants[2]
        section = next((s for s in self.program.dol.sections if s.address <= base - 0x8000 < s.address + s.size), None)
        if section is None:
            return None
        for function in self.program.functions.values():
            for at, line in enumerate(function.lines[1:]):
                if not line.startswith(("wp::wr", "wp::store")):
                    continue
                place = re.fullmatch(r"ea = c\.r\[2\] \+ (0x[0-9a-f]+)u;", function.lines[at])
                if place and section.address <= base + signed(int(place[1], 16)) < section.address + section.size:
                    raise SystemExit(f"lift.py: {function.name} writes to the small constants")
        return section

    def check_quantizers(self):
        """The first quantization setting stays 0, which stands for plain floats."""
        for function in self.program.functions.values():
            if function.name not in QUANTIZER_WRITERS and any(line.startswith("c.spr[912] = ") for line in function.lines):
                raise SystemExit(f"lift.py: {function.name} sets the first quantization register")

    def constant(self, match):
        address = self.program.constants[2] + int(match[3])
        size = int(match[1]) // 8
        section = self.constants
        if section is None or not section.address <= address <= section.address + section.size - size:
            return match[0]
        self.counts["constants"] += 1
        data = self.program.dol.section_bytes(section)[address - section.address:][:size]
        return f"wp::float_constant(0x{data.hex()}u)" if size == 4 else f"wp::double_constant(0x{data.hex()}ull)"

    def call(self, function, node, link):
        """The statements of a call."""
        program = self.program
        out = []
        after = node.live & function.results()

        def stored(mask):
            return [f"wp::g_state.{REGISTER[n]} = c.{REGISTER[n]};" for n in bits(node.own & mask)]

        def through_cpu(statement, needed):
            lines = [*stored(needed), "wp::g_state.r[1] = c.r[1];"]
            if link:
                lines.append(f"wp::g_state.lr = {link:#x}u;")
            lines.append(statement)
            return lines + [f"c.{REGISTER[n]} = wp::g_state.{REGISTER[n]};" for n in bits(after)]

        def direct(target):
            needed = program.needs_of(target, node)[1]
            if not target.lifted:
                statements = through_cpu(f"{target.name}(wp::g_state);", needed)
                native = self.program.localizer.native.get(target.name)
                registers = DIRECT_NATIVES.get(native)
                # They change no register in Cpu either, so what was set before the call is still there and in the locals.
                if registers and not after & ~(needed & node.own):
                    self.counts["natives called directly"] += 1
                    values = ", ".join(f"c.r[{n}]" for n in registers)
                    before = stored(needed) if node.memory else []
                    return [*before, f"if (!wp::game::direct::{native}({values})) [[unlikely]] {{", *statements, "}"]
                if registers:
                    self.counts["natives called through Cpu"] += 1
                return statements
            values = ", ".join(f"c.{REGISTER[n]}" for n in bits(target.reads))
            statement = f"{lifted_name(target)}({values});"
            lines = stored(needed)
            result = target.returns()
            if result:
                register = REGISTER[bits(result)[0]]
                if after & result:
                    lines.append(f"c.{register} = {statement}")
                    if node.memory & result:
                        lines.append(f"wp::g_state.{register} = c.{register};")
                elif node.memory & result:
                    lines.append(f"wp::g_state.{register} = {statement}")
                else:
                    lines.append(statement)
            else:
                lines.append(statement)
            return lines + [f"c.{REGISTER[n]} = wp::g_state.{REGISTER[n]};" for n in bits(after & ~target.primary)]

        if node.target:
            return out + direct(program.functions[node.target])
        expression = CALL_POINTER.fullmatch(function.lines[node.first])[1]
        general = through_cpu(f"wp::call(wp::g_state, {expression});", program.arguments(node))
        targets = program.targets(node)
        if targets and expression == "c.ctr":
            self.counts["direct calls"] += 1
            return out + [f"if (c.ctr == {node.expected:#x}u) [[likely]] {{", *direct(targets[0]), "} else {", *general, "}"]
        return out + general

    def leave(self, function, node):
        """The statements of a return."""
        rest = (function.wanted | function.kept) & ~function.primary & node.own
        out = [f"wp::g_state.{REGISTER[n]} = c.{REGISTER[n]};" for n in bits(rest)]
        result = function.returns()
        out.append(f"return c.{REGISTER[bits(result)[0]]};" if result else "return;")
        return out

    def write(self, function):
        calls = {node.first: node for node in function.nodes if node.kind == "call"}
        returns = {node.first: node for node in function.nodes if node.kind == "return"}
        places = [at for at, line in enumerate(function.lines) if line and at not in function.dropped and not line.startswith(("WP_ENTER", "[[maybe_unused]]"))]
        body = "\n".join("    " + function.replaced.get(at, function.lines[at]) for at in places) + "\n"
        if "c.f[" in body or "wp::ps_" in body:
            body = localize.in_single_precision(body, True)
        conditions, body = localize.local_comparisons(body)
        out = []
        link = None
        lines = body.splitlines() if places else []
        assert len(lines) == len(places)
        for at, line in zip(places, lines):
            line = line.strip()
            constant = re.fullmatch(r"c\.lr = (0x[0-9a-f]+)u;", line)
            if constant:
                link = int(constant[1], 16)
                continue
            if at in calls:
                statements = self.call(function, calls[at], link)
                link = None
                if line.startswith("case "):
                    out.append(line.split(":")[0] + ": {")
                    out += statements + self.leave(function, returns[at]) + ["}"]
                else:
                    out += statements
                continue
            if at in returns:
                statements = self.leave(function, returns[at])
                if line.startswith("if ("):
                    out.append(line[:-len("return;")] + "{ " + " ".join(statements) + " }")
                else:
                    out += statements
                continue
            if line == "WP_POLL(c);":
                out.append("WP_LIFTED_POLL;")
                continue
            line = COMPARISON.sub(r"wp::\1(wp::g_state, ", line)
            line = QUANTIZED.sub(r"wp::\1_quantized(wp::g_state, c, wp::g_state.spr[wp::kSprGqr0 + \3], \2", line)
            line = WHOLE.sub(r"wp::g_state.\1", line)
            line = line.replace("wp::unresolved_jump(c, ", "wp::unresolved_jump(wp::g_state, ")
            out.append(line)
        if len(function.lines) in returns:
            out += self.leave(function, returns[len(function.lines)])
        text = "".join(f"    {line}\n" if not line.endswith(":") or line.startswith("case") else line + "\n" for line in out)
        text = CONSTANT.sub(self.constant, localize.at_offsets(text)).replace("wp::g_state.spr[wp::kSprGqr0 + 0]", "0u")
        def pair(match):
            offset = signed(int(match[3], 16))
            return f"{match[1]}wp::{match[4]}_{'half' if match[6] == '1' else 'pair'}_at(c, {match[5]}, c.r[{match[2]}], {offset});"

        def packed(match):
            offset = signed(int(match[3], 16))
            self.counts["packed numbers"] += 1
            return f"{match[1]}wp::{match[4]}_packed_at<{match[5]}, {'true' if match[7] == '1' else 'false'}>(wp::g_state, c, {match[6]}, c.r[{match[2]}], {offset});"

        text = PACKED.sub(packed, PLAIN_PAIR.sub(pair, text))
        lines, number = known_addresses([line.strip() for line in text.splitlines()], self.program.constants)
        self.counts["fixed addresses"] += number
        raw, lines, number = copies_of_floats(lines)
        self.counts["floats copied"] += number
        labels = {line[:-1]: at for at, line in enumerate(lines) if re.fullmatch(r"L_\w+:", line)}
        for at, line in enumerate(lines):
            if line == "WP_LIFTED_POLL;":
                back = JUMP.fullmatch(lines[at + 1])
                start = labels.get(back[1]) if back else None
                self.counts["polls"] += 1
                if start is not None and start < at and ends_by_itself(lines, start, at):
                    lines[at] = ""
                    self.counts["polls left out"] += 1
        text = "".join(f"    {line}\n" if not line.endswith(":") or line.startswith("case") else line + "\n" for line in lines if line)
        for number, value in self.program.constants.items():
            text = text.replace(f"c.r[{number}]", f"{value:#x}u")
        if re.search(r"\(c(?=[,)])", re.sub(r"wp::(?:\w+)\((?:wp::g_state, )?c(?=, )", "", text)):
            raise SystemExit(f"lift.py: {function.name} still hands its registers on:\n{text[:3000]}")
        head = "    [[maybe_unused]] uint32_t ea;\n    [[maybe_unused]] uint32_t q;\n    [[maybe_unused]] wp::Cpu c;\n"
        head += "".join(f"    c.{REGISTER[n]} = {PARAMETER[n]};\n" for n in bits(function.reads))
        head += "".join(f"    c.{REGISTER[n]} = 0;\n" for n in bits(function.unset))
        head += "".join(f"    {line}\n" for line in raw)
        self.counts["lifted"] += 1
        hot = "[[gnu::hot]] " if function.name in self.program.localizer.hot else ""
        storage = "static " if function.name in self.local else ""
        result = function.returns()
        arguments = ", ".join("stack" if n == 1 else f"c.{REGISTER[n]}" for n in bits(function.reads))
        call = (f"c.{REGISTER[bits(result)[0]]} = " if result else "") + f"{lifted_name(function)}({arguments});"
        if function.reads & R1: # The function leaves its own stack pointer there when it calls something through Cpu.
            call = f"const uint32_t stack = c.r[1];\n    {call}\n    c.r[1] = stack;"
        return (f'#line 1 "{lifted_name(function)}"\n{hot}{storage}{signature(function)} {{\n{head}{conditions}{text}}}\n'
                f'#line 1 "{function.name}"\n{"" if function.taken else "[[gnu::cold]] "}void {function.name}([[maybe_unused]] wp::Cpu& c) {{\n    {call}\n}}\n')

    def declarations(self, file):
        """The lifted functions a file calls or defines."""
        found = set()
        for function in self.program.functions.values():
            if function.file != file:
                continue
            if function.lifted:
                found.add(function.name)
                for node in function.nodes:
                    if node.kind == "call":
                        found |= {target.name for target in self.program.targets(node)}
        out = []
        for name in sorted(found):
            function = self.program.functions[name]
            if function.lifted:
                out.append(("static " if name in self.local else "") + signature(function, False) + ";\n")
            else:
                out.append(f"void {name}(wp::Cpu&);\n")
        return PRELUDE + "namespace wp { struct Cpu; }\n" + "".join(out)


def names(mask):
    return [("r%d" % n if n < 32 else "f%d" % (n - 32) if n < 64 else "p%d" % (n - 64) if n < 96 else ("ca", "ctr", "lr")[n - 96]) for n in range(99) if mask >> n & 1]
