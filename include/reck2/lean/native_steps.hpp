#pragma once

// The few steps of a graph that printed code does not spell out.

#include <bit>
#include <cstdint>

#include "reck2/lean/native.hpp"
#include "reck2/state/mark.hpp"

#if defined(_MSC_VER)
#define RECK2_INLINE __forceinline
#define RECK2_NOWHERE __assume(0)
#else
#define RECK2_INLINE inline __attribute__((always_inline))
#define RECK2_NOWHERE __builtin_unreachable()
#endif
// A build that counts defines it as frame.host->visited(behavior).
#ifndef RECK2_VISITED
#define RECK2_VISITED(frame, behavior) ((void)0)
#endif

namespace reck2::lean::native {

#if !defined(RECK2_STENCILS)
using Offset = std::uint32_t;
// Where a value is (Place, print_cpp.hpp), as printed constants say it.
using State = const std::byte*;       // Frame::s
using Refs = const void* const*;      // Frame::ref
using InBlock = std::uint32_t;    // an offset of the script's block
using ByAddress = std::uint32_t;  // a number in Frame::ref
#else
// The same where a constant is a hole in a stencil (blocks/stencil.hpp): the address of something that is nowhere, which the
// compiler leaves to be filled in.
using Offset = std::uintptr_t;
struct Hole {
    const char* address;
    RECK2_INLINE operator std::uintptr_t() const { return reinterpret_cast<std::uintptr_t>(address); }
};
struct BitHole {
    const char* address;
    RECK2_INLINE operator std::uintptr_t() const { return reinterpret_cast<std::uintptr_t>(address); }
};
using State = const std::byte*;
using InBlock = Hole;
struct ByAddress {  // how far it lies in Frame::ref, in bytes
    const char* address;
    constexpr ByAddress(Hole hole) : address(hole.address) {}
};
struct Refs {
    const void* const* first;
    RECK2_INLINE Refs(const void* const* refs) : first(refs) {}
    RECK2_INLINE const void* operator[](ByAddress n) const {
        return *reinterpret_cast<const void* const*>(reinterpret_cast<const char*>(first) + reinterpret_cast<std::uintptr_t>(n.address));
    }
};
#endif
// The size a site gives for an input that has no source, and so no value; 0 is that of one only CK can answer for.
inline constexpr int NoSource = -1;

// What lies at an offset of the script's block, to read, or of the scratch memory.
template <typename T>
RECK2_INLINE const T& at(const std::byte* s, Offset offset) {
    return *reinterpret_cast<const T*>(s + offset);
}
template <typename T>
RECK2_INLINE T& at(std::byte* scratch, Offset offset) {
    return *reinterpret_cast<T*>(scratch + offset);
}
// The same of the script's own records, to write. Only the script's code asks for it: they are marked as a whole before it
// runs (PrintedScript::run). Everybody else has them as const, and the steps below do not take that.
template <typename T>
RECK2_INLINE T& own_state(const std::byte* s, Offset offset) {
    return const_cast<T&>(at<T>(s, offset));
}
using state::write;
RECK2_INLINE bool take(std::uint32_t& port) {
    if (port == 0)
        return false;
    port = 0;
    return true;
}
// What the code holds in registers goes into the block before a child runs.
RECK2_INLINE void save(Graph& g, Queue& q, std::uint64_t active, std::uint64_t first, std::uint64_t queued, std::uint32_t depth,
                       std::uint64_t late, std::int32_t calls) {
    g.active = active;
    q.first = first;
    q.queued = queued;
    q.depth = depth;
    q.late = late;
    q.calls = calls;
}
// Too many children ran, `child` does not: back on the stack with it.
inline bool never_ends(const Frame& f, Queue& q, std::uint32_t graph, std::uint8_t child) {
    q.child[q.depth++] = child;
    q.queued |= std::uint64_t{1} << child;
    return f.host->never_ends(graph);
}
// A link with a delay fires: one that counts down already goes on.
RECK2_INLINE void wait(Countdown& link, int turns) {
    if (link.left == 0)
        link.left = static_cast<std::int16_t>(turns);
    link.waiting = 1;
}
// Whether a link with a delay of 1 that fired is over in the same Execute. Not one that counts down already, by whatever
// somebody wrote into it: that waits like one with a longer delay.
RECK2_INLINE bool due(Countdown& link, int turns) {
    if (link.left > 1 || link.waiting != 0) {
        wait(link, turns);
        return false;
    }
    link.left = 0;
    return true;
}
// One turn of a link; whether its wait is over. waits: set if it goes on.
RECK2_INLINE bool turn(Countdown& link, std::uint32_t& waits) {
    if (link.waiting == 0)
        return false;
    if (--link.left > 0) {
        waits = 1;
        return false;
    }
    link = {0, 0};
    return true;
}
// The stack of a graph whose children have different priorities: sorted, the next one last.
template <std::size_t N>
void queue_one(Queue& q, std::uint32_t& depth, const std::int32_t (&priority)[N], std::uint8_t child) {
    std::uint32_t at = depth++;
    for (; at > 0 && priority[child] < priority[q.child[at - 1]]; --at)
        q.child[at] = q.child[at - 1];
    q.child[at] = child;
}
inline void queue_all(Queue& q, std::uint64_t& first, std::uint64_t& queued, std::uint32_t& depth) {
    queued = first;
    for (; first != 0; first &= ~(std::uint64_t{1} << q.child[depth - 1]))
        q.child[depth++] = static_cast<std::uint8_t>(63 - std::countl_zero(first));
}

}  // namespace reck2::lean::native
