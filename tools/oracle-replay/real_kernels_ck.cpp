// RealKernels in a build with the handle layer: the VM of a CKContext made by
// CKCreateContext, and one kernel per RealBlocks row whose declaration and
// prototype build (reck2::ck::declare): the prototype's function through
// Context::kernel.

#include "real_kernels.hpp"

#include <optional>
#include <utility>

#include "reck2/ck/blocks.hpp"
#include "reck2/ck/context.hpp"

namespace reck2::oracle {

struct RealKernels::Impl {
    CKContext* context = nullptr;
    std::vector<ck::Declared> declared;
    std::vector<RealKernel> kernels;

    ~Impl() {
        kernels.clear();  // they refer to the context
        CKCloseContext(context);
    }
};

RealKernels::RealKernels() : impl_(std::make_unique<Impl>()) {
    CKCreateContext(&impl_->context, nullptr, 0, 0);
    ck::Context& context = ck::context_of(*impl_->context);
    for (const ck::RealBlock& row : ck::real_blocks()) {
        std::optional<ck::Declared> d = ck::declare(row);
        if (!d || !d->prototype->GetFunction())
            continue;  // no kernel: its calls count as not listed, and the CTest real run fails
        const CKGUID g = d->declaration->GetGuid();
        impl_->kernels.push_back({program::Guid{g.d1, g.d2}, d->declaration->GetVersion(), d->prototype->GetName(),
                                  context.kernel(d->prototype->GetFunction())});
        impl_->declared.push_back(std::move(*d));
    }
}

RealKernels::~RealKernels() = default;

vm::Vm& RealKernels::vm() {
    return ck::context_of(*impl_->context).vm();
}

const std::vector<RealKernel>& RealKernels::kernels() const {
    return impl_->kernels;
}

}  // namespace reck2::oracle
