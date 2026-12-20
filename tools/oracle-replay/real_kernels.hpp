#pragma once

// The VM a replay runs in and the real kernels of this build
// (docs/impl/n1-handles.md H4, H5). A build with the handle layer (RECK2_CK)
// keeps the VM inside a reck2::ck::Context, so that the handles and the
// replay see one module, one store and one object table, and gives every
// RealBlocks row its block's unchanged function as a kernel
// (real_kernels_ck.cpp). A build without it keeps a plain VM, registers no
// parameter type and has no real kernel (real_kernels_none.cpp). No CK header
// is included here: the replay's own units do not see them.

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "reck2/interp/kernel.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/vm/vm.hpp"

namespace reck2::oracle {

struct RealKernel {
    program::Guid guid;
    std::uint32_t version = 0;
    std::string name;  // the prototype's
    interp::KernelFn fn;
    // The block's own rule (reck2::ck::RealBlock::ready); nullptr: none.
    bool (*ready)(vm::Vm&, program::BehaviorId) = nullptr;
};

// The handles against their entries (reck2::ck::Context::check_fields).
struct FieldCheck {
    std::uint64_t checked = 0;
    std::uint64_t differing = 0;
    std::string first;
};

class RealKernels {
public:
    RealKernels();
    ~RealKernels();
    RealKernels(const RealKernels&) = delete;
    RealKernels& operator=(const RealKernels&) = delete;

    vm::Vm& vm();
    const std::vector<RealKernel>& kernels() const;

    // The field rule after an edit of the module (reck2::ck::Context::sync),
    // and the handles against their entries: all, or those of `entries`.
    // Nothing without the handle layer.
    void sync();
    FieldCheck check_fields();
    FieldCheck check_fields(std::span<const program::Ref> entries);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace reck2::oracle
