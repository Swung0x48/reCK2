---
name: reck2-stencil-tables
description: Making and checking the JIT's stencil tables with tools/stencils/make.py, from the engine's sources and a toolchain file alone, and bringing the JIT to a new system or a new CPU. What the tool needs, the two kinds of result, how a table gets into an engine, and what must be proved before one is committed. Use when a table must be remade, when scripts run interpreted on a platform that should stitch, or when porting reCK2's JIT.
---

# Stencil tables

## What a table is

The JIT copies ready-made pieces of machine code (stencils) and fills their holes. The pieces are compiled ahead of
time by Clang and **committed** as `src/blocks/stencils/<system>-<cpu>.inc`. An engine build never runs Clang.

| Table | Made with | Made on |
|---|---|---|
| `windows-x64.inc`, `windows-x86.inc` | Clang, in MSVC's environment | Windows |
| `linux-x64.inc` | Clang | Linux |
| `macos-arm64.inc` | Apple's Clang | a Mac |
| `android-arm64.inc` | the NDK's Clang | Linux, cross |
| `linux-arm64.inc` | Clang, with a sysroot | Linux, cross |

One table per system and CPU, because the code is laid out and called by that system's compiler's rules.
A platform without a table is not an error: its scripts are interpreted, with the same results.

**A new system on a CPU that has a table is a toolchain file and one command. Adding the table to an engine is one file.**

## The tool

```
python sdk/engine.py ... --out DIR --sources        # once: the engine's patched sources, nothing configured or built
python tools/stencils/make.py --program reck2-stencils --sources DIR --toolchain FILE [--clang DIR] [--check]
```

| Argument | What it is |
|---|---|
| `--program` | `reck2-stencils`, built from `tools/stencils/stencils.cpp` (CMake target of the same name) for the machine this runs on. It writes the stencils' C++ source from `src/blocks/stencils/sites.txt` |
| `--sources` | the sources above. The tool configures them for the target in a few seconds and compiles nothing of them: no outside library is needed |
| `--toolchain` | CMake's toolchain file of the target: `CMAKE_SYSTEM_NAME`, `CMAKE_SYSTEM_PROCESSOR`, the compilers, `CMAKE_SYSROOT`. Left out: the system the tool runs on |
| `--clang` | the folder that holds `clang`, 19 or later, when the toolchain's compiler is not one (MSVC, GCC). Apple's on macOS (`/usr/bin`) |
| `--sysroot`, `--target` | what Clang is told, if not what the toolchain file says |
| `--kit` | instead of `--sources` and `--toolchain`: the folder `module_kit` of an engine build that is there |
| `--work` | scratch folder for the configure, the generated source, assembly and object |
| `--check` | compare with the committed file instead of writing; status 1 if they differ |
| `--raw` | write the raw kind (below) for a CPU that could have a table |
| `--features`, `--out` | a table of the host's own, for a newer processor ("A table from the host") |

On Windows run it in the environment of MSVC's compiler for the target: `vcvars64`, or `vcvarsall amd64_x86`.

The platform is what the configure finds, not the machine the tool runs on. The name `<system>-<cpu>` is derived the way
the engine's own name is. Every run ends with a report: the engine's name, the compiler and its target, the number of
stencils, bytes and holes, what the shared code calls by name, and the platform's checks.

## Two kinds of result

| | Table | Raw set |
|---|---|---|
| For | x64, x86, arm64 (the rows of `CPUS`) | every other CPU, or with `--raw` |
| File | `src/blocks/stencils/<system>-<cpu>.inc` | `<work>/<system>-<cpu>.raw.txt` |
| Holds | code, and what goes into each hole | code, and Clang's relocations as they are |
| An engine | takes it | cannot: nobody has said yet what the relocations mean |

Both need a Clang that has `preserve_none` and guaranteed tail calls on that CPU (32-bit x86 has a way of its own). The
tool asks it first; if it has not, it says so and makes nothing. Clang 23.1 has no `preserve_none` for riscv64,
loongarch64, ppc64le, s390x, 32-bit ARM and WebAssembly, so today none of them gets even a raw set.

Three facts to remember:

- **Only the same Clang makes the same bytes.** Each table records its compiler. `--check` with another Clang fails
  without anything being wrong.
