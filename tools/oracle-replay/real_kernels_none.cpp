// RealKernels in a build without the handle layer: a plain VM, no real kernel.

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

}  // namespace reck2::oracle
