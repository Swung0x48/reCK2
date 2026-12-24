// RealKernels in a build without the CK layer: a plain VM, no real kernel,
// no handle.

#include "real_kernels.hpp"

namespace reck2::oracle {

struct RealKernels::Impl {
    vm::Vm vm;
    std::vector<RealKernel> kernels;
};

RealKernels::RealKernels() : impl_(std::make_unique<Impl>()) {}

RealKernels::~RealKernels() = default;

vm::Vm& RealKernels::vm() {
    return impl_->vm;
}

const std::vector<RealKernel>& RealKernels::kernels() const {
    return impl_->kernels;
}

RealFunction RealKernels::function(std::size_t, program::Kernel) {
    return {};
}

void RealKernels::use_block_kernels() {}

BlockKernels RealKernels::block_kernels() {
    return {};
}

bool RealKernels::load(program::BehaviorId, program::Guid) {
    return false;
}

void RealKernels::reload(program::BehaviorId) {}

void RealKernels::set_last_frame_messages(std::uint32_t, std::span<const std::int32_t>) {}

std::optional<std::uint32_t> RealKernels::callback_mask(program::PrototypeId) const {
    return std::nullopt;
}

RealOperation RealKernels::operation(std::uint32_t) const {
    return {};
}

void RealKernels::sync() {}

FieldCheck RealKernels::check_fields() {
    return {};
}

FieldCheck RealKernels::check_fields(std::span<const program::Ref>) {
    return {};
}

}  // namespace reck2::oracle
