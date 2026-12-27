"""The table of stencils (docs/spec/native-code.md section 10) that src/blocks/stitch.cpp puts scripts together from.

    python tools/stencils/make.py --program reck2-stencils --kit DIR --clang DIR [--sysroot DIR] [--work DIR] [--check]

compiles the source that --program (this folder's stencils.cpp) writes for src/blocks/stencils/sites.txt, and writes
the table of the kit's machine beside that, windows-x64.inc, windows-x86.inc, linux-x64.inc, macos-arm64.inc,
android-arm64.inc or linux-arm64.inc, which is committed: no build of an engine runs this. --check compares with the file
that is there instead, and ends with status 1 if they differ; only the same Clang makes the same code.

--kit: the folder module_kit of an engine's build there, with MSVC or GCC (reck2_module_kit, src/blocks/CMakeLists.txt); its
headers and definitions are the engine's, and so is the name in the table: an engine with another one does not take the
stencils.
--clang: the folder of the program clang, 19 or later; on macOS Apple's, /usr/bin; for Android the NDK's, on Linux. On Windows it runs in the environment of MSVC's compiler for that
machine (vcvars64, vcvarsall amd64_x86), whose headers it reads.
--sysroot: for arm64 Linux on a machine of another kind, the folder with that system's headers and GCC.
When a site has no stencil yet, its line is in the log of the player, and in the file sites.txt beside scripts that were
printed (--print-modules, reck2_aot --game): put it into sites.txt here, or into sites-x86.txt when only
32-bit programs have it, in which a pointer in a parameter has another size.

On Windows too the code is compiled for ELF, with the C++ rules of MSVC: COFF has no relocation for a constant inside an
instruction, and on macOS because one reader of objects is enough. Each system has its own table: objects are laid out and called by the rules of its compiler.
For 32-bit x86 the convention the stencils call each other by has no name in C++, so there the code goes by way of LLVM's text
(with_convention).
"""
import argparse
import re
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parents[2] / "src/blocks/stencils"
WINDOWS = sys.platform == "win32"
MACOS = sys.platform == "darwin"
FLAGS = ["-std=c++20", "-O2", "-w", "-ffp-contract=off", "-fno-exceptions", "-Xclang", "-fcxx-exceptions",
         "-fno-asynchronous-unwind-tables", "-fno-jump-tables", "-ffunction-sections", "-fdata-sections", "-fno-ident",
         *(["-fno-stack-protector", "-fvisibility=hidden", "-fvisibility-inlines-hidden", "-mno-outline",
            "-Xclang", "-fno-split-cold-code"] if MACOS else ["-Xclang", "-mrelocation-model", "-Xclang", "static"]),
         *(["-D_DLL", "-D_MT", "-fms-extensions", "-fms-compatibility", "-fdelayed-template-parsing", "-fno-autolink"] if WINDOWS
           else [] if MACOS else ["-fno-pie", "-fplt", "-fno-stack-protector"])]
# x18 is the system's there, as it is on macOS; a frame in every function that calls something (check_frames); no guards at
# the way into a function, which nothing here jumps to but by an address in the code.
FLAGS_ELF_ARM = ["-ffixed-x18", "-fno-omit-frame-pointer", "-momit-leaf-frame-pointer", "-mno-outline", "-mno-outline-atomics",
                 "-mbranch-protection=none"]
# As MSVC's /arch:SSE2; the way in and the call of a graph keep the stack at multiples of 16.
FLAGS_X86 = ["-march=pentium4", "-mtune=generic", "-mstack-alignment=16", "-fomit-frame-pointer"]
OPPOSITE = {a: b for x, y in (("je", "jne"), ("jl", "jge"), ("jle", "jg"), ("jb", "jae"), ("jbe", "ja"), ("js", "jns"),
                              ("jo", "jno"), ("jp", "jnp")) for a, b in ((x, y), (y, x))}
