// RealKernels in a build with the CK layer: the VM of a CKContext made by
// CKCreateContext, and one row per prototype the context built from the
// RealBlocks rows (Context::prototypes), with the row's rule; a block's
// function goes through Context::function_of and Context::kernel.

#include "real_kernels.hpp"

#include <type_traits>
#include <utility>

#include "reck2/ck/blocks.hpp"
#include "reck2/ck/context.hpp"

namespace reck2::oracle {

struct RealKernels::Impl {
    CKContext* context = nullptr;
    std::vector<RealKernel> kernels;
    std::vector<const ck::Declared*> rows;  // per kernel

    ~Impl() {
        kernels.clear();  // they refer to the context
        CKCloseContext(context);
    }
};

static_assert(NeedsFrameTime == ck::needs::FrameTime && NeedsLastFrameMessages == ck::needs::LastFrameMessages);

RealKernels::RealKernels() : impl_(std::make_unique<Impl>()) {
    CKCreateContext(&impl_->context, nullptr, 0, 0);
    ck::Context& context = ck::context_of(*impl_->context);
    for (const ck::Declared& d : context.prototypes()) {
        if (!d.prototype->GetFunction())
            continue;  // no kernel: its calls count as not listed, and the CTest real run fails
        const CKGUID g = d.declaration->GetGuid();
        const char* name = d.prototype->GetName();
        impl_->kernels.push_back({program::Guid{g.d1, g.d2}, d.declaration->GetVersion(), name ? name : "",
                                  d.block->ready, d.block->needs, d.block->own_state,
                                  d.block->state_from_load});
        impl_->rows.push_back(&d);
    }
}

RealKernels::~RealKernels() = default;

vm::Vm& RealKernels::vm() {
    return ck::context_of(*impl_->context).vm();
}

const std::vector<RealKernel>& RealKernels::kernels() const {
    return impl_->kernels;
}

RealFunction RealKernels::function(std::size_t row, program::Kernel k) {
    ck::Context& context = ck::context_of(*impl_->context);
    const CKBEHAVIORFCT f = context.function_of(k);
    const ck::Declared& d = *impl_->rows[row];
    if (!ck::runs(*d.block, *d.prototype, f))
        return {};
    const ck::NamedFunction* named = ck::named_function(*d.block, f);
    return {context.kernel(f), named ? named->name : "", named ? named->ready : nullptr};
}

bool RealKernels::load(program::BehaviorId block, program::Guid guid) {
    ck::Context& context = ck::context_of(*impl_->context);
    CKBehavior* b = context.behavior(block);
    if (!b || b->InitFctPtrFromGuid(CKGUID(guid.d1, guid.d2)) != CK_OK)
        return false;
    b->CallCallbackFunction(CKM_BEHAVIORLOAD);
    return true;
}

void RealKernels::reload(program::BehaviorId block) {
    if (CKBehavior* b = ck::context_of(*impl_->context).behavior(block))
        b->CallCallbackFunction(CKM_BEHAVIORLOAD);
}

void RealKernels::set_last_frame_messages(std::uint32_t owner, std::span<const std::int32_t> types) {
    static_assert(std::is_same_v<CKMessageType, std::int32_t>);
    ck::context_of(*impl_->context).set_last_frame_messages(owner, types);
}

std::optional<std::uint32_t> RealKernels::callback_mask(program::PrototypeId import) const {
    const std::optional<CKDWORD> mask =
        ck::Context::callback_mask(ck::context_of(*impl_->context).vm().module.prototype(import));
    return mask ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(*mask)) : std::nullopt;
}

RealOperation RealKernels::operation(std::uint32_t number) const {
    const ck::RealOperation* listed = ck::real_operation(ck::context_of(*impl_->context).operation_of(number));
    return {listed ? listed->name : "", listed ? listed->ready : nullptr};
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
