# Two x87 formulas without an x87 unit

How fast can ARM64 compute, bit for bit, what the game computes in the x87 unit? Two formulas: TT Set Dynamic Position
(`follow`) and the idle step of TT Extra (`orbit`), at 24- and 64-bit precision, rounding to nearest. The results are in
[`docs/measurements/arm64-x87.md`](../../docs/measurements/arm64-x87.md). An experiment: nothing else in the tree uses it.

| file | |
|---|---|
| `model.hpp` | the two formulas, operation for operation, on libx87 |
| `integers.hpp` | the same operations on 64-bit significands |
| `doubles.hpp` | the host's double (64 bits) and float (24 bits), each with a test that proves the result or refuses it |
| `main.cpp` | comparison and timing |
| `x87_x64.asm` | the same in x87 instructions, for MSVC on x64 |
| `ivp.cpp` | the same on the x87 class of the game's physics engine, if its sources are given |

```sh
cmake -S experiments/arm64-x87 -B build -DCMAKE_BUILD_TYPE=Release      # MSVC: in an x64 developer prompt, -G Ninja
cmake --build build
build/arm64_x87 N [SEED] [FILE]
```

- `N` random inputs of each of four kinds, for each formula and precision; 0 only times. The first model listed is the
  reference. Add `-DIVP_DIR=<physics_RT/ivp>` for the class the game runs; without it libx87 is the reference.
- `FILE`: recorded inputs, 80 bytes each, little endian: the formula (0 follow, 1 orbit) as a 32-bit integer, then the
  19 floats (order at the top of `model.hpp`). None are in the repository.
- Timing: 4096 inputs drawn from the whole file. "One by one": no call waits for another. "Chained": where the next input
  lies depends on the last result, so each call waits for it; the inputs are the same 4096.

**The compiler must not fuse `a * b + c`** (`-ffp-contract=off`; Clang and GCC do so by default on ARM64), must not use
fast-math, and the thread must round to nearest without flushing denormals. With fusing allowed the comparison reports
differences at once.
