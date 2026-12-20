#pragma once

// The VM a replay runs in and the real kernels of this build
// (docs/impl/n1-handles.md H4). A build with the handle layer (RECK2_CK) keeps
// the VM inside a reck2::ck::Context, so that the handles and the replay see
// one module, one store and one object table, and gives every RealBlocks row
// its block's unchanged function as a kernel (real_kernels_ck.cpp). A build
// without it keeps a plain VM and has no real kernel (real_kernels_none.cpp).
// No CK header is included here: the replay's own units do not see them.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "reck2/interp/kernel.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/vm/vm.hpp"

namespace reck2::oracle {

struct RealKernel {
    program::Guid guid;
    std::uint32_t version = 0;
    std::string name;  // the declaration's
    interp::KernelFn fn;
};

class RealKernels {
public:
    RealKernels();
    ~RealKernels();
    RealKernels(const RealKernels&) = delete;
    RealKernels& operator=(const RealKernels&) = delete;

    vm::Vm& vm();
    const std::vector<RealKernel>& kernels() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace reck2::oracle
