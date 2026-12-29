# Script runtimes in a headless host

Build the same source separately for each engine and its SDK.
The CK classes have different private layouts. Do not swap DLLs in a running build.

| Host adapter | Engine | Check |
|---|---|---|
| Off | CK2 | Build from the host's own inputs, without a provider checkout. Run through CK. |
| On | CK2 | Build with the optional header only. A null manager selects the same ordinary path. |
| Off | reCK2 | No host setup. An active script must actually execute on a tick. |
| On | reCK2 | Check the interface version and requested capabilities before opting in. |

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
