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
// on the block (CKBehavior::SetBlockLink), and is there whenever it is run.
struct Site {
    view::CKBehavior* block = nullptr;
    view::BlockFunction kernel = nullptr;
};

// The site of `block` for a call of row `row`. Without a kernel when the row
// does not hold for the function installed in the block, or the block has more
// outputs than the result has bits: it must be called through CK.
Site make_site(CKBehavior* block, std::uint32_t row, const std::vector<Kernel>& kernels);

// The instruction. Returns the function's result. CK's objects then hold what
// CKBehavior::Execute leaves, but for the opened outputs, which are in the
// register, and what repay() writes.
int run(const lean::KernelCall& call, std::span<const Site> sites, std::span<lean::KernelResult> registers);

// The bookkeeping that `calls` runs of a block owe CK: once a frame, in the
// order the blocks were first run, before anybody reads it.
void repay(const Site& site, int calls);

// Opens the outputs in CK's objects, for a caller that stops between a call
// and what follows from it.
void leave_open(const Site& site, std::uint64_t opened);

// Takes the link away from a block. This way and not by SetBlockLink when the
// block may be running: what it has opened so far goes into CK's ports, where
// it looks from then on.
void unlink(CKBehavior* block);

}  // namespace reck2::blocks
