#include "reck2/blocks/call.hpp"

#include <string_view>
#include <utility>

namespace reck2::blocks {

namespace {

// Through CK: the block may have no link any more.
void open_ports(CKBehavior* block, std::uint64_t opened) {
    for (int i = 0; i < lean::KernelOutputs; ++i)
        if (opened >> i & 1)
            block->CKBehavior::ActivateOutput(i);
}

}  // namespace

const lean::BlockRow* row_of(const Kernel& kernel) {
    const lean::BlockRow* row = lean::block_row({kernel.guid.d1, kernel.guid.d2}, kernel.version);
    return row && row->kernel && std::string_view(row->kernel) == kernel.source && lean::holds_for(*row, kernel.name)
               ? row
               : nullptr;
}

Site make_site(CKBehavior* block, std::uint32_t row, const std::vector<Kernel>& kernels) {
    const Kernel* k = kernel_of(kernels, block);
    const bool same = k && row_of(*k) == &lean::block_table()[row] && block->GetOutputCount() <= lean::KernelOutputs;
    return {static_cast<view::CKBehavior*>(block), same ? k->function : nullptr};
}

int run(const lean::KernelCall& call, std::span<const Site> sites, std::span<lean::KernelResult> registers) {
    const Site& site = sites[call.a];
    return site.block->Run(site.kernel, registers[call.r]);
}

void repay(const Site& site, int calls) {
    site.block->Repay(calls);
}

void leave_open(const Site& site, std::uint64_t opened) {
    open_ports(site.block, opened);
}

void unlink(CKBehavior* block) {
    const CKBlockLink* const link = block->GetBlockLink();
    block->SetBlockLink(nullptr);
    if (link && link->opened)
        open_ports(block, std::exchange(*link->opened, 0));
}

}  // namespace reck2::blocks
