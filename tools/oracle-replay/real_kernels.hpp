#pragma once

// The VM a replay runs in and the real kernels of this build
// (docs/impl/n1-handles.md H4 to H7). A build with the CK layer (RECK2_CK)
// keeps the VM inside a reck2::ck::Context, so that the handles and the
// replay see one module, one store and one object table, and gives every
// RealBlocks row its block's unchanged functions as kernels, and runs the
// load path of CK's file loading on a block (real_kernels_ck.cpp). A build without it keeps a plain VM, registers no
// parameter type and has no real kernel (real_kernels_none.cpp). No CK header
// is included here: the replay's own units do not see them.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "frame_loop.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/vm/vm.hpp"

namespace reck2::oracle {

// One RealBlocks row: a prototype this build compiles.
struct RealKernel {
    program::Guid guid;
    std::uint32_t version = 0;  // its declaration's
    std::string name;           // the prototype's
    // The block's own rule (reck2::ck::RealBlock::ready); nullptr: none.
    bool (*ready)(vm::Vm&, program::BehaviorId) = nullptr;
    // What else it reads (reck2::ck::RealBlock::needs; NeedsFrameTime ...).
    std::uint32_t needs = 0;
    // It keeps state the trace records only the length of (RealBlock::own_state).
    bool own_state = false;
    // Its load callback rebuilds that state (RealBlock::state_from_load).
    bool state_from_load = false;
};

// RealKernel::needs, as reck2::ck::needs (no CK header is included here).
inline constexpr std::uint32_t NeedsFrameTime = 1u << 0;
inline constexpr std::uint32_t NeedsLastFrameMessages = 1u << 1;

// The CK function a block's program::Kernel names, as a kernel, and the name
// and rule the block's row gives it (empty and nullptr when the row names
// none; reck2::ck::NamedFunction). An empty fn: no function its row runs
// (reck2::ck::runs; a host function of the trace, fn=host, never is).
struct RealFunction {
    interp::KernelFn fn;
    std::string name;
    bool (*ready)(vm::Vm&, program::BehaviorId) = nullptr;
};

// A function of the VM's operation registry as this build knows it: the
// name and rule RealOperations gives it when it may run
// (reck2::ck::RealOperation; an empty name: it may not).
struct RealOperation {
    std::string name;
    bool (*ready)(vm::Vm&, program::ParamId res, program::ParamInId p1, program::ParamInId p2) = nullptr;
};

// The handles against their entries (reck2::ck::Context::check_fields).
struct FieldCheck {
    std::uint64_t checked = 0;
    std::uint64_t differing = 0;
    std::string first;
};

// What the kernels did (reck2::blocks::Kernels), if they were used.
struct BlockKernels {
    std::uint64_t runs = 0;      // calls run by a kernel
    std::uint64_t ordinary = 0;  // calls of a block that has a kernel, but not as it was wired
    std::uint64_t filled = 0;    // address tables made
    std::uint64_t taken = 0;     // of these, taken away
    std::uint64_t stale = 0;     // found in use and unlike one made anew
};

class RealKernels {
public:
    RealKernels();
    ~RealKernels();
    RealKernels(const RealKernels&) = delete;
    RealKernels& operator=(const RealKernels&) = delete;

    vm::Vm& vm();
    // The behaviour manager that drives the frames of a trace.
    FrameLoop& frames();
    const std::vector<RealKernel>& kernels() const;

    // The function `k` names, for a block of row `row` (reck2::ck::Context::
    // function_of, through Context::kernel).
    RealFunction function(std::size_t row, program::Kernel k);
    // From now on that function runs as its kernel, if the block has one; the outputs it opens are opened at once.
    // Nothing without the CK layer.
    void use_block_kernels();
    BlockKernels block_kernels();
    // The load path of CK's file loading on one function block of a
    // compiled prototype: CKBehavior::Load binds it (InitFctPtrFromGuid),
    // then CKFile::FinishLoading sends it CKM_BEHAVIORLOAD
    // (CallCallbackFunction). The caller syncs the store and the handles.
    // False when the binding fails.
    bool load(program::BehaviorId block, program::Guid guid);
    // CKM_BEHAVIORLOAD sent again to a loaded block, without binding it
    // (a block whose row rebuilds its own state so, state_from_load). The
    // caller syncs the store and the handles.
    void reload(program::BehaviorId block);
    // The messages the world object `owner` received last frame
    // (reck2::ck::Context::set_last_frame_messages); nothing without the
    // CK layer.
    void set_last_frame_messages(std::uint32_t owner, std::span<const std::int32_t> types);
    // The callback mask a block bound from `import` took (Context::
    // callback_mask); std::nullopt for none.
    std::optional<std::uint32_t> callback_mask(program::PrototypeId import) const;
    // The operation function a registry number names (value::TypeRegistry::
    // add_operation); nothing without the CK layer.
    RealOperation operation(std::uint32_t number) const;

    // The objects told of an edit of the module (reck2::ck::Context::sync), and
    // checked against their entries: all, or those of `entries`.
    // Nothing without the CK layer.
    void sync();
    FieldCheck check_fields();
    FieldCheck check_fields(std::span<const program::Ref> entries);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace reck2::oracle