# The C library's and the compiler's names for what the stencils may call, as stitch.cpp knows them.
IMPORTS = {n: n for n in ("memcpy", "memmove", "memset", "abort", "sin", "cos", "sqrtf", "powf", "sqrt", "pow", "_aulldiv", "strlen", "strcmp", "strncmp",
                          "vsnprintf", "__stdio_common_vsprintf")} | {"_CxxThrowException": "abort",
           "??2@YAPEAX_K@Z": "new", "??3@YAXPEAX@Z": "delete", "??3@YAXPEAX_K@Z": "delete",
           "_CxxThrowException@8": "abort", "??2@YAPAXI@Z": "new", "??3@YAXPAX@Z": "delete", "??3@YAXPAXI@Z": "delete",
           "_Znwm": "new", "_ZdlPv": "delete", "_ZdlPvm": "delete", "__sincos_stret": "__sincos_stret", "sincos": "sincos"}
NOTHING = {"_fltused"}  # a mark for the linker


def arguments(kit):
    """The kit's headers and definitions, on Windows from what is for cl."""
    lines = iter((kit / "module_RelWithDebInfo.rsp").read_text().splitlines())
    for line in lines:
        if line.startswith("-I"):
            yield from ("-I", line[2:].strip('"'))
        elif line.startswith("-D"):
            yield line
        elif line.startswith("/D"):
            yield "-D" + line[2:]
        elif line.startswith("/FI"):
            yield from ("-include", line[3:])
        elif line == "-include":
            yield from (line, next(lines))


def with_convention(text):
    """LLVM's text with the stencils in its convention ghccc, which hands over four values in ebx, ebp, edi and esi and keeps no
    register. They are written as fastcall, which nothing else here is."""
    text = re.sub(r'@"\\01@(stencil_\w+|reck2_next|reck2_other)@16"', r"@\1", text)
    lines = text.split("\n")
    for i, line in enumerate(lines):
        if "x86_fastcallcc" in line:
            if not re.match(r"(define|declare) .*@(stencil_\w+|reck2_next|reck2_other)\(|\s+(%\S+ = )?musttail call ", line):
                sys.exit(f"a fastcall that is no stencil's: {line}")
            lines[i] = re.sub(r"\binreg ", "", line.replace("x86_fastcallcc", "ghccc"))
    return "\n".join(lines)


def near(line, others):
    """arm64: the line, and a tbz to one of the labels `others`, which lie in another section, as one over a jump there."""
    if (m := re.match(r"\s+(tbn?z)\s+(\w+), (#\d+), (\S+)$", line)) and m[4] in others:
        near.count += 1
        over = f".Lnear_{near.count}"
        return [f"\t{'tbz' if m[1] == 'tbnz' else 'tbnz'}\t{m[2]}, {m[3]}, {over}", f"\tb\t{m[4]}", f"{over}:"]
    return [line]


near.count = 0


def arranged(match, arm):
    """A stencil's code with its jump to the next one last, where stitch.cpp leaves it out, and what hardly ever runs in a
    section of its own."""
    name, body = match[1], match[2]
    lines = [re.sub(r"\s+(//|#(?!\S)).*" if arm else r"\s+#.*", "", line) for line in body.split("\n")]
    lines = [l for l in lines if l.strip() and not l.strip().startswith(("//", "#", ".p2align", ".type"))]
    pieces, piece = [], []
    for line in lines:
        piece.append(line)
        if re.match(r"\s+(b|br|ret|brk|udf)(\s|$)" if arm else r"\s+(rex64 )?(jmp[ql]?|ret[ql]|ud2|int3)\b", line):
            pieces.append(piece)
            piece = []
    if any(not line.startswith(".L") for line in piece):
        sys.exit(f"{name} does not end in a jump: {piece}")
    if piece:  # labels nothing stands behind
        pieces.append(piece + ["\tbrk\t#1" if arm else "\tud2"])

    def goes_on(p):
        return re.match(r"\s+(jmp|b)\s+reck2_next(@PLT)?$", p[-1])
    for p in pieces:  # jCC next; jmp X: the other way round
        if len(p) > 1 and (a := re.match(r"\s+(j\w+)\s+reck2_next(@PLT)?$", p[-2])) and (b := re.match(r"\s+jmp\s+(\S+)", p[-1])) \
                and a[1] in OPPOSITE:
            p[-2:] = [f"\t{OPPOSITE[a[1]]}\t{b[1]}", "\tjmp\treck2_next@PLT"]
    cold = []
    if len(pieces) > 1 and goes_on(pieces[0]):
        pieces, cold = pieces[:1], pieces[1:]
    elif len(pieces) > 1 and not goes_on(pieces[-1]):
        for k in range(len(pieces) - 1, 0, -1):
            if goes_on(pieces[k]):
                pieces.append(pieces.pop(k))
                break
    text = f'\t.section\t.text.{name},"ax",@progbits\n\t.globl\t{name}\n{name}:\n' + "\n".join(l for p in pieces for l in p)
    if cold and arm:  # a jump that asks for one bit does not reach that far
        there = {l[:-1] for p in cold for l in p if l.endswith(":")}
        for part, others in ((pieces, there), (cold, {l[:-1] for p in pieces for l in p if l.endswith(":")})):
            for p in part:
                p[:] = [n for l in p for n in near(l, others)]
        text = f'\t.section\t.text.{name},"ax",@progbits\n\t.globl\t{name}\n{name}:\n' + "\n".join(l for p in pieces for l in p)
    if cold:
        text += f'\n\t.section\t.text.cold.{name},"ax",@progbits\n' + "\n".join(l for p in cold for l in p)
    return text + "\n"


