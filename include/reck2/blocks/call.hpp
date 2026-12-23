#pragma once

// What runs a kernel for an instruction (docs/spec/block-table.md section 5):
// the instance's side of lean::KernelCall.

#include <span>
#include <vector>

#include "reck2/blocks/view.hpp"
#include "reck2/lean/block_table.hpp"
#include "reck2/lean/kernel_call.hpp"

namespace reck2::blocks {

// The row whose kernel this is; null: the table names none.
const lean::BlockRow* row_of(const Kernel& kernel);

// What an instance links a block's number to. The block's address table hangs
// on the block (CKBehavior::SetBlockLink).
struct Site {
    view::CKBehavior* block = nullptr;
    view::BlockFunction kernel = nullptr;
};

// The site of `block` for a call of row `row`. Without a kernel when the
// function installed in the block is not the row's: the block must be called
// through CK.
Site make_site(CKBehavior* block, std::uint32_t row, const std::vector<Kernel>& kernels);

// CKBehavior::Execute of the block, its kernel in the place of its function.
// Returns the function's result; the register gets whether it asks to be run
// again.
int run(const lean::KernelCall& call, std::span<const Site> sites, std::span<bool> registers);

}  // namespace reck2::blocks
