#pragma once

// What the source of the stencils (lean::stencil_source) is written in. Clang only: a stencil hands the state of a graph's
// Execute to the next one in registers and ends in a jump there, and both are asked for by attributes. The names that begin
// with reck2_ and are defined nowhere are the holes; tools/stencils/make.py knows them, and src/blocks/stitch.cpp fills them.

#include "reck2/lean/native_steps.hpp"

// The variables of printed code (BeginText, src/lean/steps.hpp) that live from one step to the next.
#if defined(__x86_64__) || defined(__aarch64__)
#define RECK2_CONVENTION preserve_none
#if defined(__x86_64__)
#define RECK2_BIT_MODEL __attribute__((model("large")))
#else
#define RECK2_BIT_MODEL  // every hole is a pair of instructions, and holds one
#endif
#define RECK2_STATE_PARAMETERS                                                                                             \
    const reck2::lean::native::Frame *frame, const std::byte *s, std::uint64_t active, std::uint64_t first, std::uint64_t queued, \
        std::uint64_t late, std::uint64_t opened, std::uint32_t depth, std::int32_t calls
#define RECK2_STATE frame, s, active, first, queued, late, opened, depth, calls
using Mask = std::uint64_t;
#else
// 32-bit x86 has four registers for them. C++ has no name for the convention that uses all four, LLVM's ghccc: make.py puts
// it in the place of this one, which passes the same arguments otherwise. A mask is 32 bits here, and a graph that needs
// more has stencils of its own (stencil_large.hpp). The other variables stay in the block, where printed code saves them, and
// the frame lies on the stack, behind the return address, where the way in or a graph's call has put it.
#define RECK2_CONVENTION fastcall
#define RECK2_BIT_MODEL
#define RECK2_STATE_PARAMETERS const std::byte *s, std::uint32_t active, std::uint32_t first, std::uint32_t queued
#define RECK2_STATE s, active, first, queued
using Mask = std::uint32_t;
#define RECK2_FRAME static_cast<const reck2::lean::native::Frame* const*>(_AddressOfReturnAddress())[1]
#endif

using Stencil = __attribute__((RECK2_CONVENTION)) bool (*)(RECK2_STATE_PARAMETERS);

#if defined(__APPLE__)
#pragma GCC visibility push(hidden)  // else their addresses are read from a table
#endif
extern "C" {
__attribute__((RECK2_CONVENTION)) bool reck2_next(RECK2_STATE_PARAMETERS);   // Operation::next
__attribute__((RECK2_CONVENTION)) bool reck2_other(RECK2_STATE_PARAMETERS);  // Operation::other
extern const char reck2_graph[], reck2_queue[], reck2_procedure[];           // Operation::graph and its places
extern const char reck2_children[], reck2_priorities[];                      // the addresses of its two lists
// The operation's own values, and the same as bits, which take a whole register in the code.
#define RECK2_HOLES(X)                                                                                                    \
    X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15) X(16) X(17) X(18) X(19) X(20)    \
    X(21) X(22) X(23) X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31) X(32) X(33) X(34) X(35) X(36) X(37) X(38) X(39) X(40) \
    X(41) X(42) X(43) X(44) X(45) X(46) X(47) X(48) X(49) X(50) X(51) X(52) X(53) X(54) X(55) X(56) X(57) X(58) X(59)
#define RECK2_HOLE(n)               \
    extern const char reck2_v##n[]; \
    extern const char reck2_b##n[] RECK2_BIT_MODEL;
RECK2_HOLES(RECK2_HOLE)
#undef RECK2_HOLE
}
#if defined(__APPLE__)
#pragma GCC visibility pop
#endif

namespace reck2::lean::native {
#define RECK2_HOLE(n)                  \
    inline constexpr Hole V##n{reck2_v##n}; \
    inline constexpr BitHole B##n{reck2_b##n};
RECK2_HOLES(RECK2_HOLE)
#undef RECK2_HOLE
inline constexpr Hole GraphAt{reck2_graph}, QueueAt{reck2_queue}, Procedure{reck2_procedure};
}  // namespace reck2::lean::native
using namespace reck2::lean::native;

#define RECK2_STENCIL(name) extern "C" __attribute__((RECK2_CONVENTION)) bool stencil_##name(RECK2_STATE_PARAMETERS)
#define RECK2_STENCIL_PLACES                                                                                   \
    [[maybe_unused]] Header& h = at<Header>(f.scratch, HeaderAt);                                              \
    [[maybe_unused]] const Graph& g = at<Graph>(s, GraphAt);                                                   \
    [[maybe_unused]] Queue& q = at<Queue>(f.scratch, QueueAt);                                                 \
    [[maybe_unused]] const std::int32_t (&priority)[64] = *reinterpret_cast<const std::int32_t (*)[64]>(reck2_priorities); \
    [[maybe_unused]] bool again = false;
