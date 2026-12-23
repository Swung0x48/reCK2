#pragma once

// The instruction that runs a block's kernel (docs/spec/block-table.md
// section 5):
//
//   kcall r,a,b   run the kernel of block a, which has row b of the block
//                 table; r = the block asks to be run again
//
// It stands where a callb of a stood and does all of what that did. Like every
// instruction it holds numbers only: `a` is the Source's number of the block,
// which each instance links to its own block and that block's address table,
// and the operands are the places of that table, which the kernel names itself
// (input 0, output 1...). The compiler does not make it yet.

#include <cstdint>

namespace reck2::lean {

struct KernelCall {
    std::uint32_t r = 0;
    std::uint32_t a = 0;
    std::uint32_t b = 0;

    bool operator==(const KernelCall&) const = default;
};

}  // namespace reck2::lean
