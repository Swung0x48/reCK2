"""The table of stencils (docs/spec/native-code.md section 10) that src/blocks/stitch.cpp puts scripts together from.

    python tools/stencils/make.py --program reck2-stencils --sources DIR [--toolchain FILE] [--clang DIR]
                                  [--sysroot DIR] [--target TRIPLE] [--work DIR] [--check] [--raw]
                                  [--features NAME,... --out FILE] [--replace-site NAME OLD_TABLE]
    python tools/stencils/make.py --program reck2-stencils --kit DIR ...

compiles the source that --program (this folder's stencils.cpp) writes for src/blocks/stencils/sites.txt, and writes
the table of that system beside it, <system>-<cpu>.inc, which is committed: no build of an engine runs this, and one that
finds the file there takes it in (src/blocks/stencils/built_in.cmake). --check compares with the file that is there instead, and ends
with status 1 if they differ; only the same Clang makes the same code.

--sources: the engine's sources, a folder that `python sdk/engine.py ... --out DIR --sources` made, once for all systems.
They are configured here for the system and not built: that wants a toolchain and none of the libraries an engine is
linked with. It is what gives the headers, the definitions and the name of an engine there; an engine with another name
or other options does not take the table.
--toolchain: CMake's toolchain file for that system; without it the system is this one. An engine is compiled there with MSVC, GCC
or Clang, and so has the file to say. On Windows this runs in the environment of MSVC's compiler for the machine
(vcvars64, vcvarsall amd64_x86), whose headers Clang reads too.
--kit: instead of these two, the folder module_kit of an engine's build that is there (reck2_module_kit, src/blocks/CMakeLists.txt).
--clang: the folder of the program clang, 19 or later, which compiles the stencils whatever compiles the engine; if left
out, that of the toolchain's compiler, if it is one.
--sysroot, --target: what Clang is told of the system, if not what the toolchain file has (CMAKE_SYSROOT,
CMAKE_CXX_COMPILER_TARGET).

--replace-site: recompile the named site against a previous table on the same target. Use only when the engine
ABI and every other site are unchanged. The site keeps its index and the other rows retain their code, fixups
and stack information. The previous original table is needed again for --check.

For a CPU that is not in CPUS below there is no table, since nobody has said what its relocations mean. The result is a
raw set, <system>-<cpu>.raw.txt in --work: the code and Clang's relocations as they are, for whoever wants to say it. No engine
takes one. --raw: one of a CPU that is there.

--features: what the stencils' code may ask of the processor beyond the least one (FEATURES), such as avx2. The table says
what that comes to, and an engine looks for it in its processor before it takes the table. Such a table is a host's own:
--out names its file, a C++ source with one function that is called as the file is (windows-x64-avx2.cpp:
windows_x64_avx2()), whose result the host gives to the Shelf. No other compiler flag can be given: one that changes
results or how things are laid out belongs to the engine, and comes from its options.

When a site has no stencil yet, its line is in the log of the player, and in the file sites.txt beside scripts that were
printed (--print-modules, reck2_aot --game): put it into sites.txt here.

On Windows and macOS too the code is compiled for ELF, with the C++ rules of the system: COFF has no relocation for a
constant inside an instruction, and one reader of objects is enough. Each system has its own table: objects are laid
out and called by the rules of its compiler.
What is known of one CPU or one system stands in its row of CPUS or SYSTEMS, behind the functions that the rows name.
"""
import argparse
import collections
import dataclasses
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path
from typing import Callable, Optional

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "src/blocks/stencils"
FLAGS = ["-std=c++20", "-O2", "-w", "-ffp-contract=off", "-fno-exceptions", "-Xclang", "-fcxx-exceptions",
         "-fno-asynchronous-unwind-tables", "-fno-jump-tables", "-ffunction-sections", "-fdata-sections", "-fno-ident"]
