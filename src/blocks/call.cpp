#include "reck2/blocks/call.hpp"

#include <string_view>

namespace reck2::blocks {

const lean::BlockRow* row_of(const Kernel& kernel) {
    const lean::BlockRow* row = lean::block_row({kernel.guid.d1, kernel.guid.d2}, kernel.version);
    return row && row->kernel && std::string_view(row->kernel) == kernel.source ? row : nullptr;
}

Site make_site(CKBehavior* block, std::uint32_t row, const std::vector<Kernel>& kernels) {
    const Kernel* k = kernel_of(kernels, block);
    const bool same = k && row_of(*k) == &lean::block_table()[row];
    return {static_cast<view::CKBehavior*>(block), same ? k->function : nullptr};
}

int run(const lean::KernelCall& call, std::span<const Site> sites, std::span<bool> registers) {
    const Site& site = sites[call.a];
    const int result = site.block->Run(site.kernel);
    registers[call.r] = (result & CKBR_ACTIVATENEXTFRAME) != 0;
    return result;
}

}  // namespace reck2::blocks
