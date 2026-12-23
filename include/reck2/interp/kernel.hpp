#pragma once

// Kernels: the code of a function block (CKBehavior's
// BehaviorBlockData::m_Function), registered with the interpreter by
// prototype GUID and version, or by a host number for a function no
// prototype gives (program::Kernel). Spec: docs/spec/graph-bytecode.md
// section 8.4.

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <utility>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"

namespace reck2::interp {

class BlockContext;

// The CK_BEHAVIOR_RETURN values a kernel returns (CKEnums.h). The scheduler
// looks only at bit 0 (CKBehavior::ExecuteFunction): set keeps the block
// active, clear deactivates it.
namespace block_result {
inline constexpr std::int32_t Ok = 0;
inline constexpr std::int32_t ActivateNextFrame = 1;
inline constexpr std::int32_t InfiniteLoop = 8;
inline constexpr std::int32_t Break = 10;
inline constexpr std::int32_t GenericError = 0xA000;
}  // namespace block_result

// A block's function: CK_BEHAVIORFUNCTION. It sees the block through the
// context, as a building block sees it through CKBehaviorContext::Behavior.
using KernelFn = std::function<std::int32_t(BlockContext& ctx)>;

class KernelRegistry {
public:
    // Registers (or replaces) the function of prototype (guid, version). An
    // empty function counts as no function. A registration must not be
    // replaced while that kernel runs (the running std::function would be
    // destroyed); a program swaps a block's function through a new host
    // number in Behavior::function instead.
    void add(program::Guid guid, std::uint32_t version, KernelFn fn);
    // Registers (or replaces) the function of host number `host` (not 0),
    // under the same rules.
    void add_host(std::uint32_t host, KernelFn fn);
    // The name the source of the function has for it, for a host function
    // whose source is known; nullptr: nobody named it.
    void name_host(std::uint32_t host, std::string name) { names_[host] = std::move(name); }
    const char* host_name(std::uint32_t host) const {
        const auto it = names_.find(host);
        return it == names_.end() ? nullptr : it->second.c_str();
    }

    // The place of the function a program::Kernel names, made when there is
    // none: a host number other than 0 names the host function (it wins over a
    // prototype the same Kernel also names); otherwise the prototype import
    // names the function registered for its GUID and version. Empty while
    // nothing is registered, which the scheduler treats as CK's block without
    // a function, and for a Kernel that names nothing. Never nullptr; the
    // address holds for the life of the registry, and a later registration
    // goes there.
    const KernelFn* slot(const program::Module& m, program::Kernel k);

private:
    KernelFn none_;
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, KernelFn> by_prototype_;
    std::map<std::uint32_t, KernelFn> by_host_;
    std::map<std::uint32_t, std::string> names_;
};

}  // namespace reck2::interp
