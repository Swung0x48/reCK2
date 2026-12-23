#pragma once

// The instruction that runs a block's kernel (docs/spec/block-table.md
// section 5):
//
//   kcall r,a,b   run the kernel of block a, which has row b of the block
//                 table; r = what it did (KernelResult)
//
// The outputs the block opened are handed over in r and their ports in CK's
// objects stay closed, as they are once a caller has taken an open one: nothing
// is left to look at, if the block has a row with a kernel and no output was
// open before.
//
// A body (body.hpp) does the same in its `next`, for the children it marks as
// called by their kernel, and tests r in its `opened`; its host runs the kernel
// that hangs on the block at that moment. KernelCall is the instruction by
// itself, as tools/block-check runs it.

#include <cstdint>

namespace reck2::lean {

struct KernelCall {
    std::uint32_t r = 0;
    std::uint32_t a = 0;
    std::uint32_t b = 0;

    bool operator==(const KernelCall&) const = default;
};

// A register of the caller's.
struct KernelResult {
    std::uint64_t opened = 0;  // the outputs the call opened, output 0 the lowest bit
    bool again = false;        // the block asks to be run again
};
inline constexpr int KernelOutputs = 64;  // a block with more is called through CK

}  // namespace reck2::lean