def owned(match):
    """A function of a site's own text that is not inline and has the site's constants in it is a part of that stencil."""
    text = match[0]
    if m := re.search(r"@Site_(\d+)@", match[1]):
        site = m[1]
    elif m := re.search(r"(\d)Site_(\d+)", match[1]):  # 7Site_36 and the next name's length
        site = m[2][:int(m[1]) - len("Site_")]
    if m and re.search(r"\breck2_[vb]\d+\b", text):
        return re.sub(r"\.section[^\n]*", f'.section\t.text.cold.stencil_site_{site},"ax",@progbits', text, count=1)
    return text


class Stack:
    """How many bytes lie on the stack above the return address, followed through the code of each function: `marked` is the
    text with a label stack_<bytes>_<n> wherever that changes, for the table; the system's unwinder needs it. A stencil
    has a frame of one size, which it takes and gives back with push, pop, sub and add; what is not that ends this program."""
    LABEL = re.compile(r"stack_(\d+)_\d+$")

    def __init__(self, text):
        self.at, self.wide = {}, set()  # at a label; the sections that use xmm6 or a later one
        self.lines = [re.sub(r"\s+#.*", "", line) for line in text.split("\n")]
        known = -1
        while known != len(self.at):  # a jump may come before what it leads to
            known = len(self.at)
            self.pass_over(lambda section, line, depth: None)
        out, shown = [], {}

        def mark(section, line, depth):
            if depth is None:
                sys.exit(f"nothing leads to {line} in {section}")
            if shown.get(section, 0) != depth:
                shown[section] = depth
                out.append(f"stack_{depth}_{len(out)}:")
            if re.search(r"%xmm([6-9]|1[0-5])\b", line):
                self.wide.add(section)
        self.pass_over(mark, out)
        self.marked = "\n".join(out) + "\n"

    def label(self, name, depth):
        if depth is not None and self.at.setdefault(name, depth) != depth:
            sys.exit(f"{name} is reached with {self.at[name]} and with {depth} bytes on the stack")
        return self.at.get(name)

    def pass_over(self, visit, out=None):
        section, depth = "", None
        for line in self.lines:
            words = line.split(None, 1)
            if not words:
                continue
            if m := re.match(r'\s+\.section\s+("[^"]*"|[^,\s]*)', line):
                section, depth = m[1].strip('"'), None
            elif m := re.match(r'("[^"]*"|[^\s:]+):$', line):
                depth = self.label(m[1], depth if m[1].startswith(".L") else 0)
            elif section.startswith(".text") and not words[0].startswith("."):
                visit(section, line, depth)
                if depth is not None:
                    depth = self.after(line, words[0], words[1] if len(words) > 1 else "", depth)
            if out is not None:
                out.append(line)

    def after(self, line, what, to, depth):
        if what.startswith("j"):
            if to.startswith(".L"):
                self.label(to, depth)
            elif depth:
                sys.exit(f"a jump out of the function with {depth} bytes on the stack: {line}")
            return None if what.startswith("jmp") else depth
        if re.match(r"ret|ud2|int3", what):
            if what.startswith("ret") and depth:
                sys.exit(f"a return with {depth} bytes on the stack")
            return None
        if what in ("pushq", "popq"):
            return depth + (8 if what == "pushq" else -8)
        if m := re.match(r"(sub|add)q\s+\$(-?\d+), %rsp$", line.strip()):
            return depth + int(m[2]) * (1 if m[1] == "sub" else -1)
        if re.search(r"(^|[ ,])%[re]?spl?$", to) and not re.match(r"cmp|test", what) or re.match(r"push|pop(?!cnt)|leave|enter", what):
            sys.exit(f"the stack changes in a way this does not know: {line}")
        return depth


