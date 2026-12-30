# reCK2

A reimplementation of the script engine of Virtools CK2, made for Ballance.

- **Same CK API.** A host and its building blocks compile against it as before.
- **Same results.** Checked against the original on recorded runs.
- **Compiled, not walked.** Behavior graphs become machine code.

## At a glance

reCK2 replaces the script side of CK2 only. Everything else stays [doyaGu's CK2](https://github.com/doyaGu/CK2).

| reCK2 | Still CK2 |
|---|---|
| behaviors, links, IOs, parameters | objects, scenes, rendering |
| the behavior manager | physics, plugins |
| what executes scripts | file loading |

```mermaid
flowchart LR
  F["Behavior graphs<br/>in the game's files"] --> L["Lean code"]
  E["The host's edits<br/>and needs"] --> L
  L --> A["Script library"]
  L --> J["Stitched code"]
  L --> I["Interpreter"]
  A --> S["One script state,<br/>the same results"]
  J --> S
  I --> S
```

Three ways to run a script, tried in this order:

| Way | What it is | Needs |
|---|---|---|
| Script library | C++ compiled ahead of time | a library built for this engine |
| Stitched code | copy-and-patch JIT at run time | nothing |
| Interpreter | the reference | nothing |

- All three share one state and can be switched in the middle of a run.
- The engine calls no compiler and starts no thread.
- x87 arithmetic is done in software, so x64 and arm64 give the original's results.

## What it is for

- **TAS replay**: the backend of a TAS player or editor.
- **Multiplayer**: game logic on server and clients, with rollback; many rooms in one process.
- **The game itself**: the script engine of the real client.

## Using it

**Build the library and its tests.** No game files needed.

```
git submodule update --init
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Requires CMake 3.25+ and a C++20 compiler (MSVC, GCC, Clang). With Visual Studio add `--config <configuration>` to the build and `-C <configuration>` to the tests.

**Build an engine with reCK2 in it.**

```
python sdk/engine.py --studio <checkout of BallanceTASStudio> --out <folder> --target BallanceMMOSimTool
```

| Option | Meaning |
|---|---|
| `--target` | `BallanceMMOSimTool` (the player), `reck2_aot`, `ck_load`, `ck_graphs`, ... |
| `--x86` | 32-bit |
| `--render` | x64 Studio player with a hidden OpenGL window |
| `--reference` | the same world with CK2's own script classes, to compare against |

Outside sources are fetched at the commits named in [`sdk/inputs.txt`](sdk/inputs.txt).

**Compile a game's scripts.**

```
reck2_aot --game <game folder> <output folder> --needs timeline,replay
```

The player updates the view by default for client and timeline. Pure replay and simulation leave it off.
See [view updates and library selection](hosts/README.md#updating-the-view-between-steps).

**Embed it in your own program.** See [`skills/reck2-host-integration`](skills/reck2-host-integration/SKILL.md).

An ordinary CK host runs scripts without installing an executor. An optional adapter can
[identify the runtime and check its services](docs/host-runtime.md). Build once per engine SDK.

**CMake options.**

| Option | Values | Meaning |
|---|---|---|
| `RECK2_CK` | `OFF` (default), `ON` | build the CK API layer and the building blocks |
| `RECK2_ALLOCATOR` | `mimalloc` (default), `system` | `new` and `delete` of programs with an engine |
| `RECK2_ALLOCATOR_COLLECT_ON_EXIT` | `OFF` (default), `ON` | mimalloc returns its free pages before the process ends: a few ms; for leak checks |
| `RECK2_SORT` | `original` (default), `stable` | the sort used where CK sorts unstably |

## Where to look

| For | Read |
|---|---|
| embedding, libraries, tools, pitfalls | [`skills/`](skills/README.md) |
| the design | [`docs/design.md`](docs/design.md) |
| formats and rules | [`docs/spec/`](docs/spec) |
| the JIT | [`docs/notes/jit-design.md`](docs/notes/jit-design.md) |
| a host's script edits | [`docs/notes/host-script-edits.md`](docs/notes/host-script-edits.md) |
| the hosts | [`hosts/README.md`](hosts/README.md) |
| implementation records | [`docs/impl/`](docs/impl) |
| code conventions | [`docs/impl/conventions.md`](docs/impl/conventions.md) |
| measurements | [`docs/measurements/`](docs/measurements) |

## Layout

```
include/reck2/    public headers
src/              the library
  classes/          CK's script classes
  blocks/           script execution, block kernels, the JIT
sdk/              building reCK2 into an engine: inputs, patches, headers
hosts/            the batch player and the reference player
tools/
  aot/              reck2_aot, the static compiler
  ck-load/          load without running, dump all state
  ck-graphs/        run small graphs against expected output
  block-check/      block kernels against the blocks' own functions
  reck2-dump/       print a script's structure and lean code
  stencils/         make and check the JIT's stencil tables
  oracle*/          record and replay execution traces
  x87-kernels/      the processor's x87 against the software model
tests/            run by CTest
skills/           how to embed and use it
docs/             documentation
third_party/      libx87 (submodule)
experiments/      early prototypes, not product code
```

Run outputs, binaries, game files and recordings are not in the repository.

## Acknowledgments

reCK2 stands on [doyaGu](https://github.com/doyaGu)'s reconstruction of Virtools and Ballance. Without those projects it would not exist.

| Project | License | Used for |
|---|---|---|
| [Ballanced](https://github.com/doyaGu/Ballanced) | MIT | the running Ballance in which traces are recorded |
| [CK2](https://github.com/doyaGu/CK2) | Apache-2.0 | the authority for CK's rules; its headers; `sdk/ck` and `src/classes` are written after it |
| [CKBuildingBlocks](https://github.com/doyaGu/CKBuildingBlocks) | Apache-2.0 | the building blocks, compiled in |
| [VxMath](https://github.com/doyaGu/VxMath) | Apache-2.0 | the math library, compiled in; its `XSort` in the default build |
| [libx87](https://github.com/doyaGu/libx87) | MIT | x87 arithmetic in software; submodule, compiled in |
| [CKParameterOperations](https://github.com/doyaGu/CKParameterOperations) | Apache-2.0 | the standard parameter operations, compiled in |
| [CKRenderEngine](https://github.com/doyaGu/CKRenderEngine) | Apache-2.0 | the rules of entity transforms and bounding boxes |
| [SdlInputManager](https://github.com/doyaGu/SdlInputManager) | none stated | how key parameter types are registered; not compiled in |
| [Virtools-SDK-2.1](https://github.com/doyaGu/Virtools-SDK-2.1) | none stated | local comparison against the original `CK2.dll`; not in the repository |
| [mimalloc](https://github.com/microsoft/mimalloc) (Microsoft) | MIT | `new` and `delete` of programs with an engine |

- None of these is copied into the repository, apart from the declarations in `sdk/ck` and the patches.
- Each is a submodule, fetched at a fixed commit, or used only to compare against.
- Some come from [Swung0x48](https://github.com/Swung0x48)'s forks.

Thanks also to [Bochs](https://github.com/bochs-emu/Bochs) and John R. Hauser's Berkeley SoftFloat: libx87's transcendental functions follow Bochs, and we compared against both.

## Related projects

| Project | License | Relation |
|---|---|---|
| [BallanceMMO](https://github.com/Swung0x48/BallanceMMO) | BSD-3-Clause | the multiplayer host |
| [BallanceModLoaderPlus](https://github.com/doyaGu/BallanceModLoaderPlus) | | the mod loader a new CK / BML SDK has to meet |
| [libnmo](https://github.com/doyaGu/libnmo) | MIT | reads and writes `.nmo` files |
| [ballance-tas](https://github.com/bzy-nya/ballance-tas) | GPL-3.0 | read for facts and methods only; no code copied or rewritten |

## License

BSD 3-Clause, see [`LICENSE`](LICENSE). Exceptions:

| Where | License | Why |
|---|---|---|
| `sdk/ck` | Apache-2.0 ([`LICENSE`](sdk/ck/LICENSE)) | written after CK2's public declarations; each file states its origin and changes |
| `sdk/patches`, `hosts/ck2`, `hosts/own/census` | their sources' own | pieces of CK2, CKBuildingBlocks and CKRenderEngine (Apache-2.0), the player and physics |
| `experiments/patches` | their sources' own | contain pieces of Ballanced and its CK2, BuildingBlocks and others |
| `third_party/libx87` | MIT | submodule, doyaGu's libx87, branch `c` |
| `XSort.h` in `src/program/sort.cpp` | Apache-2.0 | VxMath's sort, fetched at build time; not in the repository |
