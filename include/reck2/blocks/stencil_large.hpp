#pragma once

// From here on a stencil is one of a graph that needs more bits than a register of 32-bit x86 has: its masks stay in the block,
// and the registers hold nothing. Only around a child the first of them holds the half of `active` it has its bit in, where the
// stencils of calls and sites want it (load_half, store_half), so those are the same for every graph.

#include "reck2/blocks/stencil.hpp"

#if defined(_MSC_VER)
extern "C" int __isa_available = 0;  // of the C runtime, which <bit> asks for tzcnt; with 0 it takes bsf
#endif

namespace reck2::lean::native {
// A bit of 64, as two numbers.
struct LargeBitHole {
    const char *low, *high;
    RECK2_INLINE operator std::uint64_t() const {
        return reinterpret_cast<std::uintptr_t>(low) | std::uint64_t{reinterpret_cast<std::uintptr_t>(high)} << 32;
    }
};
// `active`, which lies in the block here.
struct InBlock64 {
    const std::uint64_t& word;
    RECK2_INLINE operator std::uint64_t() const { return word; }
    RECK2_INLINE void operator=(std::uint64_t now) const { put(word, now); }
    RECK2_INLINE void operator|=(std::uint64_t bits) const { put(word, word | bits); }
};
#define RECK2_HOLE(n)                                     \
    extern "C" const char reck2_l##n[], reck2_h##n[];     \
    inline constexpr LargeBitHole L##n{reck2_l##n, reck2_h##n};
RECK2_HOLES(RECK2_HOLE)
#undef RECK2_HOLE
}  // namespace reck2::lean::native

#undef RECK2_STENCIL
#undef RECK2_STENCIL_BEGIN
#undef RECK2_STATE
#undef RECK2_BEGUN
#define RECK2_STENCIL(name) \
    extern "C" __attribute__((RECK2_CONVENTION)) bool stencil_##name(const std::byte* s, std::uint32_t one, std::uint32_t two, std::uint32_t three)
#define RECK2_STENCIL_BEGIN                                    \
    RECK2_IN_BLOCK                                             \
    [[maybe_unused]] std::uint64_t& opened = h.opened;         \
    [[maybe_unused]] const InBlock64 active{g.active};         \
    [[maybe_unused]] std::uint64_t& first = q.first;           \
    [[maybe_unused]] std::uint64_t& queued = q.queued;
#define RECK2_STATE s, one, two, three
#define RECK2_BEGUN q.first = first, q.queued = queued, q.late = late, q.depth = depth, q.calls = calls - 1;
