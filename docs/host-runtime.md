# Behavior runtimes in a headless host

Build the same source separately for each engine and its SDK.
The CK classes have different private layouts. Do not swap DLLs in a running build.

| Host adapter | Engine | Check |
|---|---|---|
| Off | CK2 | Build from the host's own inputs, without a provider checkout. Run through CK. |
| On | CK2 | Build with the optional header only. A null manager selects the same ordinary path. |
| Off | reCK2 | No host setup. An active script must actually execute on a tick. |
| On | reCK2 | Check the interface version and requested capabilities before opting in. |

## Optional adapter

Install the interface separately with

```sh
cmake -S sdk/host-api -B api
cmake --install api --prefix PREFIX
```

A host with its own CK SDK can then use this pattern.

```cmake
option(CK_ENABLE_SCRIPT_ADAPTER "Use optional script services" OFF)
if(CK_ENABLE_SCRIPT_ADAPTER)
    if(NOT TARGET reCK2::HostAPI)
        find_package(reCK2 CONFIG REQUIRED)
    endif()
    target_sources(player PRIVATE adapter.cpp)
    target_link_libraries(player PRIVATE reCK2::HostAPI)
endif()
```

The target provides only the header and `RECK2_HOST_API_AVAILABLE=1`.
In the adapter, check the major version in the high 16 bits of `RECK2_HOST_API_VERSION`.
See `tools/ck-runtime/adapter.cpp`. Check `CKGetBehaviorRuntime(context)` after context creation.
The result is borrowed. A null result means this context offers no compatible manager.
Use `GetRuntimeInfo()` to read the runtime version and feature bits.
Pass a mask as the second argument to require all those features.
No other CK calls change, including `Play` and `Process`.

Build the `ck_runtime` target in each assembled engine.
With the option off the test host includes only CK headers.
With it on, the same host also checks discovery, feature filtering, duplicate registration
and rejection of an incompatible major version. Run it with `--expect-runtime` on
reCK2 and without arguments on CK2. Each run checks a block called through an active graph,
then clears the world and repeats. Always close the context through CK.

Ordinary interpretation needs no configuration. A tool may install its own runner.

## Game edits

With `CKBR_PASSES`, call `Configure` once before the first file.
Pass a complete ordered table and a canonical needs string. A null table is valid only with zero rows.
Use stable names and variants. A null substitute can request a built-in variant.
The player knows `follows-no-camera` for TT Set Dynamic Position.
Unsupported passes reject the whole table. Keep function code loaded until the context closes.
Only after acceptance should the host switch off the corresponding world work.

The host edits graphs through CK in the loader, where the complete file first becomes available.
Call `FileReady` with the ordered edit signature after the composition.
Use `none` for no edits and a null pointer after each subsequent file.
The signature includes selected edits still due before the level and excludes refused edits.
BallanceMMO's `sim/ck_script_adapter.cpp` shares this order with the AOT printer.
Without the manager, keep ordinary graph edits and leave all work enabled.

## Standalone simulation

For plain CK2 follow the host's `cmake/headless/README.md`.
Supply its own library inputs and build with no CMake project injection.

To check the same simulation with reCK2, use a second fresh host export.
Apply just the script integration patches 0105, 0110, 0112, 0119, 0124 and 0125
from `sdk/patches`, in order at the root of the export. The host already supplies its physics hooks and seed.
Add these configure options to the host command, using absolute paths.

```sh
-DCMAKE_PROJECT_BallanceMMO_INCLUDE=PROVIDER/sdk/engine.cmake
-DRECK2_VXMATH_DIR=SOURCE/submodule/Ballanced/Source/VxMath
```

The existing CK2Static target selects the script implementation. There is no Studio
player or kernel catalog in this build. Leave the adapter off for the ordinary interpreter check.

## Checking dependencies

Run `python sdk/check/host.py HOST` on each checkout.
Run `python sdk/check/host.py SOURCE --plain BUILD` on the assembled headless source and its Ninja build.
The plain build must complete first, with no injected CMake project, library patches from this tree,
generated SDK or provider include directories. The scan runs outside the build.
It checks source names, then Ninja commands and actual header dependencies.

The only implementation-type exception is Studio's existing script snapshot seam.
The owner is in `studio_snapshot.h`. Its value and operation declarations are in `studio_ck_state.h`
and the corresponding definitions in `studio_ck_state.cpp`.
The exception covers just the existing engine snapshot header and types.
Keep the native CK save paths, world store and rollback code unchanged.

The current batch host still has direct executor dependencies.
A clean standalone MMO build is one milestone. The full Studio row stays open until its adapter is complete.
The frozen and counting builds measure the old interpreter with separate recipes.
Neither those builds nor the SDK comparison tool prove a standalone host build.