class Object:
    """What is needed of an ELF object. In one of 32 bits what is added to a relocation stands in the bytes it is for."""

    def __init__(self, path):
        self.data = data = path.read_bytes()
        self.x86 = data[4] == 1
        at, = struct.unpack_from("<I", data, 32) if self.x86 else struct.unpack_from("<Q", data, 40)
        size, count, names = struct.unpack_from("<HHH", data, 46 if self.x86 else 58)
        fields = "name type flags addr off size link info align entry".split()
        section = "<10I" if self.x86 else "<IIQQQQIIQQ"
        self.sections = [dict(zip(fields, struct.unpack_from(section, data, at + i * size))) for i in range(count)]
        for s in self.sections:
            s["name"] = self.string(self.sections[names]["off"] + s["name"])
        table = next(s for s in self.sections if s["type"] == 2)
        strings = self.sections[table["link"]]["off"]
        self.symbols = []  # name, section, value
        for i in range(table["size"] // table["entry"]):
            if self.x86:
                name, value, _, _, _, section = struct.unpack_from("<IIIBBH", data, table["off"] + i * 16)
            else:
                name, _, _, section, value, _ = struct.unpack_from("<IBBHQQ", data, table["off"] + i * 24)
            self.symbols.append((self.string(strings + name), section, value))
        self.relocations = {}  # by section: at, how, symbol, addend
        for s in self.sections:
            if s["type"] == 9:
                rows = (struct.unpack_from("<II", data, s["off"] + k * 8) for k in range(s["size"] // 8))
                there = self.sections[s["info"]]["off"]
                self.relocations[s["info"]] = [(o, i & 0xFF, self.symbols[i >> 8], struct.unpack_from("<i", data, there + o)[0])
                                               for o, i in rows if there + o + 4 <= len(data)]
            if s["type"] == 4:
                rows = (struct.unpack_from("<QQq", data, s["off"] + k * 24) for k in range(s["size"] // 24))
                self.relocations[s["info"]] = [(o, i & 0xFFFFFFFF, self.symbols[i >> 32], a) for o, i, a in rows]

    def string(self, at):
        return self.data[at:self.data.index(b"\0", at)].decode()

    def content(self, i):
        s = self.sections[i]
        return b"\0" * s["size"] if s["type"] == 8 else self.data[s["off"]:s["off"] + s["size"]]


# R_X86_64_64, _PC32, _PLT32, _32, _32S; R_386_32, _PC32, _PLT32
HOW = {1: "Absolute64", 2: "Relative32", 4: "Relative32", 10: "Absolute32", 11: "Absolute32"}
HOW_X86 = {1: "Absolute32", 2: "Relative32", 4: "Relative32"}
# R_AARCH64_ABS64; _ADR_PREL_PG_HI21 and _ADD_ABS_LO12_NC, an address or, both rewritten, a number; _CONDBR19; _JUMP26, _CALL26; _LDST8 to
# _LDST128_ABS_LO12_NC
HOW_ARM = {257: "Absolute64", 275: "Page21", 277: "Low12", 280: "Branch19", 282: "Branch26", 283: "Branch26",
           **dict.fromkeys((278, 284, 285, 286, 299), "Low12")}
NUMBERS = {"Page21": "First16", "Low12": "Second16"}
WHAT = {"v": "Value", "b": "Bit", "l": "BitLow", "h": "BitHigh"}
HOLES = {"reck2_next": "Next", "reck2_other": "Other", "reck2_graph": "Graph", "reck2_queue": "Queue",
         "reck2_procedure": "Procedure", "reck2_children": "Children", "reck2_priorities": "Priorities"}


def table(o, names, said, wide, arm):
    stencils = {}  # section: name, whether the cold part
    for i, s in enumerate(o.sections):
        if m := re.match(r"\.text\.(cold\.)?(stencil_\w+)$", s["name"]):
            stencils[i] = (m[2], bool(m[1]))
        if re.match(r"\.(ctors|init_array|CRT)", s["name"]):
            sys.exit(f"something is to run at the start of the program: {s['name']}")
    # What they refer to is shared: code first, then a page's border, then data. The sources of the sites have more.
    needed = set(stencils) | {s for n, s, _ in o.symbols if n == "reck2_start"}
    ahead = list(needed)
    while ahead:
        for *_, (_, section, _), _ in o.relocations.get(ahead.pop(), []):
            if section and section not in needed:
                needed.add(section)
                ahead.append(section)
    support, place = bytearray(), {}

    def put(which):
        for i, s in enumerate(o.sections):
            if i in needed and i not in stencils and which(s):
                support.extend(b"\0" * (-len(support) % max(1, s["align"])))
                place[i] = len(support)
                support.extend(o.content(i))
    put(lambda s: s["flags"] & 4)
    support.extend(b"\0" * (-len(support) % 16))
    page = 16384 if arm else 4096
    undefined = sorted({r[2][0] for i in needed for r in o.relocations.get(i, []) if r[2][1] == 0} - set(HOLES) - NOTHING)
    undefined = [n for n in undefined if not re.match(r"reck2_[vblh]\d+$", n)]
    if unknown := [n for n in undefined if n.removeprefix("__imp_") not in IMPORTS]:
        sys.exit(f"the stencils call what stitch.cpp does not know: {unknown}")
    imports, own_holes = [], []
    jumps = {}
    for n in undefined:  # jmp [rip + 2], in 32 bits of the address itself; the address
        jumps[n] = len(support)
        imports.append((len(support) + 8, IMPORTS[n.removeprefix("__imp_")]))
        if o.x86:
            own_holes.append((len(support) + 2, len(support) + 8, "Support", "Absolute32", 0))
        support.extend(b"\x50\0\0\x58\0\x02\x1f\xd6" + b"\0" * 8 if arm else  # ldr x16, the address behind it; br x16
                       b"\xff\x25" + (b"\0" if o.x86 else b"\x02") + b"\0" * 13)
    support.extend(b"\0" * (-len(support) % page))
    executable = len(support)

    def stack(i, size, begin=0):
        rows = sorted((v, int(m[1])) for n, s, v in o.symbols if s == i and v < size and (m := Stack.LABEL.match(n)))
        return [(begin + at, depth) for at, depth in rows]
    support_stack = []
    for i in sorted(place, key=place.get):
        support_stack += stack(i, o.sections[i]["size"], place[i])
        if support_stack and support_stack[-1][1]:
            support_stack.append((place[i] + o.sections[i]["size"], 0))

    def uses_wide(i):
        seen, more = {i}, [i]
        while more:
            for *_, (_, section, _), _ in o.relocations.get(more.pop(), []):
                if section and section not in seen:
                    seen.add(section)
                    more.append(section)
        return any(o.sections[s]["name"] in wide for s in seen)
    put(lambda s: not s["flags"] & 4)

    def holes(i, owner):
        rows = []
        for at, kind, (name, section, value), add in o.relocations.get(i, []):
            how, n = (HOW_X86 if o.x86 else HOW_ARM if arm else HOW).get(kind), 0
            if not how:
                sys.exit(f"relocation {kind} in {o.sections[i]['name']}")
            if section == 0 and name in NOTHING:
                continue
            if section == 0 and (m := re.match(r"reck2_([vblh])(\d+)$", name)):
                what, n = WHAT[m[1]], int(m[2])
            elif section == 0 and name in HOLES:
                what = HOLES[name]
            elif section == 0:
                what, value = "Support", jumps[name] + (8 if name.startswith("__imp_") else 0)
            elif section in stencils:
                if stencils[section][0] != owner:
                    sys.exit(f"{owner} refers to {stencils[section]}")
                what = "OwnCold" if stencils[section][1] else "Own"
            else:
                what, value = "Support", place[section] + value
            rows.append((at, add + (0 if section == 0 and what != "Support" else value), what, how, n))
            if arm and section == 0 and what in ("Value", "Bit", "Graph", "Queue", "Procedure"):
                rows[-1] = (at, add, what, NUMBERS[how], n)
                word, = struct.unpack_from("<I", o.content(i), at)
                if add or how == "Low12" and (word >> 22 != 0x244 or word & 31 != word >> 5 & 31):  # add x, x
                    sys.exit(f"{owner}: a number has to stand alone in its register")
            elif what.startswith("Bit") and (how != ("Absolute32" if o.x86 else "Absolute64") or add):
                sys.exit(f"{owner}: a bit has to stand alone in a whole register")
        return sorted(rows)
    parts = {}
    for i, (name, cold) in stencils.items():
        parts.setdefault(name, {})[cold] = i
    if set(parts) != {"stencil_" + n for n in names}:
        sys.exit(f"stencils and names differ: {set(parts) ^ {'stencil_' + n for n in names}}")
    code, all_holes, all_stack, rows = bytearray(), [], [], []
    for name in names:
        row = []
        for cold in (False, True):
            i = parts["stencil_" + name].get(cold)
            bytes_, own = (o.content(i), holes(i, "stencil_" + name)) if i is not None else (b"", [])
            on = bool(own) and own[-1][2] == "Next" and own[-1][0] == len(bytes_) - 4 and (arm or bytes_[-5] == 0xE9)
            if on:
                own, bytes_ = own[:-1], bytes_[:-4 if arm else -5]
            changes = stack(i, len(bytes_)) if i is not None else []
            row.append(f"{{{len(code)}, {len(bytes_)}, {len(all_holes)}, {len(own)}, {len(all_stack)}, {len(changes)}, {str(on).lower()}}}")
            all_stack += changes
            code += bytes_
            all_holes += own
        rows.append(f'{{"{name}", {row[0]}, {row[1]}, {str(any(uses_wide(i) for i in parts["stencil_" + name].values())).lower()}}}')
    support_holes = own_holes + [(place[i] + at, add, what, how, n) for i in place for at, add, what, how, n in holes(i, None)]
    if astray := {(o.sections[i]["name"], h[2], h[4]) for i in place for h in holes(i, None) if h[2] != "Support"}:
        sys.exit(f"holes outside of the stencils: {sorted(astray)}")
    start = next(place[s] + v for n, s, v in o.symbols if n == "reck2_start")

    def listed(items, width):
        items = list(items)
        return "".join("    " + " ".join(f"{x}," for x in items[k:k + width]) + "\n" for k in range(0, len(items), width))
    changed = lambda c: f"{{{c[0]}, {c[1]}}}"
    shown = lambda h: f"{{{h[0]}, {h[1]}, What::{h[2]}, How::{h[3]}, {h[4]}}}"
    # The depths of the stack, where there are any; else the table's spans are empty.
    stacks = lambda name, rows: [f"}};\nconstexpr StackChange {name}[] = {{\n", listed(map(changed, rows), 16)] if rows else []
    out = [f"""// Made by tools/stencils/make.py; not to be edited.
namespace reck2::blocks {{
namespace {{
using What = StencilHole::What;
using How = StencilHole::How;
constexpr const char* Forms[] = {{
""", *(f'    "{form}",\n' for form in said["forms"]), "};\nconstexpr StencilRow Rows[] = {\n", *(f"    {r},\n" for r in rows),
           "};\nconstexpr unsigned char Code[] = {\n", listed(code, 32),
           "};\nconstexpr StencilHole Holes[] = {\n", listed(map(shown, all_holes), 4),
           *stacks("Stacks", all_stack),
           "};\nconstexpr unsigned char Support[] = {\n", listed(support, 32),
           "};\nconstexpr StencilHole SupportHoles[] = {\n", listed(map(shown, support_holes), 4),
           *stacks("SupportStack", support_stack),
           "};\nconstexpr StencilImport Imports[] = {\n", *(f'    {{{at}, "{n}"}},\n' for at, n in imports), "};\n}  // namespace\n",
           f"""
const StencilSet* stencil_set() {{
    static constexpr StencilSet set = {{
        "{said["engine"]}", "{said["fixed"]}", "{said["source"]}",
        "{said["compiler"]}",
        Forms, Rows, Code, Holes, {"Stacks" if all_stack else "{}"}, Support, {executable}, {start}, SupportHoles, {"SupportStack" if support_stack else "{}"}, Imports}};
    return &set;
}}
}}  // namespace reck2::blocks
"""]
    print(f"{len(rows)} stencils, {len(code)} bytes, {len(all_holes)} holes; support {len(support)} bytes, {executable} of them code; "
          f"calls {', '.join(undefined)}")
    return "".join(out)


def check_frames(text):
    """arm64: what calls something has the frame register point at its frame, which is all the system is told (code_frames.cpp)."""
    # The cold part of a stencil begins with a label of its own and not a function's, and runs on the frame of the first part.
    parts = [re.split(r"[,\s]", part, maxsplit=1) for part in re.split(r"^\s+\.section\s+", text, flags=re.M)[1:]]
    framed = set()
    for name, code in parts:
        if re.search(r"^\s+(mov\s+x29, sp|add\s+x29, sp, )", code, re.M):
            framed.add(name)
        elif re.search(r"^\s+blr?\s", code, re.M):
            label = re.search(r"^(\S+):", code, re.M)
            if not (label and label[1].startswith(".L") and name.replace(".text.cold.", ".text.") in framed):
                sys.exit(f"{name} calls something and has no frame")


def check_registers(code):
    """x18 is the system's in every program on Android, and what a table did with it the compiler of the engine would not see."""
    if used := [line for line in code.split("\n") if re.search(r"^\s+[0-9a-f]+:.*\b[xw]18\b", line)]:
        sys.exit("the register x18 is not ours:\n" + "\n".join(used[:20]))
    if not re.search(r"\bx20\b", code):
        sys.exit("this is no text of arm64 code")


def apple(clang):
    """The machine: an ELF object by the rules of macOS, which this clang makes but finds no headers for."""
    sdk = subprocess.run(["xcrun", "--show-sdk-path"], check=True, capture_output=True, text=True).stdout.strip()
    own = subprocess.run([str(clang / "clang"), "-print-resource-dir"], check=True, capture_output=True, text=True).stdout.strip()
    return ["--target=arm64-apple-macos13.3-elf", "-isysroot", sdk, "-nostdinc++", "-isystem", f"{sdk}/usr/include/c++/v1",
            "-isystem", f"{own}/include", "-isystem", f"{sdk}/usr/include"]


def write(file, text):
    with open(file, "w", encoding="utf-8", newline="\n") as to:  # Path.write_text of Python 3.9 has no newline
        to.write(text)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--program", type=Path, required=True)
    p.add_argument("--kit", type=Path, required=True)
    p.add_argument("--clang", type=Path, required=True)
    p.add_argument("--sysroot", type=Path)
    p.add_argument("--work", type=Path, default=Path("stencils"))
    p.add_argument("--check", action="store_true")
    a = p.parse_args()
    a.work.mkdir(parents=True, exist_ok=True)
    engine = re.search(r'EngineName = "(.*?)"', (a.kit / "engine_RelWithDebInfo.inc").read_text())[1]
    x86 = "-x86-" in engine
    android = engine.endswith("-android-aarch64-itanium")
    linux_arm = engine.endswith("-linux-aarch64-itanium")
    arm = MACOS or android or linux_arm
    if MACOS and not engine.endswith("-darwin-arm64-itanium"):
        sys.exit(f"no stencils are made for {engine}")
    machine = apple(a.clang) if MACOS else ["--target=aarch64-linux-android29"] if android else ["--no-default-config", "--target=aarch64-unknown-linux-gnu", *([f"--sysroot={a.sysroot}"] if a.sysroot else [])] if linux_arm else ["--no-default-config", f"--target={'i686' if x86 else 'x86_64'}-pc-{'windows-msvc-elf' if WINDOWS else 'linux-gnu'}"]
    flags = [*machine, *FLAGS, *(FLAGS_X86 if x86 else FLAGS_ELF_ARM if android or linux_arm else [])]
    sites = [HERE / "sites.txt", *([HERE / "sites-x86.txt"] if x86 else [])]
    target = HERE / f"{'android' if android else 'linux' if linux_arm else 'macos'}-arm64.inc" if arm else HERE / f"{'windows' if WINDOWS else 'linux'}-{'x86' if x86 else 'x64'}.inc"
    clang = str(a.clang / "clang")

    def run(*command):
        r = subprocess.run([str(c) for c in command], capture_output=True, text=True, encoding="utf-8", errors="replace")
        if r.returncode:
            sys.exit(f"{command[0]}: status {r.returncode}\n{r.stderr[:6000]}")
        return r.stdout
    text = run(a.program, *sites)
    if arm:  # that part is for registers of 32 bits
        text = text[:text.index("#if !defined(__x86_64__)")]
    write(a.work / "stencils.cpp", text)
    source, fixed = run(a.program, *sites, "--digits").split()
    said = {"engine": engine, "source": source, "fixed": fixed,
            "compiler": re.sub(r"^Android \((\d+).*?\) (clang version \S+)", r"Android \2, build \1", run(clang, "--version").splitlines()[0]).split(" (")[0], "forms": [line for f in sites for line in f.read_text(encoding="utf-8").splitlines()]}
    if x86:
        run(clang, *flags, *arguments(a.kit), "-S", "-emit-llvm", a.work / "stencils.cpp", "-o", a.work / "stencils.ll")
        text = with_convention((a.work / "stencils.ll").read_text(encoding="utf-8"))
        write(a.work / "convention.ll", text)
        run(clang, *flags, "-S", a.work / "convention.ll", "-o", a.work / "stencils.s")
    else:
        run(clang, *flags, *arguments(a.kit), "-S", a.work / "stencils.cpp", "-o", a.work / "stencils.s")
    text = (a.work / "stencils.s").read_text(encoding="utf-8")
    source_text = (a.work / "stencils.cpp").read_text(encoding="utf-8")
    if not x86 and not arm:
        source_text = source_text[:source_text.index("#if !defined(__x86_64__)")]
    names = re.findall(r"^RECK2_STENCIL\((\w+)\)", source_text, re.M)
    text = re.sub(r"^\s+\.section\s+\.text\.stencil_[^\n]*\n(?:\s+\.(?:globl|p2align|type)[^\n]*\n)*(stencil_\w+):[^\n]*\n(.*?)^\.Lfunc_end\d+:\n"
                  r"\s+\.size[^\n]*\n", lambda m: arranged(m, arm), text, flags=re.M | re.S)
    text = re.sub(r'^\s+\.section\s+("?\.text\.[^",\n]*"?),[^\n]*\n.*?^\.Lfunc_end\d+:\n', owned, text, flags=re.M | re.S)
    wide = set()
    if not x86 and not arm:  # nobody there asks how deep the stack is, nor who keeps an xmm register
        stack = Stack(text)
        text, wide = stack.marked, stack.wide
    if arm:
        check_frames(text)
    write(a.work / "arranged.s", text)
    run(clang, *machine, "-c", a.work / "arranged.s", "-o", a.work / "stencils.o")
    if android or linux_arm:
        check_registers(run(a.clang / "llvm-objdump", "-d", a.work / "stencils.o"))
    made = table(Object(a.work / "stencils.o"), names, said, wide, arm)
    if a.check:
        if target.read_text(encoding="utf-8") != made:
            write(a.work / target.name, made)
            sys.exit(f"{target} is not what this makes now, which is {a.work / target.name}")
        print(f"{target.name} is what this makes")
    else:
        write(target, made)


if __name__ == "__main__":
    main()
