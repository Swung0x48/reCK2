#pragma once

// The few steps of a graph that printed code does not spell out.

#include <bit>
#include <cstdint>

#include "reck2/lean/native.hpp"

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

template <typename T>
RECK2_INLINE T& at(std::byte* s, std::uint32_t offset) {
    return *reinterpret_cast<T*>(s + offset);
}
// Where a value is (Place, print_cpp.hpp), as printed constants say it.
using State = std::byte*;     // Frame::s
using Refs = void* const*;    // Frame::ref
using InBlock = std::uint32_t;    // an offset of the script's block
using ByAddress = std::uint32_t;  // a number in Frame::ref
// The size a site gives for an input that has no source, and so no value; 0 is that of one only CK can answer for.
inline constexpr int NoSource = -1;
RECK2_INLINE bool take(std::uint32_t& port) {
    if (port == 0)
        return false;
    port = 0;
    return true;
}
// What the code holds in registers goes into the block before a child runs.
RECK2_INLINE void save(Graph& g, Queue& q, std::uint64_t active, std::uint64_t first, std::uint64_t queued, std::uint32_t depth,
                       std::uint64_t late) {
    g.active = active;
    q.first = first;
    q.queued = queued;
    q.depth = depth;
    q.late = late;
}
// A link with a longer delay fires.
RECK2_INLINE void wait(Graph& g, std::int16_t& count, std::uint64_t bit, int turns) {
    if (count == 0)
        count = static_cast<std::int16_t>(turns);
    g.delayed |= bit;
}
// One turn of a waiting link; whether it is over.
RECK2_INLINE bool turn(Graph& g, std::int16_t& count, std::uint64_t bit) {
    if ((g.delayed & bit) == 0 || --count > 0)
        return false;
    count = 0;
    g.delayed &= ~bit;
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
