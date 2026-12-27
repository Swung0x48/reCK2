---
name: reck2-stencil-tables
description: Making and checking the JIT's stencil tables with tools/stencils/make.py, and bringing the JIT to a new system or a new CPU: what the tool needs, which files name a platform, what must be proved before a table is committed, and what a new CPU costs beyond a new system. Use when a table must be remade, when scripts run interpreted on a platform that should stitch, or when porting reCK2's JIT.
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

## The tool

```
python tools/stencils/make.py --program reck2-stencils --kit DIR --clang DIR [--sysroot DIR] [--work DIR] [--check]
```

| Argument | What it is |
|---|---|
| `--program` | `reck2-stencils`, built from `tools/stencils/stencils.cpp` (CMake target of the same name). It writes the stencils' C++ source from `src/blocks/stencils/sites.txt` |
| `--kit` | the folder `module_kit` of an **engine build for the target** (`<build>/module_kit`). It gives the headers, the definitions and the engine's name |
| `--clang` | the folder that holds `clang`, 19 or later. Apple's on macOS (`/usr/bin`), the NDK's for Android |
| `--sysroot` | for arm64 Linux made on another kind of machine: that system's headers and GCC |
| `--work` | scratch folder for the generated source, assembly and object |
| `--check` | compare with the committed file instead of writing; status 1 if they differ |

The tool picks the table from the engine name inside the kit, so **the kit decides the platform**, not the machine
the tool runs on.

Three facts to remember:

- **Only the same Clang makes the same bytes.** Each table records its compiler. `--check` with another Clang fails
  without anything being wrong.
- **A table carries the engine's name.** When a public header of the engine or a block source changes, the name
  changes and **every** table must be remade, or the engine refuses them and interprets.
- **The engine's name is `<hash>-<system>-<cpu>-<object format>`.** The hash is the same on every platform for one
  source tree.

## Remaking the tables after a change

1. Build the engine for each platform (`sdk/engine.py`, any target), so each has a fresh `module_kit`.
2. Build `reck2-stencils` once per host machine.
3. Run `make.py` once per table, on the machine and with the Clang the table names.
4. `make.py --check` afterwards, and play records stitched (below). A table that was only remade is not verified.

## A new system on a CPU that has a table

This is the common case: another OS for x64, x86 or arm64.

**1. Build the engine and the player for it.** This is most of the work, and it has nothing to do with stencils.
Prove the port first: play the reference records **interpreted** (`--interpret-only`) and compare with the reference
outputs. If these differ, stop: the table cannot fix a port.

**2. Teach the tool the platform** (`tools/stencils/make.py`, function `main`):

| Where | What to add |
|---|---|
| the engine-name test | how the new name ends, e.g. `-android-aarch64-itanium` |
| `machine` | Clang's `--target=` for it, and what finds its headers |
| `flags` | the flag set: reuse `FLAGS_ELF_ARM` or `FLAGS_X86`, or add one |
| `target` | the file name of the new table |

**3. Teach the engine the platform:**

| File | What |
|---|---|
| `src/blocks/stencil_set.cpp` | `#include` the new `.inc` under the right `#if` |
| `src/blocks/code_memory.cpp` | how to get pages near the engine, make them writable, then executable; page size; the instruction-cache flush on CPUs that need one |
| `src/blocks/code_frames.cpp` | how unwind records are registered, so a fault inside a block called from stitched code is caught |
| `src/blocks/stencil_code.cpp` | functions the stencils call by name that this system's C library spells differently |
| `tests/CMakeLists.txt`, `tools/CMakeLists.txt` | the list of systems, and the planted wrong holes for this table |

**4. Decide the platform's rules before compiling**, and make the tool check them:

- **Reserved registers.** arm64 tables are compiled with `-ffixed-x18`, because Android and macOS keep x18 for the
  system; `make.py` disassembles the result and stops on any use (`check_registers`).
- **Frames.** Every function that calls something keeps a frame (`check_frames`), or unwinding through it fails.
- **No jump tables, no outlining, no branch protection, no stack protector** in stencils: each of them puts
  something into the code that the stitcher does not know.

**5. Make the table**, then prove it. All of these, on the real system:

| Check | Passes when |
|---|---|
| records stitched (`--interpret`) | outputs equal the references, for every set of needs |
| stitched against interpreted against library | the three are equal among themselves |
| `--leave-every`, `--edit-every`, `--fault-every` with stitched code | equal; the fault row proves the unwind records |
| the small graphs (`ck_graphs --stitch`) | equal the expected output |
| the player's log | no block "without a stencil"; if there is one, add its line to `sites.txt` and remake |
| a planted wrong hole | the run fails. A table whose errors nothing sees is not proved |
| the made code | no reserved register in it |

**6. Commit** the `.inc`, the tool's and the engine's changes, the test lists, and the platform in
`docs/spec/native-code.md` section 10.

## Things each system taught us

| System | Lesson |
|---|---|
| Windows | compiled for ELF with MSVC's C++ rules: COFF has no relocation for a constant inside an instruction |
| 32-bit x86 | the convention stencils call each other by has no name in C++: the code goes through LLVM's text form. Only four values fit in registers; graphs with more than 32 children need the wide stencils |
| macOS | memory for code is asked for in the system's own way; write and execute are never allowed together; the hardened runtime needs an entitlement |
| Android | **link the C++ library statically**: with the shared one, a fault in stitched code aborts the program. Heap pointers carry a tag in the top byte, which is harmless because no hole holds an object's address. Pages are 4 KB or 16 KB: allocate in 16 KB units |
| arm64 in general | a hole is two instructions, not one constant; flush the instruction cache after writing |

## A new CPU

A new system reuses everything; a new CPU does not. Beyond all of the above it needs:

| Part | Work |
|---|---|
| relocations | `make.py` reads the object's relocations and turns each into a hole kind (see the comment above `table`). A new CPU has its own set: each kind used must be given a meaning |
| hole kinds | `include/reck2/blocks/stencil.hpp` and the stitcher (`src/blocks/stitch.cpp`) patch each kind: how a number, an address and a branch are written into that CPU's instructions |
| the calling convention between stencils | the script's state lives in registers across stencils (`preserve_none` on x64 and arm64). The CPU needs a convention with enough registers and guaranteed tail calls, or the 32-bit way: fewer in registers, the rest in the record |
| reach | how far a branch and an address load reach decides where code memory must lie |
| the first and last stencil | entering from C++ and returning to it, with the stack as that CPU's rules want |

Expect a session of design before any table. Write the CPU's row into `docs/notes/jit-design.md` section 4 first.

## Not covered by the checks

- About a third of a table's holes are never executed by the reference records. A wrong value there passes every row.
- CI compares a hash of the stencil source, not the tables' bytes.
- Tables are verified on the machines we have. A table for a system nobody ran is a guess.