- **A table carries the engine's name.** When a public header of the engine or a block source changes, the name
  changes and **every** table must be remade, or the engine refuses them and interprets.
- **A table also carries the compile options and definitions** that decide results, the ones a library's `options` line
  has (`module_options()`; not warnings, paths or how fast the code is). An engine built with others has the same name,
  but refuses the table, and the reason names the options that only one of the two has. Make tables from the options the
  engine is built with. `linux-x64.inc` is made for the engine as GCC compiles it (`CC=gcc CXX=g++`), which has two
  options more than Clang's (`-fno-devirtualize`, `-fno-devirtualize-speculatively`): an engine that Clang compiled for
  x64 Linux does not take it.
- **The engine's name is `<hash>-<system>-<cpu>-<object format>`.** The hash is the same on every platform for one
  source tree.

## Remaking the tables after a change

1. Export the sources anew (`sdk/engine.py --sources`).
2. Build `reck2-stencils` once per host machine: `sdk/engine.py ... --out DIR --target reck2-stencils`, which leaves it in
   `DIR/engine/build/reck2/tools`.
3. Run `make.py` once per table, on the machine and with the Clang the table names.
4. `make.py --check` afterwards, and play records stitched (below). A table that was only remade is not verified.

## A new system on a CPU that has a table

This is the common case: another OS for x64, x86 or arm64.

**1. Build the engine and the player for it.** This is most of the work, and it has nothing to do with stencils.
Prove the port first: play the reference records **interpreted** (`--interpret-only`) and compare with the reference
outputs. If these differ, stop: the table cannot fix a port.

**2. Make the table**: a toolchain file and the command above. The tool needs a change only if Clang must be told something
that is particular to the system: a row of `SYSTEMS` in `make.py`, or of `CPUS` for the CPU, with a function for a rule.
Without a row a system is taken as an ordinary ELF one.

**3. Add it to the engine**: the file `src/blocks/stencils/<system>-<cpu>.inc`, and nothing else. CMake finds it by its
name (`stencils/built_in.cmake`), and so do the checks of its source hash (`reck2_stencils_<name>`). Beside it goes
`<system>-<cpu>.holes`: the holes `lean_test` must notice when they are filled with the wrong number.

What the engine's own code asks of a system:

| File | What |
|---|---|
| `src/blocks/code_memory.cpp` | pages near the engine, first writable, then executable. Any system with `mmap` has it; Windows and Apple's arm64 (`MAP_JIT`) have their own |
| `src/blocks/code_frames.cpp` | how unwind records are registered, so a fault inside a block called from stitched code is caught. glibc's Linux takes a whole section, LLVM's library one function at a time |
| `src/blocks/stencil_code.cpp` | functions the stencils call by name that this system's C library spells differently |

**4. Decide the platform's rules before compiling**, and make the tool check them:

- **Reserved registers.** arm64 tables are compiled with `-ffixed-x18`, because Android and macOS keep x18 for the
  system; `make.py` disassembles the result and stops on any use (`check_registers`).
- **Frames.** Every function that calls something keeps a frame (`check_frames`), or unwinding through it fails.
- **No jump tables, no outlining, no branch protection, no stack protector** in stencils: each of them puts
  something into the code that the stitcher does not know.

**5. Prove it.** All of these, on the real system:

| Check | Passes when |
|---|---|
| records stitched (`--interpret`) | outputs equal the references, for every set of needs |
| stitched against interpreted against library | the three are equal among themselves |
| `--leave-every`, `--edit-every`, `--fault-every` with stitched code | equal; the fault row proves the unwind records |
| the small graphs (`ck_graphs --stitch`) | equal the expected output |
| the player's log | no block "without a stencil"; if there is one, add its line to `sites.txt` and remake |
| a planted wrong hole | the run fails. A table whose errors nothing sees is not proved |
| the made code | no reserved register in it |

**6. Commit** the `.inc` and its `.holes`, and the platform in `docs/spec/native-code.md` section 10.

## A table from the host

A host can hand over a table of its own, in the place of the built-in one: for a newer processor, or from a Clang of its choice.

**1. Make it.** On top of the command above, `--out`, and `--features` if it is for a newer processor:

