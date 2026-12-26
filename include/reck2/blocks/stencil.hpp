#pragma once

// What the source of the stencils (lean::stencil_source) is written in. Clang only: a stencil hands the state of a graph's
// Execute to the next one in registers and ends in a jump there, and both are asked for by attributes. The names that begin
// with reck2_ and are defined nowhere are the holes; tools/stencils/make.py knows them, and src/blocks/stitch.cpp fills them.

#include "reck2/lean/native_steps.hpp"

// The variables of printed code (BeginText, src/lean/steps.hpp) that live from one step to the next.
#define RECK2_STATE_PARAMETERS                                                                                             \
    const reck2::lean::native::Frame *frame, std::byte *s, std::uint64_t active, std::uint64_t first, std::uint64_t queued, \
        std::uint64_t late, std::uint64_t opened, std::uint32_t depth, std::int32_t calls
#define RECK2_STATE frame, s, active, first, queued, late, opened, depth, calls

using Stencil = __attribute__((preserve_none)) bool (*)(RECK2_STATE_PARAMETERS);

extern "C" {
__attribute__((preserve_none)) bool reck2_next(RECK2_STATE_PARAMETERS);   // Operation::next
__attribute__((preserve_none)) bool reck2_other(RECK2_STATE_PARAMETERS);  // Operation::other
extern const char reck2_graph[], reck2_queue[], reck2_procedure[];        // Operation::graph and its places
extern const char reck2_children[], reck2_priorities[];                   // the addresses of its two lists
// The operation's own values, and the same as bits, which take 64 of them in the code.
#define RECK2_HOLES(X)                                                                                                    \
    X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15) X(16) X(17) X(18) X(19) X(20)    \
    X(21) X(22) X(23) X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31) X(32) X(33) X(34) X(35) X(36) X(37) X(38) X(39) X(40) \
    X(41) X(42) X(43) X(44) X(45) X(46) X(47) X(48) X(49) X(50) X(51) X(52) X(53) X(54) X(55) X(56) X(57) X(58) X(59)
#define RECK2_HOLE(n)               \
    extern const char reck2_v##n[]; \
    extern const char reck2_b##n[] __attribute__((model("large")));
RECK2_HOLES(RECK2_HOLE)
#undef RECK2_HOLE
}

namespace reck2::lean::native {
#define RECK2_HOLE(n)                  \
    inline constexpr Hole V##n{reck2_v##n}; \
    inline constexpr BitHole B##n{reck2_b##n};
RECK2_HOLES(RECK2_HOLE)
#undef RECK2_HOLE
inline constexpr Hole GraphAt{reck2_graph}, QueueAt{reck2_queue}, Procedure{reck2_procedure};
}  // namespace reck2::lean::native
using namespace reck2::lean::native;

#define RECK2_STENCIL(name) extern "C" __attribute__((preserve_none)) bool stencil_##name(RECK2_STATE_PARAMETERS)
#define RECK2_STENCIL_BEGIN                                                                                    \
    [[maybe_unused]] const Frame& f = *frame;                                                                  \
    [[maybe_unused]] Header& h = at<Header>(s, HeaderAt);                                                      \
    [[maybe_unused]] Graph& g = at<Graph>(s, GraphAt);                                                         \
    [[maybe_unused]] Queue& q = at<Queue>(s, QueueAt);                                                         \
    [[maybe_unused]] const std::int32_t (&priority)[64] = *reinterpret_cast<const std::int32_t (*)[64]>(reck2_priorities); \
    [[maybe_unused]] bool again = false;
#define RECK2_GO(where) [[clang::musttail]] return (where)(RECK2_STATE)
// A child graph's own code; it begins with nothing but the frame and the script's block.
#define RECK2_STENCIL_GRAPH                                                              \
    RECK2_INLINE bool run(const Frame& f) {                                              \
        std::uint64_t any;                                                               \
        any = __builtin_nondeterministic_value(any);                                     \
        std::uint32_t some;                                                              \
        some = __builtin_nondeterministic_value(some);                                   \
        return reck2_other(&f, f.s, any, any, any, any, any, some, static_cast<std::int32_t>(some)); \
    }
// Runs once, before any stencil: the table of the engine's functions, and those that the sources of sites fill.
#define RECK2_STENCIL_START                                           \
    static void fill();                                               \
    extern "C" void reck2_start(const void* table) {                  \
        reck2::blocks::engine = *static_cast<const reck2::blocks::EngineTable*>(table); \
        fill();                                                       \
    }                                                                 \
    static void fill()
