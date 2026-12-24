// RealKernels in a build with the CK layer: the VM of a CKContext made by
// CKCreateContext, and one row per prototype the context built from the
// RealBlocks rows (Context::prototypes), with the row's rule; a block's
// function goes through Context::function_of and Context::kernel.

#include "real_kernels.hpp"

#include <type_traits>
#include <utility>

#include "reck2/blocks/kernels.hpp"
#include "reck2/ck/blocks.hpp"
#include "reck2/ck/context.hpp"

void reck2_all_kernels(std::vector<reck2::blocks::Kernel>& out);

namespace reck2::oracle {

struct RealKernels::Impl {
    CKContext* context = nullptr;
    std::vector<RealKernel> kernels;
    std::vector<const ck::Declared*> rows;  // per kernel
    std::unique_ptr<blocks::Kernels> by_kernel;
    BlockKernels counts;

    int run(CKBEHAVIORFCT function, const CKBehaviorContext& c);

    ~Impl() {
        kernels.clear();  // they refer to the context
        by_kernel.reset();
        CKCloseContext(context);
    }
};

// A test looks for stale tables now and then: that reads the wiring of all blocks.
constexpr std::uint64_t LookEvery = 4096;

int RealKernels::Impl::run(CKBEHAVIORFCT function, const CKBehaviorContext& c) {
    CKBehavior* const block = c.Behavior;
    ck::Context& ours = ck::context_of(*context);
    const program::BehaviorId id = ours.vm().module.as_behavior(*ours.entry_of(*block));
    const std::uint32_t active = ours.vm().store.nodes().node(id)->flags & program::behavior_flags::Active;
    lean::KernelResult result;
    if (!by_kernel->run(by_kernel->link(block), result)) {
        ++counts.ordinary;
        return function(c);
    }
    // As the function leaves them: the outputs in their words, and ACTIVE, which ends with the Execute around it.
    blocks::Kernels::leave_open(block, result.opened);
    if (own::NodeRecord* const record = ours.vm().store.nodes().node(id))
        record->flags |= active;
    if (++counts.runs % LookEvery == 0)
        counts.stale += by_kernel->stale().size();
    return result.again ? CKBR_ACTIVATENEXTFRAME : CKBR_OK;
}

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
    interp::KernelFn run = context.kernel(f);
    if (impl_->by_kernel)
        run = context.kernel([impl = impl_.get(), f](const CKBehaviorContext& c) { return impl->run(f, c); });
    return {std::move(run), named ? named->name : "", named ? named->ready : nullptr};
}

void RealKernels::use_block_kernels() {
    std::vector<blocks::Kernel> all;
    reck2_all_kernels(all);
    vm::Vm& v = vm();
    impl_->by_kernel = std::make_unique<blocks::Kernels>(v.module, v.store.nodes(), all);
}

BlockKernels RealKernels::block_kernels() {
    if (impl_->by_kernel) {
        impl_->counts.filled = impl_->by_kernel->counts().filled;
        impl_->counts.taken = impl_->by_kernel->counts().taken;
        impl_->counts.stale += impl_->by_kernel->stale().size();
    }
    return impl_->counts;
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
