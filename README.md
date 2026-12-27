# reCK2

A reimplementation of the script engine of Virtools CK2, made for Ballance. The CK API stays as it is; behaviour graphs are compiled to machine code instead of being walked every frame, and the results stay the same.

## At a glance

Ballance's game logic is written as Virtools behaviour graphs: building blocks joined by links and parameters. CK2 walks those graphs every frame to decide which blocks run. reCK2 replaces exactly that script side: behaviours, links, IOs, parameters, the behaviour manager, and what executes them. Objects, scenes, rendering, physics, plugins and file loading remain [doyaGu's CK2](https://github.com/doyaGu/CK2).

```mermaid
flowchart LR
  F["Behaviour graphs<br/>in the game's files"] --> L["Lean code<br/>compiled once per graph structure"]
  E["The host's registered edits<br/>and what it needs"] --> L
  L --> A["Script library<br/>C++ compiled ahead of time"]
  L --> J["Stitched at run time<br/>copy-and-patch JIT"]
  L --> I["Interpreter<br/>the reference"]
  A --> S["One script state<br/>the same results"]
  J --> S
  I --> S
```

- **Three ways to run a script, one result.** A script with a prebuilt library runs from it; one without is put together at run time from ready-made pieces of machine code; what cannot be stitched is interpreted. All three read and write the same state, give the same results, and can be switched between in the middle of a run.
- **Still one CK2 to the host.** A host creates a context, loads files and calls `Process` every frame as before. The additions are optional: folders of script libraries, the choice of fallback, a table of the host's edits to scripts, and a statement of which of picture, sound, camera and the shared random sequence it needs.
- **Compiling and running are separate.** The engine calls no compiler and starts no thread. A player's machine needs no toolchain.
- **x87 arithmetic.** The original game's floating-point results depend on x87; here it is done in software (libx87), so x64 and arm64 give the same results.

## What it is for

- **Replaying TAS records**: run a record fast with the original's results, as the backend of a TAS player or editor.
- **Multiplayer**: run the game logic on server and clients, advancing, rolling back and re-simulating together with physics; many independent rooms in one process.
- **The game itself**: replace the script engine of the real client.

## Using it

**The library and its tests alone** (no game files needed). CMake 3.25 or later and a C++20 compiler (MSVC, GCC, Clang). libx87 is a submodule: clone with `--recursive`, or run `git submodule update --init` in an existing checkout.

```
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

With a multi-configuration generator (Visual Studio) add `--config <configuration>` to the build and `-C <configuration>` to the tests.

**An engine with reCK2 in it, and the tools.** `sdk/engine.py` gathers the outside sources at the commits named in [`sdk/inputs.txt`](sdk/inputs.txt), applies the patches and builds one target:

```
python sdk/engine.py --studio <checkout of BallanceTASStudio> --out <folder> --target BallanceMMOSimTool
```

`--target` is the player `BallanceMMOSimTool`, the static compiler `reck2_aot`, `ck_load`, `ck_graphs` and so on; `--x86` builds 32-bit; `--reference` builds the same world with CK2's own script classes, to compare against.

**Script libraries for a game.** The game's folder goes in, one library per set of needs comes out:

```
reck2_aot --game <game folder> <output folder> --needs replay
```

**Taking reCK2 into a program of your own**: see [`skills/reck2-host-integration`](skills/reck2-host-integration/SKILL.md).

Build options:

| Option | Meaning |
|---|---|
| `RECK2_CK` | build the CK API layer and the building blocks compiled in (off by default; needs outside sources, fetched from GitHub at configure time unless a local checkout is given) |
| `RECK2_ALLOCATOR` | `new` and `delete` of the programs with an engine: `mimalloc` (default) or `system` |
| `RECK2_SORT` | the sort used where CK sorts unstably: `original` (default, as the original) or `stable` |

## Where to look

| For | Read |
|---|---|
| embedding, making libraries, each tool, the pitfalls | [`skills/`](skills/README.md) |
| the overall design | [`docs/design.md`](docs/design.md) |
| lean code, compiled code and the library format, the block table, the trace format, x87 operations | [`docs/spec/`](docs/spec) |
| the JIT's design and measurements | [`docs/notes/jit-design.md`](docs/notes/jit-design.md) |
| how a host's script edits are classified, and what a multiplayer host still needs | [`docs/notes/host-script-edits.md`](docs/notes/host-script-edits.md) |
| the hosts and the reference player | [`hosts/README.md`](hosts/README.md) |
| implementation records and the [code conventions](docs/impl/conventions.md) | [`docs/impl/`](docs/impl) |
| measurements | [`docs/measurements/`](docs/measurements) |

## Layout

```
include/reck2/    public headers
src/              the library
  classes/          CK's script classes
  blocks/           what runs scripts, the block kernels, the JIT and its stencil tables
sdk/              building reCK2 into an engine: the list of outside inputs, patches, the script classes' headers
hosts/            hosts: the batch player, and the reference player to compare with
tools/            command-line tools
  aot/              the static compiler reck2_aot
  ck-load/          loads without running and dumps all state
  ck-graphs/        runs small graphs and compares with the expected output
  block-check/      block kernels against the blocks' own functions
  reck2-dump/       prints a script's structure and lean code
  stencils/         makes and checks the JIT's stencil tables
  oracle*/ proto-check/   recording and replaying execution traces
  x87-kernels/      the processor's x87 instructions against the software model
tests/            tests, run by CTest
skills/           how to embed and use it
docs/             documentation
third_party/      libx87 (submodule)
experiments/      early prototypes and measurement scripts, not product code
```

Run outputs, binaries, game files and recordings are not in the repository.

## Acknowledgements

reCK2 stands on [doyaGu](https://github.com/doyaGu)'s reconstruction of Virtools and Ballance; without those projects it would not exist. It uses (the last one is not his):

- [Ballanced](https://github.com/doyaGu/Ballanced) (MIT): a Ballance that runs; the traces are recorded in its engine.
- [CK2](https://github.com/doyaGu/CK2) (Apache-2.0): the source-level reconstruction of the behaviour engine. It is the authority for CK's rules; the world's classes use its headers, the declarations of the eleven script-side classes (`sdk/ck`) are written after its public part, and those classes' access, copy and deletion (`src/classes`) are rewritten from its source.
- [CKBuildingBlocks](https://github.com/doyaGu/CKBuildingBlocks) (Apache-2.0): the building blocks. Their source is compiled in and run.
- [VxMath](https://github.com/doyaGu/VxMath) (Apache-2.0): the maths library, compiled in. The default build needs it too, headers only: sorting calls its `XSort`.
- [libx87](https://github.com/doyaGu/libx87) (MIT): x87 addition, subtraction, multiplication, division, square root, rounding, loads and stores, and the transcendental functions; the submodule `third_party/libx87`, compiled in.
- [CKParameterOperations](https://github.com/doyaGu/CKParameterOperations) (Apache-2.0): the standard parameter operations, compiled in.
- [CKRenderEngine](https://github.com/doyaGu/CKRenderEngine) (Apache-2.0): the rules of entity transforms and bounding boxes come from it.
- [SdlInputManager](https://github.com/doyaGu/SdlInputManager) (no licence file; its code is not compiled in): the input manager, the authority for how key parameter types are registered.
- [Virtools-SDK-2.1](https://github.com/doyaGu/Virtools-SDK-2.1) (no licence file; not in the repository): headers and import libraries, for building programs locally that compare against the original `CK2.dll`.
- [mimalloc](https://github.com/microsoft/mimalloc) (MIT, Microsoft): `new` and `delete` of the programs with an engine (the player, `reck2_aot`, `ck_graphs`).

Apart from the declarations in `sdk/ck` and the patches, all of these are taken at fixed commits, as a submodule, fetched at build time, or used only to compare against, and are not copied into the repository; some come from [Swung0x48](https://github.com/Swung0x48)'s forks.

Thanks also to [Bochs](https://github.com/bochs-emu/Bochs) and to John R. Hauser's Berkeley SoftFloat: libx87's transcendental functions follow Bochs's steps and coefficients, and we compared against both.

## Related projects and licence

- [BallanceMMO](https://github.com/Swung0x48/BallanceMMO) (BSD-3-Clause).
- [BallanceModLoaderPlus](https://github.com/doyaGu/BallanceModLoaderPlus): the mod loader that a new CK / BML SDK has to meet.
- [libnmo](https://github.com/doyaGu/libnmo) (MIT): reads and writes `.nmo` files.
- [ballance-tas](https://github.com/bzy-nya/ballance-tas): GPL-3.0 since 2026-12-24 (no licence file before). This repository is BSD 3-Clause, so it only records facts and methods read from that project's documents, structure and source; none of its code is copied or rewritten.

The repository's own content is under the BSD 3-Clause licence, see [`LICENSE`](LICENSE). Exceptions:

- The patches in `experiments/patches` contain pieces of the source of Ballanced and of its CK2, BuildingBlocks and other projects, which stay under their own licences.
- The headers in `sdk/ck` are written after the public declarations of [CK2](https://github.com/doyaGu/CK2), with the private part replaced by reCK2's own, and are under Apache-2.0; each file states its origin and changes at the top, and the licence text is the [`LICENSE`](sdk/ck/LICENSE) there.
- The patches in `sdk/patches` and `hosts/ck2` contain pieces of the source of CK2, CKBuildingBlocks and CKRenderEngine (Apache-2.0); some of them, and some in `hosts/tas-studio` and `hosts/own`, also contain pieces of BallanceMMO and BallanceTASStudio, which stay under their own licences.
- `third_party/libx87` is a submodule pointing at doyaGu's [libx87](https://github.com/doyaGu/libx87) (branch `c`), under MIT; see the `LICENSE` there.
- The core library (`src/program/sort.cpp`) compiles in the sort of [VxMath](https://github.com/doyaGu/VxMath), from the header `XSort.h` fetched at build time, under Apache-2.0; its source is not in the repository.