#define RECK2_GO(where) [[clang::musttail]] return (where)(RECK2_STATE)
#if defined(__x86_64__) || defined(__aarch64__)
#define RECK2_STENCIL_BEGIN                   \
    [[maybe_unused]] const Frame& f = *frame; \
    RECK2_STENCIL_PLACES
#define RECK2_CHILD_BEGIN RECK2_STENCIL_BEGIN  // of a stencil that runs a child
#define RECK2_CHILD_OPENED                     // behind a child that hands over what it opened
#define RECK2_BEGUN                            // behind BeginText
// A child graph's own code; it begins with nothing but the frame and the script's block.
#define RECK2_STENCIL_GRAPH                                                              \
    RECK2_INLINE bool run(const Frame& f) {                                              \
        std::uint64_t any;                                                               \
        any = __builtin_nondeterministic_value(any);                                     \
        std::uint32_t some;                                                              \
        some = __builtin_nondeterministic_value(some);                                   \
        return reck2_other(&f, f.s, any, any, any, any, any, some, static_cast<std::int32_t>(some)); \
    }
#else
#define RECK2_STENCIL_BEGIN RECK2_IN_BLOCK [[maybe_unused]] std::uint64_t& opened = h.opened;
#define RECK2_CHILD_BEGIN RECK2_IN_BLOCK std::uint64_t opened;  // h.opened is the site's until it is asked whether to leave
#define RECK2_CHILD_OPENED h.opened = opened;
#define RECK2_BEGUN q.late = late, q.depth = depth, q.calls = calls - 1;
// Queue::calls counts the children before the one that runs, so it is one behind `calls` between two of them.
#define RECK2_IN_BLOCK                                 \
    [[maybe_unused]] const Frame& f = *RECK2_FRAME;    \
    RECK2_STENCIL_PLACES                               \
    [[maybe_unused]] std::uint64_t& late = q.late;     \
    [[maybe_unused]] std::uint32_t& depth = q.depth;   \
    [[maybe_unused]] std::int32_t calls = q.calls + 1;
// The frame goes on the stack for it, and the stack stays a multiple of 16 bytes at a call.
#define RECK2_STENCIL_GRAPH                                                                                          \
    RECK2_INLINE bool run(const Frame& f) {                                                                          \
        std::uintptr_t frame = reinterpret_cast<std::uintptr_t>(&f);                                                 \
        const std::byte* s = f.s;                                                                                          \
        __asm__ volatile("subl $12, %%esp\n\tpushl %%eax\n\tcalll reck2_other\n\taddl $16, %%esp"                    \
                         : "+a"(frame), "+b"(s)::"ecx", "edx", "esi", "edi", "ebp", "xmm0", "xmm1", "xmm2", "xmm3", \
                           "xmm4", "xmm5", "xmm6", "xmm7", "memory", "cc");                                          \
        return static_cast<std::uint8_t>(frame) != 0;                                                                \
    }

namespace reck2::lean::native {
// The steps' functions for masks of 32 bits. The upper halves in the block are 0, and stay so.
RECK2_INLINE void low(std::uint64_t& mask, std::uint32_t value) { reinterpret_cast<std::uint32_t&>(mask) = value; }
RECK2_INLINE void save(const Graph& g, Queue& q, std::uint32_t active, std::uint32_t first, std::uint32_t queued, std::uint32_t&,
                       std::uint64_t&, std::int32_t calls) {
    put(g.active, active);
    low(q.first, first);
    low(q.queued, queued);
    q.calls = calls;
}
inline void queue_all(Queue& q, std::uint32_t& first, std::uint32_t& queued, std::uint32_t& depth) {
    std::uint64_t all = first, in = 0;
    queue_all(q, all, in, depth);
    first = 0;
    queued = static_cast<std::uint32_t>(in);
}
}  // namespace reck2::lean::native
#endif
// Runs once, before any stencil: the table of the engine's functions, and those that the sources of sites fill.
#define RECK2_STENCIL_START                                           \
    static void fill();                                               \
    extern "C" void reck2_start(const void* table) {                  \
        reck2::blocks::engine = *static_cast<const reck2::blocks::EngineTable*>(table); \
        fill();                                                       \
    }                                                                 \
    static void fill()
