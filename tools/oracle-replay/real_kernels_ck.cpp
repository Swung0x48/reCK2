// RealKernels in a build with the handle layer: the VM of a CKContext made by
// CKCreateContext, and one kernel per prototype the context built from the
// RealBlocks rows (Context::prototypes): the prototype's function through
// Context::kernel, with the row's rule.

#include "real_kernels.hpp"

#include <utility>

#include "reck2/ck/blocks.hpp"
#include "reck2/ck/context.hpp"

namespace reck2::oracle {

struct RealKernels::Impl {
    CKContext* context = nullptr;
    std::vector<RealKernel> kernels;

    ~Impl() {
        kernels.clear();  // they refer to the context
        CKCloseContext(context);
    }
};

RealKernels::RealKernels() : impl_(std::make_unique<Impl>()) {
    CKCreateContext(&impl_->context, nullptr, 0, 0);
    ck::Context& context = ck::context_of(*impl_->context);
    for (const ck::Declared& d : context.prototypes()) {
        if (!d.prototype->GetFunction())
            continue;  // no kernel: its calls count as not listed, and the CTest real run fails
        const CKGUID g = d.declaration->GetGuid();
        const char* name = d.prototype->GetName();
        RealKernel k{program::Guid{g.d1, g.d2}, d.declaration->GetVersion(), name ? name : "",
                     context.kernel(d.prototype->GetFunction()), d.block->ready};
        impl_->kernels.push_back(std::move(k));
    }
}

RealKernels::~RealKernels() = default;

vm::Vm& RealKernels::vm() {
    return ck::context_of(*impl_->context).vm();
}

const std::vector<RealKernel>& RealKernels::kernels() const {
    return impl_->kernels;
}

void RealKernels::sync() {
    ck::context_of(*impl_->context).sync();
}

FieldCheck RealKernels::check_fields() {
    const ck::Context::FieldCheck c = ck::context_of(*impl_->context).check_fields();
    return {c.checked, c.differing, c.first};
}

FieldCheck RealKernels::check_fields(std::span<const program::Ref> entries) {
    const ck::Context::FieldCheck c = ck::context_of(*impl_->context).check_fields(entries);
    return {c.checked, c.differing, c.first};
}

}  // namespace reck2::oracle
