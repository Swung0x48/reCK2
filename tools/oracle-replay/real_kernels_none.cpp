// RealKernels in a build without the CK layer: a plain VM, no real kernel,
// no handle.

#include "real_kernels.hpp"

namespace reck2::oracle {

namespace {

// The VM's own manager.
class VmFrames final : public FrameLoop {
public:
    explicit VmFrames(vm::Vm& vm) : vm_(vm), manager_(vm.manager) {}

    void set_objects(const Objects& ids) override { manager_.set_objects(ids); }
    Objects objects() const override { return manager_.objects(); }
    bool known(std::uint32_t id) const override { return manager_.known(id); }
    void set_priority(std::uint32_t id, std::int32_t priority) override { manager_.set_priority(id, priority); }
    std::int32_t priority(std::uint32_t id) const override { return manager_.priority(id); }
    void set_scripts(std::uint32_t id, const Scripts& scripts) override { manager_.set_scripts(id, scripts); }
    Scripts scripts(std::uint32_t id) const override { return manager_.scripts(id); }

    void add_object_next_frame(std::uint32_t id) override { manager_.add_object_next_frame(id); }
    void remove_object_next_frame(std::uint32_t id) override { manager_.remove_object_next_frame(id); }
    NextFrame next_frame() const override { return manager_.next_frame(); }

    void activate(program::BehaviorId b, bool active, bool reset) override { vm_.interp.activate(b, active, reset); }
    void request(program::BehaviorId script, bool active, bool reset) override {
        vm_.interp.request_activation(script, active, reset);
    }

    void begin_frame() override { manager_.begin_frame(); }
    void execute(float delta, Follower& follower) override {
        follower.activated(manager_.begin_pass(delta));
        while (const std::optional<program::BehaviorId> script = manager_.next_script())
            follower.run(*script);
    }

private:
    vm::Vm& vm_;
    interp::BehaviorManager& manager_;
};

}  // namespace

struct RealKernels::Impl {
    vm::Vm vm;
    VmFrames frames{vm};
    std::vector<RealKernel> kernels;
};

RealKernels::RealKernels() : impl_(std::make_unique<Impl>()) {}

RealKernels::~RealKernels() = default;

vm::Vm& RealKernels::vm() {
    return impl_->vm;
}

FrameLoop& RealKernels::frames() {
    return impl_->frames;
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