FIXED_PLACE = ["-Xclang", "-mrelocation-model", "-Xclang", "static"]
FLAGS_ELF = [*FIXED_PLACE, "-fno-pie", "-fplt", "-fno-stack-protector"]
FLAGS_WINDOWS = [*FIXED_PLACE, "-D_DLL", "-D_MT", "-fms-extensions", "-fms-compatibility", "-fdelayed-template-parsing", "-fno-autolink"]
FLAGS_APPLE = ["-fno-stack-protector", "-fvisibility=hidden", "-fvisibility-inlines-hidden", "-mno-outline"]
# x18 is the system's on Android; a frame in every function that calls something (check_frames); no guards at
# the way into a function, which nothing here jumps to but by an address in the code.
FLAGS_ARM = ["-ffixed-x18", "-fno-omit-frame-pointer", "-momit-leaf-frame-pointer", "-mno-outline", "-mno-outline-atomics",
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
# What Clang says it may use, by its macro: the word for it in a table, which src/blocks/stitch.cpp asks the processor for.
# It is also Clang's flag, behind -m. Not here: fma and all that brings it, since a fused multiply-add rounds once.
FEATURES = {"__SSE3__": "sse3", "__SSSE3__": "ssse3", "__SSE4_1__": "sse4.1", "__SSE4_2__": "sse4.2", "__POPCNT__": "popcnt",
            "__AVX__": "avx", "__AVX2__": "avx2",
            "__CRC32__": "sse4.2",  # the same bit of the processor's answer
            "__XSAVE__": "avx"}     # which counts only where the system saves its registers by that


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
    register, and which has no name in C++. They are written as fastcall, which nothing else here is."""
    text = re.sub(r'@"\\01@(stencil_\w+|reck2_next|reck2_other)@(?:16|4)"', r"@\1", text)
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


def arranged(match, cpu):
    """A stencil's code with its jump to the next one last, where stitch.cpp leaves it out, and what hardly ever runs in a
    section of its own."""
    name, body = match[1], match[2]
    lines = [re.sub(cpu.comment, "", line) for line in body.split("\n")]
    lines = [l for l in lines if l.strip() and not l.strip().startswith(("//", "#", ".p2align", ".type"))]
    pieces, piece = [], []
    for line in lines:
        piece.append(line)
        if re.match(cpu.ends, line):
            pieces.append(piece)
            piece = []
    if any(not line.startswith(".L") for line in piece):
        sys.exit(f"{name} does not end in a jump: {piece}")
    if piece:  # labels nothing stands behind
        pieces.append(piece + [cpu.trap])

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
    if cold and cpu.short_jumps:  # a jump that asks for one bit does not reach that far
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
        self.at, self.wide = {}, set()  # at a label; the sections that use xmm6 or a later one, or as ymm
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
            if re.search(r"%[xy]mm([6-9]|1[0-5])\b", line):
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
        if what == "rex64":
            what, to = to.split(None, 1)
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
        self.x86, self.machine = data[4] == 1, struct.unpack_from("<H", data, 18)[0]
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


WHAT = {"v": "Value", "b": "Bit", "l": "BitLow", "h": "BitHigh"}
HOLES = {"reck2_next": "Next", "reck2_other": "Other", "reck2_graph": "Graph", "reck2_queue": "Queue",
         "reck2_procedure": "Procedure", "reck2_children": "Children", "reck2_priorities": "Priorities"}


def table(o, names, said, wide, cpu):
    stencils = {}  # section: name, whether the cold part
    for i, s in enumerate(o.sections):
        if m := re.match(r"\.text\.(cold\.)?(stencil_\w+)$", s["name"]):
            stencils[i] = (m[2], bool(m[1]))
        if re.match(r"\.(ctors|init_array|CRT)", s["name"]):
            sys.exit(f"something is to run at the start of the program: {s['name']}")
    # What they refer to is shared: code first, then a page's border, then data. The sources of the sites have more.
    old = None
    if said.get("base"):
        import replace
        old = replace.read(said["base"], said, said["site"])
        stencils = {i: v for i, v in stencils.items() if v[0].removeprefix("stencil_") in old["new"]}
    needed = set(stencils)
    if not old:
        needed |= {s for n, s, _ in o.symbols if n == "reck2_start"}
    ahead = list(needed)
    while ahead:
        for *_, (_, section, _), _ in o.relocations.get(ahead.pop(), []):
            if section and section not in needed:
                needed.add(section)
                ahead.append(section)
    support, place = bytearray(), {}
    if old:
        support = old["text"]
        # Only the engine table is shared between the new and existing code.
        engine, = {s for n, s, _ in o.symbols if s in needed and ("?engine@blocks@reck2" in n or "6blocks6engineE" in n)}
        at = old["engine"] - old["executable"]
        if o.content(engine) != old["data"][at:at + o.sections[engine]["size"]]:
            sys.exit("the destination of the engine table does not fit")
        place[engine] = old["engine"]

    def put(which):
        for i, s in enumerate(o.sections):
            if i in needed and i not in stencils and i not in place and which(s):
                support.extend(b"\0" * (-len(support) % max(1, s["align"])))
                place[i] = len(support)
                support.extend(o.content(i))
    put(lambda s: s["flags"] & 4)
    support.extend(b"\0" * (-len(support) % 16))
    undefined = sorted({r[2][0] for i in needed for r in o.relocations.get(i, []) if r[2][1] == 0} - set(HOLES) - NOTHING)
    undefined = [n for n in undefined if not re.match(r"reck2_[vblh]\d+$", n)]
    if unknown := [n for n in undefined if n.removeprefix("__imp_") not in IMPORTS]:
        sys.exit(f"the stencils call what stitch.cpp does not know: {unknown}")
    imports, own_holes = (old["imports"], old["relocations"]) if old else ([], [])
    jumps = {}
    for n in undefined:  # the jump, and 8 bytes behind its begin the address
        previous = next((at - 8 for at, name in imports if name == IMPORTS[n.removeprefix("__imp_")]), None)
        if previous is not None:
            jumps[n] = previous
            continue
        jumps[n] = len(support)
        imports.append((len(support) + 8, IMPORTS[n.removeprefix("__imp_")]))
        code, own = cpu.import_jump(len(support))
        own_holes += own
        support.extend(code + b"\0" * (16 - len(code)))
    support.extend(b"\0" * (-len(support) % cpu.page))
    executable = len(support)
    if old:
        if executable != old["executable"]:
            sys.exit("the new site support needs another page")
        support.extend(old["data"])

    def stack(i, size, begin=0):
        rows = sorted((v, int(m[1])) for n, s, v in o.symbols if s == i and v < size and (m := Stack.LABEL.match(n)))
        return [(begin + at, depth) for at, depth in rows]
    support_stack = old["support_stack"] if old else []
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
            how, n = cpu.kinds.get(kind), 0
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
            if section == 0:
                rows[-1] = cpu.alone(owner, rows[-1], o.content(i))
        return sorted(rows)
    parts = {}
    for i, (name, cold) in stencils.items():
        parts.setdefault(name, {})[cold] = i
    output = [n for n in names if n in old["new"]] if old else names
    if set(parts) != {"stencil_" + n for n in output}:
        sys.exit(f"stencils and names differ: {set(parts) ^ {'stencil_' + n for n in names}}")
    code, all_holes, all_stack, rows = bytearray(), [], [], []
    for name in output:
        row = []
        for cold in (False, True):
            i = parts["stencil_" + name].get(cold)
            bytes_, own = (o.content(i), holes(i, "stencil_" + name)) if i is not None else (b"", [])
            on = bool(own) and own[-1][2] == "Next" and own[-1][0] == len(bytes_) - 4 and cpu.last_jump(bytes_) > 0
            if on:
                own, bytes_ = own[:-1], bytes_[:-cpu.last_jump(bytes_)]
            changes = stack(i, len(bytes_)) if i is not None else []
            row.append(f"{{{len(code)}, {len(bytes_)}, {len(all_holes)}, {len(own)}, {len(all_stack)}, {len(changes)}, {str(on).lower()}}}")
            all_stack += changes
            code += bytes_
            all_holes += own
        rows.append(f'{{"{name}", {row[0]}, {row[1]}, {str(any(uses_wide(i) for i in parts["stencil_" + name].values())).lower()}}}')
    support_holes = own_holes + [(place[i] + at, add, what, how, n) for i in place for at, add, what, how, n in holes(i, None)]
    if astray := {(o.sections[i]["name"], h[2], h[4]) for i in place for h in holes(i, None) if h[2] != "Support"}:
        sys.exit(f"holes outside of the stencils: {sorted(astray)}")
    if old:
        rows, code, all_holes, all_stack = replace.merge(old, names, rows, code, all_holes, all_stack)
        start = old["start"]
    else:
        start = next(place[s] + v for n, s, v in o.symbols if n == "reck2_start")

    def listed(items, width):
        items = list(items)
        return "".join("    " + " ".join(f"{x}," for x in items[k:k + width]) + "\n" for k in range(0, len(items), width))
    changed = lambda c: f"{{{c[0]}, {c[1]}}}"
    shown = lambda h: f"{{{h[0]}, {h[1]}, What::{h[2]}, How::{h[3]}, {h[4]}}}"
    # The depths of the stack, where there are any; else the table's spans are empty.
    stacks = lambda name, rows: [f"}};\nconstexpr StackChange {name}[] = {{\n", listed(map(changed, rows), 16)] if rows else []
    out = [f"""// Made by tools/stencils/make.py; not to be edited.
{said["include"]}namespace reck2::blocks {{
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
const StencilSet* {said["function"]}() {{
    static constexpr StencilSet set = {{
        "{said["engine"]}",
        R"({said["options"]})",
        "{said["fixed"]}", "{said["source"]}",
        "{said["compiler"]}",
        Forms, Rows, Code, Holes, {"Stacks" if all_stack else "{}"}, Support, {executable}, {start}, SupportHoles, {"SupportStack" if support_stack else "{}"}, Imports{said["features"]}}};
    return &set;
}}
}}  // namespace reck2::blocks
"""]
    return "".join(out), (f"{len(rows)} stencils, {len(code)} bytes, {len(all_holes)} holes; support {len(support)} bytes, "
                          f"{executable} of them code; calls {', '.join(undefined)}")


# The rules that the rows of CPUS name.

def bit_alone(size):
    """x86: a bit takes a whole register, `size`, whose value is nothing else."""
    def rule(owner, hole, code):
        if hole[2].startswith("Bit") and (hole[3] != size or hole[1]):
            sys.exit(f"{owner}: a bit has to stand alone in a whole register")
        return hole
    return rule


def number_alone(owner, hole, code):
    """arm64: a number is written as an address, in two instructions that the stitcher writes anew."""
    at, add, what, how, n = hole
    if what not in ("Value", "Bit", "Graph", "Queue", "Procedure"):
        return hole
    word, = struct.unpack_from("<I", code, at)
    if add or how == "Low12" and (word >> 22 != 0x244 or word & 31 != word >> 5 & 31):  # add x, x
        sys.exit(f"{owner}: a number has to stand alone in its register")
    return at, add, what, {"Page21": "First16", "Low12": "Second16"}[how], n


def jump_from_here(at):  # jmp [rip + 2]
    return b"\xff\x25\x02", []


def jump_from_address(at):  # jmp [address]
    return b"\xff\x25", [(at + 2, at + 8, "Support", "Absolute32", 0)]


def jump_by_x16(at):  # ldr x16, the address behind it; br x16
    return b"\x50\0\0\x58\0\x02\x1f\xd6", []


def compiled(build, text):
    """The stencils' assembly out of their C++."""
    return build.clang_text("stencils.cpp", text, "stencils.s", *build.flags, *build.arguments, "-S")


def compiled_by_llvm_text(build, text):
    """32-bit x86: by way of LLVM's text, for the convention's sake."""
    text = build.clang_text("stencils.cpp", text, "stencils.ll", *build.flags, *build.arguments, "-S", "-emit-llvm")
    return build.clang_text("convention.ll", with_convention(text), "stencils.s", *build.flags, "-S")


def followed(text):
    """x64: the text with the depths of the stack, and what uses xmm6 or a later one."""
    stack = Stack(text)
    return stack.marked, stack.wide, "the stack's depth is known at every instruction"


def framed(text):
    """arm64: nobody asks how deep the stack is."""
    return text, set(), check_frames(text)


def unasked(text):
    """32-bit x86: nor is there anything to check."""
    return text, set(), "nothing is asked of its frames"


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
    return "every function that calls something has a frame"


def check_x18(build):
    """x18 is the system's in every program on Android, and what a table did with it the compiler of the engine would not see."""
    code = build.run(build.clang / "llvm-objdump", "-d", build.work / "stencils.o")
    if used := [line for line in code.split("\n") if re.search(r"^\s+[0-9a-f]+:.*\b[xw]18\b", line)]:
        sys.exit("the register x18 is not ours:\n" + "\n".join(used[:20]))
    if not re.search(r"\bx20\b", code):
        sys.exit("this is no text of arm64 code")
    return "the register x18 is not used"


@dataclasses.dataclass(frozen=True)
class Cpu:
    triple: str             # Clang's name of it, before the system's
    flags: list             # of any system whose compiler does not do so anyway (System.keeps_rules)
    kinds: dict             # the relocations: what StencilHole::How each is
    comment: str            # in assembly
    ends: str               # an instruction that nothing goes on behind
    trap: str
    import_jump: Callable   # to a function of the C library
    last_jump: Callable     # how many bytes the jump to the next stencil has, at the end of this code; 0: it is none
    alone: Callable         # a hole that is not in the support, checked
    compile: Callable = compiled
    frames: Callable = unasked
    checks: tuple = ()      # of the object, on a system that does not keep the rules
    page: int = 4096
    short_jumps: bool = False  # some do not reach from a stencil to its cold part
    masks: int = 64         # with fewer bits there are stencils for larger graphs


X86_TEXT = dict(comment=r"\s+#.*", ends=r"\s+(rex64 )?(jmp[ql]?|ret[ql]|ud2|int3)\b", trap="\tud2",
                last_jump=lambda code: 5 if code[-5] == 0xE9 else 0)
X64 = Cpu("x86_64", [], import_jump=jump_from_here, alone=bit_alone("Absolute64"), frames=followed, **X86_TEXT,
          # R_X86_64_64, _PC32, _PLT32, _32, _32S
          kinds={1: "Absolute64", 2: "Relative32", 4: "Relative32", 10: "Absolute32", 11: "Absolute32"})
X86 = Cpu("i686", FLAGS_X86, import_jump=jump_from_address, alone=bit_alone("Absolute32"), compile=compiled_by_llvm_text,
          masks=32, **X86_TEXT,
          kinds={1: "Absolute32", 2: "Relative32", 4: "Relative32"})  # R_386_32, _PC32, _PLT32
ARM64 = Cpu("aarch64", FLAGS_ARM, import_jump=jump_by_x16, alone=number_alone, frames=framed, checks=(check_x18,),
            comment=r"\s+(//|#(?!\S)).*", ends=r"\s+(b|br|ret|brk|udf)(\s|$)", trap="\tbrk\t#1", last_jump=lambda code: 4,
            page=16384, short_jumps=True,
            # R_AARCH64_ABS64; _ADR_PREL_PG_HI21 and _ADD_ABS_LO12_NC, an address or, both rewritten, a number; _CONDBR19;
            # _JUMP26, _CALL26; _LDST8 to _LDST128_ABS_LO12_NC
            kinds={257: "Absolute64", 275: "Page21", 277: "Low12", 280: "Branch19", 282: "Branch26", 283: "Branch26",
                   **dict.fromkeys((278, 284, 285, 286, 299), "Low12")})
CPUS = {"amd64": X64, "x86_64": X64, "x86": X86, "aarch64": ARM64, "arm64": ARM64}  # by CMake's name of it


def headers_of_apple(build):
    """The SDK, which this clang does not look for when it makes an ELF object."""
    sdk = build.sysroot or build.run("xcrun", "--show-sdk-path").strip()
    own = build.run(build.clang / "clang", "-print-resource-dir").strip()
    return ["-isysroot", str(sdk), "-nostdinc++", "-isystem", f"{sdk}/usr/include/c++/v1", "-isystem", f"{own}/include",
            "-isystem", f"{sdk}/usr/include"]


def headers_of_sysroot(build):
    return [f"--sysroot={build.sysroot}"] if build.sysroot else []


@dataclasses.dataclass(frozen=True)
class System:
    triple: str                 # Clang's name of it, behind the CPU
    flags: list = dataclasses.field(default_factory=lambda: FLAGS_ELF)
    headers: Callable = headers_of_sysroot
    triple_is_ours: bool = False  # and no toolchain file's: an ELF object by the rules of a system that has none
    arm64: str = "aarch64"      # its word for it
    keeps_rules: bool = False   # its compiler does what Cpu.flags ask for anyway
    plain: list = dataclasses.field(default_factory=lambda: ["--no-default-config"])


SYSTEMS = {  # by CMake's name of it; any other one is taken for an ELF system
    "windows": System("pc-windows-msvc-elf", FLAGS_WINDOWS, triple_is_ours=True),
    "darwin": System("apple-macos13.3-elf", FLAGS_APPLE, headers_of_apple, triple_is_ours=True, arm64="arm64",
                     keeps_rules=True, plain=[]),
    "linux": System("unknown-linux-gnu"),
    "android": System("linux-android29", plain=[]),
}


def write(file, text):
    with open(file, "w", encoding="utf-8", newline="\n") as to:  # Path.write_text of Python 3.9 has no newline
        to.write(text)


def run(*command):
    r = subprocess.run([str(c) for c in command], capture_output=True, text=True, encoding="utf-8", errors="replace")
    if r.returncode:
        sys.exit(f"{command[0]}: status {r.returncode}\n{r.stderr[:6000]}")
    return r.stdout


def configured(sources, toolchain, build):
    """The kit of an engine for the toolchain's system, from the engine's own CMake files (RECK2_KIT_ONLY, sdk/engine.cmake)."""
    src = sources / "engine/src"
    generator = ["-G", "Ninja"] if shutil.which("ninja") else ["-G", "NMake Makefiles"] if os.name == "nt" else []
    command = ["cmake", "--fresh", "-C", sources / "engine/options.cmake", "-S", src, "-B", build, *generator,
               "-DCMAKE_BUILD_TYPE=RelWithDebInfo", f"-DCMAKE_TOOLCHAIN_FILE={toolchain.as_posix() if toolchain else ''}",
               f"-DCMAKE_PROJECT_BallanceMMO_INCLUDE={(ROOT / 'sdk/engine.cmake').as_posix()}", "-DRECK2_KIT_ONLY=ON",
               f"-DRECK2_VXMATH_DIR={(src / 'submodule/Ballanced/Source/VxMath').as_posix()}",
               # Nothing is fetched, and nothing linked: a sysroot may have headers only.
               "-DFETCHCONTENT_FULLY_DISCONNECTED=ON", "-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY"]
    log = build.with_suffix(".log")
    with open(log, "w", encoding="utf-8") as to:
        if subprocess.run([str(c) for c in command], stdout=to, stderr=subprocess.STDOUT).returncode:
            sys.exit(f"the engine cannot be configured for this system: {log}")
    return build / "module_kit"


class Build:
    """One run: the system it is for, and the Clang that compiles for that."""

    def __init__(self, a, kit):
        self.work, self.run = a.work, run
        self.engine, self.options = re.search(r'EngineName = "(.*?)";.*ModuleOptions = R"reck2\((.*?)\)reck2"',
                                              (kit / "engine_RelWithDebInfo.inc").read_text(), re.S).groups()
        # <what it is made of>-<system>-<cpu>-<whose C++ rules> (reck2_module_kit)
        _, system, cpu, _ = self.engine.split("-")
        self.cpu: Optional[Cpu] = CPUS.get(cpu)
        self.system = SYSTEMS.get(system) or System(f"unknown-{system}")
        told = dict(line.split(" ", 1) for line in (kit / "target.txt").read_text().splitlines())  # sdk/engine.cmake
        self.name = told["STENCILS"]
        self.sysroot = a.sysroot or told.get("CMAKE_SYSROOT") or told.get("CMAKE_OSX_SYSROOT")
        if not a.clang and "Clang" not in told.get("CMAKE_CXX_COMPILER_ID", ""):
            sys.exit(f"the engine's compiler is {told.get('CMAKE_CXX_COMPILER_ID', 'not known')}: --clang has to say where one is")
        self.clang = a.clang or Path(told["CMAKE_CXX_COMPILER"]).parent
        first = (self.system.arm64 if self.cpu is ARM64 else self.cpu.triple) if self.cpu else cpu
        triple = a.target or not self.system.triple_is_ours and told.get("CMAKE_CXX_COMPILER_TARGET") or f"{first}-{self.system.triple}"
        self.machine = [*self.system.plain, f"--target={triple}", *self.system.headers(self)]
        keeps = self.cpu is None or self.system.keeps_rules
        self.features = self.asked_of_processor(a.features)
        self.machine += [f"-m{f}" for f in a.features]
        self.flags = [*self.machine, *FLAGS, *self.system.flags, *([] if keeps else self.cpu.flags)]
        self.checks = () if keeps else self.cpu.checks
        self.arguments = list(arguments(kit))
        self.compiler = re.sub(r"^Android \((\d+).*?\) (clang version \S+)", r"Android \2, build \1",
                               run(self.clang / "clang", "--version").splitlines()[0]).split(" (")[0]
        if system == "darwin" and self.compiler.startswith("Apple clang"):
            self.flags += ["-Xclang", "-fno-split-cold-code"]  # Apple Clang only

    def asked_of_processor(self, features):
        """All that Clang may use with these, as the words of FEATURES in its order."""
        if not features:
            return []
        if unknown := set(features) - set(FEATURES.values()):
            sys.exit(f"no table may ask for {', '.join(sorted(unknown))}: FEATURES has {', '.join(dict.fromkeys(FEATURES.values()))}")
        write(self.work / "features.cpp", "")
        macros = lambda *flags: set(re.findall(r"^#define (\w+)", run(self.clang / "clang", *self.machine, *flags, "-dM", "-E",
                                                                       self.work / "features.cpp"), re.M))
        more = macros(*(f"-m{f}" for f in features)) - macros()
        if unknown := more - set(FEATURES):
            sys.exit(f"these features bring what FEATURES does not have: {', '.join(sorted(unknown))}")
        return list(dict.fromkeys(word for macro, word in FEATURES.items() if macro in more))

    def clang_text(self, source, text, to, *flags):
        write(self.work / source, text)
        run(self.clang / "clang", *flags, self.work / source, "-o", self.work / to)
        return (self.work / to).read_text(encoding="utf-8")


def check_convention(build):
    """The convention stencils call each other by, asked for without -w, under which a compiler that has none for the CPU says
    nothing and takes the ordinary one."""
    state = "const void* f, void* s, U a, U b, U c, U d, U e, unsigned g, int h"
    write(build.work / "convention.cpp", f"""using U = unsigned long long;
__attribute__((preserve_none)) bool next({state});
__attribute__((preserve_none)) bool one({state}) {{ [[clang::musttail]] return next(f, s, b, a, c, d, e, g, h); }}
""")
    r = subprocess.run([str(c) for c in (build.clang / "clang", *build.machine, "-std=c++20", "-O2", "-Werror", "-S",
                                         build.work / "convention.cpp", "-o", build.work / "convention.s")],
                       capture_output=True, text=True, encoding="utf-8", errors="replace")
    if r.returncode:
        first = next((line for line in r.stderr.splitlines() if " error: " in line), r.stderr)
        sys.exit(f"{build.name}: nothing is made. {build.compiler} has no convention for this CPU by which one stencil could hand "
                 f"its registers to the next (preserve_none, musttail):\n  {first.split(' error: ')[-1]}")
    return "preserve_none and musttail are taken"


def made_table(build, text, said):
    """The file for src/blocks/stencils, and what to say of it."""
    cpu = build.cpu
    if cpu.masks == 64:
        text = text.split("#if !defined(__x86_64__)", 1)[0]
        convention = check_convention(build)
    else:
        convention = "ghccc, by LLVM's text"
    names = re.findall(r"^RECK2_STENCIL\((\w+)\)", text, re.M)
    text = cpu.compile(build, text)
    text = re.sub(r"^\s+\.section\s+\.text\.stencil_[^\n]*\n(?:\s+\.(?:globl|p2align|type)[^\n]*\n)*(stencil_\w+):[^\n]*\n(.*?)^\.Lfunc_end\d+:\n"
                  r"\s+\.size[^\n]*\n", lambda m: arranged(m, cpu), text, flags=re.M | re.S)
    text = re.sub(r'^\s+\.section\s+("?\.text\.[^",\n]*"?),[^\n]*\n.*?^\.Lfunc_end\d+:\n', owned, text, flags=re.M | re.S)
    text, wide, frames = cpu.frames(text)
    write(build.work / "arranged.s", text)
    run(build.clang / "clang", *build.machine, "-c", build.work / "arranged.s", "-o", build.work / "stencils.o")
    checks = [f"convention: {convention}", f"frames: {frames}", *(f"registers: {check(build)}" for check in build.checks)]
    made, size = table(Object(build.work / "stencils.o"), names, said, wide, cpu)
    return made, [size, *checks]


def header_of_64_bits(build):
    """The stencils' header for a raw set: it knows the CPUs of the tables by name, and here every other one of 64 bits is as
    arm64, with all of the state in registers. A copy, since the header is a part of the engine's name."""
    folders = [Path(b) for a, b in zip(build.arguments, build.arguments[1:]) if a == "-I"]
    place = Path("reck2/blocks/stencil.hpp")
    text = next(f / place for f in folders if (f / place).exists()).read_text(encoding="utf-8")
    known = "#if defined(__x86_64__) || defined(__aarch64__)"
    if text.count(known) != 2:
        sys.exit(f"{place} asks for the CPU in another way than this knows")
    file = build.work / "raw" / place
    file.parent.mkdir(parents=True, exist_ok=True)
    write(file, text.replace(known, f"{known} || __SIZEOF_POINTER__ == 8"))
    return ["-I", str(build.work / "raw")]


def raw_set(build, text, said):
    """The code of every section and what Clang's object says is to be filled in there, not interpreted, and what to say of it."""
    convention = check_convention(build)
    text = text[:text.index("#if !defined(__x86_64__)")]
    write(build.work / "stencils.cpp", text)
    run(build.clang / "clang", *build.flags, *header_of_64_bits(build), *build.arguments, "-c", build.work / "stencils.cpp",
        "-o", build.work / "stencils.o")
    o = Object(build.work / "stencils.o")
    reader = build.clang / "llvm-readelf"
    listed = run(reader, "-r", "-W", build.work / "stencils.o") if shutil.which(str(reader)) else ""
    words = {int(info, 16) & 0xFFFFFFFF: kind for info, kind in re.findall(r"^[0-9a-f]{16}\s+([0-9a-f]{16})\s+(R_\w+)", listed, re.M)}
    kinds, stencils, size = collections.Counter(), 0, 0
    out = [f"raw set, not a table: no engine takes it (tools/stencils/make.py)\n{build.name}, engine {said['engine']}, source {said['source']}, "
           f"{said['compiler']}, ELF machine {o.machine}\n"]
    for i, s in enumerate(o.sections):
        if not s["flags"] & 2 or not s["size"]:  # what is loaded
            continue
        code, stencil = o.content(i), s["name"].startswith(".text.stencil_")
        stencils, size = stencils + stencil, size + (len(code) if stencil else 0)
        out.append(f"\n{s['name']} {len(code)} bytes, aligned to {s['align']}\n")
        out += [f"  {code[k:k + 32].hex()}\n" for k in range(0, len(code), 32)]
        for at, kind, (name, section, value), add in o.relocations.get(i, []):
            kinds[words.get(kind, str(kind))] += stencil
            out.append(f"  at {at}: {words.get(kind, kind)} {name or o.sections[section]['name']}{f' + {value}' if value else ''} {add:+}\n")
    return "".join(out), [f"{stencils} stencils, {size} bytes, {sum(kinds.values())} relocations: "
                          + ", ".join(f"{kind} {n}" for kind, n in kinds.most_common() if n), f"convention: {convention}"]


def differences(old, new):
    """What is not the same in two tables, in a line."""
    words = lambda text: re.search(r'StencilSet set = \{\n\s+"(.*?)",\n\s+R"\((.*?)\)",\n\s+"(.*?)", "(.*?)",\n\s+"(.*?)"', text).groups()
    found = [f"{what} {a} there, {b} here" for what, a, b in zip(("engine", "options", "steps", "source", "compiler"), words(old), words(new)) if a != b]
    parts = lambda text: dict(re.findall(r"constexpr [\w* ]+ (\w+)\[\] = \{\n(.*?)^\};", text, re.M | re.S))
    old, new = parts(old), parts(new)
    return "; ".join(found + [f"{name} differs" for name in {**old, **new} if old.get(name) != new.get(name)]) or "the text around the table"


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--program", type=Path, required=True)
    of = p.add_mutually_exclusive_group(required=True)
    of.add_argument("--sources", type=Path)
    of.add_argument("--kit", type=Path)
    p.add_argument("--toolchain", type=Path)
    p.add_argument("--clang", type=Path)
    p.add_argument("--sysroot", type=Path)
    p.add_argument("--target")
    p.add_argument("--work", type=Path, default=Path("stencils"))
    p.add_argument("--check", action="store_true")
    p.add_argument("--replace-site", nargs=2, metavar=("NAME", "OLD_TABLE"), help="regenerate one site with an unchanged engine ABI")
    p.add_argument("--raw", action="store_true")
    p.add_argument("--features", type=lambda text: text.split(","), default=[])
    p.add_argument("--out", type=Path)
    a = p.parse_args()
    if a.kit and a.toolchain:
        p.error("the kit is of a system already: --toolchain goes with --sources")
    if a.features and not a.out:
        p.error("--features goes with --out: a table in this folder is for every processor of its kind")
    if a.raw and a.out:
        p.error("--out is for a table: a raw set goes to --work")
    if a.out and a.out.resolve().parent == HERE:
        p.error(f"--out: {HERE} has the built-in tables only")
    a.work = a.work.resolve()
    a.work.mkdir(parents=True, exist_ok=True)
    build = Build(a, a.kit or configured(a.sources.resolve(), a.toolchain and a.toolchain.resolve(), a.work / "engine"))
    raw = a.raw or not build.cpu
    sites = [HERE / "sites.txt"]
    source, fixed = run(a.program, *sites, "--digits").split()
    said = {"engine": build.engine, "options": build.options, "source": source, "fixed": fixed, "compiler": build.compiler,
            "function": re.sub(r"\W", "_", a.out.stem) if a.out else "stencil_set",
            "include": '#include "reck2/blocks/stencil_set.hpp"\n\n' if a.out else "",
            "features": f',\n        "{" ".join(build.features)}"' if build.features else "",
            "forms": [line for f in sites for line in f.read_text(encoding="utf-8").splitlines()]}
    if a.replace_site:
        if raw or a.features:
            p.error("--replace-site is for built-in tables")
        said["site"], previous = a.replace_site
        said["base"], indexed_base = Path(previous).read_text(encoding="utf-8").split("namespace reck2::blocks::indexed {")
    made, report = (raw_set if raw else made_table)(build, run(a.program, *sites), said)
    if not raw:
        # Compile in isolation: support layout, references and patch order of existing rows stay fixed.
        args = [a.program, "--indexed", *sites]
        source, fixed = run(*args, "--digits").split()
        build.work = a.work / "indexed"
        build.work.mkdir(exist_ok=True)
        if a.replace_site:
            said["base"] = indexed_base
        extra, checks = made_table(build, run(*args), dict(said, source=source, fixed=fixed, include=""))
        made += "\n" + extra.replace("namespace reck2::blocks", "namespace reck2::blocks::indexed")
        report.extend(["indexed: " + checks[0], *checks[1:]])
    if build.features:
        report.append(f"asked of the processor: {' '.join(build.features)}")
    print("\n  ".join([f"{build.name}: engine {build.engine}", f"{build.compiler} {' '.join(build.machine)}", *report]))
    target = a.work / f"{build.name}.raw.txt" if raw else a.out.resolve() if a.out else HERE / f"{build.name}.inc"
    if not a.check or raw:
        write(target, made)
        print(f"  written: {target}")
    elif (there := target.read_text(encoding="utf-8")) == made:
        print(f"  the same as {target}")
    else:
        write(a.work / target.name, made)
        sys.exit(f"  not the same as {target}, but {a.work / target.name}: {differences(there, made)}")


if __name__ == "__main__":
    main()