```
python tools/stencils/make.py --program reck2-stencils --sources DIR [--clang DIR] --features avx2 --out windows-x64-avx2.cpp
```

`--features` takes the words of `FEATURES` in `make.py`, separated by commas. No other flag can be given to the stencils, and `fma`
is refused, with everything that brings it: it rounds once where the engine rounds twice. `--out` is a C++ source with one
function, called as the file is: `reck2::blocks::windows_x64_avx2()`. Keep it beside the host's own sources, never in
`src/blocks/stencils`: whatever lies there is built in, and the tool refuses that folder.

**2. Hand it in.** Compile the file into the program, declare the function, and give what it returns to the shelf:

```cpp
namespace reck2::blocks { const StencilSet* windows_x64_avx2(); }
blocks::Shelf shelf(runner, needs, blocks::Shelf::Fallback::Stitch, blocks::windows_x64_avx2());  // reck2/blocks/stencil_set.hpp
```

It must live as long as the shelf. Null means: stitch nothing.

**3. What the engine does with it.** At the first script to be stitched it looks at these, in this order:

| Looked at | Refused when |
|---|---|
| the engine's name | it is another engine's |
| `options` | an option that decides results or layout differs |
| `features` | this processor, or its system, lacks one, or the engine has no way to ask for it |
| the hashes of the source | the stencils are older than the steps |

Whatever the reason, the engine then takes the built-in table, and `Shelf::stencils_refused()` says why. **Print it:** results are the
same with either table, so nothing else shows that yours was not taken.

`options` and `features` are kept apart on purpose. `options` comes from the engine's build, and has to be the same on both sides.
`features` is only what the stencils' own code may ask of the processor; it changes neither results nor layout, so it is no
reason to refuse a table unless the processor lacks it. Two tables of one engine have the same name and the same options and differ in
`features`. The six built-in tables have none: they run on every processor of their kind.

**4. Prove it** as a built-in one ("Prove it" above), against the built-in table in the same program. Nothing in the library's tests or in
CI looks at a host's table: not at its hash, and `lean_test` has no wrong holes for it. It has to be remade by hand with the others.

## Things each system taught us

| System | Lesson |
|---|---|
| Windows | compiled for ELF with MSVC's C++ rules: COFF has no relocation for a constant inside an instruction |
| 32-bit x86 | the convention stencils call each other by has no name in C++: the code goes through LLVM's text form. Only four values fit in registers; graphs with more than 32 children need the wide stencils |
| macOS | memory for code is asked for in the system's own way; write and execute are never allowed together; the hardened runtime needs an entitlement |
| Android | **link the C++ library statically**: with the shared one, a fault in stitched code aborts the program. Heap pointers carry a tag in the top byte, which is harmless because no hole holds an object's address. Pages are 4 KB or 16 KB: allocate in 16 KB units |
| arm64 in general | a hole is two instructions, not one constant; flush the instruction cache after writing |

## A new CPU

A new system reuses everything; a new CPU does not. Start with the raw set the tool makes for it: it shows which
relocations there are. Beyond all of the above it needs:

| Part | Work |
|---|---|
| relocations | `make.py` reads the object's relocations and turns each into a hole kind (the `relocations` of its row in `CPUS`). A new CPU has its own set: each kind used must be given a meaning |
| hole kinds | `include/reck2/blocks/stencil.hpp` and the stitcher (`src/blocks/stitch.cpp`) patch each kind: how a number, an address and a branch are written into that CPU's instructions |
| the calling convention between stencils | the script's state lives in registers across stencils (`preserve_none` on x64 and arm64). The CPU needs a convention with enough registers and guaranteed tail calls, or the 32-bit way: fewer in registers, the rest in the record |
| reach | how far a branch and an address load reach decides where code memory must lie |
| the first and last stencil | entering from C++ and returning to it, with the stack as that CPU's rules want |

Expect a session of design before any table. Write the CPU's row into `docs/notes/jit-design.md` section 4 first.

## Not covered by the checks

- About a third of a table's holes are never executed by the reference records. A wrong value there passes every row.
- CI compares a hash of the stencil source, not the tables' bytes.
- Tables are verified on the machines we have. A table for a system nobody ran is a guess.
